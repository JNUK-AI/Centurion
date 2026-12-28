/**
 * @file SemaConstEvalObject.cpp
 * @brief ConstEvalVM subobject path access, conversions, base walks, and aggregate initialisation.
 */

#include "SemaConstEvalInternal.hpp"

namespace compiler::sema {

using detail::convertToFloat;
using detail::convertToInt;
using detail::convertToMemberPointer;
using detail::convertToPointer;

/// @cond INTERNAL

void ConstEvalVM::activateUnionField(APValue& cur, const std::string& fieldName) const
{
    if (cur.activeUnionMember == fieldName) {
        return;
    }
    const compiler::parse::StructDecl* usd = findStruct(cur.valueType.structName);
    compiler::parse::Type fieldT           = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32);
    if (usd != nullptr) {
        for (const compiler::parse::StructField& f : usd->fields) {
            if (f.name == fieldName) {
                fieldT = f.type;
                break;
            }
        }
    }
    cur.activeUnionMember = fieldName;
    cur.fields[fieldName] = initDefaultValue(fieldT, false);
}

bool ConstEvalVM::stepFieldPath(PathCursor& cursor, const std::string& fieldName, bool isWrite, bool isFinalStep) const
{
    if (cursor.cur->kind != APValueKind::Struct) {
        return false;
    }
    if (cursor.cur->isUnion) {
        if (isWrite && isFinalStep) {
            activateUnionField(*cursor.cur, fieldName);
        } else if (cursor.cur->activeUnionMember != fieldName) {
            return false;
        } else {
            // Active union member matches requested access.
        }
    }
    decltype((cursor.cur->fields).end()) fit = cursor.cur->fields.find(fieldName);
    if (fit == cursor.cur->fields.end()) {
        if (!isWrite) {
            return false;
        }
        cursor.cur->fields[fieldName] = APValue::makeUninitialized();
        fit                           = cursor.cur->fields.find(fieldName);
    }
    cursor.parentStruct = cursor.cur;
    cursor.cur          = &fit->second;
    return true;
}

bool ConstEvalVM::stepPathOnce(PathCursor& cursor, const SubobjectStep& step, bool isWrite, bool isFinal) const
{
    if (step.kind == SubobjectStepKind::ArrayIndex) {
        if ((cursor.cur->kind != APValueKind::Array) || (step.index >= cursor.cur->elements.size())) {
            return false;
        }
        cursor.parentStruct = nullptr;
        cursor.cur          = &cursor.cur->elements[step.index];
        return true;
    }
    if (step.kind == SubobjectStepKind::Field) {
        return stepFieldPath(cursor, step.fieldName, isWrite, isFinal);
    }
    return true;
}

bool ConstEvalVM::isPathAccessPermitted(const ConstEvalObject& obj, const ConstEvalLValue& lval, bool isWrite) const
{
    if (!obj.isAlive) {
        return false;
    }
    if (!isWrite) {
        return true;
    }
    return constructingIds_.contains(obj.id) || (!obj.isConst && !lval.isConstAccess);
}

bool ConstEvalVM::resolvePath(const ConstEvalLValue& lval, bool isWrite, APValue*& outPtr, APValue** outOwnerStruct)
{
    if ((lval.objectId == 0) || (lval.objectId >= objects_.size())) {
        return false;
    }
    ConstEvalObject& obj = objects_[lval.objectId];
    if (!isPathAccessPermitted(obj, lval, isWrite)) {
        return false;
    }
    PathCursor cursor;
    cursor.cur = &obj.value;
    for (size_t s = 0; s < lval.path.size(); ++s) {
        if (!stepPathOnce(cursor, lval.path[s], isWrite, (s + 1 == lval.path.size()))) {
            return false;
        }
    }
    if (!isWrite && (cursor.cur->kind == APValueKind::Uninitialized)) {
        return false;
    }
    outPtr = cursor.cur;
    if (outOwnerStruct != nullptr) {
        *outOwnerStruct = cursor.parentStruct;
    }
    return true;
}

bool ConstEvalVM::readLValue(const ConstEvalLValue& lval, APValue& outValue)
{
    APValue* ptr = nullptr;
    if (!resolvePath(lval, false, ptr) || (ptr->kind == APValueKind::Uninitialized)) {
        return false;
    }
    outValue = *ptr;
    return true;
}

