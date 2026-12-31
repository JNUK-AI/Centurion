/**
 * @file Parser.hpp
 * @brief Recursive-descent C++23 parser producing an AST.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/lex/Token.hpp"
#include "compiler/parse/AST.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace compiler::parse {

struct TemplateDeclSpecs;

/**
 * @brief Parses a token vector into an AST TranslationUnit.
 * @satisfies REQ-CPP23-7-01-L16
 */
class Parser {
public:
    template <typename Tag> friend struct ParserAccess;
    /**
     * @brief Kind of one component inside a C++23 declarator chain.
     * @satisfies REQ-CPP23-7-01-L16
     */
    enum class DeclaratorChunkKind {
        Pointer, ///< Pointer declarator operator '*'.
        LValueRef, ///< Lvalue reference declarator operator '&'.
        RValueRef, ///< Rvalue reference declarator operator '&&'.
        MemberPointer, ///< Pointer-to-member declarator operator 'Class::*'.
        Array, ///< Array bound suffix '[N]' or '[]'.
        Function ///< Function parameter suffix '(params...)'.
    };

    /**
     * @brief Single parsed declarator modifier in outer-to-inner build order.
     * @satisfies REQ-CPP23-7-01-L16
     */
    struct DeclaratorChunk {
        DeclaratorChunkKind kind { DeclaratorChunkKind::Pointer }; ///< Modifier kind.
        CVQualifiers quals; ///< Top-level or method cv-qualifiers.
        std::string memberClass; ///< Owning class name for MemberPointer chunks.
        uint64_t arrayLength { 0 }; ///< Fixed element count for Array chunks.
        std::string arrayLengthParam; ///< Symbolic template parameter array length name.
        Expr* arrayLengthExpr { nullptr }; ///< Unevaluated constant-expression array bound.
        std::vector<ParamDecl> params; ///< Parsed parameters for Function chunks.
        bool isVariadic { false }; ///< True if function parameter list ends in '...'.
        bool isNoexcept { false }; ///< True if function chunk specifies noexcept.
        Expr* noexceptExpr { nullptr }; ///< Optional conditional noexcept(expr) operand.
        RefQualifier refQual { RefQualifier::None }; ///< Ref-qualifier for Function chunks.
        bool hasTrailingReturn { false }; ///< True if trailing -> return type appeared.
        Type trailingReturn; ///< Parsed trailing return type when present.
    };

    /**
     * @brief Construct a parser over a token sequence.
     * @param tokens Token stream produced by Lexer.
     * @param context Arena allocator for AST nodes.
     * @param diagnostics Diagnostic engine for syntax errors.
     * @satisfies REQ-CPP23-7-01-L16
     */
    Parser(const std::vector<compiler::lex::Token>& tokens, ASTContext& context,
        compiler::diag::DiagnosticsEngine& diagnostics);

    /**
     * @brief Parse the complete translation unit.
     * @return Parsed TranslationUnit, or nullptr on fatal syntax error.
     * @satisfies REQ-CPP23-7-01-L16
     */
    TranslationUnit* parseTranslationUnit();

private:
    /**
     * @brief Parse one declaration inside global or namespace scope.
     * @param tu Output translation unit receiving parsed declarations.
     * @param defaultLinkage Enclosing linkage (CPlusPlus or ExternC).
     * @return True on success.
     * @satisfies REQ-CPP23-7-01-L16
     */
    bool parseTopLevelItem(TranslationUnit* tu, LinkageKind defaultLinkage);

    /**
     * @brief Parse a namespace block, inline namespace, or namespace alias.
     * @param tu Output translation unit.
     * @param isInline True when preceded by the inline keyword.
     * @return True on success.
     * @satisfies REQ-CPP23-7-01-L16
     */
    bool parseNamespaceDecl(TranslationUnit* tu, bool isInline = false);

    /**
     * @brief Parse a template declaration or specialisation.
     * @param tu Output translation unit.
     * @param enclosingStructName Enclosing struct name when parsing inside a class body.
     * @return True on success.
     * @satisfies REQ-CPP23-7-01-L17
     */
    bool parseTemplateDecl(TranslationUnit* tu, const std::string& enclosingStructName = "");

    /**
     * @brief Parse an explicit template instantiation definition or extern declaration.
     * @param tu Output translation unit.
     * @param isExtern True when preceded by extern keyword.
     * @return True on success.
     * @satisfies REQ-CPP23-13.7-01-L08
     */
    bool parseExplicitInstantiation(TranslationUnit* tu, bool isExtern);

