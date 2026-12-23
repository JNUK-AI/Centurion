/**
 * @file Preprocessor.cpp
 * @brief C++23 translation phase 4 preprocessor implementation.
 */
#include "compiler/lex/Preprocessor.hpp"

#include <cctype>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>

namespace compiler {

namespace {

    /**
     * @brief Trim leading and trailing ASCII whitespace from a string view.
     * @param sv Input view.
     * @return Trimmed view.
     */
    std::string_view trimSpaces(std::string_view sv)
    {
        while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r')) {
            sv.remove_prefix(1);
        }
        while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r')) {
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
        return std::isalpha(uch) != 0 || ch == '_';
    }

    /**
     * @brief Check if an ASCII character is valid inside a C++ identifier.
     * @param ch Candidate character.
     * @return True for letters, digits, and underscore.
     */
    bool isIdentChar(char ch)
    {
        const unsigned char uch = static_cast<unsigned char>(ch);
        return std::isalnum(uch) != 0 || ch == '_';
    }

    /**
     * @brief Enclose raw macro argument text in quotes for stringification.
     * @param raw Raw trimmed argument string.
     * @return Escaped C++ string literal.
     */
    std::string stringifyMacroArg(std::string_view raw)
    {
        std::string collapsed;
        collapsed.reserve(raw.size());
        bool inStr = false;
        bool inChar = false;
        bool pendingSpace = false;
        for (size_t i = 0; i < raw.size(); ++i) {
            const char ch = raw[i];
            if (inStr || inChar) {
                collapsed.push_back(ch);
                if (ch == '\\' && i + 1 < raw.size()) {
                    collapsed.push_back(raw[++i]);
                } else if ((inStr && ch == '"') || (inChar && ch == '\'')) {
                    inStr = false;
                    inChar = false;
                }
                continue;
            }
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                if (!collapsed.empty()) {
                    pendingSpace = true;
                }
                continue;
            }
            if (pendingSpace) {
                collapsed.push_back(' ');
                pendingSpace = false;
            }
            if (ch == '"') {
                inStr = true;
            } else if (ch == '\'') {
                inChar = true;
            }
            collapsed.push_back(ch);
        }

