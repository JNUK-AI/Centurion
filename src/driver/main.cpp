/**
 * @file main.cpp
 * @brief Command-line interface for the posixcc C++23 x86-64 compiler.
 */
#include "compiler/driver/CompilerDriver.hpp"

#include <iostream>
#include <string>

/**
 * @brief Parse CLI arguments and compile one C++23 source file to ELF64.
 * @param argc Argument count.
 * @param argv Argument vector.
 * @return Zero on success, non-zero on usage or compilation error.
 */
int main(int argc, char** argv)
{
    compiler::CompileOptions options;
    bool hasInput = false;

    for (int idx = 1; idx < argc; ++idx) {
        const std::string arg(argv[idx]);
        if (arg == "--mode=kernel") {
            options.mode = compiler::TargetMode::FreestandingKernel;
        } else if (arg == "--mode=hosted") {
            options.mode = compiler::TargetMode::HostedUserspace;
        } else if (arg == "--emit-obj") {
            options.outputKind = compiler::ELFOutputKind::RelocatableObject;
        } else if (arg == "--emit-exe") {
            options.outputKind = compiler::ELFOutputKind::StaticExecutable;
        } else if (arg == "-o" && (idx + 1) < argc) {
            options.outputPath = argv[++idx];
        } else if (!arg.empty() && arg[0] != '-') {
            options.inputPath = arg;
            hasInput = true;
        } else {
            std::cerr << "Unknown option: " << arg << "\n";
            return 2;
        }
    }

    if (!hasInput) {
        std::cerr << "Usage: posixcc [--mode=kernel|hosted] [--emit-obj|--emit-exe] <input.cpp> -o <output>\n";
        return 2;
    }

    const compiler::CompileResult result = compiler::CompilerDriver::compileFile(options);
    for (const compiler::Diagnostic& diag : result.diagnostics) {
        std::cerr << options.inputPath << ":" << diag.location.line << ":" << diag.location.column
                  << ": " << diag.message << "\n";
    }
    return result.success ? 0 : 1;
}
