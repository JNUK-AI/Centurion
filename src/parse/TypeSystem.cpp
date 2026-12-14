/**
 * @file TypeSystem.cpp
 * @brief Arena-interned canonical recursive C++23 type graph implementation.
 */
#include "compiler/parse/TypeSystem.hpp"

#include <sstream>

namespace compiler {

namespace {

    /**
     * @brief Encode a QualType as a deterministic key token for structural interning.
     * @param qt Input QualType descriptor.
     * @return Encoded key string containing TypeId and cv flags.
     */
    std::string qualKey(QualType qt)
    {
        std::string s = std::to_string(qt.id);
        if (qt.quals.isConst) {
            s.push_back('c');
        }
        if (qt.quals.isVolatile) {
            s.push_back('v');
        }
        return s;
    }

    /**
     * @brief Return the C++ source name for a BuiltinTypeKind.
     * @param kind Built-in scalar kind.
     * @return Printable C++ keyword string.
     */
    std::string_view builtinName(BuiltinTypeKind kind)
    {
        switch (kind) {
        case BuiltinTypeKind::Void:
            return "void";
        case BuiltinTypeKind::Bool:
            return "bool";
        case BuiltinTypeKind::Char:
            return "char";
        case BuiltinTypeKind::SignedChar:
            return "signed char";
        case BuiltinTypeKind::UnsignedChar:
            return "unsigned char";
        case BuiltinTypeKind::Char8:
            return "char8_t";
        case BuiltinTypeKind::Char16:
            return "char16_t";
        case BuiltinTypeKind::Char32:
            return "char32_t";
        case BuiltinTypeKind::Wchar:
            return "wchar_t";
        case BuiltinTypeKind::Short:
            return "short";
        case BuiltinTypeKind::UShort:
            return "unsigned short";
        case BuiltinTypeKind::Int:
            return "int";
        case BuiltinTypeKind::UInt:
            return "unsigned int";
        case BuiltinTypeKind::Long:
            return "long";
        case BuiltinTypeKind::ULong:
            return "unsigned long";
        case BuiltinTypeKind::LongLong:
            return "long long";
        case BuiltinTypeKind::ULongLong:
            return "unsigned long long";
        case BuiltinTypeKind::Float32:
            return "float";
        case BuiltinTypeKind::Float64:
            return "double";
        case BuiltinTypeKind::LongDouble:
            return "long double";
        case BuiltinTypeKind::NullPtr:
            return "std::nullptr_t";
        }
        return "int";
    }

} // namespace

TypeSystem::TypeSystem()
{
    nodes_.push_back(TypeNode { });
}

QualType TypeSystem::internNode(TypeNode node, const std::string& key, CVQualifiers quals)
{
    const auto it = internTable_.find(key);
    if (it != internTable_.end()) {
        return QualType { it->second, quals };
    }
    const TypeId id = static_cast<TypeId>(nodes_.size());
    nodes_.push_back(std::move(node));
    internTable_.emplace(key, id);
    return QualType { id, quals };
}

QualType TypeSystem::getBuiltin(BuiltinTypeKind kind, CVQualifiers quals)
{
    TypeNode node;
    node.kind = TypeNodeKind::Builtin;
    node.builtin = kind;
    const std::string key = "B:" + std::to_string(static_cast<int>(kind));
    return internNode(std::move(node), key, quals);
}

QualType TypeSystem::getPointerTo(QualType pointee, CVQualifiers quals)
{
    TypeNode node;
    node.kind = TypeNodeKind::Pointer;
    node.pointee = pointee;
    const std::string key = "P:" + qualKey(pointee);
    return internNode(std::move(node), key, quals);
}

QualType TypeSystem::getLValueRefTo(QualType target)
{
    // [ISO/IEC 14882:2024 §9.3.4.3] Any reference combined with & collapses to an lvalue reference.
    if (isReference(target)) {
        const QualType inner = nonReferenceType(target);
        TypeNode node;
        node.kind = TypeNodeKind::LValueRef;
        node.pointee = inner;
        return internNode(std::move(node), "LR:" + qualKey(inner), CVQualifiers { });
    }
    TypeNode node;
    node.kind = TypeNodeKind::LValueRef;
    node.pointee = target;
    return internNode(std::move(node), "LR:" + qualKey(target), CVQualifiers { });
}

QualType TypeSystem::getRValueRefTo(QualType target)
{
    // [ISO/IEC 14882:2024 §9.3.4.3] Lvalue reference plus && collapses to lvalue reference.
    if (isLValueRef(target)) {
        return target;
    }
    if (isRValueRef(target)) {
        return target;
    }
    TypeNode node;
    node.kind = TypeNodeKind::RValueRef;
    node.pointee = target;
    return internNode(std::move(node), "RR:" + qualKey(target), CVQualifiers { });
}

QualType TypeSystem::getArrayOf(QualType elem, uint64_t length, std::string lengthParam)
{
    TypeNode node;
    node.kind = TypeNodeKind::Array;
    node.elementType = elem;
    node.arrayLength = length;
    node.arrayLengthParam = std::move(lengthParam);
    const std::string key = "A:" + qualKey(elem) + ":" + std::to_string(length) + ":" + node.arrayLengthParam;
    return internNode(std::move(node), key, CVQualifiers { });
}

QualType TypeSystem::getFunctionType(
    QualType returnType,
    std::vector<QualType> paramTypes,
    bool isVariadic,
    bool isNoexcept,
    CVQualifiers methodQuals,
    RefQualifier refQual)
{
    std::ostringstream key;
    key << "F:" << qualKey(returnType) << "(";
    for (size_t i = 0; i < paramTypes.size(); ++i) {
        if (i > 0) {
            key << ",";
        }
        key << qualKey(paramTypes[i]);
    }
    key << "):" << (isVariadic ? 1 : 0) << ":" << (isNoexcept ? 1 : 0)
        << ":" << (methodQuals.isConst ? 1 : 0) << (methodQuals.isVolatile ? 1 : 0)
        << ":" << static_cast<int>(refQual);

    TypeNode node;
    node.kind = TypeNodeKind::Function;
    node.returnType = returnType;
    node.paramTypes = std::move(paramTypes);
    node.isVariadic = isVariadic;
    node.isNoexcept = isNoexcept;
    node.methodQuals = methodQuals;
    node.refQual = refQual;
    return internNode(std::move(node), key.str(), CVQualifiers { });
}

QualType TypeSystem::getMemberPointerTo(QualType classType, QualType memberType, CVQualifiers quals)
{
    TypeNode node;
    node.kind = TypeNodeKind::MemberPointer;
    node.classType = classType;
    node.memberType = memberType;
    const std::string key = "M:" + qualKey(classType) + ":" + qualKey(memberType);
    return internNode(std::move(node), key, quals);
}

QualType TypeSystem::getRecordType(std::string qualifiedName, CVQualifiers quals)
{
    const std::string key = "R:" + qualifiedName;
    TypeNode node;
    node.kind = TypeNodeKind::Record;
    node.name = std::move(qualifiedName);
    return internNode(std::move(node), key, quals);
}

QualType TypeSystem::getEnumType(std::string qualifiedName, CVQualifiers quals)
{
    const std::string key = "E:" + qualifiedName;
    TypeNode node;
    node.kind = TypeNodeKind::Enum;
    node.name = std::move(qualifiedName);
    return internNode(std::move(node), key, quals);
}

QualType TypeSystem::getTemplateParamType(std::string name, CVQualifiers quals)
{
    const std::string key = "TP:" + name;
    TypeNode node;
    node.kind = TypeNodeKind::TemplateParam;
    node.name = std::move(name);
    return internNode(std::move(node), key, quals);
}

QualType TypeSystem::getTemplateSpecType(
    std::string name,
    std::vector<QualType> args,
    std::string memberName,
    bool hasTemplateArgs,
    CVQualifiers quals)
{
    std::ostringstream key;
    key << "TS:" << name << "<";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) {
            key << ",";
        }
        key << qualKey(args[i]);
    }
    key << ">:" << (hasTemplateArgs ? 1 : 0) << ":" << memberName;

    TypeNode node;
    node.kind = TypeNodeKind::TemplateSpec;
    node.name = std::move(name);
    node.templateArgs = std::move(args);
    node.hasTemplateArgs = hasTemplateArgs;
    node.memberName = std::move(memberName);
    return internNode(std::move(node), key.str(), quals);
}

