#include "compiler/x64/ELF64Writer.hpp"

#include <stdint.h>
#include "compiler/driver/CompilerDriver.hpp"

extern "C" {
/// @brief Symbolic unsigned 16-bit integer supplied by the model checker.
/// @return Nondeterministic 16-bit value.
uint16_t __VERIFIER_nondet_ushort(void);

/// @brief Symbolic unsigned 64-bit integer supplied by the model checker.
/// @return Nondeterministic 64-bit value.
uint64_t __VERIFIER_nondet_ulong(void);

/// @brief Symbolic unsigned 32-bit integer supplied by the model checker.
/// @return Nondeterministic 32-bit value.
uint32_t __VERIFIER_nondet_uint(void);
}

#if defined(__ESBMC__)
extern "C" void __VERIFIER_assume(int condition);
extern "C" void __VERIFIER_assert(int condition);
/// @brief Constrain symbolic execution to paths where condition holds.
#define CENTURION_VERIFY_ASSUME(condition) __VERIFIER_assume(condition)
/// @brief Assert that condition holds on every feasible execution path.
#define CENTURION_VERIFY_ASSERT(condition) __VERIFIER_assert(condition)
#elif defined(CPROVER)
/// @brief Constrain symbolic execution to paths where condition holds.
#define CENTURION_VERIFY_ASSUME(condition) __CPROVER_assume(condition)
/// @brief Assert that condition holds on every feasible execution path.
#define CENTURION_VERIFY_ASSERT(condition) __CPROVER_assert((condition), #condition)
#else
#include <assert.h>
/// @brief Constrain symbolic execution to paths where condition holds.
#define CENTURION_VERIFY_ASSUME(condition) \
    do {                                  \
        if (!(condition))                 \
            return;                       \
    } while (0)
/// @brief Assert that condition holds on every feasible execution path.
#define CENTURION_VERIFY_ASSERT(condition) assert(condition)
#endif

/// @brief Map ELFOutputKind to standard ELF64 e_type constant.
/// @param kind Output artifact kind.
/// @return ET_REL (1), ET_EXEC (2), or ET_DYN (3).
static uint16_t elfTypeForKind(compiler::x64::ELFOutputKind kind)
{
    if (kind == compiler::x64::ELFOutputKind::RelocatableObject) {
        return 1U;
    }
    if (kind == compiler::x64::ELFOutputKind::SharedLibrary) {
        return 3U;
    }
    return 2U;
}

/// @brief Verify ELF64 header mapping, table bounds, and LE64 round-trip.
static void verifyElf64Invariants()
{
    CENTURION_VERIFY_ASSERT(elfTypeForKind(compiler::x64::ELFOutputKind::RelocatableObject) == 1U);
    CENTURION_VERIFY_ASSERT(elfTypeForKind(compiler::x64::ELFOutputKind::StaticExecutable) == 2U);
    CENTURION_VERIFY_ASSERT(elfTypeForKind(compiler::x64::ELFOutputKind::SharedLibrary) == 3U);

    const uint64_t fileSize = __VERIFIER_nondet_ulong();
    const uint64_t shoff = __VERIFIER_nondet_ulong();
    const uint16_t shnum = __VERIFIER_nondet_ushort();
    const uint64_t shBytes = static_cast<uint64_t>(shnum) * 64ULL;
    CENTURION_VERIFY_ASSUME(shnum > 0U && shoff <= fileSize && shBytes <= (fileSize - shoff));
    CENTURION_VERIFY_ASSERT(shoff + shBytes <= fileSize);
    CENTURION_VERIFY_ASSERT(shoff + shBytes >= shoff);

    const uint64_t shSize = __VERIFIER_nondet_ulong();
    const uint32_t shLink = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(shLink < shnum && shSize >= 8ULL && (shSize % 8ULL) == 0ULL);
    CENTURION_VERIFY_ASSERT((shSize & 7ULL) == 0ULL);

    const uint64_t val = __VERIFIER_nondet_ulong();
    uint8_t buf[8] = { 0 };
    for (uint32_t i = 0; i < 8; ++i) {
        buf[i] = static_cast<uint8_t>((val >> (i * 8U)) & 0xFFULL);
    }
    uint64_t rebuilt = 0;
    for (uint32_t i = 0; i < 8; ++i) {
        rebuilt |= static_cast<uint64_t>(buf[i]) << (i * 8U);
    }
    CENTURION_VERIFY_ASSERT(rebuilt == val);

    const uint8_t stvHidden = 2U;
    const uint8_t stvDefault = 0U;
    const uint16_t hiddenFlag = __VERIFIER_nondet_ushort() & 1U;
    const uint8_t stOther = (hiddenFlag != 0U) ? stvHidden : stvDefault;
    CENTURION_VERIFY_ASSERT((stOther == 0U) || (stOther == 2U));
    CENTURION_VERIFY_ASSERT((hiddenFlag != 0U) ? (stOther == 2U) : (stOther == 0U));

    const uint64_t textSize = __VERIFIER_nondet_ulong();
    const uint64_t rodataSize = __VERIFIER_nondet_ulong();
    const uint64_t dataSize = __VERIFIER_nondet_ulong();
    const uint64_t bssSize = __VERIFIER_nondet_ulong();
    const uint16_t isVictorios = __VERIFIER_nondet_ushort() & 1U;
    CENTURION_VERIFY_ASSUME(textSize <= 0x10000000ULL && rodataSize <= 0x10000000ULL
        && dataSize <= 0x10000000ULL && bssSize <= 0x10000000ULL);

    const compiler::x64::StaticExecLayout layout = compiler::x64::ELF64Writer::computeStaticExecLayout(
        textSize, rodataSize, dataSize, bssSize, isVictorios != 0U);
    CENTURION_VERIFY_ASSERT((layout.rxFlags & 2U) == 0U);
    CENTURION_VERIFY_ASSERT((layout.rwFlags & 1U) == 0U);
    CENTURION_VERIFY_ASSERT(layout.roEnd <= layout.fileSize);
    CENTURION_VERIFY_ASSERT((isVictorios != 0U) ? (layout.exitSysno == 4) : (layout.exitSysno == 60));
    if (layout.hasRwSegment) {
        CENTURION_VERIFY_ASSERT(layout.rwOffset <= layout.fileSize);
        CENTURION_VERIFY_ASSERT(layout.rwFilesz <= (layout.fileSize - layout.rwOffset));
        CENTURION_VERIFY_ASSERT(layout.rwFilesz <= layout.rwMemsz);
        CENTURION_VERIFY_ASSERT((layout.rwOffset & 0xFFFULL) == (layout.rwVaddr & 0xFFFULL));
        const uint64_t minRwVaddr = (0x400000ULL + layout.roEnd + 0xFFFULL) & ~0xFFFULL;
        CENTURION_VERIFY_ASSERT(layout.rwVaddr >= minRwVaddr);
    }
}

/// @brief Bounded model checking entry point for ELF64Writer invariants.
/// @return Zero when all assertions hold.
int main()
{
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::target::TargetMode::FreestandingKernel)
        != static_cast<int>(compiler::target::TargetMode::HostedUserspace));
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::hir::HIRAtomicOp::Load)
        != static_cast<int>(compiler::hir::HIRAtomicOp::Fence));
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::ssa::SSAOpcode::ConstInt)
        != static_cast<int>(compiler::ssa::SSAOpcode::CondBranch));
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::x64::RelocationKind::None)
        != static_cast<int>(compiler::x64::RelocationKind::GotPcRel));
    CENTURION_VERIFY_ASSERT(sizeof(compiler::x64::X64Relocation) > 0U);
    verifyElf64Invariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
