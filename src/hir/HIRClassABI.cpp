/**
 * @file HIRClassABI.cpp
 * @brief Class layout, RTTI, vtable, bit-field, NSDMI, and RAII destructor HIR lowering.
 */
#include "HIRInternal.hpp"

namespace compiler::hir_detail {

void appendIntBytes(std::vector<uint8_t>& out, uint64_t val, uint64_t sizeBytes)
{
    for (uint64_t i = 0; i < sizeBytes; ++i) {
        out.push_back(static_cast<uint8_t>((val >> (i * 8)) & 0xFFu));
    }
}

void writeInt64LE(std::vector<uint8_t>& out, uint64_t byteOffset, int64_t val)
{
    const uint64_t bits = static_cast<uint64_t>(val);
    for (uint64_t i = 0; i < 8u && (byteOffset + i) < out.size(); ++i) {
        out[byteOffset + i] = static_cast<uint8_t>((bits >> (i * 8u)) & 0xFFu);
    }
}

VtableLayoutInfo computeVtableLayout(const StructDecl* sd, const TranslationUnit& tu)
{
    VtableLayoutInfo info;
    if (sd == nullptr) {
        return info;
    }
    const uint64_t primaryPrefix = sd->virtualBases.size() * 8u;
    info.primaryAddrPoint = primaryPrefix + 16u;
    uint64_t cursor = info.primaryAddrPoint + sd->vtableMethods.size() * 8u;
    info.secAddrPoints.resize(sd->secondaryVtables.size(), 0u);
    auto addSecondaryInfo = [&](const BaseSubobjectInfo& sub) {
        if (sub.vptrIndex <= 0) {
            return;
        }
        const size_t secIdx = static_cast<size_t>(sub.vptrIndex - 1);
        if (secIdx >= sd->secondaryVtables.size() || info.secAddrPoints[secIdx] != 0u) {
            return;
        }
        const StructDecl* subSd = findStructDecl(tu, sub.baseQualifiedName);
        const uint64_t secPrefix = (subSd != nullptr ? subSd->virtualBases.size() : 0u) * 8u;
        info.secAddrPoints[secIdx] = cursor + secPrefix + 16u;
        cursor = info.secAddrPoints[secIdx] + sd->secondaryVtables[secIdx].size() * 8u;
    };
    for (const BaseSubobjectInfo& sub : sd->baseSubobjects) {
        addSecondaryInfo(sub);
    }
    for (const BaseSubobjectInfo& vb : sd->virtualBases) {
        addSecondaryInfo(vb);
    }
    info.totalBytes = cursor;
    return info;
}

uint64_t findDirectBaseSubobjOffset(const StructDecl* derivedSd, const std::string& baseName)
{
    if (derivedSd == nullptr) {
        return 0;
    }
    for (const BaseSubobjectInfo& sub : derivedSd->baseSubobjects) {
        if (sub.baseQualifiedName == baseName && sub.directParentName == derivedSd->qualifiedName) {
            return sub.offsetBytes;
        }
    }
    for (const BaseSubobjectInfo& sub : derivedSd->baseSubobjects) {
        if (sub.baseQualifiedName == baseName) {
            return sub.offsetBytes;
        }
    }
    return 0;
}

const FunctionDecl* findMatchingBaseCtorDecl(const StructDecl* bSd, const MemberInit* baseInit)
{
    if (bSd == nullptr) {
        return nullptr;
    }
    std::vector<const Expr*> initArgs;
    if (baseInit != nullptr && !baseInit->args.empty()) {
        initArgs.assign(baseInit->args.begin(), baseInit->args.end());
    }
    const size_t argCount = initArgs.size();
    // [ISO/IEC 14882:2024 §11.9.3] Same-class single-argument init must select copy/move ctor or trivial copy.
    if (argCount == 1u && initArgs[0] != nullptr) {
        const Type& arg0 = initArgs[0]->richType;
        if (arg0.base == BaseTypeKind::Struct && !arg0.isPointer() && arg0.structName == bSd->qualifiedName) {
            const FunctionDecl* bestCopy = nullptr;
            int bestCopyScore = -1;
            for (const FunctionDecl* m : bSd->methods) {
                if (m == nullptr || !m->isConstructor || m->isDeleted
                    || (bSd->isTemplateInstantiation && m->isDeclarationOnly && !m->isDefaulted)
                    || (bSd->isTemplateInstantiation && !m->isAnalyzed)) {
                    continue;
                }
                if (m->params.empty()) {
                    continue;
                }
                bool tailOptional = true;
                for (size_t k = 1; k < m->params.size(); ++k) {
                    if (m->params[k].defaultValue == nullptr) {
                        tailOptional = false;
                        break;
                    }
                }
                if (!tailOptional) {
                    continue;
                }
                const Type& pt = m->params[0].richType;
                if (pt.base == BaseTypeKind::Struct && !pt.isPointer() && pt.structName == bSd->qualifiedName) {
                    const bool preferMove = !initArgs[0]->isLValue || arg0.isRvalueRef;
                    int copyScore = (m->params.size() == 1u) ? 10 : 1;
                    if (preferMove && pt.isRvalueRef) {
                        copyScore += 20;
                    } else if (!preferMove && pt.isReference && !pt.isRvalueRef) {
                        copyScore += 20;
                    }
                    if (copyScore > bestCopyScore) {
                        bestCopyScore = copyScore;
                        bestCopy = m;
                    }
                }
            }
            return bestCopy;
        }
    }
    const FunctionDecl* bestMatch = nullptr;
    int bestScore = -1;
    for (const FunctionDecl* m : bSd->methods) {
        if (m == nullptr || !m->isConstructor || m->isDeleted
            || (bSd->isTemplateInstantiation && m->isDeclarationOnly && !m->isDefaulted)
            || (bSd->isTemplateInstantiation && !m->isAnalyzed)) {
            continue;
        }
        size_t required = 0;
        for (const ParamDecl& p : m->params) {
            if (p.defaultValue == nullptr) {
                ++required;
            }
        }
        if (argCount < required || argCount > m->params.size()) {
            continue;
        }
        int score = (m->params.size() == argCount) ? 10 : 1;
        for (size_t i = 0; i < argCount; ++i) {
            if (initArgs[i] == nullptr) {
                score -= 200;
                continue;
            }
            const Type& at = initArgs[i]->richType;
            const Type& pt = m->params[i].richType;
            if (pt.base == BaseTypeKind::NullPtr) {
                const auto* il = dynamic_cast<const IntLiteralExpr*>(initArgs[i]);
                const bool isNullLit = (at.base == BaseTypeKind::NullPtr)
                    || (il != nullptr && il->value == 0)
                    || (initArgs[i]->hasConstValue && initArgs[i]->constValue == 0 && at.isIntegral());
                score += isNullLit ? 100 : -200;
            } else if (at.base == pt.base && at.pointerDepth == pt.pointerDepth
                && (at.base != BaseTypeKind::Struct || at.structName == pt.structName)) {
                score += 100;
            } else if (at.isPointer() == pt.isPointer() && !pt.isPointer()
                && at.base != BaseTypeKind::Struct && pt.base != BaseTypeKind::Struct) {
                score += 10;
            } else if (at.isPointer() && pt.base == BaseTypeKind::Struct && !pt.isPointer()) {
                score -= 50;
            } else if (at.base == BaseTypeKind::Struct && !at.isPointer() && pt.isPointer()) {
                // [ISO/IEC 14882:2024 §11.9.3] Never pick a pointer ctor when initializing from a same-type struct value.
                score -= 100;
            }
        }
        if (score > bestScore) {
            bestScore = score;
            bestMatch = m;
        }
    }
    if (bestScore < 0) {
        return nullptr;
    }
    return bestMatch;
}

void computeTypeInfoNames(
    const Type& type,
    const ABIInfo& abi,
    std::string& outRttiSym,
    std::string& outZtsSym,
    std::string& outZtsText)
{
    Type core = type;
    core.isReference = false;
    core.isRvalueRef = false;
    core.isConst = false;
    core.isVolatile = false;
    if (core.pointerDepth > 0) {
        Type pointee = core;
        pointee.pointerDepth = static_cast<uint8_t>(core.pointerDepth - 1u);
        pointee.isConst = core.isPointeeConst;
        pointee.isVolatile = core.isPointeeVolatile;
        pointee.isPointeeConst = false;
        pointee.isPointeeVolatile = false;
        std::string pRtti;
        std::string pZts;
        std::string pText;
        computeTypeInfoNames(pointee, abi, pRtti, pZts, pText);
        std::string prefix = "P";
        if (core.isPointeeConst) {
            prefix.push_back('K');
        }
        if (core.isPointeeVolatile) {
            prefix.push_back('V');
        }
        outZtsText = prefix + pText;
        outRttiSym = "_ZTI" + outZtsText;
        outZtsSym = "_ZTS" + outZtsText;
        return;
    }
    if (core.base == BaseTypeKind::Struct) {
        outRttiSym = abi.mangleTypeInfoSymbol(core.structName);
        outZtsSym = abi.mangleTypeInfoNameSymbol(core.structName);
        outZtsText = (outZtsSym.size() > 4) ? outZtsSym.substr(4) : outZtsSym;
        return;
    }
    std::string code = "i";
    switch (core.base) {
    case BaseTypeKind::Void:
        code = "v";
        break;
    case BaseTypeKind::Bool:
        code = "b";
        break;
    case BaseTypeKind::Int8:
        code = "a";
        break;
    case BaseTypeKind::UInt8:
        code = "h";
        break;
    case BaseTypeKind::Int16:
        code = "s";
        break;
    case BaseTypeKind::UInt16:
        code = "t";
        break;
    case BaseTypeKind::Int32:
        code = "i";
        break;
    case BaseTypeKind::UInt32:
        code = "j";
        break;
    case BaseTypeKind::Int64:
        code = "l";
        break;
    case BaseTypeKind::UInt64:
        code = "m";
        break;
    case BaseTypeKind::Char8:
        code = "Du";
        break;
    case BaseTypeKind::Char16:
        code = "Ds";
        break;
    case BaseTypeKind::Char32:
        code = "Di";
        break;
    case BaseTypeKind::Wchar:
        code = "w";
        break;
    case BaseTypeKind::LongDouble:
        code = "e";
        break;
    default:
        code = "i";
        break;
    }
    outRttiSym = "_ZTI" + code;
    outZtsSym = "_ZTS" + code;
    outZtsText = code;
}

const StructDecl* findStructDecl(const TranslationUnit& tu, const std::string& structName)
{
    // [ISO/IEC 14882:2024 §6.2] Prefer complete struct definition over earlier forward declaration.
    const StructDecl* fallback = nullptr;
    for (const StructDecl* sd : tu.structs) {
        if (sd->qualifiedName == structName || sd->name == structName) {
            if (!sd->isForwardDecl) {
                return sd;
            }
            if (fallback == nullptr) {
                fallback = sd;
            }
        }
    }
    return fallback;
}

std::string ensureTypeInfoGlobals(
    const Type& type,
    const TranslationUnit& tu,
    HIRModule& module,
    std::unordered_set<std::string>& emitted,
    const ABIInfo& abi)
{
    std::string rttiSym;
    std::string ztsSym;
    std::string ztsText;
    computeTypeInfoNames(type, abi, rttiSym, ztsSym, ztsText);

    if (!emitted.contains(ztsSym)) {
        emitted.insert(ztsSym);
        std::vector<uint8_t> ztsBytes(ztsText.begin(), ztsText.end());
        ztsBytes.push_back(0u);
        HIRGlobal ztsG {
            ztsSym,
            SectionKind::Rodata,
            ztsBytes.size(),
            1,
            std::move(ztsBytes),
            { },
            ztsSym,
            true
        };
        module.globals.push_back(std::move(ztsG));
    }

    if (!emitted.contains(rttiSym)) {
        emitted.insert(rttiSym);
        if (type.isPointer()) {
            Type pointee = type;
            pointee.isReference = false;
            pointee.isRvalueRef = false;
            pointee.pointerDepth = static_cast<uint8_t>(type.pointerDepth - 1u);
            pointee.isConst = type.isPointeeConst;
            pointee.isVolatile = type.isPointeeVolatile;
            pointee.isPointeeConst = false;
            pointee.isPointeeVolatile = false;
            const std::string pointeeSym = ensureTypeInfoGlobals(pointee, tu, module, emitted, abi);
            HIRGlobal tiGlobal;
            tiGlobal.symbolName = rttiSym;
            tiGlobal.section = SectionKind::Rodata;
            tiGlobal.sizeBytes = 32u;
            tiGlobal.alignBytes = 8u;
            tiGlobal.bytes.assign(32u, 0u);
            tiGlobal.comdatGroup = rttiSym;
            tiGlobal.isWeak = true;
            tiGlobal.relocations.push_back(HIRDataReloc { 0u, "_ZTVN10__cxxabiv119__pointer_type_infoE", 16 });
            tiGlobal.relocations.push_back(HIRDataReloc { 8u, ztsSym, 0 });
            uint32_t ptrFlags = 0u;
            if (type.isPointeeConst) {
                ptrFlags |= 0x1u;
            }
            if (type.isPointeeVolatile) {
                ptrFlags |= 0x2u;
            }
            for (uint64_t b = 0; b < 4u; ++b) {
                tiGlobal.bytes[16u + b] = static_cast<uint8_t>((ptrFlags >> (b * 8u)) & 0xFFu);
            }
            tiGlobal.relocations.push_back(HIRDataReloc { 24u, pointeeSym, 0 });
            module.globals.push_back(std::move(tiGlobal));
            return rttiSym;
        }
        const StructDecl* sd = nullptr;
        if (type.base == BaseTypeKind::Struct && !type.isPointer()) {
            sd = findStructDecl(tu, type.structName);
        }

        // [Itanium C++ ABI §2.9.5] Choose __class_type_info, __si_class_type_info, or __vmi_class_type_info.
        if (sd != nullptr && sd->bases.size() == 1u && !sd->bases[0].isVirtual
            && sd->bases[0].access == AccessSpecifier::Public) {
            Type baseT { };
            baseT.base = BaseTypeKind::Struct;
            baseT.structName = sd->bases[0].baseName;
            const std::string baseRttiSym = ensureTypeInfoGlobals(baseT, tu, module, emitted, abi);
            HIRGlobal tiGlobal;
            tiGlobal.symbolName = rttiSym;
            tiGlobal.section = SectionKind::Rodata;
            tiGlobal.sizeBytes = 24u;
            tiGlobal.alignBytes = 8u;
            tiGlobal.bytes.assign(24u, 0u);
            tiGlobal.comdatGroup = rttiSym;
            tiGlobal.isWeak = true;
            tiGlobal.relocations.push_back(HIRDataReloc { 0u, "_ZTVN10__cxxabiv120__si_class_type_infoE", 16 });
            tiGlobal.relocations.push_back(HIRDataReloc { 8u, ztsSym, 0 });
            tiGlobal.relocations.push_back(HIRDataReloc { 16u, baseRttiSym, 0 });
            module.globals.push_back(std::move(tiGlobal));
        } else if (sd != nullptr && (!sd->bases.empty() || !sd->baseStructName.empty())) {
            struct BaseEntry {
                std::string rttiSym;
                int64_t offsetFlags;
            };
            std::vector<BaseEntry> entries;
            if (!sd->bases.empty()) {
                for (size_t bi = 0; bi < sd->bases.size(); ++bi) {
                    const BaseClassSpec& bs = sd->bases[bi];
                    Type baseT { };
                    baseT.base = BaseTypeKind::Struct;
                    baseT.structName = bs.baseName;
                    const std::string bSym = ensureTypeInfoGlobals(baseT, tu, module, emitted, abi);
                    int64_t offVal = 0;
                    if (bs.isVirtual) {
                        for (size_t vk = 0; vk < sd->virtualBases.size(); ++vk) {
                            if (sd->virtualBases[vk].baseQualifiedName == bs.baseName) {
                                offVal = -static_cast<int64_t>(24u + vk * 8u);
                                break;
                            }
                        }
                    } else {
                        offVal = static_cast<int64_t>(findDirectBaseSubobjOffset(sd, bs.baseName));
                    }
                    int64_t flags = (bs.access == AccessSpecifier::Public ? 0x2 : 0)
                        | (bs.isVirtual ? 0x1 : 0);
                    entries.push_back(BaseEntry { bSym, (offVal << 8) | flags });
                }
            } else {
                Type baseT { };
                baseT.base = BaseTypeKind::Struct;
                baseT.structName = sd->baseStructName;
                entries.push_back(BaseEntry { ensureTypeInfoGlobals(baseT, tu, module, emitted, abi), 0x2 });
            }

            const uint64_t rttiSize = 24u + entries.size() * 16u;
            HIRGlobal tiGlobal;
            tiGlobal.symbolName = rttiSym;
            tiGlobal.section = SectionKind::Rodata;
            tiGlobal.sizeBytes = rttiSize;
            tiGlobal.alignBytes = 8u;
            tiGlobal.bytes.assign(rttiSize, 0u);
            tiGlobal.comdatGroup = rttiSym;
            tiGlobal.isWeak = true;
            tiGlobal.relocations.push_back(HIRDataReloc { 0u, "_ZTVN10__cxxabiv121__vmi_class_type_infoE", 16 });
            tiGlobal.relocations.push_back(HIRDataReloc { 8u, ztsSym, 0 });
            // __flags at +16 (4B), __base_count at +20 (4B)
            const uint32_t vmiFlags = !sd->virtualBases.empty() ? 0x2u : 0x0u;
            const uint32_t baseCount = static_cast<uint32_t>(entries.size());
            for (uint64_t b = 0; b < 4u; ++b) {
                tiGlobal.bytes[16u + b] = static_cast<uint8_t>((vmiFlags >> (b * 8u)) & 0xFFu);
                tiGlobal.bytes[20u + b] = static_cast<uint8_t>((baseCount >> (b * 8u)) & 0xFFu);
            }
            for (size_t ei = 0; ei < entries.size(); ++ei) {
                const uint64_t baseOff = 24u + ei * 16u;
                tiGlobal.relocations.push_back(HIRDataReloc { baseOff, entries[ei].rttiSym, 0 });
                writeInt64LE(tiGlobal.bytes, baseOff + 8u, entries[ei].offsetFlags);
            }
            module.globals.push_back(std::move(tiGlobal));
        } else {
            // Keep 24B zero-padded tail so legacy Phase 2 EhThrow [cur+16] stays null-safe.
            const uint64_t rttiSize = 24u;
            HIRGlobal tiGlobal;
            tiGlobal.symbolName = rttiSym;
            tiGlobal.section = SectionKind::Rodata;
            tiGlobal.sizeBytes = rttiSize;
            tiGlobal.alignBytes = 8u;
            tiGlobal.bytes.assign(rttiSize, 0u);
            tiGlobal.comdatGroup = rttiSym;
            tiGlobal.isWeak = true;
            tiGlobal.relocations.push_back(HIRDataReloc { 0u, "_ZTVN10__cxxabiv117__class_type_infoE", 16 });
            tiGlobal.relocations.push_back(HIRDataReloc { 8u, ztsSym, 0 });
            module.globals.push_back(std::move(tiGlobal));
        }
    }
    return rttiSym;
}

const FunctionDecl* findFunctionDecl(const TranslationUnit& tu, const std::string& funcName)
{
    for (const FunctionDecl* fn : tu.functions) {
        const std::string qname = fn->qualifiedName.empty() ? fn->name : fn->qualifiedName;
        if (qname == funcName || fn->name == funcName) {
            return fn;
        }
    }
    for (const StructDecl* sd : tu.structs) {
        for (const FunctionDecl* method : sd->methods) {
            const std::string qname = method->qualifiedName.empty() ? method->name : method->qualifiedName;
            if (qname == funcName
                || (qname + "#" + std::to_string(method->params.size())) == funcName) {
                return method;
            }
        }
        for (const FunctionDecl* friendFn : sd->friendFunctions) {
            const std::string qname = friendFn->qualifiedName.empty() ? friendFn->name : friendFn->qualifiedName;
            if (qname == funcName || friendFn->name == funcName) {
                return friendFn;
            }
        }
    }
    return nullptr;
}

LoweringState::LoweringState(
    const TranslationUnit& tu,
    HIRModule& module,
    const std::unordered_map<std::string, std::string>& symbols,
    const std::unordered_map<std::string, std::string>& globalSymbols,
    HIRFunction& outFunc,
    const ABIInfo& abi,
    std::unordered_set<std::string>& emittedRtti)
    : tu_(tu)
    , module_(module)
    , symbols_(symbols)
    , globalSymbols_(globalSymbols)
    , func_(outFunc)
    , abi_(abi)
    , emittedRtti_(emittedRtti)
{
    scopes_.emplace_back();
}

uint64_t LoweringState::sizeOfType(const Type& t) const
{
    if (t.isReference) {
        return 8u;
    }
    uint64_t elemSz = 0;
    if (t.pointerDepth > 0 || t.isReference || t.base == BaseTypeKind::NullPtr) {
        elemSz = 8;
    } else if (t.base == BaseTypeKind::Struct) {
        elemSz = 8;
        if (const StructDecl* sd = findStructDecl(tu_, t.structName); sd != nullptr) {
            elemSz = sd->sizeBytes;
        }
    } else {
        elemSz = t.scalarSizeBytes();
    }
    if (t.arrayLength == 0) {
        return elemSz;
    }
    uint64_t totalCount = 1u;
    bool walkedCanonical = false;
    if (tu_.typeSystem != nullptr && t.canonicalType.isValid()) {
        QualType cur = t.canonicalType;
        bool first = true;
        while (cur.isValid() && tu_.typeSystem->kindOf(cur) == TypeNodeKind::Array) {
            walkedCanonical = true;
            const auto& arrNode = tu_.typeSystem->nodeOf(cur.id);
            const uint64_t dim = (arrNode.arrayLength > 0) ? arrNode.arrayLength : (first ? t.arrayLength : 1u);
            if (dim > 0) {
                totalCount *= dim;
            }
            cur = arrNode.elementType;
            first = false;
        }
    }
    if (!walkedCanonical) {
        totalCount = t.arrayLength;
    }
    return elemSz * totalCount;
}

uint32_t LoweringState::declareLocal(const std::string& name, const Type& richType)
{
    const uint32_t idx = static_cast<uint32_t>(func_.localTypes.size());
    func_.localTypes.push_back(richType.toTypeKind());
    func_.localRichTypes.push_back(richType);
    func_.localSizes.push_back(sizeOfType(richType));
    scopes_.back()[name] = idx;
    return idx;
}

bool LoweringState::findLocal(const std::string& name, uint32_t& outIndex) const
{
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        const auto found = it->find(name);
        if (found != it->end()) {
            outIndex = found->second;
            return true;
        }
    }
    return false;
}

