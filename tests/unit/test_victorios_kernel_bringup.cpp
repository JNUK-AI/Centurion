/**
 * @file test_victorios_kernel_bringup.cpp
 * @brief Unit, regression, and CLI driver tests for VictoriOS freestanding kernel bring-up.
 * @verifies REQ-SYSV-3.5.1-02
 * @verifies REQ-ARCH-DRV-02
 */

#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/target/TargetInfo.hpp"
#include "compiler/x64/MIRVerifier.hpp"
#include "compiler/x64/X64Machine.hpp"

#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

/**
 * @brief Execute a subprocess without invoking a shell and return its exit status.
 * @param args Argument vector beginning with executable path.
 * @return Exit status code, or -1 on fork/exec failure.
 */
int runProcess(const std::vector<std::string>& args)
{
    if (args.empty()) {
        return -1;
    }
    std::vector<std::string> mutableArgs = args;
    std::vector<char*> argv;
    argv.reserve(mutableArgs.size() + 1u);
    for (std::string& item : mutableArgs) {
        argv.push_back(item.data());
    }
    argv.push_back(nullptr);

    const pid_t pid = ::fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }
    int status = 0;
    if (::waitpid(pid, &status, 0) < 0) {
        return -1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/**
 * @brief Read an entire text file into a std::string.
 * @param path Filesystem path to read.
 * @return File contents, or empty string on error.
 */
std::string readTextFile(const std::filesystem::path& path)
{
    std::ifstream in(path);
    if (!in) {
        return {};
    }
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

/**
 * @brief Verify Phase 001 TargetInfo defaults for kernel, userspace, and Linux profiles.
 * @return Zero on success, non-zero on failure.
 */
int testTargetProfileHardeningDefaults()
{
    const compiler::target::TargetInfo kernel = compiler::target::TargetInfo::forVictoriosKernel();
    COMPILER_EXPECT_TRUE(kernel.isFreestanding);
    COMPILER_EXPECT_TRUE(kernel.disableRedZone);
    COMPILER_EXPECT_FALSE(kernel.disableSse);
    COMPILER_EXPECT_FALSE(kernel.noThreadsafeStatics);
    COMPILER_EXPECT_FALSE(kernel.noBuiltin);
    COMPILER_EXPECT_FALSE(kernel.stackProtectorStrong);
    COMPILER_EXPECT_FALSE(kernel.stackProtectorGlobalGuard);

    const compiler::target::TargetInfo user = compiler::target::TargetInfo::forVictoriosUserspace();
    COMPILER_EXPECT_FALSE(user.disableSse);
    COMPILER_EXPECT_FALSE(user.noThreadsafeStatics);
    COMPILER_EXPECT_FALSE(user.noBuiltin);
    COMPILER_EXPECT_FALSE(user.stackProtectorStrong);
    COMPILER_EXPECT_FALSE(user.stackProtectorGlobalGuard);

    const compiler::target::TargetInfo host = compiler::target::TargetInfo::forLinuxHost();
    COMPILER_EXPECT_FALSE(host.disableSse);
    COMPILER_EXPECT_FALSE(host.noThreadsafeStatics);
    COMPILER_EXPECT_FALSE(host.noBuiltin);
    COMPILER_EXPECT_FALSE(host.stackProtectorStrong);
    COMPILER_EXPECT_FALSE(host.stackProtectorGlobalGuard);
    return 0;
}

/**
 * @brief Verify Phase 001 CompileOptions depfile emission and CLI kernel flag acceptance.
 * @return Zero on success, non-zero on failure.
 */
int testCliKernelFlagsAndDepFileEmission()
{
    const std::filesystem::path tmpDir
        = std::filesystem::temp_directory_path() / ("ccc_vkern_p1_" + std::to_string(::getpid()));
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir / "inc", ec);

    const std::filesystem::path hdrPath = tmpDir / "inc" / "kern_hdr.hpp";
    const std::filesystem::path srcPath = tmpDir / "kern_unit.cpp";
    const std::filesystem::path objPath = tmpDir / "kern_unit.o";
    const std::filesystem::path depPath = tmpDir / "kern_unit.d";

    {
        std::ofstream macroOut(tmpDir / "inc" / "kern_macro.hpp");
        macroOut << "#define KERN_MAGIC 42\n";
        std::ofstream hdrOut(hdrPath);
        hdrOut << "#pragma once\n#include \"kern_macro.hpp\"\ninline constexpr int kMagicVal = KERN_MAGIC;\n";
        std::ofstream srcOut(srcPath);
        srcOut << "#include \"kern_hdr.hpp\"\nextern \"C\" int kernEntry() { return kMagicVal; }\n";
    }

    compiler::driver::CompileOptions opts;
    opts.mode                      = compiler::target::TargetMode::FreestandingKernel;
    opts.outputKind                = compiler::x64::ELFOutputKind::RelocatableObject;
    opts.inputPath                 = srcPath.string();
    opts.outputPath                = objPath.string();
    opts.includeDirs               = { (tmpDir / "inc").string() };
    opts.disableRedZone            = true;
    opts.useKernelCodeModel        = true;
    opts.noExceptions              = true;
    opts.noRtti                    = true;
    opts.disableSse                = true;
    opts.noThreadsafeStatics       = true;
    opts.noBuiltin                 = true;
    opts.stackProtectorStrong      = true;
    opts.stackProtectorGlobalGuard = true;
    opts.emitDepFile               = true;
    opts.depFilePath               = depPath.string();
    opts.depTargetName             = "custom_kern_unit.o";

    const compiler::driver::CompileResult apiRes = compiler::driver::CompilerDriver::compileFile(opts);
    COMPILER_EXPECT_TRUE(apiRes.success);
    COMPILER_EXPECT_TRUE(std::filesystem::is_regular_file(objPath, ec));
    COMPILER_EXPECT_TRUE(std::filesystem::is_regular_file(depPath, ec));
    const std::string depText = readTextFile(depPath);
    COMPILER_EXPECT_TRUE(depText.find("custom_kern_unit.o:") != std::string::npos);
    COMPILER_EXPECT_TRUE(depText.find("kern_unit.cpp") != std::string::npos);
    COMPILER_EXPECT_TRUE(depText.find("kern_hdr.hpp") != std::string::npos);
    COMPILER_EXPECT_TRUE(depText.find("kern_macro.hpp") != std::string::npos);

#ifdef COMPILER_CCC_BIN_PATH
    const std::filesystem::path cliObjPath = tmpDir / "cli_kern.o";
    const std::filesystem::path cliDepPath = tmpDir / "cli_kern.d";
    const std::vector<std::string> cliArgs {
        COMPILER_CCC_BIN_PATH,
        "--target=x86_64-unknown-none-elf",
        "-std=c++23",
        "-O2",
        "-ffreestanding",
        "-fno-exceptions",
        "-fno-rtti",
        "-fno-threadsafe-statics",
        "-fno-builtin",
        "-fstack-protector-strong",
        "-mstack-protector-guard=global",
        "-mno-red-zone",
        "-mno-mmx",
        "-mno-sse",
        "-mno-sse2",
        "-mcmodel=kernel",
        "-fPIE",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-Wpedantic",
        "-MD",
        "-MT",
        cliObjPath.string(),
        "-MF",
        cliDepPath.string(),
        "-I",
        (tmpDir / "inc").string(),
        "-c",
        srcPath.string(),
        "-o",
        cliObjPath.string(),
    };
    COMPILER_EXPECT_EQ(runProcess(cliArgs), 0);
    COMPILER_EXPECT_TRUE(std::filesystem::is_regular_file(cliObjPath, ec));
    COMPILER_EXPECT_TRUE(std::filesystem::is_regular_file(cliDepPath, ec));
    const std::string cliDepText = readTextFile(cliDepPath);
    COMPILER_EXPECT_TRUE(cliDepText.find("kern_hdr.hpp") != std::string::npos);
#endif

    std::filesystem::remove_all(tmpDir, ec);
    return 0;
}

/**
 * @brief Compile in-memory freestanding kernel C++23 source at -O2.
 * @param src Source buffer to compile.
 * @return CompileResult from CompilerDriver.
 */
compiler::driver::CompileResult compileFreestandingO2(const std::string& src)
{
    compiler::driver::CompileOptions opts;
    opts.mode               = compiler::target::TargetMode::FreestandingKernel;
    opts.outputKind         = compiler::x64::ELFOutputKind::RelocatableObject;
    opts.optLevel           = compiler::target::OptLevel::O2;
    opts.disableRedZone     = true;
    opts.useKernelCodeModel = true;
    opts.noExceptions       = true;
    opts.noRtti             = true;
    return compiler::driver::CompilerDriver::compileSource(src, opts);
}

/**
 * @brief Verify Phase 002 struct-field concept constraints across namespaces and negative rejection.
 * @return Zero on success, non-zero on failure.
 */
int testPhase2StructFieldConceptsAndCache()
{
    const std::string validSrc = R"cpp(
        using uint32_t = unsigned int;
        using uint64_t = unsigned long;
        using uintptr_t = unsigned long;
        namespace v::types {
            template <typename T, typename U> struct IsSame { static constexpr bool value = false; };
            template <typename T> struct IsSame<T, T> { static constexpr bool value = true; };
            template <typename T, typename U> concept SameAs = IsSame<T, U>::value && IsSame<U, T>::value;
        }
        namespace v::hal {
            template <typename T>
            concept MmioDevice = requires(uintptr_t b, uint32_t o, uint32_t val) {
                { T::read32(b, o) } -> v::types::SameAs<uint32_t>;
                { T::write32(b, o, val) } -> v::types::SameAs<void>;
            };
            template <typename T>
            concept Mmio64Device = MmioDevice<T> && requires(uintptr_t b, uint32_t o, uint64_t val) {
                { T::read64(b, o) } -> v::types::SameAs<uint64_t>;
                { T::write64(b, o, val) } -> v::types::SameAs<void>;
            };
            struct VolatileMmio {
                static inline uint32_t read32(uintptr_t, uint32_t) noexcept { return 1U; }
                static inline void write32(uintptr_t, uint32_t, uint32_t) noexcept {}
                static inline uint64_t read64(uintptr_t, uint32_t) noexcept { return 2UL; }
                static inline void write64(uintptr_t, uint32_t, uint64_t) noexcept {}
            };
            static_assert(MmioDevice<VolatileMmio>);
            static_assert(Mmio64Device<VolatileMmio>);
            template <MmioDevice Mmio> class LocalApic { public: uint32_t ping() const { return Mmio::read32(0, 0); } };
            template <Mmio64Device Mmio> class IommuVtd { public: uint64_t ping() const { return Mmio::read64(0, 0); } };
        }
        namespace v::kern {
            struct LocalMmio {
                static inline uint32_t read32(uintptr_t, uint32_t) noexcept { return 3U; }
                static inline void write32(uintptr_t, uint32_t, uint32_t) noexcept {}
            };
            static_assert(v::hal::MmioDevice<LocalMmio>);
            struct State {
                v::hal::LocalApic<v::hal::VolatileMmio> lapic {};
                v::hal::IommuVtd<v::hal::VolatileMmio> iommu {};
            };
            extern "C" uint64_t checkState() {
                State s {};
                return s.lapic.ping() + s.iommu.ping();
            }
        }
    )cpp";
    COMPILER_EXPECT_TRUE(compileFreestandingO2(validSrc).success);

    const std::string invalidSrc = R"cpp(
        namespace v::hal {
            template <typename T> concept HasPing = requires { T::ping(); };
            struct BadMmio {};
            template <HasPing M> struct Dev {};
        }
        namespace v::kern {
            struct State { v::hal::Dev<v::hal::BadMmio> d {}; };
        }
    )cpp";
    COMPILER_EXPECT_FALSE(compileFreestandingO2(invalidSrc).success);
    return 0;
}

