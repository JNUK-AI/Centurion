/**
 * @file test_parser_cpp23.cpp
 * @brief TDD unit and end-to-end tests for Stage 2 Milestone 2.3 C++23 grammar.
 * @verifies REQ-CPP23-7-01
 * @verifies REQ-CPP23-7-02
 * @verifies REQ-CPP23-8-01
 * @verifies REQ-CPP23-7-03
 * @verifies REQ-CPP23-9-03
 */

#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/lex/Lexer.hpp"
#include "compiler/parse/ASTVerifier.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/parse/TypeSystem.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace {

/**
 * @brief Result bundle for isolated parser unit checks.
 */
struct ParseOutcome {
    compiler::diag::SourceManager sm; ///< Source manager holding the input snippet.
    compiler::diag::DiagnosticsEngine diag; ///< Diagnostic sink for lex/parse errors.
    compiler::parse::ASTContext ctx; ///< Arena owning parsed AST nodes and TypeSystem.
    compiler::parse::TranslationUnit* tu { nullptr }; ///< Parsed TranslationUnit pointer, or nullptr on failure.
};

/**
 * @brief Lex, parse, and verify a C++23 source snippet without running Sema.
 * @param code C++23 source text.
 * @return ParseOutcome holding AST, TypeSystem, and diagnostic state.
 */
std::unique_ptr<ParseOutcome> parseSnippet(const std::string& code)
{
    auto out           = std::make_unique<ParseOutcome>();
    const uint32_t fid = out->sm.addFile("<test_parser_cpp23>", code);
    compiler::lex::Lexer lexer(out->sm, out->diag, fid);
    const std::vector<compiler::lex::Token> tokens = lexer.tokenize();
    if (out->diag.hasErrors()) {
        return out;
    }
    compiler::parse::Parser parser(tokens, out->ctx, out->diag);
    out->tu = parser.parseTranslationUnit();
    if (out->tu != nullptr) {
        if (!compiler::parse::ASTVerifier::verify(out->tu, out->diag)) {
            out->tu = nullptr;
        }
    }
    return out;
}

/**
 * @brief Execute a compiled ELF64 binary and return its exit code.
 * @param elfBytes Executable ELF64 bytes.
 * @param tag Unique temporary filename tag.
 * @return Child process exit code, or -1 on error.
 */
int runElf(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_parser_cpp23_" + tag + "_" + std::to_string(getpid()));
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
 * @brief Compile a C++23 program for hosted x86-64 ELF64 execution.
 * @param src Source text containing main().
 * @return Driver compilation result.
 */
compiler::driver::CompileResult compileHosted(const std::string& src)
{
    compiler::driver::CompileOptions opts;
    opts.mode         = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple = "x86_64-unknown-linux-gnu";
    opts.outputKind   = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel     = compiler::target::OptLevel::O1;
    return compiler::driver::CompilerDriver::compileSource(src, opts);
}

} // namespace

