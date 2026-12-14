/**
 * @file Preprocessor.cpp
 * @brief C++23 translation phase 4 preprocessor implementation.
 */
#include "compiler/lex/Preprocessor.hpp"

#include <cctype>
#include <filesystem>
#include <fstream>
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
        std::string out;
        out.reserve(raw.size() + 4);
        out.push_back('"');
        for (char ch : raw) {
            if (ch == '\\' || ch == '"') {
                out.push_back('\\');
            }
            out.push_back(ch);
        }
        out.push_back('"');
        return out;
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
            while (match2("||")) {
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
            while (match2("&&")) {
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
            while (match1('|', '|')) {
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
            while (match1('^')) {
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
            while (match1('&', '&')) {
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
                } else if (match2("!=")) {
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
                if (src_[pos_] == '~') {
                    ++pos_;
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
                while (!numTok.empty() && (numTok.back() == 'u' || numTok.back() == 'U' || numTok.back() == 'l' || numTok.back() == 'L')) {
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

Preprocessor::Preprocessor(DiagnosticsEngine& diagnostics, bool isFreestanding)
    : diagnostics_(diagnostics)
{
    // [ISO/IEC 14882:2024 §15.11] Predefined C++23 and target architecture macros.
    defineMacro("__cplusplus", "202302L");
    defineMacro("__x86_64__", "1");
    defineMacro("__amd64__", "1");
    defineMacro("__LP64__", "1");
    defineMacro("__posixos__", "1");
    defineMacro("__STDC_HOSTED__", isFreestanding ? "0" : "1");
    if (isFreestanding) {
        defineMacro("__POSIXOS_KERNEL__", "1");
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

std::string Preprocessor::preprocess(std::string_view inputPath, std::string_view source)
{
    pragmaOnceFiles_.clear();
    std::string out;
    out.reserve(source.size());
    processBuffer(inputPath, source, out, 0);
    return out;
}

void Preprocessor::processBuffer(std::string_view filePath, std::string_view text, std::string& outText, int depth)
{
    if (depth > 64) {
        diagnostics_.emitError(DiagnosticId::IncludeNotFound, SourceLocation { }, "Include recursion limit");
        return;
    }

    // Splice CRLF and backslash-newlines into logical physical lines for directive scanning.
    std::vector<std::string> lines;
    std::string current;
    for (size_t idx = 0; idx < text.size(); ++idx) {
        if (text[idx] == '\r' && (idx + 1) < text.size() && text[idx + 1] == '\n') {
            continue;
        }
        if (text[idx] == '\\') {
            if ((idx + 1) < text.size() && text[idx + 1] == '\n') {
                ++idx;
                continue;
            }
            if ((idx + 2) < text.size() && text[idx + 1] == '\r' && text[idx + 2] == '\n') {
                idx += 2;
                continue;
            }
        }
        if (text[idx] == '\n') {
            lines.push_back(std::move(current));
            current.clear();
        } else {
            current.push_back(text[idx]);
        }
    }
    if (!current.empty()) {
        lines.push_back(std::move(current));
    }

    std::vector<CondFrame> condStack;
    auto isActive = [&]() -> bool {
        return condStack.empty() || condStack.back().currentlyActive;
    };

    bool inBlockComment = false;
    for (size_t lineIdx = 0; lineIdx < lines.size(); ++lineIdx) {
        const std::string& line = lines[lineIdx];
        const std::string_view trimmed = trimSpaces(line);

        if (!inBlockComment && !trimmed.empty() && trimmed.front() == '#') {
            std::string_view rest = trimSpaces(trimmed.substr(1));
            size_t endCmd = 0;
            while (endCmd < rest.size() && isIdentChar(rest[endCmd])) {
                ++endCmd;
            }
            const std::string_view cmd = rest.substr(0, endCmd);
            std::string_view arg = trimSpaces(rest.substr(endCmd));

            // Strip trailing line comment from directive arguments.
            if (const size_t cpos = arg.find("//"); cpos != std::string_view::npos) {
                arg = trimSpaces(arg.substr(0, cpos));
            }

            if (cmd == "ifdef" || cmd == "ifndef") {
                const bool parent = isActive();
                const bool hasMacro = isMacroDefined(trimSpaces(arg));
                const bool cond = (cmd == "ifdef") ? hasMacro : !hasMacro;
                const bool active = parent && cond;
                condStack.push_back(CondFrame { parent, active, active });
                outText.push_back('\n');
                continue;
            }
            if (cmd == "if") {
                const bool parent = isActive();
                const bool cond = parent && evaluateCondition(arg, filePath);
                const bool active = parent && cond;
                condStack.push_back(CondFrame { parent, active, active });
                outText.push_back('\n');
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
                outText.push_back('\n');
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
                outText.push_back('\n');
                continue;
            }
            if (cmd == "else") {
                if (!condStack.empty()) {
                    CondFrame& top = condStack.back();
                    top.currentlyActive = top.parentActive && !top.branchTaken;
                    top.branchTaken = true;
                }
                outText.push_back('\n');
                continue;
            }
            if (cmd == "endif") {
                if (!condStack.empty()) {
                    condStack.pop_back();
                }
                outText.push_back('\n');
                continue;
            }

            if (!isActive()) {
                outText.push_back('\n');
                continue;
            }

            if (cmd == "pragma") {
                if (arg == "once" && !filePath.empty()) {
                    std::error_code ec;
                    const auto canon = std::filesystem::weakly_canonical(std::filesystem::path(filePath), ec);
                    pragmaOnceFiles_.insert(ec ? std::string(filePath) : canon.string());
                }
                outText.push_back('\n');
                continue;
            }
            if (cmd == "error") {
                const SourceLocation loc { 1, 0, static_cast<uint32_t>(lineIdx + 1), 1 };
                diagnostics_.emitError(DiagnosticId::PreprocessorError, loc, arg);
                outText.push_back('\n');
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
                outText.push_back('\n');
                continue;
            }
            if (cmd == "undef") {
                macros_.erase(std::string(trimSpaces(arg)));
                outText.push_back('\n');
                continue;
            }
            if (cmd == "include") {
                bool isSystem = false;
                std::string headerName;
                if (arg.size() >= 2 && arg.front() == '"' && arg.back() == '"') {
                    headerName = std::string(arg.substr(1, arg.size() - 2));
                } else if (arg.size() >= 2 && arg.front() == '<' && arg.back() == '>') {
                    headerName = std::string(arg.substr(1, arg.size() - 2));
                    isSystem = true;
                }
                std::string resolved;
                std::string includedContent;
                if (headerName.empty() || !resolveInclude(filePath, headerName, isSystem, resolved, includedContent)) {
                    SourceLocation loc { 1, 0, static_cast<uint32_t>(lineIdx + 1), 1 };
                    diagnostics_.emitError(DiagnosticId::IncludeNotFound, loc, headerName);
                    return;
                }
                if (!pragmaOnceFiles_.contains(resolved)) {
                    processBuffer(resolved, includedContent, outText, depth + 1);
                }
                outText.push_back('\n');
                continue;
            }

            outText.push_back('\n');
            continue;
        }

        // Track multi-line block comments so # directives inside comments do not trigger.
        for (size_t i = 0; i < line.size(); ++i) {
            if (!inBlockComment && line[i] == '/' && (i + 1) < line.size() && line[i + 1] == '/') {
                break;
            }
            if (!inBlockComment && line[i] == '/' && (i + 1) < line.size() && line[i + 1] == '*') {
                inBlockComment = true;
                ++i;
            } else if (inBlockComment && line[i] == '*' && (i + 1) < line.size() && line[i + 1] == '/') {
                inBlockComment = false;
                ++i;
            }
        }

        if (isActive()) {
            outText.append(expandMacros(line));
        }
        outText.push_back('\n');
    }
}

bool Preprocessor::isMacroDefined(std::string_view name) const
{
    return name == "__has_include" || macros_.contains(std::string(name));
}

bool Preprocessor::findIncludePath(
    std::string_view currentFile,
    std::string_view headerName,
    bool isSystem,
    std::filesystem::path& outPath,
    std::string& outResolved) const
{
    std::vector<std::filesystem::path> candidates;
    if (!isSystem && !currentFile.empty()) {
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

    for (const auto& candidate : candidates) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(candidate, ec)) {
            const auto canon = std::filesystem::weakly_canonical(candidate, ec);
            outPath = candidate;
            outResolved = ec ? candidate.string() : canon.string();
            return true;
        }
    }
    return false;
}

bool Preprocessor::hasInclude(std::string_view currentFile, std::string_view headerName, bool isSystem) const
{
    std::filesystem::path foundPath;
    std::string resolved;
    return findIncludePath(currentFile, headerName, isSystem, foundPath, resolved);
}

bool Preprocessor::resolveInclude(
    std::string_view currentFile,
    std::string_view headerName,
    bool isSystem,
    std::string& outResolved,
    std::string& outContent) const
{
    std::filesystem::path foundPath;
    if (!findIncludePath(currentFile, headerName, isSystem, foundPath, outResolved)) {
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
        if (!inStr && !inChar && expr.substr(i).starts_with("__has_include")
            && (i == 0 || !isIdentChar(expr[i - 1]))
            && (i + 13 >= expr.size() || !isIdentChar(expr[i + 13]))) {
            // [ISO/IEC 14882:2024 §15.2] Conditional inclusion __has_include operator.
            size_t j = i + 13;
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
                    const bool exists = !headerName.empty() && hasInclude(currentFile, headerName, isSystem);
                    withDefined.push_back(exists ? '1' : '0');
                    i = j;
                    continue;
                }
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
    if (macros_.empty()) {
        return std::string(line);
    }
    std::unordered_set<std::string> active;
    return expandMacrosImpl(line, active, 0);
}

std::string Preprocessor::expandMacrosImpl(
    std::string_view text,
    std::unordered_set<std::string>& active,
    int depth) const
{
    if (macros_.empty() || depth > 64) {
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

            // Substitute parameters, # stringification, and ## token pasting in replacement body.
            std::string substituted;
            const std::string_view body = def.body;
            bool bodyStr = false;
            bool bodyChar = false;
            for (size_t bi = 0; bi < body.size();) {
                const char bc = body[bi];
                if (bodyStr) {
                    substituted.push_back(bc);
                    if (bc == '\\' && bi + 1 < body.size()) {
                        substituted.push_back(body[bi + 1]);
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
                    if (bc == '\\' && bi + 1 < body.size()) {
                        substituted.push_back(body[bi + 1]);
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
                if (bc == '#' && (bi + 1 >= body.size() || body[bi + 1] != '#')) {
                    size_t pid = bi + 1;
                    while (pid < body.size() && (body[pid] == ' ' || body[pid] == '\t')) {
                        ++pid;
                    }
                    if (pid < body.size() && isIdentStart(body[pid])) {
                        size_t pend = pid + 1;
                        while (pend < body.size() && isIdentChar(body[pend])) {
                            ++pend;
                        }
                        std::string rawVal;
                        if (rawArgFor(body.substr(pid, pend - pid), rawVal)) {
                            substituted.append(stringifyMacroArg(rawVal));
                            bi = pend;
                            continue;
                        }
                    }
                }
                if (bc == '#' && bi + 1 < body.size() && body[bi + 1] == '#') {
                    while (!substituted.empty() && (substituted.back() == ' ' || substituted.back() == '\t')) {
                        substituted.pop_back();
                    }
                    bi += 2;
                    while (bi < body.size() && (body[bi] == ' ' || body[bi] == '\t')) {
                        ++bi;
                    }
                    if (bi < body.size() && isIdentStart(body[bi])) {
                        size_t rend = bi + 1;
                        while (rend < body.size() && isIdentChar(body[rend])) {
                            ++rend;
                        }
                        std::string rhsRaw;
                        if (rawArgFor(body.substr(bi, rend - bi), rhsRaw)) {
                            substituted.append(rhsRaw);
                            bi = rend;
                            continue;
                        }
                    }
                    continue;
                }
                if (isIdentStart(bc)) {
                    size_t pend = bi + 1;
                    while (pend < body.size() && isIdentChar(body[pend])) {
                        ++pend;
                    }
                    const std::string_view tok = body.substr(bi, pend - bi);
                    size_t nextNonWs = pend;
                    while (nextNonWs < body.size() && (body[nextNonWs] == ' ' || body[nextNonWs] == '\t')) {
                        ++nextNonWs;
                    }
                    const bool followedByPaste = (nextNonWs + 1 < body.size() && body[nextNonWs] == '#' && body[nextNonWs + 1] == '#');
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