/**
 * @brief Verify Phase 002 empty-angle default NTTPs and enclosing NTTP scope in member templates.
 * @return Zero on success, non-zero on failure.
 */
int testPhase2EmptyAngleDefaultAndEnclosingNttps()
{
    const std::string src = R"cpp(
        using size_t = unsigned long;
        using uint64_t = unsigned long;
        namespace v::mm {
            inline constexpr size_t kMaxRegions = 4UL;
            inline constexpr size_t kMaxPages = 8UL;
            template <typename B> concept FrameBackend = requires(B& b, uint64_t p) { b.freeFrame(p); };
            template <size_t MaxRegions = kMaxRegions, size_t MaxPages = kMaxPages>
            class SharedRegionTable {
            public:
                bool createFromPages(uint64_t count, uint64_t& outId) noexcept {
                    if (count > MaxPages) return false;
                    outId = MaxRegions + count;
                    return true;
                }
                template <FrameBackend Backend>
                bool destroy(uint64_t id, Backend& backend) noexcept {
                    for (size_t i = 0UL; i < MaxRegions; ++i) {
                        if (i == id) {
                            backend.freeFrame(MaxPages);
                            return true;
                        }
                    }
                    return false;
                }
            };
        }
        namespace v::kern {
            struct DummyBackend { void freeFrame(uint64_t) noexcept {} };
            struct State { v::mm::SharedRegionTable<> sharedRegions {}; };
            extern "C" uint64_t testTable() {
                State st {};
                DummyBackend b {};
                uint64_t id = 0UL;
                if (!st.sharedRegions.createFromPages(2UL, id)) return 0UL;
                (void)st.sharedRegions.destroy(1UL, b);
                return id;
            }
        }
    )cpp";
    COMPILER_EXPECT_TRUE(compileFreestandingO2(src).success);
    return 0;
}

