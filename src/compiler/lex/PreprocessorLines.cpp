/**
 * @file PreprocessorLines.cpp
 * @brief Logical line splicing, raw string tracking, and multiline macro call joining.
 */
#include "PreprocessorInternal.hpp"

/// @cond INTERNAL
namespace compiler::lex {

namespace {

/**
 * @brief Mutable lexer state while splitting raw source text into logical lines.
 */
struct LineSplitState {
    std::string current; ///< Accumulated text for the active logical line.
    uint32_t rawLine { 1u }; ///< Current one-based raw physical line number.
    uint32_t startRaw { 1u }; ///< Start raw line of the active logical line.
    bool inRaw { false }; ///< True inside a raw string literal.
    std::string rawDelim; ///< Active raw string delimiter.
    bool inStr { false }; ///< True inside a double-quoted literal.
    bool inChar { false }; ///< True inside a single-quoted literal.
    bool inLineCom { false }; ///< True inside a single-line comment.
    bool inBlockCom { false }; ///< True inside a block comment.

    /**
     * @brief Flush the active logical line into out and advance raw line counters.
     * @param out Destination logical line table.
     */
    void flush(LogicalLines& out)
    {
        out.text.push_back(std::move(current));
        out.startRaw.push_back(startRaw);
        out.endRaw.push_back(rawLine);
        current.clear();
        ++rawLine;
        startRaw = rawLine;
    }
};

/**
 * @brief Process one byte while splitting inside a raw string literal.
 * @param text Source buffer.
 * @param idx Active byte index, advanced when closing a raw literal.
 * @param st Active split state.
 * @param out Destination logical line table.
 */
void stepSplitRawByte(std::string_view text, size_t& idx, LineSplitState& st, LogicalLines& out)
{
    const char ch = text[idx];
    if (ch == '\n') {
        st.flush(out);
        return;
    }
    if (isRawStringClosing(text, idx, st.rawDelim)) {
        st.current.append(text.substr(idx, 2 + st.rawDelim.size()));
        idx += 1 + st.rawDelim.size();
        st.inRaw = false;
        return;
    }
    st.current.push_back(ch);
}

/**
 * @brief Advance past a backslash-newline continuation during line splitting.
 * @param text Source buffer.
 * @param idx Active byte index.
 * @param rawLine Incremented physical line counter.
 * @return True when a continuation sequence was consumed.
 */
bool skipSplitContinuation(std::string_view text, size_t& idx, uint32_t& rawLine)
{
    if (text[idx] != '\\') {
        return false;
    }
    if (((idx + 1) < text.size()) && (text[idx + 1] == '\n')) {
        ++idx;
        ++rawLine;
        return true;
    }
    if (((idx + 2) < text.size()) && (text[idx + 1] == '\r') && (text[idx + 2] == '\n')) {
        idx += 2;
        ++rawLine;
        return true;
    }
    return false;
}

/**
 * @brief Update comment and quote flags for one byte outside raw string literals.
 * @param text Source buffer.
 * @param idx Active byte index, advanced for escaped bytes in quotes.
 * @param st Active split state.
 * @return True if the byte was already appended to st.current.
 */
bool updateSplitLexState(std::string_view text, size_t& idx, LineSplitState& st)
{
    const char ch = text[idx];
    if (st.inLineCom) {
        st.inLineCom = (ch != '\n');
        return false;
    }
    if (st.inBlockCom) {
        st.inBlockCom = !matchesPair(text, idx, '*', '/');
        return false;
    }
    if (stepActiveQuote(text, idx, st.inStr, st.inChar, &st.current)) {
        return true;
    }
    if (matchesPair(text, idx, '/', '/')) {
        st.inLineCom = true;
    } else if (matchesPair(text, idx, '/', '*')) {
        st.inBlockCom = true;
    } else {
        tryEnterQuote(ch, st.inStr, st.inChar);
    }
    return false;
}

/**
 * @brief Try entering a raw string literal when currently in plain code.
 * @param text Source buffer.
 * @param idx Active byte index, advanced to opening '(' when matched.
 * @param st Active split state.
 * @return True when a raw string literal header was consumed.
 */
bool tryBeginSplitRaw(std::string_view text, size_t& idx, LineSplitState& st)
{
    if (st.inLineCom || st.inBlockCom || st.inStr || st.inChar) {
        return false;
    }
    size_t bodyStart = 0;
    if (!matchRawStringStart(text, idx, st.rawDelim, bodyStart)) {
        return false;
    }
    st.current.append(text.substr(idx, bodyStart - idx));
    idx      = bodyStart - 1;
    st.inRaw = true;
    return true;
}

/**
 * @brief Advance past one raw-string body byte when tracking cross-line state.
 * @param line Effective line text.
 * @param i Active cursor, advanced past closing delimiter when matched.
 * @param st Cross-line lexical state.
 */
void stepCrossLineRaw(std::string_view line, size_t& i, LineLexState& st)
{
    if (isRawStringClosing(line, i, st.rawDelim)) {
        st.inRawString = false;
        i += 1 + st.rawDelim.size();
    }
}

} // namespace

/**
 * @brief Split raw source text into CRLF-normalised, line-spliced logical lines.
 * @param text Raw source buffer.
 * @return LogicalLines preserving raw line spans and raw string interiors.
 */
LogicalLines splitLogicalLines(std::string_view text)
{
    LogicalLines out;
    LineSplitState st;
    for (size_t idx = 0; idx < text.size(); ++idx) {
        if (matchesPair(text, idx, '\r', '\n')) {
            continue;
        }
        if (st.inRaw) {
            stepSplitRawByte(text, idx, st, out);
            continue;
        }
        if (tryBeginSplitRaw(text, idx, st) || skipSplitContinuation(text, idx, st.rawLine)
            || updateSplitLexState(text, idx, st)) {
            continue;
        }
        if (text[idx] == '\n') {
            st.flush(out);
        } else {
            st.current.push_back(text[idx]);
        }
    }
    if (!st.current.empty()) {
        st.flush(out);
    }
    return out;
}

/**
 * @brief Strip a trailing single-line comment outside quotes and block comments.
 * @param text Single source line view.
 * @return Line text truncated before '//' when present.
 */
std::string stripLineCommentText(std::string_view text)
{
    bool lStr = false;
    bool lChr = false;
    bool blk  = false;
    for (size_t i = 0; i < text.size(); ++i) {
        if (blk) {
            if (matchesPair(text, i, '*', '/')) {
                blk = false;
                ++i;
            }
            continue;
        }
        if (stepActiveQuote(text, i, lStr, lChr, nullptr)) {
            continue;
        }
        if (matchesPair(text, i, '/', '*')) {
            blk = true;
            ++i;
            continue;
        }
        if (matchesPair(text, i, '/', '/')) {
            return std::string(text.substr(0, i));
        }
        tryEnterQuote(text[i], lStr, lChr);
    }
    return std::string(text);
}

/**
 * @brief Advance parenthesis depth for a continuation line of a multi-line macro call.
 * @param nline Continuation line text.
 * @param blkCmt Active block-comment flag updated across the line.
 * @param depth Active parenthesis depth updated in place.
 */
void updateContinuationParenDepth(std::string_view nline, bool& blkCmt, int& depth)
{
    bool lStr = false;
    bool lChr = false;
    for (size_t i = 0; i < nline.size(); ++i) {
        if (!blkCmt && !lStr && !lChr && matchesPair(nline, i, '/', '/')) {
            return;
        }
        if (consumeNonCodeSpan(nline, i, blkCmt, lStr, lChr)) {
            continue;
        }
        if (nline[i] == '(') {
            ++depth;
        } else if (nline[i] == ')') {
            --depth;
            if (depth == 0) {
                return;
            }
        } else {
            // Non-parenthesis character inside macro arguments.
        }
    }
}

/**
 * @brief Update active macro call parenthesis depth for one code character.
 * @param ch Current code byte.
 * @param call Active macro-call paren state.
 */
void stepMacroParenChar(char ch, MacroCallScanState& call)
{
    if (ch == '(') {
        ++call.depth;
    } else if (ch == ')') {
        --call.depth;
        call.inCall = (call.depth > 0);
    } else {
        // Non-parenthesis token leaves depth unchanged.
    }
}

/**
 * @brief Update cross-line block comment and raw string tracking after processing one line.
 * @param effectiveLine Processed non-directive line content.
 * @param st Persistent cross-line lexical state.
 */
void trackCrossLineState(std::string_view effectiveLine, LineLexState& st)
{
    bool lineStr  = false;
    bool lineChar = false;
    for (size_t i = 0; i < effectiveLine.size(); ++i) {
        if (st.inRawString) {
            stepCrossLineRaw(effectiveLine, i, st);
            continue;
        }
        if (st.inBlockComment || lineStr || lineChar) {
            consumeNonCodeSpan(effectiveLine, i, st.inBlockComment, lineStr, lineChar);
            continue;
        }
        if (matchesPair(effectiveLine, i, '/', '/')) {
            return;
        }
        if (matchesPair(effectiveLine, i, '/', '*')) {
            st.inBlockComment = true;
            ++i;
            continue;
        }
        size_t bodyStart = 0;
        if (matchRawStringStart(effectiveLine, i, st.rawDelim, bodyStart)) {
            st.inRawString = true;
            i              = bodyStart - 1;
            continue;
        }
        tryEnterQuote(effectiveLine[i], lineStr, lineChar);
    }
}

/**
 * @brief Join multi-line function-like macro invocations starting on effectiveLine.
 * @param logical Full logical line buffer.
 * @param lineIdx Current logical line index, advanced across joined lines.
 * @param scanBlk Active block-comment flag updated across joined lines.
 * @param openDepth Initial unclosed parenthesis depth (> 0).
 * @param outExtraNewlines Output count of extra trailing newlines to emit.
 * @return Joined single logical line text.
 */
std::string joinMultilineMacroCall(
    const LogicalLines& logical, size_t& lineIdx, bool& scanBlk, int openDepth, size_t& outExtraNewlines)
{
    std::string joined = stripLineCommentText(logical.text[lineIdx]);
    outExtraNewlines   = 0;
    while ((openDepth > 0) && ((lineIdx + 1) < logical.text.size())) {
        const std::string_view nextTrim = trimSpaces(logical.text[lineIdx + 1]);
        if (!scanBlk && !nextTrim.empty() && (nextTrim.front() == '#')) {
            break;
        }
        ++lineIdx;
        ++outExtraNewlines;
        joined.push_back(' ');
        joined.append(stripLineCommentText(logical.text[lineIdx]));
        updateContinuationParenDepth(logical.text[lineIdx], scanBlk, openDepth);
    }
    return joined;
}

/**
 * @brief Return true when a trimmed logical line starts a preprocessor directive.
 * @param st Active cross-line lexical state.
 * @param trimmed Whitespace-trimmed logical line text.
 * @return True when the line is a directive.
 */
bool isDirectiveStartLine(const LineLexState& st, std::string_view trimmed)
{
    return !st.inBlockComment && !st.inRawString && !trimmed.empty() && (trimmed.front() == '#');
}

/**
 * @brief Skip past a block comment opened on a preceding directive line.
 * @param line Full logical line text.
 * @param st Cross-line lexical state updated when closing marker is found.
 * @param outEffective Resulting effective line slice after closing marker.
 * @return True when a live tail remains.
 */
bool stripPendingDirectiveComment(std::string_view line, LineLexState& st, std::string_view& outEffective)
{
    outEffective = line;
    if (!st.blockCommentFromDirective) {
        return true;
    }
    const size_t closePos = line.find("*/");
    if (closePos == std::string::npos) {
        return false;
    }
    st.inBlockComment            = false;
    st.blockCommentFromDirective = false;
    outEffective                 = line.substr(closePos + 2);
    return true;
}

/**
 * @brief Count newline characters appended inside outText[start..end).
 * @param outText Output buffer.
 * @param start Inclusive start index.
 * @return Number of '\n' bytes in range.
 */
uint32_t countAppendedNewlines(std::string_view outText, size_t start)
{
    uint32_t count = 0u;
    for (size_t k = start; k < outText.size(); ++k) {
        if (outText[k] == '\n') {
            ++count;
        }
    }
    return count;
}

/**
 * @brief Compute one-based logical line number clamped to at least 1.
 * @param physicalLine One-based physical line number.
 * @param lineDelta Active #line offset delta.
 * @return One-based logical line number.
 */
uint32_t computeLogicalLine(size_t physicalLine, int64_t lineDelta)
{
    const int64_t logicalSigned = static_cast<int64_t>(physicalLine) + lineDelta;
    return (logicalSigned > 0) ? static_cast<uint32_t>(logicalSigned) : 1u;
}

/**
 * @brief Return true when the loop records origin mapping before stepping lineIdx.
 * @param isActive True when conditional stack is active.
 * @param lexState Active cross-line lexical state.
 * @param line Full logical line text.
 * @return True when line emits live tokens outside a directive header.
 */
bool shouldRecordLineOrigin(bool isActive, const LineLexState& lexState, std::string_view line)
{
    return isActive && !isDirectiveStartLine(lexState, trimSpaces(line)) && !lexState.blockCommentFromDirective;
}

} // namespace compiler::lex
/// @endcond
