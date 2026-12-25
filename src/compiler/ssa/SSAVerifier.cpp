/**
 * @file SSAVerifier.cpp
 * @brief Dominance, single-definition, and terminator verifier for SSA modules.
 */
#include "compiler/ssa/SSAVerifier.hpp"

#include <type_traits>
#include <unordered_map>
#include <vector>

namespace compiler::ssa {

namespace {

/**
 * @brief Definition or use location inside an SSA function.
 */
struct DefSite {
    uint32_t blockId { 0 }; ///< Containing basic block identifier.
    size_t instIndex { 0 }; ///< Instruction index inside the basic block.
};

/**
 * @brief Reachability flags and dominance matrix for one SSA function.
 */
struct DomInfo {
    std::vector<bool> reachable; ///< Reachability flag indexed by block id.
    std::vector<std::vector<bool>> dom; ///< Dominance matrix where dom[b][d] holds when d dominates b.
};

/**
 * @brief Working state for reachability traversal and predecessor collection.
 */
struct ReachabilityState {
    std::vector<bool>& reachable; ///< Reachability flags indexed by block id.
    std::vector<std::vector<uint32_t>>& preds; ///< Incoming predecessor lists indexed by block id.
    std::vector<uint32_t>& stack; ///< Iterative DFS worklist.
    size_t blockCount { 0 }; ///< Total basic block count in the function.
};

/**
 * @brief Check if an SSA opcode terminates a basic block.
 * @param op Instruction opcode.
 * @return True for Return, Branch, CondBranch, and Resume.
 */
bool isTerminator(SSAOpcode op)
{
    return (op == SSAOpcode::Return) || (op == SSAOpcode::Branch) || (op == SSAOpcode::CondBranch)
        || (op == SSAOpcode::Resume);
}

/**
 * @brief Emit a verifier failure diagnostic and return false.
 * @param diag Diagnostics engine sink.
 * @param message Verifier error text.
 * @return Always false to propagate failure.
 */
bool emitVerifierError(compiler::diag::DiagnosticsEngine& diag, const char* message)
{
    diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {}, message);
    return false;
}

/**
 * @brief Record a predecessor edge and enqueue an unvisited target block.
 * @param fromBlock Source basic block id.
 * @param target Destination basic block id.
 * @param state Mutable reachability traversal state.
 */
void addReachableEdge(uint32_t fromBlock, uint32_t target, ReachabilityState& state)
{
    if (target >= state.blockCount) {
        return;
    }
    state.preds[target].push_back(fromBlock);
    if (!state.reachable[target]) {
        state.reachable[target] = true;
        state.stack.push_back(target);
    }
}

/**
 * @brief Collect unwind and terminator edges outgoing from one basic block.
 * @param fn SSA function being analysed.
 * @param blockId Block index to expand.
 * @param state Mutable reachability traversal state.
 */
void exploreBlockEdges(const SSAFunction& fn, uint32_t blockId, ReachabilityState& state)
{
    const std::vector<SSAInstruction>& insts = fn.blocks[blockId].instructions;
    if (insts.empty()) {
        return;
    }
    for (const SSAInstruction& inst : insts) {
        if ((inst.opcode == SSAOpcode::Call) || (inst.opcode == SSAOpcode::CallIndirect)) {
            addReachableEdge(blockId, inst.unwindBlock, state);
        }
    }
    const SSAInstruction& term = insts.back();
    if (term.opcode == SSAOpcode::Branch) {
        addReachableEdge(blockId, term.targetBlockA, state);
    } else if (term.opcode == SSAOpcode::CondBranch) {
        addReachableEdge(blockId, term.targetBlockA, state);
        addReachableEdge(blockId, term.targetBlockB, state);
    } else {
        // Other terminators do not transfer control within the function.
    }
}

/**
 * @brief Intersect dominator sets of all reachable predecessors of one block.
 * @param blockId Target block index.
 * @param blockPreds Predecessor indices for blockId.
 * @param domInfo Current reachability and dominance state.
 * @return Updated dominator bitvector for blockId.
 */
std::vector<bool> intersectPredDominators(
    size_t blockId, const std::vector<uint32_t>& blockPreds, const DomInfo& domInfo)
{
    const size_t n = domInfo.reachable.size();
    std::vector<bool> nextDom(n, true);
    bool firstPred = true;
    for (uint32_t p : blockPreds) {
        if (!domInfo.reachable[p]) {
            continue;
        }
        if (firstPred) {
            nextDom   = domInfo.dom[p];
            firstPred = false;
        } else {
            for (size_t k = 0; k < n; ++k) {
                nextDom[k] = static_cast<bool>(nextDom[k]) && static_cast<bool>(domInfo.dom[p][k]);
            }
        }
    }
    if (firstPred) {
        nextDom.assign(n, false);
    }
    nextDom[blockId] = true;
    return nextDom;
}

/**
 * @brief Compute reachable blocks and block dominance matrix from entry block 0.
 * @param fn SSA function to inspect.
 * @param domInfo Output reachability flags and dominance matrix.
 */
void computeDominators(const SSAFunction& fn, DomInfo& domInfo)
{
    const size_t n = fn.blocks.size();
    domInfo.reachable.assign(n, false);
    if (n == 0) {
        return;
    }

    std::vector<uint32_t> stack { 0 };
    std::vector<std::vector<uint32_t>> preds(n);
    domInfo.reachable[0] = true;
    ReachabilityState state { domInfo.reachable, preds, stack, n };
    while (!stack.empty()) {
        const uint32_t b = stack.back();
        stack.pop_back();
        exploreBlockEdges(fn, b, state);
    }

    domInfo.dom.assign(n, std::vector<bool>(n, true));
    for (size_t j = 0; j < n; ++j) {
        domInfo.dom[0][j] = (j == 0);
    }

    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t b = 1; b < n; ++b) {
            if (!domInfo.reachable[b]) {
                continue;
            }
            std::vector<bool> nextDom = intersectPredDominators(b, preds[b], domInfo);
            if (nextDom != domInfo.dom[b]) {
                domInfo.dom[b] = std::move(nextDom);
                changed        = true;
            }
        }
    }
}

