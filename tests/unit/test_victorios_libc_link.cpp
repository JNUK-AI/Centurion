/**
 * @file test_victorios_libc_link.cpp
 * @brief Integration tests for hosted x86_64-unknown-victorios compilation and libc linking.
 * @verifies REQ-ITAN-3.1-01
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdio>
#include <filesystem>
#include <string>
#include <unistd.h>

namespace {

/**
 * @brief Locate the sibling ../victorios directory relative to this test source.
 * @return Filesystem path to victorios root, or empty path if absent.
 */
std::filesystem::path findVictoriosRoot()
{
    const std::filesystem::path thisFile(__FILE__);
    const std::filesystem::path parentRoot = thisFile.parent_path().parent_path().parent_path().parent_path();
    std::error_code ec;
    for (const char* dirName : { "VictoriOS", "victorios" }) {
        const std::filesystem::path candidate = parentRoot / dirName;
        if (std::filesystem::is_directory(candidate / "libc" / "include", ec)
            && std::filesystem::is_regular_file(candidate / "build" / "libc" / "libc.a", ec)) {
            return candidate;
        }
    }
    return {};
}

/**
 * @brief Execute a command via popen and capture stdout text plus exit code.
 * @param cmd Shell command string.
 * @param outStdout Receives captured stdout text.
 * @return True when the command exits with status zero.
 */
bool runCmdCapture(const std::string& cmd, std::string& outStdout)
{
    outStdout.clear();
    FILE* pipe = ::popen(cmd.c_str(), "r");
    if (pipe == nullptr) {
        return false;
    }
    char buf[512];
    while (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
        outStdout.append(buf);
    }
    const int status = ::pclose(pipe);
    return status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

} // namespace

/**
 * @brief Verify hosted C++23 compilation and ld.lld linking against victorios libc.a/libm.a.
 * @return Zero on success.
 */
int main()
{
    const std::filesystem::path victoriosRoot = findVictoriosRoot();
    if (victoriosRoot.empty()) {
        // Sibling ../victorios checkout/build is unavailable in isolated sandbox builds.
        return 0;
    }

    const std::string smokeSrc = R"cpp(
        #include <cerrno>
        #include <cmath>
        #include <cstdio>
        #include <cstdlib>
        #include <string>
        #include <vector>

        int main() {
            errno = 0;
            std::vector<int> nums;
            nums.push_back(10);
            nums.push_back(20);
            nums.push_back(30);

            std::string label("victorios");
            label += "-libc";

            double root = std::sqrt(16.0);
            double wave = std::sin(0.0) + std::cos(0.0);
            double pwr = std::pow(2.0, 3.0);

            void* raw = std::malloc(32UL);
            if (raw != nullptr) {
                std::free(raw);
            }
            int* boxed = new int(7);
            int val = *boxed;
            delete boxed;

            std::printf("%s:%d\n", label.c_str(), static_cast<int>(root + wave + pwr) + val);
            return nums[0] + nums[1] + nums[2] + val + errno;
        }
    )cpp";

    compiler::driver::CompileOptions opts;
    opts.mode          = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple  = "x86_64-unknown-victorios";
    opts.outputKind    = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel      = compiler::target::OptLevel::O2;
    opts.victoriosRoot = victoriosRoot.string();

    const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(smokeSrc, opts);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_FALSE(res.elfBytes.empty());

    const std::filesystem::path tmpElf
        = std::filesystem::temp_directory_path() / ("ccc_victorios_smoke_" + std::to_string(::getpid()) + ".elf");
    COMPILER_EXPECT_TRUE(compiler::x64::ELF64Writer::writeToFile(tmpElf.string(), res.elfBytes, true));

    std::string readelfOut;
    COMPILER_EXPECT_TRUE(runCmdCapture("readelf -h -l " + tmpElf.string(), readelfOut));
    COMPILER_EXPECT_TRUE(readelfOut.find("EXEC (Executable file)") != std::string::npos);
    COMPILER_EXPECT_TRUE(readelfOut.find("Advanced Micro Devices X86-64") != std::string::npos);
    COMPILER_EXPECT_TRUE(readelfOut.find("PT_TLS") == std::string::npos);
    COMPILER_EXPECT_TRUE(readelfOut.find("0x1000") != std::string::npos);

    std::string nmUndefOut;
    COMPILER_EXPECT_TRUE(runCmdCapture("nm -u " + tmpElf.string(), nmUndefOut));
    COMPILER_EXPECT_TRUE(nmUndefOut.find(" U ") == std::string::npos);

    std::error_code ec;
    std::filesystem::remove(tmpElf, ec);
    return 0;
}
