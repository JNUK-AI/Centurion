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
#include "compiler/x64/MIRVerifier.hpp"
#include "compiler/x64/X64Encoder.hpp"
#include "compiler/x64/X64Machine.hpp"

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

bool lowerSourceToMir(
    const std::string& src, const compiler::target::TargetInfo& target, compiler::x64::X64Module& outMir)
{
    compiler::diag::SourceManager sm;
    compiler::diag::DiagnosticsEngine diag;
    const uint32_t fid = sm.addFile("phase4.cpp", src);
    compiler::lex::Lexer lexer(sm, diag, fid);
    const std::vector<compiler::lex::Token> tokens = lexer.tokenize();
    compiler::parse::ASTContext ctx;
    compiler::parse::Parser parser(tokens, ctx, diag);
    compiler::parse::TranslationUnit* tu = parser.parseTranslationUnit();
    if ((tu == nullptr) || diag.hasErrors()) {
        return false;
    }
    compiler::sema::Sema sema(target, diag);
    if (!sema.analyze(tu) || diag.hasErrors()) {
        return false;
    }
    const compiler::hir::ABIInfo abi(target);
    const compiler::hir::HIRModule hir = compiler::hir::HIRLowerer::lower(*tu, abi);
    compiler::ssa::SSAModule ssa       = compiler::ssa::SSABuilder::build(hir);
    (void)compiler::ssa::SSAOptimizer::optimize(ssa, compiler::target::OptLevel::O2);
    const compiler::x64::X64Machine mach(target);
    outMir = mach.lower(ssa);
    return compiler::x64::MIRVerifier::verify(outMir, target, diag);
}

const compiler::x64::X64Function* findX64FuncSubstr(const compiler::x64::X64Module& mir, const std::string& part)
{
    for (const compiler::x64::X64Function& fn : mir.functions) {
        if (fn.symbolName.find(part) != std::string::npos) {
            return &fn;
        }
    }
    return nullptr;
}

