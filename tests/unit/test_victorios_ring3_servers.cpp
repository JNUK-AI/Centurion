/**
 * @file test_victorios_ring3_servers.cpp
 * @brief Unit tests for VictoriOS Ring-3 PIE server support in Centurion.
 */
#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/hir/ABIInfo.hpp"
#include "compiler/hir/HIR.hpp"
#include "compiler/lex/Lexer.hpp"
#include "compiler/parse/ASTDecl.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/sema/Sema.hpp"
#include "compiler/ssa/SSA.hpp"
#include "compiler/ssa/SSAOptimizer.hpp"
#include "compiler/target/TargetInfo.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

int runProcess(const std::vector<std::string>& args)
{
    if (args.empty()) {
        return -1;
    }
    std::vector<std::string> mutableArgs = args;
    std::vector<char*> argv;
    argv.reserve(mutableArgs.size() + 1u);
    for (std::string& item : mutableArgs) {
        argv.push_back(item.data());
    }
    argv.push_back(nullptr);
    const pid_t pid = ::fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }
    int status = 0;
    if (::waitpid(pid, &status, 0) < 0) {
        return -1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

int runElfBytes(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path exePath = std::filesystem::temp_directory_path() / ("centurion_" + tag);
    {
        std::ofstream ofs(exePath, std::ios::binary | std::ios::trunc);
        ofs.write(reinterpret_cast<const char*>(elfBytes.data()), static_cast<std::streamsize>(elfBytes.size()));
    }
    if (::chmod(exePath.c_str(), 0755) != 0) {
        return -1;
    }
    const int rc = runProcess({ exePath.string() });
    std::error_code ec;
    std::filesystem::remove(exePath, ec);
    return rc;
}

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

/**
 * @brief Verify concept-constrained class templates with concrete NTTPs and canonical record refresh.
 * @return Zero on success, non-zero on failure.
 * @verifies REQ-CPP23-13.8-03-L01
 * @verifies REQ-CPP23-13.8-03-L02
 */
int testPhase2ConstrainedClassNttpAndCanonicalRefresh()
{
    const std::string okSrc = R"cpp(
        using size_t = unsigned long;
        template <typename D>
        concept BlockDev = requires(D d) {
            { d.sectorSize() } -> size_t;
        };
        struct MockDev {
            size_t sectorSize() const { return 7UL; }
        };
        template <BlockDev Dev, size_t kSlots = 64UL>
        struct CachedDev {
            Dev inner {};
            size_t slots { kSlots };
            size_t sectorSize() const { return inner.sectorSize() + slots; }
        };
        template <BlockDev Dev>
        struct MiniFs {
            Dev dev {};
            size_t probe() const { return dev.sectorSize(); }
        };
        template <typename D, size_t N>
        struct Wrapper {
            CachedDev<D, N> cached {};
            size_t total() const { return cached.sectorSize(); }
        };
        struct State {
            MiniFs<CachedDev<MockDev, 256UL>> fs {};
            Wrapper<MockDev, 16UL> wrap {};
        };
        int main() {
            State s {};
            return ((s.fs.probe() == 263UL) && (s.wrap.total() == 23UL)) ? 0 : 1;
        }
    )cpp";

    compiler::driver::CompileOptions opts;
    opts.mode         = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple = "x86_64-unknown-linux-gnu";
    opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel     = compiler::target::OptLevel::O2;

    const compiler::driver::CompileResult okRes = compiler::driver::CompilerDriver::compileSource(okSrc, opts);
    COMPILER_EXPECT_TRUE(okRes.success);
    COMPILER_EXPECT_EQ(runElfBytes(okRes.elfBytes, "ring3_p2_nttp"), 0);

    const std::string badSrc                     = R"cpp(
        using size_t = unsigned long;
        template <typename D>
        concept BlockDev = requires(D d) {
            { d.sectorSize() } -> size_t;
        };
        struct BadDev {
            int unrelated { 0 };
        };
        template <BlockDev Dev, size_t kSlots = 64UL>
        struct CachedDev {
            Dev inner {};
            size_t slots { kSlots };
        };
        int main() {
            CachedDev<BadDev, 16UL> bad {};
            return static_cast<int>(bad.slots);
        }
    )cpp";
    const compiler::driver::CompileResult badRes = compiler::driver::CompilerDriver::compileSource(badSrc, opts);
    COMPILER_EXPECT_FALSE(badRes.success);
    return 0;
}

