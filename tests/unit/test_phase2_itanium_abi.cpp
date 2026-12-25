/**
 * @file test_phase2_itanium_abi.cpp
 * @brief Phase 2 tests for Itanium C++ ABI vtables, RTTI, dynamic_cast, typeid, and exceptions.
 * @verifies REQ-ITAN-2.5-01
 * @verifies REQ-CPP23-6.6-01
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/hir/ABIInfo.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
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
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_phase2_" + tag + "_" + std::to_string(getpid()));
    if (!compiler::x64::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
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

/**
 * @brief Execute a standalone ELF64 binary and capture its stdout text.
 * @param elfBytes Standalone ELF64 ET_EXEC byte buffer.
 * @param tag Unique filename suffix for temp artifact.
 * @param outStdout Captured stdout content.
 * @return Child process exit code, or -1 on execution error.
 */
int runElfCaptureStdout(const std::vector<uint8_t>& elfBytes, const std::string& tag, std::string& outStdout)
{
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_phase2_" + tag + "_" + std::to_string(getpid()));
    const std::filesystem::path tmpOut = tmpExe.string() + ".stdout";
    if (!compiler::x64::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
        return -1;
    }
    const std::string cmd = tmpExe.string() + " > " + tmpOut.string();
    const int status      = std::system(cmd.c_str());
    std::ifstream ifs(tmpOut);
    outStdout.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    std::error_code ec;
    std::filesystem::remove(tmpExe, ec);
    std::filesystem::remove(tmpOut, ec);
    if (status == -1 || !WIFEXITED(status)) {
        return -1;
    }
    return WEXITSTATUS(status);
}

/**
 * @brief Run nm on a relocatable ELF64 object buffer and return stdout lines.
 * @param elfBytes ELF64 ET_REL byte buffer.
 * @param tag Unique filename suffix for temp artifact.
 * @return Output of nm -n.
 */
