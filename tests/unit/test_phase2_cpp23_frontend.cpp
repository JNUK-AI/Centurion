/**
 * @file test_phase2_cpp23_frontend.cpp
 * @brief Phase 2 front-end tests for C++23 concepts, two-phase lookup, deducing this, consteval, and ABI checks.
 */

#include "TestHarness.hpp"
#include "compiler/driver/CompilerDriver.hpp"

#include <filesystem>
#include <string>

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

} // namespace

int main()
{
    const std::string stdlibDir = findStdlibPath();

    // 1. Two-phase template name lookup catches non-dependent undeclared symbols before instantiation.
    {
        const std::string badTmpl = R"(
template <typename T>
T bad_fn(T v) {
    return v + undeclared_helper(1);
}
int main() { return 0; }
)";
        compiler::driver::CompileOptions opts;
        opts.mode       = compiler::target::TargetMode::HostedUserspace;
        opts.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        const auto res  = compiler::driver::CompilerDriver::compileSource(badTmpl, opts);
        COMPILER_EXPECT_FALSE(res.success);
        COMPILER_EXPECT_FALSE(res.diagnostics.empty());
        COMPILER_EXPECT_FALSE(res.diagnostics.empty());
        COMPILER_EXPECT_TRUE(res.diagnostics[0].id == compiler::diag::DiagnosticId::UndeclaredIdentifier);
    }

    // 2. Concepts, requires clauses/expressions, and subsumption ordering.
    {
        const std::string src = R"(
#include <concepts>

template <std::integral T>
int pick(T x) { return 10; }

template <std::signed_integral T>
int pick(T x) { return 20 + static_cast<int>(x); }

template <typename T>
requires requires(T a, T b) { a + b; }
T combine(T a, T b) { return a + b; }

int main() {
    int a = pick<int>(5);
    int b = pick<unsigned int>(5U);
    return a + b + combine<int>(2, 3);
}
)";
        compiler::driver::CompileOptions opts;
        opts.mode       = compiler::target::TargetMode::HostedUserspace;
        opts.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        opts.includeDirs.push_back(stdlibDir);
        const auto res = compiler::driver::CompilerDriver::compileSource(src, opts);
        COMPILER_EXPECT_TRUE(res.success);
    }

    // 3. ConstraintNotSatisfied and AmbiguousOverload diagnostics.
    {
        const std::string unsat = R"(
#include <concepts>
template <std::integral T>
int only_int(T x) { return 1; }
struct Box { int v; };
int main() {
    Box b;
    return only_int<Box>(b);
}
)";
        compiler::driver::CompileOptions opts;
        opts.mode       = compiler::target::TargetMode::HostedUserspace;
        opts.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        opts.includeDirs.push_back(stdlibDir);
        const auto res = compiler::driver::CompilerDriver::compileSource(unsat, opts);
        COMPILER_EXPECT_FALSE(res.success);
        COMPILER_EXPECT_FALSE(res.diagnostics.empty());
        COMPILER_EXPECT_TRUE(res.diagnostics[0].id == compiler::diag::DiagnosticId::ConstraintNotSatisfied);

        const std::string ambig = R"(
template <typename T> concept A = true;
template <typename T> concept B = true;
template <A T> int f(T x) { return 1; }
template <B T> int f(T x) { return 2; }
int main() { return f<int>(3); }
)";
        const auto resAmbig     = compiler::driver::CompilerDriver::compileSource(ambig, opts);
        COMPILER_EXPECT_FALSE(resAmbig.success);
        COMPILER_EXPECT_FALSE(resAmbig.diagnostics.empty());
        COMPILER_EXPECT_TRUE(resAmbig.diagnostics[0].id == compiler::diag::DiagnosticId::AmbiguousOverload);
    }

    // 4. Consteval immediate evaluation, if consteval, and ConstEvalRequired error.
    {
        const std::string goodCe = R"(
consteval int sum_to(int n) {
    int s = 0;
    for (int i = 1; i <= n; ++i) {
        s = s + i;
    }
    return s;
}
constexpr int dual_eval(int x) {
    if consteval {
        return x * 10 + sum_to(4);
    } else {
        return x + 1;
    }
}
static_assert(sum_to(5) == 15);
static_assert(dual_eval(2) == 30);
int main() {
    return sum_to(4) + dual_eval(2);
}
)";
        compiler::driver::CompileOptions opts;
        opts.mode          = compiler::target::TargetMode::HostedUserspace;
        opts.outputKind    = compiler::x64::ELFOutputKind::RelocatableObject;
        const auto resGood = compiler::driver::CompilerDriver::compileSource(goodCe, opts);
        COMPILER_EXPECT_TRUE(resGood.success);

        const std::string badCe = R"(
