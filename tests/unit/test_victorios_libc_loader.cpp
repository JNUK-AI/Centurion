/**
 * @file test_victorios_libc_loader.cpp
 * @brief Unit tests for VictoriOS Stage 3 libc, libm, and dynamic-loader compiler support.
 */
#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/lex/Lexer.hpp"
#include "compiler/lex/Preprocessor.hpp"
#include "compiler/parse/AST.hpp"
#include "compiler/parse/ASTDecl.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/sema/Sema.hpp"
#include "compiler/target/TargetInfo.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace {

struct ParseResult {
    compiler::diag::SourceManager sm;
    compiler::diag::DiagnosticsEngine diags;
    compiler::parse::ASTContext ast;
    compiler::parse::TranslationUnit* tu { nullptr };
};

ParseResult parseSource(const std::string& src)
{
    ParseResult res;
    compiler::lex::Preprocessor pp(res.diags, true);
    const std::string ppText = pp.preprocess("test_stage3.cpp", src);
    const uint32_t fileId    = res.sm.addFile("test_stage3.cpp", ppText);
    compiler::lex::Lexer lexer(res.sm, res.diags, fileId);
    const std::vector<compiler::lex::Token> tokens = lexer.tokenize();
    compiler::parse::Parser parser(tokens, res.ast, res.diags);
    res.tu = parser.parseTranslationUnit();
    return res;
}

const compiler::parse::FunctionDecl* findFunction(const compiler::parse::TranslationUnit* tu, const std::string& name)
{
    if (tu == nullptr) {
        return nullptr;
    }
    for (const compiler::parse::FunctionDecl* fn : tu->functions) {
        if ((fn != nullptr) && (fn->name == name)) {
            return fn;
        }
    }
    return nullptr;
}

const compiler::parse::GlobalVarDecl* findGlobal(const compiler::parse::TranslationUnit* tu, const std::string& name)
{
    if (tu == nullptr) {
        return nullptr;
    }
    for (const compiler::parse::GlobalVarDecl* gv : tu->globals) {
        if ((gv != nullptr) && (gv->name == name)) {
            return gv;
        }
    }
    return nullptr;
}

/**
 * @brief Verify __builtin_bit_cast binds as a primary expression for direct postfix calls and member access.
 * @return Zero on success, non-zero on failure.
 */
int testBuiltinBitCastPrimaryPostfix()
{
    constexpr const char* kSrc = R"(
struct Pair { int a; int b; };
using Fn = int (*)(int);
int callViaBitCast(unsigned long addr) {
    return __builtin_bit_cast(Fn, addr)(42);
}
int memberViaBitCast(unsigned long raw) {
    return __builtin_bit_cast(Pair, raw).a;
}
)";
    ParseResult res            = parseSource(kSrc);
    COMPILER_EXPECT_FALSE(res.diags.hasErrors());
    COMPILER_EXPECT_TRUE(res.tu != nullptr);
    COMPILER_EXPECT_TRUE(findFunction(res.tu, "callViaBitCast") != nullptr);
    COMPILER_EXPECT_TRUE(findFunction(res.tu, "memberViaBitCast") != nullptr);
    return 0;
}

/**
 * @brief Verify unnamed unscoped enumerations with fixed underlying types parse in all scopes.
 * @return Zero on success, non-zero on failure.
 */
int testUnnamedFixedTypeEnums()
{
    constexpr const char* kSrc = R"(
enum : unsigned long { kTopA = 1U, kTopB = 2U };
namespace {
enum : unsigned int { kAnonA = 3U };
}
namespace ns {
enum : unsigned short { kNamedA = 4U };
}
unsigned long sumEnums() {
    return kTopA + kTopB + kAnonA + ns::kNamedA;
}
)";
    ParseResult res            = parseSource(kSrc);
    COMPILER_EXPECT_FALSE(res.diags.hasErrors());
    COMPILER_EXPECT_TRUE(res.tu != nullptr);
    COMPILER_EXPECT_TRUE(res.tu->enums.size() >= 3U);
    return 0;
}

