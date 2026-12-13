/**
 * @file HIR.hpp
 * @brief High-level Intermediate Representation with resolved ABI symbols and types.
 */
#pragma once

#include "compiler/hir/ABIInfo.hpp"
#include "compiler/parse/AST.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace compiler {

/**
 * @brief Base class for High-level IR expressions.
 */
struct HIRExpr {
    TypeKind type { TypeKind::Int32 }; ///< Resolved scalar type.

    /**
     * @brief Virtual destructor for polymorphic HIR expression storage.
     */
    virtual ~HIRExpr() = default;
};

/**
 * @brief Integer constant literal in HIR.
 */
struct HIRIntConst : HIRExpr {
    int64_t value { 0 }; ///< Signed integer constant value.
};

/**
 * @brief Boolean constant literal in HIR.
 */
struct HIRBoolConst : HIRExpr {
    bool value { false }; ///< Boolean value.
};

/**
 * @brief Reference to a local variable slot in HIR.
 */
struct HIRLocalRef : HIRExpr {
    uint32_t localIndex { 0 }; ///< Zero-based local slot index.
};

/**
 * @brief Unary operation expression in HIR.
 */
struct HIRUnaryExpr : HIRExpr {
    UnaryOp op { UnaryOp::Negate }; ///< Unary operator.
    std::unique_ptr<HIRExpr> operand; ///< Owned operand expression.
};

/**
 * @brief Binary operation expression in HIR.
 */
struct HIRBinaryExpr : HIRExpr {
    BinaryOp op { BinaryOp::Add }; ///< Binary operator.
    std::unique_ptr<HIRExpr> lhs; ///< Owned left-hand side expression.
    std::unique_ptr<HIRExpr> rhs; ///< Owned right-hand side expression.
};

/**
 * @brief Local variable assignment expression in HIR.
 */
struct HIRAssignExpr : HIRExpr {
    uint32_t localIndex { 0 }; ///< Destination local slot index.
    std::unique_ptr<HIRExpr> value; ///< Assigned value expression.
};

/**
 * @brief Direct function call using resolved mangled ELF symbol name.
 */
struct HIRCallExpr : HIRExpr {
    std::string calleeSymbol; ///< Resolved ELF symbol name.
    std::vector<std::unique_ptr<HIRExpr>> args; ///< Ordered call argument expressions.
};

/**
 * @brief Base class for High-level IR statements.
 */
struct HIRStmt {
    /**
     * @brief Virtual destructor for polymorphic HIR statement storage.
     */
    virtual ~HIRStmt() = default;
};

/**
 * @brief Local variable declaration with optional initializer in HIR.
 */
struct HIRVarDeclStmt : HIRStmt {
    uint32_t localIndex { 0 }; ///< Assigned local variable index.
    TypeKind type { TypeKind::Int32 }; ///< Local variable type.
    std::unique_ptr<HIRExpr> initializer; ///< Optional initializer expression.
};

/**
 * @brief Return statement in HIR.
 */
struct HIRReturnStmt : HIRStmt {
    std::unique_ptr<HIRExpr> value; ///< Optional return expression.
};

/**
 * @brief Expression statement in HIR.
 */
struct HIRExprStmt : HIRStmt {
    std::unique_ptr<HIRExpr> expr; ///< Inner HIR expression.
};

/**
 * @brief Conditional branch statement in HIR.
 */
struct HIRIfStmt : HIRStmt {
    std::unique_ptr<HIRExpr> condition; ///< Predicate expression.
    std::vector<std::unique_ptr<HIRStmt>> thenStmts; ///< Statements in then branch.
    std::vector<std::unique_ptr<HIRStmt>> elseStmts; ///< Statements in else branch.
};

/**
 * @brief Nested block statement in HIR.
 */
struct HIRBlockStmt : HIRStmt {
    std::vector<std::unique_ptr<HIRStmt>> stmts; ///< Ordered child statements.
};

/**
 * @brief Lowered function definition or external declaration in HIR.
 */
struct HIRFunction {
    std::string sourceName; ///< Original C++ source name.
    std::string symbolName; ///< Mangled or extern "C" ELF symbol name.
    TypeKind returnType { TypeKind::Int32 }; ///< Function return type.
    std::vector<TypeKind> paramTypes; ///< Ordered parameter types.
    std::vector<TypeKind> localTypes; ///< Parameter and local variable types by slot.
    bool hasBody { false }; ///< True when function body exists.
    std::vector<std::unique_ptr<HIRStmt>> body; ///< Top-level body statements.
};

/**
 * @brief Complete lowered HIR translation unit.
 */
struct HIRModule {
    std::vector<HIRFunction> functions; ///< Lowered functions in module order.
    std::unordered_map<std::string, std::string> mangledSymbols; ///< Source-to-ELF symbol map.
};

/**
 * @brief Lowers a semantically checked AST into HIR with ABI symbols.
 */
class HIRLowerer {
public:
    /**
     * @brief Lower a TranslationUnit into an HIRModule.
     * @param tu Analyzed AST translation unit.
     * @param abi ABI calculator for Itanium mangling and layout.
     * @return Lowered HIRModule.
     */
    static HIRModule lower(const TranslationUnit& tu, const ABIInfo& abi);
};

} // namespace compiler
