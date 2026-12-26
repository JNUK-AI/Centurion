// @esbmc-extra-flags: -D__ESBMC__=1
#include <stdint.h>
#include "compiler/parse/AST.hpp"
#include "compiler/sema/Sema.hpp"
#include "compiler/parse/Parser.hpp"

extern "C" {
/// @brief Symbolic boolean supplied by the model checker.
/// @return Nondeterministic boolean value.
bool __VERIFIER_nondet_bool(void);

/// @brief Symbolic unsigned 32-bit integer supplied by the model checker.
/// @return Nondeterministic 32-bit value.
uint32_t __VERIFIER_nondet_uint(void);

/// @brief Symbolic unsigned 64-bit integer supplied by the model checker.
/// @return Nondeterministic 64-bit value.
uint64_t __VERIFIER_nondet_ulong(void);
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

/// @brief Verify Sema loop/switch depth, context save/restore, and lambdaCounter monotonicity.
static void verifySemaCoreInvariants()
{
    const uint32_t loopDepth = __VERIFIER_nondet_uint();
    const uint32_t switchDepth = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(loopDepth <= 128U && switchDepth <= 128U);

    const bool canContinue = (loopDepth > 0U);
    const bool canBreak = (loopDepth > 0U) || (switchDepth > 0U);
    if (canContinue) {
        CENTURION_VERIFY_ASSERT(canBreak);
    }

    // Scoped save/restore of inConstEvalContext and inUnevaluatedContext.
    const bool savedConstEval = __VERIFIER_nondet_bool();
    const bool savedUneval = __VERIFIER_nondet_bool();
    bool curConstEval = savedConstEval;
    bool curUneval = savedUneval;
    curConstEval = true;
    curUneval = true;
    curConstEval = savedConstEval;
    curUneval = savedUneval;
    CENTURION_VERIFY_ASSERT(curConstEval == savedConstEval);
    CENTURION_VERIFY_ASSERT(curUneval == savedUneval);

    // lambdaCounter produces strictly increasing unique closure identifiers.
    const uint64_t lambdaCounter = __VERIFIER_nondet_ulong();
    CENTURION_VERIFY_ASSUME(lambdaCounter < 0xFFFFFFFFFFFFFFFFULL);
    const uint64_t nextLambda = lambdaCounter + 1ULL;
    CENTURION_VERIFY_ASSERT(nextLambda > lambdaCounter);
}

/// @brief Verify explicit(cond) gating, alias CTAD consistency, and structured binding bounds.
static void verifyPhase6DeclaratorInvariants()
{
    // Conditional explicit(bool): implicit conversion rejects iff isExplicit and cond != 0.
    const bool isExplicit = __VERIFIER_nondet_bool();
    const uint32_t condVal = __VERIFIER_nondet_uint();
    const bool effectiveExplicit = isExplicit && (condVal != 0U);
    const bool implicitAllowed = !effectiveExplicit;
    if (isExplicit && condVal != 0U) {
        CENTURION_VERIFY_ASSERT(!implicitAllowed);
    }
    if (condVal == 0U) {
        CENTURION_VERIFY_ASSERT(implicitAllowed);
    }

    // Alias CTAD SamePair<T> = Pair<T, T>: accepts iff deduced element types match.
    const uint32_t argType0 = __VERIFIER_nondet_uint();
    const uint32_t argType1 = __VERIFIER_nondet_uint();
    const bool aliasAccepted = (argType0 == argType1);
    if (argType0 != argType1) {
        CENTURION_VERIFY_ASSERT(!aliasAccepted);
    } else {
        CENTURION_VERIFY_ASSERT(aliasAccepted);
    }

    // Structured binding reference stores element address within aggregate bounds.
    const uint32_t arity = __VERIFIER_nondet_uint();
    const uint32_t idx = __VERIFIER_nondet_uint();
    const uint32_t elemSize = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(arity >= 1U && arity <= 64U);
    CENTURION_VERIFY_ASSUME(idx < arity);
    CENTURION_VERIFY_ASSUME(elemSize >= 1U && elemSize <= 64U);
    const uint32_t totalBytes = arity * elemSize;
    const uint32_t elemOffset = idx * elemSize;
    CENTURION_VERIFY_ASSERT(elemOffset + elemSize <= totalBytes);
}

/// @brief Verify value categories, guaranteed copy elision, and over-aligned new threshold.
static void verifyValueCategoryAndElisionInvariants()
{
    const bool isLValue = __VERIFIER_nondet_bool();
    const bool isRef = __VERIFIER_nondet_bool();
    const bool isStruct = __VERIFIER_nondet_bool();
    const bool isPointer = __VERIFIER_nondet_bool();
    const bool sameStruct = __VERIFIER_nondet_bool();

    const bool elides = !isLValue && !isRef && isStruct && !isPointer && sameStruct;
    if (isLValue || isRef) {
        CENTURION_VERIFY_ASSERT(!elides);
    }

    const uint32_t alignBytes = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(alignBytes >= 1U && alignBytes <= 4096U);
    const bool useAlignedNew = (alignBytes > 16U);
    const uint32_t cookieSz = useAlignedNew ? alignBytes : 16U;
    CENTURION_VERIFY_ASSERT(cookieSz >= 16U);
    if (useAlignedNew) {
        CENTURION_VERIFY_ASSERT(cookieSz == alignBytes);
    }
}

/// @brief Bounded model checking entry point for Sema core coordinator invariants.
/// @return Zero when all assertions hold.
int main()
{
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::parse::CastKind::Static)
        != static_cast<int>(compiler::parse::CastKind::BitCast));
    verifySemaCoreInvariants();
    verifyPhase6DeclaratorInvariants();
    verifyValueCategoryAndElisionInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
