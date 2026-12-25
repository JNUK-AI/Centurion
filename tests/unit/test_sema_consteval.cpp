/**
 * @file test_sema_consteval.cpp
 * @brief TDD unit and ELF64 execution tests for Stage 3 Milestone 3.4 ConstEvalVM.
 * @verifies REQ-CPP23-7.7-01
 * @verifies REQ-CPP23-15-02
 * @verifies REQ-CPP23-7.7-02
 * @verifies REQ-CPP23-7.7-03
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
 * @brief Compile a C++23 source string into a hosted x86-64 ELF64 executable.
 * @param src Source code text.
 * @return CompileResult from CompilerDriver.
 */
compiler::driver::CompileResult compileHosted(const std::string& src)
{
    compiler::driver::CompileOptions opts;
    opts.mode         = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple = "x86_64-unknown-linux-gnu";
    opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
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
        = std::filesystem::temp_directory_path() / ("ccc_m34_" + tag + "_" + std::to_string(getpid()));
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
 * @brief Exercise APValue object-model evaluation, UB trapping, virtual dispatch, and C++23 constexpr constructs.
 * @return Zero on test suite success.
 */
int main()
{
    // Group 1: IEEE-754 floats, structs, union active members, arrays, pointers, and pointer-to-member.
    {
        const std::string objModelSrc = R"(
struct Vec2 {
    double x;
    double y;
    constexpr Vec2(double ax, double ay) : x(ax), y(ay) {}
    constexpr double dot(const Vec2& other) const {
        return x * other.x + y * other.y;
    }
};

union VariantVal {
    int i;
    double d;
};

consteval int testObjectModel() {
    Vec2 a(1.5, 2.5);
    Vec2 b(4.0, 2.0);
    double d = a.dot(b); // 6.0 + 5.0 = 11.0

    VariantVal u { 7 };
    int first = u.i;
    u.d = 3.5;
    int second = static_cast<int>(u.d * 2.0); // 7

    int arr[5] { 10, 20, 30 };
    int* p = arr;
    *(p + 3) = 40;
    int diff = static_cast<int>((arr + 5) - p); // 5

    int Vec2::* mp = nullptr;
    (void)mp;
    double Vec2::* mx = &Vec2::x;
    double Vec2::* my = &Vec2::y;
    double pxVal = a.*mx;
    Vec2* pb = &b;
    double pyVal = pb->*my;
    if (mx == my) {
        return 0;
    }
    return static_cast<int>(d + pxVal + pyVal) + first + second + diff + arr[3] + arr[4];
}

static_assert(testObjectModel() == 73, "object model evaluation failed");

int main() {
    constexpr int k = testObjectModel();
    return k;
}
)";
        const auto res                = compileHosted(objModelSrc);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "objmodel"), 73);
    }

    // Group 2: Virtual dispatch and transient constexpr new/delete + negative lifetime checks.
    {
        const std::string virtNewSrc = R"(
struct BaseOp {
    int baseVal;
    constexpr BaseOp(int b) : baseVal(b) {}
    constexpr virtual ~BaseOp() = default;
    constexpr virtual int eval(int x) const { return baseVal + x; }
};

struct MulOp : BaseOp {
    int factor;
    constexpr MulOp(int b, int f) : BaseOp(b), factor(f) {}
    constexpr int eval(int x) const override { return baseVal + x * factor; }
};

constexpr int evalPoly(int k) {
    MulOp m(5, 3);
    BaseOp* bp = &m;
    int r1 = bp->eval(4); // 5 + 12 = 17

    BaseOp* dyn = new MulOp(2, 6);
    int r2 = dyn->eval(3); // 2 + 18 = 20
    delete dyn;

    int* buf = new int[k];
    for (int i = 0; i < k; ++i) {
        buf[i] = (i + 1) * 2;
    }
    int sum = 0;
    for (int i = 0; i < k; ++i) {
        sum += buf[i];
    }
    delete[] buf;
    return r1 + r2 + sum;
}

static_assert(evalPoly(4) == 57, "virtual + heap eval failed");

int main() {
    return evalPoly(4);
}
)";
        const auto res               = compileHosted(virtNewSrc);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "virt_new"), 57);

        const std::string leakSrc = R"(
