/**
 * @file Diagnostics.cpp
 * @brief ASD-STE100 diagnostic catalog and emission engine implementation.
 */
#include "compiler/diag/Diagnostics.hpp"

namespace compiler {

void DiagnosticsEngine::setSourceManager(const SourceManager* sourceManager)
{
    sourceManager_ = sourceManager;
}

void DiagnosticsEngine::emit(DiagnosticId id, DiagnosticSeverity severity, SourceLocation loc, std::string_view detail)
{
    std::string text(templateFor(id));
    if (!detail.empty()) {
        text.append(" Detail: ");
        text.append(detail);
        text.push_back('.');
    }

    if (warningsAsErrors_ && severity == DiagnosticSeverity::Warning) {
        severity = DiagnosticSeverity::Error;
    }

    if (severity == DiagnosticSeverity::Error) {
        ++errorCount_;
    }

    std::string path;
    if (sourceManager_ != nullptr && loc.isValid()) {
        path = std::string(sourceManager_->filePath(loc.fileId));
    }

    diagnostics_.push_back(Diagnostic { id, severity, loc, std::move(text), std::move(path) });
}

void DiagnosticsEngine::emitError(DiagnosticId id, SourceLocation loc, std::string_view detail)
{
    emit(id, DiagnosticSeverity::Error, loc, detail);
}

uint32_t DiagnosticsEngine::errorCount() const
{
    return errorCount_;
}

void DiagnosticsEngine::setWarningsAsErrors(bool enable)
{
    warningsAsErrors_ = enable;
}

bool DiagnosticsEngine::warningsAsErrors() const
{
    return warningsAsErrors_;
}

bool DiagnosticsEngine::hasErrors() const
{
    return errorCount_ > 0;
}

size_t DiagnosticsEngine::snapshot() const
{
    return diagnostics_.size();
}

void DiagnosticsEngine::restore(size_t count)
{
    while (diagnostics_.size() > count) {
        if (diagnostics_.back().severity == DiagnosticSeverity::Error && errorCount_ > 0) {
            --errorCount_;
        }
        diagnostics_.pop_back();
    }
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
    case DiagnosticId::PreprocessorError:
        return "Preprocessor stopped on an error directive.";
    case DiagnosticId::PreprocessorWarning:
        return "Preprocessor reached a warning directive.";
    case DiagnosticId::StaticAssertFailed:
        return "Static assertion failed during constant evaluation.";
    case DiagnosticId::InvalidInlineAsm:
        return "Inline assembly statement uses an unsupported template or constraint.";
    case DiagnosticId::ConstraintNotSatisfied:
        return "Template argument does not satisfy the concept constraint.";
    case DiagnosticId::AmbiguousOverload:
        return "Function call matches more than one overload.";
    case DiagnosticId::DeletedFunctionCall:
        return "Program calls a deleted function.";
    case DiagnosticId::ConstEvalRequired:
        return "Consteval function requires compile-time constant arguments.";
    case DiagnosticId::ExceptionsDisabled:
        return "Target mode disables exception statements and throw expressions.";
    case DiagnosticId::RttiDisabled:
        return "Target mode disables dynamic_cast and typeid expressions.";
    case DiagnosticId::OverrideError:
        return "Virtual method override does not match a base method.";
    case DiagnosticId::AbstractClassInstantiation:
        return "Compiler cannot construct an abstract class with pure virtual methods.";
    case DiagnosticId::ModuleNotFound:
        return "Compiler cannot locate the imported C++ module file.";
    case DiagnosticId::ModulePrivateAccess:
        return "Caller cannot access an unexported symbol from an imported module.";
    case DiagnosticId::InvalidCoroutine:
        return "Coroutine return type lacks a valid promise_type member.";
    case DiagnosticId::AccessViolation:
        return "Member access breaks class access control.";
    case DiagnosticId::AmbiguousMember:
        return "Member or base class lookup is ambiguous.";
    case DiagnosticId::VerifierFailure:
        return "Internal verifier detected an invalid invariant.";
    case DiagnosticId::NarrowingConversion:
        return "Braced initializer causes a narrowing conversion.";
    case DiagnosticId::IncompleteType:
        return "Declaration or expression uses an incomplete type.";
    case DiagnosticId::InvalidCast:
        return "Cast operator cannot convert between the specified types.";
    case DiagnosticId::NonConstLValueBind:
        return "Non-const lvalue reference cannot bind to this operand.";
    case DiagnosticId::ConstEvalFailure:
        return "Constant expression evaluation failed.";
    case DiagnosticId::DeductionFailure:
        return "Template argument deduction failed for this call.";
    case DiagnosticId::OdrRedefinition:
        return "Symbol has conflicting definitions in this translation unit.";
    case DiagnosticId::PackArityMismatch:
        return "Parameter pack expansion has mismatched pack lengths.";
    }
    return "Unknown diagnostic condition.";
}

} // namespace compiler
