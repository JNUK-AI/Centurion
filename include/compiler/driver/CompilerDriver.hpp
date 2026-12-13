/**
 * @file CompilerDriver.hpp
 * @brief End-to-end compilation pipeline coordinator for posixcc.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/target/TargetInfo.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <string>
#include <utility>
#include <vector>

namespace compiler {

/**
 * @brief Options controlling one compiler invocation.
 */
struct CompileOptions {
    TargetMode mode { TargetMode::HostedUserspace }; ///< Kernel freestanding or hosted mode.
    ELFOutputKind outputKind { ELFOutputKind::StaticExecutable }; ///< ET_REL or ET_EXEC output.
    std::string inputPath { "input.cpp" }; ///< Logical or filesystem input path.
    std::string outputPath { "a.out" }; ///< Output binary path.
    std::vector<std::string> includeDirs; ///< User -I header search directories.
    std::vector<std::string> systemIncludeDirs; ///< System -isystem header search directories.
    std::vector<std::pair<std::string, std::string>> defines; ///< Command-line -D macro definitions.
    bool disableRedZone { false }; ///< Explicit -mno-red-zone override in hosted mode.
    bool useKernelCodeModel { false }; ///< Explicit -mcmodel=kernel override.
    bool noExceptions { false }; ///< Explicit -fno-exceptions flag.
    bool noRtti { false }; ///< Explicit -fno-rtti flag.
};

/**
 * @brief Outcome of compiling a single C++23 source buffer.
 */
struct CompileResult {
    bool success { false }; ///< True when all pipeline stages and verifiers pass.
    std::vector<uint8_t> elfBytes; ///< Generated ELF64 bytes on success.
    std::vector<Diagnostic> diagnostics; ///< All diagnostics emitted during compilation.
};

/**
 * @brief Orchestrates Preprocessor, Lexer, Parser, Verifiers, Sema, HIR, SSA, x86-64, and ELF64.
 */
class CompilerDriver {
public:
    /**
     * @brief Compile an in-memory C++23 source string through the full verified pipeline.
     * @param source C++23 source text.
     * @param options Compilation target and output options.
     * @return CompileResult containing success status, ELF64 bytes, and diagnostics.
     */
    static CompileResult compileSource(std::string source, const CompileOptions& options);

    /**
     * @brief Compile a C++23 file on disk and write the resulting ELF64 file to disk.
     * @param options Compilation options with inputPath and outputPath.
     * @return CompileResult containing status and diagnostics.
     */
    static CompileResult compileFile(const CompileOptions& options);
};

} // namespace compiler