/**
 * @brief Verify #pragma GCC visibility push/pop scopes and GNU visibility attribute overrides.
 * @return Zero on success, non-zero on failure.
 */
int testVisibilityPragmasAndAttrs()
{
    constexpr const char* kSrc = R"(
int g_defaultVar = 1;
#pragma GCC visibility push(hidden)
int g_hiddenVar = 2;
int hiddenFn() { return 1; }
__attribute__((visibility("default"))) int exportedInHidden() { return 2; }
#pragma GCC visibility push(default)
int nestedDefaultFn() { return 3; }
[[gnu::visibility("hidden")]] int attrHiddenInDefault() { return 4; }
#pragma GCC visibility pop
int stillHiddenFn() { return 5; }
#pragma GCC visibility pop
int backToDefaultFn() { return 6; }
)";
    ParseResult res            = parseSource(kSrc);
    COMPILER_EXPECT_FALSE(res.diags.hasErrors());
    COMPILER_EXPECT_TRUE(res.tu != nullptr);

    const auto* gDefault = findGlobal(res.tu, "g_defaultVar");
    const auto* gHidden  = findGlobal(res.tu, "g_hiddenVar");
    COMPILER_EXPECT_TRUE((gDefault != nullptr) && !gDefault->isHiddenVisibility);
    COMPILER_EXPECT_TRUE((gHidden != nullptr) && gHidden->isHiddenVisibility);

    const auto* fHidden        = findFunction(res.tu, "hiddenFn");
    const auto* fExported      = findFunction(res.tu, "exportedInHidden");
    const auto* fNestedDef     = findFunction(res.tu, "nestedDefaultFn");
    const auto* fAttrHidden    = findFunction(res.tu, "attrHiddenInDefault");
    const auto* fStillHidden   = findFunction(res.tu, "stillHiddenFn");
    const auto* fBackToDefault = findFunction(res.tu, "backToDefaultFn");

    COMPILER_EXPECT_TRUE((fHidden != nullptr) && fHidden->isHiddenVisibility);
    COMPILER_EXPECT_TRUE((fExported != nullptr) && !fExported->isHiddenVisibility);
    COMPILER_EXPECT_TRUE((fNestedDef != nullptr) && !fNestedDef->isHiddenVisibility);
    COMPILER_EXPECT_TRUE((fAttrHidden != nullptr) && fAttrHidden->isHiddenVisibility);
    COMPILER_EXPECT_TRUE((fStillHidden != nullptr) && fStillHidden->isHiddenVisibility);
    COMPILER_EXPECT_TRUE((fBackToDefault != nullptr) && !fBackToDefault->isHiddenVisibility);
    return 0;
}

/**
 * @brief Verify unmatched visibility pop and invalid visibility strings diagnose cleanly.
 * @return Zero on success, non-zero on failure.
 */
int testVisibilityDiagnostics()
{
    ParseResult popRes = parseSource("#pragma GCC visibility pop\nint ok() { return 0; }\n");
    COMPILER_EXPECT_TRUE(popRes.diags.hasErrors());

    ParseResult attrRes = parseSource("__attribute__((visibility(\"internal_bad\"))) int bad() { return 0; }\n");
    COMPILER_EXPECT_TRUE(attrRes.diags.hasErrors());
    return 0;
}

bool analyzeSource(const std::string& src)
{
    ParseResult res = parseSource(src);
    if (res.diags.hasErrors() || (res.tu == nullptr)) {
        return false;
    }
    const compiler::target::TargetInfo target = compiler::target::TargetInfo::forLinuxHost();
    compiler::sema::Sema sema(target, res.diags);
    return sema.analyze(res.tu) && !res.diags.hasErrors();
}

/**
 * @brief Verify enclosing-namespace constexpr NTTP resolution in using aliases.
 * @return Zero on success, non-zero on failure.
 */
int testNamespaceNttpInUsingAlias()
{
    constexpr const char* kSrc = R"(
namespace victorios::libc {
inline constexpr unsigned long kCap = 64U;
template <unsigned long Cap = kCap> struct Reg { int a[Cap]; };
using MyReg = Reg<kCap>;
}
int useReg() {
    victorios::libc::MyReg r {};
    return r.a[0];
}
)";
    COMPILER_EXPECT_TRUE(analyzeSource(kSrc));
    return 0;
}