/**
 * @brief Verify Phase 002 direct-brace unsized array bound deduction and arrow-call pointee constness.
 * @return Zero on success, non-zero on failure.
 */
int testPhase2ArrayBoundsAndArrowConstness()
{
    const std::string validSrc = R"cpp(
        using size_t = unsigned long;
        using uint32_t = unsigned int;
        template <typename T> class Span {
        public:
            constexpr Span(T* d, size_t n) noexcept : m_d(d), m_n(n) {}
            template <size_t N> constexpr Span(T (&arr)[N]) noexcept : m_d(arr), m_n(N) {}
            constexpr T* begin() const noexcept { return m_d; }
            constexpr T* end() const noexcept { return m_d + m_n; }
            constexpr size_t size() const noexcept { return m_n; }
        private:
            T* m_d;
            size_t m_n;
        };
        struct Entry { uint32_t slot; uint32_t rights; };
        size_t sumEntries(Span<const Entry> entries) noexcept {
            size_t acc = 0UL;
            for (const Entry& e : entries) { acc += e.slot + e.rights; }
            return acc;
        }
        struct CNode {
            uint32_t state { 1U };
            bool revoke(uint32_t slot) noexcept { state = slot; return true; }
        };
        namespace dim_a { inline constexpr size_t kRows = 4UL; }
        namespace dim_b { inline constexpr size_t kCols = 8UL; }
        struct MultiGrid { unsigned long cells[dim_a::kRows][dim_b::kCols] {}; };
        static_assert(sizeof(MultiGrid) == 256UL);
        struct OuterCache {
            static constexpr size_t kMaxImages = 4UL;
            static constexpr size_t kMaxPages = 128UL;
            struct Item { const unsigned char* p { nullptr }; size_t s { 0 }; size_t c { 0 }; unsigned long rv[kMaxPages] {}; unsigned long ph[kMaxPages] {}; };
            Item items[kMaxImages] {};
        };
        static_assert(sizeof(OuterCache) == 8288UL);
        struct PtrTableLayout {
            const size_t (&argvVirt)[4];
            const size_t (&envpVirt)[4];
            size_t cursor;
        };
        static_assert(sizeof(PtrTableLayout) == 24UL);
        struct Tcb { CNode* rootCNode { nullptr }; };
        extern "C" size_t testBoth(const Tcb* caller) {
            const size_t av[4] { 1UL, 2UL, 3UL, 4UL };
            const size_t ev[4] { 10UL, 20UL, 30UL, 40UL };
            const PtrTableLayout ptl { av, ev, 99UL };
            const Entry entries[] {
                { 1U, 10U },
                { 2U, 20U },
            };
            size_t directAcc = ptl.argvVirt[1] + ptl.envpVirt[2] + ptl.cursor;
            for (const Entry& item : entries) { directAcc += item.slot; }
            if (caller != nullptr && caller->rootCNode != nullptr) {
                (void)caller->rootCNode->revoke(7U);
            }
            return directAcc + sumEntries(entries);
        }
    )cpp";
    COMPILER_EXPECT_TRUE(compileFreestandingO2(validSrc).success);

    const std::string invalidConstPointee = R"cpp(
        struct CNode { bool revoke(unsigned int) noexcept { return true; } };
        struct Tcb { const CNode* rootCNode { nullptr }; };
        void bad(const Tcb* caller) { (void)caller->rootCNode->revoke(1U); }
    )cpp";
    COMPILER_EXPECT_FALSE(compileFreestandingO2(invalidConstPointee).success);
    return 0;
}

