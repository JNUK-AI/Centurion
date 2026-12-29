/**
 * @file HIRClassABI.cpp
 * @brief Core class layout, vtable offset, byte-copy, and pointer adjustment lowering.
 */
#include "HIRClassABIInternal.hpp"
#include <array>
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

uint8_t chooseChunkSize(uint64_t remaining)
{
    if (remaining >= 8u) {
        return 8u;
    }
    if (remaining >= 4u) {
        return 4u;
    }
    if (remaining >= 2u) {
        return 2u;
    }
    return 1u;
}

uint64_t countArrayElements(const compiler::parse::TranslationUnit& tu, const compiler::parse::Type& t)
{
    if ((tu.typeSystem == nullptr) || (!t.canonicalType.isValid())) {
        return t.arrayLength;
    }
    uint64_t totalCount           = 1u;
    bool walkedCanonical          = false;
    bool first                    = true;
    compiler::parse::QualType cur = t.canonicalType;
    while (cur.isValid() && (tu.typeSystem->kindOf(cur) == compiler::parse::TypeNodeKind::Array)) {
        walkedCanonical                          = true;
        const compiler::parse::TypeNode& arrNode = tu.typeSystem->nodeOf(cur.id);
        const uint64_t fallbackDim               = first ? t.arrayLength : 1u;
        const uint64_t dim                       = (arrNode.arrayLength > 0u) ? arrNode.arrayLength : fallbackDim;
        if (dim > 0u) {
            totalCount *= dim;
        }
        cur   = arrNode.elementType;
        first = false;
    }
    return walkedCanonical ? totalCount : t.arrayLength;
}

void emitCopyLoop(uint32_t dstSlot, uint32_t srcSlot, uint32_t idxSlot, uint64_t loopEnd,
    std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    const compiler::parse::Type u64T = makeClassU64Type();
    outStmts.push_back(makePtrSlotDecl(idxSlot, makeClassTypedIntConst(0, u64T)));
    auto ws        = std::make_unique<HIRWhileStmt>();
    auto cond      = std::make_unique<HIRBinaryExpr>();
    cond->type     = compiler::parse::TypeKind::Bool;
    cond->richType = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
    cond->op       = compiler::parse::BinaryOp::Lt;
    cond->lhs      = makeLocalSlotRef(idxSlot, u64T);
    cond->rhs      = makeClassTypedIntConst(static_cast<int64_t>(loopEnd), u64T);
    ws->condition  = std::move(cond);

    auto ld      = std::make_unique<HIRLoadMemExpr>();
    ld->type     = compiler::parse::TypeKind::Int64;
    ld->richType = u64T;
    ld->address  = makeBinaryI64(
        compiler::parse::BinaryOp::Add, makeLocalSlotRef(srcSlot, u64T), makeLocalSlotRef(idxSlot, u64T), u64T);
    ld->sizeBytes = 8u;
    ld->isSigned  = false;

    auto st      = std::make_unique<HIRStoreMemExpr>();
    st->type     = compiler::parse::TypeKind::Int64;
    st->richType = u64T;
    st->address  = makeBinaryI64(
        compiler::parse::BinaryOp::Add, makeLocalSlotRef(dstSlot, u64T), makeLocalSlotRef(idxSlot, u64T), u64T);
    st->value     = std::move(ld);
    st->sizeBytes = 8u;
    ws->body.push_back(makeClassExprStmt(std::move(st)));

    auto assign        = std::make_unique<HIRAssignExpr>();
    assign->type       = compiler::parse::TypeKind::Int64;
    assign->richType   = u64T;
    assign->localIndex = idxSlot;
    assign->value      = makeBinaryI64(
        compiler::parse::BinaryOp::Add, makeLocalSlotRef(idxSlot, u64T), makeClassTypedIntConst(8, u64T), u64T);
    ws->body.push_back(makeClassExprStmt(std::move(assign)));
    outStmts.push_back(std::move(ws));
}

