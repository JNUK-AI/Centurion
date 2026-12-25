/**
 * @file AST.hpp
 * @brief Abstract Syntax Tree nodes and ownership arena for C++23.
 */
#pragma once

#include "compiler/diag/SourceManager.hpp"
#include "compiler/parse/Type.hpp"
#include "compiler/parse/TypeSystem.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace compiler::parse {

struct FunctionDecl;

/**
 * @brief Function linkage specification.
 * @satisfies REQ-CPP23-7-01-L01
 */
enum class LinkageKind {
    CPlusPlus, ///< Standard C++ linkage with Itanium mangling.
    ExternC ///< C linkage without name mangling.
};

/**
 * @brief Unary expression operators.
 * @satisfies REQ-CPP23-7-01-L01
 */
enum class UnaryOp {
    Plus, ///< Unary promotion '+'.
    Negate, ///< Arithmetic negation '-'.
    BitNot, ///< Bitwise complement '~'.
    LogicalNot, ///< Logical negation '!'.
    AddressOf, ///< Address-of operator '&'.
    Deref ///< Pointer dereference '*'.
};

/**
 * @brief Binary expression and compound assignment operators.
 * @satisfies REQ-CPP23-7-01-L01
 */
enum class BinaryOp {
    Add, ///< Addition '+'.
    Sub, ///< Subtraction '-'.
    Mul, ///< Multiplication '*'.
    Div, ///< Division '/'.
    Mod, ///< Remainder '%'.
    BitAnd, ///< Bitwise AND '&'.
    BitOr, ///< Bitwise OR '|'.
    BitXor, ///< Bitwise XOR '^'.
    Shl, ///< Left shift '<<'.
    Shr, ///< Right shift '>>'.
    Eq, ///< Equality '=='.
    Ne, ///< Inequality '!='.
    Lt, ///< Less than '<'.
    Le, ///< Less or equal '<='.
    Gt, ///< Greater than '>'.
    Ge, ///< Greater or equal '>='.
    Spaceship, ///< Three-way comparison '<=>'.
    DotStar, ///< Object pointer-to-member access '.*'.
    ArrowStar, ///< Pointer-to-member access '->*'.
    LogicalAnd, ///< Short-circuit logical AND '&&'.
    LogicalOr, ///< Short-circuit logical OR '||'.
    Comma, ///< Comma sequence operator ','.
    Assign, ///< Direct assignment '='.
    CompoundAdd, ///< Compound '+='.
    CompoundSub, ///< Compound '-='.
    CompoundMul, ///< Compound '*='.
    CompoundDiv, ///< Compound '/='.
    CompoundMod, ///< Compound '%='.
    CompoundBitAnd, ///< Compound '&='.
    CompoundBitOr, ///< Compound '|='.
    CompoundBitXor, ///< Compound '^='.
    CompoundShl, ///< Compound '<<='.
    CompoundShr ///< Compound '>>='.
};

/**
 * @brief Member and base-class access control specifier.
 * @satisfies REQ-CPP23-7-01-L01
 */
enum class AccessSpecifier {
    Public, ///< Accessible from any scope.
    Protected, ///< Accessible from class and derived classes.
    Private ///< Accessible only within declaring class and friends.
};

/**
 * @brief Single base-class specifier in a struct or class declaration.
 * @satisfies REQ-CPP23-7-01-L01
 */
struct BaseClassSpec {
    std::string baseName; ///< Qualified base class name.
    Type baseType; ///< Full base class type descriptor including template arguments.
    AccessSpecifier access { AccessSpecifier::Public }; ///< Base access specifier.
    bool isVirtual { false }; ///< True when base is inherited virtually.
    bool isPackExpansion { false }; ///< True when base specifier ends with ellipsis.
};

/**
 * @brief Explicit type cast syntactic forms.
 * @satisfies REQ-CPP23-7-01-L01
 * @satisfies REQ-CPP23-6.9.3.2-01-L01
 */
