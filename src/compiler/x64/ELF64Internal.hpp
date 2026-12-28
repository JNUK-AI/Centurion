/**
 * @file ELF64Internal.hpp
 * @brief Internal ELF64 constants, writer contexts, and binary encoding helpers.
 */
#pragma once

/// @cond INTERNAL

#include "compiler/x64/ELF64Writer.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace compiler::x64 {

constexpr uint16_t kElfTypeRel       = 1;
constexpr uint16_t kElfTypeExec      = 2;
constexpr uint16_t kElfTypeDyn       = 3;
constexpr uint16_t kElfMachineX86_64 = 62;

constexpr uint32_t kShtNull      = 0;
constexpr uint32_t kShtProgbits  = 1;
constexpr uint32_t kShtSymtab    = 2;
constexpr uint32_t kShtStrtab    = 3;
constexpr uint32_t kShtRela      = 4;
constexpr uint32_t kShtNobits    = 8;
constexpr uint32_t kShtInitArray = 14;
constexpr uint32_t kShtGroup     = 17;

constexpr uint64_t kShfWrite     = 0x1;
constexpr uint64_t kShfAlloc     = 0x2;
constexpr uint64_t kShfExecInstr = 0x4;
constexpr uint64_t kShfGroup     = 0x200;
constexpr uint64_t kShfTls       = 0x400;

constexpr uint32_t kPtLoad = 1;
constexpr uint32_t kPfX    = 1;
constexpr uint32_t kPfW    = 2;
constexpr uint32_t kPfR    = 4;

constexpr uint8_t kStbLocal   = 0;
constexpr uint8_t kStbGlobal  = 1;
constexpr uint8_t kStbWeak    = 2;
constexpr uint8_t kSttObject  = 1;
constexpr uint8_t kSttFunc    = 2;
constexpr uint8_t kSttSection = 3;
constexpr uint8_t kSttTls     = 6;

constexpr uint32_t kRX86_64_64       = 1;
constexpr uint32_t kRX86_64_PC32     = 2;
constexpr uint32_t kRX86_64_PLT32    = 4;
constexpr uint32_t kRX86_64_GOTPCREL = 9;
constexpr uint32_t kRX86_64_32S      = 11;
constexpr uint32_t kRX86_64_TPOFF32  = 23;

constexpr uint64_t kExecBaseVaddr  = 0x400000u;
constexpr uint64_t kExecStartOff   = 0x80u;
constexpr uint64_t kExecTextOffset = 0x90u;

/**
 * @brief Parameters describing an Elf64_Ehdr structure.
 */
struct ElfHeaderParams {
    uint16_t type { 0 };
    uint64_t entry { 0 };
    uint64_t phoff { 0 };
    uint64_t shoff { 0 };
    uint16_t phnum { 0 };
    uint16_t shnum { 0 };
    uint16_t shstrndx { 0 };
};

/**
 * @brief Parameters describing an Elf64_Shdr structure.
 */
struct ShdrParams {
    uint32_t name { 0 };
    uint32_t type { 0 };
    uint64_t flags { 0 };
    uint64_t offset { 0 };
    uint64_t size { 0 };
    uint32_t link { 0 };
    uint32_t info { 0 };
    uint64_t align { 0 };
    uint64_t entsize { 0 };
};

/**
 * @brief Internal section entry accumulated during object emission.
 */
struct SectionEntry {
    uint32_t nameOff { 0 };
    uint32_t type { 0 };
    uint64_t flags { 0 };
    uint64_t offset { 0 };
    uint64_t size { 0 };
    uint32_t link { 0 };
    uint32_t info { 0 };
    uint64_t align { 1 };
    uint64_t entsize { 0 };
    std::vector<uint8_t> data;
    bool isNobits { false };
    bool needsSymtabLink { false };
};

/**
 * @brief Planned section indices for one COMDAT item.
 */
struct ComdatPlan {
    size_t groupSecIdx { 0 };
    size_t memberSecIdx { 0 };
    size_t relaSecIdx { 0 };
    size_t lsdaSecIdx { 0 };
    size_t lsdaRelaSecIdx { 0 };
    bool hasRela { false };
    bool hasLsda { false };
    bool hasLsdaRela { false };
};

/**
 * @brief Internal ELF64 symbol table entry.
 */