bool containsBytes(const std::vector<uint8_t>& hay, const std::vector<uint8_t>& needle)
{
    if (needle.empty() || (hay.size() < needle.size())) {
        return false;
    }
    for (size_t i = 0U; (i + needle.size()) <= hay.size(); ++i) {
        bool match = true;
        for (size_t j = 0U; j < needle.size(); ++j) {
            if (hay[i + j] != needle[j]) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Verify MovFromFsDisp ordinal, exact byte encoding, and MIRVerifier rejection cases.
 * @return Zero on success, non-zero on failure.
 * @verifies REQ-SYSV-3.2.2-04-L01
 * @verifies REQ-SDM-2.2-04-L01
 * @verifies REQ-SDM-2.2-04-L02
 */
int testPhase4MovFromFsDispEncodingAndMirVerifier()
{
    COMPILER_EXPECT_EQ(static_cast<int>(compiler::x64::X64Mnemonic::MovFromFsDisp), 141);
    const compiler::target::TargetInfo target = compiler::target::TargetInfo::forVictoriosUserspace();

    compiler::x64::X64Module validMir;
    compiler::x64::X64Function fn;
    fn.symbolName     = "fsRead";
    fn.hasBody        = true;
    fn.frameSizeBytes = 16U;
    fn.instructions.push_back(compiler::x64::X64Instruction { compiler::x64::X64Mnemonic::MovFromFsDisp,
        compiler::x64::X64Width::Bits64, {}, compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::R11),
        compiler::x64::X64Operand::makeImm(0x28), compiler::x64::RelocationKind::None });
    validMir.functions.push_back(fn);

    compiler::diag::DiagnosticsEngine diag;
    COMPILER_EXPECT_TRUE(compiler::x64::MIRVerifier::verify(validMir, target, diag));
    const compiler::x64::EncodedModule enc = compiler::x64::X64Encoder::encode(validMir, diag);
    COMPILER_EXPECT_FALSE(diag.hasErrors());
    const std::vector<uint8_t> expected = { 0x64U, 0x4CU, 0x8BU, 0x1CU, 0x25U, 0x28U, 0x00U, 0x00U, 0x00U };
    COMPILER_EXPECT_EQ(enc.textBytes.size(), expected.size());
    COMPILER_EXPECT_TRUE(containsBytes(enc.textBytes, expected));

    compiler::x64::X64Module badCanaryMir      = validMir;
    badCanaryMir.functions[0].noStackProtector = true;
    badCanaryMir.functions[0].hasStackCanary   = true;
    badCanaryMir.functions[0].canaryRbpOffset  = -8;
    compiler::diag::DiagnosticsEngine d1;
    COMPILER_EXPECT_FALSE(compiler::x64::MIRVerifier::verify(badCanaryMir, target, d1));

    compiler::x64::X64Module badWidthMir           = validMir;
    badWidthMir.functions[0].instructions[0].width = compiler::x64::X64Width::Bits32;
    compiler::diag::DiagnosticsEngine d2;
    COMPILER_EXPECT_FALSE(compiler::x64::MIRVerifier::verify(badWidthMir, target, d2));

    compiler::x64::X64Module badRelocMir               = validMir;
    badRelocMir.functions[0].instructions[0].relocKind = compiler::x64::RelocationKind::PC32;
    compiler::diag::DiagnosticsEngine d3;
    COMPILER_EXPECT_FALSE(compiler::x64::MIRVerifier::verify(badRelocMir, target, d3));
    return 0;
}

/**
 * @brief Verify no_stack_protector suppression, -fPIE GOT guard loads, and TLS %fs:0x28 canaries.
 * @return Zero on success, non-zero on failure.
 * @verifies REQ-SYSV-3.2.2-04-L02
 * @verifies REQ-SDM-2.2-04-L01
 */
int testPhase4NoStackProtectorSuppressionAndTlsCanary()
{
    const std::string src = R"cpp(
        __attribute__((no_stack_protector)) void initGuard() {
            char buf[32];
            buf[0] = 1;
        }
        int guardedFn(int v) {
            char buf[32];
            buf[0] = static_cast<char>(v);
            return buf[0];
        }
    )cpp";

    compiler::target::TargetInfo pieTarget = compiler::target::TargetInfo::forVictoriosUserspace();
    pieTarget.stackProtectorStrong         = true;
    pieTarget.stackProtectorGlobalGuard    = true;
    pieTarget.isPic                        = true;
    compiler::x64::X64Module pieMir;
    COMPILER_EXPECT_TRUE(lowerSourceToMir(src, pieTarget, pieMir));

    const compiler::x64::X64Function* pieInit    = findX64FuncSubstr(pieMir, "initGuard");
    const compiler::x64::X64Function* pieGuarded = findX64FuncSubstr(pieMir, "guardedFn");
    COMPILER_EXPECT_TRUE((pieInit != nullptr) && pieInit->noStackProtector && !pieInit->hasStackCanary);
    COMPILER_EXPECT_TRUE((pieGuarded != nullptr) && !pieGuarded->noStackProtector && pieGuarded->hasStackCanary);
    bool hasGotGuard = false;
    bool hasFailCall = false;
    for (const compiler::x64::X64Instruction& inst : pieGuarded->instructions) {
        if ((inst.mnemonic == compiler::x64::X64Mnemonic::LeaRip)
            && (inst.relocKind == compiler::x64::RelocationKind::GotPcRel)
            && (inst.src.symbol == "__stack_chk_guard")) {
            hasGotGuard = true;
        }
        if ((inst.mnemonic == compiler::x64::X64Mnemonic::Call) && (inst.dst.symbol == "__stack_chk_fail")) {
            hasFailCall = true;
        }
    }
    COMPILER_EXPECT_TRUE(hasGotGuard && hasFailCall);

    compiler::target::TargetInfo tlsTarget = compiler::target::TargetInfo::forVictoriosUserspace();
    tlsTarget.stackProtectorStrong         = true;
    tlsTarget.stackProtectorGlobalGuard    = false;
    tlsTarget.stackProtectorTlsGuard       = true;
    compiler::x64::X64Module tlsMir;
    COMPILER_EXPECT_TRUE(lowerSourceToMir(src, tlsTarget, tlsMir));
    const compiler::x64::X64Function* tlsInit    = findX64FuncSubstr(tlsMir, "initGuard");
    const compiler::x64::X64Function* tlsGuarded = findX64FuncSubstr(tlsMir, "guardedFn");
    COMPILER_EXPECT_TRUE((tlsInit != nullptr) && !tlsInit->hasStackCanary);
    COMPILER_EXPECT_TRUE((tlsGuarded != nullptr) && tlsGuarded->hasStackCanary);
    int fsLoadCount = 0;
    for (const compiler::x64::X64Instruction& inst : tlsGuarded->instructions) {
        if ((inst.mnemonic == compiler::x64::X64Mnemonic::MovFromFsDisp) && (inst.src.imm == 0x28)) {
            ++fsLoadCount;
        }
    }
    COMPILER_EXPECT_EQ(fsLoadCount, 2);
    compiler::diag::DiagnosticsEngine encDiag;
    const compiler::x64::EncodedModule enc = compiler::x64::X64Encoder::encode(tlsMir, encDiag);
    COMPILER_EXPECT_FALSE(encDiag.hasErrors());
    COMPILER_EXPECT_TRUE(
        containsBytes(enc.textBytes, { 0x64U, 0x4CU, 0x8BU, 0x1CU, 0x25U, 0x28U, 0x00U, 0x00U, 0x00U }));
    return 0;
}

/**
 * @brief Verify runtime stack-guard mutation inside a no_stack_protector function.
 * @return Zero on success, non-zero on failure.
 * @verifies REQ-SYSV-3.2.2-04-L02
 */
int testPhase4RuntimeGuardMutationNoStackProtector()
{
    const std::string src = R"cpp(
        extern "C" unsigned long __stack_chk_guard = 0x595E9FBD94FDA766UL;
        extern "C" void __stack_chk_fail() { asm volatile("ud2"); }
        __attribute__((no_stack_protector)) inline void seedGuard() {
            char buf[32];
            buf[0] = 7;
            if (buf[0] == 7) {
                __stack_chk_guard = 0xCAFEBABE12345600UL;
            }
        }
        int guardedWork(int v) {
            char buf[32];
            buf[0] = static_cast<char>(v);
            return static_cast<int>(buf[0]);
        }
        __attribute__((no_stack_protector)) int main() {
            seedGuard();
            return (guardedWork(42) == 42) ? 0 : 1;
        }
    )cpp";

    compiler::driver::CompileOptions opts;
    opts.mode                      = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple              = "x86_64-unknown-linux-gnu";
    opts.outputKind                = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel                  = compiler::target::OptLevel::O2;
    opts.stackProtectorStrong      = true;
    opts.stackProtectorGlobalGuard = true;

    const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(src, opts);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_EQ(runElfBytes(res.elfBytes, "ring3_p4_seed_guard"), 0);
    return 0;
}