bool ConstEvalVM::writeLValue(const ConstEvalLValue& lval, const APValue& value)
{
    if (value.kind == APValueKind::Uninitialized) {
        return false;
    }
    APValue* ptr = nullptr;
    if (!resolvePath(lval, true, ptr)) {
        return false;
    }
    const compiler::parse::Type targetType = ptr->valueType;
    const bool convertScalar               = (ptr->kind != APValueKind::Uninitialized)
        && (targetType.base != compiler::parse::BaseTypeKind::Void)
        && (targetType.isIntegral() || targetType.isFloatingPoint());
    if (convertScalar) {
        APValue conv;
        if (!convertAPValue(value, targetType, conv)) {
            return false;
        }
        *ptr = std::move(conv);
        return true;
    }
    *ptr = value;
    return true;
}

/**
 * @brief Convert non-scalar constant values including function-pointer aggregate fields.
 * @satisfies REQ-CPP23-7.7-04-L01
 */
bool ConstEvalVM::convertNonScalarAPValue(const APValue& src, const compiler::parse::Type& target, APValue& out) const
{
    if (target.isFloatingPoint()) {
        return convertToFloat(src, target, out);
    }
    if (target.isIntegral() || (target.base == compiler::parse::BaseTypeKind::Enum)) {
        return convertToInt(src, target, out);
    }
    if ((src.kind == APValueKind::Pointer) && src.isFunctionPtr && target.isPointer()) {
        out = src;
        return true;
    }
    const bool isStructMatch
        = (target.base == compiler::parse::BaseTypeKind::Struct) && (src.kind == APValueKind::Struct);
    const bool isGeneric = (target.base == compiler::parse::BaseTypeKind::Auto)
        || (target.base == compiler::parse::BaseTypeKind::TemplateParam);
    if (isStructMatch || isGeneric) {
        out = src;
        return true;
    }
    return false;
}

bool ConstEvalVM::convertAPValue(const APValue& src, const compiler::parse::Type& rawTarget, APValue& out) const
{
    const compiler::parse::Type target = sema_.resolveType(rawTarget, sema_.activeNamespaces_);
    if ((target.base == compiler::parse::BaseTypeKind::Void) && !target.isPointer()) {
        out = APValue::makeVoid();
        return true;
    }
    if (target.isPointer() || (target.base == compiler::parse::BaseTypeKind::NullPtr)) {
        return convertToPointer(src, target, out);
    }
    if (target.base == compiler::parse::BaseTypeKind::MemberPointer) {
        return convertToMemberPointer(src, target, out);
    }
    if (target.base == compiler::parse::BaseTypeKind::Bool) {
        bool b = false;
        if (!src.toBool(b)) {
            return false;
        }
        out = APValue::makeBool(b);
        return true;
    }
    return convertNonScalarAPValue(src, target, out);
}

const APValue* ConstEvalVM::findContainerForOffset(const APValue& basePtr, uint64_t targetOid) const
{
    const APValue* container = &objects_[targetOid].value;
    for (size_t i = 0; i + 1 < basePtr.path.size(); ++i) {
        const SubobjectStep& st = basePtr.path[i];
        if (st.kind == SubobjectStepKind::ArrayIndex) {
            if ((container->kind != APValueKind::Array) || (st.index >= container->elements.size())) {
                return nullptr;
            }
            container = &container->elements[st.index];
        } else if (st.kind == SubobjectStepKind::Field) {
            if (container->kind != APValueKind::Struct) {
                return nullptr;
            }
            const decltype((container->fields).end()) fit = container->fields.find(st.fieldName);
            if (fit == container->fields.end()) {
                return nullptr;
            }
            container = &fit->second;
        } else {
            // Base class slice step leaves container unchanged.
        }
    }
    return container;
}

