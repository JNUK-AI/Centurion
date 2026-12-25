/**
 * @file SemaLookupNames.cpp
 * @brief ScopeGraph type and value lookup and Sema call-candidate collection.
 */
#include "SemaLookupInternal.hpp"

#include <algorithm>
#include <queue>
#include <unordered_set>

namespace compiler::sema {

/// @cond INTERNAL
namespace {

/**
 * @brief Translation-unit tag specialising SemaAccess for lookup helpers.
 */
struct SemaLookupTag { };

/**
 * @brief Bundle of lookup output parameters to keep helper parameter lists concise.
 */
struct ScopeLookupQuery {
    const ScopeNodeMap& nodesByName;
    const std::string& leaf;
    std::string& outResolved;
    bool needsChain { false };
};

/**
 * @brief Check whether a scope node or its inline children declare a type entry for leaf.
 * @param node Namespace node to inspect.
 * @param leaf Terminal type identifier.
 * @param foundKey Output resolved key (may require using-chain expansion).
 * @param outNeedsChain True when foundKey came from usingDecls.
 * @return True if found directly or via an inline child.
 */
bool findRawTypeInNode(const ScopeNode* node, const std::string& leaf, std::string& foundKey, bool& outNeedsChain)
{
    outNeedsChain = false;
    if (node == nullptr) {
        return false;
    }
    if (node->aliases.contains(leaf) || node->enums.contains(leaf) || node->structs.contains(leaf)) {
        foundKey = node->qualifiedName.empty() ? leaf : (node->qualifiedName + "::" + leaf);
        return true;
    }
    const decltype((node->usingDecls).end()) uit = node->usingDecls.find(leaf);
    if (uit != node->usingDecls.end()) {
        foundKey      = uit->second;
        outNeedsChain = true;
        return true;
    }
    for (const ScopeNode* ic : node->inlineChildren) {
        if (ic->aliases.contains(leaf) || ic->enums.contains(leaf) || ic->structs.contains(leaf)) {
            foundKey = ic->qualifiedName + "::" + leaf;
            return true;
        }
        const decltype((ic->usingDecls).end()) icUit = ic->usingDecls.find(leaf);
        if (icUit != ic->usingDecls.end()) {
            foundKey      = icUit->second;
            outNeedsChain = true;
            return true;
        }
    }
    return false;
}

/**
 * @brief Check whether a scope node or its inline children declare a value/constant entry for leaf.
 * @param node Namespace node to inspect.
 * @param leaf Terminal value identifier.
 * @param foundKey Output resolved key (may require using-chain expansion).
 * @param outNeedsChain True when foundKey came from usingDecls.
 * @return True if found directly or via an inline child.
 */
bool findRawValueInNode(const ScopeNode* node, const std::string& leaf, std::string& foundKey, bool& outNeedsChain)
{
    outNeedsChain = false;
    if (node == nullptr) {
        return false;
    }
    if (node->constants.contains(leaf) || node->globals.contains(leaf)) {
        foundKey = node->qualifiedName.empty() ? leaf : (node->qualifiedName + "::" + leaf);
        return true;
    }
    if (!node->usingEnums.empty()) {
        foundKey = node->usingEnums.front() + "::" + leaf;
        return true;
    }
    const decltype((node->usingDecls).end()) uit = node->usingDecls.find(leaf);
    if (uit != node->usingDecls.end()) {
        foundKey      = uit->second;
        outNeedsChain = true;
        return true;
    }
    for (const ScopeNode* ic : node->inlineChildren) {
        if (ic->constants.contains(leaf) || ic->globals.contains(leaf)) {
            foundKey = ic->qualifiedName + "::" + leaf;
            return true;
        }
        const decltype((ic->usingDecls).end()) icUit = ic->usingDecls.find(leaf);
        if (icUit != ic->usingDecls.end()) {
            foundKey      = icUit->second;
            outNeedsChain = true;
            return true;
        }
    }
    return false;
}

/**
 * @brief Enqueue one base name if non-empty, unvisited, and within the 64-class BFS cap.
 * @param baseName Qualified base class name.
 * @param visited Visited class set bounded to 64 entries.
 * @param pending BFS work queue.
 */
void enqueueBoundedBaseName(
    const std::string& baseName, std::unordered_set<std::string>& visited, std::queue<std::string>& pending)
{
    if (!baseName.empty() && (visited.size() < 64u) && visited.insert(baseName).second) {
        pending.push(baseName);
    }
}

/**
 * @brief Enqueue all base qualified names from a BaseSubobjectInfo list.
 * @param infos Subobject descriptors.
 * @param visited Visited class set bounded to 64 entries.
 * @param pending BFS work queue.
 */
void enqueueSubobjectBases(const std::vector<compiler::parse::BaseSubobjectInfo>& infos,
    std::unordered_set<std::string>& visited, std::queue<std::string>& pending)
{
    for (const compiler::parse::BaseSubobjectInfo& info : infos) {
        enqueueBoundedBaseName(info.baseQualifiedName, visited, pending);
    }
}

/**
 * @brief Enqueue direct and virtual base class names from a struct into BFS state.
 * @param cur Current struct declaration.
 * @param visited Visited class set bounded to 64 entries.
 * @param pending BFS work queue.
 */
void enqueueBaseClasses(
    const compiler::parse::StructDecl* cur, std::unordered_set<std::string>& visited, std::queue<std::string>& pending)
{
    enqueueSubobjectBases(cur->baseSubobjects, visited, pending);
    enqueueSubobjectBases(cur->virtualBases, visited, pending);
    for (const compiler::parse::BaseClassSpec& bs : cur->bases) {
        enqueueBoundedBaseName(bs.baseName, visited, pending);
    }
    enqueueBoundedBaseName(cur->baseStructName, visited, pending);
}

/**
 * @brief Check if an enum inside a scope node defines an enumerator matching leaf.
 * @param eScope Scope node owning the enum.
 * @param enumName Unqualified enum name.
 * @param leaf Enumerator identifier to match.
 * @return True when the enumerator exists.
 */
bool enumContainsEnumerator(const ScopeNode* eScope, const std::string& enumName, const std::string& leaf)
{
    if (eScope == nullptr) {
        return false;
    }
    const decltype((eScope->enums).end()) eit = eScope->enums.find(enumName);
    if ((eit == eScope->enums.end()) || (eit->second == nullptr)) {
        return false;
    }
    return std::any_of(eit->second->enumerators.begin(), eit->second->enumerators.end(),
        [&leaf](const auto& entry) { return entry.first == leaf; });
}

using NodeFinderFn = bool (*)(const ScopeNode*, const std::string&, std::string&, bool&);

/**
 * @brief Probe a scope node and optionally its direct using-directives using a lookup callback.
 * @param nsNode Namespace node to search.
 * @param query Lookup query holding node map, leaf identifier, and output fields.
 * @param finder Callback matching (node, leaf, outResolved, outNeedsChain).
 * @return True if matched in nsNode or one of its using-directives.
 */
bool findInScopeOrDirectives(const ScopeNode* nsNode, ScopeLookupQuery& query, NodeFinderFn finder)
{
    if (finder(nsNode, query.leaf, query.outResolved, query.needsChain)) {
        return true;
    }
    if (nsNode == nullptr) {
        return false;
    }
    for (const std::string& dp : nsNode->usingDirectives) {
        if (finder(findNodeInMap(query.nodesByName, dp), query.leaf, query.outResolved, query.needsChain)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Search a qualified scope node and transitive using-directives for a type name.
 * @param startNode Initial canonical scope node.
 * @param query Lookup query holding node map, leaf identifier, and output fields.
 * @return True if found.
 */
bool searchQualifiedTypeNode(const ScopeNode* startNode, ScopeLookupQuery& query)
{
    std::vector<const ScopeNode*> pending;
    std::unordered_set<std::string> visited;
    pending.push_back(startNode);
    while (!pending.empty()) {
        const ScopeNode* cur = pending.back();
        pending.pop_back();
        if ((cur == nullptr) || !visited.insert(cur->qualifiedName).second) {
            continue;
        }
        if (findRawTypeInNode(cur, query.leaf, query.outResolved, query.needsChain)) {
            return true;
        }
        for (const std::string& dp : cur->usingDirectives) {
            pending.push_back(findNodeInMap(query.nodesByName, dp));
        }
    }
    return false;
}

/**
 * @brief Match a single block-scope using declaration for type or value lookup.
 * @param ud Block-scope using declaration.
 * @param query Lookup query holding node map, leaf identifier, and output fields.
 * @param canonFn Callback canonicalizing namespace paths.
 * @param finder Callback inspecting a directive target node.
 * @return True when ud resolves query.leaf.
 */
template <typename CanonFn>
bool matchBlockUsingEntry(
    const compiler::parse::UsingDecl* ud, ScopeLookupQuery& query, CanonFn&& canonFn, NodeFinderFn finder)
{
    if ((ud == nullptr) || ud->isTypeAlias) {
        return false;
    }
    if (isMatchingUsingDecl(ud, query.leaf)) {
        const std::string cp = canonFn(joinNamespacePath(ud->scopes));
        query.outResolved    = cp.empty() ? query.leaf : (cp + "::" + query.leaf);
        query.needsChain     = true;
        return true;
    }
    if (!ud->isDirective) {
        return false;
    }
    const ScopeNode* dNode = findNodeInMap(query.nodesByName, canonFn(buildUsingDirectivePath(ud)));
    return finder(dNode, query.leaf, query.outResolved, query.needsChain);
}

/**
 * @brief Search block-scope using declarations from innermost block outward.
 * @param blockUsings Stack of block-local using declarations.
 * @param query Lookup query holding node map, leaf identifier, and output fields.
 * @param canonFn Callback canonicalizing namespace paths.
 * @param finder Callback inspecting a directive target node.
 * @param allowUsingEnum True during value/constant lookup to consult using-enum entries.
 * @return True when resolved by any block-local using entry.
 */
template <typename CanonFn>
bool searchBlockUsings(const std::vector<std::vector<const compiler::parse::UsingDecl*>>& blockUsings,
    ScopeLookupQuery& query, CanonFn&& canonFn, NodeFinderFn finder, bool allowUsingEnum)
{
    using bitIter = decltype((blockUsings).rbegin());
    for (bitIter bit = blockUsings.rbegin(); bit != blockUsings.rend(); ++bit) {
        for (const compiler::parse::UsingDecl* ud : *bit) {
            if (allowUsingEnum && (ud != nullptr) && !ud->isTypeAlias && ud->isEnum) {
                const std::string ep = canonFn(joinNamespacePath(ud->scopes));
                if (enumContainsEnumerator(findNodeInMap(query.nodesByName, ep), ud->name, query.leaf)) {
                    query.outResolved = (ep.empty() ? ud->name : (ep + "::" + ud->name)) + "::" + query.leaf;
                    return true;
                }
                continue;
            }
            if (matchBlockUsingEntry(ud, query, canonFn, finder)) {
                return true;
            }
        }
    }
    return false;
}

/**
 * @brief Attempt qualified type lookup including canonical prefix fallback.
 * @param startNode Canonical scope node for prefix.
 * @param canonPrefix Canonicalized prefix path.
 * @param rawPrefix Raw prefix path before canonicalisation.
 * @param query Lookup query holding node map, leaf identifier, and output fields.
 * @return True when qualified lookup succeeded.
 */
bool tryResolveQualifiedType(
    const ScopeNode* startNode, const std::string& canonPrefix, const std::string& rawPrefix, ScopeLookupQuery& query)
{
    if (searchQualifiedTypeNode(startNode, query)) {
        return true;
    }
    if (!canonPrefix.empty() && (canonPrefix != rawPrefix)) {
        query.outResolved = canonPrefix + "::" + query.leaf;
        return true;
    }
    return false;
}

} // namespace
/// @endcond

bool ScopeGraph::resolveTypeName(const std::string& rawName, const std::vector<std::string>& activeNamespaces,
    const std::vector<std::vector<const compiler::parse::UsingDecl*>>& blockUsings, std::string& outResolved) const
{
    if (rawName.empty()) {
        return false;
    }
    std::string prefix;
    std::string leaf;
    splitPrefixAndLeaf(rawName, prefix, leaf);
    ScopeLookupQuery query { nodesByName_, leaf, outResolved, false };
    auto canonFn
        = [this, &activeNamespaces](const std::string& p) { return canonicalizeNamespace(p, activeNamespaces); };
    if (!prefix.empty()) {
        const std::string canonPrefix = canonFn(prefix);
        if (!tryResolveQualifiedType(findNode(canonPrefix), canonPrefix, prefix, query)) {
            return false;
        }
        outResolved = query.needsChain ? resolveUsingChain(outResolved) : outResolved;
        return true;
    }
    if (searchBlockUsings(blockUsings, query, canonFn, findRawTypeInNode, false)) {
        outResolved = query.needsChain ? resolveUsingChain(outResolved) : outResolved;
        return true;
    }
    for (size_t n = activeNamespaces.size();; --n) {
        if (findInScopeOrDirectives(findNode(joinPrefixNamespaces(activeNamespaces, n)), query, findRawTypeInNode)) {
            outResolved = query.needsChain ? resolveUsingChain(outResolved) : outResolved;
            return true;
        }
        if (n == 0) {
            break;
        }
    }
    return false;
}

bool ScopeGraph::resolveValueOrConstantName(const std::string& rawName,
    const std::vector<std::string>& activeNamespaces,
    const std::vector<std::vector<const compiler::parse::UsingDecl*>>& blockUsings, std::string& outResolved) const
{
    if (rawName.empty()) {
        return false;
    }
    std::string prefix;
    std::string leaf;
    splitPrefixAndLeaf(rawName, prefix, leaf);
    ScopeLookupQuery query { nodesByName_, leaf, outResolved, false };
    auto canonFn
        = [this, &activeNamespaces](const std::string& p) { return canonicalizeNamespace(p, activeNamespaces); };
    if (!prefix.empty()) {
        const std::string canonPrefix = canonFn(prefix);
        if (findRawValueInNode(findNode(canonPrefix), leaf, outResolved, query.needsChain)) {
            outResolved = query.needsChain ? resolveUsingChain(outResolved) : outResolved;
            return true;
        }
        if (!canonPrefix.empty()) {
            outResolved = canonPrefix + "::" + leaf;
            return true;
        }
        return false;
    }
    if (searchBlockUsings(blockUsings, query, canonFn, findRawValueInNode, true)) {
        outResolved = query.needsChain ? resolveUsingChain(outResolved) : outResolved;
        return true;
    }
    for (size_t n = activeNamespaces.size();; --n) {
        if (findInScopeOrDirectives(findNode(joinPrefixNamespaces(activeNamespaces, n)), query, findRawValueInNode)) {
            outResolved = query.needsChain ? resolveUsingChain(outResolved) : outResolved;
            return true;
        }
        if (n == 0) {
            break;
        }
    }
    return false;
}

/// @cond INTERNAL
template <typename Tag> struct SemaAccess;

template <> struct SemaAccess<SemaLookupTag> {
    static void appendNonFriendOverloads(const Sema& sema, const std::string& key, bool staticOnly,
        std::vector<compiler::parse::FunctionDecl*>& outDecls)
    {
        const decltype((sema.overloads_).end()) ovIt = sema.overloads_.find(key);
        if (ovIt == sema.overloads_.end()) {
            return;
        }
        for (const Sema::FunctionSignature& sig : ovIt->second) {
            if ((sig.decl == nullptr) || sig.decl->isFriend) {
                continue;
            }
            if (staticOnly && !sig.decl->isStatic) {
                continue;
            }
            outDecls.push_back(sig.decl);
        }
    }

    static void collectInheritedStaticMembers(const Sema& sema, const compiler::parse::StructDecl* startStruct,
        const std::string& leaf, std::vector<compiler::parse::FunctionDecl*>& outDecls)
    {
        if (startStruct == nullptr) {
            return;
        }
        std::queue<std::string> pending;
        std::unordered_set<std::string> visited;
        visited.insert(startStruct->qualifiedName);
        enqueueBaseClasses(startStruct, visited, pending);
        while (!pending.empty() && outDecls.empty()) {
            const std::string baseName = pending.front();
            pending.pop();
            appendNonFriendOverloads(sema, baseName + "::" + leaf, true, outDecls);
            if (outDecls.empty()) {
                const decltype((sema.structs_).end()) bit = sema.structs_.find(baseName);
                if ((bit != sema.structs_.end()) && (bit->second != nullptr)) {
                    enqueueBaseClasses(bit->second, visited, pending);
                }
            }
        }
    }

    static void collectQualifiedCallCandidates(
        const Sema& sema, const std::string& lookupName, std::vector<compiler::parse::FunctionDecl*>& outDecls)
    {
        std::string scopePrefix;
        std::string leaf;
        splitPrefixAndLeaf(lookupName, scopePrefix, leaf);
        if (scopePrefix.empty()) {
            appendNonFriendOverloads(sema, lookupName, false, outDecls);
            return;
        }
        sema.scopeGraph_.collectQualifiedFunctions(scopePrefix, leaf, sema.activeNamespaces_, outDecls);
        if (!outDecls.empty()) {
            return;
        }
        const std::string canonScope = sema.scopeGraph_.canonicalizeNamespace(scopePrefix, sema.activeNamespaces_);
        const std::string canonKey   = canonScope.empty() ? leaf : (canonScope + "::" + leaf);
        appendNonFriendOverloads(sema, canonKey, false, outDecls);
        if (!outDecls.empty() || canonScope.empty()) {
            return;
        }
        // [ISO/IEC 14882:2024 §6.5.3.2] Search inherited static member functions across base classes.
        decltype((sema.structs_).end()) stIt = sema.structs_.find(canonScope);
        if ((stIt == sema.structs_.end()) || (stIt->second == nullptr)) {
            std::string sgScope;
            if (sema.scopeGraph_.resolveTypeName(scopePrefix, sema.activeNamespaces_, sema.blockUsings_, sgScope)) {
                stIt = sema.structs_.find(sgScope);
            }
        }
        if ((stIt != sema.structs_.end()) && (stIt->second != nullptr)) {
            collectInheritedStaticMembers(sema, stIt->second, leaf, outDecls);
        }
    }

    static void collectEnclosingStructStaticCandidates(
        const Sema& sema, const std::string& lookupName, std::vector<compiler::parse::FunctionDecl*>& outDecls)
    {
        if (sema.activeStruct_.empty()) {
            return;
        }
        appendNonFriendOverloads(sema, sema.activeStruct_ + "::" + lookupName, true, outDecls);
        if (!outDecls.empty()) {
            return;
        }
        const decltype((sema.structs_).end()) stIt = sema.structs_.find(sema.activeStruct_);
        if ((stIt != sema.structs_.end()) && (stIt->second != nullptr)) {
            collectInheritedStaticMembers(sema, stIt->second, lookupName, outDecls);
        }
    }

    static void filterPhase1TemplateVisibility(const Sema& sema, std::vector<compiler::parse::FunctionDecl*>& outDecls)
    {
        // [ISO/IEC 14882:2024 §13.8.4.2] Phase-1 unqualified lookup in a template instantiation
        // considers only declarations visible at the point of template definition.
        if ((sema.activeFuncDecl_ == nullptr) || !sema.activeFuncDecl_->isTemplateInstantiation
            || (sema.activeFuncDecl_->templateDefOffset == 0u)) {
            return;
        }
        const uint32_t defFile = sema.activeFuncDecl_->templateDefFileId;
        const uint32_t defOff  = sema.activeFuncDecl_->templateDefOffset;
        outDecls.erase(std::remove_if(outDecls.begin(), outDecls.end(),
                           [defFile, defOff](const compiler::parse::FunctionDecl* d) {
                               return (d != nullptr) && !d->isTemplateInstantiation && (d->location.fileId == defFile)
                                   && (d->location.offset > defOff);
                           }),
            outDecls.end());
    }

    static void collectCallCandidatesImpl(const Sema& sema, const compiler::parse::CallExpr* call,
        const std::string& lookupName, const std::vector<compiler::parse::Type>& argTypes,
        std::vector<compiler::parse::FunctionDecl*>& outDecls)
    {
        outDecls.clear();
        if (call == nullptr) {
            return;
        }
        // Qualified call suppresses ADL per ISO §6.5.4 and queries resolved scope directly.
        if ((dynamic_cast<const compiler::parse::QualifiedRefExpr*>(call->calleeExpr) != nullptr)
            || (lookupName.find("::") != std::string::npos)) {
            collectQualifiedCallCandidates(sema, lookupName, outDecls);
            return;
        }
        // [ISO/IEC 14882:2024 §6.5.2 + §6.5.4] Search enclosing class static members, unqualified lookup, and ADL.
        collectEnclosingStructStaticCandidates(sema, lookupName, outDecls);
        if (!outDecls.empty()) {
            return;
        }
        sema.scopeGraph_.collectUnqualifiedFunctions(lookupName, sema.activeNamespaces_, sema.blockUsings_, outDecls);
        filterPhase1TemplateVisibility(sema, outDecls);
        const bool hasBlockDeclShadow = std::any_of(sema.scopes_.rbegin(), sema.scopes_.rend(),
            [&lookupName](const auto& scope) { return scope.contains(lookupName); });
        if (!hasBlockDeclShadow && !argTypes.empty()) {
            sema.scopeGraph_.collectADLFunctions(
                lookupName, argTypes, sema.structs_, (sema.tu_ != nullptr) ? sema.tu_->typeSystem : nullptr, outDecls);
        }
    }
};

/// @endcond

void Sema::collectCallCandidates(const compiler::parse::CallExpr* call, const std::string& lookupName,
    const std::vector<compiler::parse::Type>& argTypes, std::vector<compiler::parse::FunctionDecl*>& outDecls) const
{
    SemaAccess<SemaLookupTag>::collectCallCandidatesImpl(*this, call, lookupName, argTypes, outDecls);
}

} // namespace compiler::sema