/**
 * @brief Verify multi-TU weak-function static local COMDAT and PIE linking via ld.lld.
 * @return Zero on success, non-zero on failure.
 * @verifies REQ-CPP23-4.1-06-L01
 * @verifies REQ-CPP23-4.1-06-L02
 */
int testPhase5MultiTuWeakComdatPieLink()
{
    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "centurion_ring3_p5";
    std::filesystem::create_directories(tmpDir);
    const std::string commonHdr = R"cpp(
        extern "C" __attribute__((weak)) unsigned long __stack_chk_guard = 0x595E9FBD94FDA766UL;
        extern "C" __attribute__((weak, noreturn)) void __stack_chk_fail(void) {
            static const char kMsg[] = "smashed";
            (void)kMsg;
            for (;;) { }
        }
        __attribute__((no_stack_protector)) inline void initGuard() {
            __stack_chk_guard = 0xCAFEBABE12345600UL;
        }
    )cpp";
    {
        std::ofstream(tmpDir / "common.hpp") << commonHdr;
        std::ofstream(tmpDir / "tu1.cpp") << "#include \"common.hpp\"\nint helperWork(int v);\n"
                                             "extern \"C\" __attribute__((no_stack_protector)) void serverEntry() {\n"
                                             "initGuard(); volatile int r = helperWork(7); (void)r; for (;;) {} }\n";
        std::ofstream(tmpDir / "tu2.cpp") << "#include \"common.hpp\"\nint helperWork(int v) {\n"
                                             "char buf[32]; buf[0] = static_cast<char>(v); return buf[0]; }\n";
    }
    const std::string ccc   = COMPILER_CCC_BIN_PATH;
    const std::string flags = " -c --target=x86_64-unknown-none-elf -std=c++23 -O2 -ffreestanding -fno-exceptions"
                              " -fno-rtti -fstack-protector-strong -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -fPIE -I "
        + tmpDir.string();
    const std::string o1  = (tmpDir / "tu1.o").string();
    const std::string o2  = (tmpDir / "tu2.o").string();
    const std::string elf = (tmpDir / "server.elf").string();
    COMPILER_EXPECT_EQ(runCmd(ccc + flags + " -o " + o1 + " " + (tmpDir / "tu1.cpp").string()), 0);
    COMPILER_EXPECT_EQ(runCmd(ccc + flags + " -o " + o2 + " " + (tmpDir / "tu2.cpp").string()), 0);
    const std::string ldCmd = "/usr/bin/ld.lld -nostdlib -pie --no-dynamic-linker -Bsymbolic"
                              " -z max-page-size=0x1000 -z separate-code -z relro -z now -e serverEntry -o "
        + elf + " " + o1 + " " + o2;
    COMPILER_EXPECT_EQ(runCmd(ldCmd), 0);
    std::ifstream ifs(elf, std::ios::binary);
    std::vector<uint8_t> hdr(20U, 0U);
    ifs.read(reinterpret_cast<char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));
    COMPILER_EXPECT_EQ(static_cast<size_t>(ifs.gcount()), hdr.size());
    COMPILER_EXPECT_TRUE((hdr[0] == 0x7FU) && (hdr[1] == 'E') && (hdr[2] == 'L') && (hdr[3] == 'F'));
    COMPILER_EXPECT_EQ(hdr[16], static_cast<uint8_t>(3U));
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    return 0;
}