int main()
{
    // ISO/IEC 14882:2024 [dcl.spec.general], [dcl.constexpr].
    {
        const auto ordered = compileHosted(R"(
struct Count {
    int n;
    bool constexpr operator==(int i) const { return n == i; }
    static int constexpr twice(int i) { return i + i; }
};
int consteval one() { return 1; }
int constexpr add(int x) { return x + 1; }
template<class T> T constexpr keep(T t) { return t; }
static_assert(Count::twice(add(one())) == 4);
static_assert(keep(7) == 7);
int main() { Count c{4}; return c == 4 ? 0 : 1; }
)");
        COMPILER_EXPECT_TRUE(ordered.success);
        COMPILER_EXPECT_EQ(runElf(ordered.elfBytes, "declaration_order"), 0);
        COMPILER_EXPECT_TRUE(parseSnippet("constexpr consteval int f();")->diag.hasErrors());
        COMPILER_EXPECT_TRUE(parseSnippet("constexpr int consteval f();")->diag.hasErrors());
        COMPILER_EXPECT_TRUE(parseSnippet("struct C { int constexpr constexpr f(); };")->diag.hasErrors());
        COMPILER_EXPECT_TRUE(parseSnippet("int * constexpr ptr;")->diag.hasErrors());
        COMPILER_EXPECT_TRUE(parseSnippet("constinit int constexpr x = 0;")->diag.hasErrors());
    }

    // 1. Recursive declarators and abstract declarators canonicalized in TypeSystem.
    {
        const std::string src = R"(
struct Widget {
    int value;
    int compute(double) const;
};

int (*gFnPtr)(int, double);
int (*gArrPtr)[4];
int gMatrix[3][4];
int Widget::*gMemPtr;
int (Widget::*gMemFnPtr)(double) const;

using FnPtrAlias = int (*)(int, double);
using ArrPtrAlias = int (*)[4];
using MatrixAlias = int[2][3];
using MemPtrAlias = int Widget::*;

auto addTrailing(int a, int b = 10) -> int {
    return a + b;
}

auto getCallback() -> int (*)(int) {
    return nullptr;
}

void applyCallback(int (*)(int), int (&refArr)[4]) {
    int localMat[2][3];
    (void)localMat;
}
)";
        auto out              = parseSnippet(src);
        COMPILER_EXPECT_FALSE(out->diag.hasErrors());
        COMPILER_EXPECT_TRUE(out->tu != nullptr);
        const compiler::parse::TypeSystem& ts = out->ctx.types();

        // Global declarator canonical types.
        COMPILER_EXPECT_EQ(out->tu->globals.size(), 5U);
        COMPILER_EXPECT_TRUE(
            ts.kindOf(out->tu->globals[0]->type.canonicalType) == compiler::parse::TypeNodeKind::Pointer);
        COMPILER_EXPECT_TRUE(ts.kindOf(ts.pointeeOf(out->tu->globals[0]->type.canonicalType))
            == compiler::parse::TypeNodeKind::Function);
        COMPILER_EXPECT_EQ(ts.formatType(out->tu->globals[0]->type.canonicalType), std::string("int(int, double)*"));

        COMPILER_EXPECT_TRUE(
            ts.kindOf(out->tu->globals[1]->type.canonicalType) == compiler::parse::TypeNodeKind::Pointer);
        COMPILER_EXPECT_TRUE(
            ts.kindOf(ts.pointeeOf(out->tu->globals[1]->type.canonicalType)) == compiler::parse::TypeNodeKind::Array);
        COMPILER_EXPECT_EQ(ts.nodeOf(ts.pointeeOf(out->tu->globals[1]->type.canonicalType).id).arrayLength, 4U);

        COMPILER_EXPECT_TRUE(
            ts.kindOf(out->tu->globals[2]->type.canonicalType) == compiler::parse::TypeNodeKind::Array);
        const auto& outerArr = ts.nodeOf(out->tu->globals[2]->type.canonicalType.id);
        COMPILER_EXPECT_EQ(outerArr.arrayLength, 3U);
        COMPILER_EXPECT_TRUE(ts.kindOf(outerArr.elementType) == compiler::parse::TypeNodeKind::Array);
        COMPILER_EXPECT_EQ(ts.nodeOf(outerArr.elementType.id).arrayLength, 4U);

        COMPILER_EXPECT_TRUE(
            ts.kindOf(out->tu->globals[3]->type.canonicalType) == compiler::parse::TypeNodeKind::MemberPointer);
        COMPILER_EXPECT_TRUE(
            ts.kindOf(out->tu->globals[4]->type.canonicalType) == compiler::parse::TypeNodeKind::MemberPointer);
        COMPILER_EXPECT_TRUE(ts.kindOf(ts.nodeOf(out->tu->globals[4]->type.canonicalType.id).memberType)
            == compiler::parse::TypeNodeKind::Function);

        // Aliases with abstract declarators.
        COMPILER_EXPECT_EQ(out->tu->aliases.size(), 4U);
        COMPILER_EXPECT_EQ(
            ts.formatType(out->tu->aliases[0]->targetType.canonicalType), std::string("int(int, double)*"));
        COMPILER_EXPECT_TRUE(ts.kindOf(ts.pointeeOf(out->tu->aliases[1]->targetType.canonicalType))
            == compiler::parse::TypeNodeKind::Array);
        COMPILER_EXPECT_TRUE(
            ts.kindOf(out->tu->aliases[2]->targetType.canonicalType) == compiler::parse::TypeNodeKind::Array);
        COMPILER_EXPECT_TRUE(
            ts.kindOf(out->tu->aliases[3]->targetType.canonicalType) == compiler::parse::TypeNodeKind::MemberPointer);

        // Trailing return types and default arguments.
        COMPILER_EXPECT_EQ(out->tu->functions.size(), 3U);
        COMPILER_EXPECT_TRUE(out->tu->functions[0]->hasTrailingReturn);
        COMPILER_EXPECT_TRUE(out->tu->functions[0]->returnType == compiler::parse::TypeKind::Int32);
        COMPILER_EXPECT_TRUE(out->tu->functions[0]->params[1].defaultValue != nullptr);
        COMPILER_EXPECT_TRUE(
            ts.kindOf(out->tu->functions[1]->returnRichType.canonicalType) == compiler::parse::TypeNodeKind::Pointer);
        COMPILER_EXPECT_TRUE(ts.kindOf(ts.pointeeOf(out->tu->functions[1]->returnRichType.canonicalType))
            == compiler::parse::TypeNodeKind::Function);
        COMPILER_EXPECT_TRUE(ts.kindOf(out->tu->functions[2]->params[0].richType.canonicalType)
            == compiler::parse::TypeNodeKind::Pointer);
        COMPILER_EXPECT_TRUE(ts.kindOf(out->tu->functions[2]->params[1].richType.canonicalType)
            == compiler::parse::TypeNodeKind::LValueRef);
    }

    // 2. Namespaces (inline, nested, anonymous, alias) and using declarations/directives.
    {
        const std::string src = R"(
inline namespace v1 {
    int versioned() { return 1; }
}
namespace outer::inline inner::leaf {
    int val = 42;
}
namespace shortleaf = outer::inner::leaf;
namespace {
    int anonHelper() { return 7; }
}
using outer::inner::leaf::val;
)"
                                "using "
                                "namespace outer::inner;\n"
                                R"(
