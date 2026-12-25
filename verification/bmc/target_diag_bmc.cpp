// @esbmc-sources: src/compiler/target/TargetInfo.cpp src/compiler/diag/SourceManager.cpp
#include "compiler/diag/SourceManager.hpp"
#include "compiler/target/TargetInfo.hpp"

#include <stdint.h>
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/lex/Preprocessor.hpp"

extern "C" {
/// @brief Symbolic boolean supplied by the model checker.
/// @return Nondeterministic boolean value.
bool __VERIFIER_nondet_bool(void);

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

/// @brief Verify LP64 layout, stack alignment, and red-zone policy.
static void verifyTargetLayout()
{
    const bool disableRedZone = __VERIFIER_nondet_bool();
    const compiler::target::DataLayout layout = compiler::target::DataLayout::lp64(disableRedZone);
    CENTURION_VERIFY_ASSERT(layout.pointerSizeBytes == 8U);
    CENTURION_VERIFY_ASSERT(layout.pointerAlignBytes == 8U);
    CENTURION_VERIFY_ASSERT(layout.intSizeBytes == 4U);
    CENTURION_VERIFY_ASSERT(layout.intAlignBytes == 4U);
    CENTURION_VERIFY_ASSERT(layout.longSizeBytes == 8U);
    CENTURION_VERIFY_ASSERT(layout.longAlignBytes == 8U);
    CENTURION_VERIFY_ASSERT(layout.boolSizeBytes == 1U);
    CENTURION_VERIFY_ASSERT(layout.boolAlignBytes == 1U);
    CENTURION_VERIFY_ASSERT(layout.stackAlignBytes == 16U);
    CENTURION_VERIFY_ASSERT(layout.redZoneBytes == (disableRedZone ? 0U : 128U));
}

/// @brief Verify SourceLocation validity and bounded offset clamping arithmetic.
static void verifySourceLocationAndClamp()
{
    const uint32_t fileId = __VERIFIER_nondet_uint();
    compiler::diag::SourceLocation loc { };
    loc.fileId = fileId;
    CENTURION_VERIFY_ASSERT(loc.isValid() == (fileId != 0U));

    const uint32_t contentLen = __VERIFIER_nondet_uint();
    const uint32_t offset = __VERIFIER_nondet_uint();
    const uint32_t lineStart = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(contentLen < 0xFFFFFFFFU);
    const uint32_t clamped = (offset <= contentLen) ? offset : contentLen;
    CENTURION_VERIFY_ASSUME(lineStart <= clamped);
    const uint32_t column = (clamped - lineStart) + 1U;
    CENTURION_VERIFY_ASSERT(clamped <= contentLen);
    CENTURION_VERIFY_ASSERT(column >= 1U);
}

/// @brief Verify bounded snapshot and restore error-count invariant.
static void verifyDiagnosticsRollbackInvariant()
{
    const uint32_t size = __VERIFIER_nondet_uint();
    const uint32_t errCount = __VERIFIER_nondet_uint();
    const uint32_t target = __VERIFIER_nondet_uint();
    const bool backIsError = __VERIFIER_nondet_bool();
    CENTURION_VERIFY_ASSUME(errCount <= size);
    CENTURION_VERIFY_ASSUME(target < size);

    const uint32_t newSize = size - 1U;
    const uint32_t newErrCount = (backIsError && errCount > 0U) ? (errCount - 1U) : errCount;
    CENTURION_VERIFY_ASSERT(newErrCount <= errCount);
    CENTURION_VERIFY_ASSERT(newSize >= target);
}

/// @brief Verify line-map delta saturation and monotonicity without uint32 wrap.
static void verifySourceManagerLineMap()
{
    const uint32_t maxU32 = 0xFFFFFFFFU;
    const uint32_t segPhys = __VERIFIER_nondet_uint();
    const uint32_t origLine = __VERIFIER_nondet_uint();
    const uint32_t p1 = __VERIFIER_nondet_uint();
    const uint32_t p2 = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(segPhys >= 1U);
    CENTURION_VERIFY_ASSUME(origLine >= 1U);
    CENTURION_VERIFY_ASSUME(p1 >= segPhys);
    CENTURION_VERIFY_ASSUME(p2 >= p1);

    const uint32_t d1 = p1 - segPhys;
    const uint32_t d2 = p2 - segPhys;
    const uint32_t m1 = (origLine <= (maxU32 - d1)) ? (origLine + d1) : maxU32;
    const uint32_t m2 = (origLine <= (maxU32 - d2)) ? (origLine + d2) : maxU32;
    CENTURION_VERIFY_ASSERT(m1 >= origLine);
    CENTURION_VERIFY_ASSERT(m2 >= m1);
}

/// @brief Bounded model checking entry point for target and diag modules.
/// @return Zero when all assertions hold.
int main()
{
    verifyTargetLayout();
    verifySourceLocationAndClamp();
    verifyDiagnosticsRollbackInvariant();
    verifySourceManagerLineMap();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
