/**
 * @file SSA.hpp
 * @brief Static Single Assignment intermediate representation and builder.
 */
#pragma once

#include "compiler/hir/HIR.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace compiler::ssa {

/**
 * @brief SSA instruction opcodes.
 * @satisfies REQ-ARCH-SSA-01-L01
 */
enum class SSAOpcode {
    ConstInt, ///< Integer or boolean immediate value.
    ConstFloat, ///< IEEE-754 floating-point immediate bit payload.
    Param, ///< Incoming function parameter load.
    Alloca, ///< Local stack slot allocation.
    Load, ///< Load scalar value from an Alloca slot.
    Store, ///< Store scalar value into an Alloca slot.
    AddrOf, ///< Compute stack address of an Alloca slot.
    GlobalAddr, ///< Compute RIP-relative address of a global symbol.
    LoadMem, ///< Load scalar value from an explicit memory address.
    StoreMem, ///< Store scalar value into an explicit memory address.
    Cast, ///< Integer or pointer width and signedness conversion.
    Unary, ///< Unary arithmetic or logical operation.
    Binary, ///< Binary arithmetic, shift, bitwise, or comparison operation.
    Call, ///< Direct function call by ELF symbol name.
    CallIndirect, ///< Indirect virtual function call through computed address.
    DynCast, ///< Runtime dynamic_cast RTTI inheritance walk.
    LandingPad, ///< Receive unwind exception pointer in RAX and selector in RDX.
    EhSelector, ///< Read unwind selector index produced by personality routine.
    Resume, ///< Resume unwinding to caller frame with _Unwind_Resume.
    VaStart, ///< Initialise SysV AMD64 variadic argument descriptor.
    AtomicLoad, ///< Atomic memory load.
    AtomicStore, ///< Atomic memory store.
    AtomicExchange, ///< Atomic exchange (XCHG).
    AtomicFetchAdd, ///< Atomic fetch-and-add (LOCK XADD).
    AtomicCompareExchange, ///< Atomic compare-and-exchange (LOCK CMPXCHG).
    AtomicFence, ///< Hardware memory barrier (LFENCE/SFENCE/MFENCE).
    InlineAsm, ///< Privileged or volatile inline assembly instruction.
    Branch, ///< Unconditional jump to targetBlockA.
    CondBranch, ///< Conditional branch to targetBlockA or targetBlockB.
    Return ///< Return from function with optional operand.
};

/**
 * @brief Inline assembly metadata attached to an InlineAsm SSA instruction.
 * @satisfies REQ-ARCH-SSA-01-L01
 */
struct SSAAsmPayload {
    bool isVolatile { false }; ///< True when marked volatile.
    std::string asmTemplate; ///< Assembly instruction template text.
    std::vector<std::string> outputConstraints; ///< Output operand constraint strings.
    std::vector<std::string> inputConstraints; ///< Input operand constraint strings.
    std::vector<std::string> clobbers; ///< Clobbered register or memory names.
};

/**
 * @brief Global data object or constant literal in an SSA module.
 * @satisfies REQ-ARCH-SSA-01-L01
 */
struct SSAGlobal {
    std::string symbolName; ///< Unique ELF symbol name.
    compiler::hir::SectionKind section { compiler::hir::SectionKind::Rodata }; ///< Target ELF section placement.
    uint64_t sizeBytes { 0 }; ///< Object size in bytes.
    uint64_t alignBytes { 1 }; ///< Object alignment in bytes.
    std::vector<uint8_t> bytes; ///< Initialised data bytes for .rodata and .data.
    std::vector<compiler::hir::HIRDataReloc> relocations; ///< 64-bit data relocations for vtables and RTTI.
    std::string comdatGroup; ///< Non-empty ELF SHT_GROUP COMDAT signature symbol.
    bool isWeak { false }; ///< True when emitted with STB_WEAK linkage.
    bool isLocal { false }; ///< True when emitted with STB_LOCAL internal linkage.
    /**
     * @brief True when hidden symbol visibility (STV_HIDDEN) applies.
     * @satisfies REQ-ELF-4.3-02-L03
     */
    bool isHiddenVisibility { false };
};

/**
 * @brief Single immutable SSA instruction inside a basic block.
 * @satisfies REQ-ARCH-SSA-01-L01
 */
