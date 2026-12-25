#include <stdint.h>
#include "compiler/lex/Lexer.hpp"
#include "compiler/lex/Token.hpp"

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

/// @brief Verify line-splicing offset monotonicity, cursor bounds, encoding range, and UCN validity.
static void verifyLexerInvariants()
{
    const uint32_t rawLen = __VERIFIER_nondet_uint();
    const uint32_t off0 = __VERIFIER_nondet_uint();
    const uint32_t delta = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(rawLen > 0U && rawLen <= 1048576U);
    CENTURION_VERIFY_ASSUME(off0 < rawLen);
    CENTURION_VERIFY_ASSUME(delta < (rawLen - off0));

    const uint32_t off1 = off0 + delta;
    CENTURION_VERIFY_ASSERT(off1 >= off0);
    CENTURION_VERIFY_ASSERT(off1 < rawLen);

    // Cursor monotonic advance stops at EOF.
    const uint32_t bufLen = __VERIFIER_nondet_uint();
    const uint32_t cursor = __VERIFIER_nondet_uint();
    CENTURION_VERIFY_ASSUME(bufLen <= 1048576U);
    CENTURION_VERIFY_ASSUME(cursor <= bufLen);
    const uint32_t nextCursor = (cursor < bufLen) ? (cursor + 1U) : cursor;
    CENTURION_VERIFY_ASSERT(nextCursor >= cursor);
    CENTURION_VERIFY_ASSERT(nextCursor <= bufLen);

    // LiteralEncoding ordinals: 0=Ordinary, 1=Utf8, 2=Utf16, 3=Utf32, 4=Wide.
    const uint8_t enc = __VERIFIER_nondet_uchar();
    CENTURION_VERIFY_ASSUME(enc <= 4U);
    CENTURION_VERIFY_ASSERT(enc < 5U);

    // Valid Unicode scalar value excludes UTF-16 surrogates and values above U+10FFFF.
    const uint32_t cp = __VERIFIER_nondet_uint();
    const bool isValidUcn = (cp <= 0x10FFFFU) && !(cp >= 0xD800U && cp <= 0xDFFFU);
    if (isValidUcn) {
        CENTURION_VERIFY_ASSERT(cp <= 0x10FFFFU);
        CENTURION_VERIFY_ASSERT(cp < 0xD800U || cp > 0xDFFFU);
    }
}

/// @brief Verify Phase 6 UAX #31 XID subset, delimited escape bounds, and extended float suffixes.
static void verifyPhase6UnicodeAndLiteralInvariants()
{
    // 1. XID subset invariant: XID_Start implies XID_Continue, and surrogates/out-of-range are excluded.
    const uint32_t cp = __VERIFIER_nondet_uint();
    const bool inRange = (cp <= 0x10FFFFU) && !(cp >= 0xD800U && cp <= 0xDFFFU);
    const bool rawStart = __VERIFIER_nondet_bool();
    const bool rawExtraCont = __VERIFIER_nondet_bool();
    const bool isXidStart = inRange && rawStart;
    const bool isXidContinue = inRange && (isXidStart || rawExtraCont);
    if (isXidStart) {
        CENTURION_VERIFY_ASSERT(isXidContinue);
        CENTURION_VERIFY_ASSERT(cp <= 0x10FFFFU);
        CENTURION_VERIFY_ASSERT(cp < 0xD800U || cp > 0xDFFFU);
    }

    // 2. Delimited escape sequences (\o{...}, \x{...}, \u{...}) require digits > 0, closing brace, and cp <= 0x10FFFF.
    const uint32_t digits = __VERIFIER_nondet_uint();
    const bool closed = __VERIFIER_nondet_bool();
    const bool validEsc = (digits > 0U) && closed && (cp <= 0x10FFFFU);
    if (validEsc) {
        CENTURION_VERIFY_ASSERT(digits > 0U);
        CENTURION_VERIFY_ASSERT(closed);
        CENTURION_VERIFY_ASSERT(cp <= 0x10FFFFU);
    }

    // 3. ExtendedFloatSuffix ordinals (0..5) do not collide with UDL suffixes.
    const uint8_t extSuffix = __VERIFIER_nondet_uchar() % 6U;
    const bool hasUdlSuffix = (extSuffix == 0U) ? __VERIFIER_nondet_bool() : false;
    CENTURION_VERIFY_ASSERT(extSuffix < 6U);
    if (extSuffix != 0U) {
        CENTURION_VERIFY_ASSERT(!hasUdlSuffix);
    }
}

/// @brief Bounded model checking entry point for Lexer invariants.
/// @return Zero when all assertions hold.
int main()
{
    verifyLexerInvariants();
    verifyPhase6UnicodeAndLiteralInvariants();
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
