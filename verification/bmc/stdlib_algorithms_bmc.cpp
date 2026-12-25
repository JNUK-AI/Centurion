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

/// @brief Verify clamp, min/max, lower_bound midpoint, and overflow-free midpoint invariants.
static void verifyAlgorithmsStdlibInvariants()
{
    // clamp(v, lo, hi) always lies inside [lo, hi] when lo <= hi.
    const uint32_t v = __VERIFIER_nondet_uint();
    const uint32_t lo = __VERIFIER_nondet_uint();
    const uint32_t hi = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(lo <= hi);
    const uint32_t clamped = (v < lo) ? lo : ((v > hi) ? hi : v);
    CENTURION_VERIFY_ASSERT(clamped >= lo && clamped <= hi);

    // min <= max for all unsigned values.
    const uint32_t a = __VERIFIER_nondet_uint();
    const uint32_t b = __VERIFIER_nondet_uint();
    const uint32_t mn = (a < b) ? a : b;
    const uint32_t mx = (a < b) ? b : a;
    CENTURION_VERIFY_ASSERT(mn <= mx);

    // Overflow-free lower_bound midpoint strictly lies in [lo, hi) when lo < hi.
    if (lo < hi) {
        const uint32_t mid = lo + ((hi - lo) >> 1U);
        CENTURION_VERIFY_ASSERT(mid >= lo && mid < hi);
    }

    // Overflow-free std::midpoint(a, b) lies between min(a, b) and max(a, b).
    const uint32_t mp = (a <= b) ? (a + ((b - a) >> 1U)) : (a - ((a - b) >> 1U));
    CENTURION_VERIFY_ASSERT(mp >= mn && mp <= mx);
}

/// @brief Bounded model checking entry point for <algorithm> and <numeric> invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyAlgorithmsStdlibInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
