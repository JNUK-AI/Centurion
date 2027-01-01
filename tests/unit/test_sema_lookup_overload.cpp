/**
 * @file test_sema_lookup_overload.cpp
 * @brief TDD unit and ELF64 execution tests for Stage 3 Milestone 3.1 lookup, ADL, conversions, and overloads.
 * @verifies REQ-CPP23-12-01-L10
 * @verifies REQ-CPP23-12.2-01-L04
 * @verifies REQ-CPP23-13.7-01-L09
 * @verifies REQ-CPP23-13.7-01-L10
 * @verifies REQ-CPP23-6.5-02-L13
 * @verifies REQ-CPP23-7-02-L15
 * @verifies REQ-CPP23-7-02-L16
 * @verifies REQ-CPP23-7-02-L17
 * @verifies REQ-CPP23-9-01-L13
 * @verifies REQ-CPP23-13.8-02-L05
 * @verifies REQ-CPP23-26-02-L05
 * @verifies REQ-CPP23-26-02-L06
 * @verifies REQ-CPP23-26-02-L07
 * @verifies REQ-CPP23-27-01-L05
 * @verifies REQ-CPP23-18-02-L03
 * @verifies REQ-CPP23-21-02-L03
 * @verifies REQ-CPP23-6.5-01
 * @verifies REQ-CPP23-6.5-01-L01
 * @verifies REQ-CPP23-6.5-02
 * @verifies REQ-CPP23-12.2-01
 * @verifies REQ-CPP23-12.2-01-L01
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdlib>
#include <filesystem>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace {

/**
 * @brief Compile a C++23 source string into a hosted x86-64 ELF64 binary.
 * @param src Source code text.
 * @return CompileResult from CompilerDriver.
 */
compiler::driver::CompileResult compileHosted(const std::string& src)
{
    compiler::driver::CompileOptions opts;
    opts.mode         = compiler::target::TargetMode::HostedUserspace;
    opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.targetTriple = "x86_64-unknown-linux-gnu";
    opts.optLevel     = compiler::target::OptLevel::O1;
    opts.includeDirs.push_back(std::filesystem::path(COMPILER_TEST_STDLIB_DIR).string());
    return compiler::driver::CompilerDriver::compileSource(src, opts);
}

/**
 * @brief Execute a compiled ELF64 binary and return its exit status code.
 * @param elfBytes Executable ELF64 byte vector.
 * @param tag Unique temporary binary suffix.
 * @return Process exit code, or -1 on execution failure.
 */
int runElf(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_m31_" + tag + "_" + std::to_string(getpid()));
    if (!compiler::x64::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
        return -1;
    }
    const int status = ::system(tmpExe.string().c_str());
    std::error_code ec;
    std::filesystem::remove(tmpExe, ec);
    if (status != -1 && WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return -1;
}

/**
 * @brief Check whether DiagnosticsEngine recorded a specific DiagnosticId.
 * @param res Compilation result containing diagnostics.
 * @param id Expected diagnostic identifier.
 * @return True if found.
 */
bool hasDiagnostic(const compiler::driver::CompileResult& res, compiler::diag::DiagnosticId id)
{
    for (const auto& d : res.diagnostics) {
        if (d.id == id) {
            return true;
        }
    }
    return false;
}

} // namespace

int main()
{
    // ISO/IEC 14882:2024 [basic.lookup.unqual].
    {
        const auto result = compileHosted(R"(
namespace N {
int read(unsigned long v) { return v; }
int read(unsigned v) { return read(static_cast<unsigned long>(v)); }
template<unsigned M> struct Cell {
    template<class T = char> int read(T v = 'x', T x = 'y') const { return 10; }
};
Cell<1> a;
Cell<2> b;
}
int main() { return N::read(1u) == 1 ? 0 : 1; }
)");
        COMPILER_EXPECT_TRUE(result.success);
        COMPILER_EXPECT_EQ(runElf(result.elfBytes, "template_member_lookup"), 0);
    }
    // ISO/IEC 14882:2024 [dcl.enum], [basic.lookup.qual].
    {
        const auto result = compileHosted(R"(
struct Control { enum { tag = 4, next }; };
template<class A, class B> struct Match { enum { tag = 0 }; };
template<class A> struct Match<A, A> { enum { tag = 1 }; };
static_assert(Control::next == 5);
static_assert(Match<int, int>::tag == 1);
static_assert(Match<int, char>::tag == 0);
int main() { return Control::tag + Match<int, int>::tag; }
)");
        COMPILER_EXPECT_TRUE(result.success);
        COMPILER_EXPECT_EQ(runElf(result.elfBytes, "enum_scope"), 5);
    }
    // 1. Scope Graph: inline namespaces, chained namespace aliases, using-decls, using-directives, using enum.
    {
        const std::string src = R"(
namespace Lib {
inline namespace V1 {
enum class Color : int { Red = 3, Green = 7, Blue = 11 };
struct Tag {
    int v;
};
int helper(int x) { return x + 4; }
}
int probe(Tag t) { return t.v + 10; }
}

namespace L = Lib::V1;
namespace M = L;

int testBlockUsing() {
    using L::helper;
    using enum L::Color;
    return helper(static_cast<int>(Green));
}

int testDirective() {
    )"
                                "using "
                                "namespace M;\n"
                                R"(
    Tag t { 5 };
    return probe(t) + helper(2);
}

int main() {
    return testBlockUsing() + testDirective();
}
)";
        const auto res        = compileHosted(src);
        COMPILER_EXPECT_TRUE(res.success);
        // testBlockUsing() = helper(7) = 11; testDirective() = probe({5}) + helper(2) = 15 + 6 = 21; sum = 32.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "scope_graph"), 32);
    }

    // 2. ADL (ISO §6.5.4): struct/enum/base/template-arg/inline-ns/hidden friend + qualified suppression.
    {
        const std::string adlOk = R"(
namespace Geometry {
inline namespace Core {
struct BaseTag {
    int a;
};
int fromBase(const BaseTag& b) { return b.a + 1; }
}

struct Box : Core::BaseTag {
    int b;
    Box(int va, int vb) : b(vb) { a = va; }
    friend int hiddenMix(const Box& x) { return x.a * 10 + x.b; }
    friend int operator+(const Box& lhs, const Box& rhs) { return lhs.a + rhs.a + lhs.b + rhs.b; }
};

enum class Mode { Fast = 5 };
int evalMode(Mode m) { return static_cast<int>(m) + 3; }

template <typename T>
struct Wrap {
    T item;
};
}

namespace Aux {
struct Seed {
    int v;
};
template <typename T>
int readSeed(const Geometry::Wrap<T>& w) { return w.item.v + 20; }
}

int testAll() {
    Geometry::Box b1(1, 2);
    Geometry::Box b2(3, 4);
    Geometry::Wrap<Aux::Seed> w;
    w.item.v = 7;
    return hiddenMix(b1) + fromBase(b1) + (b1 + b2) + evalMode(Geometry::Mode::Fast) + readSeed(w);
}

int main() {
    return testAll();
}
)";
        const auto resOk        = compileHosted(adlOk);
        COMPILER_EXPECT_TRUE(resOk.success);
        // 12 + 2 + 10 + 8 + 27 = 59.
        COMPILER_EXPECT_EQ(runElf(resOk.elfBytes, "adl_ok"), 59);

        // Hidden friend must NOT be found via qualified lookup N::hiddenMix(b).
        const std::string adlQualReject = R"(
