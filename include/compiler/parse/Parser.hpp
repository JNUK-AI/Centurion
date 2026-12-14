/**
 * @file Parser.hpp
 * @brief Recursive-descent C++23 parser producing an AST.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/lex/Token.hpp"
#include "compiler/parse/AST.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace compiler {

/**
 * @brief Parses a token vector into an AST TranslationUnit.
 */
class Parser {
public:
    /**
     * @brief Construct a parser over a token sequence.
     * @param tokens Token stream produced by Lexer.
     * @param context Arena allocator for AST nodes.
     * @param diagnostics Diagnostic engine for syntax errors.
     */
    Parser(const std::vector<Token>& tokens, ASTContext& context, DiagnosticsEngine& diagnostics);

    /**
     * @brief Parse the complete translation unit.
     * @return Parsed TranslationUnit, or nullptr on fatal syntax error.
     */
    TranslationUnit* parseTranslationUnit();

private:
    /**
     * @brief Parse one declaration inside global or namespace scope.
     * @param tu Output translation unit receiving parsed declarations.
     * @param defaultLinkage Enclosing linkage (CPlusPlus or ExternC).
     * @return True on success.
     */
    bool parseTopLevelItem(TranslationUnit* tu, LinkageKind defaultLinkage);

    /**
     * @brief Parse a namespace block and qualify nested declarations.
     * @param tu Output translation unit.
     * @return True on success.
     */
    bool parseNamespaceDecl(TranslationUnit* tu);

    /**
     * @brief Parse a template declaration or specialization.
     * @param tu Output translation unit.
     * @param enclosingStructName Enclosing struct name when parsing inside a class body.
     * @return True on success.
     */
    bool parseTemplateDecl(TranslationUnit* tu, const std::string& enclosingStructName = "");

    /**
     * @brief Parse a struct or class definition or forward declaration.
     * @param isClass True when introduced by keyword class.
     * @return Parsed StructDecl, or nullptr on error.
     */
    StructDecl* parseStructDecl(bool isClass);

    /**
     * @brief Parse an enum or enum class declaration.
     * @return Parsed EnumDecl, or nullptr on error.
     */
    EnumDecl* parseEnumDecl();

    /**
     * @brief Parse a using type alias declaration.
     * @return Parsed TypeAliasDecl, or nullptr on error.
     */
    TypeAliasDecl* parseUsingAlias();

    /**
     * @brief Parse a typedef declaration.
     * @return Parsed TypeAliasDecl, or nullptr on error.
     */
    TypeAliasDecl* parseTypedefDecl();

    /**
     * @brief Parse a static_assert declaration.
     * @return Parsed StaticAssertDecl, or nullptr on error.
     */
    StaticAssertDecl* parseStaticAssert();

    /**
     * @brief Parse a function or variable declaration at top-level or namespace scope.
     * @param tu Output translation unit.
     * @param linkage Linkage specification.
     * @param isStatic True if static specifier appeared.
     * @param isInline True if inline specifier appeared.
     * @param isConstexpr True if constexpr specifier appeared.
     * @param isExtern True if extern specifier appeared.
     * @param isConsteval True if consteval specifier appeared.
     * @return True on success.
     */
    bool parseFunctionOrGlobal(
        TranslationUnit* tu,
        LinkageKind linkage,
        bool isStatic,
        bool isInline,
        bool isConstexpr,
        bool isExtern,
        bool isConsteval = false);

    /**
     * @brief Parse a parenthesized function or method parameter list.
     * @param outParams Output vector of parsed parameter descriptors.
     * @param allowExplicitObject True to accept C++23 leading this parameter.
     * @param allowUnnamed True to accept unnamed parameters and single void parameter lists.
     * @return True if the parameter list and closing ')' succeed.
     */
    bool parseParamList(std::vector<ParamDecl>& outParams, bool allowExplicitObject, bool allowUnnamed = true);

    /**
     * @brief Parse a concept requires clause or standalone requires expression.
     * @return Parsed constraint expression, or nullptr on syntax error.
     */
    Expr* parseRequiresExpr();

    /**
     * @brief Parse a declaration ending, defaulted/deleted/pure specifier, or function body.
     * @param fn Target function, constructor, destructor, or method declaration.
     * @param allowDefault True to accept = default; specifiers.
     * @param allowPureVirtual True to accept = 0; pure virtual specifiers.
     * @return True if a valid ending or compound body was parsed.
     */
    bool parseFunctionBodyOrEnding(FunctionDecl* fn, bool allowDefault, bool allowPureVirtual);

    /**
     * @brief Parse optional [[...]] or __attribute__((...)) annotations.
     * @param outPacked Set to true if packed attribute is present.
     */
    void parseAttributes(bool& outPacked);

    /**
     * @brief Parse a C++23 type specifier with qualifiers, pointers, references, and template args.
     * @param outType Output Type descriptor.
     * @return True when a valid type specifier was parsed.
     */
    bool parseType(Type& outType);

    /**
     * @brief Parse a qualified identifier name with optional template argument list.
     * @param outScopes Leading namespace/struct scopes.
     * @param outScopeArgs Template arguments on each scope component.
     * @param outName Final identifier.
     * @param outArgs Template arguments on final identifier.
     * @param outHasArgs Optional output flag indicating explicit terminal template arguments.
     * @param outScopeHasArgs Optional output flags indicating explicit template arguments per scope.
     * @return True on success.
     */
    bool parseQualifiedName(
        std::vector<std::string>& outScopes,
        std::vector<std::vector<Type>>& outScopeArgs,
        std::string& outName,
        std::vector<Type>& outArgs,
        bool* outHasArgs = nullptr,
        std::vector<bool>* outScopeHasArgs = nullptr);

