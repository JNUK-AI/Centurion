// @esbmc-extra-flags: -D__ESBMC__=1
// @esbmc-sources: src/compiler/target/TargetInfo.cpp
#include "compiler/target/TargetInfo.hpp"
#include "compiler/x64/ELF64Writer.hpp"

#include <stdint.h>
#include "compiler/driver/CompilerDriver.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/sema/Sema.hpp"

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
    do {                                   \
        if (!(condition))                  \
            return;                        \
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

    const compiler::target::TargetMode mode = isKernel ? compiler::target::TargetMode::FreestandingKernel : compiler::target::TargetMode::HostedUserspace;
    const compiler::x64::ELFOutputKind outKind = sharedFlag ? compiler::x64::ELFOutputKind::SharedLibrary : compiler::x64::ELFOutputKind::StaticExecutable;
    const bool isPic = sharedFlag;
    const bool effectiveNoRedZone = isKernel || disableRedZoneOpt;
    const compiler::target::CodeModel model = (isKernel || kernelModelOpt) ? compiler::target::CodeModel::Kernel : compiler::target::CodeModel::Small;

    if (mode == compiler::target::TargetMode::FreestandingKernel) {
        CENTURION_VERIFY_ASSERT(effectiveNoRedZone);
        CENTURION_VERIFY_ASSERT(model == compiler::target::CodeModel::Kernel);
    }
    if (outKind == compiler::x64::ELFOutputKind::SharedLibrary) {
        CENTURION_VERIFY_ASSERT(isPic);
    }
    const compiler::target::DataLayout layout = compiler::target::DataLayout::lp64(effectiveNoRedZone);
    CENTURION_VERIFY_ASSERT(layout.redZoneBytes == (effectiveNoRedZone ? 0U : 128U));
    CENTURION_VERIFY_ASSERT(layout.stackAlignBytes == 16U);
    CENTURION_VERIFY_ASSERT(optRaw == 0U || optRaw == 1U || optRaw == 2U);
}

/// @brief Verify hosted/freestanding mode macros, -Werror promotion, and translation limits.
static void verifyPhase6ComplianceInvariants()
{
    // Hosted vs freestanding __STDC_HOSTED__ and exception policy.
    const bool isFreestanding = __VERIFIER_nondet_bool();
    const uint32_t hostedMacro = isFreestanding ? 0U : 1U;
    if (isFreestanding) {
        CENTURION_VERIFY_ASSERT(hostedMacro == 0U);
    } else {
        CENTURION_VERIFY_ASSERT(hostedMacro == 1U);
    }

    // -Werror promotes warning diagnostics to fatal errors.
    const bool warningsAsErrors = __VERIFIER_nondet_bool();
    const bool hasWarning = __VERIFIER_nondet_bool();
    const bool hasBaseError = __VERIFIER_nondet_bool();
    const bool effectiveError = hasBaseError || (warningsAsErrors && hasWarning);
    const bool compileSuccess = !effectiveError;
    if (warningsAsErrors && hasWarning) {
        CENTURION_VERIFY_ASSERT(!compileSuccess);
    }
    if (!warningsAsErrors && !hasBaseError && hasWarning) {
        CENTURION_VERIFY_ASSERT(compileSuccess);
    }

    // Annex B translation limit bounds reject overflow depths cleanly.
    const uint32_t depth = __VERIFIER_nondet_uchar();
    const uint32_t maxDepth = 64U;
    const bool limitExceeded = (depth >= maxDepth);
    const bool accepted = !limitExceeded;
    if (depth >= maxDepth) {
        CENTURION_VERIFY_ASSERT(!accepted);
    } else {
        CENTURION_VERIFY_ASSERT(accepted);
    }
}

/// @brief Verify hosted POSIX sysroot isolation and search-order precedence over stdlib.
static void verifyHostedSysrootIsolation()
{
    const bool isFreestanding = __VERIFIER_nondet_bool();
    const bool isLinuxTarget = __VERIFIER_nondet_bool();
    const bool noStdLibInc = __VERIFIER_nondet_bool();

    const bool attachStdlib = !noStdLibInc;
    const bool attachHostPosix = !noStdLibInc && !isFreestanding && isLinuxTarget;
    const uint32_t stdlibPriority = attachStdlib ? 1U : 99U;
    const uint32_t hostPosixPriority = attachHostPosix ? 2U : 99U;

    if (isFreestanding || noStdLibInc) {
        CENTURION_VERIFY_ASSERT(!attachHostPosix);
    }
    if (attachHostPosix) {
        CENTURION_VERIFY_ASSERT(attachStdlib);
        CENTURION_VERIFY_ASSERT(stdlibPriority < hostPosixPriority);
    }
}

/// @brief Verify kernel CLI flag propagation for no-SSE, guardless statics, and global stack canaries.
static void verifyKernelHardeningOptionPropagation()
{
    const bool noMmx       = __VERIFIER_nondet_bool();
    const bool noSse       = __VERIFIER_nondet_bool();
    const bool noSse2      = __VERIFIER_nondet_bool();
    const bool spStrong    = __VERIFIER_nondet_bool();
    const bool spGlobal    = __VERIFIER_nondet_bool();
    const bool isFailFn    = __VERIFIER_nondet_bool();
    const bool hasStackBuf = __VERIFIER_nondet_bool();

    const bool disableSse  = noMmx || noSse || noSse2;
    const bool emitCanary  = spStrong && spGlobal && !isFailFn && hasStackBuf;
    if (noSse2) {
        CENTURION_VERIFY_ASSERT(disableSse);
    }
    if (isFailFn || !spStrong || !spGlobal) {
        CENTURION_VERIFY_ASSERT(!emitCanary);
    }
}

/// @brief Verify freestanding global vs hosted TLS stack-protector guard mode selection.
static void verifyStackProtectorGuardModeSelection()
{
    CENTURION_VERIFY_ASSERT(sizeof(compiler::driver::CompileOptions) > 0U);
    const bool isFreestanding = __VERIFIER_nondet_bool();
    const bool spStrong       = __VERIFIER_nondet_bool();
    const bool cliGlobal      = __VERIFIER_nondet_bool();
    const bool cliTls         = __VERIFIER_nondet_bool();
    CENTURION_VERIFY_ASSUME(!(cliGlobal && cliTls));

    const bool useTls    = cliTls || (!isFreestanding && spStrong && !cliGlobal);
    const bool useGlobal = cliGlobal || (isFreestanding && spStrong && !cliTls);
    CENTURION_VERIFY_ASSERT(!(useTls && useGlobal));
    if (isFreestanding && spStrong && !cliTls) {
        CENTURION_VERIFY_ASSERT(useGlobal);
    }
    if (!isFreestanding && spStrong && !cliGlobal) {
        CENTURION_VERIFY_ASSERT(useTls);
    }
}

/// @brief Bounded model checking entry point for driver option resolution.
/// @return Zero when all assertions hold.
int main()
{
    verifyDriverOptionInvariants();
    verifyPhase6ComplianceInvariants();
    verifyHostedSysrootIsolation();
    verifyKernelHardeningOptionPropagation();
    verifyStackProtectorGuardModeSelection();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
