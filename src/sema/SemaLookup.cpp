/**
 * @file SemaLookup.cpp
 * @brief Hierarchical scope graph construction, unqualified/qualified lookup, and ISO §6.5.4 ADL.
 */
#include "compiler/sema/Sema.hpp"

#include <algorithm>
#include <queue>
#include <unordered_set>

namespace compiler {

namespace {

    /**
     * @brief Join namespace segments into a double-colon qualified path.
     * @param segments Namespace path components.
     * @return Joined namespace string, empty when segments is empty.
     */
    std::string joinNamespacePath(const std::vector<std::string>& segments)
    {
        std::string out;
        for (size_t i = 0; i < segments.size(); ++i) {
            if (i > 0) {
                out.append("::");
            }
            out.append(segments[i]);
        }
        return out;
    }

    /**
     * @brief Split a double-colon qualified path into segments, skipping empty leading separators.
     * @param path Qualified identifier or namespace path.
     * @return Ordered vector of path components.
     */
    std::vector<std::string> splitQualifiedPath(const std::string& path)
    {
        std::vector<std::string> out;
        size_t pos = 0;
        while (pos < path.size()) {
            const size_t sep = path.find("::", pos);
            if (sep == std::string::npos) {
                if (pos < path.size()) {
                    out.push_back(path.substr(pos));
                }
                break;
            }
            if (sep > pos) {
                out.push_back(path.substr(pos, sep - pos));
            }
            pos = sep + 2;
        }
        return out;
    }

    /**
     * @brief Split a qualified symbol name into its enclosing namespace prefix and terminal identifier.
     * @param qualifiedName Full symbol name.
     * @param outPrefix Output enclosing prefix without trailing '::', empty if global.
     * @param outLeaf Output terminal unqualified name.
     */
    void splitPrefixAndLeaf(const std::string& qualifiedName, std::string& outPrefix, std::string& outLeaf)
    {
        // Ignore '::' occurring inside template argument angle brackets.
        int angleDepth = 0;
        size_t lastSep = std::string::npos;
        for (size_t i = 0; i + 1 < qualifiedName.size(); ++i) {
            const char ch = qualifiedName[i];
            if (ch == '<') {
                ++angleDepth;
            } else if (ch == '>' && angleDepth > 0) {
                --angleDepth;
            } else if (angleDepth == 0 && ch == ':' && qualifiedName[i + 1] == ':') {
                lastSep = i;
                ++i;
            }
        }
        if (lastSep == std::string::npos) {
            outPrefix.clear();
            outLeaf = qualifiedName;
        } else {
            outPrefix = qualifiedName.substr(0, lastSep);
            outLeaf = qualifiedName.substr(lastSep + 2);
        }
    }

} // namespace

void ScopeGraph::clear()
{
    ownedNodes_.clear();
    nodesByName_.clear();
    inlineNamespaceSet_.clear();
    hiddenFriends_.clear();
    root_ = std::make_unique<ScopeNode>();
    root_->qualifiedName.clear();
    root_->kind = ScopeKind::Global;
    nodesByName_[""] = root_.get();
}

ScopeNode* ScopeGraph::ensureNamespace(const std::string& qname)
{
    if (root_ == nullptr) {
        clear();
    }
    if (qname.empty()) {
        return root_.get();
    }
    const auto found = nodesByName_.find(qname);
    if (found != nodesByName_.end()) {
        return found->second;
    }
    const std::vector<std::string> parts = splitQualifiedPath(qname);
    ScopeNode* cur = root_.get();
    std::string accum;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            accum.append("::");
        }
        accum.append(parts[i]);
        auto it = cur->children.find(parts[i]);
        if (it == cur->children.end()) {
            auto nodeOwned = std::make_unique<ScopeNode>();
            ScopeNode* node = nodeOwned.get();
            node->qualifiedName = accum;
            node->kind = inlineNamespaceSet_.contains(accum) ? ScopeKind::InlineNamespace : ScopeKind::Namespace;
            node->parent = cur;
            ownedNodes_.push_back(std::move(nodeOwned));
            cur->children[parts[i]] = node;
            nodesByName_[accum] = node;
            if (node->kind == ScopeKind::InlineNamespace) {
                cur->inlineChildren.push_back(node);
            }
            cur = node;
        } else {
            cur = it->second;
        }
    }
    return cur;
}

const ScopeNode* ScopeGraph::findNode(const std::string& qname) const
{
    const auto it = nodesByName_.find(qname);
    return (it != nodesByName_.end()) ? it->second : nullptr;
}

bool ScopeGraph::isInlineNamespace(const std::string& qname) const
{
    return inlineNamespaceSet_.contains(qname);
}

