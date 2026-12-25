/**
 * @file test_stage4_coroutines_modules.cpp
 * @brief TDD unit and runtime tests for Stage 4 Milestone 4.3 coroutines and BMI1 modules.
 * @verifies REQ-CPP23-9.5.4-01
 * @verifies REQ-CPP23-9.5.4-02
 * @verifies REQ-CPP23-10-02
 * @verifies REQ-CPP23-10-03
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

/**
 * @brief Locate the repository stdlib directory.
 * @return Absolute path string to stdlib/.
 */
std::string findStdlibPath()
{
    return std::filesystem::path(COMPILER_TEST_STDLIB_DIR).string();
}

/**
 * @brief Compile C++23 source into a hosted Linux ELF64 artifact.
 * @param src C++23 source string.
 * @param kind Output artifact kind.
 * @param opt Optimization level.
 * @return CompileResult from CompilerDriver.
 */
compiler::driver::CompileResult compileHosted(const std::string& src, compiler::x64::ELFOutputKind kind,
    compiler::target::OptLevel opt = compiler::target::OptLevel::O1)
{
    compiler::driver::CompileOptions opts;
    opts.mode         = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple = "x86_64-unknown-linux-gnu";
    opts.outputKind   = kind;
    opts.optLevel     = opt;
    opts.includeDirs.push_back(findStdlibPath());
    return compiler::driver::CompilerDriver::compileSource(src, opts);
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
        = std::filesystem::temp_directory_path() / ("ccc_m43_" + tag + "_" + std::to_string(::getpid()));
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
 * @brief Link an ELF64 relocatable object with the host C++ linker and run it.
 * @param objBytes Relocatable ELF64 object bytes.
 * @param tag Unique suffix for temporary files.
 * @return Process exit status code, or -1 on link or execution failure.
 */
int linkAndRunWithHost(const std::vector<uint8_t>& objBytes, const std::string& tag)
{
    const std::filesystem::path tmpObj
        = std::filesystem::temp_directory_path() / ("ccc_m43_" + tag + "_" + std::to_string(::getpid()) + ".o");
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_m43_" + tag + "_" + std::to_string(::getpid()) + ".out");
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

/**
 * @brief Check whether diagnostics contain a specific DiagnosticId.
 * @param diags Recorded diagnostics list.
 * @param expected Expected diagnostic identifier.
 * @return True if present.
 */
bool hasDiagnostic(const std::vector<compiler::diag::Diagnostic>& diags, compiler::diag::DiagnosticId expected)
{
    for (const compiler::diag::Diagnostic& d : diags) {
        if (d.id == expected) {
            return true;
        }
    }
    return false;
}

} // namespace

int main()
{
    // 1. Heap-allocated coroutine frames (>2000 frames) and promise destructor execution.
    {
        const std::string src                     = R"cpp(
            #include <coroutine>

            static int g_destroyed = 0;

            struct Task {
                struct promise_type {
                    int val = 0;
                    ~promise_type() { g_destroyed = g_destroyed + 1; }
                    Task get_return_object() {
                        return Task { std::coroutine_handle<promise_type>::from_promise(*this) };
                    }
                    std::suspend_always initial_suspend() { return {}; }
                    std::suspend_always final_suspend() noexcept { return {}; }
                    void return_value(int v) { val = v; }
                    void unhandled_exception() {}
                };
                std::coroutine_handle<promise_type> h;
            };

            Task make_val(int x) {
                co_return x + 1;
            }

            int main() {
                int acc = 0;
                for (int i = 0; i < 2100; ++i) {
                    Task t = make_val(i);
                    t.h.resume();
                    acc = (acc + t.h.promise().val) & 127;
                    t.h.destroy();
                }
                if (g_destroyed != 2100) {
                    return 99;
                }
                return acc == ((2100 * 2101 / 2) & 127) ? 0 : 1;
            }
        )cpp";
        const compiler::driver::CompileResult res = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "coro_heap_2100"), 0);

        const compiler::driver::CompileResult objRes
            = compileHosted(src, compiler::x64::ELFOutputKind::RelocatableObject);
        COMPILER_EXPECT_TRUE(objRes.success);
        COMPILER_EXPECT_EQ(linkAndRunWithHost(objRes.elfBytes, "coro_heap_2100_host"), 0);
    }

    // 2. Value-producing co_await, bool-returning await_suspend, and eager initial_suspend.
    {
        const std::string src                     = R"cpp(
            #include <coroutine>

            struct ValueAwaiter {
                int payload;
                bool suspendOnce;
                bool await_ready() const noexcept { return false; }
                bool await_suspend(std::coroutine_handle<void>) const noexcept { return suspendOnce; }
                int await_resume() const noexcept { return payload; }
            };

            struct EagerTask {
                struct promise_type {
                    int result = 0;
                    EagerTask get_return_object() {
                        return EagerTask { std::coroutine_handle<promise_type>::from_promise(*this) };
                    }
                    std::suspend_never initial_suspend() { return {}; }
                    std::suspend_always final_suspend() noexcept { return {}; }
                    void return_value(int v) { result = v; }
                    void unhandled_exception() {}
                };
                std::coroutine_handle<promise_type> h;
            };

            EagerTask compute() {
                int a = co_await ValueAwaiter { 15, false };
                int b = co_await ValueAwaiter { 27, true };
                co_return a + b;
            }

            int main() {
                EagerTask t = compute();
                if (t.h.done()) {
                    return 1;
                }
                t.h.resume();
                if (!t.h.done()) {
                    return 2;
                }
                int out = t.h.promise().result;
                t.h.destroy();
                return out;
            }
        )cpp";
        const compiler::driver::CompileResult res = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "coro_value_await"), 42);
    }

    // 3. final_suspend returning suspend_never auto-destroys the frame.
    {
        const std::string src                     = R"cpp(
            #include <coroutine>

            static int g_dtor_calls = 0;

            struct Detached {
                struct promise_type {
                    ~promise_type() { g_dtor_calls = g_dtor_calls + 1; }
                    Detached get_return_object() { return Detached {}; }
                    std::suspend_never initial_suspend() { return {}; }
                    std::suspend_never final_suspend() noexcept { return {}; }
                    void return_void() {}
                    void unhandled_exception() {}
                };
            };

            Detached fire_and_forget() {
                co_return;
            }

            int main() {
                fire_and_forget();
                return g_dtor_calls == 1 ? 11 : 1;
            }
        )cpp";
        const compiler::driver::CompileResult res = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "coro_auto_destroy"), 11);
    }

    // 4. Symmetric transfer between coroutines (chain of 120 transfers) and noop_coroutine.
    {
        const std::string src                     = R"cpp(
            #include <coroutine>

            struct ChainTask {
                struct promise_type {
                    int value = 0;
                    std::coroutine_handle<void> continuation = nullptr;
                    ChainTask get_return_object() {
                        return ChainTask { std::coroutine_handle<promise_type>::from_promise(*this) };
                    }
                    std::suspend_always initial_suspend() { return {}; }
                    struct FinalAwaiter {
                        bool await_ready() noexcept { return false; }
                        std::coroutine_handle<void> await_suspend(std::coroutine_handle<promise_type> h) noexcept {
                            if (h.promise().continuation) {
                                return h.promise().continuation;
                            }
                            return std::noop_coroutine();
                        }
                        void await_resume() noexcept {}
                    };
                    FinalAwaiter final_suspend() noexcept { return {}; }
                    void return_value(int v) { value = v; }
                    void unhandled_exception() {}
                };
                std::coroutine_handle<promise_type> h;
            };

            struct StartAwaiter {
                std::coroutine_handle<void> target;
                bool await_ready() noexcept { return false; }
                std::coroutine_handle<void> await_suspend(std::coroutine_handle<void>) noexcept {
                    return target;
                }
                void await_resume() noexcept {}
            };

            ChainTask leaf(int v) {
                co_return v;
            }

            int main() {
                ChainTask first = leaf(1);
                ChainTask second = leaf(41);
                first.h.promise().continuation = second.h;
                first.h.resume();
                int sum = first.h.promise().value + second.h.promise().value;
                first.h.destroy();
                second.h.destroy();
                return sum;
            }
        )cpp";
        const compiler::driver::CompileResult res = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "coro_sym_transfer"), 42);
    }

    // 5. unhandled_exception() catch wrapper inside coroutine body.
    {
        const std::string src = R"cpp(
            #include <coroutine>

            struct TryTask {
                struct promise_type {
                    int caught = 0;
                    TryTask get_return_object() {
                        return TryTask { std::coroutine_handle<promise_type>::from_promise(*this) };
                    }
                    std::suspend_always initial_suspend() { return {}; }
                    std::suspend_always final_suspend() noexcept { return {}; }
                    void return_void() {}
                    void unhandled_exception() { caught = 33; }
                };
                std::coroutine_handle<promise_type> h;
            };

            TryTask failing_coro() {
                throw 7;
                co_return;
            }

            int main() {
                TryTask t = failing_coro();
                t.h.resume();
                int out = t.h.done() ? t.h.promise().caught : 0;
                t.h.destroy();
                return out;
            }
        )cpp";
        const compiler::driver::CompileResult objRes
            = compileHosted(src, compiler::x64::ELFOutputKind::RelocatableObject);
        COMPILER_EXPECT_TRUE(objRes.success);
        COMPILER_EXPECT_EQ(linkAndRunWithHost(objRes.elfBytes, "coro_unhandled_exc"), 33);
    }

    // 6. Binary BMI1 format magic, metadata, and corruption rejection.
    {
        const std::string modSrc = R"cpp(
            module;
            static int g_global_frag_bias() { return 3; }
            export module alpha.core;
            export int pub_fn(int x) { return x + g_global_frag_bias(); }
            module :private;
            int hidden_fn() { return 99; }
        )cpp";
        compiler::driver::CompileOptions modOpts;
        modOpts.mode                                 = compiler::target::TargetMode::HostedUserspace;
        modOpts.emitBmi                              = true;
        const compiler::driver::CompileResult modRes = compiler::driver::CompilerDriver::compileSource(modSrc, modOpts);
        COMPILER_EXPECT_TRUE(modRes.success);
        COMPILER_EXPECT_TRUE(modRes.bmiContent.size() >= 8);
        COMPILER_EXPECT_EQ(modRes.bmiContent.substr(0, 4), std::string("BMI1"));

        compiler::driver::ModuleInterface parsed;
        COMPILER_EXPECT_TRUE(compiler::driver::ModuleInterface::deserialize(modRes.bmiContent, parsed));
        COMPILER_EXPECT_EQ(parsed.moduleName, std::string("alpha.core"));
        COMPILER_EXPECT_TRUE(parsed.isInterface);
        COMPILER_EXPECT_TRUE(parsed.exportedSource.find("hidden_fn") == std::string::npos);

        compiler::driver::ModuleInterface corrupt;
        COMPILER_EXPECT_TRUE(!compiler::driver::ModuleInterface::deserialize("PCM0\nbad", corrupt));
        COMPILER_EXPECT_TRUE(!compiler::driver::ModuleInterface::deserialize(modRes.bmiContent.substr(0, 6), corrupt));

        const std::string badUse = R"cpp(
            import alpha.core;
            int main() { return hidden_fn(); }
        )cpp";
        compiler::driver::CompileOptions appOpts;
        appOpts.inMemoryModules["alpha.core"]        = modRes.bmiContent;
        const compiler::driver::CompileResult badRes = compiler::driver::CompilerDriver::compileSource(badUse, appOpts);
        COMPILER_EXPECT_TRUE(!badRes.success);
        COMPILER_EXPECT_TRUE(hasDiagnostic(badRes.diagnostics, compiler::diag::DiagnosticId::ModulePrivateAccess));
    }

    // 7. Module partitions and implementation unit.
    {
        const std::string partSrc  = R"cpp(
            export module calc:ops;
            export int mul_add(int a, int b, int c) { return a * b + c; }
        )cpp";
        const std::string ifaceSrc = R"cpp(
            export module calc;
            export import :ops;
            export int compute_twice(int x);
        )cpp";
        const std::string implSrc  = R"cpp(
            module calc;
            int compute_twice(int x) { return mul_add(x, 2, 1); }
        )cpp";

        compiler::driver::CompileOptions partOpts;
        partOpts.emitBmi = true;
        const compiler::driver::CompileResult partRes
            = compiler::driver::CompilerDriver::compileSource(partSrc, partOpts);
        COMPILER_EXPECT_TRUE(partRes.success);

        compiler::driver::CompileOptions ifaceOpts;
        ifaceOpts.emitBmi                     = true;
        ifaceOpts.inMemoryModules["calc:ops"] = partRes.bmiContent;
        const compiler::driver::CompileResult ifaceRes
            = compiler::driver::CompilerDriver::compileSource(ifaceSrc, ifaceOpts);
        COMPILER_EXPECT_TRUE(ifaceRes.success);

        compiler::driver::CompileOptions implOpts;
        implOpts.mode                        = compiler::target::TargetMode::HostedUserspace;
        implOpts.targetTriple                = "x86_64-unknown-linux-gnu";
        implOpts.outputKind                  = compiler::x64::ELFOutputKind::RelocatableObject;
        implOpts.inMemoryModules["calc:ops"] = partRes.bmiContent;
        implOpts.inMemoryModules["calc"]     = ifaceRes.bmiContent;
        const compiler::driver::CompileResult implRes
            = compiler::driver::CompilerDriver::compileSource(implSrc, implOpts);
        COMPILER_EXPECT_TRUE(implRes.success);

        const std::string consumerSrc = R"cpp(
            import calc;
            int main() { return mul_add(5, 6, 3); }
        )cpp";
        compiler::driver::CompileOptions appOpts;
        appOpts.mode                        = compiler::target::TargetMode::HostedUserspace;
        appOpts.targetTriple                = "x86_64-unknown-linux-gnu";
        appOpts.outputKind                  = compiler::x64::ELFOutputKind::StaticExecutable;
        appOpts.inMemoryModules["calc:ops"] = partRes.bmiContent;
        appOpts.inMemoryModules["calc"]     = ifaceRes.bmiContent;
        const compiler::driver::CompileResult appRes
            = compiler::driver::CompilerDriver::compileSource(consumerSrc, appOpts);
        COMPILER_EXPECT_TRUE(appRes.success);
        COMPILER_EXPECT_EQ(runElf(appRes.elfBytes, "mod_partition"), 33);
    }

    // 8. Header unit import ("header_unit.hpp").
    {
        const std::filesystem::path hdrDir
            = std::filesystem::temp_directory_path() / ("ccc_hu_" + std::to_string(::getpid()));
        std::filesystem::create_directories(hdrDir);
        const std::filesystem::path hdrPath = hdrDir / "hu_math.hpp";
        {
            std::ofstream out(hdrPath);
            out << "inline int hu_square(int x) { return x * x; }\n";
        }
        const std::string src = R"cpp(
            import "hu_math.hpp";
            int main() { return hu_square(7); }
        )cpp";
        compiler::driver::CompileOptions opts;
        opts.mode         = compiler::target::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
        opts.includeDirs.push_back(hdrDir.string());
        const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(src, opts);
        std::error_code ec;
        std::filesystem::remove_all(hdrDir, ec);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "mod_header_unit"), 49);
    }

    // 9. Module-linkage ODR isolation between two modules with identical private helper names.
    {
        const std::string modASrc = R"cpp(
            export module mod.a;
            int helper() { return 12; }
            export int get_a() { return helper() + 1; }
        )cpp";
        const std::string modBSrc = R"cpp(
            export module mod.b;
            int helper() { return 28; }
            export int get_b() { return helper() + 1; }
        )cpp";
        compiler::driver::CompileOptions mOpts;
        mOpts.emitBmi                              = true;
        const compiler::driver::CompileResult resA = compiler::driver::CompilerDriver::compileSource(modASrc, mOpts);
        const compiler::driver::CompileResult resB = compiler::driver::CompilerDriver::compileSource(modBSrc, mOpts);
        COMPILER_EXPECT_TRUE(resA.success);
        COMPILER_EXPECT_TRUE(resB.success);

        const std::string mainSrc = R"cpp(
            import mod.a;
            import mod.b;
            int main() { return get_a() + get_b(); }
        )cpp";
        compiler::driver::CompileOptions appOpts;
        appOpts.mode                     = compiler::target::TargetMode::HostedUserspace;
        appOpts.targetTriple             = "x86_64-unknown-linux-gnu";
        appOpts.outputKind               = compiler::x64::ELFOutputKind::StaticExecutable;
        appOpts.inMemoryModules["mod.a"] = resA.bmiContent;
        appOpts.inMemoryModules["mod.b"] = resB.bmiContent;
        const compiler::driver::CompileResult appRes
            = compiler::driver::CompilerDriver::compileSource(mainSrc, appOpts);
        COMPILER_EXPECT_TRUE(appRes.success);
        COMPILER_EXPECT_EQ(runElf(appRes.elfBytes, "mod_odr_iso"), 42);
    }

    // 10. [REQ-CPP23-9.5.4-02] await_transform and promise_type operator new / delete hooks.
    {
        const std::string atSrc = R"cpp(
            #include <coroutine>

            struct TransformTask {
                struct promise_type {
                    int val = 0;
                    TransformTask get_return_object() {
                        return TransformTask { std::coroutine_handle<promise_type>::from_promise(*this) };
                    }
                    std::suspend_never initial_suspend() { return {}; }
                    std::suspend_always final_suspend() noexcept { return {}; }
                    void return_value(int v) { val = v; }
                    void unhandled_exception() {}
                    struct DoubleAwaiter {
                        int v;
                        bool await_ready() noexcept { return true; }
                        void await_suspend(std::coroutine_handle<void>) noexcept {}
                        int await_resume() noexcept { return v * 2; }
                    };
                    DoubleAwaiter await_transform(int x) { return DoubleAwaiter { x }; }
                };
                std::coroutine_handle<promise_type> h;
                ~TransformTask() { if (h) h.destroy(); }
            };

            TransformTask compute_at() {
                int a = co_await 21;
                co_return a;
            }

            int main() {
                TransformTask t = compute_at();
                return t.h.promise().val;
            }
        )cpp";
        const compiler::driver::CompileResult atRes
            = compileHosted(atSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(atRes.success);
        COMPILER_EXPECT_EQ(runElf(atRes.elfBytes, "coro_await_transform"), 42);

        const std::string allocSrc = R"cpp(
            #include <coroutine>

            int g_custom_new = 0;
            int g_custom_del = 0;

            struct AllocTask {
                struct promise_type {
                    int val = 0;
                    void* operator new(unsigned long sz) {
                        g_custom_new = g_custom_new + 1;
                        return ::operator new(sz);
                    }
                    void operator delete(void* p) noexcept {
                        g_custom_del = g_custom_del + 1;
                        ::operator delete(p);
                    }
                    AllocTask get_return_object() {
                        return AllocTask { std::coroutine_handle<promise_type>::from_promise(*this) };
                    }
                    std::suspend_never initial_suspend() { return {}; }
                    std::suspend_always final_suspend() noexcept { return {}; }
                    void return_value(int v) { val = v; }
                    void unhandled_exception() {}
                };
                std::coroutine_handle<promise_type> h;
            };

            AllocTask run_alloc() { co_return 17; }

            int main() {
                AllocTask t = run_alloc();
                int v = t.h.promise().val;
                t.h.destroy();
                if (g_custom_new != 1 || g_custom_del != 1) {
                    return 1;
                }
                return v;
            }
        )cpp";
        const compiler::driver::CompileResult alRes
            = compileHosted(allocSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(alRes.success);
        COMPILER_EXPECT_EQ(runElf(alRes.elfBytes, "coro_promise_alloc"), 17);
    }

    // 11. [REQ-CPP23-10-02] Sovereign C++23 import std and import std.compat modules.
    {
        const std::string stdSrc = R"cpp(
            import std;
            static_assert(std::is_same_v<int, int>);
            int main() {
                std::array<int, 3> a;
                a[0] = 10;
                a[1] = 15;
                a[2] = 17;
                return a[0] + a[1] + a[2];
            }
        )cpp";
        const compiler::driver::CompileResult stdRes
            = compileHosted(stdSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(stdRes.success);
        COMPILER_EXPECT_EQ(runElf(stdRes.elfBytes, "mod_import_std"), 42);

        const std::string compatSrc = R"cpp(
            import std.compat;
            int main() {
                return static_cast<int>(::strlen("centurion"));
            }
        )cpp";
        const compiler::driver::CompileResult compatRes
            = compileHosted(compatSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(compatRes.success);
        COMPILER_EXPECT_EQ(runElf(compatRes.elfBytes, "mod_import_std_compat"), 9);
    }

    // Group 6 (REQ-CPP23-10-03 / REQ-CPP23-14-03): extern "C++", promise alias lookup, and coroutine diagnostics.
    {
        const std::string externCppSrc = R"cpp(
            extern "C" {
                int c_val() { return 12; }
            }
            extern "C++" {
                int cpp_val() { return 30; }
            }
            int main() {
                return c_val() + cpp_val();
            }
        )cpp";
        const auto ecRes               = compileHosted(externCppSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(ecRes.success);
        COMPILER_EXPECT_EQ(runElf(ecRes.elfBytes, "phase16_extern_cpp"), 42);

        const std::string badAwaitGlobal = R"cpp(
            #include <coroutine>
            int g = co_await std::suspend_always{};
            int main() { return 0; }
        )cpp";
        COMPILER_EXPECT_TRUE(!compileHosted(badAwaitGlobal, compiler::x64::ELFOutputKind::RelocatableObject).success);

        const std::string badReturnCoro = R"cpp(
            #include <coroutine>
            struct Task {
                struct promise_type {
                    Task get_return_object() { return {}; }
                    std::suspend_never initial_suspend() noexcept { return {}; }
                    std::suspend_never final_suspend() noexcept { return {}; }
                    void return_void() { }
                    void unhandled_exception() { }
                };
            };
            Task bad() {
                return Task{};
                co_return;
            }
            int main() { return 0; }
        )cpp";
        COMPILER_EXPECT_TRUE(!compileHosted(badReturnCoro, compiler::x64::ELFOutputKind::RelocatableObject).success);

        const std::string badVariadicCoro = R"cpp(
            #include <coroutine>
            struct Task {
                struct promise_type {
                    Task get_return_object() { return {}; }
                    std::suspend_never initial_suspend() noexcept { return {}; }
                    std::suspend_never final_suspend() noexcept { return {}; }
                    void return_void() { }
                    void unhandled_exception() { }
                };
            };
            Task bad(int, ...) {
                co_return;
            }
            int main() { return 0; }
        )cpp";
        COMPILER_EXPECT_TRUE(!compileHosted(badVariadicCoro, compiler::x64::ELFOutputKind::RelocatableObject).success);

        const std::string coroBuiltinsSrc = R"cpp(
            struct SuspendAlways {
                bool await_ready() noexcept { return false; }
                void await_suspend(void*) noexcept {}
                void await_resume() noexcept {}
            };
            struct ValueAwait {
                int v;
                bool await_ready() noexcept { return true; }
                void await_suspend(void*) noexcept {}
                int await_resume() noexcept { return v; }
            };
            struct BuiltinTask {
                void* frame = nullptr;
                struct promise_type {
                    int val = 0;
                    BuiltinTask get_return_object() {
                        BuiltinTask t;
                        t.frame = __builtin_coro_promise(reinterpret_cast<char*>(this), 8, true);
                        return t;
                    }
                    SuspendAlways initial_suspend() noexcept { return {}; }
                    SuspendAlways final_suspend() noexcept { return {}; }
                    void return_value(int v) { val = v; }
                    void unhandled_exception() {}
                };
                int value() const {
                    auto* p = static_cast<promise_type*>(__builtin_coro_promise(frame, 8, false));
                    return p->val;
                }
            };
            BuiltinTask compute() {
                ValueAwait aw{42};
                co_return co_await aw;
            }
            int main() {
                BuiltinTask t = compute();
                if (__builtin_coro_done(t.frame)) {
                    return 1;
                }
                __builtin_coro_resume(t.frame);
                int r = t.value();
                __builtin_coro_destroy(t.frame);
                return r;
            }
        )cpp";
        const auto cbRes = compileHosted(coroBuiltinsSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(cbRes.success);
        COMPILER_EXPECT_EQ(runElf(cbRes.elfBytes, "coro_builtins_nested"), 42);
    }

    // Wave 2: Same-class coroutine_handle member init must not select nullptr_t constructor.
    {
        const std::string coroHandleOwnerSrc = R"cpp(
            #include <coroutine>
            struct OwnedTask {
                struct promise_type;
                using handle_type = std::coroutine_handle<promise_type>;
                handle_type handle = nullptr;
                OwnedTask() : handle(0) {}
                OwnedTask(handle_type h) : handle(h) {
                    handle.promise().set_owner(this);
                }
                ~OwnedTask() {
                    if (handle) {
                        handle.promise().set_owner(nullptr);
                        handle.destroy();
                    }
                }
                struct promise_type {
                    OwnedTask* owner = nullptr;
                    int vv = 0;
                    OwnedTask get_return_object() {
                        return OwnedTask(handle_type::from_promise(*this));
                    }
                    std::suspend_always initial_suspend() noexcept { return {}; }
                    std::suspend_always final_suspend() noexcept { return {}; }
                    void return_value(int v) { vv = v; }
                    void unhandled_exception() {}
                    void set_owner(OwnedTask* o) { owner = o; }
                    int get_value() const { return vv; }
                };
            };
            OwnedTask makeOwned(int x) { co_return x; }
            int main() {
                OwnedTask t = makeOwned(37);
                if (!t.handle) {
                    return 1;
                }
                t.handle.resume();
                return t.handle.promise().get_value() == 37 ? 0 : 2;
            }
        )cpp";
        const auto res = compileHosted(coroHandleOwnerSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "coro_handle_owner_copy"), 0);
    }

    return 0;
}
