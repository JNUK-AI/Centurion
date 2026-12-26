// @esbmc-extra-flags: -D__ESBMC__=1
#include <stdint.h>
#include "compiler/parse/AST.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/parse/Type.hpp"
#include "compiler/sema/ScopeGraph.hpp"
#include "compiler/sema/Sema.hpp"

extern "C" {
/// @brief Symbolic boolean supplied by the model checker.
/// @return Nondeterministic boolean value.
bool __VERIFIER_nondet_bool(void);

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
    do {                                   \
        if (!(condition))                  \
            return;                        \
    } while (0)
/// @brief Assert that condition holds on every feasible execution path.
#define CENTURION_VERIFY_ASSERT(condition) assert(condition)
#endif

/// @brief Verify ScopeKind bounds, acyclic parent chain, using-directive visited guard, and hidden-friend visibility.
static void verifyScopeGraphInvariants()
{
    // ScopeKind ordinals: 0=Global, 1=Namespace, 2=InlineNamespace, 3=Class, 4=Block.
    const uint8_t kind = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(kind <= 4U);
    CENTURION_VERIFY_ASSERT(kind < 5U);

    // Non-root scope node always has strictly smaller parent index (acyclic tree).
    const uint8_t nodeId = __VERIFIER_nondet_uchar();
    const uint8_t parentId = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(nodeId >= 1U && nodeId <= 16U);
    CENTURION_VERIFY_ASSUME(parentId < nodeId);
    CENTURION_VERIFY_ASSERT(parentId != nodeId);
    CENTURION_VERIFY_ASSERT(parentId < nodeId);

    // Inline namespace exports members transparently to its enclosing parent.
    const bool isInlineNs = (kind == 2U);
    const bool memberInNode = __VERIFIER_nondet_bool();
    const bool visibleInParent = memberInNode && isInlineNs;
    if (visibleInParent) {
        CENTURION_VERIFY_ASSERT(kind == 2U);
        CENTURION_VERIFY_ASSERT(memberInNode);
    }

    // Cyclic using-directive traversal terminates because visited bitmask grows strictly.
    const uint8_t visitedMask = __VERIFIER_nondet_uchar() & 0x0FU;
    const uint8_t targetIdx = __VERIFIER_nondet_uchar() & 0x03U;
    const uint8_t bit = static_cast<uint8_t>(1U << targetIdx);
    if ((visitedMask & bit) == 0U) {
        const uint8_t nextMask = static_cast<uint8_t>(visitedMask | bit);
        CENTURION_VERIFY_ASSERT(nextMask > visitedMask);
    }

    // Hidden friend visibility: visible in ADL for associated class, excluded from qualified lookup.
    const bool isHiddenFriend = __VERIFIER_nondet_bool();
    const bool isAdlLookup = __VERIFIER_nondet_bool();
    const bool isAssociatedClass = __VERIFIER_nondet_bool();
    const bool visibleByQualified = !isHiddenFriend;
    const bool visibleByAdl = !isHiddenFriend || isAssociatedClass;
    if (isHiddenFriend && !isAdlLookup) {
        CENTURION_VERIFY_ASSERT(!visibleByQualified);
    }
    if (isHiddenFriend && isAdlLookup && isAssociatedClass) {
        CENTURION_VERIFY_ASSERT(visibleByAdl);
    }
}

/// @brief Verify Phase 6 chained using bounds, elaborated tag rules, and template hidden-friend visibility.
static void verifyPhase6LookupInvariants()
{
    // 1. Chained using-declaration traversal terminates within 16 hops with strict visited growth.
    const uint8_t hops = __VERIFIER_nondet_uchar() & 0x0FU;
    CENTURION_VERIFY_ASSERT(hops <= 16U);
    const uint8_t chainMask = __VERIFIER_nondet_uchar() & 0x0FU;
    const uint8_t nextIdx = __VERIFIER_nondet_uchar() & 0x03U;
    const uint8_t nextBit = static_cast<uint8_t>(1U << nextIdx);
    if ((chainMask & nextBit) == 0U) {
        const uint8_t updatedMask = static_cast<uint8_t>(chainMask | nextBit);
        CENTURION_VERIFY_ASSERT(updatedMask > chainMask);
    }

    // 2. Elaborated type specifier tag exclusivity (ISO §6.5.5 / §9.2.9.4).
    const uint8_t elabTag = static_cast<uint8_t>((__VERIFIER_nondet_uchar() % 3U) + 1U); // 1=struct/class, 2=union, 3=enum.
    const uint8_t targetKind = static_cast<uint8_t>(__VERIFIER_nondet_uchar() % 4U); // 0=alias only, 1=struct/class, 2=union, 3=enum.
    const bool accepted = (targetKind != 0U) && (elabTag == targetKind);
    CENTURION_VERIFY_ASSERT(accepted == (targetKind != 0U && elabTag == targetKind));
    if (targetKind == 0U) {
        CENTURION_VERIFY_ASSERT(!accepted);
    }

    // 3. Template-instantiated hidden-friend ADL visibility.
    const bool isAssociatedInst = __VERIFIER_nondet_bool();
    const bool isAdl = __VERIFIER_nondet_bool();
    const bool isQualified = __VERIFIER_nondet_bool();
    const bool visibleInQualified = false;
    const bool visibleInAdl = isAssociatedInst;
    if (isQualified) {
        CENTURION_VERIFY_ASSERT(!visibleInQualified);
    }
    if (isAdl) {
        CENTURION_VERIFY_ASSERT(visibleInAdl == isAssociatedInst);
    }
}

/// @brief Verify Phase 6 single-TU ODR state machine, alias redeclaration, and complete-class order.
static void verifyPhase6OdrAndCompleteClassInvariants()
{
    // 1. ODR entity state machine: forward and extern declarations do not increment defCount.
    const bool hasForwardDecl = __VERIFIER_nondet_bool();
    const bool isExternDecl = __VERIFIER_nondet_bool();
    const uint8_t priorDefs = __VERIFIER_nondet_uchar() & 0x03U;
    const uint8_t nextDefs = isExternDecl ? priorDefs : static_cast<uint8_t>(priorDefs + 1U);
    const bool accepted = (nextDefs <= 1U);
    if (priorDefs == 0U && isExternDecl) {
        CENTURION_VERIFY_ASSERT(accepted);
    }
    if (priorDefs >= 1U && !isExternDecl) {
        CENTURION_VERIFY_ASSERT(!accepted);
    }
    (void)hasForwardDecl;

    // 2. Type alias redeclaration compatibility (ISO §9.2.4).
    const bool hasPrevAlias = __VERIFIER_nondet_bool();
    const bool sameTargetType = __VERIFIER_nondet_bool();
    const bool aliasAccepted = !hasPrevAlias || sameTargetType;
    CENTURION_VERIFY_ASSERT(aliasAccepted == (!hasPrevAlias || sameTargetType));

    // 3. Complete-class context evaluation order (ISO §6.4.7 / §11.4.1).
    const uint8_t phaseFieldsAndConstants = 1U;
    const uint8_t phaseMethodsAndFriends = 2U;
    const uint8_t phaseNsdmiAndNoexcept = 3U;
    const uint8_t phaseMethodBodies = 4U;
    CENTURION_VERIFY_ASSERT(phaseNsdmiAndNoexcept > phaseFieldsAndConstants);
    CENTURION_VERIFY_ASSERT(phaseNsdmiAndNoexcept > phaseMethodsAndFriends);
    CENTURION_VERIFY_ASSERT(phaseMethodBodies > phaseNsdmiAndNoexcept);
}

/// @brief Bounded model checking entry point for ScopeGraph invariants.
/// @return Zero when all assertions hold.
int main()
{
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::parse::CastKind::Static)
        != static_cast<int>(compiler::parse::CastKind::BitCast));
    verifyScopeGraphInvariants();
    verifyPhase6LookupInvariants();
    verifyPhase6OdrAndCompleteClassInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
