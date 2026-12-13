/**
 * @file ABIInfo.cpp
 * @brief Stub implementation for TDD red phase.
 */
#include "compiler/hir/ABIInfo.hpp"

namespace compiler {

ABIInfo::ABIInfo(const TargetInfo& target)
    : target_(target)
{
}

TypeLayout ABIInfo::computeItaniumLayout(TypeKind) const
{
    (void)target_;
    return TypeLayout { };
}
std::string ABIInfo::mangleItaniumSymbol(const FunctionDecl&) const { return ""; }
SysVArgClass ABIInfo::classifySysVArg(TypeKind) const { return SysVArgClass::NoClass; }
int ABIInfo::sysVParamRegisterIndex(size_t) { return -1; }

} // namespace compiler
