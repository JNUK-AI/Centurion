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
#include "compiler/ssa/SSAVerifier.hpp"
#include "compiler/x64/MIRVerifier.hpp"
#include "compiler/x64/X64Encoder.hpp"
#include "compiler/x64/X64Machine.hpp"

#include <fstream>
#include <sstream>

namespace compiler {

CompileResult CompilerDriver::compileSource(std::string source, const CompileOptions& options)
{
    CompileResult result;

    TargetInfo target = (options.mode == TargetMode::FreestandingKernel)
        ? TargetInfo::forPosixOSKernel()
        : TargetInfo::forPosixOSUserspace();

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

    SourceManager sourceManager;
    DiagnosticsEngine diagnostics;

    // Stage 0: Translation phase 4 preprocessing.
    Preprocessor preprocessor(diagnostics, target.isFreestanding);
    for (const std::string& dir : options.includeDirs) {
        preprocessor.addIncludeDir(dir);
    }
    for (const std::string& dir : options.systemIncludeDirs) {
        preprocessor.addSystemIncludeDir(dir);
    }
    for (const auto& [name, val] : options.defines) {
        preprocessor.defineMacro(name, val);
    }
    std::string preprocessed = preprocessor.preprocess(options.inputPath, source);
    if (diagnostics.hasErrors()) {
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }

    const uint32_t fileId = sourceManager.addFile(options.inputPath, std::move(preprocessed));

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

    // Stage 4: ABI & HIR lowering + mandatory HIRVerifier.
    const ABIInfo abi(target);
    const HIRModule hir = HIRLowerer::lower(*tu, abi);
    if (!HIRVerifier::verify(hir, diagnostics)) {
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }

    // Stage 5: SSA construction + mandatory SSAVerifier.
    const SSAModule ssa = SSABuilder::build(hir);
    if (!SSAVerifier::verify(ssa, diagnostics)) {
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }

    // Stage 6: x86-64 MIR lowering + mandatory MIRVerifier.
    const X64Machine machine(target);
    const X64Module mir = machine.lower(ssa);
    if (!MIRVerifier::verify(mir, target, diagnostics)) {
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }

    // Stage 7: Native x86-64 machine encoding.
    const EncodedModule encoded = X64Encoder::encode(mir, diagnostics);
    if (diagnostics.hasErrors()) {
        result.diagnostics = diagnostics.diagnostics();
        return result;
    }

    // Stage 8: ELF64 emission + mandatory ELFValidator.
    std::vector<uint8_t> elfBytes = (options.outputKind == ELFOutputKind::RelocatableObject)
        ? ELF64Writer::writeObject(encoded)
        : ELF64Writer::writeExecutable(encoded, "main");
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
