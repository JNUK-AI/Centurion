/**
 * @file SemaCoreStmt3.cpp
 * @brief Statement analysis helpers for statement analysis (part 3 of 4).
 */
#include "SemaCoreStmtInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreStmt3LocalTag { };

template <> struct SemaAccess<SemaCoreStmt3LocalTag> {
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
    struct SwitchScopeGuard {
        Sema& self;
        bool hasInit { false };
        bool bodyActive { false };
        explicit SwitchScopeGuard(Sema& s, bool hi)
            : self(s)
            , hasInit(hi)
        {
        }
        SwitchScopeGuard(const SwitchScopeGuard&)            = delete;
        SwitchScopeGuard& operator=(const SwitchScopeGuard&) = delete;
        SwitchScopeGuard(SwitchScopeGuard&&)                 = delete;
        SwitchScopeGuard& operator=(SwitchScopeGuard&&)      = delete;
        ~SwitchScopeGuard()
        {
            if (bodyActive) {
                --self.switchDepth_;
                self.blockUsings_.pop_back();
                self.scopes_.pop_back();
            }
            if (hasInit) {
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
    struct SwitchCheckState {
        std::unordered_set<int64_t> seenCases {};
        bool seenDefault { false };
        bool hasDirectBreak { false };
        bool seenNonVacuousDecl { false };
        std::string bypassedName {};
        std::vector<bool> caseHasBody {};
        std::vector<bool> caseAlwaysRet {};
    };
    struct RangeBeginEndInfo {
        bool haveBeginEnd { false };
        compiler::parse::Type beginRetT {};
        std::string beginKey {};
        std::string endKey {};
    };

    static bool analyzeVoidReturnStmt(Sema& self, compiler::parse::ReturnStmt* ret)
    {
        if (ret->value == nullptr) {
            return true;
        }
        if (!self.analyzeExpr(ret->value)) {
            return false;
        }
        if ((ret->value->richType.base != compiler::parse::BaseTypeKind::Void) || ret->value->richType.isPointer()) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, ret->location, "void return");
            return false;
        }
        return true;
    }

    static bool isCallNoReturn(const compiler::parse::CallExpr* call)
    {
        return ((call->resolvedDecl != nullptr) && call->resolvedDecl->isNoReturn)
            || (call->resolvedCallee == "__builtin_unreachable") || (call->callee == "__builtin_abort");
    }

    static bool isCallNoDiscard(const Sema& self, const compiler::parse::CallExpr* call)
    {
        if ((call->resolvedDecl != nullptr) && call->resolvedDecl->isNoDiscard) {
            return true;
        }
        if ((call->richType.base != compiler::parse::BaseTypeKind::Struct) || call->richType.isPointer()
            || call->richType.isReference) {
            return false;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(call->richType.structName);
        return (sit != self.structs_.end()) && (sit->second != nullptr) && sit->second->isNoDiscard;
    }

    static bool analyzeExprStmt(Sema& self, compiler::parse::ExprStmt* exprStmt, bool& outAlwaysReturns)
    {
        if (!self.analyzeExpr(exprStmt->expr)) {
            return false;
        }
        if (dynamic_cast<const compiler::parse::ThrowExpr*>(exprStmt->expr) != nullptr) {
            outAlwaysReturns = true;
            return true;
        }
        const auto* call = dynamic_cast<const compiler::parse::CallExpr*>(exprStmt->expr);
        if (call == nullptr) {
            return true;
        }
        if (isCallNoReturn(call)) {
            outAlwaysReturns = true;
        }
        if (isCallNoDiscard(self, call)) {
            self.diagnostics_.emit(compiler::diag::DiagnosticId::PreprocessorWarning,
                compiler::diag::DiagnosticSeverity::Warning, call->location, "nodiscard return value discarded");
        }
        return true;
    }

    static bool analyzeIfStmt(Sema& self, compiler::parse::IfStmt* ifStmt, const compiler::parse::Type& expectedReturn,
        bool& outAlwaysReturns)
    {
        BlockScopeGuard guard(self, ifStmt->init != nullptr);
        if (ifStmt->init != nullptr) {
            bool dummyRet = false;
            if (!self.analyzeStmt(ifStmt->init, expectedReturn, dummyRet)) {
                return false;
            }
        }
        if (!self.analyzeExpr(ifStmt->condition) || !self.convertToBoolIfStruct(ifStmt->condition)
            || !isScalarOrPointer(ifStmt->condition->richType)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, ifStmt->location, "if condition");
            return false;
        }
        if (ifStmt->isConstexpr) {
            return analyzeConstexprIfBranch(self, ifStmt, expectedReturn, outAlwaysReturns);
        }
        bool thenRet = false;
        bool elseRet = false;
        if (!self.analyzeStmt(ifStmt->thenBranch, expectedReturn, thenRet)) {
            return false;
        }
        if ((ifStmt->elseBranch != nullptr) && !self.analyzeStmt(ifStmt->elseBranch, expectedReturn, elseRet)) {
            return false;
        }
        outAlwaysReturns = thenRet && elseRet;
        return true;
    }

    static bool analyzeConstexprIfBranch(Sema& self, compiler::parse::IfStmt* ifStmt,
        const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
    {
        int64_t condVal = 0;
        if (!self.evalConstExpr(ifStmt->condition, condVal)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::ConstEvalRequired, ifStmt->condition->location, "if constexpr condition");
            return false;
        }
        ifStmt->condition->hasConstValue = true;
        ifStmt->condition->constValue    = condVal;
        bool branchRet                   = false;
        bool ok                          = true;
        if (condVal != 0) {
            ok = self.analyzeStmt(ifStmt->thenBranch, expectedReturn, branchRet);
        } else if (ifStmt->elseBranch != nullptr) {
            ok = self.analyzeStmt(ifStmt->elseBranch, expectedReturn, branchRet);
        }
        // No action required for remaining cases.
        outAlwaysReturns = branchRet;
        return ok;
    }

    static bool isLiteralTrueCond(const compiler::parse::Expr* cond)
    {
        const auto* bl = dynamic_cast<const compiler::parse::BoolLiteralExpr*>(cond);
        if (bl != nullptr) {
            return bl->value;
        }
        const auto* il = dynamic_cast<const compiler::parse::IntLiteralExpr*>(cond);
        return (il != nullptr) && (il->value != 0);
    }

    static bool analyzeWhileStmt(
        Sema& self, compiler::parse::WhileStmt* ws, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
    {
        if (!self.analyzeExpr(ws->condition) || !self.convertToBoolIfStruct(ws->condition)
            || !isScalarOrPointer(ws->condition->richType)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, ws->location, "while condition");
            return false;
        }
        bool bodyReturns = false;
        bool ok          = false;
        {
            LoopDepthGuard loopGuard(self.loopDepth_);
            ok = self.analyzeStmt(ws->body, expectedReturn, bodyReturns);
        }
        if (ok && isLiteralTrueCond(ws->condition) && !detail::stmtHasDirectBreak(ws->body)) {
            outAlwaysReturns = true;
        }
        return ok;
    }

    static bool analyzeForStmt(
        Sema& self, compiler::parse::ForStmt* fs, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
    {
        BlockScopeGuard guard(self, true);
        if (fs->init != nullptr) {
            bool dummyRet = false;
            if (!self.analyzeStmt(fs->init, expectedReturn, dummyRet)) {
                return false;
            }
        }
        if ((fs->condition != nullptr)
            && (!self.analyzeExpr(fs->condition) || !self.convertToBoolIfStruct(fs->condition)
                || !isScalarOrPointer(fs->condition->richType))) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, fs->location, "for condition");
            return false;
        }
        if ((fs->increment != nullptr) && !self.analyzeExpr(fs->increment)) {
            return false;
        }
        bool bodyReturns = false;
        bool ok          = false;
        {
            LoopDepthGuard loopGuard(self.loopDepth_);
            ok = self.analyzeStmt(fs->body, expectedReturn, bodyReturns);
        }
        if (ok && (fs->condition == nullptr) && !detail::stmtHasDirectBreak(fs->body)) {
            outAlwaysReturns = true;
        }
        return ok;
    }

    static void recordSwitchDirectDecl(const Sema& self, const compiler::parse::Stmt* s, SwitchCheckState& st)
    {
        const compiler::parse::Stmt* cur = s;
        const auto* ls                   = dynamic_cast<const compiler::parse::LabelStmt*>(cur);
        while (ls != nullptr) {
            cur = ls->stmt;
            ls  = dynamic_cast<const compiler::parse::LabelStmt*>(cur);
        }
        const auto* vd = dynamic_cast<const compiler::parse::VarDeclStmt*>(cur);
        if (vd != nullptr) {
            if (self.varDeclHasNonVacuousInit(vd)) {
                st.seenNonVacuousDecl = true;
                st.bypassedName       = vd->name;
            }
            return;
        }
        const auto* sb = dynamic_cast<const compiler::parse::StructuredBindingStmt*>(cur);
        if (sb != nullptr) {
            st.seenNonVacuousDecl = true;
            st.bypassedName       = sb->names.empty() ? "binding" : sb->names[0];
        }
    }

    static bool validateSwitchCaseLabel(
        Sema& self, const compiler::parse::SwitchStmt* sw, compiler::parse::SwitchCase& sc, SwitchCheckState& st)
    {
        if (st.seenNonVacuousDecl) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::VerifierFailure, sw->location,
                "switch case bypasses initialization of " + st.bypassedName);
            return false;
        }
        if (sc.isDefault) {
            if (st.seenDefault) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::DuplicateDeclaration, sw->location, "default");
                return false;
            }
            st.seenDefault = true;
            return true;
        }
        if (!self.analyzeExpr(sc.value) || !self.evalConstExpr(sc.value, sc.evaluatedValue)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, sw->location, "case constant");
            return false;
        }
        if (!st.seenCases.insert(sc.evaluatedValue).second) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::DuplicateDeclaration, sw->location, "case");
            return false;
        }
        return true;
    }

    static bool analyzeSwitchStmt(Sema& self, compiler::parse::SwitchStmt* sw,
        const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
    {
        SwitchScopeGuard swGuard(self, sw->init != nullptr);
        if (sw->init != nullptr) {
            self.scopes_.emplace_back();
            self.blockUsings_.emplace_back();
            bool dummyRet = false;
            if (!self.analyzeStmt(sw->init, expectedReturn, dummyRet)) {
                return false;
            }
        }
        if (!self.analyzeExpr(sw->condition)) {
            return false;
        }
        compiler::parse::Type condT = sw->condition->richType;
        condT.isReference           = false;
        condT.isRvalueRef           = false;
        if (!condT.isIntegral() && (condT.base != compiler::parse::BaseTypeKind::Enum)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, sw->location, "switch condition");
            return false;
        }
        ++self.switchDepth_;
        self.scopes_.emplace_back();
        self.blockUsings_.emplace_back();
        swGuard.bodyActive = true;
        return analyzeSwitchCases(self, sw, expectedReturn, outAlwaysReturns);
    }

    static bool analyzeSwitchCases(Sema& self, compiler::parse::SwitchStmt* sw,
        const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
    {
        SwitchCheckState st {};
        for (compiler::parse::Stmt* leading : sw->leadingStmts) {
            bool leadingRet = false;
            if (!self.analyzeStmt(leading, expectedReturn, leadingRet)) {
                return false;
            }
            recordSwitchDirectDecl(self, leading, st);
        }
        for (compiler::parse::SwitchCase& sc : sw->cases) {
            if (!validateSwitchCaseLabel(self, sw, sc, st)) {
                return false;
            }
            bool thisCaseRet = false;
            for (compiler::parse::Stmt* child : sc.body) {
                bool childRet = false;
                if (!self.analyzeStmt(child, expectedReturn, childRet)) {
                    return false;
                }
                recordSwitchDirectDecl(self, child, st);
                thisCaseRet       = thisCaseRet || childRet;
                st.hasDirectBreak = st.hasDirectBreak || detail::stmtHasDirectBreak(child);
            }
            st.caseHasBody.push_back(!sc.body.empty());
            st.caseAlwaysRet.push_back(thisCaseRet);
        }
        outAlwaysReturns = isExhaustiveReturningSwitch(st);
        return true;
    }

    static bool isExhaustiveReturningSwitch(const SwitchCheckState& st)
    {
        if (!st.seenDefault || st.hasDirectBreak || st.caseAlwaysRet.empty()
            || !static_cast<bool>(st.caseAlwaysRet.back())) {
            return false;
        }
        for (size_t i = 0; i < st.caseHasBody.size(); ++i) {
            if (static_cast<bool>(st.caseHasBody[i]) && !st.caseAlwaysRet[i]) {
                return false;
            }
        }
        return true;
    }

    static const Sema::FunctionSignature* lookupRangeMemberFn(
        Sema& self, const std::string& structName, const std::string& memName, bool isConstRange, std::string& outKey)
    {
        const std::string baseKey = structName + "::" + memName;
        if (isConstRange) {
            const decltype((self.functions_).end()) cit = self.functions_.find(baseKey + "#const");
            if (cit != self.functions_.end()) {
                outKey = baseKey + "#const";
                return &cit->second;
            }
        }
        const decltype((self.functions_).end()) fit = self.functions_.find(baseKey);
        if (fit != self.functions_.end()) {
            outKey = baseKey;
            return &fit->second;
        }
        const decltype((self.functions_).end()) cit = self.functions_.find(baseKey + "#const");
        if (cit != self.functions_.end()) {
            outKey = baseKey + "#const";
            return &cit->second;
        }
        return nullptr;
    }

    static compiler::parse::FunctionDecl* resolveFreeRangeFn(
        Sema& self, compiler::parse::RangeForStmt* rf, const compiler::parse::Type& rangeT, const std::string& fnName)
    {
        std::vector<compiler::parse::FunctionDecl*> candsDecls;
        self.scopeGraph_.collectUnqualifiedFunctions(fnName, self.activeNamespaces_, self.blockUsings_, candsDecls);
        self.scopeGraph_.collectADLFunctions(
            fnName, { rangeT }, self.structs_, self.tu_ != nullptr ? self.tu_->typeSystem : nullptr, candsDecls);
        std::vector<OverloadCandidate> cands;
        compiler::parse::Type argT = rangeT;
        argT.isRvalueRef           = !rf->rangeExpr->isLValue;
        for (compiler::parse::FunctionDecl* fn : candsDecls) {
            if ((fn == nullptr) || (fn->params.size() != 1u)) {
                continue;
            }
            OverloadCandidate c;
            c.decl                    = fn;
            c.isTemplateInstantiation = fn->isTemplateInstantiation;
            c.resolvedKey             = fn->qualifiedName.empty() ? fnName : fn->qualifiedName;
            c.icsList.push_back(
                self.buildICS(rf->rangeExpr, argT, fn->params[0].richType, true, false, c.isTemplateInstantiation));
            cands.push_back(std::move(c));
        }
        bool ambig                   = false;
        const OverloadCandidate* win = self.resolveOverloadCandidates(cands, false, rf->location, ambig);
        return (!ambig && (win != nullptr)) ? win->decl : nullptr;
    }

    static const Sema::FunctionSignature* findIterOp(
        Sema& self, const std::string& structName, const std::string& opName, std::string& outKey)
    {
        const std::string baseKey                   = structName + "::" + opName;
        const decltype((self.functions_).end()) cit = self.functions_.find(baseKey + "#const");
        if (cit != self.functions_.end()) {
            outKey = baseKey + "#const";
            return &cit->second;
        }
        const decltype((self.functions_).end()) fit = self.functions_.find(baseKey);
        if (fit != self.functions_.end()) {
            outKey = baseKey;
            return &fit->second;
        }
        return nullptr;
    }

    static bool resolveRangeClassIterator(
        Sema& self, compiler::parse::RangeForStmt* rf, const RangeBeginEndInfo& info, compiler::parse::Type& outElemT)
    {
        const compiler::parse::Type& iterT = info.beginRetT;
        std::string derefKey;
        std::string incKey;
        std::string neKey;
        bool neNegated                               = false;
        const Sema::FunctionSignature* derefSig      = findIterOp(self, iterT.structName, "operator*", derefKey);
        const Sema::FunctionSignature* incSig        = findIterOp(self, iterT.structName, "operator++", incKey);
        const decltype((self.overloads_).end()) ovIt = self.overloads_.find(iterT.structName + "::operator++");
        if (ovIt != self.overloads_.end()) {
            for (const Sema::FunctionSignature& cand : ovIt->second) {
                if ((cand.decl != nullptr) && cand.paramTypes.empty()) {
                    incSig = &cand;
                    incKey = iterT.structName + "::operator++";
                    break;
                }
            }
        }
        const Sema::FunctionSignature* neSig = findIterOp(self, iterT.structName, "operator!=", neKey);
        if (neSig == nullptr) {
            neSig     = findIterOp(self, iterT.structName, "operator==", neKey);
            neNegated = (neSig != nullptr);
        }
        if ((derefSig == nullptr) || (incSig == nullptr) || (neSig == nullptr)) {
            return false;
        }
        rf->hasBeginEnd      = true;
        rf->hasClassIterator = true;
        rf->beginCallee      = info.beginKey;
        rf->endCallee        = info.endKey;
        rf->iteratorType     = iterT;
        rf->iterDerefCallee  = derefKey;
        rf->iterIncCallee    = incKey;
        rf->iterIncDecl      = incSig->decl;
        rf->iterNeCallee     = neKey;
        rf->iterNeNegated    = neNegated;
        outElemT             = derefSig->returnType;
        return true;
    }

    static bool resolveRangeStructProtocol(Sema& self, compiler::parse::RangeForStmt* rf,
        const compiler::parse::Type& rangeT, compiler::parse::Type& outElemT)
    {
        RangeBeginEndInfo info {};
        const bool isConstRange = rangeT.isConst || rangeT.isPointeeConst;
        const Sema::FunctionSignature* bSig
            = lookupRangeMemberFn(self, rangeT.structName, "begin", isConstRange, info.beginKey);
        const Sema::FunctionSignature* eSig
            = lookupRangeMemberFn(self, rangeT.structName, "end", isConstRange, info.endKey);
        if ((bSig != nullptr) && (eSig != nullptr)) {
            info.beginRetT    = bSig->returnType;
            info.haveBeginEnd = true;
        } else {
            compiler::parse::FunctionDecl* bDecl = resolveFreeRangeFn(self, rf, rangeT, "begin");
            compiler::parse::FunctionDecl* eDecl = resolveFreeRangeFn(self, rf, rangeT, "end");
            if ((bDecl != nullptr) && (eDecl != nullptr)) {
                rf->beginEndAreFree = true;
                rf->beginDecl       = bDecl;
                rf->endDecl         = eDecl;
                info.beginKey       = bDecl->qualifiedName;
                info.endKey         = eDecl->qualifiedName;
                info.beginRetT      = bDecl->returnRichType;
                info.haveBeginEnd   = true;
            }
        }
        return finishRangeStructProtocol(self, rf, rangeT, info, outElemT);
    }

    static bool finishRangeStructProtocol(Sema& self, compiler::parse::RangeForStmt* rf,
        const compiler::parse::Type& rangeT, const RangeBeginEndInfo& info, compiler::parse::Type& outElemT)
    {
        if (info.haveBeginEnd && info.beginRetT.isPointer()) {
            rf->hasBeginEnd = true;
            rf->beginCallee = info.beginKey;
            rf->endCallee   = info.endKey;
            outElemT        = info.beginRetT;
            --outElemT.pointerDepth;
            outElemT.isConst        = outElemT.isPointeeConst;
            outElemT.isPointeeConst = false;
            return true;
        }
        if (info.haveBeginEnd && (info.beginRetT.base == compiler::parse::BaseTypeKind::Struct)
            && !info.beginRetT.isPointer()) {
            return resolveRangeClassIterator(self, rf, info, outElemT);
        }
        const std::string dataSym                   = rangeT.structName + "::data";
        const std::string sizeSym                   = rangeT.structName + "::size";
        const decltype((self.functions_).end()) dit = self.functions_.find(dataSym);
        const decltype((self.functions_).end()) sit = self.functions_.find(sizeSym);
        if ((dit != self.functions_.end()) && (sit != self.functions_.end()) && dit->second.returnType.isPointer()) {
            rf->hasDataSize = true;
            rf->dataCallee  = dataSym;
            rf->sizeCallee  = sizeSym;
            outElemT        = dit->second.returnType;
            --outElemT.pointerDepth;
            outElemT.isConst        = outElemT.isPointeeConst;
            outElemT.isPointeeConst = false;
            return true;
        }
        return false;
    }
};