/**
 * @brief Validate terminator placement inside a basic block.
 * @param inst Instruction to inspect.
 * @param instIndex Index of inst inside the block.
 * @param instCount Total instructions in the block.
 * @param diag Diagnostics engine sink.
 * @return True if terminator placement is valid.
 */
bool validateTerminatorPosition(
    const SSAInstruction& inst, size_t instIndex, size_t instCount, compiler::diag::DiagnosticsEngine& diag)
{
    const bool term   = isTerminator(inst.opcode);
    const bool isLast = (instIndex + 1) == instCount;
    if (term && !isLast) {
        return emitVerifierError(diag, "Terminator before end of SSA block");
    }
    if (!term && isLast) {
        return emitVerifierError(diag, "SSA block lacks terminator");
    }
    return true;
}

/**
 * @brief Validate branch target bounds for Branch and CondBranch instructions.
 * @param inst Instruction to inspect.
 * @param blockCount Number of basic blocks in the function.
 * @param diag Diagnostics engine sink.
 * @return True if branch targets are in range.
 */
bool validateBranchTargets(const SSAInstruction& inst, size_t blockCount, compiler::diag::DiagnosticsEngine& diag)
{
    if ((inst.opcode == SSAOpcode::Branch) && (inst.targetBlockA >= blockCount)) {
        return emitVerifierError(diag, "Branch target out of range");
    }
    if ((inst.opcode == SSAOpcode::CondBranch)
        && ((inst.targetBlockA >= blockCount) || (inst.targetBlockB >= blockCount))) {
        return emitVerifierError(diag, "CondBranch target out of range");
    }
    return true;
}

/**
 * @brief Validate operand requirements for memory, cast, and global address instructions.
 * @param inst Instruction to inspect.
 * @param diag Diagnostics engine sink.
 * @return True if operands are valid.
 */
bool validateMemoryAndCastOperands(const SSAInstruction& inst, compiler::diag::DiagnosticsEngine& diag)
{
    if (((inst.opcode == SSAOpcode::LoadMem) || (inst.opcode == SSAOpcode::Cast) || (inst.opcode == SSAOpcode::AddrOf))
        && inst.operands.empty()) {
        return emitVerifierError(diag, "SSA instruction lacks required source operand");
    }
    if ((inst.opcode == SSAOpcode::StoreMem) && (inst.operands.size() < 2)) {
        return emitVerifierError(diag, "StoreMem lacks address or value operand");
    }
    if ((inst.opcode == SSAOpcode::GlobalAddr) && inst.callee.empty()) {
        return emitVerifierError(diag, "GlobalAddr lacks target symbol");
    }
    return true;
}

/**
 * @brief Validate operand requirements for call and RTTI instructions.
 * @param inst Instruction to inspect.
 * @param blockCount Number of basic blocks in the function.
 * @param diag Diagnostics engine sink.
 * @return True if call operands and unwind targets are valid.
 */
bool validateCallOperands(const SSAInstruction& inst, size_t blockCount, compiler::diag::DiagnosticsEngine& diag)
{
    if ((inst.opcode == SSAOpcode::CallIndirect) && inst.operands.empty()) {
        return emitVerifierError(diag, "CallIndirect lacks target address operand");
    }
    if ((inst.opcode == SSAOpcode::DynCast) && (inst.operands.empty() || inst.callee.empty())) {
        return emitVerifierError(diag, "DynCast lacks operand or RTTI target");
    }
    const bool isCall = (inst.opcode == SSAOpcode::Call) || (inst.opcode == SSAOpcode::CallIndirect);
    if (isCall && (inst.unwindBlock != 0xFFFFFFFFu) && (inst.unwindBlock >= blockCount)) {
        return emitVerifierError(diag, "Call unwindBlock out of range");
    }
    return true;
}