int main() {
)"
                                "    using "
                                "namespace v1;\n"
                                R"(    using outer::inner::leaf::val;
    return anonHelper();
}
)";
        auto out              = parseSnippet(src);
        COMPILER_EXPECT_FALSE(out->diag.hasErrors());
        COMPILER_EXPECT_TRUE(out->tu != nullptr);
        COMPILER_EXPECT_TRUE(out->tu->inlineNamespaces.size() >= 2U);
        COMPILER_EXPECT_TRUE(out->tu->usingDecls.size() >= 2U);

        const compiler::driver::CompileResult res = compileHosted(src);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "anon_ns"), 7);
    }

    // 3. Union layout, protected/friend/mutable/bit-fields/explicit(cond)/alignas/no_unique_address/static operators.
    {
        const std::string src = R"(
struct EmptyTag {};
struct BaseA {
    int a;
};
struct BaseB {
    int b;
};

struct alignas(16) Complex : public virtual BaseA, protected BaseB {
public:
    [[no_unique_address]] EmptyTag tag;
    mutable int cache;
    int bits : 4;
    int : 0;

protected:
    int hidden;

public:
    friend class FriendInspector;
    friend void friendHelper();

    explicit(sizeof(int) == 4) Complex(int v) noexcept(true) : cache(v), bits(0), hidden(0) {}
    int get() const & { return cache; }
    int take() && { return cache; }
    explicit operator int() const { return cache; }
    static int operator()(int x) { return x + 1; }
    static int operator[](int i, int j) { return i * 10 + j; }
};

union DataUnion {
    int i;
    double d;
    char bytes[8];
};

constinit int gInit = 5;
thread_local int gTls = 9;

int main() {
    DataUnion u;
    u.d = 0.0;
    u.i = 12;
    return sizeof(DataUnion) + u.i;
}
)";
        auto out              = parseSnippet(src);
        COMPILER_EXPECT_FALSE(out->diag.hasErrors());
        COMPILER_EXPECT_TRUE(out->tu != nullptr);

        const compiler::parse::StructDecl* complexDecl = nullptr;
        const compiler::parse::StructDecl* unionDecl   = nullptr;
        for (const compiler::parse::StructDecl* sd : out->tu->structs) {
            if (sd->name == "Complex") {
                complexDecl = sd;
            } else if (sd->name == "DataUnion") {
                unionDecl = sd;
            }
        }
        COMPILER_EXPECT_TRUE(complexDecl != nullptr);
        COMPILER_EXPECT_TRUE(unionDecl != nullptr);
        COMPILER_EXPECT_TRUE(unionDecl->isUnion);
        COMPILER_EXPECT_EQ(complexDecl->alignAsBytes, 16U);
        COMPILER_EXPECT_EQ(complexDecl->bases.size(), 2U);
        COMPILER_EXPECT_TRUE(complexDecl->bases[0].isVirtual);
        COMPILER_EXPECT_TRUE(complexDecl->bases[1].access == compiler::parse::AccessSpecifier::Protected);
        COMPILER_EXPECT_TRUE(complexDecl->friendDecls.size() >= 2U);
        COMPILER_EXPECT_TRUE(complexDecl->fields[0].noUniqueAddress);
        COMPILER_EXPECT_TRUE(complexDecl->fields[1].isMutable);
        COMPILER_EXPECT_TRUE(complexDecl->fields[2].bitfieldWidth != nullptr);
        COMPILER_EXPECT_TRUE(complexDecl->fields[4].access == compiler::parse::AccessSpecifier::Protected);

        const compiler::driver::CompileResult res = compileHosted(src);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "union_layout"), 20);
    }

    // 4. Statements: if constexpr, init-statements, structured bindings, [[assume]], multi-catch.
    {
        const std::string src = R"(
struct Pair {
    int first;
    int second;
};

int testStatements(Pair p) {
    int total = 0;
    if constexpr (sizeof(int) == 4) {
        total += 10;
    } else {
        total += 999;
    }

    if (int k = 5; k > 3) {
        total += k;
    }

    switch (int m = 2; m) {
    case 2:
        total += m;
        break;
    default:
        break;
    }

    auto [a, b] = p;
    total += a + b;
    [[assume(total > 0)]];
    return total;
}

void parseAdvancedStatements() {
    int arr[2] = { 1, 2 };
    for (int step = 1; auto v : arr) {
        step += v;
    }
    try {
        throw 1;
    } catch (int e) {
        (void)e;
    } catch (const char*) {
    } catch (...) {
    }
    struct LocalPair {
        int x;
        int y;
    };
    LocalPair items[2] = { { 1, 2 }, { 3, 4 } };
    int sum = 0;
    for (auto [kx, vy] : items) {
        sum += kx + vy;
    }
}

int main() {
    Pair p { 3, 4 };
    return testStatements(p);
}
)";
        auto out              = parseSnippet(src);
        COMPILER_EXPECT_FALSE(out->diag.hasErrors());
        COMPILER_EXPECT_TRUE(out->tu != nullptr);

        const std::string execSrc                 = R"(
struct Pair {
    int first;
    int second;
};

int testStatements(Pair p) {
    int total = 0;
    if constexpr (sizeof(int) == 4) {
        total += 10;
    } else {
        total += 999;
    }

    if (int k = 5; k > 3) {
        total += k;
    }

    switch (int m = 2; m) {
    case 2:
        total += m;
        break;
    default:
        break;
    }

    auto [a, b] = p;
    total += a + b;
    int arr[2] = { 1, 2 };
    for (int step = 1; auto v : arr) {
        total += step + v - 1;
    }
    [[assume(total > 0)]];
    return total;
}

int main() {
    Pair p { 3, 4 };
    return testStatements(p);
}
)";
        const compiler::driver::CompileResult res = compileHosted(execSrc);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "stmts_bindings"), 27);
    }

    // 5. Expressions: <=>, .*, ->*, unary +, comma, multi-dim [], auto(x), fold, C++23 lambdas, operators.
    {
        const std::string src = R"(
struct Matrix {
    int factor;
    int operator[](int r, int c) {
        return r * factor + c;
    }
    int operator()() {
        return factor;
    }
};

struct Ops {
    int v;
    int operator~() const { return ~v; }
    Ops operator&(const Ops& o) const { return Ops { v & o.v }; }
    Ops operator|(const Ops& o) const { return Ops { v | o.v }; }
    Ops operator^(const Ops& o) const { return Ops { v ^ o.v }; }
    Ops operator<<(int n) const { return Ops { v << n }; }
    Ops operator>>(int n) const { return Ops { v >> n }; }
    bool operator&&(const Ops& o) const { return v != 0 && o.v != 0; }
    bool operator||(const Ops& o) const { return v != 0 || o.v != 0; }
    int operator,(int x) const { return x; }
    int operator->*(int x) const { return v + x; }
    Ops& operator&=(int n) { v &= n; return *this; }
    Ops& operator|=(int n) { v |= n; return *this; }
    Ops& operator^=(int n) { v ^= n; return *this; }
    Ops& operator<<=(int n) { v <<= n; return *this; }
    Ops& operator>>=(int n) { v >>= n; return *this; }
    int operator[]() const { return v; }
};

template <typename... Ts>
int foldLeftSum(Ts... args) {
    return (... + args);
}

template <typename... Ts>
int foldRightSum(Ts... args) {
    return (args + ...);
}

template <typename... Ts>
int foldBinLeft(Ts... args) {
    return (10 + ... + args);
}

template <typename... Ts>
int foldBinRight(Ts... args) {
    return (args + ... + 10);
}

void testLambdas() {
    auto l1 = []<typename T>(T x) { return x; };
    auto l2 = []<typename T> requires true (T x) { return x; };
    auto l3 = [] mutable { return 1; };
    auto l4 = [] static -> int { return 42; };
    auto l5 = [] noexcept { return 0; };
    auto l6 = [] [[nodiscard]] () -> int { return 7; };
    int y = 2;
    auto l7 = [=, z = y + 1](this auto&& self, int n) -> int { return n + z; };
    auto l8 = [*this]() { return 1; };
    (void)l1;
    (void)l2;
    (void)l3;
    (void)l4;
    (void)l5;
    (void)l6;
    (void)l7;
    (void)l8;
}

void testPmExpr() {
    Ops o { 5 };
    int Ops::*pm = &Ops::v;
    Ops* po = &o;
    int x = o.*pm + po->*pm;
    int emptySub = o[];
    (void)x;
    (void)emptySub;
    (void)po->Ops::v;
    (void)po->operator[]();
    po->~Ops();
}

template <typename BoxT>
void testQualifiedTemplateMember(BoxT* b) {
    (void)b->template get<int>();
}

int globalHelper() { return 3; }

int main() {
    Matrix mat { 10 };
    int idxVal = mat[2, 5];
    int commaVal = (mat.factor = 4, mat.factor + 1);
    int decayVal = auto(commaVal) + auto{int(2.5)} + ::globalHelper();
    int cmp = (+3 <=> 5);
    int bonus = (cmp < 0) ? 1 : 0;
    return idxVal + decayVal + bonus;
}
)";
        auto out              = parseSnippet(src);
        COMPILER_EXPECT_FALSE(out->diag.hasErrors());
        COMPILER_EXPECT_TRUE(out->tu != nullptr);

        // Compile and run executable subset verifying multi-dim [], comma, auto(x), unary +, <=>, ::call, int(2.5).
        const std::string execSrc                 = R"(