    /**
     * @brief Parse a template parameter list enclosed in angle brackets.
     * @param outParams Output parsed template parameters.
     * @param outLocalTypeNames Output registered temporary type parameter names.
     * @param outImplicitConstraint Optional output shorthand concept constraint expression.
     * @return True on success.
     * @satisfies REQ-CPP23-7-01-L17
     */
    bool parseTemplateParamList(std::vector<TemplateParam>& outParams, std::vector<std::string>& outLocalTypeNames,
        Expr** outImplicitConstraint = nullptr);

    /**
     * @brief Parse a struct, class, or union definition or forward declaration.
     * @param isClass True when introduced by keyword class.
     * @param isUnion True when introduced by keyword union.
     * @param expectTrailingSemicolon True to consume a trailing semicolon.
     * @return Parsed StructDecl, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L17
     */
    StructDecl* parseStructDecl(bool isClass, bool isUnion = false, bool expectTrailingSemicolon = true);

    /**
     * @brief Parse a using-declaration, using-directive, or using type alias.
     * @param tu Output translation unit, or nullptr for local/class scope.
     * @param allowAlias True to accept using Alias = Type; declarations.
     * @param outAlias Optional output TypeAliasDecl when alias syntax was parsed.
     * @param outUsing Optional output UsingDecl when declaration or directive was parsed.
     * @return True on success.
     * @satisfies REQ-CPP23-7-01-L17
     */
    bool parseUsingDeclOrAlias(
        TranslationUnit* tu, bool allowAlias, TypeAliasDecl** outAlias = nullptr, UsingDecl** outUsing = nullptr);

    /**
     * @brief Parse an enum or enum class declaration.
     * @param expectTrailingSemicolon True to consume a trailing semicolon.
     * @return Parsed EnumDecl, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L17
     */
    EnumDecl* parseEnumDecl(bool expectTrailingSemicolon = true);

    /**
     * @brief Parse a using type alias declaration.
     * @return Parsed TypeAliasDecl, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L17
     */
    TypeAliasDecl* parseUsingAlias();

    /**
     * @brief Parse a typedef declaration.
     * @param tu Optional translation unit receiving inline tag definitions.
     * @return Parsed TypeAliasDecl, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L17
     */
    TypeAliasDecl* parseTypedefDecl(TranslationUnit* tu = nullptr);

    /**
     * @brief Parse a static_assert declaration.
     * @return Parsed StaticAssertDecl, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L18
     */
    StaticAssertDecl* parseStaticAssert();

    /**
     * @brief Parse a function or variable declaration at top-level or namespace scope.
     * @param tu Output translation unit.
     * @param linkage Linkage specification.
     * @param specs Leading declaration specifiers.
     * @param isExtern True if extern specifier appeared.
     * @param outVarSpecArgs Optional output vector for variable template specialisation arguments.
     * @return True on success.
     * @satisfies REQ-CPP23-7-01-L18
     */
    bool parseFunctionOrGlobal(TranslationUnit* tu, LinkageKind linkage, TemplateDeclSpecs specs, bool isExtern,
        std::vector<Type>* outVarSpecArgs = nullptr);

    /**
     * @brief Parse a declaration type and its constant evaluation specifier.
     * @param type Output type.
     * @param isConstexpr Tracks the constexpr specifier.
     * @param isConsteval Tracks the consteval specifier.
     * @param isConstinit True if the declaration uses constinit.
     * @return True for a valid combination.
     * @satisfies REQ-CPP23-9-03-L04
     */
    bool parseDeclarationType(Type& type, bool& isConstexpr, bool& isConsteval, bool isConstinit);

    /**
     * @brief Parse a parenthesized function or method parameter list.
     * @param outParams Output vector of parsed parameter descriptors.
     * @param allowExplicitObject True to accept C++23 leading this parameter.
     * @param allowUnnamed True to accept unnamed parameters and single void parameter lists.
     * @param outIsVariadic Optional output flag set when trailing ellipsis appears.
     * @return True if the parameter list and closing ')' succeed.
     * @satisfies REQ-CPP23-7-01-L18
     */
    bool parseParamList(std::vector<ParamDecl>& outParams, bool allowExplicitObject, bool allowUnnamed = true,
        bool* outIsVariadic = nullptr);

