/**
 * @file test_sema_class_model.cpp
 * @brief TDD unit and ELF64 execution tests for Stage 3 Milestone 3.2 class object model.
 * @verifies REQ-CPP23-11-01
 * @verifies REQ-CPP23-11-02
 * @verifies REQ-CPP23-6.3-01
 * @verifies REQ-CPP23-9-01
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
        = std::filesystem::temp_directory_path() / ("ccc_m32_" + tag + "_" + std::to_string(getpid()));
    if (!compiler::x64::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
        return -1;
    }
    const int status = std::system(tmpExe.c_str());
    std::error_code ec;
    std::filesystem::remove(tmpExe, ec);
    if (status < 0 || !WIFEXITED(status)) {
        return -1;
    }
    return WEXITSTATUS(status);
}

} // namespace

/**
 * @brief Exercise Itanium layout, EBO, bit-fields, multiple/virtual inheritance, access, and special members.
 * @return Zero on test suite success.
 */
int main()
{
    // 1. EBO, [[no_unique_address]], union, bit-fields, and offsetof.
    {
        const std::string layoutSrc = R"(
#include <cstddef>

struct Empty1 {};
struct Empty2 {};

struct EboPair : Empty1, Empty2 {
    int x;
};

struct SameEmptyHolder {
    [[no_unique_address]] Empty1 a;
    [[no_unique_address]] Empty1 b;
};

union Packet {
    int i;
    unsigned char bytes[4];
};

struct Bits {
    unsigned int low : 3;
    int mid : 5;
    unsigned int : 0;
    unsigned int high : 4;
};

static_assert(sizeof(EboPair) == 4);
static_assert(__builtin_offsetof(EboPair, x) == 0);
static_assert(sizeof(SameEmptyHolder) == 2);
static_assert(sizeof(Bits) == 8);
static_assert(offsetof(Bits, high) == 4);

int main() {
    EboPair ep { 7 };
    SameEmptyHolder sh;
    Packet pk;
    pk.i = 0x12345678;
    Bits bf { 0, 0, 0 };
    bf.low = 5;
    bf.mid = -3;
    bf.high = 9;
    if (sizeof(ep) != 4) return 1;
    if (sizeof(sh) != 2) return 2;
    if (pk.bytes[0] != 0x78) return 3;
    if (bf.low != 5) return 4;
    if (bf.mid != -3) return 5;
    if (bf.high != 9) return 6;
    if (__builtin_offsetof(Bits, high) != 4) return 7;
    return 55;
}
)";
        const auto resLayout        = compileHosted(layoutSrc);
        COMPILER_EXPECT_TRUE(resLayout.success);
        COMPILER_EXPECT_EQ(runElf(resLayout.elfBytes, "layout"), 55);
    }

    // 2. Non-virtual multiple inheritance, secondary vtable thunks, and diamond virtual inheritance.
    {
        const std::string multiSrc = R"(
struct A {
    long a;
    A(long v) : a(v) {}
    virtual long getA() const { return a; }
};

struct B {
    long b;
    B(long v) : b(v) {}
    virtual long getB() const { return b; }
};

struct C : A, B {
    long c;
    C(long va, long vb, long vc) : A(va), B(vb), c(vc) {}
    long getA() const override { return a + c; }
    long getB() const override { return b + c; }
};

struct VBase {
    long vx;
    VBase(long v) : vx(v) {}
};

struct VLeft : virtual VBase {
    long lx;
    VLeft(long v, long l) : VBase(v), lx(l) {}
};

struct VRight : virtual VBase {
    long rx;
    VRight(long v, long r) : VBase(v), rx(r) {}
};

struct Diamond : VLeft, VRight {
    Diamond(long v, long l, long r) : VBase(v), VLeft(0, l), VRight(0, r) {}
};

int main() {
    C obj(10, 20, 5);
    A* pa = &obj;
    B* pb = &obj;
    if (pa->getA() != 15) return 1;
    if (pb->getB() != 25) return 2;
    C* pcBack = static_cast<C*>(pb);
    if (pcBack != &obj) return 3;

    Diamond d(7, 11, 13);
    VBase* pvb1 = static_cast<VLeft*>(&d);
    VBase* pvb2 = static_cast<VRight*>(&d);
    if (pvb1 != pvb2) return 4;
    if (d.vx + d.lx + d.rx != 31) return 5;
    return 77;
}
)";
        const auto resMulti        = compileHosted(multiSrc);
        COMPILER_EXPECT_TRUE(resMulti.success);
        COMPILER_EXPECT_EQ(runElf(resMulti.elfBytes, "multi_diamond"), 77);
    }

    // 3. Access control (public/protected/private/friend/nested) and negative ambiguity/access checks.
    {
        const std::string friendOkSrc = R"(
class Vault {
private:
    int secret;
    friend int readVault(const Vault& v);
    friend class Inspector;
public:
    class Key {
    public:
        int peek(const Vault& v) const { return v.secret + 1; }
    };
    Vault(int s) : secret(s) {}
};

class Inspector {
public:
    int read(const Vault& v) const { return v.secret; }
};

int readVault(const Vault& v) {
    return v.secret;
}

int main() {
    Vault v(41);
    Inspector ins;
    Vault::Key k;
    return (readVault(v) == 41 && ins.read(v) == 41 && k.peek(v) == 42) ? 42 : 1;
}
)";
        const auto resFriend          = compileHosted(friendOkSrc);
        COMPILER_EXPECT_TRUE(resFriend.success);
        COMPILER_EXPECT_EQ(runElf(resFriend.elfBytes, "friend_ok"), 42);

        const std::string privErrSrc = R"(
