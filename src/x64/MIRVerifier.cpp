/**
 * @file MIRVerifier.cpp
 * @brief Static verification of x86-64 red-zone, stack frame, and kernel code-model rules.
 */
#include "compiler/x64/MIRVerifier.hpp"

namespace compiler {

namespace {

    /**
     * @brief Check if an operand accesses negative RSP offsets or out-of-frame RBP offsets.
     * @param op Machine operand to inspect.
     * @param frameSizeBytes Allocated stack frame size below saved RBP.
     * @param disableRedZone True when -mno-red-zone is active.
     * @param diag Diagnostic sink.
     * @return True if the memory operand satisfies frame invariants.
     */
    bool verifyMemoryOperand(
        const X64Operand& op,
        uint32_t frameSizeBytes,
        bool disableRedZone,
        DiagnosticsEngine& diag)
    {
        if (op.kind != X64OperandKind::Memory) {
            return true;
        }

        // [SysV AMD64 ABI §3.2.2] Disallow negative RSP offsets when -mno-red-zone is enabled.
        if (op.reg == X64Register::RSP && op.imm < 0 && disableRedZone) {
            diag.emitError(DiagnosticId::InvalidRedZoneAccess, SourceLocation { }, "Negative RSP offset");
            return false;
        }

        // Reject local slot accesses deeper than the allocated frame below saved RBP.
        if (op.reg == X64Register::RBP && op.imm < 0) {
            const int64_t depth = -op.imm;
            if (depth > static_cast<int64_t>(frameSizeBytes)) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Stack slot exceeds frameSizeBytes");
                return false;
            }
        }
        return true;
    }

} // namespace

bool MIRVerifier::verify(const X64Module& mir, const TargetInfo& target, DiagnosticsEngine& diag)
{
    if (target.codeModel == CodeModel::Kernel && mir.relocationModel != CodeModel::Kernel) {
        diag.emitError(DiagnosticId::InvalidKernelRelocation, SourceLocation { }, "Mismatched code model");
        return false;
    }

    for (const X64Function& fn : mir.functions) {
        if (fn.symbolName.empty()) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Empty MIR function symbol");
            return false;
        }
        if (!fn.hasBody) {
            continue;
        }
        if ((fn.frameSizeBytes % target.layout.stackAlignBytes) != 0) {
            diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "Unaligned MIR stack frame");
            return false;
        }
        if (target.disableRedZone && fn.usesRedZone) {
            diag.emitError(DiagnosticId::InvalidRedZoneAccess, SourceLocation { }, fn.symbolName);
            return false;
        }

        for (const X64Instruction& inst : fn.instructions) {
            // [SysV AMD64 ABI §3.5.1] Kernel code model disallows unsigned 32-bit absolute relocations.
            if (target.codeModel == CodeModel::Kernel && inst.relocKind == RelocationKind::Abs32) {
                diag.emitError(DiagnosticId::InvalidKernelRelocation, SourceLocation { }, fn.symbolName);
                return false;
            }
            if (inst.mnemonic == X64Mnemonic::AddTpoff32 && inst.relocKind != RelocationKind::Tpoff32) {
                diag.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, fn.symbolName);
                return false;
            }
            if (!verifyMemoryOperand(inst.dst, fn.frameSizeBytes, target.disableRedZone, diag)) {
                return false;
            }
            if (!verifyMemoryOperand(inst.src, fn.frameSizeBytes, target.disableRedZone, diag)) {
                return false;
            }
        }
    }
    return true;
}

} // namespace compiler
