/**
 * @file SemaLookup.cpp
 * @brief Hierarchical scope graph construction, unqualified/qualified lookup, and ISO §6.5.4 ADL.
 */
#include "SemaLookupInternal.hpp"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace compiler::sema {

namespace {

/**
 * @brief Return true when two FunctionDecl entries have identical parameter types.
 * @param lhs First function declaration.
 * @param rhs Second function declaration.
 * @return True when parameter rich types match pairwise.
 */
bool hasSameParameterTypes(const compiler::parse::FunctionDecl* lhs, const compiler::parse::FunctionDecl* rhs)
{
    for (size_t i = 0; i < lhs->params.size(); ++i) {
        if (lhs->params[i].richType != rhs->params[i].richType) {
            return false;
        }
    }
    return true;
}

} // namespace

/// @cond INTERNAL

/**
 * @brief Look up a ScopeNode pointer from the node map by qualified name.
 * @param nodesByName Scope graph node table.
 * @param qname Qualified namespace path.
 * @return Matching ScopeNode pointer or nullptr.
 */
const ScopeNode* findNodeInMap(const ScopeNodeMap& nodesByName, const std::string& qname)
{
    const ScopeNodeMap::const_iterator it = nodesByName.find(qname);
    return (it != nodesByName.end()) ? it->second : nullptr;
}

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
 * @brief Build a qualified path from the first count elements of activeNamespaces.
 * @param activeNamespaces Active enclosing namespace stack.
 * @param count Number of leading segments to join.
 * @return Joined namespace path.
 */
std::string joinPrefixNamespaces(const std::vector<std::string>& activeNamespaces, size_t count)
{
    std::vector<std::string> sub(activeNamespaces.begin(), activeNamespaces.begin() + static_cast<ptrdiff_t>(count));
    return joinNamespacePath(sub);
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
        } else if ((ch == '>') && (angleDepth > 0)) {
            --angleDepth;
        } else if ((angleDepth == 0) && (ch == ':') && (qualifiedName[i + 1] == ':')) {
            lastSep = i;
            ++i;
        } else {
            // Other characters do not affect scope separator tracking.
        }
    }
    if (lastSep == std::string::npos) {
        outPrefix.clear();
        outLeaf = qualifiedName;
    } else {
        outPrefix = qualifiedName.substr(0, lastSep);
        outLeaf   = qualifiedName.substr(lastSep + 2);
    }
}

/**
 * @brief Build the target path for a using-directive declaration.
 * @param ud Using-directive declaration.
 * @return Joined directive target namespace path.
 */
std::string buildUsingDirectivePath(const compiler::parse::UsingDecl* ud)
{
    std::vector<std::string> segs = ud->scopes;
    if (!ud->name.empty()) {
        segs.push_back(ud->name);
    }
    return joinNamespacePath(segs);
}

/**
 * @brief Merge a function declaration into a candidate list, replacing declaration-only entries.
 * @param list Destination declaration list.
 * @param fn Function declaration to insert or merge.
 * @param checkConstMethod True to distinguish const-qualified member methods.
 */
void mergeFunctionDeclaration(
    std::vector<compiler::parse::FunctionDecl*>& list, compiler::parse::FunctionDecl* fn, bool checkConstMethod)
{
    for (compiler::parse::FunctionDecl*& existing : list) {
        if ((existing == nullptr) || (existing->qualifiedName != fn->qualifiedName)
            || (existing->params.size() != fn->params.size()) || (existing->isVariadic != fn->isVariadic)) {
            continue;
        }
        if (checkConstMethod && (existing->isConstMethod != fn->isConstMethod)) {
            continue;
        }
        if (hasSameParameterTypes(existing, fn)) {
            if (!fn->isDeclarationOnly && existing->isDeclarationOnly) {
                existing = fn;
            }
            return;
        }
    }
    list.push_back(fn);
}

/**
 * @brief Return true when a UsingDecl names a direct using-declaration matching leaf.
 * @param ud Using declaration node.
 * @param leaf Identifier to match.
 * @return True for non-directive, non-enum, non-alias using declarations naming leaf.
 */
