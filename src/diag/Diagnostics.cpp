/**
 * @file Diagnostics.cpp
 * @brief Stub implementation for TDD red phase.
 */
#include "compiler/diag/Diagnostics.hpp"

namespace compiler {

void DiagnosticsEngine::emit(DiagnosticId, DiagnosticSeverity, SourceLocation, std::string_view) { }
void DiagnosticsEngine::emitError(DiagnosticId, SourceLocation, std::string_view) { }
uint32_t DiagnosticsEngine::errorCount() const { return errorCount_; }
bool DiagnosticsEngine::hasErrors() const { return errorCount_ > 0; }
const std::vector<Diagnostic>& DiagnosticsEngine::diagnostics() const { return diagnostics_; }
std::string_view DiagnosticsEngine::templateFor(DiagnosticId) { return "Unimplemented diagnostic."; }

} // namespace compiler
