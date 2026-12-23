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

namespace compiler {

struct FunctionDecl;

/**
 * @brief Function linkage specification.
 * @satisfies REQ-CPP23-7-01
 */
enum class LinkageKind {
    CPlusPlus, ///< Standard C++ linkage with Itanium mangling.
    ExternC ///< C linkage without name mangling.
};

/**
 * @brief Unary expression operators.
 * @satisfies REQ-CPP23-7-01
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
 * @satisfies REQ-CPP23-7-01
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
 * @satisfies REQ-CPP23-7-01
 */
enum class AccessSpecifier {
    Public, ///< Accessible from any scope.
    Protected, ///< Accessible from class and derived classes.
    Private ///< Accessible only within declaring class and friends.
};

/**
 * @brief Single base-class specifier in a struct or class declaration.
 * @satisfies REQ-CPP23-7-01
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
 * @satisfies REQ-CPP23-7-01
 * @satisfies REQ-CPP23-6.9.3.2-01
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
 * @satisfies REQ-CPP23-7-01
 */
struct ASTNode {
    SourceLocation location; ///< Source start location of the construct.

    /**
     * @brief Virtual destructor for polymorphic arena cleanup.
     * @satisfies REQ-CPP23-7-01
     */
    virtual ~ASTNode() = default;
};

/**
 * @brief Base class for AST expression nodes.
 * @satisfies REQ-CPP23-7-01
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
 * @satisfies REQ-CPP23-7-01
 */
struct Stmt : ASTNode {
};

/**
 * @brief Integer constant literal expression.
 * @satisfies REQ-CPP23-7-01
 */
struct IntLiteralExpr : Expr {
    int64_t value { 0 }; ///< Parsed 64-bit integer payload.
    bool is64Bit { false }; ///< True if literal requires 64-bit integer width.
    bool isUnsigned { false }; ///< True if literal had unsigned suffix.
    bool isLongLong { false }; ///< True if literal had ll or LL suffix.
};

/**
 * @brief IEEE-754 floating-point constant literal expression.
 * @satisfies REQ-CPP23-7-01
 */
struct FloatLiteralExpr : Expr {
    double value { 0.0 }; ///< Parsed floating-point literal value.
    bool isFloat32 { false }; ///< True for 32-bit float suffix f/F.
};

/**
 * @brief Boolean literal expression (true or false).
 * @satisfies REQ-CPP23-7-01
 */
struct BoolLiteralExpr : Expr {
    bool value { false }; ///< Boolean literal value.
};

/**
 * @brief Null pointer literal expression (nullptr).
 * @satisfies REQ-CPP23-7-01
 */
struct NullLiteralExpr : Expr {
};

/**
 * @brief String literal expression stored in .rodata.
 * @satisfies REQ-CPP23-7-01
 */
struct StringLiteralExpr : Expr {
    std::string value; ///< Decoded UTF-8/ASCII string bytes.
    uint8_t encodingKind { 0 }; ///< String prefix encoding (0=char, 1=u8, 2=u, 3=U, 4=L).
};

/**
 * @brief Reference to a local variable, parameter, field, or global symbol.
 * @satisfies REQ-CPP23-7-01
 */
struct DeclRefExpr : Expr {
    std::string name; ///< Referenced identifier text.
    std::string resolvedGlobalName; ///< Resolved qualified global or static member name when set.
    FunctionDecl* resolvedFuncDecl { nullptr }; ///< Selected overload for function address selection.
};

/**
 * @brief Qualified reference expression such as std::uint64_t or std::is_same<A, B>::value.
 * @satisfies REQ-CPP23-7-01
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
    bool isConceptId { false }; ///< True when expression evaluates a concept specialization.
    bool conceptValue { false }; ///< Evaluated boolean result of a concept-id expression.
    FunctionDecl* resolvedFuncDecl { nullptr }; ///< Selected overload for function address selection.
    Expr* scopeDecltypeExpr { nullptr }; ///< Optional leading decltype expression scope qualifier.
};

/**
 * @brief Implicit or explicit this pointer inside a struct member function.
 * @satisfies REQ-CPP23-7-01
 */
struct ThisExpr : Expr {
};

struct FunctionDecl;

/**
 * @brief Unary operator expression.
 * @satisfies REQ-CPP23-7-01
 */
struct UnaryExpr : Expr {
    UnaryOp op { UnaryOp::Negate }; ///< Unary operator kind.
    Expr* operand { nullptr }; ///< Non-owning pointer to operand expression.
    FunctionDecl* resolvedDecl { nullptr }; ///< Resolved overloaded operator function, if any.
};

/**
 * @brief Increment or decrement expression (++x, x++, --x, x--).
 * @satisfies REQ-CPP23-7-01
 */
struct IncDecExpr : Expr {
    bool isIncrement { true }; ///< True for ++, false for --.
    bool isPrefix { true }; ///< True for prefix form, false for postfix.
    Expr* operand { nullptr }; ///< Target lvalue expression.
    FunctionDecl* resolvedDecl { nullptr }; ///< Resolved overloaded operator function, if any.
};

/**
 * @brief Binary operator or assignment expression.
 * @satisfies REQ-CPP23-7-01
 */
struct BinaryExpr : Expr {
    BinaryOp op { BinaryOp::Add }; ///< Binary operator kind.
    Expr* lhs { nullptr }; ///< Left-hand side expression.
    Expr* rhs { nullptr }; ///< Right-hand side expression.
    FunctionDecl* resolvedDecl { nullptr }; ///< Resolved overloaded operator function, if any.
    bool isRewrittenReversed { false }; ///< True when C++20/23 candidate reverses comparison operands.
    bool isRewrittenNegated { false }; ///< True when inequality negates an operator== candidate.
    bool usesSynthesizedCompare { false }; ///< True when relational operator synthesizes from operator<=>.
    BinaryOp synthesizedCompareOp { BinaryOp::Eq }; ///< Comparison operator applied against zero after operator<=>.
    FunctionDecl* synthesizedRelDecl { nullptr }; ///< Optional ordering-type relational operator resolved against zero.
};

/**
 * @brief Conditional ternary expression (cond ? thenExpr : elseExpr).
 * @satisfies REQ-CPP23-7-01
 */
struct TernaryExpr : Expr {
    Expr* condition { nullptr }; ///< Predicate expression.
    Expr* thenExpr { nullptr }; ///< Value when condition is true.
    Expr* elseExpr { nullptr }; ///< Value when condition is false.
};

/**
 * @brief Explicit type conversion expression.
 * @satisfies REQ-CPP23-7-01
 */
struct CastExpr : Expr {
    CastKind kind { CastKind::Static }; ///< Syntactic cast flavor.
    Type targetType; ///< Requested destination type.
    Expr* expr { nullptr }; ///< Source expression being converted.
    int64_t baseOffsetDelta { 0 }; ///< Pointer adjustment in bytes for base casts.
};

/**
 * @brief Compile-time __builtin_offsetof(Type, member) query.
 * @satisfies REQ-CPP23-7-01
 */
struct OffsetofExpr : Expr {
    Type targetType; ///< Target class or union type.
    std::vector<std::string> memberPath; ///< Member field path components.
    uint64_t computedOffset { 0 }; ///< Byte offset resolved by Sema.
};

/**
 * @brief Variadic argument builtin operation kind.
 * @satisfies REQ-CPP23-7-01
 */
enum class VaBuiltinKind {
    Start, ///< __builtin_va_start(ap, lastParam).
    End, ///< __builtin_va_end(ap).
    Copy, ///< __builtin_va_copy(dest, src).
    Arg ///< __builtin_va_arg(ap, type).
};

/**
 * @brief Builtin variadic argument list operation expression.
 * @satisfies REQ-CPP23-7-01
 */
struct BuiltinVaExpr : Expr {
    VaBuiltinKind kind { VaBuiltinKind::Arg }; ///< Builtin operation kind.
    Expr* listExpr { nullptr }; ///< Target va_list expression.
    Expr* secondExpr { nullptr }; ///< Source va_list or last named parameter expression.
    Type targetType; ///< Target type for __builtin_va_arg.
};

/**
 * @brief Compile-time sizeof(Type) or sizeof(expr) query.
 * @satisfies REQ-CPP23-7-01
 */
struct SizeofExpr : Expr {
    bool isType { true }; ///< True for sizeof(Type), false for sizeof(expr).
    bool isPackSize { false }; ///< True for sizeof...(Pack) pack-size query.
    Type queryType; ///< Target type when isType is true.
    Expr* queryExpr { nullptr }; ///< Target expression when isType is false.
    std::string packName; ///< Parameter pack name when isPackSize is true.
    uint64_t computedSize { 0 }; ///< Byte size or element count resolved by Sema.
};

/**
 * @brief Pack expansion expression pattern (expr...).
 * @satisfies REQ-CPP23-7-01
 */
struct PackExpansionExpr : Expr {
    Expr* pattern { nullptr }; ///< Expression pattern expanded once per pack element.
};

/**
 * @brief Builtin compiler type-trait intrinsic selector.
 * @satisfies REQ-CPP23-7-01
 */
enum class TypeTraitKind {
    IsTrivial, ///< __is_trivial(T) query.
    IsTriviallyCopyable, ///< __is_trivially_copyable(T) query.
    IsPod, ///< __is_pod(T) query.
    IsStandardLayout, ///< __is_standard_layout(T) query.
    IsClass, ///< __is_class(T) query.
    IsUnion, ///< __is_union(T) query.
    IsEnum, ///< __is_enum(T) query.
    IsScopedEnum, ///< __is_scoped_enum(T) query.
    IsEmpty, ///< __is_empty(T) query.
    IsPolymorphic, ///< __is_polymorphic(T) query.
    IsAbstract, ///< __is_abstract(T) query.
    IsFinal, ///< __is_final(T) query.
    IsAggregate, ///< __is_aggregate(T) query.
    HasVirtualDestructor, ///< __has_virtual_destructor(T) query.
    IsBaseOf, ///< __is_base_of(Base, Derived) query.
    IsTriviallyConstructible, ///< __is_trivially_constructible(T, Args...) query.
    IsTriviallyAssignable, ///< __is_trivially_assignable(T, U) query.
    IsTriviallyDestructible, ///< __is_trivially_destructible(T) query.
    HasUniqueObjectRepresentations, ///< __has_unique_object_representations(T) query.
    IsLayoutCompatible, ///< __is_layout_compatible(T, U) query.
    IsPointerInterconvertibleBaseOf, ///< __is_pointer_interconvertible_base_of(Base, Derived) query.
    IsImplicitLifetime, ///< __builtin_is_implicit_lifetime(T) query.
    ReferenceConstructsFromTemporary, ///< __reference_constructs_from_temporary(T, U) query.
    ReferenceConvertsFromTemporary, ///< __reference_converts_from_temporary(T, U) query.
    ReferenceBindsToTemporary, ///< __reference_binds_to_temporary(T, U) query.
    IsFunction, ///< __is_function(T) query.
    IsSame, ///< __is_same(T, U) query.
    IsConvertible, ///< __is_convertible(From, To) / __is_convertible_to(From, To) query.
    IsNothrowConvertible, ///< __is_nothrow_convertible(From, To) query.
    IsConstructible, ///< __is_constructible(T, Args...) query.
    IsNothrowConstructible, ///< __is_nothrow_constructible(T, Args...) query.
    IsAssignable, ///< __is_assignable(T, U) query.
    IsNothrowAssignable, ///< __is_nothrow_assignable(T, U) query.
    IsDestructible, ///< __is_destructible(T) query.
    IsNothrowDestructible ///< __is_nothrow_destructible(T) query.
};

/**
 * @brief Compile-time builtin type-trait query expression.
 * @satisfies REQ-CPP23-7-01
 */
struct TypeTraitExpr : Expr {
    TypeTraitKind kind { TypeTraitKind::IsTrivial }; ///< Selected builtin trait kind.
    Type lhsType; ///< Primary operand type.
    Type rhsType; ///< Secondary operand type for binary traits.
    std::vector<Type> extraArgs; ///< Additional type operands for variadic traits.
    bool hasRhsType { false }; ///< True when trait takes two type operands.
    bool computedValue { false }; ///< Boolean result populated by Sema.
};

/**
 * @brief Compile-time alignof(Type) query.
 * @satisfies REQ-CPP23-7-01
 */
struct AlignofExpr : Expr {
    Type queryType; ///< Target type for alignment query.
    uint64_t computedAlign { 1 }; ///< Alignment in bytes resolved by Sema.
};

/**
 * @brief Struct member access expression (obj.field or ptr->field).
 * @satisfies REQ-CPP23-7-01
 */
struct MemberExpr : Expr {
    Expr* base { nullptr }; ///< Base struct value or pointer expression.
    std::string memberName; ///< Accessed member field or method name.
    bool isArrow { false }; ///< True for '->', false for '.'.
    uint64_t resolvedOffsetBytes { 0 }; ///< Field byte offset populated by Sema.
    FunctionDecl* resolvedDecl { nullptr }; ///< Resolved operator-> function, if any.
    bool isBitfield { false }; ///< True when member accesses a bit-field storage unit.
    uint32_t bitOffset { 0 }; ///< Bit offset inside the bit-field storage unit.
    uint32_t bitWidth { 0 }; ///< Bit-field width in bits.
    uint64_t bitStorageSizeBytes { 0 }; ///< Backing storage unit byte size.
    bool hasConstValue { false }; ///< True when member names a static constexpr constant.
    int64_t constValue { 0 }; ///< Constant integer value when hasConstValue is true.
    std::vector<Type> templateArgs; ///< Optional explicit template arguments on member template-id.
    bool hasTemplateArgs { false }; ///< True when member-id had explicit template argument list.
};

/**
 * @brief Array, pointer, or multi-dimensional subscript expression (base[i0, i1, ...]).
 * @satisfies REQ-CPP23-7-01
 */
struct SubscriptExpr : Expr {
    Expr* base { nullptr }; ///< Pointer, array, or span expression.
    Expr* index { nullptr }; ///< Primary single index expression for legacy callers.
    std::vector<Expr*> indices; ///< Zero or more subscript index expressions per C++23.
    std::string resolvedOperatorSymbol; ///< Non-empty when calling overloaded operator[].
    FunctionDecl* resolvedDecl { nullptr }; ///< Resolved overloaded operator[] function, if any.
};

/**
 * @brief Recovery expression node emitted after a syntax error.
 * @satisfies REQ-CPP23-7-03
 */
struct ErrorExpr : Expr {
    std::string detail; ///< Brief parser failure context.
};

/**
 * @brief C++23 auto(x) or auto{x} decay-copy prvalue expression.
 * @satisfies REQ-CPP23-7-01
 */
struct AutoDecayExpr : Expr {
    Expr* operand { nullptr }; ///< Inner operand expression to decay-copy.
    bool isBraced { false }; ///< True for auto{x}, false for auto(x).
};

/**
 * @brief C++17/23 parameter pack fold expression.
 * @satisfies REQ-CPP23-7-01
 */
struct FoldExpr : Expr {
    BinaryOp op { BinaryOp::Add }; ///< Binary operator folding the pack elements.
    bool isLeftFold { false }; ///< True when ellipsis appears on the left of the operator.
    Expr* init { nullptr }; ///< Optional initial expression for binary folds.
    Expr* pattern { nullptr }; ///< Unexpanded pack expression pattern.
};

/**
 * @brief Brace initializer list expression ({ e0, e1, ... }).
 * @satisfies REQ-CPP23-7-01
 */
struct InitListExpr : Expr {
    std::string typeName; ///< Optional explicit aggregate struct type name.
    std::vector<Type> templateArgs; ///< Optional explicit template arguments.
    std::vector<Expr*> elements; ///< Ordered element initializer expressions.
    std::vector<std::string> designators; ///< Optional per-element designated field names.
};

/**
 * @brief Direct, qualified, templated, or member function call expression.
 * @satisfies REQ-CPP23-7-01
 */
struct CallExpr : Expr {
    std::string callee; ///< Target function identifier.
    Expr* calleeExpr { nullptr }; ///< Optional MemberExpr or QualifiedRefExpr target.
    std::vector<Type> templateArgs; ///< Explicit template arguments on call.
    bool hasTemplateArgs { false }; ///< True when call specifies explicit template angle brackets.
    std::vector<Expr*> args; ///< Argument expression list.
    std::string builtinStringValue; ///< Resolved string payload for __builtin_FILE or __builtin_FUNCTION.
    uint64_t builtinIntValue { 0 }; ///< Resolved integer payload for __builtin_LINE or __builtin_COLUMN.
    std::string resolvedCallee; ///< Canonical function name resolved by Sema.
    bool hasConstevalValue { false }; ///< True if consteval call folded to integer constant.
    int64_t constevalValue { 0 }; ///< Constant integer result when hasConstevalValue is true.
    bool hasConstevalFloat { false }; ///< True if consteval call folded to floating-point constant.
    double constevalFloat { 0.0 }; ///< Constant floating-point result when hasConstevalFloat is true.
    FunctionDecl* resolvedDecl { nullptr }; ///< Resolved callee overload declaration.
};

/**
 * @brief Local variable declaration statement.
 * @satisfies REQ-CPP23-7-01
 */
struct VarDeclStmt : Stmt {
    TypeKind type { TypeKind::Int32 }; ///< Legacy Phase 0 scalar type tag.
    std::string name; ///< Variable identifier.
    Expr* initializer { nullptr }; ///< Optional initializer expression.
    Type richType { Type::fromTypeKind(TypeKind::Int32) }; ///< Full C++23 variable type.
    bool isStatic { false }; ///< True for static local declaration.
    bool isConstexpr { false }; ///< True for constexpr declaration.
    bool isConstinit { false }; ///< True for constinit declaration.
    bool isThreadLocal { false }; ///< True for thread_local declaration.
    uint64_t alignAsBytes { 0 }; ///< Requested alignas byte alignment, or zero.
    std::vector<Expr*> initValues; ///< Optional brace-initializer values.
    std::vector<std::string> initDesignators; ///< Optional per-element designated field names.
    bool hasBraceInit { false }; ///< True when declared with a brace-initializer list.
    FunctionDecl* resolvedDecl { nullptr }; ///< Resolved constructor overload declaration, if any.
    std::string asmRegister; ///< Optional GNU register asm binding name such as "r10".
};

/**
 * @brief Function return statement.
 * @satisfies REQ-CPP23-7-01
 */
struct ReturnStmt : Stmt {
    Expr* value { nullptr }; ///< Return value expression, or nullptr for void.
};

/**
 * @brief Coroutine co_return statement.
 * @satisfies REQ-CPP23-7-01
 */
struct CoReturnStmt : Stmt {
    Expr* value { nullptr }; ///< Optional operand passed to return_value or return_void.
};

/**
 * @brief Coroutine co_yield suspension expression.
 * @satisfies REQ-CPP23-7-01
 */
struct CoYieldExpr : Expr {
    Expr* value { nullptr }; ///< Yielded operand expression.
};

/**
 * @brief Coroutine co_await suspension expression.
 * @satisfies REQ-CPP23-7-01
 */
struct CoAwaitExpr : Expr {
    Expr* operand { nullptr }; ///< Awaitable operand expression.
    FunctionDecl* awaitTransformDecl { nullptr }; ///< Optional promise_type::await_transform overload.
};

/**
 * @brief Expression evaluated as a statement.
 * @satisfies REQ-CPP23-7-01
 */
struct ExprStmt : Stmt {
    Expr* expr { nullptr }; ///< Inner expression.
};

/**
 * @brief Conditional branch statement with optional else branch.
 * @satisfies REQ-CPP23-7-01
 */
struct IfStmt : Stmt {
    bool isConstexpr { false }; ///< True for if constexpr compile-time branch.
    Stmt* init { nullptr }; ///< Optional init-statement before the condition.
    Expr* condition { nullptr }; ///< Branch predicate expression.
    Stmt* thenBranch { nullptr }; ///< Executed statement when condition is true.
    Stmt* elseBranch { nullptr }; ///< Optional else branch statement.
};

/**
 * @brief While loop statement.
 * @satisfies REQ-CPP23-7-01
 */
struct WhileStmt : Stmt {
    Expr* condition { nullptr }; ///< Loop guard expression.
    Stmt* body { nullptr }; ///< Loop body statement.
};

/**
 * @brief For loop statement.
 * @satisfies REQ-CPP23-7-01
 */
struct ForStmt : Stmt {
    Stmt* init { nullptr }; ///< Optional initialization statement or declaration.
    Expr* condition { nullptr }; ///< Optional continuation predicate.
    Expr* increment { nullptr }; ///< Optional post-iteration expression.
    Stmt* body { nullptr }; ///< Loop body statement.
};

/**
 * @brief Do-while post-test loop statement.
 * @satisfies REQ-CPP23-7-01
 */
struct DoWhileStmt : Stmt {
    Stmt* body { nullptr }; ///< Loop body statement executed at least once.
    Expr* condition { nullptr }; ///< Loop continuation condition.
};

/**
 * @brief Single case or default arm inside a switch statement.
 * @satisfies REQ-CPP23-7-01
 */
struct SwitchCase {
    bool isDefault { false }; ///< True for default label.
    Expr* value { nullptr }; ///< Case constant expression when isDefault is false.
    int64_t evaluatedValue { 0 }; ///< Evaluated constant integer value from Sema.
    std::vector<Stmt*> body; ///< Ordered statements inside this case arm.
};

/**
 * @brief Multi-way branch switch statement.
 * @satisfies REQ-CPP23-7-01
 */
struct SwitchStmt : Stmt {
    Stmt* init { nullptr }; ///< Optional init-statement before the condition.
    Expr* condition { nullptr }; ///< Switched integral or enum expression.
    std::vector<Stmt*> leadingStmts; ///< Statements appearing before the first case or default label.
    std::vector<SwitchCase> cases; ///< Ordered case and default arms.
};

/**
 * @brief Named jump target label statement.
 * @satisfies REQ-CPP23-7-01
 */
struct LabelStmt : Stmt {
    std::string labelName; ///< Label identifier.
    Stmt* stmt { nullptr }; ///< Labeled statement following colon.
};

/**
 * @brief Unconditional jump statement to a named function label.
 * @satisfies REQ-CPP23-7-01
 */
struct GotoStmt : Stmt {
    std::string targetLabel; ///< Target label identifier.
};

/**
 * @brief C++11/23 range-based for loop statement.
 * @satisfies REQ-CPP23-7-01
 */
struct RangeForStmt : Stmt {
    Stmt* init { nullptr }; ///< Optional init-statement before loop variable.
    Type varType; ///< Declared loop variable type.
    std::string varName; ///< Loop element variable identifier.
    std::vector<std::string> bindingNames; ///< Structured binding names when unpacking range elements.
    bool isRef { false }; ///< True when loop variable is a reference.
    Expr* rangeExpr { nullptr }; ///< Iterated range expression.
    Stmt* body { nullptr }; ///< Loop body statement.
    Type elemType; ///< Resolved element type populated by Sema.
    bool hasBeginEnd { false }; ///< True when range uses begin()/end() methods.
    std::string beginCallee; ///< Resolved begin() member symbol.
    std::string endCallee; ///< Resolved end() member symbol.
    bool beginEndAreFree { false }; ///< True when begin()/end() resolve as free functions by ADL.
    FunctionDecl* beginDecl { nullptr }; ///< Resolved free begin() function declaration.
    FunctionDecl* endDecl { nullptr }; ///< Resolved free end() function declaration.
    bool hasDataSize { false }; ///< True when range uses data()/size() methods.
    std::string dataCallee; ///< Resolved data() member symbol.
    std::string sizeCallee; ///< Resolved size() member symbol.
    bool hasClassIterator { false }; ///< True when begin()/end() return a class iterator type.
    Type iteratorType; ///< Resolved class iterator type returned by begin()/end().
    std::string iterDerefCallee; ///< Resolved operator*() member symbol on iteratorType.
    std::string iterIncCallee; ///< Resolved prefix operator++() member symbol on iteratorType.
    FunctionDecl* iterIncDecl { nullptr }; ///< Resolved prefix operator++() declaration on iteratorType.
    std::string iterNeCallee; ///< Resolved operator!= or operator== symbol on iteratorType.
    bool iterNeNegated { false }; ///< True when iterNeCallee is operator== and must be negated.
    FunctionDecl* elemConvDecl { nullptr }; ///< Resolved conversion operator from element class to loop variable type.
};

/**
 * @brief C++17/23 structured binding declaration statement.
 * @satisfies REQ-CPP23-7-01
 */
struct StructuredBindingStmt : Stmt {
    Type declType; ///< Auto specifier type with optional qualifiers and reference.
    std::vector<std::string> names; ///< Bound identifier names in bracket order.
    Expr* initializer { nullptr }; ///< Decomposed aggregate or array initializer expression.
    bool isStatic { false }; ///< True for static structured binding.
    bool isThreadLocal { false }; ///< True for thread_local structured binding.
};

/**
 * @brief Recovery statement node emitted after synchronizing past a syntax error.
 * @satisfies REQ-CPP23-7-03
 */
struct ErrorStmt : Stmt {
    std::string detail; ///< Brief parser failure context.
};

/**
 * @brief C++23 [[assume(expr)]] attribute assumption statement.
 * @satisfies REQ-CPP23-7-01
 */
struct AssumeStmt : Stmt {
    Expr* condition { nullptr }; ///< Assumed boolean expression.
};

/**
 * @brief C++ using-declaration or using-directive statement.
 * @satisfies REQ-CPP23-7-01
 */
struct UsingDecl : Stmt {
    bool isDirective { false }; ///< True for using namespace directive.
    bool isEnum { false }; ///< True for using enum declaration.
    bool isNamespaceAlias { false }; ///< True for namespace alias definition.
    bool isTypeAlias { false }; ///< True for block-local type alias (using Name = Type;).
    std::vector<std::string> scopes; ///< Qualified scope path components.
    std::string name; ///< Target symbol or final namespace identifier.
    Type aliasTarget; ///< Target type when isTypeAlias is true.
    std::vector<std::string> enclosingNamespaces; ///< Active namespace stack where declared.
    bool isPackExpansion { false }; ///< True when declarator ends with ellipsis.
    AccessSpecifier access { AccessSpecifier::Public }; ///< Effective class access specifier for member using-declarations.
};

/**
 * @brief Loop break statement.
 * @satisfies REQ-CPP23-7-01
 */
struct BreakStmt : Stmt {
};

/**
 * @brief Loop continue statement.
 * @satisfies REQ-CPP23-7-01
 */
struct ContinueStmt : Stmt {
};

/**
 * @brief Inline assembly input or output operand binding.
 * @satisfies REQ-CPP23-7-01
 */
struct AsmOperand {
    std::string constraint; ///< Constraint string such as "=a", "Nd", or "r".
    Expr* expr { nullptr }; ///< Bound C++ expression.
};

/**
 * @brief Privileged inline assembly statement (asm volatile).
 * @satisfies REQ-CPP23-7-01
 */
struct AsmStmt : Stmt {
    bool isVolatile { false }; ///< True when asm volatile prohibits removal.
    std::string asmTemplate; ///< Assembly instruction template string.
    std::vector<AsmOperand> outputs; ///< Output operand bindings.
    std::vector<AsmOperand> inputs; ///< Input operand bindings.
    std::vector<std::string> clobbers; ///< Clobbered registers or "memory".
};

/**
 * @brief Compile-time static_assert declaration or statement.
 * @satisfies REQ-CPP23-7-01
 */
struct StaticAssertDecl : Stmt {
    Expr* condition { nullptr }; ///< Constant boolean condition.
    std::string message; ///< Diagnostic message when assertion fails.
    std::vector<std::string> scopeNamespaces; ///< Enclosing namespaces for file-scope static assertion.
};

/**
 * @brief Block statement containing ordered child statements.
 * @satisfies REQ-CPP23-7-01
 */
struct CompoundStmt : Stmt {
    std::vector<Stmt*> statements; ///< Statements inside this lexical block.
};

/**
 * @brief C++23 if consteval or if not consteval branch statement.
 * @satisfies REQ-CPP23-7-01
 */
struct IfConstevalStmt : Stmt {
    bool isNegated { false }; ///< True for if not consteval.
    Stmt* constevalBranch { nullptr }; ///< Branch active during constant evaluation.
    Stmt* runtimeBranch { nullptr }; ///< Optional branch active during runtime execution.
};

/**
 * @brief Function parameter descriptor.
 * @satisfies REQ-CPP23-7-01
 */
struct ParamDecl {
    TypeKind type { TypeKind::Int32 }; ///< Legacy Phase 0 scalar type tag.
    std::string name; ///< Parameter identifier.
    SourceLocation location; ///< Source position of parameter declaration.
    Type richType { Type::fromTypeKind(TypeKind::Int32) }; ///< Full C++23 parameter type.
    Expr* defaultValue { nullptr }; ///< Optional default argument expression.
    bool isExplicitObject { false }; ///< True for C++23 explicit object this parameter.
    bool isPackExpansion { false }; ///< True when parameter declares a function parameter pack.
    Expr* placeholderConstraint { nullptr }; ///< Optional type-constraint expression for auto parameters.
};

/**
 * @brief Requirement clause flavor inside a C++20/23 requires expression.
 * @satisfies REQ-CPP23-7-01
 */
enum class RequiresRequirementKind {
    Simple, ///< Simple validity check for one expression.
    Type, ///< Type requirement checking typename resolution.
    Compound, ///< Compound check with optional noexcept and return constraint.
    Nested ///< Nested boolean constraint requirement.
};

/**
 * @brief Template parameter descriptor (type, value, or template-template parameter).
 * @satisfies REQ-CPP23-7-01
 */
struct TemplateParam {
    bool isTypeParam { true }; ///< True for typename/class T, false for value param.
    bool isParameterPack { false }; ///< True when template parameter declares a parameter pack.
    bool isTemplateTemplate { false }; ///< True for template-template parameter declarations.
    bool isAutoNTTP { false }; ///< True when non-type parameter uses auto placeholder.
    Type nonType; ///< Value parameter type when isTypeParam is false.
    std::string name; ///< Parameter identifier.
    bool hasDefault { false }; ///< True when a default template argument is present.
    Type defaultType; ///< Default template type argument when hasDefault is true.
    Expr* defaultExpr { nullptr }; ///< Default template value expression when hasDefault is true.
    std::vector<TemplateParam> templateTemplateParams; ///< Inner parameter list for template-template params.
};

/**
 * @brief Single requirement item inside a C++20/23 requires expression.
 * @satisfies REQ-CPP23-7-01
 */
struct RequiresRequirement {
    RequiresRequirementKind kind { RequiresRequirementKind::Simple }; ///< Requirement syntactic form.
    Expr* expr { nullptr }; ///< Candidate expression checked for validity.
    Type typeReq; ///< Candidate type specifier for Type requirements.
    bool isNoexcept { false }; ///< True when compound requirement mandates noexcept.
    bool hasReturnConstraint { false }; ///< True when compound requirement checks return concept.
    std::string returnConceptName; ///< Target concept name when hasReturnConstraint is true.
    std::vector<Type> returnConceptArgs; ///< Extra explicit template args for return type constraint.
};

/**
 * @brief C++20/23 requires expression probing expression validity and concepts.
 * @satisfies REQ-CPP23-7-01
 */
struct RequiresExpr : Expr {
    std::vector<ParamDecl> params; ///< Optional local parameter declarations.
    std::vector<RequiresRequirement> requirements; ///< Ordered requirement items.
    bool cachedResult { false }; ///< Evaluated boolean result cached by Sema.
};

/**
 * @brief C++ dynamic_cast<TargetType>(expr) runtime type-checked cast expression.
 * @satisfies REQ-CPP23-7-01
 */
struct DynamicCastExpr : Expr {
    Type targetType; ///< Target pointer or reference type.
    Expr* expr { nullptr }; ///< Source polymorphic expression.
};

/**
 * @brief C++ typeid(T) or typeid(expr) query returning std::type_info reference.
 * @satisfies REQ-CPP23-7-01
 */
struct TypeidExpr : Expr {
    bool isType { false }; ///< True when operand is a type specifier.
    Type queryType; ///< Target type when isType is true.
    Expr* queryExpr { nullptr }; ///< Operand expression when isType is false.
};

/**
 * @brief Single catch handler inside a C++ try block.
 * @satisfies REQ-CPP23-7-01
 */
struct CatchClause {
    bool isCatchAll { false }; ///< True for catch (...).
    Type catchType; ///< Caught exception type.
    std::string varName; ///< Bound handler variable name.
    Stmt* body { nullptr }; ///< Handler body compound statement.
};

/**
 * @brief C++ try statement with ordered exception catch handlers.
 * @satisfies REQ-CPP23-7-01
 */
struct TryStmt : Stmt {
    Stmt* tryBody { nullptr }; ///< Guarded block statement.
    std::vector<CatchClause> catches; ///< Ordered catch clauses.
};

/**
 * @brief C++ throw expression raising or rethrowing an exception value.
 * @satisfies REQ-CPP23-7-01
 */
struct ThrowExpr : Expr {
    Expr* value { nullptr }; ///< Thrown expression, or nullptr for rethrow.
    bool isRethrow { false }; ///< True when no operand appears.
};

/**
 * @brief C++ lambda capture-default mode.
 * @satisfies REQ-CPP23-7-01
 */
enum class CaptureDefault {
    None, ///< No implicit capture default.
    ByValue, ///< Implicit copy capture default [=].
    ByRef ///< Implicit reference capture default [&].
};

/**
 * @brief Single explicit capture item in a lambda introducer.
 * @satisfies REQ-CPP23-7-01
 */
struct LambdaCapture {
    std::string name; ///< Captured enclosing variable name.
    bool byRef { false }; ///< True for reference capture [&x].
    bool isThis { false }; ///< True for [this] pointer capture.
    bool isCopyThis { false }; ///< True for [*this] by-value object capture.
    bool isPackExpansion { false }; ///< True for pack capture [args...] or [...args = expr].
    Expr* initExpr { nullptr }; ///< Optional init-capture expression [x = expr].
};

/**
 * @brief C++11/23 lambda expression creating an anonymous closure object.
 * @satisfies REQ-CPP23-7-01
 */
struct LambdaExpr : Expr {
    CaptureDefault captureDefault { CaptureDefault::None }; ///< Implicit capture mode.
    std::vector<LambdaCapture> captures; ///< Explicit capture items.
    std::vector<TemplateParam> templateParams; ///< Optional C++20/23 generic template parameters.
    Expr* templateRequiresClause { nullptr }; ///< Optional requires clause after template parameters.
    std::vector<ParamDecl> params; ///< Lambda parameter declarations.
    bool isMutable { false }; ///< True when mutable specifier is present.
    bool isStatic { false }; ///< True when C++23 static operator() specifier is present.
    bool isConstexpr { false }; ///< True when constexpr specifier is present.
    bool isConsteval { false }; ///< True when consteval specifier is present.
    bool isNoexcept { false }; ///< True when noexcept specifier is present.
    bool hasExplicitParams { false }; ///< True when parameter list parentheses were written.
    bool hasExplicitReturnType { false }; ///< True when trailing -> return type exists.
    Type returnType; ///< Explicit or deduced return type.
    Expr* trailingRequiresClause { nullptr }; ///< Optional trailing requires constraint expression.
    CompoundStmt* body { nullptr }; ///< Lambda body block statement.
    std::string synthesizedStructName; ///< Synthesized closure struct name from Sema.
    std::vector<std::string> resolvedCaptureNames; ///< Ordered captured variable names from Sema.
    std::vector<bool> resolvedCaptureByRef; ///< True per resolved capture taken by reference.
};

/**
 * @brief Unevaluated noexcept(expr) unary operator expression.
 * @satisfies REQ-CPP23-7-02
 */
struct NoexceptExpr : Expr {
    Expr* operand { nullptr }; ///< Unevaluated operand expression checked for potential throw.
    bool evaluatedValue { false }; ///< Computed boolean result set by Sema.
};

/**
 * @brief Dynamic heap allocation expression (new T, new T(args), new T[n]).
 * @satisfies REQ-CPP23-7-01
 */
struct NewExpr : Expr {
    Type allocType; ///< Allocated element or object type.
    std::vector<Expr*> args; ///< Optional constructor or scalar initializer arguments.
    Expr* placementAddr { nullptr }; ///< Optional placement storage pointer for placement new.
    Expr* arrayCount { nullptr }; ///< Element count expression when isArray is true.
    bool isArray { false }; ///< True for array allocation new T[n].
    bool hasValueInit { false }; ///< True for value-initialized new T() or new T[n]().
    std::string resolvedCtor; ///< Resolved constructor qualified name, if any.
    FunctionDecl* resolvedCtorDecl { nullptr }; ///< Resolved constructor FunctionDecl pointer.
};

/**
 * @brief Dynamic heap deallocation expression (delete ptr, delete[] ptr).
 * @satisfies REQ-CPP23-7-01
 */
struct DeleteExpr : Expr {
    Expr* operand { nullptr }; ///< Pointer expression to destroy and release.
    bool isArray { false }; ///< True for array deallocation delete[].
};

/**
 * @brief Constructor member initializer entry (member_(arg)).
 * @satisfies REQ-CPP23-7-01
 */
struct MemberInit {
    std::string memberName; ///< Target struct field or base class name.
    Expr* value { nullptr }; ///< Initializer expression for single-argument forms.
    std::vector<Expr*> args; ///< Argument expressions for base or delegating initializers.
    bool isPackExpansion { false }; ///< True when mem-initializer ends with ellipsis.
};

/**
 * @brief Top-level or member C++23 function declaration or definition.
 * @satisfies REQ-CPP23-7-01
 */
struct FunctionDecl : ASTNode {
    std::string name; ///< Unqualified function identifier.
    std::string qualifiedName; ///< Namespace and class qualified function name.
    TypeKind returnType { TypeKind::Int32 }; ///< Legacy Phase 0 return type tag.
    Type returnRichType { Type::fromTypeKind(TypeKind::Int32) }; ///< Full C++23 return type.
    LinkageKind linkage { LinkageKind::CPlusPlus }; ///< Linkage specification.
    std::vector<ParamDecl> params; ///< Ordered parameter list.
    std::vector<MemberInit> memberInits; ///< Constructor member initializers.
    CompoundStmt* body { nullptr }; ///< Function body, or nullptr if forward decl.
    bool isDeclarationOnly { false }; ///< True for prototype without body.
    bool isDeleted { false }; ///< True if function is marked deleted.
    bool isDefaulted { false }; ///< True if function is marked defaulted.
    bool isOutOfLineDefaulted { false }; ///< True when explicitly defaulted outside the class definition.
    bool isInline { false }; ///< True if declared inline.
    bool isWeak { false }; ///< True if declared with __attribute__((weak)).
    bool isNoReturn { false }; ///< True if declared with noreturn attribute.
    bool isNoDiscard { false }; ///< True if declared with [[nodiscard]].
    bool isDeprecated { false }; ///< True if declared with [[deprecated]].
    bool isConstexpr { false }; ///< True if declared constexpr.
    bool isConsteval { false }; ///< True if declared consteval.
    bool isStatic { false }; ///< True if static linkage or static member.
    bool isMemberMethod { false }; ///< True for non-static struct/class method.
    bool isConstMethod { false }; ///< True if trailing const qualifier present.
    bool isConstructor { false }; ///< True for struct constructor.
    bool isDestructor { false }; ///< True for struct destructor.
    bool isVirtual { false }; ///< True for virtual or overriding member method.
    bool isOverride { false }; ///< True when marked override.
    bool isFinal { false }; ///< True when marked final.
    bool isPureVirtual { false }; ///< True when marked pure virtual (= 0).
    bool isNoexcept { false }; ///< True when noexcept specifier is active.
    Expr* noexceptExpr { nullptr }; ///< Optional conditional noexcept(expr) operand.
    bool isFunctionTryBlock { false }; ///< True when function body is a function-try-block.
    std::vector<CatchClause> functionTryCatches; ///< Catch handlers for constructor/destructor function-try-block.
    bool isExplicit { false }; ///< True when explicit specifier is active.
    Expr* explicitCond { nullptr }; ///< Optional explicit(cond) boolean expression.
    bool hasTrailingReturn { false }; ///< True when trailing -> return type was written.
    RefQualifier refQualifier { RefQualifier::None }; ///< Member function ref-qualifier (& or &&).
    bool isVolatileMethod { false }; ///< True when trailing volatile qualifier is present.
    bool isFriend { false }; ///< True when declared as a friend inside a class.
    AccessSpecifier access { AccessSpecifier::Public }; ///< Member access level inside owning class.
    bool isDelegatingCtor { false }; ///< True when constructor delegates to another constructor.
    FunctionDecl* delegatingTargetDecl { nullptr }; ///< Target sibling constructor for delegating initializers.
    bool isVariadic { false }; ///< True when parameter list ends with C variadic ellipsis.
    bool isTemplateInstantiation { false }; ///< True when instantiated from a function template.
    std::string templateBaseName; ///< Unspecialized template base name for Itanium mangling.
    std::vector<Type> templateArgs; ///< Substituted template arguments for Itanium mangling.
    std::vector<std::string> templateParamNames; ///< Template parameter names in declaration order.
    Type templateReturnPattern; ///< Unsubstituted template return type pattern.
    std::vector<Type> templateParamPatterns; ///< Unsubstituted template parameter type patterns.
    int32_t vtableSlot { -1 }; ///< Assigned primary vtable slot index, or -1 if non-virtual.
    Expr* requiresClause { nullptr }; ///< Optional trailing requires constraint expression.
    bool isExported { false }; ///< True when declaration is exported from a C++23 module.
    bool isExplicitInstantiation { false }; ///< True when explicitly instantiated in this translation unit.
    bool isOdrUsed { false }; ///< True when referenced in an evaluated context requiring definition.
    bool isAnalyzed { false }; ///< True after Sema analyzes the function body.
    uint32_t templateDefFileId { 0 }; ///< Source file identifier of originating template definition.
    uint32_t templateDefOffset { 0 }; ///< Byte offset of originating template definition for two-phase lookup.
    bool isCoroutine { false }; ///< True when body uses co_await, co_yield, or co_return.
    std::string promiseStructName; ///< Qualified coroutine promise_type struct name.
    std::string ownerStruct; ///< Qualified owning struct name for methods.
    std::vector<std::string> scopeNamespaces; ///< Enclosing namespace components.
};

/**
 * @brief Aggregate struct or class data member descriptor.
 * @satisfies REQ-CPP23-7-01
 */
struct StructField {
    Type type; ///< Field type.
    std::string name; ///< Field identifier.
    std::string ownerStruct; ///< Qualified owning struct name for access checks.
    Expr* defaultInit { nullptr }; ///< Optional default member initializer.
    uint64_t offsetBytes { 0 }; ///< Computed byte offset inside struct.
    bool isMutable { false }; ///< True when field is declared mutable.
    bool noUniqueAddress { false }; ///< True when [[no_unique_address]] attribute is active.
    Expr* bitfieldWidth { nullptr }; ///< Bit-field width expression, or nullptr.
    bool isBitfield { false }; ///< True when field is a bit-field.
    uint32_t bitOffset { 0 }; ///< Bit offset inside the backing storage unit.
    uint32_t bitfieldWidthBits { 0 }; ///< Evaluated bit-field width in bits.
    uint64_t alignAsBytes { 0 }; ///< Requested field alignas alignment, or zero.
    AccessSpecifier access { AccessSpecifier::Public }; ///< Member access level.
};

/**
 * @brief Layout descriptor for one direct or indirect base subobject.
 * @satisfies REQ-CPP23-7-01
 */
struct BaseSubobjectInfo {
    std::string baseQualifiedName; ///< Qualified base class name.
    std::string directParentName; ///< Immediate enclosing class along inheritance path.
    uint64_t offsetBytes { 0 }; ///< Byte offset relative to complete derived object.
    uint64_t sizeBytes { 0 }; ///< Non-virtual subobject byte size.
    uint64_t alignBytes { 1 }; ///< Non-virtual subobject alignment in bytes.
    AccessSpecifier effectiveAccess { AccessSpecifier::Public }; ///< Most restrictive access along path.
    bool isVirtual { false }; ///< True for virtual base subobjects.
    bool isPrimary { false }; ///< True when shared at offset zero as primary base.
    bool isEmpty { false }; ///< True when base class holds no data and no vptr.
    int32_t vptrIndex { -1 }; ///< Vtable section index in owning complete class, or -1.
};

/**
 * @brief Struct, class, or union declaration with fields, constants, and methods.
 * @satisfies REQ-CPP23-7-01
 */
struct StructDecl : ASTNode {
    std::string name; ///< Unqualified struct name.
    std::string qualifiedName; ///< Namespace-qualified struct name.
    std::string baseStructName; ///< Optional qualified single-inheritance base class name.
    std::vector<BaseClassSpec> bases; ///< Ordered base-class inheritance list.
    std::vector<std::string> friendDecls; ///< Declared friend type or function names.
    std::vector<FunctionDecl*> friendFunctions; ///< Friend function declarations and definitions inside this class.
    std::vector<UsingDecl*> memberUsings; ///< Member using declarations that import base class members.
    std::vector<Type> templateSpecArgs; ///< Optional specialization pattern arguments.
    bool isPacked { false }; ///< True when packed attribute is active.
    bool isNoDiscard { false }; ///< True when [[nodiscard]] attribute is active.
    bool isDeprecated { false }; ///< True when [[deprecated]] attribute is active.
    bool isUnion { false }; ///< True when declared with union tag keyword.
    bool isClass { false }; ///< True when declared with class tag keyword.
    uint64_t alignAsBytes { 0 }; ///< Requested alignas alignment, or zero.
    Expr* alignAsExpr { nullptr }; ///< Optional non-literal alignas(expr) expression resolved in Sema.
    std::vector<Type> alignAsTypes; ///< Optional type-id or pack operands from alignas(T...).
    bool isFinal { false }; ///< True when marked final.
    bool isPolymorphic { false }; ///< True when class owns or inherits a vtable.
    bool isAbstract { false }; ///< True when class retains an unimplemented pure virtual slot.
    bool hasDestructor { false }; ///< True when class, base, or field requires destruction.
    bool isEmpty { false }; ///< True when class holds no non-static data and no virtual bases.
    bool isPodForLayout { true }; ///< True when class qualifies as POD for tail padding rules.
    uint64_t nvSizeBytes { 0 }; ///< Non-virtual subobject size in bytes.
    uint64_t nvAlignBytes { 1 }; ///< Non-virtual subobject alignment in bytes.
    uint64_t dataSizeBytes { 0 }; ///< Non-virtual byte size before tail padding.
    size_t ownFieldStartIndex { 0 }; ///< Index in fields where derived fields begin.
    size_t ownFieldEndIndex { 0 }; ///< Past-the-end index in fields for own fields.
    FunctionDecl* destructor { nullptr }; ///< Complete object destructor declaration, if any.
    std::vector<StructField> fields; ///< Ordered non-static data members.
    std::vector<VarDeclStmt*> staticConstants; ///< Static constexpr member constants.
    std::vector<StaticAssertDecl*> staticAsserts; ///< Class-scope static_assert declarations.
    std::vector<FunctionDecl*> methods; ///< Member methods and constructors.
    std::vector<FunctionDecl*> vtableMethods; ///< Ordered primary vtable slot dispatch targets.
    std::vector<BaseSubobjectInfo> baseSubobjects; ///< All non-virtual base subobjects with byte offsets.
    std::vector<BaseSubobjectInfo> virtualBases; ///< Deduplicated virtual base subobjects in pre-order.
    std::vector<std::vector<FunctionDecl*>> secondaryVtables; ///< Secondary vtable method tables for non-primary bases.
    std::vector<std::pair<std::string, uint64_t>> vbaseOffsetEntries; ///< Virtual base offsets stored for vtable emission.
    bool hasUserDeclaredCtor { false }; ///< True when class declares any constructor.
    bool hasUserDeclaredCopyCtor { false }; ///< True when class declares a copy constructor.
    bool hasUserDeclaredMoveCtor { false }; ///< True when class declares a move constructor.
    bool hasUserDeclaredCopyAssign { false }; ///< True when class declares copy assignment.
    bool hasUserDeclaredMoveAssign { false }; ///< True when class declares move assignment.
    bool hasUserDeclaredDtor { false }; ///< True when class declares a destructor.
    bool defaultCtorDeleted { false }; ///< True when implicit default constructor is deleted.
    bool copyCtorDeleted { false }; ///< True when implicit copy constructor is deleted.
    bool moveCtorDeleted { false }; ///< True when implicit move constructor is suppressed.
    bool copyAssignDeleted { false }; ///< True when implicit copy assignment is deleted.
    bool moveAssignDeleted { false }; ///< True when implicit move assignment is suppressed.
    uint64_t sizeBytes { 0 }; ///< Total SysV ABI struct size in bytes.
    uint64_t alignBytes { 1 }; ///< Struct alignment requirement in bytes.
    bool isTemplateInstantiation { false }; ///< True for instantiated templates.
    bool isForwardDecl { false }; ///< True when declared without a class body.
    bool isExported { false }; ///< True when declaration is exported from a C++23 module.
};

/**
 * @brief Enumeration declaration (enum or enum class).
 * @satisfies REQ-CPP23-7-01
 */
struct EnumDecl : ASTNode {
    std::string name; ///< Unqualified enum name.
    std::string qualifiedName; ///< Namespace-qualified enum name.
    bool isScoped { false }; ///< True for enum class.
    Type underlyingType; ///< Underlying integer type.
    std::vector<std::pair<std::string, int64_t>> enumerators; ///< Enumerator names and values.
};

/**
 * @brief Type alias declaration (using Alias = Type or typedef).
 * @satisfies REQ-CPP23-7-01
 */
struct TypeAliasDecl : ASTNode {
    std::string name; ///< Unqualified alias name.
    std::string qualifiedName; ///< Namespace-qualified alias name.
    Type targetType; ///< Aliased target type.
    bool isExported { false }; ///< True when declaration is exported from a C++23 module.
};

/**
 * @brief Namespace-scope or file-scope variable declaration.
 * @satisfies REQ-CPP23-7-01
 * @satisfies REQ-CPP23-6.9.3.2-01
 */
struct GlobalVarDecl : ASTNode {
    std::string name; ///< Unqualified variable identifier.
    std::string qualifiedName; ///< Namespace-qualified variable name.
    Type type; ///< Variable type.
    Expr* initializer { nullptr }; ///< Optional scalar initializer.
    std::vector<Expr*> initValues; ///< Optional brace initializer elements.
    std::vector<std::string> initDesignators; ///< Optional per-element designated field names.
    bool hasBraceInit { false }; ///< True when declared with a brace-initializer list.
    bool isStatic { false }; ///< True if internal linkage.
    bool isInline { false }; ///< True if declared inline.
    bool isWeak { false }; ///< True if declared with __attribute__((weak)).
    bool isConstexpr { false }; ///< True if constexpr constant.
    bool isConstinit { false }; ///< True if constinit variable.
    bool isThreadLocal { false }; ///< True if thread_local variable.
    uint64_t alignAsBytes { 0 }; ///< Requested alignas alignment, or zero.
    bool isExtern { false }; ///< True if extern declaration without storage.
    bool hasExplicitExtern { false }; ///< True if declared with explicit extern linkage specifier.
    bool isExported { false }; ///< True when declaration is exported from a C++23 module.
    FunctionDecl* resolvedCtorDecl { nullptr }; ///< Resolved constructor declaration for global object initialization.
    std::vector<uint8_t> constInitBytes; ///< Pre-evaluated static constant initialization bytes (ISO §6.9.3.2).
    bool hasConstInitBytes { false }; ///< True when constInitBytes holds the complete static object image.
};

/**
 * @brief C++20/23 concept definition binding a parameter list to a constraint expression.
 * @satisfies REQ-CPP23-7-01
 */
struct ConceptDecl : ASTNode {
    std::string name; ///< Unqualified concept identifier.
    std::string qualifiedName; ///< Namespace-qualified concept identifier.
    std::vector<TemplateParam> params; ///< Concept template parameters.
    Expr* constraintExpr { nullptr }; ///< Boolean constraint expression.
    bool isExported { false }; ///< True when declaration is exported from a C++23 module.
    std::vector<std::string> scopeNamespaces; ///< Enclosing namespace components.
};

/**
 * @brief Template declaration, partial specialization, or explicit specialization.
 * @satisfies REQ-CPP23-7-01
 */
struct TemplateDecl : ASTNode {
    std::string name; ///< Unqualified template identifier.
    std::string qualifiedName; ///< Namespace-qualified template name.
    std::vector<TemplateParam> params; ///< Declared template parameters.
    std::vector<Type> specializationArgs; ///< Specialization pattern arguments.
    std::vector<std::string> specializationKeys; ///< Pattern parameter match keys.
    bool isPartialSpecialization { false }; ///< True for partial specialization.
    bool isExplicitSpecialization { false }; ///< True for template <> specialization.
    bool isFriend { false }; ///< True for class friend template declarations.
    Expr* requiresClause { nullptr }; ///< Optional template constraint expression.
    StructDecl* templatedStruct { nullptr }; ///< Wrapped struct template body.
    FunctionDecl* templatedFunction { nullptr }; ///< Wrapped function template body.
    TypeAliasDecl* templatedAlias { nullptr }; ///< Wrapped alias template body.
    GlobalVarDecl* templatedVar { nullptr }; ///< Wrapped variable template body.
    bool isExported { false }; ///< True when declaration is exported from a C++23 module.
    std::vector<std::string> scopeNamespaces; ///< Enclosing namespace components.
};

/**
 * @brief Class template argument deduction guide declaration.
 * @satisfies REQ-CPP23-7-01
 */
struct DeductionGuideDecl : ASTNode {
    std::string name; ///< Unqualified target class template name.
    std::string qualifiedName; ///< Namespace-qualified target template name.
    std::vector<TemplateParam> templateParams; ///< Guide template parameter list.
    std::vector<ParamDecl> params; ///< Guide constructor parameter list.
    Type targetType; ///< Deduced specialization target type after arrow.
    bool isExplicit { false }; ///< True when explicit specifier applies to the guide.
    Expr* requiresClause { nullptr }; ///< Optional guide constraint expression.
    std::vector<std::string> scopeNamespaces; ///< Enclosing namespace components.
};

/**
 * @brief C++20/23 module unit declaration (export module M; or module M;).
 * @satisfies REQ-CPP23-7-01
 */
struct ModuleDecl : ASTNode {
    std::string moduleName; ///< Dotted module identifier name (including :partition if partition).
    std::string partitionName; ///< Partition identifier when isPartition is true.
    bool isInterface { false }; ///< True for export module interface unit.
    bool isPartition { false }; ///< True for module partition declaration.
    bool hasGlobalFragment { false }; ///< True when unit begins with global module fragment.
    bool hasPrivateFragment { false }; ///< True when unit contains private module fragment.
};

/**
 * @brief C++20/23 module import directive ([export] import M;).
 * @satisfies REQ-CPP23-7-01
 */
struct ImportDecl : ASTNode {
    std::string moduleName; ///< Imported dotted module identifier or header name.
    bool isExported { false }; ///< True for export import re-export.
    bool isPartition { false }; ///< True for module partition import (:part).
    bool isHeaderUnit { false }; ///< True for header unit import (`<header>` or "header").
    std::string headerName; ///< Header path for header unit imports.
};

/**
 * @brief Explicit template instantiation definition or extern declaration.
 * @satisfies REQ-CPP23-13.7-01
 */
struct ExplicitInstantiationDecl : ASTNode {
    bool isExtern { false }; ///< True for extern template declaration.
    bool isStruct { false }; ///< True for class/struct/union template instantiation.
    std::string name; ///< Qualified template name.
    std::vector<Type> templateArgs; ///< Explicit template arguments.
    std::vector<std::string> scopeNamespaces; ///< Enclosing namespace components.
    std::vector<Type> funcParamTypes; ///< Function parameter types when isStruct is false.
};

/**
 * @brief Root AST node representing one translation unit.
 * @satisfies REQ-CPP23-7-01
 */
struct TranslationUnit : ASTNode {
    ModuleDecl* moduleDecl { nullptr }; ///< Optional C++23 module unit declaration.
    std::vector<ImportDecl*> imports; ///< Module import directives in declaration order.
    std::vector<FunctionDecl*> functions; ///< Top-level and instantiated functions.
    std::vector<GlobalVarDecl*> globals; ///< Top-level and namespace-scope variables.
    std::vector<StructDecl*> structs; ///< Struct and instantiated template definitions.
    std::vector<EnumDecl*> enums; ///< Enum declarations.
    std::vector<TypeAliasDecl*> aliases; ///< Type alias declarations.
    std::vector<ConceptDecl*> concepts; ///< Declared concepts.
    std::vector<StaticAssertDecl*> staticAsserts; ///< File-scope static assertions.
    std::vector<TemplateDecl*> templates; ///< Uninstantiated templates and specializations.
    std::vector<ExplicitInstantiationDecl*> explicitInstantiations; ///< Explicit template instantiations.
    std::vector<DeductionGuideDecl*> deductionGuides; ///< Explicit class template deduction guides.
    std::vector<UsingDecl*> usingDecls; ///< File-scope and namespace-scope using declarations and directives.
    std::vector<std::string> inlineNamespaces; ///< Qualified names of inline namespaces.
    std::vector<std::unique_ptr<ASTNode>> synthesizedNodes; ///< AST nodes synthesized by template instantiation.
    std::string sourceFilePath; ///< Logical source file path for callsite introspection builtins.
    TypeSystem* typeSystem { nullptr }; ///< Non-owning pointer to canonical TypeSystem.
};

/**
 * @brief Arena allocator owning all ASTNode objects for a compilation.
 * @satisfies REQ-CPP23-7-01
 */
class ASTContext {
public:
    /**
     * @brief Allocate and construct an AST node inside the context arena.
     * @tparam T Concrete ASTNode subclass to construct.
     * @tparam Args Constructor argument types.
     * @param args Constructor arguments forwarded to T.
     * @return Non-owning raw pointer valid for the lifetime of ASTContext.
     * @satisfies REQ-CPP23-7-01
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
     * @satisfies REQ-CPP23-7-01
     */
    size_t nodeCount() const;

    /**
     * @brief Return mutable reference to the owned canonical TypeSystem.
     * @return Mutable TypeSystem reference.
     * @satisfies REQ-CPP23-7-01
     */
    TypeSystem& types();

    /**
     * @brief Return constant reference to the owned canonical TypeSystem.
     * @return Constant TypeSystem reference.
     * @satisfies REQ-CPP23-7-01
     */
    const TypeSystem& types() const;

private:
    std::vector<std::unique_ptr<ASTNode>> nodes_; ///< Owned AST node storage.
    TypeSystem types_; ///< Owned canonical recursive type arena.
};

} // namespace compiler
