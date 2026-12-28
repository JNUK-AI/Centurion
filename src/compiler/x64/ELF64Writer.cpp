/**
 * @file ELF64Writer.cpp
 * @brief ELF64 relocatable object and static executable emitter and structural validator.
 */
#include "ELF64Internal.hpp"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

/// @cond INTERNAL
namespace compiler::x64 {

namespace {

/**
 * @brief Merge COMDAT .text sections into the static executable text image.
 * @param ctx Static executable emission context.
 */
void mergeComdatText(ExecWriteContext& ctx)
{
    for (const EncodedComdatSection& cs : ctx.encoded.comdatSections) {
        if ((cs.section != X64Section::Text) || cs.bytes.empty() || ctx.symOffsets.contains(cs.groupSymbol)) {
            continue;
        }
        padTo16Nop(ctx.textBytes);
        const uint64_t baseOff         = ctx.textBytes.size();
        ctx.symOffsets[cs.groupSymbol] = baseOff;
        ctx.textBytes.insert(ctx.textBytes.end(), cs.bytes.begin(), cs.bytes.end());
        for (const X64Relocation& crel : cs.textRelocations) {
            X64Relocation shifted = crel;
            shifted.offsetInText += baseOff;
            ctx.allRelocs.push_back(std::move(shifted));
        }
    }
}

/**
 * @brief Append minimal sovereign mmap/munmap stubs for _Znwm and _ZdlPv if referenced.
 * @param ctx Static executable emission context.
 */
void appendExecAllocStubs(ExecWriteContext& ctx)
{
    if (ctx.victoriosTarget) {
        // VictoriOS uses VmMap/VmUnmap rather than Linux SYS_mmap (9) / SYS_munmap (11).
        return;
    }
    bool needNew    = false;
    bool needDelete = false;
    for (const X64Relocation& rel : ctx.allRelocs) {
        if ((rel.symbolName == "_Znwm") && !ctx.symOffsets.contains("_Znwm")) {
            needNew = true;
        } else if ((rel.symbolName == "_ZdlPv") && !ctx.symOffsets.contains("_ZdlPv")) {
            needDelete = true;
        }
        // No action required for remaining cases.
    }
    if (needNew) {
        padTo16Nop(ctx.textBytes);
        ctx.symOffsets["_Znwm"] = ctx.textBytes.size();
        // [System V AMD64 ABI] Minimal sovereign mmap-backed ::operator new(size_t) for StaticExecutable.
        const uint8_t newStub[] = { 0x48u, 0x8Du, 0x77u, 0x10u, 0x56u, 0x31u, 0xFFu, 0xBAu, 0x03u, 0x00u, 0x00u, 0x00u,
            0x41u, 0xBAu, 0x22u, 0x00u, 0x00u, 0x00u, 0x49u, 0xC7u, 0xC0u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x45u, 0x31u,
            0xC9u, 0xB8u, 0x09u, 0x00u, 0x00u, 0x00u, 0x0Fu, 0x05u, 0x5Eu, 0x48u, 0x85u, 0xC0u, 0x78u, 0x08u, 0x48u,
            0x89u, 0x30u, 0x48u, 0x83u, 0xC0u, 0x10u, 0xC3u, 0x31u, 0xC0u, 0xC3u };
        ctx.textBytes.insert(ctx.textBytes.end(), std::begin(newStub), std::end(newStub));
    }
    if (needDelete) {
        padTo16Nop(ctx.textBytes);
        ctx.symOffsets["_ZdlPv"] = ctx.textBytes.size();
        // [System V AMD64 ABI] Minimal sovereign munmap-backed ::operator delete(void*) for StaticExecutable.
        const uint8_t delStub[] = { 0x48u, 0x85u, 0xFFu, 0x74u, 0x0Eu, 0x48u, 0x83u, 0xEFu, 0x10u, 0x48u, 0x8Bu, 0x37u,
            0xB8u, 0x0Bu, 0x00u, 0x00u, 0x00u, 0x0Fu, 0x05u, 0xC3u };
        ctx.textBytes.insert(ctx.textBytes.end(), std::begin(delStub), std::end(delStub));
    }
}

/**
 * @brief Compute section offsets and segment sizes for a static executable layout.
 * @param ctx Static executable emission context.
 */
void computeExecSegmentOffsets(ExecWriteContext& ctx)
{
    ctx.layout  = ELF64Writer::computeStaticExecLayout(ctx.textBytes.size(), ctx.encoded.rodataBytes.size(),
         ctx.encoded.dataBytes.size(), ctx.encoded.bssSizeBytes, ctx.victoriosTarget);
    ctx.dataOff = ctx.layout.hasRwSegment ? (ctx.layout.rwVaddr - kExecBaseVaddr) : ctx.layout.roEnd;
}

/**
 * @brief Check whether every text, .rodata, and .data relocation resolves locally.
 * @param ctx Static executable emission context.
 * @return True when all relocation symbols are present in ctx.localOffsets.
 */
bool allExecRelocsResolved(const ExecWriteContext& ctx)
{
    for (const X64Relocation& rel : ctx.allRelocs) {
        if (!ctx.localOffsets.contains(rel.symbolName)) {
            return false;
        }
    }
    for (const X64DataRelocEntry& rel : ctx.encoded.rodataRelocations) {
        if (!ctx.localOffsets.contains(rel.symbolName)) {
            return false;
        }
    }
    for (const X64DataRelocEntry& rel : ctx.encoded.dataRelocations) {
        if (!ctx.localOffsets.contains(rel.symbolName)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Compute section file offsets and resolve intra-module symbol offsets.
 * @param ctx Static executable emission context.
 * @return True if every relocation target resolved within the module.
 */
bool resolveExecLayout(ExecWriteContext& ctx)
{
    computeExecSegmentOffsets(ctx);
    ctx.localOffsets = ctx.symOffsets;
    for (std::pair<const std::string, uint64_t>& kv : ctx.localOffsets) {
        kv.second += kExecTextOffset;
    }
    for (const EncodedGlobal& g : ctx.encoded.globals) {
        if (g.section == X64Section::Rodata) {
            ctx.localOffsets[g.symbolName] = ctx.layout.rodataOff + g.sectionOffset;
        } else if (g.section == X64Section::Data) {
            ctx.localOffsets[g.symbolName] = ctx.dataOff + g.sectionOffset;
        } else if (g.section == X64Section::Bss) {
            ctx.localOffsets[g.symbolName] = ctx.layout.bssOff + g.sectionOffset;
        }
        // No action required for remaining cases.
    }
    return allExecRelocsResolved(ctx);
}

/**
 * @brief Patch resolved text, .rodata, and .data relocations in a static executable image.
 * @param elf Output ELF byte buffer.
 * @param ctx Static executable emission context.
 */
void patchExecRelocations(std::vector<uint8_t>& elf, ExecWriteContext& ctx)
{
    for (const X64Relocation& rel : ctx.allRelocs) {
        const uint64_t patchFileOff  = kExecTextOffset + rel.offsetInText;
        const uint64_t targetFileOff = ctx.localOffsets[rel.symbolName];
        const int64_t disp           = static_cast<int64_t>(targetFileOff) - static_cast<int64_t>(patchFileOff + 4u);
        patchLE32(elf, static_cast<size_t>(patchFileOff), static_cast<int32_t>(disp));
    }
    for (const X64DataRelocEntry& rel : ctx.encoded.rodataRelocations) {
        const uint64_t targetVaddr
            = kExecBaseVaddr + ctx.localOffsets[rel.symbolName] + static_cast<uint64_t>(rel.addend);
        patchLE64(elf, static_cast<size_t>(ctx.layout.rodataOff + rel.offsetInRodata), targetVaddr);
    }
    for (const X64DataRelocEntry& rel : ctx.encoded.dataRelocations) {
        const uint64_t targetVaddr
            = kExecBaseVaddr + ctx.localOffsets[rel.symbolName] + static_cast<uint64_t>(rel.addend);
        patchLE64(elf, static_cast<size_t>(ctx.layout.rwOffset + rel.offsetInRodata), targetVaddr);
    }
}

/**
 * @brief Parameters describing one PT_LOAD segment in a static executable.
 */
struct ExecPhdrSpec {
    uint32_t flags { 0u };
    uint64_t offset { 0u };
    uint64_t vaddr { 0u };
    uint64_t filesz { 0u };
    uint64_t memsz { 0u };
};

/**
 * @brief Append one PT_LOAD program header entry for a static executable.
 * @param elf Output ELF byte buffer.
 * @param spec Segment flags, offset, virtual address, and sizes.
 */
void appendExecPhdr(std::vector<uint8_t>& elf, const ExecPhdrSpec& spec)
{
    appendLE<uint32_t>(elf, kPtLoad);
    appendLE<uint32_t>(elf, spec.flags);
    appendLE<uint64_t>(elf, spec.offset);
    appendLE<uint64_t>(elf, spec.vaddr);
    appendLE<uint64_t>(elf, spec.vaddr);
    appendLE<uint64_t>(elf, spec.filesz);
    appendLE<uint64_t>(elf, spec.memsz);
    appendLE<uint64_t>(elf, 0x1000u);
}

/**
 * @brief Emit headers, _start stub, section payloads, and patch relocations.
 * @param ctx Static executable emission context.
 * @return Complete static executable ELF64 image.
 */
std::vector<uint8_t> assembleExecBytes(ExecWriteContext& ctx)
{
    std::vector<uint8_t> elf;
    elf.reserve(ctx.layout.fileSize);

    const uint16_t phnum = ctx.layout.hasRwSegment ? static_cast<uint16_t>(2u) : static_cast<uint16_t>(1u);
    writeElfHeader(elf, ElfHeaderParams { kElfTypeExec, kExecBaseVaddr + kExecStartOff, 64u, 0u, phnum, 0u, 0u });
    appendExecPhdr(elf, ExecPhdrSpec { ctx.layout.rxFlags, 0u, kExecBaseVaddr, ctx.layout.roEnd, ctx.layout.roEnd });
    if (ctx.layout.hasRwSegment) {
        appendExecPhdr(elf,
            ExecPhdrSpec {
                ctx.layout.rwFlags, ctx.layout.rwOffset, ctx.layout.rwVaddr, ctx.layout.rwFilesz, ctx.layout.rwMemsz });
    }

    while (elf.size() < kExecStartOff) {
        elf.push_back(0x90u);
    }
    // _start stub at 0x4000C0: call main; mov edi, eax; mov eax, <exit_sysno>; syscall.
    const int64_t callTarget = static_cast<int64_t>(kExecTextOffset + ctx.entryOffset);
    const int64_t callNextIp = static_cast<int64_t>(kExecStartOff + 5u);
    elf.push_back(0xE8u);
    appendLE<int32_t>(elf, static_cast<int32_t>(callTarget - callNextIp));
    elf.push_back(0x89u);
    elf.push_back(0xC7u);
    elf.push_back(0xB8u);
    appendLE<int32_t>(elf, ctx.layout.exitSysno);
    elf.push_back(0x0Fu);
    elf.push_back(0x05u);

    while (elf.size() < kExecTextOffset) {
        elf.push_back(0x90u);
    }
    elf.insert(elf.end(), ctx.textBytes.begin(), ctx.textBytes.end());
    while (elf.size() < ctx.layout.rodataOff) {
        elf.push_back(0u);
    }
    elf.insert(elf.end(), ctx.encoded.rodataBytes.begin(), ctx.encoded.rodataBytes.end());
    if (ctx.layout.rwFilesz > 0u) {
        while (elf.size() < ctx.layout.rwOffset) {
            elf.push_back(0u);
        }
        elf.insert(elf.end(), ctx.encoded.dataBytes.begin(), ctx.encoded.dataBytes.end());
    }
    patchExecRelocations(elf, ctx);
    return elf;
}

/**
 * @brief Return the expected ELF e_type constant for an ELFOutputKind.
 * @param expectedKind Expected ELF output kind.
 * @return ET_REL, ET_DYN, or ET_EXEC.
 */
uint16_t expectedElfType(ELFOutputKind expectedKind)
{
    if (expectedKind == ELFOutputKind::RelocatableObject) {
        return kElfTypeRel;
    }
    if (expectedKind == ELFOutputKind::SharedLibrary) {
        return kElfTypeDyn;
    }
    return kElfTypeExec;
}

/**
 * @brief Return true when the ELF64 magic, class, endianness, and version bytes are valid.
 * @param elfBytes Raw ELF byte buffer.
 * @return True if the ident prefix matches ELF64 LE v1.
 */
bool hasValidElfIdent(const std::vector<uint8_t>& elfBytes)
{
    const bool magicOk = (elfBytes[0] == 0x7Fu) && (elfBytes[1] == 'E') && (elfBytes[2] == 'L') && (elfBytes[3] == 'F');
    const bool verOk   = (elfBytes[4] == 2u) && (elfBytes[5] == 1u) && (elfBytes[6] == 1u);
    return magicOk && verOk;
}

/**
 * @brief Validate ELF64 magic bytes, class, endianness, machine, and file type.
 * @param elfBytes Raw ELF byte buffer.
 * @param expectedKind Expected ELF output kind.
 * @param diag Diagnostic sink.
 * @return True if header checks pass.
 */
bool validateElfHeader(
    const std::vector<uint8_t>& elfBytes, ELFOutputKind expectedKind, compiler::diag::DiagnosticsEngine& diag)
{
    if (elfBytes.size() < 64u) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "ELF buffer smaller than header");
        return false;
    }
    if (!hasValidElfIdent(elfBytes)) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "Invalid ELF64 little-endian v1 header");
        return false;
    }
    if (readLE<uint16_t>(elfBytes, 18u) != kElfMachineX86_64) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "Unexpected ELF e_machine");
        return false;
    }
    if (readLE<uint16_t>(elfBytes, 16u) != expectedElfType(expectedKind)) {
        diag.emitError(
            compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {}, "Unexpected ELF e_type");
        return false;
    }
    return true;
}

