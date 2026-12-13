/**
 * @file ELF64Writer.cpp
 * @brief Stub implementation for TDD red phase.
 */
#include "compiler/x64/ELF64Writer.hpp"

namespace compiler {

std::vector<uint8_t> ELF64Writer::writeObject(const EncodedModule&) { return { }; }
std::vector<uint8_t> ELF64Writer::writeExecutable(const EncodedModule&, std::string_view) { return { }; }
bool ELF64Writer::writeToFile(std::string_view, const std::vector<uint8_t>&, bool) { return false; }
bool ELFValidator::validate(const std::vector<uint8_t>&, ELFOutputKind, DiagnosticsEngine&) { return false; }

} // namespace compiler