namespace detail {

bool analyzeExprStmt(Sema& self, compiler::parse::ExprStmt* exprStmt, bool& outAlwaysReturns)
{
    return SemaAccess<SemaCoreStmt3LocalTag>::analyzeExprStmt(self, exprStmt, outAlwaysReturns);
}

bool analyzeForStmt(
    Sema& self, compiler::parse::ForStmt* fs, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
{
    return SemaAccess<SemaCoreStmt3LocalTag>::analyzeForStmt(self, fs, expectedReturn, outAlwaysReturns);
}

bool analyzeIfStmt(
    Sema& self, compiler::parse::IfStmt* ifStmt, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
{
    return SemaAccess<SemaCoreStmt3LocalTag>::analyzeIfStmt(self, ifStmt, expectedReturn, outAlwaysReturns);
}

bool analyzeSwitchStmt(
    Sema& self, compiler::parse::SwitchStmt* sw, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
{
    return SemaAccess<SemaCoreStmt3LocalTag>::analyzeSwitchStmt(self, sw, expectedReturn, outAlwaysReturns);
}

bool analyzeVoidReturnStmt(Sema& self, compiler::parse::ReturnStmt* ret)
{
    return SemaAccess<SemaCoreStmt3LocalTag>::analyzeVoidReturnStmt(self, ret);
}

bool analyzeWhileStmt(
    Sema& self, compiler::parse::WhileStmt* ws, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
{
    return SemaAccess<SemaCoreStmt3LocalTag>::analyzeWhileStmt(self, ws, expectedReturn, outAlwaysReturns);
}

bool resolveRangeStructProtocol(
    Sema& self, compiler::parse::RangeForStmt* rf, const compiler::parse::Type& rangeT, compiler::parse::Type& outElemT)
{
    return SemaAccess<SemaCoreStmt3LocalTag>::resolveRangeStructProtocol(self, rf, rangeT, outElemT);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