class Box {
private:
    int x;
public:
    Box(int v) : x(v) {}
};
int main() {
    Box b(3);
    return b.x;
}
)";
        const auto resPrivErr        = compileHosted(privErrSrc);
        COMPILER_EXPECT_TRUE(!resPrivErr.success);

        const std::string ambigDiamondSrc = R"(
struct L { int x; };
struct R { int x; };
struct D : L, R {};
int main() {
    D d;
    return d.x;
}
)";
        const auto resAmbig               = compileHosted(ambigDiamondSrc);
        COMPILER_EXPECT_TRUE(!resAmbig.success);
    }

    // 4. Rule of 0/3/5 deletion, delegating & inheriting ctors, nested & local classes.
    {
        const std::string ctorSrc = R"(
struct Base {
    int x;
    int y;
    Base(int a, int b) : x(a), y(b) {}
};

struct Derived : Base {
    using Base::Base;
};

struct Deleg {
    int a;
    int b;
    Deleg(int x) : Deleg(x, 30) {}
    Deleg(int x, int y) : a(x), b(y) {}
};

struct Outer {
    struct Inner {
        int v;
    };
    Inner make(int n) const { return Inner { n + 1 }; }
};

int helperA() {
    struct Local {
        int val() const { return 11; }
    };
    Local l;
    return l.val();
}

int helperB() {
    struct Local {
        int val() const { return 22; }
    };
    Local l;
    return l.val();
}

int main() {
    Derived drv(10, 20);
    Deleg dlg(12);
    Outer o;
    Outer::Inner in = o.make(4);
    return drv.x + drv.y + dlg.a + dlg.b + in.v + helperA() + helperB();
}
)";
        const auto resCtor        = compileHosted(ctorSrc);
        COMPILER_EXPECT_TRUE(resCtor.success);
        // 10 + 20 + 12 + 30 + 5 + 11 + 22 = 110.
        COMPILER_EXPECT_EQ(runElf(resCtor.elfBytes, "ctors_local"), 110);

        const std::string moveDeletesCopySrc = R"(
struct MoveOnly {
    int v;
    MoveOnly(int x) : v(x) {}
    MoveOnly(MoveOnly&& o) : v(o.v) {}
};
int sink(MoveOnly m) { return m.v; }
int main() {
    MoveOnly m(5);
    return sink(m);
}
)";
        const auto resMoveDel                = compileHosted(moveDeletesCopySrc);
        COMPILER_EXPECT_TRUE(!resMoveDel.success);
    }

    // Group 5: Abstract status across secondary vtables and virtual base paths.
    {
        const std::string partlyPureSrc = R"(
struct A {
    virtual void f() = 0;
};
struct B : A {
    virtual void f() {}
};
struct C : virtual A {
};
struct D : B, C {
};
int main() {
    D d;
    return 0;
}
)";
        const auto resPartlyPure        = compileHosted(partlyPureSrc);
        COMPILER_EXPECT_TRUE(!resPartlyPure.success);

        const std::string nonPureOnePathSrc = R"(
struct A {
    virtual int f() = 0;
};
struct B : virtual A {
    virtual int f() { return 17; }
};
struct C : virtual A {
};
struct D : B, C {
};
int main() {
    D d;
    return d.f();
}
)";
        const auto resNonPure               = compileHosted(nonPureOnePathSrc);
        COMPILER_EXPECT_TRUE(resNonPure.success);
        COMPILER_EXPECT_EQ(runElf(resNonPure.elfBytes, "non_pure_one_path"), 17);

        const std::string secondaryPureSrc = R"(
struct P1 {
    virtual void f() = 0;
};
struct P2 {
    virtual void g() = 0;
};
struct Q : P1, P2 {
    void f() override {}
};
int main() {
    Q q;
    return 0;
}
)";
        const auto resSecondaryPure        = compileHosted(secondaryPureSrc);
        COMPILER_EXPECT_TRUE(!resSecondaryPure.success);

        const std::string multiNsShadowSrc = R"(