namespace N {
struct Item {
    int x;
    friend int hiddenOnly(const Item& i) { return i.x; }
};
}
int main() {
    N::Item it { 4 };
    return N::hiddenOnly(it);
}
)";
        const auto resQualReject        = compileHosted(adlQualReject);
        COMPILER_EXPECT_FALSE(resQualReject.success);
    }

    // 3. ICS Ranking: Exact > Promotion > Standard (inheritance depth & cv) > User-Defined > Ellipsis.
    {
        const std::string icsSrc = R"(
struct GrandBase { int g; };
struct Base : GrandBase { int b; };
struct Derived : Base { int d; };

int pickInt(int) { return 10; }
int pickInt(double) { return 20; }

int pickPtr(Base*) { return 1; }
int pickPtr(GrandBase*) { return 2; }
int pickPtr(void*) { return 3; }
int pickPtr(bool) { return 4; }

int pickVarArgs(int, double) { return 5; }
int pickVarArgs(int, ...) { return 6; }

int pickCvPtr(const int* const*) { return 7; }
int pickCvPtr(const void*) { return 8; }

int main() {
    short s = 3;
    Derived d;
    d.g = 1;
    int raw = 9;
    int* pRaw = &raw;
    int** ppRaw = &pRaw;
    return pickInt(s) + pickPtr(&d) + pickVarArgs(1, d) + pickCvPtr(ppRaw);
}
)";
        const auto resIcs        = compileHosted(icsSrc);
        COMPILER_EXPECT_TRUE(resIcs.success);
        // pickInt(short -> int promo)=10 + pickPtr(Derived* -> Base* depth 1)=1 + pickVarArgs(ellipsis)=6 +
        // pickCvPtr(int** -> const int* const*)=7 => 24.
        COMPILER_EXPECT_EQ(runElf(resIcs.elfBytes, "ics_rank"), 24);
    }

    // 4. Multi-level cv safety (§7.3.6) and reference binding rvalue/lvalue/const discrimination.
    {
        const std::string badMultiCv = R"(
int f(const int**) { return 1; }
int main() {
    int x = 1;
    int* px = &x;
    int** ppx = &px;
    return f(ppx);
}
)";
        const auto resBadCv          = compileHosted(badMultiCv);
        COMPILER_EXPECT_FALSE(resBadCv.success);

        const std::string badLvalRefToRval = R"(
int f(int& r) { return r; }
int main() {
    return f(42);
}
)";
        const auto resBadRef               = compileHosted(badLvalRefToRval);
        COMPILER_EXPECT_FALSE(resBadRef.success);

        const std::string refRankSrc = R"(
struct Obj { int v; };
int bindRef(Obj&) { return 1; }
int bindRef(const Obj&) { return 2; }
int bindRef(Obj&&) { return 4; }

int main() {
    Obj a { 1 };
    const Obj b { 2 };
    return bindRef(a) + bindRef(b) + bindRef(Obj { 3 });
}
)";
        const auto resRefRank        = compileHosted(refRankSrc);
        COMPILER_EXPECT_TRUE(resRefRank.success);
        // 1 + 2 + 4 = 7.
        COMPILER_EXPECT_EQ(runElf(resRefRank.elfBytes, "ref_rank"), 7);
    }

    // 5. User-defined conversions, explicit(cond), default arguments, initializer_list, ambiguity & deleted.
    {
        const std::string udcSrc = R"(
#include <initializer_list>

struct ImplicitBox {
    int x;
    explicit(false) ImplicitBox(int v) : x(v * 2) {}
};

struct ExplicitBox {
    int x;
    explicit(true) ExplicitBox(int v) : x(v) {}
};

struct Meter {
    int m;
    operator int() const { return m + 5; }
};

int takeImplicit(ImplicitBox b, int bonus = 7) { return b.x + bonus; }
int takeExplicit(ExplicitBox b) { return b.x; }
int takeMeterVal(int x) { return x * 3; }

int sumOver(int a, int b = 10, int c = 20) { return a + b + c; }

int pickList(int, int) { return 1; }
int pickList(const std::initializer_list<int>& il) {
    int s = 0;
    for (const int* p = il.begin(); p != il.end(); ++p) {
        s += *p;
    }
    return s;
}

int pickListVal(int, int) { return 1; }
int pickListVal(std::initializer_list<int>) { return 2; }

int main() {
    Meter m { 4 };
    int a = takeImplicit(5); // ImplicitBox(5)=10 + bonus(7) = 17
    int b = takeExplicit(ExplicitBox(3)); // direct construction = 3
    int c = takeMeterVal(m); // (4+5)*3 = 27
    int d = sumOver(1, 2); // 1 + 2 + 20 = 23
    int e = pickList({ 4, 5, 6 }); // 15
    int f = pickListVal({ 1, 2 }); // selects initializer_list<int> by value over (int, int)
    (void)f;
    return a + b + c + d + e;
}
)";
        const auto resUdc        = compileHosted(udcSrc);
        COMPILER_EXPECT_TRUE(resUdc.success);
        // 17 + 3 + 27 + 23 + 15 = 85.
        COMPILER_EXPECT_EQ(runElf(resUdc.elfBytes, "udc_initlist"), 85);

        const std::string badExplicit = R"(
