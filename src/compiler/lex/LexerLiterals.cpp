/**
 * @file LexerLiterals.cpp
 * @brief Character classification, token construction, and numeric/literal scan helpers.
 */
#include "LexerInternal.hpp"

#include <array>
#include <cctype>
#include <cstdlib>

/// @cond INTERNAL
namespace compiler::lex {

namespace {

/**
 * @brief Consume decimal digits and optional digit separators into dst.
 * @param s Active lex stream.
 * @param dst Output buffer receiving digit bytes.
 */
void consumeDecimalDigits(LexStream& s, std::string& dst)
{
    while ((std::isdigit(static_cast<unsigned char>(s.peek())) != 0) || (s.peek() == '\'')) {
        const char digit = s.advance();
        if (digit != '\'') {
            dst.push_back(digit);
        }
    }
}

/**
 * @brief Consume a signed exponent part (e/E or p/P) into dst.
 * @param s Active lex stream.
 * @param dst Output buffer receiving exponent text.
 */
void consumeExponentDigits(LexStream& s, std::string& dst)
{
    dst.push_back(s.advance());
    if ((s.peek() == '+') || (s.peek() == '-')) {
        dst.push_back(s.advance());
    }
    consumeDecimalDigits(s, dst);
}

/**
 * @brief Classify a standard or extended C++23 floating-point literal suffix.
 * @param suffix Consumed suffix spelling.
 * @param isFloat32 Set true for single-precision float representations.
 * @param isLongDouble Set true for long double or float128 representations.
 * @param extFloatSuffix Extended float suffix kind.
 * @return True when suffix matched a built-in float suffix (including empty).
 */
bool parseBuiltinFloatSuffix(
    std::string_view suffix, bool& isFloat32, bool& isLongDouble, ExtendedFloatSuffix& extFloatSuffix)
{
    struct FloatSufSpec {
        std::string_view lower;
        std::string_view upper;
        bool f32;
        bool ld;
        ExtendedFloatSuffix ext;
    };
    static constexpr std::array<FloatSufSpec, 7> kFloatSuffixes = { {
        { "f", "F", true, false, ExtendedFloatSuffix::None },
        { "l", "L", false, true, ExtendedFloatSuffix::None },
        // [ISO/IEC 14882:2024 §5.13.4] Extended floating-point literal suffix.
        { "f16", "F16", true, false, ExtendedFloatSuffix::Float16 },
        { "f32", "F32", true, false, ExtendedFloatSuffix::Float32 },
        { "f64", "F64", false, false, ExtendedFloatSuffix::Float64 },
        { "f128", "F128", false, true, ExtendedFloatSuffix::Float128 },
        { "bf16", "BF16", true, false, ExtendedFloatSuffix::BFloat16 },
    } };
    if (suffix.empty()) {
        return true;
    }
    for (const FloatSufSpec& spec : kFloatSuffixes) {
        if ((suffix == spec.lower) || (suffix == spec.upper)) {
            isFloat32      = spec.f32;
            isLongDouble   = spec.ld;
            extFloatSuffix = spec.ext;
            return true;
        }
    }
    return false;
}

} // namespace

/**
 * @brief Check if an ASCII byte can start a C++23 identifier.
 * @param ch Candidate ASCII byte.
 * @return True for ASCII letters and underscore.
 */
bool isAsciiIdentStart(char ch)
{
    const unsigned char uch = static_cast<unsigned char>(ch);
    return (std::isalpha(uch) != 0) || (ch == '_');
}

/**
 * @brief Check if an ASCII byte can continue a C++23 identifier.
 * @param ch Candidate ASCII byte.
 * @return True for ASCII letters, digits, and underscore.
 */
bool isAsciiIdentContinue(char ch)
{
    const unsigned char uch = static_cast<unsigned char>(ch);
    return (std::isalnum(uch) != 0) || (ch == '_');
}

/**
 * @brief Convert one hexadecimal ASCII digit to its numeric value.
 * @param ch Hexadecimal ASCII byte.
 * @param outVal Numeric value from 0 to 15.
 * @return True when ch is a valid hex digit.
 */
bool hexDigitValue(char ch, uint32_t& outVal)
{
    if ((ch >= '0') && (ch <= '9')) {
        outVal = static_cast<uint32_t>(ch - '0');
        return true;
    }
    if ((ch >= 'a') && (ch <= 'f')) {
        outVal = static_cast<uint32_t>(10 + (ch - 'a'));
        return true;
    }
    if ((ch >= 'A') && (ch <= 'F')) {
        outVal = static_cast<uint32_t>(10 + (ch - 'A'));
        return true;
    }
    return false;
}

/**
 * @brief Construct a Token with default literal fields.
 * @param kind Token kind.
 * @param lexeme Token text payload.
 * @param loc Source start location.
 * @return Initialised Token value.
 */
Token makeToken(TokenKind kind, std::string lexeme, const compiler::diag::SourceLocation& loc)
{
    Token tok;
    tok.kind     = kind;
    tok.lexeme   = std::move(lexeme);
    tok.location = loc;
    return tok;
}

/**
 * @brief Check if a byte is a single-character raw string encoding prefix.
 * @param ch Candidate prefix byte.
 * @return True for u, U, or L.
 */
bool isWideRawPrefixChar(char ch)
{
    return (ch == 'u') || (ch == 'U') || (ch == 'L');
}

/**
 * @brief Check whether a byte can begin a C++23 identifier, UCN, or UTF-8 identifier.
 * @param buffer Spliced source buffer.
 * @param cursor Current byte offset.
 * @return True when identifier scanning runs.
 */
bool startsIdentifierLike(const std::string& buffer, size_t cursor)
{
    const char c0          = buffer[cursor];
    const unsigned char u0 = static_cast<unsigned char>(c0);
    if (isAsciiIdentStart(c0) || (u0 >= 0x80u)) {
        return true;
    }
    if ((c0 == '\\') && ((cursor + 1) < buffer.size())) {
        const char c1 = buffer[cursor + 1];
        return (c1 == 'u') || (c1 == 'U') || (c1 == 'N');
    }
    return false;
}

/**
 * @brief Append one non-escape character (with optional UTF-8 char decoding) to decoded.
 * @param s Active lex stream positioned right after c.
 * @param c Consumed byte.
 * @param isChar True when scanning a character literal.
 * @param decoded Destination literal buffer.
 * @return Decoded Unicode or byte codepoint.
 */
uint32_t appendLiteralCharByte(LexStream& s, char c, bool isChar, std::string& decoded)
{
    uint32_t cp = static_cast<unsigned char>(c);
    if (isChar && (cp >= 0x80u)) {
        size_t len = 1;
        if (decodeUtf8At(s.buffer, s.cursor - 1, cp, len) && (len > 1)) {
            decoded.append(s.buffer, s.cursor - 1, len);
            s.cursor += len - 1;
            return cp;
        }
    }
    decoded.push_back(c);
    return cp;
}

/**
 * @brief Build a final CharLiteral or StringLiteral token.
 * @param s Active lex stream.
 * @param meta Literal metadata.
 * @param decoded Decoded string payload.
 * @param udlSuffix Optional user-defined literal suffix.
 * @return Initialised Token.
 */
Token buildStringOrCharToken(
    const LexStream& s, const LiteralTokenMeta& meta, std::string decoded, std::string udlSuffix)
{
    Token tok = meta.isChar
        ? makeToken(TokenKind::CharLiteral, s.buffer.substr(meta.start, s.cursor - meta.start), s.loc)
        : makeToken(TokenKind::StringLiteral, std::move(decoded), s.loc);
    if (meta.isChar) {
        tok.intValue = static_cast<int64_t>(meta.firstCp);
    }
    tok.encoding  = meta.enc;
    tok.udlSuffix = std::move(udlSuffix);
    return tok;
}

/**
 * @brief Scan a hexadecimal integer or hex floating-point literal after '0'.
 * @param s Active lex stream positioned at 'x' or 'X'.
 * @param st Accumulated numeric scan state.
 */
void scanHexLiteral(LexStream& s, NumericScanState& st)
{
    st.isHex = true;
    s.advance();
    st.numClean = "0x";
    while ((std::isxdigit(static_cast<unsigned char>(s.peek())) != 0) || (s.peek() == '\'')) {
        const char digit = s.advance();
        if (digit == '\'') {
            continue;
        }
        st.numClean.push_back(digit);
        uint32_t dv = 0;
        hexDigitValue(digit, dv);
        st.value = (st.value * 16ULL) + dv;
    }
    if (s.peek() == '.') {
        st.isFloatLit = true;
        st.numClean.push_back(s.advance());
        while ((std::isxdigit(static_cast<unsigned char>(s.peek())) != 0) || (s.peek() == '\'')) {
            const char digit = s.advance();
            if (digit != '\'') {
                st.numClean.push_back(digit);
            }
        }
    }
    if ((s.peek() == 'p') || (s.peek() == 'P')) {
        st.isFloatLit = true;
        consumeExponentDigits(s, st.numClean);
    }
}

/**
 * @brief Scan a binary integer literal after '0'.
 * @param s Active lex stream positioned at 'b' or 'B'.
 * @param st Accumulated numeric scan state.
 */
void scanBinaryLiteral(LexStream& s, NumericScanState& st)
{
    st.isHex = true;
    s.advance();
    while ((s.peek() == '0') || (s.peek() == '1') || (s.peek() == '\'')) {
        const char digit = s.advance();
        if (digit == '\'') {
            continue;
        }
        st.value = (st.value * 2ULL) + static_cast<uint64_t>(digit - '0');
    }
}

/**
 * @brief Compute integer value for a decimal or octal digit buffer.
 * @param s Active lex stream for diagnostic reporting.
 * @param st Accumulated numeric scan state.
 */
void parseDecimalOrOctalValue(LexStream& s, NumericScanState& st)
{
    if ((st.numClean.size() > 1) && (st.numClean[0] == '0')) {
        // [ISO/IEC 14882:2024 §5.13.2] Octal integer literal.
        for (char digit : st.numClean) {
            if ((digit < '0') || (digit > '7')) {
                s.diagnostics.emitError(
                    compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc, "invalid octal digit");
                break;
            }
            st.value = (st.value * 8ULL) + static_cast<uint64_t>(digit - '0');
        }
        return;
    }
    for (char digit : st.numClean) {
        st.value = (st.value * 10ULL) + static_cast<uint64_t>(digit - '0');
    }
}

/**
 * @brief Scan a decimal integer or floating-point literal starting with firstChar.
 * @param s Active lex stream.
 * @param st Accumulated numeric scan state.
 * @param firstChar First consumed byte of the literal.
 */
void scanDecimalOrFloatLiteral(LexStream& s, NumericScanState& st, char firstChar)
{
    st.isFloatLit = (firstChar == '.');
    st.numClean.push_back(firstChar);
    if (firstChar != '.') {
        consumeDecimalDigits(s, st.numClean);
        if ((s.peek() == '.') && (s.peek(1) != '.')) {
            st.isFloatLit = true;
            st.numClean.push_back(s.advance());
        }
    }
    if (st.isFloatLit) {
        consumeDecimalDigits(s, st.numClean);
    }
    if ((s.peek() == 'e') || (s.peek() == 'E')) {
        const char next1 = s.peek(1);
        const char next2 = s.peek(2);
        const bool signedDigits
            = ((next1 == '+') || (next1 == '-')) && (std::isdigit(static_cast<unsigned char>(next2)) != 0);
        const bool hasExpDigits = (std::isdigit(static_cast<unsigned char>(next1)) != 0) || signedDigits;
        if (hasExpDigits) {
            st.isFloatLit = true;
            consumeExponentDigits(s, st.numClean);
        }
    }
    if (!st.isFloatLit) {
        parseDecimalOrOctalValue(s, st);
    }
}

/**
 * @brief Construct a floating-point literal token from scanned numeric state.
 * @param s Active lex stream.
 * @param st Accumulated numeric scan state.
 * @param start Start byte offset inside buffer.
 * @param suffix Consumed trailing identifier suffix.
 * @return Initialised floating-point literal Token.
 */
Token buildFloatLiteralToken(LexStream& s, const NumericScanState& st, size_t start, const std::string& suffix)
{
    bool isFloat32                     = false;
    bool isLongDouble                  = false;
    ExtendedFloatSuffix extFloatSuffix = ExtendedFloatSuffix::None;
    std::string udlSuffix;
    if (!parseBuiltinFloatSuffix(suffix, isFloat32, isLongDouble, extFloatSuffix)) {
        udlSuffix = suffix;
    }
    const double parsedVal  = isFloat32 ? static_cast<double>(std::strtof(st.numClean.c_str(), nullptr))
                                        : std::strtod(st.numClean.c_str(), nullptr);
    Token tok               = makeToken(TokenKind::FloatLiteral, s.buffer.substr(start, s.cursor - start), s.loc);
    tok.floatValue          = parsedVal;
    tok.isFloat32           = isFloat32;
    tok.isLongDouble        = isLongDouble;
    tok.extendedFloatSuffix = extFloatSuffix;
    tok.udlSuffix           = std::move(udlSuffix);
    return tok;
}

/**
 * @brief Construct an integer literal token from scanned numeric state.
 * @param s Active lex stream.
 * @param st Accumulated numeric scan state.
 * @param start Start byte offset inside buffer.
 * @param suffix Consumed trailing identifier suffix.
 * @return Initialised integer literal Token.
 */
Token buildIntLiteralToken(LexStream& s, const NumericScanState& st, size_t start, const std::string& suffix)
{
    bool isUnsigned   = false;
    bool isLong       = false;
    bool isLongLong   = false;
    bool isSizeSuffix = false;
    std::string udlSuffix;
    if (!parseBuiltinIntSuffix(suffix, isUnsigned, isLong, isLongLong, isSizeSuffix)) {
        udlSuffix = suffix;
    }
    Token tok        = makeToken(TokenKind::IntLiteral, s.buffer.substr(start, s.cursor - start), s.loc);
    tok.intValue     = static_cast<int64_t>(st.value);
    tok.isHex        = st.isHex;
    tok.isUnsigned   = isUnsigned;
    tok.isLong       = isLong;
    tok.isLongLong   = isLongLong;
    tok.isSizeSuffix = isSizeSuffix;
    tok.udlSuffix    = std::move(udlSuffix);
    return tok;
}

/**
 * @brief Scan a raw string literal body through its closing delimiter and quote.
 * @param s Active lex stream positioned right after the opening quote.
 * @param decoded Destination string receiving raw bytes verbatim.
 */
void scanRawStringBody(LexStream& s, std::string& decoded)
{
    std::string delim;
    while ((s.cursor < s.buffer.size()) && (s.peek() != '(')) {
        delim.push_back(s.advance());
    }
    if (s.peek() == '(') {
        s.advance();
    }
    while (s.cursor < s.buffer.size()) {
        if (s.peek() == ')') {
            bool match = true;
            for (size_t i = 0; i < delim.size(); ++i) {
                if (s.peek(1 + i) != delim[i]) {
                    match = false;
                    break;
                }
            }
            if (match && (s.peek(1 + delim.size()) == '"')) {
                s.cursor += 2 + delim.size();
                return;
            }
        }
        decoded.push_back(s.advance());
    }
}

/**
 * @brief Validate a prefixed C++23 character literal code unit constraint.
 * @param s Active lex stream for diagnostic reporting.
 * @param enc Literal encoding prefix.
 * @param charCount Number of characters parsed in the literal.
 * @param firstCp First parsed codepoint value.
 */
void validatePrefixedCharLiteral(LexStream& s, LiteralEncoding enc, size_t charCount, uint32_t firstCp)
{
    // [ISO/IEC 14882:2024 §5.13.3] P2362R3: prefixed character literals require one code unit.
    if ((enc != LiteralEncoding::Ordinary) && (charCount > 1)) {
        s.diagnostics.emitError(compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc,
            "multi-character literal cannot have an encoding prefix");
    } else if ((enc == LiteralEncoding::Utf8) && (firstCp > 0x7Fu)) {
        s.diagnostics.emitError(
            compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc, "character not encodable in one UTF-8 code unit");
    } else if ((enc == LiteralEncoding::Utf16) && (firstCp > 0xFFFFu)) {
        s.diagnostics.emitError(compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc,
            "character not encodable in one UTF-16 code unit");
    } else {
        // Code unit fits in target literal encoding.
    }
}

/**
 * @brief Check whether a valid user-defined literal suffix starts at cursor.
 * @param buffer Spliced source buffer.
 * @param cursor Current byte offset.
 * @return True when an identifier or valid UTF-8 XID_Start begins at cursor.
 */
bool hasUdlIdentStart(const std::string& buffer, size_t cursor)
{
    if (!startsIdentifierLike(buffer, cursor)) {
        return false;
    }
    if (static_cast<unsigned char>(buffer[cursor]) < 0x80u) {
        return true;
    }
    uint32_t cp = 0;
    size_t len  = 0;
    return decodeUtf8At(buffer, cursor, cp, len) && isUnicodeXidStart(cp);
}

} // namespace compiler::lex
/// @endcond
