/**
 * @file X64Machine.cpp
 * @brief Stub implementation for TDD red phase.
 */
#include "compiler/x64/X64Machine.hpp"

namespace compiler {

X64Operand X64Operand::makeReg(X64Register) { return X64Operand { }; }
X64Operand X64Operand::makeImm(int64_t) { return X64Operand { }; }
X64Operand X64Operand::makeMem(X64Register, int32_t) { return X64Operand { }; }
X64Operand X64Operand::makeLabel(std::string) { return X64Operand { }; }
X64Operand X64Operand::makeSymbol(std::string) { return X64Operand { }; }

X64Machine::X64Machine(const TargetInfo& target)
    : target_(target)
{
}

X64Module X64Machine::lower(const SSAModule&) const
{
    (void)target_;
    return X64Module { };
}

} // namespace compiler
