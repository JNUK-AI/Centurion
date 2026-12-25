/**
 * @file ASTVerifierExpr.cpp
 * @brief Expression node structural invariant checks for ASTVerifier.
 */
#include "ASTVerifierInternal.hpp"

#include <type_traits>
#include <vector>

/// @cond INTERNAL
namespace compiler::parse {

namespace {

bool isLeafExprNode(const Expr* expr)
{
    return (dynamic_cast<const IntLiteralExpr*>(expr) != nullptr)
        || (dynamic_cast<const FloatLiteralExpr*>(expr) != nullptr)
        || (dynamic_cast<const BoolLiteralExpr*>(expr) != nullptr)
        || (dynamic_cast<const NullLiteralExpr*>(expr) != nullptr)
        || (dynamic_cast<const StringLiteralExpr*>(expr) != nullptr) || (dynamic_cast<const ThisExpr*>(expr) != nullptr)
        || (dynamic_cast<const AlignofExpr*>(expr) != nullptr) || (dynamic_cast<const TypeTraitExpr*>(expr) != nullptr)
        || (dynamic_cast<const ErrorExpr*>(expr) != nullptr);
}

bool checkNamedExprNode(const Expr* expr, bool& handled, compiler::diag::DiagnosticsEngine& diag)
{
    const auto* ref = dynamic_cast<const DeclRefExpr*>(expr);
    if (ref != nullptr) {
        handled = true;
        if (ref->name.empty()) {
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, ref->location, "Empty DeclRefExpr name");
            return false;
        }
        return true;
    }
    const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr);
    if (qref != nullptr) {
        handled = true;
        if (qref->name.empty()) {
            diag.emitError(
                compiler::diag::DiagnosticId::VerifierFailure, qref->location, "Empty QualifiedRefExpr name");
            return false;
        }
        return true;
    }
    const auto* off = dynamic_cast<const OffsetofExpr*>(expr);
    if (off != nullptr) {
        handled = true;
        if (off->memberPath.empty()) {
            diag.emitError(
                compiler::diag::DiagnosticId::VerifierFailure, off->location, "Empty OffsetofExpr member path");
            return false;
        }
        return true;
    }
    return true;
}

bool checkTypeOrSpecialExpr(
    const Expr* expr, bool& handled, std::vector<VerifyWorkItem>& work, compiler::diag::DiagnosticsEngine& diag)
{
    const auto* lam = dynamic_cast<const LambdaExpr*>(expr);
    if (lam != nullptr) {
        handled = true;
        if (lam->body == nullptr) {
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, lam->location, "LambdaExpr missing body");
            return false;
        }
        for (const Stmt* s : lam->body->statements) {
            if (s == nullptr) {
                diag.emitError(
                    compiler::diag::DiagnosticId::VerifierFailure, lam->location, "Null statement in LambdaExpr");
                return false;
            }
        }
        return true;
    }
    const auto* req = dynamic_cast<const RequiresExpr*>(expr);
    if (req != nullptr) {
        handled = true;
        for (const RequiresRequirement& r : req->requirements) {
            if (r.kind != RequiresRequirementKind::Type) {
                pushExprWork(work, r.expr);
            }
        }
        return true;
    }
    const auto* sz = dynamic_cast<const SizeofExpr*>(expr);
    if (sz != nullptr) {
        handled = true;
        if (sz->isPackSize) {
            if (sz->packName.empty()) {
                diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, sz->location, "Empty sizeof pack name");
                return false;
            }
            return true;
        }
        if (!sz->isType) {
            pushExprWork(work, sz->queryExpr);
        }
        return true;
    }
    return true;
}

bool checkSingleChildExpr(
    const Expr* expr, bool& handled, std::vector<VerifyWorkItem>& work, compiler::diag::DiagnosticsEngine& diag)
{
    const auto* dcast = dynamic_cast<const DynamicCastExpr*>(expr);
    if (dcast != nullptr) {
        handled = true;
        pushExprWork(work, dcast->expr);
        return true;
    }
    const auto* tid = dynamic_cast<const TypeidExpr*>(expr);
    if (tid != nullptr) {
        handled = true;
        if (!tid->isType) {
            pushExprWork(work, tid->queryExpr);
        }
        return true;
    }
    const auto* te = dynamic_cast<const ThrowExpr*>(expr);
    if (te != nullptr) {
        handled = true;
        if (!te->isRethrow) {
            pushExprWork(work, te->value);
        }
        return true;
    }
    const auto* nx = dynamic_cast<const NoexceptExpr*>(expr);
    if (nx != nullptr) {
        handled = true;
        if (nx->operand == nullptr) {
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, nx->location, "Empty NoexceptExpr operand");
            return false;
        }
        pushExprWork(work, nx->operand);
        return true;
    }
    return true;
}

bool checkUnaryLikeExpr(const Expr* expr, bool& handled, std::vector<VerifyWorkItem>& work)
{
    const auto* de = dynamic_cast<const DeleteExpr*>(expr);
    if (de != nullptr) {
        handled = true;
        pushExprWork(work, de->operand);
        return true;
    }
    const auto* unary = dynamic_cast<const UnaryExpr*>(expr);
    if (unary != nullptr) {
        handled = true;
        pushExprWork(work, unary->operand);
        return true;
    }
    const auto* inc = dynamic_cast<const IncDecExpr*>(expr);
    if (inc != nullptr) {
        handled = true;
        pushExprWork(work, inc->operand);
        return true;
    }
    const auto* cast = dynamic_cast<const CastExpr*>(expr);
    if (cast != nullptr) {
        handled = true;
        pushExprWork(work, cast->expr);
        return true;
    }
    const auto* pe = dynamic_cast<const PackExpansionExpr*>(expr);
    if (pe != nullptr) {
        handled = true;
        pushExprWork(work, pe->pattern);
        return true;
    }
    const auto* ad = dynamic_cast<const AutoDecayExpr*>(expr);
    if (ad != nullptr) {
        handled = true;
        pushExprWork(work, ad->operand);
        return true;
    }
    return true;
}