constexpr int leak() {
    int* p = new int(5);
    return *p;
}
static_assert(leak() == 5, "should fail due to leak");
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(leakSrc).success);

        const std::string mismatchDelSrc = R"(
constexpr int badDel() {
    int* p = new int[3];
    delete p;
    return 1;
}
static_assert(badDel() == 1, "delete[] vs delete mismatch");
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(mismatchDelSrc).success);

        const std::string doubleFreeSrc = R"(
constexpr int dblFree() {
    int* p = new int(2);
    delete p;
    delete p;
    return 1;
}
static_assert(dblFree() == 1, "double delete");
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(doubleFreeSrc).success);

        const std::string escapingPtrSrc = R"(
constexpr int* dangling() {
    int local = 9;
    return &local;
}
constexpr int* gp = dangling();
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(escapingPtrSrc).success);
    }

    // Group 3: constexpr std::vector<int> and constexpr std::string.
    {
        const std::string containersSrc = R"(
#include <string>
#include <vector>

consteval int sumVectorAndString() {
    std::vector<int> v;
    v.push_back(10);
    v.push_back(20);
    v.push_back(30);
    v[1] = 25;
    int vSum = 0;
    for (int x : v) {
        vSum += x;
    }

    std::string s("posix");
    s += "os";
    s.push_back('!');
    std::string sub = s.substr(5UL, 2UL);
    int bonus = (sub == "os" && s.size() == 8UL) ? 12 : 0;
    return vSum + bonus; // (10 + 25 + 30) + 12 = 77
}

static_assert(sumVectorAndString() == 77, "constexpr containers failed");

int main() {
    return sumVectorAndString();
}
)";
        const auto res                  = compileHosted(containersSrc);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "containers"), 77);
    }

    // Group 4: if constexpr, if [!] consteval (P1938), constinit, P2564 escalation, P2242 rules.
    {
        const std::string cpp23ConstSrc = R"(
constinit int gCounter = 21;

consteval int addImm(int x) {
    return x + 10;
}

consteval double scaleDouble(double d) {
    return d * 2.5;
}

template <typename T>
constexpr int p2564Escalate(T x) {
    return addImm(x);
}

constexpr int branchSelect(int x) {
    if consteval {
        return addImm(x);
    } else {
        return x + 1;
    }
}

constexpr int notConstevalBranch(int x) {
    if not consteval {
        return x + 2;
    } else {
        return addImm(x);
    }
}

constexpr int unreachedNonLit(int x) {
    if (!x) {
        return 6;
    }
    goto done;
    static int sVar = 1;
done:
    return sVar + 1;
}

template <typename T>
constexpr int ifConstexprDiscard() {
    if constexpr (sizeof(T) == 4) {
        return 5;
    } else {
        T bad;
        return bad.nonexistent_member();
    }
}

static_assert(branchSelect(5) == 15, "if consteval true");
static_assert(notConstevalBranch(5) == 15, "if not consteval else immediate");
static_assert(unreachedNonLit(0) == 6, "P2242 unreached non-literal path ok");
static_assert(ifConstexprDiscard<int>() == 5, "if constexpr suppressed discarded branch");
static_assert(p2564Escalate(7) == 17, "P2564 escalated template callable at compile time");

int main() {
    static constinit int sLocal = 9;
    int runtimeArg = 4;
    int r1 = branchSelect(runtimeArg); // runtime else: 5
    int r2 = notConstevalBranch(runtimeArg); // runtime then: 6
    int r3 = p2564Escalate(3); // constant arg allowed after escalation: 13
    int r4 = static_cast<int>(scaleDouble(4.0)); // consteval float folding: 10
    return gCounter + sLocal + r1 + r2 + r3 + r4; // 21 + 9 + 5 + 6 + 13 + 10 = 64
}
)";
        const auto res                  = compileHosted(cpp23ConstSrc);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "cpp23_const"), 64);

        const std::string badEscalateRuntimeSrc = R"(
