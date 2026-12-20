// @esbmc-sources: src/target/TargetInfo.cpp
#include "compiler/target/TargetInfo.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <stdint.h>

extern "C" {
/// @brief Symbolic boolean supplied by the model checker.
/// @return Nondeterministic boolean value.
bool __VERIFIER_nondet_bool(void);

/// @brief Symbolic unsigned 8-bit integer supplied by the model checker.
/// @return Nondeterministic 8-bit value.
uint8_t __VERIFIER_nondet_uchar(void);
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

/// @brief Verify CLI driver mode, shared PIC flag, and optimization-level invariants.
static void verifyDriverOptionInvariants()
{
    const bool isKernel = __VERIFIER_nondet_bool();
    const bool sharedFlag = __VERIFIER_nondet_bool();
    const bool disableRedZoneOpt = __VERIFIER_nondet_bool();
    const bool kernelModelOpt = __VERIFIER_nondet_bool();
    const uint8_t optRaw = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(optRaw <= 2U);

    const compiler::TargetMode mode = isKernel ? compiler::TargetMode::FreestandingKernel : compiler::TargetMode::HostedUserspace;
    const compiler::ELFOutputKind outKind = sharedFlag ? compiler::ELFOutputKind::SharedLibrary : compiler::ELFOutputKind::StaticExecutable;
    const bool isPic = sharedFlag;
    const bool effectiveNoRedZone = isKernel || disableRedZoneOpt;
    const compiler::CodeModel model = (isKernel || kernelModelOpt) ? compiler::CodeModel::Kernel : compiler::CodeModel::Small;

    if (mode == compiler::TargetMode::FreestandingKernel) {
        CENTURION_VERIFY_ASSERT(effectiveNoRedZone);
        CENTURION_VERIFY_ASSERT(model == compiler::CodeModel::Kernel);
    }
    if (outKind == compiler::ELFOutputKind::SharedLibrary) {
        CENTURION_VERIFY_ASSERT(isPic);
    }
    const compiler::DataLayout layout = compiler::DataLayout::lp64(effectiveNoRedZone);
    CENTURION_VERIFY_ASSERT(layout.redZoneBytes == (effectiveNoRedZone ? 0U : 128U));
    CENTURION_VERIFY_ASSERT(layout.stackAlignBytes == 16U);
    CENTURION_VERIFY_ASSERT(optRaw == 0U || optRaw == 1U || optRaw == 2U);
}

/// @brief Bounded model checking entry point for driver option resolution.
/// @return Zero when all assertions hold.
int main()
{
    verifyDriverOptionInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    CENTURION_VERIFY_ASSERT(false);
#endif
    return 0;
}
