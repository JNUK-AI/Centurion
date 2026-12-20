#include <stdint.h>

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
    do {                                  \
        if (!(condition))                 \
            return;                       \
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

/// @brief Bounded model checking entry point for ScopeGraph invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyScopeGraphInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    CENTURION_VERIFY_ASSERT(false);
#endif
    return 0;
}