void LoweringState::emitCopyBytes(
    std::unique_ptr<HIRExpr> dstAddr,
    std::unique_ptr<HIRExpr> srcAddr,
    uint64_t sizeBytes,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (sizeBytes == 0u) {
        return;
    }
    const uint32_t dstSlot = declareLocal("__cp_dst_" + std::to_string(func_.localTypes.size()), Type::fromTypeKind(TypeKind::Int64));
    auto dstDecl = std::make_unique<HIRVarDeclStmt>();
    dstDecl->localIndex = dstSlot;
    dstDecl->type = TypeKind::Int64;
    dstDecl->richType.base = BaseTypeKind::UInt64;
    dstDecl->initializer = std::move(dstAddr);
    outStmts.push_back(std::move(dstDecl));

    const uint32_t srcSlot = declareLocal("__cp_src_" + std::to_string(func_.localTypes.size()), Type::fromTypeKind(TypeKind::Int64));
    auto srcDecl = std::make_unique<HIRVarDeclStmt>();
    srcDecl->localIndex = srcSlot;
    srcDecl->type = TypeKind::Int64;
    srcDecl->richType.base = BaseTypeKind::UInt64;
    srcDecl->initializer = std::move(srcAddr);
    outStmts.push_back(std::move(srcDecl));

    uint64_t off = 0u;
    while (off < sizeBytes) {
        const uint64_t rem = sizeBytes - off;
        uint8_t chunk = 1u;
        if (rem >= 8u) {
            chunk = 8u;
        } else if (rem >= 4u) {
            chunk = 4u;
        } else if (rem >= 2u) {
            chunk = 2u;
        }
        auto makeOffsetPtr = [&](uint32_t slot) -> std::unique_ptr<HIRExpr> {
            auto base = std::make_unique<HIRLocalRef>();
            base->type = TypeKind::Int64;
            base->richType.base = BaseTypeKind::UInt64;
            base->localIndex = slot;
            if (off == 0u) {
                return base;
            }
            auto c = std::make_unique<HIRIntConst>();
            c->type = TypeKind::Int64;
            c->richType.base = BaseTypeKind::UInt64;
            c->value = static_cast<int64_t>(off);
            auto add = std::make_unique<HIRBinaryExpr>();
            add->type = TypeKind::Int64;
            add->richType.base = BaseTypeKind::UInt64;
            add->op = BinaryOp::Add;
            add->lhs = std::move(base);
            add->rhs = std::move(c);
            return add;
        };
        auto ld = std::make_unique<HIRLoadMemExpr>();
        ld->type = TypeKind::Int64;
        ld->richType.base = BaseTypeKind::UInt64;
        ld->address = makeOffsetPtr(srcSlot);
        ld->sizeBytes = chunk;
        ld->isSigned = false;

        auto st = std::make_unique<HIRStoreMemExpr>();
        st->type = TypeKind::Int64;
        st->richType.base = BaseTypeKind::UInt64;
        st->address = makeOffsetPtr(dstSlot);
        st->value = std::move(ld);
        st->sizeBytes = chunk;
        auto es = std::make_unique<HIRExprStmt>();
        es->expr = std::move(st);
        outStmts.push_back(std::move(es));
        off += chunk;
    }
}

