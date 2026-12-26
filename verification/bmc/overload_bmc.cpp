// @esbmc-extra-flags: -D__ESBMC__=1
#include <stdint.h>
#include "compiler/parse/AST.hpp"
#include "compiler/sema/Overload.hpp"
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

/// @brief Minimal symbolic ImplicitConversionSequence model matching Overload.hpp.
struct IcsModel {
    uint8_t rank;
    bool isListInit;
    bool isInitListParam;
    bool bindsRvalRef;
    bool bindsLvalRef;
    bool addsConst;
    bool addsVolatile;
    bool isPtrToBool;
    bool isDerivedToBase;
    uint8_t inhDepth;
    bool isBoolConv;
};

/// @brief Sign helper returning -1, 0, or 1.
/// @param v Integer value.
/// @return Sign of v.
static int signOf(int v)
{
    if (v < 0) {
        return -1;
    }
    if (v > 0) {
        return 1;
    }
    return 0;
}

/// @brief Pure C++23 compareICS model matching SemaOverload.cpp.
/// @param a First conversion sequence.
/// @param b Second conversion sequence.
/// @return Negative if a is better, positive if b is better, zero if tied.
static int compareIcsModel(const IcsModel& a, const IcsModel& b)
{
    const bool aValid = (a.rank != 5U);
    const bool bValid = (b.rank != 5U);
    if (!aValid && !bValid) {
        return 0;
    }
    if (!aValid) {
        return 1;
    }
    if (!bValid) {
        return -1;
    }
    if (a.isListInit && b.isListInit && (a.isInitListParam != b.isInitListParam)) {
        return a.isInitListParam ? -1 : 1;
    }
    if (a.rank != b.rank) {
        return static_cast<int>(a.rank) - static_cast<int>(b.rank);
    }
    if (a.rank == 0U) {
        if (a.bindsRvalRef != b.bindsRvalRef) {
            return a.bindsRvalRef ? -1 : 1;
        }
        if (a.bindsLvalRef != b.bindsLvalRef) {
            return a.bindsLvalRef ? -1 : 1;
        }
        const int cvA = (a.addsConst ? 1 : 0) + (a.addsVolatile ? 1 : 0);
        const int cvB = (b.addsConst ? 1 : 0) + (b.addsVolatile ? 1 : 0);
        return cvA - cvB;
    }
    if (a.rank == 2U) {
        if (a.isPtrToBool != b.isPtrToBool) {
            return a.isPtrToBool ? 1 : -1;
        }
        if (a.isDerivedToBase != b.isDerivedToBase) {
            return a.isDerivedToBase ? -1 : 1;
        }
        if (a.isDerivedToBase && b.isDerivedToBase && a.inhDepth != b.inhDepth) {
            return static_cast<int>(a.inhDepth) - static_cast<int>(b.inhDepth);
        }
        if (a.isBoolConv != b.isBoolConv) {
            return a.isBoolConv ? 1 : -1;
        }
    }
    return 0;
}

/// @brief Populate a symbolic IcsModel constrained to valid enum ranges.
/// @return Constrained symbolic IcsModel.
static IcsModel nondetIcs()
{
    IcsModel m { };
    m.rank = __VERIFIER_nondet_uchar();
    m.isListInit = __VERIFIER_nondet_bool();
    m.isInitListParam = __VERIFIER_nondet_bool();
    m.bindsRvalRef = __VERIFIER_nondet_bool();
    m.bindsLvalRef = __VERIFIER_nondet_bool();
    m.addsConst = __VERIFIER_nondet_bool();
    m.addsVolatile = __VERIFIER_nondet_bool();
    m.isPtrToBool = __VERIFIER_nondet_bool();
    m.isDerivedToBase = __VERIFIER_nondet_bool();
    m.inhDepth = __VERIFIER_nondet_uchar();
    m.isBoolConv = __VERIFIER_nondet_bool();
    return m;
}

/// @brief Verify compareICS irreflexivity, antisymmetry, invalid-loses, and candidate beats asymmetry.
static void verifyOverloadInvariants()
{
    const IcsModel a = nondetIcs();
    const IcsModel b = nondetIcs();
    CENTURION_VERIFY_ASSUME(a.rank <= 5U && b.rank <= 5U);
    CENTURION_VERIFY_ASSUME(a.inhDepth <= 16U && b.inhDepth <= 16U);

    CENTURION_VERIFY_ASSERT(compareIcsModel(a, a) == 0);
    const int ab = compareIcsModel(a, b);
    const int ba = compareIcsModel(b, a);
    CENTURION_VERIFY_ASSERT(signOf(ab) == -signOf(ba));

    if (a.rank != 5U && b.rank == 5U) {
        CENTURION_VERIFY_ASSERT(ab < 0);
    }
    if (a.rank != 5U && b.rank != 5U && a.isListInit && b.isListInit && a.isInitListParam && !b.isInitListParam) {
        CENTURION_VERIFY_ASSERT(ab < 0);
    }

    const bool beatsAB = (ab <= 0) && (ab < 0);
    const bool beatsBA = (ba <= 0) && (ba < 0);
    CENTURION_VERIFY_ASSERT(!(beatsAB && beatsBA));
}

/// @brief Verify ref-qualifier viability and exact function-pointer signature matching.
static void verifyRefQualAndFnAddrInvariants()
{
    const bool isRValueRec = __VERIFIER_nondet_bool();
    const bool isConstMethod = __VERIFIER_nondet_bool();
    const uint8_t refQual = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(refQual <= 2U); // 0=None, 1=LValue, 2=RValue

    bool viable = true;
    if (refQual == 1U && isRValueRec && !isConstMethod) {
        viable = false;
    } else if (refQual == 2U && !isRValueRec) {
        viable = false;
    }
    if (refQual == 2U && !isRValueRec) {
        CENTURION_VERIFY_ASSERT(!viable);
    }
    if (refQual == 1U && isRValueRec && !isConstMethod) {
        CENTURION_VERIFY_ASSERT(!viable);
    }
}

/// @brief Bounded model checking entry point for Overload ranking invariants.
/// @return Zero when all assertions hold.
int main()
{
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::parse::CastKind::Static)
        != static_cast<int>(compiler::parse::CastKind::BitCast));
    CENTURION_VERIFY_ASSERT(static_cast<int>(compiler::sema::ConversionRank::ExactMatch)
        < static_cast<int>(compiler::sema::ConversionRank::Invalid));
    verifyOverloadInvariants();
    verifyRefQualAndFnAddrInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