/**
 * @brief Verify free function-pointer values resolve through extern "C" using-namespace directives.
 * @return Zero on success, non-zero on failure.
 */
int testExternCUsingNamespaceFuncPtr()
{
    constexpr const char* kSrc = R"(
namespace a::b::c {
inline constexpr unsigned kInvalid = 1U;
double kSin(double x) { return x; }
double call1(double (*fn)(double), double x) { return fn(x); }
}
extern "C" { using namespace a::b::c;
double mySin(double x) {
    unsigned fl = kInvalid;
    return call1(kSin, x) + static_cast<double>(fl);
}
}
)";
    COMPILER_EXPECT_TRUE(analyzeSource(kSrc));
    return 0;
}

/**
 * @brief Verify function templates see using-namespace symbols at definition point.
 * @return Zero on success, non-zero on failure.
 */
int testTemplateUsingNamespaceLookup()
{
    constexpr const char* kSrc = R"(
namespace a::b::c {
inline constexpr unsigned kInvalid = 1U;
void raiseFlags(unsigned) {}
}
namespace { using namespace a::b::c;
template <class T> T helper(T x) {
    unsigned fl = kInvalid;
    raiseFlags(fl);
    return x;
}
}
extern "C" double entry(double x) {
    return helper(x);
}
)";
    COMPILER_EXPECT_TRUE(analyzeSource(kSrc));

    constexpr const char* kLeakSrc = R"(
namespace inner { int secret = 7; }
int f() {
    { using namespace inner; int x = secret; (void)x; }
    return secret;
}
)";
    COMPILER_EXPECT_FALSE(analyzeSource(kLeakSrc));
    return 0;
}

/**
 * @brief Verify namespace-scoped constexpr aggregate arrays with function pointers.
 * @return Zero on success, non-zero on failure.
 */
int testConstexprAggregateFuncPtrs()
{
    constexpr const char* kSrc = R"(
namespace victorios::libc {
inline bool isPosixDigit(unsigned char c) noexcept { return c >= '0' && c <= '9'; }
inline bool match(unsigned char c) noexcept {
    struct ClassEntry { const char* label; bool (*pred)(unsigned char) noexcept; };
    static constexpr ClassEntry kClasses[] = {
        { "digit", &isPosixDigit },
    };
    return kClasses[0].pred(c);
}
}
bool runMatch(unsigned char c) { return victorios::libc::match(c); }
)";
    COMPILER_EXPECT_TRUE(analyzeSource(kSrc));
    return 0;
}

/**
 * @brief Verify namespace-scoped constexpr long double binary arithmetic and consteval zero-div rejection.
 * @return Zero on success, non-zero on failure.
 */
int testConstexprLongDoubleArithmetic()
{
    constexpr const char* kSrc = R"(
namespace victorios::libc::math_internal {
using LD = long double;
inline constexpr LD kLog2eP1 = 0xb8aa3b295c17f0bcp-63L;
inline constexpr LD kLog2eP2 = 0x8abef95a039fbfe8p-128L;
constexpr LD kLog2e = kLog2eP1 + kLog2eP2;
constexpr LD kDiff = kLog2eP1 - kLog2eP2;
constexpr LD kProd = kLog2eP1 * 2.0L;
constexpr LD kQuot = kLog2eP1 / 2.0L;
}
long double getLog2e() { return victorios::libc::math_internal::kLog2e; }
)";
    COMPILER_EXPECT_TRUE(analyzeSource(kSrc));

    constexpr const char* kDivZeroSrc = R"(
consteval long double badDiv(long double x) { return x / 0.0L; }
constexpr long double v = badDiv(1.0L);
)";
    COMPILER_EXPECT_FALSE(analyzeSource(kDivZeroSrc));

    constexpr const char* kNonConstSrc = R"(