void emitZeroLoop(uint32_t dstSlot, uint32_t idxSlot, uint64_t loopEnd, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    const compiler::parse::Type u64T = makeClassU64Type();
    outStmts.push_back(makePtrSlotDecl(idxSlot, makeClassTypedIntConst(0, u64T)));
    auto ws        = std::make_unique<HIRWhileStmt>();
    auto cond      = std::make_unique<HIRBinaryExpr>();
    cond->type     = compiler::parse::TypeKind::Bool;
    cond->richType = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
    cond->op       = compiler::parse::BinaryOp::Lt;
    cond->lhs      = makeLocalSlotRef(idxSlot, u64T);
    cond->rhs      = makeClassTypedIntConst(static_cast<int64_t>(loopEnd), u64T);
    ws->condition  = std::move(cond);

    auto st      = std::make_unique<HIRStoreMemExpr>();
    st->type     = compiler::parse::TypeKind::Int64;
    st->richType = u64T;
    st->address  = makeBinaryI64(
        compiler::parse::BinaryOp::Add, makeLocalSlotRef(dstSlot, u64T), makeLocalSlotRef(idxSlot, u64T), u64T);
    st->value     = makeClassTypedIntConst(0, u64T);
    st->sizeBytes = 8u;
    ws->body.push_back(makeClassExprStmt(std::move(st)));

    auto assign        = std::make_unique<HIRAssignExpr>();
    assign->type       = compiler::parse::TypeKind::Int64;
    assign->richType   = u64T;
    assign->localIndex = idxSlot;
    assign->value      = makeBinaryI64(
        compiler::parse::BinaryOp::Add, makeLocalSlotRef(idxSlot, u64T), makeClassTypedIntConst(8, u64T), u64T);
    ws->body.push_back(makeClassExprStmt(std::move(assign)));
    outStmts.push_back(std::move(ws));
}

bool findVirtualBaseMatch(const compiler::parse::TranslationUnit& tu, const compiler::parse::StructDecl* srcSd,
    const std::string& dstName, size_t& outVbIdx, uint64_t& outSubOffset)
{
    for (size_t vbIdx = 0u; vbIdx < srcSd->virtualBases.size(); ++vbIdx) {
        const std::string& vbName = srcSd->virtualBases[vbIdx].baseQualifiedName;
        if (vbName == dstName) {
            outVbIdx     = vbIdx;
            outSubOffset = 0u;
            return true;
        }
        // [Itanium C++ ABI §2.4] Locate non-virtual base subobjects nested inside a virtual base.
        const compiler::parse::StructDecl* vbSd = findStructDecl(tu, vbName);
        if (vbSd == nullptr) {
            continue;
        }
        for (const compiler::parse::BaseSubobjectInfo& sub : vbSd->baseSubobjects) {
            if (sub.baseQualifiedName == dstName) {
                outVbIdx     = vbIdx;
                outSubOffset = sub.offsetBytes;
                return true;
            }
        }
    }
    return false;
}

