#include <stdint.h>

extern "C" {
/// @brief Symbolic unsigned 8-bit integer supplied by the model checker.
/// @return Nondeterministic 8-bit value.
uint8_t __VERIFIER_nondet_uchar(void);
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

/// @brief Coroutine frame lifecycle states matching CoroutineLifecycle.tla.
enum CoroState : uint8_t {
    Allocated = 0,
    InitialSuspend = 1,
    Running = 2,
    Suspended = 3,
    FinalSuspend = 4,
    Destroyed = 5
};

/// @brief Verify bounded coroutine state transitions prevent double destroy and invalid resume.
static void verifyCoroutineTransitions()
{
    uint8_t state = Allocated;
    uint8_t destroyedCount = 0U;

    for (uint8_t step = 0U; step < 5U; ++step) {
        const uint8_t action = __VERIFIER_nondet_uchar();
        if (action == 0U && state == Allocated) {
            state = InitialSuspend;
        } else if (action == 1U && (state == InitialSuspend || state == Suspended)) {
            state = Running;
        } else if (action == 2U && state == Running) {
            state = Suspended;
        } else if (action == 3U && state == Running) {
            state = FinalSuspend;
        } else if (action == 4U && (state == InitialSuspend || state == Suspended || state == FinalSuspend)) {
            state = Destroyed;
            ++destroyedCount;
        }
        CENTURION_VERIFY_ASSERT(state <= Destroyed);
        CENTURION_VERIFY_ASSERT(destroyedCount <= 1U);
    }
}

/// @brief Bounded model checking entry point for coroutine frame lifecycle.
/// @return Zero when all assertions hold.
int main()
{
    verifyCoroutineTransitions();
#ifdef CENTURION_BMC_VACUITY_PROBE
    CENTURION_VERIFY_ASSERT(false);
#endif
    return 0;
}
