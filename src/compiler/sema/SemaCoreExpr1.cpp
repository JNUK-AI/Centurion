/**
 * @file SemaCoreExpr1.cpp
 * @brief Expression analysis helpers for expression analysis (part 1 of 6).
 */
#include "SemaCoreCallInternal.hpp"
#include "SemaCoreExprInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreExpr1LocalTag { };

template <> struct SemaAccess<SemaCoreExpr1LocalTag> {
    static bool analyzeIntLiteral(compiler::parse::IntLiteralExpr* lit)
    {
        if ((lit->richType.base == compiler::parse::BaseTypeKind::Int8)
            || (lit->richType.base == compiler::parse::BaseTypeKind::Char8)
            || (lit->richType.base == compiler::parse::BaseTypeKind::Char16)
            || (lit->richType.base == compiler::parse::BaseTypeKind::Char32)
            || (lit->richType.base == compiler::parse::BaseTypeKind::Wchar)) {
            lit->inferredType = compiler::parse::TypeKind::Int32;
            return true;
        }
        compiler::parse::Type t {};
        if (lit->is64Bit) {
            t.base = lit->isUnsigned ? compiler::parse::BaseTypeKind::UInt64 : compiler::parse::BaseTypeKind::Int64;
            t.isLongLong = lit->isLongLong;
        } else {
            t.base = lit->isUnsigned ? compiler::parse::BaseTypeKind::UInt32 : compiler::parse::BaseTypeKind::Int32;
        }
        lit->richType     = t;
        lit->inferredType = t.toTypeKind();
        return true;
    }

    static bool analyzeStringLiteral(compiler::parse::StringLiteralExpr* lit)
    {
        compiler::parse::Type t {};
        switch (lit->encodingKind) {
        case 1:
            t.base = compiler::parse::BaseTypeKind::Char8;
            break;
        case 2:
            t.base = compiler::parse::BaseTypeKind::Char16;
            break;
        case 3:
            t.base = compiler::parse::BaseTypeKind::Char32;
            break;
        case 4:
            t.base = compiler::parse::BaseTypeKind::Wchar;
            break;
        default:
            t.base = compiler::parse::BaseTypeKind::Int8;
            break;
        }
        t.pointerDepth    = 1;
        t.isPointeeConst  = true;
        lit->richType     = t;
        lit->inferredType = compiler::parse::TypeKind::Int64;
        return true;
    }

    static bool coerceInitListStructFields(
        Sema& self, compiler::parse::InitListExpr* init, const compiler::parse::Type& t)
    {
        if ((t.base != compiler::parse::BaseTypeKind::Struct) || t.isPointer() || t.isReference || t.isArray()
            || self.overloads_.contains(t.structName + "::__ctor")) {
            return true;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(t.structName);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return true;
        }
        const compiler::parse::StructDecl* sd = sit->second;
        for (size_t i = 0; i < init->elements.size(); ++i) {
            const compiler::parse::StructField* fPtr = findInitListField(init, sd, i);
            if ((fPtr != nullptr) && (init->elements[i] != nullptr)
                && !self.coerceAggregateElem(init->elements[i], fPtr->type)) {
                return false;
            }
        }
        return true;
    }

    static const compiler::parse::StructField* findInitListField(
        const compiler::parse::InitListExpr* init, const compiler::parse::StructDecl* sd, size_t i)
    {
        if ((i < init->designators.size()) && !init->designators[i].empty()) {
            for (const compiler::parse::StructField& f : sd->fields) {
                if (f.name == init->designators[i]) {
                    return &f;
                }
            }
            return nullptr;
        }
        return (i < sd->fields.size()) ? &sd->fields[i] : nullptr;
    }

    static bool analyzeInitListExpr(Sema& self, compiler::parse::InitListExpr* init)
    {
        init->resolvedCtorDecl = nullptr;
        if (init->richType.base == compiler::parse::BaseTypeKind::Auto) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, init->location, "decltype(auto) initializer");
            return false;
        }
        for (compiler::parse::Expr* elem : init->elements) {
            if (!self.analyzeExpr(elem)) {
                return false;
            }
        }
        if (init->typeName.empty()) {
            init->inferredType = init->richType.toTypeKind();
            return true;
        }
        compiler::parse::Type t {};
        t.base                            = compiler::parse::BaseTypeKind::Struct;
        t.structName                      = init->typeName;
        t.templateArgs                    = init->templateArgs;
        std::vector<std::string> searchNs = self.activeNamespaces_;
        if (!self.activeStruct_.empty()
            && (std::find(searchNs.begin(), searchNs.end(), self.activeStruct_) == searchNs.end())) {
            searchNs.push_back(self.activeStruct_);
        }
        t = self.resolveType(t, searchNs);
        if (!self.structs_.contains(t.structName) && init->templateArgs.empty()
            && self.isClassTemplateName(init->typeName, searchNs)) {
            const std::string deducedClass = self.deduceClassTemplateArgs(init->typeName, init->elements, searchNs);
            if (!deducedClass.empty()) {
                t.structName = deducedClass;
            }
        }
        init->richType            = t;
        init->inferredType        = t.toTypeKind();
        const std::string ctorKey = t.structName + "::__ctor";
        if ((t.base == compiler::parse::BaseTypeKind::Struct) && !t.isPointer() && !t.isReference && !t.isArray()
            && (self.overloads_.contains(ctorKey) || detail::hasTemplateCtorForKey(self, ctorKey))) {
            return detail::resolveNamedInitListCtor(self, init, t);
        }
        return coerceInitListStructFields(self, init, t);
    }

    static compiler::parse::Type findAwaitResumeReturn(
        const Sema& self, const std::string& awaiterName, compiler::parse::Type fallback)
    {
        const decltype((self.structs_).end()) ait = self.structs_.find(awaiterName);
        if ((ait == self.structs_.end()) || (ait->second == nullptr)) {
            return fallback;
        }
        for (const compiler::parse::FunctionDecl* am : ait->second->methods) {
            if ((am != nullptr) && (am->name == "await_resume")) {
                return am->returnRichType;
            }
        }
        return fallback;
    }

    static bool analyzeCoYieldExpr(Sema& self, compiler::parse::CoYieldExpr* cy)
    {
        if (self.activeFuncDecl_ == nullptr) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::InvalidCoroutine, cy->location, "coroutine outside function");
            return false;
        }
        if ((cy->value != nullptr) && !self.analyzeExpr(cy->value)) {
            return false;
        }
        compiler::parse::Type resultType = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
        if (!self.activeFuncDecl_->promiseStructName.empty()) {
            const decltype((self.structs_).end()) pit = self.structs_.find(self.activeFuncDecl_->promiseStructName);
            if ((pit != self.structs_.end()) && (pit->second != nullptr)) {
                for (const compiler::parse::FunctionDecl* m : pit->second->methods) {
                    if ((m != nullptr) && (m->name == "yield_value")
                        && (m->returnRichType.base == compiler::parse::BaseTypeKind::Struct)
                        && !m->returnRichType.isPointer()) {
                        resultType = findAwaitResumeReturn(self, m->returnRichType.structName, resultType);
                        break;
                    }
                }
            }
        }
        cy->richType     = resultType;
        cy->inferredType = resultType.toTypeKind();
        return true;
    }

    static bool resolveAwaitTransform(
        Sema& self, compiler::parse::CoAwaitExpr* ca, compiler::parse::Type& awaitableType)
    {
        if (self.activeFuncDecl_->promiseStructName.empty() || (ca->operand == nullptr)) {
            return true;
        }
        const std::string atKey = self.activeFuncDecl_->promiseStructName + "::await_transform";
        if (!self.overloads_.contains(atKey)) {
            return true;
        }
        bool atAmbig = false;
        const Sema::FunctionSignature* sig
            = self.resolveOverload(atKey, { ca->operand->richType }, false, ca->location, atAmbig);
        if (atAmbig) {
            return false;
        }
        if ((sig != nullptr) && (sig->decl != nullptr)) {
            ca->awaitTransformDecl = sig->decl;
            if (!detail::deduceAutoReturn(self, ca->awaitTransformDecl, true, true)) {
                return false;
            }
            awaitableType = ca->awaitTransformDecl->returnRichType;
        }
        return true;
    }

    static compiler::parse::Type resolveAwaitableResultType(
        const Sema& self, const compiler::parse::Type& awaitableType)
    {
        const compiler::parse::Type voidT = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
        if ((awaitableType.base != compiler::parse::BaseTypeKind::Struct) || awaitableType.isPointer()) {
            return voidT;
        }
        std::string awaiterName                   = awaitableType.structName;
        const decltype((self.structs_).end()) ait = self.structs_.find(awaiterName);
        if ((ait != self.structs_.end()) && (ait->second != nullptr)) {
            for (const compiler::parse::FunctionDecl* m : ait->second->methods) {
                if ((m != nullptr) && (m->name == "operator co_await")
                    && (m->returnRichType.base == compiler::parse::BaseTypeKind::Struct)
                    && !m->returnRichType.isPointer()) {
                    awaiterName = m->returnRichType.structName;
                    break;
                }
            }
        }
        return findAwaitResumeReturn(self, awaiterName, voidT);
    }

    static bool analyzeCoAwaitExpr(Sema& self, compiler::parse::CoAwaitExpr* ca)
    {
        if (self.activeFuncDecl_ == nullptr) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::InvalidCoroutine, ca->location, "coroutine outside function");
            return false;
        }
        if ((ca->operand != nullptr) && !self.analyzeExpr(ca->operand)) {
            return false;
        }
        compiler::parse::Type awaitableType = (ca->operand != nullptr)
            ? ca->operand->richType
            : compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
        if (!resolveAwaitTransform(self, ca, awaitableType)) {
            return false;
        }
        const compiler::parse::Type resultType = resolveAwaitableResultType(self, awaitableType);
        ca->richType                           = resultType;
        ca->inferredType                       = resultType.toTypeKind();
        return true;
    }

    static bool analyzeThisExpr(Sema& self, compiler::parse::ThisExpr* te)
    {
        compiler::parse::Type found {};
        if (!self.lookupVar("this", found)) {
            const compiler::parse::FunctionDecl* fn = self.activeFuncDecl_;
            if (self.activeStruct_.empty()
                || ((fn != nullptr) && !fn->params.empty() && fn->params.front().isExplicitObject)) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::UndeclaredIdentifier, te->location, "this");
                return false;
            }
            found.base         = compiler::parse::BaseTypeKind::Struct;
            found.structName   = self.activeStruct_;
            found.pointerDepth = 1;
        }
        te->richType     = found;
        te->inferredType = compiler::parse::TypeKind::Int64;
        return true;
    }

    static void recordDeclRefGlobalName(const Sema& self, compiler::parse::DeclRefExpr* ref)
    {
        using itIter = decltype((self.scopes_).rbegin());
        for (itIter it = self.scopes_.rbegin(); it != self.scopes_.rend(); ++it) {
            if (it->contains(ref->name)) {
                return;
            }
        }
        if (self.globals_.contains(ref->name)) {
            return;
        }
        if (!self.activeStruct_.empty() && self.globals_.contains(self.activeStruct_ + "::" + ref->name)) {
            ref->resolvedGlobalName = self.activeStruct_ + "::" + ref->name;
            return;
        }
        for (size_t n = self.activeNamespaces_.size(); n > 0; --n) {
            std::string prefix;
            for (size_t i = 0; i < n; ++i) {
                prefix.append(self.activeNamespaces_[i]);
                prefix.append("::");
            }
            if (self.globals_.contains(prefix + ref->name)) {
                ref->resolvedGlobalName = prefix + ref->name;
                return;
            }
        }
    }

    static bool applyOwnerEnumType(const Sema& self, const std::string& key, compiler::parse::Type& constT)
    {
        const decltype((self.unscopedEnumeratorOwners_).end()) oit = self.unscopedEnumeratorOwners_.find(key);
        if (oit == self.unscopedEnumeratorOwners_.end()) {
            return false;
        }
        const decltype((self.enums_).end()) eit = self.enums_.find(oit->second);
        if ((eit == self.enums_.end()) || (eit->second == nullptr) || eit->second->name.empty()) {
            return false;
        }
        constT                    = eit->second->underlyingType;
        constT.base               = compiler::parse::BaseTypeKind::Enum;
        constT.enumUnderlyingBase = eit->second->underlyingType.base;
        constT.structName         = oit->second;
        return true;
    }

    static compiler::parse::Type resolveDeclRefConstantType(const Sema& self, const std::string& name)
    {
        compiler::parse::Type constT = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int64);
        std::string sgKey;
        if (self.scopeGraph_.resolveValueOrConstantName(name, self.activeNamespaces_, self.blockUsings_, sgKey)) {
            const size_t sep = sgKey.rfind("::");
            if (sep != std::string::npos) {
                const std::string enumQName             = sgKey.substr(0, sep);
                const decltype((self.enums_).end()) eit = self.enums_.find(enumQName);
                if ((eit != self.enums_.end()) && (eit->second != nullptr)) {
                    constT                    = eit->second->underlyingType;
                    constT.base               = compiler::parse::BaseTypeKind::Enum;
                    constT.enumUnderlyingBase = eit->second->underlyingType.base;
                    constT.structName         = enumQName;
                    return constT;
                }
            }
        }
        if ((!sgKey.empty() && applyOwnerEnumType(self, sgKey, constT))
            || (!self.activeStruct_.empty() && applyOwnerEnumType(self, self.activeStruct_ + "::" + name, constT))) {
            return constT;
        }
        if (!sgKey.empty()) {
            const decltype((self.globals_).end()) sgit = self.globals_.find(sgKey);
            if (sgit != self.globals_.end()) {
                return sgit->second;
            }
        }
        for (size_t n = self.activeNamespaces_.size(); n > 0; --n) {
            std::string prefix;
            for (size_t i = 0; i < n; ++i) {
                prefix.append(self.activeNamespaces_[i]);
                prefix.append("::");
            }
            if (applyOwnerEnumType(self, prefix + name, constT)) {
                return constT;
            }
        }
        applyOwnerEnumType(self, name, constT);
        return constT;
    }

    static bool tryResolveDeclRefMember(Sema& self, compiler::parse::DeclRefExpr* ref, bool& outResolved)
    {
        outResolved = false;
        if (self.activeStruct_.empty()) {
            return true;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(self.activeStruct_);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return true;
        }
        compiler::parse::StructField fld;
        bool ambig = false;
        if (self.resolveFieldLookup(sit->second, ref->name, fld, ambig)) {
            outResolved = true;
            if (!self.checkMemberAccess(fld.ownerStruct, fld.access, ref->location, ref->name)) {
                return false;
            }
            ref->richType     = fld.type;
            ref->inferredType = fld.type.toTypeKind();
            ref->isLValue     = !fld.type.isArray();
            return true;
        }
        if (ambig) {
            outResolved = true;
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::AmbiguousMember, ref->location, ref->name);
            return false;
        }
        compiler::parse::Type encThisT {};
        if (self.activeStruct_.starts_with("__lambda_") && self.lookupVar("__enclosing_this", encThisT)
            && encThisT.isPointer() && (encThisT.base == compiler::parse::BaseTypeKind::Struct)) {
            const decltype((self.structs_).end()) esit = self.structs_.find(encThisT.structName);
            if ((esit != self.structs_.end()) && (esit->second != nullptr)
                && self.resolveFieldLookup(esit->second, ref->name, fld, ambig)) {
                outResolved = true;
                if (!self.checkMemberAccess(fld.ownerStruct, fld.access, ref->location, ref->name)) {
                    return false;
                }
                ref->richType     = fld.type;
                ref->inferredType = fld.type.toTypeKind();
                ref->isLValue     = !fld.type.isArray();
                return true;
            }
            if (ambig) {
                outResolved = true;
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::AmbiguousMember, ref->location, ref->name);
                return false;
            }
        }
        const std::string staticKey                = self.activeStruct_ + "::" + ref->name;
        const decltype((self.globals_).end()) sgit = self.globals_.find(staticKey);
        if (sgit != self.globals_.end()) {
            outResolved             = true;
            ref->richType           = sgit->second;
            ref->inferredType       = sgit->second.toTypeKind();
            ref->isLValue           = !sgit->second.isArray();
            ref->resolvedGlobalName = staticKey;
        }
        return true;
    }

    static bool setDeclRefFuncPtr(const Sema& self, compiler::parse::DeclRefExpr* ref, const std::string& fnKey)
    {
        const decltype((self.overloads_).end()) ovIt = self.overloads_.find(fnKey);
        if ((ovIt == self.overloads_.end()) || ovIt->second.empty()) {
            return false;
        }
        compiler::parse::Type fnPtrT;
        fnPtrT.base         = compiler::parse::BaseTypeKind::Void;
        fnPtrT.pointerDepth = 1;
        if ((ovIt->second.size() == 1u) && (self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr)) {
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
        ref->richType     = fnPtrT;
        ref->inferredType = compiler::parse::TypeKind::Int64;
        ref->isLValue     = false;
        return true;
    }

    static std::string joinUsingScopes(const compiler::parse::UsingDecl* ud, bool includeName)
    {
        std::string nsTarget;
        for (const std::string& seg : ud->scopes) {
            if (!nsTarget.empty()) {
                nsTarget.append("::");
            }
            nsTarget.append(seg);
        }
        if (includeName) {
            if (!nsTarget.empty()) {
                nsTarget.append("::");
            }
            nsTarget.append(ud->name);
        }
        return nsTarget;
    }

    static bool matchDeclRefFuncInUsing(
        const Sema& self, const compiler::parse::UsingDecl* ud, compiler::parse::DeclRefExpr* ref)
    {
        if (ud == nullptr) {
            return false;
        }
        if (ud->isDirective && !ud->name.empty()) {
            return setDeclRefFuncPtr(self, ref, joinUsingScopes(ud, true) + "::" + ref->name);
        }
        if (!ud->isDirective && !ud->isNamespaceAlias && !ud->isEnum && (ud->name == ref->name)
            && !ud->scopes.empty()) {
            return setDeclRefFuncPtr(self, ref, joinUsingScopes(ud, false) + "::" + ref->name);
        }
        return false;
    }

    static bool tryResolveDeclRefFuncInUsings(const Sema& self, compiler::parse::DeclRefExpr* ref)
    {
        using itIter = decltype((self.blockUsings_).rbegin());
        for (itIter it = self.blockUsings_.rbegin(); it != self.blockUsings_.rend(); ++it) {
            for (const compiler::parse::UsingDecl* ud : *it) {
                if (matchDeclRefFuncInUsing(self, ud, ref)) {
                    return true;
                }
            }
        }
        const std::string suffix = "::" + ref->name;
        for (const auto& [ovKey, ovList] : self.overloads_) {
            if (!ovList.empty() && (ovKey.size() > suffix.size())
                && (ovKey.compare(ovKey.size() - suffix.size(), suffix.size(), suffix) == 0)
                && (ovKey.find("__anon_ns_") == 0) && setDeclRefFuncPtr(self, ref, ovKey)) {
                return true;
            }
        }
        return false;
    }

    static bool tryResolveDeclRefFunc(const Sema& self, compiler::parse::DeclRefExpr* ref)
    {
        if (setDeclRefFuncPtr(self, ref, ref->name)) {
            return true;
        }
        for (size_t n = self.activeNamespaces_.size(); n > 0; --n) {
            std::string prefix;
            if (self.activeNamespaces_[n - 1].find("::") != std::string::npos) {
                prefix = self.activeNamespaces_[n - 1];
            } else {
                for (size_t i = 0; i < n; ++i) {
                    if (i > 0) {
                        prefix.append("::");
                    }
                    prefix.append(self.activeNamespaces_[i]);
                }
            }
            if (setDeclRefFuncPtr(self, ref, prefix + "::" + ref->name)) {
                return true;
            }
        }
        std::vector<compiler::parse::FunctionDecl*> sgFns;
        self.scopeGraph_.collectUnqualifiedFunctions(ref->name, self.activeNamespaces_, self.blockUsings_, sgFns);
        for (const compiler::parse::FunctionDecl* fn : sgFns) {
            if ((fn != nullptr) && setDeclRefFuncPtr(self, ref, fn->qualifiedName)) {
                return true;
            }
        }
        return tryResolveDeclRefFuncInUsings(self, ref);
    }
};

