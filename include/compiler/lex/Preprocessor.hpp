/**
 * @file Preprocessor.hpp
 * @brief C++23 translation phase 4 preprocessor for includes, guards, and macros.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace compiler {

/**
 * @brief Origin mapping record emitted for a preprocessed output line.
 * @satisfies REQ-CPP23-15-03
 */
struct PreprocessedLineMapEntry {
    uint32_t physicalLine { 1 }; ///< One-based physical line in the preprocessed output.
    std::string originPath; ///< Logical origin file path.
    uint32_t originLine { 1 }; ///< One-based logical line in the origin file.
};

/**
 * @brief Expands include directives, conditional blocks, and object-like macros.
 * @satisfies REQ-CPP23-15-01
 * @satisfies REQ-CPP23-15-02
 * @satisfies REQ-CPP23-15-03
 */
class Preprocessor {
public:
    /**
     * @brief Construct a preprocessor with default freestanding or hosted macros.
     * @param diagnostics Diagnostic sink for missing includes and directive errors.
     * @param isFreestanding True when targeting freestanding kernel mode.
     * @param sourceManager Optional source manager for diagnostic origin FileID lookup.
     * @satisfies REQ-CPP23-15-01
     * @satisfies REQ-CPP23-15-02
     * @satisfies REQ-CPP23-15-03
     */
    Preprocessor(DiagnosticsEngine& diagnostics, bool isFreestanding, SourceManager* sourceManager = nullptr);

    /**
     * @brief Add a user include directory searched for -I paths.
     * @param path Directory path on disk.
     * @satisfies REQ-CPP23-15-01
     */
    void addIncludeDir(std::string path);

    /**
     * @brief Add a system include directory searched for angle-bracket headers.
     * @param path System header directory path on disk.
     * @satisfies REQ-CPP23-15-01
     */
    void addSystemIncludeDir(std::string path);

    /**
     * @brief Define or override an object-like preprocessor macro.
     * @param name Macro identifier.
     * @param value Replacement text.
     * @satisfies REQ-CPP23-15-01
     */
    void defineMacro(std::string name, std::string value = "1");

    /**
     * @brief Remove a macro definition if present.
     * @param name Macro identifier.
     * @satisfies REQ-CPP23-15-02
     */
    void undefineMacro(std::string_view name);

    /**
     * @brief Preprocess a source buffer and return normalized C++23 text.
     * @param inputPath Logical or filesystem path of the root input file.
     * @param source Raw UTF-8 source buffer.
     * @return Preprocessed translation unit source text.
     * @satisfies REQ-CPP23-15-01
     */
    std::string preprocess(std::string_view inputPath, std::string_view source);

    /**
     * @brief Return the recorded origin line-map entries for the last preprocess call.
     * @return Constant reference to the ordered line-map entries.
     * @satisfies REQ-CPP23-15-03
     */
    const std::vector<PreprocessedLineMapEntry>& lineMap() const;

    /**
     * @brief Populate a SourceManager file with the recorded origin line map.
     * @param sourceManager Target source manager receiving virtual files and map entries.
     * @param fileId One-based identifier of the preprocessed buffer file.
     * @param physicalLineOffset Line shift added to each physical line number.
     * @satisfies REQ-CPP23-15-03
     */
    void populateLineMap(SourceManager& sourceManager, uint32_t fileId, uint32_t physicalLineOffset = 0u) const;

private:
    /**
     * @brief Stored definition for an object-like or function-like preprocessor macro.
     * @satisfies REQ-CPP23-15-01
     */
    struct MacroDef {
        bool isFunctionLike { false }; ///< True when macro expects an argument list.
        std::vector<std::string> params; ///< Ordered named parameter list.
        bool isVariadic { false }; ///< True when parameter list ends with ellipsis.
        std::string body; ///< Unexpanded macro replacement list.
    };

    /**
     * @brief Active state frame for conditional directive nesting.
     * @satisfies REQ-CPP23-15-01
     */
    struct CondFrame {
        bool parentActive; ///< True when all enclosing conditional blocks are active.
        bool branchTaken; ///< True when one branch in this group was taken.
        bool currentlyActive; ///< True when lines in the current branch emit.
    };

    /**
     * @brief Recursively preprocess one file buffer into outText.
     * @param filePath Path of the file being processed.
     * @param text Raw source contents.
     * @param outText Output buffer receiving expanded source.
     * @param depth Current include nesting depth.
     * @satisfies REQ-CPP23-15-01
     * @satisfies REQ-CPP23-15-02
     */
    void processBuffer(std::string_view filePath, std::string_view text, std::string& outText, int depth);

    /**
     * @brief Check if a macro name or built-in preprocessor operator is defined.
     * @param name Macro or operator identifier.
     * @return True if defined.
     * @satisfies REQ-CPP23-15-01
     * @satisfies REQ-CPP23-15-02
     */
    bool isMacroDefined(std::string_view name) const;

    /**
     * @brief Locate a candidate header file path on disk without reading content.
     * @param currentFile Path of the including file.
     * @param headerName Requested header name inside quotes or angle brackets.
     * @param isSystem True for angle-bracket includes.
     * @param outPath Resolved filesystem path when found.
     * @param outResolved Canonical path string for pragma once tracking.
     * @param isIncludeNext True to search only directories after the current file.
     * @return True if the header exists on disk.
     * @satisfies REQ-CPP23-15-01
     */
    bool findIncludePath(
        std::string_view currentFile,
        std::string_view headerName,
        bool isSystem,
        std::filesystem::path& outPath,
        std::string& outResolved,
        bool isIncludeNext = false) const;

