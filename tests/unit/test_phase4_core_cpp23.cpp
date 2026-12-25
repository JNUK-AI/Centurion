/**
 * @file test_phase4_core_cpp23.cpp
 * @brief Phase 4 end-to-end tests for control flow, RAII, overloading, lambdas, and macros.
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
 * @brief Locate the repository stdlib directory relative to this source file.
 * @return Absolute path string to stdlib/.
 */
std::string findStdlibPath()
{
    const std::filesystem::path thisFile(__FILE__);
    return (thisFile.parent_path().parent_path().parent_path() / "stdlib").string();
}

/**
 * @brief Execute a compiled ELF64 binary and return its exit status code.
 * @param elfBytes Executable ELF64 binary bytes.
 * @param tag Unique temporary file suffix.
 * @return Child exit status code, or -1 on execution error.
 */
int runElf(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_phase4_core_" + tag + "_" + std::to_string(getpid()));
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

} // namespace

int main()
{
    const std::string stdlibDir = findStdlibPath();
    auto compileHosted          = [&](const std::string& src, compiler::driver::CompileOptions* outOpts = nullptr) {
        compiler::driver::CompileOptions opts;
        opts.mode         = compiler::target::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
        opts.optLevel     = compiler::target::OptLevel::O2;
        opts.includeDirs.push_back(stdlibDir);
        if (outOpts != nullptr) {
            opts = *outOpts;
        }
        return compiler::driver::CompilerDriver::compileSource(src, opts);
    };

    // 1. Pillar 2: switch/case/default (fallthrough), do-while, goto/labels, range-for.
    {
        const std::string src = R"(
#include <array>

int test_switch(int v) {
    int acc = 0;
    switch (v) {
    case 1:
        acc += 10;
    case 2:
        acc += 20;
        break;
    case 3:
        acc += 5;
        break;
    default:
        acc += 99;
        break;
    }
    return acc;
}

int main() {
    int a = test_switch(1); // 30 via fallthrough
    int b = test_switch(2); // 20
    int c = test_switch(7); // 99

    int d = 0;
    int iter = 0;
    do {
        ++iter;
        d += iter;
    } while (iter < 0); // executes once -> d == 1

    int g = 0;
    goto skip_mid;
    g = 500;
skip_mid:
    g += 7;

    int raw[4] = { 1, 2, 3, 4 };
    int sum = 0;
    for (int x : raw) {
        sum += x;
    }

    std::array<int, 3> arr;
    arr[0] = 2;
    arr[1] = 4;
    arr[2] = 6;
    for (auto& elem : arr) {
        elem += 1;
    }
    int asum = 0;
    for (auto v : arr) {
        asum += v;
    }
    // 30 + 20 + 99 + 1 + 7 + 10 + 15 = 182
    return a + b + c + d + g + sum + asum;
}
)";
        const auto res        = compileHosted(src);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "pillar2_cf"), 182);
    }

    // 2. Pillar 2 Negative: duplicate case and undeclared goto label.
    {
        const auto dupCase = compileHosted("int main() { switch (1) { case 1: break; case 1: break; } return 0; }\n");
        COMPILER_EXPECT_FALSE(dupCase.success);
        const auto badGoto = compileHosted("int main() { goto missing; return 0; }\n");
        COMPILER_EXPECT_FALSE(badGoto.success);
    }

    // 3. Pillar 3: deterministic RAII reverse destruction across scopes/return/break/throw and new/delete.
    {
        const std::string src = R"(
int g_log = 0;

struct ScopeGuard {
    int tag;
    ScopeGuard() : tag(0) {}
    ScopeGuard(int t) : tag(t) {}
    ~ScopeGuard() {
        g_log = g_log * 10 + tag;
    }
};

struct BaseItem {
    int b;
    BaseItem() : b(1) {}
    ~BaseItem() { g_log = g_log * 10 + 9; }
};

struct DerivedItem : BaseItem {
    ScopeGuard inner;
    DerivedItem() : inner(8) {}
    ~DerivedItem() { g_log = g_log * 10 + 7; }
};

int helper_ret() {
    ScopeGuard first(1);
    {
        ScopeGuard second(2);
    }
    ScopeGuard third(3);
    return 4;
}

int main() {
    int r = helper_ret(); // log: 2 (inner exit), then 3, 1 (reverse on return) -> 231
    if (g_log != 231) {
        return 1;
    }

    g_log = 0;
    for (int i = 0; i < 3; ++i) {
        ScopeGuard loopG(i + 4);
        if (i == 1) {
            break; // destroys loopG(5) cleanly before exit
        }
    }
    if (g_log != 45) {
        return 2;
    }

    g_log = 0;
    DerivedItem* dp = new DerivedItem();
    delete dp; // Derived(~7), member inner(~8), Base(~9) -> 789
    if (g_log != 789) {
        return 3;
    }

    g_log = 0;
    ScopeGuard* arr = new ScopeGuard[2];
    arr[0].tag = 5;
    arr[1].tag = 6;
    delete[] arr;
    if (g_log != 65) {
        return 4;
    }

    int* num = new int(33);
    int v = *num;
    delete num;
    return r + v; // 4 + 33 = 37
}
)";
        const auto res        = compileHosted(src);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "pillar3_raii_new"), 37);
    }

    // 4. Pillar 4: function overloading, operator overloading, and lambdas.
    {
        const std::string src = R"(
int pick(int a) { return a + 10; }
int pick(double a) { return static_cast<int>(a) + 30; }

struct Vec2 {
    int x;
    int y;
    Vec2(int vx, int vy) : x(vx), y(vy) {}

    Vec2 operator+(const Vec2& o) const {
        return Vec2(x + o.x, y + o.y);
    }
    Vec2 operator-() const {
        return Vec2(-x, -y);
    }
    Vec2& operator+=(const Vec2& o) {
        x += o.x;
        y += o.y;
        return *this;
    }
    Vec2& operator++() {
        ++x;
        ++y;
        return *this;
    }
    Vec2 operator++(int) {
        Vec2 old(x, y);
        ++x;
        ++y;
        return old;
    }
    int operator[](int idx) const {
        return idx == 0 ? x : y;
    }
    int operator()(int scale) const {
        return (x + y) * scale;
    }
};

Vec2 operator*(const Vec2& v, int k) {
    return Vec2(v.x * k, v.y * k);
}

bool operator==(const Vec2& a, const Vec2& b) {
    return a.x == b.x && a.y == b.y;
}

struct VecPtr {
    Vec2* ptr;
    VecPtr(Vec2* p) : ptr(p) {}
    Vec2* operator->() const { return ptr; }
};

template <typename Fn>
int apply(Fn fn, int arg) {
    return fn(arg);
}

int main() {
    int ov1 = pick('a'); // char promotes to int (rank 1 < rank 2) -> 97 + 10 = 107
    int ov2 = pick(1.5f); // float promotes to double -> 1 + 30 = 31

    Vec2 a(2, 3);
    Vec2 b(4, 5);
    Vec2 c = a + b; // (6, 8)
    c += Vec2(1, 1); // (7, 9)
    Vec2 d = -a; // (-2, -3)
    Vec2 pre = ++a; // a=(3,4), pre=(3,4)
    Vec2 old = a++; // old=(3,4), a=(4,5)
    Vec2 scaled = a * 2; // (8, 10)
    VecPtr vp(&scaled);
    int checkArrow = vp->x + vp->y; // 18
    bool same = (pre == old); // true
    int opParen = c(2); // (7 + 9) * 2 = 32
    int opSub = c[0] + d[1]; // 7 + (-3) = 4

    int base = 10;
    int mutCount = 3;
    auto stateless = [](int k) { return k * 2; };
    auto capVal = [base](int k) { return base + k; };
    auto capMut = [mutCount](int k) mutable -> double {
        mutCount += k;
        return static_cast<double>(mutCount);
    };
    auto capRef = [&](int k) {
        base += k;
        return base + mutCount;
    };

    int l1 = stateless(3); // 6
    int l2 = apply([base](int k) { return base + k; }, 5); // 15
    int l3 = static_cast<int>(capMut(4)); // 7
    int l4 = capRef(5); // base=15, 15 + 3 = 18
    int l5 = capVal(2); // original copied base=10 -> 12

    if (!same || l1 != 6 || l2 != 15 || l3 != 7 || l4 != 18 || l5 != 12) {
        return 1;
    }
    return (ov1 + ov2 + checkArrow + opParen + opSub + l4) & 0xFF;
}
)";
        const auto res        = compileHosted(src);
        COMPILER_EXPECT_TRUE(res.success);
        // 107 + 31 + 18 + 32 + 4 + 18 = 210
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "pillar4_ov_lambda"), 210);
    }

    // 5. Pillar 4 Negative: ambiguous overload detection.
    {
        const auto amb = compileHosted("int f(long a) { return static_cast<int>(a); }\n"
                                       "int f(double a) { return static_cast<int>(a); }\n"
                                       "int main() { return f(5); }\n");
        COMPILER_EXPECT_FALSE(amb.success);
    }

    // 6. Pillar 5: function-like macros (#, ##, __VA_ARGS__, #undef, #error) and recursive #if.
    {
        const std::string src = R"(
#define SQUARE(x) ((x) * (x))
#define MAKE_VAR(prefix, num) int prefix##num = (num) * 10
#define STR(x) #x
#define ADD_FIRST(a, ...) (a)
#define RECUR(x) RECUR(x)

#define VER 3
#if (defined(VER) && ((VER * 2 + 1) == 7)) || (1 << 3 == 9)
int ok_if = 11;
#else
#error should_not_trigger
#endif

#define TEMP_VAL 100
#undef TEMP_VAL
#ifdef TEMP_VAL
int bad_undef = 1;
#else
int ok_undef = 5;
#endif

int main() {
    MAKE_VAR(slot_, 2);
    const char* s = STR(hello world);
    int r1 = SQUARE(3 + 1); // 16
    int r2 = ADD_FIRST(7, 8, 9);
    int RECUR = 4;
    if (s[0] != 'h') {
        return 1;
    }
    return ok_if + ok_undef + slot_2 + r1 + r2 + RECUR; // 11 + 5 + 20 + 16 + 7 + 4 = 63
}
)";
        const auto res        = compileHosted(src);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "pillar5_pp"), 63);
    }

    // 7. Pillar 5 Negative: active #error directive fails compilation cleanly.
    {
        const auto errRes = compileHosted("#if 1\n#error custom_pp_failure\n#endif\nint main() { return 0; }\n");
        COMPILER_EXPECT_FALSE(errRes.success);
    }

    // 8. Variadic templates E2E: sizeof...(Args), recursive sum, and pack expansion forwarding.
    {
        const std::string src = R"(
template <typename... Args>
int count_args(Args&&... args) {
    return static_cast<int>(sizeof...(Args));
}

int sum() { return 0; }

template <typename T, typename... Rest>
int sum(T first, Rest... rest) {
    return first + sum(rest...);
}

int add3(int a, int b, int c) {
    return a + b + c;
}

template <typename... Args>
int forward_add(Args... args) {
    return add3((args + 1)...);
}

int main() {
    if (count_args() != 0 || count_args(1, 2, 3) != 3) {
        return 1;
    }
    int s = sum(10, 20, 12); // 42
    int f = forward_add(1, 2, 3); // (1+1)+(2+1)+(3+1) = 9
    return s + f; // 51
}
)";
        const auto res        = compileHosted(src);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "variadic_pack_e2e"), 51);
    }

    // 9. [REQ-CPP23-7.2-01] Value categories, guaranteed copy elision, static/generic lambdas,
    // over-aligned new/delete, destroying delete, pointer-to-member-fn, conditional throw/lvalue,
    // and requires-expressions.
    {
        auto compileWithStdlib = [&](const std::string& src) {
            compiler::driver::CompileOptions opts;
            opts.mode         = compiler::target::TargetMode::HostedUserspace;
            opts.targetTriple = "x86_64-unknown-linux-gnu";
            opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
#ifdef COMPILER_TEST_STDLIB_DIR
            opts.includeDirs.push_back(COMPILER_TEST_STDLIB_DIR);
#endif
            return compiler::driver::CompilerDriver::compileSource(src, opts);
        };

        // 9a. Value categories (lvalue, const&, xvalue, prvalue) & guaranteed copy elision.
        const std::string vcSrc = R"(
int pick(int&) { return 1; }
int pick(const int&) { return 2; }
int pick(int&&) { return 3; }
int make_prval() { return 5; }
int&& make_xval(int& x) { return static_cast<int&&>(x); }
struct NonMovable {
    int v;
    NonMovable(int x) : v(x) {}
    NonMovable(const NonMovable&) = delete;
    NonMovable(NonMovable&&) = delete;
};
NonMovable make_nm(int x) { return NonMovable(x); }
int main() {
    int a = 10;
    const int ca = 20;
    if (pick(a) != 1 || pick(ca) != 2 || pick(make_prval()) != 3 || pick(make_xval(a)) != 3) {
        return 1;
    }
    NonMovable nm = make_nm(42);
    return (nm.v == 42) ? 0 : 2;
}
)";
        const auto vcRes        = compileWithStdlib(vcSrc);
        COMPILER_EXPECT_TRUE(vcRes.success);
        COMPILER_EXPECT_EQ(runElf(vcRes.elfBytes, "value_cat_elision"), 0);

        // 9b. static operator() on struct & lambda, generic & templated lambdas.
        const std::string lamSrc = R"(
