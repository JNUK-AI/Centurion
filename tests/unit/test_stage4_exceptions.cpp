/**
 * @file test_stage4_exceptions.cpp
 * @brief TDD unit, ELF64 DWARF, and runtime tests for Stage 4 Milestone 4.2 zero-cost exceptions.
 * @verifies REQ-CPP23-14-01
 * @verifies REQ-CPP23-14-02
 * @verifies REQ-CPP23-14-03
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <signal.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

/**
 * @brief Locate the repository stdlib directory relative to this source file.
 * @return Absolute path string to stdlib/.
 */
std::string findStdlibPath()
{
    return std::filesystem::path(COMPILER_TEST_STDLIB_DIR).string();
}

/**
 * @brief Compile C++23 source into a hosted Linux ELF64 executable or relocatable object.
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
 * @brief Execute a compiled ELF64 binary and return its raw waitpid status.
 * @param elfBytes Standalone ELF64 executable byte buffer.
 * @param tag Unique suffix for temporary executable filename.
 * @return Raw wait status from std::system, or -1 on write failure.
 */
int runElfRawStatus(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_m42_" + tag + "_" + std::to_string(::getpid()));
    if (!compiler::x64::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
        return -1;
    }
    std::string pathStr = tmpExe.string();
    const pid_t pid     = ::fork();
    int status          = -1;
    if (pid == 0) {
        char* argv[] = { pathStr.data(), nullptr };
        ::execv(pathStr.c_str(), argv);
        ::_exit(127);
    } else if (pid > 0) {
        while (::waitpid(pid, &status, 0) < 0) {
            if (errno != EINTR) {
                status = -1;
                break;
            }
        }
    }
    std::error_code ec;
    std::filesystem::remove(tmpExe, ec);
    return status;
}

/**
 * @brief Execute a compiled ELF64 binary and return its exit status code.
 * @param elfBytes Standalone ELF64 executable byte buffer.
 * @param tag Unique suffix for temporary executable filename.
 * @return Process exit status code, or -1 on abnormal termination.
 */
int runElf(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const int status = runElfRawStatus(elfBytes, tag);
    if (status < 0 || !WIFEXITED(status)) {
        return -1;
    }
    return WEXITSTATUS(status);
}

/**
 * @brief Run readelf on an ELF64 relocatable object and capture stdout.
 * @param objBytes Relocatable object ELF64 bytes.
 * @param flags Readelf command-line flags.
 * @param tag Unique temporary file suffix.
 * @return Captured readelf stdout text.
 */
std::string runReadelf(const std::vector<uint8_t>& objBytes, const std::string& flags, const std::string& tag)
{
    const std::filesystem::path tmpObj
        = std::filesystem::temp_directory_path() / ("ccc_m42_obj_" + tag + "_" + std::to_string(::getpid()) + ".o");
    if (!compiler::x64::ELF64Writer::writeToFile(tmpObj.string(), objBytes, false)) {
        return "";
    }
    const std::string cmd = "readelf " + flags + " " + tmpObj.string() + " 2>&1";
    FILE* pipe            = ::popen(cmd.c_str(), "r");
    std::string out;
    if (pipe != nullptr) {
        char buf[512];
        while (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
            out.append(buf);
        }
        ::pclose(pipe);
    }
    std::error_code ec;
    std::filesystem::remove(tmpObj, ec);
    return out;
}

} // namespace

