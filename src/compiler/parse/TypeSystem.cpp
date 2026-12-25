/**
 * @file TypeSystem.cpp
 * @brief Arena-interned canonical recursive C++23 type graph implementation.
 */
#include "TypeSystemInternal.hpp"

#include <array>
#include <sstream>
#include <type_traits>

namespace compiler::parse {

namespace {

bool isIntegralBuiltin(BuiltinTypeKind kind)
{
    static const std::array<bool, 21> kIsIntegral = { {
        false, // Void
        true, // Bool
        true, // Char
        true, // SignedChar
        true, // UnsignedChar
        true, // Char8
        true, // Char16
        true, // Char32
        true, // Wchar
        true, // Short
        true, // UShort
        true, // Int
        true, // UInt
        true, // Long
        true, // ULong
        true, // LongLong
        true, // ULongLong
        false, // Float32
        false, // Float64
        false, // LongDouble
        false, // NullPtr
    } };
    const size_t idx                              = static_cast<size_t>(kind);
    return (idx < kIsIntegral.size()) ? kIsIntegral[idx] : false;
}

} // namespace

TypeSystem::TypeSystem()
{
    nodes_.push_back(TypeNode {});
}

QualType TypeSystem::internNode(TypeNode node, const std::string& key, CVQualifiers quals)
{
    const decltype((internTable_).end()) it = internTable_.find(key);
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
    node.kind             = TypeNodeKind::Builtin;
    node.builtin          = kind;
    const std::string key = "B:" + std::to_string(static_cast<int>(kind));
    return internNode(std::move(node), key, quals);
}

QualType TypeSystem::getPointerTo(QualType pointee, CVQualifiers quals)
{
    TypeNode node;
    node.kind             = TypeNodeKind::Pointer;
    node.pointee          = pointee;
    const std::string key = "P:" + detail::qualKey(pointee);
    return internNode(std::move(node), key, quals);
}

QualType TypeSystem::getLValueRefTo(QualType target)
{
    // [ISO/IEC 14882:2024 §9.3.4.3] Any reference combined with & collapses to an lvalue reference.
    if (isReference(target)) {
        const QualType inner = nonReferenceType(target);
        TypeNode node;
        node.kind    = TypeNodeKind::LValueRef;
        node.pointee = inner;
        return internNode(std::move(node), "LR:" + detail::qualKey(inner), CVQualifiers {});
    }
    TypeNode node;
    node.kind    = TypeNodeKind::LValueRef;
    node.pointee = target;
    return internNode(std::move(node), "LR:" + detail::qualKey(target), CVQualifiers {});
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
    node.kind    = TypeNodeKind::RValueRef;
    node.pointee = target;
    return internNode(std::move(node), "RR:" + detail::qualKey(target), CVQualifiers {});
}

QualType TypeSystem::getArrayOf(QualType elem, uint64_t length, std::string lengthParam)
{
    TypeNode node;
    node.kind             = TypeNodeKind::Array;
    node.elementType      = elem;
    node.arrayLength      = length;
    node.arrayLengthParam = std::move(lengthParam);
    const std::string key = "A:" + detail::qualKey(elem) + ":" + std::to_string(length) + ":" + node.arrayLengthParam;
    return internNode(std::move(node), key, CVQualifiers {});
}

// clean-allow: CC-002 (header signature fixed in Parser.hpp/TypeSystem.hpp)
QualType TypeSystem::getFunctionType(QualType returnType, std::vector<QualType> paramTypes, bool isVariadic,
    bool isNoexcept, CVQualifiers methodQuals, RefQualifier refQual)
{
    std::ostringstream key;
    key << "F:" << detail::qualKey(returnType) << "(";
    for (size_t i = 0; i < paramTypes.size(); ++i) {
        if (i > 0) {
            key << ",";
        }
        key << detail::qualKey(paramTypes[i]);
    }
    key << "):" << (isVariadic ? 1 : 0) << ":" << (isNoexcept ? 1 : 0) << ":" << (methodQuals.isConst ? 1 : 0)
        << (methodQuals.isVolatile ? 1 : 0) << ":" << static_cast<int>(refQual);

    TypeNode node;
    node.kind        = TypeNodeKind::Function;
    node.returnType  = returnType;
    node.paramTypes  = std::move(paramTypes);
    node.isVariadic  = isVariadic;
    node.isNoexcept  = isNoexcept;
    node.methodQuals = methodQuals;
    node.refQual     = refQual;
    return internNode(std::move(node), key.str(), CVQualifiers {});
}

QualType TypeSystem::getMemberPointerTo(QualType classType, QualType memberType, CVQualifiers quals)
{
    TypeNode node;
    node.kind             = TypeNodeKind::MemberPointer;
    node.classType        = classType;
    node.memberType       = memberType;
    const std::string key = "M:" + detail::qualKey(classType) + ":" + detail::qualKey(memberType);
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
    std::string name, std::vector<QualType> args, std::string memberName, bool hasTemplateArgs, CVQualifiers quals)
{
    std::ostringstream key;
    key << "TS:" << name << "<";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) {
            key << ",";
        }
        key << detail::qualKey(args[i]);
    }
    key << ">:" << (hasTemplateArgs ? 1 : 0) << ":" << memberName;

    TypeNode node;
    node.kind            = TypeNodeKind::TemplateSpec;
    node.name            = std::move(name);
    node.templateArgs    = std::move(args);
    node.hasTemplateArgs = hasTemplateArgs;
    node.memberName      = std::move(memberName);
    return internNode(std::move(node), key.str(), quals);
}