consteval int addImm(int x) { return x + 1; }
template <typename T>
constexpr int p2564Escalate(T x) { return addImm(x); }
int main() {
    int y = 5;
    return p2564Escalate(y);
}
)";
        COMPILER_EXPECT_TRUE(!compileHosted(badEscalateRuntimeSrc).success);

        const std::string badConstinitSrc = R"(
int rt() { return 3; }
constinit int g = rt();
int main() { return g; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(badConstinitSrc).success);

        const std::string badLocalConstinitSrc = R"(
int main() {
    constinit int x = 4;
    return x;
}
)";
        COMPILER_EXPECT_TRUE(!compileHosted(badLocalConstinitSrc).success);

        const std::string badIfConstevalSyntaxSrc = R"(
constexpr int f() {
    if consteval (true) {}
    else return 1;
    return 0;
}
int main() { return f(); }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(badIfConstevalSyntaxSrc).success);
    }

    // Group 5: ISO §7.7 undefined behavior trapping in constant evaluation.
    {
        const std::string signedOvSrc = R"(
constexpr int ov() {
    int x = 2147483647;
    return x + 1;
}
static_assert(ov() > 0, "signed overflow must fail");
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(signedOvSrc).success);

        const std::string divZeroSrc = R"(
constexpr int dz() { return 10 / 0; }
static_assert(dz() == 0, "div by zero must fail");
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(divZeroSrc).success);

        const std::string shiftUbSrc = R"(
constexpr int sh() { return 1 << 40; }
static_assert(sh() == 0, "shift >= width must fail");
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(shiftUbSrc).success);

        const std::string oobDerefSrc = R"(
constexpr int oob() {
    int a[3] { 1, 2, 3 };
    int* p = a + 3;
    return *p;
}
static_assert(oob() == 0, "one-past-end deref must fail");
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(oobDerefSrc).success);

        const std::string nullDerefSrc = R"(
constexpr int nd() {
    int* p = nullptr;
    return *p;
}
static_assert(nd() == 0, "null deref must fail");
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(nullDerefSrc).success);

        const std::string uninitReadSrc = R"(
constexpr int uninit() {
    int x;
    return x;
}
static_assert(uninit() == 0, "uninit read must fail");
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(uninitReadSrc).success);

        const std::string inactiveUnionSrc = R"(
union U { int a; double b; };
constexpr int badU() {
    U u { 5 };
    return static_cast<int>(u.b);
}
static_assert(badU() == 5, "inactive union member read must fail");
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(inactiveUnionSrc).success);

        const std::string constMutSrc = R"(