    /**
     * @brief Parse a concept requires clause or standalone requires expression.
     * @return Parsed constraint expression, or nullptr on syntax error.
     * @satisfies REQ-CPP23-7-01-L18
     */
    Expr* parseRequiresExpr();

    /**
     * @brief Parse a declaration ending, defaulted/deleted/pure specifier, or function body.
     * @param fn Target function, constructor, destructor, or method declaration.
     * @param allowDefault True to accept = default; specifiers.
     * @param allowPureVirtual True to accept = 0; pure virtual specifiers.
     * @return True if a valid ending or compound body was parsed.
     * @satisfies REQ-CPP23-7-01-L18
     */
    bool parseFunctionBodyOrEnding(FunctionDecl* fn, bool allowDefault, bool allowPureVirtual);

    /**
     * @brief Parse a C++23 alignas(expr_or_type) alignment specifier.
     * @param outAlign Output alignment value in bytes.
     * @param outAlignExpr Optional output pointer for a deferred constant expression.
     * @param outAlignTypes Optional output list for type-id or pack operands.
     * @return True when alignas was absent or parsed cleanly.
     * @satisfies REQ-CPP23-7-01-L18
     */
    bool parseAlignas(uint64_t& outAlign, Expr** outAlignExpr = nullptr, std::vector<Type>* outAlignTypes = nullptr);

    /**
     * @brief Consume optional C++23 and GNU attribute sequences.
     * @param outPacked Set true when a packed attribute appears.
     * @param outNoUniqueAddress Optional flag set true for no_unique_address.
     * @param outWeak Optional flag set true for weak symbol linkage.
     * @param outNoReturn Optional flag set true for noreturn attribute.
     * @param outNoDiscard Optional flag set true for nodiscard attribute.
     * @param outDeprecated Optional flag set true for deprecated attribute.
     * @satisfies REQ-CPP23-7-01-L18
     */
    void parseAttributes(bool& outPacked, bool* outNoUniqueAddress = nullptr, bool* outWeak = nullptr,
        bool* outNoReturn = nullptr, bool* outNoDiscard = nullptr, bool* outDeprecated = nullptr);

    /**
     * @brief Parse a base decl-specifier-seq and trailing/reference qualifiers into outType.
     * @param outType Output Type descriptor.
     * @param outPlaceholderConstraint Optional output concept constraint attached to auto.
     * @return True when a valid type specifier was parsed.
     * @satisfies REQ-CPP23-7-01-L19
     */
    bool parseType(Type& outType, Expr** outPlaceholderConstraint = nullptr);

    /**
     * @brief Parse a full C++23 type-id including abstract declarator chunks.
     * @param outType Output Type descriptor.
     * @return True when a valid type-id was parsed.
     * @satisfies REQ-CPP23-7-01-L19
     */
    bool parseTypeId(Type& outType);

    /**
     * @brief Parse a recursive C++23 declarator or abstract declarator chain.
     * @param outName Parsed declarator identifier, empty when abstract.
     * @param outChunks Output modifier chain in base-to-declarator application order.
     * @param allowName True to accept named declarators.
     * @param allowAbstract True to accept unnamed abstract declarators.
     * @param allowFuncSuffix True to parse trailing parameter lists at top level.
     * @param outVariadic Optional output flag for trailing C variadic ellipsis.
     * @return True on success.
     * @satisfies REQ-CPP23-7-01-L19
     */
    bool parseDeclarator(std::string& outName, std::vector<DeclaratorChunk>& outChunks, bool allowName,
        bool allowAbstract, bool allowFuncSuffix, bool* outVariadic = nullptr);

    /**
     * @brief Apply parsed declarator modifier chunks onto a base Type and its QualType.
     * @param baseType Base specifier type modified in place.
     * @param chunks Declarator chunks from base-most to core-most order.
     * @satisfies REQ-CPP23-7-01-L19
     */
    void applyDeclaratorChunks(Type& baseType, const std::vector<DeclaratorChunk>& chunks);

    /**
     * @brief Parse noexcept or noexcept(expr) exception specification.
     * @param outIsNoexcept Set to true when noexcept specification is active.
     * @param outNoexceptExpr Optional output pointer for non-literal condition expressions.
     * @return True if absent or parsed cleanly.
     * @satisfies REQ-CPP23-7-01-L19
     * @satisfies REQ-CPP23-6.3-01-L02
     */
    bool parseNoexceptSpecifier(bool& outIsNoexcept, Expr** outNoexceptExpr = nullptr);

