/**
 * @file CompilerDriver.cpp
 * @brief End-to-end compilation pipeline orchestration for posixcc.
 */
#include "compiler/driver/CompilerDriver.hpp"

#include "compiler/diag/SourceManager.hpp"
#include "compiler/hir/ABIInfo.hpp"
#include "compiler/hir/HIR.hpp"
#include "compiler/hir/HIRVerifier.hpp"
#include "compiler/lex/Lexer.hpp"
#include "compiler/lex/Preprocessor.hpp"
#include "compiler/parse/AST.hpp"
#include "compiler/parse/ASTVerifier.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/sema/Sema.hpp"
#include "compiler/ssa/SSA.hpp"
#include "compiler/ssa/SSAOptimizer.hpp"
#include "compiler/ssa/SSAVerifier.hpp"
#include "compiler/x64/MIRVerifier.hpp"
#include "compiler/x64/X64Encoder.hpp"
#include "compiler/x64/X64Machine.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>
#include <unordered_set>

namespace compiler {

namespace {

    /**
     * @brief Strip C++20/23 module headers and export qualifiers from preprocessed module source.
     * @param source Preprocessed module interface source text.
     * @param outImportedModules Output list of transitively imported module names.
     * @return Clean C++23 source suitable for injection into importers.
     */
    std::string stripModuleSyntaxForImport(const std::string& source, std::vector<std::string>& outImportedModules)
    {
        std::istringstream in(source);
        std::ostringstream out;
        std::string line;
        bool pendingExportBlock = false;
        int exportBraceDepth = 0;

        auto trimLeft = [](const std::string& s) -> std::string {
            const size_t pos = s.find_first_not_of(" \t\r");
            return (pos == std::string::npos) ? "" : s.substr(pos);
        };

        while (std::getline(in, line)) {
            const std::string trimmed = trimLeft(line);
            if (trimmed.rfind("export module ", 0) == 0 || trimmed.rfind("module ", 0) == 0) {
                continue;
            }
            if (trimmed.rfind("import ", 0) == 0 || trimmed.rfind("export import ", 0) == 0) {
                const size_t start = trimmed.rfind("import ", 0) == 0 ? 7u : 14u;
                const size_t semi = trimmed.find(';', start);
                if (semi != std::string::npos) {
                    std::string m = trimLeft(trimmed.substr(start, semi - start));
                    while (!m.empty() && (m.back() == ' ' || m.back() == '\t' || m.back() == '\r')) {
                        m.pop_back();
                    }
                    if (!m.empty()) {
                        outImportedModules.push_back(m);
                    }
                }
                continue;
            }
            if (trimmed == "export {" || trimmed == "export{") {
                pendingExportBlock = true;
                exportBraceDepth = 1;
                continue;
            }
            if (pendingExportBlock) {
                int delta = 0;
                for (char ch : trimmed) {
                    if (ch == '{') {
                        ++delta;
                    } else if (ch == '}') {
                        --delta;
                    }
                }
                exportBraceDepth += delta;
                if (exportBraceDepth <= 0) {
                    pendingExportBlock = false;
                    continue;
                }
            }
            if (trimmed.rfind("export ", 0) == 0) {
                out << line.substr(line.find("export ") + 7u) << '\n';
            } else {
                out << line << '\n';
            }
        }
        return out.str();
    }

    /**
     * @brief Resolve and load a ModuleInterface by module name from memory or disk search paths.
     * @param moduleName Dotted module identifier name.
     * @param options Active CompileOptions with inMemoryModules and moduleSearchDirs.
     * @param outModule Deserialized ModuleInterface output.
     * @return True when located and parsed cleanly.
     */
    bool resolveModuleInterface(
        const std::string& moduleName,
        const CompileOptions& options,
        ModuleInterface& outModule)
    {
        const auto memIt = options.inMemoryModules.find(moduleName);
        if (memIt != options.inMemoryModules.end()) {
            return ModuleInterface::deserialize(memIt->second, outModule);
        }

        std::vector<std::filesystem::path> dirs;
        const std::filesystem::path inputParent = std::filesystem::path(options.inputPath).parent_path();
        if (!inputParent.empty()) {
            dirs.push_back(inputParent);
        }
        for (const std::string& d : options.moduleSearchDirs) {
            dirs.emplace_back(d);
        }

        const std::string fileName = moduleName + ".pcm";
        for (const auto& dir : dirs) {
            const std::filesystem::path candidate = dir / fileName;
            std::ifstream f(candidate);
            if (!f) {
                continue;
            }
            std::ostringstream ss;
            ss << f.rdbuf();
            return ModuleInterface::deserialize(ss.str(), outModule);
        }
        return false;
    }

