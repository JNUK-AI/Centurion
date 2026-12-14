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
            prefix.push_back(type.isRvalueRef ? 'O' : 'R');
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
        case BaseTypeKind::Float32:
            return prefix + "f";
        case BaseTypeKind::Float64:
            return prefix + "d";
        case BaseTypeKind::LongDouble:
            return prefix + "e";
        case BaseTypeKind::Char8:
            return prefix + "Du";
        case BaseTypeKind::Char16:
            return prefix + "Ds";
        case BaseTypeKind::Char32:
            return prefix + "Di";
        case BaseTypeKind::Wchar:
            return prefix + "w";
        case BaseTypeKind::NullPtr:
            return prefix + "Dn";
        case BaseTypeKind::Auto:
            return prefix + "Da";
        case BaseTypeKind::Struct:
        case BaseTypeKind::Enum:
        case BaseTypeKind::TemplateParam:
        case BaseTypeKind::Function:
        case BaseTypeKind::MemberPointer: {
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
     * @brief Encode one identifier or operator component for Itanium C++ ABI mangling.
     * @param part Unqualified identifier or operator string.
     * @return Itanium-encoded component substring.
     */
    std::string encodeItaniumComponent(std::string_view part)
    {
        // [Itanium C++ ABI §5.1.5] Two-character operator encodings replace C++ operator punctuation.
        if (part == "operator+") {
            return "pl";
        }
        if (part == "operator-") {
            return "mi";
        }
        if (part == "operator*") {
            return "ml";
        }
        if (part == "operator/") {
            return "dv";
        }
        if (part == "operator%") {
            return "rm";
        }
        if (part == "operator==") {
            return "eq";
        }
        if (part == "operator<=>") {
            return "ss";
        }
        if (part == "operator=") {
            return "aS";
        }
        if (part == "operator!=") {
            return "ne";
        }
        if (part == "operator!") {
            return "nt";
        }
        if (part == "operator bool") {
            return "cvb";
        }
        if (part == "operator<") {
            return "lt";
        }
        if (part == "operator<=") {
            return "le";
        }
        if (part == "operator>") {
            return "gt";
        }
        if (part == "operator>=") {
            return "ge";
        }
        if (part == "operator[]") {
            return "ix";
        }
        if (part == "operator()") {
            return "cl";
        }
        if (part == "operator->") {
            return "pt";
        }
        if (part == "operator++") {
            return "pp";
        }
        if (part == "operator--") {
            return "mm";
        }
        if (part == "operator+=") {
            return "pL";
        }
        if (part == "operator-=") {
            return "mI";
        }
        if (part == "operator*=") {
            return "mL";
        }
        if (part == "operator/=") {
            return "dV";
        }
        if (part == "operator%=") {
            return "rM";
        }
        if (part == "operator new") {
            return "nw";
        }
        if (part == "operator new[]") {
            return "na";
        }
        if (part == "operator delete") {
            return "dl";
        }
        if (part == "operator delete[]") {
            return "da";
        }

        std::string s;
        for (char ch : part) {
            s.push_back((ch == '<' || ch == '>' || ch == ',' || ch == ' ' || ch == '*' || ch == '&') ? '_' : ch);
        }
        return std::to_string(s.size()) + s;
    }

    /**
     * @brief Encode a qualified or unqualified C++ identifier using Itanium ABI length-prefixing.
     * @param qualifiedName Source qualified name (such as "ns::Foo").
     * @return Itanium-encoded substring (using N...E when nested).
     */
    std::string encodeItaniumQualifiedName(std::string_view qualifiedName)
    {
        std::string clean;
        if (qualifiedName.find("::") == std::string_view::npos) {
            return encodeItaniumComponent(qualifiedName);
        }

        clean.push_back('N');
        size_t pos = 0;
        while (pos < qualifiedName.size()) {
            const size_t sep = qualifiedName.find("::", pos);
            const std::string_view rawPart = (sep == std::string_view::npos)
                ? qualifiedName.substr(pos)
                : qualifiedName.substr(pos, sep - pos);
            clean.append(encodeItaniumComponent(rawPart));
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
    case TypeKind::Float32:
        return TypeLayout { 4, 4 };
    case TypeKind::Float64:
        return TypeLayout { 8, 8 };
    }
    return TypeLayout { };
}

TypeLayout ABIInfo::computeItaniumLayout(const Type& type) const
{
    (void)target_;
    return TypeLayout { type.scalarSizeBytes(), type.scalarAlignBytes() };
}

TypeLayout ABIInfo::computeItaniumLayout(QualType type, const TypeSystem& types) const
{
    (void)target_;
    const auto [sz, align] = types.scalarSizeAndAlign(type);
    return TypeLayout { sz, align };
}

std::string ABIInfo::mangleCanonicalType(QualType type, const TypeSystem& types) const
{
    (void)target_;
    if (!type.isValid()) {
        return "i";
    }

    std::string prefix;
    if (type.quals.isConst) {
        prefix.push_back('K');
    }
    if (type.quals.isVolatile) {
        prefix.push_back('V');
    }

    const TypeNode& n = types.nodeOf(type.id);
    switch (n.kind) {
    case TypeNodeKind::Builtin:
        switch (n.builtin) {
        case BuiltinTypeKind::Void:
            return prefix + "v";
        case BuiltinTypeKind::Bool:
            return prefix + "b";
        case BuiltinTypeKind::Char:
            return prefix + "c";
        case BuiltinTypeKind::SignedChar:
            return prefix + "a";
        case BuiltinTypeKind::UnsignedChar:
            return prefix + "h";
        case BuiltinTypeKind::Char8:
            return prefix + "Du";
        case BuiltinTypeKind::Char16:
            return prefix + "Ds";
        case BuiltinTypeKind::Char32:
            return prefix + "Di";
        case BuiltinTypeKind::Wchar:
            return prefix + "w";
        case BuiltinTypeKind::Short:
            return prefix + "s";
        case BuiltinTypeKind::UShort:
            return prefix + "t";
        case BuiltinTypeKind::Int:
            return prefix + "i";
        case BuiltinTypeKind::UInt:
            return prefix + "j";
        case BuiltinTypeKind::Long:
            return prefix + "l";
        case BuiltinTypeKind::ULong:
            return prefix + "m";
        case BuiltinTypeKind::LongLong:
            return prefix + "x";
        case BuiltinTypeKind::ULongLong:
            return prefix + "y";
        case BuiltinTypeKind::Float32:
            return prefix + "f";
        case BuiltinTypeKind::Float64:
            return prefix + "d";
        case BuiltinTypeKind::LongDouble:
            return prefix + "e";
        case BuiltinTypeKind::NullPtr:
            return prefix + "Dn";
        }
        return prefix + "i";
    case TypeNodeKind::Pointer:
        return prefix + "P" + mangleCanonicalType(n.pointee, types);
    case TypeNodeKind::LValueRef:
        return "R" + mangleCanonicalType(n.pointee, types);
    case TypeNodeKind::RValueRef:
        return "O" + mangleCanonicalType(n.pointee, types);
    case TypeNodeKind::Array:
        return "A" + std::to_string(n.arrayLength) + "_" + mangleCanonicalType(n.elementType, types);
    case TypeNodeKind::Function: {
        std::string out = "F";
        if (n.methodQuals.isConst) {
            out.push_back('K');
        }
        if (n.methodQuals.isVolatile) {
            out.push_back('V');
        }
        out.append(mangleCanonicalType(n.returnType, types));
        if (n.paramTypes.empty() && !n.isVariadic) {
            out.push_back('v');
        } else {
            for (const QualType& p : n.paramTypes) {
                out.append(mangleCanonicalType(p, types));
            }
            if (n.isVariadic) {
                out.push_back('z');
            }
        }
        out.push_back('E');
        return out;
    }
    case TypeNodeKind::MemberPointer:
        return prefix + "M" + mangleCanonicalType(n.classType, types) + mangleCanonicalType(n.memberType, types);
    case TypeNodeKind::Record:
    case TypeNodeKind::Enum:
    case TypeNodeKind::TemplateParam:
    case TypeNodeKind::TemplateSpec:
    case TypeNodeKind::Dependent:
        return prefix + encodeItaniumQualifiedName(n.name);
    case TypeNodeKind::PackExpansion:
        return "Dp" + mangleCanonicalType(n.pointee, types);
    case TypeNodeKind::Auto:
        return prefix + (n.isAutoDecltype ? "Dc" : "Da");
    case TypeNodeKind::Decltype:
        return n.pointee.isValid() ? mangleCanonicalType(n.pointee, types) : (prefix + "Dt");
    }
    return prefix + "i";
}

std::string ABIInfo::mangleItaniumSymbol(const FunctionDecl& func) const
{
    // [ISO/IEC 14882:2024 §6.9.3.1, §9.11] main and extern "C" symbols keep unmangled names.
    if (func.linkage == LinkageKind::ExternC || func.name == "main") {
        return func.name;
    }

    if (func.isDestructor && !func.ownerStruct.empty()) {
        // [Itanium C++ ABI §5.1.5] Complete object destructor encoding D1Ev.
        std::string ownerEnc = encodeItaniumQualifiedName(func.ownerStruct);
        if (ownerEnc.front() == 'N' && ownerEnc.back() == 'E') {
            ownerEnc.pop_back();
            return "_Z" + ownerEnc + "D1Ev";
        }
        return "_ZN" + ownerEnc + "D1Ev";
    }

    // [Itanium C++ ABI §5.1.5] Global and nested function encoding, with K qualifier for const methods.
    const std::string& full = func.qualifiedName.empty() ? func.name : func.qualifiedName;
    std::string encodedName = encodeItaniumQualifiedName(full);
    if (func.isMemberMethod && func.isConstMethod && !encodedName.empty() && encodedName.front() == 'N') {
        encodedName.insert(1, 1, 'K');
    }
    std::string mangled = "_Z" + encodedName;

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
    if (type == TypeKind::Float32 || type == TypeKind::Float64) {
        // [SysV AMD64 ABI §3.2.3] Scalar float and double types classify as SSE.
        return SysVArgClass::SSE;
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

int ABIInfo::sysVFloatParamRegisterIndex(size_t fpIndex)
{
    // [SysV AMD64 ABI §3.2.3] First 8 floating-point arguments pass in XMM0 through XMM7.
    if (fpIndex < 8) {
        return static_cast<int>(fpIndex);
    }
    return -1;
}

} // namespace compiler
