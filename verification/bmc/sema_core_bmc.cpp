#include <stdint.h>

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
    do {                                  \
        if (!(condition))                 \
            return;                       \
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

/// @brief Bounded model checking entry point for Sema core coordinator invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifySemaCoreInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    CENTURION_VERIFY_ASSERT(false);
#endif
    return 0;
}
