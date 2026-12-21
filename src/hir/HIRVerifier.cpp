/**
 * @file HIRVerifier.cpp
 * @brief Structural, symbol, and local-slot verifier for HIR modules.
 */
#include "compiler/hir/HIRVerifier.hpp"

namespace compiler {

namespace {

    /**
     * @brief Verify an HIR expression against local slot count.
     * @param expr HIR expression pointer.
     * @param localCount Number of declared local slots.
     * @param diag Diagnostic engine.
     * @return True if valid.
     */
    bool verifyHIRExpr(const HIRExpr* expr, size_t localCount, DiagnosticsEngine& diag)
    {
        if (expr == nullptr) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Null HIR expression");
            return false;
        }
        if (dynamic_cast<const HIRIntConst*>(expr) != nullptr
            || dynamic_cast<const HIRFloatConst*>(expr) != nullptr
            || dynamic_cast<const HIRBoolConst*>(expr) != nullptr) {
            return true;
        }
        if (const auto* gaddr = dynamic_cast<const HIRGlobalAddrExpr*>(expr)) {
            if (gaddr->symbolName.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Empty HIRGlobalAddrExpr symbol");
                return false;
            }
            return true;
        }
        if (const auto* ref = dynamic_cast<const HIRLocalRef*>(expr)) {
            if (ref->localIndex >= localCount) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Out-of-range HIR local slot");
                return false;
            }
            return true;
        }
        if (const auto* addr = dynamic_cast<const HIRAddrOfLocalExpr*>(expr)) {
            if (addr->localIndex >= localCount) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Out-of-range HIRAddrOfLocalExpr slot");
                return false;
            }
            return true;
        }
        if (const auto* load = dynamic_cast<const HIRLoadMemExpr*>(expr)) {
            return verifyHIRExpr(load->address.get(), localCount, diag);
        }
        if (const auto* store = dynamic_cast<const HIRStoreMemExpr*>(expr)) {
            return verifyHIRExpr(store->address.get(), localCount, diag) && verifyHIRExpr(store->value.get(), localCount, diag);
        }
        if (const auto* cast = dynamic_cast<const HIRCastExpr*>(expr)) {
            return verifyHIRExpr(cast->value.get(), localCount, diag);
        }
        if (const auto* unary = dynamic_cast<const HIRUnaryExpr*>(expr)) {
            return verifyHIRExpr(unary->operand.get(), localCount, diag);
        }
        if (const auto* binary = dynamic_cast<const HIRBinaryExpr*>(expr)) {
            return verifyHIRExpr(binary->lhs.get(), localCount, diag) && verifyHIRExpr(binary->rhs.get(), localCount, diag);
        }
        if (const auto* log = dynamic_cast<const HIRLogicalExpr*>(expr)) {
            return verifyHIRExpr(log->lhs.get(), localCount, diag) && verifyHIRExpr(log->rhs.get(), localCount, diag);
        }
        if (const auto* tern = dynamic_cast<const HIRTernaryExpr*>(expr)) {
            return verifyHIRExpr(tern->condition.get(), localCount, diag) && verifyHIRExpr(tern->thenExpr.get(), localCount, diag)
                && verifyHIRExpr(tern->elseExpr.get(), localCount, diag);
        }
        if (const auto* assign = dynamic_cast<const HIRAssignExpr*>(expr)) {
            if (assign->localIndex >= localCount) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Out-of-range HIR assign slot");
                return false;
            }
            return verifyHIRExpr(assign->value.get(), localCount, diag);
        }
        if (const auto* call = dynamic_cast<const HIRCallExpr*>(expr)) {
            if (call->calleeSymbol.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Empty HIR call symbol");
                return false;
            }
            for (const auto& arg : call->args) {
                if (!verifyHIRExpr(arg.get(), localCount, diag)) {
                    return false;
                }
            }
            if (call->aggRetDest != nullptr && !verifyHIRExpr(call->aggRetDest.get(), localCount, diag)) {
                return false;
            }
            return true;
        }
        if (const auto* icall = dynamic_cast<const HIRCallIndirectExpr*>(expr)) {
            if (!verifyHIRExpr(icall->calleeAddr.get(), localCount, diag)) {
                return false;
            }
            for (const auto& arg : icall->args) {
                if (!verifyHIRExpr(arg.get(), localCount, diag)) {
                    return false;
                }
            }
            if (icall->aggRetDest != nullptr && !verifyHIRExpr(icall->aggRetDest.get(), localCount, diag)) {
                return false;
            }
            return true;
        }
        if (const auto* vas = dynamic_cast<const HIRVaStartExpr*>(expr)) {
            return verifyHIRExpr(vas->vaListAddr.get(), localCount, diag);
        }
        if (const auto* dc = dynamic_cast<const HIRDynCastExpr*>(expr)) {
            if (dc->targetRttiSym.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Empty HIRDynCastExpr target RTTI");
                return false;
            }
            return verifyHIRExpr(dc->srcPtr.get(), localCount, diag);
        }
        if (const auto* th = dynamic_cast<const HIRThrowExpr*>(expr)) {
            return th->value == nullptr || verifyHIRExpr(th->value.get(), localCount, diag);
        }
        if (const auto* at = dynamic_cast<const HIRAtomicExpr*>(expr)) {
            if (at->ptr != nullptr && !verifyHIRExpr(at->ptr.get(), localCount, diag)) {
                return false;
            }
            if (at->value != nullptr && !verifyHIRExpr(at->value.get(), localCount, diag)) {
                return false;
            }
            if (at->expectedPtr != nullptr && !verifyHIRExpr(at->expectedPtr.get(), localCount, diag)) {
                return false;
            }
            return true;
        }
        if (const auto* seq = dynamic_cast<const HIRSeqExpr*>(expr)) {
            for (const auto& s : seq->stmts) {
                if (s == nullptr) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Null statement in HIRSeqExpr");
                    return false;
                }
            }
            return seq->result == nullptr || verifyHIRExpr(seq->result.get(), localCount, diag);
        }
        diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Unknown HIR expression");
        return false;
    }

    /**
     * @brief Verify an HIR statement against function return type and local slots.
     * @param stmt HIR statement pointer.
     * @param returnType Enclosing function return type.
     * @param localCount Number of declared local slots.
     * @param diag Diagnostic engine.
     * @return True if valid.
     */
    bool verifyHIRStmt(const HIRStmt* stmt, TypeKind returnType, size_t localCount, DiagnosticsEngine& diag)
    {
        if (stmt == nullptr) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Null HIR statement");
            return false;
        }
        if (const auto* varDecl = dynamic_cast<const HIRVarDeclStmt*>(stmt)) {
            if (varDecl->localIndex >= localCount || varDecl->type == TypeKind::Void) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Invalid HIRVarDeclStmt");
                return false;
            }
            if (varDecl->initializer != nullptr && !verifyHIRExpr(varDecl->initializer.get(), localCount, diag)) {
                return false;
            }
            for (const auto& e : varDecl->initValues) {
                if (!verifyHIRExpr(e.get(), localCount, diag)) {
                    return false;
                }
            }
            return true;
        }
        if (const auto* ret = dynamic_cast<const HIRReturnStmt*>(stmt)) {
            if (returnType == TypeKind::Void && ret->value != nullptr) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Non-empty return in void HIR function");
                return false;
            }
            if (returnType != TypeKind::Void && ret->value == nullptr) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Empty return in non-void HIR function");
                return false;
            }
            if (ret->value != nullptr) {
                return verifyHIRExpr(ret->value.get(), localCount, diag);
            }
            return true;
        }
        if (const auto* exprStmt = dynamic_cast<const HIRExprStmt*>(stmt)) {
            return verifyHIRExpr(exprStmt->expr.get(), localCount, diag);
        }
        if (const auto* ifStmt = dynamic_cast<const HIRIfStmt*>(stmt)) {
            if (!verifyHIRExpr(ifStmt->condition.get(), localCount, diag)) {
                return false;
            }
            for (const auto& s : ifStmt->thenStmts) {
                if (!verifyHIRStmt(s.get(), returnType, localCount, diag)) {
                    return false;
                }
            }
            for (const auto& s : ifStmt->elseStmts) {
                if (!verifyHIRStmt(s.get(), returnType, localCount, diag)) {
                    return false;
                }
            }
            return true;
        }
        if (const auto* ws = dynamic_cast<const HIRWhileStmt*>(stmt)) {
            if (!verifyHIRExpr(ws->condition.get(), localCount, diag)) {
                return false;
            }
            for (const auto& s : ws->body) {
                if (!verifyHIRStmt(s.get(), returnType, localCount, diag)) {
                    return false;
                }
            }
            return true;
        }
        if (const auto* fs = dynamic_cast<const HIRForStmt*>(stmt)) {
            if (fs->init != nullptr && !verifyHIRStmt(fs->init.get(), returnType, localCount, diag)) {
                return false;
            }
            if (fs->condition != nullptr && !verifyHIRExpr(fs->condition.get(), localCount, diag)) {
                return false;
            }
            if (fs->increment != nullptr && !verifyHIRExpr(fs->increment.get(), localCount, diag)) {
                return false;
            }
            for (const auto& s : fs->body) {
                if (!verifyHIRStmt(s.get(), returnType, localCount, diag)) {
                    return false;
                }
            }
            return true;
        }
        if (dynamic_cast<const HIRBreakStmt*>(stmt) != nullptr || dynamic_cast<const HIRContinueStmt*>(stmt) != nullptr) {
            return true;
        }
        if (const auto* dw = dynamic_cast<const HIRDoWhileStmt*>(stmt)) {
            if (!verifyHIRExpr(dw->condition.get(), localCount, diag)) {
                return false;
            }
            for (const auto& s : dw->body) {
                if (!verifyHIRStmt(s.get(), returnType, localCount, diag)) {
                    return false;
                }
            }
            return true;
        }
        if (const auto* sw = dynamic_cast<const HIRSwitchStmt*>(stmt)) {
            if (!verifyHIRExpr(sw->condition.get(), localCount, diag)) {
                return false;
            }
            for (const HIRSwitchCase& sc : sw->cases) {
                for (const auto& s : sc.body) {
                    if (!verifyHIRStmt(s.get(), returnType, localCount, diag)) {
                        return false;
                    }
                }
            }
            return true;
        }
        if (const auto* ls = dynamic_cast<const HIRLabelStmt*>(stmt)) {
            if (ls->labelName.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Empty HIRLabelStmt name");
                return false;
            }
            return verifyHIRStmt(ls->stmt.get(), returnType, localCount, diag);
        }
        if (const auto* gs = dynamic_cast<const HIRGotoStmt*>(stmt)) {
            if (gs->targetLabel.empty()) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Empty HIRGotoStmt label");
                return false;
            }
            return true;
        }
        if (const auto* asms = dynamic_cast<const HIRAsmStmt*>(stmt)) {
            if (asms->asmTemplate.empty() && !asms->isVolatile && asms->clobbers.empty()) {
                diag.emitError(DiagnosticId::InvalidInlineAsm, SourceLocation { }, "Empty HIRAsmStmt template");
                return false;
            }
            for (const auto& addr : asms->outputAddrs) {
                if (!verifyHIRExpr(addr.get(), localCount, diag)) {
                    return false;
                }
            }
            for (const auto& in : asms->inputs) {
                if (!verifyHIRExpr(in.get(), localCount, diag)) {
                    return false;
                }
            }
            return true;
        }
        if (const auto* trys = dynamic_cast<const HIRTryStmt*>(stmt)) {
            for (const auto& s : trys->tryBody) {
                if (!verifyHIRStmt(s.get(), returnType, localCount, diag)) {
                    return false;
                }
            }
            for (const HIRCatchHandler& h : trys->handlers) {
                if (h.hasLocal && h.localIndex >= localCount) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "HIRCatchHandler local index out of range");
                    return false;
                }
                for (const auto& s : h.body) {
                    if (!verifyHIRStmt(s.get(), returnType, localCount, diag)) {
                        return false;
                    }
                }
            }
            for (const auto& s : trys->cleanupBody) {
                if (!verifyHIRStmt(s.get(), returnType, localCount, diag)) {
                    return false;
                }
            }
            return true;
        }
        if (const auto* block = dynamic_cast<const HIRBlockStmt*>(stmt)) {
            for (const auto& s : block->stmts) {
                if (!verifyHIRStmt(s.get(), returnType, localCount, diag)) {
                    return false;
                }
            }
            return true;
        }
        diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Unknown HIR statement");
        return false;
    }

} // namespace

bool HIRVerifier::verify(const HIRModule& module, DiagnosticsEngine& diag)
{
    for (const HIRFunction& fn : module.functions) {
        if (fn.symbolName.empty()) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Empty HIR function symbol");
            return false;
        }
        if (fn.localTypes.size() < fn.paramTypes.size()) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "HIR localTypes smaller than paramTypes");
            return false;
        }
        for (const auto& stmt : fn.body) {
            if (!verifyHIRStmt(stmt.get(), fn.returnType, fn.localTypes.size(), diag)) {
                return false;
            }
        }
    }
    return true;
}

} // namespace compiler