long double runtimeVal = 2.0L;
constexpr long double badConst = runtimeVal + 1.0L;
)";
    COMPILER_EXPECT_FALSE(analyzeSource(kNonConstSrc));
    return 0;
}

/**
 * @brief Verify global-scope lambda initialiser sees earlier globals via using-namespace directive.
 * @return Zero on success, non-zero on failure.
 */
int testGlobalLambdaUsingNamespace()
{
    constexpr const char* kSrc = R"(
namespace victorios::libc::mq_internal {
struct Sem { int namedId; };
constexpr unsigned long kMax = 16U;
Sem g_namedSems[kMax] {};
}
namespace { using namespace victorios::libc::mq_internal;
bool g_init = []() {
    for (unsigned long i = 0U; i < kMax; ++i) {
        g_namedSems[i].namedId = -1;
    }
    return true;
}();
}
)";
    COMPILER_EXPECT_TRUE(analyzeSource(kSrc));
    return 0;
}

uint16_t readU16(const std::vector<uint8_t>& buf, size_t off)
{
    uint16_t v = 0u;
    std::memcpy(&v, buf.data() + off, sizeof(v));
    return v;
}

uint32_t readU32(const std::vector<uint8_t>& buf, size_t off)
{
    uint32_t v = 0u;
    std::memcpy(&v, buf.data() + off, sizeof(v));
    return v;
}

uint64_t readU64(const std::vector<uint8_t>& buf, size_t off)
{
    uint64_t v = 0u;
    std::memcpy(&v, buf.data() + off, sizeof(v));
    return v;
}

struct ElfSectionSpan {
    uint32_t type { 0u };
    uint64_t offset { 0u };
    uint64_t size { 0u };
    uint32_t link { 0u };
    uint64_t entsize { 0u };
};

std::vector<ElfSectionSpan> parseElfSections(const std::vector<uint8_t>& elf)
{
    std::vector<ElfSectionSpan> out;
    if (elf.size() < 64u) {
        return out;
    }
    const uint64_t shoff     = readU64(elf, 40u);
    const uint16_t shentsize = readU16(elf, 58u);
    const uint16_t shnum     = readU16(elf, 60u);
    for (uint16_t i = 0u; i < shnum; ++i) {
        const size_t base = static_cast<size_t>(shoff) + static_cast<size_t>(i) * shentsize;
        if (base + 64u > elf.size()) {
            break;
        }
        out.push_back(ElfSectionSpan { readU32(elf, base + 4u), readU64(elf, base + 24u), readU64(elf, base + 32u),
            readU32(elf, base + 40u), readU64(elf, base + 56u) });
    }
    return out;
}

std::string readCString(const std::vector<uint8_t>& elf, uint64_t strOff, uint64_t strSize, uint32_t nameIdx)
{
    if (nameIdx >= strSize) {
        return {};
    }
    const size_t start = static_cast<size_t>(strOff) + nameIdx;
    const size_t end   = static_cast<size_t>(strOff + strSize);
    size_t cur         = start;
    while ((cur < end) && (cur < elf.size()) && (elf[cur] != 0u)) {
        ++cur;
    }
    return std::string(reinterpret_cast<const char*>(elf.data() + start), cur - start);
}

bool findSymbolOther(const std::vector<uint8_t>& elf, const std::string& target, uint8_t& outOther)
{
    const std::vector<ElfSectionSpan> secs = parseElfSections(elf);
    for (const ElfSectionSpan& sec : secs) {
        if ((sec.type != 2u) || (sec.entsize < 24u) || (sec.link >= secs.size())) {
            continue;
        }
        const ElfSectionSpan& str = secs[sec.link];
        const size_t count        = static_cast<size_t>(sec.size / sec.entsize);
        for (size_t i = 0u; i < count; ++i) {
            const size_t base = static_cast<size_t>(sec.offset) + i * static_cast<size_t>(sec.entsize);
            if (readCString(elf, str.offset, str.size, readU32(elf, base)) == target) {
                outOther = elf[base + 5u];
                return true;
            }
        }
    }
    return false;
}

