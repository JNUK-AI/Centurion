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

/**
 * @brief Verify same-struct and scalar brace-init across static local, local, and global storage.
 * @return Zero on success.
 */
int testBraceInitAndScalars()
{
    const std::string src = R"cpp(
        struct Arr { int v[4]; };
        constexpr Arr makeArr() { return Arr { { 3, 7, 11, 13 } }; }
        Arr gCopy { makeArr() };
        int compute(int x) { return x * 4 + 2; }
        int readStatic(int x) {
            static constexpr unsigned long kLimit { 16UL * 1024UL };
            static int sDyn { compute(x) };
            static Arr sCopy { makeArr() };
            Arr localCopy { makeArr() };
            if (kLimit != 16384UL || sDyn != 14) return 1;
            if (sCopy.v[0] != 3 || sCopy.v[3] != 13) return 2;
            if (localCopy.v[1] != 7 || localCopy.v[2] != 11) return 3;
            return 0;
        }
        int main() {
            if (gCopy.v[0] != 3 || gCopy.v[3] != 13) return 4;
            return readStatic(3);
        }
    )cpp";
    const auto res        = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_EQ(runElf(res.elfBytes, "brace_init_scalars"), 0);
    return 0;
}

/**
 * @brief Verify union member lifecycle skips inactive non-trivial members.
 * @return Zero on success.
 */
int testUnionMemberLifecycle()
{
    const std::string src = R"cpp(
        int gCtor = 0;
        int gDtor = 0;
        struct Tracked {
            int val;
            Tracked(int v) : val(v) { ++gCtor; }
            ~Tracked() { ++gDtor; }
        };
        union Box {
            int plain;
            Tracked tracked;
            Box(int x) : plain(x) { }
            ~Box() { }
        };
        int main() {
            {
                Box b(42);
                if (b.plain != 42) return 1;
            }
            if (gCtor != 0 || gDtor != 0) return 2;
            return 0;
        }
    )cpp";
    const auto res        = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_EQ(runElf(res.elfBytes, "union_lifecycle"), 0);
    return 0;
}

/**
 * @brief Verify member-init, lambdas, ref list-init, init-list conversion, and conversion op return.
 * @return Zero on success.
 */
int testConversionAndInitList()
{
    const std::string src = R"cpp(
        struct View {
            const char* p;
            View(const char* s) : p(s) { }
        };
        struct NonTrivial {
            int x;
            NonTrivial(const char* s) : x(static_cast<int>(s[0])) { }
            NonTrivial(int v = 5) : x(v) { }
            NonTrivial(const NonTrivial& o) : x(o.x) { }
            ~NonTrivial() { }
            operator View() const { return View(x == 65 ? "A" : "B"); }
        };
        struct ListBox {
            int sum { 0 };
            ListBox(const NonTrivial* p, unsigned long n) {
                for (unsigned long i = 0; i < n; ++i) sum += p[i].x;
            }
            template <typename T>
            ListBox(T&& v) : sum(v.x + 1) { }
        };
        struct Holder {
            NonTrivial m;
            explicit Holder(NonTrivial a) : m(a) { }
            View view() const { return m; }
            int bump() {
                auto outer = [this]() {
                    auto inner = [this]() { m.x += 2; };
                    inner();
                };
                outer();
                return m.x;
            }
        };
        struct Target { int a; int b; };
        int useRef(const Target& t) { return t.a + t.b; }
        int main() {
            Holder h(NonTrivial(65));
            if (h.view().p[0] != 'A') return 1;
            if (h.bump() != 67) return 2;
            NonTrivial nt(10);
            ListBox lb(nt);
            if (lb.sum != 11) return 3;
            if (useRef(Target { 4, 9 }) != 13) return 4;
            return 0;
        }
    )cpp";
    const auto res        = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_EQ(runElf(res.elfBytes, "conv_and_initlist"), 0);
    return 0;
}

/**
 * @brief Verify nested named InitListExpr constructors and mixed-struct ternary conversions.
 * @return Zero on success.
 */
int testNamedInitListAndTernary()
{
    const std::string src = R"cpp(
        struct NullTag { };
        struct Inner {
            int v;
            Inner() : v(7) { }
            Inner(const Inner& o) : v(o.v) { }
            ~Inner() { }
        };
        struct Pair {
            int a;
            Inner b;
            Pair(int x, const Inner& y) : a(x), b(y) { }
            Pair(const Pair& o) : a(o.a), b(o.b) { }
            ~Pair() { }
        };
        struct Wrapper {
            Pair p;
            explicit Wrapper(Pair x) : p(x) { }
            Wrapper(NullTag) : p(0, Inner()) { }
            Wrapper(const Wrapper& o) : p(o.p) { }
            ~Wrapper() { }
        };
        Wrapper pick(bool cond, int v) {
            return cond ? Wrapper { Pair { v, {} } } : NullTag {};
        }
        int main() {
            Wrapper a = pick(true, 19);
            Wrapper b = pick(false, 99);
            if (a.p.a != 19 || a.p.b.v != 7) return 1;
            if (b.p.a != 0 || b.p.b.v != 7) return 2;
            return 0;
        }
    )cpp";
    const auto res        = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_EQ(runElf(res.elfBytes, "named_initlist_ternary"), 0);
    return 0;
}

