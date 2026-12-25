/**
 * @file SSAVerifier.hpp
 * @brief Dominance, single-definition, and terminator verifier for SSA modules.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/ssa/SSA.hpp"

namespace compiler::ssa {

/**
 * @brief Verifies SSA structural, single-definition, and dominance invariants.
 * @satisfies REQ-ARCH-SSA-01-L04
 */
class SSAVerifier {
public:
    /**
     * @brief Verify every function and basic block in an SSAModule.
     * @param module SSA module to inspect.
     * @param diag Diagnostic engine for verifier errors.
     * @return True when single-definition, dominance, and terminator rules hold.
     * @satisfies REQ-ARCH-SSA-01-L04
     */
    static bool verify(const SSAModule& module, compiler::diag::DiagnosticsEngine& diag);
};

} // namespace compiler::ssa
