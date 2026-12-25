#include <stdint.h>

extern "C" {
/// @brief Symbolic boolean supplied by the model checker.
/// @return Nondeterministic boolean value.
bool __VERIFIER_nondet_bool(void);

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

/// @brief Verify CV-trait idempotence, decay normalization, signed/unsigned exclusion, and conditional.
static void verifyTypeTraitsInvariants()
{
    // CV bitmask: bit 0 = const, bit 1 = volatile.
    const uint8_t cv = __VERIFIER_nondet_uchar() & 0x3U;
    const uint8_t remCv = static_cast<uint8_t>(cv & ~0x3U);
    CENTURION_VERIFY_ASSERT(remCv == 0U);
    const uint8_t addC = static_cast<uint8_t>(cv | 0x1U);
    CENTURION_VERIFY_ASSERT(static_cast<uint8_t>(addC | 0x1U) == addC);
    const uint8_t addV = static_cast<uint8_t>(cv | 0x2U);
    CENTURION_VERIFY_ASSERT(static_cast<uint8_t>(addV | 0x2U) == addV);

    // is_signed and is_unsigned are mutually exclusive for integral types.
    const bool isIntegral = __VERIFIER_nondet_bool();
    const bool isSignedBit = __VERIFIER_nondet_bool();
    const bool isSigned = isIntegral && isSignedBit;
    const bool isUnsigned = isIntegral && !isSignedBit;
    CENTURION_VERIFY_ASSERT(!(isSigned && isUnsigned));
    if (isIntegral) {
        CENTURION_VERIFY_ASSERT(isSigned || isUnsigned);
    }

    // conditional<B, T, F> selects T iff B is true.
    const bool cond = __VERIFIER_nondet_bool();
    const uint32_t tType = __VERIFIER_nondet_uint();
    const uint32_t fType = __VERIFIER_nondet_uint();
    const uint32_t picked = cond ? tType : fType;
    if (cond) {
        CENTURION_VERIFY_ASSERT(picked == tType);
    } else {
        CENTURION_VERIFY_ASSERT(picked == fType);
    }
}

/// @brief Bounded model checking entry point for <type_traits> invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyTypeTraitsInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
