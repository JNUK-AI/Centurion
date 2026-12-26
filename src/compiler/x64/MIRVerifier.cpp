/**
 * @file MIRVerifier.cpp
 * @brief Static verification of x86-64 red-zone, stack frame, and kernel code-model rules.
 */
#include "compiler/x64/MIRVerifier.hpp"

#include <array>

namespace compiler::x64 {

namespace {

/**
 * @brief Return true when mnem is an SSE or SSE2 floating-point instruction.
 * @param mnem MIR instruction mnemonic.
 * @return True if mnem requires SSE hardware state.
 * @satisfies REQ-SDM-2.2-03-L02
 */
bool isSseMnemonic(X64Mnemonic mnem)
{
    static constexpr std::array<X64Mnemonic, 24> kSseMnemonics = {
        X64Mnemonic::Movss,
        X64Mnemonic::Movsd,
        X64Mnemonic::MovqXmmGpr,
        X64Mnemonic::MovdXmmGpr,
        X64Mnemonic::Addss,
        X64Mnemonic::Subss,
        X64Mnemonic::Mulss,
        X64Mnemonic::Divss,
        X64Mnemonic::Addsd,
        X64Mnemonic::Subsd,
        X64Mnemonic::Mulsd,
        X64Mnemonic::Divsd,
        X64Mnemonic::Xorps,
        X64Mnemonic::Xorpd,
        X64Mnemonic::Ucomiss,
        X64Mnemonic::Ucomisd,
        X64Mnemonic::Cvtsi2ss,
        X64Mnemonic::Cvtsi2sd,
        X64Mnemonic::Cvttss2si,
        X64Mnemonic::Cvttsd2si,
        X64Mnemonic::Cvtss2sd,
        X64Mnemonic::Cvtsd2ss,
        X64Mnemonic::Sqrtsd,
        X64Mnemonic::Sqrtss,
    };
    for (const X64Mnemonic candidate : kSseMnemonics) {
        if (candidate == mnem) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Return true when inst uses an SSE mnemonic or XMM register operand.
 * @param inst MIR instruction to inspect.
 * @return True when inst touches XMM or SSE state.
 * @satisfies REQ-SDM-2.2-03-L02
 */
bool hasSseUsage(const X64Instruction& inst)
{
    return isSseMnemonic(inst.mnemonic) || (inst.dst.kind == X64OperandKind::XmmRegister)
        || (inst.src.kind == X64OperandKind::XmmRegister);
}

/**
 * @brief Check if an operand accesses negative RSP offsets or out-of-frame RBP offsets.
 * @param op Machine operand to inspect.
 * @param frameSizeBytes Allocated stack frame size below saved RBP.
 * @param disableRedZone True when -mno-red-zone is active.
 * @param diag Diagnostic sink.
 * @return True if the memory operand satisfies frame invariants.
 */
bool verifyMemoryOperand(
    const X64Operand& op, uint32_t frameSizeBytes, bool disableRedZone, compiler::diag::DiagnosticsEngine& diag)
{
    if (op.kind != X64OperandKind::Memory) {
        return true;
    }

    // [SysV AMD64 ABI §3.2.2] Disallow negative RSP offsets when -mno-red-zone is enabled.
    if ((op.reg == X64Register::RSP) && (op.imm < 0) && disableRedZone) {
        diag.emitError(compiler::diag::DiagnosticId::InvalidRedZoneAccess, compiler::diag::SourceLocation {},
            "Negative RSP offset");
        return false;
    }

    // Reject local slot accesses deeper than the allocated frame below saved RBP.
    if ((op.reg == X64Register::RBP) && (op.imm < 0)) {
        const int64_t depth = -op.imm;
        if (depth > static_cast<int64_t>(frameSizeBytes)) {
            diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
                "Stack slot exceeds frameSizeBytes");
            return false;
        }
    }
    return true;
}

/**
 * @brief Return true when a MovFromFsDisp instruction uses valid 64-bit register-from-immediate form.
 * @param inst MIR instruction to validate.
 * @return True if width is Bits64, relocKind is None, dst is Register, and src is Immediate.
 * @satisfies REQ-SDM-2.2-04-L02
 */
bool isValidMovFromFsDisp(const X64Instruction& inst)
{
    return (inst.width == X64Width::Bits64) && (inst.relocKind == RelocationKind::None)
        && (inst.dst.kind == X64OperandKind::Register) && (inst.src.kind == X64OperandKind::Immediate);
}

/**
 * @brief Return true when function canary metadata violates no_stack_protector or frame rules.
 * @param fn Function descriptor to inspect.
 * @return True when canary state is invalid.
 * @satisfies REQ-SDM-2.2-04-L02
 */
bool hasInvalidCanaryMetadata(const X64Function& fn)
{
    if (fn.noStackProtector && fn.hasStackCanary) {
        return true;
    }
    return fn.hasStackCanary ? ((fn.canaryRbpOffset != -8) || (fn.frameSizeBytes < 16u)) : (fn.canaryRbpOffset != 0);
}

/**
 * @brief Verify frame, relocation, and memory invariants for one MIR instruction.
 * @param inst Instruction to inspect.
 * @param fn Enclosing function.
 * @param target Target ABI and code-model configuration.
 * @param diag Diagnostic sink.
 * @return True if the instruction satisfies all MIR invariants.
 */
bool verifyInstruction(const X64Instruction& inst, const X64Function& fn, const compiler::target::TargetInfo& target,
    compiler::diag::DiagnosticsEngine& diag)
{
    // [Intel SDM Vol. 1 §13.1] Reject SSE mnemonics and XMM operands when target SSE generation is disabled.
    if (target.disableSse && hasSseUsage(inst)) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "SSE instruction or XMM operand emitted while SSE is disabled");
        return false;
    }
    // [SysV AMD64 ABI §3.5.1] Kernel code model disallows unsigned 32-bit absolute relocations.
    if ((target.codeModel == compiler::target::CodeModel::Kernel) && (inst.relocKind == RelocationKind::Abs32)) {
        diag.emitError(
            compiler::diag::DiagnosticId::InvalidKernelRelocation, compiler::diag::SourceLocation {}, fn.symbolName);
        return false;
    }
    if ((inst.mnemonic == X64Mnemonic::AddTpoff32) && (inst.relocKind != RelocationKind::Tpoff32)) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {}, fn.symbolName);
        return false;
    }
    if ((inst.mnemonic == X64Mnemonic::MovFromFsDisp) && !isValidMovFromFsDisp(inst)) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "Invalid MovFromFsDisp instruction");
        return false;
    }
    if (!verifyMemoryOperand(inst.dst, fn.frameSizeBytes, target.disableRedZone, diag)) {
        return false;
    }
    return verifyMemoryOperand(inst.src, fn.frameSizeBytes, target.disableRedZone, diag);
}

