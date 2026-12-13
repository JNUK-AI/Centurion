/**
 * @file SourceManager.cpp
 * @brief Stub implementation for TDD red phase.
 */
#include "compiler/diag/SourceManager.hpp"

namespace compiler {

bool SourceLocation::isValid() const { return false; }
uint32_t SourceManager::addFile(std::string, std::string) { return 0; }
const SourceFile* SourceManager::getFile(uint32_t) const { return nullptr; }
SourceLocation SourceManager::resolveLocation(uint32_t, uint32_t) const { return SourceLocation { }; }
size_t SourceManager::fileCount() const { return 0; }

} // namespace compiler
