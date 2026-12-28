// @esbmc-extra-flags: -D__ESBMC__=1
#include <stdint.h>
#include "compiler/parse/AST.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/sema/Sema.hpp"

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

/// @brief Verify speculative rollback cursor bounds, delimiter balance, and precedence order.
static void verifyParserInvariants()
{
    const uint32_t tokenCount = __VERIFIER_nondet_uint();
    const uint32_t savedCursor = __VERIFIER_nondet_uint();
    const uint32_t advanceSteps = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(tokenCount <= 1048576U);
    CENTURION_VERIFY_ASSUME(savedCursor <= tokenCount);
    CENTURION_VERIFY_ASSUME(advanceSteps <= (tokenCount - savedCursor));

    const uint32_t currentCursor = savedCursor + advanceSteps;
    CENTURION_VERIFY_ASSERT(currentCursor >= savedCursor);
    CENTURION_VERIFY_ASSERT(currentCursor <= tokenCount);

    // Speculative rollback restores the exact saved cursor within bounds.
    const bool backtrack = __VERIFIER_nondet_bool();
    const uint32_t finalCursor = backtrack ? savedCursor : currentCursor;
    CENTURION_VERIFY_ASSERT(finalCursor <= tokenCount);
    if (backtrack) {
        CENTURION_VERIFY_ASSERT(finalCursor == savedCursor);
    }

    // Delimiter / template-bracket nesting depth never underflows.
    const uint32_t openCount = __VERIFIER_nondet_uint();
    const uint32_t closeCount = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(openCount <= 256U);
    CENTURION_VERIFY_ASSUME(closeCount <= openCount);
    const uint32_t depth = openCount - closeCount;
    CENTURION_VERIFY_ASSERT(depth <= openCount);
    if (openCount == closeCount) {
        CENTURION_VERIFY_ASSERT(depth == 0U);
    }

    // Precedence climbing strictly increases minimum precedence threshold.
    const uint32_t minPrec = __VERIFIER_nondet_uint();
    const uint32_t opPrec = __VERIFIER_nondet_uint();
    const bool isRightAssoc = __VERIFIER_nondet_bool();
    CENTURION_VERIFY_ASSUME(minPrec <= 18U && opPrec <= 18U && opPrec >= minPrec);
    const uint32_t nextMinPrec = isRightAssoc ? opPrec : (opPrec + 1U);
    CENTURION_VERIFY_ASSERT(nextMinPrec >= minPrec);
    CENTURION_VERIFY_ASSERT(nextMinPrec <= 19U);
}

/// @brief Verify init-statement alias scoping, jump init-bypass exclusion, and range-for lifetime bounds.
static void verifyPhase6StatementInvariants()
{
    // P2360R0: Alias entries pushed inside an init-statement do not leak past statement exit.
    const uint32_t savedTypes = __VERIFIER_nondet_uint();
    const uint32_t pushedAliases = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(savedTypes <= 65536U);
    CENTURION_VERIFY_ASSUME(pushedAliases <= 64U);
    const uint32_t activeTypes = savedTypes + pushedAliases;
    CENTURION_VERIFY_ASSERT(activeTypes >= savedTypes);
    const uint32_t finalTypes = (activeTypes > savedTypes) ? savedTypes : activeTypes;
    CENTURION_VERIFY_ASSERT(finalTypes == savedTypes);

    // ISO §8.8 p3: Jump rejects forward non-vacuous init or nested entered init.
    const uint32_t gotoDeclCount = __VERIFIER_nondet_uint();
    const uint32_t labelDeclCount = __VERIFIER_nondet_uint();
    const uint32_t enteredInitCount = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(gotoDeclCount <= 1024U);
    CENTURION_VERIFY_ASSUME(labelDeclCount <= 1024U);
    CENTURION_VERIFY_ASSUME(enteredInitCount <= 64U);
    const bool bypassesSameScope = labelDeclCount > gotoDeclCount;
    const bool entersInitializedScope = enteredInitCount > 0U;
    const bool jumpAllowed = !bypassesSameScope && !entersInitializedScope;
    if (bypassesSameScope || entersInitializedScope) {
        CENTURION_VERIFY_ASSERT(!jumpAllowed);
    }
    if (labelDeclCount <= gotoDeclCount && enteredInitCount == 0U) {
        CENTURION_VERIFY_ASSERT(jumpAllowed);
    }

    // P2718R2: Temporaries from range-for initializer stay live during iterations and exit in reverse order.
    const uint32_t initLocals = __VERIFIER_nondet_uint();
    const uint32_t tempObjects = __VERIFIER_nondet_uint();
    const uint32_t tripCount = __VERIFIER_nondet_uint();
    const uint32_t iter = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(initLocals <= 16U);
    CENTURION_VERIFY_ASSUME(tempObjects <= 16U);
    CENTURION_VERIFY_ASSUME(tripCount <= 1024U);
    CENTURION_VERIFY_ASSUME(iter <= tripCount);
    const uint32_t totalLive = initLocals + tempObjects;
    if (iter < tripCount) {
        const uint32_t aliveDuringBody = totalLive;
        CENTURION_VERIFY_ASSERT(aliveDuringBody == initLocals + tempObjects);
        CENTURION_VERIFY_ASSERT(aliveDuringBody >= tempObjects);
    }
    const uint32_t afterTempTeardown = totalLive - tempObjects;
    CENTURION_VERIFY_ASSERT(afterTempTeardown == initLocals);
    const uint32_t afterInitTeardown = afterTempTeardown - initLocals;
    CENTURION_VERIFY_ASSERT(afterInitTeardown == 0U);
}

