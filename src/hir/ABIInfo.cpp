/**
 * @file ABIInfo.cpp
 * @brief System V AMD64 ABI and Itanium C++ ABI layout and mangling rules.
 */
#include "compiler/hir/ABIInfo.hpp"

namespace compiler {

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

std::string ABIInfo::mangleItaniumSymbol(const FunctionDecl& func) const
{
    // [ISO/IEC 14882:2024 §6.9.3.1, §9.11] main and extern "C" symbols keep unmangled names.
    if (func.linkage == LinkageKind::ExternC || func.name == "main") {
        return func.name;
    }

    // [Itanium C++ ABI §5.1.5] Global function encoding: _Z <source-name> <bare-function-type>.
    std::string mangled = "_Z";
    mangled.append(std::to_string(func.name.size()));
    mangled.append(func.name);

    if (func.params.empty()) {
        mangled.push_back('v');
        return mangled;
    }

    for (const ParamDecl& param : func.params) {
        switch (param.type) {
        case TypeKind::Void:
            mangled.push_back('v');
            break;
        case TypeKind::Bool:
            mangled.push_back('b');
            break;
        case TypeKind::Int32:
            mangled.push_back('i');
            break;
        case TypeKind::Int64:
            mangled.push_back('l');
            break;
        }
    }
    return mangled;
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

} // namespace compiler