/**
 * @brief Execute a standalone Linux ELF64 binary and return its exit code.
 * @param elfBytes Executable ELF64 buffer.
 * @param tag Temporary file suffix.
 * @return Exit status code, or -1 on error.
 */
int runLinuxElf(const std::vector<uint8_t>& elfBytes, const std::string& tag)
{
    const std::filesystem::path tmpExe
        = std::filesystem::temp_directory_path() / ("ccc_vkern_" + tag + "_" + std::to_string(::getpid()));
    if (!compiler::x64::ELF64Writer::writeToFile(tmpExe.string(), elfBytes, true)) {
        return -1;
    }
    const int rc = runProcess({ tmpExe.string() });
    std::error_code ec;
    std::filesystem::remove(tmpExe, ec);
    return rc;
}

/**
 * @brief Verify Phase 003 -fno-threadsafe-statics guardless init and -fno-builtin preservation.
 * @return Zero on success, non-zero on failure.
 */
int testPhase3NoThreadsafeStaticsAndNoBuiltin()
{
    const std::string kernelSrc = R"cpp(
        using size_t = unsigned long;
        extern "C" int computeSeed() noexcept;
        struct KernelBox { int val; KernelBox() noexcept : val(computeSeed()) {} };
        extern "C" KernelBox& kernelBox() noexcept { static KernelBox box {}; return box; }
        extern "C" void* memcpy(void* dst, const void* src, size_t n) noexcept {
            auto* d = static_cast<unsigned char*>(dst);
            const auto* s = static_cast<const unsigned char*>(src);
            for (size_t i = 0UL; i < n; ++i) { d[i] = s[i]; }
            return dst;
        }
    )cpp";
    compiler::driver::CompileOptions kOpts;
    kOpts.mode                                 = compiler::target::TargetMode::FreestandingKernel;
    kOpts.outputKind                           = compiler::x64::ELFOutputKind::RelocatableObject;
    kOpts.optLevel                             = compiler::target::OptLevel::O2;
    kOpts.disableRedZone                       = true;
    kOpts.useKernelCodeModel                   = true;
    kOpts.noExceptions                         = true;
    kOpts.noRtti                               = true;
    kOpts.noThreadsafeStatics                  = true;
    kOpts.noBuiltin                            = true;
    const compiler::driver::CompileResult kRes = compiler::driver::CompilerDriver::compileSource(kernelSrc, kOpts);
    COMPILER_EXPECT_TRUE(kRes.success);
    const std::string elfRaw(reinterpret_cast<const char*>(kRes.elfBytes.data()), kRes.elfBytes.size());
    COMPILER_EXPECT_TRUE(elfRaw.find("__cxa_guard_acquire") == std::string::npos);
    COMPILER_EXPECT_TRUE(elfRaw.find("__cxa_guard_release") == std::string::npos);

    const std::string hostedSrc = R"cpp(
        int g_ctorCalls = 0;
        struct SubItem { int tag { -1 }; unsigned long base { 0x2000UL }; };
        struct InnerTbl { unsigned long nextId { 1UL }; };
        struct Box {
            int v;
            Box() noexcept : v(++g_ctorCalls * 10) {}
        };
        struct StaticAgg {
            InnerTbl tbl {};
            SubItem items[3] {};
        };
        Box& getBox() noexcept { static Box b {}; return b; }
        StaticAgg& getAgg() noexcept { static StaticAgg agg {}; return agg; }
        int main() {
            if (getBox().v != 10 || getBox().v != 10 || g_ctorCalls != 1) return 1;
            StaticAgg& ag = getAgg();
            return (ag.tbl.nextId == 1UL && ag.items[2].tag == -1 && ag.items[2].base == 0x2000UL) ? 0 : 2;
        }
    )cpp";
    compiler::driver::CompileOptions hObjOpts;
    hObjOpts.mode                = compiler::target::TargetMode::HostedUserspace;
    hObjOpts.targetTriple        = "x86_64-unknown-linux-gnu";
    hObjOpts.outputKind          = compiler::x64::ELFOutputKind::RelocatableObject;
    hObjOpts.optLevel            = compiler::target::OptLevel::O2;
    hObjOpts.noThreadsafeStatics = true;
    const compiler::driver::CompileResult hObjRes
        = compiler::driver::CompilerDriver::compileSource(hostedSrc, hObjOpts);
    COMPILER_EXPECT_TRUE(hObjRes.success);
    const std::string hObjRaw(reinterpret_cast<const char*>(hObjRes.elfBytes.data()), hObjRes.elfBytes.size());
    COMPILER_EXPECT_TRUE(hObjRaw.find("__cxa_guard_acquire") == std::string::npos);
    COMPILER_EXPECT_TRUE(hObjRaw.find("__cxa_guard_release") == std::string::npos);

    compiler::driver::CompileOptions hOpts     = hObjOpts;
    hOpts.outputKind                           = compiler::x64::ELFOutputKind::StaticExecutable;
    const compiler::driver::CompileResult hRes = compiler::driver::CompilerDriver::compileSource(hostedSrc, hOpts);
    COMPILER_EXPECT_TRUE(hRes.success);
    COMPILER_EXPECT_EQ(runLinuxElf(hRes.elfBytes, "p3_statics"), 0);
    return 0;
}

