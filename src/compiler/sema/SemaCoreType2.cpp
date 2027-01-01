/**
 * @file SemaCoreType2.cpp
 * @brief Type resolution and template argument substitution helpers for Sema::resolveType (part 2 of 3).
 */
#include "SemaCoreTypeInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreType2LocalTag { };

template <> struct SemaAccess<SemaCoreType2LocalTag> {
    struct MemberAliasDepthGuard {
        int& depth;
        explicit MemberAliasDepthGuard(int& d)
            : depth(d)
        {
            ++depth;
        }
        MemberAliasDepthGuard(const MemberAliasDepthGuard&)            = delete;
        MemberAliasDepthGuard& operator=(const MemberAliasDepthGuard&) = delete;
        MemberAliasDepthGuard(MemberAliasDepthGuard&&)                 = delete;
        MemberAliasDepthGuard& operator=(MemberAliasDepthGuard&&)      = delete;
        ~MemberAliasDepthGuard()
        {
            --depth;
        }
    };

    static bool lookupDirectArrayBound(const Sema& self, const std::string& pname, int64_t& outLen)
    {
        using itIter = decltype((self.localConstValues_).rbegin());
        for (itIter it = self.localConstValues_.rbegin(); it != self.localConstValues_.rend(); ++it) {
            const decltype((*it).end()) lit = it->find(pname);
            if ((lit != it->end()) && lit->second.toInt64(outLen)) {
                return true;
            }
        }
        const decltype((self.constants_).end()) cit = self.constants_.find(pname);
        if (cit != self.constants_.end()) {
            outLen = cit->second;
            return true;
        }
        std::string cls = self.activeStruct_;
        while (!cls.empty() && self.structs_.contains(cls)) {
            const decltype((self.constants_).end()) sit = self.constants_.find(cls + "::" + pname);
            if (sit != self.constants_.end()) {
                outLen = sit->second;
                return true;
            }
            const size_t prev = cls.rfind("::");
            cls               = (prev == std::string::npos) ? std::string {} : cls.substr(0u, prev);
        }
        return false;
    }

    static bool resolveConstArrayBound(
        const Sema& self, const std::string& pname, const std::vector<std::string>& scopeNamespaces, uint64_t& outLen)
    {
        int64_t resolvedLen = 0;
        const bool found    = lookupDirectArrayBound(self, pname, resolvedLen)
            || detail::lookupArrayBoundInNs(self, scopeNamespaces, pname, resolvedLen)
            || detail::lookupArrayBoundInNs(self, self.activeNamespaces_, pname, resolvedLen)
            || detail::lookupArrayBoundInUsings(self, pname, resolvedLen);
        if (found && (resolvedLen > 0)) {
            outLen = static_cast<uint64_t>(resolvedLen);
            return true;
        }
        return false;
    }

    static compiler::parse::QualType resolveCanonicalArrayIterative(
        Sema& self, compiler::parse::QualType root, const std::vector<std::string>& scopeNamespaces)
    {
        compiler::parse::TypeSystem& ts = *self.tu_->typeSystem;
        std::vector<compiler::parse::TypeNode> chain;
        compiler::parse::QualType cur = root;
        while (cur.isValid() && (ts.kindOf(cur) == compiler::parse::TypeNodeKind::Array)) {
            const compiler::parse::TypeNode node = ts.nodeOf(cur.id);
            chain.push_back(node);
            cur = node.elementType;
        }
        compiler::parse::QualType rebuilt = cur;
        for (size_t i = chain.size(); i > 0u; --i) {
            const compiler::parse::TypeNode& node = chain[i - 1u];
            uint64_t sz                           = node.arrayLength;
            std::string param                     = node.arrayLengthParam;
            if ((sz == 0) && !param.empty() && resolveConstArrayBound(self, param, scopeNamespaces, sz)) {
                param.clear();
            }
            if ((rebuilt.id == node.elementType.id) && (sz == node.arrayLength) && (param == node.arrayLengthParam)) {
                rebuilt = (i == 1u) ? root : ts.getArrayOf(rebuilt, sz, param);
            } else {
                rebuilt = ts.getArrayOf(rebuilt, sz, param);
            }
        }
        return rebuilt;
    }

    static bool hasCanonicalKind(
        const Sema& self, const compiler::parse::Type& type, compiler::parse::TypeNodeKind kind)
    {
        return type.canonicalType.isValid() && (self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr)
            && (self.tu_->typeSystem->kindOf(type.canonicalType) == kind);
    }

    static void resolveArrayBoundsOnType(
        Sema& self, compiler::parse::Type& type, const std::vector<std::string>& scopeNamespaces)
    {
        if ((type.arrayLength == 0) && (type.arrayLengthExpr != nullptr)) {
            resolveArrayLengthExpr(self, type, scopeNamespaces);
        }
        if (hasCanonicalKind(self, type, compiler::parse::TypeNodeKind::Array)) {
            type.canonicalType = resolveCanonicalArrayIterative(self, type.canonicalType, scopeNamespaces);
            const compiler::parse::TypeNode& outerNode = self.tu_->typeSystem->nodeOf(type.canonicalType.id);
            if (outerNode.arrayLength > 0) {
                type.arrayLength = outerNode.arrayLength;
                type.arrayLengthParam.clear();
            }
        } else if (type.isPointer() && hasCanonicalKind(self, type, compiler::parse::TypeNodeKind::Pointer)) {
            resolvePointeeArrayBound(self, type, scopeNamespaces);
        } else if ((type.arrayLength == 0) && !type.arrayLengthParam.empty()) {
            uint64_t resolvedLen = 0;
            if (resolveConstArrayBound(self, type.arrayLengthParam, scopeNamespaces, resolvedLen)) {
                type.arrayLength = resolvedLen;
                type.arrayLengthParam.clear();
            }
        }
        // No action required for remaining cases.
    }

    static void resolvePointeeArrayBound(
        Sema& self, compiler::parse::Type& type, const std::vector<std::string>& scopeNamespaces)
    {
        const compiler::parse::QualType pointeeQt = self.tu_->typeSystem->nodeOf(type.canonicalType.id).pointee;
        if (!pointeeQt.isValid() || (self.tu_->typeSystem->kindOf(pointeeQt) != compiler::parse::TypeNodeKind::Array)) {
            return;
        }
        const compiler::parse::QualType resolved = resolveCanonicalArrayIterative(self, pointeeQt, scopeNamespaces);
        if (resolved.id != pointeeQt.id) {
            compiler::parse::QualType newPtr = self.tu_->typeSystem->getPointerTo(resolved);
            newPtr.quals                     = type.canonicalType.quals;
            type.canonicalType               = newPtr;
        }
    }

    static void resolveArrayLengthExpr(
        Sema& self, compiler::parse::Type& type, const std::vector<std::string>& scopeNamespaces)
    {
        const std::vector<std::string> savedNs = self.activeNamespaces_;
        if (!scopeNamespaces.empty()) {
            self.activeNamespaces_ = scopeNamespaces;
        }
        int64_t arrLen       = 0;
        bool resolvedArrExpr = false;
        const size_t diags   = self.diagnostics_.snapshot();
        if (self.analyzeExpr(type.arrayLengthExpr) && self.evalConstExpr(type.arrayLengthExpr, arrLen)
            && (arrLen > 0)) {
            resolvedArrExpr = true;
        }
        self.diagnostics_.restore(diags);
        self.activeNamespaces_ = savedNs;
        if (!resolvedArrExpr) {
            return;
        }
        type.arrayLength     = static_cast<uint64_t>(arrLen);
        type.arrayLengthExpr = nullptr;
        if (type.canonicalType.isValid() && (self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr)
            && (self.tu_->typeSystem->kindOf(type.canonicalType) == compiler::parse::TypeNodeKind::Array)) {
            const compiler::parse::QualType elemQt = self.tu_->typeSystem->nodeOf(type.canonicalType.id).elementType;
            type.canonicalType                     = self.tu_->typeSystem->getArrayOf(elemQt, type.arrayLength);
        }
    }

    static std::vector<std::string> splitQualifiedSegments(const std::string& qualName)
    {
        std::vector<std::string> parts;
        size_t pos = 0;
        while (pos < qualName.size()) {
            const size_t next = qualName.find("::", pos);
            if (next == std::string::npos) {
                parts.push_back(qualName.substr(pos));
                break;
            }
            if (next > pos) {
                parts.push_back(qualName.substr(pos, next - pos));
            }
            pos = next + 2;
        }
        return parts;
    }

    static bool resolvePendingAlias(
        Sema& self, compiler::parse::TypeAliasDecl* pendingDecl, compiler::parse::Type& outAliased)
    {
        self.pendingAliases_.erase(pendingDecl->qualifiedName);
        if (pendingDecl->name != pendingDecl->qualifiedName) {
            const decltype((self.pendingAliases_).end()) sit = self.pendingAliases_.find(pendingDecl->name);
            if ((sit != self.pendingAliases_.end()) && (sit->second == pendingDecl)) {
                self.pendingAliases_.erase(sit);
            }
        }
        std::vector<std::string> aliasNs;
        const size_t sep = pendingDecl->qualifiedName.rfind("::");
        if (sep != std::string::npos) {
            aliasNs = splitQualifiedSegments(pendingDecl->qualifiedName.substr(0, sep));
        }
        const compiler::parse::Type resolved      = self.resolveType(pendingDecl->targetType, aliasNs);
        self.aliases_[pendingDecl->qualifiedName] = resolved;
        if ((pendingDecl->name != pendingDecl->qualifiedName) && !self.aliases_.contains(pendingDecl->name)) {
            self.aliases_[pendingDecl->name] = resolved;
        }
        outAliased = resolved;
        return true;
    }

    static bool tryLookupAlias(Sema& self, const std::string& name, compiler::parse::Type& outAliased)
    {
        using bitIter = decltype((self.blockUsings_).rbegin());
        for (bitIter bit = self.blockUsings_.rbegin(); bit != self.blockUsings_.rend(); ++bit) {
            for (decltype((*bit).rbegin()) uit = bit->rbegin(); uit != bit->rend(); ++uit) {
                const compiler::parse::UsingDecl* ud = *uit;
                if ((ud != nullptr) && ud->isTypeAlias && (ud->name == name)) {
                    outAliased = ud->aliasTarget;
                    return true;
                }
            }
        }
        const decltype((self.aliases_).end()) it = self.aliases_.find(name);
        if (it != self.aliases_.end()) {
            outAliased = it->second;
            return true;
        }
        // [ISO/IEC 14882:2024 §13.7.3] Resolve deferred template-id aliases on demand.
        const decltype((self.pendingAliases_).end()) pit = self.pendingAliases_.find(name);
        if ((pit != self.pendingAliases_.end()) && (pit->second != nullptr)) {
            return resolvePendingAlias(self, pit->second, outAliased);
        }
        return false;
    }

    static void validateElaboratedClassTag(Sema& self, const compiler::parse::StructDecl* sd, uint8_t elabTag)
    {
        if ((sd == nullptr) || ((elabTag != 1u) && (elabTag != 2u))) {
            return;
        }
        if ((elabTag == 2u) != sd->isUnion) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::ExpectedType, compiler::diag::SourceLocation {},
                "elaborated tag mismatch");
        }
    }

    static std::vector<std::string> buildScopeCandidates(
        const Sema& self, const std::string& name, const std::vector<std::string>& scopeNamespaces)
    {
        std::vector<std::string> cands;
        std::string sgName;
        if (self.scopeGraph_.resolveTypeName(name, scopeNamespaces, self.blockUsings_, sgName)) {
            cands.push_back(sgName);
        }
        if (!self.activeStruct_.empty() && (name.find("::") == std::string::npos)) {
            cands.push_back(self.activeStruct_ + "::" + name);
        }
        std::string prefix;
        for (size_t n = scopeNamespaces.size(); n > 0; --n) {
            prefix.clear();
            if (scopeNamespaces[n - 1].find("::") != std::string::npos) {
                prefix = scopeNamespaces[n - 1];
                prefix.append("::");
            } else {
                for (size_t i = 0; i < n; ++i) {
                    prefix.append(scopeNamespaces[i]);
                    prefix.append("::");
                }
            }
            cands.push_back(prefix + name);
        }
        cands.push_back(name);
        return cands;
    }

    static compiler::parse::Type resolveEnumType(
        Sema& self, compiler::parse::Type type, const std::vector<std::string>& scopeNamespaces)
    {
        // [ISO/IEC 14882:2024 §6.5.5 / §9.2.9.4] Resolve and validate elaborated enum specifiers.
        const std::vector<std::string> enumCands = buildScopeCandidates(self, type.structName, scopeNamespaces);
        for (const std::string& cand : enumCands) {
            const decltype((self.enums_).end()) eit = self.enums_.find(cand);
            if ((eit != self.enums_.end()) && (eit->second != nullptr)) {
                type.structName         = cand;
                type.enumUnderlyingBase = eit->second->underlyingType.base;
                type.elaboratedTag      = 0;
                return type;
            }
        }
        if (type.elaboratedTag == 3u) {
            validateElaboratedEnumCands(self, enumCands);
        }
        type.elaboratedTag = 0;
        return type;
    }

    static void validateElaboratedEnumCands(Sema& self, const std::vector<std::string>& enumCands)
    {
        for (const std::string& cand : enumCands) {
            if (self.structs_.contains(cand)) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::ExpectedType,
                    compiler::diag::SourceLocation {}, "elaborated enum cannot name class");
                return;
            }
            compiler::parse::Type aliased;
            if (tryLookupAlias(self, cand, aliased)) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::ExpectedType,
                    compiler::diag::SourceLocation {}, "elaborated enum cannot name alias");
                return;
            }
        }
    }

    static void mergeQualifierFlags(compiler::parse::Type& base, const compiler::parse::Type& wrapper)
    {
        if (wrapper.pointerDepth > 0) {
            base.isPointeeConst    = base.isPointeeConst || base.isConst || wrapper.isPointeeConst;
            base.isPointeeVolatile = base.isPointeeVolatile || base.isVolatile || wrapper.isPointeeVolatile;
            base.isConst           = wrapper.isConst;
            base.isVolatile        = wrapper.isVolatile;
            base.pointerDepth      = static_cast<uint8_t>(base.pointerDepth + wrapper.pointerDepth);
        } else {
            base.isConst           = base.isConst || wrapper.isConst;
            base.isVolatile        = base.isVolatile || wrapper.isVolatile;
            base.isPointeeConst    = base.isPointeeConst || wrapper.isPointeeConst;
            base.isPointeeVolatile = base.isPointeeVolatile || wrapper.isPointeeVolatile;
        }
        base.isReference = base.isReference || wrapper.isReference;
        base.isRvalueRef = base.isRvalueRef || wrapper.isRvalueRef;
    }

    static compiler::parse::QualType rewrapWrapperArrays(
        compiler::parse::TypeSystem& ts, compiler::parse::QualType wQt, compiler::parse::QualType leafQt)
    {
        std::vector<compiler::parse::TypeNode> nodes;
        compiler::parse::QualType cur = wQt;
        while (cur.isValid() && (ts.kindOf(cur) == compiler::parse::TypeNodeKind::Array)) {
            const compiler::parse::TypeNode wn = ts.nodeOf(cur.id);
            nodes.push_back(wn);
            cur = wn.elementType;
        }
        compiler::parse::QualType out = leafQt;
        for (size_t i = nodes.size(); i > 0u; --i) {
            out = ts.getArrayOf(out, nodes[i - 1u].arrayLength, nodes[i - 1u].arrayLengthParam);
        }
        return out;
    }

    static compiler::parse::Type applyQualifiers(
        Sema& self, compiler::parse::Type base, const compiler::parse::Type& wrapper)
    {
        // Snapshot base before wrapper flags/bounds overwrite it so internLegacyType does not double-wrap arrays.
        const compiler::parse::Type origBase = base;
        mergeQualifierFlags(base, wrapper);
        if (wrapper.arrayLength > 0) {
            base.arrayLength = wrapper.arrayLength;
        }
        if (!wrapper.arrayLengthParam.empty()) {
            base.arrayLengthParam = wrapper.arrayLengthParam;
        }
        if (wrapper.arrayLengthExpr != nullptr) {
            base.arrayLengthExpr = wrapper.arrayLengthExpr;
        }
        const bool hasTs = (self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr);
        if (hasTs && wrapper.canonicalType.isValid()
            && (self.tu_->typeSystem->kindOf(wrapper.canonicalType) == compiler::parse::TypeNodeKind::Array)) {
            const compiler::parse::QualType baseLeaf = origBase.canonicalType.isValid()
                ? origBase.canonicalType
                : self.tu_->typeSystem->internLegacyType(origBase);
            base.canonicalType = rewrapWrapperArrays(*self.tu_->typeSystem, wrapper.canonicalType, baseLeaf);
        }
        if (hasTs && base.canonicalType.isValid()) {
            applyCanonicalPtrRefWrappers(*self.tu_->typeSystem, base, wrapper);
        }
        base.memberTypeName.clear();
        return base;
    }

    static void applyCanonicalPtrRefWrappers(
        compiler::parse::TypeSystem& ts, compiler::parse::Type& base, const compiler::parse::Type& wrapper)
    {
        for (uint8_t pi = 0; pi < wrapper.pointerDepth; ++pi) {
            compiler::parse::CVQualifiers ptrQuals {};
            if ((pi + 1 == wrapper.pointerDepth) && !wrapper.isReference) {
                ptrQuals.isConst    = wrapper.isConst;
                ptrQuals.isVolatile = wrapper.isVolatile;
            }
            base.canonicalType = ts.getPointerTo(base.canonicalType, ptrQuals);
        }
        if (wrapper.isReference) {
            base.canonicalType
                = wrapper.isRvalueRef ? ts.getRValueRefTo(base.canonicalType) : ts.getLValueRefTo(base.canonicalType);
        }
    }

    static bool resolveNonInstMemberAlias(Sema& self, const std::string& ownerName, const std::string& memberLeaf,
        const compiler::parse::Type& type, compiler::parse::Type& outType)
    {
        static thread_local int s_memberAliasDepth = 0;
        if (s_memberAliasDepth >= 8) {
            return false;
        }
        const decltype((self.structs_).end()) osit = self.structs_.find(ownerName);
        if ((osit == self.structs_.end()) || (osit->second == nullptr) || osit->second->isTemplateInstantiation) {
            return false;
        }
        const std::string targetTag = "__type_alias__:" + memberLeaf;
        for (const compiler::parse::VarDeclStmt* sc : osit->second->staticConstants) {
            if ((sc == nullptr) || (sc->name != targetTag)) {
                continue;
            }
            MemberAliasDepthGuard guard(s_memberAliasDepth);
            const std::vector<std::string> ownerNs = splitQualifiedSegments(ownerName.substr(0, ownerName.find('<')));
            const compiler::parse::Type resolved   = self.resolveType(sc->richType, ownerNs);
            if (resolved.base != compiler::parse::BaseTypeKind::TemplateParam) {
                self.aliases_[ownerName + "::" + memberLeaf] = resolved;
                outType                                      = applyQualifiers(self, resolved, type);
                return true;
            }
            break;
        }
        return false;
    }
};

