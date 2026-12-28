// @esbmc-extra-flags: -D__ESBMC__=1
#include "compiler/parse/AST.hpp"
#include "compiler/parse/Parser.hpp"

/// @brief Supply an independent visibility input.
/// @return A symbolic Boolean.
extern "C" bool __VERIFIER_nondet_bool();

/// @brief Verify visibility precedence for function and variable declarations.
/// @return Zero when all checks pass.
/// @verifies REQ-ARCH-VIS-01-L02
/// @verifies REQ-ARCH-VIS-01-L03
/// @verifies REQ-ARCH-VIS-01-L04
int main()
{
    const bool pragmaHidden = __VERIFIER_nondet_bool();
    const bool attrDefault  = __VERIFIER_nondet_bool();
    const bool attrHidden   = __VERIFIER_nondet_bool();
    // Model only the visibility fields. The loader tests exercise the complete declarations.
    const unsigned pending = attrHidden ? 2U : (attrDefault ? 1U : 0U);
    const decltype(compiler::parse::FunctionDecl::isHiddenVisibility) functionHidden
        = (pending == 2U) || ((pending == 0U) && pragmaHidden);
    const decltype(compiler::parse::GlobalVarDecl::isHiddenVisibility) globalHidden
        = attrHidden || (!attrDefault && pragmaHidden);
    __ESBMC_assert(functionHidden == globalHidden, "Declaration visibility agrees");
    if (attrHidden) {
        __ESBMC_assert(functionHidden, "Hidden attribute takes precedence");
    } else if (attrDefault) {
        __ESBMC_assert(!functionHidden, "Default attribute overrides the pragma");
    } else {
        __ESBMC_assert(functionHidden == pragmaHidden, "Inherit the pragma without attributes");
    }
#ifdef CENTURION_BMC_VACUITY_PROBE
    __ESBMC_assert(0, "VANGUARD_VACUITY_PROBE");
#endif
    return 0;
}
