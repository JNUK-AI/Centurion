/**
 * @file ABIInfo.cpp
 * @brief System V AMD64 ABI and Itanium C++ ABI layout and mangling rules.
 */
#include "compiler/hir/ABIInfo.hpp"

namespace compiler {

namespace {

    /**
     * @brief Encode one C++23 Type using Itanium C++ ABI type codes.
     * @param type Type descriptor to encode.
     * @return Itanium mangled type substring.
     */
    std::string mangleItaniumType(const Type& type)
    {
        std::string prefix;
        for (uint8_t i = 0; i < type.pointerDepth; ++i) {
            prefix.push_back('P');
        }
        if (type.isReference) {
            prefix.push_back('R');
        }
        if (type.isPointeeConst || (type.pointerDepth == 0 && !type.isReference && type.isConst)) {
            prefix.push_back('K');
        }
        if (type.isPointeeVolatile || (type.pointerDepth == 0 && !type.isReference && type.isVolatile)) {
            prefix.push_back('V');
        }

        switch (type.base) {
        case BaseTypeKind::Void:
            return prefix + "v";
        case BaseTypeKind::Bool:
            return prefix + "b";
        case BaseTypeKind::Int8:
            return prefix + "a";
        case BaseTypeKind::UInt8:
            return prefix + "h";
        case BaseTypeKind::Int16:
            return prefix + "s";
        case BaseTypeKind::UInt16:
            return prefix + "t";
        case BaseTypeKind::Int32:
            return prefix + "i";
        case BaseTypeKind::UInt32:
            return prefix + "j";
        case BaseTypeKind::Int64:
            return prefix + "l";
        case BaseTypeKind::UInt64:
            return prefix + "m";
        case BaseTypeKind::NullPtr:
            return prefix + "Dn";
        case BaseTypeKind::Auto:
            return prefix + "Da";
        case BaseTypeKind::Struct:
        case BaseTypeKind::Enum:
        case BaseTypeKind::TemplateParam: {
            std::string clean;
            for (char ch : type.structName) {
                if (ch == ':' || ch == '<' || ch == '>' || ch == ',' || ch == ' ' || ch == '*') {
                    clean.push_back('_');
                } else {
                    clean.push_back(ch);
                }
            }
            return prefix + std::to_string(clean.size()) + clean;
        }
        }
        return prefix + "i";
    }