/**
 * @brief Verify stack alignment, red-zone, and instruction invariants for one MIR function.
 * @param fn Function to verify.
 * @param target Target ABI and code-model configuration.
 * @param diag Diagnostic sink.
 * @return True if the function satisfies all MIR invariants.
 */
bool verifyFunction(
    const X64Function& fn, const compiler::target::TargetInfo& target, compiler::diag::DiagnosticsEngine& diag)
{
    if (fn.symbolName.empty()) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "Empty MIR function symbol");
        return false;
    }
    if (!fn.hasBody) {
        return true;
    }
    if ((fn.frameSizeBytes % target.layout.stackAlignBytes) != 0u) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "Unaligned MIR stack frame");
        return false;
    }
    if (target.disableRedZone && fn.usesRedZone) {
        diag.emitError(
            compiler::diag::DiagnosticId::InvalidRedZoneAccess, compiler::diag::SourceLocation {}, fn.symbolName);
        return false;
    }
    if (hasInvalidCanaryMetadata(fn)) {
        diag.emitError(compiler::diag::DiagnosticId::VerifierFailure, compiler::diag::SourceLocation {},
            "Invalid stack-protector canary frame offset");
        return false;
    }
    for (const X64Instruction& inst : fn.instructions) {
        if (!verifyInstruction(inst, fn, target, diag)) {
            return false;
        }
    }
    return true;
}

} // namespace

bool MIRVerifier::verify(
    const X64Module& mir, const compiler::target::TargetInfo& target, compiler::diag::DiagnosticsEngine& diag)
{
    if ((target.codeModel == compiler::target::CodeModel::Kernel)
        && (mir.relocationModel != compiler::target::CodeModel::Kernel)) {
        diag.emitError(compiler::diag::DiagnosticId::InvalidKernelRelocation, compiler::diag::SourceLocation {},
            "Mismatched code model");
        return false;
    }

    for (const X64Function& fn : mir.functions) {
        if (!verifyFunction(fn, target, diag)) {
            return false;
        }
    }
    return true;
}

} // namespace compiler::x64
