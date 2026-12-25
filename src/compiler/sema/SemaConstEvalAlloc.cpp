/**
 * @file SemaConstEvalAlloc.cpp
 * @brief ConstEvalVM new/delete allocation and expression dispatch.
 */

#include "SemaConstEvalInternal.hpp"

namespace compiler::sema {

using detail::asConstNode;
using detail::asMutNode;
using detail::evalIntLiteral;
using detail::findSingleArgCtor;

/// @cond INTERNAL

bool ConstEvalVM::constructStructAt(const StructCtorTarget& target, const std::vector<compiler::parse::Expr*>& args,
    const ConstEvalLValue& targetLV, EvalFrame& frame)
{
    if (target.ctorDecl != nullptr) {
        return evalCtor(target.ctorDecl, targetLV, args, frame, false);
    }
    if (!args.empty()) {
        APValue aggVal;
        return applyAggregateInit(target.sd, *target.allocT, args, frame, aggVal) && writeLValue(targetLV, aggVal);
    }
    compiler::parse::FunctionDecl* defCtor = findDefaultCtor(target.sd);
    return (defCtor == nullptr) || evalCtor(defCtor, targetLV, {}, frame, false);
}

bool ConstEvalVM::evalPlacementNew(
    const compiler::parse::NewExpr* ne, const compiler::parse::Type& allocT, EvalFrame& frame, APValue& outValue)
{
    APValue ptrV;
    if (!evalExpr(ne->placementAddr, frame, ptrV) || (ptrV.kind != APValueKind::Pointer) || ptrV.isFunctionPtr
        || (ptrV.objectId == 0)) {
        return false;
    }
    const ConstEvalLValue targetLV { ptrV.objectId, ptrV.path, false };
    if (allocT.base != compiler::parse::BaseTypeKind::Struct) {
        APValue item = initDefaultValue(allocT, !ne->args.empty());
        if (!ne->args.empty() && (!evalExpr(ne->args[0], frame, item) || !convertAPValue(item, allocT, item))) {
            return false;
        }
        if (!writeLValue(targetLV, item)) {
            return false;
        }
    } else {
        if (!writeLValue(targetLV, initDefaultValue(allocT, false))) {
            return false;
        }
        const StructCtorTarget target { findStruct(allocT.structName), ne->resolvedCtorDecl, &allocT };
        if (!constructStructAt(target, ne->args, targetLV, frame)) {
            return false;
        }
    }
    outValue = APValue::makePointer(ptrV.objectId, ptrV.path, ne->richType);
    return true;
}

bool ConstEvalVM::evalNewArrayStructElem(
    const compiler::parse::Type& allocT, compiler::parse::Expr* initExpr, EvalFrame& frame, APValue& outItem)
{
    const compiler::parse::StructDecl* allocSd = findStruct(allocT.structName);
    AllocFlags tmpFlags;
    tmpFlags.frameDepth   = frame.depth;
    const uint64_t tmpOid = allocateObject(initDefaultValue(allocT, false), allocT, tmpFlags);
    const ConstEvalLValue tmpLV { tmpOid, {}, false };
    bool ok            = false;
    const auto* elemIl = dynamic_cast<const compiler::parse::InitListExpr*>(initExpr);
    const bool isCopy  = (initExpr->richType.base == compiler::parse::BaseTypeKind::Struct)
        && !initExpr->richType.isPointer() && (initExpr->richType.structName == allocT.structName);
    if (elemIl != nullptr) {
        ok = applyAggregateInit(allocSd, allocT, elemIl->elements, frame, objects_[tmpOid].value);
    } else if (isCopy) {
        APValue copyV;
        ok = evalExpr(initExpr, frame, copyV);
        if (ok) {
            objects_[tmpOid].value = std::move(copyV);
        }
    } else {
        compiler::parse::FunctionDecl* elemCtor = findSingleArgCtor(allocSd);
        ok = (elemCtor != nullptr) ? evalCtor(elemCtor, tmpLV, { initExpr }, frame, false)
                                   : applyAggregateInit(allocSd, allocT, { initExpr }, frame, objects_[tmpOid].value);
    }
    if (ok) {
        outItem = std::move(objects_[tmpOid].value);
    }
    objects_[tmpOid].isAlive = false;
    return ok;
}

bool ConstEvalVM::evalNewArrayDefaultElem(
    const compiler::parse::Type& allocT, bool doZero, EvalFrame& frame, APValue& outItem)
{
    outItem = initDefaultValue(allocT, doZero);
    if (allocT.base != compiler::parse::BaseTypeKind::Struct) {
        return true;
    }
    compiler::parse::FunctionDecl* defCtor = findDefaultCtor(findStruct(allocT.structName));
    if (defCtor == nullptr) {
        return true;
    }
    AllocFlags tmpFlags;
    tmpFlags.frameDepth   = frame.depth;
    const uint64_t tmpOid = allocateObject(outItem, allocT, tmpFlags);
    const ConstEvalLValue tmpLV { tmpOid, {}, false };
    const bool ok = evalCtor(defCtor, tmpLV, {}, frame, false);
    if (ok) {
        outItem = objects_[tmpOid].value;
    }
    objects_[tmpOid].isAlive = false;
    return ok;
}

bool ConstEvalVM::evalNewArrayElements(const NewArrayCtx& ctx, std::vector<APValue>& elems, EvalFrame& frame)
{
    const compiler::parse::Type& allocT = *ctx.allocT;
    const bool zeroDefault              = ctx.ne->hasValueInit || !ctx.initExprs->empty();
    elems.reserve(ctx.count);
    for (uint64_t i = 0; i < ctx.count; ++i) {
        APValue item;
        bool ok = false;
        if (i < ctx.initExprs->size()) {
            compiler::parse::Expr* initExpr = (*ctx.initExprs)[i];
            ok                              = (allocT.base != compiler::parse::BaseTypeKind::Struct)
                                             ? (evalExpr(initExpr, frame, item) && convertAPValue(item, allocT, item))
                                             : evalNewArrayStructElem(allocT, initExpr, frame, item);
        } else {
            ok = evalNewArrayDefaultElem(allocT, zeroDefault, frame, item);
        }
        if (!ok) {
            return false;
        }
        elems.push_back(std::move(item));
    }
    return true;
}

bool ConstEvalVM::evalNewArray(
    const compiler::parse::NewExpr* ne, const compiler::parse::Type& allocT, EvalFrame& frame, APValue& outValue)
{
    APValue countV;
    if (!evalExpr(ne->arrayCount, frame, countV) || (countV.kind != APValueKind::Int) || (countV.intVal < 0)) {
        return false;
    }
    const uint64_t count = static_cast<uint64_t>(countV.intVal);
    if (count > 65536ULL) {
        return false;
    }
    const compiler::parse::InitListExpr* singleIl
        = (ne->args.size() == 1u) ? asConstNode<compiler::parse::InitListExpr>(ne->args[0]) : nullptr;
    const std::vector<compiler::parse::Expr*>& initExprs = (singleIl != nullptr) ? singleIl->elements : ne->args;
    if (initExprs.size() > count) {
        return false;
    }
    std::vector<APValue> elems;
    const NewArrayCtx ctx { ne, &allocT, &initExprs, count };
    if (!evalNewArrayElements(ctx, elems, frame)) {
        return false;
    }
    compiler::parse::Type arrT = allocT;
    arrT.arrayLength           = count;
    AllocFlags flags;
    flags.isHeap          = true;
    flags.isArr           = true;
    flags.frameDepth      = frame.depth;
    const uint64_t heapId = allocateObject(APValue::makeArray(std::move(elems), arrT), arrT, flags);

    outValue = APValue::makePointer(heapId, { SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" } }, ne->richType);
    return true;
}

bool ConstEvalVM::evalNewScalar(
    const compiler::parse::NewExpr* ne, const compiler::parse::Type& allocT, EvalFrame& frame, APValue& outValue)
{
    APValue item = initDefaultValue(allocT, ne->hasValueInit || !ne->args.empty());
    if (!ne->args.empty() && (allocT.base != compiler::parse::BaseTypeKind::Struct)) {
        if (!evalExpr(ne->args[0], frame, item) || !convertAPValue(item, allocT, item)) {
            return false;
        }
    }
    AllocFlags flags;
    flags.isHeap          = true;
    flags.frameDepth      = frame.depth;
    const uint64_t heapId = allocateObject(std::move(item), allocT, flags);
    if (allocT.base == compiler::parse::BaseTypeKind::Struct) {
        const ConstEvalLValue heapLV { heapId, {}, false };
        const StructCtorTarget target { findStruct(allocT.structName), ne->resolvedCtorDecl, &allocT };
        if (!constructStructAt(target, ne->args, heapLV, frame)) {
            return false;
        }
    }
    outValue = APValue::makePointer(heapId, {}, ne->richType);
    return true;
}

bool ConstEvalVM::evalNewExpr(const compiler::parse::NewExpr* ne, EvalFrame& frame, APValue& outValue)
{
    const compiler::parse::Type allocT = sema_.resolveType(ne->allocType, sema_.activeNamespaces_);
    if ((ne->placementAddr != nullptr) && !ne->isArray) {
        return evalPlacementNew(ne, allocT, frame, outValue);
    }
    if (ne->isArray) {
        return evalNewArray(ne, allocT, frame, outValue);
    }
    return evalNewScalar(ne, allocT, frame, outValue);
}

bool ConstEvalVM::isValidDeleteTarget(const APValue& ptrV, bool isArrayDelete) const
{
    if (ptrV.objectId >= objects_.size()) {
        return false;
    }
    const ConstEvalObject& obj = objects_[ptrV.objectId];
    if (!obj.isHeapAllocated || !obj.isAlive || (obj.isArrayAllocation != isArrayDelete)) {
        return false;
    }
    if (!isArrayDelete) {
        return ptrV.path.empty();
    }
    return (ptrV.path.size() == 1) && (ptrV.path[0].kind == SubobjectStepKind::ArrayIndex) && (ptrV.path[0].index == 0);
}

bool ConstEvalVM::evalDeleteExpr(const compiler::parse::DeleteExpr* de, EvalFrame& frame, APValue& outValue)
{
    APValue ptrV;
    if (!evalExpr(de->operand, frame, ptrV) || (ptrV.kind != APValueKind::Pointer) || ptrV.isFunctionPtr) {
        return false;
    }
    if (ptrV.objectId == 0) {
        outValue = APValue::makeVoid();
        return true;
    }
    if (!isValidDeleteTarget(ptrV, de->isArray) || !destroyObject(ptrV.objectId, frame)) {
        return false;
    }
    outValue = APValue::makeVoid();
    return true;
}

bool ConstEvalVM::tryEvalLiteralOrRef(compiler::parse::Expr* expr, EvalFrame& frame, APValue& outValue, bool& handled)
{
    handled                                   = true;
    const compiler::parse::IntLiteralExpr* il = asConstNode<compiler::parse::IntLiteralExpr>(expr);
    if (il != nullptr) {
        return evalIntLiteral(il, outValue);
    }
    const compiler::parse::FloatLiteralExpr* fl = asConstNode<compiler::parse::FloatLiteralExpr>(expr);
    if (fl != nullptr) {
        compiler::parse::Type ty = fl->richType.isFloatingPoint()
            ? fl->richType
            : compiler::parse::Type::fromTypeKind(
                  fl->isFloat32 ? compiler::parse::TypeKind::Float32 : compiler::parse::TypeKind::Float64);
        outValue                 = APValue::makeFloat(fl->value, fl->isFloat32, ty);
        return true;
    }
    const compiler::parse::BoolLiteralExpr* bl = asConstNode<compiler::parse::BoolLiteralExpr>(expr);
    if (bl != nullptr) {
        outValue = APValue::makeBool(bl->value);
        return true;
    }
    if (asConstNode<compiler::parse::NullLiteralExpr>(expr) != nullptr) {
        compiler::parse::Type nt;
        nt.base  = compiler::parse::BaseTypeKind::NullPtr;
        outValue = APValue::makeNullPtr(nt);
        return true;
    }
    const compiler::parse::StringLiteralExpr* sl = asConstNode<compiler::parse::StringLiteralExpr>(expr);
    if (sl != nullptr) {
        return evalStringLiteral(sl, outValue);
    }
    const compiler::parse::ThisExpr* th = asConstNode<compiler::parse::ThisExpr>(expr);
    if (th != nullptr) {
        return evalThisExpr(th, frame, outValue);
    }
    const compiler::parse::DeclRefExpr* ref = asConstNode<compiler::parse::DeclRefExpr>(expr);
    if (ref != nullptr) {
        return evalDeclRefExpr(ref, frame, outValue);
    }
    compiler::parse::QualifiedRefExpr* qref = asMutNode<compiler::parse::QualifiedRefExpr>(expr);
    if (qref != nullptr) {
        return evalQualifiedRefExpr(qref, outValue);
    }
    handled = false;
    return false;
}

bool ConstEvalVM::tryEvalTypeQueryExpr(const compiler::parse::Expr* expr, APValue& outValue, bool& handled) const
{
    handled                               = true;
    const compiler::parse::SizeofExpr* sz = asConstNode<compiler::parse::SizeofExpr>(expr);
    if (sz != nullptr) {
        return evalSizeofExpr(sz, outValue);
    }
    const compiler::parse::NoexceptExpr* nx = asConstNode<compiler::parse::NoexceptExpr>(expr);
    if (nx != nullptr) {
        outValue = APValue::makeBool(nx->evaluatedValue);
        return true;
    }
    const compiler::parse::AlignofExpr* al = asConstNode<compiler::parse::AlignofExpr>(expr);
    if (al != nullptr) {
        return evalAlignofExpr(al, outValue);
    }
    const compiler::parse::TypeTraitExpr* tt = asConstNode<compiler::parse::TypeTraitExpr>(expr);
    if (tt != nullptr) {
        return evalTypeTraitExpr(tt, outValue);
    }
    const compiler::parse::OffsetofExpr* off = asConstNode<compiler::parse::OffsetofExpr>(expr);
    if (off != nullptr) {
        return evalOffsetofExpr(off, outValue);
    }
    const compiler::parse::RequiresExpr* rq = asConstNode<compiler::parse::RequiresExpr>(expr);
    if (rq != nullptr) {
        outValue = APValue::makeBool(rq->cachedResult);
        return true;
    }
    handled = false;
    return false;
}

bool ConstEvalVM::tryEvalMetaOrCast(compiler::parse::Expr* expr, EvalFrame& frame, APValue& outValue, bool& handled)
{
    const bool qOk = tryEvalTypeQueryExpr(expr, outValue, handled);
    if (handled) {
        return qOk;
    }
    handled                                  = true;
    const compiler::parse::AutoDecayExpr* ad = asConstNode<compiler::parse::AutoDecayExpr>(expr);
    if (ad != nullptr) {
        return evalExpr(ad->operand, frame, outValue);
    }
    const compiler::parse::TypeidExpr* ti = asConstNode<compiler::parse::TypeidExpr>(expr);
    if (ti != nullptr) {
        ConstEvalLValue tiLV;
        if (!evalLValue(expr, frame, tiLV)) {
            return false;
        }
        outValue = APValue::makePointer(tiLV.objectId, tiLV.path, ti->richType);
        stampGlobalPointer(outValue);
        return true;
    }
    compiler::parse::DynamicCastExpr* dc = asMutNode<compiler::parse::DynamicCastExpr>(expr);
    if (dc != nullptr) {
        return evalDynamicCastExpr(dc, frame, outValue);
    }
    const compiler::parse::CastExpr* cast = asConstNode<compiler::parse::CastExpr>(expr);
    if (cast != nullptr) {
        return evalCastExpr(cast, frame, outValue);
    }
    handled = false;
    return false;
}

bool ConstEvalVM::tryEvalOpOrAggregate(compiler::parse::Expr* expr, EvalFrame& frame, APValue& outValue, bool& handled)
{
    handled                        = true;
    compiler::parse::UnaryExpr* un = asMutNode<compiler::parse::UnaryExpr>(expr);
    if (un != nullptr) {
        return evalUnaryExpr(un, frame, outValue);
    }
    const compiler::parse::IncDecExpr* inc = asConstNode<compiler::parse::IncDecExpr>(expr);
    if (inc != nullptr) {
        return evalIncDecExpr(inc, frame, outValue);
    }
    const compiler::parse::TernaryExpr* tern = asConstNode<compiler::parse::TernaryExpr>(expr);
    if (tern != nullptr) {
        APValue condVal;
        bool condBool = false;
        if (!evalExpr(tern->condition, frame, condVal) || !condVal.toBool(condBool)) {
            return false;
        }
        return evalExpr(condBool ? tern->thenExpr : tern->elseExpr, frame, outValue);
    }
    compiler::parse::MemberExpr* mem = asMutNode<compiler::parse::MemberExpr>(expr);
    if (mem != nullptr) {
        return evalMemberExpr(mem, frame, outValue);
    }
    compiler::parse::SubscriptExpr* sub = asMutNode<compiler::parse::SubscriptExpr>(expr);
    if (sub != nullptr) {
        return evalSubscriptExpr(sub, frame, outValue);
    }
    const compiler::parse::InitListExpr* il = asConstNode<compiler::parse::InitListExpr>(expr);
    if (il != nullptr) {
        return evalInitListExpr(il, frame, outValue);
    }
    const compiler::parse::LambdaExpr* lam = asConstNode<compiler::parse::LambdaExpr>(expr);
    if (lam != nullptr) {
        return evalLambdaExpr(lam, frame, outValue);
    }
    handled = false;
    return false;
}

bool ConstEvalVM::tryEvalAllocOrCall(compiler::parse::Expr* expr, EvalFrame& frame, APValue& outValue, bool& handled)
{
    handled                            = true;
    const compiler::parse::NewExpr* ne = asConstNode<compiler::parse::NewExpr>(expr);
    if (ne != nullptr) {
        return evalNewExpr(ne, frame, outValue);
    }
    const compiler::parse::DeleteExpr* de = asConstNode<compiler::parse::DeleteExpr>(expr);
    if (de != nullptr) {
        return evalDeleteExpr(de, frame, outValue);
    }
    compiler::parse::CallExpr* call = asMutNode<compiler::parse::CallExpr>(expr);
    if (call != nullptr) {
        ConstEvalLValue dummyLV;
        const CallOutcome outcome { &outValue, &dummyLV };
        if (!evalCallExprNode(call, frame, outcome)) {
            return false;
        }
        const bool isRefRet = call->richType.isReference || call->richType.isRvalueRef;
        return !(isRefRet && (dummyLV.objectId != 0)) || readLValue(dummyLV, outValue);
    }
    compiler::parse::BinaryExpr* bin = asMutNode<compiler::parse::BinaryExpr>(expr);
    if (bin != nullptr) {
        return evalBinaryExpr(bin, frame, outValue);
    }
    handled = false;
    return false;
}

bool ConstEvalVM::evalExpr(compiler::parse::Expr* expr, EvalFrame& frame, APValue& outValue)
{
    if ((expr == nullptr) || !tick()) {
        return false;
    }
    bool handled = false;
    bool ok      = tryEvalLiteralOrRef(expr, frame, outValue, handled);
    if (handled) {
        return ok;
    }
    ok = tryEvalMetaOrCast(expr, frame, outValue, handled);
    if (handled) {
        return ok;
    }
    ok = tryEvalOpOrAggregate(expr, frame, outValue, handled);
    if (handled) {
        return ok;
    }
    ok = tryEvalAllocOrCall(expr, frame, outValue, handled);
    return handled && ok;
}

/// @endcond

} // namespace compiler::sema
