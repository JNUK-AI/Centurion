/**
 * @file SourceManager.cpp
 * @brief Source buffer storage and byte-offset-to-line lookup.
 */
#include "compiler/diag/SourceManager.hpp"

#include <algorithm>

namespace compiler {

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

    files_.push_back(SourceFile { id, std::move(path), std::move(content), std::move(lineOffsets) });
    return id;
}

const SourceFile* SourceManager::getFile(uint32_t fileId) const
{
    if (fileId == 0 || fileId > files_.size()) {
        return nullptr;
    }
    return &files_[fileId - 1];
}

SourceLocation SourceManager::resolveLocation(uint32_t fileId, uint32_t offset) const
{
    const SourceFile* file = getFile(fileId);
    if (file == nullptr) {
        return SourceLocation { };
    }

    const uint32_t clamped = std::min<uint32_t>(offset, static_cast<uint32_t>(file->content.size()));
    const auto it = std::upper_bound(file->lineOffsets.begin(), file->lineOffsets.end(), clamped);
    const size_t lineIdx = static_cast<size_t>((it - file->lineOffsets.begin()) - 1);
    const uint32_t lineStart = file->lineOffsets[lineIdx];

    return SourceLocation {
        fileId,
        clamped,
        static_cast<uint32_t>(lineIdx + 1),
        (clamped - lineStart) + 1
    };
}

size_t SourceManager::fileCount() const
{
    return files_.size();
}

} // namespace compiler
