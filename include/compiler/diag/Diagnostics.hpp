/**
 * @file Diagnostics.hpp
 * @brief ASD-STE100 diagnostic catalogue and emission engine.
 */
#pragma once

#include "compiler/diag/SourceManager.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace compiler::diag {

/**
 * @brief Stable identifier for each compiler diagnostic message.
 * @satisfies REQ-ARCH-DIAG-01-L01
 */
enum class DiagnosticId {
    None, ///< No diagnostic.
    UnexpectedCharacter, ///< Unexpected character in input source.
    UnterminatedBlockComment, ///< Unterminated block comment in input source.
    ExpectedToken, ///< Expected syntactic token missing.
    ExpectedExpression, ///< Expected expression missing.
    ExpectedType, ///< Expected type specifier missing.
    UndeclaredIdentifier, ///< Reference to an undeclared identifier.
    DuplicateDeclaration, ///< Duplicate symbol or variable declaration.
    ArgumentCountMismatch, ///< Function call argument count mismatch.
    TypeMismatch, ///< Incompatible operand or return type.
    MissingReturnStatement, ///< Non-void function misses a return path.
    InvalidRedZoneAccess, ///< Disallowed negative RSP access in kernel mode.
    InvalidKernelRelocation, ///< Disallowed relocation kind in kernel mode.
    IncludeNotFound, ///< Preprocessor cannot locate included header file.
    PreprocessorError, ///< Preprocessor stopped on an error directive.
    PreprocessorWarning, ///< Preprocessor reached a warning directive.
    StaticAssertFailed, ///< Constant assertion condition evaluated to false.
    InvalidInlineAsm, ///< Invalid inline assembly template or constraint.
    ConstraintNotSatisfied, ///< Template argument does not satisfy a concept constraint.
    AmbiguousOverload, ///< Overload call matches more than one candidate equally.
    DeletedFunctionCall, ///< Program calls a deleted function.
    ConstEvalRequired, ///< Immediate consteval call requires constant arguments.
    ExceptionsDisabled, ///< Target configuration disables exceptions.
    RttiDisabled, ///< Target configuration disables runtime type information.
    OverrideError, ///< Method override does not match a base virtual method.
    AbstractClassInstantiation, ///< You cannot construct an abstract class with pure virtual methods.
    ModuleNotFound, ///< Imported C++23 module interface file cannot be found.
    ModulePrivateAccess, ///< External code accesses a non-exported module declaration.
    InvalidCoroutine, ///< Coroutine function lacks valid promise_type contract.
    AccessViolation, ///< Member access breaks class access control.
    AmbiguousMember, ///< Member or base class lookup is ambiguous.
    VerifierFailure, ///< Internal IR or binary verifier failure.
    NarrowingConversion, ///< Braced initialiser causes a narrowing conversion.
    IncompleteType, ///< Declaration or expression uses an incomplete type.
    InvalidCast, ///< Cast operator cannot convert between the specified types.
    NonConstLValueBind, ///< Non-const lvalue reference cannot bind to this operand.
    ConstEvalFailure, ///< Constant expression evaluation failed.
    DeductionFailure, ///< Template argument deduction failed for this call.
    OdrRedefinition, ///< Symbol has conflicting definitions in this translation unit.
    PackArityMismatch ///< Parameter pack expansion has mismatched pack lengths.
};

/**
 * @brief Severity level of an emitted diagnostic.
 * @satisfies REQ-ARCH-DIAG-01-L01
 */
enum class DiagnosticSeverity {
    Note, ///< Informational note.
    Warning, ///< Non-fatal warning.
    Error ///< Fatal compilation error.
};

/**
 * @brief Recorded compiler diagnostic with source position and message text.
 * @satisfies REQ-ARCH-DIAG-01-L01
 */
struct Diagnostic {
    DiagnosticId id; ///< Diagnostic identifier.
    DiagnosticSeverity severity; ///< Diagnostic severity.
    SourceLocation location; ///< Origin source location.
    std::string message; ///< Formatted ASD-STE100 diagnostic text.
    std::string filePath {}; ///< Resolved origin file path when available.
};

/**
 * @brief Documented ISO/IEC 14882:2024 Annex B translation limits.
 * @satisfies REQ-CPP23-4.1-01-L01
 */
