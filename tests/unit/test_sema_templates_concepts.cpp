/**
 * @file test_sema_templates_concepts.cpp
 * @brief TDD unit and ELF64 execution tests for Stage 3 Milestone 3.3 templates and concepts.
 * @verifies REQ-CPP23-13.8-02-L08
 * @verifies REQ-CPP23-13.8-02-L09
 * @verifies REQ-CPP23-7-02-L18
 * @verifies REQ-CPP23-13.8-02-L06
 * @verifies REQ-CPP23-13.8-02-L07
 * @verifies REQ-CPP23-7-02-L19
 * @verifies REQ-CPP23-13.7.7.3-01
 * @verifies REQ-CPP23-13.7-01
 * @verifies REQ-CPP23-13.8-01
 * @verifies REQ-CPP23-6.5-02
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
        = std::filesystem::temp_directory_path() / ("ccc_m33_" + tag + "_" + std::to_string(getpid()));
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
 * @brief Exercise SFINAE, partial ordering, fold/pack expansions, CTAD, concepts, and abbreviated templates.
 * @return Zero on test suite success.
 */
int main()
{
    // ISO/IEC 14882:2024 [temp.param], [temp.constr].
    {
        const auto result = compileHosted(R"(
namespace Seq {
using Size = unsigned long;
template<class T> concept Small = sizeof(T) <= 4;
}
template<Seq::Size I> int index() { return I; }
template<Seq::Small T> int size(T) { return sizeof(T); }
int main() { return index<0>() + index<3>() + size(0); }
)");
        COMPILER_EXPECT_TRUE(result.success);
        COMPILER_EXPECT_EQ(runElf(result.elfBytes, "qualified_parameter"), 7);
    }
    // ISO/IEC 14882:2024 [temp.expl.spec], [temp.spec].
    {
        const auto selected = compileHosted(R"(
template<int N> int id() { return N; }
template<> int id<0>() { return 42; }
template<class T> int pick(T v) { return 3; }
template<> int pick<int>(int n) { return n + 1; }
int main() {
    if (id<0>() != 42 || id<2>() != 2) return 1;
    if (pick<int>(4) != 5 || pick(8) != 9) return 2;
    return pick(1L) == 3 ? 0 : 3;
}
)");
        COMPILER_EXPECT_TRUE(selected.success);
        COMPILER_EXPECT_EQ(runElf(selected.elfBytes, "function_specialisation"), 0);
        const std::string primary    = "template<int N> int id(); ";
        const std::string definition = "template<> int id<0>() { return 1; } ";
        const std::string mainBody   = "int main() { return 0; }";
        COMPILER_EXPECT_TRUE(!compileHosted(definition + mainBody).success);
        COMPILER_EXPECT_TRUE(!compileHosted(primary + definition + definition + mainBody).success);
        COMPILER_EXPECT_TRUE(!compileHosted(primary + "template<> int id<0>(int) {return 3;}" + mainBody).success);
        COMPILER_EXPECT_TRUE(!compileHosted(primary + "template<> long id<0>() {return 3;}" + mainBody).success);
    }

    // ISO/IEC 14882:2024 [dcl.typedef], [allocator.requirements].
    {
        const std::string source = R"(
#include <list>
template<class T> struct Arena {
    typedef T value_type;
    T* allocate(unsigned long);
    void deallocate(T*, unsigned long) {}
};
)";
        const auto valid
            = compileHosted(source + "int main() { std::list<int, Arena<int>> v; return v.empty() ? 0 : 1; }");
        COMPILER_EXPECT_TRUE(valid.success);
        const auto invalid = compileHosted(source + "int main() { std::list<int, Arena<long>> v; return 0; }");
        COMPILER_EXPECT_TRUE(!invalid.success);
    }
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
        const auto res              = compileHosted(sfinaeSrc);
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
        const auto res                    = compileHosted(partialOrderSrc);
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
        const auto resAmbigPartial        = compileHosted(ambigPartialSrc);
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
        const auto res                  = compileHosted(foldsPacksSrc);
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
        const auto res            = compileHosted(ctadSrc);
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
        const auto resFalse               = compileHosted(triggerFalseSrc);
        COMPILER_EXPECT_TRUE(!resFalse.success);

        const std::string badPhase1Src = R"(
