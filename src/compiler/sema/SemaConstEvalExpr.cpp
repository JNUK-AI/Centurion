/**
 * @file SemaConstEvalExpr.cpp
 * @brief ConstEvalVM primary, type-query, cast, unary, member, subscript, and lambda evaluation.
 */

#include "SemaConstEvalInternal.hpp"

namespace compiler::sema {

using detail::buildQualifiedRefName;
using detail::checkedIntArith;
using detail::evalBitCast;
using detail::integerMetrics;
using detail::makeLookupIntAPValue;
using detail::memberLeafName;
using detail::returnsReference;

/// @cond INTERNAL

bool ConstEvalVM::evalStringLiteral(const compiler::parse::StringLiteralExpr* sl, APValue& outValue)
{
    uint64_t oid                                  = 0;
    const decltype((stringLiteralIds_).end()) sit = stringLiteralIds_.find(sl->value);
    if (sit != stringLiteralIds_.end()) {
        oid = sit->second;
    } else {
        compiler::parse::Type charT;
        charT.base                 = compiler::parse::BaseTypeKind::Int8;
        charT.isConst              = true;
        compiler::parse::Type arrT = charT;
        arrT.arrayLength           = sl->value.size() + 1;
        std::vector<APValue> chars;
        chars.reserve(arrT.arrayLength);
        for (char ch : sl->value) {
            chars.push_back(APValue::makeInt(static_cast<int8_t>(static_cast<unsigned char>(ch)), false, 8, charT));
        }
        chars.push_back(APValue::makeInt(0, false, 8, charT));
        AllocFlags flags;
        flags.isConst                = true;
        flags.isGlobal               = true;
        oid                          = allocateObject(APValue::makeArray(std::move(chars), arrT), arrT, flags);
        stringLiteralIds_[sl->value] = oid;
    }
    compiler::parse::Type ptrT;
    ptrT.base           = compiler::parse::BaseTypeKind::Int8;
    ptrT.pointerDepth   = 1;
    ptrT.isPointeeConst = true;

    outValue = APValue::makePointer(oid, { SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" } }, ptrT);
    return true;
}

bool ConstEvalVM::evalThisExpr(const compiler::parse::ThisExpr* expr, const EvalFrame& frame, APValue& outValue) const
{
    if (!frame.thisLVal.has_value()) {
        return false;
    }
    compiler::parse::Type ptrT = expr->richType;
    if (!ptrT.isPointer()) {
        ptrT.base         = compiler::parse::BaseTypeKind::Struct;
        ptrT.structName   = frame.currentStructName;
        ptrT.pointerDepth = 1;
    }
    outValue = APValue::makePointer(frame.thisLVal->objectId, frame.thisLVal->path, ptrT);
    return true;
}

bool ConstEvalVM::evalDeclRefFromLocal(
    const compiler::parse::DeclRefExpr* ref, EvalFrame& frame, APValue& outValue, bool& handled)
{
    handled                                       = true;
    const decltype((frame.refBindings).end()) rit = frame.refBindings.find(ref->name);
    if (rit != frame.refBindings.end()) {
        return readLValue(rit->second, outValue);
    }
    const decltype((frame.localObjects).end()) lit = frame.localObjects.find(ref->name);
    if (lit != frame.localObjects.end()) {
        const uint64_t oid = lit->second;
        if ((oid == 0) || (oid >= objects_.size()) || !objects_[oid].isAlive) {
            return false;
        }
        if (objects_[oid].value.kind == APValueKind::Array) {
            compiler::parse::Type ptrT = ref->richType;
            ptrT.arrayLength           = 0;
            ptrT.pointerDepth          = 1;

            outValue = APValue::makePointer(oid, { SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" } }, ptrT);
            return true;
        }
        return readLValue(ConstEvalLValue { oid, {}, false }, outValue);
    }
    if (frame.thisLVal.has_value()) {
        APValue* thisObj = nullptr;
        if (resolvePath(*frame.thisLVal, false, thisObj) && (thisObj->kind == APValueKind::Struct)) {
            ConstEvalLValue fldLV = *frame.thisLVal;
            fldLV.path.push_back(SubobjectStep { SubobjectStepKind::Field, 0, ref->name });
            if (readLValue(fldLV, outValue)) {
                if (outValue.kind == APValueKind::Array) {
                    compiler::parse::Type ptrT = outValue.valueType;
                    ptrT.arrayLength           = 0;
                    ptrT.pointerDepth          = 1;
                    fldLV.path.push_back(SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" });
                    outValue = APValue::makePointer(fldLV.objectId, std::move(fldLV.path), ptrT);
                }
                return true;
            }
        }
    }
    handled = false;
    return false;
}

bool ConstEvalVM::evalDeclRefExpr(const compiler::parse::DeclRefExpr* ref, EvalFrame& frame, APValue& outValue)
{
    bool handled       = false;
    const bool localOk = evalDeclRefFromLocal(ref, frame, outValue, handled);
    if (handled) {
        return localOk;
    }
    using RevLcit = decltype((sema_.localConstValues_).rbegin());
    for (RevLcit lcit = sema_.localConstValues_.rbegin(); lcit != sema_.localConstValues_.rend(); ++lcit) {
        const decltype((*lcit).end()) fit = lcit->find(ref->name);
        if (fit != lcit->end()) {
            if ((fit->second.kind == APValueKind::Pointer) && !fit->second.isFunctionPtr
                && (fit->second.valueType.isReference || fit->second.valueType.isRvalueRef)) {
                return readRefAPValue(fit->second, outValue);
            }
            outValue = fit->second;
            return outValue.kind != APValueKind::Uninitialized;
        }
    }
    return evalDeclRefFromGlobals(ref, outValue);
}

bool ConstEvalVM::findConstValueKey(const std::string& name, std::string& outKey) const
{
    if (sema_.constValues_.contains(name)) {
        outKey = name;
        return true;
    }
    for (size_t n = sema_.activeNamespaces_.size(); n > 0u; --n) {
        std::string prefix;
        for (size_t i = 0u; i < n; ++i) {
            prefix.append(sema_.activeNamespaces_[i]);
            prefix.append("::");
        }
        const std::string cand = prefix + name;
        if (sema_.constValues_.contains(cand)) {
            outKey = cand;
            return true;
        }
    }
    std::string sgKey;
    if (sema_.scopeGraph_.resolveValueOrConstantName(name, sema_.activeNamespaces_, sema_.blockUsings_, sgKey)
        && sema_.constValues_.contains(sgKey)) {
        outKey = sgKey;
        return true;
    }
    return false;
}

namespace {
template <typename FuncMap> compiler::parse::FunctionDecl* findFnDeclByKey(const FuncMap& funcs, const std::string& key)
{
    const typename FuncMap::const_iterator it = funcs.find(key);
    return (it != funcs.end()) ? it->second.decl : nullptr;
}
} // namespace

compiler::parse::FunctionDecl* ConstEvalVM::resolveFuncDeclForConstEval(const compiler::parse::DeclRefExpr* ref) const
{
    if (ref == nullptr) {
        return nullptr;
    }
    if (ref->resolvedFuncDecl != nullptr) {
        return ref->resolvedFuncDecl;
    }
    if (!ref->resolvedGlobalName.empty()) {
        compiler::parse::FunctionDecl* fn = findFnDeclByKey(sema_.functions_, ref->resolvedGlobalName);
        if (fn != nullptr) {
            return fn;
        }
    }
    compiler::parse::FunctionDecl* directFn = findFnDeclByKey(sema_.functions_, ref->name);
    if (directFn != nullptr) {
        return directFn;
    }
    for (size_t n = sema_.activeNamespaces_.size(); n > 0u; --n) {
        std::string prefix;
        for (size_t i = 0u; i < n; ++i) {
            prefix.append(sema_.activeNamespaces_[i]);
            prefix.append("::");
        }
        compiler::parse::FunctionDecl* nsFn = findFnDeclByKey(sema_.functions_, prefix + ref->name);
        if (nsFn != nullptr) {
            return nsFn;
        }
    }
    std::vector<compiler::parse::FunctionDecl*> sgFns;
    sema_.scopeGraph_.collectUnqualifiedFunctions(ref->name, sema_.activeNamespaces_, sema_.blockUsings_, sgFns);
    return sgFns.empty() ? nullptr : sgFns.front();
}

bool ConstEvalVM::evalDeclRefFromGlobals(const compiler::parse::DeclRefExpr* ref, APValue& outValue)
{
    std::string cvKey;
    if (findConstValueKey(ref->name, cvKey)) {
        const decltype((sema_.constValues_).end()) cit = sema_.constValues_.find(cvKey);
        if ((cit->second.kind == APValueKind::Pointer) && !cit->second.isFunctionPtr
            && (cit->second.valueType.isReference || cit->second.valueType.isRvalueRef)) {
            return readRefAPValue(cit->second, outValue);
        }
        if (cit->second.kind == APValueKind::Array) {
            const uint64_t oid         = materializeGlobalValue(cvKey, cit->second, ref->richType);
            compiler::parse::Type ptrT = peelArrayElementType(ref->richType);
            ptrT.pointerDepth          = static_cast<uint8_t>(ptrT.pointerDepth + 1u);

            outValue = APValue::makePointer(oid, { SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" } }, ptrT);
            stampGlobalPointer(outValue);
            return true;
        }
        outValue = cit->second;
        return outValue.kind != APValueKind::Uninitialized;
    }
    int64_t iv = 0;
    if (sema_.lookupConstant(ref->name, iv)) {
        outValue = makeLookupIntAPValue(iv, ref->richType);
        return true;
    }
    compiler::parse::FunctionDecl* fn = resolveFuncDeclForConstEval(ref);
    if (fn != nullptr) {
        outValue = APValue::makeFuncPtr(fn, ref->richType);
        return true;
    }
    return false;
}

bool ConstEvalVM::lookupNamedSymbol(const std::string& sym, const compiler::parse::Type& richType, APValue& outValue)
{
    const decltype((sema_.constValues_).end()) cit = sema_.constValues_.find(sym);
    if (cit != sema_.constValues_.end()) {
        if ((cit->second.kind == APValueKind::Pointer) && !cit->second.isFunctionPtr
            && (cit->second.valueType.isReference || cit->second.valueType.isRvalueRef)) {
            return readRefAPValue(cit->second, outValue);
        }
        outValue = cit->second;
        return true;
    }
    int64_t iv = 0;
    if (sema_.lookupConstant(sym, iv)) {
        outValue = makeLookupIntAPValue(iv, richType);
        return true;
    }
    const decltype((sema_.functions_).end()) fit = sema_.functions_.find(sym);
    if ((fit != sema_.functions_.end()) && (fit->second.decl != nullptr)) {
        outValue = APValue::makeFuncPtr(fit->second.decl, richType);
        return true;
    }
    return false;
}

bool ConstEvalVM::evalQualifiedRefExpr(compiler::parse::QualifiedRefExpr* qref, APValue& outValue)
{
    const bool needsAnalyze = qref->resolvedQualifiedName.empty()
        && (!qref->scopeTemplateArgs.empty() || qref->hasTemplateArgs || !qref->templateArgs.empty());
    if (needsAnalyze) {
        sema_.analyzeExpr(qref);
    }
    if (qref->isConceptId) {
        outValue = APValue::makeBool(qref->conceptValue);
        return true;
    }
    if (!qref->resolvedQualifiedName.empty()
        && lookupNamedSymbol(qref->resolvedQualifiedName, qref->richType, outValue)) {
        return true;
    }
    return lookupNamedSymbol(buildQualifiedRefName(qref), qref->richType, outValue);
}

bool ConstEvalVM::evalSizeofExpr(const compiler::parse::SizeofExpr* sz, APValue& outValue) const
{
    uint64_t bytes = 0;
    if (sz->isPackSize || (sz->computedSize > 0)) {
        bytes = sz->computedSize;
    } else {
        const compiler::parse::Type resolved = sz->isType
            ? sema_.resolveType(sz->queryType, sema_.activeNamespaces_)
            : sema_.resolveType(sz->queryExpr->richType, sema_.activeNamespaces_);
        bytes                                = sema_.typeSizeAndAlign(resolved).first;
    }
    compiler::parse::Type u64T = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int64);
    u64T.base                  = compiler::parse::BaseTypeKind::UInt64;
    outValue                   = APValue::makeInt(static_cast<int64_t>(bytes), true, 64, u64T);
    return true;
}

bool ConstEvalVM::evalAlignofExpr(const compiler::parse::AlignofExpr* al, APValue& outValue) const
{
    const uint64_t alignB      = (al->computedAlign > 0)
             ? al->computedAlign
             : sema_.typeSizeAndAlign(sema_.resolveType(al->queryType, sema_.activeNamespaces_)).second;
    compiler::parse::Type u64T = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int64);
    u64T.base                  = compiler::parse::BaseTypeKind::UInt64;
    outValue                   = APValue::makeInt(static_cast<int64_t>(alignB), true, 64, u64T);
    return true;
}

bool ConstEvalVM::evalTypeTraitExpr(const compiler::parse::TypeTraitExpr* tt, APValue& outValue) const
{
    const compiler::parse::Type lhs = sema_.resolveType(tt->lhsType, sema_.activeNamespaces_);
    const compiler::parse::Type rhs
        = tt->hasRhsType ? sema_.resolveType(tt->rhsType, sema_.activeNamespaces_) : compiler::parse::Type {};
    std::vector<compiler::parse::Type> resolvedExtra;
    resolvedExtra.reserve(tt->extraArgs.size());
    for (const compiler::parse::Type& extra : tt->extraArgs) {
        resolvedExtra.push_back(sema_.resolveType(extra, sema_.activeNamespaces_));
    }
    outValue = APValue::makeBool(sema_.evaluateTypeTrait(tt->kind, lhs, rhs, resolvedExtra));
    return true;
}

bool ConstEvalVM::stepOffsetofField(
    const compiler::parse::StructDecl*& curSd, const std::string& fieldName, bool hasNext, uint64_t& totalOff) const
{
    compiler::parse::StructField fld;
    bool ambig = false;
    if (!sema_.resolveFieldLookup(curSd, fieldName, fld, ambig) || ambig) {
        return false;
    }
    if (fld.isBitfield && (fld.bitOffset != 0)) {
        return false;
    }
    totalOff += fld.offsetBytes;
    if (!hasNext) {
        return true;
    }
    if ((fld.type.base != compiler::parse::BaseTypeKind::Struct) || fld.type.isPointer()) {
        return false;
    }
    curSd = findStruct(fld.type.structName);
    return curSd != nullptr;
}

bool ConstEvalVM::evalOffsetofExpr(const compiler::parse::OffsetofExpr* off, APValue& outValue) const
{
    const compiler::parse::Type resolved = sema_.resolveType(off->targetType, sema_.activeNamespaces_);
    if ((resolved.base != compiler::parse::BaseTypeKind::Struct) || resolved.isPointer()) {
        return false;
    }
    const compiler::parse::StructDecl* curSd = findStruct(resolved.structName);
    if ((curSd == nullptr) || off->memberPath.empty()) {
        return false;
    }
    uint64_t totalOff = 0;
    for (size_t i = 0; i < off->memberPath.size(); ++i) {
        if (!stepOffsetofField(curSd, off->memberPath[i], (i + 1 < off->memberPath.size()), totalOff)) {
            return false;
        }
    }
    compiler::parse::Type u64T = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int64);
    u64T.base                  = compiler::parse::BaseTypeKind::UInt64;
    outValue                   = APValue::makeInt(static_cast<int64_t>(totalOff), true, 64, u64T);
    return true;
}

bool ConstEvalVM::canDynamicCastTo(
    uint64_t targetOid, const compiler::parse::Type& srcType, const compiler::parse::Type& targetT) const
{
    // [ISO/IEC 14882:2024 §7.6.1.7] Resolve dynamic_cast against the most-derived dynamic object type.
    const APValue& objVal = objects_[targetOid].value;
    const std::string& dynName
        = !objVal.dynamicStructName.empty() ? objVal.dynamicStructName : objVal.valueType.structName;
    const std::string srcStaticName = sema_.resolveType(srcType, sema_.activeNamespaces_).structName;
    const bool validSrc
        = srcStaticName.empty() || (srcStaticName == dynName) || isUnambiguousPublicBase(dynName, srcStaticName);
    return isUnambiguousPublicBase(dynName, targetT.structName) && validSrc;
}

bool ConstEvalVM::evalDynamicCastExpr(compiler::parse::DynamicCastExpr* dc, EvalFrame& frame, APValue& outValue)
{
    const compiler::parse::Type targetT = sema_.resolveType(dc->targetType, sema_.activeNamespaces_);
    if (targetT.isReference || targetT.isRvalueRef) {
        ConstEvalLValue resLV;
        return evalLValue(dc, frame, resLV) && readLValue(resLV, outValue);
    }
    APValue srcPtr;
    if (!evalExpr(dc->expr, frame, srcPtr) || (srcPtr.kind != APValueKind::Pointer)) {
        return false;
    }
    const uint64_t targetOid = rebindGlobalPointer(srcPtr);
    if (targetOid == 0) {
        outValue = APValue::makeNullPtr(targetT);
        return true;
    }
    if ((targetOid >= objects_.size()) || !objects_[targetOid].isAlive) {
        return false;
    }
    if ((targetT.base == compiler::parse::BaseTypeKind::Void)
        || canDynamicCastTo(targetOid, dc->expr->richType, targetT)) {
        outValue = APValue::makePointer(targetOid, srcPtr.path, targetT);
        stampGlobalPointer(outValue);
        return true;
    }
    outValue = APValue::makeNullPtr(targetT);
    return true;
}

bool ConstEvalVM::isEligibleHeapByteCast(
    const compiler::parse::CastExpr* cast, const APValue& inner, const compiler::parse::Type& targetT) const
{
    if ((cast->kind != compiler::parse::CastKind::Static) || !targetT.isPointer()) {
        return false;
    }
    if ((inner.kind != APValueKind::Pointer) || inner.isFunctionPtr || (inner.objectId == 0)) {
        return false;
    }
    if ((inner.objectId >= objects_.size()) || !inner.path.empty()) {
        return false;
    }
    const ConstEvalObject& heapObj = objects_[inner.objectId];
    return heapObj.isHeapAllocated && heapObj.isAlive && (heapObj.value.kind == APValueKind::Array)
        && (heapObj.value.valueType.base == compiler::parse::BaseTypeKind::UInt8);
}

bool ConstEvalVM::tryHeapByteArrayCast(const compiler::parse::CastExpr* cast, const APValue& inner,
    const compiler::parse::Type& targetT, APValue& outValue)
{
    if (!isEligibleHeapByteCast(cast, inner, targetT)) {
        return false;
    }
    ConstEvalObject& heapObj    = objects_[inner.objectId];
    compiler::parse::Type elemT = targetT;
    --elemT.pointerDepth;
    elemT.isPointeeConst  = false;
    elemT.canonicalType   = compiler::parse::QualType {};
    const uint64_t elemSz = sema_.typeSizeAndAlign(elemT).first;
    if ((elemSz == 0) || (elemT.base == compiler::parse::BaseTypeKind::Void)) {
        return false;
    }
    const uint64_t count       = heapObj.value.elements.size() / elemSz;
    compiler::parse::Type arrT = elemT;
    arrT.arrayLength           = count;
    heapObj.value
        = APValue::makeArray(std::vector<APValue>(static_cast<size_t>(count), APValue::makeUninitialized()), arrT);
    heapObj.declaredType = arrT;
    outValue
        = APValue::makePointer(inner.objectId, { SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" } }, targetT);
    return true;
}

bool ConstEvalVM::isDisallowedVoidPtrCast(
    const compiler::parse::CastExpr* cast, const APValue& inner, const compiler::parse::Type& targetT)
{
    // [ISO/IEC 14882:2024 §7.7/5.14] Conversion from cv void* to another pointer type is disallowed.
    if ((cast->kind != compiler::parse::CastKind::Static) || !targetT.isPointer()
        || (targetT.base == compiler::parse::BaseTypeKind::Void)) {
        return false;
    }
    return cast->expr->richType.isPointer() && (cast->expr->richType.base == compiler::parse::BaseTypeKind::Void)
        && (inner.kind == APValueKind::Pointer) && !inner.isFunctionPtr && (inner.objectId != 0);
}

bool ConstEvalVM::evalCastExpr(const compiler::parse::CastExpr* cast, EvalFrame& frame, APValue& outValue)
{
    if (cast->kind == compiler::parse::CastKind::Reinterpret) {
        // [ISO/IEC 14882:2024 §7.7/5] reinterpret_cast is not permitted in constant evaluation.
        return false;
    }
    APValue inner;
    if (!evalExpr(cast->expr, frame, inner)) {
        return false;
    }
    compiler::parse::Type targetT = sema_.resolveType(cast->targetType, sema_.activeNamespaces_);
    targetT.isReference           = false;
    targetT.isRvalueRef           = false;
    if (cast->kind == compiler::parse::CastKind::BitCast) {
        return evalBitCast(cast, inner, targetT, outValue);
    }
    if (tryHeapByteArrayCast(cast, inner, targetT, outValue)) {
        return true;
    }
    if (isDisallowedVoidPtrCast(cast, inner, targetT)) {
        return false;
    }
    return convertAPValue(inner, targetT, outValue);
}

bool ConstEvalVM::evalAddressOfExpr(const compiler::parse::UnaryExpr* un, EvalFrame& frame, APValue& outValue)
{
    const auto* qref = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(un->operand);
    if (qref != nullptr) {
        if (un->richType.base == compiler::parse::BaseTypeKind::MemberPointer) {
            outValue = APValue::makeMemberPointer(un->richType.structName, qref->name, un->richType);
            return true;
        }
        if (!qref->resolvedQualifiedName.empty()) {
            const decltype((sema_.functions_).end()) fit = sema_.functions_.find(qref->resolvedQualifiedName);
            if ((fit != sema_.functions_.end()) && (fit->second.decl != nullptr)) {
                outValue = APValue::makeFuncPtr(fit->second.decl, un->richType);
                return true;
            }
        }
    }
    const auto* dref = dynamic_cast<const compiler::parse::DeclRefExpr*>(un->operand);
    if ((dref != nullptr) && !frame.localObjects.contains(dref->name)) {
        compiler::parse::FunctionDecl* fn = resolveFuncDeclForConstEval(dref);
        if (fn != nullptr) {
            outValue = APValue::makeFuncPtr(fn, un->richType);
            return true;
        }
    }
    ConstEvalLValue lv;
    if (!evalLValue(un->operand, frame, lv)) {
        return false;
    }
    outValue = APValue::makePointer(lv.objectId, lv.path, un->richType);
    stampGlobalPointer(outValue);
    return true;
}

bool ConstEvalVM::evalUnaryValueOp(
    compiler::parse::UnaryOp op, const APValue& opV, const compiler::parse::Type& richType, APValue& outValue)
{
    if (op == compiler::parse::UnaryOp::LogicalNot) {
        bool b = false;
        if (!opV.toBool(b)) {
            return false;
        }
        outValue = APValue::makeBool(!b);
        return true;
    }
    if (op == compiler::parse::UnaryOp::Plus) {
        outValue = opV;
        return (opV.kind == APValueKind::Int) || (opV.kind == APValueKind::Float);
    }
    if (op == compiler::parse::UnaryOp::Negate) {
        if (opV.kind == APValueKind::Float) {
            outValue = APValue::makeFloat(-opV.floatVal, opV.isFloat32, opV.valueType);
            return true;
        }
        return (opV.kind == APValueKind::Int)
            && checkedIntArith(compiler::parse::BinaryOp::Sub, 0, opV.intVal, richType, outValue);
    }
    if ((op == compiler::parse::UnaryOp::BitNot) && (opV.kind == APValueKind::Int)) {
        bool isUns   = false;
        uint8_t bits = 32;
        integerMetrics(richType, isUns, bits);
        const uint8_t resBits = (bits < 32) ? static_cast<uint8_t>(32) : bits;
        outValue = APValue::makeInt(static_cast<int64_t>(~static_cast<uint64_t>(opV.intVal)), isUns, resBits, richType);
        return true;
    }
    return false;
}

bool ConstEvalVM::evalUnaryExpr(compiler::parse::UnaryExpr* un, EvalFrame& frame, APValue& outValue)
{
    if (un->op == compiler::parse::UnaryOp::AddressOf) {
        return evalAddressOfExpr(un, frame, outValue);
    }
    if (un->op == compiler::parse::UnaryOp::Deref) {
        ConstEvalLValue lv;
        return evalLValue(un, frame, lv) && readLValue(lv, outValue);
    }
    APValue opV;
    if (!evalExpr(un->operand, frame, opV)) {
        return false;
    }
    return evalUnaryValueOp(un->op, opV, un->richType, outValue);
}

bool ConstEvalVM::evalIncDecExpr(const compiler::parse::IncDecExpr* inc, EvalFrame& frame, APValue& outValue)
{
    ConstEvalLValue lv;
    APValue curVal;
    if (!evalLValue(inc->operand, frame, lv) || !readLValue(lv, curVal)) {
        return false;
    }
    APValue nextVal;
    const int64_t step = inc->isIncrement ? 1 : -1;
    if (curVal.kind == APValueKind::Int) {
        if (!checkedIntArith(compiler::parse::BinaryOp::Add, curVal.intVal, step, curVal.valueType, nextVal)) {
            return false;
        }
    } else if (curVal.kind == APValueKind::Float) {
        nextVal = APValue::makeFloat(curVal.floatVal + static_cast<double>(step), curVal.isFloat32, curVal.valueType);
    } else if (curVal.kind == APValueKind::Pointer) {
        if (!offsetPointer(curVal, step, nextVal)) {
            return false;
        }
    } else {
        return false;
    }
    if (!writeLValue(lv, nextVal)) {
        return false;
    }
    outValue = inc->isPrefix ? nextVal : curVal;
    return true;
}

bool ConstEvalVM::evalMemberExpr(compiler::parse::MemberExpr* mem, EvalFrame& frame, APValue& outValue)
{
    if (mem->hasConstValue) {
        const uint32_t bits = static_cast<uint32_t>(std::max<uint64_t>(8u, mem->richType.scalarSizeBytes() * 8u));
        outValue
            = APValue::makeInt(mem->constValue, mem->richType.isUnsigned(), static_cast<uint8_t>(bits), mem->richType);
        return true;
    }
    ConstEvalLValue lv;
    if (evalLValue(mem, frame, lv) && readLValue(lv, outValue)) {
        if (outValue.kind == APValueKind::Array) {
            compiler::parse::Type ptrT = outValue.valueType;
            ptrT.arrayLength           = 0;
            ptrT.pointerDepth          = 1;
            lv.path.push_back(SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" });
            outValue = APValue::makePointer(lv.objectId, lv.path, ptrT);
        }
        return true;
    }
    if (mem->isArrow) {
        return false;
    }
    APValue baseV;
    if (!evalExpr(mem->base, frame, baseV) || (baseV.kind != APValueKind::Struct)) {
        return false;
    }
    const std::string fieldLeaf = memberLeafName(mem->memberName);
    if (baseV.isUnion && (baseV.activeUnionMember != fieldLeaf)) {
        return false;
    }
    const decltype((baseV.fields).end()) fit = baseV.fields.find(fieldLeaf);
    if ((fit == baseV.fields.end()) || (fit->second.kind == APValueKind::Uninitialized)) {
        return false;
    }
    outValue = fit->second;
    return true;
}

bool ConstEvalVM::evalSubscriptExpr(compiler::parse::SubscriptExpr* sub, EvalFrame& frame, APValue& outValue)
{
    if (sub->resolvedDecl != nullptr) {
        ConstEvalLValue thisLV;
        if (!resolveObjectOrTempLValue(sub->base, false, frame, thisLV)) {
            return false;
        }
        const std::vector<compiler::parse::Expr*> callArgs = sub->indices.empty() && (sub->index != nullptr)
            ? std::vector<compiler::parse::Expr*> { sub->index }
            : sub->indices;
        ConstEvalLValue retLV;
        APValue retV;
        const CallArgs args { sub->resolvedDecl, &thisLV, &callArgs, &retLV };
        if (!evalCall(args, frame, retV)) {
            return false;
        }
        if (returnsReference(sub->resolvedDecl) && (retLV.objectId != 0)) {
            return readLValue(retLV, outValue);
        }
        outValue = std::move(retV);
        return true;
    }
    ConstEvalLValue lv;
    if (!evalLValue(sub, frame, lv) || !readLValue(lv, outValue)) {
        return false;
    }
    if (outValue.kind == APValueKind::Array) {
        compiler::parse::Type ptrT = peelArrayElementType(outValue.valueType);
        ptrT.pointerDepth          = static_cast<uint8_t>(ptrT.pointerDepth + 1u);
        auto arrPath               = lv.path;
        arrPath.push_back(SubobjectStep { SubobjectStepKind::ArrayIndex, 0, "" });
        outValue = APValue::makePointer(lv.objectId, std::move(arrPath), ptrT);
        stampGlobalPointer(outValue);
    }
    return true;
}

bool ConstEvalVM::evalInitListExpr(const compiler::parse::InitListExpr* il, EvalFrame& frame, APValue& outValue)
{
    const compiler::parse::Type targetT = sema_.resolveType(il->richType, sema_.activeNamespaces_);
    if (targetT.arrayLength > 0) {
        APValue arr = initDefaultValue(targetT, true);
        for (size_t i = 0; (i < il->elements.size()) && (i < arr.elements.size()); ++i) {
            if (!evalExpr(il->elements[i], frame, arr.elements[i])) {
                return false;
            }
        }
        outValue = std::move(arr);
        return true;
    }
    if (targetT.base == compiler::parse::BaseTypeKind::Struct) {
        if (il->resolvedCtorDecl != nullptr) {
            compiler::parse::CallExpr synthCall {};
            synthCall.location     = il->location;
            synthCall.args         = il->elements;
            synthCall.richType     = targetT;
            synthCall.resolvedDecl = il->resolvedCtorDecl;
            return evalCtorCallExpr(&synthCall, il->resolvedCtorDecl, frame, outValue);
        }
        return applyAggregateInit(findStruct(targetT.structName), targetT, il->elements, frame, outValue);
    }
    if (!il->elements.empty()) {
        return evalExpr(il->elements[0], frame, outValue) && convertAPValue(outValue, targetT, outValue);
    }
    outValue = initDefaultValue(targetT, true);
    return true;
}

bool ConstEvalVM::captureLambdaByRef(const std::string& capName, const EvalFrame& frame, APValue& outCap) const
{
    const decltype((frame.localObjects).end()) lit = frame.localObjects.find(capName);
    if (lit != frame.localObjects.end()) {
        outCap = APValue::makePointer(
            lit->second, {}, compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int64));
        return true;
    }
    const decltype((frame.refBindings).end()) rit = frame.refBindings.find(capName);
    if (rit != frame.refBindings.end()) {
        outCap = APValue::makePointer(rit->second.objectId, rit->second.path,
            compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int64));
        return true;
    }
    return false;
}

bool ConstEvalVM::evalLambdaExpr(const compiler::parse::LambdaExpr* lam, EvalFrame& frame, APValue& outValue)
{
    const compiler::parse::StructDecl* sd = findStruct(lam->synthesizedStructName);
    APValue clos                          = initDefaultValue(lam->richType, true);
    clos.dynamicStructName                = lam->synthesizedStructName;
    if (sd != nullptr) {
        for (size_t i = 0; i < lam->resolvedCaptureNames.size(); ++i) {
            const std::string& capName = lam->resolvedCaptureNames[i];
            const bool byRef           = (i < lam->resolvedCaptureByRef.size()) && (lam->resolvedCaptureByRef[i]);
            APValue capV;
            if (byRef) {
                if (!captureLambdaByRef(capName, frame, capV)) {
                    return false;
                }
            } else {
                compiler::parse::DeclRefExpr capRef;
                capRef.name     = capName;
                capRef.richType = lam->richType;
                if (!evalExpr(&capRef, frame, capV)) {
                    return false;
                }
            }
            clos.fields[capName] = std::move(capV);
        }
    }
    outValue = std::move(clos);
    return true;
}

/// @endcond

} // namespace compiler::sema
