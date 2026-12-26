/**
 * @file SourceManager.cpp
 * @brief Source buffer storage and byte-offset-to-line lookup.
 */
#include "compiler/diag/SourceManager.hpp"

#include <algorithm>
#include <limits>

namespace compiler::diag {

bool SourceLocation::isValid() const
{
    return fileId != 0;
}

uint32_t SourceManager::addFile(std::string path, std::string content)
{
    const uint32_t id = static_cast<uint32_t>(files_.size()) + 1;
    std::vector<uint32_t> lineOffsets;
    lineOffsets.push_back(0);

    for (size_t idx = 0; idx < content.size(); ++idx) {
        if (content[idx] == '\n') {
            lineOffsets.push_back(static_cast<uint32_t>(idx + 1));
        }
    }

    files_.push_back(SourceFile { id, std::move(path), std::move(content), std::move(lineOffsets), {} });
    return id;
}

uint32_t SourceManager::getOrAddVirtualFile(std::string path)
{
    for (const SourceFile& file : files_) {
        if (file.path == path) {
            return file.id;
        }
    }
    const uint32_t id = static_cast<uint32_t>(files_.size()) + 1;
    files_.push_back(SourceFile { id, std::move(path), {}, { 0 }, {} });
    return id;
}

void SourceManager::setLineMap(uint32_t fileId, std::vector<LineMapEntry> entries)
{
    if ((fileId == 0) || (fileId > files_.size())) {
        return;
    }
    for (LineMapEntry& entry : entries) {
        if (entry.physicalLine == 0) {
            entry.physicalLine = 1;
        }
        if (entry.originLine == 0) {
            entry.originLine = 1;
        }
    }
    std::stable_sort(entries.begin(), entries.end(),
        [](const LineMapEntry& lhs, const LineMapEntry& rhs) { return lhs.physicalLine < rhs.physicalLine; });

    // Coalesce duplicate physical lines so the last recorded origin wins.
    std::vector<LineMapEntry> normalized;
    normalized.reserve(entries.size());
    for (const LineMapEntry& entry : entries) {
        if (!normalized.empty() && (normalized.back().physicalLine == entry.physicalLine)) {
            normalized.back() = entry;
        } else {
            normalized.push_back(entry);
        }
    }
    files_[fileId - 1].lineMap = std::move(normalized);
}

std::string_view SourceManager::filePath(uint32_t fileId) const
{
    const SourceFile* file = getFile(fileId);
    if (file == nullptr) {
        return {};
    }
    return std::string_view(file->path.data(), file->path.size());
}

const SourceFile* SourceManager::getFile(uint32_t fileId) const
{
    if ((fileId == 0) || (fileId > files_.size())) {
        return nullptr;
    }
    return &files_[fileId - 1];
}

SourceLocation SourceManager::resolveLocation(uint32_t fileId, uint32_t offset) const
{
    const SourceFile* file = getFile(fileId);
    if (file == nullptr) {
        return SourceLocation {};
    }

    const uint32_t clamped = std::min<uint32_t>(offset, static_cast<uint32_t>(file->content.size()));
    const std::vector<uint32_t>::const_iterator it
        = std::upper_bound(file->lineOffsets.begin(), file->lineOffsets.end(), clamped);
    const size_t lineIdx     = static_cast<size_t>((it - file->lineOffsets.begin()) - 1);
    const uint32_t lineStart = file->lineOffsets[lineIdx];
    const uint32_t physLine  = static_cast<uint32_t>(lineIdx + 1);
    const uint32_t colDelta  = clamped - lineStart;
    const uint32_t maxU32    = std::numeric_limits<uint32_t>::max();
    const uint32_t column    = (colDelta < maxU32) ? (colDelta + 1u) : maxU32;

    // [ISO/IEC 14882:2024 §15.5] Remap physical buffer lines to origin file and logical line.
    if (!file->lineMap.empty()) {
        const std::vector<LineMapEntry>::const_iterator mapIt
            = std::upper_bound(file->lineMap.begin(), file->lineMap.end(), physLine,
                [](uint32_t targetLine, const LineMapEntry& entry) { return targetLine < entry.physicalLine; });
        if (mapIt != file->lineMap.begin()) {
            const LineMapEntry& entry = *(mapIt - 1);
            const uint32_t delta      = physLine - entry.physicalLine;
            const uint32_t mappedLine = (entry.originLine <= (maxU32 - delta)) ? (entry.originLine + delta) : maxU32;
            return SourceLocation { entry.originFileId, clamped, mappedLine, column };
        }
    }

    return SourceLocation { fileId, clamped, physLine, column };
}

size_t SourceManager::fileCount() const
{
    return files_.size();
}

} // namespace compiler::diag
