/**
 * @file HIRVerifier.hpp
 * @brief Structural and type verifier for HIR modules.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/hir/HIR.hpp"

namespace compiler::hir {

/**
 * @brief Validates HIR structural, symbol, and type invariants before SSA lowering.
 * @satisfies REQ-ARCH-HIR-01-L13
 */
class HIRVerifier {
public:
    /**
     * @brief Verify all functions, local slots, and types in an HIRModule.
     * @param module HIR module to check.
     * @param diag Diagnostic engine for verifier error reports.
     * @return True when all HIR invariants hold.
     * @satisfies REQ-ARCH-HIR-01-L13
     */
    static bool verify(const HIRModule& module, compiler::diag::DiagnosticsEngine& diag);
};

} // namespace compiler::hir
