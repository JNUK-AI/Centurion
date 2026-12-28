/**
 * @file PreprocessorInternal.hpp
 * @brief Internal shared declarations across Preprocessor translation units.
 */
#pragma once

#include "compiler/lex/Preprocessor.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace compiler::lex {

/// @cond INTERNAL

/**
 * @brief Name/value pair for a predefined compiler macro.
 */
struct PredefinedMacroEntry {
    std::string_view name; ///< Macro identifier.
    std::string_view value; ///< Replacement text.
};

/**
 * @brief Logical source lines and their inclusive raw physical line spans.
 */
struct LogicalLines {
    std::vector<std::string> text; ///< Spliced logical line contents.
    std::vector<uint32_t> startRaw; ///< One-based start physical line number.
    std::vector<uint32_t> endRaw; ///< One-based end physical line number.
};

/**
 * @brief Persistent cross-line lexical state tracked while preprocessing a file buffer.
 */
struct LineLexState {
    bool inBlockComment { false }; ///< True inside a multi-line block comment.
    bool blockCommentFromDirective { false }; ///< True when block comment opened on a directive line.
    bool inRawString { false }; ///< True inside a multi-line raw string literal.
    std::string rawDelim; ///< Active raw string delimiter.
};

/**
 * @brief Active macro-call parenthesis tracking state for one logical line.
 */
struct MacroCallScanState {
    bool inCall { false }; ///< True once a function-like macro '(' was opened.
    int depth { 0 }; ///< Active parenthesis nesting depth inside the call.
};

/**
 * @brief Parsed representation of a #define directive independent of Preprocessor::MacroDef.
 */
struct ParsedMacroDef {
    std::string name; ///< Macro identifier.
    bool isFunctionLike { false }; ///< True when followed immediately by '('.
    std::vector<std::string> params; ///< Named parameter list.
    bool isVariadic { false }; ///< True when parameter list contains '...'.
    std::string body; ///< Unexpanded replacement text.
};

/**
 * @brief Parsed include header target name and search mode.
 */
struct ParsedIncludeArg {
    std::string headerName; ///< Unquoted header path.
    bool isSystem { false }; ///< True for angle-bracket include syntax.
};

/**
 * @brief Request parameters for locating a header file on disk.
 */
struct IncludeSearchRequest {
    std::string_view currentFile; ///< Path of the including file.
    std::string_view headerName; ///< Header path inside quotes or angle brackets.
    bool isSystem; ///< True for angle-bracket includes.
    bool isIncludeNext; ///< True for #include_next search semantics.
};

/**
 * @brief Diagnostic context for preprocessor directive errors and warnings.
 */
struct DirectiveDiagCtx {
    compiler::diag::DiagnosticsEngine& diagnostics; ///< Diagnostic sink.
    compiler::diag::SourceManager* sourceManager; ///< Optional source manager.
    const std::string& logicalFile; ///< Active logical file name.
};

/**
 * @brief Parsed metadata for an active preprocessor directive line.
 */
struct ActiveDirectiveCall {
    std::string_view cmd; ///< Directive name without '#'.
    std::string_view arg; ///< Comment-stripped argument text.
    std::string_view filePath; ///< Current physical file path.
    uint32_t logicalLine; ///< Current one-based logical line.
    uint32_t endRawLine; ///< End raw physical line of directive.
};

// Text, quote, comment, and token scanning helpers (PreprocessorText.cpp).
std::string_view trimSpaces(std::string_view sv);
bool isIdentStart(char ch);
bool isIdentChar(char ch);
bool stepActiveQuote(std::string_view text, size_t& i, bool& inStr, bool& inChar, std::string* out);
bool tryEnterQuote(char ch, bool& inStr, bool& inChar);
std::string stringifyMacroArg(std::string_view raw);
bool matchRawStringStart(std::string_view text, size_t pos, std::string& outDelim, size_t& outBodyStart);
bool matchesPair(std::string_view text, size_t i, char first, char second);
std::string stripDirectiveComments(std::string_view raw, bool& inBlockComment);
std::vector<std::string> splitMacroArgs(std::string_view argText);
void skipHorizSpaces(std::string_view text, size_t& pos);
bool isRawStringClosing(std::string_view text, size_t idx, std::string_view delim);
bool consumeNonCodeSpan(std::string_view text, size_t& i, bool& blkCmt, bool& lStr, bool& lChr);
bool isOperatorWordAt(std::string_view expr, size_t pos, std::string_view op);
int scanBalancedParenEnd(std::string_view text, size_t& pos);
size_t scanIdentEnd(std::string_view text, size_t idx);

