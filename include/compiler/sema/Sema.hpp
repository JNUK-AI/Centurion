/**
 * @file Sema.hpp
 * @brief Semantic analyser for types, structs, templates, constexpr, and inline asm.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/parse/AST.hpp"
#include "compiler/sema/ConstEval.hpp"
#include "compiler/sema/Overload.hpp"
#include "compiler/sema/ScopeGraph.hpp"
#include "compiler/target/TargetInfo.hpp"

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace compiler::sema {

/**
 * @brief Validates C++23 static semantics, struct layouts, templates, and constexpr values.
 * @satisfies REQ-ARCH-SEMA-01-L01
 */
class Sema {
public:
    friend class ConstEvalVM;
    template <typename Tag> friend struct SemaAccess;
    /**
     * @brief Construct a semantic analyser for a target configuration.
     * @param target Target ABI and mode configuration.
     * @param diagnostics Diagnostic engine for semantic errors.
     * @satisfies REQ-ARCH-SEMA-01-L01
     */
    Sema(const compiler::target::TargetInfo& target, compiler::diag::DiagnosticsEngine& diagnostics);

    /**
     * @brief Analyse all declarations, templates, assertions, and functions in a translation unit.
     * @param tu Mutable translation unit whose nodes receive resolved types and layouts.
     * @return True when semantic analysis succeeds without errors.
     * @satisfies REQ-ARCH-SEMA-01-L01
     */
    bool analyze(compiler::parse::TranslationUnit* tu);

private:
    /**
     * @brief Recorded signature for a declared free or member function.
     * @satisfies REQ-ARCH-SEMA-01-L01
     */
    struct FunctionSignature {
        compiler::parse::Type returnType; ///< Declared return type.
        std::vector<compiler::parse::Type> paramTypes; ///< Ordered parameter types.
        compiler::parse::LinkageKind linkage; ///< Function linkage specification.
        bool hasBody; ///< True when a definition exists.
        bool isConstexpr; ///< True if declared constexpr.
        bool isMemberMethod; ///< True if bound to a struct instance.
        std::string ownerStruct; ///< Owning struct qualified name.
        compiler::parse::FunctionDecl* decl { nullptr }; ///< Underlying FunctionDecl pointer.
        bool isConstMethod { false }; ///< True when method has a const qualifier.
    };

    /**
     * @brief Resolve type aliases, enums, structs, and template instantiations on a Type.
     * @param type Input Type descriptor.
     * @param scopeNamespaces Active enclosing namespaces for unqualified lookup.
     * @return Fully resolved Type descriptor.
     * @satisfies REQ-ARCH-SEMA-01-L01
     */
    compiler::parse::Type resolveType(compiler::parse::Type type, const std::vector<std::string>& scopeNamespaces);

    /**
     * @brief Instantiate a struct template when required and return its canonical name.
     * @param tmplName Base template name.
     * @param rawArgs Unresolved template arguments.
     * @param scopeNamespaces Active enclosing namespaces.
     * @return Canonical instantiated struct qualified name, or empty on failure.
     * @satisfies REQ-CPP23-13.7.7.3-01-L04
     */
    std::string instantiateStructTemplate(const std::string& tmplName,
        const std::vector<compiler::parse::Type>& rawArgs, const std::vector<std::string>& scopeNamespaces);

    /**
     * @brief Instantiate a function template and register it in active TranslationUnit.
     * @param tmplName Base function template name.
     * @param rawArgs Explicit or deduced template arguments.
     * @param scopeNamespaces Active enclosing namespaces.
     * @param expectedArgCount Expected call argument count for overload selection, or max size_t.
     * @return Canonical instantiated function qualified name, or empty on failure.
     * @satisfies REQ-CPP23-13.7.7.3-01-L04
     */
    std::string instantiateFunctionTemplate(const std::string& tmplName,
        const std::vector<compiler::parse::Type>& rawArgs, const std::vector<std::string>& scopeNamespaces,
        size_t expectedArgCount = static_cast<size_t>(-1));

    /**
     * @brief Compute SysV AMD64 ABI field offsets, size, and alignment for a StructDecl.
     * @param sd Mutable StructDecl to lay out.
     * @return True when layout succeeds.
     * @satisfies REQ-CPP23-11-01-L02
     */
    bool layoutStruct(compiler::parse::StructDecl* sd);