bool isMatchingUsingDecl(const compiler::parse::UsingDecl* ud, const std::string& leaf)
{
    return !ud->isDirective && !ud->isEnum && !ud->isNamespaceAlias && (ud->name == leaf);
}
/// @endcond

namespace {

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
 * @brief Follow chained namespace aliases starting from an enclosing scope node.
 * @param probe Enclosing scope where the initial alias was found.
 * @param initialTarget Target path string of the first alias.
 * @return Final alias target string after cycle-bounded expansion.
 */
std::string chaseNamespaceAlias(const ScopeNode* probe, const std::string& initialTarget)
{
    std::string target = initialTarget;
    std::unordered_set<std::string> seenAliases;
    for (int hops = 0; hops < 16; ++hops) {
        if (!seenAliases.insert(target).second) {
            break;
        }
        const std::vector<std::string> tParts = splitQualifiedPath(target);
        if (tParts.size() != 1u) {
            break;
        }
        const ScopeNode* parentProbe = probe;
        bool chained                 = false;
        while (parentProbe != nullptr) {
            const decltype((parentProbe->namespaceAliases).end()) a2 = parentProbe->namespaceAliases.find(tParts[0]);
            if (a2 != parentProbe->namespaceAliases.end()) {
                target  = a2->second;
                chained = true;
                break;
            }
            parentProbe = parentProbe->parent;
        }
        if (!chained) {
            break;
        }
    }
    return target;
}

/**
 * @brief Expand a leading namespace alias segment when present in enclosing scopes.
 * @param segs Input qualified prefix segments.
 * @param cur Starting scope node.
 * @return Expanded segment vector.
 */
std::vector<std::string> expandLeadingNamespaceAlias(const std::vector<std::string>& segs, const ScopeNode* cur)
{
    const ScopeNode* probe = cur;
    while (probe != nullptr) {
        const decltype((probe->namespaceAliases).end()) ait = probe->namespaceAliases.find(segs[0]);
        if (ait != probe->namespaceAliases.end()) {
            const std::string target                   = chaseNamespaceAlias(probe, ait->second);
            const std::vector<std::string> targetParts = splitQualifiedPath(target);
            std::vector<std::string> resolvedSegs      = targetParts;
            for (size_t i = 1; i < segs.size(); ++i) {
                resolvedSegs.push_back(segs[i]);
            }
            return resolvedSegs;
        }
        probe = probe->parent;
    }
    return segs;
}

/**
 * @brief Find starting scope node for relative child namespace prefix resolution.
 * @param root Global root scope node.
 * @param cur Starting enclosing scope node.
 * @param leadSeg First segment of the resolved prefix.
 * @return ScopeNode from which to begin segment traversal.
 */
const ScopeNode* findPrefixWalkStart(const ScopeNode* root, const ScopeNode* cur, const std::string& leadSeg)
{
    const ScopeNode* probe = cur;
    while (probe != nullptr) {
        if (probe->children.contains(leadSeg)) {
            return probe;
        }
        probe = probe->parent;
    }
    return root;
}

/**
 * @brief Advance one segment along the namespace tree, checking children, aliases, and inline namespaces.
 * @param walk Current scope node.
 * @param seg Next segment identifier.
 * @param nodesByName Scope node table for alias target lookup.
 * @return Next scope node, or nullptr when unresolved.
 */
const ScopeNode* stepNamespaceSegment(const ScopeNode* walk, const std::string& seg, const ScopeNodeMap& nodesByName)
{
    const decltype((walk->children).end()) it = walk->children.find(seg);
    if (it != walk->children.end()) {
        return it->second;
    }
    const decltype((walk->namespaceAliases).end()) ait = walk->namespaceAliases.find(seg);
    if (ait != walk->namespaceAliases.end()) {
        return findNodeInMap(nodesByName, ait->second);
    }
    for (const ScopeNode* ic : walk->inlineChildren) {
        const decltype((ic->children).end()) icIt = ic->children.find(seg);
        if (icIt != ic->children.end()) {
            return icIt->second;
        }
    }
    return nullptr;
}

/**
 * @brief Append an inline namespace node to its parent inlineChildren list once.
 * @param node Inline namespace node.
 */
void linkInlineChild(ScopeNode* node)
{
    if (node->parent == nullptr) {
        return;
    }
    const bool already = std::any_of(node->parent->inlineChildren.begin(), node->parent->inlineChildren.end(),
        [node](const ScopeNode* existing) { return existing == node; });
    if (!already) {
        node->parent->inlineChildren.push_back(node);
    }
}

/**
 * @brief Register a namespace-scope symbol map entry unless its parent prefix is a struct.
 * @param key Qualified symbol key.
 * @param structs Known struct declarations.
 * @param outPrefix Output namespace prefix.
 * @param outLeaf Output leaf symbol identifier.
 * @return True when symbol belongs to a namespace scope.
 */
bool extractNamespaceSymbolKey(const std::string& key,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs, std::string& outPrefix,
    std::string& outLeaf)
{
    splitPrefixAndLeaf(key, outPrefix, outLeaf);
    return !structs.contains(outPrefix);
}

/**
 * @brief Record a hidden friend list on its owning struct entry.
 * @param sd Struct declaration holding friend declarations.
 * @param hiddenFriends Output hidden friends index.
 */
void indexStructHiddenFriends(const compiler::parse::StructDecl* sd,
    std::unordered_map<std::string, std::vector<compiler::parse::FunctionDecl*>>& hiddenFriends)
{
    if (sd->friendFunctions.empty()) {
        return;
    }
    std::vector<compiler::parse::FunctionDecl*>& friends = hiddenFriends[sd->qualifiedName];
    for (compiler::parse::FunctionDecl* ffn : sd->friendFunctions) {
        if (ffn != nullptr) {
            friends.push_back(ffn);
        }
    }
}

/**
 * @brief Register a namespace-scoped using declaration, directive, or enum entry on an owner node.
 * @param ownerNode Enclosing namespace node.
 * @param ud Using declaration AST node.
 * @param resolvedPrefix Canonicalized prefix path for ud->scopes.
 */
void recordNonAliasUsing(ScopeNode* ownerNode, const compiler::parse::UsingDecl* ud, const std::string& resolvedPrefix)
{
    if (ud->isDirective) {
        ownerNode->usingDirectives.push_back(resolvedPrefix);
    } else if (ud->isEnum) {
        ownerNode->usingEnums.push_back(resolvedPrefix.empty() ? ud->name : (resolvedPrefix + "::" + ud->name));
    } else {
        ownerNode->usingDecls[ud->name] = resolvedPrefix.empty() ? ud->name : (resolvedPrefix + "::" + ud->name);
    }
}

/**
 * @brief Index namespace-scope structs (with hidden friends) and enums.
 * @param ensureFn Callable returning ScopeNode* for a namespace prefix.
 * @param structs Registered structs map.
 * @param enums Registered enums map.
 * @param hiddenFriends Output hidden-friend table keyed by struct name.
 */
template <typename EnsureFn>
void indexStructsAndEnums(EnsureFn&& ensureFn,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
    const std::unordered_map<std::string, compiler::parse::EnumDecl*>& enums,
    std::unordered_map<std::string, std::vector<compiler::parse::FunctionDecl*>>& hiddenFriends)
{
    for (const auto& [key, sd] : structs) {
        if ((sd != nullptr) && (key == sd->qualifiedName)) {
            std::string nsPrefix;
            std::string leaf;
            splitPrefixAndLeaf(sd->qualifiedName, nsPrefix, leaf);
            ensureFn(nsPrefix)->structs[leaf] = sd;
            indexStructHiddenFriends(sd, hiddenFriends);
        }
    }
    for (const auto& [key, ed] : enums) {
        if ((ed != nullptr) && (key == ed->qualifiedName)) {
            std::string nsPrefix;
            std::string leaf;
            splitPrefixAndLeaf(ed->qualifiedName, nsPrefix, leaf);
            ensureFn(nsPrefix)->enums[leaf] = ed;
        }
    }
}

/**
 * @brief Index namespace-scope aliases, globals, and constants.
 * @param ensureFn Callable returning ScopeNode* for a namespace prefix.
 * @param structs Registered structs map used to skip struct-scoped keys.
 * @param aliases Registered aliases map.
 * @param globals Registered globals map.
 * @param constants Registered constants map.
 */
template <typename EnsureFn>
void indexNamespaceValueTables(EnsureFn&& ensureFn,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
    const std::unordered_map<std::string, compiler::parse::Type>& aliases,
    const std::unordered_map<std::string, compiler::parse::Type>& globals,
    const std::unordered_map<std::string, int64_t>& constants)
{
    for (const auto& [key, aliasT] : aliases) {
        std::string nsPrefix;
        std::string leaf;
        if (extractNamespaceSymbolKey(key, structs, nsPrefix, leaf)) {
            ensureFn(nsPrefix)->aliases[leaf] = aliasT;
        }
    }
    for (const auto& [key, gType] : globals) {
        std::string nsPrefix;
        std::string leaf;
        if (extractNamespaceSymbolKey(key, structs, nsPrefix, leaf)) {
            ensureFn(nsPrefix)->globals[leaf] = gType;
        }
    }
    for (const auto& [key, cVal] : constants) {
        std::string nsPrefix;
        std::string leaf;
        if (extractNamespaceSymbolKey(key, structs, nsPrefix, leaf)) {
            ensureFn(nsPrefix)->constants[leaf] = cVal;
        }
    }
}

/**
 * @brief Index free non-friend functions from a translation unit into their enclosing namespace nodes.
 * @param tu Active translation unit.
 * @param ensureFn Callable returning ScopeNode* for a namespace prefix.
 */
template <typename EnsureFn> void indexFreeFunctions(const compiler::parse::TranslationUnit* tu, EnsureFn&& ensureFn)
{
    for (compiler::parse::FunctionDecl* fn : tu->functions) {
        if ((fn == nullptr) || fn->isFriend || !fn->ownerStruct.empty()) {
            continue;
        }
        std::string nsPrefix = joinNamespacePath(fn->scopeNamespaces);
        if (nsPrefix.empty()) {
            std::string leaf;
            splitPrefixAndLeaf(fn->qualifiedName, nsPrefix, leaf);
        }
        mergeFunctionDeclaration(ensureFn(nsPrefix)->functions[fn->name], fn, true);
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
    root_->kind      = ScopeKind::Global;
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
    const ScopeNodeMap::iterator found = nodesByName_.find(qname);
    if (found != nodesByName_.end()) {
        return found->second;
    }
    const std::vector<std::string> parts = splitQualifiedPath(qname);
    ScopeNode* cur                       = root_.get();
    std::string accum;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            accum.append("::");
        }
        accum.append(parts[i]);
        const decltype((cur->children).end()) it = cur->children.find(parts[i]);
        if (it != cur->children.end()) {
            cur = it->second;
            continue;
        }
        auto nodeOwned      = std::make_unique<ScopeNode>();
        ScopeNode* node     = nodeOwned.get();
        node->qualifiedName = accum;
        node->kind          = inlineNamespaceSet_.contains(accum) ? ScopeKind::InlineNamespace : ScopeKind::Namespace;
        node->parent        = cur;
        ownedNodes_.push_back(std::move(nodeOwned));
        cur->children[parts[i]] = node;
        nodesByName_[accum]     = node;
        if (node->kind == ScopeKind::InlineNamespace) {
            cur->inlineChildren.push_back(node);
        }
        cur = node;
    }
    return cur;
}