/**
 * @brief Verify Phase 003 __atomic_*_fetch validation and single-evaluation lowering.
 * @return Zero on success, non-zero on failure.
 */
int testPhase3AtomicFetchBuiltins()
{
    const std::string src = R"cpp(
        using uint64_t = unsigned long;
        uint64_t stepArg(int* calls, uint64_t v) noexcept { ++(*calls); return v; }
        int main() {
            uint64_t val = 10UL;
            int calls = 0;
            volatile unsigned int m32 = 0x40U;
            volatile uint64_t m64 = (1UL << 37U);
            if (__atomic_add_fetch(&val, stepArg(&calls, 5UL), __ATOMIC_RELAXED) != 15UL) return 1;
            if (__atomic_sub_fetch(&val, stepArg(&calls, 3UL), __ATOMIC_ACQUIRE) != 12UL) return 2;
            if (__atomic_or_fetch(&val, stepArg(&calls, 3UL), __ATOMIC_RELEASE) != 15UL) return 3;
            if (__atomic_and_fetch(&val, stepArg(&calls, 6UL), __ATOMIC_ACQ_REL) != 6UL) return 4;
            if (__atomic_xor_fetch(&val, stepArg(&calls, 2UL), __ATOMIC_SEQ_CST) != 4UL) return 5;
            if (val != 4UL || calls != 5) return 6;
            if (__builtin_ctz(m32) != 6 || __builtin_ctzll(m64) != 37 || __builtin_clz(m32) != 25) return 8;
            return 0;
        }
    )cpp";
    compiler::driver::CompileOptions opts;
    opts.mode                                 = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple                         = "x86_64-unknown-linux-gnu";
    opts.outputKind                           = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel                             = compiler::target::OptLevel::O2;
    const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(src, opts);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_EQ(runLinuxElf(res.elfBytes, "p3_atomics"), 0);
    return 0;
}

