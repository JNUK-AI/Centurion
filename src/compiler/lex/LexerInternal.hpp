/**
 * @file LexerInternal.hpp
 * @brief Internal shared declarations across Lexer translation units.
 */
#pragma once

#include "compiler/lex/Lexer.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace compiler::lex {

/// @cond INTERNAL

/**
 * @brief Closed inclusive Unicode codepoint interval [lo, hi].
 */
struct UnicodeRange {
    uint32_t lo; ///< First codepoint in range.
    uint32_t hi; ///< Last codepoint in range.
};

/**
 * @brief Shared cursor and diagnostic state passed to lexer helpers.
 */
struct LexStream {
    const std::string& buffer; ///< Spliced source buffer.
    size_t& cursor; ///< Current byte offset inside buffer.
    compiler::diag::DiagnosticsEngine& diagnostics; ///< Diagnostic sink.
    const compiler::diag::SourceLocation& loc; ///< Token start location.

    /**
     * @brief Return the byte at cursor + lookahead or null at end of buffer.
     * @param lookahead Zero-based lookahead offset.
     * @return Character at offset or null byte.
     */
    char peek(size_t lookahead = 0) const
    {
        if ((cursor + lookahead) >= buffer.size()) {
            return '\0';
        }
        return buffer[cursor + lookahead];
    }

    /**
     * @brief Consume and return the current byte or null at end of buffer.
     * @return Consumed byte.
     */
    char advance()
    {
        if (cursor >= buffer.size()) {
            return '\0';
        }
        return buffer[cursor++];
    }
};

/**
 * @brief Metadata used to construct a completed string or character literal Token.
 */
struct LiteralTokenMeta {
    size_t start; ///< Start offset in spliced buffer.
    LiteralEncoding enc; ///< Encoding prefix.
    bool isChar; ///< True for character literal.
    uint32_t firstCp; ///< First codepoint value.
};

/**
 * @brief Accumulated state while scanning an integer or floating-point literal.
 */
struct NumericScanState {
    bool isHex { false }; ///< True for hexadecimal or binary integer literal.
    bool isFloatLit { false }; ///< True when literal contains radix point or exponent.
    uint64_t value { 0 }; ///< Parsed integer value.
    std::string numClean; ///< Digit-separator-stripped literal text.
};

// Unicode range table accessor (LexerXidStart.cpp).
const UnicodeRange* getXidStartRanges(size_t& outCount);

// UTF-8 codecs and UAX #31 validators (LexerUnicode.cpp).
void appendUtf8(std::string& out, uint32_t cp);
bool decodeUtf8At(const std::string& buf, size_t pos, uint32_t& outCp, size_t& outLen);
bool isUnicodeXidStart(uint32_t cp);
bool isUnicodeXidContinue(uint32_t cp);
bool isValidUcnCodepoint(uint32_t cp, bool forIdentifier, bool isIdentStart = false);

// Keyword, suffix, and punctuator tables (LexerTables.cpp).
bool parseBuiltinIntSuffix(std::string_view suf, bool& outUnsigned, bool& outLong, bool& outLongLong, bool& outSize);
TokenKind classifyKeyword(std::string_view text);
bool tryLexPunctuator(LexStream& s, char ch, Token& outTok);

// Named escapes, UCN identifier consumers, and literal escape decoders (LexerEscapes.cpp).
bool lookupNamedEscape(std::string_view name, uint32_t& outCp);
bool parseBracedHexEscape(LexStream& s, uint32_t& outCp, bool allowInvalidDigits);
bool parseFixedHexUcn(LexStream& s, size_t need, uint32_t& outCp);
bool consumeBracedName(LexStream& s, uint32_t& outCp, std::string_view missingBraceMsg);
void consumeIdentNamedUcn(LexStream& s, bool isStart, std::string& text);
void consumeIdentHexUcn(LexStream& s, bool isStart, std::string& text);
bool consumeIdentUtf8(LexStream& s, bool isStart, std::string& text);
bool matchSimpleEscape(char esc, uint32_t& outCodepoint);
std::string decodeDelimitedOctalEscape(LexStream& s, uint32_t& outCodepoint);
std::string decodeHexEscape(LexStream& s, uint32_t& outCodepoint);
std::string decodeUcnEscape(LexStream& s, bool isWide, uint32_t& outCodepoint);
std::string decodeNamedLiteralEscape(LexStream& s, uint32_t& outCodepoint);
std::string decodeLegacyOctalEscape(LexStream& s, char firstDigit, uint32_t& outCodepoint);

// Character/token primitives and literal scan helpers (LexerLiterals.cpp).
bool isAsciiIdentStart(char ch);
bool isAsciiIdentContinue(char ch);
bool hexDigitValue(char ch, uint32_t& outVal);
Token makeToken(TokenKind kind, std::string lexeme, const compiler::diag::SourceLocation& loc);
bool isWideRawPrefixChar(char ch);
bool startsIdentifierLike(const std::string& buffer, size_t cursor);
bool hasUdlIdentStart(const std::string& buffer, size_t cursor);
uint32_t appendLiteralCharByte(LexStream& s, char c, bool isChar, std::string& decoded);
Token buildStringOrCharToken(
    const LexStream& s, const LiteralTokenMeta& meta, std::string decoded, std::string udlSuffix);
void scanHexLiteral(LexStream& s, NumericScanState& st);
void scanBinaryLiteral(LexStream& s, NumericScanState& st);
void scanDecimalOrFloatLiteral(LexStream& s, NumericScanState& st, char firstChar);
Token buildFloatLiteralToken(LexStream& s, const NumericScanState& st, size_t start, const std::string& suffix);
Token buildIntLiteralToken(LexStream& s, const NumericScanState& st, size_t start, const std::string& suffix);
void scanRawStringBody(LexStream& s, std::string& decoded);
void validatePrefixedCharLiteral(LexStream& s, LiteralEncoding enc, size_t charCount, uint32_t firstCp);

/// @endcond

} // namespace compiler::lex