struct Strict {
    int x;
    explicit Strict(int v) : x(v) {}
};
int g(Strict s) { return s.x; }
int main() { return g(5); }
)";
        const auto resBadExp          = compileHosted(badExplicit);
        COMPILER_EXPECT_FALSE(resBadExp.success);

        const std::string ambigSrc = R"(
int f(int, double) { return 1; }
int f(double, int) { return 2; }
int main() { return f(1, 2); }
)";
        const auto resAmbig        = compileHosted(ambigSrc);
        COMPILER_EXPECT_FALSE(resAmbig.success);
        COMPILER_EXPECT_TRUE(hasDiagnostic(resAmbig, compiler::diag::DiagnosticId::AmbiguousOverload));

        const std::string delSrc = R"(
void f(int) = delete;
void f(double) {}
int main() { f(1); return 0; }
)";
        const auto resDel        = compileHosted(delSrc);
        COMPILER_EXPECT_FALSE(resDel.success);
        COMPILER_EXPECT_TRUE(hasDiagnostic(resDel, compiler::diag::DiagnosticId::DeletedFunctionCall));
    }

    // 6. C++20/23 Rewritten & Synthesized Comparisons (§12.2.2.3) + defaulted operator== / operator<=>.
    {
        const std::string cmpSrc = R"(
#include <compare>

struct Key {
    int k;
    bool operator==(int rhs) const { return k == rhs; }
};

struct Ord {
    int v;
    int operator<=>(int rhs) const { return v - rhs; }
};

struct StrongOrd {
    int v;
    std::strong_ordering operator<=>(const StrongOrd& rhs) const {
        if (v < rhs.v) return std::strong_ordering(-1);
        if (v > rhs.v) return std::strong_ordering(1);
        return std::strong_ordering(0);
    }
};

struct Point {
    int x;
    int y;
    bool operator==(const Point&) const = default;
    auto operator<=>(const Point&) const = default;
};

int main() {
    int score = 0;
    Key a { 10 };
    if (a != 5) score += 1;
    if (10 == a) score += 2;
    if (9 != a) score += 4;

    Ord o { 20 };
    if (o > 10) score += 8;
    if (15 < o) score += 16;
    if (20 <= o) score += 32;

    StrongOrd s1 { 3 };
    StrongOrd s2 { 7 };
    if (s1 < s2 && s2 > s1) score += 64;

    Point p1 { 1, 2 };
    Point p2 { 1, 2 };
    Point p3 { 1, 5 };
    if (p1 == p2 && p1 != p3 && p1 < p3) score += 100;
    return score;
}
)";
        const auto resCmp        = compileHosted(cmpSrc);
        COMPILER_EXPECT_TRUE(resCmp.success);
        // 1 + 2 + 4 + 8 + 16 + 32 + 64 + 100 = 227.
        COMPILER_EXPECT_EQ(runElf(resCmp.elfBytes, "rewritten_cmp"), 227);
    }

    // ISO/IEC 14882:2024 [class.compare.default], [over.match.oper], [over.match.best].
    {
        const auto controls = compileHosted(R"(
#include <compare>
struct Item {
    int key;
    bool operator==(const Item& rhs) const { return (key / 10) == (rhs.key / 10); }
    bool operator!=(const Item&) const = default;
};
struct Pair {
    bool operator==(const Pair&) { return true; }
    bool operator!=(const Pair&) { return false; }
};
struct Probe {
    bool operator==(int value) const { return value == 5; }
    bool operator!=(const Probe&) const { return true; }
};
struct Ref { int& slot; bool operator==(const Ref&) const = default; };
template<class U> struct Link {
    U target;
    friend bool operator==(const Link&, const Link&) = default;
};
struct Binding {
    int &value;
    bool operator==(const Binding& b) const { return value == b.value; }
    bool operator!=(const Binding&) const = default;
};
struct Raw { int operator==(int n) const { return n; } };
int main() {
    if (!((1 <=> 2) < 0)) return 6;
    Item a{12}, b{14}, c{21};
    if (a != b || !(b != c)) return 1;
    Pair p, q;
    if (!(p == q) || p != q) return 2;
    Probe k;
    if (!(5 == k) || !(4 != k)) return 3;
    int left = 1;
    int right = 2;
    Link<int&> view{left};
    if (view.target != 1) return 6;
    Binding x{left}, y{right};
    if (!(x != y) || x != x) return 5;
    Raw r;
    return (r == 3) == 3 ? 0 : 4;
}
)");
        COMPILER_EXPECT_TRUE(controls.success);
        COMPILER_EXPECT_EQ(runElf(controls.elfBytes, "comparison_controls"), 0);
        for (const char* invalid : {
                 "struct V { int n; bool operator<=>(const V&) const = default; }; bool test(V v) { return v < v; }",
                 "struct V { int n; int* operator<=>(const V&) const = default; }; bool test(V v) { return v < v; }",
                 "auto order = nullptr <=> nullptr;",
                 "struct V { bool operator==(V) const = default; };",
                 "struct V { int operator==(const V&) const = default; };",
                 "struct V { bool operator==(const V&) const && = default; };",
                 "struct V { bool operator==(const V&) = default; };",
                 "struct V { int& slot; bool operator==(const V&) const = default; }; bool test(V& x) { return x == x; "
                 "}",
                 "template<class U> struct Link { U target; friend bool operator==(const Link&, const Link&) = "
                 "default; };"
                 "bool test(Link<int&>& x) { return x == x; }",
                 "union V { int n; bool operator==(const V&) const = default; }; bool test(V& x) { return x == x; }",
                 "struct V { int operator==(int) const { return 1; } }; bool test(V v) { return 2 == v; }",
                 "struct V { bool operator==(int) const { return true; } bool operator!=(int) const { return false; } "
                 "}; bool test(V v) { return 2 == v; }",
                 "struct V { bool operator==(const V&) { return true; } }; bool test(V& a, V& b) { return a == b; }",
             }) {
            COMPILER_EXPECT_TRUE(
                !compileHosted(std::string("#include <compare>\n") + invalid + " int main() { return 0; }").success);
        }
    }

    // Derived class member hiding, deleted copy ctor on ellipsis, and non-type template arg deduction.
    {
        const std::string hiddenSrc = R"(
struct A {
    virtual void f(int a = 7) { (void)a; }
};
struct B : public A {
    void f(int a) { (void)a; }
};
int main() {
    B b;
    B* pb = &b;
    pb->f();
    return 0;
}
)";
        const auto resHide          = compileHosted(hiddenSrc);
        COMPILER_EXPECT_TRUE(!resHide.success);

        const std::string ellDelSrc = R"(