        std::string out;
        out.reserve(collapsed.size() + 4);
        out.push_back('"');
        for (char ch : collapsed) {
            if (ch == '\\' || ch == '"') {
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
        if (pos > 0 && isIdentChar(text[pos - 1])) {
            return false;
        }
        size_t pref = 0;
        if (pos + 3 < text.size() && text[pos] == 'u' && text[pos + 1] == '8' && text[pos + 2] == 'R' && text[pos + 3] == '"') {
            pref = 4;
        } else if (pos + 2 < text.size() && (text[pos] == 'u' || text[pos] == 'U' || text[pos] == 'L') && text[pos + 1] == 'R' && text[pos + 2] == '"') {
            pref = 3;
        } else if (pos + 1 < text.size() && text[pos] == 'R' && text[pos + 1] == '"') {
            pref = 2;
        } else {
            return false;
        }
        const size_t dStart = pos + pref;
        size_t dEnd = dStart;
        while (dEnd < text.size() && text[dEnd] != '(' && text[dEnd] != ')' && text[dEnd] != '\\'
            && std::isspace(static_cast<unsigned char>(text[dEnd])) == 0 && (dEnd - dStart) <= 16) {
            ++dEnd;
        }
        if (dEnd < text.size() && text[dEnd] == '(') {
            outDelim = std::string(text.substr(dStart, dEnd - dStart));
            outBodyStart = dEnd + 1;
            return true;
        }
        return false;
    }

    /**
     * @brief Strip line and block comments from a directive argument view.
     * @param raw Raw directive text.
     * @param inBlockComment Updated true if a block comment remains open.
     * @return Cleaned directive text with comments removed.
     */
    std::string stripDirectiveComments(std::string_view raw, bool& inBlockComment)
    {
        std::string out;
        out.reserve(raw.size());
        bool inStr = false;
        bool inChar = false;
        for (size_t i = 0; i < raw.size(); ++i) {
            const char ch = raw[i];
            if (inBlockComment) {
                if (ch == '*' && i + 1 < raw.size() && raw[i + 1] == '/') {
                    inBlockComment = false;
                    out.push_back(' ');
                    ++i;
                }
                continue;
            }
            if (inStr || inChar) {
                out.push_back(ch);
                if (ch == '\\' && i + 1 < raw.size()) {
                    out.push_back(raw[++i]);
                } else if ((inStr && ch == '"') || (inChar && ch == '\'')) {
                    inStr = false;
                    inChar = false;
                }
                continue;
            }
            if (ch == '/' && i + 1 < raw.size() && raw[i + 1] == '/') {
                break;
            }
            if (ch == '/' && i + 1 < raw.size() && raw[i + 1] == '*') {
                inBlockComment = true;
                ++i;
                continue;
            }
            if (ch == '"') {
                inStr = true;
            } else if (ch == '\'') {
                inChar = true;
            }
            out.push_back(ch);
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
        bool inStr = false;
        bool inChar = false;
        size_t start = 0;
        for (size_t i = 0; i < argText.size(); ++i) {
            const char ch = argText[i];
            if (inStr) {
                if (ch == '\\' && i + 1 < argText.size()) {
                    ++i;
                    continue;
                }
                if (ch == '"') {
                    inStr = false;
                }
                continue;
            }
            if (inChar) {
                if (ch == '\\' && i + 1 < argText.size()) {
                    ++i;
                    continue;
                }
                if (ch == '\'') {
                    inChar = false;
                }
                continue;
            }
            if (ch == '"') {
                inStr = true;
            } else if (ch == '\'') {
                inChar = true;
            } else if (ch == '(') {
                ++parenDepth;
            } else if (ch == ')' && parenDepth > 0) {
                --parenDepth;
            } else if (ch == ',' && parenDepth == 0) {
                args.emplace_back(trimSpaces(argText.substr(start, i - start)));
                start = i + 1;
            }
        }
        args.emplace_back(trimSpaces(argText.substr(start)));
        return args;
    }

    /**
     * @brief Recursive-descent evaluator for expanded C++23 #if constant expressions.
     */
    class CondExprParser {
    public:
        /**
         * @brief Construct a parser over an expanded preprocessor expression string.
         * @param src Expanded constant expression text.
         */
        explicit CondExprParser(std::string_view src)
            : src_(src)
        {
        }

        /**
         * @brief Parse and evaluate a full constant expression.
         * @return Evaluated signed 64-bit integer result.
         */
        int64_t eval()
        {
            return parseTernary();
        }

    private:
        /**
         * @brief Advance cursor past ASCII whitespace.
         */
        void skipWs()
        {
            while (pos_ < src_.size() && (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\r')) {
                ++pos_;
            }
        }

        /**
         * @brief Match a two-character operator at the current cursor position.
         * @param op Exact two-character string.
         * @return True when matched and consumed.
         */
        bool match2(const char* op)
        {
            skipWs();
            if (pos_ + 1 < src_.size() && src_[pos_] == op[0] && src_[pos_ + 1] == op[1]) {
                pos_ += 2;
                return true;
            }
            return false;
        }

        /**
         * @brief Match a single-character operator without matching a doubled follow-up.
         * @param ch Target operator character.
         * @param disallowSecond Optional second character that invalidates this match.
         * @return True when matched and consumed.
         */
        bool match1(char ch, char disallowSecond = '\0')
        {
            skipWs();
            if (pos_ < src_.size() && src_[pos_] == ch) {
                if (disallowSecond != '\0' && pos_ + 1 < src_.size() && src_[pos_ + 1] == disallowSecond) {
                    return false;
                }
                ++pos_;
                return true;
            }
            return false;
        }

        bool matchKeywordOp(std::string_view kw)
        {
            skipWs();
            if (src_.substr(pos_).starts_with(kw)) {
                const size_t end = pos_ + kw.size();
                if (end >= src_.size() || !isIdentChar(src_[end])) {
                    pos_ = end;
                    return true;
                }
            }
            return false;
        }

        /**
         * @brief Parse ternary conditional expression (a ? b : c).
         * @return Evaluated 64-bit integer value.
         */
        int64_t parseTernary()
        {
            const int64_t cond = parseLogicalOr();
            if (match1('?')) {
                const int64_t thenVal = parseTernary();
                match1(':');
                const int64_t elseVal = parseTernary();
                return cond != 0 ? thenVal : elseVal;
            }
            return cond;
        }

        /**
         * @brief Parse logical OR expression (a || b).
         * @return Evaluated 64-bit integer value.
         */
        int64_t parseLogicalOr()
        {
            int64_t v = parseLogicalAnd();
            while (match2("||") || matchKeywordOp("or")) {
                const int64_t rhs = parseLogicalAnd();
                v = (v != 0 || rhs != 0) ? 1 : 0;
            }
            return v;
        }

        /**
         * @brief Parse logical AND expression (a && b).
         * @return Evaluated 64-bit integer value.
         */
        int64_t parseLogicalAnd()
        {
            int64_t v = parseBitOr();
            while (match2("&&") || matchKeywordOp("and")) {
                const int64_t rhs = parseBitOr();
                v = (v != 0 && rhs != 0) ? 1 : 0;
            }
            return v;
        }

        /**
         * @brief Parse bitwise OR expression (a | b).
         * @return Evaluated 64-bit integer value.
         */
        int64_t parseBitOr()
        {
            int64_t v = parseBitXor();
            while (match1('|', '|') || matchKeywordOp("bitor")) {
                v |= parseBitXor();
            }
            return v;
        }

        /**
         * @brief Parse bitwise XOR expression (a ^ b).
         * @return Evaluated 64-bit integer value.
         */
        int64_t parseBitXor()
        {
            int64_t v = parseBitAnd();
            while (match1('^') || matchKeywordOp("xor")) {
                v ^= parseBitAnd();
            }
            return v;
        }

        /**
         * @brief Parse bitwise AND expression (a & b).
         * @return Evaluated 64-bit integer value.
         */
        int64_t parseBitAnd()
        {
            int64_t v = parseEquality();
            while (match1('&', '&') || matchKeywordOp("bitand")) {
                v &= parseEquality();
            }
            return v;
        }

        /**
         * @brief Parse equality expressions (== and !=).
         * @return Evaluated 64-bit integer value.
         */
        int64_t parseEquality()
        {
            int64_t v = parseRelational();
            while (true) {
                if (match2("==")) {
                    v = (v == parseRelational()) ? 1 : 0;
                } else if (match2("!=") || matchKeywordOp("not_eq")) {
                    v = (v != parseRelational()) ? 1 : 0;
                } else {
                    break;
                }
            }
            return v;
        }

        /**
         * @brief Parse relational expressions (<, <=, >, >=).
         * @return Evaluated 64-bit integer value.
         */
        int64_t parseRelational()
        {
            int64_t v = parseShift();
            while (true) {
                if (match2("<=")) {
                    v = (v <= parseShift()) ? 1 : 0;
                } else if (match2(">=")) {
                    v = (v >= parseShift()) ? 1 : 0;
                } else if (match1('<', '<')) {
                    v = (v < parseShift()) ? 1 : 0;
                } else if (match1('>', '>')) {
                    v = (v > parseShift()) ? 1 : 0;
                } else {
                    break;
                }
            }
            return v;
        }

        /**
         * @brief Parse bitwise shift expressions (<< and >>).
         * @return Evaluated 64-bit integer value.
         */
        int64_t parseShift()
        {
            int64_t v = parseAdd();
            while (true) {
                if (match2("<<")) {
                    const int64_t rhs = parseAdd();
                    v = (rhs >= 0 && rhs < 64) ? static_cast<int64_t>(static_cast<uint64_t>(v) << rhs) : 0;
                } else if (match2(">>")) {
                    const int64_t rhs = parseAdd();
                    v = (rhs >= 0 && rhs < 64) ? (v >> rhs) : 0;
                } else {
                    break;
                }
            }
            return v;
        }

        /**
         * @brief Parse additive expressions (+ and -).
         * @return Evaluated 64-bit integer value.
         */
        int64_t parseAdd()
        {
            int64_t v = parseMul();
            while (true) {
                if (match1('+')) {
                    v += parseMul();
                } else if (match1('-')) {
                    v -= parseMul();
                } else {
                    break;
                }
            }
            return v;
        }

        /**
         * @brief Parse multiplicative expressions (*, /, and %).
         * @return Evaluated 64-bit integer value.
         */
        int64_t parseMul()
        {
            int64_t v = parseUnary();
            while (true) {
                if (match1('*')) {
                    v *= parseUnary();
                } else if (match1('/')) {
                    const int64_t rhs = parseUnary();
                    v = (rhs != 0) ? (v / rhs) : 0;
                } else if (match1('%')) {
                    const int64_t rhs = parseUnary();
                    v = (rhs != 0) ? (v % rhs) : 0;
                } else {
                    break;
                }
            }
            return v;
        }

        /**
         * @brief Parse unary expressions (!, ~, +, and -).
         * @return Evaluated 64-bit integer value.
         */
        int64_t parseUnary()
        {
            skipWs();
            if (pos_ < src_.size()) {
                if (src_[pos_] == '!' && !(pos_ + 1 < src_.size() && src_[pos_ + 1] == '=')) {
                    ++pos_;
                    return parseUnary() == 0 ? 1 : 0;
                }
                if (matchKeywordOp("not")) {
                    return parseUnary() == 0 ? 1 : 0;
                }
                if (src_[pos_] == '~' || matchKeywordOp("compl")) {
                    if (src_[pos_] == '~') {
                        ++pos_;
                    }
                    return ~parseUnary();
                }
                if (src_[pos_] == '+') {
                    ++pos_;
                    return parseUnary();
                }
                if (src_[pos_] == '-') {
                    ++pos_;
                    return -parseUnary();
                }
            }
            return parsePrimary();
        }

        /**
         * @brief Parse parenthesized expression, integer literal, char literal, or identifier.
         * @return Evaluated 64-bit integer value.
         */
        int64_t parsePrimary()
        {
            skipWs();
            if (pos_ >= src_.size()) {
                return 0;
            }
            if (src_[pos_] == '(') {
                ++pos_;
                const int64_t inner = parseTernary();
                match1(')');
                return inner;
            }
            if (src_[pos_] == '\'') {
                ++pos_;
                int64_t val = 0;
                if (pos_ < src_.size()) {
                    if (src_[pos_] == '\\' && pos_ + 1 < src_.size()) {
                        ++pos_;
                        switch (src_[pos_]) {
                        case 'n':
                            val = '\n';
                            break;
                        case 't':
                            val = '\t';
                            break;
                        case 'r':
                            val = '\r';
                            break;
                        case '0':
                            val = '\0';
                            break;
                        default:
                            val = static_cast<unsigned char>(src_[pos_]);
                            break;
                        }
                    } else {
                        val = static_cast<unsigned char>(src_[pos_]);
                    }
                    ++pos_;
                }
                if (pos_ < src_.size() && src_[pos_] == '\'') {
                    ++pos_;
                }
                return val;
            }
            if (std::isdigit(static_cast<unsigned char>(src_[pos_])) != 0) {
                size_t end = pos_;
                while (end < src_.size() && (std::isalnum(static_cast<unsigned char>(src_[end])) != 0 || src_[end] == '\'')) {
                    ++end;
                }
                std::string numTok;
                for (size_t i = pos_; i < end; ++i) {
                    if (src_[i] != '\'') {
                        numTok.push_back(src_[i]);
                    }
                }
                pos_ = end;
                while (!numTok.empty() && (numTok.back() == 'u' || numTok.back() == 'U' || numTok.back() == 'l' || numTok.back() == 'L' || numTok.back() == 'z' || numTok.back() == 'Z')) {
                    numTok.pop_back();
                }
                if (numTok.empty()) {
                    return 0;
                }
                int base = 10;
                size_t numStart = 0;
                if (numTok.size() > 2 && numTok[0] == '0' && (numTok[1] == 'x' || numTok[1] == 'X')) {
                    base = 16;
                    numStart = 2;
                } else if (numTok.size() > 2 && numTok[0] == '0' && (numTok[1] == 'b' || numTok[1] == 'B')) {
                    base = 2;
                    numStart = 2;
                } else if (numTok.size() > 1 && numTok[0] == '0') {
                    base = 8;
                    numStart = 1;
                }
                uint64_t val = 0;
                for (size_t i = numStart; i < numTok.size(); ++i) {
                    const char c = numTok[i];
                    int d = 0;
                    if (c >= '0' && c <= '9') {
                        d = c - '0';
                    } else if (c >= 'a' && c <= 'f') {
                        d = 10 + (c - 'a');
                    } else if (c >= 'A' && c <= 'F') {
                        d = 10 + (c - 'A');
                    } else {
                        break;
                    }
                    if (d >= base) {
                        break;
                    }
                    val = val * static_cast<uint64_t>(base) + static_cast<uint64_t>(d);
                }
                return static_cast<int64_t>(val);
            }
            if (isIdentStart(src_[pos_])) {
                size_t end = pos_ + 1;
                while (end < src_.size() && isIdentChar(src_[end])) {
                    ++end;
                }
                const std::string_view ident = src_.substr(pos_, end - pos_);
                pos_ = end;
                if (ident == "true") {
                    return 1;
                }
                return 0;
            }
            ++pos_;
            return 0;
        }

        std::string_view src_; ///< Constant expression text view.
        size_t pos_ { 0 }; ///< Active byte cursor.
    };

    /**
     * @brief Read a file from disk into a string.
     * @param path Filesystem path.
     * @param outText Output string receiving file contents.
     * @return True on read success.
     */
    bool readFileText(const std::filesystem::path& path, std::string& outText)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            return false;
        }
        std::ostringstream ss;
        ss << in.rdbuf();
        outText = ss.str();
        return true;
    }

} // namespace

Preprocessor::Preprocessor(DiagnosticsEngine& diagnostics, bool isFreestanding, SourceManager* sourceManager)
    : diagnostics_(diagnostics)
    , sourceManager_(sourceManager)
{
    // [ISO/IEC 14882:2024 §15.11] Predefined C++23 and target architecture macros.
    defineMacro("__cplusplus", "202302L");
    defineMacro("__x86_64__", "1");
    defineMacro("__amd64__", "1");
    defineMacro("__LP64__", "1");
    defineMacro("__victorios__", "1");
    defineMacro("__STDC_HOSTED__", isFreestanding ? "0" : "1");
    if (isFreestanding) {
        defineMacro("__VICTORIOS_KERNEL__", "1");
    }
    // [SysV AMD64 ABI §3.1.2] Standard LP64 built-in type macros.
    defineMacro("__SIZE_TYPE__", "unsigned long");
    defineMacro("__PTRDIFF_TYPE__", "long");
    defineMacro("__INT8_TYPE__", "signed char");
    defineMacro("__INT16_TYPE__", "short");
    defineMacro("__INT32_TYPE__", "int");
    defineMacro("__INT64_TYPE__", "long");
    defineMacro("__UINT8_TYPE__", "unsigned char");
    defineMacro("__UINT16_TYPE__", "unsigned short");
    defineMacro("__UINT32_TYPE__", "unsigned int");
    defineMacro("__UINT64_TYPE__", "unsigned long");
    defineMacro("__INTPTR_TYPE__", "long");
    defineMacro("__UINTPTR_TYPE__", "unsigned long");
    defineMacro("__INTMAX_TYPE__", "long");
    defineMacro("__UINTMAX_TYPE__", "unsigned long");
    defineMacro("__WCHAR_TYPE__", "int");
    defineMacro("__CHAR_BIT__", "8");
    defineMacro("__STDCPP_DEFAULT_NEW_ALIGNMENT__", "16UL");
    // [ISO/IEC 14882:2024 §15.11] Truthful core language feature-test macros.
    defineMacro("__cpp_alias_templates", "200704L");
    defineMacro("__cpp_attributes", "200809L");
    defineMacro("__cpp_binary_literals", "201304L");
    defineMacro("__cpp_char8_t", "201811L");
    defineMacro("__cpp_concepts", "202002L");
    defineMacro("__cpp_consteval", "201811L");
    defineMacro("__cpp_constexpr", "201304L");
    defineMacro("__cpp_constinit", "201907L");
    defineMacro("__cpp_decltype", "200707L");
    defineMacro("__cpp_deduction_guides", "201703L");
    defineMacro("__cpp_delegating_constructors", "200604L");
    defineMacro("__cpp_fold_expressions", "201603L");
    defineMacro("__cpp_if_constexpr", "201606L");
    defineMacro("__cpp_if_consteval", "202106L");
    defineMacro("__cpp_impl_coroutine", "201902L");
    defineMacro("__cpp_initializer_lists", "200806L");
    defineMacro("__cpp_inline_variables", "201606L");
    defineMacro("__cpp_lambdas", "200907L");
    defineMacro("__cpp_modules", "201907L");
    defineMacro("__cpp_nested_namespace_definitions", "201411L");
    defineMacro("__cpp_nsdmi", "200809L");
    defineMacro("__cpp_range_based_for", "201603L");
    defineMacro("__cpp_raw_strings", "200710L");
    defineMacro("__cpp_return_type_deduction", "201304L");
    defineMacro("__cpp_rvalue_references", "200610L");
    defineMacro("__cpp_size_t_suffix", "202011L");
    defineMacro("__cpp_static_assert", "201411L");
    defineMacro("__cpp_structured_bindings", "201606L");
    defineMacro("__cpp_using_enum", "201907L");
    defineMacro("__cpp_variable_templates", "201304L");
    defineMacro("__cpp_variadic_templates", "200704L");
    if (!isFreestanding) {
        defineMacro("__cpp_exceptions", "199711L");
        defineMacro("__cpp_rtti", "199711L");
    }
}

void Preprocessor::addIncludeDir(std::string path)
{
    includeDirs_.push_back(std::move(path));
}

void Preprocessor::addSystemIncludeDir(std::string path)
{
    systemIncludeDirs_.push_back(std::move(path));
}

void Preprocessor::defineMacro(std::string name, std::string value)
{
    MacroDef def;
    def.isFunctionLike = false;
    def.body = std::move(value);
    macros_[std::move(name)] = std::move(def);
}

void Preprocessor::undefineMacro(std::string_view name)
{
    macros_.erase(std::string(name));
}

std::string Preprocessor::preprocess(std::string_view inputPath, std::string_view source)
{
    pragmaOnceFiles_.clear();
    lineMap_.clear();
    outLine_ = 1u;
    hasLastMap_ = false;
    lastMappedPhysLine_ = 1u;
    lastMappedOrigLine_ = 1u;
    lastMappedFile_.clear();
    counter_ = 0;
    logicalFile_ = std::string(inputPath);
    lineDelta_ = 0;
    currentPhysicalLine_ = 1;
    std::string out;
    out.reserve(source.size());
    processBuffer(inputPath, source, out, 0);
    return out;
}

const std::vector<PreprocessedLineMapEntry>& Preprocessor::lineMap() const
{
    return lineMap_;
}

void Preprocessor::populateLineMap(SourceManager& sourceManager, uint32_t fileId, uint32_t physicalLineOffset) const
{
    std::vector<LineMapEntry> mapped;
    mapped.reserve(lineMap_.size());
    std::unordered_map<std::string, uint32_t> fileIds;
    const uint32_t maxU32 = std::numeric_limits<uint32_t>::max();
    for (const PreprocessedLineMapEntry& entry : lineMap_) {
        auto it = fileIds.find(entry.originPath);
        uint32_t originId = 0u;
        if (it == fileIds.end()) {
            originId = sourceManager.getOrAddVirtualFile(entry.originPath);
            fileIds.emplace(entry.originPath, originId);
        } else {
            originId = it->second;
        }
        const uint32_t shiftedPhys = (entry.physicalLine <= (maxU32 - physicalLineOffset))
            ? (entry.physicalLine + physicalLineOffset)
            : maxU32;
        mapped.push_back(LineMapEntry { shiftedPhys, originId, entry.originLine });
    }
    sourceManager.setLineMap(fileId, std::move(mapped));
}

void Preprocessor::recordOrigin(std::string_view originFile, uint32_t originLine)
{
    const uint32_t safeOriginLine = (originLine == 0u) ? 1u : originLine;
    // Emit a new entry only when the file changes or the line delta jumps.
    if (hasLastMap_ && originFile == lastMappedFile_) {
        const uint64_t expectedLine = static_cast<uint64_t>(lastMappedOrigLine_)
            + static_cast<uint64_t>(outLine_ - lastMappedPhysLine_);
        if (expectedLine == static_cast<uint64_t>(safeOriginLine)) {
            return;
        }
    }
    if (!lineMap_.empty() && lineMap_.back().physicalLine == outLine_) {
        lineMap_.back().originPath = std::string(originFile);
        lineMap_.back().originLine = safeOriginLine;
    } else {
        lineMap_.push_back(PreprocessedLineMapEntry { outLine_, std::string(originFile), safeOriginLine });
    }
    hasLastMap_ = true;
    lastMappedPhysLine_ = outLine_;
    lastMappedOrigLine_ = safeOriginLine;
    lastMappedFile_ = std::string(originFile);
}

void Preprocessor::appendOutput(std::string& outText, std::string_view chunk)
{
    outText.append(chunk);
    for (char ch : chunk) {
        if (ch == '\n') {
            ++outLine_;
        }
    }
}

void Preprocessor::processBuffer(std::string_view filePath, std::string_view text, std::string& outText, int depth)
{
    if (static_cast<uint32_t>(depth) > TranslationLimits::kMaxIncludeDepth) {
        diagnostics_.emitError(DiagnosticId::IncludeNotFound, SourceLocation { }, "Include recursion limit");
        return;
    }

    const std::string prevLogicalFile = logicalFile_;
    const int64_t prevLineDelta = lineDelta_;
    const size_t prevPhysLine = currentPhysicalLine_;
    logicalFile_ = std::string(filePath);
    lineDelta_ = 0;
    currentPhysicalLine_ = 1;

    // Splice CRLF and backslash-newlines into logical lines while preserving raw strings verbatim.
    std::vector<std::string> lines;
    std::vector<uint32_t> lineStartRawLines;
    std::vector<uint32_t> lineEndRawLines;
    std::string current;
    uint32_t rawLine = 1u;
    uint32_t currentStartRaw = 1u;
    bool splitRaw = false;
    std::string splitDelim;
    bool splitStr = false;
    bool splitChar = false;
    bool splitLineCom = false;
    bool splitBlockCom = false;
    for (size_t idx = 0; idx < text.size(); ++idx) {
        const char ch = text[idx];
        if (ch == '\r' && (idx + 1) < text.size() && text[idx + 1] == '\n') {
            continue;
        }
        if (splitRaw) {
            if (ch == '\n') {
                lines.push_back(std::move(current));
                lineStartRawLines.push_back(currentStartRaw);
                lineEndRawLines.push_back(rawLine);
                current.clear();
                ++rawLine;
                currentStartRaw = rawLine;
                continue;
            }
            if (ch == ')' && idx + 1 + splitDelim.size() < text.size()
                && text.substr(idx + 1, splitDelim.size()) == splitDelim
                && text[idx + 1 + splitDelim.size()] == '"') {
                current.append(text.substr(idx, 2 + splitDelim.size()));
                idx += 1 + splitDelim.size();
                splitRaw = false;
                continue;
            }
            current.push_back(ch);
            continue;
        }
        if (!splitLineCom && !splitBlockCom && !splitStr && !splitChar) {
            size_t bodyStart = 0;
            if (matchRawStringStart(text, idx, splitDelim, bodyStart)) {
                current.append(text.substr(idx, bodyStart - idx));
                idx = bodyStart - 1;
                splitRaw = true;
                continue;
            }
        }
        if (ch == '\\') {
            if ((idx + 1) < text.size() && text[idx + 1] == '\n') {
                ++idx;
                ++rawLine;
                continue;
            }
            if ((idx + 2) < text.size() && text[idx + 1] == '\r' && text[idx + 2] == '\n') {
                idx += 2;
                ++rawLine;
                continue;
            }
        }
        if (splitLineCom) {
            if (ch == '\n') {
                splitLineCom = false;
            }
        } else if (splitBlockCom) {
            if (ch == '*' && (idx + 1) < text.size() && text[idx + 1] == '/') {
                splitBlockCom = false;
            }
        } else if (splitStr) {
            if (ch == '\\' && (idx + 1) < text.size()) {
                current.push_back(ch);
                current.push_back(text[++idx]);
                continue;
            }
            if (ch == '"') {
                splitStr = false;
            }
        } else if (splitChar) {
            if (ch == '\\' && (idx + 1) < text.size()) {
                current.push_back(ch);
                current.push_back(text[++idx]);
                continue;
            }
            if (ch == '\'') {
                splitChar = false;
            }
        } else {
            if (ch == '/' && (idx + 1) < text.size() && text[idx + 1] == '/') {
                splitLineCom = true;
            } else if (ch == '/' && (idx + 1) < text.size() && text[idx + 1] == '*') {
                splitBlockCom = true;
            } else if (ch == '"') {
                splitStr = true;
            } else if (ch == '\'') {
                splitChar = true;
            }
        }
        if (ch == '\n') {
            lines.push_back(std::move(current));
            lineStartRawLines.push_back(currentStartRaw);
            lineEndRawLines.push_back(rawLine);
            current.clear();
            ++rawLine;
            currentStartRaw = rawLine;
        } else {
            current.push_back(ch);
        }
    }
    if (!current.empty()) {
        lines.push_back(std::move(current));
        lineStartRawLines.push_back(currentStartRaw);
        lineEndRawLines.push_back(rawLine);
    }

    std::vector<CondFrame> condStack;
    auto isActive = [&]() -> bool {
        return condStack.empty() || condStack.back().currentlyActive;
    };

    bool inBlockComment = false;
    bool blockCommentFromDirective = false;
    bool inRawString = false;
    std::string rawDelim;
    for (size_t lineIdx = 0; lineIdx < lines.size(); ++lineIdx) {
        currentPhysicalLine_ = lineStartRawLines[lineIdx];
        const int64_t logicalSigned = static_cast<int64_t>(currentPhysicalLine_) + lineDelta_;
        const uint32_t logicalLine = (logicalSigned > 0) ? static_cast<uint32_t>(logicalSigned) : 1u;
        const std::string& line = lines[lineIdx];
        const std::string_view trimmed = trimSpaces(line);

        if (!inBlockComment && !inRawString && !trimmed.empty() && trimmed.front() == '#') {
            std::string_view rest = trimSpaces(trimmed.substr(1));
            size_t endCmd = 0;
            while (endCmd < rest.size() && isIdentChar(rest[endCmd])) {
                ++endCmd;
            }
            const std::string_view cmd = rest.substr(0, endCmd);
            std::string argClean = stripDirectiveComments(trimSpaces(rest.substr(endCmd)), inBlockComment);
            if (inBlockComment) {
                blockCommentFromDirective = true;
            }
            std::string_view arg = argClean;

            if (cmd == "ifdef" || cmd == "ifndef") {
                const bool parent = isActive();
                const bool hasMacro = isMacroDefined(trimSpaces(arg));
                const bool cond = (cmd == "ifdef") ? hasMacro : !hasMacro;
                const bool active = parent && cond;
                condStack.push_back(CondFrame { parent, active, active });
                appendOutput(outText, "\n");
                continue;
            }
            if (cmd == "if") {
                const bool parent = isActive();
                const bool cond = parent && evaluateCondition(arg, filePath);
                const bool active = parent && cond;
                condStack.push_back(CondFrame { parent, active, active });
                appendOutput(outText, "\n");
                continue;
            }
            if (cmd == "elif") {
                if (!condStack.empty()) {
                    CondFrame& top = condStack.back();
                    if (top.parentActive && !top.branchTaken && evaluateCondition(arg, filePath)) {
                        top.branchTaken = true;
                        top.currentlyActive = true;
                    } else {
                        top.currentlyActive = false;
                    }
                }
                appendOutput(outText, "\n");
                continue;
            }
            if (cmd == "elifdef" || cmd == "elifndef") {
                if (!condStack.empty()) {
                    CondFrame& top = condStack.back();
                    const bool hasMacro = isMacroDefined(trimSpaces(arg));
                    const bool cond = (cmd == "elifdef") ? hasMacro : !hasMacro;
                    if (top.parentActive && !top.branchTaken && cond) {
                        top.branchTaken = true;
                        top.currentlyActive = true;
                    } else {
                        top.currentlyActive = false;
                    }
                }
                appendOutput(outText, "\n");
                continue;
            }
            if (cmd == "else") {
                if (!condStack.empty()) {
                    CondFrame& top = condStack.back();
                    top.currentlyActive = top.parentActive && !top.branchTaken;
                    top.branchTaken = true;
                }
                appendOutput(outText, "\n");
                continue;
            }
            if (cmd == "endif") {
                if (!condStack.empty()) {
                    condStack.pop_back();
                }
                appendOutput(outText, "\n");
                continue;
            }

            if (!isActive()) {
                appendOutput(outText, "\n");
                continue;
            }

            if (cmd == "pragma") {
                if (arg == "once" && !filePath.empty()) {
                    std::error_code ec;
                    const auto canon = std::filesystem::weakly_canonical(std::filesystem::path(filePath), ec);
                    pragmaOnceFiles_.insert(ec ? std::string(filePath) : canon.string());
                }
                appendOutput(outText, "\n");
                continue;
            }
            if (cmd == "warning") {
                const uint32_t diagFileId = (sourceManager_ != nullptr) ? sourceManager_->getOrAddVirtualFile(logicalFile_) : 1u;
                const SourceLocation loc { diagFileId, 0, logicalLine, 1 };
                diagnostics_.emit(DiagnosticId::PreprocessorWarning, DiagnosticSeverity::Warning, loc, arg);
                appendOutput(outText, "\n");
                continue;
            }
            if (cmd == "line") {
                const std::string expLine = expandMacros(arg);
                std::string_view lv = trimSpaces(expLine);
                size_t numEnd = 0;
                while (numEnd < lv.size() && std::isdigit(static_cast<unsigned char>(lv[numEnd])) != 0) {
                    ++numEnd;
                }
                if (numEnd > 0) {
                    int64_t targetLine = 0;
                    const char* numBegin = lv.data();
                    const char* numFinish = numBegin + numEnd;
                    const auto parsed = std::from_chars(numBegin, numFinish, targetLine);
                    if (parsed.ec == std::errc { } && parsed.ptr == numFinish) {
                        lineDelta_ = targetLine - static_cast<int64_t>(lineEndRawLines[lineIdx] + 1u);
                    }
                    std::string_view fileRest = trimSpaces(lv.substr(numEnd));
                    if (fileRest.size() >= 2 && fileRest.front() == '"' && fileRest.back() == '"') {
                        logicalFile_ = std::string(fileRest.substr(1, fileRest.size() - 2));
                    }
                }
                appendOutput(outText, "\n");
                continue;
            }
            if (cmd == "error") {
                const uint32_t diagFileId = (sourceManager_ != nullptr) ? sourceManager_->getOrAddVirtualFile(logicalFile_) : 1u;
                const SourceLocation loc { diagFileId, 0, logicalLine, 1 };
                diagnostics_.emitError(DiagnosticId::PreprocessorError, loc, arg);
                appendOutput(outText, "\n");
                continue;
            }
            if (cmd == "define") {
                size_t endName = 0;
                while (endName < arg.size() && isIdentChar(arg[endName])) {
                    ++endName;
                }
                const std::string name(arg.substr(0, endName));
                if (!name.empty()) {
                    MacroDef def;
                    if (endName < arg.size() && arg[endName] == '(') {
                        // [ISO/IEC 14882:2024 §15.6] Immediate '(' introduces a function-like macro.
                        const size_t closeParen = arg.find(')', endName + 1);
                        if (closeParen != std::string_view::npos) {
                            def.isFunctionLike = true;
                            const std::string_view paramText = arg.substr(endName + 1, closeParen - endName - 1);
                            const std::vector<std::string> rawParams = splitMacroArgs(paramText);
                            for (const std::string& p : rawParams) {
                                if (p == "...") {
                                    def.isVariadic = true;
                                } else if (!p.empty()) {
                                    def.params.push_back(p);
                                }
                            }
                            def.body = std::string(trimSpaces(arg.substr(closeParen + 1)));
                        }
                    } else {
                        def.isFunctionLike = false;
                        def.body = std::string(trimSpaces(arg.substr(endName)));
                    }
                    macros_[name] = std::move(def);
                }
                appendOutput(outText, "\n");
                continue;
            }
            if (cmd == "undef") {
                macros_.erase(std::string(trimSpaces(arg)));
                appendOutput(outText, "\n");
                continue;
            }
            if (cmd == "include" || cmd == "include_next") {
                const bool isNext = (cmd == "include_next");
                std::string incStorage;
                std::string_view incArg = arg;
                if (incArg.empty() || (incArg.front() != '"' && incArg.front() != '<')) {
                    incStorage = expandMacros(incArg);
                    incArg = trimSpaces(incStorage);
                }
                bool isSystem = false;
                std::string headerName;
                if (incArg.size() >= 2 && incArg.front() == '"' && incArg.back() == '"') {
                    headerName = std::string(incArg.substr(1, incArg.size() - 2));
                } else if (incArg.size() >= 2 && incArg.front() == '<' && incArg.back() == '>') {
                    headerName = std::string(incArg.substr(1, incArg.size() - 2));
                    isSystem = true;
                }
                std::string resolved;
                std::string includedContent;
                if (headerName.empty() || !resolveInclude(filePath, headerName, isSystem, resolved, includedContent, isNext)) {
                    const uint32_t diagFileId = (sourceManager_ != nullptr) ? sourceManager_->getOrAddVirtualFile(logicalFile_) : 1u;
                    SourceLocation loc { diagFileId, 0, logicalLine, 1 };
                    diagnostics_.emitError(DiagnosticId::IncludeNotFound, loc, headerName);
                    logicalFile_ = prevLogicalFile;
                    lineDelta_ = prevLineDelta;
                    currentPhysicalLine_ = prevPhysLine;
                    return;
                }
                if (!pragmaOnceFiles_.contains(resolved)) {
                    processBuffer(resolved, includedContent, outText, depth + 1);
                }
                appendOutput(outText, "\n");
                continue;
            }

            appendOutput(outText, "\n");
            continue;
        }

        const bool startsInRaw = inRawString;
        std::string_view effectiveLine = line;
        if (blockCommentFromDirective) {
            const size_t closePos = line.find("*/");
            if (closePos == std::string::npos) {
                appendOutput(outText, "\n");
                continue;
            }
            inBlockComment = false;
            blockCommentFromDirective = false;
            effectiveLine = std::string_view(line).substr(closePos + 2);
        }
        if (isActive()) {
            recordOrigin(logicalFile_, logicalLine);
            if (startsInRaw) {
                appendOutput(outText, effectiveLine);
                appendOutput(outText, "\n");
            } else {
                // [ISO/IEC 14882:2024 §15.6] Join multi-line function-like macro invocations across physical lines.
                auto scanMacroParenBalance = [&](std::string_view text, bool& blkCmt, bool startInside) -> int {
                    int depth = 0;
                    bool inMacroCall = startInside;
                    bool lStr = false;
                    bool lChr = false;
                    for (size_t i = 0; i < text.size(); ++i) {
                        if (blkCmt) {
                            if (text[i] == '*' && i + 1 < text.size() && text[i + 1] == '/') {
                                blkCmt = false;
                                ++i;
                            }
                            continue;
                        }
                        if (lStr) {
                            if (text[i] == '\\' && i + 1 < text.size()) {
                                ++i;
                            } else if (text[i] == '"') {
                                lStr = false;
                            }
                            continue;
                        }
                        if (lChr) {
                            if (text[i] == '\\' && i + 1 < text.size()) {
                                ++i;
                            } else if (text[i] == '\'') {
                                lChr = false;
                            }
                            continue;
                        }
                        if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '/') {
                            break;
                        }
                        if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '*') {
                            blkCmt = true;
                            ++i;
                            continue;
                        }
                        if (text[i] == '"') {
                            lStr = true;
                            continue;
                        }
                        if (text[i] == '\'') {
                            lChr = true;
                            continue;
                        }
                        if (!inMacroCall) {
                            if (isIdentStart(text[i])) {
                                const size_t start = i;
                                while (i < text.size() && isIdentChar(text[i])) {
                                    ++i;
                                }
                                const std::string ident(text.substr(start, i - start));
                                size_t next = i;
                                while (next < text.size() && (text[next] == ' ' || text[next] == '\t')) {
                                    ++next;
                                }
                                const auto mit = macros_.find(ident);
                                if (mit != macros_.end() && mit->second.isFunctionLike
                                    && next < text.size() && text[next] == '(') {
                                    inMacroCall = true;
                                    depth = 1;
                                    i = next;
                                    continue;
                                }
                                --i;
                            }
                        } else {
                            if (text[i] == '(') {
                                ++depth;
                            } else if (text[i] == ')') {
                                --depth;
                                if (depth == 0) {
                                    inMacroCall = false;
                                }
                            }
                        }
                    }
                    return inMacroCall ? depth : 0;
                };
                auto stripLineComment = [](std::string_view text) -> std::string {
                    bool lStr = false;
                    bool lChr = false;
                    bool blk = false;
                    for (size_t i = 0; i < text.size(); ++i) {
                        if (blk) {
                            if (text[i] == '*' && i + 1 < text.size() && text[i + 1] == '/') {
                                blk = false;
                                ++i;
                            }
                            continue;
                        }
                        if (lStr) {
                            if (text[i] == '\\' && i + 1 < text.size()) {
                                ++i;
                            } else if (text[i] == '"') {
                                lStr = false;
                            }
                            continue;
                        }
                        if (lChr) {
                            if (text[i] == '\\' && i + 1 < text.size()) {
                                ++i;
                            } else if (text[i] == '\'') {
                                lChr = false;
                            }
                            continue;
                        }
                        if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '*') {
                            blk = true;
                            ++i;
                            continue;
                        }
                        if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '/') {
                            return std::string(text.substr(0, i));
                        }
                        if (text[i] == '"') {
                            lStr = true;
                        } else if (text[i] == '\'') {
                            lChr = true;
                        }
                    }
                    return std::string(text);
                };