    /**
     * @brief Parse one or more catch clauses into @p outCatches.
     * @param outCatches Output vector of parsed CatchClause descriptors.
     * @return True if at least one catch clause is parsed cleanly.
     * @satisfies REQ-CPP23-7-01-L19
     */
    bool parseCatchClauses(std::vector<CatchClause>& outCatches);

    /**
     * @brief Parse a qualified identifier name with optional template argument list.
     * @param outScopes Leading namespace/struct scopes.
     * @param outScopeArgs Template arguments on each scope component.
     * @param outName Final identifier.
     * @param outArgs Template arguments on final identifier.
     * @param outHasArgs Optional output flag indicating explicit terminal template arguments.
     * @param outScopeHasArgs Optional output flags indicating explicit template arguments per scope.
     * @return True on success.
     * @satisfies REQ-CPP23-7-01-L19
     */
    bool parseQualifiedName(std::vector<std::string>& outScopes, std::vector<std::vector<Type>>& outScopeArgs,
        std::string& outName, std::vector<Type>& outArgs, bool* outHasArgs = nullptr,
        std::vector<bool>* outScopeHasArgs = nullptr);

    /**
     * @brief Parse a braced compound statement block.
     * @return Parsed CompoundStmt, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L20
     */
    CompoundStmt* parseCompoundStmt();

    /**
     * @brief Parse any single statement.
     * @return Parsed Stmt, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L20
     */
    Stmt* parseStatement();

    /**
     * @brief Parse a local variable declaration statement.
     * @param isStatic True if static specifier was already consumed.
     * @param isConstexpr True if constexpr specifier was already consumed.
     * @param isConstinit True if constinit specifier was already consumed.
     * @param isThreadLocal True if thread_local specifier was already consumed.
     * @param alignAsBytes Alignment bytes parsed before the declaration.
     * @return Parsed Stmt, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L20
     */
    Stmt* parseVarDeclStmt(bool isStatic = false, bool isConstexpr = false, bool isConstinit = false,
        bool isThreadLocal = false, uint64_t alignAsBytes = 0);

    /**
     * @brief Parse a C++17/23 structured binding declaration (auto [a, b] = expr;).
     * @param isStatic True if static specifier applies.
     * @param isThreadLocal True if thread_local specifier applies.
     * @return Parsed StructuredBindingStmt, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L20
     */
    Stmt* parseStructuredBindingStmt(bool isStatic, bool isThreadLocal);

    /**
     * @brief Parse an asm or asm volatile statement.
     * @return Parsed AsmStmt, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L20
     */
    Stmt* parseAsmStmt();

    /**
     * @brief Parse a full expression including top-level comma operator sequences.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L20
     */
    Expr* parseCommaExpression();

    /**
     * @brief Parse an assignment, ternary, or binary expression without comma operator.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L20
     */
    Expr* parseExpression();

    /**
     * @brief Parse assignment and compound assignments right-associatively.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L21
     */
    Expr* parseAssignment();

    /**
     * @brief Parse ternary conditional operator ?: right-associatively.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L21
     */
    Expr* parseTernary();

    /**
     * @brief Parse logical OR '||'.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L21
     */
    Expr* parseLogicalOr();

    /**
     * @brief Parse logical AND '&&'.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L21
     */
    Expr* parseLogicalAnd();

    /**
     * @brief Parse bitwise OR '|'.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L21
     */
    Expr* parseBitOr();

    /**
     * @brief Parse bitwise XOR '^'.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L21
     */
    Expr* parseBitXor();

    /**
     * @brief Parse bitwise AND '&'.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L21
     */
    Expr* parseBitAnd();

    /**
     * @brief Parse equality operators == and !=.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L22
     */
    Expr* parseEquality();

    /**
     * @brief Parse relational operators <, <=, >, >=.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L22
     */
    Expr* parseRelational();

    /**
     * @brief Parse C++20/23 three-way comparison operator <=>.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L22
     */
    Expr* parseThreeWay();

    /**
     * @brief Parse shift operators << and >>.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L22
     */
    Expr* parseShift();

    /**
     * @brief Parse additive operators + and -.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L22
     */
    Expr* parseAdditive();

