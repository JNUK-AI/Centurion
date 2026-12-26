/**
 * @file SemaClassVtable.cpp
 * @brief Own-field resolution, implicit destructor synthesis, abstract checks, constants, and relayout.
 */
#include "SemaClassInternal.hpp"

#include <algorithm>
#include <queue>
#include <unordered_set>

namespace compiler::sema {

namespace {
struct SemaClassVtableTag { };
} // namespace

/// @cond INTERNAL
template <typename Tag> struct SemaAccess;

template <> struct SemaAccess<SemaClassVtableTag> {
    /**
     * @brief Register non-instantiation class-scope type aliases before resolving field types.
     */
    static void registerPreFieldAliases(
        Sema& self, const compiler::parse::StructDecl* sd, const std::vector<std::string>& fieldScopeHints)
    {
        if (sd->isTemplateInstantiation) {
            return;
        }
        for (const compiler::parse::VarDeclStmt* sc : sd->staticConstants) {
            if ((sc == nullptr) || !sc->name.starts_with("__type_alias__:")) {
                continue;
            }
            const std::string aliasKey = sd->qualifiedName + "::" + sc->name.substr(15u);
            if (self.aliases_.contains(aliasKey)) {
                continue;
            }
            const compiler::parse::Type resolved = self.resolveType(sc->richType, fieldScopeHints);
            if (resolved.base != compiler::parse::BaseTypeKind::TemplateParam) {
                self.aliases_[aliasKey] = resolved;
            }
        }
    }

    /**
     * @brief Resolve a symbolic arrayLengthParam constant inside enclosing or class scopes.
     */
    static void resolveArrayLenFromParam(
        const Sema& self, const compiler::parse::StructDecl* sd, compiler::parse::Type& fieldType)
    {
        const std::string& pname                         = fieldType.arrayLengthParam;
        int64_t resolvedLen                              = 0;
        bool foundLen                                    = false;
        const decltype((self.constants_).end()) directIt = self.constants_.find(pname);
        if (directIt != self.constants_.end()) {
            resolvedLen = directIt->second;
            foundLen    = true;
        }
        if (!foundLen && !sd->qualifiedName.empty()) {
            foundLen = lookupScopedConstant(self, sd->qualifiedName, pname, resolvedLen);
        }
        if (foundLen && (resolvedLen > 0)) {
            fieldType.arrayLength = static_cast<uint64_t>(resolvedLen);
            fieldType.arrayLengthParam.clear();
            if (fieldType.canonicalType.isValid() && (self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr)
                && (self.tu_->typeSystem->kindOf(fieldType.canonicalType) == compiler::parse::TypeNodeKind::Array)) {
                const compiler::parse::QualType elemQt
                    = self.tu_->typeSystem->nodeOf(fieldType.canonicalType.id).elementType;
                fieldType.canonicalType = self.tu_->typeSystem->getArrayOf(elemQt, fieldType.arrayLength);
            }
        }
    }

    /**
     * @brief Search enclosing prefixes and class scope for a named integral constant.
     */
    static bool lookupScopedConstant(
        const Sema& self, const std::string& qualName, const std::string& pname, int64_t& outVal)
    {
        const size_t sep = qualName.rfind("::");
        if (sep != std::string::npos) {
            std::string prefix = qualName.substr(0u, sep);
            while (!prefix.empty()) {
                const decltype((self.constants_).end()) cit = self.constants_.find(prefix + "::" + pname);
                if (cit != self.constants_.end()) {
                    outVal = cit->second;
                    return true;
                }
                const size_t prev = prefix.rfind("::");
                if (prev == std::string::npos) {
                    break;
                }
                prefix.resize(prev);
            }
        }
        const decltype((self.constants_).end()) selfIt = self.constants_.find(qualName + "::" + pname);
        if (selfIt != self.constants_.end()) {
            outVal = selfIt->second;
            return true;
        }
        return false;
    }

    /**
     * @brief Evaluate a dependent arrayLengthExpr constant expression on a field type.
     */
    static void resolveArrayLenFromExpr(
        Sema& self, const compiler::parse::StructDecl* sd, compiler::parse::Type& fieldType)
    {
        const auto savedNs            = self.activeNamespaces_;
        const std::string savedStruct = self.activeStruct_;
        self.activeNamespaces_        = buildBaseNsHints(sd->qualifiedName);
        self.activeStruct_            = sd->qualifiedName;
        int64_t arrLen                = 0;
        bool resolvedArrLen           = false;
        if (self.analyzeExpr(fieldType.arrayLengthExpr) && self.evalConstExpr(fieldType.arrayLengthExpr, arrLen)
            && (arrLen > 0)) {
            fieldType.arrayLength = static_cast<uint64_t>(arrLen);
            resolvedArrLen        = true;
            if (fieldType.canonicalType.isValid() && (self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr)
                && (self.tu_->typeSystem->kindOf(fieldType.canonicalType) == compiler::parse::TypeNodeKind::Array)) {
                const compiler::parse::QualType elemQt
                    = self.tu_->typeSystem->nodeOf(fieldType.canonicalType.id).elementType;
                fieldType.canonicalType = self.tu_->typeSystem->getArrayOf(elemQt, fieldType.arrayLength);
            }
        }
        self.activeNamespaces_ = savedNs;
        self.activeStruct_     = savedStruct;
        if (resolvedArrLen) {
            fieldType.arrayLengthExpr = nullptr;
        }
    }

    /**
     * @brief Check whether a class static constant should be pre-evaluated before field layout.
     */
    static bool isPreEvalStaticConstCandidate(
        const Sema& self, const std::string& ownerQual, const compiler::parse::VarDeclStmt* sc)
    {
        return (sc != nullptr) && !sc->name.starts_with("__type_alias__:") && (sc->initializer != nullptr)
            && (sc->richType.base != compiler::parse::BaseTypeKind::TemplateParam)
            && !self.constants_.contains(ownerQual + "::" + sc->name);
    }

    /**
     * @brief Speculatively evaluate class-scope static constexpr integral constants before field layout.
     */
    static void preRegisterOneStructConstants(Sema& self, const compiler::parse::StructDecl* sd)
    {
        if ((sd == nullptr) || sd->isForwardDecl || isDependentNestedStruct(self, sd)) {
            return;
        }
        const std::vector<std::string> savedNs = self.activeNamespaces_;
        const std::string savedStruct          = self.activeStruct_;
        self.activeNamespaces_                 = computeEnclosingNamespaces(self, sd->qualifiedName);
        self.activeStruct_                     = sd->qualifiedName;
        for (compiler::parse::VarDeclStmt* sc : sd->staticConstants) {
            if (!isPreEvalStaticConstCandidate(self, sd->qualifiedName, sc)) {
                continue;
            }
            const size_t snap = self.diagnostics_.snapshot();
            sc->richType      = self.resolveType(sc->richType, self.activeNamespaces_);
            int64_t val       = 0;
            if (self.analyzeExpr(sc->initializer) && self.evalConstExpr(sc->initializer, val)
                && (self.diagnostics_.snapshot() == snap)) {
                self.constants_[sd->qualifiedName + "::" + sc->name] = val;
            } else {
                self.diagnostics_.restore(snap);
            }
        }
        self.activeNamespaces_ = savedNs;
        self.activeStruct_     = savedStruct;
    }

    /**
     * @brief Pre-register static constexpr constants from enclosing classes and sd itself before field resolution.
     */
    static void preRegisterHierarchyConstants(Sema& self, const compiler::parse::StructDecl* sd)
    {
        std::vector<const compiler::parse::StructDecl*> chain;
        std::string prefix = sd->qualifiedName;
        while (!prefix.empty()) {
            const decltype((self.structs_).end()) it = self.structs_.find(prefix);
            if ((it != self.structs_.end()) && (it->second != nullptr)) {
                chain.push_back(it->second);
            }
            const size_t prev = prefix.rfind("::");
            prefix            = (prev == std::string::npos) ? std::string {} : prefix.substr(0u, prev);
        }
        for (size_t i = chain.size(); i > 0u; --i) {
            preRegisterOneStructConstants(self, chain[i - 1u]);
        }
    }

    /**
     * @brief Resolve own field types, array bounds, and nested by-value struct layouts.
     */
    static std::vector<compiler::parse::StructField> resolveOwnFields(Sema& self, compiler::parse::StructDecl* sd)
    {
        std::vector<compiler::parse::StructField> ownFields;
        const decltype((self.declaredOwnFields_).end()) dit = self.declaredOwnFields_.find(sd);
        if (dit != self.declaredOwnFields_.end()) {
            ownFields = dit->second;
        } else {
            ownFields = sd->fields;
            if (!self.instantiatingStructs_.contains(sd)) {
                self.declaredOwnFields_[sd] = ownFields;
            }
        }
        const std::vector<std::string> fieldScopeHints = splitQualifiedComponents(sd->qualifiedName, true);
        preRegisterHierarchyConstants(self, sd);
        registerPreFieldAliases(self, sd, fieldScopeHints);
        for (compiler::parse::StructField& field : ownFields) {
            field.ownerStruct = sd->qualifiedName;
            field.type        = self.resolveType(field.type, fieldScopeHints);
            if ((field.type.arrayLength == 0u) && !field.type.arrayLengthParam.empty()) {
                resolveArrayLenFromParam(self, sd, field.type);
            }
            if ((field.type.arrayLength == 0u) && (field.type.arrayLengthExpr != nullptr)) {
                resolveArrayLenFromExpr(self, sd, field.type);
            }
            if ((field.type.base == compiler::parse::BaseTypeKind::Struct) && !field.type.isPointer()
                && !field.type.isReference) {
                layoutByValueFieldStruct(self, sd, field.type.structName);
            }
        }
        if (!self.instantiatingStructs_.contains(sd)) {
            self.declaredOwnFields_[sd] = ownFields;
        }
        return ownFields;
    }

    /**
     * @brief Lay out a by-value member struct and record deferred relayout if incomplete.
     */
    static void layoutByValueFieldStruct(
        Sema& self, compiler::parse::StructDecl* sd, const std::string& fieldStructName)
    {
        const decltype((self.structs_).end()) fit = self.structs_.find(fieldStructName);
        if ((fit == self.structs_.end()) || (fit->second == nullptr)) {
            return;
        }
        self.layoutStruct(fit->second);
        const bool incomplete = self.instantiatingStructs_.contains(fit->second)
            || (self.laidOutStructs_.contains(fit->second) && (fit->second->sizeBytes == 0u));
        if ((fit->second != sd) && incomplete) {
            // [ISO/IEC 14882:2024 §11.4] Defer relayout when a by-value member struct is still incomplete.
            self.deferredRelayoutDependents_[fit->second].push_back(sd);
        }
    }

    /**
     * @brief Determine RAII destructor requirement and synthesize implicit ~T() when needed.
     */
    static void updateDestructorRequirement(Sema& self, compiler::parse::StructDecl* sd)
    {
        bool needsDtor = (sd->destructor != nullptr);
        for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
            const decltype((self.structs_).end()) bit = self.structs_.find(bs.baseName);
            needsDtor
                = needsDtor || ((bit != self.structs_.end()) && (bit->second != nullptr) && bit->second->hasDestructor);
        }
        for (const compiler::parse::BaseSubobjectInfo& vb : sd->virtualBases) {
            const decltype((self.structs_).end()) bit = self.structs_.find(vb.baseQualifiedName);
            needsDtor
                = needsDtor || ((bit != self.structs_.end()) && (bit->second != nullptr) && bit->second->hasDestructor);
        }
        for (const compiler::parse::StructField& f : sd->fields) {
            if ((f.type.base == compiler::parse::BaseTypeKind::Struct) && !f.type.isPointer() && !f.type.isReference) {
                const decltype((self.structs_).end()) fit = self.structs_.find(f.type.structName);
                if ((fit != self.structs_.end()) && (fit->second != nullptr)) {
                    self.layoutStruct(fit->second);
                    needsDtor = needsDtor || fit->second->hasDestructor;
                }
            }
        }
        sd->hasDestructor = needsDtor;
        if (sd->hasDestructor && (sd->destructor == nullptr) && (self.tu_ != nullptr)) {
            synthesizeImplicitDestructor(self, sd);
        }
    }

