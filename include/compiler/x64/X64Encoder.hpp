/**
 * @file X64Encoder.hpp
 * @brief Native x86-64 instruction encoder emitting raw machine bytes and relocations.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/x64/X64Machine.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace compiler {

/**
 * @brief Recorded ELF64 relocation entry inside the encoded .text section.
 */
struct X64Relocation {
    uint64_t offsetInText { 0 }; ///< Byte offset in .text where relocation applies.
    std::string symbolName; ///< Target ELF symbol name.
    RelocationKind kind { RelocationKind::PLT32 }; ///< Relocation kind.
    int64_t addend { -4 }; ///< Signed relocation addend.
};

/**
 * @brief Encoded machine code slice for one function in .text.
 */
struct EncodedFunction {
    std::string symbolName; ///< Function ELF symbol name.
    uint64_t textOffset { 0 }; ///< Byte offset in .text section.
    uint64_t byteSize { 0 }; ///< Function machine code size in bytes.
    bool hasBody { false }; ///< True if function is defined in .text.
};

/**
 * @brief Encoded global data slice placed in .rodata, .data, or .bss.
 */
struct EncodedGlobal {
    std::string symbolName; ///< Global ELF symbol name.
    X64Section section { X64Section::Rodata }; ///< ELF section containing this symbol.
    uint64_t sectionOffset { 0 }; ///< Byte offset within the section.
    uint64_t byteSize { 0 }; ///< Storage size in bytes.
    uint64_t alignBytes { 1 }; ///< Section alignment in bytes.
};

/**
 * @brief Recorded ELF64 relocation entry inside the encoded .rodata section.
 */
struct X64DataRelocEntry {
    uint64_t offsetInRodata { 0 }; ///< Byte offset in .rodata where relocation applies.
    std::string symbolName; ///< Target ELF symbol name.
    int64_t addend { 0 }; ///< Signed relocation addend.
};

/**
 * @brief Complete encoded sections, symbol offsets, and relocations.
 */
struct EncodedModule {
    std::vector<EncodedFunction> functions; ///< Function symbol descriptors.
    std::vector<uint8_t> textBytes; ///< Raw x86-64 machine code bytes.
    std::vector<X64Relocation> relocations; ///< Unresolved or data relocations.
    std::unordered_map<std::string, uint64_t> symbolOffsets; ///< Defined symbol offsets in .text.
    std::vector<EncodedGlobal> globals; ///< Global object and literal descriptors.
    std::vector<uint8_t> rodataBytes; ///< Raw read-only data bytes (.rodata).
    std::vector<uint8_t> dataBytes; ///< Raw mutable initialized bytes (.data).
    uint64_t bssSizeBytes { 0 }; ///< Total zero-initialized .bss byte size.
    std::vector<X64DataRelocEntry> rodataRelocations; ///< 64-bit relocations inside .rodata.
};

/**
 * @brief Encodes verified X64Module instructions directly into x86-64 machine code.
 */
class X64Encoder {
public:
    /**
     * @brief Encode an X64Module into raw x86-64 bytes and fixups.
     * @param mir Verified x86-64 Machine IR module.
     * @param diag Diagnostic engine for encoding errors.
     * @return EncodedModule containing .text bytes and relocations.
     */
    static EncodedModule encode(const X64Module& mir, DiagnosticsEngine& diag);
};

} // namespace compiler