template <typename T>
int usesUndeclared(T x) {
    return missing_non_dependent_sym + 1;
}
int main() { return 0; }
)";
        const auto resBadP1            = compileHosted(badPhase1Src);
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
        const auto res                = compileHosted(conceptsSrc);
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
        const auto resNonSub                 = compileHosted(nonSubsumingMapSrc);
        COMPILER_EXPECT_TRUE(!resNonSub.success);
    }

    // Group 5: Clean-room stdlib-enabling C++23 features (zero fallback stubs).
    {
        const std::string stdlibFeaturesSrc = R"(
#if !__has_builtin(__is_trivial) || !__has_builtin(__is_base_of)
#error missing type trait builtins
#endif

struct Base {};
struct Derived : Base {};
static_assert(__is_trivial(int), "int is trivial");
static_assert(__is_trivially_copyable(int), "int is trivially copyable");
static_assert(__is_base_of(Base, Derived), "Derived inherits Base");
static_assert(!__is_base_of(Derived, Base), "Base does not inherit Derived");

int pickIntKind(long) { return 3; }
int pickIntKind(long long) { return 7; }

template <typename T>
struct Traits;

template <>
struct Traits<char> {
    using int_type = int;
    static constexpr int_type eof() noexcept { return -1; }
    static constexpr int_type not_eof(int_type c) noexcept {
        return c == eof() ? int_type(0) : c;
    }
};

struct View {
    int len;
    constexpr View(int n) : len(n) {}
};

template <typename C>
struct MyStrT {
    static constexpr unsigned long cap = 7UL;
    C buf[cap + 1UL] = { };
    C* ptr;
    unsigned long sz;

    constexpr MyStrT() noexcept : ptr(buf), sz(0UL) {
        this->ptr = this->buf;
        this->buf[0] = 'x';
    }
    constexpr MyStrT(const C* s) noexcept : ptr(buf), sz(0UL) {
        this->ptr = this->buf;
        while (s[this->sz] != 0) {
            this->buf[this->sz] = s[this->sz];
            ++this->sz;
        }
        this->buf[this->sz] = 0;
    }
    constexpr operator View() const noexcept {
        return View(static_cast<int>(this->sz));
    }
    constexpr bool operator==(const MyStrT& other) const noexcept {
        if (this->sz != other.sz) {
            return false;
        }
        for (unsigned long i = 0UL; i < this->sz; ++i) {
            if (this->ptr[i] != other.ptr[i]) {
                return false;
            }
        }
        return true;
    }
};
using MyStr = MyStrT<char>;

template <typename T>
struct Box {
    static constexpr unsigned long kCap = 3UL;
    T data[kCap + 1UL] = { };
    unsigned long count = 0UL;
    T* cur = nullptr;

    constexpr Box() : cur(data) {}
    constexpr Box(T v) : cur(data) {
        this->data[0] = v;
        this->count = 1UL;
    }
    constexpr Box makeCopy() const {
        return Box(this->data[0]);
    }
    template <typename U>
        requires(!__is_base_of(Base, U))
    constexpr void assign(U first, U last) {
        this->count = 0UL;
        while (first != last) {
            this->data[this->count] = *first;
            ++this->count;
            ++first;
        }
    }
    constexpr void assign(unsigned long n, const T& val) {
        this->count = n;
        for (unsigned long i = 0UL; i < n; ++i) {
            this->data[i] = val;
        }
    }
};

template <typename T>
constexpr void mySwap(T& a, T& b) {
    T tmp = static_cast<T&&>(a);
    a = static_cast<T&&>(b);
    b = static_cast<T&&>(tmp);
}

template <typename T>
constexpr T& myMove(T& x) noexcept {
    return static_cast<T&>(x);
}

constexpr int takeRVal(int&& x) {
    return myMove(x) + 1;
}

consteval int evalSelfRefPrvalue() {
    MyStr a("ok");
    MyStr b = MyStr("ok");
    View v1(a);
    View v2 = b;
    Box<int> bx;
    int arr[2] = { 4, 5 };
    bx.assign(arr, arr + 2);
    return (a == "ok" && a == b) ? (v1.len + v2.len + bx.data[0] + bx.data[1]) : 0;
}

static_assert(evalSelfRefPrvalue() == 13, "consteval self-ref prvalue failed");
static_assert(Traits<char>::not_eof(Traits<char>::eof()) == 0, "char_traits not_eof failed");

int main() {
    int k = pickIntKind(1L) + pickIntKind(1LL);
    int x = 2;
    int y = 5;
    mySwap(x, y);
    Box<int> b(6);
    Box<int> c = b.makeCopy();
    MyStr picked = x > y ? MyStr("abc") : MyStr("de");
    int tern = static_cast<int>(picked.sz);
    return k + x + c.data[0] + takeRVal(3) + evalSelfRefPrvalue() + tern;
}
)";
        const auto res                      = compileHosted(stdlibFeaturesSrc);
        COMPILER_EXPECT_TRUE(res.success);
        // k=10, x=5, c.data[0]=6, takeRVal(3)=4, evalSelfRefPrvalue()=13, tern=3 -> 41.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "stdlib_features"), 41);
    }

    // Group 6: Templated constructors, polymorphic template overrides, base NSDMIs, and callable members.
    {
        const std::string smartPtrPatternsSrc = R"(
struct PureBase {
    virtual int req() const = 0;
};

template <typename T>
struct PureImpl : PureBase {
    T val;
    PureImpl(T v) : val(v) {}
    int req() const override { return static_cast<int>(this->val); }
};

static_assert(__is_abstract(PureBase), "PureBase is abstract");
static_assert(!__is_abstract(PureImpl<int>), "PureImpl<int> is concrete");

struct CtrlBase {
    int count = 1;
    virtual int ping() const { return 0; }
};

template <typename T>
struct CtrlImpl : CtrlBase {
    T val;
    CtrlImpl(T v) : val(v) {}
    int ping() const override { return this->count + static_cast<int>(this->val); }
};

struct Adder {
    int bias;
    Adder(int b) : bias(b) {}
    int operator()(int x) const { return this->bias + x; }
};

struct Holder {
    Adder fn;
    Holder(int b) : fn(b) {}
    int run(int x) const { return this->fn(x); }
};

template <typename T>
struct Ptr {
    T* p = nullptr;
    Ptr() = default;
    template <typename Y>
    Ptr(Y* raw) : p(raw) {}
    template <typename Y>
    Ptr(const Ptr<Y>& other) : p(other.p) {}
    T& operator*() const { return *this->p; }
};

int main() {
    CtrlImpl<int> ci(5);
    CtrlBase* cb = &ci;
    Holder h(10);
    int v = 7;
    Ptr<int> p1(&v);
    Ptr<int> p2(p1);
    Ptr<int> p3 = Ptr<int>(&v);
    return cb->ping() + h.run(3) + *p2 + *p3;
}
)";
        const auto res                        = compileHosted(smartPtrPatternsSrc);
        COMPILER_EXPECT_TRUE(res.success);
        // (1+5) + (10+3) + 7 + 7 = 33.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "smart_ptr_patterns"), 33);
    }

    // Group 7: Guaranteed copy elision, non-trivial sret, and struct-prvalue member calls.
    {
        const std::string copyElisionSrc = R"(
struct SelfRef {
    char buf[16] = { };
    char* ptr;
    unsigned long len;
    unsigned long pad;

    SelfRef(int v) : ptr(buf), len(1UL), pad(0UL) {
        this->ptr = this->buf;
        this->buf[0] = static_cast<char>(v);
    }
    SelfRef(const SelfRef& other) : ptr(buf), len(other.len), pad(0UL) {
        this->ptr = this->buf;
        this->buf[0] = other.ptr[0];
    }
    SelfRef(SelfRef&& other) noexcept : ptr(buf), len(other.len), pad(0UL) {
        this->ptr = this->buf;
        this->buf[0] = other.ptr[0];
    }
    ~SelfRef() {}
    int first() const { return static_cast<int>(this->ptr[0]); }
};

struct TempView {
    int a;
    int b;
    TempView(int x, int y) : a(x), b(y) {}
    int sum() const { return this->a + this->b; }
};

SelfRef makePrvalue(int v) {
    return SelfRef(v);
}

SelfRef makeLocal(int v) {
    SelfRef r(v);
    return r;
}

int main() {
    SelfRef a = makePrvalue(9);
    SelfRef b = makeLocal(11);
    int selfOk = (a.ptr == a.buf && b.ptr == b.buf) ? 10 : 0;
    return selfOk + a.first() + b.first() + TempView(4, 7).sum();
}
)";
        const auto res                   = compileHosted(copyElisionSrc);
        COMPILER_EXPECT_TRUE(res.success);
        // 10 + 9 + 11 + 11 = 41.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "copy_elision_sret"), 41);
    }

    // Group 8: Pointer += scaling, template default args, base-alias lookup, nested template union,
    // block-local using shadowing, member ref-qualifiers, and ODR pruning of uncalled inline helpers.
    {
        const std::string group8Src = R"(
namespace util {
template <typename T>
inline void swap_val(T& a, T& b) {
    T tmp = a;
    a = b;
    b = tmp;
}
template <typename T>
inline T forward_only_helper(T x);
}

template <typename T>
T step_add(T x, int delta = 3) {
    return x + delta;
}

template <typename T>
struct OptBase {
    T val_;
    OptBase() : val_(0) {}
    explicit OptBase(T v) : val_(v) {}
};

template <typename T>
struct OptDerived : public OptBase<T> {
    using base = OptBase<T>;
    OptDerived() : base() {}
    explicit OptDerived(T v) : base() { this->base::val_ = v; }
    T read_from(const OptDerived& other) const { return other.base::val_; }
    void swap(OptDerived& other) {
        using util::swap_val;
        swap_val(this->base::val_, other.base::val_);
    }
    T unused_call() { return util::forward_only_helper<T>(this->base::val_); }
};

template <typename T, typename E>
struct Box {
    union Store {
        T val;
        E err;
        Store() : val(0) {}
    };
    Store s_;
    bool ok_;
    explicit Box(T v) : s_(), ok_(true) { this->s_.val = v; }
    T value() const { return this->s_.val; }
};

template <typename T>
struct RefQual {
    T v_;
    explicit RefQual(T v) : v_(v) {}
    T get() & { return this->v_; }
    T get() const& { return this->v_ + 100; }
    T get() && { return this->v_ + 5; }
};

int advance_and_read(int*& p) {
    p += 2;
    p -= 1;
    return *p;
}

int main() {
    int arr[4] = { 10, 20, 30, 40 };
    int* p = arr;
    int ptrRes = advance_and_read(p);

    int defRes = step_add(4);

    OptDerived<int> a(7);
    OptDerived<int> b(13);
    a.swap(b);
    int baseRes = a.read_from(a) + b.read_from(b);

    Box<int, char> bx(9);
    int boxRes = bx.value();

    RefQual<int> lq(3);
    int rqL = lq.get();
    int rqR = RefQual<int>(2).get();

    // 20 + 7 + 20 + 9 + 3 + 7 = 66.
    return ptrRes + defRes + baseRes + boxRes + rqL + rqR;
}
)";
        const auto res              = compileHosted(group8Src);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "group8_regressions"), 66);
    }

    // Group 9 (G5-035 + ISO §13.7.6): Self-qualified nested types in explicit and partial specializations with primary
    // defaults.
    {
        const std::string explSelfQualSrc = R"(
template <typename T>
struct Vec { using ref = T&; };
template <>
struct Vec<bool> {
    using ref = bool;
    Vec<bool>::ref get() { return true; }
};
int main() {
    Vec<bool> v;
    return v.get() ? 19 : 0;
}
)";
        const auto resExpl                = compileHosted(explSelfQualSrc);
        COMPILER_EXPECT_TRUE(resExpl.success);
        COMPILER_EXPECT_EQ(runElf(resExpl.elfBytes, "expl_self_qual"), 19);

        const std::string partSelfQualSrc = R"(