int main()
{
    // 1. ELF64 DWARF .eh_frame (zPLR + CFI) & .gcc_except_table + COMDAT SHT_GROUP audit.
    {
        const std::string objSrc = R"(
            template <typename T>
            int tmpl_try(T x) {
                try {
                    if (x == 0) {
                        throw 9;
                    }
                    return x + 1;
                } catch (int e) {
                    return e;
                }
            }

            int regular_try(int x) {
                try {
                    if (x < 0) {
                        throw 4;
                    }
                    return x;
                } catch (int e) {
                    return e + 2;
                }
            }

            int main() {
                return tmpl_try(0) + regular_try(-1);
            }
        )";
        const auto res           = compileHosted(objSrc, compiler::x64::ELFOutputKind::RelocatableObject);
        COMPILER_EXPECT_TRUE(res.success);

        const std::string secOut = runReadelf(res.elfBytes, "-S -g", "sec");
        COMPILER_EXPECT_TRUE(secOut.find(".eh_frame") != std::string::npos);
        COMPILER_EXPECT_TRUE(secOut.find(".gcc_except_table") != std::string::npos);
        COMPILER_EXPECT_TRUE(secOut.find("COMDAT group section") != std::string::npos);
        COMPILER_EXPECT_TRUE(secOut.find(".gcc_except_table._Z8tmpl_tryIiEiT_") != std::string::npos);

        const std::string wfOut = runReadelf(res.elfBytes, "-wf", "wf");
        COMPILER_EXPECT_TRUE(wfOut.find("zPLR") != std::string::npos);
        COMPILER_EXPECT_TRUE(wfOut.find("DW_CFA_def_cfa_offset: 16") != std::string::npos);
        COMPILER_EXPECT_TRUE(wfOut.find("DW_CFA_offset: r6 (rbp)") != std::string::npos);
        COMPILER_EXPECT_TRUE(wfOut.find("DW_CFA_def_cfa_register: r6 (rbp)") != std::string::npos);
    }

    // 2. Ordered multi-catch, polymorphic derived-to-base catch, struct payload dtor, and pointer catch.
    {
        const std::string multiSrc = R"(
            struct Base {
                int b;
                Base(int v) : b(v) {}
                virtual ~Base() {}
                virtual int score() const { return b; }
            };
            struct Derived : public Base {
                int d;
                Derived(int bv, int dv) : Base(bv), d(dv) {}
                int score() const override { return b + d; }
            };

            int gPayloadDtor = 0;
            struct Payload {
                int v;
                Payload(int x) : v(x) {}
                Payload(const Payload& o) : v(o.v) {}
                ~Payload() { gPayloadDtor = gPayloadDtor + 1; }
            };

            void throwDerived(int a, int b) { throw Derived(a, b); }
            void throwPayload(int v) { throw Payload(v); }
            void throwPtr() {
                static Derived* dObj = new Derived(1, 2);
                throw dObj;
            }

            int main() {
                int acc = 0;
                try {
                    throwDerived(10, 5);
                } catch (const Derived& d) {
                    acc = acc + d.score();
                } catch (const Base&) {
                    acc = acc + 100;
                } catch (...) {
                    acc = acc + 200;
                }

                try {
                    throwPayload(20);
                } catch (const Payload& p) {
                    acc = acc + p.v;
                }
                acc = acc + gPayloadDtor;

                try {
                    throwDerived(4, 3);
                } catch (const Base& b) {
                    acc = acc + b.score();
                }

                try {
                    throwPtr();
                } catch (Base* bp) {
                    acc = acc + bp->score();
                }
                return acc;
            }
        )";
        const auto res             = compileHosted(multiSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "multi_catch"), 46);
    }

    // 3. Cross-frame RAII LIFO destructor unwinding and partial constructor throw (-O0 and -O2).
    {
        const std::string raiiSrc = R"(
            int gTrace = 0;
            int gPart = 0;

            struct Guard {
                int id;
                Guard(int i) : id(i) {}
                ~Guard() { gTrace = gTrace * 10 + id; }
            };

            void leaf() {
                Guard g3(3);
                Guard g4(4);
                throw 1;
            }

            void mid() {
                Guard g1(1);
                Guard g2(2);
                leaf();
            }

            struct Part {
                int tag;
                Part(int t, bool shouldThrow) : tag(t) {
                    if (shouldThrow) {
                        throw 2;
                    }
                }
                ~Part() { gPart = gPart + tag; }
            };

            struct Pair {
                Part first;
                Part second;
                Pair() : first(10, false), second(20, true) {}
            };

            int main() {
                try {
                    mid();
                } catch (int) {
                }
                try {
                    Pair p;
                } catch (int) {
                }
                return (gTrace == 4321 && gPart == 10) ? 77 : 1;
            }
        )";
        const auto resO0
            = compileHosted(raiiSrc, compiler::x64::ELFOutputKind::StaticExecutable, compiler::target::OptLevel::O0);
        COMPILER_EXPECT_TRUE(resO0.success);
        COMPILER_EXPECT_EQ(runElf(resO0.elfBytes, "raii_o0"), 77);

        const auto resO2
            = compileHosted(raiiSrc, compiler::x64::ELFOutputKind::StaticExecutable, compiler::target::OptLevel::O2);
        COMPILER_EXPECT_TRUE(resO2.success);
        COMPILER_EXPECT_EQ(runElf(resO2.elfBytes, "raii_o2"), 77);
    }

    // 4. Rethrow (throw;), nested catch stack, and function-try-blocks (free fn + ctor).
    {
        const std::string ftbSrc = R"(
            struct Base {
                int v;
                Base(int x) : v(x) {}
                virtual ~Base() {}
            };
            struct Derived : public Base {
                Derived(int x) : Base(x) {}
            };

            void rethrower() {
                try {
                    throw Derived(12);
                } catch (Base&) {
                    throw;
                }
            }

            int free_ftb(int x) try {
                if (x < 0) {
                    throw 9;
                }
                return x;
            } catch (int e) {
                return e + 1;
            }

            int gCtorCaught = 0;
            int failIfNeg(int x) {
                if (x < 0) {
                    throw 3;
                }
                return x;
            }
            struct CtorTry {
                int m;
                CtorTry(int x) try : m(failIfNeg(x)) {
                } catch (int e) {
                    gCtorCaught = e;
                }
            };

            int main() {
                int acc = 0;
                try {
                    rethrower();
                } catch (const Derived& d) {
                    acc = acc + d.v;
                }

                try {
                    throw 1;
                } catch (int) {
                    try {
                        throw 5;
                    } catch (int inner) {
                        acc = acc + inner;
                    }
                }

                acc = acc + free_ftb(-1);

                try {
                    CtorTry ct(-1);
                } catch (int) {
                    acc = acc + 4;
                }
                acc = acc + gCtorCaught;
                return acc;
            }
        )";
        const auto res           = compileHosted(ftbSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "rethrow_ftb"), 34);
    }

    // 5. noexcept termination (SIGABRT) & std::set_terminate.
    {
        const std::string noexcSrc = R"(
            void willThrow() { throw 1; }
            void guarded() noexcept { willThrow(); }
            int main() {
                try {
                    guarded();
                } catch (...) {
                    return 99;
                }
                return 0;
            }
        )";
        const auto res             = compileHosted(noexcSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
#if defined(__linux__)
        struct rlimit coreLimit {};
        COMPILER_EXPECT_EQ(::getrlimit(RLIMIT_CORE, &coreLimit), 0);
        COMPILER_EXPECT_EQ(coreLimit.rlim_cur, 1U);
        COMPILER_EXPECT_EQ(coreLimit.rlim_max, 1U);
#endif
        const int raw = runElfRawStatus(res.elfBytes, "noexcept_abort");
        COMPILER_EXPECT_TRUE(raw >= 0);
        COMPILER_EXPECT_TRUE(WIFSIGNALED(raw) && WTERMSIG(raw) == SIGABRT);

        const std::string termSrc = R"(
            #include <exception>
            extern "C" void _exit(int);
            void customTerm() { _exit(77); }
            void willThrow() { throw 1; }
            void guarded() noexcept { willThrow(); }
            int main() {
                std::set_terminate(customTerm);
                guarded();
                return 0;
            }
        )";
        const auto resTerm        = compileHosted(termSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(resTerm.success);
        COMPILER_EXPECT_EQ(runElf(resTerm.elfBytes, "set_terminate"), 77);
    }

    // 6. std::exception_ptr, std::current_exception, std::rethrow_exception, std::uncaught_exceptions.
    {
        const std::string eptrSrc = R"(
            #include <exception>

            int gUncaughtInDtor = -1;
            struct Probe {
                ~Probe() { gUncaughtInDtor = std::uncaught_exceptions(); }
            };

            void trigger() {
                Probe p;
                throw 14;
            }

            int main() {
                int u0 = std::uncaught_exceptions();
                std::exception_ptr saved;
                try {
                    trigger();
                } catch (int) {
                    saved = std::current_exception();
                }
                int res = 0;
                try {
                    if (saved) {
                        std::rethrow_exception(saved);
                    }
                } catch (int v) {
                    res = res + v;
                }

                std::exception_ptr made = std::make_exception_ptr(19);
                try {
                    std::rethrow_exception(made);
                } catch (int v) {
                    res = res + v;
                }

                return (u0 == 0 && gUncaughtInDtor == 1) ? res : 1;
            }
        )";
        const auto res            = compileHosted(eptrSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "exception_ptr"), 33);
    }

    // 7. [REQ-CPP23-14-02] noexcept(bool-expr) function types and -fno-exceptions / freestanding hygiene.
    {
        const std::string noexcFnTypeSrc = R"(
            int safeAdd(int a, int b) noexcept(true) { return a + b; }
            int main() {
                int (*fp)(int, int) noexcept = &safeAdd;
                return fp(20, 22);
            }
        )";
        const auto resFn = compileHosted(noexcFnTypeSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(resFn.success);
        COMPILER_EXPECT_EQ(runElf(resFn.elfBytes, "noexcept_fn_type"), 42);

        const std::string hygieneSrc = R"(
            struct Box {
                int x;
                int get() const noexcept { return x; }
                ~Box() {}
            };
            int compute(int a) noexcept {
                Box b { a };
                return b.get() + 1;
            }
        )";
        auto checkNoEhRuntime        = [&](const std::vector<uint8_t>& elfBytes) -> bool {
            const std::string elfStr(reinterpret_cast<const char*>(elfBytes.data()), elfBytes.size());
            return elfStr.find("__cxa_throw") == std::string::npos
                && elfStr.find("__cxa_begin_catch") == std::string::npos
                && elfStr.find("__gxx_personality_v0") == std::string::npos
                && elfStr.find("_Unwind_Resume") == std::string::npos
                && elfStr.find("__centurion_register_eh_frame") == std::string::npos
                && elfStr.find(".L__centurion_eh_reg") == std::string::npos;
        };

        compiler::driver::CompileOptions noEhOpts;
        noEhOpts.mode         = compiler::target::TargetMode::HostedUserspace;
        noEhOpts.targetTriple = "x86_64-unknown-linux-gnu";
        noEhOpts.outputKind   = compiler::x64::ELFOutputKind::RelocatableObject;
        noEhOpts.noExceptions = true;
        noEhOpts.noRtti       = true;
        const auto noEhObj    = compiler::driver::CompilerDriver::compileSource(hygieneSrc, noEhOpts);
        COMPILER_EXPECT_TRUE(noEhObj.success);
        COMPILER_EXPECT_TRUE(checkNoEhRuntime(noEhObj.elfBytes));

        compiler::driver::CompileOptions fsOpts;
        fsOpts.mode         = compiler::target::TargetMode::FreestandingKernel;
        fsOpts.targetTriple = "x86_64-unknown-victorios";
        fsOpts.outputKind   = compiler::x64::ELFOutputKind::RelocatableObject;
        fsOpts.noExceptions = true;
        fsOpts.noRtti       = true;
        const auto fsObj    = compiler::driver::CompilerDriver::compileSource(hygieneSrc, fsOpts);
        COMPILER_EXPECT_TRUE(fsObj.success);
        COMPILER_EXPECT_TRUE(checkNoEhRuntime(fsObj.elfBytes));
    }

    // Group 6 (REQ-CPP23-14-03): dynamic throw(...), noexcept function pointers, and noexcept override checks.
    {
        const std::string dynSpecSrc = R"cpp(
            struct ErrA { };
            void fnEmptyThrow() throw() { }
            void fnTypedThrow(int) throw(ErrA) { }
            int main() {
                void (*fpNoex)() noexcept = &fnEmptyThrow;
                void (*fpThrow)() throw() = &fnEmptyThrow;
                fpNoex();
                fpThrow();
                fnTypedThrow(1);
                return 17;
            }
        )cpp";
        const auto res               = compileHosted(dynSpecSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "phase16_exc_spec"), 17);

        const std::string badOverrideSrc = R"cpp(
            struct Base {
                virtual void run() noexcept { }
            };
            struct Derived : Base {
                void run() override { }
            };
            int main() { return 0; }
        )cpp";
        const auto badRes = compileHosted(badOverrideSrc, compiler::x64::ELFOutputKind::RelocatableObject);
        COMPILER_EXPECT_TRUE(!badRes.success);
    }

    return 0;
}