namespace NsConcrete {
struct A {
    virtual void f() = 0;
};
struct B : virtual A {
};
struct C : virtual A {
    virtual void f();
};
struct D : B, C {
    virtual void f();
};
}
namespace NsPartlyPure {
struct A {
    virtual void f() = 0;
};
struct B : A {
    virtual void f();
};
struct C : virtual A {
};
struct D : B, C {
};
void g() {
    (void)new D;
}
}
)";
        const auto resMultiNsShadow        = compileHosted(multiNsShadowSrc);
        COMPILER_EXPECT_TRUE(!resMultiNsShadow.success);
    }

    // Phase 6 (REQ-CPP23-6.3-01): ODR rules, valid redeclarations, and complete-class context lookup.
    {
        // 1. Complete-class context: member bodies, ctor init, default args, NSDMI, and conditional noexcept(expr).
        const std::string completeClassSrc = R"(
template <typename T>
concept NothrowWork = requires(T t) {
    { t.work() } noexcept;
};

struct NonTmplComplete {
    NonTmplComplete(int v) : x_(v), y_(kBase + v) {}
    int get() const { return x_ + y_ + kSeed + helper(); }
    int add(int a, int b = kDef) const { return a + b; }
    int helper() const { return z_; }
    int work() noexcept(kNoThrow) { return x_; }
    int nsdmi_ = kSeed + makeVal();
    static constexpr int makeVal() { return 6; }
    int x_;
    int y_;
    int z_ = 2;
    static constexpr int kBase = 3;
    static constexpr int kSeed = 4;
    static constexpr int kDef = 7;
    static constexpr bool kNoThrow = true;
};

struct ThrowingGuard {
    int work() noexcept(kNoThrow) { return 1; }
    static constexpr bool kNoThrow = false;
};

template <typename T>
struct TmplComplete {
    T get() const { return v_ + offset(); }
    T offset() const { return bias_; }
    template <typename U>
    T mix(U u) const { return get() + static_cast<T>(u); }
    static T make(int x) { return static_cast<T>(x + kBias); }
    int work() noexcept(kFlag) { return 1; }
    T initVal = kSeed + makeInit();
    static constexpr T makeInit() { return 5; }
    T v_ = 10;
    T bias_ = 4;
    static constexpr int kBias = 6;
    static constexpr T kSeed = 8;
    static constexpr bool kFlag = true;
};

template <typename T>
struct TmplThrowing {
    int work() noexcept(kFlag) { return 1; }
    static constexpr bool kFlag = false;
};

static_assert(NothrowWork<NonTmplComplete>);
static_assert(!NothrowWork<ThrowingGuard>);
static_assert(NothrowWork<TmplComplete<int>>);
static_assert(!NothrowWork<TmplThrowing<int>>);

int main() {
    NonTmplComplete c(1);
    TmplComplete<int> tc;
    // c.get() = 1 + 4 + 4 + 2 = 11, c.add(2) = 9, c.nsdmi_ = 10
    // tc.mix(3) = 17, TmplComplete<int>::make(1) = 7, tc.initVal = 13
    // Total = 11 + 9 + 10 + 17 + 7 + 13 = 67.
    return c.get() + c.add(2) + c.nsdmi_ + tc.mix(3) + TmplComplete<int>::make(1) + tc.initVal;
}
)";
        const auto resComplete             = compileHosted(completeClassSrc);
        COMPILER_EXPECT_TRUE(resComplete.success);
        COMPILER_EXPECT_EQ(runElf(resComplete.elfBytes, "complete_class_ctx"), 67);

        // 2. Valid redeclarations (ISO §6.3 / §9.2.4 / G5-046 / G5-047).
        const std::string validRedeclSrc = R"(
constexpr int sq(int x);
constexpr int sq(int x);
constexpr int sq(int x) { return x * x; }
static_assert(sq(4) == 16);

extern int gShared;
extern int gShared;
int gShared = 9;
extern int gShared;

extern const int gConst;
constexpr int gConst = 11;

struct Fwd;
struct Fwd { int a; };
struct Fwd;

using SameT = int;
using SameT = int;

enum { AnonA = 1 };
enum { AnonB = 2 };

namespace std_like {
template <typename CharT>
struct char_traits;
template <typename CharT>
struct char_traits { static constexpr int k = 1; };
template <>
struct char_traits<char> { static constexpr int k = 7; };
template <typename CharT>
struct char_traits;
}

template <typename T>
T idFn(T x);
template <typename T>
T idFn(T x) { return x; }
template <typename T>
T idFn(T x);

