/**
 * @file HIRClassRTTI.cpp
 * @brief Itanium RTTI emission, bit-field access, and RAII destructor scope lowering.
 */
#include "HIRClassABIInternal.hpp"
#include <array>
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

struct TypeInfoCodePair {
    compiler::parse::BaseTypeKind kind;
    std::string_view code;
};

constexpr std::array<TypeInfoCodePair, 15u> kTypeInfoCodes { {
    { compiler::parse::BaseTypeKind::Void, "v" },
    { compiler::parse::BaseTypeKind::Bool, "b" },
    { compiler::parse::BaseTypeKind::Int8, "a" },
    { compiler::parse::BaseTypeKind::UInt8, "h" },
    { compiler::parse::BaseTypeKind::Int16, "s" },
    { compiler::parse::BaseTypeKind::UInt16, "t" },
    { compiler::parse::BaseTypeKind::Int32, "i" },
    { compiler::parse::BaseTypeKind::UInt32, "j" },
    { compiler::parse::BaseTypeKind::Int64, "l" },
    { compiler::parse::BaseTypeKind::UInt64, "m" },
    { compiler::parse::BaseTypeKind::Char8, "Du" },
    { compiler::parse::BaseTypeKind::Char16, "Ds" },
    { compiler::parse::BaseTypeKind::Char32, "Di" },
    { compiler::parse::BaseTypeKind::Wchar, "w" },
    { compiler::parse::BaseTypeKind::LongDouble, "e" },
} };

struct BaseRttiEntry {
    std::string rttiSym;
    int64_t offsetFlags { 0 };
};

struct TypeInfoCtx {
    const compiler::parse::TranslationUnit* tu { nullptr };
    HIRModule* module { nullptr };
    std::unordered_set<std::string>* emitted { nullptr };
    const ABIInfo* abi { nullptr };
    std::vector<compiler::parse::Type>* pending { nullptr };
};

std::string lookupTypeInfoCode(compiler::parse::BaseTypeKind kind)
{
    for (const TypeInfoCodePair& entry : kTypeInfoCodes) {
        if (entry.kind == kind) {
            return std::string(entry.code);
        }
    }
    return "i";
}

compiler::parse::Type peelOnePointerLayer(const compiler::parse::Type& src)
{
    compiler::parse::Type pointee = src;
    pointee.isReference           = false;
    pointee.isRvalueRef           = false;
    pointee.pointerDepth          = static_cast<uint8_t>(src.pointerDepth - 1u);
    pointee.isConst               = src.isPointeeConst;
    pointee.isVolatile            = src.isPointeeVolatile;
    pointee.isPointeeConst        = false;
    pointee.isPointeeVolatile     = false;
    return pointee;
}

std::string computeTypeInfoRttiSymOnly(const compiler::parse::Type& type, const ABIInfo& abi)
{
    std::string rttiSym;
    std::string ztsSym;
    std::string ztsText;
    computeTypeInfoNames(type, abi, rttiSym, ztsSym, ztsText);
    return rttiSym;
}

void emitZtsGlobal(
    const std::string& ztsSym, const std::string& ztsText, HIRModule& module, std::unordered_set<std::string>& emitted)
{
    if (emitted.contains(ztsSym)) {
        return;
    }
    emitted.insert(ztsSym);
    std::vector<uint8_t> ztsBytes(ztsText.begin(), ztsText.end());
    ztsBytes.push_back(0u);
    HIRGlobal ztsG { ztsSym, SectionKind::Rodata, ztsBytes.size(), 1, std::move(ztsBytes), {}, ztsSym, true };
    module.globals.push_back(std::move(ztsG));
}

