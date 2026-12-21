/**
 * @file ASTVerifier.cpp
 * @brief Structural AST invariant checks executed before semantic analysis.
 */
#include "compiler/parse/ASTVerifier.hpp"

namespace compiler {

namespace {

    /**
     * @brief Verify that a canonical QualType belongs to the TranslationUnit TypeSystem.
     * @param type Checked Type descriptor.
     * @param ts Active TypeSystem pointer.
     * @param loc Source location for error reporting.
     * @param diag Diagnostic sink.
     * @return True when canonicalType is invalid or within TypeSystem bounds.
     */
    bool verifyCanonicalType(const Type& type, const TypeSystem* ts, SourceLocation loc, DiagnosticsEngine& diag)
    {
        if (ts != nullptr && type.canonicalType.isValid() && type.canonicalType.id >= ts->typeCount()) {
            diag.emitError(DiagnosticId::VerifierFailure, loc, "Out-of-bounds canonical TypeId");
            return false;
        }
        return true;
    }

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
        if (dynamic_cast<const IntLiteralExpr*>(expr) != nullptr
            || dynamic_cast<const FloatLiteralExpr*>(expr) != nullptr
            || dynamic_cast<const BoolLiteralExpr*>(expr) != nullptr
            || dynamic_cast<const NullLiteralExpr*>(expr) != nullptr
            || dynamic_cast<const StringLiteralExpr*>(expr) != nullptr
            || dynamic_cast<const ThisExpr*>(expr) != nullptr) {
            return true;
        }
        if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
            if (ref->name.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, ref->location, "Empty DeclRefExpr name");
                return false;
            }
            return true;
        }
        if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr)) {
            if (qref->name.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, qref->location, "Empty QualifiedRefExpr name");
                return false;
            }
            return true;
        }
        if (const auto* dcast = dynamic_cast<const DynamicCastExpr*>(expr)) {
            return verifyExpr(dcast->expr, diag);
        }
        if (const auto* tid = dynamic_cast<const TypeidExpr*>(expr)) {
            return tid->isType ? true : verifyExpr(tid->queryExpr, diag);
        }
        if (const auto* te = dynamic_cast<const ThrowExpr*>(expr)) {
            return te->isRethrow ? true : verifyExpr(te->value, diag);
        }
        if (const auto* ne = dynamic_cast<const NewExpr*>(expr)) {
            if (ne->placementAddr != nullptr && !verifyExpr(ne->placementAddr, diag)) {
                return false;
            }
            if (ne->isArray && !verifyExpr(ne->arrayCount, diag)) {
                return false;
            }
            for (const Expr* a : ne->args) {
                if (!verifyExpr(a, diag)) {
                    return false;
                }
            }
            return true;
        }
        if (const auto* de = dynamic_cast<const DeleteExpr*>(expr)) {
            return verifyExpr(de->operand, diag);
        }
        if (const auto* lam = dynamic_cast<const LambdaExpr*>(expr)) {
            if (lam->body == nullptr) {
                diag.emitError(DiagnosticId::VerifierFailure, lam->location, "LambdaExpr missing body");
                return false;
            }
            for (const Stmt* s : lam->body->statements) {
                if (s == nullptr) {
                    diag.emitError(DiagnosticId::VerifierFailure, lam->location, "Null statement in LambdaExpr");
                    return false;
                }
            }
            return true;
        }
        if (const auto* req = dynamic_cast<const RequiresExpr*>(expr)) {
            for (const RequiresRequirement& r : req->requirements) {
                if (r.kind != RequiresRequirementKind::Type && !verifyExpr(r.expr, diag)) {
                    return false;
                }
            }
            return true;
        }
        if (const auto* unary = dynamic_cast<const UnaryExpr*>(expr)) {
            return verifyExpr(unary->operand, diag);
        }
        if (const auto* inc = dynamic_cast<const IncDecExpr*>(expr)) {
            return verifyExpr(inc->operand, diag);
        }
        if (const auto* binary = dynamic_cast<const BinaryExpr*>(expr)) {
            return verifyExpr(binary->lhs, diag) && verifyExpr(binary->rhs, diag);
        }
        if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
            return verifyExpr(tern->condition, diag) && verifyExpr(tern->thenExpr, diag) && verifyExpr(tern->elseExpr, diag);
        }
        if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
            return verifyExpr(cast->expr, diag);
        }
        if (const auto* off = dynamic_cast<const OffsetofExpr*>(expr)) {
            if (off->memberPath.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, off->location, "Empty OffsetofExpr member path");
                return false;
            }
            return true;
        }
        if (const auto* nx = dynamic_cast<const NoexceptExpr*>(expr)) {
            if (nx->operand == nullptr) {
                diag.emitError(DiagnosticId::VerifierFailure, nx->location, "Empty NoexceptExpr operand");
                return false;
            }
            return verifyExpr(nx->operand, diag);
        }
        if (const auto* sz = dynamic_cast<const SizeofExpr*>(expr)) {
            if (sz->isPackSize) {
                if (sz->packName.empty()) {
                    diag.emitError(DiagnosticId::VerifierFailure, sz->location, "Empty sizeof pack name");
                    return false;
                }
                return true;
            }
            if (!sz->isType) {
                return verifyExpr(sz->queryExpr, diag);
            }
            return true;
        }
        if (const auto* pe = dynamic_cast<const PackExpansionExpr*>(expr)) {
            return verifyExpr(pe->pattern, diag);
        }
        if (dynamic_cast<const AlignofExpr*>(expr) != nullptr
            || dynamic_cast<const TypeTraitExpr*>(expr) != nullptr) {
            return true;
        }
        if (const auto* bva = dynamic_cast<const BuiltinVaExpr*>(expr)) {
            if (!verifyExpr(bva->listExpr, diag)) {
                return false;
            }
            if ((bva->kind == VaBuiltinKind::Start || bva->kind == VaBuiltinKind::Copy)
                && !verifyExpr(bva->secondExpr, diag)) {
                return false;
            }
            return true;
        }
        if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
            if (mem->memberName.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, mem->location, "Empty MemberExpr field");
                return false;
            }
            return verifyExpr(mem->base, diag);
        }
        if (const auto* sub = dynamic_cast<const SubscriptExpr*>(expr)) {
            if (!verifyExpr(sub->base, diag)) {
                return false;
            }
            if (!sub->indices.empty()) {
                for (const Expr* idx : sub->indices) {
                    if (!verifyExpr(idx, diag)) {
                        return false;
                    }
                }
                return true;
            }
            if (sub->index != nullptr) {
                return verifyExpr(sub->index, diag);
            }
            return true;
        }
        if (dynamic_cast<const ErrorExpr*>(expr) != nullptr) {
            return true;
        }
        if (const auto* ad = dynamic_cast<const AutoDecayExpr*>(expr)) {
            return verifyExpr(ad->operand, diag);
        }
        if (const auto* fe = dynamic_cast<const FoldExpr*>(expr)) {
            if (fe->init != nullptr && !verifyExpr(fe->init, diag)) {
                return false;
            }
            return verifyExpr(fe->pattern, diag);
        }
        if (const auto* init = dynamic_cast<const InitListExpr*>(expr)) {
            for (const Expr* elem : init->elements) {
                if (!verifyExpr(elem, diag)) {
                    return false;
                }
            }
            return true;
        }
        if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
            if (call->callee.empty() && call->calleeExpr == nullptr) {
                diag.emitError(DiagnosticId::VerifierFailure, call->location, "Empty CallExpr callee");
                return false;
            }
            if (call->calleeExpr != nullptr && !verifyExpr(call->calleeExpr, diag)) {
                return false;
            }
            for (const Expr* arg : call->args) {
                if (!verifyExpr(arg, diag)) {
                    return false;
                }
            }
            return true;
        }
        if (const auto* cy = dynamic_cast<const CoYieldExpr*>(expr)) {
            return cy->value != nullptr && verifyExpr(cy->value, diag);
        }
        if (const auto* ca = dynamic_cast<const CoAwaitExpr*>(expr)) {
            return ca->operand != nullptr && verifyExpr(ca->operand, diag);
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
            if (varDecl->name.empty()
                || (!varDecl->richType.isPointer()
                    && (varDecl->type == TypeKind::Void || varDecl->richType.base == BaseTypeKind::Void))) {
                diag.emitError(DiagnosticId::VerifierFailure, varDecl->location, "Invalid VarDeclStmt");
                return false;
            }
            if (varDecl->initializer != nullptr && !verifyExpr(varDecl->initializer, diag)) {
                return false;
            }
            for (const Expr* elem : varDecl->initValues) {
                if (!verifyExpr(elem, diag)) {
                    return false;
                }
            }
            return true;
        }
        if (const auto* ret = dynamic_cast<const ReturnStmt*>(stmt)) {
            if (ret->value != nullptr) {
                return verifyExpr(ret->value, diag);
            }
            return true;
        }
        if (const auto* cret = dynamic_cast<const CoReturnStmt*>(stmt)) {
            return cret->value == nullptr || verifyExpr(cret->value, diag);
        }
        if (const auto* exprStmt = dynamic_cast<const ExprStmt*>(stmt)) {
            return verifyExpr(exprStmt->expr, diag);
        }
        if (const auto* ic = dynamic_cast<const IfConstevalStmt*>(stmt)) {
            if (!verifyStmt(ic->constevalBranch, diag)) {
                return false;
            }
            if (ic->runtimeBranch != nullptr && !verifyStmt(ic->runtimeBranch, diag)) {
                return false;
            }
            return true;
        }
        if (const auto* ts = dynamic_cast<const TryStmt*>(stmt)) {
            if (!verifyStmt(ts->tryBody, diag)) {
                return false;
            }
            for (const CatchClause& cc : ts->catches) {
                if (!verifyStmt(cc.body, diag)) {
                    return false;
                }
            }
            return true;
        }
        if (const auto* ifStmt = dynamic_cast<const IfStmt*>(stmt)) {
            if (ifStmt->init != nullptr && !verifyStmt(ifStmt->init, diag)) {
                return false;
            }
            if (!verifyExpr(ifStmt->condition, diag) || !verifyStmt(ifStmt->thenBranch, diag)) {
                return false;
            }
            if (ifStmt->elseBranch != nullptr && !verifyStmt(ifStmt->elseBranch, diag)) {
                return false;
            }
            return true;
        }
        if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
            return verifyExpr(ws->condition, diag) && verifyStmt(ws->body, diag);
        }
        if (const auto* dw = dynamic_cast<const DoWhileStmt*>(stmt)) {
            return verifyStmt(dw->body, diag) && verifyExpr(dw->condition, diag);
        }
        if (const auto* sw = dynamic_cast<const SwitchStmt*>(stmt)) {
            if (sw->init != nullptr && !verifyStmt(sw->init, diag)) {
                return false;
            }
            if (!verifyExpr(sw->condition, diag)) {
                return false;
            }
            for (const SwitchCase& sc : sw->cases) {
                if (!sc.isDefault && !verifyExpr(sc.value, diag)) {
                    return false;
                }
                for (const Stmt* s : sc.body) {
                    if (!verifyStmt(s, diag)) {
                        return false;
                    }
                }
            }
            return true;
        }
        if (const auto* ls = dynamic_cast<const LabelStmt*>(stmt)) {
            if (ls->labelName.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, ls->location, "Empty LabelStmt name");
                return false;
            }
            return verifyStmt(ls->stmt, diag);
        }
        if (const auto* gs = dynamic_cast<const GotoStmt*>(stmt)) {
            if (gs->targetLabel.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, gs->location, "Empty GotoStmt label");
                return false;
            }
            return true;
        }
        if (const auto* rf = dynamic_cast<const RangeForStmt*>(stmt)) {
            if (rf->init != nullptr && !verifyStmt(rf->init, diag)) {
                return false;
            }
            if (rf->varName.empty() && rf->bindingNames.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, rf->location, "Empty RangeForStmt variable");
                return false;
            }
            return verifyExpr(rf->rangeExpr, diag) && verifyStmt(rf->body, diag);
        }
        if (const auto* sb = dynamic_cast<const StructuredBindingStmt*>(stmt)) {
            if (sb->names.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, sb->location, "Empty StructuredBindingStmt names");
                return false;
            }
            return verifyExpr(sb->initializer, diag);
        }
        if (dynamic_cast<const ErrorStmt*>(stmt) != nullptr) {
            return true;
        }
        if (const auto* as = dynamic_cast<const AssumeStmt*>(stmt)) {
            return verifyExpr(as->condition, diag);
        }
        if (const auto* ud = dynamic_cast<const UsingDecl*>(stmt)) {
            if (ud->scopes.empty() && ud->name.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, ud->location, "Empty UsingDecl target");
                return false;
            }
            return true;
        }
        if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
            if (fs->init != nullptr && !verifyStmt(fs->init, diag)) {
                return false;
            }
            if (fs->condition != nullptr && !verifyExpr(fs->condition, diag)) {
                return false;
            }
            if (fs->increment != nullptr && !verifyExpr(fs->increment, diag)) {
                return false;
            }
            return verifyStmt(fs->body, diag);
        }
        if (dynamic_cast<const BreakStmt*>(stmt) != nullptr || dynamic_cast<const ContinueStmt*>(stmt) != nullptr) {
            return true;
        }
        if (const auto* sa = dynamic_cast<const StaticAssertDecl*>(stmt)) {
            return verifyExpr(sa->condition, diag);
        }
        if (const auto* asmStmt = dynamic_cast<const AsmStmt*>(stmt)) {
            if (asmStmt->asmTemplate.empty() && !asmStmt->isVolatile && asmStmt->clobbers.empty()) {
                diag.emitError(DiagnosticId::InvalidInlineAsm, asmStmt->location, "Empty asm template");
                return false;
            }
            for (const auto& op : asmStmt->outputs) {
                if (!verifyExpr(op.expr, diag)) {
                    return false;
                }
            }
            for (const auto& op : asmStmt->inputs) {
                if (!verifyExpr(op.expr, diag)) {
                    return false;
                }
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

    for (const StaticAssertDecl* sa : tu->staticAsserts) {
        if (sa == nullptr || !verifyExpr(sa->condition, diag)) {
            return false;
        }
    }

    for (const UsingDecl* ud : tu->usingDecls) {
        if (ud == nullptr || !verifyStmt(ud, diag)) {
            return false;
        }
    }

    for (const GlobalVarDecl* gv : tu->globals) {
        if (gv == nullptr || !verifyCanonicalType(gv->type, tu->typeSystem, gv->location, diag)) {
            return false;
        }
    }

    for (const DeductionGuideDecl* dg : tu->deductionGuides) {
        if (dg == nullptr || dg->name.empty()) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Invalid DeductionGuideDecl");
            return false;
        }
    }

    for (const StructDecl* sd : tu->structs) {
        if (sd == nullptr || sd->name.empty()) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Invalid StructDecl");
            return false;
        }
        for (const StaticAssertDecl* sa : sd->staticAsserts) {
            if (sa == nullptr || !verifyExpr(sa->condition, diag)) {
                return false;
            }
        }
        for (const StructField& field : sd->fields) {
            if (!verifyCanonicalType(field.type, tu->typeSystem, sd->location, diag)) {
                return false;
            }
        }
        for (const FunctionDecl* method : sd->methods) {
            if (method == nullptr || method->name.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Invalid Struct Method");
                return false;
            }
            if (!verifyCanonicalType(method->returnRichType, tu->typeSystem, method->location, diag)) {
                return false;
            }
            if (!method->isDeclarationOnly && (method->body == nullptr || !verifyStmt(method->body, diag))) {
                return false;
            }
            for (const CatchClause& cc : method->functionTryCatches) {
                if (!verifyStmt(cc.body, diag)) {
                    return false;
                }
            }
        }
        for (const FunctionDecl* friendFn : sd->friendFunctions) {
            if (friendFn == nullptr || friendFn->name.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Invalid Struct Friend Function");
                return false;
            }
            if (!verifyCanonicalType(friendFn->returnRichType, tu->typeSystem, friendFn->location, diag)) {
                return false;
            }
            if (!friendFn->isDeclarationOnly && (friendFn->body == nullptr || !verifyStmt(friendFn->body, diag))) {
                return false;
            }
        }
    }

    for (const FunctionDecl* fn : tu->functions) {
        if (fn == nullptr || fn->name.empty()) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Invalid FunctionDecl");
            return false;
        }
        if (!verifyCanonicalType(fn->returnRichType, tu->typeSystem, fn->location, diag)) {
            return false;
        }
        for (const ParamDecl& param : fn->params) {
            if (!verifyCanonicalType(param.richType, tu->typeSystem, param.location, diag)) {
                return false;
            }
            if (param.name.empty() || (!param.richType.isPointer() && (param.type == TypeKind::Void || param.richType.base == BaseTypeKind::Void))) {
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
