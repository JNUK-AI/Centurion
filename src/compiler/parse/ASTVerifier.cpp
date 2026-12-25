/**
 * @file ASTVerifier.cpp
 * @brief Structural AST invariant checks executed before semantic analysis.
 */
#include "ASTVerifierInternal.hpp"

#include <type_traits>
#include <vector>

namespace compiler::parse {

namespace {

/**
 * @brief Verify that a canonical QualType belongs to the TranslationUnit TypeSystem.
 * @param type Checked Type descriptor.
 * @param ts Active TypeSystem pointer.
 * @param loc Source location for error reporting.
 * @param diag Diagnostic sink.
 * @return True when canonicalType is invalid or within TypeSystem bounds.
 */
bool verifyCanonicalType(
    const Type& type, const TypeSystem* ts, compiler::diag::SourceLocation loc, compiler::diag::DiagnosticsEngine& diag)
{
    if ((ts != nullptr) && type.canonicalType.isValid() && (type.canonicalType.id >= ts->typeCount())) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, loc, "Out-of-bounds canonical TypeId");
        return false;
    }
    return true;
}

bool checkDeclOrReturnStmt(
    const Stmt* stmt, bool& handled, std::vector<VerifyWorkItem>& work, compiler::diag::DiagnosticsEngine& diag)
{
    const auto* varDecl = dynamic_cast<const VarDeclStmt*>(stmt);
    if (varDecl != nullptr) {
        handled                = true;
        const bool isVoidValue = !varDecl->richType.isPointer()
            && ((varDecl->type == TypeKind::Void) || (varDecl->richType.base == BaseTypeKind::Void));
        if (varDecl->name.empty() || isVoidValue) {
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, varDecl->location, "Invalid VarDeclStmt");
            return false;
        }
        pushExprListReverse(work, varDecl->initValues);
        if (varDecl->initializer != nullptr) {
            pushExprWork(work, varDecl->initializer);
        }
        return true;
    }
    const auto* ret = dynamic_cast<const ReturnStmt*>(stmt);
    if (ret != nullptr) {
        handled = true;
        if (ret->value != nullptr) {
            pushExprWork(work, ret->value);
        }
        return true;
    }
    const auto* cret = dynamic_cast<const CoReturnStmt*>(stmt);
    if (cret != nullptr) {
        handled = true;
        if (cret->value != nullptr) {
            pushExprWork(work, cret->value);
        }
        return true;
    }
    const auto* exprStmt = dynamic_cast<const ExprStmt*>(stmt);
    if (exprStmt != nullptr) {
        handled = true;
        pushExprWork(work, exprStmt->expr);
        return true;
    }
    return true;
}

bool checkBranchOrTryStmt(const Stmt* stmt, bool& handled, std::vector<VerifyWorkItem>& work)
{
    const auto* ic = dynamic_cast<const IfConstevalStmt*>(stmt);
    if (ic != nullptr) {
        handled = true;
        if (ic->runtimeBranch != nullptr) {
            pushStmtWork(work, ic->runtimeBranch);
        }
        pushStmtWork(work, ic->constevalBranch);
        return true;
    }
    const auto* ts = dynamic_cast<const TryStmt*>(stmt);
    if (ts != nullptr) {
        handled = true;
        for (size_t i = ts->catches.size(); i > 0u; --i) {
            pushStmtWork(work, ts->catches[i - 1u].body);
        }
        pushStmtWork(work, ts->tryBody);
        return true;
    }
    const auto* ifStmt = dynamic_cast<const IfStmt*>(stmt);
    if (ifStmt != nullptr) {
        handled = true;
        if (ifStmt->elseBranch != nullptr) {
            pushStmtWork(work, ifStmt->elseBranch);
        }
        pushStmtWork(work, ifStmt->thenBranch);
        pushExprWork(work, ifStmt->condition);
        if (ifStmt->init != nullptr) {
            pushStmtWork(work, ifStmt->init);
        }
        return true;
    }
    return true;
}