HIRGlobal makeBaseTypeInfoGlobal(
    const std::string& rttiSym, const std::string& ztsSym, uint64_t sizeBytes, const char* vtableSym)
{
    HIRGlobal tiGlobal;
    tiGlobal.symbolName = rttiSym;
    tiGlobal.section    = SectionKind::Rodata;
    tiGlobal.sizeBytes  = sizeBytes;
    tiGlobal.alignBytes = 8u;
    tiGlobal.bytes.assign(sizeBytes, 0u);
    tiGlobal.comdatGroup = rttiSym;
    tiGlobal.isWeak      = true;
    tiGlobal.relocations.push_back(HIRDataReloc { 0u, vtableSym, 16 });
    tiGlobal.relocations.push_back(HIRDataReloc { 8u, ztsSym, 0 });
    return tiGlobal;
}

void emitPointerTypeInfo(
    const compiler::parse::Type& type, const std::string& rttiSym, const std::string& ztsSym, TypeInfoCtx& ctx)
{
    const compiler::parse::Type pointee = peelOnePointerLayer(type);
    const std::string pointeeSym        = computeTypeInfoRttiSymOnly(pointee, *ctx.abi);
    ctx.pending->push_back(pointee);
    HIRGlobal tiGlobal = makeBaseTypeInfoGlobal(rttiSym, ztsSym, 32u, "_ZTVN10__cxxabiv119__pointer_type_infoE");
    uint32_t ptrFlags  = 0u;
    if (type.isPointeeConst) {
        ptrFlags |= 0x1u;
    }
    if (type.isPointeeVolatile) {
        ptrFlags |= 0x2u;
    }
    writeU32LE(tiGlobal.bytes, 16u, ptrFlags);
    tiGlobal.relocations.push_back(HIRDataReloc { 24u, pointeeSym, 0 });
    ctx.module->globals.push_back(std::move(tiGlobal));
}

int64_t computeVmiBaseOffsetFlags(const compiler::parse::StructDecl* sd, const compiler::parse::BaseClassSpec& bs)
{
    int64_t offVal = 0;
    if (bs.isVirtual) {
        for (size_t vk = 0u; vk < sd->virtualBases.size(); ++vk) {
            if (sd->virtualBases[vk].baseQualifiedName == bs.baseName) {
                offVal = -static_cast<int64_t>(24u + (vk * 8u));
                break;
            }
        }
    } else {
        offVal = static_cast<int64_t>(findDirectBaseSubobjOffset(sd, bs.baseName));
    }
    const uint32_t pubFlag  = (bs.access == compiler::parse::AccessSpecifier::Public) ? 0x2u : 0u;
    const uint32_t virtFlag = bs.isVirtual ? 0x1u : 0u;
    const uint64_t flags    = static_cast<uint64_t>(pubFlag | virtFlag);
    return static_cast<int64_t>((static_cast<uint64_t>(offVal) << 8u) | flags);
}

void emitVmiClassTypeInfo(
    const compiler::parse::StructDecl* sd, const std::string& rttiSym, const std::string& ztsSym, TypeInfoCtx& ctx)
{
    std::vector<BaseRttiEntry> entries;
    if (!sd->bases.empty()) {
        for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
            compiler::parse::Type baseT {};
            baseT.base       = compiler::parse::BaseTypeKind::Struct;
            baseT.structName = bs.baseName;
            ctx.pending->push_back(baseT);
            BaseRttiEntry entry {};
            entry.rttiSym     = computeTypeInfoRttiSymOnly(baseT, *ctx.abi);
            entry.offsetFlags = computeVmiBaseOffsetFlags(sd, bs);
            entries.push_back(std::move(entry));
        }
    } else {
        compiler::parse::Type baseT {};
        baseT.base       = compiler::parse::BaseTypeKind::Struct;
        baseT.structName = sd->baseStructName;
        ctx.pending->push_back(baseT);
        BaseRttiEntry entry {};
        entry.rttiSym     = computeTypeInfoRttiSymOnly(baseT, *ctx.abi);
        entry.offsetFlags = 0x2;
        entries.push_back(std::move(entry));
    }
    const uint64_t rttiSize = 24u + (entries.size() * 16u);
    const char* vmiVtbl     = "_ZTVN10__cxxabiv121__vmi_class_type_infoE";
    HIRGlobal tiGlobal      = makeBaseTypeInfoGlobal(rttiSym, ztsSym, rttiSize, vmiVtbl);
    const uint32_t vmiFlags = sd->virtualBases.empty() ? 0x0u : 0x2u;
    writeU32LE(tiGlobal.bytes, 16u, vmiFlags);
    writeU32LE(tiGlobal.bytes, 20u, static_cast<uint32_t>(entries.size()));
    for (size_t ei = 0u; ei < entries.size(); ++ei) {
        const uint64_t baseOff = 24u + (ei * 16u);
        tiGlobal.relocations.push_back(HIRDataReloc { baseOff, entries[ei].rttiSym, 0 });
        writeInt64LE(tiGlobal.bytes, baseOff + 8u, entries[ei].offsetFlags);
    }
    ctx.module->globals.push_back(std::move(tiGlobal));
}

