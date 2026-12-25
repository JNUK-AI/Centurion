/**
 * @file test_victorios_regressions.cpp
 * @brief Regression tests for compiler bugs discovered while building VictoriOS.
 * @verifies REQ-SYSV-3.2.3-01
 * @verifies REQ-CPP23-6.9.3.2-01
 * @verifies REQ-SDM-2.2-02
 * @verifies REQ-ELF-4.3-01
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdlib>
#include <filesystem>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

/**
 * @brief Compile C++23 source into a hosted Linux ELF64 executable or object.
 * @param src Source code text.
 * @param kind Output ELF artifact kind.
 * @param functionSections Enable separate function sections when true.
 * @return CompileResult produced by CompilerDriver.
 */
compiler::driver::CompileResult compileHosted(
    const std::string& src, compiler::x64::ELFOutputKind kind, bool functionSections = false)
{
    compiler::driver::CompileOptions opts;
    opts.mode             = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple     = "x86_64-unknown-linux-gnu";
    opts.outputKind       = kind;
    opts.optLevel         = compiler::target::OptLevel::O1;
    opts.functionSections = functionSections;
    return compiler::driver::CompilerDriver::compileSource(src, opts);
}

/**
 * @brief Execute a standalone ELF64 binary and return its exit status code.
 * @param elfBytes Executable ELF64 byte buffer.
 * @param tag Unique filename suffix for the temporary binary.
 * @return Process exit code, or -1 if execution fails.
 */
int runElf(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_vreg_" + tag + "_" + std::to_string(::getpid()));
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

} // namespace

/**
 * @brief Execute all VictoriOS compiler regression test cases.
 * @return Zero when all regression checks pass.
 */