    /**
     * @brief Synthesize a defaulted implicit destructor declaration and register its vtable slot.
     */
    static void synthesizeImplicitDestructor(Sema& self, compiler::parse::StructDecl* sd)
    {
        auto dtorOwned                      = std::make_unique<compiler::parse::FunctionDecl>();
        compiler::parse::FunctionDecl* dtor = dtorOwned.get();
        dtor->location                      = sd->location;
        dtor->name                          = "~" + sd->name;
        dtor->qualifiedName                 = sd->qualifiedName + "::" + dtor->name;
        dtor->returnRichType                = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
        dtor->returnType                    = compiler::parse::TypeKind::Void;
        dtor->isDestructor                  = true;
        dtor->isDefaulted                   = true;
        dtor->isConstexpr                   = true;
        dtor->isMemberMethod                = true;
        dtor->ownerStruct                   = sd->qualifiedName;
        auto bodyOwned                      = std::make_unique<compiler::parse::CompoundStmt>();
        bodyOwned->location                 = sd->location;
        dtor->body                          = bodyOwned.get();
        bindVirtualDestructorSlot(self, sd, dtor);
        sd->destructor = dtor;
        sd->methods.push_back(dtor);
        Sema::FunctionSignature dtorSig {};
        dtorSig.returnType     = dtor->returnRichType;
        dtorSig.linkage        = compiler::parse::LinkageKind::CPlusPlus;
        dtorSig.hasBody        = true;
        dtorSig.isConstexpr    = false;
        dtorSig.isMemberMethod = true;
        dtorSig.ownerStruct    = sd->qualifiedName;
        dtorSig.decl           = dtor;
        dtorSig.isConstMethod  = false;
        self.overloads_[dtor->qualifiedName].push_back(dtorSig);
        self.functions_[dtor->qualifiedName] = std::move(dtorSig);
        self.tu_->synthesizedNodes.push_back(std::move(bodyOwned));
        self.tu_->synthesizedNodes.push_back(std::move(dtorOwned));
    }