struct TranslationLimits {
    static constexpr uint32_t kMaxIncludeDepth               = 64u; ///< Maximum nested include file depth.
    static constexpr uint32_t kMaxMacroExpansionDepth        = 64u; ///< Maximum nested macro expansion depth.
    static constexpr uint32_t kMaxParserNestingDepth         = 256u; ///< Maximum nested block and expression depth.
    static constexpr uint32_t kMaxTemplateInstantiationDepth = 64u; ///< Maximum recursive template instantiation depth.
    static constexpr uint32_t kMaxConstEvalDepth             = 256u; ///< Maximum constexpr call stack depth.
    static constexpr uint64_t kMaxConstEvalSteps             = 100000u; ///< Maximum constexpr evaluation steps.
};

/**
 * @brief Collects and formats compiler diagnostics.
 * @satisfies REQ-ARCH-DIAG-01-L01
 */
class DiagnosticsEngine {
public:
    /**
     * @brief Bind a SourceManager to resolve origin file paths for diagnostics.
     * @param sourceManager Optional source manager pointer, or nullptr to detach.
     * @satisfies REQ-CPP23-15-03-L05
     */
    void setSourceManager(const SourceManager* sourceManager);

    /**
     * @brief Record a diagnostic message with the given severity.
     * @param id Stable diagnostic identifier.
     * @param severity Diagnostic severity level.
     * @param loc Source location of the event.
     * @param detail Optional symbol or token detail.
     * @satisfies REQ-ARCH-DIAG-01-L01
     */
    void emit(DiagnosticId id, DiagnosticSeverity severity, SourceLocation loc, std::string_view detail = "");

    /**
     * @brief Record an error diagnostic and increment the error counter.
     * @param id Stable diagnostic identifier.
     * @param loc Source location of the error.
     * @param detail Optional symbol or token detail.
     * @satisfies REQ-ARCH-DIAG-01-L01
     */
    void emitError(DiagnosticId id, SourceLocation loc, std::string_view detail = "");

    /**
     * @brief Return the total count of emitted error diagnostics.
     * @return Number of recorded errors.
     * @satisfies REQ-ARCH-DIAG-01-L01
     */
    uint32_t errorCount() const;

    /**
     * @brief Promote warning diagnostics to fatal errors when enabled.
     * @param enable True to treat warnings as errors.
     * @satisfies REQ-CPP23-4.1-01-L01
     */
    void setWarningsAsErrors(bool enable);

    /**
     * @brief Return active warnings-as-errors state.
     * @return True when warnings promote to errors.
     * @satisfies REQ-CPP23-4.1-01-L01
     */
    bool warningsAsErrors() const;

    /**
     * @brief Check if at least one error was recorded.
     * @return True when errorCount() is non-zero.
     * @satisfies REQ-ARCH-DIAG-01-L02
     */
    bool hasErrors() const;

    /**
     * @brief Save current diagnostic list size for rollback during speculative checks.
     * @return Saved diagnostic vector size.
     * @satisfies REQ-ARCH-DIAG-01-L02
     */
    size_t snapshot() const;

    /**
     * @brief Truncate recorded diagnostics back to a saved count.
     * @param count Saved size from snapshot().
     * @satisfies REQ-ARCH-DIAG-01-L02
     */
    void restore(size_t count);

    /**
     * @brief Return all recorded diagnostics in emission order.
     * @return Constant reference to the diagnostic list.
     * @satisfies REQ-ARCH-DIAG-01-L02
     */
    const std::vector<Diagnostic>& diagnostics() const;

    /**
     * @brief Return the ASD-STE100 message template for a diagnostic identifier.
     * @param id Diagnostic identifier.
     * @return Static ASD-STE100 compliant template string.
     * @satisfies REQ-ARCH-DIAG-01-L02
     */
    static std::string_view templateFor(DiagnosticId id);

private:
    std::vector<Diagnostic> diagnostics_; ///< Recorded diagnostics.
    const SourceManager* sourceManager_ { nullptr }; ///< Optional source manager for file path lookup.
    uint32_t errorCount_ { 0 }; ///< Total error count.
    bool warningsAsErrors_ { false }; ///< True when warnings promote to errors.
};

} // namespace compiler::diag
