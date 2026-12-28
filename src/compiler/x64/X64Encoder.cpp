/**
 * @file X64Encoder.cpp
 * @brief Native x86-64 module encoder orchestration, section packing, LSDA, and fixup resolution.
 */
#include "X64EncoderInternal.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

/// @cond INTERNAL
namespace compiler::x64 {

namespace {

/**
 * @brief Align a byte buffer size up to a power-of-two boundary with zero bytes.
 * @param buf Byte vector to pad.
 * @param align Alignment requirement in bytes.
 */
void padBufferTo(std::vector<uint8_t>& buf, uint64_t align)
{
    const uint64_t a = align == 0 ? 1u : align;
    while ((buf.size() % a) != 0u) {
        buf.push_back(0u);
    }
}

/**
 * @brief Append global payload bytes and adjusted relocations into a target section buffer.
 * @param dst Destination section byte vector.
 * @param dstRelocs Destination relocation vector.
 * @param g Source global descriptor.
 * @param align Alignment in bytes.
 * @return Starting byte offset of the placed global.
 */
uint64_t appendGlobalToSection(
    std::vector<uint8_t>& dst, std::vector<X64DataRelocEntry>& dstRelocs, const X64Global& g, uint64_t align)
{
    const uint64_t size = g.sizeBytes > g.bytes.size() ? g.sizeBytes : g.bytes.size();
    padBufferTo(dst, align);
    const uint64_t off = dst.size();
    dst.insert(dst.end(), g.bytes.begin(), g.bytes.end());
    while (dst.size() < off + size) {
        dst.push_back(0u);
    }
    for (const X64DataReloc& dr : g.relocations) {
        dstRelocs.push_back(X64DataRelocEntry { off + dr.offset, dr.symbolName, dr.addend });
    }
    return off;
}

/**
 * @brief Pack a COMDAT .rodata global into encoded.comdatSections.
 * @param encoded Destination encoded module.
 * @param g Source global descriptor.
 * @param size Padded byte size.
 * @param align Alignment in bytes.
 */
void packComdatRodataGlobal(EncodedModule& encoded, const X64Global& g, uint64_t size, uint64_t align)
{
    EncodedComdatSection cs;
    cs.groupSymbol        = g.symbolName;
    cs.sectionName        = ".rodata." + g.symbolName;
    cs.section            = X64Section::Rodata;
    cs.isWeak             = g.isWeak;
    cs.isHiddenVisibility = g.isHiddenVisibility;
    cs.byteSize           = size;
    cs.alignBytes         = align;
    cs.bytes              = g.bytes;
    while (cs.bytes.size() < size) {
        cs.bytes.push_back(0u);
    }
    for (const X64DataReloc& dr : g.relocations) {
        cs.dataRelocations.push_back(X64DataRelocEntry { dr.offset, dr.symbolName, dr.addend });
    }
    encoded.comdatSections.push_back(std::move(cs));
}

/**
 * @brief Pack one global symbol into its target encoded section or COMDAT buffer.
 * @param encoded Destination encoded module.
 * @param g Source global descriptor.
 */
void packOneGlobal(EncodedModule& encoded, const X64Global& g)
{
    const uint64_t align = g.alignBytes == 0u ? 1u : g.alignBytes;
    const uint64_t size  = g.sizeBytes > g.bytes.size() ? g.sizeBytes : g.bytes.size();
    if (!g.comdatGroup.empty() && (g.section == X64Section::Rodata)) {
        packComdatRodataGlobal(encoded, g, size, align);
        return;
    }
    if (g.section == X64Section::InitArray) {
        appendGlobalToSection(encoded.initArrayBytes, encoded.initArrayRelocations, g, 8u);
        return;
    }

    EncodedGlobal meta { g.symbolName, g.section, 0u, size, align, g.isWeak, g.isLocal, g.isHiddenVisibility };
    if (g.section == X64Section::Rodata) {
        meta.sectionOffset = appendGlobalToSection(encoded.rodataBytes, encoded.rodataRelocations, g, align);
    } else if (g.section == X64Section::Data) {
        meta.sectionOffset = appendGlobalToSection(encoded.dataBytes, encoded.dataRelocations, g, align);
    } else if (g.section == X64Section::Bss) {
        encoded.bssSizeBytes = (encoded.bssSizeBytes + align - 1u) & ~(align - 1u);
        meta.sectionOffset   = encoded.bssSizeBytes;
        encoded.bssSizeBytes += size;
    } else if (g.section == X64Section::TData) {
        std::vector<X64DataRelocEntry> unusedRelocs;
        meta.sectionOffset = appendGlobalToSection(encoded.tdataBytes, unusedRelocs, g, align);
    } else if (g.section == X64Section::TBss) {
        encoded.tbssSizeBytes = (encoded.tbssSizeBytes + align - 1u) & ~(align - 1u);
        meta.sectionOffset    = encoded.tbssSizeBytes;
        encoded.tbssSizeBytes += size;
    }
    // No action required for remaining cases.
    encoded.globals.push_back(std::move(meta));
}

/**
 * @brief Encode one X64Instruction into ctx.out.
 * @param inst MIR instruction to encode.
 * @param ctx Encoding context.
 */
void encodeInstruction(const X64Instruction& inst, EncodeCtx& ctx)
{
    if (tryEmitFixedInst(inst.mnemonic, ctx.out)) {
        return;
    }
    if (inst.mnemonic == X64Mnemonic::Mov) {
        encodeMov(inst, ctx);
        return;
    }
    if (tryEmitSymbolAndBranch(inst, ctx) || tryEmitAlu(inst, ctx.out) || tryEmitGprMisc(inst, ctx.out)
        || tryEmitExtAndCmp(inst, ctx.out) || tryEmitSysAndX87Mem(inst, ctx.out) || tryEmitAtomicAndTls(inst, ctx)
        || tryEmitSseMov(inst, ctx) || tryEmitSseOps(inst, ctx.out)) {
        return;
    }
}

/**
 * @brief Encode a vector of MIR instructions sequentially into ctx.out.
 * @param insts Source MIR instruction list.
 * @param ctx Encoding context.
 */
void encodeInstList(const std::vector<X64Instruction>& insts, EncodeCtx& ctx)
{
    for (const X64Instruction& inst : insts) {
        encodeInstruction(inst, ctx);
    }
}

/**
 * @brief Build sorted EncodedLSDA call-site records from MIR call sites.
 * @param xcsList MIR call-site records.
 * @param lblMap Resolved label byte offsets.
 * @param fnStart Starting byte offset of the function inside its section.
 * @param lsda Destination EncodedLSDA structure.
 */
void populateLsda(const std::vector<X64CallSite>& xcsList, const std::unordered_map<std::string, uint64_t>& lblMap,
    uint64_t fnStart, EncodedLSDA& lsda)
{
    for (const X64CallSite& xcs : xcsList) {
        const decltype((lblMap).end()) sbIt = lblMap.find(xcs.startLabel);
        const decltype((lblMap).end()) seIt = lblMap.find(xcs.endLabel);
        if ((sbIt == lblMap.end()) || (seIt == lblMap.end())) {
            continue;
        }
        uint64_t lpad = 0u;
        if (!xcs.landingPadLabel.empty()) {
            const decltype((lblMap).end()) lpIt = lblMap.find(xcs.landingPadLabel);
            if (lpIt == lblMap.end()) {
                continue;
            }
            lpad = lpIt->second - fnStart;
        }
        EncodedCallSite ecs { sbIt->second - fnStart, seIt->second - sbIt->second, lpad, xcs.actions };
        for (const X64CatchAction& act : xcs.actions) {
            if (!act.isCleanup && (act.ttypeIndex > 0u)) {
                if (lsda.typeTable.size() < act.ttypeIndex) {
                    lsda.typeTable.resize(act.ttypeIndex);
                }
                lsda.typeTable[act.ttypeIndex - 1u] = act.rttiSym;
            }
        }
        lsda.callSites.push_back(std::move(ecs));
    }
    std::sort(lsda.callSites.begin(), lsda.callSites.end(),
        [](const EncodedCallSite& a, const EncodedCallSite& b) { return a.csStart < b.csStart; });
}

/**
 * @brief Resolve local branch and external relocations for a standalone COMDAT section.
 * @param fixups Pending fixups emitted for the section.
 * @param lblMap Local label byte offsets.
 * @param cs Target COMDAT section descriptor.
 * @param diag Diagnostic sink.
 */
void resolveComdatFixups(const std::vector<PendingFixup>& fixups,
    const std::unordered_map<std::string, uint64_t>& lblMap, EncodedComdatSection& cs,
    compiler::diag::DiagnosticsEngine& diag)
{
    for (const PendingFixup& fixup : fixups) {
        if (fixup.isLocalLabel) {
            const decltype((lblMap).end()) it = lblMap.find(fixup.target);
            if (it == lblMap.end()) {
                diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
                    "Undefined MIR branch label");
                continue;
            }
            const int64_t rel = static_cast<int64_t>(it->second) - static_cast<int64_t>(fixup.rel32Offset + 4u);
            patchLE32(cs.bytes, fixup.rel32Offset, static_cast<int32_t>(rel));
        } else {
            const int64_t relAddend = (fixup.relocKind == RelocationKind::Tpoff32) ? 0 : -4;
            cs.textRelocations.push_back(X64Relocation { fixup.rel32Offset, fixup.target, fixup.relocKind, relAddend });
        }
    }
}

/**
 * @brief Resolve internal branches, intra-module calls, and external relocations for .text.
 * @param fixups Pending fixups emitted across regular functions.
 * @param lblMap Global local-label byte offsets.
 * @param encoded Target encoded module.
 * @param diag Diagnostic sink.
 */
void resolveModuleFixups(const std::vector<PendingFixup>& fixups,
    const std::unordered_map<std::string, uint64_t>& lblMap, EncodedModule& encoded,
    compiler::diag::DiagnosticsEngine& diag)
{
    for (const PendingFixup& fixup : fixups) {
        if (fixup.isLocalLabel) {
            const decltype((lblMap).end()) it = lblMap.find(fixup.target);
            if (it == lblMap.end()) {
                diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
                    "Undefined MIR branch label");
                continue;
            }
            const int64_t rel = static_cast<int64_t>(it->second) - static_cast<int64_t>(fixup.rel32Offset + 4u);
            patchLE32(encoded.textBytes, fixup.rel32Offset, static_cast<int32_t>(rel));
            continue;
        }
        const decltype((encoded.symbolOffsets).end()) symIt = encoded.symbolOffsets.find(fixup.target);
        if ((symIt != encoded.symbolOffsets.end()) && (fixup.relocKind != RelocationKind::GotPcRel)
            && (fixup.relocKind != RelocationKind::Tpoff32)) {
            const int64_t rel = static_cast<int64_t>(symIt->second) - static_cast<int64_t>(fixup.rel32Offset + 4u);
            patchLE32(encoded.textBytes, fixup.rel32Offset, static_cast<int32_t>(rel));
        } else {
            const int64_t relAddend = (fixup.relocKind == RelocationKind::Tpoff32) ? 0 : -4;
            encoded.relocations.push_back(
                X64Relocation { fixup.rel32Offset, fixup.target, fixup.relocKind, relAddend });
        }
    }
}