    /**
     * @brief Lay out single-inheritance vtable slots, override checks, and abstract state.
     * @param sd Mutable StructDecl to check and populate.
     * @return True when inheritance and vtable rules pass.
     * @satisfies REQ-CPP23-11-01-L02
     */
    bool layoutPolymorphicClass(compiler::parse::StructDecl* sd);

    /**
     * @brief Verify non-dependent names inside a template definition before instantiation.
     * @param tmpl Template declaration to check under two-phase rules.
     * @return True when all non-dependent names resolve cleanly.
     * @satisfies REQ-CPP23-13.7.7.3-01-L04
     */
    bool checkTemplateDefinitionPhase1(compiler::parse::TemplateDecl* tmpl);

    /**
     * @brief Check if a substituted constraint expression evaluates to true.
     * @param constraint Constraint expression AST node.
     * @param typeBindings Active template type parameter bindings.
     * @param valBindings Active template value parameter bindings.
     * @return True when constraint holds.
     * @satisfies REQ-CPP23-13.7.7.3-01-L04
     */
    bool satisfiesConstraint(const compiler::parse::Expr* constraint,
        const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings);

    /**
     * @brief Test if constraint lhs logically subsumes constraint rhs after normalisation.
     * @param lhs Left candidate requires clause.
     * @param rhs Right candidate requires clause.
     * @return True when lhs subsumes rhs per ISO C++23 §13.7.7.3.
     * @satisfies REQ-CPP23-13.7.7.3-01-L04
     */
    bool subsumesConstraint(const compiler::parse::Expr* lhs, const compiler::parse::Expr* rhs) const;

    /**
     * @brief Instantiate a member template (such as deducing this) for a receiver struct type.
     * @param td Member function template declaration.
     * @param explicitArgs Optional explicit template arguments.
     * @param receiverStruct Qualified name of the receiver struct type.
     * @param isConstReceiver True when receiver expression is const-qualified.
     * @return Canonical instantiated function symbol name, or empty on failure.
     * @satisfies REQ-CPP23-13.7.7.3-01-L04
     */
    std::string instantiateMemberTemplate(compiler::parse::TemplateDecl* td,
        const std::vector<compiler::parse::Type>& explicitArgs, const std::string& receiverStruct,
        bool isConstReceiver);

    /**
     * @brief Check if a name resolves to any class template in active namespaces.
     * @param name Unqualified or qualified template name.
     * @param scopeNamespaces Active enclosing namespace stack.
     * @return True when name identifies a declared class template.
     * @satisfies REQ-CPP23-13.7.7.3-01-L04
     */
    bool isClassTemplateName(const std::string& name, const std::vector<std::string>& scopeNamespaces) const;

    /**
     * @brief Instantiate a variable template reference and cache its constant value.
     * @param qref Qualified reference expression carrying template arguments.
     * @param fullName Resolved variable template qualified name.
     * @return True when qref matched and instantiated a variable template.
     * @satisfies REQ-CPP23-13.7.7.3-01-L05
     */
    bool instantiateVarTemplate(compiler::parse::QualifiedRefExpr* qref, const std::string& fullName);

    /**
     * @brief Resolve, filter, rank, and instantiate function template candidates for a call.
     * @param lookupName Target function template name (updated on namespace resolution).
     * @param explicitArgs Explicit template arguments from call syntax.
     * @param callArgs Analysed call argument expressions.
     * @param outInstDecls Output vector receiving surviving instantiated FunctionDecl pointers.
     * @param outAmbiguous Output flag set true on ambiguous partial ordering or overloads.
     * @param callLoc Optional call-site source location for diagnostics.
     * @param suppressConstraintDiag Suppress constraint diagnostics when non-template overloads exist.
     * @return True when one or more viable specializations were instantiated.
     * @satisfies REQ-CPP23-13.7.7.3-01-L05
     */
    bool resolveFunctionTemplateCall(std::string& lookupName, const std::vector<compiler::parse::Type>& explicitArgs,
        const std::vector<compiler::parse::Expr*>& callArgs, std::vector<compiler::parse::FunctionDecl*>& outInstDecls,
        bool& outAmbiguous, compiler::diag::SourceLocation callLoc = {}, bool suppressConstraintDiag = false);

