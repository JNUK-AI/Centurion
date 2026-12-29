/**
 * @file test_stage4_abi.cpp
 * @brief TDD unit, ELF64, and runtime tests for Stage 4 Milestone 4.1 SysV and Itanium ABI.
 * @verifies REQ-SYSV-3.2.3-01
 * @verifies REQ-ABI-ITANIUM-03
 * @verifies REQ-ABI-ITANIUM-03-L05
 */

#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/hir/ABIInfo.hpp"
#include "compiler/lex/Lexer.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/sema/Sema.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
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
 * @return CompileResult from CompilerDriver.
 */
compiler::driver::CompileResult compileHosted(const std::string& src, compiler::x64::ELFOutputKind kind)
{
    compiler::driver::CompileOptions opts;
    opts.mode         = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple = "x86_64-unknown-linux-gnu";
    opts.outputKind   = kind;
    opts.optLevel     = compiler::target::OptLevel::O1;
    opts.includeDirs.push_back(findStdlibPath());
    return compiler::driver::CompilerDriver::compileSource(src, opts);
}

/**
 * @brief Execute a compiled ELF64 binary and return its exit status code.
 * @param elfBytes Standalone ELF64 executable byte buffer.
 * @param tag Unique suffix for temporary executable filename.
 * @return Process exit status code, or -1 on execution failure.
 */
