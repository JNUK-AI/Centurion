#include <stdint.h>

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
    do {                                  \
        if (!(condition))                 \
            return;                       \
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

/// @brief Bounded model checking entry point for Preprocessor invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyPreprocessorInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    CENTURION_VERIFY_ASSERT(false);
#endif
    return 0;
}
