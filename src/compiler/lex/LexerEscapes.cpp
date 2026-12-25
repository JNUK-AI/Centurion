/**
 * @file LexerEscapes.cpp
 * @brief Unicode named escapes, UCN identifier consumers, and literal escape decoders.
 */
#include "LexerInternal.hpp"

#include <array>

/// @cond INTERNAL
namespace compiler::lex {

namespace {

/**
 * @brief Mapping entry for a Unicode named character escape.
 */
struct NamedEscapeEntry {
    std::string_view key; ///< Official Unicode character name.
    uint32_t cp; ///< Corresponding Unicode scalar value.
};

static constexpr std::array<NamedEscapeEntry, 58> kNamedEscapeTable = { {
    { "NULL", 0x0000u },
    { "BELL", 0x0007u },
    { "BACKSPACE", 0x0008u },
    { "CHARACTER TABULATION", 0x0009u },
    { "LINE FEED", 0x000Au },
    { "CARRIAGE RETURN", 0x000Du },
    { "SPACE", 0x0020u },
    { "EXCLAMATION MARK", 0x0021u },
    { "QUOTATION MARK", 0x0022u },
    { "NUMBER SIGN", 0x0023u },
    { "DOLLAR SIGN", 0x0024u },
    { "PERCENT SIGN", 0x0025u },
    { "AMPERSAND", 0x0026u },
    { "APOSTROPHE", 0x0027u },
    { "LEFT PARENTHESIS", 0x0028u },
    { "RIGHT PARENTHESIS", 0x0029u },
    { "ASTERISK", 0x002Au },
    { "PLUS SIGN", 0x002Bu },
    { "COMMA", 0x002Cu },
    { "HYPHEN-MINUS", 0x002Du },
    { "FULL STOP", 0x002Eu },
    { "SOLIDUS", 0x002Fu },
    { "DIGIT ZERO", 0x0030u },
    { "DIGIT ONE", 0x0031u },
    { "DIGIT TWO", 0x0032u },
    { "DIGIT THREE", 0x0033u },
    { "DIGIT FOUR", 0x0034u },
    { "DIGIT FIVE", 0x0035u },
    { "DIGIT SIX", 0x0036u },
    { "DIGIT SEVEN", 0x0037u },
    { "DIGIT EIGHT", 0x0038u },
    { "DIGIT NINE", 0x0039u },
    { "COLON", 0x003Au },
    { "SEMICOLON", 0x003Bu },
    { "LESS-THAN SIGN", 0x003Cu },
    { "EQUALS SIGN", 0x003Du },
    { "GREATER-THAN SIGN", 0x003Eu },
    { "QUESTION MARK", 0x003Fu },
    { "COMMERCIAL AT", 0x0040u },
    { "LEFT SQUARE BRACKET", 0x005Bu },
    { "REVERSE SOLIDUS", 0x005Cu },
    { "RIGHT SQUARE BRACKET", 0x005Du },
    { "CIRCUMFLEX ACCENT", 0x005Eu },
    { "LOW LINE", 0x005Fu },
    { "GRAVE ACCENT", 0x0060u },
    { "LEFT CURLY BRACKET", 0x007Bu },
    { "VERTICAL LINE", 0x007Cu },
    { "RIGHT CURLY BRACKET", 0x007Du },
    { "TILDE", 0x007Eu },
    { "NO-BREAK SPACE", 0x00A0u },
    { "GREEK CAPITAL LETTER OMEGA", 0x03A9u },
    { "GREEK SMALL LETTER ALPHA", 0x03B1u },
    { "GREEK SMALL LETTER BETA", 0x03B2u },
    { "GREEK SMALL LETTER PI", 0x03C0u },
    { "EURO SIGN", 0x20ACu },
    { "SNOWMAN", 0x2603u },
    { "WHITE SMILING FACE", 0x263Au },
    { "CAT FACE", 0x1F431u },
} };

/**
 * @brief Check if a byte is allowed inside a C++23 named escape sequence.
 * @param ch Candidate character inside braces.
 * @return True for uppercase ASCII, digits, space, or hyphen.
 */
bool isNamedEscapeChar(char ch)
{
    const bool isUpper = (ch >= 'A') && (ch <= 'Z');
    const bool isDigit = (ch >= '0') && (ch <= '9');
    return isUpper || isDigit || (ch == ' ') || (ch == '-');
}

/**
 * @brief Match a LATIN CAPITAL or SMALL LETTER single-letter named escape.
 * @param name Validated character name.
 * @param outCp Output Unicode scalar value.
 * @return True when matched.
 */
bool lookupLatinLetterEscape(std::string_view name, uint32_t& outCp)
{
    constexpr std::string_view kCapPrefix = "LATIN CAPITAL LETTER ";
    constexpr std::string_view kLowPrefix = "LATIN SMALL LETTER ";
    if (name.starts_with(kCapPrefix) && (name.size() == (kCapPrefix.size() + 1u))) {
        const char letter = name.back();
        if ((letter >= 'A') && (letter <= 'Z')) {
            outCp = static_cast<uint32_t>(letter);
            return true;
        }
    }
    if (name.starts_with(kLowPrefix) && (name.size() == (kLowPrefix.size() + 1u))) {
        const char letter = name.back();
        if ((letter >= 'A') && (letter <= 'Z')) {
            outCp = static_cast<uint32_t>('a' + (letter - 'A'));
            return true;
        }
    }
    return false;
}

/**
 * @brief Format a decoded escape codepoint as either a raw byte (<= 0xFF) or UTF-8.
 * @param cp Decoded scalar or byte value.
 * @return Encoded byte sequence.
 */
std::string encodeByteOrUtf8(uint32_t cp)
{
    if (cp <= 0xFFu) {
        return std::string(1, static_cast<char>(cp));
    }
    std::string utf8;
    appendUtf8(utf8, cp);
    return utf8;
}

} // namespace

/**
 * @brief Look up a Unicode character codepoint for a C++23 named escape.
 * @param name Character name inside braces.
 * @param outCp Output Unicode scalar value.
 * @return True when the name maps to a known Unicode scalar value.
 */
bool lookupNamedEscape(std::string_view name, uint32_t& outCp)
{
    if (name.empty()) {
        return false;
    }
    for (char ch : name) {
        if (!isNamedEscapeChar(ch)) {
            return false;
        }
    }
    if (lookupLatinLetterEscape(name, outCp)) {
        return true;
    }
    for (const NamedEscapeEntry& entry : kNamedEscapeTable) {
        if (entry.key == name) {
            outCp = entry.cp;
            return true;
        }
    }
    return false;
}

/**
 * @brief Parse a braced hexadecimal escape payload after '{'.
 * @param s Active lex stream positioned right after '{'.
 * @param outCp Output scalar value.
 * @param allowInvalidDigits True to continue scanning until '}' after an invalid digit.
 * @return True when syntax and range are valid.
 */
bool parseBracedHexEscape(LexStream& s, uint32_t& outCp, bool allowInvalidDigits)
{
    uint32_t cp   = 0;
    size_t digits = 0;
    bool ok       = true;
    while ((s.cursor < s.buffer.size()) && (s.peek() != '}')) {
        uint32_t dv = 0;
        if (!hexDigitValue(s.advance(), dv)) {
            ok = false;
            if (allowInvalidDigits) {
                continue;
            }
            break;
        }
        if (ok) {
            cp = (cp << 4u) | dv;
            if (cp > 0x10FFFFu) {
                ok = false;
            }
        }
        ++digits;
    }
    if (s.peek() == '}') {
        s.advance();
    } else {
        ok = false;
    }
    outCp = cp;
    return ok && (digits > 0);
}

/**
 * @brief Parse a fixed-width hexadecimal UCN payload.
 * @param s Active lex stream.
 * @param need Exact number of hex digits required (4 or 8).
 * @param outCp Output scalar value.
 * @return True when all hex digits were valid.
 */
bool parseFixedHexUcn(LexStream& s, size_t need, uint32_t& outCp)
{
    uint32_t cp = 0;
    for (size_t i = 0; i < need; ++i) {
        uint32_t dv = 0;
        if ((s.cursor >= s.buffer.size()) || !hexDigitValue(s.advance(), dv)) {
            outCp = cp;
            return false;
        }
        cp = (cp << 4u) | dv;
    }
    outCp = cp;
    return true;
}

/**
 * @brief Consume a named escape sequence '\\N{...}' and resolve its codepoint.
 * @param s Active lex stream positioned right after '\\N'.
 * @param outCp Output Unicode scalar value.
 * @param missingBraceMsg Diagnostic text when '{' is absent.
 * @return True when closed and mapped to a valid Unicode scalar.
 */
bool consumeBracedName(LexStream& s, uint32_t& outCp, std::string_view missingBraceMsg)
{
    if (s.peek() != '{') {
        s.diagnostics.emitError(compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc, missingBraceMsg);
        outCp = static_cast<uint32_t>('N');
        return false;
    }
    s.advance();
    std::string name;
    while ((s.cursor < s.buffer.size()) && (s.peek() != '}')) {
        name.push_back(s.advance());
    }
    const bool closed = (s.peek() == '}');
    if (closed) {
        s.advance();
    }
    return closed && lookupNamedEscape(name, outCp);
}

/**
 * @brief Consume a named UCN inside an identifier token.
 * @param s Active lex stream.
 * @param isStart True when at the first character of the identifier.
 * @param text Destination identifier text buffer.
 */
void consumeIdentNamedUcn(LexStream& s, bool isStart, std::string& text)
{
    s.advance();
    s.advance();
    if (s.peek() != '{') {
        s.diagnostics.emitError(compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc, "expected '{' after \\N");
        return;
    }
    uint32_t cp = 0;
    if (!consumeBracedName(s, cp, "expected '{' after \\N") || !isValidUcnCodepoint(cp, true, isStart)) {
        s.diagnostics.emitError(
            compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc, "invalid named UCN in identifier");
        return;
    }
    appendUtf8(text, cp);
}

/**
 * @brief Consume a numeric UCN (\\u, \\U, or \\u{...}) inside an identifier token.
 * @param s Active lex stream.
 * @param isStart True when at the first character of the identifier.
 * @param text Destination identifier text buffer.
 */
void consumeIdentHexUcn(LexStream& s, bool isStart, std::string& text)
{
    const bool isWideUcn = (s.peek(1) == 'U');
    s.advance();
    s.advance();
    uint32_t cp = 0;
    bool ok     = false;
    if (!isWideUcn && (s.peek() == '{')) {
        s.advance();
        ok = parseBracedHexEscape(s, cp, false);
    } else {
        ok = parseFixedHexUcn(s, isWideUcn ? 8u : 4u, cp);
    }
    if (!ok || !isValidUcnCodepoint(cp, true, isStart)) {
        s.diagnostics.emitError(compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc, "invalid UCN in identifier");
        return;
    }
    appendUtf8(text, cp);
}

/**
 * @brief Consume one valid non-ASCII UTF-8 identifier character.
 * @param s Active lex stream.
 * @param isStart True when at the first character of the identifier.
 * @param text Destination identifier text buffer.
 * @return True to continue scanning the identifier, false to stop.
 */
bool consumeIdentUtf8(LexStream& s, bool isStart, std::string& text)
{
    uint32_t cp = 0;
    size_t len  = 0;
    if (!decodeUtf8At(s.buffer, s.cursor, cp, len)) {
        s.advance();
        s.diagnostics.emitError(
            compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc, "invalid UTF-8 identifier byte");
        return true;
    }
    const bool allowed = isStart ? isUnicodeXidStart(cp) : isUnicodeXidContinue(cp);
    if (!allowed) {
        return false;
    }
    text.append(s.buffer, s.cursor, len);
    s.cursor += len;
    return true;
}

/**
 * @brief Look up a simple single-character escape sequence.
 * @param esc Escaped byte following backslash.
 * @param outCodepoint Output codepoint when matched.
 * @return True for simple escapes (a, b, f, n, r, t, v, ?, backslash, quote).
 */
bool matchSimpleEscape(char esc, uint32_t& outCodepoint)
{
    struct SimpleEsc {
        char key;
        char value;
    };
    static constexpr std::array<SimpleEsc, 11> kSimpleEscapes = { {
        { 'a', '\a' },
        { 'b', '\b' },
        { 'f', '\f' },
        { 'n', '\n' },
        { 'r', '\r' },
        { 't', '\t' },
        { 'v', '\v' },
        { '?', '?' },
        { '\\', '\\' },
        { '"', '"' },
        { '\'', '\'' },
    } };
    for (const SimpleEsc& entry : kSimpleEscapes) {
        if (entry.key == esc) {
            outCodepoint = static_cast<uint32_t>(entry.value);
            return true;
        }
    }
    return false;
}

/**
 * @brief Decode a C++23 delimited octal escape sequence \\o{...}.
 * @param s Active lex stream positioned right after \\o.
 * @param outCodepoint Output codepoint value.
 * @return Decoded byte string.
 */
std::string decodeDelimitedOctalEscape(LexStream& s, uint32_t& outCodepoint)
{
    // [ISO/IEC 14882:2024 §5.13.3] P2290R3 delimited octal escape sequence \o{...}.
    if (s.peek() != '{') {
        s.diagnostics.emitError(compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc, "expected '{' after \\o");
        outCodepoint = static_cast<uint32_t>('o');
        return "o";
    }
    s.advance();
    uint32_t cp   = 0;
    size_t digits = 0;
    bool ok       = true;
    while ((s.cursor < s.buffer.size()) && (s.peek() != '}')) {
        const char d = s.advance();
        if ((d < '0') || (d > '7')) {
            ok = false;
            continue;
        }
        if (ok) {
            cp = (cp << 3u) | static_cast<uint32_t>(d - '0');
            if (cp > 0x10FFFFu) {
                ok = false;
            }
        }
        ++digits;
    }
    if (s.peek() == '}') {
        s.advance();
    } else {
        ok = false;
    }
    if (!ok || (digits == 0)) {
        s.diagnostics.emitError(compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc, "invalid octal escape");
        outCodepoint = 0;
        return "";
    }
    outCodepoint = cp;
    return encodeByteOrUtf8(cp);
}

/**
 * @brief Decode a hexadecimal escape sequence (\\xHH or \\x{...}).
 * @param s Active lex stream positioned right after \\x.
 * @param outCodepoint Output codepoint value.
 * @return Decoded byte string.
 */
std::string decodeHexEscape(LexStream& s, uint32_t& outCodepoint)
{
    uint32_t cp = 0;
    if (s.peek() == '{') {
        s.advance();
        if (!parseBracedHexEscape(s, cp, true)) {
            s.diagnostics.emitError(compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc, "invalid hex escape");
            outCodepoint = 0;
            return "";
        }
    } else {
        size_t digits = 0;
        while ((s.cursor < s.buffer.size()) && (digits < 2)) {
            uint32_t dv = 0;
            if (!hexDigitValue(s.peek(), dv)) {
                break;
            }
            s.advance();
            cp = (cp << 4u) | dv;
            ++digits;
        }
        if (digits == 0) {
            s.diagnostics.emitError(compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc, "empty hex escape");
        }
    }
    outCodepoint = cp;
    return encodeByteOrUtf8(cp);
}

/**
 * @brief Decode a numeric UCN escape sequence (\\u, \\U, or \\u{...}).
 * @param s Active lex stream positioned right after \\u or \\U.
 * @param isWide True for \\U.
 * @param outCodepoint Output Unicode scalar value.
 * @return Decoded UTF-8 byte sequence.
 */
std::string decodeUcnEscape(LexStream& s, bool isWide, uint32_t& outCodepoint)
{
    uint32_t cp = 0;
    bool ok     = false;
    if (!isWide && (s.peek() == '{')) {
        s.advance();
        ok = parseBracedHexEscape(s, cp, false);
    } else {
        ok = parseFixedHexUcn(s, isWide ? 8u : 4u, cp);
    }
    if (!ok || !isValidUcnCodepoint(cp, false)) {
        s.diagnostics.emitError(compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc, "invalid UCN escape");
        outCodepoint = 0;
        return "";
    }
    outCodepoint = cp;
    std::string utf8;
    appendUtf8(utf8, cp);
    return utf8;
}

/**
 * @brief Decode a named escape sequence \\N{...} inside a string or char literal.
 * @param s Active lex stream positioned right after \\N.
 * @param outCodepoint Output Unicode scalar value.
 * @return Decoded UTF-8 byte sequence.
 */
std::string decodeNamedLiteralEscape(LexStream& s, uint32_t& outCodepoint)
{
    if (s.peek() != '{') {
        s.diagnostics.emitError(compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc, "expected '{' after \\N");
        outCodepoint = static_cast<uint32_t>('N');
        return "N";
    }
    uint32_t cp = 0;
    if (!consumeBracedName(s, cp, "expected '{' after \\N")) {
        s.diagnostics.emitError(compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc, "invalid named escape");
        outCodepoint = 0;
        return "";
    }
    outCodepoint = cp;
    std::string utf8;
    appendUtf8(utf8, cp);
    return utf8;
}

/**
 * @brief Decode a legacy 1-to-3-digit octal escape sequence.
 * @param s Active lex stream positioned after the first octal digit.
 * @param firstDigit First consumed octal digit.
 * @param outCodepoint Output byte value.
 * @return Single-byte decoded string.
 */
std::string decodeLegacyOctalEscape(LexStream& s, char firstDigit, uint32_t& outCodepoint)
{
    uint32_t val = static_cast<uint32_t>(firstDigit - '0');
    for (int i = 0; i < 2; ++i) {
        const char next = s.peek();
        if ((next >= '0') && (next <= '7')) {
            s.advance();
            val = (val * 8u) + static_cast<uint32_t>(next - '0');
        } else {
            break;
        }
    }
    outCodepoint = val;
    return std::string(1, static_cast<char>(val));
}

} // namespace compiler::lex
/// @endcond