QualType TypeSystem::getDependentType(
    std::string qualifiedName,
    std::vector<QualType> args,
    std::string memberName,
    CVQualifiers quals)
{
    std::ostringstream key;
    key << "DEP:" << qualifiedName << "<";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) {
            key << ",";
        }
        key << qualKey(args[i]);
    }
    key << ">:" << memberName;

    TypeNode node;
    node.kind = TypeNodeKind::Dependent;
    node.name = std::move(qualifiedName);
    node.templateArgs = std::move(args);
    node.memberName = std::move(memberName);
    return internNode(std::move(node), key.str(), quals);
}

QualType TypeSystem::getPackExpansionType(QualType pattern)
{
    TypeNode node;
    node.kind = TypeNodeKind::PackExpansion;
    node.pointee = pattern;
    return internNode(std::move(node), "PK:" + qualKey(pattern), CVQualifiers { });
}

QualType TypeSystem::getAutoType(bool isDecltypeAuto, CVQualifiers quals)
{
    TypeNode node;
    node.kind = TypeNodeKind::Auto;
    node.isAutoDecltype = isDecltypeAuto;
    const std::string key = isDecltypeAuto ? "AU:da" : "AU:a";
    return internNode(std::move(node), key, quals);
}

QualType TypeSystem::getDecltypeType(std::string exprText, QualType resolved, CVQualifiers quals)
{
    const std::string key = "DT:" + exprText + ":" + qualKey(resolved);
    TypeNode node;
    node.kind = TypeNodeKind::Decltype;
    node.decltypeExprText = std::move(exprText);
    node.pointee = resolved;
    return internNode(std::move(node), key, quals);
}

