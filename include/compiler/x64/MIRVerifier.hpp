/**
 * @file MIRVerifier.hpp
 * @brief Static verifier for x86-64 stack frame, red-zone, and code-model invariants.
 */
#pragma once

#include "compiler/diag/Diagnostics.hpp"
#include "compiler/target/TargetInfo.hpp"
#include "compiler/x64/X64Machine.hpp"

namespace compiler {

/**
 * @brief Verifies x86-64 MIR compliance with SysV AMD64 and kernel invariants.
 * @satisfies REQ-SYSV-3.2.2-02
 */
class MIRVerifier {
public:
    /**
     * @brief Verify frame alignment, red-zone safety, and relocations on an X64Module.
     * @param mir Lowered machine module.
     * @param target Active target configuration.
     * @param diag Diagnostic engine for verifier error reports.
     * @return True when all x86-64 MIR invariants pass.
     * @satisfies REQ-SYSV-3.2.2-02
     */
    static bool verify(const X64Module& mir, const TargetInfo& target, DiagnosticsEngine& diag);
};

} // namespace compiler