void emitSingleClassTypeInfo(
    const compiler::parse::Type& type, const std::string& rttiSym, const std::string& ztsSym, TypeInfoCtx& ctx)
{
    const compiler::parse::StructDecl* sd
        = (type.base == compiler::parse::BaseTypeKind::Struct) ? findStructDecl(*ctx.tu, type.structName) : nullptr;
    // [Itanium C++ ABI §2.9.5] Choose __class_type_info, __si_class_type_info, or __vmi_class_type_info.
    if ((sd != nullptr) && (sd->bases.size() == 1u) && (!sd->bases[0].isVirtual)
        && (sd->bases[0].access == compiler::parse::AccessSpecifier::Public)) {
        compiler::parse::Type baseT {};
        baseT.base       = compiler::parse::BaseTypeKind::Struct;
        baseT.structName = sd->bases[0].baseName;
        ctx.pending->push_back(baseT);
        HIRGlobal tiGlobal = makeBaseTypeInfoGlobal(rttiSym, ztsSym, 24u, "_ZTVN10__cxxabiv120__si_class_type_infoE");
        tiGlobal.relocations.push_back(HIRDataReloc { 16u, computeTypeInfoRttiSymOnly(baseT, *ctx.abi), 0 });
        ctx.module->globals.push_back(std::move(tiGlobal));
        return;
    }
    if ((sd != nullptr) && ((!sd->bases.empty()) || (!sd->baseStructName.empty()))) {
        emitVmiClassTypeInfo(sd, rttiSym, ztsSym, ctx);
        return;
    }
    HIRGlobal tiGlobal = makeBaseTypeInfoGlobal(rttiSym, ztsSym, 24u, "_ZTVN10__cxxabiv117__class_type_infoE");
    ctx.module->globals.push_back(std::move(tiGlobal));
}

compiler::parse::Type chooseBitfieldUnitType(uint64_t unitBytes)
{
    compiler::parse::Type unitT {};
    unitT.base = compiler::parse::BaseTypeKind::UInt64;
    if (unitBytes <= 1u) {
        unitT.base = compiler::parse::BaseTypeKind::UInt8;
    } else if (unitBytes == 2u) {
        unitT.base = compiler::parse::BaseTypeKind::UInt16;
    } else if (unitBytes == 4u) {
        unitT.base = compiler::parse::BaseTypeKind::UInt32;
    } else {
        // Storage units larger than 4 bytes use UInt64.
    }
    return unitT;
}