constexpr int mutC() {
    const int x = 4;
    const int* pc = &x;
    int* pm = const_cast<int*>(pc);
    *pm = 9;
    return x;
}
static_assert(mutC() == 9, "const mutation must fail");
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(constMutSrc).success);
    }

    // Group 6 (REQ-CPP23-15-02): Compiler intrinsics for C++23 stdlib.
    {
        const std::string intrinsicsSrc = R"(
#include <source_location>
#include <type_traits>
#include <utility>

static_assert(CENTURION_STDLIB_HAS_BUILTIN_ADDRESSOF == 1);
static_assert(CENTURION_STDLIB_HAS_TYPE_BUILTINS == 1);

constexpr int pickConst() {
    if (__builtin_is_constant_evaluated()) {
        return 10;
    }
    return 3;
}
static_assert(pickConst() == 10);

struct NoAddr {
    int v;
    NoAddr* operator&() = delete;
};

constexpr int testAddrConst() {
    NoAddr a { 7 };
    NoAddr* p = __builtin_addressof(a);
    return p->v;
}
static_assert(testAddrConst() == 7);

enum class SmallEnum : unsigned short { Zero = 0, Nine = 9 };
enum SignedByte : signed char { Neg = -1 };
static_assert(std::is_same_v<__underlying_type(SmallEnum), unsigned short>);
static_assert(std::is_same_v<__underlying_type(SignedByte), signed char>);
static_assert(sizeof(__underlying_type(SmallEnum)) == 2);
static_assert(sizeof(std::underlying_type_t<SmallEnum>) == 2);

struct Pod { int x; int y; };
struct Pad { char c; int i; };
struct NonTrivial {
    int x;
    NonTrivial() : x(1) { }
    ~NonTrivial() { }
};
struct BaseStd { int a; };
struct DerStd : BaseStd { };

static_assert(__is_trivially_destructible(int));
static_assert(__is_trivially_destructible(Pod));
static_assert(!__is_trivially_destructible(NonTrivial));
static_assert(__is_trivially_constructible(Pod));
static_assert(__is_trivially_constructible(Pod, const Pod&));
static_assert(!__is_trivially_constructible(NonTrivial));
static_assert(__is_trivially_assignable(int&, int));
static_assert(!__is_trivially_assignable(const int&, int));
static_assert(__has_unique_object_representations(int));
static_assert(__has_unique_object_representations(Pod));
static_assert(!__has_unique_object_representations(double));
static_assert(!__has_unique_object_representations(Pad));
static_assert(__is_layout_compatible(int, int));
static_assert(!__is_layout_compatible(int, double));
static_assert(__is_pointer_interconvertible_base_of(BaseStd, DerStd));
static_assert(__builtin_is_implicit_lifetime(Pod));
static_assert(!__builtin_is_implicit_lifetime(NonTrivial));
static_assert(__reference_constructs_from_temporary(const double&, int));
static_assert(__reference_converts_from_temporary(const double&, int));
static_assert(!__reference_constructs_from_temporary(const int&, int&));
static_assert(!__is_function(int));

constexpr unsigned int constLine() {
    auto loc = std::source_location::current();
    return loc.line();
}
static_assert(constLine() > 0u);

int pickReachable(int k) {
    switch (k) {
    case 1:
        return 0;
    default:
        __builtin_unreachable();
    }
}

int pickStdReachable(int k) {
    if (k == 1) {
        return 0;
    }
    std::unreachable();
}

int main() {
    int rt = pickConst(); // 3
    NoAddr a { 5 };
    NoAddr* p = __builtin_addressof(a);
    int under = static_cast<int>(std::to_underlying(SmallEnum::Nine)); // 9
    auto loc = std::source_location::current();
    int locOk = (loc.line() > 0u && loc.file_name()[0] != '\0' && loc.function_name()[0] != '\0') ? 10 : 0;
    int unreachOk = pickReachable(1) + pickStdReachable(1);
    // 3 + 5 + 9 + 10 + 0 = 27.
    return rt + p->v + under + locOk + unreachOk;
}
)";
        const auto res                  = compileHosted(intrinsicsSrc);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "phase6_intrinsics"), 27);
    }

    // Group 7 (REQ-CPP23-7.7-02): std::is_constant_evaluated(), P2647R1 static constexpr local, and constexpr goto.
    {
        const std::string src = R"(
#include <type_traits>

constexpr int pickStdCE(int x) {
    if (std::is_constant_evaluated()) {
        return x + 100;
    }
    return x + 1;
}

constexpr int staticConstTable(int idx) {
    static constexpr int table[3] = { 10, 20, 30 };
    return table[idx];
}

constexpr int gotoSum(int n) {
    int s = 0;
    int i = 0;
loop:
    if (i >= n) {
        goto done;
    }
    s += i;
    ++i;
    goto loop;
done:
    return s;
}

static_assert(pickStdCE(5) == 105);
static_assert(staticConstTable(2) == 30);
static_assert(gotoSum(5) == 10);

int main() {
    int rt = pickStdCE(5); // 6
    int t = staticConstTable(1); // 20
    int g = gotoSum(4); // 6
    return rt + t + g; // 32
}
)";
        const auto res        = compileHosted(src);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "phase7_consteval"), 32);

        const std::string badMutableStatic = R"(
