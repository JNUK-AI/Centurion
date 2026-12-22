/**
 * @file HIR.cpp
 * @brief AST-to-HIR lowering with resolved lexical local slots, globals, and ABI symbols.
 */
#include "compiler/hir/HIR.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <unordered_set>

namespace compiler {

namespace {

    /**
     * @brief Append an integer value in little-endian byte order into a byte vector.
     * @param out Destination byte vector.
     * @param val Integer payload.
     * @param sizeBytes Byte width (1, 2, 4, or 8).
     */
    void appendIntBytes(std::vector<uint8_t>& out, uint64_t val, uint64_t sizeBytes)
    {
        for (uint64_t i = 0; i < sizeBytes; ++i) {
            out.push_back(static_cast<uint8_t>((val >> (i * 8)) & 0xFFu));
        }
    }

    /**
     * @brief Write a signed 64-bit value in little-endian order at byteOffset inside out.
     * @param out Destination byte vector.
     * @param byteOffset Start offset in bytes.
     * @param val Signed 64-bit value to encode.
     */
    void writeInt64LE(std::vector<uint8_t>& out, uint64_t byteOffset, int64_t val)
    {
        const uint64_t bits = static_cast<uint64_t>(val);
        for (uint64_t i = 0; i < 8u && (byteOffset + i) < out.size(); ++i) {
            out[byteOffset + i] = static_cast<uint8_t>((bits >> (i * 8u)) & 0xFFu);
        }
    }

    /**
     * @brief Layout metadata describing primary and secondary address points inside _ZTV.
     */
    struct VtableLayoutInfo {
        uint64_t primaryAddrPoint { 16u }; ///< Byte offset from _ZTV start to primary vptr target.
        std::vector<uint64_t> secAddrPoints; ///< Byte offsets to secondary vtable vptr targets.
        uint64_t totalBytes { 16u }; ///< Total byte size of the emitted _ZTV global.
    };

    const StructDecl* findStructDecl(const TranslationUnit& tu, const std::string& structName);

    /**
     * @brief Compute primary and secondary vtable section offsets for a class.
     * @param sd Target StructDecl.
     * @param tu Active TranslationUnit.
     * @return Populated VtableLayoutInfo descriptor.
     */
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

    /**
     * @brief Find byte offset of a direct base class subobject within derivedSd.
     * @param derivedSd Complete derived StructDecl.
     * @param baseName Qualified name of direct non-virtual base class.
     * @return Byte offset of base subobject, or zero if not found.
     */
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

    /**
     * @brief Find base class constructor FunctionDecl matching initializer arguments best.
     * @param bSd Target base StructDecl.
     * @param baseInit Optional base MemberInit node, or nullptr for zero-arg default ctor.
     * @return Matching constructor FunctionDecl pointer or nullptr.
     */
    const FunctionDecl* findMatchingBaseCtorDecl(const StructDecl* bSd, const MemberInit* baseInit)
    {
        if (bSd == nullptr) {
            return nullptr;
        }
        std::vector<const Expr*> initArgs;
        if (baseInit != nullptr) {
            if (!baseInit->args.empty()) {
                initArgs.assign(baseInit->args.begin(), baseInit->args.end());
            }
        }
        const size_t argCount = initArgs.size();
        const FunctionDecl* bestMatch = nullptr;
        int bestScore = -1;
        for (const FunctionDecl* m : bSd->methods) {
            if (m == nullptr || !m->isConstructor) {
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
                const Type& at = initArgs[i]->richType;
                const Type& pt = m->params[i].richType;
                if (at.base == pt.base && at.pointerDepth == pt.pointerDepth
                    && (at.base != BaseTypeKind::Struct || at.structName == pt.structName)) {
                    score += 100;
                } else if (at.isPointer() == pt.isPointer() && !pt.isPointer()
                    && at.base != BaseTypeKind::Struct && pt.base != BaseTypeKind::Struct) {
                    score += 10;
                } else if (at.isPointer() && pt.base == BaseTypeKind::Struct && !pt.isPointer()) {
                    score -= 50;
                }
            }
            if (score > bestScore) {
                bestScore = score;
                bestMatch = m;
            }
        }
        return bestMatch;
    }

    /**
     * @brief Compute Itanium _ZTI and _ZTS ELF symbol names and NTBS string for any Type.
     * @param type AST Type descriptor.
     * @param abi ABI calculator for struct mangling.
     * @param outRttiSym Output _ZTI symbol name.
     * @param outZtsSym Output _ZTS symbol name.
     * @param outZtsText Output null-terminated _ZTS payload without NUL.
     */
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

    /**
     * @brief Find a StructDecl by name, preferring a complete definition over a forward declaration.
     * @param tu Enclosing TranslationUnit.
     * @param structName Struct name to search.
     * @return Pointer to matching StructDecl or nullptr.
     */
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

    /**
     * @brief Emit deduplicated Itanium _ZTS and _ZTI globals into .rodata for a Type.
     * @param type Target AST Type.
     * @param tu Enclosing TranslationUnit for base-class lookup.
     * @param module Target HIRModule.
     * @param emitted Set of already emitted global symbol names.
     * @param abi ABI calculator for mangling.
     * @return Mangled _ZTI ELF symbol name.
     */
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

    /**
     * @brief Find an AST FunctionDecl by qualified or unqualified name.
     * @param tu Enclosing TranslationUnit.
     * @param funcName Target function name.
     * @return Pointer to matching FunctionDecl or nullptr.
     */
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

    /**
     * @brief Tracks lexical variable-to-slot mappings and global symbols during AST-to-HIR lowering.
     */
    class LoweringState {
    public:
        /**
         * @brief Construct lowering state for one function.
         * @param tu Enclosing translation unit for struct layout lookup.
         * @param module Enclosing HIRModule receiving interned string globals.
         * @param symbols Translation-unit function symbol map.
         * @param globalSymbols Map from global name to ELF symbol name.
         * @param outFunc Target HIRFunction receiving localTypes.
         */
        LoweringState(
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

        /**
         * @brief Compute byte size of any resolved AST Type.
         * @param t Type descriptor.
         * @return Storage size in bytes.
         */
        uint64_t sizeOfType(const Type& t) const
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

        /**
         * @brief Allocate a local variable slot in the current lexical scope.
         * @param name Variable identifier.
         * @param richType Full variable Type descriptor.
         * @return Assigned zero-based local slot index.
         */
        uint32_t declareLocal(const std::string& name, const Type& richType)
        {
            const uint32_t idx = static_cast<uint32_t>(func_.localTypes.size());
            func_.localTypes.push_back(richType.toTypeKind());
            func_.localRichTypes.push_back(richType);
            func_.localSizes.push_back(sizeOfType(richType));
            scopes_.back()[name] = idx;
            return idx;
        }

        /**
         * @brief Check if a variable identifier exists in active local scopes.
         * @param name Variable identifier.
         * @param outIndex Output local slot index.
         * @return True if found locally.
         */
        bool findLocal(const std::string& name, uint32_t& outIndex) const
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

        /**
         * @brief Record the active AST FunctionDecl for static-local mangling.
         * @param fn Active AST FunctionDecl.
         */
        void setActiveFuncDecl(const FunctionDecl* fn)
        {
            activeFuncDecl_ = fn;
        }

        /**
         * @brief Record the hidden sret output pointer local slot index.
         * @param slot Local slot index holding the sret destination pointer.
         */
        void setSretLocalSlot(uint32_t slot)
        {
            sretLocalSlot_ = slot;
            hasSretLocal_ = true;
        }

        /**
         * @brief Mark a local parameter slot as holding an invisible reference for non-trivial structs.
         * @param slot Local slot index.
         */
        void markNonTrivialParamSlot(uint32_t slot)
        {
            nonTrivialParamSlots_.insert(slot);
        }

        /**
         * @brief Check if a local slot holds an invisible pointer for a non-trivial struct parameter.
         * @param slot Local slot index.
         * @return True when the slot stores a pointer to the caller's object.
         */
        bool isNonTrivialParamSlot(uint32_t slot) const
        {
            return nonTrivialParamSlots_.contains(slot);
        }

        /**
         * @brief Emit byte-accurate copy stores from srcAddr into dstAddr in 8/4/2/1-byte chunks.
         * @param dstAddr Base destination address expression.
         * @param srcAddr Base source address expression.
         * @param sizeBytes Number of bytes to copy.
         * @param outStmts Output statement list receiving copy stores.
         */
        void emitCopyBytes(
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

        /**
         * @brief Zero-initialize a contiguous byte range at the given address.
         * @param dstAddr HIR expression evaluating to the destination base address.
         * @param sizeBytes Number of bytes to clear.
         * @param outStmts Statement vector that receives the zeroing instructions.
         */
        void emitZeroBytes(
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

        /**
         * @brief Check whether a struct or its aggregate subobjects declare any NSDMI.
         * @param sd Struct declaration to inspect.
         * @return True when at least one non-static field has a default initializer.
         */
        bool structHasAnyNsdmi(const StructDecl* sd) const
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
                    if (mSd != nullptr && mSd != sd
                        && symbols_.find(mSd->qualifiedName + "::__ctor#0") == symbols_.end()
                        && structHasAnyNsdmi(mSd)) {
                        return true;
                    }
                }
            }
            return false;
        }

        /**
         * @brief Emit default member initializers (NSDMIs) for omitted aggregate fields.
         * @param sd Target struct declaration.
         * @param baseSlot Local slot index of the outermost object.
         * @param baseOffset Byte offset of this subobject relative to baseSlot.
         * @param skippedFields Field indices that already received explicit initializers.
         * @param alreadyZeroed True when the storage was already zero-initialized.
         * @param outStmts Statement vector that receives the emitted stores.
         * @param baseIsPtr True when baseSlot holds a pointer value rather than local stack storage.
         */
        void emitStructDefaultMemberInits(
            const StructDecl* sd,
            uint32_t baseSlot,
            uint64_t baseOffset,
            const std::unordered_set<size_t>& skippedFields,
            bool alreadyZeroed,
            std::vector<std::unique_ptr<HIRStmt>>& outStmts,
            bool baseIsPtr = false)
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
                    if (alreadyZeroed && isTrivialZeroExpr(isTrivialZeroExpr, field.defaultInit)) {
                        continue;
                    }
                    if (field.type.isArray()) {
                        const auto* il = dynamic_cast<const InitListExpr*>(field.defaultInit);
                        if (il != nullptr && il->elements.empty() && !alreadyZeroed) {
                            emitZeroBytes(makeFieldPtr(fieldOff), sizeOfType(field.type), outStmts);
                        }
                        continue;
                    }
                    if (field.type.base == BaseTypeKind::Struct && !field.type.isPointer() && !field.type.isReference) {
                        const StructDecl* mSd = findStructDecl(tu_, field.type.structName);
                        const auto* il = dynamic_cast<const InitListExpr*>(field.defaultInit);
                        if (il != nullptr && il->elements.empty()) {
                            if (!alreadyZeroed) {
                                emitZeroBytes(makeFieldPtr(fieldOff), sizeOfType(field.type), outStmts);
                            }
                            if (mSd != nullptr && mSd != sd) {
                                emitStructDefaultMemberInits(mSd, baseSlot, fieldOff, { }, true, outStmts, baseIsPtr);
                            }
                        } else {
                            emitCopyBytes(
                                makeFieldPtr(fieldOff),
                                lowerStructAddr(field.defaultInit),
                                sizeOfType(field.type),
                                outStmts);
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
                    if (mSd != nullptr && mSd != sd
                        && symbols_.find(mSd->qualifiedName + "::__ctor#0") == symbols_.end()) {
                        emitStructDefaultMemberInits(mSd, baseSlot, fieldOff, { }, alreadyZeroed, outStmts, baseIsPtr);
                    }
                }
            }
        }

        /**
         * @brief Lower any struct-valued expression into an address pointing to its storage.
         * @param expr Source struct-typed AST expression.
         * @return HIR expression evaluating to the struct's memory address.
         */
        std::unique_ptr<HIRExpr> lowerStructAddr(const Expr* expr)
        {
            if (expr == nullptr) {
                return nullptr;
            }
            if (expr->isLValue || dynamic_cast<const DeclRefExpr*>(expr) != nullptr
                || dynamic_cast<const MemberExpr*>(expr) != nullptr
                || dynamic_cast<const SubscriptExpr*>(expr) != nullptr) {
                if (auto addr = lowerLValueAddr(expr)) {
                    return addr;
                }
            }
            return lowerExpr(expr);
        }

        /**
         * @brief Apply ISO §7.6.1.3 default argument promotions for variadic ellipsis arguments.
         * @param argExpr Variadic argument AST expression.
         * @return Lowered and promoted HIR argument expression, plus its promoted Type.
         */
        std::pair<std::unique_ptr<HIRExpr>, Type> lowerVariadicEllipsisArg(const Expr* argExpr)
        {
            Type at = argExpr->richType;
            at.isReference = false;
            if (at.base == BaseTypeKind::Float32 && !at.isPointer()) {
                Type dblT = Type::fromTypeKind(TypeKind::Float64);
                return { wrapImplicitCast(lowerExpr(argExpr), dblT), dblT };
            }
            if (!at.isPointer() && !at.isArray()
                && (at.base == BaseTypeKind::Bool || at.base == BaseTypeKind::Int8
                    || at.base == BaseTypeKind::UInt8 || at.base == BaseTypeKind::Int16
                    || at.base == BaseTypeKind::UInt16 || at.base == BaseTypeKind::Char8
                    || at.base == BaseTypeKind::Char16)) {
                Type intT = Type::fromTypeKind(TypeKind::Int32);
                return { wrapImplicitCast(lowerExpr(argExpr), intT), intT };
            }
            if (at.base == BaseTypeKind::Struct && !at.isPointer()) {
                return { lowerStructAddr(argExpr), at };
            }
            if (at.isArray()) {
                Type ptrT = at;
                ptrT.arrayLength = 0;
                ++ptrT.pointerDepth;
                return { lowerLValueAddr(argExpr), ptrT };
            }
            return { lowerExpr(argExpr), at };
        }

        /**
         * @brief Lower a call argument expression, materializing temporary storage for reference parameters.
         * @param argExpr Source AST argument expression.
         * @param paramType Target parameter Type descriptor.
         * @return Lowered argument HIRExpr (value or address).
         */
        std::unique_ptr<HIRExpr> lowerArgForParam(const Expr* argExpr, const Type& paramType)
        {
            if (const auto* il = dynamic_cast<const InitListExpr*>(argExpr);
                il != nullptr && paramType.base == BaseTypeKind::Struct && !paramType.isPointer()
                && paramType.structName.rfind("std::initializer_list", 0) == 0) {
                Type ilStructT = paramType;
                ilStructT.isReference = false;
                ilStructT.isRvalueRef = false;
                ilStructT.isConst = false;
                ilStructT.isPointeeConst = false;

                Type elemT = !il->elements.empty()
                    ? il->elements[0]->richType
                    : Type::fromTypeKind(TypeKind::Int32);
                elemT.isReference = false;
                elemT.isRvalueRef = false;
                const uint64_t elemSz = std::max<uint64_t>(1u, sizeOfType(elemT));

                auto seq = std::make_unique<HIRSeqExpr>();
                uint32_t arrSlot = 0;
                const uint64_t elemCount = static_cast<uint64_t>(il->elements.size());
                if (elemCount > 0) {
                    Type arrT = elemT;
                    arrT.arrayLength = elemCount;
                    arrSlot = declareLocal("__init_arr_" + std::to_string(func_.localTypes.size()), arrT);
                    auto arrDecl = std::make_unique<HIRVarDeclStmt>();
                    arrDecl->localIndex = arrSlot;
                    arrDecl->type = TypeKind::Int64;
                    arrDecl->richType = arrT;
                    seq->stmts.push_back(std::move(arrDecl));

                    for (size_t i = 0; i < il->elements.size(); ++i) {
                        auto baseAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        baseAddr->type = TypeKind::Int64;
                        baseAddr->richType.base = BaseTypeKind::UInt64;
                        baseAddr->localIndex = arrSlot;
                        std::unique_ptr<HIRExpr> elemAddr = std::move(baseAddr);
                        if (i > 0) {
                            auto off = std::make_unique<HIRIntConst>();
                            off->type = TypeKind::Int64;
                            off->richType.base = BaseTypeKind::UInt64;
                            off->value = static_cast<int64_t>(i * elemSz);
                            auto add = std::make_unique<HIRBinaryExpr>();
                            add->type = TypeKind::Int64;
                            add->richType.base = BaseTypeKind::UInt64;
                            add->op = BinaryOp::Add;
                            add->lhs = std::move(elemAddr);
                            add->rhs = std::move(off);
                            elemAddr = std::move(add);
                        }
                        auto st = std::make_unique<HIRStoreMemExpr>();
                        st->type = elemT.toTypeKind();
                        st->richType = elemT;
                        st->address = std::move(elemAddr);
                        st->value = wrapImplicitCast(lowerExpr(il->elements[i]), elemT);
                        st->sizeBytes = static_cast<uint8_t>(elemSz > 8 ? 8 : elemSz);
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(st);
                        seq->stmts.push_back(std::move(es));
                    }
                }

                const uint32_t ilSlot = declareLocal("__init_list_" + std::to_string(func_.localTypes.size()), ilStructT);
                auto ilDecl = std::make_unique<HIRVarDeclStmt>();
                ilDecl->localIndex = ilSlot;
                ilDecl->type = TypeKind::Int64;
                ilDecl->richType = ilStructT;
                seq->stmts.push_back(std::move(ilDecl));

                // Field 0: const E* begin_
                {
                    auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    dstAddr->type = TypeKind::Int64;
                    dstAddr->richType.base = BaseTypeKind::UInt64;
                    dstAddr->localIndex = ilSlot;
                    std::unique_ptr<HIRExpr> beginVal;
                    if (elemCount > 0) {
                        auto arrAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        arrAddr->type = TypeKind::Int64;
                        arrAddr->richType.base = BaseTypeKind::UInt64;
                        arrAddr->localIndex = arrSlot;
                        beginVal = std::move(arrAddr);
                    } else {
                        auto nullPtr = std::make_unique<HIRIntConst>();
                        nullPtr->type = TypeKind::Int64;
                        nullPtr->richType.base = BaseTypeKind::UInt64;
                        nullPtr->value = 0;
                        beginVal = std::move(nullPtr);
                    }
                    auto stBegin = std::make_unique<HIRStoreMemExpr>();
                    stBegin->type = TypeKind::Int64;
                    stBegin->richType.base = BaseTypeKind::UInt64;
                    stBegin->address = std::move(dstAddr);
                    stBegin->value = std::move(beginVal);
                    stBegin->sizeBytes = 8;
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(stBegin);
                    seq->stmts.push_back(std::move(es));
                }

                // Field 1: size_t size_ at offset 8
                {
                    auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    dstAddr->type = TypeKind::Int64;
                    dstAddr->richType.base = BaseTypeKind::UInt64;
                    dstAddr->localIndex = ilSlot;
                    auto off = std::make_unique<HIRIntConst>();
                    off->type = TypeKind::Int64;
                    off->richType.base = BaseTypeKind::UInt64;
                    off->value = 8;
                    auto add = std::make_unique<HIRBinaryExpr>();
                    add->type = TypeKind::Int64;
                    add->richType.base = BaseTypeKind::UInt64;
                    add->op = BinaryOp::Add;
                    add->lhs = std::move(dstAddr);
                    add->rhs = std::move(off);

                    auto szConst = std::make_unique<HIRIntConst>();
                    szConst->type = TypeKind::Int64;
                    szConst->richType.base = BaseTypeKind::UInt64;
                    szConst->value = static_cast<int64_t>(elemCount);

                    auto stSize = std::make_unique<HIRStoreMemExpr>();
                    stSize->type = TypeKind::Int64;
                    stSize->richType.base = BaseTypeKind::UInt64;
                    stSize->address = std::move(add);
                    stSize->value = std::move(szConst);
                    stSize->sizeBytes = 8;
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(stSize);
                    seq->stmts.push_back(std::move(es));
                }

                auto ilAddr = std::make_unique<HIRAddrOfLocalExpr>();
                ilAddr->type = TypeKind::Int64;
                ilAddr->richType.base = BaseTypeKind::UInt64;
                ilAddr->localIndex = ilSlot;
                if (paramType.isReference) {
                    seq->type = TypeKind::Int64;
                    seq->richType.base = BaseTypeKind::UInt64;
                    seq->result = std::move(ilAddr);
                    return seq;
                }
                auto ld = std::make_unique<HIRLoadMemExpr>();
                ld->type = TypeKind::Int64;
                ld->richType = ilStructT;
                ld->address = std::move(ilAddr);
                ld->sizeBytes = 8;
                seq->type = TypeKind::Int64;
                seq->richType = ilStructT;
                seq->result = std::move(ld);
                return seq;
            }
            if (!paramType.isReference) {
                if (paramType.base == BaseTypeKind::Struct && !paramType.isPointer() && !paramType.isArray()) {
                    const StructDecl* sd = findStructDecl(tu_, paramType.structName);
                    if (sd != nullptr && abi_.isNonTrivialForCalls(sd, &tu_)) {
                        // [ISO/IEC 14882:2024 §11.9.3] Pass prvalue struct temporary directly without redundant copy.
                        if (!argExpr->isLValue && !argExpr->richType.isReference
                            && argExpr->richType.base == BaseTypeKind::Struct
                            && argExpr->richType.structName == paramType.structName) {
                            return lowerStructAddr(argExpr);
                        }
                        // [Itanium C++ ABI §3.1.1] Copy-construct non-trivial struct into caller temp and pass address.
                        Type tmpT = paramType;
                        tmpT.isConst = false;
                        const uint32_t tmpSlot = declareLocal("__nt_arg_" + std::to_string(func_.localTypes.size()), tmpT);
                        registerTempDestructorIfExtended(tmpSlot, tmpT);
                        auto decl = std::make_unique<HIRVarDeclStmt>();
                        decl->localIndex = tmpSlot;
                        decl->type = tmpT.toTypeKind();
                        decl->richType = tmpT;

                        auto seq = std::make_unique<HIRSeqExpr>();
                        seq->type = TypeKind::Int64;
                        seq->richType.base = BaseTypeKind::UInt64;
                        seq->stmts.push_back(std::move(decl));

                        const FunctionDecl* copyCtor = nullptr;
                        for (const FunctionDecl* m : sd->methods) {
                            if (m != nullptr && m->isConstructor && m->params.size() == 1u
                                && m->params[0].richType.base == BaseTypeKind::Struct
                                && m->params[0].richType.isReference && !m->params[0].richType.isRvalueRef) {
                                copyCtor = m;
                                break;
                            }
                        }
                        if (copyCtor != nullptr) {
                            auto cc = std::make_unique<HIRCallExpr>();
                            cc->type = TypeKind::Void;
                            cc->richType = Type::fromTypeKind(TypeKind::Void);
                            cc->calleeSymbol = abi_.mangleCtorSymbol(*copyCtor, CtorDtorVariant::Complete);
                            auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                            selfAddr->type = TypeKind::Int64;
                            selfAddr->richType.base = BaseTypeKind::UInt64;
                            selfAddr->localIndex = tmpSlot;
                            cc->args.push_back(std::move(selfAddr));
                            cc->args.push_back(lowerStructAddr(argExpr));
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(cc);
                            seq->stmts.push_back(std::move(es));
                        } else {
                            auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                            dstAddr->type = TypeKind::Int64;
                            dstAddr->richType.base = BaseTypeKind::UInt64;
                            dstAddr->localIndex = tmpSlot;
                            emitCopyBytes(std::move(dstAddr), lowerStructAddr(argExpr), sd->sizeBytes, seq->stmts);
                        }
                        auto outAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        outAddr->type = TypeKind::Int64;
                        outAddr->richType.base = BaseTypeKind::UInt64;
                        outAddr->localIndex = tmpSlot;
                        seq->result = std::move(outAddr);
                        return seq;
                    }
                    return lowerStructAddr(argExpr);
                }
                return wrapImplicitCast(lowerExpr(argExpr), paramType);
            }
            const bool returnsRefAddr = argExpr->richType.isReference
                && (dynamic_cast<const CallExpr*>(argExpr) != nullptr
                    || dynamic_cast<const CastExpr*>(argExpr) != nullptr
                    || dynamic_cast<const BinaryExpr*>(argExpr) != nullptr
                    || dynamic_cast<const IncDecExpr*>(argExpr) != nullptr);
            if (returnsRefAddr) {
                return adjustStructPtrConversion(lowerExpr(argExpr), argExpr->richType, paramType, false);
            }
            // [ISO/IEC 14882:2024 §7.5.4.1] Named array expressions are lvalues and bind directly to T (&)[N].
            if (argExpr->isLValue || argExpr->richType.isArray()) {
                return adjustStructPtrConversion(lowerLValueAddr(argExpr), argExpr->richType, paramType, false);
            }
            if (argExpr->richType.base == BaseTypeKind::Struct && !argExpr->richType.isPointer() && !argExpr->richType.isArray()) {
                return adjustStructPtrConversion(lowerStructAddr(argExpr), argExpr->richType, paramType, false);
            }
            Type tmpT = argExpr->richType;
            tmpT.isReference = false;
            const uint32_t tmpSlot = declareLocal(
                "__reftmp_" + std::to_string(func_.localTypes.size()),
                tmpT);
            auto tmpDecl = std::make_unique<HIRVarDeclStmt>();
            tmpDecl->localIndex = tmpSlot;
            tmpDecl->type = tmpT.toTypeKind();
            tmpDecl->richType = tmpT;
            tmpDecl->initializer = lowerExpr(argExpr);

            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = TypeKind::Int64;
            seq->richType.base = BaseTypeKind::UInt64;
            seq->stmts.push_back(std::move(tmpDecl));
            auto addr = std::make_unique<HIRAddrOfLocalExpr>();
            addr->type = TypeKind::Int64;
            addr->richType.base = BaseTypeKind::UInt64;
            addr->localIndex = tmpSlot;
            seq->result = std::move(addr);
            return adjustStructPtrConversion(std::move(seq), argExpr->richType, paramType, false);
        }

        /**
         * @brief Classify a parameter type for SysV AMD64 argument lowering.
         * @param paramType Source parameter type to classify.
         * @return SysVParamABI entry; non-trivial aggregates decay to indirect pointer passing.
         */
        SysVParamABI classifyCallArgABI(const Type& paramType) const
        {
            SysVParamABI argABI = abi_.classifySysVType(paramType, &tu_);
            if (argABI.isAggregate && argABI.isNonTrivialForCalls) {
                // [SysV AMD64 ABI §3.2.3] Pass non-trivial aggregates indirectly by pointer.
                argABI = SysVParamABI { };
            }
            return argABI;
        }

        /**
         * @brief Lower a call argument and record its matching SysV ABI classification.
         * @param call Target HIRCallExpr that receives the argument and ABI metadata.
         * @param argExpr Argument AST expression to lower.
         * @param calleeDecl Optional resolved callee declaration for parameter types.
         * @param paramIdx Zero-based parameter index inside calleeDecl.
         */
        void appendCallArgWithABI(
            HIRCallExpr& call,
            const Expr* argExpr,
            const FunctionDecl* calleeDecl,
            size_t paramIdx)
        {
            if (calleeDecl != nullptr && paramIdx < calleeDecl->params.size()) {
                const Type& pT = calleeDecl->params[paramIdx].richType;
                call.args.push_back(lowerArgForParam(argExpr, pT));
                call.callArgABIs.push_back(classifyCallArgABI(pT));
            } else {
                call.args.push_back(lowerExpr(argExpr));
                call.callArgABIs.push_back(classifyCallArgABI(argExpr->richType));
            }
        }

        /**
         * @brief Wrap a call expression returning a SysV aggregate into a temporary local slot.
         * @param call Lowered HIRCallExpr node.
         * @param retType Source return type of the callee.
         * @return Original call if scalar/void, or an HIRSeqExpr returning the aggregate temporary address.
         */
        std::unique_ptr<HIRExpr> wrapCallAggregateReturn(
            std::unique_ptr<HIRCallExpr> call,
            const Type& retType)
        {
            const SysVParamABI retParamABI = abi_.classifySysVType(retType, &tu_);
            if (!retParamABI.isAggregate) {
                return call;
            }
            SysVAggregateABI retAggABI;
            retAggABI.isAggregate = retParamABI.isAggregate;
            retAggABI.isMemory = retParamABI.isMemory;
            retAggABI.isNonTrivialForCalls = retParamABI.isNonTrivialForCalls;
            retAggABI.sizeBytes = retParamABI.sizeBytes;
            retAggABI.alignBytes = retParamABI.alignBytes;
            retAggABI.eightbyteCount = retParamABI.eightbyteCount;
            retAggABI.eightbytes[0] = retParamABI.eightbytes[0];
            retAggABI.eightbytes[1] = retParamABI.eightbytes[1];
            call->callReturnABI = retAggABI;
            call->callHasSret = retAggABI.isMemory;

            Type retObjT = retType;
            retObjT.isReference = false;
            const uint32_t aggSlot = declareLocal("__op_ret_" + std::to_string(func_.localTypes.size()), retObjT);
            registerTempDestructorIfExtended(aggSlot, retObjT);
            auto seq = std::make_unique<HIRSeqExpr>();
            seq->type = TypeKind::Int64;
            seq->richType = retType;
            auto retDecl = std::make_unique<HIRVarDeclStmt>();
            retDecl->localIndex = aggSlot;
            retDecl->type = TypeKind::Int64;
            retDecl->richType = retObjT;
            seq->stmts.push_back(std::move(retDecl));

            auto retAddr = std::make_unique<HIRAddrOfLocalExpr>();
            retAddr->type = TypeKind::Int64;
            retAddr->richType.base = BaseTypeKind::UInt64;
            retAddr->localIndex = aggSlot;
            if (call->callHasSret) {
                call->args.insert(call->args.begin(), std::move(retAddr));
                if (!call->callArgABIs.empty()) {
                    call->callArgABIs.insert(call->callArgABIs.begin(), SysVParamABI { });
                }
            } else {
                call->aggRetDest = std::move(retAddr);
            }
            auto es = std::make_unique<HIRExprStmt>();
            es->expr = std::move(call);
            seq->stmts.push_back(std::move(es));

            auto outAddr = std::make_unique<HIRAddrOfLocalExpr>();
            outAddr->type = TypeKind::Int64;
            outAddr->richType.base = BaseTypeKind::UInt64;
            outAddr->localIndex = aggSlot;
            seq->result = std::move(outAddr);
            return seq;
        }

        /**
         * @brief Emit store statements initializing captured lambda fields into targetSlot.
         * @param lam Source LambdaExpr AST node.
         * @param targetSlot Local stack slot index holding the closure object.
         * @param stmtsOut Output statement vector receiving initialization stores.
         */
        void emitLambdaCaptures(
            const LambdaExpr* lam,
            uint32_t targetSlot,
            std::vector<std::unique_ptr<HIRStmt>>& stmtsOut)
        {
            const StructDecl* sd = findStructDecl(tu_, lam->synthesizedStructName);
            if (sd == nullptr) {
                return;
            }
            for (size_t i = 0; i < lam->resolvedCaptureNames.size() && i < sd->fields.size(); ++i) {
                const std::string& capName = lam->resolvedCaptureNames[i];
                const bool byRef = (i < lam->resolvedCaptureByRef.size()) ? lam->resolvedCaptureByRef[i] : false;
                const StructField& sf = sd->fields[i];
                uint32_t outerIdx = 0;
                const Expr* explicitInitExpr = nullptr;
                for (const LambdaCapture& lc : lam->captures) {
                    if (lc.name == capName && lc.initExpr != nullptr) {
                        explicitInitExpr = lc.initExpr;
                        break;
                    }
                }
                if (explicitInitExpr != nullptr) {
                    auto makeInitFieldAddr = [&](uint64_t extraOff) -> std::unique_ptr<HIRExpr> {
                        auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        dstAddr->type = TypeKind::Int64;
                        dstAddr->richType.base = BaseTypeKind::UInt64;
                        dstAddr->localIndex = targetSlot;
                        const uint64_t totalOff = sf.offsetBytes + extraOff;
                        if (totalOff == 0) {
                            return dstAddr;
                        }
                        auto off = std::make_unique<HIRIntConst>();
                        off->type = TypeKind::Int64;
                        off->richType.base = BaseTypeKind::UInt64;
                        off->value = static_cast<int64_t>(totalOff);
                        auto add = std::make_unique<HIRBinaryExpr>();
                        add->type = TypeKind::Int64;
                        add->richType.base = BaseTypeKind::UInt64;
                        add->op = BinaryOp::Add;
                        add->lhs = std::move(dstAddr);
                        add->rhs = std::move(off);
                        return add;
                    };
                    Type initT = explicitInitExpr->richType;
                    initT.isReference = false;
                    const uint64_t initSz = sizeOfType(initT);
                    auto st = std::make_unique<HIRStoreMemExpr>();
                    st->type = initT.toTypeKind();
                    st->richType = initT;
                    st->address = makeInitFieldAddr(0);
                    st->value = byRef ? lowerLValueAddr(explicitInitExpr) : lowerExpr(explicitInitExpr);
                    st->sizeBytes = static_cast<uint8_t>(byRef ? 8 : (initSz > 8 ? 8 : (initSz == 0 ? 1 : initSz)));
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(st);
                    stmtsOut.push_back(std::move(es));
                    continue;
                }
                Type outerT { };
                if (findLocal(capName, outerIdx)) {
                    outerT = func_.localRichTypes[outerIdx];
                } else {
                    // [ISO/IEC 14882:2024 §7.5.5.2] Initialize implicit member captures from enclosing `this`.
                    bool foundField = false;
                    uint32_t thisIdx = 0;
                    if (findLocal("this", thisIdx) && thisIdx < func_.localRichTypes.size()) {
                        const Type& thisT = func_.localRichTypes[thisIdx];
                        if (const StructDecl* outerSd = findStructDecl(tu_, thisT.structName)) {
                            for (const StructField& f : outerSd->fields) {
                                if (f.name == capName) {
                                    outerT = f.type;
                                    foundField = true;
                                    break;
                                }
                            }
                        }
                    }
                    if (!foundField) {
                        continue;
                    }
                }
                DeclRefExpr capRef;
                capRef.name = capName;
                capRef.richType = outerT;
                capRef.inferredType = outerT.toTypeKind();
                capRef.isLValue = !outerT.isArray();

                auto makeFieldAddr = [&](uint64_t extraOff) -> std::unique_ptr<HIRExpr> {
                    auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    dstAddr->type = TypeKind::Int64;
                    dstAddr->richType.base = BaseTypeKind::UInt64;
                    dstAddr->localIndex = targetSlot;
                    const uint64_t totalOff = sf.offsetBytes + extraOff;
                    if (totalOff == 0) {
                        return dstAddr;
                    }
                    auto off = std::make_unique<HIRIntConst>();
                    off->type = TypeKind::Int64;
                    off->richType.base = BaseTypeKind::UInt64;
                    off->value = static_cast<int64_t>(totalOff);
                    auto add = std::make_unique<HIRBinaryExpr>();
                    add->type = TypeKind::Int64;
                    add->richType.base = BaseTypeKind::UInt64;
                    add->op = BinaryOp::Add;
                    add->lhs = std::move(dstAddr);
                    add->rhs = std::move(off);
                    return add;
                };

                if (byRef) {
                    auto st = std::make_unique<HIRStoreMemExpr>();
                    st->type = TypeKind::Int64;
                    st->richType.base = BaseTypeKind::UInt64;
                    st->address = makeFieldAddr(0);
                    st->value = lowerLValueAddr(&capRef);
                    st->sizeBytes = 8;
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(st);
                    stmtsOut.push_back(std::move(es));
                    continue;
                }

                const uint64_t sz = sizeOfType(outerT);
                if (outerT.base == BaseTypeKind::Struct && !outerT.isPointer() && sz > 0) {
                    for (uint64_t w = 0; w < sz; w += 8) {
                        const uint8_t chunk = static_cast<uint8_t>((sz - w >= 8) ? 8 : (sz - w));
                        auto srcBase = lowerLValueAddr(&capRef);
                        if (w > 0) {
                            auto off = std::make_unique<HIRIntConst>();
                            off->type = TypeKind::Int64;
                            off->richType.base = BaseTypeKind::UInt64;
                            off->value = static_cast<int64_t>(w);
                            auto add = std::make_unique<HIRBinaryExpr>();
                            add->type = TypeKind::Int64;
                            add->richType.base = BaseTypeKind::UInt64;
                            add->op = BinaryOp::Add;
                            add->lhs = std::move(srcBase);
                            add->rhs = std::move(off);
                            srcBase = std::move(add);
                        }
                        auto ld = std::make_unique<HIRLoadMemExpr>();
                        ld->type = TypeKind::Int64;
                        ld->richType.base = BaseTypeKind::UInt64;
                        ld->address = std::move(srcBase);
                        ld->sizeBytes = chunk;
                        ld->isSigned = false;

                        auto st = std::make_unique<HIRStoreMemExpr>();
                        st->type = TypeKind::Int64;
                        st->richType.base = BaseTypeKind::UInt64;
                        st->address = makeFieldAddr(w);
                        st->value = std::move(ld);
                        st->sizeBytes = chunk;
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(st);
                        stmtsOut.push_back(std::move(es));
                    }
                    continue;
                }

                auto st = std::make_unique<HIRStoreMemExpr>();
                st->type = outerT.toTypeKind();
                st->richType = outerT;
                st->richType.isReference = false;
                st->address = makeFieldAddr(0);
                st->value = lowerExpr(&capRef);
                st->sizeBytes = static_cast<uint8_t>(sz > 8 ? 8 : (sz == 0 ? 1 : sz));
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(st);
                stmtsOut.push_back(std::move(es));
            }
        }

        /**
         * @brief Intern a string literal into .rodata and return its unique ELF symbol.
         * @param str Decoded string bytes.
         * @return Assigned ELF symbol name.
         */
        std::string internString(const std::string& str)
        {
            const std::string sym = ".Lstr_" + std::to_string(module_.globals.size());
            std::vector<uint8_t> bytes(str.begin(), str.end());
            bytes.push_back(0u);
            module_.globals.push_back(HIRGlobal { sym, SectionKind::Rodata, bytes.size(), 1, std::move(bytes), { }, "", false, false });
            return sym;
        }

        /**
         * @brief Lower an lvalue AST expression into an address HIRExpr.
         * @param expr Lvalue expression (DeclRef, Deref, Member, or Subscript).
         * @return Owned address HIRExpr.
         */
        std::unique_ptr<HIRExpr> lowerLValueAddr(const Expr* expr)
        {
            if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
                if (!ref->resolvedGlobalName.empty()) {
                    if (const auto gIt = globalSymbols_.find(ref->resolvedGlobalName); gIt != globalSymbols_.end()) {
                        auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                        gNode->type = TypeKind::Int64;
                        gNode->richType.base = BaseTypeKind::UInt64;
                        gNode->symbolName = gIt->second;
                        return gNode;
                    }
                }
                if (const auto stIt = staticLocalSymbols_.find(ref->name); stIt != staticLocalSymbols_.end()) {
                    auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                    gNode->type = TypeKind::Int64;
                    gNode->richType.base = BaseTypeKind::UInt64;
                    gNode->symbolName = stIt->second;
                    for (const HIRGlobal& g : module_.globals) {
                        if (g.symbolName == gNode->symbolName
                            && (g.section == SectionKind::TData || g.section == SectionKind::TBss)) {
                            gNode->isThreadLocal = true;
                            break;
                        }
                    }
                    return gNode;
                }
                uint32_t localIdx = 0;
                if (findLocal(ref->name, localIdx)) {
                    if (ref->richType.isReference
                        || (localIdx < func_.localRichTypes.size() && func_.localRichTypes[localIdx].isReference)
                        || isNonTrivialParamSlot(localIdx)) {
                        auto node = std::make_unique<HIRLocalRef>();
                        node->type = TypeKind::Int64;
                        node->richType.base = BaseTypeKind::UInt64;
                        node->localIndex = localIdx;
                        return node;
                    }
                    auto node = std::make_unique<HIRAddrOfLocalExpr>();
                    node->type = TypeKind::Int64;
                    node->richType.base = BaseTypeKind::UInt64;
                    node->localIndex = localIdx;
                    return node;
                }
                const auto coroIt = coroFrameOffsets_.find(ref->name);
                if (inCoroResume_ && coroIt != coroFrameOffsets_.end()) {
                    auto frameRef = std::make_unique<HIRLocalRef>();
                    frameRef->type = TypeKind::Int64;
                    frameRef->richType.base = BaseTypeKind::UInt64;
                    frameRef->localIndex = coroFrameLocalIdx_;
                    if (coroIt->second == 0) {
                        return frameRef;
                    }
                    auto offConst = std::make_unique<HIRIntConst>();
                    offConst->type = TypeKind::Int64;
                    offConst->richType.base = BaseTypeKind::UInt64;
                    offConst->value = static_cast<int64_t>(coroIt->second);
                    auto add = std::make_unique<HIRBinaryExpr>();
                    add->type = TypeKind::Int64;
                    add->richType.base = BaseTypeKind::UInt64;
                    add->op = BinaryOp::Add;
                    add->lhs = std::move(frameRef);
                    add->rhs = std::move(offConst);
                    return add;
                }
                // Check implicit this->field inside a struct method.
                uint32_t thisIdx = 0;
                if (findLocal("this", thisIdx)) {
                    for (const StructDecl* sd : tu_.structs) {
                        if (!sd->isForwardDecl && sd->qualifiedName == currentOwnerStruct_) {
                            for (const StructField& f : sd->fields) {
                                if (f.name == ref->name) {
                                    auto basePtr = std::make_unique<HIRLocalRef>();
                                    basePtr->type = TypeKind::Int64;
                                    basePtr->richType.base = BaseTypeKind::UInt64;
                                    basePtr->localIndex = thisIdx;
                                    std::unique_ptr<HIRExpr> fieldAddr = std::move(basePtr);
                                    if (f.offsetBytes != 0) {
                                        auto off = std::make_unique<HIRIntConst>();
                                        off->type = TypeKind::Int64;
                                        off->richType.base = BaseTypeKind::UInt64;
                                        off->value = static_cast<int64_t>(f.offsetBytes);
                                        auto add = std::make_unique<HIRBinaryExpr>();
                                        add->type = TypeKind::Int64;
                                        add->richType.base = BaseTypeKind::UInt64;
                                        add->op = BinaryOp::Add;
                                        add->lhs = std::move(fieldAddr);
                                        add->rhs = std::move(off);
                                        fieldAddr = std::move(add);
                                    }
                                    if (f.type.isReference) {
                                        auto deref = std::make_unique<HIRLoadMemExpr>();
                                        deref->type = TypeKind::Int64;
                                        deref->richType.base = BaseTypeKind::UInt64;
                                        deref->address = std::move(fieldAddr);
                                        deref->sizeBytes = 8;
                                        deref->isSigned = false;
                                        return deref;
                                    }
                                    return fieldAddr;
                                }
                            }
                        }
                    }
                }
                if (ref->resolvedFuncDecl != nullptr) {
                    auto node = std::make_unique<HIRGlobalAddrExpr>();
                    node->type = TypeKind::Int64;
                    node->richType.base = BaseTypeKind::UInt64;
                    node->symbolName = abi_.mangleItaniumSymbol(*ref->resolvedFuncDecl);
                    return node;
                }
                const auto git = globalSymbols_.find(ref->name);
                std::string resolvedSym = ref->name;
                if (git != globalSymbols_.end()) {
                    resolvedSym = git->second;
                } else if (const auto sit = symbols_.find(ref->name); sit != symbols_.end()) {
                    resolvedSym = sit->second;
                } else if (activeFuncDecl_ != nullptr) {
                    for (size_t n = activeFuncDecl_->scopeNamespaces.size(); n > 0; --n) {
                        std::string prefix;
                        if (activeFuncDecl_->scopeNamespaces[n - 1].find("::") != std::string::npos) {
                            prefix = activeFuncDecl_->scopeNamespaces[n - 1] + "::";
                        } else {
                            for (size_t i = 0; i < n; ++i) {
                                prefix.append(activeFuncDecl_->scopeNamespaces[i]);
                                prefix.append("::");
                            }
                        }
                        if (const auto qsit = symbols_.find(prefix + ref->name); qsit != symbols_.end()) {
                            resolvedSym = qsit->second;
                            break;
                        }
                    }
                }
                auto node = std::make_unique<HIRGlobalAddrExpr>();
                node->type = TypeKind::Int64;
                node->richType.base = BaseTypeKind::UInt64;
                node->symbolName = std::move(resolvedSym);
                for (const HIRGlobal& g : module_.globals) {
                    if (g.symbolName == node->symbolName && (g.section == SectionKind::TData || g.section == SectionKind::TBss)) {
                        node->isThreadLocal = true;
                        break;
                    }
                }
                if (ref->richType.isReference) {
                    auto load = std::make_unique<HIRLoadMemExpr>();
                    load->type = TypeKind::Int64;
                    load->richType.base = BaseTypeKind::UInt64;
                    load->address = std::move(node);
                    load->sizeBytes = 8u;
                    return load;
                }
                return node;
            }
            if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr)) {
                if (qref->resolvedFuncDecl != nullptr) {
                    auto node = std::make_unique<HIRGlobalAddrExpr>();
                    node->type = TypeKind::Int64;
                    node->richType.base = BaseTypeKind::UInt64;
                    node->symbolName = abi_.mangleItaniumSymbol(*qref->resolvedFuncDecl);
                    return node;
                }
                const auto git = globalSymbols_.find(qref->resolvedQualifiedName);
                std::string resolvedSym = qref->resolvedQualifiedName;
                if (git != globalSymbols_.end()) {
                    resolvedSym = git->second;
                } else if (const auto sit = symbols_.find(qref->resolvedQualifiedName); sit != symbols_.end()) {
                    resolvedSym = sit->second;
                }
                auto node = std::make_unique<HIRGlobalAddrExpr>();
                node->type = TypeKind::Int64;
                node->richType.base = BaseTypeKind::UInt64;
                node->symbolName = std::move(resolvedSym);
                for (const HIRGlobal& g : module_.globals) {
                    if (g.symbolName == node->symbolName && (g.section == SectionKind::TData || g.section == SectionKind::TBss)) {
                        node->isThreadLocal = true;
                        break;
                    }
                }
                if (qref->richType.isReference) {
                    auto load = std::make_unique<HIRLoadMemExpr>();
                    load->type = TypeKind::Int64;
                    load->richType.base = BaseTypeKind::UInt64;
                    load->address = std::move(node);
                    load->sizeBytes = 8u;
                    return load;
                }
                return node;
            }
            if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
                auto node = std::make_unique<HIRTernaryExpr>();
                node->type = TypeKind::Int64;
                node->richType.base = BaseTypeKind::UInt64;
                node->condition = wrapImplicitCast(lowerExpr(tern->condition), Type::fromTypeKind(TypeKind::Bool));
                node->thenExpr = lowerLValueAddr(tern->thenExpr);
                node->elseExpr = lowerLValueAddr(tern->elseExpr);
                return node;
            }
            if (const auto* unary = dynamic_cast<const UnaryExpr*>(expr)) {
                if (unary->op == UnaryOp::Deref && unary->resolvedDecl != nullptr) {
                    auto call = std::make_unique<HIRCallExpr>();
                    call->type = TypeKind::Int64;
                    call->richType = unary->richType;
                    call->calleeSymbol = abi_.mangleItaniumSymbol(*unary->resolvedDecl);
                    call->args.push_back(lowerLValueAddr(unary->operand));
                    return call;
                }
                if (unary->op == UnaryOp::Deref) {
                    return lowerExpr(unary->operand);
                }
            }
            if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr);
                bin != nullptr && (bin->op == BinaryOp::DotStar || bin->op == BinaryOp::ArrowStar)) {
                // [ISO/IEC 14882:2024 §7.6.4] Sequence left operand before pointer-to-member operand.
                auto basePtr = (bin->op == BinaryOp::DotStar) ? lowerLValueAddr(bin->lhs) : lowerExpr(bin->lhs);
                auto offset = lowerExpr(bin->rhs);
                auto add = std::make_unique<HIRBinaryExpr>();
                add->type = TypeKind::Int64;
                add->richType.base = BaseTypeKind::UInt64;
                add->op = BinaryOp::Add;
                add->lhs = std::move(basePtr);
                add->rhs = std::move(offset);
                return add;
            }
            if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
                std::unique_ptr<HIRExpr> baseAddr;
                if (mem->resolvedDecl != nullptr) {
                    auto arrowCall = std::make_unique<HIRCallExpr>();
                    arrowCall->type = TypeKind::Int64;
                    arrowCall->richType = mem->resolvedDecl->returnRichType;
                    arrowCall->calleeSymbol = abi_.mangleItaniumSymbol(*mem->resolvedDecl);
                    const bool baseHoldsAddr = mem->base->richType.isReference
                        && dynamic_cast<const SubscriptExpr*>(mem->base) == nullptr;
                    arrowCall->args.push_back(baseHoldsAddr ? lowerExpr(mem->base) : lowerLValueAddr(mem->base));
                    baseAddr = std::move(arrowCall);
                } else {
                    const bool baseHoldsAddr = mem->isArrow
                        || (mem->base->richType.isReference && dynamic_cast<const SubscriptExpr*>(mem->base) == nullptr);
                    baseAddr = baseHoldsAddr ? lowerExpr(mem->base) : lowerLValueAddr(mem->base);
                    if (baseAddr == nullptr) {
                        // [ISO/IEC 14882:2024 §7.3.5] Materialize temporary prvalue struct such as InitListExpr.
                        baseAddr = lowerExpr(mem->base);
                    }
                }
                if (mem->resolvedOffsetBytes == 0) {
                    if (baseAddr != nullptr) {
                        // [ISO/IEC 14882:2024 §7.6.1.5] Member address is a non-reference pointer value even at offset 0.
                        baseAddr->type = TypeKind::Int64;
                        baseAddr->richType = Type { };
                        baseAddr->richType.base = BaseTypeKind::UInt64;
                    }
                    return baseAddr;
                }
                auto off = std::make_unique<HIRIntConst>();
                off->type = TypeKind::Int64;
                off->richType.base = BaseTypeKind::UInt64;
                off->value = static_cast<int64_t>(mem->resolvedOffsetBytes);
                auto add = std::make_unique<HIRBinaryExpr>();
                add->type = TypeKind::Int64;
                add->richType.base = BaseTypeKind::UInt64;
                add->op = BinaryOp::Add;
                add->lhs = std::move(baseAddr);
                add->rhs = std::move(off);
                return add;
            }
            if (const auto* sub = dynamic_cast<const SubscriptExpr*>(expr)) {
                if (sub->resolvedDecl != nullptr || !sub->resolvedOperatorSymbol.empty()) {
                    auto call = std::make_unique<HIRCallExpr>();
                    call->type = TypeKind::Int64;
                    call->richType = sub->richType;
                    if (sub->resolvedDecl != nullptr) {
                        call->calleeSymbol = abi_.mangleItaniumSymbol(*sub->resolvedDecl);
                    } else {
                        const auto symIt = symbols_.find(sub->resolvedOperatorSymbol);
                        call->calleeSymbol = (symIt != symbols_.end()) ? symIt->second : sub->resolvedOperatorSymbol;
                    }
                    call->args.push_back(lowerLValueAddr(sub->base));
                    call->args.push_back(lowerExpr(sub->index));
                    return call;
                }
                auto basePtr = (sub->base->richType.isArray()
                                   || (tu_.typeSystem != nullptr && sub->base->richType.canonicalType.isValid()
                                       && tu_.typeSystem->kindOf(sub->base->richType.canonicalType) == TypeNodeKind::Array))
                    ? lowerLValueAddr(sub->base)
                    : lowerExpr(sub->base);
                auto idxExpr = lowerExpr(sub->index);
                Type elemT = sub->richType;
                elemT.isReference = false;
                elemT.isRvalueRef = false;
                const uint64_t elemSz = sizeOfType(elemT);
                auto scaledIdx = std::move(idxExpr);
                if (elemSz > 1) {
                    auto szConst = std::make_unique<HIRIntConst>();
                    szConst->type = TypeKind::Int64;
                    szConst->richType.base = BaseTypeKind::Int64;
                    szConst->value = static_cast<int64_t>(elemSz);
                    auto mul = std::make_unique<HIRBinaryExpr>();
                    mul->type = TypeKind::Int64;
                    mul->richType.base = BaseTypeKind::Int64;
                    mul->op = BinaryOp::Mul;
                    mul->lhs = std::move(scaledIdx);
                    mul->rhs = std::move(szConst);
                    scaledIdx = std::move(mul);
                }
                auto add = std::make_unique<HIRBinaryExpr>();
                add->type = TypeKind::Int64;
                add->richType.base = BaseTypeKind::UInt64;
                add->op = BinaryOp::Add;
                add->lhs = std::move(basePtr);
                add->rhs = std::move(scaledIdx);
                return add;
            }
            if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
                if (cast->kind == CastKind::BitCast && cast->richType.base == BaseTypeKind::Struct
                    && !cast->richType.isPointer()) {
                    return lowerExpr(cast);
                }
                if (cast->expr != nullptr && (cast->richType.isReference || cast->expr->richType.isReference)) {
                    auto addr = lowerLValueAddr(cast->expr);
                    if (addr != nullptr) {
                        if (cast->baseOffsetDelta != 0) {
                            addr = adjustPtrStatic(std::move(addr), cast->baseOffsetDelta, false);
                        } else {
                            addr = adjustStructPtrConversion(std::move(addr), cast->expr->richType, cast->targetType, false);
                        }
                    }
                    return addr;
                }
            }
            if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
                if (call->richType.isReference || (call->richType.base == BaseTypeKind::Struct && !call->richType.isPointer())) {
                    return lowerExpr(call);
                }
            }
            if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
                if (bin->richType.isReference) {
                    return lowerExpr(bin);
                }
            }
            if (const auto* unary = dynamic_cast<const UnaryExpr*>(expr)) {
                if (unary->richType.isReference) {
                    return lowerExpr(unary);
                }
            }
            if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
                auto node = std::make_unique<HIRTernaryExpr>();
                node->type = TypeKind::Int64;
                node->richType.base = BaseTypeKind::UInt64;
                node->condition = wrapImplicitCast(lowerExpr(tern->condition), Type::fromTypeKind(TypeKind::Bool));
                node->thenExpr = lowerLValueAddr(tern->thenExpr);
                if (node->thenExpr == nullptr) {
                    node->thenExpr = lowerStructAddr(tern->thenExpr);
                }
                node->elseExpr = lowerLValueAddr(tern->elseExpr);
                if (node->elseExpr == nullptr) {
                    node->elseExpr = lowerStructAddr(tern->elseExpr);
                }
                return node;
            }
            return nullptr;
        }

        /**
         * @brief Wrap an HIR expression in HIRCastExpr when floating-point or bool conversion is needed.
         * @param expr Source HIR expression.
         * @param targetType Destination C++23 Type.
         * @return Original or cast-wrapped HIR expression.
         */
        std::unique_ptr<HIRExpr> wrapImplicitCast(std::unique_ptr<HIRExpr> expr, const Type& targetType)
        {
            if (expr == nullptr) {
                return nullptr;
            }
            if (expr->richType.isReference && !targetType.isReference && !expr->richType.isArray()) {
                Type valT = expr->richType;
                valT.isReference = false;
                const uint64_t sz = (valT.base == BaseTypeKind::Struct && !valT.isPointer())
                    ? sizeOfType(targetType)
                    : sizeOfType(valT);
                auto load = std::make_unique<HIRLoadMemExpr>();
                load->type = (targetType.base == BaseTypeKind::Struct && !targetType.isPointer())
                    ? TypeKind::Int64
                    : valT.toTypeKind();
                load->richType = (targetType.base == BaseTypeKind::Struct && !targetType.isPointer())
                    ? targetType
                    : valT;
                load->address = std::move(expr);
                load->sizeBytes = static_cast<uint8_t>(sz > 8 ? 8 : (sz == 0 ? 1 : sz));
                load->isSigned = (targetType.base != BaseTypeKind::Struct || targetType.isPointer()) && valT.isSigned();
                load->isVolatile = valT.isVolatile;
                if (targetType.base == BaseTypeKind::Struct && !targetType.isPointer()) {
                    return load;
                }
                expr = std::move(load);
            }
            const bool srcFp = expr->richType.isFloatingPoint();
            const bool dstFp = targetType.isFloatingPoint();
            const bool needCast = (srcFp != dstFp)
                || (srcFp && dstFp && expr->richType.base != targetType.base)
                || (srcFp && targetType.base == BaseTypeKind::Bool);
            if (needCast) {
                auto castNode = std::make_unique<HIRCastExpr>();
                castNode->type = targetType.toTypeKind();
                castNode->richType = targetType;
                castNode->value = std::move(expr);
                return castNode;
            }
            const Type srcType = expr->richType;
            return adjustStructPtrConversion(std::move(expr), srcType, targetType, targetType.isPointer());
        }

        /**
         * @brief Adjust a struct pointer or reference by a static byte offset.
         * @param ptr Lowered base pointer HIR expression.
         * @param delta Signed byte offset delta.
         * @param nullCheck True for pointer conversions that preserve null pointers.
         * @return Adjusted pointer HIR expression.
         */
        std::unique_ptr<HIRExpr> adjustPtrStatic(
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

        /**
         * @brief Adjust a derived struct pointer or reference to match dstType's base subobject.
         * @param ptr Lowered pointer HIR expression.
         * @param srcType Original expression Type.
         * @param dstType Target Type.
         * @param nullCheck True for pointer conversions that preserve null pointers.
         * @return Adjusted pointer HIR expression.
         */
        std::unique_ptr<HIRExpr> adjustStructPtrConversion(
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
                if (srcSd->virtualBases[vbIdx].baseQualifiedName == dstType.structName) {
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

                    auto adjusted = std::make_unique<HIRBinaryExpr>();
                    adjusted->type = TypeKind::Int64;
                    adjusted->richType = dstType;
                    adjusted->op = BinaryOp::Add;
                    adjusted->lhs = makeRef();
                    adjusted->rhs = std::move(vbaseOff);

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

        /**
         * @brief Extract and optionally sign-extend a bit-field from a raw storage unit load.
         * @param rawUnit Loaded unsigned storage unit expression.
         * @param bitOffset Bit position inside storage unit.
         * @param bitWidth Width of the bit-field in bits.
         * @param fieldType Target field C++23 Type.
         * @return Extracted field HIR expression.
         */
        std::unique_ptr<HIRExpr> emitExtractBitfield(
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

        /**
         * @brief Emit a read-modify-write bit-field store preserving adjacent bits.
         * @param addrExpr Lowered address of the backing storage unit.
         * @param unitBytes Storage unit byte size (1, 2, 4, or 8).
         * @param bitOffset Bit offset inside storage unit.
         * @param bitWidth Bit-field width in bits.
         * @param fieldType Field C++23 Type.
         * @param newVal New value expression to store into the bit-field.
         * @return Sequence expression returning the stored field value.
         */
        std::unique_ptr<HIRExpr> emitStoreBitfield(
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

        /**
         * @brief Lower an AST expression to an owned HIRExpr.
         * @param expr Input AST expression.
         * @return Owned lowered HIRExpr.
         */
        std::unique_ptr<HIRExpr> lowerExpr(const Expr* expr)
        {
            if (const auto* lit = dynamic_cast<const IntLiteralExpr*>(expr)) {
                auto node = std::make_unique<HIRIntConst>();
                node->type = lit->inferredType;
                node->richType = lit->richType;
                node->value = lit->value;
                return node;
            }
            if (const auto* fl = dynamic_cast<const FloatLiteralExpr*>(expr)) {
                auto node = std::make_unique<HIRFloatConst>();
                node->type = fl->isFloat32 ? TypeKind::Float32 : TypeKind::Float64;
                node->richType = fl->richType;
                node->value = fl->value;
                node->isFloat32 = fl->isFloat32;
                return node;
            }
            if (const auto* lit = dynamic_cast<const BoolLiteralExpr*>(expr)) {
                auto node = std::make_unique<HIRBoolConst>();
                node->type = TypeKind::Bool;
                node->richType = lit->richType;
                node->value = lit->value;
                return node;
            }
            if (dynamic_cast<const NullLiteralExpr*>(expr) != nullptr) {
                auto node = std::make_unique<HIRIntConst>();
                node->type = TypeKind::Int64;
                node->richType.base = BaseTypeKind::NullPtr;
                node->value = 0;
                return node;
            }
            if (const auto* sl = dynamic_cast<const StringLiteralExpr*>(expr)) {
                auto node = std::make_unique<HIRGlobalAddrExpr>();
                node->type = TypeKind::Int64;
                node->richType = sl->richType;
                node->symbolName = internString(sl->value);
                return node;
            }
            if (const auto* te = dynamic_cast<const ThisExpr*>(expr)) {
                uint32_t thisIdx = 0;
                findLocal("this", thisIdx);
                auto node = std::make_unique<HIRLocalRef>();
                node->type = TypeKind::Int64;
                node->richType = te->richType;
                node->localIndex = thisIdx;
                return node;
            }
            if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
                if (!ref->resolvedGlobalName.empty()) {
                    if (const auto gIt = globalSymbols_.find(ref->resolvedGlobalName); gIt != globalSymbols_.end()) {
                        auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                        gNode->type = TypeKind::Int64;
                        gNode->richType.base = BaseTypeKind::UInt64;
                        gNode->symbolName = gIt->second;
                        if (ref->richType.isArray() || (ref->richType.base == BaseTypeKind::Struct && !ref->richType.isPointer())) {
                            return gNode;
                        }
                        auto load = std::make_unique<HIRLoadMemExpr>();
                        load->type = ref->inferredType;
                        load->richType = ref->richType;
                        load->address = std::move(gNode);
                        load->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, ref->richType.scalarSizeBytes())));
                        load->isSigned = ref->richType.isSigned();
                        load->isVolatile = ref->richType.isVolatile;
                        return load;
                    }
                }
                if (const auto stIt = staticLocalSymbols_.find(ref->name); stIt != staticLocalSymbols_.end()) {
                    auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                    gNode->type = TypeKind::Int64;
                    gNode->richType.base = BaseTypeKind::UInt64;
                    gNode->symbolName = stIt->second;
                    for (const HIRGlobal& g : module_.globals) {
                        if (g.symbolName == gNode->symbolName
                            && (g.section == SectionKind::TData || g.section == SectionKind::TBss)) {
                            gNode->isThreadLocal = true;
                            break;
                        }
                    }
                    if (ref->richType.isArray() || (ref->richType.base == BaseTypeKind::Struct && !ref->richType.isPointer())) {
                        return gNode;
                    }
                    auto load = std::make_unique<HIRLoadMemExpr>();
                    load->type = ref->inferredType;
                    load->richType = ref->richType;
                    load->address = std::move(gNode);
                    load->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, ref->richType.scalarSizeBytes())));
                    load->isSigned = ref->richType.isSigned();
                    load->isVolatile = ref->richType.isVolatile;
                    return load;
                }
                uint32_t localIdx = 0;
                if (findLocal(ref->name, localIdx)) {
                    if (ref->richType.isArray()) {
                        if (ref->richType.isReference
                            || (localIdx < func_.localRichTypes.size() && func_.localRichTypes[localIdx].isReference)) {
                            auto ptrRef = std::make_unique<HIRLocalRef>();
                            ptrRef->type = TypeKind::Int64;
                            ptrRef->richType = ref->richType;
                            ptrRef->localIndex = localIdx;
                            return ptrRef;
                        }
                        auto addr = std::make_unique<HIRAddrOfLocalExpr>();
                        addr->type = TypeKind::Int64;
                        addr->richType = ref->richType;
                        addr->localIndex = localIdx;
                        return addr;
                    }
                    if ((ref->richType.isReference || isNonTrivialParamSlot(localIdx))
                        && (ref->richType.base != BaseTypeKind::Struct || ref->richType.isPointer())) {
                        Type valT = ref->richType;
                        valT.isReference = false;
                        auto ptr = std::make_unique<HIRLocalRef>();
                        ptr->type = TypeKind::Int64;
                        ptr->richType.base = BaseTypeKind::UInt64;
                        ptr->localIndex = localIdx;
                        auto load = std::make_unique<HIRLoadMemExpr>();
                        load->type = valT.toTypeKind();
                        load->richType = valT;
                        load->address = std::move(ptr);
                        load->sizeBytes = static_cast<uint8_t>(valT.scalarSizeBytes());
                        load->isSigned = valT.isSigned();
                        return load;
                    }
                    auto node = std::make_unique<HIRLocalRef>();
                    node->type = ref->inferredType;
                    node->richType = ref->richType;
                    node->localIndex = localIdx;
                    return node;
                }
                if (inCoroResume_ && coroFrameOffsets_.contains(ref->name)) {
                    if (ref->richType.isArray()) {
                        return lowerLValueAddr(ref);
                    }
                    auto load = std::make_unique<HIRLoadMemExpr>();
                    load->type = ref->inferredType;
                    load->richType = ref->richType;
                    load->address = lowerLValueAddr(ref);
                    load->sizeBytes = static_cast<uint8_t>(ref->richType.scalarSizeBytes());
                    load->isSigned = ref->richType.isSigned();
                    return load;
                }
                if (ref->richType.isArray()
                    || (tu_.typeSystem != nullptr && ref->richType.canonicalType.isValid()
                        && tu_.typeSystem->kindOf(ref->richType.canonicalType) == TypeNodeKind::Array)) {
                    return lowerLValueAddr(ref);
                }
                if (ref->isLValue) {
                    // [ISO/IEC 14882:2024 §7.3.2] Reference to pointer-to-struct must load the stored pointer value.
                    if (ref->richType.isReference && ref->richType.base == BaseTypeKind::Struct && !ref->richType.isPointer()) {
                        return lowerLValueAddr(ref);
                    }
                    Type loadT = ref->richType;
                    loadT.isReference = false;
                    auto load = std::make_unique<HIRLoadMemExpr>();
                    load->type = loadT.toTypeKind();
                    load->richType = loadT;
                    load->address = lowerLValueAddr(ref);
                    load->sizeBytes = static_cast<uint8_t>(loadT.scalarSizeBytes());
                    load->isSigned = loadT.isSigned();
                    load->isVolatile = loadT.isVolatile;
                    return load;
                }
                if (!ref->hasConstValue) {
                    if (ref->resolvedFuncDecl != nullptr) {
                        auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                        gNode->type = TypeKind::Int64;
                        gNode->richType.base = BaseTypeKind::UInt64;
                        gNode->symbolName = abi_.mangleItaniumSymbol(*ref->resolvedFuncDecl);
                        return gNode;
                    }
                    if (const auto symIt = symbols_.find(ref->name); symIt != symbols_.end()) {
                        auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                        gNode->type = TypeKind::Int64;
                        gNode->richType.base = BaseTypeKind::UInt64;
                        gNode->symbolName = symIt->second;
                        return gNode;
                    }
                }
                // Constexpr or enum constant.
                auto cnode = std::make_unique<HIRIntConst>();
                cnode->type = ref->inferredType;
                cnode->richType = ref->richType;
                cnode->value = ref->constValue;
                return cnode;
            }
            if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr)) {
                if (qref->isConceptId) {
                    auto b = std::make_unique<HIRBoolConst>();
                    b->type = TypeKind::Bool;
                    b->richType = qref->richType;
                    b->value = qref->conceptValue;
                    return b;
                }
                if (qref->richType.isArray()
                    || (tu_.typeSystem != nullptr && qref->richType.canonicalType.isValid()
                        && tu_.typeSystem->kindOf(qref->richType.canonicalType) == TypeNodeKind::Array)) {
                    return lowerLValueAddr(qref);
                }
                if (qref->isLValue) {
                    auto load = std::make_unique<HIRLoadMemExpr>();
                    load->type = qref->inferredType;
                    load->richType = qref->richType;
                    load->address = lowerLValueAddr(qref);
                    load->sizeBytes = static_cast<uint8_t>(qref->richType.scalarSizeBytes());
                    load->isSigned = qref->richType.isSigned();
                    load->isVolatile = qref->richType.isVolatile;
                    return load;
                }
                if (!qref->hasConstValue) {
                    if (qref->resolvedFuncDecl != nullptr) {
                        auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                        gNode->type = TypeKind::Int64;
                        gNode->richType.base = BaseTypeKind::UInt64;
                        gNode->symbolName = abi_.mangleItaniumSymbol(*qref->resolvedFuncDecl);
                        return gNode;
                    }
                    const std::string& qKey = qref->resolvedQualifiedName.empty() ? qref->name : qref->resolvedQualifiedName;
                    if (const auto symIt = symbols_.find(qKey); symIt != symbols_.end()) {
                        // [ISO/IEC 14882:2024 §7.3.4] Function-to-pointer decay for qualified function identifiers.
                        auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                        gNode->type = TypeKind::Int64;
                        gNode->richType.base = BaseTypeKind::UInt64;
                        gNode->symbolName = symIt->second;
                        return gNode;
                    }
                }
                auto cnode = std::make_unique<HIRIntConst>();
                cnode->type = qref->inferredType;
                cnode->richType = qref->richType;
                cnode->value = qref->constValue;
                return cnode;
            }
            if (const auto* sz = dynamic_cast<const SizeofExpr*>(expr)) {
                auto node = std::make_unique<HIRIntConst>();
                node->type = TypeKind::Int64;
                node->richType = sz->richType;
                node->value = static_cast<int64_t>(sz->computedSize);
                return node;
            }
            if (const auto* nx = dynamic_cast<const NoexceptExpr*>(expr)) {
                auto node = std::make_unique<HIRBoolConst>();
                node->type = TypeKind::Bool;
                node->richType = Type::fromTypeKind(TypeKind::Bool);
                node->value = nx->evaluatedValue;
                return node;
            }
            if (const auto* al = dynamic_cast<const AlignofExpr*>(expr)) {
                auto node = std::make_unique<HIRIntConst>();
                node->type = TypeKind::Int64;
                node->richType = al->richType;
                node->value = static_cast<int64_t>(al->computedAlign);
                return node;
            }
            if (const auto* tt = dynamic_cast<const TypeTraitExpr*>(expr)) {
                auto node = std::make_unique<HIRIntConst>();
                node->type = TypeKind::Bool;
                node->richType = tt->richType;
                node->value = tt->computedValue ? 1 : 0;
                return node;
            }
            if (const auto* off = dynamic_cast<const OffsetofExpr*>(expr)) {
                auto node = std::make_unique<HIRIntConst>();
                node->type = TypeKind::Int64;
                node->richType = off->richType;
                node->value = static_cast<int64_t>(off->computedOffset);
                return node;
            }
            if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
                if (cast->kind == CastKind::BitCast && cast->expr != nullptr) {
                    // [ISO/IEC 14882:2024 §22.15.3] Lower __builtin_bit_cast via a typed stack temporary.
                    Type srcT = cast->expr->richType;
                    srcT.isReference = false;
                    srcT.isRvalueRef = false;
                    Type dstT = cast->targetType;
                    dstT.isReference = false;
                    dstT.isRvalueRef = false;
                    const uint64_t srcSz = std::max<uint64_t>(1u, sizeOfType(srcT));
                    const uint64_t dstSz = std::max<uint64_t>(1u, sizeOfType(dstT));
                    const uint64_t tmpSz = std::max(srcSz, dstSz);
                    Type tmpT = (dstSz >= srcSz) ? dstT : srcT;
                    const uint32_t tmpSlot = declareLocal("__bitcast_" + std::to_string(func_.localTypes.size()), tmpT);
                    if (func_.localSizes[tmpSlot] < tmpSz) {
                        func_.localSizes[tmpSlot] = tmpSz;
                    }
                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = dstT.toTypeKind();
                    seq->richType = dstT;
                    auto td = std::make_unique<HIRVarDeclStmt>();
                    td->localIndex = tmpSlot;
                    td->type = tmpT.toTypeKind();
                    td->richType = tmpT;
                    seq->stmts.push_back(std::move(td));

                    auto makeTmpAddr = [&]() {
                        auto a = std::make_unique<HIRAddrOfLocalExpr>();
                        a->type = TypeKind::Int64;
                        a->richType.base = BaseTypeKind::UInt64;
                        a->localIndex = tmpSlot;
                        return a;
                    };

                    if (srcT.base == BaseTypeKind::Struct && !srcT.isPointer()) {
                        emitCopyBytes(makeTmpAddr(), lowerStructAddr(cast->expr), srcSz, seq->stmts);
                    } else {
                        auto st = std::make_unique<HIRStoreMemExpr>();
                        st->type = srcT.toTypeKind();
                        st->richType = srcT;
                        st->address = makeTmpAddr();
                        st->value = lowerExpr(cast->expr);
                        st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, srcSz)));
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(st);
                        seq->stmts.push_back(std::move(es));
                    }

                    if (dstT.base == BaseTypeKind::Struct && !dstT.isPointer()) {
                        seq->type = TypeKind::Int64;
                        seq->result = makeTmpAddr();
                    } else {
                        auto ld = std::make_unique<HIRLoadMemExpr>();
                        ld->type = dstT.toTypeKind();
                        ld->richType = dstT;
                        ld->address = makeTmpAddr();
                        ld->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, dstSz)));
                        ld->isSigned = !dstT.isUnsigned();
                        seq->result = std::move(ld);
                    }
                    return seq;
                }
                // [ISO/IEC 14882:2024 §7.6.1.9] Reference cast of lvalue preserves object address.
                if (cast->richType.isReference && cast->expr != nullptr) {
                    if (auto addr = lowerLValueAddr(cast->expr)) {
                        if (cast->baseOffsetDelta != 0) {
                            addr = adjustPtrStatic(std::move(addr), cast->baseOffsetDelta, false);
                        } else {
                            addr = adjustStructPtrConversion(std::move(addr), cast->expr->richType, cast->targetType, false);
                        }
                        addr->type = TypeKind::Int64;
                        addr->richType = cast->richType;
                        return addr;
                    }
                }
                auto node = std::make_unique<HIRCastExpr>();
                node->type = cast->richType.toTypeKind();
                node->richType = cast->richType;
                if (cast->richType.isReference) {
                    node->richType.isReference = false;
                    node->richType.isRvalueRef = false;
                }
                auto inner = lowerExpr(cast->expr);
                if (inner != nullptr && inner->richType.isReference && !cast->richType.isReference
                    && (inner->richType.base != BaseTypeKind::Struct || inner->richType.isPointer())) {
                    Type valT = inner->richType;
                    valT.isReference = false;
                    inner = wrapImplicitCast(std::move(inner), valT);
                }
                if (cast->baseOffsetDelta != 0) {
                    inner = adjustPtrStatic(std::move(inner), cast->baseOffsetDelta, cast->targetType.isPointer());
                } else {
                    inner = adjustStructPtrConversion(std::move(inner), cast->expr->richType, cast->targetType, cast->targetType.isPointer());
                }
                node->value = std::move(inner);
                return node;
            }
            if (const auto* unary = dynamic_cast<const UnaryExpr*>(expr)) {
                if (unary->resolvedDecl != nullptr) {
                    auto call = std::make_unique<HIRCallExpr>();
                    call->type = unary->inferredType;
                    call->richType = unary->richType;
                    call->calleeSymbol = abi_.mangleItaniumSymbol(*unary->resolvedDecl);
                    if (unary->resolvedDecl->isMemberMethod) {
                        call->args.push_back(lowerLValueAddr(unary->operand));
                    } else if (!unary->resolvedDecl->params.empty() && unary->resolvedDecl->params[0].richType.isReference
                        && unary->operand->isLValue) {
                        call->args.push_back(lowerLValueAddr(unary->operand));
                    } else {
                        call->args.push_back(lowerExpr(unary->operand));
                    }
                    if (unary->richType.isReference
                        && (unary->richType.base != BaseTypeKind::Struct || unary->richType.isPointer())) {
                        Type valT = unary->richType;
                        valT.isReference = false;
                        auto load = std::make_unique<HIRLoadMemExpr>();
                        load->type = valT.toTypeKind();
                        load->richType = valT;
                        load->address = std::move(call);
                        load->sizeBytes = static_cast<uint8_t>(valT.scalarSizeBytes());
                        load->isSigned = valT.isSigned();
                        return load;
                    }
                    return wrapCallAggregateReturn(std::move(call), unary->richType);
                }
                if (unary->op == UnaryOp::Plus) {
                    return lowerExpr(unary->operand);
                }
                if (unary->op == UnaryOp::AddressOf) {
                    // [Itanium C++ ABI §2.3] Data-member pointer is byte offset; member-fn pointer resolves to symbol address.
                    if (unary->richType.base == BaseTypeKind::MemberPointer) {
                        if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(unary->operand)) {
                            if (qref->resolvedFuncDecl != nullptr) {
                                auto gNode = std::make_unique<HIRGlobalAddrExpr>();
                                gNode->type = TypeKind::Int64;
                                gNode->richType = unary->richType;
                                gNode->symbolName = abi_.mangleItaniumSymbol(*qref->resolvedFuncDecl);
                                return gNode;
                            }
                            std::string clsName;
                            std::string memName = qref->name;
                            std::string full = qref->resolvedQualifiedName;
                            if (full.empty()) {
                                for (size_t si = 0; si < qref->scopes.size(); ++si) {
                                    if (si > 0) {
                                        full.append("::");
                                    }
                                    full.append(qref->scopes[si]);
                                }
                                if (!full.empty()) {
                                    full.append("::");
                                }
                                full.append(qref->name);
                            }
                            const size_t sep = full.rfind("::");
                            if (sep != std::string::npos) {
                                clsName = full.substr(0, sep);
                                memName = full.substr(sep + 2);
                            }
                            if (const StructDecl* sd = findStructDecl(tu_, clsName); sd != nullptr) {
                                for (const StructField& f : sd->fields) {
                                    if (f.name == memName) {
                                        auto offConst = std::make_unique<HIRIntConst>();
                                        offConst->type = TypeKind::Int64;
                                        offConst->richType = unary->richType;
                                        offConst->value = static_cast<int64_t>(f.offsetBytes);
                                        return offConst;
                                    }
                                }
                            }
                        }
                    }
                    auto addr = lowerLValueAddr(unary->operand);
                    if (addr != nullptr) {
                        Type ptrT = unary->richType;
                        ptrT.isReference = false;
                        ptrT.isRvalueRef = false;
                        addr->richType = ptrT;
                    }
                    return addr;
                }
                if (unary->op == UnaryOp::Deref) {
                    auto load = std::make_unique<HIRLoadMemExpr>();
                    load->type = unary->inferredType;
                    load->richType = unary->richType;
                    load->address = lowerExpr(unary->operand);
                    load->sizeBytes = static_cast<uint8_t>(unary->richType.scalarSizeBytes());
                    load->isSigned = unary->richType.isSigned();
                    load->isVolatile = unary->richType.isVolatile;
                    return load;
                }
                auto node = std::make_unique<HIRUnaryExpr>();
                node->type = unary->inferredType;
                node->richType = unary->richType;
                node->op = unary->op;
                node->operand = lowerExpr(unary->operand);
                if (unary->op == UnaryOp::LogicalNot && node->operand != nullptr && node->operand->richType.isFloatingPoint()) {
                    node->operand = wrapImplicitCast(std::move(node->operand), Type::fromTypeKind(TypeKind::Bool));
                }
                return node;
            }
            if (const auto* inc = dynamic_cast<const IncDecExpr*>(expr)) {
                if (inc->resolvedDecl != nullptr) {
                    auto call = std::make_unique<HIRCallExpr>();
                    call->type = inc->inferredType;
                    call->richType = inc->richType;
                    call->calleeSymbol = abi_.mangleItaniumSymbol(*inc->resolvedDecl);
                    if (inc->resolvedDecl->isMemberMethod) {
                        call->args.push_back(lowerLValueAddr(inc->operand));
                    } else if (!inc->resolvedDecl->params.empty() && inc->resolvedDecl->params[0].richType.isReference
                        && inc->operand->isLValue) {
                        call->args.push_back(lowerLValueAddr(inc->operand));
                    } else {
                        call->args.push_back(lowerExpr(inc->operand));
                    }
                    if (!inc->isPrefix) {
                        auto dummy = std::make_unique<HIRIntConst>();
                        dummy->type = TypeKind::Int32;
                        dummy->richType = Type::fromTypeKind(TypeKind::Int32);
                        dummy->value = 0;
                        call->args.push_back(std::move(dummy));
                    }
                    return wrapCallAggregateReturn(std::move(call), inc->richType);
                }
                // Lower ++x / x++ via memory load, add/sub 1 (or pointeeSize), and store.
                Type incValT = inc->richType;
                incValT.isReference = false;
                int64_t step = 1;
                if (incValT.isPointer()) {
                    Type pointee = incValT;
                    --pointee.pointerDepth;
                    step = static_cast<int64_t>(sizeOfType(pointee));
                    if (step <= 0) {
                        step = 1;
                    }
                }
                auto makeStepConst = [&]() -> std::unique_ptr<HIRExpr> {
                    if (incValT.isFloatingPoint()) {
                        auto fone = std::make_unique<HIRFloatConst>();
                        fone->type = incValT.toTypeKind();
                        fone->richType = incValT;
                        fone->value = 1.0;
                        fone->isFloat32 = (incValT.base == BaseTypeKind::Float32);
                        return fone;
                    }
                    auto one = std::make_unique<HIRIntConst>();
                    one->type = incValT.toTypeKind();
                    one->richType = incValT;
                    one->value = step;
                    return one;
                };
                const auto* ref = dynamic_cast<const DeclRefExpr*>(inc->operand);
                uint32_t localIdx = 0;
                if (ref != nullptr && findLocal(ref->name, localIdx) && !ref->richType.isReference) {
                    if (inc->isPrefix) {
                        auto loadOld = std::make_unique<HIRLocalRef>();
                        loadOld->type = incValT.toTypeKind();
                        loadOld->richType = incValT;
                        loadOld->localIndex = localIdx;

                        auto calc = std::make_unique<HIRBinaryExpr>();
                        calc->type = incValT.toTypeKind();
                        calc->richType = incValT;
                        calc->op = inc->isIncrement ? BinaryOp::Add : BinaryOp::Sub;
                        calc->lhs = std::move(loadOld);
                        calc->rhs = makeStepConst();

                        auto assign = std::make_unique<HIRAssignExpr>();
                        assign->type = incValT.toTypeKind();
                        assign->richType = incValT;
                        assign->localIndex = localIdx;
                        assign->value = std::move(calc);
                        return assign;
                    }
                    // [ISO/IEC 14882:2024 §7.6.1.6] Postfix increment/decrement yields the previous value.
                    const uint32_t oldSlot = declareLocal(
                        "__post_old_" + std::to_string(func_.localTypes.size()),
                        incValT);
                    auto oldDecl = std::make_unique<HIRVarDeclStmt>();
                    oldDecl->localIndex = oldSlot;
                    oldDecl->type = incValT.toTypeKind();
                    oldDecl->richType = incValT;
                    auto initRef = std::make_unique<HIRLocalRef>();
                    initRef->type = incValT.toTypeKind();
                    initRef->richType = incValT;
                    initRef->localIndex = localIdx;
                    oldDecl->initializer = std::move(initRef);

                    auto oldRead = std::make_unique<HIRLocalRef>();
                    oldRead->type = incValT.toTypeKind();
                    oldRead->richType = incValT;
                    oldRead->localIndex = oldSlot;
                    auto calc = std::make_unique<HIRBinaryExpr>();
                    calc->type = incValT.toTypeKind();
                    calc->richType = incValT;
                    calc->op = inc->isIncrement ? BinaryOp::Add : BinaryOp::Sub;
                    calc->lhs = std::move(oldRead);
                    calc->rhs = makeStepConst();
                    auto assign = std::make_unique<HIRAssignExpr>();
                    assign->type = incValT.toTypeKind();
                    assign->richType = incValT;
                    assign->localIndex = localIdx;
                    assign->value = std::move(calc);
                    auto assignStmt = std::make_unique<HIRExprStmt>();
                    assignStmt->expr = std::move(assign);

                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = incValT.toTypeKind();
                    seq->richType = incValT;
                    seq->stmts.push_back(std::move(oldDecl));
                    seq->stmts.push_back(std::move(assignStmt));
                    auto resRef = std::make_unique<HIRLocalRef>();
                    resRef->type = incValT.toTypeKind();
                    resRef->richType = incValT;
                    resRef->localIndex = oldSlot;
                    seq->result = std::move(resRef);
                    return seq;
                }

                Type u64T { };
                u64T.base = BaseTypeKind::UInt64;
                const uint32_t addrSlot = declareLocal(
                    "__inc_addr_" + std::to_string(func_.localTypes.size()),
                    u64T);
                auto addrDecl = std::make_unique<HIRVarDeclStmt>();
                addrDecl->localIndex = addrSlot;
                addrDecl->type = TypeKind::Int64;
                addrDecl->richType = u64T;
                addrDecl->initializer = lowerLValueAddr(inc->operand);

                auto addrForLoad = std::make_unique<HIRLocalRef>();
                addrForLoad->type = TypeKind::Int64;
                addrForLoad->richType = u64T;
                addrForLoad->localIndex = addrSlot;
                auto cur = std::make_unique<HIRLoadMemExpr>();
                cur->type = incValT.toTypeKind();
                cur->richType = incValT;
                cur->address = std::move(addrForLoad);
                cur->sizeBytes = static_cast<uint8_t>(incValT.scalarSizeBytes());
                cur->isSigned = incValT.isSigned();
                cur->isVolatile = inc->operand->richType.isVolatile;

                const uint32_t oldSlot = declareLocal(
                    "__inc_old_" + std::to_string(func_.localTypes.size()),
                    incValT);
                auto oldDecl = std::make_unique<HIRVarDeclStmt>();
                oldDecl->localIndex = oldSlot;
                oldDecl->type = incValT.toTypeKind();
                oldDecl->richType = incValT;
                oldDecl->initializer = std::move(cur);

                auto oldRead = std::make_unique<HIRLocalRef>();
                oldRead->type = incValT.toTypeKind();
                oldRead->richType = incValT;
                oldRead->localIndex = oldSlot;
                auto calc = std::make_unique<HIRBinaryExpr>();
                calc->type = incValT.toTypeKind();
                calc->richType = incValT;
                calc->op = inc->isIncrement ? BinaryOp::Add : BinaryOp::Sub;
                calc->lhs = std::move(oldRead);
                calc->rhs = makeStepConst();

                auto addrForStore = std::make_unique<HIRLocalRef>();
                addrForStore->type = TypeKind::Int64;
                addrForStore->richType = u64T;
                addrForStore->localIndex = addrSlot;
                auto store = std::make_unique<HIRStoreMemExpr>();
                store->type = incValT.toTypeKind();
                store->richType = incValT;
                store->address = std::move(addrForStore);
                store->value = std::move(calc);
                store->sizeBytes = static_cast<uint8_t>(incValT.scalarSizeBytes());
                store->isVolatile = inc->operand->richType.isVolatile;

                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = incValT.toTypeKind();
                seq->richType = incValT;
                seq->stmts.push_back(std::move(addrDecl));
                seq->stmts.push_back(std::move(oldDecl));
                if (inc->isPrefix) {
                    seq->result = std::move(store);
                } else {
                    auto storeStmt = std::make_unique<HIRExprStmt>();
                    storeStmt->expr = std::move(store);
                    seq->stmts.push_back(std::move(storeStmt));
                    auto resRef = std::make_unique<HIRLocalRef>();
                    resRef->type = incValT.toTypeKind();
                    resRef->richType = incValT;
                    resRef->localIndex = oldSlot;
                    seq->result = std::move(resRef);
                }
                return seq;
            }
            if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
                if (mem->hasConstValue) {
                    auto c = std::make_unique<HIRIntConst>();
                    c->type = mem->inferredType;
                    c->richType = mem->richType;
                    c->value = mem->constValue;
                    return c;
                }
                if (mem->isBitfield) {
                    Type u64T { };
                    u64T.base = BaseTypeKind::UInt64;
                    auto load = std::make_unique<HIRLoadMemExpr>();
                    load->type = mem->inferredType;
                    load->richType = u64T;
                    load->address = lowerLValueAddr(mem);
                    load->sizeBytes = static_cast<uint8_t>(mem->bitStorageSizeBytes > 0 ? mem->bitStorageSizeBytes : 4u);
                    load->isSigned = false;
                    load->isVolatile = mem->richType.isVolatile;
                    return emitExtractBitfield(std::move(load), mem->bitOffset, mem->bitWidth, mem->richType);
                }
                // [ISO/IEC 14882:2024 §7.3.3] Array member decays to pointer to first element.
                if (mem->richType.isArray()) {
                    auto addr = lowerLValueAddr(mem);
                    if (addr != nullptr) {
                        addr->type = TypeKind::Int64;
                        addr->richType = mem->richType;
                        addr->richType.isReference = false;
                        addr->richType.isRvalueRef = false;
                        addr->richType.arrayLength = 0;
                        addr->richType.pointerDepth += 1;
                        addr->richType.canonicalType = QualType { };
                    }
                    return addr;
                }
                auto load = std::make_unique<HIRLoadMemExpr>();
                load->type = mem->inferredType;
                load->richType = mem->richType;
                load->address = lowerLValueAddr(mem);
                load->sizeBytes = static_cast<uint8_t>(mem->richType.scalarSizeBytes());
                load->isSigned = mem->richType.isSigned();
                load->isVolatile = mem->richType.isVolatile;
                return load;
            }
            if (const auto* sub = dynamic_cast<const SubscriptExpr*>(expr)) {
                if (sub->resolvedDecl != nullptr || !sub->resolvedOperatorSymbol.empty()) {
                    auto call = std::make_unique<HIRCallExpr>();
                    call->type = sub->inferredType;
                    call->richType = sub->richType;
                    if (sub->resolvedDecl != nullptr) {
                        call->calleeSymbol = abi_.mangleItaniumSymbol(*sub->resolvedDecl);
                    } else {
                        const auto symIt = symbols_.find(sub->resolvedOperatorSymbol);
                        call->calleeSymbol = (symIt != symbols_.end()) ? symIt->second : sub->resolvedOperatorSymbol;
                    }
                    call->args.push_back(lowerLValueAddr(sub->base));
                    call->callArgABIs.push_back(SysVParamABI { });
                    if (!sub->indices.empty()) {
                        for (size_t i = 0; i < sub->indices.size(); ++i) {
                            appendCallArgWithABI(*call, sub->indices[i], sub->resolvedDecl, i);
                        }
                    } else if (sub->index != nullptr) {
                        appendCallArgWithABI(*call, sub->index, sub->resolvedDecl, 0u);
                    }
                    if (sub->richType.isReference
                        && (sub->richType.base != BaseTypeKind::Struct || sub->richType.isPointer())) {
                        Type valT = sub->richType;
                        valT.isReference = false;
                        auto load = std::make_unique<HIRLoadMemExpr>();
                        load->type = valT.toTypeKind();
                        load->richType = valT;
                        load->address = std::move(call);
                        load->sizeBytes = static_cast<uint8_t>(valT.scalarSizeBytes());
                        load->isSigned = valT.isSigned();
                        return load;
                    }
                    return wrapCallAggregateReturn(std::move(call), sub->richType);
                }
                // [ISO/IEC 14882:2024 §7.3.3] Sub-array subscript decays to pointer to first element.
                if (sub->richType.isArray()) {
                    auto addr = lowerLValueAddr(sub);
                    if (addr != nullptr) {
                        addr->type = TypeKind::Int64;
                        addr->richType = sub->richType;
                        addr->richType.isReference = false;
                        addr->richType.isRvalueRef = false;
                        addr->richType.arrayLength = 0;
                        addr->richType.pointerDepth += 1;
                        addr->richType.canonicalType = QualType { };
                    }
                    return addr;
                }
                auto load = std::make_unique<HIRLoadMemExpr>();
                load->type = sub->inferredType;
                load->richType = sub->richType;
                load->address = lowerLValueAddr(sub);
                load->sizeBytes = static_cast<uint8_t>(sub->richType.scalarSizeBytes());
                load->isSigned = sub->richType.isSigned();
                load->isVolatile = sub->richType.isVolatile;
                return load;
            }
            if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
                auto node = std::make_unique<HIRTernaryExpr>();
                node->type = tern->inferredType;
                node->richType = tern->richType;
                node->condition = wrapImplicitCast(lowerExpr(tern->condition), Type::fromTypeKind(TypeKind::Bool));
                // [ISO/IEC 14882:2024 §7.6.16] Struct-valued conditional expressions yield the selected object address.
                const bool isStructVal = tern->richType.base == BaseTypeKind::Struct
                    && !tern->richType.isPointer() && !tern->richType.isArray();
                if (isStructVal) {
                    node->type = TypeKind::Int64;
                    node->thenExpr = adjustStructPtrConversion(
                        lowerStructAddr(tern->thenExpr), tern->thenExpr->richType, tern->richType, false);
                    node->elseExpr = adjustStructPtrConversion(
                        lowerStructAddr(tern->elseExpr), tern->elseExpr->richType, tern->richType, false);
                } else {
                    node->thenExpr = wrapImplicitCast(lowerExpr(tern->thenExpr), tern->richType);
                    node->elseExpr = wrapImplicitCast(lowerExpr(tern->elseExpr), tern->richType);
                }
                return node;
            }
            if (const auto* binary = dynamic_cast<const BinaryExpr*>(expr)) {
                if ((binary->op == BinaryOp::DotStar || binary->op == BinaryOp::ArrowStar)
                    && binary->resolvedDecl == nullptr) {
                    auto addr = lowerLValueAddr(binary);
                    if ((binary->richType.base == BaseTypeKind::Struct && !binary->richType.isPointer()
                            && !binary->richType.isReference)
                        || binary->richType.isArray()) {
                        return addr;
                    }
                    auto load = std::make_unique<HIRLoadMemExpr>();
                    load->type = binary->inferredType;
                    load->richType = binary->richType;
                    load->address = std::move(addr);
                    load->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, binary->richType.scalarSizeBytes()));
                    load->isSigned = binary->richType.isSigned();
                    load->isVolatile = binary->richType.isVolatile;
                    return load;
                }
                if (binary->resolvedDecl != nullptr) {
                    const FunctionDecl* opDecl = binary->resolvedDecl;
                    const Expr* effLhs = binary->isRewrittenReversed ? binary->rhs : binary->lhs;
                    const Expr* effRhs = binary->isRewrittenReversed ? binary->lhs : binary->rhs;
                    const bool isAssignSeq = !binary->isRewrittenReversed
                        && (binary->op == BinaryOp::Assign || binary->op >= BinaryOp::CompoundAdd);
                    auto call = std::make_unique<HIRCallExpr>();
                    call->type = opDecl->returnRichType.toTypeKind();
                    call->richType = opDecl->returnRichType;
                    call->calleeSymbol = abi_.mangleItaniumSymbol(*opDecl);
                    auto lowerArgWithAbi = [&](const Expr* argExpr, size_t pIdx, SysVParamABI& outAbi) -> std::unique_ptr<HIRExpr> {
                        if (pIdx < opDecl->params.size()) {
                            const Type& pT = opDecl->params[pIdx].richType;
                            SysVParamABI argABI = abi_.classifySysVType(pT, &tu_);
                            if (argABI.isAggregate && argABI.isNonTrivialForCalls) {
                                argABI = SysVParamABI { };
                            }
                            outAbi = argABI;
                            return lowerArgForParam(argExpr, pT);
                        }
                        outAbi = abi_.classifySysVType(argExpr->richType, &tu_);
                        return lowerExpr(argExpr);
                    };
                    auto lowerArg = [&](const Expr* argExpr, size_t pIdx) -> std::unique_ptr<HIRExpr> {
                        SysVParamABI argABI { };
                        auto lowered = lowerArgWithAbi(argExpr, pIdx, argABI);
                        call->callArgABIs.push_back(argABI);
                        return lowered;
                    };
                    if (isAssignSeq) {
                        // [ISO/IEC 14882:2024 §12.2.2.3/2] Evaluate RHS before LHS for overloaded assignment operators.
                        SysVParamABI rhsAbi { };
                        auto rhsArg = lowerArgWithAbi(effRhs, opDecl->isMemberMethod ? 0 : 1, rhsAbi);
                        Type rhsSlotT = rhsArg->richType;
                        if (rhsArg->type == TypeKind::Int64
                            && (rhsArg->richType.isReference || rhsArg->richType.base == BaseTypeKind::Struct)) {
                            rhsSlotT = Type { };
                            rhsSlotT.base = BaseTypeKind::UInt64;
                        } else {
                            rhsSlotT.isReference = false;
                            rhsSlotT.isRvalueRef = false;
                        }
                        const uint32_t rhsSlot = declareLocal(
                            "__op_rhs_" + std::to_string(func_.localTypes.size()),
                            rhsSlotT);
                        auto seq = std::make_unique<HIRSeqExpr>();
                        seq->type = call->type;
                        seq->richType = call->richType;
                        auto saveRhs = std::make_unique<HIRVarDeclStmt>();
                        saveRhs->type = rhsArg->type;
                        saveRhs->richType = rhsSlotT;
                        saveRhs->localIndex = rhsSlot;
                        saveRhs->initializer = std::move(rhsArg);
                        seq->stmts.push_back(std::move(saveRhs));

                        SysVParamABI lhsAbi { };
                        std::unique_ptr<HIRExpr> lhsArg;
                        if (opDecl->isMemberMethod) {
                            const bool lhsAddrReady = effLhs->richType.isReference
                                && dynamic_cast<const SubscriptExpr*>(effLhs) == nullptr;
                            if (lhsAddrReady) {
                                lhsArg = lowerExpr(effLhs);
                            } else if (effLhs->isLValue) {
                                lhsArg = lowerLValueAddr(effLhs);
                            } else {
                                Type refPlaceholder;
                                refPlaceholder.base = BaseTypeKind::Void;
                                refPlaceholder.isReference = true;
                                lhsArg = lowerArgForParam(effLhs, refPlaceholder);
                            }
                        } else {
                            lhsArg = lowerArgWithAbi(effLhs, 0, lhsAbi);
                        }
                        call->args.push_back(std::move(lhsArg));
                        call->callArgABIs.push_back(lhsAbi);
                        auto rhsRef = std::make_unique<HIRLocalRef>();
                        rhsRef->type = rhsSlotT.toTypeKind();
                        rhsRef->richType = rhsSlotT;
                        rhsRef->localIndex = rhsSlot;
                        call->args.push_back(std::move(rhsRef));
                        call->callArgABIs.push_back(rhsAbi);
                        seq->result = wrapCallAggregateReturn(std::move(call), opDecl->returnRichType);
                        return seq;
                    }
                    if (opDecl->isMemberMethod) {
                        const bool lhsAddrReady = effLhs->richType.isReference
                            && dynamic_cast<const SubscriptExpr*>(effLhs) == nullptr;
                        if (lhsAddrReady) {
                            call->args.push_back(lowerExpr(effLhs));
                        } else if (effLhs->isLValue) {
                            call->args.push_back(lowerLValueAddr(effLhs));
                        } else {
                            Type refPlaceholder;
                            refPlaceholder.base = BaseTypeKind::Void;
                            refPlaceholder.isReference = true;
                            call->args.push_back(lowerArgForParam(effLhs, refPlaceholder));
                        }
                        call->callArgABIs.push_back(SysVParamABI { });
                        call->args.push_back(lowerArg(effRhs, 0));
                    } else {
                        call->args.push_back(lowerArg(effLhs, 0));
                        call->args.push_back(lowerArg(effRhs, 1));
                    }

                    std::unique_ptr<HIRExpr> resExpr = wrapCallAggregateReturn(std::move(call), opDecl->returnRichType);
                    if (binary->usesSynthesizedCompare) {
                        if (binary->synthesizedRelDecl != nullptr) {
                            const Type ordT = opDecl->returnRichType;
                            if (abi_.classifySysVType(ordT, &tu_).isAggregate) {
                                auto zero = std::make_unique<HIRIntConst>();
                                zero->type = TypeKind::Int32;
                                zero->richType = Type::fromTypeKind(TypeKind::Int32);
                                zero->value = 0;

                                auto relCall = std::make_unique<HIRCallExpr>();
                                relCall->type = TypeKind::Bool;
                                relCall->richType = Type::fromTypeKind(TypeKind::Bool);
                                relCall->calleeSymbol = abi_.mangleItaniumSymbol(*binary->synthesizedRelDecl);
                                relCall->args.push_back(std::move(resExpr));
                                relCall->args.push_back(std::move(zero));
                                resExpr = std::move(relCall);
                            } else {
                                const uint32_t tmpOrd = declareLocal(
                                    "__ord_tmp_" + std::to_string(func_.localTypes.size()),
                                    ordT);
                                auto decl = std::make_unique<HIRVarDeclStmt>();
                                decl->localIndex = tmpOrd;
                                decl->type = ordT.toTypeKind();
                                decl->richType = ordT;
                                decl->initializer = std::move(resExpr);

                                auto seq = std::make_unique<HIRSeqExpr>();
                                seq->type = TypeKind::Bool;
                                seq->richType = Type::fromTypeKind(TypeKind::Bool);
                                seq->stmts.push_back(std::move(decl));

                                auto addr = std::make_unique<HIRAddrOfLocalExpr>();
                                addr->type = TypeKind::Int64;
                                addr->richType.base = BaseTypeKind::UInt64;
                                addr->localIndex = tmpOrd;

                                auto zero = std::make_unique<HIRIntConst>();
                                zero->type = TypeKind::Int32;
                                zero->richType = Type::fromTypeKind(TypeKind::Int32);
                                zero->value = 0;

                                auto relCall = std::make_unique<HIRCallExpr>();
                                relCall->type = TypeKind::Bool;
                                relCall->richType = Type::fromTypeKind(TypeKind::Bool);
                                relCall->calleeSymbol = abi_.mangleItaniumSymbol(*binary->synthesizedRelDecl);
                                relCall->args.push_back(std::move(addr));
                                relCall->args.push_back(std::move(zero));
                                seq->result = std::move(relCall);
                                resExpr = std::move(seq);
                            }
                        } else {
                            auto zero = std::make_unique<HIRIntConst>();
                            zero->type = TypeKind::Int32;
                            zero->richType = Type::fromTypeKind(TypeKind::Int32);
                            zero->value = 0;
                            auto cmpNode = std::make_unique<HIRBinaryExpr>();
                            cmpNode->type = TypeKind::Bool;
                            cmpNode->richType = Type::fromTypeKind(TypeKind::Bool);
                            cmpNode->op = binary->synthesizedCompareOp;
                            cmpNode->lhs = std::move(resExpr);
                            cmpNode->rhs = std::move(zero);
                            resExpr = std::move(cmpNode);
                        }
                    }
                    if (binary->isRewrittenNegated) {
                        auto notNode = std::make_unique<HIRUnaryExpr>();
                        notNode->type = TypeKind::Bool;
                        notNode->richType = Type::fromTypeKind(TypeKind::Bool);
                        notNode->op = UnaryOp::LogicalNot;
                        notNode->operand = std::move(resExpr);
                        resExpr = std::move(notNode);
                    }
                    return resExpr;
                }
                if (binary->op == BinaryOp::LogicalAnd || binary->op == BinaryOp::LogicalOr) {
                    auto node = std::make_unique<HIRLogicalExpr>();
                    node->type = TypeKind::Bool;
                    node->richType = binary->richType;
                    node->isOr = (binary->op == BinaryOp::LogicalOr);
                    node->lhs = wrapImplicitCast(lowerExpr(binary->lhs), Type::fromTypeKind(TypeKind::Bool));
                    node->rhs = wrapImplicitCast(lowerExpr(binary->rhs), Type::fromTypeKind(TypeKind::Bool));
                    return node;
                }
                if (binary->op == BinaryOp::Assign || binary->op >= BinaryOp::CompoundAdd) {
                    auto buildAssignRhs = [&](std::unique_ptr<HIRExpr> curLhs,
                                              std::unique_ptr<HIRExpr> rhsVal) -> std::unique_ptr<HIRExpr> {
                        Type lhsValT = binary->lhs->richType;
                        lhsValT.isReference = false;
                        if (binary->op == BinaryOp::Assign) {
                            return wrapImplicitCast(std::move(rhsVal), lhsValT);
                        }
                        BinaryOp arith = BinaryOp::Add;
                        switch (binary->op) {
                        case BinaryOp::CompoundAdd:
                            arith = BinaryOp::Add;
                            break;
                        case BinaryOp::CompoundSub:
                            arith = BinaryOp::Sub;
                            break;
                        case BinaryOp::CompoundMul:
                            arith = BinaryOp::Mul;
                            break;
                        case BinaryOp::CompoundDiv:
                            arith = BinaryOp::Div;
                            break;
                        case BinaryOp::CompoundMod:
                            arith = BinaryOp::Mod;
                            break;
                        case BinaryOp::CompoundBitAnd:
                            arith = BinaryOp::BitAnd;
                            break;
                        case BinaryOp::CompoundBitOr:
                            arith = BinaryOp::BitOr;
                            break;
                        case BinaryOp::CompoundBitXor:
                            arith = BinaryOp::BitXor;
                            break;
                        case BinaryOp::CompoundShl:
                            arith = BinaryOp::Shl;
                            break;
                        case BinaryOp::CompoundShr:
                            arith = BinaryOp::Shr;
                            break;
                        default:
                            break;
                        }
                        Type opCommonT = lhsValT;
                        if ((binary->op == BinaryOp::CompoundAdd || binary->op == BinaryOp::CompoundSub)
                            && lhsValT.isPointer()) {
                            // [ISO/IEC 14882:2024 §7.6.19] Pointer arithmetic scaling on compound assignment.
                            Type pointee = lhsValT;
                            --pointee.pointerDepth;
                            const uint64_t elemSz = sizeOfType(pointee);
                            auto scaledRhs = wrapImplicitCast(std::move(rhsVal), Type::fromTypeKind(TypeKind::Int64));
                            if (elemSz > 1) {
                                auto szConst = std::make_unique<HIRIntConst>();
                                szConst->type = TypeKind::Int64;
                                szConst->richType.base = BaseTypeKind::Int64;
                                szConst->value = static_cast<int64_t>(elemSz);
                                auto mul = std::make_unique<HIRBinaryExpr>();
                                mul->type = TypeKind::Int64;
                                mul->richType.base = BaseTypeKind::Int64;
                                mul->op = BinaryOp::Mul;
                                mul->lhs = std::move(scaledRhs);
                                mul->rhs = std::move(szConst);
                                scaledRhs = std::move(mul);
                            }
                            auto comb = std::make_unique<HIRBinaryExpr>();
                            comb->type = lhsValT.toTypeKind();
                            comb->richType = lhsValT;
                            comb->op = arith;
                            comb->lhs = std::move(curLhs);
                            comb->rhs = std::move(scaledRhs);
                            return comb;
                        }
                        if (lhsValT.isFloatingPoint() || binary->rhs->richType.isFloatingPoint()) {
                            const bool isWide = (lhsValT.base == BaseTypeKind::Float64 || lhsValT.base == BaseTypeKind::LongDouble
                                || binary->rhs->richType.base == BaseTypeKind::Float64 || binary->rhs->richType.base == BaseTypeKind::LongDouble);
                            opCommonT = isWide
                                ? Type::fromTypeKind(TypeKind::Float64)
                                : Type::fromTypeKind(TypeKind::Float32);
                        }
                        auto comb = std::make_unique<HIRBinaryExpr>();
                        comb->type = opCommonT.toTypeKind();
                        comb->richType = opCommonT;
                        comb->op = arith;
                        comb->lhs = wrapImplicitCast(std::move(curLhs), opCommonT);
                        comb->rhs = wrapImplicitCast(std::move(rhsVal), opCommonT);
                        return wrapImplicitCast(std::move(comb), lhsValT);
                    };
                    auto makeRhs = [&](std::unique_ptr<HIRExpr> curLhs) -> std::unique_ptr<HIRExpr> {
                        // [ISO/IEC 14882:2024 §7.3.3] Array-to-pointer conversion on assignment rhs.
                        auto rhsVal = (binary->op == BinaryOp::Assign && binary->rhs->richType.isArray())
                            ? lowerLValueAddr(binary->rhs)
                            : lowerExpr(binary->rhs);
                        return buildAssignRhs(std::move(curLhs), std::move(rhsVal));
                    };

                    Type lvalT = binary->lhs->richType;
                    lvalT.isReference = false;
                    // [ISO/IEC 14882:2024 §11.4.6] Copy-assign local and memory struct values bytewise instead of storing a temporary address.
                    if (binary->op == BinaryOp::Assign && lvalT.base == BaseTypeKind::Struct
                        && !lvalT.isPointer() && !lvalT.isArray()) {
                        const uint64_t sz = sizeOfType(lvalT);
                        Type ptrT { };
                        ptrT.base = BaseTypeKind::UInt64;
                        auto seq = std::make_unique<HIRSeqExpr>();
                        seq->type = TypeKind::Int64;
                        seq->richType = ptrT;

                        const bool isEmptyInit = (dynamic_cast<const InitListExpr*>(binary->rhs) != nullptr
                            && static_cast<const InitListExpr*>(binary->rhs)->elements.empty());
                        const auto* rhsCall = dynamic_cast<const CallExpr*>(binary->rhs);
                        const bool isDirectCtor = (rhsCall != nullptr && rhsCall->args.empty()
                            && !rhsCall->isLValue && !rhsCall->richType.isReference
                            && rhsCall->resolvedDecl != nullptr && rhsCall->resolvedDecl->isConstructor);

                        uint32_t srcSlot = 0;
                        bool hasSavedSrc = false;
                        if (!isEmptyInit && !isDirectCtor) {
                            // [ISO/IEC 14882:2024 §7.6.19] Sequence right operand before left operand.
                            srcSlot = declareLocal(
                                "__struct_assign_src_" + std::to_string(func_.localTypes.size()),
                                ptrT);
                            auto saveSrc = std::make_unique<HIRVarDeclStmt>();
                            saveSrc->type = TypeKind::Int64;
                            saveSrc->richType = ptrT;
                            saveSrc->localIndex = srcSlot;
                            saveSrc->initializer = lowerStructAddr(binary->rhs);
                            seq->stmts.push_back(std::move(saveSrc));
                            hasSavedSrc = true;
                        }

                        const uint32_t dstSlot = declareLocal(
                            "__struct_assign_dst_" + std::to_string(func_.localTypes.size()),
                            ptrT);
                        auto saveDst = std::make_unique<HIRVarDeclStmt>();
                        saveDst->type = TypeKind::Int64;
                        saveDst->richType = ptrT;
                        saveDst->localIndex = dstSlot;
                        saveDst->initializer = lowerLValueAddr(binary->lhs);
                        seq->stmts.push_back(std::move(saveDst));
                        auto makeDstRef = [&]() -> std::unique_ptr<HIRLocalRef> {
                            auto ref = std::make_unique<HIRLocalRef>();
                            ref->type = TypeKind::Int64;
                            ref->richType = ptrT;
                            ref->localIndex = dstSlot;
                            return ref;
                        };
                        if (isEmptyInit) {
                            // [ISO/IEC 14882:2024 §9.4.2] Value-initialize target struct storage in place to avoid large stack temporaries.
                            emitZeroBytes(makeDstRef(), sz, seq->stmts);
                            if (const StructDecl* sd = findStructDecl(tu_, lvalT.structName); sd != nullptr) {
                                emitStructDefaultMemberInits(sd, dstSlot, 0u, { }, true, seq->stmts, true);
                            }
                        } else if (isDirectCtor) {
                            directStructDest_ = makeDstRef();
                            directStructConsumed_ = false;
                            auto rhsExpr = lowerExpr(rhsCall);
                            directStructDest_.reset();
                            if (directStructConsumed_) {
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(rhsExpr);
                                seq->stmts.push_back(std::move(es));
                            } else {
                                emitCopyBytes(makeDstRef(), std::move(rhsExpr), sz, seq->stmts);
                            }
                        } else if (hasSavedSrc) {
                            auto srcRef = std::make_unique<HIRLocalRef>();
                            srcRef->type = TypeKind::Int64;
                            srcRef->richType = ptrT;
                            srcRef->localIndex = srcSlot;
                            emitCopyBytes(makeDstRef(), std::move(srcRef), sz, seq->stmts);
                        }
                        seq->result = makeDstRef();
                        return seq;
                    }
                    if (const auto* lhsRef = dynamic_cast<const DeclRefExpr*>(binary->lhs)) {
                        uint32_t localIdx = 0;
                        if (findLocal(lhsRef->name, localIdx) && !lhsRef->richType.isReference) {
                            auto cur = std::make_unique<HIRLocalRef>();
                            cur->type = binary->inferredType;
                            cur->richType = binary->richType;
                            cur->localIndex = localIdx;
                            auto node = std::make_unique<HIRAssignExpr>();
                            node->type = binary->inferredType;
                            node->richType = binary->richType;
                            node->localIndex = localIdx;
                            node->value = makeRhs(std::move(cur));
                            return node;
                        }
                    }
                    if (const auto* lhsMem = dynamic_cast<const MemberExpr*>(binary->lhs);
                        lhsMem != nullptr && lhsMem->isBitfield) {
                        // [ISO/IEC 14882:2024 §7.6.19] Sequence right operand before left operand and evaluate left operand once.
                        Type ptrT { };
                        ptrT.base = BaseTypeKind::UInt64;
                        auto rhsInit = lowerExpr(binary->rhs);
                        Type rhsT = rhsInit->richType;
                        rhsT.isReference = false;
                        const uint32_t rhsSlot = declareLocal(
                            "__bf_rhs_" + std::to_string(func_.localTypes.size()),
                            rhsT);
                        const uint32_t addrSlot = declareLocal(
                            "__bf_addr_" + std::to_string(func_.localTypes.size()),
                            ptrT);
                        auto seq = std::make_unique<HIRSeqExpr>();
                        seq->type = lhsMem->inferredType;
                        seq->richType = lhsMem->richType;
                        auto saveRhs = std::make_unique<HIRVarDeclStmt>();
                        saveRhs->type = rhsInit->type;
                        saveRhs->richType = rhsT;
                        saveRhs->localIndex = rhsSlot;
                        saveRhs->initializer = std::move(rhsInit);
                        seq->stmts.push_back(std::move(saveRhs));
                        auto saveAddr = std::make_unique<HIRVarDeclStmt>();
                        saveAddr->type = TypeKind::Int64;
                        saveAddr->richType = ptrT;
                        saveAddr->localIndex = addrSlot;
                        saveAddr->initializer = lowerLValueAddr(lhsMem);
                        seq->stmts.push_back(std::move(saveAddr));
                        auto makeAddrRef = [&]() -> std::unique_ptr<HIRLocalRef> {
                            auto r = std::make_unique<HIRLocalRef>();
                            r->type = TypeKind::Int64;
                            r->richType = ptrT;
                            r->localIndex = addrSlot;
                            return r;
                        };
                        auto rhsRef = std::make_unique<HIRLocalRef>();
                        rhsRef->type = rhsT.toTypeKind();
                        rhsRef->richType = rhsT;
                        rhsRef->localIndex = rhsSlot;
                        if (binary->op == BinaryOp::Assign) {
                            seq->result = emitStoreBitfield(
                                makeAddrRef(),
                                lhsMem->bitStorageSizeBytes,
                                lhsMem->bitOffset,
                                lhsMem->bitWidth,
                                lhsMem->richType,
                                std::move(rhsRef));
                            return seq;
                        }
                        auto rawLoad = std::make_unique<HIRLoadMemExpr>();
                        rawLoad->type = (lhsMem->bitStorageSizeBytes == 8u) ? TypeKind::Int64 : TypeKind::Int32;
                        rawLoad->richType.base = (lhsMem->bitStorageSizeBytes == 8u) ? BaseTypeKind::UInt64 : BaseTypeKind::UInt32;
                        rawLoad->address = makeAddrRef();
                        rawLoad->sizeBytes = lhsMem->bitStorageSizeBytes;
                        rawLoad->isSigned = false;
                        auto curBf = emitExtractBitfield(
                            std::move(rawLoad), lhsMem->bitOffset, lhsMem->bitWidth, lhsMem->richType);
                        seq->result = emitStoreBitfield(
                            makeAddrRef(),
                            lhsMem->bitStorageSizeBytes,
                            lhsMem->bitOffset,
                            lhsMem->bitWidth,
                            lhsMem->richType,
                            buildAssignRhs(std::move(curBf), std::move(rhsRef)));
                        return seq;
                    }
                    // [ISO/IEC 14882:2024 §7.6.19] Sequence right operand before left operand and evaluate left operand once.
                    Type ptrT { };
                    ptrT.base = BaseTypeKind::UInt64;
                    auto rhsInit = (binary->op == BinaryOp::Assign && binary->rhs->richType.isArray())
                        ? lowerLValueAddr(binary->rhs)
                        : lowerExpr(binary->rhs);
                    if (binary->op == BinaryOp::Assign) {
                        rhsInit = wrapImplicitCast(std::move(rhsInit), lvalT);
                    }
                    Type rhsSlotT = rhsInit->richType;
                    rhsSlotT.isReference = false;
                    rhsSlotT.isRvalueRef = false;
                    if (binary->op == BinaryOp::Assign && rhsInit->type == TypeKind::Int64 && lvalT.isPointer()) {
                        rhsSlotT = lvalT;
                    }
                    const uint32_t rhsSlot = declareLocal(
                        "__assign_rhs_" + std::to_string(func_.localTypes.size()),
                        rhsSlotT);
                    const uint32_t lhsSlot = declareLocal(
                        "__assign_lhs_" + std::to_string(func_.localTypes.size()),
                        ptrT);
                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = lvalT.toTypeKind();
                    seq->richType = lvalT;
                    auto saveRhs = std::make_unique<HIRVarDeclStmt>();
                    saveRhs->type = rhsInit->type;
                    saveRhs->richType = rhsSlotT;
                    saveRhs->localIndex = rhsSlot;
                    saveRhs->initializer = std::move(rhsInit);
                    seq->stmts.push_back(std::move(saveRhs));
                    auto saveLhs = std::make_unique<HIRVarDeclStmt>();
                    saveLhs->type = TypeKind::Int64;
                    saveLhs->richType = ptrT;
                    saveLhs->localIndex = lhsSlot;
                    saveLhs->initializer = lowerLValueAddr(binary->lhs);
                    seq->stmts.push_back(std::move(saveLhs));
                    auto makeLhsRef = [&]() -> std::unique_ptr<HIRLocalRef> {
                        auto r = std::make_unique<HIRLocalRef>();
                        r->type = TypeKind::Int64;
                        r->richType = ptrT;
                        r->localIndex = lhsSlot;
                        return r;
                    };
                    auto rhsRef = std::make_unique<HIRLocalRef>();
                    rhsRef->type = rhsSlotT.toTypeKind();
                    rhsRef->richType = rhsSlotT;
                    rhsRef->localIndex = rhsSlot;

                    auto store = std::make_unique<HIRStoreMemExpr>();
                    store->type = lvalT.toTypeKind();
                    store->richType = lvalT;
                    store->address = makeLhsRef();
                    if (binary->op == BinaryOp::Assign) {
                        store->value = std::move(rhsRef);
                    } else {
                        auto cur = std::make_unique<HIRLoadMemExpr>();
                        cur->type = lvalT.toTypeKind();
                        cur->richType = lvalT;
                        cur->address = makeLhsRef();
                        cur->sizeBytes = static_cast<uint8_t>(lvalT.scalarSizeBytes());
                        cur->isSigned = lvalT.isSigned();
                        cur->isVolatile = lvalT.isVolatile;
                        store->value = buildAssignRhs(std::move(cur), std::move(rhsRef));
                    }
                    store->sizeBytes = static_cast<uint8_t>(lvalT.scalarSizeBytes());
                    store->isVolatile = lvalT.isVolatile;
                    seq->result = std::move(store);
                    return seq;
                }

                // Pointer arithmetic scaling: ptr + idx -> ptr + idx * pointeeSize.
                auto lhsExpr = binary->lhs->richType.isArray() ? lowerLValueAddr(binary->lhs) : lowerExpr(binary->lhs);
                auto rhsExpr = binary->rhs->richType.isArray() ? lowerLValueAddr(binary->rhs) : lowerExpr(binary->rhs);
                if ((binary->op == BinaryOp::Add || binary->op == BinaryOp::Sub)
                    && (binary->lhs->richType.isPointer() || binary->lhs->richType.isArray())
                    && !binary->rhs->richType.isPointer() && !binary->rhs->richType.isArray()) {
                    Type pointee = binary->lhs->richType;
                    if (pointee.isArray()) {
                        pointee.arrayLength = 0;
                    } else {
                        --pointee.pointerDepth;
                    }
                    const uint64_t elemSz = sizeOfType(pointee);
                    if (elemSz > 1) {
                        auto szConst = std::make_unique<HIRIntConst>();
                        szConst->type = TypeKind::Int64;
                        szConst->richType.base = BaseTypeKind::Int64;
                        szConst->value = static_cast<int64_t>(elemSz);
                        auto mul = std::make_unique<HIRBinaryExpr>();
                        mul->type = TypeKind::Int64;
                        mul->richType.base = BaseTypeKind::Int64;
                        mul->op = BinaryOp::Mul;
                        mul->lhs = std::move(rhsExpr);
                        mul->rhs = std::move(szConst);
                        rhsExpr = std::move(mul);
                    }
                }
                if (binary->op == BinaryOp::Sub
                    && (binary->lhs->richType.isPointer() || binary->lhs->richType.isArray())
                    && (binary->rhs->richType.isPointer() || binary->rhs->richType.isArray())) {
                    Type pointee = binary->lhs->richType;
                    if (pointee.isArray()) {
                        pointee.arrayLength = 0;
                    } else {
                        --pointee.pointerDepth;
                    }
                    const uint64_t elemSz = sizeOfType(pointee);
                    if (elemSz > 1) {
                        auto subNode = std::make_unique<HIRBinaryExpr>();
                        subNode->type = TypeKind::Int64;
                        subNode->richType.base = BaseTypeKind::Int64;
                        subNode->op = BinaryOp::Sub;
                        subNode->lhs = std::move(lhsExpr);
                        subNode->rhs = std::move(rhsExpr);
                        auto szConst = std::make_unique<HIRIntConst>();
                        szConst->type = TypeKind::Int64;
                        szConst->richType.base = BaseTypeKind::Int64;
                        szConst->value = static_cast<int64_t>(elemSz);
                        auto divNode = std::make_unique<HIRBinaryExpr>();
                        divNode->type = TypeKind::Int64;
                        divNode->richType.base = BaseTypeKind::Int64;
                        divNode->op = BinaryOp::Div;
                        divNode->lhs = std::move(subNode);
                        divNode->rhs = std::move(szConst);
                        return divNode;
                    }
                }
                auto node = std::make_unique<HIRBinaryExpr>();
                node->type = binary->inferredType;
                node->richType = binary->richType;
                node->op = binary->op;
                if (lhsExpr != nullptr && lhsExpr->richType.isReference
                    && (lhsExpr->richType.base != BaseTypeKind::Struct || lhsExpr->richType.isPointer())) {
                    Type lvalT = lhsExpr->richType;
                    lvalT.isReference = false;
                    lhsExpr = wrapImplicitCast(std::move(lhsExpr), lvalT);
                }
                if (rhsExpr != nullptr && rhsExpr->richType.isReference
                    && (rhsExpr->richType.base != BaseTypeKind::Struct || rhsExpr->richType.isPointer())) {
                    Type rvalT = rhsExpr->richType;
                    rvalT.isReference = false;
                    rhsExpr = wrapImplicitCast(std::move(rhsExpr), rvalT);
                }
                if (binary->lhs->richType.isFloatingPoint() || binary->rhs->richType.isFloatingPoint()) {
                    const bool isWide = (binary->lhs->richType.base == BaseTypeKind::Float64
                        || binary->lhs->richType.base == BaseTypeKind::LongDouble
                        || binary->rhs->richType.base == BaseTypeKind::Float64
                        || binary->rhs->richType.base == BaseTypeKind::LongDouble);
                    const Type fpCommon = isWide
                        ? Type::fromTypeKind(TypeKind::Float64)
                        : Type::fromTypeKind(TypeKind::Float32);
                    lhsExpr = wrapImplicitCast(std::move(lhsExpr), fpCommon);
                    rhsExpr = wrapImplicitCast(std::move(rhsExpr), fpCommon);
                }
                node->lhs = std::move(lhsExpr);
                node->rhs = std::move(rhsExpr);
                return node;
            }
            if (const auto* dc = dynamic_cast<const DynamicCastExpr*>(expr)) {
                Type srcCore = dc->expr->richType;
                srcCore.isReference = false;
                srcCore.pointerDepth = 0;
                Type dstCore = dc->targetType;
                dstCore.isReference = false;
                dstCore.pointerDepth = 0;
                if (dstCore.base == BaseTypeKind::Void) {
                    // [Itanium C++ ABI §2.9.7] dynamic_cast<void*>(p) adds vptr[-2] (offset_to_top).
                    Type u64T { };
                    u64T.base = BaseTypeKind::UInt64;
                    const uint32_t ptrSlot = declareLocal("__dc_void_" + std::to_string(func_.localTypes.size()), dc->targetType);
                    auto decl = std::make_unique<HIRVarDeclStmt>();
                    decl->localIndex = ptrSlot;
                    decl->type = TypeKind::Int64;
                    decl->richType = dc->targetType;
                    decl->initializer = lowerExpr(dc->expr);

                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = TypeKind::Int64;
                    seq->richType = dc->targetType;
                    seq->stmts.push_back(std::move(decl));

                    auto makePtrRef = [&]() {
                        auto r = std::make_unique<HIRLocalRef>();
                        r->type = TypeKind::Int64;
                        r->richType = dc->targetType;
                        r->localIndex = ptrSlot;
                        return r;
                    };
                    auto vptr = std::make_unique<HIRLoadMemExpr>();
                    vptr->type = TypeKind::Int64;
                    vptr->richType = u64T;
                    vptr->address = makePtrRef();
                    vptr->sizeBytes = 8u;
                    vptr->isSigned = false;

                    auto off16 = std::make_unique<HIRIntConst>();
                    off16->type = TypeKind::Int64;
                    off16->richType = u64T;
                    off16->value = 16;
                    auto topAddr = std::make_unique<HIRBinaryExpr>();
                    topAddr->type = TypeKind::Int64;
                    topAddr->richType = u64T;
                    topAddr->op = BinaryOp::Sub;
                    topAddr->lhs = std::move(vptr);
                    topAddr->rhs = std::move(off16);

                    auto offTop = std::make_unique<HIRLoadMemExpr>();
                    offTop->type = TypeKind::Int64;
                    offTop->richType = Type::fromTypeKind(TypeKind::Int64);
                    offTop->address = std::move(topAddr);
                    offTop->sizeBytes = 8u;
                    offTop->isSigned = true;

                    auto adj = std::make_unique<HIRBinaryExpr>();
                    adj->type = TypeKind::Int64;
                    adj->richType = dc->targetType;
                    adj->op = BinaryOp::Add;
                    adj->lhs = makePtrRef();
                    adj->rhs = std::move(offTop);

                    auto nullC = std::make_unique<HIRIntConst>();
                    nullC->type = TypeKind::Int64;
                    nullC->richType = dc->targetType;
                    nullC->value = 0;

                    auto tern = std::make_unique<HIRTernaryExpr>();
                    tern->type = TypeKind::Int64;
                    tern->richType = dc->targetType;
                    tern->condition = makePtrRef();
                    tern->thenExpr = std::move(adj);
                    tern->elseExpr = std::move(nullC);
                    seq->result = std::move(tern);
                    return seq;
                }

                // [Itanium C++ ABI §2.9.7] Lower class dynamic_cast to __dynamic_cast(sub, src_ti, dst_ti, -1).
                const std::string srcRttiSym = ensureTypeInfoGlobals(srcCore, tu_, module_, emittedRtti_, abi_);
                const std::string dstRttiSym = ensureTypeInfoGlobals(dstCore, tu_, module_, emittedRtti_, abi_);
                auto call = std::make_unique<HIRCallExpr>();
                call->type = TypeKind::Int64;
                call->richType = dc->targetType;
                call->calleeSymbol = "__dynamic_cast";
                call->args.push_back(lowerExpr(dc->expr));

                auto srcTi = std::make_unique<HIRGlobalAddrExpr>();
                srcTi->type = TypeKind::Int64;
                srcTi->richType.base = BaseTypeKind::UInt64;
                srcTi->symbolName = srcRttiSym;
                call->args.push_back(std::move(srcTi));

                auto dstTi = std::make_unique<HIRGlobalAddrExpr>();
                dstTi->type = TypeKind::Int64;
                dstTi->richType.base = BaseTypeKind::UInt64;
                dstTi->symbolName = dstRttiSym;
                call->args.push_back(std::move(dstTi));

                auto hint = std::make_unique<HIRIntConst>();
                hint->type = TypeKind::Int64;
                hint->richType.base = BaseTypeKind::Int64;
                hint->value = -1;
                call->args.push_back(std::move(hint));
                return call;
            }
            if (const auto* bva = dynamic_cast<const BuiltinVaExpr*>(expr)) {
                auto lowerVaListPtr = [&](const Expr* e) -> std::unique_ptr<HIRExpr> {
                    if (e->richType.isArray()) {
                        return lowerLValueAddr(e);
                    }
                    return lowerExpr(e);
                };
                if (bva->kind == VaBuiltinKind::Start) {
                    auto node = std::make_unique<HIRVaStartExpr>();
                    node->type = TypeKind::Void;
                    node->richType = Type::fromTypeKind(TypeKind::Void);
                    node->vaListAddr = lowerVaListPtr(bva->listExpr);
                    return node;
                }
                if (bva->kind == VaBuiltinKind::End) {
                    auto node = std::make_unique<HIRIntConst>();
                    node->type = TypeKind::Void;
                    node->richType = Type::fromTypeKind(TypeKind::Void);
                    node->value = 0;
                    return node;
                }
                if (bva->kind == VaBuiltinKind::Copy) {
                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = TypeKind::Void;
                    seq->richType = Type::fromTypeKind(TypeKind::Void);
                    emitCopyBytes(lowerVaListPtr(bva->listExpr), lowerVaListPtr(bva->secondExpr), 24u, seq->stmts);
                    auto z = std::make_unique<HIRIntConst>();
                    z->type = TypeKind::Void;
                    z->richType = Type::fromTypeKind(TypeKind::Void);
                    z->value = 0;
                    seq->result = std::move(z);
                    return seq;
                }
                // [SysV AMD64 ABI §3.5.7] va_arg(ap, T) reads from reg_save_area or overflow_arg_area.
                Type u64T { };
                u64T.base = BaseTypeKind::UInt64;
                const uint32_t apSlot = declareLocal("__va_ap_" + std::to_string(func_.localTypes.size()), u64T);
                auto apDecl = std::make_unique<HIRVarDeclStmt>();
                apDecl->localIndex = apSlot;
                apDecl->type = TypeKind::Int64;
                apDecl->richType = u64T;
                apDecl->initializer = lowerVaListPtr(bva->listExpr);

                const SysVParamABI vabi = abi_.classifySysVType(bva->targetType, &tu_);
                const bool isFp = !vabi.isAggregate && vabi.argClass == SysVArgClass::SSE;
                const uint32_t addrSlot = declareLocal("__va_ptr_" + std::to_string(func_.localTypes.size()), u64T);
                auto addrDecl = std::make_unique<HIRVarDeclStmt>();
                addrDecl->localIndex = addrSlot;
                addrDecl->type = TypeKind::Int64;
                addrDecl->richType = u64T;

                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = bva->inferredType;
                seq->richType = bva->targetType;
                seq->stmts.push_back(std::move(apDecl));
                seq->stmts.push_back(std::move(addrDecl));

                auto makeApFieldAddr = [&](int64_t offBytes) -> std::unique_ptr<HIRExpr> {
                    auto base = std::make_unique<HIRLocalRef>();
                    base->type = TypeKind::Int64;
                    base->richType = u64T;
                    base->localIndex = apSlot;
                    if (offBytes == 0) {
                        return base;
                    }
                    auto c = std::make_unique<HIRIntConst>();
                    c->type = TypeKind::Int64;
                    c->richType = u64T;
                    c->value = offBytes;
                    auto add = std::make_unique<HIRBinaryExpr>();
                    add->type = TypeKind::Int64;
                    add->richType = u64T;
                    add->op = BinaryOp::Add;
                    add->lhs = std::move(base);
                    add->rhs = std::move(c);
                    return add;
                };

                auto loadU32 = [&](int64_t offBytes) {
                    auto ld = std::make_unique<HIRLoadMemExpr>();
                    ld->type = TypeKind::Int32;
                    ld->richType.base = BaseTypeKind::UInt32;
                    ld->address = makeApFieldAddr(offBytes);
                    ld->sizeBytes = 4u;
                    ld->isSigned = false;
                    return ld;
                };
                auto loadU64 = [&](int64_t offBytes) {
                    auto ld = std::make_unique<HIRLoadMemExpr>();
                    ld->type = TypeKind::Int64;
                    ld->richType = u64T;
                    ld->address = makeApFieldAddr(offBytes);
                    ld->sizeBytes = 8u;
                    ld->isSigned = false;
                    return ld;
                };

                if (!vabi.isMemory && !vabi.isAggregate) {
                    const int64_t offField = isFp ? 4 : 0;
                    const int64_t limit = isFp ? 160 : 40;
                    const int64_t step = isFp ? 16 : 8;

                    auto limC = std::make_unique<HIRIntConst>();
                    limC->type = TypeKind::Int32;
                    limC->richType.base = BaseTypeKind::UInt32;
                    limC->value = limit;
                    auto cond = std::make_unique<HIRBinaryExpr>();
                    cond->type = TypeKind::Bool;
                    cond->richType = Type::fromTypeKind(TypeKind::Bool);
                    cond->op = BinaryOp::Le;
                    cond->lhs = loadU32(offField);
                    cond->rhs = std::move(limC);

                    auto ifs = std::make_unique<HIRIfStmt>();
                    ifs->condition = std::move(cond);

                    // Then: addr = reg_save_area + offset; offset += step;
                    {
                        auto rsaPlusOff = std::make_unique<HIRBinaryExpr>();
                        rsaPlusOff->type = TypeKind::Int64;
                        rsaPlusOff->richType = u64T;
                        rsaPlusOff->op = BinaryOp::Add;
                        rsaPlusOff->lhs = loadU64(16);
                        rsaPlusOff->rhs = loadU32(offField);

                        auto asgn = std::make_unique<HIRAssignExpr>();
                        asgn->type = TypeKind::Int64;
                        asgn->richType = u64T;
                        asgn->localIndex = addrSlot;
                        asgn->value = std::move(rsaPlusOff);
                        auto es1 = std::make_unique<HIRExprStmt>();
                        es1->expr = std::move(asgn);
                        ifs->thenStmts.push_back(std::move(es1));

                        auto stepC = std::make_unique<HIRIntConst>();
                        stepC->type = TypeKind::Int32;
                        stepC->richType.base = BaseTypeKind::UInt32;
                        stepC->value = step;
                        auto nextOff = std::make_unique<HIRBinaryExpr>();
                        nextOff->type = TypeKind::Int32;
                        nextOff->richType.base = BaseTypeKind::UInt32;
                        nextOff->op = BinaryOp::Add;
                        nextOff->lhs = loadU32(offField);
                        nextOff->rhs = std::move(stepC);
                        auto stOff = std::make_unique<HIRStoreMemExpr>();
                        stOff->type = TypeKind::Int32;
                        stOff->richType.base = BaseTypeKind::UInt32;
                        stOff->address = makeApFieldAddr(offField);
                        stOff->value = std::move(nextOff);
                        stOff->sizeBytes = 4u;
                        auto es2 = std::make_unique<HIRExprStmt>();
                        es2->expr = std::move(stOff);
                        ifs->thenStmts.push_back(std::move(es2));
                    }
                    // Else: addr = overflow_arg_area; overflow_arg_area = addr + 8;
                    {
                        auto asgn = std::make_unique<HIRAssignExpr>();
                        asgn->type = TypeKind::Int64;
                        asgn->richType = u64T;
                        asgn->localIndex = addrSlot;
                        asgn->value = loadU64(8);
                        auto es1 = std::make_unique<HIRExprStmt>();
                        es1->expr = std::move(asgn);
                        ifs->elseStmts.push_back(std::move(es1));

                        auto refAddr = std::make_unique<HIRLocalRef>();
                        refAddr->type = TypeKind::Int64;
                        refAddr->richType = u64T;
                        refAddr->localIndex = addrSlot;
                        auto c8 = std::make_unique<HIRIntConst>();
                        c8->type = TypeKind::Int64;
                        c8->richType = u64T;
                        c8->value = 8;
                        auto nextOvf = std::make_unique<HIRBinaryExpr>();
                        nextOvf->type = TypeKind::Int64;
                        nextOvf->richType = u64T;
                        nextOvf->op = BinaryOp::Add;
                        nextOvf->lhs = std::move(refAddr);
                        nextOvf->rhs = std::move(c8);
                        auto stOvf = std::make_unique<HIRStoreMemExpr>();
                        stOvf->type = TypeKind::Int64;
                        stOvf->richType = u64T;
                        stOvf->address = makeApFieldAddr(8);
                        stOvf->value = std::move(nextOvf);
                        stOvf->sizeBytes = 8u;
                        auto es2 = std::make_unique<HIRExprStmt>();
                        es2->expr = std::move(stOvf);
                        ifs->elseStmts.push_back(std::move(es2));
                    }
                    seq->stmts.push_back(std::move(ifs));

                    auto refPtr = std::make_unique<HIRLocalRef>();
                    refPtr->type = TypeKind::Int64;
                    refPtr->richType = u64T;
                    refPtr->localIndex = addrSlot;
                    auto resLd = std::make_unique<HIRLoadMemExpr>();
                    resLd->type = bva->inferredType;
                    resLd->richType = bva->targetType;
                    resLd->address = std::move(refPtr);
                    resLd->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, vabi.sizeBytes)));
                    resLd->isSigned = bva->targetType.isSigned();
                    seq->result = std::move(resLd);
                    return seq;
                }

                // Overflow-area fallback for MEMORY aggregates.
                const uint64_t alignedSz = (vabi.sizeBytes + 7u) & ~7u;
                auto asgn = std::make_unique<HIRAssignExpr>();
                asgn->type = TypeKind::Int64;
                asgn->richType = u64T;
                asgn->localIndex = addrSlot;
                asgn->value = loadU64(8);
                auto es1 = std::make_unique<HIRExprStmt>();
                es1->expr = std::move(asgn);
                seq->stmts.push_back(std::move(es1));

                auto refAddr = std::make_unique<HIRLocalRef>();
                refAddr->type = TypeKind::Int64;
                refAddr->richType = u64T;
                refAddr->localIndex = addrSlot;
                auto cSz = std::make_unique<HIRIntConst>();
                cSz->type = TypeKind::Int64;
                cSz->richType = u64T;
                cSz->value = static_cast<int64_t>(alignedSz == 0 ? 8u : alignedSz);
                auto nextOvf = std::make_unique<HIRBinaryExpr>();
                nextOvf->type = TypeKind::Int64;
                nextOvf->richType = u64T;
                nextOvf->op = BinaryOp::Add;
                nextOvf->lhs = std::move(refAddr);
                nextOvf->rhs = std::move(cSz);
                auto stOvf = std::make_unique<HIRStoreMemExpr>();
                stOvf->type = TypeKind::Int64;
                stOvf->richType = u64T;
                stOvf->address = makeApFieldAddr(8);
                stOvf->value = std::move(nextOvf);
                stOvf->sizeBytes = 8u;
                auto es2 = std::make_unique<HIRExprStmt>();
                es2->expr = std::move(stOvf);
                seq->stmts.push_back(std::move(es2));

                auto outPtr = std::make_unique<HIRLocalRef>();
                outPtr->type = TypeKind::Int64;
                outPtr->richType = u64T;
                outPtr->localIndex = addrSlot;
                seq->result = std::move(outPtr);
                return seq;
            }
            if (const auto* ti = dynamic_cast<const TypeidExpr*>(expr)) {
                if (!ti->isType && ti->queryExpr != nullptr) {
                    Type qT = ti->queryExpr->richType;
                    qT.isReference = false;
                    qT.pointerDepth = 0;
                    const StructDecl* sd = (qT.base == BaseTypeKind::Struct) ? findStructDecl(tu_, qT.structName) : nullptr;
                    if (sd != nullptr && sd->isPolymorphic) {
                        auto objAddr = ti->queryExpr->richType.isReference ? lowerExpr(ti->queryExpr) : lowerLValueAddr(ti->queryExpr);
                        auto vptr = std::make_unique<HIRLoadMemExpr>();
                        vptr->type = TypeKind::Int64;
                        vptr->richType.base = BaseTypeKind::UInt64;
                        vptr->address = std::move(objAddr);
                        vptr->sizeBytes = 8;
                        vptr->isSigned = false;

                        auto eight = std::make_unique<HIRIntConst>();
                        eight->type = TypeKind::Int64;
                        eight->richType.base = BaseTypeKind::UInt64;
                        eight->value = 8;

                        auto rttiSlot = std::make_unique<HIRBinaryExpr>();
                        rttiSlot->type = TypeKind::Int64;
                        rttiSlot->richType.base = BaseTypeKind::UInt64;
                        rttiSlot->op = BinaryOp::Sub;
                        rttiSlot->lhs = std::move(vptr);
                        rttiSlot->rhs = std::move(eight);

                        auto rttiPtr = std::make_unique<HIRLoadMemExpr>();
                        rttiPtr->type = TypeKind::Int64;
                        rttiPtr->richType = ti->richType;
                        rttiPtr->address = std::move(rttiSlot);
                        rttiPtr->sizeBytes = 8;
                        rttiPtr->isSigned = false;
                        return rttiPtr;
                    }
                }
                const Type targetT = ti->isType ? ti->queryType : ti->queryExpr->richType;
                auto gaddr = std::make_unique<HIRGlobalAddrExpr>();
                gaddr->type = TypeKind::Int64;
                gaddr->richType = ti->richType;
                gaddr->symbolName = ensureTypeInfoGlobals(targetT, tu_, module_, emittedRtti_, abi_);
                return gaddr;
            }
            if (const auto* th = dynamic_cast<const ThrowExpr*>(expr)) {
                if (th->isRethrow || th->value == nullptr) {
                    auto call = std::make_unique<HIRCallExpr>();
                    call->type = TypeKind::Void;
                    call->richType = Type::fromTypeKind(TypeKind::Void);
                    call->calleeSymbol = "__cxa_rethrow";
                    return call;
                }

                Type thrownT = th->value->richType;
                thrownT.isReference = false;
                thrownT.isRvalueRef = false;
                thrownT.isConst = false;
                thrownT.isVolatile = false;
                const uint64_t sz = std::max<uint64_t>(1u, sizeOfType(thrownT));
                const std::string rttiSym = ensureTypeInfoGlobals(thrownT, tu_, module_, emittedRtti_, abi_);

                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = TypeKind::Void;
                seq->richType = Type::fromTypeKind(TypeKind::Void);

                Type u64T { };
                u64T.base = BaseTypeKind::UInt64;
                const uint32_t exSlot = declareLocal("__cxa_ex_" + std::to_string(func_.localTypes.size()), u64T);
                auto exDecl = std::make_unique<HIRVarDeclStmt>();
                exDecl->localIndex = exSlot;
                exDecl->type = TypeKind::Int64;
                exDecl->richType = u64T;

                const bool isStructVal = (thrownT.base == BaseTypeKind::Struct && !thrownT.isPointer());
                uint32_t tmpValSlot = 0;
                std::unique_ptr<HIRExpr> scalarVal;
                if (isStructVal) {
                    tmpValSlot = declareLocal("__throw_obj_" + std::to_string(func_.localTypes.size()), thrownT);
                    auto td = std::make_unique<HIRVarDeclStmt>();
                    td->localIndex = tmpValSlot;
                    td->type = TypeKind::Int64;
                    td->richType = thrownT;
                    seq->stmts.push_back(std::move(td));
                    auto tmpAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    tmpAddr->type = TypeKind::Int64;
                    tmpAddr->richType = u64T;
                    tmpAddr->localIndex = tmpValSlot;
                    emitCopyBytes(std::move(tmpAddr), lowerStructAddr(th->value), sz, seq->stmts);
                } else {
                    scalarVal = wrapImplicitCast(lowerExpr(th->value), thrownT);
                }

                auto allocCall = std::make_unique<HIRCallExpr>();
                allocCall->type = TypeKind::Int64;
                allocCall->richType = u64T;
                allocCall->calleeSymbol = "__cxa_allocate_exception";
                auto szConst = std::make_unique<HIRIntConst>();
                szConst->type = TypeKind::Int64;
                szConst->richType = u64T;
                szConst->value = static_cast<int64_t>(sz);
                allocCall->args.push_back(std::move(szConst));
                exDecl->initializer = std::move(allocCall);
                seq->stmts.push_back(std::move(exDecl));

                std::string dtorSym;
                if (isStructVal) {
                    const StructDecl* sd = findStructDecl(tu_, thrownT.structName);
                    if (sd != nullptr && sd->destructor != nullptr) {
                        dtorSym = abi_.mangleDtorSymbol(*sd->destructor, CtorDtorVariant::Complete);
                    }
                    auto dstEx = std::make_unique<HIRLocalRef>();
                    dstEx->type = TypeKind::Int64;
                    dstEx->richType = u64T;
                    dstEx->localIndex = exSlot;
                    auto srcAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    srcAddr->type = TypeKind::Int64;
                    srcAddr->richType = u64T;
                    srcAddr->localIndex = tmpValSlot;
                    emitCopyBytes(std::move(dstEx), std::move(srcAddr), sz, seq->stmts);
                } else {
                    auto dstEx = std::make_unique<HIRLocalRef>();
                    dstEx->type = TypeKind::Int64;
                    dstEx->richType = u64T;
                    dstEx->localIndex = exSlot;
                    auto st = std::make_unique<HIRStoreMemExpr>();
                    st->type = thrownT.toTypeKind();
                    st->richType = thrownT;
                    st->address = std::move(dstEx);
                    st->value = std::move(scalarVal);
                    st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, thrownT.scalarSizeBytes()));
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(st);
                    seq->stmts.push_back(std::move(es));
                }

                auto throwCall = std::make_unique<HIRCallExpr>();
                throwCall->type = TypeKind::Void;
                throwCall->richType = Type::fromTypeKind(TypeKind::Void);
                throwCall->calleeSymbol = "__cxa_throw";
                auto exArg = std::make_unique<HIRLocalRef>();
                exArg->type = TypeKind::Int64;
                exArg->richType = u64T;
                exArg->localIndex = exSlot;
                throwCall->args.push_back(std::move(exArg));
                auto rttiArg = std::make_unique<HIRGlobalAddrExpr>();
                rttiArg->type = TypeKind::Int64;
                rttiArg->richType = u64T;
                rttiArg->symbolName = rttiSym;
                throwCall->args.push_back(std::move(rttiArg));
                if (!dtorSym.empty()) {
                    auto dtorArg = std::make_unique<HIRGlobalAddrExpr>();
                    dtorArg->type = TypeKind::Int64;
                    dtorArg->richType = u64T;
                    dtorArg->symbolName = dtorSym;
                    throwCall->args.push_back(std::move(dtorArg));
                } else {
                    auto nullDtor = std::make_unique<HIRIntConst>();
                    nullDtor->type = TypeKind::Int64;
                    nullDtor->richType = u64T;
                    nullDtor->value = 0;
                    throwCall->args.push_back(std::move(nullDtor));
                }
                seq->result = std::move(throwCall);
                return seq;
            }
            if (const auto* ne = dynamic_cast<const NewExpr*>(expr)) {
                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = TypeKind::Int64;
                seq->richType = ne->richType;

                Type u64T { };
                u64T.base = BaseTypeKind::UInt64;
                const uint64_t elemSz = sizeOfType(ne->allocType);
                uint64_t elemAlign = ne->allocType.scalarAlignBytes();
                if (ne->allocType.base == BaseTypeKind::Struct && !ne->allocType.isPointer()) {
                    if (const StructDecl* sd = findStructDecl(tu_, ne->allocType.structName); sd != nullptr && sd->alignBytes > elemAlign) {
                        elemAlign = sd->alignBytes;
                    }
                }
                const bool useAlignedAlloc = (ne->placementAddr == nullptr && elemAlign > 16u);
                const uint64_t cookieSz = useAlignedAlloc ? elemAlign : 16u;

                auto makeU64 = [](uint64_t v) {
                    auto c = std::make_unique<HIRIntConst>();
                    c->type = TypeKind::Int64;
                    c->richType.base = BaseTypeKind::UInt64;
                    c->value = static_cast<int64_t>(v);
                    return c;
                };

                if (ne->isArray) {
                    const uint32_t cntSlot = declareLocal("__new_cnt_" + std::to_string(func_.localTypes.size()), u64T);
                    auto cntDecl = std::make_unique<HIRVarDeclStmt>();
                    cntDecl->localIndex = cntSlot;
                    cntDecl->type = TypeKind::Int64;
                    cntDecl->richType = u64T;
                    cntDecl->initializer = lowerExpr(ne->arrayCount);
                    seq->stmts.push_back(std::move(cntDecl));

                    const uint32_t ptrSlot = declareLocal("__new_arr_" + std::to_string(func_.localTypes.size()), ne->richType);
                    if (ne->placementAddr != nullptr) {
                        // [ISO/IEC 14882:2024 §7.6.2.8] Placement new[] uses caller storage without cookie overhead.
                        auto ptrDecl = std::make_unique<HIRVarDeclStmt>();
                        ptrDecl->localIndex = ptrSlot;
                        ptrDecl->type = TypeKind::Int64;
                        ptrDecl->richType = ne->richType;
                        ptrDecl->initializer = ne->placementAddr->richType.isArray()
                            ? lowerLValueAddr(ne->placementAddr)
                            : lowerExpr(ne->placementAddr);
                        seq->stmts.push_back(std::move(ptrDecl));
                    } else {
                        auto cntRef1 = std::make_unique<HIRLocalRef>();
                        cntRef1->type = TypeKind::Int64;
                        cntRef1->richType = u64T;
                        cntRef1->localIndex = cntSlot;
                        auto bytesMul = std::make_unique<HIRBinaryExpr>();
                        bytesMul->type = TypeKind::Int64;
                        bytesMul->richType = u64T;
                        bytesMul->op = BinaryOp::Mul;
                        bytesMul->lhs = std::move(cntRef1);
                        bytesMul->rhs = makeU64(elemSz);
                        auto bytesAdd = std::make_unique<HIRBinaryExpr>();
                        bytesAdd->type = TypeKind::Int64;
                        bytesAdd->richType = u64T;
                        bytesAdd->op = BinaryOp::Add;
                        bytesAdd->lhs = std::move(bytesMul);
                        bytesAdd->rhs = makeU64(cookieSz);

                        auto allocCall = std::make_unique<HIRCallExpr>();
                        allocCall->type = TypeKind::Int64;
                        allocCall->richType = ne->richType;
                        if (useAlignedAlloc) {
                            allocCall->calleeSymbol = "_ZnamSt11align_val_t";
                            allocCall->args.push_back(std::move(bytesAdd));
                            allocCall->args.push_back(makeU64(elemAlign));
                        } else {
                            allocCall->calleeSymbol = "_Znam";
                            allocCall->args.push_back(std::move(bytesAdd));
                        }

                        const uint32_t rawSlot = declareLocal("__new_raw_" + std::to_string(func_.localTypes.size()), u64T);
                        auto rawDecl = std::make_unique<HIRVarDeclStmt>();
                        rawDecl->localIndex = rawSlot;
                        rawDecl->type = TypeKind::Int64;
                        rawDecl->richType = u64T;
                        rawDecl->initializer = std::move(allocCall);
                        seq->stmts.push_back(std::move(rawDecl));

                        auto rawRef1 = std::make_unique<HIRLocalRef>();
                        rawRef1->type = TypeKind::Int64;
                        rawRef1->richType = u64T;
                        rawRef1->localIndex = rawSlot;
                        auto cntRef2 = std::make_unique<HIRLocalRef>();
                        cntRef2->type = TypeKind::Int64;
                        cntRef2->richType = u64T;
                        cntRef2->localIndex = cntSlot;
                        auto storeCnt = std::make_unique<HIRStoreMemExpr>();
                        storeCnt->type = TypeKind::Int64;
                        storeCnt->richType = u64T;
                        storeCnt->address = std::move(rawRef1);
                        storeCnt->value = std::move(cntRef2);
                        storeCnt->sizeBytes = 8u;
                        auto storeCntStmt = std::make_unique<HIRExprStmt>();
                        storeCntStmt->expr = std::move(storeCnt);
                        seq->stmts.push_back(std::move(storeCntStmt));

                        auto rawRef2 = std::make_unique<HIRLocalRef>();
                        rawRef2->type = TypeKind::Int64;
                        rawRef2->richType = u64T;
                        rawRef2->localIndex = rawSlot;
                        auto userPtrExpr = std::make_unique<HIRBinaryExpr>();
                        userPtrExpr->type = TypeKind::Int64;
                        userPtrExpr->richType = ne->richType;
                        userPtrExpr->op = BinaryOp::Add;
                        userPtrExpr->lhs = std::move(rawRef2);
                        userPtrExpr->rhs = makeU64(cookieSz);

                        auto ptrDecl = std::make_unique<HIRVarDeclStmt>();
                        ptrDecl->localIndex = ptrSlot;
                        ptrDecl->type = TypeKind::Int64;
                        ptrDecl->richType = ne->richType;
                        ptrDecl->initializer = std::move(userPtrExpr);
                        seq->stmts.push_back(std::move(ptrDecl));
                    }

                    bool constructedElems = false;
                    if (ne->allocType.base == BaseTypeKind::Struct && !ne->allocType.isPointer()) {
                        const auto ctorIt = symbols_.find(ne->allocType.structName + "::__ctor#0");
                        const StructDecl* sd = findStructDecl(tu_, ne->allocType.structName);
                        if (ctorIt != symbols_.end() || (sd != nullptr && sd->isPolymorphic)) {
                            constructedElems = true;
                            const uint32_t idxSlot = declareLocal("__new_i_" + std::to_string(func_.localTypes.size()), u64T);
                            auto initIdx = std::make_unique<HIRVarDeclStmt>();
                            initIdx->localIndex = idxSlot;
                            initIdx->type = TypeKind::Int64;
                            initIdx->richType = u64T;
                            initIdx->initializer = makeU64(0u);
                            seq->stmts.push_back(std::move(initIdx));

                            auto ws = std::make_unique<HIRWhileStmt>();
                            auto iRefC = std::make_unique<HIRLocalRef>();
                            iRefC->type = TypeKind::Int64;
                            iRefC->richType = u64T;
                            iRefC->localIndex = idxSlot;
                            auto cRefC = std::make_unique<HIRLocalRef>();
                            cRefC->type = TypeKind::Int64;
                            cRefC->richType = u64T;
                            cRefC->localIndex = cntSlot;
                            auto condLt = std::make_unique<HIRBinaryExpr>();
                            condLt->type = TypeKind::Bool;
                            condLt->richType = Type::fromTypeKind(TypeKind::Bool);
                            condLt->op = BinaryOp::Lt;
                            condLt->lhs = std::move(iRefC);
                            condLt->rhs = std::move(cRefC);
                            ws->condition = std::move(condLt);

                            auto pRef = std::make_unique<HIRLocalRef>();
                            pRef->type = TypeKind::Int64;
                            pRef->richType = ne->richType;
                            pRef->localIndex = ptrSlot;
                            auto iRefB = std::make_unique<HIRLocalRef>();
                            iRefB->type = TypeKind::Int64;
                            iRefB->richType = u64T;
                            iRefB->localIndex = idxSlot;
                            auto offMul = std::make_unique<HIRBinaryExpr>();
                            offMul->type = TypeKind::Int64;
                            offMul->richType = u64T;
                            offMul->op = BinaryOp::Mul;
                            offMul->lhs = std::move(iRefB);
                            offMul->rhs = makeU64(elemSz);
                            auto elemAddr = std::make_unique<HIRBinaryExpr>();
                            elemAddr->type = TypeKind::Int64;
                            elemAddr->richType = ne->richType;
                            elemAddr->op = BinaryOp::Add;
                            elemAddr->lhs = std::move(pRef);
                            elemAddr->rhs = std::move(offMul);

                            if (ctorIt != symbols_.end()) {
                                auto ctorCall = std::make_unique<HIRCallExpr>();
                                ctorCall->type = TypeKind::Void;
                                ctorCall->richType = Type::fromTypeKind(TypeKind::Void);
                                ctorCall->calleeSymbol = ctorIt->second;
                                ctorCall->args.push_back(std::move(elemAddr));
                                auto cs = std::make_unique<HIRExprStmt>();
                                cs->expr = std::move(ctorCall);
                                ws->body.push_back(std::move(cs));
                            } else {
                                auto ztvAddr = std::make_unique<HIRGlobalAddrExpr>();
                                ztvAddr->type = TypeKind::Int64;
                                ztvAddr->richType = u64T;
                                ztvAddr->symbolName = abi_.mangleVtableSymbol(sd->qualifiedName);
                                auto vptrAdd = std::make_unique<HIRBinaryExpr>();
                                vptrAdd->type = TypeKind::Int64;
                                vptrAdd->richType = u64T;
                                vptrAdd->op = BinaryOp::Add;
                                vptrAdd->lhs = std::move(ztvAddr);
                                vptrAdd->rhs = makeU64(16u);
                                auto stV = std::make_unique<HIRStoreMemExpr>();
                                stV->type = TypeKind::Int64;
                                stV->richType = u64T;
                                stV->address = std::move(elemAddr);
                                stV->value = std::move(vptrAdd);
                                stV->sizeBytes = 8u;
                                auto vs = std::make_unique<HIRExprStmt>();
                                vs->expr = std::move(stV);
                                ws->body.push_back(std::move(vs));
                            }

                            auto iRefInc = std::make_unique<HIRLocalRef>();
                            iRefInc->type = TypeKind::Int64;
                            iRefInc->richType = u64T;
                            iRefInc->localIndex = idxSlot;
                            auto iPlus1 = std::make_unique<HIRBinaryExpr>();
                            iPlus1->type = TypeKind::Int64;
                            iPlus1->richType = u64T;
                            iPlus1->op = BinaryOp::Add;
                            iPlus1->lhs = std::move(iRefInc);
                            iPlus1->rhs = makeU64(1u);
                            auto iAssign = std::make_unique<HIRAssignExpr>();
                            iAssign->type = TypeKind::Int64;
                            iAssign->richType = u64T;
                            iAssign->localIndex = idxSlot;
                            iAssign->value = std::move(iPlus1);
                            auto incS = std::make_unique<HIRExprStmt>();
                            incS->expr = std::move(iAssign);
                            ws->body.push_back(std::move(incS));
                            seq->stmts.push_back(std::move(ws));
                        }
                    }
                    if (!constructedElems && ne->hasValueInit && ne->args.empty()) {
                        // [ISO/IEC 14882:2024 §7.6.2.8] Zero-initialize value-initialized new T[n]() storage.
                        const uint32_t zSlot = declareLocal("__new_zi_" + std::to_string(func_.localTypes.size()), u64T);
                        auto zInit = std::make_unique<HIRVarDeclStmt>();
                        zInit->localIndex = zSlot;
                        zInit->type = TypeKind::Int64;
                        zInit->richType = u64T;
                        zInit->initializer = makeU64(0u);
                        seq->stmts.push_back(std::move(zInit));

                        auto totalRef = std::make_unique<HIRLocalRef>();
                        totalRef->type = TypeKind::Int64;
                        totalRef->richType = u64T;
                        totalRef->localIndex = cntSlot;
                        auto totalBytes = std::make_unique<HIRBinaryExpr>();
                        totalBytes->type = TypeKind::Int64;
                        totalBytes->richType = u64T;
                        totalBytes->op = BinaryOp::Mul;
                        totalBytes->lhs = std::move(totalRef);
                        totalBytes->rhs = makeU64(elemSz);
                        const uint32_t totSlot = declareLocal("__new_tb_" + std::to_string(func_.localTypes.size()), u64T);
                        auto totDecl = std::make_unique<HIRVarDeclStmt>();
                        totDecl->localIndex = totSlot;
                        totDecl->type = TypeKind::Int64;
                        totDecl->richType = u64T;
                        totDecl->initializer = std::move(totalBytes);
                        seq->stmts.push_back(std::move(totDecl));

                        auto zw = std::make_unique<HIRWhileStmt>();
                        auto zRefC = std::make_unique<HIRLocalRef>();
                        zRefC->type = TypeKind::Int64;
                        zRefC->richType = u64T;
                        zRefC->localIndex = zSlot;
                        auto tRefC = std::make_unique<HIRLocalRef>();
                        tRefC->type = TypeKind::Int64;
                        tRefC->richType = u64T;
                        tRefC->localIndex = totSlot;
                        auto zCond = std::make_unique<HIRBinaryExpr>();
                        zCond->type = TypeKind::Bool;
                        zCond->richType = Type::fromTypeKind(TypeKind::Bool);
                        zCond->op = BinaryOp::Lt;
                        zCond->lhs = std::move(zRefC);
                        zCond->rhs = std::move(tRefC);
                        zw->condition = std::move(zCond);

                        auto zpRef = std::make_unique<HIRLocalRef>();
                        zpRef->type = TypeKind::Int64;
                        zpRef->richType = ne->richType;
                        zpRef->localIndex = ptrSlot;
                        auto ziRef = std::make_unique<HIRLocalRef>();
                        ziRef->type = TypeKind::Int64;
                        ziRef->richType = u64T;
                        ziRef->localIndex = zSlot;
                        auto zAddr = std::make_unique<HIRBinaryExpr>();
                        zAddr->type = TypeKind::Int64;
                        zAddr->richType = u64T;
                        zAddr->op = BinaryOp::Add;
                        zAddr->lhs = std::move(zpRef);
                        zAddr->rhs = std::move(ziRef);
                        auto stZ = std::make_unique<HIRStoreMemExpr>();
                        stZ->type = TypeKind::Int64;
                        stZ->richType = u64T;
                        stZ->address = std::move(zAddr);
                        stZ->value = makeU64(0u);
                        stZ->sizeBytes = 1u;
                        auto zEs = std::make_unique<HIRExprStmt>();
                        zEs->expr = std::move(stZ);
                        zw->body.push_back(std::move(zEs));

                        auto zRefInc = std::make_unique<HIRLocalRef>();
                        zRefInc->type = TypeKind::Int64;
                        zRefInc->richType = u64T;
                        zRefInc->localIndex = zSlot;
                        auto zPlus1 = std::make_unique<HIRBinaryExpr>();
                        zPlus1->type = TypeKind::Int64;
                        zPlus1->richType = u64T;
                        zPlus1->op = BinaryOp::Add;
                        zPlus1->lhs = std::move(zRefInc);
                        zPlus1->rhs = makeU64(1u);
                        auto zAssign = std::make_unique<HIRAssignExpr>();
                        zAssign->type = TypeKind::Int64;
                        zAssign->richType = u64T;
                        zAssign->localIndex = zSlot;
                        zAssign->value = std::move(zPlus1);
                        auto zIncS = std::make_unique<HIRExprStmt>();
                        zIncS->expr = std::move(zAssign);
                        zw->body.push_back(std::move(zIncS));
                        seq->stmts.push_back(std::move(zw));
                    }

                    auto resRef = std::make_unique<HIRLocalRef>();
                    resRef->type = TypeKind::Int64;
                    resRef->richType = ne->richType;
                    resRef->localIndex = ptrSlot;
                    seq->result = std::move(resRef);
                    return seq;
                }

                const uint32_t ptrSlot = declareLocal("__new_ptr_" + std::to_string(func_.localTypes.size()), ne->richType);
                auto ptrDecl = std::make_unique<HIRVarDeclStmt>();
                ptrDecl->localIndex = ptrSlot;
                ptrDecl->type = TypeKind::Int64;
                ptrDecl->richType = ne->richType;
                if (ne->placementAddr != nullptr) {
                    ptrDecl->initializer = ne->placementAddr->richType.isArray()
                        ? lowerLValueAddr(ne->placementAddr)
                        : lowerExpr(ne->placementAddr);
                } else {
                    auto allocCall = std::make_unique<HIRCallExpr>();
                    allocCall->type = TypeKind::Int64;
                    allocCall->richType = ne->richType;
                    if (useAlignedAlloc) {
                        // [ISO/IEC 14882:2024 §7.6.2.8] Route over-aligned new to aligned operator new.
                        allocCall->calleeSymbol = "_ZnwmSt11align_val_t";
                        allocCall->args.push_back(makeU64(elemSz));
                        allocCall->args.push_back(makeU64(elemAlign));
                    } else {
                        allocCall->calleeSymbol = "_Znwm";
                        allocCall->args.push_back(makeU64(elemSz));
                    }
                    ptrDecl->initializer = std::move(allocCall);
                }
                seq->stmts.push_back(std::move(ptrDecl));

                if (ne->allocType.base == BaseTypeKind::Struct && !ne->allocType.isPointer()) {
                    const StructDecl* sd = findStructDecl(tu_, ne->allocType.structName);
                    if (ne->resolvedCtorDecl != nullptr || !ne->resolvedCtor.empty()) {
                        auto ctorCall = std::make_unique<HIRCallExpr>();
                        ctorCall->type = TypeKind::Void;
                        ctorCall->richType = Type::fromTypeKind(TypeKind::Void);
                        if (ne->resolvedCtorDecl != nullptr) {
                            ctorCall->calleeSymbol = abi_.mangleItaniumSymbol(*ne->resolvedCtorDecl);
                        } else {
                            const auto cit = symbols_.find(ne->resolvedCtor);
                            ctorCall->calleeSymbol = (cit != symbols_.end()) ? cit->second : ne->resolvedCtor;
                        }
                        auto selfRef = std::make_unique<HIRLocalRef>();
                        selfRef->type = TypeKind::Int64;
                        selfRef->richType = ne->richType;
                        selfRef->localIndex = ptrSlot;
                        ctorCall->args.push_back(std::move(selfRef));
                        ctorCall->callArgABIs.push_back(SysVParamABI { });
                        for (size_t i = 0; i < ne->args.size(); ++i) {
                            const Expr* arg = ne->args[i];
                            if (ne->resolvedCtorDecl != nullptr && i < ne->resolvedCtorDecl->params.size()) {
                                appendCallArgWithABI(*ctorCall, arg, ne->resolvedCtorDecl, i);
                            } else {
                                Type valT = arg->richType;
                                valT.isReference = false;
                                valT.isRvalueRef = false;
                                ctorCall->args.push_back(wrapImplicitCast(lowerExpr(arg), valT));
                                ctorCall->callArgABIs.push_back(classifyCallArgABI(valT));
                            }
                        }
                        auto cs = std::make_unique<HIRExprStmt>();
                        cs->expr = std::move(ctorCall);
                        seq->stmts.push_back(std::move(cs));
                    } else if (sd != nullptr && (sd->isPolymorphic || !sd->virtualBases.empty())) {
                        const VtableLayoutInfo vtblInfo = computeVtableLayout(sd, tu_);
                        auto selfRef = std::make_unique<HIRLocalRef>();
                        selfRef->type = TypeKind::Int64;
                        selfRef->richType = ne->richType;
                        selfRef->localIndex = ptrSlot;
                        auto ztvAddr = std::make_unique<HIRGlobalAddrExpr>();
                        ztvAddr->type = TypeKind::Int64;
                        ztvAddr->richType = u64T;
                        ztvAddr->symbolName = abi_.mangleVtableSymbol(sd->qualifiedName);
                        auto vptrAdd = std::make_unique<HIRBinaryExpr>();
                        vptrAdd->type = TypeKind::Int64;
                        vptrAdd->richType = u64T;
                        vptrAdd->op = BinaryOp::Add;
                        vptrAdd->lhs = std::move(ztvAddr);
                        vptrAdd->rhs = makeU64(vtblInfo.primaryAddrPoint);
                        auto stV = std::make_unique<HIRStoreMemExpr>();
                        stV->type = TypeKind::Int64;
                        stV->richType = u64T;
                        stV->address = std::move(selfRef);
                        stV->value = std::move(vptrAdd);
                        stV->sizeBytes = 8u;
                        auto vs = std::make_unique<HIRExprStmt>();
                        vs->expr = std::move(stV);
                        seq->stmts.push_back(std::move(vs));
                    } else if (sd != nullptr && !ne->args.empty()) {
                        auto makePtrRef = [&]() {
                            auto p = std::make_unique<HIRLocalRef>();
                            p->type = TypeKind::Int64;
                            p->richType = ne->richType;
                            p->localIndex = ptrSlot;
                            return p;
                        };
                        if (ne->args.size() == 1u && ne->args[0] != nullptr
                            && ne->args[0]->richType.base == BaseTypeKind::Struct
                            && !ne->args[0]->richType.isPointer()
                            && ne->args[0]->richType.structName == sd->qualifiedName) {
                            // [ISO/IEC 14882:2024 §11.4.5.3] Trivial implicit copy/move construction in new-expression.
                            emitCopyBytes(makePtrRef(), lowerStructAddr(ne->args[0]), elemSz, seq->stmts);
                        } else {
                            // [ISO/IEC 14882:2024 §9.4.1 / §7.6.2.8] C++20 parenthesized aggregate initialization in new-expression.
                            emitZeroBytes(makePtrRef(), elemSz, seq->stmts);
                            const size_t initCount = std::min(ne->args.size(), sd->fields.size());
                            for (size_t fi = 0; fi < initCount; ++fi) {
                                if (ne->args[fi] == nullptr) {
                                    continue;
                                }
                                std::unique_ptr<HIRExpr> dst = makePtrRef();
                                if (sd->fields[fi].offsetBytes > 0) {
                                    auto add = std::make_unique<HIRBinaryExpr>();
                                    add->type = TypeKind::Int64;
                                    add->richType = u64T;
                                    add->op = BinaryOp::Add;
                                    add->lhs = std::move(dst);
                                    add->rhs = makeU64(sd->fields[fi].offsetBytes);
                                    dst = std::move(add);
                                }
                                if (sd->fields[fi].type.base == BaseTypeKind::Struct
                                    && !sd->fields[fi].type.isPointer() && !sd->fields[fi].type.isReference
                                    && ne->args[fi]->richType.base == BaseTypeKind::Struct
                                    && !ne->args[fi]->richType.isPointer()) {
                                    emitCopyBytes(std::move(dst), lowerStructAddr(ne->args[fi]), sizeOfType(sd->fields[fi].type), seq->stmts);
                                } else {
                                    auto st = std::make_unique<HIRStoreMemExpr>();
                                    st->type = sd->fields[fi].type.toTypeKind();
                                    st->richType = sd->fields[fi].type;
                                    st->address = std::move(dst);
                                    st->value = wrapImplicitCast(lowerExpr(ne->args[fi]), sd->fields[fi].type);
                                    st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, sd->fields[fi].type.scalarSizeBytes())));
                                    auto es = std::make_unique<HIRExprStmt>();
                                    es->expr = std::move(st);
                                    seq->stmts.push_back(std::move(es));
                                }
                            }
                        }
                    }
                } else if (ne->args.size() == 1u) {
                    auto selfRef = std::make_unique<HIRLocalRef>();
                    selfRef->type = TypeKind::Int64;
                    selfRef->richType = ne->richType;
                    selfRef->localIndex = ptrSlot;
                    auto st = std::make_unique<HIRStoreMemExpr>();
                    st->type = ne->allocType.toTypeKind();
                    st->richType = ne->allocType;
                    st->address = std::move(selfRef);
                    st->value = wrapImplicitCast(lowerExpr(ne->args[0]), ne->allocType);
                    st->sizeBytes = static_cast<uint8_t>(elemSz > 8 ? 8 : elemSz);
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(st);
                    seq->stmts.push_back(std::move(es));
                }

                auto resRef = std::make_unique<HIRLocalRef>();
                resRef->type = TypeKind::Int64;
                resRef->richType = ne->richType;
                resRef->localIndex = ptrSlot;
                seq->result = std::move(resRef);
                return seq;
            }
            if (const auto* de = dynamic_cast<const DeleteExpr*>(expr)) {
                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = TypeKind::Void;
                seq->richType = Type::fromTypeKind(TypeKind::Void);

                Type ptrT = de->operand->richType;
                ptrT.isReference = false;
                Type pointee = ptrT;
                if (pointee.pointerDepth > 0) {
                    --pointee.pointerDepth;
                }
                const uint32_t ptrSlot = declareLocal("__del_ptr_" + std::to_string(func_.localTypes.size()), ptrT);
                auto ptrDecl = std::make_unique<HIRVarDeclStmt>();
                ptrDecl->localIndex = ptrSlot;
                ptrDecl->type = TypeKind::Int64;
                ptrDecl->richType = ptrT;
                ptrDecl->initializer = lowerExpr(de->operand);
                seq->stmts.push_back(std::move(ptrDecl));

                bool usedDeletingDtor = false;
                uint64_t delAlign = pointee.scalarAlignBytes();
                if (pointee.base == BaseTypeKind::Struct && !pointee.isPointer()) {
                    const StructDecl* sd = findStructDecl(tu_, pointee.structName);
                    if (sd != nullptr && sd->alignBytes > delAlign) {
                        delAlign = sd->alignBytes;
                    }
                    // [ISO/IEC 14882:2024 §7.6.2.9/9] Destroying operator delete skips destructor and global delete.
                    if (!de->isArray && sd != nullptr) {
                        for (const FunctionDecl* m : sd->methods) {
                            if (m != nullptr && m->name == "operator delete" && m->params.size() == 2u
                                && m->params[1].richType.structName.find("destroying_delete_t") != std::string::npos) {
                                auto pCond = std::make_unique<HIRLocalRef>();
                                pCond->type = TypeKind::Int64;
                                pCond->richType = ptrT;
                                pCond->localIndex = ptrSlot;
                                auto zero = std::make_unique<HIRIntConst>();
                                zero->type = TypeKind::Int64;
                                zero->richType = ptrT;
                                zero->value = 0;
                                auto neZero = std::make_unique<HIRBinaryExpr>();
                                neZero->type = TypeKind::Bool;
                                neZero->richType = Type::fromTypeKind(TypeKind::Bool);
                                neZero->op = BinaryOp::Ne;
                                neZero->lhs = std::move(pCond);
                                neZero->rhs = std::move(zero);
                                auto ifNonNull = std::make_unique<HIRIfStmt>();
                                ifNonNull->condition = std::move(neZero);
                                auto dcall = std::make_unique<HIRCallExpr>();
                                dcall->type = TypeKind::Void;
                                dcall->richType = Type::fromTypeKind(TypeKind::Void);
                                dcall->calleeSymbol = abi_.mangleItaniumSymbol(*m);
                                auto pArg = std::make_unique<HIRLocalRef>();
                                pArg->type = TypeKind::Int64;
                                pArg->richType = ptrT;
                                pArg->localIndex = ptrSlot;
                                if (!m->isStatic) {
                                    dcall->args.push_back(std::move(pArg));
                                    auto pArg2 = std::make_unique<HIRLocalRef>();
                                    pArg2->type = TypeKind::Int64;
                                    pArg2->richType = ptrT;
                                    pArg2->localIndex = ptrSlot;
                                    dcall->args.push_back(std::move(pArg2));
                                } else {
                                    dcall->args.push_back(std::move(pArg));
                                }
                                auto tagZero = std::make_unique<HIRIntConst>();
                                tagZero->type = TypeKind::Int64;
                                tagZero->richType.base = BaseTypeKind::UInt64;
                                tagZero->value = 0;
                                dcall->args.push_back(std::move(tagZero));
                                auto ds = std::make_unique<HIRExprStmt>();
                                ds->expr = std::move(dcall);
                                ifNonNull->thenStmts.push_back(std::move(ds));
                                seq->stmts.push_back(std::move(ifNonNull));
                                usedDeletingDtor = true;
                                break;
                            }
                        }
                    }
                    if (!usedDeletingDtor && sd != nullptr && sd->destructor != nullptr) {
                        auto pCond = std::make_unique<HIRLocalRef>();
                        pCond->type = TypeKind::Int64;
                        pCond->richType = ptrT;
                        pCond->localIndex = ptrSlot;
                        auto zero = std::make_unique<HIRIntConst>();
                        zero->type = TypeKind::Int64;
                        zero->richType = ptrT;
                        zero->value = 0;
                        auto neZero = std::make_unique<HIRBinaryExpr>();
                        neZero->type = TypeKind::Bool;
                        neZero->richType = Type::fromTypeKind(TypeKind::Bool);
                        neZero->op = BinaryOp::Ne;
                        neZero->lhs = std::move(pCond);
                        neZero->rhs = std::move(zero);

                        auto ifNonNull = std::make_unique<HIRIfStmt>();
                        ifNonNull->condition = std::move(neZero);

                        if (!de->isArray) {
                            if (sd->destructor->isVirtual && sd->destructor->vtableSlot >= 0) {
                                // [Itanium C++ ABI §2.5.2] Virtual deleting destructor D0 sits at vtableSlot + 1.
                                const int32_t d0Slot = sd->destructor->vtableSlot + 1;
                                auto p1 = std::make_unique<HIRLocalRef>();
                                p1->type = TypeKind::Int64;
                                p1->richType = ptrT;
                                p1->localIndex = ptrSlot;
                                auto vtblPtr = std::make_unique<HIRLoadMemExpr>();
                                vtblPtr->type = TypeKind::Int64;
                                vtblPtr->richType.base = BaseTypeKind::UInt64;
                                vtblPtr->address = std::move(p1);
                                vtblPtr->sizeBytes = 8u;
                                vtblPtr->isSigned = false;
                                std::unique_ptr<HIRExpr> slotAddr = std::move(vtblPtr);
                                if (d0Slot > 0) {
                                    auto off = std::make_unique<HIRIntConst>();
                                    off->type = TypeKind::Int64;
                                    off->richType.base = BaseTypeKind::UInt64;
                                    off->value = static_cast<int64_t>(d0Slot * 8);
                                    auto add = std::make_unique<HIRBinaryExpr>();
                                    add->type = TypeKind::Int64;
                                    add->richType.base = BaseTypeKind::UInt64;
                                    add->op = BinaryOp::Add;
                                    add->lhs = std::move(slotAddr);
                                    add->rhs = std::move(off);
                                    slotAddr = std::move(add);
                                }
                                auto fnPtr = std::make_unique<HIRLoadMemExpr>();
                                fnPtr->type = TypeKind::Int64;
                                fnPtr->richType.base = BaseTypeKind::UInt64;
                                fnPtr->address = std::move(slotAddr);
                                fnPtr->sizeBytes = 8u;
                                fnPtr->isSigned = false;

                                auto icall = std::make_unique<HIRCallIndirectExpr>();
                                icall->type = TypeKind::Void;
                                icall->richType = Type::fromTypeKind(TypeKind::Void);
                                icall->calleeAddr = std::move(fnPtr);
                                auto p2 = std::make_unique<HIRLocalRef>();
                                p2->type = TypeKind::Int64;
                                p2->richType = ptrT;
                                p2->localIndex = ptrSlot;
                                icall->args.push_back(std::move(p2));
                                auto ds = std::make_unique<HIRExprStmt>();
                                ds->expr = std::move(icall);
                                ifNonNull->thenStmts.push_back(std::move(ds));
                                usedDeletingDtor = true;
                            } else {
                                auto dcall = std::make_unique<HIRCallExpr>();
                                dcall->type = TypeKind::Void;
                                dcall->richType = Type::fromTypeKind(TypeKind::Void);
                                dcall->calleeSymbol = abi_.mangleItaniumSymbol(*sd->destructor);
                                auto pArg = std::make_unique<HIRLocalRef>();
                                pArg->type = TypeKind::Int64;
                                pArg->richType = ptrT;
                                pArg->localIndex = ptrSlot;
                                dcall->args.push_back(std::move(pArg));
                                auto ds = std::make_unique<HIRExprStmt>();
                                ds->expr = std::move(dcall);
                                ifNonNull->thenStmts.push_back(std::move(ds));
                            }
                        } else {
                            Type u64T { };
                            u64T.base = BaseTypeKind::UInt64;
                            const uint64_t elemSz = sd->sizeBytes == 0 ? 1u : sd->sizeBytes;
                            auto pHdr = std::make_unique<HIRLocalRef>();
                            pHdr->type = TypeKind::Int64;
                            pHdr->richType = ptrT;
                            pHdr->localIndex = ptrSlot;
                            auto sub16 = std::make_unique<HIRIntConst>();
                            sub16->type = TypeKind::Int64;
                            sub16->richType = u64T;
                            sub16->value = 16;
                            auto hdrAddr = std::make_unique<HIRBinaryExpr>();
                            hdrAddr->type = TypeKind::Int64;
                            hdrAddr->richType = u64T;
                            hdrAddr->op = BinaryOp::Sub;
                            hdrAddr->lhs = std::move(pHdr);
                            hdrAddr->rhs = std::move(sub16);
                            auto loadCnt = std::make_unique<HIRLoadMemExpr>();
                            loadCnt->type = TypeKind::Int64;
                            loadCnt->richType = u64T;
                            loadCnt->address = std::move(hdrAddr);
                            loadCnt->sizeBytes = 8u;
                            loadCnt->isSigned = false;

                            const uint32_t idxSlot = declareLocal("__del_i_" + std::to_string(func_.localTypes.size()), u64T);
                            auto idxDecl = std::make_unique<HIRVarDeclStmt>();
                            idxDecl->localIndex = idxSlot;
                            idxDecl->type = TypeKind::Int64;
                            idxDecl->richType = u64T;
                            idxDecl->initializer = std::move(loadCnt);
                            ifNonNull->thenStmts.push_back(std::move(idxDecl));

                            auto ws = std::make_unique<HIRWhileStmt>();
                            auto iRefC = std::make_unique<HIRLocalRef>();
                            iRefC->type = TypeKind::Int64;
                            iRefC->richType = u64T;
                            iRefC->localIndex = idxSlot;
                            auto zC = std::make_unique<HIRIntConst>();
                            zC->type = TypeKind::Int64;
                            zC->richType = u64T;
                            zC->value = 0;
                            auto gtZero = std::make_unique<HIRBinaryExpr>();
                            gtZero->type = TypeKind::Bool;
                            gtZero->richType = Type::fromTypeKind(TypeKind::Bool);
                            gtZero->op = BinaryOp::Gt;
                            gtZero->lhs = std::move(iRefC);
                            gtZero->rhs = std::move(zC);
                            ws->condition = std::move(gtZero);

                            auto iRefDec = std::make_unique<HIRLocalRef>();
                            iRefDec->type = TypeKind::Int64;
                            iRefDec->richType = u64T;
                            iRefDec->localIndex = idxSlot;
                            auto oneC = std::make_unique<HIRIntConst>();
                            oneC->type = TypeKind::Int64;
                            oneC->richType = u64T;
                            oneC->value = 1;
                            auto iMinus1 = std::make_unique<HIRBinaryExpr>();
                            iMinus1->type = TypeKind::Int64;
                            iMinus1->richType = u64T;
                            iMinus1->op = BinaryOp::Sub;
                            iMinus1->lhs = std::move(iRefDec);
                            iMinus1->rhs = std::move(oneC);
                            auto iAssign = std::make_unique<HIRAssignExpr>();
                            iAssign->type = TypeKind::Int64;
                            iAssign->richType = u64T;
                            iAssign->localIndex = idxSlot;
                            iAssign->value = std::move(iMinus1);
                            auto decS = std::make_unique<HIRExprStmt>();
                            decS->expr = std::move(iAssign);
                            ws->body.push_back(std::move(decS));

                            auto pRefB = std::make_unique<HIRLocalRef>();
                            pRefB->type = TypeKind::Int64;
                            pRefB->richType = ptrT;
                            pRefB->localIndex = ptrSlot;
                            auto iRefB = std::make_unique<HIRLocalRef>();
                            iRefB->type = TypeKind::Int64;
                            iRefB->richType = u64T;
                            iRefB->localIndex = idxSlot;
                            auto szC = std::make_unique<HIRIntConst>();
                            szC->type = TypeKind::Int64;
                            szC->richType = u64T;
                            szC->value = static_cast<int64_t>(elemSz);
                            auto offMul = std::make_unique<HIRBinaryExpr>();
                            offMul->type = TypeKind::Int64;
                            offMul->richType = u64T;
                            offMul->op = BinaryOp::Mul;
                            offMul->lhs = std::move(iRefB);
                            offMul->rhs = std::move(szC);
                            auto elemAddr = std::make_unique<HIRBinaryExpr>();
                            elemAddr->type = TypeKind::Int64;
                            elemAddr->richType = ptrT;
                            elemAddr->op = BinaryOp::Add;
                            elemAddr->lhs = std::move(pRefB);
                            elemAddr->rhs = std::move(offMul);

                            auto dcall = std::make_unique<HIRCallExpr>();
                            dcall->type = TypeKind::Void;
                            dcall->richType = Type::fromTypeKind(TypeKind::Void);
                            dcall->calleeSymbol = abi_.mangleItaniumSymbol(*sd->destructor);
                            dcall->args.push_back(std::move(elemAddr));
                            auto ds = std::make_unique<HIRExprStmt>();
                            ds->expr = std::move(dcall);
                            ws->body.push_back(std::move(ds));

                            ifNonNull->thenStmts.push_back(std::move(ws));
                        }
                        seq->stmts.push_back(std::move(ifNonNull));
                    }
                }
                if (!usedDeletingDtor) {
                    auto pFreeCond = std::make_unique<HIRLocalRef>();
                    pFreeCond->type = TypeKind::Int64;
                    pFreeCond->richType = ptrT;
                    pFreeCond->localIndex = ptrSlot;
                    auto zeroFree = std::make_unique<HIRIntConst>();
                    zeroFree->type = TypeKind::Int64;
                    zeroFree->richType = ptrT;
                    zeroFree->value = 0;
                    auto neZeroFree = std::make_unique<HIRBinaryExpr>();
                    neZeroFree->type = TypeKind::Bool;
                    neZeroFree->richType = Type::fromTypeKind(TypeKind::Bool);
                    neZeroFree->op = BinaryOp::Ne;
                    neZeroFree->lhs = std::move(pFreeCond);
                    neZeroFree->rhs = std::move(zeroFree);

                    auto ifFree = std::make_unique<HIRIfStmt>();
                    ifFree->condition = std::move(neZeroFree);

                    auto pFreeArg = std::make_unique<HIRLocalRef>();
                    pFreeArg->type = TypeKind::Int64;
                    pFreeArg->richType = ptrT;
                    pFreeArg->localIndex = ptrSlot;
                    std::unique_ptr<HIRExpr> rawFreePtr = std::move(pFreeArg);
                    const bool useAlignedFree = (delAlign > 16u);
                    const uint64_t delCookieSz = useAlignedFree ? delAlign : 16u;
                    if (de->isArray) {
                        Type u64T { };
                        u64T.base = BaseTypeKind::UInt64;
                        auto subCookieFree = std::make_unique<HIRIntConst>();
                        subCookieFree->type = TypeKind::Int64;
                        subCookieFree->richType = u64T;
                        subCookieFree->value = static_cast<int64_t>(delCookieSz);
                        auto baseAddr = std::make_unique<HIRBinaryExpr>();
                        baseAddr->type = TypeKind::Int64;
                        baseAddr->richType = ptrT;
                        baseAddr->op = BinaryOp::Sub;
                        baseAddr->lhs = std::move(rawFreePtr);
                        baseAddr->rhs = std::move(subCookieFree);
                        rawFreePtr = std::move(baseAddr);
                    }
                    auto freeCall = std::make_unique<HIRCallExpr>();
                    freeCall->type = TypeKind::Void;
                    freeCall->richType = Type::fromTypeKind(TypeKind::Void);
                    if (useAlignedFree) {
                        freeCall->calleeSymbol = de->isArray ? "_ZdaPvSt11align_val_t" : "_ZdlPvSt11align_val_t";
                        freeCall->args.push_back(std::move(rawFreePtr));
                        auto alArg = std::make_unique<HIRIntConst>();
                        alArg->type = TypeKind::Int64;
                        alArg->richType.base = BaseTypeKind::UInt64;
                        alArg->value = static_cast<int64_t>(delAlign);
                        freeCall->args.push_back(std::move(alArg));
                    } else {
                        freeCall->calleeSymbol = de->isArray ? "_ZdaPv" : "_ZdlPv";
                        freeCall->args.push_back(std::move(rawFreePtr));
                    }
                    auto freeStmt = std::make_unique<HIRExprStmt>();
                    freeStmt->expr = std::move(freeCall);
                    ifFree->thenStmts.push_back(std::move(freeStmt));
                    seq->stmts.push_back(std::move(ifFree));
                }
                auto zRet = std::make_unique<HIRIntConst>();
                zRet->type = TypeKind::Int64;
                zRet->richType.base = BaseTypeKind::UInt64;
                zRet->value = 0;
                seq->result = std::move(zRet);
                return seq;
            }
            if (const auto* ad = dynamic_cast<const AutoDecayExpr*>(expr)) {
                return lowerExpr(ad->operand);
            }
            if (const auto* rq = dynamic_cast<const RequiresExpr*>(expr)) {
                auto b = std::make_unique<HIRBoolConst>();
                b->type = TypeKind::Bool;
                b->richType = Type::fromTypeKind(TypeKind::Bool);
                b->value = rq->cachedResult;
                return b;
            }
            if (const auto* init = dynamic_cast<const InitListExpr*>(expr)) {
                if (init->richType.base == BaseTypeKind::Struct && !init->richType.isPointer() && !init->richType.isReference) {
                    const StructDecl* sd = findStructDecl(tu_, init->richType.structName);
                    const uint32_t tmpSlot = declareLocal("__init_struct_" + std::to_string(func_.localTypes.size()), init->richType);
                    registerTempDestructorIfExtended(tmpSlot, init->richType);
                    auto decl = std::make_unique<HIRVarDeclStmt>();
                    decl->localIndex = tmpSlot;
                    decl->type = TypeKind::Int64;
                    decl->richType = init->richType;
                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = TypeKind::Int64;
                    seq->richType.base = BaseTypeKind::UInt64;
                    seq->stmts.push_back(std::move(decl));
                    if (sd != nullptr) {
                        // [ISO/IEC 14882:2024 §9.4.2] Zero-initialize aggregate storage before element stores.
                        auto zeroBase = std::make_unique<HIRAddrOfLocalExpr>();
                        zeroBase->type = TypeKind::Int64;
                        zeroBase->richType.base = BaseTypeKind::UInt64;
                        zeroBase->localIndex = tmpSlot;
                        emitZeroBytes(std::move(zeroBase), sizeOfType(init->richType), seq->stmts);
                        std::unordered_set<size_t> initializedFields;
                        for (size_t i = 0; i < init->elements.size(); ++i) {
                            const StructField* fPtr = nullptr;
                            size_t fi = 0u;
                            if (i < init->designators.size() && !init->designators[i].empty()) {
                                for (size_t k = 0; k < sd->fields.size(); ++k) {
                                    if (sd->fields[k].name == init->designators[i]) {
                                        fPtr = &sd->fields[k];
                                        fi = k;
                                        break;
                                    }
                                }
                            } else if (i < sd->fields.size()) {
                                fPtr = &sd->fields[i];
                                fi = i;
                            }
                            if (fPtr == nullptr) {
                                continue;
                            }
                            initializedFields.insert(fi);
                            const StructField& f = *fPtr;
                            auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                            dstAddr->type = TypeKind::Int64;
                            dstAddr->richType.base = BaseTypeKind::UInt64;
                            dstAddr->localIndex = tmpSlot;
                            if (f.type.isArray()) {
                                Type elemT = f.type;
                                elemT.arrayLength = 0;
                                const uint64_t elemSz = std::max<uint64_t>(1u, sizeOfType(elemT));
                                if (const auto* subIl = dynamic_cast<const InitListExpr*>(init->elements[i])) {
                                    for (size_t ai = 0; ai < subIl->elements.size() && ai < f.type.arrayLength; ++ai) {
                                        if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                                            emitCopyBytes(
                                                makeElemPtr(tmpSlot, f.offsetBytes + ai * elemSz),
                                                lowerStructAddr(subIl->elements[ai]),
                                                elemSz,
                                                seq->stmts);
                                            continue;
                                        }
                                        auto st = std::make_unique<HIRStoreMemExpr>();
                                        st->type = elemT.toTypeKind();
                                        st->richType = elemT;
                                        st->address = adjustPtrStatic(makeElemPtr(tmpSlot, f.offsetBytes + ai * elemSz), 0, false);
                                        st->value = wrapImplicitCast(lowerExpr(subIl->elements[ai]), elemT);
                                        st->sizeBytes = static_cast<uint8_t>(elemSz > 8 ? 8 : elemSz);
                                        auto es = std::make_unique<HIRExprStmt>();
                                        es->expr = std::move(st);
                                        seq->stmts.push_back(std::move(es));
                                    }
                                }
                            } else if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer() && !f.type.isReference
                                && findStructDecl(tu_, f.type.structName) != nullptr
                                && init->elements[i] != nullptr
                                && init->elements[i]->richType.base == BaseTypeKind::Struct
                                && !init->elements[i]->richType.isPointer()) {
                                emitCopyBytes(
                                    adjustPtrStatic(std::move(dstAddr), static_cast<int64_t>(f.offsetBytes), false),
                                    lowerStructAddr(init->elements[i]),
                                    sizeOfType(f.type),
                                    seq->stmts);
                            } else {
                                auto st = std::make_unique<HIRStoreMemExpr>();
                                st->type = f.type.toTypeKind();
                                st->richType = f.type;
                                st->address = adjustPtrStatic(std::move(dstAddr), static_cast<int64_t>(f.offsetBytes), false);
                                st->value = wrapImplicitCast(lowerExpr(init->elements[i]), f.type);
                                st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, f.type.scalarSizeBytes())));
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(st);
                                seq->stmts.push_back(std::move(es));
                            }
                        }
                        emitStructDefaultMemberInits(sd, tmpSlot, 0u, initializedFields, true, seq->stmts);
                    }
                    auto outAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    outAddr->type = TypeKind::Int64;
                    outAddr->richType.base = BaseTypeKind::UInt64;
                    outAddr->localIndex = tmpSlot;
                    seq->result = std::move(outAddr);
                    return seq;
                }
                if (init->elements.size() == 1) {
                    return lowerExpr(init->elements[0]);
                }
                auto z = std::make_unique<HIRIntConst>();
                z->type = init->inferredType == TypeKind::Void ? TypeKind::Int64 : init->inferredType;
                z->richType = init->richType;
                z->value = 0;
                return z;
            }
            if (const auto* lam = dynamic_cast<const LambdaExpr*>(expr)) {
                const uint32_t tmpSlot = declareLocal(
                    "__lambda_tmp_" + std::to_string(func_.localTypes.size()),
                    lam->richType);
                auto decl = std::make_unique<HIRVarDeclStmt>();
                decl->localIndex = tmpSlot;
                decl->type = lam->inferredType;
                decl->richType = lam->richType;

                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = lam->inferredType;
                seq->richType = lam->richType;
                seq->stmts.push_back(std::move(decl));
                emitLambdaCaptures(lam, tmpSlot, seq->stmts);

                auto addr = std::make_unique<HIRAddrOfLocalExpr>();
                addr->type = TypeKind::Int64;
                addr->richType.base = BaseTypeKind::UInt64;
                addr->localIndex = tmpSlot;
                seq->result = std::move(addr);
                return seq;
            }
            if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
                // [ISO/IEC 14882:2024 §11.9.3] Claim destination address before lowering nested args.
                std::unique_ptr<HIRExpr> outerDest = std::move(directStructDest_);
                if (call->hasConstevalValue) {
                    auto c = std::make_unique<HIRIntConst>();
                    c->type = call->inferredType;
                    c->richType = call->richType;
                    c->value = call->constevalValue;
                    return c;
                }
                if (call->hasConstevalFloat) {
                    auto fc = std::make_unique<HIRFloatConst>();
                    fc->type = call->inferredType;
                    fc->richType = call->richType;
                    fc->value = call->constevalFloat;
                    fc->isFloat32 = (call->richType.base == BaseTypeKind::Float32);
                    return fc;
                }
                const std::string& targetName = !call->resolvedCallee.empty() ? call->resolvedCallee : call->callee;
                if (targetName == "__pseudo_dtor") {
                    auto u = std::make_unique<HIRIntConst>();
                    u->type = TypeKind::Void;
                    u->richType = Type::fromTypeKind(TypeKind::Void);
                    u->value = 0;
                    return u;
                }
                if (targetName == "__functional_cast") {
                    if (call->args.empty()) {
                        if (call->richType.isFloatingPoint()) {
                            auto fc = std::make_unique<HIRFloatConst>();
                            fc->type = call->inferredType;
                            fc->richType = call->richType;
                            fc->value = 0.0;
                            fc->isFloat32 = (call->richType.base == BaseTypeKind::Float32);
                            return fc;
                        }
                        if (call->richType.base == BaseTypeKind::Bool) {
                            auto bc = std::make_unique<HIRBoolConst>();
                            bc->type = TypeKind::Bool;
                            bc->richType = call->richType;
                            bc->value = false;
                            return bc;
                        }
                        auto ic = std::make_unique<HIRIntConst>();
                        ic->type = call->inferredType;
                        ic->richType = call->richType;
                        ic->value = 0;
                        return ic;
                    }
                    return wrapImplicitCast(lowerExpr(call->args[0]), call->richType);
                }
                if (targetName == "__centurion_fp_call" && call->calleeExpr != nullptr) {
                    if (const auto* pmfBin = dynamic_cast<const BinaryExpr*>(call->calleeExpr);
                        pmfBin != nullptr && (pmfBin->op == BinaryOp::DotStar || pmfBin->op == BinaryOp::ArrowStar)
                        && pmfBin->resolvedDecl == nullptr) {
                        // [ISO/IEC 14882:2024 §7.6.4] Sequence object before PMF expression, then pass object as implicit this.
                        Type u64T { };
                        u64T.base = BaseTypeKind::UInt64;
                        const uint32_t objSlot = declareLocal("__pmf_obj_" + std::to_string(func_.localTypes.size()), u64T);
                        const uint32_t fnSlot = declareLocal("__pmf_fn_" + std::to_string(func_.localTypes.size()), u64T);
                        auto seq = std::make_unique<HIRSeqExpr>();
                        seq->type = call->inferredType;
                        seq->richType = call->richType;
                        auto saveObj = std::make_unique<HIRVarDeclStmt>();
                        saveObj->type = TypeKind::Int64;
                        saveObj->richType = u64T;
                        saveObj->localIndex = objSlot;
                        saveObj->initializer = (pmfBin->op == BinaryOp::DotStar)
                            ? lowerLValueAddr(pmfBin->lhs)
                            : lowerExpr(pmfBin->lhs);
                        seq->stmts.push_back(std::move(saveObj));
                        auto saveFn = std::make_unique<HIRVarDeclStmt>();
                        saveFn->type = TypeKind::Int64;
                        saveFn->richType = u64T;
                        saveFn->localIndex = fnSlot;
                        saveFn->initializer = lowerExpr(pmfBin->rhs);
                        seq->stmts.push_back(std::move(saveFn));

                        auto icall = std::make_unique<HIRCallIndirectExpr>();
                        icall->type = call->inferredType;
                        icall->richType = call->richType;
                        auto fnRef = std::make_unique<HIRLocalRef>();
                        fnRef->type = TypeKind::Int64;
                        fnRef->richType = u64T;
                        fnRef->localIndex = fnSlot;
                        icall->calleeAddr = std::move(fnRef);

                        auto objRef = std::make_unique<HIRLocalRef>();
                        objRef->type = TypeKind::Int64;
                        objRef->richType = u64T;
                        objRef->localIndex = objSlot;
                        icall->args.push_back(std::move(objRef));
                        icall->callArgABIs.push_back(SysVParamABI { });

                        std::vector<QualType> paramQts;
                        if (tu_.typeSystem != nullptr && pmfBin->rhs->richType.canonicalType.isValid()) {
                            const auto& ts = *tu_.typeSystem;
                            QualType fnQt = pmfBin->rhs->richType.canonicalType;
                            if (ts.kindOf(fnQt) == TypeNodeKind::MemberPointer && ts.nodeOf(fnQt.id).memberType.isValid()) {
                                fnQt = ts.nodeOf(fnQt.id).memberType;
                            }
                            if (fnQt.isValid() && ts.kindOf(fnQt) == TypeNodeKind::Function) {
                                paramQts = ts.nodeOf(fnQt.id).paramTypes;
                            }
                        }
                        for (size_t i = 0; i < call->args.size(); ++i) {
                            if (i < paramQts.size() && paramQts[i].isValid()) {
                                const Type paramT = tu_.typeSystem->toLegacyType(paramQts[i]);
                                icall->args.push_back(lowerArgForParam(call->args[i], paramT));
                                icall->callArgABIs.push_back(abi_.classifySysVType(paramT, &tu_));
                            } else {
                                icall->args.push_back(lowerExpr(call->args[i]));
                                icall->callArgABIs.push_back(abi_.classifySysVType(call->args[i]->richType, &tu_));
                            }
                        }
                        seq->result = std::move(icall);
                        return seq;
                    }
                    auto icall = std::make_unique<HIRCallIndirectExpr>();
                    icall->type = call->inferredType;
                    icall->richType = call->richType;
                    icall->calleeAddr = lowerExpr(call->calleeExpr);
                    std::vector<QualType> paramQts;
                    if (tu_.typeSystem != nullptr && call->calleeExpr->richType.canonicalType.isValid()) {
                        const auto& ts = *tu_.typeSystem;
                        QualType fnQt = call->calleeExpr->richType.canonicalType;
                        if (ts.kindOf(fnQt) == TypeNodeKind::LValueRef || ts.kindOf(fnQt) == TypeNodeKind::RValueRef) {
                            fnQt = ts.nodeOf(fnQt.id).pointee;
                        }
                        if (ts.kindOf(fnQt) == TypeNodeKind::Pointer && ts.nodeOf(fnQt.id).pointee.isValid()) {
                            fnQt = ts.nodeOf(fnQt.id).pointee;
                        }
                        if (fnQt.isValid() && ts.kindOf(fnQt) == TypeNodeKind::Function) {
                            paramQts = ts.nodeOf(fnQt.id).paramTypes;
                        }
                    }
                    for (size_t i = 0; i < call->args.size(); ++i) {
                        if (i < paramQts.size() && paramQts[i].isValid()) {
                            // [ISO/IEC 14882:2024 §7.6.1.3] Lower indirect call arguments against the function pointer parameter types.
                            const Type paramT = tu_.typeSystem->toLegacyType(paramQts[i]);
                            icall->args.push_back(lowerArgForParam(call->args[i], paramT));
                            icall->callArgABIs.push_back(abi_.classifySysVType(paramT, &tu_));
                        } else {
                            icall->args.push_back(lowerExpr(call->args[i]));
                            icall->callArgABIs.push_back(abi_.classifySysVType(call->args[i]->richType, &tu_));
                        }
                    }
                    const SysVParamABI retParamABI = abi_.classifySysVType(call->richType, &tu_);
                    icall->callReturnABI.isAggregate = retParamABI.isAggregate;
                    icall->callReturnABI.isMemory = retParamABI.isMemory;
                    icall->callReturnABI.isNonTrivialForCalls = retParamABI.isNonTrivialForCalls;
                    icall->callReturnABI.sizeBytes = retParamABI.sizeBytes;
                    icall->callReturnABI.alignBytes = retParamABI.alignBytes;
                    icall->callReturnABI.eightbyteCount = retParamABI.eightbyteCount;
                    icall->callReturnABI.eightbytes[0] = retParamABI.eightbytes[0];
                    icall->callReturnABI.eightbytes[1] = retParamABI.eightbytes[1];
                    icall->callHasSret = retParamABI.isAggregate && retParamABI.isMemory;
                    return icall;
                }
                if (targetName == "__centurion_coro_call" && call->args.size() == 2) {
                    auto icall = std::make_unique<HIRCallIndirectExpr>();
                    icall->type = TypeKind::Void;
                    icall->richType = Type::fromTypeKind(TypeKind::Void);
                    icall->calleeAddr = lowerExpr(call->args[0]);
                    icall->args.push_back(lowerExpr(call->args[1]));
                    return icall;
                }
                if (targetName == "__builtin_huge_val" || targetName == "__builtin_inf"
                    || targetName == "__builtin_huge_vall" || targetName == "__builtin_infl"
                    || targetName == "__builtin_huge_valf" || targetName == "__builtin_inff") {
                    auto fc = std::make_unique<HIRFloatConst>();
                    const bool isF32 = (targetName == "__builtin_huge_valf" || targetName == "__builtin_inff");
                    fc->type = isF32 ? TypeKind::Float32 : TypeKind::Float64;
                    fc->richType = Type::fromTypeKind(fc->type);
                    fc->value = std::numeric_limits<double>::infinity();
                    fc->isFloat32 = isF32;
                    return fc;
                }
                if (targetName == "__builtin_nan" || targetName == "__builtin_nanl"
                    || targetName == "__builtin_nanf") {
                    auto fc = std::make_unique<HIRFloatConst>();
                    const bool isF32 = (targetName == "__builtin_nanf");
                    fc->type = isF32 ? TypeKind::Float32 : TypeKind::Float64;
                    fc->richType = Type::fromTypeKind(fc->type);
                    fc->value = std::numeric_limits<double>::quiet_NaN();
                    fc->isFloat32 = isF32;
                    return fc;
                }
                if (targetName == "__builtin_isnan" && call->args.size() == 1) {
                    auto b = std::make_unique<HIRBinaryExpr>();
                    b->type = TypeKind::Int32;
                    b->richType = Type::fromTypeKind(TypeKind::Int32);
                    b->op = BinaryOp::Ne;
                    b->lhs = lowerExpr(call->args[0]);
                    b->rhs = lowerExpr(call->args[0]);
                    return b;
                }
                if (targetName == "__builtin_isfinite" && call->args.size() == 1) {
                    auto diff = std::make_unique<HIRBinaryExpr>();
                    diff->type = call->args[0]->inferredType;
                    diff->richType = call->args[0]->richType;
                    diff->op = BinaryOp::Sub;
                    diff->lhs = lowerExpr(call->args[0]);
                    diff->rhs = lowerExpr(call->args[0]);
                    auto z = std::make_unique<HIRFloatConst>();
                    z->type = diff->type;
                    z->richType = diff->richType;
                    z->value = 0.0;
                    z->isFloat32 = (diff->richType.base == BaseTypeKind::Float32);
                    auto b = std::make_unique<HIRBinaryExpr>();
                    b->type = TypeKind::Int32;
                    b->richType = Type::fromTypeKind(TypeKind::Int32);
                    b->op = BinaryOp::Eq;
                    b->lhs = std::move(diff);
                    b->rhs = std::move(z);
                    return b;
                }
                if (targetName == "__builtin_unreachable" || targetName == "__builtin_assume") {
                    auto u = std::make_unique<HIRIntConst>();
                    u->type = TypeKind::Void;
                    u->richType = Type::fromTypeKind(TypeKind::Void);
                    u->value = 0;
                    return u;
                }
                if (targetName == "__builtin_launder" && call->args.size() == 1) {
                    return lowerExpr(call->args[0]);
                }
                if (targetName == "__builtin_constant_p" && call->args.size() == 1) {
                    auto c = std::make_unique<HIRIntConst>();
                    c->type = TypeKind::Int32;
                    c->richType = Type::fromTypeKind(TypeKind::Int32);
                    c->value = static_cast<int64_t>(call->builtinIntValue);
                    return c;
                }
                if (targetName == "__builtin_source_location" && call->args.empty()) {
                    auto c = std::make_unique<HIRIntConst>();
                    c->type = call->richType.toTypeKind();
                    c->richType = call->richType;
                    c->value = 0;
                    return c;
                }
                if (targetName == "__builtin_is_constant_evaluated") {
                    auto c = std::make_unique<HIRIntConst>();
                    c->type = TypeKind::Bool;
                    c->richType = Type::fromTypeKind(TypeKind::Bool);
                    c->value = 0;
                    return c;
                }
                if (targetName == "__builtin_addressof" && call->args.size() == 1) {
                    UnaryExpr tmpAddr;
                    tmpAddr.location = call->location;
                    tmpAddr.op = UnaryOp::AddressOf;
                    tmpAddr.operand = call->args[0];
                    tmpAddr.resolvedDecl = nullptr;
                    tmpAddr.richType = call->richType;
                    tmpAddr.inferredType = call->inferredType;
                    return lowerExpr(&tmpAddr);
                }
                if ((targetName == "__builtin_LINE" || targetName == "__builtin_COLUMN") && call->args.empty()) {
                    auto c = std::make_unique<HIRIntConst>();
                    c->type = call->richType.toTypeKind();
                    c->richType = call->richType;
                    c->value = static_cast<int64_t>(call->builtinIntValue);
                    return c;
                }
                if ((targetName == "__builtin_FILE" || targetName == "__builtin_FUNCTION") && call->args.empty()) {
                    StringLiteralExpr tmpStr;
                    tmpStr.location = call->location;
                    tmpStr.value = call->builtinStringValue;
                    tmpStr.richType = call->richType;
                    tmpStr.inferredType = call->inferredType;
                    return lowerExpr(&tmpStr);
                }
                auto makePrimType = [](BaseTypeKind b) {
                    Type t { };
                    t.base = b;
                    return t;
                };
                auto makeIntConst = [](int64_t val, const Type& t) {
                    auto c = std::make_unique<HIRIntConst>();
                    c->type = t.toTypeKind();
                    c->richType = t;
                    c->value = val;
                    return c;
                };
                auto makeLocalRef = [](uint32_t slot, const Type& t) {
                    auto r = std::make_unique<HIRLocalRef>();
                    r->type = t.toTypeKind();
                    r->richType = t;
                    r->localIndex = slot;
                    return r;
                };
                auto makeBin = [](BinaryOp op, std::unique_ptr<HIRExpr> lhs, std::unique_ptr<HIRExpr> rhs, const Type& t) {
                    auto b = std::make_unique<HIRBinaryExpr>();
                    b->type = t.toTypeKind();
                    b->richType = t;
                    b->op = op;
                    b->lhs = std::move(lhs);
                    b->rhs = std::move(rhs);
                    return b;
                };
                auto emitFloatToBits = [&](const Expr* fExpr, bool isF32, std::vector<std::unique_ptr<HIRStmt>>& stmts) -> std::unique_ptr<HIRExpr> {
                    Type fpT = Type::fromTypeKind(isF32 ? TypeKind::Float32 : TypeKind::Float64);
                    Type bitT = makePrimType(isF32 ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64);
                    const uint32_t slot = declareLocal("__fpbits_" + std::to_string(func_.localTypes.size()), bitT);
                    if (func_.localSizes[slot] < (isF32 ? 4u : 8u)) {
                        func_.localSizes[slot] = isF32 ? 4u : 8u;
                    }
                    auto vd = std::make_unique<HIRVarDeclStmt>();
                    vd->localIndex = slot;
                    vd->type = bitT.toTypeKind();
                    vd->richType = bitT;
                    stmts.push_back(std::move(vd));
                    auto addr = std::make_unique<HIRAddrOfLocalExpr>();
                    addr->type = TypeKind::Int64;
                    addr->richType.base = BaseTypeKind::UInt64;
                    addr->localIndex = slot;
                    auto st = std::make_unique<HIRStoreMemExpr>();
                    st->type = TypeKind::Void;
                    st->richType = Type::fromTypeKind(TypeKind::Void);
                    st->address = std::move(addr);
                    st->value = wrapImplicitCast(lowerExpr(fExpr), fpT);
                    st->sizeBytes = isF32 ? 4u : 8u;
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(st);
                    stmts.push_back(std::move(es));
                    auto ldAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    ldAddr->type = TypeKind::Int64;
                    ldAddr->richType.base = BaseTypeKind::UInt64;
                    ldAddr->localIndex = slot;
                    auto ld = std::make_unique<HIRLoadMemExpr>();
                    ld->type = bitT.toTypeKind();
                    ld->richType = bitT;
                    ld->address = std::move(ldAddr);
                    ld->sizeBytes = isF32 ? 4u : 8u;
                    return ld;
                };
                auto emitBitsToFloat = [&](std::unique_ptr<HIRExpr> bitsExpr, bool isF32, std::vector<std::unique_ptr<HIRStmt>>& stmts) -> std::unique_ptr<HIRExpr> {
                    Type fpT = Type::fromTypeKind(isF32 ? TypeKind::Float32 : TypeKind::Float64);
                    Type bitT = makePrimType(isF32 ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64);
                    const uint32_t slot = declareLocal("__bitsfp_" + std::to_string(func_.localTypes.size()), bitT);
                    if (func_.localSizes[slot] < (isF32 ? 4u : 8u)) {
                        func_.localSizes[slot] = isF32 ? 4u : 8u;
                    }
                    auto vd = std::make_unique<HIRVarDeclStmt>();
                    vd->localIndex = slot;
                    vd->type = bitT.toTypeKind();
                    vd->richType = bitT;
                    vd->initializer = wrapImplicitCast(std::move(bitsExpr), bitT);
                    stmts.push_back(std::move(vd));
                    auto ldAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    ldAddr->type = TypeKind::Int64;
                    ldAddr->richType.base = BaseTypeKind::UInt64;
                    ldAddr->localIndex = slot;
                    auto ld = std::make_unique<HIRLoadMemExpr>();
                    ld->type = fpT.toTypeKind();
                    ld->richType = fpT;
                    ld->address = std::move(ldAddr);
                    ld->sizeBytes = isF32 ? 4u : 8u;
                    return ld;
                };
                if ((targetName == "__builtin_creal" || targetName == "__builtin_crealf" || targetName == "__builtin_creall")
                    && call->args.size() == 1) {
                    return wrapImplicitCast(lowerExpr(call->args[0]), call->richType);
                }
                if ((targetName == "__builtin_cimag" || targetName == "__builtin_cimagf" || targetName == "__builtin_cimagl")
                    && call->args.size() == 1) {
                    auto fc = std::make_unique<HIRFloatConst>();
                    fc->type = call->inferredType;
                    fc->richType = call->richType;
                    fc->value = 0.0;
                    fc->isFloat32 = (call->richType.base == BaseTypeKind::Float32);
                    return fc;
                }
                if ((targetName == "__builtin_fabs" || targetName == "__builtin_fabsf" || targetName == "__builtin_fabsl")
                    && call->args.size() == 1) {
                    const bool isF32 = (targetName == "__builtin_fabsf");
                    Type bitT = makePrimType(isF32 ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64);
                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = isF32 ? TypeKind::Float32 : TypeKind::Float64;
                    seq->richType = Type::fromTypeKind(seq->type);
                    auto bits = emitFloatToBits(call->args[0], isF32, seq->stmts);
                    auto mask = makeIntConst(isF32 ? 0x7FFFFFFFLL : 0x7FFFFFFFFFFFFFFFLL, bitT);
                    seq->result = emitBitsToFloat(makeBin(BinaryOp::BitAnd, std::move(bits), std::move(mask), bitT), isF32, seq->stmts);
                    return seq;
                }
                if ((targetName == "__builtin_copysign" || targetName == "__builtin_copysignf" || targetName == "__builtin_copysignl")
                    && call->args.size() == 2) {
                    const bool isF32 = (targetName == "__builtin_copysignf");
                    Type bitT = makePrimType(isF32 ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64);
                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = isF32 ? TypeKind::Float32 : TypeKind::Float64;
                    seq->richType = Type::fromTypeKind(seq->type);
                    auto xBits = emitFloatToBits(call->args[0], isF32, seq->stmts);
                    auto yBits = emitFloatToBits(call->args[1], isF32, seq->stmts);
                    auto mag = makeBin(BinaryOp::BitAnd, std::move(xBits), makeIntConst(isF32 ? 0x7FFFFFFFLL : 0x7FFFFFFFFFFFFFFFLL, bitT), bitT);
                    auto sgn = makeBin(BinaryOp::BitAnd, std::move(yBits), makeIntConst(isF32 ? static_cast<int64_t>(0x80000000ULL) : static_cast<int64_t>(0x8000000000000000ULL), bitT), bitT);
                    seq->result = emitBitsToFloat(makeBin(BinaryOp::BitOr, std::move(mag), std::move(sgn), bitT), isF32, seq->stmts);
                    return seq;
                }
                if ((targetName == "__builtin_signbit" || targetName == "__builtin_signbitf" || targetName == "__builtin_signbitl")
                    && call->args.size() == 1) {
                    const bool isF32 = (targetName == "__builtin_signbitf") || (targetName == "__builtin_signbit" && call->args[0]->richType.base == BaseTypeKind::Float32);
                    Type bitT = makePrimType(isF32 ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64);
                    Type i32T = Type::fromTypeKind(TypeKind::Int32);
                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = TypeKind::Int32;
                    seq->richType = i32T;
                    auto bits = emitFloatToBits(call->args[0], isF32, seq->stmts);
                    auto sh = makeBin(BinaryOp::Shr, std::move(bits), makeIntConst(isF32 ? 31 : 63, bitT), bitT);
                    seq->result = wrapImplicitCast(makeBin(BinaryOp::BitAnd, std::move(sh), makeIntConst(1, bitT), bitT), i32T);
                    return seq;
                }
                if ((targetName == "__builtin_isinf" || targetName == "__builtin_isinff" || targetName == "__builtin_isinfl")
                    && call->args.size() == 1) {
                    const bool isF32 = (targetName == "__builtin_isinff") || (targetName == "__builtin_isinf" && call->args[0]->richType.base == BaseTypeKind::Float32);
                    Type bitT = makePrimType(isF32 ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64);
                    Type i32T = Type::fromTypeKind(TypeKind::Int32);
                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = TypeKind::Int32;
                    seq->richType = i32T;
                    auto bits = emitFloatToBits(call->args[0], isF32, seq->stmts);
                    auto mag = makeBin(BinaryOp::BitAnd, std::move(bits), makeIntConst(isF32 ? 0x7FFFFFFFLL : 0x7FFFFFFFFFFFFFFFLL, bitT), bitT);
                    auto infBits = makeIntConst(isF32 ? 0x7F800000LL : 0x7FF0000000000000LL, bitT);
                    seq->result = wrapImplicitCast(makeBin(BinaryOp::Eq, std::move(mag), std::move(infBits), Type::fromTypeKind(TypeKind::Bool)), i32T);
                    return seq;
                }
                if ((targetName == "__builtin_isnormal" || targetName == "__builtin_isnormalf" || targetName == "__builtin_isnormall")
                    && call->args.size() == 1) {
                    const bool isF32 = (targetName == "__builtin_isnormalf") || (targetName == "__builtin_isnormal" && call->args[0]->richType.base == BaseTypeKind::Float32);
                    Type bitT = makePrimType(isF32 ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64);
                    Type i32T = Type::fromTypeKind(TypeKind::Int32);
                    Type boolT = Type::fromTypeKind(TypeKind::Bool);
                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = TypeKind::Int32;
                    seq->richType = i32T;
                    auto bits = emitFloatToBits(call->args[0], isF32, seq->stmts);
                    const uint32_t expSlot = declareLocal("__expbits_" + std::to_string(func_.localTypes.size()), bitT);
                    auto vd = std::make_unique<HIRVarDeclStmt>();
                    vd->localIndex = expSlot;
                    vd->type = bitT.toTypeKind();
                    vd->richType = bitT;
                    vd->initializer = makeBin(BinaryOp::BitAnd, std::move(bits), makeIntConst(isF32 ? 0x7F800000LL : 0x7FF0000000000000LL, bitT), bitT);
                    seq->stmts.push_back(std::move(vd));
                    auto nz = makeBin(BinaryOp::Ne, makeLocalRef(expSlot, bitT), makeIntConst(0, bitT), boolT);
                    auto ni = makeBin(BinaryOp::Ne, makeLocalRef(expSlot, bitT), makeIntConst(isF32 ? 0x7F800000LL : 0x7FF0000000000000LL, bitT), boolT);
                    seq->result = wrapImplicitCast(makeBin(BinaryOp::LogicalAnd, std::move(nz), std::move(ni), boolT), i32T);
                    return seq;
                }
                if ((targetName == "__builtin_bswap16" || targetName == "__builtin_bswap32" || targetName == "__builtin_bswap64")
                    && call->args.size() == 1) {
                    const uint64_t bits = (targetName == "__builtin_bswap16") ? 16u : ((targetName == "__builtin_bswap32") ? 32u : 64u);
                    Type uT = makePrimType(bits == 16u ? BaseTypeKind::UInt16 : (bits == 32u ? BaseTypeKind::UInt32 : BaseTypeKind::UInt64));
                    Type u64T = makePrimType(BaseTypeKind::UInt64);
                    const uint32_t xSlot = declareLocal("__bswap_" + std::to_string(func_.localTypes.size()), u64T);
                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = uT.toTypeKind();
                    seq->richType = uT;
                    auto vd = std::make_unique<HIRVarDeclStmt>();
                    vd->localIndex = xSlot;
                    vd->type = TypeKind::Int64;
                    vd->richType = u64T;
                    vd->initializer = wrapImplicitCast(lowerExpr(call->args[0]), u64T);
                    seq->stmts.push_back(std::move(vd));
                    std::unique_ptr<HIRExpr> acc;
                    const uint64_t nBytes = bits / 8u;
                    for (uint64_t b = 0; b < nBytes; ++b) {
                        auto shifted = makeBin(BinaryOp::Shr, makeLocalRef(xSlot, u64T), makeIntConst(static_cast<int64_t>(b * 8u), u64T), u64T);
                        auto masked = makeBin(BinaryOp::BitAnd, std::move(shifted), makeIntConst(0xFF, u64T), u64T);
                        auto placed = makeBin(BinaryOp::Shl, std::move(masked), makeIntConst(static_cast<int64_t>((nBytes - 1u - b) * 8u), u64T), u64T);
                        acc = (acc == nullptr) ? std::move(placed) : makeBin(BinaryOp::BitOr, std::move(acc), std::move(placed), u64T);
                    }
                    seq->result = wrapImplicitCast(std::move(acc), uT);
                    return seq;
                }
                if ((targetName == "__builtin_ctz" || targetName == "__builtin_ctzl" || targetName == "__builtin_ctzll"
                        || targetName == "__builtin_clz" || targetName == "__builtin_clzl" || targetName == "__builtin_clzll"
                        || targetName == "__builtin_popcount" || targetName == "__builtin_popcountl" || targetName == "__builtin_popcountll")
                    && call->args.size() == 1) {
                    const bool is64 = targetName.ends_with('l');
                    const int64_t width = is64 ? 64 : 32;
                    Type uT = makePrimType(is64 ? BaseTypeKind::UInt64 : BaseTypeKind::UInt32);
                    Type i32T = Type::fromTypeKind(TypeKind::Int32);
                    Type boolT = Type::fromTypeKind(TypeKind::Bool);
                    const uint32_t uSlot = declareLocal("__bit_u_" + std::to_string(func_.localTypes.size()), uT);
                    const uint32_t cSlot = declareLocal("__bit_c_" + std::to_string(func_.localTypes.size()), i32T);
                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = TypeKind::Int32;
                    seq->richType = i32T;
                    auto vdu = std::make_unique<HIRVarDeclStmt>();
                    vdu->localIndex = uSlot;
                    vdu->type = uT.toTypeKind();
                    vdu->richType = uT;
                    vdu->initializer = wrapImplicitCast(lowerExpr(call->args[0]), uT);
                    seq->stmts.push_back(std::move(vdu));
                    auto vdc = std::make_unique<HIRVarDeclStmt>();
                    vdc->localIndex = cSlot;
                    vdc->type = TypeKind::Int32;
                    vdc->richType = i32T;
                    vdc->initializer = makeIntConst(0, i32T);
                    seq->stmts.push_back(std::move(vdc));
                    auto wh = std::make_unique<HIRWhileStmt>();
                    if (targetName.starts_with("__builtin_ctz")) {
                        auto cLt = makeBin(BinaryOp::Lt, makeLocalRef(cSlot, i32T), makeIntConst(width, i32T), boolT);
                        auto low0 = makeBin(BinaryOp::Eq, makeBin(BinaryOp::BitAnd, makeLocalRef(uSlot, uT), makeIntConst(1, uT), uT), makeIntConst(0, uT), boolT);
                        wh->condition = makeBin(BinaryOp::LogicalAnd, std::move(cLt), std::move(low0), boolT);
                        auto su = std::make_unique<HIRAssignExpr>();
                        su->localIndex = uSlot;
                        su->type = uT.toTypeKind();
                        su->richType = uT;
                        su->value = makeBin(BinaryOp::Shr, makeLocalRef(uSlot, uT), makeIntConst(1, uT), uT);
                        auto esu = std::make_unique<HIRExprStmt>();
                        esu->expr = std::move(su);
                        wh->body.push_back(std::move(esu));
                        auto sc = std::make_unique<HIRAssignExpr>();
                        sc->localIndex = cSlot;
                        sc->type = TypeKind::Int32;
                        sc->richType = i32T;
                        sc->value = makeBin(BinaryOp::Add, makeLocalRef(cSlot, i32T), makeIntConst(1, i32T), i32T);
                        auto esc = std::make_unique<HIRExprStmt>();
                        esc->expr = std::move(sc);
                        wh->body.push_back(std::move(esc));
                    } else if (targetName.starts_with("__builtin_clz")) {
                        const int64_t hiMask = is64 ? static_cast<int64_t>(0x8000000000000000ULL) : static_cast<int64_t>(0x80000000U);
                        auto cLt = makeBin(BinaryOp::Lt, makeLocalRef(cSlot, i32T), makeIntConst(width, i32T), boolT);
                        auto hi0 = makeBin(BinaryOp::Eq, makeBin(BinaryOp::BitAnd, makeLocalRef(uSlot, uT), makeIntConst(hiMask, uT), uT), makeIntConst(0, uT), boolT);
                        wh->condition = makeBin(BinaryOp::LogicalAnd, std::move(cLt), std::move(hi0), boolT);
                        auto su = std::make_unique<HIRAssignExpr>();
                        su->localIndex = uSlot;
                        su->type = uT.toTypeKind();
                        su->richType = uT;
                        su->value = makeBin(BinaryOp::Shl, makeLocalRef(uSlot, uT), makeIntConst(1, uT), uT);
                        auto esu = std::make_unique<HIRExprStmt>();
                        esu->expr = std::move(su);
                        wh->body.push_back(std::move(esu));
                        auto sc = std::make_unique<HIRAssignExpr>();
                        sc->localIndex = cSlot;
                        sc->type = TypeKind::Int32;
                        sc->richType = i32T;
                        sc->value = makeBin(BinaryOp::Add, makeLocalRef(cSlot, i32T), makeIntConst(1, i32T), i32T);
                        auto esc = std::make_unique<HIRExprStmt>();
                        esc->expr = std::move(sc);
                        wh->body.push_back(std::move(esc));
                    } else {
                        wh->condition = makeBin(BinaryOp::Ne, makeLocalRef(uSlot, uT), makeIntConst(0, uT), boolT);
                        auto sc = std::make_unique<HIRAssignExpr>();
                        sc->localIndex = cSlot;
                        sc->type = TypeKind::Int32;
                        sc->richType = i32T;
                        auto bit1 = wrapImplicitCast(makeBin(BinaryOp::BitAnd, makeLocalRef(uSlot, uT), makeIntConst(1, uT), uT), i32T);
                        sc->value = makeBin(BinaryOp::Add, makeLocalRef(cSlot, i32T), std::move(bit1), i32T);
                        auto esc = std::make_unique<HIRExprStmt>();
                        esc->expr = std::move(sc);
                        wh->body.push_back(std::move(esc));
                        auto su = std::make_unique<HIRAssignExpr>();
                        su->localIndex = uSlot;
                        su->type = uT.toTypeKind();
                        su->richType = uT;
                        su->value = makeBin(BinaryOp::Shr, makeLocalRef(uSlot, uT), makeIntConst(1, uT), uT);
                        auto esu = std::make_unique<HIRExprStmt>();
                        esu->expr = std::move(su);
                        wh->body.push_back(std::move(esu));
                    }
                    seq->stmts.push_back(std::move(wh));
                    seq->result = makeLocalRef(cSlot, i32T);
                    return seq;
                }
                if ((targetName == "__atomic_and_fetch" || targetName == "__atomic_or_fetch"
                        || targetName == "__atomic_xor_fetch" || targetName == "__atomic_add_fetch"
                        || targetName == "__atomic_fetch_and" || targetName == "__atomic_fetch_or"
                        || targetName == "__atomic_fetch_xor")
                    && call->args.size() == 3) {
                    const bool returnNew = (targetName.find("_fetch") == targetName.size() - 6u);
                    BinaryOp bop = BinaryOp::BitAnd;
                    if (targetName.find("or") != std::string::npos) {
                        bop = (targetName.find("xor") != std::string::npos) ? BinaryOp::BitXor : BinaryOp::BitOr;
                    } else if (targetName.find("add") != std::string::npos) {
                        bop = BinaryOp::Add;
                    }
                    Type ptrT = call->args[0]->richType;
                    Type valT = call->richType;
                    const uint64_t sz = std::max<uint64_t>(1u, std::min<uint64_t>(8u, valT.scalarSizeBytes()));
                    const int64_t memOrd = call->args[2]->hasConstValue ? call->args[2]->constValue : 5;
                    const uint32_t ptrSlot = declareLocal("__at_ptr_" + std::to_string(func_.localTypes.size()), ptrT);
                    const uint32_t valSlot = declareLocal("__at_val_" + std::to_string(func_.localTypes.size()), valT);
                    const uint32_t oldSlot = declareLocal("__at_old_" + std::to_string(func_.localTypes.size()), valT);
                    const uint32_t newSlot = declareLocal("__at_new_" + std::to_string(func_.localTypes.size()), valT);
                    const uint32_t doneSlot = declareLocal("__at_done_" + std::to_string(func_.localTypes.size()), Type::fromTypeKind(TypeKind::Bool));
                    Type boolT = Type::fromTypeKind(TypeKind::Bool);
                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = call->inferredType;
                    seq->richType = valT;
                    auto vdp = std::make_unique<HIRVarDeclStmt>();
                    vdp->localIndex = ptrSlot;
                    vdp->type = ptrT.toTypeKind();
                    vdp->richType = ptrT;
                    vdp->initializer = lowerExpr(call->args[0]);
                    seq->stmts.push_back(std::move(vdp));
                    auto vdv = std::make_unique<HIRVarDeclStmt>();
                    vdv->localIndex = valSlot;
                    vdv->type = valT.toTypeKind();
                    vdv->richType = valT;
                    vdv->initializer = wrapImplicitCast(lowerExpr(call->args[1]), valT);
                    seq->stmts.push_back(std::move(vdv));
                    auto initLoad = std::make_unique<HIRAtomicExpr>();
                    initLoad->type = valT.toTypeKind();
                    initLoad->richType = valT;
                    initLoad->op = HIRAtomicOp::Load;
                    initLoad->ptr = makeLocalRef(ptrSlot, ptrT);
                    initLoad->memoryOrder = memOrd;
                    initLoad->sizeBytes = sz;
                    auto vdo = std::make_unique<HIRVarDeclStmt>();
                    vdo->localIndex = oldSlot;
                    vdo->type = valT.toTypeKind();
                    vdo->richType = valT;
                    vdo->initializer = std::move(initLoad);
                    seq->stmts.push_back(std::move(vdo));
                    auto vdn = std::make_unique<HIRVarDeclStmt>();
                    vdn->localIndex = newSlot;
                    vdn->type = valT.toTypeKind();
                    vdn->richType = valT;
                    vdn->initializer = makeIntConst(0, valT);
                    seq->stmts.push_back(std::move(vdn));
                    auto vdd = std::make_unique<HIRVarDeclStmt>();
                    vdd->localIndex = doneSlot;
                    vdd->type = TypeKind::Bool;
                    vdd->richType = boolT;
                    vdd->initializer = std::make_unique<HIRBoolConst>();
                    seq->stmts.push_back(std::move(vdd));
                    auto wh = std::make_unique<HIRWhileStmt>();
                    auto notDone = std::make_unique<HIRUnaryExpr>();
                    notDone->type = TypeKind::Bool;
                    notDone->richType = boolT;
                    notDone->op = UnaryOp::LogicalNot;
                    notDone->operand = makeLocalRef(doneSlot, boolT);
                    wh->condition = std::move(notDone);
                    auto sn = std::make_unique<HIRAssignExpr>();
                    sn->localIndex = newSlot;
                    sn->type = valT.toTypeKind();
                    sn->richType = valT;
                    sn->value = makeBin(bop, makeLocalRef(oldSlot, valT), makeLocalRef(valSlot, valT), valT);
                    auto esn = std::make_unique<HIRExprStmt>();
                    esn->expr = std::move(sn);
                    wh->body.push_back(std::move(esn));
                    auto oldAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    oldAddr->type = TypeKind::Int64;
                    oldAddr->richType.base = BaseTypeKind::UInt64;
                    oldAddr->localIndex = oldSlot;
                    auto cas = std::make_unique<HIRAtomicExpr>();
                    cas->type = TypeKind::Bool;
                    cas->richType = boolT;
                    cas->op = HIRAtomicOp::CompareExchange;
                    cas->ptr = makeLocalRef(ptrSlot, ptrT);
                    cas->expectedPtr = std::move(oldAddr);
                    cas->value = makeLocalRef(newSlot, valT);
                    cas->memoryOrder = memOrd;
                    cas->sizeBytes = sz;
                    auto sd = std::make_unique<HIRAssignExpr>();
                    sd->localIndex = doneSlot;
                    sd->type = TypeKind::Bool;
                    sd->richType = boolT;
                    sd->value = std::move(cas);
                    auto esd = std::make_unique<HIRExprStmt>();
                    esd->expr = std::move(sd);
                    wh->body.push_back(std::move(esd));
                    seq->stmts.push_back(std::move(wh));
                    seq->result = makeLocalRef(returnNew ? newSlot : oldSlot, valT);
                    return seq;
                }
                if (targetName == "__atomic_sub_fetch" && call->args.size() == 3) {
                    auto at = std::make_unique<HIRAtomicExpr>();
                    at->type = call->inferredType;
                    at->richType = call->richType;
                    at->op = HIRAtomicOp::FetchSub;
                    at->ptr = lowerExpr(call->args[0]);
                    at->value = wrapImplicitCast(lowerExpr(call->args[1]), call->richType);
                    at->memoryOrder = (call->args[2]->hasConstValue) ? call->args[2]->constValue : 5;
                    at->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, call->richType.scalarSizeBytes())));
                    auto sub = std::make_unique<HIRBinaryExpr>();
                    sub->type = call->inferredType;
                    sub->richType = call->richType;
                    sub->op = BinaryOp::Sub;
                    sub->lhs = std::move(at);
                    sub->rhs = wrapImplicitCast(lowerExpr(call->args[1]), call->richType);
                    return sub;
                }
                if (targetName == "__atomic_load_n" || targetName == "__atomic_store_n"
                    || targetName == "__atomic_exchange_n" || targetName == "__atomic_fetch_add"
                    || targetName == "__atomic_fetch_sub" || targetName == "__atomic_compare_exchange_n"
                    || targetName == "__atomic_thread_fence") {
                    auto at = std::make_unique<HIRAtomicExpr>();
                    at->type = call->inferredType;
                    at->richType = call->richType;
                    auto extractMemOrder = [](const Expr* e) -> int64_t {
                        if (const auto* il = dynamic_cast<const IntLiteralExpr*>(e)) {
                            return il->value;
                        }
                        return (e != nullptr && e->hasConstValue) ? e->constValue : 5;
                    };
                    auto pointeeWidth = [](const Expr* ptrArg) -> uint64_t {
                        if (ptrArg == nullptr) {
                            return 8u;
                        }
                        Type pt = ptrArg->richType;
                        if (pt.pointerDepth > 0) {
                            --pt.pointerDepth;
                        }
                        const uint64_t sz = pt.scalarSizeBytes();
                        return (sz == 1u || sz == 2u || sz == 4u || sz == 8u) ? sz : 8u;
                    };
                    if (targetName == "__atomic_load_n") {
                        at->op = HIRAtomicOp::Load;
                        at->ptr = lowerExpr(call->args[0]);
                        at->memoryOrder = extractMemOrder(call->args[1]);
                        at->sizeBytes = pointeeWidth(call->args[0]);
                    } else if (targetName == "__atomic_store_n") {
                        at->op = HIRAtomicOp::Store;
                        at->ptr = lowerExpr(call->args[0]);
                        at->value = lowerExpr(call->args[1]);
                        at->memoryOrder = extractMemOrder(call->args[2]);
                        at->sizeBytes = pointeeWidth(call->args[0]);
                    } else if (targetName == "__atomic_exchange_n") {
                        at->op = HIRAtomicOp::Exchange;
                        at->ptr = lowerExpr(call->args[0]);
                        at->value = lowerExpr(call->args[1]);
                        at->memoryOrder = extractMemOrder(call->args[2]);
                        at->sizeBytes = pointeeWidth(call->args[0]);
                    } else if (targetName == "__atomic_fetch_add") {
                        at->op = HIRAtomicOp::FetchAdd;
                        at->ptr = lowerExpr(call->args[0]);
                        at->value = lowerExpr(call->args[1]);
                        at->memoryOrder = extractMemOrder(call->args[2]);
                        at->sizeBytes = pointeeWidth(call->args[0]);
                    } else if (targetName == "__atomic_fetch_sub") {
                        at->op = HIRAtomicOp::FetchSub;
                        at->ptr = lowerExpr(call->args[0]);
                        at->value = lowerExpr(call->args[1]);
                        at->memoryOrder = extractMemOrder(call->args[2]);
                        at->sizeBytes = pointeeWidth(call->args[0]);
                    } else if (targetName == "__atomic_compare_exchange_n") {
                        at->op = HIRAtomicOp::CompareExchange;
                        at->ptr = lowerExpr(call->args[0]);
                        at->expectedPtr = lowerExpr(call->args[1]);
                        at->value = lowerExpr(call->args[2]);
                        at->memoryOrder = extractMemOrder(call->args[4]);
                        at->sizeBytes = pointeeWidth(call->args[0]);
                    } else {
                        at->op = HIRAtomicOp::Fence;
                        at->memoryOrder = extractMemOrder(call->args[0]);
                        at->sizeBytes = 8u;
                    }
                    return at;
                }
                if (targetName == "std::type_info::name") {
                    if (const auto* mem = dynamic_cast<const MemberExpr*>(call->calleeExpr)) {
                        auto rttiPtr = (mem->isArrow || mem->base->richType.isReference) ? lowerExpr(mem->base) : lowerLValueAddr(mem->base);
                        auto eight = std::make_unique<HIRIntConst>();
                        eight->type = TypeKind::Int64;
                        eight->richType.base = BaseTypeKind::UInt64;
                        eight->value = 8;

                        auto slotAddr = std::make_unique<HIRBinaryExpr>();
                        slotAddr->type = TypeKind::Int64;
                        slotAddr->richType.base = BaseTypeKind::UInt64;
                        slotAddr->op = BinaryOp::Add;
                        slotAddr->lhs = std::move(rttiPtr);
                        slotAddr->rhs = std::move(eight);

                        auto namePtr = std::make_unique<HIRLoadMemExpr>();
                        namePtr->type = TypeKind::Int64;
                        namePtr->richType = call->richType;
                        namePtr->address = std::move(slotAddr);
                        namePtr->sizeBytes = 8;
                        namePtr->isSigned = false;
                        return namePtr;
                    }
                }

                // Check for virtual method dispatch through pointer or reference.
                if (const auto* mem = dynamic_cast<const MemberExpr*>(call->calleeExpr)) {
                    if (mem->isArrow
                        || (mem->base->richType.isReference && dynamic_cast<const SubscriptExpr*>(mem->base) == nullptr)) {
                        const FunctionDecl* targetMethod = call->resolvedDecl;
                        if (targetMethod == nullptr) {
                            for (const StructDecl* sd : tu_.structs) {
                                for (const FunctionDecl* m : sd->methods) {
                                    if (m->qualifiedName == targetName) {
                                        targetMethod = m;
                                        break;
                                    }
                                }
                                if (targetMethod != nullptr) {
                                    break;
                                }
                            }
                        }
                        // [ISO/IEC 14882:2024 §11.7.3/15] Qualified member call suppresses virtual dispatch.
                        if (targetMethod != nullptr && targetMethod->vtableSlot >= 0
                            && mem->memberName.find("::") == std::string::npos) {
                            auto basePtr = [&]() -> std::unique_ptr<HIRExpr> {
                                if (mem->resolvedDecl != nullptr) {
                                    auto ac = std::make_unique<HIRCallExpr>();
                                    ac->type = TypeKind::Int64;
                                    ac->richType = mem->resolvedDecl->returnRichType;
                                    ac->calleeSymbol = abi_.mangleItaniumSymbol(*mem->resolvedDecl);
                                    const bool h = mem->base->richType.isReference
                                        && dynamic_cast<const SubscriptExpr*>(mem->base) == nullptr;
                                    ac->args.push_back(h ? lowerExpr(mem->base) : lowerLValueAddr(mem->base));
                                    return ac;
                                }
                                return lowerExpr(mem->base);
                            };
                            auto vtableBase = std::make_unique<HIRLoadMemExpr>();
                            vtableBase->type = TypeKind::Int64;
                            vtableBase->richType.base = BaseTypeKind::UInt64;
                            vtableBase->address = basePtr();
                            vtableBase->sizeBytes = 8;
                            vtableBase->isSigned = false;

                            std::unique_ptr<HIRExpr> slotAddr = std::move(vtableBase);
                            if (targetMethod->vtableSlot > 0) {
                                auto off = std::make_unique<HIRIntConst>();
                                off->type = TypeKind::Int64;
                                off->richType.base = BaseTypeKind::UInt64;
                                off->value = static_cast<int64_t>(targetMethod->vtableSlot * 8);
                                auto add = std::make_unique<HIRBinaryExpr>();
                                add->type = TypeKind::Int64;
                                add->richType.base = BaseTypeKind::UInt64;
                                add->op = BinaryOp::Add;
                                add->lhs = std::move(slotAddr);
                                add->rhs = std::move(off);
                                slotAddr = std::move(add);
                            }

                            auto fnPtr = std::make_unique<HIRLoadMemExpr>();
                            fnPtr->type = TypeKind::Int64;
                            fnPtr->richType.base = BaseTypeKind::UInt64;
                            fnPtr->address = std::move(slotAddr);
                            fnPtr->sizeBytes = 8;
                            fnPtr->isSigned = false;

                            auto icall = std::make_unique<HIRCallIndirectExpr>();
                            icall->type = call->inferredType;
                            icall->richType = call->richType;
                            icall->calleeAddr = std::move(fnPtr);
                            const SysVParamABI retParamABI = abi_.classifySysVType(call->richType, &tu_);
                            SysVAggregateABI retAggABI;
                            retAggABI.isAggregate = retParamABI.isAggregate;
                            retAggABI.isMemory = retParamABI.isMemory;
                            retAggABI.isNonTrivialForCalls = retParamABI.isNonTrivialForCalls;
                            retAggABI.sizeBytes = retParamABI.sizeBytes;
                            retAggABI.alignBytes = retParamABI.alignBytes;
                            retAggABI.eightbyteCount = retParamABI.eightbyteCount;
                            retAggABI.eightbytes[0] = retParamABI.eightbytes[0];
                            retAggABI.eightbytes[1] = retParamABI.eightbytes[1];
                            icall->callReturnABI = retAggABI;
                            icall->callHasSret = retAggABI.isAggregate && retAggABI.isMemory;
                            icall->callIsVariadic = targetMethod->isVariadic;

                            uint32_t aggRetSlot = 0;
                            bool hasAggRet = false;
                            if (retAggABI.isAggregate) {
                                if (icall->callHasSret && outerDest != nullptr) {
                                    icall->args.push_back(std::move(outerDest));
                                    icall->callArgABIs.push_back(SysVParamABI { });
                                    directStructConsumed_ = true;
                                } else {
                                    hasAggRet = true;
                                    Type retObjT = call->richType;
                                    retObjT.isReference = false;
                                    aggRetSlot = declareLocal("__vcall_ret_" + std::to_string(func_.localTypes.size()), retObjT);
                                    registerTempDestructorIfExtended(aggRetSlot, retObjT);
                                    auto retAddr = std::make_unique<HIRAddrOfLocalExpr>();
                                    retAddr->type = TypeKind::Int64;
                                    retAddr->richType.base = BaseTypeKind::UInt64;
                                    retAddr->localIndex = aggRetSlot;
                                    if (icall->callHasSret) {
                                        icall->args.push_back(std::move(retAddr));
                                        SysVParamABI ptrAbi;
                                        icall->callArgABIs.push_back(ptrAbi);
                                    } else {
                                        icall->aggRetDest = std::move(retAddr);
                                    }
                                }
                            }

                            icall->args.push_back(basePtr());
                            icall->callArgABIs.push_back(SysVParamABI { });
                            for (size_t ai = 0; ai < call->args.size(); ++ai) {
                                const Expr* arg = call->args[ai];
                                if (ai < targetMethod->params.size()) {
                                    const Type& pT = targetMethod->params[ai].richType;
                                    icall->args.push_back(lowerArgForParam(arg, pT));
                                    SysVParamABI argABI = abi_.classifySysVType(pT, &tu_);
                                    if (argABI.isAggregate && argABI.isNonTrivialForCalls) {
                                        argABI = SysVParamABI { };
                                    }
                                    icall->callArgABIs.push_back(argABI);
                                } else {
                                    auto [promoted, promT] = lowerVariadicEllipsisArg(arg);
                                    icall->args.push_back(std::move(promoted));
                                    icall->callArgABIs.push_back(abi_.classifySysVType(promT, &tu_));
                                }
                            }
                            if (hasAggRet) {
                                auto seq = std::make_unique<HIRSeqExpr>();
                                seq->type = TypeKind::Int64;
                                seq->richType = call->richType;
                                auto retDecl = std::make_unique<HIRVarDeclStmt>();
                                retDecl->localIndex = aggRetSlot;
                                retDecl->type = TypeKind::Int64;
                                retDecl->richType = call->richType;
                                seq->stmts.push_back(std::move(retDecl));
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(icall);
                                seq->stmts.push_back(std::move(es));
                                auto outAddr = std::make_unique<HIRAddrOfLocalExpr>();
                                outAddr->type = TypeKind::Int64;
                                outAddr->richType.base = BaseTypeKind::UInt64;
                                outAddr->localIndex = aggRetSlot;
                                seq->result = std::move(outAddr);
                                return seq;
                            }
                            return icall;
                        }
                    }
                }

                const FunctionDecl* calleeDecl = (call->resolvedDecl != nullptr)
                    ? call->resolvedDecl
                    : findFunctionDecl(tu_, targetName);

                if ((calleeDecl != nullptr && calleeDecl->isConstructor)
                    || targetName.starts_with("__ctor_default:")
                    || targetName.starts_with("__ctor_copy:")) {
                    const bool isImplicitCopy = targetName.starts_with("__ctor_copy:") && !call->args.empty();
                    if (outerDest != nullptr) {
                        // [ISO/IEC 14882:2024 §11.9.3] Guaranteed copy elision constructs directly into outerDest.
                        if (calleeDecl != nullptr) {
                            auto ccall = std::make_unique<HIRCallExpr>();
                            ccall->type = TypeKind::Void;
                            ccall->richType = Type::fromTypeKind(TypeKind::Void);
                            ccall->calleeSymbol = abi_.mangleItaniumSymbol(*calleeDecl);
                            ccall->args.push_back(std::move(outerDest));
                            ccall->callArgABIs.push_back(SysVParamABI { });
                            for (size_t i = 0; i < call->args.size(); ++i) {
                                appendCallArgWithABI(*ccall, call->args[i], calleeDecl, i);
                            }
                            directStructConsumed_ = true;
                            return ccall;
                        }
                        if (isImplicitCopy) {
                            auto seq = std::make_unique<HIRSeqExpr>();
                            seq->type = TypeKind::Int32;
                            seq->richType = Type::fromTypeKind(TypeKind::Int32);
                            emitCopyBytes(std::move(outerDest), lowerStructAddr(call->args[0]), sizeOfType(call->richType), seq->stmts);
                            auto dummy = std::make_unique<HIRIntConst>();
                            dummy->type = TypeKind::Int32;
                            dummy->richType = Type::fromTypeKind(TypeKind::Int32);
                            dummy->value = 0;
                            seq->result = std::move(dummy);
                            directStructConsumed_ = true;
                            return seq;
                        }
                        auto dummy = std::make_unique<HIRIntConst>();
                        dummy->type = TypeKind::Int32;
                        dummy->richType = Type::fromTypeKind(TypeKind::Int32);
                        dummy->value = 0;
                        directStructConsumed_ = true;
                        return dummy;
                    }
                    const uint32_t tmpSlot = declareLocal(
                        "__tmp_ctor_" + std::to_string(func_.localTypes.size()),
                        call->richType);
                    registerTempDestructorIfExtended(tmpSlot, call->richType);
                    auto decl = std::make_unique<HIRVarDeclStmt>();
                    decl->localIndex = tmpSlot;
                    decl->type = call->inferredType;
                    decl->richType = call->richType;

                    auto seq = std::make_unique<HIRSeqExpr>();
                    seq->type = call->inferredType;
                    seq->richType = call->richType;
                    seq->stmts.push_back(std::move(decl));

                    if (calleeDecl != nullptr) {
                        auto ccall = std::make_unique<HIRCallExpr>();
                        ccall->type = TypeKind::Void;
                        ccall->richType = Type::fromTypeKind(TypeKind::Void);
                        ccall->calleeSymbol = abi_.mangleItaniumSymbol(*calleeDecl);
                        auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        selfAddr->type = TypeKind::Int64;
                        selfAddr->richType.base = BaseTypeKind::UInt64;
                        selfAddr->localIndex = tmpSlot;
                        ccall->args.push_back(std::move(selfAddr));
                        ccall->callArgABIs.push_back(SysVParamABI { });
                        for (size_t i = 0; i < call->args.size(); ++i) {
                            appendCallArgWithABI(*ccall, call->args[i], calleeDecl, i);
                        }
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(ccall);
                        seq->stmts.push_back(std::move(es));
                    } else if (isImplicitCopy) {
                        auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        dstAddr->type = TypeKind::Int64;
                        dstAddr->richType.base = BaseTypeKind::UInt64;
                        dstAddr->localIndex = tmpSlot;
                        emitCopyBytes(std::move(dstAddr), lowerStructAddr(call->args[0]), sizeOfType(call->richType), seq->stmts);
                    }

                    auto addr = std::make_unique<HIRAddrOfLocalExpr>();
                    addr->type = TypeKind::Int64;
                    addr->richType = call->richType;
                    addr->localIndex = tmpSlot;
                    seq->result = std::move(addr);
                    return seq;
                }

                auto node = std::make_unique<HIRCallExpr>();
                node->type = call->inferredType;
                node->richType = call->richType;
                if (call->resolvedDecl != nullptr) {
                    node->calleeSymbol = abi_.mangleItaniumSymbol(*call->resolvedDecl);
                } else {
                    const auto symIt = symbols_.find(targetName);
                    node->calleeSymbol = (symIt != symbols_.end()) ? symIt->second : targetName;
                }

                const SysVParamABI retParamABI = abi_.classifySysVType(call->richType, &tu_);
                SysVAggregateABI retAggABI;
                retAggABI.isAggregate = retParamABI.isAggregate;
                retAggABI.isMemory = retParamABI.isMemory;
                retAggABI.isNonTrivialForCalls = retParamABI.isNonTrivialForCalls;
                retAggABI.sizeBytes = retParamABI.sizeBytes;
                retAggABI.alignBytes = retParamABI.alignBytes;
                retAggABI.eightbyteCount = retParamABI.eightbyteCount;
                retAggABI.eightbytes[0] = retParamABI.eightbytes[0];
                retAggABI.eightbytes[1] = retParamABI.eightbytes[1];
                node->callReturnABI = retAggABI;
                node->callHasSret = retAggABI.isAggregate && retAggABI.isMemory;
                node->callIsVariadic = (calleeDecl != nullptr && calleeDecl->isVariadic);

                std::unique_ptr<HIRSeqExpr> lamSeq;
                uint32_t aggRetSlot = 0;
                if (retAggABI.isAggregate) {
                    if (node->callHasSret && outerDest != nullptr) {
                        // [ISO/IEC 14882:2024 §11.9.3] Forward caller sret pointer directly without temp copy.
                        node->args.push_back(std::move(outerDest));
                        node->callArgABIs.push_back(SysVParamABI { });
                        directStructConsumed_ = true;
                    } else {
                        Type retObjT = call->richType;
                        retObjT.isReference = false;
                        aggRetSlot = declareLocal("__call_ret_" + std::to_string(func_.localTypes.size()), retObjT);
                        registerTempDestructorIfExtended(aggRetSlot, retObjT);
                        lamSeq = std::make_unique<HIRSeqExpr>();
                        lamSeq->type = TypeKind::Int64;
                        lamSeq->richType = call->richType;
                        auto retDecl = std::make_unique<HIRVarDeclStmt>();
                        retDecl->localIndex = aggRetSlot;
                        retDecl->type = TypeKind::Int64;
                        retDecl->richType = retObjT;
                        lamSeq->stmts.push_back(std::move(retDecl));

                        auto retAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        retAddr->type = TypeKind::Int64;
                        retAddr->richType.base = BaseTypeKind::UInt64;
                        retAddr->localIndex = aggRetSlot;
                        if (node->callHasSret) {
                            node->args.push_back(std::move(retAddr));
                            node->callArgABIs.push_back(SysVParamABI { });
                        } else {
                            node->aggRetDest = std::move(retAddr);
                        }
                    }
                }

                if (const auto* mem = dynamic_cast<const MemberExpr*>(call->calleeExpr)) {
                    // [ISO/IEC 14882:2024 §11.4.9.1] Static member functions have no implicit this parameter.
                    const bool isStaticMemberCall = calleeDecl != nullptr
                        && (calleeDecl->isStatic || !calleeDecl->isMemberMethod);
                    if (!isStaticMemberCall) {
                        std::unique_ptr<HIRExpr> recPtr;
                        Type recPtrT = mem->base->richType;
                        recPtrT.isReference = false;
                        if (!recPtrT.isPointer()) {
                            ++recPtrT.pointerDepth;
                        }
                        if (mem->resolvedDecl != nullptr) {
                            auto ac = std::make_unique<HIRCallExpr>();
                            ac->type = TypeKind::Int64;
                            ac->richType = mem->resolvedDecl->returnRichType;
                            ac->calleeSymbol = abi_.mangleItaniumSymbol(*mem->resolvedDecl);
                            const bool h = mem->base->richType.isReference
                                && dynamic_cast<const SubscriptExpr*>(mem->base) == nullptr;
                            ac->args.push_back(h ? lowerExpr(mem->base) : lowerLValueAddr(mem->base));
                            recPtrT = mem->resolvedDecl->returnRichType;
                            recPtr = std::move(ac);
                        } else {
                            const bool baseHoldsAddr = mem->isArrow
                                || (mem->base->richType.isReference && dynamic_cast<const SubscriptExpr*>(mem->base) == nullptr);
                            if (baseHoldsAddr) {
                                recPtr = lowerExpr(mem->base);
                            } else if (mem->base->isLValue) {
                                recPtr = lowerLValueAddr(mem->base);
                            } else if (mem->base->richType.base == BaseTypeKind::Struct && !mem->base->richType.isPointer()) {
                                // [ISO/IEC 14882:2024 §7.3.5] Struct prvalue already lowers to its materialized storage address.
                                recPtr = lowerExpr(mem->base);
                            } else {
                                Type tmpT = mem->base->richType;
                                tmpT.isReference = false;
                                const uint32_t tmpSlot = declareLocal(
                                    "__mem_tmp_" + std::to_string(func_.localTypes.size()),
                                    tmpT);
                                auto decl = std::make_unique<HIRVarDeclStmt>();
                                decl->localIndex = tmpSlot;
                                decl->type = tmpT.toTypeKind();
                                decl->richType = tmpT;
                                decl->initializer = lowerExpr(mem->base);
                                lamSeq = std::make_unique<HIRSeqExpr>();
                                lamSeq->type = call->inferredType;
                                lamSeq->richType = call->richType;
                                lamSeq->stmts.push_back(std::move(decl));
                                auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                                selfAddr->type = TypeKind::Int64;
                                selfAddr->richType = recPtrT;
                                selfAddr->localIndex = tmpSlot;
                                recPtr = std::move(selfAddr);
                            }
                        }
                        if (call->resolvedDecl != nullptr && !call->resolvedDecl->ownerStruct.empty()) {
                            Type ownerPtrT { };
                            ownerPtrT.base = BaseTypeKind::Struct;
                            ownerPtrT.structName = call->resolvedDecl->ownerStruct;
                            ownerPtrT.pointerDepth = 1;
                            recPtr = adjustStructPtrConversion(std::move(recPtr), recPtrT, ownerPtrT, false);
                        }
                        node->args.push_back(std::move(recPtr));
                        node->callArgABIs.push_back(SysVParamABI { });
                    }
                } else if (const auto* lamCallee = dynamic_cast<const LambdaExpr*>(call->calleeExpr)) {
                    const uint32_t lamSlot = declareLocal(
                        "__lambda_call_" + std::to_string(func_.localTypes.size()),
                        lamCallee->richType);
                    auto decl = std::make_unique<HIRVarDeclStmt>();
                    decl->localIndex = lamSlot;
                    decl->type = lamCallee->inferredType;
                    decl->richType = lamCallee->richType;
                    lamSeq = std::make_unique<HIRSeqExpr>();
                    lamSeq->type = call->inferredType;
                    lamSeq->richType = call->richType;
                    lamSeq->stmts.push_back(std::move(decl));
                    emitLambdaCaptures(lamCallee, lamSlot, lamSeq->stmts);
                    auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    selfAddr->type = TypeKind::Int64;
                    selfAddr->richType.base = BaseTypeKind::UInt64;
                    selfAddr->localIndex = lamSlot;
                    node->args.push_back(std::move(selfAddr));
                    node->callArgABIs.push_back(SysVParamABI { });
                } else if (const auto* refCallee = dynamic_cast<const DeclRefExpr*>(call->calleeExpr)) {
                    if (calleeDecl != nullptr && calleeDecl->isMemberMethod) {
                        node->args.push_back(lowerLValueAddr(refCallee));
                        node->callArgABIs.push_back(SysVParamABI { });
                    }
                } else if (call->calleeExpr != nullptr && calleeDecl != nullptr && calleeDecl->isMemberMethod) {
                    if (call->calleeExpr->isLValue) {
                        node->args.push_back(lowerLValueAddr(call->calleeExpr));
                        node->callArgABIs.push_back(SysVParamABI { });
                    } else {
                        Type tmpT = call->calleeExpr->richType;
                        tmpT.isReference = false;
                        const uint32_t tmpSlot = declareLocal(
                            "__functor_tmp_" + std::to_string(func_.localTypes.size()),
                            tmpT);
                        auto decl = std::make_unique<HIRVarDeclStmt>();
                        decl->localIndex = tmpSlot;
                        decl->type = tmpT.toTypeKind();
                        decl->richType = tmpT;
                        decl->initializer = lowerExpr(call->calleeExpr);
                        lamSeq = std::make_unique<HIRSeqExpr>();
                        lamSeq->type = call->inferredType;
                        lamSeq->richType = call->richType;
                        lamSeq->stmts.push_back(std::move(decl));
                        auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        selfAddr->type = TypeKind::Int64;
                        selfAddr->richType.base = BaseTypeKind::UInt64;
                        selfAddr->localIndex = tmpSlot;
                        node->args.push_back(std::move(selfAddr));
                        node->callArgABIs.push_back(SysVParamABI { });
                    }
                }

                const size_t paramOffset = (calleeDecl != nullptr && !calleeDecl->params.empty()
                                               && calleeDecl->params[0].isExplicitObject)
                    ? 1u
                    : 0u;
                for (size_t i = 0; i < call->args.size(); ++i) {
                    const Expr* arg = call->args[i];
                    const size_t paramIdx = i + paramOffset;
                    if (calleeDecl != nullptr && paramIdx < calleeDecl->params.size()) {
                        const Type& pT = calleeDecl->params[paramIdx].richType;
                        node->args.push_back(lowerArgForParam(arg, pT));
                        SysVParamABI argABI = abi_.classifySysVType(pT, &tu_);
                        if (argABI.isAggregate && argABI.isNonTrivialForCalls) {
                            argABI = SysVParamABI { };
                        }
                        node->callArgABIs.push_back(argABI);
                    } else {
                        auto [promoted, promT] = lowerVariadicEllipsisArg(arg);
                        node->args.push_back(std::move(promoted));
                        node->callArgABIs.push_back(abi_.classifySysVType(promT, &tu_));
                    }
                }
                if (lamSeq != nullptr) {
                    if (retAggABI.isAggregate) {
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(node);
                        lamSeq->stmts.push_back(std::move(es));
                        auto outAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        outAddr->type = TypeKind::Int64;
                        outAddr->richType.base = BaseTypeKind::UInt64;
                        outAddr->localIndex = aggRetSlot;
                        lamSeq->result = std::move(outAddr);
                    } else {
                        lamSeq->result = std::move(node);
                    }
                    return lamSeq;
                }
                return node;
            }
            return nullptr;
        }

        /**
         * @brief Lower an AST statement to an owned HIRStmt.
         * @param stmt Input AST statement.
         * @return Owned lowered HIRStmt.
         */
        std::unique_ptr<HIRStmt> lowerStmt(const Stmt* stmt)
        {
            if (dynamic_cast<const StaticAssertDecl*>(stmt) != nullptr) {
                return std::make_unique<HIRBlockStmt>();
            }
            if (const auto* varDecl = dynamic_cast<const VarDeclStmt*>(stmt)) {
                if ((varDecl->isStatic || varDecl->isThreadLocal) && activeFuncDecl_ != nullptr) {
                    const uint32_t disambig = staticLocalDisambig_[varDecl->name]++;
                    const std::string varSym = abi_.mangleStaticLocalSymbol(*activeFuncDecl_, varDecl->name, disambig);
                    const std::string guardSym = abi_.mangleGuardSymbol(*activeFuncDecl_, varDecl->name, disambig);
                    const bool isTls = varDecl->isThreadLocal;
                    const SectionKind bssSec = isTls ? SectionKind::TBss : SectionKind::Bss;
                    const SectionKind dataSec = isTls ? SectionKind::TData : SectionKind::Data;
                    const SectionKind rodataSec = isTls ? SectionKind::TData : SectionKind::Rodata;
                    const uint64_t objSz = std::max<uint64_t>(1u, sizeOfType(varDecl->richType));
                    const uint64_t objAlign = varDecl->alignAsBytes > 0 ? varDecl->alignAsBytes : std::max<uint64_t>(1u, varDecl->richType.scalarAlignBytes());
                    const bool fnIsLocal = activeFuncDecl_->isStatic && activeFuncDecl_->ownerStruct.empty();
                    const bool fnIsWeak = !fnIsLocal
                        && (activeFuncDecl_->isInline || activeFuncDecl_->isConstexpr || activeFuncDecl_->isConsteval
                            || activeFuncDecl_->isTemplateInstantiation || activeFuncDecl_->isConstructor
                            || activeFuncDecl_->isDestructor || !activeFuncDecl_->ownerStruct.empty());
                    const std::string varComdat = fnIsWeak ? varSym : std::string { };
                    const std::string guardComdat = fnIsWeak ? guardSym : std::string { };
                    staticLocalSymbols_[varDecl->name] = varSym;
                    const StructDecl* staticSd = (!varDecl->richType.isPointer()
                                                     && !varDecl->richType.isReference
                                                     && !varDecl->richType.isArray()
                                                     && varDecl->richType.base == BaseTypeKind::Struct)
                        ? findStructDecl(tu_, varDecl->richType.structName)
                        : nullptr;
                    const bool needsDtor = (staticSd != nullptr && staticSd->hasDestructor && staticSd->destructor != nullptr);
                    const bool hasDefaultCtor = (staticSd != nullptr
                        && symbols_.find(staticSd->qualifiedName + "::__ctor#0") != symbols_.end());
                    const bool hasNsdmi = (staticSd != nullptr && structHasAnyNsdmi(staticSd));

                    auto makeEmptyBlock = []() { return std::make_unique<HIRBlockStmt>(); };

                    auto appendStaticScalar = [&](std::vector<uint8_t>& outBytes, const Expr* e, uint64_t width) -> bool {
                        uint64_t bits = 0u;
                        bool ok = false;
                        if (const auto* il = dynamic_cast<const IntLiteralExpr*>(e)) {
                            bits = static_cast<uint64_t>(il->value);
                            ok = true;
                        } else if (const auto* bl = dynamic_cast<const BoolLiteralExpr*>(e)) {
                            bits = bl->value ? 1u : 0u;
                            ok = true;
                        } else if (const auto* fl = dynamic_cast<const FloatLiteralExpr*>(e)) {
                            if (width == 4u) {
                                const float fv = static_cast<float>(fl->value);
                                uint32_t u32 = 0u;
                                std::memcpy(&u32, &fv, sizeof(u32));
                                bits = u32;
                            } else {
                                std::memcpy(&bits, &fl->value, sizeof(bits));
                            }
                            ok = true;
                        } else if (const auto* un = dynamic_cast<const UnaryExpr*>(e);
                            un != nullptr && un->op == UnaryOp::Negate) {
                            if (const auto* uil = dynamic_cast<const IntLiteralExpr*>(un->operand)) {
                                bits = static_cast<uint64_t>(-uil->value);
                                ok = true;
                            } else if (const auto* ufl = dynamic_cast<const FloatLiteralExpr*>(un->operand)) {
                                const double dv = -ufl->value;
                                if (width == 4u) {
                                    const float fv = static_cast<float>(dv);
                                    uint32_t u32 = 0u;
                                    std::memcpy(&u32, &fv, sizeof(u32));
                                    bits = u32;
                                } else {
                                    std::memcpy(&bits, &dv, sizeof(bits));
                                }
                                ok = true;
                            }
                        } else if (e != nullptr && e->hasConstValue) {
                            bits = static_cast<uint64_t>(e->constValue);
                            ok = true;
                        }
                        if (!ok) {
                            return false;
                        }
                        for (uint64_t b = 0u; b < width; ++b) {
                            outBytes.push_back(static_cast<uint8_t>((bits >> (b * 8u)) & 0xFFu));
                        }
                        return true;
                    };

                    // Case A: static [const] char/uint8_t arr[] = "literal";
                    if (varDecl->richType.isArray() && varDecl->richType.pointerDepth == 0
                        && (varDecl->richType.base == BaseTypeKind::Int8
                            || varDecl->richType.base == BaseTypeKind::UInt8
                            || varDecl->richType.base == BaseTypeKind::Char8)) {
                        if (const auto* sl = dynamic_cast<const StringLiteralExpr*>(varDecl->initializer)) {
                            std::vector<uint8_t> initBytes(sl->value.begin(), sl->value.end());
                            initBytes.push_back(0u);
                            while (initBytes.size() < objSz) {
                                initBytes.push_back(0u);
                            }
                            if (initBytes.size() > objSz) {
                                initBytes.resize(objSz);
                            }
                            const SectionKind sec = varDecl->richType.isConst ? rodataSec : dataSec;
                            module_.globals.push_back(HIRGlobal { varSym, sec, objSz, objAlign, std::move(initBytes), { }, varComdat, fnIsWeak, fnIsLocal });
                            return makeEmptyBlock();
                        }
                    }

                    // Case B & C: compile-time constant zero, scalar, or integral/char array InitListExpr.
                    if (varDecl->resolvedDecl == nullptr && !needsDtor && !hasDefaultCtor && !hasNsdmi) {
                        if (varDecl->initializer == nullptr && varDecl->initValues.empty()) {
                            module_.globals.push_back(HIRGlobal { varSym, bssSec, objSz, objAlign, { }, { }, varComdat, fnIsWeak, fnIsLocal });
                            return makeEmptyBlock();
                        }
                        const auto emitStaticArrayInit = [&](const std::vector<Expr*>& elems) -> bool {
                            if (!varDecl->richType.isArray() || varDecl->richType.pointerDepth != 0) {
                                return false;
                            }
                            Type elemT = varDecl->richType;
                            elemT.arrayLength = 0;
                            if (!elemT.isIntegral() && elemT.base != BaseTypeKind::Bool) {
                                return false;
                            }
                            const uint64_t elemW = std::max<uint64_t>(1u, varDecl->richType.scalarSizeBytes());
                            std::vector<uint8_t> initBytes;
                            initBytes.reserve(objSz);
                            for (const Expr* el : elems) {
                                if (!appendStaticScalar(initBytes, el, elemW)) {
                                    return false;
                                }
                            }
                            while (initBytes.size() < objSz) {
                                initBytes.push_back(0u);
                            }
                            if (initBytes.size() > objSz) {
                                initBytes.resize(objSz);
                            }
                            const SectionKind sec = varDecl->richType.isConst ? rodataSec : dataSec;
                            module_.globals.push_back(HIRGlobal { varSym, sec, objSz, objAlign, std::move(initBytes), { }, varComdat, fnIsWeak, fnIsLocal });
                            return true;
                        };
                        if (varDecl->initializer == nullptr && !varDecl->initValues.empty()) {
                            if (emitStaticArrayInit(varDecl->initValues)) {
                                return makeEmptyBlock();
                            }
                        } else if (const auto* il = dynamic_cast<const InitListExpr*>(varDecl->initializer)) {
                            if (il->elements.empty()) {
                                module_.globals.push_back(HIRGlobal { varSym, bssSec, objSz, objAlign, { }, { }, varComdat, fnIsWeak, fnIsLocal });
                                return makeEmptyBlock();
                            }
                            if (emitStaticArrayInit(il->elements)) {
                                return makeEmptyBlock();
                            }
                        } else if (varDecl->initValues.empty() && !varDecl->richType.isArray() && varDecl->richType.base != BaseTypeKind::Struct) {
                            std::vector<uint8_t> initBytes;
                            const uint64_t width = std::max<uint64_t>(1u, std::min<uint64_t>(8u, objSz));
                            if (appendStaticScalar(initBytes, varDecl->initializer, width)) {
                                bool allZero = true;
                                for (uint8_t b : initBytes) {
                                    if (b != 0u) {
                                        allZero = false;
                                        break;
                                    }
                                }
                                if (allZero) {
                                    module_.globals.push_back(HIRGlobal { varSym, bssSec, objSz, objAlign, { }, { }, varComdat, fnIsWeak, fnIsLocal });
                                } else {
                                    while (initBytes.size() < objSz) {
                                        initBytes.push_back(0u);
                                    }
                                    const SectionKind sec = varDecl->richType.isConst ? rodataSec : dataSec;
                                    module_.globals.push_back(HIRGlobal { varSym, sec, objSz, objAlign, std::move(initBytes), { }, varComdat, fnIsWeak, fnIsLocal });
                                }
                                return makeEmptyBlock();
                            }
                        }
                    }

                    // Case D: dynamic static local initialization.
                    module_.globals.push_back(HIRGlobal { varSym, bssSec, objSz, objAlign, { }, { }, varComdat, fnIsWeak, fnIsLocal });
                    module_.globals.push_back(HIRGlobal { guardSym, bssSec, 8u, 8u, { }, { }, guardComdat, fnIsWeak, fnIsLocal });

                    auto block = std::make_unique<HIRBlockStmt>();
                    // [Itanium C++ ABI §3.3.2] Fast-path guard byte check + acquire/release (atomic CAS in freestanding mode).
                    auto makeGuardAddr = [&]() {
                        auto g = std::make_unique<HIRGlobalAddrExpr>();
                        g->type = TypeKind::Int64;
                        g->richType.base = BaseTypeKind::UInt64;
                        g->symbolName = guardSym;
                        g->isThreadLocal = isTls;
                        return g;
                    };
                    auto makeGuardByteLoad = [&]() {
                        auto gb = std::make_unique<HIRLoadMemExpr>();
                        gb->type = TypeKind::Int32;
                        gb->richType.base = BaseTypeKind::UInt8;
                        gb->address = makeGuardAddr();
                        gb->sizeBytes = 1u;
                        gb->isSigned = false;
                        return gb;
                    };
                    auto gByte = makeGuardByteLoad();
                    auto zero1 = std::make_unique<HIRIntConst>();
                    zero1->type = TypeKind::Int32;
                    zero1->richType.base = BaseTypeKind::UInt8;
                    zero1->value = 0;
                    auto needCheck = std::make_unique<HIRBinaryExpr>();
                    needCheck->type = TypeKind::Bool;
                    needCheck->richType = Type::fromTypeKind(TypeKind::Bool);
                    needCheck->op = BinaryOp::Eq;
                    needCheck->lhs = std::move(gByte);
                    needCheck->rhs = std::move(zero1);

                    auto outerIf = std::make_unique<HIRIfStmt>();
                    outerIf->condition = std::move(needCheck);

                    auto innerIf = std::make_unique<HIRIfStmt>();
                    if (isTls) {
                        auto oneConst = std::make_unique<HIRIntConst>();
                        oneConst->type = TypeKind::Int32;
                        oneConst->richType = Type::fromTypeKind(TypeKind::Int32);
                        oneConst->value = 1;
                        innerIf->condition = std::move(oneConst);
                    } else if (abi_.target().isFreestanding) {
                        const uint32_t expSlot = declareLocal("__centurion_guard_exp_" + std::to_string(disambig), Type::fromTypeKind(TypeKind::Int64));
                        auto expDecl = std::make_unique<HIRVarDeclStmt>();
                        expDecl->localIndex = expSlot;
                        expDecl->type = TypeKind::Int64;
                        expDecl->richType = Type::fromTypeKind(TypeKind::Int64);
                        auto zeroExp = std::make_unique<HIRIntConst>();
                        zeroExp->type = TypeKind::Int64;
                        zeroExp->richType = Type::fromTypeKind(TypeKind::Int64);
                        zeroExp->value = 0;
                        expDecl->initializer = std::move(zeroExp);
                        outerIf->thenStmts.push_back(std::move(expDecl));

                        auto expAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        expAddr->type = TypeKind::Int64;
                        expAddr->richType.base = BaseTypeKind::UInt64;
                        expAddr->localIndex = expSlot;
                        auto twoVal = std::make_unique<HIRIntConst>();
                        twoVal->type = TypeKind::Int64;
                        twoVal->richType = Type::fromTypeKind(TypeKind::Int64);
                        twoVal->value = 2;
                        auto cas = std::make_unique<HIRAtomicExpr>();
                        cas->type = TypeKind::Bool;
                        cas->richType = Type::fromTypeKind(TypeKind::Bool);
                        cas->op = HIRAtomicOp::CompareExchange;
                        cas->ptr = makeGuardAddr();
                        cas->expectedPtr = std::move(expAddr);
                        cas->value = std::move(twoVal);
                        cas->memoryOrder = 5;
                        cas->sizeBytes = 8u;
                        innerIf->condition = std::move(cas);
                    } else {
                        auto acq = std::make_unique<HIRCallExpr>();
                        acq->type = TypeKind::Int32;
                        acq->richType = Type::fromTypeKind(TypeKind::Int32);
                        acq->calleeSymbol = "__cxa_guard_acquire";
                        acq->args.push_back(makeGuardAddr());
                        acq->callArgABIs.push_back(SysVParamABI { });

                        auto zeroAcq = std::make_unique<HIRIntConst>();
                        zeroAcq->type = TypeKind::Int32;
                        zeroAcq->richType = Type::fromTypeKind(TypeKind::Int32);
                        zeroAcq->value = 0;
                        auto acqOk = std::make_unique<HIRBinaryExpr>();
                        acqOk->type = TypeKind::Bool;
                        acqOk->richType = Type::fromTypeKind(TypeKind::Bool);
                        acqOk->op = BinaryOp::Ne;
                        acqOk->lhs = std::move(acq);
                        acqOk->rhs = std::move(zeroAcq);
                        innerIf->condition = std::move(acqOk);
                    }

                    auto makeVarAddr = [&]() {
                        auto a = std::make_unique<HIRGlobalAddrExpr>();
                        a->type = TypeKind::Int64;
                        a->richType.base = BaseTypeKind::UInt64;
                        a->symbolName = varSym;
                        a->isThreadLocal = isTls;
                        return a;
                    };

                    const bool isGuaranteedCopyElision = varDecl->resolvedDecl != nullptr
                        && varDecl->resolvedDecl->isConstructor
                        && varDecl->resolvedDecl->params.size() == 1u
                        && varDecl->initializer != nullptr
                        && !varDecl->initializer->isLValue
                        && !varDecl->initializer->richType.isReference
                        && varDecl->initializer->richType.base == BaseTypeKind::Struct
                        && varDecl->initializer->richType.structName == varDecl->richType.structName;
                    if (varDecl->resolvedDecl != nullptr && !isGuaranteedCopyElision) {
                        auto ccall = std::make_unique<HIRCallExpr>();
                        ccall->type = TypeKind::Void;
                        ccall->richType = Type::fromTypeKind(TypeKind::Void);
                        ccall->calleeSymbol = varDecl->resolvedDecl->isConstructor
                            ? abi_.mangleCtorSymbol(*varDecl->resolvedDecl, CtorDtorVariant::Complete)
                            : abi_.mangleItaniumSymbol(*varDecl->resolvedDecl);
                        ccall->args.push_back(makeVarAddr());
                        ccall->callArgABIs.push_back(SysVParamABI { });
                        if (varDecl->initializer != nullptr && !varDecl->resolvedDecl->params.empty()) {
                            ccall->args.push_back(lowerArgForParam(varDecl->initializer, varDecl->resolvedDecl->params[0].richType));
                            ccall->callArgABIs.push_back(classifyCallArgABI(varDecl->resolvedDecl->params[0].richType));
                        } else if (!varDecl->initValues.empty()) {
                            for (size_t ai = 0; ai < varDecl->initValues.size(); ++ai) {
                                if (ai < varDecl->resolvedDecl->params.size()) {
                                    const Type& pT = varDecl->resolvedDecl->params[ai].richType;
                                    ccall->args.push_back(lowerArgForParam(varDecl->initValues[ai], pT));
                                    ccall->callArgABIs.push_back(classifyCallArgABI(pT));
                                } else {
                                    ccall->args.push_back(lowerExpr(varDecl->initValues[ai]));
                                    ccall->callArgABIs.push_back(SysVParamABI { });
                                }
                            }
                            for (size_t ai = varDecl->initValues.size(); ai < varDecl->resolvedDecl->params.size(); ++ai) {
                                const ParamDecl& pd = varDecl->resolvedDecl->params[ai];
                                if (pd.defaultValue == nullptr) {
                                    break;
                                }
                                ccall->args.push_back(lowerArgForParam(pd.defaultValue, pd.richType));
                                ccall->callArgABIs.push_back(classifyCallArgABI(pd.richType));
                            }
                        }
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(ccall);
                        innerIf->thenStmts.push_back(std::move(es));
                    } else if (varDecl->initializer == nullptr && varDecl->initValues.empty() && hasDefaultCtor) {
                        auto ccall = std::make_unique<HIRCallExpr>();
                        ccall->type = TypeKind::Void;
                        ccall->richType = Type::fromTypeKind(TypeKind::Void);
                        ccall->calleeSymbol = symbols_.at(staticSd->qualifiedName + "::__ctor#0");
                        ccall->args.push_back(makeVarAddr());
                        ccall->callArgABIs.push_back(SysVParamABI { });
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(ccall);
                        innerIf->thenStmts.push_back(std::move(es));
                    } else if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer()
                        && !varDecl->richType.isReference && varDecl->initializer != nullptr) {
                        emitCopyBytes(makeVarAddr(), lowerStructAddr(varDecl->initializer), objSz, innerIf->thenStmts);
                    } else if (varDecl->initializer != nullptr) {
                        auto st = std::make_unique<HIRStoreMemExpr>();
                        st->type = varDecl->type;
                        st->richType = varDecl->richType;
                        st->address = makeVarAddr();
                        st->value = wrapImplicitCast(lowerExpr(varDecl->initializer), varDecl->richType);
                        st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, objSz)));
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(st);
                        innerIf->thenStmts.push_back(std::move(es));
                    }

                    if (needsDtor && !abi_.target().isFreestanding) {
                        // [ISO/IEC 14882:2024 §6.9.3.4] Register block-scope static or TLS destructor for reverse-order exit.
                        auto atexitCall = std::make_unique<HIRCallExpr>();
                        atexitCall->type = TypeKind::Int32;
                        atexitCall->richType = Type::fromTypeKind(TypeKind::Int32);
                        atexitCall->calleeSymbol = isTls ? "__cxa_thread_atexit" : "__cxa_atexit";
                        auto dtorAddr = std::make_unique<HIRGlobalAddrExpr>();
                        dtorAddr->type = TypeKind::Int64;
                        dtorAddr->richType.base = BaseTypeKind::UInt64;
                        dtorAddr->symbolName = abi_.mangleDtorSymbol(*staticSd->destructor, CtorDtorVariant::Complete);
                        atexitCall->args.push_back(std::move(dtorAddr));
                        atexitCall->callArgABIs.push_back(SysVParamABI { });
                        atexitCall->args.push_back(makeVarAddr());
                        atexitCall->callArgABIs.push_back(SysVParamABI { });
                        auto nullDso = std::make_unique<HIRIntConst>();
                        nullDso->type = TypeKind::Int64;
                        nullDso->richType.base = BaseTypeKind::UInt64;
                        nullDso->value = 0;
                        atexitCall->args.push_back(std::move(nullDso));
                        atexitCall->callArgABIs.push_back(SysVParamABI { });
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(atexitCall);
                        innerIf->thenStmts.push_back(std::move(es));
                    }

                    if (isTls) {
                        auto doneVal = std::make_unique<HIRIntConst>();
                        doneVal->type = TypeKind::Int32;
                        doneVal->richType.base = BaseTypeKind::UInt8;
                        doneVal->value = 1;
                        auto relSt = std::make_unique<HIRStoreMemExpr>();
                        relSt->type = TypeKind::Int32;
                        relSt->richType.base = BaseTypeKind::UInt8;
                        relSt->address = makeGuardAddr();
                        relSt->value = std::move(doneVal);
                        relSt->sizeBytes = 1u;
                        auto relS = std::make_unique<HIRExprStmt>();
                        relS->expr = std::move(relSt);
                        innerIf->thenStmts.push_back(std::move(relS));
                    } else if (abi_.target().isFreestanding) {
                        auto doneVal = std::make_unique<HIRIntConst>();
                        doneVal->type = TypeKind::Int64;
                        doneVal->richType = Type::fromTypeKind(TypeKind::Int64);
                        doneVal->value = 1;
                        auto relSt = std::make_unique<HIRStoreMemExpr>();
                        relSt->type = TypeKind::Int64;
                        relSt->richType = Type::fromTypeKind(TypeKind::Int64);
                        relSt->address = makeGuardAddr();
                        relSt->value = std::move(doneVal);
                        relSt->sizeBytes = 8u;
                        auto relS = std::make_unique<HIRExprStmt>();
                        relS->expr = std::move(relSt);
                        innerIf->thenStmts.push_back(std::move(relS));

                        auto spinCond = std::make_unique<HIRBinaryExpr>();
                        spinCond->type = TypeKind::Bool;
                        spinCond->richType = Type::fromTypeKind(TypeKind::Bool);
                        spinCond->op = BinaryOp::Ne;
                        spinCond->lhs = makeGuardByteLoad();
                        auto oneByte = std::make_unique<HIRIntConst>();
                        oneByte->type = TypeKind::Int32;
                        oneByte->richType.base = BaseTypeKind::UInt8;
                        oneByte->value = 1;
                        spinCond->rhs = std::move(oneByte);
                        auto spinLoop = std::make_unique<HIRWhileStmt>();
                        spinLoop->condition = std::move(spinCond);
                        innerIf->elseStmts.push_back(std::move(spinLoop));
                    } else {
                        auto rel = std::make_unique<HIRCallExpr>();
                        rel->type = TypeKind::Void;
                        rel->richType = Type::fromTypeKind(TypeKind::Void);
                        rel->calleeSymbol = "__cxa_guard_release";
                        rel->args.push_back(makeGuardAddr());
                        rel->callArgABIs.push_back(SysVParamABI { });
                        auto relS = std::make_unique<HIRExprStmt>();
                        relS->expr = std::move(rel);
                        innerIf->thenStmts.push_back(std::move(relS));
                    }

                    outerIf->thenStmts.push_back(std::move(innerIf));
                    block->stmts.push_back(std::move(outerIf));
                    return block;
                }

                auto node = std::make_unique<HIRVarDeclStmt>();
                node->type = varDecl->type;
                node->richType = varDecl->richType;
                const uint32_t slotIdx = declareLocal(varDecl->name, varDecl->richType);
                node->localIndex = slotIdx;
                if (!varDecl->asmRegister.empty()) {
                    asmRegBindings_[varDecl->name] = varDecl->asmRegister;
                }

                auto trackDestructor = [&]() {
                    if (!varDecl->richType.isPointer() && !varDecl->richType.isReference
                        && varDecl->richType.base == BaseTypeKind::Struct && !dtorScopes_.empty()) {
                        const StructDecl* sd = findStructDecl(tu_, varDecl->richType.structName);
                        if (sd != nullptr && sd->hasDestructor) {
                            dtorScopes_.back().push_back(ScopeDtorEntry {
                                slotIdx,
                                sd->qualifiedName,
                                varDecl->richType.arrayLength });
                        }
                    }
                };

                if (varDecl->initializer != nullptr) {
                    if (const auto* lamInit = dynamic_cast<const LambdaExpr*>(varDecl->initializer)) {
                        auto block = std::make_unique<HIRBlockStmt>();
                        block->stmts.push_back(std::move(node));
                        emitLambdaCaptures(lamInit, slotIdx, block->stmts);
                        trackDestructor();
                        return block;
                    }
                    const bool isGuaranteedCopyElision = varDecl->resolvedDecl != nullptr
                        && varDecl->resolvedDecl->isConstructor
                        && varDecl->resolvedDecl->params.size() == 1u
                        && varDecl->initializer != nullptr
                        && !varDecl->initializer->isLValue
                        && !varDecl->initializer->richType.isReference
                        && varDecl->initializer->richType.base == BaseTypeKind::Struct
                        && varDecl->initializer->richType.structName == varDecl->richType.structName;
                    if (varDecl->resolvedDecl != nullptr && !isGuaranteedCopyElision) {
                        const FunctionDecl* ctorDecl = varDecl->resolvedDecl;
                        auto block = std::make_unique<HIRBlockStmt>();
                        block->stmts.push_back(std::move(node));
                        auto ccall = std::make_unique<HIRCallExpr>();
                        ccall->type = TypeKind::Void;
                        ccall->richType = Type::fromTypeKind(TypeKind::Void);
                        ccall->calleeSymbol = abi_.mangleItaniumSymbol(*ctorDecl);
                        auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        selfAddr->type = TypeKind::Int64;
                        selfAddr->richType.base = BaseTypeKind::UInt64;
                        selfAddr->localIndex = slotIdx;
                        ccall->args.push_back(std::move(selfAddr));
                        ccall->callArgABIs.push_back(SysVParamABI { });
                        appendCallArgWithABI(*ccall, varDecl->initializer, ctorDecl, 0u);
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(ccall);
                        block->stmts.push_back(std::move(es));
                        trackDestructor();
                        return block;
                    }
                    if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer()
                        && !varDecl->richType.isReference && !varDecl->richType.isArray()) {
                        auto block = std::make_unique<HIRBlockStmt>();
                        block->stmts.push_back(std::move(node));
                        auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        dstAddr->type = TypeKind::Int64;
                        dstAddr->richType.base = BaseTypeKind::UInt64;
                        dstAddr->localIndex = slotIdx;
                        if (!varDecl->initializer->isLValue && !varDecl->initializer->richType.isReference
                            && dynamic_cast<const CallExpr*>(varDecl->initializer) != nullptr) {
                            // [ISO/IEC 14882:2024 §11.9.3] Construct prvalue directly into local slot.
                            directStructDest_ = std::move(dstAddr);
                            directStructConsumed_ = false;
                            auto initExpr = lowerExpr(varDecl->initializer);
                            directStructDest_.reset();
                            if (directStructConsumed_) {
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(initExpr);
                                block->stmts.push_back(std::move(es));
                                trackDestructor();
                                return block;
                            }
                            dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                            dstAddr->type = TypeKind::Int64;
                            dstAddr->richType.base = BaseTypeKind::UInt64;
                            dstAddr->localIndex = slotIdx;
                            emitCopyBytes(
                                std::move(dstAddr),
                                std::move(initExpr),
                                sizeOfType(varDecl->richType),
                                block->stmts);
                            trackDestructor();
                            return block;
                        }
                        emitCopyBytes(
                            std::move(dstAddr),
                            lowerStructAddr(varDecl->initializer),
                            sizeOfType(varDecl->richType),
                            block->stmts);
                        trackDestructor();
                        return block;
                    }
                    if (varDecl->richType.isArray() && !varDecl->richType.isReference
                        && varDecl->richType.pointerDepth == 0) {
                        if (const auto* strLit = dynamic_cast<const StringLiteralExpr*>(varDecl->initializer);
                            strLit != nullptr) {
                            // [ISO/IEC 14882:2024 §9.4.3] Copy string literal bytes into local character array storage and zero-pad remainder.
                            auto block = std::make_unique<HIRBlockStmt>();
                            block->stmts.push_back(std::move(node));
                            const uint64_t totalSz = sizeOfType(varDecl->richType);
                            const uint64_t copyLen = std::min<uint64_t>(
                                totalSz, static_cast<uint64_t>(strLit->value.size()) + 1u);
                            auto makeLocalAddr = [&]() {
                                auto a = std::make_unique<HIRAddrOfLocalExpr>();
                                a->type = TypeKind::Int64;
                                a->richType.base = BaseTypeKind::UInt64;
                                a->localIndex = slotIdx;
                                return a;
                            };
                            if (totalSz > copyLen) {
                                emitZeroBytes(makeLocalAddr(), totalSz, block->stmts);
                            }
                            emitCopyBytes(makeLocalAddr(), lowerExpr(strLit), copyLen, block->stmts);
                            return block;
                        }
                    }
                    node->initializer = (varDecl->richType.isReference
                                            && dynamic_cast<const CallExpr*>(varDecl->initializer) == nullptr)
                        ? adjustStructPtrConversion(
                              lowerLValueAddr(varDecl->initializer),
                              varDecl->initializer->richType,
                              varDecl->richType,
                              false)
                        : wrapImplicitCast(lowerExpr(varDecl->initializer), varDecl->richType);
                    trackDestructor();
                    return node;
                }
                if (varDecl->initValues.empty()) {
                    if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer()
                        && !varDecl->richType.isReference && varDecl->richType.isArray()) {
                        const StructDecl* sd = findStructDecl(tu_, varDecl->richType.structName);
                        const auto ctorItExact = symbols_.find(varDecl->richType.structName + "::__ctor#0");
                        if (ctorItExact != symbols_.end() && sd != nullptr) {
                            auto block = std::make_unique<HIRBlockStmt>();
                            block->stmts.push_back(std::move(node));
                            const uint64_t elemSz = sd->sizeBytes == 0 ? 1u : sd->sizeBytes;
                            for (uint64_t idx = 0; idx < varDecl->richType.arrayLength; ++idx) {
                                auto call = std::make_unique<HIRCallExpr>();
                                call->type = TypeKind::Void;
                                call->richType = Type::fromTypeKind(TypeKind::Void);
                                call->calleeSymbol = ctorItExact->second;
                                call->args.push_back(makeElemPtr(slotIdx, idx * elemSz));
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(call);
                                block->stmts.push_back(std::move(es));
                            }
                            trackDestructor();
                            return block;
                        }
                    }
                    if (varDecl->richType.isArray() && !varDecl->richType.isReference && varDecl->hasBraceInit) {
                        auto block = std::make_unique<HIRBlockStmt>();
                        block->stmts.push_back(std::move(node));
                        auto zeroBase = std::make_unique<HIRAddrOfLocalExpr>();
                        zeroBase->type = TypeKind::Int64;
                        zeroBase->richType.base = BaseTypeKind::UInt64;
                        zeroBase->localIndex = slotIdx;
                        emitZeroBytes(std::move(zeroBase), sizeOfType(varDecl->richType), block->stmts);
                        trackDestructor();
                        return block;
                    }
                    if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer()
                        && !varDecl->richType.isReference && !varDecl->richType.isArray()) {
                        const StructDecl* sd = findStructDecl(tu_, varDecl->richType.structName);
                        const auto ctorItExact = symbols_.find(varDecl->richType.structName + "::__ctor#0");
                        if (ctorItExact != symbols_.end()) {
                            auto block = std::make_unique<HIRBlockStmt>();
                            block->stmts.push_back(std::move(node));
                            auto call = std::make_unique<HIRCallExpr>();
                            call->type = TypeKind::Void;
                            call->richType = Type::fromTypeKind(TypeKind::Void);
                            call->calleeSymbol = ctorItExact->second;
                            auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                            selfAddr->type = TypeKind::Int64;
                            selfAddr->richType.base = BaseTypeKind::UInt64;
                            selfAddr->localIndex = slotIdx;
                            call->args.push_back(std::move(selfAddr));
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(call);
                            block->stmts.push_back(std::move(es));
                            trackDestructor();
                            return block;
                        }
                        const bool hasNsdmi = structHasAnyNsdmi(sd);
                        if (varDecl->hasBraceInit || hasNsdmi || (sd != nullptr && sd->isPolymorphic)) {
                            auto block = std::make_unique<HIRBlockStmt>();
                            block->stmts.push_back(std::move(node));
                            if (varDecl->hasBraceInit) {
                                // [ISO/IEC 14882:2024 §9.4.1] Value-initialize aggregate storage to zero.
                                auto zeroBase = std::make_unique<HIRAddrOfLocalExpr>();
                                zeroBase->type = TypeKind::Int64;
                                zeroBase->richType.base = BaseTypeKind::UInt64;
                                zeroBase->localIndex = slotIdx;
                                emitZeroBytes(std::move(zeroBase), sizeOfType(varDecl->richType), block->stmts);
                            }
                            if (sd != nullptr) {
                                emitStructDefaultMemberInits(sd, slotIdx, 0u, { }, varDecl->hasBraceInit, block->stmts);
                            }
                            if (sd != nullptr && sd->isPolymorphic) {
                                auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                                selfAddr->type = TypeKind::Int64;
                                selfAddr->richType.base = BaseTypeKind::UInt64;
                                selfAddr->localIndex = slotIdx;

                                auto ztvAddr = std::make_unique<HIRGlobalAddrExpr>();
                                ztvAddr->type = TypeKind::Int64;
                                ztvAddr->richType.base = BaseTypeKind::UInt64;
                                ztvAddr->symbolName = abi_.mangleVtableSymbol(sd->qualifiedName);

                                auto off = std::make_unique<HIRIntConst>();
                                off->type = TypeKind::Int64;
                                off->richType.base = BaseTypeKind::UInt64;
                                off->value = 16;

                                auto vptrVal = std::make_unique<HIRBinaryExpr>();
                                vptrVal->type = TypeKind::Int64;
                                vptrVal->richType.base = BaseTypeKind::UInt64;
                                vptrVal->op = BinaryOp::Add;
                                vptrVal->lhs = std::move(ztvAddr);
                                vptrVal->rhs = std::move(off);

                                auto store = std::make_unique<HIRStoreMemExpr>();
                                store->type = TypeKind::Int64;
                                store->richType.base = BaseTypeKind::UInt64;
                                store->address = std::move(selfAddr);
                                store->value = std::move(vptrVal);
                                store->sizeBytes = 8;

                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(store);
                                block->stmts.push_back(std::move(es));
                            }
                            trackDestructor();
                            return block;
                        }
                    }
                    if (varDecl->hasBraceInit && !varDecl->richType.isArray() && !varDecl->richType.isReference
                        && (varDecl->richType.isPointer() || varDecl->richType.base != BaseTypeKind::Struct)) {
                        if (varDecl->richType.base == BaseTypeKind::Bool && !varDecl->richType.isPointer()) {
                            auto b = std::make_unique<HIRBoolConst>();
                            b->type = TypeKind::Bool;
                            b->richType = varDecl->richType;
                            b->value = false;
                            node->initializer = std::move(b);
                        } else if (varDecl->richType.isFloatingPoint()) {
                            auto f = std::make_unique<HIRFloatConst>();
                            f->type = varDecl->richType.toTypeKind();
                            f->richType = varDecl->richType;
                            f->value = 0.0;
                            f->isFloat32 = (varDecl->richType.base == BaseTypeKind::Float32);
                            node->initializer = std::move(f);
                        } else {
                            auto z = std::make_unique<HIRIntConst>();
                            z->type = varDecl->richType.toTypeKind();
                            z->richType = varDecl->richType;
                            z->value = 0;
                            node->initializer = std::move(z);
                        }
                    }
                    trackDestructor();
                    return node;
                }

                if (!varDecl->richType.isArray() && !varDecl->richType.isReference
                    && (varDecl->richType.isPointer() || varDecl->richType.base != BaseTypeKind::Struct)
                    && varDecl->initValues.size() == 1u && varDecl->initValues[0] != nullptr) {
                    // [ISO/IEC 14882:2024 §9.4.5] Lower single-element scalar brace-initialization.
                    node->initializer = wrapImplicitCast(lowerExpr(varDecl->initValues[0]), varDecl->richType);
                    trackDestructor();
                    return node;
                }

                auto block = std::make_unique<HIRBlockStmt>();
                block->stmts.push_back(std::move(node));

                if (varDecl->richType.isArray()) {
                    Type elemT = varDecl->richType;
                    elemT.arrayLength = 0;
                    elemT.canonicalType = QualType { };
                    const uint64_t elemSz = std::max<uint64_t>(1u, sizeOfType(elemT));
                    if (elemSz == 1u && varDecl->initValues.size() == 1u) {
                        if (const auto* strLit = dynamic_cast<const StringLiteralExpr*>(varDecl->initValues[0]);
                            strLit != nullptr) {
                            // [ISO/IEC 14882:2024 §9.4.3] Copy string literal bytes into brace-initialized local character array.
                            const uint64_t totalSz = sizeOfType(varDecl->richType);
                            const uint64_t copyLen = std::min<uint64_t>(
                                totalSz, static_cast<uint64_t>(strLit->value.size()) + 1u);
                            auto makeLocalAddr = [&]() {
                                auto a = std::make_unique<HIRAddrOfLocalExpr>();
                                a->type = TypeKind::Int64;
                                a->richType.base = BaseTypeKind::UInt64;
                                a->localIndex = slotIdx;
                                return a;
                            };
                            if (totalSz > copyLen) {
                                emitZeroBytes(makeLocalAddr(), totalSz, block->stmts);
                            }
                            emitCopyBytes(makeLocalAddr(), lowerExpr(strLit), copyLen, block->stmts);
                            return block;
                        }
                    }
                    if (varDecl->initValues.size() < varDecl->richType.arrayLength) {
                        auto zeroBase = std::make_unique<HIRAddrOfLocalExpr>();
                        zeroBase->type = TypeKind::Int64;
                        zeroBase->richType.base = BaseTypeKind::UInt64;
                        zeroBase->localIndex = slotIdx;
                        emitZeroBytes(std::move(zeroBase), sizeOfType(varDecl->richType), block->stmts);
                    }
                    auto makeElemDst = [&](size_t idx) -> std::unique_ptr<HIRExpr> {
                        auto baseAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        baseAddr->type = TypeKind::Int64;
                        baseAddr->richType.base = BaseTypeKind::UInt64;
                        baseAddr->localIndex = slotIdx;
                        if (idx == 0) {
                            return baseAddr;
                        }
                        auto off = std::make_unique<HIRIntConst>();
                        off->type = TypeKind::Int64;
                        off->richType.base = BaseTypeKind::UInt64;
                        off->value = static_cast<int64_t>(idx * elemSz);
                        auto add = std::make_unique<HIRBinaryExpr>();
                        add->type = TypeKind::Int64;
                        add->richType.base = BaseTypeKind::UInt64;
                        add->op = BinaryOp::Add;
                        add->lhs = std::move(baseAddr);
                        add->rhs = std::move(off);
                        return add;
                    };
                    for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                        if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                            // [ISO/IEC 14882:2024 §9.4.2] Construct or copy struct array elements into their element slots.
                            if (varDecl->initValues[i] != nullptr && !varDecl->initValues[i]->isLValue
                                && !varDecl->initValues[i]->richType.isReference
                                && dynamic_cast<const CallExpr*>(varDecl->initValues[i]) != nullptr) {
                                directStructDest_ = makeElemDst(i);
                                directStructConsumed_ = false;
                                auto initExpr = lowerExpr(varDecl->initValues[i]);
                                directStructDest_.reset();
                                if (directStructConsumed_) {
                                    auto es = std::make_unique<HIRExprStmt>();
                                    es->expr = std::move(initExpr);
                                    block->stmts.push_back(std::move(es));
                                } else {
                                    emitCopyBytes(makeElemDst(i), std::move(initExpr), elemSz, block->stmts);
                                }
                            } else {
                                emitCopyBytes(makeElemDst(i), lowerStructAddr(varDecl->initValues[i]), elemSz, block->stmts);
                            }
                            continue;
                        }
                        auto store = std::make_unique<HIRStoreMemExpr>();
                        store->type = elemT.toTypeKind();
                        store->richType = elemT;
                        store->address = makeElemDst(i);
                        store->value = wrapImplicitCast(lowerExpr(varDecl->initValues[i]), elemT);
                        store->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemT.scalarSizeBytes())));
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(store);
                        block->stmts.push_back(std::move(es));
                    }
                    trackDestructor();
                    return block;
                }

                if (varDecl->richType.base == BaseTypeKind::Struct) {
                    const std::string argSuffix = "#" + std::to_string(varDecl->initValues.size());
                    const std::string shortName = varDecl->richType.structName.substr(
                        varDecl->richType.structName.rfind("::") == std::string::npos
                            ? 0
                            : varDecl->richType.structName.rfind("::") + 2);
                    const std::string candidates[4] = {
                        varDecl->richType.structName + "::__ctor" + argSuffix,
                        varDecl->richType.structName + "::__ctor",
                        varDecl->richType.structName + "::" + shortName + argSuffix,
                        varDecl->richType.structName + "::" + shortName
                    };
                    std::string matchedKey;
                    std::string matchedSym;
                    for (const std::string& cand : candidates) {
                        const auto it = symbols_.find(cand);
                        if (it != symbols_.end()) {
                            matchedKey = cand;
                            matchedSym = it->second;
                            break;
                        }
                    }
                    const bool isGuaranteedCopyElision = varDecl->resolvedDecl != nullptr
                        && varDecl->resolvedDecl->isConstructor
                        && varDecl->resolvedDecl->params.size() == 1u
                        && varDecl->initializer != nullptr
                        && !varDecl->initializer->isLValue
                        && !varDecl->initializer->richType.isReference
                        && varDecl->initializer->richType.base == BaseTypeKind::Struct
                        && varDecl->initializer->richType.structName == varDecl->richType.structName;
                    if (varDecl->resolvedDecl != nullptr && !isGuaranteedCopyElision) {
                        const FunctionDecl* ctorDecl = varDecl->resolvedDecl;
                        auto call = std::make_unique<HIRCallExpr>();
                        call->type = TypeKind::Void;
                        call->richType = Type::fromTypeKind(TypeKind::Void);
                        call->calleeSymbol = abi_.mangleItaniumSymbol(*ctorDecl);
                        auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        selfAddr->type = TypeKind::Int64;
                        selfAddr->richType.base = BaseTypeKind::UInt64;
                        selfAddr->localIndex = slotIdx;
                        call->args.push_back(std::move(selfAddr));
                        call->callArgABIs.push_back(SysVParamABI { });
                        for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                            appendCallArgWithABI(*call, varDecl->initValues[i], ctorDecl, i);
                        }
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(call);
                        block->stmts.push_back(std::move(es));
                        trackDestructor();
                        return block;
                    }
                    if (!matchedSym.empty()) {
                        const FunctionDecl* ctorDecl = findFunctionDecl(tu_, matchedKey);
                        auto call = std::make_unique<HIRCallExpr>();
                        call->type = TypeKind::Void;
                        call->richType = Type::fromTypeKind(TypeKind::Void);
                        call->calleeSymbol = matchedSym;
                        auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        selfAddr->type = TypeKind::Int64;
                        selfAddr->richType.base = BaseTypeKind::UInt64;
                        selfAddr->localIndex = slotIdx;
                        call->args.push_back(std::move(selfAddr));
                        call->callArgABIs.push_back(SysVParamABI { });
                        for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                            appendCallArgWithABI(*call, varDecl->initValues[i], ctorDecl, i);
                        }
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(call);
                        block->stmts.push_back(std::move(es));
                        trackDestructor();
                        return block;
                    }

                    if (const StructDecl* sd = findStructDecl(tu_, varDecl->richType.structName); sd != nullptr) {
                        auto zeroBase = std::make_unique<HIRAddrOfLocalExpr>();
                        zeroBase->type = TypeKind::Int64;
                        zeroBase->richType.base = BaseTypeKind::UInt64;
                        zeroBase->localIndex = slotIdx;
                        emitZeroBytes(std::move(zeroBase), sizeOfType(varDecl->richType), block->stmts);
                        std::unordered_set<size_t> initializedFields;
                        for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                            size_t fi = i;
                            if (i < varDecl->initDesignators.size() && !varDecl->initDesignators[i].empty()) {
                                bool matched = false;
                                for (size_t k = 0; k < sd->fields.size(); ++k) {
                                    if (sd->fields[k].name == varDecl->initDesignators[i]) {
                                        fi = k;
                                        matched = true;
                                        break;
                                    }
                                }
                                if (!matched) {
                                    continue;
                                }
                            } else if (fi >= sd->fields.size()) {
                                break;
                            }
                            initializedFields.insert(fi);
                            auto baseAddr = std::make_unique<HIRAddrOfLocalExpr>();
                            baseAddr->type = TypeKind::Int64;
                            baseAddr->richType.base = BaseTypeKind::UInt64;
                            baseAddr->localIndex = slotIdx;
                            std::unique_ptr<HIRExpr> dst = std::move(baseAddr);
                            if (sd->fields[fi].offsetBytes > 0) {
                                auto off = std::make_unique<HIRIntConst>();
                                off->type = TypeKind::Int64;
                                off->richType.base = BaseTypeKind::UInt64;
                                off->value = static_cast<int64_t>(sd->fields[fi].offsetBytes);
                                auto add = std::make_unique<HIRBinaryExpr>();
                                add->type = TypeKind::Int64;
                                add->richType.base = BaseTypeKind::UInt64;
                                add->op = BinaryOp::Add;
                                add->lhs = std::move(dst);
                                add->rhs = std::move(off);
                                dst = std::move(add);
                            }
                            if (sd->fields[fi].isBitfield) {
                                auto bfExpr = emitStoreBitfield(
                                    std::move(dst),
                                    std::max<uint64_t>(1u, sizeOfType(sd->fields[fi].type)),
                                    sd->fields[fi].bitOffset,
                                    sd->fields[fi].bitfieldWidthBits,
                                    sd->fields[fi].type,
                                    lowerExpr(varDecl->initValues[i]));
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(bfExpr);
                                block->stmts.push_back(std::move(es));
                                continue;
                            }
                            if (sd->fields[fi].type.isArray()) {
                                Type elemT = sd->fields[fi].type;
                                elemT.arrayLength = 0;
                                const uint64_t elemSz = std::max<uint64_t>(1u, sizeOfType(elemT));
                                if (const auto* subIl = dynamic_cast<const InitListExpr*>(varDecl->initValues[i])) {
                                    for (size_t ai = 0; ai < subIl->elements.size() && ai < sd->fields[fi].type.arrayLength; ++ai) {
                                        if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                                            emitCopyBytes(
                                                makeElemPtr(slotIdx, sd->fields[fi].offsetBytes + ai * elemSz),
                                                lowerStructAddr(subIl->elements[ai]),
                                                elemSz,
                                                block->stmts);
                                            continue;
                                        }
                                        auto st = std::make_unique<HIRStoreMemExpr>();
                                        st->type = elemT.toTypeKind();
                                        st->richType = elemT;
                                        st->address = makeElemPtr(slotIdx, sd->fields[fi].offsetBytes + ai * elemSz);
                                        st->value = wrapImplicitCast(lowerExpr(subIl->elements[ai]), elemT);
                                        st->sizeBytes = static_cast<uint8_t>(elemSz > 8 ? 8 : elemSz);
                                        auto es = std::make_unique<HIRExprStmt>();
                                        es->expr = std::move(st);
                                        block->stmts.push_back(std::move(es));
                                    }
                                }
                                continue;
                            }
                            if (sd->fields[fi].type.base == BaseTypeKind::Struct
                                && !sd->fields[fi].type.isPointer() && !sd->fields[fi].type.isReference
                                && findStructDecl(tu_, sd->fields[fi].type.structName) != nullptr
                                && varDecl->initValues[i] != nullptr
                                && varDecl->initValues[i]->richType.base == BaseTypeKind::Struct
                                && !varDecl->initValues[i]->richType.isPointer()) {
                                emitCopyBytes(
                                    std::move(dst),
                                    lowerStructAddr(varDecl->initValues[i]),
                                    sizeOfType(sd->fields[fi].type),
                                    block->stmts);
                                continue;
                            }
                            auto store = std::make_unique<HIRStoreMemExpr>();
                            store->type = sd->fields[fi].type.toTypeKind();
                            store->richType = sd->fields[fi].type;
                            store->address = std::move(dst);
                            store->value = lowerExpr(varDecl->initValues[i]);
                            store->sizeBytes = static_cast<uint8_t>(sd->fields[fi].type.scalarSizeBytes());
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(store);
                            block->stmts.push_back(std::move(es));
                        }
                        emitStructDefaultMemberInits(sd, slotIdx, 0u, initializedFields, true, block->stmts);
                    }
                }
                if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer()
                    && !varDecl->richType.isReference && !dtorScopes_.empty()) {
                    const StructDecl* sd = findStructDecl(tu_, varDecl->richType.structName);
                    if (sd != nullptr && sd->hasDestructor) {
                        dtorScopes_.back().push_back(ScopeDtorEntry {
                            slotIdx,
                            sd->qualifiedName,
                            varDecl->richType.arrayLength });
                    }
                }
                return block;
            }
            if (const auto* ret = dynamic_cast<const ReturnStmt*>(stmt)) {
                const bool needScopeCleanup = hasActiveDtors() || (currentDtorStruct_ != nullptr);
                if (hasSretLocal_ && ret->value != nullptr) {
                    auto block = std::make_unique<HIRBlockStmt>();
                    auto makeSretPtr = [&]() {
                        auto p = std::make_unique<HIRLocalRef>();
                        p->type = TypeKind::Int64;
                        p->richType.base = BaseTypeKind::UInt64;
                        p->localIndex = sretLocalSlot_;
                        return p;
                    };
                    bool emittedSret = false;
                    if (!ret->value->isLValue && !ret->value->richType.isReference
                        && dynamic_cast<const CallExpr*>(ret->value) != nullptr) {
                        // [ISO/IEC 14882:2024 §11.9.3] Guaranteed copy elision constructs prvalue into sret slot.
                        directStructDest_ = makeSretPtr();
                        directStructConsumed_ = false;
                        auto retExpr = lowerExpr(ret->value);
                        directStructDest_.reset();
                        if (directStructConsumed_) {
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(retExpr);
                            block->stmts.push_back(std::move(es));
                            emittedSret = true;
                        } else {
                            emitCopyBytes(
                                makeSretPtr(),
                                std::move(retExpr),
                                sizeOfType(func_.returnRichType),
                                block->stmts);
                            emittedSret = true;
                        }
                    } else {
                        const StructDecl* retSd = findStructDecl(tu_, func_.returnRichType.structName);
                        if (retSd != nullptr && abi_.isNonTrivialForCalls(retSd, &tu_)) {
                            // [ISO/IEC 14882:2024 §11.9.5.3] Prefer move constructor when returning local object.
                            const bool preferMove = (dynamic_cast<const DeclRefExpr*>(ret->value) != nullptr)
                                || !ret->value->isLValue;
                            const FunctionDecl* moveCtor = nullptr;
                            const FunctionDecl* copyCtor = nullptr;
                            for (const FunctionDecl* m : retSd->methods) {
                                if (m == nullptr || !m->isConstructor || m->isDeleted || m->params.size() != 1u) {
                                    continue;
                                }
                                const Type& p0 = m->params[0].richType;
                                if (p0.base == BaseTypeKind::Struct && !p0.isPointer()
                                    && p0.structName == retSd->qualifiedName && p0.isReference) {
                                    if (p0.isRvalueRef) {
                                        moveCtor = m;
                                    } else {
                                        copyCtor = m;
                                    }
                                }
                            }
                            const FunctionDecl* chosenCtor = (preferMove && moveCtor != nullptr) ? moveCtor : copyCtor;
                            if (chosenCtor == nullptr) {
                                chosenCtor = moveCtor;
                            }
                            if (chosenCtor != nullptr) {
                                auto cc = std::make_unique<HIRCallExpr>();
                                cc->type = TypeKind::Void;
                                cc->richType = Type::fromTypeKind(TypeKind::Void);
                                cc->calleeSymbol = abi_.mangleCtorSymbol(*chosenCtor, CtorDtorVariant::Complete);
                                cc->args.push_back(makeSretPtr());
                                cc->args.push_back(lowerStructAddr(ret->value));
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(cc);
                                block->stmts.push_back(std::move(es));
                                emittedSret = true;
                            }
                        }
                    }
                    if (!emittedSret) {
                        emitCopyBytes(
                            makeSretPtr(),
                            lowerStructAddr(ret->value),
                            sizeOfType(func_.returnRichType),
                            block->stmts);
                    }
                    emitDestroyScopesDownTo(0u, block->stmts);
                    if (currentDtorStruct_ != nullptr) {
                        emitDestroyStructMembersAndBase(currentDtorStruct_, block->stmts);
                    }
                    auto retSret = std::make_unique<HIRLocalRef>();
                    retSret->type = TypeKind::Int64;
                    retSret->richType.base = BaseTypeKind::UInt64;
                    retSret->localIndex = sretLocalSlot_;
                    auto node = std::make_unique<HIRReturnStmt>();
                    node->value = std::move(retSret);
                    block->stmts.push_back(std::move(node));
                    return block;
                }
                if (func_.returnABI.isAggregate && !func_.returnABI.isMemory && ret->value != nullptr) {
                    if (!needScopeCleanup) {
                        auto node = std::make_unique<HIRReturnStmt>();
                        node->value = lowerStructAddr(ret->value);
                        return node;
                    }
                    auto block = std::make_unique<HIRBlockStmt>();
                    const uint32_t tmpSlot = declareLocal("__ret_agg_" + std::to_string(func_.localTypes.size()), func_.returnRichType);
                    auto td = std::make_unique<HIRVarDeclStmt>();
                    td->localIndex = tmpSlot;
                    td->type = TypeKind::Int64;
                    td->richType = func_.returnRichType;
                    block->stmts.push_back(std::move(td));
                    auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    dstAddr->type = TypeKind::Int64;
                    dstAddr->richType.base = BaseTypeKind::UInt64;
                    dstAddr->localIndex = tmpSlot;
                    emitCopyBytes(std::move(dstAddr), lowerStructAddr(ret->value), func_.returnABI.sizeBytes, block->stmts);
                    emitDestroyScopesDownTo(0u, block->stmts);
                    if (currentDtorStruct_ != nullptr) {
                        emitDestroyStructMembersAndBase(currentDtorStruct_, block->stmts);
                    }
                    auto outAddr = std::make_unique<HIRAddrOfLocalExpr>();
                    outAddr->type = TypeKind::Int64;
                    outAddr->richType.base = BaseTypeKind::UInt64;
                    outAddr->localIndex = tmpSlot;
                    auto node = std::make_unique<HIRReturnStmt>();
                    node->value = std::move(outAddr);
                    block->stmts.push_back(std::move(node));
                    return block;
                }
                if (func_.returnRichType.base == BaseTypeKind::Void && !func_.returnRichType.isPointer()
                    && ret->value != nullptr) {
                    // [ISO/IEC 14882:2024 §8.7.4/2] Lower void return expression as statement before empty return.
                    auto block = std::make_unique<HIRBlockStmt>();
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = lowerExpr(ret->value);
                    block->stmts.push_back(std::move(es));
                    if (needScopeCleanup) {
                        emitDestroyScopesDownTo(0u, block->stmts);
                        if (currentDtorStruct_ != nullptr) {
                            emitDestroyStructMembersAndBase(currentDtorStruct_, block->stmts);
                        }
                    }
                    block->stmts.push_back(std::make_unique<HIRReturnStmt>());
                    return block;
                }
                if (!needScopeCleanup) {
                    auto node = std::make_unique<HIRReturnStmt>();
                    if (ret->value != nullptr) {
                        if (func_.returnRichType.isReference && dynamic_cast<const CallExpr*>(ret->value) == nullptr) {
                            auto addr = lowerLValueAddr(ret->value);
                            if (addr == nullptr) {
                                addr = lowerExpr(ret->value);
                            }
                            node->value = adjustStructPtrConversion(std::move(addr), ret->value->richType, func_.returnRichType, false);
                        } else {
                            node->value = wrapImplicitCast(lowerExpr(ret->value), func_.returnRichType);
                        }
                    }
                    return node;
                }
                auto block = std::make_unique<HIRBlockStmt>();
                std::unique_ptr<HIRExpr> retExpr;
                if (ret->value != nullptr) {
                    const uint32_t tmpSlot = declareLocal("__ret_tmp_" + std::to_string(func_.localTypes.size()), func_.returnRichType);
                    auto td = std::make_unique<HIRVarDeclStmt>();
                    td->localIndex = tmpSlot;
                    td->type = func_.returnType;
                    td->richType = func_.returnRichType;
                    if (func_.returnRichType.isReference && dynamic_cast<const CallExpr*>(ret->value) == nullptr) {
                        auto addr = lowerLValueAddr(ret->value);
                        if (addr == nullptr) {
                            addr = lowerExpr(ret->value);
                        }
                        td->initializer = adjustStructPtrConversion(std::move(addr), ret->value->richType, func_.returnRichType, false);
                    } else {
                        td->initializer = wrapImplicitCast(lowerExpr(ret->value), func_.returnRichType);
                    }
                    block->stmts.push_back(std::move(td));
                    auto lr = std::make_unique<HIRLocalRef>();
                    lr->type = func_.returnType;
                    lr->richType = func_.returnRichType;
                    lr->localIndex = tmpSlot;
                    retExpr = std::move(lr);
                }
                emitDestroyScopesDownTo(0u, block->stmts);
                if (currentDtorStruct_ != nullptr) {
                    emitDestroyStructMembersAndBase(currentDtorStruct_, block->stmts);
                }
                auto node = std::make_unique<HIRReturnStmt>();
                node->value = std::move(retExpr);
                block->stmts.push_back(std::move(node));
                return block;
            }
            if (const auto* ic = dynamic_cast<const IfConstevalStmt*>(stmt)) {
                const Stmt* rt = isConstevalFunc_
                    ? (ic->isNegated ? ic->runtimeBranch : ic->constevalBranch)
                    : (ic->isNegated ? ic->constevalBranch : ic->runtimeBranch);
                if (rt == nullptr) {
                    return std::make_unique<HIRBlockStmt>();
                }
                return lowerStmt(rt);
            }
            if (const auto* ts = dynamic_cast<const TryStmt*>(stmt)) {
                if (ts->catches.empty()) {
                    return lowerStmt(ts->tryBody);
                }
                auto tryNode = std::make_unique<HIRTryStmt>();
                lowerBranchInto(ts->tryBody, tryNode->tryBody);
                for (const CatchClause& cc : ts->catches) {
                    tryNode->handlers.push_back(lowerCatchClause(cc, false));
                }
                return tryNode;
            }
            if (const auto* exprStmt = dynamic_cast<const ExprStmt*>(stmt)) {
                auto node = std::make_unique<HIRExprStmt>();
                node->expr = lowerExpr(exprStmt->expr);
                return node;
            }
            if (const auto* ifStmt = dynamic_cast<const IfStmt*>(stmt)) {
                if (ifStmt->isConstexpr && ifStmt->condition->hasConstValue) {
                    auto block = std::make_unique<HIRBlockStmt>();
                    scopes_.emplace_back();
                    if (ifStmt->init != nullptr) {
                        block->stmts.push_back(lowerStmt(ifStmt->init));
                    }
                    if (ifStmt->condition->constValue != 0) {
                        lowerBranchInto(ifStmt->thenBranch, block->stmts);
                    } else if (ifStmt->elseBranch != nullptr) {
                        lowerBranchInto(ifStmt->elseBranch, block->stmts);
                    }
                    scopes_.pop_back();
                    return block;
                }
                if (ifStmt->init != nullptr) {
                    auto block = std::make_unique<HIRBlockStmt>();
                    scopes_.emplace_back();
                    block->stmts.push_back(lowerStmt(ifStmt->init));
                    auto node = std::make_unique<HIRIfStmt>();
                    node->condition = wrapImplicitCast(lowerExpr(ifStmt->condition), Type::fromTypeKind(TypeKind::Bool));
                    lowerBranchInto(ifStmt->thenBranch, node->thenStmts);
                    if (ifStmt->elseBranch != nullptr) {
                        lowerBranchInto(ifStmt->elseBranch, node->elseStmts);
                    }
                    block->stmts.push_back(std::move(node));
                    scopes_.pop_back();
                    return block;
                }
                auto node = std::make_unique<HIRIfStmt>();
                node->condition = wrapImplicitCast(lowerExpr(ifStmt->condition), Type::fromTypeKind(TypeKind::Bool));
                lowerBranchInto(ifStmt->thenBranch, node->thenStmts);
                if (ifStmt->elseBranch != nullptr) {
                    lowerBranchInto(ifStmt->elseBranch, node->elseStmts);
                }
                return node;
            }
            if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
                auto node = std::make_unique<HIRWhileStmt>();
                node->condition = wrapImplicitCast(lowerExpr(ws->condition), Type::fromTypeKind(TypeKind::Bool));
                loopScopeBase_.push_back(dtorScopes_.size());
                lowerBranchInto(ws->body, node->body);
                loopScopeBase_.pop_back();
                return node;
            }
            if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
                auto node = std::make_unique<HIRForStmt>();
                scopes_.emplace_back();
                dtorScopes_.emplace_back();
                if (fs->init != nullptr) {
                    node->init = lowerStmt(fs->init);
                }
                if (fs->condition != nullptr) {
                    node->condition = wrapImplicitCast(lowerExpr(fs->condition), Type::fromTypeKind(TypeKind::Bool));
                }
                if (fs->increment != nullptr) {
                    node->increment = lowerExpr(fs->increment);
                }
                loopScopeBase_.push_back(dtorScopes_.size());
                lowerBranchInto(fs->body, node->body);
                loopScopeBase_.pop_back();
                if (dtorScopes_.back().empty()) {
                    dtorScopes_.pop_back();
                    scopes_.pop_back();
                    return node;
                }
                auto outer = std::make_unique<HIRBlockStmt>();
                outer->stmts.push_back(std::move(node));
                popAndDestroyScope(outer->stmts);
                scopes_.pop_back();
                return outer;
            }
            if (dynamic_cast<const BreakStmt*>(stmt) != nullptr) {
                const size_t base = loopScopeBase_.empty() ? dtorScopes_.size() : loopScopeBase_.back();
                if (!hasActiveDtorsFrom(base)) {
                    return std::make_unique<HIRBreakStmt>();
                }
                auto block = std::make_unique<HIRBlockStmt>();
                emitDestroyScopesDownTo(base, block->stmts);
                block->stmts.push_back(std::make_unique<HIRBreakStmt>());
                return block;
            }
            if (dynamic_cast<const ContinueStmt*>(stmt) != nullptr) {
                const size_t base = loopScopeBase_.empty() ? dtorScopes_.size() : loopScopeBase_.back();
                if (!hasActiveDtorsFrom(base)) {
                    return std::make_unique<HIRContinueStmt>();
                }
                auto block = std::make_unique<HIRBlockStmt>();
                emitDestroyScopesDownTo(base, block->stmts);
                block->stmts.push_back(std::make_unique<HIRContinueStmt>());
                return block;
            }
            if (const auto* dw = dynamic_cast<const DoWhileStmt*>(stmt)) {
                auto node = std::make_unique<HIRDoWhileStmt>();
                loopScopeBase_.push_back(dtorScopes_.size());
                lowerBranchInto(dw->body, node->body);
                loopScopeBase_.pop_back();
                node->condition = wrapImplicitCast(lowerExpr(dw->condition), Type::fromTypeKind(TypeKind::Bool));
                return node;
            }
            if (const auto* sw = dynamic_cast<const SwitchStmt*>(stmt)) {
                std::unique_ptr<HIRBlockStmt> wrapper;
                if (sw->init != nullptr) {
                    wrapper = std::make_unique<HIRBlockStmt>();
                    scopes_.emplace_back();
                    wrapper->stmts.push_back(lowerStmt(sw->init));
                }
                auto node = std::make_unique<HIRSwitchStmt>();
                // [ISO/IEC 14882:2024 §8.5.3] Apply lvalue-to-rvalue conversion to reference switch conditions.
                Type condValT = sw->condition->richType;
                condValT.isReference = false;
                condValT.isRvalueRef = false;
                node->condition = wrapImplicitCast(lowerExpr(sw->condition), condValT);
                scopes_.emplace_back();
                dtorScopes_.emplace_back();
                loopScopeBase_.push_back(dtorScopes_.size());
                for (const SwitchCase& sc : sw->cases) {
                    HIRSwitchCase hc;
                    hc.isDefault = sc.isDefault;
                    hc.value = sc.evaluatedValue;
                    for (const Stmt* s : sc.body) {
                        hc.body.push_back(lowerStmt(s));
                    }
                    node->cases.push_back(std::move(hc));
                }
                loopScopeBase_.pop_back();
                dtorScopes_.pop_back();
                scopes_.pop_back();
                if (wrapper != nullptr) {
                    wrapper->stmts.push_back(std::move(node));
                    scopes_.pop_back();
                    return wrapper;
                }
                return node;
            }
            if (const auto* ls = dynamic_cast<const LabelStmt*>(stmt)) {
                auto node = std::make_unique<HIRLabelStmt>();
                node->labelName = ls->labelName;
                node->stmt = lowerStmt(ls->stmt);
                return node;
            }
            if (const auto* sb = dynamic_cast<const StructuredBindingStmt*>(stmt)) {
                // [ISO/IEC 14882:2024 §9.6] Lower structured bindings with single initializer evaluation and reference preservation.
                auto block = std::make_unique<HIRBlockStmt>();
                Type initT = sb->initializer->richType;
                initT.isReference = false;
                initT.isRvalueRef = false;
                const StructDecl* sd = (initT.base == BaseTypeKind::Struct && !initT.isPointer())
                    ? findStructDecl(tu_, initT.structName)
                    : nullptr;

                Type u64T { };
                u64T.base = BaseTypeKind::UInt64;
                const uint32_t ptrSlot = declareLocal("__sb_ptr_" + std::to_string(func_.localTypes.size()), u64T);
                auto ptrDecl = std::make_unique<HIRVarDeclStmt>();
                ptrDecl->localIndex = ptrSlot;
                ptrDecl->type = TypeKind::Int64;
                ptrDecl->richType = u64T;
                if (initT.isArray() || sb->initializer->isLValue) {
                    ptrDecl->initializer = lowerLValueAddr(sb->initializer);
                } else {
                    ptrDecl->initializer = lowerStructAddr(sb->initializer);
                }
                block->stmts.push_back(std::move(ptrDecl));

                const bool isRefBind = sb->declType.isReference;
                for (size_t i = 0; i < sb->names.size(); ++i) {
                    Type elemT = initT;
                    uint64_t offBytes = 0;
                    if (sd != nullptr && i < sd->fields.size()) {
                        elemT = sd->fields[i].type;
                        offBytes = sd->fields[i].offsetBytes;
                    } else if (initT.isArray()) {
                        elemT.arrayLength = 0;
                        elemT.canonicalType = QualType { };
                        offBytes = i * sizeOfType(elemT);
                    }
                    std::unique_ptr<HIRExpr> elemAddr = std::make_unique<HIRLocalRef>();
                    elemAddr->type = TypeKind::Int64;
                    elemAddr->richType = u64T;
                    static_cast<HIRLocalRef*>(elemAddr.get())->localIndex = ptrSlot;
                    if (offBytes > 0) {
                        auto c = std::make_unique<HIRIntConst>();
                        c->type = TypeKind::Int64;
                        c->richType = u64T;
                        c->value = static_cast<int64_t>(offBytes);
                        auto add = std::make_unique<HIRBinaryExpr>();
                        add->type = TypeKind::Int64;
                        add->richType = u64T;
                        add->op = BinaryOp::Add;
                        add->lhs = std::move(elemAddr);
                        add->rhs = std::move(c);
                        elemAddr = std::move(add);
                    }

                    Type bindT = elemT;
                    bindT.isConst = bindT.isConst || sb->declType.isConst;
                    bindT.isReference = isRefBind;
                    const uint32_t bSlot = declareLocal(sb->names[i], bindT);
                    auto vDecl = std::make_unique<HIRVarDeclStmt>();
                    vDecl->localIndex = bSlot;
                    if (isRefBind) {
                        vDecl->type = TypeKind::Int64;
                        vDecl->richType = bindT;
                        vDecl->initializer = std::move(elemAddr);
                        block->stmts.push_back(std::move(vDecl));
                    } else if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer()) {
                        vDecl->type = elemT.toTypeKind();
                        vDecl->richType = bindT;
                        block->stmts.push_back(std::move(vDecl));
                        auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        dstAddr->type = TypeKind::Int64;
                        dstAddr->richType = u64T;
                        dstAddr->localIndex = bSlot;
                        emitCopyBytes(std::move(dstAddr), std::move(elemAddr), sizeOfType(elemT), block->stmts);
                    } else {
                        auto load = std::make_unique<HIRLoadMemExpr>();
                        load->type = elemT.toTypeKind();
                        load->richType = elemT;
                        load->address = std::move(elemAddr);
                        load->sizeBytes = static_cast<uint8_t>(elemT.scalarSizeBytes());
                        load->isSigned = elemT.isSigned();
                        vDecl->type = elemT.toTypeKind();
                        vDecl->richType = bindT;
                        vDecl->initializer = std::move(load);
                        block->stmts.push_back(std::move(vDecl));
                    }
                }
                return block;
            }
            if (dynamic_cast<const AssumeStmt*>(stmt) != nullptr
                || dynamic_cast<const UsingDecl*>(stmt) != nullptr) {
                return std::make_unique<HIRBlockStmt>();
            }
            if (const auto* gs = dynamic_cast<const GotoStmt*>(stmt)) {
                auto node = std::make_unique<HIRGotoStmt>();
                node->targetLabel = gs->targetLabel;
                return node;
            }
            if (const auto* rf = dynamic_cast<const RangeForStmt*>(stmt)) {
                auto outer = std::make_unique<HIRBlockStmt>();
                scopes_.emplace_back();
                dtorScopes_.emplace_back();
                if (rf->init != nullptr) {
                    outer->stmts.push_back(lowerStmt(rf->init));
                }

                if (rf->hasClassIterator) {
                    // [ISO/IEC 14882:2024 §8.6.5] Lower class-type iterator range-for via begin/end/operator*/++/!=.
                    const bool savedExtendTemps = extendRangeForTemps_;
                    extendRangeForTemps_ = true;
                    Type rangePtrT { };
                    rangePtrT.base = BaseTypeKind::UInt64;
                    const uint32_t rangePtrSlot = declareLocal("__rf_ref_" + std::to_string(func_.localTypes.size()), rangePtrT);
                    auto rangeRefDecl = std::make_unique<HIRVarDeclStmt>();
                    rangeRefDecl->localIndex = rangePtrSlot;
                    rangeRefDecl->type = TypeKind::Int64;
                    rangeRefDecl->richType = rangePtrT;
                    rangeRefDecl->initializer = rf->rangeExpr->isLValue
                        ? lowerLValueAddr(rf->rangeExpr)
                        : lowerStructAddr(rf->rangeExpr);
                    outer->stmts.push_back(std::move(rangeRefDecl));
                    extendRangeForTemps_ = savedExtendTemps;

                    const Type iterT = rf->iteratorType;
                    const uint32_t itSlot = declareLocal("__rf_it_" + std::to_string(func_.localTypes.size()), iterT);
                    const uint32_t endSlot = declareLocal("__rf_end_" + std::to_string(func_.localTypes.size()), iterT);

                    auto symOf = [&](const std::string& key) -> std::string {
                        if (const auto s = symbols_.find(key); s != symbols_.end()) {
                            return s->second;
                        }
                        if (const size_t hashPos = key.find('#'); hashPos != std::string::npos) {
                            const std::string base = key.substr(0, hashPos);
                            if (const auto s2 = symbols_.find(base); s2 != symbols_.end()) {
                                return s2->second;
                            }
                        }
                        return key;
                    };

                    const SysVParamABI iterParamABI = abi_.classifySysVType(iterT, &tu_);
                    SysVAggregateABI iterRetABI;
                    iterRetABI.isAggregate = iterParamABI.isAggregate;
                    iterRetABI.isMemory = iterParamABI.isMemory;
                    iterRetABI.isNonTrivialForCalls = iterParamABI.isNonTrivialForCalls;
                    iterRetABI.sizeBytes = iterParamABI.sizeBytes;
                    iterRetABI.alignBytes = iterParamABI.alignBytes;
                    iterRetABI.eightbyteCount = iterParamABI.eightbyteCount;
                    iterRetABI.eightbytes[0] = iterParamABI.eightbytes[0];
                    iterRetABI.eightbytes[1] = iterParamABI.eightbytes[1];
                    const bool iterSret = iterRetABI.isAggregate && iterRetABI.isMemory;

                    auto emitIterInit = [&](uint32_t dstSlot, const std::string& calleeKey, const FunctionDecl* freeDecl) {
                        auto slotDecl = std::make_unique<HIRVarDeclStmt>();
                        slotDecl->localIndex = dstSlot;
                        slotDecl->type = TypeKind::Int64;
                        slotDecl->richType = iterT;
                        outer->stmts.push_back(std::move(slotDecl));

                        auto call = std::make_unique<HIRCallExpr>();
                        call->type = TypeKind::Int64;
                        call->richType = iterT;
                        call->calleeSymbol = (rf->beginEndAreFree && freeDecl != nullptr)
                            ? abi_.mangleItaniumSymbol(*freeDecl)
                            : symOf(calleeKey);
                        call->callReturnABI = iterRetABI;
                        call->callHasSret = iterSret;

                        auto dstAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        dstAddr->type = TypeKind::Int64;
                        dstAddr->richType = rangePtrT;
                        dstAddr->localIndex = dstSlot;
                        if (iterSret) {
                            call->args.push_back(std::move(dstAddr));
                            call->callArgABIs.push_back(SysVParamABI { });
                        } else if (iterRetABI.isAggregate) {
                            call->aggRetDest = std::move(dstAddr);
                        }
                        if (rf->beginEndAreFree && freeDecl != nullptr && !freeDecl->params.empty()
                            && !freeDecl->params[0].richType.isReference && !freeDecl->params[0].richType.isPointer()
                            && freeDecl->params[0].richType.base == BaseTypeKind::Struct) {
                            const Type& p0 = freeDecl->params[0].richType;
                            const SysVParamABI argAbi = abi_.classifySysVType(p0, &tu_);
                            if (argAbi.isAggregate && argAbi.isNonTrivialForCalls) {
                                // [SysV AMD64 ABI §3.2.3] Copy-construct non-trivial by-value range argument for ADL begin/end.
                                const uint32_t tmpSlot = declareLocal("__rf_arg_" + std::to_string(func_.localTypes.size()), p0);
                                auto tmpDecl = std::make_unique<HIRVarDeclStmt>();
                                tmpDecl->localIndex = tmpSlot;
                                tmpDecl->type = TypeKind::Int64;
                                tmpDecl->richType = p0;
                                outer->stmts.push_back(std::move(tmpDecl));
                                const StructDecl* p0Sd = findStructDecl(tu_, p0.structName);
                                const FunctionDecl* copyCtor = nullptr;
                                if (p0Sd != nullptr) {
                                    for (const FunctionDecl* m : p0Sd->methods) {
                                        if (m != nullptr && m->isConstructor && !m->isDeleted && m->params.size() == 1u) {
                                            const Type& cp0 = m->params[0].richType;
                                            if (cp0.base == BaseTypeKind::Struct && !cp0.isPointer()
                                                && cp0.structName == p0Sd->qualifiedName && cp0.isReference && !cp0.isRvalueRef) {
                                                copyCtor = m;
                                                break;
                                            }
                                        }
                                    }
                                }
                                auto tmpDst = std::make_unique<HIRAddrOfLocalExpr>();
                                tmpDst->type = TypeKind::Int64;
                                tmpDst->richType = rangePtrT;
                                tmpDst->localIndex = tmpSlot;
                                auto srcRef = std::make_unique<HIRLocalRef>();
                                srcRef->type = TypeKind::Int64;
                                srcRef->richType = rangePtrT;
                                srcRef->localIndex = rangePtrSlot;
                                if (copyCtor != nullptr) {
                                    auto cc = std::make_unique<HIRCallExpr>();
                                    cc->type = TypeKind::Void;
                                    cc->richType = Type::fromTypeKind(TypeKind::Void);
                                    cc->calleeSymbol = abi_.mangleCtorSymbol(*copyCtor, CtorDtorVariant::Complete);
                                    cc->args.push_back(std::move(tmpDst));
                                    cc->args.push_back(std::move(srcRef));
                                    cc->callArgABIs.push_back(SysVParamABI { });
                                    cc->callArgABIs.push_back(SysVParamABI { });
                                    auto ces = std::make_unique<HIRExprStmt>();
                                    ces->expr = std::move(cc);
                                    outer->stmts.push_back(std::move(ces));
                                } else {
                                    emitCopyBytes(std::move(tmpDst), std::move(srcRef), sizeOfType(p0), outer->stmts);
                                }
                                if (p0Sd != nullptr && p0Sd->hasDestructor && !dtorScopes_.empty()) {
                                    dtorScopes_.back().push_back(ScopeDtorEntry { tmpSlot, p0Sd->qualifiedName, 0u });
                                }
                                auto argAddr = std::make_unique<HIRAddrOfLocalExpr>();
                                argAddr->type = TypeKind::Int64;
                                argAddr->richType = rangePtrT;
                                argAddr->localIndex = tmpSlot;
                                call->args.push_back(std::move(argAddr));
                                call->callArgABIs.push_back(SysVParamABI { });
                            } else {
                                auto rArg = std::make_unique<HIRLocalRef>();
                                rArg->type = TypeKind::Int64;
                                rArg->richType = rangePtrT;
                                rArg->localIndex = rangePtrSlot;
                                call->args.push_back(std::move(rArg));
                                call->callArgABIs.push_back(argAbi);
                            }
                        } else {
                            auto rArg = std::make_unique<HIRLocalRef>();
                            rArg->type = TypeKind::Int64;
                            rArg->richType = rangePtrT;
                            rArg->localIndex = rangePtrSlot;
                            call->args.push_back(std::move(rArg));
                            call->callArgABIs.push_back(SysVParamABI { });
                        }

                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(call);
                        outer->stmts.push_back(std::move(es));
                        if (!dtorScopes_.empty()) {
                            const StructDecl* iterSd = findStructDecl(tu_, iterT.structName);
                            if (iterSd != nullptr && iterSd->hasDestructor) {
                                dtorScopes_.back().push_back(ScopeDtorEntry { dstSlot, iterSd->qualifiedName, 0u });
                            }
                        }
                    };

                    emitIterInit(itSlot, rf->beginCallee, rf->beginDecl);
                    emitIterInit(endSlot, rf->endCallee, rf->endDecl);

                    auto fs = std::make_unique<HIRForStmt>();
                    auto neCall = std::make_unique<HIRCallExpr>();
                    neCall->type = TypeKind::Bool;
                    neCall->richType = Type::fromTypeKind(TypeKind::Bool);
                    neCall->calleeSymbol = symOf(rf->iterNeCallee);
                    auto itAddrC = std::make_unique<HIRAddrOfLocalExpr>();
                    itAddrC->type = TypeKind::Int64;
                    itAddrC->richType = rangePtrT;
                    itAddrC->localIndex = itSlot;
                    auto endAddrC = std::make_unique<HIRAddrOfLocalExpr>();
                    endAddrC->type = TypeKind::Int64;
                    endAddrC->richType = rangePtrT;
                    endAddrC->localIndex = endSlot;
                    neCall->args.push_back(std::move(itAddrC));
                    neCall->args.push_back(std::move(endAddrC));
                    neCall->callArgABIs.push_back(SysVParamABI { });
                    neCall->callArgABIs.push_back(SysVParamABI { });
                    if (rf->iterNeNegated) {
                        auto neg = std::make_unique<HIRUnaryExpr>();
                        neg->type = TypeKind::Bool;
                        neg->richType = Type::fromTypeKind(TypeKind::Bool);
                        neg->op = UnaryOp::LogicalNot;
                        neg->operand = std::move(neCall);
                        fs->condition = std::move(neg);
                    } else {
                        fs->condition = std::move(neCall);
                    }

                    auto incCall = std::make_unique<HIRCallExpr>();
                    incCall->type = TypeKind::Int64;
                    incCall->richType = rangePtrT;
                    incCall->calleeSymbol = symOf(rf->iterIncCallee);
                    auto itAddrI = std::make_unique<HIRAddrOfLocalExpr>();
                    itAddrI->type = TypeKind::Int64;
                    itAddrI->richType = rangePtrT;
                    itAddrI->localIndex = itSlot;
                    incCall->args.push_back(std::move(itAddrI));
                    incCall->callArgABIs.push_back(SysVParamABI { });
                    fs->increment = std::move(incCall);

                    auto derefCall = std::make_unique<HIRCallExpr>();
                    derefCall->type = rf->elemType.isReference ? TypeKind::Int64 : rf->elemType.toTypeKind();
                    derefCall->richType = rf->elemType;
                    derefCall->calleeSymbol = symOf(rf->iterDerefCallee);
                    auto itAddrD = std::make_unique<HIRAddrOfLocalExpr>();
                    itAddrD->type = TypeKind::Int64;
                    itAddrD->richType = rangePtrT;
                    itAddrD->localIndex = itSlot;
                    derefCall->args.push_back(std::move(itAddrD));
                    derefCall->callArgABIs.push_back(SysVParamABI { });

                    const uint32_t varSlot = declareLocal(rf->varName, rf->varType);
                    auto varDecl = std::make_unique<HIRVarDeclStmt>();
                    varDecl->localIndex = varSlot;
                    varDecl->type = rf->varType.isReference ? TypeKind::Int64 : rf->varType.toTypeKind();
                    varDecl->richType = rf->varType;
                    if (rf->isRef || rf->varType.isReference) {
                        varDecl->initializer = std::move(derefCall);
                    } else if (rf->elemType.isReference && rf->varType.base == BaseTypeKind::Struct && !rf->varType.isPointer()) {
                        auto copySlotDecl = std::make_unique<HIRLocalRef>();
                        (void)copySlotDecl;
                        varDecl->initializer = std::move(derefCall);
                    } else if (rf->elemType.isReference) {
                        const uint64_t esz = sizeOfType(rf->elemType);
                        auto ld = std::make_unique<HIRLoadMemExpr>();
                        ld->type = rf->elemType.toTypeKind();
                        ld->richType = rf->elemType;
                        ld->richType.isReference = false;
                        ld->address = std::move(derefCall);
                        ld->sizeBytes = static_cast<uint8_t>(esz > 8 ? 8 : esz);
                        ld->isSigned = rf->elemType.isSigned();
                        varDecl->initializer = wrapImplicitCast(std::move(ld), rf->varType);
                    } else {
                        varDecl->initializer = std::move(derefCall);
                    }
                    fs->body.push_back(std::move(varDecl));

                    loopScopeBase_.push_back(dtorScopes_.size());
                    lowerBranchInto(rf->body, fs->body);
                    loopScopeBase_.pop_back();

                    outer->stmts.push_back(std::move(fs));
                    popAndDestroyScope(outer->stmts);
                    scopes_.pop_back();
                    return outer;
                }

                Type ptrT = rf->elemType;
                ptrT.isReference = false;
                ptrT.isConst = false;
                ++ptrT.pointerDepth;
                const uint64_t elemSz = sizeOfType(rf->elemType);
                const uint32_t beginSlot = declareLocal("__rf_cur_" + std::to_string(func_.localTypes.size()), ptrT);
                const uint32_t endSlot = declareLocal("__rf_end_" + std::to_string(func_.localTypes.size()), ptrT);

                std::unique_ptr<HIRExpr> beginExpr;
                std::unique_ptr<HIRExpr> endExpr;

                // [ISO/IEC 14882:2024 §8.6.5] Evaluate range-for initializer once and extend temporaries (P2718R2).
                const bool savedExtendTemps = extendRangeForTemps_;
                extendRangeForTemps_ = true;

                if (rf->rangeExpr->richType.isArray()) {
                    const uint32_t baseSlot = declareLocal("__rf_base_" + std::to_string(func_.localTypes.size()), ptrT);
                    auto baseDecl = std::make_unique<HIRVarDeclStmt>();
                    baseDecl->localIndex = baseSlot;
                    baseDecl->type = TypeKind::Int64;
                    baseDecl->richType = ptrT;
                    baseDecl->initializer = lowerLValueAddr(rf->rangeExpr);
                    outer->stmts.push_back(std::move(baseDecl));

                    auto b1 = std::make_unique<HIRLocalRef>();
                    b1->type = TypeKind::Int64;
                    b1->richType = ptrT;
                    b1->localIndex = baseSlot;
                    auto b2 = std::make_unique<HIRLocalRef>();
                    b2->type = TypeKind::Int64;
                    b2->richType = ptrT;
                    b2->localIndex = baseSlot;
                    auto totalBytes = std::make_unique<HIRIntConst>();
                    totalBytes->type = TypeKind::Int64;
                    totalBytes->richType.base = BaseTypeKind::UInt64;
                    totalBytes->value = static_cast<int64_t>(rf->rangeExpr->richType.arrayLength * elemSz);
                    auto eAdd = std::make_unique<HIRBinaryExpr>();
                    eAdd->type = TypeKind::Int64;
                    eAdd->richType = ptrT;
                    eAdd->op = BinaryOp::Add;
                    eAdd->lhs = std::move(b2);
                    eAdd->rhs = std::move(totalBytes);
                    beginExpr = std::move(b1);
                    endExpr = std::move(eAdd);
                    extendRangeForTemps_ = savedExtendTemps;
                } else {
                    Type rangePtrT { };
                    rangePtrT.base = BaseTypeKind::UInt64;
                    const uint32_t rangePtrSlot = declareLocal("__rf_ref_" + std::to_string(func_.localTypes.size()), rangePtrT);
                    auto rangeRefDecl = std::make_unique<HIRVarDeclStmt>();
                    rangeRefDecl->localIndex = rangePtrSlot;
                    rangeRefDecl->type = TypeKind::Int64;
                    rangeRefDecl->richType = rangePtrT;
                    rangeRefDecl->initializer = rf->rangeExpr->isLValue
                        ? lowerLValueAddr(rf->rangeExpr)
                        : lowerStructAddr(rf->rangeExpr);
                    outer->stmts.push_back(std::move(rangeRefDecl));
                    extendRangeForTemps_ = savedExtendTemps;

                    auto rangeAddr1 = std::make_unique<HIRLocalRef>();
                    rangeAddr1->type = TypeKind::Int64;
                    rangeAddr1->richType = rangePtrT;
                    rangeAddr1->localIndex = rangePtrSlot;
                    auto rangeAddr2 = std::make_unique<HIRLocalRef>();
                    rangeAddr2->type = TypeKind::Int64;
                    rangeAddr2->richType = rangePtrT;
                    rangeAddr2->localIndex = rangePtrSlot;
                    if (rf->hasBeginEnd) {
                        auto c1 = std::make_unique<HIRCallExpr>();
                        c1->type = TypeKind::Int64;
                        c1->richType = ptrT;
                        const auto s1 = symbols_.find(rf->beginCallee);
                        c1->calleeSymbol = (s1 != symbols_.end()) ? s1->second : rf->beginCallee;
                        c1->args.push_back(std::move(rangeAddr1));
                        beginExpr = std::move(c1);

                        auto c2 = std::make_unique<HIRCallExpr>();
                        c2->type = TypeKind::Int64;
                        c2->richType = ptrT;
                        const auto s2 = symbols_.find(rf->endCallee);
                        c2->calleeSymbol = (s2 != symbols_.end()) ? s2->second : rf->endCallee;
                        c2->args.push_back(std::move(rangeAddr2));
                        endExpr = std::move(c2);
                    } else {
                        auto cData = std::make_unique<HIRCallExpr>();
                        cData->type = TypeKind::Int64;
                        cData->richType = ptrT;
                        const auto sd = symbols_.find(rf->dataCallee);
                        cData->calleeSymbol = (sd != symbols_.end()) ? sd->second : rf->dataCallee;
                        cData->args.push_back(std::move(rangeAddr1));
                        beginExpr = std::move(cData);

                        auto cSize = std::make_unique<HIRCallExpr>();
                        cSize->type = TypeKind::Int64;
                        cSize->richType.base = BaseTypeKind::UInt64;
                        const auto ss = symbols_.find(rf->sizeCallee);
                        cSize->calleeSymbol = (ss != symbols_.end()) ? ss->second : rf->sizeCallee;
                        cSize->args.push_back(std::move(rangeAddr2));

                        auto elemSzConst = std::make_unique<HIRIntConst>();
                        elemSzConst->type = TypeKind::Int64;
                        elemSzConst->richType.base = BaseTypeKind::UInt64;
                        elemSzConst->value = static_cast<int64_t>(elemSz);

                        auto bytesMul = std::make_unique<HIRBinaryExpr>();
                        bytesMul->type = TypeKind::Int64;
                        bytesMul->richType.base = BaseTypeKind::UInt64;
                        bytesMul->op = BinaryOp::Mul;
                        bytesMul->lhs = std::move(cSize);
                        bytesMul->rhs = std::move(elemSzConst);

                        auto baseRef = std::make_unique<HIRLocalRef>();
                        baseRef->type = TypeKind::Int64;
                        baseRef->richType = ptrT;
                        baseRef->localIndex = beginSlot;

                        auto endAdd = std::make_unique<HIRBinaryExpr>();
                        endAdd->type = TypeKind::Int64;
                        endAdd->richType = ptrT;
                        endAdd->op = BinaryOp::Add;
                        endAdd->lhs = std::move(baseRef);
                        endAdd->rhs = std::move(bytesMul);
                        endExpr = std::move(endAdd);
                    }
                }

                auto initCur = std::make_unique<HIRVarDeclStmt>();
                initCur->localIndex = beginSlot;
                initCur->type = TypeKind::Int64;
                initCur->richType = ptrT;
                initCur->initializer = std::move(beginExpr);
                outer->stmts.push_back(std::move(initCur));

                auto initEnd = std::make_unique<HIRVarDeclStmt>();
                initEnd->localIndex = endSlot;
                initEnd->type = TypeKind::Int64;
                initEnd->richType = ptrT;
                initEnd->initializer = std::move(endExpr);
                outer->stmts.push_back(std::move(initEnd));

                auto fs = std::make_unique<HIRForStmt>();
                auto curCondRef = std::make_unique<HIRLocalRef>();
                curCondRef->type = TypeKind::Int64;
                curCondRef->richType = ptrT;
                curCondRef->localIndex = beginSlot;
                auto endCondRef = std::make_unique<HIRLocalRef>();
                endCondRef->type = TypeKind::Int64;
                endCondRef->richType = ptrT;
                endCondRef->localIndex = endSlot;
                auto condNe = std::make_unique<HIRBinaryExpr>();
                condNe->type = TypeKind::Bool;
                condNe->richType = Type::fromTypeKind(TypeKind::Bool);
                condNe->op = BinaryOp::Ne;
                condNe->lhs = std::move(curCondRef);
                condNe->rhs = std::move(endCondRef);
                fs->condition = std::move(condNe);

                auto curIncRef = std::make_unique<HIRLocalRef>();
                curIncRef->type = TypeKind::Int64;
                curIncRef->richType = ptrT;
                curIncRef->localIndex = beginSlot;
                auto stepConst = std::make_unique<HIRIntConst>();
                stepConst->type = TypeKind::Int64;
                stepConst->richType.base = BaseTypeKind::UInt64;
                stepConst->value = static_cast<int64_t>(elemSz);
                auto nextPtr = std::make_unique<HIRBinaryExpr>();
                nextPtr->type = TypeKind::Int64;
                nextPtr->richType = ptrT;
                nextPtr->op = BinaryOp::Add;
                nextPtr->lhs = std::move(curIncRef);
                nextPtr->rhs = std::move(stepConst);
                auto incAssign = std::make_unique<HIRAssignExpr>();
                incAssign->type = TypeKind::Int64;
                incAssign->richType = ptrT;
                incAssign->localIndex = beginSlot;
                incAssign->value = std::move(nextPtr);
                fs->increment = std::move(incAssign);

                if (!rf->bindingNames.empty()) {
                    const StructDecl* sd = (rf->elemType.base == BaseTypeKind::Struct && !rf->elemType.isPointer())
                        ? findStructDecl(tu_, rf->elemType.structName)
                        : nullptr;
                    for (size_t i = 0; i < rf->bindingNames.size(); ++i) {
                        Type bType = rf->elemType;
                        uint64_t offBytes = 0;
                        if (sd != nullptr && i < sd->fields.size()) {
                            bType = sd->fields[i].type;
                            offBytes = sd->fields[i].offsetBytes;
                        }
                        std::unique_ptr<HIRExpr> bAddr = std::make_unique<HIRLocalRef>();
                        static_cast<HIRLocalRef*>(bAddr.get())->type = TypeKind::Int64;
                        static_cast<HIRLocalRef*>(bAddr.get())->richType = ptrT;
                        static_cast<HIRLocalRef*>(bAddr.get())->localIndex = beginSlot;
                        if (offBytes > 0) {
                            auto c = std::make_unique<HIRIntConst>();
                            c->type = TypeKind::Int64;
                            c->richType.base = BaseTypeKind::UInt64;
                            c->value = static_cast<int64_t>(offBytes);
                            auto add = std::make_unique<HIRBinaryExpr>();
                            add->type = TypeKind::Int64;
                            add->richType = ptrT;
                            add->op = BinaryOp::Add;
                            add->lhs = std::move(bAddr);
                            add->rhs = std::move(c);
                            bAddr = std::move(add);
                        }
                        auto elemLoad = std::make_unique<HIRLoadMemExpr>();
                        elemLoad->type = bType.toTypeKind();
                        elemLoad->richType = bType;
                        elemLoad->address = std::move(bAddr);
                        elemLoad->sizeBytes = static_cast<uint8_t>(bType.scalarSizeBytes());
                        elemLoad->isSigned = bType.isSigned();
                        const uint32_t bSlot = declareLocal(rf->bindingNames[i], bType);
                        auto bDecl = std::make_unique<HIRVarDeclStmt>();
                        bDecl->localIndex = bSlot;
                        bDecl->type = bType.toTypeKind();
                        bDecl->richType = bType;
                        bDecl->initializer = std::move(elemLoad);
                        fs->body.push_back(std::move(bDecl));
                    }
                } else {
                    const uint32_t varSlot = declareLocal(rf->varName, rf->varType);
                    auto varDecl = std::make_unique<HIRVarDeclStmt>();
                    varDecl->localIndex = varSlot;
                    varDecl->type = rf->varType.toTypeKind();
                    varDecl->richType = rf->varType;
                    auto curElemPtr = std::make_unique<HIRLocalRef>();
                    curElemPtr->type = TypeKind::Int64;
                    curElemPtr->richType = ptrT;
                    curElemPtr->localIndex = beginSlot;
                    if (rf->isRef) {
                        varDecl->initializer = std::move(curElemPtr);
                    } else {
                        auto elemLoad = std::make_unique<HIRLoadMemExpr>();
                        elemLoad->type = rf->elemType.toTypeKind();
                        elemLoad->richType = rf->elemType;
                        elemLoad->address = std::move(curElemPtr);
                        elemLoad->sizeBytes = static_cast<uint8_t>(elemSz > 8 ? 8 : elemSz);
                        elemLoad->isSigned = rf->elemType.isSigned();
                        varDecl->initializer = wrapImplicitCast(std::move(elemLoad), rf->varType);
                    }
                    fs->body.push_back(std::move(varDecl));
                }
                loopScopeBase_.push_back(dtorScopes_.size());
                lowerBranchInto(rf->body, fs->body);
                loopScopeBase_.pop_back();

                outer->stmts.push_back(std::move(fs));
                popAndDestroyScope(outer->stmts);
                scopes_.pop_back();
                return outer;
            }
            if (const auto* asms = dynamic_cast<const AsmStmt*>(stmt)) {
                auto node = std::make_unique<HIRAsmStmt>();
                node->isVolatile = asms->isVolatile;
                node->asmTemplate = asms->asmTemplate;
                auto resolveAsmConstraint = [&](const AsmOperand& op) -> std::string {
                    if (const auto* vr = dynamic_cast<const DeclRefExpr*>(op.expr)) {
                        const auto it = asmRegBindings_.find(vr->name);
                        if (it != asmRegBindings_.end()
                            && (op.constraint == "r" || op.constraint == "+r" || op.constraint == "=r")) {
                            std::string out = op.constraint.substr(0, op.constraint.size() - 1);
                            out.append(it->second);
                            return out;
                        }
                    }
                    return op.constraint;
                };
                for (const AsmOperand& op : asms->outputs) {
                    node->outputConstraints.push_back(resolveAsmConstraint(op));
                    node->outputAddrs.push_back(lowerLValueAddr(op.expr));
                }
                for (const AsmOperand& op : asms->inputs) {
                    const std::string resolved = resolveAsmConstraint(op);
                    node->inputConstraints.push_back(resolved);
                    if (resolved.find('m') != std::string::npos) {
                        node->inputs.push_back(lowerLValueAddr(op.expr));
                    } else {
                        node->inputs.push_back(lowerExpr(op.expr));
                    }
                }
                node->clobbers = asms->clobbers;
                return node;
            }
            if (const auto* block = dynamic_cast<const CompoundStmt*>(stmt)) {
                auto node = std::make_unique<HIRBlockStmt>();
                scopes_.emplace_back();
                dtorScopes_.emplace_back();
                lowerStmtListWithCleanup(block->statements, 0u, node->stmts);
                popAndDestroyScope(node->stmts);
                scopes_.pop_back();
                return node;
            }
            return nullptr;
        }

        /**
         * @brief Enable coroutine frame variable lowering inside a resume function.
         * @param frameLocalIdx Local slot index holding the coroutine frame pointer.
         * @param frameOffsets Map from variable name to byte offset in the frame.
         */
        void enableCoroutineFrame(
            uint32_t frameLocalIdx,
            std::unordered_map<std::string, uint64_t> frameOffsets)
        {
            inCoroResume_ = true;
            coroFrameLocalIdx_ = frameLocalIdx;
            coroFrameOffsets_ = std::move(frameOffsets);
        }

        /**
         * @brief Read active coroutine frame offsets keyed by variable identifier.
         * @return Const reference to the frame offset map.
         */
        const std::unordered_map<std::string, uint64_t>& coroFrameOffsets() const
        {
            return coroFrameOffsets_;
        }

        /**
         * @brief Record whether the enclosing AST function is declared consteval.
         * @param flag True when lowering a consteval function body.
         */
        void setIsConstevalFunc(bool flag)
        {
            isConstevalFunc_ = flag;
        }

        /**
         * @brief Set enclosing struct qualified name when lowering a struct method.
         * @param ownerStruct Struct qualified name.
         */
        void setOwnerStruct(std::string ownerStruct)
        {
            currentOwnerStruct_ = std::move(ownerStruct);
        }

        /**
         * @brief Enable destructor epilogue emission for member fields and base class.
         * @param dtorStruct Owning StructDecl pointer.
         */
        void setDestructorStruct(const StructDecl* dtorStruct)
        {
            currentDtorStruct_ = dtorStruct;
        }

        /**
         * @brief Push a root RAII destructor scope for top-level function statements.
         */
        void pushDtorScope()
        {
            dtorScopes_.emplace_back();
        }

        /**
         * @brief Pop top RAII destructor scope and emit reverse-order calls into outStmts.
         * @param outStmts Output statement vector receiving destructor calls.
         */
        void popAndDestroyScope(std::vector<std::unique_ptr<HIRStmt>>& outStmts)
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

        /**
         * @brief Emit destruction calls for own fields (reverse order) and base class of a struct.
         * @param sd Owning StructDecl pointer.
         * @param outStmts Output statement vector receiving destructor calls.
         */
        void emitDestroyStructMembersAndBase(const StructDecl* sd, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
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
                    call->calleeSymbol = abi_.mangleItaniumSymbol(*bsd->destructor);
                    call->args.push_back(adjustPtrStatic(std::move(thisRef), static_cast<int64_t>(bOff), false));
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(call);
                    outStmts.push_back(std::move(es));
                }
            }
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

    private:
        /**
         * @brief Recorded destructible local variable slot in an active lexical scope.
         */
        struct ScopeDtorEntry {
            uint32_t localIndex { 0 }; ///< Stack local slot index.
            std::string structName; ///< Qualified StructDecl name.
            uint64_t arrayCount { 0 }; ///< Zero for scalar struct, element count for array.
            bool isEndCatch { false }; ///< True when entry calls __cxa_end_catch on exit/unwind.
        };

    public:
        /**
         * @brief Lower a single AST CatchClause into an HIRCatchHandler with __cxa_end_catch RAII.
         * @param cc Parsed AST CatchClause.
         * @param appendRethrow True for constructor/destructor function-try-blocks (ISO §14.1/15).
         * @return Populated HIRCatchHandler.
         */
        HIRCatchHandler lowerCatchClause(const CatchClause& cc, bool appendRethrow)
        {
            HIRCatchHandler handler;
            handler.isCatchAll = cc.isCatchAll;
            if (!cc.isCatchAll) {
                Type rttiT = cc.catchType;
                rttiT.isReference = false;
                rttiT.isRvalueRef = false;
                rttiT.isConst = false;
                rttiT.isVolatile = false;
                handler.rttiSym = ensureTypeInfoGlobals(rttiT, tu_, module_, emittedRtti_, abi_);
                handler.catchByRef = cc.catchType.isReference
                    || (cc.catchType.pointerDepth > 0 && !cc.catchType.isRvalueRef);
                handler.catchIsStruct = (rttiT.base == BaseTypeKind::Struct && !rttiT.isPointer());
                handler.catchSizeBytes = sizeOfType(rttiT);
            }
            scopes_.emplace_back();
            dtorScopes_.emplace_back();
            dtorScopes_.back().push_back(ScopeDtorEntry { 0u, "", 0u, true });
            if (!cc.isCatchAll && !cc.varName.empty()) {
                handler.hasLocal = true;
                handler.localIndex = declareLocal(cc.varName, cc.catchType);
                if (handler.catchByRef) {
                    func_.localTypes[handler.localIndex] = TypeKind::Int64;
                }
            }
            auto cleanupWrap = std::make_unique<HIRTryStmt>();
            cleanupWrap->isCleanupOnly = true;
            auto endCall = std::make_unique<HIRCallExpr>();
            endCall->type = TypeKind::Void;
            endCall->richType = Type::fromTypeKind(TypeKind::Void);
            endCall->calleeSymbol = "__cxa_end_catch";
            auto endStmt = std::make_unique<HIRExprStmt>();
            endStmt->expr = std::move(endCall);
            cleanupWrap->cleanupBody.push_back(std::move(endStmt));

            lowerBranchInto(cc.body, cleanupWrap->tryBody);
            if (appendRethrow) {
                auto rethrowCall = std::make_unique<HIRCallExpr>();
                rethrowCall->type = TypeKind::Void;
                rethrowCall->richType = Type::fromTypeKind(TypeKind::Void);
                rethrowCall->calleeSymbol = "__cxa_rethrow";
                auto rStmt = std::make_unique<HIRExprStmt>();
                rStmt->expr = std::move(rethrowCall);
                cleanupWrap->tryBody.push_back(std::move(rStmt));
            }
            handler.body.push_back(std::move(cleanupWrap));
            popAndDestroyScope(handler.body);
            scopes_.pop_back();
            return handler;
        }

        /**
         * @brief Lower a slice of AST statements, wrapping remaining statements in RAII cleanup regions.
         * @param stmts Statement list to lower.
         * @param startIdx Starting index in @p stmts.
         * @param outStmts Output HIR statement vector.
         */
        void lowerStmtListWithCleanup(
            const std::vector<Stmt*>& stmts,
            size_t startIdx,
            std::vector<std::unique_ptr<HIRStmt>>& outStmts)
        {
            for (size_t i = startIdx; i < stmts.size(); ++i) {
                const size_t beforeCount = dtorScopes_.empty() ? 0u : dtorScopes_.back().size();
                outStmts.push_back(lowerStmt(stmts[i]));
                const size_t afterCount = dtorScopes_.empty() ? 0u : dtorScopes_.back().size();
                if (!abi_.target().noExceptions && afterCount > beforeCount && (i + 1u) < stmts.size()) {
                    std::vector<ScopeDtorEntry> newEntries(
                        dtorScopes_.back().begin() + static_cast<std::ptrdiff_t>(beforeCount),
                        dtorScopes_.back().end());
                    auto cleanup = std::make_unique<HIRTryStmt>();
                    cleanup->isCleanupOnly = true;
                    emitDestroyEntries(newEntries, cleanup->cleanupBody);
                    lowerStmtListWithCleanup(stmts, i + 1u, cleanup->tryBody);
                    outStmts.push_back(std::move(cleanup));
                    return;
                }
            }
        }

        /**
         * @brief Build pointer to element inside a local stack slot at byteOffset.
         * @param slotIdx Local slot index.
         * @param byteOffset Constant byte offset from slot start.
         * @return Owned address HIRExpr.
         */
        std::unique_ptr<HIRExpr> makeElemPtr(uint32_t slotIdx, uint64_t byteOffset)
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

        /**
         * @brief Check if any scope from minDepth upward contains destructible locals.
         * @param minDepth Inclusive minimum scope stack depth.
         * @return True when at least one destructible local is active.
         */
        bool hasActiveDtorsFrom(size_t minDepth) const
        {
            for (size_t i = minDepth; i < dtorScopes_.size(); ++i) {
                if (!dtorScopes_[i].empty()) {
                    return true;
                }
            }
            return false;
        }

        /**
         * @brief Check if any active scope contains destructible locals.
         * @return True when at least one destructible local is active.
         */
        bool hasActiveDtors() const
        {
            return hasActiveDtorsFrom(0u);
        }

        /**
         * @brief Emit destructor calls for a list of local entries in reverse declaration order.
         * @param entries Scope entries declared in forward order.
         * @param outStmts Output statement list.
         */
        void emitDestroyEntries(const std::vector<ScopeDtorEntry>& entries, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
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

        /**
         * @brief Emit destructor calls for all active scopes from innermost down to minDepth.
         * @param minDepth Inclusive minimum scope stack depth.
         * @param outStmts Output statement list.
         */
        void emitDestroyScopesDownTo(size_t minDepth, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
        {
            for (size_t i = dtorScopes_.size(); i > minDepth; --i) {
                emitDestroyEntries(dtorScopes_[i - 1u], outStmts);
            }
        }

        /**
         * @brief Register a materialized temporary slot for loop-end destruction under P2718R2.
         * @param slotIdx Local stack slot holding the temporary struct object.
         * @param objType Object type stored in @p slotIdx.
         */
        void registerTempDestructorIfExtended(uint32_t slotIdx, const Type& objType)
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

        /**
         * @brief Lower a branch statement into a target statement list.
         * @param branch Input branch AST statement.
         * @param outStmts Output HIR statement vector.
         */
        void lowerBranchInto(const Stmt* branch, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
        {
            if (const auto* block = dynamic_cast<const CompoundStmt*>(branch)) {
                scopes_.emplace_back();
                dtorScopes_.emplace_back();
                lowerStmtListWithCleanup(block->statements, 0u, outStmts);
                popAndDestroyScope(outStmts);
                scopes_.pop_back();
            } else {
                outStmts.push_back(lowerStmt(branch));
            }
        }

        const TranslationUnit& tu_; ///< Enclosing AST translation unit.
        HIRModule& module_; ///< Target HIRModule.
        const std::unordered_map<std::string, std::string>& symbols_; ///< Source-to-ELF symbol map.
        const std::unordered_map<std::string, std::string>& globalSymbols_; ///< Global-to-ELF symbol map.
        HIRFunction& func_; ///< Output HIRFunction.
        const ABIInfo& abi_; ///< ABI calculator for RTTI/vtable mangling.
        std::unordered_set<std::string>& emittedRtti_; ///< Deduplicated emitted RTTI/vtable symbols.
        std::vector<std::unordered_map<std::string, uint32_t>> scopes_; ///< Active variable slot scopes.
        std::unordered_map<std::string, std::string> asmRegBindings_; ///< Active GNU register asm bindings.
        std::vector<std::vector<ScopeDtorEntry>> dtorScopes_; ///< Active RAII destructor scopes.
        std::vector<size_t> loopScopeBase_; ///< Dtor scope stack depths at loop/switch entries.
        const StructDecl* currentDtorStruct_ { nullptr }; ///< Owning struct when lowering a destructor.
        std::string currentOwnerStruct_; ///< Active owning struct for member methods.
        bool isConstevalFunc_ { false }; ///< True when lowering a consteval function body.
        bool inCoroResume_ { false }; ///< True when lowering a coroutine resume state machine.
        uint32_t coroFrameLocalIdx_ { 0 }; ///< Local slot index storing coroutine frame address.
        std::unordered_map<std::string, uint64_t> coroFrameOffsets_; ///< Frame byte offsets per variable.
        const FunctionDecl* activeFuncDecl_ { nullptr }; ///< Active AST FunctionDecl for static-local mangling.
        uint32_t sretLocalSlot_ { 0 }; ///< Local slot holding hidden sret destination pointer.
        bool hasSretLocal_ { false }; ///< True when current function uses hidden sret pointer.
        std::unique_ptr<HIRExpr> directStructDest_; ///< Destination address for guaranteed copy elision.
        bool directStructConsumed_ { false }; ///< True when prvalue constructed directly into directStructDest_.
        std::unordered_set<uint32_t> nonTrivialParamSlots_; ///< Parameter slots storing invisible object pointers.
        std::unordered_map<std::string, std::string> staticLocalSymbols_; ///< Local static variable symbol map.
        std::unordered_map<std::string, uint32_t> staticLocalDisambig_; ///< Static local name disambiguator counts.
        bool extendRangeForTemps_ { false }; ///< True while lowering a range-for initializer under P2718R2.
    };

    /**
     * @brief Build a pointer expression at framePtr + byteOffset.
     * @param frameLocalIdx Local slot holding coroutine frame base pointer.
     * @param byteOffset Constant offset from frame base.
     * @return Owned address HIRExpr.
     */
    std::unique_ptr<HIRExpr> makeFramePtrAt(uint32_t frameLocalIdx, uint64_t byteOffset)
    {
        auto base = std::make_unique<HIRLocalRef>();
        base->type = TypeKind::Int64;
        base->richType.base = BaseTypeKind::UInt64;
        base->localIndex = frameLocalIdx;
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

    /**
     * @brief Build a statement storing a 64-bit integer value into [framePtr + byteOffset].
     * @param frameLocalIdx Local slot holding coroutine frame base pointer.
     * @param byteOffset Destination byte offset in frame.
     * @param valueExpr Owned value expression.
     * @param sizeBytes Store width in bytes.
     * @return Owned HIRStmt.
     */
    std::unique_ptr<HIRStmt> makeFrameStore(
        uint32_t frameLocalIdx,
        uint64_t byteOffset,
        std::unique_ptr<HIRExpr> valueExpr,
        uint8_t sizeBytes = 8)
    {
        auto st = std::make_unique<HIRStoreMemExpr>();
        st->type = (sizeBytes == 8) ? TypeKind::Int64 : TypeKind::Int32;
        st->richType = valueExpr->richType;
        st->address = makeFramePtrAt(frameLocalIdx, byteOffset);
        st->value = std::move(valueExpr);
        st->sizeBytes = sizeBytes;
        auto es = std::make_unique<HIRExprStmt>();
        es->expr = std::move(st);
        return es;
    }

    /**
     * @brief Build a 64-bit integer constant HIR expression.
     * @param val Integer constant value.
     * @return Owned HIRIntConst.
     */
    std::unique_ptr<HIRExpr> makeI64Const(int64_t val)
    {
        auto c = std::make_unique<HIRIntConst>();
        c->type = TypeKind::Int64;
        c->richType.base = BaseTypeKind::Int64;
        c->value = val;
        return c;
    }

    /**
     * @brief Recursively collect local variable names and byte sizes inside a coroutine body.
     * @param stmt Root AST statement.
     * @param state LoweringState for size computation.
     * @param outLocals Ordered map from local name to slot size in bytes.
     */
    void collectCoroLocals(
        const Stmt* stmt,
        const LoweringState& state,
        std::vector<std::pair<std::string, uint64_t>>& outLocals)
    {
        if (stmt == nullptr) {
            return;
        }
        auto record = [&](const std::string& name, const Type& t) {
            for (const auto& entry : outLocals) {
                if (entry.first == name) {
                    return;
                }
            }
            uint64_t sz = state.sizeOfType(t);
            if (sz < 8) {
                sz = 8;
            }
            sz = ((sz + 7u) / 8u) * 8u;
            outLocals.emplace_back(name, sz);
        };
        if (const auto* blk = dynamic_cast<const CompoundStmt*>(stmt)) {
            for (const Stmt* child : blk->statements) {
                collectCoroLocals(child, state, outLocals);
            }
        } else if (const auto* vd = dynamic_cast<const VarDeclStmt*>(stmt)) {
            record(vd->name, vd->richType);
        } else if (const auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
            collectCoroLocals(ifs->thenBranch, state, outLocals);
            collectCoroLocals(ifs->elseBranch, state, outLocals);
        } else if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
            collectCoroLocals(ws->body, state, outLocals);
        } else if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
            collectCoroLocals(fs->init, state, outLocals);
            collectCoroLocals(fs->body, state, outLocals);
        } else if (const auto* dw = dynamic_cast<const DoWhileStmt*>(stmt)) {
            collectCoroLocals(dw->body, state, outLocals);
        } else if (const auto* sw = dynamic_cast<const SwitchStmt*>(stmt)) {
            for (const SwitchCase& sc : sw->cases) {
                for (const Stmt* s : sc.body) {
                    collectCoroLocals(s, state, outLocals);
                }
            }
        } else if (const auto* ls = dynamic_cast<const LabelStmt*>(stmt)) {
            collectCoroLocals(ls->stmt, state, outLocals);
        } else if (const auto* rf = dynamic_cast<const RangeForStmt*>(stmt)) {
            record(rf->varName, rf->varType);
            collectCoroLocals(rf->body, state, outLocals);
        }
    }

    /**
     * @brief Check whether any statement in a subtree contains a ThrowExpr.
     * @param stmt Root AST statement.
     * @return True if any ThrowExpr exists in the subtree.
     */
    bool stmtHasThrowExpr(const Stmt* stmt)
    {
        if (stmt == nullptr) {
            return false;
        }
        if (const auto* blk = dynamic_cast<const CompoundStmt*>(stmt)) {
            for (const Stmt* s : blk->statements) {
                if (stmtHasThrowExpr(s)) {
                    return true;
                }
            }
            return false;
        }
        if (const auto* es = dynamic_cast<const ExprStmt*>(stmt)) {
            return dynamic_cast<const ThrowExpr*>(es->expr) != nullptr;
        }
        if (const auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
            return stmtHasThrowExpr(ifs->thenBranch) || stmtHasThrowExpr(ifs->elseBranch);
        }
        if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
            return stmtHasThrowExpr(ws->body);
        }
        if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
            return stmtHasThrowExpr(fs->init) || stmtHasThrowExpr(fs->body);
        }
        if (const auto* ts = dynamic_cast<const TryStmt*>(stmt)) {
            if (stmtHasThrowExpr(ts->tryBody)) {
                return true;
            }
            for (const CatchClause& cc : ts->catches) {
                if (stmtHasThrowExpr(cc.body)) {
                    return true;
                }
            }
        }
        return false;
    }

    /**
     * @brief Check whether any function in a translation unit throws an exception.
     * @param tu TranslationUnit to inspect.
     * @return True if any function body contains a ThrowExpr.
     */
    bool tuHasThrowExpr(const TranslationUnit& tu)
    {
        for (const FunctionDecl* f : tu.functions) {
            if (f != nullptr && stmtHasThrowExpr(f->body)) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Find a named member method on a StructDecl.
     * @param sd Struct declaration pointer.
     * @param methodName Unqualified method name.
     * @return Matching FunctionDecl pointer, or nullptr.
     */
    const FunctionDecl* findCoroStructMethod(const StructDecl* sd, const std::string& methodName)
    {
        if (sd == nullptr) {
            return nullptr;
        }
        for (const FunctionDecl* m : sd->methods) {
            if (m != nullptr && m->name == methodName) {
                return m;
            }
        }
        return nullptr;
    }

    /**
     * @brief Lower a coroutine FunctionDecl into resume, destroy, and heap-allocating entry HIR functions.
     * @param fn Coroutine FunctionDecl.
     * @param tu Enclosing TranslationUnit.
     * @param module Output HIRModule.
     * @param globalSymbols Global variable symbol map.
     * @param abi ABI calculator for Itanium symbol mangling.
     * @param emittedRtti Deduplicated RTTI global symbol tracker.
     */
    void lowerCoroutineFunction(
        const FunctionDecl* fn,
        const TranslationUnit& tu,
        HIRModule& module,
        const std::unordered_map<std::string, std::string>& globalSymbols,
        const ABIInfo& abi,
        std::unordered_set<std::string>& emittedRtti)
    {
        const std::string entrySym = abi.mangleItaniumSymbol(*fn);
        const std::string resumeSym = entrySym + ".__coro_resume";
        const std::string destroySym = entrySym + ".__coro_destroy";

        // [ISO/IEC 14882:2024 §9.5.4] Frame layout: [0]=resume_fn, [8]=destroy_fn, [16]=promise, [16+P]=state, params+locals+awaiters.
        const StructDecl* promiseSd = findStructDecl(tu, fn->promiseStructName);
        const uint64_t promiseSize = (promiseSd != nullptr) ? promiseSd->sizeBytes : 8u;
        const uint64_t promisePadded = ((promiseSize + 7u) / 8u) * 8u;
        const uint64_t promiseOff = 16u;
        const uint64_t stateOff = promiseOff + promisePadded;
        uint64_t cursor = stateOff + 8u;

        std::unordered_map<std::string, uint64_t> frameOffsets;
        std::vector<uint64_t> paramOffsets;
        for (const ParamDecl& p : fn->params) {
            frameOffsets[p.name] = cursor;
            paramOffsets.push_back(cursor);
            const uint64_t pSz = std::max<uint64_t>(8u, ((p.richType.scalarSizeBytes() + 7u) / 8u) * 8u);
            cursor += pSz;
        }

        HIRFunction dummyFn;
        LoweringState sizeHelper(tu, module, module.mangledSymbols, globalSymbols, dummyFn, abi, emittedRtti);
        std::vector<std::pair<std::string, uint64_t>> bodyLocals;
        collectCoroLocals(fn->body, sizeHelper, bodyLocals);
        for (const auto& [name, sz] : bodyLocals) {
            if (!frameOffsets.contains(name)) {
                frameOffsets[name] = cursor;
                cursor += std::max<uint64_t>(8u, ((sz + 7u) / 8u) * 8u);
            }
        }

        auto allocFrameSlot = [&](uint64_t sz) -> uint64_t {
            const uint64_t off = cursor;
            cursor += std::max<uint64_t>(8u, ((sz + 7u) / 8u) * 8u);
            return off;
        };

        auto toAggABI = [](const SysVParamABI& p) -> SysVAggregateABI {
            SysVAggregateABI out;
            out.isAggregate = p.isAggregate;
            out.isMemory = p.isMemory;
            out.isNonTrivialForCalls = p.isNonTrivialForCalls;
            out.sizeBytes = p.sizeBytes;
            out.alignBytes = p.alignBytes;
            out.eightbyteCount = p.eightbyteCount;
            out.eightbytes[0] = p.eightbytes[0];
            out.eightbytes[1] = p.eightbytes[1];
            return out;
        };

        auto resolveMethodSym = [&](const std::string& structName, const std::string& methodName) -> std::string {
            const std::string qName = structName + "::" + methodName;
            const auto symIt = module.mangledSymbols.find(qName);
            if (symIt != module.mangledSymbols.end()) {
                return symIt->second;
            }
            const StructDecl* sd = findStructDecl(tu, structName);
            if (const FunctionDecl* m = findCoroStructMethod(sd, methodName)) {
                return abi.mangleItaniumSymbol(*m);
            }
            return "";
        };

        auto emitMethodCallStmts = [&](
                                       uint32_t frameSlot,
                                       uint64_t objOff,
                                       const std::string& structName,
                                       const std::string& methodName,
                                       std::vector<std::unique_ptr<HIRExpr>> extraArgs,
                                       std::vector<SysVParamABI> extraArgABIs,
                                       uint64_t aggDestOff,
                                       uint32_t scalarDestLocal,
                                       std::vector<std::unique_ptr<HIRStmt>>& out) -> const FunctionDecl* {
            const StructDecl* sd = findStructDecl(tu, structName);
            const FunctionDecl* mDecl = findCoroStructMethod(sd, methodName);
            const std::string sym = resolveMethodSym(structName, methodName);
            if (sym.empty()) {
                return nullptr;
            }
            auto call = std::make_unique<HIRCallExpr>();
            const Type retRich = (mDecl != nullptr) ? mDecl->returnRichType : Type::fromTypeKind(TypeKind::Void);
            call->type = retRich.toTypeKind();
            call->richType = retRich;
            call->calleeSymbol = sym;
            call->args.push_back(makeFramePtrAt(frameSlot, objOff));
            call->callArgABIs.push_back(SysVParamABI { });
            for (size_t i = 0; i < extraArgs.size(); ++i) {
                call->args.push_back(std::move(extraArgs[i]));
                if (i < extraArgABIs.size()) {
                    call->callArgABIs.push_back(extraArgABIs[i]);
                } else {
                    call->callArgABIs.push_back(SysVParamABI { });
                }
            }
            const SysVParamABI retABI = abi.classifySysVType(retRich, &tu);
            call->callReturnABI = toAggABI(retABI);
            if (retABI.isAggregate && aggDestOff != UINT64_MAX) {
                if (retABI.isMemory) {
                    call->callHasSret = true;
                    call->args.insert(call->args.begin(), makeFramePtrAt(frameSlot, aggDestOff));
                    call->callArgABIs.insert(call->callArgABIs.begin(), SysVParamABI { });
                } else {
                    call->aggRetDest = makeFramePtrAt(frameSlot, aggDestOff);
                }
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(call);
                out.push_back(std::move(es));
            } else if (!retABI.isAggregate && scalarDestLocal != UINT32_MAX && call->type != TypeKind::Void) {
                auto assign = std::make_unique<HIRAssignExpr>();
                assign->type = call->type;
                assign->richType = call->richType;
                assign->localIndex = scalarDestLocal;
                assign->value = std::move(call);
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(assign);
                out.push_back(std::move(es));
            } else {
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(call);
                out.push_back(std::move(es));
            }
            return mDecl;
        };

        auto emitHandleArg = [&](
                                 LoweringState& ls,
                                 uint32_t frameSlot,
                                 const FunctionDecl* suspDecl,
                                 std::vector<std::unique_ptr<HIRExpr>>& args,
                                 std::vector<SysVParamABI>& argABIs,
                                 std::vector<std::unique_ptr<HIRStmt>>& out) {
            if (suspDecl == nullptr || suspDecl->params.empty()) {
                return;
            }
            const Type& hType = suspDecl->params[0].richType;
            const SysVParamABI hAbi = abi.classifySysVType(hType, &tu);
            if (hAbi.isAggregate) {
                const uint32_t hSlot = ls.declareLocal("__coro_h_arg", hType);
                auto hAddr = std::make_unique<HIRAddrOfLocalExpr>();
                hAddr->type = TypeKind::Int64;
                hAddr->richType.base = BaseTypeKind::UInt64;
                hAddr->localIndex = hSlot;
                auto frameRef = makeFramePtrAt(frameSlot, 0u);
                auto st = std::make_unique<HIRStoreMemExpr>();
                st->type = TypeKind::Int64;
                st->richType.base = BaseTypeKind::UInt64;
                st->address = std::move(hAddr);
                st->value = std::move(frameRef);
                st->sizeBytes = 8u;
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(st);
                out.push_back(std::move(es));

                auto hRef = std::make_unique<HIRAddrOfLocalExpr>();
                hRef->type = TypeKind::Int64;
                hRef->richType.base = BaseTypeKind::UInt64;
                hRef->localIndex = hSlot;
                args.push_back(std::move(hRef));
                argABIs.push_back(hAbi);
            } else {
                args.push_back(makeFramePtrAt(frameSlot, 0u));
                argABIs.push_back(hAbi);
            }
        };

        auto emitSymTransferResume = [&](
                                         LoweringState& ls,
                                         uint32_t frameSlot,
                                         uint64_t nextHandleOff,
                                         std::vector<std::unique_ptr<HIRStmt>>& out) {
            Type voidPtr { };
            voidPtr.base = BaseTypeKind::Void;
            voidPtr.pointerDepth = 1;
            const uint32_t nextFrameLocal = ls.declareLocal("__coro_sym_frame", voidPtr);
            const uint32_t nextFnLocal = ls.declareLocal("__coro_sym_fn", voidPtr);

            auto loadFrame = std::make_unique<HIRLoadMemExpr>();
            loadFrame->type = TypeKind::Int64;
            loadFrame->richType = voidPtr;
            loadFrame->address = makeFramePtrAt(frameSlot, nextHandleOff);
            loadFrame->sizeBytes = 8u;
            auto assignF = std::make_unique<HIRAssignExpr>();
            assignF->type = TypeKind::Int64;
            assignF->richType = voidPtr;
            assignF->localIndex = nextFrameLocal;
            assignF->value = std::move(loadFrame);
            auto esF = std::make_unique<HIRExprStmt>();
            esF->expr = std::move(assignF);
            out.push_back(std::move(esF));

            auto fRef1 = std::make_unique<HIRLocalRef>();
            fRef1->type = TypeKind::Int64;
            fRef1->richType = voidPtr;
            fRef1->localIndex = nextFrameLocal;
            auto nzFrame = std::make_unique<HIRBinaryExpr>();
            nzFrame->type = TypeKind::Bool;
            nzFrame->richType = Type::fromTypeKind(TypeKind::Bool);
            nzFrame->op = BinaryOp::Ne;
            nzFrame->lhs = std::move(fRef1);
            nzFrame->rhs = makeI64Const(0);

            auto ifNonNull = std::make_unique<HIRIfStmt>();
            ifNonNull->condition = std::move(nzFrame);

            auto fRef2 = std::make_unique<HIRLocalRef>();
            fRef2->type = TypeKind::Int64;
            fRef2->richType = voidPtr;
            fRef2->localIndex = nextFrameLocal;
            auto loadFn = std::make_unique<HIRLoadMemExpr>();
            loadFn->type = TypeKind::Int64;
            loadFn->richType = voidPtr;
            loadFn->address = std::move(fRef2);
            loadFn->sizeBytes = 8u;
            auto assignFn = std::make_unique<HIRAssignExpr>();
            assignFn->type = TypeKind::Int64;
            assignFn->richType = voidPtr;
            assignFn->localIndex = nextFnLocal;
            assignFn->value = std::move(loadFn);
            auto esFn = std::make_unique<HIRExprStmt>();
            esFn->expr = std::move(assignFn);
            ifNonNull->thenStmts.push_back(std::move(esFn));

            auto fnRef1 = std::make_unique<HIRLocalRef>();
            fnRef1->type = TypeKind::Int64;
            fnRef1->richType = voidPtr;
            fnRef1->localIndex = nextFnLocal;
            auto nzFn = std::make_unique<HIRBinaryExpr>();
            nzFn->type = TypeKind::Bool;
            nzFn->richType = Type::fromTypeKind(TypeKind::Bool);
            nzFn->op = BinaryOp::Ne;
            nzFn->lhs = std::move(fnRef1);
            nzFn->rhs = makeI64Const(0);

            auto ifFnValid = std::make_unique<HIRIfStmt>();
            ifFnValid->condition = std::move(nzFn);
            auto icall = std::make_unique<HIRCallIndirectExpr>();
            icall->type = TypeKind::Void;
            icall->richType = Type::fromTypeKind(TypeKind::Void);
            auto fnRef2 = std::make_unique<HIRLocalRef>();
            fnRef2->type = TypeKind::Int64;
            fnRef2->richType = voidPtr;
            fnRef2->localIndex = nextFnLocal;
            icall->calleeAddr = std::move(fnRef2);
            auto fRef3 = std::make_unique<HIRLocalRef>();
            fRef3->type = TypeKind::Int64;
            fRef3->richType = voidPtr;
            fRef3->localIndex = nextFrameLocal;
            icall->args.push_back(std::move(fRef3));
            icall->callArgABIs.push_back(SysVParamABI { });
            auto esCall = std::make_unique<HIRExprStmt>();
            esCall->expr = std::move(icall);
            ifFnValid->thenStmts.push_back(std::move(esCall));

            ifNonNull->thenStmts.push_back(std::move(ifFnValid));
            out.push_back(std::move(ifNonNull));
        };

        // 1. Emit resume state machine helper: fn.__coro_resume(void* __coro_frame).
        {
            HIRFunction resumeFn;
            resumeFn.sourceName = resumeSym;
            resumeFn.symbolName = resumeSym;
            resumeFn.returnType = TypeKind::Void;
            resumeFn.returnRichType = Type::fromTypeKind(TypeKind::Void);
            resumeFn.hasBody = true;
            Type voidPtr { };
            voidPtr.base = BaseTypeKind::Void;
            voidPtr.pointerDepth = 1;
            resumeFn.paramTypes.push_back(TypeKind::Int64);
            resumeFn.paramRichTypes.push_back(voidPtr);

            LoweringState rs(tu, module, module.mangledSymbols, globalSymbols, resumeFn, abi, emittedRtti);
            const uint32_t frameSlot = rs.declareLocal("__coro_frame", voidPtr);
            rs.enableCoroutineFrame(frameSlot, frameOffsets);
            const uint32_t curStateLocal = rs.declareLocal("__cur_coro_state", Type::fromTypeKind(TypeKind::Int64));

            struct CoroStateBlock {
                std::vector<std::unique_ptr<HIRStmt>> stmts;
            };
            std::vector<CoroStateBlock> states;
            auto newState = [&]() -> int64_t {
                const int64_t id = static_cast<int64_t>(states.size());
                states.emplace_back();
                return id;
            };
            auto emitPromiseCall = [&](const std::string& methodName, const Expr* argExpr, std::vector<std::unique_ptr<HIRStmt>>& out) {
                const std::string sym = resolveMethodSym(fn->promiseStructName, methodName);
                if (sym.empty()) {
                    return;
                }
                auto call = std::make_unique<HIRCallExpr>();
                call->type = TypeKind::Void;
                call->richType = Type::fromTypeKind(TypeKind::Void);
                call->calleeSymbol = sym;
                call->args.push_back(makeFramePtrAt(frameSlot, promiseOff));
                call->callArgABIs.push_back(SysVParamABI { });
                if (argExpr != nullptr) {
                    auto loweredArg = rs.lowerExpr(argExpr);
                    call->callArgABIs.push_back(abi.classifySysVType(loweredArg->richType, &tu));
                    call->args.push_back(std::move(loweredArg));
                }
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(call);
                out.push_back(std::move(es));
            };

            auto emitJumpState = [&](int64_t curId, int64_t targetId) {
                states[static_cast<size_t>(curId)].stmts.push_back(
                    makeFrameStore(frameSlot, stateOff, makeI64Const(targetId), 8u));
                states[static_cast<size_t>(curId)].stmts.push_back(std::make_unique<HIRContinueStmt>());
            };

            const int64_t entryState = newState();
            const int64_t finalSuspendState = newState();

            // Emit full awaiter protocol at curId, advancing curId to resume state.
            auto emitAwaitSequence = [&](
                                         const std::string& awaiterStructName,
                                         uint64_t awaiterOff,
                                         const Type& resultRichType,
                                         uint64_t resultSlotOff,
                                         int64_t& curId) {
                if (awaiterStructName == "std::suspend_never") {
                    return;
                }
                const StructDecl* awaiterSd = findStructDecl(tu, awaiterStructName);
                const FunctionDecl* readyDecl = findCoroStructMethod(awaiterSd, "await_ready");
                const FunctionDecl* suspDecl = findCoroStructMethod(awaiterSd, "await_suspend");
                const FunctionDecl* resumeDecl = findCoroStructMethod(awaiterSd, "await_resume");

                const int64_t nextId = newState();
                std::vector<std::unique_ptr<HIRStmt>>& curStmts = states[static_cast<size_t>(curId)].stmts;

                uint32_t readyLocal = UINT32_MAX;
                if (readyDecl != nullptr) {
                    readyLocal = rs.declareLocal("__coro_ready", Type::fromTypeKind(TypeKind::Bool));
                    emitMethodCallStmts(
                        frameSlot, awaiterOff, awaiterStructName, "await_ready",
                        { }, { }, UINT64_MAX, readyLocal, curStmts);
                }

                auto buildSuspendBranch = [&](std::vector<std::unique_ptr<HIRStmt>>& suspOut) {
                    suspOut.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(nextId), 8u));
                    if (suspDecl != nullptr) {
                        std::vector<std::unique_ptr<HIRExpr>> args;
                        std::vector<SysVParamABI> argABIs;
                        emitHandleArg(rs, frameSlot, suspDecl, args, argABIs, suspOut);

                        const Type suspRet = suspDecl->returnRichType;
                        if (suspRet.base == BaseTypeKind::Bool && !suspRet.isPointer()) {
                            const uint32_t boolLocal = rs.declareLocal("__coro_susp_bool", suspRet);
                            emitMethodCallStmts(
                                frameSlot, awaiterOff, awaiterStructName, "await_suspend",
                                std::move(args), std::move(argABIs), UINT64_MAX, boolLocal, suspOut);
                            auto bRef = std::make_unique<HIRLocalRef>();
                            bRef->type = TypeKind::Bool;
                            bRef->richType = suspRet;
                            bRef->localIndex = boolLocal;
                            auto ifRet = std::make_unique<HIRIfStmt>();
                            ifRet->condition = std::move(bRef);
                            ifRet->thenStmts.push_back(std::make_unique<HIRReturnStmt>());
                            ifRet->elseStmts.push_back(std::make_unique<HIRContinueStmt>());
                            suspOut.push_back(std::move(ifRet));
                            return;
                        }
                        if (suspRet.base == BaseTypeKind::Struct && !suspRet.isPointer()
                            && suspRet.structName.rfind("std::coroutine_handle", 0) == 0) {
                            const uint64_t nextHOff = allocFrameSlot(8u);
                            emitMethodCallStmts(
                                frameSlot, awaiterOff, awaiterStructName, "await_suspend",
                                std::move(args), std::move(argABIs), nextHOff, UINT32_MAX, suspOut);
                            emitSymTransferResume(rs, frameSlot, nextHOff, suspOut);
                            suspOut.push_back(std::make_unique<HIRReturnStmt>());
                            return;
                        }
                        emitMethodCallStmts(
                            frameSlot, awaiterOff, awaiterStructName, "await_suspend",
                            std::move(args), std::move(argABIs), UINT64_MAX, UINT32_MAX, suspOut);
                    }
                    suspOut.push_back(std::make_unique<HIRReturnStmt>());
                };

                if (readyLocal != UINT32_MAX) {
                    auto rRef = std::make_unique<HIRLocalRef>();
                    rRef->type = TypeKind::Bool;
                    rRef->richType = Type::fromTypeKind(TypeKind::Bool);
                    rRef->localIndex = readyLocal;
                    auto ifReady = std::make_unique<HIRIfStmt>();
                    ifReady->condition = std::move(rRef);
                    ifReady->thenStmts.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(nextId), 8u));
                    ifReady->thenStmts.push_back(std::make_unique<HIRContinueStmt>());
                    buildSuspendBranch(ifReady->elseStmts);
                    curStmts.push_back(std::move(ifReady));
                } else {
                    buildSuspendBranch(curStmts);
                }

                // At nextId, invoke await_resume() and store result if requested.
                if (resumeDecl != nullptr) {
                    std::vector<std::unique_ptr<HIRStmt>>& nextStmts = states[static_cast<size_t>(nextId)].stmts;
                    const SysVParamABI resAbi = abi.classifySysVType(resultRichType, &tu);
                    if (resultSlotOff != UINT64_MAX && resultRichType.base != BaseTypeKind::Void) {
                        if (resAbi.isAggregate) {
                            emitMethodCallStmts(
                                frameSlot, awaiterOff, awaiterStructName, "await_resume",
                                { }, { }, resultSlotOff, UINT32_MAX, nextStmts);
                        } else {
                            const uint32_t resLocal = rs.declareLocal("__coro_await_res", resultRichType);
                            emitMethodCallStmts(
                                frameSlot, awaiterOff, awaiterStructName, "await_resume",
                                { }, { }, UINT64_MAX, resLocal, nextStmts);
                            auto resRef = std::make_unique<HIRLocalRef>();
                            resRef->type = resultRichType.toTypeKind();
                            resRef->richType = resultRichType;
                            resRef->localIndex = resLocal;
                            const uint8_t sz = static_cast<uint8_t>(std::max<uint64_t>(1u, resultRichType.scalarSizeBytes()));
                            nextStmts.push_back(makeFrameStore(frameSlot, resultSlotOff, std::move(resRef), sz));
                        }
                    } else {
                        emitMethodCallStmts(
                            frameSlot, awaiterOff, awaiterStructName, "await_resume",
                            { }, { }, UINT64_MAX, UINT32_MAX, nextStmts);
                    }
                }
                curId = nextId;
            };

            auto lowerAwaitExpr = [&](const CoAwaitExpr* ca, uint64_t resultSlotOff, int64_t& curId) {
                if (ca == nullptr || ca->operand == nullptr) {
                    return;
                }
                std::string awaiterStruct = (ca->awaitTransformDecl != nullptr)
                    ? ca->awaitTransformDecl->returnRichType.structName
                    : ca->operand->richType.structName;
                const StructDecl* opSd = findStructDecl(tu, awaiterStruct);
                const uint64_t opSz = (opSd != nullptr) ? std::max<uint64_t>(8u, opSd->sizeBytes) : 8u;
                const uint64_t opOff = allocFrameSlot(opSz);

                // Evaluate operand (or promise.await_transform(operand)) into frame slot opOff.
                if (ca->awaitTransformDecl != nullptr) {
                    // [ISO/IEC 14882:2024 §7.6.2.4] Lower promise_type::await_transform(operand).
                    const Type retRich = ca->awaitTransformDecl->returnRichType;
                    auto atCall = std::make_unique<HIRCallExpr>();
                    atCall->type = retRich.toTypeKind();
                    atCall->richType = retRich;
                    atCall->calleeSymbol = abi.mangleItaniumSymbol(*ca->awaitTransformDecl);
                    atCall->args.push_back(makeFramePtrAt(frameSlot, promiseOff));
                    atCall->callArgABIs.push_back(SysVParamABI { });
                    if (!ca->awaitTransformDecl->params.empty()) {
                        const Type& pT = ca->awaitTransformDecl->params[0].richType;
                        atCall->args.push_back(rs.lowerArgForParam(ca->operand, pT));
                        atCall->callArgABIs.push_back(abi.classifySysVType(pT, &tu));
                    } else {
                        atCall->args.push_back(rs.lowerExpr(ca->operand));
                        atCall->callArgABIs.push_back(SysVParamABI { });
                    }
                    const SysVParamABI retABI = abi.classifySysVType(retRich, &tu);
                    atCall->callReturnABI = toAggABI(retABI);
                    if (retABI.isAggregate) {
                        if (retABI.isMemory) {
                            atCall->callHasSret = true;
                            atCall->args.insert(atCall->args.begin(), makeFramePtrAt(frameSlot, opOff));
                            atCall->callArgABIs.insert(atCall->callArgABIs.begin(), SysVParamABI { });
                        } else {
                            atCall->aggRetDest = makeFramePtrAt(frameSlot, opOff);
                        }
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(atCall);
                        states[static_cast<size_t>(curId)].stmts.push_back(std::move(es));
                    } else if (retRich.isReference && retRich.base == BaseTypeKind::Struct) {
                        Type voidPtrT { };
                        voidPtrT.base = BaseTypeKind::Void;
                        voidPtrT.pointerDepth = 1;
                        const uint32_t srcPtrLocal = rs.declareLocal("__coro_op_ptr", voidPtrT);
                        auto opAssign = std::make_unique<HIRAssignExpr>();
                        opAssign->type = TypeKind::Int64;
                        opAssign->richType = voidPtrT;
                        opAssign->localIndex = srcPtrLocal;
                        opAssign->value = std::move(atCall);
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(opAssign);
                        states[static_cast<size_t>(curId)].stmts.push_back(std::move(es));

                        for (uint64_t off = 0; off < opSz; off += 8u) {
                            auto srcAddr = std::make_unique<HIRLocalRef>();
                            srcAddr->type = TypeKind::Int64;
                            srcAddr->richType = voidPtrT;
                            srcAddr->localIndex = srcPtrLocal;
                            std::unique_ptr<HIRExpr> loadAddr = std::move(srcAddr);
                            if (off > 0u) {
                                auto ptrOff = std::make_unique<HIRBinaryExpr>();
                                ptrOff->type = TypeKind::Int64;
                                ptrOff->richType = voidPtrT;
                                ptrOff->op = BinaryOp::Add;
                                ptrOff->lhs = std::move(loadAddr);
                                ptrOff->rhs = makeI64Const(static_cast<int64_t>(off));
                                loadAddr = std::move(ptrOff);
                            }
                            auto ld = std::make_unique<HIRLoadMemExpr>();
                            ld->type = TypeKind::Int64;
                            ld->richType.base = BaseTypeKind::UInt64;
                            ld->address = std::move(loadAddr);
                            ld->sizeBytes = 8u;
                            states[static_cast<size_t>(curId)].stmts.push_back(
                                makeFrameStore(frameSlot, opOff + off, std::move(ld), 8u));
                        }
                    } else {
                        states[static_cast<size_t>(curId)].stmts.push_back(
                            makeFrameStore(frameSlot, opOff, std::move(atCall), 8u));
                    }
                } else {
                    std::unique_ptr<HIRExpr> opLowered = rs.lowerExpr(ca->operand);
                    const Type opType = ca->operand->richType;
                    if (opType.base == BaseTypeKind::Struct && !opType.isPointer()) {
                        Type voidPtrT { };
                        voidPtrT.base = BaseTypeKind::Void;
                        voidPtrT.pointerDepth = 1;
                        const uint32_t srcPtrLocal = rs.declareLocal("__coro_op_ptr", voidPtrT);
                        auto opAssign = std::make_unique<HIRAssignExpr>();
                        opAssign->type = TypeKind::Int64;
                        opAssign->richType = voidPtrT;
                        opAssign->localIndex = srcPtrLocal;
                        opAssign->value = std::move(opLowered);
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(opAssign);
                        states[static_cast<size_t>(curId)].stmts.push_back(std::move(es));

                        for (uint64_t off = 0; off < opSz; off += 8u) {
                            auto srcAddr = std::make_unique<HIRLocalRef>();
                            srcAddr->type = TypeKind::Int64;
                            srcAddr->richType = voidPtrT;
                            srcAddr->localIndex = srcPtrLocal;
                            std::unique_ptr<HIRExpr> loadAddr = std::move(srcAddr);
                            if (off > 0u) {
                                auto ptrOff = std::make_unique<HIRBinaryExpr>();
                                ptrOff->type = TypeKind::Int64;
                                ptrOff->richType = voidPtrT;
                                ptrOff->op = BinaryOp::Add;
                                ptrOff->lhs = std::move(loadAddr);
                                ptrOff->rhs = makeI64Const(static_cast<int64_t>(off));
                                loadAddr = std::move(ptrOff);
                            }
                            auto ld = std::make_unique<HIRLoadMemExpr>();
                            ld->type = TypeKind::Int64;
                            ld->richType.base = BaseTypeKind::UInt64;
                            ld->address = std::move(loadAddr);
                            ld->sizeBytes = 8u;
                            states[static_cast<size_t>(curId)].stmts.push_back(
                                makeFrameStore(frameSlot, opOff + off, std::move(ld), 8u));
                        }
                    } else {
                        states[static_cast<size_t>(curId)].stmts.push_back(
                            makeFrameStore(frameSlot, opOff, std::move(opLowered), 8u));
                    }
                }

                uint64_t awaiterOff = opOff;
                if (const FunctionDecl* coOp = findCoroStructMethod(opSd, "operator co_await")) {
                    if (coOp->returnRichType.base == BaseTypeKind::Struct && !coOp->returnRichType.isPointer()) {
                        awaiterStruct = coOp->returnRichType.structName;
                        const StructDecl* awSd = findStructDecl(tu, awaiterStruct);
                        const uint64_t awSz = (awSd != nullptr) ? std::max<uint64_t>(8u, awSd->sizeBytes) : 8u;
                        awaiterOff = allocFrameSlot(awSz);
                        emitMethodCallStmts(
                            frameSlot, opOff, opSd->qualifiedName, "operator co_await",
                            { }, { }, awaiterOff, UINT32_MAX, states[static_cast<size_t>(curId)].stmts);
                    }
                }

                emitAwaitSequence(awaiterStruct, awaiterOff, ca->richType, resultSlotOff, curId);
            };

            auto lowerYieldExpr = [&](const CoYieldExpr* cy, uint64_t resultSlotOff, int64_t& curId) {
                const FunctionDecl* yvDecl = findCoroStructMethod(promiseSd, "yield_value");
                if (yvDecl != nullptr && yvDecl->returnRichType.base == BaseTypeKind::Struct
                    && !yvDecl->returnRichType.isPointer()) {
                    const std::string awStruct = yvDecl->returnRichType.structName;
                    const StructDecl* awSd = findStructDecl(tu, awStruct);
                    const uint64_t awSz = (awSd != nullptr) ? std::max<uint64_t>(8u, awSd->sizeBytes) : 8u;
                    const uint64_t awOff = allocFrameSlot(awSz);
                    std::vector<std::unique_ptr<HIRExpr>> args;
                    std::vector<SysVParamABI> argABIs;
                    if (cy->value != nullptr) {
                        auto vExpr = rs.lowerExpr(cy->value);
                        argABIs.push_back(abi.classifySysVType(vExpr->richType, &tu));
                        args.push_back(std::move(vExpr));
                    }
                    emitMethodCallStmts(
                        frameSlot, promiseOff, fn->promiseStructName, "yield_value",
                        std::move(args), std::move(argABIs), awOff, UINT32_MAX,
                        states[static_cast<size_t>(curId)].stmts);
                    emitAwaitSequence(awStruct, awOff, cy->richType, resultSlotOff, curId);
                } else {
                    emitPromiseCall("yield_value", cy->value, states[static_cast<size_t>(curId)].stmts);
                    const int64_t nextId = newState();
                    states[static_cast<size_t>(curId)].stmts.push_back(
                        makeFrameStore(frameSlot, stateOff, makeI64Const(nextId), 8u));
                    states[static_cast<size_t>(curId)].stmts.push_back(std::make_unique<HIRReturnStmt>());
                    curId = nextId;
                }
            };

            auto buildSeq = [&](auto& self, const Stmt* s, int64_t& curId, int64_t brkId, int64_t contId, bool& term) -> void {
                if (s == nullptr || term) {
                    return;
                }
                if (const auto* blk = dynamic_cast<const CompoundStmt*>(s)) {
                    for (const Stmt* child : blk->statements) {
                        if (term) {
                            break;
                        }
                        self(self, child, curId, brkId, contId, term);
                    }
                    return;
                }
                if (const auto* vd = dynamic_cast<const VarDeclStmt*>(s)) {
                    const uint64_t slotOff = rs.coroFrameOffsets().at(vd->name);
                    if (const auto* ca = dynamic_cast<const CoAwaitExpr*>(vd->initializer)) {
                        lowerAwaitExpr(ca, slotOff, curId);
                        return;
                    }
                    if (const auto* cy = dynamic_cast<const CoYieldExpr*>(vd->initializer)) {
                        lowerYieldExpr(cy, slotOff, curId);
                        return;
                    }
                    if (vd->initializer != nullptr) {
                        const uint8_t sz = static_cast<uint8_t>(std::max<uint64_t>(1u, vd->richType.scalarSizeBytes()));
                        states[static_cast<size_t>(curId)].stmts.push_back(
                            makeFrameStore(frameSlot, slotOff, rs.lowerExpr(vd->initializer), sz));
                    }
                    return;
                }
                if (const auto* es = dynamic_cast<const ExprStmt*>(s)) {
                    if (const auto* cy = dynamic_cast<const CoYieldExpr*>(es->expr)) {
                        lowerYieldExpr(cy, UINT64_MAX, curId);
                        return;
                    }
                    if (const auto* ca = dynamic_cast<const CoAwaitExpr*>(es->expr)) {
                        lowerAwaitExpr(ca, UINT64_MAX, curId);
                        return;
                    }
                    if (const auto* bin = dynamic_cast<const BinaryExpr*>(es->expr)) {
                        if (bin->op == BinaryOp::Assign) {
                            if (const auto* lhsVar = dynamic_cast<const DeclRefExpr*>(bin->lhs)) {
                                if (const auto* ca = dynamic_cast<const CoAwaitExpr*>(bin->rhs)) {
                                    const uint64_t slotOff = rs.coroFrameOffsets().at(lhsVar->name);
                                    lowerAwaitExpr(ca, slotOff, curId);
                                    return;
                                }
                            }
                        }
                    }
                    states[static_cast<size_t>(curId)].stmts.push_back(rs.lowerStmt(es));
                    return;
                }
                if (const auto* cr = dynamic_cast<const CoReturnStmt*>(s)) {
                    if (cr->value != nullptr) {
                        emitPromiseCall("return_value", cr->value, states[static_cast<size_t>(curId)].stmts);
                    } else {
                        emitPromiseCall("return_void", nullptr, states[static_cast<size_t>(curId)].stmts);
                    }
                    emitJumpState(curId, finalSuspendState);
                    term = true;
                    return;
                }
                if (dynamic_cast<const BreakStmt*>(s) != nullptr) {
                    if (brkId >= 0) {
                        emitJumpState(curId, brkId);
                        term = true;
                    }
                    return;
                }
                if (dynamic_cast<const ContinueStmt*>(s) != nullptr) {
                    if (contId >= 0) {
                        emitJumpState(curId, contId);
                        term = true;
                    }
                    return;
                }
                if (const auto* ifs = dynamic_cast<const IfStmt*>(s)) {
                    const int64_t thenId = newState();
                    const int64_t elseId = (ifs->elseBranch != nullptr) ? newState() : -1;
                    const int64_t joinId = newState();

                    auto ifNode = std::make_unique<HIRIfStmt>();
                    ifNode->condition = rs.lowerExpr(ifs->condition);
                    {
                        auto setT = makeFrameStore(frameSlot, stateOff, makeI64Const(thenId), 8u);
                        ifNode->thenStmts.push_back(std::move(setT));
                        ifNode->thenStmts.push_back(std::make_unique<HIRContinueStmt>());
                    }
                    {
                        const int64_t falseTarget = (elseId >= 0) ? elseId : joinId;
                        auto setF = makeFrameStore(frameSlot, stateOff, makeI64Const(falseTarget), 8u);
                        ifNode->elseStmts.push_back(std::move(setF));
                        ifNode->elseStmts.push_back(std::make_unique<HIRContinueStmt>());
                    }
                    states[static_cast<size_t>(curId)].stmts.push_back(std::move(ifNode));

                    int64_t tCur = thenId;
                    bool tTerm = false;
                    self(self, ifs->thenBranch, tCur, brkId, contId, tTerm);
                    if (!tTerm) {
                        emitJumpState(tCur, joinId);
                    }

                    bool eTerm = false;
                    if (elseId >= 0) {
                        int64_t eCur = elseId;
                        self(self, ifs->elseBranch, eCur, brkId, contId, eTerm);
                        if (!eTerm) {
                            emitJumpState(eCur, joinId);
                        }
                    }

                    if (elseId >= 0 && tTerm && eTerm) {
                        term = true;
                    } else {
                        curId = joinId;
                    }
                    return;
                }
                if (const auto* ws = dynamic_cast<const WhileStmt*>(s)) {
                    const int64_t condId = newState();
                    const int64_t bodyId = newState();
                    const int64_t afterId = newState();
                    emitJumpState(curId, condId);

                    auto ifNode = std::make_unique<HIRIfStmt>();
                    ifNode->condition = rs.lowerExpr(ws->condition);
                    ifNode->thenStmts.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(bodyId), 8u));
                    ifNode->thenStmts.push_back(std::make_unique<HIRContinueStmt>());
                    ifNode->elseStmts.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(afterId), 8u));
                    ifNode->elseStmts.push_back(std::make_unique<HIRContinueStmt>());
                    states[static_cast<size_t>(condId)].stmts.push_back(std::move(ifNode));

                    int64_t bCur = bodyId;
                    bool bTerm = false;
                    self(self, ws->body, bCur, afterId, condId, bTerm);
                    if (!bTerm) {
                        emitJumpState(bCur, condId);
                    }
                    curId = afterId;
                    return;
                }
                if (const auto* fs = dynamic_cast<const ForStmt*>(s)) {
                    if (fs->init != nullptr) {
                        self(self, fs->init, curId, brkId, contId, term);
                        if (term) {
                            return;
                        }
                    }
                    const int64_t condId = newState();
                    const int64_t bodyId = newState();
                    const int64_t incrId = newState();
                    const int64_t afterId = newState();
                    emitJumpState(curId, condId);

                    if (fs->condition != nullptr) {
                        auto ifNode = std::make_unique<HIRIfStmt>();
                        ifNode->condition = rs.lowerExpr(fs->condition);
                        ifNode->thenStmts.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(bodyId), 8u));
                        ifNode->thenStmts.push_back(std::make_unique<HIRContinueStmt>());
                        ifNode->elseStmts.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(afterId), 8u));
                        ifNode->elseStmts.push_back(std::make_unique<HIRContinueStmt>());
                        states[static_cast<size_t>(condId)].stmts.push_back(std::move(ifNode));
                    } else {
                        emitJumpState(condId, bodyId);
                    }

                    int64_t bCur = bodyId;
                    bool bTerm = false;
                    self(self, fs->body, bCur, afterId, incrId, bTerm);
                    if (!bTerm) {
                        emitJumpState(bCur, incrId);
                    }

                    if (fs->increment != nullptr) {
                        auto incStmt = std::make_unique<HIRExprStmt>();
                        incStmt->expr = rs.lowerExpr(fs->increment);
                        states[static_cast<size_t>(incrId)].stmts.push_back(std::move(incStmt));
                    }
                    emitJumpState(incrId, condId);
                    curId = afterId;
                    return;
                }
                states[static_cast<size_t>(curId)].stmts.push_back(rs.lowerStmt(s));
            };

            int64_t activeState = entryState;
            bool bodyTerm = false;
            buildSeq(buildSeq, fn->body, activeState, -1, -1, bodyTerm);
            if (!bodyTerm) {
                emitPromiseCall("return_void", nullptr, states[static_cast<size_t>(activeState)].stmts);
                emitJumpState(activeState, finalSuspendState);
            }

            // Build final_suspend state: mark done ([frame+0]=0), invoke promise.final_suspend().
            {
                std::vector<std::unique_ptr<HIRStmt>>& finStmts = states[static_cast<size_t>(finalSuspendState)].stmts;
                finStmts.push_back(makeFrameStore(frameSlot, 0u, makeI64Const(0), 8u));
                finStmts.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(-1), 8u));

                const FunctionDecl* finDecl = findCoroStructMethod(promiseSd, "final_suspend");
                if (finDecl != nullptr && finDecl->returnRichType.base == BaseTypeKind::Struct
                    && !finDecl->returnRichType.isPointer()) {
                    const std::string finAwName = finDecl->returnRichType.structName;
                    const StructDecl* finAwSd = findStructDecl(tu, finAwName);
                    const uint64_t finAwSz = (finAwSd != nullptr) ? std::max<uint64_t>(8u, finAwSd->sizeBytes) : 8u;
                    const uint64_t finAwOff = allocFrameSlot(finAwSz);

                    emitMethodCallStmts(
                        frameSlot, promiseOff, fn->promiseStructName, "final_suspend",
                        { }, { }, finAwOff, UINT32_MAX, finStmts);

                    auto emitDestroyCall = [&](std::vector<std::unique_ptr<HIRStmt>>& dOut) {
                        auto dCall = std::make_unique<HIRCallExpr>();
                        dCall->type = TypeKind::Void;
                        dCall->richType = Type::fromTypeKind(TypeKind::Void);
                        dCall->calleeSymbol = destroySym;
                        dCall->args.push_back(makeFramePtrAt(frameSlot, 0u));
                        dCall->callArgABIs.push_back(SysVParamABI { });
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(dCall);
                        dOut.push_back(std::move(es));
                        dOut.push_back(std::make_unique<HIRReturnStmt>());
                    };

                    if (finAwName == "std::suspend_never") {
                        emitDestroyCall(finStmts);
                    } else {
                        const FunctionDecl* readyDecl = findCoroStructMethod(finAwSd, "await_ready");
                        const FunctionDecl* suspDecl = findCoroStructMethod(finAwSd, "await_suspend");
                        uint32_t finReadyLocal = UINT32_MAX;
                        if (readyDecl != nullptr) {
                            finReadyLocal = rs.declareLocal("__coro_fin_ready", Type::fromTypeKind(TypeKind::Bool));
                            emitMethodCallStmts(
                                frameSlot, finAwOff, finAwName, "await_ready",
                                { }, { }, UINT64_MAX, finReadyLocal, finStmts);
                        }

                        auto buildFinSuspend = [&](std::vector<std::unique_ptr<HIRStmt>>& sOut) {
                            if (suspDecl != nullptr) {
                                std::vector<std::unique_ptr<HIRExpr>> args;
                                std::vector<SysVParamABI> argABIs;
                                emitHandleArg(rs, frameSlot, suspDecl, args, argABIs, sOut);
                                const Type suspRet = suspDecl->returnRichType;
                                if (suspRet.base == BaseTypeKind::Bool && !suspRet.isPointer()) {
                                    const uint32_t bLocal = rs.declareLocal("__coro_fin_bool", suspRet);
                                    emitMethodCallStmts(
                                        frameSlot, finAwOff, finAwName, "await_suspend",
                                        std::move(args), std::move(argABIs), UINT64_MAX, bLocal, sOut);
                                    auto bRef = std::make_unique<HIRLocalRef>();
                                    bRef->type = TypeKind::Bool;
                                    bRef->richType = suspRet;
                                    bRef->localIndex = bLocal;
                                    auto ifRet = std::make_unique<HIRIfStmt>();
                                    ifRet->condition = std::move(bRef);
                                    ifRet->thenStmts.push_back(std::make_unique<HIRReturnStmt>());
                                    emitDestroyCall(ifRet->elseStmts);
                                    sOut.push_back(std::move(ifRet));
                                    return;
                                }
                                if (suspRet.base == BaseTypeKind::Struct && !suspRet.isPointer()
                                    && suspRet.structName.rfind("std::coroutine_handle", 0) == 0) {
                                    const uint64_t nextHOff = allocFrameSlot(8u);
                                    emitMethodCallStmts(
                                        frameSlot, finAwOff, finAwName, "await_suspend",
                                        std::move(args), std::move(argABIs), nextHOff, UINT32_MAX, sOut);
                                    emitSymTransferResume(rs, frameSlot, nextHOff, sOut);
                                    sOut.push_back(std::make_unique<HIRReturnStmt>());
                                    return;
                                }
                                emitMethodCallStmts(
                                    frameSlot, finAwOff, finAwName, "await_suspend",
                                    std::move(args), std::move(argABIs), UINT64_MAX, UINT32_MAX, sOut);
                            }
                            sOut.push_back(std::make_unique<HIRReturnStmt>());
                        };

                        if (finReadyLocal != UINT32_MAX) {
                            auto rRef = std::make_unique<HIRLocalRef>();
                            rRef->type = TypeKind::Bool;
                            rRef->richType = Type::fromTypeKind(TypeKind::Bool);
                            rRef->localIndex = finReadyLocal;
                            auto ifFinReady = std::make_unique<HIRIfStmt>();
                            ifFinReady->condition = std::move(rRef);
                            emitDestroyCall(ifFinReady->thenStmts);
                            buildFinSuspend(ifFinReady->elseStmts);
                            finStmts.push_back(std::move(ifFinReady));
                        } else {
                            buildFinSuspend(finStmts);
                        }
                    }
                } else {
                    finStmts.push_back(std::make_unique<HIRReturnStmt>());
                }
            }

            // Build dispatch loop: while (true) { cur = frame[stateOff]; if (cur == 0) ... else return; }
            auto loop = std::make_unique<HIRWhileStmt>();
            auto trueCond = std::make_unique<HIRBoolConst>();
            trueCond->type = TypeKind::Bool;
            trueCond->richType = Type::fromTypeKind(TypeKind::Bool);
            trueCond->value = true;
            loop->condition = std::move(trueCond);

            auto loadCur = std::make_unique<HIRLoadMemExpr>();
            loadCur->type = TypeKind::Int64;
            loadCur->richType = Type::fromTypeKind(TypeKind::Int64);
            loadCur->address = makeFramePtrAt(frameSlot, stateOff);
            loadCur->sizeBytes = 8u;
            loadCur->isSigned = true;
            auto assignCur = std::make_unique<HIRAssignExpr>();
            assignCur->type = TypeKind::Int64;
            assignCur->richType = Type::fromTypeKind(TypeKind::Int64);
            assignCur->localIndex = curStateLocal;
            assignCur->value = std::move(loadCur);
            auto assignStmt = std::make_unique<HIRExprStmt>();
            assignStmt->expr = std::move(assignCur);
            loop->body.push_back(std::move(assignStmt));

            std::unique_ptr<HIRStmt> dispatchChain = std::make_unique<HIRReturnStmt>();
            for (size_t idx = states.size(); idx > 0; --idx) {
                const size_t stId = idx - 1;
                auto ifCase = std::make_unique<HIRIfStmt>();
                auto lhs = std::make_unique<HIRLocalRef>();
                lhs->type = TypeKind::Int64;
                lhs->richType = Type::fromTypeKind(TypeKind::Int64);
                lhs->localIndex = curStateLocal;
                auto cmp = std::make_unique<HIRBinaryExpr>();
                cmp->type = TypeKind::Bool;
                cmp->richType = Type::fromTypeKind(TypeKind::Bool);
                cmp->op = BinaryOp::Eq;
                cmp->lhs = std::move(lhs);
                cmp->rhs = makeI64Const(static_cast<int64_t>(stId));
                ifCase->condition = std::move(cmp);
                ifCase->thenStmts = std::move(states[stId].stmts);
                ifCase->elseStmts.push_back(std::move(dispatchChain));
                dispatchChain = std::move(ifCase);
            }

            // [ISO/IEC 14882:2024 §9.5.4] Wrap body dispatch in try/catch(...) -> promise.unhandled_exception() when TU throws.
            const std::string unhandSym = resolveMethodSym(fn->promiseStructName, "unhandled_exception");
            if (!unhandSym.empty() && tuHasThrowExpr(tu)) {
                auto tryNode = std::make_unique<HIRTryStmt>();
                tryNode->tryBody.push_back(std::move(dispatchChain));

                CompoundStmt emptyCatchBody;
                CatchClause catchAll;
                catchAll.isCatchAll = true;
                catchAll.body = &emptyCatchBody;
                HIRCatchHandler handler = rs.lowerCatchClause(catchAll, false);
                // Insert promise.unhandled_exception() inside the __cxa_end_catch RAII wrapper.
                auto uhCall = std::make_unique<HIRCallExpr>();
                uhCall->type = TypeKind::Void;
                uhCall->richType = Type::fromTypeKind(TypeKind::Void);
                uhCall->calleeSymbol = unhandSym;
                uhCall->args.push_back(makeFramePtrAt(frameSlot, promiseOff));
                uhCall->callArgABIs.push_back(SysVParamABI { });
                auto uhEs = std::make_unique<HIRExprStmt>();
                uhEs->expr = std::move(uhCall);
                if (!handler.body.empty()) {
                    if (auto* cw = dynamic_cast<HIRTryStmt*>(handler.body[0].get())) {
                        cw->tryBody.push_back(std::move(uhEs));
                    } else {
                        handler.body.insert(handler.body.begin(), std::move(uhEs));
                    }
                } else {
                    handler.body.push_back(std::move(uhEs));
                }
                handler.body.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(finalSuspendState), 8u));
                handler.body.push_back(std::make_unique<HIRContinueStmt>());
                tryNode->handlers.push_back(std::move(handler));
                loop->body.push_back(std::move(tryNode));
            } else {
                loop->body.push_back(std::move(dispatchChain));
            }
            resumeFn.body.push_back(std::move(loop));
            module.functions.push_back(std::move(resumeFn));
        }

        const uint64_t frameSize = ((cursor + 15u) / 16u) * 16u;

        // 2. Emit destroy helper: clear [frame+0], call promise.~promise_type(), and deallocate via _ZdlPv.
        {
            HIRFunction destroyFn;
            destroyFn.sourceName = destroySym;
            destroyFn.symbolName = destroySym;
            destroyFn.returnType = TypeKind::Void;
            destroyFn.returnRichType = Type::fromTypeKind(TypeKind::Void);
            destroyFn.hasBody = true;
            Type voidPtr { };
            voidPtr.base = BaseTypeKind::Void;
            voidPtr.pointerDepth = 1;
            destroyFn.paramTypes.push_back(TypeKind::Int64);
            destroyFn.paramRichTypes.push_back(voidPtr);
            destroyFn.localTypes.push_back(TypeKind::Int64);
            destroyFn.localRichTypes.push_back(voidPtr);
            destroyFn.localSizes.push_back(8u);

            auto fRef = std::make_unique<HIRLocalRef>();
            fRef->type = TypeKind::Int64;
            fRef->richType = voidPtr;
            fRef->localIndex = 0u;
            auto isNull = std::make_unique<HIRBinaryExpr>();
            isNull->type = TypeKind::Bool;
            isNull->richType = Type::fromTypeKind(TypeKind::Bool);
            isNull->op = BinaryOp::Eq;
            isNull->lhs = std::move(fRef);
            isNull->rhs = makeI64Const(0);
            auto nullGuard = std::make_unique<HIRIfStmt>();
            nullGuard->condition = std::move(isNull);
            nullGuard->thenStmts.push_back(std::make_unique<HIRReturnStmt>());
            destroyFn.body.push_back(std::move(nullGuard));

            destroyFn.body.push_back(makeFrameStore(0u, 0u, makeI64Const(0), 8u));

            if (promiseSd != nullptr && promiseSd->hasDestructor && promiseSd->destructor != nullptr) {
                auto dtorCall = std::make_unique<HIRCallExpr>();
                dtorCall->type = TypeKind::Void;
                dtorCall->richType = Type::fromTypeKind(TypeKind::Void);
                dtorCall->calleeSymbol = abi.mangleDtorSymbol(*promiseSd->destructor, CtorDtorVariant::Complete);
                dtorCall->args.push_back(makeFramePtrAt(0u, promiseOff));
                dtorCall->callArgABIs.push_back(SysVParamABI { });
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(dtorCall);
                destroyFn.body.push_back(std::move(es));
            }

            const FunctionDecl* customDel = nullptr;
            if (promiseSd != nullptr) {
                for (const FunctionDecl* m : promiseSd->methods) {
                    if (m != nullptr && m->name == "operator delete") {
                        customDel = m;
                        break;
                    }
                }
            }
            auto freeCall = std::make_unique<HIRCallExpr>();
            freeCall->type = TypeKind::Void;
            freeCall->richType = Type::fromTypeKind(TypeKind::Void);
            freeCall->calleeSymbol = (customDel != nullptr) ? abi.mangleItaniumSymbol(*customDel) : "_ZdlPv";
            auto fArg = std::make_unique<HIRLocalRef>();
            fArg->type = TypeKind::Int64;
            fArg->richType = voidPtr;
            fArg->localIndex = 0u;
            freeCall->args.push_back(std::move(fArg));
            freeCall->callArgABIs.push_back(SysVParamABI { });
            if (customDel != nullptr && customDel->params.size() >= 2u) {
                freeCall->args.push_back(makeI64Const(static_cast<int64_t>(frameSize)));
                freeCall->callArgABIs.push_back(SysVParamABI { });
            }
            auto freeStmt = std::make_unique<HIRExprStmt>();
            freeStmt->expr = std::move(freeCall);
            destroyFn.body.push_back(std::move(freeStmt));
            destroyFn.body.push_back(std::make_unique<HIRReturnStmt>());
            module.functions.push_back(std::move(destroyFn));
        }

        // 3. Emit coroutine entry ramp function heap-allocating and initializing the frame.
        {
            HIRFunction hirFn;
            hirFn.sourceName = fn->name;
            hirFn.symbolName = entrySym;
            hirFn.returnType = fn->returnType;
            hirFn.returnRichType = fn->returnRichType;
            hirFn.hasBody = true;

            const SysVParamABI retParamABI = abi.classifySysVType(fn->returnRichType, &tu);
            hirFn.returnABI.isAggregate = retParamABI.isAggregate;
            hirFn.returnABI.isMemory = retParamABI.isMemory;
            hirFn.returnABI.isNonTrivialForCalls = retParamABI.isNonTrivialForCalls;
            hirFn.returnABI.sizeBytes = retParamABI.sizeBytes;
            hirFn.returnABI.alignBytes = retParamABI.alignBytes;
            hirFn.returnABI.eightbyteCount = retParamABI.eightbyteCount;
            hirFn.returnABI.eightbytes[0] = retParamABI.eightbytes[0];
            hirFn.returnABI.eightbytes[1] = retParamABI.eightbytes[1];

            LoweringState es(tu, module, module.mangledSymbols, globalSymbols, hirFn, abi, emittedRtti);
            es.setOwnerStruct(fn->ownerStruct);
            uint32_t sretSlot = 0u;
            size_t paramSlotBase = 0u;
            if (hirFn.returnABI.isAggregate && hirFn.returnABI.isMemory) {
                hirFn.hasSretParam = true;
                Type sretPtrType { };
                sretPtrType.base = BaseTypeKind::Void;
                sretPtrType.pointerDepth = 1;
                hirFn.paramTypes.push_back(TypeKind::Int64);
                hirFn.paramRichTypes.push_back(sretPtrType);
                hirFn.paramABIs.push_back(SysVParamABI { });
                sretSlot = es.declareLocal("__sret", sretPtrType);
                paramSlotBase = 1u;
            }
            for (const ParamDecl& param : fn->params) {
                const Type effType = (param.richType == Type::fromTypeKind(TypeKind::Int32) && param.type != TypeKind::Int32)
                    ? Type::fromTypeKind(param.type)
                    : param.richType;
                hirFn.paramTypes.push_back(param.type);
                hirFn.paramRichTypes.push_back(effType);
                const SysVParamABI pAbi = abi.classifySysVType(effType, &tu);
                hirFn.paramABIs.push_back(pAbi);
                es.declareLocal(param.name, effType);
            }

            Type voidPtr { };
            voidPtr.base = BaseTypeKind::Void;
            voidPtr.pointerDepth = 1;
            const uint32_t frameSlot = es.declareLocal("__coro_entry_frame", voidPtr);
            const uint32_t retSlot = es.declareLocal("__coro_ret_obj", fn->returnRichType);

            // Heap-allocate coroutine frame via promise_type::operator new or _Znwm(frameSize).
            const FunctionDecl* customNew = nullptr;
            const FunctionDecl* allocFailHook = nullptr;
            if (promiseSd != nullptr) {
                for (const FunctionDecl* m : promiseSd->methods) {
                    if (m != nullptr && m->name == "operator new") {
                        customNew = m;
                    } else if (m != nullptr && m->name == "get_return_object_on_allocation_failure") {
                        allocFailHook = m;
                    }
                }
            }
            auto allocCall = std::make_unique<HIRCallExpr>();
            allocCall->type = TypeKind::Int64;
            allocCall->richType = voidPtr;
            allocCall->calleeSymbol = (customNew != nullptr) ? abi.mangleItaniumSymbol(*customNew) : "_Znwm";
            allocCall->args.push_back(makeI64Const(static_cast<int64_t>(frameSize)));
            allocCall->callArgABIs.push_back(SysVParamABI { });
            auto assignFrame = std::make_unique<HIRAssignExpr>();
            assignFrame->type = TypeKind::Int64;
            assignFrame->richType = voidPtr;
            assignFrame->localIndex = frameSlot;
            assignFrame->value = std::move(allocCall);
            auto assignFrameStmt = std::make_unique<HIRExprStmt>();
            assignFrameStmt->expr = std::move(assignFrame);
            hirFn.body.push_back(std::move(assignFrameStmt));

            if (allocFailHook != nullptr) {
                // [ISO/IEC 14882:2024 §9.5.4/10] Handle coroutine frame allocation failure hook.
                auto fChk = std::make_unique<HIRLocalRef>();
                fChk->type = TypeKind::Int64;
                fChk->richType = voidPtr;
                fChk->localIndex = frameSlot;
                auto isNull = std::make_unique<HIRBinaryExpr>();
                isNull->type = TypeKind::Bool;
                isNull->richType = Type::fromTypeKind(TypeKind::Bool);
                isNull->op = BinaryOp::Eq;
                isNull->lhs = std::move(fChk);
                isNull->rhs = makeI64Const(0);
                auto failIf = std::make_unique<HIRIfStmt>();
                failIf->condition = std::move(isNull);
                auto failCall = std::make_unique<HIRCallExpr>();
                failCall->type = fn->returnRichType.toTypeKind();
                failCall->richType = fn->returnRichType;
                failCall->calleeSymbol = abi.mangleItaniumSymbol(*allocFailHook);
                auto failRet = std::make_unique<HIRReturnStmt>();
                failRet->value = es.wrapCallAggregateReturn(std::move(failCall), fn->returnRichType);
                failIf->thenStmts.push_back(std::move(failRet));
                hirFn.body.push_back(std::move(failIf));
            }

            // Store resume and destroy pointers into [frame + 0] and [frame + 8].
            auto resAddr = std::make_unique<HIRGlobalAddrExpr>();
            resAddr->type = TypeKind::Int64;
            resAddr->richType = voidPtr;
            resAddr->symbolName = resumeSym;
            hirFn.body.push_back(makeFrameStore(frameSlot, 0u, std::move(resAddr), 8u));

            auto dstAddr = std::make_unique<HIRGlobalAddrExpr>();
            dstAddr->type = TypeKind::Int64;
            dstAddr->richType = voidPtr;
            dstAddr->symbolName = destroySym;
            hirFn.body.push_back(makeFrameStore(frameSlot, 8u, std::move(dstAddr), 8u));

            // Zero promise storage and invoke default constructor when present.
            for (uint64_t p = 0; p < promisePadded; p += 8u) {
                hirFn.body.push_back(makeFrameStore(frameSlot, promiseOff + p, makeI64Const(0), 8u));
            }
            if (const auto ctorIt = module.mangledSymbols.find(fn->promiseStructName + "::__ctor#0");
                ctorIt != module.mangledSymbols.end()) {
                auto call = std::make_unique<HIRCallExpr>();
                call->type = TypeKind::Void;
                call->richType = Type::fromTypeKind(TypeKind::Void);
                call->calleeSymbol = ctorIt->second;
                call->args.push_back(makeFramePtrAt(frameSlot, promiseOff));
                call->callArgABIs.push_back(SysVParamABI { });
                auto esStmt = std::make_unique<HIRExprStmt>();
                esStmt->expr = std::move(call);
                hirFn.body.push_back(std::move(esStmt));
            }

            // Initialize state = 0 and copy parameters into frame slots.
            hirFn.body.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(0), 8u));
            for (size_t i = 0; i < fn->params.size(); ++i) {
                auto paramRef = std::make_unique<HIRLocalRef>();
                paramRef->type = hirFn.paramTypes[i + paramSlotBase];
                paramRef->richType = hirFn.paramRichTypes[i + paramSlotBase];
                paramRef->localIndex = static_cast<uint32_t>(i + paramSlotBase);
                const uint8_t sz = static_cast<uint8_t>(std::max<uint64_t>(1u, hirFn.paramRichTypes[i + paramSlotBase].scalarSizeBytes()));
                hirFn.body.push_back(makeFrameStore(frameSlot, paramOffsets[i], std::move(paramRef), sz));
            }

            // Call promise.get_return_object().
            const std::string groSym = resolveMethodSym(fn->promiseStructName, "get_return_object");
            if (!groSym.empty()) {
                auto call = std::make_unique<HIRCallExpr>();
                call->type = fn->returnType;
                call->richType = fn->returnRichType;
                call->callReturnABI = hirFn.returnABI;
                call->calleeSymbol = groSym;
                call->args.push_back(makeFramePtrAt(frameSlot, promiseOff));
                call->callArgABIs.push_back(SysVParamABI { });
                if (hirFn.returnABI.isAggregate) {
                    if (hirFn.returnABI.isMemory) {
                        auto sretRef = std::make_unique<HIRLocalRef>();
                        sretRef->type = TypeKind::Int64;
                        sretRef->richType.base = BaseTypeKind::UInt64;
                        sretRef->localIndex = sretSlot;
                        call->callHasSret = true;
                        call->args.insert(call->args.begin(), std::move(sretRef));
                        call->callArgABIs.insert(call->callArgABIs.begin(), SysVParamABI { });
                    } else {
                        auto retAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        retAddr->type = TypeKind::Int64;
                        retAddr->richType.base = BaseTypeKind::UInt64;
                        retAddr->localIndex = retSlot;
                        call->aggRetDest = std::move(retAddr);
                    }
                    auto esStmt = std::make_unique<HIRExprStmt>();
                    esStmt->expr = std::move(call);
                    hirFn.body.push_back(std::move(esStmt));
                } else {
                    auto assignRet = std::make_unique<HIRAssignExpr>();
                    assignRet->type = fn->returnType;
                    assignRet->richType = fn->returnRichType;
                    assignRet->localIndex = retSlot;
                    assignRet->value = std::move(call);
                    auto esStmt = std::make_unique<HIRExprStmt>();
                    esStmt->expr = std::move(assignRet);
                    hirFn.body.push_back(std::move(esStmt));
                }
            }

            // Evaluate initial_suspend(); resume immediately when await_ready() is true or await_suspend() returns false.
            const FunctionDecl* initDecl = findCoroStructMethod(promiseSd, "initial_suspend");
            if (initDecl != nullptr && initDecl->returnRichType.base == BaseTypeKind::Struct
                && !initDecl->returnRichType.isPointer()) {
                const std::string initAwName = initDecl->returnRichType.structName;
                const StructDecl* initAwSd = findStructDecl(tu, initAwName);
                const uint64_t initAwSz = (initAwSd != nullptr) ? std::max<uint64_t>(8u, initAwSd->sizeBytes) : 8u;
                const uint32_t initAwLocal = es.declareLocal("__coro_init_aw", initDecl->returnRichType);

                const std::string initSym = resolveMethodSym(fn->promiseStructName, "initial_suspend");
                if (!initSym.empty()) {
                    auto isCall = std::make_unique<HIRCallExpr>();
                    isCall->type = initDecl->returnRichType.toTypeKind();
                    isCall->richType = initDecl->returnRichType;
                    isCall->callReturnABI = toAggABI(abi.classifySysVType(initDecl->returnRichType, &tu));
                    isCall->calleeSymbol = initSym;
                    isCall->args.push_back(makeFramePtrAt(frameSlot, promiseOff));
                    isCall->callArgABIs.push_back(SysVParamABI { });
                    if (isCall->callReturnABI.isAggregate) {
                        auto awAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        awAddr->type = TypeKind::Int64;
                        awAddr->richType.base = BaseTypeKind::UInt64;
                        awAddr->localIndex = initAwLocal;
                        isCall->aggRetDest = std::move(awAddr);
                    }
                    auto esStmt = std::make_unique<HIRExprStmt>();
                    esStmt->expr = std::move(isCall);
                    hirFn.body.push_back(std::move(esStmt));
                }

                auto emitRampResume = [&](std::vector<std::unique_ptr<HIRStmt>>& rOut) {
                    auto resCall = std::make_unique<HIRCallExpr>();
                    resCall->type = TypeKind::Void;
                    resCall->richType = Type::fromTypeKind(TypeKind::Void);
                    resCall->calleeSymbol = resumeSym;
                    resCall->args.push_back(makeFramePtrAt(frameSlot, 0u));
                    resCall->callArgABIs.push_back(SysVParamABI { });
                    auto resStmt = std::make_unique<HIRExprStmt>();
                    resStmt->expr = std::move(resCall);
                    rOut.push_back(std::move(resStmt));
                };

                if (initAwName == "std::suspend_never") {
                    emitRampResume(hirFn.body);
                } else {
                    const FunctionDecl* readyDecl = findCoroStructMethod(initAwSd, "await_ready");
                    const FunctionDecl* suspDecl = findCoroStructMethod(initAwSd, "await_suspend");
                    const std::string readySym = resolveMethodSym(initAwName, "await_ready");
                    const std::string suspSym = resolveMethodSym(initAwName, "await_suspend");
                    if (readyDecl != nullptr && !readySym.empty()) {
                        const uint32_t rLocal = es.declareLocal("__coro_init_ready", Type::fromTypeKind(TypeKind::Bool));
                        auto rCall = std::make_unique<HIRCallExpr>();
                        rCall->type = TypeKind::Bool;
                        rCall->richType = Type::fromTypeKind(TypeKind::Bool);
                        rCall->calleeSymbol = readySym;
                        auto awAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        awAddr->type = TypeKind::Int64;
                        awAddr->richType.base = BaseTypeKind::UInt64;
                        awAddr->localIndex = initAwLocal;
                        rCall->args.push_back(std::move(awAddr));
                        rCall->callArgABIs.push_back(SysVParamABI { });
                        auto rAssign = std::make_unique<HIRAssignExpr>();
                        rAssign->type = TypeKind::Bool;
                        rAssign->richType = Type::fromTypeKind(TypeKind::Bool);
                        rAssign->localIndex = rLocal;
                        rAssign->value = std::move(rCall);
                        auto rEs = std::make_unique<HIRExprStmt>();
                        rEs->expr = std::move(rAssign);
                        hirFn.body.push_back(std::move(rEs));

                        auto rRef = std::make_unique<HIRLocalRef>();
                        rRef->type = TypeKind::Bool;
                        rRef->richType = Type::fromTypeKind(TypeKind::Bool);
                        rRef->localIndex = rLocal;
                        auto ifReady = std::make_unique<HIRIfStmt>();
                        ifReady->condition = std::move(rRef);
                        emitRampResume(ifReady->thenStmts);

                        if (suspDecl != nullptr && !suspSym.empty()) {
                            std::vector<std::unique_ptr<HIRExpr>> sArgs;
                            std::vector<SysVParamABI> sABIs;
                            auto awAddr2 = std::make_unique<HIRAddrOfLocalExpr>();
                            awAddr2->type = TypeKind::Int64;
                            awAddr2->richType.base = BaseTypeKind::UInt64;
                            awAddr2->localIndex = initAwLocal;
                            sArgs.push_back(std::move(awAddr2));
                            sABIs.push_back(SysVParamABI { });
                            emitHandleArg(es, frameSlot, suspDecl, sArgs, sABIs, ifReady->elseStmts);
                            auto sCall = std::make_unique<HIRCallExpr>();
                            sCall->type = suspDecl->returnRichType.toTypeKind();
                            sCall->richType = suspDecl->returnRichType;
                            sCall->callReturnABI = toAggABI(abi.classifySysVType(suspDecl->returnRichType, &tu));
                            sCall->calleeSymbol = suspSym;
                            sCall->args = std::move(sArgs);
                            sCall->callArgABIs = std::move(sABIs);
                            if (suspDecl->returnRichType.base == BaseTypeKind::Bool && !suspDecl->returnRichType.isPointer()) {
                                const uint32_t bLocal = es.declareLocal("__coro_init_b", Type::fromTypeKind(TypeKind::Bool));
                                auto bAssign = std::make_unique<HIRAssignExpr>();
                                bAssign->type = TypeKind::Bool;
                                bAssign->richType = Type::fromTypeKind(TypeKind::Bool);
                                bAssign->localIndex = bLocal;
                                bAssign->value = std::move(sCall);
                                auto bEs = std::make_unique<HIRExprStmt>();
                                bEs->expr = std::move(bAssign);
                                ifReady->elseStmts.push_back(std::move(bEs));
                                auto bRef = std::make_unique<HIRLocalRef>();
                                bRef->type = TypeKind::Bool;
                                bRef->richType = Type::fromTypeKind(TypeKind::Bool);
                                bRef->localIndex = bLocal;
                                auto ifNotSusp = std::make_unique<HIRIfStmt>();
                                ifNotSusp->condition = std::move(bRef);
                                emitRampResume(ifNotSusp->elseStmts);
                                ifReady->elseStmts.push_back(std::move(ifNotSusp));
                            } else {
                                auto sEs = std::make_unique<HIRExprStmt>();
                                sEs->expr = std::move(sCall);
                                ifReady->elseStmts.push_back(std::move(sEs));
                            }
                        }
                        hirFn.body.push_back(std::move(ifReady));
                    }
                }
                (void)initAwSz;
            }

            auto retStmt = std::make_unique<HIRReturnStmt>();
            if (hirFn.returnABI.isAggregate && hirFn.returnABI.isMemory) {
                auto retSret = std::make_unique<HIRLocalRef>();
                retSret->type = TypeKind::Int64;
                retSret->richType.base = BaseTypeKind::UInt64;
                retSret->localIndex = sretSlot;
                retStmt->value = std::move(retSret);
            } else if (hirFn.returnABI.isAggregate) {
                auto retAddr = std::make_unique<HIRAddrOfLocalExpr>();
                retAddr->type = TypeKind::Int64;
                retAddr->richType.base = BaseTypeKind::UInt64;
                retAddr->localIndex = retSlot;
                retStmt->value = std::move(retAddr);
            } else {
                auto retVal = std::make_unique<HIRLocalRef>();
                retVal->type = fn->returnType;
                retVal->richType = fn->returnRichType;
                retVal->localIndex = retSlot;
                retStmt->value = std::move(retVal);
            }
            hirFn.body.push_back(std::move(retStmt));
            module.functions.push_back(std::move(hirFn));
        }
    }

    /**
     * @brief Lower one AST FunctionDecl into an HIRFunction.
     * @param fn AST FunctionDecl.
     * @param tu Enclosing TranslationUnit.
     * @param module Output HIRModule.
     * @param globalSymbols Global variable symbol map.
     * @param abi ABI calculator for Itanium symbol mangling.
     * @param emittedRtti Deduplicated RTTI global symbol tracker.
     */
    void lowerFunctionDecl(
        const FunctionDecl* fn,
        const TranslationUnit& tu,
        HIRModule& module,
        const std::unordered_map<std::string, std::string>& globalSymbols,
        const ABIInfo& abi,
        std::unordered_set<std::string>& emittedRtti)
    {
        if (fn->isConsteval && !fn->isVirtual) {
            // [ISO/IEC 14882:2024 §7.7] Immediate functions exist only for compile-time evaluation.
            return;
        }
        if (fn->isCoroutine && !fn->isDeclarationOnly && fn->body != nullptr) {
            lowerCoroutineFunction(fn, tu, module, globalSymbols, abi, emittedRtti);
            return;
        }
        auto lowerSingleVariant = [&](CtorDtorVariant variant, bool emitVirtualBases) {
            HIRFunction hirFn;
            hirFn.sourceName = fn->name;
            if (fn->isConstructor && !fn->ownerStruct.empty()) {
                hirFn.symbolName = abi.mangleCtorSymbol(*fn, variant);
            } else if (fn->isDestructor && !fn->ownerStruct.empty()) {
                hirFn.symbolName = abi.mangleDtorSymbol(*fn, variant);
            } else {
                hirFn.symbolName = abi.mangleItaniumSymbol(*fn);
            }
            hirFn.returnType = fn->returnType;
            hirFn.returnRichType = fn->returnRichType;
            hirFn.hasBody = !fn->isDeclarationOnly && fn->body != nullptr;
            hirFn.isVariadic = fn->isVariadic;
            hirFn.isNoexcept = fn->isNoexcept;

            if (fn->isStatic && fn->ownerStruct.empty() && hirFn.hasBody && fn->name != "main") {
                // [ISO/IEC 14882:2024 §6.6/3] File-scope static and anonymous-namespace functions have internal linkage.
                hirFn.isLocal = true;
            } else if (fn->ownerStruct.starts_with("__lambda_") && hirFn.hasBody) {
                // [ISO/IEC 14882:2024 §7.5.5] Lambda closure call operators are unique to their TU.
                hirFn.isLocal = true;
            } else if (fn->isWeak && fn->name != "main") {
                hirFn.comdatGroup = hirFn.symbolName;
                hirFn.isWeak = true;
                hirFn.isExplicitWeak = true;
                if (!hirFn.hasBody) {
                    module.weakUndefSymbols.push_back(hirFn.symbolName);
                }
            } else if ((fn->isInline || fn->isConstexpr || fn->isConsteval || fn->isTemplateInstantiation
                           || ((fn->isConstructor || fn->isDestructor) && (fn->isDefaulted || fn->isInline)))
                && fn->name != "main" && fn->linkage != LinkageKind::ExternC) {
                // [ISO/IEC 14882:2024 §9.2.6/2, §11.4.2] Constexpr, inline, and defaulted special functions use COMDAT weak linkage.
                hirFn.comdatGroup = hirFn.symbolName;
                hirFn.isWeak = true;
                if (fn->isExplicitInstantiation) {
                    hirFn.isExplicitWeak = true;
                }
            }

            const SysVParamABI retParamABI = abi.classifySysVType(fn->returnRichType, &tu);
            hirFn.returnABI.isAggregate = retParamABI.isAggregate;
            hirFn.returnABI.isMemory = retParamABI.isMemory;
            hirFn.returnABI.isNonTrivialForCalls = retParamABI.isNonTrivialForCalls;
            hirFn.returnABI.sizeBytes = retParamABI.sizeBytes;
            hirFn.returnABI.alignBytes = retParamABI.alignBytes;
            hirFn.returnABI.eightbyteCount = retParamABI.eightbyteCount;
            hirFn.returnABI.eightbytes[0] = retParamABI.eightbytes[0];
            hirFn.returnABI.eightbytes[1] = retParamABI.eightbytes[1];

            LoweringState state(tu, module, module.mangledSymbols, globalSymbols, hirFn, abi, emittedRtti);
            state.setActiveFuncDecl(fn);
            state.setOwnerStruct(fn->ownerStruct);
            state.setIsConstevalFunc(fn->isConsteval);

            if (hirFn.returnABI.isAggregate && hirFn.returnABI.isMemory) {
                hirFn.hasSretParam = true;
                hirFn.returnType = TypeKind::Int64;
                Type sretT { };
                sretT.base = BaseTypeKind::UInt64;
                hirFn.paramTypes.push_back(TypeKind::Int64);
                hirFn.paramRichTypes.push_back(sretT);
                hirFn.paramABIs.push_back(SysVParamABI { });
                const uint32_t sretSlot = state.declareLocal("__sret", sretT);
                state.setSretLocalSlot(sretSlot);
            } else if (hirFn.returnABI.isAggregate) {
                hirFn.returnType = TypeKind::Int64;
            }

            const bool isExplicitObj = !fn->params.empty() && fn->params[0].isExplicitObject;
            if (fn->isMemberMethod && !fn->isStatic && !isExplicitObj) {
                Type thisPtr { };
                thisPtr.base = BaseTypeKind::Struct;
                thisPtr.structName = fn->ownerStruct;
                thisPtr.pointerDepth = 1;
                hirFn.paramTypes.push_back(TypeKind::Int64);
                hirFn.paramRichTypes.push_back(thisPtr);
                hirFn.paramABIs.push_back(SysVParamABI { });
                state.declareLocal("this", thisPtr);
            }

            for (const ParamDecl& param : fn->params) {
                const Type effType = (param.richType == Type::fromTypeKind(TypeKind::Int32) && param.type != TypeKind::Int32)
                    ? Type::fromTypeKind(param.type)
                    : param.richType;
                const SysVParamABI pAbi = abi.classifySysVType(effType, &tu);
                if (pAbi.isAggregate && pAbi.isNonTrivialForCalls) {
                    Type ptrT { };
                    ptrT.base = BaseTypeKind::UInt64;
                    hirFn.paramTypes.push_back(TypeKind::Int64);
                    hirFn.paramRichTypes.push_back(ptrT);
                    hirFn.paramABIs.push_back(SysVParamABI { });
                    const uint32_t slot = state.declareLocal(param.name, ptrT);
                    state.markNonTrivialParamSlot(slot);
                } else {
                    hirFn.paramTypes.push_back(param.type);
                    hirFn.paramRichTypes.push_back(effType);
                    hirFn.paramABIs.push_back(pAbi);
                    state.declareLocal(param.name, effType);
                }
            }

            if (hirFn.hasBody) {
                // Emit delegating or base/vptr/field initializers in constructors.
                if (fn->isConstructor) {
                    const StructDecl* ownerSd = findStructDecl(tu, fn->ownerStruct);
                    if (ownerSd != nullptr) {
                        if (fn->isDelegatingCtor && fn->delegatingTargetDecl != nullptr) {
                            auto dCall = std::make_unique<HIRCallExpr>();
                            dCall->type = TypeKind::Void;
                            dCall->richType = Type::fromTypeKind(TypeKind::Void);
                            dCall->calleeSymbol = abi.mangleCtorSymbol(*fn->delegatingTargetDecl, variant);
                            auto thisRef = std::make_unique<HIRLocalRef>();
                            thisRef->type = TypeKind::Int64;
                            thisRef->richType.base = BaseTypeKind::UInt64;
                            thisRef->localIndex = 0;
                            dCall->args.push_back(std::move(thisRef));
                            dCall->callArgABIs.push_back(SysVParamABI { });
                            if (!fn->memberInits.empty()) {
                                const MemberInit& di = fn->memberInits[0];
                                for (size_t ai = 0; ai < di.args.size(); ++ai) {
                                    if (ai < fn->delegatingTargetDecl->params.size()) {
                                        const Type& pT = fn->delegatingTargetDecl->params[ai].richType;
                                        dCall->args.push_back(state.lowerArgForParam(di.args[ai], pT));
                                        dCall->callArgABIs.push_back(abi.classifySysVType(pT, &tu));
                                    } else {
                                        dCall->args.push_back(state.lowerExpr(di.args[ai]));
                                        dCall->callArgABIs.push_back(SysVParamABI { });
                                    }
                                }
                            }
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(dCall);
                            hirFn.body.push_back(std::move(es));
                        } else {
                            auto emitBaseCtorCall = [&](const StructDecl* bSd, uint64_t bOff, bool asBaseSubobj) {
                                if (bSd == nullptr) {
                                    return;
                                }
                                const MemberInit* baseInit = nullptr;
                                for (const MemberInit& mi : fn->memberInits) {
                                    if (mi.memberName == bSd->qualifiedName || mi.memberName == bSd->name) {
                                        baseInit = &mi;
                                        break;
                                    }
                                }
                                const FunctionDecl* ctorDecl = findMatchingBaseCtorDecl(bSd, baseInit);
                                std::string calleeSym;
                                if (ctorDecl != nullptr) {
                                    const CtorDtorVariant bVar = (asBaseSubobj && !bSd->virtualBases.empty())
                                        ? CtorDtorVariant::Base
                                        : CtorDtorVariant::Complete;
                                    calleeSym = abi.mangleCtorSymbol(*ctorDecl, bVar);
                                }
                                if (calleeSym.empty()) {
                                    // [ISO/IEC 14882:2024 §11.9.3] Initialize base own NSDMIs when base has no user constructor.
                                    const size_t bOwnStart = std::min(bSd->ownFieldStartIndex, bSd->fields.size());
                                    const size_t bOwnEnd = std::min(bSd->ownFieldEndIndex, bSd->fields.size());
                                    for (size_t fi = bOwnStart; fi < bOwnEnd; ++fi) {
                                        const StructField& bf = bSd->fields[fi];
                                        if (bf.defaultInit == nullptr || bf.type.isArray()
                                            || (bf.type.base == BaseTypeKind::Struct && !bf.type.isPointer())) {
                                            continue;
                                        }
                                        const Expr* initExpr = bf.defaultInit;
                                        bool zeroInit = false;
                                        if (const auto* il = dynamic_cast<const InitListExpr*>(initExpr)) {
                                            if (il->elements.empty()) {
                                                zeroInit = true;
                                            } else if (il->elements.size() == 1) {
                                                initExpr = il->elements[0];
                                            } else {
                                                continue;
                                            }
                                        }
                                        auto basePtr = std::make_unique<HIRLocalRef>();
                                        basePtr->type = TypeKind::Int64;
                                        basePtr->richType.base = BaseTypeKind::UInt64;
                                        basePtr->localIndex = 0;
                                        auto store = std::make_unique<HIRStoreMemExpr>();
                                        store->type = bf.type.toTypeKind();
                                        store->richType = bf.type;
                                        store->address = state.adjustPtrStatic(
                                            std::move(basePtr),
                                            static_cast<int64_t>(bOff + bf.offsetBytes),
                                            false);
                                        if (zeroInit) {
                                            auto z = std::make_unique<HIRIntConst>();
                                            z->type = TypeKind::Int64;
                                            z->richType.base = BaseTypeKind::Int64;
                                            z->value = 0;
                                            store->value = state.wrapImplicitCast(std::move(z), bf.type);
                                        } else {
                                            store->value = state.wrapImplicitCast(state.lowerExpr(initExpr), bf.type);
                                        }
                                        store->sizeBytes = static_cast<uint8_t>(bf.type.scalarSizeBytes());
                                        auto es = std::make_unique<HIRExprStmt>();
                                        es->expr = std::move(store);
                                        hirFn.body.push_back(std::move(es));
                                    }
                                    return;
                                }
                                auto bCall = std::make_unique<HIRCallExpr>();
                                bCall->type = TypeKind::Void;
                                bCall->richType = Type::fromTypeKind(TypeKind::Void);
                                bCall->calleeSymbol = std::move(calleeSym);
                                auto thisRef = std::make_unique<HIRLocalRef>();
                                thisRef->type = TypeKind::Int64;
                                thisRef->richType.base = BaseTypeKind::UInt64;
                                thisRef->localIndex = 0;
                                bCall->args.push_back(state.adjustPtrStatic(std::move(thisRef), static_cast<int64_t>(bOff), false));
                                bCall->callArgABIs.push_back(SysVParamABI { });
                                if (baseInit != nullptr) {
                                    if (!baseInit->args.empty()) {
                                        for (size_t ai = 0; ai < baseInit->args.size(); ++ai) {
                                            if (ctorDecl != nullptr && ai < ctorDecl->params.size()) {
                                                const Type& pT = ctorDecl->params[ai].richType;
                                                bCall->args.push_back(state.lowerArgForParam(baseInit->args[ai], pT));
                                                bCall->callArgABIs.push_back(abi.classifySysVType(pT, &tu));
                                            } else {
                                                bCall->args.push_back(state.lowerExpr(baseInit->args[ai]));
                                                bCall->callArgABIs.push_back(SysVParamABI { });
                                            }
                                        }
                                    }
                                }
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(bCall);
                                hirFn.body.push_back(std::move(es));
                            };

                            if (emitVirtualBases) {
                                for (const BaseSubobjectInfo& vb : ownerSd->virtualBases) {
                                    emitBaseCtorCall(findStructDecl(tu, vb.baseQualifiedName), vb.offsetBytes, false);
                                }
                            }
                            for (const BaseClassSpec& bs : ownerSd->bases) {
                                if (bs.isVirtual) {
                                    continue;
                                }
                                const StructDecl* bSd = findStructDecl(tu, bs.baseName);
                                if (bSd != nullptr) {
                                    emitBaseCtorCall(bSd, findDirectBaseSubobjOffset(ownerSd, bSd->qualifiedName), true);
                                }
                            }

                            if (ownerSd->isPolymorphic || !ownerSd->virtualBases.empty()) {
                                const VtableLayoutInfo vtblInfo = computeVtableLayout(ownerSd, tu);
                                auto storeVptrAt = [&](uint64_t targetOffset, uint64_t ztvAddrPoint) {
                                    auto thisRef = std::make_unique<HIRLocalRef>();
                                    thisRef->type = TypeKind::Int64;
                                    thisRef->richType.base = BaseTypeKind::UInt64;
                                    thisRef->localIndex = 0;

                                    auto ztvAddr = std::make_unique<HIRGlobalAddrExpr>();
                                    ztvAddr->type = TypeKind::Int64;
                                    ztvAddr->richType.base = BaseTypeKind::UInt64;
                                    ztvAddr->symbolName = abi.mangleVtableSymbol(ownerSd->qualifiedName);

                                    auto off = std::make_unique<HIRIntConst>();
                                    off->type = TypeKind::Int64;
                                    off->richType.base = BaseTypeKind::UInt64;
                                    off->value = static_cast<int64_t>(ztvAddrPoint);

                                    auto vptrVal = std::make_unique<HIRBinaryExpr>();
                                    vptrVal->type = TypeKind::Int64;
                                    vptrVal->richType.base = BaseTypeKind::UInt64;
                                    vptrVal->op = BinaryOp::Add;
                                    vptrVal->lhs = std::move(ztvAddr);
                                    vptrVal->rhs = std::move(off);

                                    auto store = std::make_unique<HIRStoreMemExpr>();
                                    store->type = TypeKind::Int64;
                                    store->richType.base = BaseTypeKind::UInt64;
                                    store->address = state.adjustPtrStatic(std::move(thisRef), static_cast<int64_t>(targetOffset), false);
                                    store->value = std::move(vptrVal);
                                    store->sizeBytes = 8;

                                    auto es = std::make_unique<HIRExprStmt>();
                                    es->expr = std::move(store);
                                    hirFn.body.push_back(std::move(es));
                                };

                                storeVptrAt(0u, vtblInfo.primaryAddrPoint);
                                for (const BaseSubobjectInfo& sub : ownerSd->baseSubobjects) {
                                    if (sub.vptrIndex <= 0) {
                                        continue;
                                    }
                                    const size_t secIdx = static_cast<size_t>(sub.vptrIndex - 1);
                                    if (secIdx < vtblInfo.secAddrPoints.size()) {
                                        storeVptrAt(sub.offsetBytes, vtblInfo.secAddrPoints[secIdx]);
                                    }
                                }
                                for (const BaseSubobjectInfo& vb : ownerSd->virtualBases) {
                                    if (vb.vptrIndex <= 0) {
                                        continue;
                                    }
                                    const size_t secIdx = static_cast<size_t>(vb.vptrIndex - 1);
                                    if (secIdx < vtblInfo.secAddrPoints.size()) {
                                        storeVptrAt(vb.offsetBytes, vtblInfo.secAddrPoints[secIdx]);
                                    }
                                }
                            }

                            const size_t ownStart = std::min(ownerSd->ownFieldStartIndex, ownerSd->fields.size());
                            const size_t ownEnd = std::min(ownerSd->ownFieldEndIndex, ownerSd->fields.size());
                            auto lowerRemainingBody = [&](std::vector<std::unique_ptr<HIRStmt>>& bodyOut) {
                                const StructDecl* dtorOwner = fn->isDestructor ? findStructDecl(tu, fn->ownerStruct) : nullptr;
                                state.setDestructorStruct(dtorOwner);
                                state.pushDtorScope();
                                state.lowerStmtListWithCleanup(fn->body->statements, 0u, bodyOut);
                                state.popAndDestroyScope(bodyOut);
                                if (dtorOwner != nullptr
                                    && (bodyOut.empty() || dynamic_cast<const HIRReturnStmt*>(bodyOut.back().get()) == nullptr)) {
                                    state.emitDestroyStructMembersAndBase(dtorOwner, bodyOut);
                                }
                            };
                            auto lowerMemberInitsAndBody = [&](auto& selfRef, size_t miIdx, std::vector<std::unique_ptr<HIRStmt>>& outVec) -> void {
                                if (miIdx >= fn->memberInits.size()) {
                                    lowerRemainingBody(outVec);
                                    return;
                                }
                                const MemberInit& mi = fn->memberInits[miIdx];
                                const StructField* matchedField = nullptr;
                                for (size_t fi = ownStart; fi < ownEnd; ++fi) {
                                    if (ownerSd->fields[fi].name == mi.memberName) {
                                        matchedField = &ownerSd->fields[fi];
                                        break;
                                    }
                                }
                                std::string memberDtorSym;
                                uint64_t memberOffset = 0u;
                                if (matchedField != nullptr) {
                                    const StructField& field = *matchedField;
                                    memberOffset = field.offsetBytes;
                                    auto basePtr = std::make_unique<HIRLocalRef>();
                                    basePtr->type = TypeKind::Int64;
                                    basePtr->richType.base = BaseTypeKind::UInt64;
                                    basePtr->localIndex = 0;
                                    std::unique_ptr<HIRExpr> dstAddr = state.adjustPtrStatic(std::move(basePtr), static_cast<int64_t>(field.offsetBytes), false);
                                    if (field.isBitfield) {
                                        auto bf = state.emitStoreBitfield(
                                            std::move(dstAddr),
                                            std::max<uint64_t>(1u, field.type.scalarSizeBytes()),
                                            field.bitOffset,
                                            field.bitfieldWidthBits,
                                            field.type,
                                            state.lowerExpr(mi.value));
                                        auto es = std::make_unique<HIRExprStmt>();
                                        es->expr = std::move(bf);
                                        outVec.push_back(std::move(es));
                                    } else if (field.type.base == BaseTypeKind::Struct && !field.type.isPointer() && !field.type.isReference) {
                                        const StructDecl* fSd = findStructDecl(tu, field.type.structName);
                                        if (fSd != nullptr && fSd->destructor != nullptr) {
                                            memberDtorSym = abi.mangleItaniumSymbol(*fSd->destructor);
                                        }
                                        const FunctionDecl* mCtor = (fSd != nullptr) ? findMatchingBaseCtorDecl(fSd, &mi) : nullptr;
                                        if (mCtor != nullptr) {
                                            auto mCall = std::make_unique<HIRCallExpr>();
                                            mCall->type = TypeKind::Void;
                                            mCall->richType = Type::fromTypeKind(TypeKind::Void);
                                            mCall->calleeSymbol = abi.mangleCtorSymbol(*mCtor, CtorDtorVariant::Complete);
                                            mCall->args.push_back(std::move(dstAddr));
                                            mCall->callArgABIs.push_back(SysVParamABI { });
                                            for (size_t ai = 0; ai < mi.args.size(); ++ai) {
                                                if (ai < mCtor->params.size()) {
                                                    const Type& pT = mCtor->params[ai].richType;
                                                    mCall->args.push_back(state.lowerArgForParam(mi.args[ai], pT));
                                                    mCall->callArgABIs.push_back(abi.classifySysVType(pT, &tu));
                                                } else {
                                                    mCall->args.push_back(state.lowerExpr(mi.args[ai]));
                                                    mCall->callArgABIs.push_back(SysVParamABI { });
                                                }
                                            }
                                            auto es = std::make_unique<HIRExprStmt>();
                                            es->expr = std::move(mCall);
                                            outVec.push_back(std::move(es));
                                        } else if (mi.value != nullptr) {
                                            auto srcAddr = state.lowerStructAddr(mi.value);
                                            if (srcAddr != nullptr && dynamic_cast<const HIRIntConst*>(srcAddr.get()) == nullptr) {
                                                state.emitCopyBytes(std::move(dstAddr), std::move(srcAddr), state.sizeOfType(field.type), outVec);
                                            }
                                        } else if (mi.args.empty() && fSd != nullptr) {
                                            state.emitZeroBytes(std::move(dstAddr), state.sizeOfType(field.type), outVec);
                                            state.emitStructDefaultMemberInits(fSd, 0u, field.offsetBytes, { }, true, outVec, true);
                                        }
                                    } else if (mi.value != nullptr) {
                                        auto store = std::make_unique<HIRStoreMemExpr>();
                                        store->type = field.type.toTypeKind();
                                        store->richType = field.type;
                                        store->address = std::move(dstAddr);
                                        store->value = state.wrapImplicitCast(state.lowerExpr(mi.value), field.type);
                                        store->sizeBytes = static_cast<uint8_t>(field.type.scalarSizeBytes());
                                        auto es = std::make_unique<HIRExprStmt>();
                                        es->expr = std::move(store);
                                        outVec.push_back(std::move(es));
                                    }
                                }
                                if (!abi.target().noExceptions && !memberDtorSym.empty()) {
                                    auto cleanup = std::make_unique<HIRTryStmt>();
                                    cleanup->isCleanupOnly = true;
                                    auto dCall = std::make_unique<HIRCallExpr>();
                                    dCall->type = TypeKind::Void;
                                    dCall->richType = Type::fromTypeKind(TypeKind::Void);
                                    dCall->calleeSymbol = std::move(memberDtorSym);
                                    auto thisPtr = std::make_unique<HIRLocalRef>();
                                    thisPtr->type = TypeKind::Int64;
                                    thisPtr->richType.base = BaseTypeKind::UInt64;
                                    thisPtr->localIndex = 0;
                                    dCall->args.push_back(state.adjustPtrStatic(std::move(thisPtr), static_cast<int64_t>(memberOffset), false));
                                    auto es = std::make_unique<HIRExprStmt>();
                                    es->expr = std::move(dCall);
                                    cleanup->cleanupBody.push_back(std::move(es));
                                    selfRef(selfRef, miIdx + 1u, cleanup->tryBody);
                                    outVec.push_back(std::move(cleanup));
                                } else {
                                    selfRef(selfRef, miIdx + 1u, outVec);
                                }
                            };
                            // [ISO/IEC 14882:2024 §11.9.3] Emit NSDMIs for own scalar/pointer fields omitted from member-initializer list.
                            std::unordered_set<std::string> explicitMembers;
                            for (const MemberInit& mi : fn->memberInits) {
                                explicitMembers.insert(mi.memberName);
                            }
                            auto makeMemberPtr = [&](uint64_t off) -> std::unique_ptr<HIRExpr> {
                                auto basePtr = std::make_unique<HIRLocalRef>();
                                basePtr->type = TypeKind::Int64;
                                basePtr->richType.base = BaseTypeKind::UInt64;
                                basePtr->localIndex = 0;
                                return state.adjustPtrStatic(
                                    std::move(basePtr),
                                    static_cast<int64_t>(off),
                                    false);
                            };
                            for (size_t fi = ownStart; fi < ownEnd; ++fi) {
                                const StructField& field = ownerSd->fields[fi];
                                if (explicitMembers.contains(field.name)) {
                                    continue;
                                }
                                if (field.type.isArray()) {
                                    if (const auto* il = dynamic_cast<const InitListExpr*>(field.defaultInit);
                                        il != nullptr && il->elements.empty()) {
                                        state.emitZeroBytes(
                                            makeMemberPtr(field.offsetBytes),
                                            state.sizeOfType(field.type),
                                            hirFn.body);
                                    }
                                    continue;
                                }
                                if (field.type.base == BaseTypeKind::Struct && !field.type.isPointer()
                                    && !field.type.isReference) {
                                    const StructDecl* mSd = findStructDecl(tu, field.type.structName);
                                    if (field.defaultInit != nullptr) {
                                        const auto* il = dynamic_cast<const InitListExpr*>(field.defaultInit);
                                        if (il != nullptr && il->elements.empty()) {
                                            const auto ctorIt = (mSd != nullptr)
                                                ? globalSymbols.find(mSd->qualifiedName + "::__ctor#0")
                                                : globalSymbols.end();
                                            if (mSd != nullptr && ctorIt != globalSymbols.end()) {
                                                auto mCall = std::make_unique<HIRCallExpr>();
                                                mCall->type = TypeKind::Void;
                                                mCall->richType = Type::fromTypeKind(TypeKind::Void);
                                                mCall->calleeSymbol = ctorIt->second;
                                                mCall->args.push_back(makeMemberPtr(field.offsetBytes));
                                                mCall->callArgABIs.push_back(SysVParamABI { });
                                                auto es = std::make_unique<HIRExprStmt>();
                                                es->expr = std::move(mCall);
                                                hirFn.body.push_back(std::move(es));
                                            } else {
                                                state.emitZeroBytes(
                                                    makeMemberPtr(field.offsetBytes),
                                                    state.sizeOfType(field.type),
                                                    hirFn.body);
                                                if (mSd != nullptr && mSd != ownerSd) {
                                                    state.emitStructDefaultMemberInits(
                                                        mSd,
                                                        0u,
                                                        field.offsetBytes,
                                                        { },
                                                        true,
                                                        hirFn.body,
                                                        true);
                                                }
                                            }
                                        } else {
                                            state.emitCopyBytes(
                                                makeMemberPtr(field.offsetBytes),
                                                state.lowerStructAddr(field.defaultInit),
                                                state.sizeOfType(field.type),
                                                hirFn.body);
                                        }
                                    } else if (mSd != nullptr && mSd != ownerSd) {
                                        // [ISO/IEC 14882:2024 §11.9.3/9] Default-initialize omitted struct members.
                                        if (const auto ctorIt = globalSymbols.find(mSd->qualifiedName + "::__ctor#0");
                                            ctorIt != globalSymbols.end()) {
                                            auto mCall = std::make_unique<HIRCallExpr>();
                                            mCall->type = TypeKind::Void;
                                            mCall->richType = Type::fromTypeKind(TypeKind::Void);
                                            mCall->calleeSymbol = ctorIt->second;
                                            mCall->args.push_back(makeMemberPtr(field.offsetBytes));
                                            mCall->callArgABIs.push_back(SysVParamABI { });
                                            auto es = std::make_unique<HIRExprStmt>();
                                            es->expr = std::move(mCall);
                                            hirFn.body.push_back(std::move(es));
                                        } else if (state.structHasAnyNsdmi(mSd)) {
                                            state.emitStructDefaultMemberInits(
                                                mSd,
                                                0u,
                                                field.offsetBytes,
                                                { },
                                                false,
                                                hirFn.body,
                                                true);
                                        }
                                    }
                                    continue;
                                }
                                if (field.defaultInit == nullptr) {
                                    continue;
                                }
                                const Expr* initExpr = field.defaultInit;
                                bool zeroInit = false;
                                if (const auto* il = dynamic_cast<const InitListExpr*>(initExpr)) {
                                    if (il->elements.empty()) {
                                        zeroInit = true;
                                    } else if (il->elements.size() == 1) {
                                        initExpr = il->elements[0];
                                    } else {
                                        continue;
                                    }
                                }
                                auto basePtr = std::make_unique<HIRLocalRef>();
                                basePtr->type = TypeKind::Int64;
                                basePtr->richType.base = BaseTypeKind::UInt64;
                                basePtr->localIndex = 0;
                                auto store = std::make_unique<HIRStoreMemExpr>();
                                store->type = field.type.toTypeKind();
                                store->richType = field.type;
                                store->address = state.adjustPtrStatic(
                                    std::move(basePtr),
                                    static_cast<int64_t>(field.offsetBytes),
                                    false);
                                if (zeroInit) {
                                    auto z = std::make_unique<HIRIntConst>();
                                    z->type = TypeKind::Int64;
                                    z->richType.base = BaseTypeKind::Int64;
                                    z->value = 0;
                                    store->value = state.wrapImplicitCast(std::move(z), field.type);
                                } else {
                                    store->value = state.wrapImplicitCast(state.lowerExpr(initExpr), field.type);
                                }
                                store->sizeBytes = static_cast<uint8_t>(field.type.scalarSizeBytes());
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(store);
                                hirFn.body.push_back(std::move(es));
                            }
                            lowerMemberInitsAndBody(lowerMemberInitsAndBody, 0u, hirFn.body);
                        }
                    }
                }

                if (!(fn->isConstructor && !fn->isDelegatingCtor && !fn->ownerStruct.empty() && findStructDecl(tu, fn->ownerStruct) != nullptr)) {
                    const StructDecl* dtorOwner = fn->isDestructor ? findStructDecl(tu, fn->ownerStruct) : nullptr;
                    state.setDestructorStruct(dtorOwner);
                    state.pushDtorScope();
                    state.lowerStmtListWithCleanup(fn->body->statements, 0u, hirFn.body);
                    state.popAndDestroyScope(hirFn.body);
                    if (dtorOwner != nullptr
                        && (hirFn.body.empty() || dynamic_cast<const HIRReturnStmt*>(hirFn.body.back().get()) == nullptr)) {
                        state.emitDestroyStructMembersAndBase(dtorOwner, hirFn.body);
                    }
                }
                if (fn->isFunctionTryBlock && !fn->functionTryCatches.empty()) {
                    auto ftb = std::make_unique<HIRTryStmt>();
                    ftb->tryBody = std::move(hirFn.body);
                    for (const CatchClause& cc : fn->functionTryCatches) {
                        ftb->handlers.push_back(state.lowerCatchClause(cc, fn->isConstructor || fn->isDestructor));
                    }
                    hirFn.body.clear();
                    hirFn.body.push_back(std::move(ftb));
                }
                if (hirFn.isNoexcept && !abi.target().noExceptions && !abi.target().isFreestanding) {
                    // [ISO/IEC 14882:2024 §14.5] Omit noexcept terminate landing pads under -fno-exceptions and freestanding mode.
                    auto noexcWrap = std::make_unique<HIRTryStmt>();
                    noexcWrap->isNoexceptTerminate = true;
                    noexcWrap->tryBody = std::move(hirFn.body);
                    hirFn.body.clear();
                    hirFn.body.push_back(std::move(noexcWrap));
                }
            }
            module.functions.push_back(std::move(hirFn));
        };

        if (fn->isConstructor) {
            const StructDecl* ownerSd = findStructDecl(tu, fn->ownerStruct);
            if (ownerSd != nullptr && !ownerSd->virtualBases.empty()) {
                lowerSingleVariant(CtorDtorVariant::Base, false);
            }
            lowerSingleVariant(CtorDtorVariant::Complete, true);
        } else if (fn->isDestructor) {
            lowerSingleVariant(CtorDtorVariant::Complete, true);
            if (fn->isVirtual && !fn->isDeclarationOnly && fn->body != nullptr && !fn->ownerStruct.empty()) {
                // [Itanium C++ ABI §2.5.2] Emit D0 deleting destructor: calls D1(this) then _ZdlPv(this).
                HIRFunction d0Fn;
                d0Fn.sourceName = fn->name;
                d0Fn.symbolName = abi.mangleDtorSymbol(*fn, CtorDtorVariant::Deleting);
                d0Fn.returnType = TypeKind::Void;
                d0Fn.returnRichType = Type::fromTypeKind(TypeKind::Void);
                d0Fn.hasBody = true;
                d0Fn.comdatGroup = d0Fn.symbolName;
                d0Fn.isWeak = true;

                Type u64T { };
                u64T.base = BaseTypeKind::UInt64;
                d0Fn.paramTypes.push_back(TypeKind::Int64);
                d0Fn.paramRichTypes.push_back(u64T);
                d0Fn.paramABIs.push_back(SysVParamABI { });
                d0Fn.localTypes.push_back(TypeKind::Int64);
                d0Fn.localRichTypes.push_back(u64T);
                d0Fn.localSizes.push_back(8u);

                auto d1Call = std::make_unique<HIRCallExpr>();
                d1Call->type = TypeKind::Void;
                d1Call->richType = Type::fromTypeKind(TypeKind::Void);
                d1Call->calleeSymbol = abi.mangleDtorSymbol(*fn, CtorDtorVariant::Complete);
                auto this1 = std::make_unique<HIRLocalRef>();
                this1->type = TypeKind::Int64;
                this1->richType = u64T;
                this1->localIndex = 0;
                d1Call->args.push_back(std::move(this1));
                d1Call->callArgABIs.push_back(SysVParamABI { });
                auto es1 = std::make_unique<HIRExprStmt>();
                es1->expr = std::move(d1Call);
                d0Fn.body.push_back(std::move(es1));

                auto delCall = std::make_unique<HIRCallExpr>();
                delCall->type = TypeKind::Void;
                delCall->richType = Type::fromTypeKind(TypeKind::Void);
                delCall->calleeSymbol = "_ZdlPv";
                auto this2 = std::make_unique<HIRLocalRef>();
                this2->type = TypeKind::Int64;
                this2->richType = u64T;
                this2->localIndex = 0;
                delCall->args.push_back(std::move(this2));
                delCall->callArgABIs.push_back(SysVParamABI { });
                auto es2 = std::make_unique<HIRExprStmt>();
                es2->expr = std::move(delCall);
                d0Fn.body.push_back(std::move(es2));

                d0Fn.body.push_back(std::make_unique<HIRReturnStmt>());
                module.functions.push_back(std::move(d0Fn));
            }
        } else {
            lowerSingleVariant(CtorDtorVariant::Complete, true);
        }
    }

} // namespace

HIRModule HIRLowerer::lower(const TranslationUnit& tu, const ABIInfo& abi)
{
    HIRModule module;

    // 1. Register function ELF symbols (free functions + struct methods).
    for (const FunctionDecl* fn : tu.functions) {
        const std::string& qname = fn->qualifiedName.empty() ? fn->name : fn->qualifiedName;
        module.mangledSymbols[qname] = abi.mangleItaniumSymbol(*fn);
        if (fn->name != qname && !module.mangledSymbols.contains(fn->name)) {
            module.mangledSymbols[fn->name] = module.mangledSymbols[qname];
        }
    }
    for (const StructDecl* sd : tu.structs) {
        for (const FunctionDecl* method : sd->methods) {
            const std::string& qname = method->qualifiedName.empty() ? method->name : method->qualifiedName;
            const std::string sym = abi.mangleItaniumSymbol(*method);
            const std::string argcKey = qname + "#" + std::to_string(method->params.size());
            if (method->isConstMethod) {
                module.mangledSymbols[qname + "#const"] = sym;
                if (!module.mangledSymbols.contains(qname)) {
                    module.mangledSymbols[qname] = sym;
                }
                if (!module.mangledSymbols.contains(argcKey)) {
                    module.mangledSymbols[argcKey] = sym;
                }
            } else {
                module.mangledSymbols[qname] = sym;
                module.mangledSymbols[argcKey] = sym;
            }
            if (method->isConstructor) {
                const std::string ctorKey = sd->qualifiedName + "::__ctor";
                const std::string ctorArgcKey = ctorKey + "#" + std::to_string(method->params.size());
                module.mangledSymbols[ctorKey] = sym;
                module.mangledSymbols[ctorArgcKey] = sym;
            }
        }
        for (const FunctionDecl* friendFn : sd->friendFunctions) {
            const std::string& qname = friendFn->qualifiedName.empty() ? friendFn->name : friendFn->qualifiedName;
            const std::string sym = abi.mangleItaniumSymbol(*friendFn);
            module.mangledSymbols[qname] = sym;
            if (friendFn->name != qname && !module.mangledSymbols.contains(friendFn->name)) {
                module.mangledSymbols[friendFn->name] = sym;
            }
        }
    }

    // 2. Lower global variables into .rodata, .data, .bss, and .init_array for dynamic init.
    std::unordered_map<std::string, std::string> globalSymbols;
    std::vector<const GlobalVarDecl*> dynamicGlobals;
    auto resolveStaticAddrExpr = [&](const Expr* e, std::string& outSym, int64_t& outAddend) -> bool {
        if (e == nullptr) {
            return false;
        }
        auto lookupSym = [&](const std::string& name, bool isFnHint) -> bool {
            if (isFnHint || !globalSymbols.contains(name)) {
                if (const auto mit = module.mangledSymbols.find(name); mit != module.mangledSymbols.end()) {
                    outSym = mit->second;
                    outAddend = 0;
                    return true;
                }
            }
            if (const auto git = globalSymbols.find(name); git != globalSymbols.end()) {
                outSym = git->second;
                outAddend = 0;
                return true;
            }
            return false;
        };
        if (const auto* un = dynamic_cast<const UnaryExpr*>(e); un != nullptr && un->op == UnaryOp::AddressOf) {
            if (const auto* dref = dynamic_cast<const DeclRefExpr*>(un->operand)) {
                return lookupSym(dref->name, dref->richType.base == BaseTypeKind::Function);
            }
            if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(un->operand)) {
                return lookupSym(qref->resolvedQualifiedName, qref->richType.base == BaseTypeKind::Function);
            }
            return false;
        }
        if (const auto* dref = dynamic_cast<const DeclRefExpr*>(e)) {
            if (dref->richType.base == BaseTypeKind::Function) {
                return lookupSym(dref->name, true);
            }
            if (dref->richType.isArray()) {
                return lookupSym(dref->name, false);
            }
            return false;
        }
        if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(e)) {
            if (qref->richType.base == BaseTypeKind::Function) {
                return lookupSym(qref->resolvedQualifiedName, true);
            }
            if (qref->richType.isArray()) {
                return lookupSym(qref->resolvedQualifiedName, false);
            }
            return false;
        }
        return false;
    };
    auto isStaticLiteralExpr = [&](const Expr* e, bool allowAddrReloc = false) -> bool {
        if (e == nullptr) {
            return true;
        }
        if (dynamic_cast<const IntLiteralExpr*>(e) != nullptr
            || dynamic_cast<const FloatLiteralExpr*>(e) != nullptr
            || dynamic_cast<const BoolLiteralExpr*>(e) != nullptr
            || dynamic_cast<const StringLiteralExpr*>(e) != nullptr
            || dynamic_cast<const NullLiteralExpr*>(e) != nullptr
            || e->hasConstValue) {
            return true;
        }
        if (const auto* un = dynamic_cast<const UnaryExpr*>(e); un != nullptr && un->op == UnaryOp::Negate) {
            return dynamic_cast<const IntLiteralExpr*>(un->operand) != nullptr
                || dynamic_cast<const FloatLiteralExpr*>(un->operand) != nullptr;
        }
        if (allowAddrReloc) {
            std::string relSym;
            int64_t relAddend = 0;
            if (resolveStaticAddrExpr(e, relSym, relAddend)) {
                return true;
            }
        }
        return false;
    };

    for (const GlobalVarDecl* gv : tu.globals) {
        if (gv->isExtern) {
            globalSymbols[gv->qualifiedName] = gv->qualifiedName;
            globalSymbols[gv->name] = gv->qualifiedName;
            if (gv->isWeak) {
                module.weakUndefSymbols.push_back(gv->qualifiedName);
            }
            continue;
        }
        const std::string& sym = gv->qualifiedName;
        globalSymbols[gv->qualifiedName] = sym;
        globalSymbols[gv->name] = sym;

        uint64_t elemSz = gv->type.isReference ? 8u : gv->type.scalarSizeBytes();
        uint64_t align = gv->type.isReference ? 8u : gv->type.scalarAlignBytes();
        const StructDecl* gvSd = nullptr;
        if (!gv->type.isReference && gv->type.base == BaseTypeKind::Struct && gv->type.pointerDepth == 0) {
            if (const StructDecl* sd = findStructDecl(tu, gv->type.structName); sd != nullptr) {
                elemSz = sd->sizeBytes;
                align = sd->alignBytes;
                gvSd = sd;
            }
        }
        uint64_t totalCount = 1u;
        if (!gv->type.isReference && gv->type.arrayLength > 0) {
            bool walkedCanonical = false;
            if (tu.typeSystem != nullptr && gv->type.canonicalType.isValid()) {
                QualType cur = gv->type.canonicalType;
                bool first = true;
                while (cur.isValid() && tu.typeSystem->kindOf(cur) == TypeNodeKind::Array) {
                    walkedCanonical = true;
                    const auto& arrNode = tu.typeSystem->nodeOf(cur.id);
                    const uint64_t dim = (arrNode.arrayLength > 0) ? arrNode.arrayLength : (first ? gv->type.arrayLength : 1u);
                    if (dim > 0) {
                        totalCount *= dim;
                    }
                    cur = arrNode.elementType;
                    first = false;
                }
            }
            if (!walkedCanonical) {
                totalCount = gv->type.arrayLength;
            }
        }
        const uint64_t totalSz = elemSz * totalCount;
        const bool isConstData = gv->isConstexpr || gv->type.isConst;
        const bool hasInit = (gv->initializer != nullptr) || !gv->initValues.empty();
        const bool allowAddrReloc = gvSd == nullptr && !gv->isThreadLocal
            && (gv->type.isPointer() || gv->type.base == BaseTypeKind::Function
                || (gv->type.isArray() && elemSz == 8u));
        bool isDynamic = !gv->hasConstInitBytes
            && (gv->resolvedCtorDecl != nullptr
                || (gvSd != nullptr && gvSd->hasDestructor)
                || (gv->initializer != nullptr && !isStaticLiteralExpr(gv->initializer, allowAddrReloc)));
        std::string staticRefTargetSym;
        int64_t staticRefAddend = 0;
        bool hasStaticRefReloc = false;
        if (gv->type.isReference && gv->initializer != nullptr) {
            const Expr* refBase = gv->initializer;
            int64_t refIdx = 0;
            uint64_t refElemSz = 0;
            if (const auto* sub = dynamic_cast<const SubscriptExpr*>(gv->initializer)) {
                refBase = sub->base;
                if (sub->index != nullptr) {
                    if (const auto* il = dynamic_cast<const IntLiteralExpr*>(sub->index)) {
                        refIdx = il->value;
                    } else if (sub->index->hasConstValue) {
                        refIdx = sub->index->constValue;
                    }
                }
                if (sub->richType.base == BaseTypeKind::Struct && sub->richType.pointerDepth == 0) {
                    if (const StructDecl* sd = findStructDecl(tu, sub->richType.structName); sd != nullptr) {
                        refElemSz = sd->sizeBytes;
                    }
                } else {
                    refElemSz = sub->richType.scalarSizeBytes();
                }
            }
            if (const auto* dref = dynamic_cast<const DeclRefExpr*>(refBase)) {
                const auto git = globalSymbols.find(dref->name);
                if (git != globalSymbols.end()) {
                    staticRefTargetSym = git->second;
                    staticRefAddend = refIdx * static_cast<int64_t>(refElemSz);
                    hasStaticRefReloc = true;
                    isDynamic = false;
                }
            } else if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(refBase)) {
                const auto git = globalSymbols.find(qref->resolvedQualifiedName);
                if (git != globalSymbols.end()) {
                    staticRefTargetSym = git->second;
                    staticRefAddend = refIdx * static_cast<int64_t>(refElemSz);
                    hasStaticRefReloc = true;
                    isDynamic = false;
                }
            }
        }
        if (!isDynamic && !gv->hasConstInitBytes && !gv->initValues.empty()) {
            for (const Expr* elem : gv->initValues) {
                if (!isStaticLiteralExpr(elem, allowAddrReloc)) {
                    isDynamic = true;
                    break;
                }
            }
        }

        HIRGlobal hg;
        hg.symbolName = sym;
        hg.sizeBytes = totalSz;
        if (gv->isStatic && !gv->isWeak) {
            // [ISO/IEC 14882:2024 §6.6/3] File-scope static and anonymous-namespace variables have internal linkage.
            hg.isLocal = true;
        } else if (gv->isWeak || gv->isInline) {
            // [ISO/IEC 14882:2024 §9.2.8] Inline and weak globals use COMDAT weak linkage.
            hg.isWeak = true;
            hg.comdatGroup = sym;
        } else if ((gv->isConstexpr || gv->type.isConst) && !gv->isExtern && !gv->hasExplicitExtern) {
            // [ISO/IEC 14882:2024 §6.6/3] Non-inline const/constexpr namespace-scope variables have internal linkage.
            hg.isLocal = true;
        }
        hg.alignBytes = align;
        const auto* tlsZeroInt = dynamic_cast<const IntLiteralExpr*>(gv->initializer);
        const bool isZeroTlsInit = gv->isThreadLocal && gv->initializer != nullptr
            && !isDynamic
            && ((gv->initializer->hasConstValue && gv->initializer->constValue == 0)
                || (tlsZeroInt != nullptr && tlsZeroInt->value == 0));
        bool constInitAllZero = false;
        if (gv->hasConstInitBytes) {
            constInitAllZero = true;
            for (uint8_t b : gv->constInitBytes) {
                if (b != 0u) {
                    constInitAllZero = false;
                    break;
                }
            }
        }
        if ((!hasInit && !gv->hasConstInitBytes) || isDynamic || isZeroTlsInit || constInitAllZero) {
            hg.section = gv->isThreadLocal ? SectionKind::TBss : SectionKind::Bss;
            if (isDynamic) {
                dynamicGlobals.push_back(gv);
            }
        } else if (gv->hasConstInitBytes) {
            hg.section = gv->isThreadLocal ? SectionKind::TData : (isConstData ? SectionKind::Rodata : SectionKind::Data);
            hg.bytes = gv->constInitBytes;
            while (hg.bytes.size() < totalSz) {
                hg.bytes.push_back(0u);
            }
        } else {
            hg.section = gv->isThreadLocal ? SectionKind::TData : (isConstData ? SectionKind::Rodata : SectionKind::Data);
            auto encodeScalar = [&](const Expr* e, uint64_t w) {
                // [ISO/IEC 14882:2024 §6.9.3.2] Emit static symbol relocation for constant pointer and function address initializers.
                if (w == 8u) {
                    std::string relSym;
                    int64_t relAddend = 0;
                    if (resolveStaticAddrExpr(e, relSym, relAddend)) {
                        hg.relocations.push_back(HIRDataReloc { hg.bytes.size(), std::move(relSym), relAddend });
                        appendIntBytes(hg.bytes, 0ULL, 8u);
                        return;
                    }
                }
                uint64_t val = 0;
                if (const auto* il = dynamic_cast<const IntLiteralExpr*>(e)) {
                    val = static_cast<uint64_t>(il->value);
                } else if (const auto* fl = dynamic_cast<const FloatLiteralExpr*>(e)) {
                    if (w == 4) {
                        val = static_cast<uint64_t>(std::bit_cast<uint32_t>(static_cast<float>(fl->value)));
                    } else {
                        val = static_cast<uint64_t>(std::bit_cast<uint64_t>(fl->value));
                    }
                } else if (const auto* un = dynamic_cast<const UnaryExpr*>(e); un != nullptr && un->op == UnaryOp::Negate) {
                    if (const auto* il = dynamic_cast<const IntLiteralExpr*>(un->operand)) {
                        val = static_cast<uint64_t>(-il->value);
                    } else if (const auto* fl = dynamic_cast<const FloatLiteralExpr*>(un->operand)) {
                        const double neg = -fl->value;
                        if (w == 4) {
                            val = static_cast<uint64_t>(std::bit_cast<uint32_t>(static_cast<float>(neg)));
                        } else {
                            val = static_cast<uint64_t>(std::bit_cast<uint64_t>(neg));
                        }
                    }
                } else if (const auto* bl = dynamic_cast<const BoolLiteralExpr*>(e)) {
                    val = bl->value ? 1ULL : 0ULL;
                } else if (dynamic_cast<const NullLiteralExpr*>(e) != nullptr) {
                    val = 0ULL;
                } else if (e != nullptr && e->hasConstValue) {
                    val = static_cast<uint64_t>(e->constValue);
                }
                appendIntBytes(hg.bytes, val, w);
            };
            if (hasStaticRefReloc) {
                hg.bytes.assign(8u, 0u);
                hg.relocations.push_back(HIRDataReloc { 0u, std::move(staticRefTargetSym), staticRefAddend });
            } else if (const auto* sl = dynamic_cast<const StringLiteralExpr*>(gv->initializer)) {
                hg.bytes.assign(sl->value.begin(), sl->value.end());
                hg.bytes.push_back(0u);
                if (hg.sizeBytes < hg.bytes.size()) {
                    hg.sizeBytes = hg.bytes.size();
                }
                while (hg.bytes.size() < hg.sizeBytes) {
                    hg.bytes.push_back(0u);
                }
            } else if (gv->initializer != nullptr) {
                encodeScalar(gv->initializer, totalSz);
            } else {
                for (const Expr* elem : gv->initValues) {
                    encodeScalar(elem, elemSz);
                }
                while (hg.bytes.size() < totalSz) {
                    hg.bytes.push_back(0u);
                }
            }
        }
        if (!hg.relocations.empty() && hg.section == SectionKind::Rodata) {
            // Keep relocated globals in writable .data to avoid TEXTREL in PIC/PIE objects.
            hg.section = SectionKind::Data;
        }
        module.globals.push_back(std::move(hg));
    }

    // 2b. Emit Itanium ABI RTTI (_ZTS, _ZTI), vtable (_ZTV), and thunks for polymorphic classes.
    std::unordered_set<std::string> emittedRtti;
    std::unordered_set<std::string> emittedThunks;
    for (const StructDecl* sd : tu.structs) {
        if (!sd->isPolymorphic && sd->virtualBases.empty()) {
            continue;
        }
        Type stT { };
        stT.base = BaseTypeKind::Struct;
        stT.structName = sd->qualifiedName;
        const std::string rttiSym = ensureTypeInfoGlobals(stT, tu, module, emittedRtti, abi);
        const std::string ztvSym = abi.mangleVtableSymbol(sd->qualifiedName);
        if (!emittedRtti.contains(ztvSym)) {
            emittedRtti.insert(ztvSym);
            const VtableLayoutInfo vtblInfo = computeVtableLayout(sd, tu);
            HIRGlobal vtbl;
            vtbl.symbolName = ztvSym;
            vtbl.section = SectionKind::Rodata;
            vtbl.sizeBytes = vtblInfo.totalBytes;
            vtbl.alignBytes = 8;
            vtbl.bytes.assign(vtblInfo.totalBytes, 0u);
            vtbl.comdatGroup = ztvSym;
            vtbl.isWeak = true;

            // Emit primary vtable vbase_offset entries, RTTI, and slots.
            for (size_t k = 0; k < sd->virtualBases.size(); ++k) {
                const uint64_t slotOff = vtblInfo.primaryAddrPoint - (24u + k * 8u);
                writeInt64LE(vtbl.bytes, slotOff, static_cast<int64_t>(sd->virtualBases[k].offsetBytes));
            }
            vtbl.relocations.push_back(HIRDataReloc { vtblInfo.primaryAddrPoint - 8u, rttiSym, 0 });
            for (size_t i = 0; i < sd->vtableMethods.size(); ++i) {
                const FunctionDecl* vm = sd->vtableMethods[i];
                if (vm != nullptr && !vm->isPureVirtual) {
                    std::string slotSym;
                    if (vm->isDestructor) {
                        const bool isDeletingSlot = (i > 0 && sd->vtableMethods[i - 1u] == vm);
                        slotSym = abi.mangleDtorSymbol(
                            *vm,
                            isDeletingSlot ? CtorDtorVariant::Deleting : CtorDtorVariant::Complete);
                    } else {
                        slotSym = abi.mangleItaniumSymbol(*vm);
                    }
                    vtbl.relocations.push_back(HIRDataReloc {
                        vtblInfo.primaryAddrPoint + i * 8u,
                        std::move(slotSym),
                        0 });
                }
            }

            // Emit secondary vtables and this-adjusting thunks.
            auto findVBaseCompleteOff = [&](const std::string& vbName) -> int64_t {
                for (const BaseSubobjectInfo& vb : sd->virtualBases) {
                    if (vb.baseQualifiedName == vbName) {
                        return static_cast<int64_t>(vb.offsetBytes);
                    }
                }
                return 0;
            };
            auto emitThunkAndReloc = [&](uint64_t slotByteOff, const FunctionDecl* vm, uint64_t subobjOff, bool isDeletingSlot) {
                const std::string targetSym = vm->isDestructor
                    ? abi.mangleDtorSymbol(*vm, isDeletingSlot ? CtorDtorVariant::Deleting : CtorDtorVariant::Complete)
                    : abi.mangleItaniumSymbol(*vm);
                int64_t ownerOff = 0;
                if (vm->ownerStruct != sd->qualifiedName && !vm->ownerStruct.empty()) {
                    ownerOff = static_cast<int64_t>(findDirectBaseSubobjOffset(sd, vm->ownerStruct));
                    if (ownerOff == 0) {
                        for (const BaseSubobjectInfo& vb : sd->virtualBases) {
                            if (vb.baseQualifiedName == vm->ownerStruct) {
                                ownerOff = static_cast<int64_t>(vb.offsetBytes);
                                break;
                            }
                        }
                    }
                }
                const int64_t delta = ownerOff - static_cast<int64_t>(subobjOff);
                if (delta == 0 && !(isDeletingSlot && subobjOff != 0u)) {
                    vtbl.relocations.push_back(HIRDataReloc { slotByteOff, targetSym, 0 });
                    return;
                }
                if (isDeletingSlot && subobjOff != 0u) {
                    const std::string d1Sym = abi.mangleDtorSymbol(*vm, CtorDtorVariant::Complete);
                    const std::string thunkSym = abi.mangleNonVirtualThunkSymbol(-static_cast<int64_t>(subobjOff), targetSym);
                    if (emittedThunks.insert(thunkSym).second) {
                        HIRFunction thk;
                        thk.sourceName = thunkSym;
                        thk.symbolName = thunkSym;
                        thk.returnType = TypeKind::Void;
                        thk.returnRichType = Type::fromTypeKind(TypeKind::Void);
                        thk.hasBody = true;
                        thk.comdatGroup = thunkSym;
                        thk.isWeak = true;

                        Type u64T { };
                        u64T.base = BaseTypeKind::UInt64;
                        Type i64T { };
                        i64T.base = BaseTypeKind::Int64;
                        thk.paramTypes.push_back(TypeKind::Int64);
                        thk.paramRichTypes.push_back(u64T);
                        thk.localTypes.push_back(TypeKind::Int64);
                        thk.localRichTypes.push_back(u64T);
                        thk.localSizes.push_back(8u);

                        auto makeAdj = [&](int64_t adjVal) -> std::unique_ptr<HIRExpr> {
                            auto thisRef = std::make_unique<HIRLocalRef>();
                            thisRef->type = TypeKind::Int64;
                            thisRef->richType = u64T;
                            thisRef->localIndex = 0;
                            auto deltaC = std::make_unique<HIRIntConst>();
                            deltaC->type = TypeKind::Int64;
                            deltaC->richType = i64T;
                            deltaC->value = adjVal;
                            auto bin = std::make_unique<HIRBinaryExpr>();
                            bin->type = TypeKind::Int64;
                            bin->richType = u64T;
                            bin->op = BinaryOp::Add;
                            bin->lhs = std::move(thisRef);
                            bin->rhs = std::move(deltaC);
                            return bin;
                        };

                        auto d1Call = std::make_unique<HIRCallExpr>();
                        d1Call->type = TypeKind::Void;
                        d1Call->richType = Type::fromTypeKind(TypeKind::Void);
                        d1Call->calleeSymbol = d1Sym;
                        d1Call->args.push_back(makeAdj(delta));
                        auto es1 = std::make_unique<HIRExprStmt>();
                        es1->expr = std::move(d1Call);
                        thk.body.push_back(std::move(es1));

                        auto delCall = std::make_unique<HIRCallExpr>();
                        delCall->type = TypeKind::Void;
                        delCall->richType = Type::fromTypeKind(TypeKind::Void);
                        delCall->calleeSymbol = "_ZdlPv";
                        delCall->args.push_back(makeAdj(-static_cast<int64_t>(subobjOff)));
                        auto es2 = std::make_unique<HIRExprStmt>();
                        es2->expr = std::move(delCall);
                        thk.body.push_back(std::move(es2));
                        thk.body.push_back(std::make_unique<HIRReturnStmt>());
                        module.functions.push_back(std::move(thk));
                    }
                    vtbl.relocations.push_back(HIRDataReloc { slotByteOff, thunkSym, 0 });
                    return;
                }
                const std::string thunkSym = abi.mangleNonVirtualThunkSymbol(delta, targetSym);
                if (emittedThunks.insert(thunkSym).second) {
                    HIRFunction thk;
                    thk.sourceName = thunkSym;
                    thk.symbolName = thunkSym;
                    thk.returnType = vm->returnType;
                    thk.returnRichType = vm->returnRichType;
                    thk.hasBody = true;
                    thk.comdatGroup = thunkSym;
                    thk.isWeak = true;

                    Type u64T { };
                    u64T.base = BaseTypeKind::UInt64;
                    Type i64T { };
                    i64T.base = BaseTypeKind::Int64;
                    thk.paramTypes.push_back(TypeKind::Int64);
                    thk.paramRichTypes.push_back(u64T);
                    thk.localTypes.push_back(TypeKind::Int64);
                    thk.localRichTypes.push_back(u64T);
                    thk.localSizes.push_back(8u);

                    for (const ParamDecl& p : vm->params) {
                        thk.paramTypes.push_back(p.type);
                        thk.paramRichTypes.push_back(p.richType);
                        thk.localTypes.push_back(p.type);
                        thk.localRichTypes.push_back(p.richType);
                        thk.localSizes.push_back(p.richType.isPointer() || p.richType.isReference ? 8u : p.richType.scalarSizeBytes());
                    }

                    auto fwd = std::make_unique<HIRCallExpr>();
                    fwd->type = vm->returnType;
                    fwd->richType = vm->returnRichType;
                    fwd->calleeSymbol = targetSym;

                    auto thisRef = std::make_unique<HIRLocalRef>();
                    thisRef->type = TypeKind::Int64;
                    thisRef->richType = u64T;
                    thisRef->localIndex = 0;
                    auto deltaC = std::make_unique<HIRIntConst>();
                    deltaC->type = TypeKind::Int64;
                    deltaC->richType = i64T;
                    deltaC->value = delta;
                    auto adjThis = std::make_unique<HIRBinaryExpr>();
                    adjThis->type = TypeKind::Int64;
                    adjThis->richType = u64T;
                    adjThis->op = BinaryOp::Add;
                    adjThis->lhs = std::move(thisRef);
                    adjThis->rhs = std::move(deltaC);
                    fwd->args.push_back(std::move(adjThis));

                    for (size_t pi = 0; pi < vm->params.size(); ++pi) {
                        auto pr = std::make_unique<HIRLocalRef>();
                        pr->type = vm->params[pi].type;
                        pr->richType = vm->params[pi].richType;
                        pr->localIndex = static_cast<uint32_t>(pi + 1u);
                        fwd->args.push_back(std::move(pr));
                    }

                    if (vm->returnType == TypeKind::Void && !vm->returnRichType.isPointer() && !vm->returnRichType.isReference) {
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(fwd);
                        thk.body.push_back(std::move(es));
                        thk.body.push_back(std::make_unique<HIRReturnStmt>());
                    } else {
                        auto ret = std::make_unique<HIRReturnStmt>();
                        ret->value = std::move(fwd);
                        thk.body.push_back(std::move(ret));
                    }
                    module.functions.push_back(std::move(thk));
                }
                vtbl.relocations.push_back(HIRDataReloc { slotByteOff, thunkSym, 0 });
            };

            std::vector<bool> secEmitted(sd->secondaryVtables.size(), false);
            auto emitSecVtable = [&](const BaseSubobjectInfo& sub) {
                if (sub.vptrIndex <= 0) {
                    return;
                }
                const size_t secIdx = static_cast<size_t>(sub.vptrIndex - 1);
                if (secIdx >= sd->secondaryVtables.size() || secEmitted[secIdx]) {
                    return;
                }
                secEmitted[secIdx] = true;
                const uint64_t addrPt = vtblInfo.secAddrPoints[secIdx];
                const StructDecl* subSd = findStructDecl(tu, sub.baseQualifiedName);
                if (subSd != nullptr) {
                    for (size_t k = 0; k < subSd->virtualBases.size(); ++k) {
                        const int64_t vbOff = findVBaseCompleteOff(subSd->virtualBases[k].baseQualifiedName);
                        const uint64_t slotOff = addrPt - (24u + k * 8u);
                        writeInt64LE(vtbl.bytes, slotOff, vbOff - static_cast<int64_t>(sub.offsetBytes));
                    }
                }
                writeInt64LE(vtbl.bytes, addrPt - 16u, -static_cast<int64_t>(sub.offsetBytes));
                vtbl.relocations.push_back(HIRDataReloc { addrPt - 8u, rttiSym, 0 });
                for (size_t si = 0; si < sd->secondaryVtables[secIdx].size(); ++si) {
                    const FunctionDecl* vm = sd->secondaryVtables[secIdx][si];
                    if (vm != nullptr && !vm->isPureVirtual) {
                        const bool isDel = vm->isDestructor && si > 0 && sd->secondaryVtables[secIdx][si - 1u] == vm;
                        emitThunkAndReloc(addrPt + si * 8u, vm, sub.offsetBytes, isDel);
                    }
                }
            };
            for (const BaseSubobjectInfo& sub : sd->baseSubobjects) {
                emitSecVtable(sub);
            }
            for (const BaseSubobjectInfo& vb : sd->virtualBases) {
                emitSecVtable(vb);
            }
            module.globals.push_back(std::move(vtbl));

            // [Itanium C++ ABI §2.6.2] Emit _ZTT construction vtable table for classes with virtual bases.
            if (!sd->virtualBases.empty()) {
                const std::string zttSym = abi.mangleVttSymbol(sd->qualifiedName);
                if (!emittedRtti.contains(zttSym)) {
                    emittedRtti.insert(zttSym);
                    HIRGlobal ztt;
                    ztt.symbolName = zttSym;
                    ztt.section = SectionKind::Rodata;
                    ztt.alignBytes = 8u;
                    ztt.comdatGroup = zttSym;
                    ztt.isWeak = true;
                    ztt.relocations.push_back(HIRDataReloc { 0u, ztvSym, static_cast<int64_t>(vtblInfo.primaryAddrPoint) });
                    for (size_t si = 0; si < vtblInfo.secAddrPoints.size(); ++si) {
                        if (vtblInfo.secAddrPoints[si] > 0) {
                            ztt.relocations.push_back(HIRDataReloc {
                                ztt.relocations.size() * 8u,
                                ztvSym,
                                static_cast<int64_t>(vtblInfo.secAddrPoints[si]) });
                        }
                    }
                    ztt.sizeBytes = ztt.relocations.size() * 8u;
                    ztt.bytes.assign(ztt.sizeBytes, 0u);
                    module.globals.push_back(std::move(ztt));
                }
            }
        }
    }

    // 3. Lower struct methods, hidden friend functions, and free functions.
    for (const StructDecl* sd : tu.structs) {
        if (sd == nullptr) {
            continue;
        }
        bool isDependentNested = false;
        if (!sd->isTemplateInstantiation) {
            for (const TemplateDecl* td : tu.templates) {
                if (td != nullptr && td->templatedStruct != nullptr
                    && !td->templatedStruct->qualifiedName.empty()
                    && sd->qualifiedName.starts_with(td->templatedStruct->qualifiedName + "::")) {
                    isDependentNested = true;
                    break;
                }
            }
        }
        if (isDependentNested) {
            continue;
        }
        for (const FunctionDecl* method : sd->methods) {
            if (sd->isTemplateInstantiation && method != nullptr && !method->isAnalyzed) {
                continue;
            }
            lowerFunctionDecl(method, tu, module, globalSymbols, abi, emittedRtti);
        }
        for (const FunctionDecl* friendFn : sd->friendFunctions) {
            if (!friendFn->isDeclarationOnly && friendFn->body != nullptr) {
                lowerFunctionDecl(friendFn, tu, module, globalSymbols, abi, emittedRtti);
            }
        }
    }
    for (const FunctionDecl* fn : tu.functions) {
        lowerFunctionDecl(fn, tu, module, globalSymbols, abi, emittedRtti);
    }

    // 4. Synthesize .init_array dynamic global initializer and __cxa_atexit registrations.
    if (!dynamicGlobals.empty()) {
        HIRFunction initFn;
        initFn.sourceName = "__centurion_global_init";
        initFn.symbolName = "__centurion_global_init";
        initFn.returnType = TypeKind::Void;
        initFn.returnRichType = Type::fromTypeKind(TypeKind::Void);
        initFn.hasBody = true;

        LoweringState initState(tu, module, module.mangledSymbols, globalSymbols, initFn, abi, emittedRtti);
        for (const GlobalVarDecl* gv : dynamicGlobals) {
            const std::string& gSym = gv->qualifiedName;
            auto makeGlobalAddr = [&]() {
                auto g = std::make_unique<HIRGlobalAddrExpr>();
                g->type = TypeKind::Int64;
                g->richType.base = BaseTypeKind::UInt64;
                g->symbolName = gSym;
                g->isThreadLocal = gv->isThreadLocal;
                return g;
            };
            const StructDecl* gvSd = (gv->type.base == BaseTypeKind::Struct && gv->type.pointerDepth == 0)
                ? findStructDecl(tu, gv->type.structName)
                : nullptr;
            if (gv->resolvedCtorDecl != nullptr) {
                auto ccall = std::make_unique<HIRCallExpr>();
                ccall->type = TypeKind::Void;
                ccall->richType = Type::fromTypeKind(TypeKind::Void);
                ccall->calleeSymbol = abi.mangleCtorSymbol(*gv->resolvedCtorDecl, CtorDtorVariant::Complete);
                ccall->args.push_back(makeGlobalAddr());
                ccall->callArgABIs.push_back(SysVParamABI { });
                if (gv->initializer != nullptr) {
                    if (!gv->resolvedCtorDecl->params.empty()) {
                        const Type& pT = gv->resolvedCtorDecl->params[0].richType;
                        ccall->args.push_back(initState.lowerArgForParam(gv->initializer, pT));
                        ccall->callArgABIs.push_back(abi.classifySysVType(pT, &tu));
                    } else {
                        ccall->args.push_back(initState.lowerExpr(gv->initializer));
                        ccall->callArgABIs.push_back(SysVParamABI { });
                    }
                } else {
                    for (size_t ai = 0; ai < gv->initValues.size(); ++ai) {
                        if (ai < gv->resolvedCtorDecl->params.size()) {
                            const Type& pT = gv->resolvedCtorDecl->params[ai].richType;
                            ccall->args.push_back(initState.lowerArgForParam(gv->initValues[ai], pT));
                            ccall->callArgABIs.push_back(abi.classifySysVType(pT, &tu));
                        } else {
                            ccall->args.push_back(initState.lowerExpr(gv->initValues[ai]));
                            ccall->callArgABIs.push_back(SysVParamABI { });
                        }
                    }
                }
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(ccall);
                initFn.body.push_back(std::move(es));
            } else if (gv->initializer != nullptr) {
                if (gvSd != nullptr && !gv->type.isReference && !gv->type.isArray()) {
                    initState.emitCopyBytes(
                        makeGlobalAddr(),
                        initState.lowerStructAddr(gv->initializer),
                        gvSd->sizeBytes,
                        initFn.body);
                } else {
                    auto st = std::make_unique<HIRStoreMemExpr>();
                    st->type = gv->type.toTypeKind();
                    st->richType = gv->type;
                    st->address = makeGlobalAddr();
                    st->value = initState.wrapImplicitCast(initState.lowerExpr(gv->initializer), gv->type);
                    st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, gv->type.scalarSizeBytes())));
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(st);
                    initFn.body.push_back(std::move(es));
                }
            } else if (!gv->initValues.empty()) {
                // [ISO/IEC 14882:2024 §6.9.3.3] Emit dynamic aggregate initialization for non-constant global brace initializers.
                if (gvSd != nullptr && !gv->type.isReference && !gv->type.isArray()) {
                    Type ptrT { };
                    ptrT.base = BaseTypeKind::UInt64;
                    const uint32_t gDstSlot = initState.declareLocal(
                        "__ginit_dst_" + std::to_string(initFn.localTypes.size()),
                        ptrT);
                    auto saveDst = std::make_unique<HIRVarDeclStmt>();
                    saveDst->type = TypeKind::Int64;
                    saveDst->richType = ptrT;
                    saveDst->localIndex = gDstSlot;
                    saveDst->initializer = makeGlobalAddr();
                    initFn.body.push_back(std::move(saveDst));
                    auto makeGDstRef = [&]() -> std::unique_ptr<HIRLocalRef> {
                        auto ref = std::make_unique<HIRLocalRef>();
                        ref->type = TypeKind::Int64;
                        ref->richType = ptrT;
                        ref->localIndex = gDstSlot;
                        return ref;
                    };
                    std::unordered_set<size_t> initializedFields;
                    for (size_t i = 0; i < gv->initValues.size(); ++i) {
                        size_t fi = i;
                        if (i < gv->initDesignators.size() && !gv->initDesignators[i].empty()) {
                            bool matched = false;
                            for (size_t k = 0; k < gvSd->fields.size(); ++k) {
                                if (gvSd->fields[k].name == gv->initDesignators[i]) {
                                    fi = k;
                                    matched = true;
                                    break;
                                }
                            }
                            if (!matched) {
                                continue;
                            }
                        }
                        if (fi >= gvSd->fields.size()) {
                            break;
                        }
                        initializedFields.insert(fi);
                        const StructField& f = gvSd->fields[fi];
                        auto fieldAddr = initState.adjustPtrStatic(
                            makeGDstRef(), static_cast<int64_t>(f.offsetBytes), false);
                        if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer()
                            && !f.type.isReference && !f.type.isArray()) {
                            initState.emitCopyBytes(
                                std::move(fieldAddr),
                                initState.lowerStructAddr(gv->initValues[i]),
                                initState.sizeOfType(f.type),
                                initFn.body);
                        } else if (f.type.isArray()) {
                            if (const auto* subIl = dynamic_cast<const InitListExpr*>(gv->initValues[i])) {
                                Type elemT = f.type;
                                elemT.arrayLength = 0;
                                elemT.canonicalType = QualType { };
                                const uint64_t elemSz = std::max<uint64_t>(1u, initState.sizeOfType(elemT));
                                for (size_t ai = 0; ai < subIl->elements.size() && ai < f.type.arrayLength; ++ai) {
                                    auto elemAddr = initState.adjustPtrStatic(
                                        makeGDstRef(),
                                        static_cast<int64_t>(f.offsetBytes + ai * elemSz),
                                        false);
                                    if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                                        initState.emitCopyBytes(
                                            std::move(elemAddr),
                                            initState.lowerStructAddr(subIl->elements[ai]),
                                            elemSz,
                                            initFn.body);
                                    } else {
                                        auto st = std::make_unique<HIRStoreMemExpr>();
                                        st->type = elemT.toTypeKind();
                                        st->richType = elemT;
                                        st->address = std::move(elemAddr);
                                        st->value = initState.wrapImplicitCast(initState.lowerExpr(subIl->elements[ai]), elemT);
                                        st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemT.scalarSizeBytes())));
                                        auto es = std::make_unique<HIRExprStmt>();
                                        es->expr = std::move(st);
                                        initFn.body.push_back(std::move(es));
                                    }
                                }
                            }
                        } else {
                            auto st = std::make_unique<HIRStoreMemExpr>();
                            st->type = f.type.toTypeKind();
                            st->richType = f.type;
                            st->address = std::move(fieldAddr);
                            st->value = initState.wrapImplicitCast(initState.lowerExpr(gv->initValues[i]), f.type);
                            st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, f.type.scalarSizeBytes())));
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(st);
                            initFn.body.push_back(std::move(es));
                        }
                    }
                    initState.emitStructDefaultMemberInits(gvSd, gDstSlot, 0u, initializedFields, true, initFn.body, true);
                } else if (gv->type.isArray() && !gv->type.isReference) {
                    Type elemT = gv->type;
                    elemT.arrayLength = 0;
                    elemT.canonicalType = QualType { };
                    const uint64_t elemSz = std::max<uint64_t>(1u, initState.sizeOfType(elemT));
                    for (size_t i = 0; i < gv->initValues.size(); ++i) {
                        auto elemAddr = initState.adjustPtrStatic(
                            makeGlobalAddr(), static_cast<int64_t>(i * elemSz), false);
                        if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                            initState.emitCopyBytes(
                                std::move(elemAddr),
                                initState.lowerStructAddr(gv->initValues[i]),
                                elemSz,
                                initFn.body);
                        } else {
                            auto st = std::make_unique<HIRStoreMemExpr>();
                            st->type = elemT.toTypeKind();
                            st->richType = elemT;
                            st->address = std::move(elemAddr);
                            st->value = initState.wrapImplicitCast(initState.lowerExpr(gv->initValues[i]), elemT);
                            st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemT.scalarSizeBytes())));
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(st);
                            initFn.body.push_back(std::move(es));
                        }
                    }
                } else if (gv->initValues.size() == 1u) {
                    auto st = std::make_unique<HIRStoreMemExpr>();
                    st->type = gv->type.toTypeKind();
                    st->richType = gv->type;
                    st->address = makeGlobalAddr();
                    st->value = initState.wrapImplicitCast(initState.lowerExpr(gv->initValues[0]), gv->type);
                    st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, gv->type.scalarSizeBytes())));
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(st);
                    initFn.body.push_back(std::move(es));
                }
            }

            if (gvSd != nullptr && gvSd->hasDestructor && gvSd->destructor != nullptr) {
                auto atexitCall = std::make_unique<HIRCallExpr>();
                atexitCall->type = TypeKind::Int32;
                atexitCall->richType = Type::fromTypeKind(TypeKind::Int32);
                atexitCall->calleeSymbol = gv->isThreadLocal ? "__cxa_thread_atexit" : "__cxa_atexit";
                auto dtorAddr = std::make_unique<HIRGlobalAddrExpr>();
                dtorAddr->type = TypeKind::Int64;
                dtorAddr->richType.base = BaseTypeKind::UInt64;
                dtorAddr->symbolName = abi.mangleDtorSymbol(*gvSd->destructor, CtorDtorVariant::Complete);
                atexitCall->args.push_back(std::move(dtorAddr));
                atexitCall->callArgABIs.push_back(SysVParamABI { });
                atexitCall->args.push_back(makeGlobalAddr());
                atexitCall->callArgABIs.push_back(SysVParamABI { });
                auto nullDso = std::make_unique<HIRIntConst>();
                nullDso->type = TypeKind::Int64;
                nullDso->richType.base = BaseTypeKind::UInt64;
                nullDso->value = 0;
                atexitCall->args.push_back(std::move(nullDso));
                atexitCall->callArgABIs.push_back(SysVParamABI { });
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(atexitCall);
                initFn.body.push_back(std::move(es));
            }
        }
        initFn.body.push_back(std::make_unique<HIRReturnStmt>());
        module.functions.push_back(std::move(initFn));

        HIRGlobal initArr;
        initArr.symbolName = ".Linit_array_0";
        initArr.section = SectionKind::InitArray;
        initArr.sizeBytes = 8u;
        initArr.alignBytes = 8u;
        initArr.bytes.assign(8u, 0u);
        initArr.relocations.push_back(HIRDataReloc { 0u, "__centurion_global_init", 0 });
        module.globals.push_back(std::move(initArr));
    }

    // [ISO/IEC 14882:2024 §6.3] Omit unreferenced inline/comdat functions that are not ODR-used.
    {
        struct HIRRefCollector {
            std::unordered_set<std::string> refs;

            void visitExpr(const HIRExpr* e)
            {
                if (e == nullptr) {
                    return;
                }
                if (const auto* g = dynamic_cast<const HIRGlobalAddrExpr*>(e)) {
                    refs.insert(g->symbolName);
                    return;
                }
                if (const auto* c = dynamic_cast<const HIRCallExpr*>(e)) {
                    refs.insert(c->calleeSymbol);
                    for (const auto& a : c->args) {
                        visitExpr(a.get());
                    }
                    visitExpr(c->aggRetDest.get());
                    return;
                }
                if (const auto* ci = dynamic_cast<const HIRCallIndirectExpr*>(e)) {
                    visitExpr(ci->calleeAddr.get());
                    for (const auto& a : ci->args) {
                        visitExpr(a.get());
                    }
                    visitExpr(ci->aggRetDest.get());
                    return;
                }
                if (const auto* at = dynamic_cast<const HIRAtomicExpr*>(e)) {
                    visitExpr(at->ptr.get());
                    visitExpr(at->value.get());
                    visitExpr(at->expectedPtr.get());
                    return;
                }
                if (const auto* ld = dynamic_cast<const HIRLoadMemExpr*>(e)) {
                    visitExpr(ld->address.get());
                    return;
                }
                if (const auto* st = dynamic_cast<const HIRStoreMemExpr*>(e)) {
                    visitExpr(st->address.get());
                    visitExpr(st->value.get());
                    return;
                }
                if (const auto* ca = dynamic_cast<const HIRCastExpr*>(e)) {
                    visitExpr(ca->value.get());
                    return;
                }
                if (const auto* un = dynamic_cast<const HIRUnaryExpr*>(e)) {
                    visitExpr(un->operand.get());
                    return;
                }
                if (const auto* bn = dynamic_cast<const HIRBinaryExpr*>(e)) {
                    visitExpr(bn->lhs.get());
                    visitExpr(bn->rhs.get());
                    return;
                }
                if (const auto* lg = dynamic_cast<const HIRLogicalExpr*>(e)) {
                    visitExpr(lg->lhs.get());
                    visitExpr(lg->rhs.get());
                    return;
                }
                if (const auto* tr = dynamic_cast<const HIRTernaryExpr*>(e)) {
                    visitExpr(tr->condition.get());
                    visitExpr(tr->thenExpr.get());
                    visitExpr(tr->elseExpr.get());
                    return;
                }
                if (const auto* as = dynamic_cast<const HIRAssignExpr*>(e)) {
                    visitExpr(as->value.get());
                    return;
                }
                if (const auto* va = dynamic_cast<const HIRVaStartExpr*>(e)) {
                    visitExpr(va->vaListAddr.get());
                    return;
                }
                if (const auto* dc = dynamic_cast<const HIRDynCastExpr*>(e)) {
                    visitExpr(dc->srcPtr.get());
                    return;
                }
                if (const auto* th = dynamic_cast<const HIRThrowExpr*>(e)) {
                    visitExpr(th->value.get());
                    return;
                }
                if (const auto* sq = dynamic_cast<const HIRSeqExpr*>(e)) {
                    for (const auto& s : sq->stmts) {
                        visitStmt(s.get());
                    }
                    visitExpr(sq->result.get());
                    return;
                }
            }

            void visitStmt(const HIRStmt* s)
            {
                if (s == nullptr) {
                    return;
                }
                if (const auto* vd = dynamic_cast<const HIRVarDeclStmt*>(s)) {
                    visitExpr(vd->initializer.get());
                    for (const auto& iv : vd->initValues) {
                        visitExpr(iv.get());
                    }
                    return;
                }
                if (const auto* rt = dynamic_cast<const HIRReturnStmt*>(s)) {
                    visitExpr(rt->value.get());
                    return;
                }
                if (const auto* es = dynamic_cast<const HIRExprStmt*>(s)) {
                    visitExpr(es->expr.get());
                    return;
                }
                if (const auto* ifs = dynamic_cast<const HIRIfStmt*>(s)) {
                    visitExpr(ifs->condition.get());
                    for (const auto& cs : ifs->thenStmts) {
                        visitStmt(cs.get());
                    }
                    for (const auto& cs : ifs->elseStmts) {
                        visitStmt(cs.get());
                    }
                    return;
                }
                if (const auto* ws = dynamic_cast<const HIRWhileStmt*>(s)) {
                    visitExpr(ws->condition.get());
                    for (const auto& cs : ws->body) {
                        visitStmt(cs.get());
                    }
                    return;
                }
                if (const auto* fs = dynamic_cast<const HIRForStmt*>(s)) {
                    visitStmt(fs->init.get());
                    visitExpr(fs->condition.get());
                    visitExpr(fs->increment.get());
                    for (const auto& cs : fs->body) {
                        visitStmt(cs.get());
                    }
                    return;
                }
                if (const auto* dw = dynamic_cast<const HIRDoWhileStmt*>(s)) {
                    for (const auto& cs : dw->body) {
                        visitStmt(cs.get());
                    }
                    visitExpr(dw->condition.get());
                    return;
                }
                if (const auto* sw = dynamic_cast<const HIRSwitchStmt*>(s)) {
                    visitExpr(sw->condition.get());
                    for (const auto& sc : sw->cases) {
                        for (const auto& cs : sc.body) {
                            visitStmt(cs.get());
                        }
                    }
                    return;
                }
                if (const auto* lb = dynamic_cast<const HIRLabelStmt*>(s)) {
                    visitStmt(lb->stmt.get());
                    return;
                }
                if (const auto* am = dynamic_cast<const HIRAsmStmt*>(s)) {
                    for (const auto& oa : am->outputAddrs) {
                        visitExpr(oa.get());
                    }
                    for (const auto& ia : am->inputs) {
                        visitExpr(ia.get());
                    }
                    return;
                }
                if (const auto* ts = dynamic_cast<const HIRTryStmt*>(s)) {
                    for (const auto& cs : ts->tryBody) {
                        visitStmt(cs.get());
                    }
                    for (const auto& h : ts->handlers) {
                        for (const auto& cs : h.body) {
                            visitStmt(cs.get());
                        }
                    }
                    for (const auto& cs : ts->cleanupBody) {
                        visitStmt(cs.get());
                    }
                    return;
                }
                if (const auto* bl = dynamic_cast<const HIRBlockStmt*>(s)) {
                    for (const auto& cs : bl->stmts) {
                        visitStmt(cs.get());
                    }
                    return;
                }
            }
        };

        std::unordered_map<std::string, std::vector<size_t>> symToFnIdx;
        for (size_t i = 0; i < module.functions.size(); ++i) {
            if (module.functions[i].hasBody) {
                symToFnIdx[module.functions[i].symbolName].push_back(i);
            }
        }
        std::unordered_set<std::string> reachable;
        std::vector<std::string> worklist;
        bool hasStrongRoot = false;
        auto markRoot = [&](const std::string& sym) {
            if (!sym.empty() && reachable.insert(sym).second) {
                worklist.push_back(sym);
            }
        };
        for (const HIRFunction& fn : module.functions) {
            if (fn.hasBody && (!fn.isWeak || fn.isExplicitWeak)) {
                hasStrongRoot = true;
                markRoot(fn.symbolName);
            }
        }
        for (const HIRGlobal& gl : module.globals) {
            for (const HIRDataReloc& rel : gl.relocations) {
                if (!rel.symbolName.empty()) {
                    hasStrongRoot = true;
                    markRoot(rel.symbolName);
                }
            }
        }
        if (hasStrongRoot) {
            while (!worklist.empty()) {
                const std::string sym = std::move(worklist.back());
                worklist.pop_back();
                const auto it = symToFnIdx.find(sym);
                if (it == symToFnIdx.end()) {
                    continue;
                }
                HIRRefCollector collector;
                for (const size_t idx : it->second) {
                    for (const auto& st : module.functions[idx].body) {
                        collector.visitStmt(st.get());
                    }
                }
                for (const std::string& ref : collector.refs) {
                    markRoot(ref);
                }
            }
            std::vector<HIRFunction> kept;
            kept.reserve(module.functions.size());
            for (HIRFunction& fn : module.functions) {
                if (!fn.hasBody || !fn.isWeak || fn.isExplicitWeak || reachable.contains(fn.symbolName)) {
                    kept.push_back(std::move(fn));
                }
            }
            module.functions = std::move(kept);
        }
    }

    return module;
}

} // namespace compiler