size_t TypeSystem::typeCount() const
{
    return nodes_.size();
}

const TypeNode& TypeSystem::nodeOf(TypeId id) const
{
    if (id < nodes_.size()) {
        return nodes_[id];
    }
    return nodes_[0];
}

TypeNodeKind TypeSystem::kindOf(QualType qt) const
{
    return nodeOf(qt.id).kind;
}

bool TypeSystem::isPointer(QualType qt) const
{
    return qt.isValid() && kindOf(qt) == TypeNodeKind::Pointer;
}

bool TypeSystem::isReference(QualType qt) const
{
    if (!qt.isValid()) {
        return false;
    }
    const TypeNodeKind k = kindOf(qt);
    return k == TypeNodeKind::LValueRef || k == TypeNodeKind::RValueRef;
}

bool TypeSystem::isLValueRef(QualType qt) const
{
    return qt.isValid() && kindOf(qt) == TypeNodeKind::LValueRef;
}

bool TypeSystem::isRValueRef(QualType qt) const
{
    return qt.isValid() && kindOf(qt) == TypeNodeKind::RValueRef;
}

bool TypeSystem::isArray(QualType qt) const
{
    return qt.isValid() && kindOf(qt) == TypeNodeKind::Array;
}

bool TypeSystem::isFunction(QualType qt) const
{
    return qt.isValid() && kindOf(qt) == TypeNodeKind::Function;
}

bool TypeSystem::isFunctionPointer(QualType qt) const
{
    return isPointer(qt) && isFunction(nodeOf(qt.id).pointee);
}

bool TypeSystem::isMemberPointer(QualType qt) const
{
    return qt.isValid() && kindOf(qt) == TypeNodeKind::MemberPointer;
}

bool TypeSystem::isIntegral(QualType qt) const
{
    if (!qt.isValid() || kindOf(qt) != TypeNodeKind::Builtin) {
        return false;
    }
    switch (nodeOf(qt.id).builtin) {
    case BuiltinTypeKind::Bool:
    case BuiltinTypeKind::Char:
    case BuiltinTypeKind::SignedChar:
    case BuiltinTypeKind::UnsignedChar:
    case BuiltinTypeKind::Char8:
    case BuiltinTypeKind::Char16:
    case BuiltinTypeKind::Char32:
    case BuiltinTypeKind::Wchar:
    case BuiltinTypeKind::Short:
    case BuiltinTypeKind::UShort:
    case BuiltinTypeKind::Int:
    case BuiltinTypeKind::UInt:
    case BuiltinTypeKind::Long:
    case BuiltinTypeKind::ULong:
    case BuiltinTypeKind::LongLong:
    case BuiltinTypeKind::ULongLong:
        return true;
    default:
        return false;
    }
}

