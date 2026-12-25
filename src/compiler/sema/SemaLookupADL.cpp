/**
 * @file SemaLookupADL.cpp
 * @brief ScopeGraph function collection, ADL, hidden friends, and using-chain resolution.
 */
#include "SemaLookupInternal.hpp"

#include <algorithm>
#include <queue>
#include <unordered_set>

namespace compiler::sema {

/// @cond INTERNAL
namespace {

/**
 * @brief Bundle of lookup tables used by associated-entity traversal helpers.
 */
struct AssocLookupState {
    const ScopeNodeMap& nodesByName;
    const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs;
    const compiler::parse::TypeSystem* typeSystem { nullptr };
    std::unordered_set<std::string>& outNamespaces;
    std::unordered_set<std::string>& outClasses;
    std::unordered_set<std::string> visitedClasses;
    std::unordered_set<compiler::parse::TypeId> visitedTypeIds;
};

/**
 * @brief Seed seenDecls from pre-existing candidate declarations.
 * @param decls Existing candidate vector.
 * @return Deduplication set populated with existing pointers.
 */
std::unordered_set<const compiler::parse::FunctionDecl*> seedSeenDecls(
    const std::vector<compiler::parse::FunctionDecl*>& decls)
{
    std::unordered_set<const compiler::parse::FunctionDecl*> seen;
    for (const compiler::parse::FunctionDecl* existing : decls) {
        seen.insert(existing);
    }
    return seen;
}

/**
 * @brief Add a qualified entity's enclosing non-class namespaces and inline parents.
 * @param state Associated entity accumulator.
 * @param qualifiedEntity Qualified struct or enum name.
 */
void addAssociatedNamespaceChain(AssocLookupState& state, const std::string& qualifiedEntity)
{
    std::string nsPrefix;
    std::string leaf;
    splitPrefixAndLeaf(qualifiedEntity, nsPrefix, leaf);
    // Strip enclosing class names when entity is nested inside a class.
    while (!nsPrefix.empty() && state.structs.contains(nsPrefix)) {
        std::string parentPrefix;
        std::string parentLeaf;
        splitPrefixAndLeaf(nsPrefix, parentPrefix, parentLeaf);
        nsPrefix = parentPrefix;
    }
    if (nsPrefix.empty()) {
        return;
    }
    state.outNamespaces.insert(nsPrefix);
    // [ISO/IEC 14882:2024 §6.5.4] Enclosing non-inline namespaces of an inline namespace are also associated.
    const ScopeNode* nsNode = findNodeInMap(state.nodesByName, nsPrefix);
    while ((nsNode != nullptr) && (nsNode->kind == ScopeKind::InlineNamespace) && (nsNode->parent != nullptr)) {
        if (!nsNode->parent->qualifiedName.empty()) {
            state.outNamespaces.insert(nsNode->parent->qualifiedName);
        }
        nsNode = nsNode->parent;
    }
}

/**
 * @brief Enqueue associated class bases and template arguments for a StructDecl.
 * @param state Associated entity accumulator.
 * @param sd Struct declaration to expand.
 * @param pending Output stack of class qualified names to visit.
 */
void enqueueClassAssociatedEntities(
    AssocLookupState& state, const compiler::parse::StructDecl* sd, std::vector<std::string>& pending)
{
    if (!sd->baseStructName.empty()) {
        pending.push_back(sd->baseStructName);
    }
    for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
        pending.push_back(bs.baseName);
    }
    for (const compiler::parse::Type& targ : sd->templateSpecArgs) {
        if ((targ.base == compiler::parse::BaseTypeKind::Struct) && !targ.structName.empty()) {
            pending.push_back(targ.structName);
        } else if ((targ.base == compiler::parse::BaseTypeKind::Enum) && !targ.structName.empty()) {
            addAssociatedNamespaceChain(state, targ.structName);
        } else {
            // Non-class/enum template arguments add no associated entities.
        }
    }
}

/**
 * @brief Iteratively visit a class and its bases/template-arg types for ADL association.
 * @param state Associated entity accumulator.
 * @param rootStructName Starting qualified class name.
 */
void visitAssociatedClass(AssocLookupState& state, const std::string& rootStructName)
{
    std::vector<std::string> pending;
    pending.push_back(rootStructName);
    while (!pending.empty()) {
        const std::string structQName = std::move(pending.back());
        pending.pop_back();
        if (structQName.empty() || !state.visitedClasses.insert(structQName).second) {
            continue;
        }
        state.outClasses.insert(structQName);
        addAssociatedNamespaceChain(state, structQName);
        const std::unordered_map<std::string, compiler::parse::StructDecl*>::const_iterator sit
            = state.structs.find(structQName);
        if ((sit != state.structs.end()) && (sit->second != nullptr)) {
            enqueueClassAssociatedEntities(state, sit->second, pending);
        }
    }
}

/**
 * @brief Append all QualType entries from src into pending.
 * @param src Source QualType list.
 * @param pending Output traversal stack.
 */
void enqueueQualTypes(
    const std::vector<compiler::parse::QualType>& src, std::vector<compiler::parse::QualType>& pending)
{
    for (const compiler::parse::QualType& qt : src) {
        pending.push_back(qt);
    }
}

/**
 * @brief Enqueue child canonical types referenced by a TypeNode during ADL association.
 * @param state Associated entity accumulator.
 * @param node Canonical TypeNode to inspect.
 * @param pending Output stack of QualType entries to visit.
 */
void expandAssociatedTypeNode(
    AssocLookupState& state, const compiler::parse::TypeNode& node, std::vector<compiler::parse::QualType>& pending)
{
    switch (node.kind) {
    case compiler::parse::TypeNodeKind::Pointer:
    case compiler::parse::TypeNodeKind::LValueRef:
    case compiler::parse::TypeNodeKind::RValueRef:
        pending.push_back(node.pointee);
        break;
    case compiler::parse::TypeNodeKind::Array:
        pending.push_back(node.elementType);
        break;
    case compiler::parse::TypeNodeKind::Function:
        pending.push_back(node.returnType);
        enqueueQualTypes(node.paramTypes, pending);
        break;
    case compiler::parse::TypeNodeKind::MemberPointer:
        pending.push_back(node.classType);
        pending.push_back(node.memberType);
        break;
    case compiler::parse::TypeNodeKind::Record:
    case compiler::parse::TypeNodeKind::TemplateSpec:
        visitAssociatedClass(state, node.name);
        enqueueQualTypes(node.templateArgs, pending);
        break;
    case compiler::parse::TypeNodeKind::Enum:
        addAssociatedNamespaceChain(state, node.name);
        break;
    default:
        break;
    }
}

/**
 * @brief Iteratively traverse a canonical QualType graph to collect associated entities.
 * @param state Associated entity accumulator.
 * @param rootQt Starting canonical QualType.
 */
void visitAssociatedQualType(AssocLookupState& state, compiler::parse::QualType rootQt)
{
    if (state.typeSystem == nullptr) {
        return;
    }
    std::vector<compiler::parse::QualType> pending;
    pending.push_back(rootQt);
    while (!pending.empty()) {
        const compiler::parse::QualType qt = pending.back();
        pending.pop_back();
        if (!qt.isValid() || !state.visitedTypeIds.insert(qt.id).second) {
            continue;
        }
        expandAssociatedTypeNode(state, state.typeSystem->nodeOf(qt.id), pending);
    }
}

/**
 * @brief Collect associated entities contributed by one call argument Type.
 * @param state Associated entity accumulator.
 * @param argT Call argument type.
 */
void collectAssociatedForType(AssocLookupState& state, const compiler::parse::Type& argT)
{
    if ((argT.base == compiler::parse::BaseTypeKind::Struct) && !argT.structName.empty()) {
        visitAssociatedClass(state, argT.structName);
    } else if ((argT.base == compiler::parse::BaseTypeKind::Enum) && !argT.structName.empty()) {
        addAssociatedNamespaceChain(state, argT.structName);
    } else {
        // Non-class/enum base types add no associated entities.
    }
    for (const compiler::parse::Type& targ : argT.templateArgs) {
        if ((targ.base == compiler::parse::BaseTypeKind::Struct) && !targ.structName.empty()) {
            visitAssociatedClass(state, targ.structName);
        } else if ((targ.base == compiler::parse::BaseTypeKind::Enum) && !targ.structName.empty()) {
            addAssociatedNamespaceChain(state, targ.structName);
        } else {
            // Non-class/enum template arguments add no associated entities.
        }
    }
    if (argT.canonicalType.isValid()) {
        visitAssociatedQualType(state, argT.canonicalType);
    }
}

} // namespace
/// @endcond