    /**
     * @brief Locate the posixos root containing libc/include and build/libc.
     * @param options Compilation options with optional explicit posixOSRoot.
     * @return Resolved filesystem path, or empty path when unavailable.
     */
    std::filesystem::path resolvePosixOSRoot(const CompileOptions& options)
    {
        auto isValidRoot = [](const std::filesystem::path& p) {
            std::error_code ec;
            return !p.empty() && std::filesystem::is_directory(p / "libc" / "include", ec);
        };
        if (!options.posixOSRoot.empty()) {
            return std::filesystem::path(options.posixOSRoot);
        }
        if (const char* envRoot = std::getenv("POSIXOS_ROOT"); envRoot != nullptr && *envRoot != '\0') {
            return std::filesystem::path(envRoot);
        }
        if (const char* envSysroot = std::getenv("POSIXOS_SYSROOT"); envSysroot != nullptr && *envSysroot != '\0') {
            return std::filesystem::path(envSysroot);
        }
        const std::filesystem::path cwdCandidate = std::filesystem::current_path() / ".." / "posixos";
        if (isValidRoot(cwdCandidate)) {
            return std::filesystem::weakly_canonical(cwdCandidate);
        }
#ifdef COMPILER_SOURCE_DIR
        const std::filesystem::path srcCandidate = std::filesystem::path(COMPILER_SOURCE_DIR) / ".." / "posixos";
        if (isValidRoot(srcCandidate)) {
            return std::filesystem::weakly_canonical(srcCandidate);
        }
#endif
        return { };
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
        return { };
    }

    /**
     * @brief Locate the prebuilt C++23 ABI runtime object posixcc_cxxabi.o.
     * @param options Compilation options with optional runtimeObjPath.
     * @return Path to posixcc_cxxabi.o when present, otherwise empty.
     */
    std::filesystem::path resolveRuntimeObj(const CompileOptions& options)
    {
        std::error_code ec;
        if (!options.runtimeObjPath.empty()) {
            const std::filesystem::path p(options.runtimeObjPath);
            if (std::filesystem::is_regular_file(p, ec)) {
                return p;
            }
        }
#ifdef COMPILER_RUNTIME_OBJ_PATH
        const std::filesystem::path builtObj(COMPILER_RUNTIME_OBJ_PATH);
        if (std::filesystem::is_regular_file(builtObj, ec)) {
            return builtObj;
        }
#endif
        const std::filesystem::path localObj = std::filesystem::current_path() / "posixcc_cxxabi.o";
        if (std::filesystem::is_regular_file(localObj, ec)) {
            return localObj;
        }
        return { };
    }

