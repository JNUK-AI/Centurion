/**
 * @file test_phase2_itanium_abi.cpp
 * @brief Phase 2 tests for Itanium C++ ABI vtables, RTTI, dynamic_cast, typeid, and exceptions.
 * @verifies REQ-ITAN-2.5-01
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/hir/ABIInfo.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdlib>
#include <filesystem>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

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

/**
 * @brief Write an executable ELF64 buffer to a unique temp path, execute it, and return exit code.
 * @param elfBytes Standalone ELF64 ET_EXEC byte buffer.
 * @param tag Unique filename suffix for temp artifact.
 * @return Child process exit code, or -1 on execution error.
 */
int runElfExecutable(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe = std::filesystem::temp_directory_path()
        / ("posixcc_phase2_" + tag + "_" + std::to_string(getpid()));
    if (!compiler::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
        return -1;
    }
    const int status = std::system(tmpExe.string().c_str());
    std::error_code ec;
    std::filesystem::remove(tmpExe, ec);
    if (status == -1 || !WIFEXITED(status)) {
        return -1;
    }
    return WEXITSTATUS(status);
}

} // namespace

int main()
{
    const std::string stdlibDir = findStdlibPath();

    // 1. Itanium ABI vtable/RTTI symbol mangling checks.
    {
        const compiler::TargetInfo target = compiler::TargetInfo::forVictoriosUserspace();
        const compiler::ABIInfo abi(target);
        COMPILER_EXPECT_EQ(abi.mangleVtableSymbol("Base"), std::string("_ZTV4Base"));
        COMPILER_EXPECT_EQ(abi.mangleTypeInfoSymbol("Base"), std::string("_ZTI4Base"));
        COMPILER_EXPECT_EQ(abi.mangleTypeInfoNameSymbol("Base"), std::string("_ZTS4Base"));
        COMPILER_EXPECT_EQ(abi.mangleVtableSymbol("ns::Derived"), std::string("_ZTVN2ns7DerivedE"));
    }

    // 2. Relocatable object emits .eh_frame, .rela.rodata, .rela.eh_frame, and Itanium symbols.
    {
        const std::string src = R"(
struct Base {
    int x;
    Base(int v) : x(v) {}
    virtual int compute(int d) const { return x + d; }
};
struct Derived final : public Base {
    int y;
    Derived(int a, int b) : Base(a), y(b) {}
    int compute(int d) const override { return x * 10 + y + d; }
};
int call_virt(Base* p) { return p->compute(3); }
int main() {
    Derived d(2, 4);
    return call_virt(&d);
}
)";
        compiler::CompileOptions opts;
        opts.mode = compiler::TargetMode::HostedUserspace;
        opts.outputKind = compiler::ELFOutputKind::RelocatableObject;
        const auto objRes = compiler::CompilerDriver::compileSource(src, opts);
        COMPILER_EXPECT_TRUE(objRes.success);

        const std::string elfStr(reinterpret_cast<const char*>(objRes.elfBytes.data()), objRes.elfBytes.size());
        COMPILER_EXPECT_TRUE(elfStr.find(".eh_frame") != std::string::npos);
        COMPILER_EXPECT_TRUE(elfStr.find(".rela.rodata") != std::string::npos);
        COMPILER_EXPECT_TRUE(elfStr.find(".rela.eh_frame") != std::string::npos);
        COMPILER_EXPECT_TRUE(elfStr.find("_ZTV4Base") != std::string::npos);
        COMPILER_EXPECT_TRUE(elfStr.find("_ZTI4Base") != std::string::npos);
        COMPILER_EXPECT_TRUE(elfStr.find("_ZTS4Base") != std::string::npos);
        COMPILER_EXPECT_TRUE(elfStr.find("_ZTV7Derived") != std::string::npos);

        opts.outputKind = compiler::ELFOutputKind::StaticExecutable;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        const auto exeRes = compiler::CompilerDriver::compileSource(src, opts);
        COMPILER_EXPECT_TRUE(exeRes.success);
        COMPILER_EXPECT_EQ(runElfExecutable(exeRes.elfBytes, "vtable"), 27);
    }

    // 3. Runtime RTTI (dynamic_cast + typeid) and exception unwinding verification.
    {
        const std::string rttiSrc = R"(
#include <typeinfo>

struct Animal {
    int age;
    Animal(int a) : age(a) {}
    virtual int legs() const = 0;
};
struct Dog : public Animal {
    Dog(int a) : Animal(a) {}
    int legs() const override { return 4; }
};
struct Bird : public Animal {
    Bird(int a) : Animal(a) {}
    int legs() const override { return 2; }
};

int inspect(Animal* a) {
    int score = a->legs();
    Dog* d = dynamic_cast<Dog*>(a);
    if (d != nullptr) {
        score = score + 10;
    }
    Bird* b = dynamic_cast<Bird*>(a);
    if (b != nullptr) {
        score = score + 20;
    }
    if (typeid(*a) == typeid(Dog)) {
        score = score + 5;
    }
    return score;
}

int main() {
    Dog dog(3);
    Bird bird(1);
    return inspect(&dog) + inspect(&bird);
}
)";
        compiler::CompileOptions opts;
        opts.mode = compiler::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.outputKind = compiler::ELFOutputKind::StaticExecutable;
        opts.includeDirs.push_back(stdlibDir);
        const auto rttiExe = compiler::CompilerDriver::compileSource(rttiSrc, opts);
        COMPILER_EXPECT_TRUE(rttiExe.success);
        COMPILER_EXPECT_EQ(runElfExecutable(rttiExe.elfBytes, "rtti"), 41);

        const std::string ehSrc = R"(
int inner_throw(int code) {
    if (code > 0) {
        throw code * 2;
    }
    return 1;
}
int main() {
    int total = 0;
    try {
        total = inner_throw(11);
    } catch (int e) {
        total = e + 5;
    }
    try {
        try {
            throw 9L;
        } catch (int wrong) {
            total = total + wrong;
        }
    } catch (...) {
        total = total + 7;
    }
    return total;
}
)";
        const auto ehExe = compiler::CompilerDriver::compileSource(ehSrc, opts);
        COMPILER_EXPECT_TRUE(ehExe.success);
        COMPILER_EXPECT_EQ(runElfExecutable(ehExe.elfBytes, "eh"), 34);
    }

    return 0;
}
