/**
 * @file ELF64EhAndSections.cpp
 * @brief ELF64 LSDA, DWARF .eh_frame, .debug_*, COMDAT, and section table assembly.
 */
#include "ELF64Internal.hpp"

#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

/// @cond INTERNAL
namespace compiler::x64 {

namespace {

/**
 * @brief Parameters for emitting one DWARF .eh_frame FDE entry.
 */
struct FdeParams {
    uint64_t cieBase { 0 };
    uint64_t pcSymIdx { 0 };
    uint64_t byteSize { 0 };
    bool hasLsda { false };
    uint64_t lsdaSymIdx { 0 };
    uint64_t lsdaOffset { 0 };
    int64_t pcAddend { 0 };
};

/**
 * @brief Encode action records for one call site and return its action offset.
 * @param cs Call site whose actions are encoded.
 * @param actionTable Destination action table bytes.
 * @return One-based action offset, or zero when there are no actions.
 */
uint64_t encodeCallSiteActions(const EncodedCallSite& cs, std::vector<uint8_t>& actionTable)
{
    if (cs.actions.empty()) {
        return 0u;
    }
    size_t nextPos = 0u;
    for (size_t idx = cs.actions.size(); idx-- > 0u;) {
        const size_t curPos   = actionTable.size();
        const int64_t tFilter = cs.actions[idx].isCleanup ? 0 : static_cast<int64_t>(cs.actions[idx].ttypeIndex);
        appendSLEB128(actionTable, tFilter);
        const size_t dispPos = actionTable.size();
        const int64_t disp
            = (idx + 1u == cs.actions.size()) ? 0 : (static_cast<int64_t>(nextPos) - static_cast<int64_t>(dispPos));
        appendSLEB128(actionTable, disp);
        nextPos = curPos;
    }
    return 1u + nextPos;
}

/**
 * @brief Append the LSDA type table and matching GOTPCREL relocations.
 * @param out Destination LSDA byte buffer.
 * @param typeTable RTTI symbol names ordered by ttypeIndex.
 * @param symIndices Map from symbol name to .symtab index.
 * @param relaBuf Destination .rela buffer.
 * @param baseOffsetInSec Starting byte offset of this LSDA in its section.
 */
void appendLsdaTypeTable(std::vector<uint8_t>& out, const std::vector<std::string>& typeTable,
    const std::unordered_map<std::string, uint32_t>& symIndices, std::vector<uint8_t>& relaBuf,
    uint64_t baseOffsetInSec)
{
    for (size_t idx = typeTable.size(); idx-- > 0u;) {
        const uint64_t entryOff = baseOffsetInSec + out.size();
        appendLE<int32_t>(out, 0);
        if (!typeTable[idx].empty()) {
            appendRelaEntry(relaBuf, entryOff, symIndices.at(typeTable[idx]), kRX86_64_GOTPCREL, 0);
        }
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
std::vector<uint8_t> buildLsdaBytes(const EncodedLSDA& lsda,
    const std::unordered_map<std::string, uint32_t>& symIndices, std::vector<uint8_t>& relaBuf,
    uint64_t baseOffsetInSec)
{
    std::vector<uint8_t> actionTable;
    std::vector<uint8_t> csTable;

    for (const EncodedCallSite& cs : lsda.callSites) {
        const uint64_t csAction = encodeCallSiteActions(cs, actionTable);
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
    appendLsdaTypeTable(out, lsda.typeTable, symIndices, relaBuf, baseOffsetInSec);
    return out;
}

/**
 * @brief Build a .rela byte buffer from text relocations.
 * @param rels Source text relocations.
 * @param symIndices Map from symbol name to .symtab index.
 * @return Serialised Elf64_Rela bytes.
 */
std::vector<uint8_t> buildTextRela(
    const std::vector<X64Relocation>& rels, const std::unordered_map<std::string, uint32_t>& symIndices)
{
    std::vector<uint8_t> buf;
    for (const X64Relocation& rel : rels) {
        appendRelaEntry(buf, rel.offsetInText, symIndices.at(rel.symbolName), elfRelocType(rel.kind), rel.addend);
    }
    return buf;
}

/**
 * @brief Build a .rela byte buffer from 64-bit data relocations.
 * @param rels Source data relocations.
 * @param symIndices Map from symbol name to .symtab index.
 * @return Serialised Elf64_Rela bytes.
 */
std::vector<uint8_t> buildDataRela(
    const std::vector<X64DataRelocEntry>& rels, const std::unordered_map<std::string, uint32_t>& symIndices)
{
    std::vector<uint8_t> buf;
    for (const X64DataRelocEntry& rel : rels) {
        appendRelaEntry(buf, rel.offsetInRodata, symIndices.at(rel.symbolName), kRX86_64_64, rel.addend);
    }
    return buf;
}

/**
 * @brief Append CIE 0 ("zR", 24 bytes) to .eh_frame.
 * @param ehFrame Destination .eh_frame buffer.
 */
void appendCie0(std::vector<uint8_t>& ehFrame)
{
    appendLE<uint32_t>(ehFrame, 20u);
    appendLE<uint32_t>(ehFrame, 0u);
    const uint8_t bytes[] = { 1u, static_cast<uint8_t>('z'), static_cast<uint8_t>('R'), 0u, 1u, 0x78u, 16u, 1u, 0x1Bu,
        0x0Cu, 7u, 8u, 0x90u, 1u, 0u, 0u };
    ehFrame.insert(ehFrame.end(), std::begin(bytes), std::end(bytes));
}

/**
 * @brief Append CIE 1 ("zPLR", 32 bytes) and its personality relocation to .eh_frame.
 * @param ctx Object emission context.
 */
void appendCie1(ObjectWriteContext& ctx)
{
    appendLE<uint32_t>(ctx.ehFrame, 28u);
    appendLE<uint32_t>(ctx.ehFrame, 0u);
    const uint8_t head[] = { 1u, static_cast<uint8_t>('z'), static_cast<uint8_t>('P'), static_cast<uint8_t>('L'),
        static_cast<uint8_t>('R'), 0u, 1u, 0x78u, 16u, 7u, 0x9Bu };
    ctx.ehFrame.insert(ctx.ehFrame.end(), std::begin(head), std::end(head));
    const uint64_t persOff = ctx.ehFrame.size();
    appendLE<int32_t>(ctx.ehFrame, 0);
    const uint8_t tail[] = { 0x1Bu, 0x1Bu, 0x0Cu, 7u, 8u, 0x90u, 1u, 0u, 0u };
    ctx.ehFrame.insert(ctx.ehFrame.end(), std::begin(tail), std::end(tail));
    appendRelaEntry(ctx.relaEhFrame, persOff, ctx.symIndices.at("DW.ref.__gxx_personality_v0"), kRX86_64_PC32, 0);
}

/**
 * @brief Emit one FDE record and its PC/LSDA relocations into .eh_frame.
 * @param ctx Object emission context.
 * @param p FDE parameters.
 */
void emitFde(ObjectWriteContext& ctx, const FdeParams& p)
{
    const uint64_t fdeStart = ctx.ehFrame.size();
    appendLE<uint32_t>(ctx.ehFrame, 28u);
    appendLE<int32_t>(ctx.ehFrame, static_cast<int32_t>(fdeStart + 4u - p.cieBase));
    appendLE<int32_t>(ctx.ehFrame, 0);
    appendLE<uint32_t>(ctx.ehFrame, static_cast<uint32_t>(p.byteSize));
    appendRelaEntry(ctx.relaEhFrame, fdeStart + 8u, p.pcSymIdx, kRX86_64_PC32, p.pcAddend);

    const uint8_t cfaOps[] = { 0x41u, 0x0Eu, 0x10u, 0x86u, 0x02u, 0x43u, 0x0Du, 0x06u };
    if (p.hasLsda) {
        ctx.ehFrame.push_back(4u);
        const uint64_t lsdaFieldOff = ctx.ehFrame.size();
        appendLE<int32_t>(ctx.ehFrame, 0);
        ctx.ehFrame.insert(ctx.ehFrame.end(), std::begin(cfaOps), std::end(cfaOps));
        for (int pad = 0; pad < 3; ++pad) {
            ctx.ehFrame.push_back(0u);
        }
        appendRelaEntry(ctx.relaEhFrame, lsdaFieldOff, p.lsdaSymIdx, kRX86_64_PC32, static_cast<int64_t>(p.lsdaOffset));
    } else {
        ctx.ehFrame.push_back(0u);
        ctx.ehFrame.insert(ctx.ehFrame.end(), std::begin(cfaOps), std::end(cfaOps));
        for (int pad = 0; pad < 7; ++pad) {
            ctx.ehFrame.push_back(0u);
        }
    }
}

/**
 * @brief Emit FDE entries for all regular functions into .eh_frame.
 * @param ctx Object emission context.
 * @param cie0Start Byte offset of CIE 0 in .eh_frame.
 * @param cie1Start Byte offset of CIE 1 in .eh_frame.
 */
void emitRegularFdes(ObjectWriteContext& ctx, uint64_t cie0Start, uint64_t cie1Start)
{
    for (const EncodedFunction& fn : ctx.encoded.functions) {
        if (!fn.hasBody || (fn.byteSize == 0u)) {
            continue;
        }
        const bool hasLsda     = !fn.lsda.callSites.empty();
        const uint64_t cieBase = hasLsda ? cie1Start : cie0Start;
        const uint64_t lsdaSym = hasLsda ? ctx.symIndices.at(".L__centurion_gcc_except_table") : 0u;
        const uint64_t lsdaOff = hasLsda ? ctx.fnLsdaOffsets.at(fn.symbolName) : 0u;
        emitFde(ctx,
            FdeParams { cieBase, ctx.textSecSymIdx, fn.byteSize, hasLsda, lsdaSym, lsdaOff,
                static_cast<int64_t>(fn.textOffset) });
    }
}

/**
 * @brief Append one COMDAT group, member section, relocation section, and LSDA.
 * @param ctx Object emission context.
 * @param ci Index into encoded.comdatSections.
 */
void appendOneComdat(ObjectWriteContext& ctx, size_t ci)
{
    const EncodedComdatSection& cs = ctx.encoded.comdatSections[ci];
    const ComdatPlan& plan         = ctx.comdatPlans[ci];
    const uint64_t grpFlag         = cs.isComdat ? kShfGroup : 0u;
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
        ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".group"), kShtGroup, 0, 0, grpData.size(), 0,
            ctx.symIndices[cs.groupSymbol], 4, 4, std::move(grpData), false, true });
    }