struct Adder {
    static int operator()(int a, int b) { return a + b; }
};
int main() {
    Adder add;
    auto staticLam = [](int x, int y) static { return x * y; };
    int (*fp)(int, int) = &Adder::operator();
    if (add(3, 4) != 7 || fp(5, 6) != 11 || staticLam(2, 9) != 18) {
        return 1;
    }
    auto gen = [](auto x, auto y) { return x + y; };
    auto templ = []<typename T>(T a, T b) { return a * b; };
    if (gen(3, 4) != 7 || templ(5, 6) != 30) {
        return 2;
    }
    return 0;
}
)";
        const auto lamRes        = compileWithStdlib(lamSrc);
        COMPILER_EXPECT_TRUE(lamRes.success);
        COMPILER_EXPECT_EQ(runElf(lamRes.elfBytes, "static_generic_lambda"), 0);

        // 9c. Over-aligned new/delete and destroying operator delete.
        const std::string alignedSrc = R"(
#include <new>
int destroyed_tag = 0;
struct alignas(64) Aligned64 {
    int x;
    Aligned64(int v) : x(v) {}
};
struct Dyn {
    int tag;
    Dyn(int t) : tag(t) {}
    void operator delete(Dyn* p, std::destroying_delete_t) {
        destroyed_tag = p->tag;
        ::operator delete(static_cast<void*>(p));
    }
};
int main() {
    Aligned64* p = new Aligned64(19);
    unsigned long addr = reinterpret_cast<unsigned long>(p);
    int val = p->x;
    delete p;
    if (val != 19 || (addr % 64UL) != 0UL) {
        return 1;
    }
    Dyn* d = new Dyn(77);
    delete d;
    return (destroyed_tag == 77) ? 0 : 2;
}
)";
        const auto alRes             = compileWithStdlib(alignedSrc);
        COMPILER_EXPECT_TRUE(alRes.success);
        COMPILER_EXPECT_EQ(runElf(alRes.elfBytes, "aligned_destroying_new"), 0);

        // 9d. Pointer-to-member-function and conditional throw/lvalue/void.
        const std::string pmfTernSrc = R"(
