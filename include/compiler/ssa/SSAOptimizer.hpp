/**
 * @file SSAOptimizer.hpp
 * @brief Multi-pass SSA optimisation pipeline (Mem2Reg, Constant Folding, Inlining, CSE, DCE, CFG Simplify).
 */
#pragma once

#include "compiler/ssa/SSA.hpp"

#include <cstdint>

namespace compiler::ssa {

/**
 * @brief Cumulative rewrite counters recorded during SSA optimisation passes.
 * @satisfies REQ-ARCH-OPT-01-L01
 */
struct SSAOptStats {
    uint32_t promotedAllocas { 0 }; ///< Stack slots promoted to SSA registers by Mem2Reg.
    uint32_t foldedConstants { 0 }; ///< Expressions or branches simplified at compile time.
    uint32_t inlinedCalls { 0 }; ///< Call sites replaced by callee SSA bodies.
    uint32_t cseEliminated { 0 }; ///< Redundant local instructions removed by CSE.
    uint32_t eliminatedInstructions { 0 }; ///< Dead instructions removed by DCE.
    uint32_t removedBlocks { 0 }; ///< Unreachable basic blocks dropped by CFG simplification.
};

/**
 * @brief Runs optimising transformations on a verified SSAModule while preserving dominance.
 * @satisfies REQ-ARCH-OPT-01-L01
 */
class SSAOptimizer {
public:
    /**
     * @brief Optimise an SSAModule in place at the requested optimisation level.
     * @param module Verified SSAModule to optimise.
     * @param level Optimisation level (O0, O1, or O2).
     * @return Summary counts of applied optimisations.
     * @satisfies REQ-ARCH-OPT-01-L01
     */
    static SSAOptStats optimize(SSAModule& module, compiler::target::OptLevel level);

private:
    /**
     * @brief Promote non-escaped scalar Alloca slots into direct SSA values.
     * @param fn Target SSAFunction to transform.
     * @param stats Optimisation counters to increment.
     * @return True if any instruction changed.
     * @satisfies REQ-ARCH-OPT-01-L01
     */
    static bool runMem2Reg(SSAFunction& fn, SSAOptStats& stats);

    /**
     * @brief Fold constant arithmetic, casts, algebraic identities, and constant branches.
     * @param fn Target SSAFunction to transform.
     * @param stats Optimisation counters to increment.
     * @return True if any instruction changed.
     * @satisfies REQ-ARCH-OPT-01-L01
     */
    static bool runConstFold(SSAFunction& fn, SSAOptStats& stats);

    /**
     * @brief Deduplicate pure redundant instructions within each basic block.
     * @param fn Target SSAFunction to transform.
     * @param stats Optimisation counters to increment.
     * @return True if any instruction changed.
     * @satisfies REQ-ARCH-OPT-01-L01
     */
    static bool runLocalCSE(SSAFunction& fn, SSAOptStats& stats);

    /**
     * @brief Inline small single-block leaf functions at direct Call sites.
     * @param module Target SSAModule containing callers and callees.
     * @param stats Optimisation counters to increment.
     * @return True if any call site was inlined.
     * @satisfies REQ-ARCH-OPT-01-L01
     */
    static bool runInline(SSAModule& module, SSAOptStats& stats);

    /**
     * @brief Remove unused side-effect-free SSA instructions.
     * @param fn Target SSAFunction to transform.
     * @param stats Optimisation counters to increment.
     * @return True if any instruction was removed.
     * @satisfies REQ-ARCH-OPT-01-L02
     */
    static bool runDCE(SSAFunction& fn, SSAOptStats& stats);

    /**
     * @brief Prune unreachable basic blocks and rebuild CFG predecessor/successor lists.
     * @param fn Target SSAFunction to transform.
     * @param stats Optimisation counters to increment.
     * @return True if any block was removed or merged.
     * @satisfies REQ-ARCH-OPT-01-L02
     */
    static bool runCFGSimplify(SSAFunction& fn, SSAOptStats& stats);
};

} // namespace compiler::ssa
