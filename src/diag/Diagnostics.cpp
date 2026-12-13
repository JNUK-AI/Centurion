/**
 * @file Diagnostics.cpp
 * @brief ASD-STE100 diagnostic catalog and emission engine implementation.
 */
#include "compiler/diag/Diagnostics.hpp"

namespace compiler {

void DiagnosticsEngine::emit(DiagnosticId id, DiagnosticSeverity severity, SourceLocation loc, std::string_view detail)
{
    std::string text(templateFor(id));
    if (!detail.empty()) {
        text.append(" Detail: ");
        text.append(detail);
        text.push_back('.');
    }

    if (severity == DiagnosticSeverity::Error) {
        ++errorCount_;
    }

    diagnostics_.push_back(Diagnostic { id, severity, loc, std::move(text) });
}

void DiagnosticsEngine::emitError(DiagnosticId id, SourceLocation loc, std::string_view detail)
{
    emit(id, DiagnosticSeverity::Error, loc, detail);
}

uint32_t DiagnosticsEngine::errorCount() const
{
    return errorCount_;
}

bool DiagnosticsEngine::hasErrors() const
{
    return errorCount_ > 0;
}

const std::vector<Diagnostic>& DiagnosticsEngine::diagnostics() const
{
    return diagnostics_;
}

std::string_view DiagnosticsEngine::templateFor(DiagnosticId id)
{
    switch (id) {
    case DiagnosticId::None:
        return "No diagnostic condition exists.";
    case DiagnosticId::UnexpectedCharacter:
        return "Input contains an unexpected character.";
    case DiagnosticId::UnterminatedBlockComment:
        return "Block comment has no closing delimiter.";
    case DiagnosticId::ExpectedToken:
        return "Parser requires the expected token.";
    case DiagnosticId::ExpectedExpression:
        return "Parser requires a valid expression.";
    case DiagnosticId::ExpectedType:
        return "Parser requires a valid type specifier.";
    case DiagnosticId::UndeclaredIdentifier:
        return "Identifier has no prior declaration in scope.";
    case DiagnosticId::DuplicateDeclaration:
        return "Identifier already exists in the current scope.";
    case DiagnosticId::ArgumentCountMismatch:
        return "Function call supplies an incorrect argument count.";
    case DiagnosticId::TypeMismatch:
        return "Expression type does not match target type.";
    case DiagnosticId::MissingReturnStatement:
        return "Non-void function lacks a return statement on all paths.";
    case DiagnosticId::InvalidRedZoneAccess:
        return "Kernel function accesses memory below RSP under disabled red zone.";
    case DiagnosticId::InvalidKernelRelocation:
        return "Kernel code model rejects this relocation kind.";
    case DiagnosticId::IncludeNotFound:
        return "Preprocessor cannot open the included file.";
    case DiagnosticId::StaticAssertFailed:
        return "Static assertion failed during constant evaluation.";
    case DiagnosticId::InvalidInlineAsm:
        return "Inline assembly statement uses an unsupported template or constraint.";
    case DiagnosticId::VerifierFailure:
        return "Internal verifier detected an invalid invariant.";
    }
    return "Unknown diagnostic condition.";
}

} // namespace compiler