void LoweringState::emitZeroBytes(
    std::unique_ptr<HIRExpr> dstAddr,
    uint64_t sizeBytes,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (sizeBytes == 0u) {
        return;
    }
    Type u64T { };
    u64T.base = BaseTypeKind::UInt64;
    const uint32_t dstSlot = declareLocal("__z_dst_" + std::to_string(func_.localTypes.size()), u64T);
    auto dstDecl = std::make_unique<HIRVarDeclStmt>();
    dstDecl->localIndex = dstSlot;
    dstDecl->type = TypeKind::Int64;
    dstDecl->richType = u64T;
    dstDecl->initializer = std::move(dstAddr);
    outStmts.push_back(std::move(dstDecl));

    uint64_t off = 0u;
    if (sizeBytes > 64u) {
        // [ISO/IEC 14882:2024 §9.4.1] Loop-zero large aggregates to bound IR size.
        const uint64_t loopEnd = (sizeBytes / 8u) * 8u;
        const uint32_t idxSlot = declareLocal("__z_idx_" + std::to_string(func_.localTypes.size()), u64T);
        auto idxDecl = std::make_unique<HIRVarDeclStmt>();
        idxDecl->localIndex = idxSlot;
        idxDecl->type = TypeKind::Int64;
        idxDecl->richType = u64T;
        auto z0 = std::make_unique<HIRIntConst>();
        z0->type = TypeKind::Int64;
        z0->richType = u64T;
        z0->value = 0;
        idxDecl->initializer = std::move(z0);
        outStmts.push_back(std::move(idxDecl));

        auto ws = std::make_unique<HIRWhileStmt>();
        auto idxCmp = std::make_unique<HIRLocalRef>();
        idxCmp->type = TypeKind::Int64;
        idxCmp->richType = u64T;
        idxCmp->localIndex = idxSlot;
        auto endConst = std::make_unique<HIRIntConst>();
        endConst->type = TypeKind::Int64;
        endConst->richType = u64T;
        endConst->value = static_cast<int64_t>(loopEnd);
        auto cond = std::make_unique<HIRBinaryExpr>();
        cond->type = TypeKind::Bool;
        cond->richType = Type::fromTypeKind(TypeKind::Bool);
        cond->op = BinaryOp::Lt;
        cond->lhs = std::move(idxCmp);
        cond->rhs = std::move(endConst);
        ws->condition = std::move(cond);

        auto baseRef = std::make_unique<HIRLocalRef>();
        baseRef->type = TypeKind::Int64;
        baseRef->richType = u64T;
        baseRef->localIndex = dstSlot;
        auto idxRef = std::make_unique<HIRLocalRef>();
        idxRef->type = TypeKind::Int64;
        idxRef->richType = u64T;
        idxRef->localIndex = idxSlot;
        auto elemAddr = std::make_unique<HIRBinaryExpr>();
        elemAddr->type = TypeKind::Int64;
        elemAddr->richType = u64T;
        elemAddr->op = BinaryOp::Add;
        elemAddr->lhs = std::move(baseRef);
        elemAddr->rhs = std::move(idxRef);
        auto zVal = std::make_unique<HIRIntConst>();
        zVal->type = TypeKind::Int64;
        zVal->richType = u64T;
        zVal->value = 0;
        auto st = std::make_unique<HIRStoreMemExpr>();
        st->type = TypeKind::Int64;
        st->richType = u64T;
        st->address = std::move(elemAddr);
        st->value = std::move(zVal);
        st->sizeBytes = 8u;
        auto stStmt = std::make_unique<HIRExprStmt>();
        stStmt->expr = std::move(st);
        ws->body.push_back(std::move(stStmt));

        auto idxIncL = std::make_unique<HIRLocalRef>();
        idxIncL->type = TypeKind::Int64;
        idxIncL->richType = u64T;
        idxIncL->localIndex = idxSlot;
        auto stepConst = std::make_unique<HIRIntConst>();
        stepConst->type = TypeKind::Int64;
        stepConst->richType = u64T;
        stepConst->value = 8;
        auto nextIdx = std::make_unique<HIRBinaryExpr>();
        nextIdx->type = TypeKind::Int64;
        nextIdx->richType = u64T;
        nextIdx->op = BinaryOp::Add;
        nextIdx->lhs = std::move(idxIncL);
        nextIdx->rhs = std::move(stepConst);
        auto assign = std::make_unique<HIRAssignExpr>();
        assign->type = TypeKind::Int64;
        assign->richType = u64T;
        assign->localIndex = idxSlot;
        assign->value = std::move(nextIdx);
        auto incStmt = std::make_unique<HIRExprStmt>();
        incStmt->expr = std::move(assign);
        ws->body.push_back(std::move(incStmt));

        outStmts.push_back(std::move(ws));
        off = loopEnd;
    }

    while (off < sizeBytes) {
        const uint64_t rem = sizeBytes - off;
        uint8_t chunk = 1u;
        if (rem >= 8u) {
            chunk = 8u;
        } else if (rem >= 4u) {
            chunk = 4u;
        } else if (rem >= 2u) {
            chunk = 2u;
        }
        auto base = std::make_unique<HIRLocalRef>();
        base->type = TypeKind::Int64;
        base->richType = u64T;
        base->localIndex = dstSlot;
        std::unique_ptr<HIRExpr> addr = std::move(base);
        if (off > 0u) {
            auto c = std::make_unique<HIRIntConst>();
            c->type = TypeKind::Int64;
            c->richType = u64T;
            c->value = static_cast<int64_t>(off);
            auto add = std::make_unique<HIRBinaryExpr>();
            add->type = TypeKind::Int64;
            add->richType = u64T;
            add->op = BinaryOp::Add;
            add->lhs = std::move(addr);
            add->rhs = std::move(c);
            addr = std::move(add);
        }
        auto zVal = std::make_unique<HIRIntConst>();
        zVal->type = TypeKind::Int64;
        zVal->richType = u64T;
        zVal->value = 0;
        auto st = std::make_unique<HIRStoreMemExpr>();
        st->type = TypeKind::Int64;
        st->richType = u64T;
        st->address = std::move(addr);
        st->value = std::move(zVal);
        st->sizeBytes = chunk;
        auto es = std::make_unique<HIRExprStmt>();
        es->expr = std::move(st);
        outStmts.push_back(std::move(es));
        off += chunk;
    }
}

bool LoweringState::structHasAnyNsdmi(const StructDecl* sd) const
{
    if (sd == nullptr) {
        return false;
    }
    for (const StructField& field : sd->fields) {
        if (field.defaultInit != nullptr) {
            return true;
        }
        if (field.type.base == BaseTypeKind::Struct && !field.type.isPointer()
            && !field.type.isReference && !field.type.isArray()) {
            const StructDecl* mSd = findStructDecl(tu_, field.type.structName);
            if (mSd != nullptr && mSd != sd) {
                if (symbols_.find(mSd->qualifiedName + "::__ctor#0") != symbols_.end()
                    || structHasAnyNsdmi(mSd)) {
                    return true;
                }
            }
        }
    }
    return false;
}