bool lowerSourceToHir(const std::string& src, compiler::hir::HIRModule& outHir)
{
    compiler::diag::SourceManager sm;
    compiler::diag::DiagnosticsEngine diag;
    const uint32_t fid = sm.addFile("phase3.cpp", src);
    compiler::lex::Lexer lexer(sm, diag, fid);
    const std::vector<compiler::lex::Token> tokens = lexer.tokenize();
    compiler::parse::ASTContext ctx;
    compiler::parse::Parser parser(tokens, ctx, diag);
    compiler::parse::TranslationUnit* tu = parser.parseTranslationUnit();
    if ((tu == nullptr) || diag.hasErrors()) {
        return false;
    }
    const compiler::target::TargetInfo target = compiler::target::TargetInfo::forVictoriosUserspace();
    compiler::sema::Sema sema(target, diag);
    if (!sema.analyze(tu) || diag.hasErrors()) {
        return false;
    }
    const compiler::hir::ABIInfo abi(target);
    outHir = compiler::hir::HIRLowerer::lower(*tu, abi);
    return true;
}

const compiler::hir::HIRGlobal* findHirGlobalSubstr(
    const compiler::hir::HIRModule& hir, const std::string& partA, const std::string& partB)
{
    for (const compiler::hir::HIRGlobal& g : hir.globals) {
        if ((g.symbolName.find(partA) != std::string::npos) && (g.symbolName.find(partB) != std::string::npos)) {
            return &g;
        }
    }
    return nullptr;
}

const compiler::hir::HIRFunction* findHirFuncSubstr(const compiler::hir::HIRModule& hir, const std::string& part)
{
    for (const compiler::hir::HIRFunction& fn : hir.functions) {
        if (fn.symbolName.find(part) != std::string::npos) {
            return &fn;
        }
    }
    return nullptr;
}

const compiler::ssa::SSAFunction* findSsaFuncSubstr(const compiler::ssa::SSAModule& ssa, const std::string& part)
{
    for (const compiler::ssa::SSAFunction& fn : ssa.functions) {
        if (fn.symbolName.find(part) != std::string::npos) {
            return &fn;
        }
    }
    return nullptr;
}

bool ssaFuncHasAnyCall(const compiler::ssa::SSAFunction& fn)
{
    for (const compiler::ssa::SSABasicBlock& bb : fn.blocks) {
        for (const compiler::ssa::SSAInstruction& inst : bb.instructions) {
            if (inst.opcode == compiler::ssa::SSAOpcode::Call) {
                return true;
            }
        }
    }
    return false;
}

/**
 * @brief Verify weak-function static local COMDAT linkage and HIR noStackProtector propagation.
 * @return Zero on success, non-zero on failure.
 * @verifies REQ-ITAN-3.3.2-02-L01
 * @verifies REQ-ITAN-3.3.2-02-L02
 * @verifies REQ-ITAN-3.3.2-02-L03
 */
int testPhase3WeakFunctionStaticLocalComdat()
{
    const std::string src = R"cpp(
        extern "C" __attribute__((weak)) const char* weakMsg() {
            static const char kMsg[] = "weak";
            return kMsg;
        }
        extern "C" __attribute__((weak)) int weakDyn(int x) {
            static int cached = x + 1;
            return cached;
        }
        static const char* localFn() {
            static const char kLoc[] = "loc";
            return kLoc;
        }
        __attribute__((no_stack_protector)) void noSpFn() {}
        void normalFn() {}
        extern "C" const char* useLocal() { return localFn(); }
    )cpp";

    compiler::hir::HIRModule hir;
    COMPILER_EXPECT_TRUE(lowerSourceToHir(src, hir));

    const compiler::hir::HIRGlobal* weakKMsg = findHirGlobalSubstr(hir, "weakMsg", "kMsg");
    COMPILER_EXPECT_TRUE(weakKMsg != nullptr);
    COMPILER_EXPECT_TRUE(weakKMsg->isWeak);
    COMPILER_EXPECT_FALSE(weakKMsg->comdatGroup.empty());
    COMPILER_EXPECT_FALSE(weakKMsg->isLocal);

    const compiler::hir::HIRGlobal* weakCached = findHirGlobalSubstr(hir, "ZZweakDyn", "cached");
    const compiler::hir::HIRGlobal* weakGuard  = findHirGlobalSubstr(hir, "ZGVZweakDyn", "cached");
    COMPILER_EXPECT_TRUE(weakCached != nullptr);
    COMPILER_EXPECT_TRUE(weakCached->isWeak && !weakCached->comdatGroup.empty() && !weakCached->isLocal);
    COMPILER_EXPECT_TRUE(weakGuard != nullptr);
    COMPILER_EXPECT_TRUE(weakGuard->isWeak && !weakGuard->comdatGroup.empty() && !weakGuard->isLocal);

    const compiler::hir::HIRGlobal* localKLoc = findHirGlobalSubstr(hir, "localFn", "kLoc");
    COMPILER_EXPECT_TRUE(localKLoc != nullptr);
    COMPILER_EXPECT_FALSE(localKLoc->isWeak);
    COMPILER_EXPECT_TRUE(localKLoc->comdatGroup.empty());
    COMPILER_EXPECT_TRUE(localKLoc->isLocal);

    const compiler::hir::HIRFunction* noSpFn   = findHirFuncSubstr(hir, "noSpFn");
    const compiler::hir::HIRFunction* normalFn = findHirFuncSubstr(hir, "normalFn");
    COMPILER_EXPECT_TRUE((noSpFn != nullptr) && noSpFn->noStackProtector);
    COMPILER_EXPECT_TRUE((normalFn != nullptr) && !normalFn->noStackProtector);
    return 0;
}

