/**
 * @file ScopeGraph.hpp
 * @brief Hierarchical namespace scope graph, using directives, aliases, and ISO §6.5.4 ADL engine.
 */
#pragma once

#include "compiler/parse/AST.hpp"

#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace compiler::sema {

/**
 * @brief Classification of a lexical or declarative scope node.
 * @satisfies REQ-CPP23-6.5-01-L01
 */
enum class ScopeKind {
    Global, ///< Translation unit global namespace scope.
    Namespace, ///< Named or unnamed namespace scope.
    InlineNamespace, ///< Inline namespace whose members export to enclosing parent.
    Class, ///< Class or struct member scope.
    Block ///< Compound statement block scope.
};

/**
 * @brief Node in the hierarchical namespace and lookup graph.
 * @satisfies REQ-CPP23-6.5-01-L01
 */
struct ScopeNode {
    std::string qualifiedName; ///< Full double-colon qualified scope path, empty for global scope.
    ScopeKind kind { ScopeKind::Namespace }; ///< Scope node kind.
    ScopeNode* parent { nullptr }; ///< Enclosing parent scope, or nullptr for root.
    std::unordered_map<std::string, ScopeNode*> children; ///< Child namespace nodes keyed by unqualified segment.
    std::vector<ScopeNode*> inlineChildren; ///< Direct inline child namespaces transparent to enclosing lookup.
    std::unordered_map<std::string, std::string>
        namespaceAliases; ///< Local alias name mapped to target namespace path.
    std::vector<std::string> usingDirectives; ///< Nominated namespace paths from using-directives.
    std::unordered_map<std::string, std::string> usingDecls; ///< Local symbol name mapped to target qualified name.
    std::vector<std::string> usingEnums; ///< Qualified enum names imported by using-enum declarations.
    std::unordered_map<std::string, std::vector<compiler::parse::FunctionDecl*>>
        functions; ///< Free functions declared in this namespace.
    std::unordered_map<std::string, compiler::parse::StructDecl*> structs; ///< Struct definitions in this namespace.
    std::unordered_map<std::string, compiler::parse::EnumDecl*> enums; ///< Enum definitions in this namespace.
    std::unordered_map<std::string, compiler::parse::Type> aliases; ///< Type aliases in this namespace.
    std::unordered_map<std::string, compiler::parse::Type> globals; ///< Global variables in this namespace.
    std::unordered_map<std::string, int64_t> constants; ///< Compile-time integer constants in this namespace.
};

/**
 * @brief Unified scope graph supporting qualified, unqualified, using, inline namespace, and ADL lookup.
 * @satisfies REQ-CPP23-6.5-01-L01
 * @satisfies REQ-CPP23-6.5-02-L04
 */
class ScopeGraph {
public:
    /**
     * @brief Reset all scope nodes, inline sets, and hidden friend indexes.
     * @satisfies REQ-CPP23-6.5-01-L01
     */
    void clear();

    /**
     * @brief Populate the scope graph from a parsed TranslationUnit and registered tables.
     * @param tu Active TranslationUnit holding inline namespaces, using declarations, and functions.
     * @param structs Registered structs keyed by qualified name.
     * @param enums Registered enums keyed by qualified name.
     * @param aliases Registered type aliases keyed by qualified name.
     * @param globals Registered global variables keyed by qualified name.
     * @param constants Registered constants keyed by qualified name.
     * @satisfies REQ-CPP23-6.5-01-L01
     */
    void build(const compiler::parse::TranslationUnit* tu,
        const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
        const std::unordered_map<std::string, compiler::parse::EnumDecl*>& enums,
        const std::unordered_map<std::string, compiler::parse::Type>& aliases,
        const std::unordered_map<std::string, compiler::parse::Type>& globals,
        const std::unordered_map<std::string, int64_t>& constants);