/**
 * @brief Verify nested pack partial spec, NTTP overload dispatch, partial ordering, and folds.
 * @return Zero on success.
 */
int testTemplatePackAndOrdering()
{
    const std::string src = R"cpp(
        template <typename... Ts> struct Box { };
        template <unsigned long I, typename... Ts> struct TypeAt;
        template <typename T, typename... Rest>
        struct TypeAt<0, T, Rest...> { using type = T; };
        template <unsigned long I, typename T, typename... Rest>
        struct TypeAt<I, T, Rest...> { using type = typename TypeAt<I - 1, Rest...>::type; };
        template <unsigned long I, typename T> struct Alt;
        template <unsigned long I, typename... Ts>
        struct Alt<I, Box<Ts...>> { using type = typename TypeAt<I, Ts...>::type; };

        template <int N> int pick() { return N + 100; }
        template <typename T> int pick() { return static_cast<int>(sizeof(T)); }

        template <unsigned long I, typename... Ts> int getKind(const Box<Ts...>&) { return 1; }
        template <unsigned long I, typename... Ts> int getKind(Box<Ts...>&) { return 2; }

        template <int... Is> struct IdxSeq { };
        template <int N> struct Folder {
            int acc { 0 };
            template <int... Is> void run(IdxSeq<Is...>) { ((acc += Is + N), ...); }
        };
        int main() {
            Alt<1, Box<char, long>>::type x = 0;
            if (sizeof(x) != sizeof(long)) return 1;
            if (pick<1>() != 101 || pick<long>() != static_cast<int>(sizeof(long))) return 2;
            Box<int> m;
            const Box<int> c;
            if (getKind<0>(m) != 2 || getKind<0>(c) != 1) return 3;
            Folder<2> f;
            f.run(IdxSeq<1, 2, 3> {});
            if (f.acc != 12) return 4;
            return 0;
        }
    )cpp";
    const auto res        = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_EQ(runElf(res.elfBytes, "template_pack_ordering"), 0);
    return 0;
}

/**
 * @brief Verify ternary throw arms, out-of-line defaulted dtor, and deterministic mangling.
 * @return Zero on success.
 */
int testThrowTernaryAndMangling()
{
    const std::string src = R"cpp(
        struct Item { int v; Item(int x) : v(x) { } ~Item() { } };
        double dOrThrow(bool ok) { return ok ? 2.5 : throw 1; }
        Item iOrThrow(bool ok) { return ok ? Item(9) : throw 1; }
        class Fwd;
        class Fwd {
        public:
            struct Nested { int k; };
            explicit Fwd(Nested n);
            ~Fwd();
            int get() const { return n_.k; }
        private:
            Nested n_;
        };
        Fwd::Fwd(Nested n) : n_(n) { }
        Fwd::~Fwd() = default;
        template <typename F> struct Holder { F* fn; };
        int sampleFn(double) { return 5; }
        int main() {
            if (dOrThrow(true) < 2.4 || iOrThrow(true).v != 9) return 1;
            Fwd f(Fwd::Nested { 13 });
            if (f.get() != 13) return 2;
            Holder<int(double)> h { &sampleFn };
            return h.fn(1.0) == 5 ? 0 : 3;
        }
    )cpp";
    const auto objRes     = compileHosted(src, compiler::x64::ELFOutputKind::RelocatableObject);
    COMPILER_EXPECT_TRUE(objRes.success);
    const std::string bytes(reinterpret_cast<const char*>(objRes.elfBytes.data()), objRes.elfBytes.size());
    COMPILER_EXPECT_EQ(bytes.find("fn#"), std::string::npos);
    const auto exeRes = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
    COMPILER_EXPECT_TRUE(exeRes.success);
    COMPILER_EXPECT_EQ(runElf(exeRes.elfBytes, "throw_ternary_mangle"), 0);
    return 0;
}

/**
 * @brief Verify nested InitListExpr ctors, ref list-init, lvalue derived/base ternary, and deleted ctors.
 * @return Zero on success.
 */
