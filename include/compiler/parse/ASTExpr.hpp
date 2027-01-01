/**
 * @file ASTExpr.hpp
 * @brief Expression and basic statement AST node definitions for C++23.
 */
#pragma once

namespace compiler::parse {

/**
 * @brief Conditional ternary expression (cond ? thenExpr : elseExpr).
 * @satisfies REQ-CPP23-7-01-L04
 */
struct TernaryExpr : Expr {
    Expr* condition { nullptr }; ///< Predicate expression.
    Expr* thenExpr { nullptr }; ///< Value when condition is true.
    Expr* elseExpr { nullptr }; ///< Value when condition is false.
};

/**
 * @brief Explicit type conversion expression.
 * @satisfies REQ-CPP23-7-01-L04
 */
struct CastExpr : Expr {
    CastKind kind { CastKind::Static }; ///< Syntactic cast flavor.
    Type targetType; ///< Requested destination type.
    Expr* expr { nullptr }; ///< Source expression being converted.
    int64_t baseOffsetDelta { 0 }; ///< Pointer adjustment in bytes for base casts.
};

/**
 * @brief Compile-time __builtin_offsetof(Type, member) query.
 * @satisfies REQ-CPP23-7-01-L04
 */
struct OffsetofExpr : Expr {
    Type targetType; ///< Target class or union type.
    std::vector<std::string> memberPath; ///< Member field path components.
    uint64_t computedOffset { 0 }; ///< Byte offset resolved by Sema.
};

/**
 * @brief Variadic argument builtin operation kind.
 * @satisfies REQ-CPP23-7-01-L04
 */
enum class VaBuiltinKind {
    Start, ///< __builtin_va_start(ap, lastParam).
    End, ///< __builtin_va_end(ap).
    Copy, ///< __builtin_va_copy(dest, src).
    Arg ///< __builtin_va_arg(ap, type).
};

/**
 * @brief Builtin variadic argument list operation expression.
 * @satisfies REQ-CPP23-7-01-L04
 */
struct BuiltinVaExpr : Expr {
    VaBuiltinKind kind { VaBuiltinKind::Arg }; ///< Builtin operation kind.
    Expr* listExpr { nullptr }; ///< Target variadic list expression.
    Expr* secondExpr { nullptr }; ///< Source variadic list or last named parameter expression.
    Type targetType; ///< Target type for __builtin_va_arg.
};

/**
 * @brief Compile-time sizeof(Type) or sizeof(expr) query.
 * @satisfies REQ-CPP23-7-01-L04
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
 * @satisfies REQ-CPP23-7-01-L04
 */
struct PackExpansionExpr : Expr {
    Expr* pattern { nullptr }; ///< Expression pattern expanded once per pack element.
};

/**
 * @brief Builtin compiler type-trait intrinsic selector.
 * @satisfies REQ-CPP23-7-01-L05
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
 * @satisfies REQ-CPP23-7-01-L05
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
 * @satisfies REQ-CPP23-7-01-L05
 */
struct AlignofExpr : Expr {
    Type queryType; ///< Target type for alignment query.
    uint64_t computedAlign { 1 }; ///< Alignment in bytes resolved by Sema.
};

/**
 * @brief Struct member access expression (obj.field or ptr->field).
 * @satisfies REQ-CPP23-7-01-L05
 */
struct MemberExpr : Expr {
    Expr* base { nullptr }; ///< Base struct value or pointer expression.
    std::string memberName; ///< Accessed member field or method name.
    bool isArrow { false }; ///< True for '->', false for '.'.
    uint64_t resolvedOffsetBytes { 0 }; ///< Field byte offset populated by Sema.
    FunctionDecl* resolvedDecl { nullptr }; ///< Optional resolved operator-> function.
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
 * @satisfies REQ-CPP23-7-01-L05
 */
struct SubscriptExpr : Expr {
    Expr* base { nullptr }; ///< Pointer, array, or span expression.
    Expr* index { nullptr }; ///< Primary single index expression for legacy callers.
    std::vector<Expr*> indices; ///< Zero or more subscript index expressions per C++23.
    std::string resolvedOperatorSymbol; ///< Non-empty when calling overloaded operator[].
    FunctionDecl* resolvedDecl { nullptr }; ///< Optional resolved overloaded operator[] function.
};

/**
 * @brief Recovery expression node emitted after a syntax error.
 * @satisfies REQ-CPP23-7-03-L06
 */
struct ErrorExpr : Expr {
    std::string detail; ///< Brief parser failure context.
};

/**
 * @brief C++23 auto(x) or auto{x} decay-copy prvalue expression.
 * @satisfies REQ-CPP23-7-01-L05
 */
struct AutoDecayExpr : Expr {
    Expr* operand { nullptr }; ///< Inner operand expression to decay-copy.
    bool isBraced { false }; ///< True for auto{x}, false for auto(x).
};

/**
 * @brief C++17/23 parameter pack fold expression.
 * @satisfies REQ-CPP23-7-01-L05
 */
struct FoldExpr : Expr {
    BinaryOp op { BinaryOp::Add }; ///< Binary operator folding the pack elements.
    bool isLeftFold { false }; ///< True when ellipsis appears on the left of the operator.
    Expr* init { nullptr }; ///< Optional initial expression for binary folds.
    Expr* pattern { nullptr }; ///< Unexpanded pack expression pattern.
};

/**
 * @brief Brace initialiser list expression ({ e0, e1, ... }).
 * @satisfies REQ-CPP23-7-01-L06
 */
struct InitListExpr : Expr {
    std::string typeName; ///< Optional explicit aggregate struct type name.
    std::vector<Type> templateArgs; ///< Optional explicit template arguments.
    std::vector<Expr*> elements; ///< Ordered element initialiser expressions.
    std::vector<std::string> designators; ///< Optional per-element designated field names.
    FunctionDecl* resolvedCtorDecl { nullptr }; ///< Resolved constructor for non-aggregate direct-list-init.
};

/**
 * @brief Direct, qualified, templated, or member function call expression.
 * @satisfies REQ-CPP23-7-01-L06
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
 * @satisfies REQ-CPP23-7-01-L06
 */
struct VarDeclStmt : Stmt {
    TypeKind type { TypeKind::Int32 }; ///< Legacy Phase 0 scalar type tag.
    std::string name; ///< Variable identifier.
    Expr* initializer { nullptr }; ///< Optional initialiser expression.
    Type richType { Type::fromTypeKind(TypeKind::Int32) }; ///< Full C++23 variable type.
    bool isStatic { false }; ///< True for static local declaration.
    bool isConstexpr { false }; ///< True for constexpr declaration.
    bool isConstinit { false }; ///< True for constinit declaration.
    bool isThreadLocal { false }; ///< True for thread_local declaration.
    uint64_t alignAsBytes { 0 }; ///< Requested alignas byte alignment, or zero.
    std::vector<Expr*> initValues; ///< Optional brace-initialiser values.
    std::vector<std::string> initDesignators; ///< Optional per-element designated field names.
    bool hasBraceInit { false }; ///< True when declared with a brace-initialiser list.
    FunctionDecl* resolvedDecl { nullptr }; ///< Optional resolved constructor overload declaration.
    std::string asmRegister; ///< Optional GNU register asm binding name such as "r10".
};

/**
 * @brief Function return statement.
 * @satisfies REQ-CPP23-7-01-L06
 */
struct ReturnStmt : Stmt {
    Expr* value { nullptr }; ///< Return value expression, or nullptr for void.
};

/**
 * @brief Coroutine co_return statement.
 * @satisfies REQ-CPP23-7-01-L06
 */
struct CoReturnStmt : Stmt {
    Expr* value { nullptr }; ///< Optional operand passed to return_value or return_void.
};

/**
 * @brief Coroutine co_yield suspension expression.
 * @satisfies REQ-CPP23-7-01-L06
 */
struct CoYieldExpr : Expr {
    Expr* value { nullptr }; ///< Yielded operand expression.
};

/**
 * @brief Coroutine co_await suspension expression.
 * @satisfies REQ-CPP23-7-01-L06
 */
struct CoAwaitExpr : Expr {
    Expr* operand { nullptr }; ///< Awaitable operand expression.
    FunctionDecl* awaitTransformDecl { nullptr }; ///< Optional promise_type::await_transform overload.
};

} // namespace compiler::parse