                bool scanBlk = inBlockComment;
                int openDepth = scanMacroParenBalance(effectiveLine, scanBlk, false);
                if (openDepth > 0 && !scanBlk) {
                    std::string joined = stripLineComment(effectiveLine);
                    size_t extraNewlines = 0;
                    while (openDepth > 0 && lineIdx + 1 < lines.size()) {
                        const std::string_view nextTrim = trimSpaces(lines[lineIdx + 1]);
                        if (!scanBlk && !nextTrim.empty() && nextTrim.front() == '#') {
                            break;
                        }
                        ++lineIdx;
                        ++extraNewlines;
                        joined.push_back(' ');
                        joined.append(stripLineComment(lines[lineIdx]));
                        int remDepth = openDepth;
                        bool nextBlk = scanBlk;
                        bool lStr = false;
                        bool lChr = false;
                        const std::string_view nline = lines[lineIdx];
                        for (size_t i = 0; i < nline.size(); ++i) {
                            if (nextBlk) {
                                if (nline[i] == '*' && i + 1 < nline.size() && nline[i + 1] == '/') {
                                    nextBlk = false;
                                    ++i;
                                }
                                continue;
                            }
                            if (lStr) {
                                if (nline[i] == '\\' && i + 1 < nline.size()) {
                                    ++i;
                                } else if (nline[i] == '"') {
                                    lStr = false;
                                }
                                continue;
                            }
                            if (lChr) {
                                if (nline[i] == '\\' && i + 1 < nline.size()) {
                                    ++i;
                                } else if (nline[i] == '\'') {
                                    lChr = false;
                                }
                                continue;
                            }
                            if (nline[i] == '/' && i + 1 < nline.size() && nline[i + 1] == '/') {
                                break;
                            }
                            if (nline[i] == '/' && i + 1 < nline.size() && nline[i + 1] == '*') {
                                nextBlk = true;
                                ++i;
                                continue;
                            }
                            if (nline[i] == '"') {
                                lStr = true;
                            } else if (nline[i] == '\'') {
                                lChr = true;
                            } else if (nline[i] == '(') {
                                ++remDepth;
                            } else if (nline[i] == ')') {
                                if (--remDepth == 0) {
                                    break;
                                }
                            }
                        }
                        scanBlk = nextBlk;
                        openDepth = remDepth;
                    }
                    appendOutput(outText, expandMacros(joined));
                    for (size_t nl = 0; nl <= extraNewlines; ++nl) {
                        appendOutput(outText, "\n");
                    }
                    inBlockComment = scanBlk;
                    continue;
                }
                appendOutput(outText, expandMacros(effectiveLine));
                appendOutput(outText, "\n");
            }
        } else {
            appendOutput(outText, "\n");
        }

        // Track block comments and raw string literals across physical lines.
        bool lineStr = false;
        bool lineChar = false;
        for (size_t i = 0; i < effectiveLine.size(); ++i) {
            if (inRawString) {
                if (effectiveLine[i] == ')' && i + 1 + rawDelim.size() < effectiveLine.size()
                    && std::string_view(effectiveLine.data() + i + 1, rawDelim.size()) == rawDelim
                    && effectiveLine[i + 1 + rawDelim.size()] == '"') {
                    inRawString = false;
                    i += 1 + rawDelim.size();
                }
                continue;
            }
            if (inBlockComment) {
                if (effectiveLine[i] == '*' && (i + 1) < effectiveLine.size() && effectiveLine[i + 1] == '/') {
                    inBlockComment = false;
                    ++i;
                }
                continue;
            }
            if (lineStr) {
                if (effectiveLine[i] == '\\' && i + 1 < effectiveLine.size()) {
                    ++i;
                } else if (effectiveLine[i] == '"') {
                    lineStr = false;
                }
                continue;
            }
            if (lineChar) {
                if (effectiveLine[i] == '\\' && i + 1 < effectiveLine.size()) {
                    ++i;
                } else if (effectiveLine[i] == '\'') {
                    lineChar = false;
                }
                continue;
            }
            if (effectiveLine[i] == '/' && (i + 1) < effectiveLine.size() && effectiveLine[i + 1] == '/') {
                break;
            }
            if (effectiveLine[i] == '/' && (i + 1) < effectiveLine.size() && effectiveLine[i + 1] == '*') {
                inBlockComment = true;
                ++i;
                continue;
            }
            size_t bodyStart = 0;
            if (matchRawStringStart(effectiveLine, i, rawDelim, bodyStart)) {
                inRawString = true;
                i = bodyStart - 1;
                continue;
            }
            if (effectiveLine[i] == '"') {
                lineStr = true;
            } else if (effectiveLine[i] == '\'') {
                lineChar = true;
            }
        }
    }

    logicalFile_ = prevLogicalFile;
    lineDelta_ = prevLineDelta;
    currentPhysicalLine_ = prevPhysLine;
}

