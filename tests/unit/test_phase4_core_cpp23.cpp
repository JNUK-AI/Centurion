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
    const std::filesystem::path tmpExe = std::filesystem::temp_directory_path()
        / ("cc23_phase4_core_" + tag + "_" + std::to_string(getpid()));
    if (!compiler::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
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
    auto compileHosted = [&](const std::string& src, compiler::CompileOptions* outOpts = nullptr) {
        compiler::CompileOptions opts;
        opts.mode = compiler::TargetMode::HostedUserspace;
        opts.targetTriple = "x86_64-unknown-linux-gnu";
        opts.outputKind = compiler::ELFOutputKind::StaticExecutable;
        opts.optLevel = compiler::OptLevel::O2;
        opts.includeDirs.push_back(stdlibDir);
        if (outOpts != nullptr) {
            opts = *outOpts;
        }
        return compiler::CompilerDriver::compileSource(src, opts);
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
        const auto res = compileHosted(src);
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
        const auto res = compileHosted(src);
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
        const auto res = compileHosted(src);
        COMPILER_EXPECT_TRUE(res.success);
        // 107 + 31 + 18 + 32 + 4 + 18 = 210
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "pillar4_ov_lambda"), 210);
    }

    // 5. Pillar 4 Negative: ambiguous overload detection.
    {
        const auto amb = compileHosted(
            "int f(long a) { return static_cast<int>(a); }\n"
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
        const auto res = compileHosted(src);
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
        const auto res = compileHosted(src);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "variadic_pack_e2e"), 51);
    }

    // 9. [REQ-CPP23-7.2-01] Value categories, guaranteed copy elision, static/generic lambdas,
    // over-aligned new/delete, destroying delete, pointer-to-member-fn, conditional throw/lvalue,
    // and requires-expressions.
    {
        auto compileWithStdlib = [&](const std::string& src) {
            compiler::CompileOptions opts;
            opts.mode = compiler::TargetMode::HostedUserspace;
            opts.targetTriple = "x86_64-unknown-linux-gnu";
            opts.outputKind = compiler::ELFOutputKind::StaticExecutable;
#ifdef COMPILER_TEST_STDLIB_DIR
            opts.includeDirs.push_back(COMPILER_TEST_STDLIB_DIR);
#endif
            return compiler::CompilerDriver::compileSource(src, opts);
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
        const auto vcRes = compileWithStdlib(vcSrc);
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
        const auto lamRes = compileWithStdlib(lamSrc);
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
        const auto alRes = compileWithStdlib(alignedSrc);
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
        const auto pmfRes = compileWithStdlib(pmfTernSrc);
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
        const auto reqRes = compileWithStdlib(reqSrc);
        COMPILER_EXPECT_TRUE(reqRes.success);
        COMPILER_EXPECT_EQ(runElf(reqRes.elfBytes, "requires_expr"), 0);
    }

    return 0;
}