struct Calc {
    int base;
    int add(int x) const { return base + x; }
    int mul(int x) const { return base * x; }
};
int main() {
    Calc c{10};
    int (Calc::*fn)(int) const = &Calc::add;
    int r1 = (c.*fn)(5);
    fn = &Calc::mul;
    Calc* cp = &c;
    int r2 = (cp->*fn)(3);
    if (r1 != 15 || r2 != 30) {
        return 1;
    }
    int a = 1;
    int b = 2;
    bool cond = true;
    (cond ? a : b) = 99;
    int x = cond ? 10 : throw 1;
    cond ? (void)(b = 5) : (void)(b = 6);
    return (a == 99 && b == 5 && x == 10) ? 0 : 2;
}
)";
        const auto pmfRes            = compileWithStdlib(pmfTernSrc);
        COMPILER_EXPECT_TRUE(pmfRes.success);
        COMPILER_EXPECT_EQ(runElf(pmfRes.elfBytes, "pmf_ternary"), 0);

        // 9e. Requires-expression (type, compound noexcept->concept, nested requires).
        const std::string reqSrc = R"(
template <typename T>
concept SameAsT = true;
template <typename T>
concept HasValueAndAdd = requires(T a, T b) {
    typename T::value_type;
    { a + b } noexcept -> SameAsT;
    requires sizeof(T) >= 4;
};
struct Num {
    using value_type = int;
    int v;
    Num operator+(Num o) const noexcept { return {v + o.v}; }
};
static_assert(HasValueAndAdd<Num>);
static_assert(!HasValueAndAdd<int>);
int main() { return 0; }
)";
        const auto reqRes        = compileWithStdlib(reqSrc);
        COMPILER_EXPECT_TRUE(reqRes.success);
        COMPILER_EXPECT_EQ(runElf(reqRes.elfBytes, "requires_expr"), 0);

        // 9f. Reference member fields via aggregate brace-init and chaining.
        const std::string refMemberSrc = R"(