    /**
     * @brief Mark a synthesized destructor virtual if the primary base destructor is virtual.
     */
    static void bindVirtualDestructorSlot(
        const Sema& self, compiler::parse::StructDecl* sd, compiler::parse::FunctionDecl* dtor)
    {
        if (sd->baseStructName.empty()) {
            return;
        }
        const decltype((self.structs_).end()) bit = self.structs_.find(sd->baseStructName);
        if ((bit == self.structs_.end()) || (bit->second == nullptr) || (bit->second->destructor == nullptr)
            || !bit->second->destructor->isVirtual) {
            return;
        }
        dtor->isVirtual        = true;
        const int32_t baseSlot = bit->second->destructor->vtableSlot;
        const bool slotMatches = (baseSlot >= 0) && (static_cast<size_t>(baseSlot) < sd->vtableMethods.size())
            && (sd->vtableMethods[static_cast<size_t>(baseSlot)] != nullptr)
            && sd->vtableMethods[static_cast<size_t>(baseSlot)]->isDestructor;
        if (slotMatches) {
            assignDtorVtableSlot(sd, dtor, baseSlot);
        } else {
            dtor->vtableSlot = static_cast<int32_t>(sd->vtableMethods.size());
            sd->vtableMethods.push_back(dtor);
            sd->vtableMethods.push_back(dtor);
        }
    }