std::string runNmOnObject(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpObj
        = std::filesystem::temp_directory_path() / ("ccc_phase2_" + tag + "_" + std::to_string(getpid()) + ".o");
    const std::filesystem::path tmpOut = tmpObj.string() + ".nm";
    if (!compiler::x64::ELF64Writer::writeToFile(tmpObj.string(), elfBytes, false)) {
        return {};
    }
    const std::string cmd = "nm -n " + tmpObj.string() + " > " + tmpOut.string();
    (void)std::system(cmd.c_str());
    std::ifstream ifs(tmpOut);
    std::string out((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    std::error_code ec;
    std::filesystem::remove(tmpObj, ec);
    std::filesystem::remove(tmpOut, ec);
    return out;
}

} // namespace

int main()
{
    const std::string stdlibDir = findStdlibPath();

    // 1. Itanium ABI vtable/RTTI symbol mangling checks.
    {
        const compiler::target::TargetInfo target = compiler::target::TargetInfo::forVictoriosUserspace();
        const compiler::hir::ABIInfo abi(target);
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
        compiler::driver::CompileOptions opts;
        opts.mode         = compiler::target::TargetMode::HostedUserspace;
        opts.outputKind   = compiler::x64::ELFOutputKind::RelocatableObject;
        const auto objRes = compiler::driver::CompilerDriver::compileSource(src, opts);
        COMPILER_EXPECT_TRUE(objRes.success);

        const std::string elfStr(reinterpret_cast<const char*>(objRes.elfBytes.data()), objRes.elfBytes.size());
        COMPILER_EXPECT_TRUE(elfStr.find(".eh_frame") != std::string::npos);
        COMPILER_EXPECT_TRUE(elfStr.find(".rela.rodata") != std::string::npos);
        COMPILER_EXPECT_TRUE(elfStr.find(".rela.eh_frame") != std::string::npos);
        COMPILER_EXPECT_TRUE(elfStr.find("_ZTV4Base") != std::string::npos);
        COMPILER_EXPECT_TRUE(elfStr.find("_ZTI4Base") != std::string::npos);
        COMPILER_EXPECT_TRUE(elfStr.find("_ZTS4Base") != std::string::npos);
        COMPILER_EXPECT_TRUE(elfStr.find("_ZTV7Derived") != std::string::npos);

        opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        const auto exeRes = compiler::driver::CompilerDriver::compileSource(src, opts);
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
        compiler::driver::CompileOptions opts;
        opts.mode         = compiler::target::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
        opts.includeDirs.push_back(stdlibDir);
        const auto rttiExe = compiler::driver::CompilerDriver::compileSource(rttiSrc, opts);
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
        const auto ehExe        = compiler::driver::CompilerDriver::compileSource(ehSrc, opts);
        COMPILER_EXPECT_TRUE(ehExe.success);
        COMPILER_EXPECT_EQ(runElfExecutable(ehExe.elfBytes, "eh"), 34);
    }

    // 4. [ISO/IEC 14882:2024 §6.6 / §6.7 / §6.9] Linkage, static locals, init/dtor order, and TLS.
    {
        // 4a. Internal vs external vs weak ELF symbol bindings.
        const std::string linkSrc = R"(
static int s_internal = 1;
const int c_internal = 2;
extern const int c_external = 3;
extern const int c_fwd;
const int c_fwd = 4;
inline int inl_var = 5;
namespace {
    int anon_var = 6;
    int anon_fn() { return anon_var; }
}
int ext_var = 7;
int ext_fn() { return s_internal + c_internal + c_external + c_fwd + inl_var + anon_fn() + ext_var; }
)";
        compiler::driver::CompileOptions objOpts;
        objOpts.mode       = compiler::target::TargetMode::HostedUserspace;
        objOpts.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        const auto linkObj = compiler::driver::CompilerDriver::compileSource(linkSrc, objOpts);
        COMPILER_EXPECT_TRUE(linkObj.success);
        const std::string nmLink = runNmOnObject(linkObj.elfBytes, "linkage");
        COMPILER_EXPECT_TRUE(nmLink.find(" d s_internal") != std::string::npos);
        COMPILER_EXPECT_TRUE(nmLink.find(" r c_internal") != std::string::npos);
        COMPILER_EXPECT_TRUE(nmLink.find(" R c_external") != std::string::npos);
        COMPILER_EXPECT_TRUE(nmLink.find(" R c_fwd") != std::string::npos);
        COMPILER_EXPECT_TRUE(
            nmLink.find(" V inl_var") != std::string::npos || nmLink.find(" W inl_var") != std::string::npos);
        COMPILER_EXPECT_TRUE(nmLink.find(" d anon_var") != std::string::npos);
        COMPILER_EXPECT_TRUE(nmLink.find(" t _Z7anon_fnv") != std::string::npos);
        COMPILER_EXPECT_TRUE(nmLink.find(" D ext_var") != std::string::npos);
        COMPILER_EXPECT_TRUE(nmLink.find(" T _Z6ext_fnv") != std::string::npos);

        // 4b. Static local direct-init args, guard once, and reverse-order destruction with globals.
        const std::string staticLocalSrc = R"(
extern "C" int putchar(int);
struct G {
    char c;
    G(char ch) : c(ch) { putchar(c); }
    ~G() { putchar(c + 32); }
};
G g1('A');
void init_local() {
    static G loc('B');
}
int main() {
    init_local();
    init_local();
    putchar('|');
    return 0;
}
)";
        compiler::driver::CompileOptions exeOpts;
        exeOpts.mode         = compiler::target::TargetMode::HostedUserspace;
        exeOpts.targetTriple = "x86_64-unknown-linux-gnu";
        exeOpts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
        const auto slExe     = compiler::driver::CompilerDriver::compileSource(staticLocalSrc, exeOpts);
        COMPILER_EXPECT_TRUE(slExe.success);
        std::string slOut;
        COMPILER_EXPECT_EQ(runElfCaptureStdout(slExe.elfBytes, "static_local", slOut), 0);
        COMPILER_EXPECT_EQ(slOut, std::string("AB|ba"));

        // 4c. Global dynamic init order and reverse-order destruction via __cxa_atexit.
        const std::string globalOrderSrc = R"(
extern "C" int putchar(int);
struct G {
    char c;
    G(char ch) : c(ch) { putchar(c); }
    ~G() { putchar(c + 32); }
};
G g1('A');
G g2('B');
G g3('C');
int main() {
    putchar('|');
    return 0;
}
)";
        const auto goExe                 = compiler::driver::CompilerDriver::compileSource(globalOrderSrc, exeOpts);
        COMPILER_EXPECT_TRUE(goExe.success);
        std::string goOut;
        COMPILER_EXPECT_EQ(runElfCaptureStdout(goExe.elfBytes, "global_order", goOut), 0);
        COMPILER_EXPECT_EQ(goOut, std::string("ABC|cba"));

        // 4d. Automatic nested-scope reverse-order destruction.
        const std::string autoDtorSrc = R"(
int log_val = 0;
struct D {
    int id;
    D(int i) : id(i) {}
    ~D() { log_val = log_val * 10 + id; }
};
int main() {
    {
        D d1(1);
        {
            D d2(2);
            D d3(3);
        }
        D d4(4);
    }
    return (log_val == 3241) ? 0 : 1;
}
)";
        const auto adExe              = compiler::driver::CompilerDriver::compileSource(autoDtorSrc, exeOpts);
        COMPILER_EXPECT_TRUE(adExe.success);
        COMPILER_EXPECT_EQ(runElfExecutable(adExe.elfBytes, "auto_dtor"), 0);

        // 4e. Global and block-scope thread_local emit __cxa_thread_atexit for non-trivial dtors.
        const std::string tlsSrc = R"(
struct TL {
    int v;
    TL(int x) : v(x) {}
    ~TL() { v = 0; }
};
thread_local TL g_tl(7);
int read_tl() {
    thread_local TL l_tl(9);
    return g_tl.v + l_tl.v;
}
)";
        const auto tlsObj        = compiler::driver::CompilerDriver::compileSource(tlsSrc, objOpts);
        COMPILER_EXPECT_TRUE(tlsObj.success);
        const std::string nmTls = runNmOnObject(tlsObj.elfBytes, "tls_atexit");
        COMPILER_EXPECT_TRUE(nmTls.find("U __cxa_thread_atexit") != std::string::npos);
        COMPILER_EXPECT_TRUE(nmTls.find("U __cxa_atexit") == std::string::npos);
    }

    return 0;
}
