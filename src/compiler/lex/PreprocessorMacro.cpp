/**
 * @file PreprocessorMacro.cpp
 * @brief Macro argument substitution, token pasting, __VA_OPT__, and expansion engine.
 */
#include "PreprocessorInternal.hpp"

#include <cctype>

namespace compiler::lex {

namespace {

/**
 * @brief Find closing ')' matching an opening '(' while respecting quoted literals.
 * @param text Source text view.
 * @param pos Byte offset right after '('; updated to closing ')' or text.size().
 * @return Remaining parenthesis depth (0 when matched).
 */
int scanQuotedBalancedParenEnd(std::string_view text, size_t& pos)
{
    int pDepth = 1;
    bool qStr  = false;
    bool qChr  = false;
    while ((pos < text.size()) && (pDepth > 0)) {
        if (stepActiveQuote(text, pos, qStr, qChr, nullptr)) {
            ++pos;
            continue;
        }
        if (tryEnterQuote(text[pos], qStr, qChr)) {
            ++pos;
            continue;
        }
        if (text[pos] == '(') {
            ++pDepth;
        } else if (text[pos] == ')') {
            --pDepth;
            if (pDepth == 0) {
                return 0;
            }
        } else {
            // Character belongs to argument text.
        }
        ++pos;
    }
    return pDepth;
}

/**
 * @brief Advance past a closing raw string marker inside macro expansion.
 * @param text Source text view.
 * @param rawBodyStart Offset right after the opening '('.
 * @param rawDelim Active raw delimiter.
 * @return Offset right after the closing quote (or text.size()).
 */
size_t findRawStringLiteralEnd(std::string_view text, size_t rawBodyStart, std::string_view rawDelim)
{
    size_t scan = rawBodyStart;
    while (scan < text.size()) {
        if (isRawStringClosing(text, scan, rawDelim)) {
            return scan + 2 + rawDelim.size();
        }
        ++scan;
    }
    return scan;
}

/**
 * @brief Destringise a quoted _Pragma payload and return true when equal to "once".
 * @param inner Trimmed text inside _Pragma(...).
 * @return True when payload unescapes to "once".
 */
bool isPragmaOncePayload(std::string_view inner)
{
    if ((inner.size() < 2) || (inner.front() != '"') || (inner.back() != '"')) {
        return false;
    }
    std::string destringed;
    for (size_t k = 1; (k + 1) < inner.size(); ++k) {
        const bool escaped
            = (inner[k] == '\\') && ((k + 2) < inner.size()) && ((inner[k + 1] == '\\') || (inner[k + 1] == '"'));
        destringed.push_back(escaped ? inner[++k] : inner[k]);
    }
    return trimSpaces(destringed) == "once";
}

/**
 * @brief Parse a _Pragma("...") operator starting at end (after '_Pragma').
 * @param text Source text view.
 * @param end Byte index immediately after '_Pragma'.
 * @param outNextIdx Updated to resume scanning after ')' when matched.
 * @param outPragmaOnce Set true when unescaped payload equals "once".
 * @return True when a balanced _Pragma(...) invocation was consumed.
 */
bool consumePragmaOperator(std::string_view text, size_t end, size_t& outNextIdx, bool& outPragmaOnce)
{
    size_t op = end;
    skipHorizSpaces(text, op);
    if ((op >= text.size()) || (text[op] != '(')) {
        return false;
    }
    size_t scan = op + 1;
    if (scanQuotedBalancedParenEnd(text, scan) != 0) {
        return false;
    }
    outPragmaOnce = isPragmaOncePayload(trimSpaces(text.substr(op + 1, scan - op - 1)));
    outNextIdx    = scan + 1;
    return true;
}

/**
 * @brief Context for substituting parameters inside a function-like macro body.
 */
struct MacroSubstCtx {
    const std::vector<std::string>& params; ///< Declared parameter names.
    bool isVariadic; ///< True when macro is variadic.
    const std::vector<std::string>& rawArgs; ///< Raw invocation arguments.
    bool hasVaArgs; ///< True when at least one non-empty variadic argument exists.