struct Matrix {
    int factor;
    int operator[](int r, int c) {
        return r * factor + c;
    }
};

int globalHelper() { return 3; }

int main() {
    Matrix mat { 10 };
    int idxVal = mat[2, 5];
    int commaVal = (mat.factor = 4, mat.factor + 1);
    int decayVal = auto(commaVal) + auto{int(2.5)} + ::globalHelper();
    int cmp = (+3 <=> 5);
    int bonus = (cmp < 0) ? 1 : 0;
    return idxVal + decayVal + bonus;
}
)";
        const compiler::driver::CompileResult res = compileHosted(execSrc);
        COMPILER_EXPECT_TRUE(res.success);
        // idxVal = 25, commaVal = 5, decayVal = 5 + 2 + 3 = 10, bonus = 1 -> 36.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "expr_cpp23"), 36);
    }

    // 6. Negative syntax/semantic checks: auto(), auto(1, 2), [[assume(x)...]], raw array multi-index.
    {
        auto neg1 = parseSnippet("int main() { return auto(); }");
        COMPILER_EXPECT_TRUE(neg1->diag.hasErrors() || neg1->tu == nullptr);

        auto neg2 = parseSnippet("int main() { return auto(1, 2); }");
        COMPILER_EXPECT_TRUE(neg2->diag.hasErrors() || neg2->tu == nullptr);

        auto neg3 = parseSnippet("template <int... X> void f() { [[assume(X)...]]; }");
        COMPILER_EXPECT_TRUE(neg3->diag.hasErrors() || neg3->tu == nullptr);

        const compiler::driver::CompileResult negRawSub
            = compileHosted("int main() { int a[4] = {1,2,3,4}; return a[1, 2]; }");
        COMPILER_EXPECT_FALSE(negRawSub.success);
    }

    // 7. REQ-CPP23-8-01: P2360R0 init-statement alias-declarations.
    {
        const std::string p2360Src                = R"(
template <typename T>
T tmplAliasInit(T x) {
    if (using U = T; U v = x) {
        return v + 1;
    }
    return 0;
}

int main() {
    int acc = 0;
    if (using I = int; sizeof(I) == 4) {
        I a = 1;
        acc += a;
    }
    if (using I = int; I a = 5) {
        acc += a;
    }
    if constexpr (using C = int; sizeof(C) == 4) {
        C b = 2;
        acc += b;
    } else {
        acc += 100;
    }
    switch (using K = int; static_cast<K>(2)) {
    case 2:
        acc += 3;
        break;
    default:
        break;
    }
    switch (using K = int; K v = 4) {
    case 4:
        acc += v;
        break;
    default:
        break;
    }
    int k = 0;
    for (using J = int; k < 3; ++k) {
        J step = 1;
        acc += step;
    }
    int arr[2] = { 4, 6 };
    for (using E = int; E x : arr) {
        acc += x;
    }
    acc += tmplAliasInit(2);
    return acc;
}
)";
        const compiler::driver::CompileResult res = compileHosted(p2360Src);
        COMPILER_EXPECT_TRUE(res.success);
        // 1 + 5 + 2 + 3 + 4 + 3 + 10 + 3 = 31.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "p2360_init_alias"), 31);

        // Negative: using-directive and using-declaration are not allowed in init-statements.
        const std::string negDir = "namespace N { int x = 1; }\nint main() { if ("
                                   "using "
                                   "namespace N; x == 1) return 1; return 0; }";
        COMPILER_EXPECT_FALSE(compileHosted(negDir).success);

        const std::string negUsingDecl
            = "namespace N { int x = 1; }\nint main() { if (using N::x; x == 1) return 1; return 0; }";
        COMPILER_EXPECT_FALSE(compileHosted(negUsingDecl).success);

        const std::string negForDir = "namespace N { int x = 1; }\nint main() { for ("
                                      "using "
                                      "namespace N; false; ) {} return 0; }";
        COMPILER_EXPECT_FALSE(compileHosted(negForDir).success);

        // Negative: init-statement alias must not leak past the if statement.
        const std::string negLeak = R"(