void pushBaseSubobjectDestructors(const compiler::parse::StructDecl* sd, const compiler::parse::TranslationUnit& tu,
    const ABIInfo& abi, LoweringState& state, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    for (size_t idx = sd->bases.size(); idx > 0u; --idx) {
        if (sd->bases[idx - 1u].isVirtual) {
            continue;
        }
        const compiler::parse::StructDecl* bsd = findStructDecl(tu, sd->bases[idx - 1u].baseName);
        if ((bsd == nullptr) || (bsd->destructor == nullptr)) {
            continue;
        }
        const uint64_t bOff        = findDirectBaseSubobjOffset(sd, bsd->qualifiedName);
        const CtorDtorVariant bVar = bsd->virtualBases.empty() ? CtorDtorVariant::Complete : CtorDtorVariant::Base;
        std::unique_ptr<HIRExpr> addr
            = state.adjustPtrStatic(makeLocalSlotRef(0u, makeClassU64Type()), static_cast<int64_t>(bOff), false);
        std::unique_ptr<HIRCallExpr> call = makeVoidCall(abi.mangleDtorSymbol(*bsd->destructor, bVar), std::move(addr));
        call->callArgABIs.clear();
        outStmts.push_back(makeClassExprStmt(std::move(call)));
    }
}

void emitDestroyOwnFields(LoweringState& state, const compiler::parse::TranslationUnit& tu, const ABIInfo& abi,
    const compiler::parse::StructDecl* sd, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    // [ISO/IEC 14882:2024 §11.4.7/14] A union destructor never implicitly destroys variant members.
    if (sd->isUnion) {
        return;
    }
    const size_t ownEnd   = std::min(sd->ownFieldEndIndex, sd->fields.size());
    const size_t ownStart = std::min(sd->ownFieldStartIndex, ownEnd);
    for (size_t idx = ownEnd; idx > ownStart; --idx) {
        const compiler::parse::StructField& field = sd->fields[idx - 1u];
        if (!isStructNonPtrField(field)) {
            continue;
        }
        const compiler::parse::StructDecl* fsd = findStructDecl(tu, field.type.structName);
        if ((fsd == nullptr) || (fsd->destructor == nullptr)) {
            continue;
        }
        const uint64_t count  = (field.type.arrayLength > 0u) ? field.type.arrayLength : 1u;
        const uint64_t elemSz = (fsd->sizeBytes == 0u) ? 1u : fsd->sizeBytes;
        for (uint64_t elem = count; elem > 0u; --elem) {
            const uint64_t byteOff = field.offsetBytes + ((elem - 1u) * elemSz);
            std::unique_ptr<HIRExpr> addr
                = state.adjustPtrStatic(makeLocalSlotRef(0u, makeClassU64Type()), static_cast<int64_t>(byteOff), false);
            std::unique_ptr<HIRCallExpr> call
                = makeVoidCall(abi.mangleItaniumSymbol(*fsd->destructor), std::move(addr));
            call->callArgABIs.clear();
            outStmts.push_back(makeClassExprStmt(std::move(call)));
        }
    }
}

void emitDestroyVirtualBases(LoweringState& state, const compiler::parse::TranslationUnit& tu, const ABIInfo& abi,
    const compiler::parse::StructDecl* sd, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    for (size_t idx = sd->virtualBases.size(); idx > 0u; --idx) {
        const compiler::parse::BaseSubobjectInfo& vb = sd->virtualBases[idx - 1u];
        const compiler::parse::StructDecl* vbsd      = findStructDecl(tu, vb.baseQualifiedName);
        if ((vbsd == nullptr) || (vbsd->destructor == nullptr)) {
            continue;
        }
        std::unique_ptr<HIRExpr> addr = state.adjustPtrStatic(
            makeLocalSlotRef(0u, makeClassU64Type()), static_cast<int64_t>(vb.offsetBytes), false);
        std::unique_ptr<HIRCallExpr> call = makeVoidCall(abi.mangleItaniumSymbol(*vbsd->destructor), std::move(addr));
        call->callArgABIs.clear();
        outStmts.push_back(makeClassExprStmt(std::move(call)));
    }
}

} // namespace

