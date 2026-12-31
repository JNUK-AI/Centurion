/**
 * @file SemaCoreCall4.cpp
 * @brief Call expression resolution and overload helpers for expression analysis (part 4 of 6).
 */
#include "SemaCoreCallInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreCall4LocalTag { };

template <> struct SemaAccess<SemaCoreCall4LocalTag> {
    using CallCtx           = detail::CallCtx;
    using MemberSearchState = detail::MemberSearchState;

    static void copyMemberTemplateArgs(const CallCtx& ctx, const compiler::parse::MemberExpr* mem)
    {
        if (!ctx.call->templateArgs.empty() || (!mem->hasTemplateArgs && mem->templateArgs.empty())) {
            return;
        }
        ctx.call->templateArgs    = mem->templateArgs;
        ctx.call->hasTemplateArgs = true;
        for (compiler::parse::Type& ta : ctx.call->templateArgs) {
            if ((ta.base != compiler::parse::BaseTypeKind::TemplateParam) || (ta.nonTypeExpr != nullptr)) {
                ta = ctx.self.resolveType(ta, ctx.self.activeNamespaces_);
            }
        }
    }

    /** @brief Deduce explicit object templates beside ordinary member candidates.
     * @satisfies REQ-CPP23-11-02-L04
     */
    static bool appendObjectTemplateCandidates(const CallCtx& ctx, const std::string& key, const MemberSearchState& ms,
        std::vector<OverloadCandidate>& candidates)
    {
        if (ms.mem->isArrow) {
            return true;
        }
        const bool hasExplicit = std::any_of(
            ctx.self.templates_.begin(), ctx.self.templates_.end(), [&](const compiler::parse::TemplateDecl* td) {
                return (td->qualifiedName == key) && (td->templatedFunction != nullptr)
                    && !td->templatedFunction->params.empty() && td->templatedFunction->params.front().isExplicitObject;
            });
        if (!hasExplicit) {
            return true;
        }
        std::vector<compiler::parse::Expr*> args { ms.mem->base };
        args.insert(args.end(), ctx.call->args.begin(), ctx.call->args.end());
        std::vector<compiler::parse::FunctionDecl*> decls;
        std::string lookup = key;
        bool ambiguous     = false;
        ctx.self.resolveFunctionTemplateCall(
            lookup, ctx.call->templateArgs, args, decls, ambiguous, ctx.call->location, true);
        for (compiler::parse::FunctionDecl* fn : decls) {
            if (!fn->params.empty() && fn->params.front().isExplicitObject) {
                detail::appendSingleMemberTemplateFn(ctx, fn, candidates);
            }
        }
        return !ambiguous;
    }

    static bool appendMemberTemplateCands(
        const CallCtx& ctx, const std::string& candSym, MemberSearchState& ms, std::vector<OverloadCandidate>& memCands)
    {
        // [ISO/IEC 14882:2024 §13.10.3] Include regular member function templates in overload resolution.
        if (!detail::hasRegularMemberTemplate(ctx.self, candSym)) {
            return true;
        }
        ms.sawCandidateName = true;
        copyMemberTemplateArgs(ctx, ms.mem);
        std::string tmplLookup = candSym;
        std::vector<compiler::parse::FunctionDecl*> instDecls;
        bool tmplAmbig = false;
        ctx.self.resolveFunctionTemplateCall(tmplLookup, ctx.call->templateArgs, ctx.call->args, instDecls, tmplAmbig,
            ctx.call->location, !memCands.empty());
        if (tmplAmbig) {
            return false;
        }
        for (compiler::parse::FunctionDecl* instFn : instDecls) {
            if (instFn->params.empty() || !instFn->params.front().isExplicitObject) {
                detail::appendSingleMemberTemplateFn(ctx, instFn, memCands);
            }
        }
        return appendObjectTemplateCandidates(ctx, candSym, ms, memCands);
    }

    static bool tryExplicitObjectMemberTemplate(const CallCtx& ctx, const std::string& candSym, MemberSearchState& ms)
    {
        for (compiler::parse::TemplateDecl* td : ctx.self.templates_) {
            if ((td->templatedFunction != nullptr) && (td->qualifiedName == candSym)
                && !td->templatedFunction->params.empty() && td->templatedFunction->params[0].isExplicitObject) {
                const std::string instSym
                    = ctx.self.instantiateMemberTemplate(td, ctx.call->templateArgs, ms.objT.structName, ms.isConstRec);
                if (!instSym.empty()) {
                    const decltype((ctx.self.functions_).end()) fit = ctx.self.functions_.find(instSym);
                    if ((fit != ctx.self.functions_.end()) && (fit->second.decl != nullptr)) {
                        ms.resolvedMethodSym       = instSym;
                        ms.matchedDecl             = fit->second.decl;
                        ms.winningCand.decl        = ms.matchedDecl;
                        ms.winningCand.resolvedKey = instSym;
                        return true;
                    }
                }
                break;
            }
        }
        return false;
    }

    static bool tryCallableFnPtrField(
        const CallCtx& ctx, compiler::parse::MemberExpr* mem, const compiler::parse::StructField& fld, bool& handled)
    {
        if (!fld.type.isPointer() || !fld.type.canonicalType.isValid() || (ctx.self.tu_ == nullptr)
            || (ctx.self.tu_->typeSystem == nullptr)) {
            return false;
        }
        const compiler::parse::TypeSystem& ts    = *ctx.self.tu_->typeSystem;
        const compiler::parse::TypeNode& ptrNode = ts.nodeOf(fld.type.canonicalType.id);
        if ((ptrNode.kind != compiler::parse::TypeNodeKind::Pointer) || !ptrNode.pointee.isValid()) {
            return false;
        }
        const compiler::parse::TypeNode& fnNode = ts.nodeOf(ptrNode.pointee.id);
        if (fnNode.kind != compiler::parse::TypeNodeKind::Function) {
            return false;
        }
        handled                                 = true;
        const compiler::parse::QualType fnRetQt = fnNode.returnType;
        if (!ctx.self.analyzeExpr(mem)) {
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

    static bool tryCallableDataMember(
        const CallCtx& ctx, compiler::parse::MemberExpr* mem, const compiler::parse::Type& objT, bool& handled)
    {
        handled = false;
        if (objT.structName.empty()) {
            return false;
        }
        const decltype((ctx.self.structs_).end()) sitObj = ctx.self.structs_.find(objT.structName);
        if ((sitObj == ctx.self.structs_.end()) || (sitObj->second == nullptr)) {
            return false;
        }
        for (const compiler::parse::StructField& fld : sitObj->second->fields) {
            if (fld.name != mem->memberName) {
                continue;
            }
            if ((fld.type.base == compiler::parse::BaseTypeKind::Struct) && !fld.type.isPointer()) {
                if (ctx.self.overloads_.contains(fld.type.structName + "::operator()")) {
                    auto origMem                         = std::make_unique<compiler::parse::MemberExpr>(*mem);
                    compiler::parse::MemberExpr* origRaw = origMem.get();
                    ctx.self.tu_->synthesizedNodes.push_back(std::move(origMem));
                    mem->base        = origRaw;
                    mem->memberName  = "operator()";
                    mem->isArrow     = false;
                    ctx.call->callee = "operator()";
                    handled          = true;
                    return ctx.self.analyzeExpr(ctx.call);
                }
                break;
            }
            const bool fnOk = tryCallableFnPtrField(ctx, mem, fld, handled);
            if (handled) {
                return fnOk;
            }
        }
        return false;
    }

    // [ISO/IEC 14882:2024 §7.5.5.2, §11.8.5] Limit protected access to the captured receiver.
    // @satisfies REQ-CPP23-7.2-01-L12
    static bool hasCapturedProtectedAccess(const CallCtx& ctx, const MemberSearchState& ms, const std::string& owner)
    {
        const auto* receiver = dynamic_cast<const compiler::parse::DeclRefExpr*>(ms.mem->base);
        return ctx.self.activeStruct_.starts_with("__lambda_") && (receiver != nullptr)
            && (receiver->name == "__enclosing_this") && ctx.self.isDerivedFrom(ms.objT.structName, owner);
    }

    static bool checkMemberCallAccess(const CallCtx& ctx, const MemberSearchState& ms)
    {
        std::string accessOwner                          = ms.matchedDecl->ownerStruct;
        compiler::parse::AccessSpecifier effectiveAccess = ms.matchedDecl->access;
        // [ISO/IEC 14882:2024 §9.9] A member using-declaration re-declares the base member with its own access.
        if (ms.matchedDecl->ownerStruct != ms.objT.structName) {
            const decltype((ctx.self.structs_).end()) sitObj = ctx.self.structs_.find(ms.objT.structName);
            if ((sitObj != ctx.self.structs_.end()) && (sitObj->second != nullptr)) {
                for (const compiler::parse::UsingDecl* mud : sitObj->second->memberUsings) {
                    if ((mud == nullptr) || mud->isDirective || (mud->name != ms.mem->memberName)
                        || mud->scopes.empty()) {
                        continue;
                    }
                    const std::string targetBase
                        = detail::resolveMemberUsingBase(ctx.self, ms.objT.structName, mud, false);
                    if (!targetBase.empty()
                        && ((targetBase == ms.matchedDecl->ownerStruct)
                            || ctx.self.isDerivedFrom(targetBase, ms.matchedDecl->ownerStruct))) {
                        accessOwner     = ms.objT.structName;
                        effectiveAccess = mud->access;
                        break;
                    }
                }
            }
        }
        if ((effectiveAccess == compiler::parse::AccessSpecifier::Protected)
            && hasCapturedProtectedAccess(ctx, ms, accessOwner)) {
            return true;
        }
        return ctx.self.checkMemberAccess(accessOwner, effectiveAccess, ctx.call->location, ms.resolvedMethodSym);
    }

    static void determineMemberSearchStart(Sema& self, const compiler::parse::Type& objT, const std::string& memberName,
        std::string& outStruct, std::string& outMember)
    {
        // [ISO/IEC 14882:2024 §11.7.3] Handle qualified member calls such as xp->Base::f().
        outStruct         = objT.structName;
        outMember         = memberName;
        const size_t qSep = memberName.rfind("::");
        if (qSep == std::string::npos) {
            return;
        }
        const std::string qualPrefix = memberName.substr(0u, qSep);
        const std::string leafMember = memberName.substr(qSep + 2u);
        std::string resolvedQual     = qualPrefix;
        compiler::parse::Type qType;
        qType.base       = compiler::parse::BaseTypeKind::Struct;
        qType.structName = qualPrefix;
        qType            = self.resolveType(qType, self.activeNamespaces_);
        if (!qType.structName.empty() && self.structs_.contains(qType.structName)) {
            resolvedQual = qType.structName;
        }
        if ((resolvedQual == objT.structName) || self.isDerivedFrom(objT.structName, resolvedQual)) {
            outStruct = resolvedQual;
            outMember = leafMember;
        }
    }

    static void updateRefQualViability(OverloadCandidate& c, bool isRValueRec)
    {
        if (c.decl == nullptr) {
            return;
        }
        // [over.match.funcs] Use the explicit parameter type for cv and reference binding.
        if (!c.decl->params.empty() && c.decl->params.front().isExplicitObject) {
            const compiler::parse::Type& type = c.decl->params.front().richType;
            c.isConstMethod                   = !type.isReference || type.isPointeeConst || type.isConst;
            if (type.isReference && (isRValueRec != type.isRvalueRef) && (!isRValueRec || !c.isConstMethod)) {
                c.viable = false;
            }
            return;
        }
        if ((c.decl->refQualifier == compiler::parse::RefQualifier::LValue) && isRValueRec && !c.isConstMethod) {
            c.viable = false;
        } else if ((c.decl->refQualifier == compiler::parse::RefQualifier::RValue) && !isRValueRec) {
            c.viable = false;
        } else {
            // No action required for remaining cases.
        }
    }

    static void filterRefQualifiers(const MemberSearchState& ms, std::vector<OverloadCandidate>& memCands)
    {
        // [ISO/IEC 14882:2024 §12.2.2.2] Enforce member function ref-qualifiers (& / &&) on receiver value category.
        const bool isRValueRec = !ms.mem->isArrow && !ms.mem->base->isLValue;
        for (size_t i = 0; i < memCands.size(); ++i) {
            updateRefQualViability(memCands[i], isRValueRec);
        }
    }

    static bool searchMemberInStruct(
        const CallCtx& ctx, const std::string& curStruct, const std::string& searchMemberName, MemberSearchState& ms)
    {
        ms.fatalError             = false;
        const std::string candSym = curStruct + "::" + searchMemberName;
        std::vector<OverloadCandidate> memCands;
        std::unordered_set<std::string> visitedKeys;
        detail::appendMemberOverloadsFromKey(ctx, candSym, memCands, visitedKeys, ms.sawCandidateName);
        detail::appendMemberUsingOverloads(ctx, curStruct, ms, memCands, visitedKeys);
        if (!appendMemberTemplateCands(ctx, candSym, ms, memCands)) {
            ms.fatalError = true;
            return false;
        }
        if (!memCands.empty()) {
            filterRefQualifiers(ms, memCands);
            bool ambiguous = false;
            const OverloadCandidate* win
                = ctx.self.resolveOverloadCandidates(memCands, ms.isConstRec, ctx.call->location, ambiguous);
            if (ambiguous) {
                ms.fatalError = true;
                return false;
            }
            if ((win != nullptr) && (win->decl != nullptr)) {
                ms.winningCand       = *win;
                ms.matchedDecl       = win->decl;
                ms.resolvedMethodSym = win->resolvedKey;
                return true;
            }
        }
        return tryExplicitObjectMemberTemplate(ctx, candSym, ms);
    }

    static bool handleTypeInfoNameCall(const CallCtx& ctx)
    {
        if (!ctx.call->args.empty()) {
            ctx.self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::ArgumentCountMismatch, ctx.call->location, "std::type_info::name");
            return false;
        }
        compiler::parse::Type strT {};
        strT.base                = compiler::parse::BaseTypeKind::Int8;
        strT.pointerDepth        = 1;
        strT.isPointeeConst      = true;
        ctx.call->resolvedCallee = "std::type_info::name";
        ctx.call->richType       = strT;
        ctx.call->inferredType   = compiler::parse::TypeKind::Int64;
        return true;
    }

    static void enqueueMemberCallBases(const Sema& self, const std::string& curStruct,
        std::queue<std::string>& baseQueue, std::unordered_set<std::string>& visitedStructs)
    {
        const decltype((self.structs_).end()) sit = self.structs_.find(curStruct);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return;
        }
        for (const compiler::parse::BaseClassSpec& bs : sit->second->bases) {
            if (!bs.baseName.empty() && visitedStructs.insert(bs.baseName).second) {
                baseQueue.push(bs.baseName);
            }
        }
        if (sit->second->bases.empty() && !sit->second->baseStructName.empty()
            && visitedStructs.insert(sit->second->baseStructName).second) {
            baseQueue.push(sit->second->baseStructName);
        }
    }

    static bool findMemberAcrossHierarchy(
        const CallCtx& ctx, const std::string& startStruct, const std::string& memberName, MemberSearchState& ms)
    {
        std::queue<std::string> baseQueue;
        std::unordered_set<std::string> visitedStructs;
        if (!startStruct.empty()) {
            baseQueue.push(startStruct);
            visitedStructs.insert(startStruct);
        }
        while (!baseQueue.empty()) {
            const std::string curStruct = std::move(baseQueue.front());
            baseQueue.pop();
            const bool hit = searchMemberInStruct(ctx, curStruct, memberName, ms);
            if (ms.fatalError) {
                return false;
            }
            // [ISO/IEC 14882:2024 §6.5.2] Derived class member declarations hide base members of the same name.
            if (hit || (ms.matchedDecl != nullptr) || ms.sawCandidateName) {
                return true;
            }
            enqueueMemberCallBases(ctx.self, curStruct, baseQueue, visitedStructs);
        }
        return true;
    }

    /** @brief Convert an explicit receiver before handling ordinary arguments.
     * @satisfies REQ-CPP23-11-02-L03
     */
    static bool prepareExplicitObject(const CallCtx& ctx, const MemberSearchState& ms)
    {
        if (ms.matchedDecl->params.empty() || !ms.matchedDecl->params.front().isExplicitObject) {
            return true;
        }
        const compiler::parse::Type& type = ms.matchedDecl->params.front().richType;
        if (ms.mem->isArrow) {
            if (type.isReference || (ms.mem->resolvedDecl != nullptr)) {
                return true;
            }
            auto deref      = std::make_unique<compiler::parse::UnaryExpr>();
            deref->op       = compiler::parse::UnaryOp::Deref;
            deref->operand  = ms.mem->base;
            deref->location = ms.mem->location;
            if (!ctx.self.analyzeExpr(deref.get())) {
                return false;
            }
            ms.mem->base    = deref.get();
            ms.mem->isArrow = false;
            ctx.self.tu_->synthesizedNodes.push_back(std::move(deref));
        }
        const bool instantiated      = ms.matchedDecl->isTemplateInstantiation;
        compiler::parse::Expr*& base = ms.mem->base;
        if (!type.isReference && !ctx.self.buildICS(base, base->richType, type, true, false, instantiated).isValid()) {
            ctx.self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, ms.mem->location, "object argument");
            return false;
        }
        return ctx.self.materializeOperandConversion(base, type, instantiated);
    }

    static bool finalizeMemberCall(const CallCtx& ctx, const MemberSearchState& ms)
    {
        if (!checkMemberCallAccess(ctx, ms)) {
            return false;
        }
        if (ms.matchedDecl->isDeprecated) {
            // [ISO/IEC 14882:2024 §9.12.5] Warn when calling a [[deprecated]] member function.
            ctx.self.diagnostics_.emit(compiler::diag::DiagnosticId::PreprocessorWarning,
                compiler::diag::DiagnosticSeverity::Warning, ctx.call->location, "deprecated function called");
        }
        if (!prepareExplicitObject(ctx, ms)) {
            return false;
        }
        if (!ctx.self.applyDefaultArgsAndConversions(ctx.call, ms.winningCand)
            || !detail::deduceAutoReturn(ctx.self, ms.matchedDecl, true, true)) {
            return false;
        }
        detail::setCallDeclResult(ctx.call, ms.matchedDecl, ms.resolvedMethodSym, true);
        return detail::handleConstevalCall(ctx.self, ctx.call, ctx.call->resolvedDecl);
    }

    static bool handleMissingMemberMethod(
        const CallCtx& ctx, compiler::parse::MemberExpr* mem, const compiler::parse::Type& objT, bool sawCandidateName)
    {
        if (!sawCandidateName) {
            bool dmHandled  = false;
            const bool dmOk = tryCallableDataMember(ctx, mem, objT, dmHandled);
            if (dmHandled) {
                return dmOk;
            }
        }
        ctx.self.diagnostics_.emitError(sawCandidateName ? compiler::diag::DiagnosticId::ArgumentCountMismatch
                                                         : compiler::diag::DiagnosticId::UndeclaredIdentifier,
            ctx.call->location, objT.structName + "::" + mem->memberName);
        return false;
    }

    // [ISO/IEC 14882:2024 §7.5.5.2] Explicit this names the captured object inside a lambda.
    // @satisfies REQ-CPP23-7.2-01-L12
    static void bindCapturedReceiver(Sema& self, compiler::parse::MemberExpr* mem)
    {
        compiler::parse::Type captured {};
        if (!mem->isArrow || !self.activeStruct_.starts_with("__lambda_")
            || (dynamic_cast<const compiler::parse::ThisExpr*>(mem->base) == nullptr)
            || !self.lookupVar("__enclosing_this", captured) || !captured.isPointer()) {
            return;
        }
        auto ref      = std::make_unique<compiler::parse::DeclRefExpr>();
        ref->name     = "__enclosing_this";
        ref->location = mem->base->location;
        mem->base     = ref.get();
        self.tu_->synthesizedNodes.push_back(std::move(ref));
    }

    static bool handleMemberCall(const CallCtx& ctx, compiler::parse::MemberExpr* mem)
    {
        bindCapturedReceiver(ctx.self, mem);
        if (!ctx.self.analyzeExpr(mem->base)) {
            return false;
        }
        compiler::parse::Type objT = mem->base->richType;
        objT.isReference           = false;
        if (mem->isArrow && !detail::drillArrowOperators(ctx.self, ctx.call, mem, objT)) {
            return false;
        }
        if (!mem->memberName.empty() && (mem->memberName[0] == '~')) {
            return detail::handleExplicitDtorCall(ctx.self, ctx.call, mem, objT);
        }
        if ((objT.structName == "std::type_info") && (mem->memberName == "name")) {
            return handleTypeInfoNameCall(ctx);
        }
        MemberSearchState ms { mem, objT };
        ms.isConstRec = objT.isConst || objT.isPointeeConst;
        std::string searchStartStruct;
        std::string searchMemberName;
        determineMemberSearchStart(ctx.self, objT, mem->memberName, searchStartStruct, searchMemberName);
        if (!findMemberAcrossHierarchy(ctx, searchStartStruct, searchMemberName, ms)) {
            return false;
        }
        if (ms.matchedDecl == nullptr) {
            return handleMissingMemberMethod(ctx, mem, objT, ms.sawCandidateName);
        }
        return finalizeMemberCall(ctx, ms);
    }

    static bool isCanonicalTypeName(const Sema& self, const std::string& s)
    {
        const decltype((self.structs_).end()) sit = self.structs_.find(s);
        if ((sit != self.structs_.end()) && (sit->second != nullptr) && (sit->second->qualifiedName == s)) {
            return true;
        }
        const decltype((self.enums_).end()) eit = self.enums_.find(s);
        return (eit != self.enums_.end()) && (eit->second != nullptr) && (eit->second->qualifiedName == s);
    }

    static bool resolveScopeFromBlockAlias(const Sema& self, std::string& scopeStr)
    {
        using bitIter = decltype((self.blockUsings_).rbegin());
        for (bitIter bit = self.blockUsings_.rbegin(); bit != self.blockUsings_.rend(); ++bit) {
            using uitIter = decltype((*bit).rbegin());
            for (uitIter uit = bit->rbegin(); uit != bit->rend(); ++uit) {
                const compiler::parse::UsingDecl* ud = *uit;
                if ((ud != nullptr) && ud->isTypeAlias && (ud->name == scopeStr)
                    && !ud->aliasTarget.structName.empty()) {
                    scopeStr = ud->aliasTarget.structName;
                    return true;
                }
            }
        }
        return false;
    }

    static void seedEnclosingClassQueue(
        const std::string& activeStruct, std::vector<std::string>& baseQueue, std::unordered_set<std::string>& visited)
    {
        std::string prefix = activeStruct;
        while (!prefix.empty()) {
            if (visited.insert(prefix).second) {
                baseQueue.push_back(prefix);
            }
            const size_t sep = prefix.rfind("::");
            if (sep == std::string::npos) {
                return;
            }
            prefix.resize(sep);
        }
    }

    static void enqueueVectorBases(const Sema& self, const std::string& curClass, std::vector<std::string>& baseQueue,
        std::unordered_set<std::string>& visited)
    {
        const decltype((self.structs_).end()) sit = self.structs_.find(curClass);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return;
        }
        const compiler::parse::StructDecl* sd = sit->second;
        if (!sd->baseStructName.empty() && visited.insert(sd->baseStructName).second) {
            baseQueue.push_back(sd->baseStructName);
        }
        for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
            if (!bs.baseName.empty() && visited.insert(bs.baseName).second) {
                baseQueue.push_back(bs.baseName);
            }
        }
    }

    static bool tryMatchClassScopeCand(const Sema& self, const std::string& cand, std::string& scopeStr)
    {
        const decltype((self.aliases_).end()) ait = self.aliases_.find(cand);
        if ((ait != self.aliases_.end())
            && ((ait->second.base == compiler::parse::BaseTypeKind::Struct)
                || (ait->second.base == compiler::parse::BaseTypeKind::Enum))
            && !ait->second.structName.empty()) {
            scopeStr = ait->second.structName;
            return true;
        }
        if (self.structs_.contains(cand)) {
            scopeStr = cand;
            return true;
        }
        return false;
    }
};

