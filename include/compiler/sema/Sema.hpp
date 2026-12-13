/**
 * @file Sema.hpp
 * @brief Semantic analyzer for type checking, scope lookup, and control flow.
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
 * @brief Validates C++23 static semantics and resolves expression types.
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
     * @brief Analyze all declarations and statements in a translation unit.
     * @param tu Mutable translation unit whose expressions receive inferred types.
     * @return True when semantic analysis succeeds without errors.
     */
    bool analyze(TranslationUnit* tu);

private:
    /**
     * @brief Recorded signature for a declared function.
     */
    struct FunctionSignature {
        TypeKind returnType; ///< Declared return type.
        std::vector<TypeKind> paramTypes; ///< Ordered parameter types.
        LinkageKind linkage; ///< Function linkage specification.
        bool hasBody; ///< True when a definition exists.
    };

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
    bool analyzeStmt(Stmt* stmt, TypeKind expectedReturn, bool& outAlwaysReturns);

    /**
     * @brief Analyze and type-check an expression node.
     * @param expr Expression node.
     * @return True when expression semantics pass.
     */
    bool analyzeExpr(Expr* expr);

    /**
     * @brief Look up a local variable or parameter in the scope stack.
     * @param name Identifier to find.
     * @param outType Output parameter receiving the variable type.
     * @return True if found in an active scope.
     */
    bool lookupVar(const std::string& name, TypeKind& outType) const;

    const TargetInfo& target_; ///< Target configuration.
    DiagnosticsEngine& diagnostics_; ///< Diagnostic output engine.
    std::unordered_map<std::string, FunctionSignature> functions_; ///< Function symbol table.
    std::vector<std::unordered_map<std::string, TypeKind>> scopes_; ///< Lexical variable scopes.
};

} // namespace compiler