bool Preprocessor::isMacroDefined(std::string_view name) const
{
    return name == "__has_include" || name == "__has_include_next" || name == "__has_cpp_attribute"
        || name == "__has_builtin" || name == "__FILE__" || name == "__LINE__" || name == "__COUNTER__"
        || macros_.contains(std::string(name));
}

int64_t Preprocessor::evalBuiltinProbe(std::string_view builtinName)
{
    const std::string_view clean = trimSpaces(builtinName);
    if (clean == "__is_trivial" || clean == "__is_trivially_copyable" || clean == "__is_pod"
        || clean == "__is_standard_layout" || clean == "__is_class" || clean == "__is_union"
        || clean == "__is_enum" || clean == "__is_scoped_enum" || clean == "__is_empty"
        || clean == "__is_polymorphic" || clean == "__is_abstract" || clean == "__is_final"
        || clean == "__is_aggregate" || clean == "__has_virtual_destructor" || clean == "__is_base_of"
        || clean == "__builtin_offsetof" || clean == "__builtin_is_constant_evaluated"
        || clean == "__builtin_addressof" || clean == "__underlying_type"
        || clean == "__builtin_unreachable" || clean == "__builtin_FILE"
        || clean == "__builtin_LINE" || clean == "__builtin_FUNCTION"
        || clean == "__builtin_COLUMN" || clean == "__is_trivially_constructible"
        || clean == "__is_trivially_assignable" || clean == "__is_trivially_destructible"
        || clean == "__has_unique_object_representations" || clean == "__is_layout_compatible"
        || clean == "__is_pointer_interconvertible_base_of" || clean == "__builtin_is_implicit_lifetime"
        || clean == "__reference_constructs_from_temporary" || clean == "__reference_converts_from_temporary"
        || clean == "__reference_binds_to_temporary" || clean == "__is_function"
        || clean == "__is_same" || clean == "__is_same_as" || clean == "__is_convertible" || clean == "__is_convertible_to"
        || clean == "__is_nothrow_convertible" || clean == "__is_constructible"
        || clean == "__is_nothrow_constructible" || clean == "__is_assignable"
        || clean == "__is_nothrow_assignable" || clean == "__is_destructible"
        || clean == "__is_nothrow_destructible" || clean == "__builtin_bit_cast"
        || clean == "__builtin_launder" || clean == "__builtin_constant_p"
        || clean == "__builtin_assume" || clean == "__builtin_source_location"
        || clean == "__builtin_coro_promise" || clean == "__builtin_coro_done"
        || clean == "__builtin_coro_resume" || clean == "__builtin_coro_destroy") {
        return 1;
    }
    return 0;
}