constexpr int badStatic() {
    static int counter = 0;
    return counter;
}
static_assert(badStatic() == 0);
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(badMutableStatic).success);
    }

    // Group 8 (REQ-CPP23-7.7-03): constinit, transient constexpr heap, explicit dtor + placement new,
    // constexpr std::vector and std::string, dynamic_cast, typeid, and if consteval.
    {
        const std::string src = R"(
#include <memory>
#include <string>
#include <typeinfo>
#include <vector>

constinit int gZeroInit;
constinit int gMutableInit = 4;
const constinit int gConstInit = 6;

consteval int ceOnly(int x) {
    return x * 2;
}

constexpr int pickConsteval(int x) {
    if consteval {
        return ceOnly(x);
    } else {
        return x + 1;
    }
}

constexpr int testHeapAndContainers() {
    int* p = static_cast<int*>(::operator new(sizeof(int) * 2));
    p[0] = 3;
    p[1] = 5;
    int rawSum = p[0] + p[1];
    ::operator delete(p);

    std::vector<int> v;
    v.push_back(4);
    v.push_back(6);
    int vecSum = v[0] + v[1];

    std::string s("hi");
    s.push_back('!');
    return rawSum + vecSum + static_cast<int>(s.size());
}

struct P15BaseA {
    virtual ~P15BaseA() = default;
};
struct P15BaseB {
    virtual ~P15BaseB() = default;
};
struct P15Derived : P15BaseA, P15BaseB { };
struct P15NonPoly {
    int v;
};

constexpr bool testDynCastAndTypeid() {
    P15Derived d;
    P15BaseA* pa = &d;
    P15BaseB* pb = dynamic_cast<P15BaseB*>(pa);
    P15BaseA& ra = d;
    P15BaseB& rb = dynamic_cast<P15BaseB&>(ra);
    (void)rb;
    bool ok = (pb != nullptr);
    ok = ok && (&typeid(P15Derived) == &typeid(P15Derived));
    ok = ok && (&typeid(P15BaseB) != &typeid(P15Derived));
    P15NonPoly np { 1 };
    (void)typeid(ok = true, np);
    return ok;
}

struct P15Life {
    int x;
    constexpr P15Life(int v) : x(v) { }
    constexpr ~P15Life() { }
};

constexpr int testExplicitDtorAndPlacement() {
    P15Life obj(2);
    obj.~P15Life();
    ::new (&obj) P15Life(9);
    return obj.x;
}

constexpr int testUnreachedAsm() {
    if (!__builtin_is_constant_evaluated()) {
        asm("");
    }
    return 4;
}

struct P15BaseTI {
    const std::type_info& ti = typeid(*this);
};
struct P15DerTI : P15BaseTI { };

constexpr P15BaseTI gTiB;
constexpr P15DerTI gTiD;

consteval int p15Id(int v) {
    return v;
}
template <typename T>
constexpr T p15Esc(T v) {
    auto p = &p15Id;
    (void)p;
    return v;
}

static_assert(pickConsteval(5) == 10);
static_assert(testHeapAndContainers() == 21);
static_assert(testDynCastAndTypeid());
static_assert(testExplicitDtorAndPlacement() == 9);
static_assert(testUnreachedAsm() == 4);
static_assert(&gTiB.ti == &typeid(P15BaseTI));
static_assert(&gTiD.ti == &typeid(P15BaseTI));
static_assert(p15Esc(7) == 7);

int main() {
    gZeroInit = 1;
    gMutableInit += gZeroInit + gConstInit; // 11
    int rt = pickConsteval(5); // 6
    int h = testHeapAndContainers(); // 21
    int l = testExplicitDtorAndPlacement(); // 9
    // 11 + 6 + 21 + 9 = 47.
    return gMutableInit + rt + h + l;
}
)";
        const auto res        = compileHosted(src);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "phase15_consteval"), 47);

        const std::string badLeak = R"(
constexpr int leak() {
    int* p = static_cast<int*>(::operator new(sizeof(int)));
    *p = 1;
    return *p;
}
static_assert(leak() == 1);
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(badLeak).success);

        const std::string badDoubleFree = R"(
