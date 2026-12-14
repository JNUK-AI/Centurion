/**
 * @file CompilerDriver.hpp
 * @brief End-to-end compilation pipeline coordinator for posixcc.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/target/TargetInfo.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace compiler {

/**
 * @brief Serialized Binary Module Interface (.pcm) for C++20/23 modules.
 */
struct ModuleInterface {
    std::string moduleName; ///< Dotted module identifier name.
    std::string exportedSource; ///< Preprocessed module interface body for importers.
    std::vector<std::string> privateSymbols; ///< Non-exported top-level symbols forbidden externally.

    /**
     * @brief Serialize this ModuleInterface into a deterministic .pcm text payload.
     * @return Serialized .pcm file content.
     */
    std::string serialize() const;

    /**
     * @brief Parse a serialized .pcm text payload into a ModuleInterface struct.
     * @param raw Input .pcm file bytes.
     * @param out Populated ModuleInterface descriptor.
     * @return True when raw matches valid PCM0 format.
     */
    static bool deserialize(std::string_view raw, ModuleInterface& out);
};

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
    OptLevel optLevel { OptLevel::O0 }; ///< Optimization pipeline level (O0, O1, or O2).
    bool emitBmi { false }; ///< True to emit a serialized .pcm module interface instead of ELF64.
    std::string targetTriple { "x86_64-unknown-posixos" }; ///< Target triple string.
    std::string posixOSRoot; ///< Optional path to posixos root containing libc/include and build/libc.
    std::string stdlibDir; ///< Optional path to C++23 stdlib header directory.
    std::string runtimeObjPath; ///< Optional path to prebuilt posixcc_cxxabi.o runtime object.
    std::string linkerPath; ///< Optional path to ld.lld linker binary.
    std::vector<std::string> extraObjectPaths; ///< Extra ELF64 object paths linked into executable output.
    bool noStdLibInc { false }; ///< True when -nostdlibinc disables implicit system C/C++ includes.
    std::vector<std::string> moduleSearchDirs; ///< Search directories for .pcm module interfaces.
    std::unordered_map<std::string, std::string> inMemoryModules; ///< In-memory .pcm map for unit tests.
};

/**
 * @brief Outcome of compiling a single C++23 source buffer.
 */
struct CompileResult {
    bool success { false }; ///< True when all pipeline stages and verifiers pass.
    std::vector<uint8_t> elfBytes; ///< Generated ELF64 bytes on success.
    std::string bmiContent; ///< Serialized .pcm BMI payload when unit defines a module.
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