bool TypeSystem::isFloatingPoint(QualType qt) const
{
    if (!qt.isValid() || kindOf(qt) != TypeNodeKind::Builtin) {
        return false;
    }
    const BuiltinTypeKind b = nodeOf(qt.id).builtin;
    return b == BuiltinTypeKind::Float32 || b == BuiltinTypeKind::Float64 || b == BuiltinTypeKind::LongDouble;
}

bool TypeSystem::isArithmetic(QualType qt) const
{
    return isIntegral(qt) || isFloatingPoint(qt);
}

bool TypeSystem::isScalar(QualType qt) const
{
    if (!qt.isValid()) {
        return false;
    }
    if (isArithmetic(qt) || isPointer(qt) || isMemberPointer(qt)) {
        return true;
    }
    const TypeNodeKind k = kindOf(qt);
    return k == TypeNodeKind::Enum || (k == TypeNodeKind::Builtin && nodeOf(qt.id).builtin == BuiltinTypeKind::NullPtr);
}

QualType TypeSystem::pointeeOf(QualType qt) const
{
    if (!qt.isValid()) {
        return QualType { };
    }
    const TypeNode& n = nodeOf(qt.id);
    if (n.kind == TypeNodeKind::Pointer || n.kind == TypeNodeKind::LValueRef || n.kind == TypeNodeKind::RValueRef) {
        return n.pointee;
    }
    if (n.kind == TypeNodeKind::Array) {
        return n.elementType;
    }
    return QualType { };
}

QualType TypeSystem::nonReferenceType(QualType qt) const
{
    if (isReference(qt)) {
        return nodeOf(qt.id).pointee;
    }
    return qt;
}

QualType TypeSystem::decay(QualType qt)
{
    if (!qt.isValid()) {
        return qt;
    }
    // [ISO/IEC 14882:2024 §7.3.2, §7.3.3] Array-to-pointer and function-to-pointer decay.
    if (isArray(qt)) {
        return getPointerTo(nodeOf(qt.id).elementType);
    }
    if (isFunction(qt)) {
        return getPointerTo(qt.unqualified());
    }
    return qt.unqualified();
}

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

    while (true) {
        srcCvs.push_back(curSrc.quals);
        dstCvs.push_back(curDst.quals);

        const TypeNode& sn = nodeOf(curSrc.id);
        const TypeNode& dn = nodeOf(curDst.id);
        if (sn.kind == TypeNodeKind::Pointer && dn.kind == TypeNodeKind::Pointer) {
            curSrc = sn.pointee;
            curDst = dn.pointee;
            continue;
        }
        if (sn.kind == TypeNodeKind::Array && dn.kind == TypeNodeKind::Array) {
            if (dn.arrayLength != 0 && sn.arrayLength != dn.arrayLength) {
                return false;
            }
            curSrc = sn.elementType;
            curDst = dn.elementType;
            continue;
        }
        if (sn.kind == TypeNodeKind::MemberPointer && dn.kind == TypeNodeKind::MemberPointer) {
            if (sn.classType != dn.classType) {
                return false;
            }
            curSrc = sn.memberType;
            curDst = dn.memberType;
            continue;
        }
        break;
    }

    if (curSrc.id != curDst.id) {
        return false;
    }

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