enum class CastKind {
    Static, ///< static_cast<T>(expr).
    Reinterpret, ///< reinterpret_cast<T>(expr).
    Const, ///< const_cast<T>(expr).
    CStyle, ///< C-style cast (T)expr.
    BitCast ///< __builtin_bit_cast(T, expr).
};

/**
 * @brief Base class for all AST nodes managed by ASTContext.
 * @satisfies REQ-CPP23-7-01-L01
 */
struct ASTNode {
    compiler::diag::SourceLocation location; ///< Source start location of the construct.

    /**
     * @brief Virtual destructor for polymorphic arena cleanup.
     * @satisfies REQ-CPP23-7-01-L02
     */
    virtual ~ASTNode() = default;

    /** @brief Default constructor. @satisfies REQ-CPP23-7-01-L03 */
    ASTNode() = default;
    /** @brief Defaulted copy constructor. @satisfies REQ-CPP23-7-01-L03 */
    ASTNode(const ASTNode&) = default;
    /** @brief Defaulted copy assignment operator. @return Reference to this node. @satisfies REQ-CPP23-7-01-L03 */
    ASTNode& operator=(const ASTNode&) = default;
    /** @brief Defaulted move constructor. @satisfies REQ-CPP23-7-01-L02 */
    ASTNode(ASTNode&&) noexcept = default;
    /** @brief Defaulted move assignment operator. @return Reference to this node. @satisfies REQ-CPP23-7-01-L02 */
    ASTNode& operator=(ASTNode&&) noexcept = default;
};

/**
 * @brief Base class for AST expression nodes.
 * @satisfies REQ-CPP23-7-01-L02
 */
struct Expr : ASTNode {
    TypeKind inferredType { TypeKind::Int32 }; ///< Legacy Phase 0 scalar type tag.
    Type richType { Type::fromTypeKind(TypeKind::Int32) }; ///< Full C++23 semantic type.
    bool isLValue { false }; ///< True if expression designates an addressable object.
    bool hasConstValue { false }; ///< True when Sema evaluated a compile-time constant.
    int64_t constValue { 0 }; ///< Compile-time constant value when hasConstValue is true.
};

/**
 * @brief Base class for AST statement nodes.
 * @satisfies REQ-CPP23-7-01-L02
 */
struct Stmt : ASTNode { };

/**
 * @brief Integer constant literal expression.
 * @satisfies REQ-CPP23-7-01-L02
 */
struct IntLiteralExpr : Expr {
    int64_t value { 0 }; ///< Parsed 64-bit integer payload.
    bool is64Bit { false }; ///< True if literal requires 64-bit integer width.
    bool isUnsigned { false }; ///< True if literal had unsigned suffix.
    bool isLongLong { false }; ///< True if literal had ll or LL suffix.
};

/**
 * @brief IEEE-754 floating-point constant literal expression.
 * @satisfies REQ-CPP23-7-01-L02
 */
struct FloatLiteralExpr : Expr {
    double value { 0.0 }; ///< Parsed floating-point literal value.
    bool isFloat32 { false }; ///< True for 32-bit float suffix f/F.
};

/**
 * @brief Boolean literal expression (true or false).
 * @satisfies REQ-CPP23-7-01-L02
 */
struct BoolLiteralExpr : Expr {
    bool value { false }; ///< Boolean literal value.
};

/**
 * @brief Null pointer literal expression (nullptr).
 * @satisfies REQ-CPP23-7-01-L02
 */
struct NullLiteralExpr : Expr { };

/**
 * @brief String literal expression stored in .rodata.
 * @satisfies REQ-CPP23-7-01-L03
 */
struct StringLiteralExpr : Expr {
    std::string value; ///< Decoded UTF-8/ASCII string bytes.
    uint8_t encodingKind { 0 }; ///< String prefix encoding (0=char, 1=u8, 2=u, 3=U, 4=L).
};

/**
 * @brief Reference to a local variable, parameter, field, or global symbol.
 * @satisfies REQ-CPP23-7-01-L03
 */
