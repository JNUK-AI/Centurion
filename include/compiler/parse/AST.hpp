/**
 * @file AST.hpp
 * @brief Abstract Syntax Tree nodes and ownership arena for C++23.
 */
#pragma once

#include "compiler/diag/SourceManager.hpp"
#include "compiler/parse/Type.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace compiler {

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
    LogicalNot, ///< Logical negation '!'.
    AddressOf, ///< Address-of operator '&'.
    Deref ///< Pointer dereference '*'.
};

/**
 * @brief Binary expression and compound assignment operators.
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
    LogicalAnd, ///< Short-circuit logical AND '&&'.
    LogicalOr, ///< Short-circuit logical OR '||'.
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
 * @brief Explicit type cast syntactic forms.
 */
enum class CastKind {
    Static, ///< static_cast<T>(expr).
    Reinterpret, ///< reinterpret_cast<T>(expr).
    Const, ///< const_cast<T>(expr).
    CStyle ///< C-style cast (T)expr.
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
    TypeKind inferredType { TypeKind::Int32 }; ///< Legacy Phase 0 scalar type tag.
    Type richType { Type::fromTypeKind(TypeKind::Int32) }; ///< Full C++23 semantic type.
    bool isLValue { false }; ///< True if expression designates an addressable object.
    bool hasConstValue { false }; ///< True when Sema evaluated a compile-time constant.
    int64_t constValue { 0 }; ///< Compile-time constant value when hasConstValue is true.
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
    int64_t value { 0 }; ///< Parsed 64-bit integer payload.
    bool is64Bit { false }; ///< True if literal requires 64-bit integer width.
    bool isUnsigned { false }; ///< True if literal had unsigned suffix.
};

/**
 * @brief IEEE-754 floating-point constant literal expression.
 */
struct FloatLiteralExpr : Expr {
    double value { 0.0 }; ///< Parsed floating-point literal value.
    bool isFloat32 { false }; ///< True for 32-bit float suffix f/F.
};

/**
 * @brief Boolean literal expression (true or false).
 */
struct BoolLiteralExpr : Expr {
    bool value { false }; ///< Boolean literal value.
};

/**
 * @brief Null pointer literal expression (nullptr).
 */
struct NullLiteralExpr : Expr {
};

/**
 * @brief String literal expression stored in .rodata.
 */
struct StringLiteralExpr : Expr {
    std::string value; ///< Decoded UTF-8/ASCII string bytes.
};

/**
 * @brief Reference to a local variable, parameter, field, or global symbol.
 */
struct DeclRefExpr : Expr {
    std::string name; ///< Referenced identifier text.
};

/**
 * @brief Qualified reference expression such as std::uint64_t or std::is_same<A, B>::value.
 */
struct QualifiedRefExpr : Expr {
    std::vector<std::string> scopes; ///< Scope components before final identifier.
    std::vector<std::vector<Type>> scopeTemplateArgs; ///< Optional template arguments per scope segment.
    std::vector<bool> scopeHasTemplateArgs; ///< Flags marking explicit template angle brackets per scope.
    std::string name; ///< Final identifier name.
    std::vector<Type> templateArgs; ///< Optional template arguments on final identifier.
    bool hasTemplateArgs { false }; ///< True when terminal name has explicit template angle brackets.
    std::string resolvedQualifiedName; ///< Resolved canonical symbol or constant name.
};

/**
 * @brief Implicit or explicit this pointer inside a struct member function.
 */
struct ThisExpr : Expr {
};

struct FunctionDecl;

/**
 * @brief Unary operator expression.
 */
struct UnaryExpr : Expr {
    UnaryOp op { UnaryOp::Negate }; ///< Unary operator kind.
    Expr* operand { nullptr }; ///< Non-owning pointer to operand expression.
    FunctionDecl* resolvedDecl { nullptr }; ///< Resolved overloaded operator function, if any.
};

/**
 * @brief Increment or decrement expression (++x, x++, --x, x--).
 */
struct IncDecExpr : Expr {
    bool isIncrement { true }; ///< True for ++, false for --.
    bool isPrefix { true }; ///< True for prefix form, false for postfix.
    Expr* operand { nullptr }; ///< Target lvalue expression.
    FunctionDecl* resolvedDecl { nullptr }; ///< Resolved overloaded operator function, if any.
};