/**
 * @brief Validate one ELF64 section header entry for SHT_GROUP and SHT_INIT_ARRAY rules.
 * @param elfBytes Raw ELF byte buffer.
 * @param shBase Byte offset of the Elf64_Shdr entry.
 * @param eShnum Total section header count.
 * @param diag Diagnostic sink.
 * @return True if the section header entry is valid.
 */
bool validateOneSectionHeader(
    const std::vector<uint8_t>& elfBytes, size_t shBase, uint16_t eShnum, compiler::diag::DiagnosticsEngine& diag)
{
    const uint32_t shType    = readLE<uint32_t>(elfBytes, shBase + 4u);
    const uint64_t shOff     = readLE<uint64_t>(elfBytes, shBase + 24u);
    const uint64_t shSize    = readLE<uint64_t>(elfBytes, shBase + 32u);
    const uint32_t shLink    = readLE<uint32_t>(elfBytes, shBase + 40u);
    const uint64_t shEntsize = readLE<uint64_t>(elfBytes, shBase + 56u);
    if ((shType == kShtGroup)
        && ((shEntsize != 4u) || (shLink >= eShnum) || (shSize < 8u) || ((shOff + shSize) > elfBytes.size()))) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "Invalid ELF64 SHT_GROUP section");
        return false;
    }
    if ((shType == kShtInitArray)
        && ((shEntsize != 8u) || ((shSize % 8u) != 0u) || ((shOff + shSize) > elfBytes.size()))) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "Invalid ELF64 SHT_INIT_ARRAY section");
        return false;
    }
    return true;
}

