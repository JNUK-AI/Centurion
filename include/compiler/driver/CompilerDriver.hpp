/**
 * @file CompilerDriver.hpp
 * @brief End-to-end compilation pipeline coordinator for Centurion.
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

namespace compiler::driver {

/**
 * @brief Kind of module symbol recorded inside a binary BMI1 symbol table.
 * @satisfies REQ-CPP23-10-01-L01
 */
enum class ModuleSymbolKind : uint8_t {
    Function  = 0, ///< Top-level or exported function.
    Struct    = 1, ///< Struct, class, or union declaration.
    Global    = 2, ///< Global or namespace-scope variable.
    Enum      = 3, ///< Enum declaration.
    TypeAlias = 4, ///< Type alias declaration.
    Template  = 5, ///< Template declaration.
    Namespace = 6 ///< Namespace declaration.
};

/**
 * @brief Single typed symbol entry stored inside a binary BMI1 module interface.
 * @satisfies REQ-CPP23-10-01-L01
 */
struct ModuleSymbolRecord {
    std::string name; ///< Source-level identifier name.
    std::string mangledName; ///< Itanium or module-isolated mangled symbol name.
    ModuleSymbolKind kind { ModuleSymbolKind::Function }; ///< Declaration kind.
    bool isExported { false }; ///< True if exported from module interface.
};

/**
 * @brief Serialised Binary Module Interface (BMI1) for C++20/23 modules.
 * @satisfies REQ-CPP23-10-01-L01
 */
struct ModuleInterface {
    uint32_t formatVersion { 1u }; ///< Binary BMI1 format version.
    std::string moduleName; ///< Dotted module identifier name.
    std::string partitionName; ///< Partition identifier when isPartition is true.
    bool isInterface { true }; ///< True for export module interface unit.
    bool isPartition { false }; ///< True for module partition unit.
    bool isHeaderUnit { false }; ///< True for header unit BMI.
    std::vector<std::string> exportedImports; ///< Transitive export-imported module names.
    std::vector<std::string> directImports; ///< Direct imported module names.
    std::vector<ModuleSymbolRecord> symbols; ///< Typed module symbol table.
    std::string exportedSource; ///< Preprocessed module interface body for importers.
    std::vector<std::string> privateSymbols; ///< Non-exported top-level symbols forbidden externally.

    /**
     * @brief Serialise this ModuleInterface into a binary BMI1 payload.
     * @return Serialised binary BMI1 bytes.
     * @satisfies REQ-CPP23-10-01-L01
     */
    std::string serialize() const;

    /**
     * @brief Parse a binary BMI1 payload into a ModuleInterface struct.
     * @param raw Input binary BMI1 bytes.
     * @param out Populated ModuleInterface descriptor.
     * @return True when raw matches valid BMI1 format.
     * @satisfies REQ-CPP23-10-01-L01
     */
    static bool deserialize(std::string_view raw, ModuleInterface& out);
};

/**
 * @brief Options controlling one compiler invocation.
 * @satisfies REQ-ARCH-DRV-01-L01
 */