int64_t Preprocessor::evalCppAttribute(std::string_view attrName)
{
    std::string_view clean = trimSpaces(attrName);
    if (clean == "noreturn") {
        return 200809;
    }
    if (clean == "carries_dependency") {
        return 200809;
    }
    if (clean == "deprecated") {
        return 201309;
    }
    if (clean == "fallthrough") {
        return 201603;
    }
    if (clean == "maybe_unused") {
        return 201603;
    }
    if (clean == "nodiscard") {
        return 201907;
    }
    if (clean == "likely" || clean == "unlikely" || clean == "no_unique_address") {
        return 201803;
    }
    if (clean == "assume") {
        return 202207;
    }
    return 0;
}

bool Preprocessor::findIncludePath(
    std::string_view currentFile,
    std::string_view headerName,
    bool isSystem,
    std::filesystem::path& outPath,
    std::string& outResolved,
    bool isIncludeNext) const
{
    std::string currentCanon;
    if (isIncludeNext) {
        if (currentFile.empty()) {
            return false;
        }
        std::error_code ec;
        const auto canon = std::filesystem::weakly_canonical(std::filesystem::path(currentFile), ec);
        currentCanon = ec ? std::string(currentFile) : canon.string();
    }

    std::vector<std::filesystem::path> candidates;
    if (!isIncludeNext && !isSystem && !currentFile.empty()) {
        candidates.push_back(std::filesystem::path(currentFile).parent_path() / headerName);
    }
    if (!isSystem) {
        for (const std::string& dir : includeDirs_) {
            candidates.push_back(std::filesystem::path(dir) / headerName);
        }
        for (const std::string& dir : systemIncludeDirs_) {
            candidates.push_back(std::filesystem::path(dir) / headerName);
        }
    } else {
        for (const std::string& dir : systemIncludeDirs_) {
            candidates.push_back(std::filesystem::path(dir) / headerName);
        }
        for (const std::string& dir : includeDirs_) {
            candidates.push_back(std::filesystem::path(dir) / headerName);
        }
    }

    bool passedCurrent = !isIncludeNext;
    for (const auto& candidate : candidates) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(candidate, ec)) {
            const auto canon = std::filesystem::weakly_canonical(candidate, ec);
            const std::string resolved = ec ? candidate.string() : canon.string();
            if (!passedCurrent) {
                if (resolved == currentCanon) {
                    passedCurrent = true;
                }
                continue;
            }
            outPath = candidate;
            outResolved = resolved;
            return true;
        }
    }
    return false;
}