// clean-allow: CC-002 (header signature fixed in ScopeGraph.hpp)
void ScopeGraph::gatherFunctionsInScope(const ScopeNode* node, const std::string& name, bool includeUsingDirectives,
    std::unordered_set<std::string>& visited, std::unordered_set<const compiler::parse::FunctionDecl*>& seenDecls,
    std::vector<compiler::parse::FunctionDecl*>& outDecls) const
{
    if ((node == nullptr) || !visited.insert(node->qualifiedName + "#" + name).second) {
        return;
    }
    const decltype((node->functions).end()) fit = node->functions.find(name);
    if (fit != node->functions.end()) {
        for (compiler::parse::FunctionDecl* fn : fit->second) {
            if (seenDecls.insert(fn).second) {
                outDecls.push_back(fn);
            }
        }
    }
    // Check namespace-scope using-declaration for this identifier.
    const decltype((node->usingDecls).end()) uit = node->usingDecls.find(name);
    if (uit != node->usingDecls.end()) {
        std::string targetScope;
        std::string targetLeaf;
        splitPrefixAndLeaf(resolveUsingChain(uit->second), targetScope, targetLeaf);
        const ScopeNode* tNode = findNode(targetScope);
        if (tNode != nullptr) {
            gatherFunctionsInScope(tNode, targetLeaf, true, visited, seenDecls, outDecls);
        }
    }
    // [ISO/IEC 14882:2024 §9.8.2] Traverse transparent inline child namespaces.
    for (const ScopeNode* ic : node->inlineChildren) {
        gatherFunctionsInScope(ic, name, includeUsingDirectives, visited, seenDecls, outDecls);
    }
    if (includeUsingDirectives) {
        for (const std::string& dirPath : node->usingDirectives) {
            const ScopeNode* dNode = findNode(dirPath);
            if (dNode != nullptr) {
                gatherFunctionsInScope(dNode, name, true, visited, seenDecls, outDecls);
            }
        }
    }
}