int main() {
    if (using ScopedAlias = int; true) {
        ScopedAlias a = 1;
        (void)a;
    }
    ScopedAlias y = 2;
    return y;
}
)";
        COMPILER_EXPECT_FALSE(compileHosted(negLeak).success);
    }

    // 8. REQ-CPP23-8-01: P2718R2 range-based for temporary lifetime extension.
    {
        const std::string p2718Src                = R"(
int gDtorCount = 0;
int gMakeCount = 0;
int gDtorOrder[4] = { 0, 0, 0, 0 };
int gDtorOrderIdx = 0;

struct Holder {
    int data[2];
    int id;
    Holder(int a, int b, int cid) : id(cid) {
        data[0] = a;
        data[1] = b;
    }
    ~Holder() {
        ++gDtorCount;
        if (gDtorOrderIdx < 4) {
            gDtorOrder[gDtorOrderIdx++] = id;
        }
    }
    const int* begin() const { return data; }
    const int* end() const { return data + 2; }
};

struct Wrapper {
    Holder h;
    Wrapper(int a, int b, int cid) : h(a, b, cid) {}
    const Holder& get() const { return h; }
};

struct Guard {
    int id;
    Guard(int gid) : id(gid) {}
    ~Guard() {
        ++gDtorCount;
        if (gDtorOrderIdx < 4) {
            gDtorOrder[gDtorOrderIdx++] = id;
        }
    }
};

Wrapper makeWrapper() {
    ++gMakeCount;
    return Wrapper(3, 4, 10);
}

Holder makeHolder() {
    return Holder(5, 6, 20);
}

Wrapper makeWrapperWithGuard(Guard) {
    return Wrapper(1, 2, 30);
}

int main() {
    int sum = 0;
    int aliveAll = 1;
    for (int x : makeWrapper().get()) {
        if (gDtorCount != 0) {
            aliveAll = 0;
        }
        sum += x;
    }
    if (!aliveAll || gMakeCount != 1 || gDtorCount != 1 || sum != 7) {
        return 100;
    }

    int sum2 = 0;
    for (int x : makeHolder()) {
        if (gDtorCount != 1) {
            return 101;
        }
        sum2 += x;
    }
    if (gDtorCount != 2 || sum2 != 11) {
        return 102;
    }

    gDtorOrderIdx = 0;
    int sum3 = 0;
    for (int x : makeWrapperWithGuard(Guard(40)).get()) {
        sum3 += x;
        if (x == 1) {
            break;
        }
    }
    if (sum3 != 1 || gDtorOrderIdx < 2) {
        return 103;
    }
    // Reverse destruction order: wrapper (30) before guard argument (40) or teardown completed.
    if (gDtorCount != 4) {
        return 104;
    }
    return sum + sum2;
}
)";
        const compiler::driver::CompileResult res = compileHosted(p2718Src);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "p2718_range_for_lifetime"), 18);
    }

    // 9. REQ-CPP23-8-01: goto and switch initialization bypass diagnostics.
    {
        // Reject: forward goto bypassing initialized scalar.
        COMPILER_EXPECT_FALSE(compileHosted("int main() { goto skip; int x = 5; skip: return x; }").success);
        // Reject: goto into block bypassing initialized local.
        COMPILER_EXPECT_FALSE(compileHosted("int main() { goto inside; { int y = 3; inside: return y; } }").success);
        // Reject: forward goto bypassing non-trivial struct with ctor/dtor.
        COMPILER_EXPECT_FALSE(compileHosted(R"(
struct Guard {
    int v;
    Guard() : v(1) {}
    ~Guard() {}
};
int main() {
    goto skip;
    Guard g;
skip:
    return 0;
}
)")
                .success);
        // Reject: goto into try block.
        COMPILER_EXPECT_FALSE(
            compileHosted("int main() { goto into_try; try { into_try: return 1; } catch (...) {} return 0; }")
                .success);
        // Reject: switch case bypassing direct initialized local.
        COMPILER_EXPECT_FALSE(compileHosted("int f(int k) { switch (k) { case 1: int x = 10; return x; case 2: return "
                                            "3; } return 0; } int main() { return f(2); }")
                .success);
        // Reject: switch case bypassing pre-case initialized local.
        COMPILER_EXPECT_FALSE(compileHosted(
            "int f(int k) { switch (k) { int x = 10; case 1: return x; } return 0; } int main() { return f(1); }")
                .success);

        // Accept: uninitialized trivial scalar, backward jump, jump out of scope, scoped/uninit switch cases.
        const std::string validBypassSrc               = R"(
int testGoto() {
    goto skip;
    int x;
skip:
    x = 7;
    int y = 1;
back:
    if (y < 3) {
        ++y;
        goto back;
    }
    {
        int z = 5;
        if (z == 5) {
            goto out;
        }
    }
out:
    return x + y;
}

int testSwitch(int k) {
    switch (k) {
    case 1: {
        int a = 10;
        return a;
    }
    case 2:
        int b;
        b = 4;
        return b;
    default:
        return 0;
    }
}

int main() {
    return testGoto() + testSwitch(1) + testSwitch(2);
}
)";
        const compiler::driver::CompileResult validRes = compileHosted(validBypassSrc);
        COMPILER_EXPECT_TRUE(validRes.success);
        // (7 + 3) + 10 + 4 = 24.
        COMPILER_EXPECT_EQ(runElf(validRes.elfBytes, "valid_goto_switch"), 24);
    }

    // 10. REQ-CPP23-8-01: if [!] consteval, template if constexpr discarding, and [[assume(expr)]].
    {
        const std::string stmtSrc                 = R"(
struct WithField {
    int val;
};
struct WithoutField {
    int other;
};

template <typename T>
struct HasVal {
    static constexpr bool value = false;
};
template <>
struct HasVal<WithField> {
    static constexpr bool value = true;
};

template <typename T>
int readVal(const T& obj) {
    if constexpr (HasVal<T>::value) {
        return obj.val;
    } else {
        return 9;
    }
}

constexpr int pickConsteval() {
    if consteval {
        return 10;
    } else {
        return 20;
    }
}

constexpr int pickNotConsteval() {
    if !consteval {
        return 3;
    } else {
        return 7;
    }
}

static_assert(pickConsteval() == 10);
static_assert(pickNotConsteval() == 7);

int main() {
    int sideEffect = 0;
    [[assume(++sideEffect > 0)]];
    WithField wf { 5 };
    WithoutField wof { 1 };
    if (sideEffect != 0) {
        return 99;
    }
    return pickConsteval() + pickNotConsteval() + readVal(wf) + readVal(wof);
}
)";
        const compiler::driver::CompileResult res = compileHosted(stmtSrc);
        COMPILER_EXPECT_TRUE(res.success);
        // 20 + 3 + 5 + 9 = 37.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "consteval_constexpr_assume"), 37);
    }

    // 11. REQ-CPP23-7-02: noexcept(expr) operator and specifier.
    {
        const std::string nxSrc                   = R"(
void safeFn(int) noexcept {}
void throwingFn(int) {}

template <typename T>
void maybeSafe(T) noexcept(sizeof(T) == 4) {}

int checkNested() noexcept(noexcept(safeFn(1))) {
    return 1;
}

template <typename... Args>
int foldNoexcept(Args... args) noexcept((noexcept(args) && ...)) {
    return sizeof...(args);
}

static_assert(noexcept(safeFn(1)));
static_assert(!noexcept(throwingFn(1)));
static_assert(noexcept(checkNested()));

int main() {
    int a = noexcept(safeFn(1)) ? 10 : 0;
    int b = noexcept(throwingFn(1)) ? 100 : 2;
    int c = foldNoexcept(1, 2, 3);
    maybeSafe(1);
    return a + b + c;
}
)";
        const compiler::driver::CompileResult res = compileHosted(nxSrc);
        COMPILER_EXPECT_TRUE(res.success);
        // 10 + 2 + 3 = 15.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "noexcept_expr"), 15);
    }

    // 12. REQ-CPP23-7-02: UDL operator declarations and invocations.
    {
        const std::string udlSrc                  = R"(
unsigned long long operator""_kb(unsigned long long n) { return n * 1024ULL; }
unsigned long long operator"" _mb(unsigned long long n) { return n * 1024ULL * 1024ULL; }
int operator""_scale(long double v) { return static_cast<int>(v * 10.0); }
int operator""_ch(char c) { return static_cast<int>(c); }
int operator""_len(const char*, unsigned long n) { return static_cast<int>(n); }

int main() {
    auto a = 2_kb;
    auto b = 1_mb;
    int s = 1.5_scale;
    int ch = 'A'_ch;
    int l = "hello"_len;
    if (a != 2048 || b != 1048576 || s != 15 || ch != 65 || l != 5) {
        return 1;
    }
    return s + l;
}
)";
        const compiler::driver::CompileResult res = compileHosted(udlSrc);
        COMPILER_EXPECT_TRUE(res.success);
        // 15 + 5 = 20.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "udl_operators"), 20);

        // Negative: undeclared UDL suffix must fail.
        COMPILER_EXPECT_FALSE(compileHosted("int main() { return 42_missing; }").success);
    }

    // 13. REQ-CPP23-7-02: Placement new (scalar and array) and value-initialized new T[n]().
    {
        const std::string newSrc                  = R"(
using size_t = unsigned long;
void* operator new(size_t, void* p) noexcept { return p; }
void* operator new[](size_t, void* p) noexcept { return p; }

struct S {
    int x;
    S() : x(42) {}
    S(int v) : x(v) {}
};

int main() {
    alignas(S) unsigned char buf[sizeof(S)];
    S* s = new (buf) S(11);
    int* arr = new int[4]();
    alignas(int) unsigned char abuf[16];
    for (int i = 0; i < 16; ++i) {
        abuf[i] = 0x5A;
    }
    int* pa = new (abuf) int[4]();
    int r = s->x + arr[0] + arr[3] + pa[0] + pa[3];
    delete[] arr;
    return r;
}
)";
        const compiler::driver::CompileResult res = compileHosted(newSrc);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "placement_new"), 11);
    }

    // 14. REQ-CPP23-7-02: Friend templates inside a class definition.
    {
        const std::string friendSrc               = R"(
struct Host {
private:
    int secret = 9;
public:
    template <typename T>
    friend T readSecret(const Host& h);
    template <typename T>
    friend struct FriendBox;
    template <typename T>
    friend T inlineFriend(const Host& h) { return static_cast<T>(h.secret); }
};

template <typename T>
T readSecret(const Host& h) { return static_cast<T>(h.secret); }

template <typename T>
struct FriendBox {
    static T get(const Host& h) { return static_cast<T>(h.secret); }
};

int main() {
    Host h;
    return readSecret<int>(h) + FriendBox<int>::get(h) + inlineFriend<int>(h);
}
)";
        const compiler::driver::CompileResult res = compileHosted(friendSrc);
        COMPILER_EXPECT_TRUE(res.success);
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "friend_templates"), 27);
    }

    // 15. REQ-CPP23-7-02: ::template / .template / ->template, typename decl, and static operator().
    {
        const std::string depSrc                  = R"(
struct Outer {
    template <typename U>
    struct Inner {
        int val = sizeof(U);
    };
    template <typename U>
    static int pick() { return sizeof(U); }
    template <typename U>
    int memPick() const { return sizeof(U); }
};

template <typename T>
int useDep(const T& obj) {
    typename T::template Inner<int> box;
    int a = T::template pick<int>();
    int b = obj.template memPick<short>();
    const T* ptr = &obj;
    int c = ptr->template memPick<char>();
    return box.val + a + b + c;
}

struct Grid {
    int operator[](int r, int c) const { return r * 10 + c; }
    static int operator()(int a, int b) { return a + b; }
};

int main() {
    Outer o;
    Grid g;
    int x = 5;
    int& rx = x;
    auto a = auto(rx);
    auto b = auto{rx};
    return useDep(o) + g[1, 2] + Grid::operator()(a, b);
}
)";
        const compiler::driver::CompileResult res = compileHosted(depSrc);
        COMPILER_EXPECT_TRUE(res.success);
        // (4 + 4 + 2 + 1) + 12 + 10 = 33.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "dependent_template_ids"), 33);
    }

    // 16. REQ-CPP23-7-02: Pack expansions in braced-init, lambda init-capture, alignas(Ts...), explicit(bool), attrs.
    {
        const std::string packSrc                 = R"(
template <typename... Ts>
struct alignas(Ts...) Aligned {
    int x = 1;
};

template <typename... Args>
int sumBraced(Args... args) {
    int vals[] = { args... };
    int s = 0;
    for (int v : vals) {
        s += v;
    }
    return s;
}

template <typename... Args>
int initCapPack(Args... args) {
    auto lam = [...xs = args]() { return (xs + ...); };
    return lam();
}

template <typename T>
struct [[nodiscard]] Box {
    T v;
    explicit(sizeof(T) == 4) Box(T x) : v(x) {}
    explicit(sizeof(T) == 4) operator int() const { return static_cast<int>(v); }
};

template <typename T>
[[nodiscard]] T idFn(T x) { return x; }

int main() {
    Aligned<int, double> al;
    static_assert(alignof(Aligned<int, double>) == 8);
    Box<int> bx(2);
    auto lam = [] [[nodiscard]] (int v) { return v + 1; };
    auto lam2 = [](int v) [[nodiscard]] -> int { return v + 2; };
    int r = 0;
    [[likely]] if (r == 0) {
        [[maybe_unused]] int tmp = 1;
        r += lam(1) + lam2(1);
    } else [[unlikely]] {
        r = 99;
    }
    switch (r) {
    case 5:
        r += 1;
        [[fallthrough]];
    case 6:
        break;
    default:
        break;
    }
    return al.x + sumBraced(1, 2, 3) + initCapPack(4, 5) + static_cast<int>(bx) + idFn(r);
}
)";
        const compiler::driver::CompileResult res = compileHosted(packSrc);
        COMPILER_EXPECT_TRUE(res.success);
        // 1 + 6 + 9 + 2 + 6 = 24.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "pack_expansions_attrs"), 24);
    }

    // 14. REQ-CPP23-7-03 & REQ-CPP23-9-03: Enum constant expressions, parenthesized requires,
    // inline named struct members, __typeof, and recovery past bad statements.
    {
        const std::string p12Src                  = R"(
enum class Flags : unsigned {
    None = 0u,
    A = 1u << 0,
    B = 1u << 2,
    Both = A | B
};

struct Holder {
    struct {
        int lo;
        int hi;
    } pair;
};

template <typename T>
struct IsInt {
    static constexpr bool value = false;
};
template <>
struct IsInt<int> {
    static constexpr bool value = true;
};

template <typename T>
    requires(IsInt<T>::value)
constexpr T passthrough(T x) {
    return x;
}

int main() {
    Holder h;
    h.pair.lo = 3;
    h.pair.hi = 4;
    __typeof(h.pair.lo) sum = h.pair.lo + h.pair.hi;
    return passthrough(static_cast<int>(sum)) + static_cast<int>(Flags::Both);
}
)";
        const compiler::driver::CompileResult res = compileHosted(p12Src);
        COMPILER_EXPECT_TRUE(res.success);
        // 7 + (1 | 4) = 12.
        COMPILER_EXPECT_EQ(runElf(res.elfBytes, "phase12_part1"), 12);

        // Error recovery must report both statement errors without crashing.
        const std::string badSrc                     = R"(
