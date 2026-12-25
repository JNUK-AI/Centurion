/**
 * @file SemaClassBases.cpp
 * @brief Base class resolution, virtual inheritance ordering, primary/secondary vtable construction.
 */
#include "SemaClassInternal.hpp"

#include <algorithm>
#include <queue>
#include <unordered_set>

namespace compiler::sema {

namespace {
struct SemaClassBasesTag { };

/**
 * @brief Append a virtual base's transitive virtual bases and itself if unseen.
 * @param baseSd Virtual base class declaration.
 * @param visited Deduplication set of virtual base names.
 * @param outOrder Output construction-order list.
 */
void recordVirtualBaseAndAncestors(const compiler::parse::StructDecl* baseSd, std::unordered_set<std::string>& visited,
    std::vector<std::string>& outOrder)
{
    for (const compiler::parse::BaseSubobjectInfo& bvb : baseSd->virtualBases) {
        if (visited.insert(bvb.baseQualifiedName).second) {
            outOrder.push_back(bvb.baseQualifiedName);
        }
    }
    if (visited.insert(baseSd->qualifiedName).second) {
        outOrder.push_back(baseSd->qualifiedName);
    }
}

/**
 * @brief Test whether a struct has any declared virtual, override, or pure virtual method.
 * @param sd Struct declaration.
 * @return True when at least one method introduces or overrides virtual dispatch.
 */
bool hasAnyVirtualMethod(const compiler::parse::StructDecl* sd)
{
    for (const compiler::parse::FunctionDecl* m : sd->methods) {
        if ((m != nullptr) && (m->isVirtual || m->isOverride || m->isPureVirtual)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Identify the primary polymorphic base index under Itanium C++ ABI §2.4.
 * @param directBases Direct base declarations matching sd->bases.
 * @param sd Derived class declaration.
 * @return Zero-based index of the primary base, or -1 if none qualifies.
 */
int64_t findPrimaryBaseFromList(
    const std::vector<compiler::parse::StructDecl*>& directBases, const compiler::parse::StructDecl* sd)
{
    for (size_t i = 0u; i < directBases.size(); ++i) {
        if (sd->bases[i].isVirtual) {
            continue;
        }
        if (directBases[i]->isPolymorphic || !directBases[i]->virtualBases.empty()) {
            return static_cast<int64_t>(i);
        }
    }
    return -1;
}

/**
 * @brief Find the first matching method in a list of virtual/member declarations.
 * @param slot Method slot pointer being replaced.
 * @param candidates Candidate replacement list.
 * @param skipPure True when pure virtual candidates must be ignored.
 * @return Matching replacement pointer, or nullptr.
 */
compiler::parse::FunctionDecl* findSecondaryReplacement(const compiler::parse::FunctionDecl* slot,
    const std::vector<compiler::parse::FunctionDecl*>& candidates, bool skipPure)
{
    for (compiler::parse::FunctionDecl* m : candidates) {
        if ((m == nullptr) || (skipPure && m->isPureVirtual)) {
            continue;
        }
        const bool bothDtors = slot->isDestructor && m->isDestructor;
        if (bothDtors || ((slot->name == m->name) && classParamsMatch(slot->params, m->params))) {
            return m;
        }
    }
    return nullptr;
}

/**
 * @brief Populate sd->bases from legacy single-base baseStructName when bases is empty.
 */
void ensureFallbackBase(compiler::parse::StructDecl* sd)
{
    if (sd->bases.empty() && !sd->baseStructName.empty()) {
        compiler::parse::BaseClassSpec fallback;
        fallback.baseName = sd->baseStructName;
        fallback.access
            = sd->isClass ? compiler::parse::AccessSpecifier::Private : compiler::parse::AccessSpecifier::Public;
        sd->bases.push_back(std::move(fallback));
    }
}

/**
 * @brief Return true when a vtable method list contains a pure virtual entry.
 */
bool hasPureVirtualEntry(const std::vector<compiler::parse::FunctionDecl*>& vtableMethods)
{
    for (const compiler::parse::FunctionDecl* vm : vtableMethods) {
        if ((vm != nullptr) && vm->isPureVirtual) {
            return true;
        }
    }
    return false;
}
} // namespace

/// @cond INTERNAL
/**
 * @brief Update virtual destructor pair slots at baseSlot inside vtableMethods.
 * @param sd Derived struct declaration.
 * @param dtor Synthesized or overriding destructor.
 * @param baseSlot Primary slot index.
 */
void assignDtorVtableSlot(compiler::parse::StructDecl* sd, compiler::parse::FunctionDecl* dtor, int32_t baseSlot)
{
    dtor->vtableSlot                                 = baseSlot;
    sd->vtableMethods[static_cast<size_t>(baseSlot)] = dtor;
    const size_t nextSlot                            = static_cast<size_t>(baseSlot + 1);
    if ((nextSlot < sd->vtableMethods.size()) && (sd->vtableMethods[nextSlot] != nullptr)
        && sd->vtableMethods[nextSlot]->isDestructor) {
        sd->vtableMethods[nextSlot] = dtor;
    }
}

/**
 * @brief Collect deduplicated virtual base names in left-to-right inheritance pre-order.
 * @param sd Current derived class declaration.
 * @param structs Registered class table.
 * @param visited Set of already visited virtual base names.
 * @param outOrder Output vector receiving unique virtual base names in construction order.
 */
void collectVirtualBasesPreOrder(const compiler::parse::StructDecl* sd,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
    std::unordered_set<std::string>& visited, std::vector<std::string>& outOrder)
{
    if (sd == nullptr) {
        return;
    }
    struct TraversalFrame {
        const compiler::parse::StructDecl* node { nullptr };
        size_t nextIdx { 0u };
    };
    std::vector<TraversalFrame> stack;
    std::unordered_set<const compiler::parse::StructDecl*> expanded;
    TraversalFrame root {};
    root.node    = sd;
    root.nextIdx = 0u;
    stack.push_back(root);
    expanded.insert(sd);
    while (!stack.empty()) {
        TraversalFrame& top = stack.back();
        if (top.nextIdx >= top.node->bases.size()) {
            stack.pop_back();
            continue;
        }
        const compiler::parse::BaseClassSpec& bs = top.node->bases[top.nextIdx];
        ++top.nextIdx;
        const decltype((structs).end()) bit = structs.find(bs.baseName);
        if ((bit == structs.end()) || (bit->second == nullptr)) {
            continue;
        }
        const compiler::parse::StructDecl* baseSd = bit->second;
        if (bs.isVirtual) {
            recordVirtualBaseAndAncestors(baseSd, visited, outOrder);
        } else if (expanded.insert(baseSd).second) {
            TraversalFrame next {};
            next.node    = baseSd;
            next.nextIdx = 0u;
            stack.push_back(next);
        } else {
            // Non-virtual base was already expanded earlier in pre-order traversal.
        }
    }
}

/**
 * @brief Check whether a candidate method matches a pure virtual signature.
 * @param cand Candidate member function.
 * @param pureVm Base pure virtual declaration.
 * @return True when signatures match (or both are destructors).
 */
bool matchesVirtualSignature(const compiler::parse::FunctionDecl* cand, const compiler::parse::FunctionDecl* pureVm)
{
    if ((cand == nullptr) || (pureVm == nullptr)) {
        return false;
    }
    const bool bothDtors = cand->isDestructor && pureVm->isDestructor;
    return bothDtors || ((cand->name == pureVm->name) && classParamsMatch(pureVm->params, cand->params));
}

/**
 * @brief Check whether subSd inherits the virtual base named vbName.
 * @param subSd Candidate derived subobject struct.
 * @param vbName Target virtual base qualified name.
 * @return True when vbName appears in subSd->virtualBases.
 */
bool inheritsVirtualBase(const compiler::parse::StructDecl* subSd, const std::string& vbName)
{
    if (subSd == nullptr) {
        return false;
    }
    for (const compiler::parse::BaseSubobjectInfo& subVb : subSd->virtualBases) {
        if (subVb.baseQualifiedName == vbName) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Compute whether a virtual destructor is overridden cleanly or marks a class abstract.
 * @param secVtbl Secondary vtable entries.
 * @param sd Derived struct declaration.
 * @return True when an unoverridden pure virtual entry remains.
 */
bool secondaryVtableHasPureVirtual(
    const std::vector<compiler::parse::FunctionDecl*>& secVtbl, const compiler::parse::StructDecl* sd)
{
    for (const compiler::parse::FunctionDecl* vm : secVtbl) {
        if ((vm == nullptr) || !vm->isPureVirtual) {
            continue;
        }
        if (vm->isDestructor && (sd->destructor != nullptr) && !sd->destructor->isPureVirtual) {
            continue;
        }
        return true;
    }
    return false;
}

/**
 * @brief Collect non-destructor virtual methods from a virtual base's primary vtable.
 * @param vbSd Virtual base declaration.
 * @return Vector of non-destructor virtual method declarations.
 */
std::vector<const compiler::parse::FunctionDecl*> collectNonDtorVirtuals(const compiler::parse::StructDecl* vbSd)
{
    std::vector<const compiler::parse::FunctionDecl*> result;
    for (const compiler::parse::FunctionDecl* vm : vbSd->vtableMethods) {
        if ((vm != nullptr) && !vm->isDestructor) {
            result.push_back(vm);
        }
    }
    return result;
}

/**
 * @brief Return true when a candidate method list contains an override of targetVm.
 * @param methods Method list to inspect.
 * @param targetVm Base virtual method signature.
 * @return True when a matching method is present.
 */
bool methodsContainOverride(
    const std::vector<compiler::parse::FunctionDecl*>& methods, const compiler::parse::FunctionDecl* targetVm)
{
    for (const compiler::parse::FunctionDecl* m : methods) {
        if (matchesVirtualSignature(m, targetVm)) {
            return true;
        }
    }
    return false;
}

template <typename Tag> struct SemaAccess;

template <> struct SemaAccess<SemaClassBasesTag> {
    /**
     * @brief Attempt to look up a base struct name directly or via a type alias.
     */
    static compiler::parse::StructDecl* tryLookupBaseStruct(Sema& self, const std::string& cand, std::string& ioName)
    {
        const decltype((self.structs_).end()) bit = self.structs_.find(cand);
        if ((bit != self.structs_.end()) && (bit->second != nullptr)) {
            ioName = bit->second->qualifiedName;
            return bit->second;
        }
        const decltype((self.aliases_).end()) ait = self.aliases_.find(cand);
        if ((ait != self.aliases_.end()) && (ait->second.base == compiler::parse::BaseTypeKind::Struct)
            && !ait->second.isPointer() && !ait->second.isReference && !ait->second.structName.empty()) {
            const decltype((self.structs_).end()) sIt = self.structs_.find(ait->second.structName);
            if ((sIt != self.structs_.end()) && (sIt->second != nullptr)) {
                ioName = sIt->second->qualifiedName;
                return sIt->second;
            }
        }
        return nullptr;
    }

    /**
     * @brief Resolve a base class specifier name from innermost to outermost enclosing scope.
     */
    static compiler::parse::StructDecl* resolveBaseStruct(
        Sema& self, const compiler::parse::StructDecl* sd, std::string& ioName)
    {
        if (ioName.starts_with("::")) {
            return tryLookupBaseStruct(self, ioName.substr(2u), ioName);
        }
        // [ISO/IEC 14882:2024 §6.5.2] Search enclosing scopes innermost to outermost before global fallback.
        const size_t tmplPos = sd->qualifiedName.find('<');
        const std::string outerName
            = (tmplPos == std::string::npos) ? sd->qualifiedName : sd->qualifiedName.substr(0u, tmplPos);
        size_t nsSep = outerName.rfind("::");
        while (nsSep != std::string::npos) {
            compiler::parse::StructDecl* hit
                = tryLookupBaseStruct(self, outerName.substr(0u, nsSep + 2u) + ioName, ioName);
            if (hit != nullptr) {
                return hit;
            }
            nsSep = (nsSep == 0u) ? std::string::npos : outerName.rfind("::", nsSep - 1u);
        }
        return tryLookupBaseStruct(self, ioName, ioName);
    }

    /**
     * @brief Resolve, validate, and lay out all direct bases of sd.
     */
    static bool resolveDirectBases(
        Sema& self, compiler::parse::StructDecl* sd, std::vector<compiler::parse::StructDecl*>& directBases)
    {
        const std::vector<std::string> baseNsHints = buildBaseNsHints(sd->qualifiedName);
        for (compiler::parse::BaseClassSpec& bs : sd->bases) {
            if (bs.baseType.hasTemplateArgs || !bs.baseType.templateArgs.empty()) {
                bs.baseName = self.resolveType(bs.baseType, baseNsHints).structName;
            }
            compiler::parse::StructDecl* baseSd = resolveBaseStruct(self, sd, bs.baseName);
            if (baseSd == nullptr) {
                const compiler::parse::Type resolved = self.resolveType(bs.baseType, baseNsHints);
                if ((resolved.base == compiler::parse::BaseTypeKind::Struct) && !resolved.structName.empty()) {
                    bs.baseName = resolved.structName;
                    baseSd      = resolveBaseStruct(self, sd, bs.baseName);
                }
            }
            if (!validateDirectBase(self, sd, bs, baseSd)) {
                return false;
            }
            bs.baseName = baseSd->qualifiedName;
            directBases.push_back(baseSd);
        }
        return true;
    }

    /**
     * @brief Validate one resolved direct base class and lay it out recursively.
     */
    static bool validateDirectBase(Sema& self, compiler::parse::StructDecl* sd,
        const compiler::parse::BaseClassSpec& bs, compiler::parse::StructDecl* baseSd)
    {
        if (baseSd == nullptr) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::UndeclaredIdentifier, sd->location, bs.baseName);
            return false;
        }
        if ((baseSd == sd) || baseSd->isFinal || baseSd->isUnion) {
            const std::string& label = (baseSd == sd) ? bs.baseName : baseSd->qualifiedName;
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::OverrideError, sd->location, label);
            return false;
        }
        if (self.instantiatingStructs_.contains(baseSd)) {
            self.deferredRelayoutDependents_[baseSd].push_back(sd);
        }
        return self.layoutStruct(baseSd);
    }

    /**
     * @brief Compute polymorphic, empty, and POD-for-layout flags on sd.
     */
    static void updateClassLayoutFlags(Sema& self, compiler::parse::StructDecl* sd,
        const std::vector<compiler::parse::StructDecl*>& directBases, const std::vector<std::string>& vbaseOrder)
    {
        bool basePolymorphic = false;
        bool allBasesEmpty   = true;
        for (size_t i = 0u; i < directBases.size(); ++i) {
            basePolymorphic = basePolymorphic || directBases[i]->isPolymorphic;
            if (!directBases[i]->isEmpty || sd->bases[i].isVirtual) {
                allBasesEmpty = false;
            }
        }
        sd->isPolymorphic = hasAnyVirtualMethod(sd) || basePolymorphic;

        bool allPublicOwn                                     = true;
        bool hasDefaultInit                                   = false;
        const decltype((self.declaredOwnFields_).end()) ownIt = self.declaredOwnFields_.find(sd);
        const std::vector<compiler::parse::StructField>& checkFields
            = (ownIt != self.declaredOwnFields_.end()) ? ownIt->second : sd->fields;
        const bool ownNonZero = inspectOwnFieldsForFlags(checkFields, allPublicOwn, hasDefaultInit,
            [&](compiler::parse::Expr* expr, int64_t& outVal) { return classEvalConst(self, expr, outVal); });
        sd->isEmpty = !sd->isUnion && !sd->isPolymorphic && vbaseOrder.empty() && allBasesEmpty && !ownNonZero;
        sd->isPodForLayout
            = !sd->isPolymorphic && vbaseOrder.empty() && sd->bases.empty() && allPublicOwn && !hasDefaultInit;
    }

    /**
     * @brief Resolve a parameter type using enclosing namespace hints and base class aliases.
     */
    static compiler::parse::Type resolveWithBases(
        Sema& self, const std::vector<compiler::parse::StructDecl*>& directBases, const compiler::parse::Type& rawT)
    {
        if ((rawT.base == compiler::parse::BaseTypeKind::Struct) && !rawT.isPointer()
            && !self.structs_.contains(rawT.structName) && (rawT.structName.find("::") == std::string::npos)) {
            for (const compiler::parse::StructDecl* bSd : directBases) {
                if (bSd == nullptr) {
                    continue;
                }
                const decltype((self.aliases_).end()) ait
                    = self.aliases_.find(bSd->qualifiedName + "::" + rawT.structName);
                if (ait != self.aliases_.end()) {
                    return ait->second;
                }
            }
        }
        return self.resolveType(rawT, self.activeNamespaces_);
    }

    /**
     * @brief Compare two parameter lists after resolving class-scope and base-scope aliases.
     */
    static bool paramsMatchResolved(Sema& self, const compiler::parse::StructDecl* sd,
        const std::vector<compiler::parse::StructDecl*>& directBases,
        const std::vector<compiler::parse::ParamDecl>& lhs, const std::vector<compiler::parse::ParamDecl>& rhs)
    {
        if (lhs.size() != rhs.size()) {
            return false;
        }
        if (classParamsMatch(lhs, rhs)) {
            return true;
        }
        const auto savedNs            = self.activeNamespaces_;
        const std::string savedStruct = self.activeStruct_;
        self.activeNamespaces_        = buildBaseNsHints(sd->qualifiedName);
        self.activeStruct_            = sd->qualifiedName;
        bool ok                       = true;
        for (size_t i = 0u; i < lhs.size(); ++i) {
            const compiler::parse::Type lt = resolveWithBases(self, directBases, lhs[i].richType);
            const compiler::parse::Type rt = resolveWithBases(self, directBases, rhs[i].richType);
            if (!(lt == rt)) {
                ok = false;
                break;
            }
        }
        self.activeNamespaces_ = savedNs;
        self.activeStruct_     = savedStruct;
        return ok;
    }

    /**
     * @brief Check if a method overrides any virtual function in direct or virtual bases.
     */
    static bool matchesAnyBaseVirtual(Sema& self, const compiler::parse::StructDecl* sd,
        const std::vector<compiler::parse::StructDecl*>& directBases, const std::vector<std::string>& vbaseOrder,
        const compiler::parse::FunctionDecl* method)
    {
        if (method == nullptr) {
            return false;
        }
        auto matcher
            = [&](const std::vector<compiler::parse::ParamDecl>& a, const std::vector<compiler::parse::ParamDecl>& b) {
                  return paramsMatchResolved(self, sd, directBases, a, b);
              };
        for (const compiler::parse::StructDecl* bSd : directBases) {
            if (matchesStructVtables(bSd, method, matcher)) {
                return true;
            }
        }
        for (const std::string& vbName : vbaseOrder) {
            if (matchesStructVtables(self.structs_.at(vbName), method, matcher)) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Find the matching slot index inside sd->vtableMethods for method.
     */
    static int32_t findMatchingVtableSlot(Sema& self, const compiler::parse::StructDecl* sd,
        const std::vector<compiler::parse::StructDecl*>& directBases, const compiler::parse::FunctionDecl* method)
    {
        for (size_t i = 0u; i < sd->vtableMethods.size(); ++i) {
            const bool bothDtors = sd->vtableMethods[i]->isDestructor && method->isDestructor;
            if (bothDtors
                || ((sd->vtableMethods[i]->name == method->name)
                    && paramsMatchResolved(self, sd, directBases, sd->vtableMethods[i]->params, method->params))) {
                return static_cast<int32_t>(i);
            }
        }
        return -1;
    }

    /**
     * @brief Validate and overwrite an existing vtable slot for an overriding virtual method.
     */
    static bool applyVtableOverride(
        Sema& self, compiler::parse::StructDecl* sd, compiler::parse::FunctionDecl* m, int32_t matchedSlot)
    {
        const compiler::parse::FunctionDecl* baseVirtual = sd->vtableMethods[static_cast<size_t>(matchedSlot)];
        // [ISO/IEC 14882:2024 §11.7.3/16] Enforce final, deleted, and noexcept override rules.
        if (baseVirtual->isFinal || (baseVirtual->isDeleted != m->isDeleted)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::OverrideError, m->location, m->name);
            return false;
        }
        if (baseVirtual->isNoexcept && (baseVirtual->noexceptExpr == nullptr) && !m->isNoexcept
            && (m->noexceptExpr == nullptr) && !m->isDestructor) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::OverrideError, m->location, m->name);
            return false;
        }
        m->isVirtual                                        = true;
        m->vtableSlot                                       = matchedSlot;
        sd->vtableMethods[static_cast<size_t>(matchedSlot)] = m;
        if (m->isDestructor) {
            assignDtorVtableSlot(sd, m, matchedSlot);
        }
        return true;
    }

    /**
     * @brief Populate primary vtable slots and validate override specifications on sd.
     */
    static bool populateVtableMethods(Sema& self, compiler::parse::StructDecl* sd,
        const std::vector<compiler::parse::StructDecl*>& directBases, const std::vector<std::string>& vbaseOrder)
    {
        for (compiler::parse::FunctionDecl* m : sd->methods) {
            const int32_t matchedSlot = findMatchingVtableSlot(self, sd, directBases, m);
            if (matchedSlot >= 0) {
                if (!applyVtableOverride(self, sd, m, matchedSlot)) {
                    return false;
                }
                continue;
            }
            if (m->isOverride && !matchesAnyBaseVirtual(self, sd, directBases, vbaseOrder, m)) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::OverrideError, m->location, m->name);
                return false;
            }
            if (m->isOverride) {
                m->isVirtual = true;
            }
            if (m->isVirtual) {
                m->vtableSlot = static_cast<int32_t>(sd->vtableMethods.size());
                sd->vtableMethods.push_back(m);
                if (m->isDestructor) {
                    // [Itanium C++ ABI §2.5.2] Virtual destructors occupy D1 (complete) and D0 (deleting) slots.
                    sd->vtableMethods.push_back(m);
                }
            }
        }
        return true;
    }

