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

/// @brief Verify vector growth, span::subspan bounds, and 2D row-major mdspan indexing.
static void verifyContiguousStdlibInvariants()
{
    // vector push_back preserves size <= capacity after geometric growth.
    const uint32_t size = __VERIFIER_nondet_uint();
    const uint32_t cap = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(cap <= 1024U && size <= cap);
    const uint32_t newCap = (size == cap) ? ((cap == 0U) ? 1U : (cap * 2U)) : cap;
    const uint32_t newSize = size + 1U;
    CENTURION_VERIFY_ASSERT(newSize <= newCap);

    // span::subspan(offset, count) lies within [0, size].
    const uint32_t offset = __VERIFIER_nondet_uint();
    const uint32_t count = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(offset <= size && count <= (size - offset));
    CENTURION_VERIFY_ASSERT(offset + count <= size);

    // 2D row-major mdspan index i * ext1 + j is strictly below ext0 * ext1.
    const uint32_t ext0 = __VERIFIER_nondet_uint();
    const uint32_t ext1 = __VERIFIER_nondet_uint();
    const uint32_t i = __VERIFIER_nondet_uint();
    const uint32_t j = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(ext0 >= 1U && ext0 <= 64U && ext1 >= 1U && ext1 <= 64U);
    CENTURION_VERIFY_ASSUME(i < ext0 && j < ext1);
    const uint32_t linear = i * ext1 + j;
    CENTURION_VERIFY_ASSERT(linear < (ext0 * ext1));
}

/// @brief Bounded model checking entry point for contiguous container/view invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyContiguousStdlibInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
