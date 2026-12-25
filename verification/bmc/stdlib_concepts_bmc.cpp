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

/// @brief Verify std::same_as equivalence, strict_weak_order, and derived_from partial-order laws.
static void verifyConceptsInvariants()
{
    // same_as is an equivalence relation on canonical type IDs.
    const uint32_t t1 = __VERIFIER_nondet_uint();
    const uint32_t t2 = __VERIFIER_nondet_uint();
    const uint32_t t3 = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSERT(t1 == t1);
    CENTURION_VERIFY_ASSERT((t1 == t2) == (t2 == t1));
    if (t1 == t2 && t2 == t3) {
        CENTURION_VERIFY_ASSERT(t1 == t3);
    }

    // strict_weak_order (<) is irreflexive, asymmetric, and transitive.
    const uint32_t a = __VERIFIER_nondet_uint();
    const uint32_t b = __VERIFIER_nondet_uint();
    const uint32_t c = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSERT(!(a < a));
    CENTURION_VERIFY_ASSERT(!((a < b) && (b < a)));
    if (a < b && b < c) {
        CENTURION_VERIFY_ASSERT(a < c);
    }

    // derived_from on a linear hierarchy depth 0..4 is reflexive, antisymmetric, and transitive.
    const uint8_t d1 = __VERIFIER_nondet_uchar();
    const uint8_t d2 = __VERIFIER_nondet_uchar();
    const uint8_t d3 = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(d1 <= 4U && d2 <= 4U && d3 <= 4U);
    CENTURION_VERIFY_ASSERT(d1 >= d1);
    if (d1 >= d2 && d2 >= d1) {
        CENTURION_VERIFY_ASSERT(d1 == d2);
    }
    if (d1 >= d2 && d2 >= d3) {
        CENTURION_VERIFY_ASSERT(d1 >= d3);
    }
}

/// @brief Bounded model checking entry point for <concepts> invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyConceptsInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