struct Inner {
    int x;
    int add(int d) { x += d; return x; }
};
struct RefCtx {
    const Inner& cInner;
    Inner& inner;
    int& intRef;
    unsigned char& byteRef;
    int*& ptrRef;
};
struct Mid {
    const Inner& leaf;
};
struct Outer {
    const Mid& mid;
};
static int readInner(const Inner& in) { return in.x; }
int main() {
    Inner orig{10};
    int val = 3;
    unsigned char byte = 7;
    int* ptr = &val;
    RefCtx ctx{orig, orig, val, byte, ptr};
    if (readInner(ctx.cInner) != 10 || ctx.cInner.x != 10) {
        return 1;
    }
    if (ctx.inner.add(5) != 15 || orig.x != 15 || &ctx.inner != &orig) {
        return 2;
    }
    ctx.intRef = 21;
    ctx.byteRef = 9;
    if (val != 21 || byte != 9 || *ctx.ptrRef != 21) {
        return 3;
    }
    Mid m{orig};
    Outer o{m};
    return (o.mid.leaf.x == 15) ? 0 : 4;
}
)";
        const auto refMemRes           = compileWithStdlib(refMemberSrc);
        COMPILER_EXPECT_TRUE(refMemRes.success);
        COMPILER_EXPECT_EQ(runElf(refMemRes.elfBytes, "ref_member_fields"), 0);

        // 9g. Built-in array subscripting on element types that define operator[].
        const std::string arrSubscriptSrc = R"(