int main() {
    Fwd f { 4 };
    SameT s = AnonA + AnonB;
    // 9 + 9 + 11 + 4 + 3 + 8 + 5 = 49.
    return sq(3) + gShared + gConst + f.a + s + std_like::char_traits<char>::k
        + std_like::char_traits<int>::k + idFn<int>(5);
}
)";
        const auto resRedecl             = compileHosted(validRedeclSrc);
        COMPILER_EXPECT_TRUE(resRedecl.success);
        COMPILER_EXPECT_EQ(runElf(resRedecl.elfBytes, "valid_redecls"), 49);

        // 3. ODR violation negative diagnostics (ISO §6.3).
        COMPILER_EXPECT_FALSE(
            compileHosted("struct Dup { int a; };\nstruct Dup { int b; };\nint main() { return 0; }\n").success);
        COMPILER_EXPECT_FALSE(
            compileHosted("enum DupE { A = 1 };\nenum DupE { B = 2 };\nint main() { return 0; }\n").success);
        COMPILER_EXPECT_FALSE(compileHosted("int gDup = 1;\nint gDup = 2;\nint main() { return gDup; }\n").success);
        COMPILER_EXPECT_FALSE(compileHosted("template <typename T> struct DupT { T a; };\ntemplate <typename T> struct "
                                            "DupT { T b; };\nint main() { return 0; }\n")
                .success);
        COMPILER_EXPECT_FALSE(compileHosted("template <typename T> constexpr int v = 1;\ntemplate <typename T> "
                                            "constexpr int v = 2;\nint main() { return v<int>; }\n")
                .success);
        COMPILER_EXPECT_FALSE(
            compileHosted("using BadT = int;\nusing BadT = double;\nint main() { return 0; }\n").success);
        COMPILER_EXPECT_FALSE(compileHosted("struct BadF { int a; int a; };\nint main() { return 0; }\n").success);
        COMPILER_EXPECT_FALSE(compileHosted(
            "int dup(int x) { return x; }\nint dup(int x) { return x + 1; }\nint main() { return dup(1); }\n")
                .success);
        COMPILER_EXPECT_FALSE(
            compileHosted("struct S { int f() { return 1; } int f() { return 2; } };\nint main() { return 0; }\n")
                .success);
    }

    // REQ-CPP23-9-01: constinit, thread_local, inline variables, CTAD, structured bindings,
    // using enum, extern "C", explicit(bool-expr), and standard [[...]] attribute semantics.
    {
        // 1. constinit, inline variables, and thread_local.
        const std::string declSrc = R"(
constexpr int makeVal() { return 42; }
constinit int gVal = makeVal();
inline int gInline = 10;
inline int gInline2 = 5;
struct Counter {
    inline static int count = 3;
};
int main() {
    static thread_local int localTls = 2;
    gVal += 1;
    localTls += 1;
    return gVal + gInline + gInline2 + Counter::count + localTls;
}
)";
        const auto declRes        = compileHosted(declSrc);
        COMPILER_EXPECT_TRUE(declRes.success);
        // 43 + 10 + 5 + 3 + 3 = 64.
        COMPILER_EXPECT_EQ(runElf(declRes.elfBytes, "constinit_inline_tls"), 64);

        // Negative: non-constant constinit initializer must fail.
        COMPILER_EXPECT_FALSE(
            compileHosted("int dyn() { return 5; }\nconstinit int gBad = dyn();\nint main() { return gBad; }\n")
                .success);

        // Global thread_local emits .tdata/.tbss in a relocatable ELF object.
        {
            compiler::driver::CompileOptions objOpts;
            objOpts.mode         = compiler::target::TargetMode::HostedUserspace;
            objOpts.outputKind   = compiler::x64::ELFOutputKind::RelocatableObject;
            objOpts.targetTriple = "x86_64-unknown-linux-gnu";
            objOpts.optLevel     = compiler::target::OptLevel::O1;
            const auto tlsObj    = compiler::driver::CompilerDriver::compileSource(
                "thread_local int gTls = 7;\nint main() { gTls += 1; return gTls; }\n", objOpts);
            COMPILER_EXPECT_TRUE(tlsObj.success);
        }

        // 2. CTAD: constructor, non-template/template deduction guides, aggregate, and alias CTAD.
        const std::string ctadSrc = R"(
template <typename T>
struct Wrap {
    T v;
    Wrap(T x) : v(x) {}
};

template <typename T>
struct Guided {
    T v;
    Guided(int x) : v(static_cast<T>(x)) {}
};
Guided(int) -> Guided<long>;

template <typename T>
struct Boxed {
    T v;
    Boxed(T x) : v(x) {}
};
template <typename T>
Boxed(T) -> Boxed<T>;

template <typename T, typename U>
struct Pair {
    T first;
    U second;
};

template <typename T, typename U>
struct CPair {
    T first;
    U second;
    CPair(T a, U b) : first(a), second(b) {}
};

template <typename T>
using SamePair = CPair<T, T>;

