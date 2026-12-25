/**
 * @file TypeSystemQueries.cpp
 * @brief Qualification conversion, layout, formatting, and legacy bridging for TypeSystem.
 */
#include "TypeSystemInternal.hpp"

#include <array>
#include <type_traits>

namespace compiler::parse {

namespace {

/**
 * @brief Return the C++ source name for a BuiltinTypeKind.
 * @param kind Built-in scalar kind.
 * @return Printable C++ keyword string.
 */
std::string_view builtinName(BuiltinTypeKind kind)
{
    static const std::array<std::string_view, 21> kNames = { {
        "void", // Void
        "bool", // Bool
        "char", // Char
        "signed char", // SignedChar
        "unsigned char", // UnsignedChar
        "char8_t", // Char8
        "char16_t", // Char16
        "char32_t", // Char32
        "wchar_t", // Wchar
        "short", // Short
        "unsigned short", // UShort
        "int", // Int
        "unsigned int", // UInt
        "long", // Long
        "unsigned long", // ULong
        "long long", // LongLong
        "unsigned long long", // ULongLong
        "float", // Float32
        "double", // Float64
        "long double", // LongDouble
        "std::nullptr_t", // NullPtr
    } };
    const size_t idx                                     = static_cast<size_t>(kind);
    return (idx < kNames.size()) ? kNames[idx] : "int";
}

std::pair<uint64_t, uint64_t> builtinSizeAndAlign(BuiltinTypeKind kind)
{
    static const std::array<std::pair<uint64_t, uint64_t>, 21> kTable = { {
        std::pair<uint64_t, uint64_t> { 0, 1 }, // Void
        std::pair<uint64_t, uint64_t> { 1, 1 }, // Bool
        std::pair<uint64_t, uint64_t> { 1, 1 }, // Char
        std::pair<uint64_t, uint64_t> { 1, 1 }, // SignedChar
        std::pair<uint64_t, uint64_t> { 1, 1 }, // UnsignedChar
        std::pair<uint64_t, uint64_t> { 1, 1 }, // Char8
        std::pair<uint64_t, uint64_t> { 2, 2 }, // Char16
        std::pair<uint64_t, uint64_t> { 4, 4 }, // Char32
        std::pair<uint64_t, uint64_t> { 4, 4 }, // Wchar
        std::pair<uint64_t, uint64_t> { 2, 2 }, // Short
        std::pair<uint64_t, uint64_t> { 2, 2 }, // UShort
        std::pair<uint64_t, uint64_t> { 4, 4 }, // Int
        std::pair<uint64_t, uint64_t> { 4, 4 }, // UInt
        std::pair<uint64_t, uint64_t> { 8, 8 }, // Long
        std::pair<uint64_t, uint64_t> { 8, 8 }, // ULong
        std::pair<uint64_t, uint64_t> { 8, 8 }, // LongLong
        std::pair<uint64_t, uint64_t> { 8, 8 }, // ULongLong
        std::pair<uint64_t, uint64_t> { 4, 4 }, // Float32
        std::pair<uint64_t, uint64_t> { 8, 8 }, // Float64
        std::pair<uint64_t, uint64_t> { 16, 16 }, // LongDouble
        std::pair<uint64_t, uint64_t> { 8, 8 }, // NullPtr
    } };
    const size_t idx                                                  = static_cast<size_t>(kind);
    return (idx < kTable.size()) ? kTable[idx] : std::pair<uint64_t, uint64_t> { 8, 8 };
}

bool stepQualificationPair(const TypeNode& sn, const TypeNode& dn, QualType& curSrc, QualType& curDst, bool& mismatch)
{
    if ((sn.kind == TypeNodeKind::Pointer) && (dn.kind == TypeNodeKind::Pointer)) {
        curSrc = sn.pointee;
        curDst = dn.pointee;
        return true;
    }
    if ((sn.kind == TypeNodeKind::Array) && (dn.kind == TypeNodeKind::Array)) {
        if ((dn.arrayLength != 0) && (sn.arrayLength != dn.arrayLength)) {
            mismatch = true;
            return false;
        }
        curSrc = sn.elementType;
        curDst = dn.elementType;
        return true;
    }
    if ((sn.kind == TypeNodeKind::MemberPointer) && (dn.kind == TypeNodeKind::MemberPointer)) {
        if (sn.classType != dn.classType) {
            mismatch = true;
            return false;
        }
        curSrc = sn.memberType;
        curDst = dn.memberType;
        return true;
    }
    return false;
}

bool checkQualificationCvLevels(const std::vector<CVQualifiers>& srcCvs, const std::vector<CVQualifiers>& dstCvs)
{
    for (size_t i = 1; i < srcCvs.size(); ++i) {
        if ((srcCvs[i].isConst && !dstCvs[i].isConst) || (srcCvs[i].isVolatile && !dstCvs[i].isVolatile)) {
            return false;
        }
        if (srcCvs[i] != dstCvs[i]) {
            for (size_t j = 1; j < i; ++j) {
                if (!dstCvs[j].isConst) {
                    return false;
                }
            }
        }
    }
    return true;
}

std::pair<uint64_t, uint64_t> arraySizeAndAlign(const TypeSystem& ts, QualType qt)
{
    uint64_t multiplier = 1;
    QualType cur        = qt;
    while (cur.isValid() && (ts.kindOf(cur) == TypeNodeKind::Array)) {
        const TypeNode& arr = ts.nodeOf(cur.id);
        multiplier *= arr.arrayLength;
        cur = arr.elementType;
    }
    const std::pair<uint64_t, uint64_t> elem = ts.scalarSizeAndAlign(cur);
    return { elem.first * multiplier, elem.second };
}

std::string formatQualPrefix(CVQualifiers quals)
{
    std::string prefix;
    if (quals.isConst) {
        prefix.append("const ");
    }
    if (quals.isVolatile) {
        prefix.append("volatile ");
    }
    return prefix;
}

std::string formatFunctionNode(const TypeSystem& ts, const TypeNode& node)
{
    std::string out = ts.formatType(node.returnType) + "(";
    for (size_t i = 0; i < node.paramTypes.size(); ++i) {
        if (i > 0) {
            out.append(", ");
        }
        out.append(ts.formatType(node.paramTypes[i]));
    }
    if (node.isVariadic) {
        out.append(node.paramTypes.empty() ? "..." : ", ...");
    }
    out.push_back(')');
    return out;
}

std::string formatTemplateNode(const TypeSystem& ts, const std::string& prefix, const TypeNode& node)
{
    std::string out = prefix + node.name + "<";
    for (size_t i = 0; i < node.templateArgs.size(); ++i) {
        if (i > 0) {
            out.append(", ");
        }
        out.append(ts.formatType(node.templateArgs[i]));
    }
    out.push_back('>');
    if (!node.memberName.empty()) {
        out.append("::" + node.memberName);
    }
    return out;
}

std::string formatNamedOrSpecialNode(const TypeSystem& ts, const std::string& prefix, const TypeNode& node)
{
    switch (node.kind) {
    case TypeNodeKind::Record:
    case TypeNodeKind::Enum:
    case TypeNodeKind::TemplateParam:
        return prefix + node.name;
    case TypeNodeKind::TemplateSpec:
    case TypeNodeKind::Dependent:
        return formatTemplateNode(ts, prefix, node);
    case TypeNodeKind::PackExpansion:
        return ts.formatType(node.pointee) + "...";
    case TypeNodeKind::Auto:
        return prefix + (node.isAutoDecltype ? "decltype(auto)" : "auto");
    case TypeNodeKind::Decltype:
        return prefix + "decltype(" + node.decltypeExprText + ")";
    default:
        break;
    }
    return "<unknown>";
}

bool builtinFromLegacyBase(BaseTypeKind base, BuiltinTypeKind& outBuiltin)
{
    struct Mapping {
        bool valid { false };
        BuiltinTypeKind kind { BuiltinTypeKind::Int };
    };
    static const std::array<Mapping, 24> kMap = { {
        Mapping { .valid = true, .kind = BuiltinTypeKind::Void }, // Void
        Mapping { .valid = true, .kind = BuiltinTypeKind::Bool }, // Bool
        Mapping { .valid = true, .kind = BuiltinTypeKind::SignedChar }, // Int8
        Mapping { .valid = true, .kind = BuiltinTypeKind::UnsignedChar }, // UInt8
        Mapping { .valid = true, .kind = BuiltinTypeKind::Short }, // Int16
        Mapping { .valid = true, .kind = BuiltinTypeKind::UShort }, // UInt16
        Mapping { .valid = true, .kind = BuiltinTypeKind::Int }, // Int32
        Mapping { .valid = true, .kind = BuiltinTypeKind::UInt }, // UInt32
        Mapping { .valid = true, .kind = BuiltinTypeKind::Long }, // Int64
        Mapping { .valid = true, .kind = BuiltinTypeKind::ULong }, // UInt64
        Mapping { .valid = true, .kind = BuiltinTypeKind::Float32 }, // Float32
        Mapping { .valid = true, .kind = BuiltinTypeKind::Float64 }, // Float64
        Mapping { .valid = true, .kind = BuiltinTypeKind::NullPtr }, // NullPtr
        Mapping { .valid = false, .kind = BuiltinTypeKind::Int }, // Struct
        Mapping { .valid = false, .kind = BuiltinTypeKind::Int }, // Enum
        Mapping { .valid = false, .kind = BuiltinTypeKind::Int }, // TemplateParam
        Mapping { .valid = false, .kind = BuiltinTypeKind::Int }, // Auto
        Mapping { .valid = true, .kind = BuiltinTypeKind::Char8 }, // Char8
        Mapping { .valid = true, .kind = BuiltinTypeKind::Char16 }, // Char16
        Mapping { .valid = true, .kind = BuiltinTypeKind::Char32 }, // Char32
        Mapping { .valid = true, .kind = BuiltinTypeKind::Wchar }, // Wchar
        Mapping { .valid = true, .kind = BuiltinTypeKind::LongDouble }, // LongDouble
        Mapping { .valid = false, .kind = BuiltinTypeKind::Int }, // Function
        Mapping { .valid = false, .kind = BuiltinTypeKind::Int }, // MemberPointer
    } };
    const size_t idx                          = static_cast<size_t>(base);
    if ((idx < kMap.size()) && kMap[idx].valid) {
        outBuiltin = kMap[idx].kind;
        return true;
    }
    return false;
}

QualType internLegacyRecordLike(TypeSystem& ts, const Type& legacy, CVQualifiers baseQuals)
{
    if (!legacy.hasTemplateArgs && legacy.templateArgs.empty() && legacy.memberTypeName.empty()) {
        return ts.getRecordType(legacy.structName, baseQuals);
    }
    std::vector<QualType> args;
    args.reserve(legacy.templateArgs.size());
    for (const Type& arg : legacy.templateArgs) {
        args.push_back(ts.internLegacyType(arg));
    }
    return ts.getTemplateSpecType(
        legacy.structName, std::move(args), legacy.memberTypeName, legacy.hasTemplateArgs, baseQuals);
}

QualType internLegacyBase(TypeSystem& ts, const Type& legacy, CVQualifiers baseQuals)
{
    BuiltinTypeKind builtin = BuiltinTypeKind::Int;
    if (builtinFromLegacyBase(legacy.base, builtin)) {
        return ts.getBuiltin(builtin, baseQuals);
    }
    switch (legacy.base) {
    case BaseTypeKind::Enum:
        return ts.getEnumType(legacy.structName, baseQuals);
    case BaseTypeKind::TemplateParam:
        return ts.getTemplateParamType(legacy.structName, baseQuals);
    case BaseTypeKind::Auto:
        return ts.getAutoType(false, baseQuals);
    case BaseTypeKind::Struct:
    case BaseTypeKind::Function:
    case BaseTypeKind::MemberPointer:
        return internLegacyRecordLike(ts, legacy, baseQuals);
    default:
        return QualType {};
    }
}

QualType wrapLegacyModifiers(TypeSystem& ts, QualType baseQt, const Type& legacy)
{
    QualType cur = baseQt;
    if ((legacy.arrayLength > 0) || !legacy.arrayLengthParam.empty()) {
        cur = ts.getArrayOf(cur, legacy.arrayLength, legacy.arrayLengthParam);
    }
    for (uint8_t i = 0; i < legacy.pointerDepth; ++i) {
        const CVQualifiers ptrQuals = ((i + 1 == legacy.pointerDepth) && !legacy.isReference)
            ? CVQualifiers { legacy.isConst, legacy.isVolatile }
            : CVQualifiers {};
        cur                         = ts.getPointerTo(cur, ptrQuals);
    }
    if (legacy.isReference) {
        cur = legacy.isRvalueRef ? ts.getRValueRefTo(cur) : ts.getLValueRefTo(cur);
    }
    if (legacy.isPackExpansion) {
        cur = ts.getPackExpansionType(cur);
    }
    return cur;
}

BaseTypeKind legacyBaseFromBuiltin(BuiltinTypeKind builtin)
{
    static const std::array<BaseTypeKind, 21> kMap = { {
        BaseTypeKind::Void, // Void
        BaseTypeKind::Bool, // Bool
        BaseTypeKind::Int8, // Char
        BaseTypeKind::Int8, // SignedChar
        BaseTypeKind::UInt8, // UnsignedChar
        BaseTypeKind::Char8, // Char8
        BaseTypeKind::Char16, // Char16
        BaseTypeKind::Char32, // Char32
        BaseTypeKind::Wchar, // Wchar
        BaseTypeKind::Int16, // Short
        BaseTypeKind::UInt16, // UShort
        BaseTypeKind::Int32, // Int
        BaseTypeKind::UInt32, // UInt
        BaseTypeKind::Int64, // Long
        BaseTypeKind::UInt64, // ULong
        BaseTypeKind::Int64, // LongLong
        BaseTypeKind::UInt64, // ULongLong
        BaseTypeKind::Float32, // Float32
        BaseTypeKind::Float64, // Float64
        BaseTypeKind::LongDouble, // LongDouble
        BaseTypeKind::NullPtr, // NullPtr
    } };
    const size_t idx                               = static_cast<size_t>(builtin);
    return (idx < kMap.size()) ? kMap[idx] : BaseTypeKind::Int32;
}

QualType unwrapLegacyModifiers(const TypeSystem& ts, QualType qt, Type& out)
{
    QualType cur = qt;
    if (ts.kindOf(cur) == TypeNodeKind::PackExpansion) {
        out.isPackExpansion = true;
        cur                 = ts.nodeOf(cur.id).pointee;
    }
    if (ts.isReference(cur)) {
        out.isReference = true;
        out.isRvalueRef = ts.isRValueRef(cur);
        cur             = ts.nodeOf(cur.id).pointee;
    }
    bool topSet = false;
    while (ts.isPointer(cur)) {
        if (!topSet && !out.isReference) {
            out.isConst    = cur.quals.isConst;
            out.isVolatile = cur.quals.isVolatile;
            topSet         = true;
        }
        ++out.pointerDepth;
        cur = ts.nodeOf(cur.id).pointee;
    }
    if (ts.isArray(cur)) {
        const TypeNode& arr  = ts.nodeOf(cur.id);
        out.arrayLength      = arr.arrayLength;
        out.arrayLengthParam = arr.arrayLengthParam;
        cur                  = arr.elementType;
    }
    return cur;
}

void assignLegacyTemplateSpec(const TypeSystem& ts, const TypeNode& baseNode, Type& out)
{
    out.base            = BaseTypeKind::Struct;
    out.structName      = baseNode.name;
    out.memberTypeName  = baseNode.memberName;
    out.hasTemplateArgs = baseNode.hasTemplateArgs;
    for (const QualType& arg : baseNode.templateArgs) {
        out.templateArgs.push_back(ts.toLegacyType(arg));
    }
}

void assignLegacyBaseNode(const TypeSystem& ts, const TypeNode& baseNode, Type& out)
{
    switch (baseNode.kind) {
    case TypeNodeKind::Builtin:
        out.base = legacyBaseFromBuiltin(baseNode.builtin);
        break;
    case TypeNodeKind::Record:
        out.base       = BaseTypeKind::Struct;
        out.structName = baseNode.name;
        break;
    case TypeNodeKind::Enum:
        out.base       = BaseTypeKind::Enum;
        out.structName = baseNode.name;
        break;
    case TypeNodeKind::TemplateParam:
        out.base       = BaseTypeKind::TemplateParam;
        out.structName = baseNode.name;
        break;
    case TypeNodeKind::TemplateSpec:
    case TypeNodeKind::Dependent:
        assignLegacyTemplateSpec(ts, baseNode, out);
        break;
    case TypeNodeKind::Auto:
        out.base = BaseTypeKind::Auto;
        break;
    case TypeNodeKind::Function:
        out.base = BaseTypeKind::Function;
        break;
    case TypeNodeKind::MemberPointer:
        out.base = BaseTypeKind::MemberPointer;
        break;
    default:
        out.base = BaseTypeKind::Int32;
        break;
    }
}

} // namespace

bool TypeSystem::multiLevelQualificationConvertible(QualType src, QualType dst) const
{
    if (!src.isValid() || !dst.isValid()) {
        return false;
    }
    if (src == dst) {
        return true;
    }
    // [ISO/IEC 14882:2024 §7.3.6] Collect qualification-decomposition cv vectors across pointers and arrays.
    std::vector<CVQualifiers> srcCvs;
    std::vector<CVQualifiers> dstCvs;
    QualType curSrc = src;
    QualType curDst = dst;
    bool mismatch   = false;
    while (true) {
        srcCvs.push_back(curSrc.quals);
        dstCvs.push_back(curDst.quals);
        if (!stepQualificationPair(nodeOf(curSrc.id), nodeOf(curDst.id), curSrc, curDst, mismatch)) {
            break;
        }
    }
    if (mismatch || (curSrc.id != curDst.id)) {
        return false;
    }
    return checkQualificationCvLevels(srcCvs, dstCvs);
}

std::pair<uint64_t, uint64_t> TypeSystem::scalarSizeAndAlign(QualType qt) const
{
    if (!qt.isValid()) {
        return { 8, 8 };
    }
    const TypeNode& n = nodeOf(qt.id);
    switch (n.kind) {
    case TypeNodeKind::Builtin:
        return builtinSizeAndAlign(n.builtin);
    case TypeNodeKind::Pointer:
    case TypeNodeKind::LValueRef:
    case TypeNodeKind::RValueRef:
        return { 8, 8 };
    case TypeNodeKind::Array:
        return arraySizeAndAlign(*this, qt);
    case TypeNodeKind::MemberPointer:
        // [Itanium C++ ABI §2.3] Pointer-to-member-function uses two 8-byte fields.
        return isFunction(n.memberType) ? std::pair<uint64_t, uint64_t> { 16, 8 }
                                        : std::pair<uint64_t, uint64_t> { 8, 8 };
    case TypeNodeKind::Enum:
        return { 4, 4 };
    default:
        return { 8, 8 };
    }
}

std::string TypeSystem::formatType(QualType qt) const
{
    if (!qt.isValid()) {
        return "<invalid>";
    }
    const std::string prefix = formatQualPrefix(qt.quals);
    const TypeNode& n        = nodeOf(qt.id);
    switch (n.kind) {
    case TypeNodeKind::Builtin:
        return prefix + std::string(builtinName(n.builtin));
    case TypeNodeKind::Pointer:
        return formatType(n.pointee) + "*" + (qt.quals.empty() ? "" : " " + prefix);
    case TypeNodeKind::LValueRef:
        return formatType(n.pointee) + "&";
    case TypeNodeKind::RValueRef:
        return formatType(n.pointee) + "&&";
    case TypeNodeKind::Array:
        return formatType(n.elementType) + "[" + std::to_string(n.arrayLength) + "]";
    case TypeNodeKind::Function:
        return formatFunctionNode(*this, n);
    case TypeNodeKind::MemberPointer:
        return formatType(n.memberType) + " " + formatType(n.classType) + "::*";
    default:
        return formatNamedOrSpecialNode(*this, prefix, n);
    }
}

QualType TypeSystem::internLegacyType(const Type& legacy)
{
    if (legacy.canonicalType.isValid()) {
        return legacy.canonicalType;
    }
    const CVQualifiers baseQuals = ((legacy.pointerDepth == 0) && !legacy.isReference)
        ? CVQualifiers { legacy.isConst, legacy.isVolatile }
        : CVQualifiers { legacy.isPointeeConst, legacy.isPointeeVolatile };
    const QualType baseQt        = internLegacyBase(*this, legacy, baseQuals);
    return wrapLegacyModifiers(*this, baseQt, legacy);
}

Type TypeSystem::toLegacyType(QualType qt) const
{
    Type out;
    out.canonicalType = qt;
    if (!qt.isValid()) {
        return out;
    }
    const QualType cur = unwrapLegacyModifiers(*this, qt, out);
    if ((out.pointerDepth > 0) || out.isReference) {
        out.isPointeeConst    = cur.quals.isConst;
        out.isPointeeVolatile = cur.quals.isVolatile;
    } else {
        out.isConst    = cur.quals.isConst;
        out.isVolatile = cur.quals.isVolatile;
    }
    assignLegacyBaseNode(*this, nodeOf(cur.id), out);
    return out;
}

} // namespace compiler::parse
