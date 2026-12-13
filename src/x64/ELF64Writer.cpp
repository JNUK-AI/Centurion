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

namespace compiler {

namespace {

    constexpr uint16_t kElfTypeRel = 1;
    constexpr uint16_t kElfTypeExec = 2;
    constexpr uint16_t kElfMachineX86_64 = 62;

    constexpr uint32_t kShtNull = 0;
    constexpr uint32_t kShtProgbits = 1;
    constexpr uint32_t kShtSymtab = 2;
    constexpr uint32_t kShtStrtab = 3;
    constexpr uint32_t kShtRela = 4;
    constexpr uint32_t kShtNobits = 8;

    constexpr uint64_t kShfWrite = 0x1;
    constexpr uint64_t kShfAlloc = 0x2;
    constexpr uint64_t kShfExecInstr = 0x4;

    constexpr uint32_t kPtLoad = 1;
    constexpr uint32_t kPfX = 1;
    constexpr uint32_t kPfW = 2;
    constexpr uint32_t kPfR = 4;

    constexpr uint8_t kStbLocal = 0;
    constexpr uint8_t kStbGlobal = 1;
    constexpr uint8_t kSttObject = 1;
    constexpr uint8_t kSttFunc = 2;

    constexpr uint32_t kRX86_64_64 = 1;
    constexpr uint32_t kRX86_64_PC32 = 2;
    constexpr uint32_t kRX86_64_PLT32 = 4;
    constexpr uint32_t kRX86_64_32S = 11;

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
        default:
            return kRX86_64_PLT32;
        }
    }

} // namespace

