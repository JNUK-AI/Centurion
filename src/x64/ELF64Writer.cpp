/**
 * @file ELF64Writer.cpp
 * @brief ELF64 relocatable object and static executable emitter and structural validator.
 */
#include "compiler/x64/ELF64Writer.hpp"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace compiler {

namespace {

    constexpr uint16_t kElfTypeRel = 1;
    constexpr uint16_t kElfTypeExec = 2;
    constexpr uint16_t kElfTypeDyn = 3;
    constexpr uint16_t kElfMachineX86_64 = 62;

    constexpr uint32_t kShtNull = 0;
    constexpr uint32_t kShtProgbits = 1;
    constexpr uint32_t kShtSymtab = 2;
    constexpr uint32_t kShtStrtab = 3;
    constexpr uint32_t kShtRela = 4;
    constexpr uint32_t kShtNobits = 8;
    constexpr uint32_t kShtInitArray = 14;
    constexpr uint32_t kShtGroup = 17;

    constexpr uint64_t kShfWrite = 0x1;
    constexpr uint64_t kShfAlloc = 0x2;
    constexpr uint64_t kShfExecInstr = 0x4;
    constexpr uint64_t kShfGroup = 0x200;
    constexpr uint64_t kShfTls = 0x400;

    constexpr uint32_t kPtLoad = 1;
    constexpr uint32_t kPfX = 1;
    constexpr uint32_t kPfW = 2;
    constexpr uint32_t kPfR = 4;

    constexpr uint8_t kStbLocal = 0;
    constexpr uint8_t kStbGlobal = 1;
    constexpr uint8_t kStbWeak = 2;
    constexpr uint8_t kSttObject = 1;
    constexpr uint8_t kSttFunc = 2;
    constexpr uint8_t kSttSection = 3;
    constexpr uint8_t kSttTls = 6;

    constexpr uint32_t kRX86_64_64 = 1;
    constexpr uint32_t kRX86_64_PC32 = 2;
    constexpr uint32_t kRX86_64_PLT32 = 4;
    constexpr uint32_t kRX86_64_GOTPCREL = 9;
    constexpr uint32_t kRX86_64_32S = 11;
    constexpr uint32_t kRX86_64_TPOFF32 = 23;

    /**
     * @brief Append a little-endian value to an ELF output byte buffer.
     * @tparam T Fixed-width integer type.
     * @param out Destination byte vector.
     * @param val Value to write.
     */
    template <typename T>
    void appendLE(std::vector<uint8_t>& out, T val)
    {
        for (size_t idx = 0; idx < sizeof(T); ++idx) {
            out.push_back(static_cast<uint8_t>((static_cast<uint64_t>(val) >> (idx * 8)) & 0xFFu));
        }
    }

    /**
     * @brief Read a little-endian integer from an ELF byte buffer.
     * @tparam T Fixed-width unsigned integer type.
     * @param data Source byte buffer.
     * @param offset Byte offset to read from.
     * @return Decoded integer value.
     */
    template <typename T>
    T readLE(const std::vector<uint8_t>& data, size_t offset)
    {
        uint64_t val = 0;
        for (size_t idx = 0; idx < sizeof(T); ++idx) {
            val |= static_cast<uint64_t>(data[offset + idx]) << (idx * 8);
        }
        return static_cast<T>(val);
    }

    /**
     * @brief Append an Elf64_Ehdr structure to out.
     * @param out Destination byte vector.
     * @param type ET_REL or ET_EXEC.
     * @param entry Virtual entry address.
     * @param phoff Program header table offset.
     * @param shoff Section header table offset.
     * @param phnum Program header entry count.
     * @param shnum Section header entry count.
     * @param shstrndx Section header string table index.
     */
    void writeElfHeader(
        std::vector<uint8_t>& out,
        uint16_t type,
        uint64_t entry,
        uint64_t phoff,
        uint64_t shoff,
        uint16_t phnum,
        uint16_t shnum,
        uint16_t shstrndx)
    {
        // [ELF64 Specification §1.2] 64-byte Elf64_Ehdr.
        out.push_back(0x7Fu);
        out.push_back('E');
        out.push_back('L');
        out.push_back('F');
        out.push_back(2u); // ELFCLASS64
        out.push_back(1u); // ELFDATA2LSB
        out.push_back(1u); // EV_CURRENT
        out.push_back(0u); // ELFOSABI_NONE
        for (int i = 0; i < 8; ++i) {
            out.push_back(0u);
        }
        appendLE<uint16_t>(out, type);
        appendLE<uint16_t>(out, kElfMachineX86_64);
        appendLE<uint32_t>(out, 1u);
        appendLE<uint64_t>(out, entry);
        appendLE<uint64_t>(out, phoff);
        appendLE<uint64_t>(out, shoff);
        appendLE<uint32_t>(out, 0u);
        appendLE<uint16_t>(out, 64u);
        appendLE<uint16_t>(out, phnum > 0 ? 56u : 0u);
        appendLE<uint16_t>(out, phnum);
        appendLE<uint16_t>(out, shnum > 0 ? 64u : 0u);
        appendLE<uint16_t>(out, shnum);
        appendLE<uint16_t>(out, shstrndx);
    }

    /**
     * @brief Append an Elf64_Shdr structure to out.
     * @param out Destination byte vector.
     * @param name Offset into .shstrtab.
     * @param type Section type.
     * @param flags Section attribute flags.
     * @param offset File byte offset.
     * @param size Section byte size.
     * @param link Section header link index.
     * @param info Extra section info.
     * @param align Alignment in bytes.
     * @param entsize Fixed entry size in bytes.
     */
    void writeShdr(
        std::vector<uint8_t>& out,
        uint32_t name,
        uint32_t type,
        uint64_t flags,
        uint64_t offset,
        uint64_t size,
        uint32_t link,
        uint32_t info,
        uint64_t align,
        uint64_t entsize)
    {
        appendLE<uint32_t>(out, name);
        appendLE<uint32_t>(out, type);
        appendLE<uint64_t>(out, flags);
        appendLE<uint64_t>(out, 0u); // sh_addr
        appendLE<uint64_t>(out, offset);
        appendLE<uint64_t>(out, size);
        appendLE<uint32_t>(out, link);
        appendLE<uint32_t>(out, info);
        appendLE<uint64_t>(out, align);
        appendLE<uint64_t>(out, entsize);
    }

    /**
     * @brief Pad out with zero bytes up to an alignment boundary.
     * @param out Destination byte vector.
     * @param align Power-of-two alignment in bytes.
     */
    void padToAlign(std::vector<uint8_t>& out, size_t align)
    {
        while ((out.size() % align) != 0) {
            out.push_back(0u);
        }
    }

    /**
     * @brief Patch a signed 32-bit little-endian displacement at offset in an ELF buffer.
     * @param out Destination byte vector.
     * @param offset Byte index to overwrite.
     * @param value Signed 32-bit displacement value.
     */
    void patchLE32(std::vector<uint8_t>& out, size_t offset, int32_t value)
    {
        const uint32_t bits = static_cast<uint32_t>(value);
        out[offset + 0] = static_cast<uint8_t>(bits & 0xFFu);
        out[offset + 1] = static_cast<uint8_t>((bits >> 8) & 0xFFu);
        out[offset + 2] = static_cast<uint8_t>((bits >> 16) & 0xFFu);
        out[offset + 3] = static_cast<uint8_t>((bits >> 24) & 0xFFu);
    }

    /**
     * @brief Patch a 64-bit little-endian unsigned value at offset in an ELF buffer.
     * @param out Destination byte vector.
     * @param offset Byte index to overwrite.
     * @param value Unsigned 64-bit value.
     */
    void patchLE64(std::vector<uint8_t>& out, size_t offset, uint64_t value)
    {
        for (size_t idx = 0; idx < 8u; ++idx) {
            out[offset + idx] = static_cast<uint8_t>((value >> (idx * 8u)) & 0xFFu);
        }
    }

    /**
     * @brief Map X64Section to ELF64 relocatable object section header index.
     * @param section Global object section placement.
     * @return Section header index (.rodata=2, .data=3, .bss=4).
     */
    uint16_t objectSectionIndex(X64Section section)
    {
        switch (section) {
        case X64Section::Text:
            return 1u;
        case X64Section::Rodata:
            return 2u;
        case X64Section::Data:
            return 3u;
        case X64Section::Bss:
            return 4u;
        case X64Section::InitArray:
            return 6u;
        case X64Section::TData:
        case X64Section::TBss:
            return 2u;
        }
        return 2u;
    }

    /**
     * @brief Map RelocationKind to ELF64 x86-64 relocation type code.
     * @param kind MIR relocation kind.
     * @return ELF64 R_X86_64_* integer code.
     */
    uint32_t elfRelocType(RelocationKind kind)
    {
        switch (kind) {
        case RelocationKind::PLT32:
            return kRX86_64_PLT32;
        case RelocationKind::PC32:
            return kRX86_64_PC32;
        case RelocationKind::Abs32S:
            return kRX86_64_32S;
        case RelocationKind::Abs64:
            return kRX86_64_64;
        case RelocationKind::GotPcRel:
            return kRX86_64_GOTPCREL;
        case RelocationKind::Tpoff32:
            return kRX86_64_TPOFF32;
        default:
            return kRX86_64_PLT32;
        }
    }

