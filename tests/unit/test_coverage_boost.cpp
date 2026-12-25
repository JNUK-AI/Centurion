/**
 * @file test_coverage_boost.cpp
 * @brief Comprehensive unit tests targeting uncovered edge paths across Lexer, Preprocessor, Parser, Verifiers, Sema,
 * HIR, ABIInfo, X64, and Driver.
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/hir/ABIInfo.hpp"
#include "compiler/hir/HIR.hpp"
#include "compiler/hir/HIRVerifier.hpp"
#include "compiler/lex/Lexer.hpp"
#include "compiler/lex/Preprocessor.hpp"
#include "compiler/parse/ASTVerifier.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdlib>
#include <filesystem>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace {

/**
 * @brief Locate repository stdlib directory relative to this source file.
 * @return Absolute path string to stdlib/.
 */
std::string findStdlibPath()
{
    const std::filesystem::path thisFile(__FILE__);
    return (thisFile.parent_path().parent_path().parent_path() / "stdlib").string();
}

/**
 * @brief Write an executable ELF64 buffer to disk, run it, and return its exit status.
 * @param elfBytes Standalone ELF64 ET_EXEC binary bytes.
 * @param tag Unique temp filename suffix.
 * @return Child process exit code, or -1 on execution error.
 */
int runElfExecutable(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_cov_" + tag + "_" + std::to_string(getpid()));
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

int main()
{
    const std::string stdlibDir = findStdlibPath();

    // 1. Direct ABIInfo::computeItaniumLayout(const Type&) coverage across all scalar/pointer kinds.
    {
        const compiler::target::TargetInfo target = compiler::target::TargetInfo::forVictoriosUserspace();
        const compiler::hir::ABIInfo abi(target);

        compiler::parse::Type tVoid;
        tVoid.base = compiler::parse::BaseTypeKind::Void;
        COMPILER_EXPECT_EQ(abi.computeItaniumLayout(tVoid).sizeBytes, 0ULL);

        compiler::parse::Type tInt8;
        tInt8.base = compiler::parse::BaseTypeKind::Int8;
        COMPILER_EXPECT_EQ(abi.computeItaniumLayout(tInt8).sizeBytes, 1ULL);

        compiler::parse::Type tUInt16;
        tUInt16.base = compiler::parse::BaseTypeKind::UInt16;
        COMPILER_EXPECT_EQ(abi.computeItaniumLayout(tUInt16).sizeBytes, 2ULL);

        compiler::parse::Type tEnum;
        tEnum.base = compiler::parse::BaseTypeKind::Enum;
        COMPILER_EXPECT_EQ(abi.computeItaniumLayout(tEnum).sizeBytes, 4ULL);

        compiler::parse::Type tPtr;
        tPtr.base         = compiler::parse::BaseTypeKind::Int8;
        tPtr.pointerDepth = 1;
        COMPILER_EXPECT_EQ(abi.computeItaniumLayout(tPtr).sizeBytes, 8ULL);
        COMPILER_EXPECT_EQ(abi.sysVParamRegisterIndex(0), 0);
        COMPILER_EXPECT_EQ(abi.sysVParamRegisterIndex(7), -1);
    }

    // 2. Typedef declarations, compound assignments (+=, -=, *=, /=, %=, &=, |=, ^=, <<=, >>=), and 8/16/unsigned ops.
    {
        const std::string src = R"cpp(
            typedef int i32_t;
            typedef unsigned int u32_t;

            struct Acc {
                i32_t val;
            };

            int run_ops() {
                i32_t x = 20;
                x += 5;
                x -= 3;
                x *= 2;
                x /= 4;
                x %= 7;
                x |= 8;
                x &= 15;
                x ^= 3;
                x <<= 2;
                x >>= 1;

                Acc a;
                a.val = 10;
                a.val += 6;
                a.val -= 2;
                a.val *= 3;
                a.val /= 7;

                unsigned char b = 12;
                unsigned short s = 300;
                u32_t u = static_cast<u32_t>(s) % 17U + static_cast<u32_t>(b);
                u >>= 1U;
                return x + a.val + static_cast<int>(u);
            }

            int main() {
                return run_ops();
            }
        )cpp";
        compiler::driver::CompileOptions opts;
        opts.mode         = compiler::target::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
        opts.optLevel     = compiler::target::OptLevel::O1;

        const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(src, opts);
        COMPILER_EXPECT_TRUE(res.success);
        // x: 20->25->22->44->11->4->12->12->15->60->30; a.val: 10->16->14->42->6; u: (300%17+12=11+12=23)>>1=11 =>
        // 30+6+11=47.
        COMPILER_EXPECT_EQ(runElfExecutable(res.elfBytes, "compound_assign"), 47);
    }

    // 3. Sema constexpr evaluator + template cloning over diverse Expr/Stmt kinds.
    {
        const std::string src = R"cpp(
            constexpr int ce_ops(int a, int b) {
                int x = (a * 3 + b) % 10;
                int m = (x & 7) | (1 ^ 2);
                int sh = (m << 2) >> 1;
                bool ok = (a != b) && (a < b || false) && (a <= b) && (b > a) && (b >= a);
                int neg = -sh;
                int inv = ~neg;
                int i = 0;
                while (i < 3) {
                    ++i;
                    if (i == 2) {
                        continue;
                    }
                    inv = inv + 1;
                }
                return ok ? (inv + (!false ? 1 : 0)) : 0;
            }
            static_assert(ce_ops(4, 7) > 0, "ce_ops failed");

            template <typename T>
            T clone_rich(T v) {
                static_assert(sizeof(T) >= 1, "size check");
                int al = static_cast<int>(alignof(T));
                const char* msg = "tmpl";
                int bonus = (msg[0] == 't') ? 1 : 0;
                T acc = v;
                int k = 0;
                while (k < 2) {
                    ++k;
                    if (k == 2) {
                        break;
                    }
                    acc = acc + static_cast<T>(al + bonus);
                }
                if consteval {
                    return acc;
                } else {
                    try {
                        if (acc < 0) {
                            throw acc;
                        }
                    } catch (T caught) {
                        return caught;
                    }
                    return acc;
                }
            }

            template <typename T>
            struct Wrapper {
                T bias;
                Wrapper(T b) : bias(b) {}
                T eval(T x) const {
                    return this->bias + x;
                }
            };

            int main() {
                Wrapper<int> w(4);
                return clone_rich<int>(10) + w.eval(3);
            }
        )cpp";
        compiler::driver::CompileOptions opts;
        opts.mode                                 = compiler::target::TargetMode::HostedUserspace;
        opts.targetTriple                         = "x86_64-unknown-linux-gnu";
        opts.outputKind                           = compiler::x64::ELFOutputKind::StaticExecutable;
        const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(src, opts);
        COMPILER_EXPECT_TRUE(res.success);
        // 10 + (4 + 1) + (4 + 3) = 22.
        COMPILER_EXPECT_EQ(runElfExecutable(res.elfBytes, "sema_clone_ce"), 22);
    }

    // 4. C++23 module variants (export { ... }, export import, partition) & coroutine control flow.
    {
        const std::string baseMod = R"cpp(
            export module base.mod;
            export {
                int base_add(int a, int b) {
                    return a + b;
                }
            }
        )cpp";
        compiler::driver::CompileOptions baseOpts;
        baseOpts.emitBmi = true;
        const compiler::driver::CompileResult baseRes
            = compiler::driver::CompilerDriver::compileSource(baseMod, baseOpts);
        COMPILER_EXPECT_TRUE(baseRes.success);

        const std::string reexportMod = R"cpp(
            export module mid.mod;
            export import base.mod;
            export int mid_mul(int x) { return x * 2; }
        )cpp";
        compiler::driver::CompileOptions midOpts;
        midOpts.emitBmi                     = true;
        midOpts.inMemoryModules["base.mod"] = baseRes.bmiContent;
        const compiler::driver::CompileResult midRes
            = compiler::driver::CompilerDriver::compileSource(reexportMod, midOpts);
        COMPILER_EXPECT_TRUE(midRes.success);

        const std::string partSrc = R"cpp(
            module base.mod:part;
            int part_helper() { return 5; }
            int main() { return part_helper(); }
        )cpp";
        COMPILER_EXPECT_TRUE(
            compiler::driver::CompilerDriver::compileSource(partSrc, compiler::driver::CompileOptions {}).success);

        const std::string coroFlow = R"cpp(
            #include <coroutine>
            struct Task {
                struct promise_type {
                    int result;
                    Task get_return_object() {
                        return Task { std::coroutine_handle<promise_type>::from_promise(*this) };
                    }
                    std::suspend_never initial_suspend() { return {}; }
                    std::suspend_always final_suspend() noexcept { return {}; }
                    std::suspend_always yield_value(int v) { result = v; return {}; }
                    void return_value(int v) { result = v; }
                    void unhandled_exception() {}
                };
                std::coroutine_handle<promise_type> h;
                bool done() const { return h.done(); }
                void step() { if (!h.done()) { h.resume(); } }
                int val() const { return h.promise().result; }
            };

            Task run_coro(int n) {
                int acc = 0;
                int i = 0;
                while (i < n) {
                    ++i;
                    if (i == 2) {
                        co_await std::suspend_never{};
                        continue;
                    }
                    if (i == 4) {
                        break;
                    }
                    acc += i;
                }
                co_await std::suspend_always{};
                co_return acc + 10;
            }

            int main() {
                Task t = run_coro(10);
                t.step();
                return t.val();
            }
        )cpp";
        compiler::driver::CompileOptions coroOpts;
        coroOpts.mode         = compiler::target::TargetMode::HostedUserspace;
        coroOpts.targetTriple = "x86_64-unknown-linux-gnu";
        coroOpts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
        coroOpts.systemIncludeDirs.push_back(stdlibDir);
        const compiler::driver::CompileResult coroRes
            = compiler::driver::CompilerDriver::compileSource(coroFlow, coroOpts);
        COMPILER_EXPECT_TRUE(coroRes.success);
        // i=1 (+1), i=2 (continue), i=3 (+3), i=4 (break) => acc=4 => co_return 14.
        COMPILER_EXPECT_EQ(runElfExecutable(coroRes.elfBytes, "coro_ctrl_flow"), 14);
    }

    // 5. Multi-catch try/catch, rethrow, and kernel inline-assembly encodings.
    {
        const std::string ehSrc = R"cpp(
            void inner(int kind) {
                try {
                    if (kind == 1) {
                        throw 9;
                    }
                    throw 20L;
                } catch (...) {
                    throw;
                }
            }

            int main() {
                int acc = 0;
                try {
                    inner(1);
                } catch (int v) {
                    acc += v;
                } catch (long lv) {
                    acc += static_cast<int>(lv);
                } catch (...) {
                    acc += 99;
                }

                try {
                    inner(2);
                } catch (int v2) {
                    acc += v2;
                } catch (long lv2) {
                    acc += static_cast<int>(lv2);
                }
                return acc;
            }
        )cpp";
        compiler::driver::CompileOptions ehOpts;
        ehOpts.mode                                 = compiler::target::TargetMode::HostedUserspace;
        ehOpts.targetTriple                         = "x86_64-unknown-linux-gnu";
        ehOpts.outputKind                           = compiler::x64::ELFOutputKind::StaticExecutable;
        const compiler::driver::CompileResult ehRes = compiler::driver::CompilerDriver::compileSource(ehSrc, ehOpts);
        COMPILER_EXPECT_TRUE(ehRes.success);
        COMPILER_EXPECT_EQ(runElfExecutable(ehRes.elfBytes, "eh_multicatch"), 29);

        const std::string kernAsm = R"cpp(
            extern "C" void kernel_ops(unsigned short port, void* table, void* page) {
                unsigned long tsc = 0UL;
                unsigned long cr0 = 0UL;
                unsigned long cr3 = 0UL;
                unsigned short inw_v = 0;
                unsigned int inl_v = 0U;
                unsigned int eax_v = 0U;
                unsigned int ebx_v = 0U;
                asm volatile("cli");
                asm volatile("rdtsc" : "=A"(tsc));
                asm volatile("wrmsr" : : "c"(0xC0000080U), "a"(1U), "d"(0U));
                asm volatile("cpuid" : "=a"(eax_v), "=b"(ebx_v) : "a"(0U));
                asm volatile("outw %0, %1" : : "a"(inw_v), "Nd"(port));
                asm volatile("outl %0, %1" : : "a"(inl_v), "Nd"(port));
                asm volatile("inw %1, %0" : "=a"(inw_v) : "Nd"(port));
                asm volatile("inl %1, %0" : "=a"(inl_v) : "Nd"(port));
                asm volatile("lgdt %0" : : "m"(table));
                asm volatile("lidt %0" : : "m"(table));
                asm volatile("sidt %0" : "=m"(table));
                asm volatile("invlpg (%0)" : : "r"(page));
                asm volatile("mov %%cr0, %0" : "=r"(cr0));
                asm volatile("mov %%cr3, %0" : "=r"(cr3));
                asm volatile("mov %0, %%cr3" : : "r"(cr3));
                asm volatile("pause; nop; sti");
            }
        )cpp";
        compiler::driver::CompileOptions kernOpts;
        kernOpts.mode                              = compiler::target::TargetMode::FreestandingKernel;
        kernOpts.outputKind                        = compiler::x64::ELFOutputKind::RelocatableObject;
        kernOpts.disableRedZone                    = true;
        kernOpts.useKernelCodeModel                = true;
        kernOpts.noExceptions                      = true;
        kernOpts.noRtti                            = true;
        const compiler::driver::CompileResult kRes = compiler::driver::CompilerDriver::compileSource(kernAsm, kernOpts);
        COMPILER_EXPECT_TRUE(kRes.success);
    }

    // 6. Negative tests for ASTVerifier, HIRVerifier, Lexer, Preprocessor, Parser, and CompilerDriver.
    {
        compiler::diag::DiagnosticsEngine diag;
        COMPILER_EXPECT_TRUE(!compiler::parse::ASTVerifier::verify(nullptr, diag));

        compiler::parse::TranslationUnit badTu;
        badTu.functions.push_back(nullptr);
        COMPILER_EXPECT_TRUE(!compiler::parse::ASTVerifier::verify(&badTu, diag));

        compiler::parse::TranslationUnit badStructTu;
        badStructTu.structs.push_back(nullptr);
        COMPILER_EXPECT_TRUE(!compiler::parse::ASTVerifier::verify(&badStructTu, diag));

        compiler::hir::HIRModule badHir;
        compiler::hir::HIRFunction badFn;
        badFn.hasBody    = true;
        badFn.symbolName = "bad_fn";
        badFn.body.push_back(nullptr);
        badHir.functions.push_back(std::move(badFn));
        compiler::diag::DiagnosticsEngine hDiag;
        COMPILER_EXPECT_TRUE(!compiler::hir::HIRVerifier::verify(badHir, hDiag));

        compiler::hir::HIRModule badSlotHir;
        compiler::hir::HIRFunction badSlotFn;
        badSlotFn.hasBody    = true;
        badSlotFn.symbolName = "bad_slot";
        auto retBad          = std::make_unique<compiler::hir::HIRReturnStmt>();
        auto lrefBad         = std::make_unique<compiler::hir::HIRLocalRef>();
        lrefBad->localIndex  = 99U;
        retBad->value        = std::move(lrefBad);
        badSlotFn.body.push_back(std::move(retBad));
        badSlotHir.functions.push_back(std::move(badSlotFn));
        COMPILER_EXPECT_TRUE(!compiler::hir::HIRVerifier::verify(badSlotHir, hDiag));

        // Lexer literals + error tokens.
        const std::string lexSrc = "0x1A 0b1010 077 'a' '\\n' @ /* unterminated";
        compiler::diag::SourceManager sm;
        const uint32_t fid = sm.addFile("lex_edge.cpp", lexSrc);
        compiler::diag::DiagnosticsEngine lDiag;
        compiler::lex::Lexer lexer(sm, lDiag, fid);
        const std::vector<compiler::lex::Token> toks = lexer.tokenize();
        COMPILER_EXPECT_TRUE(!toks.empty());
        COMPILER_EXPECT_TRUE(lDiag.hasErrors());

        // Preprocessor directives: #ifndef, #undef, #elif, object macro, missing include, #error.
        compiler::diag::DiagnosticsEngine ppDiag;
        compiler::lex::Preprocessor pp(ppDiag, false);
        pp.defineMacro("FLAG", "1");
        const std::string ppOut = pp.preprocess("pp_edge.cpp",
            "#define VAL 42\n"
            "#undef FLAG\n"
            "#ifndef FLAG\n"
            "int x = VAL;\n"
            "#elif 0\n"
            "int dead = 1;\n"
            "#else\n"
            "int dead2 = 2;\n"
            "#endif\n"
            "#include <missing_header_xyz.hpp>\n"
            "#error synthetic pp error\n");
        COMPILER_EXPECT_TRUE(ppOut.find("42") != std::string::npos);
        COMPILER_EXPECT_TRUE(ppDiag.hasErrors());

        // Parser syntax errors + CompilerDriver file not found + invalid BMI deserialize.
        for (const char* badSrc : {
                 "extern \"Rust\" void f() {}",
                 "int main() { return 1 }",
                 "int main() { asm volatile(123); }",
                 "template <typename T> requires int f(T x) { return 0; }",
             }) {
            const compiler::driver::CompileResult badRes
                = compiler::driver::CompilerDriver::compileSource(badSrc, compiler::driver::CompileOptions {});
            COMPILER_EXPECT_TRUE(!badRes.success);
        }

        compiler::driver::CompileOptions missingOpts;
        missingOpts.inputPath = "/tmp/nonexistent_ccc_file_xyz.cpp";
        COMPILER_EXPECT_TRUE(!compiler::driver::CompilerDriver::compileFile(missingOpts).success);

        compiler::driver::ModuleInterface dummyMod;
        COMPILER_EXPECT_TRUE(!compiler::driver::ModuleInterface::deserialize("BAD_MAGIC", dummyMod));
    }

    return 0;
}
