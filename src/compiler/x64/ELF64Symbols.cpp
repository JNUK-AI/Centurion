/**
 * @file ELF64Symbols.cpp
 * @brief ELF64 symbol table construction, EH init stub, and COMDAT section planning.
 */
#include "ELF64Internal.hpp"

#include <string>
#include <vector>

/// @cond INTERNAL
namespace compiler::x64 {

namespace {

/**
 * @brief Return true when any entry in typeTable is non-empty.
 * @param typeTable RTTI symbol table.
 * @return True if an LSDA relocation section is needed.
 */
bool lsdaNeedsRela(const std::vector<std::string>& typeTable)
{
    for (const std::string& t : typeTable) {
        if (!t.empty()) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Reserve section header indices for one COMDAT item.
 * @param ctx Object emission context.
 * @param ci Index into encoded.comdatSections.
 * @param nextSecIdx Running section header index counter.
 */
void planOneComdatSection(ObjectWriteContext& ctx, size_t ci, uint16_t& nextSecIdx)
{
    const EncodedComdatSection& cs = ctx.encoded.comdatSections[ci];
    ComdatPlan& plan               = ctx.comdatPlans[ci];
    if (cs.isComdat) {
        plan.groupSecIdx = nextSecIdx++;
    }
    plan.memberSecIdx = nextSecIdx++;
    plan.hasRela      = !cs.textRelocations.empty() || !cs.dataRelocations.empty();
    if (plan.hasRela) {
        plan.relaSecIdx = nextSecIdx++;
    }
    plan.hasLsda = ((cs.section == X64Section::Text) && !cs.lsda.callSites.empty());
    if (!plan.hasLsda) {
        return;
    }
    ctx.hasAnyCie1   = true;
    plan.lsdaSecIdx  = nextSecIdx++;
    plan.hasLsdaRela = lsdaNeedsRela(cs.lsda.typeTable);
    if (plan.hasLsdaRela) {
        plan.lsdaRelaSecIdx = nextSecIdx++;
    }
}

/**
 * @brief Return the object section header index for a global symbol.
 * @param ctx Object emission context.
 * @param sec Global section kind.
 * @return Matching section header index.
 */
uint16_t secIdxForGlobal(const ObjectWriteContext& ctx, X64Section sec)
{
    if (sec == X64Section::TData) {
        return ctx.tdataSecIdx;
    }
    if (sec == X64Section::TBss) {
        return ctx.tbssSecIdx;
    }
    return objectSectionIndex(sec);
}

/**
 * @brief Return the symbol type (STT_TLS or STT_OBJECT) for a global symbol.
 * @param sec Global section kind.
 * @return ELF64 STT_* constant.
 */
uint8_t globalSymType(X64Section sec)
{
    return ((sec == X64Section::TData) || (sec == X64Section::TBss)) ? kSttTls : kSttObject;
}

/**
 * @brief Append one symbol to ctx.symbols and record its index in ctx.symIndices.
 * @param ctx Object emission context.
 * @param key Lookup key in symIndices.
 * @param entry Symbol metadata entry.
 */
void pushSymbol(ObjectWriteContext& ctx, const std::string& key, const SymEntry& entry)
{
    ctx.symIndices[key] = static_cast<uint32_t>(ctx.symbols.size());
    ctx.symbols.push_back(entry);
}

/**
 * @brief Ensure an undefined external symbol exists in ctx.symbols.
 * @param ctx Object emission context.
 * @param symName Symbol name.
 * @param stype STT_* symbol type.
 * @param bind Default STB_* binding when not listed as weak-undef.
 */
void ensureUndefSym(ObjectWriteContext& ctx, const std::string& symName, uint8_t stype, uint8_t bind = kStbGlobal)
{
    if (ctx.symIndices.contains(symName)) {
        return;
    }
    const uint8_t effBind = ctx.weakUndefSet.contains(symName) ? kStbWeak : bind;
    pushSymbol(ctx, symName, SymEntry { addStr(ctx.strtab, symName), symInfo(effBind, stype), 0u, 0u, 0u });
}

/**
 * @brief Emit all STB_LOCAL global object symbols.
 * @param ctx Object emission context.
 */
void emitLocalGlobalSymbols(ObjectWriteContext& ctx)
{
    for (const EncodedGlobal& g : ctx.encoded.globals) {
        if ((!g.isLocal && (g.symbolName.rfind(".L", 0) != 0u)) || ctx.symIndices.contains(g.symbolName)) {
            continue;
        }
        pushSymbol(ctx, g.symbolName,
            SymEntry { addStr(ctx.strtab, g.symbolName), symInfo(kStbLocal, globalSymType(g.section)),
                secIdxForGlobal(ctx, g.section), g.sectionOffset, g.byteSize,
                encodeSymbolVisibility(g.isHiddenVisibility) });
    }
}

/**
 * @brief Ensure undefined symbols exist for one LSDA table's personality and RTTI entries.
 * @param ctx Object emission context.
 * @param lsda LSDA descriptor.
 */
void ensureLsdaSymbols(ObjectWriteContext& ctx, const EncodedLSDA& lsda)
{
    if (lsda.callSites.empty()) {
        return;
    }
    ensureUndefSym(ctx, "__gxx_personality_v0", kSttFunc);
    for (const std::string& t : lsda.typeTable) {
        if (!t.empty()) {
            ensureUndefSym(ctx, t, kSttObject);
        }
    }
}

/**
 * @brief Ensure undefined symbols exist for all relocation targets in core sections.
 * @param ctx Object emission context.
 */
void emitCoreRelocUndefSymbols(ObjectWriteContext& ctx)
{
    for (const X64Relocation& rel : ctx.textRelocs) {
        const uint8_t bind  = (rel.symbolName == "__centurion_register_eh_frame") ? kStbWeak : kStbGlobal;
        const uint8_t stype = (rel.kind == RelocationKind::Tpoff32) ? kSttTls : kSttFunc;
        ensureUndefSym(ctx, rel.symbolName, stype, bind);
    }
    for (const X64DataRelocEntry& rel : ctx.encoded.rodataRelocations) {
        ensureUndefSym(ctx, rel.symbolName, kSttObject);
    }
    for (const X64DataRelocEntry& rel : ctx.encoded.dataRelocations) {
        ensureUndefSym(ctx, rel.symbolName, kSttObject);
    }
    for (const X64DataRelocEntry& rel : ctx.initArrayRelocs) {
        ensureUndefSym(ctx, rel.symbolName, kSttFunc);
    }
}

/**
 * @brief Ensure undefined symbols exist for all COMDAT relocation and LSDA targets.
 * @param ctx Object emission context.
 */
void emitComdatUndefSymbols(ObjectWriteContext& ctx)
{
    for (const EncodedComdatSection& cs : ctx.encoded.comdatSections) {
        for (const X64Relocation& rel : cs.textRelocations) {
            const uint8_t stype = (rel.kind == RelocationKind::Tpoff32) ? kSttTls : kSttFunc;
            ensureUndefSym(ctx, rel.symbolName, stype);
        }
        for (const X64DataRelocEntry& rel : cs.dataRelocations) {
            ensureUndefSym(ctx, rel.symbolName, kSttObject);
        }
        if (cs.section == X64Section::Text) {
            ensureLsdaSymbols(ctx, cs.lsda);
        }
    }
}

} // namespace

void scanEhInfo(ObjectWriteContext& ctx)
{
    for (const EncodedFunction& fn : ctx.encoded.functions) {
        if (fn.hasBody && (fn.byteSize > 0u)) {
            ctx.hasAnyEhFunction = true;
            if (!fn.lsda.callSites.empty()) {
                ctx.hasAnyRegularLsda = true;
            }
        }
    }
    for (const EncodedComdatSection& cs : ctx.encoded.comdatSections) {
        if ((cs.section == X64Section::Text) && (cs.byteSize > 0u)) {
            ctx.hasAnyEhFunction = true;
        }
    }
    ctx.emitEhStub = ctx.hasAnyEhFunction && ctx.encoded.emitEhInitStub;
}

void emitEhInitStub(ObjectWriteContext& ctx)
{
    if (!ctx.emitEhStub) {
        ctx.sections[1].size = ctx.textBytes.size();
        ctx.sections[1].data = ctx.textBytes;
        return;
    }
    padTo16Nop(ctx.textBytes);
    ctx.ehRegStubOff = ctx.textBytes.size();
    // 48 8B 05 00 00 00 00 : mov rax, [rip + __centurion_register_eh_frame@GOTPCREL]
    ctx.textBytes.insert(ctx.textBytes.end(), { 0x48u, 0x8Bu, 0x05u, 0x00u, 0x00u, 0x00u, 0x00u });
    ctx.textRelocs.push_back(
        X64Relocation { ctx.ehRegStubOff + 3u, "__centurion_register_eh_frame", RelocationKind::GotPcRel, -4 });
    // 48 85 C0 : test rax, rax; 74 09 : jz +9 (.done)
    ctx.textBytes.insert(ctx.textBytes.end(), { 0x48u, 0x85u, 0xC0u, 0x74u, 0x09u });
    // 48 8D 3D 00 00 00 00 : lea rdi, [rip + .eh_frame]
    const uint64_t leaOff = ctx.textBytes.size();
    ctx.textBytes.insert(ctx.textBytes.end(), { 0x48u, 0x8Du, 0x3Du, 0x00u, 0x00u, 0x00u, 0x00u });
    ctx.textRelocs.push_back(X64Relocation { leaOff + 3u, ".L__centurion_eh_frame_start", RelocationKind::PC32, -4 });
    // FF E0 : jmp rax; C3 : ret
    ctx.textBytes.insert(ctx.textBytes.end(), { 0xFFu, 0xE0u, 0xC3u });

    const uint64_t initOff = ctx.initArrayBytes.size();
    for (int b = 0; b < 8; ++b) {
        ctx.initArrayBytes.push_back(0u);
    }
    ctx.initArrayRelocs.push_back(X64DataRelocEntry { initOff, ".L__centurion_eh_reg", 0 });
    ctx.sections[1].size = ctx.textBytes.size();
    ctx.sections[1].data = ctx.textBytes;
}

void planComdatSections(ObjectWriteContext& ctx)
{
    ctx.hasTData     = !ctx.encoded.tdataBytes.empty();
    ctx.hasTBss      = ctx.encoded.tbssSizeBytes > 0u;
    ctx.hasInitArray = !ctx.initArrayBytes.empty() || !ctx.initArrayRelocs.empty();
    ctx.comdatPlans.resize(ctx.encoded.comdatSections.size());

    uint16_t nextSecIdx = 6u;
    ctx.tdataSecIdx     = static_cast<uint16_t>(ctx.hasTData ? nextSecIdx++ : 0u);
    ctx.tbssSecIdx      = static_cast<uint16_t>(ctx.hasTBss ? nextSecIdx++ : 0u);
    ctx.gccExceptSecIdx = static_cast<uint16_t>(ctx.hasAnyRegularLsda ? nextSecIdx++ : 0u);
    if (ctx.hasInitArray) {
        nextSecIdx += 2u;
    }

    ctx.hasAnyCie1 = ctx.hasAnyRegularLsda;
    for (size_t ci = 0u; ci < ctx.encoded.comdatSections.size(); ++ci) {
        planOneComdatSection(ctx, ci, nextSecIdx);
    }
    ctx.dwRefGroupSecIdx = static_cast<uint16_t>(ctx.hasAnyCie1 ? nextSecIdx++ : 0u);
    ctx.dwRefDataSecIdx  = static_cast<uint16_t>(ctx.hasAnyCie1 ? nextSecIdx++ : 0u);
    ctx.dwRefRelaSecIdx  = static_cast<uint16_t>(ctx.hasAnyCie1 ? nextSecIdx++ : 0u);
    (void)ctx.dwRefGroupSecIdx;
}

void emitSpecialLocalSymbols(ObjectWriteContext& ctx)
{
    ctx.symbols.push_back(SymEntry { 0, 0, 0, 0, 0 });
    // [ELF64 Specification §1.6] Place all STB_LOCAL symbols before first STB_GLOBAL/STB_WEAK index in sh_info.
    ctx.textSecSymIdx = static_cast<uint32_t>(ctx.symbols.size());
    pushSymbol(ctx, ".L__centurion_text_sec", SymEntry { 0u, symInfo(kStbLocal, kSttSection), 1u, 0u, 0u });
    if (ctx.emitEhStub) {
        pushSymbol(ctx, ".L__centurion_eh_frame_start", SymEntry { 0u, symInfo(kStbLocal, kSttSection), 5u, 0u, 0u });
        pushSymbol(ctx, ".L__centurion_eh_reg",
            SymEntry {
                addStr(ctx.strtab, ".L__centurion_eh_reg"), symInfo(kStbLocal, kSttFunc), 1u, ctx.ehRegStubOff, 22u });
    }
    if (ctx.hasAnyRegularLsda) {
        pushSymbol(ctx, ".L__centurion_gcc_except_table",
            SymEntry { 0u, symInfo(kStbLocal, kSttSection), ctx.gccExceptSecIdx, 0u, 0u });
    }
    for (size_t ci = 0u; ci < ctx.encoded.comdatSections.size(); ++ci) {
        const EncodedComdatSection& cs = ctx.encoded.comdatSections[ci];
        if ((cs.section == X64Section::Text) && (cs.byteSize > 0u)) {
            pushSymbol(ctx, ".L__comdat_text_sec_" + std::to_string(ci),
                SymEntry { 0u, symInfo(kStbLocal, kSttSection), static_cast<uint16_t>(ctx.comdatPlans[ci].memberSecIdx),
                    0u, 0u });
        }
        if (ctx.comdatPlans[ci].hasLsda) {
            pushSymbol(ctx, ".L__lsda_sec_" + std::to_string(ci),
                SymEntry { 0u, symInfo(kStbLocal, kSttSection), static_cast<uint16_t>(ctx.comdatPlans[ci].lsdaSecIdx),
                    0u, 0u });
        }
    }
}

void emitLocalNamedSymbols(ObjectWriteContext& ctx)
{
    emitLocalGlobalSymbols(ctx);
    for (const EncodedFunction& fn : ctx.encoded.functions) {
        if ((!fn.isLocal && (fn.symbolName != "__centurion_global_init")) || !fn.hasBody
            || ctx.symIndices.contains(fn.symbolName)) {
            continue;
        }
        pushSymbol(ctx, fn.symbolName,
            SymEntry { addStr(ctx.strtab, fn.symbolName), symInfo(kStbLocal, kSttFunc), 1u, fn.textOffset, fn.byteSize,
                encodeSymbolVisibility(fn.isHiddenVisibility) });
    }
    for (size_t ci = 0u; ci < ctx.encoded.comdatSections.size(); ++ci) {
        const EncodedComdatSection& cs = ctx.encoded.comdatSections[ci];
        if (!cs.isLocal || cs.isComdat || ctx.symIndices.contains(cs.groupSymbol)) {
            continue;
        }
        const uint8_t stype = (cs.section == X64Section::Text) ? kSttFunc : kSttObject;
        pushSymbol(ctx, cs.groupSymbol,
            SymEntry { addStr(ctx.strtab, cs.groupSymbol), symInfo(kStbLocal, stype),
                static_cast<uint16_t>(ctx.comdatPlans[ci].memberSecIdx), 0u, cs.byteSize,
                encodeSymbolVisibility(cs.isHiddenVisibility) });
    }
}

void emitDefinedGlobalSymbols(ObjectWriteContext& ctx)
{
    ctx.firstGlobalIndex = static_cast<uint32_t>(ctx.symbols.size());
    for (const EncodedGlobal& g : ctx.encoded.globals) {
        if (ctx.symIndices.contains(g.symbolName)) {
            continue;
        }
        const uint8_t gBind = g.isWeak ? kStbWeak : kStbGlobal;
        pushSymbol(ctx, g.symbolName,
            SymEntry { addStr(ctx.strtab, g.symbolName), symInfo(gBind, globalSymType(g.section)),
                secIdxForGlobal(ctx, g.section), g.sectionOffset, g.byteSize,
                encodeSymbolVisibility(g.isHiddenVisibility) });
    }
    for (const EncodedFunction& fn : ctx.encoded.functions) {
        if (!fn.hasBody || ctx.symIndices.contains(fn.symbolName)) {
            continue;
        }
        pushSymbol(ctx, fn.symbolName,
            SymEntry { addStr(ctx.strtab, fn.symbolName), symInfo(kStbGlobal, kSttFunc), 1u, fn.textOffset, fn.byteSize,
                encodeSymbolVisibility(fn.isHiddenVisibility) });
    }
    for (size_t ci = 0u; ci < ctx.encoded.comdatSections.size(); ++ci) {
        const EncodedComdatSection& cs = ctx.encoded.comdatSections[ci];
        if (ctx.symIndices.contains(cs.groupSymbol)) {
            continue;
        }
        const uint8_t bind  = cs.isWeak ? kStbWeak : kStbGlobal;
        const uint8_t stype = (cs.section == X64Section::Text) ? kSttFunc : kSttObject;
        pushSymbol(ctx, cs.groupSymbol,
            SymEntry { addStr(ctx.strtab, cs.groupSymbol), symInfo(bind, stype),
                static_cast<uint16_t>(ctx.comdatPlans[ci].memberSecIdx), 0u, cs.byteSize,
                encodeSymbolVisibility(cs.isHiddenVisibility) });
    }
}

void emitUndefSymbols(ObjectWriteContext& ctx)
{
    for (const EncodedFunction& fn : ctx.encoded.functions) {
        if (fn.hasBody || ctx.symIndices.contains(fn.symbolName)) {
            continue;
        }
        const uint8_t bind = (fn.isWeak || ctx.weakUndefSet.contains(fn.symbolName)) ? kStbWeak : kStbGlobal;
        pushSymbol(ctx, fn.symbolName,
            SymEntry { addStr(ctx.strtab, fn.symbolName), symInfo(bind, kSttFunc), 0u, 0u, 0u,
                encodeSymbolVisibility(fn.isHiddenVisibility) });
    }
    if (ctx.hasAnyCie1) {
        const std::string dwRefSym = "DW.ref.__gxx_personality_v0";
        if (!ctx.symIndices.contains(dwRefSym)) {
            pushSymbol(ctx, dwRefSym,
                SymEntry { addStr(ctx.strtab, dwRefSym), symInfo(kStbWeak, kSttObject), ctx.dwRefDataSecIdx, 0u, 8u });
        }
    }
    emitCoreRelocUndefSymbols(ctx);
    for (const EncodedFunction& fn : ctx.encoded.functions) {
        if (fn.hasBody) {
            ensureLsdaSymbols(ctx, fn.lsda);
        }
    }
    emitComdatUndefSymbols(ctx);
}

std::vector<uint8_t> serializeSymtab(const std::vector<SymEntry>& symbols)
{
    std::vector<uint8_t> symtab;
    for (const SymEntry& sym : symbols) {
        appendLE<uint32_t>(symtab, sym.nameOffset);
        symtab.push_back(sym.info);
        symtab.push_back(sym.other);
        appendLE<uint16_t>(symtab, sym.shndx);
        appendLE<uint64_t>(symtab, sym.value);
        appendLE<uint64_t>(symtab, sym.size);
    }
    return symtab;
}

} // namespace compiler::x64
/// @endcond
