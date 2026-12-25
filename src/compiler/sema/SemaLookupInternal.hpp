/**
 * @file SemaLookupInternal.hpp
 * @brief Internal shared helper declarations for split Sema lookup translation units.
 */
#pragma once

#include "compiler/sema/Sema.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace compiler::sema {

/// @cond INTERNAL
using ScopeNodeMap = std::unordered_map<std::string, ScopeNode*>;

const ScopeNode* findNodeInMap(const ScopeNodeMap& nodesByName, const std::string& qname);
std::string joinNamespacePath(const std::vector<std::string>& segments);
std::string joinPrefixNamespaces(const std::vector<std::string>& activeNamespaces, size_t count);
void splitPrefixAndLeaf(const std::string& qualifiedName, std::string& outPrefix, std::string& outLeaf);
std::string buildUsingDirectivePath(const compiler::parse::UsingDecl* ud);
void mergeFunctionDeclaration(
    std::vector<compiler::parse::FunctionDecl*>& list, compiler::parse::FunctionDecl* fn, bool checkConstMethod);
bool isMatchingUsingDecl(const compiler::parse::UsingDecl* ud, const std::string& leaf);
/// @endcond

} // namespace compiler::sema
