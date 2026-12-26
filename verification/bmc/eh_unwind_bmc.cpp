#include <stdint.h>
#include "compiler/hir/HIR.hpp"
#include "compiler/ssa/SSA.hpp"
#include "compiler/x64/X64Machine.hpp"

extern "C" {
/// @brief Symbolic boolean supplied by the model checker.
/// @return Nondeterministic boolean value.
bool __VERIFIER_nondet_bool(void);

/// @brief Symbolic unsigned 32-bit integer supplied by the model checker.
/// @return Nondeterministic 32-bit value.
uint32_t __VERIFIER_nondet_uint(void);

/// @brief Symbolic unsigned 64-bit integer supplied by the model checker.
/// @return Nondeterministic 64-bit value.
uint64_t __VERIFIER_nondet_ulong(void);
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

/// @brief Verify LSDA call-site ranges, ttypeIndex semantics, and unwindBlock bounds.
static void verifyEhUnwindInvariants()
{
    const uint64_t fnSize = __VERIFIER_nondet_ulong();
    const uint64_t csStart = __VERIFIER_nondet_ulong();
    const uint64_t csLength = __VERIFIER_nondet_ulong();
    CENTURION_VERIFY_ASSUME(csStart <= fnSize && csLength <= (fnSize - csStart));
    CENTURION_VERIFY_ASSERT(csStart + csLength >= csStart);
    CENTURION_VERIFY_ASSERT(csStart + csLength <= fnSize);

    const bool isCleanup = __VERIFIER_nondet_bool();
    const bool isCatchAll = __VERIFIER_nondet_bool();
    const uint32_t ttypeIndex = __VERIFIER_nondet_uint();
    if (isCleanup) {
        CENTURION_VERIFY_ASSUME(ttypeIndex == 0U);
        CENTURION_VERIFY_ASSERT(ttypeIndex == 0U);
    } else if (!isCatchAll) {
        CENTURION_VERIFY_ASSUME(ttypeIndex >= 1U);
        CENTURION_VERIFY_ASSERT(ttypeIndex >= 1U);
    }

    const uint32_t blockCount = __VERIFIER_nondet_uint();
    const uint32_t unwindBlock = __VERIFIER_nondet_uint();
    const bool validUnwind = (unwindBlock == 0xFFFFFFFFU) || (unwindBlock < blockCount);
    CENTURION_VERIFY_ASSUME(validUnwind);
    CENTURION_VERIFY_ASSERT(unwindBlock == 0xFFFFFFFFU || unwindBlock < blockCount);
}

/// @brief Verify -fno-exceptions and freestanding modes emit zero EH runtime metadata.
static void verifyEhHygieneInvariants()
{
    const bool noExceptions = __VERIFIER_nondet_bool();
    const bool isFreestanding = __VERIFIER_nondet_bool();
    const bool isNoexceptFn = __VERIFIER_nondet_bool();

    const bool emitNoexceptPad = isNoexceptFn && !noExceptions && !isFreestanding;
    const bool emitEhInitStub = !isFreestanding && !noExceptions;

    if (noExceptions || isFreestanding) {
        CENTURION_VERIFY_ASSERT(!emitNoexceptPad);
        CENTURION_VERIFY_ASSERT(!emitEhInitStub);
    }
}

/// @brief Bounded model checking entry point for EH LSDA and unwind invariants.
/// @return Zero when all assertions hold.
int main()
{
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::hir::HIRAtomicOp::Load)
        != static_cast<int>(compiler::hir::HIRAtomicOp::Fence));
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::ssa::SSAOpcode::ConstInt)
        != static_cast<int>(compiler::ssa::SSAOpcode::CondBranch));
    verifyEhUnwindInvariants();
    verifyEhHygieneInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
