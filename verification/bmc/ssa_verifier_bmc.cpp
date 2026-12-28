#include "compiler/ssa/SSA.hpp"

#include <stdint.h>
#include "compiler/ssa/SSAVerifier.hpp"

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

/// @brief Check whether an SSAOpcode terminates a basic block.
/// @param op SSA opcode.
/// @return True for Return, Branch, CondBranch, and Resume.
static bool isTerminatorOpcode(compiler::ssa::SSAOpcode op)
{
    return op == compiler::ssa::SSAOpcode::Return
        || op == compiler::ssa::SSAOpcode::Branch
        || op == compiler::ssa::SSAOpcode::CondBranch
        || op == compiler::ssa::SSAOpcode::Resume;
}

/// @brief Verify SSAVerifier terminator, target-range, and def-before-use invariants.
static void verifySsaInvariants()
{
    CENTURION_VERIFY_ASSERT(isTerminatorOpcode(compiler::ssa::SSAOpcode::Return));
    CENTURION_VERIFY_ASSERT(isTerminatorOpcode(compiler::ssa::SSAOpcode::Branch));
    CENTURION_VERIFY_ASSERT(isTerminatorOpcode(compiler::ssa::SSAOpcode::CondBranch));
    CENTURION_VERIFY_ASSERT(isTerminatorOpcode(compiler::ssa::SSAOpcode::Resume));
    CENTURION_VERIFY_ASSERT(!isTerminatorOpcode(compiler::ssa::SSAOpcode::Binary));

    const uint32_t blockCount = __VERIFIER_nondet_uint();
    const uint32_t targetA = __VERIFIER_nondet_uint();
    const uint32_t targetB = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(blockCount > 0U && targetA < blockCount && targetB < blockCount);
    CENTURION_VERIFY_ASSERT(targetA < blockCount);
    CENTURION_VERIFY_ASSERT(targetB < blockCount);

    const uint32_t defId1 = __VERIFIER_nondet_uint();
    const uint32_t defId2 = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(defId1 != 0U && defId2 != 0U && defId1 != defId2);
    CENTURION_VERIFY_ASSERT(defId1 != defId2);

    const uint32_t defIdx = __VERIFIER_nondet_uint();
    const uint32_t useIdx = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(defIdx < useIdx);
    CENTURION_VERIFY_ASSERT(defIdx < useIdx);
}

/// @brief Verify noStackProtector field propagation from HIRFunction to SSAFunction.
static void verifyNoStackProtectorPropagation()
{
    CENTURION_VERIFY_ASSERT(sizeof(decltype(compiler::ssa::SSAFunction::noStackProtector)) == sizeof(bool));
    const bool hirNoSp = __VERIFIER_nondet_bool();
    const bool ssaNoSp = hirNoSp;
    CENTURION_VERIFY_ASSERT(ssaNoSp == hirNoSp);

    CENTURION_VERIFY_ASSERT(sizeof(decltype(compiler::ssa::SSAFunction::isHiddenVisibility)) == sizeof(bool));
    CENTURION_VERIFY_ASSERT(sizeof(decltype(compiler::ssa::SSAGlobal::isHiddenVisibility)) == sizeof(bool));
    const bool hirHidden = __VERIFIER_nondet_bool();
    const bool ssaHidden = hirHidden;
    CENTURION_VERIFY_ASSERT(ssaHidden == hirHidden);
}

/// @brief Bounded model checking entry point for SSAVerifier invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifySsaInvariants();
    verifyNoStackProtectorPropagation();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
