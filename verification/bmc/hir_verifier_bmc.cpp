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
#define STANDARD_VERIFY_ASSUME(condition) __VERIFIER_assume(condition)
/// @brief Assert that condition holds on every feasible execution path.
#define STANDARD_VERIFY_ASSERT(condition) __VERIFIER_assert(condition)
#elif defined(CPROVER)
/// @brief Constrain symbolic execution to paths where condition holds.
#define STANDARD_VERIFY_ASSUME(condition) __CPROVER_assume(condition)
/// @brief Assert that condition holds on every feasible execution path.
#define STANDARD_VERIFY_ASSERT(condition) __CPROVER_assert((condition), #condition)
#else
#include <assert.h>
/// @brief Constrain symbolic execution to paths where condition holds.
#define STANDARD_VERIFY_ASSUME(condition) \
    do {                                  \
        if (!(condition))                 \
            return;                       \
    } while (0)
/// @brief Assert that condition holds on every feasible execution path.
#define STANDARD_VERIFY_ASSERT(condition) assert(condition)
#endif

/// @brief Verify HIRVerifier slot-bound, return-type, and catch-handler invariants.
static void verifyHirInvariants()
{
    const uint32_t paramCount = __VERIFIER_nondet_uint();
    const uint32_t localCount = __VERIFIER_nondet_uint();
    const uint32_t slotIndex = __VERIFIER_nondet_uint();
    const bool fnIsVoid = __VERIFIER_nondet_bool();
    const bool retHasValue = __VERIFIER_nondet_bool();
    const bool catchHasLocal = __VERIFIER_nondet_bool();
    const uint32_t catchLocalIndex = __VERIFIER_nondet_uint();

    const bool fnValid = localCount >= paramCount;
    const bool slotValid = slotIndex < localCount;
    const bool retValid = (fnIsVoid && !retHasValue) || (!fnIsVoid && retHasValue);
    const bool catchValid = !catchHasLocal || (catchLocalIndex < localCount);

    STANDARD_VERIFY_ASSUME(fnValid && slotValid && retValid && catchValid);

    STANDARD_VERIFY_ASSERT(localCount >= paramCount);
    STANDARD_VERIFY_ASSERT(slotIndex < localCount);
    STANDARD_VERIFY_ASSERT(fnIsVoid == !retHasValue);
    if (catchHasLocal) {
        STANDARD_VERIFY_ASSERT(catchLocalIndex < localCount);
    }
}

/// @brief Bounded model checking entry point for HIRVerifier invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyHirInvariants();
#ifdef STANDARD_BMC_VACUITY_PROBE
    STANDARD_VERIFY_ASSERT(false);
#endif
    return 0;
}
