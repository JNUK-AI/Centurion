#include "compiler/hir/ABIInfo.hpp"

#include <stdint.h>

extern "C" {
/// @brief Symbolic boolean supplied by the model checker.
/// @return Nondeterministic boolean value.
bool __VERIFIER_nondet_bool(void);

/// @brief Symbolic unsigned 8-bit integer supplied by the model checker.
/// @return Nondeterministic 8-bit value.
uint8_t __VERIFIER_nondet_uchar(void);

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

/// @brief Merge two SysV AMD64 eightbyte classes (0=NoClass, 1=SSE, 2=Integer, 3=Memory).
/// @param a First class.
/// @param b Second class.
/// @return Merged eightbyte class.
static uint8_t mergeClass(uint8_t a, uint8_t b)
{
    if (a == b) {
        return a;
    }
    if (a == 0U) {
        return b;
    }
    if (b == 0U) {
        return a;
    }
    if (a == 3U || b == 3U) {
        return 3U;
    }
    if (a == 2U || b == 2U) {
        return 2U;
    }
    return 1U;
}

/// @brief Round offset up to a power-of-two alignment boundary.
/// @param offset Input byte offset.
/// @param align Power-of-two alignment.
/// @return Aligned byte offset.
static uint64_t alignUp(uint64_t offset, uint64_t align)
{
    const uint64_t mask = align - 1ULL;
    return (offset + mask) & ~mask;
}

/// @brief Verify SysV eightbyte merge lattice, CtorDtorVariant ordinals, and Itanium layout rules.
static void verifyAbiInvariants()
{
    const uint8_t a = __VERIFIER_nondet_uchar();
    const uint8_t b = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(a <= 3U && b <= 3U);
    CENTURION_VERIFY_ASSERT(mergeClass(a, b) == mergeClass(b, a));
    CENTURION_VERIFY_ASSERT(mergeClass(a, a) == a);
    CENTURION_VERIFY_ASSERT(mergeClass(a, 0U) == a);
    CENTURION_VERIFY_ASSERT(mergeClass(a, 3U) == 3U);
    CENTURION_VERIFY_ASSERT(mergeClass(2U, 1U) == 2U);

    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::hir::CtorDtorVariant::Complete) == 0);
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::hir::CtorDtorVariant::Base) == 1);
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::hir::CtorDtorVariant::Deleting) == 2);

    const uint64_t offset = __VERIFIER_nondet_ulong();
    const uint64_t align = __VERIFIER_nondet_ulong();
    CENTURION_VERIFY_ASSUME(align >= 1ULL && align <= 4096ULL && (align & (align - 1ULL)) == 0ULL);
    CENTURION_VERIFY_ASSUME(offset <= (1ULL << 40));
    const uint64_t aligned = alignUp(offset, align);
    CENTURION_VERIFY_ASSERT(aligned >= offset);
    CENTURION_VERIFY_ASSERT((aligned & (align - 1ULL)) == 0ULL);
    CENTURION_VERIFY_ASSERT(aligned < offset + align);
}

/// @brief Bounded model checking entry point for ABIInfo invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyAbiInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
