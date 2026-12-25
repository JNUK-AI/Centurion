/**
 * @file HIRVerifier.cpp
 * @brief Structural, symbol, and local-slot verifier for HIR modules.
 */
#include "compiler/hir/HIRVerifier.hpp"

#include <vector>

namespace compiler::hir {

/// @cond INTERNAL
namespace {

/// @cond INTERNAL
enum class VerifyStep { NotMatched, Ok, Failed };
/// @endcond

struct VerifyWorklist {
    size_t localCount { 0u };
    compiler::parse::TypeKind returnType { compiler::parse::TypeKind::Void };
    compiler::diag::DiagnosticsEngine* diag { nullptr };
    std::vector<const HIRExpr*> exprStack;
    std::vector<const HIRStmt*> stmtStack;
};

bool emitVerifyError(VerifyWorklist& wl, compiler::diag::DiagnosticId id, const char* msg)
{
    wl.diag->emitError(id, compiler::diag::SourceLocation {}, msg);
    return false;
}

void pushOptionalExpr(VerifyWorklist& wl, const HIRExpr* expr)
{
    if (expr != nullptr) {
        wl.exprStack.push_back(expr);
    }
}

void pushExprVec(VerifyWorklist& wl, const std::vector<std::unique_ptr<HIRExpr>>& exprs)
{
    for (size_t idx = exprs.size(); idx > 0u; --idx) {
        wl.exprStack.push_back(exprs[idx - 1u].get());
    }
}

void pushStmtVec(VerifyWorklist& wl, const std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    for (size_t idx = stmts.size(); idx > 0u; --idx) {
        wl.stmtStack.push_back(stmts[idx - 1u].get());
    }
}

VerifyStep verifyExprLeaf(const HIRExpr* expr, VerifyWorklist& wl)
{
    if ((dynamic_cast<const HIRIntConst*>(expr) != nullptr) || (dynamic_cast<const HIRFloatConst*>(expr) != nullptr)
        || (dynamic_cast<const HIRBoolConst*>(expr) != nullptr)) {
        return VerifyStep::Ok;
    }
    const auto* gaddr = dynamic_cast<const HIRGlobalAddrExpr*>(expr);
    if (gaddr != nullptr) {
        if (gaddr->symbolName.empty()) {
            emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Empty HIRGlobalAddrExpr symbol");
            return VerifyStep::Failed;
        }
        return VerifyStep::Ok;
    }
    const auto* ref = dynamic_cast<const HIRLocalRef*>(expr);
    if (ref != nullptr) {
        if (ref->localIndex >= wl.localCount) {
            emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Out-of-range HIR local slot");
            return VerifyStep::Failed;
        }
        return VerifyStep::Ok;
    }
    const auto* addr = dynamic_cast<const HIRAddrOfLocalExpr*>(expr);
    if (addr != nullptr) {
        if (addr->localIndex >= wl.localCount) {
            emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Out-of-range HIRAddrOfLocalExpr slot");
            return VerifyStep::Failed;
        }
        return VerifyStep::Ok;
    }
    return VerifyStep::NotMatched;
}

VerifyStep verifyExprSimpleOp(const HIRExpr* expr, VerifyWorklist& wl)
{
    const auto* load = dynamic_cast<const HIRLoadMemExpr*>(expr);
    if (load != nullptr) {
        wl.exprStack.push_back(load->address.get());
        return VerifyStep::Ok;
    }
    const auto* store = dynamic_cast<const HIRStoreMemExpr*>(expr);
    if (store != nullptr) {
        wl.exprStack.push_back(store->value.get());
        wl.exprStack.push_back(store->address.get());
        return VerifyStep::Ok;
    }
    const auto* cast = dynamic_cast<const HIRCastExpr*>(expr);
    if (cast != nullptr) {
        wl.exprStack.push_back(cast->value.get());
        return VerifyStep::Ok;
    }
    const auto* unary = dynamic_cast<const HIRUnaryExpr*>(expr);
    if (unary != nullptr) {
        wl.exprStack.push_back(unary->operand.get());
        return VerifyStep::Ok;
    }
    const auto* assign = dynamic_cast<const HIRAssignExpr*>(expr);
    if (assign != nullptr) {
        if (assign->localIndex >= wl.localCount) {
            emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Out-of-range HIR assign slot");
            return VerifyStep::Failed;
        }
        wl.exprStack.push_back(assign->value.get());
        return VerifyStep::Ok;
    }
    return VerifyStep::NotMatched;
}

VerifyStep verifyExprCompoundOp(const HIRExpr* expr, VerifyWorklist& wl)
{
    const auto* binary = dynamic_cast<const HIRBinaryExpr*>(expr);
    if (binary != nullptr) {
        wl.exprStack.push_back(binary->rhs.get());
        wl.exprStack.push_back(binary->lhs.get());
        return VerifyStep::Ok;
    }
    const auto* log = dynamic_cast<const HIRLogicalExpr*>(expr);
    if (log != nullptr) {
        wl.exprStack.push_back(log->rhs.get());
        wl.exprStack.push_back(log->lhs.get());
        return VerifyStep::Ok;
    }
    const auto* tern = dynamic_cast<const HIRTernaryExpr*>(expr);
    if (tern != nullptr) {
        wl.exprStack.push_back(tern->elseExpr.get());
        wl.exprStack.push_back(tern->thenExpr.get());
        wl.exprStack.push_back(tern->condition.get());
        return VerifyStep::Ok;
    }
    return VerifyStep::NotMatched;
}

VerifyStep verifyExprCall(const HIRExpr* expr, VerifyWorklist& wl)
{
    const auto* call = dynamic_cast<const HIRCallExpr*>(expr);
    if (call != nullptr) {
        if (call->calleeSymbol.empty()) {
            emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Empty HIR call symbol");
            return VerifyStep::Failed;
        }
        pushOptionalExpr(wl, call->aggRetDest.get());
        pushExprVec(wl, call->args);
        return VerifyStep::Ok;
    }
    const auto* icall = dynamic_cast<const HIRCallIndirectExpr*>(expr);
    if (icall != nullptr) {
        pushOptionalExpr(wl, icall->aggRetDest.get());
        pushExprVec(wl, icall->args);
        wl.exprStack.push_back(icall->calleeAddr.get());
        return VerifyStep::Ok;
    }
    return VerifyStep::NotMatched;
}

VerifyStep verifyExprSpecial(const HIRExpr* expr, VerifyWorklist& wl)
{
    const auto* vas = dynamic_cast<const HIRVaStartExpr*>(expr);
    if (vas != nullptr) {
        wl.exprStack.push_back(vas->vaListAddr.get());
        return VerifyStep::Ok;
    }
    const auto* dc = dynamic_cast<const HIRDynCastExpr*>(expr);
    if (dc != nullptr) {
        if (dc->targetRttiSym.empty()) {
            emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Empty HIRDynCastExpr target RTTI");
            return VerifyStep::Failed;
        }
        wl.exprStack.push_back(dc->srcPtr.get());
        return VerifyStep::Ok;
    }
    const auto* th = dynamic_cast<const HIRThrowExpr*>(expr);
    if (th != nullptr) {
        pushOptionalExpr(wl, th->value.get());
        return VerifyStep::Ok;
    }
    const auto* at = dynamic_cast<const HIRAtomicExpr*>(expr);
    if (at != nullptr) {
        pushOptionalExpr(wl, at->expectedPtr.get());
        pushOptionalExpr(wl, at->value.get());
        pushOptionalExpr(wl, at->ptr.get());
        return VerifyStep::Ok;
    }
    const auto* seq = dynamic_cast<const HIRSeqExpr*>(expr);
    if (seq != nullptr) {
        for (const std::unique_ptr<HIRStmt>& st : seq->stmts) {
            if (st == nullptr) {
                emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Null statement in HIRSeqExpr");
                return VerifyStep::Failed;
            }
        }
        pushOptionalExpr(wl, seq->result.get());
        return VerifyStep::Ok;
    }
    return VerifyStep::NotMatched;
}

bool verifyExprNode(const HIRExpr* expr, VerifyWorklist& wl)
{
    if (expr == nullptr) {
        return emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Null HIR expression");
    }
    using ExprHandler                    = VerifyStep (*)(const HIRExpr*, VerifyWorklist&);
    static const ExprHandler kHandlers[] = {
        verifyExprLeaf,
        verifyExprSimpleOp,
        verifyExprCompoundOp,
        verifyExprCall,
        verifyExprSpecial,
    };
    for (const ExprHandler handler : kHandlers) {
        const VerifyStep step = handler(expr, wl);
        if (step != VerifyStep::NotMatched) {
            return (step == VerifyStep::Ok);
        }
    }
    return emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Unknown HIR expression");
}

VerifyStep verifyStmtSimple(const HIRStmt* stmt, VerifyWorklist& wl)
{
    const auto* varDecl = dynamic_cast<const HIRVarDeclStmt*>(stmt);
    if (varDecl != nullptr) {
        if ((varDecl->localIndex >= wl.localCount) || (varDecl->type == compiler::parse::TypeKind::Void)) {
            emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Invalid HIRVarDeclStmt");
            return VerifyStep::Failed;
        }
        pushExprVec(wl, varDecl->initValues);
        pushOptionalExpr(wl, varDecl->initializer.get());
        return VerifyStep::Ok;
    }
    const auto* ret = dynamic_cast<const HIRReturnStmt*>(stmt);
    if (ret != nullptr) {
        const bool isVoid = (wl.returnType == compiler::parse::TypeKind::Void);
        if (isVoid && (ret->value != nullptr)) {
            emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Non-empty return in void HIR function");
            return VerifyStep::Failed;
        }
        if ((!isVoid) && (ret->value == nullptr)) {
            emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Empty return in non-void HIR function");
            return VerifyStep::Failed;
        }
        pushOptionalExpr(wl, ret->value.get());
        return VerifyStep::Ok;
    }
    const auto* exprStmt = dynamic_cast<const HIRExprStmt*>(stmt);
    if (exprStmt != nullptr) {
        wl.exprStack.push_back(exprStmt->expr.get());
        return VerifyStep::Ok;
    }
    if ((dynamic_cast<const HIRBreakStmt*>(stmt) != nullptr)
        || (dynamic_cast<const HIRContinueStmt*>(stmt) != nullptr)) {
        return VerifyStep::Ok;
    }
    return VerifyStep::NotMatched;
}

VerifyStep verifyStmtControl(const HIRStmt* stmt, VerifyWorklist& wl)
{
    const auto* ifStmt = dynamic_cast<const HIRIfStmt*>(stmt);
    if (ifStmt != nullptr) {
        pushStmtVec(wl, ifStmt->elseStmts);
        pushStmtVec(wl, ifStmt->thenStmts);
        wl.exprStack.push_back(ifStmt->condition.get());
        return VerifyStep::Ok;
    }
    const auto* ws = dynamic_cast<const HIRWhileStmt*>(stmt);
    if (ws != nullptr) {
        pushStmtVec(wl, ws->body);
        wl.exprStack.push_back(ws->condition.get());
        return VerifyStep::Ok;
    }
    const auto* fs = dynamic_cast<const HIRForStmt*>(stmt);
    if (fs != nullptr) {
        pushStmtVec(wl, fs->body);
        pushOptionalExpr(wl, fs->increment.get());
        pushOptionalExpr(wl, fs->condition.get());
        if (fs->init != nullptr) {
            wl.stmtStack.push_back(fs->init.get());
        }
        return VerifyStep::Ok;
    }
    const auto* dw = dynamic_cast<const HIRDoWhileStmt*>(stmt);
    if (dw != nullptr) {
        pushStmtVec(wl, dw->body);
        wl.exprStack.push_back(dw->condition.get());
        return VerifyStep::Ok;
    }
    return VerifyStep::NotMatched;
}

VerifyStep verifyStmtSwitchLabelBlock(const HIRStmt* stmt, VerifyWorklist& wl)
{
    const auto* sw = dynamic_cast<const HIRSwitchStmt*>(stmt);
    if (sw != nullptr) {
        for (size_t idx = sw->cases.size(); idx > 0u; --idx) {
            pushStmtVec(wl, sw->cases[idx - 1u].body);
        }
        wl.exprStack.push_back(sw->condition.get());
        return VerifyStep::Ok;
    }
    const auto* ls = dynamic_cast<const HIRLabelStmt*>(stmt);
    if (ls != nullptr) {
        if (ls->labelName.empty()) {
            emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Empty HIRLabelStmt name");
            return VerifyStep::Failed;
        }
        wl.stmtStack.push_back(ls->stmt.get());
        return VerifyStep::Ok;
    }
    const auto* gs = dynamic_cast<const HIRGotoStmt*>(stmt);
    if (gs != nullptr) {
        if (gs->targetLabel.empty()) {
            emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Empty HIRGotoStmt label");
            return VerifyStep::Failed;
        }
        return VerifyStep::Ok;
    }
    const auto* block = dynamic_cast<const HIRBlockStmt*>(stmt);
    if (block != nullptr) {
        pushStmtVec(wl, block->stmts);
        return VerifyStep::Ok;
    }
    return VerifyStep::NotMatched;
}

VerifyStep verifyStmtAsmTry(const HIRStmt* stmt, VerifyWorklist& wl)
{
    const auto* asms = dynamic_cast<const HIRAsmStmt*>(stmt);
    if (asms != nullptr) {
        if (asms->asmTemplate.empty() && (!asms->isVolatile) && asms->clobbers.empty()) {
            emitVerifyError(wl, compiler::diag::DiagnosticId::InvalidInlineAsm, "Empty HIRAsmStmt template");
            return VerifyStep::Failed;
        }
        pushExprVec(wl, asms->inputs);
        pushExprVec(wl, asms->outputAddrs);
        return VerifyStep::Ok;
    }
    const auto* trys = dynamic_cast<const HIRTryStmt*>(stmt);
    if (trys != nullptr) {
        pushStmtVec(wl, trys->cleanupBody);
        for (size_t idx = trys->handlers.size(); idx > 0u; --idx) {
            const HIRCatchHandler& handler = trys->handlers[idx - 1u];
            if (handler.hasLocal && (handler.localIndex >= wl.localCount)) {
                emitVerifyError(
                    wl, compiler::diag::DiagnosticId::VerifierFailure, "HIRCatchHandler local index out of range");
                return VerifyStep::Failed;
            }
            pushStmtVec(wl, handler.body);
        }
        pushStmtVec(wl, trys->tryBody);
        return VerifyStep::Ok;
    }
    return VerifyStep::NotMatched;
}

bool verifyStmtNode(const HIRStmt* stmt, VerifyWorklist& wl)
{
    if (stmt == nullptr) {
        return emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Null HIR statement");
    }
    using StmtHandler                    = VerifyStep (*)(const HIRStmt*, VerifyWorklist&);
    static const StmtHandler kHandlers[] = {
        verifyStmtSimple,
        verifyStmtControl,
        verifyStmtSwitchLabelBlock,
        verifyStmtAsmTry,
    };
    for (const StmtHandler handler : kHandlers) {
        const VerifyStep step = handler(stmt, wl);
        if (step != VerifyStep::NotMatched) {
            return (step == VerifyStep::Ok);
        }
    }
    return emitVerifyError(wl, compiler::diag::DiagnosticId::VerifierFailure, "Unknown HIR statement");
}

bool drainVerifyWorklist(VerifyWorklist& wl)
{
    while ((!wl.exprStack.empty()) || (!wl.stmtStack.empty())) {
        if (!wl.exprStack.empty()) {
            const HIRExpr* expr = wl.exprStack.back();
            wl.exprStack.pop_back();
            if (!verifyExprNode(expr, wl)) {
                return false;
            }
        } else {
            const HIRStmt* stmt = wl.stmtStack.back();
            wl.stmtStack.pop_back();
            if (!verifyStmtNode(stmt, wl)) {
                return false;
            }
        }
    }
    return true;
}

} // namespace
/// @endcond

bool HIRVerifier::verify(const HIRModule& module, compiler::diag::DiagnosticsEngine& diag)
{
    for (const HIRFunction& fn : module.functions) {
        if (fn.symbolName.empty()) {
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
                "Empty HIR function symbol");
            return false;
        }
        if (fn.localTypes.size() < fn.paramTypes.size()) {
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
                "HIR localTypes smaller than paramTypes");
            return false;
        }
        VerifyWorklist wl {};
        wl.localCount = fn.localTypes.size();
        wl.returnType = fn.returnType;
        wl.diag       = &diag;
        pushStmtVec(wl, fn.body);
        if (!drainVerifyWorklist(wl)) {
            return false;
        }
    }
    return true;
}

} // namespace compiler::hir
