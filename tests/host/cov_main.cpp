/**
 * @file cov_main.cpp
 * @brief Host coverage driver running target and diagnostic unit tests.
 */
#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/target/TargetInfo.hpp"

/**
 * @brief Exercise every branch of DiagnosticsEngine, SourceManager, and TargetInfo.
 * @return Zero when all assertions pass.
 */
int main()
{
    auto kernel = compiler::target::TargetInfo::forVictoriosKernel();
    COMPILER_EXPECT_TRUE(kernel.isKernelMode());
    COMPILER_EXPECT_EQ(kernel.layout.pointerSizeBytes, 8);
    COMPILER_EXPECT_EQ(kernel.layout.redZoneBytes, 0);

    auto user = compiler::target::TargetInfo::forVictoriosUserspace();
    COMPILER_EXPECT_FALSE(user.isKernelMode());
    COMPILER_EXPECT_EQ(user.layout.redZoneBytes, 0);

    auto host = compiler::target::TargetInfo::forLinuxHost();
    COMPILER_EXPECT_EQ(host.layout.redZoneBytes, 128);

    compiler::diag::SourceManager sm;
    COMPILER_EXPECT_TRUE(sm.getFile(0) == nullptr);
    COMPILER_EXPECT_FALSE(sm.resolveLocation(0, 0).isValid());
    COMPILER_EXPECT_TRUE(sm.filePath(99).empty());
    const uint32_t fid = sm.addFile("kernel.cpp", "int main() {\n    return 0;\n}\n");
    COMPILER_EXPECT_EQ(sm.fileCount(), 1u);
    COMPILER_EXPECT_EQ(sm.filePath(fid), std::string_view("kernel.cpp"));
    COMPILER_EXPECT_TRUE(sm.getFile(fid) != nullptr);
    COMPILER_EXPECT_EQ(sm.resolveLocation(fid, 4).line, 1u);
    COMPILER_EXPECT_EQ(sm.resolveLocation(fid, 17).line, 2u);
    COMPILER_EXPECT_TRUE(sm.resolveLocation(fid, 9999).isValid());
    const uint32_t fid2 = sm.addFile("empty.cpp", "");
    COMPILER_EXPECT_TRUE(sm.resolveLocation(fid2, 0).isValid());
    const uint32_t vfid  = sm.getOrAddVirtualFile("virt.hpp");
    const uint32_t vfid2 = sm.getOrAddVirtualFile("virt.hpp");
    COMPILER_EXPECT_EQ(vfid, vfid2);
    COMPILER_EXPECT_EQ(sm.filePath(vfid), std::string_view("virt.hpp"));
    sm.setLineMap(0, {});
    sm.setLineMap(fid, { { 1, vfid, 10 }, { 2, vfid, 20 } });
    const auto mapped = sm.resolveLocation(fid, 17);
    COMPILER_EXPECT_EQ(mapped.fileId, vfid);
    COMPILER_EXPECT_EQ(mapped.line, 20u);
    sm.setLineMap(fid, { { 3, vfid, 30 } });
    COMPILER_EXPECT_EQ(sm.resolveLocation(fid, 4).fileId, fid);
    const uint32_t fid3 = sm.addFile("crlf.cpp", "a\r\nb\nc");
    COMPILER_EXPECT_EQ(sm.resolveLocation(fid3, 3).line, 2u);
    COMPILER_EXPECT_EQ(sm.resolveLocation(fid3, 0).column, 1u);

    compiler::diag::DiagnosticsEngine diag;
    COMPILER_EXPECT_FALSE(diag.hasErrors());
    COMPILER_EXPECT_FALSE(diag.warningsAsErrors());
    diag.setSourceManager(&sm);
    const compiler::diag::SourceLocation invalidLoc {};
    diag.emit(compiler::diag::DiagnosticId::None, compiler::diag::DiagnosticSeverity::Note, invalidLoc);
    const compiler::diag::SourceLocation validLoc { fid, 0, 1, 1 };
    diag.emit(
        compiler::diag::DiagnosticId::UnexpectedCharacter, compiler::diag::DiagnosticSeverity::Warning, validLoc, "@");
    COMPILER_EXPECT_FALSE(diag.hasErrors());
    diag.setWarningsAsErrors(true);
    COMPILER_EXPECT_TRUE(diag.warningsAsErrors());
    const size_t snap = diag.snapshot();
    diag.emit(compiler::diag::DiagnosticId::PreprocessorWarning, compiler::diag::DiagnosticSeverity::Warning, validLoc);
    COMPILER_EXPECT_TRUE(diag.hasErrors());
    COMPILER_EXPECT_EQ(diag.errorCount(), 1u);
    diag.emitError(compiler::diag::DiagnosticId::TypeMismatch, validLoc, "int");
    COMPILER_EXPECT_EQ(diag.errorCount(), 2u);
    COMPILER_EXPECT_EQ(diag.diagnostics().size(), snap + 2u);
    diag.restore(snap);
    COMPILER_EXPECT_FALSE(diag.hasErrors());
    COMPILER_EXPECT_EQ(diag.errorCount(), 0u);
    diag.restore(0u);
    COMPILER_EXPECT_TRUE(diag.diagnostics().empty());
    COMPILER_EXPECT_EQ(compiler::diag::DiagnosticsEngine::templateFor(static_cast<compiler::diag::DiagnosticId>(9999)),
        std::string_view("Unknown diagnostic condition."));
    return 0;
}
