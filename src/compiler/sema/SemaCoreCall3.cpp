/**
 * @file SemaCoreCall3.cpp
 * @brief Call expression resolution and overload helpers for expression analysis (part 3 of 6).
 */
#include "SemaCoreCallInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreCall3LocalTag { };

template <> struct SemaAccess<SemaCoreCall3LocalTag> {
    using CallCtx           = detail::CallCtx;
    using MemberSearchState = detail::MemberSearchState;
    using FunctionSignature = Sema::FunctionSignature;

    static void enqueueStructBases(
        const Sema& self, const std::string& cur, std::queue<std::string>& q, std::unordered_set<std::string>& visited)
    {
        const decltype((self.structs_).end()) sit = self.structs_.find(cur);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return;
        }
        if (!sit->second->baseStructName.empty() && visited.insert(sit->second->baseStructName).second) {
            q.push(sit->second->baseStructName);
        }
        for (const compiler::parse::BaseClassSpec& bs : sit->second->bases) {
            if (!bs.baseName.empty() && visited.insert(bs.baseName).second) {
                q.push(bs.baseName);
            }
        }
    }

    static std::string findStaticSiblingOwner(const Sema& self, const std::string& callee)
    {
        std::queue<std::string> baseQueue;
        std::unordered_set<std::string> visitedBases;
        baseQueue.push(self.activeStruct_);
        visitedBases.insert(self.activeStruct_);
        while (!baseQueue.empty()) {
            const std::string cur = std::move(baseQueue.front());
            baseQueue.pop();
            const decltype((self.overloads_).end()) ovIt = self.overloads_.find(cur + "::" + callee);
            if (ovIt != self.overloads_.end()) {
                for (const FunctionSignature& sig : ovIt->second) {
                    if ((sig.decl != nullptr) && sig.decl->isStatic && !sig.decl->isFriend) {
                        return cur;
                    }
                }
            }
            enqueueStructBases(self, cur, baseQueue, visitedBases);
        }
        return {};
    }

    static bool isShadowedByBlockUsing(const Sema& self, const std::string& name)
    {
        // [ISO/IEC 14882:2024 §6.5.3] Block-local using-declaration hides enclosing class member names.
        for (const std::vector<const compiler::parse::UsingDecl*>& frame : self.blockUsings_) {
            for (const compiler::parse::UsingDecl* ud : frame) {
                if ((ud != nullptr) && !ud->isDirective && !ud->isNamespaceAlias && (ud->name == name)) {
                    return true;
                }
            }
        }
        return false;
    }

    static bool isNonStaticMethodDecl(const compiler::parse::FunctionDecl* fn)
    {
        return (fn != nullptr) && fn->isMemberMethod && !fn->isStatic && !fn->isConstructor;
    }

    static bool hasDirectNonStaticMethod(const Sema& self, const std::string& owner, const std::string& callee)
    {
        const decltype((self.overloads_).end()) ovIt = self.overloads_.find(owner + "::" + callee);
        if (ovIt != self.overloads_.end()) {
            for (const FunctionSignature& sig : ovIt->second) {
                if (isNonStaticMethodDecl(sig.decl)) {
                    return true;
                }
            }
        }
        for (const compiler::parse::TemplateDecl* td : self.templates_) {
            if ((td != nullptr) && isNonStaticMethodDecl(td->templatedFunction)
                && (td->templatedFunction->ownerStruct == owner) && (td->name == callee)) {
                return true;
            }
        }
        return false;
    }

    static bool hasNonStaticMethodInHierarchy(const Sema& self, const std::string& callee, const std::string& owner)
    {
        std::queue<std::string> baseQueue;
        std::unordered_set<std::string> visitedBases;
        baseQueue.push(owner);
        visitedBases.insert(owner);
        while (!baseQueue.empty()) {
            const std::string cur = std::move(baseQueue.front());
            baseQueue.pop();
            if (hasDirectNonStaticMethod(self, cur, callee)) {
                return true;
            }
            enqueueStructBases(self, cur, baseQueue, visitedBases);
        }
        return false;
    }

    static void attachImplicitMemberCallee(Sema& self, compiler::parse::CallExpr* call, bool useEnclosingThis)
    {
        compiler::parse::Expr* baseRaw = nullptr;
        if (useEnclosingThis) {
            auto refOwned      = std::make_unique<compiler::parse::DeclRefExpr>();
            refOwned->location = call->location;
            refOwned->name     = "__enclosing_this";
            baseRaw            = refOwned.get();
            self.tu_->synthesizedNodes.push_back(std::move(refOwned));
        } else {
            auto thisOwned      = std::make_unique<compiler::parse::ThisExpr>();
            thisOwned->location = call->location;
            baseRaw             = thisOwned.get();
            self.tu_->synthesizedNodes.push_back(std::move(thisOwned));
        }
        auto memOwned                       = std::make_unique<compiler::parse::MemberExpr>();
        memOwned->location                  = call->location;
        memOwned->base                      = baseRaw;
        memOwned->memberName                = call->callee;
        memOwned->isArrow                   = true;
        compiler::parse::MemberExpr* memRaw = memOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(memOwned));
        call->calleeExpr = memRaw;
    }

    static bool tryRewriteEnclosingLambdaThis(Sema& self, compiler::parse::CallExpr* call)
    {
        if (!self.activeStruct_.starts_with("__lambda_")) {
            return false;
        }
        // [ISO/IEC 14882:2024 §7.5.5.2, §6.5.2] Search the captured object and its bases.
        // @satisfies REQ-CPP23-7.2-01-L11
        compiler::parse::Type encThisT {};
        if (!self.lookupVar("__enclosing_this", encThisT) || !encThisT.isPointer()
            || (encThisT.base != compiler::parse::BaseTypeKind::Struct)
            || (!self.overloads_.contains(encThisT.structName + "::" + call->callee)
                && !hasNonStaticMethodInHierarchy(self, call->callee, encThisT.structName))) {
            return false;
        }
        attachImplicitMemberCallee(self, call, true);
        return true;
    }

    static void rewriteImplicitMemberCall(Sema& self, compiler::parse::CallExpr* call)
    {
        if (!detail::isEligibleUnqualifiedMethodCall(self, call)) {
            return;
        }
        compiler::parse::Type localShadowT {};
        // [ISO/IEC 14882:2024 §11.4.3.2] Rewrite unqualified static sibling calls inside methods to Class::name(...).
        if (!self.activeFuncDecl_->isFriend && !self.lookupVar(call->callee, localShadowT)) {
            const std::string owner = findStaticSiblingOwner(self, call->callee);
            if (!owner.empty()) {
                call->callee     = owner + "::" + call->callee;
                call->calleeExpr = nullptr;
                return;
            }
        }
        // [ISO/IEC 14882:2024 §11.4.3.2] Rewrite unqualified non-static member calls inside methods to this->name(...).
        if (!self.activeFuncDecl_->isMemberMethod || self.activeFuncDecl_->isStatic
            || self.lookupVar(call->callee, localShadowT) || isShadowedByBlockUsing(self, call->callee)) {
            return;
        }
        if (hasNonStaticMethodInHierarchy(self, call->callee, self.activeStruct_)) {
            attachImplicitMemberCallee(self, call, false);
            return;
        }
        tryRewriteEnclosingLambdaThis(self, call);
    }

    static compiler::parse::FunctionDecl* lookupArrowOperator(Sema& self, const compiler::parse::Type& objT,
        const compiler::parse::CallExpr* call, compiler::parse::Type& outRet, bool& outAmbiguous)
    {
        const bool isConstObj = objT.isConst || objT.isPointeeConst;
        const FunctionSignature* arrowSig
            = self.resolveOverload(objT.structName + "::operator->", {}, isConstObj, call->location, outAmbiguous);
        if (outAmbiguous) {
            return nullptr;
        }
        if ((arrowSig != nullptr) && (arrowSig->decl != nullptr)) {
            outRet = arrowSig->returnType;
            return arrowSig->decl;
        }
        std::vector<compiler::parse::FunctionDecl*> tmplDecls;
        bool tmplAmbig      = false;
        std::string tmplKey = objT.structName + "::operator->";

        const size_t savedDiags = self.diagnostics_.snapshot();
        const bool okTmpl
            = self.resolveFunctionTemplateCall(tmplKey, {}, {}, tmplDecls, tmplAmbig, call->location, true);
        self.diagnostics_.restore(savedDiags);
        if (okTmpl && !tmplDecls.empty() && (tmplDecls[0] != nullptr)) {
            outRet = tmplDecls[0]->returnRichType;
            return tmplDecls[0];
        }
        return nullptr;
    }

    static void synthesizeArrowCall(Sema& self, compiler::parse::CallExpr* call, compiler::parse::MemberExpr* mem,
        compiler::parse::FunctionDecl* arrowDecl, const compiler::parse::Type& arrowRet)
    {
        auto interMem                            = std::make_unique<compiler::parse::MemberExpr>();
        interMem->location                       = mem->location;
        interMem->base                           = mem->base;
        interMem->memberName                     = "operator->";
        interMem->isArrow                        = false;
        compiler::parse::MemberExpr* interMemRaw = interMem.get();
        self.tu_->synthesizedNodes.push_back(std::move(interMem));

        auto interCall            = std::make_unique<compiler::parse::CallExpr>();
        interCall->location       = call->location;
        interCall->callee         = "operator->";
        interCall->calleeExpr     = interMemRaw;
        interCall->resolvedDecl   = arrowDecl;
        interCall->resolvedCallee = arrowDecl->qualifiedName;
        interCall->richType       = arrowRet;
        interCall->inferredType   = arrowRet.toTypeKind();
        interCall->isLValue       = arrowRet.isReference && !arrowRet.isRvalueRef;
        mem->base                 = interCall.get();
        self.tu_->synthesizedNodes.push_back(std::move(interCall));
    }

    static bool drillArrowOperators(
        Sema& self, compiler::parse::CallExpr* call, compiler::parse::MemberExpr* mem, compiler::parse::Type& objT)
    {
        // [ISO/IEC 14882:2024 §12.4.5] Iteratively drill through class-returning operator->() with bounded hops.
        int arrowHops               = 0;
        constexpr int kMaxArrowHops = 64;
        while (
            !objT.isPointer() && (objT.base == compiler::parse::BaseTypeKind::Struct) && (arrowHops < kMaxArrowHops)) {
            bool arrowAmbiguous = false;
            compiler::parse::Type arrowRet {};
            compiler::parse::FunctionDecl* arrowDecl = lookupArrowOperator(self, objT, call, arrowRet, arrowAmbiguous);
            if (arrowAmbiguous) {
                return false;
            }
            if (arrowDecl == nullptr) {
                break;
            }
            compiler::parse::Type effRet = arrowRet;
            effRet.isReference           = false;
            effRet.isRvalueRef           = false;
            if (effRet.isPointer()) {
                if (effRet.isArray() || effRet.isUnboundedArray) {
                    self.diagnostics_.emitError(
                        compiler::diag::DiagnosticId::TypeMismatch, mem->location, mem->memberName);
                    return false;
                }
                mem->resolvedDecl = arrowDecl;
                objT              = effRet;
                break;
            }
            if (effRet.base != compiler::parse::BaseTypeKind::Struct) {
                break;
            }
            synthesizeArrowCall(self, call, mem, arrowDecl, arrowRet);
            objT = effRet;
            ++arrowHops;
        }
        if (!objT.isPointer()) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, call->location, mem->memberName);
            return false;
        }
        // [ISO/IEC 14882:2024 §7.6.1.5] Dereferencing T* const transfers pointee cv-qualifiers to receiver.
        // @satisfies REQ-CPP23-9.4-01-L02
        --objT.pointerDepth;
        if (objT.pointerDepth == 0u) {
            objT.isConst           = objT.isPointeeConst;
            objT.isVolatile        = objT.isPointeeVolatile;
            objT.isPointeeConst    = false;
            objT.isPointeeVolatile = false;
        }
        return true;
    }

    static bool handleExplicitDtorCall(Sema& self, compiler::parse::CallExpr* call,
        const compiler::parse::MemberExpr* mem, const compiler::parse::Type& objT)
    {
        if (objT.base != compiler::parse::BaseTypeKind::Struct) {
            // [ISO/IEC 14882:2024 §7.6.1.1] Pseudo-destructor call on a scalar type is a no-op returning void.
            call->resolvedCallee = "__pseudo_dtor";
        } else {
            // [ISO/IEC 14882:2024 §11.4.7] Explicit destructor call resolves to user destructor or trivial no-op.
            const decltype((self.structs_).end()) sdIt = self.structs_.find(objT.structName);
            if ((sdIt != self.structs_.end()) && (sdIt->second != nullptr) && (sdIt->second->destructor != nullptr)) {
                if (sdIt->second->destructor->isDeleted) {
                    self.diagnostics_.emitError(
                        compiler::diag::DiagnosticId::DeletedFunctionCall, call->location, mem->memberName);
                    return false;
                }
                if (!self.checkMemberAccess(sdIt->second->qualifiedName, sdIt->second->destructor->access,
                        call->location, mem->memberName)) {
                    return false;
                }
                call->resolvedDecl   = sdIt->second->destructor;
                call->resolvedCallee = sdIt->second->destructor->qualifiedName;
            } else {
                call->resolvedCallee = "__pseudo_dtor";
            }
        }
        detail::setVoidResult(call, call->resolvedCallee);
        call->isLValue = false;
        return true;
    }

    static std::string joinScopes(const std::vector<std::string>& scopes)
    {
        std::string out;
        for (size_t i = 0; i < scopes.size(); ++i) {
            if (i > 0u) {
                out.append("::");
            }
            out.append(scopes[i]);
        }
        return out;
    }

    static std::string resolveMemberUsingBase(
        Sema& self, const std::string& curStruct, const compiler::parse::UsingDecl* mud, bool allowCurStructPrefix)
    {
        const std::string rawBase = joinScopes(mud->scopes);
        std::string sgBase;
        if (self.scopeGraph_.resolveTypeName(rawBase, mud->enclosingNamespaces, {}, sgBase)
            && self.structs_.contains(sgBase)) {
            return self.structs_.at(sgBase)->qualifiedName;
        }
        if (allowCurStructPrefix) {
            const size_t pos = curStruct.rfind("::");
            if ((pos != std::string::npos) && self.structs_.contains(curStruct.substr(0, pos + 2) + rawBase)) {
                return self.structs_.at(curStruct.substr(0, pos + 2) + rawBase)->qualifiedName;
            }
        }
        const decltype((self.structs_).end()) rbit = self.structs_.find(rawBase);
        if ((rbit != self.structs_.end()) && (rbit->second != nullptr)) {
            return rbit->second->qualifiedName;
        }
        return {};
    }

    static void appendSingleMemberSig(
        const CallCtx& ctx, const std::string& sym, const FunctionSignature& sig, std::vector<OverloadCandidate>& out)
    {
        const bool hasDecl     = (sig.decl != nullptr);
        const bool isExp       = hasDecl && !sig.decl->params.empty() && sig.decl->params[0].isExplicitObject;
        const size_t off       = isExp ? 1u : 0u;
        const bool isVar       = hasDecl && sig.decl->isVariadic;
        const size_t maxParams = sig.paramTypes.size() - off;
        if (((ctx.call->args.size() > maxParams) && !isVar)
            || !detail::hasRequiredDefaults(sig.decl, ctx.call->args.size(), off)) {
            return;
        }
        OverloadCandidate c;
        c.decl                    = sig.decl;
        c.isMemberMethod          = sig.isMemberMethod;
        c.isConstMethod           = sig.isConstMethod;
        c.isTemplateInstantiation = (sig.decl != nullptr) && sig.decl->isTemplateInstantiation;
        c.resolvedKey             = sym;
        const size_t nCheck       = std::min(ctx.call->args.size(), maxParams);
        for (size_t i = 0; i < nCheck; ++i) {
            c.icsList.push_back(ctx.self.buildICS(
                ctx.call->args[i], ctx.argTypes[i], sig.paramTypes[i + off], true, false, c.isTemplateInstantiation));
        }
        if (isVar && (ctx.call->args.size() > maxParams)) {
            detail::appendEllipsisICS(c, ctx.call->args.size(), maxParams);
        }
        out.push_back(std::move(c));
    }

    static void appendMemberOverloadsFromKey(const CallCtx& ctx, const std::string& sym,
        std::vector<OverloadCandidate>& memCands, std::unordered_set<std::string>& visitedKeys, bool& sawCandidateName)
    {
        if (!visitedKeys.insert(sym).second) {
            return;
        }
        const decltype((ctx.self.overloads_).end()) ovIt = ctx.self.overloads_.find(sym);
        if (ovIt == ctx.self.overloads_.end()) {
            return;
        }
        sawCandidateName = true;
        for (const FunctionSignature& sig : ovIt->second) {
            appendSingleMemberSig(ctx, sym, sig, memCands);
        }
    }

    static void appendMemberUsingFromBase(const CallCtx& ctx, std::string walkBase, MemberSearchState& ms,
        std::vector<OverloadCandidate>& memCands, std::unordered_set<std::string>& visitedKeys)
    {
        int baseDepth = 0;
        while (!walkBase.empty() && (baseDepth < 64)) {
            ++baseDepth;
            const std::string baseSym = walkBase + "::" + ms.mem->memberName;
            if (ctx.self.overloads_.contains(baseSym)) {
                appendMemberOverloadsFromKey(ctx, baseSym, memCands, visitedKeys, ms.sawCandidateName);
                return;
            }
            const decltype((ctx.self.structs_).end()) bsit = ctx.self.structs_.find(walkBase);
            if ((bsit == ctx.self.structs_.end()) || (bsit->second == nullptr)) {
                return;
            }
            walkBase = bsit->second->baseStructName;
        }
    }

    static void appendMemberUsingOverloads(const CallCtx& ctx, const std::string& curStruct, MemberSearchState& ms,
        std::vector<OverloadCandidate>& memCands, std::unordered_set<std::string>& visitedKeys)
    {
        // [ISO/IEC 14882:2024 §9.9] Include base class overloads imported via member using-declarations.
        const decltype((ctx.self.structs_).end()) sitCur = ctx.self.structs_.find(curStruct);
        if ((sitCur == ctx.self.structs_.end()) || (sitCur->second == nullptr)) {
            return;
        }
        for (const compiler::parse::UsingDecl* mud : sitCur->second->memberUsings) {
            if ((mud == nullptr) || mud->isDirective || (mud->name != ms.mem->memberName) || mud->scopes.empty()) {
                continue;
            }
            const std::string walkBase = resolveMemberUsingBase(ctx.self, curStruct, mud, true);
            appendMemberUsingFromBase(ctx, walkBase, ms, memCands, visitedKeys);
        }
    }

    static bool hasRegularMemberTemplate(const Sema& self, const std::string& candSym)
    {
        for (const compiler::parse::TemplateDecl* td : self.templates_) {
            if ((td != nullptr) && (td->templatedFunction != nullptr) && (td->qualifiedName == candSym)
                && (td->templatedFunction->params.empty() || !td->templatedFunction->params[0].isExplicitObject)) {
                return true;
            }
        }
        return false;
    }

    static void appendSingleMemberTemplateFn(
        const CallCtx& ctx, compiler::parse::FunctionDecl* instFn, std::vector<OverloadCandidate>& memCands)
    {
        if (instFn == nullptr) {
            return;
        }
        const size_t offset    = !instFn->params.empty() && instFn->params.front().isExplicitObject ? 1u : 0u;
        const bool isVar       = instFn->isVariadic;
        const size_t maxParams = instFn->params.size() - offset;
        if (((ctx.call->args.size() > maxParams) && !isVar)
            || !detail::hasRequiredDefaults(instFn, ctx.call->args.size(), offset)) {
            return;
        }
        OverloadCandidate c;
        c.decl                    = instFn;
        c.isMemberMethod          = instFn->isMemberMethod;
        c.isConstMethod           = instFn->isConstMethod;
        c.isTemplateInstantiation = true;
        c.resolvedKey             = instFn->qualifiedName;
        const size_t nCheck       = std::min(ctx.call->args.size(), maxParams);
        for (size_t i = 0; i < nCheck; ++i) {
            c.icsList.push_back(ctx.self.buildICS(
                ctx.call->args[i], ctx.argTypes[i], instFn->params[i + offset].richType, true, false, true));
        }
        if (isVar && (ctx.call->args.size() > maxParams)) {
            detail::appendEllipsisICS(c, ctx.call->args.size(), maxParams);
        }
        memCands.push_back(std::move(c));
    }
};