void computeTypeInfoNames(const compiler::parse::Type& type, const ABIInfo& abi, std::string& outRttiSym,
    std::string& outZtsSym, std::string& outZtsText)
{
    compiler::parse::Type core = type;
    core.isReference           = false;
    core.isRvalueRef           = false;
    core.isConst               = false;
    core.isVolatile            = false;
    std::string ptrPrefix;
    while (core.pointerDepth > 0u) {
        ptrPrefix.push_back('P');
        if (core.isPointeeConst) {
            ptrPrefix.push_back('K');
        }
        if (core.isPointeeVolatile) {
            ptrPrefix.push_back('V');
        }
        core = peelOnePointerLayer(core);
    }
    if (core.base == compiler::parse::BaseTypeKind::Struct) {
        const std::string structZts = abi.mangleTypeInfoNameSymbol(core.structName);
        const std::string baseText  = (structZts.size() > 4u) ? structZts.substr(4u) : structZts;
        outZtsText                  = ptrPrefix + baseText;
        outRttiSym                  = "_ZTI" + outZtsText;
        outZtsSym                   = "_ZTS" + outZtsText;
        return;
    }
    outZtsText = ptrPrefix + lookupTypeInfoCode(core.base);
    outRttiSym = "_ZTI" + outZtsText;
    outZtsSym  = "_ZTS" + outZtsText;
}

std::string ensureTypeInfoGlobals(const compiler::parse::Type& type, const compiler::parse::TranslationUnit& tu,
    HIRModule& module, std::unordered_set<std::string>& emitted, const ABIInfo& abi)
{
    std::vector<compiler::parse::Type> pending;
    pending.push_back(type);
    TypeInfoCtx ctx {};
    ctx.tu      = &tu;
    ctx.module  = &module;
    ctx.emitted = &emitted;
    ctx.abi     = &abi;
    ctx.pending = &pending;

    std::string rootRttiSym;
    while (!pending.empty()) {
        const compiler::parse::Type cur = pending.back();
        pending.pop_back();
        std::string rttiSym;
        std::string ztsSym;
        std::string ztsText;
        computeTypeInfoNames(cur, abi, rttiSym, ztsSym, ztsText);
        if (rootRttiSym.empty()) {
            rootRttiSym = rttiSym;
        }
        emitZtsGlobal(ztsSym, ztsText, module, emitted);
        if (emitted.contains(rttiSym)) {
            continue;
        }
        emitted.insert(rttiSym);
        if (cur.isPointer()) {
            emitPointerTypeInfo(cur, rttiSym, ztsSym, ctx);
        } else {
            emitSingleClassTypeInfo(cur, rttiSym, ztsSym, ctx);
        }
    }
    return rootRttiSym;
}

std::unique_ptr<HIRExpr> LoweringState::emitExtractBitfield(std::unique_ptr<HIRExpr> rawUnit, uint32_t bitOffset,
    uint32_t bitWidth, const compiler::parse::Type& fieldType) const
{
    const compiler::parse::Type u64T = makeClassU64Type();
    const compiler::parse::Type i64T = makeClassI64Type();
    std::unique_ptr<HIRExpr> shifted = std::move(rawUnit);
    if (bitOffset > 0u) {
        shifted = makeBinaryI64(compiler::parse::BinaryOp::Shr, std::move(shifted),
            makeClassTypedIntConst(static_cast<int64_t>(bitOffset), u64T), u64T);
    }
    if ((bitWidth == 0u) || (bitWidth >= 64u)) {
        return shifted;
    }
    const uint64_t maskVal = (1ULL << bitWidth) - 1ULL;
    shifted                = makeBinaryI64(compiler::parse::BinaryOp::BitAnd, std::move(shifted),
                       makeClassTypedIntConst(static_cast<int64_t>(maskVal), u64T), u64T);
    if (!fieldType.isSigned()) {
        return shifted;
    }
    const int64_t shiftAmt       = static_cast<int64_t>(64u - bitWidth);
    std::unique_ptr<HIRExpr> shl = makeBinaryI64(
        compiler::parse::BinaryOp::Shl, std::move(shifted), makeClassTypedIntConst(shiftAmt, i64T), i64T);
    return makeBinaryI64(compiler::parse::BinaryOp::Shr, std::move(shl), makeClassTypedIntConst(shiftAmt, i64T), i64T);
}

