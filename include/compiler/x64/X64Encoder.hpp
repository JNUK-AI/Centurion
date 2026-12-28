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

namespace compiler::x64 {

/**
 * @brief Recorded ELF64 relocation entry inside the encoded .text section.
 * @satisfies REQ-SDM-2.2-01-L01
 */
struct X64Relocation {
    uint64_t offsetInText { 0 }; ///< Byte offset in .text where relocation applies.
    std::string symbolName; ///< Target ELF symbol name.
    RelocationKind kind { RelocationKind::PLT32 }; ///< Relocation kind.
    int64_t addend { -4 }; ///< Signed relocation addend.
};

/**
 * @brief Resolved call-site range and landing-pad offset for .gcc_except_table LSDA.
 * @satisfies REQ-SDM-2.2-01-L01
 */
struct EncodedCallSite {
    uint64_t csStart { 0 }; ///< Function-relative start offset of protected call.
    uint64_t csLength { 0 }; ///< Byte length of protected call instruction.
    uint64_t csLandingPad { 0 }; ///< Function-relative landing-pad offset.
    std::vector<X64CatchAction> actions; ///< Ordered catch and cleanup actions.
};

/**
 * @brief Encoded Language-Specific Data Area (LSDA) for one function.
 * @satisfies REQ-SDM-2.2-01-L01
 */
struct EncodedLSDA {
    std::vector<EncodedCallSite> callSites; ///< Protected call sites inside the function.
    std::vector<std::string> typeTable; ///< Ordered 1-based RTTI _ZTI symbols (empty = catch-all).
};

/**
 * @brief Encoded machine code slice for one function in .text.
 * @satisfies REQ-SDM-2.2-01-L01
 */
struct EncodedFunction {
    std::string symbolName; ///< Function ELF symbol name.
    uint64_t textOffset { 0 }; ///< Byte offset in .text section.
    uint64_t byteSize { 0 }; ///< Function machine code size in bytes.
    bool hasBody { false }; ///< True if function is defined in .text.
    bool isWeak { false }; ///< True when emitted with STB_WEAK linkage.
    bool isLocal { false }; ///< True when emitted with STB_LOCAL internal linkage.
    bool isHiddenVisibility { false }; ///< True when emitted with STV_HIDDEN visibility.
    EncodedLSDA lsda; ///< Optional LSDA call-site and type tables.
};

/**
 * @brief Encoded global data slice placed in .rodata, .data, or .bss.
 * @satisfies REQ-SDM-2.2-01-L01
 */
struct EncodedGlobal {
    std::string symbolName; ///< Global ELF symbol name.
    X64Section section { X64Section::Rodata }; ///< ELF section containing this symbol.
    uint64_t sectionOffset { 0 }; ///< Byte offset within the section.
    uint64_t byteSize { 0 }; ///< Storage size in bytes.
    uint64_t alignBytes { 1 }; ///< Section alignment in bytes.
    bool isWeak { false }; ///< True when emitted with STB_WEAK linkage.
    bool isLocal { false }; ///< True when emitted with STB_LOCAL internal linkage.
    bool isHiddenVisibility { false }; ///< True when emitted with STV_HIDDEN visibility.
};

/**
 * @brief Recorded ELF64 relocation entry inside the encoded .rodata section.
 * @satisfies REQ-SDM-2.2-01-L01
 */
struct X64DataRelocEntry {
    uint64_t offsetInRodata { 0 }; ///< Byte offset in .rodata where relocation applies.
    std::string symbolName; ///< Target ELF symbol name.
    int64_t addend { 0 }; ///< Signed relocation addend.
};

/**
 * @brief Encoded ELF64 COMDAT section group member with its own bytes and relocations.
 * @satisfies REQ-SDM-2.2-01-L01
 * @satisfies REQ-ELF-4.3-01-L06
 */
struct EncodedComdatSection {
    std::string groupSymbol; ///< Signature symbol name for SHT_GROUP.
    std::string sectionName; ///< ELF section name (such as `.text.sym` or `.rodata.sym`).
    X64Section section { X64Section::Text }; ///< Target section kind (Text or Rodata).
    bool isWeak { true }; ///< True to emit signature symbol with STB_WEAK.
    bool isComdat { true }; ///< True when wrapped in an ELF SHT_GROUP COMDAT group.
    bool isLocal { false }; ///< True when emitted with STB_LOCAL internal linkage.
    bool isHiddenVisibility { false }; ///< True when emitted with STV_HIDDEN visibility.
    uint64_t byteSize { 0 }; ///< Section payload size in bytes.
    uint64_t alignBytes { 16 }; ///< Section alignment in bytes.
    std::vector<uint8_t> bytes; ///< Raw machine code or read-only data bytes.
    std::vector<X64Relocation> textRelocations; ///< Relocations for Text COMDAT section.
    std::vector<X64DataRelocEntry> dataRelocations; ///< Relocations for Rodata COMDAT section.
    EncodedLSDA lsda; ///< Optional LSDA call-site and type tables for COMDAT function.
};

/**
 * @brief Complete encoded sections, symbol offsets, and relocations.
 * @satisfies REQ-SDM-2.2-01-L02
 * @satisfies REQ-ELF-4.3-01-L06
 */
struct EncodedModule {
    std::vector<EncodedFunction> functions; ///< Function symbol descriptors.
    std::vector<uint8_t> textBytes; ///< Raw x86-64 machine code bytes.
    std::vector<X64Relocation> relocations; ///< Unresolved or data relocations.
    std::unordered_map<std::string, uint64_t> symbolOffsets; ///< Defined symbol offsets in .text.
    std::vector<EncodedGlobal> globals; ///< Global object and literal descriptors.
    std::vector<uint8_t> rodataBytes; ///< Raw read-only data bytes (.rodata).
    std::vector<uint8_t> dataBytes; ///< Raw mutable initialised bytes (.data).
    uint64_t bssSizeBytes { 0 }; ///< Total zero-initialised .bss byte size.
    std::vector<X64DataRelocEntry> rodataRelocations; ///< 64-bit relocations inside .rodata.
    std::vector<X64DataRelocEntry> dataRelocations; ///< 64-bit relocations inside .data.
    std::vector<uint8_t> initArrayBytes; ///< Raw .init_array pointer table bytes.
    std::vector<X64DataRelocEntry> initArrayRelocations; ///< 64-bit relocations inside .init_array.
    std::vector<uint8_t> tdataBytes; ///< Raw initialised thread-local bytes (.tdata).
    uint64_t tbssSizeBytes { 0 }; ///< Total zero-initialised .tbss byte size.
    std::vector<EncodedComdatSection> comdatSections; ///< Emitted ELF SHT_GROUP COMDAT sections.
    std::vector<std::string> weakUndefSymbols; ///< Undefined external symbols declared with weak linkage.
    bool emitEhInitStub { false }; ///< True to emit .init_array .eh_frame registration stub.
    bool emitDebugInfo { false }; ///< True to emit DWARF .debug_info/.debug_abbrev/.debug_str sections.
    std::string sourceFileName; ///< Source file path recorded in DWARF DW_AT_name.
};

/**
 * @brief Encodes verified X64Module instructions directly into x86-64 machine code.
 * @satisfies REQ-SDM-2.2-01-L02
 */
class X64Encoder {
public:
    /**
     * @brief Encode an X64Module into raw x86-64 bytes and fixups.
     * @param mir Verified x86-64 Machine IR module.
     * @param diag Diagnostic engine for encoding errors.
     * @return EncodedModule containing .text bytes and relocations.
     * @satisfies REQ-SDM-2.2-01-L02
     */
    static EncodedModule encode(const X64Module& mir, compiler::diag::DiagnosticsEngine& diag);
};

} // namespace compiler::x64
