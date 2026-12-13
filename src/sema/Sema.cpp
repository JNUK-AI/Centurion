/**
 * @file Sema.cpp
 * @brief Semantic analysis, type checking, scope lookup, and return-path verification.
 */
#include "compiler/sema/Sema.hpp"

namespace compiler {

namespace {

    /**
     * @brief Check if a type is an integral or boolean scalar type.
     * @param type TypeKind to check.
     * @return True for Bool, Int32, and Int64.
     */
    bool isValueType(TypeKind type)
    {
        return type == TypeKind::Bool || type == TypeKind::Int32 || type == TypeKind::Int64;
    }

    /**
     * @brief Compute usual arithmetic conversion type for two scalar operands.
     * @param lhs Left operand type.
     * @param rhs Right operand type.
     * @return Common promoted TypeKind.
     */
    TypeKind promoteTypes(TypeKind lhs, TypeKind rhs)
    {
        if (lhs == TypeKind::Int64 || rhs == TypeKind::Int64) {
            return TypeKind::Int64;
        }
        return TypeKind::Int32;
    }

} // namespace

Sema::Sema(const TargetInfo& target, DiagnosticsEngine& diagnostics)
    : target_(target)
    , diagnostics_(diagnostics)
{
}

bool Sema::analyze(TranslationUnit* tu)
{
    (void)target_;
    if (tu == nullptr) {
        return false;
    }

    functions_.clear();
    scopes_.clear();

    // First pass: register function declarations and definitions.
    for (FunctionDecl* fn : tu->functions) {
        std::vector<TypeKind> paramTypes;
        paramTypes.reserve(fn->params.size());
        for (const ParamDecl& param : fn->params) {
            paramTypes.push_back(param.type);
        }

        const auto it = functions_.find(fn->name);
        if (it != functions_.end()) {
            if (!fn->isDeclarationOnly && it->second.hasBody) {
                diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, fn->location, fn->name);
                return false;
            }
            if (it->second.returnType != fn->returnType || it->second.paramTypes != paramTypes) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, fn->location, fn->name);
                return false;
            }
            if (!fn->isDeclarationOnly) {
                it->second.hasBody = true;
            }
        } else {
            functions_.emplace(
                fn->name,
                FunctionSignature { fn->returnType, std::move(paramTypes), fn->linkage, !fn->isDeclarationOnly });
        }
    }

    // Second pass: analyze function bodies.
    for (FunctionDecl* fn : tu->functions) {
        if (!fn->isDeclarationOnly) {
            if (!analyzeFunction(fn)) {
                return false;
            }
        }
    }
    return true;
}

bool Sema::analyzeFunction(FunctionDecl* func)
{
    scopes_.clear();
    scopes_.emplace_back();

    for (const ParamDecl& param : func->params) {
        if (!scopes_.back().emplace(param.name, param.type).second) {
            diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, param.location, param.name);
            return false;
        }
    }

    bool alwaysReturns = false;
    for (Stmt* stmt : func->body->statements) {
        bool stmtReturns = false;
        if (!analyzeStmt(stmt, func->returnType, stmtReturns)) {
            return false;
        }
        alwaysReturns = alwaysReturns || stmtReturns;
    }

    if (func->returnType != TypeKind::Void && !alwaysReturns) {
        // [ISO/IEC 14882:2024 §6.9.3.1] Falling off the end of main returns 0 implicitly.
        if (func->name != "main") {
            diagnostics_.emitError(DiagnosticId::MissingReturnStatement, func->location, func->name);
            return false;
        }
    }
    return true;
}

bool Sema::analyzeStmt(Stmt* stmt, TypeKind expectedReturn, bool& outAlwaysReturns)
{
    outAlwaysReturns = false;

    if (auto* block = dynamic_cast<CompoundStmt*>(stmt)) {
        scopes_.emplace_back();
        for (Stmt* child : block->statements) {
            bool childReturns = false;
            if (!analyzeStmt(child, expectedReturn, childReturns)) {
                return false;
            }
            outAlwaysReturns = outAlwaysReturns || childReturns;
        }
        scopes_.pop_back();
        return true;
    }

    if (auto* varDecl = dynamic_cast<VarDeclStmt*>(stmt)) {
        if (!isValueType(varDecl->type)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
            return false;
        }
        if (varDecl->initializer != nullptr) {
            if (!analyzeExpr(varDecl->initializer)) {
                return false;
            }
            if (!isValueType(varDecl->initializer->inferredType)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                return false;
            }
        }
        if (!scopes_.back().emplace(varDecl->name, varDecl->type).second) {
            diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, varDecl->location, varDecl->name);
            return false;
        }
        return true;
    }

    if (auto* ret = dynamic_cast<ReturnStmt*>(stmt)) {
        if (expectedReturn == TypeKind::Void) {
            if (ret->value != nullptr) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, ret->location, "void return");
                return false;
            }
        } else {
            if (ret->value == nullptr || !analyzeExpr(ret->value) || !isValueType(ret->value->inferredType)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, ret->location, "return value");
                return false;
            }
        }
        outAlwaysReturns = true;
        return true;
    }

    if (auto* exprStmt = dynamic_cast<ExprStmt*>(stmt)) {
        return analyzeExpr(exprStmt->expr);
    }

    if (auto* ifStmt = dynamic_cast<IfStmt*>(stmt)) {
        if (!analyzeExpr(ifStmt->condition) || !isValueType(ifStmt->condition->inferredType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, ifStmt->location, "if condition");
            return false;
        }
        bool thenReturns = false;
        if (!analyzeStmt(ifStmt->thenBranch, expectedReturn, thenReturns)) {
            return false;
        }
        bool elseReturns = false;
        if (ifStmt->elseBranch != nullptr) {
            if (!analyzeStmt(ifStmt->elseBranch, expectedReturn, elseReturns)) {
                return false;
            }
        }
        outAlwaysReturns = thenReturns && elseReturns;
        return true;
    }

    return false;
}