/**
 * @brief Encode a COMDAT or -ffunction-sections function into its own section entry.
 * @param fn Source MIR function.
 * @param encoded Target encoded module.
 * @param diag Diagnostic sink.
 */
void encodeComdatFunction(const X64Function& fn, EncodedModule& encoded, compiler::diag::DiagnosticsEngine& diag)
{
    EncodedComdatSection cs;
    cs.groupSymbol        = fn.symbolName;
    cs.sectionName        = ".text." + fn.symbolName;
    cs.section            = X64Section::Text;
    cs.isWeak             = fn.isWeak;
    cs.isComdat           = !fn.comdatGroup.empty();
    cs.isLocal            = fn.isLocal;
    cs.isHiddenVisibility = fn.isHiddenVisibility;
    cs.alignBytes         = 16u;
    std::unordered_map<std::string, uint64_t> localLbls;
    std::vector<PendingFixup> localFixups;
    EncodeCtx ctx { cs.bytes, localLbls, localFixups, diag };
    encodeInstList(fn.instructions, ctx);
    cs.byteSize = cs.bytes.size();
    populateLsda(fn.callSites, localLbls, 0u, cs.lsda);
    resolveComdatFixups(localFixups, localLbls, cs, diag);
    encoded.comdatSections.push_back(std::move(cs));
}

} // namespace