    /**
     * @brief Append an unsigned LEB128 integer to a byte buffer.
     * @param out Destination byte vector.
     * @param val Unsigned integer value.
     */
    void appendULEB128(std::vector<uint8_t>& out, uint64_t val)
    {
        do {
            uint8_t byte = static_cast<uint8_t>(val & 0x7Fu);
            val >>= 7;
            if (val != 0) {
                byte |= 0x80u;
            }
            out.push_back(byte);
        } while (val != 0);
    }

    /**
     * @brief Append a signed LEB128 integer to a byte buffer.
     * @param out Destination byte vector.
     * @param val Signed integer value.
     */
    void appendSLEB128(std::vector<uint8_t>& out, int64_t val)
    {
        bool more = true;
        while (more) {
            uint8_t byte = static_cast<uint8_t>(val & 0x7Fu);
            val >>= 7;
            if ((val == 0 && (byte & 0x40u) == 0) || (val == -1 && (byte & 0x40u) != 0)) {
                more = false;
            } else {
                byte |= 0x80u;
            }
            out.push_back(byte);
        }
    }

    /**
     * @brief Build Itanium LSDA bytes and GOTPCREL relocations for one function.
     * @param lsda Encoded LSDA call-site and type tables.
     * @param symIndices Map from ELF symbol name to .symtab index.
     * @param relaBuf Destination .rela buffer for .gcc_except_table.
     * @param baseOffsetInSec Starting byte offset of this LSDA in its section.
     * @return Raw LSDA bytes.
     */
    std::vector<uint8_t> buildLsdaBytes(
        const EncodedLSDA& lsda,
        const std::unordered_map<std::string, uint32_t>& symIndices,
        std::vector<uint8_t>& relaBuf,
        uint64_t baseOffsetInSec)
    {
        std::vector<uint8_t> actionTable;
        std::vector<uint8_t> csTable;

        for (const EncodedCallSite& cs : lsda.callSites) {
            uint64_t csAction = 0;
            if (!cs.actions.empty()) {
                size_t nextPos = 0;
                for (size_t idx = cs.actions.size(); idx-- > 0;) {
                    const size_t curPos = actionTable.size();
                    const int64_t tFilter = cs.actions[idx].isCleanup ? 0 : static_cast<int64_t>(cs.actions[idx].ttypeIndex);
                    appendSLEB128(actionTable, tFilter);
                    const size_t dispPos = actionTable.size();
                    const int64_t disp = (idx + 1 == cs.actions.size())
                        ? 0
                        : (static_cast<int64_t>(nextPos) - static_cast<int64_t>(dispPos));
                    appendSLEB128(actionTable, disp);
                    nextPos = curPos;
                }
                csAction = 1u + nextPos;
            }
            appendULEB128(csTable, cs.csStart);
            appendULEB128(csTable, cs.csLength);
            appendULEB128(csTable, cs.csLandingPad);
            appendULEB128(csTable, csAction);
        }

        std::vector<uint8_t> afterHeader;
        afterHeader.push_back(0x01u); // DW_EH_PE_uleb128 for call-site table
        appendULEB128(afterHeader, csTable.size());
        afterHeader.insert(afterHeader.end(), csTable.begin(), csTable.end());
        afterHeader.insert(afterHeader.end(), actionTable.begin(), actionTable.end());

        std::vector<uint8_t> out;
        out.push_back(0xFFu); // LPStart = DW_EH_PE_omit
        if (lsda.typeTable.empty()) {
            out.push_back(0xFFu); // TType = DW_EH_PE_omit
            out.insert(out.end(), afterHeader.begin(), afterHeader.end());
            return out;
        }

        out.push_back(0x9Bu); // DW_EH_PE_indirect | DW_EH_PE_pcrel | DW_EH_PE_sdata4
        const uint64_t typeInfoOffset = afterHeader.size() + lsda.typeTable.size() * 4u;
        appendULEB128(out, typeInfoOffset);
        out.insert(out.end(), afterHeader.begin(), afterHeader.end());

        for (size_t idx = lsda.typeTable.size(); idx-- > 0;) {
            const uint64_t entryOff = baseOffsetInSec + out.size();
            appendLE<int32_t>(out, 0);
            if (!lsda.typeTable[idx].empty()) {
                const uint64_t symIdx = symIndices.at(lsda.typeTable[idx]);
                const uint64_t rInfo = (symIdx << 32) | static_cast<uint64_t>(kRX86_64_GOTPCREL);
                appendLE<uint64_t>(relaBuf, entryOff);
                appendLE<uint64_t>(relaBuf, rInfo);
                appendLE<int64_t>(relaBuf, 0);
            }
        }
        return out;
    }

} // namespace

