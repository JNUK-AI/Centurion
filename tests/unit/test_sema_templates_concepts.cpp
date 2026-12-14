/**
 * @file test_sema_templates_concepts.cpp
 * @brief TDD unit and ELF64 execution tests for Stage 3 Milestone 3.3 templates and concepts.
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
compiler::CompileResult compileHosted(const std::string& src)
{
    compiler::CompileOptions opts;
    opts.mode = compiler::TargetMode::HostedUserspace;
    opts.outputKind = compiler::ELFOutputKind::StaticExecutable;
    opts.targetTriple = "x86_64-unknown-linux-gnu";
    opts.optLevel = compiler::OptLevel::O1;
    opts.includeDirs.push_back(std::filesystem::path(COMPILER_TEST_STDLIB_DIR).string());
    return compiler::CompilerDriver::compileSource(src, opts);
}

/**
 * @brief Execute a compiled ELF64 binary and return its exit status code.
 * @param elfBytes Executable ELF64 byte vector.
 * @param tag Unique temporary binary suffix.
 * @return Process exit code, or -1 on execution failure.
 */
int runElf(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe = std::filesystem::temp_directory_path()
        / ("posixcc_m33_" + tag + "_" + std::to_string(getpid()));
    if (!compiler::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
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
 * @brief Exercise SFINAE, partial ordering, fold/pack expansions, CTAD, concepts, and abbreviated templates.
 * @return Zero on test suite success.
 */
int main()
{
    // Group 1: Forwarding references, reference collapsing, SFINAE, and template vs non-template overloads.
    {
        const std::string sfinaeSrc = R"(
template <bool B, typename T = void>
struct enable_if {};

template <typename T>
struct enable_if<true, T> {
    using type = T;
};

template <bool B, typename T = void>
using enable_if_t = typename enable_if<B, T>::type;

template <typename A, typename B>
struct my_is_same {
    static constexpr bool value = false;
};

template <typename T>
struct my_is_same<T, T> {
    static constexpr bool value = true;
};

template <typename T>
struct is_ptr {
    static constexpr bool value = false;
};

template <typename T>
struct is_ptr<T*> {
    static constexpr bool value = true;
};

struct WithInner {
    using value_type = int;
    value_type v;
};

template <typename T>
typename T::value_type pickVal(T x) {
    return x.v;
}

int pickVal(...) {
    return 7;
}

template <typename T, typename = enable_if_t<is_ptr<T>::value>>
int classifyPtr(T p) {
    return p != nullptr ? 20 : 10;
}

template <typename T, typename = enable_if_t<!is_ptr<T>::value>>
int classifyPtr(T x) {
    return x + 3;
}

template <typename T>
int fwdKind(T&& x) {
    if constexpr (my_is_same<T, int&>::value) {
        return 10;
    } else {
        return 20;
    }
}

int exactFn(int x) { return x + 100; }
template <typename T>
int exactFn(T x) { return 1; }

int preferTmpl(long x) { return 2; }
template <typename T>
int preferTmpl(T x) { return 30; }

int main() {
    WithInner wi { 11 };
    int a = 5;
    int* p = &a;
    int s1 = pickVal(wi);
    int s2 = pickVal(42);
    int c1 = classifyPtr(p);
    int c2 = classifyPtr(9);
    int fL = fwdKind(a);
    int fR = fwdKind(5);
    int o1 = exactFn(1);
    int o2 = preferTmpl(4);
    return s1 + s2 + c1 + c2 + fL + fR + o1 + o2 - 150;
}
)";
        const auto res = compileHosted(sfinaeSrc);
        COMPILER_EXPECT_TRUE(res.success);
        // 11 + 7 + 20 + 12 + 10 + 20 + 101 + 30 - 150 = 61.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "sfinae_fwd"), 61);
    }

    // Group 2: Partial ordering of function templates, partial specializations, template-template, NTTP defaults.
    {
        const std::string partialOrderSrc = R"(
template <typename T>
struct Box {
    T v;
};

template <typename T>
int rankFn(T x) { return 1; }

template <typename T>
int rankFn(T* x) { return 10; }

template <typename T>
int rankFn(Box<T> x) { return 20; }

template <typename T, typename U>
struct PairSpec {
    static constexpr int code = 1;
};

template <typename T, typename U>
struct PairSpec<T*, U> {
    static constexpr int code = 2;
};

template <typename T, typename U>
struct PairSpec<T*, U*> {
    static constexpr int code = 4;
};

template <typename T>
struct PairSpec<T, T> {
    static constexpr int code = 8;
};

template <template <typename> class Container, typename Elem>
int wrapSize(Container<Elem> c) {
    return static_cast<int>(sizeof(c));
}

template <int N = 6, auto Scale = 2>
struct Scaled {
    static constexpr int val = N * Scale;
};

static_assert(PairSpec<int, double>::code == 1, "primary");
static_assert(PairSpec<int*, double>::code == 2, "lhs ptr");
static_assert(PairSpec<int*, double*>::code == 4, "both ptr");
static_assert(PairSpec<int, int>::code == 8, "same type");
static_assert(Scaled<>::val == 12, "nttp default expr and auto");

int main() {
    int x = 3;
    Box<int> b { 7 };
    return rankFn(x) + rankFn(&x) + rankFn(b) + wrapSize(b) + Scaled<5>::val;
}
)";
        const auto res = compileHosted(partialOrderSrc);
        COMPILER_EXPECT_TRUE(res.success);
        // 1 + 10 + 20 + 4 + 10 = 45.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "partial_order"), 45);

        const std::string ambigPartialSrc = R"(
template <typename T, typename U>
struct Clash {
    static constexpr int v = 0;
};
template <typename T, typename U>
struct Clash<T*, U> {
    static constexpr int v = 1;
};
template <typename T, typename U>
struct Clash<T, U*> {
    static constexpr int v = 2;
};
static_assert(Clash<int*, double*>::v == 1, "ambig");
)";
        const auto resAmbigPartial = compileHosted(ambigPartialSrc);
        COMPILER_EXPECT_TRUE(!resAmbigPartial.success);
    }

    // Group 3: Fold expressions (unary/binary left/right + empty pack) and variadic pack expansions.
    {
        const std::string foldsPacksSrc = R"(
template <typename... Args>
int foldUnaryLeft(Args... args) {
    return (... - args);
}

template <typename... Args>
int foldUnaryRight(Args... args) {
    return (args - ...);
}

template <typename... Args>
int foldBinaryLeft(Args... args) {
    return (100 - ... - args);
}

template <typename... Args>
int foldBinaryRight(Args... args) {
    return (args - ... - 1);
}

template <typename... Args>
bool foldAll(Args... args) {
    return (args && ...);
}

template <typename... Args>
bool foldAny(Args... args) {
    return (args || ...);
}

struct Aop {
    int operator()(int x) const { return x + 1; }
};

struct Bop {
    int operator()(int x) const { return x * 2; }
};

template <typename... Bases>
struct OverloadSet : Bases... {
};

template <typename... Ts>
int countTypes(Ts... xs) {
    return static_cast<int>(sizeof...(Ts));
}

int main() {
    // ((10 - 3) - 2) = 5; (10 - (3 - 2)) = 9; ((100 - 10) - 20) = 70; (10 - (3 - 1)) = 8.
    int ul = foldUnaryLeft(10, 3, 2);
    int ur = foldUnaryRight(10, 3, 2);
    int bl = foldBinaryLeft(10, 20);
    int br = foldBinaryRight(10, 3);
    bool emptyAnd = foldAll();
    bool emptyOr = foldAny();
    OverloadSet<Aop, Bop> os;
    Aop* pa = &os;
    Bop* pb = &os;
    return ul + ur + bl + br + (emptyAnd ? 5 : 0) + (emptyOr ? 100 : 0)
        + (*pa)(4) + (*pb)(6) + countTypes(1, 2, 3);
}
)";
        const auto res = compileHosted(foldsPacksSrc);
        COMPILER_EXPECT_TRUE(res.success);
        // 5 + 9 + 70 + 8 + 5 + 0 + 5 + 12 + 3 = 117.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "folds_packs"), 117);
    }

    // Group 4: CTAD (implicit and explicit deduction guides), P2593 static_assert(false), two-phase lookup.
    {
        const std::string ctadSrc = R"(
template <typename T>
struct Holder {
    T v;
    Holder(T x) : v(x) {}
};

template <typename T, typename U>
struct PairBox {
    T first;
    U second;
};

template <typename T>
struct CustomGuide {
    T v;
    CustomGuide(T x) : v(x) {}
};
CustomGuide(double) -> CustomGuide<int>;

template <typename T>
int neverInstantiated() {
    static_assert(false, "P2593 deferred");
    return 0;
}

template <typename T>
int triggerAssertFalse(T) {
    static_assert(false, "triggered on instantiation");
    return 0;
}

namespace AssocNs {
struct Tag {
    int n;
};
int adlFunc(Tag t) { return t.n + 7; }
}

template <typename T>
int twoPhaseCall(T x) {
    return adlFunc(x);
}

int main() {
    Holder h(12);
    PairBox pb { 8, 9 };
    CustomGuide cg(4.5);
    AssocNs::Tag tag { 10 };
    return h.v + pb.first + pb.second + cg.v + twoPhaseCall(tag);
}
)";
        const auto res = compileHosted(ctadSrc);
        COMPILER_EXPECT_TRUE(res.success);
        // 12 + 8 + 9 + 4 + 17 = 50.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "ctad_p2593"), 50);

        const std::string triggerFalseSrc = R"(