// clean-allow: CC-002
std::unique_ptr<HIRExpr> LoweringState::emitStoreBitfield(std::unique_ptr<HIRExpr> addrExpr, uint64_t unitBytes,
    uint32_t bitOffset, uint32_t bitWidth, const compiler::parse::Type& fieldType, std::unique_ptr<HIRExpr> newVal)
{
    const compiler::parse::Type u64T  = makeClassU64Type();
    const compiler::parse::Type unitT = chooseBitfieldUnitType(unitBytes);
    const uint64_t clampedBytes       = (unitBytes > 8u) ? 8u : ((unitBytes == 0u) ? 4u : unitBytes);
    const uint8_t effBytes            = static_cast<uint8_t>(clampedBytes);

    auto seq      = std::make_unique<HIRSeqExpr>();
    seq->type     = fieldType.toTypeKind();
    seq->richType = fieldType;

    const uint32_t addrSlot = declareLocal("__bf_addr_" + std::to_string(func_.localTypes.size()), u64T);
    seq->stmts.push_back(makePtrSlotDecl(addrSlot, std::move(addrExpr)));
    const uint32_t valSlot = declareLocal("__bf_val_" + std::to_string(func_.localTypes.size()), u64T);
    seq->stmts.push_back(makePtrSlotDecl(valSlot, std::move(newVal)));

    auto curLoad       = std::make_unique<HIRLoadMemExpr>();
    curLoad->type      = unitT.toTypeKind();
    curLoad->richType  = u64T;
    curLoad->address   = makeLocalSlotRef(addrSlot, u64T);
    curLoad->sizeBytes = effBytes;
    curLoad->isSigned  = false;

    const uint64_t fieldMask = (bitWidth == 0u) ? 0ULL : ((bitWidth >= 64u) ? ~0ULL : ((1ULL << bitWidth) - 1ULL));
    const uint64_t clearMask = ~(fieldMask << bitOffset);

    std::unique_ptr<HIRExpr> cleared = makeBinaryI64(compiler::parse::BinaryOp::BitAnd, std::move(curLoad),
        makeClassTypedIntConst(static_cast<int64_t>(clearMask), u64T), u64T);
    std::unique_ptr<HIRExpr> insVal  = makeBinaryI64(compiler::parse::BinaryOp::BitAnd, makeLocalSlotRef(valSlot, u64T),
         makeClassTypedIntConst(static_cast<int64_t>(fieldMask), u64T), u64T);
    if (bitOffset > 0u) {
        insVal = makeBinaryI64(compiler::parse::BinaryOp::Shl, std::move(insVal),
            makeClassTypedIntConst(static_cast<int64_t>(bitOffset), u64T), u64T);
    }
    auto store       = std::make_unique<HIRStoreMemExpr>();
    store->type      = unitT.toTypeKind();
    store->richType  = unitT;
    store->address   = makeLocalSlotRef(addrSlot, u64T);
    store->value     = makeBinaryI64(compiler::parse::BinaryOp::BitOr, std::move(cleared), std::move(insVal), u64T);
    store->sizeBytes = effBytes;
    seq->stmts.push_back(makeClassExprStmt(std::move(store)));
    seq->result = emitExtractBitfield(makeLocalSlotRef(valSlot, u64T), 0u, bitWidth, fieldType);
    return seq;
}

void LoweringState::popAndDestroyScope(std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (dtorScopes_.empty()) {
        return;
    }
    std::vector<ScopeDtorEntry> entries = std::move(dtorScopes_.back());
    dtorScopes_.pop_back();
    const bool alreadyTerm = (!outStmts.empty())
        && ((dynamic_cast<const HIRReturnStmt*>(outStmts.back().get()) != nullptr)
            || (dynamic_cast<const HIRBreakStmt*>(outStmts.back().get()) != nullptr)
            || (dynamic_cast<const HIRContinueStmt*>(outStmts.back().get()) != nullptr));
    if (!alreadyTerm) {
        emitDestroyEntries(entries, outStmts);
    }
}