/**
 * @brief Validate ELF64 section headers for a relocatable object file.
 * @param elfBytes Raw ELF byte buffer.
 * @param diag Diagnostic sink.
 * @return True if section header checks pass.
 */
bool validateSectionHeaders(const std::vector<uint8_t>& elfBytes, compiler::diag::DiagnosticsEngine& diag)
{
    const uint64_t eShoff     = readLE<uint64_t>(elfBytes, 40u);
    const uint16_t eShentsize = readLE<uint16_t>(elfBytes, 58u);
    const uint16_t eShnum     = readLE<uint16_t>(elfBytes, 60u);
    if ((eShnum == 0u) || (eShentsize != 64u) || ((eShoff + static_cast<uint64_t>(eShnum) * 64u) > elfBytes.size())) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "Invalid ELF64 section header table");
        return false;
    }
    for (uint16_t si = 0u; si < eShnum; ++si) {
        const size_t shBase = static_cast<size_t>(eShoff) + static_cast<size_t>(si) * 64u;
        if (!validateOneSectionHeader(elfBytes, shBase, eShnum, diag)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Validate ELF64 program headers for an executable or shared object file.
 * @param elfBytes Raw ELF byte buffer.
 * @param expectedKind Expected ELF output kind.
 * @param diag Diagnostic sink.
 * @return True if program header checks pass.
 */
bool validateProgramHeaders(
    const std::vector<uint8_t>& elfBytes, ELFOutputKind expectedKind, compiler::diag::DiagnosticsEngine& diag)
{
    const uint64_t eEntry     = readLE<uint64_t>(elfBytes, 24u);
    const uint64_t ePhoff     = readLE<uint64_t>(elfBytes, 32u);
    const uint16_t ePhentsize = readLE<uint16_t>(elfBytes, 54u);
    const uint16_t ePhnum     = readLE<uint16_t>(elfBytes, 56u);
    const bool needEntry      = (expectedKind == ELFOutputKind::StaticExecutable);
    if ((needEntry && (eEntry == 0u)) || (ePhnum == 0u) || (ePhentsize != 56u)
        || ((ePhoff + static_cast<uint64_t>(ePhnum) * 56u) > elfBytes.size())) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "Invalid ELF64 program header table");
        return false;
    }
    return true;
}

} // namespace

