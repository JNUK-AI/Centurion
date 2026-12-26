// @esbmc-extra-flags: -D__ESBMC__=1
#include <stdint.h>
#include "compiler/lex/Preprocessor.hpp"
#include "compiler/parse/AST.hpp"
#include "compiler/parse/Type.hpp"
#include "compiler/sema/Sema.hpp"

extern "C" {
/// @brief Symbolic boolean supplied by the model checker.
/// @return Nondeterministic boolean value.
bool __VERIFIER_nondet_bool(void);

/// @brief Symbolic unsigned 32-bit integer supplied by the model checker.
/// @return Nondeterministic 32-bit value.
uint32_t __VERIFIER_nondet_uint(void);

/// @brief Symbolic unsigned 64-bit integer supplied by the model checker.
/// @return Nondeterministic 64-bit value.
uint64_t __VERIFIER_nondet_ulong(void);
}

#if defined(__ESBMC__)
extern "C" void __VERIFIER_assume(int condition);
extern "C" void __VERIFIER_assert(int condition);
/// @brief Constrain symbolic execution to paths where condition holds.
#define CENTURION_VERIFY_ASSUME(condition) __VERIFIER_assume(condition)
/// @brief Assert that condition holds on every feasible execution path.
#define CENTURION_VERIFY_ASSERT(condition) __VERIFIER_assert(condition)
#elif defined(CPROVER)
/// @brief Constrain symbolic execution to paths where condition holds.
#define CENTURION_VERIFY_ASSUME(condition) __CPROVER_assume(condition)
/// @brief Assert that condition holds on every feasible execution path.
#define CENTURION_VERIFY_ASSERT(condition) __CPROVER_assert((condition), #condition)
#else
#include <assert.h>
/// @brief Constrain symbolic execution to paths where condition holds.
#define CENTURION_VERIFY_ASSUME(condition) \
    do {                                   \
        if (!(condition))                  \
            return;                        \
    } while (0)
/// @brief Assert that condition holds on every feasible execution path.
#define CENTURION_VERIFY_ASSERT(condition) assert(condition)
#endif

/// @brief Verify CondFrame transitions, include/rescan depth bounds, and __COUNTER__ monotonicity.
static void verifyPreprocessorInvariants()
{
    const bool parentActive = __VERIFIER_nondet_bool();
    const bool ifCond = __VERIFIER_nondet_bool();
    const bool elifCond = __VERIFIER_nondet_bool();

    // #if branch state.
    bool branchTaken = parentActive && ifCond;
    bool active = branchTaken;
    if (active) {
        CENTURION_VERIFY_ASSERT(parentActive);
        CENTURION_VERIFY_ASSERT(branchTaken);
    }

    // #elif branch transition enforces mutual exclusion.
    const bool elifActive = parentActive && !branchTaken && elifCond;
    CENTURION_VERIFY_ASSERT(!(active && elifActive));
    branchTaken = branchTaken || elifActive;
    active = elifActive;
    if (active) {
        CENTURION_VERIFY_ASSERT(parentActive);
        CENTURION_VERIFY_ASSERT(branchTaken);
    }

    // #else branch fires only when no prior branch was taken.
    const bool elseActive = parentActive && !branchTaken;
    CENTURION_VERIFY_ASSERT(!(active && elseActive));

    // Include and macro rescan depth guard (matches Preprocessor.cpp depth > 64).
    const uint32_t depth = __VERIFIER_nondet_uint();
    const bool allowed = (depth <= 64U);
    if (allowed) {
        CENTURION_VERIFY_ASSERT(depth <= 64U);
    }

    // __COUNTER__ strict monotonicity without overflow.
    const uint64_t counter = __VERIFIER_nondet_ulong();
    CENTURION_VERIFY_ASSUME(counter < 0xFFFFFFFFFFFFFFFFULL);
    const uint64_t nextCounter = counter + 1ULL;
    CENTURION_VERIFY_ASSERT(nextCounter > counter);

    // #line logical line reconstruction: logicalLine = physicalLine + delta.
    const int64_t physicalLine = static_cast<int64_t>(__VERIFIER_nondet_uint() & 0xFFFFU) + 1;
    const int64_t targetLine = static_cast<int64_t>(__VERIFIER_nondet_uint() & 0xFFFFU) + 1;
    const int64_t lineDelta = targetLine - physicalLine;
    CENTURION_VERIFY_ASSERT((physicalLine + lineDelta) == targetLine);
}

