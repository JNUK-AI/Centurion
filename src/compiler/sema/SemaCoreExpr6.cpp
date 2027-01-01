/**
 * @file SemaCoreExpr6.cpp
 * @brief Expression analysis helpers for expression analysis (part 6 of 6).
 */
#include "SemaCoreCallInternal.hpp"
#include "SemaCoreExprInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreExpr6LocalTag { };

template <> struct SemaAccess<SemaCoreExpr6LocalTag> {
    static bool checkClassDeleteNotDeleted(Sema& self, const compiler::parse::DeleteExpr* de)
    {
        if (!de->operand->richType.isPointer()
            || (de->operand->richType.base != compiler::parse::BaseTypeKind::Struct)) {
            return true;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(de->operand->richType.structName);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return true;
        }
        const std::string delName = de->isArray ? "operator delete[]" : "operator delete";
        bool sawDel               = false;
        bool allDeleted           = true;
        for (const compiler::parse::FunctionDecl* m : sit->second->methods) {
            if ((m != nullptr) && (m->name == delName)) {
                sawDel     = true;
                allDeleted = allDeleted && m->isDeleted;
            }
        }
        if (sawDel && allDeleted) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::DeletedFunctionCall, de->location,
                sit->second->qualifiedName + "::" + delName);
            return false;
        }
        return true;
    }

    static bool analyzeDeleteExpr(Sema& self, compiler::parse::DeleteExpr* de)
    {
        if (!self.analyzeExpr(de->operand)) {
            return false;
        }
        if (!de->operand->richType.isPointer()
            && (de->operand->richType.base != compiler::parse::BaseTypeKind::NullPtr)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, de->location, "delete operand");
            return false;
        }
        if (!checkClassDeleteNotDeleted(self, de)) {
            return false;
        }
        de->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
        de->inferredType = compiler::parse::TypeKind::Void;
        return true;
    }

    static bool analyzeDynamicCastExpr(Sema& self, compiler::parse::DynamicCastExpr* dc)
    {
        if (self.target_.noRtti) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::RttiDisabled, dc->location, "dynamic_cast");
            return false;
        }
        if (!self.analyzeExpr(dc->expr)) {
            return false;
        }
        dc->targetType     = self.resolveType(dc->targetType, self.activeNamespaces_);
        const bool ptrCast = dc->expr->richType.isPointer() && dc->targetType.isPointer();
        const bool refCast = (dc->targetType.isReference || dc->targetType.isRvalueRef)
            && !dc->expr->richType.isPointer() && (dc->expr->richType.base == compiler::parse::BaseTypeKind::Struct)
            && (dc->targetType.base == compiler::parse::BaseTypeKind::Struct);
        if (!ptrCast && !refCast) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, dc->location, "dynamic_cast");
            return false;
        }
        dc->richType     = dc->targetType;
        dc->inferredType = dc->targetType.toTypeKind();
        dc->isLValue     = refCast && !dc->targetType.isRvalueRef;
        return true;
    }

    static bool analyzeTypeidExpr(Sema& self, compiler::parse::TypeidExpr* ti)
    {
        if (self.target_.noRtti) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::RttiDisabled, ti->location, "typeid");
            return false;
        }
        if (ti->isType) {
            ti->queryType = self.resolveType(ti->queryType, self.activeNamespaces_);
        } else if (!self.analyzeExpr(ti->queryExpr)) {
            return false;
        }
        // No action required for remaining cases.
        compiler::parse::Type tinfo {};
        tinfo.base           = compiler::parse::BaseTypeKind::Struct;
        tinfo.structName     = "std::type_info";
        tinfo.isReference    = true;
        tinfo.isPointeeConst = true;
        ti->richType         = tinfo;
        ti->inferredType     = compiler::parse::TypeKind::Int64;
        ti->isLValue         = true;
        return true;
    }

    static bool dispatchLiteralOrCoroExpr(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
    {
        compiler::parse::Expr* targetNode = std::exchange(expr, nullptr);
        outHandled                        = true;
        auto* lit                         = dynamic_cast<compiler::parse::IntLiteralExpr*>(targetNode);
        if (lit != nullptr) {
            return detail::analyzeIntLiteral(lit);
        }
        auto* fl = dynamic_cast<compiler::parse::FloatLiteralExpr*>(targetNode);
        if (fl != nullptr) {
            fl->richType = compiler::parse::Type::fromTypeKind(
                fl->isFloat32 ? compiler::parse::TypeKind::Float32 : compiler::parse::TypeKind::Float64);
            fl->inferredType = fl->richType.toTypeKind();
            return true;
        }
        auto* bl = dynamic_cast<compiler::parse::BoolLiteralExpr*>(targetNode);
        if (bl != nullptr) {
            bl->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
            bl->inferredType = compiler::parse::TypeKind::Bool;
            return true;
        }
        auto* nl = dynamic_cast<compiler::parse::NullLiteralExpr*>(targetNode);
        if (nl != nullptr) {
            nl->richType.base = compiler::parse::BaseTypeKind::NullPtr;
            nl->inferredType  = compiler::parse::TypeKind::Int64;
            return true;
        }
        auto* init = dynamic_cast<compiler::parse::InitListExpr*>(targetNode);
        if (init != nullptr) {
            return detail::analyzeInitListExpr(self, init);
        }
        auto* cy = dynamic_cast<compiler::parse::CoYieldExpr*>(targetNode);
        if (cy != nullptr) {
            return detail::analyzeCoYieldExpr(self, cy);
        }
        auto* ca = dynamic_cast<compiler::parse::CoAwaitExpr*>(targetNode);
        if (ca != nullptr) {
            return detail::analyzeCoAwaitExpr(self, ca);
        }
        auto* sl = dynamic_cast<compiler::parse::StringLiteralExpr*>(targetNode);
        if (sl != nullptr) {
            return detail::analyzeStringLiteral(sl);
        }
        outHandled = false;
        return false;
    }

    static bool dispatchRefOrOpExpr(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
    {
        compiler::parse::Expr* targetNode = std::exchange(expr, nullptr);
        outHandled                        = true;
        auto* te                          = dynamic_cast<compiler::parse::ThisExpr*>(targetNode);
        if (te != nullptr) {
            return detail::analyzeThisExpr(self, te);
        }
        auto* ref = dynamic_cast<compiler::parse::DeclRefExpr*>(targetNode);
        if (ref != nullptr) {
            return detail::analyzeDeclRefExpr(self, ref);
        }
        auto* qref = dynamic_cast<compiler::parse::QualifiedRefExpr*>(targetNode);
        if (qref != nullptr) {
            return detail::analyzeQualifiedRefExpr(self, qref);
        }
        auto* unary = dynamic_cast<compiler::parse::UnaryExpr*>(targetNode);
        if (unary != nullptr) {
            return detail::analyzeUnaryExpr(self, unary);
        }
        auto* inc = dynamic_cast<compiler::parse::IncDecExpr*>(targetNode);
        if (inc != nullptr) {
            return detail::analyzeIncDecExpr(self, inc);
        }
        auto* cast = dynamic_cast<compiler::parse::CastExpr*>(targetNode);
        if (cast != nullptr) {
            return detail::analyzeCastExpr(self, cast);
        }
        outHandled = false;
        return false;
    }

    static bool analyzeOffsetofExpr(Sema& self, compiler::parse::OffsetofExpr* offExpr)
    {
        offExpr->targetType = self.resolveType(offExpr->targetType, self.activeNamespaces_);
        int64_t evalOff     = 0;
        if (!self.evalConstExpr(offExpr, evalOff)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, offExpr->location, "__builtin_offsetof");
            return false;
        }
        offExpr->computedOffset = static_cast<uint64_t>(evalOff);
        compiler::parse::Type t {};
        t.base                 = compiler::parse::BaseTypeKind::UInt64;
        offExpr->richType      = t;
        offExpr->inferredType  = compiler::parse::TypeKind::Int64;
        offExpr->hasConstValue = true;
        offExpr->constValue    = evalOff;
        return true;
    }

    static bool analyzeTypeTraitExpr(Sema& self, compiler::parse::TypeTraitExpr* tt)
    {
        tt->lhsType = self.resolveType(tt->lhsType, self.activeNamespaces_);
        if (tt->hasRhsType) {
            tt->rhsType = self.resolveType(tt->rhsType, self.activeNamespaces_);
        }
        for (compiler::parse::Type& extra : tt->extraArgs) {
            extra = self.resolveType(extra, self.activeNamespaces_);
        }
        tt->computedValue = self.evaluateTypeTrait(tt->kind, tt->lhsType, tt->rhsType, tt->extraArgs);
        tt->richType      = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
        tt->inferredType  = compiler::parse::TypeKind::Bool;
        return true;
    }

    static bool dispatchQueryExpr(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
    {
        compiler::parse::Expr* targetNode = std::exchange(expr, nullptr);
        outHandled                        = true;
        auto* offExpr                     = dynamic_cast<compiler::parse::OffsetofExpr*>(targetNode);
        if (offExpr != nullptr) {
            return analyzeOffsetofExpr(self, offExpr);
        }
        auto* bva = dynamic_cast<compiler::parse::BuiltinVaExpr*>(targetNode);
        if (bva != nullptr) {
            return detail::analyzeBuiltinVaExpr(self, bva);
        }
        auto* sz = dynamic_cast<compiler::parse::SizeofExpr*>(targetNode);
        if (sz != nullptr) {
            return detail::analyzeSizeofExpr(self, sz);
        }
        auto* nx = dynamic_cast<compiler::parse::NoexceptExpr*>(targetNode);
        if (nx != nullptr) {
            return detail::analyzeNoexceptExpr(self, nx);
        }
        auto* al = dynamic_cast<compiler::parse::AlignofExpr*>(targetNode);
        if (al != nullptr) {
            al->queryType     = self.resolveType(al->queryType, self.activeNamespaces_);
            al->computedAlign = self.typeSizeAndAlign(al->queryType).second;
            compiler::parse::Type t {};
            t.base           = compiler::parse::BaseTypeKind::UInt64;
            al->richType     = t;
            al->inferredType = compiler::parse::TypeKind::Int64;
            return true;
        }
        auto* tt = dynamic_cast<compiler::parse::TypeTraitExpr*>(targetNode);
        if (tt != nullptr) {
            return analyzeTypeTraitExpr(self, tt);
        }
        outHandled = false;
        return false;
    }

    static bool dispatchAccessOrMiscExpr(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
    {
        compiler::parse::Expr* targetNode = std::exchange(expr, nullptr);
        outHandled                        = true;
        auto* mem                         = dynamic_cast<compiler::parse::MemberExpr*>(targetNode);
        if (mem != nullptr) {
            return detail::analyzeMemberExpr(self, mem);
        }
        auto* sub = dynamic_cast<compiler::parse::SubscriptExpr*>(targetNode);
        if (sub != nullptr) {
            return detail::analyzeSubscriptExpr(self, sub);
        }
        auto* errExpr = dynamic_cast<compiler::parse::ErrorExpr*>(targetNode);
        if (errExpr != nullptr) {
            errExpr->isLValue      = false;
            errExpr->hasConstValue = false;
            return false;
        }
        auto* ad = dynamic_cast<compiler::parse::AutoDecayExpr*>(targetNode);
        if (ad != nullptr) {
            if (!self.analyzeExpr(ad->operand)) {
                return false;
            }
            compiler::parse::Type t = ad->operand->richType;
            t.isReference           = false;
            t.isRvalueRef           = false;
            t.isConst               = false;
            t.isVolatile            = false;
            if (t.isArray()) {
                t.arrayLength = 0;
                ++t.pointerDepth;
            }
            ad->richType      = t;
            ad->inferredType  = t.toTypeKind();
            ad->isLValue      = false;
            ad->hasConstValue = ad->operand->hasConstValue;
            ad->constValue    = ad->operand->constValue;
            return true;
        }
        auto* fe = dynamic_cast<compiler::parse::FoldExpr*>(targetNode);
        if (fe != nullptr) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, fe->location, "unexpanded fold expression");
            return false;
        }
        return dispatchTernaryAllocRttiExpr(self, targetNode, outHandled);
    }

    static bool analyzeThrowExpr(Sema& self, compiler::parse::ThrowExpr* th)
    {
        if (self.target_.noExceptions) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::ExceptionsDisabled, th->location, "throw");
            return false;
        }
        if (!th->isRethrow && (th->value != nullptr) && !self.analyzeExpr(th->value)) {
            return false;
        }
        th->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
        th->inferredType = compiler::parse::TypeKind::Void;
        return true;
    }

    static bool dispatchTernaryAllocRttiExpr(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
    {
        auto* tern = dynamic_cast<compiler::parse::TernaryExpr*>(expr);
        if (tern != nullptr) {
            return detail::analyzeTernaryExpr(self, tern);
        }
        auto* th = dynamic_cast<compiler::parse::ThrowExpr*>(expr);
        if (th != nullptr) {
            return analyzeThrowExpr(self, th);
        }
        auto* ne = dynamic_cast<compiler::parse::NewExpr*>(expr);
        if (ne != nullptr) {
            return detail::analyzeNewExpr(self, ne);
        }
        auto* de = dynamic_cast<compiler::parse::DeleteExpr*>(expr);
        if (de != nullptr) {
            return analyzeDeleteExpr(self, de);
        }
        return dispatchRttiOrLambdaExpr(self, expr, outHandled);
    }

    static bool dispatchRttiOrLambdaExpr(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
    {
        compiler::parse::Expr* targetNode = std::exchange(expr, nullptr);
        auto* dc                          = dynamic_cast<compiler::parse::DynamicCastExpr*>(targetNode);
        if (dc != nullptr) {
            return analyzeDynamicCastExpr(self, dc);
        }
        auto* ti = dynamic_cast<compiler::parse::TypeidExpr*>(targetNode);
        if (ti != nullptr) {
            return analyzeTypeidExpr(self, ti);
        }
        auto* rq = dynamic_cast<compiler::parse::RequiresExpr*>(targetNode);
        if (rq != nullptr) {
            rq->cachedResult  = self.satisfiesConstraint(rq, {}, {});
            rq->richType      = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
            rq->inferredType  = compiler::parse::TypeKind::Bool;
            rq->hasConstValue = true;
            rq->constValue    = rq->cachedResult ? 1 : 0;
            return true;
        }
        auto* lam = dynamic_cast<compiler::parse::LambdaExpr*>(targetNode);
        if (lam != nullptr) {
            return self.synthesizeLambdaClosure(lam);
        }
        outHandled = false;
        return false;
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

    static bool hasAnyDesignator(const compiler::parse::InitListExpr* init)
    {
        for (const std::string& d : init->designators) {
            if (!d.empty()) {
                return true;
            }
        }
        return false;
    }

    static bool hasTrailingDefaults(const compiler::parse::FunctionDecl* decl, size_t paramCount, size_t startIdx)
    {
        for (size_t k = startIdx; k < paramCount; ++k) {
            if ((k >= decl->params.size()) || (decl->params[k].defaultValue == nullptr)) {
                return false;
            }
        }
        return true;
    }

    static bool pickBestStdInitListCtor(Sema& self, const std::string& ctorKey,
        const std::vector<compiler::parse::Expr*>& elems, compiler::diag::SourceLocation loc,
        detail::StdInitListCtorResult& outResult)
    {
        outResult.decl = nullptr;
        outResult.initList.reset();
        const decltype((self.overloads_).end()) ovIt = self.overloads_.find(ctorKey);
        if (elems.empty() || (ovIt == self.overloads_.end())) {
            return true;
        }
        std::vector<compiler::parse::FunctionDecl*> matches;
        std::vector<compiler::parse::Type> matchParams;
        auto ilOwned      = std::make_unique<compiler::parse::InitListExpr>();
        ilOwned->location = loc;
        ilOwned->elements = elems;
        for (const Sema::FunctionSignature& sig : ovIt->second) {
            if ((sig.decl == nullptr) || sig.paramTypes.empty()
                || !hasTrailingDefaults(sig.decl, sig.paramTypes.size(), 1u)) {
                continue;
            }
            const compiler::parse::Type& p0 = sig.paramTypes[0];
            if ((p0.base != compiler::parse::BaseTypeKind::Struct) || p0.isPointer()
                || (p0.structName.rfind("std::initializer_list", 0) != 0)) {
                continue;
            }
            const ImplicitConversionSequence ilIcs
                = self.buildICS(ilOwned.get(), ilOwned->richType, p0, false, false, false);
            if (ilIcs.isValid() && ilIcs.isInitListParam) {
                matches.push_back(sig.decl);
                matchParams.push_back(p0);
            }
        }
        if (matches.empty()) {
            return true;
        }
        size_t bestIdx = 0u;
        if (matches.size() > 1u) {
            compiler::parse::CallExpr tmpCall {};
            tmpCall.location = loc;
            tmpCall.args.push_back(ilOwned.get());
            const std::vector<compiler::parse::Type> argTs { ilOwned->richType };
            detail::CallResolveResult res;
            detail::CallCtx callCtx { self, &tmpCall, argTs };
            if (!detail::resolveCallAgainstDecls(callCtx, matches, true, res)) {
                return !res.ambiguous;
            }
            for (size_t i = 0u; i < matches.size(); ++i) {
                if (matches[i] == res.winner.decl) {
                    bestIdx = i;
                    break;
                }
            }
        }
        if (matches[bestIdx]->isDeleted) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::DeletedFunctionCall, loc, ctorKey);
            return false;
        }
        ilOwned->richType            = matchParams[bestIdx];
        ilOwned->inferredType        = matchParams[bestIdx].toTypeKind();
        compiler::parse::Expr* ilPtr = ilOwned.get();
        if (!self.materializeOperandConversion(ilPtr, matchParams[bestIdx], false)) {
            return false;
        }
        outResult.decl     = matches[bestIdx];
        outResult.initList = std::move(ilOwned);
        return true;
    }

    static bool finalizeNamedInitListCtorArgs(
        Sema& self, compiler::parse::InitListExpr* init, const compiler::parse::FunctionDecl* ctorDecl)
    {
        const size_t origCount = init->elements.size();
        for (size_t ai = 0; (ai < origCount) && (ai < ctorDecl->params.size()); ++ai) {
            const compiler::parse::Type& pT = ctorDecl->params[ai].richType;
            if (!self.materializeOperandConversion(init->elements[ai], pT, ctorDecl->isTemplateInstantiation)) {
                return false;
            }
            auto* subIl = dynamic_cast<compiler::parse::InitListExpr*>(init->elements[ai]);
            if ((subIl != nullptr) && subIl->typeName.empty() && (pT.base == compiler::parse::BaseTypeKind::Struct)
                && !pT.isPointer() && (pT.structName.rfind("std::initializer_list", 0) != 0)) {
                compiler::parse::Type st = pT;
                st.isReference           = false;
                st.isRvalueRef           = false;
                st.isConst               = false;
                st.isPointeeConst        = false;
                st.canonicalType         = compiler::parse::QualType {};
                if (!self.coerceAggregateElem(init->elements[ai], st)) {
                    return false;
                }
            }
        }
        return self.appendCtorDefaultArgs(init->elements, ctorDecl, origCount, init->location);
    }

    static bool resolveNamedInitListCtor(
        Sema& self, compiler::parse::InitListExpr* init, const compiler::parse::Type& t)
    {
        if (hasAnyDesignator(init)) {
            return true;
        }
        const std::string ctorKey = t.structName + "::__ctor";
        detail::StdInitListCtorResult ilRes;
        if (!pickBestStdInitListCtor(self, ctorKey, init->elements, init->location, ilRes)) {
            return false;
        }
        if (ilRes.decl != nullptr) {
            if (!self.checkMemberAccess(ilRes.decl->ownerStruct, ilRes.decl->access, init->location, ctorKey)) {
                return false;
            }
            init->resolvedCtorDecl = ilRes.decl;
            init->elements.clear();
            init->elements.push_back(ilRes.initList.get());
            self.tu_->synthesizedNodes.push_back(std::move(ilRes.initList));
            return self.appendCtorDefaultArgs(init->elements, ilRes.decl, 1u, init->location);
        }
        std::vector<compiler::parse::FunctionDecl*> ctorDecls;
        compiler::parse::CallExpr tmpCall {};
        tmpCall.location = init->location;
        tmpCall.args     = init->elements;
        if (!detail::collectCtorDecls(self, ctorKey, &tmpCall, ctorDecls) || ctorDecls.empty()) {
            return ctorDecls.empty();
        }
        std::vector<compiler::parse::Type> ctorArgs;
        ctorArgs.reserve(init->elements.size());
        for (const compiler::parse::Expr* elem : init->elements) {
            compiler::parse::Type et = elem->richType;
            et.isRvalueRef           = !elem->isLValue;
            ctorArgs.push_back(std::move(et));
        }
        detail::CallResolveResult res;
        detail::CallCtx callCtx { self, &tmpCall, ctorArgs };
        const bool matched = detail::resolveCallAgainstDecls(callCtx, ctorDecls, true, res);
        if (res.ambiguous) {
            return false;
        }
        if (!matched || (res.winner.decl == nullptr)) {
            return true;
        }
        if (res.winner.decl->isDeleted) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::DeletedFunctionCall, init->location, ctorKey);
            return false;
        }
        if (!self.checkMemberAccess(res.winner.decl->ownerStruct, res.winner.decl->access, init->location, ctorKey)) {
            return false;
        }
        init->resolvedCtorDecl = res.winner.decl;
        return finalizeNamedInitListCtorArgs(self, init, res.winner.decl);
    }

    static bool overloadListHasMethodSig(const std::vector<Sema::FunctionSignature>& ovList,
        const compiler::parse::FunctionDecl* method, const std::vector<compiler::parse::Type>& expected)
    {
        return std::any_of(ovList.begin(), ovList.end(), [method, &expected](const Sema::FunctionSignature& sig) {
            if (sig.decl == method) {
                return true;
            }
            return (sig.paramTypes == expected) && (sig.isConstMethod == method->isConstMethod)
                && ((sig.decl == nullptr)
                    || ((sig.decl->isVolatileMethod == method->isVolatileMethod)
                        && (sig.decl->refQualifier == method->refQualifier)));
        });
    }

    static void registerStructMethodOverload(
        Sema& sema, compiler::parse::FunctionDecl* method, std::vector<compiler::parse::Type> expected)
    {
        const std::vector<std::string>& mNs
            = method->scopeNamespaces.empty() ? sema.activeNamespaces_ : method->scopeNamespaces;
        method->returnRichType = sema.resolveType(method->returnRichType, mNs);
        method->returnType     = method->returnRichType.toTypeKind();
        Sema::FunctionSignature sig { method->returnRichType, expected, method->linkage, !method->isDeclarationOnly,
            method->isConstexpr || method->isConsteval, method->isMemberMethod, method->ownerStruct, method,
            method->isConstMethod };
        if (!sema.functions_.contains(method->qualifiedName)) {
            sema.functions_[method->qualifiedName] = sig;
        }
        std::vector<Sema::FunctionSignature>& ovList = sema.overloads_[method->qualifiedName];
        if (!overloadListHasMethodSig(ovList, method, expected)) {
            ovList.push_back(sig);
        }
        if (method->isConstructor && !method->ownerStruct.empty()) {
            const std::string ctorAlias = method->ownerStruct + "::__ctor";
            if (method->qualifiedName != ctorAlias) {
                std::vector<Sema::FunctionSignature>& ctorOv = sema.overloads_[ctorAlias];
                if (!overloadListHasMethodSig(ctorOv, method, expected)) {
                    ctorOv.push_back(sig);
                }
            }
        }
    }

    static bool dispatchExprHead(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
    {
        if (expr == nullptr) {
            outHandled = true;
            return false;
        }
        bool ok = dispatchLiteralOrCoroExpr(self, expr, outHandled);
        if (outHandled) {
            return ok;
        }
        ok = dispatchRefOrOpExpr(self, expr, outHandled);
        if (outHandled) {
            return ok;
        }
        ok = dispatchQueryExpr(self, expr, outHandled);
        if (outHandled) {
            return ok;
        }
        return dispatchAccessOrMiscExpr(self, expr, outHandled);
    }
};