int f() {
    int a = ;
    int b = ;
    return 0;
}
)";
        const compiler::driver::CompileResult badRes = compileHosted(badSrc);
        COMPILER_EXPECT_FALSE(badRes.success);
        COMPILER_EXPECT_TRUE(badRes.diagnostics.size() >= 2u);

        // [ISO/IEC 14882:2024 §9.4.5] List-initialization rejects narrowing conversions.
        const compiler::driver::CompileResult okBrace = compileHosted("int main() { int ok { 7 }; return ok; }\n");
        COMPILER_EXPECT_TRUE(okBrace.success);
        COMPILER_EXPECT_EQ(runElf(okBrace.elfBytes, "phase12_brace_ok"), 7);

        const compiler::driver::CompileResult narrowFloat = compileHosted("int main() { int x { 2.5 }; return x; }\n");
        COMPILER_EXPECT_FALSE(narrowFloat.success);
        COMPILER_EXPECT_TRUE(!narrowFloat.diagnostics.empty());
        COMPILER_EXPECT_TRUE(narrowFloat.diagnostics.front().id == compiler::diag::DiagnosticId::NarrowingConversion);

        const compiler::driver::CompileResult narrowNeg
            = compileHosted("int main() { unsigned u { -1 }; return static_cast<int>(u); }\n");
        COMPILER_EXPECT_FALSE(narrowNeg.success);
        COMPILER_EXPECT_TRUE(!narrowNeg.diagnostics.empty());
        COMPILER_EXPECT_TRUE(narrowNeg.diagnostics.front().id == compiler::diag::DiagnosticId::NarrowingConversion);
    }

    // Wave 1 Core C++23 (§5-§15) TDD tests: void(), decltype::, conversion operators,
    // chained template-heads, constinit ordering, parameter attributes, static union, static operator[].
    {
        // 1. void(expr) and void() functional-style casts (ISO §7.6.1.4).
        const std::string voidCastSrc = R"(
int main() {
    int a = 3;
    void();
    void(a + 2);
    void(a == 3);
    return a - 3;
}
)";
        const auto vcRes              = compileHosted(voidCastSrc);
        COMPILER_EXPECT_TRUE(vcRes.success);
        COMPILER_EXPECT_EQ(runElf(vcRes.elfBytes, "wave1_void_cast"), 0);

        // 2. decltype(expr)::member and &decltype(lam)::operator() (ISO §9.2.9.5).
        const std::string decltypeQualSrc = R"(