void ScopeGraph::collectQualifiedFunctions(const std::string& scopePath, const std::string& name,
    const std::vector<std::string>& activeNamespaces, std::vector<compiler::parse::FunctionDecl*>& outDecls) const
{
    const ScopeNode* node = findNode(canonicalizeNamespace(scopePath, activeNamespaces));
    if (node == nullptr) {
        return;
    }
    std::unordered_set<std::string> visited;
    std::unordered_set<const compiler::parse::FunctionDecl*> seenDecls = seedSeenDecls(outDecls);
    // [ISO/IEC 14882:2024 §6.5.3.2] Qualified lookup searches inline children and nominated using-directives, never
    // hidden friends.
    gatherFunctionsInScope(node, name, true, visited, seenDecls, outDecls);
}

void ScopeGraph::collectUnqualifiedFunctions(const std::string& name, const std::vector<std::string>& activeNamespaces,
    const std::vector<std::vector<const compiler::parse::UsingDecl*>>& blockUsings,
    std::vector<compiler::parse::FunctionDecl*>& outDecls) const
{
    std::unordered_set<const compiler::parse::FunctionDecl*> seenDecls = seedSeenDecls(outDecls);
    const size_t initialCount                                          = outDecls.size();
    auto handleUsing                                                   = [&](const compiler::parse::UsingDecl* ud) {
        if ((ud == nullptr) || ud->isTypeAlias) {
            return;
        }
        if (isMatchingUsingDecl(ud, name)) {
            collectQualifiedFunctions(joinNamespacePath(ud->scopes), ud->name, activeNamespaces, outDecls);
            seenDecls = seedSeenDecls(outDecls);
        } else if (ud->isDirective) {
            const ScopeNode* dNode = findNode(canonicalizeNamespace(buildUsingDirectivePath(ud), activeNamespaces));
            std::unordered_set<std::string> visited;
            gatherFunctionsInScope(dNode, name, true, visited, seenDecls, outDecls);
        } else {
            // Using-enums and namespace aliases do not nominate functions.
        }
    };
    using bitIter = decltype((blockUsings).rbegin());
    for (bitIter bit = blockUsings.rbegin(); bit != blockUsings.rend(); ++bit) {
        const size_t blockStart = outDecls.size();
        for (const compiler::parse::UsingDecl* ud : *bit) {
            handleUsing(ud);
        }
        if (outDecls.size() > blockStart) {
            return;
        }
    }
    for (size_t n = activeNamespaces.size();; --n) {
        std::unordered_set<std::string> visited;
        gatherFunctionsInScope(
            findNode(joinPrefixNamespaces(activeNamespaces, n)), name, true, visited, seenDecls, outDecls);
        if ((outDecls.size() > initialCount) || (n == 0)) {
            break;
        }
    }
}