bool checkLoopOrSwitchStmt(
    const Stmt* stmt, bool& handled, std::vector<VerifyWorkItem>& work, compiler::diag::DiagnosticsEngine& diag)
{
    const auto* ws = dynamic_cast<const WhileStmt*>(stmt);
    if (ws != nullptr) {
        handled = true;
        pushStmtWork(work, ws->body);
        pushExprWork(work, ws->condition);
        return true;
    }
    const auto* dw = dynamic_cast<const DoWhileStmt*>(stmt);
    if (dw != nullptr) {
        handled = true;
        pushExprWork(work, dw->condition);
        pushStmtWork(work, dw->body);
        return true;
    }
    const auto* sw = dynamic_cast<const SwitchStmt*>(stmt);
    if (sw != nullptr) {
        handled = true;
        for (size_t i = sw->cases.size(); i > 0u; --i) {
            const SwitchCase& sc = sw->cases[i - 1u];
            pushStmtListReverse(work, sc.body);
            if (!sc.isDefault) {
                pushExprWork(work, sc.value);
            }
        }
        pushExprWork(work, sw->condition);
        if (sw->init != nullptr) {
            pushStmtWork(work, sw->init);
        }
        return true;
    }
    const auto* rf = dynamic_cast<const RangeForStmt*>(stmt);
    if (rf != nullptr) {
        handled = true;
        if (rf->varName.empty() && rf->bindingNames.empty()) {
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, rf->location, "Empty RangeForStmt variable");
            return false;
        }
        pushStmtWork(work, rf->body);
        pushExprWork(work, rf->rangeExpr);
        if (rf->init != nullptr) {
            pushStmtWork(work, rf->init);
        }
        return true;
    }
    return true;
}

bool checkForLabelOrBindingStmt(
    const Stmt* stmt, bool& handled, std::vector<VerifyWorkItem>& work, compiler::diag::DiagnosticsEngine& diag)
{
    const auto* ls = dynamic_cast<const LabelStmt*>(stmt);
    if (ls != nullptr) {
        handled = true;
        if (ls->labelName.empty()) {
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, ls->location, "Empty LabelStmt name");
            return false;
        }
        pushStmtWork(work, ls->stmt);
        return true;
    }
    const auto* gs = dynamic_cast<const GotoStmt*>(stmt);
    if (gs != nullptr) {
        handled = true;
        if (gs->targetLabel.empty()) {
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, gs->location, "Empty GotoStmt label");
            return false;
        }
        return true;
    }
    const auto* sb = dynamic_cast<const StructuredBindingStmt*>(stmt);
    if (sb != nullptr) {
        handled = true;
        if (sb->names.empty()) {
            diag.emitError(
                compiler::diag::DiagnosticId::VerifierFailure, sb->location, "Empty StructuredBindingStmt names");
            return false;
        }
        pushExprWork(work, sb->initializer);
        return true;
    }
    const auto* fs = dynamic_cast<const ForStmt*>(stmt);
    if (fs != nullptr) {
        handled = true;
        pushStmtWork(work, fs->body);
        if (fs->increment != nullptr) {
            pushExprWork(work, fs->increment);
        }
        if (fs->condition != nullptr) {
            pushExprWork(work, fs->condition);
        }
        if (fs->init != nullptr) {
            pushStmtWork(work, fs->init);
        }
        return true;
    }
    return true;
}

bool checkAsmOrCompoundStmt(const Stmt* stmt, bool& handled, std::vector<VerifyWorkItem>& work)
{
    const auto* asmStmt = dynamic_cast<const AsmStmt*>(stmt);
    if (asmStmt != nullptr) {
        handled = true;
        for (size_t i = asmStmt->inputs.size(); i > 0u; --i) {
            pushExprWork(work, asmStmt->inputs[i - 1u].expr);
        }
        for (size_t i = asmStmt->outputs.size(); i > 0u; --i) {
            pushExprWork(work, asmStmt->outputs[i - 1u].expr);
        }
        return true;
    }
    const auto* block = dynamic_cast<const CompoundStmt*>(stmt);
    if (block != nullptr) {
        handled = true;
        pushStmtListReverse(work, block->statements);
        return true;
    }
    return true;
}