bool findTextRelocType(const std::vector<uint8_t>& elf, const std::string& target, uint32_t& outType)
{
    const std::vector<ElfSectionSpan> secs = parseElfSections(elf);
    for (const ElfSectionSpan& sec : secs) {
        if ((sec.type != 4u) || (sec.entsize < 24u) || (sec.link >= secs.size())) {
            continue;
        }
        const ElfSectionSpan& sym = secs[sec.link];
        if ((sym.entsize < 24u) || (sym.link >= secs.size())) {
            continue;
        }
        const ElfSectionSpan& str = secs[sym.link];
        const size_t count        = static_cast<size_t>(sec.size / sec.entsize);
        for (size_t i = 0u; i < count; ++i) {
            const size_t base     = static_cast<size_t>(sec.offset) + i * static_cast<size_t>(sec.entsize);
            const uint64_t rInfo  = readU64(elf, base + 8u);
            const uint32_t symIdx = static_cast<uint32_t>(rInfo >> 32u);
            const size_t symBase  = static_cast<size_t>(sym.offset) + symIdx * static_cast<size_t>(sym.entsize);
            if (readCString(elf, str.offset, str.size, readU32(elf, symBase)) == target) {
                outType = static_cast<uint32_t>(rInfo & 0xFFFFFFFFu);
                return true;
            }
        }
    }
    return false;
}

/**
 * @brief Verify STV_HIDDEN (st_other == 2), STV_DEFAULT (0), and -fPIC GotPcRel vs PC32 relocations.
 * @return Zero on success, non-zero on failure.
 */
int testElfHiddenVisibilityAndPicRelocs()
{
    constexpr const char* kSrc = R"(
extern "C" {
__attribute__((visibility("hidden"))) int g_hiddenVal = 7;
extern int g_defaultExt;
__attribute__((visibility("hidden"))) int hiddenHelper() { return g_hiddenVal; }
__attribute__((visibility("default"))) int defaultEntry() { return hiddenHelper() + g_defaultExt; }
}
)";
    compiler::driver::CompileOptions opts;
    opts.outputKind                           = compiler::x64::ELFOutputKind::RelocatableObject;
    opts.isPic                                = true;
    opts.inputPath                            = "vis_pic.cpp";
    const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(kSrc, opts);
    COMPILER_EXPECT_TRUE(res.success);

    uint8_t other = 255u;
    COMPILER_EXPECT_TRUE(findSymbolOther(res.elfBytes, "g_hiddenVal", other));
    COMPILER_EXPECT_EQ(other, static_cast<uint8_t>(2u));
    COMPILER_EXPECT_TRUE(findSymbolOther(res.elfBytes, "hiddenHelper", other));
    COMPILER_EXPECT_EQ(other, static_cast<uint8_t>(2u));
    COMPILER_EXPECT_TRUE(findSymbolOther(res.elfBytes, "defaultEntry", other));
    COMPILER_EXPECT_EQ(other, static_cast<uint8_t>(0u));

    uint32_t relocType = 0u;
    COMPILER_EXPECT_TRUE(findTextRelocType(res.elfBytes, "g_defaultExt", relocType));
    COMPILER_EXPECT_EQ(relocType, 9u); // R_X86_64_GOTPCREL
    COMPILER_EXPECT_TRUE(findTextRelocType(res.elfBytes, "g_hiddenVal", relocType));
    COMPILER_EXPECT_EQ(relocType, 2u); // R_X86_64_PC32
    return 0;
}

/**
 * @brief Verify __builtin_{add,sub,mul}_overflow type-checking and object emission.
 * @return Zero on success, non-zero on failure.
 */
int testOverflowBuiltins()
{
    constexpr const char* kSrc = R"(
bool testSigned(long long a, long long b, long long* out) {
    return __builtin_add_overflow(a, b, out) || __builtin_sub_overflow(a, b, out)
        || __builtin_mul_overflow(a, b, out);
}
bool testUnsigned(unsigned int a, unsigned int b, unsigned int* out) {
    return __builtin_add_overflow(a, b, out) || __builtin_sub_overflow(a, b, out)
        || __builtin_mul_overflow(a, b, out);
}
)";
    compiler::driver::CompileOptions opts;
    opts.outputKind = compiler::x64::ELFOutputKind::RelocatableObject;
    opts.inputPath  = "ovf_builtins.cpp";
    COMPILER_EXPECT_TRUE(compiler::driver::CompilerDriver::compileSource(kSrc, opts).success);
    return 0;
}

