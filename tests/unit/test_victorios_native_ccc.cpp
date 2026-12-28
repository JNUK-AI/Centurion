/**
 * @file test_victorios_native_ccc.cpp
 * @brief Unit tests for Stage 5 W^X static executable emission and VictoriOS exit syscalls.
 * @verifies REQ-CPP23-4.1-08
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

/**
 * @brief Read a little-endian unsigned integer from raw ELF bytes.
 * @tparam T Unsigned integer type.
 * @param bytes Source byte buffer.
 * @param offset Byte offset within @p bytes.
 * @return Decoded integer value.
 */
template <typename T> T readLE(const std::vector<uint8_t>& bytes, size_t offset)
{
    uint64_t value = 0u;
    for (size_t idx = 0u; idx < sizeof(T); ++idx) {
        value |= static_cast<uint64_t>(bytes[offset + idx]) << (idx * 8u);
    }
    return static_cast<T>(value);
}

/**
 * @brief Decoded PT_LOAD segment fields for structural assertions.
 */
struct LoadSeg {
    uint32_t flags { 0u };
    uint64_t offset { 0u };
    uint64_t vaddr { 0u };
    uint64_t filesz { 0u };
    uint64_t memsz { 0u };
};

/**
 * @brief Extract all PT_LOAD headers from an ELF64 static executable buffer.
 * @param elf Raw ELF64 byte buffer.
 * @return Vector of decoded PT_LOAD entries.
 */
std::vector<LoadSeg> extractLoadSegments(const std::vector<uint8_t>& elf)
{
    std::vector<LoadSeg> segs;
    const uint64_t phoff     = readLE<uint64_t>(elf, 32u);
    const uint16_t phentsize = readLE<uint16_t>(elf, 54u);
    const uint16_t phnum     = readLE<uint16_t>(elf, 56u);
    for (uint16_t idx = 0u; idx < phnum; ++idx) {
        const size_t base = static_cast<size_t>(phoff) + static_cast<size_t>(idx) * phentsize;
        if (readLE<uint32_t>(elf, base) != 1u) {
            continue;
        }
        LoadSeg seg;
        seg.flags  = readLE<uint32_t>(elf, base + 4u);
        seg.offset = readLE<uint64_t>(elf, base + 8u);
        seg.vaddr  = readLE<uint64_t>(elf, base + 16u);
        seg.filesz = readLE<uint64_t>(elf, base + 32u);
        seg.memsz  = readLE<uint64_t>(elf, base + 40u);
        segs.push_back(seg);
    }
    return segs;
}

/**
 * @brief Verify that the _start stub encodes the expected exit syscall number.
 * @param elf Raw ELF64 static executable buffer.
 * @param expectedSysno Expected immediate loaded into eax before syscall.
 * @return True when the stub matches call + mov edi, eax + mov eax, imm32 + syscall.
 */
bool hasExitSyscallStub(const std::vector<uint8_t>& elf, uint32_t expectedSysno)
{
    const uint64_t entry = readLE<uint64_t>(elf, 24u);
    const size_t off     = static_cast<size_t>(entry - 0x400000u);
    if ((off + 14u) > elf.size()) {
        return false;
    }
    const bool callOk = (elf[off] == 0xE8u);
    const bool movOk  = (elf[off + 5u] == 0x89u) && (elf[off + 6u] == 0xC7u) && (elf[off + 7u] == 0xB8u);
    const bool sysOk  = (elf[off + 12u] == 0x0Fu) && (elf[off + 13u] == 0x05u);
    return callOk && movOk && sysOk && (readLE<uint32_t>(elf, off + 8u) == expectedSysno);
}

/**
 * @brief Test W^X two-segment layout and VictoriOS Exit syscall (4) with .data and .bss.
 * @return Zero on success.
 */
