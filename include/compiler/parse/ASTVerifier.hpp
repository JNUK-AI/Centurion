/**
 * @file ASTVerifier.hpp
 * @brief Structural verifier for parsed AST translation units.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/parse/AST.hpp"

namespace compiler {

/**
 * @brief Validates structural invariants on AST nodes before Sema.
 * @satisfies REQ-ARCH-AST-01
 */
class ASTVerifier {
public:
    /**
     * @brief Verify all functions, statements, and expressions in a TranslationUnit.
     * @param tu Translation unit root to inspect.
     * @param diag Diagnostic engine receiving verifier error reports.
     * @return True when the AST satisfies all structural invariants.
     * @satisfies REQ-ARCH-AST-01
     */
    static bool verify(const TranslationUnit* tu, DiagnosticsEngine& diag);
};

} // namespace compiler