int testReviewRegressions()
{
    const std::string src = R"cpp(
        struct Inner {
            int v;
            explicit Inner(int x) : v(x) { }
            Inner(const Inner& o) : v(o.v) { }
            ~Inner() { }
        };
        struct Outer { Inner a; Inner b; };
        struct Base {
            int b;
            explicit Base(int x) : b(x) { }
            Base(const Base&) = delete;
        };
        struct Derived : Base {
            int d;
            explicit Derived(int x, int y) : Base(x), d(y) { }
        };
        int getInt() { return 11; }
        Derived getDerived() { return Derived(5, 6); }
        Base& pickBase(bool c, Derived& d, Base& b) { return c ? d : b; }
        int main() {
            Outer o = Outer { Inner { 3 }, Inner { 9 } };
            if (o.a.v != 3 || o.b.v != 9) return 1;
            const int& r1 { 42 };
            const long& r2 { 7 };
            const int& r3 { getInt() };
            const Base& r4 { getDerived() };
            if (r1 != 42 || r2 != 7L || r3 != 11 || r4.b != 5) return 2;
            Derived dv(10, 20);
            Base bv(30);
            Base& chosen = pickBase(true, dv, bv);
            chosen.b = 99;
            if (dv.b != 99) return 3;
            return 0;
        }
    )cpp";
    const auto res        = compileHosted(src, compiler::x64::ELFOutputKind::StaticExecutable);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_EQ(runElf(res.elfBytes, "review_regressions"), 0);
    const std::string delSrc = R"cpp(
        struct NoCtor {
            int x;
            NoCtor(int) = delete;
        };
        int main() {
            NoCtor n { 1 };
            return n.x;
        }
    )cpp";
    COMPILER_EXPECT_TRUE(!compileHosted(delSrc, compiler::x64::ELFOutputKind::StaticExecutable).success);
    const std::string memberInitCondExpSrc = R"cpp(
        struct StrPayload {
            const char* ptr;
            explicit StrPayload(const char* p) : ptr(p) { }
            StrPayload(const StrPayload& o) : ptr(o.ptr) { }
            StrPayload(StrPayload&& o) : ptr(o.ptr) { o.ptr = nullptr; }
            ~StrPayload() { }
        };
        struct VarLike {
            int tag;
            int iv;
            StrPayload sv;
            VarLike() : tag(0), iv(0), sv("") { }
            VarLike(const VarLike& o) : tag(o.tag), iv(o.iv), sv(o.sv) { }
            ~VarLike() { }
            template <typename T>
            VarLike(T&& v) : tag(1), iv(0), sv(v) { }
        };
        struct ValueBox {
            VarLike data;
            explicit ValueBox(StrPayload s) : data(static_cast<StrPayload&&>(s)) { }
        };
        template <typename E> struct Unexp {
            E err;
            constexpr explicit Unexp(const E& e) : err(e) { }
            constexpr explicit Unexp(E&& e) : err(static_cast<E&&>(e)) { }
            const E& error() const& { return err; }
        };
        template <typename T, typename E> struct ExpLike {
            bool hasVal;
            T val;
            E err;
            ExpLike(T v) : hasVal(true), val(v), err(0) { }
            template <typename G>
                requires __is_constructible(E, G)
            explicit(!__is_convertible(G, E)) ExpLike(Unexp<G>&& u) : hasVal(false), val(0), err(u.error()) { }
            bool has_value() const { return hasVal; }
            const E& error() const& { return err; }
        };
        ExpLike<int, int> makeErr() { return Unexp<int>(7); }
        ExpLike<int, int> forwardErr(const ExpLike<int, int>& other) { return Unexp<const int>(other.error()); }
        struct Expl {
            int v;
            explicit Expl(int x) : v(x) { }
        };
        template <typename T> struct OptLike {
            bool engaged;
            T val;
            template <typename U = T>
                requires __is_constructible(T, U)
            explicit(!__is_convertible(U, T)) OptLike(U&& u) : engaged(true), val(static_cast<U&&>(u)) { }
        };
        static_assert(__is_constructible(OptLike<Expl>, int), "OptLike<Expl> must be constructible from int");
        static_assert(!__is_convertible(int, OptLike<Expl>), "int must not implicitly convert to OptLike<Expl>");
        int main() {
            ValueBox vb(StrPayload("ok"));
            if (vb.data.tag != 1 || vb.data.sv.ptr == nullptr || vb.data.sv.ptr[0] != 'o') return 1;
            ExpLike<int, int> e1 = makeErr();
            ExpLike<int, int> e2 = forwardErr(e1);
            if (e2.has_value() || e2.error() != 7) return 2;
            OptLike<Expl> o(42);
            return (o.engaged && o.val.v == 42) ? 0 : 3;
        }
    )cpp";
    const auto miRes = compileHosted(memberInitCondExpSrc, compiler::x64::ELFOutputKind::StaticExecutable);
    COMPILER_EXPECT_TRUE(miRes.success);
    COMPILER_EXPECT_EQ(runElf(miRes.elfBytes, "review_memberinit_cond_explicit"), 0);
    return 0;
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

    COMPILER_EXPECT_EQ(testBraceInitAndScalars(), 0);
    COMPILER_EXPECT_EQ(testUnionMemberLifecycle(), 0);
    COMPILER_EXPECT_EQ(testConversionAndInitList(), 0);
    COMPILER_EXPECT_EQ(testNamedInitListAndTernary(), 0);
    COMPILER_EXPECT_EQ(testTemplatePackAndOrdering(), 0);
    COMPILER_EXPECT_EQ(testThrowTernaryAndMangling(), 0);
    COMPILER_EXPECT_EQ(testReviewRegressions(), 0);
    return 0;
}
