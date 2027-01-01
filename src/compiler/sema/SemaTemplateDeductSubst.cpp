/**
 * @file SemaTemplateDeductSubst.cpp
 * @brief Template type key formatting and iterative type substitution.
 */
#include "SemaTemplateDeductInternal.hpp"

namespace compiler::sema {
namespace detail {

/// @cond INTERNAL

namespace {

struct ScalarBaseNameEntry {
    compiler::parse::BaseTypeKind kind;
    const char* name;
};

const char* scalarBaseTypeName(compiler::parse::BaseTypeKind kind, bool isLongLong)
{
    using B = compiler::parse::BaseTypeKind;
    if (kind == B::Int64) {
        return isLongLong ? "int64_ll" : "int64";
    }
    if (kind == B::UInt64) {
        return isLongLong ? "uint64_ll" : "uint64";
    }
    static const ScalarBaseNameEntry kTable[] = {
        { B::Void, "void" },
        { B::Bool, "bool" },
        { B::Int8, "int8" },
        { B::UInt8, "uint8" },
        { B::Int16, "int16" },
        { B::UInt16, "uint16" },
        { B::Int32, "int32" },
        { B::UInt32, "uint32" },
        { B::Float32, "float" },
        { B::Float64, "double" },
        { B::LongDouble, "long double" },
        { B::Char8, "char8_t" },
        { B::Char16, "char16_t" },
        { B::Char32, "char32_t" },
        { B::Wchar, "wchar_t" },
        { B::NullPtr, "nullptr_t" },
        { B::Auto, "auto" },
    };
    for (const ScalarBaseNameEntry& entry : kTable) {
        if (entry.kind == kind) {
            return entry.name;
        }
    }
    return nullptr;
}

} // namespace

void appendFunctionBaseKey(const compiler::parse::Type& t, std::string& s, const compiler::parse::TypeSystem* ts)
{
    if ((ts != nullptr) && t.canonicalType.isValid()) {
        const compiler::parse::QualType baseQt = unwrapToCanonicalBase(*ts, t.canonicalType);
        if (baseQt.isValid() && (ts->nodeOf(baseQt.id).kind == compiler::parse::TypeNodeKind::Function)) {
            appendCanonicalFunctionKey(*ts, ts->nodeOf(baseQt.id), s);
            return;
        }
    }
    s.append("fn");
    if (t.canonicalType.isValid()) {
        s.push_back('#');
        s.append(std::to_string(t.canonicalType.id));
    }
}

void appendMemberPtrBaseKey(const compiler::parse::Type& t, std::string& s, const compiler::parse::TypeSystem* ts)
{
    if ((ts != nullptr) && t.canonicalType.isValid()) {
        const compiler::parse::QualType baseQt = unwrapToCanonicalBase(*ts, t.canonicalType);
        if (baseQt.isValid() && (ts->nodeOf(baseQt.id).kind == compiler::parse::TypeNodeKind::MemberPointer)) {
            appendCanonicalMemberPtrKey(*ts, t, ts->nodeOf(baseQt.id), s);
            return;
        }
    }
    s.append("memptr<");
    s.append(t.structName);
    if (t.canonicalType.isValid()) {
        s.push_back('#');
        s.append(std::to_string(t.canonicalType.id));
    }
    s.push_back('>');
}

void appendBaseTypeKey(const compiler::parse::Type& t, std::string& s, const compiler::parse::TypeSystem* ts)
{
    const char* scalar = scalarBaseTypeName(t.base, t.isLongLong);
    if (scalar != nullptr) {
        s.append(scalar);
        return;
    }
    if ((t.base == compiler::parse::BaseTypeKind::Struct) || (t.base == compiler::parse::BaseTypeKind::Enum)
        || (t.base == compiler::parse::BaseTypeKind::TemplateParam)) {
        s.append(t.structName);
        return;
    }
    if (t.base == compiler::parse::BaseTypeKind::Function) {
        appendFunctionBaseKey(t, s, ts);
        return;
    }
    if (t.base == compiler::parse::BaseTypeKind::MemberPointer) {
        appendMemberPtrBaseKey(t, s, ts);
    }
}

void appendTypeSuffixKey(const compiler::parse::Type& t, std::string& s)
{
    if (t.isUnboundedArray) {
        s.append("[]");
    } else if (t.arrayLength > 0u) {
        s.push_back('[');
        s.append(std::to_string(t.arrayLength));
        s.push_back(']');
    } else if (!t.arrayLengthParam.empty()) {
        s.push_back('[');
        s.append(t.arrayLengthParam);
        s.push_back(']');
    } else {
        // No array suffix required.
    }
    for (uint8_t i = 0u; i < t.pointerDepth; ++i) {
        s.push_back('*');
    }
    if (t.isReference) {
        s.append(t.isRvalueRef ? "&&" : "&");
    }
}

bool parseU64Exact(std::string_view sv, uint64_t& out)
{
    if (sv.empty()) {
        return false;
    }
    const char* begin                = sv.data();
    const char* end                  = begin + sv.size();
    const std::from_chars_result res = std::from_chars(begin, end, out);
    return (res.ec == std::errc {}) && (res.ptr == end);
}

bool parseI64Exact(std::string_view sv, int64_t& out)
{
    if (sv.empty()) {
        return false;
    }
    const char* begin                = sv.data();
    const char* end                  = begin + sv.size();
    const std::from_chars_result res = std::from_chars(begin, end, out);
    return (res.ec == std::errc {}) && (res.ptr == end);
}

bool lookupPackSize(const std::string& packName, const detail::PackBindings& packs, size_t& outSize)
{
    const std::unordered_map<std::string, std::vector<compiler::parse::Type>>::const_iterator tIt
        = packs.typePacks.find(packName);
    if (tIt != packs.typePacks.end()) {
        outSize = tIt->second.size();
        return true;
    }
    const std::unordered_map<std::string, std::vector<int64_t>>::const_iterator vIt = packs.valPacks.find(packName);
    if (vIt != packs.valPacks.end()) {
        outSize = vIt->second.size();
        return true;
    }
    const std::unordered_map<std::string, std::vector<std::string>>::const_iterator eIt
        = packs.exprParamPacks.find(packName);
    if (eIt != packs.exprParamPacks.end()) {
        outSize = eIt->second.size();
        return true;
    }
    return false;
}

bool lookupTypeOrValPackLen(const compiler::parse::Type& t, const detail::PackBindings& packs, size_t& outPackLen)
{
    const std::string pn = detail::findTypePackName(t, packs);
    if (pn.empty()) {
        return false;
    }
    outPackLen = packs.typePacks.contains(pn) ? packs.typePacks.at(pn).size() : packs.valPacks.at(pn).size();
    return true;
}

namespace {

void resolveArrayBoundFromMaps(compiler::parse::Type& ty, const TypeMap& typeBindings, const ValMap* valBindings)
{
    if ((ty.arrayLength != 0u) || ty.arrayLengthParam.empty()) {
        return;
    }
    if (valBindings != nullptr) {
        const ValMap::const_iterator vit = valBindings->find(ty.arrayLengthParam);
        if ((vit != valBindings->end()) && (vit->second > 0)) {
            ty.arrayLength = static_cast<uint64_t>(vit->second);
            ty.arrayLengthParam.clear();
            ty.canonicalType = compiler::parse::QualType {};
            return;
        }
    }
    const TypeMap::const_iterator tit = typeBindings.find(ty.arrayLengthParam);
    if (tit == typeBindings.end()) {
        return;
    }
    int64_t parsed = 0;
    if (detail::tryParseNonTypeInt(tit->second.structName, parsed) && (parsed > 0)) {
        ty.arrayLength = static_cast<uint64_t>(parsed);
        ty.arrayLengthParam.clear();
        ty.canonicalType = compiler::parse::QualType {};
    }
}

void mergePointerQualifiers(const compiler::parse::Type& t, compiler::parse::Type& out)
{
    if (out.pointerDepth > 0u) {
        // [ISO/IEC 14882:2024 §9.3.4.3] `const T*` with `T = U*` preserves U's pointee qualifiers.
        out.isConst    = t.isConst;
        out.isVolatile = t.isVolatile;
    } else {
        out.isPointeeConst    = out.isPointeeConst || out.isConst || t.isPointeeConst;
        out.isPointeeVolatile = out.isPointeeVolatile || out.isVolatile || t.isPointeeVolatile;
        out.isConst           = t.isConst;
        out.isVolatile        = t.isVolatile;
    }
    out.pointerDepth = static_cast<uint8_t>(out.pointerDepth + t.pointerDepth);
}

void mergeSubstitutedQualifiers(const compiler::parse::Type& t, compiler::parse::Type& out)
{
    if (t.pointerDepth > 0u) {
        mergePointerQualifiers(t, out);
        return;
    }
    if ((out.pointerDepth > 0u) && t.isReference) {
        // [ISO/IEC 14882:2024 §9.3.4.3] `const T&` with `T = U*` is `U* const&`.
        out.isConst    = out.isConst || t.isConst || t.isPointeeConst;
        out.isVolatile = out.isVolatile || t.isVolatile || t.isPointeeVolatile;
        return;
    }
    out.isConst           = out.isConst || t.isConst;
    out.isVolatile        = out.isVolatile || t.isVolatile;
    out.isPointeeConst    = out.isPointeeConst || t.isPointeeConst;
    out.isPointeeVolatile = out.isPointeeVolatile || t.isPointeeVolatile;
}

} // namespace

bool isStructOrTemplateParam(const compiler::parse::Type& t)
{
    return (t.base == compiler::parse::BaseTypeKind::Struct)
        || (t.base == compiler::parse::BaseTypeKind::TemplateParam);
}

namespace {

bool rewriteDependentMemberName(compiler::parse::Type& out, const TypeMap& typeBindings)
{
    const size_t sep = out.structName.find("::");
    if (sep == std::string::npos) {
        return false;
    }
    const std::string head            = out.structName.substr(0u, sep);
    const TypeMap::const_iterator hit = typeBindings.find(head);
    if (hit == typeBindings.end()) {
        return false;
    }
    out.canonicalType = compiler::parse::QualType {};
    if ((hit->second.base == compiler::parse::BaseTypeKind::Struct) && (hit->second.pointerDepth == 0u)) {
        out.structName = hit->second.structName + out.structName.substr(sep);
    } else {
        out.structName = "__dependent_failure::" + out.structName.substr(sep + 2u);
    }
    return true;
}

static bool preservesCanonicalFnOrMemPtr(const compiler::parse::TypeSystem& ts, compiler::parse::QualType qt)
{
    if (!qt.isValid()) {
        return false;
    }
    compiler::parse::QualType cur = qt;
    for (int depth = 0; (depth < 16) && cur.isValid(); ++depth) {
        const compiler::parse::TypeNode& node = ts.nodeOf(cur.id);
        if ((node.kind == compiler::parse::TypeNodeKind::Function)
            || (node.kind == compiler::parse::TypeNodeKind::MemberPointer)) {
            return true;
        }
        if ((node.kind == compiler::parse::TypeNodeKind::Pointer)
            || (node.kind == compiler::parse::TypeNodeKind::LValueRef)
            || (node.kind == compiler::parse::TypeNodeKind::RValueRef)) {
            cur = node.pointee;
            continue;
        }
        break;
    }
    return false;
}

static compiler::parse::QualType wrapCanonicalPointers(
    compiler::parse::TypeSystem& ts, compiler::parse::QualType baseQt, const compiler::parse::Type& t)
{
    compiler::parse::QualType cur = baseQt;
    for (int i = 0; i < t.pointerDepth; ++i) {
        const bool isOuter = (i + 1 == t.pointerDepth) && !t.isReference;
        const compiler::parse::CVQualifiers ptrQuals
            = isOuter ? compiler::parse::CVQualifiers { t.isConst, t.isVolatile } : compiler::parse::CVQualifiers {};
        cur = ts.getPointerTo(cur, ptrQuals);
    }
    return cur;
}

compiler::parse::Type substituteBoundSimpleType(
    const compiler::parse::Type& t, const compiler::parse::Type& bound, const SubstEnv& env)
{
    compiler::parse::Type out = bound;
    out.isPackExpansion       = false;
    mergeSubstitutedQualifiers(t, out);
    const bool keepCanonical = (t.arrayLength == 0u) && t.arrayLengthParam.empty() && (env.owner != nullptr)
        && (env.owner->typeSystem != nullptr)
        && preservesCanonicalFnOrMemPtr(*env.owner->typeSystem, bound.canonicalType);
    if (keepCanonical) {
        out.canonicalType = (t.pointerDepth > 0) ? wrapCanonicalPointers(*env.owner->typeSystem, bound.canonicalType, t)
                                                 : bound.canonicalType;
    } else {
        out.canonicalType = compiler::parse::QualType {};
    }
    detail::applyReferenceCollapsing(bound, t, out);
    if (!t.memberTypeName.empty()) {
        out.memberTypeName = t.memberTypeName;
    }
    if (t.arrayLength > 0u) {
        out.arrayLength = t.arrayLength;
    }
    if (!t.arrayLengthParam.empty()) {
        out.arrayLengthParam = t.arrayLengthParam;
    }
    if (t.arrayLengthExpr != nullptr) {
        out.arrayLengthExpr = t.arrayLengthExpr;
    }
    resolveArrayBoundFromMaps(out, *env.typeBindings, env.valBindings);
    return out;
}

} // namespace

bool trySubstituteSimpleType(const compiler::parse::Type& t, const SubstEnv& env, compiler::parse::Type& outResult)
{
    const bool isSimple
        = isStructOrTemplateParam(t) && !t.hasTemplateArgs && t.templateArgs.empty() && (t.nonTypeExpr == nullptr);
    if (!isSimple) {
        return false;
    }
    const TypeMap::const_iterator it = env.typeBindings->find(t.structName);
    if (it != env.typeBindings->end()) {
        outResult = substituteBoundSimpleType(t, it->second, env);
        return true;
    }
    compiler::parse::Type candidate = t;
    candidate.isPackExpansion       = false;
    if (rewriteDependentMemberName(candidate, *env.typeBindings)) {
        outResult = std::move(candidate);
        return true;
    }
    return false;
}

void buildPendingTypeArgs(
    const std::vector<compiler::parse::Type>& patternArgs, const SubstEnv& env, std::vector<PendingTypeArg>& outPending)
{
    for (const compiler::parse::Type& arg : patternArgs) {
        if (arg.isPackExpansion && (env.packs != nullptr)) {
            const std::string packName = detail::findTypePackName(arg, *env.packs);
            const std::unordered_map<std::string, std::vector<compiler::parse::Type>>::const_iterator packIt
                = env.packs->typePacks.find(packName);
            if (packIt != env.packs->typePacks.end()) {
                for (const compiler::parse::Type& elem : packIt->second) {
                    auto localTypes         = std::make_shared<TypeMap>(*env.typeBindings);
                    (*localTypes)[packName] = elem;
                    PendingTypeArg item;
                    item.pattern                 = arg;
                    item.pattern.isPackExpansion = false;
                    item.envTypes                = std::move(localTypes);
                    item.keepPackExpansion       = false;
                    outPending.push_back(std::move(item));
                }
                continue;
            }
            const std::unordered_map<std::string, std::vector<int64_t>>::const_iterator vpackIt
                = env.packs->valPacks.find(packName);
            if (vpackIt != env.packs->valPacks.end()) {
                for (int64_t val : vpackIt->second) {
                    auto localTypes = std::make_shared<TypeMap>(*env.typeBindings);
                    compiler::parse::Type valT;
                    valT.base               = compiler::parse::BaseTypeKind::TemplateParam;
                    valT.structName         = std::to_string(val);
                    (*localTypes)[packName] = std::move(valT);
                    PendingTypeArg item;
                    item.pattern                 = arg;
                    item.pattern.isPackExpansion = false;
                    item.envTypes                = std::move(localTypes);
                    item.keepPackExpansion       = false;
                    outPending.push_back(std::move(item));
                }
                continue;
            }
        }
        PendingTypeArg item;
        item.pattern                 = arg;
        item.pattern.isPackExpansion = false;
        item.envTypes                = env.typeBindings;
        item.keepPackExpansion       = arg.isPackExpansion;
        outPending.push_back(std::move(item));
    }
}

namespace {

void cloneTypeExprFields(const compiler::parse::Type& src, const SubstEnv& env, compiler::parse::Type& out)
{
    if (env.owner == nullptr) {
        return;
    }
    static const ValMap emptyVals;
    const ValMap& vals = (env.valBindings != nullptr) ? *env.valBindings : emptyVals;
    if (src.nonTypeExpr != nullptr) {
        out.nonTypeExpr = detail::cloneExpr(src.nonTypeExpr, *env.typeBindings, vals, env.owner, env.packs);
    }
    if (src.decltypeExpr != nullptr) {
        out.decltypeExpr = detail::cloneExpr(src.decltypeExpr, *env.typeBindings, vals, env.owner, env.packs);
        out.isDecltypeParenthesized = src.isDecltypeParenthesized;
    }
}

compiler::parse::Type prepareBaseTypeOut(const compiler::parse::Type& t, const SubstEnv& env, bool& outHadArgs)
{
    compiler::parse::Type out = t;
    out.isPackExpansion       = false;
    if (isStructOrTemplateParam(out) && !out.isUnderlyingType) {
        [[maybe_unused]] const bool rewritten = rewriteDependentMemberName(out, *env.typeBindings);
    }
    outHadArgs = t.hasTemplateArgs || !t.templateArgs.empty();
    if (isStructOrTemplateParam(t) && !t.isUnderlyingType && outHadArgs) {
        const TypeMap::const_iterator ttIt = env.typeBindings->find(t.structName);
        if ((ttIt != env.typeBindings->end()) && !ttIt->second.structName.empty()
            && (ttIt->second.structName.find('<') == std::string::npos)) {
            out.structName = ttIt->second.structName;
        }
    }
    return out;
}

bool isCanonicalLeafSubstNode(compiler::parse::TypeNodeKind kind)
{
    return (kind == compiler::parse::TypeNodeKind::Dependent) || (kind == compiler::parse::TypeNodeKind::TemplateParam)
        || (kind == compiler::parse::TypeNodeKind::Record) || (kind == compiler::parse::TypeNodeKind::TemplateSpec);
}

bool isCanonicalUnaryWrapperNode(compiler::parse::TypeNodeKind kind)
{
    return (kind == compiler::parse::TypeNodeKind::Pointer) || (kind == compiler::parse::TypeNodeKind::LValueRef)
        || (kind == compiler::parse::TypeNodeKind::RValueRef) || (kind == compiler::parse::TypeNodeKind::Array);
}

compiler::parse::QualType rebuildUnaryWrapperNode(
    compiler::parse::TypeSystem& ts, const QualSubstFrame& frame, compiler::parse::QualType inner)
{
    const compiler::parse::TypeNodeKind kind = frame.node.kind;
    if (kind == compiler::parse::TypeNodeKind::Pointer) {
        return ts.getPointerTo(inner, frame.qt.quals);
    }
    if (kind == compiler::parse::TypeNodeKind::LValueRef) {
        return ts.getLValueRefTo(inner);
    }
    if (kind == compiler::parse::TypeNodeKind::RValueRef) {
        return ts.getRValueRefTo(inner);
    }
    return ts.getArrayOf(inner, frame.node.arrayLength, frame.node.arrayLengthParam);
}

} // namespace

TypeSubstFrame makeTypeFrame(const compiler::parse::Type& src, const SubstEnv& env)
{
    TypeSubstFrame f;
    f.src = src;
    f.env = env;
    f.out = prepareBaseTypeOut(src, env, f.hadArgs);
    buildPendingTypeArgs(src.templateArgs, env, f.pendingArgs);
    return f;
}

namespace {

TypeSubstFrame makeQualFrame(compiler::parse::QualType qt, const SubstEnv& env)
{
    TypeSubstFrame f;
    f.env          = env;
    f.isQualMode   = true;
    f.qualFrame.qt = qt;
    if (qt.isValid()) {
        f.qualFrame.node = env.owner->typeSystem->nodeOf(qt.id);
    }
    return f;
}

void deliverTypeResult(std::vector<TypeSubstFrame>& stack, compiler::parse::Type done, compiler::parse::Type& rootOut)
{
    if (stack.empty()) {
        rootOut = std::move(done);
        return;
    }
    TypeSubstFrame& parent = stack.back();
    if (parent.isQualMode) {
        compiler::parse::TypeSystem& ts = *parent.env.owner->typeSystem;
        parent.qualResults.push_back(ts.internLegacyType(done));
        if (isCanonicalLeafSubstNode(parent.qualFrame.node.kind)) {
            compiler::parse::Type leg = ts.toLegacyType(parent.qualFrame.qt);
            leg.canonicalType         = compiler::parse::QualType {};
            parent.qualChanged.push_back(!(done == leg));
        } else {
            parent.qualChanged.push_back(true);
        }
        return;
    }
    const PendingTypeArg& pa = parent.pendingArgs[parent.nextArg - 1u];
    if (pa.keepPackExpansion) {
        done.isPackExpansion = true;
    }
    parent.expandedArgs.push_back(std::move(done));
}

void deliverQualResult(std::vector<TypeSubstFrame>& stack, compiler::parse::QualType qt, bool changed)
{
    if (stack.empty()) {
        return;
    }
    TypeSubstFrame& parent = stack.back();
    if (parent.isQualMode) {
        parent.qualResults.push_back(qt);
        parent.qualChanged.push_back(changed);
        return;
    }
    if (changed) {
        parent.out.canonicalType = qt;
    }
}

void expandQualFunctionArgs(TypeSubstFrame& f)
{
    compiler::parse::TypeSystem& ts = *f.env.owner->typeSystem;
    compiler::parse::Type retLeg    = ts.toLegacyType(f.qualFrame.node.returnType);
    retLeg.canonicalType            = compiler::parse::QualType {};
    PendingTypeArg retItem;
    retItem.pattern  = std::move(retLeg);
    retItem.envTypes = f.env.typeBindings;
    f.pendingArgs.push_back(std::move(retItem));
    for (const compiler::parse::QualType pQt : f.qualFrame.node.paramTypes) {
        compiler::parse::Type pLeg = ts.toLegacyType(pQt);
        pLeg.canonicalType         = compiler::parse::QualType {};
        if (pLeg.isPackExpansion && (f.env.packs != nullptr)) {
            const std::string packName = detail::findTypePackName(pLeg, *f.env.packs);
            const std::unordered_map<std::string, std::vector<compiler::parse::Type>>::const_iterator pit
                = f.env.packs->typePacks.find(packName);
            if (pit != f.env.packs->typePacks.end()) {
                for (const compiler::parse::Type& elem : pit->second) {
                    auto localTypes         = std::make_shared<TypeMap>(*f.env.typeBindings);
                    (*localTypes)[packName] = elem;
                    PendingTypeArg pi;
                    pi.pattern                 = pLeg;
                    pi.pattern.isPackExpansion = false;
                    pi.envTypes                = std::move(localTypes);
                    f.pendingArgs.push_back(std::move(pi));
                }
                continue;
            }
        }
        PendingTypeArg pi;
        pi.pattern  = std::move(pLeg);
        pi.envTypes = f.env.typeBindings;
        f.pendingArgs.push_back(std::move(pi));
    }
}

void expandQualFrameChildren(TypeSubstFrame& f)
{
    f.qualFrame.expanded                  = true;
    const compiler::parse::TypeNode& node = f.qualFrame.node;
    if (!f.qualFrame.qt.isValid()) {
        return;
    }
    if (isCanonicalUnaryWrapperNode(node.kind)) {
        const compiler::parse::QualType child
            = (node.kind == compiler::parse::TypeNodeKind::Array) ? node.elementType : node.pointee;
        f.qualFrame.children.push_back(child);
        return;
    }
    compiler::parse::TypeSystem& ts = *f.env.owner->typeSystem;
    if (node.kind == compiler::parse::TypeNodeKind::Function) {
        expandQualFunctionArgs(f);
        return;
    }
    if (node.kind == compiler::parse::TypeNodeKind::MemberPointer) {
        compiler::parse::Type clsLeg = ts.toLegacyType(node.classType);
        compiler::parse::Type memLeg = ts.toLegacyType(node.memberType);
        clsLeg.canonicalType         = compiler::parse::QualType {};
        memLeg.canonicalType         = compiler::parse::QualType {};
        PendingTypeArg cItem;
        cItem.pattern  = std::move(clsLeg);
        cItem.envTypes = f.env.typeBindings;
        PendingTypeArg mItem;
        mItem.pattern  = std::move(memLeg);
        mItem.envTypes = f.env.typeBindings;
        f.pendingArgs.push_back(std::move(cItem));
        f.pendingArgs.push_back(std::move(mItem));
        return;
    }
    if (isCanonicalLeafSubstNode(node.kind)) {
        compiler::parse::Type leg = ts.toLegacyType(f.qualFrame.qt);
        leg.canonicalType         = compiler::parse::QualType {};
        PendingTypeArg item;
        item.pattern  = std::move(leg);
        item.envTypes = f.env.typeBindings;
        f.pendingArgs.push_back(std::move(item));
    }
}

std::pair<compiler::parse::QualType, bool> finalizeQualFunctionOrMember(
    compiler::parse::TypeSystem& ts, const TypeSubstFrame& f)
{
    const compiler::parse::TypeNode& node = f.qualFrame.node;
    if ((node.kind == compiler::parse::TypeNodeKind::Function) && !f.qualResults.empty()) {
        const compiler::parse::QualType newRet = f.qualResults[0];
        std::vector<compiler::parse::QualType> newParams(f.qualResults.begin() + 1, f.qualResults.end());
        if ((newRet != node.returnType) || (newParams != node.paramTypes)) {
            return { ts.getFunctionType(newRet, std::move(newParams), node.isVariadic, node.isNoexcept,
                         node.methodQuals, node.refQual),
                true };
        }
        return { f.qualFrame.qt, false };
    }
    if ((node.kind == compiler::parse::TypeNodeKind::MemberPointer) && (f.qualResults.size() == 2u)) {
        if ((f.qualResults[0] != node.classType) || (f.qualResults[1] != node.memberType)) {
            return { ts.getMemberPointerTo(f.qualResults[0], f.qualResults[1], f.qualFrame.qt.quals), true };
        }
        return { f.qualFrame.qt, false };
    }
    return { f.qualFrame.qt, false };
}

std::pair<compiler::parse::QualType, bool> finalizeQualFrame(const TypeSubstFrame& f)
{
    if (!f.qualFrame.qt.isValid()) {
        return { f.qualFrame.qt, false };
    }
    compiler::parse::TypeSystem& ts       = *f.env.owner->typeSystem;
    const compiler::parse::TypeNode& node = f.qualFrame.node;
    if (isCanonicalUnaryWrapperNode(node.kind) && !f.qualResults.empty()) {
        if (f.qualChanged[0]) {
            return { rebuildUnaryWrapperNode(ts, f.qualFrame, f.qualResults[0]), true };
        }
        return { f.qualFrame.qt, false };
    }
    if ((node.kind == compiler::parse::TypeNodeKind::Function)
        || (node.kind == compiler::parse::TypeNodeKind::MemberPointer)) {
        return finalizeQualFunctionOrMember(ts, f);
    }
    if (isCanonicalLeafSubstNode(node.kind) && !f.qualResults.empty()) {
        const bool leafChanged = f.qualChanged[0];
        if (leafChanged) {
            return { f.qualResults[0], true };
        }
    }
    return { f.qualFrame.qt, false };
}

} // namespace

void stepQualFrame(std::vector<TypeSubstFrame>& stack)
{
    TypeSubstFrame& f = stack.back();
    if (!f.qualFrame.expanded) {
        expandQualFrameChildren(f);
    }
    if (f.qualFrame.nextChild < f.qualFrame.children.size()) {
        const compiler::parse::QualType child = f.qualFrame.children[f.qualFrame.nextChild++];
        const SubstEnv childEnv               = f.env;
        stack.push_back(makeQualFrame(child, childEnv));
        return;
    }
    if (f.nextArg < f.pendingArgs.size()) {
        const PendingTypeArg pa = f.pendingArgs[f.nextArg++];
        SubstEnv childEnv       = f.env;
        childEnv.typeBindings   = pa.envTypes;
        compiler::parse::Type simpleOut;
        if (trySubstituteSimpleType(pa.pattern, childEnv, simpleOut)) {
            compiler::parse::Type dummy;
            deliverTypeResult(stack, std::move(simpleOut), dummy);
            return;
        }
        stack.push_back(makeTypeFrame(pa.pattern, childEnv));
        return;
    }
    const auto [resQt, resChanged] = finalizeQualFrame(f);
    stack.pop_back();
    deliverQualResult(stack, resQt, resChanged);
}

void stepTypeFrame(std::vector<TypeSubstFrame>& stack, compiler::parse::Type& rootOut)
{
    TypeSubstFrame& f = stack.back();
    if (f.nextArg < f.pendingArgs.size()) {
        const PendingTypeArg pa = f.pendingArgs[f.nextArg++];
        SubstEnv childEnv       = f.env;
        childEnv.typeBindings   = pa.envTypes;
        compiler::parse::Type simpleOut;
        if (trySubstituteSimpleType(pa.pattern, childEnv, simpleOut)) {
            deliverTypeResult(stack, std::move(simpleOut), rootOut);
            return;
        }
        stack.push_back(makeTypeFrame(pa.pattern, childEnv));
        return;
    }
    if (!f.qualPending) {
        f.qualPending         = true;
        f.out.templateArgs    = std::move(f.expandedArgs);
        f.out.hasTemplateArgs = f.hadArgs;
        cloneTypeExprFields(f.src, f.env, f.out);
        resolveArrayBoundFromMaps(f.out, *f.env.typeBindings, f.env.valBindings);
        if (f.out.canonicalType.isValid() && (f.env.owner != nullptr) && (f.env.owner->typeSystem != nullptr)) {
            const compiler::parse::QualType qt = f.out.canonicalType;
            const SubstEnv childEnv            = f.env;
            stack.push_back(makeQualFrame(qt, childEnv));
            return;
        }
    }
    compiler::parse::Type done = std::move(f.out);
    if ((done.base == compiler::parse::BaseTypeKind::MemberPointer) && !done.structName.empty()) {
        const TypeMap::const_iterator mIt = f.env.typeBindings->find(done.structName);
        if ((mIt != f.env.typeBindings->end()) && !mIt->second.structName.empty()) {
            done.structName = mIt->second.structName;
        }
    }
    stack.pop_back();
    deliverTypeResult(stack, std::move(done), rootOut);
}

/// @endcond

} // namespace detail
} // namespace compiler::sema
