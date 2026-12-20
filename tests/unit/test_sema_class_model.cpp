/**
 * @file test_sema_class_model.cpp
 * @brief TDD unit and ELF64 execution tests for Stage 3 Milestone 3.2 class object model.
 * @verifies REQ-CPP23-11-01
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
        / ("cc23_m32_" + tag + "_" + std::to_string(getpid()));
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
        const auto resLayout = compileHosted(layoutSrc);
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
        const auto resMulti = compileHosted(multiSrc);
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
        const auto resFriend = compileHosted(friendOkSrc);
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
        const auto resPrivErr = compileHosted(privErrSrc);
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
        const auto resAmbig = compileHosted(ambigDiamondSrc);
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
        const auto resCtor = compileHosted(ctorSrc);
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
        const auto resMoveDel = compileHosted(moveDeletesCopySrc);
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
        const auto resPartlyPure = compileHosted(partlyPureSrc);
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
        const auto resNonPure = compileHosted(nonPureOnePathSrc);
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
        const auto resSecondaryPure = compileHosted(secondaryPureSrc);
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
        const auto resMultiNsShadow = compileHosted(multiNsShadowSrc);
        COMPILER_EXPECT_TRUE(!resMultiNsShadow.success);
    }

    return 0;
}