#include <array>
#include <string_view>
int main() {
    static constexpr std::array<std::string_view, 3> kNames = { { "if", "else", "endif" } };
    int count = 0;
    size_t total = 0;
    for (std::string_view name : kNames) {
        ++count;
        total += name.size();
    }
    if (count != 3 || total != 11u) {
        return 1;
    }
    if (kNames[0] != "if" || kNames[2] != "endif") {
        return 2;
    }
    std::string_view raw[2] = { "ab", "cde" };
    return (raw[0].size() == 2u && raw[1].size() == 3u && raw[1][1] == 'd') ? 0 : 3;
}
)";
        const auto arrSubRes              = compileWithStdlib(arrSubscriptSrc);
        COMPILER_EXPECT_TRUE(arrSubRes.success);
        COMPILER_EXPECT_EQ(runElf(arrSubRes.elfBytes, "array_subscript_elem_op"), 0);

        // 9h. Explicit by-reference lambda capture [&var] for generic and non-generic lambdas.
        const std::string lamRefSrc = R"(
#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>
static bool checkGeneric(const std::vector<std::unordered_map<std::string, int>>& v, const std::string& name) {
    return std::any_of(v.rbegin(), v.rend(), [&name](const auto& m) { return m.contains(name); });
}
static bool checkTyped(const std::vector<std::unordered_map<std::string, int>>& v, const std::string& name) {
    return std::any_of(
        v.rbegin(), v.rend(), [&name](const std::unordered_map<std::string, int>& m) { return m.contains(name); });
}
int main() {
    std::vector<std::unordered_map<std::string, int>> v(1);
    v[0]["hello"] = 42;
    if (!checkGeneric(v, "hello") || checkGeneric(v, "missing")) {
        return 1;
    }
    if (!checkTyped(v, "hello") || checkTyped(v, "missing")) {
        return 2;
    }
    int count = 0;
    auto inc = [&count](int d) { count += d; };
    inc(3);
    inc(4);
    return (count == 7) ? 0 : 3;
}
)";
        const auto lamRefRes        = compileWithStdlib(lamRefSrc);
        COMPILER_EXPECT_TRUE(lamRefRes.success);
        COMPILER_EXPECT_EQ(runElf(lamRefRes.elfBytes, "lambda_explicit_by_ref"), 0);

        // 9i. Implicit copy/move of polymorphic derived structs preserves derived vptr and own fields.
        const std::string polyCopySrc = R"(
