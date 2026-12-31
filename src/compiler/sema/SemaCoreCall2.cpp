/**
 * @file SemaCoreCall2.cpp
 * @brief Call expression resolution and overload helpers for expression analysis (part 2 of 6).
 */
#include "SemaCoreCallInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreCall2LocalTag { };

template <> struct SemaAccess<SemaCoreCall2LocalTag> {
    using CallCtx           = detail::CallCtx;
    using FunctionSignature = Sema::FunctionSignature;
    struct OpCallOpts {
        bool isConstObj     = false;
        bool applyDefaults  = false;
        bool skipSelf       = false;
        bool restoreDeduced = false;
    };

    static bool tryBuiltinCall(Sema& self, compiler::parse::CallExpr* call, bool& handled)
    {
        handled = false;
        if (detail::tryCoroBuiltin(call, handled)) {
            return true;
        }
        bool ok = detail::tryAtomicBuiltin(self, call, handled);
        if (handled) {
            return ok;
        }
        if (detail::tryBitAndMemBuiltin(call, handled)) {
            return true;
        }
        ok = detail::trySimpleControlBuiltin(self, call, handled);
        if (handled) {
            return ok;
        }
        ok = detail::tryIntrospectionBuiltin(self, call, handled);
        if (handled) {
            return ok;
        }
        return detail::trySourceLocBuiltin(self, call, handled) || detail::tryMathBuiltin(call, handled);
    }

    static bool hasRequiredDefaults(const compiler::parse::FunctionDecl* fn, size_t argCount, size_t off)
    {
        if (fn == nullptr) {
            return false;
        }
        const size_t totalParams = fn->params.size();
        for (size_t k = argCount + off; k < totalParams; ++k) {
            if (fn->params[k].defaultValue == nullptr) {
                return false;
            }
        }
        return true;
    }

    static void appendEllipsisICS(OverloadCandidate& c, size_t argCount, size_t maxParams)
    {
        for (size_t i = maxParams; i < argCount; ++i) {
            ImplicitConversionSequence ell;
            ell.rank        = ConversionRank::Ellipsis;
            ell.primaryKind = ConversionKind::EllipsisConv;
            c.icsList.push_back(ell);
        }
    }

    static void collectOpCallCandidates(
        const CallCtx& ctx, const std::string& opSym, std::vector<OverloadCandidate>& outCands)
    {
        const decltype((ctx.self.overloads_).end()) ovIt = ctx.self.overloads_.find(opSym);
        if (ovIt == ctx.self.overloads_.end()) {
            return;
        }
        for (const FunctionSignature& sig : ovIt->second) {
            if (sig.decl == nullptr) {
                continue;
            }
            const bool isVar       = sig.decl->isVariadic;
            const size_t maxParams = sig.decl->params.size();
            if (((ctx.call->args.size() > maxParams) && !isVar)
                || !hasRequiredDefaults(sig.decl, ctx.call->args.size(), 0u)) {
                continue;
            }
            OverloadCandidate c;
            c.decl                    = sig.decl;
            c.isMemberMethod          = sig.isMemberMethod;
            c.isConstMethod           = sig.isConstMethod;
            c.isTemplateInstantiation = sig.decl->isTemplateInstantiation;
            c.resolvedKey             = opSym;
            const size_t nCheck       = std::min(ctx.call->args.size(), maxParams);
            for (size_t i = 0; i < nCheck; ++i) {
                c.icsList.push_back(ctx.self.buildICS(ctx.call->args[i], ctx.argTypes[i], sig.decl->params[i].richType,
                    true, false, c.isTemplateInstantiation));
            }
            outCands.push_back(std::move(c));
        }
    }

    static void buildOpTemplateCands(const CallCtx& ctx, const std::string& ownerStruct, const std::string& opSym,
        const std::vector<compiler::parse::FunctionDecl*>& tmplDecls, std::vector<OverloadCandidate>& cands)
    {
        for (compiler::parse::FunctionDecl* td : tmplDecls) {
            if (td == nullptr) {
                continue;
            }
            td->isMemberMethod = true;
            td->ownerStruct    = ownerStruct;
            OverloadCandidate c;
            c.decl                    = td;
            c.isTemplateInstantiation = true;
            c.resolvedKey             = opSym;
            for (size_t i = 0; (i < ctx.call->args.size()) && (i < td->params.size()); ++i) {
                c.icsList.push_back(
                    ctx.self.buildICS(ctx.call->args[i], ctx.argTypes[i], td->params[i].richType, true, false, true));
            }
            cands.push_back(std::move(c));
        }
    }

    static bool resolveOpCallTemplate(const CallCtx& ctx, const std::string& ownerStruct, const OpCallOpts& opts)
    {
        const std::string opSym = ownerStruct + "::operator()";
        std::vector<compiler::parse::FunctionDecl*> tmplDecls;
        bool tmplAmbig        = false;
        std::string lookupSym = opSym;
        ctx.self.resolveFunctionTemplateCall(
            lookupSym, ctx.call->templateArgs, ctx.call->args, tmplDecls, tmplAmbig, ctx.call->location, true);
        if (tmplAmbig) {
            return false;
        }
        if (tmplDecls.empty()) {
            ctx.self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::ArgumentCountMismatch, ctx.call->location, opSym);
            return false;
        }
        std::vector<OverloadCandidate> cands;
        buildOpTemplateCands(ctx, ownerStruct, opSym, tmplDecls, cands);
        bool cAmbig = false;
        const OverloadCandidate* win
            = ctx.self.resolveOverloadCandidates(cands, opts.isConstObj, ctx.call->location, cAmbig);
        if (cAmbig) {
            return false;
        }
        if ((win == nullptr) || (win->decl == nullptr)) {
            ctx.self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::ArgumentCountMismatch, ctx.call->location, opSym);
            return false;
        }
        if ((opts.applyDefaults && !ctx.self.applyDefaultArgsAndConversions(ctx.call, *win))
            || !detail::deduceAutoReturn(ctx.self, win->decl, opts.skipSelf, opts.restoreDeduced)) {
            return false;
        }
        detail::setCallDeclResult(ctx.call, win->decl, opSym, false);
        return true;
    }

    static bool handleLambdaCallee(const CallCtx& ctx, compiler::parse::LambdaExpr* lamCallee)
    {
        if (!ctx.self.synthesizeLambdaClosure(lamCallee)) {
            return false;
        }
        const std::string opSym = lamCallee->synthesizedStructName + "::operator()";
        std::vector<OverloadCandidate> opCands;
        collectOpCallCandidates(ctx, opSym, opCands);
        bool ambiguous = false;
        const OverloadCandidate* opWin
            = ctx.self.resolveOverloadCandidates(opCands, false, ctx.call->location, ambiguous);
        if (ambiguous) {
            return false;
        }
        if (opWin == nullptr) {
            OpCallOpts opts;
            opts.applyDefaults  = true;
            opts.skipSelf       = true;
            opts.restoreDeduced = true;
            return resolveOpCallTemplate(ctx, lamCallee->synthesizedStructName, opts);
        }
        if (!ctx.self.applyDefaultArgsAndConversions(ctx.call, *opWin)) {
            return false;
        }
        detail::setCallDeclResult(ctx.call, opWin->decl, opSym, false);
        return true;
    }

    static bool tryCanonicalFnPtrCall(
        const CallCtx& ctx, compiler::parse::DeclRefExpr* refCallee, const compiler::parse::Type& varT, bool& handled)
    {
        if (!varT.canonicalType.isValid() || (ctx.self.tu_ == nullptr) || (ctx.self.tu_->typeSystem == nullptr)) {
            return false;
        }
        const compiler::parse::TypeSystem& ts = *ctx.self.tu_->typeSystem;
        compiler::parse::QualType curFnQt     = varT.canonicalType;
        if ((ts.kindOf(curFnQt) == compiler::parse::TypeNodeKind::LValueRef)
            || (ts.kindOf(curFnQt) == compiler::parse::TypeNodeKind::RValueRef)) {
            curFnQt = ts.nodeOf(curFnQt.id).pointee;
        }
        if ((ts.kindOf(curFnQt) == compiler::parse::TypeNodeKind::Pointer) && ts.nodeOf(curFnQt.id).pointee.isValid()) {
            curFnQt = ts.nodeOf(curFnQt.id).pointee;
        }
        if (!curFnQt.isValid() || (ts.kindOf(curFnQt) != compiler::parse::TypeNodeKind::Function)) {
            return false;
        }
        handled                                 = true;
        const compiler::parse::QualType fnRetQt = ts.nodeOf(curFnQt.id).returnType;
        if (!ctx.self.analyzeExpr(refCallee)) {
            return false;
        }
        compiler::parse::Type retT = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
        if (fnRetQt.isValid()) {
            retT = ctx.self.resolveType(ctx.self.tu_->typeSystem->toLegacyType(fnRetQt), ctx.self.activeNamespaces_);
        }
        ctx.call->richType       = retT;
        ctx.call->inferredType   = retT.toTypeKind();
        ctx.call->resolvedCallee = "__centurion_fp_call";
        return true;
    }

    static bool tryDeclRefFnPtr(
        const CallCtx& ctx, compiler::parse::DeclRefExpr* refCallee, const compiler::parse::Type& varT, bool& handled)
    {
        const bool fpOk = tryCanonicalFnPtrCall(ctx, refCallee, varT, handled);
        if (handled) {
            return fpOk;
        }
        if ((varT.base == compiler::parse::BaseTypeKind::Function)
            || ((varT.base == compiler::parse::BaseTypeKind::Void) && (varT.pointerDepth == 1))) {
            // [ISO/IEC 14882:2024 §7.6.1.3] Allow indirect call through a decayed function-pointer variable.
            handled = true;
            if (!ctx.self.analyzeExpr(refCallee)) {
                return false;
            }
            detail::setVoidResult(ctx.call, "__centurion_fp_call");
            return true;
        }
        return false;
    }

    static bool handleDeclRefCallee(const CallCtx& ctx, compiler::parse::DeclRefExpr* refCallee, bool& handled)
    {
        handled = false;
        compiler::parse::Type varT {};
        if (!ctx.self.lookupVar(refCallee->name, varT)) {
            return false;
        }
        const bool fpOk = tryDeclRefFnPtr(ctx, refCallee, varT, handled);
        if (handled) {
            return fpOk;
        }
        if ((varT.base != compiler::parse::BaseTypeKind::Struct) || varT.isPointer()) {
            return false;
        }
        handled = true;
        if (!ctx.self.analyzeExpr(refCallee)) {
            return false;
        }
        const std::string opSym = varT.structName + "::operator()";
        const bool isConstObj   = varT.isConst || varT.isPointeeConst;
        std::vector<OverloadCandidate> opCands;
        collectOpCallCandidates(ctx, opSym, opCands);
        bool ambiguous = false;
        const OverloadCandidate* opWin
            = ctx.self.resolveOverloadCandidates(opCands, isConstObj, ctx.call->location, ambiguous);
        if (ambiguous) {
            return false;
        }
        if (opWin == nullptr) {
            OpCallOpts opts;
            opts.isConstObj    = isConstObj;
            opts.applyDefaults = true;
            return resolveOpCallTemplate(ctx, varT.structName, opts);
        }
        if (!ctx.self.applyDefaultArgsAndConversions(ctx.call, *opWin)) {
            return false;
        }
        detail::setCallDeclResult(ctx.call, opWin->decl, opSym, false);
        return true;
    }

    static bool detectCanonicalFnPtr(
        const Sema& self, const compiler::parse::Type& ct, compiler::parse::QualType& outFnQt)
    {
        const compiler::parse::TypeSystem& ts = *self.tu_->typeSystem;
        const compiler::parse::TypeNode& node = ts.nodeOf(ct.canonicalType.id);
        if (node.kind == compiler::parse::TypeNodeKind::Function) {
            outFnQt = ct.canonicalType;
            return true;
        }
        if ((node.kind == compiler::parse::TypeNodeKind::Pointer) && node.pointee.isValid()
            && (ts.kindOf(node.pointee) == compiler::parse::TypeNodeKind::Function)) {
            outFnQt = node.pointee;
            return true;
        }
        if ((node.kind == compiler::parse::TypeNodeKind::MemberPointer) && node.memberType.isValid()
            && (ts.kindOf(node.memberType) == compiler::parse::TypeNodeKind::Function)) {
            outFnQt = node.memberType;
            return true;
        }
        return false;
    }

    static bool detectFnPtrType(const Sema& self, const compiler::parse::Type& ct, compiler::parse::QualType& outFnQt)
    {
        if ((self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr) && ct.canonicalType.isValid()
            && detectCanonicalFnPtr(self, ct, outFnQt)) {
            return true;
        }
        return (ct.base == compiler::parse::BaseTypeKind::Function)
            || ((ct.base == compiler::parse::BaseTypeKind::Void) && (ct.pointerDepth == 1));
    }

    static bool isArbitraryCalleeExpr(const CallCtx& ctx)
    {
        const compiler::parse::Expr* e = ctx.call->calleeExpr;
        if (dynamic_cast<const compiler::parse::QualifiedRefExpr*>(e) != nullptr) {
            // [over.call.object] A qualified global can name a function object.
            // @satisfies REQ-CPP23-12-01-L10
            return ctx.self.globals_.contains(detail::resolveQualifiedCallName(ctx.self, ctx.call));
        }
        return (e != nullptr) && (dynamic_cast<const compiler::parse::DeclRefExpr*>(e) == nullptr)
            && (dynamic_cast<const compiler::parse::MemberExpr*>(e) == nullptr);
    }

    static bool handleIndirectFnPtrResult(const CallCtx& ctx, compiler::parse::QualType fnQt)
    {
        compiler::parse::Type retT = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
        if (fnQt.isValid() && (ctx.self.tu_ != nullptr) && (ctx.self.tu_->typeSystem != nullptr)) {
            const compiler::parse::QualType fnRetQt = ctx.self.tu_->typeSystem->nodeOf(fnQt.id).returnType;
            if (fnRetQt.isValid()) {
                retT
                    = ctx.self.resolveType(ctx.self.tu_->typeSystem->toLegacyType(fnRetQt), ctx.self.activeNamespaces_);
            }
        }
        ctx.call->richType       = retT;
        ctx.call->inferredType   = retT.toTypeKind();
        ctx.call->resolvedCallee = "__centurion_fp_call";
        return true;
    }

    static bool handleIndirectCallee(const CallCtx& ctx, bool& handled)
    {
        handled = false;
        if (!isArbitraryCalleeExpr(ctx)) {
            return false;
        }
        if (!ctx.self.analyzeExpr(ctx.call->calleeExpr)) {
            handled = true;
            return false;
        }
        if (dynamic_cast<compiler::parse::LambdaExpr*>(ctx.call->calleeExpr) == nullptr) {
            compiler::parse::QualType fnQt {};
            if (detectFnPtrType(ctx.self, ctx.call->calleeExpr->richType, fnQt)) {
                handled = true;
                return handleIndirectFnPtrResult(ctx, fnQt);
            }
        }
        const compiler::parse::Type& fnT = ctx.call->calleeExpr->richType;
        if ((fnT.base != compiler::parse::BaseTypeKind::Struct) || fnT.isPointer()) {
            return false;
        }
        handled                 = true;
        const std::string opSym = fnT.structName + "::operator()";
        bool ambiguous          = false;
        const bool isConstObj   = fnT.isConst || fnT.isPointeeConst;
        const FunctionSignature* opSig
            = ctx.self.resolveOverload(opSym, ctx.argTypes, isConstObj, ctx.call->location, ambiguous);
        if (ambiguous) {
            return false;
        }
        if (opSig == nullptr) {
            OpCallOpts opts;
            opts.isConstObj = isConstObj;
            return resolveOpCallTemplate(ctx, fnT.structName, opts);
        }
        ctx.call->resolvedDecl   = opSig->decl;
        ctx.call->resolvedCallee = opSym;
        ctx.call->richType       = opSig->returnType;
        ctx.call->inferredType   = ctx.call->richType.toTypeKind();
        return true;
    }

    static bool shouldAnalyzeForConsteval(const Sema& self, compiler::parse::FunctionDecl* callee)
    {
        if (callee->isDeclarationOnly || (callee->body == nullptr) || self.analyzedFunctions_.contains(callee)) {
            return false;
        }
        if (callee->isConsteval) {
            return true;
        }
        return callee->isConstexpr
            && (callee->isTemplateInstantiation || callee->isDefaulted
                || (callee->isMemberMethod && (callee->name == "operator()")));
    }

    static bool canEscalateConsteval(const compiler::parse::FunctionDecl* fn)
    {
        return (fn != nullptr) && !fn->isConsteval
            && (fn->isTemplateInstantiation || fn->isDefaulted || (fn->isMemberMethod && (fn->name == "operator()")));
    }

    static bool handleConstevalCall(
        Sema& self, compiler::parse::CallExpr* callNode, compiler::parse::FunctionDecl* callee)
    {
        if (callee == nullptr) {
            return true;
        }
        if (shouldAnalyzeForConsteval(self, callee)) {
            const bool bodyOk = detail::analyzeFunctionSavingState(self, callee, true, true);
            if (!bodyOk) {
                return false;
            }
        }
        if (!callee->isConsteval) {
            return true;
        }
        APValue ceVal;
        if (self.evalConstValue(callNode, ceVal)) {
            if (ceVal.kind == APValueKind::Int) {
                callNode->hasConstevalValue = true;
                callNode->constevalValue    = ceVal.intVal;
            } else if (ceVal.kind == APValueKind::Float) {
                callNode->hasConstevalFloat = true;
                callNode->constevalFloat    = ceVal.floatVal;
            } else {
                // No action required for remaining cases.
            }
            return true;
        }
        if (self.inConstEvalContext_) {
            return true;
        }
        // [ISO/IEC 14882:2024 P2564R3] Escalate immediate-escalating functions calling consteval expressions.
        if (canEscalateConsteval(self.activeFuncDecl_)) {
            self.activeFuncDecl_->isConsteval = true;
            return true;
        }
        self.diagnostics_.emitError(
            compiler::diag::DiagnosticId::ConstEvalRequired, callNode->location, callNode->resolvedCallee);
        return false;
    }

    static bool isEligibleUnqualifiedMethodCall(const Sema& self, const compiler::parse::CallExpr* call)
    {
        if (self.activeStruct_.empty() || (self.activeFuncDecl_ == nullptr) || call->callee.empty()) {
            return false;
        }
        if ((call->calleeExpr != nullptr)
            && (dynamic_cast<compiler::parse::DeclRefExpr*>(call->calleeExpr) == nullptr)) {
            return false;
        }
        if (call->callee.find("::") != std::string::npos) {
            return false;
        }
        return (call->callee != "operator delete") && (call->callee != "operator delete[]")
            && (call->callee != "operator new") && (call->callee != "operator new[]");
    }
};

