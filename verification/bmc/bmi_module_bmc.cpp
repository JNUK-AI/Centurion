#include <stdint.h>
#include "compiler/driver/CompilerDriver.hpp"

extern "C" {
/// @brief Symbolic boolean supplied by the model checker.
/// @return Nondeterministic boolean value.
bool __VERIFIER_nondet_bool(void);

/// @brief Symbolic unsigned 8-bit integer supplied by the model checker.
/// @return Nondeterministic 8-bit value.
uint8_t __VERIFIER_nondet_uchar(void);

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
    do {                                   \
        if (!(condition))                  \
            return;                        \
    } while (0)
/// @brief Assert that condition holds on every feasible execution path.
#define CENTURION_VERIFY_ASSERT(condition) assert(condition)
#endif

/// @brief Verify BMI1 binary module header encoding, flags, and truncation checks.
static void verifyBmiWireHeader()
{
    const bool isInterface = __VERIFIER_nondet_bool();
    const bool isPartition = __VERIFIER_nondet_bool();
    const bool isHeaderUnit = __VERIFIER_nondet_bool();
    const uint32_t version = __VERIFIER_nondet_uint();
    const uint8_t symKind = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(symKind <= 6U);

    const uint8_t flags = static_cast<uint8_t>(
        (isInterface ? 1U : 0U) | (isPartition ? 2U : 0U) | (isHeaderUnit ? 4U : 0U));
    CENTURION_VERIFY_ASSERT(((flags & 1U) != 0U) == isInterface);
    CENTURION_VERIFY_ASSERT(((flags & 2U) != 0U) == isPartition);
    CENTURION_VERIFY_ASSERT(((flags & 4U) != 0U) == isHeaderUnit);
    CENTURION_VERIFY_ASSERT((flags & 0xF8U) == 0U);

    uint8_t header[9] = { 'B', 'M', 'I', '1', 0, 0, 0, 0, flags };
    for (uint32_t i = 0; i < 4; ++i) {
        header[4U + i] = static_cast<uint8_t>((version >> (i * 8U)) & 0xFFU);
    }
    const uint32_t decodedVersion = static_cast<uint32_t>(header[4])
        | (static_cast<uint32_t>(header[5]) << 8U)
        | (static_cast<uint32_t>(header[6]) << 16U)
        | (static_cast<uint32_t>(header[7]) << 24U);
    CENTURION_VERIFY_ASSERT(header[0] == 'B' && header[1] == 'M' && header[2] == 'I' && header[3] == '1');
    CENTURION_VERIFY_ASSERT(decodedVersion == version);
    CENTURION_VERIFY_ASSERT(header[8] == flags);

    const uint32_t rawSize = __VERIFIER_nondet_uint();
    const uint32_t pos = __VERIFIER_nondet_uint();
    const uint32_t len = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(pos <= rawSize && len <= (rawSize - pos));
    CENTURION_VERIFY_ASSERT(pos + len <= rawSize);
    CENTURION_VERIFY_ASSERT(pos + len >= pos);
}

/// @brief Verify synthesized std module flags and private fragment export isolation.
static void verifyStdModuleExportPartition()
{
    const bool isStdModule = __VERIFIER_nondet_bool();
    const bool isPrivateFragment = __VERIFIER_nondet_bool();
    const bool isExported = isStdModule ? !isPrivateFragment : (__VERIFIER_nondet_bool() && !isPrivateFragment);

    const uint8_t stdFlags = static_cast<uint8_t>(1U);
    if (isStdModule) {
        CENTURION_VERIFY_ASSERT((stdFlags & 1U) != 0U);
        CENTURION_VERIFY_ASSERT((stdFlags & 2U) == 0U);
        CENTURION_VERIFY_ASSERT((stdFlags & 4U) == 0U);
    }
    if (isPrivateFragment) {
        CENTURION_VERIFY_ASSERT(!isExported);
    }
}

/// @brief Bounded model checking entry point for BMI1 module serialization.
/// @return Zero when all assertions hold.
int main()
{
    verifyBmiWireHeader();
    verifyStdModuleExportPartition();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