    const uint64_t memFlags = kShfAlloc | grpFlag | (cs.section == X64Section::Text ? kShfExecInstr : 0u);
    ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, cs.sectionName), kShtProgbits, memFlags, 0,
        cs.bytes.size(), 0, 0, cs.alignBytes == 0u ? 1u : cs.alignBytes, 0, cs.bytes, false, false });

    if (plan.hasRela) {
        std::vector<uint8_t> relaBuf = (cs.section == X64Section::Text)
            ? buildTextRela(cs.textRelocations, ctx.symIndices)
            : buildDataRela(cs.dataRelocations, ctx.symIndices);
        ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".rela" + cs.sectionName), kShtRela, grpFlag, 0,
            relaBuf.size(), 0, static_cast<uint32_t>(plan.memberSecIdx), 8, 24, std::move(relaBuf), false, true });
    }
    if (plan.hasLsda) {
        std::vector<uint8_t> comdatLsdaRela;
        std::vector<uint8_t> comdatLsda = buildLsdaBytes(cs.lsda, ctx.symIndices, comdatLsdaRela, 0u);
        const std::string lsdaSecName   = ".gcc_except_table." + cs.groupSymbol;
        ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, lsdaSecName), kShtProgbits, kShfAlloc | grpFlag, 0,
            comdatLsda.size(), 0, 0, 4, 0, std::move(comdatLsda), false, false });
        if (plan.hasLsdaRela) {
            ctx.sections.push_back(
                SectionEntry { addStr(ctx.shstrtab, ".rela" + lsdaSecName), kShtRela, grpFlag, 0, comdatLsdaRela.size(),
                    0, static_cast<uint32_t>(plan.lsdaSecIdx), 8, 24, std::move(comdatLsdaRela), false, true });
        }
    }
}