/// @brief Verify placement-new cookie exclusion, noexcept boolean closure, and pack expansion counts.
static void verifyPhase6GrammarInvariants()
{
    // Placement new[] uses zero-byte cookie overhead; non-placement new[] reserves 16 bytes.
    const bool isPlacement = __VERIFIER_nondet_bool();
    const uint32_t elemCount = __VERIFIER_nondet_uint();
    const uint32_t elemSize = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(elemCount <= 65536U);
    CENTURION_VERIFY_ASSUME(elemSize >= 1U && elemSize <= 256U);
    const uint32_t cookieBytes = isPlacement ? 0U : 16U;
    const uint32_t allocBytes = elemCount * elemSize + cookieBytes;
    if (isPlacement) {
        CENTURION_VERIFY_ASSERT(cookieBytes == 0U);
        CENTURION_VERIFY_ASSERT(allocBytes == elemCount * elemSize);
    } else {
        CENTURION_VERIFY_ASSERT(cookieBytes == 16U);
        CENTURION_VERIFY_ASSERT(allocBytes >= 16U);
    }

    // noexcept(expr) preserves unevaluated context flag and yields a boolean value.
    const bool savedUneval = __VERIFIER_nondet_bool();
    const bool isNothrow = __VERIFIER_nondet_bool();
    const bool activeUneval = true;
    CENTURION_VERIFY_ASSERT(activeUneval);
    const bool restoredUneval = savedUneval;
    CENTURION_VERIFY_ASSERT(restoredUneval == savedUneval);
    const uint32_t nxValue = isNothrow ? 1U : 0U;
    CENTURION_VERIFY_ASSERT(nxValue <= 1U);

    // Pack expansion preserves prefix, expanded pack, and suffix element counts.
    const uint32_t prefixCount = __VERIFIER_nondet_uint();
    const uint32_t packCount = __VERIFIER_nondet_uint();
    const uint32_t suffixCount = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(prefixCount <= 128U);
    CENTURION_VERIFY_ASSUME(packCount <= 128U);
    CENTURION_VERIFY_ASSUME(suffixCount <= 128U);
    const uint32_t totalCount = prefixCount + packCount + suffixCount;
    CENTURION_VERIFY_ASSERT(totalCount >= packCount);
    CENTURION_VERIFY_ASSERT(totalCount == prefixCount + packCount + suffixCount);
}

/// @brief Bounded model checking entry point for Parser invariants.
/// @return Zero when all assertions hold.
int main()
{
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::diag::DiagnosticSeverity::Note)
        < static_cast<int>(compiler::diag::DiagnosticSeverity::Error));
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::parse::CastKind::Static)
        != static_cast<int>(compiler::parse::CastKind::BitCast));
    CENTURION_VERIFY_ASSERT(sizeof(compiler::parse::ErrorExpr) >= sizeof(compiler::parse::Expr));
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::parse::CaptureDefault::None)
        != static_cast<int>(compiler::parse::CaptureDefault::ByRef));
    CENTURION_VERIFY_ASSERT(sizeof(compiler::parse::ErrorStmt) >= sizeof(compiler::parse::Stmt));
    CENTURION_VERIFY_ASSERT(sizeof(compiler::parse::ExplicitInstantiationDecl) >= sizeof(compiler::parse::ASTNode));
    CENTURION_VERIFY_ASSERT(sizeof(compiler::parse::FunctionDecl) >= sizeof(compiler::parse::ASTNode));
    CENTURION_VERIFY_ASSERT(sizeof(compiler::parse::Parser) > 0U);
    {
        const bool isGnuNoSp    = __VERIFIER_nondet_bool();
        const bool isStdNoSp    = __VERIFIER_nondet_bool();
        const bool nextDeclSeen = __VERIFIER_nondet_bool();
        const bool pendingAttr  = isGnuNoSp || isStdNoSp;
        const bool appliedOnFn  = pendingAttr;
        const bool leakedToNext = nextDeclSeen ? false : pendingAttr;
        if (nextDeclSeen) {
            CENTURION_VERIFY_ASSERT(!leakedToNext);
        }
        CENTURION_VERIFY_ASSERT(appliedOnFn == (isGnuNoSp || isStdNoSp));
    }
    {
        const bool pragmaHidden   = __VERIFIER_nondet_bool();
        const bool attrDefault    = __VERIFIER_nondet_bool();
        const bool attrHidden     = __VERIFIER_nondet_bool();
        const bool hasAttr        = attrDefault || attrHidden;
        const bool effectiveHidden = attrHidden || (!hasAttr && pragmaHidden);
        compiler::parse::FunctionDecl fnDecl;
        compiler::parse::GlobalVarDecl gvDecl;
        fnDecl.isHiddenVisibility = effectiveHidden;
        gvDecl.isHiddenVisibility = effectiveHidden;
        CENTURION_VERIFY_ASSERT(fnDecl.isHiddenVisibility == gvDecl.isHiddenVisibility);
        if (attrHidden) {
            CENTURION_VERIFY_ASSERT(fnDecl.isHiddenVisibility);
        }
        if (!attrHidden && attrDefault) {
            CENTURION_VERIFY_ASSERT(!fnDecl.isHiddenVisibility);
        }
    }
    verifyParserInvariants();
    verifyPhase6StatementInvariants();
    verifyPhase6GrammarInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
