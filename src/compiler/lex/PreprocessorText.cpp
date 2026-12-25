/**
 * @file PreprocessorText.cpp
 * @brief Text trimming, quoting, comment stripping, and argument splitting helpers.
 */
#include "PreprocessorInternal.hpp"

#include <cctype>

/// @cond INTERNAL
namespace compiler::lex {

namespace {

/**
 * @brief Check whether a byte is an ASCII whitespace character collapsed by stringification.
 * @param ch Candidate character.
 * @return True for space, tab, CR, or LF.
 */
bool isArgWhitespace(char ch)
{
    return (ch == ' ') || (ch == '\t') || (ch == '\r') || (ch == '\n');
}

/**
 * @brief Collapse runs of whitespace outside quoted literals in a macro argument.
 * @param raw Raw trimmed argument string.
 * @return Whitespace-collapsed string.
 */
std::string collapseMacroArgSpaces(std::string_view raw)
{
    std::string collapsed;
    collapsed.reserve(raw.size());
    bool inStr        = false;
    bool inChar       = false;
    bool pendingSpace = false;
    for (size_t i = 0; i < raw.size(); ++i) {
        if (stepActiveQuote(raw, i, inStr, inChar, &collapsed)) {
            continue;
        }
        const char ch = raw[i];
        if (isArgWhitespace(ch)) {
            pendingSpace = pendingSpace || !collapsed.empty();
            continue;
        }
        if (pendingSpace) {
            collapsed.push_back(' ');
            pendingSpace = false;
        }
        tryEnterQuote(ch, inStr, inChar);
        collapsed.push_back(ch);
    }
    return collapsed;
}

/**
 * @brief Return the byte length of a raw string literal prefix at text[pos..].
 * @param text Source text buffer.
 * @param pos Candidate start byte index.
 * @return Prefix length through the opening quote, or 0 when absent.
 */
size_t rawStringPrefixLen(std::string_view text, size_t pos)
{
    const std::string_view tail = text.substr(pos);
    if (tail.starts_with("u8R\"")) {
        return 4;
    }
    if ((tail.size() >= 3) && ((tail[0] == 'u') || (tail[0] == 'U') || (tail[0] == 'L'))
        && (tail.substr(1, 2) == "R\"")) {
        return 3;
    }
    if (tail.starts_with("R\"")) {
        return 2;
    }
    return 0;
}

/**
 * @brief Check whether text[dEnd] can belong to a raw string delimiter starting at dStart.
 * @param text Source text buffer.
 * @param dEnd Candidate delimiter byte index.
 * @param dStart Start offset of the delimiter.
 * @return True when valid.
 */
bool isRawDelimByte(std::string_view text, size_t dEnd, size_t dStart)
{
    const char ch        = text[dEnd];
    const bool notMarker = (ch != '(') && (ch != ')') && (ch != '\\');
    const bool notSpace  = (std::isspace(static_cast<unsigned char>(ch)) == 0);
    return notMarker && notSpace && ((dEnd - dStart) <= 16);
}

} // namespace

/**
 * @brief Trim leading and trailing ASCII whitespace from a string view.
 * @param sv Input view.
 * @return Trimmed view.
 */
std::string_view trimSpaces(std::string_view sv)
{
    while (!sv.empty() && ((sv.front() == ' ') || (sv.front() == '\t') || (sv.front() == '\r'))) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && ((sv.back() == ' ') || (sv.back() == '\t') || (sv.back() == '\r'))) {
        sv.remove_suffix(1);
    }
    return sv;
}

/**
 * @brief Check if an ASCII character can start a C++ identifier.
 * @param ch Candidate character.
 * @return True for letters and underscore.
 */
bool isIdentStart(char ch)
{
    const unsigned char uch = static_cast<unsigned char>(ch);
    return (std::isalpha(uch) != 0) || (ch == '_');
}

/**
 * @brief Check if an ASCII character is valid inside a C++ identifier.
 * @param ch Candidate character.
 * @return True for letters, digits, and underscore.
 */
bool isIdentChar(char ch)
{
    const unsigned char uch = static_cast<unsigned char>(ch);
    return (std::isalnum(uch) != 0) || (ch == '_');
}

/**
 * @brief Step quote tracking state for one byte inside a string or character literal.
 * @param text Source text view.
 * @param i Active byte index, incremented when consuming an escaped byte.
 * @param inStr Active double-quote literal flag.
 * @param inChar Active single-quote literal flag.
 * @param out Optional destination string to append consumed bytes into.
 * @return True when the byte belonged to an active quoted literal.
 */
