/**
 * @file Token.hpp
 * @brief C++23 lexical token types and value representation.
 */
#pragma once

#include "compiler/diag/SourceManager.hpp"

#include <cstdint>
#include <string>

namespace compiler {

/**
 * @brief Lexical token kinds for the Phase 0 C++23 subset.
 */
enum class TokenKind {
    EndOfFile, ///< End of translation unit input.
    Identifier, ///< C++23 identifier.
    IntLiteral, ///< Decimal or hexadecimal integer literal.
    StringLiteral, ///< Quoted string literal.
    KwInt, ///< Keyword int.
    KwLong, ///< Keyword long.
    KwBool, ///< Keyword bool.
    KwVoid, ///< Keyword void.
    KwReturn, ///< Keyword return.
    KwIf, ///< Keyword if.
    KwElse, ///< Keyword else.
    KwTrue, ///< Keyword true.
    KwFalse, ///< Keyword false.
    KwExtern, ///< Keyword extern.
    LParen, ///< Left parenthesis '('.
    RParen, ///< Right parenthesis ')'.
    LBrace, ///< Left brace '{'.
    RBrace, ///< Right brace '}'.
    Comma, ///< Comma ','.
    Semicolon, ///< Semicolon ';'.
    Plus, ///< Plus '+'.
    Minus, ///< Minus '-'.
    Star, ///< Asterisk '*'.
    Slash, ///< Slash '/'.
    Percent, ///< Percent '%'.
    Amp, ///< Ampersand '&'.
    Pipe, ///< Vertical bar '|'.
    Caret, ///< Caret '^'.
    Tilde, ///< Tilde '~'.
    Bang, ///< Exclamation mark '!'.
    ShiftLeft, ///< Shift left '<<'.
    ShiftRight, ///< Shift right '>>'.
    Equal, ///< Assignment '='.
    EqualEqual, ///< Equality '=='.
    BangEqual, ///< Inequality '!='.
    Less, ///< Less than '<'.
    LessEqual, ///< Less or equal '<='.
    Greater, ///< Greater than '>'.
    GreaterEqual ///< Greater or equal '>='.
};

/**
 * @brief Single lexical token with source location and literal payload.
 */
struct Token {
    TokenKind kind { TokenKind::EndOfFile }; ///< Token kind.
    std::string lexeme; ///< Raw source text slice.
    SourceLocation location; ///< Start location in source file.
    int64_t intValue { 0 }; ///< Parsed integer literal value.
    bool isHex { false }; ///< True if literal used 0x prefix.
};

} // namespace compiler