const ScopeNode* ScopeGraph::findNode(const std::string& qname) const
{
    return findNodeInMap(nodesByName_, qname);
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
    const ScopeNode* cur                        = (startScope != nullptr) ? startScope : root_.get();
    const std::vector<std::string> resolvedSegs = (cur != nullptr) ? expandLeadingNamespaceAlias(segs, cur) : segs;
    // [ISO/IEC 14882:2024 §6.5.3] Resolve relative child namespace prefixes from enclosing scope outward.
    const ScopeNode* walk = (cur != nullptr) ? findPrefixWalkStart(root_.get(), cur, resolvedSegs[0]) : root_.get();
    for (const std::string& seg : resolvedSegs) {
        if (walk == nullptr) {
            break;
        }
        walk = stepNamespaceSegment(walk, seg, nodesByName_);
    }
    return (walk != nullptr) ? walk->qualifiedName : joinNamespacePath(resolvedSegs);
}

std::string ScopeGraph::canonicalizeNamespace(
    const std::string& nsPath, const std::vector<std::string>& activeNamespaces) const
{
    if (nsPath.empty()) {
        return "";
    }
    const ScopeNode* start = findNode(joinNamespacePath(activeNamespaces));
    if (start == nullptr) {
        start = root_.get();
    }
    const std::string resolved = resolveNamespacePrefix(nsPath, start);
    if (findNode(resolved) != nullptr) {
        return resolved;
    }
    // Try relative to each enclosing namespace if unqualified lookup refers to nested namespace/alias.
    for (size_t n = activeNamespaces.size(); n > 0; --n) {
        const std::string rel = joinPrefixNamespaces(activeNamespaces, n) + "::" + nsPath;
        const std::string r2  = resolveNamespacePrefix(rel, root_.get());
        if (findNode(r2) != nullptr) {
            return r2;
        }
    }
    return resolved;
}