namespace detail {

void appendMemberOverloadsFromKey(const CallCtx& ctx, const std::string& sym, std::vector<OverloadCandidate>& memCands,
    std::unordered_set<std::string>& visitedKeys, bool& sawCandidateName)
{
    SemaAccess<SemaCoreCall3LocalTag>::appendMemberOverloadsFromKey(ctx, sym, memCands, visitedKeys, sawCandidateName);
}

void appendMemberUsingOverloads(const CallCtx& ctx, const std::string& curStruct, MemberSearchState& ms,
    std::vector<OverloadCandidate>& memCands, std::unordered_set<std::string>& visitedKeys)
{
    SemaAccess<SemaCoreCall3LocalTag>::appendMemberUsingOverloads(ctx, curStruct, ms, memCands, visitedKeys);
}

void appendSingleMemberTemplateFn(
    const CallCtx& ctx, compiler::parse::FunctionDecl* instFn, std::vector<OverloadCandidate>& memCands)
{
    SemaAccess<SemaCoreCall3LocalTag>::appendSingleMemberTemplateFn(ctx, instFn, memCands);
}

bool drillArrowOperators(
    Sema& self, compiler::parse::CallExpr* call, compiler::parse::MemberExpr* mem, compiler::parse::Type& objT)
{
    return SemaAccess<SemaCoreCall3LocalTag>::drillArrowOperators(self, call, mem, objT);
}

bool handleExplicitDtorCall(Sema& self, compiler::parse::CallExpr* call, const compiler::parse::MemberExpr* mem,
    const compiler::parse::Type& objT)
{
    return SemaAccess<SemaCoreCall3LocalTag>::handleExplicitDtorCall(self, call, mem, objT);
}

bool hasRegularMemberTemplate(const Sema& self, const std::string& candSym)
{
    return SemaAccess<SemaCoreCall3LocalTag>::hasRegularMemberTemplate(self, candSym);
}

std::string joinScopes(const std::vector<std::string>& scopes)
{
    return SemaAccess<SemaCoreCall3LocalTag>::joinScopes(scopes);
}

std::string resolveMemberUsingBase(
    Sema& self, const std::string& curStruct, const compiler::parse::UsingDecl* mud, bool allowCurStructPrefix)
{
    return SemaAccess<SemaCoreCall3LocalTag>::resolveMemberUsingBase(self, curStruct, mud, allowCurStructPrefix);
}

void rewriteImplicitMemberCall(Sema& self, compiler::parse::CallExpr* call)
{
    SemaAccess<SemaCoreCall3LocalTag>::rewriteImplicitMemberCall(self, call);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
