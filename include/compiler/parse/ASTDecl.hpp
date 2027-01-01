/**
 * @file ASTDecl.hpp
 * @brief Declaration, TranslationUnit, and ASTContext node definitions for C++23.
 */
#pragma once

namespace compiler::parse {

/**
 * @brief Constructor member initialiser entry (member_(arg)).
 * @satisfies REQ-CPP23-7-01-L12
 */
struct MemberInit {
    std::string memberName; ///< Target struct field or base class name.
    Expr* value { nullptr }; ///< Initialiser expression for single-argument forms.
    std::vector<Expr*> args; ///< Argument expressions for base or delegating initializers.
    bool isPackExpansion { false }; ///< True when mem-initialiser ends with ellipsis.
    FunctionDecl* resolvedCtorDecl { nullptr }; ///< Resolved base or member constructor selected by Sema.
};

/**
 * @brief Top-level or member C++23 function declaration or definition.
 * @satisfies REQ-CPP23-7-01-L12
 */
struct FunctionDecl : ASTNode {
    std::string name; ///< Unqualified function identifier.
    std::string qualifiedName; ///< Namespace and class qualified function name.
    TypeKind returnType { TypeKind::Int32 }; ///< Legacy Phase 0 return type tag.
    Type returnRichType { Type::fromTypeKind(TypeKind::Int32) }; ///< Full C++23 return type.
    LinkageKind linkage { LinkageKind::CPlusPlus }; ///< Linkage specification.
    std::vector<ParamDecl> params; ///< Ordered parameter list.
    std::vector<MemberInit> memberInits; ///< Constructor member initializers.
    CompoundStmt* body { nullptr }; ///< Function body, or nullptr for a forward declaration.
    bool isDeclarationOnly { false }; ///< True for prototype without body.
    bool isDeleted { false }; ///< True if function is marked deleted.
    bool isDefaulted { false }; ///< True if function is marked defaulted.
    bool isOutOfLineDefaulted { false }; ///< True when explicitly defaulted outside the class definition.
    bool isInline { false }; ///< True if declared inline.
    bool isWeak { false }; ///< True if declared with __attribute__((weak)).
    bool isNoReturn { false }; ///< True if declared with noreturn attribute.
    bool isNoDiscard { false }; ///< True if declared with [[nodiscard]].
    bool isDeprecated { false }; ///< True if declared with [[deprecated]].
    /**
     * @brief True when declared with GNU or standard no_stack_protector attribute.
     * @satisfies REQ-CPP23-9.12-01-L01
     */
    bool noStackProtector { false };
    /**
     * @brief True when hidden symbol visibility applies via pragma or attribute.
     * @satisfies REQ-ARCH-VIS-01-L02
     */
    bool isHiddenVisibility { false };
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
    int32_t vtableSlot { -1 }; ///< Assigned primary vtable slot index, or -1 for non-virtual methods.
    Expr* requiresClause { nullptr }; ///< Optional trailing requires constraint expression.
    bool isExported { false }; ///< True when declaration is exported from a C++23 module.
    bool isExplicitInstantiation { false }; ///< True when explicitly instantiated in this translation unit.
    bool isOdrUsed { false }; ///< True when referenced in an evaluated context requiring definition.
    bool isAnalyzed { false }; ///< True after Sema analyses the function body.
    uint32_t templateDefFileId { 0 }; ///< Source file identifier of originating template definition.
    uint32_t templateDefOffset { 0 }; ///< Byte offset of originating template definition for two-phase lookup.
    bool isCoroutine { false }; ///< True when body uses co_await, co_yield, or co_return.
    std::string promiseStructName; ///< Qualified coroutine promise_type struct name.
    std::string ownerStruct; ///< Qualified owning struct name for methods.
    std::vector<std::string> scopeNamespaces; ///< Enclosing namespace components.
};

/**
 * @brief Aggregate struct or class data member descriptor.
 * @satisfies REQ-CPP23-7-01-L12
 */
struct StructField {
    Type type; ///< Field type.
    std::string name; ///< Field identifier.
    std::string ownerStruct; ///< Qualified owning struct name for access checks.
    Expr* defaultInit { nullptr }; ///< Optional default member initialiser.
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
 * @satisfies REQ-CPP23-7-01-L12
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
 * @satisfies REQ-CPP23-7-01-L12
 */
struct StructDecl : ASTNode {
    std::string name; ///< Unqualified struct name.
    std::string qualifiedName; ///< Namespace-qualified struct name.
    std::string baseStructName; ///< Optional qualified single-inheritance base class name.
    std::vector<BaseClassSpec> bases; ///< Ordered base-class inheritance list.
    std::vector<std::string> friendDecls; ///< Declared friend type or function names.
    std::vector<FunctionDecl*> friendFunctions; ///< Friend function declarations and definitions inside this class.
    std::vector<UsingDecl*> memberUsings; ///< Member using declarations that import base class members.
    std::vector<Type> templateSpecArgs; ///< Optional specialisation pattern arguments.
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
    FunctionDecl* destructor { nullptr }; ///< Optional complete object destructor declaration.
    std::vector<StructField> fields; ///< Ordered non-static data members.
    std::vector<VarDeclStmt*> staticConstants; ///< Static constexpr member constants.
    std::vector<StaticAssertDecl*> staticAsserts; ///< Class-scope static_assert declarations.
    std::vector<FunctionDecl*> methods; ///< Member methods and constructors.
    std::vector<FunctionDecl*> vtableMethods; ///< Ordered primary vtable slot dispatch targets.
    std::vector<BaseSubobjectInfo> baseSubobjects; ///< All non-virtual base subobjects with byte offsets.
    std::vector<BaseSubobjectInfo> virtualBases; ///< Deduplicated virtual base subobjects in pre-order.
    std::vector<std::vector<FunctionDecl*>> secondaryVtables; ///< Secondary vtable method tables for non-primary bases.
    std::vector<std::pair<std::string, uint64_t>>
        vbaseOffsetEntries; ///< Virtual base offsets stored for vtable emission.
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
 * @satisfies REQ-CPP23-7-01-L12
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
 * @satisfies REQ-CPP23-7-01-L12
 */
struct TypeAliasDecl : ASTNode {
    std::string name; ///< Unqualified alias name.
    std::string qualifiedName; ///< Namespace-qualified alias name.
    Type targetType; ///< Aliased target type.
    bool isExported { false }; ///< True when declaration is exported from a C++23 module.
};

/**
 * @brief Namespace-scope or file-scope variable declaration.
 * @satisfies REQ-CPP23-7-01-L13
 */
struct GlobalVarDecl : ASTNode {
    std::string name; ///< Unqualified variable identifier.
    std::string qualifiedName; ///< Namespace-qualified variable name.
    Type type; ///< Variable type.
    Expr* initializer { nullptr }; ///< Optional scalar initialiser.
    std::vector<Expr*> initValues; ///< Optional brace initialiser elements.
    std::vector<std::string> initDesignators; ///< Optional per-element designated field names.
    bool hasBraceInit { false }; ///< True when declared with a brace-initialiser list.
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
    /**
     * @brief True when hidden symbol visibility applies via pragma or attribute.
     * @satisfies REQ-ARCH-VIS-01-L02
     */
    bool isHiddenVisibility { false };
    FunctionDecl* resolvedCtorDecl { nullptr }; ///< Resolved constructor declaration for global object initialisation.
    std::vector<uint8_t> constInitBytes; ///< Pre-evaluated static constant initialisation bytes (ISO §6.9.3.2).
    bool hasConstInitBytes { false }; ///< True when constInitBytes holds the complete static object image.
};

/**
 * @brief C++20/23 concept definition binding a parameter list to a constraint expression.
 * @satisfies REQ-CPP23-7-01-L13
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
 * @brief Template declaration, partial specialisation, or explicit specialisation.
 * @satisfies REQ-CPP23-7-01-L13
 */
struct TemplateDecl : ASTNode {
    std::string name; ///< Unqualified template identifier.
    std::string qualifiedName; ///< Namespace-qualified template name.
    std::vector<TemplateParam> params; ///< Declared template parameters.
    std::vector<Type> specializationArgs; ///< Specialisation pattern arguments.
    std::vector<std::string> specializationKeys; ///< Pattern parameter match keys.
    bool isPartialSpecialization { false }; ///< True for partial specialisation.
    bool isExplicitSpecialization { false }; ///< True for template <> specialisation.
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
 * @satisfies REQ-CPP23-7-01-L13
 */
struct DeductionGuideDecl : ASTNode {
    std::string name; ///< Unqualified target class template name.
    std::string qualifiedName; ///< Namespace-qualified target template name.
    std::vector<TemplateParam> templateParams; ///< Guide template parameter list.
    std::vector<ParamDecl> params; ///< Guide constructor parameter list.
    Type targetType; ///< Deduced specialisation target type after arrow.
    bool isExplicit { false }; ///< True when explicit specifier applies to the guide.
    Expr* requiresClause { nullptr }; ///< Optional guide constraint expression.
    std::vector<std::string> scopeNamespaces; ///< Enclosing namespace components.
};

/**
 * @brief C++20/23 module unit declaration (export module M; or module M;).
 * @satisfies REQ-CPP23-7-01-L13
 */
struct ModuleDecl : ASTNode {
    std::string moduleName; ///< Dotted module identifier name with optional :partition suffix.
    std::string partitionName; ///< Partition identifier when isPartition is true.
    bool isInterface { false }; ///< True for export module interface unit.
    bool isPartition { false }; ///< True for module partition declaration.
    bool hasGlobalFragment { false }; ///< True when unit begins with global module fragment.
    bool hasPrivateFragment { false }; ///< True when unit contains private module fragment.
};

/**
 * @brief C++20/23 module import directive ([export] import M;).
 * @satisfies REQ-CPP23-7-01-L13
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
 * @satisfies REQ-CPP23-13.7-01-L07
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
 * @satisfies REQ-CPP23-7-01-L13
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
 * @satisfies REQ-CPP23-7-01-L14
 */
class ASTContext {
public:
    /**
     * @brief Allocate and construct an AST node inside the context arena.
     * @tparam T Concrete ASTNode subclass to construct.
     * @tparam Args Constructor argument types.
     * @param args Constructor arguments forwarded to T.
     * @return Non-owning raw pointer valid for the lifetime of ASTContext.
     * @satisfies REQ-CPP23-7-01-L14
     */
    template <typename T, typename... Args> T* create(Args&&... args)
    {
        auto node = std::make_unique<T>(std::forward<Args>(args)...);
        T* raw    = node.get();
        nodes_.push_back(std::move(node));
        return raw;
    }

    /**
     * @brief Return the total number of AST nodes allocated in this context.
     * @return Count of owned AST nodes.
     * @satisfies REQ-CPP23-7-01-L14
     */
    size_t nodeCount() const;

    /**
     * @brief Return mutable reference to the owned canonical TypeSystem.
     * @return Mutable TypeSystem reference.
     * @satisfies REQ-CPP23-7-01-L14
     */
    TypeSystem& types();

    /**
     * @brief Return constant reference to the owned canonical TypeSystem.
     * @return Constant TypeSystem reference.
     * @satisfies REQ-CPP23-7-01-L14
     */
    const TypeSystem& types() const;

private:
    std::vector<std::unique_ptr<ASTNode>> nodes_; ///< Owned AST node storage.
    TypeSystem types_; ///< Owned canonical recursive type arena.
};

} // namespace compiler::parse