    /**
     * @brief Parse multiplicative operators *, /, and %.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L22
     */
    Expr* parseMultiplicative();

    /**
     * @brief Parse pointer-to-member operators .* and ->*.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L22
     */
    Expr* parsePmExpr();

    /**
     * @brief Inspect the current token as a valid C++ fold expression binary operator.
     * @param outOp Output BinaryOp enumerator when matched.
     * @return True when current token can serve as a fold operator.
     * @satisfies REQ-CPP23-7-01-L23
     */
    bool peekFoldOp(BinaryOp& outOp) const;

    /**
     * @brief Consume and return a valid C++ fold expression binary operator.
     * @param outOp Output BinaryOp enumerator.
     * @return True if matched and consumed.
     * @satisfies REQ-CPP23-7-01-L23
     */
    bool consumeFoldOp(BinaryOp& outOp);

    /**
     * @brief Parse unary operators, casts, sizeof, and alignof.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L23
     */
    Expr* parseUnary();

    /**
     * @brief Parse postfix calls, member access, subscripting, and ++/--.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L23
     */
    Expr* parsePostfix();

    /**
     * @brief Parse primary literals, identifiers, qualified names, and grouped expressions.
     * @return Parsed Expr, or nullptr on error.
     * @satisfies REQ-CPP23-7-01-L23
     */
    Expr* parsePrimary();

    /**
     * @brief Parse a C++ operator declarator name after operator keyword.
     * @param outName Output operator symbol string such as operator+ or operator[].
     * @return True when a valid operator name was parsed.
     * @satisfies REQ-CPP23-7-01-L23
     */
    bool parseOperatorName(std::string& outName);

    /**
     * @brief Build a qualified name under the active namespace stack.
     * @param unqualified Base identifier.
     * @return Namespace-qualified symbol name.
     * @satisfies REQ-CPP23-7-01-L23
     */
    std::string qualifyName(const std::string& unqualified) const;

    /**
     * @brief Check if the current token sequence starts a variable declaration.
     * @return True when current tokens begin a local declaration.
     * @satisfies REQ-CPP23-7-01-L24
     */
    bool looksLikeDeclaration();

    /**
     * @brief Return the current token without advancing.
     * @return Constant reference to the current token.
     * @satisfies REQ-CPP23-7-01-L24
     */
    const compiler::lex::Token& current() const;

    /**
     * @brief Peek ahead by lookahead tokens without advancing.
     * @param offset Zero-based offset from current cursor.
     * @return Token at offset or EndOfFile token.
     * @satisfies REQ-CPP23-7-01-L24
     */
    const compiler::lex::Token& peekToken(size_t offset) const;

    /**
     * @brief Check if the current token matches the given kind.
     * @param kind Expected TokenKind.
     * @return True when current().kind equals kind.
     * @satisfies REQ-CPP23-7-01-L24
     */
    bool check(compiler::lex::TokenKind kind) const;

    /**
     * @brief Consume the current token when it matches kind.
     * @param kind Expected TokenKind.
     * @return True if consumed, false otherwise.
     * @satisfies REQ-CPP23-7-01-L24
     */
    bool match(compiler::lex::TokenKind kind);

    /**
     * @brief Require the current token to match kind or emit a diagnostic.
     * @param kind Required TokenKind.
     * @param detail Token description for diagnostics.
     * @return True if matched and consumed, false on error.
     * @satisfies REQ-CPP23-7-01-L24
     */
    bool expect(compiler::lex::TokenKind kind, const char* detail);

    /**
     * @brief Advance cursor by one token and return the previous token.
     * @return Consumed token.
     * @satisfies REQ-CPP23-7-01-L24
     */
    const compiler::lex::Token& advance();

    /**
     * @brief Emit a parser diagnostic unless speculative probing is active.
     * @param id Diagnostic identifier.
     * @param loc Source location.
     * @param detail Optional detail text.
     * @satisfies REQ-CPP23-7-01-L25
     */
    void reportError(compiler::diag::DiagnosticId id, compiler::diag::SourceLocation loc, std::string_view detail);

    /**
     * @brief Consume a closing angle bracket, splitting a ShiftRight token when needed.
     * @return True when a closing '>' token was matched and consumed.
     * @satisfies REQ-CPP23-7-01-L25
     */
    bool matchTemplateGreater();