    /**
     * @brief Check if a header file exists for __has_include or __has_include_next.
     * @param currentFile Path of the including file.
     * @param headerName Requested header name inside quotes or angle brackets.
     * @param isSystem True for angle-bracket includes.
     * @param isIncludeNext True to search only directories after the current file.
     * @return True if the header exists on disk.
     * @satisfies REQ-CPP23-15-01
     * @satisfies REQ-CPP23-15-02
     */
    bool hasInclude(
        std::string_view currentFile,
        std::string_view headerName,
        bool isSystem,
        bool isIncludeNext = false) const;

    /**
     * @brief Locate and read an included header file on disk.
     * @param currentFile Path of the including file.
     * @param headerName Requested header name inside quotes or angle brackets.
     * @param isSystem True for angle-bracket includes.
     * @param outResolved Canonical path of the resolved header.
     * @param outContent Loaded file contents.
     * @param isIncludeNext True to search only directories after the current file.
     * @return True when the header was found and read.
     * @satisfies REQ-CPP23-15-01
     */
    bool resolveInclude(
        std::string_view currentFile,
        std::string_view headerName,
        bool isSystem,
        std::string& outResolved,
        std::string& outContent,
        bool isIncludeNext = false) const;

    /**
     * @brief Evaluate a C++23 __has_cpp_attribute query.
     * @param attrName Attribute token name inside parentheses.
     * @return Standard C++23 attribute date value or 0 when unknown.
     * @satisfies REQ-CPP23-15-01
     * @satisfies REQ-CPP23-15-02
     */
    static int64_t evalCppAttribute(std::string_view attrName);

    /**
     * @brief Evaluate a compiler __has_builtin feature query.
     * @param builtinName Intrinsic identifier inside parentheses.
     * @return One when supported, zero otherwise.
     * @satisfies REQ-CPP23-15-01
     * @satisfies REQ-CPP23-15-02
     */
    static int64_t evalBuiltinProbe(std::string_view builtinName);

    /**
     * @brief Evaluate a C++23 preprocessor constant expression.
     * @param expr Condition expression after conditional directive.
     * @param currentFile Path of the file containing the directive.
     * @return True when condition evaluates non-zero.
     * @satisfies REQ-CPP23-15-01
     * @satisfies REQ-CPP23-15-02
     */
    bool evaluateCondition(std::string_view expr, std::string_view currentFile = "") const;

    /**
     * @brief Expand defined macros in one non-directive source line.
     * @param line Input source line.
     * @return Line with macros expanded outside comments and literals.
     * @satisfies REQ-CPP23-15-01
     */
    std::string expandMacros(std::string_view line) const;

    /**
     * @brief Recursively expand macros while guarding active macro invocations.
     * @param text Source text fragment to expand.
     * @param active Active macro names prevented from recursive expansion.
     * @param depth Current macro rescanning depth.
     * @return Expanded text fragment.
     * @satisfies REQ-CPP23-15-01
     */
    std::string expandMacrosImpl(
        std::string_view text,
        std::unordered_set<std::string>& active,
        int depth) const;

    /**
     * @brief Record an origin transition for the current output line when non-contiguous.
     * @param originFile Origin logical file path.
     * @param originLine One-based origin logical line number.
     * @satisfies REQ-CPP23-15-03
     */
    void recordOrigin(std::string_view originFile, uint32_t originLine);

    /**
     * @brief Append text to outText and advance the tracked output line counter.
     * @param outText Destination preprocessed buffer.
     * @param chunk Text fragment to append.
     * @satisfies REQ-CPP23-15-03
     */
    void appendOutput(std::string& outText, std::string_view chunk);

    std::vector<std::string> includeDirs_; ///< User -I search paths.
    std::vector<std::string> systemIncludeDirs_; ///< System -isystem search paths.
    std::unordered_map<std::string, MacroDef> macros_; ///< Active object-like and function-like macros.
    std::unordered_set<std::string> pragmaOnceFiles_; ///< Canonical paths guarded by pragma once.
    DiagnosticsEngine& diagnostics_; ///< Diagnostic output engine.
    SourceManager* sourceManager_ { nullptr }; ///< Optional source manager for FileID resolution.
    std::vector<PreprocessedLineMapEntry> lineMap_; ///< Recorded origin transitions for the output buffer.
    uint32_t outLine_ { 1 }; ///< Current one-based physical line in the output buffer.
    bool hasLastMap_ { false }; ///< True once at least one line-map entry was emitted.
    uint32_t lastMappedPhysLine_ { 1 }; ///< Physical line of the previous line-map entry.
    uint32_t lastMappedOrigLine_ { 1 }; ///< Origin line of the previous line-map entry.
    std::string lastMappedFile_; ///< Origin file path of the previous line-map entry.
    mutable uint64_t counter_ { 0 }; ///< Monotonic counter for __COUNTER__ expansion.
    std::string logicalFile_; ///< Active logical file name for __FILE__ expansion.
    int64_t lineDelta_ { 0 }; ///< Logical line offset from line directives.
    size_t currentPhysicalLine_ { 1 }; ///< Active one-based physical line number.
};

} // namespace compiler