void writeElfHeader(std::vector<uint8_t>& out, const ElfHeaderParams& params)
{
    // [ELF64 Specification §1.2] 64-byte Elf64_Ehdr.
    out.push_back(0x7Fu);
    out.push_back(static_cast<uint8_t>('E'));
    out.push_back(static_cast<uint8_t>('L'));
    out.push_back(static_cast<uint8_t>('F'));
    out.push_back(2u); // ELFCLASS64
    out.push_back(1u); // ELFDATA2LSB
    out.push_back(1u); // EV_CURRENT
    out.push_back(0u); // ELFOSABI_NONE
    for (int i = 0; i < 8; ++i) {
        out.push_back(0u);
    }
    appendLE<uint16_t>(out, params.type);
    appendLE<uint16_t>(out, kElfMachineX86_64);
    appendLE<uint32_t>(out, 1u);
    appendLE<uint64_t>(out, params.entry);
    appendLE<uint64_t>(out, params.phoff);
    appendLE<uint64_t>(out, params.shoff);
    appendLE<uint32_t>(out, 0u);
    appendLE<uint16_t>(out, 64u);
    appendLE<uint16_t>(out, static_cast<uint16_t>(params.phnum > 0u ? 56u : 0u));
    appendLE<uint16_t>(out, params.phnum);
    appendLE<uint16_t>(out, static_cast<uint16_t>(params.shnum > 0u ? 64u : 0u));
    appendLE<uint16_t>(out, params.shnum);
    appendLE<uint16_t>(out, params.shstrndx);
}

