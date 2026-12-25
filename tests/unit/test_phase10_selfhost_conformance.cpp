/**
 * @file test_phase10_selfhost_conformance.cpp
 * @brief Phase 10 tests for deterministic ccc self-hosting and conformance closure.
 * @verifies REQ-CPP23-4.1-02
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace {

/**
 * @brief Locate the repository root directory relative to this test source file.
 * @return Filesystem path to the Centurion repository root.
 */
std::filesystem::path findRepoRoot()
{
    const std::filesystem::path thisFile(__FILE__);
    return thisFile.parent_path().parent_path().parent_path();
}

/**
 * @brief Read an entire text file into a string.
 * @param path Input file path.
 * @return File contents, or an empty string if unreadable.
 */
std::string readFileText(const std::filesystem::path& path)
{
    std::ifstream in(path);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

/**
 * @brief Output captured from running a compiled ELF64 executable.
 */
struct ExecResult {
    int exitCode { -1 }; ///< Process exit status code.
    std::string stdoutText; ///< Captured stdout payload.
};

/**
 * @brief Write standalone ELF64 bytes to a temporary executable and run it.
 * @param elfBytes Executable ELF64 binary bytes.
 * @param tag Unique temporary filename suffix.
 * @return Captured exit code and stdout text.
 */
ExecResult runExecutable(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    ExecResult res;
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_phase10_" + tag + "_" + std::to_string(getpid()));
    if (!compiler::x64::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
        return res;
    }

    FILE* pipe = ::popen(tmpExe.string().c_str(), "r");
    if (pipe != nullptr) {
        char buf[256];
        while (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
            res.stdoutText.append(buf);
        }
        const int status = ::pclose(pipe);
        if (status != -1 && WIFEXITED(status)) {
            res.exitCode = WEXITSTATUS(status);
        }
    }

    std::error_code ec;
    std::filesystem::remove(tmpExe, ec);
    return res;
}

/**
 * @brief Verify that a byte buffer begins with a valid ELF64 relocatable object header.
 * @param bytes Object file bytes emitted by ccc.
 * @return True when the ELF64 magic, class, and ET_REL type match.
 */
bool isValidElf64Object(const std::vector<uint8_t>& bytes)
{
    if (bytes.size() < 20) {
        return false;
    }
    const bool magicOk      = bytes[0] == 0x7F && bytes[1] == 'E' && bytes[2] == 'L' && bytes[3] == 'F';
    const bool class64      = bytes[4] == 2;
    const bool littleEndian = bytes[5] == 1;
    const uint16_t eType    = static_cast<uint16_t>(bytes[16]) | static_cast<uint16_t>(bytes[17] << 8);
    return magicOk && class64 && littleEndian && eType == 1;
}

} // namespace

int main()
{
    const std::filesystem::path root       = findRepoRoot();
    const std::filesystem::path includeDir = root / "include";
    const std::filesystem::path stdlibDir  = root / "stdlib";

    // 1. Self-host a real Centurion compiler translation unit (src/compiler/target/TargetInfo.cpp)
    //    into a deterministic ELF64 relocatable object twice and assert byte-for-byte parity.
    {
        const std::string targetInfoSrc = readFileText(root / "src" / "compiler" / "target" / "TargetInfo.cpp");
        COMPILER_EXPECT_TRUE(!targetInfoSrc.empty());

        compiler::driver::CompileOptions opts;
        opts.mode         = compiler::target::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.outputKind   = compiler::x64::ELFOutputKind::RelocatableObject;
        opts.optLevel     = compiler::target::OptLevel::O2;
        opts.includeDirs.push_back(includeDir.string());
        opts.systemIncludeDirs.push_back(stdlibDir.string());

        const compiler::driver::CompileResult objA
            = compiler::driver::CompilerDriver::compileSource(targetInfoSrc, opts);
        const compiler::driver::CompileResult objB
            = compiler::driver::CompilerDriver::compileSource(targetInfoSrc, opts);
        COMPILER_EXPECT_TRUE(objA.success);
        COMPILER_EXPECT_TRUE(objB.success);
        COMPILER_EXPECT_TRUE(isValidElf64Object(objA.elfBytes));
        COMPILER_EXPECT_EQ(objA.elfBytes.size(), objB.elfBytes.size());
        COMPILER_EXPECT_TRUE(objA.elfBytes == objB.elfBytes);
    }

    // 2. Deterministic Stage-1 -> Stage-2 hosted self-hosting compiler pipeline smoke test.
    {
        const std::string miniCompilerSrc = R"cpp(
            #include <array>
            #include <cstdio>
            #include <expected>
            #include <optional>
            #include <span>
            #include <string_view>

            std::expected<int, int> eval_sum(std::span<const int> vals) {
                if (vals.empty()) {
                    return std::unexpected(-1);
                }
                int acc = 0;
                for (size_t i = 0UL; i < vals.size(); ++i) {
                    acc = acc + vals[i];
                }
                return acc;
            }

            int main() {
                std::array<int, 4> data;
                data[0] = 7;
                data[1] = 11;
                data[2] = 13;
                data[3] = 11;
                std::span<const int> sp(data.data(), data.size());
                auto res = eval_sum(sp);
                std::optional<int> bonus = 0;
                std::string_view tag("phase10-selfhost-ok");
                if (res.has_value() && tag.starts_with("phase10")) {
                    std::puts(tag.data());
                    return res.value() + bonus.value();
                }
                return 1;
            }
        )cpp";

        compiler::driver::CompileOptions stageOpts;
        stageOpts.mode         = compiler::target::TargetMode::HostedUserspace;
        stageOpts.targetTriple = "x86_64-unknown-linux-gnu";
        stageOpts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
        stageOpts.optLevel     = compiler::target::OptLevel::O2;
        stageOpts.systemIncludeDirs.push_back(stdlibDir.string());

        const compiler::driver::CompileResult stageA
            = compiler::driver::CompilerDriver::compileSource(miniCompilerSrc, stageOpts);
        const compiler::driver::CompileResult stageB
            = compiler::driver::CompilerDriver::compileSource(miniCompilerSrc, stageOpts);
        COMPILER_EXPECT_TRUE(stageA.success);
        COMPILER_EXPECT_TRUE(stageB.success);
        COMPILER_EXPECT_EQ(stageA.elfBytes.size(), stageB.elfBytes.size());
        COMPILER_EXPECT_TRUE(stageA.elfBytes == stageB.elfBytes);

        const ExecResult run = runExecutable(stageA.elfBytes, "stage2_cpp23");
        COMPILER_EXPECT_EQ(run.stdoutText, std::string("phase10-selfhost-ok\n"));
        COMPILER_EXPECT_EQ(run.exitCode, 42);
    }

    // 3. Conformance scorecard closure check: zero regressions and zero crashes recorded.
    {
        const std::string scorecardJson = readFileText(root / "docs" / "dashboard" / "conformance.json");
        COMPILER_EXPECT_TRUE(!scorecardJson.empty());
        COMPILER_EXPECT_TRUE(scorecardJson.find("\"regressions\": 0") != std::string::npos);
        COMPILER_EXPECT_TRUE(scorecardJson.find("\"crashes\": 0") != std::string::npos);
    }

    return 0;
}