namespace detail {

bool analyzeCoAwaitExpr(Sema& self, compiler::parse::CoAwaitExpr* ca)
{
    return SemaAccess<SemaCoreExpr1LocalTag>::analyzeCoAwaitExpr(self, ca);
}

bool analyzeCoYieldExpr(Sema& self, compiler::parse::CoYieldExpr* cy)
{
    return SemaAccess<SemaCoreExpr1LocalTag>::analyzeCoYieldExpr(self, cy);
}

bool analyzeInitListExpr(Sema& self, compiler::parse::InitListExpr* init)
{
    return SemaAccess<SemaCoreExpr1LocalTag>::analyzeInitListExpr(self, init);
}

bool analyzeIntLiteral(compiler::parse::IntLiteralExpr* lit)
{
    return SemaAccess<SemaCoreExpr1LocalTag>::analyzeIntLiteral(lit);
}

bool analyzeStringLiteral(compiler::parse::StringLiteralExpr* lit)
{
    return SemaAccess<SemaCoreExpr1LocalTag>::analyzeStringLiteral(lit);
}

bool analyzeThisExpr(Sema& self, compiler::parse::ThisExpr* te)
{
    return SemaAccess<SemaCoreExpr1LocalTag>::analyzeThisExpr(self, te);
}

bool applyOwnerEnumType(const Sema& self, const std::string& key, compiler::parse::Type& constT)
{
    return SemaAccess<SemaCoreExpr1LocalTag>::applyOwnerEnumType(self, key, constT);
}

std::string joinUsingScopes(const compiler::parse::UsingDecl* ud, bool includeName)
{
    return SemaAccess<SemaCoreExpr1LocalTag>::joinUsingScopes(ud, includeName);
}

void recordDeclRefGlobalName(const Sema& self, compiler::parse::DeclRefExpr* ref)
{
    SemaAccess<SemaCoreExpr1LocalTag>::recordDeclRefGlobalName(self, ref);
}

compiler::parse::Type resolveDeclRefConstantType(const Sema& self, const std::string& name)
{
    return SemaAccess<SemaCoreExpr1LocalTag>::resolveDeclRefConstantType(self, name);
}

bool tryResolveDeclRefFunc(const Sema& self, compiler::parse::DeclRefExpr* ref)
{
    return SemaAccess<SemaCoreExpr1LocalTag>::tryResolveDeclRefFunc(self, ref);
}

bool tryResolveDeclRefMember(Sema& self, compiler::parse::DeclRefExpr* ref, bool& outResolved)
{
    return SemaAccess<SemaCoreExpr1LocalTag>::tryResolveDeclRefMember(self, ref, outResolved);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
