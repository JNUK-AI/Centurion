/**
 * @file SemaCoreAnalyse1.cpp
 * @brief Translation-unit declaration and template registration helpers for translation-unit analysis (part 1 of 5).
 */
#include "SemaCoreAnalyseInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreAnalyse1LocalTag { };

template <> struct SemaAccess<SemaCoreAnalyse1LocalTag> {
    using AnalyzeState = detail::AnalyzeState;
    using OdrState     = detail::OdrState;

    static std::vector<std::string> extractEnclosingNs(const std::string& qname)
    {
        std::vector<std::string> ns;
        size_t pos = 0;
        while (true) {
            const size_t sep = qname.find("::", pos);
            if (sep == std::string::npos) {
                break;
            }
            if (sep > pos) {
                ns.push_back(qname.substr(pos, sep - pos));
            }
            pos = sep + 2;
        }
        return ns;
    }

    static bool hasTemplateIdPart(const compiler::parse::Type& t)
    {
        return t.hasTemplateArgs || !t.templateArgs.empty() || !t.memberTypeName.empty();
    }

    static void resetSemaState(Sema& self, compiler::parse::TranslationUnit* tu)
    {
        self.tu_ = std::exchange(tu, nullptr);
        self.functions_.clear();
        self.overloads_.clear();
        self.globals_.clear();
        self.constants_.clear();
        self.unscopedEnumeratorOwners_.clear();
        self.constValues_.clear();
        self.localConstValues_.clear();
        self.aliases_.clear();
        self.pendingAliases_.clear();
        self.structs_.clear();
        self.enums_.clear();
        self.concepts_.clear();
        self.analyzedFunctions_.clear();
        self.lambdaCounter_ = 0;
        self.templates_.clear();
        self.indexedFuncTemplateCount_ = 0u;
        self.funcTemplatesByName_.clear();
        self.scopes_.clear();
        self.blockUsings_.clear();
        self.scopeGraph_.clear();
        self.activeNamespaces_.clear();
        self.activeStruct_.clear();
        self.activeFunction_.clear();
        self.activeFuncDecl_     = nullptr;
        self.loopDepth_          = 0;
        self.inConstEvalContext_ = false;
        self.laidOutStructs_.clear();
        self.declaredOwnFields_.clear();
        self.instantiatingStructs_.clear();
        self.deferredRelayoutDependents_.clear();
        // @satisfies REQ-CPP23-13.8-02-L01
        self.constraintSatisfactionCache_.clear();
        self.activeConstraints_.clear();
        self.constraintEvalDepth_ = 0u;
    }

    static bool isPrimaryStructDef(const compiler::parse::TemplateDecl* tmpl)
    {
        return (tmpl->templatedStruct != nullptr) && !tmpl->templatedStruct->isForwardDecl
            && !tmpl->isExplicitSpecialization && !tmpl->isPartialSpecialization;
    }

    static void mergeForwardTemplateDefaults(const Sema& self, compiler::parse::TemplateDecl* tmpl)
    {
        compiler::parse::TemplateDecl* target = std::exchange(tmpl, nullptr);
        for (compiler::parse::TemplateDecl* prev : self.templates_) {
            if ((prev->templatedStruct == nullptr) || !prev->templatedStruct->isForwardDecl
                || prev->isExplicitSpecialization || prev->isPartialSpecialization
                || (prev->qualifiedName != target->qualifiedName) || (prev->params.size() != target->params.size())) {
                continue;
            }
            for (size_t pi = 0; pi < target->params.size(); ++pi) {
                if (!target->params[pi].hasDefault && prev->params[pi].hasDefault) {
                    target->params[pi].hasDefault  = true;
                    target->params[pi].defaultType = prev->params[pi].defaultType;
                    target->params[pi].defaultExpr = prev->params[pi].defaultExpr;
                }
            }
        }
    }

    static bool sameFuncTemplateParams(
        const compiler::parse::TemplateDecl* prev, const compiler::parse::TemplateDecl* tmpl)
    {
        // [temp.over.link] A constrained declaration cannot replace an unconstrained fallback.
        if ((prev->requiresClause == nullptr) != (tmpl->requiresClause == nullptr)) {
            return false;
        }
        for (size_t ti = 0; ti < tmpl->params.size(); ++ti) {
            const compiler::parse::TemplateParam& tpA = prev->params[ti];
            const compiler::parse::TemplateParam& tpB = tmpl->params[ti];
            if ((tpA.isTypeParam != tpB.isTypeParam) || (tpA.isTemplateTemplate != tpB.isTemplateTemplate)
                || (tpA.isAutoNTTP != tpB.isAutoNTTP) || (tpA.isParameterPack != tpB.isParameterPack)
                || (!tpA.isTypeParam && !tpA.isTemplateTemplate && !(tpA.nonType == tpB.nonType))) {
                return false;
            }
        }
        for (size_t pi = 0; pi < tmpl->templatedFunction->params.size(); ++pi) {
            if (!(prev->templatedFunction->params[pi].richType == tmpl->templatedFunction->params[pi].richType)) {
                return false;
            }
        }
        return true;
    }

    static bool matchesPrimaryFuncTemplate(
        const compiler::parse::TemplateDecl* prev, const compiler::parse::TemplateDecl* tmpl)
    {
        return (prev != nullptr) && (prev->templatedFunction != nullptr) && !prev->isExplicitSpecialization
            && !prev->isPartialSpecialization && (prev->qualifiedName == tmpl->qualifiedName)
            && (prev->params.size() == tmpl->params.size())
            && (prev->templatedFunction->params.size() == tmpl->templatedFunction->params.size());
    }

    static bool isDupDeclOnlyFuncTemplate(const Sema& self, const compiler::parse::TemplateDecl* tmpl)
    {
        if ((tmpl->templatedFunction == nullptr) || !tmpl->templatedFunction->isDeclarationOnly
            || tmpl->isExplicitSpecialization || tmpl->isPartialSpecialization) {
            return false;
        }
        for (const compiler::parse::TemplateDecl* prev : self.templates_) {
            if (matchesPrimaryFuncTemplate(prev, tmpl) && sameFuncTemplateParams(prev, tmpl)) {
                return true;
            }
        }
        return false;
    }

    static bool registerConceptsAndTemplates(Sema& self, AnalyzeState& st)
    {
        for (compiler::parse::ConceptDecl* cd : self.tu_->concepts) {
            self.concepts_[cd->qualifiedName] = cd;
            if ((cd->name != cd->qualifiedName) && !self.concepts_.contains(cd->name)) {
                self.concepts_[cd->name] = cd;
            }
        }
        for (compiler::parse::TemplateDecl* tmpl : self.tu_->templates) {
            if (!registerSingleTemplate(self, tmpl, st)) {
                return false;
            }
        }
        return true;
    }

    static bool registerSingleTemplate(Sema& self, compiler::parse::TemplateDecl* tmpl, AnalyzeState& st)
    {
        if (isPrimaryStructDef(tmpl)) {
            if (!st.seenPrimaryStructTmpls.insert(tmpl->qualifiedName).second) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::DuplicateDeclaration, tmpl->location, tmpl->qualifiedName);
                return false;
            }
            mergeForwardTemplateDefaults(self, tmpl);
        }
        if ((tmpl->templatedVar != nullptr) && !tmpl->isExplicitSpecialization && !tmpl->isPartialSpecialization
            && !st.seenPrimaryVarTmpls.insert(tmpl->qualifiedName).second) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::DuplicateDeclaration, tmpl->location, tmpl->qualifiedName);
            return false;
        }
        if ((tmpl->templatedFunction != nullptr) && !tmpl->specializationArgs.empty()) {
            // [temp.expl.spec] Only primary templates enter overload deduction.
            if (!tmpl->isExplicitSpecialization) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::DeductionFailure, tmpl->location, tmpl->name);
                return false;
            }
            return true;
        }
        if (isDupDeclOnlyFuncTemplate(self, tmpl)) {
            return true;
        }
        self.templates_.push_back(tmpl);
        return true;
    }

    static void registerEnumeratorConstants(Sema& self, const compiler::parse::EnumDecl* ed)
    {
        for (const auto& [ename, eval] : ed->enumerators) {
            self.constants_[ed->qualifiedName + "::" + ename] = eval;
            const size_t sep                                  = ed->qualifiedName.rfind("::");
            if (ed->isScoped) {
                if (sep != std::string::npos) {
                    self.constants_[ed->qualifiedName.substr(0, sep) + "::" + ename] = eval;
                }
                continue;
            }
            // [ISO/IEC 14882:2024 §9.7.1] Unscoped enumerators are visible in the enclosing scope.
            self.constants_[ename] = eval;
            if (!ed->qualifiedName.empty() && !self.unscopedEnumeratorOwners_.contains(ename)) {
                self.unscopedEnumeratorOwners_[ename] = ed->qualifiedName;
            }
            if (sep != std::string::npos) {
                const std::string encKey               = ed->qualifiedName.substr(0, sep) + "::" + ename;
                self.constants_[encKey]                = eval;
                self.unscopedEnumeratorOwners_[encKey] = ed->qualifiedName;
            }
        }
    }

    static bool registerSingleEnum(Sema& self, compiler::parse::EnumDecl* ed, AnalyzeState& st)
    {
        if (!ed->name.empty() && !ed->enumerators.empty() && !st.seenEnumDefs.insert(ed->qualifiedName).second) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::DuplicateDeclaration, ed->location, ed->qualifiedName);
            return false;
        }
        const decltype((self.enums_).end()) prevEit = self.enums_.find(ed->qualifiedName);
        if ((prevEit == self.enums_.end()) || (prevEit->second == nullptr)
            || (prevEit->second->enumerators.empty() && !ed->enumerators.empty())) {
            self.enums_[ed->qualifiedName] = ed;
        }
        if ((ed->name != ed->qualifiedName) && !self.enums_.contains(ed->name)) {
            self.enums_[ed->name] = ed;
        }
        registerEnumeratorConstants(self, ed);
        return true;
    }

    static bool registerEnumsAndStructs(Sema& self, AnalyzeState& st)
    {
        for (compiler::parse::EnumDecl* ed : self.tu_->enums) {
            if (!registerSingleEnum(self, ed, st)) {
                return false;
            }
        }
        for (compiler::parse::StructDecl* sd : self.tu_->structs) {
            if (!registerSingleStruct(self, sd, st)) {
                return false;
            }
        }
        return true;
    }

    static void storeStructEntry(Sema& self, const std::string& key, compiler::parse::StructDecl* sd)
    {
        compiler::parse::StructDecl* decl        = std::exchange(sd, nullptr);
        const decltype((self.structs_).end()) it = self.structs_.find(key);
        if ((it == self.structs_.end()) || (it->second == nullptr)
            || (it->second->isForwardDecl && !decl->isForwardDecl)) {
            self.structs_[key] = decl;
        }
    }

    static bool registerSingleStruct(Sema& self, compiler::parse::StructDecl* sd, AnalyzeState& st)
    {
        if (!sd->isTemplateInstantiation && !sd->name.empty() && !sd->isForwardDecl) {
            const decltype((st.seenStructDefs).end()) prevIt = st.seenStructDefs.find(sd->qualifiedName);
            if ((prevIt != st.seenStructDefs.end()) && (prevIt->second != sd)) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::DuplicateDeclaration, sd->location, sd->qualifiedName);
                return false;
            }
            st.seenStructDefs[sd->qualifiedName] = sd;
            std::unordered_set<std::string> seenFields;
            for (const compiler::parse::StructField& f : sd->fields) {
                if (!f.name.empty() && !seenFields.insert(f.name).second) {
                    self.diagnostics_.emitError(compiler::diag::DiagnosticId::DuplicateDeclaration, sd->location,
                        sd->qualifiedName + "::" + f.name);
                    return false;
                }
            }
        }
        storeStructEntry(self, sd->qualifiedName, sd);
        if (sd->name != sd->qualifiedName) {
            storeStructEntry(self, sd->name, sd);
        }
        return true;
    }

    static bool isUnresolvedAliasType(const Sema& self, const compiler::parse::Type& t)
    {
        if ((t.structName.find("decltype(") != std::string::npos) || (t.structName == "__dependent_failure::decltype")
            || (t.decltypeExpr != nullptr) || (t.base == compiler::parse::BaseTypeKind::Auto)
            || (t.base == compiler::parse::BaseTypeKind::TemplateParam)) {
            return true;
        }
        if (t.canonicalType.isValid() && (self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr)) {
            const compiler::parse::TypeNodeKind kind = self.tu_->typeSystem->kindOf(t.canonicalType);
            return (kind == compiler::parse::TypeNodeKind::Decltype)
                || (kind == compiler::parse::TypeNodeKind::Dependent) || (kind == compiler::parse::TypeNodeKind::Auto);
        }
        return false;
    }

    static bool registerAliasDecl(Sema& self, compiler::parse::TypeAliasDecl* alias, AnalyzeState& st)
    {
        self.pendingAliases_.erase(alias->qualifiedName);
        if (alias->name != alias->qualifiedName) {
            const decltype((self.pendingAliases_).end()) sit = self.pendingAliases_.find(alias->name);
            if ((sit != self.pendingAliases_.end()) && (sit->second == alias)) {
                self.pendingAliases_.erase(sit);
            }
        }
        const compiler::parse::Type resolved
            = self.resolveType(alias->targetType, extractEnclosingNs(alias->qualifiedName));
        const decltype((st.seenAliasDefs).end()) prevIt = st.seenAliasDefs.find(alias->qualifiedName);
        if (prevIt != st.seenAliasDefs.end()) {
            if (!isUnresolvedAliasType(self, prevIt->second) && !isUnresolvedAliasType(self, resolved)
                && !(prevIt->second == resolved)) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::DuplicateDeclaration, alias->location, alias->qualifiedName);
                return false;
            }
        } else {
            st.seenAliasDefs.emplace(alias->qualifiedName, resolved);
        }
        self.aliases_[alias->qualifiedName] = resolved;
        if ((alias->name != alias->qualifiedName) && !self.aliases_.contains(alias->name)) {
            self.aliases_[alias->name] = resolved;
        }
        return true;
    }

    static bool isConstexprPreRegCandidate(const compiler::parse::FunctionDecl* fn)
    {
        if ((fn == nullptr) || fn->isMemberMethod || fn->isConstructor || fn->isDestructor || !fn->isConstexpr
            || hasTemplateIdPart(fn->returnRichType)) {
            return false;
        }
        return std::none_of(fn->params.begin(), fn->params.end(),
            [](const compiler::parse::ParamDecl& p) { return hasTemplateIdPart(p.richType); });
    }

    static void preRegisterConstexprFunc(Sema& self, compiler::parse::FunctionDecl* fn)
    {
        if (!isConstexprPreRegCandidate(fn)) {
            return;
        }
        const std::vector<std::string> fnNs = extractEnclosingNs(fn->qualifiedName);
        const size_t snap                   = self.diagnostics_.snapshot();
        compiler::parse::Type retT          = self.resolveType(fn->returnRichType, fnNs);
        std::vector<compiler::parse::Type> pTypes;
        pTypes.reserve(fn->params.size());
        const bool typesOk = (self.diagnostics_.snapshot() == snap);
        for (const compiler::parse::ParamDecl& p : fn->params) {
            pTypes.push_back(self.resolveType(p.richType, fnNs));
        }
        if ((self.diagnostics_.snapshot() != snap) || !typesOk) {
            self.diagnostics_.restore(snap);
            return;
        }
        fn->returnRichType = retT;
        fn->returnType     = retT.toTypeKind();
        for (size_t pi = 0; pi < fn->params.size(); ++pi) {
            fn->params[pi].richType = pTypes[pi];
            fn->params[pi].type     = pTypes[pi].toTypeKind();
        }
        Sema::FunctionSignature sig {};
        sig.returnType     = retT;
        sig.paramTypes     = std::move(pTypes);
        sig.linkage        = fn->linkage;
        sig.hasBody        = !fn->isDeclarationOnly;
        sig.isConstexpr    = true;
        sig.isMemberMethod = false;
        sig.decl           = fn;
        if (!self.functions_.contains(fn->qualifiedName)) {
            self.functions_.emplace(fn->qualifiedName, sig);
        }
        self.overloads_[fn->qualifiedName].push_back(std::move(sig));
    }

    static bool registerAliasesAndEnums(Sema& self, AnalyzeState& st)
    {
        for (size_t ai = 0; ai < self.tu_->aliases.size(); ++ai) {
            compiler::parse::TypeAliasDecl* alias = self.tu_->aliases[ai];
            if (alias->targetType.hasTemplateArgs || !alias->targetType.templateArgs.empty()
                || !alias->targetType.memberTypeName.empty() || (alias->targetType.decltypeExpr != nullptr)) {
                st.deferredTmplAliases.push_back(alias);
                continue;
            }
            if (!registerAliasDecl(self, alias, st)) {
                return false;
            }
        }
        self.buildScopeGraph();
        const size_t constexprPreRegCount = self.tu_->functions.size();
        for (size_t fi = 0; fi < constexprPreRegCount; ++fi) {
            preRegisterConstexprFunc(self, self.tu_->functions[fi]);
        }
        preRegisterConstexprGlobals(self);
        if (!resolveDeferredAliases(self, st)) {
            return false;
        }
        self.buildScopeGraph();
        resolveEnumUnderlyingTypes(self);
        return true;
    }

    static bool resolveDeferredAliases(Sema& self, AnalyzeState& st)
    {
        for (compiler::parse::TypeAliasDecl* alias : st.deferredTmplAliases) {
            if (alias != nullptr) {
                self.pendingAliases_.emplace(alias->qualifiedName, alias);
                if (alias->name != alias->qualifiedName) {
                    self.pendingAliases_.emplace(alias->name, alias);
                }
            }
        }
        for (compiler::parse::TypeAliasDecl* alias : st.deferredTmplAliases) {
            if (alias == nullptr) {
                continue;
            }
            if (self.aliases_.contains(alias->qualifiedName) && !st.seenAliasDefs.contains(alias->qualifiedName)) {
                st.seenAliasDefs.emplace(alias->qualifiedName, self.aliases_[alias->qualifiedName]);
                continue;
            }
            if (!registerAliasDecl(self, alias, st)) {
                self.pendingAliases_.clear();
                return false;
            }
        }
        self.pendingAliases_.clear();
        return true;
    }

    static void resolveEnumUnderlyingTypes(Sema& self)
    {
        for (size_t ei = 0; ei < self.tu_->enums.size(); ++ei) {
            compiler::parse::EnumDecl* ed = self.tu_->enums[ei];
            ed->underlyingType            = self.resolveType(ed->underlyingType, extractEnclosingNs(ed->qualifiedName));
        }
        for (auto& [aliasKey, aliasType] : self.aliases_) {
            (void)aliasKey;
            if (aliasType.base == compiler::parse::BaseTypeKind::Enum) {
                const decltype((self.enums_).end()) eit = self.enums_.find(aliasType.structName);
                if ((eit != self.enums_.end()) && (eit->second != nullptr)) {
                    aliasType.enumUnderlyingBase = eit->second->underlyingType.base;
                }
            }
        }
    }

    static bool hasDependentLocalField(const compiler::parse::StructDecl* sd)
    {
        if (!sd->qualifiedName.starts_with("__local_") && (sd->qualifiedName.find("::__local_") == std::string::npos)) {
            return false;
        }
        return std::any_of(sd->fields.begin(), sd->fields.end(), [](const compiler::parse::StructField& f) {
            return (f.type.base == compiler::parse::BaseTypeKind::TemplateParam)
                || ((f.type.arrayLength == 0) && (f.type.arrayLengthExpr != nullptr));
        });
    }

    static bool isDependentTemplateNestedStruct(const Sema& self, const compiler::parse::StructDecl* sd)
    {
        if ((sd == nullptr) || sd->isTemplateInstantiation) {
            return false;
        }
        if (hasDependentLocalField(sd)) {
            return true;
        }
        for (const compiler::parse::TemplateDecl* td : self.tu_->templates) {
            if ((td != nullptr) && (td->templatedStruct != nullptr) && !td->templatedStruct->qualifiedName.empty()
                && sd->qualifiedName.starts_with(td->templatedStruct->qualifiedName + "::")) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Pre-evaluate namespace constexpr integral globals before deferred alias resolution.
     * @param self Active semantic analyser state.
     * @satisfies REQ-CPP23-6.5-03-L01
     */
    static void preRegisterConstexprGlobals(Sema& self)
    {
        for (const compiler::parse::GlobalVarDecl* gv : self.tu_->globals) {
            if ((gv != nullptr) && gv->isConstexpr && (gv->initializer != nullptr)) {
                const auto* il = dynamic_cast<const compiler::parse::IntLiteralExpr*>(gv->initializer);
                if (il != nullptr) {
                    self.constants_[gv->qualifiedName] = il->value;
                }
            }
        }
        self.buildScopeGraph();
        for (const compiler::parse::GlobalVarDecl* gv : self.tu_->globals) {
            detail::speculativeEvalConstexprGlobal(self, gv);
        }
        self.buildScopeGraph();
    }
};

namespace detail {

std::vector<std::string> extractEnclosingNs(const std::string& qname)
{
    return SemaAccess<SemaCoreAnalyse1LocalTag>::extractEnclosingNs(qname);
}

bool isDependentTemplateNestedStruct(const Sema& self, const compiler::parse::StructDecl* sd)
{
    return SemaAccess<SemaCoreAnalyse1LocalTag>::isDependentTemplateNestedStruct(self, sd);
}

void preRegisterConstexprGlobals(Sema& self)
{
    SemaAccess<SemaCoreAnalyse1LocalTag>::preRegisterConstexprGlobals(self);
}

bool registerAliasesAndEnums(Sema& self, AnalyzeState& st)
{
    return SemaAccess<SemaCoreAnalyse1LocalTag>::registerAliasesAndEnums(self, st);
}

bool registerConceptsAndTemplates(Sema& self, AnalyzeState& st)
{
    return SemaAccess<SemaCoreAnalyse1LocalTag>::registerConceptsAndTemplates(self, st);
}

bool registerEnumsAndStructs(Sema& self, AnalyzeState& st)
{
    return SemaAccess<SemaCoreAnalyse1LocalTag>::registerEnumsAndStructs(self, st);
}

void resetSemaState(Sema& self, compiler::parse::TranslationUnit* tu)
{
    SemaAccess<SemaCoreAnalyse1LocalTag>::resetSemaState(self, tu);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