/**
 * @brief Build the DWARF v4 .debug_abbrev section table.
 * @return Serialised .debug_abbrev bytes.
 */
std::vector<uint8_t> buildDebugAbbrev()
{
    std::vector<uint8_t> abbrev;
    // Abbrev 1: DW_TAG_compile_unit (0x11), DW_CHILDREN_yes (1).
    const uint8_t cuBytes[]
        = { 1u, 0x11u, 1u, 0x25u, 0x0Eu, 0x13u, 0x05u, 0x03u, 0x0Eu, 0x11u, 0x01u, 0x12u, 0x06u, 0u, 0u };
    // Abbrev 2: DW_TAG_subprogram (0x2E), DW_CHILDREN_no (0).
    const uint8_t spBytes[] = { 2u, 0x2Eu, 0u, 0x03u, 0x0Eu, 0x11u, 0x01u, 0x12u, 0x06u, 0u, 0u, 0u };
    abbrev.insert(abbrev.end(), std::begin(cuBytes), std::end(cuBytes));
    abbrev.insert(abbrev.end(), std::begin(spBytes), std::end(spBytes));
    return abbrev;
}

/**
 * @brief Push .debug_info, .debug_abbrev, .debug_str, and .rela.debug_info sections.
 * @param ctx Object emission context.
 * @param debugInfo Serialised .debug_info buffer.
 * @param debugStr Serialised .debug_str buffer.
 * @param relaDebugInfo Serialised .rela.debug_info buffer.
 */