void emitMemModRM(std::vector<uint8_t>& out, uint8_t regField, X64Register base, int64_t disp)
{
    // [Intel SDM Vol. 2A §2.1.5] RBP/R13 require disp8/disp32; RSP/R12 require SIB 0x24.
    const uint8_t base3 = regCode(base);
    uint8_t mod         = 0;
    if ((disp == 0) && (base3 != 5u)) {
        mod = 0;
    } else if ((disp >= -128) && (disp <= 127)) {
        mod = 1;
    } else {
        mod = 2;
    }

    out.push_back(makeModRM(mod, regField, base3));
    if (base3 == 4u) {
        out.push_back(0x24u);
    }
    if (mod == 1) {
        out.push_back(static_cast<uint8_t>(static_cast<int8_t>(disp)));
    } else if (mod == 2) {
        appendLE<int32_t>(out, static_cast<int32_t>(disp));
    }
    // No action required for remaining cases.
}

uint8_t condCode(X64Condition cond)
{
    static const std::array<uint8_t, 12> kCondTable = { {
        0x04u, // Equal
        0x05u, // NotEqual
        0x0Cu, // Less
        0x0Eu, // LessEqual
        0x0Fu, // Greater
        0x0Du, // GreaterEqual
        0x02u, // Below
        0x06u, // BelowEqual
        0x07u, // Above
        0x03u, // AboveEqual
        0x0Au, // Parity
        0x0Bu, // NotParity
    } };
    const size_t idx                                = static_cast<size_t>(cond);
    return (idx < kCondTable.size()) ? kCondTable[idx] : static_cast<uint8_t>(0x04u);
}

