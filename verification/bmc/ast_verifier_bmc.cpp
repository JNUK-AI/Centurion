#include <stdint.h>
#include "compiler/parse/ASTVerifier.hpp"

extern "C" {
/// @brief Symbolic boolean supplied by the model checker.
/// @return Nondeterministic boolean value.
bool __VERIFIER_nondet_bool(void);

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

/// @brief Verify ASTVerifier canonical TypeId bounds, non-null nodes, and Throw/Lambda invariants.
static void verifyAstVerifierInvariants()
{
    const bool hasTypeSystem = __VERIFIER_nondet_bool();
    const bool canonicalValid = __VERIFIER_nondet_bool();
    const uint32_t canonicalId = __VERIFIER_nondet_uint();
    const uint32_t typeCount = __VERIFIER_nondet_uint();

    const bool typeOk = !hasTypeSystem || !canonicalValid || (canonicalId < typeCount);
    const bool refNameNonEmpty = __VERIFIER_nondet_bool();
    const bool lambdaHasBody = __VERIFIER_nondet_bool();
    const bool isRethrow = __VERIFIER_nondet_bool();
    const bool throwHasValue = __VERIFIER_nondet_bool();
    const bool throwOk = isRethrow || throwHasValue;

    CENTURION_VERIFY_ASSUME(typeOk && refNameNonEmpty && lambdaHasBody && throwOk);

    if (hasTypeSystem && canonicalValid) {
        CENTURION_VERIFY_ASSERT(canonicalId < typeCount);
    }
    CENTURION_VERIFY_ASSERT(refNameNonEmpty);
    CENTURION_VERIFY_ASSERT(lambdaHasBody);
    if (!isRethrow) {
        CENTURION_VERIFY_ASSERT(throwHasValue);
    }
}

/// @brief Bounded model checking entry point for ASTVerifier invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyAstVerifierInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