    /**
     * @brief Deduce class template arguments with explicit deduction guides or constructors.
     * @param tmplName Unspecialized class template identifier.
     * @param ctorArgs Constructor or aggregate initialiser argument expressions.
     * @param scopeNamespaces Active enclosing namespace stack.
     * @return Canonical instantiated struct qualified name, or empty on failure.
     * @satisfies REQ-CPP23-13.7.7.3-01-L05
     */
    std::string deduceClassTemplateArgs(const std::string& tmplName,
        const std::vector<compiler::parse::Expr*>& ctorArgs, const std::vector<std::string>& scopeNamespaces);

    /**
     * @brief Evaluate a concept specialisation expression with active parameter bindings.
     * @param qref Qualified reference naming a concept with template arguments.
     * @param typeBindings Active template type parameter bindings.
     * @param valBindings Active template non-type parameter bindings.
     * @param outResult Output boolean concept satisfaction result.
     * @return True when qref refers to a known concept.
     * @satisfies REQ-CPP23-13.7.7.3-01-L05
     */
    bool evaluateConceptId(const compiler::parse::QualifiedRefExpr* qref,
        const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings, bool& outResult);

    /**
     * @brief Clone an AST expression tree while substituting template bindings into the active TU.
     * @param expr Source expression subtree.
     * @param typeBindings Active type parameter map.
     * @param valBindings Active value parameter map.
     * @return Cloned expression pointer, or nullptr when expr is nullptr.
     * @satisfies REQ-CPP23-13.7.7.3-01-L05
     */
    compiler::parse::Expr* cloneSubstitutedExpr(const compiler::parse::Expr* expr,
        const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings);

    /**
     * @brief Check if derivedStruct inherits publicly from baseStruct.
     * @param derivedStruct Qualified name of derived struct.
     * @param baseStruct Qualified name of candidate base struct.
     * @return True when derivedStruct equals or derives from baseStruct.
     * @satisfies REQ-CPP23-11-01-L02
     */
    bool isDerivedFrom(const std::string& derivedStruct, const std::string& baseStruct) const;

    /**
     * @brief Evaluate a builtin compiler type-trait intrinsic on resolved types.
     * @param kind Selected trait selector.
     * @param lhs Primary resolved operand type.
     * @param rhs Secondary resolved operand type for binary traits.
     * @param extraArgs Additional resolved operands for variadic traits.
     * @return True when the trait predicate holds.
     * @satisfies REQ-CPP23-11-01-L02
     * @satisfies REQ-CPP23-15-02-L19
     */
    bool evaluateTypeTrait(compiler::parse::TypeTraitKind kind, const compiler::parse::Type& lhs,
        const compiler::parse::Type& rhs, const std::vector<compiler::parse::Type>& extraArgs = {});

    /**
     * @brief Compute unique subobject byte offset and effective path access from derived to base.
     * @param derivedStruct Derived class qualified name.
     * @param baseStruct Target base class qualified name.
     * @param outOffset Output byte offset relative to complete object.
     * @param outAmbiguous Output flag set true when multiple non-virtual paths reach baseStruct.
     * @param outAccess Output most restrictive inheritance access along the winning path.
     * @return True when baseStruct is an unambiguous base of derivedStruct.
     * @satisfies REQ-CPP23-11-01-L02
     */
    bool findBaseSubobjectOffset(const std::string& derivedStruct, const std::string& baseStruct, uint64_t& outOffset,
        bool& outAmbiguous, compiler::parse::AccessSpecifier& outAccess) const;

    /**
     * @brief Resolve a non-static data member inside a class and its bases.
     * @param sd Enclosing or receiver class declaration.
     * @param memberName Unqualified field identifier.
     * @param outField Output resolved StructField copy with complete-object offset.
     * @param outAmbiguous Output flag set true when distinct base paths declare memberName.
     * @return True when a single unambiguous member field matches.
     * @satisfies REQ-CPP23-11-01-L02
     */
    bool resolveFieldLookup(const compiler::parse::StructDecl* sd, const std::string& memberName,
        compiler::parse::StructField& outField, bool& outAmbiguous) const;