std::unique_ptr<HIRExpr> buildVbaseAdjustedExpr(
    uint32_t ptrSlot, const compiler::parse::Type& dstType, size_t vbIdx, uint64_t subOffsetInVb)
{
    const compiler::parse::Type u64T = makeClassU64Type();
    const compiler::parse::Type i64T = makeClassI64Type();
    auto vptrLoad                    = std::make_unique<HIRLoadMemExpr>();
    vptrLoad->type                   = compiler::parse::TypeKind::Int64;
    vptrLoad->richType               = u64T;
    vptrLoad->address                = makeLocalSlotRef(ptrSlot, dstType);
    vptrLoad->sizeBytes              = 8u;
    vptrLoad->isSigned               = false;

    std::unique_ptr<HIRExpr> vbaseSlotAddr = makeBinaryI64(compiler::parse::BinaryOp::Add, std::move(vptrLoad),
        makeClassTypedIntConst(-static_cast<int64_t>(24u + (vbIdx * 8u)), i64T), u64T);
    auto vbaseOff                          = std::make_unique<HIRLoadMemExpr>();
    vbaseOff->type                         = compiler::parse::TypeKind::Int64;
    vbaseOff->richType                     = i64T;
    vbaseOff->address                      = std::move(vbaseSlotAddr);
    vbaseOff->sizeBytes                    = 8u;
    vbaseOff->isSigned                     = true;

    std::unique_ptr<HIRExpr> adjusted = makeBinaryI64(
        compiler::parse::BinaryOp::Add, makeLocalSlotRef(ptrSlot, dstType), std::move(vbaseOff), dstType);
    if (subOffsetInVb > 0u) {
        adjusted = makeBinaryI64(compiler::parse::BinaryOp::Add, std::move(adjusted),
            makeClassTypedIntConst(static_cast<int64_t>(subOffsetInVb), i64T), dstType);
    }
    return adjusted;
}

bool canAdjustStructPtr(const compiler::parse::Type& srcType, const compiler::parse::Type& dstType)
{
    if ((srcType.base != compiler::parse::BaseTypeKind::Struct)
        || (dstType.base != compiler::parse::BaseTypeKind::Struct)) {
        return false;
    }
    const bool validKind = (srcType.isPointer() && dstType.isPointer()) || dstType.isReference;
    return validKind && (srcType.structName != dstType.structName);
}

/**
 * @brief Read one scalar from the UTF-8 text that the lexer supplies.
 * @param text Literal bytes.
 * @param offset Byte index to advance.
 * @return Scalar value or the original byte for an incomplete sequence.
 * @satisfies REQ-ABI-ITANIUM-03-L05
 */
uint32_t readLiteralScalar(const std::string& text, size_t& offset)
{
    const auto first = static_cast<uint8_t>(text[offset++]);
    if ((first < 0xC2u) || (first > 0xF4u)) {
        return first;
    }
    const size_t count = (first < 0xE0u) ? 1u : ((first < 0xF0u) ? 2u : 3u);
    uint32_t scalar    = first & (0x3Fu >> count);
    for (size_t i = 0; i < count; ++i) {
        if ((offset + i >= text.size()) || ((static_cast<uint8_t>(text[offset + i]) & 0xC0u) != 0x80u)) {
            return first;
        }
        scalar = (scalar << 6u) | (static_cast<uint8_t>(text[offset + i]) & 0x3Fu);
    }
    offset += count;
    return scalar;
}

/**
 * @brief Store one little-endian code unit for the x86-64 target.
 * @param bytes Output buffer.
 * @param unit Code unit value.
 * @param width Number of bytes per unit.
 * @satisfies REQ-ABI-ITANIUM-03-L05
 */
void appendLiteralUnit(std::vector<uint8_t>& bytes, uint32_t unit, uint32_t width)
{
    for (uint32_t i = 0; i < width; ++i) {
        bytes.push_back(static_cast<uint8_t>(unit >> (8u * i)));
    }
}

} // namespace

compiler::parse::Type makeClassU64Type()
{
    compiler::parse::Type u64T {};
    u64T.base = compiler::parse::BaseTypeKind::UInt64;
    return u64T;
}

compiler::parse::Type makeClassI64Type()
{
    compiler::parse::Type i64T {};
    i64T.base = compiler::parse::BaseTypeKind::Int64;
    return i64T;
}

std::unique_ptr<HIRExpr> makeLocalSlotRef(uint32_t slot, const compiler::parse::Type& richT)
{
    auto ref        = std::make_unique<HIRLocalRef>();
    ref->type       = compiler::parse::TypeKind::Int64;
    ref->richType   = richT;
    ref->localIndex = slot;
    return ref;
}