template <typename T, typename A = int>
struct Vec { using ref = T&; };
template <typename A>
struct Vec<bool, A> {
    using ref = bool;
    Vec<bool, A>::ref get() { return true; }
};
int main() {
    Vec<bool> v;
    return v.get() ? 23 : 0;
}
)";
        const auto resPart                = compileHosted(partSelfQualSrc);
        COMPILER_EXPECT_TRUE(resPart.success);
        COMPILER_EXPECT_EQ(runElf(resPart.elfBytes, "part_self_qual"), 23);
    }

    // Group 10: [REQ-CPP23-13.7-01] Partial/explicit specs (T[], T[N], const T*, T&&, R (C::*)()),
    // variable template specializations, default/float/class/auto NTTPs, template template params,
    // and explicit instantiation.
    {
        const std::string psSrc = R"(
template <typename T> struct Kind { static constexpr int v = 0; };
template <typename T> struct Kind<T[]> { static constexpr int v = 1; };
template <typename T, unsigned long N> struct Kind<T[N]> { static constexpr int v = 2; };
template <typename T> struct Kind<const T*> { static constexpr int v = 3; };
template <typename T> struct Kind<T&&> { static constexpr int v = 4; };
template <typename R, typename C> struct Kind<R (C::*)()> { static constexpr int v = 5; };
struct S { int f(); };
static_assert(Kind<int>::v == 0);
static_assert(Kind<int[]>::v == 1);
static_assert(Kind<int[4]>::v == 2);
static_assert(Kind<const int*>::v == 3);
static_assert(Kind<int*>::v == 0);
static_assert(Kind<int&&>::v == 4);
static_assert(Kind<int&>::v == 0);
static_assert(Kind<int (S::*)()>::v == 5);
int main() {
    return Kind<int[]>::v + Kind<int[4]>::v + Kind<const int*>::v + Kind<int&&>::v + Kind<int (S::*)()>::v;
}
)";
        const auto psRes        = compileHosted(psSrc);
        COMPILER_EXPECT_TRUE(psRes.success);
        COMPILER_EXPECT_EQ(runElf(psRes.elfBytes, "partial_specs_all"), 15);

        const std::string vtSrc = R"(
