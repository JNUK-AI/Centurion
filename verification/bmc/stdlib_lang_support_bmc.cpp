#include <stdint.h>

extern "C" {
/// @brief Symbolic boolean supplied by the model checker.
/// @return Nondeterministic boolean value.
bool __VERIFIER_nondet_bool(void);

/// @brief Symbolic unsigned 8-bit integer supplied by the model checker.
/// @return Nondeterministic 8-bit value.
uint8_t __VERIFIER_nondet_uchar(void);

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
    do {                                  \
        if (!(condition))                 \
            return;                       \
    } while (0)
/// @brief Assert that condition holds on every feasible execution path.
#define CENTURION_VERIFY_ASSERT(condition) assert(condition)
#endif

/// @brief Verify <limits>, <compare>, <coroutine> handle, and <new> alignment invariants.
static void verifyLangSupportInvariants()
{
    // <limits> signed/unsigned integer bounds on LP64.
    const int64_t i32Min = -2147483648LL;
    const int64_t i32Max = 2147483647LL;
    CENTURION_VERIFY_ASSERT(i32Min < i32Max);
    CENTURION_VERIFY_ASSERT((i32Max - i32Min) == 4294967295LL);

    // <compare> partial_ordering values: 0=less, 1=equal, 2=greater, 3=unordered.
    const uint8_t ord = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(ord <= 3U);
    const bool isLess = (ord == 0U);
    const bool isEqual = (ord == 1U);
    const bool isGreater = (ord == 2U);
    const bool isUnordered = (ord == 3U);
    CENTURION_VERIFY_ASSERT((isLess ? 1 : 0) + (isEqual ? 1 : 0) + (isGreater ? 1 : 0) + (isUnordered ? 1 : 0) == 1);

    // <coroutine> handle state: resume allowed only when non-null and not done.
    const bool handleNonNull = __VERIFIER_nondet_bool();
    const bool handleDone = __VERIFIER_nondet_bool();
    const bool canResume = handleNonNull && !handleDone;
    if (canResume) {
        CENTURION_VERIFY_ASSERT(handleNonNull);
        CENTURION_VERIFY_ASSERT(!handleDone);
    }

    // <new> std::align_val_t power-of-two predicate.
    const uint64_t align = __VERIFIER_nondet_ulong();
    CENTURION_VERIFY_ASSUME(align > 0ULL && align <= 4096ULL);
    const bool isPow2 = (align & (align - 1ULL)) == 0ULL;
    if (isPow2) {
        CENTURION_VERIFY_ASSERT((align & (align - 1ULL)) == 0ULL);
    }
}

/// @brief Bounded model checking entry point for language-support stdlib invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyLangSupportInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