void pushDebugSections(ObjectWriteContext& ctx, std::vector<uint8_t> debugInfo, std::vector<uint8_t> debugStr,
    std::vector<uint8_t> relaDebugInfo)
{
    std::vector<uint8_t> debugAbbrev = buildDebugAbbrev();
    const uint32_t debugInfoSecIdx   = static_cast<uint32_t>(ctx.sections.size());
    ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".debug_info"), kShtProgbits, 0, 0, debugInfo.size(), 0,
        0, 1, 0, std::move(debugInfo), false, false });
    ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".debug_abbrev"), kShtProgbits, 0, 0, debugAbbrev.size(),
        0, 0, 1, 0, std::move(debugAbbrev), false, false });
    ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".debug_str"), kShtProgbits, 0, 0, debugStr.size(), 0, 0,
        1, 0, std::move(debugStr), false, false });
    if (!relaDebugInfo.empty()) {
        ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".rela.debug_info"), kShtRela, 0, 0,
            relaDebugInfo.size(), 0, debugInfoSecIdx, 8, 24, std::move(relaDebugInfo), false, true });
    }
}

uint64_t maxSectionAlign(const EncodedModule& encoded, X64Section sec)
{
    uint64_t maxAlign = 8u;
    for (const EncodedGlobal& g : encoded.globals) {
        if ((g.section == sec) && (g.alignBytes > maxAlign)) {
            maxAlign = g.alignBytes;
        }
    }
    return maxAlign;
}

} // namespace

void initBaseSections(ObjectWriteContext& ctx)
{
    ctx.sections.resize(6u);
    ctx.sections[0] = SectionEntry { 0, kShtNull, 0, 0, 0, 0, 0, 0, 0, {}, false, false };
    ctx.sections[1] = SectionEntry { addStr(ctx.shstrtab, ".text"), kShtProgbits, kShfAlloc | kShfExecInstr, 0,
        ctx.encoded.textBytes.size(), 0, 0, 16, 0, ctx.encoded.textBytes, false, false };
    ctx.sections[2]
        = SectionEntry { addStr(ctx.shstrtab, ".rodata"), kShtProgbits, kShfAlloc, 0, ctx.encoded.rodataBytes.size(), 0,
              0, maxSectionAlign(ctx.encoded, X64Section::Rodata), 0, ctx.encoded.rodataBytes, false, false };
    ctx.sections[3] = SectionEntry { addStr(ctx.shstrtab, ".data"), kShtProgbits, kShfAlloc | kShfWrite, 0,
        ctx.encoded.dataBytes.size(), 0, 0, maxSectionAlign(ctx.encoded, X64Section::Data), 0, ctx.encoded.dataBytes,
        false, false };
    ctx.sections[4] = SectionEntry { addStr(ctx.shstrtab, ".bss"), kShtNobits, kShfAlloc | kShfWrite, 0,
        ctx.encoded.bssSizeBytes, 0, 0, maxSectionAlign(ctx.encoded, X64Section::Bss), 0, {}, true, false };

    ctx.textBytes       = ctx.encoded.textBytes;
    ctx.textRelocs      = ctx.encoded.relocations;
    ctx.initArrayBytes  = ctx.encoded.initArrayBytes;
    ctx.initArrayRelocs = ctx.encoded.initArrayRelocations;
    for (const std::string& sym : ctx.encoded.weakUndefSymbols) {
        ctx.weakUndefSet.insert(sym);
    }
}