template <typename T> constexpr int tag = 0;
template <typename T> constexpr int tag<T*> = 1;
template <> constexpr int tag<int> = 2;
template <int N = 7> constexpr int def_v = N * 3;
static_assert(tag<double> == 0);
static_assert(tag<double*> == 1);
static_assert(tag<int> == 2);
static_assert(def_v<> == 21);
int main() {
    return tag<double> + tag<double*> + tag<int> + def_v<>;
}
)";
        const auto vtRes        = compileHosted(vtSrc);
        COMPILER_EXPECT_TRUE(vtRes.success);
        COMPILER_EXPECT_EQ(runElf(vtRes.elfBytes, "var_tmpl_specs"), 24);

        const std::string nttpSrc = R"(
struct Pt { int x; int y; };
template <Pt P> constexpr int sum_p() { return P.x + P.y; }
template <double D> constexpr int scaled() { return static_cast<int>(D * 2.0); }
template <auto V> constexpr int echo_v() { return static_cast<int>(V); }
static_assert(sum_p<Pt{3, 4}>() == 7);
static_assert(scaled<2.5>() == 5);
static_assert(echo_v<9>() == 9);
int main() {
    return sum_p<Pt{3, 4}>() + scaled<2.5>() + echo_v<9>();
}
)";
        const auto nttpRes        = compileHosted(nttpSrc);
        COMPILER_EXPECT_TRUE(nttpRes.success);
        COMPILER_EXPECT_EQ(runElf(nttpRes.elfBytes, "nttp_class_float_auto"), 21);

        const std::string eiSrc = R"(