    /**
     * @brief Require a closing template angle bracket or emit a diagnostic.
     * @return True on success.
     * @satisfies REQ-CPP23-7-01-L25
     */
    bool expectTemplateGreater();

    /**
     * @brief Synthesize a TemplateDecl when a function declaration uses abbreviated auto parameters.
     * @param fn Candidate parsed function declaration.
     * @return Synthesized TemplateDecl pointer, or nullptr when fn has no auto parameters.
     * @satisfies REQ-CPP23-7-01-L25
     */
    TemplateDecl* tryBuildAbbreviatedTemplate(FunctionDecl* fn);

    /**
     * @brief Skip tokens to the next statement synchronisation boundary.
     * @satisfies REQ-CPP23-7-03-L07
     */
    void synchronizeToStatementBoundary();

    /**
     * @brief Skip tokens to the next top-level declaration synchronisation boundary.
     * @satisfies REQ-CPP23-7-03-L07
     */
    void synchronizeToDeclBoundary();

    /**
     * @brief Parse a braced-init-list supporting nested braces and designated initializers.
     * @param startLoc Opening brace source location.
     * @return Parsed InitListExpr, or nullptr on syntax error.
     * @satisfies REQ-CPP23-7-03-L07
     */
    InitListExpr* parseBracedInitList(const compiler::diag::SourceLocation& startLoc);

    /**
     * @brief Evaluate a constant enumerator initialiser expression to int64_t.
     * @param expr Parsed constant initialiser expression.
     * @param priorEnumerators Enumerators already declared in the current enum.
     * @param outValue Evaluated signed 64-bit integer value.
     * @return True when expr evaluates cleanly to a constant integer.
     * @satisfies REQ-CPP23-9-03-L04
     */
    bool evaluateEnumInitExpr(const Expr* expr, const std::vector<std::pair<std::string, int64_t>>& priorEnumerators,
        int64_t& outValue) const;

    /**
     * @brief Check if a token after ')' can start a C-style cast operand.
     * @param kind TokenKind immediately following a candidate cast closing parenthesis.
     * @return True when kind can begin a unary cast operand expression.
     * @satisfies REQ-CPP23-7-03-L07
     */
    static bool canStartUnaryExprAfterCast(compiler::lex::TokenKind kind);

    /**
     * @brief Register a type name in the parser scope stack and lookup index.
     * @param name Unqualified or qualified type name to push.
     * @satisfies REQ-CPP23-7-01-L25
     */
    void pushKnownTypeName(const std::string& name)
    {
        knownTypeNames_.push_back(name);
        ++knownTypeNameCounts_[name];
    }

    /**
     * @brief Remove the most recently pushed type name from the parser scope stack.
     * @satisfies REQ-CPP23-7-01-L25
     */
    void popKnownTypeName()
    {
        if (knownTypeNames_.empty()) {
            return;
        }
        const std::string name = std::move(knownTypeNames_.back());
        knownTypeNames_.pop_back();
        const decltype((knownTypeNameCounts_).end()) it = knownTypeNameCounts_.find(name);
        if (it != knownTypeNameCounts_.end()) {
            if (it->second <= 1u) {
                knownTypeNameCounts_.erase(name);
            } else {
                --it->second;
            }
        }
    }

    /**
     * @brief Check if a name is a known type in O(1) average time.
     * @param name Candidate identifier or qualified type name.
     * @return True when @p name is present on the known type stack.
     * @satisfies REQ-CPP23-7-01-L25
     */
    bool isKnownTypeName(const std::string& name) const
    {
        return knownTypeNameCounts_.contains(name);
    }

    /**
     * @brief Register a function template name for expression template-id disambiguation.
     * @param name Function template name to record.
     * @satisfies REQ-CPP23-7-01-L26
     */
    void addKnownFuncTemplateName(const std::string& name)
    {
        knownFuncTemplateNames_.push_back(name);
        knownFuncTemplateNameSet_.insert(name);
    }

    /**
     * @brief Check if a name is registered as a function template.
     * @param name Candidate identifier.
     * @return True when @p name is a known function template.
     * @satisfies REQ-CPP23-7-01-L26
     */
    bool isKnownFuncTemplateName(const std::string& name) const
    {
        return knownFuncTemplateNameSet_.contains(name);
    }

