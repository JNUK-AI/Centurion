/**
 * @file HIR.cpp
 * @brief AST-to-HIR lowering with resolved lexical local slots, globals, and ABI symbols.
 */
#include "compiler/hir/HIR.hpp"

#include <bit>
#include <cstring>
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
        for (const BaseSubobjectInfo& sub : sd->baseSubobjects) {
            if (sub.vptrIndex <= 0) {
                continue;
            }
            const size_t secIdx = static_cast<size_t>(sub.vptrIndex - 1);
            if (secIdx >= sd->secondaryVtables.size() || info.secAddrPoints[secIdx] != 0u) {
                continue;
            }
            const StructDecl* subSd = findStructDecl(tu, sub.baseQualifiedName);
            const uint64_t secPrefix = (subSd != nullptr ? subSd->virtualBases.size() : 0u) * 8u;
            info.secAddrPoints[secIdx] = cursor + secPrefix + 16u;
            cursor = info.secAddrPoints[secIdx] + sd->secondaryVtables[secIdx].size() * 8u;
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
            } else if (baseInit->value != nullptr) {
                initArgs.push_back(baseInit->value);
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

    void ensureCoroPoolGlobals(HIRModule& module);

    /**
     * @brief Ensure sovereign .bss heap pool and __posixcc_new_alloc helper exist once per HIRModule.
     * @param module Target HIRModule.
     */
    void ensureNewAllocHelper(HIRModule& module)
    {
        for (const HIRGlobal& g : module.globals) {
            if (g.symbolName == "__posixcc_new_pool") {
                return;
            }
        }
        module.globals.push_back(HIRGlobal { "__posixcc_new_pool", SectionKind::Bss, 65536u, 16u, { }, { } });
        module.globals.push_back(HIRGlobal { "__posixcc_new_off", SectionKind::Bss, 8u, 8u, { }, { } });

        Type u64T { };
        u64T.base = BaseTypeKind::UInt64;
        Type voidPtrT { };
        voidPtrT.base = BaseTypeKind::Void;
        voidPtrT.pointerDepth = 1;

        HIRFunction fn;
        fn.sourceName = "__posixcc_new_alloc";
        fn.symbolName = "__posixcc_new_alloc";
        fn.returnType = TypeKind::Int64;
        fn.returnRichType = voidPtrT;
        fn.paramTypes = { TypeKind::Int64 };
        fn.paramRichTypes = { u64T };
        fn.localTypes = { TypeKind::Int64, TypeKind::Int64, TypeKind::Int64 };
        fn.localRichTypes = { u64T, u64T, u64T };
        fn.localSizes = { 8, 8, 8 };
        fn.hasBody = true;

        auto makeU64 = [](int64_t v) {
            auto c = std::make_unique<HIRIntConst>();
            c->type = TypeKind::Int64;
            c->richType.base = BaseTypeKind::UInt64;
            c->value = v;
            return c;
        };
        auto makeLocal = [&](uint32_t idx) {
            auto r = std::make_unique<HIRLocalRef>();
            r->type = TypeKind::Int64;
            r->richType = u64T;
            r->localIndex = idx;
            return r;
        };
        auto makeGAddr = [](const char* sym) {
            auto g = std::make_unique<HIRGlobalAddrExpr>();
            g->type = TypeKind::Int64;
            g->richType.base = BaseTypeKind::UInt64;
            g->symbolName = sym;
            return g;
        };

        // local 1 (aligned) = ((bytes + 15) / 16) * 16; if == 0 -> 16
        auto add15 = std::make_unique<HIRBinaryExpr>();
        add15->type = TypeKind::Int64;
        add15->richType = u64T;
        add15->op = BinaryOp::Add;
        add15->lhs = makeLocal(0);
        add15->rhs = makeU64(15);
        auto div16 = std::make_unique<HIRBinaryExpr>();
        div16->type = TypeKind::Int64;
        div16->richType = u64T;
        div16->op = BinaryOp::Div;
        div16->lhs = std::move(add15);
        div16->rhs = makeU64(16);
        auto mul16 = std::make_unique<HIRBinaryExpr>();
        mul16->type = TypeKind::Int64;
        mul16->richType = u64T;
        mul16->op = BinaryOp::Mul;
        mul16->lhs = std::move(div16);
        mul16->rhs = makeU64(16);
        auto alignedDecl = std::make_unique<HIRVarDeclStmt>();
        alignedDecl->localIndex = 1;
        alignedDecl->type = TypeKind::Int64;
        alignedDecl->richType = u64T;
        alignedDecl->initializer = std::move(mul16);
        fn.body.push_back(std::move(alignedDecl));

        auto eqZero = std::make_unique<HIRBinaryExpr>();
        eqZero->type = TypeKind::Bool;
        eqZero->richType = Type::fromTypeKind(TypeKind::Bool);
        eqZero->op = BinaryOp::Eq;
        eqZero->lhs = makeLocal(1);
        eqZero->rhs = makeU64(0);
        auto ifZero = std::make_unique<HIRIfStmt>();
        ifZero->condition = std::move(eqZero);
        auto set16 = std::make_unique<HIRAssignExpr>();
        set16->type = TypeKind::Int64;
        set16->richType = u64T;
        set16->localIndex = 1;
        set16->value = makeU64(16);
        auto set16Stmt = std::make_unique<HIRExprStmt>();
        set16Stmt->expr = std::move(set16);
        ifZero->thenStmts.push_back(std::move(set16Stmt));
        fn.body.push_back(std::move(ifZero));

        // local 2 (off) = __posixcc_new_off
        auto loadOff = std::make_unique<HIRLoadMemExpr>();
        loadOff->type = TypeKind::Int64;
        loadOff->richType = u64T;
        loadOff->address = makeGAddr("__posixcc_new_off");
        loadOff->sizeBytes = 8;
        loadOff->isSigned = false;
        auto offDecl = std::make_unique<HIRVarDeclStmt>();
        offDecl->localIndex = 2;
        offDecl->type = TypeKind::Int64;
        offDecl->richType = u64T;
        offDecl->initializer = std::move(loadOff);
        fn.body.push_back(std::move(offDecl));

        // __posixcc_new_off = off + aligned
        auto nextOff = std::make_unique<HIRBinaryExpr>();
        nextOff->type = TypeKind::Int64;
        nextOff->richType = u64T;
        nextOff->op = BinaryOp::Add;
        nextOff->lhs = makeLocal(2);
        nextOff->rhs = makeLocal(1);
        auto storeOff = std::make_unique<HIRStoreMemExpr>();
        storeOff->type = TypeKind::Int64;
        storeOff->richType = u64T;
        storeOff->address = makeGAddr("__posixcc_new_off");
        storeOff->value = std::move(nextOff);
        storeOff->sizeBytes = 8;
        auto storeOffStmt = std::make_unique<HIRExprStmt>();
        storeOffStmt->expr = std::move(storeOff);
        fn.body.push_back(std::move(storeOffStmt));

        // return __posixcc_new_pool + off
        auto ptrAdd = std::make_unique<HIRBinaryExpr>();
        ptrAdd->type = TypeKind::Int64;
        ptrAdd->richType = voidPtrT;
        ptrAdd->op = BinaryOp::Add;
        ptrAdd->lhs = makeGAddr("__posixcc_new_pool");
        ptrAdd->rhs = makeLocal(2);
        auto ret = std::make_unique<HIRReturnStmt>();
        ret->value = std::move(ptrAdd);
        fn.body.push_back(std::move(ret));

        module.functions.push_back(std::move(fn));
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
        core.pointerDepth = 0;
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
            module.globals.push_back(HIRGlobal {
                ztsSym,
                SectionKind::Rodata,
                ztsBytes.size(),
                1,
                std::move(ztsBytes),
                { } });
        }

        if (!emitted.contains(rttiSym)) {
            emitted.insert(rttiSym);
            std::string baseRttiSym;
            if (type.base == BaseTypeKind::Struct) {
                for (const StructDecl* sd : tu.structs) {
                    if ((sd->qualifiedName == type.structName || sd->name == type.structName) && !sd->baseStructName.empty()) {
                        Type baseT { };
                        baseT.base = BaseTypeKind::Struct;
                        baseT.structName = sd->baseStructName;
                        baseRttiSym = ensureTypeInfoGlobals(baseT, tu, module, emitted, abi);
                        break;
                    }
                }
            }
            const uint64_t rttiSize = 24u;
            HIRGlobal tiGlobal;
            tiGlobal.symbolName = rttiSym;
            tiGlobal.section = SectionKind::Rodata;
            tiGlobal.sizeBytes = rttiSize;
            tiGlobal.alignBytes = 8;
            tiGlobal.bytes.assign(rttiSize, 0u);
            tiGlobal.relocations.push_back(HIRDataReloc { 8u, ztsSym, 0 });
            if (!baseRttiSym.empty()) {
                tiGlobal.relocations.push_back(HIRDataReloc { 16u, baseRttiSym, 0 });
            }
            module.globals.push_back(std::move(tiGlobal));
        }
        return rttiSym;
    }

    /**
     * @brief Check if an AST struct declaration is marked polymorphic.
     * @param tu Enclosing TranslationUnit.
     * @param structName Struct name to search.
     * @return Pointer to matching StructDecl or nullptr.
     */
    const StructDecl* findStructDecl(const TranslationUnit& tu, const std::string& structName)
    {
        for (const StructDecl* sd : tu.structs) {
            if (sd->qualifiedName == structName || sd->name == structName) {
                return sd;
            }
        }
        return nullptr;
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
            uint64_t elemSz = 0;
            if (t.pointerDepth > 0 || t.isReference || t.base == BaseTypeKind::NullPtr) {
                elemSz = 8;
            } else if (t.base == BaseTypeKind::Struct) {
                elemSz = 8;
                for (const StructDecl* sd : tu_.structs) {
                    if (sd->qualifiedName == t.structName || sd->name == t.structName) {
                        elemSz = sd->sizeBytes;
                        break;
                    }
                }
            } else {
                elemSz = t.scalarSizeBytes();
            }
            return (t.arrayLength > 0) ? (elemSz * t.arrayLength) : elemSz;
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
                return wrapImplicitCast(lowerExpr(argExpr), paramType);
            }
            const bool returnsRefAddr = argExpr->richType.isReference
                && (dynamic_cast<const CallExpr*>(argExpr) != nullptr
                    || dynamic_cast<const BinaryExpr*>(argExpr) != nullptr
                    || dynamic_cast<const IncDecExpr*>(argExpr) != nullptr);
            if (returnsRefAddr) {
                return adjustStructPtrConversion(lowerExpr(argExpr), argExpr->richType, paramType, false);
            }
            if (argExpr->isLValue) {
                return adjustStructPtrConversion(lowerLValueAddr(argExpr), argExpr->richType, paramType, false);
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
                if (!findLocal(capName, outerIdx)) {
                    continue;
                }
                const Type& outerT = func_.localRichTypes[outerIdx];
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
            module_.globals.push_back(HIRGlobal { sym, SectionKind::Rodata, bytes.size(), 1, std::move(bytes), { } });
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
                uint32_t localIdx = 0;
                if (findLocal(ref->name, localIdx)) {
                    if (ref->richType.isReference) {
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
                        if (sd->qualifiedName == currentOwnerStruct_) {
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
                const auto git = globalSymbols_.find(ref->name);
                auto node = std::make_unique<HIRGlobalAddrExpr>();
                node->type = TypeKind::Int64;
                node->richType.base = BaseTypeKind::UInt64;
                node->symbolName = (git != globalSymbols_.end()) ? git->second : ref->name;
                return node;
            }
            if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr)) {
                const auto git = globalSymbols_.find(qref->resolvedQualifiedName);
                auto node = std::make_unique<HIRGlobalAddrExpr>();
                node->type = TypeKind::Int64;
                node->richType.base = BaseTypeKind::UInt64;
                node->symbolName = (git != globalSymbols_.end()) ? git->second : qref->resolvedQualifiedName;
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
                }
                if (mem->resolvedOffsetBytes == 0) {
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
                auto basePtr = sub->base->richType.isArray() ? lowerLValueAddr(sub->base) : lowerExpr(sub->base);
                auto idxExpr = lowerExpr(sub->index);
                Type elemT = sub->richType;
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
                if (cast->expr != nullptr && (cast->richType.isReference || cast->expr->richType.isReference)) {
                    return lowerLValueAddr(cast->expr);
                }
            }
            if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
                if (call->richType.isReference) {
                    return lowerExpr(call);
                }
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
                uint32_t localIdx = 0;
                if (findLocal(ref->name, localIdx)) {
                    if (ref->richType.isArray()) {
                        auto addr = std::make_unique<HIRAddrOfLocalExpr>();
                        addr->type = TypeKind::Int64;
                        addr->richType = ref->richType;
                        addr->localIndex = localIdx;
                        return addr;
                    }
                    if (ref->richType.isReference && ref->richType.base != BaseTypeKind::Struct) {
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
                if (ref->richType.isArray()) {
                    return lowerLValueAddr(ref);
                }
                if (ref->isLValue) {
                    if (ref->richType.isReference && ref->richType.base == BaseTypeKind::Struct) {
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
                if (qref->richType.isArray()) {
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
            if (const auto* al = dynamic_cast<const AlignofExpr*>(expr)) {
                auto node = std::make_unique<HIRIntConst>();
                node->type = TypeKind::Int64;
                node->richType = al->richType;
                node->value = static_cast<int64_t>(al->computedAlign);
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
                auto node = std::make_unique<HIRCastExpr>();
                node->type = cast->richType.toTypeKind();
                node->richType = cast->richType;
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
                    if (unary->richType.isReference && unary->richType.base != BaseTypeKind::Struct) {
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
                    return call;
                }
                if (unary->op == UnaryOp::Plus) {
                    return lowerExpr(unary->operand);
                }
                if (unary->op == UnaryOp::AddressOf) {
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
                    return call;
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
                    auto loadOld = std::make_unique<HIRLocalRef>();
                    loadOld->type = inc->inferredType;
                    loadOld->richType = inc->richType;
                    loadOld->localIndex = localIdx;

                    auto calc = std::make_unique<HIRBinaryExpr>();
                    calc->type = inc->inferredType;
                    calc->richType = inc->richType;
                    calc->op = inc->isIncrement ? BinaryOp::Add : BinaryOp::Sub;
                    calc->lhs = std::move(loadOld);
                    calc->rhs = makeStepConst();

                    auto assign = std::make_unique<HIRAssignExpr>();
                    assign->type = inc->inferredType;
                    assign->richType = inc->richType;
                    assign->localIndex = localIdx;
                    assign->value = std::move(calc);
                    return assign;
                }
                auto addr1 = lowerLValueAddr(inc->operand);
                auto addr2 = lowerLValueAddr(inc->operand);
                auto cur = std::make_unique<HIRLoadMemExpr>();
                cur->type = incValT.toTypeKind();
                cur->richType = incValT;
                cur->address = std::move(addr1);
                cur->sizeBytes = static_cast<uint8_t>(incValT.scalarSizeBytes());
                cur->isSigned = incValT.isSigned();

                auto calc = std::make_unique<HIRBinaryExpr>();
                calc->type = incValT.toTypeKind();
                calc->richType = incValT;
                calc->op = inc->isIncrement ? BinaryOp::Add : BinaryOp::Sub;
                calc->lhs = std::move(cur);
                calc->rhs = makeStepConst();

                auto store = std::make_unique<HIRStoreMemExpr>();
                store->type = incValT.toTypeKind();
                store->richType = incValT;
                store->address = std::move(addr2);
                store->value = std::move(calc);
                store->sizeBytes = static_cast<uint8_t>(incValT.scalarSizeBytes());
                return store;
            }
            if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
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
                    if (!sub->indices.empty()) {
                        for (const Expr* idx : sub->indices) {
                            call->args.push_back(lowerExpr(idx));
                        }
                    } else if (sub->index != nullptr) {
                        call->args.push_back(lowerExpr(sub->index));
                    }
                    if (sub->richType.isReference && sub->richType.base != BaseTypeKind::Struct) {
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
                    return call;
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
                node->thenExpr = wrapImplicitCast(lowerExpr(tern->thenExpr), tern->richType);
                node->elseExpr = wrapImplicitCast(lowerExpr(tern->elseExpr), tern->richType);
                return node;
            }
            if (const auto* binary = dynamic_cast<const BinaryExpr*>(expr)) {
                if (binary->resolvedDecl != nullptr) {
                    const FunctionDecl* opDecl = binary->resolvedDecl;
                    const Expr* effLhs = binary->isRewrittenReversed ? binary->rhs : binary->lhs;
                    const Expr* effRhs = binary->isRewrittenReversed ? binary->lhs : binary->rhs;
                    auto call = std::make_unique<HIRCallExpr>();
                    call->type = opDecl->returnRichType.toTypeKind();
                    call->richType = opDecl->returnRichType;
                    call->calleeSymbol = abi_.mangleItaniumSymbol(*opDecl);
                    auto lowerArg = [&](const Expr* argExpr, size_t pIdx) -> std::unique_ptr<HIRExpr> {
                        if (pIdx < opDecl->params.size()) {
                            return lowerArgForParam(argExpr, opDecl->params[pIdx].richType);
                        }
                        return lowerExpr(argExpr);
                    };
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
                        call->args.push_back(lowerArg(effRhs, 0));
                    } else {
                        call->args.push_back(lowerArg(effLhs, 0));
                        call->args.push_back(lowerArg(effRhs, 1));
                    }

                    std::unique_ptr<HIRExpr> resExpr = std::move(call);
                    if (binary->usesSynthesizedCompare) {
                        if (binary->synthesizedRelDecl != nullptr) {
                            const Type ordT = opDecl->returnRichType;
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
                    auto makeRhs = [&](std::unique_ptr<HIRExpr> curLhs) -> std::unique_ptr<HIRExpr> {
                        auto rhsVal = lowerExpr(binary->rhs);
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
                        if (lhsValT.isFloatingPoint() || binary->rhs->richType.isFloatingPoint()) {
                            opCommonT = (lhsValT.base == BaseTypeKind::Float64 || binary->rhs->richType.base == BaseTypeKind::Float64)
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
                        if (binary->op == BinaryOp::Assign) {
                            return emitStoreBitfield(
                                lowerLValueAddr(lhsMem),
                                lhsMem->bitStorageSizeBytes,
                                lhsMem->bitOffset,
                                lhsMem->bitWidth,
                                lhsMem->richType,
                                lowerExpr(binary->rhs));
                        }
                        auto curBf = lowerExpr(lhsMem);
                        return emitStoreBitfield(
                            lowerLValueAddr(lhsMem),
                            lhsMem->bitStorageSizeBytes,
                            lhsMem->bitOffset,
                            lhsMem->bitWidth,
                            lhsMem->richType,
                            makeRhs(std::move(curBf)));
                    }
                    Type lvalT = binary->lhs->richType;
                    lvalT.isReference = false;
                    auto cur = std::make_unique<HIRLoadMemExpr>();
                    cur->type = lvalT.toTypeKind();
                    cur->richType = lvalT;
                    cur->address = lowerLValueAddr(binary->lhs);
                    cur->sizeBytes = static_cast<uint8_t>(lvalT.scalarSizeBytes());
                    cur->isSigned = lvalT.isSigned();
                    cur->isVolatile = lvalT.isVolatile;

                    auto store = std::make_unique<HIRStoreMemExpr>();
                    store->type = lvalT.toTypeKind();
                    store->richType = lvalT;
                    store->address = lowerLValueAddr(binary->lhs);
                    store->value = makeRhs(std::move(cur));
                    store->sizeBytes = static_cast<uint8_t>(lvalT.scalarSizeBytes());
                    store->isVolatile = lvalT.isVolatile;
                    return store;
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
                    const Type fpCommon = (binary->lhs->richType.base == BaseTypeKind::Float64
                                              || binary->rhs->richType.base == BaseTypeKind::Float64)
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
                auto node = std::make_unique<HIRDynCastExpr>();
                node->type = TypeKind::Int64;
                node->richType = dc->targetType;
                node->srcPtr = lowerExpr(dc->expr);
                node->targetRttiSym = ensureTypeInfoGlobals(dc->targetType, tu_, module_, emittedRtti_, abi_);
                return node;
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
                const bool needCleanup = hasActiveDtors();
                if (!needCleanup) {
                    auto node = std::make_unique<HIRThrowExpr>();
                    node->type = TypeKind::Void;
                    node->richType = Type::fromTypeKind(TypeKind::Void);
                    if (!th->isRethrow && th->value != nullptr) {
                        node->value = lowerExpr(th->value);
                        node->thrownRttiSym = ensureTypeInfoGlobals(th->value->richType, tu_, module_, emittedRtti_, abi_);
                    }
                    return node;
                }
                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = TypeKind::Void;
                seq->richType = Type::fromTypeKind(TypeKind::Void);
                std::unique_ptr<HIRExpr> valRef;
                if (!th->isRethrow && th->value != nullptr) {
                    const uint32_t tmpSlot = declareLocal("__throw_tmp_" + std::to_string(func_.localTypes.size()), th->value->richType);
                    auto td = std::make_unique<HIRVarDeclStmt>();
                    td->localIndex = tmpSlot;
                    td->type = th->value->richType.toTypeKind();
                    td->richType = th->value->richType;
                    td->initializer = lowerExpr(th->value);
                    seq->stmts.push_back(std::move(td));
                    auto lr = std::make_unique<HIRLocalRef>();
                    lr->type = th->value->richType.toTypeKind();
                    lr->richType = th->value->richType;
                    lr->localIndex = tmpSlot;
                    valRef = std::move(lr);
                }
                emitDestroyScopesDownTo(0u, seq->stmts);
                auto node = std::make_unique<HIRThrowExpr>();
                node->type = TypeKind::Void;
                node->richType = Type::fromTypeKind(TypeKind::Void);
                if (!th->isRethrow && th->value != nullptr) {
                    node->value = std::move(valRef);
                    node->thrownRttiSym = ensureTypeInfoGlobals(th->value->richType, tu_, module_, emittedRtti_, abi_);
                }
                seq->result = std::move(node);
                return seq;
            }
            if (const auto* ne = dynamic_cast<const NewExpr*>(expr)) {
                ensureNewAllocHelper(module_);
                auto seq = std::make_unique<HIRSeqExpr>();
                seq->type = TypeKind::Int64;
                seq->richType = ne->richType;

                Type u64T { };
                u64T.base = BaseTypeKind::UInt64;
                const uint64_t elemSz = sizeOfType(ne->allocType);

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
                    bytesAdd->rhs = makeU64(16u);

                    auto allocCall = std::make_unique<HIRCallExpr>();
                    allocCall->type = TypeKind::Int64;
                    allocCall->richType = ne->richType;
                    allocCall->calleeSymbol = "__posixcc_new_alloc";
                    allocCall->args.push_back(std::move(bytesAdd));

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
                    userPtrExpr->rhs = makeU64(16u);

                    const uint32_t ptrSlot = declareLocal("__new_arr_" + std::to_string(func_.localTypes.size()), ne->richType);
                    auto ptrDecl = std::make_unique<HIRVarDeclStmt>();
                    ptrDecl->localIndex = ptrSlot;
                    ptrDecl->type = TypeKind::Int64;
                    ptrDecl->richType = ne->richType;
                    ptrDecl->initializer = std::move(userPtrExpr);
                    seq->stmts.push_back(std::move(ptrDecl));

                    if (ne->allocType.base == BaseTypeKind::Struct && !ne->allocType.isPointer()) {
                        const auto ctorIt = symbols_.find(ne->allocType.structName + "::__ctor#0");
                        const StructDecl* sd = findStructDecl(tu_, ne->allocType.structName);
                        if (ctorIt != symbols_.end() || (sd != nullptr && sd->isPolymorphic)) {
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

                    auto resRef = std::make_unique<HIRLocalRef>();
                    resRef->type = TypeKind::Int64;
                    resRef->richType = ne->richType;
                    resRef->localIndex = ptrSlot;
                    seq->result = std::move(resRef);
                    return seq;
                }

                auto allocCall = std::make_unique<HIRCallExpr>();
                allocCall->type = TypeKind::Int64;
                allocCall->richType = ne->richType;
                allocCall->calleeSymbol = "__posixcc_new_alloc";
                allocCall->args.push_back(makeU64(elemSz));

                const uint32_t ptrSlot = declareLocal("__new_ptr_" + std::to_string(func_.localTypes.size()), ne->richType);
                auto ptrDecl = std::make_unique<HIRVarDeclStmt>();
                ptrDecl->localIndex = ptrSlot;
                ptrDecl->type = TypeKind::Int64;
                ptrDecl->richType = ne->richType;
                ptrDecl->initializer = std::move(allocCall);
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
                        for (size_t i = 0; i < ne->args.size(); ++i) {
                            const Expr* arg = ne->args[i];
                            if (ne->resolvedCtorDecl != nullptr && i < ne->resolvedCtorDecl->params.size()) {
                                ctorCall->args.push_back(lowerArgForParam(arg, ne->resolvedCtorDecl->params[i].richType));
                            } else {
                                ctorCall->args.push_back(lowerExpr(arg));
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

                if (pointee.base == BaseTypeKind::Struct && !pointee.isPointer()) {
                    const StructDecl* sd = findStructDecl(tu_, pointee.structName);
                    if (sd != nullptr && sd->destructor != nullptr) {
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
                                if (sd->destructor->vtableSlot > 0) {
                                    auto off = std::make_unique<HIRIntConst>();
                                    off->type = TypeKind::Int64;
                                    off->richType.base = BaseTypeKind::UInt64;
                                    off->value = static_cast<int64_t>(sd->destructor->vtableSlot * 8);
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

                const StructDecl* sd = findStructDecl(tu_, lam->synthesizedStructName);
                const uint64_t sz = (sd != nullptr) ? sd->sizeBytes : 0;
                if (sz == 0) {
                    auto zero = std::make_unique<HIRIntConst>();
                    zero->type = TypeKind::Int64;
                    zero->richType = lam->richType;
                    zero->value = 0;
                    seq->result = std::move(zero);
                } else {
                    auto addr = std::make_unique<HIRAddrOfLocalExpr>();
                    addr->type = TypeKind::Int64;
                    addr->richType.base = BaseTypeKind::UInt64;
                    addr->localIndex = tmpSlot;
                    auto ld = std::make_unique<HIRLoadMemExpr>();
                    ld->type = TypeKind::Int64;
                    ld->richType = lam->richType;
                    ld->address = std::move(addr);
                    ld->sizeBytes = static_cast<uint8_t>(sz > 8 ? 8 : sz);
                    ld->isSigned = false;
                    seq->result = std::move(ld);
                }
                return seq;
            }
            if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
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
                if (targetName == "__posixcc_coro_call" && call->args.size() == 2) {
                    auto icall = std::make_unique<HIRCallIndirectExpr>();
                    icall->type = TypeKind::Void;
                    icall->richType = Type::fromTypeKind(TypeKind::Void);
                    icall->calleeAddr = lowerExpr(call->args[0]);
                    icall->args.push_back(lowerExpr(call->args[1]));
                    return icall;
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
                        if (targetMethod != nullptr && targetMethod->vtableSlot >= 0) {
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
                            icall->args.push_back(basePtr());
                            for (const Expr* arg : call->args) {
                                icall->args.push_back(lowerExpr(arg));
                            }
                            return icall;
                        }
                    }
                }

                const FunctionDecl* calleeDecl = (call->resolvedDecl != nullptr)
                    ? call->resolvedDecl
                    : findFunctionDecl(tu_, targetName);

                if ((calleeDecl != nullptr && calleeDecl->isConstructor) || targetName.starts_with("__ctor_default:")) {
                    const uint32_t tmpSlot = declareLocal(
                        "__tmp_ctor_" + std::to_string(func_.localTypes.size()),
                        call->richType);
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
                        for (size_t i = 0; i < call->args.size(); ++i) {
                            const Expr* arg = call->args[i];
                            if (i < calleeDecl->params.size()) {
                                ccall->args.push_back(lowerArgForParam(arg, calleeDecl->params[i].richType));
                            } else {
                                ccall->args.push_back(lowerExpr(arg));
                            }
                        }
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(ccall);
                        seq->stmts.push_back(std::move(es));
                    }

                    const StructDecl* sd = findStructDecl(tu_, call->richType.structName);
                    const uint64_t sz = (sd != nullptr && sd->sizeBytes > 0) ? sd->sizeBytes : 8u;
                    auto addr = std::make_unique<HIRAddrOfLocalExpr>();
                    addr->type = TypeKind::Int64;
                    addr->richType.base = BaseTypeKind::UInt64;
                    addr->localIndex = tmpSlot;
                    auto ld = std::make_unique<HIRLoadMemExpr>();
                    ld->type = TypeKind::Int64;
                    ld->richType = call->richType;
                    ld->address = std::move(addr);
                    ld->sizeBytes = static_cast<uint8_t>(sz > 8 ? 8 : sz);
                    ld->isSigned = false;
                    seq->result = std::move(ld);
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

                std::unique_ptr<HIRSeqExpr> lamSeq;
                if (const auto* mem = dynamic_cast<const MemberExpr*>(call->calleeExpr)) {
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
                } else if (const auto* refCallee = dynamic_cast<const DeclRefExpr*>(call->calleeExpr)) {
                    if (calleeDecl != nullptr && calleeDecl->isMemberMethod) {
                        node->args.push_back(lowerLValueAddr(refCallee));
                    }
                } else if (call->calleeExpr != nullptr && calleeDecl != nullptr && calleeDecl->isMemberMethod) {
                    if (call->calleeExpr->isLValue) {
                        node->args.push_back(lowerLValueAddr(call->calleeExpr));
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
                        node->args.push_back(lowerArgForParam(arg, calleeDecl->params[paramIdx].richType));
                    } else {
                        node->args.push_back(lowerExpr(arg));
                    }
                }
                if (lamSeq != nullptr) {
                    lamSeq->result = std::move(node);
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
                auto node = std::make_unique<HIRVarDeclStmt>();
                node->type = varDecl->type;
                node->richType = varDecl->richType;
                const uint32_t slotIdx = declareLocal(varDecl->name, varDecl->richType);
                node->localIndex = slotIdx;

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
                    if (varDecl->resolvedDecl != nullptr) {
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
                        if (!ctorDecl->params.empty()) {
                            ccall->args.push_back(lowerArgForParam(varDecl->initializer, ctorDecl->params[0].richType));
                        } else {
                            ccall->args.push_back(lowerExpr(varDecl->initializer));
                        }
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(ccall);
                        block->stmts.push_back(std::move(es));
                        trackDestructor();
                        return block;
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
                        if (sd != nullptr && sd->isPolymorphic) {
                            auto block = std::make_unique<HIRBlockStmt>();
                            block->stmts.push_back(std::move(node));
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
                            trackDestructor();
                            return block;
                        }
                    }
                    trackDestructor();
                    return node;
                }

                auto block = std::make_unique<HIRBlockStmt>();
                block->stmts.push_back(std::move(node));

                if (varDecl->richType.isArray()) {
                    Type elemT = varDecl->richType;
                    elemT.arrayLength = 0;
                    const uint64_t elemSz = sizeOfType(elemT);
                    for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                        auto baseAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        baseAddr->type = TypeKind::Int64;
                        baseAddr->richType.base = BaseTypeKind::UInt64;
                        baseAddr->localIndex = slotIdx;
                        std::unique_ptr<HIRExpr> dst = std::move(baseAddr);
                        if (i > 0) {
                            auto off = std::make_unique<HIRIntConst>();
                            off->type = TypeKind::Int64;
                            off->richType.base = BaseTypeKind::UInt64;
                            off->value = static_cast<int64_t>(i * elemSz);
                            auto add = std::make_unique<HIRBinaryExpr>();
                            add->type = TypeKind::Int64;
                            add->richType.base = BaseTypeKind::UInt64;
                            add->op = BinaryOp::Add;
                            add->lhs = std::move(dst);
                            add->rhs = std::move(off);
                            dst = std::move(add);
                        }
                        auto store = std::make_unique<HIRStoreMemExpr>();
                        store->type = elemT.toTypeKind();
                        store->richType = elemT;
                        store->address = std::move(dst);
                        store->value = lowerExpr(varDecl->initValues[i]);
                        store->sizeBytes = static_cast<uint8_t>(elemSz);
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
                    if (varDecl->resolvedDecl != nullptr) {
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
                        for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                            const Expr* arg = varDecl->initValues[i];
                            const bool needsRef = i < ctorDecl->params.size() && ctorDecl->params[i].richType.isReference;
                            if (!needsRef) {
                                call->args.push_back(lowerExpr(arg));
                            } else if (arg->isLValue) {
                                call->args.push_back(lowerLValueAddr(arg));
                            } else {
                                Type tmpT = arg->richType;
                                tmpT.isReference = false;
                                const uint32_t tmpSlot = declareLocal(
                                    "__reftmp_" + std::to_string(func_.localTypes.size()),
                                    tmpT);
                                auto tmpDecl = std::make_unique<HIRVarDeclStmt>();
                                tmpDecl->localIndex = tmpSlot;
                                tmpDecl->type = tmpT.toTypeKind();
                                tmpDecl->richType = tmpT;
                                tmpDecl->initializer = lowerExpr(arg);
                                block->stmts.push_back(std::move(tmpDecl));
                                auto addrTmp = std::make_unique<HIRAddrOfLocalExpr>();
                                addrTmp->type = TypeKind::Int64;
                                addrTmp->richType.base = BaseTypeKind::UInt64;
                                addrTmp->localIndex = tmpSlot;
                                call->args.push_back(std::move(addrTmp));
                            }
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
                        for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                            const Expr* arg = varDecl->initValues[i];
                            const bool needsRef = ctorDecl != nullptr
                                && i < ctorDecl->params.size()
                                && ctorDecl->params[i].richType.isReference;
                            if (!needsRef) {
                                call->args.push_back(lowerExpr(arg));
                            } else if (arg->isLValue) {
                                call->args.push_back(lowerLValueAddr(arg));
                            } else {
                                Type tmpT = arg->richType;
                                tmpT.isReference = false;
                                const uint32_t tmpSlot = declareLocal(
                                    "__reftmp_" + std::to_string(func_.localTypes.size()),
                                    tmpT);
                                auto tmpDecl = std::make_unique<HIRVarDeclStmt>();
                                tmpDecl->localIndex = tmpSlot;
                                tmpDecl->type = tmpT.toTypeKind();
                                tmpDecl->richType = tmpT;
                                tmpDecl->initializer = lowerExpr(arg);
                                block->stmts.push_back(std::move(tmpDecl));
                                auto addrTmp = std::make_unique<HIRAddrOfLocalExpr>();
                                addrTmp->type = TypeKind::Int64;
                                addrTmp->richType.base = BaseTypeKind::UInt64;
                                addrTmp->localIndex = tmpSlot;
                                call->args.push_back(std::move(addrTmp));
                            }
                        }
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(call);
                        block->stmts.push_back(std::move(es));
                        trackDestructor();
                        return block;
                    }

                    for (const StructDecl* sd : tu_.structs) {
                        if (sd->qualifiedName == varDecl->richType.structName || sd->name == varDecl->richType.structName) {
                            for (size_t i = 0; i < varDecl->initValues.size() && i < sd->fields.size(); ++i) {
                                auto baseAddr = std::make_unique<HIRAddrOfLocalExpr>();
                                baseAddr->type = TypeKind::Int64;
                                baseAddr->richType.base = BaseTypeKind::UInt64;
                                baseAddr->localIndex = slotIdx;
                                std::unique_ptr<HIRExpr> dst = std::move(baseAddr);
                                if (sd->fields[i].offsetBytes > 0) {
                                    auto off = std::make_unique<HIRIntConst>();
                                    off->type = TypeKind::Int64;
                                    off->richType.base = BaseTypeKind::UInt64;
                                    off->value = static_cast<int64_t>(sd->fields[i].offsetBytes);
                                    auto add = std::make_unique<HIRBinaryExpr>();
                                    add->type = TypeKind::Int64;
                                    add->richType.base = BaseTypeKind::UInt64;
                                    add->op = BinaryOp::Add;
                                    add->lhs = std::move(dst);
                                    add->rhs = std::move(off);
                                    dst = std::move(add);
                                }
                                if (sd->fields[i].isBitfield) {
                                    auto bfExpr = emitStoreBitfield(
                                        std::move(dst),
                                        std::max<uint64_t>(1u, sizeOfType(sd->fields[i].type)),
                                        sd->fields[i].bitOffset,
                                        sd->fields[i].bitfieldWidthBits,
                                        sd->fields[i].type,
                                        lowerExpr(varDecl->initValues[i]));
                                    auto es = std::make_unique<HIRExprStmt>();
                                    es->expr = std::move(bfExpr);
                                    block->stmts.push_back(std::move(es));
                                    continue;
                                }
                                auto store = std::make_unique<HIRStoreMemExpr>();
                                store->type = sd->fields[i].type.toTypeKind();
                                store->richType = sd->fields[i].type;
                                store->address = std::move(dst);
                                store->value = lowerExpr(varDecl->initValues[i]);
                                store->sizeBytes = static_cast<uint8_t>(sd->fields[i].type.scalarSizeBytes());
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(store);
                                block->stmts.push_back(std::move(es));
                            }
                            break;
                        }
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
                if (!needScopeCleanup) {
                    auto node = std::make_unique<HIRReturnStmt>();
                    if (ret->value != nullptr) {
                        node->value = (func_.returnRichType.isReference
                                          && dynamic_cast<const CallExpr*>(ret->value) == nullptr)
                            ? adjustStructPtrConversion(
                                  lowerLValueAddr(ret->value),
                                  ret->value->richType,
                                  func_.returnRichType,
                                  false)
                            : wrapImplicitCast(lowerExpr(ret->value), func_.returnRichType);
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
                    td->initializer = (func_.returnRichType.isReference
                                          && dynamic_cast<const CallExpr*>(ret->value) == nullptr)
                        ? adjustStructPtrConversion(
                              lowerLValueAddr(ret->value),
                              ret->value->richType,
                              func_.returnRichType,
                              false)
                        : wrapImplicitCast(lowerExpr(ret->value), func_.returnRichType);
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
                std::unique_ptr<HIRStmt> current = nullptr;
                std::vector<std::unique_ptr<HIRStmt>> innerBody;
                lowerBranchInto(ts->tryBody, innerBody);
                for (size_t idx = 0; idx < ts->catches.size(); ++idx) {
                    const CatchClause& cc = ts->catches[idx];
                    auto tryNode = std::make_unique<HIRTryStmt>();
                    if (idx == 0) {
                        tryNode->tryBody = std::move(innerBody);
                    } else {
                        tryNode->tryBody.push_back(std::move(current));
                    }
                    tryNode->catchIsAll = cc.isCatchAll;
                    if (!cc.isCatchAll) {
                        tryNode->catchRttiSym = ensureTypeInfoGlobals(cc.catchType, tu_, module_, emittedRtti_, abi_);
                    }
                    scopes_.emplace_back();
                    dtorScopes_.emplace_back();
                    if (!cc.isCatchAll && !cc.varName.empty()) {
                        Type bindT = cc.catchType;
                        bindT.isReference = false;
                        tryNode->catchLocalIndex = declareLocal(cc.varName, bindT);
                        tryNode->hasCatchLocal = true;
                    }
                    lowerBranchInto(cc.body, tryNode->catchBody);
                    popAndDestroyScope(tryNode->catchBody);
                    scopes_.pop_back();
                    current = std::move(tryNode);
                }
                return current;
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
                node->condition = lowerExpr(sw->condition);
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
                auto block = std::make_unique<HIRBlockStmt>();
                Type initT = sb->initializer->richType;
                initT.isReference = false;
                initT.isRvalueRef = false;
                const StructDecl* sd = (initT.base == BaseTypeKind::Struct && !initT.isPointer())
                    ? findStructDecl(tu_, initT.structName)
                    : nullptr;

                uint32_t aggSlot = 0;
                if (!sb->initializer->isLValue) {
                    aggSlot = declareLocal("__sb_agg_" + std::to_string(func_.localTypes.size()), initT);
                    auto aggDecl = std::make_unique<HIRVarDeclStmt>();
                    aggDecl->localIndex = aggSlot;
                    aggDecl->type = initT.toTypeKind();
                    aggDecl->richType = initT;
                    aggDecl->initializer = lowerExpr(sb->initializer);
                    block->stmts.push_back(std::move(aggDecl));
                }

                for (size_t i = 0; i < sb->names.size(); ++i) {
                    Type elemT = initT;
                    uint64_t offBytes = 0;
                    if (sd != nullptr && i < sd->fields.size()) {
                        elemT = sd->fields[i].type;
                        offBytes = sd->fields[i].offsetBytes;
                    } else if (initT.isArray()) {
                        elemT.arrayLength = 0;
                        offBytes = i * sizeOfType(elemT);
                    }
                    std::unique_ptr<HIRExpr> baseAddr = sb->initializer->isLValue
                        ? lowerLValueAddr(sb->initializer)
                        : [&]() {
                              auto a = std::make_unique<HIRAddrOfLocalExpr>();
                              a->type = TypeKind::Int64;
                              a->richType.base = BaseTypeKind::UInt64;
                              a->localIndex = aggSlot;
                              return a;
                          }();
                    if (offBytes > 0) {
                        auto c = std::make_unique<HIRIntConst>();
                        c->type = TypeKind::Int64;
                        c->richType.base = BaseTypeKind::UInt64;
                        c->value = static_cast<int64_t>(offBytes);
                        auto add = std::make_unique<HIRBinaryExpr>();
                        add->type = TypeKind::Int64;
                        add->richType.base = BaseTypeKind::UInt64;
                        add->op = BinaryOp::Add;
                        add->lhs = std::move(baseAddr);
                        add->rhs = std::move(c);
                        baseAddr = std::move(add);
                    }
                    auto load = std::make_unique<HIRLoadMemExpr>();
                    load->type = elemT.toTypeKind();
                    load->richType = elemT;
                    load->address = std::move(baseAddr);
                    load->sizeBytes = static_cast<uint8_t>(elemT.scalarSizeBytes());
                    load->isSigned = elemT.isSigned();

                    const uint32_t bSlot = declareLocal(sb->names[i], elemT);
                    auto vDecl = std::make_unique<HIRVarDeclStmt>();
                    vDecl->localIndex = bSlot;
                    vDecl->type = elemT.toTypeKind();
                    vDecl->richType = elemT;
                    vDecl->initializer = std::move(load);
                    block->stmts.push_back(std::move(vDecl));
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

                Type ptrT = rf->elemType;
                ptrT.isReference = false;
                ptrT.isConst = false;
                ++ptrT.pointerDepth;
                const uint64_t elemSz = sizeOfType(rf->elemType);
                const uint32_t beginSlot = declareLocal("__rf_cur_" + std::to_string(func_.localTypes.size()), ptrT);
                const uint32_t endSlot = declareLocal("__rf_end_" + std::to_string(func_.localTypes.size()), ptrT);

                std::unique_ptr<HIRExpr> beginExpr;
                std::unique_ptr<HIRExpr> endExpr;

                if (rf->rangeExpr->richType.isArray()) {
                    auto b1 = lowerLValueAddr(rf->rangeExpr);
                    auto b2 = lowerLValueAddr(rf->rangeExpr);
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
                } else {
                    std::unique_ptr<HIRExpr> rangeAddr1;
                    std::unique_ptr<HIRExpr> rangeAddr2;
                    if (rf->rangeExpr->isLValue) {
                        rangeAddr1 = lowerLValueAddr(rf->rangeExpr);
                        rangeAddr2 = lowerLValueAddr(rf->rangeExpr);
                    } else {
                        Type rValT = rf->rangeExpr->richType;
                        rValT.isReference = false;
                        const uint32_t tmpRangeSlot = declareLocal("__rf_obj_" + std::to_string(func_.localTypes.size()), rValT);
                        auto tmpDecl = std::make_unique<HIRVarDeclStmt>();
                        tmpDecl->localIndex = tmpRangeSlot;
                        tmpDecl->type = rValT.toTypeKind();
                        tmpDecl->richType = rValT;
                        tmpDecl->initializer = lowerExpr(rf->rangeExpr);
                        outer->stmts.push_back(std::move(tmpDecl));
                        auto a1 = std::make_unique<HIRAddrOfLocalExpr>();
                        a1->type = TypeKind::Int64;
                        a1->richType.base = BaseTypeKind::UInt64;
                        a1->localIndex = tmpRangeSlot;
                        auto a2 = std::make_unique<HIRAddrOfLocalExpr>();
                        a2->type = TypeKind::Int64;
                        a2->richType.base = BaseTypeKind::UInt64;
                        a2->localIndex = tmpRangeSlot;
                        rangeAddr1 = std::move(a1);
                        rangeAddr2 = std::move(a2);
                    }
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
                for (const AsmOperand& op : asms->outputs) {
                    node->outputConstraints.push_back(op.constraint);
                    node->outputAddrs.push_back(lowerLValueAddr(op.expr));
                }
                for (const AsmOperand& op : asms->inputs) {
                    node->inputConstraints.push_back(op.constraint);
                    node->inputs.push_back(lowerExpr(op.expr));
                }
                node->clobbers = asms->clobbers;
                return node;
            }
            if (const auto* block = dynamic_cast<const CompoundStmt*>(stmt)) {
                auto node = std::make_unique<HIRBlockStmt>();
                scopes_.emplace_back();
                dtorScopes_.emplace_back();
                for (const Stmt* child : block->statements) {
                    node->stmts.push_back(lowerStmt(child));
                }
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
        };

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
         * @brief Lower a branch statement into a target statement list.
         * @param branch Input branch AST statement.
         * @param outStmts Output HIR statement vector.
         */
        void lowerBranchInto(const Stmt* branch, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
        {
            if (const auto* block = dynamic_cast<const CompoundStmt*>(branch)) {
                scopes_.emplace_back();
                dtorScopes_.emplace_back();
                for (const Stmt* child : block->statements) {
                    outStmts.push_back(lowerStmt(child));
                }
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
        std::vector<std::vector<ScopeDtorEntry>> dtorScopes_; ///< Active RAII destructor scopes.
        std::vector<size_t> loopScopeBase_; ///< Dtor scope stack depths at loop/switch entries.
        const StructDecl* currentDtorStruct_ { nullptr }; ///< Owning struct when lowering a destructor.
        std::string currentOwnerStruct_; ///< Active owning struct for member methods.
        bool isConstevalFunc_ { false }; ///< True when lowering a consteval function body.
        bool inCoroResume_ { false }; ///< True when lowering a coroutine resume state machine.
        uint32_t coroFrameLocalIdx_ { 0 }; ///< Local slot index storing coroutine frame address.
        std::unordered_map<std::string, uint64_t> coroFrameOffsets_; ///< Frame byte offsets per variable.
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
     * @brief Ensure shared .bss coroutine frame pool globals exist once per HIRModule.
     * @param module Target HIRModule.
     */
    void ensureCoroPoolGlobals(HIRModule& module)
    {
        bool hasPool = false;
        bool hasOff = false;
        for (const HIRGlobal& g : module.globals) {
            if (g.symbolName == "__posixcc_coro_pool") {
                hasPool = true;
            } else if (g.symbolName == "__posixcc_coro_off") {
                hasOff = true;
            }
        }
        if (!hasPool) {
            module.globals.push_back(HIRGlobal {
                "__posixcc_coro_pool", SectionKind::Bss, 65536u, 16u, { }, { } });
        }
        if (!hasOff) {
            module.globals.push_back(HIRGlobal {
                "__posixcc_coro_off", SectionKind::Bss, 8u, 8u, { }, { } });
        }
    }

    /**
     * @brief Lower a coroutine FunctionDecl into destroy, resume, and entry HIR functions.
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
        ensureCoroPoolGlobals(module);
        const std::string entrySym = abi.mangleItaniumSymbol(*fn);
        const std::string resumeSym = entrySym + ".__coro_resume";
        const std::string destroySym = entrySym + ".__coro_destroy";

        // Compute coroutine frame layout: [0]=resume_fn, [8]=destroy_fn, [16]=promise, [16+p]=state, params+locals.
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
            cursor += 8u;
        }

        // Collect all local variables declared in the coroutine body.
        HIRFunction dummyFn;
        LoweringState sizeHelper(tu, module, module.mangledSymbols, globalSymbols, dummyFn, abi, emittedRtti);
        std::vector<std::pair<std::string, uint64_t>> bodyLocals;
        collectCoroLocals(fn->body, sizeHelper, bodyLocals);
        for (const auto& [name, sz] : bodyLocals) {
            if (!frameOffsets.contains(name)) {
                frameOffsets[name] = cursor;
                cursor += sz;
            }
        }
        const uint64_t frameSize = ((cursor + 15u) / 16u) * 16u;

        // 1. Emit destroy helper: store 0 into [frame + 0].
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
            destroyFn.body.push_back(makeFrameStore(0u, 0u, makeI64Const(0), 8u));
            destroyFn.body.push_back(std::make_unique<HIRReturnStmt>());
            module.functions.push_back(std::move(destroyFn));
        }

        // 2. Emit resume state machine helper: fn.__coro_resume(void* __coro_frame).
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
                const std::string qName = fn->promiseStructName + "::" + methodName;
                const auto symIt = module.mangledSymbols.find(qName);
                if (symIt == module.mangledSymbols.end()) {
                    return;
                }
                auto call = std::make_unique<HIRCallExpr>();
                call->type = TypeKind::Void;
                call->richType = Type::fromTypeKind(TypeKind::Void);
                call->calleeSymbol = symIt->second;
                call->args.push_back(makeFramePtrAt(frameSlot, promiseOff));
                if (argExpr != nullptr) {
                    call->args.push_back(rs.lowerExpr(argExpr));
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
                    if (vd->initializer != nullptr) {
                        const uint8_t sz = static_cast<uint8_t>(vd->richType.scalarSizeBytes());
                        states[static_cast<size_t>(curId)].stmts.push_back(
                            makeFrameStore(frameSlot, slotOff, rs.lowerExpr(vd->initializer), sz));
                    }
                    return;
                }
                if (const auto* es = dynamic_cast<const ExprStmt*>(s)) {
                    if (const auto* cy = dynamic_cast<const CoYieldExpr*>(es->expr)) {
                        emitPromiseCall("yield_value", cy->value, states[static_cast<size_t>(curId)].stmts);
                        const int64_t nextId = newState();
                        states[static_cast<size_t>(curId)].stmts.push_back(
                            makeFrameStore(frameSlot, stateOff, makeI64Const(nextId), 8u));
                        states[static_cast<size_t>(curId)].stmts.push_back(std::make_unique<HIRReturnStmt>());
                        curId = nextId;
                        return;
                    }
                    if (const auto* ca = dynamic_cast<const CoAwaitExpr*>(es->expr)) {
                        auto exStmt = std::make_unique<HIRExprStmt>();
                        exStmt->expr = rs.lowerExpr(ca->operand);
                        states[static_cast<size_t>(curId)].stmts.push_back(std::move(exStmt));
                        if (ca->operand != nullptr && ca->operand->richType.structName == "std::suspend_never") {
                            return;
                        }
                        const int64_t nextId = newState();
                        states[static_cast<size_t>(curId)].stmts.push_back(
                            makeFrameStore(frameSlot, stateOff, makeI64Const(nextId), 8u));
                        states[static_cast<size_t>(curId)].stmts.push_back(std::make_unique<HIRReturnStmt>());
                        curId = nextId;
                        return;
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
                    states[static_cast<size_t>(curId)].stmts.push_back(makeFrameStore(frameSlot, 0u, makeI64Const(0), 8u));
                    states[static_cast<size_t>(curId)].stmts.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(-1), 8u));
                    states[static_cast<size_t>(curId)].stmts.push_back(std::make_unique<HIRReturnStmt>());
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
                }
            };

            int64_t activeState = newState();
            bool bodyTerm = false;
            buildSeq(buildSeq, fn->body, activeState, -1, -1, bodyTerm);
            if (!bodyTerm) {
                emitPromiseCall("return_void", nullptr, states[static_cast<size_t>(activeState)].stmts);
                states[static_cast<size_t>(activeState)].stmts.push_back(
                    makeFrameStore(frameSlot, 0u, makeI64Const(0), 8u));
                states[static_cast<size_t>(activeState)].stmts.push_back(
                    makeFrameStore(frameSlot, stateOff, makeI64Const(-1), 8u));
                states[static_cast<size_t>(activeState)].stmts.push_back(std::make_unique<HIRReturnStmt>());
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
            loop->body.push_back(std::move(dispatchChain));
            resumeFn.body.push_back(std::move(loop));
            module.functions.push_back(std::move(resumeFn));
        }

        // 3. Emit coroutine entry ramp function allocating and initializing the frame.
        {
            HIRFunction hirFn;
            hirFn.sourceName = fn->name;
            hirFn.symbolName = entrySym;
            hirFn.returnType = fn->returnType;
            hirFn.returnRichType = fn->returnRichType;
            hirFn.hasBody = true;

            LoweringState es(tu, module, module.mangledSymbols, globalSymbols, hirFn, abi, emittedRtti);
            es.setOwnerStruct(fn->ownerStruct);
            for (const ParamDecl& param : fn->params) {
                const Type effType = (param.richType == Type::fromTypeKind(TypeKind::Int32) && param.type != TypeKind::Int32)
                    ? Type::fromTypeKind(param.type)
                    : param.richType;
                hirFn.paramTypes.push_back(param.type);
                hirFn.paramRichTypes.push_back(effType);
                es.declareLocal(param.name, effType);
            }

            Type voidPtr { };
            voidPtr.base = BaseTypeKind::Void;
            voidPtr.pointerDepth = 1;
            Type u64Type { };
            u64Type.base = BaseTypeKind::UInt64;
            const uint32_t offSlot = es.declareLocal("__coro_alloc_off", u64Type);
            const uint32_t frameSlot = es.declareLocal("__coro_entry_frame", voidPtr);
            const uint32_t retSlot = es.declareLocal("__coro_ret_obj", fn->returnRichType);

            // Bump allocate from __posixcc_coro_pool using __posixcc_coro_off.
            auto offGAddr = std::make_unique<HIRGlobalAddrExpr>();
            offGAddr->type = TypeKind::Int64;
            offGAddr->richType.base = BaseTypeKind::UInt64;
            offGAddr->symbolName = "__posixcc_coro_off";
            auto loadOff = std::make_unique<HIRLoadMemExpr>();
            loadOff->type = TypeKind::Int64;
            loadOff->richType.base = BaseTypeKind::UInt64;
            loadOff->address = std::move(offGAddr);
            loadOff->sizeBytes = 8u;
            loadOff->isSigned = false;
            auto assignOff = std::make_unique<HIRAssignExpr>();
            assignOff->type = TypeKind::Int64;
            assignOff->richType.base = BaseTypeKind::UInt64;
            assignOff->localIndex = offSlot;
            assignOff->value = std::move(loadOff);
            auto assignOffStmt = std::make_unique<HIRExprStmt>();
            assignOffStmt->expr = std::move(assignOff);
            hirFn.body.push_back(std::move(assignOffStmt));

            auto offGAddr2 = std::make_unique<HIRGlobalAddrExpr>();
            offGAddr2->type = TypeKind::Int64;
            offGAddr2->richType.base = BaseTypeKind::UInt64;
            offGAddr2->symbolName = "__posixcc_coro_off";
            auto curOffRef = std::make_unique<HIRLocalRef>();
            curOffRef->type = TypeKind::Int64;
            curOffRef->richType.base = BaseTypeKind::UInt64;
            curOffRef->localIndex = offSlot;
            auto nextOffExpr = std::make_unique<HIRBinaryExpr>();
            nextOffExpr->type = TypeKind::Int64;
            nextOffExpr->richType.base = BaseTypeKind::UInt64;
            nextOffExpr->op = BinaryOp::Add;
            nextOffExpr->lhs = std::move(curOffRef);
            nextOffExpr->rhs = makeI64Const(static_cast<int64_t>(frameSize));
            auto storeNextOff = std::make_unique<HIRStoreMemExpr>();
            storeNextOff->type = TypeKind::Int64;
            storeNextOff->richType.base = BaseTypeKind::UInt64;
            storeNextOff->address = std::move(offGAddr2);
            storeNextOff->value = std::move(nextOffExpr);
            storeNextOff->sizeBytes = 8u;
            auto storeOffStmt = std::make_unique<HIRExprStmt>();
            storeOffStmt->expr = std::move(storeNextOff);
            hirFn.body.push_back(std::move(storeOffStmt));

            auto poolAddr = std::make_unique<HIRGlobalAddrExpr>();
            poolAddr->type = TypeKind::Int64;
            poolAddr->richType.base = BaseTypeKind::UInt64;
            poolAddr->symbolName = "__posixcc_coro_pool";
            auto curOffRef2 = std::make_unique<HIRLocalRef>();
            curOffRef2->type = TypeKind::Int64;
            curOffRef2->richType.base = BaseTypeKind::UInt64;
            curOffRef2->localIndex = offSlot;
            auto framePtrExpr = std::make_unique<HIRBinaryExpr>();
            framePtrExpr->type = TypeKind::Int64;
            framePtrExpr->richType = voidPtr;
            framePtrExpr->op = BinaryOp::Add;
            framePtrExpr->lhs = std::move(poolAddr);
            framePtrExpr->rhs = std::move(curOffRef2);
            auto assignFrame = std::make_unique<HIRAssignExpr>();
            assignFrame->type = TypeKind::Int64;
            assignFrame->richType = voidPtr;
            assignFrame->localIndex = frameSlot;
            assignFrame->value = std::move(framePtrExpr);
            auto assignFrameStmt = std::make_unique<HIRExprStmt>();
            assignFrameStmt->expr = std::move(assignFrame);
            hirFn.body.push_back(std::move(assignFrameStmt));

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
                auto esStmt = std::make_unique<HIRExprStmt>();
                esStmt->expr = std::move(call);
                hirFn.body.push_back(std::move(esStmt));
            }

            // Initialize state = 0 and copy parameters into frame slots.
            hirFn.body.push_back(makeFrameStore(frameSlot, stateOff, makeI64Const(0), 8u));
            for (size_t i = 0; i < fn->params.size(); ++i) {
                auto paramRef = std::make_unique<HIRLocalRef>();
                paramRef->type = hirFn.paramTypes[i];
                paramRef->richType = hirFn.paramRichTypes[i];
                paramRef->localIndex = static_cast<uint32_t>(i);
                const uint8_t sz = static_cast<uint8_t>(hirFn.paramRichTypes[i].scalarSizeBytes());
                hirFn.body.push_back(makeFrameStore(frameSlot, paramOffsets[i], std::move(paramRef), sz));
            }

            // Call promise.get_return_object().
            if (const auto groIt = module.mangledSymbols.find(fn->promiseStructName + "::get_return_object");
                groIt != module.mangledSymbols.end()) {
                auto call = std::make_unique<HIRCallExpr>();
                call->type = fn->returnType;
                call->richType = fn->returnRichType;
                call->calleeSymbol = groIt->second;
                call->args.push_back(makeFramePtrAt(frameSlot, promiseOff));
                auto assignRet = std::make_unique<HIRAssignExpr>();
                assignRet->type = fn->returnType;
                assignRet->richType = fn->returnRichType;
                assignRet->localIndex = retSlot;
                assignRet->value = std::move(call);
                auto esStmt = std::make_unique<HIRExprStmt>();
                esStmt->expr = std::move(assignRet);
                hirFn.body.push_back(std::move(esStmt));
            }

            // Evaluate initial_suspend; resume immediately if it returns std::suspend_never.
            const std::string initSuspName = fn->promiseStructName + "::initial_suspend";
            if (const auto isIt = module.mangledSymbols.find(initSuspName);
                isIt != module.mangledSymbols.end()) {
                const FunctionDecl* initDecl = findFunctionDecl(tu, initSuspName);
                auto call = std::make_unique<HIRCallExpr>();
                call->type = TypeKind::Int64;
                call->richType = (initDecl != nullptr) ? initDecl->returnRichType : Type::fromTypeKind(TypeKind::Int64);
                call->calleeSymbol = isIt->second;
                call->args.push_back(makeFramePtrAt(frameSlot, promiseOff));
                auto esStmt = std::make_unique<HIRExprStmt>();
                esStmt->expr = std::move(call);
                hirFn.body.push_back(std::move(esStmt));

                if (initDecl != nullptr && initDecl->returnRichType.structName == "std::suspend_never") {
                    auto resCall = std::make_unique<HIRCallExpr>();
                    resCall->type = TypeKind::Void;
                    resCall->richType = Type::fromTypeKind(TypeKind::Void);
                    resCall->calleeSymbol = resumeSym;
                    resCall->args.push_back(makeFramePtrAt(frameSlot, 0u));
                    auto resStmt = std::make_unique<HIRExprStmt>();
                    resStmt->expr = std::move(resCall);
                    hirFn.body.push_back(std::move(resStmt));
                }
            }

            auto retStmt = std::make_unique<HIRReturnStmt>();
            auto retVal = std::make_unique<HIRLocalRef>();
            retVal->type = fn->returnType;
            retVal->richType = fn->returnRichType;
            retVal->localIndex = retSlot;
            retStmt->value = std::move(retVal);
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
        auto lowerSingleVariant = [&](bool emitVirtualBases, const std::string& symSuffix) {
            HIRFunction hirFn;
            hirFn.sourceName = fn->name;
            hirFn.symbolName = abi.mangleItaniumSymbol(*fn) + symSuffix;
            hirFn.returnType = fn->returnType;
            hirFn.returnRichType = fn->returnRichType;
            hirFn.hasBody = !fn->isDeclarationOnly && fn->body != nullptr;

            LoweringState state(tu, module, module.mangledSymbols, globalSymbols, hirFn, abi, emittedRtti);
            state.setOwnerStruct(fn->ownerStruct);
            state.setIsConstevalFunc(fn->isConsteval);

            const bool isExplicitObj = !fn->params.empty() && fn->params[0].isExplicitObject;
            if (fn->isMemberMethod && !isExplicitObj) {
                Type thisPtr { };
                thisPtr.base = BaseTypeKind::Struct;
                thisPtr.structName = fn->ownerStruct;
                thisPtr.pointerDepth = 1;
                hirFn.paramTypes.push_back(TypeKind::Int64);
                hirFn.paramRichTypes.push_back(thisPtr);
                state.declareLocal("this", thisPtr);
            }

            for (const ParamDecl& param : fn->params) {
                const Type effType = (param.richType == Type::fromTypeKind(TypeKind::Int32) && param.type != TypeKind::Int32)
                    ? Type::fromTypeKind(param.type)
                    : param.richType;
                hirFn.paramTypes.push_back(param.type);
                hirFn.paramRichTypes.push_back(effType);
                state.declareLocal(param.name, effType);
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
                            dCall->calleeSymbol = abi.mangleItaniumSymbol(*fn->delegatingTargetDecl) + symSuffix;
                            auto thisRef = std::make_unique<HIRLocalRef>();
                            thisRef->type = TypeKind::Int64;
                            thisRef->richType.base = BaseTypeKind::UInt64;
                            thisRef->localIndex = 0;
                            dCall->args.push_back(std::move(thisRef));
                            if (!fn->memberInits.empty()) {
                                const MemberInit& di = fn->memberInits[0];
                                for (size_t ai = 0; ai < di.args.size(); ++ai) {
                                    if (ai < fn->delegatingTargetDecl->params.size()) {
                                        dCall->args.push_back(state.lowerArgForParam(di.args[ai], fn->delegatingTargetDecl->params[ai].richType));
                                    } else {
                                        dCall->args.push_back(state.lowerExpr(di.args[ai]));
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
                                    calleeSym = abi.mangleItaniumSymbol(*ctorDecl);
                                    if (asBaseSubobj && !bSd->virtualBases.empty()) {
                                        calleeSym.append(".base_subobj");
                                    }
                                }
                                if (calleeSym.empty()) {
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
                                if (baseInit != nullptr) {
                                    if (!baseInit->args.empty()) {
                                        for (size_t ai = 0; ai < baseInit->args.size(); ++ai) {
                                            if (ctorDecl != nullptr && ai < ctorDecl->params.size()) {
                                                bCall->args.push_back(state.lowerArgForParam(baseInit->args[ai], ctorDecl->params[ai].richType));
                                            } else {
                                                bCall->args.push_back(state.lowerExpr(baseInit->args[ai]));
                                            }
                                        }
                                    } else if (baseInit->value != nullptr) {
                                        bCall->args.push_back(state.lowerExpr(baseInit->value));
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
                            }

                            const size_t ownStart = std::min(ownerSd->ownFieldStartIndex, ownerSd->fields.size());
                            const size_t ownEnd = std::min(ownerSd->ownFieldEndIndex, ownerSd->fields.size());
                            for (const MemberInit& mi : fn->memberInits) {
                                for (size_t fi = ownStart; fi < ownEnd; ++fi) {
                                    const StructField& field = ownerSd->fields[fi];
                                    if (field.name == mi.memberName) {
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
                                            hirFn.body.push_back(std::move(es));
                                        } else {
                                            auto store = std::make_unique<HIRStoreMemExpr>();
                                            store->type = field.type.toTypeKind();
                                            store->richType = field.type;
                                            store->address = std::move(dstAddr);
                                            store->value = state.wrapImplicitCast(state.lowerExpr(mi.value), field.type);
                                            store->sizeBytes = static_cast<uint8_t>(field.type.scalarSizeBytes());
                                            auto es = std::make_unique<HIRExprStmt>();
                                            es->expr = std::move(store);
                                            hirFn.body.push_back(std::move(es));
                                        }
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }

                const StructDecl* dtorOwner = fn->isDestructor ? findStructDecl(tu, fn->ownerStruct) : nullptr;
                state.setDestructorStruct(dtorOwner);
                state.pushDtorScope();
                for (const Stmt* stmt : fn->body->statements) {
                    hirFn.body.push_back(state.lowerStmt(stmt));
                }
                state.popAndDestroyScope(hirFn.body);
                if (dtorOwner != nullptr
                    && (hirFn.body.empty() || dynamic_cast<const HIRReturnStmt*>(hirFn.body.back().get()) == nullptr)) {
                    state.emitDestroyStructMembersAndBase(dtorOwner, hirFn.body);
                }
            }
            module.functions.push_back(std::move(hirFn));
        };

        if (fn->isConstructor) {
            const StructDecl* ownerSd = findStructDecl(tu, fn->ownerStruct);
            if (ownerSd != nullptr && !ownerSd->virtualBases.empty()) {
                lowerSingleVariant(false, ".base_subobj");
            }
        }
        lowerSingleVariant(true, "");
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

    // 2. Lower global variables into .rodata, .data, or .bss.
    std::unordered_map<std::string, std::string> globalSymbols;
    for (const GlobalVarDecl* gv : tu.globals) {
        if (gv->isExtern) {
            globalSymbols[gv->qualifiedName] = gv->qualifiedName;
            globalSymbols[gv->name] = gv->qualifiedName;
            continue;
        }
        const std::string& sym = gv->qualifiedName;
        globalSymbols[gv->qualifiedName] = sym;
        globalSymbols[gv->name] = sym;

        uint64_t elemSz = gv->type.scalarSizeBytes();
        uint64_t align = gv->type.scalarAlignBytes();
        if (gv->type.base == BaseTypeKind::Struct && gv->type.pointerDepth == 0) {
            for (const StructDecl* sd : tu.structs) {
                if (sd->qualifiedName == gv->type.structName || sd->name == gv->type.structName) {
                    elemSz = sd->sizeBytes;
                    align = sd->alignBytes;
                    break;
                }
            }
        }
        const uint64_t totalSz = (gv->type.arrayLength > 0) ? (elemSz * gv->type.arrayLength) : elemSz;
        const bool isConstData = gv->isConstexpr || gv->type.isConst;
        const bool hasInit = (gv->initializer != nullptr) || !gv->initValues.empty();

        HIRGlobal hg;
        hg.symbolName = sym;
        hg.sizeBytes = totalSz;
        hg.alignBytes = align;
        if (!hasInit) {
            hg.section = SectionKind::Bss;
        } else {
            hg.section = isConstData ? SectionKind::Rodata : SectionKind::Data;
            auto encodeScalar = [&](const Expr* e, uint64_t w) {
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
                }
                appendIntBytes(hg.bytes, val, w);
            };
            if (const auto* sl = dynamic_cast<const StringLiteralExpr*>(gv->initializer)) {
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

            // Emit primary vtable vbase_offset entries, RTTI, and slots.
            for (size_t k = 0; k < sd->virtualBases.size(); ++k) {
                const uint64_t slotOff = vtblInfo.primaryAddrPoint - (24u + k * 8u);
                writeInt64LE(vtbl.bytes, slotOff, static_cast<int64_t>(sd->virtualBases[k].offsetBytes));
            }
            vtbl.relocations.push_back(HIRDataReloc { vtblInfo.primaryAddrPoint - 8u, rttiSym, 0 });
            for (size_t i = 0; i < sd->vtableMethods.size(); ++i) {
                const FunctionDecl* vm = sd->vtableMethods[i];
                if (vm != nullptr && !vm->isPureVirtual) {
                    vtbl.relocations.push_back(HIRDataReloc {
                        vtblInfo.primaryAddrPoint + i * 8u,
                        abi.mangleItaniumSymbol(*vm),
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
            auto emitThunkAndReloc = [&](uint64_t slotByteOff, const FunctionDecl* vm, uint64_t subobjOff) {
                const std::string targetSym = abi.mangleItaniumSymbol(*vm);
                int64_t ownerOff = 0;
                if (vm->ownerStruct != sd->qualifiedName && !vm->ownerStruct.empty()) {
                    ownerOff = static_cast<int64_t>(findDirectBaseSubobjOffset(sd, vm->ownerStruct));
                }
                const int64_t delta = ownerOff - static_cast<int64_t>(subobjOff);
                if (delta == 0) {
                    vtbl.relocations.push_back(HIRDataReloc { slotByteOff, targetSym, 0 });
                    return;
                }
                const uint64_t absDelta = static_cast<uint64_t>(delta < 0 ? -delta : delta);
                const std::string thunkSym = "_ZTh" + std::string(delta < 0 ? "n" : "") + std::to_string(absDelta) + "_" + targetSym;
                if (emittedThunks.insert(thunkSym).second) {
                    HIRFunction thk;
                    thk.sourceName = thunkSym;
                    thk.symbolName = thunkSym;
                    thk.returnType = vm->returnType;
                    thk.returnRichType = vm->returnRichType;
                    thk.hasBody = true;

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
            for (const BaseSubobjectInfo& sub : sd->baseSubobjects) {
                if (sub.vptrIndex <= 0) {
                    continue;
                }
                const size_t secIdx = static_cast<size_t>(sub.vptrIndex - 1);
                if (secIdx >= sd->secondaryVtables.size() || secEmitted[secIdx]) {
                    continue;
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
                        emitThunkAndReloc(addrPt + si * 8u, vm, sub.offsetBytes);
                    }
                }
            }
            module.globals.push_back(std::move(vtbl));
        }
    }

    // 3. Lower struct methods, hidden friend functions, and free functions.
    for (const StructDecl* sd : tu.structs) {
        for (const FunctionDecl* method : sd->methods) {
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

    return module;
}

} // namespace compiler