void buildRegularGccExceptTable(ObjectWriteContext& ctx)
{
    if (!ctx.hasAnyRegularLsda) {
        return;
    }
    for (const EncodedFunction& fn : ctx.encoded.functions) {
        if (!fn.hasBody || (fn.byteSize == 0u) || fn.lsda.callSites.empty()) {
            continue;
        }
        padToAlign(ctx.gccExceptTable, 4u);
        const uint64_t lsdaOff           = ctx.gccExceptTable.size();
        ctx.fnLsdaOffsets[fn.symbolName] = lsdaOff;
        std::vector<uint8_t> lsdaBytes   = buildLsdaBytes(fn.lsda, ctx.symIndices, ctx.relaGccExceptTable, lsdaOff);
        ctx.gccExceptTable.insert(ctx.gccExceptTable.end(), lsdaBytes.begin(), lsdaBytes.end());
    }
}

void buildEhFrame(ObjectWriteContext& ctx)
{
    // [DWARF/LSB §10.6] Emit DWARF .eh_frame ("zR" and "zPLR" CIEs) + FDEs + zero terminator.
    const uint64_t cie0Start = ctx.ehFrame.size();
    appendCie0(ctx.ehFrame);
    uint64_t cie1Start = 0u;
    if (ctx.hasAnyCie1) {
        cie1Start = ctx.ehFrame.size();
        appendCie1(ctx);
    }
    emitRegularFdes(ctx, cie0Start, cie1Start);
    for (size_t ci = 0u; ci < ctx.encoded.comdatSections.size(); ++ci) {
        const EncodedComdatSection& cs = ctx.encoded.comdatSections[ci];
        if ((cs.section != X64Section::Text) || (cs.byteSize == 0u)) {
            continue;
        }
        const bool hasLsda     = ctx.comdatPlans[ci].hasLsda;
        const uint64_t cieBase = hasLsda ? cie1Start : cie0Start;
        const uint64_t lsdaSym = hasLsda ? ctx.symIndices.at(".L__lsda_sec_" + std::to_string(ci)) : 0u;
        const uint64_t pcSym   = ctx.symIndices.at(".L__comdat_text_sec_" + std::to_string(ci));
        emitFde(ctx, FdeParams { cieBase, pcSym, cs.byteSize, hasLsda, lsdaSym, 0u, 0 });
    }
    appendLE<uint32_t>(ctx.ehFrame, 0u);

    ctx.sections[5] = SectionEntry { addStr(ctx.shstrtab, ".eh_frame"), kShtProgbits, kShfAlloc, 0, ctx.ehFrame.size(),
        0, 0, 8, 0, ctx.ehFrame, false, false };
}

void appendMiddleSections(ObjectWriteContext& ctx)
{
    if (ctx.hasTData) {
        ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".tdata"), kShtProgbits,
            kShfAlloc | kShfWrite | kShfTls, 0, ctx.encoded.tdataBytes.size(), 0, 0,
            maxSectionAlign(ctx.encoded, X64Section::TData), 0, ctx.encoded.tdataBytes, false, false });
    }
    if (ctx.hasTBss) {
        ctx.sections.push_back(
            SectionEntry { addStr(ctx.shstrtab, ".tbss"), kShtNobits, kShfAlloc | kShfWrite | kShfTls, 0,
                ctx.encoded.tbssSizeBytes, 0, 0, maxSectionAlign(ctx.encoded, X64Section::TBss), 0, {}, true, false });
    }
    if (ctx.hasAnyRegularLsda) {
        ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".gcc_except_table"), kShtProgbits, kShfAlloc, 0,
            ctx.gccExceptTable.size(), 0, 0, 4, 0, std::move(ctx.gccExceptTable), false, false });
    }
    if (ctx.hasInitArray) {
        std::vector<uint8_t> relaInitArr = buildDataRela(ctx.initArrayRelocs, ctx.symIndices);
        const uint32_t initArrIdx        = static_cast<uint32_t>(ctx.sections.size());
        ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".init_array"), kShtInitArray, kShfAlloc | kShfWrite,
            0, ctx.initArrayBytes.size(), 0, 0, 8, 8, std::move(ctx.initArrayBytes), false, false });
        ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".rela.init_array"), kShtRela, 0, 0,
            relaInitArr.size(), 0, initArrIdx, 8, 24, std::move(relaInitArr), false, true });
    }
    // [ELF64 Specification §1.5] Emit SHT_GROUP (GRP_COMDAT) + member + .rela.* + LSDA for each COMDAT item.
    for (size_t ci = 0u; ci < ctx.encoded.comdatSections.size(); ++ci) {
        appendOneComdat(ctx, ci);
    }
}