std::unique_ptr<HIRExpr> makeAddrOfSlot(uint32_t slot)
{
    auto addr        = std::make_unique<HIRAddrOfLocalExpr>();
    addr->type       = compiler::parse::TypeKind::Int64;
    addr->richType   = makeClassU64Type();
    addr->localIndex = slot;
    return addr;
}

std::unique_ptr<HIRExpr> makeClassTypedIntConst(int64_t value, const compiler::parse::Type& richT)
{
    auto cst      = std::make_unique<HIRIntConst>();
    cst->type     = compiler::parse::TypeKind::Int64;
    cst->richType = richT;
    cst->value    = value;
    return cst;
}

std::unique_ptr<HIRExpr> makeBinaryI64(compiler::parse::BinaryOp op, std::unique_ptr<HIRExpr> lhs,
    std::unique_ptr<HIRExpr> rhs, const compiler::parse::Type& richT)
{
    auto bin      = std::make_unique<HIRBinaryExpr>();
    bin->type     = compiler::parse::TypeKind::Int64;
    bin->richType = richT;
    bin->op       = op;
    bin->lhs      = std::move(lhs);
    bin->rhs      = std::move(rhs);
    return bin;
}

std::unique_ptr<HIRStmt> makeClassExprStmt(std::unique_ptr<HIRExpr> expr)
{
    auto es  = std::make_unique<HIRExprStmt>();
    es->expr = std::move(expr);
    return es;
}

std::unique_ptr<HIRVarDeclStmt> makePtrSlotDecl(uint32_t slot, std::unique_ptr<HIRExpr> init)
{
    auto decl         = std::make_unique<HIRVarDeclStmt>();
    decl->localIndex  = slot;
    decl->type        = compiler::parse::TypeKind::Int64;
    decl->richType    = makeClassU64Type();
    decl->initializer = std::move(init);
    return decl;
}

std::unique_ptr<HIRCallExpr> makeVoidCall(const std::string& symbol, std::unique_ptr<HIRExpr> thisArg)
{
    auto call          = std::make_unique<HIRCallExpr>();
    call->type         = compiler::parse::TypeKind::Void;
    call->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
    call->calleeSymbol = symbol;
    call->args.push_back(std::move(thisArg));
    call->callArgABIs.push_back(SysVParamABI {});
    return call;
}

uint8_t clampScalarStoreBytes(uint64_t sizeBytes)
{
    return static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, sizeBytes)));
}

void writeU32LE(std::vector<uint8_t>& bytes, uint64_t offset, uint32_t value)
{
    for (uint64_t byteIdx = 0u; byteIdx < 4u; ++byteIdx) {
        bytes[offset + byteIdx] = static_cast<uint8_t>((value >> (byteIdx * 8u)) & 0xFFu);
    }
}

void appendIntBytes(std::vector<uint8_t>& out, uint64_t val, uint64_t sizeBytes)
{
    for (uint64_t idx = 0u; idx < sizeBytes; ++idx) {
        out.push_back(static_cast<uint8_t>((val >> (idx * 8u)) & 0xFFu));
    }
}

void writeInt64LE(std::vector<uint8_t>& out, uint64_t byteOffset, int64_t val)
{
    const uint64_t bits = static_cast<uint64_t>(val);
    for (uint64_t idx = 0u; (idx < 8u) && ((byteOffset + idx) < out.size()); ++idx) {
        out[byteOffset + idx] = static_cast<uint8_t>((bits >> (idx * 8u)) & 0xFFu);
    }
}