bool Preprocessor::hasInclude(
    std::string_view currentFile,
    std::string_view headerName,
    bool isSystem,
    bool isIncludeNext) const
{
    std::filesystem::path foundPath;
    std::string resolved;
    return findIncludePath(currentFile, headerName, isSystem, foundPath, resolved, isIncludeNext);
}

bool Preprocessor::resolveInclude(
    std::string_view currentFile,
    std::string_view headerName,
    bool isSystem,
    std::string& outResolved,
    std::string& outContent,
    bool isIncludeNext) const
{
    std::filesystem::path foundPath;
    if (!findIncludePath(currentFile, headerName, isSystem, foundPath, outResolved, isIncludeNext)) {
        return false;
    }
    return readFileText(foundPath, outContent);
}

bool Preprocessor::evaluateCondition(std::string_view expr, std::string_view currentFile) const
{
    // [ISO/IEC 14882:2024 §15.1] Resolve defined() and __has_include() operators, expand macros, and parse constant expression.
    std::string withDefined;
    withDefined.reserve(expr.size());
    bool inStr = false;
    bool inChar = false;
    for (size_t i = 0; i < expr.size();) {
        const char ch = expr[i];
        if (!inChar && ch == '"' && (i == 0 || expr[i - 1] != '\\')) {
            inStr = !inStr;
            withDefined.push_back(ch);
            ++i;
            continue;
        }
        if (!inStr && ch == '\'' && (i == 0 || expr[i - 1] != '\\')) {
            inChar = !inChar;
            withDefined.push_back(ch);
            ++i;
            continue;
        }
        if (!inStr && !inChar
            && (expr.substr(i).starts_with("__has_include_next") || expr.substr(i).starts_with("__has_include"))) {
            const bool isNext = expr.substr(i).starts_with("__has_include_next");
            const size_t opLen = isNext ? 18u : 13u;
            if ((i == 0 || !isIdentChar(expr[i - 1]))
                && (i + opLen >= expr.size() || !isIdentChar(expr[i + opLen]))) {
                // [ISO/IEC 14882:2024 §15.2] Conditional inclusion __has_include and __has_include_next operators.
                size_t j = i + opLen;
                while (j < expr.size() && (expr[j] == ' ' || expr[j] == '\t')) {
                    ++j;
                }
                if (j < expr.size() && expr[j] == '(') {
                    ++j;
                    while (j < expr.size() && (expr[j] == ' ' || expr[j] == '\t')) {
                        ++j;
                    }
                    bool isSystem = false;
                    char closeDelim = '\0';
                    if (j < expr.size() && expr[j] == '<') {
                        isSystem = true;
                        closeDelim = '>';
                        ++j;
                    } else if (j < expr.size() && expr[j] == '"') {
                        isSystem = false;
                        closeDelim = '"';
                        ++j;
                    }
                    if (closeDelim != '\0') {
                        const size_t hStart = j;
                        while (j < expr.size() && expr[j] != closeDelim) {
                            ++j;
                        }
                        const std::string_view headerName = expr.substr(hStart, j - hStart);
                        if (j < expr.size() && expr[j] == closeDelim) {
                            ++j;
                        }
                        while (j < expr.size() && (expr[j] == ' ' || expr[j] == '\t')) {
                            ++j;
                        }
                        if (j < expr.size() && expr[j] == ')') {
                            ++j;
                        }
                        const bool exists = !headerName.empty() && hasInclude(currentFile, headerName, isSystem, isNext);
                        withDefined.push_back(exists ? '1' : '0');
                        i = j;
                        continue;
                    }
                    // [ISO/IEC 14882:2024 §15.2] Expand macro argument inside __has_include(...).
                    const size_t argStart = j;
                    int pDepth = 1;
                    while (j < expr.size() && pDepth > 0) {
                        if (expr[j] == '(') {
                            ++pDepth;
                        } else if (expr[j] == ')') {
                            --pDepth;
                            if (pDepth == 0) {
                                break;
                            }
                        }
                        ++j;
                    }
                    const std::string expandedArg = expandMacros(expr.substr(argStart, j - argStart));
                    if (j < expr.size() && expr[j] == ')') {
                        ++j;
                    }
                    const std::string_view incView = trimSpaces(expandedArg);
                    bool exists = false;
                    if (incView.size() >= 2
                        && ((incView.front() == '<' && incView.back() == '>')
                            || (incView.front() == '"' && incView.back() == '"'))) {
                        const bool expSys = (incView.front() == '<');
                        const std::string_view headerName = incView.substr(1, incView.size() - 2);
                        exists = !headerName.empty() && hasInclude(currentFile, headerName, expSys, isNext);
                    }
                    withDefined.push_back(exists ? '1' : '0');
                    i = j;
                    continue;
                }
            }
        }
        if (!inStr && !inChar && expr.substr(i).starts_with("__has_cpp_attribute")
            && (i == 0 || !isIdentChar(expr[i - 1]))
            && (i + 19 >= expr.size() || !isIdentChar(expr[i + 19]))) {
            // [ISO/IEC 14882:2024 §15.2] Conditional inclusion __has_cpp_attribute operator.
            size_t j = i + 19;
            while (j < expr.size() && (expr[j] == ' ' || expr[j] == '\t')) {
                ++j;
            }
            if (j < expr.size() && expr[j] == '(') {
                ++j;
                const size_t aStart = j;
                int pDepth = 1;
                while (j < expr.size() && pDepth > 0) {
                    if (expr[j] == '(') {
                        ++pDepth;
                    } else if (expr[j] == ')') {
                        --pDepth;
                        if (pDepth == 0) {
                            break;
                        }
                    }
                    ++j;
                }
                const std::string expandedAttr = expandMacros(expr.substr(aStart, j - aStart));
                if (j < expr.size() && expr[j] == ')') {
                    ++j;
                }
                withDefined.append(std::to_string(evalCppAttribute(expandedAttr)));
                i = j;
                continue;
            }
        }
        if (!inStr && !inChar && expr.substr(i).starts_with("__has_builtin")
            && (i == 0 || !isIdentChar(expr[i - 1]))
            && (i + 13 >= expr.size() || !isIdentChar(expr[i + 13]))) {
            size_t j = i + 13;
            while (j < expr.size() && (expr[j] == ' ' || expr[j] == '\t')) {
                ++j;
            }
            if (j < expr.size() && expr[j] == '(') {
                ++j;
                const size_t bStart = j;
                while (j < expr.size() && expr[j] != ')') {
                    ++j;
                }
                const std::string_view builtinName = expr.substr(bStart, j - bStart);
                if (j < expr.size() && expr[j] == ')') {
                    ++j;
                }
                withDefined.append(std::to_string(evalBuiltinProbe(builtinName)));
                i = j;
                continue;
            }
        }
        if (!inStr && !inChar && expr.substr(i).starts_with("defined")
            && (i == 0 || !isIdentChar(expr[i - 1]))
            && (i + 7 >= expr.size() || !isIdentChar(expr[i + 7]))) {
            size_t j = i + 7;
            while (j < expr.size() && (expr[j] == ' ' || expr[j] == '\t')) {
                ++j;
            }
            bool hasParen = false;
            if (j < expr.size() && expr[j] == '(') {
                hasParen = true;
                ++j;
                while (j < expr.size() && (expr[j] == ' ' || expr[j] == '\t')) {
                    ++j;
                }
            }
            size_t idStart = j;
            while (j < expr.size() && isIdentChar(expr[j])) {
                ++j;
            }
            const std::string macroName(expr.substr(idStart, j - idStart));
            if (hasParen) {
                while (j < expr.size() && (expr[j] == ' ' || expr[j] == '\t')) {
                    ++j;
                }
                if (j < expr.size() && expr[j] == ')') {
                    ++j;
                }
            }
            withDefined.push_back(isMacroDefined(macroName) ? '1' : '0');
            i = j;
            continue;
        }
        withDefined.push_back(ch);
        ++i;
    }

    const std::string expanded = expandMacros(withDefined);
    CondExprParser parser(expanded);
    return parser.eval() != 0;
}