void appendDwRefAndCoreRelas(ObjectWriteContext& ctx)
{
    if (ctx.hasAnyCie1) {
        const std::string dwRefSym = "DW.ref.__gxx_personality_v0";
        std::vector<uint8_t> grpData;
        appendLE<uint32_t>(grpData, 1u); // GRP_COMDAT
        appendLE<uint32_t>(grpData, static_cast<uint32_t>(ctx.dwRefDataSecIdx));
        appendLE<uint32_t>(grpData, static_cast<uint32_t>(ctx.dwRefRelaSecIdx));
        ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".group"), kShtGroup, 0, 0, grpData.size(), 0,
            ctx.symIndices.at(dwRefSym), 4, 4, std::move(grpData), false, true });
        ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".data." + dwRefSym), kShtProgbits,
            kShfAlloc | kShfWrite | kShfGroup, 0, 8u, 0, 0, 8, 0, std::vector<uint8_t>(8u, 0u), false, false });
        std::vector<uint8_t> dwRefRela;
        appendRelaEntry(dwRefRela, 0u, ctx.symIndices.at("__gxx_personality_v0"), kRX86_64_64, 0);
        ctx.sections.push_back(
            SectionEntry { addStr(ctx.shstrtab, ".rela.data." + dwRefSym), kShtRela, kShfGroup, 0, dwRefRela.size(), 0,
                static_cast<uint32_t>(ctx.dwRefDataSecIdx), 8, 24, std::move(dwRefRela), false, true });
    }

    std::vector<uint8_t> relatext   = buildTextRela(ctx.textRelocs, ctx.symIndices);
    std::vector<uint8_t> relarodata = buildDataRela(ctx.encoded.rodataRelocations, ctx.symIndices);
    std::vector<uint8_t> reladata   = buildDataRela(ctx.encoded.dataRelocations, ctx.symIndices);
    ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".rela.text"), kShtRela, 0, 0, relatext.size(), 0, 1, 8,
        24, std::move(relatext), false, true });
    ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".rela.rodata"), kShtRela, 0, 0, relarodata.size(), 0, 2,
        8, 24, std::move(relarodata), false, true });
    if (!reladata.empty()) {
        ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".rela.data"), kShtRela, 0, 0, reladata.size(), 0, 3,
            8, 24, std::move(reladata), false, true });
    }
    ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".rela.eh_frame"), kShtRela, 0, 0,
        ctx.relaEhFrame.size(), 0, 5, 8, 24, std::move(ctx.relaEhFrame), false, true });
    if (ctx.hasAnyRegularLsda && !ctx.relaGccExceptTable.empty()) {
        ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".rela.gcc_except_table"), kShtRela, 0, 0,
            ctx.relaGccExceptTable.size(), 0, ctx.gccExceptSecIdx, 8, 24, std::move(ctx.relaGccExceptTable), false,
            true });
    }
}

