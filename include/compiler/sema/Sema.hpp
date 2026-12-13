/**
 * @file Sema.hpp
 * @brief Semantic analyzer for types, structs, templates, constexpr, and inline asm.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/parse/AST.hpp"
#include "compiler/target/TargetInfo.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace compiler {

/**
 * @brief Validates C++23 static semantics, struct layouts, templates, and constexpr values.
 */
class Sema {
public:
    /**
     * @brief Construct a semantic analyzer for a target configuration.
     * @param target Target ABI and mode configuration.
     * @param diagnostics Diagnostic engine for semantic errors.
     */
    Sema(const TargetInfo& target, DiagnosticsEngine& diagnostics);

    /**
     * @brief Analyze all declarations, templates, assertions, and functions in a translation unit.
     * @param tu Mutable translation unit whose nodes receive resolved types and layouts.
     * @return True when semantic analysis succeeds without errors.
     */
    bool analyze(TranslationUnit* tu);

private:
    /**
     * @brief Recorded signature for a declared free or member function.
     */
    struct FunctionSignature {
        Type returnType; ///< Declared return type.
        std::vector<Type> paramTypes; ///< Ordered parameter types.
        LinkageKind linkage; ///< Function linkage specification.
        bool hasBody; ///< True when a definition exists.
        bool isConstexpr; ///< True if declared constexpr.
        bool isMemberMethod; ///< True if bound to a struct instance.
        std::string ownerStruct; ///< Owning struct qualified name.
        FunctionDecl* decl { nullptr }; ///< Underlying FunctionDecl pointer.
    };

    /**
     * @brief Resolve type aliases, enums, structs, and template instantiations on a Type.
     * @param type Input Type descriptor.
     * @param scopeNamespaces Active enclosing namespaces for unqualified lookup.
     * @return Fully resolved Type descriptor.
     */
    Type resolveType(Type type, const std::vector<std::string>& scopeNamespaces);

    /**
     * @brief Instantiate a struct template if needed and return its canonical qualified name.
     * @param tmplName Base template name.
     * @param rawArgs Unresolved template arguments.
     * @param scopeNamespaces Active enclosing namespaces.
     * @return Canonical instantiated struct qualified name, or empty on failure.
     */
    std::string instantiateStructTemplate(
        const std::string& tmplName,
        const std::vector<Type>& rawArgs,
        const std::vector<std::string>& scopeNamespaces);

    /**
     * @brief Instantiate a function template and register it in active TranslationUnit.
     * @param tmplName Base function template name.
     * @param rawArgs Explicit or deduced template arguments.
     * @param scopeNamespaces Active enclosing namespaces.
     * @return Canonical instantiated function qualified name, or empty on failure.
     */
    std::string instantiateFunctionTemplate(
        const std::string& tmplName,
        const std::vector<Type>& rawArgs,
        const std::vector<std::string>& scopeNamespaces);

    /**
     * @brief Compute SysV AMD64 ABI field offsets, size, and alignment for a StructDecl.
     * @param sd Mutable StructDecl to lay out.
     * @return True when layout succeeds.
     */
    bool layoutStruct(StructDecl* sd);

    /**
     * @brief Lay out single-inheritance vtable slots, override checks, and abstract state.
     * @param sd Mutable StructDecl to check and populate.
     * @return True when inheritance and vtable rules pass.
     */
    bool layoutPolymorphicClass(StructDecl* sd);

    /**
     * @brief Verify non-dependent names inside a template definition before instantiation.
     * @param tmpl Template declaration to check under two-phase rules.
     * @return True when all non-dependent names resolve cleanly.
     */
    bool checkTemplateDefinitionPhase1(TemplateDecl* tmpl);

    /**
     * @brief Check if a substituted constraint expression evaluates to true.
     * @param constraint Constraint expression AST node.
     * @param typeBindings Active template type parameter bindings.
     * @param valBindings Active template value parameter bindings.
     * @return True when constraint holds.
     */
    bool satisfiesConstraint(
        const Expr* constraint,
        const std::unordered_map<std::string, Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings);

    /**
     * @brief Test if constraint lhs logically subsumes constraint rhs after normalization.
     * @param lhs Left candidate requires clause.
     * @param rhs Right candidate requires clause.
     * @return True when lhs subsumes rhs per ISO C++23 §13.7.7.3.
     */
    bool subsumesConstraint(const Expr* lhs, const Expr* rhs) const;