std::vector<uint8_t> ELF64Writer::writeObject(const EncodedModule& encoded)
{
    std::vector<uint8_t> strtab { 0 };
    std::vector<uint8_t> shstrtab { 0 };
    auto addStr = [&](std::vector<uint8_t>& table, const std::string& s) -> uint32_t {
        const uint32_t offset = static_cast<uint32_t>(table.size());
        table.insert(table.end(), s.begin(), s.end());
        table.push_back(0u);
        return offset;
    };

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

    std::vector<SectionEntry> sections(6);
    // [0] Null, [1] .text, [2] .rodata, [3] .data, [4] .bss, [5] .eh_frame
    sections[0] = SectionEntry { 0, kShtNull, 0, 0, 0, 0, 0, 0, 0, { }, false, false };
    sections[1] = SectionEntry { addStr(shstrtab, ".text"), kShtProgbits, kShfAlloc | kShfExecInstr, 0, encoded.textBytes.size(), 0, 0, 16, 0, encoded.textBytes, false, false };
    sections[2] = SectionEntry { addStr(shstrtab, ".rodata"), kShtProgbits, kShfAlloc, 0, encoded.rodataBytes.size(), 0, 0, 8, 0, encoded.rodataBytes, false, false };
    sections[3] = SectionEntry { addStr(shstrtab, ".data"), kShtProgbits, kShfAlloc | kShfWrite, 0, encoded.dataBytes.size(), 0, 0, 8, 0, encoded.dataBytes, false, false };
    sections[4] = SectionEntry { addStr(shstrtab, ".bss"), kShtNobits, kShfAlloc | kShfWrite, 0, encoded.bssSizeBytes, 0, 0, 8, 0, { }, true, false };

    // Check whether any regular or COMDAT functions contain LSDA unwind tables.
    bool hasAnyRegularLsda = false;
    bool hasAnyEhFunction = false;
    for (const EncodedFunction& fn : encoded.functions) {
        if (fn.hasBody && fn.byteSize > 0) {
            hasAnyEhFunction = true;
            if (!fn.lsda.callSites.empty()) {
                hasAnyRegularLsda = true;
            }
        }
    }
    for (const EncodedComdatSection& cs : encoded.comdatSections) {
        if (cs.section == X64Section::Text && cs.byteSize > 0) {
            hasAnyEhFunction = true;
        }
    }

    // Reserve COMDAT member section indices so symbols can reference their exact shndx.
    std::vector<uint8_t> textBytes = encoded.textBytes;
    std::vector<X64Relocation> textRelocs = encoded.relocations;
    std::vector<uint8_t> initArrayBytes = encoded.initArrayBytes;
    std::vector<X64DataRelocEntry> initArrayRelocs = encoded.initArrayRelocations;

    // Emit 22-byte local .init_array stub to register .eh_frame with sovereign unwinder.
    uint64_t ehRegStubOff = 0;
    const bool emitEhStub = hasAnyEhFunction && encoded.emitEhInitStub;
    if (emitEhStub) {
        while ((textBytes.size() % 16u) != 0) {
            textBytes.push_back(0x90u);
        }
        ehRegStubOff = textBytes.size();
        // 48 8B 05 00 00 00 00 : mov rax, [rip + __centurion_register_eh_frame@GOTPCREL]
        textBytes.insert(textBytes.end(), { 0x48u, 0x8Bu, 0x05u, 0x00u, 0x00u, 0x00u, 0x00u });
        textRelocs.push_back(X64Relocation { ehRegStubOff + 3u, "__centurion_register_eh_frame", RelocationKind::GotPcRel, -4 });
        // 48 85 C0 : test rax, rax
        textBytes.insert(textBytes.end(), { 0x48u, 0x85u, 0xC0u });
        // 74 09 : jz +9 (.done)
        textBytes.insert(textBytes.end(), { 0x74u, 0x09u });
        // 48 8D 3D 00 00 00 00 : lea rdi, [rip + .eh_frame]
        const uint64_t leaOff = textBytes.size();
        textBytes.insert(textBytes.end(), { 0x48u, 0x8Du, 0x3Du, 0x00u, 0x00u, 0x00u, 0x00u });
        textRelocs.push_back(X64Relocation { leaOff + 3u, ".L__centurion_eh_frame_start", RelocationKind::PC32, -4 });
        // FF E0 : jmp rax
        textBytes.insert(textBytes.end(), { 0xFFu, 0xE0u });
        // C3 : ret
        textBytes.push_back(0xC3u);

        const uint64_t initOff = initArrayBytes.size();
        for (int b = 0; b < 8; ++b) {
            initArrayBytes.push_back(0u);
        }
        initArrayRelocs.push_back(X64DataRelocEntry { initOff, ".L__centurion_eh_reg", 0 });
    }

    sections[1].size = textBytes.size();
    sections[1].data = std::move(textBytes);

    const bool hasTData = !encoded.tdataBytes.empty();
    const bool hasTBss = encoded.tbssSizeBytes > 0u;
    const bool hasInitArray = !initArrayBytes.empty() || !initArrayRelocs.empty();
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
    std::vector<ComdatPlan> comdatPlans(encoded.comdatSections.size());
    uint16_t nextSecIdx = 6u;
    const uint16_t tdataSecIdx = hasTData ? nextSecIdx++ : 0u;
    const uint16_t tbssSecIdx = hasTBss ? nextSecIdx++ : 0u;
    const uint16_t gccExceptSecIdx = hasAnyRegularLsda ? nextSecIdx++ : 0u;
    if (hasInitArray) {
        nextSecIdx += 2u;
    }
    for (size_t ci = 0; ci < encoded.comdatSections.size(); ++ci) {
        const EncodedComdatSection& cs = encoded.comdatSections[ci];
        if (cs.isComdat) {
            comdatPlans[ci].groupSecIdx = nextSecIdx++;
        }
        comdatPlans[ci].memberSecIdx = nextSecIdx++;
        const bool hasRela = !cs.textRelocations.empty() || !cs.dataRelocations.empty();
        comdatPlans[ci].hasRela = hasRela;
        if (hasRela) {
            comdatPlans[ci].relaSecIdx = nextSecIdx++;
        }
        const bool hasLsda = (cs.section == X64Section::Text && !cs.lsda.callSites.empty());
        comdatPlans[ci].hasLsda = hasLsda;
        if (hasLsda) {
            comdatPlans[ci].lsdaSecIdx = nextSecIdx++;
            bool needsLsdaRela = false;
            for (const std::string& t : cs.lsda.typeTable) {
                if (!t.empty()) {
                    needsLsdaRela = true;
                    break;
                }
            }
            comdatPlans[ci].hasLsdaRela = needsLsdaRela;
            if (needsLsdaRela) {
                comdatPlans[ci].lsdaRelaSecIdx = nextSecIdx++;
            }
        }
    }
    bool hasAnyCie1 = hasAnyRegularLsda;
    if (!hasAnyCie1) {
        for (const ComdatPlan& plan : comdatPlans) {
            if (plan.hasLsda) {
                hasAnyCie1 = true;
                break;
            }
        }
    }
    const uint16_t dwRefGroupSecIdx = hasAnyCie1 ? nextSecIdx++ : 0u;
    const uint16_t dwRefDataSecIdx = hasAnyCie1 ? nextSecIdx++ : 0u;
    const uint16_t dwRefRelaSecIdx = hasAnyCie1 ? nextSecIdx++ : 0u;
    (void)dwRefGroupSecIdx;

    struct SymEntry {
        uint32_t nameOffset;
        uint8_t info;
        uint16_t shndx;
        uint64_t value;
        uint64_t size;
    };

    std::vector<SymEntry> symbols;
    symbols.push_back(SymEntry { 0, 0, 0, 0, 0 });

    // [ELF64 Specification §1.6] Place all STB_LOCAL symbols before first STB_GLOBAL/STB_WEAK index in sh_info.
    std::unordered_map<std::string, uint32_t> symIndices;
    const uint32_t textSecSymIdx = static_cast<uint32_t>(symbols.size());
    symIndices[".L__centurion_text_sec"] = textSecSymIdx;
    symbols.push_back(SymEntry { 0u, static_cast<uint8_t>((kStbLocal << 4) | kSttSection), 1u, 0u, 0u });
    if (emitEhStub) {
        symIndices[".L__centurion_eh_frame_start"] = static_cast<uint32_t>(symbols.size());
        symbols.push_back(SymEntry { 0u, static_cast<uint8_t>((kStbLocal << 4) | 3u), 5u, 0u, 0u });
        symIndices[".L__centurion_eh_reg"] = static_cast<uint32_t>(symbols.size());
        symbols.push_back(SymEntry { addStr(strtab, ".L__centurion_eh_reg"), static_cast<uint8_t>((kStbLocal << 4) | kSttFunc), 1u, ehRegStubOff, 22u });
    }
    if (hasAnyRegularLsda) {
        symIndices[".L__centurion_gcc_except_table"] = static_cast<uint32_t>(symbols.size());
        symbols.push_back(SymEntry { 0u, static_cast<uint8_t>((kStbLocal << 4) | 3u), gccExceptSecIdx, 0u, 0u });
    }
    for (size_t ci = 0; ci < encoded.comdatSections.size(); ++ci) {
        if (encoded.comdatSections[ci].section == X64Section::Text && encoded.comdatSections[ci].byteSize > 0) {
            const std::string textKey = ".L__comdat_text_sec_" + std::to_string(ci);
            symIndices[textKey] = static_cast<uint32_t>(symbols.size());
            symbols.push_back(SymEntry { 0u, static_cast<uint8_t>((kStbLocal << 4) | 3u), static_cast<uint16_t>(comdatPlans[ci].memberSecIdx), 0u, 0u });
        }
        if (comdatPlans[ci].hasLsda) {
            const std::string key = ".L__lsda_sec_" + std::to_string(ci);
            symIndices[key] = static_cast<uint32_t>(symbols.size());
            symbols.push_back(SymEntry { 0u, static_cast<uint8_t>((kStbLocal << 4) | 3u), static_cast<uint16_t>(comdatPlans[ci].lsdaSecIdx), 0u, 0u });
        }
    }
    auto secIdxForGlobal = [&](X64Section sec) -> uint16_t {
        if (sec == X64Section::TData) {
            return tdataSecIdx;
        }
        if (sec == X64Section::TBss) {
            return tbssSecIdx;
        }
        return objectSectionIndex(sec);
    };
    for (const EncodedGlobal& g : encoded.globals) {
        if ((!g.isLocal && g.symbolName.rfind(".L", 0) != 0) || symIndices.contains(g.symbolName)) {
            continue;
        }
        const uint32_t nameOff = addStr(strtab, g.symbolName);
        const uint32_t symIdx = static_cast<uint32_t>(symbols.size());
        symIndices[g.symbolName] = symIdx;
        const uint8_t gType = (g.section == X64Section::TData || g.section == X64Section::TBss) ? kSttTls : kSttObject;
        symbols.push_back(SymEntry {
            nameOff,
            static_cast<uint8_t>((kStbLocal << 4) | gType),
            secIdxForGlobal(g.section),
            g.sectionOffset,
            g.byteSize });
    }

    for (const EncodedFunction& fn : encoded.functions) {
        if ((!fn.isLocal && fn.symbolName != "__centurion_global_init") || !fn.hasBody || symIndices.contains(fn.symbolName)) {
            continue;
        }
        const uint32_t nameOff = addStr(strtab, fn.symbolName);
        const uint32_t symIdx = static_cast<uint32_t>(symbols.size());
        symIndices[fn.symbolName] = symIdx;
        symbols.push_back(SymEntry {
            nameOff,
            static_cast<uint8_t>((kStbLocal << 4) | kSttFunc),
            fn.hasBody ? uint16_t(1) : uint16_t(0),
            fn.hasBody ? fn.textOffset : 0u,
            fn.hasBody ? fn.byteSize : 0u });
    }
    for (size_t ci = 0; ci < encoded.comdatSections.size(); ++ci) {
        const EncodedComdatSection& cs = encoded.comdatSections[ci];
        if (!cs.isLocal || cs.isComdat || symIndices.contains(cs.groupSymbol)) {
            continue;
        }
        const uint32_t nameOff = addStr(strtab, cs.groupSymbol);
        const uint32_t symIdx = static_cast<uint32_t>(symbols.size());
        symIndices[cs.groupSymbol] = symIdx;
        const uint8_t stype = (cs.section == X64Section::Text) ? kSttFunc : kSttObject;
        symbols.push_back(SymEntry {
            nameOff,
            static_cast<uint8_t>((kStbLocal << 4) | stype),
            static_cast<uint16_t>(comdatPlans[ci].memberSecIdx),
            0u,
            cs.byteSize });
    }

    const uint32_t firstGlobalIndex = static_cast<uint32_t>(symbols.size());

    for (const EncodedGlobal& g : encoded.globals) {
        if (symIndices.contains(g.symbolName)) {
            continue;
        }
        const uint32_t nameOff = addStr(strtab, g.symbolName);
        const uint32_t symIdx = static_cast<uint32_t>(symbols.size());
        symIndices[g.symbolName] = symIdx;
        const uint8_t gType = (g.section == X64Section::TData || g.section == X64Section::TBss) ? kSttTls : kSttObject;
        const uint8_t gBind = g.isWeak ? kStbWeak : kStbGlobal;
        symbols.push_back(SymEntry {
            nameOff,
            static_cast<uint8_t>((gBind << 4) | gType),
            secIdxForGlobal(g.section),
            g.sectionOffset,
            g.byteSize });
    }

    // Emit defined regular functions and COMDAT definitions before forward declarations
    // so an earlier declaration never shadows a definition with SHN_UNDEF.
    for (const EncodedFunction& fn : encoded.functions) {
        if (!fn.hasBody || symIndices.contains(fn.symbolName)) {
            continue;
        }
        const uint32_t nameOff = addStr(strtab, fn.symbolName);
        const uint32_t symIdx = static_cast<uint32_t>(symbols.size());
        symIndices[fn.symbolName] = symIdx;
        symbols.push_back(SymEntry {
            nameOff,
            static_cast<uint8_t>((kStbGlobal << 4) | kSttFunc),
            uint16_t(1),
            fn.textOffset,
            fn.byteSize });
    }

    for (size_t ci = 0; ci < encoded.comdatSections.size(); ++ci) {
        const EncodedComdatSection& cs = encoded.comdatSections[ci];
        if (symIndices.contains(cs.groupSymbol)) {
            continue;
        }
        const uint32_t nameOff = addStr(strtab, cs.groupSymbol);
        const uint32_t symIdx = static_cast<uint32_t>(symbols.size());
        symIndices[cs.groupSymbol] = symIdx;
        const uint8_t bind = cs.isWeak ? kStbWeak : kStbGlobal;
        const uint8_t stype = (cs.section == X64Section::Text) ? kSttFunc : kSttObject;
        symbols.push_back(SymEntry {
            nameOff,
            static_cast<uint8_t>((bind << 4) | stype),
            static_cast<uint16_t>(comdatPlans[ci].memberSecIdx),
            0u,
            cs.byteSize });
    }

    std::unordered_set<std::string> weakUndefSet(encoded.weakUndefSymbols.begin(), encoded.weakUndefSymbols.end());

    for (const EncodedFunction& fn : encoded.functions) {
        if (fn.hasBody || symIndices.contains(fn.symbolName)) {
            continue;
        }
        const uint32_t nameOff = addStr(strtab, fn.symbolName);
        const uint32_t symIdx = static_cast<uint32_t>(symbols.size());
        symIndices[fn.symbolName] = symIdx;
        const uint8_t bind = (fn.isWeak || weakUndefSet.contains(fn.symbolName)) ? kStbWeak : kStbGlobal;
        symbols.push_back(SymEntry {
            nameOff,
            static_cast<uint8_t>((bind << 4) | kSttFunc),
            uint16_t(0),
            0u,
            0u });
    }
    if (hasAnyCie1) {
        const std::string dwRefSym = "DW.ref.__gxx_personality_v0";
        if (!symIndices.contains(dwRefSym)) {
            symIndices[dwRefSym] = static_cast<uint32_t>(symbols.size());
            symbols.push_back(SymEntry {
                addStr(strtab, dwRefSym),
                static_cast<uint8_t>((kStbWeak << 4) | kSttObject),
                dwRefDataSecIdx,
                0u,
                8u });
        }
    }

    auto ensureUndefSym = [&](const std::string& symName, uint8_t stype, uint8_t bind = kStbGlobal) {
        if (!symIndices.contains(symName)) {
            const uint8_t effBind = weakUndefSet.contains(symName) ? kStbWeak : bind;
            const uint32_t nameOff = addStr(strtab, symName);
            const uint32_t symIdx = static_cast<uint32_t>(symbols.size());
            symIndices[symName] = symIdx;
            symbols.push_back(SymEntry {
                nameOff,
                static_cast<uint8_t>((effBind << 4) | stype),
                0u,
                0u,
                0u });
        }
    };

    for (const X64Relocation& rel : textRelocs) {
        const uint8_t bind = (rel.symbolName == "__centurion_register_eh_frame") ? kStbWeak : kStbGlobal;
        const uint8_t stype = (rel.kind == RelocationKind::Tpoff32) ? kSttTls : kSttFunc;
        ensureUndefSym(rel.symbolName, stype, bind);
    }
    for (const X64DataRelocEntry& rel : encoded.rodataRelocations) {
        ensureUndefSym(rel.symbolName, kSttObject);
    }
    for (const X64DataRelocEntry& rel : encoded.dataRelocations) {
        ensureUndefSym(rel.symbolName, kSttObject);
    }
    for (const X64DataRelocEntry& rel : initArrayRelocs) {
        ensureUndefSym(rel.symbolName, kSttFunc);
    }
    for (const EncodedFunction& fn : encoded.functions) {
        if (fn.hasBody && !fn.lsda.callSites.empty()) {
            ensureUndefSym("__gxx_personality_v0", kSttFunc);
            for (const std::string& t : fn.lsda.typeTable) {
                if (!t.empty()) {
                    ensureUndefSym(t, kSttObject);
                }
            }
        }
    }
    for (const EncodedComdatSection& cs : encoded.comdatSections) {
        for (const X64Relocation& rel : cs.textRelocations) {
            const uint8_t stype = (rel.kind == RelocationKind::Tpoff32) ? kSttTls : kSttFunc;
            ensureUndefSym(rel.symbolName, stype);
        }
        for (const X64DataRelocEntry& rel : cs.dataRelocations) {
            ensureUndefSym(rel.symbolName, kSttObject);
        }
        if (cs.section == X64Section::Text && !cs.lsda.callSites.empty()) {
            ensureUndefSym("__gxx_personality_v0", kSttFunc);
            for (const std::string& t : cs.lsda.typeTable) {
                if (!t.empty()) {
                    ensureUndefSym(t, kSttObject);
                }
            }
        }
    }

    std::vector<uint8_t> symtab;
    for (const SymEntry& sym : symbols) {
        appendLE<uint32_t>(symtab, sym.nameOffset);
        symtab.push_back(sym.info);
        symtab.push_back(0u);
        appendLE<uint16_t>(symtab, sym.shndx);
        appendLE<uint64_t>(symtab, sym.value);
        appendLE<uint64_t>(symtab, sym.size);
    }

    auto buildTextRela = [&](const std::vector<X64Relocation>& rels) {
        std::vector<uint8_t> buf;
        for (const X64Relocation& rel : rels) {
            const uint64_t symIdx = symIndices[rel.symbolName];
            const uint64_t rInfo = (symIdx << 32) | static_cast<uint64_t>(elfRelocType(rel.kind));
            appendLE<uint64_t>(buf, rel.offsetInText);
            appendLE<uint64_t>(buf, rInfo);
            appendLE<int64_t>(buf, rel.addend);
        }
        return buf;
    };
    auto buildDataRela = [&](const std::vector<X64DataRelocEntry>& rels) {
        std::vector<uint8_t> buf;
        for (const X64DataRelocEntry& rel : rels) {
            const uint64_t symIdx = symIndices[rel.symbolName];
            const uint64_t rInfo = (symIdx << 32) | static_cast<uint64_t>(kRX86_64_64);
            appendLE<uint64_t>(buf, rel.offsetInRodata);
            appendLE<uint64_t>(buf, rInfo);
            appendLE<int64_t>(buf, rel.addend);
        }
        return buf;
    };

    std::vector<uint8_t> relatext = buildTextRela(textRelocs);
    std::vector<uint8_t> relarodata = buildDataRela(encoded.rodataRelocations);
    std::vector<uint8_t> reladata = buildDataRela(encoded.dataRelocations);

    // [Itanium C++ ABI §1.2] Build .gcc_except_table for regular functions with LSDA.
    std::vector<uint8_t> gccExceptTable;
    std::vector<uint8_t> relaGccExceptTable;
    std::unordered_map<std::string, uint64_t> fnLsdaOffsets;
    if (hasAnyRegularLsda) {
        for (const EncodedFunction& fn : encoded.functions) {
            if (!fn.hasBody || fn.byteSize == 0 || fn.lsda.callSites.empty()) {
                continue;
            }
            while ((gccExceptTable.size() % 4u) != 0) {
                gccExceptTable.push_back(0u);
            }
            const uint64_t lsdaOff = gccExceptTable.size();
            fnLsdaOffsets[fn.symbolName] = lsdaOff;
            std::vector<uint8_t> lsdaBytes = buildLsdaBytes(fn.lsda, symIndices, relaGccExceptTable, lsdaOff);
            gccExceptTable.insert(gccExceptTable.end(), lsdaBytes.begin(), lsdaBytes.end());
        }
    }

    // [DWARF/LSB §10.6] Emit DWARF .eh_frame ("zR" and "zPLR" CIEs) + FDEs + zero terminator.
    std::vector<uint8_t> ehFrame;
    std::vector<uint8_t> relaEhFrame;
    {
        // CIE 0 ("zR", 24 bytes): initial CFA at rsp+8, RA at [CFA-8].
        const uint64_t cie0Start = ehFrame.size();
        appendLE<uint32_t>(ehFrame, 20u);
        appendLE<uint32_t>(ehFrame, 0u);
        ehFrame.push_back(1u);
        ehFrame.push_back('z');
        ehFrame.push_back('R');
        ehFrame.push_back(0u);
        ehFrame.push_back(1u);
        ehFrame.push_back(0x78u);
        ehFrame.push_back(16u);
        ehFrame.push_back(1u);
        ehFrame.push_back(0x1Bu);
        ehFrame.push_back(0x0Cu);
        ehFrame.push_back(7u);
        ehFrame.push_back(8u);
        ehFrame.push_back(0x90u);
        ehFrame.push_back(1u);
        ehFrame.push_back(0u);
        ehFrame.push_back(0u);

        // CIE 1 ("zPLR", 32 bytes) emitted only when any function needs LSDA unwinding.
        uint64_t cie1Start = 0;
        bool hasCie1 = hasAnyRegularLsda;
        if (!hasCie1) {
            for (const ComdatPlan& plan : comdatPlans) {
                if (plan.hasLsda) {
                    hasCie1 = true;
                    break;
                }
            }
        }
        if (hasCie1) {
            cie1Start = ehFrame.size();
            appendLE<uint32_t>(ehFrame, 28u);
            appendLE<uint32_t>(ehFrame, 0u);
            ehFrame.push_back(1u);
            ehFrame.push_back('z');
            ehFrame.push_back('P');
            ehFrame.push_back('L');
            ehFrame.push_back('R');
            ehFrame.push_back(0u);
            ehFrame.push_back(1u);
            ehFrame.push_back(0x78u);
            ehFrame.push_back(16u);
            ehFrame.push_back(7u); // augmentation data length
            ehFrame.push_back(0x9Bu); // P encoding: indirect | pcrel | sdata4
            const uint64_t persOff = ehFrame.size();
            appendLE<int32_t>(ehFrame, 0);
            ehFrame.push_back(0x1Bu); // L encoding: pcrel | sdata4
            ehFrame.push_back(0x1Bu); // R encoding: pcrel | sdata4
            ehFrame.push_back(0x0Cu);
            ehFrame.push_back(7u);
            ehFrame.push_back(8u);
            ehFrame.push_back(0x90u);
            ehFrame.push_back(1u);
            ehFrame.push_back(0u);
            ehFrame.push_back(0u);

            const uint64_t persSymIdx = symIndices.at("DW.ref.__gxx_personality_v0");
            const uint64_t rInfo = (persSymIdx << 32) | static_cast<uint64_t>(kRX86_64_PC32);
            appendLE<uint64_t>(relaEhFrame, persOff);
            appendLE<uint64_t>(relaEhFrame, rInfo);
            appendLE<int64_t>(relaEhFrame, 0);
        }

        auto emitFde = [&](uint64_t pcSymIdx, uint64_t byteSize, bool hasLsda, uint64_t lsdaSymIdx, uint64_t lsdaOffset, int64_t pcAddend = 0) {
            const uint64_t fdeStart = ehFrame.size();
            appendLE<uint32_t>(ehFrame, 28u);
            const uint64_t cieBase = hasLsda ? cie1Start : cie0Start;
            appendLE<int32_t>(ehFrame, static_cast<int32_t>(fdeStart + 4u - cieBase));
            appendLE<int32_t>(ehFrame, 0);
            appendLE<uint32_t>(ehFrame, static_cast<uint32_t>(byteSize));
            const uint64_t pcRInfo = (pcSymIdx << 32) | static_cast<uint64_t>(kRX86_64_PC32);
            appendLE<uint64_t>(relaEhFrame, fdeStart + 8u);
            appendLE<uint64_t>(relaEhFrame, pcRInfo);
            appendLE<int64_t>(relaEhFrame, pcAddend);
            if (hasLsda) {
                ehFrame.push_back(4u);
                const uint64_t lsdaFieldOff = ehFrame.size();
                appendLE<int32_t>(ehFrame, 0);
                ehFrame.insert(ehFrame.end(), { 0x41u, 0x0Eu, 0x10u, 0x86u, 0x02u, 0x43u, 0x0Du, 0x06u });
                for (int pad = 0; pad < 3; ++pad) {
                    ehFrame.push_back(0u);
                }
                const uint64_t lsdaRInfo = (lsdaSymIdx << 32) | static_cast<uint64_t>(kRX86_64_PC32);
                appendLE<uint64_t>(relaEhFrame, lsdaFieldOff);
                appendLE<uint64_t>(relaEhFrame, lsdaRInfo);
                appendLE<int64_t>(relaEhFrame, static_cast<int64_t>(lsdaOffset));
            } else {
                ehFrame.push_back(0u);
                ehFrame.insert(ehFrame.end(), { 0x41u, 0x0Eu, 0x10u, 0x86u, 0x02u, 0x43u, 0x0Du, 0x06u });
                for (int pad = 0; pad < 7; ++pad) {
                    ehFrame.push_back(0u);
                }
            }
        };

        for (const EncodedFunction& fn : encoded.functions) {
            if (!fn.hasBody || fn.byteSize == 0) {
                continue;
            }
            const bool hasLsda = !fn.lsda.callSites.empty();
            const uint64_t lsdaSym = hasLsda ? symIndices.at(".L__centurion_gcc_except_table") : 0u;
            const uint64_t lsdaOff = hasLsda ? fnLsdaOffsets.at(fn.symbolName) : 0u;
            emitFde(textSecSymIdx, fn.byteSize, hasLsda, lsdaSym, lsdaOff, static_cast<int64_t>(fn.textOffset));
        }
        for (size_t ci = 0; ci < encoded.comdatSections.size(); ++ci) {
            const EncodedComdatSection& cs = encoded.comdatSections[ci];
            if (cs.section != X64Section::Text || cs.byteSize == 0) {
                continue;
            }
            const bool hasLsda = comdatPlans[ci].hasLsda;
            const uint64_t lsdaSym = hasLsda ? symIndices.at(".L__lsda_sec_" + std::to_string(ci)) : 0u;
            const uint64_t pcSym = symIndices.at(".L__comdat_text_sec_" + std::to_string(ci));
            emitFde(pcSym, cs.byteSize, hasLsda, lsdaSym, 0u);
        }
        appendLE<uint32_t>(ehFrame, 0u);
    }
    sections[5] = SectionEntry { addStr(shstrtab, ".eh_frame"), kShtProgbits, kShfAlloc, 0, ehFrame.size(), 0, 0, 8, 0, ehFrame, false, false };

    if (hasTData) {
        sections.push_back(SectionEntry {
            addStr(shstrtab, ".tdata"),
            kShtProgbits,
            kShfAlloc | kShfWrite | kShfTls,
            0,
            encoded.tdataBytes.size(),
            0,
            0,
            8,
            0,
            encoded.tdataBytes,
            false,
            false });
    }
    if (hasTBss) {
        sections.push_back(SectionEntry {
            addStr(shstrtab, ".tbss"),
            kShtNobits,
            kShfAlloc | kShfWrite | kShfTls,
            0,
            encoded.tbssSizeBytes,
            0,
            0,
            8,
            0,
            { },
            true,
            false });
    }

    if (hasAnyRegularLsda) {
        sections.push_back(SectionEntry {
            addStr(shstrtab, ".gcc_except_table"),
            kShtProgbits,
            kShfAlloc,
            0,
            gccExceptTable.size(),
            0,
            0,
            4,
            0,
            std::move(gccExceptTable),
            false,
            false });
    }

    if (hasInitArray) {
        std::vector<uint8_t> relaInitArr = buildDataRela(initArrayRelocs);
        const uint32_t initArrIdx = static_cast<uint32_t>(sections.size());
        sections.push_back(SectionEntry {
            addStr(shstrtab, ".init_array"),
            kShtInitArray,
            kShfAlloc | kShfWrite,
            0,
            initArrayBytes.size(),
            0,
            0,
            8,
            8,
            std::move(initArrayBytes),
            false,
            false });
        sections.push_back(SectionEntry {
            addStr(shstrtab, ".rela.init_array"),
            kShtRela,
            0,
            0,
            relaInitArr.size(),
            0,
            initArrIdx,
            8,
            24,
            std::move(relaInitArr),
            false,
            true });
    }

    // [ELF64 Specification §1.5] Emit SHT_GROUP (GRP_COMDAT) + member + .rela.* + LSDA for each COMDAT item.
    for (size_t ci = 0; ci < encoded.comdatSections.size(); ++ci) {
        const EncodedComdatSection& cs = encoded.comdatSections[ci];
        const ComdatPlan& plan = comdatPlans[ci];
        const uint64_t grpFlag = cs.isComdat ? kShfGroup : 0u;
        if (cs.isComdat) {
            std::vector<uint8_t> grpData;
            appendLE<uint32_t>(grpData, 1u); // GRP_COMDAT
            appendLE<uint32_t>(grpData, static_cast<uint32_t>(plan.memberSecIdx));
            if (plan.hasRela) {
                appendLE<uint32_t>(grpData, static_cast<uint32_t>(plan.relaSecIdx));
            }
            if (plan.hasLsda) {
                appendLE<uint32_t>(grpData, static_cast<uint32_t>(plan.lsdaSecIdx));
                if (plan.hasLsdaRela) {
                    appendLE<uint32_t>(grpData, static_cast<uint32_t>(plan.lsdaRelaSecIdx));
                }
            }
            sections.push_back(SectionEntry {
                addStr(shstrtab, ".group"),
                kShtGroup,
                0,
                0,
                grpData.size(),
                0,
                symIndices[cs.groupSymbol],
                4,
                4,
                std::move(grpData),
                false,
                true });
        }

        const uint64_t memFlags = kShfAlloc | grpFlag | (cs.section == X64Section::Text ? kShfExecInstr : 0u);
        sections.push_back(SectionEntry {
            addStr(shstrtab, cs.sectionName),
            kShtProgbits,
            memFlags,
            0,
            cs.bytes.size(),
            0,
            0,
            cs.alignBytes == 0 ? 1u : cs.alignBytes,
            0,
            cs.bytes,
            false,
            false });

        if (plan.hasRela) {
            std::vector<uint8_t> relaBuf = (cs.section == X64Section::Text)
                ? buildTextRela(cs.textRelocations)
                : buildDataRela(cs.dataRelocations);
            sections.push_back(SectionEntry {
                addStr(shstrtab, ".rela" + cs.sectionName),
                kShtRela,
                grpFlag,
                0,
                relaBuf.size(),
                0,
                static_cast<uint32_t>(plan.memberSecIdx),
                8,
                24,
                std::move(relaBuf),
                false,
                true });
        }

        if (plan.hasLsda) {
            std::vector<uint8_t> comdatLsdaRela;
            std::vector<uint8_t> comdatLsda = buildLsdaBytes(cs.lsda, symIndices, comdatLsdaRela, 0u);
            std::string lsdaSecName = ".gcc_except_table." + cs.groupSymbol;
            sections.push_back(SectionEntry {
                addStr(shstrtab, lsdaSecName),
                kShtProgbits,
                kShfAlloc | grpFlag,
                0,
                comdatLsda.size(),
                0,
                0,
                4,
                0,
                std::move(comdatLsda),
                false,
                false });
            if (plan.hasLsdaRela) {
                sections.push_back(SectionEntry {
                    addStr(shstrtab, ".rela" + lsdaSecName),
                    kShtRela,
                    grpFlag,
                    0,
                    comdatLsdaRela.size(),
                    0,
                    static_cast<uint32_t>(plan.lsdaSecIdx),
                    8,
                    24,
                    std::move(comdatLsdaRela),
                    false,
                    true });
            }
        }
    }

    if (hasAnyCie1) {
        const std::string dwRefSym = "DW.ref.__gxx_personality_v0";
        std::vector<uint8_t> grpData;
        appendLE<uint32_t>(grpData, 1u); // GRP_COMDAT
        appendLE<uint32_t>(grpData, static_cast<uint32_t>(dwRefDataSecIdx));
        appendLE<uint32_t>(grpData, static_cast<uint32_t>(dwRefRelaSecIdx));
        sections.push_back(SectionEntry {
            addStr(shstrtab, ".group"),
            kShtGroup,
            0,
            0,
            grpData.size(),
            0,
            symIndices.at(dwRefSym),
            4,
            4,
            std::move(grpData),
            false,
            true });

        std::vector<uint8_t> dwRefBytes(8u, 0u);
        sections.push_back(SectionEntry {
            addStr(shstrtab, ".data." + dwRefSym),
            kShtProgbits,
            kShfAlloc | kShfWrite | kShfGroup,
            0,
            8u,
            0,
            0,
            8,
            0,
            std::move(dwRefBytes),
            false,
            false });

        std::vector<uint8_t> dwRefRela;
        const uint64_t persSymIdx = symIndices.at("__gxx_personality_v0");
        const uint64_t rInfo = (persSymIdx << 32) | static_cast<uint64_t>(kRX86_64_64);
        appendLE<uint64_t>(dwRefRela, 0u);
        appendLE<uint64_t>(dwRefRela, rInfo);
        appendLE<int64_t>(dwRefRela, 0);
        sections.push_back(SectionEntry {
            addStr(shstrtab, ".rela.data." + dwRefSym),
            kShtRela,
            kShfGroup,
            0,
            dwRefRela.size(),
            0,
            static_cast<uint32_t>(dwRefDataSecIdx),
            8,
            24,
            std::move(dwRefRela),
            false,
            true });
    }

    sections.push_back(SectionEntry { addStr(shstrtab, ".rela.text"), kShtRela, 0, 0, relatext.size(), 0, 1, 8, 24, std::move(relatext), false, true });
    sections.push_back(SectionEntry { addStr(shstrtab, ".rela.rodata"), kShtRela, 0, 0, relarodata.size(), 0, 2, 8, 24, std::move(relarodata), false, true });
    if (!reladata.empty()) {
        sections.push_back(SectionEntry { addStr(shstrtab, ".rela.data"), kShtRela, 0, 0, reladata.size(), 0, 3, 8, 24, std::move(reladata), false, true });
    }
    sections.push_back(SectionEntry { addStr(shstrtab, ".rela.eh_frame"), kShtRela, 0, 0, relaEhFrame.size(), 0, 5, 8, 24, std::move(relaEhFrame), false, true });
    if (hasAnyRegularLsda && !relaGccExceptTable.empty()) {
        sections.push_back(SectionEntry { addStr(shstrtab, ".rela.gcc_except_table"), kShtRela, 0, 0, relaGccExceptTable.size(), 0, gccExceptSecIdx, 8, 24, std::move(relaGccExceptTable), false, true });
    }

    // [DWARF v4] Emit .debug_info, .debug_abbrev, .debug_str, and .rela.debug_info when -g is active.
    if (encoded.emitDebugInfo) {
        std::vector<uint8_t> debugStr;
        const uint32_t producerOff = addStr(debugStr, "Centurion C++23");
        const std::string srcPath = encoded.sourceFileName.empty() ? "input.cpp" : encoded.sourceFileName;
        const uint32_t fileOff = addStr(debugStr, srcPath);

        std::vector<uint8_t> debugAbbrev;
        // Abbrev 1: DW_TAG_compile_unit (0x11), DW_CHILDREN_yes (1)
        appendULEB128(debugAbbrev, 1u);
        appendULEB128(debugAbbrev, 0x11u);
        debugAbbrev.push_back(1u);
        appendULEB128(debugAbbrev, 0x25u); // DW_AT_producer
        appendULEB128(debugAbbrev, 0x0Eu); // DW_FORM_strp
        appendULEB128(debugAbbrev, 0x13u); // DW_AT_language
        appendULEB128(debugAbbrev, 0x05u); // DW_FORM_data2
        appendULEB128(debugAbbrev, 0x03u); // DW_AT_name
        appendULEB128(debugAbbrev, 0x0Eu); // DW_FORM_strp
        appendULEB128(debugAbbrev, 0x11u); // DW_AT_low_pc
        appendULEB128(debugAbbrev, 0x01u); // DW_FORM_addr
        appendULEB128(debugAbbrev, 0x12u); // DW_AT_high_pc
        appendULEB128(debugAbbrev, 0x06u); // DW_FORM_data4
        debugAbbrev.push_back(0u);
        debugAbbrev.push_back(0u);

        // Abbrev 2: DW_TAG_subprogram (0x2E), DW_CHILDREN_no (0)
        appendULEB128(debugAbbrev, 2u);
        appendULEB128(debugAbbrev, 0x2Eu);
        debugAbbrev.push_back(0u);
        appendULEB128(debugAbbrev, 0x03u); // DW_AT_name
        appendULEB128(debugAbbrev, 0x0Eu); // DW_FORM_strp
        appendULEB128(debugAbbrev, 0x11u); // DW_AT_low_pc
        appendULEB128(debugAbbrev, 0x01u); // DW_FORM_addr
        appendULEB128(debugAbbrev, 0x12u); // DW_AT_high_pc
        appendULEB128(debugAbbrev, 0x06u); // DW_FORM_data4
        debugAbbrev.push_back(0u);
        debugAbbrev.push_back(0u);
        debugAbbrev.push_back(0u); // End of abbrev table

        std::vector<uint8_t> debugInfo;
        std::vector<uint8_t> relaDebugInfo;
        appendLE<uint32_t>(debugInfo, 0u); // unit_length placeholder
        appendLE<uint16_t>(debugInfo, 4u); // DWARF version 4
        appendLE<uint32_t>(debugInfo, 0u); // debug_abbrev_offset
        debugInfo.push_back(8u); // address_size = 8

        // CU DIE
        appendULEB128(debugInfo, 1u);
        appendLE<uint32_t>(debugInfo, producerOff);
        appendLE<uint16_t>(debugInfo, 0x0004u); // DW_LANG_C_plus_plus
        appendLE<uint32_t>(debugInfo, fileOff);
        const uint64_t cuLowPcOff = debugInfo.size();
        appendLE<uint64_t>(debugInfo, 0u);
        appendLE<uint32_t>(debugInfo, static_cast<uint32_t>(sections[1].size));
        {
            const uint64_t rInfo = (static_cast<uint64_t>(textSecSymIdx) << 32) | static_cast<uint64_t>(kRX86_64_64);
            appendLE<uint64_t>(relaDebugInfo, cuLowPcOff);
            appendLE<uint64_t>(relaDebugInfo, rInfo);
            appendLE<int64_t>(relaDebugInfo, 0);
        }

        for (const EncodedFunction& fn : encoded.functions) {
            if (!fn.hasBody || fn.byteSize == 0) {
                continue;
            }
            const uint32_t fnNameOff = addStr(debugStr, fn.symbolName);
            appendULEB128(debugInfo, 2u);
            appendLE<uint32_t>(debugInfo, fnNameOff);
            const uint64_t fnLowPcOff = debugInfo.size();
            appendLE<uint64_t>(debugInfo, 0u);
            appendLE<uint32_t>(debugInfo, static_cast<uint32_t>(fn.byteSize));
            const uint64_t rInfo = (static_cast<uint64_t>(textSecSymIdx) << 32) | static_cast<uint64_t>(kRX86_64_64);
            appendLE<uint64_t>(relaDebugInfo, fnLowPcOff);
            appendLE<uint64_t>(relaDebugInfo, rInfo);
            appendLE<int64_t>(relaDebugInfo, static_cast<int64_t>(fn.textOffset));
        }
        debugInfo.push_back(0u); // End of CU children
        patchLE32(debugInfo, 0u, static_cast<int32_t>(debugInfo.size() - 4u));

        const uint32_t debugInfoSecIdx = static_cast<uint32_t>(sections.size());
        sections.push_back(SectionEntry { addStr(shstrtab, ".debug_info"), kShtProgbits, 0, 0, debugInfo.size(), 0, 0, 1, 0, std::move(debugInfo), false, false });
        sections.push_back(SectionEntry { addStr(shstrtab, ".debug_abbrev"), kShtProgbits, 0, 0, debugAbbrev.size(), 0, 0, 1, 0, std::move(debugAbbrev), false, false });
        sections.push_back(SectionEntry { addStr(shstrtab, ".debug_str"), kShtProgbits, 0, 0, debugStr.size(), 0, 0, 1, 0, std::move(debugStr), false, false });
        if (!relaDebugInfo.empty()) {
            sections.push_back(SectionEntry { addStr(shstrtab, ".rela.debug_info"), kShtRela, 0, 0, relaDebugInfo.size(), 0, debugInfoSecIdx, 8, 24, std::move(relaDebugInfo), false, true });
        }
    }

    const uint32_t symtabSecIdx = static_cast<uint32_t>(sections.size());
    const uint32_t strtabSecIdx = symtabSecIdx + 1u;
    sections.push_back(SectionEntry { addStr(shstrtab, ".symtab"), kShtSymtab, 0, 0, symtab.size(), strtabSecIdx, firstGlobalIndex, 8, 24, std::move(symtab), false, false });
    sections.push_back(SectionEntry { addStr(shstrtab, ".strtab"), kShtStrtab, 0, 0, strtab.size(), 0, 0, 1, 0, std::move(strtab), false, false });
    sections.push_back(SectionEntry { addStr(shstrtab, ".note.GNU-stack"), kShtProgbits, 0, 0, 0, 0, 0, 1, 0, { }, false, false });

    const uint32_t shstrtabSecIdx = static_cast<uint32_t>(sections.size());
    const uint32_t shstrName = addStr(shstrtab, ".shstrtab");
    sections.push_back(SectionEntry { shstrName, kShtStrtab, 0, 0, shstrtab.size(), 0, 0, 1, 0, std::move(shstrtab), false, false });

    for (SectionEntry& sec : sections) {
        if (sec.needsSymtabLink) {
            sec.link = symtabSecIdx;
        }
    }

    std::vector<uint8_t> elf(64, 0);
    for (size_t i = 1; i < sections.size(); ++i) {
        SectionEntry& sec = sections[i];
        if (sec.isNobits) {
            sec.offset = elf.size();
            continue;
        }
        const uint64_t a = sec.align == 0 ? 1u : sec.align;
        if (a > 1u) {
            padToAlign(elf, static_cast<size_t>(a));
        }
        sec.offset = elf.size();
        elf.insert(elf.end(), sec.data.begin(), sec.data.end());
    }

    padToAlign(elf, 8);
    const uint64_t shoff = elf.size();
    for (const SectionEntry& sec : sections) {
        writeShdr(elf, sec.nameOff, sec.type, sec.flags, sec.offset, sec.size, sec.link, sec.info, sec.align, sec.entsize);
    }

    std::vector<uint8_t> hdr;
    hdr.reserve(64);
    writeElfHeader(hdr, kElfTypeRel, 0, 0, shoff, 0, static_cast<uint16_t>(sections.size()), static_cast<uint16_t>(shstrtabSecIdx));
    std::memcpy(elf.data(), hdr.data(), 64);

    return elf;
}