struct SymEntry {
    uint32_t nameOffset { 0 };
    uint8_t info { 0 };
    uint16_t shndx { 0 };
    uint64_t value { 0 };
    uint64_t size { 0 };
    uint8_t other { 0 }; ///< ELF st_other visibility (0 = STV_DEFAULT, 2 = STV_HIDDEN).
};

/**
 * @brief Shared state for ELF64 relocatable object emission.
 */
struct ObjectWriteContext {
    explicit ObjectWriteContext(const EncodedModule& mod)
        : encoded(mod)
    {
    }
    const EncodedModule& encoded;
    std::vector<uint8_t> strtab { 0 };
    std::vector<uint8_t> shstrtab { 0 };
    std::vector<SectionEntry> sections;
    std::vector<uint8_t> textBytes;
    std::vector<X64Relocation> textRelocs;
    std::vector<uint8_t> initArrayBytes;
    std::vector<X64DataRelocEntry> initArrayRelocs;
    bool hasAnyRegularLsda { false };
    bool hasAnyEhFunction { false };
    bool emitEhStub { false };
    uint64_t ehRegStubOff { 0 };
    bool hasTData { false };
    bool hasTBss { false };
    bool hasInitArray { false };
    bool hasAnyCie1 { false };
    std::vector<ComdatPlan> comdatPlans;
    uint16_t tdataSecIdx { 0 };
    uint16_t tbssSecIdx { 0 };
    uint16_t gccExceptSecIdx { 0 };
    uint16_t dwRefGroupSecIdx { 0 };
    uint16_t dwRefDataSecIdx { 0 };
    uint16_t dwRefRelaSecIdx { 0 };
    std::vector<SymEntry> symbols;
    std::unordered_map<std::string, uint32_t> symIndices;
    std::unordered_set<std::string> weakUndefSet;
    uint32_t textSecSymIdx { 0 };
    uint32_t firstGlobalIndex { 0 };
    std::vector<uint8_t> gccExceptTable;
    std::vector<uint8_t> relaGccExceptTable;
    std::unordered_map<std::string, uint64_t> fnLsdaOffsets;
    std::vector<uint8_t> ehFrame;
    std::vector<uint8_t> relaEhFrame;
    uint32_t shstrtabSecIdx { 0 };
};

/**
 * @brief Shared state for ELF64 static executable emission.
 */
struct ExecWriteContext {
    explicit ExecWriteContext(const EncodedModule& mod)
        : encoded(mod)
    {
    }
    const EncodedModule& encoded;
    uint64_t entryOffset { 0 };
    std::vector<uint8_t> textBytes;
    std::unordered_map<std::string, uint64_t> symOffsets;
    std::unordered_map<std::string, uint64_t> localOffsets;
    std::vector<X64Relocation> allRelocs;
    uint64_t rodataOff { 0 };
    uint64_t dataOff { 0 };
    uint64_t filesz { 0 };
    uint64_t bssOff { 0 };
    uint64_t memsz { 0 };
};

/**
 * @brief Append a little-endian value to an ELF output byte buffer.
 * @tparam T Fixed-width integer type.
 * @param out Destination byte vector.
 * @param val Value to write.
 */
template <typename T> inline void appendLE(std::vector<uint8_t>& out, T val)
{
    for (size_t idx = 0; idx < sizeof(T); ++idx) {
        out.push_back(static_cast<uint8_t>((static_cast<uint64_t>(val) >> (idx * 8u)) & 0xFFu));
    }
}

/**
 * @brief Read a little-endian integer from an ELF byte buffer.
 * @tparam T Fixed-width unsigned integer type.
 * @param data Source byte buffer.
 * @param offset Byte offset to read from.
 * @return Decoded integer value.
 */
template <typename T> inline T readLE(const std::vector<uint8_t>& data, size_t offset)
{
    uint64_t val = 0;
    for (size_t idx = 0; idx < sizeof(T); ++idx) {
        val |= static_cast<uint64_t>(data[offset + idx]) << (idx * 8u);
    }
    return static_cast<T>(val);
}

/**
 * @brief Append a NUL-terminated string to a string table and return its offset.
 * @param table Destination string table bytes.
 * @param s String to append.
 * @return Starting byte offset in table.
 */
