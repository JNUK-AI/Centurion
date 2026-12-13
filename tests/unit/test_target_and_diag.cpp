/**
 * @file test_target_and_diag.cpp
 * @brief TDD unit tests for TargetInfo, DataLayout, SourceManager, and DiagnosticsEngine.
 */

#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/target/TargetInfo.hpp"

int main()
{
    {
        auto kernel = compiler::TargetInfo::forPosixOSKernel();
        COMPILER_EXPECT_EQ(kernel.triple, std::string("x86_64-unknown-posixos"));
        COMPILER_EXPECT_TRUE(kernel.isKernelMode());
        COMPILER_EXPECT_TRUE(kernel.isFreestanding);
        COMPILER_EXPECT_TRUE(kernel.disableRedZone);
        COMPILER_EXPECT_TRUE(kernel.codeModel == compiler::CodeModel::Kernel);
        COMPILER_EXPECT_TRUE(kernel.noExceptions);
        COMPILER_EXPECT_TRUE(kernel.noRtti);
        COMPILER_EXPECT_EQ(kernel.layout.pointerSizeBytes, 8);
        COMPILER_EXPECT_EQ(kernel.layout.intSizeBytes, 4);
        COMPILER_EXPECT_EQ(kernel.layout.longSizeBytes, 8);
        COMPILER_EXPECT_EQ(kernel.layout.stackAlignBytes, 16);
        COMPILER_EXPECT_EQ(kernel.layout.redZoneBytes, 0);
    }

    {
        auto user = compiler::TargetInfo::forPosixOSUserspace();
        COMPILER_EXPECT_EQ(user.triple, std::string("x86_64-unknown-posixos"));
        COMPILER_EXPECT_FALSE(user.isKernelMode());
        COMPILER_EXPECT_FALSE(user.isFreestanding);
        COMPILER_EXPECT_FALSE(user.disableRedZone);
        COMPILER_EXPECT_TRUE(user.codeModel == compiler::CodeModel::Small);
        COMPILER_EXPECT_EQ(user.layout.redZoneBytes, 128);
    }

    {
        compiler::SourceManager sm;
        const uint32_t fid = sm.addFile("kernel.cpp", "int main() {\n    return 0;\n}\n");
        COMPILER_EXPECT_EQ(fid, 1u);
        COMPILER_EXPECT_EQ(sm.fileCount(), 1u);
        const auto locLine1 = sm.resolveLocation(fid, 4);
        COMPILER_EXPECT_TRUE(locLine1.isValid());
        COMPILER_EXPECT_EQ(locLine1.line, 1u);
        COMPILER_EXPECT_EQ(locLine1.column, 5u);

        const auto locLine2 = sm.resolveLocation(fid, 17);
        COMPILER_EXPECT_EQ(locLine2.line, 2u);
        COMPILER_EXPECT_EQ(locLine2.column, 5u);
    }

    {
        compiler::DiagnosticsEngine diag;
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        compiler::SourceLocation loc { 1, 0, 1, 1 };
        diag.emitError(compiler::DiagnosticId::UndeclaredIdentifier, loc, "foo");
        COMPILER_EXPECT_TRUE(diag.hasErrors());
        COMPILER_EXPECT_EQ(diag.errorCount(), 1u);
        COMPILER_EXPECT_EQ(diag.diagnostics().size(), 1u);
        COMPILER_EXPECT_TRUE(diag.diagnostics()[0].message.find("foo") != std::string::npos);
    }

    return 0;
}