    /**
     * @brief Register a concept name for shorthand constraint disambiguation.
     * @param name Unqualified or qualified concept name to record.
     * @satisfies REQ-CPP23-7-01-L26
     */
    void addKnownConceptName(const std::string& name)
    {
        knownConceptNames_.push_back(name);
        knownConceptNameSet_.insert(name);
    }

    /**
     * @brief Check if a name is registered as a concept.
     * @param name Candidate identifier or qualified concept name.
     * @return True when @p name is a known concept.
     * @satisfies REQ-CPP23-7-01-L26
     */
    bool isKnownConceptName(const std::string& name) const
    {
        return knownConceptNameSet_.contains(name);
    }

    const std::vector<compiler::lex::Token>& tokens_; ///< Input token stream.
    ASTContext& context_; ///< AST arena allocator.
    compiler::diag::DiagnosticsEngine& diagnostics_; ///< Diagnostic engine.
    size_t cursor_ { 0 }; ///< Current token index.
    bool pendingRightAngle_ { false }; ///< True when half of a ShiftRight token remains unread as Greater.
    compiler::lex::Token pendingGreaterToken_ {}; ///< Synthetic Greater token for split ShiftRight.
    std::vector<std::string> namespaceStack_; ///< Active enclosing namespaces.
    std::vector<std::string> knownTypeNames_; ///< Declared struct, enum, alias, and template names.
    std::unordered_map<std::string, uint32_t>
        knownTypeNameCounts_; ///< Reference-counted O(1) index for knownTypeNames_.
    std::vector<std::string> knownFuncTemplateNames_; ///< Declared function template names for expression template-ids.
    std::unordered_set<std::string> knownFuncTemplateNameSet_; ///< O(1) index for knownFuncTemplateNames_.
    std::vector<std::string> knownConceptNames_; ///< Declared concept names for shorthand constraints.
    std::unordered_set<std::string> knownConceptNameSet_; ///< O(1) index for knownConceptNames_.
    std::vector<TemplateDecl*> pendingTemplates_; ///< Member templates queued inside struct definitions.
    std::vector<StructDecl*> pendingStructs_; ///< Nested structs queued inside struct definitions.
    std::vector<EnumDecl*> pendingEnums_; ///< Nested enums queued inside struct definitions.
    std::vector<FunctionDecl*> pendingFunctions_; ///< Block-local extern function prototypes queued for TU.
    bool insideTemplateHeader_ { false }; ///< True while parsing template parameter or pattern.
    /// True while parsing unparenthesised non-type template argument expressions.
    bool parsingTemplateArgExpr_ { false };
    bool inRequiresClause_ { false }; ///< True while parsing a trailing requires-clause constraint expression.
    bool silentProbe_ { false }; ///< True during speculative lookahead parsing.
    bool parsingExport_ { false }; ///< True when parsing inside a C++23 module export declaration.
    bool insideAnonNamespace_ { false }; ///< True while inside an anonymous namespace block.
    /**
     * @brief True when a parsed GNU or standard no_stack_protector attribute is pending for the next function.
     * @satisfies REQ-CPP23-9.12-01-L02
     */
    bool pendingNoStackProtector_ { false };
    /**
     * @brief Return true when the active visibility pragma scope requests hidden visibility.
     * @return True if top of visibility stack is hidden.
     * @satisfies REQ-ARCH-VIS-01-L03
     */
    bool currentHiddenVisibility() const
    {
        return !visibilityStack_.empty() && visibilityStack_.back();
    }
    /// @brief Active visibility pragma stack where true means hidden. @satisfies REQ-ARCH-VIS-01-L03
    std::vector<bool> visibilityStack_;
    /// @brief Pending attribute visibility: 0 none, 1 default, 2 hidden. @satisfies REQ-ARCH-VIS-01-L03
    int8_t pendingVisibility_ { 0 };
    /// Active function language linkage for ISO §9.11/4 block-scope externs.
    LinkageKind currentFunctionLinkage_ { LinkageKind::CPlusPlus };
    uint32_t anonRecordCounter_ { 0 }; ///< Monotonic counter for unnamed struct and union names.
    uint64_t localClassCounter_ { 0 }; ///< Monotonic counter for unique local class scopes.
    uint32_t nestingDepth_ { 0u }; ///< Current block and parenthesized expression nesting depth.
    std::vector<std::unordered_map<std::string, std::string>> localTypeScopes_; ///< Block-scoped local type aliases.
};

} // namespace compiler::parse
