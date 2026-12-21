/**
 * @file SSAVerifier.cpp
 * @brief Dominance, single-definition, and terminator verifier for SSA modules.
 */
#include "compiler/ssa/SSAVerifier.hpp"

#include <unordered_map>
#include <vector>

namespace compiler {

namespace {

    /**
     * @brief Check if an SSA opcode terminates a basic block.
     * @param op Instruction opcode.
     * @return True for Return, Branch, and CondBranch.
     */
    bool isTerminator(SSAOpcode op)
    {
        return op == SSAOpcode::Return || op == SSAOpcode::Branch || op == SSAOpcode::CondBranch || op == SSAOpcode::Resume;
    }

    /**
     * @brief Compute reachable blocks and block dominance matrix from entry block 0.
     * @param fn SSA function to inspect.
     * @param outReachable Reachability vector indexed by block id.
     * @param outDom Dominance matrix where outDom[b][d] is true when d dominates b.
     */
    void computeDominators(
        const SSAFunction& fn,
        std::vector<bool>& outReachable,
        std::vector<std::vector<bool>>& outDom)
    {
        const size_t n = fn.blocks.size();
        outReachable.assign(n, false);
        if (n == 0) {
            return;
        }

        // Reachability DFS from entry block 0.
        std::vector<uint32_t> stack { 0 };
        outReachable[0] = true;
        std::vector<std::vector<uint32_t>> preds(n);

        while (!stack.empty()) {
            const uint32_t b = stack.back();
            stack.pop_back();
            if (fn.blocks[b].instructions.empty()) {
                continue;
            }
            for (const SSAInstruction& inst : fn.blocks[b].instructions) {
                if ((inst.opcode == SSAOpcode::Call || inst.opcode == SSAOpcode::CallIndirect)
                    && inst.unwindBlock < n) {
                    preds[inst.unwindBlock].push_back(b);
                    if (!outReachable[inst.unwindBlock]) {
                        outReachable[inst.unwindBlock] = true;
                        stack.push_back(inst.unwindBlock);
                    }
                }
            }
            const SSAInstruction& term = fn.blocks[b].instructions.back();
            auto addSucc = [&](uint32_t target) {
                if (target < n) {
                    preds[target].push_back(b);
                    if (!outReachable[target]) {
                        outReachable[target] = true;
                        stack.push_back(target);
                    }
                }
            };
            if (term.opcode == SSAOpcode::Branch) {
                addSucc(term.targetBlockA);
            } else if (term.opcode == SSAOpcode::CondBranch) {
                addSucc(term.targetBlockA);
                addSucc(term.targetBlockB);
            }
        }

        // Standard iterative dataflow dominator calculation over reachable blocks.
        outDom.assign(n, std::vector<bool>(n, true));
        for (size_t j = 0; j < n; ++j) {
            outDom[0][j] = (j == 0);
        }

        bool changed = true;
        while (changed) {
            changed = false;
            for (size_t b = 1; b < n; ++b) {
                if (!outReachable[b]) {
                    continue;
                }
                std::vector<bool> nextDom(n, true);
                bool firstPred = true;
                for (uint32_t p : preds[b]) {
                    if (!outReachable[p]) {
                        continue;
                    }
                    if (firstPred) {
                        nextDom = outDom[p];
                        firstPred = false;
                    } else {
                        for (size_t k = 0; k < n; ++k) {
                            nextDom[k] = nextDom[k] && outDom[p][k];
                        }
                    }
                }
                if (firstPred) {
                    nextDom.assign(n, false);
                }
                nextDom[b] = true;
                if (nextDom != outDom[b]) {
                    outDom[b] = std::move(nextDom);
                    changed = true;
                }
            }
        }
    }

} // namespace

bool SSAVerifier::verify(const SSAModule& module, DiagnosticsEngine& diag)
{
    for (const SSAGlobal& global : module.globals) {
        if (global.symbolName.empty() || global.alignBytes == 0) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Invalid SSA global declaration");
            return false;
        }
    }