    /**
     * @brief Test whether pureVm from virtual base vbName is concretely overridden in subobjects.
     */
    static bool isPureVirtualOverriddenInVirtualBase(const Sema& self, const compiler::parse::StructDecl* sd,
        const compiler::parse::FunctionDecl* pureVm, const std::string& vbName)
    {
        for (const compiler::parse::FunctionDecl* m : sd->methods) {
            if (matchesVirtualSignature(m, pureVm)) {
                return !m->isPureVirtual;
            }
        }
        const decltype((self.structs_).end()) endStructs                                = self.structs_.end();
        const std::unordered_map<std::string, compiler::parse::StructDecl*>& structsMap = self.structs_;
        auto checkSubList = [&](const std::vector<compiler::parse::BaseSubobjectInfo>& list) {
            for (const compiler::parse::BaseSubobjectInfo& sub : list) {
                const decltype((structsMap).end()) sit   = structsMap.find(sub.baseQualifiedName);
                const compiler::parse::StructDecl* subSd = (sit != endStructs) ? sit->second : nullptr;
                if (!inheritsVirtualBase(subSd, vbName)) {
                    continue;
                }
                for (const compiler::parse::FunctionDecl* m : subSd->methods) {
                    if (matchesVirtualSignature(m, pureVm) && !m->isPureVirtual) {
                        return true;
                    }
                }
            }
            return false;
        };
        return (checkSubList(sd->baseSubobjects)) || (checkSubList(sd->virtualBases));
    }