void LoweringState::emitStructDefaultMemberInits(
    const StructDecl* sd,
    uint32_t baseSlot,
    uint64_t baseOffset,
    const std::unordered_set<size_t>& skippedFields,
    bool alreadyZeroed,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts,
    bool baseIsPtr)
{
    if (sd == nullptr) {
        return;
    }
    auto makeFieldPtr = [&](uint64_t off) -> std::unique_ptr<HIRExpr> {
        if (baseIsPtr) {
            auto ref = std::make_unique<HIRLocalRef>();
            ref->type = TypeKind::Int64;
            ref->richType.base = BaseTypeKind::UInt64;
            ref->localIndex = baseSlot;
            return adjustPtrStatic(std::move(ref), static_cast<int64_t>(off), false);
        }
        return makeElemPtr(baseSlot, off);
    };
    auto isTrivialZeroExpr = [&](const auto& selfRef, const Expr* e) -> bool {
        if (e == nullptr) {
            return true;
        }
        if (const auto* il = dynamic_cast<const InitListExpr*>(e)) {
            if (il->elements.empty()) {
                return true;
            }
            if (il->elements.size() == 1u) {
                return selfRef(selfRef, il->elements[0]);
            }
            return false;
        }
        if (dynamic_cast<const NullLiteralExpr*>(e) != nullptr) {
            return true;
        }
        if (const auto* bl = dynamic_cast<const BoolLiteralExpr*>(e)) {
            return !bl->value;
        }
        if (const auto* iv = dynamic_cast<const IntLiteralExpr*>(e)) {
            return iv->value == 0;
        }
        return false;
    };
    for (size_t fi = 0; fi < sd->fields.size(); ++fi) {
        if (skippedFields.contains(fi)) {
            continue;
        }
        const StructField& field = sd->fields[fi];
        const uint64_t fieldOff = baseOffset + field.offsetBytes;
        if (field.defaultInit != nullptr) {
            const bool isStructField = field.type.base == BaseTypeKind::Struct
                && !field.type.isPointer() && !field.type.isReference;
            if (!isStructField && alreadyZeroed && isTrivialZeroExpr(isTrivialZeroExpr, field.defaultInit)) {
                continue;
            }
            if (field.type.isArray()) {
                const auto* il = dynamic_cast<const InitListExpr*>(field.defaultInit);
                if (il != nullptr && il->elements.empty() && !alreadyZeroed) {
                    emitZeroBytes(makeFieldPtr(fieldOff), sizeOfType(field.type), outStmts);
                }
                continue;
            }
            if (isStructField) {
                const StructDecl* mSd = findStructDecl(tu_, field.type.structName);
                const auto* il = dynamic_cast<const InitListExpr*>(field.defaultInit);
                if (il != nullptr && il->elements.empty()) {
                    if (!alreadyZeroed) {
                        emitZeroBytes(makeFieldPtr(fieldOff), sizeOfType(field.type), outStmts);
                    }
                    if (mSd != nullptr && mSd != sd) {
                        // [ISO/IEC 14882:2024 §11.9.3] Invoke member default constructor for empty braced NSDMI when present.
                        const auto ctorIt = symbols_.find(mSd->qualifiedName + "::__ctor#0");
                        if (ctorIt != symbols_.end()) {
                            const FunctionDecl* defaultCtor = nullptr;
                            for (const FunctionDecl* m : mSd->methods) {
                                if (m != nullptr && m->isConstructor && !m->isDeleted && m->params.empty()) {
                                    defaultCtor = m;
                                    break;
                                }
                            }
                            if (defaultCtor == nullptr
                                || (!defaultCtor->isDeleted && !(mSd->isTemplateInstantiation && !defaultCtor->isAnalyzed))) {
                                auto ccall = std::make_unique<HIRCallExpr>();
                                ccall->type = TypeKind::Void;
                                ccall->richType = Type::fromTypeKind(TypeKind::Void);
                                ccall->calleeSymbol = ctorIt->second;
                                ccall->args.push_back(makeFieldPtr(fieldOff));
                                ccall->callArgABIs.push_back(SysVParamABI { });
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(ccall);
                                outStmts.push_back(std::move(es));
                            }
                        } else {
                            emitStructDefaultMemberInits(mSd, baseSlot, fieldOff, { }, true, outStmts, baseIsPtr);
                        }
                    }
                } else {
                    const Expr* initVal = (il != nullptr && il->elements.size() == 1u)
                        ? il->elements[0]
                        : field.defaultInit;
                    if (initVal->richType.base == BaseTypeKind::Struct && !initVal->richType.isPointer()) {
                        if (mSd != nullptr && abi_.isNonTrivialForCalls(mSd, &tu_)) {
                            // [ISO/IEC 14882:2024 §11.9.3] Direct-construct or copy/move non-trivial struct NSDMI in place.
                            if (!initVal->isLValue && !initVal->richType.isReference
                                && dynamic_cast<const CallExpr*>(initVal) != nullptr) {
                                std::unique_ptr<HIRExpr> savedDest = std::move(directStructDest_);
                                const bool savedConsumed = directStructConsumed_;
                                directStructDest_ = makeFieldPtr(fieldOff);
                                directStructConsumed_ = false;
                                auto lowered = lowerExpr(initVal);
                                const bool consumed = directStructConsumed_;
                                directStructDest_ = std::move(savedDest);
                                directStructConsumed_ = savedConsumed;
                                if (consumed) {
                                    auto es = std::make_unique<HIRExprStmt>();
                                    es->expr = std::move(lowered);
                                    outStmts.push_back(std::move(es));
                                } else {
                                    emitStructCopyOrMove(mSd, makeFieldPtr(fieldOff), std::move(lowered), true, outStmts);
                                }
                            } else {
                                const bool preferMove = !initVal->isLValue || initVal->richType.isRvalueRef;
                                emitStructCopyOrMove(mSd, makeFieldPtr(fieldOff), lowerStructAddr(initVal), preferMove, outStmts);
                            }
                        } else {
                            emitCopyBytes(
                                makeFieldPtr(fieldOff),
                                lowerStructAddr(initVal),
                                sizeOfType(field.type),
                                outStmts);
                        }
                    }
                }
                continue;
            }
            const Expr* initExpr = field.defaultInit;
            bool zeroInit = false;
            if (const auto* il = dynamic_cast<const InitListExpr*>(initExpr)) {
                if (il->elements.empty()) {
                    zeroInit = true;
                } else if (il->elements.size() == 1u) {
                    initExpr = il->elements[0];
                } else {
                    continue;
                }
            }
            std::unique_ptr<HIRExpr> valExpr;
            if (zeroInit) {
                auto z = std::make_unique<HIRIntConst>();
                z->type = TypeKind::Int64;
                z->richType.base = BaseTypeKind::Int64;
                z->value = 0;
                valExpr = wrapImplicitCast(std::move(z), field.type);
            } else if (field.type.isReference && dynamic_cast<const CallExpr*>(initExpr) == nullptr) {
                // [ISO/IEC 14882:2024 §11.9.3] Reference default member initializer binds to the lvalue address.
                valExpr = adjustStructPtrConversion(
                    lowerLValueAddr(initExpr),
                    initExpr->richType,
                    field.type,
                    false);
            } else {
                valExpr = wrapImplicitCast(lowerExpr(initExpr), field.type);
            }
            if (field.isBitfield) {
                auto bfExpr = emitStoreBitfield(
                    makeFieldPtr(fieldOff),
                    std::max<uint64_t>(1u, sizeOfType(field.type)),
                    field.bitOffset,
                    field.bitfieldWidthBits,
                    field.type,
                    std::move(valExpr));
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(bfExpr);
                outStmts.push_back(std::move(es));
                continue;
            }
            auto store = std::make_unique<HIRStoreMemExpr>();
            store->type = field.type.toTypeKind();
            store->richType = field.type;
            store->address = makeFieldPtr(fieldOff);
            store->value = std::move(valExpr);
            store->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, field.type.scalarSizeBytes())));
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(store);
            outStmts.push_back(std::move(es));
        } else if (field.type.base == BaseTypeKind::Struct && !field.type.isPointer()
            && !field.type.isReference && !field.type.isArray()) {
            const StructDecl* mSd = findStructDecl(tu_, field.type.structName);
            if (mSd != nullptr && mSd != sd) {
                // [ISO/IEC 14882:2024 §11.9.3] Invoke member default constructor when present; otherwise recurse NSDMIs.
                const auto ctorIt = symbols_.find(mSd->qualifiedName + "::__ctor#0");
                if (ctorIt != symbols_.end()) {
                    const FunctionDecl* defaultCtor = nullptr;
                    for (const FunctionDecl* m : mSd->methods) {
                        if (m != nullptr && m->isConstructor && !m->isDeleted && m->params.empty()) {
                            defaultCtor = m;
                            break;
                        }
                    }
                    if (defaultCtor == nullptr
                        || (!defaultCtor->isDeleted && !(mSd->isTemplateInstantiation && !defaultCtor->isAnalyzed))) {
                        auto ccall = std::make_unique<HIRCallExpr>();
                        ccall->type = TypeKind::Void;
                        ccall->richType = Type::fromTypeKind(TypeKind::Void);
                        ccall->calleeSymbol = ctorIt->second;
                        ccall->args.push_back(makeFieldPtr(fieldOff));
                        ccall->callArgABIs.push_back(SysVParamABI { });
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(ccall);
                        outStmts.push_back(std::move(es));
                    }
                } else {
                    emitStructDefaultMemberInits(mSd, baseSlot, fieldOff, { }, alreadyZeroed, outStmts, baseIsPtr);
                }
            }
        }
    }
}