bool checkAggregateExpr(
    const Expr* expr, bool& handled, std::vector<VerifyWorkItem>& work, compiler::diag::DiagnosticsEngine& diag)
{
    const auto* ne = dynamic_cast<const NewExpr*>(expr);
    if (ne != nullptr) {
        handled = true;
        pushExprListReverse(work, ne->args);
        if (ne->isArray) {
            pushExprWork(work, ne->arrayCount);
        }
        if (ne->placementAddr != nullptr) {
            pushExprWork(work, ne->placementAddr);
        }
        return true;
    }
    const auto* mem = dynamic_cast<const MemberExpr*>(expr);
    if (mem != nullptr) {
        handled = true;
        if (mem->memberName.empty()) {
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, mem->location, "Empty MemberExpr field");
            return false;
        }
        pushExprWork(work, mem->base);
        return true;
    }
    const auto* call = dynamic_cast<const CallExpr*>(expr);
    if (call != nullptr) {
        handled = true;
        if (call->callee.empty() && (call->calleeExpr == nullptr)) {
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, call->location, "Empty CallExpr callee");
            return false;
        }
        pushExprListReverse(work, call->args);
        if (call->calleeExpr != nullptr) {
            pushExprWork(work, call->calleeExpr);
        }
        return true;
    }
    return true;
}

bool checkMultiChildExpr(const Expr* expr, bool& handled, std::vector<VerifyWorkItem>& work)
{
    const auto* binary = dynamic_cast<const BinaryExpr*>(expr);
    if (binary != nullptr) {
        handled = true;
        pushExprWork(work, binary->rhs);
        pushExprWork(work, binary->lhs);
        return true;
    }
    const auto* tern = dynamic_cast<const TernaryExpr*>(expr);
    if (tern != nullptr) {
        handled = true;
        pushExprWork(work, tern->elseExpr);
        pushExprWork(work, tern->thenExpr);
        pushExprWork(work, tern->condition);
        return true;
    }
    const auto* bva = dynamic_cast<const BuiltinVaExpr*>(expr);
    if (bva != nullptr) {
        handled = true;
        if ((bva->kind == VaBuiltinKind::Start) || (bva->kind == VaBuiltinKind::Copy)) {
            pushExprWork(work, bva->secondExpr);
        }
        pushExprWork(work, bva->listExpr);
        return true;
    }
    const auto* fe = dynamic_cast<const FoldExpr*>(expr);
    if (fe != nullptr) {
        handled = true;
        pushExprWork(work, fe->pattern);
        if (fe->init != nullptr) {
            pushExprWork(work, fe->init);
        }
        return true;
    }
    return true;
}

bool checkSubscriptInitCoroExpr(const Expr* expr, bool& handled, std::vector<VerifyWorkItem>& work)
{
    const auto* sub = dynamic_cast<const SubscriptExpr*>(expr);
    if (sub != nullptr) {
        handled = true;
        if (!sub->indices.empty()) {
            pushExprListReverse(work, sub->indices);
        } else if (sub->index != nullptr) {
            pushExprWork(work, sub->index);
        } else {
            // Unindexed subscript placeholder requires only base validation.
        }
        pushExprWork(work, sub->base);
        return true;
    }
    const auto* init = dynamic_cast<const InitListExpr*>(expr);
    if (init != nullptr) {
        handled = true;
        pushExprListReverse(work, init->elements);
        return true;
    }
    const auto* cy = dynamic_cast<const CoYieldExpr*>(expr);
    if (cy != nullptr) {
        handled = true;
        if (cy->value == nullptr) {
            return false;
        }
        pushExprWork(work, cy->value);
        return true;
    }
    const auto* ca = dynamic_cast<const CoAwaitExpr*>(expr);
    if (ca != nullptr) {
        handled = true;
        if (ca->operand == nullptr) {
            return false;
        }
        pushExprWork(work, ca->operand);
        return true;
    }
    return true;
}

bool checkExprCategories(
    const Expr* expr, bool& handled, std::vector<VerifyWorkItem>& work, compiler::diag::DiagnosticsEngine& diag)
{
    if (!checkNamedExprNode(expr, handled, diag) || (!handled && !checkTypeOrSpecialExpr(expr, handled, work, diag))) {
        return false;
    }
    if (!handled && !checkSingleChildExpr(expr, handled, work, diag)) {
        return false;
    }
    if (!handled && !checkUnaryLikeExpr(expr, handled, work)) {
        return false;
    }
    return true;
}

} // namespace

bool stepVerifyExpr(const Expr* expr, std::vector<VerifyWorkItem>& work, compiler::diag::DiagnosticsEngine& diag)
{
    if (expr == nullptr) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "Null AST expression node");
        return false;
    }
    if (isLeafExprNode(expr)) {
        return true;
    }
    bool handled = false;
    if (!checkExprCategories(expr, handled, work, diag)) {
        return false;
    }
    if (!handled && !checkAggregateExpr(expr, handled, work, diag)) {
        return false;
    }
    if (!handled && !checkMultiChildExpr(expr, handled, work)) {
        return false;
    }
    if (!handled && !checkSubscriptInitCoroExpr(expr, handled, work)) {
        return false;
    }
    if (!handled) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, expr->location, "Unknown AST expression node");
        return false;
    }
    return true;
}

} // namespace compiler::parse
/// @endcond