std::pair<uint64_t, uint64_t> TypeSystem::scalarSizeAndAlign(QualType qt) const
{
    if (!qt.isValid()) {
        return { 8, 8 };
    }
    const TypeNode& n = nodeOf(qt.id);
    switch (n.kind) {
    case TypeNodeKind::Builtin:
        switch (n.builtin) {
        case BuiltinTypeKind::Void:
            return { 0, 1 };
        case BuiltinTypeKind::Bool:
        case BuiltinTypeKind::Char:
        case BuiltinTypeKind::SignedChar:
        case BuiltinTypeKind::UnsignedChar:
        case BuiltinTypeKind::Char8:
            return { 1, 1 };
        case BuiltinTypeKind::Short:
        case BuiltinTypeKind::UShort:
        case BuiltinTypeKind::Char16:
            return { 2, 2 };
        case BuiltinTypeKind::Int:
        case BuiltinTypeKind::UInt:
        case BuiltinTypeKind::Char32:
        case BuiltinTypeKind::Wchar:
        case BuiltinTypeKind::Float32:
            return { 4, 4 };
        case BuiltinTypeKind::Long:
        case BuiltinTypeKind::ULong:
        case BuiltinTypeKind::LongLong:
        case BuiltinTypeKind::ULongLong:
        case BuiltinTypeKind::Float64:
        case BuiltinTypeKind::NullPtr:
            return { 8, 8 };
        case BuiltinTypeKind::LongDouble:
            return { 16, 16 };
        }
        return { 8, 8 };
    case TypeNodeKind::Pointer:
    case TypeNodeKind::LValueRef:
    case TypeNodeKind::RValueRef:
        return { 8, 8 };
    case TypeNodeKind::Array: {
        const auto [elemSize, elemAlign] = scalarSizeAndAlign(n.elementType);
        return { elemSize * n.arrayLength, elemAlign };
    }
    case TypeNodeKind::MemberPointer:
        // [Itanium C++ ABI §2.3] Pointer-to-member-function uses two 8-byte fields.
        if (isFunction(n.memberType)) {
            return { 16, 8 };
        }
        return { 8, 8 };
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
    std::string prefix;
    if (qt.quals.isConst) {
        prefix.append("const ");
    }
    if (qt.quals.isVolatile) {
        prefix.append("volatile ");
    }

    const TypeNode& n = nodeOf(qt.id);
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
    case TypeNodeKind::Function: {
        std::string out = formatType(n.returnType) + "(";
        for (size_t i = 0; i < n.paramTypes.size(); ++i) {
            if (i > 0) {
                out.append(", ");
            }
            out.append(formatType(n.paramTypes[i]));
        }
        if (n.isVariadic) {
            out.append(n.paramTypes.empty() ? "..." : ", ...");
        }
        out.push_back(')');
        return out;
    }
    case TypeNodeKind::MemberPointer:
        return formatType(n.memberType) + " " + formatType(n.classType) + "::*";
    case TypeNodeKind::Record:
    case TypeNodeKind::Enum:
    case TypeNodeKind::TemplateParam:
        return prefix + n.name;
    case TypeNodeKind::TemplateSpec:
    case TypeNodeKind::Dependent: {
        std::string out = prefix + n.name + "<";
        for (size_t i = 0; i < n.templateArgs.size(); ++i) {
            if (i > 0) {
                out.append(", ");
            }
            out.append(formatType(n.templateArgs[i]));
        }
        out.push_back('>');
        if (!n.memberName.empty()) {
            out.append("::" + n.memberName);
        }
        return out;
    }
    case TypeNodeKind::PackExpansion:
        return formatType(n.pointee) + "...";
    case TypeNodeKind::Auto:
        return prefix + (n.isAutoDecltype ? "decltype(auto)" : "auto");
    case TypeNodeKind::Decltype:
        return prefix + "decltype(" + n.decltypeExprText + ")";
    }
    return "<unknown>";
}