struct CompileOptions {
    /// Kernel freestanding or hosted mode.
    compiler::target::TargetMode mode { compiler::target::TargetMode::HostedUserspace };
    /// ET_REL, ET_EXEC, or ET_DYN output.
    compiler::x64::ELFOutputKind outputKind { compiler::x64::ELFOutputKind::StaticExecutable };
    std::string inputPath { "input.cpp" }; ///< Logical or filesystem input path.
    std::string outputPath { "a.out" }; ///< Output binary path.
    std::vector<std::string> includeDirs; ///< User -I header search directories.
    std::vector<std::string> systemIncludeDirs; ///< System -isystem header search directories.
    std::vector<std::pair<std::string, std::string>> defines; ///< Command-line -D macro definitions.
    bool disableRedZone { false }; ///< Explicit -mno-red-zone override in hosted mode.
    bool useKernelCodeModel { false }; ///< Explicit -mcmodel=kernel override.
    bool noExceptions { false }; ///< Explicit -fno-exceptions flag.
    bool noRtti { false }; ///< Explicit -fno-rtti flag.
    /// Optimisation pipeline level (O0, O1, or O2).
    compiler::target::OptLevel optLevel { compiler::target::OptLevel::O0 };
    bool emitBmi { false }; ///< True to emit a serialised .pcm module interface instead of ELF64.
    std::string targetTriple { "x86_64-unknown-victorios" }; ///< Target triple string.
    std::string sysroot; ///< Optional hosted C/POSIX sysroot root directory.
    std::string victoriosRoot; ///< Optional path to victorios root containing libc/include and build/libc.
    std::string stdlibDir; ///< Optional path to C++23 stdlib header directory.
    std::string runtimeObjPath; ///< Optional path to prebuilt ccc_cxxabi.o runtime object.
    std::string linkerPath; ///< Optional path to ld.lld linker binary.
    std::vector<std::string> extraObjectPaths; ///< Extra ELF64 object or archive paths linked into output.
    bool isPic { false }; ///< True when -fPIC or -fpic is active.
    bool functionSections { false }; ///< True when -ffunction-sections is active.
    bool emitDebugInfo { false }; ///< True when -g DWARF debug emission is active.
    bool noStdLibInc { false }; ///< True when -nostdlibinc disables implicit system C/C++ includes.
    bool warningsAsErrors { false }; ///< True when -Werror or -pedantic-errors promotes warnings to errors.
    /**
     * @brief True when -mno-sse, -mno-sse2, or -mno-mmx disables XMM and SSE generation.
     * @satisfies REQ-ARCH-DRV-02-L01
     */
    bool disableSse { false };
    /**
     * @brief True when -fno-threadsafe-statics disables static-local guard acquisition calls.
     * @satisfies REQ-ARCH-DRV-02-L01
     */
    bool noThreadsafeStatics { false };
    /**
     * @brief True when -fno-builtin disables implicit standard C builtin call synthesis.
     * @satisfies REQ-ARCH-DRV-02-L01
     */
    bool noBuiltin { false };
    /**
     * @brief True when -fstack-protector-strong enables stack-buffer canary instrumentation.
     * @satisfies REQ-ARCH-DRV-02-L01
     */
    bool stackProtectorStrong { false };
    /**
     * @brief True when -mstack-protector-guard=global selects global __stack_chk_guard storage.
     * @satisfies REQ-ARCH-DRV-02-L01
     */
    bool stackProtectorGlobalGuard { false };
    /**
     * @brief True when -mstack-protector-guard=tls selects thread-local %fs:0x28 canary storage.
     * @satisfies REQ-ARCH-DRV-03-L01
     */
    bool stackProtectorTlsGuard { false };
    /**
     * @brief True when -MD or -MMD requests Make header dependency file output.
     * @satisfies REQ-ARCH-DRV-02-L01
     */
    bool emitDepFile { false };
    /**
     * @brief Explicit -MF output path for the generated Make dependency file.
     * @satisfies REQ-ARCH-DRV-02-L01
     */
    std::string depFilePath;
    /**
     * @brief Explicit -MT target rule name written into the Make dependency file.
     * @satisfies REQ-ARCH-DRV-02-L01
     */
    std::string depTargetName;
    std::vector<std::string> moduleSearchDirs; ///< Search directories for .pcm module interfaces.
    std::unordered_map<std::string, std::string> inMemoryModules; ///< In-memory .pcm map for unit tests.
};

/**
 * @brief Outcome of compiling a single C++23 source buffer.
 * @satisfies REQ-ARCH-DRV-01-L01
 */
struct CompileResult {
    bool success { false }; ///< True when all pipeline stages and verifiers pass.
    std::vector<uint8_t> elfBytes; ///< Generated ELF64 bytes on success.
    std::string bmiContent; ///< Serialised .pcm BMI payload when unit defines a module.
    std::vector<compiler::diag::Diagnostic> diagnostics; ///< All diagnostics emitted during compilation.
};

/**
 * @brief Orchestrates Preprocessor, Lexer, Parser, Verifiers, Sema, HIR, SSA, x86-64, and ELF64.
 * @satisfies REQ-ARCH-DRV-01-L01
 * @satisfies REQ-CPP23-4.1-02-L01
 */
class CompilerDriver {
public:
    /**
     * @brief Compile an in-memory C++23 source string through the full verified pipeline.
     * @param source C++23 source text.
     * @param options Compilation target and output options.
     * @return CompileResult containing success status, ELF64 bytes, and diagnostics.
     * @satisfies REQ-ARCH-DRV-01-L01
     */
    static CompileResult compileSource(std::string source, const CompileOptions& options);

    /**
     * @brief Compile a C++23 file on disk and write the resulting ELF64 file to disk.
     * @param options Compilation options with inputPath and outputPath.
     * @return CompileResult containing status and diagnostics.
     * @satisfies REQ-ARCH-DRV-01-L01
     */
    static CompileResult compileFile(const CompileOptions& options);
};

} // namespace compiler::driver