QualType TypeSystem::getDependentType(
    std::string qualifiedName, std::vector<QualType> args, std::string memberName, CVQualifiers quals)
{
    std::ostringstream key;
    key << "DEP:" << qualifiedName << "<";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) {
            key << ",";
        }
        key << detail::qualKey(args[i]);
    }
    key << ">:" << memberName;

    TypeNode node;
    node.kind         = TypeNodeKind::Dependent;
    node.name         = std::move(qualifiedName);
    node.templateArgs = std::move(args);
    node.memberName   = std::move(memberName);
    return internNode(std::move(node), key.str(), quals);
}

QualType TypeSystem::getPackExpansionType(QualType pattern)
{
    TypeNode node;
    node.kind    = TypeNodeKind::PackExpansion;
    node.pointee = pattern;
    return internNode(std::move(node), "PK:" + detail::qualKey(pattern), CVQualifiers {});
}

QualType TypeSystem::getAutoType(bool isDecltypeAuto, CVQualifiers quals)
{
    TypeNode node;
    node.kind             = TypeNodeKind::Auto;
    node.isAutoDecltype   = isDecltypeAuto;
    const std::string key = isDecltypeAuto ? "AU:da" : "AU:a";
    return internNode(std::move(node), key, quals);
}

QualType TypeSystem::getDecltypeType(std::string exprText, QualType resolved, CVQualifiers quals)
{
    const std::string key = "DT:" + exprText + ":" + detail::qualKey(resolved);
    TypeNode node;
    node.kind             = TypeNodeKind::Decltype;
    node.decltypeExprText = std::move(exprText);
    node.pointee          = resolved;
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
    return qt.isValid() && (kindOf(qt) == TypeNodeKind::Pointer);
}

bool TypeSystem::isReference(QualType qt) const
{
    if (!qt.isValid()) {
        return false;
    }
    const TypeNodeKind k = kindOf(qt);
    return (k == TypeNodeKind::LValueRef) || (k == TypeNodeKind::RValueRef);
}

bool TypeSystem::isLValueRef(QualType qt) const
{
    return qt.isValid() && (kindOf(qt) == TypeNodeKind::LValueRef);
}

bool TypeSystem::isRValueRef(QualType qt) const
{
    return qt.isValid() && (kindOf(qt) == TypeNodeKind::RValueRef);
}

bool TypeSystem::isArray(QualType qt) const
{
    return qt.isValid() && (kindOf(qt) == TypeNodeKind::Array);
}

bool TypeSystem::isFunction(QualType qt) const
{
    return qt.isValid() && (kindOf(qt) == TypeNodeKind::Function);
}

bool TypeSystem::isFunctionPointer(QualType qt) const
{
    return isPointer(qt) && isFunction(nodeOf(qt.id).pointee);
}

bool TypeSystem::isMemberPointer(QualType qt) const
{
    return qt.isValid() && (kindOf(qt) == TypeNodeKind::MemberPointer);
}

bool TypeSystem::isIntegral(QualType qt) const
{
    if (!qt.isValid() || (kindOf(qt) != TypeNodeKind::Builtin)) {
        return false;
    }
    return isIntegralBuiltin(nodeOf(qt.id).builtin);
}

bool TypeSystem::isFloatingPoint(QualType qt) const
{
    if (!qt.isValid() || (kindOf(qt) != TypeNodeKind::Builtin)) {
        return false;
    }
    const BuiltinTypeKind b = nodeOf(qt.id).builtin;
    return (b == BuiltinTypeKind::Float32) || (b == BuiltinTypeKind::Float64) || (b == BuiltinTypeKind::LongDouble);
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
    return (k == TypeNodeKind::Enum)
        || ((k == TypeNodeKind::Builtin) && (nodeOf(qt.id).builtin == BuiltinTypeKind::NullPtr));
}

QualType TypeSystem::pointeeOf(QualType qt) const
{
    if (!qt.isValid()) {
        return QualType {};
    }
    const TypeNode& n = nodeOf(qt.id);
    if ((n.kind == TypeNodeKind::Pointer) || (n.kind == TypeNodeKind::LValueRef)
        || (n.kind == TypeNodeKind::RValueRef)) {
        return n.pointee;
    }
    if (n.kind == TypeNodeKind::Array) {
        return n.elementType;
    }
    return QualType {};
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

} // namespace compiler::parse