bool stepActiveQuote(std::string_view text, size_t& i, bool& inStr, bool& inChar, std::string* out)
{
    if (!inStr && !inChar) {
        return false;
    }
    const char ch = text[i];
    if (out != nullptr) {
        out->push_back(ch);
    }
    if ((ch == '\\') && ((i + 1) < text.size())) {
        ++i;
        if (out != nullptr) {
            out->push_back(text[i]);
        }
    } else if ((inStr && (ch == '"')) || (inChar && (ch == '\''))) {
        inStr  = false;
        inChar = false;
    } else {
        // Quoted literal stays open.
    }
    return true;
}

/**
 * @brief Update string or character quote flags when entering a quote delimiter.
 * @param ch Current byte outside comments and quotes.
 * @param inStr Set true on double quote.
 * @param inChar Set true on single quote.
 * @return True when a literal opened.
 */
bool tryEnterQuote(char ch, bool& inStr, bool& inChar)
{
    if (ch == '"') {
        inStr = true;
        return true;
    }
    if (ch == '\'') {
        inChar = true;
        return true;
    }
    return false;
}

/**
 * @brief Enclose raw macro argument text in quotes for stringification.
 * @param raw Raw trimmed argument string.
 * @return Escaped C++ string literal.
 */
std::string stringifyMacroArg(std::string_view raw)
{
    const std::string collapsed = collapseMacroArgSpaces(raw);
    std::string out;
    out.reserve(collapsed.size() + 4);
    out.push_back('"');
    for (char ch : collapsed) {
        if ((ch == '\\') || (ch == '"')) {
            out.push_back('\\');
        }
        out.push_back(ch);
    }
    out.push_back('"');
    return out;
}

/**
 * @brief Check if text[pos..] begins a C++23 raw string literal prefix.
 * @param text Source text buffer.
 * @param pos Candidate start byte index.
 * @param outDelim Extracted raw delimiter string.
 * @param outBodyStart Byte index right after the opening '('.
 * @return True when a valid raw string literal header starts at pos.
 */
bool matchRawStringStart(std::string_view text, size_t pos, std::string& outDelim, size_t& outBodyStart)
{
    if ((pos > 0) && isIdentChar(text[pos - 1])) {
        return false;
    }
    const size_t pref = rawStringPrefixLen(text, pos);
    if (pref == 0) {
        return false;
    }
    const size_t dStart = pos + pref;
    size_t dEnd         = dStart;
    while ((dEnd < text.size()) && isRawDelimByte(text, dEnd, dStart)) {
        ++dEnd;
    }
    if ((dEnd < text.size()) && (text[dEnd] == '(')) {
        outDelim     = std::string(text.substr(dStart, dEnd - dStart));
        outBodyStart = dEnd + 1;
        return true;
    }
    return false;
}

/**
 * @brief Return true if text[i..i+1] matches a two-character marker pair.
 * @param text Source text view.
 * @param i Start index.
 * @param first First expected character.
 * @param second Second expected character.
 * @return True when both characters match within bounds.
 */
bool matchesPair(std::string_view text, size_t i, char first, char second)
{
    return ((i + 1) < text.size()) && (text[i] == first) && (text[i + 1] == second);
}

/**
 * @brief Strip line and block comments from a directive argument view.
 * @param raw Raw directive text.
 * @param inBlockComment Set to true when a block comment stays open.
 * @return Cleaned directive text with comments removed.
 */
std::string stripDirectiveComments(std::string_view raw, bool& inBlockComment)
{
    std::string out;
    out.reserve(raw.size());
    bool inStr  = false;
    bool inChar = false;
    for (size_t i = 0; i < raw.size(); ++i) {
        if (inBlockComment) {
            if (matchesPair(raw, i, '*', '/')) {
                inBlockComment = false;
                out.push_back(' ');
                ++i;
            }
            continue;
        }
        if (stepActiveQuote(raw, i, inStr, inChar, &out)) {
            continue;
        }
        if (matchesPair(raw, i, '/', '/')) {
            break;
        }
        if (matchesPair(raw, i, '/', '*')) {
            inBlockComment = true;
            ++i;
            continue;
        }
        tryEnterQuote(raw[i], inStr, inChar);
        out.push_back(raw[i]);
    }
    return std::string(trimSpaces(out));
}

/**
 * @brief Split a balanced macro argument list into trimmed raw argument strings.
 * @param argText Text inside the outer invocation parentheses.
 * @return Vector of raw trimmed arguments.
 */