consteval int sq(int x) { return x * x; }
int main() {
    int runtimeVar = 4;
    return sq(runtimeVar);
}
)";
        const auto resBad       = compiler::driver::CompilerDriver::compileSource(badCe, opts);
        COMPILER_EXPECT_FALSE(resBad.success);
        COMPILER_EXPECT_FALSE(resBad.diagnostics.empty());
        COMPILER_EXPECT_TRUE(resBad.diagnostics[0].id == compiler::diag::DiagnosticId::ConstEvalRequired);
    }

    // 5. OverrideError, AbstractClassInstantiation, -fno-rtti, and -fno-exceptions gates.
    {
        const std::string badOverride = R"(
struct Base {
    virtual int val() const { return 1; }
};
struct Derived : public Base {
    int missing() const override { return 2; }
};
int main() { return 0; }
)";
        compiler::driver::CompileOptions opts;
        opts.mode       = compiler::target::TargetMode::HostedUserspace;
        opts.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
        const auto r1   = compiler::driver::CompilerDriver::compileSource(badOverride, opts);
        COMPILER_EXPECT_FALSE(r1.success);
        COMPILER_EXPECT_FALSE(r1.diagnostics.empty());
        COMPILER_EXPECT_TRUE(r1.diagnostics[0].id == compiler::diag::DiagnosticId::OverrideError);

        const std::string absInst = R"(
struct Shape {
    virtual int area() const = 0;
};
int main() {
    Shape s;
    return 0;
}
)";
        const auto r2             = compiler::driver::CompilerDriver::compileSource(absInst, opts);
        COMPILER_EXPECT_FALSE(r2.success);
        COMPILER_EXPECT_FALSE(r2.diagnostics.empty());
        COMPILER_EXPECT_TRUE(r2.diagnostics[0].id == compiler::diag::DiagnosticId::AbstractClassInstantiation);

        const std::string rttiCode                  = R"(
struct Poly { virtual int id() const { return 1; } };
int main() {
    Poly p;
    Poly* ptr = &p;
    return (dynamic_cast<Poly*>(ptr) != nullptr) ? 1 : 0;
}
)";
        compiler::driver::CompileOptions noRttiOpts = opts;
        noRttiOpts.noRtti                           = true;
        const auto r3 = compiler::driver::CompilerDriver::compileSource(rttiCode, noRttiOpts);
        COMPILER_EXPECT_FALSE(r3.success);
        COMPILER_EXPECT_FALSE(r3.diagnostics.empty());
        COMPILER_EXPECT_TRUE(r3.diagnostics[0].id == compiler::diag::DiagnosticId::RttiDisabled);

        const std::string ehCode                  = R"(
int main() {
    try { throw 7; } catch (int x) { return x; }
    return 0;
}
)";
        compiler::driver::CompileOptions noEhOpts = opts;
        noEhOpts.noExceptions                     = true;
        const auto r4                             = compiler::driver::CompilerDriver::compileSource(ehCode, noEhOpts);
        COMPILER_EXPECT_FALSE(r4.success);
        COMPILER_EXPECT_FALSE(r4.diagnostics.empty());
        COMPILER_EXPECT_TRUE(r4.diagnostics[0].id == compiler::diag::DiagnosticId::ExceptionsDisabled);
    }

    // 7. Conformance bottleneck regressions (requires-clause body, spec rebind, _GNU_SOURCE,
    //    enclosing NTTP lookup, array-to-pointer overload ranking, enclosing alias call, __inline).
    {
        compiler::driver::CompileOptions opts;
        opts.mode                                   = compiler::target::TargetMode::FreestandingKernel;
        opts.targetTriple                           = "x86_64-unknown-victorios";
        compiler::driver::CompileOptions hostedOpts = opts;
        hostedOpts.mode                             = compiler::target::TargetMode::HostedUserspace;
        hostedOpts.targetTriple                     = "x86_64-unknown-linux-gnu";

        const std::string reqBodySrc = R"(
namespace ns { template <class T> class forward_iterator {}; }
template <class It>
struct iter_wrap {
    constexpr iter_wrap operator++(int)
      requires ns::forward_iterator<It>
    {
        auto temp = *this;
        return temp;
    }
};
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(reqBodySrc, opts).success);

        const std::string specRebindSrc = R"(
