/**
 * @file CompilerDriver.cpp
 * @brief End-to-end compilation pipeline orchestration for Centurion.
 */
#include "CompilerDriverInternal.hpp"

#include "compiler/diag/SourceManager.hpp"
#include "compiler/lex/Lexer.hpp"
#include "compiler/parse/ASTVerifier.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/sema/Sema.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

/// @cond INTERNAL
namespace compiler::driver {

void defineTargetPredefinedMacros(compiler::lex::Preprocessor& pp, const std::string& triple)
{
    pp.defineMacro("__CENTURION__", "1");
    if (triple.find("linux") != std::string::npos) {
        // [ISO/IEC 14882:2024 §15.11] Hosted Linux targets do not expose __victorios__.
        pp.undefineMacro("__victorios__");
        pp.defineMacro("__CENTURION_LINUX_HOST__", "1");
        pp.defineMacro("__linux__", "1");
        pp.defineMacro("__unix__", "1");
        pp.defineMacro("__ELF__", "1");
        pp.defineMacro("__SIZEOF_SHORT__", "2");
        pp.defineMacro("__SIZEOF_INT__", "4");
        pp.defineMacro("__SIZEOF_LONG__", "8");
        pp.defineMacro("__SIZEOF_LONG_LONG__", "8");
        pp.defineMacro("__SIZEOF_POINTER__", "8");
        pp.defineMacro("__SIZEOF_FLOAT__", "4");
        pp.defineMacro("__SIZEOF_DOUBLE__", "8");
        pp.defineMacro("__SIZEOF_LONG_DOUBLE__", "16");
        pp.defineMacro("__BYTE_ORDER__", "1234");
        pp.defineMacro("__ORDER_LITTLE_ENDIAN__", "1234");
        pp.defineMacro("__ORDER_BIG_ENDIAN__", "4321");
        // [ISO/IEC 14882:2024 §15.11] glibc <features.h> and libc++ test macros require GNU version markers.
        pp.defineMacro("__GNUC__", "4");
        pp.defineMacro("__GNUC_MINOR__", "2");
        pp.defineMacro("__GNUC_PATCHLEVEL__", "1");
    }
    pp.defineMacro("__ATOMIC_RELAXED", "0");
    pp.defineMacro("__ATOMIC_CONSUME", "1");
    pp.defineMacro("__ATOMIC_ACQUIRE", "2");
    pp.defineMacro("__ATOMIC_RELEASE", "3");
    pp.defineMacro("__ATOMIC_ACQ_REL", "4");
    pp.defineMacro("__ATOMIC_SEQ_CST", "5");
}

namespace {

bool isValidVictoriosRoot(const std::filesystem::path& p)
{
    std::error_code ec;
    return !p.empty() && std::filesystem::is_directory(p / "libc" / "include", ec);
}

std::filesystem::path trySiblingVictoriosDir(const char* dirName)
{
    const std::filesystem::path cwdCandidate = std::filesystem::current_path() / ".." / dirName;
    if (isValidVictoriosRoot(cwdCandidate)) {
        return std::filesystem::weakly_canonical(cwdCandidate);
    }
#ifdef COMPILER_SOURCE_DIR
    const std::filesystem::path srcCandidate = std::filesystem::path(COMPILER_SOURCE_DIR) / ".." / dirName;
    if (isValidVictoriosRoot(srcCandidate)) {
        return std::filesystem::weakly_canonical(srcCandidate);
    }
#endif
    return {};
}

/**
 * @brief Locate the victorios root containing libc/include and build/libc.
 * @param options Compilation options with optional explicit victoriosRoot.
 * @return Resolved filesystem path, or empty path when unavailable.
 */
std::filesystem::path resolveVictoriosRoot(const CompileOptions& options)
{
    if (!options.victoriosRoot.empty()) {
        return std::filesystem::path(options.victoriosRoot);
    }
    if (!options.sysroot.empty() && isValidVictoriosRoot(std::filesystem::path(options.sysroot))) {
        return std::filesystem::path(options.sysroot);
    }
    const char* envRoot = std::getenv("VICTORIOS_ROOT");
    if ((envRoot != nullptr) && (*envRoot != '\0')) {
        return std::filesystem::path(envRoot);
    }
    const char* envSysroot = std::getenv("VICTORIOS_SYSROOT");
    if ((envSysroot != nullptr) && (*envSysroot != '\0')) {
        return std::filesystem::path(envSysroot);
    }
    // @satisfies REQ-ARCH-DRV-02-L02
    const std::filesystem::path upper = trySiblingVictoriosDir("VictoriOS");
    return upper.empty() ? trySiblingVictoriosDir("victorios") : upper;
}

/**
 * @brief Locate the C++23 stdlib header directory.
 * @param options Compilation options with optional explicit stdlibDir.
 * @return Resolved stdlib path, or empty path when absent.
 */
std::filesystem::path resolveStdlibDir(const CompileOptions& options)
{
    std::error_code ec;
    if (!options.stdlibDir.empty()) {
        return std::filesystem::path(options.stdlibDir);
    }
#ifdef COMPILER_SOURCE_DIR
    const std::filesystem::path srcStdlib = std::filesystem::path(COMPILER_SOURCE_DIR) / "stdlib";
    if (std::filesystem::is_directory(srcStdlib, ec)) {
        return srcStdlib;
    }
#endif
    const std::filesystem::path cwdStdlib = std::filesystem::current_path() / "stdlib";
    if (std::filesystem::is_directory(cwdStdlib, ec)) {
        return cwdStdlib;
    }
    return {};
}

/**
 * @brief Check if an include path is already present in user or system search lists.
 * @param options Active compile options.
 * @param dir Candidate directory path.
 * @return True when dir matches an existing include entry.
 */
bool hasIncludeDir(const CompileOptions& options, const std::filesystem::path& dir)
{
    std::error_code ec;
    const std::filesystem::path norm = std::filesystem::weakly_canonical(dir, ec);
    auto matches                     = [&](const std::string& entry) {
        const std::filesystem::path ep = std::filesystem::weakly_canonical(std::filesystem::path(entry), ec);
        return (!norm.empty() && (ep == norm)) || (entry == dir.string());
    };
    for (const std::string& d : options.includeDirs) {
        if (matches(d)) {
            return true;
        }
    }
    for (const std::string& d : options.systemIncludeDirs) {
        if (matches(d)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Find the newest compiler builtin include directory under base.
 * @param base Compiler library root directory.
 * @return Path to the latest builtin include directory, or empty path.
 */
std::filesystem::path findLatestBuiltinInclude(const std::filesystem::path& base)
{
    std::error_code ec;
    std::filesystem::path best;
    std::string bestName;
    if (!std::filesystem::is_directory(base, ec)) {
        return best;
    }
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(base, ec)) {
        if (!entry.is_directory(ec)) {
            continue;
        }
        const std::filesystem::path incDir = entry.path() / "include";
        if (!std::filesystem::is_directory(incDir, ec)) {
            continue;
        }
        const std::string verName = entry.path().filename().string();
        if (best.empty() || (verName > bestName)) {
            best     = incDir;
            bestName = verName;
        }
    }
    return best;
}

void pushIfExistingDir(const std::filesystem::path& p, std::vector<std::filesystem::path>& dirs)
{
    std::error_code ec;
    if (std::filesystem::is_directory(p, ec)) {
        dirs.push_back(p);
    }
}

std::vector<std::filesystem::path> resolveHostPosixIncludeDirs(const CompileOptions& options)
{
    std::vector<std::filesystem::path> dirs;
    if (!options.sysroot.empty()) {
        const std::filesystem::path root(options.sysroot);
        pushIfExistingDir(root / "usr" / "include" / "x86_64-linux-gnu", dirs);
        pushIfExistingDir(root / "usr" / "include", dirs);
        pushIfExistingDir(root / "include", dirs);
        return dirs;
    }
    pushIfExistingDir("/usr/include/x86_64-linux-gnu", dirs);
    pushIfExistingDir("/usr/include", dirs);
    const std::filesystem::path clangBuiltin = findLatestBuiltinInclude("/usr/lib/clang");
    if (!clangBuiltin.empty()) {
        dirs.push_back(clangBuiltin);
        return dirs;
    }
    const std::filesystem::path gccBuiltin = findLatestBuiltinInclude("/usr/lib/gcc/x86_64-linux-gnu");
    if (!gccBuiltin.empty()) {
        dirs.push_back(gccBuiltin);
    }
    return dirs;
}

/**
 * @brief Fill missing origin file paths on recorded diagnostics.
 * @param diagnostics Output diagnostic list to normalise.
 * @param sourceManager Source manager storing virtual and physical file records.
 * @param fallbackPath Default input path when no fileId matches.
 */
void populateDiagnosticFilePaths(std::vector<compiler::diag::Diagnostic>& diagnostics,
    const compiler::diag::SourceManager& sourceManager, const std::string& fallbackPath)
{
    for (size_t i = 0; i < diagnostics.size(); ++i) {
        if (diagnostics[i].filePath.empty()) {
            const std::string_view resolved = sourceManager.filePath(diagnostics[i].location.fileId);
            diagnostics[i].filePath         = resolved.empty() ? fallbackPath : std::string(resolved);
        }
    }
}

} // namespace

std::string ModuleInterface::serialize() const
{
    // [ISO/IEC 14882:2024 §10] Binary Module Interface (BMI1) deterministic wire encoding.
    std::string out;
    auto writeU8  = [&](uint8_t v) { out.push_back(static_cast<char>(v)); };
    auto writeU32 = [&](uint32_t v) {
        for (int shift = 0; shift < 32; shift += 8) {
            out.push_back(static_cast<char>((v >> static_cast<uint32_t>(shift)) & 0xFFu));
        }
    };
    auto writeStr = [&](const std::string& s) {
        writeU32(static_cast<uint32_t>(s.size()));
        out.append(s);
    };
    auto writeStrVec = [&](const std::vector<std::string>& vec) {
        writeU32(static_cast<uint32_t>(vec.size()));
        for (const std::string& item : vec) {
            writeStr(item);
        }
    };

    out.append("BMI1", 4u);
    writeU32(formatVersion);
    const uint8_t flags
        = static_cast<uint8_t>((isInterface ? 1u : 0u) | (isPartition ? 2u : 0u) | (isHeaderUnit ? 4u : 0u));
    writeU8(flags);
    writeStr(moduleName);
    writeStr(partitionName);
    writeStrVec(exportedImports);
    writeStrVec(directImports);
    writeU32(static_cast<uint32_t>(symbols.size()));
    for (const ModuleSymbolRecord& rec : symbols) {
        writeStr(rec.name);
        writeStr(rec.mangledName);
        writeU8(static_cast<uint8_t>(rec.kind));
        writeU8(static_cast<uint8_t>(rec.isExported ? 1u : 0u));
    }
    writeStrVec(privateSymbols);
    writeStr(exportedSource);
    return out;
}

namespace {

struct BmiReader {
    std::string_view raw;
    size_t pos { 4u };

    bool readU8(uint8_t& v)
    {
        if (pos >= raw.size()) {
            return false;
        }
        v = static_cast<uint8_t>(raw[pos++]);
        return true;
    }

    bool readU32(uint32_t& v)
    {
        if ((pos + 4u) > raw.size()) {
            return false;
        }
        v = static_cast<uint32_t>(static_cast<uint8_t>(raw[pos]))
            | (static_cast<uint32_t>(static_cast<uint8_t>(raw[pos + 1u])) << 8u)
            | (static_cast<uint32_t>(static_cast<uint8_t>(raw[pos + 2u])) << 16u)
            | (static_cast<uint32_t>(static_cast<uint8_t>(raw[pos + 3u])) << 24u);
        pos += 4u;
        return true;
    }

    bool readStr(std::string& s)
    {
        uint32_t len = 0;
        if (!readU32(len) || ((pos + len) > raw.size())) {
            return false;
        }
        s.assign(raw.data() + pos, len);
        pos += len;
        return true;
    }

    bool readStrVec(std::vector<std::string>& vec)
    {
        uint32_t count = 0;
        if (!readU32(count)) {
            return false;
        }
        vec.clear();
        vec.reserve(std::min<uint32_t>(count, 4096u));
        for (uint32_t i = 0; i < count; ++i) {
            std::string item;
            if (!readStr(item)) {
                return false;
            }
            vec.push_back(std::move(item));
        }
        return true;
    }

    bool readSymbols(std::vector<ModuleSymbolRecord>& symbols)
    {
        uint32_t symCount = 0;
        if (!readU32(symCount)) {
            return false;
        }
        symbols.reserve(std::min<uint32_t>(symCount, 4096u));
        for (uint32_t i = 0; i < symCount; ++i) {
            ModuleSymbolRecord rec;
            uint8_t kindByte = 0;
            uint8_t expByte  = 0;
            if (!readStr(rec.name) || !readStr(rec.mangledName) || !readU8(kindByte) || !readU8(expByte)) {
                return false;
            }
            rec.kind       = static_cast<ModuleSymbolKind>(kindByte);
            rec.isExported = (expByte != 0u);
            symbols.push_back(std::move(rec));
        }
        return true;
    }
};

void applyStackProtectorGuardMode(const CompileOptions& options, compiler::target::TargetInfo& target)
{
    // @satisfies REQ-ARCH-DRV-03-L02
    const bool useTlsGuard = options.stackProtectorTlsGuard
        || (!target.isFreestanding && options.stackProtectorStrong && !options.stackProtectorGlobalGuard);
    const bool useGlobalGuard = options.stackProtectorGlobalGuard
        || (target.isFreestanding && options.stackProtectorStrong && !options.stackProtectorTlsGuard);
    target.stackProtectorStrong      = options.stackProtectorStrong;
    target.stackProtectorGlobalGuard = useGlobalGuard;
    target.stackProtectorTlsGuard    = useTlsGuard;
}

compiler::target::TargetInfo configureTargetInfo(const CompileOptions& options)
{
    compiler::target::TargetInfo target = compiler::target::TargetInfo::forVictoriosUserspace();
    if (options.mode == compiler::target::TargetMode::FreestandingKernel) {
        target = compiler::target::TargetInfo::forVictoriosKernel();
        if (options.targetTriple.find("linux") != std::string::npos) {
            target.triple = options.targetTriple;
        }
    } else if (options.targetTriple.find("linux") != std::string::npos) {
        target = compiler::target::TargetInfo::forLinuxHost();
    }
    // No action required for remaining cases.
    if (options.disableRedZone) {
        target.disableRedZone      = true;
        target.layout.redZoneBytes = 0;
    }
    if (options.useKernelCodeModel) {
        target.codeModel = compiler::target::CodeModel::Kernel;
    }
    if (options.noExceptions) {
        target.noExceptions = true;
    }
    if (options.noRtti) {
        target.noRtti = true;
    }
    const bool effectivePic = options.isPic || (options.outputKind == compiler::x64::ELFOutputKind::SharedLibrary);

    target.isPic               = effectivePic;
    target.functionSections    = options.functionSections;
    target.disableSse          = options.disableSse;
    target.noThreadsafeStatics = options.noThreadsafeStatics;
    target.noBuiltin           = options.noBuiltin;
    applyStackProtectorGuardMode(options, target);
    return target;
}

bool writeDepFile(const CompileOptions& options, const compiler::diag::SourceManager& sourceManager)
{
    if (!options.emitDepFile) {
        return true;
    }
    std::string depOutPath = options.depFilePath;
    if (depOutPath.empty()) {
        std::filesystem::path p(options.outputPath);
        p.replace_extension(".d");
        depOutPath = p.string();
    }
    std::ofstream out(depOutPath, std::ios::trunc);
    if (!out) {
        return false;
    }
    const std::string targetRule = options.depTargetName.empty() ? options.outputPath : options.depTargetName;
    out << targetRule << ": " << options.inputPath;
    std::vector<std::string> seen { options.inputPath };
    for (size_t idx = 1u; idx <= sourceManager.fileCount(); ++idx) {
        const std::string path(sourceManager.filePath(static_cast<uint32_t>(idx)));
        if (path.empty() || (std::find(seen.begin(), seen.end(), path) != seen.end())) {
            continue;
        }
        seen.push_back(path);
        out << " \\\n  " << path;
    }
    out << "\n";
    return static_cast<bool>(out);
}

bool isInSystemIncludeList(const CompileOptions& options, const std::filesystem::path& dir)
{
    std::error_code ec;
    const std::filesystem::path norm = std::filesystem::weakly_canonical(dir, ec);
    for (const std::string& d : options.systemIncludeDirs) {
        const std::filesystem::path ep = std::filesystem::weakly_canonical(std::filesystem::path(d), ec);
        if ((!norm.empty() && (ep == norm)) || (d == dir.string())) {
            return true;
        }
    }
    return false;
}

void addUniqueSystemDir(compiler::lex::Preprocessor& preprocessor, const CompileOptions& options,
    std::vector<std::filesystem::path>& added, const std::filesystem::path& candidate, bool allowIfInUserInclude)
{
    if (candidate.empty()) {
        return;
    }
    if (allowIfInUserInclude ? isInSystemIncludeList(options, candidate) : hasIncludeDir(options, candidate)) {
        return;
    }
    std::error_code ec;
    const std::filesystem::path norm = std::filesystem::weakly_canonical(candidate, ec);
    for (const std::filesystem::path& existing : added) {
        const std::filesystem::path exNorm = std::filesystem::weakly_canonical(existing, ec);
        if ((!norm.empty() && (exNorm == norm)) || (existing == candidate)) {
            return;
        }
    }
    preprocessor.addSystemIncludeDir(candidate.string());
    added.push_back(candidate);
}

void configurePreprocessorIncludeDirs(compiler::lex::Preprocessor& preprocessor, const CompileOptions& options,
    const compiler::target::TargetInfo& target, const std::filesystem::path& victoriosRoot)
{
    for (const std::string& dir : options.includeDirs) {
        preprocessor.addIncludeDir(dir);
    }
    for (const std::string& dir : options.systemIncludeDirs) {
        preprocessor.addSystemIncludeDir(dir);
    }
    if (options.noStdLibInc) {
        return;
    }
    std::vector<std::filesystem::path> added;
    addUniqueSystemDir(preprocessor, options, added, resolveStdlibDir(options), true);
    if (target.isFreestanding) {
        return;
    }
    if ((target.triple == "x86_64-unknown-victorios") && !victoriosRoot.empty()) {
        const std::filesystem::path libcInc = victoriosRoot / "libc" / "include";
        std::error_code ec;
        if (std::filesystem::is_directory(libcInc, ec)) {
            addUniqueSystemDir(preprocessor, options, added, libcInc, false);
        }
    } else if (target.triple.find("linux") != std::string::npos) {
        for (const std::filesystem::path& sysDir : resolveHostPosixIncludeDirs(options)) {
            addUniqueSystemDir(preprocessor, options, added, sysDir, false);
        }
    }
    // No action required for remaining cases.
}

void configurePreprocessor(compiler::lex::Preprocessor& preprocessor, const CompileOptions& options,
    const compiler::target::TargetInfo& target, const std::filesystem::path& victoriosRoot)
{
    if (target.noExceptions) {
        preprocessor.undefineMacro("__cpp_exceptions");
    } else {
        preprocessor.defineMacro("__cpp_exceptions", "199711L");
    }
    if (target.noRtti) {
        preprocessor.undefineMacro("__cpp_rtti");
    } else {
        preprocessor.defineMacro("__cpp_rtti", "199711L");
    }
    defineTargetPredefinedMacros(preprocessor, target.triple);
    configurePreprocessorIncludeDirs(preprocessor, options, target, victoriosRoot);
    for (const auto& [name, val] : options.defines) {
        preprocessor.defineMacro(name, val);
    }
}

bool readBmiMetadata(BmiReader& reader, ModuleInterface& out)
{
    uint8_t flags = 0;
    if (!reader.readU32(out.formatVersion) || (out.formatVersion != 1u) || !reader.readU8(flags)) {
        return false;
    }
    out.isInterface  = (flags & 1u) != 0u;
    out.isPartition  = (flags & 2u) != 0u;
    out.isHeaderUnit = (flags & 4u) != 0u;
    return true;
}

bool readBmiBody(BmiReader& reader, ModuleInterface& out)
{
    return reader.readStr(out.moduleName) && reader.readStr(out.partitionName) && reader.readStrVec(out.exportedImports)
        && reader.readStrVec(out.directImports) && reader.readSymbols(out.symbols)
        && reader.readStrVec(out.privateSymbols) && reader.readStr(out.exportedSource);
}

struct FrontendContext {
    const CompileOptions& options;
    const compiler::target::TargetInfo& target;
    compiler::diag::SourceManager& sourceManager;
    compiler::diag::DiagnosticsEngine& diagnostics;
};

struct FrontendOutput {
    compiler::parse::ASTContext astContext;
    compiler::parse::TranslationUnit* tu { nullptr };
    std::string preprocessed;
    ModuleImportState modState;
};

bool runFrontendStages(std::string source, FrontendContext& ctx, FrontendOutput& out)
{
    const std::filesystem::path victoriosRoot = resolveVictoriosRoot(ctx.options);
    compiler::lex::Preprocessor preprocessor(ctx.diagnostics, ctx.target.isFreestanding, &ctx.sourceManager);
    configurePreprocessor(preprocessor, ctx.options, ctx.target, victoriosRoot);
    out.preprocessed = preprocessor.preprocess(ctx.options.inputPath, source);
    if (ctx.diagnostics.hasErrors()) {
        return false;
    }
    std::string combinedSource = out.preprocessed;
    if (!prepareCombinedModuleSource(combinedSource, ctx.options, preprocessor, ctx.diagnostics, out.modState)) {
        return false;
    }
    const uint32_t fileId = ctx.sourceManager.addFile(ctx.options.inputPath, std::move(combinedSource));
    preprocessor.populateLineMap(ctx.sourceManager, fileId, out.modState.prefixLines);
    compiler::lex::Lexer lexer(ctx.sourceManager, ctx.diagnostics, fileId);
    const std::vector<compiler::lex::Token> tokens = lexer.tokenize();
    compiler::parse::Parser parser(tokens, out.astContext, ctx.diagnostics);
    out.tu = ctx.diagnostics.hasErrors() ? nullptr : parser.parseTranslationUnit();
    if ((out.tu == nullptr) || ctx.diagnostics.hasErrors()
        || !compiler::parse::ASTVerifier::verify(out.tu, ctx.diagnostics)) {
        return false;
    }
    out.tu->sourceFilePath = ctx.options.inputPath;
    compiler::sema::Sema sema(ctx.target, ctx.diagnostics);
    return sema.analyze(out.tu) && !ctx.diagnostics.hasErrors();
}

} // namespace

bool ModuleInterface::deserialize(std::string_view raw, ModuleInterface& out)
{
    out = ModuleInterface {};
    if ((raw.size() < 9u) || (raw.substr(0, 4) != "BMI1")) {
        return false;
    }
    BmiReader reader { raw };
    if (!readBmiMetadata(reader, out) || !readBmiBody(reader, out)) {
        return false;
    }
    return !out.moduleName.empty();
}

CompileResult CompilerDriver::compileSource(std::string source, const CompileOptions& options)
{
    CompileResult result;
    const compiler::target::TargetInfo target = configureTargetInfo(options);
    const std::filesystem::path victoriosRoot = resolveVictoriosRoot(options);
    compiler::diag::SourceManager sourceManager;
    compiler::diag::DiagnosticsEngine diagnostics;
    diagnostics.setSourceManager(&sourceManager);
    diagnostics.setWarningsAsErrors(options.warningsAsErrors);
    FrontendOutput fe;
    auto failWithDiags = [&]() {
        result.diagnostics = diagnostics.diagnostics();
        populateDiagnosticFilePaths(result.diagnostics, sourceManager, options.inputPath);
        return result;
    };
    FrontendContext feCtx { options, target, sourceManager, diagnostics };
    if (!runFrontendStages(std::move(source), feCtx, fe)) {
        return failWithDiags();
    }
    result.bmiContent = buildSerializedBmi(*fe.tu, fe.preprocessed, target, fe.modState);
    if (!writeDepFile(options, sourceManager)) {
        diagnostics.emitError(compiler::diag::DiagnosticId::VerifierFailure, {}, "Failed to write dependency file.");
        return failWithDiags();
    }
    if (options.emitBmi) {
        result.success     = true;
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }
    compiler::x64::EncodedModule encoded;
    if (!lowerMiddleAndBackend(*fe.tu, target, options, diagnostics, encoded)) {
        return failWithDiags();
    }
    std::vector<uint8_t> elfBytes = emitAndLinkElf(encoded, target, options, victoriosRoot);
    if (elfBytes.empty() || !compiler::x64::ELFValidator::validate(elfBytes, options.outputKind, diagnostics)) {
        if (!diagnostics.hasErrors()) {
            diagnostics.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
                "ELF64 emission failed");
        }
        return failWithDiags();
    }
    result.success  = true;
    result.elfBytes = std::move(elfBytes);
    return failWithDiags();
}

CompileResult CompilerDriver::compileFile(const CompileOptions& options)
{
    CompileResult result;
    std::ifstream in(options.inputPath);
    if (!in) {
        compiler::diag::DiagnosticsEngine diag;
        diag.emitError(
            compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {}, "Cannot open input file");
        result.diagnostics = diag.diagnostics();
        return result;
    }

    std::ostringstream buffer;
    buffer << in.rdbuf();

    result = compileSource(buffer.str(), options);
    if (!result.success) {
        return result;
    }

    if (options.emitBmi) {
        std::ofstream bmiOut(options.outputPath, std::ios::binary | std::ios::trunc);
        if (!bmiOut) {
            compiler::diag::DiagnosticsEngine diag;
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
                "Cannot write output BMI file");
            result.success     = false;
            result.diagnostics = diag.diagnostics();
            return result;
        }
        bmiOut.write(result.bmiContent.data(), static_cast<std::streamsize>(result.bmiContent.size()));
        return result;
    }

    const bool executable = ((options.outputKind == compiler::x64::ELFOutputKind::StaticExecutable)
        || (options.outputKind == compiler::x64::ELFOutputKind::SharedLibrary));
    if (!compiler::x64::ELF64Writer::writeToFile(options.outputPath, result.elfBytes, executable)) {
        compiler::diag::DiagnosticsEngine diag;
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "Cannot write output ELF64 file");
        result.success     = false;
        result.diagnostics = diag.diagnostics();
    }
    return result;
}

} // namespace compiler::driver
/// @endcond