std::vector<uint8_t> ELF64Writer::writeExecutable(const EncodedModule& encoded, std::string_view entrySymbol)
{
    const auto entryIt = encoded.symbolOffsets.find(std::string(entrySymbol));
    if (entryIt == encoded.symbolOffsets.end()) {
        return { };
    }

    std::vector<uint8_t> textBytes = encoded.textBytes;
    std::unordered_map<std::string, uint64_t> symOffsets = encoded.symbolOffsets;
    // [System V AMD64 ABI] Merge COMDAT .text sections into static executable image.
    std::vector<X64Relocation> allRelocs = encoded.relocations;
    for (const EncodedComdatSection& cs : encoded.comdatSections) {
        if (cs.section != X64Section::Text || cs.bytes.empty() || symOffsets.contains(cs.groupSymbol)) {
            continue;
        }
        while ((textBytes.size() & 15u) != 0u) {
            textBytes.push_back(0x90u);
        }
        const uint64_t baseOff = textBytes.size();
        symOffsets[cs.groupSymbol] = baseOff;
        textBytes.insert(textBytes.end(), cs.bytes.begin(), cs.bytes.end());
        for (const X64Relocation& crel : cs.textRelocations) {
            X64Relocation shifted = crel;
            shifted.offsetInText += baseOff;
            allRelocs.push_back(std::move(shifted));
        }
    }
    bool needNew = false;
    bool needDelete = false;
    for (const X64Relocation& rel : allRelocs) {
        if (rel.symbolName == "_Znwm" && !symOffsets.contains("_Znwm")) {
            needNew = true;
        } else if (rel.symbolName == "_ZdlPv" && !symOffsets.contains("_ZdlPv")) {
            needDelete = true;
        }
    }
    if (needNew) {
        while ((textBytes.size() & 15u) != 0u) {
            textBytes.push_back(0x90u);
        }
        symOffsets["_Znwm"] = textBytes.size();
        // [System V AMD64 ABI] Minimal sovereign mmap-backed ::operator new(size_t) for StaticExecutable.
        const uint8_t newStub[] = {
            0x48u, 0x8Du, 0x77u, 0x10u, // lea rsi, [rdi + 16]
            0x56u, // push rsi
            0x31u, 0xFFu, // xor edi, edi
            0xBAu, 0x03u, 0x00u, 0x00u, 0x00u, // mov edx, 3 (PROT_READ|PROT_WRITE)
            0x41u, 0xBAu, 0x22u, 0x00u, 0x00u, 0x00u, // mov r10d, 0x22 (MAP_PRIVATE|MAP_ANON)
            0x49u, 0xC7u, 0xC0u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, // mov r8, -1
            0x45u, 0x31u, 0xC9u, // xor r9d, r9d
            0xB8u, 0x09u, 0x00u, 0x00u, 0x00u, // mov eax, 9 (SYS_mmap)
            0x0Fu, 0x05u, // syscall
            0x5Eu, // pop rsi
            0x48u, 0x85u, 0xC0u, // test rax, rax
            0x78u, 0x08u, // js +8
            0x48u, 0x89u, 0x30u, // mov [rax], rsi
            0x48u, 0x83u, 0xC0u, 0x10u, // add rax, 16
            0xC3u, // ret
            0x31u, 0xC0u, // xor eax, eax
            0xC3u // ret
        };
        textBytes.insert(textBytes.end(), std::begin(newStub), std::end(newStub));
    }
    if (needDelete) {
        while ((textBytes.size() & 15u) != 0u) {
            textBytes.push_back(0x90u);
        }
        symOffsets["_ZdlPv"] = textBytes.size();
        // [System V AMD64 ABI] Minimal sovereign munmap-backed ::operator delete(void*) for StaticExecutable.
        const uint8_t delStub[] = {
            0x48u, 0x85u, 0xFFu, // test rdi, rdi
            0x74u, 0x0Eu, // jz +14
            0x48u, 0x83u, 0xEFu, 0x10u, // sub rdi, 16
            0x48u, 0x8Bu, 0x37u, // mov rsi, [rdi]
            0xB8u, 0x0Bu, 0x00u, 0x00u, 0x00u, // mov eax, 11 (SYS_munmap)
            0x0Fu, 0x05u, // syscall
            0xC3u // ret
        };
        textBytes.insert(textBytes.end(), std::begin(delStub), std::end(delStub));
    }

    constexpr uint64_t kBaseVaddr = 0x400000u;
    constexpr uint64_t kStartOffset = 0x80u;
    constexpr uint64_t kTextOffset = 0x90u;

    const uint64_t afterText = kTextOffset + textBytes.size();
    const uint64_t rodataOff = (afterText + 7u) & ~7u;
    const uint64_t afterRodata = rodataOff + encoded.rodataBytes.size();
    const uint64_t dataOff = (afterRodata + 7u) & ~7u;
    const uint64_t filesz = dataOff + encoded.dataBytes.size();
    const uint64_t bssOff = (filesz + 7u) & ~7u;
    const uint64_t memsz = bssOff + encoded.bssSizeBytes;

    std::unordered_map<std::string, uint64_t> localOffsets = symOffsets;
    for (auto& kv : localOffsets) {
        kv.second += kTextOffset;
    }
    for (const EncodedGlobal& g : encoded.globals) {
        if (g.section == X64Section::Rodata) {
            localOffsets[g.symbolName] = rodataOff + g.sectionOffset;
        } else if (g.section == X64Section::Data) {
            localOffsets[g.symbolName] = dataOff + g.sectionOffset;
        } else if (g.section == X64Section::Bss) {
            localOffsets[g.symbolName] = bssOff + g.sectionOffset;
        }
    }

    for (const X64Relocation& rel : allRelocs) {
        if (!localOffsets.contains(rel.symbolName)) {
            return { };
        }
    }
    for (const X64DataRelocEntry& rel : encoded.rodataRelocations) {
        if (!localOffsets.contains(rel.symbolName)) {
            return { };
        }
    }
    for (const X64DataRelocEntry& rel : encoded.dataRelocations) {
        if (!localOffsets.contains(rel.symbolName)) {
            return { };
        }
    }

    std::vector<uint8_t> elf;
    elf.reserve(filesz);

    // 64-byte ELF64 header + 56-byte PT_LOAD program header = 120 bytes.
    writeElfHeader(elf, kElfTypeExec, kBaseVaddr + kStartOffset, 64u, 0u, 1u, 0u, 0u);

    appendLE<uint32_t>(elf, kPtLoad);
    appendLE<uint32_t>(elf, kPfR | kPfW | kPfX);
    appendLE<uint64_t>(elf, 0u);
    appendLE<uint64_t>(elf, kBaseVaddr);
    appendLE<uint64_t>(elf, kBaseVaddr);
    appendLE<uint64_t>(elf, filesz);
    appendLE<uint64_t>(elf, memsz);
    appendLE<uint64_t>(elf, 0x1000u);

    // Pad from 120 to 0x80 (128).
    while (elf.size() < kStartOffset) {
        elf.push_back(0x90u);
    }

    // _start stub at 0x400080: call main; mov edi, eax; mov eax, 60; syscall.
    const int64_t callTarget = static_cast<int64_t>(kTextOffset + entryIt->second);
    const int64_t callNextIp = static_cast<int64_t>(kStartOffset + 5);
    const int32_t callRel = static_cast<int32_t>(callTarget - callNextIp);
    elf.push_back(0xE8u);
    appendLE<int32_t>(elf, callRel);
    elf.push_back(0x89u);
    elf.push_back(0xC7u);
    elf.push_back(0xB8u);
    appendLE<int32_t>(elf, 60);
    elf.push_back(0x0Fu);
    elf.push_back(0x05u);

    while (elf.size() < kTextOffset) {
        elf.push_back(0x90u);
    }

    elf.insert(elf.end(), textBytes.begin(), textBytes.end());
    while (elf.size() < rodataOff) {
        elf.push_back(0u);
    }
    elf.insert(elf.end(), encoded.rodataBytes.begin(), encoded.rodataBytes.end());
    while (elf.size() < dataOff) {
        elf.push_back(0u);
    }
    elf.insert(elf.end(), encoded.dataBytes.begin(), encoded.dataBytes.end());

    // Patch resolved intra-module PC32 and PLT32 relocations directly in the executable image.
    for (const X64Relocation& rel : allRelocs) {
        const uint64_t patchFileOff = kTextOffset + rel.offsetInText;
        const uint64_t targetFileOff = localOffsets[rel.symbolName];
        const int64_t disp = static_cast<int64_t>(targetFileOff) - static_cast<int64_t>(patchFileOff + 4u);
        patchLE32(elf, static_cast<size_t>(patchFileOff), static_cast<int32_t>(disp));
    }
    // Patch resolved 64-bit pointer relocations inside .rodata (vtables and RTTI).
    for (const X64DataRelocEntry& rel : encoded.rodataRelocations) {
        const uint64_t patchFileOff = rodataOff + rel.offsetInRodata;
        const uint64_t targetVaddr = kBaseVaddr + localOffsets[rel.symbolName] + static_cast<uint64_t>(rel.addend);
        patchLE64(elf, static_cast<size_t>(patchFileOff), targetVaddr);
    }
    // Patch resolved 64-bit pointer relocations inside .data (global references).
    for (const X64DataRelocEntry& rel : encoded.dataRelocations) {
        const uint64_t patchFileOff = dataOff + rel.offsetInRodata;
        const uint64_t targetVaddr = kBaseVaddr + localOffsets[rel.symbolName] + static_cast<uint64_t>(rel.addend);
        patchLE64(elf, static_cast<size_t>(patchFileOff), targetVaddr);
    }

    return elf;
}