void appendDebugInfoSections(ObjectWriteContext& ctx)
{
    if (!ctx.encoded.emitDebugInfo) {
        return;
    }
    std::vector<uint8_t> debugStr;
    const uint32_t producerOff = addStr(debugStr, "Centurion C++23");
    const std::string srcPath  = ctx.encoded.sourceFileName.empty() ? "input.cpp" : ctx.encoded.sourceFileName;
    const uint32_t fileOff     = addStr(debugStr, srcPath);
    std::vector<uint8_t> debugInfo;
    std::vector<uint8_t> relaDebugInfo;

    appendLE<uint32_t>(debugInfo, 0u); // unit_length placeholder
    appendLE<uint16_t>(debugInfo, 4u); // DWARF version 4
    appendLE<uint32_t>(debugInfo, 0u); // debug_abbrev_offset
    debugInfo.push_back(8u); // address_size = 8

    appendULEB128(debugInfo, 1u);
    appendLE<uint32_t>(debugInfo, producerOff);
    appendLE<uint16_t>(debugInfo, 0x0004u); // DW_LANG_C_plus_plus
    appendLE<uint32_t>(debugInfo, fileOff);
    const uint64_t cuLowPcOff = debugInfo.size();
    appendLE<uint64_t>(debugInfo, 0u);
    appendLE<uint32_t>(debugInfo, static_cast<uint32_t>(ctx.sections[1].size));
    appendRelaEntry(relaDebugInfo, cuLowPcOff, ctx.textSecSymIdx, kRX86_64_64, 0);

    for (const EncodedFunction& fn : ctx.encoded.functions) {
        if (!fn.hasBody || (fn.byteSize == 0u)) {
            continue;
        }
        appendULEB128(debugInfo, 2u);
        appendLE<uint32_t>(debugInfo, addStr(debugStr, fn.symbolName));
        const uint64_t fnLowPcOff = debugInfo.size();
        appendLE<uint64_t>(debugInfo, 0u);
        appendLE<uint32_t>(debugInfo, static_cast<uint32_t>(fn.byteSize));
        appendRelaEntry(relaDebugInfo, fnLowPcOff, ctx.textSecSymIdx, kRX86_64_64, static_cast<int64_t>(fn.textOffset));
    }
    debugInfo.push_back(0u);
    patchLE32(debugInfo, 0u, static_cast<int32_t>(debugInfo.size() - 4u));
    pushDebugSections(ctx, std::move(debugInfo), std::move(debugStr), std::move(relaDebugInfo));
}

void appendTailSections(ObjectWriteContext& ctx)
{
    std::vector<uint8_t> symtab = serializeSymtab(ctx.symbols);
    const uint32_t symtabSecIdx = static_cast<uint32_t>(ctx.sections.size());
    const uint32_t strtabSecIdx = symtabSecIdx + 1u;
    ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".symtab"), kShtSymtab, 0, 0, symtab.size(),
        strtabSecIdx, ctx.firstGlobalIndex, 8, 24, std::move(symtab), false, false });
    ctx.sections.push_back(SectionEntry { addStr(ctx.shstrtab, ".strtab"), kShtStrtab, 0, 0, ctx.strtab.size(), 0, 0, 1,
        0, std::move(ctx.strtab), false, false });
    ctx.sections.push_back(
        SectionEntry { addStr(ctx.shstrtab, ".note.GNU-stack"), kShtProgbits, 0, 0, 0, 0, 0, 1, 0, {}, false, false });

    ctx.shstrtabSecIdx       = static_cast<uint32_t>(ctx.sections.size());
    const uint32_t shstrName = addStr(ctx.shstrtab, ".shstrtab");
    ctx.sections.push_back(SectionEntry {
        shstrName, kShtStrtab, 0, 0, ctx.shstrtab.size(), 0, 0, 1, 0, std::move(ctx.shstrtab), false, false });

    for (SectionEntry& sec : ctx.sections) {
        if (sec.needsSymtabLink) {
            sec.link = symtabSecIdx;
        }
    }
}

std::vector<uint8_t> assembleObjectBytes(ObjectWriteContext& ctx)
{
    std::vector<uint8_t> elf(64u, 0u);
    for (size_t i = 1u; i < ctx.sections.size(); ++i) {
        SectionEntry& sec = ctx.sections[i];
        if (sec.isNobits) {
            sec.offset = elf.size();
            continue;
        }
        const uint64_t a = sec.align == 0u ? 1u : sec.align;
        if (a > 1u) {
            padToAlign(elf, static_cast<size_t>(a));
        }
        sec.offset = elf.size();
        elf.insert(elf.end(), sec.data.begin(), sec.data.end());
    }

    padToAlign(elf, 8u);
    const uint64_t shoff = elf.size();
    for (const SectionEntry& sec : ctx.sections) {
        writeShdr(elf,
            ShdrParams {
                sec.nameOff, sec.type, sec.flags, sec.offset, sec.size, sec.link, sec.info, sec.align, sec.entsize });
    }

    std::vector<uint8_t> hdr;
    hdr.reserve(64u);
    writeElfHeader(hdr,
        ElfHeaderParams { kElfTypeRel, 0u, 0u, shoff, 0u, static_cast<uint16_t>(ctx.sections.size()),
            static_cast<uint16_t>(ctx.shstrtabSecIdx) });
    std::memcpy(elf.data(), hdr.data(), 64u);
    return elf;
}

} // namespace compiler::x64
/// @endcond
