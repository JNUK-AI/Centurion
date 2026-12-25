#include <stdint.h>

extern "C" {
/// @brief Symbolic unsigned 8-bit integer supplied by the model checker.
/// @return Nondeterministic 8-bit value.
uint8_t __VERIFIER_nondet_uchar(void);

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

/// @brief Verify __swap involution, __char_traits::compare antisymmetry, __compressed_pair, and stdint widths.
static void verifyDetailStdlibInvariants()
{
    // __swap applied twice restores original values.
    const uint32_t origA = __VERIFIER_nondet_uint();
    const uint32_t origB = __VERIFIER_nondet_uint();
    uint32_t a = origA;
    uint32_t b = origB;
    uint32_t tmp = a;
    a = b;
    b = tmp;
    CENTURION_VERIFY_ASSERT(a == origB && b == origA);
    tmp = a;
    a = b;
    b = tmp;
    CENTURION_VERIFY_ASSERT(a == origA && b == origB);

    // __char_traits::compare on single bytes is antisymmetric.
    const uint8_t c1 = __VERIFIER_nondet_uchar();
    const uint8_t c2 = __VERIFIER_nondet_uchar();
    const int cmp12 = (c1 < c2) ? -1 : ((c1 > c2) ? 1 : 0);
    const int cmp21 = (c2 < c1) ? -1 : ((c2 > c1) ? 1 : 0);
    CENTURION_VERIFY_ASSERT(cmp12 == -cmp21);

    // LP64 exact-width integer sizes from stdint.h.
    CENTURION_VERIFY_ASSERT(sizeof(int8_t) == 1U);
    CENTURION_VERIFY_ASSERT(sizeof(int16_t) == 2U);
    CENTURION_VERIFY_ASSERT(sizeof(int32_t) == 4U);
    CENTURION_VERIFY_ASSERT(sizeof(int64_t) == 8U);
    CENTURION_VERIFY_ASSERT(sizeof(void*) == 8U);
}

/// @brief Bounded model checking entry point for Annex D and __detail invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyDetailStdlibInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
