/**
 * @file test_stage4_x64_backend.cpp
 * @brief TDD unit, ELF64, objdump, and runtime tests for Stage 4 Milestone 4.4 x86-64 backend and toolchain.
 * @verifies REQ-SDM-2.2-01
 * @verifies REQ-SYSV-3.2.2-02
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/x64/ELF64Writer.hpp"
#include "compiler/x64/X64Encoder.hpp"
#include "compiler/x64/X64Machine.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

/**
 * @brief Run a shell command and capture its combined stdout/stderr output.
 * @param cmd Shell command string.
 * @return Captured output text.
 */
std::string captureCommandOutput(const std::string& cmd)
{
    std::string out;
    FILE* pipe = ::popen(cmd.c_str(), "r");
    if (pipe == nullptr) {
        return out;
    }
    char buf[512];
    while (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
        out.append(buf);
    }
    ::pclose(pipe);
    return out;
}

/**
 * @brief Execute a compiled ELF64 binary and return its exit code.
 * @param elfBytes Standalone ELF64 executable byte buffer.
 * @param tag Unique suffix for temporary executable filename.
 * @return Process exit status code, or -1 on abnormal termination.
 */
int runElf(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_m44_" + tag + "_" + std::to_string(::getpid()));
    if (!compiler::x64::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
        return -1;
    }
    const int status = std::system(tmpExe.string().c_str());
    std::error_code ec;
    std::filesystem::remove(tmpExe, ec);
    if (status < 0 || !WIFEXITED(status)) {
        return -1;
    }
    return WEXITSTATUS(status);
}

/**
 * @brief Run objdump -d -M intel on an ELF64 relocatable object and return disassembly.
 * @param objBytes Relocatable ELF64 object bytes.
 * @param tag Unique suffix for temporary file.
 * @return Disassembly text.
 */
std::string objdumpIntel(const std::vector<uint8_t>& objBytes, const std::string& tag)
{
    const std::filesystem::path tmpObj
        = std::filesystem::temp_directory_path() / ("ccc_m44_" + tag + "_" + std::to_string(::getpid()) + ".o");
    if (!compiler::x64::ELF64Writer::writeToFile(tmpObj.string(), objBytes, false)) {
        return "";
    }
    const std::string out = captureCommandOutput("objdump -d -M intel " + tmpObj.string() + " 2>&1");
    std::error_code ec;
    std::filesystem::remove(tmpObj, ec);
    return out;
}

/**
 * @brief Run readelf with given flags on an ELF64 byte buffer.
 * @param elfBytes ELF64 object or shared library bytes.
 * @param flags Readelf command flags.
 * @param tag Unique suffix for temporary file.
 * @return Captured readelf output.
 */
std::string runReadelf(const std::vector<uint8_t>& elfBytes, const std::string& flags, const std::string& tag)
{
    const std::filesystem::path tmpFile
        = std::filesystem::temp_directory_path() / ("ccc_m44_" + tag + "_" + std::to_string(::getpid()) + ".elf");
    if (!compiler::x64::ELF64Writer::writeToFile(tmpFile.string(), elfBytes, false)) {
        return "";
    }
    const std::string out = captureCommandOutput("readelf " + flags + " " + tmpFile.string() + " 2>&1");
    std::error_code ec;
    std::filesystem::remove(tmpFile, ec);
    return out;
}

/**
 * @brief Link an ELF64 relocatable object with host g++ and run it.
 * @param objBytes Relocatable ELF64 object bytes.
 * @param tag Unique suffix for temporary files.
 * @return Process exit status code, or -1 on link or execution failure.
 */