std::string ScopeGraph::resolveNamespacePrefix(const std::string& prefix, const ScopeNode* startScope) const
{
    if (prefix.empty()) {
        return "";
    }
    const std::vector<std::string> segs = splitQualifiedPath(prefix);
    if (segs.empty()) {
        return "";
    }

    // [ISO/IEC 14882:2024 §9.8.3] Expand leading alias segments with cycle protection.
    std::vector<std::string> resolvedSegs;
    std::unordered_set<std::string> seenAliases;
    const ScopeNode* cur = startScope != nullptr ? startScope : root_.get();
    if (cur != nullptr && !segs.empty()) {
        // Walk outward from startScope to find alias matching segs[0].
        const ScopeNode* probe = cur;
        bool matchedLeadAlias = false;
        while (probe != nullptr) {
            const auto ait = probe->namespaceAliases.find(segs[0]);
            if (ait != probe->namespaceAliases.end()) {
                std::string target = ait->second;
                // Chase chained aliases cleanly.
                for (int hops = 0; hops < 16; ++hops) {
                    if (!seenAliases.insert(target).second) {
                        break;
                    }
                    const std::vector<std::string> tParts = splitQualifiedPath(target);
                    if (tParts.size() == 1) {
                        const ScopeNode* p = probe;
                        bool chained = false;
                        while (p != nullptr) {
                            const auto a2 = p->namespaceAliases.find(tParts[0]);
                            if (a2 != p->namespaceAliases.end()) {
                                target = a2->second;
                                chained = true;
                                break;
                            }
                            p = p->parent;
                        }
                        if (!chained) {
                            break;
                        }
                    } else {
                        break;
                    }
                }
                const std::vector<std::string> targetParts = splitQualifiedPath(target);
                resolvedSegs.insert(resolvedSegs.end(), targetParts.begin(), targetParts.end());
                for (size_t i = 1; i < segs.size(); ++i) {
                    resolvedSegs.push_back(segs[i]);
                }
                matchedLeadAlias = true;
                break;
            }
            probe = probe->parent;
        }
        if (!matchedLeadAlias) {
            resolvedSegs = segs;
        }
    } else {
        resolvedSegs = segs;
    }

    // Walk namespace tree including inline children when traversing each segment.
    const ScopeNode* walk = root_.get();
    // [ISO/IEC 14882:2024 §6.5.3] Resolve relative child namespace prefixes from enclosing scope outward.
    if (cur != nullptr && !resolvedSegs.empty()) {
        const ScopeNode* probe = cur;
        while (probe != nullptr) {
            if (probe->children.contains(resolvedSegs[0])) {
                walk = probe;
                break;
            }
            probe = probe->parent;
        }
    }
    for (const std::string& seg : resolvedSegs) {
        if (walk == nullptr) {
            break;
        }
        auto it = walk->children.find(seg);
        if (it != walk->children.end()) {
            walk = it->second;
            continue;
        }
        // Check aliases defined directly inside walk.
        const auto ait = walk->namespaceAliases.find(seg);
        if (ait != walk->namespaceAliases.end()) {
            walk = findNode(ait->second);
            continue;
        }
        // Check inline children transparently.
        const ScopeNode* viaInline = nullptr;
        for (const ScopeNode* ic : walk->inlineChildren) {
            const auto icIt = ic->children.find(seg);
            if (icIt != ic->children.end()) {
                viaInline = icIt->second;
                break;
            }
        }
        walk = viaInline;
    }
    if (walk != nullptr) {
        return walk->qualifiedName;
    }
    return joinNamespacePath(resolvedSegs);
}

std::string ScopeGraph::canonicalizeNamespace(
    const std::string& nsPath,
    const std::vector<std::string>& activeNamespaces) const
{
    if (nsPath.empty()) {
        return "";
    }
    const std::string activePath = joinNamespacePath(activeNamespaces);
    const ScopeNode* start = findNode(activePath);
    if (start == nullptr) {
        start = root_.get();
    }
    const std::string resolved = resolveNamespacePrefix(nsPath, start);
    if (findNode(resolved) != nullptr) {
        return resolved;
    }
    // Try relative to each enclosing namespace if unqualified lookup refers to nested namespace/alias.
    for (size_t n = activeNamespaces.size(); n > 0; --n) {
        std::vector<std::string> sub(activeNamespaces.begin(), activeNamespaces.begin() + static_cast<ptrdiff_t>(n));
        const std::string rel = joinNamespacePath(sub) + "::" + nsPath;
        const std::string r2 = resolveNamespacePrefix(rel, root_.get());
        if (findNode(r2) != nullptr) {
            return r2;
        }
    }
    return resolved;
}

