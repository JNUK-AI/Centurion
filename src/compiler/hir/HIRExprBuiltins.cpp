/**
 * @file HIRExprBuiltins.cpp
 * @brief Compiler intrinsic and atomic builtin call lowering.
 */
#include "HIRExprInternal.hpp"
#include <type_traits>

/// @cond INTERNAL
namespace compiler::hir {
namespace detail {
namespace {

std::unique_ptr<HIRExpr> tryLowerCallSimpleBuiltins(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    if (targetName == "__functional_cast") {
        return lowerFunctionalCastBuiltin(ctx, call);
    }
    if ((targetName == "__centurion_coro_call") && (call->args.size() == 2u)) {
        std::unique_ptr<HIRCallIndirectExpr> icall = std::make_unique<HIRCallIndirectExpr>();
        icall->type                                = compiler::parse::TypeKind::Void;
        icall->richType                            = exprVoidType();
        icall->calleeAddr                          = ctx.self->lowerExpr(call->args[0]);
        icall->args.push_back(ctx.self->lowerExpr(call->args[1]));
        return icall;
    }
    if ((targetName == "__builtin_coro_promise") && (call->args.size() == 3u)) {
        return lowerCoroPromiseBuiltin(ctx, call);
    }
    if ((targetName == "__builtin_coro_done") && (call->args.size() == 1u)) {
        return lowerCoroDoneBuiltin(ctx, call);
    }
    if (((targetName == "__builtin_coro_resume") || (targetName == "__builtin_coro_destroy"))
        && (call->args.size() == 1u)) {
        return lowerCoroResumeOrDestroyBuiltin(ctx, call, targetName == "__builtin_coro_destroy");
    }
    return nullptr;
}

std::unique_ptr<HIRExpr> makeBuiltinFloatConst(double value, bool isF32)
{
    std::unique_ptr<HIRFloatConst> fc = std::make_unique<HIRFloatConst>();
    fc->type                          = isF32 ? compiler::parse::TypeKind::Float32 : compiler::parse::TypeKind::Float64;
    fc->richType                      = compiler::parse::Type::fromTypeKind(fc->type);
    fc->value                         = value;
    fc->isFloat32                     = isF32;
    return fc;
}

std::unique_ptr<HIRExpr> tryLowerCallSourceLocBuiltins(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    if ((targetName == "__builtin_constant_p") && (call->args.size() == 1u)) {
        return exprIntConst(static_cast<int64_t>(call->builtinIntValue), exprI32Type());
    }
    if ((targetName == "__builtin_source_location") && call->args.empty()) {
        return exprIntConst(0, call->richType);
    }
    if (targetName == "__builtin_is_constant_evaluated") {
        return exprIntConst(0, exprBoolType());
    }
    if (((targetName == "__builtin_LINE") || (targetName == "__builtin_COLUMN")) && call->args.empty()) {
        return exprIntConst(static_cast<int64_t>(call->builtinIntValue), call->richType);
    }
    if (((targetName == "__builtin_FILE") || (targetName == "__builtin_FUNCTION")) && call->args.empty()) {
        compiler::parse::StringLiteralExpr tmpStr;
        tmpStr.location     = call->location;
        tmpStr.value        = call->builtinStringValue;
        tmpStr.richType     = call->richType;
        tmpStr.inferredType = call->inferredType;
        return ctx.self->lowerExpr(&tmpStr);
    }
    return nullptr;
}

bool isInfBuiltinName(const std::string& targetName)
{
    const bool isDblInf
        = (targetName == "__builtin_huge_val") || (targetName == "__builtin_inf") || (targetName == "__builtin_infl");
    const bool isExtInf = (targetName == "__builtin_huge_vall") || (targetName == "__builtin_huge_valf")
        || (targetName == "__builtin_inff");
    return isDblInf || isExtInf;
}

std::unique_ptr<HIRExpr> tryLowerCallConstBuiltins(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    const bool isNoop = (targetName == "__pseudo_dtor") || (targetName == "__builtin_unreachable")
        || (targetName == "__builtin_assume");
    if (isNoop) {
        return exprIntConst(0, exprVoidType());
    }
    if (isInfBuiltinName(targetName)) {
        const bool isF32 = (targetName == "__builtin_huge_valf") || (targetName == "__builtin_inff");
        return makeBuiltinFloatConst(std::numeric_limits<double>::infinity(), isF32);
    }
    const bool isNan
        = (targetName == "__builtin_nan") || (targetName == "__builtin_nanl") || (targetName == "__builtin_nanf");
    if (isNan) {
        return makeBuiltinFloatConst(std::numeric_limits<double>::quiet_NaN(), targetName == "__builtin_nanf");
    }
    if ((targetName == "__builtin_launder") && (call->args.size() == 1u)) {
        return ctx.self->lowerExpr(call->args[0]);
    }
    return tryLowerCallSourceLocBuiltins(ctx, call, targetName);
}

std::unique_ptr<HIRExpr> emitExprFloatToBits(
    ExprCtx& ctx, const compiler::parse::Expr* fExpr, bool isF32, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    const compiler::parse::Type fpT = compiler::parse::Type::fromTypeKind(
        isF32 ? compiler::parse::TypeKind::Float32 : compiler::parse::TypeKind::Float64);
    const compiler::parse::Type bitT
        = makeExprPrimType(isF32 ? compiler::parse::BaseTypeKind::UInt32 : compiler::parse::BaseTypeKind::UInt64);
    const uint64_t width = isF32 ? 4u : 8u;
    const uint32_t slot  = declareExprTemp(ctx, "__fpbits_", bitT);
    if (ctx.func->localSizes[slot] < width) {
        ctx.func->localSizes[slot] = width;
    }
    stmts.push_back(exprVarDecl(slot, bitT));
    stmts.push_back(exprStmt(exprStoreMem(exprAddrOfLocal(slot),
        ctx.self->wrapImplicitCast(ctx.self->lowerExpr(fExpr), fpT), exprVoidType(), static_cast<uint8_t>(width))));
    return exprLoadMem(exprAddrOfLocal(slot), bitT, static_cast<uint8_t>(width), false);
}

std::unique_ptr<HIRExpr> emitExprBitsToFloat(
    ExprCtx& ctx, std::unique_ptr<HIRExpr> bitsExpr, bool isF32, std::vector<std::unique_ptr<HIRStmt>>& stmts)
{
    const compiler::parse::Type fpT = compiler::parse::Type::fromTypeKind(
        isF32 ? compiler::parse::TypeKind::Float32 : compiler::parse::TypeKind::Float64);
    const compiler::parse::Type bitT
        = makeExprPrimType(isF32 ? compiler::parse::BaseTypeKind::UInt32 : compiler::parse::BaseTypeKind::UInt64);
    const uint64_t width = isF32 ? 4u : 8u;
    const uint32_t slot  = declareExprTemp(ctx, "__bitsfp_", bitT);
    if (ctx.func->localSizes[slot] < width) {
        ctx.func->localSizes[slot] = width;
    }
    stmts.push_back(exprVarDecl(slot, bitT, ctx.self->wrapImplicitCast(std::move(bitsExpr), bitT)));
    return exprLoadMem(exprAddrOfLocal(slot), fpT, static_cast<uint8_t>(width), false);
}

std::unique_ptr<HIRExpr> tryLowerCallComplexBuiltins(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    const bool isReal
        = (targetName == "__builtin_creal") || (targetName == "__builtin_crealf") || (targetName == "__builtin_creall");
    if (isReal && (call->args.size() == 1u)) {
        return ctx.self->wrapImplicitCast(ctx.self->lowerExpr(call->args[0]), call->richType);
    }
    const bool isImag
        = (targetName == "__builtin_cimag") || (targetName == "__builtin_cimagf") || (targetName == "__builtin_cimagl");
    if (isImag && (call->args.size() == 1u)) {
        std::unique_ptr<HIRFloatConst> fc = std::make_unique<HIRFloatConst>();
        fc->type                          = call->inferredType;
        fc->richType                      = call->richType;
        fc->value                         = 0.0;
        fc->isFloat32                     = (call->richType.base == compiler::parse::BaseTypeKind::Float32);
        return fc;
    }
    return nullptr;
}

std::unique_ptr<HIRExpr> tryLowerCallFloatBuiltins(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    if ((targetName == "__builtin_isnan") && (call->args.size() == 1u)) {
        return exprBinary(compiler::parse::BinaryOp::Ne, ctx.self->lowerExpr(call->args[0]),
            ctx.self->lowerExpr(call->args[0]), exprI32Type());
    }
    if ((targetName == "__builtin_isfinite") && (call->args.size() == 1u)) {
        std::unique_ptr<HIRExpr> diff = exprBinary(compiler::parse::BinaryOp::Sub, ctx.self->lowerExpr(call->args[0]),
            ctx.self->lowerExpr(call->args[0]), call->args[0]->richType);
        std::unique_ptr<HIRFloatConst> z = std::make_unique<HIRFloatConst>();
        z->type                          = diff->type;
        z->richType                      = diff->richType;
        z->value                         = 0.0;
        z->isFloat32                     = (diff->richType.base == compiler::parse::BaseTypeKind::Float32);
        return exprBinary(compiler::parse::BinaryOp::Eq, std::move(diff), std::move(z), exprI32Type());
    }
    if ((targetName == "__builtin_addressof") && (call->args.size() == 1u)) {
        compiler::parse::UnaryExpr tmpAddr;
        tmpAddr.location     = call->location;
        tmpAddr.op           = compiler::parse::UnaryOp::AddressOf;
        tmpAddr.operand      = call->args[0];
        tmpAddr.resolvedDecl = nullptr;
        tmpAddr.richType     = call->richType;
        tmpAddr.inferredType = call->inferredType;
        return ctx.self->lowerExpr(&tmpAddr);
    }
    return tryLowerCallComplexBuiltins(ctx, call, targetName);
}

std::unique_ptr<HIRExpr> lowerCallFabsBuiltin(ExprCtx& ctx, const compiler::parse::CallExpr* call, bool isF32)
{
    const compiler::parse::Type bitT
        = makeExprPrimType(isF32 ? compiler::parse::BaseTypeKind::UInt32 : compiler::parse::BaseTypeKind::UInt64);
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = isF32 ? compiler::parse::TypeKind::Float32 : compiler::parse::TypeKind::Float64;
    seq->richType                   = compiler::parse::Type::fromTypeKind(seq->type);
    std::unique_ptr<HIRExpr> bits   = emitExprFloatToBits(ctx, call->args[0], isF32, seq->stmts);
    const int64_t mask              = isF32 ? 0x7FFFFFFFLL : 0x7FFFFFFFFFFFFFFFLL;
    std::unique_ptr<HIRExpr> masked
        = exprBinary(compiler::parse::BinaryOp::BitAnd, std::move(bits), exprIntConst(mask, bitT), bitT);
    seq->result = emitExprBitsToFloat(ctx, std::move(masked), isF32, seq->stmts);
    return seq;
}

std::unique_ptr<HIRExpr> lowerCallCopysignBuiltin(ExprCtx& ctx, const compiler::parse::CallExpr* call, bool isF32)
{
    const compiler::parse::Type bitT
        = makeExprPrimType(isF32 ? compiler::parse::BaseTypeKind::UInt32 : compiler::parse::BaseTypeKind::UInt64);
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = isF32 ? compiler::parse::TypeKind::Float32 : compiler::parse::TypeKind::Float64;
    seq->richType                   = compiler::parse::Type::fromTypeKind(seq->type);
    std::unique_ptr<HIRExpr> xBits  = emitExprFloatToBits(ctx, call->args[0], isF32, seq->stmts);
    std::unique_ptr<HIRExpr> yBits  = emitExprFloatToBits(ctx, call->args[1], isF32, seq->stmts);
    const int64_t f32Sgn            = static_cast<int64_t>(0x80000000ULL);
    const int64_t f64Sgn            = static_cast<int64_t>(0x8000000000000000ULL);
    const int64_t magMask           = isF32 ? 0x7FFFFFFFLL : 0x7FFFFFFFFFFFFFFFLL;
    const int64_t sgnMask           = isF32 ? f32Sgn : f64Sgn;
    std::unique_ptr<HIRExpr> mag
        = exprBinary(compiler::parse::BinaryOp::BitAnd, std::move(xBits), exprIntConst(magMask, bitT), bitT);
    std::unique_ptr<HIRExpr> sgn
        = exprBinary(compiler::parse::BinaryOp::BitAnd, std::move(yBits), exprIntConst(sgnMask, bitT), bitT);
    seq->result = emitExprBitsToFloat(
        ctx, exprBinary(compiler::parse::BinaryOp::BitOr, std::move(mag), std::move(sgn), bitT), isF32, seq->stmts);
    return seq;
}

std::unique_ptr<HIRExpr> tryLowerCallFpBitBuiltins(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    const bool isFabs
        = (targetName == "__builtin_fabs") || (targetName == "__builtin_fabsf") || (targetName == "__builtin_fabsl");
    if (isFabs && (call->args.size() == 1u)) {
        return lowerCallFabsBuiltin(ctx, call, targetName == "__builtin_fabsf");
    }
    const bool isCopysign = (targetName == "__builtin_copysign") || (targetName == "__builtin_copysignf")
        || (targetName == "__builtin_copysignl");
    if (isCopysign && (call->args.size() == 2u)) {
        return lowerCallCopysignBuiltin(ctx, call, targetName == "__builtin_copysignf");
    }
    return nullptr;
}

bool isFpClassBuiltin(const std::string& targetName, bool& outIsSign, bool& outIsInf)
{
    outIsSign = (targetName == "__builtin_signbit") || (targetName == "__builtin_signbitf")
        || (targetName == "__builtin_signbitl");
    outIsInf
        = (targetName == "__builtin_isinf") || (targetName == "__builtin_isinff") || (targetName == "__builtin_isinfl");
    const bool isNorm = (targetName == "__builtin_isnormal") || (targetName == "__builtin_isnormalf")
        || (targetName == "__builtin_isnormall");
    return outIsSign || outIsInf || isNorm;
}

std::unique_ptr<HIRExpr> emitFpIsNormalResult(
    ExprCtx& ctx, HIRSeqExpr& seq, std::unique_ptr<HIRExpr> bits, const compiler::parse::Type& bitT, int64_t infBits)
{
    const uint32_t expSlot = declareExprTemp(ctx, "__expbits_", bitT);
    seq.stmts.push_back(exprVarDecl(expSlot, bitT,
        exprBinary(compiler::parse::BinaryOp::BitAnd, std::move(bits), exprIntConst(infBits, bitT), bitT)));
    std::unique_ptr<HIRExpr> nz
        = exprBinary(compiler::parse::BinaryOp::Ne, exprLocalRef(expSlot, bitT), exprIntConst(0, bitT), exprBoolType());
    std::unique_ptr<HIRExpr> ni = exprBinary(
        compiler::parse::BinaryOp::Ne, exprLocalRef(expSlot, bitT), exprIntConst(infBits, bitT), exprBoolType());
    return ctx.self->wrapImplicitCast(
        exprBinary(compiler::parse::BinaryOp::BitAnd, std::move(nz), std::move(ni), exprBoolType()), exprI32Type());
}

std::unique_ptr<HIRExpr> tryLowerCallFpClassBuiltins(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    bool isSign = false;
    bool isInf  = false;
    if (!isFpClassBuiltin(targetName, isSign, isInf) || (call->args.size() != 1u)) {
        return nullptr;
    }
    const bool isNonF32Suffix = targetName.ends_with('t') || targetName.ends_with('l');
    const bool argIsF32       = call->args[0]->richType.base == compiler::parse::BaseTypeKind::Float32;
    const bool isF32          = targetName.ends_with('f') || (!isNonF32Suffix && argIsF32);
    const compiler::parse::Type bitT
        = makeExprPrimType(isF32 ? compiler::parse::BaseTypeKind::UInt32 : compiler::parse::BaseTypeKind::UInt64);
    const compiler::parse::Type i32T = exprI32Type();
    std::unique_ptr<HIRSeqExpr> seq  = std::make_unique<HIRSeqExpr>();
    seq->type                        = compiler::parse::TypeKind::Int32;
    seq->richType                    = i32T;
    std::unique_ptr<HIRExpr> bits    = emitExprFloatToBits(ctx, call->args[0], isF32, seq->stmts);
    if (isSign) {
        std::unique_ptr<HIRExpr> sh
            = exprBinary(compiler::parse::BinaryOp::Shr, std::move(bits), exprIntConst(isF32 ? 31 : 63, bitT), bitT);
        seq->result = ctx.self->wrapImplicitCast(
            exprBinary(compiler::parse::BinaryOp::BitAnd, std::move(sh), exprIntConst(1, bitT), bitT), i32T);
        return seq;
    }
    const int64_t infBits = isF32 ? 0x7F800000LL : 0x7FF0000000000000LL;
    if (isInf) {
        const int64_t magMask = isF32 ? 0x7FFFFFFFLL : 0x7FFFFFFFFFFFFFFFLL;
        std::unique_ptr<HIRExpr> mag
            = exprBinary(compiler::parse::BinaryOp::BitAnd, std::move(bits), exprIntConst(magMask, bitT), bitT);
        seq->result = ctx.self->wrapImplicitCast(
            exprBinary(compiler::parse::BinaryOp::Eq, std::move(mag), exprIntConst(infBits, bitT), exprBoolType()),
            i32T);
        return seq;
    }
    seq->result = emitFpIsNormalResult(ctx, *seq, std::move(bits), bitT, infBits);
    return seq;
}

std::unique_ptr<HIRExpr> lowerCallBswap(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    const uint64_t bits = (targetName == "__builtin_bswap16") ? 16u : ((targetName == "__builtin_bswap32") ? 32u : 64u);
    const compiler::parse::BaseTypeKind bk = (bits == 16u)
        ? compiler::parse::BaseTypeKind::UInt16
        : ((bits == 32u) ? compiler::parse::BaseTypeKind::UInt32 : compiler::parse::BaseTypeKind::UInt64);
    const compiler::parse::Type uT         = makeExprPrimType(bk);
    const compiler::parse::Type u64T       = exprU64Type();
    const uint32_t xSlot                   = declareExprTemp(ctx, "__bswap_", u64T);
    std::unique_ptr<HIRSeqExpr> seq        = std::make_unique<HIRSeqExpr>();
    seq->type                              = uT.toTypeKind();
    seq->richType                          = uT;
    seq->stmts.push_back(
        exprVarDecl(xSlot, u64T, ctx.self->wrapImplicitCast(ctx.self->lowerExpr(call->args[0]), u64T)));
    std::unique_ptr<HIRExpr> acc;
    const uint64_t nBytes = bits / 8u;
    for (uint64_t byteIdx = 0u; byteIdx < nBytes; ++byteIdx) {
        std::unique_ptr<HIRExpr> shifted = exprBinary(compiler::parse::BinaryOp::Shr, exprLocalRef(xSlot, u64T),
            exprIntConst(static_cast<int64_t>(byteIdx * 8u), u64T), u64T);
        std::unique_ptr<HIRExpr> masked
            = exprBinary(compiler::parse::BinaryOp::BitAnd, std::move(shifted), exprIntConst(0xFF, u64T), u64T);
        std::unique_ptr<HIRExpr> placed = exprBinary(compiler::parse::BinaryOp::Shl, std::move(masked),
            exprIntConst(static_cast<int64_t>((nBytes - 1u - byteIdx) * 8u), u64T), u64T);
        if (acc == nullptr) {
            acc = std::move(placed);
        } else {
            acc = exprBinary(compiler::parse::BinaryOp::BitOr, std::move(acc), std::move(placed), u64T);
        }
    }
    seq->result = ctx.self->wrapImplicitCast(std::move(acc), uT);
    return seq;
}

std::unique_ptr<HIRExpr> lowerCallBitCountBuiltin(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    const bool is64     = targetName.ends_with('l');
    const int64_t width = is64 ? 64 : 32;
    const compiler::parse::Type uT
        = makeExprPrimType(is64 ? compiler::parse::BaseTypeKind::UInt64 : compiler::parse::BaseTypeKind::UInt32);
    const compiler::parse::Type i32T  = exprI32Type();
    const compiler::parse::Type boolT = exprBoolType();
    const uint32_t uSlot              = declareExprTemp(ctx, "__bit_u_", uT);
    const uint32_t cSlot              = declareExprTemp(ctx, "__bit_c_", i32T);
    std::unique_ptr<HIRSeqExpr> seq   = std::make_unique<HIRSeqExpr>();
    seq->type                         = compiler::parse::TypeKind::Int32;
    seq->richType                     = i32T;
    seq->stmts.push_back(exprVarDecl(uSlot, uT, ctx.self->wrapImplicitCast(ctx.self->lowerExpr(call->args[0]), uT)));
    seq->stmts.push_back(exprVarDecl(cSlot, i32T, exprIntConst(0, i32T)));
    std::unique_ptr<HIRWhileStmt> wh = std::make_unique<HIRWhileStmt>();
    if (targetName.starts_with("__builtin_ctz") || targetName.starts_with("__builtin_clz")) {
        const bool isCtz = targetName.starts_with("__builtin_ctz");
        const int64_t mask
            = isCtz ? 1 : (is64 ? static_cast<int64_t>(0x8000000000000000ULL) : static_cast<int64_t>(0x80000000U));
        std::unique_ptr<HIRExpr> cLt
            = exprBinary(compiler::parse::BinaryOp::Lt, exprLocalRef(cSlot, i32T), exprIntConst(width, i32T), boolT);
        std::unique_ptr<HIRExpr> bit0 = exprBinary(compiler::parse::BinaryOp::Eq,
            exprBinary(compiler::parse::BinaryOp::BitAnd, exprLocalRef(uSlot, uT), exprIntConst(mask, uT), uT),
            exprIntConst(0, uT), boolT);
        wh->condition = exprBinary(compiler::parse::BinaryOp::BitAnd, std::move(cLt), std::move(bit0), boolT);
        const compiler::parse::BinaryOp shiftOp
            = isCtz ? compiler::parse::BinaryOp::Shr : compiler::parse::BinaryOp::Shl;
        wh->body.push_back(exprStmt(
            exprAssignLocal(uSlot, exprBinary(shiftOp, exprLocalRef(uSlot, uT), exprIntConst(1, uT), uT), uT)));
        wh->body.push_back(exprStmt(exprAssignLocal(cSlot,
            exprBinary(compiler::parse::BinaryOp::Add, exprLocalRef(cSlot, i32T), exprIntConst(1, i32T), i32T), i32T)));
    } else {
        wh->condition = exprBinary(compiler::parse::BinaryOp::Ne, exprLocalRef(uSlot, uT), exprIntConst(0, uT), boolT);
        std::unique_ptr<HIRExpr> bit1 = ctx.self->wrapImplicitCast(
            exprBinary(compiler::parse::BinaryOp::BitAnd, exprLocalRef(uSlot, uT), exprIntConst(1, uT), uT), i32T);
        wh->body.push_back(exprStmt(exprAssignLocal(cSlot,
            exprBinary(compiler::parse::BinaryOp::Add, exprLocalRef(cSlot, i32T), std::move(bit1), i32T), i32T)));
        wh->body.push_back(exprStmt(exprAssignLocal(
            uSlot, exprBinary(compiler::parse::BinaryOp::Shr, exprLocalRef(uSlot, uT), exprIntConst(1, uT), uT), uT)));
    }
    seq->stmts.push_back(std::move(wh));
    seq->result = exprLocalRef(cSlot, i32T);
    return seq;
}

struct AtomicCasSlots {
    uint32_t ptrSlot  = 0u;
    uint32_t valSlot  = 0u;
    uint32_t oldSlot  = 0u;
    uint32_t newSlot  = 0u;
    uint32_t doneSlot = 0u;
    uint64_t sz       = 0u;
    int64_t memOrd    = 5;
};

compiler::parse::BinaryOp resolveAtomicCasBinaryOp(const std::string& targetName)
{
    if (targetName.find("or") != std::string::npos) {
        return (targetName.find("xor") != std::string::npos) ? compiler::parse::BinaryOp::BitXor
                                                             : compiler::parse::BinaryOp::BitOr;
    }
    if (targetName.find("add") != std::string::npos) {
        return compiler::parse::BinaryOp::Add;
    }
    if (targetName.find("sub") != std::string::npos) {
        return compiler::parse::BinaryOp::Sub;
    }
    return compiler::parse::BinaryOp::BitAnd;
}

std::unique_ptr<HIRWhileStmt> makeAtomicCasWhile(const AtomicCasSlots& s, compiler::parse::BinaryOp bop,
    const compiler::parse::Type& ptrT, const compiler::parse::Type& valT)
{
    const compiler::parse::Type boolT     = exprBoolType();
    std::unique_ptr<HIRWhileStmt> wh      = std::make_unique<HIRWhileStmt>();
    std::unique_ptr<HIRUnaryExpr> notDone = std::make_unique<HIRUnaryExpr>();
    notDone->type                         = compiler::parse::TypeKind::Bool;
    notDone->richType                     = boolT;
    notDone->op                           = compiler::parse::UnaryOp::LogicalNot;
    notDone->operand                      = exprLocalRef(s.doneSlot, boolT);
    wh->condition                         = std::move(notDone);
    wh->body.push_back(exprStmt(exprAssignLocal(
        s.newSlot, exprBinary(bop, exprLocalRef(s.oldSlot, valT), exprLocalRef(s.valSlot, valT), valT), valT)));
    std::unique_ptr<HIRAtomicExpr> cas = std::make_unique<HIRAtomicExpr>();
    cas->type                          = compiler::parse::TypeKind::Bool;
    cas->richType                      = boolT;
    cas->op                            = HIRAtomicOp::CompareExchange;
    cas->ptr                           = exprLocalRef(s.ptrSlot, ptrT);
    cas->expectedPtr                   = exprAddrOfLocal(s.oldSlot);
    cas->value                         = exprLocalRef(s.newSlot, valT);
    cas->memoryOrder                   = s.memOrd;
    cas->sizeBytes                     = s.sz;
    wh->body.push_back(exprStmt(exprAssignLocal(s.doneSlot, std::move(cas), boolT)));
    return wh;
}

std::unique_ptr<HIRExpr> lowerCallAtomicCasLoop(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    const bool returnNew                = (targetName.find("_fetch") == (targetName.size() - 6u));
    const compiler::parse::BinaryOp bop = resolveAtomicCasBinaryOp(targetName);
    const compiler::parse::Type ptrT    = call->args[0]->richType;
    const compiler::parse::Type valT    = call->richType;
    const compiler::parse::Type boolT   = exprBoolType();
    AtomicCasSlots s;
    s.sz                            = std::max<uint64_t>(1u, std::min<uint64_t>(8u, valT.scalarSizeBytes()));
    s.memOrd                        = call->args[2]->hasConstValue ? call->args[2]->constValue : 5;
    s.ptrSlot                       = declareExprTemp(ctx, "__at_ptr_", ptrT);
    s.valSlot                       = declareExprTemp(ctx, "__at_val_", valT);
    s.oldSlot                       = declareExprTemp(ctx, "__at_old_", valT);
    s.newSlot                       = declareExprTemp(ctx, "__at_new_", valT);
    s.doneSlot                      = declareExprTemp(ctx, "__at_done_", boolT);
    std::unique_ptr<HIRSeqExpr> seq = std::make_unique<HIRSeqExpr>();
    seq->type                       = call->inferredType;
    seq->richType                   = valT;
    seq->stmts.push_back(exprVarDecl(s.ptrSlot, ptrT, ctx.self->lowerExpr(call->args[0])));
    seq->stmts.push_back(
        exprVarDecl(s.valSlot, valT, ctx.self->wrapImplicitCast(ctx.self->lowerExpr(call->args[1]), valT)));
    std::unique_ptr<HIRAtomicExpr> initLoad = std::make_unique<HIRAtomicExpr>();
    initLoad->type                          = valT.toTypeKind();
    initLoad->richType                      = valT;
    initLoad->op                            = HIRAtomicOp::Load;
    initLoad->ptr                           = exprLocalRef(s.ptrSlot, ptrT);
    initLoad->memoryOrder                   = s.memOrd;
    initLoad->sizeBytes                     = s.sz;
    seq->stmts.push_back(exprVarDecl(s.oldSlot, valT, std::move(initLoad)));
    seq->stmts.push_back(exprVarDecl(s.newSlot, valT, exprIntConst(0, valT)));
    seq->stmts.push_back(exprVarDecl(s.doneSlot, boolT, std::make_unique<HIRBoolConst>()));
    seq->stmts.push_back(makeAtomicCasWhile(s, bop, ptrT, valT));
    seq->result = exprLocalRef(returnNew ? s.newSlot : s.oldSlot, valT);
    return seq;
}

int64_t extractAtomicMemOrder(const compiler::parse::Expr* arg)
{
    const auto* il = dynamic_cast<const compiler::parse::IntLiteralExpr*>(arg);
    if (il != nullptr) {
        return il->value;
    }
    return ((arg != nullptr) && arg->hasConstValue) ? arg->constValue : 5;
}

uint64_t atomicPointeeWidth(const compiler::parse::Expr* ptrArg)
{
    if (ptrArg == nullptr) {
        return 8u;
    }
    compiler::parse::Type pt = ptrArg->richType;
    if (pt.pointerDepth > 0) {
        --pt.pointerDepth;
    }
    const uint64_t sz = pt.scalarSizeBytes();
    return ((sz == 1u) || (sz == 2u) || (sz == 4u) || (sz == 8u)) ? sz : 8u;
}

HIRAtomicOp resolveDirectAtomicRmwOp(const std::string& targetName)
{
    if (targetName == "__atomic_store_n") {
        return HIRAtomicOp::Store;
    }
    if (targetName == "__atomic_exchange_n") {
        return HIRAtomicOp::Exchange;
    }
    return (targetName == "__atomic_fetch_add") ? HIRAtomicOp::FetchAdd : HIRAtomicOp::FetchSub;
}

std::unique_ptr<HIRExpr> lowerCallAtomicDirect(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    std::unique_ptr<HIRAtomicExpr> at = std::make_unique<HIRAtomicExpr>();
    at->type                          = call->inferredType;
    at->richType                      = call->richType;
    if (targetName == "__atomic_thread_fence") {
        at->op          = HIRAtomicOp::Fence;
        at->memoryOrder = extractAtomicMemOrder(call->args[0]);
        at->sizeBytes   = 8u;
        return at;
    }
    at->ptr       = ctx.self->lowerExpr(call->args[0]);
    at->sizeBytes = atomicPointeeWidth(call->args[0]);
    if (targetName == "__atomic_load_n") {
        at->op          = HIRAtomicOp::Load;
        at->memoryOrder = extractAtomicMemOrder(call->args[1]);
    } else if (targetName == "__atomic_compare_exchange_n") {
        at->op          = HIRAtomicOp::CompareExchange;
        at->expectedPtr = ctx.self->lowerExpr(call->args[1]);
        at->value       = ctx.self->lowerExpr(call->args[2]);
        at->memoryOrder = extractAtomicMemOrder(call->args[4]);
    } else {
        at->op          = resolveDirectAtomicRmwOp(targetName);
        at->value       = ctx.self->lowerExpr(call->args[1]);
        at->memoryOrder = extractAtomicMemOrder(call->args[2]);
    }
    return at;
}

bool isAtomicCasBuiltin(const std::string& targetName)
{
    // @satisfies REQ-CPP23-33.5-01-L02
    const bool isFetchFirst = (targetName == "__atomic_fetch_and") || (targetName == "__atomic_fetch_or")
        || (targetName == "__atomic_fetch_xor");
    const bool isOpFirst = (targetName == "__atomic_and_fetch") || (targetName == "__atomic_or_fetch")
        || (targetName == "__atomic_xor_fetch") || (targetName == "__atomic_add_fetch")
        || (targetName == "__atomic_sub_fetch");
    return isFetchFirst || isOpFirst;
}

bool isDirectAtomicBuiltin(const std::string& targetName)
{
    const bool isLoadStore = (targetName == "__atomic_load_n") || (targetName == "__atomic_store_n")
        || (targetName == "__atomic_exchange_n") || (targetName == "__atomic_thread_fence");
    const bool isArithCas = (targetName == "__atomic_fetch_add") || (targetName == "__atomic_fetch_sub")
        || (targetName == "__atomic_compare_exchange_n");
    return isLoadStore || isArithCas;
}

/**
 * @brief Lower generic buffer operations with the existing x86-64 atomic instructions.
 * @satisfies REQ-CPP23-33.5-01-L02
 */
std::unique_ptr<HIRExpr> lowerGenericAtomic(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& name)
{
    const bool compare  = name == "__atomic_compare_exchange";
    const bool exchange = name == "__atomic_exchange";
    const bool load     = name == "__atomic_load";
    auto object         = call->args[0]->richType;
    --object.pointerDepth;
    object.isReference               = false;
    object.canonicalType             = compiler::parse::QualType {};
    const auto width                 = static_cast<uint8_t>(ctx.self->sizeOfType(object));
    const compiler::parse::Type bits = exprU64Type();
    auto at                          = std::make_unique<HIRAtomicExpr>();
    at->richType                     = (load || exchange) ? bits : call->richType;
    at->type                         = at->richType.toTypeKind();
    at->ptr                          = ctx.self->lowerExpr(call->args[0]);
    at->sizeBytes                    = width;
    at->memoryOrder                  = extractAtomicMemOrder(call->args[compare ? 4u : (exchange ? 3u : 2u)]);
    if (!load) {
        at->value = exprLoadMem(ctx.self->lowerExpr(call->args[compare ? 2u : 1u]), bits, width, false);
    }
    if (compare) {
        at->op          = HIRAtomicOp::CompareExchange;
        at->expectedPtr = ctx.self->lowerExpr(call->args[1]);
        return at;
    }
    if (!load && !exchange) {
        at->op = HIRAtomicOp::Store;
        return at;
    }
    at->op = load ? HIRAtomicOp::Load : HIRAtomicOp::Exchange;
    return exprStoreMem(ctx.self->lowerExpr(call->args[load ? 1u : 2u]), std::move(at), bits, width);
}

std::unique_ptr<HIRExpr> tryLowerCallAtomicBuiltins(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    if ((targetName == "__atomic_load") || (targetName == "__atomic_store") || (targetName == "__atomic_exchange")
        || (targetName == "__atomic_compare_exchange")) {
        return lowerGenericAtomic(ctx, call, targetName);
    }
    if (isAtomicCasBuiltin(targetName) && (call->args.size() == 3u)) {
        return lowerCallAtomicCasLoop(ctx, call, targetName);
    }
    return isDirectAtomicBuiltin(targetName) ? lowerCallAtomicDirect(ctx, call, targetName) : nullptr;
}

bool isOverflowBuiltin(const std::string& targetName)
{
    return (targetName == "__builtin_add_overflow") || (targetName == "__builtin_sub_overflow")
        || (targetName == "__builtin_mul_overflow");
}

std::unique_ptr<HIRExpr> tryLowerCallBitOrAtomicBuiltins(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    if (isOverflowBuiltin(targetName) && (call->args.size() == 3u)) {
        return lowerCallOverflowBuiltin(ctx, call, targetName);
    }
    const bool isBswap = (targetName == "__builtin_bswap16") || (targetName == "__builtin_bswap32")
        || (targetName == "__builtin_bswap64");
    if (isBswap && (call->args.size() == 1u)) {
        return lowerCallBswap(ctx, call, targetName);
    }
    const bool isBitCount = targetName.starts_with("__builtin_ctz") || targetName.starts_with("__builtin_clz")
        || targetName.starts_with("__builtin_popcount");
    if (isBitCount && (call->args.size() == 1u)) {
        return lowerCallBitCountBuiltin(ctx, call, targetName);
    }
    return tryLowerCallAtomicBuiltins(ctx, call, targetName);
}

} // namespace

std::unique_ptr<HIRExpr> tryLowerCallAllBuiltins(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName)
{
    if (ctx.abi->noBuiltin() && !targetName.starts_with("__")) {
        return nullptr;
    }
    if ((targetName == "__centurion_fp_call") && (call->calleeExpr != nullptr)) {
        return lowerCallIndirectFp(ctx, call);
    }
    std::unique_ptr<HIRExpr> res = tryLowerCallSimpleBuiltins(ctx, call, targetName);
    if (res != nullptr) {
        return res;
    }
    res = tryLowerCallConstBuiltins(ctx, call, targetName);
    if (res != nullptr) {
        return res;
    }
    res = tryLowerCallFloatBuiltins(ctx, call, targetName);
    if (res != nullptr) {
        return res;
    }
    res = tryLowerCallFpBitBuiltins(ctx, call, targetName);
    if (res != nullptr) {
        return res;
    }
    res = tryLowerCallFpClassBuiltins(ctx, call, targetName);
    if (res != nullptr) {
        return res;
    }
    return tryLowerCallBitOrAtomicBuiltins(ctx, call, targetName);
}

} // namespace detail

} // namespace compiler::hir
/// @endcond
