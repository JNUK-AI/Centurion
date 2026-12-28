/**
 * @file SemaCoreTypeInternal.hpp
 * @brief Internal type-resolution helper declarations for split Sema type units.
 */
#pragma once

#include "SemaCoreInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

namespace detail {

compiler::parse::Type applyQualifiers(Sema& self, compiler::parse::Type base, const compiler::parse::Type& wrapper);
std::vector<std::string> buildScopeCandidates(
    const Sema& self, const std::string& name, const std::vector<std::string>& scopeNamespaces);
bool canonicalReachesFunction(const compiler::parse::TypeSystem& ts, compiler::parse::QualType probe);
bool lookupArrayBoundInNs(
    const Sema& self, const std::vector<std::string>& nsList, const std::string& pname, int64_t& outLen);
bool lookupArrayBoundInUsings(const Sema& self, const std::string& pname, int64_t& outLen);
void resolveArrayBoundsOnType(Sema& self, compiler::parse::Type& type, const std::vector<std::string>& scopeNamespaces);
compiler::parse::QualType resolveCanonicalFnWrapper(Sema& self, compiler::parse::TypeSystem& ts,
    compiler::parse::QualType root, const std::vector<std::string>& scopeNamespaces);
compiler::parse::Type resolveDecltypeSpec(
    Sema& self, const compiler::parse::Type& type, const std::vector<std::string>& scopeNamespaces);
compiler::parse::Type resolveEnumType(
    Sema& self, compiler::parse::Type type, const std::vector<std::string>& scopeNamespaces);
bool resolveNonInstMemberAlias(Sema& self, const std::string& ownerName, const std::string& memberLeaf,
    const compiler::parse::Type& type, compiler::parse::Type& outType);
compiler::parse::Type resolveNonTypeExprType(
    Sema& self, compiler::parse::Type type, const std::vector<std::string>& scopeNamespaces);
compiler::parse::Type resolveTypeImpl(
    Sema& self, compiler::parse::Type type, const std::vector<std::string>& scopeNamespaces);
compiler::parse::Type resolveUnderlyingTypeIntrinsic(
    Sema& self, compiler::parse::Type type, const std::vector<std::string>& scopeNamespaces);
bool tryLookupAlias(Sema& self, const std::string& name, compiler::parse::Type& outAliased);
void validateElaboratedClassTag(Sema& self, const compiler::parse::StructDecl* sd, uint8_t elabTag);

} // namespace detail

/// @endcond

} // namespace compiler::sema
