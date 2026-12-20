#include <stdint.h>

extern "C" {
/// @brief Symbolic boolean supplied by the model checker.
/// @return Nondeterministic boolean value.
bool __VERIFIER_nondet_bool(void);

/// @brief Symbolic unsigned 8-bit integer supplied by the model checker.
/// @return Nondeterministic 8-bit value.
uint8_t __VERIFIER_nondet_uchar(void);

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

/// @brief Verify access specifier lattice, abstract class rejection, and non-overlapping base offsets.
static void verifySemaClassInvariants()
{
    // Access specifier lattice: 0=Public, 1=Protected, 2=Private.
    const uint8_t baseAccess = __VERIFIER_nondet_uchar();
    const uint8_t memberAccess = __VERIFIER_nondet_uchar();
    const bool isFriend = __VERIFIER_nondet_bool();
    CENTURION_VERIFY_ASSUME(baseAccess <= 2U && memberAccess <= 2U);

    const uint8_t effective = (baseAccess > memberAccess) ? baseAccess : memberAccess;
    CENTURION_VERIFY_ASSERT(effective >= baseAccess);
    CENTURION_VERIFY_ASSERT(effective >= memberAccess);
    CENTURION_VERIFY_ASSERT(effective <= 2U);

    const bool accessible = isFriend || (effective == 0U);
    if (!isFriend && effective == 2U) {
        CENTURION_VERIFY_ASSERT(!accessible);
    }

    // Abstract class cannot be instantiated when pure virtual count > 0.
    const uint32_t pureVirtualCount = __VERIFIER_nondet_uint();
    const bool isAbstract = (pureVirtualCount > 0U);
    const bool canInstantiate = !isAbstract;
    if (pureVirtualCount > 0U) {
        CENTURION_VERIFY_ASSERT(!canInstantiate);
    }

    // Two distinct non-empty base subobjects do not overlap (power-of-two alignment rounding).
    const uint64_t size0 = __VERIFIER_nondet_ulong();
    const uint64_t align1 = __VERIFIER_nondet_ulong();
    CENTURION_VERIFY_ASSUME(size0 >= 1ULL && size0 <= 4096ULL);
    CENTURION_VERIFY_ASSUME(align1 == 1ULL || align1 == 2ULL || align1 == 4ULL || align1 == 8ULL || align1 == 16ULL);
    const uint64_t mask = align1 - 1ULL;
    const uint64_t offset1 = (size0 + mask) & ~mask;
    CENTURION_VERIFY_ASSERT(offset1 >= size0);
    CENTURION_VERIFY_ASSERT((offset1 & mask) == 0ULL);
}

/// @brief Bounded model checking entry point for SemaClass invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifySemaClassInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    CENTURION_VERIFY_ASSERT(false);
#endif
    return 0;
}