int linkAndRunWithHost(const std::vector<uint8_t>& objBytes, const std::string& tag)
{
    const std::filesystem::path tmpObj
        = std::filesystem::temp_directory_path() / ("ccc_m44_" + tag + "_" + std::to_string(::getpid()) + ".o");
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_m44_" + tag + "_" + std::to_string(::getpid()) + ".out");
    if (!compiler::x64::ELF64Writer::writeToFile(tmpObj.string(), objBytes, false)) {
        return -1;
    }
    const std::string cmd
        = std::string("g++ -no-pie ") + tmpObj.string() + " " + COMPILER_RUNTIME_OBJ_PATH + " -o " + tmpExe.string();
    const int linkStatus = std::system(cmd.c_str());
    std::error_code ec;
    std::filesystem::remove(tmpObj, ec);
    if (linkStatus != 0) {
        std::filesystem::remove(tmpExe, ec);
        return -1;
    }
    const int runStatus = std::system(tmpExe.string().c_str());
    std::filesystem::remove(tmpExe, ec);
    if (runStatus < 0 || !WIFEXITED(runStatus)) {
        return -1;
    }
    return WEXITSTATUS(runStatus);
}

} // namespace

int main()
{
    // 1. x86-64 Atomic builtins and memory fences with objdump -d -M intel verification.
    {
        const std::string src = R"cpp(
            int main() {
                long long v = 10;
                __atomic_store_n(&v, 20, __ATOMIC_RELEASE);
                long long prev = __atomic_exchange_n(&v, 25, __ATOMIC_ACQ_REL);
                long long old_add = __atomic_fetch_add(&v, 15, __ATOMIC_SEQ_CST);
                long long old_sub = __atomic_fetch_sub(&v, 5, __ATOMIC_SEQ_CST);
                long long expected = 35;
                bool ok1 = __atomic_compare_exchange_n(&v, &expected, 42, false, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED);
                long long bad_exp = 99;
                bool ok2 = __atomic_compare_exchange_n(&v, &bad_exp, 77, false, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED);
                __atomic_thread_fence(__ATOMIC_ACQUIRE);
                __atomic_thread_fence(__ATOMIC_RELEASE);
                __atomic_thread_fence(__ATOMIC_SEQ_CST);
                long long final_v = __atomic_load_n(&v, __ATOMIC_ACQUIRE);
                if (prev != 20 || old_add != 25 || old_sub != 40 || !ok1 || ok2 || bad_exp != 42) {
                    return 1;
                }
                return static_cast<int>(final_v);
            }
        )cpp";

        compiler::driver::CompileOptions exeOpts;
        exeOpts.mode                                 = compiler::target::TargetMode::HostedUserspace;
        exeOpts.targetTriple                         = "x86_64-unknown-linux-gnu";
        exeOpts.outputKind                           = compiler::x64::ELFOutputKind::StaticExecutable;
        exeOpts.optLevel                             = compiler::target::OptLevel::O1;
        const compiler::driver::CompileResult exeRes = compiler::driver::CompilerDriver::compileSource(src, exeOpts);
        COMPILER_EXPECT_TRUE(exeRes.success);
        COMPILER_EXPECT_EQ(runElf(exeRes.elfBytes, "atomics_exe"), 42);

        compiler::driver::CompileOptions objOpts     = exeOpts;
        objOpts.outputKind                           = compiler::x64::ELFOutputKind::RelocatableObject;
        const compiler::driver::CompileResult objRes = compiler::driver::CompilerDriver::compileSource(src, objOpts);
        COMPILER_EXPECT_TRUE(objRes.success);
        const std::string disasm = objdumpIntel(objRes.elfBytes, "atomics_obj");
        COMPILER_EXPECT_TRUE(disasm.find("(bad)") == std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("lock cmpxchg") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("lock xadd") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("xchg") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("mfence") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("lfence") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("sfence") != std::string::npos);
    }

    // 2. FS:-relative TLS (thread_local) + R_X86_64_TPOFF32 + .tdata/.tbss verification.
    {
        const std::string src = R"cpp(
            thread_local int g_tls_init = 17;
            thread_local int g_tls_bss = 0;

            int main() {
                g_tls_bss = 25;
                return g_tls_init + g_tls_bss;
            }
        )cpp";
        compiler::driver::CompileOptions opts;
        opts.mode                                 = compiler::target::TargetMode::HostedUserspace;
        opts.targetTriple                         = "x86_64-unknown-linux-gnu";
        opts.outputKind                           = compiler::x64::ELFOutputKind::RelocatableObject;
        opts.optLevel                             = compiler::target::OptLevel::O1;
        const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(src, opts);
        COMPILER_EXPECT_TRUE(res.success);

        const std::string re = runReadelf(res.elfBytes, "-S -s -r", "tls_elf");
        COMPILER_EXPECT_TRUE(re.find(".tdata") != std::string::npos);
        COMPILER_EXPECT_TRUE(re.find(".tbss") != std::string::npos);
        COMPILER_EXPECT_TRUE(re.find("TLS") != std::string::npos);
        COMPILER_EXPECT_TRUE(re.find("R_X86_64_TPOFF32") != std::string::npos);

        const std::string disasm = objdumpIntel(res.elfBytes, "tls_disasm");
        COMPILER_EXPECT_TRUE(disasm.find("(bad)") == std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("fs:") != std::string::npos);

        COMPILER_EXPECT_EQ(linkAndRunWithHost(res.elfBytes, "tls_host"), 42);
    }

    // 3. Linear-scan register allocator + MIRVerifier invariants (-mno-red-zone & -mcmodel=kernel).
    {
        const std::string src = R"cpp(
            int compute_pressure(int seed) {
                int v0 = seed + 1;
                int v1 = v0 + 1;
                int v2 = v1 + 1;
                int v3 = v2 + 1;
                int v4 = v3 + 1;
                int v5 = v4 + 1;
                int v6 = v5 + 1;
                int v7 = v6 + 1;
                int sum = 0;
                for (int i = 0; i < 3; ++i) {
                    sum = sum + (v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7) - 36;
                }
                return sum + 18;
            }

            int main() {
                return compute_pressure(1);
            }
        )cpp";
        compiler::driver::CompileOptions hostedOpts;
        hostedOpts.mode                           = compiler::target::TargetMode::HostedUserspace;
        hostedOpts.targetTriple                   = "x86_64-unknown-linux-gnu";
        hostedOpts.outputKind                     = compiler::x64::ELFOutputKind::StaticExecutable;
        hostedOpts.disableRedZone                 = true;
        hostedOpts.optLevel                       = compiler::target::OptLevel::O2;
        const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(src, hostedOpts);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "regalloc_o2"), 42);

        compiler::driver::CompileOptions kernOpts;
        kernOpts.mode                                 = compiler::target::TargetMode::FreestandingKernel;
        kernOpts.outputKind                           = compiler::x64::ELFOutputKind::RelocatableObject;
        kernOpts.disableRedZone                       = true;
        kernOpts.useKernelCodeModel                   = true;
        kernOpts.optLevel                             = compiler::target::OptLevel::O2;
        const compiler::driver::CompileResult kernRes = compiler::driver::CompilerDriver::compileSource(src, kernOpts);
        COMPILER_EXPECT_TRUE(kernRes.success);
        const std::string disasm = objdumpIntel(kernRes.elfBytes, "regalloc_kern");
        COMPILER_EXPECT_TRUE(disasm.find("(bad)") == std::string::npos);
        const bool usesCalleeSaved = disasm.find("rbx") != std::string::npos || disasm.find("r12") != std::string::npos
            || disasm.find("r13") != std::string::npos || disasm.find("r14") != std::string::npos
            || disasm.find("r15") != std::string::npos;
        COMPILER_EXPECT_TRUE(usesCalleeSaved);
    }

    // 4. x87 80-bit long double instruction encodings verified via objdump -d -M intel.
    {
        compiler::x64::X64Module mir;
        compiler::x64::X64Function fn;
        fn.symbolName     = "x87_audit";
        fn.hasBody        = true;
        fn.frameSizeBytes = 32u;
        using M           = compiler::x64::X64Mnemonic;
        using Op          = compiler::x64::X64Operand;
        using R           = compiler::x64::X64Register;
        fn.instructions.push_back(compiler::x64::X64Instruction { M::Fild64, compiler::x64::X64Width::Bits64,
            compiler::x64::X64Condition::Equal, Op::makeMem(R::RBP, -8), Op {} });
        fn.instructions.push_back(compiler::x64::X64Instruction { M::Fld80, compiler::x64::X64Width::Bits64,
            compiler::x64::X64Condition::Equal, Op::makeMem(R::RBP, -24), Op {} });
        fn.instructions.push_back(compiler::x64::X64Instruction {
            M::Faddp, compiler::x64::X64Width::Bits64, compiler::x64::X64Condition::Equal, Op {}, Op {} });
        fn.instructions.push_back(compiler::x64::X64Instruction {
            M::Fsubp, compiler::x64::X64Width::Bits64, compiler::x64::X64Condition::Equal, Op {}, Op {} });
        fn.instructions.push_back(compiler::x64::X64Instruction {
            M::Fmulp, compiler::x64::X64Width::Bits64, compiler::x64::X64Condition::Equal, Op {}, Op {} });
        fn.instructions.push_back(compiler::x64::X64Instruction {
            M::Fdivp, compiler::x64::X64Width::Bits64, compiler::x64::X64Condition::Equal, Op {}, Op {} });
        fn.instructions.push_back(compiler::x64::X64Instruction {
            M::Fchs, compiler::x64::X64Width::Bits64, compiler::x64::X64Condition::Equal, Op {}, Op {} });
        fn.instructions.push_back(compiler::x64::X64Instruction {
            M::Fucomip, compiler::x64::X64Width::Bits64, compiler::x64::X64Condition::Equal, Op {}, Op {} });
        fn.instructions.push_back(compiler::x64::X64Instruction { M::Fstp80, compiler::x64::X64Width::Bits64,
            compiler::x64::X64Condition::Equal, Op::makeMem(R::RBP, -24), Op {} });
        fn.instructions.push_back(compiler::x64::X64Instruction { M::Fistp64, compiler::x64::X64Width::Bits64,
            compiler::x64::X64Condition::Equal, Op::makeMem(R::RBP, -8), Op {} });
        fn.instructions.push_back(compiler::x64::X64Instruction {
            M::Ret, compiler::x64::X64Width::Bits64, compiler::x64::X64Condition::Equal, Op {}, Op {} });
        mir.functions.push_back(std::move(fn));

        compiler::diag::DiagnosticsEngine diag;
        const compiler::x64::EncodedModule enc = compiler::x64::X64Encoder::encode(mir, diag);
        COMPILER_EXPECT_TRUE(!diag.hasErrors());
        const std::vector<uint8_t> objBytes = compiler::x64::ELF64Writer::writeObject(enc);
        const std::string disasm            = objdumpIntel(objBytes, "x87_audit");
        COMPILER_EXPECT_TRUE(disasm.find("(bad)") == std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("fild") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("fld") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("faddp") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("fsubp") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("fmulp") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("fdivp") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("fchs") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("fucomip") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("fstp") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("fistp") != std::string::npos);
    }

    // 5. -fPIC & ET_DYN Shared Library (.so) emission.
    {
        const std::string src = R"cpp(
            extern int g_external_bias;
            extern "C" int pic_add(int a, int b) {
                return a + b + g_external_bias;
            }
        )cpp";
        compiler::driver::CompileOptions picObjOpts;
        picObjOpts.mode                              = compiler::target::TargetMode::HostedUserspace;
        picObjOpts.targetTriple                      = "x86_64-unknown-linux-gnu";
        picObjOpts.outputKind                        = compiler::x64::ELFOutputKind::RelocatableObject;
        picObjOpts.isPic                             = true;
        const compiler::driver::CompileResult objRes = compiler::driver::CompilerDriver::compileSource(src, picObjOpts);
        COMPILER_EXPECT_TRUE(objRes.success);
        const std::string rels = runReadelf(objRes.elfBytes, "-r", "pic_rel");
        COMPILER_EXPECT_TRUE(rels.find("R_X86_64_GOTPCREL") != std::string::npos);

        const std::string soSrc = R"cpp(
            static int g_bias = 10;
            extern "C" int pic_calc(int a, int b) {
                return a + b + g_bias;
            }
        )cpp";
        compiler::driver::CompileOptions soOpts;
        soOpts.mode                                 = compiler::target::TargetMode::HostedUserspace;
        soOpts.targetTriple                         = "x86_64-unknown-linux-gnu";
        soOpts.outputKind                           = compiler::x64::ELFOutputKind::SharedLibrary;
        soOpts.isPic                                = true;
        const compiler::driver::CompileResult soRes = compiler::driver::CompilerDriver::compileSource(soSrc, soOpts);
        COMPILER_EXPECT_TRUE(soRes.success);
        const std::string hdr = runReadelf(soRes.elfBytes, "-h", "pic_so");
        COMPILER_EXPECT_TRUE(hdr.find("DYN (Shared object file)") != std::string::npos);
    }

    // 6. DWARF .debug_info (-g) emission & readelf --debug-dump=info verification.
    {
        const std::string src = R"cpp(
            int helper_fn(int x) { return x + 2; }
            int main() { return helper_fn(40); }
        )cpp";
        compiler::driver::CompileOptions dbgOpts;
        dbgOpts.mode                                 = compiler::target::TargetMode::HostedUserspace;
        dbgOpts.targetTriple                         = "x86_64-unknown-linux-gnu";
        dbgOpts.outputKind                           = compiler::x64::ELFOutputKind::RelocatableObject;
        dbgOpts.inputPath                            = "debug_sample.cpp";
        dbgOpts.emitDebugInfo                        = true;
        const compiler::driver::CompileResult dbgRes = compiler::driver::CompilerDriver::compileSource(src, dbgOpts);
        COMPILER_EXPECT_TRUE(dbgRes.success);

        const std::string secs = runReadelf(dbgRes.elfBytes, "-S", "dbg_secs");
        COMPILER_EXPECT_TRUE(secs.find(".debug_info") != std::string::npos);
        COMPILER_EXPECT_TRUE(secs.find(".debug_abbrev") != std::string::npos);
        COMPILER_EXPECT_TRUE(secs.find(".debug_str") != std::string::npos);

        const std::string info = runReadelf(dbgRes.elfBytes, "--debug-dump=info", "dbg_info");
        COMPILER_EXPECT_TRUE(info.find("DW_TAG_compile_unit") != std::string::npos);
        COMPILER_EXPECT_TRUE(info.find("Centurion C++23") != std::string::npos);
        COMPILER_EXPECT_TRUE(info.find("DW_TAG_subprogram") != std::string::npos);
    }

    // 7. Static archive (.a) linking via CompileOptions::extraObjectPaths.
    {
        const std::string libSrc = R"cpp(
            extern "C" int archive_answer() { return 42; }
        )cpp";
        compiler::driver::CompileOptions libOpts;
        libOpts.mode                                 = compiler::target::TargetMode::HostedUserspace;
        libOpts.targetTriple                         = "x86_64-unknown-linux-gnu";
        libOpts.outputKind                           = compiler::x64::ELFOutputKind::RelocatableObject;
        const compiler::driver::CompileResult libRes = compiler::driver::CompilerDriver::compileSource(libSrc, libOpts);
        COMPILER_EXPECT_TRUE(libRes.success);

        const std::filesystem::path tmpDir
            = std::filesystem::temp_directory_path() / ("ccc_m44_ar_" + std::to_string(::getpid()));
        std::filesystem::create_directories(tmpDir);
        const std::filesystem::path libObj = tmpDir / "helper.o";
        const std::filesystem::path libAr  = tmpDir / "libm44helper.a";
        COMPILER_EXPECT_TRUE(compiler::x64::ELF64Writer::writeToFile(libObj.string(), libRes.elfBytes, false));
        const int arStatus = std::system(("ar rcs " + libAr.string() + " " + libObj.string()).c_str());
        COMPILER_EXPECT_EQ(arStatus, 0);

        const std::string appSrc = R"cpp(
            extern "C" int archive_answer();
            int main() { return archive_answer(); }
        )cpp";
        compiler::driver::CompileOptions appOpts;
        appOpts.mode         = compiler::target::TargetMode::HostedUserspace;
        appOpts.targetTriple = "x86_64-unknown-linux-gnu";
        appOpts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
        appOpts.extraObjectPaths.push_back(libAr.string());
        const compiler::driver::CompileResult appRes = compiler::driver::CompilerDriver::compileSource(appSrc, appOpts);
        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
        COMPILER_EXPECT_TRUE(appRes.success);
        COMPILER_EXPECT_EQ(runElf(appRes.elfBytes, "archive_app"), 42);
    }

    return 0;
}