    for (const SSAFunction& fn : module.functions) {
        if (fn.symbolName.empty()) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Empty SSA function symbol");
            return false;
        }
        if (!fn.hasBody) {
            continue;
        }
        if (fn.blocks.empty()) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Defined SSA function has no blocks");
            return false;
        }

        const size_t blockCount = fn.blocks.size();
        struct DefSite {
            uint32_t blockId;
            size_t instIndex;
        };
        std::unordered_map<uint32_t, DefSite> definitions;

        // Pass 1: Verify terminators, branch targets, and SSA single-definition invariant.
        for (size_t bIdx = 0; bIdx < blockCount; ++bIdx) {
            const SSABasicBlock& bb = fn.blocks[bIdx];
            if (bb.id != bIdx || bb.instructions.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Invalid or empty SSA basic block");
                return false;
            }

            for (size_t iIdx = 0; iIdx < bb.instructions.size(); ++iIdx) {
                const SSAInstruction& inst = bb.instructions[iIdx];
                const bool term = isTerminator(inst.opcode);
                const bool isLast = (iIdx + 1) == bb.instructions.size();
                if (term && !isLast) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Terminator before end of SSA block");
                    return false;
                }
                if (!term && isLast) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "SSA block lacks terminator");
                    return false;
                }

                if (inst.opcode == SSAOpcode::Branch && inst.targetBlockA >= blockCount) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Branch target out of range");
                    return false;
                }
                if (inst.opcode == SSAOpcode::CondBranch
                    && (inst.targetBlockA >= blockCount || inst.targetBlockB >= blockCount)) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "CondBranch target out of range");
                    return false;
                }
                if ((inst.opcode == SSAOpcode::LoadMem || inst.opcode == SSAOpcode::Cast || inst.opcode == SSAOpcode::AddrOf)
                    && inst.operands.empty()) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "SSA instruction lacks required source operand");
                    return false;
                }
                if (inst.opcode == SSAOpcode::StoreMem && inst.operands.size() < 2) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "StoreMem lacks address or value operand");
                    return false;
                }
                if (inst.opcode == SSAOpcode::GlobalAddr && inst.callee.empty()) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "GlobalAddr lacks target symbol");
                    return false;
                }
                if (inst.opcode == SSAOpcode::CallIndirect && inst.operands.empty()) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "CallIndirect lacks target address operand");
                    return false;
                }
                if (inst.opcode == SSAOpcode::DynCast && (inst.operands.empty() || inst.callee.empty())) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "DynCast lacks operand or RTTI target");
                    return false;
                }
                if ((inst.opcode == SSAOpcode::Call || inst.opcode == SSAOpcode::CallIndirect)
                    && inst.unwindBlock != 0xFFFFFFFFu && inst.unwindBlock >= blockCount) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Call unwindBlock out of range");
                    return false;
                }
                if (inst.opcode == SSAOpcode::Resume && inst.operands.empty()) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Resume lacks exception operand");
                    return false;
                }
                if (inst.opcode == SSAOpcode::VaStart && inst.operands.empty()) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "VaStart lacks va_list address");
                    return false;
                }
                if (inst.opcode == SSAOpcode::AtomicLoad && inst.operands.empty()) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "AtomicLoad lacks pointer operand");
                    return false;
                }
                if ((inst.opcode == SSAOpcode::AtomicStore || inst.opcode == SSAOpcode::AtomicExchange
                        || inst.opcode == SSAOpcode::AtomicFetchAdd)
                    && inst.operands.size() < 2u) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Atomic operation lacks pointer or value operand");
                    return false;
                }
                if (inst.opcode == SSAOpcode::AtomicCompareExchange && inst.operands.size() < 3u) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "AtomicCompareExchange lacks required operands");
                    return false;
                }
                if (inst.opcode == SSAOpcode::Param && !inst.hasResult && inst.operands.empty()) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Aggregate Param lacks slot operand");
                    return false;
                }
                if (inst.opcode == SSAOpcode::InlineAsm && inst.asmData.asmTemplate.empty()
                    && !inst.asmData.isVolatile && inst.asmData.clobbers.empty()) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "InlineAsm lacks assembly template");
                    return false;
                }

                if (inst.hasResult) {
                    if (inst.id == 0 || !definitions.emplace(inst.id, DefSite { bb.id, iIdx }).second) {
                        diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Duplicate or zero SSA value id");
                        return false;
                    }
                }
            }
        }

        // Pass 2: Verify dominance for every operand use in reachable blocks.
        std::vector<bool> reachable;
        std::vector<std::vector<bool>> dom;
        computeDominators(fn, reachable, dom);

        for (size_t bIdx = 0; bIdx < blockCount; ++bIdx) {
            if (!reachable[bIdx]) {
                continue;
            }
            const SSABasicBlock& bb = fn.blocks[bIdx];
            for (size_t iIdx = 0; iIdx < bb.instructions.size(); ++iIdx) {
                const SSAInstruction& inst = bb.instructions[iIdx];
                for (uint32_t opId : inst.operands) {
                    const auto defIt = definitions.find(opId);
                    if (defIt == definitions.end()) {
                        diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Use of undefined SSA value");
                        return false;
                    }
                    const DefSite& def = defIt->second;
                    if (def.blockId == bb.id) {
                        if (def.instIndex >= iIdx) {
                            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "SSA use precedes definition");
                            return false;
                        }
                    } else if (!dom[bb.id][def.blockId]) {
                        diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "SSA definition does not dominate use");
                        return false;
                    }
                }
            }
        }
    }
    return true;
}

} // namespace compiler