    /**
     * @brief Record deferred relayout dependencies for virtual bases currently being instantiated.
     */
    static void recordVbaseRelayoutDeps(
        Sema& self, compiler::parse::StructDecl* sd, const std::vector<std::string>& vbaseOrder)
    {
        for (const std::string& vbName : vbaseOrder) {
            const decltype((self.structs_).end()) vbit = self.structs_.find(vbName);
            if ((vbit != self.structs_.end()) && (vbit->second != nullptr)
                && self.instantiatingStructs_.contains(vbit->second)) {
                self.deferredRelayoutDependents_[vbit->second].push_back(sd);
            }
        }
    }

    /**
     * @brief Find the primary polymorphic base index from sd->bases using self.structs_.
     */
    static int64_t findPrimaryBaseIdx(const Sema& self, const compiler::parse::StructDecl* sd)
    {
        for (size_t i = 0u; i < sd->bases.size(); ++i) {
            if (sd->bases[i].isVirtual) {
                continue;
            }
            const decltype((self.structs_).end()) bit = self.structs_.find(sd->bases[i].baseName);
            if ((bit != self.structs_.end()) && (bit->second != nullptr)
                && (bit->second->isPolymorphic || !bit->second->virtualBases.empty())) {
                return static_cast<int64_t>(i);
            }
        }
        return -1;
    }