namespace detail {

bool dispatchExprHead(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
{
    return SemaAccess<SemaCoreExpr6LocalTag>::dispatchExprHead(self, expr, outHandled);
}

bool hasTemplateCtorForKey(const Sema& self, const std::string& ctorKey)
{
    return SemaAccess<SemaCoreExpr6LocalTag>::hasTemplateCtorForKey(self, ctorKey);
}

bool pickBestStdInitListCtor(Sema& self, const std::string& ctorKey, const std::vector<compiler::parse::Expr*>& elems,
    compiler::diag::SourceLocation loc, StdInitListCtorResult& outResult)
{
    return SemaAccess<SemaCoreExpr6LocalTag>::pickBestStdInitListCtor(self, ctorKey, elems, loc, outResult);
}

bool resolveNamedInitListCtor(Sema& self, compiler::parse::InitListExpr* init, const compiler::parse::Type& t)
{
    return SemaAccess<SemaCoreExpr6LocalTag>::resolveNamedInitListCtor(self, init, t);
}

void registerStructMethodOverload(
    Sema& sema, compiler::parse::FunctionDecl* method, std::vector<compiler::parse::Type> expected)
{
    SemaAccess<SemaCoreExpr6LocalTag>::registerStructMethodOverload(sema, method, std::move(expected));
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