    /**
     * @brief Canonicalize a potentially aliased or inline namespace path.
     * @param nsPath Input namespace path such as Lib or Lib::V1.
     * @param activeNamespaces Enclosing active namespaces at lookup point.
     * @return Canonical target namespace path.
     * @satisfies REQ-CPP23-6.5-01-L01
     */
    std::string canonicalizeNamespace(
        const std::string& nsPath, const std::vector<std::string>& activeNamespaces) const;

    /**
     * @brief Collect free functions through ordinary unqualified lookup (ISO §6.5.2).
     * @param name Unqualified function identifier.
     * @param activeNamespaces Enclosing namespaces from outermost to innermost.
     * @param blockUsings Stack of block-local using declarations.
     * @param outDecls Output vector appended with matching FunctionDecl pointers.
     * @satisfies REQ-CPP23-6.5-01-L01
     * @satisfies REQ-CPP23-6.5-02-L04
     */
    void collectUnqualifiedFunctions(const std::string& name, const std::vector<std::string>& activeNamespaces,
        const std::vector<std::vector<const compiler::parse::UsingDecl*>>& blockUsings,
        std::vector<compiler::parse::FunctionDecl*>& outDecls) const;

    /**
     * @brief Collect free functions through qualified lookup (ISO §6.5.3.2), excluding hidden friends.
     * @param scopePath Qualified namespace path before the final identifier.
     * @param name Final function identifier.
     * @param activeNamespaces Enclosing namespaces used when resolving leading aliases.
     * @param outDecls Output vector appended with matching FunctionDecl pointers.
     * @satisfies REQ-CPP23-6.5-01-L02
     * @satisfies REQ-CPP23-6.5-02-L04
     */
    void collectQualifiedFunctions(const std::string& scopePath, const std::string& name,
        const std::vector<std::string>& activeNamespaces, std::vector<compiler::parse::FunctionDecl*>& outDecls) const;

    /**
     * @brief Collect associated namespaces and associated classes for argument types (ISO §6.5.4).
     * @param argTypes Call argument types.
     * @param structs Registered struct declarations keyed by qualified name.
     * @param typeSystem Optional canonical TypeSystem for compound types.
     * @param outNamespaces Output set of associated namespace paths.
     * @param outClasses Output set of associated class qualified names.
     * @satisfies REQ-CPP23-6.5-01-L02
     * @satisfies REQ-CPP23-6.5-02-L04
     */
    void collectAssociatedNamespacesAndClasses(const std::vector<compiler::parse::Type>& argTypes,
        const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
        const compiler::parse::TypeSystem* typeSystem, std::unordered_set<std::string>& outNamespaces,
        std::unordered_set<std::string>& outClasses) const;

    /**
     * @brief Collect functions through Argument-Dependent Lookup across associated namespaces and hidden friends.
     * @param name Unqualified function or operator identifier.
     * @param argTypes Call argument types.
     * @param structs Registered struct declarations.
     * @param typeSystem Optional canonical TypeSystem pointer.
     * @param outDecls Output vector appended with unique ADL FunctionDecl candidates.
     * @satisfies REQ-CPP23-6.5-01-L02
     * @satisfies REQ-CPP23-6.5-02-L04
     */
    void collectADLFunctions(const std::string& name, const std::vector<compiler::parse::Type>& argTypes,
        const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
        const compiler::parse::TypeSystem* typeSystem, std::vector<compiler::parse::FunctionDecl*>& outDecls) const;

    /**
     * @brief Register a hidden friend function for an instantiated class.
     * @param ownerStruct Qualified name of the owning class.
     * @param friendFn Friend function declaration to index.
     * @satisfies REQ-CPP23-6.5-02-L04
     */
    void registerHiddenFriend(const std::string& ownerStruct, compiler::parse::FunctionDecl* friendFn);

    /**
     * @brief Resolve an unqualified or qualified type name through aliases, inline namespaces, and usings.
     * @param rawName Input type name.
     * @param activeNamespaces Enclosing namespaces.
     * @param blockUsings Active block-scope using declarations.
     * @param outResolved Output canonical qualified type name or alias key.
     * @return True if a matching type alias, struct, or enum key is found.
     * @satisfies REQ-CPP23-6.5-01-L02
     * @satisfies REQ-CPP23-6.5-02-L04
     */
    bool resolveTypeName(const std::string& rawName, const std::vector<std::string>& activeNamespaces,
        const std::vector<std::vector<const compiler::parse::UsingDecl*>>& blockUsings, std::string& outResolved) const;