/**
 * @brief Verify Phase 004 stack-canary frame metadata, selective strong instrumentation, and self-exclusion.
 * @return Zero on success, non-zero on failure.
 */
int testPhase4GlobalStackCanaryMetadataAndObj()
{
    compiler::target::TargetInfo kTarget = compiler::target::TargetInfo::forVictoriosKernel();
    kTarget.disableSse                   = true;
    kTarget.stackProtectorStrong         = true;
    kTarget.stackProtectorGlobalGuard    = true;
    compiler::ssa::SSAModule ssa;
    compiler::ssa::SSAFunction fn;
    fn.symbolName = "protectedBufFn";
    fn.hasBody    = true;
    compiler::ssa::SSABasicBlock bb;
    bb.id = 0u;
    compiler::ssa::SSAInstruction allocaInst;
    allocaInst.id        = 1u;
    allocaInst.hasResult = true;
    allocaInst.opcode    = compiler::ssa::SSAOpcode::Alloca;
    allocaInst.sizeBytes = 16u;
    bb.instructions.push_back(allocaInst);
    compiler::ssa::SSAInstruction retInst;
    retInst.opcode = compiler::ssa::SSAOpcode::Return;
    bb.instructions.push_back(retInst);
    fn.blocks.push_back(std::move(bb));
    ssa.functions.push_back(std::move(fn));

    const compiler::x64::X64Machine machine(kTarget);
    const compiler::x64::X64Module mir = machine.lower(ssa);
    COMPILER_EXPECT_EQ(mir.functions.size(), static_cast<size_t>(1));
    COMPILER_EXPECT_TRUE(mir.functions[0].hasStackCanary);
    COMPILER_EXPECT_EQ(mir.functions[0].canaryRbpOffset, -8);
    COMPILER_EXPECT_EQ(mir.functions[0].frameSizeBytes % 16u, 0u);
    compiler::diag::DiagnosticsEngine diag;
    COMPILER_EXPECT_TRUE(compiler::x64::MIRVerifier::verify(mir, kTarget, diag));

    const std::string leafSrc = R"cpp(
        extern "C" int pureLeaf(int a, int b) noexcept { return a + b; }
        extern "C" void __stack_chk_fail() noexcept {
            volatile int sink[4] = { 1, 2, 3, 4 };
            (void)sink;
            while (true) {}
        }
    )cpp";
    compiler::driver::CompileOptions opts;
    opts.mode                                     = compiler::target::TargetMode::FreestandingKernel;
    opts.outputKind                               = compiler::x64::ELFOutputKind::RelocatableObject;
    opts.optLevel                                 = compiler::target::OptLevel::O2;
    opts.disableRedZone                           = true;
    opts.useKernelCodeModel                       = true;
    opts.noExceptions                             = true;
    opts.noRtti                                   = true;
    opts.stackProtectorStrong                     = true;
    opts.stackProtectorGlobalGuard                = true;
    const compiler::driver::CompileResult leafRes = compiler::driver::CompilerDriver::compileSource(leafSrc, opts);
    COMPILER_EXPECT_TRUE(leafRes.success);
    const std::string leafRaw(reinterpret_cast<const char*>(leafRes.elfBytes.data()), leafRes.elfBytes.size());
    COMPILER_EXPECT_TRUE(leafRaw.find("__stack_chk_guard") == std::string::npos);
    return 0;
}

/**
 * @brief Verify Phase 004 global stack-canary runtime pass and overflow __stack_chk_fail trap.
 * @return Zero on success, non-zero on failure.
 */
