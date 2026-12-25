/**
 * @file test_phase1_frontend.cpp
 * @brief Phase 1 front-end unit tests for stdlib headers, layouts, templates, and static_assert.
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"

#include <filesystem>

namespace {

/**
 * @brief Locate the repository stdlib directory relative to this source file.
 * @return Absolute path string to stdlib/.
 */
std::string findStdlibPath()
{
    const std::filesystem::path thisFile(__FILE__);
    return (thisFile.parent_path().parent_path().parent_path() / "stdlib").string();
}

} // namespace

int main()
{
    const std::string stdlibDir = findStdlibPath();

    // 1. Sovereign stdlib headers, traits, bit utilities, and span compile cleanly.
    {
        const std::string src = R"(
#include <cstdint>
#include <cstddef>
#include <type_traits>
#include <bit>
#include <span>

static_assert(sizeof(std::uint8_t) == 1);
static_assert(sizeof(std::uint16_t) == 2);
static_assert(sizeof(std::uint32_t) == 4);
static_assert(sizeof(std::uint64_t) == 8);
static_assert(std::is_same_v<std::remove_cv_t<const volatile int>, int>);
static_assert(std::is_integral_v<std::uint64_t>);
static_assert(std::is_pointer_v<const void*>);
static_assert(std::endian::native == std::endian::little);

extern "C" int kernel_probe() {
    std::uint16_t vals[3] = { 4U, 8U, 16U };
    std::span<std::uint16_t> view(vals, 3);
    return static_cast<int>(view.size()) + std::popcount(0x55U);
}
)";
        compiler::driver::CompileOptions opts;
        opts.mode       = compiler::target::TargetMode::FreestandingKernel;
        opts.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        opts.includeDirs.push_back(stdlibDir);
        const auto res = compiler::driver::CompilerDriver::compileSource(src, opts);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_FALSE(res.elfBytes.empty());
    }

    // 2. SysV unpacked struct layout vs [[gnu::packed]] layout and alignof checks.
    {
        const std::string src = R"(
struct Unpacked {
    unsigned char tag;
    unsigned long base;
};
struct [[gnu::packed]] Gdtr {
    unsigned short limit;
    unsigned long base;
};
static_assert(sizeof(Unpacked) == 16);
static_assert(alignof(Unpacked) == 8);
static_assert(sizeof(Gdtr) == 10);
static_assert(alignof(Gdtr) == 1);
int main() { return static_cast<int>(sizeof(Gdtr)); }
)";
        compiler::driver::CompileOptions opts;
        opts.mode       = compiler::target::TargetMode::HostedUserspace;
        opts.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        const auto res  = compiler::driver::CompilerDriver::compileSource(src, opts);
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 3. Failing static_assert triggers StaticAssertFailed diagnostic.
    {
        const std::string src = R"(
static_assert(2 + 2 == 5, "math failed");
int main() { return 0; }
)";
        compiler::driver::CompileOptions opts;
        opts.mode       = compiler::target::TargetMode::HostedUserspace;
        opts.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        const auto res  = compiler::driver::CompilerDriver::compileSource(src, opts);
        COMPILER_EXPECT_FALSE(res.success);
    }

    // 4. Enum class, namespaces, bounded template function instantiation, and constexpr.
    {
        const std::string src = R"(
namespace kern {
enum class Irq : unsigned int { Timer = 32U, Keyboard = 33U };
template <typename T>
constexpr T twice(T x) { return x + x; }
}
constexpr int kBase = 10;
static_assert(kBase == 10);
extern "C" unsigned int irq_double() {
    return kern::twice<unsigned int>(static_cast<unsigned int>(kern::Irq::Keyboard));
}
)";
        compiler::driver::CompileOptions opts;
        opts.mode       = compiler::target::TargetMode::FreestandingKernel;
        opts.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        const auto res  = compiler::driver::CompilerDriver::compileSource(src, opts);
        COMPILER_EXPECT_TRUE(res.success);
    }

    return 0;
}