void writeShdr(std::vector<uint8_t>& out, const ShdrParams& params)
{
    appendLE<uint32_t>(out, params.name);
    appendLE<uint32_t>(out, params.type);
    appendLE<uint64_t>(out, params.flags);
    appendLE<uint64_t>(out, 0u); // sh_addr
    appendLE<uint64_t>(out, params.offset);
    appendLE<uint64_t>(out, params.size);
    appendLE<uint32_t>(out, params.link);
    appendLE<uint32_t>(out, params.info);
    appendLE<uint64_t>(out, params.align);
    appendLE<uint64_t>(out, params.entsize);
}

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
    default:
        break;
    }
    return 2u;
}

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

void appendULEB128(std::vector<uint8_t>& out, uint64_t val)
{
    do {
        uint8_t byte = static_cast<uint8_t>(val & 0x7Fu);
        val >>= 7u;
        if (val != 0u) {
            byte |= 0x80u;
        }
        out.push_back(byte);
    } while (val != 0u);
}

void appendSLEB128(std::vector<uint8_t>& out, int64_t val)
{
    bool more = true;
    while (more) {
        const uint64_t uval = static_cast<uint64_t>(val);
        uint8_t byte        = static_cast<uint8_t>(uval & static_cast<uint64_t>(0x7Fu));
        if (val >= 0) {
            val = static_cast<int64_t>(uval >> 7u);
        } else {
            val = static_cast<int64_t>((uval >> 7u) | (~0ull << 57u));
        }
        if (((val == 0) && ((byte & 0x40u) == 0u)) || ((val == -1) && ((byte & 0x40u) != 0u))) {
            more = false;
        } else {
            byte |= 0x80u;
        }
        out.push_back(byte);
    }
}