struct A {
    A() = default;
    A(const A&) = delete;
};
void foo(...) {}
int main() {
    A a;
    foo(a);
    return 0;
}
)";
        const auto resDelEll        = compileHosted(ellDelSrc);
        COMPILER_EXPECT_TRUE(!resDelEll.success);

        const std::string ellUnevalSrc = R"(
struct A {
    A() = default;
    A(const A&) = delete;
};
char meta(bool) { return 0; }
int meta(...) { return 1; }
int main() {
    A a;
    return sizeof(meta(a)) == sizeof(int) ? 0 : 1;
}
)";
        const auto resSizeofEll        = compileHosted(ellUnevalSrc);
        COMPILER_EXPECT_TRUE(resSizeofEll.success);
        COMPILER_EXPECT_EQ(runElf(resSizeofEll.elfBytes, "ell_uneval"), 0);

        const std::string nttpSrc = R"(
template<int i>
struct Box {
    int v;
};
template<short s>
int pick(Box<s> x) {
    return x.v;
}
int main() {
    Box<1> a { 42 };
    return pick(a);
}
)";
        const auto resNttp        = compileHosted(nttpSrc);
        COMPILER_EXPECT_TRUE(!resNttp.success);

        const std::string memberUsingSrc = R"(
struct Base {
    int f(int*) { return 10; }
    int g(int*) const { return 30; }
};
struct Derived : Base {
    using Base::f;
    int f(const int*) { return 20; }
    using Base::g;
    int g(int*) { return 40; }
};
int main() {
    int v = 1;
    int* p = &v;
    const int* cp = &v;
    Derived d;
    const Derived& cd = d;
    return d.f(p) + d.f(cp) + d.g(p) + cd.g(p);
}
)";
        const auto resMemUsing           = compileHosted(memberUsingSrc);
        COMPILER_EXPECT_TRUE(resMemUsing.success);
        // 10 + 20 + 40 + 30 = 100.
        COMPILER_EXPECT_EQ(runElf(resMemUsing.elfBytes, "member_using"), 100);
    }

    // Phase 6 (G5-007, G5-018, G5-046): Inherited statics/aliases/methods, member using access, using-decl templates,
    // default-arg merge.
    {
        const std::string inhStaticSrc = R"(
template <typename T, T v>
struct ic {
    static constexpr T value = v;
    using value_type = T;
};
template <bool B>
struct bc : ic<bool, B> { };
struct tt : bc<true> { };
template <typename A, typename B>
struct same : bc<false> { };
template <typename A>
struct same<A, A> : tt { };

struct Base {
    static constexpr int K = 11;
    static int add(int a, int b) { return a + b; }
    static int get() { return 5; }
};
struct Derived : Base {
    int f() { return K + get(); }
};

struct ProtBase {
protected:
    int x = 5;
    static constexpr int PK = 10;
    int foo(int a) { return a + 1; }
};
struct PubDerived : ProtBase {
    using ProtBase::x;
    using ProtBase::PK;
    using ProtBase::foo;
    int foo(double d) { return static_cast<int>(d); }
};

static_assert(same<int, int>::value);
static_assert(!same<int, long>::value);

int main() {
    same<int, int>::value_type ok = same<int, int>::value;
    Derived d;
    PubDerived pd;
    int r1 = ok ? 1 : 0;
    int r2 = Derived::add(3, 4);
    int r3 = d.f();
    int r4 = pd.x + PubDerived::PK + pd.foo(2);
    // 1 + 7 + 16 + 18 = 42.
    return r1 + r2 + r3 + r4;
}
)";
        const auto resInh              = compileHosted(inhStaticSrc);
        COMPILER_EXPECT_TRUE(resInh.success);
        COMPILER_EXPECT_EQ(runElf(resInh.elfBytes, "inherited_static_lookup"), 42);

        const std::string usingTmplSrc = R"(
namespace detail {
    template <typename T, typename U>
    struct same { static constexpr bool value = false; };
    template <typename T>
    struct same<T, T> { static constexpr bool value = true; };
    template <typename T, typename U>
    inline constexpr bool same_v = same<T, U>::value;
    template <typename T>
    T id_fn(T v) { return v; }
}
namespace myns {
    using detail::same;
    using detail::same_v;
    using detail::id_fn;
}
static_assert(myns::same<int, int>::value);
static_assert(myns::same_v<int, int>);
int main() {
    return myns::id_fn<int>(7) + (myns::same_v<int, int> ? 3 : 0);
}
)";
        const auto resUsingTmpl        = compileHosted(usingTmplSrc);
        COMPILER_EXPECT_TRUE(resUsingTmpl.success);
        COMPILER_EXPECT_EQ(runElf(resUsingTmpl.elfBytes, "using_decl_templates"), 10);

        const std::string defaultMergeSrc = R"(