namespace detail {

compiler::parse::Type applyQualifiers(Sema& self, compiler::parse::Type base, const compiler::parse::Type& wrapper)
{
    return SemaAccess<SemaCoreType2LocalTag>::applyQualifiers(self, base, wrapper);
}

std::vector<std::string> buildScopeCandidates(
    const Sema& self, const std::string& name, const std::vector<std::string>& scopeNamespaces)
{
    return SemaAccess<SemaCoreType2LocalTag>::buildScopeCandidates(self, name, scopeNamespaces);
}

void resolveArrayBoundsOnType(Sema& self, compiler::parse::Type& type, const std::vector<std::string>& scopeNamespaces)
{
    SemaAccess<SemaCoreType2LocalTag>::resolveArrayBoundsOnType(self, type, scopeNamespaces);
}

compiler::parse::Type resolveEnumType(
    Sema& self, compiler::parse::Type type, const std::vector<std::string>& scopeNamespaces)
{
    return SemaAccess<SemaCoreType2LocalTag>::resolveEnumType(self, type, scopeNamespaces);
}

bool resolveNonInstMemberAlias(Sema& self, const std::string& ownerName, const std::string& memberLeaf,
    const compiler::parse::Type& type, compiler::parse::Type& outType)
{
    return SemaAccess<SemaCoreType2LocalTag>::resolveNonInstMemberAlias(self, ownerName, memberLeaf, type, outType);
}

bool tryLookupAlias(Sema& self, const std::string& name, compiler::parse::Type& outAliased)
{
    return SemaAccess<SemaCoreType2LocalTag>::tryLookupAlias(self, name, outAliased);
}

void validateElaboratedClassTag(Sema& self, const compiler::parse::StructDecl* sd, uint8_t elabTag)
{
    SemaAccess<SemaCoreType2LocalTag>::validateElaboratedClassTag(self, sd, elabTag);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