int main()
{
    // 1. Forward-declared struct shadowing, packed return, and array reference deduction.
    {
        const std::string src = R"cpp(
            struct Msg;
            struct Msg {
                unsigned long a;
                unsigned long b;
                unsigned long c;
                unsigned long d;
                unsigned long e;
                unsigned long f;
                unsigned long g;
            };
            struct __attribute__((packed)) PackedRet {
                unsigned char tag;
                unsigned long val;
            };
            PackedRet makePacked(unsigned char t, unsigned long v) {
                PackedRet p;
                p.tag = t;
                p.val = v;
                return p;
            }
            template <typename T, unsigned long N>
            unsigned long arrLen(const T (&arr)[N]) {
                return N + arr[N - 1];
            }
            extern "C" int testMsgSize() {
                Msg m { };
                m.g = 7UL;
                return static_cast<int>(sizeof(m) + m.g);
            }
            int main() {
                PackedRet p = makePacked(3, 10UL);
                int vals[3] = { 1, 2, 4 };
                if (testMsgSize() != 63) return 1;
                if (p.tag != 3 || p.val != 10UL) return 2;
                if (arrLen(vals) != 7UL) return 3;
                return 0;
            }
        )cpp";
        const auto res        = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "fwd_packed_arrref"), 0);
    }

    // 2. Global and local struct/array NSDMIs, omitted ctor members, and in-place value init.
    {
        const std::string src = R"cpp(
            enum class Kind : unsigned char {
                Ok = 1,
                Unsupported = 0xFF
            };
            struct Handle {
                Kind kind { Kind::Unsupported };
            };
            struct Inner {
                unsigned long v { 11UL };
            };
            struct Outer {
                Inner inner;
                unsigned long x { 0UL };
                Outer() { x = 5UL; }
            };
            Handle g_handles[4] { };
            int main() {
                for (int i = 0; i < 4; ++i) {
                    if (static_cast<unsigned char>(g_handles[i].kind) != 0xFFU) {
                        return 1 + i;
                    }
                }
                Outer o;
                if (o.inner.v != 11UL || o.x != 5UL) {
                    return 10;
                }
                Inner in;
                in.v = 99UL;
                in = Inner { };
                if (in.v != 11UL) {
                    return 11;
                }
                return 0;
            }
        )cpp";
        const auto res        = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "nsdmi_ctor_inplace"), 0);
    }

    // 3. Postfix ops, 2D arrays, ref stripping in shifts, local char[], and array param decay.
    {
        const std::string src = R"cpp(
            struct StrView {
                const char* data { nullptr };
                unsigned long len { 0UL };
                StrView() = default;
                StrView(const char* s) : data(s) {
                    unsigned long n = 0UL;
                    while (s != nullptr && s[n] != '\0') {
                        ++n;
                    }
                    len = n;
                }
            };
            unsigned long readFirst(unsigned char arr[1]) {
                return static_cast<unsigned long>(arr[0] >> 4U);
            }
            int main() {
                int x = 3;
                if (x++ != 3 || x != 4) return 1;
                if (x-- != 4 || x != 3) return 2;
                unsigned char mat[2][4] { };
                mat[1][2] = 0x5AU;
                if (sizeof(mat) != 8UL) return 3;
                if (readFirst(&mat[1][2]) != 5UL) return 4;
                const char prefix[] = "/dev/pts/";
                if (prefix[0] != '/' || prefix[8] != '/' || prefix[9] != '\0') return 5;
                const StrView svs[] = { "hi", "world" };
                if (svs[0].len != 2UL || svs[1].len != 5UL) return 6;
                return 0;
            }
        )cpp";
        const auto res        = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "postfix_arr_decay"), 0);
    }

    // 4. Nested InitListExpr in struct arrays, assign braced-init-list, ternary struct, and copy assign.
    {
        const std::string src = R"cpp(
            struct Pair {
                unsigned long k;
                unsigned long v;
            };
            struct Holder {
                Pair p;
            };
            Pair pickPair(bool left, const Pair& a, const Pair& b) {
                return left ? a : b;
            }
            int main() {
                const Pair items[] = {
                    { 1UL, 10UL },
                    { 2UL, 20UL },
                };
                if (items[0].k != 1UL || items[1].v != 20UL) return 1;
                Pair dst[2] = { };
                dst[0] = { 3UL, 30UL };
                dst[1] = pickPair(false, dst[0], items[1]);
                if (dst[0].k != 3UL || dst[0].v != 30UL) return 2;
                if (dst[1].k != 2UL || dst[1].v != 20UL) return 3;
                Holder h { { 9UL, 99UL } };
                if (h.p.k != 9UL || h.p.v != 99UL) return 4;
                return 0;
            }
        )cpp";
        const auto res        = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "initlist_assign_ternary"), 0);
    }

    // 5. Lambda member capture, Struct*& capture, static MemberExpr call, and offset-0 array member decay.
    {
        const std::string src = R"cpp(
            struct Stream {
                int count { 0 };
                static int bonus() { return 7; }
                int run() {
                    Stream* ptr = this;
                    auto fn = [&]() {
                        ptr->count += Stream::bonus();
                    };
                    fn();
                    return ptr->count;
                }
            };
            struct ZoneRule {
                char stdName[8];
                char dstName[8];
            };
            void pickZone(const ZoneRule& tz, bool useDst, const char*& out) {
                if (useDst) {
                    out = tz.dstName;
                } else {
                    out = tz.stdName;
                }
            }
            int main() {
                Stream s;
                if (s.run() != 7 || s.bonus() != 7) return 1;
                ZoneRule tz { };
                tz.stdName[0] = 'U';
                tz.stdName[1] = 'T';
                tz.stdName[2] = 'C';
                tz.stdName[3] = '\0';
                const char* zone = nullptr;
                pickZone(tz, false, zone);
                if (zone == nullptr || zone[0] != 'U' || zone[2] != 'C') return 2;
                return 0;
            }
        )cpp";
        const auto res        = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "lambda_stream_zone"), 0);
    }

    // 6. Function pointer alias with typedef ref param, long double math, weak undef, and -ffunction-sections.
    {
        const std::string src = R"cpp(
            typedef unsigned int U32;
            namespace ns_loader {
                __attribute__((weak)) bool isActive() noexcept;
            }
            namespace {
                using LD = long double;
                using Kern2 = LD (*)(LD, LD, U32&);
                template <class T>
                T callKern(Kern2 k, T x, T y, U32& outFlags) {
                    LD r = k(static_cast<LD>(x), static_cast<LD>(y), outFlags);
                    return static_cast<T>(r);
                }
                LD addKern(LD a, LD b, U32& fl) {
                    fl = 42U;
                    return a + b;
                }
            }
            int main() {
                if (ns_loader::isActive != nullptr) {
                    return 1;
                }
                U32 flags = 0U;
                double sum = callKern<double>(addKern, 1.5, 2.25, flags);
                if (flags != 42U) return 2;
                if (sum < 3.74 || sum > 3.76) return 3;
                return 0;
            }
        )cpp";
        const auto res        = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable, true);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "fp_ld_weak_qref"), 0);
    }

    return 0;
}
