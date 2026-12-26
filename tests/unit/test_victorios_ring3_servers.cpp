/**
 * @file test_victorios_ring3_servers.cpp
 * @brief Unit tests for VictoriOS Ring-3 PIE server support in Centurion.
 */
#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/lex/Lexer.hpp"
#include "compiler/parse/ASTDecl.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/target/TargetInfo.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/wait.h>
#include <vector>

namespace {

int runCmd(const std::string& cmd)
{
    const int rc = std::system(cmd.c_str());
    return (rc >= 0 && WIFEXITED(rc)) ? WEXITSTATUS(rc) : -1;
}

const compiler::parse::FunctionDecl* findFunction(const compiler::parse::TranslationUnit* tu, const std::string& name)
{
    for (const compiler::parse::FunctionDecl* fn : tu->functions) {
        if ((fn != nullptr) && (fn->name == name)) {
            return fn;
        }
    }
    return nullptr;
}

/**
 * @brief Verify TargetInfo initialises stackProtectorTlsGuard to false across all profiles.
 * @return Zero on success, non-zero on failure.
 * @verifies REQ-SYSV-3.5.1-03-L01
 * @verifies REQ-SYSV-3.5.1-03-L02
 */
int testTargetGuardModeDefaults()
{
    const compiler::target::TargetInfo kernel = compiler::target::TargetInfo::forVictoriosKernel();
    COMPILER_EXPECT_FALSE(kernel.stackProtectorGlobalGuard);
    COMPILER_EXPECT_FALSE(kernel.stackProtectorTlsGuard);

    const compiler::target::TargetInfo user = compiler::target::TargetInfo::forVictoriosUserspace();
    COMPILER_EXPECT_FALSE(user.stackProtectorGlobalGuard);
    COMPILER_EXPECT_FALSE(user.stackProtectorTlsGuard);

    const compiler::target::TargetInfo host = compiler::target::TargetInfo::forLinuxHost();
    COMPILER_EXPECT_FALSE(host.stackProtectorGlobalGuard);
    COMPILER_EXPECT_FALSE(host.stackProtectorTlsGuard);
    return 0;
}

/**
 * @brief Verify CLI acceptance for guard mode flags, -fpie, -fno-pie, and -fno-pic.
 * @return Zero on success, non-zero on failure.
 * @verifies REQ-ARCH-DRV-03-L01
 * @verifies REQ-ARCH-DRV-03-L02
 * @verifies REQ-ARCH-DRV-03-L03
 */
int testDriverGuardModeAndPieFlags()
{
    compiler::driver::CompileOptions opts;
    COMPILER_EXPECT_FALSE(opts.stackProtectorGlobalGuard);
    COMPILER_EXPECT_FALSE(opts.stackProtectorTlsGuard);

    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "centurion_ring3_p1";
    std::filesystem::create_directories(tmpDir);
    const std::filesystem::path srcPath = tmpDir / "sample.cpp";
    const std::filesystem::path objPath = tmpDir / "sample.o";
    {
        std::ofstream ofs(srcPath);
        ofs << "extern \"C\" int ring3Ping(int x) { return x + 1; }\n";
    }

    const std::string ccc                      = COMPILER_CCC_BIN_PATH;
    const std::vector<std::string> invocations = {
        ccc + " -c -ffreestanding -fstack-protector-strong -fpie -o " + objPath.string() + " " + srcPath.string(),
        ccc + " -c -ffreestanding -fstack-protector-strong -mstack-protector-guard=tls -fno-pie -o " + objPath.string()
            + " " + srcPath.string(),
        ccc
            + " -c -ffreestanding -fstack-protector-strong -mstack-protector-guard=tls -mstack-protector-guard=global"
              " -fno-pic -o "
            + objPath.string() + " " + srcPath.string(),
    };
    for (const std::string& cmd : invocations) {
        COMPILER_EXPECT_EQ(runCmd(cmd), 0);
        COMPILER_EXPECT_TRUE(std::filesystem::is_regular_file(objPath));
    }

    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    return 0;
}

/**
 * @brief Verify GNU and standard no_stack_protector attribute parsing without cross-declaration leakage.
 * @return Zero on success, non-zero on failure.
 * @verifies REQ-CPP23-9.12-01-L01
 * @verifies REQ-CPP23-9.12-01-L02
 * @verifies REQ-CPP23-9.12-01-L03
 */
int testParseNoStackProtectorAttrs()
{
    const std::string src = R"cpp(
        __attribute__((no_stack_protector)) void gnuAttr() {}
        void afterGnu() {}
        __attribute__((__no_stack_protector__)) void dunderAttr() {}
        [[gnu::no_stack_protector]] void stdGnuAttr() {}
        [[no_stack_protector]] void stdAttr() {}
        void plainTrailing() __attribute__((no_stack_protector)) {}
        void finalNormal() {}
        struct Guarded {
            __attribute__((no_stack_protector)) void methodAttr() {}
            void normalMethod() {}
        };
    )cpp";