/**
 * @brief Verify braced-init-list argument on non-deduced member function template parameter.
 * @return Zero on success, non-zero on failure.
 */
int testGetDelimBraceInitMemberTemplate()
{
    constexpr const char* kSrc = R"(
struct FileStream { int x; };
struct DelimBuffer { char** ptr; unsigned long* size; };
template <typename B>
struct StreamOps {
    template <typename ReallocFn>
    static long getDelim(DelimBuffer buf, int delim, FileStream* s, ReallocFn&& fn, int& err) {
        (void)delim; (void)s; (void)fn; (void)err;
        return buf.ptr ? 1 : 0;
    }
};
struct Backend {};
long testCall(char** lp, unsigned long* n, FileStream* s) {
    int err = 0;
    return StreamOps<Backend>::getDelim({ lp, n }, 10, s, [](void* p, unsigned long sz) -> void* {
        (void)sz;
        return p;
    }, err);
}
)";
    COMPILER_EXPECT_TRUE(analyzeSource(kSrc));
    return 0;
}

/**
 * @brief Verify typedef struct array element size and subscript reference binding.
 * @return Zero on success, non-zero on failure.
 */
int testTypedefStructArraySubscriptRef()
{
    constexpr const char* kSrc = R"(
namespace ns {
typedef struct {
    unsigned long x;
} sem_t;
sem_t g_arr[4] {};
static_assert(sizeof(g_arr) == 32);
static_assert(sizeof(g_arr[0]) == 8);
static void mapNamed(sem_t& sem, unsigned long id) { sem.x = id; }
void testCall(int slot, unsigned long id) {
    mapNamed(g_arr[static_cast<unsigned long>(slot)], id);
}
}
)";
    COMPILER_EXPECT_TRUE(analyzeSource(kSrc));
    return 0;
}

bool runCaptureCommand(const std::string& cmd, std::string& outStdout)
{
    outStdout.clear();
    FILE* pipe = ::popen(cmd.c_str(), "r");
    if (pipe == nullptr) {
        return false;
    }
    char buf[512];
    while (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
        outStdout.append(buf);
    }
    const int status = ::pclose(pipe);
    return (status != -1) && WIFEXITED(status) && (WEXITSTATUS(status) == 0);
}

/**
 * @brief Compile two -fPIC -O2 units, link via ld.lld -shared, and verify .dynsym visibility.
 * @return Zero on success, non-zero on failure.
 */
int testSharedObjectPicLinkAndVisibility()
{
    constexpr const char* kSrcA = R"(
extern "C" {
#pragma GCC visibility push(hidden)
int stage3InternalHelper(int x) { return x + 1; }
#pragma GCC visibility pop
__attribute__((visibility("default"))) int stage3ExportedApi(int x) {
    return stage3InternalHelper(x) * 2;
}
}
)";
    constexpr const char* kSrcB = R"(
