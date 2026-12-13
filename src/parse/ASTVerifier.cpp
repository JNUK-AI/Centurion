/**
 * @file ASTVerifier.cpp
 * @brief Structural AST invariant checks executed before semantic analysis.
 */
#include "compiler/parse/ASTVerifier.hpp"

namespace compiler {

namespace {

    /**
     * @brief Verify structural integrity of an expression subtree.
     * @param expr Expression pointer to validate.
     * @param diag Diagnostic sink.
     * @return True if the expression subtree is structurally valid.
     */
    bool verifyExpr(const Expr* expr, DiagnosticsEngine& diag)
    {
        if (expr == nullptr) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Null AST expression node");
            return false;
        }
        if (dynamic_cast<const IntLiteralExpr*>(expr) != nullptr || dynamic_cast<const BoolLiteralExpr*>(expr) != nullptr) {
            return true;
        }
        if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
            if (ref->name.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, ref->location, "Empty DeclRefExpr name");
                return false;
            }
            return true;
        }
        if (const auto* unary = dynamic_cast<const UnaryExpr*>(expr)) {
            return verifyExpr(unary->operand, diag);
        }
        if (const auto* binary = dynamic_cast<const BinaryExpr*>(expr)) {
            return verifyExpr(binary->lhs, diag) && verifyExpr(binary->rhs, diag);
        }
        if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
            if (call->callee.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, call->location, "Empty CallExpr callee");
                return false;
            }
            for (const Expr* arg : call->args) {
                if (!verifyExpr(arg, diag)) {
                    return false;
                }
            }
            return true;
        }

        diag.emitError(DiagnosticId::VerifierFailure, expr->location, "Unknown AST expression node");
        return false;
    }

    /**
     * @brief Verify structural integrity of a statement subtree.
     * @param stmt Statement pointer to validate.
     * @param diag Diagnostic sink.
     * @return True if the statement subtree is structurally valid.
     */
    bool verifyStmt(const Stmt* stmt, DiagnosticsEngine& diag)
    {
        if (stmt == nullptr) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Null AST statement node");
            return false;
        }
        if (const auto* varDecl = dynamic_cast<const VarDeclStmt*>(stmt)) {
            if (varDecl->name.empty() || varDecl->type == TypeKind::Void) {
                diag.emitError(DiagnosticId::VerifierFailure, varDecl->location, "Invalid VarDeclStmt");
                return false;
            }
            if (varDecl->initializer != nullptr) {
                return verifyExpr(varDecl->initializer, diag);
            }
            return true;
        }
        if (const auto* ret = dynamic_cast<const ReturnStmt*>(stmt)) {
            if (ret->value != nullptr) {
                return verifyExpr(ret->value, diag);
            }
            return true;
        }
        if (const auto* exprStmt = dynamic_cast<const ExprStmt*>(stmt)) {
            return verifyExpr(exprStmt->expr, diag);
        }
        if (const auto* ifStmt = dynamic_cast<const IfStmt*>(stmt)) {
            if (!verifyExpr(ifStmt->condition, diag) || !verifyStmt(ifStmt->thenBranch, diag)) {
                return false;
            }
            if (ifStmt->elseBranch != nullptr && !verifyStmt(ifStmt->elseBranch, diag)) {
                return false;
            }
            return true;
        }
        if (const auto* block = dynamic_cast<const CompoundStmt*>(stmt)) {
            for (const Stmt* child : block->statements) {
                if (!verifyStmt(child, diag)) {
                    return false;
                }
            }
            return true;
        }

        diag.emitError(DiagnosticId::VerifierFailure, stmt->location, "Unknown AST statement node");
        return false;
    }

} // namespace

bool ASTVerifier::verify(const TranslationUnit* tu, DiagnosticsEngine& diag)
{
    if (tu == nullptr) {
        diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Null TranslationUnit");
        return false;
    }

    for (const FunctionDecl* fn : tu->functions) {
        if (fn == nullptr || fn->name.empty()) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Invalid FunctionDecl");
            return false;
        }
        for (const ParamDecl& param : fn->params) {
            if (param.name.empty() || param.type == TypeKind::Void) {
                diag.emitError(DiagnosticId::VerifierFailure, param.location, "Invalid ParamDecl");
                return false;
            }
        }
        if (!fn->isDeclarationOnly) {
            if (fn->body == nullptr || !verifyStmt(fn->body, diag)) {
                return false;
            }
        }
    }
    return true;
}

} // namespace compiler
