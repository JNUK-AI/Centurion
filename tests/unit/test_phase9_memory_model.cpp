/**
 * @file test_phase9_memory_model.cpp
 * @brief Phase 9 TDD tests for C++23 memory model and x86-64 atomic lowering.
 * @verifies REQ-CPP23-4.7-01
 */

#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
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
 * @brief Run objdump -d -M intel on an ELF64 relocatable object.
 * @param objBytes Relocatable ELF64 object bytes.
 * @param tag Unique suffix for temporary file.
 * @return Disassembly text.
 */
std::string objdumpIntel(const std::vector<uint8_t>& objBytes, const std::string& tag)
{
    const std::filesystem::path tmpObj
        = std::filesystem::temp_directory_path() / ("ccc_p9_" + tag + "_" + std::to_string(::getpid()) + ".o");
    if (!compiler::x64::ELF64Writer::writeToFile(tmpObj.string(), objBytes, false)) {
        return "";
    }
    const std::string out = captureCommandOutput("objdump -d -M intel " + tmpObj.string() + " 2>&1");
    std::error_code ec;
    std::filesystem::remove(tmpObj, ec);
    return out;
}

/**
 * @brief Execute a standalone ELF64 binary and return its exit code.
 * @param elfBytes Standalone ELF64 executable bytes.
 * @param tag Unique suffix for temporary file.
 * @return Process exit status code, or -1 on abnormal termination.
 */
int runElf(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_p9_" + tag + "_" + std::to_string(::getpid()));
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

} // namespace