bool checkMiscStmt(
    const Stmt* stmt, bool& handled, std::vector<VerifyWorkItem>& work, compiler::diag::DiagnosticsEngine& diag)
{
    if ((dynamic_cast<const ErrorStmt*>(stmt) != nullptr) || (dynamic_cast<const BreakStmt*>(stmt) != nullptr)
        || (dynamic_cast<const ContinueStmt*>(stmt) != nullptr)) {
        handled = true;
        return true;
    }
    const auto* as = dynamic_cast<const AssumeStmt*>(stmt);
    if (as != nullptr) {
        handled = true;
        pushExprWork(work, as->condition);
        return true;
    }
    const auto* ud = dynamic_cast<const UsingDecl*>(stmt);
    if (ud != nullptr) {
        handled = true;
        if (ud->scopes.empty() && ud->name.empty()) {
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, ud->location, "Empty UsingDecl target");
            return false;
        }
        return true;
    }
    const auto* sa = dynamic_cast<const StaticAssertDecl*>(stmt);
    if (sa != nullptr) {
        handled = true;
        pushExprWork(work, sa->condition);
        return true;
    }
    return checkAsmOrCompoundStmt(stmt, handled, work);
}

bool stepVerifyStmt(const Stmt* stmt, std::vector<VerifyWorkItem>& work, compiler::diag::DiagnosticsEngine& diag)
{
    if (stmt == nullptr) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "Null AST statement node");
        return false;
    }
    bool handled = false;
    if (!checkDeclOrReturnStmt(stmt, handled, work, diag)) {
        return false;
    }
    if (!handled && !checkBranchOrTryStmt(stmt, handled, work)) {
        return false;
    }
    if (!handled && !checkLoopOrSwitchStmt(stmt, handled, work, diag)) {
        return false;
    }
    if (!handled && !checkForLabelOrBindingStmt(stmt, handled, work, diag)) {
        return false;
    }
    if (!handled && !checkMiscStmt(stmt, handled, work, diag)) {
        return false;
    }
    if (!handled) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, stmt->location, "Unknown AST statement node");
        return false;
    }
    return true;
}

bool runVerifyWorklist(std::vector<VerifyWorkItem>& work, compiler::diag::DiagnosticsEngine& diag)
{
    while (!work.empty()) {
        const VerifyWorkItem item = work.back();
        work.pop_back();
        const bool ok = (item.kind == VerifyNodeKind::Expr) ? stepVerifyExpr(item.expr, work, diag)
                                                            : stepVerifyStmt(item.stmt, work, diag);
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool verifyExpr(const Expr* expr, compiler::diag::DiagnosticsEngine& diag)
{
    std::vector<VerifyWorkItem> work;
    pushExprWork(work, expr);
    return runVerifyWorklist(work, diag);
}

bool verifyStmt(const Stmt* stmt, compiler::diag::DiagnosticsEngine& diag)
{
    std::vector<VerifyWorkItem> work;
    pushStmtWork(work, stmt);
    return runVerifyWorklist(work, diag);
}

bool verifyFunctionParams(const FunctionDecl* fn, const TypeSystem* ts, compiler::diag::DiagnosticsEngine& diag)
{
    for (const ParamDecl& param : fn->params) {
        if (!verifyCanonicalType(param.richType, ts, param.location, diag)) {
            return false;
        }
        const bool isVoidParam = !param.richType.isPointer()
            && ((param.type == TypeKind::Void) || (param.richType.base == BaseTypeKind::Void));
        if (param.name.empty() || isVoidParam) {
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, param.location, "Invalid ParamDecl");
            return false;
        }
    }
    return true;
}

bool verifyFunctionEntity(
    const FunctionDecl* fn, const TypeSystem* ts, const char* label, compiler::diag::DiagnosticsEngine& diag)
{
    if ((fn == nullptr) || fn->name.empty()) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {}, label);
        return false;
    }
    if (!verifyCanonicalType(fn->returnRichType, ts, fn->location, diag)) {
        return false;
    }
    if (!fn->isDeclarationOnly && ((fn->body == nullptr) || !verifyStmt(fn->body, diag))) {
        return false;
    }
    return true;
}