    /**
     * @brief Test if active function or class context is a friend of ownerStruct.
     * @param ownerStruct Target class granting friendship or owning a member.
     * @return True when friendship or enclosing-class access applies.
     * @satisfies REQ-CPP23-11-01-L02
     */
    bool isFriendOf(const std::string& ownerStruct) const;

    /**
     * @brief Enforce C++ class access control on a member reference or call.
     * @param ownerStruct Declaring struct qualified name.
     * @param access Declared access specifier on the member.
     * @param loc Source location for access-violation diagnostics.
     * @param detail Symbol detail string for diagnostics.
     * @return True when active context can access the member.
     * @satisfies REQ-CPP23-11-01-L03
     */
    bool checkMemberAccess(const std::string& ownerStruct, compiler::parse::AccessSpecifier access,
        compiler::diag::SourceLocation loc, const std::string& detail) const;

    /**
     * @brief Populate Rule of 0/3/5 special-member flags and synthesize inherited constructors.
     * @param sd Struct declaration after method registration.
     * @satisfies REQ-CPP23-11-01-L03
     */
    void declareImplicitSpecialMembers(compiler::parse::StructDecl* sd);

    /**
     * @brief Select a matching overload for a function-address expression.
     * @param expr Candidate expression naming an overloaded function.
     * @param targetType Target function or function-pointer type.
     * @satisfies REQ-CPP23-12-01-L02
     */
    void resolveOverloadedFunctionAddress(compiler::parse::Expr* expr, const compiler::parse::Type& targetType);

    /**
     * @brief Compute inheritance hop distance between derivedStruct and baseStruct.
     * @param derivedStruct Qualified name of derived class or struct.
     * @param baseStruct Qualified name of candidate base class or struct.
     * @return Zero if identical, positive hop distance if derived, or -1 if unrelated.
     * @satisfies REQ-CPP23-11-01-L03
     */
    int inheritanceDepth(const std::string& derivedStruct, const std::string& baseStruct) const;

    /**
     * @brief Build the unified namespace, alias, inline, using, and friend scope graph.
     * @satisfies REQ-CPP23-6.5-01-L05
     */
    void buildScopeGraph();

    /**
     * @brief Collect free function call candidates through qualified, unqualified, using, and ADL rules.
     * @param call Target call expression AST node.
     * @param lookupName Initial callee identifier or qualified name.
     * @param argTypes Evaluated argument types at call site.
     * @param outDecls Output vector receiving unique FunctionDecl candidates.
     * @satisfies REQ-CPP23-6.5-01-L05
     */
    void collectCallCandidates(const compiler::parse::CallExpr* call, const std::string& lookupName,
        const std::vector<compiler::parse::Type>& argTypes,
        std::vector<compiler::parse::FunctionDecl*>& outDecls) const;

    /**
     * @brief Check if a constructor or conversion operator is effectively explicit.
     * @param decl Candidate FunctionDecl pointer.
     * @return True when explicit without condition or when explicit condition evaluates true.
     * @satisfies REQ-CPP23-12.2-01-L03
     */
    bool isExplicitConstructorOrOp(const compiler::parse::FunctionDecl* decl);

    /**
     * @brief Construct an ImplicitConversionSequence from an argument expression to a target parameter type.
     * @param argExpr Optional argument AST expression, or nullptr for synthetic values.
     * @param argType Evaluated argument type descriptor.
     * @param paramType Target parameter type descriptor.
     * @param allowUserDefined True to permit converting constructors and conversion operators.
     * @param allowExplicit True in direct-initialisation contexts where explicit conversions apply.
     * @param isTemplateInst True when the candidate came from function template deduction.
     * @return Computed ImplicitConversionSequence with rank and conversion steps.
     * @satisfies REQ-CPP23-12.2-01-L03
     */
    ImplicitConversionSequence buildICS(compiler::parse::Expr* argExpr, const compiler::parse::Type& argType,
        const compiler::parse::Type& paramType, bool allowUserDefined, bool allowExplicit, bool isTemplateInst);