void LoweringState::emitDestroyStructMembersAndBase(
    const compiler::parse::StructDecl* sd, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (sd == nullptr) {
        return;
    }
    emitDestroyOwnFields(*this, tu_, abi_, sd, outStmts);
    // [Itanium C++ ABI §5.1.4] Direct non-virtual bases with virtual bases must use D2.
    pushBaseSubobjectDestructors(sd, tu_, abi_, *this, outStmts);
    if (destroyVirtualBases_) {
        emitDestroyVirtualBases(*this, tu_, abi_, sd, outStmts);
    }
}

bool LoweringState::hasActiveDtorsFrom(size_t minDepth) const
{
    for (size_t idx = minDepth; idx < dtorScopes_.size(); ++idx) {
        if (!dtorScopes_[idx].empty()) {
            return true;
        }
    }
    return false;
}

bool LoweringState::hasActiveDtors() const
{
    return hasActiveDtorsFrom(0u);
}

void LoweringState::emitDestroyEntries(
    const std::vector<ScopeDtorEntry>& entries, std::vector<std::unique_ptr<HIRStmt>>& outStmts) const
{
    for (size_t idx = entries.size(); idx > 0u; --idx) {
        const ScopeDtorEntry& entry = entries[idx - 1u];
        if (entry.isEndCatch) {
            auto call          = std::make_unique<HIRCallExpr>();
            call->type         = compiler::parse::TypeKind::Void;
            call->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
            call->calleeSymbol = "__cxa_end_catch";
            outStmts.push_back(makeClassExprStmt(std::move(call)));
            continue;
        }
        const compiler::parse::StructDecl* sd = findStructDecl(tu_, entry.structName);
        if ((sd == nullptr) || (sd->destructor == nullptr)) {
            continue;
        }
        const std::string dtorSym = abi_.mangleItaniumSymbol(*sd->destructor);
        const uint64_t count      = (entry.arrayCount > 0u) ? entry.arrayCount : 1u;
        const uint64_t elemSz     = (sd->sizeBytes == 0u) ? 1u : sd->sizeBytes;
        for (uint64_t elem = count; elem > 0u; --elem) {
            std::unique_ptr<HIRCallExpr> call
                = makeVoidCall(dtorSym, makeElemPtr(entry.localIndex, (elem - 1u) * elemSz));
            call->callArgABIs.clear();
            outStmts.push_back(makeClassExprStmt(std::move(call)));
        }
    }
}

void LoweringState::emitDestroyScopesDownTo(size_t minDepth, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    for (size_t idx = dtorScopes_.size(); idx > minDepth; --idx) {
        emitDestroyEntries(dtorScopes_[idx - 1u], outStmts);
    }
}

void LoweringState::registerTempDestructorIfExtended(uint32_t slotIdx, const compiler::parse::Type& objType)
{
    // [ISO/IEC 14882:2024 §8.6.5] Extend range-for initialiser temporaries to the enclosing loop scope (P2718R2).
    if ((!extendRangeForTemps_) || dtorScopes_.empty() || objType.isPointer() || objType.isReference
        || (objType.base != compiler::parse::BaseTypeKind::Struct)) {
        return;
    }
    const compiler::parse::StructDecl* sd = findStructDecl(tu_, objType.structName);
    if ((sd != nullptr) && sd->hasDestructor) {
        ScopeDtorEntry entry {};
        entry.localIndex = slotIdx;
        entry.structName = sd->qualifiedName;
        entry.arrayCount = objType.arrayLength;
        entry.isEndCatch = false;
        dtorScopes_.back().push_back(std::move(entry));
    }
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