bool Sema::analyzeExpr(Expr* expr)
{
    if (auto* lit = dynamic_cast<IntLiteralExpr*>(expr)) {
        lit->inferredType = lit->is64Bit ? TypeKind::Int64 : TypeKind::Int32;
        return true;
    }

    if (auto* lit = dynamic_cast<BoolLiteralExpr*>(expr)) {
        lit->inferredType = TypeKind::Bool;
        return true;
    }

    if (auto* ref = dynamic_cast<DeclRefExpr*>(expr)) {
        TypeKind foundType = TypeKind::Int32;
        if (!lookupVar(ref->name, foundType)) {
            diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, ref->location, ref->name);
            return false;
        }
        ref->inferredType = foundType;
        return true;
    }

    if (auto* unary = dynamic_cast<UnaryExpr*>(expr)) {
        if (!analyzeExpr(unary->operand) || !isValueType(unary->operand->inferredType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, unary->location, "unary operand");
            return false;
        }
        if (unary->op == UnaryOp::LogicalNot) {
            unary->inferredType = TypeKind::Bool;
        } else {
            unary->inferredType = (unary->operand->inferredType == TypeKind::Int64) ? TypeKind::Int64 : TypeKind::Int32;
        }
        return true;
    }

    if (auto* binary = dynamic_cast<BinaryExpr*>(expr)) {
        if (binary->op == BinaryOp::Assign) {
            auto* lhsRef = dynamic_cast<DeclRefExpr*>(binary->lhs);
            if (lhsRef == nullptr || !analyzeExpr(lhsRef) || !analyzeExpr(binary->rhs)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "assignment");
                return false;
            }
            if (!isValueType(binary->rhs->inferredType)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "assignment rhs");
                return false;
            }
            binary->inferredType = lhsRef->inferredType;
            return true;
        }

        if (!analyzeExpr(binary->lhs) || !analyzeExpr(binary->rhs)) {
            return false;
        }
        if (!isValueType(binary->lhs->inferredType) || !isValueType(binary->rhs->inferredType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "binary operand");
            return false;
        }

        switch (binary->op) {
        case BinaryOp::Eq:
        case BinaryOp::Ne:
        case BinaryOp::Lt:
        case BinaryOp::Le:
        case BinaryOp::Gt:
        case BinaryOp::Ge:
            binary->inferredType = TypeKind::Bool;
            break;
        case BinaryOp::Shl:
        case BinaryOp::Shr:
            binary->inferredType = (binary->lhs->inferredType == TypeKind::Int64) ? TypeKind::Int64 : TypeKind::Int32;
            break;
        default:
            binary->inferredType = promoteTypes(binary->lhs->inferredType, binary->rhs->inferredType);
            break;
        }
        return true;
    }

    if (auto* call = dynamic_cast<CallExpr*>(expr)) {
        const auto it = functions_.find(call->callee);
        if (it == functions_.end()) {
            diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, call->location, call->callee);
            return false;
        }
        if (call->args.size() != it->second.paramTypes.size()) {
            diagnostics_.emitError(DiagnosticId::ArgumentCountMismatch, call->location, call->callee);
            return false;
        }
        for (Expr* arg : call->args) {
            if (!analyzeExpr(arg) || !isValueType(arg->inferredType)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, call->location, call->callee);
                return false;
            }
        }
        call->inferredType = it->second.returnType;
        return true;
    }

    return false;
}

bool Sema::lookupVar(const std::string& name, TypeKind& outType) const
{
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        const auto found = it->find(name);
        if (found != it->end()) {
            outType = found->second;
            return true;
        }
    }
    return false;
}

} // namespace compiler
