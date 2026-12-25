/**
 * @file Lexer.cpp
 * @brief Translation phases 1-3 line splicing, comment removal, and C++23 tokenization.
 */
#include "LexerInternal.hpp"

#include <cctype>

namespace compiler::lex {

namespace {

/**
 * @brief Check if raw[pos..] begins a C++23 raw string literal prefix.
 * @param raw Raw input buffer.
 * @param pos Candidate start byte index.
 * @param outPrefixLen Output byte length through the opening quote.
 * @return True when a valid raw string prefix starts at pos.
 */
bool matchRawPrefix(const std::string& raw, size_t pos, size_t& outPrefixLen)
{
    if ((pos > 0) && isAsciiIdentContinue(raw[pos - 1])) {
        return false;
    }
    const std::string_view tail(raw.data() + pos, raw.size() - pos);
    if (tail.starts_with("u8R\"")) {
        outPrefixLen = 4;
        return true;
    }
    if ((tail.size() >= 3) && isWideRawPrefixChar(tail[0]) && (tail.substr(1, 2) == "R\"")) {
        outPrefixLen = 3;
        return true;
    }
    if (tail.starts_with("R\"")) {
        outPrefixLen = 2;
        return true;
    }
    return false;
}

/**
 * @brief Mutable destination buffer and comment/literal state for Phase 1-2 splicing.
 */
struct SpliceContext {
    const std::string& raw; ///< Original unspliced source buffer.
    std::string& buffer; ///< Normalised destination buffer.
    std::vector<uint32_t>& offsets; ///< Parallel original byte offset table.
    bool inLineComment { false }; ///< True inside a single-line comment.
    bool inBlockComment { false }; ///< True inside a block comment.
    bool inStr { false }; ///< True inside a double-quoted string literal.
    bool inChar { false }; ///< True inside a single-quoted character literal.

    /**
     * @brief Append one byte and its original offset to the spliced buffer.
     * @param ch Byte to append.
     * @param off Original offset inside raw.
     */
    void push(char ch, size_t off)
    {
        buffer.push_back(ch);
        offsets.push_back(static_cast<uint32_t>(off));
    }