    /**
     * @brief Build a derived secondary vtable copy with overrides substituted.
     */
    static std::vector<compiler::parse::FunctionDecl*> buildSecondaryTable(const Sema& self,
        const compiler::parse::StructDecl* sd, const std::vector<compiler::parse::FunctionDecl*>& baseTable)
    {
        std::vector<compiler::parse::FunctionDecl*> sec = baseTable;
        for (compiler::parse::FunctionDecl*& entry : sec) {
            if (entry == nullptr) {
                continue;
            }
            compiler::parse::FunctionDecl* hit = findSecondaryReplacement(entry, sd->methods, false);
            if (hit == nullptr) {
                hit = findSecondaryReplacement(entry, sd->vtableMethods, true);
            }
            if (hit == nullptr) {
                hit = findSecondaryBaseReplacement(self, sd, entry);
            }
            if (hit != nullptr) {
                entry = hit;
            }
        }
        return sec;
    }

    /**
     * @brief Search direct base vtableMethods for a concrete replacement for a secondary slot.
     */
    static compiler::parse::FunctionDecl* findSecondaryBaseReplacement(
        const Sema& self, const compiler::parse::StructDecl* sd, const compiler::parse::FunctionDecl* slot)
    {
        for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
            const decltype((self.structs_).end()) bit = self.structs_.find(bs.baseName);
            if ((bit == self.structs_.end()) || (bit->second == nullptr)) {
                continue;
            }
            compiler::parse::FunctionDecl* hit = findSecondaryReplacement(slot, bit->second->vtableMethods, true);
            if (hit != nullptr) {
                return hit;
            }
        }
        return nullptr;
    }
};