constexpr long foo(int x, int base = 10);
constexpr int bar(int x) { return static_cast<int>(foo(x)); }
constexpr long foo(int x, int base) { return x + base; }
int main() {
    return bar(5);
}
)";
        const auto resDefMerge            = compileHosted(defaultMergeSrc);
        COMPILER_EXPECT_TRUE(resDefMerge.success);
        COMPILER_EXPECT_EQ(runElf(resDefMerge.elfBytes, "default_arg_merge"), 15);
    }

    // Phase 6 (REQ-CPP23-6.5-02): Chained using-declarations, template hidden-friend ADL, and elaborated type
    // specifiers.
    {
        // 1. Chained namespace using-declarations (A -> B -> C).
        const std::string chainedUsingSrc = R"(
namespace A {
    struct Tag { static constexpr int K = 4; };
    using Alias = Tag;
    enum class E { V = 5 };
    constexpr int val = 6;
    int fn(int x) { return x + 1; }
    template <typename T>
    struct Box { static constexpr int N = 2; };
}
namespace B {
    using A::Tag;
    using A::Alias;
    using A::E;
    using A::val;
    using A::fn;
    using A::Box;
}
namespace C {
    using B::Tag;
    using B::Alias;
    using B::E;
    using B::val;
    using B::fn;
    using B::Box;
}
int main() {
    C::Alias a;
    (void)a;
    return C::Tag::K + static_cast<int>(C::E::V) + C::val + C::fn(2) + C::Box<int>::N;
}
)";
        const auto resChain               = compileHosted(chainedUsingSrc);
        COMPILER_EXPECT_TRUE(resChain.success);
        // 4 + 5 + 6 + 3 + 2 = 20.
        COMPILER_EXPECT_EQ(runElf(resChain.elfBytes, "chained_using"), 20);

        // 2. Hidden-friend ADL in class templates across two specializations + base-class derived call.
        const std::string tmplFriendSrc = R"(
namespace N {
template <typename T>
class Wrap {
    T v_;
public:
    Wrap(T x) : v_(x) {}
    friend T unwrap(const Wrap& w) { return w.v_; }
    friend bool operator==(const Wrap& a, const Wrap& b) { return a.v_ == b.v_; }
};
struct Base {
    int v;
    friend int readBase(const Base& b) { return b.v; }
};
struct Derived : Base { };
}
int main() {
    N::Wrap<int> a(10);
    N::Wrap<int> b(10);
    N::Wrap<long> l(7L);
    N::Derived d;
    d.v = 9;
    return unwrap(a) + static_cast<int>(unwrap(l)) + (a == b ? 5 : 0) + readBase(d);
}
)";
        const auto resTmplFriend        = compileHosted(tmplFriendSrc);
        COMPILER_EXPECT_TRUE(resTmplFriend.success);
        // 10 + 7 + 5 + 9 = 31.
        COMPILER_EXPECT_EQ(runElf(resTmplFriend.elfBytes, "tmpl_hidden_friend"), 31);

        // Negative: hidden friend with no associated argument must be rejected.
        const std::string badNoArgFriend = R"(
struct S {
    friend int secret() { return 1; }
};
int main() {
    return secret();
}
)";
        COMPILER_EXPECT_FALSE(compileHosted(badNoArgFriend).success);

        // Negative: qualified call to template hidden friend must be rejected.
        const std::string badQualTmplFriend = R"(
namespace N {
template <typename T>
struct Wrap {
    T v;
    friend T unwrap(const Wrap& w) { return w.v; }
};
}
int main() {
    N::Wrap<int> a { 4 };
    return N::unwrap(a);
}
)";
        COMPILER_EXPECT_FALSE(compileHosted(badQualTmplFriend).success);

        // 3. Elaborated type specifiers (ISO §6.5.5 / §9.2.9.4).
        const std::string elabOkSrc = R"(
struct LocalS { int x; };
namespace N {
    struct S { int x; };
    int S() { return 3; }
    enum Color { Red = 3, Blue = 8 };
}
enum GlobalColor { GC = 2 };
enum GlobalColor gColor = GC;
union U { int a; };
typedef struct CTag { int x; } CTag;
int main() {
    int LocalS = 5;
    struct LocalS ls { 7 };
    struct N::S ns { 4 };
    int Color = 1;
    enum N::Color nc = N::Red;
    int U = 2;
    union U u { 9 };
    struct CTag ct { 6 };
    // 5 + 7 + 3 + 4 + 1 + 3 + 2 + 2 + 9 + 6 = 42.
    return LocalS + ls.x + N::S() + ns.x + Color + static_cast<int>(nc) + static_cast<int>(gColor) + U + u.a + ct.x;
}
)";
        const auto resElabOk        = compileHosted(elabOkSrc);
        COMPILER_EXPECT_TRUE(resElabOk.success);
        COMPILER_EXPECT_EQ(runElf(resElabOk.elfBytes, "elab_types_ok"), 42);

        // Negative: elaborated struct cannot name a pure alias.
        COMPILER_EXPECT_FALSE(compileHosted(
            "struct Real { int x; };\nusing Alias = Real;\nint main() { struct Alias a { 1 }; return a.x; }\n")
                .success);
        // Negative: elaborated struct cannot name an enum.
        COMPILER_EXPECT_FALSE(compileHosted("enum E { A = 1 };\nint main() { struct E x; return 0; }\n").success);
        // Negative: elaborated enum cannot name a struct.
        COMPILER_EXPECT_FALSE(
            compileHosted("struct Real { int x; };\nint main() { enum Real x; return 0; }\n").success);
        // Negative: elaborated union cannot name a struct.
        COMPILER_EXPECT_FALSE(
            compileHosted("struct Real { int x; };\nint main() { union Real x; return 0; }\n").success);
        // Negative: elaborated struct cannot name a union.
        COMPILER_EXPECT_FALSE(compileHosted("union U { int a; };\nint main() { struct U x; return 0; }\n").success);
    }

    // Phase 7 (REQ-CPP23-12-01): Rewritten/reversed operators, ref-to-array, contextual bool,
    // ref-qualified member overloads, overloaded function address selection, and UDL resolution.
    {
        // 1. Rewritten and reversed == and <=> candidates.
        const std::string rwSrc = R"(
#include <compare>
struct Num {
    int v;
    bool operator==(int rhs) const { return v == rhs; }
    std::strong_ordering operator<=>(int rhs) const {
        if (v < rhs) return std::strong_ordering::less;
        if (v > rhs) return std::strong_ordering::greater;
        return std::strong_ordering::equal;
    }
};
int main() {
    Num n{10};
    if (!(n == 10)) return 1;
    if (!(10 == n)) return 2;
    if (!(n != 5)) return 3;
    if (!(5 != n)) return 4;
    if (!(n > 5)) return 5;
    if (!(5 < n)) return 6;
    if (!(15 > n)) return 7;
    if (!(n <= 10 && 10 >= n)) return 8;
    return 0;
}
)";
        const auto rwRes        = compileHosted(rwSrc);
        COMPILER_EXPECT_TRUE(rwRes.success);
        COMPILER_EXPECT_EQ(runElf(rwRes.elfBytes, "rewritten_ops"), 0);

        // 2. Reference-to-array overload ranking and contextual explicit operator bool().
        const std::string arrBoolSrc = R"(
