/**
 * @file test_target_and_diag.cpp
 * @brief TDD unit tests for TargetInfo, DataLayout, SourceManager, and DiagnosticsEngine.
 * @verifies REQ-SYSV-3.1.2-01
 * @verifies REQ-SYSV-3.2.2-01
 * @verifies REQ-SYSV-3.5.1-01
 * @verifies REQ-ARCH-DIAG-01
 * @verifies REQ-ARCH-SRC-01
 * @verifies REQ-CPP23-15-03
 */

#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/target/TargetInfo.hpp"

int main()
{
    {
        auto kernel = compiler::target::TargetInfo::forVictoriosKernel();
        COMPILER_EXPECT_EQ(kernel.triple, std::string("x86_64-unknown-victorios"));
        COMPILER_EXPECT_TRUE(kernel.isKernelMode());
        COMPILER_EXPECT_TRUE(kernel.isFreestanding);
        COMPILER_EXPECT_TRUE(kernel.disableRedZone);
        COMPILER_EXPECT_TRUE(kernel.codeModel == compiler::target::CodeModel::Kernel);
        COMPILER_EXPECT_TRUE(kernel.noExceptions);
        COMPILER_EXPECT_TRUE(kernel.noRtti);
        COMPILER_EXPECT_EQ(kernel.layout.pointerSizeBytes, 8);
        COMPILER_EXPECT_EQ(kernel.layout.pointerAlignBytes, 8);
        COMPILER_EXPECT_EQ(kernel.layout.intSizeBytes, 4);
        COMPILER_EXPECT_EQ(kernel.layout.intAlignBytes, 4);
        COMPILER_EXPECT_EQ(kernel.layout.longSizeBytes, 8);
        COMPILER_EXPECT_EQ(kernel.layout.longAlignBytes, 8);
        COMPILER_EXPECT_EQ(kernel.layout.boolSizeBytes, 1);
        COMPILER_EXPECT_EQ(kernel.layout.boolAlignBytes, 1);
        COMPILER_EXPECT_EQ(kernel.layout.stackAlignBytes, 16);
        COMPILER_EXPECT_EQ(kernel.layout.redZoneBytes, 0);
    }

    {
        auto user = compiler::target::TargetInfo::forVictoriosUserspace();
        COMPILER_EXPECT_EQ(user.triple, std::string("x86_64-unknown-victorios"));
        COMPILER_EXPECT_FALSE(user.isKernelMode());
        COMPILER_EXPECT_FALSE(user.isFreestanding);
        COMPILER_EXPECT_TRUE(user.disableRedZone);
        COMPILER_EXPECT_TRUE(user.codeModel == compiler::target::CodeModel::Small);
        COMPILER_EXPECT_EQ(user.layout.redZoneBytes, 0);

        auto linuxHost = compiler::target::TargetInfo::forLinuxHost();
        COMPILER_EXPECT_EQ(linuxHost.triple, std::string("x86_64-unknown-linux-gnu"));
        COMPILER_EXPECT_FALSE(linuxHost.isKernelMode());
        COMPILER_EXPECT_FALSE(linuxHost.isFreestanding);
        COMPILER_EXPECT_FALSE(linuxHost.disableRedZone);
        COMPILER_EXPECT_TRUE(linuxHost.codeModel == compiler::target::CodeModel::Small);
        COMPILER_EXPECT_EQ(linuxHost.layout.redZoneBytes, 128);
    }

    {
        compiler::diag::SourceManager sm;
        COMPILER_EXPECT_TRUE(sm.getFile(0) == nullptr);
        COMPILER_EXPECT_TRUE(sm.getFile(99) == nullptr);
        COMPILER_EXPECT_FALSE(sm.resolveLocation(0, 0).isValid());

        const uint32_t fid = sm.addFile("kernel.cpp", "int main() {\n    return 0;\n}\n");
        COMPILER_EXPECT_EQ(fid, 1u);
        COMPILER_EXPECT_EQ(sm.fileCount(), 1u);
        COMPILER_EXPECT_TRUE(sm.getFile(fid) != nullptr);
        const auto locLine1 = sm.resolveLocation(fid, 4);
        COMPILER_EXPECT_TRUE(locLine1.isValid());
        COMPILER_EXPECT_EQ(locLine1.line, 1u);
        COMPILER_EXPECT_EQ(locLine1.column, 5u);

        const auto locLine2 = sm.resolveLocation(fid, 17);
        COMPILER_EXPECT_EQ(locLine2.line, 2u);
        COMPILER_EXPECT_EQ(locLine2.column, 5u);

        const auto clamped = sm.resolveLocation(fid, 9999);
        COMPILER_EXPECT_TRUE(clamped.isValid());
    }

    {
        compiler::diag::DiagnosticsEngine diag;
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        compiler::diag::SourceLocation loc { 1, 0, 1, 1 };
        diag.emit(compiler::diag::DiagnosticId::None, compiler::diag::DiagnosticSeverity::Note, loc);
        diag.emit(
            compiler::diag::DiagnosticId::UnexpectedCharacter, compiler::diag::DiagnosticSeverity::Warning, loc, "@");
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_EQ(diag.errorCount(), 0u);

        const compiler::diag::DiagnosticId allIds[] = {
            compiler::diag::DiagnosticId::None,
            compiler::diag::DiagnosticId::UnexpectedCharacter,
            compiler::diag::DiagnosticId::UnterminatedBlockComment,
            compiler::diag::DiagnosticId::ExpectedToken,
            compiler::diag::DiagnosticId::ExpectedExpression,
            compiler::diag::DiagnosticId::ExpectedType,
            compiler::diag::DiagnosticId::UndeclaredIdentifier,
            compiler::diag::DiagnosticId::DuplicateDeclaration,
            compiler::diag::DiagnosticId::ArgumentCountMismatch,
            compiler::diag::DiagnosticId::TypeMismatch,
            compiler::diag::DiagnosticId::MissingReturnStatement,
            compiler::diag::DiagnosticId::InvalidRedZoneAccess,
            compiler::diag::DiagnosticId::InvalidKernelRelocation,
            compiler::diag::DiagnosticId::AmbiguousOverload,
            compiler::diag::DiagnosticId::DeletedFunctionCall,
            compiler::diag::DiagnosticId::VerifierFailure,
            compiler::diag::DiagnosticId::NarrowingConversion,
            compiler::diag::DiagnosticId::IncompleteType,
            compiler::diag::DiagnosticId::InvalidCast,
            compiler::diag::DiagnosticId::NonConstLValueBind,
            compiler::diag::DiagnosticId::ConstEvalFailure,
            compiler::diag::DiagnosticId::DeductionFailure,
            compiler::diag::DiagnosticId::OdrRedefinition,
            compiler::diag::DiagnosticId::PackArityMismatch,
        };
        for (const auto id : allIds) {
            COMPILER_EXPECT_FALSE(compiler::diag::DiagnosticsEngine::templateFor(id).empty());
        }
        COMPILER_EXPECT_FALSE(
            compiler::diag::DiagnosticsEngine::templateFor(static_cast<compiler::diag::DiagnosticId>(999)).empty());

        diag.emitError(compiler::diag::DiagnosticId::UndeclaredIdentifier, loc, "foo");
        COMPILER_EXPECT_TRUE(diag.hasErrors());
        COMPILER_EXPECT_EQ(diag.errorCount(), 1u);
        COMPILER_EXPECT_EQ(diag.diagnostics().size(), 3u);
        COMPILER_EXPECT_TRUE(diag.diagnostics()[2].message.find("foo") != std::string::npos);
    }

    {
        // Verify FileID line-map normalization, lookup remapping, and diagnostic file paths.
        compiler::diag::SourceManager sm;
        const uint32_t mainId = sm.addFile("main.cpp", "a\nb\nc\nd\n");
        const uint32_t hdrId  = sm.getOrAddVirtualFile("inc/header.hpp");
        COMPILER_EXPECT_EQ(hdrId, sm.getOrAddVirtualFile("inc/header.hpp"));
        COMPILER_EXPECT_EQ(sm.filePath(hdrId), std::string_view("inc/header.hpp"));
        COMPILER_EXPECT_EQ(sm.filePath(999u), std::string_view(""));

        // Deliberately unsorted entries with a duplicate physical line; last entry wins.
        sm.setLineMap(mainId,
            {
                { 3u, hdrId, 42u },
                { 1u, mainId, 10u },
                { 3u, hdrId, 50u },
                { 0u, mainId, 0u },
            });
        const auto l1 = sm.resolveLocation(mainId, 0u);
        COMPILER_EXPECT_EQ(l1.fileId, mainId);
        COMPILER_EXPECT_EQ(l1.line, 1u);
        const auto l2 = sm.resolveLocation(mainId, 2u);
        COMPILER_EXPECT_EQ(l2.fileId, mainId);
        COMPILER_EXPECT_EQ(l2.line, 2u);
        const auto l3 = sm.resolveLocation(mainId, 4u);
        COMPILER_EXPECT_EQ(l3.fileId, hdrId);
        COMPILER_EXPECT_EQ(l3.line, 50u);
        const auto l4 = sm.resolveLocation(mainId, 6u);
        COMPILER_EXPECT_EQ(l4.fileId, hdrId);
        COMPILER_EXPECT_EQ(l4.line, 51u);

        compiler::diag::DiagnosticsEngine diag;
        diag.setSourceManager(&sm);
        diag.emitError(compiler::diag::DiagnosticId::UndeclaredIdentifier, l3, "sym");
        COMPILER_EXPECT_EQ(diag.diagnostics().size(), 1u);
        COMPILER_EXPECT_EQ(diag.diagnostics()[0].filePath, std::string("inc/header.hpp"));
    }

    return 0;
}