/**
 * @brief Verify non-empty scalar-array NSDMIs initialise correctly in defaulted constructors.
 * @return Zero on success, non-zero on failure.
 * @verifies REQ-CPP23-4.1-06-L01
 */
int testPhase5OmittedArrayNsdmiInDefaultedCtor()
{
    const std::string src = R"cpp(
        using size_t = unsigned long;
        struct S {
            constexpr S() noexcept = default;
            char dir[64] { '/', '\0' };
            int vals[4] { 7, 11 };
            size_t len { 1U };
        };
        int main() {
            S s {};
            if ((s.dir[0] != '/') || (s.dir[1] != '\0') || (s.dir[63] != '\0')) {
                return 1;
            }
            if ((s.vals[0] != 7) || (s.vals[1] != 11) || (s.vals[2] != 0) || (s.vals[3] != 0)) {
                return 2;
            }
            return (s.len == 1U) ? 0 : 3;
        }
    )cpp";

    compiler::driver::CompileOptions opts;
    opts.mode         = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple = "x86_64-unknown-linux-gnu";
    opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel     = compiler::target::OptLevel::O2;

    const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(src, opts);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_EQ(runElfBytes(res.elfBytes, "ring3_p5_array_nsdmi"), 0);
    return 0;
}

/**
 * @brief Check inherited member calls from a lambda with implicit capture of this.
 * @return Zero on success, non-zero on failure.
 * @verifies REQ-CPP23-7.2-01-L11
 * @verifies REQ-CPP23-7.2-01-L12
 */
int testInheritedLambdaCall()
{
    std::string src = R"cpp(
        struct Base {
            int count = 0;
        protected:
            bool accept(int n) { count += n; return count == 7; }
        };
        struct Server : Base {
            int visit() {
                int hits = 0;
                auto callback = [&](int value) {
                    if (accept(value))
                        ++hits;
                };
                callback(3);
                callback(4);
                return hits;
            }
        };
        int main() {
            Server server {};
            return (server.visit() == 1 && server.count == 7) ? 0 : 1;
        }
    )cpp";
    compiler::driver::CompileOptions opts;
    opts.mode                                 = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple                         = "x86_64-unknown-linux-gnu";
    opts.outputKind                           = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel                             = compiler::target::OptLevel::O2;
    const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(src, opts);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_EQ(runElfBytes(res.elfBytes, "ring3_inherited_lambda"), 0);
    src.insert(src.find("accept(value)"), "this->");
    const auto direct = compiler::driver::CompilerDriver::compileSource(src, opts);
    COMPILER_EXPECT_TRUE(direct.success);
    COMPILER_EXPECT_EQ(runElfBytes(direct.elfBytes, "ring3_explicit_lambda"), 0);
    src.replace(src.find("protected:"), 10, "private:");
    const auto denied = compiler::driver::CompilerDriver::compileSource(src, opts);
    COMPILER_EXPECT_TRUE(!denied.success);
    COMPILER_EXPECT_TRUE(!denied.diagnostics.empty());
    COMPILER_EXPECT_TRUE(denied.diagnostics.front().id == compiler::diag::DiagnosticId::AccessViolation);
    return 0;
}