int pick_arr(int (&)[4]) { return 1; }
int pick_arr(int*) { return 2; }
struct Flag {
    bool ok;
    explicit operator bool() const { return ok; }
};
int main() {
    int a[4] = {1, 2, 3, 4};
    int* p = a;
    if (pick_arr(a) != 1 || pick_arr(p) != 2) return 1;
    Flag t{true};
    Flag f{false};
    int r = 0;
    if (t) r += 1;
    if (!f) r += 2;
    if (t && !f) r += 4;
    r += (t ? 8 : 0);
    return (r == 15) ? 0 : 2;
}
)";
        const auto abRes             = compileHosted(arrBoolSrc);
        COMPILER_EXPECT_TRUE(abRes.success);
        COMPILER_EXPECT_EQ(runElf(abRes.elfBytes, "arr_rank_bool"), 0);

        // 3. Ref-qualified member overloads (&, const&, &&, const&&).
        const std::string refQualSrc = R"(
struct Obj {
    int get() & { return 1; }
    int get() const& { return 2; }
    int get() && { return 3; }
    int get() const&& { return 4; }
};
const Obj make_const_obj() { return Obj{}; }
int main() {
    Obj o;
    const Obj co{};
    int r1 = o.get();
    int r2 = co.get();
    int r3 = Obj{}.get();
    int r4 = make_const_obj().get();
    return (r1 == 1 && r2 == 2 && r3 == 3 && r4 == 4) ? 0 : (r1 * 1000 + r2 * 100 + r3 * 10 + r4);
}
)";
        const auto rqRes             = compileHosted(refQualSrc);
        COMPILER_EXPECT_TRUE(rqRes.success);
        COMPILER_EXPECT_EQ(runElf(rqRes.elfBytes, "ref_qual_overloads"), 0);

        // 4. Overloaded function address selection (init, assignment, argument).
        const std::string fnAddrSrc = R"(
int ov(int x) { return x + 1; }
int ov(double x) { return static_cast<int>(x) + 10; }
int call_with_fn(int (*fp)(int), int v) { return fp(v); }
int main() {
    int (*f1)(int) = &ov;
    int (*f2)(double) = ov;
    int r1 = f1(5);
    int r2 = f2(5.0);
    int r3 = call_with_fn(ov, 6);
    if (r1 != 6 || r2 != 15 || r3 != 7) return 1;
    return 0;
}
)";
        const auto faRes            = compileHosted(fnAddrSrc);
        COMPILER_EXPECT_TRUE(faRes.success);
        COMPILER_EXPECT_EQ(runElf(faRes.elfBytes, "overloaded_fn_addr"), 0);

        // 5. UDL operator resolution (integer, floating-point, string).
        const std::string udlSrc = R"(
constexpr unsigned long long operator""_k(unsigned long long v) { return v * 1000ULL; }
constexpr unsigned long operator""_len(const char*, unsigned long n) { return n; }
int main() {
    auto a = 3_k;
    auto b = "hello"_len;
    return (a == 3000ULL && b == 5UL) ? 0 : 1;
}
)";
        const auto udlRes        = compileHosted(udlSrc);
        COMPILER_EXPECT_TRUE(udlRes.success);
        COMPILER_EXPECT_EQ(runElf(udlRes.elfBytes, "udl_resolution"), 0);
    }

    // Phase 13 Batch 1 (REQ-CPP23-6-03, REQ-CPP23-12-03): Enclosing-class lookup,
    // static constant scope, ADL operator templates, and iterative operator-> chaining.
    {
        const std::string encLookupSrc = R"(
namespace ns {
struct Limits {
    static constexpr int kMax = 12;
};
struct Outer {
    enum class Kind { Atom, List };
    struct Inner {
        Kind k { Kind::Atom };
        int val { 5 };
    };
    static constexpr int kCap = Limits::kMax;
};
}
int main() {
    ns::Outer::Inner node;
    return (node.k == ns::Outer::Kind::Atom ? node.val : 0) + ns::Outer::kCap;
}
)";
        const auto encRes              = compileHosted(encLookupSrc);
        COMPILER_EXPECT_TRUE(encRes.success);
        COMPILER_EXPECT_EQ(runElf(encRes.elfBytes, "p13_enclosing_lookup"), 17);

        const std::string adlTmplOpSrc = R"(
namespace lib {
template <typename T>
struct Box {
    T v;
};
template <typename T>
bool operator==(const Box<T>& a, const Box<T>& b)
{
    return a.v == b.v;
}
}
int main() {
    lib::Box<int> a { 7 };
    lib::Box<int> b { 7 };
    lib::Box<int> c { 9 };
    return (a == b && a != c) ? 11 : 1;
}
)";
        const auto adlRes              = compileHosted(adlTmplOpSrc);
        COMPILER_EXPECT_TRUE(adlRes.success);
        COMPILER_EXPECT_EQ(runElf(adlRes.elfBytes, "p13_adl_tmpl_op"), 11);

        const std::string arrowChainSrc = R"(
struct Target {
    int val;
    int get() const { return val + 1; }
};
struct Hop1 {
    Target* p;
    Target* operator->() const { return p; }
};
struct Hop2 {
    Hop1 h;
    Hop1 operator->() const { return h; }
};
int main() {
    Target t { 20 };
    Hop2 wrapper { Hop1 { &t } };
    return wrapper->val + wrapper->get();
}
)";
        const auto arrowRes             = compileHosted(arrowChainSrc);
        COMPILER_EXPECT_TRUE(arrowRes.success);
        COMPILER_EXPECT_EQ(runElf(arrowRes.elfBytes, "p13_arrow_chain"), 41);

        // Batch 2 (REQ-CPP23-6-03, REQ-CPP23-12-03): relative child namespace using-decl,
        // out-of-line member default args, and nested template class alias operator->().
        const std::string relNsSrc = R"(