QualType TypeSystem::internLegacyType(const Type& legacy)
{
    if (legacy.canonicalType.isValid()) {
        return legacy.canonicalType;
    }

    const CVQualifiers baseQuals = (legacy.pointerDepth == 0 && !legacy.isReference)
        ? CVQualifiers { legacy.isConst, legacy.isVolatile }
        : CVQualifiers { legacy.isPointeeConst, legacy.isPointeeVolatile };

    QualType cur;
    switch (legacy.base) {
    case BaseTypeKind::Void:
        cur = getBuiltin(BuiltinTypeKind::Void, baseQuals);
        break;
    case BaseTypeKind::Bool:
        cur = getBuiltin(BuiltinTypeKind::Bool, baseQuals);
        break;
    case BaseTypeKind::Int8:
        cur = getBuiltin(BuiltinTypeKind::SignedChar, baseQuals);
        break;
    case BaseTypeKind::UInt8:
        cur = getBuiltin(BuiltinTypeKind::UnsignedChar, baseQuals);
        break;
    case BaseTypeKind::Int16:
        cur = getBuiltin(BuiltinTypeKind::Short, baseQuals);
        break;
    case BaseTypeKind::UInt16:
        cur = getBuiltin(BuiltinTypeKind::UShort, baseQuals);
        break;
    case BaseTypeKind::Int32:
        cur = getBuiltin(BuiltinTypeKind::Int, baseQuals);
        break;
    case BaseTypeKind::UInt32:
        cur = getBuiltin(BuiltinTypeKind::UInt, baseQuals);
        break;
    case BaseTypeKind::Int64:
        cur = getBuiltin(BuiltinTypeKind::Long, baseQuals);
        break;
    case BaseTypeKind::UInt64:
        cur = getBuiltin(BuiltinTypeKind::ULong, baseQuals);
        break;
    case BaseTypeKind::Float32:
        cur = getBuiltin(BuiltinTypeKind::Float32, baseQuals);
        break;
    case BaseTypeKind::Float64:
        cur = getBuiltin(BuiltinTypeKind::Float64, baseQuals);
        break;
    case BaseTypeKind::LongDouble:
        cur = getBuiltin(BuiltinTypeKind::LongDouble, baseQuals);
        break;
    case BaseTypeKind::Char8:
        cur = getBuiltin(BuiltinTypeKind::Char8, baseQuals);
        break;
    case BaseTypeKind::Char16:
        cur = getBuiltin(BuiltinTypeKind::Char16, baseQuals);
        break;
    case BaseTypeKind::Char32:
        cur = getBuiltin(BuiltinTypeKind::Char32, baseQuals);
        break;
    case BaseTypeKind::Wchar:
        cur = getBuiltin(BuiltinTypeKind::Wchar, baseQuals);
        break;
    case BaseTypeKind::NullPtr:
        cur = getBuiltin(BuiltinTypeKind::NullPtr, baseQuals);
        break;
    case BaseTypeKind::Enum:
        cur = getEnumType(legacy.structName, baseQuals);
        break;
    case BaseTypeKind::TemplateParam:
        cur = getTemplateParamType(legacy.structName, baseQuals);
        break;
    case BaseTypeKind::Auto:
        cur = getAutoType(false, baseQuals);
        break;
    case BaseTypeKind::Struct:
    case BaseTypeKind::Function:
    case BaseTypeKind::MemberPointer:
        if (legacy.hasTemplateArgs || !legacy.templateArgs.empty() || !legacy.memberTypeName.empty()) {
            std::vector<QualType> args;
            args.reserve(legacy.templateArgs.size());
            for (const Type& arg : legacy.templateArgs) {
                args.push_back(internLegacyType(arg));
            }
            cur = getTemplateSpecType(legacy.structName, std::move(args), legacy.memberTypeName, legacy.hasTemplateArgs, baseQuals);
        } else {
            cur = getRecordType(legacy.structName, baseQuals);
        }
        break;
    }

    if (legacy.arrayLength > 0 || !legacy.arrayLengthParam.empty()) {
        cur = getArrayOf(cur, legacy.arrayLength, legacy.arrayLengthParam);
    }
    for (uint8_t i = 0; i < legacy.pointerDepth; ++i) {
        const CVQualifiers ptrQuals = (i + 1 == legacy.pointerDepth && !legacy.isReference)
            ? CVQualifiers { legacy.isConst, legacy.isVolatile }
            : CVQualifiers { };
        cur = getPointerTo(cur, ptrQuals);
    }
    if (legacy.isReference) {
        cur = legacy.isRvalueRef ? getRValueRefTo(cur) : getLValueRefTo(cur);
    }
    if (legacy.isPackExpansion) {
        cur = getPackExpansionType(cur);
    }
    return cur;
}

