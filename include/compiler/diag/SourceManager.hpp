/**
 * @file SourceManager.hpp
 * @brief Source buffer storage and line-column location resolution.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace compiler::diag {

/**
 * @brief Immutable source position inside a registered source file.
 * @satisfies REQ-ARCH-SRC-01-L01
 */
struct SourceLocation {
    uint32_t fileId { 0 }; ///< One-based source file identifier.
    uint32_t offset { 0 }; ///< Zero-based byte offset in the source buffer.
    uint32_t line { 1 }; ///< One-based line number.
    uint32_t column { 1 }; ///< One-based column number.

    /**
     * @brief Check if this location refers to a valid source file.
     * @return True when fileId is non-zero.
     * @satisfies REQ-ARCH-SRC-01-L01
     */
    bool isValid() const;
};

/**
 * @brief Maps a physical preprocessed line span to an origin file and line.
 * @satisfies REQ-CPP23-15-03-L01
 */
struct LineMapEntry {
    uint32_t physicalLine { 1 }; ///< One-based physical line in the preprocessed buffer.
    uint32_t originFileId { 1 }; ///< One-based file identifier of the origin file.
    uint32_t originLine { 1 }; ///< One-based logical line number in the origin file.
};

/**
 * @brief In-memory source file record with precomputed line offsets.
 * @satisfies REQ-ARCH-SRC-01-L01
 */
struct SourceFile {
    uint32_t id; ///< One-based file identifier.
    std::string path; ///< Logical file path for diagnostics.
    std::string content; ///< Raw UTF-8 source buffer.
    std::vector<uint32_t> lineOffsets; ///< Byte offsets where each line starts.
    std::vector<LineMapEntry> lineMap {}; ///< Sorted origin line map for preprocessed buffers.
};

/**
 * @brief Registry of source files and offset-to-line lookup.
 * @satisfies REQ-ARCH-SRC-01-L01
 * @satisfies REQ-CPP23-15-03-L01
 */
class SourceManager {
public:
    /**
     * @brief Register a source buffer and compute its line table.
     * @param path Logical file path.
     * @param content Full source text.
     * @return Assigned one-based file identifier.
     * @satisfies REQ-ARCH-SRC-01-L01
     */
    uint32_t addFile(std::string path, std::string content);

    /**
     * @brief Return an existing file identifier for path or register a virtual file.
     * @param path Logical file path.
     * @return Existing or newly assigned one-based file identifier.
     * @satisfies REQ-CPP23-15-03-L01
     */
    uint32_t getOrAddVirtualFile(std::string path);

    /**
     * @brief Attach a normalised origin line map to a registered source file.
     * @param fileId One-based file identifier.
     * @param entries Origin line-map entries to normalise and store.
     * @satisfies REQ-CPP23-15-03-L01
     */
    void setLineMap(uint32_t fileId, std::vector<LineMapEntry> entries);

    /**
     * @brief Return the logical path of a registered source file.
     * @param fileId One-based file identifier.
     * @return Stored file path view, or an empty view when invalid.
     * @satisfies REQ-CPP23-15-03-L01
     */
    std::string_view filePath(uint32_t fileId) const;

    /**
     * @brief Return a registered source file by identifier.
     * @param fileId One-based file identifier.
     * @return Pointer to the SourceFile, or nullptr for an invalid ID.
     * @satisfies REQ-ARCH-SRC-01-L01
     */
    const SourceFile* getFile(uint32_t fileId) const;

    /**
     * @brief Resolve a byte offset into a line and column SourceLocation.
     * @param fileId One-based file identifier.
     * @param offset Zero-based byte offset in the file.
     * @return Resolved SourceLocation, or an invalid location outside buffer bounds.
     * @satisfies REQ-ARCH-SRC-01-L01
     */
    SourceLocation resolveLocation(uint32_t fileId, uint32_t offset) const;

    /**
     * @brief Return the count of registered source files.
     * @return Number of files in the manager.
     * @satisfies REQ-ARCH-SRC-01-L02
     */
    size_t fileCount() const;

private:
    std::vector<SourceFile> files_; ///< Stored source files indexed by id - 1.
};

} // namespace compiler::diag