EncodedModule X64Encoder::encode(const X64Module& mir, compiler::diag::DiagnosticsEngine& diag)
{
    EncodedModule encoded;
    encoded.weakUndefSymbols = mir.weakUndefSymbols;
    std::unordered_map<std::string, uint64_t> labelOffsets;
    std::vector<PendingFixup> fixups;

    for (const X64Global& g : mir.globals) {
        packOneGlobal(encoded, g);
    }

    for (const X64Function& fn : mir.functions) {
        if (!fn.hasBody) {
            EncodedFunction fnMeta;
            fnMeta.symbolName         = fn.symbolName;
            fnMeta.hasBody            = false;
            fnMeta.isWeak             = fn.isWeak;
            fnMeta.isHiddenVisibility = fn.isHiddenVisibility;
            encoded.functions.push_back(std::move(fnMeta));
            continue;
        }
        if (!fn.comdatGroup.empty() || (mir.functionSections && (fn.symbolName != "__centurion_global_init"))) {
            encodeComdatFunction(fn, encoded, diag);
            continue;
        }

        EncodedFunction fnMeta;
        fnMeta.symbolName         = fn.symbolName;
        fnMeta.hasBody            = true;
        fnMeta.isLocal            = fn.isLocal;
        fnMeta.isHiddenVisibility = fn.isHiddenVisibility;
        while ((encoded.textBytes.size() % 16u) != 0u) {
            encoded.textBytes.push_back(0x90u);
        }
        const uint64_t fnStart               = encoded.textBytes.size();
        fnMeta.textOffset                    = fnStart;
        encoded.symbolOffsets[fn.symbolName] = fnStart;
        EncodeCtx ctx { encoded.textBytes, labelOffsets, fixups, diag };
        encodeInstList(fn.instructions, ctx);
        fnMeta.byteSize = encoded.textBytes.size() - fnStart;
        populateLsda(fn.callSites, labelOffsets, fnStart, fnMeta.lsda);
        encoded.functions.push_back(std::move(fnMeta));
    }

    resolveModuleFixups(fixups, labelOffsets, encoded, diag);
    return encoded;
}

} // namespace compiler::x64
/// @endcond