Type TypeSystem::toLegacyType(QualType qt) const
{
    Type out;
    out.canonicalType = qt;
    if (!qt.isValid()) {
        return out;
    }

    QualType cur = qt;
    if (kindOf(cur) == TypeNodeKind::PackExpansion) {
        out.isPackExpansion = true;
        cur = nodeOf(cur.id).pointee;
    }
    if (isReference(cur)) {
        out.isReference = true;
        out.isRvalueRef = isRValueRef(cur);
        cur = nodeOf(cur.id).pointee;
    }

    bool topSet = false;
    while (isPointer(cur)) {
        if (!topSet && !out.isReference) {
            out.isConst = cur.quals.isConst;
            out.isVolatile = cur.quals.isVolatile;
            topSet = true;
        }
        ++out.pointerDepth;
        cur = nodeOf(cur.id).pointee;
    }

    if (isArray(cur)) {
        const TypeNode& arr = nodeOf(cur.id);
        out.arrayLength = arr.arrayLength;
        out.arrayLengthParam = arr.arrayLengthParam;
        cur = arr.elementType;
    }

    if (out.pointerDepth > 0 || out.isReference) {
        out.isPointeeConst = cur.quals.isConst;
        out.isPointeeVolatile = cur.quals.isVolatile;
    } else {
        out.isConst = cur.quals.isConst;
        out.isVolatile = cur.quals.isVolatile;
    }

    const TypeNode& baseNode = nodeOf(cur.id);
    switch (baseNode.kind) {
    case TypeNodeKind::Builtin:
        switch (baseNode.builtin) {
        case BuiltinTypeKind::Void:
            out.base = BaseTypeKind::Void;
            break;
        case BuiltinTypeKind::Bool:
            out.base = BaseTypeKind::Bool;
            break;
        case BuiltinTypeKind::Char:
        case BuiltinTypeKind::SignedChar:
            out.base = BaseTypeKind::Int8;
            break;
        case BuiltinTypeKind::UnsignedChar:
            out.base = BaseTypeKind::UInt8;
            break;
        case BuiltinTypeKind::Char8:
            out.base = BaseTypeKind::Char8;
            break;
        case BuiltinTypeKind::Short:
            out.base = BaseTypeKind::Int16;
            break;
        case BuiltinTypeKind::UShort:
        case BuiltinTypeKind::Char16:
            out.base = (baseNode.builtin == BuiltinTypeKind::Char16) ? BaseTypeKind::Char16 : BaseTypeKind::UInt16;
            break;
        case BuiltinTypeKind::Int:
            out.base = BaseTypeKind::Int32;
            break;
        case BuiltinTypeKind::UInt:
            out.base = BaseTypeKind::UInt32;
            break;
        case BuiltinTypeKind::Char32:
            out.base = BaseTypeKind::Char32;
            break;
        case BuiltinTypeKind::Wchar:
            out.base = BaseTypeKind::Wchar;
            break;
        case BuiltinTypeKind::Long:
        case BuiltinTypeKind::LongLong:
            out.base = BaseTypeKind::Int64;
            break;
        case BuiltinTypeKind::ULong:
        case BuiltinTypeKind::ULongLong:
            out.base = BaseTypeKind::UInt64;
            break;
        case BuiltinTypeKind::Float32:
            out.base = BaseTypeKind::Float32;
            break;
        case BuiltinTypeKind::Float64:
            out.base = BaseTypeKind::Float64;
            break;
        case BuiltinTypeKind::LongDouble:
            out.base = BaseTypeKind::LongDouble;
            break;
        case BuiltinTypeKind::NullPtr:
            out.base = BaseTypeKind::NullPtr;
            break;
        }
        break;
    case TypeNodeKind::Record:
        out.base = BaseTypeKind::Struct;
        out.structName = baseNode.name;
        break;
    case TypeNodeKind::Enum:
        out.base = BaseTypeKind::Enum;
        out.structName = baseNode.name;
        break;
    case TypeNodeKind::TemplateParam:
        out.base = BaseTypeKind::TemplateParam;
        out.structName = baseNode.name;
        break;
    case TypeNodeKind::TemplateSpec:
    case TypeNodeKind::Dependent:
        out.base = BaseTypeKind::Struct;
        out.structName = baseNode.name;
        out.memberTypeName = baseNode.memberName;
        out.hasTemplateArgs = baseNode.hasTemplateArgs;
        for (const QualType& arg : baseNode.templateArgs) {
            out.templateArgs.push_back(toLegacyType(arg));
        }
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
    return out;
}

} // namespace compiler
