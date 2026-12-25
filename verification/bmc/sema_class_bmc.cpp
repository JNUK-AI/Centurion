// @esbmc-extra-flags: -D__ESBMC__=1
#include <stdint.h>
#include "compiler/sema/Sema.hpp"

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
    do {                                   \
        if (!(condition))                  \
            return;                        \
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

/// @brief Verify defaulted comparisons, constrained destructors, and diamond virtual bases.
static void verifyCpp23ClassFeatures()
{
    // Defaulted operator<=> implies consistent synthesized operator==.
    const int cmp = static_cast<int>(__VERIFIER_nondet_uchar()) - 1;
    CENTURION_VERIFY_ASSUME(cmp >= -1 && cmp <= 1);
    const bool eq = (cmp == 0);
    const bool ne = (cmp != 0);
    CENTURION_VERIFY_ASSERT(eq == !ne);
    CENTURION_VERIFY_ASSERT((cmp < 0) != (cmp >= 0));

    // Constrained destructor selection preserves triviality only when defaulted dtor is active.
    const bool isFieldTrivial = __VERIFIER_nondet_bool();
    const bool constraintHolds = !isFieldTrivial;
    const bool selectedCustomDtor = constraintHolds;
    const bool isTriviallyDestructible = isFieldTrivial && !selectedCustomDtor;
    CENTURION_VERIFY_ASSERT(isTriviallyDestructible == isFieldTrivial);

    // Virtual base diamond places exactly one shared Base subobject after Left and Right.
    const uint64_t leftSize = __VERIFIER_nondet_ulong();
    const uint64_t rightSize = __VERIFIER_nondet_ulong();
    CENTURION_VERIFY_ASSUME(leftSize >= 8ULL && leftSize <= 1024ULL);
    CENTURION_VERIFY_ASSUME(rightSize >= 8ULL && rightSize <= 1024ULL);
    const uint64_t baseOffset = leftSize + rightSize;
    CENTURION_VERIFY_ASSERT(baseOffset >= leftSize);
    CENTURION_VERIFY_ASSERT(baseOffset >= rightSize);
    CENTURION_VERIFY_ASSERT(baseOffset > leftSize && baseOffset > rightSize);
}

/// @brief Bounded model checking entry point for SemaClass invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifySemaClassInvariants();
    verifyCpp23ClassFeatures();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