template <typename T> struct Box { T v; T get() const { return v; } };
template struct Box<int>;
template <typename T> T add1(T x) { return x + 1; }
template int add1<int>(int);
template <template <typename> class C, typename T>
struct Wrap {
    C<T> inner;
};
int main() {
    Wrap<Box, int> w;
    w.inner.v = 41;
    return add1(w.inner.get());
}
)";
        const auto eiRes        = compileHosted(eiSrc);
        COMPILER_EXPECT_TRUE(eiRes.success);
        COMPILER_EXPECT_EQ(runElf(eiRes.elfBytes, "explicit_inst_all"), 42);
    }

    // Group 11: [REQ-CPP23-13.8-01] Two-phase lookup (Phase-1 definition-point visibility + Phase-2 ADL),
    // dependent member/local operators, dependent ::template alias, trailing decltype, partial ordering,
    // and cached concept satisfaction checks.
    {
        const std::string twoPhaseSrc = R"(
int g(int) { return 1; }
template <typename T>
int call_g(T x) { return g(x); }
int g(double) { return 2; }

namespace adl_ns {
struct Tag {};
}
template <typename T>
int call_h(T x) { return h(x); }
namespace adl_ns {
int h(Tag) { return 7; }
}

int main() {
    return call_g(3.5) * 10 + call_h(adl_ns::Tag {});
}
)";
        const auto tpRes              = compileHosted(twoPhaseSrc);
        COMPILER_EXPECT_TRUE(tpRes.success);
        COMPILER_EXPECT_EQ(runElf(tpRes.elfBytes, "two_phase_lookup"), 17);

        const std::string depSrc = R"(