    compiler::diag::SourceManager sm;
    compiler::diag::DiagnosticsEngine diag;
    const uint32_t fid = sm.addFile("attrs.cpp", src);
    compiler::lex::Lexer lexer(sm, diag, fid);
    const std::vector<compiler::lex::Token> tokens = lexer.tokenize();
    compiler::parse::ASTContext ctx;
    compiler::parse::Parser parser(tokens, ctx, diag);
    compiler::parse::TranslationUnit* tu = parser.parseTranslationUnit();

    COMPILER_EXPECT_TRUE(tu != nullptr);
    COMPILER_EXPECT_FALSE(diag.hasErrors());
    const compiler::parse::FunctionDecl* f1 = findFunction(tu, "gnuAttr");
    const compiler::parse::FunctionDecl* f2 = findFunction(tu, "afterGnu");
    const compiler::parse::FunctionDecl* f3 = findFunction(tu, "dunderAttr");
    const compiler::parse::FunctionDecl* f4 = findFunction(tu, "stdGnuAttr");
    const compiler::parse::FunctionDecl* f5 = findFunction(tu, "stdAttr");
    const compiler::parse::FunctionDecl* f6 = findFunction(tu, "plainTrailing");
    const compiler::parse::FunctionDecl* f7 = findFunction(tu, "finalNormal");
    COMPILER_EXPECT_TRUE(f1 != nullptr && f1->noStackProtector);
    COMPILER_EXPECT_TRUE(f2 != nullptr && !f2->noStackProtector);
    COMPILER_EXPECT_TRUE(f3 != nullptr && f3->noStackProtector);
    COMPILER_EXPECT_TRUE(f4 != nullptr && f4->noStackProtector);
    COMPILER_EXPECT_TRUE(f5 != nullptr && f5->noStackProtector);
    COMPILER_EXPECT_TRUE(f6 != nullptr && f6->noStackProtector);
    COMPILER_EXPECT_TRUE(f7 != nullptr && !f7->noStackProtector);

    COMPILER_EXPECT_EQ(tu->structs.size(), static_cast<size_t>(1));
    COMPILER_EXPECT_EQ(tu->structs[0]->methods.size(), static_cast<size_t>(2));
    COMPILER_EXPECT_TRUE(tu->structs[0]->methods[0]->noStackProtector);
    COMPILER_EXPECT_FALSE(tu->structs[0]->methods[1]->noStackProtector);
    return 0;
}

} // namespace

/**
 * @brief Execute Stage 2 Phase 001 Ring-3 server unit tests.
 * @return Zero when all tests pass, non-zero otherwise.
 */
int main()
{
    if (testTargetGuardModeDefaults() != 0) {
        return 1;
    }
    if (testDriverGuardModeAndPieFlags() != 0) {
        return 1;
    }
    if (testParseNoStackProtectorAttrs() != 0) {
        return 1;
    }
    return 0;
}