inline uint32_t addStr(std::vector<uint8_t>& table, const std::string& s)
{
    const uint32_t offset = static_cast<uint32_t>(table.size());
    table.insert(table.end(), s.begin(), s.end());
    table.push_back(0u);
    return offset;
}

/**
 * @brief Compose an ELF64 st_info byte from binding and symbol type.
 * @param bind STB_* binding code.
 * @param type STT_* symbol type code.
 * @return Encoded st_info byte.
 */
inline uint8_t symInfo(uint8_t bind, uint8_t type)
{
    return static_cast<uint8_t>((static_cast<uint32_t>(bind) << 4u) | static_cast<uint32_t>(type));
}

/**
 * @brief Pad out with zero bytes up to an alignment boundary.
 * @param out Destination byte vector.
 * @param align Power-of-two alignment in bytes.
 */
inline void padToAlign(std::vector<uint8_t>& out, size_t align)
{
    while ((out.size() % align) != 0u) {
        out.push_back(0u);
    }
}

/**
 * @brief Pad a code buffer with NOP (0x90) bytes to a 16-byte boundary.
 * @param buf Byte vector to pad.
 */
inline void padTo16Nop(std::vector<uint8_t>& buf)
{
    while ((buf.size() & 15u) != 0u) {
        buf.push_back(0x90u);
    }
}

/**
 * @brief Patch a signed 32-bit little-endian displacement at offset in an ELF buffer.
 * @param out Destination byte vector.
 * @param offset Byte index to overwrite.
 * @param value Signed 32-bit displacement value.
 */
inline void patchLE32(std::vector<uint8_t>& out, size_t offset, int32_t value)
{
    const uint32_t bits = static_cast<uint32_t>(value);
    out[offset + 0]     = static_cast<uint8_t>(bits & 0xFFu);
    out[offset + 1]     = static_cast<uint8_t>((bits >> 8u) & 0xFFu);
    out[offset + 2]     = static_cast<uint8_t>((bits >> 16u) & 0xFFu);
    out[offset + 3]     = static_cast<uint8_t>((bits >> 24u) & 0xFFu);
}

/**
 * @brief Patch a 64-bit little-endian unsigned value at offset in an ELF buffer.
 * @param out Destination byte vector.
 * @param offset Byte index to overwrite.
 * @param value Unsigned 64-bit value.
 */
inline void patchLE64(std::vector<uint8_t>& out, size_t offset, uint64_t value)
{
    for (size_t idx = 0; idx < 8u; ++idx) {
        out[offset + idx] = static_cast<uint8_t>((value >> (idx * 8u)) & 0xFFu);
    }
}

/**
 * @brief Append one 24-byte Elf64_Rela entry to buf.
 * @param buf Destination .rela byte buffer.
 * @param offset Relocation offset within the target section.
 * @param symIdx Symbol table index.
 * @param relType ELF64 relocation type code.
 * @param addend Signed addend value.
 */
inline void appendRelaEntry(
    std::vector<uint8_t>& buf, uint64_t offset, uint64_t symIdx, uint32_t relType, int64_t addend)
{
    const uint64_t rInfo = (symIdx << 32u) | static_cast<uint64_t>(relType);
    appendLE<uint64_t>(buf, offset);
    appendLE<uint64_t>(buf, rInfo);
    appendLE<int64_t>(buf, addend);
}

/**
 * @brief Append an Elf64_Ehdr structure to out.
 * @param out Destination byte vector.
 * @param params Header field values.
 */
void writeElfHeader(std::vector<uint8_t>& out, const ElfHeaderParams& params);

/**
 * @brief Append an Elf64_Shdr structure to out.
 * @param out Destination byte vector.
 * @param params Section header field values.
 */
void writeShdr(std::vector<uint8_t>& out, const ShdrParams& params);

/**
 * @brief Map X64Section to ELF64 relocatable object section header index.
 * @param section Global object section placement.
 * @return Section header index (.rodata=2, .data=3, .bss=4).
 */
uint16_t objectSectionIndex(X64Section section);

/**
 * @brief Map RelocationKind to ELF64 x86-64 relocation type code.
 * @param kind MIR relocation kind.
 * @return ELF64 R_X86_64_* integer code.
 */
uint32_t elfRelocType(RelocationKind kind);

