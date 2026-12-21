/**
 * @file main.cpp
 * @brief Command-line interface for the Centurion C++23 x86-64 compiler.
 */
#include "compiler/driver/CompilerDriver.hpp"

#include <iostream>
#include <string>

/**
 * @brief Parse CLI arguments and compile one C++23 source file to ELF64.
 * @param argc Argument count.
 * @param argv Argument vector.
 * @return Zero on success, non-zero on usage or compilation error.
 * @satisfies REQ-ARCH-DRV-01
 */
int main(int argc, char** argv)
{
    compiler::CompileOptions options;
    bool hasInput = false;

    for (int idx = 1; idx < argc; ++idx) {
        const std::string arg(argv[idx]);
        if (arg == "--mode=kernel" || arg == "--mode=freestanding" || arg == "-ffreestanding") {
            options.mode = compiler::TargetMode::FreestandingKernel;
        } else if (arg == "--mode=hosted" || arg == "-fhosted") {
            options.mode = compiler::TargetMode::HostedUserspace;
        } else if (arg == "--emit-obj" || arg == "-c") {
            options.outputKind = compiler::ELFOutputKind::RelocatableObject;
        } else if (arg == "--emit-exe") {
            options.outputKind = compiler::ELFOutputKind::StaticExecutable;
        } else if (arg == "-shared" || arg == "--emit-so") {
            options.outputKind = compiler::ELFOutputKind::SharedLibrary;
            options.isPic = true;
        } else if (arg == "-fPIC" || arg == "-fpic") {
            options.isPic = true;
        } else if (arg == "-g") {
            options.emitDebugInfo = true;
        } else if (arg == "-mno-red-zone") {
            options.disableRedZone = true;
        } else if (arg == "-mcmodel=kernel") {
            options.useKernelCodeModel = true;
        } else if (arg == "-mcmodel=small") {
            options.useKernelCodeModel = false;
        } else if (arg == "-fno-exceptions") {
            options.noExceptions = true;
        } else if (arg == "-fno-rtti") {
            options.noRtti = true;
        } else if (arg == "-O0") {
            options.optLevel = compiler::OptLevel::O0;
        } else if (arg == "-O1") {
            options.optLevel = compiler::OptLevel::O1;
        } else if (arg == "-O2" || arg == "-O3" || arg == "-Os" || arg == "-Oz") {
            options.optLevel = compiler::OptLevel::O2;
        } else if (arg == "-ffunction-sections") {
            options.functionSections = true;
        } else if (arg == "-Werror" || arg == "-pedantic-errors") {
            options.warningsAsErrors = true;
        } else if (arg == "-Wno-error") {
            options.warningsAsErrors = false;
        } else if (arg == "-mno-mmx" || arg == "-mno-sse" || arg == "-mno-sse2"
            || arg == "-mno-stack-arg-probe" || arg == "-fshort-wchar"
            || arg == "-fdata-sections"
            || arg.starts_with("-W")) {
            // Accepted Clang/GCC compatibility flags for VictoriOS builds.
        } else if (arg == "--emit-bmi" || arg == "--precompile") {
            options.emitBmi = true;
        } else if (arg.starts_with("--target=")) {
            options.targetTriple = arg.substr(9);
        } else if (arg == "-target" && (idx + 1) < argc) {
            options.targetTriple = argv[++idx];
        } else if (arg.starts_with("--victorios-root=")) {
            options.victoriosRoot = arg.substr(17);
        } else if (arg == "--victorios-root" && (idx + 1) < argc) {
            options.victoriosRoot = argv[++idx];
        } else if (arg.starts_with("--sysroot=")) {
            options.sysroot = arg.substr(10);
        } else if (arg == "--sysroot" && (idx + 1) < argc) {
            options.sysroot = argv[++idx];
        } else if (arg.starts_with("--stdlib-dir=")) {
            options.stdlibDir = arg.substr(13);
        } else if (arg.starts_with("--linker=")) {
            options.linkerPath = arg.substr(9);
        } else if (arg == "-fno-pie" || arg == "-fno-pic") {
            options.isPic = false;
        } else if (arg == "-fno-stack-protector") {
            // Standard no-SSP codegen model on victorios userspace.
        } else if (arg == "-nostdlibinc" || arg == "-nostdinc++") {
            options.noStdLibInc = true;
        } else if (arg.starts_with("-fmodule-path=")) {
            options.moduleSearchDirs.emplace_back(arg.substr(14));
        } else if (arg == "-fmodule-path" && (idx + 1) < argc) {
            options.moduleSearchDirs.emplace_back(argv[++idx]);
        } else if (arg == "-std=c++23") {
            // Default and mandatory language standard.
        } else if (arg == "-I" && (idx + 1) < argc) {
            options.includeDirs.emplace_back(argv[++idx]);
        } else if (arg.starts_with("-I") && arg.size() > 2) {
            options.includeDirs.emplace_back(arg.substr(2));
        } else if (arg == "-isystem" && (idx + 1) < argc) {
            options.systemIncludeDirs.emplace_back(argv[++idx]);
        } else if (arg.starts_with("-isystem") && arg.size() > 8) {
            options.systemIncludeDirs.emplace_back(arg.substr(8));
        } else if (arg.starts_with("-D") && arg.size() > 2) {
            const std::string def = arg.substr(2);
            const size_t eq = def.find('=');
            if (eq == std::string::npos) {
                options.defines.emplace_back(def, "1");
            } else {
                options.defines.emplace_back(def.substr(0, eq), def.substr(eq + 1));
            }
        } else if (arg == "-o" && (idx + 1) < argc) {
            options.outputPath = argv[++idx];
        } else if (!arg.empty() && arg[0] != '-') {
            if (arg.ends_with(".o") || arg.ends_with(".a")) {
                options.extraObjectPaths.emplace_back(arg);
            } else {
                options.inputPath = arg;
                hasInput = true;
            }
        } else {
            std::cerr << "Unknown option: " << arg << "\n";
            return 2;
        }
    }

    if (!hasInput) {
        std::cerr << "Usage: cc23 [options] <input.cpp> -o <output>\n";
        return 2;
    }

    const compiler::CompileResult result = compiler::CompilerDriver::compileFile(options);
    for (const compiler::Diagnostic& diag : result.diagnostics) {
        const std::string& diagPath = diag.filePath.empty() ? options.inputPath : diag.filePath;
        std::cerr << diagPath << ":" << diag.location.line << ":" << diag.location.column
                  << ": " << diag.message << "\n";
    }
    return result.success ? 0 : 1;
}