struct Counter {
    int v;
    Counter& operator++() { v += 1; return *this; }
    Counter& operator--() { v -= 1; return *this; }
    int operator-() const { return -v; }
    bool operator==(const Counter& o) const { return v == o.v; }
};
template <typename T>
struct Outer {
    template <typename U> using PairT = U;
};
template <typename T>
auto test_dep(T c) -> decltype(c.v) {
    ++c;
    ++c;
    --c;
    typename Outer<T>::template PairT<int> k = -c;
    Counter d { c.v };
    return (c == d) ? (c.v - k) : 0;
}
template <typename T> int pick(T) { return 1; }
template <typename T> int pick(T*) { return 2; }
int main() {
    Counter c { 5 };
    int x = 0;
    return test_dep(c) + pick(x) + pick(&x);
}
)";
        const auto depRes        = compileHosted(depSrc);
        COMPILER_EXPECT_TRUE(depRes.success);
        // (6 - (-6)) + 1 + 2 = 15.
        COMPILER_EXPECT_EQ(runElf(depRes.elfBytes, "dep_ops_and_ordering"), 15);
    }

    // Group 14A: Compiler magic type-trait intrinsics, __has_builtin, and core builtins.
    {
        const std::string traitsSrc = R"(
#include <source_location>
struct Base {
    int x;
};
struct DerivedAgg : Base {
    int y;
};
struct NonAgg {
    NonAgg() noexcept {}
    NonAgg(int v) noexcept : x(v) {}
    int x;
};
struct ThrowDtor {
    ~ThrowDtor() noexcept(false) {}
};
struct DelAssign {
    DelAssign& operator=(const DelAssign&) = delete;
};

#if !__has_builtin(__is_same) || !__has_builtin(__is_convertible) || !__has_builtin(__is_constructible) || !__has_builtin(__is_assignable) || !__has_builtin(__is_destructible) || !__has_builtin(__builtin_launder) || !__has_builtin(__builtin_constant_p) || !__has_builtin(__builtin_assume) || !__has_builtin(__builtin_source_location)
#error missing builtin
#endif

static_assert(__is_same(int, int));
static_assert(!__is_same(int, const int));
static_assert(!__is_same(int, long));

static_assert(__is_aggregate(DerivedAgg));
static_assert(!__is_aggregate(NonAgg));

static_assert(__is_convertible(int, double));
static_assert(__is_convertible(DerivedAgg*, Base*));
static_assert(!__is_convertible(Base*, DerivedAgg*));
static_assert(__is_convertible(void, void));
static_assert(!__is_convertible(void, int));
static_assert(__is_nothrow_convertible(int, double));

static_assert(__is_constructible(NonAgg));
static_assert(__is_constructible(NonAgg, int));
static_assert(__is_nothrow_constructible(NonAgg, int));
static_assert(!__is_constructible(void));

static_assert(__is_assignable(int&, int));
static_assert(!__is_assignable(const int&, int));
static_assert(!__is_assignable(int, int));
static_assert(__is_nothrow_assignable(int&, double));
static_assert(!__is_assignable(DelAssign&, const DelAssign&));

static_assert(__is_destructible(int));
static_assert(__is_destructible(DerivedAgg));
static_assert(!__is_destructible(void));
static_assert(__is_nothrow_destructible(int));
static_assert(!__is_nothrow_destructible(ThrowDtor));

static_assert(__reference_binds_to_temporary(const double&, int));
static_assert(!__reference_binds_to_temporary(const int&, int));

constexpr int testBuiltins(int x) {
    int v = 42;
    int* p = __builtin_launder(&v);
    __builtin_assume(x >= 0);
    const int c = __builtin_constant_p(1 + 2);
    const void* loc = __builtin_source_location();
    return *p + c + (loc == nullptr ? 0 : 1);
}

static_assert(testBuiltins(5) == 43);

int main() {
    return testBuiltins(1);
}
)";
        const auto trRes            = compileHosted(traitsSrc);
        COMPILER_EXPECT_TRUE(trRes.success);
        COMPILER_EXPECT_EQ(runElf(trRes.elfBytes, "p14a_traits_builtins"), 43);
    }

    // Group 14B: Wave 14B self-host conformance regressions.
    {
        auto compileObj = [](const std::string& src) {
            compiler::driver::CompileOptions opts;
            opts.mode         = compiler::target::TargetMode::HostedUserspace;
            opts.outputKind   = compiler::x64::ELFOutputKind::RelocatableObject;
            opts.targetTriple = "x86_64-unknown-linux-gnu";
            opts.optLevel     = compiler::target::OptLevel::O1;
            opts.includeDirs.push_back(std::filesystem::path(COMPILER_TEST_STDLIB_DIR).string());
            return compiler::driver::CompilerDriver::compileSource(src, opts);
        };

        // 1. Void return of void expression, enum ADL operators, unscoped enum type,
        //    most-vexing-parse disambiguation, switch on reference, and implicit copy cast.
        const std::string core14bSrc = R"(
namespace flags_ns {
enum class Perm : unsigned {
    none = 0u,
    read = 1u,
    write = 2u
};
constexpr Perm operator|(Perm a, Perm b) noexcept
{
    return static_cast<Perm>(static_cast<unsigned>(a) | static_cast<unsigned>(b));
}
constexpr Perm operator~(Perm a) noexcept
{
    return static_cast<Perm>(~static_cast<unsigned>(a));
}
constexpr Perm& operator|=(Perm& a, Perm b) noexcept
{
    a = a | b;
    return a;
}
}

enum UnscopedFmt { fmt_a = 1, fmt_b = 2 };
constexpr int takeFmt(UnscopedFmt f) { return static_cast<int>(f); }

struct PathLike {
    int code;
    constexpr PathLike(int c, UnscopedFmt f = fmt_a) : code(c + static_cast<int>(f)) {}
};

struct Agg {
    int x;
    int y;
};

struct ios_tag {
    static constexpr int bin = 7;
};

struct Reader {
    int v;
    Reader(const PathLike& p, int mode) : v(p.code + mode) {}
};

void sinkVoid(int& out, int v) { out = v; }
void forwardVoid(int& out, int v) { return sinkVoid(out, v); }

const char& refChar(const char* s) { return s[0]; }
int switchOnRef(const char* s) {
    switch (refChar(s)) {
    case 'n':
        return 10;
    default:
        return 20;
    }
}

namespace adl_rng {
struct Range { int n; };
struct Iter {
    int cur;
    int operator*() const { return cur; }
    Iter& operator++() { ++cur; return *this; }
    bool operator!=(const Iter& other) const { return cur != other.cur; }
};
inline Iter begin(Range r) { (void)r; return Iter { 1 }; }
inline Iter end(Range r) { return Iter { r.n + 1 }; }
}

template <typename T>
struct AliasBox {
    int val;
};
template <typename T>
using IntBoxAlias = AliasBox<T>;
template <typename T>
int unwrapAlias(const IntBoxAlias<T>& b) { return b.val; }

namespace rel_outer {
namespace inner {
template <typename A, typename B>
struct PairWrap {};
}
template <typename T, typename U>
struct MatchTrait { static constexpr int value = 0; };
template <typename A, typename B, typename C, typename D>
struct MatchTrait<inner::PairWrap<A, B>, inner::PairWrap<C, D>> { static constexpr int value = 42; };
}
static_assert(rel_outer::MatchTrait<rel_outer::inner::PairWrap<int, char>, rel_outer::inner::PairWrap<long, bool>>::value == 42);

struct S {};
template <typename T>
int constRefPtr(const T& x) { return x == nullptr ? 0 : 1; }

struct MultiArg {
    int sum;
    MultiArg(int a, int b) : sum(a + b) {}
};
int acceptMulti(const MultiArg& m) { return m.sum; }

int main() {
    int out = 0;
    forwardVoid(out, 5);

    flags_ns::Perm p = flags_ns::Perm::read | flags_ns::Perm::write;
    p |= flags_ns::Perm::none;
    const flags_ns::Perm inv = ~p;
    (void)inv;

    auto pl = PathLike(10);
    const int fmtVal = takeFmt(fmt_b);

    const PathLike path(3);
    Reader r(path, ios_tag::bin);

    int rngSum = 0;
    adl_rng::Range rg { 4 };
    for (int x : rg) {
        rngSum += x;
    }

    const int sw = switchOnRef("n");
    const S* sp = nullptr;
    const int cp = constRefPtr(sp);
    const int al = unwrapAlias(AliasBox<int> { 7 });
    const int ma = acceptMulti({ 8, 9 });
    const Agg a1 { 2, 3 };
    const Agg a2 = Agg(a1);

    return out + static_cast<int>(p) + pl.code + fmtVal + r.v + rngSum + sw + cp + al + ma + a2.x + a2.y;
}
)";
        const auto core14bRes        = compileHosted(core14bSrc);
        COMPILER_EXPECT_TRUE(core14bRes.success);
        COMPILER_EXPECT_EQ(
            runElf(core14bRes.elfBytes, "p14b_core"), 5 + 3 + 11 + 2 + 11 + 10 + 10 + 0 + 7 + 17 + 2 + 3);

        // 2. Stdlib integration: <chrono>, <functional>, <queue>, <vector>, <algorithm>, <sstream>, <charconv>,
        // <type_traits>.
        const std::string stdlib14bSrc = R"(