namespace detail {

void enqueueVectorBases(const Sema& self, const std::string& curClass, std::vector<std::string>& baseQueue,
    std::unordered_set<std::string>& visited)
{
    SemaAccess<SemaCoreCall4LocalTag>::enqueueVectorBases(self, curClass, baseQueue, visited);
}

bool handleMemberCall(const CallCtx& ctx, compiler::parse::MemberExpr* mem)
{
    return SemaAccess<SemaCoreCall4LocalTag>::handleMemberCall(ctx, mem);
}

bool isCanonicalTypeName(const Sema& self, const std::string& s)
{
    return SemaAccess<SemaCoreCall4LocalTag>::isCanonicalTypeName(self, s);
}

bool resolveScopeFromBlockAlias(const Sema& self, std::string& scopeStr)
{
    return SemaAccess<SemaCoreCall4LocalTag>::resolveScopeFromBlockAlias(self, scopeStr);
}

void seedEnclosingClassQueue(
    const std::string& activeStruct, std::vector<std::string>& baseQueue, std::unordered_set<std::string>& visited)
{
    SemaAccess<SemaCoreCall4LocalTag>::seedEnclosingClassQueue(activeStruct, baseQueue, visited);
}

bool tryMatchClassScopeCand(const Sema& self, const std::string& cand, std::string& scopeStr)
{
    return SemaAccess<SemaCoreCall4LocalTag>::tryMatchClassScopeCand(self, cand, scopeStr);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