    /**
     * @brief Look up the raw argument string for parameter name pName.
     * @param pName Parameter or __VA_ARGS__ identifier.
     * @param outRaw Destination raw argument string.
     * @return True when pName matched a formal parameter or __VA_ARGS__.
     */
    bool lookupRawArg(std::string_view pName, std::string& outRaw) const
    {
        for (size_t i = 0; i < params.size(); ++i) {
            if (params[i] == pName) {
                outRaw = (i < rawArgs.size()) ? rawArgs[i] : "";
                return true;
            }
        }
        if (isVariadic && (pName == "__VA_ARGS__")) {
            outRaw.clear();
            for (size_t i = params.size(); i < rawArgs.size(); ++i) {
                if (!outRaw.empty()) {
                    outRaw.append(", ");
                }
                outRaw.append(rawArgs[i]);
            }
            return true;
        }
        return false;
    }
};

/**
 * @brief Handle '#' stringification operator inside a macro body fragment.
 * @param ctx Macro substitution context.
 * @param frag Active macro body fragment.
 * @param bi Cursor positioned at '#'; updated on match.
 * @param out Destination substituted buffer.
 * @return True when a parameter was stringified.
 */
bool consumeStringifyOp(const MacroSubstCtx& ctx, std::string_view frag, size_t& bi, std::string& out)
{
    size_t pid = bi + 1;
    skipHorizSpaces(frag, pid);
    if ((pid >= frag.size()) || !isIdentStart(frag[pid])) {
        return false;
    }
    size_t pend = pid + 1;
    while ((pend < frag.size()) && isIdentChar(frag[pend])) {
        ++pend;
    }
    std::string rawVal;
    if (!ctx.lookupRawArg(frag.substr(pid, pend - pid), rawVal)) {
        return false;
    }
    out.append(stringifyMacroArg(rawVal));
    bi = pend;
    return true;
}

/**
 * @brief Return true when ch can continue a numeric preprocessing token for '##'.
 * @param ch Candidate character.
 * @return True for identifier chars, '.', or digit separator '\''.
 */
bool isPasteNumberChar(char ch)
{
    return isIdentChar(ch) || (ch == '.') || (ch == '\'');
}

/**
 * @brief Append an identifier or numeric RHS operand of '##' into out.
 * @param ctx Macro substitution context.
 * @param frag Active macro body fragment.
 * @param bi Cursor positioned at RHS start; updated past token.
 * @param out Destination substituted buffer.
 */
void appendPasteRhs(const MacroSubstCtx& ctx, std::string_view frag, size_t& bi, std::string& out)
{
    if (isIdentStart(frag[bi])) {
        size_t rend = bi + 1;
        while ((rend < frag.size()) && isIdentChar(frag[rend])) {
            ++rend;
        }
        std::string rhsRaw;
        const std::string_view tok = frag.substr(bi, rend - bi);
        out.append(ctx.lookupRawArg(tok, rhsRaw) ? std::string_view(rhsRaw) : tok);
        bi = rend;
        return;
    }
    if (std::isdigit(static_cast<unsigned char>(frag[bi])) != 0) {
        size_t rend = bi + 1;
        while ((rend < frag.size()) && isPasteNumberChar(frag[rend])) {
            ++rend;
        }
        out.append(frag.substr(bi, rend - bi));
        bi = rend;
    }
}

/**
 * @brief Handle '##' token-pasting operator inside a macro body fragment.
 * @param ctx Macro substitution context.
 * @param frag Active macro body fragment.
 * @param bi Cursor positioned at '##'; updated past pasted RHS token.
 * @param out Destination substituted buffer.
 */
void consumeTokenPasteOp(const MacroSubstCtx& ctx, std::string_view frag, size_t& bi, std::string& out)
{
    while (!out.empty() && ((out.back() == ' ') || (out.back() == '\t'))) {
        out.pop_back();
    }
    bi += 2;
    skipHorizSpaces(frag, bi);
    if (bi < frag.size()) {
        appendPasteRhs(ctx, frag, bi, out);
    }
}

/**
 * @brief Check whether a token ending at pend is immediately followed by '##'.
 * @param frag Active macro body fragment.
 * @param pend End index of the token.
 * @return True when token pasting follows optional horizontal whitespace.
 */
bool isFollowedByPaste(std::string_view frag, size_t pend)
{
    size_t nextNonWs = pend;
    skipHorizSpaces(frag, nextNonWs);
    return matchesPair(frag, nextNonWs, '#', '#');
}

/**
 * @brief Check whether raw variadic argument slices contain at least one non-empty token.
 * @param rawArgs Invocation arguments.
 * @param fixedCount Number of named non-variadic parameters.
 * @return True when at least one variadic argument is non-empty after trimming.
 */
bool hasNonEmptyVaArgs(const std::vector<std::string>& rawArgs, size_t fixedCount)
{
    for (size_t i = fixedCount; i < rawArgs.size(); ++i) {
        if (!trimSpaces(rawArgs[i]).empty()) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Materialise a __VA_OPT__(...) clause non-recursively into dst when active.
 * @param frag Active macro body fragment.
 * @param pend Offset immediately after '__VA_OPT__'.
 * @param hasVaArgs True when variadic arguments are non-empty.
 * @param outEnd Updated to index after closing ')'.
 * @param outBody Populated with inner __VA_OPT__ body view when active.
 * @return True when a balanced __VA_OPT__(...) call was parsed.
 */
bool parseVaOptCall(std::string_view frag, size_t pend, bool hasVaArgs, size_t& outEnd, std::string_view& outBody)
{
    size_t op = pend;
    skipHorizSpaces(frag, op);
    if ((op >= frag.size()) || (frag[op] != '(')) {
        return false;
    }
    size_t vScan = op + 1;
    if (scanQuotedBalancedParenEnd(frag, vScan) != 0) {
        return false;
    }
    outBody = hasVaArgs ? frag.substr(op + 1, vScan - op - 1) : std::string_view {};
    outEnd  = vScan + 1;
    return true;
}

/**
 * @brief Output cursor and pending fragment returned by __VA_OPT__ handling.
 */
struct VaOptResult {
    size_t nextPos { 0 }; ///< Cursor position right after closing ')'.
    std::string_view pendingBody; ///< Active __VA_OPT__ body view when non-empty.
};

/**
 * @brief Check if an identifier token at frag[bi..] resolves a __VA_OPT__ call.
 * @param ctx Macro substitution context.
 * @param frag Active fragment.
 * @param pend Offset after identifier.
 * @param outSubst Output buffer for space trimming on empty __VA_OPT__.
 * @param res Output cursor and optional pending body view.
 * @return True when __VA_OPT__ was handled.
 */
bool tryHandleVaOpt(
    const MacroSubstCtx& ctx, std::string_view frag, size_t pend, std::string& outSubst, VaOptResult& res)
{
    if (!parseVaOptCall(frag, pend, ctx.hasVaArgs, res.nextPos, res.pendingBody)) {
        return false;
    }
    if (!ctx.hasVaArgs && !outSubst.empty() && ((outSubst.back() == ' ') || (outSubst.back() == '\t'))) {
        outSubst.pop_back();
    }
    return true;
}

/**
 * @brief Substitute one identifier token inside a macro body fragment.
 * @tparam ExpandFn Callback expanding a raw argument string recursively.
 * @param ctx Macro substitution context.
 * @param frag Active macro body fragment.
 * @param bi Cursor at identifier start; updated past identifier.
 * @param outSubst Destination substituted buffer.
 * @param expandArg Macro expansion callback.
 * @return Non-empty fragment view if a __VA_OPT__ body must be substituted next.
 */
template <typename ExpandFn>
std::string_view substituteMacroIdent(
    const MacroSubstCtx& ctx, std::string_view frag, size_t& bi, std::string& outSubst, const ExpandFn& expandArg)
{
    size_t pend = bi + 1;
    while ((pend < frag.size()) && isIdentChar(frag[pend])) {
        ++pend;
    }
    const std::string_view tok = frag.substr(bi, pend - bi);
    if (ctx.isVariadic && (tok == "__VA_OPT__")) {
        VaOptResult res { pend, std::string_view {} };
        if (tryHandleVaOpt(ctx, frag, pend, outSubst, res)) {
            bi = res.nextPos;
            return res.pendingBody;
        }
    }
    std::string rawVal;
    if (ctx.lookupRawArg(tok, rawVal)) {
        outSubst.append(isFollowedByPaste(frag, pend) ? rawVal : expandArg(rawVal));
    } else {
        outSubst.append(tok);
    }
    bi = pend;
    return std::string_view {};
}

/**
 * @brief Substitute formal parameters, '#', '##', and '__VA_OPT__' iteratively.
 * @tparam ExpandFn Callback expanding non-pasted raw arguments.
 * @param ctx Macro substitution context.
 * @param rootFrag Macro replacement body text.
 * @param expandArg Macro expansion callback.
 * @return Substituted replacement string.
 */
template <typename ExpandFn>
std::string substituteMacroBody(const MacroSubstCtx& ctx, std::string_view rootFrag, const ExpandFn& expandArg)
{
    struct Frame {
        std::string_view frag;
        size_t pos;
        bool inStr;
        bool inChar;
    };
    std::vector<Frame> stack;
    stack.push_back(Frame { rootFrag, 0, false, false });
    std::string out;
    while (!stack.empty()) {
        Frame& top = stack.back();
        if (top.pos >= top.frag.size()) {
            stack.pop_back();
            continue;
        }
        const char bc = top.frag[top.pos];
        if (stepActiveQuote(top.frag, top.pos, top.inStr, top.inChar, &out)) {
            ++top.pos;
            continue;
        }
        if (tryEnterQuote(bc, top.inStr, top.inChar)) {
            out.push_back(bc);
            ++top.pos;
            continue;
        }
        if ((bc == '#') && !matchesPair(top.frag, top.pos, '#', '#')
            && consumeStringifyOp(ctx, top.frag, top.pos, out)) {
            continue;
        }
        if (matchesPair(top.frag, top.pos, '#', '#')) {
            consumeTokenPasteOp(ctx, top.frag, top.pos, out);
            continue;
        }
        if (isIdentStart(bc)) {
            const std::string_view opt = substituteMacroIdent(ctx, top.frag, top.pos, out, expandArg);
            if (!opt.empty()) {
                stack.push_back(Frame { opt, 0, false, false });
            }
            continue;
        }
        out.push_back(bc);
        ++top.pos;
    }
    return out;
}

/**
 * @brief Return true when text[idx..] starts a single-line or block comment.
 * @param text Source text view.
 * @param idx Active cursor position.
 * @param out Destination expanded buffer receiving preserved comment bytes.
 * @return True when a comment was consumed (caller should stop or continue).
 */
bool consumeExpandComment(std::string_view text, size_t& idx, std::string& out)
{
    if (matchesPair(text, idx, '/', '/')) {
        out.append(text.substr(idx));
        idx = text.size();
        return true;
    }
    if (matchesPair(text, idx, '/', '*')) {
        const size_t endComment = text.find("*/", idx + 2);
        if (endComment == std::string_view::npos) {
            out.append(text.substr(idx));
            idx = text.size();
        } else {
            out.append(text.substr(idx, (endComment + 2) - idx));
            idx = endComment + 2;
        }
        return true;
    }
    return false;
}

/**
 * @brief Try advancing past a raw string literal verbatim into out.
 * @param text Source text view.
 * @param idx Active cursor position, advanced past the closing quote.
 * @param out Destination output buffer.
 * @return True when a raw string literal was copied.
 */
bool consumeExpandRawString(std::string_view text, size_t& idx, std::string& out)
{
    std::string rawDelim;
    size_t rawBodyStart = 0;
    if (!matchRawStringStart(text, idx, rawDelim, rawBodyStart)) {
        return false;
    }
    const size_t end = findRawStringLiteralEnd(text, rawBodyStart, rawDelim);
    out.append(text.substr(idx, end - idx));
    idx = end;
    return true;
}

/**
 * @brief Advance a balanced function-like macro argument list from '(' to ')'.
 * @param text Source text view.
 * @param end Offset right after macro identifier.
 * @param outOpenParen Output offset of opening '('.
 * @param outCloseParen Output offset of matching ')'.
 * @return True when a balanced argument list immediately follows end.
 */
bool matchMacroCallParens(std::string_view text, size_t end, size_t& outOpenParen, size_t& outCloseParen)
{
    outOpenParen = end;
    skipHorizSpaces(text, outOpenParen);
    if ((outOpenParen >= text.size()) || (text[outOpenParen] != '(')) {
        return false;
    }
    size_t scan = outOpenParen + 1;
    if (scanQuotedBalancedParenEnd(text, scan) != 0) {
        return false;
    }
    outCloseParen = scan;
    return true;
}

/**
 * @brief Expand __LINE__, __FILE__, or __COUNTER__ when ident matches.
 * @param ident Current identifier token.
 * @param logicalLine Current logical line value.
 * @param logicalFile Active logical file name.
 * @param counter Monotonic __COUNTER__ state.
 * @param out Destination expansion buffer.
 * @return True when ident was a built-in dynamic macro.
 */
bool tryExpandDynamicMacro(
    std::string_view ident, int64_t logicalLine, std::string_view logicalFile, uint64_t& counter, std::string& out)
{
    if (ident == "__LINE__") {
        out.append(std::to_string(logicalLine));
        return true;
    }
    if (ident == "__FILE__") {
        out.append(stringifyMacroArg(logicalFile));
        return true;
    }
    if (ident == "__COUNTER__") {
        out.append(std::to_string(counter++));
        return true;
    }
    return false;
}

/**
 * @brief Check if an argument list should be padded with one empty argument string.
 * @param rawArgs Parsed invocation arguments.
 * @param paramCount Declared fixed parameter count.
 * @param isVariadic True when macro accepts variadic arguments.
 * @return True when one empty argument must be appended.
 */
bool shouldPadEmptySingleArg(const std::vector<std::string>& rawArgs, size_t paramCount, bool isVariadic)
{
    return rawArgs.empty() && (paramCount == 1u) && !isVariadic;
}

/**
 * @brief Advance past a quoted run, raw string, comment, or non-identifier character.
 * @param text Source text view.
 * @param idx Active byte index updated past consumed span.
 * @param inString Active double-quote flag.
 * @param inChar Active single-quote flag.
 * @param out Destination output buffer.
 * @return True when a non-identifier atom was consumed.
 */
bool consumeExpandNonIdent(std::string_view text, size_t& idx, bool& inString, bool& inChar, std::string& out)
{
    if (stepActiveQuote(text, idx, inString, inChar, &out)) {
        ++idx;
        return true;
    }
    if (consumeExpandRawString(text, idx, out) || consumeExpandComment(text, idx, out)) {
        return true;
    }
    const char ch = text[idx];
    if (tryEnterQuote(ch, inString, inChar) || !isIdentStart(ch)) {
        out.push_back(ch);
        ++idx;
        return true;
    }
    return false;
}

/**
 * @brief Handle _Pragma("once") when ident equals "_Pragma".
 * @param text Source text view.
 * @param end Offset immediately after ident.
 * @param ident Current identifier spelling.
 * @param nextIdx Updated cursor index on match.
 * @param outPragmaOnce Set true when payload is "once".
 * @return True when _Pragma was consumed.
 */
bool tryConsumePragmaAt(std::string_view text, size_t end, std::string_view ident, size_t& nextIdx, bool& outPragmaOnce)
{
    return (ident == "_Pragma") && consumePragmaOperator(text, end, nextIdx, outPragmaOnce);
}

/**
 * @brief Immutable metadata describing a matched macro definition for rescanning.
 */
struct MacroSpec {
    bool isFuncLike; ///< True for function-like macros.
    std::string_view body; ///< Unexpanded replacement text.
    const std::vector<std::string>& params; ///< Declared fixed parameter names.
    bool isVariadic; ///< True for variadic macros.
};

/**
 * @brief Compute substituted body text for a matched object-like or function-like macro.
 * @tparam ExpandFn Callback expanding non-pasted raw arguments.
 * @param spec Matched macro definition metadata.
 * @param argSlice Raw argument list text inside outer parentheses.
 * @param expandArg Macro expansion callback.
 * @return Substituted replacement text ready for rescanning.
 */
template <typename ExpandFn>
std::string prepareMacroRescanBody(const MacroSpec& spec, std::string_view argSlice, const ExpandFn& expandArg)
{
    if (!spec.isFuncLike) {
        return std::string(spec.body);
    }
    std::vector<std::string> args = splitMacroArgs(argSlice);
    if (shouldPadEmptySingleArg(args, spec.params.size(), spec.isVariadic)) {
        args.emplace_back("");
    }
    const bool hasVa = spec.isVariadic && hasNonEmptyVaArgs(args, spec.params.size());
    const MacroSubstCtx ctx { spec.params, spec.isVariadic, args, hasVa };
    return substituteMacroBody(ctx, spec.body, expandArg);
}

/**
 * @brief Mutable state passed when checking built-in dynamic macros and _Pragma.
 */
struct SpecialIdentState {
    int64_t logicalLine; ///< Active logical line number.
    std::string_view logicalFile; ///< Active logical file name.
    uint64_t& counter; ///< Monotonic __COUNTER__ counter.
    std::string& out; ///< Destination expanded output buffer.
    size_t& nextIdx; ///< Updated cursor index when handled.
};

/**
 * @brief Try expanding __LINE__, __FILE__, __COUNTER__, or _Pragma("once").
 * @tparam PragmaCb Callback recording pragma once.
 * @param text Full expansion source view.
 * @param ident Current identifier spelling.
 * @param end Exclusive end offset of ident.
 * @param st Special macro state bundle.
 * @param pragmaCb Callback invoked on _Pragma("once").
 * @return True when ident was handled.
 */
template <typename PragmaCb>
bool tryExpandSpecialIdent(
    std::string_view text, std::string_view ident, size_t end, SpecialIdentState& st, const PragmaCb& pragmaCb)
{
    if (tryExpandDynamicMacro(ident, st.logicalLine, st.logicalFile, st.counter, st.out)) {
        st.nextIdx = end;
        return true;
    }
    bool pragmaOnce = false;
    if (tryConsumePragmaAt(text, end, ident, st.nextIdx, pragmaOnce)) {
        if (pragmaOnce && !st.logicalFile.empty()) {
            pragmaCb(st.logicalFile);
        }
        return true;
    }
    return false;
}

} // namespace

std::string Preprocessor::expandMacros(std::string_view line) const
{
    std::unordered_set<std::string> active;
    return expandMacrosImpl(line, active, 0);
}

std::string Preprocessor::expandMacrosImpl(
    std::string_view text, std::unordered_set<std::string>& active, int depth) const
{
    if (static_cast<uint32_t>(depth) > compiler::diag::TranslationLimits::kMaxMacroExpansionDepth) {
        return std::string(text);
    }
    std::string out;
    out.reserve(text.size());
    bool inString = false;
    bool inChar   = false;
    const auto expandArg
        = [this, &active, depth](std::string_view rawVal) { return expandMacrosImpl(rawVal, active, depth + 1); };
    const auto pragmaCb = [this](std::string_view p) { pragmaOnceFiles_.insert(canonicalPathOrRaw(p)); };
    for (size_t idx = 0; idx < text.size();) {
        if (consumeExpandNonIdent(text, idx, inString, inChar, out)) {
            continue;
        }
        const size_t end = scanIdentEnd(text, idx);
        const std::string ident(text.substr(idx, end - idx));
        SpecialIdentState specSt { static_cast<int64_t>(currentPhysicalLine_) + lineDelta_, logicalFile_, counter_, out,
            idx };
        if (tryExpandSpecialIdent(text, ident, end, specSt, pragmaCb)) {
            continue;
        }
        const decltype((macros_).end()) it = macros_.find(ident);
        size_t openParen                   = 0;
        size_t closeParen                  = 0;
        if ((it == macros_.end()) || active.contains(ident)
            || (it->second.isFunctionLike && !matchMacroCallParens(text, end, openParen, closeParen))) {
            out.append(ident);
            idx = end;
            continue;
        }
        const MacroDef& def = it->second;
        const std::string_view slice
            = def.isFunctionLike ? text.substr(openParen + 1, closeParen - openParen - 1) : std::string_view {};
        const MacroSpec spec { def.isFunctionLike, def.body, def.params, def.isVariadic };
        active.insert(ident);
        out.append(expandMacrosImpl(prepareMacroRescanBody(spec, slice, expandArg), active, depth + 1));
        active.erase(ident);
        idx = def.isFunctionLike ? (closeParen + 1) : end;
    }
    return out;
}

} // namespace compiler::lex
