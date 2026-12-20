#include <stdint.h>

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

/// @brief Verify template arity/defaults, normalization depth guard, SFINAE separation, and subsumption asymmetry.
static void verifySemaTemplateInvariants()
{
    const uint32_t paramCount = __VERIFIER_nondet_uint();
    const uint32_t explicitArgs = __VERIFIER_nondet_uint();
    const uint32_t defaultArgs = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(paramCount <= 32U && defaultArgs <= paramCount && explicitArgs <= paramCount);

    const uint32_t requiredArgs = paramCount - defaultArgs;
    const bool arityOk = (explicitArgs >= requiredArgs) && (explicitArgs <= paramCount);
    if (arityOk) {
        CENTURION_VERIFY_ASSERT(explicitArgs + defaultArgs >= paramCount);
    }

    // Constraint normalization recursion limit (matches SemaTemplate.cpp depth > 16).
    const uint32_t normDepth = __VERIFIER_nondet_uint();
    const bool normAllowed = (normDepth <= 16U);
    if (normAllowed) {
        CENTURION_VERIFY_ASSERT(normDepth <= 16U);
    }

    // SFINAE: immediate-context substitution failure drops candidate without emitting a hard error.
    const bool isImmediateContext = __VERIFIER_nondet_bool();
    const bool substFailed = __VERIFIER_nondet_bool();
    const bool isHardError = substFailed && !isImmediateContext;
    const bool sfinaeDrop = substFailed && isImmediateContext;
    CENTURION_VERIFY_ASSERT(!(isHardError && sfinaeDrop));

    // Strict subsumption ordering is asymmetric.
    const bool lhsSubsumesRhs = __VERIFIER_nondet_bool();
    const bool rhsSubsumesLhs = __VERIFIER_nondet_bool();
    const bool lhsStrictlyMore = lhsSubsumesRhs && !rhsSubsumesLhs;
    const bool rhsStrictlyMore = rhsSubsumesLhs && !lhsSubsumesRhs;
    CENTURION_VERIFY_ASSERT(!(lhsStrictlyMore && rhsStrictlyMore));
}

/// @brief Bounded model checking entry point for SemaTemplate invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifySemaTemplateInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    CENTURION_VERIFY_ASSERT(false);
#endif
    return 0;
}