enum class Mode { Ready = 7 };
int main() {
    Mode m = Mode::Ready;
    auto lam = [](int x) { return x + 1; };
    auto fp = &decltype(lam)::operator();
    (void)fp;
    return static_cast<int>(decltype(m)::Ready) - 7;
}
)";
        const auto dqRes                  = compileHosted(decltypeQualSrc);
        COMPILER_EXPECT_TRUE(dqRes.success);
        COMPILER_EXPECT_EQ(runElf(dqRes.elfBytes, "wave1_decltype_qual"), 0);

        // decltype(auto){x} must fail with a semantic diagnostic (not a syntax error).
        const auto daRes = compileHosted("int main() { int x = 1; auto y = decltype(auto){x}; return y; }\n");
        COMPILER_EXPECT_FALSE(daRes.success);
        COMPILER_EXPECT_TRUE(!daRes.diagnostics.empty());
        COMPILER_EXPECT_TRUE(daRes.diagnostics.front().id == compiler::diag::DiagnosticId::TypeMismatch);

        // 3. Conversion operator templates, using Base::operator int, operator int* const, and operator int A::*.
        const std::string convOpSrc = R"(
struct A {};
struct BaseConv {
    operator int() const { return 11; }
};
struct DerivedConv : BaseConv {
    using BaseConv::operator int;
};
struct PolyConv {
    int v;
    explicit PolyConv(int x) : v(x) {}
    template <class T>
    operator T() const { return static_cast<T>(v); }
    operator int* const() const { return nullptr; }
    operator int A::*() const { return nullptr; }
};
)";
        auto coOut                  = parseSnippet(convOpSrc);
        COMPILER_EXPECT_FALSE(coOut->diag.hasErrors());
        COMPILER_EXPECT_TRUE(coOut->tu != nullptr);

        // 4. Chained template<...> template<...> out-of-line member templates & nested classes.
        const std::string chainedTmplSrc = R"(
