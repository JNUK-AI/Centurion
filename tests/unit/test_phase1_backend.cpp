/**
 * @file test_phase1_backend.cpp
 * @brief Phase 1 back-end unit tests for loops, globals, multi-section ELF64, and inline assembly.
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace {

/**
 * @brief Check whether a byte buffer contains a specific machine byte sequence.
 * @param haystack Encoded ELF64 binary buffer.
 * @param needle Expected instruction opcode byte sequence.
 * @return True when needle appears inside haystack.
 */
bool containsBytes(const std::vector<uint8_t>& haystack, const std::vector<uint8_t>& needle)
{
    if (needle.empty() || haystack.size() < needle.size()) {
        return false;
    }
    return std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end()) != haystack.end();
}

} // namespace

int main()
{
    // 1. Multi-section ELF64 (.rodata, .data, .bss) and string literal emission.
    {
        const std::string src = R"(
constexpr unsigned long kMagic = 0x504F5349UL;
unsigned int gCounter = 7U;
unsigned long gZeroed;

extern "C" const char* get_banner() {
    return "victorios-phase1";
}

extern "C" unsigned int update_state() {
    gCounter = gCounter + 3U;
    gZeroed = kMagic;
    return gCounter + static_cast<unsigned int>(gZeroed & 0xFFUL);
}
)";
        compiler::driver::CompileOptions opts;
        opts.mode       = compiler::target::TargetMode::FreestandingKernel;
        opts.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        const auto res  = compiler::driver::CompilerDriver::compileSource(src, opts);
        COMPILER_EXPECT_TRUE(res.success);

        const std::string elfStr(reinterpret_cast<const char*>(res.elfBytes.data()), res.elfBytes.size());
        COMPILER_EXPECT_TRUE(elfStr.find(".rodata") != std::string::npos);
        COMPILER_EXPECT_TRUE(elfStr.find(".data") != std::string::npos);
        COMPILER_EXPECT_TRUE(elfStr.find(".bss") != std::string::npos);
        COMPILER_EXPECT_TRUE(elfStr.find("victorios-phase1") != std::string::npos);
    }

    // 2. Privileged kernel inline assembly opcode encodings (CR0, CR3, MSR, GDT/IDT, port I/O, flags).
    {
        const std::string src = R"(
struct [[gnu::packed]] DescPtr {
    unsigned short limit;
    unsigned long base;
};

extern "C" unsigned long kernel_priv_ops(unsigned short port, unsigned char val, unsigned int msr) {
    unsigned long cr0 = 0UL;
    unsigned long cr3 = 0UL;
    unsigned char inVal = 0;
    unsigned int lo = 0U;
    unsigned int hi = 0U;
    DescPtr gdt;

    asm volatile("cli");
    asm volatile("mov %%cr0, %0" : "=r"(cr0));
    asm volatile("mov %%cr3, %0" : "=r"(cr3));
    asm volatile("outb %0, %1" : : "a"(val), "Nd"(port));
    asm volatile("inb %1, %0" : "=a"(inVal) : "Nd"(port));
    asm volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    asm volatile("sgdt %0" : "=m"(gdt));
    asm volatile("sti");
    return cr0 + cr3 + static_cast<unsigned long>(inVal) + static_cast<unsigned long>(lo) + static_cast<unsigned long>(hi);
}
)";
        compiler::driver::CompileOptions opts;
        opts.mode       = compiler::target::TargetMode::FreestandingKernel;
        opts.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        const auto res  = compiler::driver::CompilerDriver::compileSource(src, opts);
        COMPILER_EXPECT_TRUE(res.success);

        // cli (0xFA), sti (0xFB), out dx, al (0xEE), in al, dx (0xEC), mov reg, cr0 (0F 20), rdmsr (0F 32), sgdt (0F 01
        // /0).
        COMPILER_EXPECT_TRUE(containsBytes(res.elfBytes, { 0xFAu }));
        COMPILER_EXPECT_TRUE(containsBytes(res.elfBytes, { 0xFBu }));
        COMPILER_EXPECT_TRUE(containsBytes(res.elfBytes, { 0xEEu }));
        COMPILER_EXPECT_TRUE(containsBytes(res.elfBytes, { 0xECu }));
        COMPILER_EXPECT_TRUE(containsBytes(res.elfBytes, { 0x0Fu, 0x20u }));
        COMPILER_EXPECT_TRUE(containsBytes(res.elfBytes, { 0x0Fu, 0x32u }));
        COMPILER_EXPECT_TRUE(containsBytes(res.elfBytes, { 0x0Fu, 0x01u }));
    }

    // 3. Loops, short-circuit logic, ternary, unsigned arithmetic, and pointer writes.
    {
        const std::string src = R"(
int bump(int* p) {
    *p = *p + 100;
    return 1;
}
int main() {
    int side = 0;
    bool cond = (false && bump(&side) != 0);
    int sum = cond ? 99 : 0;
    for (int i = 0; i < 6; ++i) {
        if (i == 2) {
            continue;
        }
        if (i == 5) {
            break;
        }
        sum = sum + i;
    }
    unsigned int u = 0xFFFFFFFCU;
    unsigned int q = u / 2U;
    return sum + side + static_cast<int>(q & 0x0FU);
}
)";
        compiler::driver::CompileOptions opts;
        opts.mode         = compiler::target::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
        const auto res    = compiler::driver::CompilerDriver::compileSource(src, opts);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_FALSE(res.elfBytes.empty());
    }

    return 0;
}
