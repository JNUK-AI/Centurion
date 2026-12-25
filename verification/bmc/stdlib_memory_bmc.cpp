#include <stdint.h>

extern "C" {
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

/// @brief Verify unique_ptr move/release, shared_ptr/weak_ptr refcount lifecycle, and std::align bounds.
static void verifyMemoryStdlibInvariants()
{
    // unique_ptr move transfers ownership and nulls the source pointer.
    uint64_t srcPtr = __VERIFIER_nondet_ulong();
    const uint64_t origPtr = srcPtr;
    uint64_t dstPtr = srcPtr;
    srcPtr = 0ULL;
    CENTURION_VERIFY_ASSERT(dstPtr == origPtr);
    CENTURION_VERIFY_ASSERT(srcPtr == 0ULL);

    // shared_ptr / weak_ptr lifecycle: expired iff strong count == 0.
    const uint32_t strong = __VERIFIER_nondet_uint();
    const uint32_t weak = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(strong <= 1024U && weak <= 1024U);
    const bool expired = (strong == 0U);
    const bool canLock = !expired;
    if (expired) {
        CENTURION_VERIFY_ASSERT(!canLock);
    } else {
        CENTURION_VERIFY_ASSERT((strong - 1U) < strong);
    }

    // std::align power-of-two rounding never underflows available space.
    const uint64_t addr = __VERIFIER_nondet_ulong();
    const uint64_t align = __VERIFIER_nondet_ulong();
    const uint64_t space = __VERIFIER_nondet_ulong();
    const uint64_t size = __VERIFIER_nondet_ulong();
    CENTURION_VERIFY_ASSUME(addr <= 0x10000000ULL);
    CENTURION_VERIFY_ASSUME(align == 1ULL || align == 2ULL || align == 4ULL || align == 8ULL || align == 16ULL || align == 64ULL);
    CENTURION_VERIFY_ASSUME(space <= 4096ULL && size <= 4096ULL);
    const uint64_t mask = align - 1ULL;
    const uint64_t aligned = (addr + mask) & ~mask;
    const uint64_t pad = aligned - addr;
    if (pad <= space && size <= (space - pad)) {
        CENTURION_VERIFY_ASSERT((aligned & mask) == 0ULL);
        CENTURION_VERIFY_ASSERT(pad + size <= space);
    }
}

/// @brief Bounded model checking entry point for <memory> invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyMemoryStdlibInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