void ScopeGraph::build(
    const TranslationUnit* tu,
    const std::unordered_map<std::string, StructDecl*>& structs,
    const std::unordered_map<std::string, EnumDecl*>& enums,
    const std::unordered_map<std::string, Type>& aliases,
    const std::unordered_map<std::string, Type>& globals,
    const std::unordered_map<std::string, int64_t>& constants)
{
    clear();
    if (tu == nullptr) {
        return;
    }

    // 1. Register inline namespaces first so parent edges link inlineChildren accurately.
    for (const std::string& ins : tu->inlineNamespaces) {
        inlineNamespaceSet_.insert(ins);
    }
    for (const std::string& ins : tu->inlineNamespaces) {
        ScopeNode* node = ensureNamespace(ins);
        node->kind = ScopeKind::InlineNamespace;
        if (node->parent != nullptr) {
            bool already = false;
            for (const ScopeNode* existing : node->parent->inlineChildren) {
                if (existing == node) {
                    already = true;
                    break;
                }
            }
            if (!already) {
                node->parent->inlineChildren.push_back(node);
            }
        }
    }

    // 2. Index structs and their hidden friend functions before resolving relative using-declarations.
    for (const auto& [key, sd] : structs) {
        if (sd == nullptr || key != sd->qualifiedName) {
            continue;
        }
        std::string nsPrefix;
        std::string leaf;
        splitPrefixAndLeaf(sd->qualifiedName, nsPrefix, leaf);
        ScopeNode* nsNode = ensureNamespace(nsPrefix);
        nsNode->structs[leaf] = sd;
        if (!sd->friendFunctions.empty()) {
            auto& friends = hiddenFriends_[sd->qualifiedName];
            for (FunctionDecl* ffn : sd->friendFunctions) {
                if (ffn != nullptr) {
                    friends.push_back(ffn);
                }
            }
        }
    }

    // 4. Index enums, aliases, globals, constants, and free functions.
    for (const auto& [key, ed] : enums) {
        if (ed == nullptr || key != ed->qualifiedName) {
            continue;
        }
        std::string nsPrefix;
        std::string leaf;
        splitPrefixAndLeaf(ed->qualifiedName, nsPrefix, leaf);
        ensureNamespace(nsPrefix)->enums[leaf] = ed;
    }

    for (const auto& [key, aliasT] : aliases) {
        std::string nsPrefix;
        std::string leaf;
        splitPrefixAndLeaf(key, nsPrefix, leaf);
        if (structs.contains(nsPrefix)) {
            continue;
        }
        ensureNamespace(nsPrefix)->aliases[leaf] = aliasT;
    }

    for (const auto& [key, gType] : globals) {
        std::string nsPrefix;
        std::string leaf;
        splitPrefixAndLeaf(key, nsPrefix, leaf);
        if (structs.contains(nsPrefix)) {
            continue;
        }
        ensureNamespace(nsPrefix)->globals[leaf] = gType;
    }

    for (const auto& [key, cVal] : constants) {
        std::string nsPrefix;
        std::string leaf;
        splitPrefixAndLeaf(key, nsPrefix, leaf);
        if (structs.contains(nsPrefix)) {
            continue;
        }
        ensureNamespace(nsPrefix)->constants[leaf] = cVal;
    }

    for (FunctionDecl* fn : tu->functions) {
        if (fn == nullptr || fn->isFriend || !fn->ownerStruct.empty()) {
            continue;
        }
        std::string nsPrefix = joinNamespacePath(fn->scopeNamespaces);
        if (nsPrefix.empty()) {
            std::string leaf;
            splitPrefixAndLeaf(fn->qualifiedName, nsPrefix, leaf);
        }
        auto& vec = ensureNamespace(nsPrefix)->functions[fn->name];
        bool merged = false;
        for (FunctionDecl*& existing : vec) {
            if (existing == nullptr || existing->qualifiedName != fn->qualifiedName
                || existing->params.size() != fn->params.size()
                || existing->isConstMethod != fn->isConstMethod
                || existing->isVariadic != fn->isVariadic) {
                continue;
            }
            bool sameParams = true;
            for (size_t i = 0; i < fn->params.size(); ++i) {
                if (existing->params[i].richType != fn->params[i].richType) {
                    sameParams = false;
                    break;
                }
            }
            if (sameParams) {
                if (!fn->isDeclarationOnly && existing->isDeclarationOnly) {
                    existing = fn;
                }
                merged = true;
                break;
            }
        }
        if (!merged) {
            vec.push_back(fn);
        }
    }

    // 5. Register namespace aliases, using-directives, using-declarations, and using-enums
    // after child namespace nodes exist so relative child prefixes (e.g. detail::helper) resolve.
    for (const UsingDecl* ud : tu->usingDecls) {
        if (ud == nullptr || !ud->isNamespaceAlias) {
            continue;
        }
        const std::string enclosingPath = joinNamespacePath(ud->enclosingNamespaces);
        ScopeNode* ownerNode = ensureNamespace(enclosingPath);
        const std::string rawTarget = joinNamespacePath(ud->scopes);
        const std::string canonTarget = resolveNamespacePrefix(rawTarget, ownerNode);
        ownerNode->namespaceAliases[ud->name] = canonTarget;
    }
    for (const UsingDecl* ud : tu->usingDecls) {
        if (ud == nullptr || ud->isNamespaceAlias) {
            continue;
        }
        const std::string enclosingPath = joinNamespacePath(ud->enclosingNamespaces);
        ScopeNode* ownerNode = ensureNamespace(enclosingPath);
        if (ud->isDirective) {
            std::vector<std::string> segs = ud->scopes;
            if (!ud->name.empty()) {
                segs.push_back(ud->name);
            }
            const std::string targetPath = resolveNamespacePrefix(joinNamespacePath(segs), ownerNode);
            ownerNode->usingDirectives.push_back(targetPath);
        } else if (ud->isEnum) {
            const std::string prefixPath = resolveNamespacePrefix(joinNamespacePath(ud->scopes), ownerNode);
            const std::string enumQName = prefixPath.empty() ? ud->name : (prefixPath + "::" + ud->name);
            ownerNode->usingEnums.push_back(enumQName);
        } else {
            const std::string prefixPath = resolveNamespacePrefix(joinNamespacePath(ud->scopes), ownerNode);
            const std::string symQName = prefixPath.empty() ? ud->name : (prefixPath + "::" + ud->name);
            ownerNode->usingDecls[ud->name] = symQName;
        }
    }
}