int testPhase4StackCanaryRuntimeTrap()
{
    auto buildCanaryProg = [](int corruptIdx) {
        return std::string(R"cpp(
            using uint64_t = unsigned long;
            extern "C" uint64_t __stack_chk_guard = 0x595E9FBD94FDA766UL;
            extern "C" void _exit(int status);
            extern "C" void __stack_chk_fail() { _exit(77); }
            int touchFrame(int idx, uint64_t bad) {
                volatile uint64_t buf[2];
                buf[0] = 11UL;
                buf[1] = 22UL;
                if (idx >= 0) {
                    volatile uint64_t* ptr = &buf[0];
                    ptr[idx] = bad;
                }
                return static_cast<int>(buf[0] + buf[1]);
            }
            int main() {
                int r = touchFrame()cpp")
            + std::to_string(corruptIdx) + R"cpp(, 0xDEADBEEFCAFEBABEUL);
                return (r == 33) ? 0 : 1;
            }
        )cpp";
    };
    compiler::driver::CompileOptions opts;
    opts.mode                      = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple              = "x86_64-unknown-linux-gnu";
    opts.outputKind                = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel                  = compiler::target::OptLevel::O0;
    opts.stackProtectorStrong      = true;
    opts.stackProtectorGlobalGuard = true;

    const compiler::driver::CompileResult okRes
        = compiler::driver::CompilerDriver::compileSource(buildCanaryProg(-1), opts);
    COMPILER_EXPECT_TRUE(okRes.success);
    COMPILER_EXPECT_EQ(runLinuxElf(okRes.elfBytes, "p4_canary_ok"), 0);

    const compiler::driver::CompileResult trapRes
        = compiler::driver::CompilerDriver::compileSource(buildCanaryProg(2), opts);
    COMPILER_EXPECT_TRUE(trapRes.success);
    COMPILER_EXPECT_EQ(runLinuxElf(trapRes.elfBytes, "p4_canary_trap"), 77);
    return 0;
}

/**
 * @brief Verify Phase 004 variadic no-SSE lowering and MIRVerifier SSE/canary rejection.
 * @return Zero on success, non-zero on failure.
 */
int testPhase4NoSseVariadicAndVerifier()
{
    const std::string varSrc = R"cpp(
        struct __va_list_tag {
            unsigned int gp_offset;
            unsigned int fp_offset;
            void* overflow_arg_area;
            void* reg_save_area;
        };
        using va_list = __va_list_tag[1];
        int sumInts(int count, ...) {
            va_list ap;
            __builtin_va_start(ap, count);
            int acc = 0;
            for (int i = 0; i < count; ++i) {
                acc += __builtin_va_arg(ap, int);
            }
            __builtin_va_end(ap);
            return acc;
        }
        int main() { return (sumInts(3, 10, 20, 30) == 60) ? 0 : 1; }
    )cpp";
    compiler::driver::CompileOptions opts;
    opts.mode                                 = compiler::target::TargetMode::HostedUserspace;
    opts.targetTriple                         = "x86_64-unknown-linux-gnu";
    opts.outputKind                           = compiler::x64::ELFOutputKind::StaticExecutable;
    opts.optLevel                             = compiler::target::OptLevel::O2;
    opts.disableSse                           = true;
    const compiler::driver::CompileResult res = compiler::driver::CompilerDriver::compileSource(varSrc, opts);
    COMPILER_EXPECT_TRUE(res.success);
    COMPILER_EXPECT_EQ(runLinuxElf(res.elfBytes, "p4_no_sse_va"), 0);

    const std::string fpSrc = "extern \"C\" double badFp(double a, double b) { return a + b; }\n";
    compiler::driver::CompileOptions kOpts;
    kOpts.mode               = compiler::target::TargetMode::FreestandingKernel;
    kOpts.outputKind         = compiler::x64::ELFOutputKind::RelocatableObject;
    kOpts.disableRedZone     = true;
    kOpts.useKernelCodeModel = true;
    kOpts.disableSse         = true;
    COMPILER_EXPECT_FALSE(compiler::driver::CompilerDriver::compileSource(fpSrc, kOpts).success);

    compiler::target::TargetInfo kTarget = compiler::target::TargetInfo::forVictoriosKernel();
    kTarget.disableSse                   = true;
    kTarget.stackProtectorStrong         = true;
    kTarget.stackProtectorGlobalGuard    = true;
    compiler::x64::X64Module badMir;
    badMir.relocationModel = compiler::target::CodeModel::Kernel;
    compiler::x64::X64Function badFn;
    badFn.symbolName     = "badSseFn";
    badFn.hasBody        = true;
    badFn.frameSizeBytes = 16u;
    badFn.instructions.push_back(compiler::x64::X64Instruction { compiler::x64::X64Mnemonic::Sqrtss,
        compiler::x64::X64Width::Bits32, {}, {}, {}, compiler::x64::RelocationKind::None });
    badMir.functions.push_back(badFn);
    compiler::diag::DiagnosticsEngine diag1;
    COMPILER_EXPECT_FALSE(compiler::x64::MIRVerifier::verify(badMir, kTarget, diag1));

    badMir.functions[0].instructions.clear();
    badMir.functions[0].hasStackCanary  = true;
    badMir.functions[0].canaryRbpOffset = -24;
    compiler::diag::DiagnosticsEngine diag2;
    COMPILER_EXPECT_FALSE(compiler::x64::MIRVerifier::verify(badMir, kTarget, diag2));
    return 0;
}