    /**
     * @brief Parse a braced compound statement block.
     * @return Parsed CompoundStmt, or nullptr on error.
     */
    CompoundStmt* parseCompoundStmt();

    /**
     * @brief Parse any single statement.
     * @return Parsed Stmt, or nullptr on error.
     */
    Stmt* parseStatement();

    /**
     * @brief Parse a local variable declaration statement.
     * @return Parsed VarDeclStmt, or nullptr on error.
     */
    Stmt* parseVarDeclStmt();

    /**
     * @brief Parse an asm or asm volatile statement.
     * @return Parsed AsmStmt, or nullptr on error.
     */
    Stmt* parseAsmStmt();

    /**
     * @brief Parse an assignment, ternary, or binary expression.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseExpression();

    /**
     * @brief Parse assignment and compound assignments right-associatively.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseAssignment();

    /**
     * @brief Parse ternary conditional operator ?: right-associatively.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseTernary();

    /**
     * @brief Parse logical OR '||'.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseLogicalOr();

    /**
     * @brief Parse logical AND '&&'.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseLogicalAnd();

    /**
     * @brief Parse bitwise OR '|'.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseBitOr();

    /**
     * @brief Parse bitwise XOR '^'.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseBitXor();

    /**
     * @brief Parse bitwise AND '&'.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseBitAnd();

    /**
     * @brief Parse equality operators == and !=.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseEquality();

    /**
     * @brief Parse relational operators <, <=, >, >=.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseRelational();

    /**
     * @brief Parse shift operators << and >>.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseShift();

    /**
     * @brief Parse additive operators + and -.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseAdditive();

    /**
     * @brief Parse multiplicative operators *, /, and %.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseMultiplicative();

    /**
     * @brief Parse unary operators, casts, sizeof, and alignof.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseUnary();

    /**
     * @brief Parse postfix calls, member access, subscripting, and ++/--.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parsePostfix();

    /**
     * @brief Parse primary literals, identifiers, qualified names, and grouped expressions.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parsePrimary();

    /**
     * @brief Parse a C++ operator declarator name after operator keyword.
     * @param outName Output operator symbol string such as operator+ or operator[].
     * @return True when a valid operator name was parsed.
     */
    bool parseOperatorName(std::string& outName);

    /**
     * @brief Build a qualified name under the active namespace stack.
     * @param unqualified Base identifier.
     * @return Namespace-qualified symbol name.
     */
    std::string qualifyName(const std::string& unqualified) const;

    /**
     * @brief Check if the current token sequence starts a variable declaration.
     * @return True when current tokens begin a local declaration.
     */
    bool looksLikeDeclaration();

    /**
     * @brief Return the current token without advancing.
     * @return Constant reference to the current token.
     */
    const Token& current() const;

    /**
     * @brief Peek ahead by lookahead tokens without advancing.
     * @param offset Zero-based offset from current cursor.
     * @return Token at offset or EndOfFile token.
     */
    const Token& peekToken(size_t offset) const;

    /**
     * @brief Check if the current token matches the given kind.
     * @param kind Expected TokenKind.
     * @return True when current().kind equals kind.
     */
    bool check(TokenKind kind) const;

    /**
     * @brief Consume the current token if it matches kind.
     * @param kind Expected TokenKind.
     * @return True if consumed, false otherwise.
     */
    bool match(TokenKind kind);

    /**
     * @brief Require the current token to match kind or emit a diagnostic.
     * @param kind Required TokenKind.
     * @param detail Token description for diagnostics.
     * @return True if matched and consumed, false on error.
     */
    bool expect(TokenKind kind, const char* detail);

    /**
     * @brief Advance cursor by one token and return the previous token.
     * @return Consumed token.
     */
    const Token& advance();

    /**
     * @brief Emit a parser diagnostic unless speculative probing is active.
     * @param id Diagnostic identifier.
     * @param loc Source location.
     * @param detail Optional detail text.
     */
    void reportError(DiagnosticId id, SourceLocation loc, std::string_view detail);

    const std::vector<Token>& tokens_; ///< Input token stream.
    ASTContext& context_; ///< AST arena allocator.
    DiagnosticsEngine& diagnostics_; ///< Diagnostic engine.
    size_t cursor_ { 0 }; ///< Current token index.
    std::vector<std::string> namespaceStack_; ///< Active enclosing namespaces.
    std::vector<std::string> knownTypeNames_; ///< Declared struct, enum, alias, and template names.
    std::vector<std::string> knownConceptNames_; ///< Declared concept names for shorthand constraints.
    std::vector<TemplateDecl*> pendingTemplates_; ///< Member templates queued inside struct definitions.
    std::vector<StructDecl*> pendingStructs_; ///< Nested structs queued inside struct definitions.
    bool insideTemplateHeader_ { false }; ///< True while parsing template parameter or pattern.
    bool silentProbe_ { false }; ///< True during speculative lookahead parsing.
    bool parsingExport_ { false }; ///< True when parsing inside a C++23 module export declaration.
};

} // namespace compiler
