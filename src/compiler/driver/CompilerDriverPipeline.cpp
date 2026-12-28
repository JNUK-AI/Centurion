/**
 * @file CompilerDriverPipeline.cpp
 * @brief Middle-end/backend lowering and ELF64 linking helpers for CompilerDriver.
 */
#include "CompilerDriverInternal.hpp"

#include "compiler/hir/ABIInfo.hpp"
#include "compiler/hir/HIR.hpp"
#include "compiler/hir/HIRVerifier.hpp"
#include "compiler/ssa/SSA.hpp"
#include "compiler/ssa/SSAOptimizer.hpp"
#include "compiler/ssa/SSAVerifier.hpp"
#include "compiler/x64/MIRVerifier.hpp"
#include "compiler/x64/X64Encoder.hpp"
#include "compiler/x64/X64Machine.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sys/wait.h>
#include <unistd.h>
#include <unordered_set>

/// @cond INTERNAL
namespace compiler::driver {

namespace {

/**
 * @brief Locate the prebuilt C++23 ABI runtime object ccc_cxxabi.o.
 * @param options Compilation options with optional runtimeObjPath.
 * @return Path to ccc_cxxabi.o when present, otherwise empty.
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
    const std::filesystem::path localObj = std::filesystem::current_path() / "ccc_cxxabi.o";
    if (std::filesystem::is_regular_file(localObj, ec)) {
        return localObj;
    }
    return {};
}

/**
 * @brief Check whether encoded machine code references undefined external symbols.
 * @param encoded Encoded x86-64 module.
 * @return Set of symbol names defined within encoded.
 */
std::unordered_set<std::string> collectDefinedSymbols(const compiler::x64::EncodedModule& encoded)
{
    std::unordered_set<std::string> defined;
    defined.reserve(encoded.symbolOffsets.size() + encoded.globals.size());
    for (const auto& [sym, off] : encoded.symbolOffsets) {
        (void)off;
        defined.insert(sym);
    }
    for (const compiler::x64::EncodedGlobal& g : encoded.globals) {
        defined.insert(g.symbolName);
    }
    for (const compiler::x64::EncodedComdatSection& cs : encoded.comdatSections) {
        if ((cs.section == compiler::x64::X64Section::Text) && !cs.bytes.empty()) {
            defined.insert(cs.groupSymbol);
        }
    }
    return defined;
}

bool hasComdatUnresolved(const compiler::x64::EncodedModule& encoded, const std::unordered_set<std::string>& defined)
{
    for (const compiler::x64::EncodedComdatSection& cs : encoded.comdatSections) {
        if ((cs.section != compiler::x64::X64Section::Text) || cs.bytes.empty()) {
            continue;
        }
        for (const compiler::x64::X64Relocation& rel : cs.textRelocations) {
            if (!defined.contains(rel.symbolName)) {
                return true;
            }
        }
    }
    return false;
}

bool hasUnresolvedExternals(const compiler::x64::EncodedModule& encoded)
{
    const std::unordered_set<std::string> defined = collectDefinedSymbols(encoded);
    for (const compiler::x64::X64Relocation& rel : encoded.relocations) {
        if (!defined.contains(rel.symbolName)) {
            return true;
        }
    }
    for (const compiler::x64::X64DataRelocEntry& rel : encoded.rodataRelocations) {
        if (!defined.contains(rel.symbolName)) {
            return true;
        }
    }
    return hasComdatUnresolved(encoded, defined);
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
    std::vector<std::string> mutableArgs = args;
    std::vector<char*> argv;
    argv.reserve(mutableArgs.size() + 1u);
    for (std::string& s : mutableArgs) {
        argv.push_back(s.data());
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

std::vector<uint8_t> readBinaryFile(const std::string& path)
{
    std::vector<uint8_t> bytes;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        return bytes;
    }
    const std::streamsize sz = in.tellg();
    if (sz <= 0) {
        return bytes;
    }
    in.seekg(0, std::ios::beg);
    bytes.resize(static_cast<size_t>(sz));
    in.read(static_cast<char*>(static_cast<void*>(bytes.data())), sz);
    return bytes;
}

std::vector<uint8_t> linkSharedLibrary(const compiler::x64::EncodedModule& encoded,
    const compiler::target::TargetInfo& target, const CompileOptions& options)
{
    const std::vector<uint8_t> objBytes = compiler::x64::ELF64Writer::writeObject(encoded);
    if (objBytes.empty()) {
        return {};
    }
    const std::filesystem::path tmpBase
        = std::filesystem::temp_directory_path() / ("ccc_so_" + std::to_string(::getpid()));
    const std::string tmpObj = tmpBase.string() + ".o";
    const std::string tmpOut = tmpBase.string() + ".so";
    if (!compiler::x64::ELF64Writer::writeToFile(tmpObj, objBytes, false)) {
        return {};
    }
    std::vector<std::string> linkArgs;
    if (target.triple == "x86_64-unknown-victorios") {
        linkArgs = { options.linkerPath.empty() ? "ld.lld" : options.linkerPath, "-shared", "-z",
            "max-page-size=0x1000", "-o", tmpOut, tmpObj };
        linkArgs.insert(linkArgs.end(), options.extraObjectPaths.begin(), options.extraObjectPaths.end());
    } else {
        linkArgs = { "/usr/bin/cc", "-shared", "-Wl,--build-id=none", tmpObj };
        linkArgs.insert(linkArgs.end(), options.extraObjectPaths.begin(), options.extraObjectPaths.end());
        linkArgs.push_back("-o");
        linkArgs.push_back(tmpOut);
    }
    std::vector<uint8_t> out = runLinkerCommand(linkArgs) ? readBinaryFile(tmpOut) : std::vector<uint8_t> {};
    std::error_code ec;
    std::filesystem::remove(tmpObj, ec);
    std::filesystem::remove(tmpOut, ec);
    return out;
}

struct LinkRequest {
    const CompileOptions& options;
    const compiler::target::TargetInfo& target;
    const std::filesystem::path& victoriosRoot;
    std::string tmpObj;
    std::string tmpOut;
};

bool hasVictoriosSysrootFiles(const std::filesystem::path& libcDir)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(libcDir / "libc.a", ec)
        && std::filesystem::is_regular_file(libcDir / "libm.a", ec)
        && std::filesystem::is_regular_file(libcDir / "crti.o", ec)
        && std::filesystem::is_regular_file(libcDir / "crt0.o", ec)
        && std::filesystem::is_regular_file(libcDir / "crtn.o", ec);
}

bool buildExecutableLinkArgs(const LinkRequest& req, std::vector<std::string>& linkArgs)
{
    const std::filesystem::path libcDir
        = req.victoriosRoot.empty() ? std::filesystem::path() : (req.victoriosRoot / "build" / "libc");
    const std::filesystem::path rtObj = resolveRuntimeObj(req.options);
    if ((req.target.triple == "x86_64-unknown-victorios") && !req.victoriosRoot.empty()
        && hasVictoriosSysrootFiles(libcDir)) {
        linkArgs = { req.options.linkerPath.empty() ? "ld.lld" : req.options.linkerPath, "-z", "max-page-size=0x1000",
            "-z", "separate-code", "-z", "norelro", "--gc-sections", "-o", req.tmpOut, (libcDir / "crti.o").string(),
            (libcDir / "crt0.o").string(), req.tmpObj };
        for (const std::string& extraObj : req.options.extraObjectPaths) {
            linkArgs.push_back(extraObj);
        }
        if (!rtObj.empty()) {
            linkArgs.push_back(rtObj.string());
        }
        linkArgs.push_back("--start-group");
        linkArgs.push_back((libcDir / "libc.a").string());
        linkArgs.push_back((libcDir / "libm.a").string());
        linkArgs.push_back("--end-group");
        linkArgs.push_back((libcDir / "crtn.o").string());
        return true;
    }
    if (req.target.triple == "x86_64-unknown-victorios") {
        return false;
    }
    linkArgs = { "/usr/bin/cc", "-no-pie", "-Wl,--gc-sections", "-Wl,--build-id=none", req.tmpObj };
    linkArgs.insert(linkArgs.end(), req.options.extraObjectPaths.begin(), req.options.extraObjectPaths.end());
    if (!rtObj.empty()) {
        linkArgs.push_back(rtObj.string());
    }
    linkArgs.push_back("-lm");
    linkArgs.push_back("-o");
    linkArgs.push_back(req.tmpOut);
    return true;
}

bool needsExternalLink(
    const compiler::x64::EncodedModule& encoded, const compiler::target::TargetInfo& target, const CompileOptions& opts)
{
    if (hasUnresolvedExternals(encoded) || !opts.extraObjectPaths.empty()) {
        return true;
    }
    if (target.triple != "x86_64-unknown-linux-gnu") {
        return false;
    }
    return !encoded.comdatSections.empty() || !encoded.initArrayRelocations.empty() || !encoded.tdataBytes.empty()
        || (encoded.tbssSizeBytes > 0u) || target.isPic;
}

std::vector<uint8_t> linkExecutable(const compiler::x64::EncodedModule& encoded,
    const compiler::target::TargetInfo& target, const CompileOptions& options,
    const std::filesystem::path& victoriosRoot)
{
    // @satisfies REQ-CPP23-4.1-08-L01
    if (!needsExternalLink(encoded, target, options) && options.victoriosRoot.empty()) {
        const bool isVictorios = (target.triple == "x86_64-unknown-victorios");
        return compiler::x64::ELF64Writer::writeExecutable(encoded, "main", isVictorios);
    }
    const std::vector<uint8_t> objBytes = compiler::x64::ELF64Writer::writeObject(encoded);
    if (objBytes.empty()) {
        return {};
    }
    const std::filesystem::path tmpBase
        = std::filesystem::temp_directory_path() / ("ccc_link_" + std::to_string(::getpid()));
    const LinkRequest req { options, target, victoriosRoot, tmpBase.string() + ".o", tmpBase.string() + ".out" };
    if (!compiler::x64::ELF64Writer::writeToFile(req.tmpObj, objBytes, false)) {
        return {};
    }
    std::vector<std::string> linkArgs;
    const bool canLink = buildExecutableLinkArgs(req, linkArgs);
    std::vector<uint8_t> out
        = (canLink && runLinkerCommand(linkArgs)) ? readBinaryFile(req.tmpOut) : std::vector<uint8_t> {};
    std::error_code ec;
    std::filesystem::remove(req.tmpObj, ec);
    std::filesystem::remove(req.tmpOut, ec);
    return out;
}

} // namespace

std::vector<uint8_t> emitAndLinkElf(compiler::x64::EncodedModule& encoded, const compiler::target::TargetInfo& target,
    const CompileOptions& options, const std::filesystem::path& victoriosRoot)
{
    encoded.emitDebugInfo  = options.emitDebugInfo;
    encoded.sourceFileName = options.inputPath;
    encoded.emitEhInitStub = !target.isFreestanding && !target.noExceptions;
    if (options.outputKind == compiler::x64::ELFOutputKind::RelocatableObject) {
        return compiler::x64::ELF64Writer::writeObject(encoded);
    }
    if (options.outputKind == compiler::x64::ELFOutputKind::SharedLibrary) {
        return linkSharedLibrary(encoded, target, options);
    }
    return linkExecutable(encoded, target, options, victoriosRoot);
}

/**
 * @brief Lower a verified AST through HIR, SSA, and x86-64 MIR stages into encoded machine bytes.
 * @param tu Verified translation unit AST.
 * @param target Target ABI and kernel or userspace constraints.
 * @param options Driver optimisation and codegen options.
 * @param diagnostics Diagnostic sink.
 * @param encoded Output encoded x86-64 module.
 * @return True when lowering, IR verification, and machine encoding succeed without errors.
 * @satisfies REQ-CPP23-4.1-05-L01
 * @satisfies REQ-CPP23-4.1-06-L01
 * @satisfies REQ-CPP23-4.1-07-L01
 */
bool lowerMiddleAndBackend(const compiler::parse::TranslationUnit& tu, const compiler::target::TargetInfo& target,
    const CompileOptions& options, compiler::diag::DiagnosticsEngine& diagnostics,
    compiler::x64::EncodedModule& encoded)
{
    const compiler::hir::ABIInfo abi(target);
    const compiler::hir::HIRModule hir = compiler::hir::HIRLowerer::lower(tu, abi);
    if (!compiler::hir::HIRVerifier::verify(hir, diagnostics)) {
        return false;
    }
    compiler::ssa::SSAModule ssa = compiler::ssa::SSABuilder::build(hir);
    if (!compiler::ssa::SSAVerifier::verify(ssa, diagnostics)) {
        return false;
    }
    if (options.optLevel != compiler::target::OptLevel::O0) {
        compiler::ssa::SSAOptimizer::optimize(ssa, options.optLevel);
        if (!compiler::ssa::SSAVerifier::verify(ssa, diagnostics)) {
            return false;
        }
    }
    const compiler::x64::X64Machine machine(target);
    compiler::x64::X64Module mir = machine.lower(ssa);
    if (options.optLevel != compiler::target::OptLevel::O0) {
        compiler::x64::X64Machine::optimizeMIR(mir, options.optLevel);
    }
    if (!compiler::x64::MIRVerifier::verify(mir, target, diagnostics)) {
        return false;
    }
    encoded = compiler::x64::X64Encoder::encode(mir, diagnostics);
    return !diagnostics.hasErrors();
}

} // namespace compiler::driver
/// @endcond