void classRecordVbaseRelayoutDeps(
    Sema& self, compiler::parse::StructDecl* sd, const std::vector<std::string>& vbaseOrder)
{
    SemaAccess<SemaClassBasesTag>::recordVbaseRelayoutDeps(self, sd, vbaseOrder);
}
int64_t classFindPrimaryBaseIdx(const Sema& self, const compiler::parse::StructDecl* sd)
{
    return SemaAccess<SemaClassBasesTag>::findPrimaryBaseIdx(self, sd);
}
std::vector<compiler::parse::FunctionDecl*> classBuildSecondaryTable(const Sema& self,
    const compiler::parse::StructDecl* sd, const std::vector<compiler::parse::FunctionDecl*>& baseTable)
{
    return SemaAccess<SemaClassBasesTag>::buildSecondaryTable(self, sd, baseTable);
}
/// @endcond

bool Sema::layoutPolymorphicClass(compiler::parse::StructDecl* sd)
{
    if (sd == nullptr) {
        return false;
    }
    if (sd->isForwardDecl) {
        return true;
    }
    ensureFallbackBase(sd);
    std::vector<compiler::parse::StructDecl*> directBases;
    directBases.reserve(sd->bases.size());
    if (!SemaAccess<SemaClassBasesTag>::resolveDirectBases(*this, sd, directBases)) {
        return false;
    }
    if (!sd->bases.empty()) {
        sd->baseStructName = sd->bases[0].baseName;
    }
    std::vector<std::string> vbaseOrder;
    std::unordered_set<std::string> vbaseSeen;
    collectVirtualBasesPreOrder(sd, structs_, vbaseSeen, vbaseOrder);
    SemaAccess<SemaClassBasesTag>::updateClassLayoutFlags(*this, sd, directBases, vbaseOrder);

    const int64_t primaryBaseIdx = findPrimaryBaseFromList(directBases, sd);
    sd->vtableMethods.clear();
    if (primaryBaseIdx >= 0) {
        sd->vtableMethods = directBases[static_cast<size_t>(primaryBaseIdx)]->vtableMethods;
    }
    if (!SemaAccess<SemaClassBasesTag>::populateVtableMethods(*this, sd, directBases, vbaseOrder)) {
        return false;
    }
    sd->isAbstract = hasPureVirtualEntry(sd->vtableMethods);
    return true;
}

} // namespace compiler::sema
