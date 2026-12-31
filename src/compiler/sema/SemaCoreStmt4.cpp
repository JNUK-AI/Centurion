/**
 * @file SemaCoreStmt4.cpp
 * @brief Statement analysis helpers for statement analysis (part 4 of 4).
 */
#include "SemaCoreStmtInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreStmt4LocalTag { };

template <> struct SemaAccess<SemaCoreStmt4LocalTag> {
    struct BlockScopeGuard {
        Sema& self;
        bool active { false };
        explicit BlockScopeGuard(Sema& s, bool enable)
            : self(s)
            , active(enable)
        {
            if (active) {
                self.scopes_.emplace_back();
                self.blockUsings_.emplace_back();
            }
        }
        BlockScopeGuard(const BlockScopeGuard&)            = delete;
        BlockScopeGuard& operator=(const BlockScopeGuard&) = delete;
        BlockScopeGuard(BlockScopeGuard&&)                 = delete;
        BlockScopeGuard& operator=(BlockScopeGuard&&)      = delete;
        ~BlockScopeGuard()
        {
            if (active) {
                self.blockUsings_.pop_back();
                self.scopes_.pop_back();
            }
        }
    };
    struct LoopDepthGuard {
        int& depth;
        explicit LoopDepthGuard(int& d)
            : depth(d)
        {
            ++depth;
        }
        LoopDepthGuard(const LoopDepthGuard&)            = delete;
        LoopDepthGuard& operator=(const LoopDepthGuard&) = delete;
        LoopDepthGuard(LoopDepthGuard&&)                 = delete;
        LoopDepthGuard& operator=(LoopDepthGuard&&)      = delete;
        ~LoopDepthGuard()
        {
            --depth;
        }
    };

    static bool needsRangeElemConv(const compiler::parse::RangeForStmt* rf, const compiler::parse::Type& elemT)
    {
        if (!rf->bindingNames.empty() || rf->isRef || rf->varType.isReference) {
            return false;
        }
        if ((rf->varType.base == compiler::parse::BaseTypeKind::Struct) && !rf->varType.isPointer()) {
            return false;
        }
        return (elemT.base == compiler::parse::BaseTypeKind::Struct) && !elemT.isPointer();
    }

    static compiler::parse::FunctionDecl* findRangeElemConvMethod(
        const compiler::parse::StructDecl* sd, const compiler::parse::Type& varType)
    {
        compiler::parse::FunctionDecl* matched = nullptr;
        for (compiler::parse::FunctionDecl* m : sd->methods) {
            if ((m == nullptr) || !m->params.empty() || (m->name.rfind("operator ", 0) != 0)) {
                continue;
            }
            if ((m->returnRichType.base == varType.base) && (m->returnRichType.pointerDepth == varType.pointerDepth)) {
                return m;
            }
            if ((matched == nullptr) && (m->returnRichType.isArithmetic() || m->returnRichType.isPointer())) {
                matched = m;
            }
        }
        return matched;
    }

    static void recordRangeElemConvDecl(
        Sema& self, compiler::parse::RangeForStmt* rf, const compiler::parse::Type& elemT)
    {
        if (!needsRangeElemConv(rf, elemT)) {
            return;
        }
        const decltype((self.structs_).end()) esit = self.structs_.find(elemT.structName);
        if ((esit == self.structs_.end()) || (esit->second == nullptr)) {
            return;
        }
        rf->elemConvDecl = findRangeElemConvMethod(esit->second, rf->varType);
    }

    static bool bindRangeLoopVars(
        Sema& self, const compiler::parse::RangeForStmt* rf, const compiler::parse::Type& elemT)
    {
        if (rf->bindingNames.empty()) {
            self.scopes_.back()[rf->varName] = rf->varType;
            return true;
        }
        if ((elemT.base != compiler::parse::BaseTypeKind::Struct) || elemT.isPointer()) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, rf->location, "structured binding range element");
            return false;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(elemT.structName);
        if ((sit == self.structs_.end()) || (sit->second->fields.size() != rf->bindingNames.size())) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, rf->location, "structured binding range element");
            return false;
        }
        const bool isRefBind = rf->isRef || rf->varType.isReference;
        for (size_t i = 0; i < rf->bindingNames.size(); ++i) {
            compiler::parse::Type bt                 = sit->second->fields[i].type;
            bt.isConst                               = bt.isConst || rf->varType.isConst;
            bt.isReference                           = bt.isReference || isRefBind;
            self.scopes_.back()[rf->bindingNames[i]] = bt;
        }
        return true;
    }

    static bool analyzeRangeForStmt(
        Sema& self, compiler::parse::RangeForStmt* rf, const compiler::parse::Type& expectedReturn)
    {
        BlockScopeGuard initGuard(self, rf->init != nullptr);
        if (rf->init != nullptr) {
            bool dummyRet = false;
            if (!self.analyzeStmt(rf->init, expectedReturn, dummyRet)) {
                return false;
            }
        }
        if (!self.analyzeExpr(rf->rangeExpr)) {
            return false;
        }
        compiler::parse::Type rangeT = rf->rangeExpr->richType;
        rangeT.isReference           = false;
        compiler::parse::Type elemT;
        bool protoOk = false;
        if (rangeT.isArray()) {
            elemT             = rangeT;
            elemT.arrayLength = 0;
            protoOk           = true;
        } else if ((rangeT.base == compiler::parse::BaseTypeKind::Struct) && !rangeT.isPointer()) {
            protoOk = detail::resolveRangeStructProtocol(self, rf, rangeT, elemT);
        }
        // No action required for remaining cases.
        if (!protoOk) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, rf->location, "range-for expression");
            return false;
        }
        return finishRangeForBody(self, rf, elemT, expectedReturn);
    }

    static bool finishRangeForBody(Sema& self, compiler::parse::RangeForStmt* rf, const compiler::parse::Type& elemT,
        const compiler::parse::Type& expectedReturn)
    {
        rf->elemType = elemT;
        rf->varType  = self.resolveType(rf->varType, self.activeNamespaces_);
        if (rf->varType.base == compiler::parse::BaseTypeKind::Auto) {
            compiler::parse::Type deduced = elemT;
            deduced.isConst               = rf->varType.isConst || elemT.isConst;
            deduced.isReference           = rf->isRef;
            rf->varType                   = deduced;
        }
        recordRangeElemConvDecl(self, rf, elemT);
        self.scopes_.emplace_back();
        const bool boundOk = bindRangeLoopVars(self, rf, elemT);
        bool ok            = false;
        if (boundOk) {
            LoopDepthGuard loopGuard(self.loopDepth_);
            bool bodyRet = false;
            ok           = self.analyzeStmt(rf->body, expectedReturn, bodyRet);
        }
        self.scopes_.pop_back();
        return ok;
    }

    static bool analyzeStructuredBindingStmt(Sema& self, compiler::parse::StructuredBindingStmt* sb)
    {
        if (!self.analyzeExpr(sb->initializer)) {
            return false;
        }
        compiler::parse::Type initT = sb->initializer->richType;
        initT.isReference           = false;
        initT.isRvalueRef           = false;
        if ((initT.base == compiler::parse::BaseTypeKind::Struct) && !initT.isPointer()) {
            const decltype((self.structs_).end()) sit = self.structs_.find(initT.structName);
            if ((sit == self.structs_.end()) || (sit->second->fields.size() != sb->names.size())) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::TypeMismatch, sb->location, "structured binding arity");
                return false;
            }
            for (size_t i = 0; i < sb->names.size(); ++i) {
                compiler::parse::Type bt          = sit->second->fields[i].type;
                bt.isConst                        = bt.isConst || sb->declType.isConst;
                bt.isReference                    = sb->declType.isReference;
                self.scopes_.back()[sb->names[i]] = bt;
            }
            return true;
        }
        if (initT.isArray() && (initT.arrayLength == sb->names.size())) {
            compiler::parse::Type elemT = initT;
            elemT.arrayLength           = 0;
            elemT.isConst               = elemT.isConst || sb->declType.isConst;
            elemT.isReference           = sb->declType.isReference;
            for (const std::string& bname : sb->names) {
                self.scopes_.back()[bname] = elemT;
            }
            return true;
        }
        self.diagnostics_.emitError(
            compiler::diag::DiagnosticId::TypeMismatch, sb->location, "structured binding initializer");
        return false;
    }

    static bool analyzeIfConstevalStmt(Sema& self, compiler::parse::IfConstevalStmt* ic,
        const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
    {
        const bool saved              = self.inConstEvalContext_;
        const bool enclosingConsteval = (self.activeFuncDecl_ != nullptr) && self.activeFuncDecl_->isConsteval;
        self.inConstEvalContext_      = ic->isNegated ? enclosingConsteval : true;
        bool thenRet                  = false;
        if (!self.analyzeStmt(ic->constevalBranch, expectedReturn, thenRet)) {
            self.inConstEvalContext_ = saved;
            return false;
        }
        bool elseRet = false;
        if (ic->runtimeBranch != nullptr) {
            self.inConstEvalContext_ = ic->isNegated ? true : enclosingConsteval;
            if (!self.analyzeStmt(ic->runtimeBranch, expectedReturn, elseRet)) {
                self.inConstEvalContext_ = saved;
                return false;
            }
        }
        self.inConstEvalContext_ = saved;
        outAlwaysReturns         = thenRet && (ic->runtimeBranch != nullptr) && elseRet;
        return true;
    }

    static bool analyzeTryStmt(
        Sema& self, compiler::parse::TryStmt* ts, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
    {
        if (self.target_.noExceptions) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::ExceptionsDisabled, ts->location, "try");
            return false;
        }
        bool tryRet = false;
        if (!self.analyzeStmt(ts->tryBody, expectedReturn, tryRet)) {
            return false;
        }
        bool allCatchesRet = !ts->catches.empty();
        for (compiler::parse::CatchClause& cc : ts->catches) {
            self.scopes_.emplace_back();
            if (!cc.isCatchAll) {
                cc.catchType = self.resolveType(cc.catchType, self.activeNamespaces_);
                if (!cc.varName.empty()) {
                    self.scopes_.back()[cc.varName] = cc.catchType;
                }
            }
            bool catchRet = false;
            const bool ok = self.analyzeStmt(cc.body, expectedReturn, catchRet);
            self.scopes_.pop_back();
            if (!ok) {
                return false;
            }
            allCatchesRet = allCatchesRet && catchRet;
        }
        outAlwaysReturns = tryRet && allCatchesRet;
        return true;
    }

    static bool analyzeAsmStmt(Sema& self, compiler::parse::AsmStmt* asms)
    {
        for (compiler::parse::AsmOperand& outOp : asms->outputs) {
            if (!self.analyzeExpr(outOp.expr) || !outOp.expr->isLValue) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::InvalidInlineAsm, asms->location, "non-lvalue output");
                return false;
            }
        }
        for (compiler::parse::AsmOperand& inOp : asms->inputs) {
            if (!self.analyzeExpr(inOp.expr)) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::InvalidInlineAsm, asms->location, "invalid input");
                return false;
            }
        }
        return true;
    }

    static bool dispatchControlStmt(Sema& self, compiler::parse::Stmt* stmt,
        const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns, bool& outHandled)
    {
        compiler::parse::Stmt* targetNode = std::exchange(stmt, nullptr);
        outHandled                        = true;
        auto* ifStmt                      = dynamic_cast<compiler::parse::IfStmt*>(targetNode);
        if (ifStmt != nullptr) {
            return detail::analyzeIfStmt(self, ifStmt, expectedReturn, outAlwaysReturns);
        }
        auto* ws = dynamic_cast<compiler::parse::WhileStmt*>(targetNode);
        if (ws != nullptr) {
            return detail::analyzeWhileStmt(self, ws, expectedReturn, outAlwaysReturns);
        }
        auto* fs = dynamic_cast<compiler::parse::ForStmt*>(targetNode);
        if (fs != nullptr) {
            return detail::analyzeForStmt(self, fs, expectedReturn, outAlwaysReturns);
        }
        auto* dw = dynamic_cast<compiler::parse::DoWhileStmt*>(targetNode);
        if (dw != nullptr) {
            return analyzeDoWhileStmt(self, dw, expectedReturn);
        }
        auto* sw = dynamic_cast<compiler::parse::SwitchStmt*>(targetNode);
        if (sw != nullptr) {
            return detail::analyzeSwitchStmt(self, sw, expectedReturn, outAlwaysReturns);
        }
        auto* rf = dynamic_cast<compiler::parse::RangeForStmt*>(targetNode);
        if (rf != nullptr) {
            return analyzeRangeForStmt(self, rf, expectedReturn);
        }
        outHandled = false;
        return false;
    }

    static bool analyzeDoWhileStmt(
        Sema& self, compiler::parse::DoWhileStmt* dw, const compiler::parse::Type& expectedReturn)
    {
        bool bodyReturns = false;
        bool ok          = false;
        {
            LoopDepthGuard loopGuard(self.loopDepth_);
            ok = self.analyzeStmt(dw->body, expectedReturn, bodyReturns);
        }
        if (!ok) {
            return false;
        }
        if (!self.analyzeExpr(dw->condition) || !self.convertToBoolIfStruct(dw->condition)
            || !isScalarOrPointer(dw->condition->richType)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, dw->location, "do-while condition");
            return false;
        }
        return true;
    }

    static bool dispatchJumpOrMiscStmt(Sema& self, compiler::parse::Stmt* stmt,
        const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns, bool& outHandled)
    {
        compiler::parse::Stmt* targetNode = std::exchange(stmt, nullptr);
        outHandled                        = true;
        auto* bs                          = dynamic_cast<compiler::parse::BreakStmt*>(targetNode);
        if (bs != nullptr) {
            if ((self.loopDepth_ <= 0) && (self.switchDepth_ <= 0)) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::VerifierFailure, bs->location, "break outside loop or switch");
                return false;
            }
            return true;
        }
        auto* cs = dynamic_cast<compiler::parse::ContinueStmt*>(targetNode);
        if (cs != nullptr) {
            if (self.loopDepth_ <= 0) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::VerifierFailure, cs->location, "continue outside loop");
                return false;
            }
            return true;
        }
        auto* ls = dynamic_cast<compiler::parse::LabelStmt*>(targetNode);
        if (ls != nullptr) {
            bool dummyRet    = false;
            const bool ok    = self.analyzeStmt(ls->stmt, expectedReturn, dummyRet);
            outAlwaysReturns = dummyRet;
            return ok;
        }
        auto* gs = dynamic_cast<compiler::parse::GotoStmt*>(targetNode);
        if (gs != nullptr) {
            if (!self.functionLabels_.contains(gs->targetLabel)) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::UndeclaredIdentifier, gs->location, gs->targetLabel);
                return false;
            }
            return true;
        }
        return dispatchRemainingStmt(self, targetNode, expectedReturn, outAlwaysReturns, outHandled);
    }

    static bool dispatchRemainingStmt(Sema& self, compiler::parse::Stmt* stmt,
        const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns, bool& outHandled)
    {
        compiler::parse::Stmt* targetNode = std::exchange(stmt, nullptr);
        auto* sb                          = dynamic_cast<compiler::parse::StructuredBindingStmt*>(targetNode);
        if (sb != nullptr) {
            return analyzeStructuredBindingStmt(self, sb);
        }
        if (dynamic_cast<compiler::parse::ErrorStmt*>(targetNode) != nullptr) {
            return false;
        }
        auto* as = dynamic_cast<compiler::parse::AssumeStmt*>(targetNode);
        if (as != nullptr) {
            return self.analyzeExpr(as->condition);
        }
        auto* ud = dynamic_cast<compiler::parse::UsingDecl*>(targetNode);
        if (ud != nullptr) {
            if (ud->isTypeAlias) {
                const bool directDecltype = ud->aliasTarget.decltypeExpr != nullptr;
                ud->aliasTarget           = self.resolveType(ud->aliasTarget, self.activeNamespaces_);
                // [dcl.type.decltype] A local alias needs a valid operand.
                // @satisfies REQ-CPP23-7-02-L19
                if (directDecltype && (ud->aliasTarget.structName == "__dependent_failure::decltype")) {
                    self.diagnostics_.emitError(
                        compiler::diag::DiagnosticId::TypeMismatch, ud->location, "decltype operand");
                    return false;
                }
            }
            if (!self.blockUsings_.empty()) {
                self.blockUsings_.back().push_back(ud);
            }
            return true;
        }
        auto* ic = dynamic_cast<compiler::parse::IfConstevalStmt*>(targetNode);
        if (ic != nullptr) {
            return analyzeIfConstevalStmt(self, ic, expectedReturn, outAlwaysReturns);
        }
        auto* ts = dynamic_cast<compiler::parse::TryStmt*>(targetNode);
        if (ts != nullptr) {
            return analyzeTryStmt(self, ts, expectedReturn, outAlwaysReturns);
        }
        auto* asms = dynamic_cast<compiler::parse::AsmStmt*>(targetNode);
        if (asms != nullptr) {
            return analyzeAsmStmt(self, asms);
        }
        outHandled = false;
        return false;
    }

    static bool analyzeStmtImpl(
        Sema& self, compiler::parse::Stmt* stmt, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
    {
        outAlwaysReturns = false;
        auto* block      = dynamic_cast<compiler::parse::CompoundStmt*>(stmt);
        if (block != nullptr) {
            return detail::analyzeCompoundStmt(self, block, expectedReturn, outAlwaysReturns);
        }
        auto* sa = dynamic_cast<compiler::parse::StaticAssertDecl*>(stmt);
        if (sa != nullptr) {
            return detail::analyzeStaticAssertStmt(self, sa);
        }
        auto* varDecl = dynamic_cast<compiler::parse::VarDeclStmt*>(stmt);
        if (varDecl != nullptr) {
            return detail::analyzeVarDeclStmt(self, varDecl);
        }
        auto* ret = dynamic_cast<compiler::parse::ReturnStmt*>(stmt);
        if (ret != nullptr) {
            return detail::analyzeReturnStmt(self, ret, expectedReturn, outAlwaysReturns);
        }
        auto* coRet = dynamic_cast<compiler::parse::CoReturnStmt*>(stmt);
        if (coRet != nullptr) {
            return analyzeCoReturnStmt(self, coRet, outAlwaysReturns);
        }
        auto* exprStmt = dynamic_cast<compiler::parse::ExprStmt*>(stmt);
        if (exprStmt != nullptr) {
            return detail::analyzeExprStmt(self, exprStmt, outAlwaysReturns);
        }
        bool handled = false;
        bool ok      = dispatchControlStmt(self, stmt, expectedReturn, outAlwaysReturns, handled);
        if (handled) {
            return ok;
        }
        return dispatchJumpOrMiscStmt(self, stmt, expectedReturn, outAlwaysReturns, handled) && handled;
    }

    static bool analyzeCoReturnStmt(Sema& self, compiler::parse::CoReturnStmt* coRet, bool& outAlwaysReturns)
    {
        if (self.activeFuncDecl_ == nullptr) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::InvalidCoroutine, coRet->location, "coroutine outside function");
            return false;
        }
        if ((coRet->value != nullptr) && !self.analyzeExpr(coRet->value)) {
            return false;
        }
        outAlwaysReturns = true;
        return true;
    }
};

namespace detail {

bool analyzeStmtImpl(
    Sema& self, compiler::parse::Stmt* stmt, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
{
    return SemaAccess<SemaCoreStmt4LocalTag>::analyzeStmtImpl(self, stmt, expectedReturn, outAlwaysReturns);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