namespace detail {

void appendEllipsisICS(OverloadCandidate& c, size_t argCount, size_t maxParams)
{
    SemaAccess<SemaCoreCall2LocalTag>::appendEllipsisICS(c, argCount, maxParams);
}

bool handleConstevalCall(Sema& self, compiler::parse::CallExpr* callNode, compiler::parse::FunctionDecl* callee)
{
    return SemaAccess<SemaCoreCall2LocalTag>::handleConstevalCall(self, callNode, callee);
}

bool handleDeclRefCallee(const CallCtx& ctx, compiler::parse::DeclRefExpr* refCallee, bool& handled)
{
    return SemaAccess<SemaCoreCall2LocalTag>::handleDeclRefCallee(ctx, refCallee, handled);
}

bool handleIndirectCallee(const CallCtx& ctx, bool& handled)
{
    return SemaAccess<SemaCoreCall2LocalTag>::handleIndirectCallee(ctx, handled);
}

bool handleLambdaCallee(const CallCtx& ctx, compiler::parse::LambdaExpr* lamCallee)
{
    return SemaAccess<SemaCoreCall2LocalTag>::handleLambdaCallee(ctx, lamCallee);
}

bool hasRequiredDefaults(const compiler::parse::FunctionDecl* fn, size_t argCount, size_t off)
{
    return SemaAccess<SemaCoreCall2LocalTag>::hasRequiredDefaults(fn, argCount, off);
}

bool isEligibleUnqualifiedMethodCall(const Sema& self, const compiler::parse::CallExpr* call)
{
    return SemaAccess<SemaCoreCall2LocalTag>::isEligibleUnqualifiedMethodCall(self, call);
}

bool tryBuiltinCall(Sema& self, compiler::parse::CallExpr* call, bool& handled)
{
    return SemaAccess<SemaCoreCall2LocalTag>::tryBuiltinCall(self, call, handled);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