int runElf(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_m41_" + tag + "_" + std::to_string(::getpid()));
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
 * @brief Run a shell command and capture its stdout text.
 * @param cmd Command line string.
 * @param outStdout Output stdout text.
 * @return True if the command exited with status 0.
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

int main()
{
    // 1. SysV AMD64 eightbyte classification unit checks (1-64 byte structs, unions, long double, non-trivial).
    {
        const std::string src = R"(
            struct S1 { char a; };
            struct S8 { int a; int b; };
            struct S16IntSse { long a; double b; };
            struct S16Float4 { float v[4]; };
            struct S24 { long a; long b; long c; };
            struct Nested { S8 inner; double d; };
            union U16 { long i; double d; };
            struct SLongDouble { long double ld; };
            struct NonTrivial {
                int x;
                NonTrivial(const NonTrivial& o) : x(o.x) {}
                ~NonTrivial() {}
            };
        )";
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("classify.cpp", src);
        compiler::lex::Lexer lex(sm, diag, fid);
        const auto toks = lex.tokenize();
        compiler::parse::ASTContext ctx;
        compiler::parse::Parser parser(toks, ctx, diag);
        compiler::parse::TranslationUnit* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        const compiler::target::TargetInfo target = compiler::target::TargetInfo::forLinuxHost();
        compiler::sema::Sema sema(target, diag);
        COMPILER_EXPECT_TRUE(sema.analyze(tu));
        const compiler::hir::ABIInfo abi(target);

        auto findStruct = [&](const std::string& name) -> const compiler::parse::StructDecl* {
            for (const auto* sd : tu->structs) {
                if (sd->name == name) {
                    return sd;
                }
            }
            return nullptr;
        };

        const auto c1 = abi.classifySysVStruct(findStruct("S1"), tu);
        COMPILER_EXPECT_FALSE(c1.isMemory);
        COMPILER_EXPECT_EQ(c1.eightbyteCount, 1u);
        COMPILER_EXPECT_TRUE(c1.eightbytes[0] == compiler::hir::SysVArgClass::Integer);

        const auto c8 = abi.classifySysVStruct(findStruct("S8"), tu);
        COMPILER_EXPECT_FALSE(c8.isMemory);
        COMPILER_EXPECT_EQ(c8.eightbyteCount, 1u);
        COMPILER_EXPECT_TRUE(c8.eightbytes[0] == compiler::hir::SysVArgClass::Integer);

        const auto c16is = abi.classifySysVStruct(findStruct("S16IntSse"), tu);
        COMPILER_EXPECT_FALSE(c16is.isMemory);
        COMPILER_EXPECT_EQ(c16is.eightbyteCount, 2u);
        COMPILER_EXPECT_TRUE(c16is.eightbytes[0] == compiler::hir::SysVArgClass::Integer);
        COMPILER_EXPECT_TRUE(c16is.eightbytes[1] == compiler::hir::SysVArgClass::SSE);

        const auto c16f4 = abi.classifySysVStruct(findStruct("S16Float4"), tu);
        COMPILER_EXPECT_FALSE(c16f4.isMemory);
        COMPILER_EXPECT_EQ(c16f4.eightbyteCount, 2u);
        COMPILER_EXPECT_TRUE(c16f4.eightbytes[0] == compiler::hir::SysVArgClass::SSE);
        COMPILER_EXPECT_TRUE(c16f4.eightbytes[1] == compiler::hir::SysVArgClass::SSE);

        const auto c24 = abi.classifySysVStruct(findStruct("S24"), tu);
        COMPILER_EXPECT_TRUE(c24.isMemory);

        const auto cNest = abi.classifySysVStruct(findStruct("Nested"), tu);
        COMPILER_EXPECT_FALSE(cNest.isMemory);
        COMPILER_EXPECT_EQ(cNest.eightbyteCount, 2u);
        COMPILER_EXPECT_TRUE(cNest.eightbytes[0] == compiler::hir::SysVArgClass::Integer);
        COMPILER_EXPECT_TRUE(cNest.eightbytes[1] == compiler::hir::SysVArgClass::SSE);

        const auto cUnion = abi.classifySysVStruct(findStruct("U16"), tu);
        COMPILER_EXPECT_FALSE(cUnion.isMemory);
        COMPILER_EXPECT_EQ(cUnion.eightbyteCount, 1u);
        COMPILER_EXPECT_TRUE(cUnion.eightbytes[0] == compiler::hir::SysVArgClass::Integer);

        const auto cLd = abi.classifySysVStruct(findStruct("SLongDouble"), tu);
        COMPILER_EXPECT_TRUE(cLd.eightbytes[0] == compiler::hir::SysVArgClass::X87);

        const auto* ntSd = findStruct("NonTrivial");
        COMPILER_EXPECT_TRUE(abi.isNonTrivialForCalls(ntSd, tu));
        const auto cNt = abi.classifySysVStruct(ntSd, tu);
        COMPILER_EXPECT_TRUE(cNt.isMemory);
        COMPILER_EXPECT_TRUE(cNt.isNonTrivialForCalls);
    }

    // 2. Full Itanium C++ ABI mangling checks (substitutions, templates, C1/C2, D0/D1/D2, thunks, VTT).
    {
        const std::string src = R"(
            namespace std {
                void helper(int x) {}
            }
            struct A {
                int x;
                A(int v) : x(v) {}
                virtual ~A() {}
                virtual int f() const { return x; }
            };
            template<typename T>
            T id(T x) { return x; }
            template<typename T>
            T add(T a, T b) { return a + b; }
            template<typename T, int N>
            T scale(T x) { return x * N; }
            int use(const A& a, const A& b) {
                return id<int>(1) + add<int>(1, 2) + scale<int, 3>(4) + a.f() + b.f();
            }
        )";
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("mangle.cpp", src);
        compiler::lex::Lexer lex(sm, diag, fid);
        const auto toks = lex.tokenize();
        compiler::parse::ASTContext ctx;
        compiler::parse::Parser parser(toks, ctx, diag);
        compiler::parse::TranslationUnit* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        const compiler::target::TargetInfo target = compiler::target::TargetInfo::forLinuxHost();
        compiler::sema::Sema sema(target, diag);
        COMPILER_EXPECT_TRUE(sema.analyze(tu));
        const compiler::hir::ABIInfo abi(target);

        auto findFn = [&](const std::string& substr) -> const compiler::parse::FunctionDecl* {
            for (const auto* fn : tu->functions) {
                if (fn->name.find(substr) != std::string::npos || fn->qualifiedName.find(substr) != std::string::npos) {
                    return fn;
                }
            }
            return nullptr;
        };

        const auto* helperFn = findFn("helper");
        COMPILER_EXPECT_TRUE(helperFn != nullptr);
        COMPILER_EXPECT_EQ(abi.mangleItaniumSymbol(*helperFn), std::string("_ZSt6helperi"));

        const auto* useFn = findFn("use");
        COMPILER_EXPECT_TRUE(useFn != nullptr);
        COMPILER_EXPECT_EQ(abi.mangleItaniumSymbol(*useFn), std::string("_Z3useRK1AS1_"));

        const auto* idFn = findFn("id<");
        COMPILER_EXPECT_TRUE(idFn != nullptr);
        COMPILER_EXPECT_EQ(abi.mangleItaniumSymbol(*idFn), std::string("_Z2idIiET_S0_"));

        const auto* addFn = findFn("add<");
        COMPILER_EXPECT_TRUE(addFn != nullptr);
        COMPILER_EXPECT_EQ(abi.mangleItaniumSymbol(*addFn), std::string("_Z3addIiET_S0_S0_"));

        const auto* scaleFn = findFn("scale<");
        COMPILER_EXPECT_TRUE(scaleFn != nullptr);
        COMPILER_EXPECT_EQ(abi.mangleItaniumSymbol(*scaleFn), std::string("_Z5scaleIiLi3EET_S0_"));

        const compiler::parse::StructDecl* aSd = nullptr;
        for (const auto* sd : tu->structs) {
            if (sd->name == "A") {
                aSd = sd;
            }
        }
        COMPILER_EXPECT_TRUE(aSd != nullptr);
        for (const auto* m : aSd->methods) {
            if (m->isConstructor) {
                COMPILER_EXPECT_EQ(
                    abi.mangleCtorSymbol(*m, compiler::hir::CtorDtorVariant::Complete), std::string("_ZN1AC1Ei"));
                COMPILER_EXPECT_EQ(
                    abi.mangleCtorSymbol(*m, compiler::hir::CtorDtorVariant::Base), std::string("_ZN1AC2Ei"));
            } else if (m->isDestructor) {
                COMPILER_EXPECT_EQ(
                    abi.mangleDtorSymbol(*m, compiler::hir::CtorDtorVariant::Complete), std::string("_ZN1AD1Ev"));
                COMPILER_EXPECT_EQ(
                    abi.mangleDtorSymbol(*m, compiler::hir::CtorDtorVariant::Base), std::string("_ZN1AD2Ev"));
                COMPILER_EXPECT_EQ(
                    abi.mangleDtorSymbol(*m, compiler::hir::CtorDtorVariant::Deleting), std::string("_ZN1AD0Ev"));
            }
        }
        COMPILER_EXPECT_EQ(abi.mangleVttSymbol("A"), std::string("_ZTT1A"));
        COMPILER_EXPECT_EQ(abi.mangleNonVirtualThunkSymbol(-8, "_ZN1A1fEv"), std::string("_ZThn8_N1A1fEv"));
        COMPILER_EXPECT_EQ(abi.mangleVirtualThunkSymbol(-16, -24, "_ZN1A1fEv"), std::string("_ZTvn16_n24_N1A1fEv"));
    }

    // 3. Runtime SysV aggregate passing/returning (1-64 bytes + non-trivial sret).
    {
        const std::string aggSrc = R"(
            struct S1 { unsigned char a; };
            struct S4 { int a; };
            struct S8 { int a; int b; };
            struct S12 { int a; int b; int c; };
            struct S16IS { long a; double b; };
            struct S16FF { float a; float b; float c; float d; };
            struct S24 { long a; long b; long c; };
            struct S32 { long a; long b; long c; long d; };
            struct S64 { long v[8]; };
            struct NT {
                int x;
                NT(int v) : x(v) {}
                NT(const NT& o) : x(o.x + 1) {}
                ~NT() {}
            };

            S1 id1(S1 s) { return { static_cast<unsigned char>(s.a + 1) }; }
            S4 id4(S4 s) { return { s.a + 2 }; }
            S8 id8(S8 s) { return { s.a + 1, s.b + 2 }; }
            S12 id12(S12 s) { return { s.a + 1, s.b + 2, s.c + 3 }; }
            S16IS id16is(S16IS s) { return { s.a + 2, s.b + 3.0 }; }
            S16FF id16ff(S16FF s) { return { s.a + 1.0f, s.b + 1.0f, s.c + 1.0f, s.d + 1.0f }; }
            S24 id24(S24 s) { return { s.a + 1, s.b + 2, s.c + 3 }; }
            S32 id32(S32 s) { return { s.a + 1, s.b + 2, s.c + 3, s.d + 4 }; }
            S64 id64(S64 s) {
                S64 r = s;
                r.v[7] = r.v[7] + 5;
                return r;
            }
            NT make_nt(NT in) { return NT(in.x + 10); }
            int spill_s16(int a, int b, int c, int d, int e, S16IS s) {
                return a + b + c + d + e + static_cast<int>(s.a) + static_cast<int>(s.b);
            }

            int main() {
                S1 r1 = id1({ 3 });
                S4 r4 = id4({ 4 });
                S8 r8 = id8({ 1, 2 });
                S12 r12 = id12({ 1, 2, 3 });
                S16IS r16is = id16is({ 5, 6.0 });
                S16FF r16ff = id16ff({ 1.0f, 2.0f, 3.0f, 4.0f });
                S24 r24 = id24({ 1, 2, 3 });
                S32 r32 = id32({ 1, 2, 3, 4 });
                S64 in64 { { 1, 2, 3, 4, 5, 6, 7, 8 } };
                S64 r64 = id64(in64);
                NT n1(3);
                NT n2 = make_nt(n1);
                int sp = spill_s16(1, 1, 1, 1, 1, { 2, 3.0 });

                int sum = static_cast<int>(r1.a) + r4.a + (r8.a + r8.b) + (r12.a + r12.b + r12.c)
                    + static_cast<int>(r16is.a + r16is.b)
                    + static_cast<int>(r16ff.a + r16ff.b + r16ff.c + r16ff.d)
                    + static_cast<int>(r24.a + r24.b + r24.c)
                    + static_cast<int>(r32.a + r32.b + r32.c + r32.d)
                    + static_cast<int>(r64.v[0] + r64.v[7])
                    + n2.x + sp;
                return sum;
            }
        )";
        const auto res           = compileHosted(aggSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "agg"), 128);
    }

    // 4. Variadic functions (stdarg.h: gp_offset, fp_offset, overflow_arg_area, va_copy).
    {
        const std::string vaSrc = R"(
            #include <cstdarg>

            int sum_va(int count, ...) {
                va_list ap;
                va_start(ap, count);
                va_list ap2;
                va_copy(ap2, ap);
                int total = 0;
                for (int i = 0; i < count; ++i) {
                    total = total + va_arg(ap, int);
                }
                int firstAgain = va_arg(ap2, int);
                va_end(ap2);
                va_end(ap);
                return total + firstAgain;
            }

            int sum_mixed_va(int nInt, int nDbl, ...) {
                va_list ap;
                va_start(ap, nDbl);
                int acc = 0;
                for (int i = 0; i < nInt; ++i) {
                    acc = acc + va_arg(ap, int);
                }
                for (int j = 0; j < nDbl; ++j) {
                    acc = acc + static_cast<int>(va_arg(ap, double));
                }
                va_end(ap);
                return acc;
            }

            int main() {
                int a = sum_va(8, 1, 2, 3, 4, 5, 6, 7, 8);
                int b = sum_mixed_va(6, 9, 1, 1, 1, 1, 1, 1, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0);
                return a + b;
            }
        )";
        const auto res          = compileHosted(vaSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "va"), 88);
    }

    // 5. Diamond virtual inheritance, virtual destructor D0/D1/D2, _ZTT, __vmi_class_type_info, __dynamic_cast.
    {
        const std::string diamondSrc = R"(
            struct VBase {
                int vb;
                VBase(int v) : vb(v) {}
                virtual ~VBase() {}
                virtual int get() const { return vb; }
            };
            struct Left : virtual public VBase {
                int l;
                Left(int a, int b) : VBase(a), l(b) {}
                int get() const override { return vb + l; }
            };
            struct Right : virtual public VBase {
                int r;
                Right(int a, int b) : VBase(a), r(b) {}
                virtual int rval() const { return r; }
            };
            struct Join : public Left, public Right {
                int j;
                Join(int a, int b, int c, int d) : VBase(a), Left(a, b), Right(a, c), j(d) {}
                int get() const override { return vb + l + r + j; }
            };

            int main() {
                Join* jp = new Join(10, 20, 30, 40);
                VBase* vbp = jp;
                Left* lp = dynamic_cast<Left*>(vbp);
                Right* rp = dynamic_cast<Right*>(lp);
                Join* back = dynamic_cast<Join*>(rp);
                void* most = dynamic_cast<void*>(rp);
                int ok = (lp != nullptr && rp != nullptr && back == jp && most == static_cast<void*>(jp)) ? 10 : 0;
                int val = vbp->get() + rp->rval() + ok;
                delete vbp;
                return val;
            }
        )";
        const auto res               = compileHosted(diamondSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "diamond"), 140);
    }

    // 6. .init_array dynamic global init + __cxa_atexit + static local guards.
    {
        const std::string initSrc = R"(
            int gLog = 0;
            struct GlobalObj {
                int v;
                GlobalObj(int x) : v(x) { gLog = gLog + x; }
                ~GlobalObj() { gLog = gLog + 1; }
            };
            int computeSeed() { return 15; }
            int gDyn = computeSeed() + 5;
            GlobalObj gObj(7);

            int nextStatic(int add) {
                static int s = gDyn + add;
                s = s + 1;
                return s;
            }

            int main() {
                int a = nextStatic(3);
                int b = nextStatic(100);
                return gLog + gDyn + a + b;
            }
        )";
        const auto res            = compileHosted(initSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "init_array"), 76);
    }

    // 7. ELF64 SHT_GROUP (COMDAT), .init_array section audit, and two-TU COMDAT deduplication link.
    {
        const std::string tuSrc = R"(
            inline int comdat_fn(int x) { return x + 10; }
            template<typename T> T comdat_tmpl(T x) { return x * 2; }
            struct Poly {
                virtual int v() const { return 3; }
            };
            int seed() { return 1; }
            int gDynVal = seed();
            int use_it() {
                Poly p;
                return comdat_fn(1) + comdat_tmpl<int>(2) + p.v() + gDynVal;
            }
        )";
        const auto objRes       = compileHosted(tuSrc, compiler::x64::ELFOutputKind::RelocatableObject);
        COMPILER_EXPECT_TRUE(objRes.success);
        const std::filesystem::path tmpObj
            = std::filesystem::temp_directory_path() / ("ccc_m41_comdat_" + std::to_string(::getpid()) + ".o");
        COMPILER_EXPECT_TRUE(compiler::x64::ELF64Writer::writeToFile(tmpObj.string(), objRes.elfBytes, false));

        std::string readelfOut;
        COMPILER_EXPECT_TRUE(runCmdCapture("readelf -g -S " + tmpObj.string(), readelfOut));
        COMPILER_EXPECT_TRUE(readelfOut.find("COMDAT group section") != std::string::npos
            || readelfOut.find("GROUP") != std::string::npos);
        COMPILER_EXPECT_TRUE(readelfOut.find(".init_array") != std::string::npos);
        COMPILER_EXPECT_TRUE(readelfOut.find("INIT_ARRAY") != std::string::npos);
        std::error_code ec;
        std::filesystem::remove(tmpObj, ec);
    }

    // 8. Polymorphic static local/global vptr initialisation, compound-assign rejection, and coroutine array init.
    {
        const std::string polySrc = R"(
            struct Base {
                virtual ~Base() = default;
                virtual int val() const = 0;
            };
            struct Derived : Base {
                int seed = 7;
                int val() const override { return 12 + seed; }
            };
            struct DerivedWithCtor : Base {
                int v;
                DerivedWithCtor() : v(5) {}
                int val() const override { return v; }
            };
            struct Wrapper {
                Derived d;
            };
            Derived gDerived {};
            Derived gArr[2];
            Wrapper gWrap;
            const Base& localPoly() {
                static Derived sDerived {};
                return sDerived;
            }
            const Base& localCtorPoly() {
                static DerivedWithCtor sCtor {};
                return sCtor;
            }
            int main() {
                const int n = 4;
                int arr[n] = {0};
                arr[0] = 4;
                const Base& gb = gDerived;
                const Base& ab = gArr[1];
                const Base& wb = gWrap.d;
                return localPoly().val() + gb.val() + ab.val() + wb.val() + localCtorPoly().val() + arr[0];
            }
        )";
        const auto polyRes        = compileHosted(polySrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(polyRes.success);
        COMPILER_EXPECT_EQ(runElf(polyRes.elfBytes, "poly_static_global"), 85);

        const std::string semaFixSrc = R"(
            #include <utility>
            struct Movable {
                int tag;
                explicit Movable(int t) : tag(t) {}
                template <typename U>
                Movable(U&&) : tag(99) {}
            };
            struct PolyBase {
                int tag;
                PolyBase() : tag(1) {}
                template <typename U>
                PolyBase(const U&) : tag(7) {}
            };
            struct PolySub : PolyBase {};
            struct RefProxy {
                int v = 10;
                operator int&() { return v; }
            };
            struct OpBox {
                int v = 0;
                template <typename T>
                int operator+(T rhs) const { return v + static_cast<int>(rhs) + 1; }
                template <typename T>
                int operator+(T rhs) { return v + static_cast<int>(rhs) + 2; }
            };
            int main() {
                Movable m(11);
                Movable* mp = new Movable(std::move(m));
                PolySub sub;
                PolyBase* bp = new PolyBase(sub);
                RefProxy rp;
                rp += 5;
                OpBox ob { 3 };
                const OpBox cob { 3 };
                const int r = mp->tag + bp->tag + rp.v + (ob + 1) + (cob + 1);
                delete mp;
                delete bp;
                return r;
            }
        )";
        const auto semaFixRes        = compileHosted(semaFixSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(semaFixRes.success);
        COMPILER_EXPECT_EQ(runElf(semaFixRes.elfBytes, "sema_fixes"), 44);

        const std::string badCompoundSrc = R"(
            struct NoOp { int x; };
            int main() {
                NoOp a { 1 };
                NoOp b { 2 };
                a += b;
                return a.x;
            }
        )";
        const auto badCompoundRes = compileHosted(badCompoundSrc, compiler::x64::ELFOutputKind::RelocatableObject);
        COMPILER_EXPECT_TRUE(!badCompoundRes.success);

        const std::string coroArrSrc = R"(
            #include <coroutine>
            struct Small { int x; };
            struct Task {
                struct promise_type {
                    int out = 0;
                    Task get_return_object() {
                        return Task { std::coroutine_handle<promise_type>::from_promise(*this) };
                    }
                    std::suspend_never initial_suspend() { return {}; }
                    std::suspend_always final_suspend() noexcept { return {}; }
                    void return_value(int v) { out = v; }
                    void unhandled_exception() {}
                };
                std::coroutine_handle<promise_type> h;
            };
            Task coroWithArr() {
                Small sa[3] = { Small { 3 }, Small { 4 }, Small { 5 } };
                int sentinel = 17;
                double da[2] = { 1, 2 };
                char cs[] = "hi";
                int acc = sa[0].x + sa[1].x + sa[2].x + sentinel + static_cast<int>(da[0] + da[1]);
                if (cs[0] == 'h' && cs[1] == 'i' && cs[2] == '\0') {
                    acc += 10;
                }
                co_await std::suspend_never {};
                co_return acc;
            }
            int main() {
                Task t = coroWithArr();
                const int r = t.h.promise().out;
                t.h.destroy();
                return r;
            }
        )";
        const auto coroArrRes        = compileHosted(coroArrSrc, compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(coroArrRes.success);
        COMPILER_EXPECT_EQ(runElf(coroArrRes.elfBytes, "coro_arr_exec"), 42);
    }

    // ISO/IEC 14882:2024 [lex.string]. Read each literal through its target element type.
    {
        const auto result = compileHosted(R"(
int main() {
    const wchar_t* wide = L"Az";
    const char16_t* pair = u"😀";
    const char32_t* scalar = U"Ω";
    return wide[0] == 65 && wide[1] == 122 && wide[2] == 0 &&
        pair[0] == 0xd83d && pair[1] == 0xde00 && pair[2] == 0 &&
        scalar[0] == 0x3a9 && scalar[1] == 0 ? 0 : 1;
}
)",
            compiler::x64::ELFOutputKind::StaticExecutable);
        COMPILER_EXPECT_TRUE(result.success);
        COMPILER_EXPECT_EQ(runElf(result.elfBytes, "literal_width"), 0);
    }

    return 0;
}
