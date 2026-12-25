/**
 * @file Diagnostics.cpp
 * @brief ASD-STE100 diagnostic catalogue and emission engine implementation.
 */
#include "compiler/diag/Diagnostics.hpp"

#include <array>
#include <utility>

namespace compiler::diag {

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

    if (warningsAsErrors_ && (severity == DiagnosticSeverity::Warning)) {
        severity = DiagnosticSeverity::Error;
    }

    if (severity == DiagnosticSeverity::Error) {
        ++errorCount_;
    }

    std::string path;
    if ((sourceManager_ != nullptr) && loc.isValid()) {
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
        if ((diagnostics_.back().severity == DiagnosticSeverity::Error) && (errorCount_ > 0)) {
            --errorCount_;
        }
        diagnostics_.pop_back();
    }
}

const std::vector<Diagnostic>& DiagnosticsEngine::diagnostics() const
{
    return diagnostics_;
}

namespace {

constexpr std::array<std::pair<compiler::diag::DiagnosticId, std::string_view>, 40> kDiagnosticTemplates = { {
    { compiler::diag::DiagnosticId::None, "No diagnostic condition exists." },
    { compiler::diag::DiagnosticId::UnexpectedCharacter, "Input contains an unexpected character." },
    { compiler::diag::DiagnosticId::UnterminatedBlockComment, "Block comment has no closing delimiter." },
    { compiler::diag::DiagnosticId::ExpectedToken, "Parser requires the expected token." },
    { compiler::diag::DiagnosticId::ExpectedExpression, "Parser requires a valid expression." },
    { compiler::diag::DiagnosticId::ExpectedType, "Parser requires a valid type specifier." },
    { compiler::diag::DiagnosticId::UndeclaredIdentifier, "Identifier has no prior declaration in scope." },
    { compiler::diag::DiagnosticId::DuplicateDeclaration, "Identifier already exists in the current scope." },
    { compiler::diag::DiagnosticId::ArgumentCountMismatch, "Function call supplies an incorrect argument count." },
    { compiler::diag::DiagnosticId::TypeMismatch, "Expression type does not match target type." },
    { compiler::diag::DiagnosticId::MissingReturnStatement,
        "Non-void function lacks a return statement on all paths." },
    { compiler::diag::DiagnosticId::InvalidRedZoneAccess,
        "Kernel function accesses memory below RSP under disabled red zone." },
    { compiler::diag::DiagnosticId::InvalidKernelRelocation, "Kernel code model rejects this relocation kind." },
    { compiler::diag::DiagnosticId::IncludeNotFound, "Preprocessor cannot open the included file." },
    { compiler::diag::DiagnosticId::PreprocessorError, "Preprocessor stopped on an error directive." },
    { compiler::diag::DiagnosticId::PreprocessorWarning, "Preprocessor reached a warning directive." },
    { compiler::diag::DiagnosticId::StaticAssertFailed, "Static assertion failed during constant evaluation." },
    { compiler::diag::DiagnosticId::InvalidInlineAsm,
        "Inline assembly statement uses an unsupported template or constraint." },
    { compiler::diag::DiagnosticId::ConstraintNotSatisfied,
        "Template argument does not satisfy the concept constraint." },
    { compiler::diag::DiagnosticId::AmbiguousOverload, "Function call matches more than one overload." },
    { compiler::diag::DiagnosticId::DeletedFunctionCall, "Program calls a deleted function." },
    { compiler::diag::DiagnosticId::ConstEvalRequired, "Consteval function requires compile-time constant arguments." },
    { compiler::diag::DiagnosticId::ExceptionsDisabled,
        "Target mode disables exception statements and throw expressions." },
    { compiler::diag::DiagnosticId::RttiDisabled, "Target mode disables dynamic_cast and typeid expressions." },
    { compiler::diag::DiagnosticId::OverrideError, "Virtual method override does not match a base method." },
    { compiler::diag::DiagnosticId::AbstractClassInstantiation,
        "Compiler cannot construct an abstract class with pure virtual methods." },
    { compiler::diag::DiagnosticId::ModuleNotFound, "Compiler cannot locate the imported C++ module file." },
    { compiler::diag::DiagnosticId::ModulePrivateAccess,
        "Caller cannot access an unexported symbol from an imported module." },
    { compiler::diag::DiagnosticId::InvalidCoroutine, "Coroutine return type lacks a valid promise_type member." },
    { compiler::diag::DiagnosticId::AccessViolation, "Member access breaks class access control." },
    { compiler::diag::DiagnosticId::AmbiguousMember, "Member or base class lookup is ambiguous." },
    { compiler::diag::DiagnosticId::VerifierFailure, "Internal verifier detected an invalid invariant." },
    { compiler::diag::DiagnosticId::NarrowingConversion, "Braced initialiser causes a narrowing conversion." },
    { compiler::diag::DiagnosticId::IncompleteType, "Declaration or expression uses an incomplete type." },
    { compiler::diag::DiagnosticId::InvalidCast, "Cast operator cannot convert between the specified types." },
    { compiler::diag::DiagnosticId::NonConstLValueBind, "Non-const lvalue reference cannot bind to this operand." },
    { compiler::diag::DiagnosticId::ConstEvalFailure, "Constant expression evaluation failed." },
    { compiler::diag::DiagnosticId::DeductionFailure, "Template argument deduction failed for this call." },
    { compiler::diag::DiagnosticId::OdrRedefinition, "Symbol has conflicting definitions in this translation unit." },
    { compiler::diag::DiagnosticId::PackArityMismatch, "Parameter pack expansion has mismatched pack lengths." },
} };

} // namespace

std::string_view DiagnosticsEngine::templateFor(DiagnosticId id)
{
    for (const std::pair<DiagnosticId, std::string_view>& entry : kDiagnosticTemplates) {
        if (entry.first == id) {
            return entry.second;
        }
    }
    return "Unknown diagnostic condition.";
}

} // namespace compiler::diag