    /**
     * @brief Select the best viable overload candidate per ISO §12.2.4 rules.
     * @param candidates Mutable vector of built OverloadCandidate records.
     * @param isConstObject True when receiver object is const-qualified.
     * @param loc Source location for ambiguity and deleted diagnostics.
     * @param outAmbiguous Output flag set true when candidates tie or best is deleted.
     * @return Pointer to winning OverloadCandidate inside candidates, or nullptr.
     * @satisfies REQ-CPP23-12.2-01-L03
     */
    const OverloadCandidate* resolveOverloadCandidates(std::vector<OverloadCandidate>& candidates, bool isConstObject,
        compiler::diag::SourceLocation loc, bool& outAmbiguous) const;

    /**
     * @brief Pad missing trailing default arguments and wrap arguments with user-defined conversions.
     * @param call Call expression receiving default arguments and UDC wrappers.
     * @param winner Winning OverloadCandidate with matched conversion sequences.
     * @return True when padded defaults and synthesized conversion calls analyse cleanly.
     * @satisfies REQ-CPP23-12.2-01-L03
     */
    bool applyDefaultArgsAndConversions(compiler::parse::CallExpr* call, const OverloadCandidate& winner);

    /**
     * @brief Resolve overloaded, rewritten, or synthesized binary comparison operators (§12.2.2.3).
     * @param binary Comparison or spaceship BinaryExpr AST node.
     * @return Positive if overloaded/synthesized match succeeded, zero for built-in, negative on error.
     * @satisfies REQ-CPP23-12.2-01-L03
     */
    int resolveBinaryComparison(compiler::parse::BinaryExpr* binary);

    /**
     * @brief Synthesize memberwise AST body for defaulted operator== or operator<=>.
     * @param fn Defaulted comparison method declaration.
     * @param ownerStruct Qualified name of the enclosing struct or class.
     * @return True when synthesis succeeds.
     * @satisfies REQ-CPP23-11-01-L03
     */
    bool synthesizeDefaultedComparison(compiler::parse::FunctionDecl* fn, const std::string& ownerStruct);

    /**
     * @brief Synthesize field-wise assignment body for a defaulted operator=.
     * @param fn Defaulted assignment operator declaration.
     * @param structName Qualified name of the enclosing struct or class.
     * @satisfies REQ-CPP23-11-01-L03
     */
    void synthesizeDefaultedAssign(compiler::parse::FunctionDecl* fn, const std::string& structName);

    /**
     * @brief Clone an AST expression inside the active TranslationUnit arena.
     * @param expr Source expression pointer.
     * @return Deep-cloned expression pointer, or nullptr when expr is nullptr.
     * @satisfies REQ-ARCH-SEMA-01-L01
     */
    compiler::parse::Expr* cloneDefaultArgExpr(compiler::parse::Expr* expr);

    /**
     * @brief Append missing trailing default arguments for a resolved constructor call.
     * @param args Argument vector to pad with cloned default expressions.
     * @param ctorDecl Resolved constructor declaration.
     * @param providedCount Number of arguments already supplied by the caller.
     * @param callLoc Caller source location for source-location builtins.
     * @return True when all appended default arguments analyse without error.
     * @satisfies REQ-ARCH-SEMA-01-L01
     */
    bool appendCtorDefaultArgs(std::vector<compiler::parse::Expr*>& args, const compiler::parse::FunctionDecl* ctorDecl,
        size_t providedCount, compiler::diag::SourceLocation callLoc);

    /**
     * @brief Materialize a user-defined converting constructor or conversion operator for one operand.
     * @param operand Operand expression pointer to wrap when conversion is required.
     * @param paramType Target parameter type of the resolved callee.
     * @param isTemplateInstantiation True when callee is a template instantiation.
     * @param allowExplicit Permit explicit operators for direct initialisation.
     * @return True when conversion succeeded or was not needed.
     * @satisfies REQ-ARCH-SEMA-01-L02
     */
    bool materializeOperandConversion(compiler::parse::Expr*& operand, const compiler::parse::Type& paramType,
        bool isTemplateInstantiation, bool allowExplicit = false);

    /**
     * @brief Propagate an aggregate element type into nested braced-init-lists and converting constructors.
     * @param elem Element expression pointer to update in place.
     * @param targetT Expected element or field type.
     * @return True when coercion succeeded or was not needed.
     * @satisfies REQ-ARCH-SEMA-01-L02
     */
    bool coerceAggregateElem(compiler::parse::Expr*& elem, const compiler::parse::Type& targetT);