struct DeclRefExpr : Expr {
    std::string name; ///< Referenced identifier text.
    std::string resolvedGlobalName; ///< Resolved qualified global or static member name when set.
    FunctionDecl* resolvedFuncDecl { nullptr }; ///< Selected overload for function address selection.
};

/**
 * @brief Qualified reference expression such as std::uint64_t or std::is_same<A, B>::value.
 * @satisfies REQ-CPP23-7-01-L03
 */
struct QualifiedRefExpr : Expr {
    std::vector<std::string> scopes; ///< Scope components before final identifier.
    std::vector<std::vector<Type>> scopeTemplateArgs; ///< Optional template arguments per scope segment.
    std::vector<bool> scopeHasTemplateArgs; ///< Flags marking explicit template angle brackets per scope.
    std::string name; ///< Final identifier name.
    std::vector<Type> templateArgs; ///< Optional template arguments on final identifier.
    bool hasTemplateArgs { false }; ///< True when terminal name has explicit template angle brackets.
    bool isGlobalQualified { false }; ///< True when identifier has leading global scope qualifier ::.
    std::string resolvedQualifiedName; ///< Resolved canonical symbol or constant name.
    bool isConceptId { false }; ///< True when expression evaluates a concept specialisation.
    bool conceptValue { false }; ///< Evaluated boolean result of a concept-id expression.
    FunctionDecl* resolvedFuncDecl { nullptr }; ///< Selected overload for function address selection.
    Expr* scopeDecltypeExpr { nullptr }; ///< Optional leading decltype expression scope qualifier.
};

/**
 * @brief Implicit or explicit this pointer inside a struct member function.
 * @satisfies REQ-CPP23-7-01-L03
 */
struct ThisExpr : Expr { };

struct FunctionDecl;

/**
 * @brief Unary operator expression.
 * @satisfies REQ-CPP23-7-01-L03
 */
struct UnaryExpr : Expr {
    UnaryOp op { UnaryOp::Negate }; ///< Unary operator kind.
    Expr* operand { nullptr }; ///< Non-owning pointer to operand expression.
    FunctionDecl* resolvedDecl { nullptr }; ///< Optional resolved overloaded operator function.
};

/**
 * @brief Increment or decrement expression (++x, x++, --x, x--).
 * @satisfies REQ-CPP23-7-01-L03
 */
struct IncDecExpr : Expr {
    bool isIncrement { true }; ///< True for ++, false for --.
    bool isPrefix { true }; ///< True for prefix form, false for postfix.
    Expr* operand { nullptr }; ///< Target lvalue expression.
    FunctionDecl* resolvedDecl { nullptr }; ///< Optional resolved overloaded operator function.
};

/**
 * @brief Binary operator or assignment expression.
 * @satisfies REQ-CPP23-7-01-L03
 */
struct BinaryExpr : Expr {
    BinaryOp op { BinaryOp::Add }; ///< Binary operator kind.
    Expr* lhs { nullptr }; ///< Left-hand side expression.
    Expr* rhs { nullptr }; ///< Right-hand side expression.
    FunctionDecl* resolvedDecl { nullptr }; ///< Optional resolved overloaded operator function.
    bool isRewrittenReversed { false }; ///< True when C++20/23 candidate reverses comparison operands.
    bool isRewrittenNegated { false }; ///< True when inequality negates an operator== candidate.
    bool usesSynthesizedCompare { false }; ///< True when relational operator synthesizes from operator<=>.
    BinaryOp synthesizedCompareOp { BinaryOp::Eq }; ///< Comparison operator applied against zero after operator<=>.
    FunctionDecl* synthesizedRelDecl { nullptr }; ///< Optional ordering-type relational operator resolved against zero.
};

} // namespace compiler::parse

// clang-format off
#include "compiler/parse/ASTExpr.hpp"
#include "compiler/parse/ASTStmt.hpp"
#include "compiler/parse/ASTDecl.hpp"
// clang-format on