/**
 * @brief Binary operator or assignment expression.
 */
struct BinaryExpr : Expr {
    BinaryOp op { BinaryOp::Add }; ///< Binary operator kind.
    Expr* lhs { nullptr }; ///< Left-hand side expression.
    Expr* rhs { nullptr }; ///< Right-hand side expression.
    FunctionDecl* resolvedDecl { nullptr }; ///< Resolved overloaded operator function, if any.
};

/**
 * @brief Conditional ternary expression (cond ? thenExpr : elseExpr).
 */
struct TernaryExpr : Expr {
    Expr* condition { nullptr }; ///< Predicate expression.
    Expr* thenExpr { nullptr }; ///< Value when condition is true.
    Expr* elseExpr { nullptr }; ///< Value when condition is false.
};

/**
 * @brief Explicit type conversion expression.
 */
struct CastExpr : Expr {
    CastKind kind { CastKind::Static }; ///< Syntactic cast flavor.
    Type targetType; ///< Requested destination type.
    Expr* expr { nullptr }; ///< Source expression being converted.
};

/**
 * @brief Compile-time sizeof(Type) or sizeof(expr) query.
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
 */
struct PackExpansionExpr : Expr {
    Expr* pattern { nullptr }; ///< Expression pattern expanded once per pack element.
};

/**
 * @brief Compile-time alignof(Type) query.
 */
struct AlignofExpr : Expr {
    Type queryType; ///< Target type for alignment query.
    uint64_t computedAlign { 1 }; ///< Alignment in bytes resolved by Sema.
};

/**
 * @brief Struct member access expression (obj.field or ptr->field).
 */
struct MemberExpr : Expr {
    Expr* base { nullptr }; ///< Base struct value or pointer expression.
    std::string memberName; ///< Accessed member field or method name.
    bool isArrow { false }; ///< True for '->', false for '.'.
    uint64_t resolvedOffsetBytes { 0 }; ///< Field byte offset populated by Sema.
    FunctionDecl* resolvedDecl { nullptr }; ///< Resolved operator-> function, if any.
};

/**
 * @brief Array or pointer subscript expression (base[index]).
 */
struct SubscriptExpr : Expr {
    Expr* base { nullptr }; ///< Pointer, array, or span expression.
    Expr* index { nullptr }; ///< Integer index expression.
    std::string resolvedOperatorSymbol; ///< Non-empty when calling overloaded operator[].
    FunctionDecl* resolvedDecl { nullptr }; ///< Resolved overloaded operator[] function, if any.
};

/**
 * @brief Brace initializer list expression ({ e0, e1, ... }).
 */
struct InitListExpr : Expr {
    std::string typeName; ///< Optional explicit aggregate struct type name.
    std::vector<Type> templateArgs; ///< Optional explicit template arguments.
    std::vector<Expr*> elements; ///< Ordered element initializer expressions.
};

/**
 * @brief Direct, qualified, templated, or member function call expression.
 */
struct CallExpr : Expr {
    std::string callee; ///< Target function identifier.
    Expr* calleeExpr { nullptr }; ///< Optional MemberExpr or QualifiedRefExpr target.
    std::vector<Type> templateArgs; ///< Explicit template arguments on call.
    bool hasTemplateArgs { false }; ///< True when call specifies explicit template angle brackets.
    std::vector<Expr*> args; ///< Argument expression list.
    std::string resolvedCallee; ///< Canonical function name resolved by Sema.
    bool hasConstevalValue { false }; ///< True if consteval call folded to constant.
    int64_t constevalValue { 0 }; ///< Constant result when hasConstevalValue is true.
    FunctionDecl* resolvedDecl { nullptr }; ///< Resolved callee overload declaration.
};

/**
 * @brief Local variable declaration statement.
 */
