/**
 * @file SemaCoreExpr2.cpp
 * @brief Expression analysis helpers for expression analysis (part 2 of 6).
 */
#include "SemaCoreExprInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreExpr2LocalTag { };

template <> struct SemaAccess<SemaCoreExpr2LocalTag> {
    static bool analyzeDeclRefExpr(Sema& self, compiler::parse::DeclRefExpr* ref)
    {
        compiler::parse::Type found {};
        if (self.lookupVar(ref->name, found)) {
            detail::recordDeclRefGlobalName(self, ref);
            ref->richType     = found;
            ref->inferredType = found.toTypeKind();
            ref->isLValue     = !found.isArray();
            return true;
        }
        int64_t cval = 0;
        if (self.lookupConstant(ref->name, cval)) {
            const compiler::parse::Type constT = detail::resolveDeclRefConstantType(self, ref->name);
            ref->richType                      = constT;
            ref->inferredType                  = constT.toTypeKind();
            ref->hasConstValue                 = true;
            ref->constValue                    = cval;
            return true;
        }
        bool memberResolved = false;
        const bool memberOk = detail::tryResolveDeclRefMember(self, ref, memberResolved);
        if (memberResolved) {
            return memberOk;
        }
        if (detail::tryResolveDeclRefFunc(self, ref)) {
            return true;
        }
        self.diagnostics_.emitError(compiler::diag::DiagnosticId::UndeclaredIdentifier, ref->location, ref->name);
        return false;
    }

    static bool isCanonicalScopeType(const Sema& self, const std::string& s)
    {
        const decltype((self.structs_).end()) sit = self.structs_.find(s);
        if ((sit != self.structs_.end()) && (sit->second != nullptr) && (sit->second->qualifiedName == s)) {
            return true;
        }
        const decltype((self.enums_).end()) eit = self.enums_.find(s);
        return (eit != self.enums_.end()) && (eit->second != nullptr) && (eit->second->qualifiedName == s);
    }

    static bool resolveQRefDecltypeScope(Sema& self, compiler::parse::QualifiedRefExpr* qref)
    {
        if ((qref->scopeDecltypeExpr == nullptr) || !qref->scopes.empty()) {
            return true;
        }
        const bool savedUneval     = self.inUnevaluatedContext_;
        self.inUnevaluatedContext_ = true;
        const bool okDt            = self.analyzeExpr(qref->scopeDecltypeExpr);
        self.inUnevaluatedContext_ = savedUneval;
        if (!okDt) {
            return false;
        }
        const compiler::parse::Type dt = self.resolveType(qref->scopeDecltypeExpr->richType, self.activeNamespaces_);
        if (((dt.base == compiler::parse::BaseTypeKind::Struct) || (dt.base == compiler::parse::BaseTypeKind::Enum))
            && !dt.structName.empty()) {
            qref->scopes.push_back(dt.structName);
            qref->scopeHasTemplateArgs.push_back(false);
            qref->scopeTemplateArgs.emplace_back();
        }
        return true;
    }

    static std::string buildQRefScopeStr(Sema& self, const compiler::parse::QualifiedRefExpr* qref)
    {
        std::string scopeStr;
        for (size_t i = 0; i < qref->scopes.size(); ++i) {
            if (i > 0) {
                scopeStr.append("::");
            }
            const bool hasScopeArgs
                = ((i < qref->scopeHasTemplateArgs.size()) && static_cast<bool>(qref->scopeHasTemplateArgs[i]))
                || ((i < qref->scopeTemplateArgs.size()) && !qref->scopeTemplateArgs[i].empty());
            if (hasScopeArgs) {
                const std::string base = scopeStr + qref->scopes[i];
                const std::vector<compiler::parse::Type> emptyArgs;
                const std::vector<compiler::parse::Type>& scopeArgs
                    = (i < qref->scopeTemplateArgs.size()) ? qref->scopeTemplateArgs[i] : emptyArgs;
                const std::string inst = self.instantiateStructTemplate(base, scopeArgs, self.activeNamespaces_);
                if (!inst.empty()) {
                    scopeStr = inst;
                    continue;
                }
            }
            scopeStr.append(qref->scopes[i]);
        }
        return scopeStr;
    }

    static bool tryResolveScopePrefix(const Sema& self, std::string prefix, std::string& scopeStr)
    {
        while (!prefix.empty()) {
            const std::string cand = prefix + "::" + scopeStr;
            if (isCanonicalScopeType(self, cand)) {
                scopeStr = cand;
                return true;
            }
            const size_t sep = prefix.rfind("::");
            if (sep == std::string::npos) {
                break;
            }
            prefix.resize(sep);
        }
        return false;
    }

    static bool matchScopeInUsing(const Sema& self, const compiler::parse::UsingDecl* ud, std::string& scopeStr)
    {
        if (ud == nullptr) {
            return false;
        }
        if (ud->isTypeAlias && (ud->name == scopeStr) && !ud->aliasTarget.structName.empty()) {
            scopeStr = ud->aliasTarget.structName;
            return true;
        }
        if (ud->isDirective && !ud->name.empty()) {
            const std::string cand = detail::joinUsingScopes(ud, true) + "::" + scopeStr;
            if (isCanonicalScopeType(self, cand)) {
                scopeStr = cand;
                return true;
            }
        } else if (!ud->isDirective && (ud->name == scopeStr) && !ud->scopes.empty()) {
            const std::string cand = detail::joinUsingScopes(ud, true);
            if (isCanonicalScopeType(self, cand)) {
                scopeStr = cand;
                return true;
            }
        }
        // No action required for remaining cases.
        return false;
    }

    static bool resolveScopeInBlockUsings(const Sema& self, std::string& scopeStr)
    {
        using itIter = decltype((self.blockUsings_).rbegin());
        for (itIter it = self.blockUsings_.rbegin(); it != self.blockUsings_.rend(); ++it) {
            using RevItuit = decltype((*it).rbegin());
            for (RevItuit uit = it->rbegin(); uit != it->rend(); ++uit) {
                if (matchScopeInUsing(self, *uit, scopeStr)) {
                    return true;
                }
            }
        }
        return false;
    }

    static bool tryClassScopeAlias(const Sema& self, const std::string& cand, std::string& scopeStr)
    {
        if (isCanonicalScopeType(self, cand)) {
            scopeStr = cand;
            return true;
        }
        const decltype((self.aliases_).end()) ait = self.aliases_.find(cand);
        if ((ait != self.aliases_.end())
            && ((ait->second.base == compiler::parse::BaseTypeKind::Struct)
                || (ait->second.base == compiler::parse::BaseTypeKind::Enum))
            && !ait->second.structName.empty()) {
            scopeStr = ait->second.structName;
            return true;
        }
        return false;
    }

    static void resolveScopeInGraphOrEnclosing(const Sema& self, std::string& scopeStr)
    {
        std::string resolvedType;
        if (self.scopeGraph_.resolveTypeName(scopeStr, self.activeNamespaces_, self.blockUsings_, resolvedType)) {
            scopeStr = std::move(resolvedType);
            return;
        }
        if (!self.activeStruct_.empty() && tryResolveScopePrefix(self, self.activeStruct_, scopeStr)) {
            return;
        }
        if (self.activeFuncDecl_ == nullptr) {
            return;
        }
        for (decltype((self.activeFuncDecl_->scopeNamespaces).rbegin()) nit
            = self.activeFuncDecl_->scopeNamespaces.rbegin();
            nit != self.activeFuncDecl_->scopeNamespaces.rend(); ++nit) {
            if (tryResolveScopePrefix(self, *nit, scopeStr)) {
                return;
            }
        }
    }

    static void canonicalizeQRefScope(Sema& self, std::string& scopeStr)
    {
        if (scopeStr.empty()) {
            return;
        }
        scopeStr = self.scopeGraph_.canonicalizeNamespace(scopeStr, self.activeNamespaces_);
        if (resolveScopeInBlockUsings(self, scopeStr) && isCanonicalScopeType(self, scopeStr)) {
            return;
        }
        if (isCanonicalScopeType(self, scopeStr)) {
            return;
        }
        resolveScopeInGraphOrEnclosing(self, scopeStr);
        if (!isCanonicalScopeType(self, scopeStr)) {
            tryClassScopeAlias(self, scopeStr, scopeStr);
        }
        if (!isCanonicalScopeType(self, scopeStr) && !self.activeStruct_.empty()) {
            canonicalizeQRefScopeInEnclosingClass(self, scopeStr);
        }
    }

    static void canonicalizeQRefScopeInEnclosingClass(const Sema& self, std::string& scopeStr)
    {
        std::string prefix = self.activeStruct_;
        while (!prefix.empty()) {
            if (tryClassScopeAlias(self, prefix + "::" + scopeStr, scopeStr)) {
                return;
            }
            const size_t sep = prefix.rfind("::");
            if (sep == std::string::npos) {
                break;
            }
            prefix.resize(sep);
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(self.activeStruct_);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return;
        }
        std::vector<std::string> baseNames;
        collectBaseClassNames(sit->second, self.structs_, baseNames);
        for (const std::string& bName : baseNames) {
            if (tryClassScopeAlias(self, bName + "::" + scopeStr, scopeStr)) {
                return;
            }
        }
    }

    static compiler::parse::Type resolveQRefConstantType(
        const Sema& self, const std::string& scopeStr, const std::string& full)
    {
        compiler::parse::Type constT = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int64);
        if (!scopeStr.empty()) {
            const decltype((self.enums_).end()) eit = self.enums_.find(scopeStr);
            if ((eit != self.enums_.end()) && (eit->second != nullptr)) {
                constT                    = eit->second->underlyingType;
                constT.base               = compiler::parse::BaseTypeKind::Enum;
                constT.enumUnderlyingBase = eit->second->underlyingType.base;
                constT.structName         = scopeStr;
                return constT;
            }
        }
        const decltype((self.globals_).end()) git = self.globals_.find(full);
        if (git != self.globals_.end()) {
            return git->second;
        }
        detail::applyOwnerEnumType(self, full, constT);
        return constT;
    }

    static bool resolveQRefGlobalOrFunc(
        Sema& self, compiler::parse::QualifiedRefExpr* qref, const std::string& scopeStr, const std::string& full)
    {
        compiler::parse::Type gType {};
        if (self.lookupVar(full, gType)) {
            if (!scopeStr.empty() && !self.globals_.contains(full)) {
                resolveInheritedQualifiedGlobal(self, qref, scopeStr);
            }
            qref->richType     = gType;
            qref->inferredType = gType.toTypeKind();
            qref->isLValue     = !gType.isArray();
            return true;
        }
        const decltype((self.overloads_).end()) ovIt = self.overloads_.find(full);
        if ((ovIt != self.overloads_.end()) && !ovIt->second.empty()) {
            setQRefFuncPtr(self, qref, full);
            return true;
        }
        if (!qref->templateArgs.empty()) {
            const std::string fnInst
                = self.instantiateFunctionTemplate(full, qref->templateArgs, self.activeNamespaces_, 0);
            if (!fnInst.empty()) {
                setQRefFuncPtr(self, qref, fnInst);
                return true;
            }
        }
        self.diagnostics_.emitError(compiler::diag::DiagnosticId::UndeclaredIdentifier, qref->location, full);
        return false;
    }

    static void setQRefFuncPtr(
        const Sema& self, compiler::parse::QualifiedRefExpr* qref, const std::string& resolvedName)
    {
        compiler::parse::Type fnPtrT;
        fnPtrT.base                                  = compiler::parse::BaseTypeKind::Void;
        fnPtrT.pointerDepth                          = 1;
        const decltype((self.overloads_).end()) ovIt = self.overloads_.find(resolvedName);
        if ((ovIt != self.overloads_.end()) && (ovIt->second.size() == 1u) && (self.tu_ != nullptr)
            && (self.tu_->typeSystem != nullptr)) {
            compiler::parse::TypeSystem& ts  = *self.tu_->typeSystem;
            const Sema::FunctionSignature& s = ovIt->second[0];
            const compiler::parse::QualType retQt
                = s.returnType.canonicalType.isValid() ? s.returnType.canonicalType : ts.internLegacyType(s.returnType);
            std::vector<compiler::parse::QualType> paramQts;
            paramQts.reserve(s.paramTypes.size());
            for (const compiler::parse::Type& pt : s.paramTypes) {
                paramQts.push_back(pt.canonicalType.isValid() ? pt.canonicalType : ts.internLegacyType(pt));
            }
            const bool isVariadic = (s.decl != nullptr) && s.decl->isVariadic;
            const bool isNoexcept = (s.decl != nullptr) && s.decl->isNoexcept;
            fnPtrT.canonicalType
                = ts.getPointerTo(ts.getFunctionType(retQt, std::move(paramQts), isVariadic, isNoexcept));
        }
        qref->resolvedQualifiedName = resolvedName;
        qref->richType              = fnPtrT;
        qref->inferredType          = compiler::parse::TypeKind::Int64;
        qref->isLValue              = false;
    }

    static void resolveInheritedQualifiedGlobal(
        const Sema& self, compiler::parse::QualifiedRefExpr* qref, const std::string& scopeStr)
    {
        const decltype((self.structs_).end()) sit = self.structs_.find(scopeStr);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return;
        }
        std::vector<std::string> baseNames;
        collectBaseClassNames(sit->second, self.structs_, baseNames);
        for (const std::string& baseName : baseNames) {
            const std::string cand = baseName + "::" + qref->name;
            if (self.globals_.contains(cand)) {
                qref->resolvedQualifiedName = cand;
                return;
            }
        }
    }

    static bool analyzeQualifiedRefExpr(Sema& self, compiler::parse::QualifiedRefExpr* qref)
    {
        if (!resolveQRefDecltypeScope(self, qref)) {
            return false;
        }
        std::string scopeStr = buildQRefScopeStr(self, qref);
        canonicalizeQRefScope(self, scopeStr);
        const std::string full      = scopeStr.empty() ? qref->name : (scopeStr + "::" + qref->name);
        qref->resolvedQualifiedName = full;
        if (self.instantiateVarTemplate(qref, full)) {
            return true;
        }
        if (qref->hasTemplateArgs || !qref->templateArgs.empty()) {
            bool conceptRes = false;
            if (self.evaluateConceptId(qref, {}, {}, conceptRes)) {
                qref->isConceptId   = true;
                qref->conceptValue  = conceptRes;
                qref->richType      = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
                qref->inferredType  = compiler::parse::TypeKind::Bool;
                qref->hasConstValue = true;
                qref->constValue    = conceptRes ? 1 : 0;
                return true;
            }
        }
        int64_t cval = 0;
        if (self.lookupConstant(full, cval)) {
            const compiler::parse::Type constT = resolveQRefConstantType(self, scopeStr, full);
            qref->richType                     = constT;
            qref->inferredType                 = constT.toTypeKind();
            qref->hasConstValue                = true;
            qref->constValue                   = cval;
            return true;
        }
        return resolveQRefGlobalOrFunc(self, qref, scopeStr, full);
    }

    static bool isImmediateEscalatingFunc(const compiler::parse::FunctionDecl* fn)
    {
        if ((fn == nullptr) || fn->isConsteval) {
            return false;
        }
        return fn->isTemplateInstantiation || fn->isDefaulted || (fn->isMemberMethod && (fn->name == "operator()"));
    }

    static bool checkConstevalAddrOf(
        Sema& self, const compiler::parse::UnaryExpr* unary, compiler::parse::FunctionDecl* targetFn)
    {
        if ((targetFn == nullptr) || !targetFn->isConsteval || self.inConstEvalContext_ || self.inUnevaluatedContext_) {
            return true;
        }
        if (isImmediateEscalatingFunc(self.activeFuncDecl_)) {
            self.activeFuncDecl_->isConsteval = true;
            return true;
        }
        if ((self.activeFuncDecl_ == nullptr) || !self.activeFuncDecl_->isConsteval) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::ConstEvalRequired, unary->location, targetFn->qualifiedName);
            return false;
        }
        return true;
    }

    static bool tryResolveMemberPtrData(Sema& self, compiler::parse::UnaryExpr* unary,
        compiler::parse::QualifiedRefExpr* qref, compiler::parse::StructDecl* sd, bool& outHandled)
    {
        compiler::parse::StructField fld;
        bool ambig = false;
        if (!self.resolveFieldLookup(sd, qref->name, fld, ambig) || ambig) {
            outHandled = false;
            return true;
        }
        qref->resolvedQualifiedName = sd->qualifiedName + "::" + fld.name;
        qref->richType              = fld.type;
        qref->inferredType          = fld.type.toTypeKind();
        compiler::parse::Type mpT;
        mpT.base       = compiler::parse::BaseTypeKind::MemberPointer;
        mpT.structName = sd->qualifiedName;
        if ((self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr)) {
            const compiler::parse::QualType clsQt = self.tu_->typeSystem->getRecordType(sd->qualifiedName);
            const compiler::parse::QualType memQt = fld.type.canonicalType.isValid()
                ? fld.type.canonicalType
                : self.tu_->typeSystem->internLegacyType(fld.type);
            mpT.canonicalType                     = self.tu_->typeSystem->getMemberPointerTo(clsQt, memQt);
        }
        unary->richType     = mpT;
        unary->inferredType = compiler::parse::TypeKind::Int64;
        outHandled          = true;
        return true;
    }

    static bool tryResolveMemberPtrMethod(Sema& self, compiler::parse::UnaryExpr* unary,
        compiler::parse::QualifiedRefExpr* qref, compiler::parse::StructDecl* sd, bool& outHandled)
    {
        for (compiler::parse::FunctionDecl* m : sd->methods) {
            if ((m == nullptr) || m->isStatic || m->isConstructor || m->isDestructor || (m->name != qref->name)) {
                continue;
            }
            outHandled = true;
            if (!checkConstevalAddrOf(self, unary, m)) {
                return false;
            }
            qref->resolvedQualifiedName = sd->qualifiedName + "::" + m->name;
            qref->resolvedFuncDecl      = m;
            compiler::parse::Type mpT   = buildMemberFnPtrType(self, sd, m);
            qref->richType              = mpT;
            qref->inferredType          = compiler::parse::TypeKind::Int64;
            unary->richType             = mpT;
            unary->inferredType         = compiler::parse::TypeKind::Int64;
            return true;
        }
        outHandled = false;
        return true;
    }

    static compiler::parse::Type buildMemberFnPtrType(
        const Sema& self, const compiler::parse::StructDecl* sd, const compiler::parse::FunctionDecl* m)
    {
        compiler::parse::Type mpT;
        mpT.base       = compiler::parse::BaseTypeKind::MemberPointer;
        mpT.structName = sd->qualifiedName;
        if ((self.tu_ == nullptr) || (self.tu_->typeSystem == nullptr)) {
            return mpT;
        }
        const compiler::parse::QualType clsQt = self.tu_->typeSystem->getRecordType(sd->qualifiedName);
        const compiler::parse::QualType retQt = m->returnRichType.canonicalType.isValid()
            ? m->returnRichType.canonicalType
            : self.tu_->typeSystem->internLegacyType(m->returnRichType);
        std::vector<compiler::parse::QualType> paramQts;
        paramQts.reserve(m->params.size());
        for (const compiler::parse::ParamDecl& p : m->params) {
            paramQts.push_back(p.richType.canonicalType.isValid() ? p.richType.canonicalType
                                                                  : self.tu_->typeSystem->internLegacyType(p.richType));
        }
        const compiler::parse::QualType fnQt = self.tu_->typeSystem->getFunctionType(retQt, paramQts, m->isVariadic);
        mpT.canonicalType                    = self.tu_->typeSystem->getMemberPointerTo(clsQt, fnQt);
        return mpT;
    }

    static bool tryResolveMemberPointerAddrOf(Sema& self, compiler::parse::UnaryExpr* unary, bool& outHandled)
    {
        outHandled = false;
        auto* qref = dynamic_cast<compiler::parse::QualifiedRefExpr*>(unary->operand);
        if (qref == nullptr) {
            return true;
        }
        if (!resolveQRefDecltypeScope(self, qref)) {
            outHandled = true;
            return false;
        }
        std::string clsName;
        for (size_t i = 0; i < qref->scopes.size(); ++i) {
            if (i > 0) {
                clsName.append("::");
            }
            clsName.append(qref->scopes[i]);
        }
        std::string resolvedCls = clsName;
        if (!self.structs_.contains(resolvedCls)) {
            self.scopeGraph_.resolveTypeName(clsName, self.activeNamespaces_, self.blockUsings_, resolvedCls);
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(resolvedCls);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return true;
        }
        if (tryResolveMemberPtrData(self, unary, qref, sit->second, outHandled) && outHandled) {
            return true;
        }
        return tryResolveMemberPtrMethod(self, unary, qref, sit->second, outHandled);
    }
};

namespace detail {

bool analyzeDeclRefExpr(Sema& self, compiler::parse::DeclRefExpr* ref)
{
    return SemaAccess<SemaCoreExpr2LocalTag>::analyzeDeclRefExpr(self, ref);
}

bool analyzeQualifiedRefExpr(Sema& self, compiler::parse::QualifiedRefExpr* qref)
{
    return SemaAccess<SemaCoreExpr2LocalTag>::analyzeQualifiedRefExpr(self, qref);
}

bool checkConstevalAddrOf(Sema& self, const compiler::parse::UnaryExpr* unary, compiler::parse::FunctionDecl* targetFn)
{
    return SemaAccess<SemaCoreExpr2LocalTag>::checkConstevalAddrOf(self, unary, targetFn);
}

bool tryResolveMemberPointerAddrOf(Sema& self, compiler::parse::UnaryExpr* unary, bool& outHandled)
{
    return SemaAccess<SemaCoreExpr2LocalTag>::tryResolveMemberPointerAddrOf(self, unary, outHandled);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