void LoweringState::emitAggregateInitToPtr(
    const StructDecl* sd,
    uint32_t dstPtrSlot,
    const std::vector<Expr*>& args,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (sd == nullptr) {
        return;
    }
    // [ISO/IEC 14882:2024 §9.4.2] Parenthesized aggregate initialization zeroes storage, then binds bases and fields.
    auto makeDstRef = [&]() -> std::unique_ptr<HIRExpr> {
        auto ref = std::make_unique<HIRLocalRef>();
        ref->type = TypeKind::Int64;
        ref->richType.base = BaseTypeKind::UInt64;
        ref->localIndex = dstPtrSlot;
        return ref;
    };
    auto isSameOrDerivedStruct = [&](const Type& exprTy, const StructDecl* targetSd) -> bool {
        if (targetSd == nullptr || exprTy.base != BaseTypeKind::Struct || exprTy.isPointer()) {
            return false;
        }
        if (exprTy.structName == targetSd->qualifiedName) {
            return true;
        }
        const StructDecl* exprSd = findStructDecl(tu_, exprTy.structName);
        if (exprSd == nullptr) {
            return false;
        }
        for (const BaseSubobjectInfo& sub : exprSd->baseSubobjects) {
            if (sub.baseQualifiedName == targetSd->qualifiedName) {
                return true;
            }
        }
        return false;
    };
    auto peelArrayElemType = [&](const Type& arrT) -> Type {
        if (arrT.canonicalType.isValid() && tu_.typeSystem != nullptr
            && tu_.typeSystem->kindOf(arrT.canonicalType) == TypeNodeKind::Array) {
            return tu_.typeSystem->toLegacyType(tu_.typeSystem->nodeOf(arrT.canonicalType.id).elementType);
        }
        Type elemT = arrT;
        elemT.arrayLength = 0;
        elemT.isUnboundedArray = false;
        elemT.arrayLengthParam.clear();
        elemT.arrayLengthExpr = nullptr;
        elemT.canonicalType = QualType { };
        return elemT;
    };

    const uint64_t totalSz = std::max<uint64_t>(1u, sd->sizeBytes);
    emitZeroBytes(makeDstRef(), totalSz, outStmts);

    size_t argIdx = 0u;
    std::unordered_set<size_t> initializedFields;
    const size_t ownStart = std::min(sd->ownFieldStartIndex, sd->fields.size());
    const size_t ownEnd = std::min(sd->ownFieldEndIndex, sd->fields.size());

    for (const BaseClassSpec& bs : sd->bases) {
        if (argIdx >= args.size()) {
            break;
        }
        Expr* arg = args[argIdx++];
        if (arg == nullptr) {
            continue;
        }
        const StructDecl* bSd = findStructDecl(tu_, bs.baseName);
        const uint64_t baseOff = findDirectBaseSubobjOffset(sd, bs.baseName);
        auto baseAddr = adjustPtrStatic(makeDstRef(), static_cast<int64_t>(baseOff), false);
        if (bSd != nullptr) {
            for (size_t fi = 0; fi < ownStart; ++fi) {
                const uint64_t fOff = sd->fields[fi].offsetBytes;
                if (fOff >= baseOff && fOff < baseOff + std::max<uint64_t>(1u, bSd->sizeBytes)) {
                    initializedFields.insert(fi);
                }
            }
            MemberInit synMi;
            synMi.memberName = bSd->qualifiedName;
            synMi.value = arg;
            synMi.args.push_back(arg);
            if (isSameOrDerivedStruct(arg->richType, bSd)) {
                auto srcAddr = lowerStructAddr(arg);
                if (srcAddr != nullptr && dynamic_cast<const HIRIntConst*>(srcAddr.get()) == nullptr) {
                    if (abi_.isNonTrivialForCalls(bSd, &tu_)) {
                        const bool preferMove = !arg->isLValue || arg->richType.isRvalueRef;
                        emitStructCopyOrMove(bSd, std::move(baseAddr), std::move(srcAddr), preferMove, outStmts);
                    } else {
                        emitCopyBytes(std::move(baseAddr), std::move(srcAddr), std::max<uint64_t>(1u, bSd->sizeBytes), outStmts);
                    }
                }
            } else if (const FunctionDecl* bCtor = findMatchingBaseCtorDecl(bSd, &synMi); bCtor != nullptr) {
                auto bCall = std::make_unique<HIRCallExpr>();
                bCall->type = TypeKind::Void;
                bCall->richType = Type::fromTypeKind(TypeKind::Void);
                bCall->calleeSymbol = abi_.mangleCtorSymbol(*bCtor, CtorDtorVariant::Complete);
                bCall->args.push_back(std::move(baseAddr));
                bCall->callArgABIs.push_back(SysVParamABI { });
                if (!bCtor->params.empty()) {
                    const Type& pT = bCtor->params[0].richType;
                    bCall->args.push_back(lowerArgForParam(arg, pT));
                    bCall->callArgABIs.push_back(abi_.classifySysVType(pT, &tu_));
                } else {
                    bCall->args.push_back(lowerExpr(arg));
                    bCall->callArgABIs.push_back(SysVParamABI { });
                }
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(bCall);
                outStmts.push_back(std::move(es));
            } else {
                Type ptrT { };
                ptrT.base = BaseTypeKind::UInt64;
                const uint32_t subPtrSlot = declareLocal(
                    "__agg_base_" + std::to_string(func_.localTypes.size()),
                    ptrT);
                auto saveSub = std::make_unique<HIRVarDeclStmt>();
                saveSub->type = TypeKind::Int64;
                saveSub->richType = ptrT;
                saveSub->localIndex = subPtrSlot;
                saveSub->initializer = std::move(baseAddr);
                outStmts.push_back(std::move(saveSub));
                emitAggregateInitToPtr(bSd, subPtrSlot, { arg }, outStmts);
            }
        }
    }

    for (size_t fi = ownStart; fi < ownEnd && argIdx < args.size(); ++fi) {
        Expr* arg = args[argIdx++];
        if (arg == nullptr) {
            continue;
        }
        const StructField& field = sd->fields[fi];
        initializedFields.insert(fi);
        auto makeFieldAddr = [&]() -> std::unique_ptr<HIRExpr> {
            return adjustPtrStatic(makeDstRef(), static_cast<int64_t>(field.offsetBytes), false);
        };
        if (field.isBitfield) {
            auto bf = emitStoreBitfield(
                makeFieldAddr(),
                std::max<uint64_t>(1u, field.type.scalarSizeBytes()),
                field.bitOffset,
                field.bitfieldWidthBits,
                field.type,
                wrapImplicitCast(lowerExpr(arg), field.type));
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(bf);
            outStmts.push_back(std::move(es));
        } else if (field.type.isArray() && !field.type.isPointer()) {
            const Type elemT = peelArrayElemType(field.type);
            const uint64_t elemSz = std::max<uint64_t>(1u, sizeOfType(elemT));
            if (const auto* strLit = dynamic_cast<const StringLiteralExpr*>(arg)) {
                const uint64_t copyLen = std::min<uint64_t>(
                    field.type.arrayLength,
                    static_cast<uint64_t>(strLit->value.size()) + 1u);
                emitCopyBytes(makeFieldAddr(), lowerExpr(strLit), copyLen, outStmts);
            } else if (const auto* il = dynamic_cast<const InitListExpr*>(arg)) {
                for (size_t ei = 0; ei < il->elements.size() && ei < field.type.arrayLength; ++ei) {
                    auto elemAddr = adjustPtrStatic(
                        makeDstRef(),
                        static_cast<int64_t>(field.offsetBytes + ei * elemSz),
                        false);
                    if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                        emitCopyBytes(std::move(elemAddr), lowerStructAddr(il->elements[ei]), elemSz, outStmts);
                    } else {
                        auto st = std::make_unique<HIRStoreMemExpr>();
                        st->type = elemT.toTypeKind();
                        st->richType = elemT;
                        st->address = std::move(elemAddr);
                        st->value = wrapImplicitCast(lowerExpr(il->elements[ei]), elemT);
                        st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemT.scalarSizeBytes())));
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(st);
                        outStmts.push_back(std::move(es));
                    }
                }
            }
        } else if (field.type.isReference) {
            std::unique_ptr<HIRExpr> refAddr;
            if (auto lv = lowerLValueAddr(arg)) {
                refAddr = adjustStructPtrConversion(std::move(lv), arg->richType, field.type, false);
            } else {
                // [ISO/IEC 14882:2024 §6.7.7] Materialize a temporary object for prvalue bound to reference member.
                Type valT = field.type;
                valT.isReference = false;
                valT.isRvalueRef = false;
                const uint32_t tmpSlot = declareLocal(
                    "__agg_reftmp_" + std::to_string(func_.localTypes.size()),
                    valT);
                auto tmpDecl = std::make_unique<HIRVarDeclStmt>();
                tmpDecl->type = valT.toTypeKind();
                tmpDecl->richType = valT;
                tmpDecl->localIndex = tmpSlot;
                if (valT.base == BaseTypeKind::Struct && !valT.isPointer() && !valT.isArray()) {
                    outStmts.push_back(std::move(tmpDecl));
                    auto tmpAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    tmpAddr->type = TypeKind::Int64;
                    tmpAddr->richType.base = BaseTypeKind::UInt64;
                    tmpAddr->localIndex = tmpSlot;
                    emitCopyBytes(std::move(tmpAddr), lowerStructAddr(arg), std::max<uint64_t>(1u, sizeOfType(valT)), outStmts);
                } else {
                    tmpDecl->initializer = wrapImplicitCast(lowerExpr(arg), valT);
                    outStmts.push_back(std::move(tmpDecl));
                }
                auto addrOf = std::make_unique<HIRAddrOfLocalExpr>();
                addrOf->type = TypeKind::Int64;
                addrOf->richType.base = BaseTypeKind::UInt64;
                addrOf->localIndex = tmpSlot;
                refAddr = std::move(addrOf);
            }
            auto st = std::make_unique<HIRStoreMemExpr>();
            st->type = TypeKind::Int64;
            st->richType = field.type;
            st->address = makeFieldAddr();
            st->value = std::move(refAddr);
            st->sizeBytes = 8u;
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(st);
            outStmts.push_back(std::move(es));
        } else if (field.type.base == BaseTypeKind::Struct && !field.type.isPointer()) {
            const StructDecl* fSd = findStructDecl(tu_, field.type.structName);
            MemberInit synMi;
            synMi.memberName = field.name;
            synMi.value = arg;
            synMi.args.push_back(arg);
            if (isSameOrDerivedStruct(arg->richType, fSd)) {
                auto srcAddr = lowerStructAddr(arg);
                if (srcAddr != nullptr && dynamic_cast<const HIRIntConst*>(srcAddr.get()) == nullptr) {
                    if (fSd != nullptr && abi_.isNonTrivialForCalls(fSd, &tu_)) {
                        const bool preferMove = !arg->isLValue || arg->richType.isRvalueRef;
                        emitStructCopyOrMove(fSd, makeFieldAddr(), std::move(srcAddr), preferMove, outStmts);
                    } else {
                        emitCopyBytes(makeFieldAddr(), std::move(srcAddr), std::max<uint64_t>(1u, sizeOfType(field.type)), outStmts);
                    }
                }
            } else if (const FunctionDecl* fCtor = (fSd != nullptr) ? findMatchingBaseCtorDecl(fSd, &synMi) : nullptr; fCtor != nullptr) {
                auto fCall = std::make_unique<HIRCallExpr>();
                fCall->type = TypeKind::Void;
                fCall->richType = Type::fromTypeKind(TypeKind::Void);
                fCall->calleeSymbol = abi_.mangleCtorSymbol(*fCtor, CtorDtorVariant::Complete);
                fCall->args.push_back(makeFieldAddr());
                fCall->callArgABIs.push_back(SysVParamABI { });
                if (!fCtor->params.empty()) {
                    const Type& pT = fCtor->params[0].richType;
                    fCall->args.push_back(lowerArgForParam(arg, pT));
                    fCall->callArgABIs.push_back(abi_.classifySysVType(pT, &tu_));
                } else {
                    fCall->args.push_back(lowerExpr(arg));
                    fCall->callArgABIs.push_back(SysVParamABI { });
                }
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(fCall);
                outStmts.push_back(std::move(es));
            } else if (fSd != nullptr) {
                Type ptrT { };
                ptrT.base = BaseTypeKind::UInt64;
                const uint32_t subPtrSlot = declareLocal(
                    "__agg_fld_" + std::to_string(func_.localTypes.size()),
                    ptrT);
                auto saveSub = std::make_unique<HIRVarDeclStmt>();
                saveSub->type = TypeKind::Int64;
                saveSub->richType = ptrT;
                saveSub->localIndex = subPtrSlot;
                saveSub->initializer = makeFieldAddr();
                outStmts.push_back(std::move(saveSub));
                emitAggregateInitToPtr(fSd, subPtrSlot, { arg }, outStmts);
            }
        } else {
            auto st = std::make_unique<HIRStoreMemExpr>();
            st->type = field.type.toTypeKind();
            st->richType = field.type;
            st->address = makeFieldAddr();
            st->value = wrapImplicitCast(lowerExpr(arg), field.type);
            st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, field.type.scalarSizeBytes())));
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(st);
            outStmts.push_back(std::move(es));
        }
    }

    emitStructDefaultMemberInits(sd, dstPtrSlot, 0u, initializedFields, true, outStmts, true);
}

void LoweringState::emitStructCopyOrMove(
    const StructDecl* sd,
    std::unique_ptr<HIRExpr> dstPtr,
    std::unique_ptr<HIRExpr> srcPtr,
    bool preferMove,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts,
    bool skipSelfCtor)
{
    if (sd == nullptr) {
        return;
    }
    if (!skipSelfCtor) {
        // [ISO/IEC 14882:2024 §11.4.5.3] Prefer move constructor for rvalue/xvalue sources.
        const FunctionDecl* moveCtor = nullptr;
        const FunctionDecl* copyCtor = nullptr;
        for (const FunctionDecl* m : sd->methods) {
            if (m == nullptr || !m->isConstructor || m->isDeleted
                || (sd->isTemplateInstantiation && m->isDeclarationOnly && !m->isDefaulted)
                || (sd->isTemplateInstantiation && !m->isAnalyzed) || m->params.size() != 1u) {
                continue;
            }
            const Type& p0 = m->params[0].richType;
            if (p0.base == BaseTypeKind::Struct && !p0.isPointer()
                && p0.isReference && p0.structName == sd->qualifiedName) {
                if (p0.isRvalueRef) {
                    moveCtor = m;
                } else {
                    copyCtor = m;
                }
            }
        }
        const FunctionDecl* chosen = (preferMove && moveCtor != nullptr)
            ? moveCtor
            : (copyCtor != nullptr ? copyCtor : moveCtor);
        if (chosen != nullptr) {
            auto cc = std::make_unique<HIRCallExpr>();
            cc->type = TypeKind::Void;
            cc->richType = Type::fromTypeKind(TypeKind::Void);
            cc->calleeSymbol = abi_.mangleCtorSymbol(*chosen, CtorDtorVariant::Complete);
            cc->args.push_back(std::move(dstPtr));
            cc->args.push_back(std::move(srcPtr));
            cc->callArgABIs.push_back(SysVParamABI { });
            cc->callArgABIs.push_back(SysVParamABI { });
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(cc);
            outStmts.push_back(std::move(es));
            return;
        }
    }
    if (!abi_.isNonTrivialForCalls(sd, &tu_)) {
        emitCopyBytes(std::move(dstPtr), std::move(srcPtr), sd->sizeBytes, outStmts);
        return;
    }

    Type ptrT { };
    ptrT.base = BaseTypeKind::UInt64;
    const uint32_t dstSlot = declareLocal("__scpy_dst_" + std::to_string(func_.localTypes.size()), ptrT);
    const uint32_t srcSlot = declareLocal("__scpy_src_" + std::to_string(func_.localTypes.size()), ptrT);
    auto dstDecl = std::make_unique<HIRVarDeclStmt>();
    dstDecl->localIndex = dstSlot;
    dstDecl->type = TypeKind::Int64;
    dstDecl->richType = ptrT;
    dstDecl->initializer = std::move(dstPtr);
    outStmts.push_back(std::move(dstDecl));
    auto srcDecl = std::make_unique<HIRVarDeclStmt>();
    srcDecl->localIndex = srcSlot;
    srcDecl->type = TypeKind::Int64;
    srcDecl->richType = ptrT;
    srcDecl->initializer = std::move(srcPtr);
    outStmts.push_back(std::move(srcDecl));

    auto makeSlotPtr = [&](uint32_t slot, uint64_t off) -> std::unique_ptr<HIRExpr> {
        auto ref = std::make_unique<HIRLocalRef>();
        ref->type = TypeKind::Int64;
        ref->richType = ptrT;
        ref->localIndex = slot;
        return adjustPtrStatic(std::move(ref), static_cast<int64_t>(off), false);
    };

    // Byte-copy trivial fields, vptrs, and padding before invoking non-trivial subobject constructors.
    emitCopyBytes(makeSlotPtr(dstSlot, 0u), makeSlotPtr(srcSlot, 0u), sd->sizeBytes, outStmts);

    for (const BaseClassSpec& base : sd->bases) {
        if (base.isVirtual) {
            continue;
        }
        const StructDecl* bsd = findStructDecl(tu_, base.baseName);
        if (bsd != nullptr && abi_.isNonTrivialForCalls(bsd, &tu_)) {
            const uint64_t bOff = findDirectBaseSubobjOffset(sd, bsd->qualifiedName);
            emitStructCopyOrMove(bsd, makeSlotPtr(dstSlot, bOff), makeSlotPtr(srcSlot, bOff), preferMove, outStmts);
        }
    }
    for (const BaseSubobjectInfo& vb : sd->virtualBases) {
        const StructDecl* vbsd = findStructDecl(tu_, vb.baseQualifiedName);
        if (vbsd != nullptr && abi_.isNonTrivialForCalls(vbsd, &tu_)) {
            emitStructCopyOrMove(
                vbsd,
                makeSlotPtr(dstSlot, vb.offsetBytes),
                makeSlotPtr(srcSlot, vb.offsetBytes),
                preferMove,
                outStmts);
        }
    }
    for (const StructField& f : sd->fields) {
        if (f.type.base != BaseTypeKind::Struct || f.type.isPointer() || f.type.isReference) {
            continue;
        }
        const StructDecl* fsd = findStructDecl(tu_, f.type.structName);
        if (fsd == nullptr || fsd == sd || !abi_.isNonTrivialForCalls(fsd, &tu_)) {
            continue;
        }
        const uint64_t count = f.type.isArray() && f.type.arrayLength > 0 ? f.type.arrayLength : 1u;
        const uint64_t elemSz = fsd->sizeBytes == 0 ? 1u : fsd->sizeBytes;
        for (uint64_t k = 0; k < count; ++k) {
            const uint64_t off = f.offsetBytes + k * elemSz;
            emitStructCopyOrMove(fsd, makeSlotPtr(dstSlot, off), makeSlotPtr(srcSlot, off), preferMove, outStmts);
        }
    }
}