#include <algorithm>
#include <charconv>
#include <chrono>
#include <functional>
#include <queue>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

static_assert(std::ratio<1, 1>::num == 1);
static_assert(std::is_same_v<std::common_type_t<int, double>, double>);

template <typename F>
int takeVec(const std::vector<int>& v, F&& fn) { return fn(static_cast<int>(v.size())); }

int checkStdlib() {
    auto d = std::chrono::seconds(1) + std::chrono::nanoseconds(2);
    auto tp = std::chrono::system_clock::now();
    (void)d;
    (void)tp;

    int captured = 0;
    std::function<void(int)> fv = [&](int x) -> int {
        captured = x;
        return x;
    };
    fv(7);

    std::queue<std::pair<std::string, int>> q;
    q.push({ std::string("k"), 1 });

    struct Item { int id; };
    std::vector<Item*> ptrs;
    const Item* target = nullptr;
    ptrs.erase(std::remove(ptrs.begin(), ptrs.end(), target), ptrs.end());

    std::vector<int> nums;
    const int vs = takeVec(nums, [](int n) { return n; });

    char buf[32] {};
    auto tc = std::to_chars(buf, buf + 32, 42);
    (void)tc;

    std::ostringstream oss;
    oss << captured;
    return vs + static_cast<int>(oss.str().size());
}
)";
        const auto stdlib14bRes        = compileObj(stdlib14bSrc);
        COMPILER_EXPECT_TRUE(stdlib14bRes.success);
    }

    // Group 15: Compiler ICE regression tests (type-trait recursion, concept cycles/CWG 2369, structural NTTP).
    {
        auto compileObj = [](const std::string& src) {
            compiler::driver::CompileOptions opts;
            opts.mode         = compiler::target::TargetMode::HostedUserspace;
            opts.outputKind   = compiler::x64::ELFOutputKind::RelocatableObject;
            opts.targetTriple = "x86_64-unknown-linux-gnu";
            opts.optLevel     = compiler::target::OptLevel::O1;
            opts.systemIncludeDirs.push_back(std::filesystem::path(COMPILER_TEST_STDLIB_DIR).string());
            return compiler::driver::CompilerDriver::compileSource(src, opts);
        };

        // 1. atomic_ref-like struct with explicit ctor, noexcept copy ctor, deleted copy assign, and conversion op.
        const std::string atomicRefTraitSrc = R"(
#include <type_traits>

template <class T>
struct AtomicRefLike {
    T* ptr;
    explicit AtomicRefLike(T& v) noexcept : ptr(&v) {}
    AtomicRefLike(const AtomicRefLike& o) noexcept : ptr(o.ptr) {}
    AtomicRefLike& operator=(const AtomicRefLike&) = delete;
    operator T() const noexcept { return *ptr; }
};

static_assert(!std::is_convertible_v<int, AtomicRefLike<int>>);
static_assert(std::is_constructible_v<AtomicRefLike<int>, int&>);
static_assert(std::is_nothrow_copy_constructible_v<AtomicRefLike<int>>);
static_assert(!std::is_copy_assignable_v<AtomicRefLike<int>>);

int main() {
    int x = 5;
    AtomicRefLike<int> r(x);
    return static_cast<int>(r) - 5;
}
)";
        const auto arRes                    = compileObj(atomicRefTraitSrc);
        COMPILER_EXPECT_TRUE(arRes.success);

        // 2. CWG 2369 non-dependent parameter check before constraint evaluation (concepts-nondep4 pattern).
        const std::string nondepConstraintSrc = R"(
struct foo_tag {};
struct bar_tag {};

template <class T>
concept fooable = requires(T it) { invoke_tag(foo_tag{}, it); };

template <class T>
void invoke_tag(foo_tag, T) {}

template <class T>
void invoke_tag(bar_tag, T) requires fooable<T> {}

int main() {
    invoke_tag(foo_tag{}, 0);
    invoke_tag(bar_tag{}, 0);
    return 0;
}
)";
        const auto ndRes                      = compileHosted(nondepConstraintSrc);
        COMPILER_EXPECT_TRUE(ndRes.success);
        COMPILER_EXPECT_EQ(runElf(ndRes.elfBytes, "concepts_nondep4"), 0);

        // 3. Direct cyclic concept satisfaction (concepts-recursive-sat2 pattern) must fail cleanly without crash.
        const std::string cyclicConceptSrc = R"(
template <typename T>
concept SelfFoo = requires(T t) { self_foo(t); };

template <SelfFoo T>
void self_foo(T) {}

void test() {
    struct S {} s;
    self_foo(s);
}
)";
        const auto cycRes                  = compileObj(cyclicConceptSrc);
        COMPILER_EXPECT_TRUE(!cycRes.success);

        // 4. Unbounded recursive concept satisfaction depth (concepts-recursive-sat1 pattern) must fail cleanly.
        const std::string deepConceptSrc = R"(