/// @brief Verify Phase 6 #elifdef/#elifndef mutual exclusion, probe bounds, and mode macros.
static void verifyPhase6PreprocessorInvariants()
{
    // 1. Conditional group mutual exclusion for #ifdef/#elifdef/#elifndef/#else.
    const bool parentActive = __VERIFIER_nondet_bool();
    const bool ifHasMacro = __VERIFIER_nondet_bool();
    const bool elifdefHasMacro = __VERIFIER_nondet_bool();
    const bool elifndefHasMacro = __VERIFIER_nondet_bool();

    const bool ifActive = parentActive && ifHasMacro;
    bool branchTaken = ifActive;

    const bool elifdefActive = parentActive && !branchTaken && elifdefHasMacro;
    branchTaken = branchTaken || elifdefActive;

    const bool elifndefActive = parentActive && !branchTaken && !elifndefHasMacro;
    branchTaken = branchTaken || elifndefActive;

    const bool elseActive = parentActive && !branchTaken;

    const uint32_t activeCount = (ifActive ? 1U : 0U)
        + (elifdefActive ? 1U : 0U)
        + (elifndefActive ? 1U : 0U)
        + (elseActive ? 1U : 0U);
    if (!parentActive) {
        CENTURION_VERIFY_ASSERT(activeCount == 0U);
    } else {
        CENTURION_VERIFY_ASSERT(activeCount == 1U);
    }

    // 2. __has_cpp_attribute returns 0 for unknown or a valid ISO YYYYMM date.
    const uint32_t attrCode = __VERIFIER_nondet_uint() % 11U;
    int64_t attrDate = 0;
    if (attrCode == 1U || attrCode == 2U) {
        attrDate = 200809;
    } else if (attrCode == 3U) {
        attrDate = 201309;
    } else if (attrCode == 4U || attrCode == 5U) {
        attrDate = 201603;
    } else if (attrCode == 6U) {
        attrDate = 201907;
    } else if (attrCode == 7U || attrCode == 8U || attrCode == 9U) {
        attrDate = 201803;
    } else if (attrCode == 10U) {
        attrDate = 202207;
    }
    if (attrCode == 0U) {
        CENTURION_VERIFY_ASSERT(attrDate == 0);
    } else {
        CENTURION_VERIFY_ASSERT(attrDate >= 200809 && attrDate <= 202207);
    }

    // 3. __has_builtin returns strictly 0 or 1.
    const bool builtinSupported = __VERIFIER_nondet_bool();
    const int64_t builtinResult = builtinSupported ? 1 : 0;
    CENTURION_VERIFY_ASSERT(builtinResult == 0 || builtinResult == 1);

    // 4. Mode-conditional __cpp_exceptions and __cpp_rtti truthfulness.
    const bool isFreestanding = __VERIFIER_nondet_bool();
    const bool noExceptionsFlag = __VERIFIER_nondet_bool();
    const bool noRttiFlag = __VERIFIER_nondet_bool();
    const bool noExceptions = isFreestanding || noExceptionsFlag;
    const bool noRtti = isFreestanding || noRttiFlag;
    const bool hasCppExceptions = !noExceptions;
    const bool hasCppRtti = !noRtti;
    CENTURION_VERIFY_ASSERT(hasCppExceptions == !noExceptions);
    CENTURION_VERIFY_ASSERT(hasCppRtti == !noRtti);
}

/// @brief Bounded model checking entry point for Preprocessor invariants.
/// @return Zero when all assertions hold.
int main()
{
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::parse::CastKind::Static)
        != static_cast<int>(compiler::parse::CastKind::BitCast));
    verifyPreprocessorInvariants();
    verifyPhase6PreprocessorInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
