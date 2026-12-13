/**
 * @file TargetInfo.cpp
 * @brief Stub implementation for TDD red phase.
 */
#include "compiler/target/TargetInfo.hpp"

namespace compiler {

DataLayout DataLayout::lp64(bool) { return DataLayout { }; }
TargetInfo TargetInfo::forPosixOSKernel() { return TargetInfo { }; }
TargetInfo TargetInfo::forPosixOSUserspace() { return TargetInfo { }; }
bool TargetInfo::isKernelMode() const { return false; }

} // namespace compiler