bool verifyStaticAsserts(const std::vector<StaticAssertDecl*>& asserts, compiler::diag::DiagnosticsEngine& diag)
{
    for (const StaticAssertDecl* sa : asserts) {
        if ((sa == nullptr) || !verifyExpr(sa->condition, diag)) {
            return false;
        }
    }
    return true;
}

bool verifyTranslationUnitTopLevel(const TranslationUnit* tu, compiler::diag::DiagnosticsEngine& diag)
{
    if (!verifyStaticAsserts(tu->staticAsserts, diag)) {
        return false;
    }
    for (const UsingDecl* ud : tu->usingDecls) {
        if ((ud == nullptr) || !verifyStmt(ud, diag)) {
            return false;
        }
    }
    for (const GlobalVarDecl* gv : tu->globals) {
        if ((gv == nullptr) || !verifyCanonicalType(gv->type, tu->typeSystem, gv->location, diag)) {
            return false;
        }
    }
    for (const DeductionGuideDecl* dg : tu->deductionGuides) {
        if ((dg == nullptr) || dg->name.empty()) {
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
                "Invalid DeductionGuideDecl");
            return false;
        }
    }
    return true;
}

bool verifyStructMembers(const StructDecl* sd, const TypeSystem* ts, compiler::diag::DiagnosticsEngine& diag)
{
    for (const FunctionDecl* method : sd->methods) {
        if (!verifyFunctionEntity(method, ts, "Invalid Struct Method", diag)) {
            return false;
        }
        for (const CatchClause& cc : method->functionTryCatches) {
            if (!verifyStmt(cc.body, diag)) {
                return false;
            }
        }
    }
    for (const FunctionDecl* friendFn : sd->friendFunctions) {
        if (!verifyFunctionEntity(friendFn, ts, "Invalid Struct Friend Function", diag)) {
            return false;
        }
    }
    return true;
}

bool verifyStructDecl(const StructDecl* sd, const TypeSystem* ts, compiler::diag::DiagnosticsEngine& diag)
{
    if ((sd == nullptr) || sd->name.empty()) {
        diag.emitError(
            compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {}, "Invalid StructDecl");
        return false;
    }
    if (!verifyStaticAsserts(sd->staticAsserts, diag)) {
        return false;
    }
    for (const StructField& field : sd->fields) {
        if (!verifyCanonicalType(field.type, ts, sd->location, diag)) {
            return false;
        }
    }
    return verifyStructMembers(sd, ts, diag);
}

bool verifyTopLevelFunction(const FunctionDecl* fn, const TypeSystem* ts, compiler::diag::DiagnosticsEngine& diag)
{
    if ((fn == nullptr) || fn->name.empty()) {
        diag.emitError(
            compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {}, "Invalid FunctionDecl");
        return false;
    }
    if (!verifyCanonicalType(fn->returnRichType, ts, fn->location, diag) || !verifyFunctionParams(fn, ts, diag)) {
        return false;
    }
    return fn->isDeclarationOnly || ((fn->body != nullptr) && verifyStmt(fn->body, diag));
}

} // namespace

bool ASTVerifier::verify(const TranslationUnit* tu, compiler::diag::DiagnosticsEngine& diag)
{
    if (tu == nullptr) {
        diag.emitError(
            compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {}, "Null TranslationUnit");
        return false;
    }
    if (!verifyTranslationUnitTopLevel(tu, diag)) {
        return false;
    }
    for (const StructDecl* sd : tu->structs) {
        if (!verifyStructDecl(sd, tu->typeSystem, diag)) {
            return false;
        }
    }
    for (const FunctionDecl* fn : tu->functions) {
        if (!verifyTopLevelFunction(fn, tu->typeSystem, diag)) {
            return false;
        }
    }
    return true;
}

} // namespace compiler::parse