    /**
     * @brief Check whether splicing is currently outside comments and quotes.
     * @return True when raw string prefixes can start.
     */
    bool inPlainCode() const
    {
        return !inLineComment && !inBlockComment && !inStr && !inChar;
    }
};

/**
 * @brief Check whether byte at pos is the CR of a CRLF line ending.
 * @param raw Source buffer.
 * @param pos Index to check.
 * @return True for CR immediately followed by LF.
 */
bool isCrLf(const std::string& raw, size_t pos)
{
    return (raw[pos] == '\r') && ((pos + 1) < raw.size()) && (raw[pos + 1] == '\n');
}

/**
 * @brief Check whether byte at pos starts a valid raw string delimiter character.
 * @param raw Source buffer.
 * @param pos Candidate delimiter byte index.
 * @param delimStart Start offset of the delimiter.
 * @return True when delimiter scanning can continue.
 */
bool isRawDelimChar(const std::string& raw, size_t pos, size_t delimStart)
{
    const char ch       = raw[pos];
    const bool notDelim = (ch != '(') && (ch != ')') && (ch != '\\');
    const bool notSpace = (std::isspace(static_cast<unsigned char>(ch)) == 0);
    return notDelim && notSpace && ((pos - delimStart) <= 16);
}

/**
 * @brief Check whether raw[idx..] matches the closing delimiter of a raw string literal.
 * @param raw Source buffer.
 * @param idx Current input cursor.
 * @param delim Active raw string delimiter.
 * @return True when closing ')delim"' begins at idx.
 */
bool isRawStringClose(const std::string& raw, size_t idx, std::string_view delim)
{
    if (raw[idx] != ')') {
        return false;
    }
    if ((idx + 1 + delim.size()) >= raw.size()) {
        return false;
    }
    if (std::string_view(raw.data() + idx + 1, delim.size()) != delim) {
        return false;
    }
    return raw[idx + 1 + delim.size()] == '"';
}

/**
 * @brief Copy a raw string literal body verbatim until its closing delimiter.
 * @param ctx Active splice context.
 * @param idx Current input cursor positioned at body start.
 * @param delim Active raw string delimiter.
 */
void copyRawStringBody(SpliceContext& ctx, size_t& idx, std::string_view delim)
{
    while (idx < ctx.raw.size()) {
        if (isCrLf(ctx.raw, idx)) {
            ++idx;
            continue;
        }
        if (isRawStringClose(ctx.raw, idx, delim)) {
            for (size_t k = 0; k <= (delim.size() + 1); ++k) {
                ctx.push(ctx.raw[idx + k], idx + k);
            }
            idx += delim.size() + 1;
            return;
        }
        ctx.push(ctx.raw[idx], idx);
        ++idx;
    }
}

/**
 * @brief Copy a raw string literal verbatim while normalising CRLF endings.
 * @param ctx Active splice context.
 * @param idx Current input cursor, advanced past closing quote.
 * @return True when a raw string literal was matched and copied.
 */
bool tryCopyRawString(SpliceContext& ctx, size_t& idx)
{
    size_t prefLen = 0;
    if (!ctx.inPlainCode() || !matchRawPrefix(ctx.raw, idx, prefLen)) {
        return false;
    }
    const size_t delimStart = idx + prefLen;
    size_t delimEnd         = delimStart;
    while ((delimEnd < ctx.raw.size()) && isRawDelimChar(ctx.raw, delimEnd, delimStart)) {
        ++delimEnd;
    }
    if ((delimEnd >= ctx.raw.size()) || (ctx.raw[delimEnd] != '(')) {
        return false;
    }
    const std::string_view delim(ctx.raw.data() + delimStart, delimEnd - delimStart);
    for (size_t k = idx; k <= delimEnd; ++k) {
        if (!isCrLf(ctx.raw, k)) {
            ctx.push(ctx.raw[k], k);
        }
    }
    idx = delimEnd + 1;
    copyRawStringBody(ctx, idx, delim);
    return true;
}

/**
 * @brief Advance past a backslash-newline line continuation if present.
 * @param raw Source buffer.
 * @param idx Current input cursor, advanced when spliced.
 * @return True when a continuation was skipped.
 */
bool skipLineContinuation(const std::string& raw, size_t& idx)
{
    if (raw[idx] != '\\') {
        return false;
    }
    if (((idx + 1) < raw.size()) && (raw[idx + 1] == '\n')) {
        ++idx;
        return true;
    }
    if (((idx + 2) < raw.size()) && (raw[idx + 1] == '\r') && (raw[idx + 2] == '\n')) {
        idx += 2;
        return true;
    }
    return false;
}

/**
 * @brief Update quote state while inside a string or character literal.
 * @param ctx Active splice context.
 * @param idx Current input cursor.
 * @return True if an escaped byte was already emitted and consumed.
 */
bool stepQuotedSpliceState(SpliceContext& ctx, size_t& idx)
{
    const char ch = ctx.raw[idx];
    if ((ch == '\\') && ((idx + 1) < ctx.raw.size())) {
        ctx.push(ch, idx);
        ++idx;
        ctx.push(ctx.raw[idx], idx);
        return true;
    }
    if (ctx.inStr && (ch == '"')) {
        ctx.inStr = false;
    } else if (ctx.inChar && (ch == '\'')) {
        ctx.inChar = false;
    } else {
        // Quote character remains open.
    }
    return false;
}

/**
 * @brief Enter comment or quote mode from plain source code.
 * @param ctx Active splice context.
 * @param ch Current byte.
 * @param next Next byte or null terminator.
 */
void enterPlainSpliceState(SpliceContext& ctx, char ch, char next)
{
    if ((ch == '/') && (next == '/')) {
        ctx.inLineComment = true;
    } else if ((ch == '/') && (next == '*')) {
        ctx.inBlockComment = true;
    } else if (ch == '"') {
        ctx.inStr = true;
    } else if (ch == '\'') {
        ctx.inChar = true;
    } else {
        // Plain code byte requires no state change.
    }
}

/**
 * @brief Update comment and quote tracking state for one plain or quoted byte.
 * @param ctx Active splice context.
 * @param idx Current input cursor.
 * @return True if an escaped quote byte was already emitted and consumed.
 */
bool stepSpliceState(SpliceContext& ctx, size_t& idx)
{
    const char ch   = ctx.raw[idx];
    const char next = ((idx + 1) < ctx.raw.size()) ? ctx.raw[idx + 1] : '\0';
    if (ctx.inLineComment) {
        ctx.inLineComment = (ch != '\n');
        return false;
    }
    if (ctx.inBlockComment) {
        ctx.inBlockComment = !((ch == '*') && (next == '/'));
        return false;
    }
    if (ctx.inStr || ctx.inChar) {
        return stepQuotedSpliceState(ctx, idx);
    }
    enterPlainSpliceState(ctx, ch, next);
    return false;
}

/**
 * @brief Described encoding prefix consumed before a string or character literal.
 */
struct PrefixedLiteralSpec {
    bool matched { false }; ///< True when a prefix matched at cursor.
    size_t consumeLen { 0 }; ///< Prefix bytes to skip.
    LiteralEncoding enc { LiteralEncoding::Ordinary }; ///< Literal encoding.
    bool isChar { false }; ///< True for character literal.
    bool isRaw { false }; ///< True for raw string literal.
};

/**
 * @brief Match a u, U, or L literal prefix at the start of tail.
 * @param tail Remaining source slice.
 * @return Matched prefix specification or unmatched default.
 */
PrefixedLiteralSpec matchWidePrefixedLiteral(std::string_view tail)
{
    if ((tail.size() < 2) || !isWideRawPrefixChar(tail[0])) {
        return PrefixedLiteralSpec {};
    }
    LiteralEncoding enc = LiteralEncoding::Wide;
    if (tail[0] == 'u') {
        enc = LiteralEncoding::Utf16;
    } else if (tail[0] == 'U') {
        enc = LiteralEncoding::Utf32;
    } else {
        enc = LiteralEncoding::Wide;
    }
    if ((tail.size() >= 3) && (tail.substr(1, 2) == "R\"")) {
        return PrefixedLiteralSpec { true, 3, enc, false, true };
    }
    if ((tail[1] == '"') || (tail[1] == '\'')) {
        return PrefixedLiteralSpec { true, 2, enc, tail[1] == '\'', false };
    }
    return PrefixedLiteralSpec {};
}

/**
 * @brief Detect a u8/u/U/L/R literal prefix at buffer[cursor..].
 * @param buffer Spliced source buffer.
 * @param cursor Current byte offset.
 * @return Matched prefix specification.
 */
PrefixedLiteralSpec matchPrefixedLiteral(const std::string& buffer, size_t cursor)
{
    const std::string_view tail(buffer.data() + cursor, buffer.size() - cursor);
    if (tail.starts_with("u8R\"")) {
        return PrefixedLiteralSpec { true, 4, LiteralEncoding::Utf8, false, true };
    }
    if (tail.starts_with("u8\"") || tail.starts_with("u8'")) {
        return PrefixedLiteralSpec { true, 3, LiteralEncoding::Utf8, tail[2] == '\'', false };
    }
    const PrefixedLiteralSpec wide = matchWidePrefixedLiteral(tail);
    if (wide.matched) {
        return wide;
    }
    if (tail.starts_with("R\"")) {
        return PrefixedLiteralSpec { true, 2, LiteralEncoding::Ordinary, false, true };
    }
    return PrefixedLiteralSpec {};
}

/**
 * @brief Validate a non-ASCII UTF-8 byte sequence as an identifier start.
 * @param s Active lex stream.
 * @return True when valid or ASCII, false after advancing past invalid bytes.
 */
bool validateUtf8IdentStart(LexStream& s)
{
    if (static_cast<unsigned char>(s.peek()) < 0x80u) {
        return true;
    }
    uint32_t cp = 0;
    size_t len  = 0;
    if (decodeUtf8At(s.buffer, s.cursor, cp, len) && isUnicodeXidStart(cp)) {
        return true;
    }
    s.cursor += (len > 0) ? len : 1;
    s.diagnostics.emitError(compiler::diag::DiagnosticId::UnexpectedCharacter, s.loc, "invalid UTF-8 identifier start");
    return false;
}

/**
 * @brief Check whether ch starts a numeric literal given the current stream lookahead.
 * @param ch First consumed byte.
 * @param next Peeked following byte.
 * @return True for decimal digits or a dot followed by a digit.
 */
bool isNumericLiteralStart(char ch, char next)
{
    const bool isDigit = (std::isdigit(static_cast<unsigned char>(ch)) != 0);
    const bool isDot   = (ch == '.') && (std::isdigit(static_cast<unsigned char>(next)) != 0);
    return isDigit || isDot;
}

/**
 * @brief Advance past a block comment body until the closing marker.
 * @param s Active lex stream positioned right after the opening marker.
 */
void skipBlockCommentBody(LexStream& s)
{
    bool closed = false;
    while (s.cursor < s.buffer.size()) {
        if ((s.peek() == '*') && (s.peek(1) == '/')) {
            s.advance();
            s.advance();
            closed = true;
            break;
        }
        s.advance();
    }
    if (!closed) {
        s.diagnostics.emitError(compiler::diag::DiagnosticId::UnterminatedBlockComment, s.loc);
    }
}

} // namespace

Lexer::Lexer(
    const compiler::diag::SourceManager& sourceManager, compiler::diag::DiagnosticsEngine& diagnostics, uint32_t fileId)
    : sourceManager_(sourceManager)
    , diagnostics_(diagnostics)
    , fileId_(fileId)
{
    const compiler::diag::SourceFile* file = sourceManager_.getFile(fileId_);
    if (file == nullptr) {
        return;
    }
    spliceRawStringAware(file->content);
}

void Lexer::spliceRawStringAware(const std::string& raw)
{
    // [ISO/IEC 14882:2024 §5.2] Phase 1 & 2: normalise CRLF and splice lines outside raw string literals.
    buffer_.reserve(raw.size());
    originalOffsets_.reserve(raw.size());
    SpliceContext ctx { raw, buffer_, originalOffsets_ };
    for (size_t idx = 0; idx < raw.size(); ++idx) {
        if (isCrLf(raw, idx) || tryCopyRawString(ctx, idx)) {
            continue;
        }
        if (skipLineContinuation(raw, idx) || stepSpliceState(ctx, idx)) {
            continue;
        }
        ctx.push(raw[idx], idx);
    }
}

std::vector<Token> Lexer::tokenize()
{
    std::vector<Token> tokens;
    while (true) {
        Token tok = nextToken();
        tokens.push_back(tok);
        if (tok.kind == TokenKind::EndOfFile) {
            break;
        }
    }
    return tokens;
}

Token Lexer::nextToken()
{
    skipWhitespaceAndComments();
    if (cursor_ >= buffer_.size()) {
        return makeToken(TokenKind::EndOfFile, "", locationAt(cursor_));
    }
    const size_t start                       = cursor_;
    const compiler::diag::SourceLocation loc = locationAt(start);
    LexStream stream { buffer_, cursor_, diagnostics_, loc };
    // [ISO/IEC 14882:2024 §5.13.5] Prefixed raw, UTF-8, UTF-16, UTF-32, and wide literals.
    const PrefixedLiteralSpec pref = matchPrefixedLiteral(buffer_, cursor_);
    if (pref.matched) {
        cursor_ += pref.consumeLen;
        return scanStringOrCharLiteral(start, pref.enc, pref.isChar, pref.isRaw, loc);
    }
    // [ISO/IEC 14882:2024 §5.10] ASCII, UTF-8, and UCN identifiers.
    if (startsIdentifierLike(buffer_, cursor_)) {
        if (!validateUtf8IdentStart(stream)) {
            return nextToken();
        }
        return scanIdentifierOrUcn(start, loc);
    }
    const char ch = advance();
    // [ISO/IEC 14882:2024 §5.13.2, §5.13.4] Integer, octal, hex float, and decimal float literals.
    if (isNumericLiteralStart(ch, peek())) {
        return scanNumericLiteral(start, ch, loc);
    }
    // [ISO/IEC 14882:2024 §5.13.3, §5.13.5] Ordinary character and string literals.
    if ((ch == '\'') || (ch == '"')) {
        return scanStringOrCharLiteral(start, LiteralEncoding::Ordinary, ch == '\'', false, loc);
    }
    Token tok;
    if (tryLexPunctuator(stream, ch, tok)) {
        return tok;
    }
    diagnostics_.emitError(compiler::diag::DiagnosticId::UnexpectedCharacter, loc, std::string(1, ch));
    return nextToken();
}

Token Lexer::scanIdentifierOrUcn(size_t start, const compiler::diag::SourceLocation& loc)
{
    (void)start;
    LexStream stream { buffer_, cursor_, diagnostics_, loc };
    std::string text;
    while (cursor_ < buffer_.size()) {
        const bool isStart = text.empty();
        const char ch      = peek();
        if (isStart ? isAsciiIdentStart(ch) : isAsciiIdentContinue(ch)) {
            text.push_back(advance());
        } else if ((ch == '\\') && (peek(1) == 'N')) {
            consumeIdentNamedUcn(stream, isStart, text);
        } else if ((ch == '\\') && ((peek(1) == 'u') || (peek(1) == 'U'))) {
            consumeIdentHexUcn(stream, isStart, text);
        } else if ((static_cast<unsigned char>(ch) >= 0x80u) && consumeIdentUtf8(stream, isStart, text)) {
            continue;
        } else {
            break;
        }
    }
    const TokenKind kind = classifyKeyword(text);
    return makeToken(kind, std::move(text), loc);
}

Token Lexer::scanNumericLiteral(size_t start, char firstChar, const compiler::diag::SourceLocation& loc)
{
    LexStream stream { buffer_, cursor_, diagnostics_, loc };
    NumericScanState st;
    if ((firstChar == '0') && ((peek() == 'x') || (peek() == 'X'))) {
        scanHexLiteral(stream, st);
    } else if ((firstChar == '0') && ((peek() == 'b') || (peek() == 'B'))) {
        scanBinaryLiteral(stream, st);
    } else {
        scanDecimalOrFloatLiteral(stream, st, firstChar);
    }
    std::string suffix;
    while (suffix.empty() ? isAsciiIdentStart(peek()) : isAsciiIdentContinue(peek())) {
        suffix.push_back(advance());
    }
    if (st.isFloatLit) {
        return buildFloatLiteralToken(stream, st, start, suffix);
    }
    return buildIntLiteralToken(stream, st, start, suffix);
}

Token Lexer::scanStringOrCharLiteral(
    size_t start, LiteralEncoding enc, bool isChar, bool isRaw, const compiler::diag::SourceLocation& loc)
{
    LexStream stream { buffer_, cursor_, diagnostics_, loc };
    std::string decoded;
    uint32_t firstCp = 0;
    bool hasFirstCp  = false;
    if (isRaw) {
        scanRawStringBody(stream, decoded);
    } else {
        const char quote = isChar ? '\'' : '"';
        size_t charCount = 0;
        while ((cursor_ < buffer_.size()) && (peek() != quote)) {
            const char c = advance();
            uint32_t cp  = 0;
            if ((c == '\\') && (cursor_ < buffer_.size())) {
                decoded.append(decodeEscapeSequence(loc, cp));
            } else {
                cp = appendLiteralCharByte(stream, c, isChar, decoded);
            }
            if (!hasFirstCp) {
                firstCp    = cp;
                hasFirstCp = true;
            }
            ++charCount;
        }
        if (peek() == quote) {
            advance();
        }
        if (isChar) {
            validatePrefixedCharLiteral(stream, enc, charCount, firstCp);
        }
    }
    std::string udlSuffix;
    if (hasUdlIdentStart(buffer_, cursor_)) {
        udlSuffix = scanIdentifierOrUcn(cursor_, loc).lexeme;
    }
    const LiteralTokenMeta meta { start, enc, isChar, firstCp };
    return buildStringOrCharToken(stream, meta, std::move(decoded), std::move(udlSuffix));
}

std::string Lexer::decodeEscapeSequence(const compiler::diag::SourceLocation& loc, uint32_t& outCodepoint)
{
    LexStream stream { buffer_, cursor_, diagnostics_, loc };
    const char esc = advance();
    if (matchSimpleEscape(esc, outCodepoint)) {
        return std::string(1, static_cast<char>(outCodepoint));
    }
    switch (esc) {
    case 'o':
        return decodeDelimitedOctalEscape(stream, outCodepoint);
    case 'x':
        return decodeHexEscape(stream, outCodepoint);
    case 'u':
    case 'U':
        return decodeUcnEscape(stream, esc == 'U', outCodepoint);
    case 'N':
        return decodeNamedLiteralEscape(stream, outCodepoint);
    default:
        if ((esc >= '0') && (esc <= '7')) {
            return decodeLegacyOctalEscape(stream, esc, outCodepoint);
        }
        outCodepoint = static_cast<unsigned char>(esc);
        return std::string(1, esc);
    }
}

void Lexer::skipWhitespaceAndComments()
{
    while (cursor_ < buffer_.size()) {
        const char ch = peek();
        if (std::isspace(static_cast<unsigned char>(ch)) != 0) {
            advance();
        } else if ((ch == '/') && (peek(1) == '/')) {
            // [ISO/IEC 14882:2024 §5.2] Phase 3: replace single-line comments.
            advance();
            advance();
            while ((cursor_ < buffer_.size()) && (peek() != '\n')) {
                advance();
            }
        } else if ((ch == '/') && (peek(1) == '*')) {
            // [ISO/IEC 14882:2024 §5.2] Phase 3: replace block comments.
            const compiler::diag::SourceLocation startLoc = locationAt(cursor_);
            advance();
            advance();
            LexStream stream { buffer_, cursor_, diagnostics_, startLoc };
            skipBlockCommentBody(stream);
        } else {
            break;
        }
    }
}

char Lexer::peek(size_t lookahead) const
{
    if ((cursor_ + lookahead) >= buffer_.size()) {
        return '\0';
    }
    return buffer_[cursor_ + lookahead];
}

char Lexer::advance()
{
    if (cursor_ >= buffer_.size()) {
        return '\0';
    }
    return buffer_[cursor_++];
}

compiler::diag::SourceLocation Lexer::locationAt(size_t normalisedOffset) const
{
    if (originalOffsets_.empty()) {
        return sourceManager_.resolveLocation(fileId_, 0);
    }
    const size_t idx = normalisedOffset < originalOffsets_.size() ? normalisedOffset : (originalOffsets_.size() - 1);
    return sourceManager_.resolveLocation(fileId_, originalOffsets_[idx]);
}

} // namespace compiler::lex