std::vector<uint8_t> ELF64Writer::writeObject(const EncodedModule& encoded)
{
    // Build .strtab and symbol list.
    std::vector<uint8_t> strtab { 0 };
    auto addStr = [&](std::vector<uint8_t>& table, const std::string& s) -> uint32_t {
        const uint32_t offset = static_cast<uint32_t>(table.size());
        table.insert(table.end(), s.begin(), s.end());
        table.push_back(0u);
        return offset;
    };

    struct SymEntry {
        uint32_t nameOffset;
        uint8_t info;
        uint16_t shndx;
        uint64_t value;
        uint64_t size;
    };

    std::vector<SymEntry> symbols;
    // STN_UNDEF at index 0.
    symbols.push_back(SymEntry { 0, 0, 0, 0, 0 });

    // [ELF64 Specification §1.6] Place all STB_LOCAL symbols before first STB_GLOBAL index in sh_info.
    std::unordered_map<std::string, uint32_t> symIndices;
    for (const EncodedGlobal& g : encoded.globals) {
        if (g.symbolName.rfind(".L", 0) != 0 || symIndices.contains(g.symbolName)) {
            continue;
        }
        const uint32_t nameOff = addStr(strtab, g.symbolName);
        const uint32_t symIdx = static_cast<uint32_t>(symbols.size());
        symIndices[g.symbolName] = symIdx;
        symbols.push_back(SymEntry {
            nameOff,
            static_cast<uint8_t>((kStbLocal << 4) | kSttObject),
            objectSectionIndex(g.section),
            g.sectionOffset,
            g.byteSize });
    }

    const uint32_t firstGlobalIndex = static_cast<uint32_t>(symbols.size());

    for (const EncodedGlobal& g : encoded.globals) {
        if (symIndices.contains(g.symbolName)) {
            continue;
        }
        const uint32_t nameOff = addStr(strtab, g.symbolName);
        const uint32_t symIdx = static_cast<uint32_t>(symbols.size());
        symIndices[g.symbolName] = symIdx;
        symbols.push_back(SymEntry {
            nameOff,
            static_cast<uint8_t>((kStbGlobal << 4) | kSttObject),
            objectSectionIndex(g.section),
            g.sectionOffset,
            g.byteSize });
    }

    for (const EncodedFunction& fn : encoded.functions) {
        if (symIndices.contains(fn.symbolName)) {
            continue;
        }
        const uint32_t nameOff = addStr(strtab, fn.symbolName);
        const uint32_t symIdx = static_cast<uint32_t>(symbols.size());
        symIndices[fn.symbolName] = symIdx;
        symbols.push_back(SymEntry {
            nameOff,
            static_cast<uint8_t>((kStbGlobal << 4) | kSttFunc),
            fn.hasBody ? uint16_t(1) : uint16_t(0),
            fn.hasBody ? fn.textOffset : 0u,
            fn.hasBody ? fn.byteSize : 0u });
    }

    for (const X64Relocation& rel : encoded.relocations) {
        if (!symIndices.contains(rel.symbolName)) {
            const uint32_t nameOff = addStr(strtab, rel.symbolName);
            const uint32_t symIdx = static_cast<uint32_t>(symbols.size());
            symIndices[rel.symbolName] = symIdx;
            symbols.push_back(SymEntry {
                nameOff,
                static_cast<uint8_t>((kStbGlobal << 4) | kSttFunc),
                0u,
                0u,
                0u });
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

    std::vector<uint8_t> relatext;
    for (const X64Relocation& rel : encoded.relocations) {
        const uint64_t symIdx = symIndices[rel.symbolName];
        const uint64_t rInfo = (symIdx << 32) | static_cast<uint64_t>(elfRelocType(rel.kind));
        appendLE<uint64_t>(relatext, rel.offsetInText);
        appendLE<uint64_t>(relatext, rInfo);
        appendLE<int64_t>(relatext, rel.addend);
    }

    std::vector<uint8_t> shstrtab { 0 };
    const uint32_t shTextName = addStr(shstrtab, ".text");
    const uint32_t shRodataName = addStr(shstrtab, ".rodata");
    const uint32_t shDataName = addStr(shstrtab, ".data");
    const uint32_t shBssName = addStr(shstrtab, ".bss");
    const uint32_t shRelaName = addStr(shstrtab, ".rela.text");
    const uint32_t shSymName = addStr(shstrtab, ".symtab");
    const uint32_t shStrName = addStr(shstrtab, ".strtab");
    const uint32_t shGnuStackName = addStr(shstrtab, ".note.GNU-stack");
    const uint32_t shShstrName = addStr(shstrtab, ".shstrtab");

    std::vector<uint8_t> elf(64, 0);

    padToAlign(elf, 16);
    const uint64_t textOff = elf.size();
    elf.insert(elf.end(), encoded.textBytes.begin(), encoded.textBytes.end());

    padToAlign(elf, 8);
    const uint64_t rodataOff = elf.size();
    elf.insert(elf.end(), encoded.rodataBytes.begin(), encoded.rodataBytes.end());

    padToAlign(elf, 8);
    const uint64_t dataOff = elf.size();
    elf.insert(elf.end(), encoded.dataBytes.begin(), encoded.dataBytes.end());

    const uint64_t bssOff = dataOff + encoded.dataBytes.size();

    padToAlign(elf, 8);
    const uint64_t relaOff = elf.size();
    elf.insert(elf.end(), relatext.begin(), relatext.end());

    padToAlign(elf, 8);
    const uint64_t symOff = elf.size();
    elf.insert(elf.end(), symtab.begin(), symtab.end());

    const uint64_t strOff = elf.size();
    elf.insert(elf.end(), strtab.begin(), strtab.end());

    const uint64_t shstrOff = elf.size();
    elf.insert(elf.end(), shstrtab.begin(), shstrtab.end());

    padToAlign(elf, 8);
    const uint64_t shoff = elf.size();

    // [0] Null, [1] .text, [2] .rodata, [3] .data, [4] .bss, [5] .rela.text, [6] .symtab, [7] .strtab, [8] .note.GNU-stack, [9] .shstrtab
    writeShdr(elf, 0, kShtNull, 0, 0, 0, 0, 0, 0, 0);
    writeShdr(elf, shTextName, kShtProgbits, kShfAlloc | kShfExecInstr, textOff, encoded.textBytes.size(), 0, 0, 16, 0);
    writeShdr(elf, shRodataName, kShtProgbits, kShfAlloc, rodataOff, encoded.rodataBytes.size(), 0, 0, 8, 0);
    writeShdr(elf, shDataName, kShtProgbits, kShfAlloc | kShfWrite, dataOff, encoded.dataBytes.size(), 0, 0, 8, 0);
    writeShdr(elf, shBssName, kShtNobits, kShfAlloc | kShfWrite, bssOff, encoded.bssSizeBytes, 0, 0, 8, 0);
    writeShdr(elf, shRelaName, kShtRela, 0, relaOff, relatext.size(), 6, 1, 8, 24);
    writeShdr(elf, shSymName, kShtSymtab, 0, symOff, symtab.size(), 7, firstGlobalIndex, 8, 24);
    writeShdr(elf, shStrName, kShtStrtab, 0, strOff, strtab.size(), 0, 0, 1, 0);
    writeShdr(elf, shGnuStackName, kShtProgbits, 0, shstrOff, 0, 0, 0, 1, 0);
    writeShdr(elf, shShstrName, kShtStrtab, 0, shstrOff, shstrtab.size(), 0, 0, 1, 0);

    std::vector<uint8_t> hdr;
    hdr.reserve(64);
    writeElfHeader(hdr, kElfTypeRel, 0, 0, shoff, 0, 10, 9);
    std::memcpy(elf.data(), hdr.data(), 64);

    return elf;
}

std::vector<uint8_t> ELF64Writer::writeExecutable(const EncodedModule& encoded, std::string_view entrySymbol)
{
    const auto entryIt = encoded.symbolOffsets.find(std::string(entrySymbol));
    if (entryIt == encoded.symbolOffsets.end()) {
        return { };
    }

    constexpr uint64_t kBaseVaddr = 0x400000u;
    constexpr uint64_t kStartOffset = 0x80u;
    constexpr uint64_t kTextOffset = 0x90u;

    const uint64_t afterText = kTextOffset + encoded.textBytes.size();
    const uint64_t rodataOff = (afterText + 7u) & ~7u;
    const uint64_t afterRodata = rodataOff + encoded.rodataBytes.size();
    const uint64_t dataOff = (afterRodata + 7u) & ~7u;
    const uint64_t filesz = dataOff + encoded.dataBytes.size();
    const uint64_t bssOff = (filesz + 7u) & ~7u;
    const uint64_t memsz = bssOff + encoded.bssSizeBytes;

    std::unordered_map<std::string, uint64_t> localOffsets = encoded.symbolOffsets;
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

    for (const X64Relocation& rel : encoded.relocations) {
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

    elf.insert(elf.end(), encoded.textBytes.begin(), encoded.textBytes.end());
    while (elf.size() < rodataOff) {
        elf.push_back(0u);
    }
    elf.insert(elf.end(), encoded.rodataBytes.begin(), encoded.rodataBytes.end());
    while (elf.size() < dataOff) {
        elf.push_back(0u);
    }
    elf.insert(elf.end(), encoded.dataBytes.begin(), encoded.dataBytes.end());

    // Patch resolved intra-module PC32 and PLT32 relocations directly in the executable image.
    for (const X64Relocation& rel : encoded.relocations) {
        const uint64_t patchFileOff = kTextOffset + rel.offsetInText;
        const uint64_t targetFileOff = localOffsets[rel.symbolName];
        const int64_t disp = static_cast<int64_t>(targetFileOff) - static_cast<int64_t>(patchFileOff + 4u);
        patchLE32(elf, static_cast<size_t>(patchFileOff), static_cast<int32_t>(disp));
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

    const uint16_t wantType = (expectedKind == ELFOutputKind::RelocatableObject) ? kElfTypeRel : kElfTypeExec;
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
    } else {
        const uint64_t eEntry = readLE<uint64_t>(elfBytes, 24);
        const uint64_t ePhoff = readLE<uint64_t>(elfBytes, 32);
        const uint16_t ePhentsize = readLE<uint16_t>(elfBytes, 54);
        const uint16_t ePhnum = readLE<uint16_t>(elfBytes, 56);
        if (eEntry == 0 || ePhnum == 0 || ePhentsize != 56 || (ePhoff + static_cast<uint64_t>(ePhnum) * 56u) > elfBytes.size()) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Invalid ELF64 program header table");
            return false;
        }
    }

    return true;
}

} // namespace compiler