constexpr int dbl() {
    int* p = static_cast<int*>(::operator new(sizeof(int)));
    ::operator delete(p);
    ::operator delete(p);
    return 0;
}
static_assert(dbl() == 0);
int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(badDoubleFree).success);

        const std::string badConstinitDyn = R"(
int dynFn() { return 1; }
constinit int g = dynFn();
int main() { return g; }
)";
        COMPILER_EXPECT_TRUE(!compileHosted(badConstinitDyn).success);

        const std::string badConstinitAuto = R"(
int main() {
    constinit int x = 1;
    return x;
}
)";
        COMPILER_EXPECT_TRUE(!compileHosted(badConstinitAuto).success);

        const std::string badEscRuntime = R"(
consteval int p15Id(int v) {
    return v;
}
template <typename T>
constexpr T p15Esc(T v) {
    auto p = &p15Id;
    (void)p;
    return v;
}
int badEsc(int x) {
    return p15Esc(x);
}
int main() {
    return badEsc(1);
}
)";
        COMPILER_EXPECT_TRUE(!compileHosted(badEscRuntime).success);
    }

    // Wave 2: Virtual PMF dispatch, multi-dim arrays, global dynamic_cast, new/delete arrays, inherited constexpr ctor,
    // consteval default args.
    {
        const std::string wave2ConstEvalSrc = R"(
struct X1 {
    virtual int f() const = 0;
};
struct X2 : public X1 {
    constexpr virtual int f() const { return 2; }
};
struct X3 : public X2 {
    virtual int f() const { return 3; }
};
struct X4 : public X3 {
    constexpr virtual int f() const { return 4; }
};
constexpr int (X1::*pf)() const = &X1::f;
constexpr X2 x2;
constexpr X1 const& r2 = x2;
constexpr X1 const* p2 = &x2;
constexpr X4 x4;
constexpr X1 const* p4 = &x4;
static_assert(x2.f() == 2);
static_assert((x2.*pf)() == 2);
static_assert((r2.*pf)() == 2);
static_assert((p2->*pf)() == 2);
static_assert((x4.*pf)() == 4);
static_assert((p4->*pf)() == 4);

struct AX { constexpr virtual int f() const { return 1; } };
struct AY : public AX { constexpr virtual int f() const { return 2; } };
constexpr AX aa[2][1][3];
constexpr AY ab[3][4];
static_assert(aa[1][0][1].f() == 1);
static_assert(ab[2][3].f() == 2);

struct DB { virtual void baz() {} };
struct DD : DB {};
constexpr DD dd;
constexpr DB db;
constexpr DB* b1 = const_cast<DB*>(&db);
constexpr DB* b2 = const_cast<DD*>(&dd);
static_assert(dynamic_cast<DD*>(b1) == nullptr);
static_assert(dynamic_cast<DD*>(b2) == &dd);
static_assert(&dynamic_cast<DD&>(*b2) == &dd);

struct NS {
    constexpr NS() : s(5) {}
    constexpr NS(int x) : s(x) {}
    int s;
};
constexpr bool testNew() {
    int r = 0;
    NS* p = new NS();
    p->s += 3;
    r += p->s;
    delete p;
    int* q = new int;
    *q = 25;
    r += *q;
    delete q;
    int* arr = new int[5]{1, 2, 3, 4, 5};
    r += arr[0] + arr[4];
    delete[] arr;
    NS* sarr = new NS[3]{11, 13, 15};
    r += sarr[0].s + sarr[2].s;
    delete[] sarr;
    return r == (8 + 25 + 6 + 26);
}
static_assert(testNew());

struct Empty {};
struct InhFoo {
    [[no_unique_address]] Empty x;
    constexpr InhFoo() : x{} {}
};
struct InhBar : InhFoo {
    using InhFoo::InhFoo;
};
constexpr InhBar ib{};

consteval int ceFn() { return 42; }
consteval int ceCall(int (*fn)() = &ceFn) { return fn(); }
static_assert(ceCall() == 42);

int main() { return 0; }
)";
        COMPILER_EXPECT_TRUE(compileHosted(wave2ConstEvalSrc).success);
    }

    return 0;
}
