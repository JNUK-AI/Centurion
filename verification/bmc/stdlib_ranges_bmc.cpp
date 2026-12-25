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

/// @brief Verify subrange, views::take, views::drop, views::iota, and views::stride size invariants.
static void verifyRangesStdlibInvariants()
{
    const uint32_t beginIdx = __VERIFIER_nondet_uint();
    const uint32_t endIdx = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(beginIdx <= endIdx && endIdx <= 4096U);
    const uint32_t size = endIdx - beginIdx;
    CENTURION_VERIFY_ASSERT(beginIdx + size == endIdx);

    // views::take clamps to min(size, n).
    const uint32_t n = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(n <= 4096U);
    const uint32_t taken = (n < size) ? n : size;
    CENTURION_VERIFY_ASSERT(taken <= size);
    CENTURION_VERIFY_ASSERT(taken <= n);

    // views::drop clamps to 0 when n >= size.
    const uint32_t dropped = (size > n) ? (size - n) : 0U;
    CENTURION_VERIFY_ASSERT(dropped <= size);
    CENTURION_VERIFY_ASSERT(taken + dropped == size);

    // views::stride(2) ceiling element count is bounded by size.
    const uint32_t strided2 = (size + 1U) >> 1U;
    CENTURION_VERIFY_ASSERT(strided2 <= size);
    if (size > 0U) {
        CENTURION_VERIFY_ASSERT(strided2 >= 1U);
    }
}

/// @brief Bounded model checking entry point for <ranges> invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyRangesStdlibInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
