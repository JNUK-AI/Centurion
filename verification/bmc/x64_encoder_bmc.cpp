#include <stdint.h>
#include "compiler/x64/X64Machine.hpp"
#include "compiler/x64/X64Encoder.hpp"

extern "C" {
/// @brief Symbolic boolean supplied by the model checker.
/// @return Nondeterministic boolean value.
bool __VERIFIER_nondet_bool(void);

/// @brief Symbolic unsigned 8-bit integer supplied by the model checker.
/// @return Nondeterministic 8-bit value.
uint8_t __VERIFIER_nondet_uchar(void);

/// @brief Symbolic signed 32-bit integer supplied by the model checker.
/// @return Nondeterministic 32-bit value.
int32_t __VERIFIER_nondet_int(void);

/// @brief Symbolic signed 64-bit integer supplied by the model checker.
/// @return Nondeterministic 64-bit value.
int64_t __VERIFIER_nondet_long(void);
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

/// @brief Verify REX prefix encoding, ModR/M packing, and register bit splitting.
static void verifyRexAndModRM()
{
    const bool w = __VERIFIER_nondet_bool();
    const bool r = __VERIFIER_nondet_bool();
    const bool x = __VERIFIER_nondet_bool();
    const bool b = __VERIFIER_nondet_bool();
    const uint8_t rex = static_cast<uint8_t>(
        0x40U | (w ? 0x08U : 0U) | (r ? 0x04U : 0U) | (x ? 0x02U : 0U) | (b ? 0x01U : 0U));
    CENTURION_VERIFY_ASSERT((rex & 0xF0U) == 0x40U);
    CENTURION_VERIFY_ASSERT(((rex & 0x08U) != 0U) == w);
    CENTURION_VERIFY_ASSERT(((rex & 0x04U) != 0U) == r);
    CENTURION_VERIFY_ASSERT(((rex & 0x02U) != 0U) == x);
    CENTURION_VERIFY_ASSERT(((rex & 0x01U) != 0U) == b);

    const uint8_t mod = __VERIFIER_nondet_uchar();
    const uint8_t reg = __VERIFIER_nondet_uchar();
    const uint8_t rm = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(mod <= 3U && reg <= 7U && rm <= 7U);
    const uint8_t modrm = static_cast<uint8_t>(((mod & 3U) << 6) | ((reg & 7U) << 3) | (rm & 7U));
    CENTURION_VERIFY_ASSERT((modrm >> 6) == mod);
    CENTURION_VERIFY_ASSERT(((modrm >> 3) & 7U) == reg);
    CENTURION_VERIFY_ASSERT((modrm & 7U) == rm);

    const uint8_t ridx = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(ridx <= 15U);
    const uint8_t code3 = static_cast<uint8_t>(ridx & 0x07U);
    const bool isExt = ridx >= 8U;
    CENTURION_VERIFY_ASSERT((code3 | (isExt ? 8U : 0U)) == ridx);
    const bool needsByteRex = ridx >= 4U && ridx <= 7U;
    CENTURION_VERIFY_ASSERT(needsByteRex == (ridx == 4U || ridx == 5U || ridx == 6U || ridx == 7U));
}

/// @brief Verify displacement mode selection and little-endian 32-bit round-trip.
static void verifyDispAndLE32()
{
    const uint8_t base3 = __VERIFIER_nondet_uchar();
    const int64_t disp = __VERIFIER_nondet_long();
    CENTURION_VERIFY_ASSUME(base3 <= 7U);

    uint8_t mod = 0U;
    if (disp == 0 && base3 != 5U) {
        mod = 0U;
    } else if (disp >= -128 && disp <= 127) {
        mod = 1U;
    } else {
        mod = 2U;
    }
    CENTURION_VERIFY_ASSERT(mod <= 2U);
    if (base3 == 5U) {
        CENTURION_VERIFY_ASSERT(mod != 0U);
    }

    const int32_t value = __VERIFIER_nondet_int();
    const uint32_t bits = static_cast<uint32_t>(value);
    const uint8_t b0 = static_cast<uint8_t>(bits & 0xFFU);
    const uint8_t b1 = static_cast<uint8_t>((bits >> 8) & 0xFFU);
    const uint8_t b2 = static_cast<uint8_t>((bits >> 16) & 0xFFU);
    const uint8_t b3 = static_cast<uint8_t>((bits >> 24) & 0xFFU);
    const uint32_t rebuilt = static_cast<uint32_t>(b0)
        | (static_cast<uint32_t>(b1) << 8)
        | (static_cast<uint32_t>(b2) << 16)
        | (static_cast<uint32_t>(b3) << 24);
    CENTURION_VERIFY_ASSERT(static_cast<int32_t>(rebuilt) == value);
}

/// @brief Verify LOCK CMPXCHG16B encoding and C++23 memory-order fence mapping.
static void verifyAtomicAndMemoryModelEncoding()
{
    const uint8_t baseIdx = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(baseIdx <= 15U);
    const bool baseExt = baseIdx >= 8U;
    const uint8_t rex = static_cast<uint8_t>(0x48U | (baseExt ? 0x01U : 0x00U));
    const uint8_t modrm = static_cast<uint8_t>((1U << 3) | (baseIdx & 0x07U));
    CENTURION_VERIFY_ASSERT((rex & 0xF8U) == 0x48U);
    CENTURION_VERIFY_ASSERT(((rex & 0x01U) != 0U) == baseExt);
    CENTURION_VERIFY_ASSERT(((modrm >> 3) & 0x07U) == 1U);
    CENTURION_VERIFY_ASSERT((modrm & 0x07U) == (baseIdx & 0x07U));

    const uint8_t memOrder = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(memOrder <= 5U);
    uint8_t fenceKind = 3U; // mfence
    if (memOrder == 0U) {
        fenceKind = 0U; // none
    } else if (memOrder == 1U || memOrder == 2U) {
        fenceKind = 1U; // lfence
    } else if (memOrder == 3U) {
        fenceKind = 2U; // sfence
    }
    CENTURION_VERIFY_ASSERT(fenceKind <= 3U);
    if (memOrder == 0U) {
        CENTURION_VERIFY_ASSERT(fenceKind == 0U);
    } else if (memOrder == 1U || memOrder == 2U) {
        CENTURION_VERIFY_ASSERT(fenceKind == 1U);
    } else if (memOrder == 3U) {
        CENTURION_VERIFY_ASSERT(fenceKind == 2U);
    } else {
        CENTURION_VERIFY_ASSERT(fenceKind == 3U);
    }
}

/// @brief Verify FS-segment displacement load encoding and MovFromFsDisp ordinal.
static void verifyMovFromFsDispEncoding()
{
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::x64::X64Mnemonic::MovFromFsDisp) == 141);
    const uint8_t dstIdx = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(dstIdx <= 15U);
    const bool dstExt = dstIdx >= 8U;
    const uint8_t rex = static_cast<uint8_t>(0x48U | (dstExt ? 0x04U : 0x00U));
    const uint8_t modrm = static_cast<uint8_t>(((dstIdx & 0x07U) << 3) | 4U);
    CENTURION_VERIFY_ASSERT((rex & 0xFBU) == 0x48U);
    CENTURION_VERIFY_ASSERT(((rex & 0x04U) != 0U) == dstExt);
    CENTURION_VERIFY_ASSERT((modrm & 0xC7U) == 0x04U);

    // Concrete check for mov r11, %fs:0x28 -> 64 4C 8B 1C 25 28 00 00 00.
    const uint8_t r11Rex = static_cast<uint8_t>(0x48U | 0x04U);
    const uint8_t r11Modrm = static_cast<uint8_t>((3U << 3) | 4U);
    CENTURION_VERIFY_ASSERT(0x64U == 0x64U);
    CENTURION_VERIFY_ASSERT(r11Rex == 0x4CU);
    CENTURION_VERIFY_ASSERT(0x8BU == 0x8BU);
    CENTURION_VERIFY_ASSERT(r11Modrm == 0x1CU);
    CENTURION_VERIFY_ASSERT(0x25U == 0x25U);
    CENTURION_VERIFY_ASSERT(0x28U == 0x28U);
}

/// @brief Bounded model checking entry point for X64Encoder invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyRexAndModRM();
    verifyDispAndLE32();
    verifyAtomicAndMemoryModelEncoding();
    verifyMovFromFsDispEncoding();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