/**
 * @brief Verify SSA noStackProtector propagation and cross-attribute inline rejection.
 * @return Zero on success, non-zero on failure.
 * @verifies REQ-ARCH-SSA-02-L01
 * @verifies REQ-ARCH-SSA-02-L02
 * @verifies REQ-ARCH-SSA-02-L03
 */
int testPhase3SsaAttributeAndCrossAttrInlineRejection()
{
    const std::string src = R"cpp(
        __attribute__((no_stack_protector)) inline int noSpLeaf(int x) { return x + 7; }
        inline int normalLeaf(int x) { return x + 3; }
        int normalCallsNoSp(int x) { return noSpLeaf(x); }
        __attribute__((no_stack_protector)) int noSpCallsNormal(int x) { return normalLeaf(x); }
        __attribute__((no_stack_protector)) int noSpCallsNoSp(int x) { return noSpLeaf(x); }
        int normalCallsNormal(int x) { return normalLeaf(x); }
    )cpp";

    compiler::hir::HIRModule hir;
    COMPILER_EXPECT_TRUE(lowerSourceToHir(src, hir));
    compiler::ssa::SSAModule ssa = compiler::ssa::SSABuilder::build(hir);

    COMPILER_EXPECT_TRUE(findSsaFuncSubstr(ssa, "noSpLeaf") != nullptr);
    COMPILER_EXPECT_TRUE(findSsaFuncSubstr(ssa, "noSpLeaf")->noStackProtector);
    COMPILER_EXPECT_TRUE(findSsaFuncSubstr(ssa, "noSpCallsNormal")->noStackProtector);
    COMPILER_EXPECT_TRUE(findSsaFuncSubstr(ssa, "noSpCallsNoSp")->noStackProtector);
    COMPILER_EXPECT_FALSE(findSsaFuncSubstr(ssa, "normalLeaf")->noStackProtector);
    COMPILER_EXPECT_FALSE(findSsaFuncSubstr(ssa, "normalCallsNoSp")->noStackProtector);
    COMPILER_EXPECT_FALSE(findSsaFuncSubstr(ssa, "normalCallsNormal")->noStackProtector);

    (void)compiler::ssa::SSAOptimizer::optimize(ssa, compiler::target::OptLevel::O2);
    COMPILER_EXPECT_TRUE(ssaFuncHasAnyCall(*findSsaFuncSubstr(ssa, "normalCallsNoSp")));
    COMPILER_EXPECT_TRUE(ssaFuncHasAnyCall(*findSsaFuncSubstr(ssa, "noSpCallsNormal")));
    COMPILER_EXPECT_FALSE(ssaFuncHasAnyCall(*findSsaFuncSubstr(ssa, "noSpCallsNoSp")));
    COMPILER_EXPECT_FALSE(ssaFuncHasAnyCall(*findSsaFuncSubstr(ssa, "normalCallsNormal")));
    return 0;
}

} // namespace

/**
 * @brief Execute Stage 2 Phase 001 through Phase 003 Ring-3 server unit tests.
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
    if (testPhase2ConstrainedClassNttpAndCanonicalRefresh() != 0) {
        return 1;
    }
    if (testPhase3WeakFunctionStaticLocalComdat() != 0) {
        return 1;
    }
    if (testPhase3SsaAttributeAndCrossAttrInlineRejection() != 0) {
        return 1;
    }
    return 0;
}
