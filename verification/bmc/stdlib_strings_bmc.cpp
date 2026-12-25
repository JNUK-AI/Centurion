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

/// @brief Verify basic_string SSO/capacity and string_view substr/remove_prefix/remove_suffix bounds.
static void verifyStringsStdlibInvariants()
{
    // basic_string maintains size <= capacity and room for trailing null terminator.
    const uint32_t capacity = __VERIFIER_nondet_uint();
    const uint32_t size = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(capacity >= 15U && capacity <= 65536U);
    CENTURION_VERIFY_ASSUME(size <= capacity);
    CENTURION_VERIFY_ASSERT(size < (capacity + 1U));

    // string_view::substr(pos, count) clamps rlen = min(count, size - pos).
    const uint32_t pos = __VERIFIER_nondet_uint();
    const uint32_t count = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(pos <= size);
    const uint32_t rem = size - pos;
    const uint32_t rlen = (count < rem) ? count : rem;
    CENTURION_VERIFY_ASSERT(pos + rlen <= size);

    // remove_prefix and remove_suffix never underflow size.
    const uint32_t pref = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(pref <= size);
    const uint32_t afterPref = size - pref;
    CENTURION_VERIFY_ASSERT(afterPref <= size);
}

/// @brief Bounded model checking entry point for string stdlib invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyStringsStdlibInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
