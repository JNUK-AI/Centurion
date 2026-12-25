/**
 * @file SSAOptimizerInternal.hpp
 * @brief Internal shared declarations for split SSA optimisation pass translation units.
 */
#pragma once

#include "compiler/ssa/SSAOptimizer.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

/// @cond INTERNAL
namespace compiler::ssa {
namespace detail {

/**
 * @brief Scalar slot discovery results for Mem2Reg promotion.
 */
struct Mem2RegAnalysis {
    std::unordered_set<uint32_t> scalarSlots; ///< Promotable non-escaping scalar Alloca ids.
    std::unordered_map<uint32_t, std::unordered_set<uint32_t>> slotBlocks; ///< Blocks touching each slot.
};

/**
 * @brief Mutable constant-propagation tables for one function pass.
 */
struct ConstFoldState {
    /**
     * @brief Construct constant-folding state bound to an optimisation stats counter.
     * @param statsRef Statistics accumulator incremented during folding.
     */
    explicit ConstFoldState(SSAOptStats& statsRef)
        : stats(statsRef)
    {
    }

    std::unordered_map<uint32_t, int64_t> constValues; ///< Folded integer constants by SSA id.
    std::unordered_map<uint32_t, double> constFloats; ///< Folded floating-point constants by SSA id.
    std::unordered_map<uint32_t, uint32_t> replacements; ///< Value forwarding map.
    SSAOptStats& stats; ///< Optimisation statistics sink.
    bool changed { false }; ///< True when any instruction was simplified.
};

/**
 * @brief Input operands and signedness for integer constant folding.
 */
struct IntBinaryInputs {
    int64_t lv { 0 }; ///< Left-hand constant value.
    int64_t rv { 0 }; ///< Right-hand constant value.
    bool isUnsigned { false }; ///< True for unsigned semantics.
};

/**
 * @brief Result wrapper for integer constant evaluation helpers.
 */
struct IntFoldResult {
    bool ok { false }; ///< True when folding succeeded.
    int64_t value { 0 }; ///< Folded integer value.
};

/**
 * @brief Result wrapper for floating-point constant evaluation helpers.
 */
struct FloatFoldResult {
    bool ok { false }; ///< True when folding succeeded.
    double value { 0.0 }; ///< Folded floating-point value.
};

/**
 * @brief Result wrapper for boolean constant evaluation helpers.
 */
struct BoolFoldResult {
    bool ok { false }; ///< True when folding succeeded.
    bool value { false }; ///< Folded boolean value.
};

/**
 * @brief Result wrapper for cloning a callee body into a caller block.
 */
struct InlineCloneResult {
    bool hasReturnVal { false }; ///< True if the callee returned a value.
    uint32_t returnMappedId { 0 }; ///< Remapped SSA value id returned by the callee.
};

/**
 * @brief Mutable state shared while inlining leaf calls inside one caller function.
 */
struct InlineCallerState {
    /**
     * @brief Construct per-caller inlining state.
     * @param callerRef Caller function receiving cloned instructions.
     * @param copiesRef Eligible leaf callee snapshots.
     * @param statsRef Optimisation statistics sink.
     */
    InlineCallerState(
        SSAFunction& callerRef, const std::unordered_map<std::string, SSAFunction>& copiesRef, SSAOptStats& statsRef)
        : caller(callerRef)
        , calleeCopies(copiesRef)
        , stats(statsRef)
    {
    }

    SSAFunction& caller; ///< Caller function receiving cloned instructions.
    const std::unordered_map<std::string, SSAFunction>& calleeCopies; ///< Eligible leaf callee snapshots.
    std::unordered_map<uint32_t, uint32_t> replacements; ///< Replaced call result value ids.
    SSAOptStats& stats; ///< Optimisation statistics sink.
    bool changed { false }; ///< True if at least one call was inlined.
};

/**
 * @brief Follow a value replacement map with path flattening.
 * @param map Map from old SSA value id to replacement SSA value id.
 * @param id SSA value id to resolve.
 * @return Final canonical SSA value id.
 */
uint32_t resolveReplacement(const std::unordered_map<uint32_t, uint32_t>& map, uint32_t id);

/**
 * @brief Apply an SSA value replacement map to every instruction operand in a function.
 * @param fn Target SSAFunction.
 * @param replacements Map from replaced SSA id to canonical SSA id.
 */
void rewriteOperands(SSAFunction& fn, const std::unordered_map<uint32_t, uint32_t>& replacements);

/**
 * @brief Promote non-escaped scalar Alloca slots into direct SSA values.
 * @param fn Target SSAFunction to transform.
 * @param stats Optimisation counters to increment.
 * @return True if any instruction changed.
 */
bool runMem2RegImpl(SSAFunction& fn, SSAOptStats& stats);

/**
 * @brief Fold constant arithmetic, casts, algebraic identities, and constant branches.
 * @param fn Target SSAFunction to transform.
 * @param stats Optimisation counters to increment.
 * @return True if any instruction changed.
 */
bool runConstFoldImpl(SSAFunction& fn, SSAOptStats& stats);

/**
 * @brief Deduplicate pure redundant instructions within each basic block.
 * @param fn Target SSAFunction to transform.
 * @param stats Optimisation counters to increment.
 * @return True if any instruction changed.
 */
bool runLocalCSEImpl(SSAFunction& fn, SSAOptStats& stats);

/**
 * @brief Inline small single-block leaf functions at direct Call sites.
 * @param module Target SSAModule containing callers and callees.
 * @param stats Optimisation counters to increment.
 * @return True if any call site was inlined.
 */
bool runInlineImpl(SSAModule& module, SSAOptStats& stats);

/**
 * @brief Remove unused side-effect-free SSA instructions.
 * @param fn Target SSAFunction to transform.
 * @param stats Optimisation counters to increment.
 * @return True if any instruction was removed.
 */
bool runDCEImpl(SSAFunction& fn, SSAOptStats& stats);

/**
 * @brief Prune unreachable basic blocks and rebuild CFG predecessor/successor lists.
 * @param fn Target SSAFunction to transform.
 * @param stats Optimisation counters to increment.
 * @return True if any block was removed or merged.
 */
bool runCFGSimplifyImpl(SSAFunction& fn, SSAOptStats& stats);

} // namespace detail
} // namespace compiler::ssa
/// @endcond
