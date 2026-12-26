/**
 * @file main.cpp
 * @brief Command-line interface for the Centurion C++23 x86-64 compiler.
 */
#include "compiler/driver/CompilerDriver.hpp"

#include <iostream>
#include <string>
#include <string_view>

namespace {

bool applySimpleFlag(std::string_view arg, compiler::driver::CompileOptions& options)
{
    if ((arg == "--mode=kernel") || (arg == "--mode=freestanding") || (arg == "-ffreestanding")) {
        options.mode = compiler::target::TargetMode::FreestandingKernel;
        return true;
    }
    if ((arg == "--mode=hosted") || (arg == "-fhosted")) {
        options.mode = compiler::target::TargetMode::HostedUserspace;
        return true;
    }
    if ((arg == "--emit-obj") || (arg == "-c")) {
        options.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        return true;
    }
    if (arg == "--emit-exe") {
        options.outputKind = compiler::x64::ELFOutputKind::StaticExecutable;
        return true;
    }
    if ((arg == "-shared") || (arg == "--emit-so")) {
        options.outputKind = compiler::x64::ELFOutputKind::SharedLibrary;
        options.isPic      = true;
        return true;
    }
    return false;
}

bool applyEmitBmiFlag(std::string_view arg, compiler::driver::CompileOptions& options)
{
    if ((arg == "--emit-bmi") || (arg == "--precompile")) {
        options.emitBmi = true;
        return true;
    }
    return false;
}

bool applyPicOrDebugFlag(std::string_view arg, compiler::driver::CompileOptions& options)
{
    // @satisfies REQ-ARCH-DRV-03-L03
    if ((arg == "-fPIC") || (arg == "-fpic") || (arg == "-fPIE") || (arg == "-fpie")) {
        options.isPic = true;
        return true;
    }
    if ((arg == "-fno-pie") || (arg == "-fno-pic")) {
        options.isPic = false;
        return true;
    }
    if (arg == "-g") {
        options.emitDebugInfo = true;
        return true;
    }
    return false;
}

bool applyCodegenFlag(std::string_view arg, compiler::driver::CompileOptions& options)
{
    // @satisfies REQ-ARCH-DRV-02-L03
    if (applyPicOrDebugFlag(arg, options)) {
        return true;
    }
    if (arg == "-mno-red-zone") {
        options.disableRedZone = true;
        return true;
    }
    if ((arg == "-mno-sse") || (arg == "-mno-sse2") || (arg == "-mno-mmx")) {
        options.disableSse = true;
        return true;
    }
    if (arg == "-mcmodel=kernel") {
        options.useKernelCodeModel = true;
        return true;
    }
    if (arg == "-mcmodel=small") {
        options.useKernelCodeModel = false;
        return true;
    }
    return false;
}

bool applyHardeningOrDepNoValFlag(std::string_view arg, compiler::driver::CompileOptions& options)
{
    // @satisfies REQ-ARCH-DRV-03-L03
    if (arg == "-fno-threadsafe-statics") {
        options.noThreadsafeStatics = true;
        return true;
    }
    if (arg == "-fno-builtin") {
        options.noBuiltin = true;
        return true;
    }
    if (arg == "-fstack-protector-strong") {
        options.stackProtectorStrong = true;
        return true;
    }
    if (arg == "-fno-stack-protector") {
        options.stackProtectorStrong = false;
        return true;
    }
    if (arg == "-mstack-protector-guard=global") {
        options.stackProtectorGlobalGuard = true;
        options.stackProtectorTlsGuard    = false;
        return true;
    }
    if (arg == "-mstack-protector-guard=tls") {
        options.stackProtectorTlsGuard    = true;
        options.stackProtectorGlobalGuard = false;
        return true;
    }
    if ((arg == "-MD") || (arg == "-MMD")) {
        options.emitDepFile = true;
        return true;
    }
    return false;
}

bool applyOptLevelFlag(std::string_view arg, compiler::driver::CompileOptions& options)
{
    if (arg == "-O0") {
        options.optLevel = compiler::target::OptLevel::O0;
        return true;
    }
    if (arg == "-O1") {
        options.optLevel = compiler::target::OptLevel::O1;
        return true;
    }
    if ((arg == "-O2") || (arg == "-O3") || (arg == "-Os") || (arg == "-Oz")) {
        options.optLevel = compiler::target::OptLevel::O2;
        return true;
    }
    return false;
}

bool applyOptAndDiagFlag(std::string_view arg, compiler::driver::CompileOptions& options)
{
    if (applyOptLevelFlag(arg, options)) {
        return true;
    }
    if (arg == "-fno-exceptions") {
        options.noExceptions = true;
        return true;
    }
    if (arg == "-fno-rtti") {
        options.noRtti = true;
        return true;
    }
    if (arg == "-ffunction-sections") {
        options.functionSections = true;
        return true;
    }
    if ((arg == "-Werror") || (arg == "-pedantic-errors")) {
        options.warningsAsErrors = true;
        return true;
    }
    if (arg == "-Wno-error") {
        options.warningsAsErrors = false;
        return true;
    }
    return false;
}

bool applyIgnoredCompatFlag(std::string_view arg, compiler::driver::CompileOptions& options)
{
    if ((arg == "-nostdlibinc") || (arg == "-nostdinc++")) {
        options.noStdLibInc = true;
        return true;
    }
    if ((arg == "-std=c++23") || (arg == "-mno-stack-arg-probe") || (arg == "-fshort-wchar")
        || (arg == "-fdata-sections") || arg.starts_with("-W")) {
        return true;
    }
    return false;
}

bool applyDepValueFlag(std::string_view arg, int& idx, int argc, char** argv, compiler::driver::CompileOptions& options)
{
    if ((arg == "-MF") && ((idx + 1) < argc)) {
        options.depFilePath = argv[++idx];
        return true;
    }
    if (arg.starts_with("-MF") && (arg.size() > 3u)) {
        options.depFilePath = std::string(arg.substr(3u));
        return true;
    }
    if ((arg == "-MT") && ((idx + 1) < argc)) {
        options.depTargetName = argv[++idx];
        return true;
    }
    if (arg.starts_with("-MT") && (arg.size() > 3u)) {
        options.depTargetName = std::string(arg.substr(3u));
        return true;
    }
    return false;
}

bool applyPrefixedValueFlag(std::string_view arg, compiler::driver::CompileOptions& options)
{
    if (arg.starts_with("--target=")) {
        options.targetTriple = std::string(arg.substr(9));
        return true;
    }
    if (arg.starts_with("--victorios-root=")) {
        options.victoriosRoot = std::string(arg.substr(17));
        return true;
    }
    if (arg.starts_with("--sysroot=")) {
        options.sysroot = std::string(arg.substr(10));
        return true;
    }
    if (arg.starts_with("--stdlib-dir=")) {
        options.stdlibDir = std::string(arg.substr(13));
        return true;
    }
    if (arg.starts_with("--linker=")) {
        options.linkerPath = std::string(arg.substr(9));
        return true;
    }
    if (arg.starts_with("-fmodule-path=")) {
        options.moduleSearchDirs.emplace_back(arg.substr(14));
        return true;
    }
    return false;
}

bool applySplitValueFlag(
    std::string_view arg, int& idx, int argc, char** argv, compiler::driver::CompileOptions& options)
{
    if ((idx + 1) >= argc) {
        return false;
    }
    if (arg == "-target") {
        options.targetTriple = argv[++idx];
        return true;
    }
    if (arg == "--victorios-root") {
        options.victoriosRoot = argv[++idx];
        return true;
    }
    if (arg == "--sysroot") {
        options.sysroot = argv[++idx];
        return true;
    }
    if (arg == "-fmodule-path") {
        options.moduleSearchDirs.emplace_back(argv[++idx]);
        return true;
    }
    if (arg == "-o") {
        options.outputPath = argv[++idx];
        return true;
    }
    return false;
}

bool applyPathOrDefineFlag(
    std::string_view arg, int& idx, int argc, char** argv, compiler::driver::CompileOptions& options)
{
    if ((arg == "-I") && ((idx + 1) < argc)) {
        options.includeDirs.emplace_back(argv[++idx]);
        return true;
    }
    if (arg.starts_with("-I") && (arg.size() > 2)) {
        options.includeDirs.emplace_back(arg.substr(2));
        return true;
    }
    if ((arg == "-isystem") && ((idx + 1) < argc)) {
        options.systemIncludeDirs.emplace_back(argv[++idx]);
        return true;
    }
    if (arg.starts_with("-isystem") && (arg.size() > 8)) {
        options.systemIncludeDirs.emplace_back(arg.substr(8));
        return true;
    }
    if (arg.starts_with("-D") && (arg.size() > 2)) {
        const std::string def(arg.substr(2));
        const size_t eq = def.find('=');
        if (eq == std::string::npos) {
            options.defines.emplace_back(def, "1");
        } else {
            options.defines.emplace_back(def.substr(0, eq), def.substr(eq + 1));
        }
        return true;
    }
    return false;
}

void printUsage()
{
    std::cout << "Usage: ccc [options] <input.cpp> -o <output>\n"
              << "Options:\n"
              << "  -h, --help                     Show this help text and exit.\n"
              << "  -c, --emit-obj                 Emit a relocatable ELF64 object.\n"
              << "  -shared, --emit-so             Emit a shared ELF64 library.\n"
              << "  --emit-exe                     Emit a static ELF64 executable.\n"
              << "  -ffreestanding, --mode=kernel  Compile for freestanding kernel target.\n"
              << "  -fhosted, --mode=hosted        Compile for hosted userspace target.\n"
              << "  -O0, -O1, -O2, -O3, -Os        Select optimisation level.\n"
              << "  -I <dir>, -isystem <dir>       Add header search directory.\n"
              << "  -D<name>[=<value>]             Define preprocessor macro.\n"
              << "  -fPIC, -fPIE, -fno-pie         Control position-independent code.\n"
              << "  -mno-red-zone, -mno-sse2       Disable red zone or SSE instructions.\n"
              << "  -mcmodel=kernel, -mcmodel=small Select x86-64 code model.\n"
              << "  -fstack-protector-strong       Enable stack-buffer canary checks.\n"
              << "  -mstack-protector-guard=MODE   Select global or tls canary guard.\n"
              << "  -MD, -MMD, -MF <file>          Emit header dependency file.\n";
}

bool applyNoValueFlag(std::string_view arg, compiler::driver::CompileOptions& options)
{
    return applySimpleFlag(arg, options) || applyEmitBmiFlag(arg, options) || applyCodegenFlag(arg, options)
        || applyHardeningOrDepNoValFlag(arg, options) || applyOptAndDiagFlag(arg, options)
        || applyIgnoredCompatFlag(arg, options);
}

bool applyValueFlag(std::string_view arg, int& idx, int argc, char** argv, compiler::driver::CompileOptions& options)
{
    return applyPrefixedValueFlag(arg, options) || applySplitValueFlag(arg, idx, argc, argv, options)
        || applyDepValueFlag(arg, idx, argc, argv, options) || applyPathOrDefineFlag(arg, idx, argc, argv, options);
}

bool applyOneArg(int& idx, int argc, char** argv, compiler::driver::CompileOptions& options, bool& hasInput)
{
    const std::string_view arg(argv[idx]);
    if (applyNoValueFlag(arg, options) || applyValueFlag(arg, idx, argc, argv, options)) {
        return true;
    }
    if (!arg.empty() && (arg[0] != '-')) {
        if (arg.ends_with(".o") || arg.ends_with(".a")) {
            options.extraObjectPaths.emplace_back(arg);
        } else {
            options.inputPath = std::string(arg);
            hasInput          = true;
        }
        return true;
    }
    std::cerr << "Unknown option: " << arg << "\n";
    return false;
}

} // namespace

/**
 * @brief Parse CLI arguments and compile one C++23 source file to ELF64.
 * @param argc Argument count.
 * @param argv Argument vector.
 * @return Zero on success, non-zero on usage or compilation error.
 * @satisfies REQ-ARCH-DRV-01-L03
 */
int main(int argc, char** argv)
{
    compiler::driver::CompileOptions options;
    bool hasInput = false;

    for (int idx = 1; idx < argc; ++idx) {
        const std::string_view arg(argv[idx]);
        if ((arg == "--help") || (arg == "-h")) {
            printUsage();
            return 0;
        }
        if (!applyOneArg(idx, argc, argv, options, hasInput)) {
            return 2;
        }
    }
    if (!hasInput) {
        std::cerr << "Usage: ccc [options] <input.cpp> -o <output>\n";
        return 2;
    }

    const compiler::driver::CompileResult result = compiler::driver::CompilerDriver::compileFile(options);
    for (const compiler::diag::Diagnostic& diag : result.diagnostics) {
        const std::string& diagPath = diag.filePath.empty() ? options.inputPath : diag.filePath;
        std::cerr << diagPath << ":" << diag.location.line << ":" << diag.location.column << ": " << diag.message
                  << "\n";
    }
    return result.success ? 0 : 1;
}
