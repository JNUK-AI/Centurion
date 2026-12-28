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
 * @brief Computed W^X segment offsets and syscall metadata for a static executable.
 * @satisfies REQ-ELF-1.2-01-L01
 */
struct StaticExecLayout {
    uint64_t rodataOff { 0u }; ///< File offset and load-relative offset of .rodata.
    uint64_t roEnd { 0u }; ///< End of read-execute segment (headers, .text, .rodata).
    uint64_t rwOffset { 0u }; ///< File offset of read-write segment (0 when .data is empty).
    uint64_t rwVaddr { 0u }; ///< Page-aligned virtual address of read-write segment.
    uint64_t rwFilesz { 0u }; ///< File-backed byte size of read-write segment (.data size).
    uint64_t rwMemsz { 0u }; ///< Memory byte size of read-write segment (.data plus .bss).
    uint64_t bssOff { 0u }; ///< Load-relative offset of .bss relative to base vaddr 0x400000.
    uint64_t fileSize { 0u }; ///< Total output executable byte length.
    uint32_t rxFlags { 5u }; ///< Read-execute segment flags (PF_R | PF_X).
    uint32_t rwFlags { 6u }; ///< Read-write segment flags (PF_R | PF_W).
    int32_t exitSysno { 60 }; ///< Kernel exit syscall number (4 for VictoriOS, 60 for Linux).
    bool hasRwSegment { false }; ///< True when .data or .bss is non-empty.
};

/**
 * @brief Serialises EncodedModule bytes into ELF64 objects and executables.
 * @satisfies REQ-ELF-1.2-01-L01
 */
class ELF64Writer {
public:
    /**
     * @brief Compute strict W^X segment offsets, file bounds, and exit syscall metadata.
     * @param textSize Encoded .text section byte size including stubs.
     * @param rodataSize Encoded .rodata section byte size.
     * @param dataSize Encoded .data section byte size.
     * @param bssSize Encoded .bss section byte size.
     * @param victoriosTarget True to select VictoriOS Exit syscall 4 instead of Linux 60.
     * @return Computed StaticExecLayout preserving file bounds and 4096 B page disjointness.
     * @satisfies REQ-ELF-1.2-01-L01
     */
    static constexpr StaticExecLayout computeStaticExecLayout(
        uint64_t textSize, uint64_t rodataSize, uint64_t dataSize, uint64_t bssSize, bool victoriosTarget) noexcept
    {
        constexpr uint64_t kBaseVaddr = 0x400000ULL;
        constexpr uint64_t kTextOff   = 0xD0ULL;
        constexpr uint64_t kPageMask  = 0xFFFULL;
        StaticExecLayout out {};
        out.rodataOff    = (kTextOff + textSize + 7ULL) & ~7ULL;
        out.roEnd        = out.rodataOff + rodataSize;
        out.exitSysno    = victoriosTarget ? 4 : 60;
        out.hasRwSegment = (dataSize > 0ULL) || (bssSize > 0ULL);
        if (!out.hasRwSegment) {
            out.bssOff   = out.roEnd;
            out.fileSize = out.roEnd;
            return out;
        }
        const uint64_t rwRelOff = (out.roEnd + kPageMask) & ~kPageMask;
        out.rwVaddr             = kBaseVaddr + rwRelOff;
        out.rwFilesz            = dataSize;
        if (dataSize > 0ULL) {
            out.rwOffset = rwRelOff;
            out.bssOff   = (rwRelOff + dataSize + 7ULL) & ~7ULL;
            out.rwMemsz  = (out.bssOff - rwRelOff) + bssSize;
            out.fileSize = rwRelOff + dataSize;
        } else {
            // Keep p_offset == 0 <= fileSize for .bss-only binaries while preserving page alignment.
            out.rwOffset = 0ULL;
            out.bssOff   = rwRelOff;
            out.rwMemsz  = bssSize;
            out.fileSize = out.roEnd;
        }
        return out;
    }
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
     * @param victoriosTarget True to emit the VictoriOS Exit syscall instead of Linux exit.
     * @return Complete ELF64 ET_EXEC byte buffer, or empty vector without entry.
     * @satisfies REQ-ELF-1.2-01-L01
     */
    static std::vector<uint8_t> writeExecutable(
        const EncodedModule& encoded, std::string_view entrySymbol = "main", bool victoriosTarget = false);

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