    /**
     * @brief Compute byte size and alignment of any resolved Type under LP64.
     * @param type Resolved Type descriptor.
     * @return Pair of {sizeBytes, alignBytes}.
     * @satisfies REQ-ARCH-SEMA-01-L02
     */
    std::pair<uint64_t, uint64_t> typeSizeAndAlign(const compiler::parse::Type& type) const;

    /**
     * @brief Evaluate an integral or boolean constant expression at compile time.
     * @param expr Expression AST node.
     * @param outValue Evaluated signed 64-bit value.
     * @param env Optional parameter bindings for constexpr function evaluation.
     * @return True if expr is a valid compile-time constant expression.
     * @satisfies REQ-CPP23-7.7-01-L10
     */
    bool evalConstExpr(
        compiler::parse::Expr* expr, int64_t& outValue, const std::unordered_map<std::string, int64_t>* env = nullptr);

    /**
     * @brief Evaluate any scalar, float, pointer, struct, union, or array constant expression.
     * @param expr Expression AST node.
     * @param outValue Evaluated APValue result.
     * @param env Optional scalar parameter bindings.
     * @return True if expr is a valid compile-time constant expression.
     * @satisfies REQ-CPP23-7.7-01-L10
     */
    bool evalConstValue(
        compiler::parse::Expr* expr, APValue& outValue, const std::unordered_map<std::string, int64_t>* env = nullptr);

    /**
     * @brief Evaluate a constexpr or constinit variable initialisation into an APValue.
     * @param varType Declared variable type.
     * @param initialiser Optional copy-initialiser expression.
     * @param initValues Optional brace-initialiser element expressions.
     * @param ctorDecl Optional resolved constructor declaration.
     * @param outValue Evaluated APValue representing the initialised variable.
     * @param zeroInitDefault True to zero-initialise scalar or aggregate storage when no initialiser is given.
     * @return True when constant initialisation succeeds without undefined behaviour.
     * @satisfies REQ-CPP23-7.7-03-L09
     */
    bool evalConstVarInit(const compiler::parse::Type& varType, compiler::parse::Expr* initialiser,
        const std::vector<compiler::parse::Expr*>& initValues, compiler::parse::FunctionDecl* ctorDecl,
        APValue& outValue, bool zeroInitDefault = false);

    /**
     * @brief Analyse one function definition body.
     * @param func Function declaration to analyse.
     * @return True when function semantics pass.
     * @satisfies REQ-ARCH-SEMA-01-L02
     */
    bool analyzeFunction(compiler::parse::FunctionDecl* func);

    /**
     * @brief Analyse one statement in the active lexical scope stack.
     * @param stmt Statement node.
     * @param expectedReturn Return type of the enclosing function.
     * @param outAlwaysReturns Set to true when all paths return.
     * @return True when statement semantics pass.
     * @satisfies REQ-ARCH-SEMA-01-L02
     */
    bool analyzeStmt(compiler::parse::Stmt* stmt, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns);

    /**
     * @brief Analyse and type-check an expression node.
     * @param expr Expression node.
     * @return True when expression semantics pass.
     * @satisfies REQ-ARCH-SEMA-01-L02
     */
    bool analyzeExpr(compiler::parse::Expr* expr);

    /**
     * @brief Look up a local variable, parameter, or global in active scopes.
     * @param name Identifier to find.
     * @param outType Output parameter receiving the variable type.
     * @return True if found in an active scope or global table.
     * @satisfies REQ-ARCH-SEMA-01-L02
     */
    bool lookupVar(const std::string& name, compiler::parse::Type& outType) const;

    /**
     * @brief Look up a constant integer value (enum, static constexpr, or global constexpr).
     * @param qualifiedName Candidate qualified or unqualified constant name.
     * @param outValue Output constant value.
     * @return True if found.
     * @satisfies REQ-ARCH-SEMA-01-L03
     */
    bool lookupConstant(const std::string& qualifiedName, int64_t& outValue) const;

    /**
     * @brief Invoke member operator bool when an expression has a struct type with contextual bool conversion.
     * @param expr Mutable expression pointer replaced with a synthesized operator bool call on match.
     * @return True if converted or no conversion needed; false on ambiguity.
     * @satisfies REQ-ARCH-SEMA-01-L03
     */
    bool convertToBoolIfStruct(compiler::parse::Expr*& expr);

