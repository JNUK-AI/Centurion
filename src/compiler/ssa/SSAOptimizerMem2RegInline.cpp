/**
 * @file SSAOptimizerMem2RegInline.cpp
 * @brief Mem2Reg stack-slot promotion and leaf function inlining passes for SSAOptimizer.
 */
#include "SSAOptimizerInternal.hpp"

#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

/// @cond INTERNAL
namespace compiler::ssa {
namespace {

/**
 * @brief Check if a function signature and block count allow leaf inlining.
 * @param fn Candidate callee SSAFunction.
 * @return True if signature is scalar and single-block.
 */
bool isInlineableFunctionHeader(const SSAFunction& fn)
{
    if (!fn.hasBody || fn.hasExceptionHandling || fn.isExplicitWeak || (fn.symbolName == "main")
        || (fn.blocks.size() != 1u) || fn.hasSretParam || fn.isVariadic || fn.returnABI.isAggregate) {
        return false;
    }
    for (const compiler::hir::SysVParamABI& pAbi : fn.paramABIs) {
        if (pAbi.isAggregate) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Check if an instruction opcode may appear inside an inlined leaf function body.
 * @param op Instruction opcode.
 * @return True for simple scalar and memory operations.
 */
bool isInlineableOpcode(SSAOpcode op)
{
    switch (op) {
    case SSAOpcode::ConstInt:
    case SSAOpcode::ConstFloat:
    case SSAOpcode::Param:
    case SSAOpcode::GlobalAddr:
    case SSAOpcode::LoadMem:
    case SSAOpcode::StoreMem:
    case SSAOpcode::Cast:
    case SSAOpcode::Unary:
    case SSAOpcode::Binary:
        return true;
    default:
        return false;
    }
}

/**
 * @brief Check if a single basic block is small enough and safe for leaf inlining.
 * @param bb Basic block to inspect.
 * @return True when bb contains 1..24 allowed instructions ending in Return.
 */
bool isInlineableBlock(const SSABasicBlock& bb)
{
    if (bb.instructions.empty() || (bb.instructions.size() > 24u)) {
        return false;
    }
    for (size_t idx = 0; idx < bb.instructions.size(); ++idx) {
        const SSAInstruction& inst = bb.instructions[idx];
        if (inst.opcode == SSAOpcode::Return) {
            if ((idx + 1) != bb.instructions.size()) {
                return false;
            }
            continue;
        }
        if (!isInlineableOpcode(inst.opcode)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Check if a function body is eligible for single-block leaf inlining.
 * @param fn Candidate callee SSAFunction.
 * @return True if small, defined, single-block, and free of calls/allocas/EH/asm.
 */
bool isInlineCandidate(const SSAFunction& fn)
{
    return isInlineableFunctionHeader(fn) && isInlineableBlock(fn.blocks[0]);
}

/**
 * @brief Check if an instruction escapes the address of its first operand slot.
 * @param inst Instruction to inspect.
 * @return True when operand 0 cannot be promoted by Mem2Reg.
 */
bool isEscapingSlotUse(const SSAInstruction& inst)
{
    if (inst.operands.empty()) {
        return false;
    }
    return (inst.opcode == SSAOpcode::AddrOf) || (inst.opcode == SSAOpcode::InlineAsm)
        || (inst.opcode == SSAOpcode::VaStart) || ((inst.opcode == SSAOpcode::Param) && !inst.hasResult);
}

/**
 * @brief Collect promotable scalar slots and block usage sets for Mem2Reg.
 * @param fn SSA function to analyse.
 * @return Non-escaping scalar slot set and per-slot block membership map.
 */
detail::Mem2RegAnalysis collectMem2RegSlots(const SSAFunction& fn)
{
    detail::Mem2RegAnalysis analysis;
    std::unordered_set<uint32_t> escapedSlots;
    for (const SSABasicBlock& bb : fn.blocks) {
        for (const SSAInstruction& inst : bb.instructions) {
            if ((inst.opcode == SSAOpcode::Alloca) && (inst.sizeBytes <= 8u)) {
                analysis.scalarSlots.insert(inst.id);
            } else if (isEscapingSlotUse(inst)) {
                escapedSlots.insert(inst.operands[0]);
            } else {
                // Other opcodes do not define or escape scalar slots here.
            }
            if (((inst.opcode == SSAOpcode::Load) || (inst.opcode == SSAOpcode::Store)) && !inst.operands.empty()) {
                if (inst.isVolatile) {
                    // [ISO/IEC 14882:2024 §4.6/7] Preserve volatile local slot accesses across Mem2Reg.
                    escapedSlots.insert(inst.operands[0]);
                }
                analysis.slotBlocks[inst.operands[0]].insert(bb.id);
            }
        }
    }
    for (uint32_t esc : escapedSlots) {
        analysis.scalarSlots.erase(esc);
    }
    return analysis;
}

/**
 * @brief Promote local loads and single-block stores inside one basic block.
 * @param bb Basic block to rewrite.
 * @param analysis Precomputed scalar slot analysis.
 * @param replacements Output SSA value forwarding map.
 * @return True if any store or load was eliminated.
 */
bool rewriteBlockMem2Reg(
    SSABasicBlock& bb, const detail::Mem2RegAnalysis& analysis, std::unordered_map<uint32_t, uint32_t>& replacements)
{
    bool changed = false;
    std::unordered_map<uint32_t, uint32_t> reaching;
    std::vector<SSAInstruction> rewritten;
    rewritten.reserve(bb.instructions.size());

    for (SSAInstruction inst : bb.instructions) {
        const bool isScalarStore = (inst.opcode == SSAOpcode::Store) && (inst.operands.size() >= 2u)
            && analysis.scalarSlots.contains(inst.operands[0]);
        if (isScalarStore) {
            const uint32_t slot = inst.operands[0];
            reaching[slot]      = detail::resolveReplacement(replacements, inst.operands[1]);

            const decltype((analysis.slotBlocks).end()) bit = analysis.slotBlocks.find(slot);
            if ((bit == analysis.slotBlocks.end()) || (bit->second.size() <= 1u)) {
                changed = true;
                continue;
            }
            rewritten.push_back(std::move(inst));
            continue;
        }
        const bool isScalarLoad = (inst.opcode == SSAOpcode::Load) && !inst.operands.empty()
            && analysis.scalarSlots.contains(inst.operands[0]);
        if (isScalarLoad) {
            const decltype((reaching).end()) rit = reaching.find(inst.operands[0]);
            if (rit != reaching.end()) {
                replacements[inst.id] = rit->second;
                changed               = true;
                continue;
            }
        }
        rewritten.push_back(std::move(inst));
    }
    bb.instructions = std::move(rewritten);
    return changed;
}

/**
 * @brief Gather all SSA value ids still referenced by non-Alloca instructions.
 * @param fn SSA function to scan.
 * @return Set of live operand value ids.
 */
std::unordered_set<uint32_t> collectRemainingSlotUses(const SSAFunction& fn)
{
    std::unordered_set<uint32_t> remaining;
    for (const SSABasicBlock& bb : fn.blocks) {
        for (const SSAInstruction& inst : bb.instructions) {
            if (inst.opcode == SSAOpcode::Alloca) {
                continue;
            }
            for (uint32_t op : inst.operands) {
                remaining.insert(op);
            }
        }
    }
    return remaining;
}

/**
 * @brief Erase promoted scalar Alloca instructions that no longer have any uses.
 * @param fn SSA function to update.
 * @param scalarSlots Set of promotable scalar Alloca ids.
 * @param stats Optimisation statistics sink.
 * @return True if any Alloca instruction was removed.
 */
bool removeDeadPromotedAllocas(SSAFunction& fn, const std::unordered_set<uint32_t>& scalarSlots, SSAOptStats& stats)
{
    const std::unordered_set<uint32_t> remainingSlotUses = collectRemainingSlotUses(fn);
    bool changed                                         = false;
    for (SSABasicBlock& bb : fn.blocks) {
        std::vector<SSAInstruction> kept;
        kept.reserve(bb.instructions.size());
        for (SSAInstruction& inst : bb.instructions) {
            if ((inst.opcode == SSAOpcode::Alloca) && scalarSlots.contains(inst.id)
                && !remainingSlotUses.contains(inst.id)) {
                ++stats.promotedAllocas;
                changed = true;
                continue;
            }
            kept.push_back(std::move(inst));
        }
        bb.instructions = std::move(kept);
    }
    return changed;
}

/**
 * @brief Snapshot all leaf functions eligible for inlining in a module.
 * @param module SSA module to inspect.
 * @return Map from callee symbol name to copied SSAFunction.
 */
std::unordered_map<std::string, SSAFunction> collectInlineCandidates(const SSAModule& module)
{
    std::unordered_map<std::string, SSAFunction> calleeCopies;
    for (const SSAFunction& fn : module.functions) {
        if (isInlineCandidate(fn)) {
            calleeCopies[fn.symbolName] = fn;
        }
    }
    return calleeCopies;
}

/**
 * @brief Clone a single-block leaf callee body into a caller instruction stream.
 * @param callee Snapshot of the callee SSAFunction.
 * @param callInst Call instruction being expanded.
 * @param caller Caller function providing fresh SSA value ids.
 * @param rewritten Output instruction buffer.
 * @return Mapped return value id when present.
 */
detail::InlineCloneResult cloneCalleeBody(const SSAFunction& callee, const SSAInstruction& callInst,
    SSAFunction& caller, std::vector<SSAInstruction>& rewritten)
{
    std::unordered_map<uint32_t, uint32_t> localMap;
    detail::InlineCloneResult result;
    for (const SSAInstruction& cinst : callee.blocks[0].instructions) {
        if (cinst.opcode == SSAOpcode::Param) {
            const size_t pIdx  = static_cast<size_t>(cinst.immValue);
            localMap[cinst.id] = callInst.operands[pIdx];
            continue;
        }
        if (cinst.opcode == SSAOpcode::Return) {
            if (!cinst.operands.empty()) {
                result.returnMappedId
                    = localMap.contains(cinst.operands[0]) ? localMap[cinst.operands[0]] : cinst.operands[0];
                result.hasReturnVal = true;
            }
            continue;
        }
        SSAInstruction cloned = cinst;
        if (cloned.hasResult) {
            cloned.id          = caller.nextValueId++;
            localMap[cinst.id] = cloned.id;
        }
        for (uint32_t& op : cloned.operands) {
            if (localMap.contains(op)) {
                op = localMap[op];
            }
        }
        rewritten.push_back(std::move(cloned));
    }
    return result;
}

/**
 * @brief Emit a zero-valued ConstInt fallback for an inlined call without a returned operand.
 * @param callInst Original call instruction metadata.
 * @param rewritten Output instruction buffer.
 */
void emitZeroCallFallback(const SSAInstruction& callInst, std::vector<SSAInstruction>& rewritten)
{
    SSAInstruction zeroDef;
    zeroDef.id         = callInst.id;
    zeroDef.opcode     = SSAOpcode::ConstInt;
    zeroDef.type       = callInst.type;
    zeroDef.immValue   = 0;
    zeroDef.hasResult  = true;
    zeroDef.sizeBytes  = callInst.sizeBytes;
    zeroDef.isUnsigned = callInst.isUnsigned;
    rewritten.push_back(std::move(zeroDef));
}

/**
 * @brief Inline eligible leaf calls within one basic block of the caller.
 * @param bb Basic block to rewrite.
 * @param state Mutable inlining state for the caller.
 */
void inlineCallsInBlock(SSABasicBlock& bb, detail::InlineCallerState& state)
{
    std::vector<SSAInstruction> rewritten;
    rewritten.reserve(bb.instructions.size());

    for (SSAInstruction& inst : bb.instructions) {
        for (uint32_t& op : inst.operands) {
            op = detail::resolveReplacement(state.replacements, op);
        }
        if ((inst.opcode != SSAOpcode::Call) || (inst.callee == state.caller.symbolName)) {
            rewritten.push_back(std::move(inst));
            continue;
        }
        const decltype((state.calleeCopies).end()) cit = state.calleeCopies.find(inst.callee);
        // Reject cross-attribute leaf inlining when caller and callee noStackProtector flags differ.
        // @satisfies REQ-ARCH-SSA-02-L03
        if ((cit == state.calleeCopies.end()) || (inst.operands.size() != cit->second.paramTypes.size())
            || (state.caller.noStackProtector != cit->second.noStackProtector)) {
            rewritten.push_back(std::move(inst));
            continue;
        }
        const detail::InlineCloneResult cloned = cloneCalleeBody(cit->second, inst, state.caller, rewritten);
        if (inst.hasResult) {
            if (cloned.hasReturnVal) {
                state.replacements[inst.id] = cloned.returnMappedId;
            } else {
                emitZeroCallFallback(inst, rewritten);
            }
        }
        ++state.stats.inlinedCalls;
        state.changed = true;
    }
    bb.instructions = std::move(rewritten);
}

} // namespace

namespace detail {

bool runMem2RegImpl(SSAFunction& fn, SSAOptStats& stats)
{
    if (fn.hasExceptionHandling) {
        return false;
    }
    const Mem2RegAnalysis analysis = collectMem2RegSlots(fn);
    bool changed                   = false;
    std::unordered_map<uint32_t, uint32_t> replacements;
    for (SSABasicBlock& bb : fn.blocks) {
        changed = rewriteBlockMem2Reg(bb, analysis, replacements) || changed;
    }
    rewriteOperands(fn, replacements);
    changed = removeDeadPromotedAllocas(fn, analysis.scalarSlots, stats) || changed;
    return changed;
}

bool runInlineImpl(SSAModule& module, SSAOptStats& stats)
{
    const std::unordered_map<std::string, SSAFunction> calleeCopies = collectInlineCandidates(module);
    if (calleeCopies.empty()) {
        return false;
    }

    bool changed = false;
    for (SSAFunction& caller : module.functions) {
        if (!caller.hasBody || caller.hasExceptionHandling || caller.blocks.empty()) {
            continue;
        }
        InlineCallerState state(caller, calleeCopies, stats);
        for (SSABasicBlock& bb : caller.blocks) {
            inlineCallsInBlock(bb, state);
        }
        rewriteOperands(caller, state.replacements);
        changed = changed || state.changed;
    }
    return changed;
}

} // namespace detail
} // namespace compiler::ssa
/// @endcond