VtableLayoutInfo computeVtableLayout(const compiler::parse::StructDecl* sd, const compiler::parse::TranslationUnit& tu)
{
    VtableLayoutInfo info;
    if (sd == nullptr) {
        return info;
    }
    const uint64_t primaryPrefix = sd->virtualBases.size() * 8u;
    info.primaryAddrPoint        = primaryPrefix + 16u;
    uint64_t cursor              = info.primaryAddrPoint + (sd->vtableMethods.size() * 8u);
    info.secAddrPoints.resize(sd->secondaryVtables.size(), 0u);
    auto addSecondaryInfo = [&](const compiler::parse::BaseSubobjectInfo& sub) {
        if (sub.vptrIndex <= 0) {
            return;
        }
        const size_t secIdx = static_cast<size_t>(sub.vptrIndex - 1);
        if ((secIdx >= sd->secondaryVtables.size()) || (info.secAddrPoints[secIdx] != 0u)) {
            return;
        }
        const compiler::parse::StructDecl* subSd = findStructDecl(tu, sub.baseQualifiedName);
        const uint64_t secPrefix                 = ((subSd != nullptr) ? subSd->virtualBases.size() : 0u) * 8u;
        const uint64_t secPt                     = cursor + secPrefix + 16u;
        info.secAddrPoints[secIdx]               = secPt;
        cursor                                   = secPt + (sd->secondaryVtables[secIdx].size() * 8u);
    };
    for (const compiler::parse::BaseSubobjectInfo& sub : sd->baseSubobjects) {
        addSecondaryInfo(sub);
    }
    for (const compiler::parse::BaseSubobjectInfo& vb : sd->virtualBases) {
        addSecondaryInfo(vb);
    }
    info.totalBytes = cursor;
    return info;
}

uint64_t findDirectBaseSubobjOffset(const compiler::parse::StructDecl* derivedSd, const std::string& baseName)
{
    if (derivedSd == nullptr) {
        return 0u;
    }
    for (const compiler::parse::BaseSubobjectInfo& sub : derivedSd->baseSubobjects) {
        if ((sub.baseQualifiedName == baseName) && (sub.directParentName == derivedSd->qualifiedName)) {
            return sub.offsetBytes;
        }
    }
    for (const compiler::parse::BaseSubobjectInfo& sub : derivedSd->baseSubobjects) {
        if (sub.baseQualifiedName == baseName) {
            return sub.offsetBytes;
        }
    }
    return 0u;
}

const compiler::parse::FunctionDecl* findMatchingBaseCtorDecl(
    const compiler::parse::StructDecl* bSd, const compiler::parse::MemberInit* baseInit)
{
    if (bSd == nullptr) {
        return nullptr;
    }
    std::vector<const compiler::parse::Expr*> initArgs;
    if ((baseInit != nullptr) && (!baseInit->args.empty())) {
        initArgs.assign(baseInit->args.begin(), baseInit->args.end());
    }
    // [ISO/IEC 14882:2024 §11.9.3] Same-class single-argument init must select copy/move ctor or trivial copy.
    if (isSingleSameClassArg(bSd, initArgs)) {
        return findSameClassCopyCtor(bSd, initArgs[0]);
    }
    const compiler::parse::FunctionDecl* bestMatch = nullptr;
    int bestScore                                  = -1;
    for (const compiler::parse::FunctionDecl* method : bSd->methods) {
        if (!isValidCtorCandidate(bSd, method)) {
            continue;
        }
        const int score = scoreCtorCandidate(method, initArgs);
        if (score > bestScore) {
            bestScore = score;
            bestMatch = method;
        }
    }
    return (bestScore < 0) ? nullptr : bestMatch;
}