template <typename T>
int badFn(T x) {
    static_assert(false, "fail when instantiated");
    return 1;
}
int main() { return badFn(3); }
)";
        const auto resFalse = compileHosted(triggerFalseSrc);
        COMPILER_EXPECT_TRUE(!resFalse.success);

        const std::string badPhase1Src = R"(
template <typename T>
int usesUndeclared(T x) {
    return missing_non_dependent_sym + 1;
}
int main() { return 0; }
)";
        const auto resBadP1 = compileHosted(badPhase1Src);
        COMPILER_EXPECT_TRUE(!resBadP1.success);
    }

    // Group 5: 4-kind requires-expression, parameter-mapping subsumption, concept-id eval, abbreviated templates.
    {
        const std::string conceptsSrc = R"(
template <typename A, typename B>
struct my_is_same {
    static constexpr bool value = false;
};

template <typename T>
struct my_is_same<T, T> {
    static constexpr bool value = true;
};

template <typename T, typename U>
concept SameType = my_is_same<T, U>::value;

template <typename T>
concept HasValueType = requires {
    typename T::value_type;
};

template <typename T>
concept StrongBox = requires(T t) {
    typename T::value_type;
    { t.get() } noexcept -> SameType<int>;
    requires sizeof(T) >= 4;
};

template <typename T>
concept BaseCheck = SameType<T, int> || SameType<T, long>;

template <typename T>
concept RefinedCheck = BaseCheck<T> && requires(T x) {
    x + 1;
};

template <BaseCheck T>
int pickConcept(T) { return 1; }

template <RefinedCheck T>
int pickConcept(T) { return 25; }

template <typename T>
concept WrapC = SameType<T, int>;

template <typename T>
concept ClashC = WrapC<T>;

struct GoodItem {
    using value_type = int;
    int val;
    int get() const noexcept { return val; }
};

struct BadItem {
    int val;
    int get() const { return val; }
};

int abbrevAdd(auto a, RefinedCheck auto b) {
    return a + b;
}

static_assert(StrongBox<GoodItem>, "StrongBox satisfied");
static_assert(!StrongBox<BadItem>, "BadItem missing value_type and noexcept");
static_assert(HasValueType<GoodItem>, "HasValueType true");
static_assert(!HasValueType<int>, "HasValueType false");

int main() {
    GoodItem gi { 15 };
    bool b1 = requires(int x) { { x + 1 } noexcept -> SameType<int>; };
    bool b2 = requires { typename int::missing_type; };
    bool c1 = StrongBox<GoodItem>;
    bool c2 = StrongBox<BadItem>;
    return pickConcept(10) + abbrevAdd(3, 4) + (b1 ? 2 : 0) + (b2 ? 50 : 0) + (c1 ? 8 : 0) + (c2 ? 60 : 0) + gi.get();
}
)";
        const auto res = compileHosted(conceptsSrc);
        COMPILER_EXPECT_TRUE(res.success);
        // 25 + 7 + 2 + 0 + 8 + 0 + 15 = 57.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "concepts_abbrev"), 57);

        const std::string nonSubsumingMapSrc = R"(
template <typename A, typename B>
struct my_is_same {
    static constexpr bool value = false;
};

template <typename T>
struct my_is_same<T, T> {
    static constexpr bool value = true;
};

template <typename T>
concept PointerLike = my_is_same<T*, T*>::value;

template <typename T>
concept DirectA = PointerLike<T>;

template <typename T>
concept MappedPtr = PointerLike<T*>;

template <DirectA T>
int choose(T) { return 1; }

template <MappedPtr T>
int choose(T) { return 2; }

int main() { return choose(5); }
)";
        const auto resNonSub = compileHosted(nonSubsumingMapSrc);
        COMPILER_EXPECT_TRUE(!resNonSub.success);
    }

    return 0;
}