bool ConstEvalVM::computeOffsetIndex(int64_t curIdx, int64_t delta, int64_t arrSize, uint64_t& outIdx) const
{
    if ((delta > 0) && (curIdx > std::numeric_limits<int64_t>::max() - delta)) {
        return false;
    }
    if ((delta < 0) && (curIdx < std::numeric_limits<int64_t>::min() - delta)) {
        return false;
    }
    const int64_t nextIdx = curIdx + delta;
    // [ISO/IEC 14882:2024 §7.6.6] Pointer arithmetic permits elements 0..N (one-past-the-end).
    if ((nextIdx < 0) || (nextIdx > arrSize)) {
        return false;
    }
    outIdx = static_cast<uint64_t>(nextIdx);
    return true;
}

bool ConstEvalVM::offsetPointer(const APValue& basePtr, int64_t delta, APValue& outPtr)
{
    if ((basePtr.kind != APValueKind::Pointer) || basePtr.isFunctionPtr) {
        return false;
    }
    const uint64_t targetOid = rebindGlobalPointer(basePtr);
    if (targetOid == 0) {
        return delta == 0;
    }
    if ((targetOid >= objects_.size()) || !objects_[targetOid].isAlive) {
        return false;
    }
    if (basePtr.path.empty() || (basePtr.path.back().kind != SubobjectStepKind::ArrayIndex)) {
        return false;
    }
    const APValue* container = findContainerForOffset(basePtr, targetOid);
    if ((container == nullptr) || (container->kind != APValueKind::Array)) {
        return false;
    }
    uint64_t nextIdx = 0;
    if (!computeOffsetIndex(static_cast<int64_t>(basePtr.path.back().index), delta,
            static_cast<int64_t>(container->elements.size()), nextIdx)) {
        return false;
    }
    outPtr                   = basePtr;
    outPtr.objectId          = targetOid;
    outPtr.path.back().index = nextIdx;
    return true;
}

bool ConstEvalVM::visitBaseChildren(const BaseWalkItem& item, const std::string& targetBase,
    std::unordered_set<std::string>& visitedVirtual, std::vector<BaseWalkItem>& stack) const
{
    const compiler::parse::StructDecl* sd = findStruct(item.name);
    if ((item.depth > 32u) || (sd == nullptr)) {
        return true;
    }
    bool allEdgesPublic = true;
    for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
        if (bs.isVirtual && !visitedVirtual.insert(bs.baseName).second) {
            continue;
        }
        const bool edgePublic = item.pathPublic && (bs.access == compiler::parse::AccessSpecifier::Public);
        if (bs.baseName == targetBase) {
            allEdgesPublic = allEdgesPublic && edgePublic;
            stack.push_back(BaseWalkItem { bs.baseName, edgePublic, 99u });
        } else {
            stack.push_back(BaseWalkItem { bs.baseName, edgePublic, item.depth + 1u });
        }
    }
    return allEdgesPublic;
}

bool ConstEvalVM::isUnambiguousPublicBase(const std::string& derived, const std::string& base) const
{
    if (derived.empty() || base.empty()) {
        return false;
    }
    if (derived == base) {
        return true;
    }
    // [ISO/IEC 14882:2024 §7.6.1.7] Count inheritance paths while deduplicating virtual bases.
    uint32_t totalPaths = 0;
    bool allPublic      = true;
    std::unordered_set<std::string> visitedVirtual;
    std::vector<BaseWalkItem> stack;
    stack.push_back(BaseWalkItem { derived, true, 0u });
    while (!stack.empty() && (totalPaths <= 1u)) {
        const BaseWalkItem item = std::move(stack.back());
        stack.pop_back();
        if (item.depth == 99u) {
            ++totalPaths;
            allPublic = allPublic && item.pathPublic;
            continue;
        }
        if (!visitBaseChildren(item, base, visitedVirtual, stack)) {
            allPublic = false;
        }
    }
    return (totalPaths == 1u) && allPublic;
}