/**
 * @brief Verify Ring-0 clts, %gs:16, fxsave64/fxrstor64, and rdrand/rdseed inline-asm encodings.
 * @return Zero on success, non-zero on failure.
 */
int testRing0KernelInlineAsmEncodings()
{
    const std::string asmSrc = R"cpp(
        struct FxOwner { unsigned char fxState[512]; };
        extern "C" unsigned long ring0AsmProbe(FxOwner* owner, unsigned char* okOut) noexcept {
            unsigned long cpu = 0UL;
            unsigned long rnd = 0UL;
            unsigned char ok = 0U;
            asm volatile("clts" : : : "memory");
            asm volatile("mov %%gs:16, %0" : "=r"(cpu));
            asm volatile("fxsave64 %0" : "=m"(owner->fxState));
            asm volatile("fxrstor64 %0" : : "m"(owner->fxState));
            asm volatile("rdrand %0; setc %1" : "=r"(rnd), "=qm"(ok));
            asm volatile("rdseed %0; setc %1" : "=r"(rnd), "=qm"(ok));
            *okOut = ok;
            return cpu + rnd;
        }
    )cpp";
    compiler::driver::CompileOptions kOpts;
    kOpts.mode                                   = compiler::target::TargetMode::FreestandingKernel;
    kOpts.outputKind                             = compiler::x64::ELFOutputKind::RelocatableObject;
    kOpts.optLevel                               = compiler::target::OptLevel::O2;
    kOpts.disableRedZone                         = true;
    kOpts.useKernelCodeModel                     = true;
    kOpts.disableSse                             = true;
    const compiler::driver::CompileResult asmRes = compiler::driver::CompilerDriver::compileSource(asmSrc, kOpts);
    COMPILER_EXPECT_TRUE(asmRes.success);
    const std::string raw(reinterpret_cast<const char*>(asmRes.elfBytes.data()), asmRes.elfBytes.size());
    COMPILER_EXPECT_TRUE(raw.find(std::string("\x0f\x06", 2u)) != std::string::npos);
    COMPILER_EXPECT_TRUE(raw.find(std::string("\x65\x48\x8b\x04\x25\x10\x00\x00\x00", 9u)) != std::string::npos);
    COMPILER_EXPECT_TRUE(raw.find(std::string("\x48\x0f\xae\x00", 4u)) != std::string::npos);
    COMPILER_EXPECT_TRUE(raw.find(std::string("\x48\x0f\xae\x08", 4u)) != std::string::npos);
    COMPILER_EXPECT_TRUE(raw.find(std::string("\x48\x0f\xc7\xf0", 4u)) != std::string::npos);
    COMPILER_EXPECT_TRUE(raw.find(std::string("\x48\x0f\xc7\xf8", 4u)) != std::string::npos);
    COMPILER_EXPECT_TRUE(raw.find(std::string("\x0f\x92\xc1", 3u)) != std::string::npos);
    return 0;
}

} // namespace

/**
 * @brief Execute all VictoriOS kernel bring-up unit tests.
 * @return Zero when all checks pass.
 */
int main()
{
    const std::array<int (*)(), 11> kTests = {
        &testTargetProfileHardeningDefaults,
        &testCliKernelFlagsAndDepFileEmission,
        &testPhase2StructFieldConceptsAndCache,
        &testPhase2EmptyAngleDefaultAndEnclosingNttps,
        &testPhase2ArrayBoundsAndArrowConstness,
        &testPhase3NoThreadsafeStaticsAndNoBuiltin,
        &testPhase3AtomicFetchBuiltins,
        &testPhase4GlobalStackCanaryMetadataAndObj,
        &testPhase4StackCanaryRuntimeTrap,
        &testPhase4NoSseVariadicAndVerifier,
        &testRing0KernelInlineAsmEncodings,
    };
    for (int (*fn)() : kTests) {
        if (fn() != 0) {
            return 1;
        }
    }
    return 0;
}