void LoweringState::emitStructCopyOrMoveAssign(
    const StructDecl* sd,
    std::unique_ptr<HIRExpr> dstPtr,
    std::unique_ptr<HIRExpr> srcPtr,
    bool preferMove,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (sd == nullptr) {
        return;
    }
    // [ISO/IEC 14882:2024 §11.4.6] Prefer move assignment for rvalue/xvalue sources.
    const FunctionDecl* moveAssign = nullptr;
    const FunctionDecl* copyAssign = nullptr;
    for (const FunctionDecl* m : sd->methods) {
        if (m == nullptr || m->name != "operator=" || m->isDeleted
            || (sd->isTemplateInstantiation && m->isDeclarationOnly && !m->isDefaulted)
            || (sd->isTemplateInstantiation && !m->isAnalyzed) || m->params.size() != 1u) {
            continue;
        }
        const Type& p0 = m->params[0].richType;
        if (p0.base == BaseTypeKind::Struct && !p0.isPointer() && p0.structName == sd->qualifiedName) {
            if (p0.isRvalueRef) {
                moveAssign = m;
            } else {
                copyAssign = m;
            }
        }
    }
    const FunctionDecl* chosen = (preferMove && moveAssign != nullptr)
        ? moveAssign
        : (copyAssign != nullptr ? copyAssign : moveAssign);
    if (chosen != nullptr) {
        if (chosen->params[0].richType.isReference) {
            auto ac = std::make_unique<HIRCallExpr>();
            ac->type = chosen->returnRichType.toTypeKind();
            ac->richType = chosen->returnRichType;
            ac->calleeSymbol = abi_.mangleItaniumSymbol(*chosen);
            ac->args.push_back(std::move(dstPtr));
            ac->args.push_back(std::move(srcPtr));
            ac->callArgABIs.push_back(SysVParamABI { });
            ac->callArgABIs.push_back(SysVParamABI { });
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(ac);
            outStmts.push_back(std::move(es));
        } else {
            // [ISO/IEC 14882:2024 §11.4.6] Copy-and-swap operator= takes parameter by value.
            Type valT { };
            valT.base = BaseTypeKind::Struct;
            valT.structName = sd->qualifiedName;
            const uint32_t tmpSlot = declareLocal("__sass_tmp_" + std::to_string(func_.localTypes.size()), valT);
            auto td = std::make_unique<HIRVarDeclStmt>();
            td->localIndex = tmpSlot;
            td->type = valT.toTypeKind();
            td->richType = valT;
            outStmts.push_back(std::move(td));
            auto makeTmpAddr = [&]() {
                auto a = std::make_unique<HIRAddrOfLocalExpr>();
                a->type = TypeKind::Int64;
                a->richType.base = BaseTypeKind::UInt64;
                a->localIndex = tmpSlot;
                return a;
            };
            emitStructCopyOrMove(sd, makeTmpAddr(), std::move(srcPtr), preferMove, outStmts);
            auto ac = std::make_unique<HIRCallExpr>();
            ac->type = chosen->returnRichType.toTypeKind();
            ac->richType = chosen->returnRichType;
            ac->calleeSymbol = abi_.mangleItaniumSymbol(*chosen);
            ac->args.push_back(std::move(dstPtr));
            ac->args.push_back(makeTmpAddr());
            ac->callArgABIs.push_back(SysVParamABI { });
            ac->callArgABIs.push_back(SysVParamABI { });
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(ac);
            outStmts.push_back(std::move(es));
            if (sd->destructor != nullptr) {
                auto dc = std::make_unique<HIRCallExpr>();
                dc->type = TypeKind::Void;
                dc->richType = Type::fromTypeKind(TypeKind::Void);
                dc->calleeSymbol = abi_.mangleItaniumSymbol(*sd->destructor);
                dc->args.push_back(makeTmpAddr());
                dc->callArgABIs.push_back(SysVParamABI { });
                auto des = std::make_unique<HIRExprStmt>();
                des->expr = std::move(dc);
                outStmts.push_back(std::move(des));
            }
        }
        return;
    }
    if (!abi_.isNonTrivialForCalls(sd, &tu_)) {
        emitCopyBytes(std::move(dstPtr), std::move(srcPtr), sd->sizeBytes, outStmts);
        return;
    }

    Type ptrT { };
    ptrT.base = BaseTypeKind::UInt64;
    const uint32_t dstSlot = declareLocal("__sass_dst_" + std::to_string(func_.localTypes.size()), ptrT);
    const uint32_t srcSlot = declareLocal("__sass_src_" + std::to_string(func_.localTypes.size()), ptrT);
    auto dstDecl = std::make_unique<HIRVarDeclStmt>();
    dstDecl->localIndex = dstSlot;
    dstDecl->type = TypeKind::Int64;
    dstDecl->richType = ptrT;
    dstDecl->initializer = std::move(dstPtr);
    outStmts.push_back(std::move(dstDecl));
    auto srcDecl = std::make_unique<HIRVarDeclStmt>();
    srcDecl->localIndex = srcSlot;
    srcDecl->type = TypeKind::Int64;
    srcDecl->richType = ptrT;
    srcDecl->initializer = std::move(srcPtr);
    outStmts.push_back(std::move(srcDecl));

    auto makeSlotPtr = [&](uint32_t slot, uint64_t off) -> std::unique_ptr<HIRExpr> {
        auto ref = std::make_unique<HIRLocalRef>();
        ref->type = TypeKind::Int64;
        ref->richType = ptrT;
        ref->localIndex = slot;
        return adjustPtrStatic(std::move(ref), static_cast<int64_t>(off), false);
    };

    for (const BaseClassSpec& base : sd->bases) {
        if (base.isVirtual) {
            continue;
        }
        const StructDecl* bsd = findStructDecl(tu_, base.baseName);
        if (bsd != nullptr) {
            const uint64_t bOff = findDirectBaseSubobjOffset(sd, bsd->qualifiedName);
            emitStructCopyOrMoveAssign(bsd, makeSlotPtr(dstSlot, bOff), makeSlotPtr(srcSlot, bOff), preferMove, outStmts);
        }
    }
    for (const BaseSubobjectInfo& vb : sd->virtualBases) {
        const StructDecl* vbsd = findStructDecl(tu_, vb.baseQualifiedName);
        if (vbsd != nullptr) {
            emitStructCopyOrMoveAssign(
                vbsd,
                makeSlotPtr(dstSlot, vb.offsetBytes),
                makeSlotPtr(srcSlot, vb.offsetBytes),
                preferMove,
                outStmts);
        }
    }
    for (const StructField& f : sd->fields) {
        if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer() && !f.type.isReference) {
            const StructDecl* fsd = findStructDecl(tu_, f.type.structName);
            if (fsd != nullptr && fsd != sd && abi_.isNonTrivialForCalls(fsd, &tu_)) {
                const uint64_t count = f.type.isArray() && f.type.arrayLength > 0 ? f.type.arrayLength : 1u;
                const uint64_t elemSz = fsd->sizeBytes == 0 ? 1u : fsd->sizeBytes;
                for (uint64_t k = 0; k < count; ++k) {
                    const uint64_t off = f.offsetBytes + k * elemSz;
                    emitStructCopyOrMoveAssign(fsd, makeSlotPtr(dstSlot, off), makeSlotPtr(srcSlot, off), preferMove, outStmts);
                }
                continue;
            }
        }
        emitCopyBytes(
            makeSlotPtr(dstSlot, f.offsetBytes),
            makeSlotPtr(srcSlot, f.offsetBytes),
            sizeOfType(f.type),
            outStmts);
    }
}

std::string LoweringState::internString(const std::string& str)
{
    const std::string sym = ".Lstr_" + std::to_string(module_.globals.size());
    std::vector<uint8_t> bytes(str.begin(), str.end());
    bytes.push_back(0u);
    module_.globals.push_back(HIRGlobal { sym, SectionKind::Rodata, bytes.size(), 1, std::move(bytes), { }, "", false, false });
    return sym;
}

