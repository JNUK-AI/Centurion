/**
 * @file PreprocessorProbes.cpp
 * @brief Preprocessor conditional feature probes (__has_include, __has_builtin, defined).
 */
#include "PreprocessorInternal.hpp"

namespace compiler::lex {

namespace {

/**
 * @brief Parse a direct quoted or angle-bracketed header inside __has_include(...).
 * @param expr Condition expression view.
 * @param j Cursor positioned after '(' and spaces.
 * @param outHeader Extracted unquoted header name.
 * @param outIsSystem Set true for angle-bracket syntax.
 * @return True when a direct literal header argument was parsed.
 */
bool parseDirectHasIncludeHeader(std::string_view expr, size_t& j, std::string_view& outHeader, bool& outIsSystem)
{
    if (j >= expr.size()) {
        return false;
    }
    char closeDelim = '\0';
    if (expr[j] == '<') {
        outIsSystem = true;
        closeDelim  = '>';
    } else if (expr[j] == '"') {
        outIsSystem = false;
        closeDelim  = '"';
    } else {
        return false;
    }
    ++j;
    const size_t hStart = j;
    while ((j < expr.size()) && (expr[j] != closeDelim)) {
        ++j;
    }
    outHeader = expr.substr(hStart, j - hStart);
    if ((j < expr.size()) && (expr[j] == closeDelim)) {
        ++j;
    }
    skipHorizSpaces(expr, j);
    if ((j < expr.size()) && (expr[j] == ')')) {
        ++j;
    }
    return true;
}

/**
 * @brief Toggle quote tracking for condition-expression scanning.
 * @param expr Expression view.
 * @param i Active byte index.
 * @param inStr Active double-quote flag.
 * @param inChar Active single-quote flag.
 * @param out Destination buffer receiving the quote byte when toggled.
 * @return True when a quote boundary was toggled.
 */
bool toggleCondQuote(std::string_view expr, size_t& i, bool& inStr, bool& inChar, std::string& out)
{
    const char ch      = expr[i];
    const bool escaped = (i > 0) && (expr[i - 1] == '\\');
    if (!inChar && (ch == '"') && !escaped) {
        inStr = !inStr;
        out.push_back(ch);
        ++i;
        return true;
    }
    if (!inStr && (ch == '\'') && !escaped) {
        inChar = !inChar;
        out.push_back(ch);
        ++i;
        return true;
    }
    return false;
}

/**
 * @brief Evaluate the parenthesised argument of __has_include or __has_include_next.
 * @tparam HasIncFn Callback checking header existence.
 * @tparam ExpandFn Callback expanding macros inside computed arguments.
 * @param expr Full condition expression view.
 * @param j Cursor positioned after '(' and horizontal whitespace.
 * @param isNext True for __has_include_next.
 * @param hasIncFn Header probe callback.
 * @param expandFn Macro expansion callback.
 * @return True when target header exists.
 */
template <typename HasIncFn, typename ExpandFn>
bool evalHasIncludeArg(
    std::string_view expr, size_t& j, bool isNext, const HasIncFn& hasIncFn, const ExpandFn& expandFn)
{
    std::string_view headerName;
    bool isSystem = false;
    if (parseDirectHasIncludeHeader(expr, j, headerName, isSystem)) {
        return !headerName.empty() && hasIncFn(headerName, isSystem, isNext);
    }
    const size_t argStart = j;
    scanBalancedParenEnd(expr, j);
    const ParsedIncludeArg parsed = parseIncludeTarget(trimSpaces(expandFn(expr.substr(argStart, j - argStart))));
    if ((j < expr.size()) && (expr[j] == ')')) {
        ++j;
    }
    return !parsed.headerName.empty() && hasIncFn(parsed.headerName, parsed.isSystem, isNext);
}

/**
 * @brief Expand __has_include or __has_include_next if present at expr[i].
 * @tparam HasIncFn Callback checking header existence.
 * @tparam ExpandFn Callback expanding macros inside computed arguments.
 * @param expr Condition expression view.
 * @param i Active byte cursor updated past ')'.
 * @param out Destination expression buffer.
 * @param hasIncFn Header probe callback.
 * @param expandFn Macro expansion callback.
 * @return True when handled.
 */
template <typename HasIncFn, typename ExpandFn>
bool tryExpandHasInclude(
    std::string_view expr, size_t& i, std::string& out, const HasIncFn& hasIncFn, const ExpandFn& expandFn)
{
    const bool isNext = isOperatorWordAt(expr, i, "__has_include_next");
    if (!isNext && !isOperatorWordAt(expr, i, "__has_include")) {
        return false;
    }
    size_t j = i + (isNext ? 18u : 13u);
    skipHorizSpaces(expr, j);
    if ((j >= expr.size()) || (expr[j] != '(')) {
        return false;
    }
    ++j;
    skipHorizSpaces(expr, j);
    out.push_back(evalHasIncludeArg(expr, j, isNext, hasIncFn, expandFn) ? '1' : '0');
    i = j;
    return true;
}

/**
 * @brief Expand __has_cpp_attribute(...) if present at expr[i].
 * @tparam EvalAttrFn Callback evaluating attribute feature date.
 * @tparam ExpandFn Callback expanding macros inside parentheses.
 * @param expr Condition expression view.
 * @param i Active cursor updated past ')'.
 * @param out Destination buffer.
 * @param evalAttrFn Attribute evaluator callback.
 * @param expandFn Macro expansion callback.
 * @return True when handled.
 */
template <typename EvalAttrFn, typename ExpandFn>
bool tryExpandHasCppAttr(
    std::string_view expr, size_t& i, std::string& out, const EvalAttrFn& evalAttrFn, const ExpandFn& expandFn)
{
    if (!isOperatorWordAt(expr, i, "__has_cpp_attribute")) {
        return false;
    }
    size_t j = i + 19;
    skipHorizSpaces(expr, j);
    if ((j >= expr.size()) || (expr[j] != '(')) {
        return false;
    }
    ++j;
    const size_t aStart = j;
    scanBalancedParenEnd(expr, j);
    const std::string expandedAttr = expandFn(expr.substr(aStart, j - aStart));
    if ((j < expr.size()) && (expr[j] == ')')) {
        ++j;
    }
    out.append(std::to_string(evalAttrFn(expandedAttr)));
    i = j;
    return true;
}

/**
 * @brief Expand __has_builtin(...) if present at expr[i].
 * @tparam EvalBuiltinFn Callback evaluating builtin availability.
 * @param expr Condition expression view.
 * @param i Active cursor updated past ')'.
 * @param out Destination buffer.
 * @param evalBuiltinFn Builtin evaluator callback.
 * @return True when handled.
 */
template <typename EvalBuiltinFn>
bool tryExpandHasBuiltin(std::string_view expr, size_t& i, std::string& out, const EvalBuiltinFn& evalBuiltinFn)
{
    if (!isOperatorWordAt(expr, i, "__has_builtin")) {
        return false;
    }
    size_t j = i + 13;
    skipHorizSpaces(expr, j);
    if ((j >= expr.size()) || (expr[j] != '(')) {
        return false;
    }
    ++j;
    const size_t bStart = j;
    while ((j < expr.size()) && (expr[j] != ')')) {
        ++j;
    }
    const std::string_view builtinName = expr.substr(bStart, j - bStart);
    if ((j < expr.size()) && (expr[j] == ')')) {
        ++j;
    }
    out.append(std::to_string(evalBuiltinFn(builtinName)));
    i = j;
    return true;
}

/**
 * @brief Expand defined(MACRO) or defined MACRO if present at expr[i].
 * @tparam IsDefFn Callback checking macro definition status.
 * @param expr Condition expression view.
 * @param i Active cursor updated past macro name or ')'.
 * @param out Destination buffer.
 * @param isDefFn Macro definition callback.
 * @return True when handled.
 */
template <typename IsDefFn>
bool tryExpandDefined(std::string_view expr, size_t& i, std::string& out, const IsDefFn& isDefFn)
{
    if (!isOperatorWordAt(expr, i, "defined")) {
        return false;
    }
    size_t j = i + 7;
    skipHorizSpaces(expr, j);
    const bool hasParen = (j < expr.size()) && (expr[j] == '(');
    if (hasParen) {
        ++j;
        skipHorizSpaces(expr, j);
    }
    const size_t idStart = j;
    while ((j < expr.size()) && isIdentChar(expr[j])) {
        ++j;
    }
    const std::string_view macroName = expr.substr(idStart, j - idStart);
    if (hasParen) {
        skipHorizSpaces(expr, j);
        if ((j < expr.size()) && (expr[j] == ')')) {
            ++j;
        }
    }
    out.push_back(isDefFn(macroName) ? '1' : '0');
    i = j;
    return true;
}

} // namespace

bool Preprocessor::evaluateCondition(std::string_view expr, std::string_view currentFile) const
{
    // [ISO/IEC 14882:2024 §15.1] Resolve defined() and __has_include() operators, expand macros, and parse constant
    // expression.
    std::string withDefined;
    withDefined.reserve(expr.size());
    bool inStr      = false;
    bool inChar     = false;
    const auto incF = [this, currentFile](std::string_view hdr, bool isSys, bool isNext) {
        return hasInclude(currentFile, hdr, isSys, isNext);
    };
    const auto expF  = [this](std::string_view frag) { return expandMacros(frag); };
    const auto defF  = [this](std::string_view name) { return isMacroDefined(name); };
    const auto attrF = [](std::string_view name) { return evalCppAttribute(name); };
    const auto bltF  = [](std::string_view name) { return evalBuiltinProbe(name); };
    for (size_t i = 0; i < expr.size();) {
        if (toggleCondQuote(expr, i, inStr, inChar, withDefined)) {
            continue;
        }
        const bool handled = !inStr && !inChar
            && (tryExpandHasInclude(expr, i, withDefined, incF, expF)
                || tryExpandHasCppAttr(expr, i, withDefined, attrF, expF)
                || tryExpandHasBuiltin(expr, i, withDefined, bltF) || tryExpandDefined(expr, i, withDefined, defF));
        if (!handled) {
            withDefined.push_back(expr[i++]);
        }
    }
    const std::string expanded = expandMacros(withDefined);
    return evalCondExpr(expanded) != 0;
}

} // namespace compiler::lex