void ScopeGraph::collectAssociatedNamespacesAndClasses(const std::vector<compiler::parse::Type>& argTypes,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
    const compiler::parse::TypeSystem* typeSystem, std::unordered_set<std::string>& outNamespaces,
    std::unordered_set<std::string>& outClasses) const
{
    std::unordered_set<std::string> localNamespaces;
    std::unordered_set<std::string> localClasses;
    AssocLookupState state { nodesByName_, structs, typeSystem, localNamespaces, localClasses, {}, {} };
    for (const compiler::parse::Type& argT : argTypes) {
        collectAssociatedForType(state, argT);
    }
    for (const std::string& nsName : localNamespaces) {
        outNamespaces.insert(nsName);
    }
    for (const std::string& clsName : localClasses) {
        outClasses.insert(clsName);
    }
}

void ScopeGraph::collectADLFunctions(const std::string& name, const std::vector<compiler::parse::Type>& argTypes,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
    const compiler::parse::TypeSystem* typeSystem, std::vector<compiler::parse::FunctionDecl*>& outDecls) const
{
    std::unordered_set<std::string> assocNamespaces;
    std::unordered_set<std::string> assocClasses;
    collectAssociatedNamespacesAndClasses(argTypes, structs, typeSystem, assocNamespaces, assocClasses);
    std::unordered_set<const compiler::parse::FunctionDecl*> seenDecls = seedSeenDecls(outDecls);
    // 1. Collect ordinary namespace-level free functions in associated namespaces (without using-directives).
    for (const std::string& ns : assocNamespaces) {
        const ScopeNode* node = findNode(ns);
        if (node == nullptr) {
            continue;
        }
        std::unordered_set<std::string> visited;
        gatherFunctionsInScope(node, name, false, visited, seenDecls, outDecls);
    }
    // 2. [ISO/IEC 14882:2024 §6.5.4] Include hidden friend functions declared inside associated classes.
    for (const std::string& cls : assocClasses) {
        const decltype((hiddenFriends_).end()) fit = hiddenFriends_.find(cls);
        if (fit == hiddenFriends_.end()) {
            continue;
        }
        for (compiler::parse::FunctionDecl* friendFn : fit->second) {
            if ((friendFn != nullptr) && (friendFn->name == name) && seenDecls.insert(friendFn).second) {
                mergeFunctionDeclaration(outDecls, friendFn, false);
            }
        }
    }
}

void ScopeGraph::registerHiddenFriend(const std::string& ownerStruct, compiler::parse::FunctionDecl* friendFn)
{
    if (ownerStruct.empty() || (friendFn == nullptr)) {
        return;
    }
    std::vector<compiler::parse::FunctionDecl*>& friends = hiddenFriends_[ownerStruct];
    const bool exists                                    = std::any_of(
        friends.begin(), friends.end(), [friendFn](const compiler::parse::FunctionDecl* e) { return e == friendFn; });
    if (!exists) {
        friends.push_back(friendFn);
    }
}

std::string ScopeGraph::resolveUsingChain(const std::string& targetQName) const
{
    // [ISO/IEC 14882:2024 §9.9] Follow chained namespace using-declarations with cycle protection.
    std::string cur = targetQName;
    std::unordered_set<std::string> seen;
    for (int hops = 0; hops < 16; ++hops) {
        if (!seen.insert(cur).second) {
            break;
        }
        std::string scopePrefix;
        std::string leaf;
        splitPrefixAndLeaf(cur, scopePrefix, leaf);
        const ScopeNode* node = findNode(scopePrefix);
        if (node == nullptr) {
            break;
        }
        const decltype((node->usingDecls).end()) uit = node->usingDecls.find(leaf);
        if (uit == node->usingDecls.end()) {
            break;
        }
        cur = uit->second;
    }
    return cur;
}

} // namespace compiler::sema