std::unique_ptr<HIRExpr> LoweringState::adjustPtrStatic(
    std::unique_ptr<HIRExpr> ptr,
    int64_t delta,
    bool nullCheck)
{
    if (ptr == nullptr || delta == 0) {
        return ptr;
    }
    Type u64T { };
    u64T.base = BaseTypeKind::UInt64;
    const Type resT = ptr->richType;
    auto makeDeltaAdd = [&](std::unique_ptr<HIRExpr> p) {
        auto off = std::make_unique<HIRIntConst>();
        off->type = TypeKind::Int64;
        off->richType = u64T;
        off->value = delta;
        auto add = std::make_unique<HIRBinaryExpr>();
        add->type = TypeKind::Int64;
        add->richType = resT;
        add->op = BinaryOp::Add;
        add->lhs = std::move(p);
        add->rhs = std::move(off);
        return add;
    };
    if (!nullCheck) {
        return makeDeltaAdd(std::move(ptr));
    }
    const uint32_t ptrSlot = declareLocal("__ptr_adj_" + std::to_string(func_.localTypes.size()), resT);
    auto decl = std::make_unique<HIRVarDeclStmt>();
    decl->localIndex = ptrSlot;
    decl->type = TypeKind::Int64;
    decl->richType = resT;
    decl->initializer = std::move(ptr);

    auto seq = std::make_unique<HIRSeqExpr>();
    seq->type = TypeKind::Int64;
    seq->richType = resT;
    seq->stmts.push_back(std::move(decl));

    auto makeRef = [&]() {
        auto r = std::make_unique<HIRLocalRef>();
        r->type = TypeKind::Int64;
        r->richType = resT;
        r->localIndex = ptrSlot;
        return r;
    };
    auto zero = std::make_unique<HIRIntConst>();
    zero->type = TypeKind::Int64;
    zero->richType = u64T;
    zero->value = 0;

    auto tern = std::make_unique<HIRTernaryExpr>();
    tern->type = TypeKind::Int64;
    tern->richType = resT;
    tern->condition = makeRef();
    tern->thenExpr = makeDeltaAdd(makeRef());
    tern->elseExpr = std::move(zero);
    seq->result = std::move(tern);
    return seq;
}

std::unique_ptr<HIRExpr> LoweringState::adjustStructPtrConversion(
    std::unique_ptr<HIRExpr> ptr,
    const Type& srcType,
    const Type& dstType,
    bool nullCheck)
{
    if (ptr == nullptr || srcType.base != BaseTypeKind::Struct || dstType.base != BaseTypeKind::Struct) {
        return ptr;
    }
    if (!(srcType.isPointer() && dstType.isPointer()) && !dstType.isReference) {
        return ptr;
    }
    if (srcType.structName == dstType.structName) {
        return ptr;
    }
    const StructDecl* srcSd = findStructDecl(tu_, srcType.structName);
    if (srcSd == nullptr) {
        return ptr;
    }
    for (size_t vbIdx = 0; vbIdx < srcSd->virtualBases.size(); ++vbIdx) {
        const std::string& vbName = srcSd->virtualBases[vbIdx].baseQualifiedName;
        bool vbMatched = (vbName == dstType.structName);
        uint64_t subOffsetInVb = 0u;
        if (!vbMatched) {
            // [Itanium C++ ABI §2.4] Locate non-virtual base subobjects nested inside a virtual base.
            if (const StructDecl* vbSd = findStructDecl(tu_, vbName); vbSd != nullptr) {
                for (const BaseSubobjectInfo& sub : vbSd->baseSubobjects) {
                    if (sub.baseQualifiedName == dstType.structName) {
                        vbMatched = true;
                        subOffsetInVb = sub.offsetBytes;
                        break;
                    }
                }
            }
        }
        if (vbMatched) {
            Type u64T { };
            u64T.base = BaseTypeKind::UInt64;
            Type i64T { };
            i64T.base = BaseTypeKind::Int64;
            const uint32_t ptrSlot = declareLocal("__vptr_adj_" + std::to_string(func_.localTypes.size()), dstType);
            auto decl = std::make_unique<HIRVarDeclStmt>();
            decl->localIndex = ptrSlot;
            decl->type = TypeKind::Int64;
            decl->richType = dstType;
            decl->initializer = std::move(ptr);

            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = TypeKind::Int64;
            seq->richType = dstType;
            seq->stmts.push_back(std::move(decl));

            auto makeRef = [&]() {
                auto r = std::make_unique<HIRLocalRef>();
                r->type = TypeKind::Int64;
                r->richType = dstType;
                r->localIndex = ptrSlot;
                return r;
            };
            auto vptrLoad = std::make_unique<HIRLoadMemExpr>();
            vptrLoad->type = TypeKind::Int64;
            vptrLoad->richType = u64T;
            vptrLoad->address = makeRef();
            vptrLoad->sizeBytes = 8u;
            vptrLoad->isSigned = false;

            auto slotDelta = std::make_unique<HIRIntConst>();
            slotDelta->type = TypeKind::Int64;
            slotDelta->richType = i64T;
            slotDelta->value = -static_cast<int64_t>(24u + vbIdx * 8u);

            auto vbaseSlotAddr = std::make_unique<HIRBinaryExpr>();
            vbaseSlotAddr->type = TypeKind::Int64;
            vbaseSlotAddr->richType = u64T;
            vbaseSlotAddr->op = BinaryOp::Add;
            vbaseSlotAddr->lhs = std::move(vptrLoad);
            vbaseSlotAddr->rhs = std::move(slotDelta);

            auto vbaseOff = std::make_unique<HIRLoadMemExpr>();
            vbaseOff->type = TypeKind::Int64;
            vbaseOff->richType = i64T;
            vbaseOff->address = std::move(vbaseSlotAddr);
            vbaseOff->sizeBytes = 8u;
            vbaseOff->isSigned = true;

            std::unique_ptr<HIRExpr> adjusted;
            auto vbBaseExpr = std::make_unique<HIRBinaryExpr>();
            vbBaseExpr->type = TypeKind::Int64;
            vbBaseExpr->richType = dstType;
            vbBaseExpr->op = BinaryOp::Add;
            vbBaseExpr->lhs = makeRef();
            vbBaseExpr->rhs = std::move(vbaseOff);
            adjusted = std::move(vbBaseExpr);
            if (subOffsetInVb > 0u) {
                auto subOffConst = std::make_unique<HIRIntConst>();
                subOffConst->type = TypeKind::Int64;
                subOffConst->richType = i64T;
                subOffConst->value = static_cast<int64_t>(subOffsetInVb);
                auto subAdd = std::make_unique<HIRBinaryExpr>();
                subAdd->type = TypeKind::Int64;
                subAdd->richType = dstType;
                subAdd->op = BinaryOp::Add;
                subAdd->lhs = std::move(adjusted);
                subAdd->rhs = std::move(subOffConst);
                adjusted = std::move(subAdd);
            }

            if (!nullCheck) {
                seq->result = std::move(adjusted);
                return seq;
            }
            auto zero = std::make_unique<HIRIntConst>();
            zero->type = TypeKind::Int64;
            zero->richType = u64T;
            zero->value = 0;

            auto tern = std::make_unique<HIRTernaryExpr>();
            tern->type = TypeKind::Int64;
            tern->richType = dstType;
            tern->condition = makeRef();
            tern->thenExpr = std::move(adjusted);
            tern->elseExpr = std::move(zero);
            seq->result = std::move(tern);
            return seq;
        }
    }
    for (const BaseSubobjectInfo& sub : srcSd->baseSubobjects) {
        if (sub.baseQualifiedName == dstType.structName) {
            return adjustPtrStatic(std::move(ptr), static_cast<int64_t>(sub.offsetBytes), nullCheck);
        }
    }
    return ptr;
}

std::unique_ptr<HIRExpr> LoweringState::emitExtractBitfield(
    std::unique_ptr<HIRExpr> rawUnit,
    uint32_t bitOffset,
    uint32_t bitWidth,
    const Type& fieldType)
{
    Type u64T { };
    u64T.base = BaseTypeKind::UInt64;
    Type i64T { };
    i64T.base = BaseTypeKind::Int64;
    std::unique_ptr<HIRExpr> shifted = std::move(rawUnit);
    if (bitOffset > 0) {
        auto shC = std::make_unique<HIRIntConst>();
        shC->type = TypeKind::Int64;
        shC->richType = u64T;
        shC->value = static_cast<int64_t>(bitOffset);
        auto shr = std::make_unique<HIRBinaryExpr>();
        shr->type = TypeKind::Int64;
        shr->richType = u64T;
        shr->op = BinaryOp::Shr;
        shr->lhs = std::move(shifted);
        shr->rhs = std::move(shC);
        shifted = std::move(shr);
    }
    if (bitWidth > 0 && bitWidth < 64) {
        const uint64_t maskVal = (1ULL << bitWidth) - 1ULL;
        auto mC = std::make_unique<HIRIntConst>();
        mC->type = TypeKind::Int64;
        mC->richType = u64T;
        mC->value = static_cast<int64_t>(maskVal);
        auto mand = std::make_unique<HIRBinaryExpr>();
        mand->type = TypeKind::Int64;
        mand->richType = u64T;
        mand->op = BinaryOp::BitAnd;
        mand->lhs = std::move(shifted);
        mand->rhs = std::move(mC);
        shifted = std::move(mand);
        if (fieldType.isSigned()) {
            const uint32_t shiftAmt = 64u - bitWidth;
            auto lC = std::make_unique<HIRIntConst>();
            lC->type = TypeKind::Int64;
            lC->richType = i64T;
            lC->value = static_cast<int64_t>(shiftAmt);
            auto shl = std::make_unique<HIRBinaryExpr>();
            shl->type = TypeKind::Int64;
            shl->richType = i64T;
            shl->op = BinaryOp::Shl;
            shl->lhs = std::move(shifted);
            shl->rhs = std::move(lC);

            auto rC = std::make_unique<HIRIntConst>();
            rC->type = TypeKind::Int64;
            rC->richType = i64T;
            rC->value = static_cast<int64_t>(shiftAmt);
            auto sar = std::make_unique<HIRBinaryExpr>();
            sar->type = TypeKind::Int64;
            sar->richType = i64T;
            sar->op = BinaryOp::Shr;
            sar->lhs = std::move(shl);
            sar->rhs = std::move(rC);
            shifted = std::move(sar);
        }
    }
    return shifted;
}