struct VarDeclStmt : Stmt {
    TypeKind type { TypeKind::Int32 }; ///< Legacy Phase 0 scalar type tag.
    std::string name; ///< Variable identifier.
    Expr* initializer { nullptr }; ///< Optional initializer expression.
    Type richType { Type::fromTypeKind(TypeKind::Int32) }; ///< Full C++23 variable type.
    bool isStatic { false }; ///< True for static local declaration.
    bool isConstexpr { false }; ///< True for constexpr declaration.
    std::vector<Expr*> initValues; ///< Optional brace-initializer values.
    FunctionDecl* resolvedDecl { nullptr }; ///< Resolved constructor overload declaration, if any.
};

/**
 * @brief Function return statement.
 */
struct ReturnStmt : Stmt {
    Expr* value { nullptr }; ///< Return value expression, or nullptr for void.
};

/**
 * @brief Coroutine co_return statement.
 */
struct CoReturnStmt : Stmt {
    Expr* value { nullptr }; ///< Optional operand passed to return_value or return_void.
};

/**
 * @brief Coroutine co_yield suspension expression.
 */
struct CoYieldExpr : Expr {
    Expr* value { nullptr }; ///< Yielded operand expression.
};

/**
 * @brief Coroutine co_await suspension expression.
 */
struct CoAwaitExpr : Expr {
    Expr* operand { nullptr }; ///< Awaitable operand expression.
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
 * @brief While loop statement.
 */
struct WhileStmt : Stmt {
    Expr* condition { nullptr }; ///< Loop guard expression.
    Stmt* body { nullptr }; ///< Loop body statement.
};

/**
 * @brief For loop statement.
 */
struct ForStmt : Stmt {
    Stmt* init { nullptr }; ///< Optional initialization statement or declaration.
    Expr* condition { nullptr }; ///< Optional continuation predicate.
    Expr* increment { nullptr }; ///< Optional post-iteration expression.
    Stmt* body { nullptr }; ///< Loop body statement.
};

/**
 * @brief Do-while post-test loop statement.
 */
struct DoWhileStmt : Stmt {
    Stmt* body { nullptr }; ///< Loop body statement executed at least once.
    Expr* condition { nullptr }; ///< Loop continuation condition.
};

/**
 * @brief Single case or default arm inside a switch statement.
 */
struct SwitchCase {
    bool isDefault { false }; ///< True for default label.
    Expr* value { nullptr }; ///< Case constant expression when isDefault is false.
    int64_t evaluatedValue { 0 }; ///< Evaluated constant integer value from Sema.
    std::vector<Stmt*> body; ///< Ordered statements inside this case arm.
};

/**
 * @brief Multi-way branch switch statement.
 */
struct SwitchStmt : Stmt {
    Expr* condition { nullptr }; ///< Switched integral or enum expression.
    std::vector<SwitchCase> cases; ///< Ordered case and default arms.
};

/**
 * @brief Named jump target label statement.
 */
struct LabelStmt : Stmt {
    std::string labelName; ///< Label identifier.
    Stmt* stmt { nullptr }; ///< Labeled statement following colon.
};

/**
 * @brief Unconditional jump statement to a named function label.
 */
struct GotoStmt : Stmt {
    std::string targetLabel; ///< Target label identifier.
};

/**
 * @brief C++11/23 range-based for loop statement.
 */
struct RangeForStmt : Stmt {
    Type varType; ///< Declared loop variable type.
    std::string varName; ///< Loop element variable identifier.
    bool isRef { false }; ///< True when loop variable is a reference.
    Expr* rangeExpr { nullptr }; ///< Iterated range expression.
    Stmt* body { nullptr }; ///< Loop body statement.
    Type elemType; ///< Resolved element type populated by Sema.
    bool hasBeginEnd { false }; ///< True when range uses begin()/end() methods.
    std::string beginCallee; ///< Resolved begin() member symbol.
    std::string endCallee; ///< Resolved end() member symbol.
    bool hasDataSize { false }; ///< True when range uses data()/size() methods.
    std::string dataCallee; ///< Resolved data() member symbol.
    std::string sizeCallee; ///< Resolved size() member symbol.
};

/**
 * @brief Loop break statement.
 */
struct BreakStmt : Stmt {
};

/**
 * @brief Loop continue statement.
 */
struct ContinueStmt : Stmt {
};

/**
 * @brief Inline assembly input or output operand binding.
 */
struct AsmOperand {
    std::string constraint; ///< Constraint string such as "=a", "Nd", or "r".
    Expr* expr { nullptr }; ///< Bound C++ expression.
};

/**
 * @brief Privileged inline assembly statement (asm volatile).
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
 */
struct StaticAssertDecl : Stmt {
    Expr* condition { nullptr }; ///< Constant boolean condition.
    std::string message; ///< Diagnostic message when assertion fails.
};

/**
 * @brief Block statement containing ordered child statements.
 */
struct CompoundStmt : Stmt {
    std::vector<Stmt*> statements; ///< Statements inside this lexical block.
};

/**
 * @brief C++23 if consteval or if not consteval branch statement.
 */
struct IfConstevalStmt : Stmt {
    bool isNegated { false }; ///< True for if not consteval.
    Stmt* constevalBranch { nullptr }; ///< Branch active during constant evaluation.
    Stmt* runtimeBranch { nullptr }; ///< Optional branch active during runtime execution.
};

/**
 * @brief Function parameter descriptor.
 */
struct ParamDecl {
    TypeKind type { TypeKind::Int32 }; ///< Legacy Phase 0 scalar type tag.
    std::string name; ///< Parameter identifier.
    SourceLocation location; ///< Source position of parameter declaration.
    Type richType { Type::fromTypeKind(TypeKind::Int32) }; ///< Full C++23 parameter type.
    bool isExplicitObject { false }; ///< True for C++23 explicit object this parameter.
    bool isPackExpansion { false }; ///< True when parameter declares a function parameter pack.
};

/**
 * @brief Single requirement item inside a C++20/23 requires expression.
 */
struct RequiresRequirement {
    Expr* expr { nullptr }; ///< Candidate expression checked for validity.
    bool hasReturnConstraint { false }; ///< True when compound requirement checks return concept.
    std::string returnConceptName; ///< Target concept name when hasReturnConstraint is true.
};

/**
 * @brief C++20/23 requires expression probing expression validity and concepts.
 */
struct RequiresExpr : Expr {
    std::vector<ParamDecl> params; ///< Optional local parameter declarations.
    std::vector<RequiresRequirement> requirements; ///< Ordered requirement items.
};

/**
 * @brief C++ dynamic_cast<TargetType>(expr) runtime type-checked cast expression.
 */
struct DynamicCastExpr : Expr {
    Type targetType; ///< Target pointer or reference type.
    Expr* expr { nullptr }; ///< Source polymorphic expression.
};

/**
 * @brief C++ typeid(T) or typeid(expr) query returning std::type_info reference.
 */
struct TypeidExpr : Expr {
    bool isType { false }; ///< True when operand is a type specifier.
    Type queryType; ///< Target type when isType is true.
    Expr* queryExpr { nullptr }; ///< Operand expression when isType is false.
};

/**
 * @brief Single catch handler inside a C++ try block.
 */
struct CatchClause {
    bool isCatchAll { false }; ///< True for catch (...).
    Type catchType; ///< Caught exception type.
    std::string varName; ///< Bound handler variable name.
    Stmt* body { nullptr }; ///< Handler body compound statement.
};

/**
 * @brief C++ try statement with ordered exception catch handlers.
 */
struct TryStmt : Stmt {
    Stmt* tryBody { nullptr }; ///< Guarded block statement.
    std::vector<CatchClause> catches; ///< Ordered catch clauses.
};

/**
 * @brief C++ throw expression raising or rethrowing an exception value.
 */
struct ThrowExpr : Expr {
    Expr* value { nullptr }; ///< Thrown expression, or nullptr for rethrow.
    bool isRethrow { false }; ///< True when no operand appears.
};

/**
 * @brief C++ lambda capture-default mode.
 */
enum class CaptureDefault {
    None, ///< No implicit capture default.
    ByValue, ///< Implicit copy capture default [=].
    ByRef ///< Implicit reference capture default [&].
};

/**
 * @brief Single explicit capture item in a lambda introducer.
 */
struct LambdaCapture {
    std::string name; ///< Captured enclosing variable name.
    bool byRef { false }; ///< True for reference capture [&x].
};

/**
 * @brief C++11/23 lambda expression creating an anonymous closure object.
 */
struct LambdaExpr : Expr {
    CaptureDefault captureDefault { CaptureDefault::None }; ///< Implicit capture mode.
    std::vector<LambdaCapture> captures; ///< Explicit capture items.
    std::vector<ParamDecl> params; ///< Lambda parameter declarations.
    bool isMutable { false }; ///< True when mutable specifier is present.
    bool hasExplicitReturnType { false }; ///< True when trailing -> return type exists.
    Type returnType; ///< Explicit or deduced return type.
    CompoundStmt* body { nullptr }; ///< Lambda body block statement.
    std::string synthesizedStructName; ///< Synthesized closure struct name from Sema.
    std::vector<std::string> resolvedCaptureNames; ///< Ordered captured variable names from Sema.
    std::vector<bool> resolvedCaptureByRef; ///< True per resolved capture taken by reference.
};

/**
 * @brief Dynamic heap allocation expression (new T, new T(args), new T[n]).
 */
struct NewExpr : Expr {
    Type allocType; ///< Allocated element or object type.
    std::vector<Expr*> args; ///< Optional constructor or scalar initializer arguments.
    Expr* arrayCount { nullptr }; ///< Element count expression when isArray is true.
    bool isArray { false }; ///< True for array allocation new T[n].
    std::string resolvedCtor; ///< Resolved constructor qualified name, if any.
    FunctionDecl* resolvedCtorDecl { nullptr }; ///< Resolved constructor FunctionDecl pointer.
};

/**
 * @brief Dynamic heap deallocation expression (delete ptr, delete[] ptr).
 */
struct DeleteExpr : Expr {
    Expr* operand { nullptr }; ///< Pointer expression to destroy and release.
    bool isArray { false }; ///< True for array deallocation delete[].
};

/**
 * @brief Constructor member initializer entry (member_(arg)).
 */
struct MemberInit {
    std::string memberName; ///< Target struct field name.
    Expr* value { nullptr }; ///< Initializer expression.
};

/**
 * @brief Top-level or member C++23 function declaration or definition.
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
    bool isInline { false }; ///< True if declared inline.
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
    int32_t vtableSlot { -1 }; ///< Assigned primary vtable slot index, or -1 if non-virtual.
    Expr* requiresClause { nullptr }; ///< Optional trailing requires constraint expression.
    bool isExported { false }; ///< True when declaration is exported from a C++23 module.
    bool isCoroutine { false }; ///< True when body uses co_await, co_yield, or co_return.
    std::string promiseStructName; ///< Qualified coroutine promise_type struct name.
    std::string ownerStruct; ///< Qualified owning struct name for methods.
    std::vector<std::string> scopeNamespaces; ///< Enclosing namespace components.
};

/**
 * @brief Aggregate struct or class data member descriptor.
 */
struct StructField {
    Type type; ///< Field type.
    std::string name; ///< Field identifier.
    Expr* defaultInit { nullptr }; ///< Optional default member initializer.
    uint64_t offsetBytes { 0 }; ///< Computed byte offset inside struct.
};

/**
 * @brief Struct or class declaration with fields, constants, and methods.
 */
struct StructDecl : ASTNode {
    std::string name; ///< Unqualified struct name.
    std::string qualifiedName; ///< Namespace-qualified struct name.
    std::string baseStructName; ///< Optional qualified single-inheritance base class name.
    std::vector<Type> templateSpecArgs; ///< Optional specialization pattern arguments.
    bool isPacked { false }; ///< True when packed attribute is active.
    bool isFinal { false }; ///< True when marked final.
    bool isPolymorphic { false }; ///< True when class owns or inherits a vtable.
    bool isAbstract { false }; ///< True when class retains an unimplemented pure virtual slot.
    bool hasDestructor { false }; ///< True when class, base, or field requires destruction.
    size_t ownFieldStartIndex { 0 }; ///< Index in fields where derived fields begin.
    FunctionDecl* destructor { nullptr }; ///< Complete object destructor declaration, if any.
    std::vector<StructField> fields; ///< Ordered non-static data members.
    std::vector<VarDeclStmt*> staticConstants; ///< Static constexpr member constants.
    std::vector<FunctionDecl*> methods; ///< Member methods and constructors.
    std::vector<FunctionDecl*> vtableMethods; ///< Ordered primary vtable slot dispatch targets.
    uint64_t sizeBytes { 0 }; ///< Total SysV ABI struct size in bytes.
    uint64_t alignBytes { 1 }; ///< Struct alignment requirement in bytes.
    bool isTemplateInstantiation { false }; ///< True for instantiated templates.
    bool isExported { false }; ///< True when declaration is exported from a C++23 module.
};

/**
 * @brief Enumeration declaration (enum or enum class).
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
 */
struct TypeAliasDecl : ASTNode {
    std::string name; ///< Unqualified alias name.
    std::string qualifiedName; ///< Namespace-qualified alias name.
    Type targetType; ///< Aliased target type.
    bool isExported { false }; ///< True when declaration is exported from a C++23 module.
};

/**
 * @brief Namespace-scope or file-scope variable declaration.
 */
struct GlobalVarDecl : ASTNode {
    std::string name; ///< Unqualified variable identifier.
    std::string qualifiedName; ///< Namespace-qualified variable name.
    Type type; ///< Variable type.
    Expr* initializer { nullptr }; ///< Optional scalar initializer.
    std::vector<Expr*> initValues; ///< Optional brace initializer elements.
    bool isStatic { false }; ///< True if internal linkage.
    bool isConstexpr { false }; ///< True if constexpr constant.
    bool isExtern { false }; ///< True if extern declaration without storage.
    bool isExported { false }; ///< True when declaration is exported from a C++23 module.
};

/**
 * @brief Template parameter descriptor (type or non-type parameter).
 */
struct TemplateParam {
    bool isTypeParam { true }; ///< True for typename/class T, false for value param.
    bool isParameterPack { false }; ///< True when template parameter declares a parameter pack.
    Type nonType; ///< Value parameter type when isTypeParam is false.
    std::string name; ///< Parameter identifier.
    bool hasDefault { false }; ///< True when a default template type argument is present.
    Type defaultType; ///< Default template type argument when hasDefault is true.
};

/**
 * @brief C++20/23 concept definition binding a parameter list to a constraint expression.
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
 */
struct TemplateDecl : ASTNode {
    std::string name; ///< Unqualified template identifier.
    std::string qualifiedName; ///< Namespace-qualified template name.
    std::vector<TemplateParam> params; ///< Declared template parameters.
    std::vector<Type> specializationArgs; ///< Specialization pattern arguments.
    std::vector<std::string> specializationKeys; ///< Pattern parameter match keys.
    bool isPartialSpecialization { false }; ///< True for partial specialization.
    bool isExplicitSpecialization { false }; ///< True for template <> specialization.
    Expr* requiresClause { nullptr }; ///< Optional template constraint expression.
    StructDecl* templatedStruct { nullptr }; ///< Wrapped struct template body.
    FunctionDecl* templatedFunction { nullptr }; ///< Wrapped function template body.
    TypeAliasDecl* templatedAlias { nullptr }; ///< Wrapped alias template body.
    GlobalVarDecl* templatedVar { nullptr }; ///< Wrapped variable template body.
    bool isExported { false }; ///< True when declaration is exported from a C++23 module.
    std::vector<std::string> scopeNamespaces; ///< Enclosing namespace components.
};

/**
 * @brief C++20/23 module unit declaration (export module M; or module M;).
 */
struct ModuleDecl : ASTNode {
    std::string moduleName; ///< Dotted module identifier name.
    bool isInterface { false }; ///< True for export module interface unit.
    bool isPartition { false }; ///< True for module partition declaration.
};

/**
 * @brief C++20/23 module import directive ([export] import M;).
 */
struct ImportDecl : ASTNode {
    std::string moduleName; ///< Imported dotted module identifier name.
    bool isExported { false }; ///< True for export import re-export.
};

/**
 * @brief Root AST node representing one translation unit.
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
    std::vector<std::unique_ptr<ASTNode>> synthesizedNodes; ///< AST nodes synthesized by template instantiation.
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