int testVictoriosWxDataBssExecutable()
{
    constexpr const char* kSrc = R"cpp(
int gInit = 19;
int gZero;
constexpr int tri(int n) {
    int s = 0;
    for (int i = 1; i <= n; ++i) { s += i; }
    return s;
}
int main() {
    gZero = tri(6);
    return gInit + gZero + 2;
}
)cpp";
    compiler::driver::CompileOptions opts;
    opts.mode           = compiler::target::TargetMode::FreestandingKernel;
    opts.targetTriple   = "x86_64-unknown-victorios";
    opts.outputKind     = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel       = compiler::target::OptLevel::O2;
    opts.noExceptions   = true;
    opts.noRtti         = true;
    opts.disableRedZone = true;

    const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(kSrc, opts);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_TRUE(hasExitSyscallStub(res.elfBytes, 4u));

    const std::vector<LoadSeg> segs = extractLoadSegments(res.elfBytes);
    COMPILER_EXPECT_EQ(segs.size(), static_cast<size_t>(2u));
    COMPILER_EXPECT_EQ(segs[0].flags, 5u);
    COMPILER_EXPECT_EQ(segs[1].flags, 6u);
    COMPILER_EXPECT_EQ(segs[1].offset & 0xFFFu, static_cast<uint64_t>(0u));
    const uint64_t rxPageEnd = (segs[0].vaddr + segs[0].memsz + 0xFFFu) & ~0xFFFu;
    COMPILER_EXPECT_TRUE(segs[1].vaddr >= rxPageEnd);
    for (const LoadSeg& seg : segs) {
        COMPILER_EXPECT_TRUE(seg.offset <= res.elfBytes.size());
        COMPILER_EXPECT_TRUE(seg.filesz <= (res.elfBytes.size() - seg.offset));
        COMPILER_EXPECT_TRUE(seg.filesz <= seg.memsz);
    }
    return 0;
}

/**
 * @brief Test .bss-only VictoriOS static executable keeps p_offset inside file bounds.
 * @return Zero on success.
 */
int testVictoriosBssOnlyExecutable()
{
    constexpr const char* kSrc = R"cpp(
int gOnlyBss;
int main() {
    gOnlyBss = 42;
    return gOnlyBss;
}
)cpp";
    compiler::driver::CompileOptions opts;
    opts.mode           = compiler::target::TargetMode::FreestandingKernel;
    opts.targetTriple   = "x86_64-unknown-victorios";
    opts.outputKind     = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel       = compiler::target::OptLevel::O2;
    opts.noExceptions   = true;
    opts.noRtti         = true;
    opts.disableRedZone = true;

    const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(kSrc, opts);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_TRUE(hasExitSyscallStub(res.elfBytes, 4u));

    const std::vector<LoadSeg> segs = extractLoadSegments(res.elfBytes);
    COMPILER_EXPECT_EQ(segs.size(), static_cast<size_t>(2u));
    COMPILER_EXPECT_EQ(segs[0].flags, 5u);
    COMPILER_EXPECT_EQ(segs[1].flags, 6u);
    COMPILER_EXPECT_EQ(segs[1].offset, static_cast<uint64_t>(0u));
    COMPILER_EXPECT_EQ(segs[1].filesz, static_cast<uint64_t>(0u));
    COMPILER_EXPECT_EQ(segs[1].vaddr, static_cast<uint64_t>(0x401000u));
    COMPILER_EXPECT_TRUE(segs[1].memsz >= static_cast<uint64_t>(4u));
    COMPILER_EXPECT_TRUE(segs[1].offset <= res.elfBytes.size());
    return 0;
}

/**
 * @brief Test VictoriOS static executable emission does not synthesise Linux mmap stubs.
 * @return Zero on success.
 */
int testVictoriosRejectsLinuxAllocStub()
{
    compiler::x64::EncodedModule mod;
    mod.textBytes             = { 0xE8u, 0x00u, 0x00u, 0x00u, 0x00u, 0xC3u };
    mod.symbolOffsets["main"] = 0u;
    compiler::x64::X64Relocation rel;
    rel.offsetInText = 1u;
    rel.symbolName   = "_Znwm";
    mod.relocations.push_back(rel);
    COMPILER_EXPECT_TRUE(compiler::x64::ELF64Writer::writeExecutable(mod, "main", true).empty());
    return 0;
}

/**
 * @brief Test single R|X PT_LOAD layout for a text-only VictoriOS static executable.
 * @return Zero on success.
 */
int testVictoriosTextOnlyExecutable()
{
    constexpr const char* kSrc = "int main() { return 42; }\n";
    compiler::driver::CompileOptions opts;
    opts.mode           = compiler::target::TargetMode::FreestandingKernel;
    opts.targetTriple   = "x86_64-unknown-victorios";
    opts.outputKind     = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel       = compiler::target::OptLevel::O2;
    opts.noExceptions   = true;
    opts.noRtti         = true;
    opts.disableRedZone = true;

    const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(kSrc, opts);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_TRUE(hasExitSyscallStub(res.elfBytes, 4u));

    const std::vector<LoadSeg> segs = extractLoadSegments(res.elfBytes);
    COMPILER_EXPECT_EQ(segs.size(), static_cast<size_t>(1u));
    COMPILER_EXPECT_EQ(segs[0].flags, 5u);
    return 0;
}