int main() {
    Wrap w(11);
    Guided g(5);
    Boxed bx(4);
    Pair p { 3, 4 };
    Pair p2(5, 6);
    SamePair sp(7, 8);
    return w.v + static_cast<int>(g.v) + static_cast<int>(sizeof(g.v))
        + bx.v + p.first + p.second + p2.first + p2.second + sp.first + sp.second;
}
)";
        const auto ctadRes        = compileHosted(ctadSrc);
        COMPILER_EXPECT_TRUE(ctadRes.success);
        // 11 + 5 + 8 + 4 + 3 + 4 + 5 + 6 + 7 + 8 = 61.
        COMPILER_EXPECT_EQ(runElf(ctadRes.elfBytes, "ctad_all"), 61);

        // Negative alias CTAD: conflicting deduced type arguments for SamePair<T>.
        COMPILER_EXPECT_FALSE(compileHosted(R"(
template <typename T, typename U>
struct CPair {
    T first;
    U second;
    CPair(T a, U b) : first(a), second(b) {}
};
template <typename T>
using SamePair = CPair<T, T>;
int main() {
    SamePair bad(7, 3.5);
    return bad.first;
}
)")
                .success);

        // 3. Structured bindings: arrays, ref bindings, data members, tuple-like, static, tls, lambda capture.
        const std::string sbSrc = R"(
namespace std {
template <typename T> struct tuple_size;
template <unsigned long I, typename T> struct tuple_element;
}
struct MyPair {
    int a;
    int b;
    template <unsigned long I>
    int get() const {
        if constexpr (I == 0) return a;
        else return b;
    }
};
namespace std {
template <> struct tuple_size<MyPair> { static constexpr unsigned long value = 2; };
template <> struct tuple_element<0, MyPair> { using type = int; };
template <> struct tuple_element<1, MyPair> { using type = int; };
}
struct Pt { int x; int y; };
int main() {
    int arr[2] = { 3, 4 };
    auto [a, b] = arr;
    auto& [ra, rb] = arr;
    ra += 10;
    Pt pt { 5, 6 };
    auto& [px, py] = pt;
    px += 1;
    MyPair mp { 10, 20 };
    auto [mx, my] = mp;
    static auto [sx, sy] = Pt { 1, 2 };
    static thread_local auto [tx, ty] = Pt { 2, 3 };
    auto [lx, ly] = Pt { 3, 4 };
    auto fn = [lx, &ly]() { ly += 2; return lx + ly; };
    return (a + b) + (arr[0] + rb) + (pt.x + py) + (mx + my) + (sx + sy) + (tx + ty) + fn();
}
)";
        const auto sbRes        = compileHosted(sbSrc);
        COMPILER_EXPECT_TRUE(sbRes.success);
        // 7 + 17 + 12 + 30 + 3 + 5 + 9 = 83.
        COMPILER_EXPECT_EQ(runElf(sbRes.elfBytes, "sb_all"), 83);

        // 4. using enum and extern "C" linkage.
        const std::string enumCSrc = R"(
enum class Color { Red = 1, Green = 2, Blue = 4 };
extern "C" int c_add(int a, int b) { return a + b; }
extern "C" {
    int c_mul(int a, int b) { return a * b; }
}
int main() {
    using enum Color;
    return static_cast<int>(Red) + static_cast<int>(Green) + static_cast<int>(Blue)
        + c_add(3, 4) + c_mul(2, 5);
}
)";
        const auto enumCRes        = compileHosted(enumCSrc);
        COMPILER_EXPECT_TRUE(enumCRes.success);
        // 7 + 7 + 10 = 24.
        COMPILER_EXPECT_EQ(runElf(enumCRes.elfBytes, "using_enum_extern_c"), 24);

        // 5. explicit(bool-expr) in class templates.
        const std::string expOkSrc = R"(
