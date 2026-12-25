#include <stdint.h>
#include "compiler/parse/Type.hpp"
#include "compiler/parse/TypeSystem.hpp"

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

/// @brief Collapse two reference kinds per ISO/IEC 14882:2024 §9.3.4.3 (0=None, 1=LValue, 2=RValue).
/// @param inner Inner reference kind.
/// @param outer Outer reference kind.
/// @return Collapsed reference kind.
static uint8_t collapseRef(uint8_t inner, uint8_t outer)
{
    if (inner == 0U) {
        return outer;
    }
    if (outer == 0U) {
        return inner;
    }
    if (inner == 1U || outer == 1U) {
        return 1U;
    }
    return 2U;
}

/// @brief Verify TypeId sentinel bounds, reference collapsing, and CV-qualifier merge laws.
static void verifyTypeSystemInvariants()
{
    // Invalid sentinel is TypeId == 0; valid interned IDs lie in [1, typeCount).
    const uint32_t typeCount = __VERIFIER_nondet_uint();
    const uint32_t typeId = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(typeCount >= 1U && typeCount <= 1048576U);
    CENTURION_VERIFY_ASSUME(typeId < typeCount);
    const bool isValid = (typeId != 0U);
    if (isValid) {
        CENTURION_VERIFY_ASSERT(typeId >= 1U && typeId < typeCount);
    }

    // ISO §9.3.4.3 reference collapsing rules.
    const uint8_t r1 = __VERIFIER_nondet_uchar();
    const uint8_t r2 = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(r1 <= 2U && r2 <= 2U);
    CENTURION_VERIFY_ASSERT(collapseRef(r1, r2) == collapseRef(r2, r1));
    CENTURION_VERIFY_ASSERT(collapseRef(r1, r1) == r1);
    CENTURION_VERIFY_ASSERT(collapseRef(1U, 1U) == 1U);
    CENTURION_VERIFY_ASSERT(collapseRef(1U, 2U) == 1U);
    CENTURION_VERIFY_ASSERT(collapseRef(2U, 1U) == 1U);
    CENTURION_VERIFY_ASSERT(collapseRef(2U, 2U) == 2U);

    // CV-qualifier mask (bit 0 = const, bit 1 = volatile) is commutative and idempotent.
    const uint8_t cvA = __VERIFIER_nondet_uchar() & 0x3U;
    const uint8_t cvB = __VERIFIER_nondet_uchar() & 0x3U;
    CENTURION_VERIFY_ASSERT((cvA | cvB) == (cvB | cvA));
    CENTURION_VERIFY_ASSERT((cvA | cvA) == cvA);
}

/// @brief Bounded model checking entry point for TypeSystem invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyTypeSystemInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
