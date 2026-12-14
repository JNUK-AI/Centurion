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
                const bool baseHoldsAddr = mem->isArrow
                    || (mem->base->richType.isReference && dynamic_cast<const SubscriptExpr*>(mem->base) == nullptr);
                auto baseAddr = baseHoldsAddr ? lowerExpr(mem->base) : lowerLValueAddr(mem->base);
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
                if (!sub->resolvedOperatorSymbol.empty()) {
                    auto call = std::make_unique<HIRCallExpr>();
                    call->type = TypeKind::Int64;
                    call->richType = sub->richType;
                    const auto symIt = symbols_.find(sub->resolvedOperatorSymbol);
                    call->calleeSymbol = (symIt != symbols_.end()) ? symIt->second : sub->resolvedOperatorSymbol;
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
                Type incValT = inc->richType;
                incValT.isReference = false;
                const int64_t step = incValT.isPointer()
                    ? static_cast<int64_t>(incValT.pointerDepth > 1 ? 8 : incValT.scalarSizeBytes())
                    : 1;
                const auto* ref = dynamic_cast<const DeclRefExpr*>(inc->operand);
                uint32_t localIdx = 0;
                if (ref != nullptr && findLocal(ref->name, localIdx) && !ref->richType.isReference) {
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
                cur->type = incValT.toTypeKind();
                cur->richType = incValT;
                cur->address = std::move(addr1);
                cur->sizeBytes = static_cast<uint8_t>(incValT.scalarSizeBytes());
                cur->isSigned = incValT.isSigned();

                auto one = std::make_unique<HIRIntConst>();
                one->type = incValT.toTypeKind();
                one->richType = incValT;
                one->value = step;

                auto calc = std::make_unique<HIRBinaryExpr>();
                calc->type = incValT.toTypeKind();
                calc->richType = incValT;
                calc->op = inc->isIncrement ? BinaryOp::Add : BinaryOp::Sub;
                calc->lhs = std::move(cur);
                calc->rhs = std::move(one);

                auto store = std::make_unique<HIRStoreMemExpr>();
                store->type = incValT.toTypeKind();
                store->richType = incValT;
                store->address = std::move(addr2);
                store->value = std::move(calc);
                store->sizeBytes = static_cast<uint8_t>(incValT.scalarSizeBytes());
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
            if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
                if (call->hasConstevalValue) {
                    auto c = std::make_unique<HIRIntConst>();
                    c->type = call->inferredType;
                    c->richType = call->richType;
                    c->value = call->constevalValue;
                    return c;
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
                    const bool baseHoldsAddr = mem->isArrow
                        || (mem->base->richType.isReference && dynamic_cast<const SubscriptExpr*>(mem->base) == nullptr);
                    node->args.push_back(baseHoldsAddr ? lowerExpr(mem->base) : lowerLValueAddr(mem->base));
                }
                const FunctionDecl* calleeDecl = findFunctionDecl(tu_, targetName);
                const size_t paramOffset = (calleeDecl != nullptr && !calleeDecl->params.empty()
                                               && calleeDecl->params[0].isExplicitObject)
                    ? 1u
                    : 0u;
                for (size_t i = 0; i < call->args.size(); ++i) {
                    const Expr* arg = call->args[i];
                    const size_t paramIdx = i + paramOffset;
                    const bool isAddrExpr = dynamic_cast<const CallExpr*>(arg) != nullptr
                        || (arg->richType.base == BaseTypeKind::Struct && arg->richType.isReference);
                    const bool passByRef = calleeDecl != nullptr
                        && paramIdx < calleeDecl->params.size()
                        && calleeDecl->params[paramIdx].richType.isReference
                        && !isAddrExpr;
                    node->args.push_back(passByRef ? lowerLValueAddr(arg) : lowerExpr(arg));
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
                    node->initializer = (varDecl->richType.isReference
                                            && dynamic_cast<const CallExpr*>(varDecl->initializer) == nullptr)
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
                    node->value = (func_.returnRichType.isReference
                                      && dynamic_cast<const CallExpr*>(ret->value) == nullptr)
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
        if (fn->isCoroutine && !fn->isDeclarationOnly && fn->body != nullptr) {
            lowerCoroutineFunction(fn, tu, module, globalSymbols, abi, emittedRtti);
            return;
        }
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
