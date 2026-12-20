/**
 * @file SourceManager.hpp
 * @brief Source buffer storage and line-column location resolution.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace compiler {

/**
 * @brief Immutable source position inside a registered source file.
 * @satisfies REQ-ARCH-SRC-01
 */
struct SourceLocation {
    uint32_t fileId { 0 }; ///< One-based source file identifier.
    uint32_t offset { 0 }; ///< Zero-based byte offset in the source buffer.
    uint32_t line { 1 }; ///< One-based line number.
    uint32_t column { 1 }; ///< One-based column number.

    /**
     * @brief Check if this location refers to a valid source file.
     * @return True when fileId is non-zero.
     * @satisfies REQ-ARCH-SRC-01
     */
    bool isValid() const;
};

/**
 * @brief In-memory source file record with precomputed line offsets.
 * @satisfies REQ-ARCH-SRC-01
 */
struct SourceFile {
    uint32_t id; ///< One-based file identifier.
    std::string path; ///< Logical file path for diagnostics.
    std::string content; ///< Raw UTF-8 source buffer.
    std::vector<uint32_t> lineOffsets; ///< Byte offsets where each line starts.
};

/**
 * @brief Registry of source files and offset-to-line lookup.
 * @satisfies REQ-ARCH-SRC-01
 */
class SourceManager {
public:
    /**
     * @brief Register a source buffer and compute its line table.
     * @param path Logical file path.
     * @param content Full source text.
     * @return Assigned one-based file identifier.
     * @satisfies REQ-ARCH-SRC-01
     */
    uint32_t addFile(std::string path, std::string content);

    /**
     * @brief Return a registered source file by identifier.
     * @param fileId One-based file identifier.
     * @return Pointer to the SourceFile, or nullptr if invalid.
     * @satisfies REQ-ARCH-SRC-01
     */
    const SourceFile* getFile(uint32_t fileId) const;

    /**
     * @brief Resolve a byte offset into a line and column SourceLocation.
     * @param fileId One-based file identifier.
     * @param offset Zero-based byte offset in the file.
     * @return Resolved SourceLocation, or an invalid location if out of range.
     * @satisfies REQ-ARCH-SRC-01
     */
    SourceLocation resolveLocation(uint32_t fileId, uint32_t offset) const;

    /**
     * @brief Return the count of registered source files.
     * @return Number of files in the manager.
     * @satisfies REQ-ARCH-SRC-01
     */
    size_t fileCount() const;

private:
    std::vector<SourceFile> files_; ///< Stored source files indexed by id - 1.
};

} // namespace compiler
