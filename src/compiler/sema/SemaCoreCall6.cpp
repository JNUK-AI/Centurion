/**
 * @file SemaCoreCall6.cpp
 * @brief Call expression resolution and overload helpers for expression analysis (part 6 of 6).
 */
#include "SemaCoreCallInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreCall6LocalTag { };

template <> struct SemaAccess<SemaCoreCall6LocalTag> {
    using CallCtx           = detail::CallCtx;
    using CallResolveResult = detail::CallResolveResult;
    using FunctionSignature = Sema::FunctionSignature;
    struct FreeCallState {
        std::string& lookupName;
        bool explicitTemplateCall = false;
        bool isQualifiedCall      = false;
        std::vector<compiler::parse::FunctionDecl*> candidateDecls {};
        OverloadCandidate winningFreeCand {};
        bool matchedFree     = false;
        bool sawOverloadName = false;
    };

    static bool tryImplicitCopyOrDefaultCtor(const CallCtx& ctx, const compiler::parse::StructDecl* sd,
        const std::string& ctorKey, const compiler::parse::Type& stType, bool& handled)
    {
        if (ctx.call->args.empty()) {
            handled                  = true;
            ctx.call->resolvedCallee = "__ctor_default:" + sd->qualifiedName;
            ctx.call->richType       = stType;
            ctx.call->inferredType   = compiler::parse::TypeKind::Int64;
            return true;
        }
        if ((ctx.call->args.size() != 1u) || (ctx.call->args[0] == nullptr)
            || (ctx.call->args[0]->richType.base != compiler::parse::BaseTypeKind::Struct)
            || ctx.call->args[0]->richType.isPointer()) {
            return false;
        }
        if ((ctx.call->args[0]->richType.structName != sd->qualifiedName)
            && !ctx.self.isDerivedFrom(ctx.call->args[0]->richType.structName, sd->qualifiedName)) {
            return false;
        }
        // [ISO/IEC 14882:2024 §11.4.5.3] Implicit copy/move construction for functional cast T(val).
        handled            = true;
        const bool isRval  = !ctx.call->args[0]->isLValue;
        const bool blocked = isRval ? (sd->moveCtorDeleted && sd->copyCtorDeleted) : sd->copyCtorDeleted;
        if (blocked) {
            ctx.self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::DeletedFunctionCall, ctx.call->location, ctorKey);
            return false;
        }
        ctx.call->resolvedCallee = "__ctor_copy:" + sd->qualifiedName;
        ctx.call->richType       = stType;
        ctx.call->inferredType   = compiler::parse::TypeKind::Int64;
        return true;
    }

    static bool tryHandleStructCtorCall(const CallCtx& ctx, const std::string& lookupName, bool& handled)
    {
        handled = false;
        if (detail::isStructNameHiddenByFn(ctx.self, ctx.call, lookupName)) {
            return false;
        }
        const std::string structKey                    = detail::resolveCtorStructKey(ctx.self, ctx.call, lookupName);
        const decltype((ctx.self.structs_).end()) stIt = ctx.self.structs_.find(structKey);
        if (stIt == ctx.self.structs_.end()) {
            return false;
        }
        if (stIt->second->isAbstract) {
            handled = true;
            ctx.self.diagnostics_.emitError(compiler::diag::DiagnosticId::AbstractClassInstantiation,
                ctx.call->location, stIt->second->qualifiedName);
            return false;
        }
        const std::string ctorKey = stIt->second->qualifiedName + "::__ctor";
        compiler::parse::Type stType {};
        stType.base       = compiler::parse::BaseTypeKind::Struct;
        stType.structName = stIt->second->qualifiedName;
        std::vector<compiler::parse::FunctionDecl*> ctorDecls;
        if (!detail::collectCtorDecls(ctx.self, ctorKey, ctx.call, ctorDecls)) {
            handled = true;
            return false;
        }
        if (!ctorDecls.empty()) {
            handled = true;
            return detail::finalizeCtorOverloadCall(ctx, ctorKey, stType, ctorDecls);
        }
        return tryImplicitCopyOrDefaultCtor(ctx, stIt->second, ctorKey, stType, handled);
    }

    static std::unordered_set<std::string> collectAdlNamespaces(const compiler::parse::CallExpr* call)
    {
        std::unordered_set<std::string> adlNamespaces;
        for (const compiler::parse::Expr* arg : call->args) {
            if ((arg != nullptr)
                && ((arg->richType.base == compiler::parse::BaseTypeKind::Struct)
                    || (arg->richType.base == compiler::parse::BaseTypeKind::Enum))) {
                const size_t sep = arg->richType.structName.rfind("::");
                adlNamespaces.insert(
                    sep == std::string::npos ? std::string {} : arg->richType.structName.substr(0, sep));
            }
        }
        return adlNamespaces;
    }

    static bool matchesFreeTemplateName(
        const compiler::parse::TemplateDecl* td, const std::string& lookupName, const std::string& nsQualified)
    {
        if ((td == nullptr) || (td->templatedFunction == nullptr) || !td->templatedFunction->ownerStruct.empty()) {
            return false;
        }
        return (td->name == lookupName) || (td->qualifiedName == lookupName) || (td->qualifiedName == nsQualified);
    }

    static bool isFallbackTemplateVisible(
        const Sema& self, const compiler::parse::CallExpr* call, const std::string& lookupName)
    {
        // [ISO/IEC 14882:2024 §13.8.4.2] Do not bypass Phase-1 definition-point visibility.
        if ((self.activeFuncDecl_ == nullptr) || !self.activeFuncDecl_->isTemplateInstantiation
            || (self.activeFuncDecl_->templateDefOffset == 0u)) {
            return true;
        }
        const uint32_t defFile                      = self.activeFuncDecl_->templateDefFileId;
        const uint32_t defOff                       = self.activeFuncDecl_->templateDefOffset;
        const std::unordered_set<std::string> adlNs = collectAdlNamespaces(call);
        const std::string activePrefix              = detail::joinScopes(self.activeNamespaces_);
        if (defOff == 0u) {
            return true;
        }
        const std::string nsQualified = activePrefix.empty() ? lookupName : (activePrefix + "::" + lookupName);
        for (const compiler::parse::TemplateDecl* td : self.templates_) {
            if (!matchesFreeTemplateName(td, lookupName, nsQualified)) {
                continue;
            }
            if ((td->location.fileId != defFile) || (td->location.offset <= defOff)
                || adlNs.contains(detail::joinScopes(td->scopeNamespaces))) {
                return true;
            }
        }
        return false;
    }

    static void appendNonFriendOverloads(
        const Sema& self, const std::string& key, std::vector<compiler::parse::FunctionDecl*>& out)
    {
        const decltype((self.overloads_).end()) ovIt = self.overloads_.find(key);
        if (ovIt == self.overloads_.end()) {
            return;
        }
        for (const FunctionSignature& sig : ovIt->second) {
            if ((sig.decl != nullptr) && !sig.decl->isFriend) {
                out.push_back(sig.decl);
            }
        }
    }

    static void collectNonTemplateFreeCands(const CallCtx& ctx, FreeCallState& fs)
    {
        if (fs.explicitTemplateCall) {
            return;
        }
        ctx.self.collectCallCandidates(ctx.call, fs.lookupName, ctx.argTypes, fs.candidateDecls);
        if (fs.candidateDecls.empty()) {
            appendNonFriendOverloads(ctx.self, fs.lookupName, fs.candidateDecls);
        }
        if (fs.isQualifiedCall || !fs.candidateDecls.empty()) {
            return;
        }
        for (size_t n = ctx.self.activeNamespaces_.size(); n > 0; --n) {
            const std::string candKey = detail::buildNsPrefix(ctx.self.activeNamespaces_, n) + fs.lookupName;
            if (ctx.self.overloads_.contains(candKey)) {
                fs.lookupName = candKey;
                appendNonFriendOverloads(ctx.self, candKey, fs.candidateDecls);
                return;
            }
        }
    }

    static bool tryFallbackExplicitTemplateInst(const CallCtx& ctx, FreeCallState& fs)
    {
        if (fs.matchedFree || !fs.explicitTemplateCall
            || (!fs.isQualifiedCall && !isFallbackTemplateVisible(ctx.self, ctx.call, fs.lookupName))) {
            return true;
        }
        const std::string fallbackInst = ctx.self.instantiateFunctionTemplate(
            fs.lookupName, ctx.call->templateArgs, ctx.self.activeNamespaces_, ctx.call->args.size());
        if (fallbackInst.empty()) {
            return true;
        }
        fs.lookupName                                    = fallbackInst;
        const decltype((ctx.self.overloads_).end()) ovIt = ctx.self.overloads_.find(fs.lookupName);
        if (ovIt == ctx.self.overloads_.end()) {
            return true;
        }
        std::vector<compiler::parse::FunctionDecl*> fbDecls;
        for (const FunctionSignature& sig : ovIt->second) {
            if (sig.decl != nullptr) {
                fbDecls.push_back(sig.decl);
            }
        }
        CallResolveResult res;
        fs.matchedFree     = detail::resolveCallAgainstDecls(ctx, fbDecls, false, res);
        fs.sawOverloadName = res.sawAny;
        fs.winningFreeCand = res.winner;
        return !res.ambiguous;
    }

    static bool resolveFreeCallWithTemplateMatch(const CallCtx& ctx, FreeCallState& fs, const std::string& tmplLookup,
        const std::vector<compiler::parse::FunctionDecl*>& tmplDecls)
    {
        for (compiler::parse::FunctionDecl* d : tmplDecls) {
            if (d != nullptr) {
                fs.candidateDecls.push_back(d);
            }
        }
        if (fs.candidateDecls.empty()) {
            return true;
        }
        CallResolveResult res;
        fs.matchedFree     = detail::resolveCallAgainstDecls(ctx, fs.candidateDecls, false, res);
        fs.sawOverloadName = res.sawAny;
        fs.winningFreeCand = res.winner;
        if (res.ambiguous) {
            return false;
        }
        if (fs.matchedFree && !fs.winningFreeCand.resolvedKey.empty()) {
            fs.lookupName = fs.winningFreeCand.resolvedKey;
        } else if (fs.matchedFree && !tmplLookup.empty()) {
            fs.lookupName = tmplLookup;
        } else {
            // No action required for remaining cases.
        }
        return true;
    }

    static bool resolveFreeCallTemplateAndOverloads(const CallCtx& ctx, FreeCallState& fs)
    {
        std::vector<compiler::parse::FunctionDecl*> tmplDecls;
        bool tmplAmbiguous         = false;
        std::string tmplLookup     = fs.lookupName;
        const bool hasNonTmplCands = !fs.candidateDecls.empty();
        const size_t preTmplErrs   = ctx.self.diagnostics_.snapshot();
        // [ISO/IEC 14882:2024 §12.2.2] Gather function template candidates before final overload ranking.
        if (ctx.self.resolveFunctionTemplateCall(tmplLookup, ctx.call->templateArgs, ctx.call->args, tmplDecls,
                tmplAmbiguous, ctx.call->location, hasNonTmplCands)) {
            return resolveFreeCallWithTemplateMatch(ctx, fs, tmplLookup, tmplDecls);
        }
        if (tmplAmbiguous || (!hasNonTmplCands && (ctx.self.diagnostics_.snapshot() > preTmplErrs))) {
            return false;
        }
        if (!fs.candidateDecls.empty()) {
            CallResolveResult res;
            fs.matchedFree     = detail::resolveCallAgainstDecls(ctx, fs.candidateDecls, false, res);
            fs.sawOverloadName = res.sawAny;
            fs.winningFreeCand = res.winner;
            if (res.ambiguous) {
                return false;
            }
        }
        return tryFallbackExplicitTemplateInst(ctx, fs);
    }

    static bool finalizeFreeCall(const CallCtx& ctx, const FreeCallState& fs)
    {
        if (!fs.matchedFree || (fs.winningFreeCand.decl == nullptr)) {
            ctx.self.diagnostics_.emitError(fs.sawOverloadName ? compiler::diag::DiagnosticId::ArgumentCountMismatch
                                                               : compiler::diag::DiagnosticId::UndeclaredIdentifier,
                ctx.call->location, fs.lookupName);
            return false;
        }
        if (fs.winningFreeCand.decl->isDeleted) {
            ctx.self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::DeletedFunctionCall, ctx.call->location, fs.lookupName);
            return false;
        }
        if (!ctx.self.inUnevaluatedContext_
            && ((fs.winningFreeCand.decl->qualifiedName == "std::declval")
                || fs.winningFreeCand.decl->qualifiedName.starts_with("std::declval<"))) {
            // [ISO/IEC 14882:2024 §22.2.6] Reject odr-use of std::declval outside unevaluated contexts.
            ctx.self.diagnostics_.emitError(compiler::diag::DiagnosticId::StaticAssertFailed, ctx.call->location,
                "std::declval can only be used in an unevaluated context");
            return false;
        }
        if (fs.winningFreeCand.decl->isDeprecated) {
            ctx.self.diagnostics_.emit(compiler::diag::DiagnosticId::PreprocessorWarning,
                compiler::diag::DiagnosticSeverity::Warning, ctx.call->location, "deprecated function called");
        }
        if (!ctx.self.applyDefaultArgsAndConversions(ctx.call, fs.winningFreeCand)
            || !detail::deduceAutoReturn(ctx.self, fs.winningFreeCand.decl, true, true)) {
            return false;
        }
        const std::string resolvedKey
            = fs.winningFreeCand.resolvedKey.empty() ? fs.lookupName : fs.winningFreeCand.resolvedKey;
        detail::setCallDeclResult(ctx.call, fs.winningFreeCand.decl, resolvedKey, true);
        return detail::handleConstevalCall(ctx.self, ctx.call, fs.winningFreeCand.decl);
    }

    static bool handleFreeCall(const CallCtx& ctx, std::string& lookupName)
    {
        const bool explicitTemplateCall = ctx.call->hasTemplateArgs || !ctx.call->templateArgs.empty();
        // [ISO/IEC 14882:2024 §7.6.1.4] Functional-style type conversion for scalar/alias types.
        if (!explicitTemplateCall && (ctx.call->args.size() <= 1) && !lookupName.empty()) {
            compiler::parse::Type probeT;
            probeT.base                               = compiler::parse::BaseTypeKind::Struct;
            probeT.structName                         = lookupName;
            const compiler::parse::Type resolvedAlias = ctx.self.resolveType(probeT, ctx.self.activeNamespaces_);
            if ((resolvedAlias.base != compiler::parse::BaseTypeKind::Struct)
                && (resolvedAlias.base != compiler::parse::BaseTypeKind::Void)) {
                ctx.call->resolvedCallee = "__functional_cast";
                ctx.call->richType       = resolvedAlias;
                ctx.call->inferredType   = resolvedAlias.toTypeKind();
                ctx.call->isLValue       = false;
                return true;
            }
        }
        const auto* calleeQRef = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(ctx.call->calleeExpr);
        const bool isQualifiedCall
            = ((calleeQRef != nullptr) && !calleeQRef->scopes.empty()) || (lookupName.find("::") != std::string::npos);
        FreeCallState fs { lookupName };
        fs.explicitTemplateCall = explicitTemplateCall;
        fs.isQualifiedCall      = isQualifiedCall;
        collectNonTemplateFreeCands(ctx, fs);
        if (!resolveFreeCallTemplateAndOverloads(ctx, fs)) {
            return false;
        }
        return finalizeFreeCall(ctx, fs);
    }

    static bool analyzeCallArgs(
        Sema& self, compiler::parse::CallExpr* call, std::vector<compiler::parse::Type>& argTypes)
    {
        argTypes.reserve(call->args.size());
        for (compiler::parse::Expr* arg : call->args) {
            if (!self.analyzeExpr(arg)
                || (!isScalarOrPointer(arg->richType) && !arg->richType.isArray()
                    && (arg->richType.base != compiler::parse::BaseTypeKind::Struct))) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, call->location, call->callee);
                return false;
            }
            compiler::parse::Type at = arg->richType;
            at.isRvalueRef           = !arg->isLValue;
            argTypes.push_back(std::move(at));
        }
        return true;
    }

    static bool analyzeCallExpr(Sema& self, compiler::parse::CallExpr* call)
    {
        std::vector<compiler::parse::Type> argTypes;
        if (!analyzeCallArgs(self, call, argTypes)) {
            return false;
        }
        bool handled = false;
        bool ok      = detail::tryBuiltinCall(self, call, handled);
        if (handled) {
            return ok;
        }
        const CallCtx ctx { self, call, argTypes };
        auto* lamCallee = dynamic_cast<compiler::parse::LambdaExpr*>(call->calleeExpr);
        if (lamCallee != nullptr) {
            return detail::handleLambdaCallee(ctx, lamCallee);
        }
        auto* refCallee = dynamic_cast<compiler::parse::DeclRefExpr*>(call->calleeExpr);
        if (refCallee != nullptr) {
            ok = detail::handleDeclRefCallee(ctx, refCallee, handled);
            if (handled) {
                return ok;
            }
        }
        ok = detail::handleIndirectCallee(ctx, handled);
        if (handled) {
            return ok;
        }
        detail::rewriteImplicitMemberCall(self, call);
        auto* mem = dynamic_cast<compiler::parse::MemberExpr*>(call->calleeExpr);
        if (mem != nullptr) {
            return detail::handleMemberCall(ctx, mem);
        }
        std::string lookupName = detail::resolveQualifiedCallName(self, call);
        ok                     = tryHandleStructCtorCall(ctx, lookupName, handled);
        return handled ? ok : handleFreeCall(ctx, lookupName);
    }
};

namespace detail {

bool analyzeCallExpr(Sema& self, compiler::parse::CallExpr* call)
{
    return SemaAccess<SemaCoreCall6LocalTag>::analyzeCallExpr(self, call);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