/**
 * @brief Validate operand requirements for Resume and VaStart instructions.
 * @param inst Instruction to inspect.
 * @param diag Diagnostics engine sink.
 * @return True if operands are valid.
 */
bool validateEhAndVaOperands(const SSAInstruction& inst, compiler::diag::DiagnosticsEngine& diag)
{
    if ((inst.opcode == SSAOpcode::Resume) && inst.operands.empty()) {
        return emitVerifierError(diag, "Resume lacks exception operand");
    }
    if ((inst.opcode == SSAOpcode::VaStart) && inst.operands.empty()) {
        return emitVerifierError(diag, "VaStart lacks variadic argument list address");
    }
    return true;
}

/**
 * @brief Validate operand requirements for atomic instructions.
 * @param inst Instruction to inspect.
 * @param diag Diagnostics engine sink.
 * @return True if atomic operands are valid.
 */
bool validateAtomicOperands(const SSAInstruction& inst, compiler::diag::DiagnosticsEngine& diag)
{
    if ((inst.opcode == SSAOpcode::AtomicLoad) && inst.operands.empty()) {
        return emitVerifierError(diag, "AtomicLoad lacks pointer operand");
    }
    const bool isTwoOpAtomic = (inst.opcode == SSAOpcode::AtomicStore) || (inst.opcode == SSAOpcode::AtomicExchange)
        || (inst.opcode == SSAOpcode::AtomicFetchAdd);
    if (isTwoOpAtomic && (inst.operands.size() < 2u)) {
        return emitVerifierError(diag, "Atomic operation lacks pointer or value operand");
    }
    if ((inst.opcode == SSAOpcode::AtomicCompareExchange) && (inst.operands.size() < 3u)) {
        return emitVerifierError(diag, "AtomicCompareExchange lacks required operands");
    }
    return true;
}

/**
 * @brief Validate operand requirements for aggregate Param and InlineAsm instructions.
 * @param inst Instruction to inspect.
 * @param diag Diagnostics engine sink.
 * @return True if operands are valid.
 */
bool validateParamAndAsmOperands(const SSAInstruction& inst, compiler::diag::DiagnosticsEngine& diag)
{
    if ((inst.opcode == SSAOpcode::Param) && !inst.hasResult && inst.operands.empty()) {
        return emitVerifierError(diag, "Aggregate Param lacks slot operand");
    }
    const bool emptyAsm = inst.asmData.asmTemplate.empty() && !inst.asmData.isVolatile && inst.asmData.clobbers.empty();
    if ((inst.opcode == SSAOpcode::InlineAsm) && emptyAsm) {
        return emitVerifierError(diag, "InlineAsm lacks assembly template");
    }
    return true;
}

/**
 * @brief Record a single-definition result identifier in the definition table.
 * @param inst Instruction potentially defining an SSA value.
 * @param site Definition block and instruction index.
 * @param definitions Map of SSA value id to definition site.
 * @param diag Diagnostics engine sink.
 * @return True if definition is absent or unique and non-zero.
 */
bool verifySingleDefinition(const SSAInstruction& inst, const DefSite& site,
    std::unordered_map<uint32_t, DefSite>& definitions, compiler::diag::DiagnosticsEngine& diag)
{
    if (!inst.hasResult) {
        return true;
    }
    if ((inst.id == 0) || !definitions.emplace(inst.id, site).second) {
        return emitVerifierError(diag, "Duplicate or zero SSA value id");
    }
    return true;
}

/**
 * @brief Validate all instructions in one basic block and populate definition sites.
 * @param bb Basic block to verify.
 * @param blockCount Number of basic blocks in the function.
 * @param definitions Map of SSA value id to definition site.
 * @param diag Diagnostics engine sink.
 * @return True if every instruction in bb is valid.
 */
