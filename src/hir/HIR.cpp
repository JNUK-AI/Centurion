/**
 * @file HIR.cpp
 * @brief AST-to-HIR lowering with resolved lexical local slots, globals, and ABI symbols.
 */
#include "compiler/hir/HIR.hpp"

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
                    auto node = std::make_unique<HIRAddrOfLocalExpr>();
                    node->type = TypeKind::Int64;
                    node->richType.base = BaseTypeKind::UInt64;
                    node->localIndex = localIdx;
                    return node;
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
                                    if (f.offsetBytes == 0) {
                                        return basePtr;
                                    }
                                    auto off = std::make_unique<HIRIntConst>();
                                    off->type = TypeKind::Int64;
                                    off->richType.base = BaseTypeKind::UInt64;
                                    off->value = static_cast<int64_t>(f.offsetBytes);
                                    auto add = std::make_unique<HIRBinaryExpr>();
                                    add->type = TypeKind::Int64;
                                    add->richType.base = BaseTypeKind::UInt64;
                                    add->op = BinaryOp::Add;
                                    add->lhs = std::move(basePtr);
                                    add->rhs = std::move(off);
                                    return add;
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
                if (unary->op == UnaryOp::Deref) {
                    return lowerExpr(unary->operand);
                }
            }
            if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
                auto baseAddr = (mem->isArrow || mem->base->richType.isReference) ? lowerExpr(mem->base) : lowerLValueAddr(mem->base);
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
            return nullptr;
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
                    auto node = std::make_unique<HIRLocalRef>();
                    node->type = ref->inferredType;
                    node->richType = ref->richType;
                    node->localIndex = localIdx;
                    return node;
                }
                if (ref->richType.isArray()) {
                    return lowerLValueAddr(ref);
                }
                if (ref->isLValue) {
                    auto load = std::make_unique<HIRLoadMemExpr>();
                    load->type = ref->inferredType;
                    load->richType = ref->richType;
                    load->address = lowerLValueAddr(ref);
                    load->sizeBytes = static_cast<uint8_t>(ref->richType.scalarSizeBytes());
                    load->isSigned = ref->richType.isSigned();
                    load->isVolatile = ref->richType.isVolatile;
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
            if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
                auto node = std::make_unique<HIRCastExpr>();
                node->type = cast->richType.toTypeKind();
                node->richType = cast->richType;
                node->value = lowerExpr(cast->expr);
                return node;
            }
            if (const auto* unary = dynamic_cast<const UnaryExpr*>(expr)) {
                if (unary->op == UnaryOp::AddressOf) {
                    return lowerLValueAddr(unary->operand);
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
                return node;
            }
            if (const auto* inc = dynamic_cast<const IncDecExpr*>(expr)) {
                // Lower ++x / x++ via memory load, add/sub 1 (or pointeeSize), and store.
                const int64_t step = inc->richType.isPointer()
                    ? static_cast<int64_t>(inc->richType.pointerDepth > 1 ? 8 : inc->richType.scalarSizeBytes())
                    : 1;
                const auto* ref = dynamic_cast<const DeclRefExpr*>(inc->operand);
                uint32_t localIdx = 0;
                if (ref != nullptr && findLocal(ref->name, localIdx)) {
                    auto loadOld = std::make_unique<HIRLocalRef>();
                    loadOld->type = inc->inferredType;
                    loadOld->richType = inc->richType;
                    loadOld->localIndex = localIdx;

                    auto one = std::make_unique<HIRIntConst>();
                    one->type = inc->inferredType;
                    one->richType = inc->richType;
                    one->value = step;

                    auto calc = std::make_unique<HIRBinaryExpr>();
                    calc->type = inc->inferredType;
                    calc->richType = inc->richType;
                    calc->op = inc->isIncrement ? BinaryOp::Add : BinaryOp::Sub;
                    calc->lhs = std::move(loadOld);
                    calc->rhs = std::move(one);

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
                cur->type = inc->inferredType;
                cur->richType = inc->richType;
                cur->address = std::move(addr1);
                cur->sizeBytes = static_cast<uint8_t>(inc->richType.scalarSizeBytes());
                cur->isSigned = inc->richType.isSigned();

                auto one = std::make_unique<HIRIntConst>();
                one->type = inc->inferredType;
                one->richType = inc->richType;
                one->value = step;

                auto calc = std::make_unique<HIRBinaryExpr>();
                calc->type = inc->inferredType;
                calc->richType = inc->richType;
                calc->op = inc->isIncrement ? BinaryOp::Add : BinaryOp::Sub;
                calc->lhs = std::move(cur);
                calc->rhs = std::move(one);

                auto store = std::make_unique<HIRStoreMemExpr>();
                store->type = inc->inferredType;
                store->richType = inc->richType;
                store->address = std::move(addr2);
                store->value = std::move(calc);
                store->sizeBytes = static_cast<uint8_t>(inc->richType.scalarSizeBytes());
                return store;
            }
            if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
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
                if (!sub->resolvedOperatorSymbol.empty()) {
                    auto call = std::make_unique<HIRCallExpr>();
                    call->type = sub->inferredType;
                    call->richType = sub->richType;
                    const auto symIt = symbols_.find(sub->resolvedOperatorSymbol);
                    call->calleeSymbol = (symIt != symbols_.end()) ? symIt->second : sub->resolvedOperatorSymbol;
                    call->args.push_back(lowerLValueAddr(sub->base));
                    call->args.push_back(lowerExpr(sub->index));
                    if (sub->richType.isReference) {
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
                node->condition = lowerExpr(tern->condition);
                node->thenExpr = lowerExpr(tern->thenExpr);
                node->elseExpr = lowerExpr(tern->elseExpr);
                return node;
            }
            if (const auto* binary = dynamic_cast<const BinaryExpr*>(expr)) {
                if (binary->op == BinaryOp::LogicalAnd || binary->op == BinaryOp::LogicalOr) {
                    auto node = std::make_unique<HIRLogicalExpr>();
                    node->type = TypeKind::Bool;
                    node->richType = binary->richType;
                    node->isOr = (binary->op == BinaryOp::LogicalOr);
                    node->lhs = lowerExpr(binary->lhs);
                    node->rhs = lowerExpr(binary->rhs);
                    return node;
                }
                if (binary->op == BinaryOp::Assign || binary->op >= BinaryOp::CompoundAdd) {
                    auto makeRhs = [&](std::unique_ptr<HIRExpr> curLhs) -> std::unique_ptr<HIRExpr> {
                        auto rhsVal = lowerExpr(binary->rhs);
                        if (binary->op == BinaryOp::Assign) {
                            return rhsVal;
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
                        auto comb = std::make_unique<HIRBinaryExpr>();
                        comb->type = binary->inferredType;
                        comb->richType = binary->richType;
                        comb->op = arith;
                        comb->lhs = std::move(curLhs);
                        comb->rhs = std::move(rhsVal);
                        return comb;
                    };

                    if (const auto* lhsRef = dynamic_cast<const DeclRefExpr*>(binary->lhs)) {
                        uint32_t localIdx = 0;
                        if (findLocal(lhsRef->name, localIdx)) {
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
                    auto cur = std::make_unique<HIRLoadMemExpr>();
                    cur->type = binary->inferredType;
                    cur->richType = binary->richType;
                    cur->address = lowerLValueAddr(binary->lhs);
                    cur->sizeBytes = static_cast<uint8_t>(binary->richType.scalarSizeBytes());
                    cur->isSigned = binary->richType.isSigned();
                    cur->isVolatile = binary->richType.isVolatile;

                    auto store = std::make_unique<HIRStoreMemExpr>();
                    store->type = binary->inferredType;
                    store->richType = binary->richType;
                    store->address = lowerLValueAddr(binary->lhs);
                    store->value = makeRhs(std::move(cur));
                    store->sizeBytes = static_cast<uint8_t>(binary->richType.scalarSizeBytes());
                    store->isVolatile = binary->richType.isVolatile;
                    return store;
                }

                // Pointer arithmetic scaling: ptr + idx -> ptr + idx * pointeeSize.
                auto lhsExpr = lowerExpr(binary->lhs);
                auto rhsExpr = lowerExpr(binary->rhs);
                if ((binary->op == BinaryOp::Add || binary->op == BinaryOp::Sub) && binary->lhs->richType.isPointer()
                    && !binary->rhs->richType.isPointer()) {
                    Type pointee = binary->lhs->richType;
                    --pointee.pointerDepth;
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
                auto node = std::make_unique<HIRBinaryExpr>();
                node->type = binary->inferredType;
                node->richType = binary->richType;
                node->op = binary->op;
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
                auto node = std::make_unique<HIRThrowExpr>();
                node->type = TypeKind::Void;
                node->richType = Type::fromTypeKind(TypeKind::Void);
                if (!th->isRethrow && th->value != nullptr) {
                    node->value = lowerExpr(th->value);
                    node->thrownRttiSym = ensureTypeInfoGlobals(th->value->richType, tu_, module_, emittedRtti_, abi_);
                }
                return node;
            }
            if (dynamic_cast<const RequiresExpr*>(expr) != nullptr) {
                auto b = std::make_unique<HIRBoolConst>();
                b->type = TypeKind::Bool;
                b->richType = Type::fromTypeKind(TypeKind::Bool);
                b->value = true;
                return b;
            }
            if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
                if (call->hasConstevalValue) {
                    auto c = std::make_unique<HIRIntConst>();
                    c->type = call->inferredType;
                    c->richType = call->richType;
                    c->value = call->constevalValue;
                    return c;
                }
                const std::string& targetName = !call->resolvedCallee.empty() ? call->resolvedCallee : call->callee;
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
                    if (mem->isArrow || mem->base->richType.isReference) {
                        const FunctionDecl* targetMethod = nullptr;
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
                        if (targetMethod != nullptr && targetMethod->vtableSlot >= 0) {
                            auto vtableBase = std::make_unique<HIRLoadMemExpr>();
                            vtableBase->type = TypeKind::Int64;
                            vtableBase->richType.base = BaseTypeKind::UInt64;
                            vtableBase->address = lowerExpr(mem->base);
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
                            icall->args.push_back(lowerExpr(mem->base));
                            for (const Expr* arg : call->args) {
                                icall->args.push_back(lowerExpr(arg));
                            }
                            return icall;
                        }
                    }
                }

                auto node = std::make_unique<HIRCallExpr>();
                node->type = call->inferredType;
                node->richType = call->richType;
                const auto symIt = symbols_.find(targetName);
                node->calleeSymbol = (symIt != symbols_.end()) ? symIt->second : targetName;
                if (const auto* mem = dynamic_cast<const MemberExpr*>(call->calleeExpr)) {
                    node->args.push_back((mem->isArrow || mem->base->richType.isReference) ? lowerExpr(mem->base) : lowerLValueAddr(mem->base));
                }
                for (const Expr* arg : call->args) {
                    node->args.push_back(lowerExpr(arg));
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
                if (varDecl->initializer != nullptr) {
                    node->initializer = (varDecl->richType.isReference && !varDecl->initializer->richType.isReference)
                        ? lowerLValueAddr(varDecl->initializer)
                        : lowerExpr(varDecl->initializer);
                    return node;
                }
                if (varDecl->initValues.empty()) {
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
                            return block;
                        }
                    }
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
                    return block;
                }

                if (varDecl->richType.base == BaseTypeKind::Struct) {
                    const std::string argSuffix = "#" + std::to_string(varDecl->initValues.size());
                    const auto ctorItExact = symbols_.find(varDecl->richType.structName + "::__ctor" + argSuffix);
                    const auto ctorIt = (ctorItExact != symbols_.end())
                        ? ctorItExact
                        : symbols_.find(varDecl->richType.structName + "::__ctor");
                    const std::string shortName = varDecl->richType.structName.substr(
                        varDecl->richType.structName.rfind("::") == std::string::npos
                            ? 0
                            : varDecl->richType.structName.rfind("::") + 2);
                    const auto ctorIt2Exact = symbols_.find(varDecl->richType.structName + "::" + shortName + argSuffix);
                    const auto ctorIt2 = (ctorIt2Exact != symbols_.end())
                        ? ctorIt2Exact
                        : symbols_.find(varDecl->richType.structName + "::" + shortName);
                    const auto foundCtor = (ctorIt != symbols_.end()) ? ctorIt : ctorIt2;
                    if (foundCtor != symbols_.end()) {
                        auto call = std::make_unique<HIRCallExpr>();
                        call->type = TypeKind::Void;
                        call->richType = Type::fromTypeKind(TypeKind::Void);
                        call->calleeSymbol = foundCtor->second;
                        auto selfAddr = std::make_unique<HIRAddrOfLocalExpr>();
                        selfAddr->type = TypeKind::Int64;
                        selfAddr->richType.base = BaseTypeKind::UInt64;
                        selfAddr->localIndex = slotIdx;
                        call->args.push_back(std::move(selfAddr));
                        for (const Expr* arg : varDecl->initValues) {
                            call->args.push_back(lowerExpr(arg));
                        }
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(call);
                        block->stmts.push_back(std::move(es));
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
                return block;
            }
            if (const auto* ret = dynamic_cast<const ReturnStmt*>(stmt)) {
                auto node = std::make_unique<HIRReturnStmt>();
                if (ret->value != nullptr) {
                    node->value = (func_.returnRichType.isReference && !ret->value->richType.isReference)
                        ? lowerLValueAddr(ret->value)
                        : lowerExpr(ret->value);
                }
                return node;
            }
            if (const auto* ic = dynamic_cast<const IfConstevalStmt*>(stmt)) {
                const Stmt* rt = ic->isNegated ? ic->constevalBranch : ic->runtimeBranch;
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
                    if (!cc.isCatchAll && !cc.varName.empty()) {
                        Type bindT = cc.catchType;
                        bindT.isReference = false;
                        tryNode->catchLocalIndex = declareLocal(cc.varName, bindT);
                        tryNode->hasCatchLocal = true;
                    }
                    lowerBranchInto(cc.body, tryNode->catchBody);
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
                auto node = std::make_unique<HIRIfStmt>();
                node->condition = lowerExpr(ifStmt->condition);
                lowerBranchInto(ifStmt->thenBranch, node->thenStmts);
                if (ifStmt->elseBranch != nullptr) {
                    lowerBranchInto(ifStmt->elseBranch, node->elseStmts);
                }
                return node;
            }
            if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
                auto node = std::make_unique<HIRWhileStmt>();
                node->condition = lowerExpr(ws->condition);
                lowerBranchInto(ws->body, node->body);
                return node;
            }
            if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
                auto node = std::make_unique<HIRForStmt>();
                scopes_.emplace_back();
                if (fs->init != nullptr) {
                    node->init = lowerStmt(fs->init);
                }
                if (fs->condition != nullptr) {
                    node->condition = lowerExpr(fs->condition);
                }
                if (fs->increment != nullptr) {
                    node->increment = lowerExpr(fs->increment);
                }
                lowerBranchInto(fs->body, node->body);
                scopes_.pop_back();
                return node;
            }
            if (dynamic_cast<const BreakStmt*>(stmt) != nullptr) {
                return std::make_unique<HIRBreakStmt>();
            }
            if (dynamic_cast<const ContinueStmt*>(stmt) != nullptr) {
                return std::make_unique<HIRContinueStmt>();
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
                for (const Stmt* child : block->statements) {
                    node->stmts.push_back(lowerStmt(child));
                }
                scopes_.pop_back();
                return node;
            }
            return nullptr;
        }

        /**
         * @brief Set enclosing struct qualified name when lowering a struct method.
         * @param ownerStruct Struct qualified name.
         */
        void setOwnerStruct(std::string ownerStruct)
        {
            currentOwnerStruct_ = std::move(ownerStruct);
        }

    private:
        /**
         * @brief Lower a branch statement into a target statement list.
         * @param branch Input branch AST statement.
         * @param outStmts Output HIR statement vector.
         */
        void lowerBranchInto(const Stmt* branch, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
        {
            if (const auto* block = dynamic_cast<const CompoundStmt*>(branch)) {
                scopes_.emplace_back();
                for (const Stmt* child : block->statements) {
                    outStmts.push_back(lowerStmt(child));
                }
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
        std::string currentOwnerStruct_; ///< Active owning struct for member methods.
    };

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
        HIRFunction hirFn;
        hirFn.sourceName = fn->name;
        hirFn.symbolName = abi.mangleItaniumSymbol(*fn);
        hirFn.returnType = fn->returnType;
        hirFn.returnRichType = fn->returnRichType;
        hirFn.hasBody = !fn->isDeclarationOnly && fn->body != nullptr;

        LoweringState state(tu, module, module.mangledSymbols, globalSymbols, hirFn, abi, emittedRtti);
        state.setOwnerStruct(fn->ownerStruct);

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
            // Emit base constructor call, vptr setup, and member initializers in constructors.
            if (fn->isConstructor) {
                const StructDecl* ownerSd = findStructDecl(tu, fn->ownerStruct);
                if (ownerSd != nullptr) {
                    if (!ownerSd->baseStructName.empty()) {
                        const StructDecl* bSd = findStructDecl(tu, ownerSd->baseStructName);
                        const MemberInit* baseInit = nullptr;
                        for (const MemberInit& mi : fn->memberInits) {
                            if (mi.memberName == ownerSd->baseStructName
                                || (bSd != nullptr && mi.memberName == bSd->name)) {
                                baseInit = &mi;
                                break;
                            }
                        }
                        const std::string argSuffix = "#" + std::to_string(baseInit != nullptr ? 1 : 0);
                        auto bIt = module.mangledSymbols.find(ownerSd->baseStructName + "::__ctor" + argSuffix);
                        if (bIt == module.mangledSymbols.end() && bSd != nullptr) {
                            bIt = module.mangledSymbols.find(ownerSd->baseStructName + "::" + bSd->name + argSuffix);
                        }
                        if (bIt == module.mangledSymbols.end()) {
                            bIt = module.mangledSymbols.find(ownerSd->baseStructName + "::__ctor");
                        }
                        if (bIt == module.mangledSymbols.end() && bSd != nullptr) {
                            bIt = module.mangledSymbols.find(ownerSd->baseStructName + "::" + bSd->name);
                        }
                        if (bIt != module.mangledSymbols.end()) {
                            auto bCall = std::make_unique<HIRCallExpr>();
                            bCall->type = TypeKind::Void;
                            bCall->richType = Type::fromTypeKind(TypeKind::Void);
                            bCall->calleeSymbol = bIt->second;
                            auto thisRef = std::make_unique<HIRLocalRef>();
                            thisRef->type = TypeKind::Int64;
                            thisRef->richType.base = BaseTypeKind::UInt64;
                            thisRef->localIndex = 0;
                            bCall->args.push_back(std::move(thisRef));
                            if (baseInit != nullptr) {
                                bCall->args.push_back(state.lowerExpr(baseInit->value));
                            }
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(bCall);
                            hirFn.body.push_back(std::move(es));
                        }
                    }

                    if (ownerSd->isPolymorphic) {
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
                        store->address = std::move(thisRef);
                        store->value = std::move(vptrVal);
                        store->sizeBytes = 8;

                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(store);
                        hirFn.body.push_back(std::move(es));
                    }

                    for (const MemberInit& mi : fn->memberInits) {
                        for (const StructField& field : ownerSd->fields) {
                            if (field.name == mi.memberName) {
                                auto basePtr = std::make_unique<HIRLocalRef>();
                                basePtr->type = TypeKind::Int64;
                                basePtr->richType.base = BaseTypeKind::UInt64;
                                basePtr->localIndex = 0;
                                std::unique_ptr<HIRExpr> dstAddr = std::move(basePtr);
                                if (field.offsetBytes > 0) {
                                    auto off = std::make_unique<HIRIntConst>();
                                    off->type = TypeKind::Int64;
                                    off->richType.base = BaseTypeKind::UInt64;
                                    off->value = static_cast<int64_t>(field.offsetBytes);
                                    auto add = std::make_unique<HIRBinaryExpr>();
                                    add->type = TypeKind::Int64;
                                    add->richType.base = BaseTypeKind::UInt64;
                                    add->op = BinaryOp::Add;
                                    add->lhs = std::move(dstAddr);
                                    add->rhs = std::move(off);
                                    dstAddr = std::move(add);
                                }
                                auto store = std::make_unique<HIRStoreMemExpr>();
                                store->type = field.type.toTypeKind();
                                store->richType = field.type;
                                store->address = std::move(dstAddr);
                                store->value = state.lowerExpr(mi.value);
                                store->sizeBytes = static_cast<uint8_t>(field.type.scalarSizeBytes());
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(store);
                                hirFn.body.push_back(std::move(es));
                                break;
                            }
                        }
                    }
                }
            }

            for (const Stmt* stmt : fn->body->statements) {
                hirFn.body.push_back(state.lowerStmt(stmt));
            }
        }
        module.functions.push_back(std::move(hirFn));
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
            module.mangledSymbols[qname] = sym;
            module.mangledSymbols[qname + "#" + std::to_string(method->params.size())] = sym;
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

    // 2b. Emit Itanium ABI RTTI (_ZTS, _ZTI) and vtable (_ZTV) globals for polymorphic classes.
    std::unordered_set<std::string> emittedRtti;
    for (const StructDecl* sd : tu.structs) {
        if (!sd->isPolymorphic) {
            continue;
        }
        Type stT { };
        stT.base = BaseTypeKind::Struct;
        stT.structName = sd->qualifiedName;
        const std::string rttiSym = ensureTypeInfoGlobals(stT, tu, module, emittedRtti, abi);
        const std::string ztvSym = abi.mangleVtableSymbol(sd->qualifiedName);
        if (!emittedRtti.contains(ztvSym)) {
            emittedRtti.insert(ztvSym);
            const uint64_t vtableBytes = (2u + sd->vtableMethods.size()) * 8u;
            HIRGlobal vtbl;
            vtbl.symbolName = ztvSym;
            vtbl.section = SectionKind::Rodata;
            vtbl.sizeBytes = vtableBytes;
            vtbl.alignBytes = 8;
            vtbl.bytes.assign(vtableBytes, 0u);
            vtbl.relocations.push_back(HIRDataReloc { 8u, rttiSym, 0 });
            for (size_t i = 0; i < sd->vtableMethods.size(); ++i) {
                const FunctionDecl* vm = sd->vtableMethods[i];
                if (vm != nullptr && !vm->isPureVirtual) {
                    vtbl.relocations.push_back(HIRDataReloc {
                        static_cast<uint64_t>(16u + i * 8u),
                        abi.mangleItaniumSymbol(*vm),
                        0 });
                }
            }
            module.globals.push_back(std::move(vtbl));
        }
    }

    // 3. Lower struct methods and free functions.
    for (const StructDecl* sd : tu.structs) {
        for (const FunctionDecl* method : sd->methods) {
            lowerFunctionDecl(method, tu, module, globalSymbols, abi, emittedRtti);
        }
    }
    for (const FunctionDecl* fn : tu.functions) {
        lowerFunctionDecl(fn, tu, module, globalSymbols, abi, emittedRtti);
    }

    return module;
}

} // namespace compiler
