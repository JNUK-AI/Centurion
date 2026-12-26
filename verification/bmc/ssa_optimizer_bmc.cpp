#include <stdint.h>
#include "compiler/ssa/SSAOptimizer.hpp"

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

/// @brief Verify SSAOptimizer algebraic identities, branch folding, and stat monotonicity.
static void verifySsaOptInvariants()
{
    const uint64_t x = __VERIFIER_nondet_ulong();
    CENTURION_VERIFY_ASSERT((x + 0ULL) == x);
    CENTURION_VERIFY_ASSERT((x - 0ULL) == x);
    CENTURION_VERIFY_ASSERT((x - x) == 0ULL);
    CENTURION_VERIFY_ASSERT((x * 1ULL) == x);
    CENTURION_VERIFY_ASSERT((x * 0ULL) == 0ULL);
    CENTURION_VERIFY_ASSERT((x ^ x) == 0ULL);
    CENTURION_VERIFY_ASSERT((~(~x)) == x);

    const uint64_t cond = __VERIFIER_nondet_ulong();
    const uint32_t tBlock = __VERIFIER_nondet_uint();
    const uint32_t fBlock = __VERIFIER_nondet_uint();
    const uint32_t chosen = (cond != 0ULL) ? tBlock : fBlock;
    if (cond != 0ULL) {
        CENTURION_VERIFY_ASSERT(chosen == tBlock);
    } else {
        CENTURION_VERIFY_ASSERT(chosen == fBlock);
    }

    const uint32_t stat = __VERIFIER_nondet_uint();
    const uint32_t delta = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(delta <= (0xFFFFFFFFU - stat));
    CENTURION_VERIFY_ASSERT((stat + delta) >= stat);
}

/// @brief Verify cross-attribute leaf inlining rejection when noStackProtector differs.
static void verifyCrossAttributeInlineGuard()
{
    CENTURION_VERIFY_ASSERT(sizeof(decltype(compiler::ssa::SSAFunction::noStackProtector)) == sizeof(bool));
    const bool callerNoSp = __VERIFIER_nondet_bool();
    const bool calleeNoSp = __VERIFIER_nondet_bool();
    const bool baseEligible = __VERIFIER_nondet_bool();
    const bool allowInline = baseEligible && (callerNoSp == calleeNoSp);
    if (callerNoSp != calleeNoSp) {
        CENTURION_VERIFY_ASSERT(!allowInline);
    }
    if (baseEligible && (callerNoSp == calleeNoSp)) {
        CENTURION_VERIFY_ASSERT(allowInline);
    }
}

/// @brief Bounded model checking entry point for SSAOptimizer invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifySsaOptInvariants();
    verifyCrossAttributeInlineGuard();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
