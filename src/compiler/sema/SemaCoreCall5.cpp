/**
 * @file SemaCoreCall5.cpp
 * @brief Call expression resolution and overload helpers for expression analysis (part 5 of 6).
 */
#include "SemaCoreCallInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreCall5LocalTag { };

template <> struct SemaAccess<SemaCoreCall5LocalTag> {
    using CallCtx           = detail::CallCtx;
    using CallResolveResult = detail::CallResolveResult;
    using FunctionSignature = Sema::FunctionSignature;

    static void resolveQualifiedScopeAliasAndBases(const Sema& self, std::string& scopeStr)
    {
        if (detail::resolveScopeFromBlockAlias(self, scopeStr) || self.activeStruct_.empty()) {
            return;
        }
        // [ISO/IEC 14882:2024 §6.5.2] Search enclosing classes and base classes for qualified call scopes.
        std::vector<std::string> baseQueue;
        std::unordered_set<std::string> visitedBases;
        detail::seedEnclosingClassQueue(self.activeStruct_, baseQueue, visitedBases);
        for (size_t qi = 0; qi < baseQueue.size(); ++qi) {
            const std::string curClass = baseQueue[qi];
            if (detail::tryMatchClassScopeCand(self, curClass + "::" + scopeStr, scopeStr)) {
                return;
            }
            detail::enqueueVectorBases(self, curClass, baseQueue, visitedBases);
        }
    }

    static bool tryResolveScopeDirective(const Sema& self, const compiler::parse::UsingDecl* ud, std::string& scopeStr)
    {
        if ((ud == nullptr) || !ud->isDirective || ud->name.empty()) {
            return false;
        }
        std::string nsTarget = detail::joinScopes(ud->scopes);
        if (!nsTarget.empty()) {
            nsTarget.append("::");
        }
        nsTarget.append(ud->name);
        const std::string cand = nsTarget + "::" + scopeStr;
        if (detail::isCanonicalTypeName(self, cand)) {
            scopeStr = cand;
            return true;
        }
        return false;
    }

    static void resolveQualifiedScopeFromUsings(Sema& self, std::string& scopeStr)
    {
        std::string resolvedType;
        if (self.scopeGraph_.resolveTypeName(scopeStr, self.activeNamespaces_, self.blockUsings_, resolvedType)) {
            scopeStr = std::move(resolvedType);
            return;
        }
        using itIter = decltype((self.blockUsings_).rbegin());
        for (itIter it = self.blockUsings_.rbegin(); it != self.blockUsings_.rend(); ++it) {
            for (const compiler::parse::UsingDecl* ud : *it) {
                if ((ud != nullptr) && ud->isTypeAlias && (ud->name == scopeStr)
                    && !ud->aliasTarget.structName.empty()) {
                    scopeStr = ud->aliasTarget.structName;
                    break;
                }
                if (tryResolveScopeDirective(self, ud, scopeStr)) {
                    break;
                }
            }
            if (detail::isCanonicalTypeName(self, scopeStr)) {
                break;
            }
        }
    }

    static std::string resolveAliasPrefixInActiveStruct(const Sema& self, const std::string& callee)
    {
        if (self.activeStruct_.empty()) {
            return callee;
        }
        const size_t firstSep = callee.find("::");
        if (firstSep == std::string::npos) {
            return callee;
        }
        const std::string firstSeg = callee.substr(0, firstSep);
        const std::string restSeg  = callee.substr(firstSep + 2);
        std::string prefix         = self.activeStruct_;
        while (!prefix.empty()) {
            const decltype((self.aliases_).end()) ait = self.aliases_.find(prefix + "::" + firstSeg);
            if ((ait != self.aliases_.end()) && (ait->second.base == compiler::parse::BaseTypeKind::Struct)
                && !ait->second.structName.empty()) {
                return ait->second.structName + "::" + restSeg;
            }
            const size_t cut = prefix.rfind("::");
            if (cut == std::string::npos) {
                break;
            }
            prefix = prefix.substr(0, cut);
        }
        return callee;
    }

    static std::string buildQualifiedRefScope(Sema& self, const compiler::parse::QualifiedRefExpr* qref)
    {
        std::string scopeStr;
        for (size_t i = 0; i < qref->scopes.size(); ++i) {
            if (i > 0) {
                scopeStr.append("::");
            }
            scopeStr.append(qref->scopes[i]);
            const bool hasScopeArgs
                = ((i < qref->scopeHasTemplateArgs.size()) && static_cast<bool>(qref->scopeHasTemplateArgs[i]))
                || ((i < qref->scopeTemplateArgs.size()) && !qref->scopeTemplateArgs[i].empty());
            if (hasScopeArgs) {
                const std::vector<compiler::parse::Type> emptyArgs;
                const std::vector<compiler::parse::Type>& scopeArgs
                    = (i < qref->scopeTemplateArgs.size()) ? qref->scopeTemplateArgs[i] : emptyArgs;
                const std::string instScope
                    = self.instantiateStructTemplate(scopeStr, scopeArgs, self.activeNamespaces_);
                if (!instScope.empty()) {
                    scopeStr = instScope;
                }
            }
        }
        return scopeStr;
    }

    static std::string resolveQualifiedCallName(Sema& self, compiler::parse::CallExpr* call)
    {
        const std::string lookupName = resolveAliasPrefixInActiveStruct(self, call->callee);
        auto* qref                   = dynamic_cast<compiler::parse::QualifiedRefExpr*>(call->calleeExpr);
        if (qref == nullptr) {
            return lookupName;
        }
        std::string scopeStr = buildQualifiedRefScope(self, qref);
        if (!scopeStr.empty()) {
            scopeStr = self.scopeGraph_.canonicalizeNamespace(scopeStr, self.activeNamespaces_);
            if (!detail::isCanonicalTypeName(self, scopeStr)) {
                resolveQualifiedScopeAliasAndBases(self, scopeStr);
            }
            if (!detail::isCanonicalTypeName(self, scopeStr)) {
                resolveQualifiedScopeFromUsings(self, scopeStr);
            }
        }
        if (call->templateArgs.empty() && (qref->hasTemplateArgs || !qref->templateArgs.empty())) {
            call->templateArgs    = qref->templateArgs;
            call->hasTemplateArgs = true;
        }
        return scopeStr.empty() ? qref->name : (scopeStr + "::" + qref->name);
    }

    static bool resolveCallAgainstDecls(const CallCtx& ctx, const std::vector<compiler::parse::FunctionDecl*>& decls,
        bool allowExplicit, CallResolveResult& out)
    {
        out.ambiguous = false;
        out.sawAny    = !decls.empty();
        std::vector<OverloadCandidate> cands;
        for (compiler::parse::FunctionDecl* fn : decls) {
            if (fn == nullptr) {
                continue;
            }
            const bool isVar       = fn->isVariadic;
            const size_t maxParams = fn->params.size();
            if (((ctx.call->args.size() > maxParams) && !isVar)
                || !detail::hasRequiredDefaults(fn, ctx.call->args.size(), 0u)) {
                continue;
            }
            OverloadCandidate c;
            c.decl                    = fn;
            c.isTemplateInstantiation = fn->isTemplateInstantiation;
            c.resolvedKey             = fn->qualifiedName.empty() ? fn->name : fn->qualifiedName;
            const size_t nCheck       = std::min(ctx.call->args.size(), maxParams);
            for (size_t i = 0; i < nCheck; ++i) {
                c.icsList.push_back(ctx.self.buildICS(ctx.call->args[i], ctx.argTypes[i], fn->params[i].richType, true,
                    allowExplicit, c.isTemplateInstantiation));
            }
            if (isVar && (ctx.call->args.size() > maxParams)) {
                detail::appendEllipsisICS(c, ctx.call->args.size(), maxParams);
            }
            cands.push_back(std::move(c));
        }
        const OverloadCandidate* win
            = ctx.self.resolveOverloadCandidates(cands, false, ctx.call->location, out.ambiguous);
        if (win != nullptr) {
            out.winner = *win;
            return true;
        }
        return false;
    }

    static bool tryResolveStructAliasKey(const Sema& self, const std::string& candName, std::string& outKey)
    {
        const decltype((self.aliases_).end()) ait = self.aliases_.find(candName);
        if ((ait != self.aliases_.end()) && (ait->second.base == compiler::parse::BaseTypeKind::Struct)
            && !ait->second.isPointer() && !ait->second.isReference && self.structs_.contains(ait->second.structName)) {
            outKey = ait->second.structName;
            return true;
        }
        return false;
    }

    static bool tryResolveLocalStructAlias(const Sema& self, std::string& structKey)
    {
        // [ISO/IEC 14882:2024 §9.8.2] Resolve function-local type aliases in functional-style casts.
        using bitIter = decltype((self.blockUsings_).rbegin());
        for (bitIter bit = self.blockUsings_.rbegin(); bit != self.blockUsings_.rend(); ++bit) {
            using uitIter = decltype((*bit).rbegin());
            for (uitIter uit = bit->rbegin(); uit != bit->rend(); ++uit) {
                const compiler::parse::UsingDecl* ud = *uit;
                if ((ud != nullptr) && ud->isTypeAlias && (ud->name == structKey)
                    && (ud->aliasTarget.base == compiler::parse::BaseTypeKind::Struct) && !ud->aliasTarget.isPointer()
                    && !ud->aliasTarget.isReference && self.structs_.contains(ud->aliasTarget.structName)) {
                    structKey = ud->aliasTarget.structName;
                    return true;
                }
            }
        }
        return false;
    }

    static std::string buildNsPrefix(const std::vector<std::string>& activeNs, size_t n)
    {
        if (activeNs[n - 1].find("::") != std::string::npos) {
            return activeNs[n - 1] + "::";
        }
        std::string prefix;
        for (size_t i = 0; i < n; ++i) {
            prefix.append(activeNs[i]);
            prefix.append("::");
        }
        return prefix;
    }

    static void tryResolveInjectedClassName(const Sema& self, const std::string& lookupName, std::string& structKey)
    {
        // [ISO/IEC 14882:2024 §13.8.1] Injected-class-name refers to current class specialization.
        if (self.structs_.contains(structKey) || self.activeStruct_.empty()
            || !self.structs_.contains(self.activeStruct_)) {
            return;
        }
        std::string injected = self.activeStruct_;
        const size_t ltPos   = injected.find('<');
        if (ltPos != std::string::npos) {
            injected = injected.substr(0, ltPos);
        }
        const size_t sepPos = injected.rfind("::");
        if (sepPos != std::string::npos) {
            injected = injected.substr(sepPos + 2);
        }
        if (lookupName == injected) {
            structKey = self.activeStruct_;
        }
    }

    static void resolveCtorTemplateKey(
        Sema& self, const compiler::parse::CallExpr* call, const std::string& lookupName, std::string& structKey)
    {
        if (!self.activeStruct_.empty()) {
            const std::string nested = self.activeStruct_ + "::" + structKey;
            if (tryResolveStructAliasKey(self, nested, structKey)) {
                return;
            }
            if (self.structs_.contains(nested)) {
                structKey = nested;
                return;
            }
        }
        if (call->hasTemplateArgs || !call->templateArgs.empty()) {
            std::vector<std::string> searchNs = self.activeNamespaces_;
            if (!self.activeStruct_.empty()
                && (std::find(searchNs.begin(), searchNs.end(), self.activeStruct_) == searchNs.end())) {
                searchNs.push_back(self.activeStruct_);
            }
            const std::string inst = self.instantiateStructTemplate(lookupName, call->templateArgs, searchNs);
            if (!inst.empty()) {
                structKey = inst;
                if (!self.structs_.contains(structKey)) {
                    tryResolveStructAliasKey(self, structKey, structKey);
                }
            }
            return;
        }
        if (self.isClassTemplateName(structKey, self.activeNamespaces_)) {
            const std::string deduced = self.deduceClassTemplateArgs(structKey, call->args, self.activeNamespaces_);
            if (!deduced.empty()) {
                structKey = deduced;
            }
        }
    }

    static void resolveCtorNsAndScopeGraph(Sema& self, std::string& structKey)
    {
        if (!self.structs_.contains(structKey)) {
            std::string sgType;
            if (self.scopeGraph_.resolveTypeName(structKey, self.activeNamespaces_, self.blockUsings_, sgType)) {
                if (self.structs_.contains(sgType)) {
                    structKey = sgType;
                } else {
                    tryResolveStructAliasKey(self, sgType, structKey);
                }
            }
        }
        if (self.structs_.contains(structKey)) {
            return;
        }
        for (size_t n = self.activeNamespaces_.size(); n > 0; --n) {
            const std::string prefix = buildNsPrefix(self.activeNamespaces_, n);
            if (self.structs_.contains(prefix + structKey)) {
                structKey = prefix + structKey;
                return;
            }
            if (tryResolveStructAliasKey(self, prefix + structKey, structKey)) {
                return;
            }
        }
    }

    static std::string resolveCtorStructKey(
        Sema& self, const compiler::parse::CallExpr* call, const std::string& lookupName)
    {
        std::string structKey = lookupName;
        // [ISO/IEC 14882:2024 §11.4.12] Check nested class/alias inside active class before outer namespaces.
        if (!self.activeStruct_.empty() && (call->callee.find("::") == std::string::npos)) {
            const std::string nestedCand = self.activeStruct_ + "::" + call->callee;
            if (self.structs_.contains(nestedCand)) {
                structKey = nestedCand;
            } else {
                tryResolveStructAliasKey(self, nestedCand, structKey);
            }
        }
        tryResolveInjectedClassName(self, lookupName, structKey);
        if (!self.structs_.contains(structKey) && !tryResolveStructAliasKey(self, structKey, structKey)) {
            tryResolveLocalStructAlias(self, structKey);
        }
        if (!self.structs_.contains(structKey)) {
            resolveCtorTemplateKey(self, call, lookupName, structKey);
        }
        resolveCtorNsAndScopeGraph(self, structKey);
        return structKey;
    }

    static bool isStructNameHiddenByFn(const Sema& self, const compiler::parse::CallExpr* call, const std::string& name)
    {
        if (call->hasTemplateArgs || !call->templateArgs.empty()) {
            return false;
        }
        // [ISO/IEC 14882:2024 §6.4.1 / §6.5.5] Non-friend function hides class name of same spelling.
        const decltype((self.overloads_).end()) ovIt = self.overloads_.find(name);
        if (ovIt == self.overloads_.end()) {
            return false;
        }
        for (const FunctionSignature& sig : ovIt->second) {
            if ((sig.decl != nullptr) && !sig.decl->isFriend && !sig.isMemberMethod) {
                return true;
            }
        }
        return false;
    }

    static bool tryFunctionalUserConvOp(
        Sema& self, compiler::parse::CallExpr* call, const compiler::parse::Type& stType)
    {
        // [ISO/IEC 14882:2024 §7.6.1.4 / §11.4.8.3] Functional-style cast via user-defined conversion operator.
        if ((call->args.size() != 1u) || (call->args[0] == nullptr)
            || (call->args[0]->richType.base != compiler::parse::BaseTypeKind::Struct)
            || call->args[0]->richType.isPointer()) {
            return false;
        }
        const ImplicitConversionSequence convIcs
            = self.buildICS(call->args[0], call->args[0]->richType, stType, true, true, false);
        if (!convIcs.isValid() || (convIcs.rank != ConversionRank::UserDefined) || convIcs.isUserConvCtor
            || (convIcs.userConvDecl == nullptr)) {
            return false;
        }
        auto memOwned                       = std::make_unique<compiler::parse::MemberExpr>();
        memOwned->location                  = call->location;
        memOwned->base                      = call->args[0];
        memOwned->memberName                = convIcs.userConvDecl->name;
        memOwned->isArrow                   = false;
        compiler::parse::MemberExpr* memRaw = memOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(memOwned));
        call->callee     = convIcs.userConvDecl->name;
        call->calleeExpr = memRaw;
        call->args.clear();
        call->resolvedDecl   = convIcs.userConvDecl;
        call->resolvedCallee = convIcs.userConvDecl->qualifiedName;
        call->richType       = stType;
        call->inferredType   = stType.toTypeKind();
        return true;
    }

    static bool hasTemplateCtorForKey(const Sema& self, const std::string& ctorKey)
    {
        for (const compiler::parse::TemplateDecl* td : self.templates_) {
            if ((td != nullptr) && (td->templatedFunction != nullptr) && td->templatedFunction->isConstructor
                && (td->qualifiedName == ctorKey)) {
                return true;
            }
        }
        return false;
    }

    static bool collectCtorDecls(Sema& self, const std::string& ctorKey, compiler::parse::CallExpr* call,
        std::vector<compiler::parse::FunctionDecl*>& ctorDecls)
    {
        const decltype((self.overloads_).end()) ovIt = self.overloads_.find(ctorKey);
        if (ovIt != self.overloads_.end()) {
            for (const FunctionSignature& s : ovIt->second) {
                if (s.decl != nullptr) {
                    ctorDecls.push_back(s.decl);
                }
            }
        }
        // [ISO/IEC 14882:2024 §11.4.5] Include constructor templates in overload resolution.
        if (!hasTemplateCtorForKey(self, ctorKey)) {
            return true;
        }
        std::string ctorLookup = ctorKey;
        std::vector<compiler::parse::FunctionDecl*> tmplCtorDecls;
        bool tmplCtorAmbig = false;
        self.resolveFunctionTemplateCall(
            ctorLookup, {}, call->args, tmplCtorDecls, tmplCtorAmbig, call->location, !ctorDecls.empty());
        if (tmplCtorAmbig) {
            return false;
        }
        for (compiler::parse::FunctionDecl* tcd : tmplCtorDecls) {
            if (tcd != nullptr) {
                ctorDecls.push_back(tcd);
            }
        }
        return true;
    }

    static bool finalizeCtorOverloadCall(const CallCtx& ctx, const std::string& ctorKey,
        const compiler::parse::Type& stType, const std::vector<compiler::parse::FunctionDecl*>& ctorDecls)
    {
        CallResolveResult res;
        if (!resolveCallAgainstDecls(ctx, ctorDecls, true, res)) {
            if (res.ambiguous) {
                return false;
            }
            if (tryFunctionalUserConvOp(ctx.self, ctx.call, stType)) {
                return true;
            }
            ctx.self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::ArgumentCountMismatch, ctx.call->location, ctorKey);
            return false;
        }
        if (!ctx.self.applyDefaultArgsAndConversions(ctx.call, res.winner)) {
            return false;
        }
        if ((res.winner.decl != nullptr)
            && !ctx.self.checkMemberAccess(
                res.winner.decl->ownerStruct, res.winner.decl->access, ctx.call->location, ctorKey)) {
            return false;
        }
        ctx.call->resolvedDecl   = res.winner.decl;
        ctx.call->resolvedCallee = ctorKey;
        ctx.call->richType       = stType;
        ctx.call->inferredType   = compiler::parse::TypeKind::Int64;
        return true;
    }
};