    /**
     * @brief Rank one argument type against one parameter type under ISO conversion rules.
     * @param arg Source argument expression type.
     * @param param Target parameter type.
     * @return Conversion rank 0 (exact), 1 (promotion), 2 (conversion), or -1 (incompatible).
     * @satisfies REQ-CPP23-12.2-01-L03
     */
    int rankConversion(const compiler::parse::Type& arg, const compiler::parse::Type& param);

    /**
     * @brief Preserve argument expressions for literal-sensitive overload ranking.
     * @satisfies REQ-CPP23-12.2-01-L03
     */
    struct OverloadArgs {
        const std::vector<compiler::parse::Type>& types; ///< Types after deduction.
        const std::vector<compiler::parse::Expr*>* expressions; ///< Optional call operands.
    };

    /**
     * @brief Rank candidates with access to the original arguments.
     * @param key Overload name.
     * @param args Argument types and optional expressions.
     * @param isConstObject True for a constant receiver.
     * @param loc Diagnostic location.
     * @param outAmbiguous Set on a tie.
     * @return Selected signature or null.
     * @satisfies REQ-CPP23-12.2-01-L03
     */
    const FunctionSignature* resolveWithOperands(const std::string& key, const OverloadArgs& args, bool isConstObject,
        compiler::diag::SourceLocation loc, bool& outAmbiguous);

    /**
     * @brief Select the best overload candidate for an argument type list.
     * @param key Qualified overload set key.
     * @param argTypes Evaluated argument types at the call site.
     * @param isConstObject True when the receiver object is const-qualified.
     * @param loc Source location for ambiguity diagnostics.
     * @param outAmbiguous Output flag set true when two candidates tie.
     * @return Best matching FunctionSignature pointer, or nullptr for no match.
     * @satisfies REQ-CPP23-12.2-01-L03
     */
    const FunctionSignature* resolveOverload(const std::string& key, const std::vector<compiler::parse::Type>& argTypes,
        bool isConstObject, compiler::diag::SourceLocation loc, bool& outAmbiguous);

    /**
     * @brief Synthesize an anonymous closure struct and operator() method for a lambda.
     * @param lambda Parsed LambdaExpr AST node to populate.
     * @return True when closure synthesis and body analysis succeed.
     * @satisfies REQ-ARCH-SEMA-01-L03
     */
    bool synthesizeLambdaClosure(compiler::parse::LambdaExpr* lambda);

    /**
     * @brief Check if a local variable declaration has non-vacuous initialisation.
     * @param vd Variable declaration statement to inspect.
     * @return True when jumping past @p vd violates ISO initialisation rules.
     * @satisfies REQ-CPP23-8-01-L04
     */
    bool varDeclHasNonVacuousInit(const compiler::parse::VarDeclStmt* vd) const;

    /**
     * @brief Check all goto jumps in a function body for initialisation bypass.
     * @param body Analysed function compound statement.
     * @return True when no goto bypasses non-vacuous initialisation or enters try/catch.
     * @satisfies REQ-CPP23-8-01-L04
     */
    bool checkGotoInitBypass(const compiler::parse::CompoundStmt* body);