    /**
     * @brief Check whether encoded machine code references undefined external symbols.
     * @param encoded Encoded x86-64 module.
     * @return True when any relocation targets an external symbol.
     */
    bool hasUnresolvedExternals(const EncodedModule& encoded)
    {
        std::unordered_set<std::string> defined;
        defined.reserve(encoded.symbolOffsets.size() + encoded.globals.size());
        for (const auto& [sym, off] : encoded.symbolOffsets) {
            (void)off;
            defined.insert(sym);
        }
        for (const EncodedGlobal& g : encoded.globals) {
            defined.insert(g.symbolName);
        }
        for (const X64Relocation& rel : encoded.relocations) {
            if (!defined.contains(rel.symbolName)) {
                return true;
            }
        }
        for (const X64DataRelocEntry& rel : encoded.rodataRelocations) {
            if (!defined.contains(rel.symbolName)) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Execute an external linker process without invoking a shell.
     * @param args Argument vector starting with executable name or path.
     * @return True when the child exits normally with status zero.
     */
    bool runLinkerCommand(const std::vector<std::string>& args)
    {
        if (args.empty()) {
            return false;
        }
        std::vector<char*> argv;
        argv.reserve(args.size() + 1u);
        for (const std::string& s : args) {
            argv.push_back(const_cast<char*>(s.c_str()));
        }
        argv.push_back(nullptr);

        const pid_t pid = ::fork();
        if (pid < 0) {
            return false;
        }
        if (pid == 0) {
            ::execvp(argv[0], argv.data());
            ::_exit(127);
        }
        int status = 0;
        if (::waitpid(pid, &status, 0) < 0) {
            return false;
        }
        return WIFEXITED(status) && WEXITSTATUS(status) == 0;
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
        auto matches = [&](const std::string& entry) {
            const std::filesystem::path ep = std::filesystem::weakly_canonical(std::filesystem::path(entry), ec);
            return (!norm.empty() && ep == norm) || (entry == dir.string());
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

} // namespace

std::string ModuleInterface::serialize() const
{
    std::ostringstream os;
    os << "PCM0\n";
    os << "module " << moduleName << "\n";
    os << "private ";
    for (size_t i = 0; i < privateSymbols.size(); ++i) {
        if (i > 0) {
            os << ',';
        }
        os << privateSymbols[i];
    }
    os << "\n---EXPORT---\n";
    os << exportedSource;
    return os.str();
}

bool ModuleInterface::deserialize(std::string_view raw, ModuleInterface& out)
{
    out = ModuleInterface { };
    const size_t marker = raw.find("\n---EXPORT---\n");
    if (marker == std::string_view::npos || raw.rfind("PCM0\n", 0) != 0) {
        return false;
    }
    const std::string_view header = raw.substr(5u, marker - 5u);
    out.exportedSource = std::string(raw.substr(marker + 14u));

    std::istringstream hs { std::string(header) };
    std::string line;
    while (std::getline(hs, line)) {
        if (line.rfind("module ", 0) == 0) {
            out.moduleName = line.substr(7u);
        } else if (line.rfind("private ", 0) == 0) {
            std::istringstream ps(line.substr(8u));
            std::string sym;
            while (std::getline(ps, sym, ',')) {
                if (!sym.empty()) {
                    out.privateSymbols.push_back(sym);
                }
            }
        }
    }
    return !out.moduleName.empty();
}

CompileResult CompilerDriver::compileSource(std::string source, const CompileOptions& options)
{
    CompileResult result;

    TargetInfo target = TargetInfo::forPosixOSUserspace();
    if (options.mode == TargetMode::FreestandingKernel) {
        target = TargetInfo::forPosixOSKernel();
    } else if (options.targetTriple.find("linux") != std::string::npos) {
        target = TargetInfo::forLinuxHost();
    }

    if (options.disableRedZone) {
        target.disableRedZone = true;
        target.layout.redZoneBytes = 0;
    }
    if (options.useKernelCodeModel) {
        target.codeModel = CodeModel::Kernel;
    }
    if (options.noExceptions) {
        target.noExceptions = true;
    }
    if (options.noRtti) {
        target.noRtti = true;
    }

    const std::filesystem::path posixRoot = resolvePosixOSRoot(options);

    SourceManager sourceManager;
    DiagnosticsEngine diagnostics;

    // Stage 0: Translation phase 4 preprocessing.
    Preprocessor preprocessor(diagnostics, target.isFreestanding);
    preprocessor.defineMacro("__POSIXCC__", "1");
    for (const std::string& dir : options.includeDirs) {
        preprocessor.addIncludeDir(dir);
    }
    for (const std::string& dir : options.systemIncludeDirs) {
        preprocessor.addSystemIncludeDir(dir);
    }
    if (!target.isFreestanding && !options.noStdLibInc) {
        if (!options.stdlibDir.empty() || target.triple == "x86_64-unknown-posixos") {
            const std::filesystem::path stdlibPath = resolveStdlibDir(options);
            if (!stdlibPath.empty() && !hasIncludeDir(options, stdlibPath)) {
                preprocessor.addSystemIncludeDir(stdlibPath.string());
            }
        }
        if (!posixRoot.empty()) {
            const std::filesystem::path libcInc = posixRoot / "libc" / "include";
            std::error_code ec;
            if (std::filesystem::is_directory(libcInc, ec)) {
                preprocessor.addSystemIncludeDir(libcInc.string());
            }
        }
    }
    for (const auto& [name, val] : options.defines) {
        preprocessor.defineMacro(name, val);
    }
    std::string preprocessed = preprocessor.preprocess(options.inputPath, source);
    if (diagnostics.hasErrors()) {
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }

    // Extract C++23 module imports in caller source before injecting BMI code.
    std::unordered_set<std::string> privateImportedSymbols;
    std::string combinedSource = preprocessed;
    {
        std::vector<std::string> directImports;
        const std::string cleanedCaller = stripModuleSyntaxForImport(preprocessed, directImports);

        if (!directImports.empty()) {
            // Tokenize caller alone first so ModulePrivateAccess checks only caller tokens.
            SourceManager callerSm;
            const uint32_t callerFileId = callerSm.addFile(options.inputPath, preprocessed);
            Lexer callerLexer(callerSm, diagnostics, callerFileId);
            const std::vector<Token> callerTokens = callerLexer.tokenize();
            if (diagnostics.hasErrors()) {
                result.diagnostics = diagnostics.diagnostics();
                return result;
            }

            std::unordered_set<std::string> visitedModules;
            std::ostringstream injected;
            auto loadRecursive = [&](auto& self, const std::string& modName) -> bool {
                if (visitedModules.contains(modName)) {
                    return true;
                }
                visitedModules.insert(modName);
                ModuleInterface bmi;
                if (!resolveModuleInterface(modName, options, bmi)) {
                    diagnostics.emitError(DiagnosticId::ModuleNotFound, SourceLocation { 1, 1, 0 }, modName);
                    return false;
                }
                for (const std::string& priv : bmi.privateSymbols) {
                    privateImportedSymbols.insert(priv);
                }
                std::vector<std::string> nestedImports;
                const std::string modBody = stripModuleSyntaxForImport(bmi.exportedSource, nestedImports);
                for (const std::string& nested : nestedImports) {
                    if (!self(self, nested)) {
                        return false;
                    }
                }
                injected << modBody << "\n";
                return true;
            };

            for (const std::string& modName : directImports) {
                if (!loadRecursive(loadRecursive, modName)) {
                    result.diagnostics = diagnostics.diagnostics();
                    return result;
                }
            }

            if (!privateImportedSymbols.empty()) {
                for (const Token& tok : callerTokens) {
                    if (tok.kind == TokenKind::Identifier && privateImportedSymbols.contains(tok.lexeme)) {
                        diagnostics.emitError(DiagnosticId::ModulePrivateAccess, tok.location, tok.lexeme);
                        result.diagnostics = diagnostics.diagnostics();
                        return result;
                    }
                }
            }

            injected << cleanedCaller;
            combinedSource = injected.str();
        }
    }

    const uint32_t fileId = sourceManager.addFile(options.inputPath, std::move(combinedSource));

    // Stage 1: Lexical analysis (Phases 1-3).
    Lexer lexer(sourceManager, diagnostics, fileId);
    const std::vector<Token> tokens = lexer.tokenize();
    if (diagnostics.hasErrors()) {
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }

    // Stage 2: Parsing + mandatory ASTVerifier.
    ASTContext astContext;
    Parser parser(tokens, astContext, diagnostics);
    TranslationUnit* tu = parser.parseTranslationUnit();
    if (tu == nullptr || diagnostics.hasErrors() || !ASTVerifier::verify(tu, diagnostics)) {
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }

    // Stage 3: Semantic analysis.
    Sema sema(target, diagnostics);
    if (!sema.analyze(tu) || diagnostics.hasErrors()) {
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }

    // Build Binary Module Interface (.pcm) when defining a module interface or requesting BMI output.
    if (tu->moduleDecl != nullptr && tu->moduleDecl->isInterface) {
        ModuleInterface bmi;
        bmi.moduleName = tu->moduleDecl->moduleName;
        std::vector<std::string> dummyImports;
        bmi.exportedSource = stripModuleSyntaxForImport(preprocessed, dummyImports);
        for (const FunctionDecl* fn : tu->functions) {
            if (!fn->isExported) {
                bmi.privateSymbols.push_back(fn->name);
            }
        }
        for (const StructDecl* sd : tu->structs) {
            if (!sd->isExported && !sd->isTemplateInstantiation) {
                bmi.privateSymbols.push_back(sd->name);
            }
        }
        for (const GlobalVarDecl* gv : tu->globals) {
            if (!gv->isExported) {
                bmi.privateSymbols.push_back(gv->name);
            }
        }
        for (const EnumDecl* ed : tu->enums) {
            bmi.privateSymbols.push_back(ed->name);
        }
        result.bmiContent = bmi.serialize();
    }

    if (options.emitBmi) {
        result.success = true;
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }

    // Stage 4: ABI & HIR lowering + mandatory HIRVerifier.
    const ABIInfo abi(target);
    const HIRModule hir = HIRLowerer::lower(*tu, abi);
    if (!HIRVerifier::verify(hir, diagnostics)) {
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }

    // Stage 5: SSA construction, optimization passes, and mandatory SSAVerifier checks.
    SSAModule ssa = SSABuilder::build(hir);
    if (!SSAVerifier::verify(ssa, diagnostics)) {
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }
    if (options.optLevel != OptLevel::O0) {
        SSAOptimizer::optimize(ssa, options.optLevel);
        if (!SSAVerifier::verify(ssa, diagnostics)) {
            result.diagnostics = diagnostics.diagnostics();
            return result;
        }
    }

    // Stage 6: x86-64 MIR lowering, peephole optimization, and mandatory MIRVerifier.
    const X64Machine machine(target);
    X64Module mir = machine.lower(ssa);
    if (options.optLevel != OptLevel::O0) {
        X64Machine::optimizeMIR(mir, options.optLevel);
    }
    if (!MIRVerifier::verify(mir, target, diagnostics)) {
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }

    // Stage 7: Native x86-64 machine encoding.
    EncodedModule encoded = X64Encoder::encode(mir, diagnostics);
    if (diagnostics.hasErrors()) {
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }

    // Stage 8: ELF64 emission + hosted linking + mandatory ELFValidator.
    encoded.emitEhInitStub = !target.isFreestanding;
    std::vector<uint8_t> elfBytes;
    if (options.outputKind == ELFOutputKind::RelocatableObject) {
        elfBytes = ELF64Writer::writeObject(encoded);
    } else {
        const bool needExtLink = hasUnresolvedExternals(encoded)
            || !options.extraObjectPaths.empty()
            || (target.triple == "x86_64-unknown-linux-gnu"
                && (!encoded.comdatSections.empty() || !encoded.initArrayRelocations.empty()));
        std::error_code ec;
        const std::filesystem::path libcBuildDir = posixRoot.empty() ? std::filesystem::path() : (posixRoot / "build" / "libc");
        const bool hasPosixLibc = (target.triple == "x86_64-unknown-posixos")
            && !posixRoot.empty()
            && std::filesystem::is_regular_file(libcBuildDir / "libc.a", ec)
            && std::filesystem::is_regular_file(libcBuildDir / "libm.a", ec)
            && std::filesystem::is_regular_file(libcBuildDir / "crti.o", ec)
            && std::filesystem::is_regular_file(libcBuildDir / "crt0.o", ec)
            && std::filesystem::is_regular_file(libcBuildDir / "crtn.o", ec);

        if (!needExtLink && options.posixOSRoot.empty()) {
            elfBytes = ELF64Writer::writeExecutable(encoded, "main");
        } else {
            const std::vector<uint8_t> objBytes = ELF64Writer::writeObject(encoded);
            if (!objBytes.empty()) {
                const auto tmpBase = std::filesystem::temp_directory_path()
                    / ("posixcc_link_" + std::to_string(::getpid()));
                const auto tmpObj = tmpBase.string() + ".o";
                const auto tmpOut = tmpBase.string() + ".out";
                if (ELF64Writer::writeToFile(tmpObj, objBytes, false)) {
                    const std::filesystem::path rtObj = resolveRuntimeObj(options);
                    std::vector<std::string> linkArgs;
                    bool canLink = false;
                    if (target.triple == "x86_64-unknown-posixos" && hasPosixLibc) {
                        canLink = true;
                        linkArgs.push_back(options.linkerPath.empty() ? "ld.lld" : options.linkerPath);
                        linkArgs.push_back("-z");
                        linkArgs.push_back("max-page-size=0x1000");
                        linkArgs.push_back("-z");
                        linkArgs.push_back("separate-code");
                        linkArgs.push_back("-z");
                        linkArgs.push_back("norelro");
                        linkArgs.push_back("--gc-sections");
                        linkArgs.push_back("-o");
                        linkArgs.push_back(tmpOut);
                        linkArgs.push_back((libcBuildDir / "crti.o").string());
                        linkArgs.push_back((libcBuildDir / "crt0.o").string());
                        linkArgs.push_back(tmpObj);
                        for (const std::string& extra : options.extraObjectPaths) {
                            linkArgs.push_back(extra);
                        }
                        if (!rtObj.empty()) {
                            linkArgs.push_back(rtObj.string());
                        }
                        linkArgs.push_back("--start-group");
                        linkArgs.push_back((libcBuildDir / "libc.a").string());
                        linkArgs.push_back((libcBuildDir / "libm.a").string());
                        linkArgs.push_back("--end-group");
                        linkArgs.push_back((libcBuildDir / "crtn.o").string());
                    } else if (target.triple != "x86_64-unknown-posixos") {
                        canLink = true;
                        linkArgs.push_back("/usr/bin/cc");
                        linkArgs.push_back("-no-pie");
                        linkArgs.push_back("-Wl,--gc-sections");
                        linkArgs.push_back("-Wl,--build-id=none");
                        linkArgs.push_back(tmpObj);
                        for (const std::string& extra : options.extraObjectPaths) {
                            linkArgs.push_back(extra);
                        }
                        if (!rtObj.empty()) {
                            linkArgs.push_back(rtObj.string());
                        }
                        linkArgs.push_back("-lm");
                        linkArgs.push_back("-o");
                        linkArgs.push_back(tmpOut);
                    }

                    if (canLink && runLinkerCommand(linkArgs)) {
                        std::ifstream linkedIn(tmpOut, std::ios::binary | std::ios::ate);
                        if (linkedIn) {
                            const std::streamsize sz = linkedIn.tellg();
                            if (sz > 0) {
                                linkedIn.seekg(0, std::ios::beg);
                                elfBytes.resize(static_cast<size_t>(sz));
                                linkedIn.read(reinterpret_cast<char*>(elfBytes.data()), sz);
                            }
                        }
                    }
                    std::filesystem::remove(tmpObj, ec);
                    std::filesystem::remove(tmpOut, ec);
                }
            }
        }
    }
    if (elfBytes.empty() || !ELFValidator::validate(elfBytes, options.outputKind, diagnostics)) {
        if (!diagnostics.hasErrors()) {
            diagnostics.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "ELF64 emission failed");
        }
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }

    result.success = true;
    result.elfBytes = std::move(elfBytes);
    result.diagnostics = diagnostics.diagnostics();
    return result;
}

CompileResult CompilerDriver::compileFile(const CompileOptions& options)
{
    CompileResult result;
    std::ifstream in(options.inputPath);
    if (!in) {
        DiagnosticsEngine diag;
        diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Cannot open input file");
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
            DiagnosticsEngine diag;
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Cannot write output BMI file");
            result.success = false;
            result.diagnostics = diag.diagnostics();
            return result;
        }
        bmiOut.write(result.bmiContent.data(), static_cast<std::streamsize>(result.bmiContent.size()));
        return result;
    }

    const bool executable = (options.outputKind == ELFOutputKind::StaticExecutable);
    if (!ELF64Writer::writeToFile(options.outputPath, result.elfBytes, executable)) {
        DiagnosticsEngine diag;
        diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Cannot write output ELF64 file");
        result.success = false;
        result.diagnostics = diag.diagnostics();
    }
    return result;
}

} // namespace compiler
