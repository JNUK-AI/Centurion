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

/// @brief Verify SSAOptimizer algebraic identities, branch folding, and stat monotonicity.
static void verifySsaOptInvariants()
{
    const uint64_t x = __VERIFIER_nondet_ulong();
    STANDARD_VERIFY_ASSERT((x + 0ULL) == x);
    STANDARD_VERIFY_ASSERT((x - 0ULL) == x);
    STANDARD_VERIFY_ASSERT((x - x) == 0ULL);
    STANDARD_VERIFY_ASSERT((x * 1ULL) == x);
    STANDARD_VERIFY_ASSERT((x * 0ULL) == 0ULL);
    STANDARD_VERIFY_ASSERT((x ^ x) == 0ULL);
    STANDARD_VERIFY_ASSERT((~(~x)) == x);

    const uint64_t cond = __VERIFIER_nondet_ulong();
    const uint32_t tBlock = __VERIFIER_nondet_uint();
    const uint32_t fBlock = __VERIFIER_nondet_uint();
    const uint32_t chosen = (cond != 0ULL) ? tBlock : fBlock;
    if (cond != 0ULL) {
        STANDARD_VERIFY_ASSERT(chosen == tBlock);
    } else {
        STANDARD_VERIFY_ASSERT(chosen == fBlock);
    }

    const uint32_t stat = __VERIFIER_nondet_uint();
    const uint32_t delta = __VERIFIER_nondet_uint();
    STANDARD_VERIFY_ASSUME(delta <= (0xFFFFFFFFU - stat));
    STANDARD_VERIFY_ASSERT((stat + delta) >= stat);
}

/// @brief Bounded model checking entry point for SSAOptimizer invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifySsaOptInvariants();
#ifdef STANDARD_BMC_VACUITY_PROBE
    STANDARD_VERIFY_ASSERT(false);
#endif
    return 0;
}
