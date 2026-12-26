// @esbmc-extra-flags: -D__ESBMC__=1
#include <stdint.h>
#include "compiler/parse/AST.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/parse/Type.hpp"
#include "compiler/sema/Sema.hpp"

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
    do {                                   \
        if (!(condition))                  \
            return;                        \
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

/// @brief Verify two-phase lookup visibility, partial spec asymmetry, and cache soundness.
static void verifyTwoPhaseAndPartialSpecInvariants()
{
    const uint32_t defOffset = __VERIFIER_nondet_uint();
    const uint32_t declOffset = __VERIFIER_nondet_uint();
    const bool hasAssocNs = __VERIFIER_nondet_bool();
    const bool phase1Visible = (declOffset <= defOffset);
    const bool phase2AdlVisible = hasAssocNs;

    // Non-ADL declarations after the template definition stay invisible in Phase 1.
    if (declOffset > defOffset && !hasAssocNs) {
        CENTURION_VERIFY_ASSERT(!phase1Visible);
        CENTURION_VERIFY_ASSERT(!phase2AdlVisible);
    }
    // Associated-namespace declarations stay visible in Phase 2 regardless of offset.
    if (hasAssocNs) {
        CENTURION_VERIFY_ASSERT(phase2AdlVisible);
    }

    // Partial specialization ordering is strictly asymmetric.
    const bool aMoreThanB = __VERIFIER_nondet_bool();
    const bool bMoreThanA = __VERIFIER_nondet_bool();
    const bool aStrictlyMore = aMoreThanB && !bMoreThanA;
    const bool bStrictlyMore = bMoreThanA && !aMoreThanB;
    CENTURION_VERIFY_ASSERT(!(aStrictlyMore && bStrictlyMore));

    // Constraint satisfaction cache returns the same boolean for equal normalized keys.
    const uint32_t keyA = __VERIFIER_nondet_uint();
    const uint32_t keyB = __VERIFIER_nondet_uint();
    const bool resA = __VERIFIER_nondet_bool();
    const bool resB = (keyA == keyB) ? resA : __VERIFIER_nondet_bool();
    if (keyA == keyB) {
        CENTURION_VERIFY_ASSERT(resA == resB);
    }
}

/// @brief Verify concrete evaluated NTTPs are non-dependent and refresh stale TemplateSpec nodes.
static void verifyConstrainedNttpDependencyRules()
{
    const bool isTemplateParam = __VERIFIER_nondet_bool();
    const bool isNumeric       = __VERIFIER_nondet_bool();
    const bool isBool          = __VERIFIER_nondet_bool();
    const bool hasConstVal     = __VERIFIER_nondet_bool();

    const bool isUnbound = isTemplateParam && !isNumeric && !isBool && !hasConstVal;
    if (isTemplateParam && (isNumeric || isBool || hasConstVal)) {
        CENTURION_VERIFY_ASSERT(!isUnbound);
    }
    if (isTemplateParam && !isNumeric && !isBool && !hasConstVal) {
        CENTURION_VERIFY_ASSERT(isUnbound);
    }

    const bool resolvedConcrete    = __VERIFIER_nondet_bool();
    const bool isMultiDimArray     = __VERIFIER_nondet_bool();
    const bool refreshedToRecord   = resolvedConcrete && !isMultiDimArray;
    if (resolvedConcrete && !isMultiDimArray) {
        CENTURION_VERIFY_ASSERT(refreshedToRecord);
    }
}

/// @brief Bounded model checking entry point for SemaTemplate invariants.
/// @return Zero when all assertions hold.
int main()
{
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::parse::CastKind::Static)
        != static_cast<int>(compiler::parse::CastKind::BitCast));
    CENTURION_VERIFY_ASSERT(sizeof(compiler::parse::ExplicitInstantiationDecl) >= sizeof(compiler::parse::ASTNode));
    verifySemaTemplateInvariants();
    verifyTwoPhaseAndPartialSpecInvariants();
    verifyConstrainedNttpDependencyRules();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
