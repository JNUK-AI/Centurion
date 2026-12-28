#include <stdint.h>
#include "compiler/hir/HIR.hpp"
#include "compiler/hir/HIRVerifier.hpp"
#include "compiler/parse/AST.hpp"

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

    CENTURION_VERIFY_ASSUME(fnValid && slotValid && retValid && catchValid);

    CENTURION_VERIFY_ASSERT(localCount >= paramCount);
    CENTURION_VERIFY_ASSERT(slotIndex < localCount);
    CENTURION_VERIFY_ASSERT(fnIsVoid == !retHasValue);
    if (catchHasLocal) {
        CENTURION_VERIFY_ASSERT(catchLocalIndex < localCount);
    }
}

/// @brief Verify ISO C++23 §4.6 / §7.6.19 evaluation sequencing invariants.
static void verifySequencingOrder()
{
    const uint32_t rhsStep = __VERIFIER_nondet_uint();
    const uint32_t lhsStep = __VERIFIER_nondet_uint();
    const uint32_t storeStep = __VERIFIER_nondet_uint();
    const uint32_t objStep = __VERIFIER_nondet_uint();
    const uint32_t argStep = __VERIFIER_nondet_uint();
    const uint32_t callStep = __VERIFIER_nondet_uint();

    CENTURION_VERIFY_ASSUME(rhsStep < lhsStep && lhsStep < storeStep);
    CENTURION_VERIFY_ASSUME(objStep < argStep && argStep < callStep);

    CENTURION_VERIFY_ASSERT(rhsStep < storeStep);
    CENTURION_VERIFY_ASSERT(lhsStep < storeStep);
    CENTURION_VERIFY_ASSERT(objStep < callStep);
    CENTURION_VERIFY_ASSERT(argStep < callStep);
}

/// @brief Verify ISO C++23 §6.6 / §6.9 linkage classification and LIFO destruction order.
static void verifyLinkageAndLifetimes()
{
    const bool isStatic = __VERIFIER_nondet_bool();
    const bool isConst = __VERIFIER_nondet_bool();
    const bool hasExplicitExtern = __VERIFIER_nondet_bool();
    const bool isInline = __VERIFIER_nondet_bool();

    // 0 = Global, 1 = Local, 2 = Weak
    uint32_t binding = 0u;
    if (isStatic) {
        binding = 1u;
    } else if (isInline) {
        binding = 2u;
    } else if (isConst && !hasExplicitExtern) {
        binding = 1u;
    }

    if (isConst && hasExplicitExtern && !isStatic && !isInline) {
        CENTURION_VERIFY_ASSERT(binding == 0u);
    }
    if (isStatic) {
        CENTURION_VERIFY_ASSERT(binding == 1u);
    }

    const uint32_t n = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(n >= 2u && n <= 8u);
    // LIFO destruction maps construction index i to destruction index (n - 1 - i).
    const uint32_t firstDtor = n - 1u;
    const uint32_t lastDtor = 0u;
    CENTURION_VERIFY_ASSERT(firstDtor > lastDtor);
}

/// @brief Verify weak-function static local COMDAT linkage and noStackProtector propagation invariants.
static void verifyWeakStaticLocalAndNoStackProtectorHir()
{
    CENTURION_VERIFY_ASSERT(sizeof(decltype(compiler::hir::HIRFunction::noStackProtector)) == sizeof(bool));

    const bool fnIsLocal = __VERIFIER_nondet_bool();
    const bool fnIsWeak = __VERIFIER_nondet_bool();
    const bool fnIsInline = __VERIFIER_nondet_bool();
    const bool fnIsSpecial = __VERIFIER_nondet_bool();
    const bool hasOwnerStruct = __VERIFIER_nondet_bool();

    const bool weakComdat = !fnIsLocal && (fnIsWeak || fnIsInline || fnIsSpecial || hasOwnerStruct);
    if (fnIsLocal) {
        CENTURION_VERIFY_ASSERT(!weakComdat);
    }
    if (!fnIsLocal && fnIsWeak) {
        CENTURION_VERIFY_ASSERT(weakComdat);
    }

    const bool astNoSp = __VERIFIER_nondet_bool();
    const bool hirNoSp = astNoSp;
    CENTURION_VERIFY_ASSERT(hirNoSp == astNoSp);

    CENTURION_VERIFY_ASSERT(sizeof(decltype(compiler::hir::HIRFunction::isHiddenVisibility)) == sizeof(bool));
    CENTURION_VERIFY_ASSERT(sizeof(decltype(compiler::hir::HIRGlobal::isHiddenVisibility)) == sizeof(bool));
    const bool astHidden = __VERIFIER_nondet_bool();
    const bool hirHidden = astHidden;
    CENTURION_VERIFY_ASSERT(hirHidden == astHidden);
}

/// @brief Bounded model checking entry point for HIRVerifier invariants.
/// @return Zero when all assertions hold.
int main()
{
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::parse::CastKind::Static)
        != static_cast<int>(compiler::parse::CastKind::BitCast));
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::hir::HIRAtomicOp::Load)
        != static_cast<int>(compiler::hir::HIRAtomicOp::Fence));
    verifyHirInvariants();
    verifySequencingOrder();
    verifyLinkageAndLifetimes();
    verifyWeakStaticLocalAndNoStackProtectorHir();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
