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
        compiler::CompileOptions opts;
        opts.mode = compiler::TargetMode::HostedUserspace;
        opts.outputKind = compiler::ELFOutputKind::RelocatableObject;
        const auto res = compiler::CompilerDriver::compileSource(badTmpl, opts);
        COMPILER_EXPECT_FALSE(res.success);
        COMPILER_EXPECT_FALSE(res.diagnostics.empty());
        COMPILER_EXPECT_FALSE(res.diagnostics.empty());
        COMPILER_EXPECT_TRUE(res.diagnostics[0].id == compiler::DiagnosticId::UndeclaredIdentifier);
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
        compiler::CompileOptions opts;
        opts.mode = compiler::TargetMode::HostedUserspace;
        opts.outputKind = compiler::ELFOutputKind::RelocatableObject;
        opts.includeDirs.push_back(stdlibDir);
        const auto res = compiler::CompilerDriver::compileSource(src, opts);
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
        compiler::CompileOptions opts;
        opts.mode = compiler::TargetMode::HostedUserspace;
        opts.outputKind = compiler::ELFOutputKind::RelocatableObject;
        opts.includeDirs.push_back(stdlibDir);
        const auto res = compiler::CompilerDriver::compileSource(unsat, opts);
        COMPILER_EXPECT_FALSE(res.success);
        COMPILER_EXPECT_FALSE(res.diagnostics.empty());
        COMPILER_EXPECT_TRUE(res.diagnostics[0].id == compiler::DiagnosticId::ConstraintNotSatisfied);

        const std::string ambig = R"(
template <typename T> concept A = true;
template <typename T> concept B = true;
template <A T> int f(T x) { return 1; }
template <B T> int f(T x) { return 2; }
int main() { return f<int>(3); }
)";
        const auto resAmbig = compiler::CompilerDriver::compileSource(ambig, opts);
        COMPILER_EXPECT_FALSE(resAmbig.success);
        COMPILER_EXPECT_FALSE(resAmbig.diagnostics.empty());
        COMPILER_EXPECT_TRUE(resAmbig.diagnostics[0].id == compiler::DiagnosticId::AmbiguousOverload);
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
        compiler::CompileOptions opts;
        opts.mode = compiler::TargetMode::HostedUserspace;
        opts.outputKind = compiler::ELFOutputKind::RelocatableObject;
        const auto resGood = compiler::CompilerDriver::compileSource(goodCe, opts);
        COMPILER_EXPECT_TRUE(resGood.success);

        const std::string badCe = R"(
consteval int sq(int x) { return x * x; }
int main() {
    int runtimeVar = 4;
    return sq(runtimeVar);
}
)";
        const auto resBad = compiler::CompilerDriver::compileSource(badCe, opts);
        COMPILER_EXPECT_FALSE(resBad.success);
        COMPILER_EXPECT_FALSE(resBad.diagnostics.empty());
        COMPILER_EXPECT_TRUE(resBad.diagnostics[0].id == compiler::DiagnosticId::ConstEvalRequired);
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
        compiler::CompileOptions opts;
        opts.mode = compiler::TargetMode::HostedUserspace;
        opts.outputKind = compiler::ELFOutputKind::RelocatableObject;
        const auto r1 = compiler::CompilerDriver::compileSource(badOverride, opts);
        COMPILER_EXPECT_FALSE(r1.success);
        COMPILER_EXPECT_FALSE(r1.diagnostics.empty());
        COMPILER_EXPECT_TRUE(r1.diagnostics[0].id == compiler::DiagnosticId::OverrideError);

        const std::string absInst = R"(
struct Shape {
    virtual int area() const = 0;
};
int main() {
    Shape s;
    return 0;
}
)";
        const auto r2 = compiler::CompilerDriver::compileSource(absInst, opts);
        COMPILER_EXPECT_FALSE(r2.success);
        COMPILER_EXPECT_FALSE(r2.diagnostics.empty());
        COMPILER_EXPECT_TRUE(r2.diagnostics[0].id == compiler::DiagnosticId::AbstractClassInstantiation);

        const std::string rttiCode = R"(
struct Poly { virtual int id() const { return 1; } };
int main() {
    Poly p;
    Poly* ptr = &p;
    return (dynamic_cast<Poly*>(ptr) != nullptr) ? 1 : 0;
}
)";
        compiler::CompileOptions noRttiOpts = opts;
        noRttiOpts.noRtti = true;
        const auto r3 = compiler::CompilerDriver::compileSource(rttiCode, noRttiOpts);
        COMPILER_EXPECT_FALSE(r3.success);
        COMPILER_EXPECT_FALSE(r3.diagnostics.empty());
        COMPILER_EXPECT_TRUE(r3.diagnostics[0].id == compiler::DiagnosticId::RttiDisabled);

        const std::string ehCode = R"(
int main() {
    try { throw 7; } catch (int x) { return x; }
    return 0;
}
)";
        compiler::CompileOptions noEhOpts = opts;
        noEhOpts.noExceptions = true;
        const auto r4 = compiler::CompilerDriver::compileSource(ehCode, noEhOpts);
        COMPILER_EXPECT_FALSE(r4.success);
        COMPILER_EXPECT_FALSE(r4.diagnostics.empty());
        COMPILER_EXPECT_TRUE(r4.diagnostics[0].id == compiler::DiagnosticId::ExceptionsDisabled);
    }

    return 0;
}
