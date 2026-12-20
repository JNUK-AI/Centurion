/**
 * @file test_parser_cpp23.cpp
 * @brief TDD unit and end-to-end tests for Stage 2 Milestone 2.3 C++23 grammar.
 * @verifies REQ-CPP23-7-01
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
    compiler::SourceManager sm; ///< Source manager holding the input snippet.
    compiler::DiagnosticsEngine diag; ///< Diagnostic sink for lex/parse errors.
    compiler::ASTContext ctx; ///< Arena owning parsed AST nodes and TypeSystem.
    compiler::TranslationUnit* tu { nullptr }; ///< Parsed TranslationUnit pointer, or nullptr on failure.
};

/**
 * @brief Lex, parse, and verify a C++23 source snippet without running Sema.
 * @param code C++23 source text.
 * @return ParseOutcome holding AST, TypeSystem, and diagnostic state.
 */
std::unique_ptr<ParseOutcome> parseSnippet(const std::string& code)
{
    auto out = std::make_unique<ParseOutcome>();
    const uint32_t fid = out->sm.addFile("<test_parser_cpp23>", code);
    compiler::Lexer lexer(out->sm, out->diag, fid);
    const std::vector<compiler::Token> tokens = lexer.tokenize();
    if (out->diag.hasErrors()) {
        return out;
    }
    compiler::Parser parser(tokens, out->ctx, out->diag);
    out->tu = parser.parseTranslationUnit();
    if (out->tu != nullptr) {
        if (!compiler::ASTVerifier::verify(out->tu, out->diag)) {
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
    const std::filesystem::path tmpExe = std::filesystem::temp_directory_path()
        / ("cc23_parser_cpp23_" + tag + "_" + std::to_string(getpid()));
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

/**
 * @brief Compile a C++23 program for hosted x86-64 ELF64 execution.
 * @param src Source text containing main().
 * @return Driver compilation result.
 */
compiler::CompileResult compileHosted(const std::string& src)
{
    compiler::CompileOptions opts;
    opts.mode = compiler::TargetMode::HostedUserspace;
    opts.outputKind = compiler::ELFOutputKind::StaticExecutable;
    opts.optLevel = compiler::OptLevel::O1;
    return compiler::CompilerDriver::compileSource(src, opts);
}

} // namespace

int main()
{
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
        auto out = parseSnippet(src);
        COMPILER_EXPECT_FALSE(out->diag.hasErrors());
        COMPILER_EXPECT_TRUE(out->tu != nullptr);
        const compiler::TypeSystem& ts = out->ctx.types();

        // Global declarator canonical types.
        COMPILER_EXPECT_EQ(out->tu->globals.size(), 5U);
        COMPILER_EXPECT_TRUE(ts.kindOf(out->tu->globals[0]->type.canonicalType) == compiler::TypeNodeKind::Pointer);
        COMPILER_EXPECT_TRUE(ts.kindOf(ts.pointeeOf(out->tu->globals[0]->type.canonicalType)) == compiler::TypeNodeKind::Function);
        COMPILER_EXPECT_EQ(ts.formatType(out->tu->globals[0]->type.canonicalType), std::string("int(int, double)*"));

        COMPILER_EXPECT_TRUE(ts.kindOf(out->tu->globals[1]->type.canonicalType) == compiler::TypeNodeKind::Pointer);
        COMPILER_EXPECT_TRUE(ts.kindOf(ts.pointeeOf(out->tu->globals[1]->type.canonicalType)) == compiler::TypeNodeKind::Array);
        COMPILER_EXPECT_EQ(ts.nodeOf(ts.pointeeOf(out->tu->globals[1]->type.canonicalType).id).arrayLength, 4U);

        COMPILER_EXPECT_TRUE(ts.kindOf(out->tu->globals[2]->type.canonicalType) == compiler::TypeNodeKind::Array);
        const auto& outerArr = ts.nodeOf(out->tu->globals[2]->type.canonicalType.id);
        COMPILER_EXPECT_EQ(outerArr.arrayLength, 3U);
        COMPILER_EXPECT_TRUE(ts.kindOf(outerArr.elementType) == compiler::TypeNodeKind::Array);
        COMPILER_EXPECT_EQ(ts.nodeOf(outerArr.elementType.id).arrayLength, 4U);

        COMPILER_EXPECT_TRUE(ts.kindOf(out->tu->globals[3]->type.canonicalType) == compiler::TypeNodeKind::MemberPointer);
        COMPILER_EXPECT_TRUE(ts.kindOf(out->tu->globals[4]->type.canonicalType) == compiler::TypeNodeKind::MemberPointer);
        COMPILER_EXPECT_TRUE(ts.kindOf(ts.nodeOf(out->tu->globals[4]->type.canonicalType.id).memberType) == compiler::TypeNodeKind::Function);

        // Aliases with abstract declarators.
        COMPILER_EXPECT_EQ(out->tu->aliases.size(), 4U);
        COMPILER_EXPECT_EQ(ts.formatType(out->tu->aliases[0]->targetType.canonicalType), std::string("int(int, double)*"));
        COMPILER_EXPECT_TRUE(ts.kindOf(ts.pointeeOf(out->tu->aliases[1]->targetType.canonicalType)) == compiler::TypeNodeKind::Array);
        COMPILER_EXPECT_TRUE(ts.kindOf(out->tu->aliases[2]->targetType.canonicalType) == compiler::TypeNodeKind::Array);
        COMPILER_EXPECT_TRUE(ts.kindOf(out->tu->aliases[3]->targetType.canonicalType) == compiler::TypeNodeKind::MemberPointer);

        // Trailing return types and default arguments.
        COMPILER_EXPECT_EQ(out->tu->functions.size(), 3U);
        COMPILER_EXPECT_TRUE(out->tu->functions[0]->hasTrailingReturn);
        COMPILER_EXPECT_TRUE(out->tu->functions[0]->returnType == compiler::TypeKind::Int32);
        COMPILER_EXPECT_TRUE(out->tu->functions[0]->params[1].defaultValue != nullptr);
        COMPILER_EXPECT_TRUE(ts.kindOf(out->tu->functions[1]->returnRichType.canonicalType) == compiler::TypeNodeKind::Pointer);
        COMPILER_EXPECT_TRUE(ts.kindOf(ts.pointeeOf(out->tu->functions[1]->returnRichType.canonicalType)) == compiler::TypeNodeKind::Function);
        COMPILER_EXPECT_TRUE(ts.kindOf(out->tu->functions[2]->params[0].richType.canonicalType) == compiler::TypeNodeKind::Pointer);
        COMPILER_EXPECT_TRUE(ts.kindOf(out->tu->functions[2]->params[1].richType.canonicalType) == compiler::TypeNodeKind::LValueRef);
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
        auto out = parseSnippet(src);
        COMPILER_EXPECT_FALSE(out->diag.hasErrors());
        COMPILER_EXPECT_TRUE(out->tu != nullptr);
        COMPILER_EXPECT_TRUE(out->tu->inlineNamespaces.size() >= 2U);
        COMPILER_EXPECT_TRUE(out->tu->usingDecls.size() >= 2U);

        const compiler::CompileResult res = compileHosted(src);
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
        auto out = parseSnippet(src);
        COMPILER_EXPECT_FALSE(out->diag.hasErrors());
        COMPILER_EXPECT_TRUE(out->tu != nullptr);

        const compiler::StructDecl* complexDecl = nullptr;
        const compiler::StructDecl* unionDecl = nullptr;
        for (const compiler::StructDecl* sd : out->tu->structs) {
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
        COMPILER_EXPECT_TRUE(complexDecl->bases[1].access == compiler::AccessSpecifier::Protected);
        COMPILER_EXPECT_TRUE(complexDecl->friendDecls.size() >= 2U);
        COMPILER_EXPECT_TRUE(complexDecl->fields[0].noUniqueAddress);
        COMPILER_EXPECT_TRUE(complexDecl->fields[1].isMutable);
        COMPILER_EXPECT_TRUE(complexDecl->fields[2].bitfieldWidth != nullptr);
        COMPILER_EXPECT_TRUE(complexDecl->fields[4].access == compiler::AccessSpecifier::Protected);

        const compiler::CompileResult res = compileHosted(src);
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
        auto out = parseSnippet(src);
        COMPILER_EXPECT_FALSE(out->diag.hasErrors());
        COMPILER_EXPECT_TRUE(out->tu != nullptr);

        const std::string execSrc = R"(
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
        const compiler::CompileResult res = compileHosted(execSrc);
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
        auto out = parseSnippet(src);
        COMPILER_EXPECT_FALSE(out->diag.hasErrors());
        COMPILER_EXPECT_TRUE(out->tu != nullptr);

        // Compile and run executable subset verifying multi-dim [], comma, auto(x), unary +, <=>, ::call, int(2.5).
        const std::string execSrc = R"(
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
        const compiler::CompileResult res = compileHosted(execSrc);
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

        const compiler::CompileResult negRawSub = compileHosted("int main() { int a[4] = {1,2,3,4}; return a[1, 2]; }");
        COMPILER_EXPECT_FALSE(negRawSub.success);
    }

    return 0;
}
