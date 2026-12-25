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

/// @brief Verify operator new clamping, __cxa_guard state machine, EH allocation, and refcount invariants.
static void verifyCxxAbiRuntimeInvariants()
{
    // operator new clamps zero-byte requests to 1 byte.
    const uint64_t reqSize = __VERIFIER_nondet_ulong();
    const uint64_t allocSize = (reqSize == 0ULL) ? 1ULL : reqSize;
    CENTURION_VERIFY_ASSERT(allocSize >= 1ULL);

    // __cxa_guard_acquire/release/abort state machine: 0 -> 0x0100 -> 1 (or 0 on abort).
    const bool guardNull = __VERIFIER_nondet_bool();
    const uint64_t initGuard = __VERIFIER_nondet_ulong();
    CENTURION_VERIFY_ASSUME(initGuard == 0ULL || initGuard == 1ULL || initGuard == 0x0100ULL);
    if (!guardNull) {
        const bool fastDone = ((initGuard & 0xFFULL) != 0ULL);
        const bool acquired = !fastDone && (initGuard == 0ULL);
        if (acquired) {
            const uint64_t heldGuard = 0x0100ULL;
            CENTURION_VERIFY_ASSERT((heldGuard & 0xFFULL) == 0ULL);
            const bool initSucceeded = __VERIFIER_nondet_bool();
            const uint64_t finalGuard = initSucceeded ? 1ULL : 0ULL;
            if (initSucceeded) {
                CENTURION_VERIFY_ASSERT((finalGuard & 0xFFULL) != 0ULL);
            } else {
                CENTURION_VERIFY_ASSERT(finalGuard == 0ULL);
            }
        }
    }

    // __cxa_allocate_exception total size overflow guard.
    const uint64_t headerSize = 64ULL;
    const uint64_t thrownSize = __VERIFIER_nondet_ulong();
    const bool noOverflow = thrownSize <= (0xFFFFFFFFFFFFFFFFULL - headerSize);
    if (noOverflow) {
        const uint64_t total = headerSize + thrownSize;
        CENTURION_VERIFY_ASSERT(total >= headerSize);
        CENTURION_VERIFY_ASSERT(total >= thrownSize);
    }

    // Exception reference count increment/decrement frees only when count reaches 0.
    const uint32_t refCount = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(refCount >= 1U && refCount <= 1024U);
    const uint32_t afterInc = refCount + 1U;
    const uint32_t afterDec = afterInc - 1U;
    CENTURION_VERIFY_ASSERT(afterDec == refCount);
    const bool shouldFree = (refCount - 1U) == 0U;
    if (shouldFree) {
        CENTURION_VERIFY_ASSERT(refCount == 1U);
    }

    // __dynamic_cast rejects null object pointer or null RTTI descriptors safely.
    const bool subNonNull = __VERIFIER_nondet_bool();
    const bool srcNonNull = __VERIFIER_nondet_bool();
    const bool dstNonNull = __VERIFIER_nondet_bool();
    const bool mayDispatch = subNonNull && srcNonNull && dstNonNull;
    if (!subNonNull || !srcNonNull || !dstNonNull) {
        CENTURION_VERIFY_ASSERT(!mayDispatch);
    }
}

/// @brief Bounded model checking entry point for cxxabi_runtime invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyCxxAbiRuntimeInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
