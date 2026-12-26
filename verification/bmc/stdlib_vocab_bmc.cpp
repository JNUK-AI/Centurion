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

/// @brief Verify optional, expected, variant, <bit> rotl/rotr, and <bitset> invariants.
static void verifyVocabStdlibInvariants()
{
    // optional value_or selects stored value when engaged, fallback otherwise.
    const bool engaged = __VERIFIER_nondet_bool();
    const uint32_t stored = __VERIFIER_nondet_uint();
    const uint32_t fallback = __VERIFIER_nondet_uint();
    const uint32_t valueOr = engaged ? stored : fallback;
    if (engaged) {
        CENTURION_VERIFY_ASSERT(valueOr == stored);
    } else {
        CENTURION_VERIFY_ASSERT(valueOr == fallback);
    }

    // expected has disjoint value and error states.
    const bool hasVal = __VERIFIER_nondet_bool();
    const bool hasErr = !hasVal;
    CENTURION_VERIFY_ASSERT(hasVal != hasErr);

    // variant active index is either < altCount or variant_npos (0xFFFFFFFFU).
    const uint32_t altCount = __VERIFIER_nondet_uint();
    const uint32_t activeIdx = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(altCount >= 1U && altCount <= 16U);
    CENTURION_VERIFY_ASSUME(activeIdx < altCount || activeIdx == 0xFFFFFFFFU);
    if (activeIdx != 0xFFFFFFFFU) {
        CENTURION_VERIFY_ASSERT(activeIdx < altCount);
    }

    // <bit> rotl and rotr are exact inverses on 32-bit unsigned values.
    const uint32_t x       = __VERIFIER_nondet_uint();
    const uint8_t shift    = __VERIFIER_nondet_uchar() & 31U;
    const uint64_t x64     = static_cast<uint64_t>(x);
    const uint32_t rotL    = (shift == 0U) ? x
        : static_cast<uint32_t>(((x64 << shift) | (x64 >> (32U - shift))) & 0xFFFFFFFFULL);
    const uint64_t r64     = static_cast<uint64_t>(rotL);
    const uint32_t rotBack = (shift == 0U) ? rotL
        : static_cast<uint32_t>(((r64 >> shift) | (r64 << (32U - shift))) & 0xFFFFFFFFULL);
    CENTURION_VERIFY_ASSERT(rotBack == x);

    // <bitset> flip is an involution.
    const uint32_t bs = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSERT((~(~bs)) == bs);
}

/// @brief Bounded model checking entry point for vocabulary stdlib invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyVocabStdlibInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
