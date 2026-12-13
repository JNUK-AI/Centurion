/**
 * @file AST.hpp
 * @brief Abstract Syntax Tree nodes and ownership arena.
 */
#pragma once

#include "compiler/diag/SourceManager.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace compiler {

/**
 * @brief Built-in scalar types in the Phase 0 C++23 subset.
 */
enum class TypeKind {
    Void, ///< Void type.
    Bool, ///< Boolean type.
    Int32, ///< Signed 32-bit int type (LP64).
    Int64 ///< Signed 64-bit long type (LP64).
};

/**
 * @brief Function linkage specification.
 */
enum class LinkageKind {
    CPlusPlus, ///< Standard C++ linkage with Itanium mangling.
    ExternC ///< C linkage without name mangling.
};

/**
 * @brief Unary expression operators.
 */
enum class UnaryOp {
    Negate, ///< Arithmetic negation '-'.
    BitNot, ///< Bitwise complement '~'.
    LogicalNot ///< Logical negation '!'.
};

/**
 * @brief Binary expression operators.
 */
enum class BinaryOp {
    Add, ///< Addition '+'.
    Sub, ///< Subtraction '-'.
    Mul, ///< Multiplication '*'.
    Div, ///< Signed division '/'.
    Mod, ///< Signed remainder '%'.
    BitAnd, ///< Bitwise AND '&'.
    BitOr, ///< Bitwise OR '|'.
    BitXor, ///< Bitwise XOR '^'.
    Shl, ///< Left shift '<<'.
    Shr, ///< Arithmetic right shift '>>'.
    Eq, ///< Equality '=='.
    Ne, ///< Inequality '!='.
    Lt, ///< Signed less than '<'.
    Le, ///< Signed less or equal '<='.
    Gt, ///< Signed greater than '>'.
    Ge, ///< Signed greater or equal '>='.
    Assign ///< Variable assignment '='.
};

/**
 * @brief Base class for all AST nodes managed by ASTContext.
 */
struct ASTNode {
    SourceLocation location; ///< Source start location of the construct.

    /**
     * @brief Virtual destructor for polymorphic arena cleanup.
     */
    virtual ~ASTNode() = default;
};

/**
 * @brief Base class for AST expression nodes.
 */
struct Expr : ASTNode {
    TypeKind inferredType { TypeKind::Int32 }; ///< Semantic type assigned by Sema.
};

/**
 * @brief Base class for AST statement nodes.
 */
struct Stmt : ASTNode {
};

/**
 * @brief Integer constant literal expression.
 */
struct IntLiteralExpr : Expr {
    int64_t value { 0 }; ///< Parsed signed 64-bit integer value.
    bool is64Bit { false }; ///< True if literal requires 64-bit signed long.
};

/**
 * @brief Boolean literal expression (true or false).
 */
struct BoolLiteralExpr : Expr {
    bool value { false }; ///< Boolean literal value.
};

/**
 * @brief Reference to a local variable, parameter, or function name.
 */
struct DeclRefExpr : Expr {
    std::string name; ///< Referenced identifier text.
};

/**
 * @brief Unary operator expression.
 */
struct UnaryExpr : Expr {
    UnaryOp op { UnaryOp::Negate }; ///< Unary operator kind.
    Expr* operand { nullptr }; ///< Non-owning pointer to operand expression.
};

/**
 * @brief Binary operator or assignment expression.
 */
struct BinaryExpr : Expr {
    BinaryOp op { BinaryOp::Add }; ///< Binary operator kind.
    Expr* lhs { nullptr }; ///< Left-hand side expression.
    Expr* rhs { nullptr }; ///< Right-hand side expression.
};

/**
 * @brief Direct function call expression.
 */
struct CallExpr : Expr {
    std::string callee; ///< Target function identifier.
    std::vector<Expr*> args; ///< Argument expression list.
};

/**
 * @brief Local variable declaration statement.
 */
struct VarDeclStmt : Stmt {
    TypeKind type { TypeKind::Int32 }; ///< Declared variable type.
    std::string name; ///< Variable identifier.
    Expr* initializer { nullptr }; ///< Optional initializer expression.
};

/**
 * @brief Function return statement.
 */
struct ReturnStmt : Stmt {
    Expr* value { nullptr }; ///< Return value expression, or nullptr for void.
};

/**
 * @brief Expression evaluated as a statement.
 */
struct ExprStmt : Stmt {
    Expr* expr { nullptr }; ///< Inner expression.
};

/**
 * @brief Conditional branch statement with optional else branch.
 */
struct IfStmt : Stmt {
    Expr* condition { nullptr }; ///< Branch predicate expression.
    Stmt* thenBranch { nullptr }; ///< Executed statement when condition is true.
    Stmt* elseBranch { nullptr }; ///< Optional else branch statement.
};

/**
 * @brief Block statement containing ordered child statements.
 */
struct CompoundStmt : Stmt {
    std::vector<Stmt*> statements; ///< Statements inside this lexical block.
};

/**
 * @brief Function parameter descriptor.
 */
struct ParamDecl {
    TypeKind type { TypeKind::Int32 }; ///< Parameter type.
    std::string name; ///< Parameter identifier.
    SourceLocation location; ///< Source position of parameter declaration.
};

/**
 * @brief Top-level C++23 function declaration or definition.
 */
struct FunctionDecl : ASTNode {
    std::string name; ///< Unmangled C++ function identifier.
    TypeKind returnType { TypeKind::Int32 }; ///< Function return type.
    LinkageKind linkage { LinkageKind::CPlusPlus }; ///< Linkage specification.
    std::vector<ParamDecl> params; ///< Ordered parameter list.
    CompoundStmt* body { nullptr }; ///< Function body, or nullptr if forward decl.
    bool isDeclarationOnly { false }; ///< True for prototype without body.
};

/**
 * @brief Root AST node representing one translation unit.
 */
struct TranslationUnit : ASTNode {
    std::vector<FunctionDecl*> functions; ///< Top-level functions in source order.
};

/**
 * @brief Arena allocator owning all ASTNode objects for a compilation.
 */
class ASTContext {
public:
    /**
     * @brief Allocate and construct an AST node inside the context arena.
     * @tparam T Concrete ASTNode subclass to construct.
     * @tparam Args Constructor argument types.
     * @param args Constructor arguments forwarded to T.
     * @return Non-owning raw pointer valid for the lifetime of ASTContext.
     */
    template <typename T, typename... Args>
    T* create(Args&&... args)
    {
        auto node = std::make_unique<T>(std::forward<Args>(args)...);
        T* raw = node.get();
        nodes_.push_back(std::move(node));
        return raw;
    }

    /**
     * @brief Return the total number of AST nodes allocated in this context.
     * @return Count of owned AST nodes.
     */
    size_t nodeCount() const;

private:
    std::vector<std::unique_ptr<ASTNode>> nodes_; ///< Owned AST node storage.
};

} // namespace compiler