int main()
{
    // 1. Directly encode all memory-model atomic instructions and verify objdump output.
    {
        compiler::x64::X64Module mir;
        compiler::x64::X64Function fn;
        fn.symbolName = "atomic_enc_audit";
        fn.hasBody    = true;
        fn.instructions.push_back(compiler::x64::X64Instruction { compiler::x64::X64Mnemonic::Lfence,
            compiler::x64::X64Width::Bits64, {}, {}, {}, compiler::x64::RelocationKind::None });
        fn.instructions.push_back(compiler::x64::X64Instruction { compiler::x64::X64Mnemonic::Sfence,
            compiler::x64::X64Width::Bits64, {}, {}, {}, compiler::x64::RelocationKind::None });
        fn.instructions.push_back(compiler::x64::X64Instruction { compiler::x64::X64Mnemonic::Mfence,
            compiler::x64::X64Width::Bits64, {}, {}, {}, compiler::x64::RelocationKind::None });
        fn.instructions.push_back(compiler::x64::X64Instruction { compiler::x64::X64Mnemonic::Xchg,
            compiler::x64::X64Width::Bits64, {}, compiler::x64::X64Operand::makeMem(compiler::x64::X64Register::RDI, 0),
            compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::RAX), compiler::x64::RelocationKind::None });
        fn.instructions.push_back(compiler::x64::X64Instruction { compiler::x64::X64Mnemonic::LockXadd,
            compiler::x64::X64Width::Bits32, {}, compiler::x64::X64Operand::makeMem(compiler::x64::X64Register::RDI, 0),
            compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::RAX), compiler::x64::RelocationKind::None });
        fn.instructions.push_back(compiler::x64::X64Instruction { compiler::x64::X64Mnemonic::LockCmpxchg,
            compiler::x64::X64Width::Bits64, {}, compiler::x64::X64Operand::makeMem(compiler::x64::X64Register::RDI, 0),
            compiler::x64::X64Operand::makeReg(compiler::x64::X64Register::RDX), compiler::x64::RelocationKind::None });
        fn.instructions.push_back(compiler::x64::X64Instruction { compiler::x64::X64Mnemonic::LockCmpxchg16b,
            compiler::x64::X64Width::Bits64, {}, compiler::x64::X64Operand::makeMem(compiler::x64::X64Register::RDI, 0),
            {}, compiler::x64::RelocationKind::None });
        fn.instructions.push_back(compiler::x64::X64Instruction { compiler::x64::X64Mnemonic::LockCmpxchg16b,
            compiler::x64::X64Width::Bits64, {}, compiler::x64::X64Operand::makeMem(compiler::x64::X64Register::R10, 0),
            {}, compiler::x64::RelocationKind::None });
        fn.instructions.push_back(compiler::x64::X64Instruction { compiler::x64::X64Mnemonic::Ret,
            compiler::x64::X64Width::Bits64, {}, {}, {}, compiler::x64::RelocationKind::None });
        mir.functions.push_back(std::move(fn));

        compiler::diag::DiagnosticsEngine diag;
        const compiler::x64::EncodedModule encoded = compiler::x64::X64Encoder::encode(mir, diag);
        COMPILER_EXPECT_FALSE(diag.hasErrors());

        const std::vector<uint8_t> objBytes = compiler::x64::ELF64Writer::writeObject(encoded);
        const std::string disasm            = objdumpIntel(objBytes, "enc");
        COMPILER_EXPECT_TRUE(disasm.find("lfence") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("sfence") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("mfence") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("xchg") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("lock xadd") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("lock cmpxchg") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("lock cmpxchg16b") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("[r10]") != std::string::npos);
    }

    // 2. Compile C++23 atomic operations across memory orders 0..5 and verify both runtime and disassembly.
    {
        const std::string src = R"(
int fence_relaxed() {
    __atomic_thread_fence(0);
    return 1;
}
int fence_acquire() {
    __atomic_thread_fence(2);
    return 2;
}
int fence_release() {
    __atomic_thread_fence(3);
    return 3;
}
int fence_seq_cst() {
    __atomic_thread_fence(5);
    return 5;
}
int main() {
    long long v = 10;
    __atomic_store_n(&v, 20, 5);
    long long prev = __atomic_exchange_n(&v, 30, 4);
    if (prev != 20) return 1;
    long long old = __atomic_fetch_add(&v, 5, 5);
    if (old != 30) return 2;
    long long loaded = __atomic_load_n(&v, 5);
    if (loaded != 35) return 3;
    long long expected = 35;
    if (!__atomic_compare_exchange_n(&v, &expected, 42, 0, 5, 2)) return 4;
    if (v != 42) return 5;
    expected = 99;
    if (__atomic_compare_exchange_n(&v, &expected, 100, 0, 5, 2)) return 6;
    if (expected != 42) return 7;
    if (fence_relaxed() != 1) return 8;
    if (fence_acquire() != 2) return 9;
    if (fence_release() != 3) return 10;
    if (fence_seq_cst() != 5) return 11;
    // [atomics.types.operations] Exercise pointer operands and failure write-back.
    unsigned int word = 2, input = 5, output = 0;
    __atomic_load(&word, &output, 2);
    if (output != 2) return 12;
    __atomic_store(&word, &input, 3);
    input = 8;
    __atomic_exchange(&word, &input, &output, 5);
    if (word != 8 || output != 5) return 13;
    if (__atomic_compare_exchange(&word, &output, &input, false, 5, 2)) return 14;
    if (output != 8) return 15;
    input = 9;
    if (!__atomic_compare_exchange(&word, &output, &input, false, 5, 2)) return 16;
    if (word != 9) return 17;
    return 0;
}
)";
        compiler::driver::CompileOptions opts;
        opts.mode         = compiler::target::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.inputPath    = "p9_memmodel.cpp";
        opts.outputKind   = compiler::x64::ELFOutputKind::RelocatableObject;
        compiler::driver::CompilerDriver driver;
        const compiler::driver::CompileResult objRes = driver.compileSource(src, opts);
        COMPILER_EXPECT_TRUE(objRes.success);
        const std::string disasm = objdumpIntel(objRes.elfBytes, "ops");
        COMPILER_EXPECT_TRUE(disasm.find("lfence") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("sfence") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("mfence") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("lock xadd") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("lock cmpxchg") != std::string::npos);
        COMPILER_EXPECT_TRUE(disasm.find("xchg") != std::string::npos);

        // Relaxed fence function must not emit any hardware fence instruction.
        const size_t relPos = disasm.find("fence_relaxed");
        const size_t acqPos = disasm.find("fence_acquire");
        COMPILER_EXPECT_TRUE(relPos != std::string::npos && acqPos != std::string::npos && relPos < acqPos);
        const std::string relSlice = disasm.substr(relPos, acqPos - relPos);
        COMPILER_EXPECT_TRUE(relSlice.find("mfence") == std::string::npos);
        COMPILER_EXPECT_TRUE(relSlice.find("lfence") == std::string::npos);
        COMPILER_EXPECT_TRUE(relSlice.find("sfence") == std::string::npos);

        opts.outputKind                              = compiler::x64::ELFOutputKind::StaticExecutable;
        const compiler::driver::CompileResult exeRes = driver.compileSource(src, opts);
        COMPILER_EXPECT_TRUE(exeRes.success);
        COMPILER_EXPECT_EQ(runElf(exeRes.elfBytes, "ops_run"), 0);
    }

    return 0;
}