    const compiler::target::TargetInfo& target_; ///< Target configuration.
    compiler::diag::DiagnosticsEngine& diagnostics_; ///< Diagnostic output engine.
    compiler::parse::TranslationUnit* tu_ { nullptr }; ///< Active translation unit for instantiations.
    std::unordered_map<std::string, FunctionSignature> functions_; ///< Function symbol table.
    std::unordered_map<std::string, std::vector<FunctionSignature>>
        overloads_; ///< Overload candidate lists keyed by qualified name.
    std::unordered_map<std::string, compiler::parse::Type> globals_; ///< Global variable types.
    std::unordered_map<std::string, int64_t> constants_; ///< Constexpr and enum integer values.
    std::unordered_map<std::string, std::string>
        unscopedEnumeratorOwners_; ///< Maps unscoped enumerator keys to owning enum qualified names.
    std::unordered_map<std::string, APValue> constValues_; ///< Global and static constexpr object values.
    std::unordered_map<std::string, APValue>
        nttpValues_; ///< Evaluated floating-point and structural class NTTP values.
    mutable std::unordered_map<std::string, bool>
        constraintSatisfactionCache_; ///< Memoized constraint satisfaction results.
    std::vector<std::unordered_map<std::string, APValue>> localConstValues_; ///< Scoped local constexpr object values.
    std::unordered_map<std::string, compiler::parse::Type> aliases_; ///< Type alias definitions.
    std::unordered_map<std::string, compiler::parse::TypeAliasDecl*>
        pendingAliases_; ///< Deferred template-id aliases eligible for on-demand resolution.
    std::unordered_map<std::string, compiler::parse::StructDecl*> structs_; ///< Struct definitions by qualified name.
    std::unordered_map<std::string, compiler::parse::EnumDecl*> enums_; ///< Enum definitions by qualified name.
    std::unordered_map<std::string, compiler::parse::ConceptDecl*>
        concepts_; ///< Concept definitions by qualified name.
    std::vector<compiler::parse::TemplateDecl*> templates_; ///< Registered template declarations.
    size_t indexedFuncTemplateCount_ { 0u }; ///< Number of templates_ entries indexed in funcTemplatesByName_.
    std::unordered_map<std::string, std::vector<compiler::parse::TemplateDecl*>>
        funcTemplatesByName_; ///< Function templates indexed by name and qualifiedName.
    std::vector<std::unordered_map<std::string, compiler::parse::Type>> scopes_; ///< Lexical variable scopes.
    std::vector<std::vector<const compiler::parse::UsingDecl*>>
        blockUsings_; ///< Block-local using declarations per lexical block.
    ScopeGraph scopeGraph_; ///< Hierarchical namespace, inline, alias, using, and friend graph.
    std::vector<std::string> activeNamespaces_; ///< Enclosing namespaces of current function.
    compiler::diag::SourceLocation assertionSite_ {}; ///< Point of lookup in a namespace assertion.
    std::string activeStruct_; ///< Enclosing struct qualified name inside a member method.
    std::string activeFunction_; ///< Enclosing function qualified name during analysis.
    /// Enclosing function declaration during body analysis.
    compiler::parse::FunctionDecl* activeFuncDecl_ { nullptr };
    int loopDepth_ { 0 }; ///< Current loop nesting depth for break/continue validation.
    int switchDepth_ { 0 }; ///< Current switch nesting depth for break validation.
    uint32_t templateInstantiationDepth_ { 0u }; ///< Active recursive template instantiation depth.
    uint32_t typeTraitDepth_ { 0u }; ///< Active recursive type trait evaluation depth.
    bool typeTraitInUserDefined_ { false }; ///< True while testing a user-defined conversion inside a type trait.
    uint32_t constraintEvalDepth_ { 0u }; ///< Active recursive constraint satisfaction depth.
    std::unordered_set<std::string> activeConstraints_; ///< Active constraint keys under evaluation.
    std::unordered_set<std::string> functionLabels_; ///< Declared goto labels in active function.
    bool inConstEvalContext_ { false }; ///< True inside consteval or if-consteval blocks.
    bool inUnevaluatedContext_ { false }; ///< True inside unevaluated operands such as sizeof.
    std::unordered_map<const compiler::parse::StructDecl*, bool> laidOutStructs_; ///< Struct layout completion cache.
    std::unordered_map<const compiler::parse::StructDecl*, std::vector<compiler::parse::StructField>>
        declaredOwnFields_; ///< Declared non-inherited fields saved before flattening.
    std::unordered_set<const compiler::parse::StructDecl*>
        instantiatingStructs_; ///< Template instantiations whose fields are still being assembled.
    std::unordered_map<const compiler::parse::StructDecl*, std::vector<compiler::parse::StructDecl*>>
        deferredRelayoutDependents_; ///< Derived classes awaiting base instantiation completion.
    uint64_t lambdaCounter_ { 0 }; ///< Monotonic counter for unique closure struct names.
    std::unordered_set<compiler::parse::FunctionDecl*>
        analyzedFunctions_; ///< Guard preventing duplicate function analysis.
    compiler::parse::Type* activeDeducedReturn_ { nullptr }; ///< Active deduced return type sink for auto lambdas.
};

} // namespace compiler::sema
