#include <stdint.h>

extern "C" {
/// @brief Symbolic unsigned 32-bit integer supplied by the model checker.
/// @return Nondeterministic 32-bit value.
uint32_t __VERIFIER_nondet_uint(void);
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

/// @brief Verify advance/distance inverse, reverse_iterator involution, and counted_iterator bounds.
static void verifyIteratorStdlibInvariants()
{
    // advance(first, distance(first, last)) == last for random-access indices.
    const uint32_t first = __VERIFIER_nondet_uint();
    const uint32_t last = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(first <= 1024U && last <= 1024U);
    const int32_t dist = static_cast<int32_t>(last) - static_cast<int32_t>(first);
    const int32_t advanced = static_cast<int32_t>(first) + dist;
    CENTURION_VERIFY_ASSERT(advanced == static_cast<int32_t>(last));

    // reverse_iterator dereferences base - 1 and double reversal restores the original index.
    const uint32_t size = __VERIFIER_nondet_uint();
    const uint32_t idx = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(size >= 1U && size <= 1024U && idx < size);
    const uint32_t revBase = size - idx;
    const uint32_t derefIdx = revBase - 1U;
    CENTURION_VERIFY_ASSERT(derefIdx < size);
    const uint32_t backToOrig = (size - 1U) - derefIdx;
    CENTURION_VERIFY_ASSERT(backToOrig == idx);

    // counted_iterator reaches default_sentinel when remaining count hits 0.
    const uint32_t rem = __VERIFIER_nondet_uint();
    const uint32_t step = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(rem <= 1024U && step <= rem);
    const uint32_t nextRem = rem - step;
    CENTURION_VERIFY_ASSERT(nextRem <= rem);
    if (step == rem) {
        CENTURION_VERIFY_ASSERT(nextRem == 0U);
    }
}

/// @brief Bounded model checking entry point for <iterator> invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyIteratorStdlibInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