/**
 * @brief Test a nested type from an indirect base with an alias field.
 * @return Zero on success.
 * @verifies REQ-CPP23-13.8-01-L05
 */
int testImportedNestedType()
{
    const std::string src = R"cpp(
        using Count = unsigned long;
        template<class T> struct State {
        protected:
            struct SplitPath { unsigned int parentIno {0U}; char base[128] {}; Count baseLen {0U}; };
        };
        template<class T> struct Dir : State<T> {};
        template<class T> class Fs : public Dir<T> {
            using typename State<T>::SplitPath;
        public:
            int openPath() { SplitPath sp {}; sp.baseLen = 7U; return sp.baseLen == 7U && sp.parentIno == 0U; }
        };
        int main() { Fs<int> fs {}; return fs.openPath() == 1 ? 0 : 1; }
    )cpp";
    compiler::driver::CompileOptions opts;
    opts.mode                                 = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple                         = "x86_64-unknown-linux-gnu";
    opts.outputKind                           = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel                             = compiler::target::OptLevel::O2;
    const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(src, opts);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_EQ(runElfBytes(res.elfBytes, "ring3_nested_type"), 0);
    return 0;
}

/**
 * @brief Verify comma-separated local declarations stay visible in enclosing block, for-init, constexpr, and templates.
 * @return Zero on success, non-zero on failure.
 */
int testCommaSeparatedLocalDecls()
{
    const std::string src = R"cpp(
        struct IpcMessage {
            unsigned long label;
            unsigned long regs[2];
        };
        constexpr int sumConstexpr() {
            IpcMessage a {}, b {};
            a.label = 10UL;
            b.label = 20UL;
            int total = 0;
            for (int i = 0, j = 3; i < j; ++i) {
                total += i;
            }
            return static_cast<int>(a.label + b.label) + total;
        }
        static_assert(sumConstexpr() == 33);
        template <typename T>
        T addPair(T base) {
            T x = base, y = base + static_cast<T>(1);
            return x + y;
        }
        int main() {
            IpcMessage req {}, rep {};
            req.label = 7UL;
            rep.regs[0] = 5UL;
            int forSum = 0;
            for (int i = 0, j = 4; i < j; ++i) {
                forSum += i;
            }
            int tmplVal = addPair<int>(3);
            int total = static_cast<int>(req.label + rep.regs[0]) + forSum + tmplVal + sumConstexpr();
            return (total == (12 + 6 + 7 + 33)) ? 0 : 1;
        }
    )cpp";
    compiler::driver::CompileOptions opts;
    opts.mode                                 = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple                         = "x86_64-unknown-linux-gnu";
    opts.outputKind                           = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel                             = compiler::target::OptLevel::O2;
    const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(src, opts);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_EQ(runElfBytes(res.elfBytes, "ring3_comma_decls"), 0);
    return 0;
}

} // namespace

/**
 * @brief Execute Stage 2 Phase 001 through Phase 005 Ring-3 server unit tests.
 * @return Zero when all tests pass, non-zero otherwise.
 */
int main()
{
    if (testCommaSeparatedLocalDecls() != 0) {
        return 1;
    }
    if (testImportedNestedType() != 0) {
        return 1;
    }
    if (testInheritedLambdaCall() != 0) {
        return 1;
    }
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
    if (testPhase4MovFromFsDispEncodingAndMirVerifier() != 0) {
        return 1;
    }
    if (testPhase4NoStackProtectorSuppressionAndTlsCanary() != 0) {
        return 1;
    }
    if (testPhase4RuntimeGuardMutationNoStackProtector() != 0) {
        return 1;
    }
    if (testPhase5MultiTuWeakComdatPieLink() != 0) {
        return 1;
    }
    if (testPhase5OmittedArrayNsdmiInDefaultedCtor() != 0) {
        return 1;
    }
    return 0;
}
