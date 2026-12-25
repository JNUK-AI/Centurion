/**
 * @file ELF64Writer.hpp
 * @brief ELF64 relocatable object and static executable emitter and validator.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/x64/X64Encoder.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

namespace compiler::x64 {

/**
 * @brief Output binary artefact kind produced by ELF64Writer.
 * @satisfies REQ-ELF-1.2-01-L01
 */
enum class ELFOutputKind {
    RelocatableObject, ///< ET_REL relocatable ELF64 object file (.o).
    StaticExecutable, ///< ET_EXEC static Linux/victorios ELF64 executable.
    SharedLibrary ///< ET_DYN shared ELF64 library (.so).
};

/**
 * @brief Serialises EncodedModule bytes into ELF64 objects and executables.
 * @satisfies REQ-ELF-1.2-01-L01
 */
class ELF64Writer {
public:
    /**
     * @brief Emit an ELF64 relocatable object file (ET_REL) from encoded machine code.
     * @param encoded Encoded .text bytes, symbols, and relocations.
     * @return Complete ELF64 ET_REL byte buffer.
     * @satisfies REQ-ELF-1.2-01-L01
     */
    static std::vector<uint8_t> writeObject(const EncodedModule& encoded);

    /**
     * @brief Emit a standalone static ELF64 executable (ET_EXEC) calling entrySymbol.
     * @param encoded Encoded .text bytes, symbols, and relocations.
     * @param entrySymbol Entry function symbol called by _start (default "main").
     * @return Complete ELF64 ET_EXEC byte buffer, or empty vector without entry.
     * @satisfies REQ-ELF-1.2-01-L01
     */
    static std::vector<uint8_t> writeExecutable(const EncodedModule& encoded, std::string_view entrySymbol = "main");

    /**
     * @brief Write an ELF64 byte buffer to disk with optional executable mode bits.
     * @param path Output filesystem path.
     * @param bytes Serialised ELF64 bytes.
     * @param executable True to apply 0755 permissions on POSIX systems.
     * @return True if writing succeeded.
     * @satisfies REQ-ELF-1.2-01-L01
     */
    static bool writeToFile(std::string_view path, const std::vector<uint8_t>& bytes, bool executable);
};

/**
 * @brief Validates structural integrity of emitted ELF64 byte buffers.
 * @satisfies REQ-ELF-1.2-01-L01
 */
class ELFValidator {
public:
    /**
     * @brief Validate ELF64 header, machine type, section headers, and program headers.
     * @param elfBytes Raw ELF64 bytes.
     * @param expectedKind Expected ELF file type (ET_REL or ET_EXEC).
     * @param diag Diagnostic engine for validation failures.
     * @return True when the ELF64 binary satisfies structural specification rules.
     * @satisfies REQ-ELF-1.2-01-L01
     */
    static bool validate(
        const std::vector<uint8_t>& elfBytes, ELFOutputKind expectedKind, compiler::diag::DiagnosticsEngine& diag);
};

} // namespace compiler::x64
