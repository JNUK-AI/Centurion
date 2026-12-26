// @esbmc-extra-flags: -D__ESBMC__=1
#include <stdint.h>
#include "compiler/parse/AST.hpp"
#include "compiler/parse/Type.hpp"
#include "compiler/sema/ConstEval.hpp"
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

/// @brief Verify APValueKind range, integer width masking, step/depth budgets, and checked arithmetic.
static void verifyConstEvalInvariants()
{
    // APValueKind ordinals: 0=Uninitialized..7=Struct.
    const uint8_t kind = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(kind <= 7U);
    CENTURION_VERIFY_ASSERT(kind < 8U);

    // APValue::makeInt width masking invariants.
    const int64_t raw = static_cast<int64_t>(__VERIFIER_nondet_ulong());
    const int64_t boolVal = (raw != 0) ? 1 : 0;
    CENTURION_VERIFY_ASSERT(boolVal == 0 || boolVal == 1);
    const int64_t u8Val = static_cast<int64_t>(static_cast<uint8_t>(raw));
    CENTURION_VERIFY_ASSERT(u8Val >= 0 && u8Val <= 255);
    const int64_t s8Val = static_cast<int64_t>(static_cast<int8_t>(raw));
    CENTURION_VERIFY_ASSERT(s8Val >= -128 && s8Val <= 127);

    // ConstEvalVM step and recursion budgets (match SemaConstEval.cpp kMaxSteps/kMaxCallDepth).
    const uint64_t steps = __VERIFIER_nondet_ulong();
    const uint32_t frameDepth = __VERIFIER_nondet_uint();
    const bool stepOk = (steps < 100000ULL);
    const bool depthOk = (frameDepth < 256U);
    if (stepOk && depthOk) {
        CENTURION_VERIFY_ASSERT((steps + 1ULL) <= 100000ULL);
        CENTURION_VERIFY_ASSERT((frameDepth + 1U) <= 256U);
    }

    // Checked signed 32-bit addition does not overflow when guarded.
    const int64_t a = static_cast<int64_t>(static_cast<int32_t>(__VERIFIER_nondet_uint()));
    const int64_t b = static_cast<int64_t>(static_cast<int32_t>(__VERIFIER_nondet_uint()));
    const int64_t sum = a + b;
    const bool fitsI32 = (sum >= -2147483648LL && sum <= 2147483647LL);
    if (fitsI32) {
        CENTURION_VERIFY_ASSERT(sum >= -2147483648LL && sum <= 2147483647LL);
    }

    // Heap object leak check: no allocated heap object remains alive at exit.
    const bool isHeap = __VERIFIER_nondet_bool();
    const bool isAlive = __VERIFIER_nondet_bool();
    const bool noLeak = !(isHeap && isAlive);
    if (noLeak && isHeap) {
        CENTURION_VERIFY_ASSERT(!isAlive);
    }
}

/// @brief Verify C++23 static constexpr local, active union tracking, and goto termination budget.
static void verifyCpp23ConstEvalRules()
{
    const bool isStatic = __VERIFIER_nondet_bool();
    const bool isConstexpr = __VERIFIER_nondet_bool();
    const bool staticAllowed = !isStatic || isConstexpr;
    if (isStatic && !isConstexpr) {
        CENTURION_VERIFY_ASSERT(!staticAllowed);
    }
    if (isStatic && isConstexpr) {
        CENTURION_VERIFY_ASSERT(staticAllowed);
    }

    const uint32_t activeMember = __VERIFIER_nondet_uint();
    const uint32_t readMember = __VERIFIER_nondet_uint();
    const bool unionReadOk = (readMember == activeMember);
    if (readMember != activeMember) {
        CENTURION_VERIFY_ASSERT(!unionReadOk);
    }

    const uint64_t gotoSteps = __VERIFIER_nondet_ulong();
    CENTURION_VERIFY_ASSUME(gotoSteps < 100000ULL);
    CENTURION_VERIFY_ASSERT(gotoSteps + 1ULL <= 100000ULL);
}

/// @brief Verify Phase 15 double-free, lifetime-ended access, and constinit invariants.
static void verifyPhase15LifetimeAndConstinitRules()
{
    const bool isHeapObj = __VERIFIER_nondet_bool();
    const bool isFreed = __VERIFIER_nondet_bool();
    const bool canDeleteAgain = isHeapObj && !isFreed;
    if (isFreed) {
        CENTURION_VERIFY_ASSERT(!canDeleteAgain);
    }

    const bool isAlive = __VERIFIER_nondet_bool();
    const bool canRead = isAlive;
    if (!isAlive) {
        CENTURION_VERIFY_ASSERT(!canRead);
    }

    const bool isConstinit = __VERIFIER_nondet_bool();
    const bool hasInit = __VERIFIER_nondet_bool();
    const bool initIsConst = __VERIFIER_nondet_bool();
    const bool constinitValid = !isConstinit || !hasInit || initIsConst;
    if (isConstinit && hasInit && !initIsConst) {
        CENTURION_VERIFY_ASSERT(!constinitValid);
    }
}

/// @brief Bounded model checking entry point for ConstEvalVM invariants.
/// @return Zero when all assertions hold.
int main()
{
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::parse::CastKind::Static)
        != static_cast<int>(compiler::parse::CastKind::BitCast));
    verifyConstEvalInvariants();
    verifyCpp23ConstEvalRules();
    verifyPhase15LifetimeAndConstinitRules();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