bool verifyBlockInstructions(const SSABasicBlock& bb, size_t blockCount,
    std::unordered_map<uint32_t, DefSite>& definitions, compiler::diag::DiagnosticsEngine& diag)
{
    const size_t instCount = bb.instructions.size();
    for (size_t iIdx = 0; iIdx < instCount; ++iIdx) {
        const SSAInstruction& inst = bb.instructions[iIdx];
        if (!validateTerminatorPosition(inst, iIdx, instCount, diag) || !validateBranchTargets(inst, blockCount, diag)
            || !validateMemoryAndCastOperands(inst, diag) || !validateCallOperands(inst, blockCount, diag)
            || !validateEhAndVaOperands(inst, diag) || !validateAtomicOperands(inst, diag)
            || !validateParamAndAsmOperands(inst, diag)
            || !verifySingleDefinition(inst, DefSite { bb.id, iIdx }, definitions, diag)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Verify that one operand use is defined and dominated by its definition site.
 * @param opId Operand SSA value identifier.
 * @param useSite Block and instruction index of the use.
 * @param definitions Map of SSA value id to definition site.
 * @param domInfo Function reachability and dominance matrix.
 * @param diag Diagnostics engine sink.
 * @return True if definition dominates the use.
 */
bool verifyUseDominance(uint32_t opId, const DefSite& useSite, const std::unordered_map<uint32_t, DefSite>& definitions,
    const DomInfo& domInfo, compiler::diag::DiagnosticsEngine& diag)
{
    const decltype((definitions).end()) defIt = definitions.find(opId);
    if (defIt == definitions.end()) {
        return emitVerifierError(diag, "Use of undefined SSA value");
    }
    const DefSite& def = defIt->second;
    if (def.blockId == useSite.blockId) {
        if (def.instIndex >= useSite.instIndex) {
            return emitVerifierError(diag, "SSA use precedes definition");
        }
    } else if (!domInfo.dom[useSite.blockId][def.blockId]) {
        return emitVerifierError(diag, "SSA definition does not dominate use");
    } else {
        // Definition block strictly dominates the use block.
    }
    return true;
}

/**
 * @brief Verify dominance for every operand use in reachable blocks of a function.
 * @param fn SSA function to verify.
 * @param definitions Map of SSA value id to definition site.
 * @param diag Diagnostics engine sink.
 * @return True if all reachable operand uses are dominated by their definitions.
 */
bool verifyOperandDominance(const SSAFunction& fn, const std::unordered_map<uint32_t, DefSite>& definitions,
    compiler::diag::DiagnosticsEngine& diag)
{
    DomInfo domInfo;
    computeDominators(fn, domInfo);

    const size_t blockCount = fn.blocks.size();
    for (size_t bIdx = 0; bIdx < blockCount; ++bIdx) {
        if (!domInfo.reachable[bIdx]) {
            continue;
        }
        const SSABasicBlock& bb = fn.blocks[bIdx];
        for (size_t iIdx = 0; iIdx < bb.instructions.size(); ++iIdx) {
            const DefSite useSite { bb.id, iIdx };
            for (uint32_t opId : bb.instructions[iIdx].operands) {
                if (!verifyUseDominance(opId, useSite, definitions, domInfo, diag)) {
                    return false;
                }
            }
        }
    }
    return true;
}

/**
 * @brief Verify all globals declared in an SSA module.
 * @param module SSA module to inspect.
 * @param diag Diagnostics engine sink.
 * @return True if every global declaration is valid.
 */
bool verifyGlobals(const SSAModule& module, compiler::diag::DiagnosticsEngine& diag)
{
    for (const SSAGlobal& global : module.globals) {
        if (global.symbolName.empty() || (global.alignBytes == 0)) {
            return emitVerifierError(diag, "Invalid SSA global declaration");
        }
    }
    return true;
}

/**
 * @brief Verify block integrity, single definitions, and dominance for one SSA function.
 * @param fn SSA function to inspect.
 * @param diag Diagnostics engine sink.
 * @return True if the function satisfies all SSA invariants.
 */
bool verifyFunction(const SSAFunction& fn, compiler::diag::DiagnosticsEngine& diag)
{
    if (fn.symbolName.empty()) {
        return emitVerifierError(diag, "Empty SSA function symbol");
    }
    if (!fn.hasBody) {
        return true;
    }
    if (fn.blocks.empty()) {
        return emitVerifierError(diag, "Defined SSA function has no blocks");
    }

    const size_t blockCount = fn.blocks.size();
    std::unordered_map<uint32_t, DefSite> definitions;
    for (size_t bIdx = 0; bIdx < blockCount; ++bIdx) {
        const SSABasicBlock& bb = fn.blocks[bIdx];
        if ((bb.id != bIdx) || bb.instructions.empty()) {
            return emitVerifierError(diag, "Invalid or empty SSA basic block");
        }
        if (!verifyBlockInstructions(bb, blockCount, definitions, diag)) {
            return false;
        }
    }
    return verifyOperandDominance(fn, definitions, diag);
}

} // namespace

bool SSAVerifier::verify(const SSAModule& module, compiler::diag::DiagnosticsEngine& diag)
{
    if (!verifyGlobals(module, diag)) {
        return false;
    }
    for (const SSAFunction& fn : module.functions) {
        if (!verifyFunction(fn, diag)) {
            return false;
        }
    }
    return true;
}

} // namespace compiler::ssa
