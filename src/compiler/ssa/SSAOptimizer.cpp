/**
 * @file SSAOptimizer.cpp
 * @brief SSA optimisation pipeline driver, shared rewrite helpers, CSE, DCE, and CFG simplification passes.
 */
#include "SSAOptimizerInternal.hpp"

#include <algorithm>
#include <sstream>
#include <unordered_map>
#include <vector>

/// @cond INTERNAL
namespace compiler::ssa {

namespace {

/**
 * @brief Build a deterministic lookup key for local common subexpression elimination.
 * @param inst Candidate pure SSA instruction.
 * @return Unique string key representing opcode, types, and operands.
 */
std::string buildCseKey(const SSAInstruction& inst)
{
    std::ostringstream os;
    os << static_cast<int>(inst.opcode) << '|' << static_cast<int>(inst.type) << '|' << inst.immValue << '|'
       << static_cast<int>(inst.unaryOp) << '|' << static_cast<int>(inst.binaryOp) << '|' << inst.callee << '|'
       << inst.sizeBytes << '|' << (inst.isUnsigned ? 1 : 0) << '|' << static_cast<int>(inst.srcSizeBytes) << '|'
       << (inst.srcUnsigned ? 1 : 0) << '|' << (inst.isFloat ? 1 : 0) << '|' << (inst.srcIsFloat ? 1 : 0) << '|'
       << (inst.isThreadLocal ? 1 : 0);
    for (uint32_t op : inst.operands) {
        os << '|' << op;
    }
    return os.str();
}

/**
 * @brief Check if an instruction can be deduplicated safely by local CSE.
 * @param inst SSA instruction to check.
 * @return True for side-effect-free value computations.
 */
bool isPureCseCandidate(const SSAInstruction& inst)
{
    if (!inst.hasResult) {
        return false;
    }
    switch (inst.opcode) {
    case SSAOpcode::ConstInt:
    case SSAOpcode::ConstFloat:
    case SSAOpcode::GlobalAddr:
    case SSAOpcode::Cast:
    case SSAOpcode::Unary:
    case SSAOpcode::Binary:
        return true;
    default:
        return false;
    }
}

/**
 * @brief Check if an opcode represents a pure value computation eligible for DCE.
 * @param op Instruction opcode.
 * @return True if unused instructions with this opcode may be erased.
 */
bool isDeadCodeOpcode(SSAOpcode op)
{
    switch (op) {
    case SSAOpcode::ConstInt:
    case SSAOpcode::ConstFloat:
    case SSAOpcode::Param:
    case SSAOpcode::Alloca:
    case SSAOpcode::Load:
    case SSAOpcode::AddrOf:
    case SSAOpcode::GlobalAddr:
    case SSAOpcode::Cast:
    case SSAOpcode::Unary:
    case SSAOpcode::Binary:
        return true;
    default:
        return false;
    }
}

/**
 * @brief Check if an instruction has no observable side effects and may be erased if unused.
 * @param inst SSA instruction to check.
 * @return True when removing unused inst preserves program behaviour.
 */
bool isDeadCodeCandidate(const SSAInstruction& inst)
{
    if (!inst.hasResult || inst.isVolatile) {
        // [ISO/IEC 14882:2024 §4.6/7] Volatile reads are observable side effects.
        return false;
    }
    return isDeadCodeOpcode(inst.opcode);
}

/**
 * @brief Mark a target basic block reachable and push it onto the DFS stack.
 * @param target Target block index.
 * @param reachable Reachability vector.
 * @param stack DFS worklist.
 */
void markBlockReachable(uint32_t target, std::vector<bool>& reachable, std::vector<uint32_t>& stack)
{
    if ((target < reachable.size()) && !reachable[target]) {
        reachable[target] = true;
        stack.push_back(target);
    }
}

/**
 * @brief Compute reachability from entry block 0 for one SSA function.
 * @param fn SSA function to inspect.
 * @return Reachability vector indexed by block id.
 */
std::vector<bool> computeReachableBlocks(const SSAFunction& fn)
{
    const size_t n = fn.blocks.size();
    std::vector<bool> reachable(n, false);
    std::vector<uint32_t> stack { 0 };
    reachable[0] = true;
    while (!stack.empty()) {
        const uint32_t b = stack.back();
        stack.pop_back();
        const std::vector<SSAInstruction>& insts = fn.blocks[b].instructions;
        if (insts.empty()) {
            continue;
        }
        for (const SSAInstruction& inst : insts) {
            if ((inst.opcode == SSAOpcode::Call) || (inst.opcode == SSAOpcode::CallIndirect)) {
                markBlockReachable(inst.unwindBlock, reachable, stack);
            }
        }
        const SSAInstruction& term = insts.back();
        if ((term.opcode == SSAOpcode::Branch) || (term.opcode == SSAOpcode::CondBranch)) {
            markBlockReachable(term.targetBlockA, reachable, stack);
        }
        if (term.opcode == SSAOpcode::CondBranch) {
            markBlockReachable(term.targetBlockB, reachable, stack);
        }
    }
    return reachable;
}

/**
 * @brief Remap branch and unwind targets inside compacted basic blocks.
 * @param blocks Compacted basic block vector.
 * @param remap Old-to-new block index mapping.
 * @param oldCount Block count prior to compaction.
 */
void remapBlockTargets(std::vector<SSABasicBlock>& blocks, const std::vector<uint32_t>& remap, size_t oldCount)
{
    for (size_t i = 0; i < blocks.size(); ++i) {
        SSABasicBlock& bb = blocks[i];
        bb.id             = static_cast<uint32_t>(i);
        bb.predecessors.clear();
        bb.successors.clear();
        for (SSAInstruction& inst : bb.instructions) {
            if (inst.opcode == SSAOpcode::Branch) {
                inst.targetBlockA = remap[inst.targetBlockA];
            } else if (inst.opcode == SSAOpcode::CondBranch) {
                inst.targetBlockA = remap[inst.targetBlockA];
                inst.targetBlockB = remap[inst.targetBlockB];
            } else {
                // Other instructions have no branch targets.
            }
            if (((inst.opcode == SSAOpcode::Call) || (inst.opcode == SSAOpcode::CallIndirect))
                && (inst.unwindBlock < oldCount)) {
                inst.unwindBlock = remap[inst.unwindBlock];
            }
        }
    }
}

/**
 * @brief Rebuild predecessor and successor lists from block terminators.
 * @param blocks Basic block vector to update.
 */
void rebuildCfgEdges(std::vector<SSABasicBlock>& blocks)
{
    for (SSABasicBlock& bb : blocks) {
        if (bb.instructions.empty()) {
            continue;
        }
        const SSAInstruction& term = bb.instructions.back();
        if (term.opcode == SSAOpcode::Branch) {
            bb.successors.push_back(term.targetBlockA);
            blocks[term.targetBlockA].predecessors.push_back(bb.id);
        } else if (term.opcode == SSAOpcode::CondBranch) {
            bb.successors.push_back(term.targetBlockA);
            bb.successors.push_back(term.targetBlockB);
            blocks[term.targetBlockA].predecessors.push_back(bb.id);
            blocks[term.targetBlockB].predecessors.push_back(bb.id);
        } else {
            // Return and Resume have no intra-function successors.
        }
    }
}

/**
 * @brief Run all per-function SSA optimisation passes in canonical order.
 * @param fn Target SSAFunction.
 * @param stats Optimisation statistics sink.
 * @return True if any pass modified fn.
 */
bool optimizeFunctionPasses(SSAFunction& fn, SSAOptStats& stats)
{
    bool changed = false;
    changed      = detail::runMem2RegImpl(fn, stats) || changed;
    changed      = detail::runConstFoldImpl(fn, stats) || changed;
    changed      = detail::runLocalCSEImpl(fn, stats) || changed;
    changed      = detail::runDCEImpl(fn, stats) || changed;
    changed      = detail::runCFGSimplifyImpl(fn, stats) || changed;
    return changed;
}

} // namespace

namespace detail {

uint32_t resolveReplacement(const std::unordered_map<uint32_t, uint32_t>& map, uint32_t id)
{
    uint32_t cur = id;
    for (int guard = 0; guard < 64; ++guard) {
        const decltype((map).end()) it = map.find(cur);
        if ((it == map.end()) || (it->second == cur)) {
            break;
        }
        cur = it->second;
    }
    return cur;
}

void rewriteOperands(SSAFunction& fn, const std::unordered_map<uint32_t, uint32_t>& replacements)
{
    if (replacements.empty()) {
        return;
    }
    for (size_t bi = 0; bi < fn.blocks.size(); ++bi) {
        SSABasicBlock& bb = fn.blocks[bi];
        for (size_t ii = 0; ii < bb.instructions.size(); ++ii) {
            SSAInstruction& inst = bb.instructions[ii];
            for (size_t oi = 0; oi < inst.operands.size(); ++oi) {
                inst.operands[oi] = resolveReplacement(replacements, inst.operands[oi]);
            }
        }
    }
}

bool runLocalCSEImpl(SSAFunction& fn, SSAOptStats& stats)
{
    bool changed = false;
    std::unordered_map<uint32_t, uint32_t> replacements;

    for (SSABasicBlock& bb : fn.blocks) {
        std::unordered_map<std::string, uint32_t> seen;
        std::vector<SSAInstruction> kept;
        kept.reserve(bb.instructions.size());

        for (SSAInstruction inst : bb.instructions) {
            for (uint32_t& op : inst.operands) {
                op = resolveReplacement(replacements, op);
            }
            if (isPureCseCandidate(inst)) {
                const std::string key           = buildCseKey(inst);
                const decltype((seen).end()) it = seen.find(key);
                if (it != seen.end()) {
                    replacements[inst.id] = it->second;
                    ++stats.cseEliminated;
                    changed = true;
                    continue;
                }
                seen[key] = inst.id;
            }
            kept.push_back(std::move(inst));
        }
        bb.instructions = std::move(kept);
    }

    rewriteOperands(fn, replacements);
    return changed;
}

bool runDCEImpl(SSAFunction& fn, SSAOptStats& stats)
{
    bool changedAny = false;
    while (true) {
        std::unordered_map<uint32_t, uint32_t> uses;
        for (const SSABasicBlock& bb : fn.blocks) {
            for (const SSAInstruction& inst : bb.instructions) {
                for (uint32_t op : inst.operands) {
                    ++uses[op];
                }
            }
        }

        bool roundChanged = false;
        for (size_t bi = 0; bi < fn.blocks.size(); ++bi) {
            SSABasicBlock& bb = fn.blocks[bi];
            std::vector<SSAInstruction> kept;
            kept.reserve(bb.instructions.size());
            for (SSAInstruction& inst : bb.instructions) {
                if (isDeadCodeCandidate(inst) && !uses.contains(inst.id)) {
                    ++stats.eliminatedInstructions;
                    roundChanged = true;
                    changedAny   = true;
                    continue;
                }
                kept.push_back(std::move(inst));
            }
            bb.instructions = std::move(kept);
        }
        if (!roundChanged) {
            break;
        }
    }
    return changedAny;
}

bool runCFGSimplifyImpl(SSAFunction& fn, SSAOptStats& stats)
{
    const size_t n = fn.blocks.size();
    if (n == 0) {
        return false;
    }
    const std::vector<bool> reachable = computeReachableBlocks(fn);
    const size_t keptCount            = static_cast<size_t>(std::count(reachable.begin(), reachable.end(), true));
    if (keptCount == n) {
        return false;
    }

    std::vector<uint32_t> remap(n, 0);
    std::vector<SSABasicBlock> newBlocks;
    newBlocks.reserve(keptCount);
    for (size_t i = 0; i < n; ++i) {
        if (reachable[i]) {
            remap[i] = static_cast<uint32_t>(newBlocks.size());
            newBlocks.push_back(std::move(fn.blocks[i]));
        } else {
            ++stats.removedBlocks;
        }
    }
    remapBlockTargets(newBlocks, remap, n);
    rebuildCfgEdges(newBlocks);
    fn.blocks = std::move(newBlocks);
    return true;
}

} // namespace detail

SSAOptStats SSAOptimizer::optimize(SSAModule& module, compiler::target::OptLevel level)
{
    SSAOptStats stats;
    if (level == compiler::target::OptLevel::O0) {
        return stats;
    }

    const int maxRounds = (level == compiler::target::OptLevel::O2) ? 4 : 2;
    for (int round = 0; round < maxRounds; ++round) {
        bool changed = false;
        for (SSAFunction& fn : module.functions) {
            if (fn.hasBody && !fn.blocks.empty()) {
                changed = optimizeFunctionPasses(fn, stats) || changed;
            }
        }
        if (level == compiler::target::OptLevel::O2) {
            changed = runInline(module, stats) || changed;
        }
        if (!changed) {
            break;
        }
    }
    return stats;
}

bool SSAOptimizer::runMem2Reg(SSAFunction& fn, SSAOptStats& stats)
{
    return detail::runMem2RegImpl(fn, stats);
}

bool SSAOptimizer::runConstFold(SSAFunction& fn, SSAOptStats& stats)
{
    return detail::runConstFoldImpl(fn, stats);
}

bool SSAOptimizer::runLocalCSE(SSAFunction& fn, SSAOptStats& stats)
{
    return detail::runLocalCSEImpl(fn, stats);
}

bool SSAOptimizer::runInline(SSAModule& module, SSAOptStats& stats)
{
    return detail::runInlineImpl(module, stats);
}

bool SSAOptimizer::runDCE(SSAFunction& fn, SSAOptStats& stats)
{
    return detail::runDCEImpl(fn, stats);
}

bool SSAOptimizer::runCFGSimplify(SSAFunction& fn, SSAOptStats& stats)
{
    return detail::runCFGSimplifyImpl(fn, stats);
}

} // namespace compiler::ssa
/// @endcond