    /**
     * @brief Test whether a set of virtual base overriders has a unique dominating final overrider.
     */
    static bool hasDominatingOverrider(const Sema& self, const std::vector<std::string>& overriders)
    {
        for (size_t i = 0u; i < overriders.size(); ++i) {
            bool dominatesAll = true;
            for (size_t j = 0u; j < overriders.size(); ++j) {
                if ((i != j) && !self.isDerivedFrom(overriders[i], overriders[j])) {
                    dominatesAll = false;
                    break;
                }
            }
            if (dominatesAll) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Check for ambiguous final overriders inherited from virtual bases.
     */
    static bool checkAmbiguousVirtualOverriders(const Sema& self, const compiler::parse::StructDecl* sd)
    {
        for (const compiler::parse::BaseSubobjectInfo& vb : sd->virtualBases) {
            const decltype((self.structs_).end()) vbit = self.structs_.find(vb.baseQualifiedName);
            const compiler::parse::StructDecl* vbSd    = (vbit != self.structs_.end()) ? vbit->second : nullptr;
            if (vbSd == nullptr) {
                continue;
            }
            for (const compiler::parse::FunctionDecl* vbVm : collectNonDtorVirtuals(vbSd)) {
                if (methodsContainOverride(sd->methods, vbVm)) {
                    continue;
                }
                const std::vector<std::string> overriders
                    = collectVbaseOverriders(self, sd, vb.baseQualifiedName, vbVm);
                if ((overriders.size() > 1u) && !hasDominatingOverrider(self, overriders)) {
                    self.diagnostics_.emitError(
                        compiler::diag::DiagnosticId::AmbiguousMember, sd->location, vbVm->name);
                    return false;
                }
            }
        }
        return true;
    }

    /**
     * @brief Collect unique subobject qualified names overriding vbVm from virtual base vbName.
     */
    static std::vector<std::string> collectVbaseOverriders(const Sema& self, const compiler::parse::StructDecl* sd,
        const std::string& vbName, const compiler::parse::FunctionDecl* vbVm)
    {
        std::vector<std::string> overriders;
        for (const compiler::parse::BaseSubobjectInfo& sub : sd->baseSubobjects) {
            const decltype((self.structs_).end()) sit = self.structs_.find(sub.baseQualifiedName);
            const compiler::parse::StructDecl* subSd  = (sit != self.structs_.end()) ? sit->second : nullptr;
            if (!inheritsVirtualBase(subSd, vbName) || !methodsContainOverride(subSd->methods, vbVm)) {
                continue;
            }
            if (std::find(overriders.begin(), overriders.end(), subSd->qualifiedName) == overriders.end()) {
                overriders.push_back(subSd->qualifiedName);
            }
        }
        return overriders;
    }

    /**
     * @brief Recompute sd->isAbstract across primary, secondary, and virtual base vtables.
     */
    static bool recomputeAbstractStatus(const Sema& self, compiler::parse::StructDecl* sd)
    {
        sd->isAbstract = false;
        // [ISO/IEC 14882:2024 §11.7.3/2] Reject ambiguous virtual final overriders across multiple base paths.
        if (!sd->virtualBases.empty() && !checkAmbiguousVirtualOverriders(self, sd)) {
            return false;
        }
        for (const compiler::parse::FunctionDecl* vm : sd->vtableMethods) {
            if ((vm != nullptr) && vm->isPureVirtual) {
                sd->isAbstract = true;
                return true;
            }
        }
        for (const std::vector<compiler::parse::FunctionDecl*>& secVtbl : sd->secondaryVtables) {
            if (secondaryVtableHasPureVirtual(secVtbl, sd)) {
                sd->isAbstract = true;
                return true;
            }
        }
        for (const compiler::parse::BaseSubobjectInfo& vb : sd->virtualBases) {
            if (hasUnoverriddenVbasePureVirtual(self, sd, vb)) {
                sd->isAbstract = true;
                return true;
            }
        }
        return true;
    }

    /**
     * @brief Check whether a virtual base still contributes an unoverridden pure virtual method.
     */
    static bool hasUnoverriddenVbasePureVirtual(
        const Sema& self, const compiler::parse::StructDecl* sd, const compiler::parse::BaseSubobjectInfo& vb)
    {
        const decltype((self.structs_).end()) vbit = self.structs_.find(vb.baseQualifiedName);
        const compiler::parse::StructDecl* vbSd    = (vbit != self.structs_.end()) ? vbit->second : nullptr;
        if (vbSd == nullptr) {
            return false;
        }
        for (const compiler::parse::FunctionDecl* vm : vbSd->vtableMethods) {
            if ((vm != nullptr) && vm->isPureVirtual
                && !isPureVirtualOverriddenInVirtualBase(self, sd, vm, vb.baseQualifiedName)) {
                return true;
            }
        }
        for (const std::vector<compiler::parse::FunctionDecl*>& secVtbl : vbSd->secondaryVtables) {
            for (const compiler::parse::FunctionDecl* vm : secVtbl) {
                if ((vm != nullptr) && vm->isPureVirtual
                    && !isPureVirtualOverriddenInVirtualBase(self, sd, vm, vb.baseQualifiedName)) {
                    return true;
                }
            }
        }
        return false;
    }

    /**
     * @brief Compute enclosing namespaces of sd by stripping nested class prefixes.
     */
    static std::vector<std::string> computeEnclosingNamespaces(const Sema& self, const std::string& qualName)
    {
        std::vector<std::string> enclosingNs = splitQualifiedComponents(qualName, false);
        while (!enclosingNs.empty() && self.structs_.contains(joinScopes(enclosingNs))) {
            enclosingNs.pop_back();
        }
        return enclosingNs;
    }

    /**
     * @brief Evaluate class-scope static constexpr constants and member type aliases.
     */
    static bool processStaticConstants(Sema& self, const compiler::parse::StructDecl* sd)
    {
        const auto savedNamespaces               = self.activeNamespaces_;
        const std::string savedStruct            = self.activeStruct_;
        self.activeNamespaces_                   = computeEnclosingNamespaces(self, sd->qualifiedName);
        self.activeStruct_                       = sd->qualifiedName;
        const std::vector<std::string> aliasHint = splitQualifiedComponents(sd->qualifiedName, true);
        for (compiler::parse::VarDeclStmt* sc : sd->staticConstants) {
            if (sc->name.starts_with("__type_alias__:")) {
                const std::string aliasKey = sd->qualifiedName + "::" + sc->name.substr(15u);
                if (!sd->isTemplateInstantiation || !self.aliases_.contains(aliasKey)) {
                    self.aliases_[aliasKey] = self.resolveType(sc->richType, aliasHint);
                }
                continue;
            }
            sc->richType = self.resolveType(sc->richType, self.activeNamespaces_);
            if (sc->initializer == nullptr) {
                continue;
            }
            if (!self.analyzeExpr(sc->initializer)) {
                self.activeNamespaces_ = savedNamespaces;
                self.activeStruct_     = savedStruct;
                return false;
            }
            int64_t val = 0;
            if (self.evalConstExpr(sc->initializer, val)) {
                self.constants_[sd->qualifiedName + "::" + sc->name] = val;
            }
        }
        self.activeNamespaces_ = savedNamespaces;
        self.activeStruct_     = savedStruct;
        return true;
    }

    /**
     * @brief Check whether a candidate struct is a dependent nested or local template type.
     */
    static bool isDependentNestedStruct(const Sema& self, const compiler::parse::StructDecl* cand)
    {
        if ((cand == nullptr) || cand->isTemplateInstantiation) {
            return false;
        }
        if (cand->qualifiedName.starts_with("__local_")
            || (cand->qualifiedName.find("::__local_") != std::string::npos)) {
            for (const compiler::parse::StructField& f : cand->fields) {
                if ((f.type.base == compiler::parse::BaseTypeKind::TemplateParam)
                    || ((f.type.arrayLength == 0u) && (f.type.arrayLengthExpr != nullptr))) {
                    return true;
                }
            }
        }
        for (const compiler::parse::TemplateDecl* td : self.tu_->templates) {
            if ((td != nullptr) && (td->templatedStruct != nullptr) && !td->templatedStruct->qualifiedName.empty()
                && cand->qualifiedName.starts_with(td->templatedStruct->qualifiedName + "::")) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Check whether cand directly inherits or contains changedSd by value.
     */
    static bool structDependsOnChanged(
        const Sema& self, const compiler::parse::StructDecl* cand, const compiler::parse::StructDecl* changedSd)
    {
        for (const compiler::parse::BaseClassSpec& bs : cand->bases) {
            if (!bs.baseName.empty() && (bs.baseName == changedSd->qualifiedName)) {
                return true;
            }
        }
        const decltype((self.declaredOwnFields_).end()) ownIt = self.declaredOwnFields_.find(cand);
        const std::vector<compiler::parse::StructField>& checkFields
            = (ownIt != self.declaredOwnFields_.end()) ? ownIt->second : cand->fields;
        for (const compiler::parse::StructField& f : checkFields) {
            if ((f.type.base == compiler::parse::BaseTypeKind::Struct) && !f.type.isPointer() && !f.type.isReference
                && (f.type.structName == changedSd->qualifiedName)) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Re-lay out a single dependent struct and append it to worklist when its size or align changed.
     */
    static void relayoutIfChanged(
        Sema& self, compiler::parse::StructDecl* dep, std::vector<compiler::parse::StructDecl*>& worklist)
    {
        const uint64_t prevSz = dep->sizeBytes;
        const uint64_t prevAl = dep->alignBytes;
        self.laidOutStructs_.erase(dep);
        self.layoutStruct(dep);
        if ((dep->sizeBytes != prevSz) || (dep->alignBytes != prevAl)) {
            worklist.push_back(dep);
        }
    }

    /**
     * @brief Propagate finalised size/alignment to structs laid out while sd was incomplete.
     */
    static void propagateDeferredRelayout(Sema& self, const compiler::parse::StructDecl* sd)
    {
        if ((sd->sizeBytes == 0u) || self.instantiatingStructs_.contains(sd)) {
            return;
        }
        std::vector<compiler::parse::StructDecl*> worklist;
        const decltype((self.deferredRelayoutDependents_).end()) depIt = self.deferredRelayoutDependents_.find(sd);
        if (depIt != self.deferredRelayoutDependents_.end()) {
            std::vector<compiler::parse::StructDecl*> deps = std::move(depIt->second);
            self.deferredRelayoutDependents_.erase(depIt);
            std::unordered_set<compiler::parse::StructDecl*> seenDeps;
            for (compiler::parse::StructDecl* dep : deps) {
                if ((dep != nullptr) && (dep != sd) && !self.instantiatingStructs_.contains(dep)
                    && seenDeps.insert(dep).second) {
                    relayoutIfChanged(self, dep, worklist);
                }
            }
        }
        if (!worklist.empty() && (self.tu_ != nullptr)) {
            drainRelayoutWorklist(self, sd, worklist);
        }
    }

    /**
     * @brief Iteratively re-lay out transitive dependents until stable or bounded step limit reached.
     */
    static void drainRelayoutWorklist(
        Sema& self, const compiler::parse::StructDecl* rootSd, std::vector<compiler::parse::StructDecl*>& worklist)
    {
        size_t steps              = 0u;
        constexpr size_t maxSteps = 256u;
        while (!worklist.empty() && (steps < maxSteps)) {
            compiler::parse::StructDecl* changedSd = worklist.back();
            worklist.pop_back();
            ++steps;
            if ((changedSd == nullptr) || changedSd->qualifiedName.empty()) {
                continue;
            }
            for (compiler::parse::StructDecl* cand : self.tu_->structs) {
                const bool skip = (cand == nullptr) || (cand == changedSd) || (cand == rootSd) || cand->isForwardDecl
                    || self.instantiatingStructs_.contains(cand) || !self.laidOutStructs_.contains(cand)
                    || isDependentNestedStruct(self, cand);
                if (!skip && structDependsOnChanged(self, cand, changedSd)) {
                    relayoutIfChanged(self, cand, worklist);
                }
            }
        }
    }
};

std::vector<compiler::parse::StructField> classResolveOwnFields(Sema& self, compiler::parse::StructDecl* sd)
{
    return SemaAccess<SemaClassVtableTag>::resolveOwnFields(self, sd);
}
void classUpdateDestructorRequirement(Sema& self, compiler::parse::StructDecl* sd)
{
    SemaAccess<SemaClassVtableTag>::updateDestructorRequirement(self, sd);
}
bool classRecomputeAbstractStatus(const Sema& self, compiler::parse::StructDecl* sd)
{
    return SemaAccess<SemaClassVtableTag>::recomputeAbstractStatus(self, sd);
}
bool classProcessStaticConstants(Sema& self, const compiler::parse::StructDecl* sd)
{
    return SemaAccess<SemaClassVtableTag>::processStaticConstants(self, sd);
}
void classPropagateDeferredRelayout(Sema& self, const compiler::parse::StructDecl* sd)
{
    SemaAccess<SemaClassVtableTag>::propagateDeferredRelayout(self, sd);
}
/// @endcond

} // namespace compiler::sema