/**
 * @brief Append an unsigned LEB128 integer to a byte buffer.
 * @param out Destination byte vector.
 * @param val Unsigned integer value.
 */
void appendULEB128(std::vector<uint8_t>& out, uint64_t val);

/**
 * @brief Append a signed LEB128 integer to a byte buffer.
 * @param out Destination byte vector.
 * @param val Signed integer value.
 */
void appendSLEB128(std::vector<uint8_t>& out, int64_t val);

/**
 * @brief Detect whether regular or COMDAT functions require .eh_frame or LSDA tables.
 * @param ctx Object emission context.
 */
void scanEhInfo(ObjectWriteContext& ctx);

/**
 * @brief Emit the 22-byte local .init_array stub to register .eh_frame.
 * @param ctx Object emission context.
 */
void emitEhInitStub(ObjectWriteContext& ctx);

/**
 * @brief Reserve section header indices for TLS, LSDA, .init_array, COMDAT, and DW.ref.
 * @param ctx Object emission context.
 */
void planComdatSections(ObjectWriteContext& ctx);

/**
 * @brief Emit internal section symbols and EH registration stub symbol.
 * @param ctx Object emission context.
 */
void emitSpecialLocalSymbols(ObjectWriteContext& ctx);

/**
 * @brief Emit all STB_LOCAL globals, functions, and non-COMDAT local sections.
 * @param ctx Object emission context.
 */
void emitLocalNamedSymbols(ObjectWriteContext& ctx);

/**
 * @brief Emit STB_GLOBAL and STB_WEAK defined symbols before forward declarations.
 * @param ctx Object emission context.
 */
void emitDefinedGlobalSymbols(ObjectWriteContext& ctx);

/**
 * @brief Emit undefined function declarations, DW.ref, and relocation-referenced symbols.
 * @param ctx Object emission context.
 */
void emitUndefSymbols(ObjectWriteContext& ctx);

/**
 * @brief Serialise internal SymEntry vector into ELF64 .symtab bytes.
 * @param symbols Symbol entries.
 * @return Serialised .symtab byte buffer.
 */
std::vector<uint8_t> serializeSymtab(const std::vector<SymEntry>& symbols);

/**
 * @brief Initialise base sections [0..5] and copy mutable text/init_array buffers.
 * @param ctx Object emission context.
 */
void initBaseSections(ObjectWriteContext& ctx);

/**
 * @brief Encode ELF64 st_other symbol visibility byte.
 * @param isHidden True when STV_HIDDEN applies.
 * @return 2 (STV_HIDDEN) when hidden, else 0 (STV_DEFAULT).
 * @satisfies REQ-ELF-4.4-01-L03
 */
uint8_t encodeSymbolVisibility(bool isHidden);

/**
 * @brief Build .gcc_except_table bytes and relocations for regular functions.
 * @param ctx Object emission context.
 */
void buildRegularGccExceptTable(ObjectWriteContext& ctx);

/**
 * @brief Build DWARF .eh_frame section bytes and relocations.
 * @param ctx Object emission context.
 */
void buildEhFrame(ObjectWriteContext& ctx);

/**
 * @brief Append TLS, regular LSDA, .init_array, COMDAT, DW.ref, and core .rela sections.
 * @param ctx Object emission context.
 */
void appendMiddleSections(ObjectWriteContext& ctx);

/**
 * @brief Append DW.ref.__gxx_personality_v0 COMDAT group and core .rela sections.
 * @param ctx Object emission context.
 */
void appendDwRefAndCoreRelas(ObjectWriteContext& ctx);

/**
 * @brief Emit DWARF v4 .debug_info, .debug_abbrev, .debug_str, and .rela.debug_info when enabled.
 * @param ctx Object emission context.
 */
void appendDebugInfoSections(ObjectWriteContext& ctx);

/**
 * @brief Append .symtab, .strtab, .note.GNU-stack, .shstrtab, and link symtab references.
 * @param ctx Object emission context.
 */
void appendTailSections(ObjectWriteContext& ctx);

/**
 * @brief Serialise all sections, section headers, and ELF64 header into one byte vector.
 * @param ctx Object emission context.
 * @return Complete ELF64 relocatable object bytes.
 */
std::vector<uint8_t> assembleObjectBytes(ObjectWriteContext& ctx);

} // namespace compiler::x64

/// @endcond