    /**
     * @brief Instantiate a member template (such as deducing this) for a receiver struct type.
     * @param td Member function template declaration.
     * @param explicitArgs Optional explicit template arguments.
     * @param receiverStruct Qualified name of the receiver struct type.
     * @param isConstReceiver True when receiver expression is const-qualified.
     * @return Canonical instantiated function symbol name, or empty on failure.
     */
    std::string instantiateMemberTemplate(
        TemplateDecl* td,
        const std::vector<Type>& explicitArgs,
        const std::string& receiverStruct,
        bool isConstReceiver);

    /**
     * @brief Check if derivedStruct inherits publicly from baseStruct.
     * @param derivedStruct Qualified name of derived struct.
     * @param baseStruct Qualified name of candidate base struct.
     * @return True when derivedStruct equals or derives from baseStruct.
     */
    bool isDerivedFrom(const std::string& derivedStruct, const std::string& baseStruct) const;

    /**
     * @brief Compute byte size and alignment of any resolved Type under LP64.
     * @param type Resolved Type descriptor.
     * @return Pair of {sizeBytes, alignBytes}.
     */
    std::pair<uint64_t, uint64_t> typeSizeAndAlign(const Type& type) const;

    /**
     * @brief Evaluate an integral or boolean constant expression at compile time.
     * @param expr Expression AST node.
     * @param outValue Evaluated signed 64-bit value.
     * @param env Optional parameter bindings for constexpr function evaluation.
     * @return True if expr is a valid compile-time constant expression.
     */
    bool evalConstExpr(
        Expr* expr,
        int64_t& outValue,
        const std::unordered_map<std::string, int64_t>* env = nullptr);

    /**
     * @brief Analyze one function definition body.
     * @param func Function declaration to analyze.
     * @return True when function semantics pass.
     */
    bool analyzeFunction(FunctionDecl* func);

    /**
     * @brief Analyze one statement in the active lexical scope stack.
     * @param stmt Statement node.
     * @param expectedReturn Return type of the enclosing function.
     * @param outAlwaysReturns Set to true when all paths return.
     * @return True when statement semantics pass.
     */
    bool analyzeStmt(Stmt* stmt, const Type& expectedReturn, bool& outAlwaysReturns);

    /**
     * @brief Analyze and type-check an expression node.
     * @param expr Expression node.
     * @return True when expression semantics pass.
     */
    bool analyzeExpr(Expr* expr);

    /**
     * @brief Look up a local variable, parameter, or global in active scopes.
     * @param name Identifier to find.
     * @param outType Output parameter receiving the variable type.
     * @return True if found in an active scope or global table.
     */
    bool lookupVar(const std::string& name, Type& outType) const;

    /**
     * @brief Look up a constant integer value (enum, static constexpr, or global constexpr).
     * @param qualifiedName Candidate qualified or unqualified constant name.
     * @param outValue Output constant value.
     * @return True if found.
     */
    bool lookupConstant(const std::string& qualifiedName, int64_t& outValue) const;

    const TargetInfo& target_; ///< Target configuration.
    DiagnosticsEngine& diagnostics_; ///< Diagnostic output engine.
    TranslationUnit* tu_ { nullptr }; ///< Active translation unit for instantiations.
    std::unordered_map<std::string, FunctionSignature> functions_; ///< Function symbol table.
    std::unordered_map<std::string, Type> globals_; ///< Global variable types.
    std::unordered_map<std::string, int64_t> constants_; ///< Constexpr & enum integer values.
    std::unordered_map<std::string, Type> aliases_; ///< Type alias definitions.
    std::unordered_map<std::string, StructDecl*> structs_; ///< Struct definitions by qualified name.
    std::unordered_map<std::string, EnumDecl*> enums_; ///< Enum definitions by qualified name.
    std::unordered_map<std::string, ConceptDecl*> concepts_; ///< Concept definitions by qualified name.
    std::vector<TemplateDecl*> templates_; ///< Registered template declarations.
    std::vector<std::unordered_map<std::string, Type>> scopes_; ///< Lexical variable scopes.
    std::vector<std::string> activeNamespaces_; ///< Enclosing namespaces of current function.
    std::string activeStruct_; ///< Enclosing struct qualified name inside a member method.
    int loopDepth_ { 0 }; ///< Current loop nesting depth for break/continue validation.
    bool inConstEvalContext_ { false }; ///< True inside consteval or if-consteval blocks.
    std::unordered_map<const StructDecl*, bool> laidOutStructs_; ///< Struct layout completion cache.
};

} // namespace compiler