const compiler::parse::StructDecl* findStructDecl(
    const compiler::parse::TranslationUnit& tu, const std::string& structName)
{
    // [ISO/IEC 14882:2024 §6.2] Prefer complete struct definition over earlier forward declaration.
    const compiler::parse::StructDecl* fallback = nullptr;
    for (const compiler::parse::StructDecl* sd : tu.structs) {
        if ((sd->qualifiedName == structName) || (sd->name == structName)) {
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

const compiler::parse::FunctionDecl* findFunctionDecl(
    const compiler::parse::TranslationUnit& tu, const std::string& funcName)
{
    for (const compiler::parse::FunctionDecl* fn : tu.functions) {
        const std::string qname = fn->qualifiedName.empty() ? fn->name : fn->qualifiedName;
        if ((qname == funcName) || (fn->name == funcName)) {
            return fn;
        }
    }
    for (const compiler::parse::StructDecl* sd : tu.structs) {
        const compiler::parse::FunctionDecl* found = findMethodOrFriendInStruct(sd, funcName);
        if (found != nullptr) {
            return found;
        }
    }
    return nullptr;
}

// clean-allow: CC-002
LoweringState::LoweringState(const compiler::parse::TranslationUnit& tu, HIRModule& module,
    const std::unordered_map<std::string, std::string>& symbols,
    const std::unordered_map<std::string, std::string>& globalSymbols, HIRFunction& outFunc, const ABIInfo& abi,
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

uint64_t LoweringState::sizeOfType(const compiler::parse::Type& t) const
{
    if (t.isReference) {
        return 8u;
    }
    uint64_t elemSz = 0u;
    if ((t.pointerDepth > 0u) || (t.base == compiler::parse::BaseTypeKind::NullPtr)) {
        elemSz = 8u;
    } else if (t.base == compiler::parse::BaseTypeKind::Struct) {
        const compiler::parse::StructDecl* sd = findStructDecl(tu_, t.structName);
        elemSz                                = (sd != nullptr) ? sd->sizeBytes : 8u;
    } else {
        elemSz = t.scalarSizeBytes();
    }
    return (t.arrayLength == 0u) ? elemSz : (elemSz * countArrayElements(tu_, t));
}

uint32_t LoweringState::declareLocal(const std::string& name, const compiler::parse::Type& richType)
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
    using itIter = decltype((scopes_).rbegin());
    for (itIter it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        const decltype((*it).end()) found = it->find(name);
        if (found != it->end()) {
            outIndex = found->second;
            return true;
        }
    }
    return false;
}

std::unique_ptr<HIRExpr> makeSlotOffsetPtr(uint32_t slot, uint64_t off)
{
    const compiler::parse::Type u64T = makeClassU64Type();
    std::unique_ptr<HIRExpr> base    = makeLocalSlotRef(slot, u64T);
    if (off == 0u) {
        return base;
    }
    return makeBinaryI64(
        compiler::parse::BinaryOp::Add, std::move(base), makeClassTypedIntConst(static_cast<int64_t>(off), u64T), u64T);
}

void LoweringState::emitCopyBytes(std::unique_ptr<HIRExpr> dstAddr, std::unique_ptr<HIRExpr> srcAddr,
    uint64_t sizeBytes, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (sizeBytes == 0u) {
        return;
    }
    const compiler::parse::Type u64T = makeClassU64Type();
    const uint32_t dstSlot           = declareLocal("__cp_dst_" + std::to_string(func_.localTypes.size()), u64T);
    outStmts.push_back(makePtrSlotDecl(dstSlot, std::move(dstAddr)));
    const uint32_t srcSlot = declareLocal("__cp_src_" + std::to_string(func_.localTypes.size()), u64T);
    outStmts.push_back(makePtrSlotDecl(srcSlot, std::move(srcAddr)));

    uint64_t off = 0u;
    if (sizeBytes > 64u) {
        const uint64_t loopEnd = (sizeBytes / 8u) * 8u;
        const uint32_t idxSlot = declareLocal("__cp_idx_" + std::to_string(func_.localTypes.size()), u64T);
        emitCopyLoop(dstSlot, srcSlot, idxSlot, loopEnd, outStmts);
        off = loopEnd;
    }
    while (off < sizeBytes) {
        const uint8_t chunk = chooseChunkSize(sizeBytes - off);
        auto ld             = std::make_unique<HIRLoadMemExpr>();
        ld->type            = compiler::parse::TypeKind::Int64;
        ld->richType        = u64T;
        ld->address         = makeSlotOffsetPtr(srcSlot, off);
        ld->sizeBytes       = chunk;
        ld->isSigned        = false;

        auto st       = std::make_unique<HIRStoreMemExpr>();
        st->type      = compiler::parse::TypeKind::Int64;
        st->richType  = u64T;
        st->address   = makeSlotOffsetPtr(dstSlot, off);
        st->value     = std::move(ld);
        st->sizeBytes = chunk;
        outStmts.push_back(makeClassExprStmt(std::move(st)));
        off += chunk;
    }
}

void LoweringState::emitZeroBytes(
    std::unique_ptr<HIRExpr> dstAddr, uint64_t sizeBytes, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
{
    if (sizeBytes == 0u) {
        return;
    }
    const compiler::parse::Type u64T = makeClassU64Type();
    const uint32_t dstSlot           = declareLocal("__z_dst_" + std::to_string(func_.localTypes.size()), u64T);
    outStmts.push_back(makePtrSlotDecl(dstSlot, std::move(dstAddr)));

    uint64_t off = 0u;
    if (sizeBytes > 64u) {
        // [ISO/IEC 14882:2024 §9.4.1] Loop-zero large aggregates to bound IR size.
        const uint64_t loopEnd = (sizeBytes / 8u) * 8u;
        const uint32_t idxSlot = declareLocal("__z_idx_" + std::to_string(func_.localTypes.size()), u64T);
        emitZeroLoop(dstSlot, idxSlot, loopEnd, outStmts);
        off = loopEnd;
    }
    while (off < sizeBytes) {
        const uint8_t chunk = chooseChunkSize(sizeBytes - off);
        auto st             = std::make_unique<HIRStoreMemExpr>();
        st->type            = compiler::parse::TypeKind::Int64;
        st->richType        = u64T;
        st->address         = makeSlotOffsetPtr(dstSlot, off);
        st->value           = makeClassTypedIntConst(0, u64T);
        st->sizeBytes       = chunk;
        outStmts.push_back(makeClassExprStmt(std::move(st)));
        off += chunk;
    }
}

std::string LoweringState::internString(const compiler::parse::StringLiteralExpr& literal)
{
    // ISO/IEC 14882:2024 [lex.string]. Include a null code unit in the target encoding.
    const std::string sym = ".Lstr_" + std::to_string(module_.globals.size());
    const uint32_t width  = literal.encodingKind < 2u ? 1u : (literal.encodingKind == 2u ? 2u : 4u);
    std::vector<uint8_t> bytes;
    if (width == 1u) {
        bytes.assign(literal.value.begin(), literal.value.end());
    } else {
        size_t offset = 0;
        while (offset < literal.value.size()) {
            uint32_t scalar = readLiteralScalar(literal.value, offset);
            if ((width == 2u) && (scalar > 0xFFFFu)) {
                scalar -= 0x10000u;
                appendLiteralUnit(bytes, 0xD800u + (scalar >> 10u), width);
                scalar = 0xDC00u + (scalar & 0x3FFu);
            }
            appendLiteralUnit(bytes, scalar, width);
        }
    }
    appendLiteralUnit(bytes, 0u, width);
    module_.globals.push_back(
        HIRGlobal { sym, SectionKind::Rodata, bytes.size(), width, std::move(bytes), {}, "", false, false });
    return sym;
}

std::unique_ptr<HIRExpr> LoweringState::adjustPtrStatic(std::unique_ptr<HIRExpr> ptr, int64_t delta, bool nullCheck)
{
    if ((ptr == nullptr) || (delta == 0)) {
        return ptr;
    }
    const compiler::parse::Type u64T = makeClassU64Type();
    const compiler::parse::Type resT = ptr->richType;
    if (!nullCheck) {
        return makeBinaryI64(compiler::parse::BinaryOp::Add, std::move(ptr), makeClassTypedIntConst(delta, u64T), resT);
    }
    const uint32_t ptrSlot = declareLocal("__ptr_adj_" + std::to_string(func_.localTypes.size()), resT);
    auto decl              = std::make_unique<HIRVarDeclStmt>();
    decl->localIndex       = ptrSlot;
    decl->type             = compiler::parse::TypeKind::Int64;
    decl->richType         = resT;
    decl->initializer      = std::move(ptr);

    auto seq      = std::make_unique<HIRSeqExpr>();
    seq->type     = compiler::parse::TypeKind::Int64;
    seq->richType = resT;
    seq->stmts.push_back(std::move(decl));

    auto tern       = std::make_unique<HIRTernaryExpr>();
    tern->type      = compiler::parse::TypeKind::Int64;
    tern->richType  = resT;
    tern->condition = makeLocalSlotRef(ptrSlot, resT);
    tern->thenExpr  = makeBinaryI64(
        compiler::parse::BinaryOp::Add, makeLocalSlotRef(ptrSlot, resT), makeClassTypedIntConst(delta, u64T), resT);
    tern->elseExpr = makeClassTypedIntConst(0, u64T);
    seq->result    = std::move(tern);
    return seq;
}

std::unique_ptr<HIRExpr> LoweringState::adjustStructPtrConversion(std::unique_ptr<HIRExpr> ptr,
    const compiler::parse::Type& srcType, const compiler::parse::Type& dstType, bool nullCheck)
{
    if ((ptr == nullptr) || (!canAdjustStructPtr(srcType, dstType))) {
        return ptr;
    }
    const compiler::parse::StructDecl* srcSd = findStructDecl(tu_, srcType.structName);
    if (srcSd == nullptr) {
        return ptr;
    }
    size_t vbIdx           = 0u;
    uint64_t subOffsetInVb = 0u;
    if (findVirtualBaseMatch(tu_, srcSd, dstType.structName, vbIdx, subOffsetInVb)) {
        const uint32_t ptrSlot = declareLocal("__vptr_adj_" + std::to_string(func_.localTypes.size()), dstType);
        auto decl              = std::make_unique<HIRVarDeclStmt>();
        decl->localIndex       = ptrSlot;
        decl->type             = compiler::parse::TypeKind::Int64;
        decl->richType         = dstType;
        decl->initializer      = std::move(ptr);
        auto seq               = std::make_unique<HIRSeqExpr>();
        seq->type              = compiler::parse::TypeKind::Int64;
        seq->richType          = dstType;
        seq->stmts.push_back(std::move(decl));
        std::unique_ptr<HIRExpr> adjusted = buildVbaseAdjustedExpr(ptrSlot, dstType, vbIdx, subOffsetInVb);
        if (!nullCheck) {
            seq->result = std::move(adjusted);
            return seq;
        }
        auto tern       = std::make_unique<HIRTernaryExpr>();
        tern->type      = compiler::parse::TypeKind::Int64;
        tern->richType  = dstType;
        tern->condition = makeLocalSlotRef(ptrSlot, dstType);
        tern->thenExpr  = std::move(adjusted);
        tern->elseExpr  = makeClassTypedIntConst(0, makeClassU64Type());
        seq->result     = std::move(tern);
        return seq;
    }
    for (const compiler::parse::BaseSubobjectInfo& sub : srcSd->baseSubobjects) {
        if (sub.baseQualifiedName == dstType.structName) {
            return adjustPtrStatic(std::move(ptr), static_cast<int64_t>(sub.offsetBytes), nullCheck);
        }
    }
    return ptr;
}

std::unique_ptr<HIRExpr> LoweringState::makeElemPtr(uint32_t slotIdx, uint64_t byteOffset) const
{
    std::unique_ptr<HIRExpr> base = makeAddrOfSlot(slotIdx);
    if (byteOffset == 0u) {
        return base;
    }
    const compiler::parse::Type u64T = makeClassU64Type();
    return makeBinaryI64(compiler::parse::BinaryOp::Add, std::move(base),
        makeClassTypedIntConst(static_cast<int64_t>(byteOffset), u64T), u64T);
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