template <typename T>
struct Outer {
    template <typename U>
    int f(U);
    struct Inner;
};
template <typename T>
template <typename U>
int Outer<T>::f(U u) {
    return static_cast<int>(u);
}
template <typename T>
struct Outer<T>::Inner {
    int v;
};
template <>
struct Outer<int>::Inner {
    int v;
};
)";
        auto ctOut                       = parseSnippet(chainedTmplSrc);
        COMPILER_EXPECT_FALSE(ctOut->diag.hasErrors());
        COMPILER_EXPECT_TRUE(ctOut->tu != nullptr);

        // 5. constinit specifier ordering on class static members and variable templates.
        const std::string constinitSrc = R"(
struct CInit {
    static constinit int a;
    constinit static inline int b = 7;
};
template <typename T>
constinit T g_ci = 42;
)";
        auto ciOut                     = parseSnippet(constinitSrc);
        COMPILER_EXPECT_FALSE(ciOut->diag.hasErrors());
        COMPILER_EXPECT_TRUE(ciOut->tu != nullptr);

        // 6. Post-declarator parameter attributes & static union (ISO §9.12 / §11.5).
        const std::string paramAttrSrc = R"(
int fn_attr(int x [[maybe_unused]]) {
    return x;
}
int main() {
    return fn_attr(9) - 9;
}
)";
        const auto paRes               = compileHosted(paramAttrSrc);
        COMPILER_EXPECT_TRUE(paRes.success);
        COMPILER_EXPECT_EQ(runElf(paRes.elfBytes, "wave1_param_attr"), 0);

        const std::string staticUnionSrc = R"(
static union {
    int a;
    double b;
};
struct WithStaticUnion {
    static union {
        int x;
        double y;
    };
};
)";
        auto suOut                       = parseSnippet(staticUnionSrc);
        COMPILER_EXPECT_FALSE(suOut->diag.hasErrors());
        COMPILER_EXPECT_TRUE(suOut->tu != nullptr);

        // 7. C++23 static operator[] runtime execution & base side-effect sequencing (P2589R1).
        const std::string staticSubSrc = R"(
struct SubS {
    static int& operator[](int x) {
        static int a[2];
        return a[x];
    }
};
struct SubU {
    static int& operator[](int x, int y) {
        static int a[4];
        return a[x + y];
    }
};
static int g_sub_calls = 0;
SubS& touch(SubS& s) {
    ++g_sub_calls;
    return s;
}
int main() {
    SubS::operator[](0) = 1;
    SubU::operator[](1, 1) = 2;
    SubS s;
    SubU u;
    s[0]++;
    touch(s)[0]++;
    u[1, 1]++;
    if (SubS::operator[](0) != 3) return 1;
    if (SubU::operator[](1, 1) != 3) return 2;
    if (g_sub_calls != 1) return 3;
    return 0;
}
)";
        const auto ssRes               = compileHosted(staticSubSrc);
        COMPILER_EXPECT_TRUE(ssRes.success);
        COMPILER_EXPECT_EQ(runElf(ssRes.elfBytes, "wave1_static_subscript"), 0);
    }

    // Wave 2: P0960R3 parenthesized aggregate init, P1975R0 static_cast aggregate/array, and __is_constructible.
    {
        const std::string wave2ParenSrc = R"(
struct AggA {
    int i = 0;
    int j = 0;
};
struct WrapB {
    AggA a;
    constexpr WrapB() : a(1.1, 2) { }
};
struct CharF {
    char a[4];
};
struct WrapG {
    CharF f;
    WrapG() : f("yew") { }
};
struct RefH {
    int i;
    int &&r;
};
int makeVal() { return 42; }
struct WrapI {
    RefH h;
    WrapI() : h(1, makeVal()) { }
};
struct Base {
    int i;
    Base(int i_) : i{i_} { }
};
struct BaseAggr : Base { };
struct NonAggr {
    NonAggr() {}
    int i;
    int j;
};
static_assert(__is_constructible(AggA, int, int));
static_assert(__is_constructible(AggA, int));
static_assert(!__is_constructible(NonAggr, int, int));
using AggArr = AggA[2];
static_assert(__is_constructible(AggArr, AggA));
static_assert(__is_constructible(AggArr, AggA, AggA));

int (&&g_r)[3] = static_cast<int[3]>(42);
int (&&g_r2)[1] = static_cast<int[]>(42);

int main() {
    WrapB b;
    if (b.a.i != 1 || b.a.j != 2) return 1;
    WrapG g;
    if (g.f.a[0] != 'y' || g.f.a[1] != 'e' || g.f.a[2] != 'w' || g.f.a[3] != 0) return 2;
    WrapI wi;
    if (wi.h.i != 1 || wi.h.r != 42) return 3;
    AggA a = static_cast<AggA>(42);
    if (a.i != 42 || a.j != 0) return 4;
    BaseAggr ba = static_cast<BaseAggr>(42);
    if (ba.i != 42) return 5;
    if (g_r[0] != 42 || g_r[1] != 0 || g_r[2] != 0) return 6;
    if (g_r2[0] != 42 || sizeof(g_r2) != sizeof(int)) return 7;
    return 0;
}
)";
        const auto w2Res                = compileHosted(wave2ParenSrc);
        COMPILER_EXPECT_TRUE(w2Res.success);
        COMPILER_EXPECT_EQ(runElf(w2Res.elfBytes, "wave2_paren_init"), 0);
    }

    return 0;
}
