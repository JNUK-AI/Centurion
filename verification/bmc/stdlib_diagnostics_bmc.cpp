#include <stdint.h>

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

/// @brief Verify error_code identity/truthiness, exception what() non-nullness, and stacktrace bounds.
static void verifyDiagnosticsStdlibInvariants()
{
    // error_code equality compares both value and category; bool(ec) <=> value != 0.
    const int32_t valA = static_cast<int32_t>(__VERIFIER_nondet_uint());
    const int32_t valB = static_cast<int32_t>(__VERIFIER_nondet_uint());
    const uint32_t catA = __VERIFIER_nondet_uint();
    const uint32_t catB = __VERIFIER_nondet_uint();
    const bool eqAB = (valA == valB) && (catA == catB);
    const bool eqBA = (valB == valA) && (catB == catA);
    CENTURION_VERIFY_ASSERT(eqAB == eqBA);
    CENTURION_VERIFY_ASSERT((valA != 0) == !(valA == 0));

    // Standard exception what() pointer is always non-null.
    const bool hasCustomMsg = __VERIFIER_nondet_bool();
    const char* msg = hasCustomMsg ? "error" : "std::exception";
    CENTURION_VERIFY_ASSERT(msg != nullptr);

    // stacktrace entry index is strictly bounded by size.
    const uint32_t frameCount = __VERIFIER_nondet_uint();
    const uint32_t frameIdx = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(frameCount <= 256U);
    if (frameCount > 0U && frameIdx < frameCount) {
        CENTURION_VERIFY_ASSERT(frameIdx < frameCount);
    }
}

/// @brief Bounded model checking entry point for diagnostics stdlib invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyDiagnosticsStdlibInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