#include <cstdint>
#include <memory>
#include <string>
struct Base {
    int line { 0 };
    virtual ~Base() = default;
    Base() = default;
    Base(const Base&) = default;
    Base(Base&&) = default;
};
struct Mid : Base {
    std::string tag;
};
struct Leaf : Mid {
    int64_t val { 0 };
};
int main() {
    Leaf orig;
    orig.line = 7;
    orig.tag = "hello_polymorphic_world";
    orig.val = 42;
    std::unique_ptr<Base> cloned = std::make_unique<Leaf>(orig);
    const auto* leaf = dynamic_cast<const Leaf*>(cloned.get());
    if (leaf == nullptr) {
        return 1;
    }
    if (leaf->line != 7 || leaf->val != 42) {
        return 2;
    }
    if (leaf->tag != "hello_polymorphic_world" || orig.tag != "hello_polymorphic_world") {
        return 3;
    }
    return 0;
}
)";
        const auto polyCopyRes        = compileWithStdlib(polyCopySrc);
        COMPILER_EXPECT_TRUE(polyCopyRes.success);
        COMPILER_EXPECT_EQ(runElf(polyCopyRes.elfBytes, "polymorphic_derived_copy_move"), 0);

        // 9j. Brace elision for nested std::array fields in global and local aggregate initializers.
        const std::string arrayBraceSrc = R"(
#include <array>
#include <cstdint>
struct FixedRow {
    int id;
    uint8_t len;
    std::array<uint8_t, 9> bytes;
};
static const std::array<FixedRow, 3> kRows = { {
    { 1, 1u, { 0xC3u } },
    { 2, 2u, { 0x48u, 0x99u } },
    { 3, 3u, { 0x0Fu, 0xAEu, 0xF0u } },
} };
static const std::array<uint8_t, 4> kFlat = { { 0x11u, 0x22u, 0x33u, 0x44u } };
int main() {
    if (kRows[0].id != 1 || kRows[0].len != 1u || kRows[0].bytes[0] != 0xC3u || kRows[0].bytes[1] != 0u) {
        return 1;
    }
    if (kRows[1].id != 2 || kRows[1].len != 2u || kRows[1].bytes[0] != 0x48u || kRows[1].bytes[1] != 0x99u
        || kRows[1].bytes[2] != 0u) {
        return 2;
    }
    if (kRows[2].id != 3 || kRows[2].len != 3u || kRows[2].bytes[0] != 0x0Fu || kRows[2].bytes[1] != 0xAEu
        || kRows[2].bytes[2] != 0xF0u || kRows[2].bytes[3] != 0u) {
        return 3;
    }
    if (kFlat[0] != 0x11u || kFlat[1] != 0x22u || kFlat[2] != 0x33u || kFlat[3] != 0x44u) {
        return 4;
    }
    FixedRow local { 4, 2u, { 0x66u, 0x90u } };
    if (local.id != 4 || local.len != 2u || local.bytes[0] != 0x66u || local.bytes[1] != 0x90u
        || local.bytes[2] != 0u) {
        return 5;
    }
    return 0;
}
)";
        const auto arrayBraceRes        = compileWithStdlib(arrayBraceSrc);
        COMPILER_EXPECT_TRUE(arrayBraceRes.success);
        COMPILER_EXPECT_EQ(runElf(arrayBraceRes.elfBytes, "nested_std_array_brace_elision"), 0);

        // 9k. Template specializations over TU-local lambdas must have internal linkage across TUs.
        const std::string tu1Src = R"(
template <typename Fn> int apply_tu(Fn&& f, int x) { return f(x); }
int from_tu1(int v) { return apply_tu([&](int x) { return x + 10; }, v); }
)";
        const std::string tu2Src = R"(