namespace detail {

std::string buildNsPrefix(const std::vector<std::string>& activeNs, size_t n)
{
    return SemaAccess<SemaCoreCall5LocalTag>::buildNsPrefix(activeNs, n);
}

bool collectCtorDecls(Sema& self, const std::string& ctorKey, compiler::parse::CallExpr* call,
    std::vector<compiler::parse::FunctionDecl*>& ctorDecls)
{
    return SemaAccess<SemaCoreCall5LocalTag>::collectCtorDecls(self, ctorKey, call, ctorDecls);
}

bool finalizeCtorOverloadCall(const CallCtx& ctx, const std::string& ctorKey, const compiler::parse::Type& stType,
    const std::vector<compiler::parse::FunctionDecl*>& ctorDecls)
{
    return SemaAccess<SemaCoreCall5LocalTag>::finalizeCtorOverloadCall(ctx, ctorKey, stType, ctorDecls);
}

bool isStructNameHiddenByFn(const Sema& self, const compiler::parse::CallExpr* call, const std::string& name)
{
    return SemaAccess<SemaCoreCall5LocalTag>::isStructNameHiddenByFn(self, call, name);
}

bool resolveCallAgainstDecls(const CallCtx& ctx, const std::vector<compiler::parse::FunctionDecl*>& decls,
    bool allowExplicit, CallResolveResult& out)
{
    return SemaAccess<SemaCoreCall5LocalTag>::resolveCallAgainstDecls(ctx, decls, allowExplicit, out);
}

std::string resolveCtorStructKey(Sema& self, const compiler::parse::CallExpr* call, const std::string& lookupName)
{
    return SemaAccess<SemaCoreCall5LocalTag>::resolveCtorStructKey(self, call, lookupName);
}

std::string resolveQualifiedCallName(Sema& self, compiler::parse::CallExpr* call)
{
    return SemaAccess<SemaCoreCall5LocalTag>::resolveQualifiedCallName(self, call);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