namespace outer {
namespace detail {
int helper(int x) { return x + 5; }
}
using detail::helper;
int run() { return helper(8); }
}
int main() {
    return outer::run();
}
)";
        const auto relNsRes        = compileHosted(relNsSrc);
        COMPILER_EXPECT_TRUE(relNsRes.success);
        COMPILER_EXPECT_EQ(runElf(relNsRes.elfBytes, "p13_rel_ns_using"), 13);

        const std::string oolDefArgSrc = R"(
struct P {
    int foo(int a, int b = 10, int c = 20);
};
int P::foo(int a, int b, int c) {
    return a + b + c;
}
int main() {
    P p;
    return p.foo(3);
}
)";
        const auto oolDefRes           = compileHosted(oolDefArgSrc);
        COMPILER_EXPECT_TRUE(oolDefRes.success);
        COMPILER_EXPECT_EQ(runElf(oolDefRes.elfBytes, "p13_ool_defarg"), 33);

        const std::string nestedAliasArrowSrc = R"(
template <typename T>
struct Container {
    struct Entry { T val; };
    struct ConstIter {
        using value_type = Entry;
        using pointer = const value_type*;
        const value_type* ptr;
        pointer operator->() const { return ptr; }
    };
    ConstIter make(const Entry* e) const { return ConstIter { e }; }
};
int main() {
    Container<int>::Entry e { 29 };
    Container<int> c;
    auto it = c.make(&e);
    return it->val;
}
)";
        const auto nestedArrowRes             = compileHosted(nestedAliasArrowSrc);
        COMPILER_EXPECT_TRUE(nestedArrowRes.success);
        COMPILER_EXPECT_EQ(runElf(nestedArrowRes.elfBytes, "p13_nested_alias_arrow"), 29);
    }

    // ISO/IEC 14882:2024 [over.match.copy], [dcl.init]. The conversion produces the final object.
    {
        const auto result = compileHosted(R"(
struct Reading {
    int value;
    Reading(int n) : value(n) {}
    Reading(const Reading& other) : value(other.value + 1) {}
};
struct Sensor {
    int raw;
    operator Reading() const { return Reading(raw * 2); }
};
int main() {
    Sensor sensor { 21 };
    Reading reading = sensor;
    Reading copy = reading;
    return reading.value == 42 && copy.value == 43 ? 0 : 1;
}
)");
        COMPILER_EXPECT_TRUE(result.success);
        COMPILER_EXPECT_EQ(runElf(result.elfBytes, "copy_conversion"), 0);
    }

    // ISO/IEC 14882:2024 [temp.friend], [basic.lookup.argdep].
    {
        const auto result = compileHosted(R"(
template<class T> struct Group {
    struct Row {
        T n;
        friend bool operator==(const Row& a, const Row& b) { return a.n == b.n; }
    };
};
int main() {
    Group<int>::Row a{7}, b{8};
    Group<long>::Row c{9}, d{9};
    return (a == b) || !(c == d);
}
)");
        COMPILER_EXPECT_TRUE(result.success);
        COMPILER_EXPECT_EQ(runElf(result.elfBytes, "nested_operator"), 0);
    }

    // ISO/IEC 14882:2024 [expr.prim.req], [concept.assignable], [iterator.concept.output].
    {
        const auto result = compileHosted(R"(
#include <iterator>
struct Cursor {
    using difference_type = long;
    using iterator_category = std::input_iterator_tag;
    using value_type = int;
    int* p;
    decltype(auto) operator[](long i) const { return p[i]; }
    decltype(auto) operator*() const { return *p; }
    Cursor& operator++() { ++p; return *this; }
    Cursor operator++(int) { Cursor old = *this; ++p; return old; }
};
struct Locked { Locked& operator=(Locked&&) = delete; };
struct BadStep {
    using difference_type = long;
    void operator++();
    void operator++(int);
};
static_assert(std::same_as<std::common_reference_t<const Cursor&, const Cursor&>, const Cursor&>);
static_assert(std::move_constructible<Cursor>);
static_assert(std::assignable_from<Cursor&, Cursor>);
static_assert(std::output_iterator<Cursor, int>);
static_assert(std::input_iterator<Cursor>);
static_assert(std::random_access_iterator<int*>);
static_assert(requires(Cursor c) { { *c } -> std::same_as<int&>; { c[0] } -> std::same_as<int&>; });
static_assert(std::output_iterator<int*, int>);
static_assert(!std::output_iterator<const int*, int>);
static_assert(!std::assignable_from<Locked&, Locked>);
static_assert(!std::weakly_incrementable<BadStep>);
int main() { return 0; }
)");
        COMPILER_EXPECT_TRUE(result.success);
    }

    // ISO/IEC 14882:2024 [temp.spec.partial.match], [class.conv.ctor], [class.friend], [over.call.object].
    {
        const auto result = compileHosted(R"(
#include <concepts>
template<class T> struct Holder { T& get(); };
template<class T> inline constexpr bool tagged = false;
template<class U> inline constexpr bool tagged<Holder<U>> = true;
static_assert(tagged<Holder<int&>>);
static_assert(!tagged<int>);
struct Accept { template<class T> Accept(T&&) {} };
struct Direct { template<class T> explicit Direct(T&&) {} };
static_assert(std::convertible_to<Holder<int&>&&, Accept>);
static_assert(!std::convertible_to<Holder<int&>&&, Direct>);
namespace n {
struct Ptr {
    using Step = long;
    int* p;
    friend int* operator+(Ptr a, Step n) { return a.p + n; }
};
struct Invoke { template<class T> constexpr T operator()(T t) const { return t; } };
inline constexpr Invoke invoke{};
}
int main() { return n::invoke(0); }
)");
        COMPILER_EXPECT_TRUE(result.success);
    }

    // ISO/IEC 14882:2024 [range.access], [iterator.cust.move].
    {
        const auto result = compileHosted(R"(
#include <ranges>
struct Series {
    int* begin() const { return nullptr; }
    int* end() const { return nullptr; }
    int* rbegin() const { return nullptr; }
    int* rend() const { return nullptr; }
};
template<class T> concept Accessible = requires(T&& t) {
    std::ranges::begin(static_cast<T&&>(t));
    std::ranges::end(static_cast<T&&>(t));
    std::ranges::rbegin(static_cast<T&&>(t));
    std::ranges::rend(static_cast<T&&>(t));
};
static_assert(Accessible<Series&>);
static_assert(Accessible<const Series&>);
static_assert(!Accessible<Series>);
int main() { return 0; }
)");
        COMPILER_EXPECT_TRUE(result.success);
    }
    {
        const auto result = compileHosted(R"(
#include <iterator>
int main() { int value = 0; int* p = &value; std::ranges::iter_move(p); return 0; }
)");
        COMPILER_EXPECT_TRUE(hasDiagnostic(result, compiler::diag::DiagnosticId::PreprocessorWarning));
    }

    // ISO/IEC 14882:2024 [alg.random.sample].
    {
        const std::string population = R"(
#include <algorithm>
struct Input {
    using value_type = int;
    using pointer = int*;
    using reference = int&;
    using difference_type = long;
    using iterator_category = std::input_iterator_tag;
    int* p;
    int& operator*() const { return *p; }
    Input& operator++() { ++p; return *this; }
    bool operator!=(Input b) const { return p != b.p; }
};
struct Engine { unsigned operator()() const { return 0; } };
int main() {
    int v = 0;
    Input p{&v};
)";
        const auto valid             = compileHosted(population + "std::sample(p, p, &v, 1, Engine{}); return 0; }");
        COMPILER_EXPECT_TRUE(valid.success);
        const auto invalid = compileHosted(population + "std::sample(p, p, p, 1, Engine{}); return 0; }");
        COMPILER_EXPECT_TRUE(hasDiagnostic(invalid, compiler::diag::DiagnosticId::StaticAssertFailed));
    }

    // ISO/IEC 14882:2024 [temp.constr.order], [temp.spec.partial].
    {
        const auto result = compileHosted(R"(
#include <iterator>
template<std::input_or_output_iterator> struct Slot {};
template<std::input_iterator T> struct Slot<T> {};
int main() { return 0; }
)");
        COMPILER_EXPECT_TRUE(result.success);
    }

    // ISO/IEC 14882:2024 [over.match.oper], [expr.ass].
    {
        const auto result = compileHosted(R"(
struct Proxy { int* p; void operator+=(int n) const { *p += n; } };
Proxy cell(int* p) { return Proxy{p}; }
int main() { int n = 3; cell(&n) += 4; return n; }
)");
        COMPILER_EXPECT_TRUE(result.success);
        COMPILER_EXPECT_EQ(runElf(result.elfBytes, "temporary_proxy"), 7);
        COMPILER_EXPECT_TRUE(!compileHosted("int f(); int main() { f() += 1; }").success);
    }

    // ISO/IEC 14882:2024 [conv.ptr], [over.ics.rank].
    {
        const auto result = compileHosted(R"(
struct Port { int value; explicit Port(int* p) : value(p == nullptr ? 4 : 9) {} };
int choose(int*) { return 1; }
int choose(int) { return 2; }
int read(int* p) { return p == nullptr ? 8 : 0; }
int main() { Port p(0); return p.value + choose(0) + read(0U); }
)");
        COMPILER_EXPECT_TRUE(result.success);
        COMPILER_EXPECT_EQ(runElf(result.elfBytes, "null_literal"), 14);
        COMPILER_EXPECT_TRUE(!compileHosted("void f(int*); int main() { int n = 0; f(n); }").success);
    }

    // [class.base.init] An empty member initialiser constructs the member in place.
    {
        const auto result = compileHosted(R"(
struct Local { int data; int* address; Local() : data(42), address(&data) {} };
struct Wrapper { Local member{}; Wrapper() {} };
int main() { Wrapper box; return box.member.address == &box.member.data ? 0 : 1; }
)");
        COMPILER_EXPECT_TRUE(result.success);
        COMPILER_EXPECT_EQ(runElf(result.elfBytes, "member_address"), 0);
    }
    // [basic.start.main] A program cannot name its entry point in an expression.
    COMPILER_EXPECT_TRUE(!compileHosted("int main() { auto p = &main; return 0; }").success);

    // [temp.mem.func] Attach operator bodies to the class pattern before substitution.
    {
        const auto result = compileHosted(R"(
template<class T> struct Ref {
    T* ptr;
    void operator+=(const T& value) const;
};
template<class T> void Ref<T>::operator+=(const T& value) const { *ptr += value; }
int main() { int n = 4; Ref<int>{&n} += 3; return n; }
)");
        COMPILER_EXPECT_TRUE(result.success);
        COMPILER_EXPECT_EQ(runElf(result.elfBytes, "proxy_definition"), 7);
    }

    // [class.base.init] A base alias must select the requested constructor.
    {
        const std::string base = R"(
struct Base { int n; Base(): n(1) {} Base(int x): n(x) {} };
using Alias = Base;
)";
        const auto result      = compileHosted(base + R"(
struct Child : Alias { Child() : Alias(7) {} };
int main() { Child c; return c.n; }
)");
        COMPILER_EXPECT_TRUE(result.success);
        COMPILER_EXPECT_EQ(runElf(result.elfBytes, "base_alias"), 7);
        COMPILER_EXPECT_TRUE(!compileHosted(base + R"(
struct Child : Alias { Child() : Alias(7, 8) {} };
int main() { Child c; return c.n; }
)")
                .success);
    }
    // [over.match.ctor] A nonzero literal must still reach the converting constructor template.
    COMPILER_EXPECT_TRUE(compileHosted(R"(
#include <chrono>
int main() { constexpr std::chrono::duration<double> d(5); static_assert(d.count() == 5); }
)")
            .success);

    // [class.mfct.non.static] A qualified call through a typedef uses the enclosing object.
    {
        const auto result = compileHosted(R"(
template<class T> struct Storage { T value; void store(T n) { value = n; } };
template<class T> struct Item : Storage<T> {
    typedef Storage<T> base;
    void update(T n) { base::store(n); }
};
int main() { Item<int> item{}; item.update(23); return item.value; }
)");
        COMPILER_EXPECT_TRUE(result.success);
        COMPILER_EXPECT_EQ(runElf(result.elfBytes, "alias_receiver"), 23);
    }
    return 0;
}
