/**
 * @file ASTStmt.hpp
 * @brief Control-flow, lambda, requires, and memory AST nodes for C++23.
 */
#pragma once

namespace compiler::parse {

/**
 * @brief Expression evaluated as a statement.
 * @satisfies REQ-CPP23-7-01-L07
 */
struct ExprStmt : Stmt {
    Expr* expr { nullptr }; ///< Inner expression.
};

/**
 * @brief Conditional branch statement with optional else branch.
 * @satisfies REQ-CPP23-7-01-L07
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
 * @satisfies REQ-CPP23-7-01-L07
 */
struct WhileStmt : Stmt {
    Expr* condition { nullptr }; ///< Loop guard expression.
    Stmt* body { nullptr }; ///< Loop body statement.
};

/**
 * @brief For loop statement.
 * @satisfies REQ-CPP23-7-01-L07
 */
struct ForStmt : Stmt {
    Stmt* init { nullptr }; ///< Optional initialisation statement or declaration.
    Expr* condition { nullptr }; ///< Optional continuation predicate.
    Expr* increment { nullptr }; ///< Optional post-iteration expression.
    Stmt* body { nullptr }; ///< Loop body statement.
};

/**
 * @brief Do-while post-test loop statement.
 * @satisfies REQ-CPP23-7-01-L07
 */
struct DoWhileStmt : Stmt {
    Stmt* body { nullptr }; ///< Loop body statement executed at least once.
    Expr* condition { nullptr }; ///< Loop continuation condition.
};

/**
 * @brief Single case or default arm inside a switch statement.
 * @satisfies REQ-CPP23-7-01-L07
 */
struct SwitchCase {
    bool isDefault { false }; ///< True for default label.
    Expr* value { nullptr }; ///< Case constant expression when isDefault is false.
    int64_t evaluatedValue { 0 }; ///< Evaluated constant integer value from Sema.
    std::vector<Stmt*> body; ///< Ordered statements inside this case arm.
};

/**
 * @brief Multi-way branch switch statement.
 * @satisfies REQ-CPP23-7-01-L07
 */
struct SwitchStmt : Stmt {
    Stmt* init { nullptr }; ///< Optional init-statement before the condition.
    Expr* condition { nullptr }; ///< Switched integral or enum expression.
    std::vector<Stmt*> leadingStmts; ///< Statements appearing before the first case or default label.
    std::vector<SwitchCase> cases; ///< Ordered case and default arms.
};

/**
 * @brief Named jump target label statement.
 * @satisfies REQ-CPP23-7-01-L08
 */
struct LabelStmt : Stmt {
    std::string labelName; ///< Label identifier.
    Stmt* stmt { nullptr }; ///< Labelled statement following colon.
};

/**
 * @brief Unconditional jump statement to a named function label.
 * @satisfies REQ-CPP23-7-01-L08
 */
struct GotoStmt : Stmt {
    std::string targetLabel; ///< Target label identifier.
};

/**
 * @brief C++11/23 range-based for loop statement.
 * @satisfies REQ-CPP23-7-01-L08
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
    bool iterNeNegated { false }; ///< True when iterNeCallee is operator== and requires negation.
    FunctionDecl* elemConvDecl { nullptr }; ///< Resolved conversion operator from element class to loop variable type.
};

/**
 * @brief C++17/23 structured binding declaration statement.
 * @satisfies REQ-CPP23-7-01-L08
 */
struct StructuredBindingStmt : Stmt {
    Type declType; ///< Auto specifier type with optional qualifiers and reference.
    std::vector<std::string> names; ///< Bound identifier names in bracket order.
    Expr* initializer { nullptr }; ///< Decomposed aggregate or array initialiser expression.
    bool isStatic { false }; ///< True for static structured binding.
    bool isThreadLocal { false }; ///< True for thread_local structured binding.
};

/**
 * @brief Recovery statement node emitted after synchronising past a syntax error.
 * @satisfies REQ-CPP23-7-01-L08
 */
struct ErrorStmt : Stmt {
    std::string detail; ///< Brief parser failure context.
};

/**
 * @brief C++23 [[assume(expr)]] attribute assumption statement.
 * @satisfies REQ-CPP23-7-01-L08
 */
struct AssumeStmt : Stmt {
    Expr* condition { nullptr }; ///< Assumed boolean expression.
};

/**
 * @brief C++ using-declaration or using-directive statement.
 * @satisfies REQ-CPP23-7-01-L08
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
    /// Effective class access specifier for member using-declarations.
    AccessSpecifier access { AccessSpecifier::Public };
};

/**
 * @brief Loop break statement.
 * @satisfies REQ-CPP23-7-01-L08
 */
struct BreakStmt : Stmt { };

/**
 * @brief Loop continue statement.
 * @satisfies REQ-CPP23-7-01-L09
 */
struct ContinueStmt : Stmt { };

/**
 * @brief Inline assembly input or output operand binding.
 * @satisfies REQ-CPP23-7-01-L09
 */
struct AsmOperand {
    std::string constraint; ///< Constraint string such as "=a", "Nd", or "r".
    Expr* expr { nullptr }; ///< Bound C++ expression.
};

/**
 * @brief Privileged inline assembly statement (asm volatile).
 * @satisfies REQ-CPP23-7-01-L09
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
 * @satisfies REQ-CPP23-7-01-L09
 */
struct StaticAssertDecl : Stmt {
    Expr* condition { nullptr }; ///< Constant boolean condition.
    std::string message; ///< Diagnostic message when assertion fails.
    std::vector<std::string> scopeNamespaces; ///< Enclosing namespaces for file-scope static assertion.
};

/**
 * @brief Block statement containing ordered child statements.
 * @satisfies REQ-CPP23-7-01-L09
 */
struct CompoundStmt : Stmt {
    std::vector<Stmt*> statements; ///< Statements inside this lexical block.
    bool isTransparentScope { false }; ///< True for comma-separated declarations sharing parent scope.
};

/**
 * @brief C++23 if consteval or if not consteval branch statement.
 * @satisfies REQ-CPP23-7-01-L09
 */
struct IfConstevalStmt : Stmt {
    bool isNegated { false }; ///< True for if not consteval.
    Stmt* constevalBranch { nullptr }; ///< Branch active during constant evaluation.
    Stmt* runtimeBranch { nullptr }; ///< Optional branch active during runtime execution.
};

/**
 * @brief Function parameter descriptor.
 * @satisfies REQ-CPP23-7-01-L09
 */
struct ParamDecl {
    TypeKind type { TypeKind::Int32 }; ///< Legacy Phase 0 scalar type tag.
    std::string name; ///< Parameter identifier.
    compiler::diag::SourceLocation location; ///< Source position of parameter declaration.
    Type richType { Type::fromTypeKind(TypeKind::Int32) }; ///< Full C++23 parameter type.
    Expr* defaultValue { nullptr }; ///< Optional default argument expression.
    bool isExplicitObject { false }; ///< True for C++23 explicit object this parameter.
    bool isPackExpansion { false }; ///< True when parameter declares a function parameter pack.
    Expr* placeholderConstraint { nullptr }; ///< Optional type-constraint expression for auto parameters.
};

/**
 * @brief Requirement clause flavor inside a C++20/23 requires expression.
 * @satisfies REQ-CPP23-7-01-L10
 */
enum class RequiresRequirementKind {
    Simple, ///< Simple validity check for one expression.
    Type, ///< Type requirement checking typename resolution.
    Compound, ///< Compound check with optional noexcept and return constraint.
    Nested ///< Nested boolean constraint requirement.
};

/**
 * @brief Template parameter descriptor (type, value, or template-template parameter).
 * @satisfies REQ-CPP23-7-01-L10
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
 * @satisfies REQ-CPP23-7-01-L10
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
 * @satisfies REQ-CPP23-7-01-L10
 */
struct RequiresExpr : Expr {
    std::vector<ParamDecl> params; ///< Optional local parameter declarations.
    std::vector<RequiresRequirement> requirements; ///< Ordered requirement items.
    bool cachedResult { false }; ///< Evaluated boolean result cached by Sema.
};

/**
 * @brief C++ dynamic_cast<TargetType>(expr) runtime type-checked cast expression.
 * @satisfies REQ-CPP23-7-01-L10
 */
struct DynamicCastExpr : Expr {
    Type targetType; ///< Target pointer or reference type.
    Expr* expr { nullptr }; ///< Source polymorphic expression.
};

/**
 * @brief C++ typeid(T) or typeid(expr) query returning std::type_info reference.
 * @satisfies REQ-CPP23-7-01-L10
 */
struct TypeidExpr : Expr {
    bool isType { false }; ///< True when operand is a type specifier.
    Type queryType; ///< Target type when isType is true.
    Expr* queryExpr { nullptr }; ///< Operand expression when isType is false.
};

/**
 * @brief Single catch handler inside a C++ try block.
 * @satisfies REQ-CPP23-7-01-L10
 */
struct CatchClause {
    bool isCatchAll { false }; ///< True for catch (...).
    Type catchType; ///< Caught exception type.
    std::string varName; ///< Bound handler variable name.
    Stmt* body { nullptr }; ///< Handler body compound statement.
};

/**
 * @brief C++ try statement with ordered exception catch handlers.
 * @satisfies REQ-CPP23-7-01-L11
 */
struct TryStmt : Stmt {
    Stmt* tryBody { nullptr }; ///< Guarded block statement.
    std::vector<CatchClause> catches; ///< Ordered catch clauses.
};

/**
 * @brief C++ throw expression raising or rethrowing an exception value.
 * @satisfies REQ-CPP23-7-01-L11
 */
struct ThrowExpr : Expr {
    Expr* value { nullptr }; ///< Thrown expression, or nullptr for rethrow.
    bool isRethrow { false }; ///< True when no operand appears.
};

/**
 * @brief C++ lambda capture-default mode.
 * @satisfies REQ-CPP23-7-01-L11
 */
enum class CaptureDefault {
    None, ///< No implicit capture default.
    ByValue, ///< Implicit copy capture default [=].
    ByRef ///< Implicit reference capture default [&].
};

/**
 * @brief Single explicit capture item in a lambda introducer.
 * @satisfies REQ-CPP23-7-01-L11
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
 * @satisfies REQ-CPP23-7-01-L11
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
 * @satisfies REQ-CPP23-7-02-L01
 */
struct NoexceptExpr : Expr {
    Expr* operand { nullptr }; ///< Unevaluated operand expression checked for potential throw.
    bool evaluatedValue { false }; ///< Computed boolean result set by Sema.
};

/**
 * @brief Dynamic heap allocation expression (new T, new T(args), new T[n]).
 * @satisfies REQ-CPP23-7-01-L11
 */
struct NewExpr : Expr {
    Type allocType; ///< Allocated element or object type.
    std::vector<Expr*> args; ///< Optional constructor or scalar initialiser arguments.
    Expr* placementAddr { nullptr }; ///< Optional placement storage pointer for placement new.
    Expr* arrayCount { nullptr }; ///< Element count expression when isArray is true.
    bool isArray { false }; ///< True for array allocation new T[n].
    bool hasValueInit { false }; ///< True for value-initialised new T() or new T[n]().
    std::string resolvedCtor; ///< Optional resolved constructor qualified name.
    FunctionDecl* resolvedCtorDecl { nullptr }; ///< Resolved constructor FunctionDecl pointer.
};

/**
 * @brief Dynamic heap deallocation expression (delete ptr, delete[] ptr).
 * @satisfies REQ-CPP23-7-01-L11
 */
struct DeleteExpr : Expr {
    Expr* operand { nullptr }; ///< Pointer expression to destroy and release.
    bool isArray { false }; ///< True for array deallocation delete[].
};

} // namespace compiler::parse