    /**
     * @brief Resolve an identifier or qualified name to a global variable or constant key.
     * @param rawName Input identifier or qualified name.
     * @param activeNamespaces Enclosing namespaces.
     * @param blockUsings Active block-scope using declarations.
     * @param outResolved Output qualified key in globals_ or constants_.
     * @return True when resolved through the scope graph.
     * @satisfies REQ-CPP23-6.5-01-L02
     * @satisfies REQ-CPP23-6.5-02-L05
     */
    bool resolveValueOrConstantName(const std::string& rawName, const std::vector<std::string>& activeNamespaces,
        const std::vector<std::vector<const compiler::parse::UsingDecl*>>& blockUsings, std::string& outResolved) const;

    /**
     * @brief Check if a qualified namespace name is marked inline.
     * @param qname Qualified namespace path.
     * @return True if inline.
     * @satisfies REQ-CPP23-6.5-01-L02
     */
    bool isInlineNamespace(const std::string& qname) const;

private:
    /**
     * @brief Create or find a namespace node chain for a qualified namespace path.
     * @param qname Qualified namespace path, or empty for root.
     * @return Non-owning pointer to ScopeNode.
     * @satisfies REQ-CPP23-6.5-01-L02
     */
    ScopeNode* ensureNamespace(const std::string& qname);

    /**
     * @brief Locate an existing ScopeNode by qualified name.
     * @param qname Qualified namespace path.
     * @return Non-owning ScopeNode pointer, or nullptr.
     * @satisfies REQ-CPP23-6.5-01-L03
     */
    const ScopeNode* findNode(const std::string& qname) const;

    /**
     * @brief Resolve a qualified prefix containing namespace aliases to its canonical namespace path.
     * @param prefix Raw prefix path.
     * @param startScope Starting ScopeNode for relative alias lookup.
     * @return Canonical namespace path.
     * @satisfies REQ-CPP23-6.5-01-L03
     */
    std::string resolveNamespacePrefix(const std::string& prefix, const ScopeNode* startScope) const;

    /**
     * @brief Follow chained namespace using declarations to a canonical target name.
     * @param targetQName Initial qualified target name.
     * @return Canonical target qualified name after at most 16 hops.
     * @satisfies REQ-CPP23-6.5-02-L05
     */
    std::string resolveUsingChain(const std::string& targetQName) const;

    /**
     * @brief Collect functions matching name in a namespace and its transparent inline children.
     * @param node Target namespace node.
     * @param name Unqualified function name.
     * @param includeUsingDirectives True to search using-directives during qualified lookup.
     * @param visited Set of visited node paths guarding against directive cycles.
     * @param seenDecls Deduplication set of FunctionDecl pointers.
     * @param outDecls Output candidate vector.
     * @satisfies REQ-CPP23-6.5-01-L03
     */
    void gatherFunctionsInScope(const ScopeNode* node, const std::string& name, bool includeUsingDirectives,
        std::unordered_set<std::string>& visited, std::unordered_set<const compiler::parse::FunctionDecl*>& seenDecls,
        std::vector<compiler::parse::FunctionDecl*>& outDecls) const;

    std::unique_ptr<ScopeNode> root_; ///< Owned global root scope node.
    std::vector<std::unique_ptr<ScopeNode>> ownedNodes_; ///< Owned child namespace nodes.
    std::unordered_map<std::string, ScopeNode*> nodesByName_; ///< Fast lookup table from qualified path to ScopeNode.
    std::unordered_set<std::string> inlineNamespaceSet_; ///< Set of inline namespace qualified names.
    std::unordered_map<std::string, std::vector<compiler::parse::FunctionDecl*>>
        hiddenFriends_; ///< Friend functions keyed by owning struct.
};

} // namespace compiler::sema