bool ConstEvalVM::tryConvertingCtorForField(const compiler::parse::StructField& f, EvalFrame& frame, APValue& outVal)
{
    // [ISO/IEC 14882:2024 §11.4] Support copy-initialisation of struct NSDMIs via converting constructors.
    const decltype((sema_.overloads_).end()) ovIt = sema_.overloads_.find(f.type.structName + "::__ctor");
    if (ovIt == sema_.overloads_.end()) {
        return false;
    }
    AllocFlags tmpFlags;
    tmpFlags.frameDepth = frame.depth;
    for (const Sema::FunctionSignature& sig : ovIt->second) {
        if ((sig.decl == nullptr) || sig.decl->isDeleted || sig.decl->params.empty()) {
            continue;
        }
        if ((sig.decl->params.size() != 1) && (sig.decl->params[1].defaultValue == nullptr)) {
            continue;
        }
        const uint64_t tmpId = allocateObject(initDefaultValue(f.type, false), f.type, tmpFlags);
        ConstEvalLValue tmpLV { tmpId, {}, false };
        const bool ok = evalCtor(sig.decl, tmpLV, { f.defaultInit }, frame, false);
        if (ok) {
            outVal = std::move(objects_[tmpId].value);
        }
        objects_[tmpId].isAlive = false;
        if (ok) {
            return true;
        }
    }
    return false;
}

bool ConstEvalVM::evalFieldDefaultInit(const compiler::parse::StructField& f, EvalFrame& frame, APValue& outVal)
{
    if (f.type.isReference || f.type.isRvalueRef) {
        ConstEvalLValue refLV;
        if (!evalLValue(f.defaultInit, frame, refLV)) {
            return false;
        }
        outVal = APValue::makePointer(refLV.objectId, refLV.path, f.type);
        stampGlobalPointer(outVal);
        return true;
    }
    const auto* il = dynamic_cast<const compiler::parse::InitListExpr*>(f.defaultInit);
    if ((il != nullptr) && il->elements.empty()) {
        outVal = initDefaultValue(f.type, true);
        return applyDefaultMemberInits(f.type, outVal, frame);
    }
    if ((f.type.base == compiler::parse::BaseTypeKind::Struct) && !f.type.isPointer() && !f.type.isReference) {
        APValue directVal;
        if (evalExpr(f.defaultInit, frame, directVal) && (directVal.kind == APValueKind::Struct)) {
            outVal = std::move(directVal);
            return true;
        }
        return tryConvertingCtorForField(f, frame, outVal);
    }
    return evalExpr(f.defaultInit, frame, outVal) && convertAPValue(outVal, f.type, outVal);
}

bool ConstEvalVM::applyStructMemberDefaults(
    const compiler::parse::StructDecl* sd, APValue& val, EvalFrame& frame, size_t startFieldIdx)
{
    for (size_t fi = startFieldIdx; fi < sd->fields.size(); ++fi) {
        const compiler::parse::StructField& f = sd->fields[fi];
        if (f.defaultInit != nullptr) {
            APValue fv;
            if (!evalFieldDefaultInit(f, frame, fv)) {
                return false;
            }
            val.fields[f.name] = std::move(fv);
            continue;
        }
        const bool isSubAgg = (f.type.arrayLength > 0)
            || ((f.type.base == compiler::parse::BaseTypeKind::Struct) && !f.type.isPointer() && !f.type.isReference);
        if (isSubAgg) {
            const decltype((val.fields).end()) it = val.fields.find(f.name);
            if ((it != val.fields.end()) && !applyDefaultMemberInits(f.type, it->second, frame)) {
                return false;
            }
        }
    }
    return true;
}

bool ConstEvalVM::applyDefaultMemberInits(const compiler::parse::Type& rawTy, APValue& val, EvalFrame& frame,
    size_t startFieldIdx, const ConstEvalLValue* selfLVal)
{
    // [ISO/IEC 14882:2024 §9.4.2] Evaluate default member initializers for aggregate structs and struct arrays.
    if (val.kind == APValueKind::Array) {
        const compiler::parse::Type elemTy = peelArrayElementType(sema_.resolveType(rawTy, sema_.activeNamespaces_));
        for (APValue& elem : val.elements) {
            if (!applyDefaultMemberInits(elemTy, elem, frame)) {
                return false;
            }
        }
        return true;
    }
    if (val.kind != APValueKind::Struct) {
        return true;
    }
    const compiler::parse::Type ty        = sema_.resolveType(rawTy, sema_.activeNamespaces_);
    const compiler::parse::StructDecl* sd = findStruct(ty.structName);
    if ((sd == nullptr) || sd->isUnion) {
        return true;
    }
    ScopedSelfRestore selfGuard { frame.thisLVal, frame.thisLVal, frame.currentStructName, frame.currentStructName };
    if (selfLVal != nullptr) {
        frame.thisLVal          = *selfLVal;
        frame.currentStructName = ty.structName;
    }
    return applyStructMemberDefaults(sd, val, frame, startFieldIdx);
}

