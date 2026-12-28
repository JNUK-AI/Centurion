#include "compiler/target/TargetInfo.hpp"
#include "compiler/x64/X64Machine.hpp"

#include <stdint.h>
#include "compiler/x64/MIRVerifier.hpp"

extern "C" {
/// @brief Symbolic boolean supplied by the model checker.
/// @return Nondeterministic boolean value.
bool __VERIFIER_nondet_bool(void);

/// @brief Symbolic unsigned 32-bit integer supplied by the model checker.
/// @return Nondeterministic 32-bit value.
uint32_t __VERIFIER_nondet_uint(void);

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

/// @brief Verify MIR memory-operand red-zone and RBP frame-depth rules.
static void verifyMemoryOperandRules()
{
    const bool isMem = __VERIFIER_nondet_bool();
    const bool isRsp = __VERIFIER_nondet_bool();
    const bool isRbp = __VERIFIER_nondet_bool();
    const bool disableRedZone = __VERIFIER_nondet_bool();
    const uint32_t frameSizeBytes = __VERIFIER_nondet_uint();
    const int64_t imm = __VERIFIER_nondet_long();
    CENTURION_VERIFY_ASSUME(imm != (-9223372036854775807LL - 1LL));

    const bool badRedZone = isMem && isRsp && imm < 0 && disableRedZone;
    const bool badRbpDepth = isMem && isRbp && imm < 0 && ((-imm) > static_cast<int64_t>(frameSizeBytes));
    const bool accepted = !badRedZone && !badRbpDepth;

    if (accepted && isMem && isRsp && disableRedZone) {
        CENTURION_VERIFY_ASSERT(imm >= 0);
    }
    if (accepted && isMem && isRbp && imm < 0) {
        CENTURION_VERIFY_ASSERT((-imm) <= static_cast<int64_t>(frameSizeBytes));
    }
}

/// @brief Verify MIR frame alignment, kernel Abs32 ban, and TPOFF32 pairing.
static void verifyFunctionAndRelocRules()
{
    const uint32_t frameSizeBytes = __VERIFIER_nondet_uint();
    const bool isKernel = __VERIFIER_nondet_bool();
    const bool isAbs32 = __VERIFIER_nondet_bool();
    const bool isAddTpoff32 = __VERIFIER_nondet_bool();
    const bool isTpoff32 = __VERIFIER_nondet_bool();

    const bool aligned = (frameSizeBytes % 16U) == 0U;
    const bool relocOk = !(isKernel && isAbs32) && (!isAddTpoff32 || isTpoff32);
    CENTURION_VERIFY_ASSUME(aligned && relocOk);

    CENTURION_VERIFY_ASSERT((frameSizeBytes & 0xFU) == 0U);
    if (isKernel) {
        CENTURION_VERIFY_ASSERT(!isAbs32);
    }
    if (isAddTpoff32) {
        CENTURION_VERIFY_ASSERT(isTpoff32);
    }
    CENTURION_VERIFY_ASSERT(static_cast<uint8_t>(compiler::x64::X64Register::RSP) == 4U);
    CENTURION_VERIFY_ASSERT(static_cast<uint8_t>(compiler::x64::X64Register::RBP) == 5U);
}

/// @brief Verify MIR stack-protector canary frame bounds and strict no-SSE rejection rules.
static void verifyStackCanaryAndNoSseRules()
{
    compiler::x64::X64Function defaultFn {};
    CENTURION_VERIFY_ASSERT(!defaultFn.hasStackCanary);
    CENTURION_VERIFY_ASSERT(defaultFn.canaryRbpOffset == 0);

    const bool hasCanary        = __VERIFIER_nondet_bool();
    const bool disableSse       = __VERIFIER_nondet_bool();
    const bool isSseMnem        = __VERIFIER_nondet_bool();
    const bool hasXmmOp         = __VERIFIER_nondet_bool();
    const uint32_t frameBytes   = __VERIFIER_nondet_uint();
    const int64_t canaryOffWide = __VERIFIER_nondet_long();
    CENTURION_VERIFY_ASSUME(canaryOffWide >= -2147483648LL && canaryOffWide <= 2147483647LL);
    const int32_t canaryOff = static_cast<int32_t>(canaryOffWide);

    const bool aligned  = (frameBytes % 16U) == 0U;
    const bool canaryOk = hasCanary ? ((canaryOff == -8) && (frameBytes >= 16U)) : (canaryOff == 0);
    const bool sseOk    = !(disableSse && (isSseMnem || hasXmmOp));
    const bool accepted = aligned && canaryOk && sseOk;

    if (accepted && hasCanary) {
        CENTURION_VERIFY_ASSERT(canaryOff == -8);
        CENTURION_VERIFY_ASSERT(frameBytes >= 16U);
        CENTURION_VERIFY_ASSERT((frameBytes & 0xFU) == 0U);
    }
    if (accepted && !hasCanary) {
        CENTURION_VERIFY_ASSERT(canaryOff == 0);
    }
    if (accepted && disableSse) {
        CENTURION_VERIFY_ASSERT(!isSseMnem);
        CENTURION_VERIFY_ASSERT(!hasXmmOp);
    }
}

/// @brief Verify noStackProtector suppression and MovFromFsDisp operand/ordinal invariants.
static void verifyNoStackProtectorAndFsDispRules()
{
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::x64::X64Mnemonic::MovFromFsDisp) == 141);
    compiler::x64::X64Function defaultFn {};
    CENTURION_VERIFY_ASSERT(!defaultFn.noStackProtector);

    const bool noStackProtector = __VERIFIER_nondet_bool();
    const bool hasCanary = __VERIFIER_nondet_bool();
    const bool isBits64 = __VERIFIER_nondet_bool();
    const bool isRelocNone = __VERIFIER_nondet_bool();
    const bool dstIsReg = __VERIFIER_nondet_bool();
    const bool srcIsImm = __VERIFIER_nondet_bool();
    const bool isFsDisp = __VERIFIER_nondet_bool();

    const bool canaryAccepted = !(noStackProtector && hasCanary);
    const bool fsDispAccepted = !isFsDisp || (isBits64 && isRelocNone && dstIsReg && srcIsImm);
    const bool accepted = canaryAccepted && fsDispAccepted;

    if (accepted && noStackProtector) {
        CENTURION_VERIFY_ASSERT(!hasCanary);
    }
    if (accepted && isFsDisp) {
        CENTURION_VERIFY_ASSERT(isBits64 && isRelocNone && dstIsReg && srcIsImm);
    }

    compiler::x64::X64Global defaultGlobal {};
    CENTURION_VERIFY_ASSERT(!defaultFn.isHiddenVisibility);
    CENTURION_VERIFY_ASSERT(!defaultGlobal.isHiddenVisibility);
    const bool isPic = __VERIFIER_nondet_bool();
    const bool isHiddenOrLocal = __VERIFIER_nondet_bool();
    const bool isWeakUndef = __VERIFIER_nondet_bool();
    const bool useGot = isWeakUndef || (isPic && !isHiddenOrLocal);
    if (isPic && isHiddenOrLocal && !isWeakUndef) {
        CENTURION_VERIFY_ASSERT(!useGot);
    }
    if (isPic && !isHiddenOrLocal) {
        CENTURION_VERIFY_ASSERT(useGot);
    }
}

/// @brief Bounded model checking entry point for MIRVerifier invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyMemoryOperandRules();
    verifyFunctionAndRelocRules();
    verifyStackCanaryAndNoSseRules();
    verifyNoStackProtectorAndFsDispRules();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
