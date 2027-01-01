/**
 * @file SemaCoreExpr5.cpp
 * @brief Expression analysis helpers for expression analysis (part 5 of 6).
 */
#include "SemaCoreCallInternal.hpp"
#include "SemaCoreExprInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreExpr5LocalTag { };

template <> struct SemaAccess<SemaCoreExpr5LocalTag> {
    struct NewCtorCtx {
        compiler::parse::NewExpr* ne { nullptr };
        const std::string* ctorKey { nullptr };
        const std::vector<compiler::parse::Type>* ctorArgs { nullptr };
    };

    static bool tryStructSubscriptOp(Sema& self, compiler::parse::SubscriptExpr* sub,
        const compiler::parse::Type& baseT, const std::vector<compiler::parse::Type>& argTypes, bool& outHandled)
    {
        outHandled = false;
        if ((baseT.base != compiler::parse::BaseTypeKind::Struct) || baseT.isPointer() || baseT.isArray()
            || isCanonicalArrayType(self, baseT)) {
            return true;
        }
        const std::string opSym = baseT.structName + "::operator[]";
        const bool isConstRec   = baseT.isConst || baseT.isPointeeConst;
        bool ambiguous          = false;
        const Sema::FunctionSignature* sig
            = self.resolveOverload(opSym, argTypes, isConstRec, sub->location, ambiguous);
        if (ambiguous) {
            outHandled = true;
            return false;
        }
        if (sig == nullptr) {
            return true;
        }
        outHandled = true;
        if ((sig->decl != nullptr) && !detail::materializeSubscriptArgs(self, sub, sig->decl)) {
            return false;
        }
        sub->resolvedDecl           = sig->decl;
        sub->resolvedOperatorSymbol = sig->isConstMethod ? (opSym + "#const") : opSym;
        sub->richType               = sig->returnType;
        // [dcl.spec.auto] Use the deduced subscript result for its value category.
        // @satisfies REQ-CPP23-7-02-L16
        if ((sub->resolvedDecl != nullptr) && (sub->richType.base == compiler::parse::BaseTypeKind::Auto)) {
            if (!detail::deduceAutoReturn(self, sub->resolvedDecl, true, true)) {
                return false;
            }
            sub->richType = sub->resolvedDecl->returnRichType;
        }
        sub->inferredType = sub->richType.toTypeKind();
        sub->isLValue     = sub->richType.isReference && !sub->richType.isRvalueRef;
        return true;
    }

    static compiler::parse::Type unwrapBuiltinSubscriptElem(
        const Sema& self, const compiler::parse::Type& baseT, bool isCanonicalArray)
    {
        compiler::parse::Type elemT = baseT;
        elemT.isReference           = false;
        elemT.isRvalueRef           = false;
        elemT.arrayLengthParam.clear();
        elemT.arrayLengthExpr = nullptr;
        const bool hasTs = (self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr) && baseT.canonicalType.isValid();
        if (elemT.isArray() || isCanonicalArray) {
            elemT.arrayLength = 0;
            if (hasTs && (self.tu_->typeSystem->kindOf(baseT.canonicalType) == compiler::parse::TypeNodeKind::Array)) {
                unwrapCanonicalSubscriptNode(
                    *self.tu_->typeSystem, self.tu_->typeSystem->nodeOf(baseT.canonicalType.id).elementType, elemT);
            }
            return elemT;
        }
        --elemT.pointerDepth;
        elemT.isConst           = baseT.isPointeeConst;
        elemT.isVolatile        = baseT.isPointeeVolatile;
        elemT.isPointeeConst    = false;
        elemT.isPointeeVolatile = false;
        if (hasTs && (self.tu_->typeSystem->kindOf(baseT.canonicalType) == compiler::parse::TypeNodeKind::Pointer)) {
            unwrapCanonicalSubscriptNode(
                *self.tu_->typeSystem, self.tu_->typeSystem->nodeOf(baseT.canonicalType.id).pointee, elemT);
        }
        return elemT;
    }

    static void unwrapCanonicalSubscriptNode(
        const compiler::parse::TypeSystem& ts, compiler::parse::QualType unwrapped, compiler::parse::Type& elemT)
    {
        elemT.canonicalType = unwrapped;
        if (unwrapped.isValid() && (ts.kindOf(unwrapped) == compiler::parse::TypeNodeKind::Array)) {
            const compiler::parse::TypeNode& arrNode = ts.nodeOf(unwrapped.id);
            elemT.arrayLength                        = arrNode.arrayLength;
            elemT.arrayLengthParam                   = arrNode.arrayLengthParam;
        }
    }

    static bool isCanonicalArrayType(const Sema& self, const compiler::parse::Type& baseT)
    {
        return (self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr) && baseT.canonicalType.isValid()
            && (self.tu_->typeSystem->kindOf(baseT.canonicalType) == compiler::parse::TypeNodeKind::Array);
    }

    static bool analyzeSubscriptExpr(Sema& self, compiler::parse::SubscriptExpr* sub)
    {
        if (!self.analyzeExpr(sub->base)) {
            return false;
        }
        const compiler::parse::Type& baseT = sub->base->richType;
        if (sub->indices.size() != 1u) {
            std::vector<compiler::parse::Type> argTypes;
            argTypes.reserve(sub->indices.size());
            for (compiler::parse::Expr* idx : sub->indices) {
                if (!self.analyzeExpr(idx)) {
                    return false;
                }
                argTypes.push_back(idx->richType);
            }
            bool handled  = false;
            const bool ok = tryStructSubscriptOp(self, sub, baseT, argTypes, handled);
            if (handled) {
                return ok;
            }
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, sub->location, "multi-dimensional subscript");
            return false;
        }
        if (!self.analyzeExpr(sub->index)) {
            return false;
        }
        bool handled    = false;
        const bool opOk = tryStructSubscriptOp(self, sub, baseT, { sub->index->richType }, handled);
        if (handled) {
            return opOk;
        }
        if (!isScalarOrPointer(sub->index->richType)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, sub->location, "subscript index");
            return false;
        }
        const bool isCanonArr = isCanonicalArrayType(self, baseT);
        if (baseT.isPointer() || baseT.isArray() || isCanonArr) {
            sub->richType     = unwrapBuiltinSubscriptElem(self, baseT, isCanonArr);
            sub->inferredType = sub->richType.toTypeKind();
            sub->isLValue     = true;
            return true;
        }
        self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, sub->location, "subscript base");
        return false;
    }

    static bool isStructNonPtr(const compiler::parse::Type& t)
    {
        return (t.base == compiler::parse::BaseTypeKind::Struct) && !t.isPointer();
    }

    static bool tryConvertTernaryStructBranch(Sema& self, compiler::parse::TernaryExpr* tern,
        compiler::parse::Expr*& structBr, compiler::parse::Expr*& otherBr)
    {
        compiler::parse::Type st = structBr->richType;
        st.isReference           = false;
        st.isRvalueRef           = false;
        st.isConst               = false;
        st.isPointeeConst        = false;
        st.canonicalType         = compiler::parse::QualType {};
        if (self.buildICS(otherBr, otherBr->richType, st, true, false, false).isValid()) {
            if (!self.materializeOperandConversion(otherBr, st, false)) {
                return false;
            }
            tern->richType = st;
            return true;
        }
        compiler::parse::Type targetT = otherBr->richType;
        targetT.isReference           = false;
        targetT.isRvalueRef           = false;
        targetT.isConst               = false;
        targetT.canonicalType         = compiler::parse::QualType {};
        if (self.buildICS(structBr, structBr->richType, targetT, true, false, false).isValid()) {
            if (!self.materializeOperandConversion(structBr, targetT, false)) {
                return false;
            }
            tern->richType = targetT;
            return true;
        }
        tern->richType = otherBr->richType.isPointer()
            ? otherBr->richType
            : promoteScalarTypes(tern->thenExpr->richType, tern->elseExpr->richType);
        return true;
    }

    static bool isVoidNonPtr(const compiler::parse::Type& t)
    {
        return (t.base == compiler::parse::BaseTypeKind::Void) && !t.isPointer();
    }

    static bool isEnumNonPtr(const compiler::parse::Type& t)
    {
        return (t.base == compiler::parse::BaseTypeKind::Enum) && !t.isPointer();
    }

    static bool resolveTernaryResultType(Sema& self, compiler::parse::TernaryExpr* tern)
    {
        const compiler::parse::Type& tT = tern->thenExpr->richType;
        const compiler::parse::Type& eT = tern->elseExpr->richType;
        if (isVoidNonPtr(tT) && isVoidNonPtr(eT)) {
            tern->richType = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
            return true;
        }
        const bool thenThrow = dynamic_cast<const compiler::parse::ThrowExpr*>(tern->thenExpr) != nullptr;
        const bool elseThrow = dynamic_cast<const compiler::parse::ThrowExpr*>(tern->elseExpr) != nullptr;
        if (thenThrow != elseThrow) {
            const compiler::parse::Expr* chosen = thenThrow ? tern->elseExpr : tern->thenExpr;
            tern->richType                      = chosen->richType;
            tern->isLValue                      = chosen->isLValue;
            return true;
        }
        if (isMatchingTernaryType(tT, eT)) {
            if (tern->thenExpr->isLValue && tern->elseExpr->isLValue) {
                tern->richType = tT;
                tern->isLValue = true;
                return true;
            }
            if (tT.isReference && tT.isRvalueRef && eT.isReference && eT.isRvalueRef) {
                tern->richType = tT;
                tern->isLValue = false;
                return true;
            }
        }
        return resolveTernaryMixedType(self, tern);
    }

    static bool isMatchingTernaryType(const compiler::parse::Type& a, const compiler::parse::Type& b)
    {
        return (a.base == b.base) && (a.pointerDepth == b.pointerDepth) && (a.structName == b.structName);
    }

    static bool isSameStructOrEnumTernary(const compiler::parse::Type& tT, const compiler::parse::Type& eT)
    {
        return (tT.structName == eT.structName)
            && ((isStructNonPtr(tT) && isStructNonPtr(eT)) || (isEnumNonPtr(tT) && isEnumNonPtr(eT)));
    }

    static compiler::parse::Type stripTernaryQuals(compiler::parse::Type t)
    {
        t.isReference    = false;
        t.isRvalueRef    = false;
        t.isConst        = false;
        t.isPointeeConst = false;
        t.canonicalType  = compiler::parse::QualType {};
        return t;
    }

    static bool hasAnyConversionOp(const Sema& self, const compiler::parse::Type& st)
    {
        const decltype((self.structs_).end()) sit = self.structs_.find(st.structName);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return false;
        }
        for (const compiler::parse::FunctionDecl* m : sit->second->methods) {
            if ((m != nullptr) && (m->name.rfind("operator ", 0) == 0) && m->params.empty()) {
                return true;
            }
        }
        return false;
    }

    static bool tryConvertTernaryTwoStructs(Sema& self, compiler::parse::TernaryExpr* tern)
    {
        // [ISO/IEC 14882:2024 §7.6.16/4] Handle lvalue derived/base and unambiguous class conversions.
        const compiler::parse::Type tObj = stripTernaryQuals(tern->thenExpr->richType);
        const compiler::parse::Type eObj = stripTernaryQuals(tern->elseExpr->richType);
        if (tern->thenExpr->isLValue && tern->elseExpr->isLValue) {
            const bool eDer = self.isDerivedFrom(eObj.structName, tObj.structName);
            const bool tDer = self.isDerivedFrom(tObj.structName, eObj.structName);
            if (eDer != tDer) {
                tern->richType         = eDer ? tObj : eObj;
                tern->richType.isConst = tern->thenExpr->richType.isConst || tern->elseExpr->richType.isConst
                    || tern->thenExpr->richType.isPointeeConst || tern->elseExpr->richType.isPointeeConst;
                tern->isLValue = true;
                return true;
            }
        }
        const bool elseToThen
            = self.buildICS(tern->elseExpr, tern->elseExpr->richType, tObj, true, false, false).isValid();
        const bool thenToElse
            = self.buildICS(tern->thenExpr, tern->thenExpr->richType, eObj, true, false, false).isValid();
        if (elseToThen && !thenToElse) {
            if (!self.materializeOperandConversion(tern->elseExpr, tObj, false)) {
                return false;
            }
            tern->richType = tObj;
            return true;
        }
        if (thenToElse && !elseToThen) {
            if (!self.materializeOperandConversion(tern->thenExpr, eObj, false)) {
                return false;
            }
            tern->richType = eObj;
            return true;
        }
        if (elseToThen && thenToElse) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, tern->location, "ambiguous ternary operands");
            return false;
        }
        if (!hasAnyConversionOp(self, tObj) && !hasAnyConversionOp(self, eObj)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, tern->location, "incompatible ternary operands");
            return false;
        }
        tern->richType = promoteScalarTypes(tern->thenExpr->richType, tern->elseExpr->richType);
        return true;
    }

    static bool resolveTernaryMixedType(Sema& self, compiler::parse::TernaryExpr* tern)
    {
        const compiler::parse::Type& tT = tern->thenExpr->richType;
        const compiler::parse::Type& eT = tern->elseExpr->richType;
        if (isStructNonPtr(tT) && !isStructNonPtr(eT)) {
            return tryConvertTernaryStructBranch(self, tern, tern->thenExpr, tern->elseExpr);
        }
        if (isStructNonPtr(eT) && !isStructNonPtr(tT)) {
            return tryConvertTernaryStructBranch(self, tern, tern->elseExpr, tern->thenExpr);
        }
        if (isStructNonPtr(tT) && isStructNonPtr(eT) && (tT.structName != eT.structName)) {
            return tryConvertTernaryTwoStructs(self, tern);
        }
        if (tT.isPointer()) {
            tern->richType = tT;
        } else if (eT.isPointer()) {
            tern->richType = eT;
        } else if (isSameStructOrEnumTernary(tT, eT)) {
            tern->richType                = tT;
            tern->richType.isReference    = false;
            tern->richType.isRvalueRef    = false;
            tern->richType.isPointeeConst = false;
            tern->richType.canonicalType  = compiler::parse::QualType {};
        } else {
            tern->richType = promoteScalarTypes(tT, eT);
        }
        return true;
    }

    static bool analyzeTernaryExpr(Sema& self, compiler::parse::TernaryExpr* tern)
    {
        if (!self.analyzeExpr(tern->condition) || !self.convertToBoolIfStruct(tern->condition)
            || !self.analyzeExpr(tern->thenExpr) || !self.analyzeExpr(tern->elseExpr)) {
            return false;
        }
        if (!isScalarOrPointer(tern->condition->richType)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, tern->location, "ternary condition");
            return false;
        }
        if (!resolveTernaryResultType(self, tern)) {
            return false;
        }
        tern->inferredType = tern->richType.toTypeKind();
        return true;
    }

    static bool hasNewTemplateCtor(const Sema& self, const std::string& ctorKey)
    {
        for (const compiler::parse::TemplateDecl* td : self.templates_) {
            if ((td != nullptr) && (td->templatedFunction != nullptr) && td->templatedFunction->isConstructor
                && (td->qualifiedName == ctorKey)) {
                return true;
            }
        }
        return false;
    }

    static bool tryNewTemplateCtor(Sema& self, compiler::parse::NewExpr* ne, const std::string& ctorKey,
        const std::vector<compiler::parse::Type>& ctorArgs, bool& outHandled)
    {
        if (!hasNewTemplateCtor(self, ctorKey)) {
            return true;
        }
        std::string ctorLookup = ctorKey;
        std::vector<compiler::parse::FunctionDecl*> tmplDecls;
        bool tmplAmbig          = false;
        const size_t savedDiags = self.diagnostics_.snapshot();
        self.resolveFunctionTemplateCall(ctorLookup, {}, ne->args, tmplDecls, tmplAmbig, ne->location, true);
        self.diagnostics_.restore(savedDiags);
        if (tmplAmbig || tmplDecls.empty()) {
            return true;
        }
        NewCtorCtx ctx {};
        ctx.ne       = ne;
        ctx.ctorKey  = &ctorKey;
        ctx.ctorArgs = &ctorArgs;
        return pickNewTemplateCtor(self, ctx, tmplDecls, outHandled);
    }

    static bool pickNewTemplateCtor(Sema& self, const NewCtorCtx& ctx,
        const std::vector<compiler::parse::FunctionDecl*>& tmplDecls, bool& outHandled)
    {
        compiler::parse::NewExpr* ne = ctx.ne;
        std::vector<OverloadCandidate> cands;
        for (compiler::parse::FunctionDecl* tcd : tmplDecls) {
            if ((tcd == nullptr) || (tcd->params.size() < ne->args.size())) {
                continue;
            }
            OverloadCandidate c;
            c.decl                    = tcd;
            c.isTemplateInstantiation = true;
            c.resolvedKey             = tcd->qualifiedName;
            for (size_t i = 0; i < ne->args.size(); ++i) {
                compiler::parse::Type at = (*ctx.ctorArgs)[i];
                at.isRvalueRef           = !ne->args[i]->isLValue;
                c.icsList.push_back(self.buildICS(ne->args[i], at, tcd->params[i].richType, true, true, true));
            }
            cands.push_back(std::move(c));
        }
        bool cAmbig                  = false;
        const OverloadCandidate* win = self.resolveOverloadCandidates(cands, false, ne->location, cAmbig);
        if (cAmbig) {
            return false;
        }
        if ((win != nullptr) && (win->decl != nullptr)) {
            const decltype((self.structs_).end()) sit = self.structs_.find(ne->allocType.structName);
            const compiler::parse::StructDecl* sd     = (sit != self.structs_.end()) ? sit->second : nullptr;
            if (shouldPreferImplicitCopyMoveForNew(ne, sd, win->decl)) {
                return true;
            }
            ne->resolvedCtor     = (*ctx.ctorKey) + "#" + std::to_string(ne->args.size());
            ne->resolvedCtorDecl = win->decl;
            outHandled           = true;
            return self.appendCtorDefaultArgs(ne->args, win->decl, ne->args.size(), ne->location);
        }
        return true;
    }

    static bool shouldPreferImplicitCopyMoveForNew(const compiler::parse::NewExpr* ne,
        const compiler::parse::StructDecl* sd, const compiler::parse::FunctionDecl* winDecl)
    {
        if ((sd == nullptr) || (ne->args.size() != 1u) || (ne->args[0] == nullptr)
            || !isStructNonPtr(ne->args[0]->richType) || (ne->args[0]->richType.structName != sd->qualifiedName)
            || isDeletedCopyMoveCtor(ne->args[0]->isLValue, sd)) {
            return false;
        }
        const bool unaryOrDefaulted = (winDecl->params.size() == 1u)
            || ((winDecl->params.size() > 1u) && (winDecl->params[1].defaultValue != nullptr));
        if (!unaryOrDefaulted) {
            return false;
        }
        const compiler::parse::Type& pt   = winDecl->params[0].richType;
        const compiler::parse::Type& argT = ne->args[0]->richType;
        const bool argConst               = argT.isConst || argT.isPointeeConst;
        if (!ne->args[0]->isLValue) {
            return (!sd->moveCtorDeleted && !argConst) ? (!pt.isReference || pt.isRvalueRef || pt.isPointeeConst)
                                                       : (!pt.isReference || (pt.isPointeeConst && !pt.isRvalueRef));
        }
        return !pt.isReference || pt.isPointeeConst;
    }

    static bool isCopyOrMoveNewArg(
        const Sema& self, const compiler::parse::NewExpr* ne, const compiler::parse::StructDecl* sd)
    {
        if ((ne->args.size() != 1u) || (ne->args[0] == nullptr) || !isStructNonPtr(ne->args[0]->richType)) {
            return false;
        }
        return (ne->args[0]->richType.structName == sd->qualifiedName)
            || self.isDerivedFrom(ne->args[0]->richType.structName, sd->qualifiedName);
    }

    static bool isDeletedCopyMoveCtor(bool isLVal, const compiler::parse::StructDecl* sd)
    {
        return (!isLVal && sd->moveCtorDeleted && sd->copyCtorDeleted) || (isLVal && sd->copyCtorDeleted);
    }

    static bool isParenthesizedAggregateNew(const compiler::parse::NewExpr* ne, const compiler::parse::StructDecl* sd)
    {
        return !sd->hasUserDeclaredCtor && !sd->isPolymorphic && sd->bases.empty()
            && (ne->args.size() <= sd->fields.size());
    }

    static bool tryNewImplicitOrAggregateCtor(
        Sema& self, compiler::parse::NewExpr* ne, const std::string& ctorKey, bool& outHandled)
    {
        const decltype((self.structs_).end()) sit = self.structs_.find(ne->allocType.structName);
        const compiler::parse::StructDecl* sd     = (sit != self.structs_.end()) ? sit->second : nullptr;
        if (sd == nullptr) {
            return true;
        }
        if (isCopyOrMoveNewArg(self, ne, sd)) {
            if (isDeletedCopyMoveCtor(ne->args[0]->isLValue, sd)) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::DeletedFunctionCall, ne->location, ctorKey);
                return false;
            }
            outHandled = true;
        } else if (isParenthesizedAggregateNew(ne, sd)) {
            outHandled = true;
        }
        // No action required for remaining cases.
        return true;
    }

    static bool resolveNewStructCtor(Sema& self, compiler::parse::NewExpr* ne)
    {
        const std::string ctorKey = ne->allocType.structName + "::__ctor";
        std::vector<compiler::parse::Type> ctorArgs;
        ctorArgs.reserve(ne->args.size());
        for (const compiler::parse::Expr* arg : ne->args) {
            ctorArgs.push_back(arg->richType);
        }
        bool ambiguous                     = false;
        const Sema::FunctionSignature* cit = self.resolveOverload(ctorKey, ctorArgs, false, ne->location, ambiguous);
        if (ambiguous) {
            return false;
        }
        if (cit != nullptr) {
            ne->resolvedCtor     = ctorKey + "#" + std::to_string(ne->args.size());
            ne->resolvedCtorDecl = cit->decl;
            return self.appendCtorDefaultArgs(ne->args, cit->decl, ne->args.size(), ne->location);
        }
        if (ne->args.empty()) {
            return true;
        }
        bool handled = false;
        if (!tryNewTemplateCtor(self, ne, ctorKey, ctorArgs, handled)) {
            return false;
        }
        if (!handled && !tryNewImplicitOrAggregateCtor(self, ne, ctorKey, handled)) {
            return false;
        }
        if (!handled) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::UndeclaredIdentifier, ne->location, ctorKey);
            return false;
        }
        return true;
    }

    /**
     * @brief Check the default constructor for array elements without explicit initialisers.
     * @satisfies REQ-CPP23-7-02-L18
     */
    static bool acceptsArrayDefault(
        Sema& self, const compiler::parse::NewExpr* ne, const compiler::parse::StructDecl* sd)
    {
        if (!ne->isArray || !ne->args.empty() || (sd == nullptr) || !sd->defaultCtorDeleted) {
            return true;
        }
        bool ambiguous = false;
        const Sema::FunctionSignature* ctor
            = self.resolveOverload(ne->allocType.structName + "::__ctor", {}, false, ne->location, ambiguous);
        return !ambiguous && (ctor != nullptr) && (ctor->decl != nullptr) && !ctor->decl->isDeleted;
    }

    static bool validateNewPlacementAndType(Sema& self, compiler::parse::NewExpr* ne)
    {
        if (ne->placementAddr != nullptr) {
            if (!self.analyzeExpr(ne->placementAddr)
                || (!ne->placementAddr->richType.isPointer() && !ne->placementAddr->richType.isArray()
                    && (ne->placementAddr->richType.base != compiler::parse::BaseTypeKind::NullPtr))) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::TypeMismatch, ne->location, "placement new address");
                return false;
            }
        }
        ne->allocType = self.resolveType(ne->allocType, self.activeNamespaces_);
        if ((ne->allocType.base == compiler::parse::BaseTypeKind::Void) && !ne->allocType.isPointer()) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, ne->location, "new void");
            return false;
        }
        if (isStructNonPtr(ne->allocType)) {
            const decltype((self.structs_).end()) sit = self.structs_.find(ne->allocType.structName);
            // [expr.new] Each array element needs a viable default constructor.
            // @satisfies REQ-CPP23-7-02-L18
            if ((sit != self.structs_.end()) && !acceptsArrayDefault(self, ne, sit->second)) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::DeletedFunctionCall, ne->location, ne->allocType.structName);
                return false;
            }
            if ((sit != self.structs_.end()) && sit->second->isAbstract) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::AbstractClassInstantiation, ne->location, ne->allocType.structName);
                return false;
            }
        }
        return true;
    }

    static bool analyzeNewExpr(Sema& self, compiler::parse::NewExpr* ne)
    {
        if (!validateNewPlacementAndType(self, ne)) {
            return false;
        }
        if (ne->isArray && (!self.analyzeExpr(ne->arrayCount) || !ne->arrayCount->richType.isIntegral())) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, ne->location, "new[] count");
            return false;
        }
        for (compiler::parse::Expr* arg : ne->args) {
            if (!self.analyzeExpr(arg)) {
                return false;
            }
        }
        if (!ne->isArray && isStructNonPtr(ne->allocType) && !resolveNewStructCtor(self, ne)) {
            return false;
        }
        ne->richType = ne->allocType;
        ++ne->richType.pointerDepth;
        ne->inferredType = compiler::parse::TypeKind::Int64;
        return true;
    }
};

namespace detail {

bool analyzeNewExpr(Sema& self, compiler::parse::NewExpr* ne)
{
    return SemaAccess<SemaCoreExpr5LocalTag>::analyzeNewExpr(self, ne);
}

bool analyzeSubscriptExpr(Sema& self, compiler::parse::SubscriptExpr* sub)
{
    return SemaAccess<SemaCoreExpr5LocalTag>::analyzeSubscriptExpr(self, sub);
}

bool analyzeTernaryExpr(Sema& self, compiler::parse::TernaryExpr* tern)
{
    return SemaAccess<SemaCoreExpr5LocalTag>::analyzeTernaryExpr(self, tern);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