bool ConstEvalVM::applyUnionAggregateInit(const compiler::parse::StructDecl* sd,
    const std::vector<compiler::parse::Expr*>& elems, EvalFrame& frame, APValue& outStruct)
{
    if (sd->fields.empty() && !elems.empty()) {
        return false;
    }
    if (!elems.empty()) {
        APValue fv;
        if (!evalExpr(elems[0], frame, fv) || !convertAPValue(fv, sd->fields[0].type, fv)) {
            return false;
        }
        outStruct.activeUnionMember          = sd->fields[0].name;
        outStruct.fields[sd->fields[0].name] = std::move(fv);
    }
    return true;
}

bool ConstEvalVM::initAggregateArrayField(const compiler::parse::StructField& field,
    const std::vector<compiler::parse::Expr*>& elems, size_t& elemIdx, EvalFrame& frame, APValue& outArr)
{
    outArr                            = initDefaultValue(field.type, true);
    const compiler::parse::Type elemT = peelArrayElementType(field.type);
    const auto* subIl                 = dynamic_cast<const compiler::parse::InitListExpr*>(elems[elemIdx]);
    if (subIl != nullptr) {
        for (size_t ai = 0; (ai < subIl->elements.size()) && (ai < outArr.elements.size()); ++ai) {
            APValue ev;
            if (!evalExpr(subIl->elements[ai], frame, ev) || !convertAPValue(ev, elemT, ev)) {
                return false;
            }
            outArr.elements[ai] = std::move(ev);
        }
        ++elemIdx;
        return true;
    }
    // [ISO/IEC 14882:2024 §9.4.2/14] Support aggregate brace elision for array subobjects.
    for (size_t ai = 0; (ai < outArr.elements.size()) && (elemIdx < elems.size()); ++ai) {
        APValue ev;
        if (!evalExpr(elems[elemIdx], frame, ev) || !convertAPValue(ev, elemT, ev)) {
            return false;
        }
        outArr.elements[ai] = std::move(ev);
        ++elemIdx;
    }
    return true;
}

bool ConstEvalVM::initAggregateSingleField(
    const compiler::parse::StructField& field, compiler::parse::Expr* elem, EvalFrame& frame, APValue& outVal)
{
    if (field.type.isReference || field.type.isRvalueRef) {
        ConstEvalLValue lv;
        if (!evalLValue(elem, frame, lv)) {
            return false;
        }
        outVal = APValue::makePointer(lv.objectId, lv.path, field.type);
        stampGlobalPointer(outVal);
        return true;
    }
    return evalExpr(elem, frame, outVal) && convertAPValue(outVal, field.type, outVal);
}

bool ConstEvalVM::applyAggregateInit(const compiler::parse::StructDecl* sd, const compiler::parse::Type& structType,
    const std::vector<compiler::parse::Expr*>& elems, EvalFrame& frame, APValue& outStruct)
{
    if (sd == nullptr) {
        return false;
    }
    outStruct = initDefaultValue(structType, true);
    if (sd->isUnion) {
        return applyUnionAggregateInit(sd, elems, frame, outStruct);
    }
    size_t elemIdx  = 0;
    size_t fieldIdx = 0;
    for (; (fieldIdx < sd->fields.size()) && (elemIdx < elems.size()); ++fieldIdx) {
        const compiler::parse::StructField& field = sd->fields[fieldIdx];
        APValue fv;
        if (field.type.isArray() && !field.type.isPointer() && !field.type.isReference) {
            if (!initAggregateArrayField(field, elems, elemIdx, frame, fv)) {
                return false;
            }
        } else {
            if (!initAggregateSingleField(field, elems[elemIdx], frame, fv)) {
                return false;
            }
            ++elemIdx;
        }
        outStruct.fields[field.name] = std::move(fv);
    }
    if (elemIdx < elems.size()) {
        return false;
    }
    return applyDefaultMemberInits(structType, outStruct, frame, fieldIdx);
}

/// @endcond

} // namespace compiler::sema
