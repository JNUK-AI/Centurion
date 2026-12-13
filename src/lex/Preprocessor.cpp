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
    macros_["__cplusplus"] = "202302L";
    macros_["__x86_64__"] = "1";
    macros_["__amd64__"] = "1";
    macros_["__LP64__"] = "1";
    macros_["__posixos__"] = "1";
    macros_["__STDC_HOSTED__"] = isFreestanding ? "0" : "1";
    if (isFreestanding) {
        macros_["__POSIXOS_KERNEL__"] = "1";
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
    macros_[std::move(name)] = std::move(value);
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
                const bool hasMacro = macros_.contains(std::string(arg));
                const bool cond = (cmd == "ifdef") ? hasMacro : !hasMacro;
                const bool active = parent && cond;
                condStack.push_back(CondFrame { parent, active, active });
                outText.push_back('\n');
                continue;
            }
            if (cmd == "if") {
                const bool parent = isActive();
                const bool cond = evaluateCondition(arg);
                const bool active = parent && cond;
                condStack.push_back(CondFrame { parent, active, active });
                outText.push_back('\n');
                continue;
            }
            if (cmd == "elif") {
                if (!condStack.empty()) {
                    CondFrame& top = condStack.back();
                    if (top.parentActive && !top.branchTaken && evaluateCondition(arg)) {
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
            if (cmd == "define") {
                size_t endName = 0;
                while (endName < arg.size() && isIdentChar(arg[endName])) {
                    ++endName;
                }
                const std::string name(arg.substr(0, endName));
                const std::string val(trimSpaces(arg.substr(endName)));
                if (!name.empty()) {
                    macros_[name] = val;
                }
                outText.push_back('\n');
                continue;
            }
            if (cmd == "undef") {
                macros_.erase(std::string(arg));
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

bool Preprocessor::resolveInclude(
    std::string_view currentFile,
    std::string_view headerName,
    bool isSystem,
    std::string& outResolved,
    std::string& outContent) const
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
        if (std::filesystem::is_regular_file(candidate, ec) && readFileText(candidate, outContent)) {
            const auto canon = std::filesystem::weakly_canonical(candidate, ec);
            outResolved = ec ? candidate.string() : canon.string();
            return true;
        }
    }
    return false;
}

bool Preprocessor::evaluateCondition(std::string_view expr) const
{
    const std::string_view s = trimSpaces(expr);
    if (s.empty() || s == "0") {
        return false;
    }
    if (s == "1") {
        return true;
    }
    if (s.starts_with("!defined(") && s.ends_with(")")) {
        const std::string name(trimSpaces(s.substr(9, s.size() - 10)));
        return !macros_.contains(name);
    }
    if (s.starts_with("defined(") && s.ends_with(")")) {
        const std::string name(trimSpaces(s.substr(8, s.size() - 9)));
        return macros_.contains(name);
    }
    const auto it = macros_.find(std::string(s));
    if (it != macros_.end()) {
        return !it->second.empty() && it->second != "0";
    }
    return false;
}

std::string Preprocessor::expandMacros(std::string_view line) const
{
    if (macros_.empty()) {
        return std::string(line);
    }
    std::string out;
    out.reserve(line.size());
    bool inString = false;
    bool inChar = false;

    for (size_t idx = 0; idx < line.size();) {
        const char ch = line[idx];
        if (!inChar && ch == '"' && (idx == 0 || line[idx - 1] != '\\')) {
            inString = !inString;
            out.push_back(ch);
            ++idx;
            continue;
        }
        if (!inString && ch == '\'' && (idx == 0 || line[idx - 1] != '\\')) {
            inChar = !inChar;
            out.push_back(ch);
            ++idx;
            continue;
        }
        if (!inString && !inChar && ch == '/' && (idx + 1) < line.size() && line[idx + 1] == '/') {
            out.append(line.substr(idx));
            break;
        }
        if (!inString && !inChar && (std::isalpha(static_cast<unsigned char>(ch)) != 0 || ch == '_')) {
            size_t end = idx + 1;
            while (end < line.size() && isIdentChar(line[end])) {
                ++end;
            }
            const std::string ident(line.substr(idx, end - idx));
            const auto it = macros_.find(ident);
            if (it != macros_.end()) {
                out.append(it->second);
            } else {
                out.append(ident);
            }
            idx = end;
            continue;
        }
        out.push_back(ch);
        ++idx;
    }
    return out;
}

} // namespace compiler
