/**
 * @file CompilerDriverInternal.hpp
 * @brief Internal shared declarations for split CompilerDriver translation units.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/lex/Preprocessor.hpp"
#include "compiler/parse/AST.hpp"
#include "compiler/target/TargetInfo.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdint>
#include <filesystem>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

namespace compiler::driver {

/// @cond INTERNAL

/**
 * @brief Tracks transitive module imports and synthetic prefix state during frontend parsing.
 */
struct ModuleImportState {
    std::unordered_set<std::string> privateImported;
    std::unordered_set<std::string> exportedImported;
    std::unordered_set<std::string> visited;
    std::string declaredMod;
    bool declaredIsInterface { false };
    uint32_t prefixLines { 0u };
    std::ostringstream injected;
};

/**
 * @brief Define target-specific predefined macros on a preprocessor instance.
 * @param pp Preprocessor receiving target macro definitions.
 * @param triple Target triple string selecting hosted Linux or VictoriOS macros.
 */
void defineTargetPredefinedMacros(compiler::lex::Preprocessor& pp, const std::string& triple);

/**
 * @brief Resolve module imports and splice exported BMI sources ahead of caller code.
 * @param combinedSource Preprocessed source buffer updated in place when imports exist.
 * @param options Compilation options containing module search paths and in-memory BMIs.
 * @param preprocessor Active preprocessor supplying caller line mappings.
 * @param diagnostics Diagnostic sink receiving module resolution or access errors.
 * @param state Mutable module import tracking state filled for downstream BMI emission.
 * @return True when all imports resolve without private-symbol violations.
 */
bool prepareCombinedModuleSource(std::string& combinedSource, const CompileOptions& options,
    compiler::lex::Preprocessor& preprocessor, compiler::diag::DiagnosticsEngine& diagnostics,
    ModuleImportState& state);

/**
 * @brief Serialise a BMI1 module interface payload when compiling an export module unit.
 * @param tu Analysed translation unit AST.
 * @param preprocessed Preprocessed source text of the module interface unit.
 * @param target Target ABI configuration used for Itanium symbol mangling.
 * @param state Import state collected while preparing module dependencies.
 * @return Serialised BMI1 payload, or empty string when not a module interface unit.
 */
std::string buildSerializedBmi(const compiler::parse::TranslationUnit& tu, const std::string& preprocessed,
    const compiler::target::TargetInfo& target, const ModuleImportState& state);

/**
 * @brief Lower an analysed translation unit through HIR, SSA, x86-64 MIR, and encoding.
 * @param tu Analysed translation unit AST.
 * @param target Target ABI and code model configuration.
 * @param options Active compilation options controlling optimisation level.
 * @param diagnostics Diagnostic sink receiving verifier and encoder errors.
 * @param encoded Output encoded x86-64 machine-code module.
 * @return True when all lowering, verification, and encoding stages succeed.
 */
bool lowerMiddleAndBackend(const compiler::parse::TranslationUnit& tu, const compiler::target::TargetInfo& target,
    const CompileOptions& options, compiler::diag::DiagnosticsEngine& diagnostics,
    compiler::x64::EncodedModule& encoded);

/**
 * @brief Emit ELF64 bytes and invoke the target linker when required by output kind.
 * @param encoded Encoded x86-64 module to emit and optionally link.
 * @param target Target triple and ABI configuration.
 * @param options Active compilation options controlling output kind and extra objects.
 * @param victoriosRoot Resolved VictoriOS sysroot directory when targeting VictoriOS.
 * @return Final ELF64 byte vector, or empty vector on emission or link failure.
 */
std::vector<uint8_t> emitAndLinkElf(compiler::x64::EncodedModule& encoded, const compiler::target::TargetInfo& target,
    const CompileOptions& options, const std::filesystem::path& victoriosRoot);

/// @endcond

} // namespace compiler::driver