extern "C" {
extern int g_stage3ExternalGlobal;
extern int stage3ExportedApi(int x);
__attribute__((visibility("default"))) int stage3ClientApi(int x) {
    return stage3ExportedApi(x) + g_stage3ExternalGlobal;
}
}
)";
    compiler::driver::CompileOptions opts;
    opts.mode                                  = compiler::target::TargetMode::FreestandingKernel;
    opts.outputKind                            = compiler::x64::ELFOutputKind::RelocatableObject;
    opts.optLevel                              = compiler::target::OptLevel::O2;
    opts.isPic                                 = true;
    opts.inputPath                             = "stage3_a.cpp";
    const compiler::driver::CompileResult resA = compiler::driver::CompilerDriver::compileSource(kSrcA, opts);
    opts.inputPath                             = "stage3_b.cpp";
    const compiler::driver::CompileResult resB = compiler::driver::CompilerDriver::compileSource(kSrcB, opts);
    COMPILER_EXPECT_TRUE(resA.success && resB.success);

    const std::filesystem::path tmpDir
        = std::filesystem::temp_directory_path() / ("ccc_stage3_so_test_" + std::to_string(::getpid()));
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);
    const std::filesystem::path objA  = tmpDir / "a.o";
    const std::filesystem::path objB  = tmpDir / "b.o";
    const std::filesystem::path outSo = tmpDir / "libstage3_test.so";
    COMPILER_EXPECT_TRUE(compiler::x64::ELF64Writer::writeToFile(objA.string(), resA.elfBytes, false));
    COMPILER_EXPECT_TRUE(compiler::x64::ELF64Writer::writeToFile(objB.string(), resB.elfBytes, false));

    std::string cmdOut;
    const std::string linkCmd = "/usr/bin/ld.lld -shared -z max-page-size=0x1000 --hash-style=sysv "
                                "-soname libstage3_test.so -o "
        + outSo.string() + " " + objA.string() + " " + objB.string();
    const bool linked = runCaptureCommand(linkCmd, cmdOut);
    std::string dynSyms;
    const bool readOk = linked && runCaptureCommand("/usr/bin/readelf -W --dyn-syms " + outSo.string(), dynSyms);
    std::filesystem::remove_all(tmpDir, ec);

    COMPILER_EXPECT_TRUE(linked);
    COMPILER_EXPECT_TRUE(readOk);
    COMPILER_EXPECT_TRUE(dynSyms.find("stage3ExportedApi") != std::string::npos);
    COMPILER_EXPECT_TRUE(dynSyms.find("stage3ClientApi") != std::string::npos);
    COMPILER_EXPECT_TRUE(dynSyms.find("stage3InternalHelper") == std::string::npos);
    COMPILER_EXPECT_TRUE(dynSyms.find("HIDDEN") == std::string::npos);
    return 0;
}

/**
 * @brief Verify explicitly weak functions are never inlined at -O2 and retain PLT32 relocations.
 * @return Zero on success, non-zero on failure.
 */
int testWeakHookNotInlinedAtO2()
{
    constexpr const char* kSrc = R"(
extern "C" __attribute__((weak)) int stage3WeakHook(int x) {
    (void)x;
    return 0;
}
extern "C" int stage3CallWeakHook(int x) {
    return stage3WeakHook(x);
}
)";
    compiler::driver::CompileOptions opts;
    opts.mode                                 = compiler::target::TargetMode::FreestandingKernel;
    opts.outputKind                           = compiler::x64::ELFOutputKind::RelocatableObject;
    opts.optLevel                             = compiler::target::OptLevel::O2;
    opts.isPic                                = true;
    opts.functionSections                     = true;
    opts.inputPath                            = "weak_hook.cpp";
    const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(kSrc, opts);
    COMPILER_EXPECT_TRUE(res.success);

    uint32_t relocType = 0u;
    COMPILER_EXPECT_TRUE(findTextRelocType(res.elfBytes, "stage3WeakHook", relocType));
    COMPILER_EXPECT_EQ(relocType, 4u); // R_X86_64_PLT32
    return 0;
}

} // namespace

/**
 * @brief Execute VictoriOS Stage 3 Phase 001 through 005 unit tests.
 * @return Zero when all checks pass.
 */
int main()
{
    return testBuiltinBitCastPrimaryPostfix() | testUnnamedFixedTypeEnums() | testVisibilityPragmasAndAttrs()
        | testVisibilityDiagnostics() | testNamespaceNttpInUsingAlias() | testExternCUsingNamespaceFuncPtr()
        | testTemplateUsingNamespaceLookup() | testConstexprAggregateFuncPtrs() | testConstexprLongDoubleArithmetic()
        | testGlobalLambdaUsingNamespace() | testElfHiddenVisibilityAndPicRelocs() | testOverflowBuiltins()
        | testGetDelimBraceInitMemberTemplate() | testTypedefStructArraySubscriptRef()
        | testSharedObjectPicLinkAndVisibility() | testWeakHookNotInlinedAtO2();
}
