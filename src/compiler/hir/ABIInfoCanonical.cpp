/**
 * @file ABIInfoCanonical.cpp
 * @brief Itanium C++ ABI canonical TypeSystem type mangling helpers.
 */
#include "ABIInfoInternal.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <type_traits>
#include <unordered_map>

namespace compiler::hir {
/// @cond INTERNAL
namespace {

struct BuiltinCodePair {
    compiler::parse::BuiltinTypeKind kind;
    std::string_view code;
};

struct MangleWorkItem {
    bool isLiteral { false };
    std::string literal;
    compiler::parse::QualType type;
};

constexpr std::array<BuiltinCodePair, 21u> kBuiltinTypeCodes { {
    { compiler::parse::BuiltinTypeKind::Void, "v" },
    { compiler::parse::BuiltinTypeKind::Bool, "b" },
    { compiler::parse::BuiltinTypeKind::Char, "c" },
    { compiler::parse::BuiltinTypeKind::SignedChar, "a" },
    { compiler::parse::BuiltinTypeKind::UnsignedChar, "h" },
    { compiler::parse::BuiltinTypeKind::Char8, "Du" },
    { compiler::parse::BuiltinTypeKind::Char16, "Ds" },
    { compiler::parse::BuiltinTypeKind::Char32, "Di" },
    { compiler::parse::BuiltinTypeKind::Wchar, "w" },
    { compiler::parse::BuiltinTypeKind::Short, "s" },
    { compiler::parse::BuiltinTypeKind::UShort, "t" },
    { compiler::parse::BuiltinTypeKind::Int, "i" },
    { compiler::parse::BuiltinTypeKind::UInt, "j" },
    { compiler::parse::BuiltinTypeKind::Long, "l" },
    { compiler::parse::BuiltinTypeKind::ULong, "m" },
    { compiler::parse::BuiltinTypeKind::LongLong, "x" },
    { compiler::parse::BuiltinTypeKind::ULongLong, "y" },
    { compiler::parse::BuiltinTypeKind::Float32, "f" },
    { compiler::parse::BuiltinTypeKind::Float64, "d" },
    { compiler::parse::BuiltinTypeKind::LongDouble, "e" },
    { compiler::parse::BuiltinTypeKind::NullPtr, "Dn" },
} };

std::string lookupBuiltinCode(compiler::parse::BuiltinTypeKind builtin)
{
    for (const BuiltinCodePair& entry : kBuiltinTypeCodes) {
        if (entry.kind == builtin) {
            return std::string(entry.code);
        }
    }
    return "i";
}

void pushLiteralWork(std::vector<MangleWorkItem>& work, std::string text)
{
    MangleWorkItem item {};
    item.isLiteral = true;
    item.literal   = std::move(text);
    work.push_back(std::move(item));
}

void pushTypeWork(std::vector<MangleWorkItem>& work, compiler::parse::QualType qt)
{
    MangleWorkItem item {};
    item.isLiteral = false;
    item.type      = qt;
    work.push_back(std::move(item));
}

void pushFunctionWork(std::vector<MangleWorkItem>& work, const compiler::parse::TypeNode& node)
{
    pushLiteralWork(work, "E");
    if (node.paramTypes.empty() && (!node.isVariadic)) {
        pushLiteralWork(work, "v");
    } else {
        if (node.isVariadic) {
            pushLiteralWork(work, "z");
        }
        for (size_t idx = node.paramTypes.size(); idx > 0u; --idx) {
            pushTypeWork(work, node.paramTypes[idx - 1u]);
        }
    }
    pushTypeWork(work, node.returnType);
    std::string head = "F";
    if (node.methodQuals.isConst) {
        head.push_back('K');
    }
    if (node.methodQuals.isVolatile) {
        head.push_back('V');
    }
    pushLiteralWork(work, std::move(head));
}

std::string cvPrefixFor(const compiler::parse::QualType& qt)
{
    std::string prefix;
    if (qt.quals.isConst) {
        prefix.push_back('K');
    }
    if (qt.quals.isVolatile) {
        prefix.push_back('V');
    }
    return prefix;
}

void pushDecltypeWork(
    const std::string& prefix, const compiler::parse::TypeNode& node, std::vector<MangleWorkItem>& work)
{
    if (node.pointee.isValid()) {
        pushTypeWork(work, node.pointee);
    } else {
        pushLiteralWork(work, prefix + "Dt");
    }
}

void pushCompoundOrNamedWork(
    const std::string& prefix, const compiler::parse::TypeNode& node, std::vector<MangleWorkItem>& work)
{
    switch (node.kind) {
    case compiler::parse::TypeNodeKind::Array:
        pushTypeWork(work, node.elementType);
        pushLiteralWork(work, "A" + std::to_string(node.arrayLength) + "_");
        break;
    case compiler::parse::TypeNodeKind::Function:
        pushFunctionWork(work, node);
        break;
    case compiler::parse::TypeNodeKind::MemberPointer:
        pushTypeWork(work, node.memberType);
        pushTypeWork(work, node.classType);
        pushLiteralWork(work, prefix + "M");
        break;
    case compiler::parse::TypeNodeKind::Record:
    case compiler::parse::TypeNodeKind::Enum:
    case compiler::parse::TypeNodeKind::TemplateParam:
    case compiler::parse::TypeNodeKind::TemplateSpec:
    case compiler::parse::TypeNodeKind::Dependent:
        pushLiteralWork(work, prefix + detail::encodeItaniumQualifiedName(node.name));
        break;
    case compiler::parse::TypeNodeKind::Decltype:
        pushDecltypeWork(prefix, node, work);
        break;
    default:
        pushLiteralWork(work, prefix + "i");
        break;
    }
}

void expandCanonicalNode(
    const compiler::parse::QualType& qt, const compiler::parse::TypeNode& node, std::vector<MangleWorkItem>& work)
{
    const std::string prefix = cvPrefixFor(qt);
    switch (node.kind) {
    case compiler::parse::TypeNodeKind::Builtin:
        pushLiteralWork(work, prefix + lookupBuiltinCode(node.builtin));
        break;
    case compiler::parse::TypeNodeKind::Pointer:
        pushTypeWork(work, node.pointee);
        pushLiteralWork(work, prefix + "P");
        break;
    case compiler::parse::TypeNodeKind::LValueRef:
        pushTypeWork(work, node.pointee);
        pushLiteralWork(work, "R");
        break;
    case compiler::parse::TypeNodeKind::RValueRef:
        pushTypeWork(work, node.pointee);
        pushLiteralWork(work, "O");
        break;
    case compiler::parse::TypeNodeKind::PackExpansion:
        pushTypeWork(work, node.pointee);
        pushLiteralWork(work, "Dp");
        break;
    case compiler::parse::TypeNodeKind::Auto:
        pushLiteralWork(work, prefix + (node.isAutoDecltype ? "Dc" : "Da"));
        break;
    default:
        pushCompoundOrNamedWork(prefix, node, work);
        break;
    }
}

} // namespace
/// @endcond

std::string ABIInfo::mangleCanonicalType(compiler::parse::QualType type, const compiler::parse::TypeSystem& types) const
{
    (void)target_;
    std::vector<MangleWorkItem> work;
    pushTypeWork(work, type);
    std::string out;
    while (!work.empty()) {
        MangleWorkItem item = std::move(work.back());
        work.pop_back();
        if (item.isLiteral) {
            out.append(item.literal);
            continue;
        }
        if (!item.type.isValid()) {
            out.push_back('i');
            continue;
        }
        expandCanonicalNode(item.type, types.nodeOf(item.type.id), work);
    }
    return out;
}

} // namespace compiler::hir