std::unique_ptr<HIRExpr> LoweringState::emitStoreBitfield(
    std::unique_ptr<HIRExpr> addrExpr,
    uint64_t unitBytes,
    uint32_t bitOffset,
    uint32_t bitWidth,
    const Type& fieldType,
    std::unique_ptr<HIRExpr> newVal)
{
    Type u64T { };
    u64T.base = BaseTypeKind::UInt64;
    Type unitT { };
    unitT.base = BaseTypeKind::UInt64;
    if (unitBytes <= 1) {
        unitT.base = BaseTypeKind::UInt8;
    } else if (unitBytes == 2) {
        unitT.base = BaseTypeKind::UInt16;
    } else if (unitBytes == 4) {
        unitT.base = BaseTypeKind::UInt32;
    }
    const uint8_t effBytes = static_cast<uint8_t>(unitBytes > 8 ? 8 : (unitBytes == 0 ? 4 : unitBytes));

    auto seq = std::make_unique<HIRSeqExpr>();
    seq->type = fieldType.toTypeKind();
    seq->richType = fieldType;

    const uint32_t addrSlot = declareLocal("__bf_addr_" + std::to_string(func_.localTypes.size()), u64T);
    auto addrDecl = std::make_unique<HIRVarDeclStmt>();
    addrDecl->localIndex = addrSlot;
    addrDecl->type = TypeKind::Int64;
    addrDecl->richType = u64T;
    addrDecl->initializer = std::move(addrExpr);
    seq->stmts.push_back(std::move(addrDecl));

    const uint32_t valSlot = declareLocal("__bf_val_" + std::to_string(func_.localTypes.size()), u64T);
    auto valDecl = std::make_unique<HIRVarDeclStmt>();
    valDecl->localIndex = valSlot;
    valDecl->type = TypeKind::Int64;
    valDecl->richType = u64T;
    valDecl->initializer = std::move(newVal);
    seq->stmts.push_back(std::move(valDecl));

    auto makeAddrRef = [&]() {
        auto r = std::make_unique<HIRLocalRef>();
        r->type = TypeKind::Int64;
        r->richType = u64T;
        r->localIndex = addrSlot;
        return r;
    };
    auto makeValRef = [&]() {
        auto r = std::make_unique<HIRLocalRef>();
        r->type = TypeKind::Int64;
        r->richType = u64T;
        r->localIndex = valSlot;
        return r;
    };

    auto curLoad = std::make_unique<HIRLoadMemExpr>();
    curLoad->type = unitT.toTypeKind();
    curLoad->richType = u64T;
    curLoad->address = makeAddrRef();
    curLoad->sizeBytes = effBytes;
    curLoad->isSigned = false;

    const uint64_t fieldMask = (bitWidth == 0) ? 0ULL : ((bitWidth >= 64) ? ~0ULL : ((1ULL << bitWidth) - 1ULL));
    const uint64_t clearMask = ~(fieldMask << bitOffset);

    auto clrC = std::make_unique<HIRIntConst>();
    clrC->type = TypeKind::Int64;
    clrC->richType = u64T;
    clrC->value = static_cast<int64_t>(clearMask);
    auto cleared = std::make_unique<HIRBinaryExpr>();
    cleared->type = TypeKind::Int64;
    cleared->richType = u64T;
    cleared->op = BinaryOp::BitAnd;
    cleared->lhs = std::move(curLoad);
    cleared->rhs = std::move(clrC);

    auto fmC = std::make_unique<HIRIntConst>();
    fmC->type = TypeKind::Int64;
    fmC->richType = u64T;
    fmC->value = static_cast<int64_t>(fieldMask);
    std::unique_ptr<HIRExpr> insVal = std::make_unique<HIRBinaryExpr>();
    static_cast<HIRBinaryExpr*>(insVal.get())->type = TypeKind::Int64;
    static_cast<HIRBinaryExpr*>(insVal.get())->richType = u64T;
    static_cast<HIRBinaryExpr*>(insVal.get())->op = BinaryOp::BitAnd;
    static_cast<HIRBinaryExpr*>(insVal.get())->lhs = makeValRef();
    static_cast<HIRBinaryExpr*>(insVal.get())->rhs = std::move(fmC);
    if (bitOffset > 0) {
        auto shC = std::make_unique<HIRIntConst>();
        shC->type = TypeKind::Int64;
        shC->richType = u64T;
        shC->value = static_cast<int64_t>(bitOffset);
        auto shl = std::make_unique<HIRBinaryExpr>();
        shl->type = TypeKind::Int64;
        shl->richType = u64T;
        shl->op = BinaryOp::Shl;
        shl->lhs = std::move(insVal);
        shl->rhs = std::move(shC);
        insVal = std::move(shl);
    }

    auto merged = std::make_unique<HIRBinaryExpr>();
    merged->type = TypeKind::Int64;
    merged->richType = u64T;
    merged->op = BinaryOp::BitOr;
    merged->lhs = std::move(cleared);
    merged->rhs = std::move(insVal);

    auto store = std::make_unique<HIRStoreMemExpr>();
    store->type = unitT.toTypeKind();
    store->richType = unitT;
    store->address = makeAddrRef();
    store->value = std::move(merged);
    store->sizeBytes = effBytes;
    auto stStmt = std::make_unique<HIRExprStmt>();
    stStmt->expr = std::move(store);
    seq->stmts.push_back(std::move(stStmt));

    seq->result = emitExtractBitfield(makeValRef(), 0u, bitWidth, fieldType);
    return seq;
}

void LoweringState::popAndDestroyScope(std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (dtorScopes_.empty()) {
        return;
    }
    std::vector<ScopeDtorEntry> entries = std::move(dtorScopes_.back());
    dtorScopes_.pop_back();
    const bool alreadyTerm = !outStmts.empty()
        && (dynamic_cast<const HIRReturnStmt*>(outStmts.back().get()) != nullptr
            || dynamic_cast<const HIRBreakStmt*>(outStmts.back().get()) != nullptr
            || dynamic_cast<const HIRContinueStmt*>(outStmts.back().get()) != nullptr);
    if (!alreadyTerm) {
        emitDestroyEntries(entries, outStmts);
    }
}

void LoweringState::emitDestroyStructMembersAndBase(const StructDecl* sd, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (sd == nullptr) {
        return;
    }
    const size_t ownEnd = std::min(sd->ownFieldEndIndex, sd->fields.size());
    const size_t ownStart = std::min(sd->ownFieldStartIndex, ownEnd);
    for (size_t i = ownEnd; i > ownStart; --i) {
        const StructField& f = sd->fields[i - 1u];
        if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer() && !f.type.isReference) {
            const StructDecl* fsd = findStructDecl(tu_, f.type.structName);
            if (fsd != nullptr && fsd->destructor != nullptr) {
                const uint64_t count = f.type.arrayLength > 0 ? f.type.arrayLength : 1u;
                const uint64_t elemSz = fsd->sizeBytes == 0 ? 1u : fsd->sizeBytes;
                for (uint64_t k = count; k > 0; --k) {
                    auto thisRef = std::make_unique<HIRLocalRef>();
                    thisRef->type = TypeKind::Int64;
                    thisRef->richType.base = BaseTypeKind::UInt64;
                    thisRef->localIndex = 0;
                    std::unique_ptr<HIRExpr> addr = std::move(thisRef);
                    const uint64_t byteOff = f.offsetBytes + (k - 1u) * elemSz;
                    if (byteOff > 0) {
                        auto offC = std::make_unique<HIRIntConst>();
                        offC->type = TypeKind::Int64;
                        offC->richType.base = BaseTypeKind::UInt64;
                        offC->value = static_cast<int64_t>(byteOff);
                        auto add = std::make_unique<HIRBinaryExpr>();
                        add->type = TypeKind::Int64;
                        add->richType.base = BaseTypeKind::UInt64;
                        add->op = BinaryOp::Add;
                        add->lhs = std::move(addr);
                        add->rhs = std::move(offC);
                        addr = std::move(add);
                    }
                    auto call = std::make_unique<HIRCallExpr>();
                    call->type = TypeKind::Void;
                    call->richType = Type::fromTypeKind(TypeKind::Void);
                    call->calleeSymbol = abi_.mangleItaniumSymbol(*fsd->destructor);
                    call->args.push_back(std::move(addr));
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(call);
                    outStmts.push_back(std::move(es));
                }
            }
        }
    }
    for (size_t i = sd->bases.size(); i > 0; --i) {
        if (sd->bases[i - 1u].isVirtual) {
            continue;
        }
        const StructDecl* bsd = findStructDecl(tu_, sd->bases[i - 1u].baseName);
        if (bsd != nullptr && bsd->destructor != nullptr) {
            auto thisRef = std::make_unique<HIRLocalRef>();
            thisRef->type = TypeKind::Int64;
            thisRef->richType.base = BaseTypeKind::UInt64;
            thisRef->localIndex = 0;
            const uint64_t bOff = findDirectBaseSubobjOffset(sd, bsd->qualifiedName);
            auto call = std::make_unique<HIRCallExpr>();
            call->type = TypeKind::Void;
            call->richType = Type::fromTypeKind(TypeKind::Void);
            // [Itanium C++ ABI §5.1.4] Direct non-virtual bases with virtual bases must use D2 to avoid double-destroying vbases.
            const CtorDtorVariant bVar = !bsd->virtualBases.empty()
                ? CtorDtorVariant::Base
                : CtorDtorVariant::Complete;
            call->calleeSymbol = abi_.mangleDtorSymbol(*bsd->destructor, bVar);
            call->args.push_back(adjustPtrStatic(std::move(thisRef), static_cast<int64_t>(bOff), false));
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(call);
            outStmts.push_back(std::move(es));
        }
    }
    if (destroyVirtualBases_) {
        for (size_t i = sd->virtualBases.size(); i > 0; --i) {
            const BaseSubobjectInfo& vb = sd->virtualBases[i - 1u];
            const StructDecl* vbsd = findStructDecl(tu_, vb.baseQualifiedName);
            if (vbsd != nullptr && vbsd->destructor != nullptr) {
                auto thisRef = std::make_unique<HIRLocalRef>();
                thisRef->type = TypeKind::Int64;
                thisRef->richType.base = BaseTypeKind::UInt64;
                thisRef->localIndex = 0;
                auto call = std::make_unique<HIRCallExpr>();
                call->type = TypeKind::Void;
                call->richType = Type::fromTypeKind(TypeKind::Void);
                call->calleeSymbol = abi_.mangleItaniumSymbol(*vbsd->destructor);
                call->args.push_back(adjustPtrStatic(std::move(thisRef), static_cast<int64_t>(vb.offsetBytes), false));
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(call);
                outStmts.push_back(std::move(es));
            }
        }
    }
}

std::unique_ptr<HIRExpr> LoweringState::makeElemPtr(uint32_t slotIdx, uint64_t byteOffset)
{
    auto base = std::make_unique<HIRAddrOfLocalExpr>();
    base->type = TypeKind::Int64;
    base->richType.base = BaseTypeKind::UInt64;
    base->localIndex = slotIdx;
    if (byteOffset == 0) {
        return base;
    }
    auto off = std::make_unique<HIRIntConst>();
    off->type = TypeKind::Int64;
    off->richType.base = BaseTypeKind::UInt64;
    off->value = static_cast<int64_t>(byteOffset);
    auto add = std::make_unique<HIRBinaryExpr>();
    add->type = TypeKind::Int64;
    add->richType.base = BaseTypeKind::UInt64;
    add->op = BinaryOp::Add;
    add->lhs = std::move(base);
    add->rhs = std::move(off);
    return add;
}

bool LoweringState::hasActiveDtorsFrom(size_t minDepth) const
{
    for (size_t i = minDepth; i < dtorScopes_.size(); ++i) {
        if (!dtorScopes_[i].empty()) {
            return true;
        }
    }
    return false;
}

bool LoweringState::hasActiveDtors() const
{
    return hasActiveDtorsFrom(0u);
}

void LoweringState::emitDestroyEntries(const std::vector<ScopeDtorEntry>& entries, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    for (size_t i = entries.size(); i > 0; --i) {
        const ScopeDtorEntry& e = entries[i - 1u];
        if (e.isEndCatch) {
            auto call = std::make_unique<HIRCallExpr>();
            call->type = TypeKind::Void;
            call->richType = Type::fromTypeKind(TypeKind::Void);
            call->calleeSymbol = "__cxa_end_catch";
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(call);
            outStmts.push_back(std::move(es));
            continue;
        }
        const StructDecl* sd = findStructDecl(tu_, e.structName);
        if (sd == nullptr || sd->destructor == nullptr) {
            continue;
        }
        const std::string dtorSym = abi_.mangleItaniumSymbol(*sd->destructor);
        const uint64_t count = e.arrayCount > 0 ? e.arrayCount : 1u;
        const uint64_t elemSz = sd->sizeBytes == 0 ? 1u : sd->sizeBytes;
        for (uint64_t k = count; k > 0; --k) {
            auto call = std::make_unique<HIRCallExpr>();
            call->type = TypeKind::Void;
            call->richType = Type::fromTypeKind(TypeKind::Void);
            call->calleeSymbol = dtorSym;
            call->args.push_back(makeElemPtr(e.localIndex, (k - 1u) * elemSz));
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(call);
            outStmts.push_back(std::move(es));
        }
    }
}

void LoweringState::emitDestroyScopesDownTo(size_t minDepth, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    for (size_t i = dtorScopes_.size(); i > minDepth; --i) {
        emitDestroyEntries(dtorScopes_[i - 1u], outStmts);
    }
}

void LoweringState::registerTempDestructorIfExtended(uint32_t slotIdx, const Type& objType)
{
    // [ISO/IEC 14882:2024 §8.6.5] Extend range-for initializer temporaries to the enclosing loop scope (P2718R2).
    if (!extendRangeForTemps_ || dtorScopes_.empty() || objType.isPointer()
        || objType.isReference || objType.base != BaseTypeKind::Struct) {
        return;
    }
    const StructDecl* sd = findStructDecl(tu_, objType.structName);
    if (sd != nullptr && sd->hasDestructor) {
        dtorScopes_.back().push_back(ScopeDtorEntry {
            slotIdx,
            sd->qualifiedName,
            objType.arrayLength });
    }
}

} // namespace compiler::hir_detail