std::vector<std::string> splitMacroArgs(std::string_view argText)
{
    std::vector<std::string> args;
    if (trimSpaces(argText).empty()) {
        return args;
    }
    int parenDepth = 0;
    bool inStr     = false;
    bool inChar    = false;
    size_t start   = 0;
    for (size_t i = 0; i < argText.size(); ++i) {
        if (stepActiveQuote(argText, i, inStr, inChar, nullptr)) {
            continue;
        }
        const char ch = argText[i];
        if (tryEnterQuote(ch, inStr, inChar)) {
            continue;
        }
        if (ch == '(') {
            ++parenDepth;
        } else if ((ch == ')') && (parenDepth > 0)) {
            --parenDepth;
        } else if ((ch == ',') && (parenDepth == 0)) {
            args.emplace_back(trimSpaces(argText.substr(start, i - start)));
            start = i + 1;
        } else {
            // Character belongs to current argument.
        }
    }
    args.emplace_back(trimSpaces(argText.substr(start)));
    return args;
}

/**
 * @brief Return true if text[idx..] closes a raw string literal with delimiter delim.
 * @param text Source text buffer.
 * @param idx Current byte offset.
 * @param delim Active raw delimiter string.
 * @return True when ')delim"' matches at idx.
 */
bool isRawStringClosing(std::string_view text, size_t idx, std::string_view delim)
{
    if (text[idx] != ')') {
        return false;
    }
    if ((idx + 1 + delim.size()) >= text.size()) {
        return false;
    }
    if (text.substr(idx + 1, delim.size()) != delim) {
        return false;
    }
    return text[idx + 1 + delim.size()] == '"';
}

/**
 * @brief Skip horizontal ASCII spaces and tabs starting at pos.
 * @param text Source text view.
 * @param pos Cursor incremented past spaces and tabs.
 */
void skipHorizSpaces(std::string_view text, size_t& pos)
{
    while ((pos < text.size()) && ((text[pos] == ' ') || (text[pos] == '\t'))) {
        ++pos;
    }
}

/**
 * @brief Track one block-comment or quote-state transition while scanning macro parens.
 * @param text Source line view.
 * @param i Active cursor, advanced when consuming markers or escapes.
 * @param blkCmt Active block-comment flag.
 * @param lStr Active double-quote flag.
 * @param lChr Active single-quote flag.
 * @return True when scanning advances to the next character.
 */
bool consumeNonCodeSpan(std::string_view text, size_t& i, bool& blkCmt, bool& lStr, bool& lChr)
{
    if (blkCmt) {
        if (matchesPair(text, i, '*', '/')) {
            blkCmt = false;
            ++i;
        }
        return true;
    }
    if (stepActiveQuote(text, i, lStr, lChr, nullptr)) {
        return true;
    }
    if (matchesPair(text, i, '/', '*')) {
        blkCmt = true;
        ++i;
        return true;
    }
    return tryEnterQuote(text[i], lStr, lChr);
}

/**
 * @brief Check if an operator identifier starts at expr[pos] on word boundaries.
 * @param expr Full condition expression view.
 * @param pos Start byte offset.
 * @param op Exact operator keyword spelling.
 * @return True when op matches on non-identifier boundaries.
 */
bool isOperatorWordAt(std::string_view expr, size_t pos, std::string_view op)
{
    if (!expr.substr(pos).starts_with(op)) {
        return false;
    }
    const bool leftOk  = (pos == 0) || !isIdentChar(expr[pos - 1]);
    const bool rightOk = ((pos + op.size()) >= expr.size()) || !isIdentChar(expr[pos + op.size()]);
    return leftOk && rightOk;
}

/**
 * @brief Find the closing ')' matching an already-consumed '(' at pos-1.
 * @param text Source text view.
 * @param pos Byte offset right after '('; updated to closing ')' or text.size().
 * @return Remaining parenthesis depth (0 when matched).
 */
int scanBalancedParenEnd(std::string_view text, size_t& pos)
{
    int pDepth = 1;
    while ((pos < text.size()) && (pDepth > 0)) {
        if (text[pos] == '(') {
            ++pDepth;
        } else if (text[pos] == ')') {
            --pDepth;
            if (pDepth == 0) {
                return 0;
            }
        } else {
            // Character belongs to parenthesised payload.
        }
        ++pos;
    }
    return pDepth;
}

/**
 * @brief Advance past an identifier starting at text[idx].
 * @param text Source text view.
 * @param idx Start offset of identifier.
 * @return Exclusive end offset of identifier.
 */
size_t scanIdentEnd(std::string_view text, size_t idx)
{
    size_t end = idx + 1;
    while ((end < text.size()) && isIdentChar(text[end])) {
        ++end;
    }
    return end;
}

} // namespace compiler::lex
/// @endcond