    /**
     * @brief Encode a qualified or unqualified C++ identifier using Itanium ABI length-prefixing.
     * @param qualifiedName Source qualified name (such as "ns::Foo").
     * @return Itanium-encoded substring (using N...E when nested).
     */
    std::string encodeItaniumQualifiedName(std::string_view qualifiedName)
    {
        std::string clean;
        const auto sanitize = [](std::string_view part) -> std::string {
            std::string s;
            for (char ch : part) {
                s.push_back((ch == '<' || ch == '>' || ch == ',' || ch == ' ' || ch == '*' || ch == '&') ? '_' : ch);
            }
            return s;
        };

        if (qualifiedName.find("::") == std::string_view::npos) {
            const std::string part = sanitize(qualifiedName);
            clean.append(std::to_string(part.size()));
            clean.append(part);
            return clean;
        }

        clean.push_back('N');
        size_t pos = 0;
        while (pos < qualifiedName.size()) {
            const size_t sep = qualifiedName.find("::", pos);
            const std::string_view rawPart = (sep == std::string_view::npos)
                ? qualifiedName.substr(pos)
                : qualifiedName.substr(pos, sep - pos);
            const std::string part = sanitize(rawPart);
            clean.append(std::to_string(part.size()));
            clean.append(part);
            if (sep == std::string_view::npos) {
                break;
            }
            pos = sep + 2;
        }
        clean.push_back('E');
        return clean;
    }

} // namespace

ABIInfo::ABIInfo(const TargetInfo& target)
    : target_(target)
{
}

TypeLayout ABIInfo::computeItaniumLayout(TypeKind type) const
{
    // [SysV AMD64 ABI §3.1.2] LP64 fundamental type sizes and alignments.
    switch (type) {
    case TypeKind::Void:
        return TypeLayout { 0, 1 };
    case TypeKind::Bool:
        return TypeLayout { target_.layout.boolSizeBytes, target_.layout.boolAlignBytes };
    case TypeKind::Int32:
        return TypeLayout { target_.layout.intSizeBytes, target_.layout.intAlignBytes };
    case TypeKind::Int64:
        return TypeLayout { target_.layout.longSizeBytes, target_.layout.longAlignBytes };
    }
    return TypeLayout { };
}

TypeLayout ABIInfo::computeItaniumLayout(const Type& type) const
{
    (void)target_;
    return TypeLayout { type.scalarSizeBytes(), type.scalarAlignBytes() };
}

std::string ABIInfo::mangleItaniumSymbol(const FunctionDecl& func) const
{
    // [ISO/IEC 14882:2024 §6.9.3.1, §9.11] main and extern "C" symbols keep unmangled names.
    if (func.linkage == LinkageKind::ExternC || func.name == "main") {
        return func.name;
    }

    // [Itanium C++ ABI §5.1.5] Global and nested function encoding.
    const std::string& full = func.qualifiedName.empty() ? func.name : func.qualifiedName;
    std::string mangled = "_Z" + encodeItaniumQualifiedName(full);

    if (func.params.empty()) {
        mangled.push_back('v');
        return mangled;
    }

    for (const ParamDecl& param : func.params) {
        if (param.richType.base == BaseTypeKind::Int32 && param.richType == Type::fromTypeKind(TypeKind::Int32)
            && param.type != TypeKind::Int32) {
            mangled.append(mangleItaniumType(Type::fromTypeKind(param.type)));
        } else {
            mangled.append(mangleItaniumType(param.richType));
        }
    }
    return mangled;
}

std::string ABIInfo::mangleVtableSymbol(std::string_view qualifiedName) const
{
    (void)target_;
    // [Itanium C++ ABI §5.1.4] Virtual table object symbol prefix _ZTV.
    return "_ZTV" + encodeItaniumQualifiedName(qualifiedName);
}

std::string ABIInfo::mangleTypeInfoSymbol(std::string_view qualifiedName) const
{
    (void)target_;
    // [Itanium C++ ABI §5.1.4] Typeinfo object symbol prefix _ZTI.
    return "_ZTI" + encodeItaniumQualifiedName(qualifiedName);
}

std::string ABIInfo::mangleTypeInfoNameSymbol(std::string_view qualifiedName) const
{
    (void)target_;
    // [Itanium C++ ABI §5.1.4] Typeinfo NTBS name symbol prefix _ZTS.
    return "_ZTS" + encodeItaniumQualifiedName(qualifiedName);
}

SysVArgClass ABIInfo::classifySysVArg(TypeKind type) const
{
    (void)target_;
    if (type == TypeKind::Void) {
        return SysVArgClass::NoClass;
    }
    // [SysV AMD64 ABI §3.2.3] Scalar integral and boolean types classify as INTEGER.
    return SysVArgClass::Integer;
}

int ABIInfo::sysVParamRegisterIndex(size_t paramIndex)
{
    // [SysV AMD64 ABI §3.2.3] First 6 integer arguments pass in RDI, RSI, RDX, RCX, R8, R9.
    if (paramIndex < 6) {
        return static_cast<int>(paramIndex);
    }
    return -1;
}

/**
 * @brief Encode a qualified or unqualified C++ identifier using Itanium ABI length-prefixing.
 * @param qualifiedName Source qualified name (such as "ns::Foo").
 * @return Itanium-encoded substring (using N...E when nested).
 */
std::string encodeItaniumQualifiedName(std::string_view qualifiedName)
{
    std::string clean;
    const auto sanitize = [](std::string_view part) -> std::string {
        std::string s;
        for (char ch : part) {
            s.push_back((ch == '<' || ch == '>' || ch == ',' || ch == ' ' || ch == '*' || ch == '&') ? '_' : ch);
        }
        return s;
    };

    if (qualifiedName.find("::") == std::string_view::npos) {
        const std::string part = sanitize(qualifiedName);
        clean.append(std::to_string(part.size()));
        clean.append(part);
        return clean;
    }

    clean.push_back('N');
    size_t pos = 0;
    while (pos < qualifiedName.size()) {
        const size_t sep = qualifiedName.find("::", pos);
        const std::string_view rawPart = (sep == std::string_view::npos)
            ? qualifiedName.substr(pos)
            : qualifiedName.substr(pos, sep - pos);
        const std::string part = sanitize(rawPart);
        clean.append(std::to_string(part.size()));
        clean.append(part);
        if (sep == std::string_view::npos) {
            break;
        }
        pos = sep + 2;
    }
    clean.push_back('E');
    return clean;
}

} // namespace compiler
