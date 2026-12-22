/**
 * @file CompilerDriver.cpp
 * @brief End-to-end compilation pipeline orchestration for Centurion.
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

#include <algorithm>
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
     * @brief Define target-specific predefined macros on a preprocessor instance.
     * @param pp Preprocessor receiving target macro definitions.
     * @param triple Target triple string selecting hosted Linux or VictoriOS macros.
     */
    void defineTargetPredefinedMacros(Preprocessor& pp, const std::string& triple)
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

    /**
     * @brief Strip C++20/23 module/export/import syntax and extract imported module/header names.
     * @param source Preprocessed module or consumer source text.
     * @param outImportedModules Output list of imported module or header unit names.
     * @param stopAtPrivateFragment True when extracting BMI interface source (excludes module :private;).
     * @param outDeclaredModule Optional output for declared module name (e.g. "M" or "M:part").
     * @param outIsInterface Optional output set true for export module declarations.
     * @return Clean C++23 source suitable for parsing or injection into importers.
     */
    std::string stripModuleSyntaxForImport(
        const std::string& source,
        std::vector<std::string>& outImportedModules,
        bool stopAtPrivateFragment = false,
        std::string* outDeclaredModule = nullptr,
        bool* outIsInterface = nullptr,
        std::vector<std::string>* outExportedImports = nullptr)
    {
        std::istringstream in(source);
        std::ostringstream out;
        std::string line;
        bool pendingExportBlock = false;
        int exportBraceDepth = 0;
        std::string activePrimaryModule;

        auto trimBoth = [](std::string s) -> std::string {
            const size_t first = s.find_first_not_of(" \t\r");
            if (first == std::string::npos) {
                return "";
            }
            s = s.substr(first);
            while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
                s.pop_back();
            }
            return s;
        };

        auto recordImportTarget = [&](std::string target, bool isExported) {
            target = trimBoth(std::move(target));
            if (target.empty()) {
                return;
            }
            if (target.front() == ':' && !activePrimaryModule.empty()) {
                target = activePrimaryModule + target;
            } else if (target.size() >= 2u
                && ((target.front() == '"' && target.back() == '"')
                    || (target.front() == '<' && target.back() == '>'))) {
                target = "__hdr__:" + target.substr(1u, target.size() - 2u);
            }
            if (isExported && outExportedImports != nullptr) {
                outExportedImports->push_back(target);
            }
            outImportedModules.push_back(std::move(target));
        };

        while (std::getline(in, line)) {
            const std::string trimmed = trimBoth(line);
            if (trimmed == "module;" || trimmed == "module ;") {
                out << '\n';
                continue;
            }
            if (trimmed == "module :private;" || trimmed == "module:private;" || trimmed == "module :private ;") {
                if (stopAtPrivateFragment) {
                    break;
                }
                out << '\n';
                continue;
            }
            if (trimmed.rfind("export module ", 0) == 0 || trimmed.rfind("module ", 0) == 0) {
                const bool isExp = (trimmed.rfind("export module ", 0) == 0);
                const size_t start = isExp ? 14u : 7u;
                const size_t semi = trimmed.find(';', start);
                std::string m = trimBoth(semi != std::string::npos ? trimmed.substr(start, semi - start) : trimmed.substr(start));
                if (!m.empty()) {
                    const size_t colonPos = m.find(':');
                    activePrimaryModule = (colonPos == std::string::npos) ? m : m.substr(0u, colonPos);
                    if (outDeclaredModule != nullptr) {
                        *outDeclaredModule = m;
                    }
                    if (outIsInterface != nullptr) {
                        *outIsInterface = isExp;
                    }
                    // Module implementation unit (module M;) implicitly imports primary interface M.
                    if (!isExp && colonPos == std::string::npos) {
                        outImportedModules.push_back(m);
                    }
                }
                out << '\n';
                continue;
            }
            if (trimmed.rfind("import ", 0) == 0 || trimmed.rfind("export import ", 0) == 0) {
                const bool isExpImp = (trimmed.rfind("export import ", 0) == 0);
                const size_t start = isExpImp ? 14u : 7u;
                const size_t semi = trimmed.find(';', start);
                if (semi != std::string::npos) {
                    recordImportTarget(trimmed.substr(start, semi - start), isExpImp);
                }
                out << '\n';
                continue;
            }
            if (trimmed == "export {" || trimmed == "export{") {
                pendingExportBlock = true;
                exportBraceDepth = 1;
                out << '\n';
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
                    out << '\n';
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
     * @brief Rewrite non-exported module-linkage identifiers in source for ODR isolation.
     * @param source Stripped C++23 module source.
     * @param moduleName Owning module identifier.
     * @param symbolsToIsolate Set of non-exported module-linkage symbol names.
     * @return Source with isolated internal symbol names.
     */
    std::string isolateModuleSymbols(
        const std::string& source,
        const std::string& moduleName,
        const std::unordered_set<std::string>& symbolsToIsolate)
    {
        if (moduleName.empty() || symbolsToIsolate.empty()) {
            return source;
        }
        std::string modPrefix = "__centurion_mod_";
        for (char c : moduleName) {
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
                modPrefix.push_back(c);
            } else {
                modPrefix.push_back('_');
            }
        }
        modPrefix.push_back('_');

        std::string out;
        out.reserve(source.size() + 64u);
        auto isIdentStart = [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
        };
        auto isIdentChar = [&](char c) {
            return isIdentStart(c) || (c >= '0' && c <= '9');
        };
        for (size_t i = 0; i < source.size();) {
            if (source[i] == '"' || source[i] == '\'') {
                const char quote = source[i];
                out.push_back(source[i++]);
                while (i < source.size()) {
                    if (source[i] == '\\' && i + 1 < source.size()) {
                        out.push_back(source[i++]);
                        out.push_back(source[i++]);
                        continue;
                    }
                    const char ch = source[i++];
                    out.push_back(ch);
                    if (ch == quote) {
                        break;
                    }
                }
                continue;
            }
            if (isIdentStart(source[i])) {
                const size_t start = i;
                while (i < source.size() && isIdentChar(source[i])) {
                    ++i;
                }
                const std::string ident = source.substr(start, i - start);
                if (symbolsToIsolate.contains(ident)) {
                    out.append(modPrefix);
                }
                out.append(ident);
                continue;
            }
            out.push_back(source[i++]);
        }
        return out;
    }

    /**
     * @brief Resolve and load a ModuleInterface or header unit by name from memory or disk.
     * @param moduleName Dotted module identifier, partition name, or `__hdr__:<path>`.
     * @param options Active CompileOptions with inMemoryModules and search directories.
     * @param outModule Deserialized or synthesized ModuleInterface output.
     * @return True when located and loaded cleanly.
     */
    bool resolveModuleInterface(
        const std::string& moduleName,
        const CompileOptions& options,
        ModuleInterface& outModule)
    {
        if (moduleName.rfind("__hdr__:", 0) == 0) {
            const std::string hdrPath = moduleName.substr(8u);
            const auto memIt = options.inMemoryModules.find(hdrPath);
            if (memIt != options.inMemoryModules.end()) {
                if (ModuleInterface::deserialize(memIt->second, outModule)) {
                    return true;
                }
                outModule = ModuleInterface { };
                outModule.moduleName = hdrPath;
                outModule.isHeaderUnit = true;
                outModule.exportedSource = memIt->second;
                return true;
            }
            std::vector<std::filesystem::path> hdrDirs;
            const std::filesystem::path inputParent = std::filesystem::path(options.inputPath).parent_path();
            if (!inputParent.empty()) {
                hdrDirs.push_back(inputParent);
            }
            for (const std::string& d : options.includeDirs) {
                hdrDirs.emplace_back(d);
            }
            for (const std::string& d : options.systemIncludeDirs) {
                hdrDirs.emplace_back(d);
            }
            for (const auto& dir : hdrDirs) {
                const std::filesystem::path cand = dir / hdrPath;
                std::ifstream f(cand);
                if (!f) {
                    continue;
                }
                std::ostringstream ss;
                ss << f.rdbuf();
                outModule = ModuleInterface { };
                outModule.moduleName = hdrPath;
                outModule.isHeaderUnit = true;
                outModule.exportedSource = ss.str();
                return true;
            }
            return false;
        }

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

        std::string sanitized = moduleName;
        std::replace(sanitized.begin(), sanitized.end(), ':', '-');
        const std::vector<std::string> candidates = {
            moduleName + ".pcm",
            moduleName + ".bmi",
            sanitized + ".pcm",
            sanitized + ".bmi"
        };
        for (const auto& dir : dirs) {
            for (const std::string& fileName : candidates) {
                const std::filesystem::path candidate = dir / fileName;
                std::ifstream f(candidate, std::ios::binary);
                if (!f) {
                    continue;
                }
                std::ostringstream ss;
                ss << f.rdbuf();
                return ModuleInterface::deserialize(ss.str(), outModule);
            }
        }
        if (moduleName == "std" || moduleName == "std.compat") {
            // [ISO/IEC 14882:2024 §16.4.2.3] Synthesize sovereign std / std.compat module interface from stdlib headers.
            std::ostringstream synth;
            const char* stdHeaders[] = {
                "version", "cstddef", "cstdint", "climits", "cfloat", "limits",
                "type_traits", "concepts", "compare", "utility", "tuple", "array",
                "span", "string_view", "string", "vector", "memory", "optional",
                "variant", "expected", "functional", "iterator", "algorithm",
                "numeric", "bit", "exception", "new", "typeinfo",
                "source_location", "coroutine", "cstring", "cmath", "cstdlib", "cstdio"
            };
            for (const char* hdr : stdHeaders) {
                synth << "#include <" << hdr << ">\n";
            }
            if (moduleName == "std.compat") {
                const char* cHeaders[] = {
                    "stddef.h", "stdint.h", "limits.h", "float.h"
                };
                for (const char* hdr : cHeaders) {
                    synth << "#include <" << hdr << ">\n";
                }
            }
            DiagnosticsEngine ppDiag;
            Preprocessor pp(ppDiag, options.mode == TargetMode::FreestandingKernel);
            if (options.noExceptions) {
                pp.undefineMacro("__cpp_exceptions");
            } else {
                pp.defineMacro("__cpp_exceptions", "199711L");
            }
            if (options.noRtti) {
                pp.undefineMacro("__cpp_rtti");
            } else {
                pp.defineMacro("__cpp_rtti", "199711L");
            }
            defineTargetPredefinedMacros(pp, options.targetTriple);
            for (const std::string& inc : options.includeDirs) {
                pp.addIncludeDir(inc);
            }
            for (const std::string& sysInc : options.systemIncludeDirs) {
                pp.addSystemIncludeDir(sysInc);
            }
            for (const auto& [k, v] : options.defines) {
                pp.defineMacro(k, v);
            }
            const std::string expanded = pp.preprocess("<" + moduleName + ">", synth.str());
            if (!ppDiag.hasErrors() && !expanded.empty()) {
                outModule.moduleName = moduleName;
                outModule.isInterface = true;
                outModule.exportedSource = expanded;
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Locate the victorios root containing libc/include and build/libc.
     * @param options Compilation options with optional explicit victoriosRoot.
     * @return Resolved filesystem path, or empty path when unavailable.
     */
    std::filesystem::path resolveVictoriosRoot(const CompileOptions& options)
    {
        auto isValidRoot = [](const std::filesystem::path& p) {
            std::error_code ec;
            return !p.empty() && std::filesystem::is_directory(p / "libc" / "include", ec);
        };
        if (!options.victoriosRoot.empty()) {
            return std::filesystem::path(options.victoriosRoot);
        }
        if (!options.sysroot.empty() && isValidRoot(std::filesystem::path(options.sysroot))) {
            return std::filesystem::path(options.sysroot);
        }
        if (const char* envRoot = std::getenv("VICTORIOS_ROOT"); envRoot != nullptr && *envRoot != '\0') {
            return std::filesystem::path(envRoot);
        }
        if (const char* envSysroot = std::getenv("VICTORIOS_SYSROOT"); envSysroot != nullptr && *envSysroot != '\0') {
            return std::filesystem::path(envSysroot);
        }
        const std::filesystem::path cwdCandidate = std::filesystem::current_path() / ".." / "victorios";
        if (isValidRoot(cwdCandidate)) {
            return std::filesystem::weakly_canonical(cwdCandidate);
        }
#ifdef COMPILER_SOURCE_DIR
        const std::filesystem::path srcCandidate = std::filesystem::path(COMPILER_SOURCE_DIR) / ".." / "victorios";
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
     * @brief Locate the prebuilt C++23 ABI runtime object cc23_cxxabi.o.
     * @param options Compilation options with optional runtimeObjPath.
     * @return Path to cc23_cxxabi.o when present, otherwise empty.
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
        const std::filesystem::path localObj = std::filesystem::current_path() / "cc23_cxxabi.o";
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
        // [System V AMD64 ABI] Treat COMDAT .text functions as locally defined for static executables.
        for (const EncodedComdatSection& cs : encoded.comdatSections) {
            if (cs.section == X64Section::Text && !cs.bytes.empty()) {
                defined.insert(cs.groupSymbol);
            }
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
        for (const EncodedComdatSection& cs : encoded.comdatSections) {
            if (cs.section != X64Section::Text || cs.bytes.empty()) {
                continue;
            }
            for (const X64Relocation& rel : cs.textRelocations) {
                if (!defined.contains(rel.symbolName)) {
                    return true;
                }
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

    /**
     * @brief Discover hosted Linux C and POSIX sysroot include directories.
     * @param options Active compile options containing optional sysroot path.
     * @return Ordered list of existing C/POSIX header directories excluding host C++ headers.
     */
    std::vector<std::filesystem::path> resolveHostPosixIncludeDirs(const CompileOptions& options)
    {
        // [ISO/IEC 14882:2024 §4.1] Permit only C/POSIX sysroot headers strictly after sovereign stdlib.
        std::vector<std::filesystem::path> dirs;
        std::error_code ec;
        auto pushIfDir = [&](const std::filesystem::path& p) {
            if (std::filesystem::is_directory(p, ec)) {
                dirs.push_back(p);
            }
        };

        if (!options.sysroot.empty()) {
            const std::filesystem::path root(options.sysroot);
            pushIfDir(root / "usr" / "include" / "x86_64-linux-gnu");
            pushIfDir(root / "usr" / "include");
            pushIfDir(root / "include");
            return dirs;
        }

        pushIfDir("/usr/include/x86_64-linux-gnu");
        pushIfDir("/usr/include");

        auto findLatestBuiltinInclude = [&](const std::filesystem::path& base) -> std::filesystem::path {
            std::filesystem::path best;
            std::string bestName;
            if (!std::filesystem::is_directory(base, ec)) {
                return best;
            }
            for (const auto& entry : std::filesystem::directory_iterator(base, ec)) {
                if (!entry.is_directory(ec)) {
                    continue;
                }
                const std::filesystem::path incDir = entry.path() / "include";
                if (!std::filesystem::is_directory(incDir, ec)) {
                    continue;
                }
                const std::string verName = entry.path().filename().string();
                if (best.empty() || verName > bestName) {
                    best = incDir;
                    bestName = verName;
                }
            }
            return best;
        };

        const std::filesystem::path clangBuiltin = findLatestBuiltinInclude("/usr/lib/clang");
        if (!clangBuiltin.empty()) {
            dirs.push_back(clangBuiltin);
        } else {
            const std::filesystem::path gccBuiltin = findLatestBuiltinInclude("/usr/lib/gcc/x86_64-linux-gnu");
            if (!gccBuiltin.empty()) {
                dirs.push_back(gccBuiltin);
            }
        }
        return dirs;
    }

    /**
     * @brief Fill missing origin file paths on recorded diagnostics.
     * @param diagnostics Output diagnostic list to normalize.
     * @param sourceManager Source manager storing virtual and physical file records.
     * @param fallbackPath Default input path when no fileId matches.
     */
    void populateDiagnosticFilePaths(
        std::vector<Diagnostic>& diagnostics,
        const SourceManager& sourceManager,
        const std::string& fallbackPath)
    {
        for (Diagnostic& diag : diagnostics) {
            if (diag.filePath.empty()) {
                const std::string_view resolved = sourceManager.filePath(diag.location.fileId);
                diag.filePath = resolved.empty() ? fallbackPath : std::string(resolved);
            }
        }
    }

} // namespace

std::string ModuleInterface::serialize() const
{
    // [ISO/IEC 14882:2024 §10] Binary Module Interface (BMI1) deterministic wire encoding.
    std::string out;
    auto writeU8 = [&](uint8_t v) {
        out.push_back(static_cast<char>(v));
    };
    auto writeU32 = [&](uint32_t v) {
        for (int shift = 0; shift < 32; shift += 8) {
            out.push_back(static_cast<char>((v >> shift) & 0xFFu));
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
    const uint8_t flags = static_cast<uint8_t>(
        (isInterface ? 1u : 0u)
        | (isPartition ? 2u : 0u)
        | (isHeaderUnit ? 4u : 0u));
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
        writeU8(rec.isExported ? 1u : 0u);
    }
    writeStrVec(privateSymbols);
    writeStr(exportedSource);
    return out;
}

bool ModuleInterface::deserialize(std::string_view raw, ModuleInterface& out)
{
    out = ModuleInterface { };
    if (raw.size() < 9u || raw.substr(0, 4) != "BMI1") {
        return false;
    }
    size_t pos = 4u;
    auto readU8 = [&](uint8_t& v) -> bool {
        if (pos >= raw.size()) {
            return false;
        }
        v = static_cast<uint8_t>(raw[pos++]);
        return true;
    };
    auto readU32 = [&](uint32_t& v) -> bool {
        if (pos + 4u > raw.size()) {
            return false;
        }
        v = static_cast<uint32_t>(static_cast<uint8_t>(raw[pos]))
            | (static_cast<uint32_t>(static_cast<uint8_t>(raw[pos + 1u])) << 8u)
            | (static_cast<uint32_t>(static_cast<uint8_t>(raw[pos + 2u])) << 16u)
            | (static_cast<uint32_t>(static_cast<uint8_t>(raw[pos + 3u])) << 24u);
        pos += 4u;
        return true;
    };
    auto readStr = [&](std::string& s) -> bool {
        uint32_t len = 0;
        if (!readU32(len) || pos + len > raw.size()) {
            return false;
        }
        s.assign(raw.data() + pos, len);
        pos += len;
        return true;
    };
    auto readStrVec = [&](std::vector<std::string>& vec) -> bool {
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
    };

    if (!readU32(out.formatVersion) || out.formatVersion != 1u) {
        return false;
    }
    uint8_t flags = 0;
    if (!readU8(flags)) {
        return false;
    }
    out.isInterface = (flags & 1u) != 0u;
    out.isPartition = (flags & 2u) != 0u;
    out.isHeaderUnit = (flags & 4u) != 0u;
    if (!readStr(out.moduleName) || !readStr(out.partitionName)
        || !readStrVec(out.exportedImports) || !readStrVec(out.directImports)) {
        return false;
    }
    uint32_t symCount = 0;
    if (!readU32(symCount)) {
        return false;
    }
    out.symbols.reserve(std::min<uint32_t>(symCount, 4096u));
    for (uint32_t i = 0; i < symCount; ++i) {
        ModuleSymbolRecord rec;
        uint8_t kindByte = 0;
        uint8_t expByte = 0;
        if (!readStr(rec.name) || !readStr(rec.mangledName) || !readU8(kindByte) || !readU8(expByte)) {
            return false;
        }
        rec.kind = static_cast<ModuleSymbolKind>(kindByte);
        rec.isExported = (expByte != 0u);
        out.symbols.push_back(std::move(rec));
    }
    if (!readStrVec(out.privateSymbols) || !readStr(out.exportedSource)) {
        return false;
    }
    return !out.moduleName.empty();
}

CompileResult CompilerDriver::compileSource(std::string source, const CompileOptions& options)
{
    CompileResult result;

    TargetInfo target = TargetInfo::forVictoriosUserspace();
    if (options.mode == TargetMode::FreestandingKernel) {
        target = TargetInfo::forVictoriosKernel();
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
    target.isPic = options.isPic || (options.outputKind == ELFOutputKind::SharedLibrary);
    target.functionSections = options.functionSections;

    const std::filesystem::path victoriosRoot = resolveVictoriosRoot(options);

    SourceManager sourceManager;
    DiagnosticsEngine diagnostics;
    diagnostics.setSourceManager(&sourceManager);
    diagnostics.setWarningsAsErrors(options.warningsAsErrors);

    // Stage 0: Translation phase 4 preprocessing.
    Preprocessor preprocessor(diagnostics, target.isFreestanding, &sourceManager);
    // [ISO/IEC 14882:2024 §15.11] Synchronize exception and RTTI feature-test macros with target flags.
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
    for (const std::string& dir : options.includeDirs) {
        preprocessor.addIncludeDir(dir);
    }
    for (const std::string& dir : options.systemIncludeDirs) {
        preprocessor.addSystemIncludeDir(dir);
    }
    if (!options.noStdLibInc) {
        std::vector<std::filesystem::path> addedSystemDirs;
        auto isInSystemIncludeDirs = [&](const std::filesystem::path& dir) {
            std::error_code ec;
            const std::filesystem::path norm = std::filesystem::weakly_canonical(dir, ec);
            for (const std::string& d : options.systemIncludeDirs) {
                const std::filesystem::path ep = std::filesystem::weakly_canonical(std::filesystem::path(d), ec);
                if ((!norm.empty() && ep == norm) || (d == dir.string())) {
                    return true;
                }
            }
            return false;
        };
        auto addSysDirUnique = [&](const std::filesystem::path& candidate, bool allowIfInUserInclude) {
            if (candidate.empty()) {
                return;
            }
            if (allowIfInUserInclude ? isInSystemIncludeDirs(candidate) : hasIncludeDir(options, candidate)) {
                return;
            }
            std::error_code ec;
            const std::filesystem::path norm = std::filesystem::weakly_canonical(candidate, ec);
            for (const std::filesystem::path& existing : addedSystemDirs) {
                const std::filesystem::path exNorm = std::filesystem::weakly_canonical(existing, ec);
                if ((!norm.empty() && exNorm == norm) || existing == candidate) {
                    return;
                }
            }
            preprocessor.addSystemIncludeDir(candidate.string());
            addedSystemDirs.push_back(candidate);
        };

        // Keep sovereign stdlib/ strictly ahead of any C/POSIX sysroot directories,
        // even when callers pass stdlib/ via -I instead of -isystem.
        const std::filesystem::path stdlibPath = resolveStdlibDir(options);
        if (!stdlibPath.empty()) {
            addSysDirUnique(stdlibPath, true);
        }
        if (!target.isFreestanding) {
            if (target.triple == "x86_64-unknown-victorios" && !victoriosRoot.empty()) {
                const std::filesystem::path libcInc = victoriosRoot / "libc" / "include";
                std::error_code ec;
                if (std::filesystem::is_directory(libcInc, ec)) {
                    addSysDirUnique(libcInc, false);
                }
            } else if (target.triple.find("linux") != std::string::npos) {
                for (const std::filesystem::path& sysDir : resolveHostPosixIncludeDirs(options)) {
                    addSysDirUnique(sysDir, false);
                }
            }
        }
    }
    for (const auto& [name, val] : options.defines) {
        preprocessor.defineMacro(name, val);
    }
    std::string preprocessed = preprocessor.preprocess(options.inputPath, source);
    if (diagnostics.hasErrors()) {
        result.diagnostics = diagnostics.diagnostics();
        populateDiagnosticFilePaths(result.diagnostics, sourceManager, options.inputPath);
        return result;
    }

    // Extract C++23 module imports in caller source before injecting BMI code.
    std::unordered_set<std::string> privateImportedSymbols;
    std::unordered_set<std::string> importedExportedSymbols;
    std::string declaredMod;
    bool declaredIsInterface = false;
    std::string combinedSource = preprocessed;
    uint32_t prefixLines = 0u;
    {
        std::vector<std::string> directImports;
        const std::string cleanedCaller = stripModuleSyntaxForImport(
            preprocessed, directImports, false, &declaredMod, &declaredIsInterface);

        if (!directImports.empty()) {
            // Tokenize caller alone first so ModulePrivateAccess checks only caller tokens.
            SourceManager callerSm;
            const uint32_t callerFileId = callerSm.addFile(options.inputPath, preprocessed);
            preprocessor.populateLineMap(callerSm, callerFileId, 0u);
            Lexer callerLexer(callerSm, diagnostics, callerFileId);
            const std::vector<Token> callerTokens = callerLexer.tokenize();
            if (diagnostics.hasErrors()) {
                result.diagnostics = diagnostics.diagnostics();
                populateDiagnosticFilePaths(result.diagnostics, callerSm, options.inputPath);
                return result;
            }

            std::unordered_set<std::string> visitedModules;
            std::ostringstream injected;
            auto loadRecursive = [&](auto& self, const std::string& modName, bool isImplOwner) -> bool {
                if (visitedModules.contains(modName)) {
                    return true;
                }
                visitedModules.insert(modName);
                ModuleInterface bmi;
                if (!resolveModuleInterface(modName, options, bmi)) {
                    const std::string diagName = (modName.rfind("__hdr__:", 0) == 0) ? modName.substr(8u) : modName;
                    diagnostics.emitError(DiagnosticId::ModuleNotFound, SourceLocation { 1, 1, 0 }, diagName);
                    return false;
                }
                if (!isImplOwner) {
                    for (const std::string& priv : bmi.privateSymbols) {
                        privateImportedSymbols.insert(priv);
                    }
                }
                for (const ModuleSymbolRecord& rec : bmi.symbols) {
                    if (rec.isExported) {
                        importedExportedSymbols.insert(rec.name);
                    }
                }
                for (const std::string& expImp : bmi.exportedImports) {
                    if (!self(self, expImp, false)) {
                        return false;
                    }
                }
                std::vector<std::string> nestedImports;
                const std::string modBody = (modName == "std" || modName == "std.compat")
                    ? bmi.exportedSource
                    : stripModuleSyntaxForImport(bmi.exportedSource, nestedImports);
                for (const std::string& nested : nestedImports) {
                    if (!self(self, nested, false)) {
                        return false;
                    }
                }
                injected << modBody << "\n";
                return true;
            };

            for (const std::string& modName : directImports) {
                const bool isImplOwner = (!declaredIsInterface && !declaredMod.empty() && modName == declaredMod);
                if (!loadRecursive(loadRecursive, modName, isImplOwner)) {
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

            const std::string injectedPrefix = injected.str();
            for (char ch : injectedPrefix) {
                if (ch == '\n') {
                    ++prefixLines;
                }
            }
            injected << cleanedCaller;
            combinedSource = injected.str();
        }
    }

    const uint32_t fileId = sourceManager.addFile(options.inputPath, std::move(combinedSource));
    preprocessor.populateLineMap(sourceManager, fileId, prefixLines);

    // Stage 1: Lexical analysis (Phases 1-3).
    Lexer lexer(sourceManager, diagnostics, fileId);
    const std::vector<Token> tokens = lexer.tokenize();
    if (diagnostics.hasErrors()) {
        result.diagnostics = diagnostics.diagnostics();
        populateDiagnosticFilePaths(result.diagnostics, sourceManager, options.inputPath);
        return result;
    }

    // Stage 2: Parsing + mandatory ASTVerifier.
    ASTContext astContext;
    Parser parser(tokens, astContext, diagnostics);
    TranslationUnit* tu = parser.parseTranslationUnit();
    if (tu == nullptr || diagnostics.hasErrors() || !ASTVerifier::verify(tu, diagnostics)) {
        result.diagnostics = diagnostics.diagnostics();
        populateDiagnosticFilePaths(result.diagnostics, sourceManager, options.inputPath);
        return result;
    }
    tu->sourceFilePath = options.inputPath;

    // Stage 3: Semantic analysis.
    Sema sema(target, diagnostics);
    if (!sema.analyze(tu) || diagnostics.hasErrors()) {
        result.diagnostics = diagnostics.diagnostics();
        populateDiagnosticFilePaths(result.diagnostics, sourceManager, options.inputPath);
        return result;
    }

    // Build Binary Module Interface (BMI1) when defining a module interface or requesting BMI output.
    const bool isModInterface = (tu->moduleDecl != nullptr && tu->moduleDecl->isInterface) || declaredIsInterface;
    const std::string modNameForBmi = (tu->moduleDecl != nullptr && !tu->moduleDecl->moduleName.empty())
        ? tu->moduleDecl->moduleName
        : declaredMod;
    if (isModInterface && !modNameForBmi.empty()) {
        ModuleInterface bmi;
        bmi.moduleName = modNameForBmi;
        if (tu->moduleDecl != nullptr) {
            bmi.partitionName = tu->moduleDecl->partitionName;
            bmi.isPartition = tu->moduleDecl->isPartition;
        } else {
            const size_t colonPos = modNameForBmi.find(':');
            bmi.isPartition = (colonPos != std::string::npos);
            if (bmi.isPartition) {
                bmi.partitionName = modNameForBmi.substr(colonPos + 1u);
            }
        }
        bmi.isInterface = true;
        for (const ImportDecl* imp : tu->imports) {
            if (imp == nullptr) {
                continue;
            }
            if (imp->isExported) {
                bmi.exportedImports.push_back(imp->moduleName);
            } else {
                bmi.directImports.push_back(imp->moduleName);
            }
        }
        std::unordered_set<std::string> isolatedNames;
        const ABIInfo modAbi(target);
        for (const FunctionDecl* fn : tu->functions) {
            const std::string mangled = modAbi.mangleItaniumSymbol(*fn);
            const bool effExported = fn->isExported || importedExportedSymbols.contains(fn->name);
            bmi.symbols.push_back(ModuleSymbolRecord {
                fn->name, mangled, ModuleSymbolKind::Function, effExported });
            if (!effExported) {
                bmi.privateSymbols.push_back(fn->name);
                if (fn->linkage != LinkageKind::ExternC && fn->name != "main") {
                    isolatedNames.insert(fn->name);
                }
            }
        }
        for (const StructDecl* sd : tu->structs) {
            if (!sd->isTemplateInstantiation) {
                const bool effExported = sd->isExported || importedExportedSymbols.contains(sd->name);
                bmi.symbols.push_back(ModuleSymbolRecord {
                    sd->name, sd->qualifiedName, ModuleSymbolKind::Struct, effExported });
                if (!effExported) {
                    bmi.privateSymbols.push_back(sd->name);
                }
            }
        }
        for (const GlobalVarDecl* gv : tu->globals) {
            const bool effExported = gv->isExported || importedExportedSymbols.contains(gv->name);
            bmi.symbols.push_back(ModuleSymbolRecord {
                gv->name, gv->name, ModuleSymbolKind::Global, effExported });
            if (!effExported) {
                bmi.privateSymbols.push_back(gv->name);
                isolatedNames.insert(gv->name);
            }
        }
        for (const EnumDecl* ed : tu->enums) {
            bmi.symbols.push_back(ModuleSymbolRecord {
                ed->name, ed->qualifiedName, ModuleSymbolKind::Enum, false });
            bmi.privateSymbols.push_back(ed->name);
        }
        std::vector<std::string> dummyImports;
        std::vector<std::string> rawExportedImports;
        const std::string strippedForBmi = stripModuleSyntaxForImport(
            preprocessed, dummyImports, true, nullptr, nullptr, &rawExportedImports);
        for (const std::string& expImp : rawExportedImports) {
            if (std::find(bmi.exportedImports.begin(), bmi.exportedImports.end(), expImp) == bmi.exportedImports.end()) {
                bmi.exportedImports.push_back(expImp);
            }
        }
        for (const std::string& impName : dummyImports) {
            if (std::find(bmi.exportedImports.begin(), bmi.exportedImports.end(), impName) == bmi.exportedImports.end()
                && std::find(bmi.directImports.begin(), bmi.directImports.end(), impName) == bmi.directImports.end()) {
                bmi.directImports.push_back(impName);
            }
        }
        bmi.exportedSource = isolateModuleSymbols(strippedForBmi, bmi.moduleName, isolatedNames);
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
    encoded.emitDebugInfo = options.emitDebugInfo;
    encoded.sourceFileName = options.inputPath;

    // Stage 8: ELF64 emission + hosted linking + mandatory ELFValidator.
    encoded.emitEhInitStub = !target.isFreestanding && !target.noExceptions;
    std::vector<uint8_t> elfBytes;
    if (options.outputKind == ELFOutputKind::RelocatableObject) {
        elfBytes = ELF64Writer::writeObject(encoded);
    } else if (options.outputKind == ELFOutputKind::SharedLibrary) {
        const std::vector<uint8_t> objBytes = ELF64Writer::writeObject(encoded);
        if (!objBytes.empty()) {
            std::error_code ec;
            const auto tmpBase = std::filesystem::temp_directory_path()
                / ("cc23_so_" + std::to_string(::getpid()));
            const auto tmpObj = tmpBase.string() + ".o";
            const auto tmpOut = tmpBase.string() + ".so";
            if (ELF64Writer::writeToFile(tmpObj, objBytes, false)) {
                std::vector<std::string> linkArgs;
                if (target.triple == "x86_64-unknown-victorios") {
                    linkArgs.push_back(options.linkerPath.empty() ? "ld.lld" : options.linkerPath);
                    linkArgs.push_back("-shared");
                    linkArgs.push_back("-z");
                    linkArgs.push_back("max-page-size=0x1000");
                    linkArgs.push_back("-o");
                    linkArgs.push_back(tmpOut);
                    linkArgs.push_back(tmpObj);
                    for (const std::string& extra : options.extraObjectPaths) {
                        linkArgs.push_back(extra);
                    }
                } else {
                    linkArgs.push_back("/usr/bin/cc");
                    linkArgs.push_back("-shared");
                    linkArgs.push_back("-Wl,--build-id=none");
                    linkArgs.push_back(tmpObj);
                    for (const std::string& extra : options.extraObjectPaths) {
                        linkArgs.push_back(extra);
                    }
                    linkArgs.push_back("-o");
                    linkArgs.push_back(tmpOut);
                }
                if (runLinkerCommand(linkArgs)) {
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
    } else {
        const bool needExtLink = hasUnresolvedExternals(encoded)
            || !options.extraObjectPaths.empty()
            || (target.triple == "x86_64-unknown-linux-gnu"
                && (!encoded.comdatSections.empty() || !encoded.initArrayRelocations.empty()
                    || !encoded.tdataBytes.empty() || encoded.tbssSizeBytes > 0u || target.isPic));
        std::error_code ec;
        const std::filesystem::path libcBuildDir = victoriosRoot.empty() ? std::filesystem::path() : (victoriosRoot / "build" / "libc");
        const bool hasVictoriosLibc = (target.triple == "x86_64-unknown-victorios")
            && !victoriosRoot.empty()
            && std::filesystem::is_regular_file(libcBuildDir / "libc.a", ec)
            && std::filesystem::is_regular_file(libcBuildDir / "libm.a", ec)
            && std::filesystem::is_regular_file(libcBuildDir / "crti.o", ec)
            && std::filesystem::is_regular_file(libcBuildDir / "crt0.o", ec)
            && std::filesystem::is_regular_file(libcBuildDir / "crtn.o", ec);

        if (!needExtLink && options.victoriosRoot.empty()) {
            elfBytes = ELF64Writer::writeExecutable(encoded, "main");
        } else {
            const std::vector<uint8_t> objBytes = ELF64Writer::writeObject(encoded);
            if (!objBytes.empty()) {
                const auto tmpBase = std::filesystem::temp_directory_path()
                    / ("cc23_link_" + std::to_string(::getpid()));
                const auto tmpObj = tmpBase.string() + ".o";
                const auto tmpOut = tmpBase.string() + ".out";
                if (ELF64Writer::writeToFile(tmpObj, objBytes, false)) {
                    const std::filesystem::path rtObj = resolveRuntimeObj(options);
                    std::vector<std::string> linkArgs;
                    bool canLink = false;
                    if (target.triple == "x86_64-unknown-victorios" && hasVictoriosLibc) {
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
                    } else if (target.triple != "x86_64-unknown-victorios") {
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
    populateDiagnosticFilePaths(result.diagnostics, sourceManager, options.inputPath);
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

    const bool executable = (options.outputKind == ELFOutputKind::StaticExecutable
        || options.outputKind == ELFOutputKind::SharedLibrary);
    if (!ELF64Writer::writeToFile(options.outputPath, result.elfBytes, executable)) {
        DiagnosticsEngine diag;
        diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Cannot write output ELF64 file");
        result.success = false;
        result.diagnostics = diag.diagnostics();
    }
    return result;
}

} // namespace compiler
