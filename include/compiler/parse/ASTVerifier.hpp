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
 */
class ASTVerifier {
public:
    /**
     * @brief Verify all functions, statements, and expressions in a TranslationUnit.
     * @param tu Translation unit root to inspect.
     * @param diag Diagnostic engine receiving verifier error reports.
     * @return True when the AST satisfies all structural invariants.
     */
    static bool verify(const TranslationUnit* tu, DiagnosticsEngine& diag);
};

} // namespace compiler