template <bool E>
struct Box {
    int v;
    explicit(E) Box(int x) : v(x) {}
    explicit(E) operator int() const { return v; }
};
int takeFalse(Box<false> b) { return b.v; }
int main() {
    Box<false> b = 5;
    int x = b;
    return takeFalse(6) + x;
}
)";
        const auto expOkRes        = compileHosted(expOkSrc);
        COMPILER_EXPECT_TRUE(expOkRes.success);
        COMPILER_EXPECT_EQ(runElf(expOkRes.elfBytes, "explicit_false"), 11);

        COMPILER_EXPECT_FALSE(compileHosted(R"(
template <bool E>
struct Box {
    int v;
    explicit(E) Box(int x) : v(x) {}
};
int takeTrue(Box<true> b) { return b.v; }
int main() { return takeTrue(5); }
)")
                .success);

        COMPILER_EXPECT_FALSE(compileHosted(R"(
template <bool E>
struct Box {
    int v;
    explicit(E) Box(int x) : v(x) {}
    explicit(E) operator int() const { return v; }
};
int main() {
    Box<true> b(5);
    int x = b;
    return x;
}
)")
                .success);

        // 6. Standard [[nodiscard]], [[deprecated]], and [[noreturn]] attribute semantics.
        const auto warnRes = compileHosted(R"(
struct [[nodiscard]] MustUse {
    int v;
};
[[nodiscard]] int important() { return 7; }
MustUse makeMustUse() { return MustUse { 3 }; }
[[deprecated("use newFn")]] int oldFn() { return 2; }
[[noreturn]] void deadEnd() { __builtin_unreachable(); }
int checkedPath(int k) {
    if (k == 0) deadEnd();
    return k;
}
int main() {
    important();
    makeMustUse();
    int r = oldFn() + checkedPath(3);
    return r;
}
)");
        COMPILER_EXPECT_TRUE(warnRes.success);
        uint32_t nodiscardWarns  = 0u;
        uint32_t deprecatedWarns = 0u;
        for (const auto& d : warnRes.diagnostics) {
            if (d.severity == compiler::diag::DiagnosticSeverity::Warning) {
                if (d.message.find("nodiscard") != std::string::npos) {
                    ++nodiscardWarns;
                }
                if (d.message.find("deprecated") != std::string::npos) {
                    ++deprecatedWarns;
                }
            }
        }
        COMPILER_EXPECT_EQ(nodiscardWarns, 2u);
        COMPILER_EXPECT_EQ(deprecatedWarns, 1u);

        // Casting a [[nodiscard]] result to void suppresses the warning.
        const auto supRes = compileHosted(R"(
[[nodiscard]] int important() { return 7; }
int main() {
    (void)important();
    return 0;
}
)");
        COMPILER_EXPECT_TRUE(supRes.success);
        uint32_t supWarns = 0u;
        for (const auto& d : supRes.diagnostics) {
            if (d.severity == compiler::diag::DiagnosticSeverity::Warning
                && d.message.find("nodiscard") != std::string::npos) {
                ++supWarns;
            }
        }
        COMPILER_EXPECT_EQ(supWarns, 0u);
    }

    // ISO/IEC 14882:2024 [dcl.fct], [over.match.funcs], [expr.call].
    {
        const auto object = compileHosted(R"(
struct Reading {
    unsigned long bits;
    unsigned long read(this Reading copy, unsigned long add) { return copy.bits + add; }
    int tag(this Reading&) { return 1; }
    int tag(this Reading const&) { return 2; }
    int tag(this Reading&&) { return 3; }
};
int main() {
    Reading r{41};
    const Reading& c = r;
    Reading* p = &r;
    if (p->read(3) != 44 || r.read(1) != 42 || c.read(2) != 43) return 1;
    if (r.tag() != 1 || c.tag() != 2) return 2;
    return Reading{0}.tag() == 3 ? 0 : 3;
}
)");
        COMPILER_EXPECT_TRUE(compileHosted(R"(
struct View {
    void read(this View const&);
    void read() &;
    void read() volatile &;
    void read() const &&;
};
int main() { return 0; }
)")
                .success);
        COMPILER_EXPECT_TRUE(object.success);
        COMPILER_EXPECT_EQ(runElf(object.elfBytes, "object_parameter"), 0);
        // [temp.func.order] A viable constrained member can outrank an unconstrained member.
        const auto ranked = compileHosted(R"(
template<class T> concept Small = sizeof(T) == 4;
struct Access {
    int pick(this Access&, Small auto) { return 4; }
    static int pick(auto) { return 7; }
    int select(this Access&&, Small auto) { return 5; }
    int select(auto) { return 9; }
};
int main() {
    Access a;
    if (a.pick(1) != 4 || a.pick(1L) != 7) return 1;
    if (a.select(1) != 9) return 2;
    return static_cast<Access&&>(a).select(1) == 5 ? 0 : 3;
}
)");
        COMPILER_EXPECT_TRUE(ranked.success);
        COMPILER_EXPECT_EQ(runElf(ranked.elfBytes, "object_constraints"), 0);

        // [class.copy.assign] Keep the receiver distinct from the source.
        const auto assignment = compileHosted(R"(
struct Slot {
    int n;
    Slot& operator=(const Slot& src) { n = src.n + 1; return *this; }
    Slot& operator=(Slot&& src) { n = src.n + 2; src.n = 0; return *this; }
};
struct Record {
    Slot slot;
    Record& operator=(this Record&, const Record&) = default;
    Record& operator=(this Record&, Record&&) = default;
};
int main() {
    Record a{{1}}, b{{7}};
    a = b;
    if (a.slot.n != 8 || b.slot.n != 7) return 1;
    a = static_cast<Record&&>(b);
    if (a.slot.n != 9 || b.slot.n != 0) return 2;
    return 0;
}
)");
        COMPILER_EXPECT_TRUE(assignment.success);
        COMPILER_EXPECT_EQ(runElf(assignment.elfBytes, "object_assignment"), 0);
        for (const char* invalid : {
                 "struct A { int f(this A) const; };",
                 "struct A { int f(this A&) &; };",
                 "struct A { int f(this A); static int f(); };",
                 "struct A { int f(); int f(this A&&); };",
                 "struct A { static int f(this A); };",
                 "struct A { void* operator new(this unsigned long); };",
                 "struct A { void f(this int) {} }; void test(A a) { a.f(); }",
                 "struct A { virtual int f(this A); };",
                 "struct A { int f(this A = {}); };",
                 "struct A { int x; int f(this A) { return this->x; } };",
                 "int f(this int n) { return n; }",
                 "void f() { auto bad = [](this auto) mutable {}; }",
             }) {
            COMPILER_EXPECT_TRUE(!compileHosted(std::string(invalid) + " int main() { return 0; }").success);
        }
    }

    // 7. [REQ-CPP23-11-02] deducing this, defaulted <=>/==, out-of-line statics,
    //    virtual base diamond, friend templates, and constrained special-member triviality.
    {
        // 7a. Explicit object member function (deducing this) with mutable and const receivers.
        const auto dtRes = compileHosted(R"(
struct Box {
    int v;
    template <typename Self>
    auto& get(this Self& self) { return self.v; }
};
int main() {
    Box b { 5 };
    b.get() = 7;
    const Box& cb = b;
    return cb.get();
}
)");
        COMPILER_EXPECT_TRUE(dtRes.success);
        COMPILER_EXPECT_EQ(runElf(dtRes.elfBytes, "deducing_this"), 7);

        // 7b. Defaulted operator<=> implicitly declares defaulted operator== and !=.
        const auto cmpRes = compileHosted(R"(
struct Point {
    int x;
    int y;
    auto operator<=>(const Point&) const = default;
};
int main() {
    Point a { 1, 2 };
    Point b { 1, 2 };
    Point c { 1, 3 };
    int r = 0;
    if (a == b) r += 1;
    if (a != c) r += 2;
    if (a < c) r += 4;
    if (c > a) r += 8;
    if (a <= b) r += 16;
    if (c >= b) r += 32;
    return r;
}
)");
        COMPILER_EXPECT_TRUE(cmpRes.success);
        COMPILER_EXPECT_EQ(runElf(cmpRes.elfBytes, "defaulted_spaceship"), 63);

        // 7c. Out-of-line static data member definition and unqualified access inside member method.
        const auto smRes = compileHosted(R"(
struct Outer {
    static int counter;
    static int bump(int d) {
        counter += d;
        return counter;
    }
};
int Outer::counter = 10;
int main() {
    Outer::counter += 5;
    return Outer::bump(7);
}
)");
        COMPILER_EXPECT_TRUE(smRes.success);
        COMPILER_EXPECT_EQ(runElf(smRes.elfBytes, "out_of_line_static"), 22);

        // 7d. Virtual base diamond with user-defined base/middle ctors and shared Base subobject.
        const auto diamRes = compileHosted(R"(
struct Base {
    int id;
    Base(int v) : id(v) {}
    Base() : id(1) {}
};
struct Left : virtual Base {
    int l;
    Left() : Base(2), l(10) {}
};
struct Right : virtual Base {
    int r;
    Right() : Base(3), r(20) {}
};
struct Diamond : Left, Right {
    Diamond() : Base(99), Left(), Right() {}
};
int main() {
    Diamond d;
    Base* bl = static_cast<Left*>(&d);
    Base* br = static_cast<Right*>(&d);
    if (bl != br) return 1;
    if (d.id != 99 || d.l != 10 || d.r != 20) return 2;
    return d.id + d.l + d.r;
}
)");
        COMPILER_EXPECT_TRUE(diamRes.success);
        COMPILER_EXPECT_EQ(runElf(diamRes.elfBytes, "vbase_diamond_ctor"), 129);

        // 7e. Friend function template accessing private member of class template.
        const auto frRes = compileHosted(R"(
template <typename T>
class Secret {
    T v;
public:
    explicit Secret(T x) : v(x) {}
    template <typename U>
    friend U reveal(const Secret<U>& s);
};
template <typename U>
U reveal(const Secret<U>& s) {
    return s.v;
}
int main() {
    Secret<int> s(42);
    return reveal(s);
}
)");
        COMPILER_EXPECT_TRUE(frRes.success);
        COMPILER_EXPECT_EQ(runElf(frRes.elfBytes, "friend_fn_template"), 42);

        // 7f. Constrained special-member destructor triviality.
        const auto ctRes = compileHosted(R"(
#include <type_traits>
int g_dtor = 0;
struct NonTrivial {
    int x;
    ~NonTrivial() { g_dtor += 1; }
};
template <typename T>
struct Wrap {
    T v;
    ~Wrap() = default;
    ~Wrap() requires (!std::is_trivially_destructible_v<T>) {
        g_dtor += 10;
    }
};
static_assert(std::is_trivially_destructible_v<Wrap<int>>);
static_assert(!std::is_trivially_destructible_v<Wrap<NonTrivial>>);
int main() {
    {
        Wrap<int> wi;
        wi.v = 3;
    }
    if (g_dtor != 0) return 1;
    {
        Wrap<NonTrivial> wn;
        wn.v.x = 4;
    }
    return g_dtor;
}
)");
        COMPILER_EXPECT_TRUE(ctRes.success);
        COMPILER_EXPECT_EQ(runElf(ctRes.elfBytes, "constrained_dtor"), 11);
    }

    // 8. [REQ-CPP23-11-03] Placement new C++20 parenthesized aggregate init and implicit copy ctor.
    {
        const auto newAggRes = compileHosted(R"(
#include <new>
struct Pair {
    int a;
    int b;
};
int main() {
    alignas(Pair) char buf1[sizeof(Pair)];
    alignas(Pair) char buf2[sizeof(Pair)];
    Pair* p1 = new (buf1) Pair(10, 32);
    Pair* p2 = new (buf2) Pair(*p1);
    return p2->a + p2->b;
}
)");
        COMPILER_EXPECT_TRUE(newAggRes.success);
        COMPILER_EXPECT_EQ(runElf(newAggRes.elfBytes, "p13_new_agg_copy"), 42);
    }

    // 9. [REQ-CPP23-6-03, REQ-CPP23-11-03] Phase 13 Batch 2 class & access rules.
    {
        // 9a. Nested class inherits enclosing class friendship access (§11.8.8).
        const auto nestedFriendRes = compileHosted(R"(
class Outer {
public:
    class Iter {
        int val_;
        friend class Outer;
        int secret() const { return val_; }
    public:
        explicit Iter(int v) : val_(v) {}
    };
    class ConstIter {
        int v_;
    public:
        explicit ConstIter(const Iter& it) : v_(it.secret()) {}
        int get() const { return v_; }
    };
};
int main() {
    Outer::Iter it(19);
    Outer::ConstIter cit(it);
    return cit.get();
}
)");
        COMPILER_EXPECT_TRUE(nestedFriendRes.success);
        COMPILER_EXPECT_EQ(runElf(nestedFriendRes.elfBytes, "p13_nested_friend"), 19);

        // [class.friend], [expr.prim.lambda] Check access in a friend class specialisation.
        std::string closureSource = R"(
template<class T> struct Visitor;
class Secret {
    template<class T> friend struct Visitor;
    int value = 42;
};
template<> struct Visitor<int> {
    static int read(Secret& item) {
        auto get = [&]() { return item.value; };
        return get();
    }
};
int main() { Secret item; return Visitor<int>::read(item); }
)";
        const auto allowed        = compileHosted(closureSource);
        COMPILER_EXPECT_TRUE(allowed.success);
        const std::string grant = "template<class T> friend struct Visitor;";
        closureSource.erase(closureSource.find(grant), grant.size());
        COMPILER_EXPECT_TRUE(!compileHosted(closureSource).success);

        // 9b. Out-of-line defaulted destructor (§9.5.2).
        const auto oolDtorRes = compileHosted(R"(
struct NonTrivial {
    int x;
    ~NonTrivial();
};
NonTrivial::~NonTrivial() = default;
int main() {
    NonTrivial n { 7 };
    return n.x;
}
)");
        COMPILER_EXPECT_TRUE(oolDtorRes.success);
        COMPILER_EXPECT_EQ(runElf(oolDtorRes.elfBytes, "p13_ool_default_dtor"), 7);

        // 9c. Qualified member call p->Base::f() (§11.7.3).
        const auto qualCallRes = compileHosted(R"(
struct Base {
    virtual int f() { return 11; }
};
struct Derived : Base {
    int f() override { return 99; }
};
int callBase(Base* p) {
    return p->Base::f();
}
int main() {
    Derived d;
    return callBase(&d);
}
)");
        COMPILER_EXPECT_TRUE(qualCallRes.success);
        COMPILER_EXPECT_EQ(runElf(qualCallRes.elfBytes, "p13_qual_member_call"), 11);

        // 9d. Ambiguous diamond virtual final overrider rejection (§11.7.3/2).
        COMPILER_EXPECT_FALSE(compileHosted(R"(
struct V { virtual void f() {} };
struct L : virtual V { void f() override {} };
struct R : virtual V { void f() override {} };
struct D : L, R {};
int main() { D d; (void)d; return 0; }
)")
                .success);

        // 9e. Unnamed bit-field cv-qualifier rejection & excess aggregate init (§11.4.10).
        COMPILER_EXPECT_FALSE(
            compileHosted("struct B { const int : 0; };\nint main() { B b; (void)b; return 0; }\n").success);
        COMPILER_EXPECT_FALSE(
            compileHosted("struct A { private: int : 0; };\nA a = { 1 };\nint main() { return 0; }\n").success);
    }

    return 0;
}
