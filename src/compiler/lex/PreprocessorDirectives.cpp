/**
 * @file PreprocessorDirectives.cpp
 * @brief Predefined macro tables, directive parsers, and header include resolution.
 */
#include "PreprocessorInternal.hpp"

#include <array>
#include <cctype>
#include <charconv>
#include <fstream>
#include <sstream>

/// @cond INTERNAL
namespace compiler::lex {

namespace {

static constexpr std::array<PredefinedMacroEntry, 53> kPredefinedMacros = { {
    // [ISO/IEC 14882:2024 §15.11] Predefined C++23 and target architecture macros.
    { "__cplusplus", "202302L" },
    { "__x86_64__", "1" },
    { "__amd64__", "1" },
    { "__LP64__", "1" },
    { "__victorios__", "1" },
    // [SysV AMD64 ABI §3.1.2] Standard LP64 built-in type macros.
    { "__SIZE_TYPE__", "unsigned long" },
    { "__PTRDIFF_TYPE__", "long" },
    { "__INT8_TYPE__", "signed char" },
    { "__INT16_TYPE__", "short" },
    { "__INT32_TYPE__", "int" },
    { "__INT64_TYPE__", "long" },
    { "__UINT8_TYPE__", "unsigned char" },
    { "__UINT16_TYPE__", "unsigned short" },
    { "__UINT32_TYPE__", "unsigned int" },
    { "__UINT64_TYPE__", "unsigned long" },
    { "__INTPTR_TYPE__", "long" },
    { "__UINTPTR_TYPE__", "unsigned long" },
    { "__INTMAX_TYPE__", "long" },
    { "__UINTMAX_TYPE__", "unsigned long" },
    { "__WCHAR_TYPE__", "int" },
    { "__CHAR_BIT__", "8" },
    { "__STDCPP_DEFAULT_NEW_ALIGNMENT__", "16UL" },
    // [ISO/IEC 14882:2024 §15.11] Truthful core language feature-test macros.
    { "__cpp_alias_templates", "200704L" },
    { "__cpp_attributes", "200809L" },
    { "__cpp_binary_literals", "201304L" },
    { "__cpp_char8_t", "201811L" },
    { "__cpp_concepts", "202002L" },
    { "__cpp_consteval", "201811L" },
    { "__cpp_constexpr", "201304L" },
    { "__cpp_constinit", "201907L" },
    { "__cpp_decltype", "200707L" },
    { "__cpp_deduction_guides", "201703L" },
    { "__cpp_delegating_constructors", "200604L" },
    { "__cpp_fold_expressions", "201603L" },
    { "__cpp_if_constexpr", "201606L" },
    { "__cpp_if_consteval", "202106L" },
    { "__cpp_impl_coroutine", "201902L" },
    { "__cpp_initializer_lists", "200806L" },
    { "__cpp_inline_variables", "201606L" },
    { "__cpp_lambdas", "200907L" },
    { "__cpp_modules", "201907L" },
    { "__cpp_nested_namespace_definitions", "201411L" },
    { "__cpp_nsdmi", "200809L" },
    { "__cpp_range_based_for", "201603L" },
    { "__cpp_raw_strings", "200710L" },
    { "__cpp_return_type_deduction", "201304L" },
    { "__cpp_rvalue_references", "200610L" },
    { "__cpp_size_t_suffix", "202011L" },
    { "__cpp_static_assert", "201411L" },
    { "__cpp_structured_bindings", "201606L" },
    { "__cpp_using_enum", "201907L" },
    { "__cpp_variable_templates", "201304L" },
    { "__cpp_variadic_templates", "200704L" },
} };

static constexpr std::array<std::string_view, 58> kSupportedBuiltins = { {
    "__is_trivial",
    "__is_trivially_copyable",
    "__is_pod",
    "__is_standard_layout",
    "__is_class",
    "__is_union",
    "__is_enum",
    "__is_scoped_enum",
    "__is_empty",
    "__is_polymorphic",
    "__is_abstract",
    "__is_final",
    "__is_aggregate",
    "__has_virtual_destructor",
    "__is_base_of",
    "__builtin_offsetof",
    "__builtin_is_constant_evaluated",
    "__builtin_addressof",
    "__underlying_type",
    "__builtin_unreachable",
    "__builtin_FILE",
    "__builtin_LINE",
    "__builtin_FUNCTION",
    "__builtin_COLUMN",
    "__is_trivially_constructible",
    "__is_trivially_assignable",
    "__is_trivially_destructible",
    "__has_unique_object_representations",
    "__is_layout_compatible",
    "__is_pointer_interconvertible_base_of",
    "__builtin_is_implicit_lifetime",
    "__reference_constructs_from_temporary",
    "__reference_converts_from_temporary",
    "__reference_binds_to_temporary",
    "__is_function",
    "__is_same",
    "__is_same_as",
    "__is_convertible",
    "__is_convertible_to",
    "__is_nothrow_convertible",
    "__is_constructible",
    "__is_nothrow_constructible",
    "__is_assignable",
    "__is_nothrow_assignable",
    "__is_destructible",
    "__is_nothrow_destructible",
    "__builtin_bit_cast",
    "__builtin_launder",
    "__builtin_constant_p",
    "__builtin_assume",
    "__builtin_source_location",
    "__builtin_coro_promise",
    "__builtin_coro_done",
    "__builtin_coro_resume",
    "__builtin_coro_destroy",
    "__builtin_add_overflow",
    "__builtin_sub_overflow",
    "__builtin_mul_overflow",
} };

/**
 * @brief Append include candidate paths from directories to out.
 * @param dirs Search directory list.
 * @param headerName Requested header path.
 * @param out Destination candidate list.
 */
void appendIncludeDirs(
    const std::vector<std::string>& dirs, std::string_view headerName, std::vector<std::filesystem::path>& out)
{
    for (const std::string& dir : dirs) {
        out.push_back(std::filesystem::path(dir) / headerName);
    }
}

} // namespace

const PredefinedMacroEntry* getPredefinedMacros(size_t& outCount)
{
    outCount = kPredefinedMacros.size();
    return kPredefinedMacros.data();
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

/**
 * @brief Parse the argument payload of a #define directive.
 * @param arg Trimmed text following '#define'.
 * @return Parsed macro definition (empty name when malformed).
 */
ParsedMacroDef parseDefinePayload(std::string_view arg)
{
    ParsedMacroDef def;
    size_t endName = 0;
    while ((endName < arg.size()) && isIdentChar(arg[endName])) {
        ++endName;
    }
    def.name = std::string(arg.substr(0, endName));
    if (def.name.empty()) {
        return def;
    }
    if ((endName >= arg.size()) || (arg[endName] != '(')) {
        def.body = std::string(trimSpaces(arg.substr(endName)));
        return def;
    }
    // [ISO/IEC 14882:2024 §15.6] Immediate '(' introduces a function-like macro.
    const size_t closeParen = arg.find(')', endName + 1);
    if (closeParen == std::string_view::npos) {
        return def;
    }
    def.isFunctionLike                  = true;
    const std::string_view paramText    = arg.substr(endName + 1, closeParen - endName - 1);
    const std::vector<std::string> rawP = splitMacroArgs(paramText);
    for (const std::string& p : rawP) {
        if (p == "...") {
            def.isVariadic = true;
        } else if (!p.empty()) {
            def.params.push_back(p);
        } else {
            // Skip empty parameter entry.
        }
    }
    def.body = std::string(trimSpaces(arg.substr(closeParen + 1)));
    return def;
}

/**
 * @brief Parse a '#<cmd> <arg>' header line and strip inline comments.
 * @param trimmed Leading/trailing trimmed source line beginning with '#'.
 * @param inBlockComment Updated true when directive leaves a block comment open.
 * @param outCmd Output directive name view.
 * @return Cleaned directive argument text.
 */
std::string parseDirectiveHeader(std::string_view trimmed, bool& inBlockComment, std::string_view& outCmd)
{
    const std::string_view rest = trimSpaces(trimmed.substr(1));
    size_t endCmd               = 0;
    while ((endCmd < rest.size()) && isIdentChar(rest[endCmd])) {
        ++endCmd;
    }
    outCmd = rest.substr(0, endCmd);
    return stripDirectiveComments(trimSpaces(rest.substr(endCmd)), inBlockComment);
}

/**
 * @brief Parse a quoted or angle-bracketed include argument view.
 * @param incArg Macro-expanded trimmed include argument.
 * @return ParsedIncludeArg with empty headerName on syntax mismatch.
 */
ParsedIncludeArg parseIncludeTarget(std::string_view incArg)
{
    ParsedIncludeArg result;
    if (incArg.size() < 2) {
        return result;
    }
    if ((incArg.front() == '"') && (incArg.back() == '"')) {
        result.headerName = std::string(incArg.substr(1, incArg.size() - 2));
        return result;
    }
    if ((incArg.front() == '<') && (incArg.back() == '>')) {
        result.headerName = std::string(incArg.substr(1, incArg.size() - 2));
        result.isSystem   = true;
        return result;
    }
    return result;
}

/**
 * @brief Return the canonical filesystem path string or fallback raw path on error.
 * @param rawPath Input file path view.
 * @return Canonical path string.
 */
std::string canonicalPathOrRaw(std::string_view rawPath)
{
    std::error_code ec;
    const std::filesystem::path canon = std::filesystem::weakly_canonical(std::filesystem::path(rawPath), ec);
    return ec ? std::string(rawPath) : canon.string();
}

/**
 * @brief Build ordered candidate paths for an include search request.
 * @param req Include search parameters.
 * @param includeDirs User -I include directories.
 * @param systemIncludeDirs System -isystem include directories.
 * @return Ordered list of candidate filesystem paths.
 */
std::vector<std::filesystem::path> buildIncludeCandidates(const IncludeSearchRequest& req,
    const std::vector<std::string>& includeDirs, const std::vector<std::string>& systemIncludeDirs)
{
    std::vector<std::filesystem::path> candidates;
    if (!req.isIncludeNext && !req.isSystem && !req.currentFile.empty()) {
        candidates.push_back(std::filesystem::path(req.currentFile).parent_path() / req.headerName);
    }
    if (!req.isSystem) {
        appendIncludeDirs(includeDirs, req.headerName, candidates);
        appendIncludeDirs(systemIncludeDirs, req.headerName, candidates);
    } else {
        appendIncludeDirs(systemIncludeDirs, req.headerName, candidates);
        appendIncludeDirs(includeDirs, req.headerName, candidates);
    }
    return candidates;
}

/**
 * @brief Return true when cmd names a conditional inclusion directive.
 * @param cmd Directive keyword view.
 * @return True for if/ifdef/ifndef/elif/elifdef/elifndef/else/endif.
 */
bool isConditionalDirective(std::string_view cmd)
{
    static constexpr std::array<std::string_view, 8> kCondCmds = { {
        "ifdef",
        "ifndef",
        "if",
        "elif",
        "elifdef",
        "elifndef",
        "else",
        "endif",
    } };
    for (std::string_view name : kCondCmds) {
        if (cmd == name) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Parse the numeric target line and optional filename from an expanded #line argument.
 * @param expLine Macro-expanded #line payload.
 * @param endRawLine Raw physical end line of the directive.
 * @param outDelta Updated lineDelta_ value when a valid line integer was parsed.
 * @param outLogicalFile Updated logicalFile_ when a quoted file path was present.
 */
void applyLineDirectivePayload(
    std::string_view expLine, uint32_t endRawLine, int64_t& outDelta, std::string& outLogicalFile)
{
    const std::string_view lv = trimSpaces(expLine);
    size_t numEnd             = 0;
    while ((numEnd < lv.size()) && (std::isdigit(static_cast<unsigned char>(lv[numEnd])) != 0)) {
        ++numEnd;
    }
    if (numEnd == 0) {
        return;
    }
    int64_t targetLine                  = 0;
    const std::from_chars_result parsed = std::from_chars(lv.data(), lv.data() + numEnd, targetLine);
    if ((parsed.ec == std::errc {}) && (parsed.ptr == (lv.data() + numEnd))) {
        outDelta = targetLine - static_cast<int64_t>(endRawLine + 1u);
    }
    const std::string_view fileRest = trimSpaces(lv.substr(numEnd));
    if ((fileRest.size() >= 2) && (fileRest.front() == '"') && (fileRest.back() == '"')) {
        outLogicalFile = std::string(fileRest.substr(1, fileRest.size() - 2));
    }
}

/**
 * @brief Build a diagnostic SourceLocation using the optional source manager.
 * @param sourceManager Optional source manager pointer.
 * @param logicalFile Active logical file path.
 * @param logicalLine One-based logical line number.
 * @return Populated SourceLocation.
 */
compiler::diag::SourceLocation makeDirectiveLoc(
    compiler::diag::SourceManager* sourceManager, const std::string& logicalFile, uint32_t logicalLine)
{
    const uint32_t diagFileId = (sourceManager != nullptr) ? sourceManager->getOrAddVirtualFile(logicalFile) : 1u;
    return compiler::diag::SourceLocation { diagFileId, 0, logicalLine, 1 };
}

/**
 * @brief Check whether a directive argument requires macro expansion before include parsing.
 * @param incArg Trimmed include argument view.
 * @return True when argument does not start with '"' or '<'.
 */
bool needsIncludeMacroExpand(std::string_view incArg)
{
    return incArg.empty() || ((incArg.front() != '"') && (incArg.front() != '<'));
}

/**
 * @brief Emit a #warning or #error diagnostic.
 * @param ctx Diagnostic context.
 * @param isErr True for #error, false for #warning.
 * @param lineNum One-based logical line number.
 * @param msg Diagnostic message text.
 */
void emitDirectiveDiagnostic(const DirectiveDiagCtx& ctx, bool isErr, uint32_t lineNum, std::string_view msg)
{
    const compiler::diag::SourceLocation loc = makeDirectiveLoc(ctx.sourceManager, ctx.logicalFile, lineNum);
    const compiler::diag::DiagnosticId id
        = isErr ? compiler::diag::DiagnosticId::PreprocessorError : compiler::diag::DiagnosticId::PreprocessorWarning;
    const compiler::diag::DiagnosticSeverity sev
        = isErr ? compiler::diag::DiagnosticSeverity::Error : compiler::diag::DiagnosticSeverity::Warning;
    ctx.diagnostics.emit(id, sev, loc, msg);
}

/**
 * @brief Return true when depth is within kMaxIncludeDepth, else emit IncludeNotFound.
 * @param diagnostics Diagnostic sink.
 * @param depth Current include nesting depth.
 * @return True when processing continues.
 */
bool checkIncludeDepth(compiler::diag::DiagnosticsEngine& diagnostics, int depth)
{
    if (static_cast<uint32_t>(depth) <= compiler::diag::TranslationLimits::kMaxIncludeDepth) {
        return true;
    }
    diagnostics.emitError(
        compiler::diag::DiagnosticId::IncludeNotFound, compiler::diag::SourceLocation {}, "Include recursion limit");
    return false;
}

bool Preprocessor::isMacroDefined(std::string_view name) const
{
    return (name == "__has_include") || (name == "__has_include_next") || (name == "__has_cpp_attribute")
        || (name == "__has_builtin") || (name == "__FILE__") || (name == "__LINE__") || (name == "__COUNTER__")
        || macros_.contains(std::string(name));
}

int64_t Preprocessor::evalBuiltinProbe(std::string_view builtinName)
{
    const std::string_view clean = trimSpaces(builtinName);
    for (std::string_view supported : kSupportedBuiltins) {
        if (clean == supported) {
            return 1;
        }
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
    if ((clean == "likely") || (clean == "unlikely") || (clean == "no_unique_address")) {
        return 201803;
    }
    if (clean == "assume") {
        return 202207;
    }
    return 0;
}

// clean-allow: CC-002 (header signature fixed in Preprocessor.hpp)
bool Preprocessor::findIncludePath(std::string_view currentFile, std::string_view headerName, bool isSystem,
    std::filesystem::path& outPath, std::string& outResolved, bool isIncludeNext) const
{
    if (isIncludeNext && currentFile.empty()) {
        return false;
    }
    const std::string currentCanon = isIncludeNext ? canonicalPathOrRaw(currentFile) : "";
    const IncludeSearchRequest req { currentFile, headerName, isSystem, isIncludeNext };
    const std::vector<std::filesystem::path> candidates = buildIncludeCandidates(req, includeDirs_, systemIncludeDirs_);
    bool passedCurrent                                  = !isIncludeNext;
    for (const std::filesystem::path& candidate : candidates) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(candidate, ec)) {
            continue;
        }
        const std::string resolved = canonicalPathOrRaw(candidate.string());
        if (!passedCurrent) {
            passedCurrent = (resolved == currentCanon);
            continue;
        }
        outPath     = candidate;
        outResolved = resolved;
        return true;
    }
    return false;
}

bool Preprocessor::hasInclude(
    std::string_view currentFile, std::string_view headerName, bool isSystem, bool isIncludeNext) const
{
    std::filesystem::path foundPath;
    std::string resolved;
    return findIncludePath(currentFile, headerName, isSystem, foundPath, resolved, isIncludeNext);
}

// clean-allow: CC-002 (header signature fixed in Preprocessor.hpp)
bool Preprocessor::resolveInclude(std::string_view currentFile, std::string_view headerName, bool isSystem,
    std::string& outResolved, std::string& outContent, bool isIncludeNext) const
{
    std::filesystem::path foundPath;
    if (!findIncludePath(currentFile, headerName, isSystem, foundPath, outResolved, isIncludeNext)) {
        return false;
    }
    if (!readFileText(foundPath, outContent)) {
        return false;
    }
    // [cpp.include] A macro-only header can change output without a line map entry.
    // @satisfies REQ-CPP23-15-01-L05
    if (sourceManager_ != nullptr) {
        static_cast<void>(sourceManager_->getOrAddVirtualFile(outResolved));
    }
    return true;
}

std::string_view formatVisibilityPragmaMarker(std::string_view arg)
{
    std::string compact;
    compact.reserve(arg.size());
    for (char ch : arg) {
        if ((ch != ' ') && (ch != '\t') && (ch != '\r')) {
            compact.push_back(ch);
        }
    }
    if (compact == "GCCvisibilitypush(hidden)") {
        return "__ccc_pragma_visibility_push_hidden;";
    }
    if (compact == "GCCvisibilitypush(default)") {
        return "__ccc_pragma_visibility_push_default;";
    }
    if (compact == "GCCvisibilitypop") {
        return "__ccc_pragma_visibility_pop;";
    }
    return {};
}

} // namespace compiler::lex
/// @endcond