struct SSAInstruction {
    uint32_t id { 0 }; ///< Unique SSA value identifier when hasResult is true.
    SSAOpcode opcode { SSAOpcode::ConstInt }; ///< Instruction opcode.
    compiler::parse::TypeKind type { compiler::parse::TypeKind::Int32 }; ///< Result or operation scalar type.
    int64_t immValue { 0 }; ///< Immediate value, parameter index, or output count.
    compiler::parse::UnaryOp unaryOp { compiler::parse::UnaryOp::Negate }; ///< Unary sub-opcode for Unary.
    compiler::parse::BinaryOp binaryOp { compiler::parse::BinaryOp::Add }; ///< Binary sub-opcode for Binary.
    std::vector<uint32_t> operands; ///< Input SSA value identifiers.
    std::string callee; ///< Target ELF or global symbol name.
    uint32_t targetBlockA { 0 }; ///< Jump target or true-branch block id.
    uint32_t targetBlockB { 0 }; ///< False-branch block id for CondBranch.
    bool hasResult { false }; ///< True if this instruction defines SSA value id.
    uint64_t sizeBytes { 8 }; ///< Operation byte width (1, 2, 4, 8, or slot size).
    bool isUnsigned { false }; ///< True when operand or value uses unsigned semantics.
    bool isVolatile { false }; ///< True for volatile MMIO memory accesses.
    uint8_t srcSizeBytes { 8 }; ///< Source value byte width for Cast instructions.
    bool srcUnsigned { false }; ///< Source value signedness flag for Cast instructions.
    bool isFloat { false }; ///< True when result or operation uses IEEE-754 floating-point semantics.
    bool srcIsFloat { false }; ///< True when source operand uses IEEE-754 floating-point semantics.
    std::vector<compiler::parse::TypeKind> callArgTypes {}; ///< Ordered argument TypeKinds for SysV call lowering.
    std::vector<compiler::hir::SysVParamABI> callArgABIs {}; ///< Ordered SysV argument ABI descriptors.
    compiler::hir::SysVAggregateABI callReturnABI {}; ///< SysV aggregate return classification for Call/CallIndirect.
    bool callHasSret { false }; ///< True when arg 0 is a hidden sret output pointer.
    bool callIsVariadic { false }; ///< True when calling a variadic function.
    bool hasAggRetDest { false }; ///< True when last operand is 1-16B aggregate return destination address.
    bool isThreadLocal { false }; ///< True when GlobalAddr targets a TLS (.tdata/.tbss) symbol.
    int64_t atomicMemOrder { 5 }; ///< Memory ordering constant for atomic instructions.
    uint32_t unwindBlock { 0xFFFFFFFFu }; ///< Optional landing-pad block index for Call/CallIndirect.
    SSAAsmPayload asmData {}; ///< Inline assembly payload when opcode is InlineAsm.
};

/**
 * @brief Exception handler or cleanup action recorded on a landing-pad block.
 * @satisfies REQ-ARCH-SSA-01-L01
 * @satisfies REQ-CPP23-14-01-L09
 */
struct SSALandingPadAction {
    bool isCleanup { false }; ///< True for RAII cleanup action (ttypeIndex == 0).
    bool isCatchAll { false }; ///< True for catch(...) handler.
    std::string rttiSym; ///< Matched _ZTI symbol name, or empty for cleanup/catch-all.
    uint32_t ttypeIndex { 0 }; ///< Positive 1-based LSDA type-table index for catch handlers.
};

/**
 * @brief Single-entry single-exit basic block in an SSA control-flow graph.
 * @satisfies REQ-ARCH-SSA-01-L01
 */
struct SSABasicBlock {
    uint32_t id { 0 }; ///< Zero-based basic block index inside the function.
    std::string label; ///< Human-readable block label.
    std::vector<SSAInstruction> instructions; ///< Ordered instructions ending with a terminator.
    std::vector<uint32_t> predecessors; ///< Predecessor block indices.
    std::vector<uint32_t> successors; ///< Successor block indices.
    bool isLandingPad { false }; ///< True when block is an exception unwind landing pad.
    std::vector<SSALandingPadAction> lpActions; ///< Ordered catch and cleanup actions for LSDA emission.
};

/**
 * @brief Lowered SSA function with explicit control-flow blocks.
 * @satisfies REQ-ARCH-SSA-01-L01
 */
struct SSAFunction {
    std::string symbolName; ///< Mangled or extern "C" ELF symbol name.
    compiler::parse::TypeKind returnType { compiler::parse::TypeKind::Int32 }; ///< Function return type.
    std::vector<compiler::parse::TypeKind> paramTypes; ///< Ordered parameter types.
    bool hasBody { false }; ///< True when function has executable blocks.
    bool isVariadic { false }; ///< True when function accepts C variadic arguments.
    bool hasSretParam { false }; ///< True when param 0 is a hidden sret output pointer.
    compiler::hir::SysVAggregateABI returnABI; ///< SysV aggregate return classification.
    std::vector<compiler::hir::SysVParamABI> paramABIs; ///< Ordered SysV parameter ABI descriptors.
    std::string comdatGroup; ///< Non-empty ELF SHT_GROUP COMDAT signature symbol.
    bool isWeak { false }; ///< True when emitted with STB_WEAK linkage.
    bool isExplicitWeak { false }; ///< True when marked explicitly weak and not inlineable.
    bool isLocal { false }; ///< True when emitted with STB_LOCAL internal linkage.
    bool hasExceptionHandling { false }; ///< True when function contains landing pads or unwind calls.
    /**
     * @brief True when marked with no_stack_protector to suppress stack canaries.
     * @satisfies REQ-ARCH-SSA-02-L01
     */
    bool noStackProtector { false };
    /**
     * @brief True when hidden symbol visibility (STV_HIDDEN) applies.
     * @satisfies REQ-ELF-4.3-02-L03
     */
    bool isHiddenVisibility { false };
    std::vector<SSABasicBlock> blocks; ///< Control-flow graph basic blocks.
    uint32_t nextValueId { 1 }; ///< Monotonic SSA value identifier counter.
};

/**
 * @brief Complete SSA translation unit passed to x86-64 lowering.
 * @satisfies REQ-ARCH-SSA-01-L02
 */
struct SSAModule {
    std::vector<SSAGlobal> globals; ///< Global variables and constant literals.
    std::vector<SSAFunction> functions; ///< Functions in module order.
    std::vector<std::string> weakUndefSymbols; ///< Undefined external symbols declared with weak linkage.
};

/**
 * @brief Builds verified SSA CFG modules from HIR.
 * @satisfies REQ-ARCH-SSA-01-L02
 */
class SSABuilder {
public:
    /**
     * @brief Lower an HIRModule into an SSAModule.
     * @param hir Verified HIR module.
     * @return Lowered SSAModule.
     * @satisfies REQ-ARCH-SSA-01-L02
     */
    static SSAModule build(const compiler::hir::HIRModule& hir);
};

} // namespace compiler::ssa