template <int N, typename T>
concept DeepFoo = requires(T t) { deep_foo<N + 1>(t); };

struct DS {};

template <int N, typename T>
    requires DeepFoo<N, T>
int deep_foo(T t) {
    return deep_foo<N + 1>(t);
}

int main() {
    return deep_foo<1>(DS{});
}
)";
        const auto deepRes               = compileObj(deepConceptSrc);
        COMPILER_EXPECT_TRUE(!deepRes.success);

        // 5. Structural class NTTP containing an array of null member pointers (nontype-class16 pattern).
        const std::string nttpMemberPtrArrSrc = R"(
struct A { int i; };
typedef int A::*pam_t;
struct B { pam_t a[2]; };
template <B x>
struct C {
    static constexpr B b = x;
};
using X__ = C<B{}>;
const B val = X__::b;
)";
        const auto nttpRes                    = compileObj(nttpMemberPtrArrSrc);
        COMPILER_EXPECT_TRUE(nttpRes.success || !nttpRes.diagnostics.empty());

        // 6. shared_ptr<int[8]> / pointer-to-array assignment (HIRExpr lowerExpr ICE regression).
        const std::string sharedPtrArrSrc = R"(
#include <memory>

void test_shared_ptr_array() {
    std::shared_ptr<int[8]> p1;
    std::shared_ptr<int[]> p2;
    (void)p1.use_count();
    (void)p1.get();
    (void)p2.use_count();
    (void)p2.get();
}
)";
        const auto spRes                  = compileObj(sharedPtrArrSrc);
        COMPILER_EXPECT_TRUE(spRes.success);
    }

    // [temp.constr.atomic] An incomplete class cannot supply a later member alias.
    {
        const auto result = compileHosted(R"(
template<class T> concept Labelled = requires { typename T::label; };
template<Labelled T> long rank();
template<class T> char rank();
struct Item;
static_assert(sizeof(rank<Item>()) == 1);
struct Item { typedef int label; };
int main() { return 0; }
)");
        COMPILER_EXPECT_TRUE(result.success);
    }

    // [temp.dep.type] Resolve a nested type after its enclosing typedef.
    COMPILER_EXPECT_TRUE(compileHosted(R"(
#include <vector>
template<class T> struct Box {
 typedef typename std::vector<T> nested;
 typedef typename nested::value_type value_type;
};
static_assert(std::is_same_v<Box<int>::value_type, int>);
int main(){return 0;}
)")
            .success);
    // [basic.types.general] An object definition requires a complete type.
    {
        const std::string pending = "template<class T> struct Pending; ";
        COMPILER_EXPECT_TRUE(!compileHosted(pending + "int main() { Pending<int> item; return 0; }").success);
        COMPILER_EXPECT_TRUE(
            compileHosted(pending + "int main() { Pending<int>* p = nullptr; return p != nullptr; }").success);
    }
    // ISO/IEC 14882:2024 [expr.prim.req], [expr.new], [temp.param], [dcl.spec.auto], [dcl.type.decltype].
    COMPILER_EXPECT_TRUE(compileHosted(R"(
struct Denied { Denied() = delete; };
struct Defaults { Defaults(int i = 8) {} };
struct Good {};
template<class T> concept CanAllocate = requires { new T; };
template<class T> concept CanAllocateMany = requires { new T[2]; };
template<class T> requires CanAllocate<T> constexpr int score(T*) { return 2; }
template<class T> constexpr int score(T*) { return 1; }
static_assert(CanAllocate<Good> && CanAllocateMany<Good>);
static_assert(!CanAllocate<Denied>);
static_assert(!CanAllocateMany<Denied>);
static_assert(CanAllocateMany<Defaults>);
static_assert(score(static_cast<Denied*>(nullptr)) == 1);
int main() { return 0; }
)")
            .success);
    COMPILER_EXPECT_TRUE(compileHosted(R"(
template<class T, class U = T> concept Identical = __is_same(T, U);
static_assert(Identical<int>);
static_assert(!Identical<int, unsigned>);
int main() { return 0; }
)")
            .success);
    COMPILER_EXPECT_TRUE(compileHosted(R"(
struct Pending { static auto value(); };
struct Good { static int value(); };
template<class T> concept HasValue = requires { T::value(); };
static_assert(HasValue<Good>);
static_assert(!HasValue<Pending>);
int main(){return 0;}
)")
            .success);
    COMPILER_EXPECT_TRUE(!compileHosted(R"(
template<class T> requires false void reject(T);
int main(){ using Result = decltype(reject(3)); }
)")
            .success);
    // [temp.variadic] The empty conjunction holds, but a void local parameter invalidates a non-empty fold.
    {
        const std::string folded = R"(
template<class... Ts> requires (requires(Ts arg) { true; } && ...)
constexpr bool valid() { return true; }
static_assert(valid<>());
static_assert(valid<long, int>());
)";
        COMPILER_EXPECT_TRUE(compileHosted(folded + "int main() { return 0; }").success);
        COMPILER_EXPECT_TRUE(!compileHosted(folded + "int main() { return valid<long, void>(); }").success);
    }
    return 0;
}