// clean-allow: CC-002 (header signature fixed in ScopeGraph.hpp)
void ScopeGraph::build(const compiler::parse::TranslationUnit* tu,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
    const std::unordered_map<std::string, compiler::parse::EnumDecl*>& enums,
    const std::unordered_map<std::string, compiler::parse::Type>& aliases,
    const std::unordered_map<std::string, compiler::parse::Type>& globals,
    const std::unordered_map<std::string, int64_t>& constants)
{
    clear();
    if (tu == nullptr) {
        return;
    }
    for (const std::string& ins : tu->inlineNamespaces) {
        inlineNamespaceSet_.insert(ins);
    }
    for (const std::string& ins : tu->inlineNamespaces) {
        ScopeNode* node = ensureNamespace(ins);
        node->kind      = ScopeKind::InlineNamespace;
        linkInlineChild(node);
    }
    auto ensureNs = [this](const std::string& p) -> ScopeNode* { return ensureNamespace(p); };
    indexStructsAndEnums(ensureNs, structs, enums, hiddenFriends_);
    indexNamespaceValueTables(ensureNs, structs, aliases, globals, constants);
    indexFreeFunctions(tu, ensureNs);
    for (const compiler::parse::UsingDecl* ud : tu->usingDecls) {
        if ((ud != nullptr) && ud->isNamespaceAlias) {
            ScopeNode* ownerNode                  = ensureNamespace(joinNamespacePath(ud->enclosingNamespaces));
            ownerNode->namespaceAliases[ud->name] = resolveNamespacePrefix(joinNamespacePath(ud->scopes), ownerNode);
        }
    }
    for (const compiler::parse::UsingDecl* ud : tu->usingDecls) {
        if ((ud == nullptr) || ud->isNamespaceAlias) {
            continue;
        }
        ScopeNode* ownerNode   = ensureNamespace(joinNamespacePath(ud->enclosingNamespaces));
        const std::string path = ud->isDirective ? buildUsingDirectivePath(ud) : joinNamespacePath(ud->scopes);
        recordNonAliasUsing(ownerNode, ud, resolveNamespacePrefix(path, ownerNode));
    }
}

void Sema::buildScopeGraph()
{
    scopeGraph_.build(tu_, structs_, enums_, aliases_, globals_, constants_);
}

} // namespace compiler::sema
