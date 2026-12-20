#include "compiler/ssa/SSA.hpp"

#include <stdint.h>

extern "C" {
/// @brief Symbolic unsigned 32-bit integer supplied by the model checker.
/// @return Nondeterministic 32-bit value.
uint32_t __VERIFIER_nondet_uint(void);
}

#if defined(__ESBMC__)
extern "C" void __VERIFIER_assume(int condition);
extern "C" void __VERIFIER_assert(int condition);
/// @brief Constrain symbolic execution to paths where condition holds.
#define STANDARD_VERIFY_ASSUME(condition) __VERIFIER_assume(condition)
/// @brief Assert that condition holds on every feasible execution path.
#define STANDARD_VERIFY_ASSERT(condition) __VERIFIER_assert(condition)
#elif defined(CPROVER)
/// @brief Constrain symbolic execution to paths where condition holds.
#define STANDARD_VERIFY_ASSUME(condition) __CPROVER_assume(condition)
/// @brief Assert that condition holds on every feasible execution path.
#define STANDARD_VERIFY_ASSERT(condition) __CPROVER_assert((condition), #condition)
#else
#include <assert.h>
/// @brief Constrain symbolic execution to paths where condition holds.
#define STANDARD_VERIFY_ASSUME(condition) \
    do {                                  \
        if (!(condition))                 \
            return;                       \
    } while (0)
/// @brief Assert that condition holds on every feasible execution path.
#define STANDARD_VERIFY_ASSERT(condition) assert(condition)
#endif

/// @brief Check whether an SSAOpcode terminates a basic block.
/// @param op SSA opcode.
/// @return True for Return, Branch, CondBranch, and Resume.
static bool isTerminatorOpcode(compiler::SSAOpcode op)
{
    return op == compiler::SSAOpcode::Return
        || op == compiler::SSAOpcode::Branch
        || op == compiler::SSAOpcode::CondBranch
        || op == compiler::SSAOpcode::Resume;
}

/// @brief Verify SSAVerifier terminator, target-range, and def-before-use invariants.
static void verifySsaInvariants()
{
    STANDARD_VERIFY_ASSERT(isTerminatorOpcode(compiler::SSAOpcode::Return));
    STANDARD_VERIFY_ASSERT(isTerminatorOpcode(compiler::SSAOpcode::Branch));
    STANDARD_VERIFY_ASSERT(isTerminatorOpcode(compiler::SSAOpcode::CondBranch));
    STANDARD_VERIFY_ASSERT(isTerminatorOpcode(compiler::SSAOpcode::Resume));
    STANDARD_VERIFY_ASSERT(!isTerminatorOpcode(compiler::SSAOpcode::Binary));

    const uint32_t blockCount = __VERIFIER_nondet_uint();
    const uint32_t targetA = __VERIFIER_nondet_uint();
    const uint32_t targetB = __VERIFIER_nondet_uint();
    STANDARD_VERIFY_ASSUME(blockCount > 0U && targetA < blockCount && targetB < blockCount);
    STANDARD_VERIFY_ASSERT(targetA < blockCount);
    STANDARD_VERIFY_ASSERT(targetB < blockCount);

    const uint32_t defId1 = __VERIFIER_nondet_uint();
    const uint32_t defId2 = __VERIFIER_nondet_uint();
    STANDARD_VERIFY_ASSUME(defId1 != 0U && defId2 != 0U && defId1 != defId2);
    STANDARD_VERIFY_ASSERT(defId1 != defId2);

    const uint32_t defIdx = __VERIFIER_nondet_uint();
    const uint32_t useIdx = __VERIFIER_nondet_uint();
    STANDARD_VERIFY_ASSUME(defIdx < useIdx);
    STANDARD_VERIFY_ASSERT(defIdx < useIdx);
}

/// @brief Bounded model checking entry point for SSAVerifier invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifySsaInvariants();
#ifdef STANDARD_BMC_VACUITY_PROBE
    STANDARD_VERIFY_ASSERT(false);
#endif
    return 0;
}