void ScopeGraph::gatherFunctionsInScope(
    const ScopeNode* node,
    const std::string& name,
    bool includeUsingDirectives,
    std::unordered_set<std::string>& visited,
    std::unordered_set<const FunctionDecl*>& seenDecls,
    std::vector<FunctionDecl*>& outDecls) const
{
    if (node == nullptr || !visited.insert(node->qualifiedName).second) {
        return;
    }
    const auto fit = node->functions.find(name);
    if (fit != node->functions.end()) {
        for (FunctionDecl* fn : fit->second) {
            if (seenDecls.insert(fn).second) {
                outDecls.push_back(fn);
            }
        }
    }
    // Check namespace-scope using-declaration for this identifier.
    const auto uit = node->usingDecls.find(name);
    if (uit != node->usingDecls.end()) {
        std::string targetScope;
        std::string targetLeaf;
        splitPrefixAndLeaf(resolveUsingChain(uit->second), targetScope, targetLeaf);
        const ScopeNode* tNode = findNode(targetScope);
        if (tNode != nullptr) {
            std::unordered_set<std::string> innerVis;
            gatherFunctionsInScope(tNode, targetLeaf, true, innerVis, seenDecls, outDecls);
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

void ScopeGraph::collectQualifiedFunctions(
    const std::string& scopePath,
    const std::string& name,
    const std::vector<std::string>& activeNamespaces,
    std::vector<FunctionDecl*>& outDecls) const
{
    const std::string canonScope = canonicalizeNamespace(scopePath, activeNamespaces);
    const ScopeNode* node = findNode(canonScope);
    if (node == nullptr) {
        return;
    }
    std::unordered_set<std::string> visited;
    std::unordered_set<const FunctionDecl*> seenDecls;
    for (const FunctionDecl* existing : outDecls) {
        seenDecls.insert(existing);
    }
    // [ISO/IEC 14882:2024 §6.5.3.2] Qualified lookup searches inline children and nominated using-directives, never hidden friends.
    gatherFunctionsInScope(node, name, true, visited, seenDecls, outDecls);
}

void ScopeGraph::collectUnqualifiedFunctions(
    const std::string& name,
    const std::vector<std::string>& activeNamespaces,
    const std::vector<std::vector<const UsingDecl*>>& blockUsings,
    std::vector<FunctionDecl*>& outDecls) const
{
    std::unordered_set<const FunctionDecl*> seenDecls;
    for (const FunctionDecl* existing : outDecls) {
        seenDecls.insert(existing);
    }

    // 1. Check active block-local using-declarations and using-directives from innermost block outward.
    const size_t initialCount = outDecls.size();
    for (auto bit = blockUsings.rbegin(); bit != blockUsings.rend(); ++bit) {
        const size_t blockStart = outDecls.size();
        for (const UsingDecl* ud : *bit) {
            if (ud == nullptr || ud->isTypeAlias) {
                continue;
            }
            if (!ud->isDirective && !ud->isEnum && !ud->isNamespaceAlias && ud->name == name) {
                const std::string scopePath = joinNamespacePath(ud->scopes);
                collectQualifiedFunctions(scopePath, ud->name, activeNamespaces, outDecls);
                for (const FunctionDecl* d : outDecls) {
                    seenDecls.insert(d);
                }
            } else if (ud->isDirective) {
                std::vector<std::string> segs = ud->scopes;
                if (!ud->name.empty()) {
                    segs.push_back(ud->name);
                }
                const std::string canonTarget = canonicalizeNamespace(joinNamespacePath(segs), activeNamespaces);
                const ScopeNode* dNode = findNode(canonTarget);
                if (dNode != nullptr) {
                    std::unordered_set<std::string> visited;
                    gatherFunctionsInScope(dNode, name, true, visited, seenDecls, outDecls);
                }
            }
        }
        if (outDecls.size() > blockStart) {
            return;
        }
    }

    // 2. Walk enclosing namespaces from innermost out to global scope; stop at first namespace declaring name (§6.5.2).
    for (size_t n = activeNamespaces.size();; --n) {
        std::vector<std::string> sub(activeNamespaces.begin(), activeNamespaces.begin() + static_cast<ptrdiff_t>(n));
        const ScopeNode* nsNode = findNode(joinNamespacePath(sub));
        if (nsNode != nullptr) {
            std::unordered_set<std::string> visited;
            gatherFunctionsInScope(nsNode, name, true, visited, seenDecls, outDecls);
        }
        if (outDecls.size() > initialCount || n == 0) {
            break;
        }
    }
}

void ScopeGraph::collectAssociatedNamespacesAndClasses(
    const std::vector<Type>& argTypes,
    const std::unordered_map<std::string, StructDecl*>& structs,
    const TypeSystem* typeSystem,
    std::unordered_set<std::string>& outNamespaces,
    std::unordered_set<std::string>& outClasses) const
{
    std::unordered_set<std::string> visitedClasses;
    std::unordered_set<TypeId> visitedTypeIds;

    auto addNamespaceChain = [&](const std::string& qualifiedEntity) {
        std::string nsPrefix;
        std::string leaf;
        splitPrefixAndLeaf(qualifiedEntity, nsPrefix, leaf);
        if (nsPrefix.empty()) {
            return;
        }
        // Strip enclosing class names when entity is nested inside a class.
        while (!nsPrefix.empty() && structs.contains(nsPrefix)) {
            std::string parentPrefix;
            std::string parentLeaf;
            splitPrefixAndLeaf(nsPrefix, parentPrefix, parentLeaf);
            nsPrefix = parentPrefix;
        }
        if (nsPrefix.empty()) {
            return;
        }
        outNamespaces.insert(nsPrefix);
        // [ISO/IEC 14882:2024 §6.5.4] Enclosing non-inline namespaces of an inline namespace are also associated.
        const ScopeNode* nsNode = findNode(nsPrefix);
        while (nsNode != nullptr && nsNode->kind == ScopeKind::InlineNamespace && nsNode->parent != nullptr) {
            if (!nsNode->parent->qualifiedName.empty()) {
                outNamespaces.insert(nsNode->parent->qualifiedName);
            }
            nsNode = nsNode->parent;
        }
    };

    auto visitClass = [&](auto& selfClass, const std::string& structQName) -> void {
        if (structQName.empty() || !visitedClasses.insert(structQName).second) {
            return;
        }
        outClasses.insert(structQName);
        addNamespaceChain(structQName);

        const auto sit = structs.find(structQName);
        if (sit == structs.end() || sit->second == nullptr) {
            return;
        }
        const StructDecl* sd = sit->second;
        if (!sd->baseStructName.empty()) {
            selfClass(selfClass, sd->baseStructName);
        }
        for (const BaseClassSpec& bs : sd->bases) {
            selfClass(selfClass, bs.baseName);
        }
        for (const Type& targ : sd->templateSpecArgs) {
            if (targ.base == BaseTypeKind::Struct && !targ.structName.empty()) {
                selfClass(selfClass, targ.structName);
            } else if (targ.base == BaseTypeKind::Enum && !targ.structName.empty()) {
                addNamespaceChain(targ.structName);
            }
        }
    };

    auto visitQualType = [&](auto& selfQt, QualType qt) -> void {
        if (typeSystem == nullptr || !qt.isValid() || !visitedTypeIds.insert(qt.id).second) {
            return;
        }
        const TypeNode& n = typeSystem->nodeOf(qt.id);
        switch (n.kind) {
        case TypeNodeKind::Pointer:
        case TypeNodeKind::LValueRef:
        case TypeNodeKind::RValueRef:
            selfQt(selfQt, n.pointee);
            break;
        case TypeNodeKind::Array:
            selfQt(selfQt, n.elementType);
            break;
        case TypeNodeKind::Function:
            selfQt(selfQt, n.returnType);
            for (const QualType& pt : n.paramTypes) {
                selfQt(selfQt, pt);
            }
            break;
        case TypeNodeKind::MemberPointer:
            selfQt(selfQt, n.classType);
            selfQt(selfQt, n.memberType);
            break;
        case TypeNodeKind::Record:
            visitClass(visitClass, n.name);
            for (const QualType& targ : n.templateArgs) {
                selfQt(selfQt, targ);
            }
            break;
        case TypeNodeKind::Enum:
            addNamespaceChain(n.name);
            break;
        case TypeNodeKind::TemplateSpec:
            visitClass(visitClass, n.name);
            for (const QualType& targ : n.templateArgs) {
                selfQt(selfQt, targ);
            }
            break;
        default:
            break;
        }
    };

    for (const Type& argT : argTypes) {
        if (argT.base == BaseTypeKind::Struct && !argT.structName.empty()) {
            visitClass(visitClass, argT.structName);
        } else if (argT.base == BaseTypeKind::Enum && !argT.structName.empty()) {
            addNamespaceChain(argT.structName);
        }
        for (const Type& targ : argT.templateArgs) {
            if (targ.base == BaseTypeKind::Struct && !targ.structName.empty()) {
                visitClass(visitClass, targ.structName);
            } else if (targ.base == BaseTypeKind::Enum && !targ.structName.empty()) {
                addNamespaceChain(targ.structName);
            }
        }
        if (argT.canonicalType.isValid()) {
            visitQualType(visitQualType, argT.canonicalType);
        }
    }
}

void ScopeGraph::collectADLFunctions(
    const std::string& name,
    const std::vector<Type>& argTypes,
    const std::unordered_map<std::string, StructDecl*>& structs,
    const TypeSystem* typeSystem,
    std::vector<FunctionDecl*>& outDecls) const
{
    std::unordered_set<std::string> assocNamespaces;
    std::unordered_set<std::string> assocClasses;
    collectAssociatedNamespacesAndClasses(argTypes, structs, typeSystem, assocNamespaces, assocClasses);

    std::unordered_set<const FunctionDecl*> seenDecls;
    for (const FunctionDecl* existing : outDecls) {
        seenDecls.insert(existing);
    }

    // 1. Collect ordinary namespace-level free functions in associated namespaces (plus inline children, without using-directives).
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
        const auto fit = hiddenFriends_.find(cls);
        if (fit == hiddenFriends_.end()) {
            continue;
        }
        for (FunctionDecl* friendFn : fit->second) {
            if (friendFn == nullptr || friendFn->name != name || !seenDecls.insert(friendFn).second) {
                continue;
            }
            bool duplicateSig = false;
            for (FunctionDecl*& existing : outDecls) {
                if (existing == nullptr || existing->qualifiedName != friendFn->qualifiedName
                    || existing->params.size() != friendFn->params.size()
                    || existing->isVariadic != friendFn->isVariadic) {
                    continue;
                }
                bool sameParams = true;
                for (size_t i = 0; i < friendFn->params.size(); ++i) {
                    if (existing->params[i].richType != friendFn->params[i].richType) {
                        sameParams = false;
                        break;
                    }
                }
                if (sameParams) {
                    if (!friendFn->isDeclarationOnly && existing->isDeclarationOnly) {
                        existing = friendFn;
                    }
                    duplicateSig = true;
                    break;
                }
            }
            if (!duplicateSig) {
                outDecls.push_back(friendFn);
            }
        }
    }
}

void ScopeGraph::registerHiddenFriend(const std::string& ownerStruct, FunctionDecl* friendFn)
{
    if (ownerStruct.empty() || friendFn == nullptr) {
        return;
    }
    auto& friends = hiddenFriends_[ownerStruct];
    for (const FunctionDecl* existing : friends) {
        if (existing == friendFn) {
            return;
        }
    }
    friends.push_back(friendFn);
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
        const auto uit = node->usingDecls.find(leaf);
        if (uit == node->usingDecls.end()) {
            break;
        }
        cur = uit->second;
    }
    return cur;
}

bool ScopeGraph::resolveTypeName(
    const std::string& rawName,
    const std::vector<std::string>& activeNamespaces,
    const std::vector<std::vector<const UsingDecl*>>& blockUsings,
    std::string& outResolved) const
{
    if (rawName.empty()) {
        return false;
    }

    auto hasTypeInNode = [&](const ScopeNode* node, const std::string& leaf, std::string& foundKey) -> bool {
        if (node == nullptr) {
            return false;
        }
        const std::string cand = node->qualifiedName.empty() ? leaf : (node->qualifiedName + "::" + leaf);
        if (node->aliases.contains(leaf) || node->enums.contains(leaf) || node->structs.contains(leaf)) {
            foundKey = cand;
            return true;
        }
        const auto uit = node->usingDecls.find(leaf);
        if (uit != node->usingDecls.end()) {
            foundKey = resolveUsingChain(uit->second);
            return true;
        }
        for (const ScopeNode* ic : node->inlineChildren) {
            const std::string icCand = ic->qualifiedName + "::" + leaf;
            if (ic->aliases.contains(leaf) || ic->enums.contains(leaf) || ic->structs.contains(leaf)) {
                foundKey = icCand;
                return true;
            }
            const auto icUit = ic->usingDecls.find(leaf);
            if (icUit != ic->usingDecls.end()) {
                foundKey = resolveUsingChain(icUit->second);
                return true;
            }
        }
        return false;
    };

    std::string prefix;
    std::string leaf;
    splitPrefixAndLeaf(rawName, prefix, leaf);

    if (!prefix.empty()) {
        const std::string canonPrefix = canonicalizeNamespace(prefix, activeNamespaces);
        const ScopeNode* node = findNode(canonPrefix);
        std::unordered_set<std::string> visited;
        auto searchQual = [&](auto& self, const ScopeNode* cur) -> bool {
            if (cur == nullptr || !visited.insert(cur->qualifiedName).second) {
                return false;
            }
            if (hasTypeInNode(cur, leaf, outResolved)) {
                return true;
            }
            for (const std::string& dp : cur->usingDirectives) {
                if (self(self, findNode(dp))) {
                    return true;
                }
            }
            return false;
        };
        if (searchQual(searchQual, node)) {
            return true;
        }
        if (!canonPrefix.empty() && canonPrefix != prefix) {
            outResolved = canonPrefix + "::" + leaf;
            return true;
        }
        return false;
    }

    // Unqualified lookup: check block using declarations/directives first.
    for (auto bit = blockUsings.rbegin(); bit != blockUsings.rend(); ++bit) {
        for (const UsingDecl* ud : *bit) {
            if (ud == nullptr || ud->isTypeAlias) {
                continue;
            }
            if (!ud->isDirective && !ud->isEnum && !ud->isNamespaceAlias && ud->name == leaf) {
                const std::string canonPrefix = canonicalizeNamespace(joinNamespacePath(ud->scopes), activeNamespaces);
                outResolved = resolveUsingChain(canonPrefix.empty() ? leaf : (canonPrefix + "::" + leaf));
                return true;
            }
            if (ud->isDirective) {
                std::vector<std::string> segs = ud->scopes;
                if (!ud->name.empty()) {
                    segs.push_back(ud->name);
                }
                const ScopeNode* dNode = findNode(canonicalizeNamespace(joinNamespacePath(segs), activeNamespaces));
                if (hasTypeInNode(dNode, leaf, outResolved)) {
                    return true;
                }
            }
        }
    }

    // Enclosing namespaces outward to root.
    for (size_t n = activeNamespaces.size();; --n) {
        std::vector<std::string> sub(activeNamespaces.begin(), activeNamespaces.begin() + static_cast<ptrdiff_t>(n));
        const ScopeNode* nsNode = findNode(joinNamespacePath(sub));
        if (hasTypeInNode(nsNode, leaf, outResolved)) {
            return true;
        }
        if (nsNode != nullptr) {
            for (const std::string& dp : nsNode->usingDirectives) {
                if (hasTypeInNode(findNode(dp), leaf, outResolved)) {
                    return true;
                }
            }
        }
        if (n == 0) {
            break;
        }
    }
    return false;
}

bool ScopeGraph::resolveValueOrConstantName(
    const std::string& rawName,
    const std::vector<std::string>& activeNamespaces,
    const std::vector<std::vector<const UsingDecl*>>& blockUsings,
    std::string& outResolved) const
{
    if (rawName.empty()) {
        return false;
    }

    auto hasValueInNode = [&](const ScopeNode* node, const std::string& leaf, std::string& foundKey) -> bool {
        if (node == nullptr) {
            return false;
        }
        const std::string cand = node->qualifiedName.empty() ? leaf : (node->qualifiedName + "::" + leaf);
        if (node->constants.contains(leaf) || node->globals.contains(leaf)) {
            foundKey = cand;
            return true;
        }
        for (const std::string& enumQName : node->usingEnums) {
            foundKey = enumQName + "::" + leaf;
            return true;
        }
        const auto uit = node->usingDecls.find(leaf);
        if (uit != node->usingDecls.end()) {
            foundKey = resolveUsingChain(uit->second);
            return true;
        }
        for (const ScopeNode* ic : node->inlineChildren) {
            const std::string icCand = ic->qualifiedName + "::" + leaf;
            if (ic->constants.contains(leaf) || ic->globals.contains(leaf)) {
                foundKey = icCand;
                return true;
            }
            const auto icUit = ic->usingDecls.find(leaf);
            if (icUit != ic->usingDecls.end()) {
                foundKey = resolveUsingChain(icUit->second);
                return true;
            }
        }
        return false;
    };

    std::string prefix;
    std::string leaf;
    splitPrefixAndLeaf(rawName, prefix, leaf);

    if (!prefix.empty()) {
        const std::string canonPrefix = canonicalizeNamespace(prefix, activeNamespaces);
        const ScopeNode* node = findNode(canonPrefix);
        if (hasValueInNode(node, leaf, outResolved)) {
            return true;
        }
        if (!canonPrefix.empty()) {
            outResolved = canonPrefix + "::" + leaf;
            return true;
        }
        return false;
    }

    // Check block-level using declarations, using-enums, and using-directives.
    for (auto bit = blockUsings.rbegin(); bit != blockUsings.rend(); ++bit) {
        for (const UsingDecl* ud : *bit) {
            if (ud == nullptr || ud->isTypeAlias) {
                continue;
            }
            if (ud->isEnum) {
                const std::string enumPrefix = canonicalizeNamespace(joinNamespacePath(ud->scopes), activeNamespaces);
                const std::string enumQName = enumPrefix.empty() ? ud->name : (enumPrefix + "::" + ud->name);
                const ScopeNode* eScope = findNode(enumPrefix);
                if (eScope != nullptr) {
                    const auto eit = eScope->enums.find(ud->name);
                    if (eit != eScope->enums.end() && eit->second != nullptr) {
                        for (const auto& [ename, _] : eit->second->enumerators) {
                            if (ename == leaf) {
                                outResolved = enumQName + "::" + leaf;
                                return true;
                            }
                        }
                    }
                }
            } else if (!ud->isDirective && !ud->isNamespaceAlias && ud->name == leaf) {
                const std::string canonPrefix = canonicalizeNamespace(joinNamespacePath(ud->scopes), activeNamespaces);
                outResolved = resolveUsingChain(canonPrefix.empty() ? leaf : (canonPrefix + "::" + leaf));
                return true;
            } else if (ud->isDirective) {
                std::vector<std::string> segs = ud->scopes;
                if (!ud->name.empty()) {
                    segs.push_back(ud->name);
                }
                const ScopeNode* dNode = findNode(canonicalizeNamespace(joinNamespacePath(segs), activeNamespaces));
                if (hasValueInNode(dNode, leaf, outResolved)) {
                    return true;
                }
            }
        }
    }

    // Search enclosing namespaces from innermost out.
    for (size_t n = activeNamespaces.size();; --n) {
        std::vector<std::string> sub(activeNamespaces.begin(), activeNamespaces.begin() + static_cast<ptrdiff_t>(n));
        const ScopeNode* nsNode = findNode(joinNamespacePath(sub));
        if (hasValueInNode(nsNode, leaf, outResolved)) {
            return true;
        }
        if (nsNode != nullptr) {
            for (const std::string& dp : nsNode->usingDirectives) {
                if (hasValueInNode(findNode(dp), leaf, outResolved)) {
                    return true;
                }
            }
        }
        if (n == 0) {
            break;
        }
    }
    return false;
}

void Sema::buildScopeGraph()
{
    scopeGraph_.build(tu_, structs_, enums_, aliases_, globals_, constants_);
}

void Sema::collectCallCandidates(
    const CallExpr* call,
    const std::string& lookupName,
    const std::vector<Type>& argTypes,
    std::vector<FunctionDecl*>& outDecls) const
{
    outDecls.clear();
    if (call == nullptr) {
        return;
    }

    // Qualified call suppresses ADL per ISO §6.5.4 and queries resolved scope directly.
    if (dynamic_cast<const QualifiedRefExpr*>(call->calleeExpr) != nullptr
        || lookupName.find("::") != std::string::npos) {
        std::string scopePrefix;
        std::string leaf;
        splitPrefixAndLeaf(lookupName, scopePrefix, leaf);
        if (scopePrefix.empty()) {
            const auto ovIt = overloads_.find(lookupName);
            if (ovIt != overloads_.end()) {
                for (const FunctionSignature& sig : ovIt->second) {
                    if (sig.decl != nullptr && !sig.decl->isFriend) {
                        outDecls.push_back(sig.decl);
                    }
                }
            }
            return;
        }
        scopeGraph_.collectQualifiedFunctions(scopePrefix, leaf, activeNamespaces_, outDecls);
        if (outDecls.empty()) {
            const std::string canonScope = scopeGraph_.canonicalizeNamespace(scopePrefix, activeNamespaces_);
            const std::string canonKey = canonScope.empty() ? leaf : (canonScope + "::" + leaf);
            const auto ovIt = overloads_.find(canonKey);
            if (ovIt != overloads_.end()) {
                for (const FunctionSignature& sig : ovIt->second) {
                    if (sig.decl != nullptr && !sig.decl->isFriend) {
                        outDecls.push_back(sig.decl);
                    }
                }
            }
            // [ISO/IEC 14882:2024 §6.5.3.2] Search inherited static member functions across base classes.
            if (outDecls.empty() && !canonScope.empty()) {
                auto stIt = structs_.find(canonScope);
                if (stIt == structs_.end() || stIt->second == nullptr) {
                    std::string sgScope;
                    if (scopeGraph_.resolveTypeName(scopePrefix, activeNamespaces_, blockUsings_, sgScope)) {
                        stIt = structs_.find(sgScope);
                    }
                }
                if (stIt != structs_.end() && stIt->second != nullptr) {
                    std::queue<std::string> pending;
                    std::unordered_set<std::string> visited;
                    visited.insert(stIt->second->qualifiedName);
                    auto enqueueFrom = [&](const StructDecl* cur) {
                        for (const BaseSubobjectInfo& sub : cur->baseSubobjects) {
                            if (!sub.baseQualifiedName.empty() && visited.size() < 64u && visited.insert(sub.baseQualifiedName).second) {
                                pending.push(sub.baseQualifiedName);
                            }
                        }
                        for (const BaseSubobjectInfo& vb : cur->virtualBases) {
                            if (!vb.baseQualifiedName.empty() && visited.size() < 64u && visited.insert(vb.baseQualifiedName).second) {
                                pending.push(vb.baseQualifiedName);
                            }
                        }
                        for (const BaseClassSpec& bs : cur->bases) {
                            if (!bs.baseName.empty() && visited.size() < 64u && visited.insert(bs.baseName).second) {
                                pending.push(bs.baseName);
                            }
                        }
                        if (!cur->baseStructName.empty() && visited.size() < 64u && visited.insert(cur->baseStructName).second) {
                            pending.push(cur->baseStructName);
                        }
                    };
                    enqueueFrom(stIt->second);
                    while (!pending.empty() && outDecls.empty()) {
                        const std::string baseName = pending.front();
                        pending.pop();
                        if (const auto bov = overloads_.find(baseName + "::" + leaf); bov != overloads_.end()) {
                            for (const FunctionSignature& sig : bov->second) {
                                if (sig.decl != nullptr && sig.decl->isStatic && !sig.decl->isFriend) {
                                    outDecls.push_back(sig.decl);
                                }
                            }
                        }
                        if (outDecls.empty()) {
                            if (const auto bit = structs_.find(baseName); bit != structs_.end() && bit->second != nullptr) {
                                enqueueFrom(bit->second);
                            }
                        }
                    }
                }
            }
        }
        return;
    }

    // [ISO/IEC 14882:2024 §6.5.2 + §6.5.4] Search enclosing class static members, unqualified lookup, and ADL.
    if (!activeStruct_.empty()) {
        if (const auto sit = overloads_.find(activeStruct_ + "::" + lookupName); sit != overloads_.end()) {
            for (const FunctionSignature& sig : sit->second) {
                if (sig.decl != nullptr && sig.decl->isStatic && !sig.decl->isFriend) {
                    outDecls.push_back(sig.decl);
                }
            }
            if (!outDecls.empty()) {
                return;
            }
        }
        if (const auto stIt = structs_.find(activeStruct_); stIt != structs_.end() && stIt->second != nullptr) {
            std::queue<std::string> pending;
            std::unordered_set<std::string> visited;
            visited.insert(stIt->second->qualifiedName);
            auto enqueueFrom = [&](const StructDecl* cur) {
                for (const BaseSubobjectInfo& sub : cur->baseSubobjects) {
                    if (!sub.baseQualifiedName.empty() && visited.size() < 64u && visited.insert(sub.baseQualifiedName).second) {
                        pending.push(sub.baseQualifiedName);
                    }
                }
                for (const BaseSubobjectInfo& vb : cur->virtualBases) {
                    if (!vb.baseQualifiedName.empty() && visited.size() < 64u && visited.insert(vb.baseQualifiedName).second) {
                        pending.push(vb.baseQualifiedName);
                    }
                }
                for (const BaseClassSpec& bs : cur->bases) {
                    if (!bs.baseName.empty() && visited.size() < 64u && visited.insert(bs.baseName).second) {
                        pending.push(bs.baseName);
                    }
                }
                if (!cur->baseStructName.empty() && visited.size() < 64u && visited.insert(cur->baseStructName).second) {
                    pending.push(cur->baseStructName);
                }
            };
            enqueueFrom(stIt->second);
            while (!pending.empty() && outDecls.empty()) {
                const std::string baseName = pending.front();
                pending.pop();
                if (const auto bov = overloads_.find(baseName + "::" + lookupName); bov != overloads_.end()) {
                    for (const FunctionSignature& sig : bov->second) {
                        if (sig.decl != nullptr && sig.decl->isStatic && !sig.decl->isFriend) {
                            outDecls.push_back(sig.decl);
                        }
                    }
                }
                if (outDecls.empty()) {
                    if (const auto bit = structs_.find(baseName); bit != structs_.end() && bit->second != nullptr) {
                        enqueueFrom(bit->second);
                    }
                }
            }
            if (!outDecls.empty()) {
                return;
            }
        }
    }
    scopeGraph_.collectUnqualifiedFunctions(lookupName, activeNamespaces_, blockUsings_, outDecls);
    // [ISO/IEC 14882:2024 §13.8.4.2] Phase-1 unqualified lookup in a template instantiation
    // considers only declarations visible at the point of template definition.
    if (activeFuncDecl_ != nullptr && activeFuncDecl_->isTemplateInstantiation
        && activeFuncDecl_->templateDefOffset > 0u) {
        const uint32_t defFile = activeFuncDecl_->templateDefFileId;
        const uint32_t defOff = activeFuncDecl_->templateDefOffset;
        outDecls.erase(
            std::remove_if(outDecls.begin(), outDecls.end(), [defFile, defOff](const FunctionDecl* d) {
                return d != nullptr && !d->isTemplateInstantiation
                    && d->location.fileId == defFile && d->location.offset > defOff;
            }),
            outDecls.end());
    }
    const bool hasBlockDeclShadow = std::any_of(
        scopes_.rbegin(),
        scopes_.rend(),
        [&](const auto& scope) { return scope.contains(lookupName); });
    if (!hasBlockDeclShadow && !argTypes.empty()) {
        scopeGraph_.collectADLFunctions(lookupName, argTypes, structs_, tu_ != nullptr ? tu_->typeSystem : nullptr, outDecls);
    }
}

} // namespace compiler
