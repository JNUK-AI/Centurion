/**
 * @file Parser.hpp
 * @brief Recursive-descent C++23 parser producing an AST.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/lex/Token.hpp"
#include "compiler/parse/AST.hpp"

#include <cstddef>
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
     * @brief Parse a single top-level function declaration or definition.
     * @return Parsed FunctionDecl, or nullptr on error.
     */
    FunctionDecl* parseFunctionDecl();

    /**
     * @brief Parse a primitive type specifier.
     * @param outType Output parameter receiving the parsed TypeKind.
     * @return True when a valid type keyword was consumed.
     */
    bool parseType(TypeKind& outType);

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
     * @brief Parse an assignment or binary expression.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseExpression();

    /**
     * @brief Parse assignment right-associatively.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseAssignment();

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
     * @brief Parse unary operators -, ~, and !.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parseUnary();

    /**
     * @brief Parse primary literals, identifiers, calls, and grouped expressions.
     * @return Parsed Expr, or nullptr on error.
     */
    Expr* parsePrimary();

    /**
     * @brief Return the current token without advancing.
     * @return Constant reference to the current token.
     */
    const Token& current() const;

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

    const std::vector<Token>& tokens_; ///< Input token stream.
    ASTContext& context_; ///< AST arena allocator.
    DiagnosticsEngine& diagnostics_; ///< Diagnostic engine.
    size_t cursor_ { 0 }; ///< Current token index.
};

} // namespace compiler