std::vector<uint8_t> ELF64Writer::writeObject(const EncodedModule& encoded)
{
    // [ELF64 Specification §1.2] Emit relocatable ELF64 object compatible with ld.lld kernel linker scripts.
    // @satisfies REQ-CPP23-4.1-05-L02
    // @satisfies REQ-CPP23-4.1-06-L02
    // @satisfies REQ-CPP23-4.1-07-L02
    ObjectWriteContext ctx { encoded };
    initBaseSections(ctx);
    scanEhInfo(ctx);
    emitEhInitStub(ctx);
    planComdatSections(ctx);
    emitSpecialLocalSymbols(ctx);
    emitLocalNamedSymbols(ctx);
    emitDefinedGlobalSymbols(ctx);
    emitUndefSymbols(ctx);
    buildRegularGccExceptTable(ctx);
    buildEhFrame(ctx);
    appendMiddleSections(ctx);
    appendDwRefAndCoreRelas(ctx);
    appendDebugInfoSections(ctx);
    appendTailSections(ctx);
    return assembleObjectBytes(ctx);
}

std::vector<uint8_t> ELF64Writer::writeExecutable(
    const EncodedModule& encoded, std::string_view entrySymbol, bool victoriosTarget)
{
    // @satisfies REQ-CPP23-4.1-08-L02
    const decltype((encoded.symbolOffsets).end()) entryIt = encoded.symbolOffsets.find(std::string(entrySymbol));
    if (entryIt == encoded.symbolOffsets.end()) {
        return {};
    }

    ExecWriteContext ctx { encoded };
    ctx.entryOffset     = entryIt->second;
    ctx.textBytes       = encoded.textBytes;
    ctx.symOffsets      = encoded.symbolOffsets;
    ctx.allRelocs       = encoded.relocations;
    ctx.victoriosTarget = victoriosTarget;
    mergeComdatText(ctx);
    appendExecAllocStubs(ctx);
    if (!resolveExecLayout(ctx)) {
        return {};
    }
    return assembleExecBytes(ctx);
}

bool ELF64Writer::writeToFile(std::string_view path, const std::vector<uint8_t>& bytes, bool executable)
{
    std::ofstream out(std::string(path), std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out.write(
        static_cast<const char*>(static_cast<const void*>(bytes.data())), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) {
        return false;
    }

    if (executable) {
        std::error_code ec;
        std::filesystem::permissions(std::string(path),
            std::filesystem::perms::owner_all | std::filesystem::perms::group_read | std::filesystem::perms::group_exec
                | std::filesystem::perms::others_read | std::filesystem::perms::others_exec,
            std::filesystem::perm_options::replace, ec);
        if (ec) {
            return false;
        }
    }
    return true;
}

uint8_t encodeSymbolVisibility(bool isHidden)
{
    // @satisfies REQ-ELF-4.4-01-L03
    return isHidden ? static_cast<uint8_t>(2u) : static_cast<uint8_t>(0u);
}

bool ELFValidator::validate(
    const std::vector<uint8_t>& elfBytes, ELFOutputKind expectedKind, compiler::diag::DiagnosticsEngine& diag)
{
    if (!validateElfHeader(elfBytes, expectedKind, diag)) {
        return false;
    }
    if (expectedKind == ELFOutputKind::RelocatableObject) {
        return validateSectionHeaders(elfBytes, diag);
    }
    return validateProgramHeaders(elfBytes, expectedKind, diag);
}

} // namespace compiler::x64
/// @endcond