template <typename Fn> int apply_tu(Fn&& f, int x) { return f(x); }
int from_tu1(int v);
int from_tu2(int v) { return apply_tu([&](int x) { return x * 3; }, v); }
int main() { return (from_tu1(4) == 14 && from_tu2(4) == 12) ? 0 : 1; }
)";
        compiler::driver::CompileOptions objOpts;
        objOpts.mode         = compiler::target::TargetMode::HostedUserspace;
        objOpts.targetTriple = "x86_64-unknown-linux-gnu";
        objOpts.outputKind   = compiler::x64::ELFOutputKind::RelocatableObject;
        objOpts.optLevel     = compiler::target::OptLevel::O2;
        objOpts.includeDirs.push_back(stdlibDir);
        const auto tu1Res = compiler::driver::CompilerDriver::compileSource(tu1Src, objOpts);
        const auto tu2Res = compiler::driver::CompilerDriver::compileSource(tu2Src, objOpts);
        COMPILER_EXPECT_TRUE(tu1Res.success);
        COMPILER_EXPECT_TRUE(tu2Res.success);
        const std::string pidTag        = std::to_string(getpid());
        const std::filesystem::path o1  = std::filesystem::temp_directory_path() / ("ccc_9k_tu1_" + pidTag + ".o");
        const std::filesystem::path o2  = std::filesystem::temp_directory_path() / ("ccc_9k_tu2_" + pidTag + ".o");
        const std::filesystem::path exe = std::filesystem::temp_directory_path() / ("ccc_9k_exe_" + pidTag);
        COMPILER_EXPECT_TRUE(compiler::x64::ELF64Writer::writeToFile(o1.string(), tu1Res.elfBytes, false));
        COMPILER_EXPECT_TRUE(compiler::x64::ELF64Writer::writeToFile(o2.string(), tu2Res.elfBytes, false));
        const std::string linkCmd = "cc " + o1.string() + " " + o2.string() + " -o " + exe.string();
        COMPILER_EXPECT_EQ(::system(linkCmd.c_str()), 0);
        const int runStatus = ::system(exe.string().c_str());
        std::error_code rmEc;
        std::filesystem::remove(o1, rmEc);
        std::filesystem::remove(o2, rmEc);
        std::filesystem::remove(exe, rmEc);
        COMPILER_EXPECT_TRUE(runStatus != -1 && WIFEXITED(runStatus));
        COMPILER_EXPECT_EQ(WEXITSTATUS(runStatus), 0);

        // 9l. User-declared destructors replace prematurely synthesized dtors on template structs with RAII members.
        const std::string guardDtorSrc = R"(
#include <string>
#include <vector>
struct Tag {};
template <typename T> struct Holder;
template <> struct Holder<Tag> {
    struct Guard {
        int& depth;
        std::vector<std::string> saved;
        explicit Guard(int& d, std::vector<std::string>& src)
            : depth(d)
            , saved(src)
        {
            ++depth;
        }
        ~Guard()
        {
            --depth;
        }
    };
};
template <typename T> struct OuterGuard {
    int& depth;
    std::vector<T> saved;
    explicit OuterGuard(int& d, const T& val)
        : depth(d)
    {
        saved.push_back(val);
        ++depth;
    }
    ~OuterGuard()
    {
        --depth;
    }
};
int main() {
    int depth = 0;
    std::vector<std::string> items;
    items.push_back("abc");
    for (int i = 0; i < 20; ++i) {
        Holder<Tag>::Guard g(depth, items);
        if (depth != 1 || g.saved.size() != 1u) {
            return 1;
        }
    }
    if (depth != 0) {
        return 2;
    }
    {
        OuterGuard<std::string> og(depth, "xyz");
        if (depth != 1 || og.saved.size() != 1u) {
            return 3;
        }
    }
    return (depth == 0) ? 0 : 4;
}
)";
        const auto guardDtorRes        = compileWithStdlib(guardDtorSrc);
        COMPILER_EXPECT_TRUE(guardDtorRes.success);
        COMPILER_EXPECT_EQ(runElf(guardDtorRes.elfBytes, "template_nested_guard_dtor_with_raii_member"), 0);

        // 9m. Pointer arithmetic scales by element size even for references to arrays and pointers.
        const std::string ptrRefArithSrc = R"(
#include <cstddef>
#include <cstdint>
#include <iterator>
static int check_ptr_ref(const uint8_t*& r) {
    if ((r + 5) - r != 5) {
        return 1;
    }
    return (*(r + 5) == 6u) ? 0 : 2;
}
int main() {
    const uint8_t b[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
    const ptrdiff_t d = std::end(b) - std::begin(b);
    if (d != 16) {
        return 10;
    }
    if (*(std::end(b) - 1) != 16u) {
        return 11;
    }
    const uint8_t* ptr = b;
    return check_ptr_ref(ptr);
}
)";
        const auto ptrRefArithRes        = compileWithStdlib(ptrRefArithSrc);
        COMPILER_EXPECT_TRUE(ptrRefArithRes.success);
        COMPILER_EXPECT_EQ(runElf(ptrRefArithRes.elfBytes, "array_and_ptr_ref_arithmetic"), 0);
    }

    return 0;
}