/**
 * @brief Execute a temporary Linux ELF64 executable and return its exit code.
 * @param path Filesystem path to the executable binary.
 * @return Child exit status, or negative value on launch failure.
 */
int runChildElf(const std::string& path)
{
    const pid_t pid = ::fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        char arg0[]  = "ccc_native_test";
        char* argv[] = { arg0, nullptr };
        ::execv(path.c_str(), argv);
        ::_exit(127);
    }
    int status = 0;
    if (::waitpid(pid, &status, 0) < 0) {
        return -1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/**
 * @brief Test Linux W^X static executable with .data and .bss executes and returns 42.
 * @return Zero on success.
 */
int testLinuxWxExecutableRuns()
{
    constexpr const char* kSrc = R"cpp(
int gBase = 20;
int gAcc;
int main() {
    gAcc = 22;
    return gBase + gAcc;
}
)cpp";
    compiler::driver::CompileOptions opts;
    opts.mode         = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple = "x86_64-unknown-linux-gnu";
    opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel     = compiler::target::OptLevel::O2;
    opts.noExceptions = true;
    opts.noRtti       = true;

    const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(kSrc, opts);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_TRUE(hasExitSyscallStub(res.elfBytes, 60u));

    const std::vector<LoadSeg> segs = extractLoadSegments(res.elfBytes);
    COMPILER_EXPECT_EQ(segs.size(), static_cast<size_t>(2u));
    COMPILER_EXPECT_EQ(segs[0].flags, 5u);
    COMPILER_EXPECT_EQ(segs[1].flags, 6u);

    const std::filesystem::path tmpElf
        = std::filesystem::temp_directory_path() / ("ccc_wx_linux_" + std::to_string(::getpid()) + ".elf");
    COMPILER_EXPECT_TRUE(compiler::x64::ELF64Writer::writeToFile(tmpElf.string(), res.elfBytes, true));
    const int rc = runChildElf(tmpElf.string());
    std::error_code ec;
    std::filesystem::remove(tmpElf, ec);
    COMPILER_EXPECT_EQ(rc, 42);
    return 0;
}

/**
 * @brief Test freestanding mode preserves an explicit Linux target triple for exit syscall 60.
 * @return Zero on success.
 */
int testLinuxFreestandingStaticExecutableRuns()
{
    constexpr const char* kSrc = R"cpp(
int gFreeZero;
int main() {
    gFreeZero = 42;
    return gFreeZero;
}
)cpp";
    compiler::driver::CompileOptions opts;
    opts.mode           = compiler::target::TargetMode::FreestandingKernel;
    opts.targetTriple   = "x86_64-unknown-linux-gnu";
    opts.outputKind     = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel       = compiler::target::OptLevel::O2;
    opts.noExceptions   = true;
    opts.noRtti         = true;
    opts.disableRedZone = true;

    const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(kSrc, opts);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_TRUE(hasExitSyscallStub(res.elfBytes, 60u));

    const std::filesystem::path tmpElf
        = std::filesystem::temp_directory_path() / ("ccc_free_linux_" + std::to_string(::getpid()) + ".elf");
    COMPILER_EXPECT_TRUE(compiler::x64::ELF64Writer::writeToFile(tmpElf.string(), res.elfBytes, true));
    const int rc = runChildElf(tmpElf.string());
    std::error_code ec;
    std::filesystem::remove(tmpElf, ec);
    COMPILER_EXPECT_EQ(rc, 42);
    return 0;
}

} // namespace

/**
 * @brief Run all Stage 5 native VictoriOS static executable unit tests.
 * @return Zero when every test passes.
 */
int main()
{
    COMPILER_EXPECT_EQ(testVictoriosWxDataBssExecutable(), 0);
    COMPILER_EXPECT_EQ(testVictoriosBssOnlyExecutable(), 0);
    COMPILER_EXPECT_EQ(testVictoriosRejectsLinuxAllocStub(), 0);
    COMPILER_EXPECT_EQ(testVictoriosTextOnlyExecutable(), 0);
    COMPILER_EXPECT_EQ(testLinuxWxExecutableRuns(), 0);
    COMPILER_EXPECT_EQ(testLinuxFreestandingStaticExecutableRuns(), 0);
    return 0;
}