std::string Preprocessor::expandMacros(std::string_view line) const
{
    std::unordered_set<std::string> active;
    return expandMacrosImpl(line, active, 0);
}

std::string Preprocessor::expandMacrosImpl(
    std::string_view text,
    std::unordered_set<std::string>& active,
    int depth) const
{
    if (static_cast<uint32_t>(depth) > TranslationLimits::kMaxMacroExpansionDepth) {
        return std::string(text);
    }
    std::string out;
    out.reserve(text.size());
    bool inString = false;
    bool inChar = false;

    for (size_t idx = 0; idx < text.size();) {
        const char ch = text[idx];
        if (inString) {
            out.push_back(ch);
            if (ch == '\\' && idx + 1 < text.size()) {
                out.push_back(text[idx + 1]);
                idx += 2;
                continue;
            }
            if (ch == '"') {
                inString = false;
            }
            ++idx;
            continue;
        }
        if (inChar) {
            out.push_back(ch);
            if (ch == '\\' && idx + 1 < text.size()) {
                out.push_back(text[idx + 1]);
                idx += 2;
                continue;
            }
            if (ch == '\'') {
                inChar = false;
            }
            ++idx;
            continue;
        }
        std::string rawDelim;
        size_t rawBodyStart = 0;
        if (matchRawStringStart(text, idx, rawDelim, rawBodyStart)) {
            size_t scan = rawBodyStart;
            while (scan < text.size()) {
                if (text[scan] == ')' && scan + 1 + rawDelim.size() < text.size()
                    && text.substr(scan + 1, rawDelim.size()) == rawDelim
                    && text[scan + 1 + rawDelim.size()] == '"') {
                    scan += 2 + rawDelim.size();
                    break;
                }
                ++scan;
            }
            out.append(text.substr(idx, scan - idx));
            idx = scan;
            continue;
        }
        if (ch == '"') {
            inString = true;
            out.push_back(ch);
            ++idx;
            continue;
        }
        if (ch == '\'') {
            inChar = true;
            out.push_back(ch);
            ++idx;
            continue;
        }
        if (ch == '/' && (idx + 1) < text.size() && text[idx + 1] == '/') {
            out.append(text.substr(idx));
            break;
        }
        if (ch == '/' && (idx + 1) < text.size() && text[idx + 1] == '*') {
            const size_t endComment = text.find("*/", idx + 2);
            if (endComment == std::string_view::npos) {
                out.append(text.substr(idx));
                break;
            }
            out.append(text.substr(idx, endComment + 2 - idx));
            idx = endComment + 2;
            continue;
        }
        if (isIdentStart(ch)) {
            size_t end = idx + 1;
            while (end < text.size() && isIdentChar(text[end])) {
                ++end;
            }
            const std::string ident(text.substr(idx, end - idx));
            if (ident == "__LINE__") {
                out.append(std::to_string(static_cast<int64_t>(currentPhysicalLine_) + lineDelta_));
                idx = end;
                continue;
            }
            if (ident == "__FILE__") {
                out.append(stringifyMacroArg(logicalFile_));
                idx = end;
                continue;
            }
            if (ident == "__COUNTER__") {
                out.append(std::to_string(counter_++));
                idx = end;
                continue;
            }
            if (ident == "_Pragma") {
                size_t op = end;
                while (op < text.size() && (text[op] == ' ' || text[op] == '\t')) {
                    ++op;
                }
                if (op < text.size() && text[op] == '(') {
                    size_t scan = op + 1;
                    int pDepth = 1;
                    bool pStr = false;
                    while (scan < text.size() && pDepth > 0) {
                        if (pStr) {
                            if (text[scan] == '\\' && scan + 1 < text.size()) {
                                scan += 2;
                                continue;
                            }
                            if (text[scan] == '"') {
                                pStr = false;
                            }
                        } else if (text[scan] == '"') {
                            pStr = true;
                        } else if (text[scan] == '(') {
                            ++pDepth;
                        } else if (text[scan] == ')') {
                            --pDepth;
                            if (pDepth == 0) {
                                break;
                            }
                        }
                        ++scan;
                    }
                    if (pDepth == 0) {
                        const std::string_view inner = trimSpaces(text.substr(op + 1, scan - op - 1));
                        if (inner.size() >= 2 && inner.front() == '"' && inner.back() == '"') {
                            std::string destringed;
                            for (size_t k = 1; k + 1 < inner.size(); ++k) {
                                if (inner[k] == '\\' && k + 2 < inner.size()
                                    && (inner[k + 1] == '\\' || inner[k + 1] == '"')) {
                                    destringed.push_back(inner[++k]);
                                } else {
                                    destringed.push_back(inner[k]);
                                }
                            }
                            if (trimSpaces(destringed) == "once" && !logicalFile_.empty()) {
                                std::error_code ec;
                                const auto canon = std::filesystem::weakly_canonical(
                                    std::filesystem::path(logicalFile_), ec);
                                const_cast<Preprocessor*>(this)->pragmaOnceFiles_.insert(
                                    ec ? logicalFile_ : canon.string());
                            }
                        }
                        idx = scan + 1;
                        continue;
                    }
                }
            }
            const auto it = macros_.find(ident);
            if (it == macros_.end() || active.contains(ident)) {
                out.append(ident);
                idx = end;
                continue;
            }
            const MacroDef& def = it->second;
            if (!def.isFunctionLike) {
                active.insert(ident);
                out.append(expandMacrosImpl(def.body, active, depth + 1));
                active.erase(ident);
                idx = end;
                continue;
            }

            size_t openParen = end;
            while (openParen < text.size() && (text[openParen] == ' ' || text[openParen] == '\t')) {
                ++openParen;
            }
            if (openParen >= text.size() || text[openParen] != '(') {
                out.append(ident);
                idx = end;
                continue;
            }

            int parenDepth = 1;
            bool inArgStr = false;
            bool inArgChar = false;
            size_t scan = openParen + 1;
            while (scan < text.size() && parenDepth > 0) {
                const char c = text[scan];
                if (inArgStr) {
                    if (c == '\\' && scan + 1 < text.size()) {
                        scan += 2;
                        continue;
                    }
                    if (c == '"') {
                        inArgStr = false;
                    }
                } else if (inArgChar) {
                    if (c == '\\' && scan + 1 < text.size()) {
                        scan += 2;
                        continue;
                    }
                    if (c == '\'') {
                        inArgChar = false;
                    }
                } else if (c == '"') {
                    inArgStr = true;
                } else if (c == '\'') {
                    inArgChar = true;
                } else if (c == '(') {
                    ++parenDepth;
                } else if (c == ')') {
                    --parenDepth;
                    if (parenDepth == 0) {
                        break;
                    }
                }
                ++scan;
            }
            if (parenDepth != 0) {
                out.append(ident);
                idx = end;
                continue;
            }

            const std::string_view argSlice = text.substr(openParen + 1, scan - openParen - 1);
            std::vector<std::string> rawArgs = splitMacroArgs(argSlice);
            if (rawArgs.empty() && def.params.size() == 1 && !def.isVariadic) {
                rawArgs.emplace_back("");
            }

            bool hasVaArgs = false;
            if (def.isVariadic && rawArgs.size() > def.params.size()) {
                for (size_t i = def.params.size(); i < rawArgs.size(); ++i) {
                    if (!trimSpaces(rawArgs[i]).empty()) {
                        hasVaArgs = true;
                        break;
                    }
                }
            }

            auto rawArgFor = [&](std::string_view pName, std::string& outRaw) -> bool {
                for (size_t i = 0; i < def.params.size(); ++i) {
                    if (def.params[i] == pName) {
                        outRaw = (i < rawArgs.size()) ? rawArgs[i] : "";
                        return true;
                    }
                }
                if (def.isVariadic && pName == "__VA_ARGS__") {
                    outRaw.clear();
                    for (size_t i = def.params.size(); i < rawArgs.size(); ++i) {
                        if (!outRaw.empty()) {
                            outRaw.append(", ");
                        }
                        outRaw.append(rawArgs[i]);
                    }
                    return true;
                }
                return false;
            };

            auto substituteFragment = [&](auto& self, std::string_view frag) -> std::string {
                std::string substituted;
                bool bodyStr = false;
                bool bodyChar = false;
                for (size_t bi = 0; bi < frag.size();) {
                    const char bc = frag[bi];
                    if (bodyStr) {
                        substituted.push_back(bc);
                        if (bc == '\\' && bi + 1 < frag.size()) {
                            substituted.push_back(frag[bi + 1]);
                            bi += 2;
                            continue;
                        }
                        if (bc == '"') {
                            bodyStr = false;
                        }
                        ++bi;
                        continue;
                    }
                    if (bodyChar) {
                        substituted.push_back(bc);
                        if (bc == '\\' && bi + 1 < frag.size()) {
                            substituted.push_back(frag[bi + 1]);
                            bi += 2;
                            continue;
                        }
                        if (bc == '\'') {
                            bodyChar = false;
                        }
                        ++bi;
                        continue;
                    }
                    if (bc == '"') {
                        bodyStr = true;
                        substituted.push_back(bc);
                        ++bi;
                        continue;
                    }
                    if (bc == '\'') {
                        bodyChar = true;
                        substituted.push_back(bc);
                        ++bi;
                        continue;
                    }
                    if (bc == '#' && (bi + 1 >= frag.size() || frag[bi + 1] != '#')) {
                        size_t pid = bi + 1;
                        while (pid < frag.size() && (frag[pid] == ' ' || frag[pid] == '\t')) {
                            ++pid;
                        }
                        if (pid < frag.size() && isIdentStart(frag[pid])) {
                            size_t pend = pid + 1;
                            while (pend < frag.size() && isIdentChar(frag[pend])) {
                                ++pend;
                            }
                            std::string rawVal;
                            if (rawArgFor(frag.substr(pid, pend - pid), rawVal)) {
                                substituted.append(stringifyMacroArg(rawVal));
                                bi = pend;
                                continue;
                            }
                        }
                    }
                    if (bc == '#' && bi + 1 < frag.size() && frag[bi + 1] == '#') {
                        while (!substituted.empty() && (substituted.back() == ' ' || substituted.back() == '\t')) {
                            substituted.pop_back();
                        }
                        bi += 2;
                        while (bi < frag.size() && (frag[bi] == ' ' || frag[bi] == '\t')) {
                            ++bi;
                        }
                        if (bi < frag.size()) {
                            if (isIdentStart(frag[bi])) {
                                size_t rend = bi + 1;
                                while (rend < frag.size() && isIdentChar(frag[rend])) {
                                    ++rend;
                                }
                                std::string rhsRaw;
                                if (rawArgFor(frag.substr(bi, rend - bi), rhsRaw)) {
                                    substituted.append(rhsRaw);
                                } else {
                                    substituted.append(frag.substr(bi, rend - bi));
                                }
                                bi = rend;
                                continue;
                            }
                            if (std::isdigit(static_cast<unsigned char>(frag[bi])) != 0) {
                                size_t rend = bi + 1;
                                while (rend < frag.size() && (isIdentChar(frag[rend]) || frag[rend] == '.' || frag[rend] == '\'')) {
                                    ++rend;
                                }
                                substituted.append(frag.substr(bi, rend - bi));
                                bi = rend;
                                continue;
                            }
                        }
                        continue;
                    }
                    if (isIdentStart(bc)) {
                        size_t pend = bi + 1;
                        while (pend < frag.size() && isIdentChar(frag[pend])) {
                            ++pend;
                        }
                        const std::string_view tok = frag.substr(bi, pend - bi);
                        if (def.isVariadic && tok == "__VA_OPT__") {
                            size_t op = pend;
                            while (op < frag.size() && (frag[op] == ' ' || frag[op] == '\t')) {
                                ++op;
                            }
                            if (op < frag.size() && frag[op] == '(') {
                                int vDepth = 1;
                                size_t vScan = op + 1;
                                bool vStr = false;
                                bool vChar = false;
                                while (vScan < frag.size() && vDepth > 0) {
                                    const char vc = frag[vScan];
                                    if (vStr) {
                                        if (vc == '\\' && vScan + 1 < frag.size()) {
                                            vScan += 2;
                                            continue;
                                        }
                                        if (vc == '"') {
                                            vStr = false;
                                        }
                                    } else if (vChar) {
                                        if (vc == '\\' && vScan + 1 < frag.size()) {
                                            vScan += 2;
                                            continue;
                                        }
                                        if (vc == '\'') {
                                            vChar = false;
                                        }
                                    } else if (vc == '"') {
                                        vStr = true;
                                    } else if (vc == '\'') {
                                        vChar = true;
                                    } else if (vc == '(') {
                                        ++vDepth;
                                    } else if (vc == ')') {
                                        --vDepth;
                                        if (vDepth == 0) {
                                            break;
                                        }
                                    }
                                    ++vScan;
                                }
                                if (vDepth == 0) {
                                    if (hasVaArgs) {
                                        const std::string_view optBody = frag.substr(op + 1, vScan - op - 1);
                                        substituted.append(self(self, optBody));
                                    } else if (!substituted.empty() && (substituted.back() == ' ' || substituted.back() == '\t')) {
                                        substituted.pop_back();
                                    }
                                    bi = vScan + 1;
                                    continue;
                                }
                            }
                        }
                        size_t nextNonWs = pend;
                        while (nextNonWs < frag.size() && (frag[nextNonWs] == ' ' || frag[nextNonWs] == '\t')) {
                            ++nextNonWs;
                        }
                        const bool followedByPaste = (nextNonWs + 1 < frag.size() && frag[nextNonWs] == '#' && frag[nextNonWs + 1] == '#');
                        std::string rawVal;
                        if (rawArgFor(tok, rawVal)) {
                            if (followedByPaste) {
                                substituted.append(rawVal);
                            } else {
                                substituted.append(expandMacrosImpl(rawVal, active, depth + 1));
                            }
                        } else {
                            substituted.append(tok);
                        }
                        bi = pend;
                        continue;
                    }
                    substituted.push_back(bc);
                    ++bi;
                }
                return substituted;
            };

            const std::string substituted = substituteFragment(substituteFragment, def.body);

            active.insert(ident);
            out.append(expandMacrosImpl(substituted, active, depth + 1));
            active.erase(ident);
            idx = scan + 1;
            continue;
        }
        out.push_back(ch);
        ++idx;
    }
    return out;
}

} // namespace compiler