// Logical line splitting and cross-line tracking (PreprocessorLines.cpp).
LogicalLines splitLogicalLines(std::string_view text);
std::string stripLineCommentText(std::string_view text);
void updateContinuationParenDepth(std::string_view nline, bool& blkCmt, int& depth);
void stepMacroParenChar(char ch, MacroCallScanState& call);
void trackCrossLineState(std::string_view effectiveLine, LineLexState& st);
std::string joinMultilineMacroCall(
    const LogicalLines& logical, size_t& lineIdx, bool& scanBlk, int openDepth, size_t& outExtraNewlines);
bool isDirectiveStartLine(const LineLexState& st, std::string_view trimmed);
bool stripPendingDirectiveComment(std::string_view line, LineLexState& st, std::string_view& outEffective);
uint32_t countAppendedNewlines(std::string_view outText, size_t start);
uint32_t computeLogicalLine(size_t physicalLine, int64_t lineDelta);
bool shouldRecordLineOrigin(bool isActive, const LineLexState& lexState, std::string_view line);

// Preprocessor constant expression parser (PreprocessorCondExpr.cpp).
int64_t evalCondExpr(std::string_view expr);

// Predefined macros, directives, and include resolution (PreprocessorDirectives.cpp).
const PredefinedMacroEntry* getPredefinedMacros(size_t& outCount);
bool readFileText(const std::filesystem::path& path, std::string& outText);
ParsedMacroDef parseDefinePayload(std::string_view arg);
std::string parseDirectiveHeader(std::string_view trimmed, bool& inBlockComment, std::string_view& outCmd);
ParsedIncludeArg parseIncludeTarget(std::string_view incArg);
std::string canonicalPathOrRaw(std::string_view rawPath);
std::vector<std::filesystem::path> buildIncludeCandidates(const IncludeSearchRequest& req,
    const std::vector<std::string>& includeDirs, const std::vector<std::string>& systemIncludeDirs);
bool isConditionalDirective(std::string_view cmd);
void applyLineDirectivePayload(
    std::string_view expLine, uint32_t endRawLine, int64_t& outDelta, std::string& outLogicalFile);
compiler::diag::SourceLocation makeDirectiveLoc(
    compiler::diag::SourceManager* sourceManager, const std::string& logicalFile, uint32_t logicalLine);
bool needsIncludeMacroExpand(std::string_view incArg);
void emitDirectiveDiagnostic(const DirectiveDiagCtx& ctx, bool isErr, uint32_t lineNum, std::string_view msg);
bool checkIncludeDepth(compiler::diag::DiagnosticsEngine& diagnostics, int depth);

/**
 * @brief Check whether text[i..] begins a function-like macro invocation and update state.
 * @tparam Pred Callable returning true when an identifier names a function-like macro.
 * @param text Effective source line text.
 * @param i Active cursor, advanced to '(' when matched or kept at last ident char.
 * @param isFuncMacro Predicate identifying function-like macros.
 * @param call Active macro-call paren state.
 */
template <typename Pred>
void stepMacroCallIdent(std::string_view text, size_t& i, const Pred& isFuncMacro, MacroCallScanState& call)
{
    const size_t start = i;
    while ((i < text.size()) && isIdentChar(text[i])) {
        ++i;
    }
    const std::string_view ident = text.substr(start, i - start);
    size_t next                  = i;
    skipHorizSpaces(text, next);
    if (isFuncMacro(ident) && (next < text.size()) && (text[next] == '(')) {
        call.inCall = true;
        call.depth  = 1;
        i           = next;
        return;
    }
    --i;
}

/**
 * @brief Compute open parenthesis depth for any function-like macro call started on text.
 * @tparam Pred Callable returning true when an identifier names a function-like macro.
 * @param text Effective source line text.
 * @param blkCmt Active block-comment flag updated across the line.
 * @param isFuncMacro Predicate identifying function-like macros.
 * @return Unclosed parenthesis depth (>0 when invocation spans lines).
 */
template <typename Pred> int scanLineMacroParenDepth(std::string_view text, bool& blkCmt, const Pred& isFuncMacro)
{
    MacroCallScanState call;
    bool lStr = false;
    bool lChr = false;
    for (size_t i = 0; i < text.size(); ++i) {
        if (!blkCmt && !lStr && !lChr && matchesPair(text, i, '/', '/')) {
            break;
        }
        if (consumeNonCodeSpan(text, i, blkCmt, lStr, lChr)) {
            continue;
        }
        if (!call.inCall && isIdentStart(text[i])) {
            stepMacroCallIdent(text, i, isFuncMacro, call);
        } else if (call.inCall) {
            stepMacroParenChar(text[i], call);
        } else {
            // Token outside any function-like macro call.
        }
    }
    return call.inCall ? call.depth : 0;
}

/**
 * @brief Convert `#pragma GCC visibility push|pop` into a deterministic marker line.
 * @param arg Directive argument text following `#pragma`.
 * @return Marker token statement or empty view when not a visibility pragma.
 * @satisfies REQ-ARCH-VIS-01-L01
 */
std::string_view formatVisibilityPragmaMarker(std::string_view arg);

/// @endcond

} // namespace compiler::lex
