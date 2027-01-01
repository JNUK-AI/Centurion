/**
 * @file SemaCoreType3.cpp
 * @brief Type resolution and template argument substitution helpers for Sema::resolveType (part 3 of 3).
 */
#include "SemaCoreTypeInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreType3LocalTag { };

template <> struct SemaAccess<SemaCoreType3LocalTag> {
    static bool tryMemberInOwner(Sema& self, const std::string& ownerName, const std::string& memberLeaf,
        const compiler::parse::Type& type, compiler::parse::Type& outType)
    {
        const std::string memberKey = ownerName + "::" + memberLeaf;
        compiler::parse::Type memberAliased;
        if (detail::tryLookupAlias(self, memberKey, memberAliased)) {
            outType = detail::applyQualifiers(self, memberAliased, type);
            return true;
        }
        if (detail::resolveNonInstMemberAlias(self, ownerName, memberLeaf, type, outType)) {
            return true;
        }
        if (lookupEnumOrStructMember(self, memberKey, type, outType)) {
            return true;
        }
        const decltype((self.constants_).end()) cit = self.constants_.find(memberKey);
        if (cit != self.constants_.end()) {
            outType            = compiler::parse::Type {};
            outType.base       = compiler::parse::BaseTypeKind::TemplateParam;
            outType.structName = std::to_string(cit->second);
            return true;
        }
        return false;
    }

    static bool lookupEnumOrStructMember(
        Sema& self, const std::string& memberKey, const compiler::parse::Type& type, compiler::parse::Type& outType)
    {
        if (self.enums_.contains(memberKey)) {
            outType            = type;
            outType.base       = compiler::parse::BaseTypeKind::Enum;
            outType.structName = memberKey;
            outType.memberTypeName.clear();
            const decltype((self.enums_).end()) eit = self.enums_.find(memberKey);
            if ((eit != self.enums_.end()) && (eit->second != nullptr)) {
                outType.enumUnderlyingBase = eit->second->underlyingType.base;
            }
            return true;
        }
        if (self.structs_.contains(memberKey)) {
            outType            = type;
            outType.base       = compiler::parse::BaseTypeKind::Struct;
            outType.structName = memberKey;
            outType.memberTypeName.clear();
            return true;
        }
        return false;
    }

    static bool resolveMemberInStruct(Sema& self, const compiler::parse::StructDecl* sd, const std::string& memberLeaf,
        const compiler::parse::Type& type, compiler::parse::Type& outType)
    {
        if ((sd == nullptr) || memberLeaf.empty()) {
            return false;
        }
        if (tryMemberInOwner(self, sd->qualifiedName, memberLeaf, type, outType)) {
            return true;
        }
        std::vector<std::string> baseNames;
        collectBaseClassNames(sd, self.structs_, baseNames);
        for (const std::string& baseName : baseNames) {
            if (tryMemberInOwner(self, baseName, memberLeaf, type, outType)) {
                return true;
            }
        }
        return false;
    }

    static bool resolveMemberOnAlias(Sema& self, const compiler::parse::Type& aliased, const std::string& memberLeaf,
        const compiler::parse::Type& type, compiler::parse::Type& outType)
    {
        if ((aliased.base != compiler::parse::BaseTypeKind::Struct) || aliased.structName.empty()
            || memberLeaf.empty()) {
            return false;
        }
        const std::string memberKey = aliased.structName + "::" + memberLeaf;
        compiler::parse::Type memberAliased;
        if (detail::tryLookupAlias(self, memberKey, memberAliased)) {
            outType = detail::applyQualifiers(self, memberAliased, type);
            return true;
        }
        if (lookupEnumOrStructMember(self, memberKey, type, outType)) {
            return true;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(aliased.structName);
        if ((sit != self.structs_.end()) && (sit->second != nullptr)) {
            return resolveMemberInStruct(self, sit->second, memberLeaf, type, outType);
        }
        return false;
    }

    static void refreshInstantiatedCanonicalType(const Sema& self, compiler::parse::Type& type)
    {
        // @satisfies REQ-CPP23-13.8-03-L02
        if ((self.tu_ == nullptr) || (self.tu_->typeSystem == nullptr)) {
            return;
        }
        compiler::parse::TypeSystem& ts     = *self.tu_->typeSystem;
        const compiler::parse::QualType old = type.canonicalType;
        if (old.isValid() && ts.isArray(old) && ts.isArray(ts.nodeOf(old.id).pointee)) {
            return;
        }
        type.canonicalType = compiler::parse::QualType {};
        type.canonicalType = ts.internLegacyType(type);
    }

    static compiler::parse::Type resolveInstantiatedStructType(
        Sema& self, compiler::parse::Type type, const std::string& instName)
    {
        if (!type.memberTypeName.empty()) {
            return resolveInstantiatedMemberType(self, type, instName);
        }
        compiler::parse::Type aliased;
        if (detail::tryLookupAlias(self, instName, aliased)) {
            if ((type.elaboratedTag != 1u) && (type.elaboratedTag != 2u)) {
                return detail::applyQualifiers(self, aliased, type);
            }
            if (!self.structs_.contains(instName)) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::ExpectedType,
                    compiler::diag::SourceLocation {}, "elaborated class cannot name alias");
                type.elaboratedTag = 0;
                return type;
            }
            detail::validateElaboratedClassTag(self, self.structs_.at(instName), type.elaboratedTag);
        } else if ((type.elaboratedTag == 1u) || (type.elaboratedTag == 2u)) {
            const decltype((self.structs_).end()) sit = self.structs_.find(instName);
            if (sit != self.structs_.end()) {
                detail::validateElaboratedClassTag(self, sit->second, type.elaboratedTag);
            }
        }
        // No action required for remaining cases.
        type.structName = instName;
        type.memberTypeName.clear();
        type.templateArgs.clear();
        type.hasTemplateArgs = false;
        type.elaboratedTag   = 0;
        refreshInstantiatedCanonicalType(self, type);
        return type;
    }

    static compiler::parse::Type resolveInstantiatedMemberType(
        Sema& self, compiler::parse::Type type, const std::string& instName)
    {
        compiler::parse::Type targetAlias;
        if (detail::tryLookupAlias(self, instName, targetAlias)) {
            compiler::parse::Type resolvedMem;
            if (resolveMemberOnAlias(self, targetAlias, type.memberTypeName, type, resolvedMem)) {
                return resolvedMem;
            }
        }
        compiler::parse::Type aliased;
        if (detail::tryLookupAlias(self, instName + "::" + type.memberTypeName, aliased)) {
            return detail::applyQualifiers(self, aliased, type);
        }
        const decltype((self.constants_).end()) cit = self.constants_.find(instName + "::" + type.memberTypeName);
        if (cit != self.constants_.end()) {
            compiler::parse::Type valT;
            valT.base       = compiler::parse::BaseTypeKind::TemplateParam;
            valT.structName = std::to_string(cit->second);
            return valT;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(instName);
        if ((sit != self.structs_.end()) && (sit->second != nullptr)) {
            compiler::parse::Type resolvedMem;
            if (resolveMemberInStruct(self, sit->second, type.memberTypeName, type, resolvedMem)) {
                return resolvedMem;
            }
        }
        type.structName = instName;
        type.templateArgs.clear();
        type.hasTemplateArgs = false;
        return type;
    }

    static bool tryResolveVarTemplateArg(Sema& self, const compiler::parse::Type& type,
        const std::vector<std::string>& scopeNamespaces, compiler::parse::Type& outValT)
    {
        if (!type.memberTypeName.empty()) {
            return false;
        }
        const std::vector<std::string> varCands = buildVarTemplateCands(self, type.structName, scopeNamespaces);
        for (const std::string& vc : varCands) {
            if (!isVarTemplateDecl(self, vc)) {
                continue;
            }
            compiler::parse::QualifiedRefExpr tmpQref;
            tmpQref.name            = type.structName;
            tmpQref.templateArgs    = type.templateArgs;
            tmpQref.hasTemplateArgs = true;
            const size_t snap       = self.diagnostics_.snapshot();
            if (!self.instantiateVarTemplate(&tmpQref, vc)) {
                self.diagnostics_.restore(snap);
                continue;
            }
            if (tmpQref.hasConstValue) {
                outValT            = compiler::parse::Type {};
                outValT.base       = compiler::parse::BaseTypeKind::TemplateParam;
                outValT.structName = (tmpQref.richType.base == compiler::parse::BaseTypeKind::Bool)
                    ? (tmpQref.constValue != 0 ? "true" : "false")
                    : std::to_string(tmpQref.constValue);
                return true;
            }
        }
        return false;
    }

    static std::vector<std::string> buildVarTemplateCands(
        const Sema& self, const std::string& name, const std::vector<std::string>& scopeNamespaces)
    {
        std::vector<std::string> varCands;
        std::string sgVar;
        if (self.scopeGraph_.resolveValueOrConstantName(name, scopeNamespaces, self.blockUsings_, sgVar)
            && !sgVar.empty()) {
            varCands.push_back(sgVar);
        }
        for (size_t n = scopeNamespaces.size(); n > 0; --n) {
            std::string prefix;
            for (size_t i = 0; i < n; ++i) {
                if (i > 0) {
                    prefix.append("::");
                }
                prefix.append(scopeNamespaces[i]);
            }
            if (!prefix.empty()) {
                varCands.push_back(prefix + "::" + name);
            }
        }
        varCands.push_back(name);
        return varCands;
    }

    static bool isVarTemplateDecl(const Sema& self, const std::string& vc)
    {
        for (const compiler::parse::TemplateDecl* td : self.templates_) {
            if ((td != nullptr) && (td->templatedVar != nullptr) && ((td->qualifiedName == vc) || (td->name == vc))) {
                return true;
            }
        }
        return false;
    }

    static bool tryResolveTypeCandidate(Sema& self, compiler::parse::Type& type, const std::string& cand)
    {
        if ((type.elaboratedTag == 1u) || (type.elaboratedTag == 2u)) {
            return tryResolveElaboratedClassCand(self, type, cand);
        }
        compiler::parse::Type aliased;
        if (detail::tryLookupAlias(self, cand, aliased)) {
            if (!type.memberTypeName.empty()) {
                compiler::parse::Type resolvedMem;
                if (resolveMemberOnAlias(self, aliased, type.memberTypeName, type, resolvedMem)) {
                    type = resolvedMem;
                    return true;
                }
            }
            type = detail::applyQualifiers(self, aliased, type);
            return true;
        }
        if (self.enums_.contains(cand)) {
            type.base                               = compiler::parse::BaseTypeKind::Enum;
            type.structName                         = cand;
            const decltype((self.enums_).end()) eit = self.enums_.find(cand);
            if ((eit != self.enums_.end()) && (eit->second != nullptr)) {
                type.enumUnderlyingBase = eit->second->underlyingType.base;
            }
            type.elaboratedTag = 0;
            return true;
        }
        if (self.structs_.contains(cand)) {
            if (!type.memberTypeName.empty()) {
                compiler::parse::Type resolvedMem;
                if (resolveMemberInStruct(self, self.structs_.at(cand), type.memberTypeName, type, resolvedMem)) {
                    type = resolvedMem;
                    return true;
                }
            }
            type.structName    = cand;
            type.elaboratedTag = 0;
            return true;
        }
        return false;
    }

    static bool tryResolveElaboratedClassCand(Sema& self, compiler::parse::Type& type, const std::string& cand)
    {
        const decltype((self.structs_).end()) sit = self.structs_.find(cand);
        if ((sit != self.structs_.end()) && (sit->second != nullptr)) {
            detail::validateElaboratedClassTag(self, sit->second, type.elaboratedTag);
            type.structName    = cand;
            type.elaboratedTag = 0;
            return true;
        }
        if (self.enums_.contains(cand)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::ExpectedType, compiler::diag::SourceLocation {},
                "elaborated class cannot name enum");
            type.elaboratedTag = 0;
            return true;
        }
        compiler::parse::Type aliased;
        if (detail::tryLookupAlias(self, cand, aliased)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::ExpectedType, compiler::diag::SourceLocation {},
                "elaborated class cannot name alias");
            type.elaboratedTag = 0;
            return true;
        }
        return false;
    }

    static bool tryResolveNestedAliasCandidate(Sema& self, const std::string& cand,
        const std::vector<std::string>& scopeNamespaces, const compiler::parse::Type& type,
        compiler::parse::Type& outResolved)
    {
        const size_t sep = cand.rfind("::");
        if ((sep == std::string::npos) || (sep == 0)) {
            return false;
        }
        const std::string parentName = cand.substr(0, sep);
        const std::string memberLeaf = cand.substr(sep + 2);
        compiler::parse::Type parentAliased;
        bool hasParent = detail::tryLookupAlias(self, parentName, parentAliased);
        if (!hasParent) {
            std::string sgParent;
            if (self.scopeGraph_.resolveTypeName(parentName, scopeNamespaces, self.blockUsings_, sgParent)) {
                hasParent = detail::tryLookupAlias(self, sgParent, parentAliased);
            }
        }
        if (hasParent && resolveMemberOnAlias(self, parentAliased, memberLeaf, type, outResolved)) {
            return true;
        }
        decltype((self.structs_).end()) sit = self.structs_.find(parentName);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            std::string sgParent;
            if (self.scopeGraph_.resolveTypeName(parentName, scopeNamespaces, self.blockUsings_, sgParent)) {
                sit = self.structs_.find(sgParent);
            }
        }
        if ((sit != self.structs_.end()) && (sit->second != nullptr)) {
            return resolveMemberInStruct(self, sit->second, memberLeaf, type, outResolved);
        }
        return false;
    }

    static compiler::parse::Type resolveTypeImpl(
        Sema& self, compiler::parse::Type type, const std::vector<std::string>& scopeNamespaces)
    {
        if (type.decltypeExpr != nullptr) {
            return detail::resolveDecltypeSpec(self, type, scopeNamespaces);
        }
        if (type.nonTypeExpr != nullptr) {
            return detail::resolveNonTypeExprType(self, type, scopeNamespaces);
        }
        if (type.isUnderlyingType && !type.templateArgs.empty()) {
            return detail::resolveUnderlyingTypeIntrinsic(self, type, scopeNamespaces);
        }
        if (type.canonicalType.isValid() && (self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr)
            && detail::canonicalReachesFunction(*self.tu_->typeSystem, type.canonicalType)) {
            type.canonicalType
                = detail::resolveCanonicalFnWrapper(self, *self.tu_->typeSystem, type.canonicalType, scopeNamespaces);
            return type;
        }
        detail::resolveArrayBoundsOnType(self, type, scopeNamespaces);
        if (type.base != compiler::parse::BaseTypeKind::Struct) {
            if (type.base == compiler::parse::BaseTypeKind::Enum) {
                return detail::resolveEnumType(self, type, scopeNamespaces);
            }
            if ((type.base == compiler::parse::BaseTypeKind::MemberPointer) && !type.structName.empty()) {
                const std::vector<std::string> candidates
                    = detail::buildScopeCandidates(self, type.structName, scopeNamespaces);
                for (const std::string& cand : candidates) {
                    if (self.structs_.contains(cand)) {
                        type.structName = cand;
                        break;
                    }
                }
            }
            type.elaboratedTag = 0;
            return type;
        }
        return resolveStructOrAliasType(self, type, scopeNamespaces);
    }

    // [ISO/IEC 14882:2024 §13.8, §9.9] Bind imported nested types to the actual base specialisation.
    // @satisfies REQ-CPP23-13.8-01-L05
    static bool resolveImportedType(Sema& self, const std::string& owner, compiler::parse::Type& type)
    {
        const decltype((self.structs_).end()) it = self.structs_.find(owner);
        if ((it == self.structs_.end()) || (it->second == nullptr) || !it->second->isTemplateInstantiation) {
            return false;
        }
        for (const compiler::parse::UsingDecl* decl : it->second->memberUsings) {
            if ((decl != nullptr) && (decl->name == type.structName) && !decl->scopes.empty()) {
                return resolveImportedBase(self, it->second, decl->scopes.back(), type);
            }
        }
        return false;
    }

    static bool resolveImportedBase(
        Sema& self, const compiler::parse::StructDecl* owner, const std::string& qualifier, compiler::parse::Type& type)
    {
        std::vector<std::string> bases;
        collectBaseClassNames(owner, self.structs_, bases);
        std::string match;
        for (const std::string& base : bases) {
            const std::string name = base.substr(0, base.find('<'));
            if ((name == qualifier) || name.ends_with("::" + qualifier)) {
                if (!match.empty()) {
                    return false;
                }
                match = base;
            }
        }
        compiler::parse::Type resolved;
        if (match.empty() || !tryMemberInOwner(self, match, type.structName, type, resolved)) {
            return false;
        }
        type = resolved;
        return true;
    }

    static bool tryImportedType(
        Sema& self, compiler::parse::Type& type, const std::vector<std::string>& scopeNamespaces)
    {
        return !type.hasTemplateArgs && type.templateArgs.empty() && (type.structName.find("::") == std::string::npos)
            && (resolveImportedType(self, self.activeStruct_, type)
                || (!scopeNamespaces.empty() && resolveImportedType(self, scopeNamespaces.back(), type)));
    }

    /** @brief Look up a local integral argument without searching scoped enumerators [temp.arg.nontype].
     * @satisfies REQ-CPP23-9-01-L15
     */
    static bool localIntegralArgument(const Sema& self, const compiler::parse::Type& arg, int64_t& value)
    {
        if (arg.structName.empty() || arg.hasTemplateArgs || !arg.memberTypeName.empty()
            || (arg.nonTypeExpr != nullptr)) {
            return false;
        }
        using Scope = decltype(self.localConstValues_.rbegin());
        for (Scope it = self.localConstValues_.rbegin(); it != self.localConstValues_.rend(); ++it) {
            const decltype(it->end()) entry = it->find(arg.structName);
            if (entry != it->end()) {
                return entry->second.toInt64(value);
            }
        }
        return false;
    }

    static compiler::parse::Type resolveStructOrAliasType(
        Sema& self, compiler::parse::Type type, const std::vector<std::string>& scopeNamespaces)
    {
        for (compiler::parse::Type& arg : type.templateArgs) {
            // [temp.arg.nontype] Use the value in the specialisation key.
            // @satisfies REQ-CPP23-9-01-L15
            int64_t value = 0;
            if (localIntegralArgument(self, arg, value)) {
                arg.base       = compiler::parse::BaseTypeKind::TemplateParam;
                arg.structName = std::to_string(value);
            } else if ((arg.base != compiler::parse::BaseTypeKind::TemplateParam) || (arg.nonTypeExpr != nullptr)) {
                arg = self.resolveType(arg, scopeNamespaces);
            } else {
                // Preserve unresolved dependent parameters for subsequent substitution.
            }
        }
        if (type.hasTemplateArgs || !type.templateArgs.empty()) {
            const std::string instName
                = self.instantiateStructTemplate(type.structName, type.templateArgs, scopeNamespaces);
            if (!instName.empty()) {
                return resolveInstantiatedStructType(self, type, instName);
            }
            compiler::parse::Type valT;
            if (tryResolveVarTemplateArg(self, type, scopeNamespaces, valT)) {
                return valT;
            }
        }
        if (tryImportedType(self, type, scopeNamespaces)) {
            return type;
        }
        const std::vector<std::string> candidates
            = detail::buildScopeCandidates(self, type.structName, scopeNamespaces);
        for (const std::string& cand : candidates) {
            if (tryResolveTypeCandidate(self, type, cand)) {
                return type;
            }
        }
        for (const std::string& cand : candidates) {
            compiler::parse::Type resolvedMem;
            if (tryResolveNestedAliasCandidate(self, cand, scopeNamespaces, type, resolvedMem)) {
                return resolvedMem;
            }
        }
        type.elaboratedTag = 0;
        return type;
    }
};

namespace detail {

compiler::parse::Type resolveTypeImpl(
    Sema& self, compiler::parse::Type type, const std::vector<std::string>& scopeNamespaces)
{
    return SemaAccess<SemaCoreType3LocalTag>::resolveTypeImpl(self, type, scopeNamespaces);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