bool ELF64Writer::writeToFile(std::string_view path, const std::vector<uint8_t>& bytes, bool executable)
{
    std::ofstream out(std::string(path), std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) {
        return false;
    }

    if (executable) {
        std::error_code ec;
        std::filesystem::permissions(
            std::string(path),
            std::filesystem::perms::owner_all | std::filesystem::perms::group_read | std::filesystem::perms::group_exec
                | std::filesystem::perms::others_read | std::filesystem::perms::others_exec,
            std::filesystem::perm_options::replace,
            ec);
        if (ec) {
            return false;
        }
    }
    return true;
}

bool ELFValidator::validate(const std::vector<uint8_t>& elfBytes, ELFOutputKind expectedKind, DiagnosticsEngine& diag)
{
    if (elfBytes.size() < 64u) {
        diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "ELF buffer smaller than header");
        return false;
    }
    if (elfBytes[0] != 0x7Fu || elfBytes[1] != 'E' || elfBytes[2] != 'L' || elfBytes[3] != 'F') {
        diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Invalid ELF magic bytes");
        return false;
    }
    if (elfBytes[4] != 2u || elfBytes[5] != 1u || elfBytes[6] != 1u) {
        diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Expected ELF64 little-endian v1");
        return false;
    }

    const uint16_t eType = readLE<uint16_t>(elfBytes, 16);
    const uint16_t eMachine = readLE<uint16_t>(elfBytes, 18);
    if (eMachine != kElfMachineX86_64) {
        diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Unexpected ELF e_machine");
        return false;
    }

    uint16_t wantType = kElfTypeExec;
    if (expectedKind == ELFOutputKind::RelocatableObject) {
        wantType = kElfTypeRel;
    } else if (expectedKind == ELFOutputKind::SharedLibrary) {
        wantType = kElfTypeDyn;
    }
    if (eType != wantType) {
        diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Unexpected ELF e_type");
        return false;
    }

    if (expectedKind == ELFOutputKind::RelocatableObject) {
        const uint64_t eShoff = readLE<uint64_t>(elfBytes, 40);
        const uint16_t eShentsize = readLE<uint16_t>(elfBytes, 58);
        const uint16_t eShnum = readLE<uint16_t>(elfBytes, 60);
        if (eShnum == 0 || eShentsize != 64 || (eShoff + static_cast<uint64_t>(eShnum) * 64u) > elfBytes.size()) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Invalid ELF64 section header table");
            return false;
        }
        for (uint16_t si = 0; si < eShnum; ++si) {
            const size_t shBase = static_cast<size_t>(eShoff) + static_cast<size_t>(si) * 64u;
            const uint32_t shType = readLE<uint32_t>(elfBytes, shBase + 4u);
            const uint64_t shOff = readLE<uint64_t>(elfBytes, shBase + 24u);
            const uint64_t shSize = readLE<uint64_t>(elfBytes, shBase + 32u);
            const uint32_t shLink = readLE<uint32_t>(elfBytes, shBase + 40u);
            const uint64_t shEntsize = readLE<uint64_t>(elfBytes, shBase + 56u);
            if (shType == kShtGroup) {
                if (shEntsize != 4u || shLink >= eShnum || shSize < 8u || (shOff + shSize) > elfBytes.size()) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Invalid ELF64 SHT_GROUP section");
                    return false;
                }
            } else if (shType == kShtInitArray) {
                if (shEntsize != 8u || (shSize % 8u) != 0u || (shOff + shSize) > elfBytes.size()) {
                    diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Invalid ELF64 SHT_INIT_ARRAY section");
                    return false;
                }
            }
        }
    } else {
        const uint64_t eEntry = readLE<uint64_t>(elfBytes, 24);
        const uint64_t ePhoff = readLE<uint64_t>(elfBytes, 32);
        const uint16_t ePhentsize = readLE<uint16_t>(elfBytes, 54);
        const uint16_t ePhnum = readLE<uint16_t>(elfBytes, 56);
        const bool needEntry = (expectedKind == ELFOutputKind::StaticExecutable);
        if ((needEntry && eEntry == 0) || ePhnum == 0 || ePhentsize != 56 || (ePhoff + static_cast<uint64_t>(ePhnum) * 56u) > elfBytes.size()) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Invalid ELF64 program header table");
            return false;
        }
    }

    return true;
}

} // namespace compiler