template <class T>
struct Alloc {
    template <class U> struct rebind { using other = Alloc<U>; };
};
template <>
struct Alloc<void> {
    template <class U> struct rebind { using other = Alloc<U>; };
};
int main() {
    Alloc<void>::rebind<int>::other a;
    (void)a;
    return 0;
}
)";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(specRebindSrc, opts).success);

        const std::string gnuMacroSrc = R"(
__inline int helper_a() { return 1; }
__inline__ int helper_b() { return 2; }
int main() { return helper_a() + helper_b(); }
)";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(gnuMacroSrc, hostedOpts).success);

        const std::string nttpMemberSrc = R"(
template <bool AllowMulti>
struct Tree {
    template <typename... Args>
    int emplace(Args&&... args) {
        (void)(sizeof...(args));
        if constexpr (!AllowMulti) {
            return 1;
        } else {
            return 2;
        }
    }
};
int main() {
    Tree<false> t;
    return t.emplace(42);
}
)";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(nttpMemberSrc, opts).success);

        const std::string arrayOverloadSrc = R"(
struct Vec {
    int kind;
    Vec(const int&, unsigned long) : kind(1) {}
    Vec(const int*, unsigned long) : kind(2) {}
};
int main() {
    int a[] = { 1, 2, 3 };
    const unsigned n = 3;
    Vec v(a, n);
    return v.kind;
}
)";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(arrayOverloadSrc, opts).success);

        const std::string enclosingAliasSrc = R"(
template <class P>
struct Handle {
    static Handle from_promise(P&) { return Handle{}; }
};
struct Future {
    struct Promise;
    using handle_type = Handle<Promise>;
    struct Promise {
        handle_type get() { return handle_type::from_promise(*this); }
    };
};
int main() {
    Future::Promise p;
    auto h = p.get();
    (void)h;
    return 0;
}
)";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(enclosingAliasSrc, opts).success);

        const std::string reqParenNestedSrc = R"(
template <typename T> requires ((T{} + T{}) == 0)
int add_self(T x) { return x + x; }
template <typename T>
struct box {
    box(T) requires requires { T{0}; } {}
};
int main() {
    box<int> b(1);
    (void)b;
    return add_self(2);
}
)";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(reqParenNestedSrc, opts).success);

        const std::string flexArrayRefSrc = R"(
struct S {
    int i;
    int a[];
};
void take_flex(int (&)[]) {}
void test_flex(S s) { take_flex(s.a); }
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(flexArrayRefSrc, opts).success);

        const std::string constrainedPartialSpecSrc = R"(
template <typename T> concept HasVal = true;
template <typename T> concept StrongVal = HasVal<T> && true;
template <HasVal T>
struct Traits { using type = void; };
template <StrongVal T>
struct Traits<T> { using type = T; };
int main() {
    Traits<int>::type x = 7;
    return x;
}
)";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(constrainedPartialSpecSrc, opts).success);

        const std::string qualVarTmplSpecSrc = R"(
namespace ns {
    namespace sub {
        template <class T> inline constexpr bool enabled = false;
    }
}
template <class T> struct Tag {};
template <class T> inline constexpr bool ns::sub::enabled<Tag<T>> = true;
int main() { return ns::sub::enabled<Tag<int>> ? 0 : 1; }
)";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(qualVarTmplSpecSrc, opts).success);

        const std::string decltypeCommaSrc = R"(
template <class T> void eat(T);
template <class T>
constexpr auto check_comma(int) -> decltype(eat(T{}), true) { return true; }
static_assert(check_comma<int>(0));
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(decltypeCommaSrc, opts).success);

        const std::string multilineMacroSrc = R"(
#define MY_CHECK(expr) ((expr) ? 1 : 0)
int main() {
    return MY_CHECK(
        (1 + 2 == 3) &&
        (4 + 5 == 9)
    );
}
)";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(multilineMacroSrc, opts).success);

        const std::string cyclicUsingSrc = R"(
namespace a { int f(); }
namespace b { using namespace a; }
namespace a { using namespace b; }
using a::f;
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(cyclicUsingSrc, opts).success);
    }

    return 0;
}
