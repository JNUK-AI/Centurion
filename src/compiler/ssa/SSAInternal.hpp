/**
 * @file SSAInternal.hpp
 * @brief Internal shared declarations for split HIR-to-SSA lowering units.
 */
#pragma once

#include "compiler/ssa/SSA.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

/// @cond INTERNAL
namespace compiler::ssa {
namespace detail {

/**
 * @brief Check if an SSA opcode terminates a basic block.
 * @param op Instruction opcode.
 * @return True for Return, Branch, CondBranch, and Resume.
 */
bool isTerminator(SSAOpcode op);

/**
 * @brief Compute scalar or pointer byte width for a Type.
 * @param t Input type descriptor.
 * @return Width in bytes (1, 2, 4, or 8).
 */
uint8_t sizeOfRich(const compiler::parse::Type& t);

/**
 * @brief Check if a Type requires unsigned integer semantics.
 * @param t Input type descriptor.
 * @return True for unsigned scalars, pointers, bool, and nullptr_t.
 */
bool isUnsignedRich(const compiler::parse::Type& t);

/**
 * @brief Return byte width for a Phase 0 TypeKind fallback.
 * @param kind Scalar TypeKind.
 * @return Byte size (1, 4, or 8).
 */
uint8_t sizeOfTypeKind(compiler::parse::TypeKind kind);

/**
 * @brief Check if a TypeKind uses IEEE-754 floating-point representation.
 * @param kind Scalar TypeKind.
 * @return True for Float32 and Float64.
 */
bool isFloatTypeKind(compiler::parse::TypeKind kind);

/**
 * @brief Check if a BinaryOp compares two scalar or pointer values.
 * @param op Binary operator kind.
 * @return True for relational and equality comparisons.
 */
bool isComparisonOp(compiler::parse::BinaryOp op);

/**
 * @brief Append child statements of a loop or switch statement to an iterative worklist.
 * @param stmt Non-null HIR statement to inspect.
 * @param worklist Output stack of descendant statements.
 */
void enqueueLoopOrSwitchLabelChildren(
    const compiler::hir::HIRStmt* stmt, std::vector<const compiler::hir::HIRStmt*>& worklist);

/**
 * @brief Append child statements of a block, branch, loop, or switch to an iterative worklist.
 * @param stmt Non-null HIR statement to inspect.
 * @param worklist Output stack of descendant statements.
 */
void enqueueLabelSearchChildren(
    const compiler::hir::HIRStmt* stmt, std::vector<const compiler::hir::HIRStmt*>& worklist);

/**
 * @brief Push a list of owned HIR statements onto a worklist in reverse order for preorder DFS.
 * @param stmts Statement vector to enqueue.
 * @param worklist Output DFS stack.
 */
void pushStmtsReverse(const std::vector<std::unique_ptr<compiler::hir::HIRStmt>>& stmts,
    std::vector<const compiler::hir::HIRStmt*>& worklist);

/**
 * @brief Enqueue child statements of control-flow nodes during label precollection.
 * @param stmt Non-null HIR statement to expand.
 * @param worklist Output DFS stack.
 */
void enqueuePrecollectControlChildren(
    const compiler::hir::HIRStmt* stmt, std::vector<const compiler::hir::HIRStmt*>& worklist);

/**
 * @brief Enqueue child statements of switch and try nodes during label precollection.
 * @param stmt Non-null HIR statement to expand.
 * @param worklist Output DFS stack.
 */
void enqueuePrecollectSwitchOrTryChildren(
    const compiler::hir::HIRStmt* stmt, std::vector<const compiler::hir::HIRStmt*>& worklist);

/**
 * @brief Break and continue basic block targets for an enclosing loop.
 */
struct LoopTargets {
    uint32_t continueBlock { 0 }; ///< Target block for continue statements.
    uint32_t breakBlock { 0 }; ///< Target block for break statements.
};

/**
 * @brief Shared lowering metadata for a ternary conditional expression.
 */
struct TernaryTarget {
    uint32_t tempSlot { 0 }; ///< Entry temp slot storing the selected arm value.
    compiler::parse::TypeKind slotKind { compiler::parse::TypeKind::Void }; ///< Scalar slot type.
    uint64_t width { 0 }; ///< Storage width in bytes.
    bool isUnsigned { false }; ///< Unsigned semantics flag.
    bool isFloat { false }; ///< Floating-point semantics flag.
    bool hasVal { false }; ///< True when the ternary produces a non-void value.
    uint32_t mergeBlock { 0 }; ///< Target block after arm evaluation.
};

/**
 * @brief Metadata extracted from a direct or indirect HIR call expression.
 */
struct CallMetadata {
    compiler::parse::TypeKind type { compiler::parse::TypeKind::Void }; ///< Result scalar type.
    compiler::parse::Type richType; ///< Rich result type descriptor.
    std::string calleeSymbol; ///< Direct callee symbol or empty for indirect calls.
    std::vector<compiler::hir::SysVParamABI> callArgABIs; ///< Per-argument ABI classifications.
    compiler::hir::SysVAggregateABI callReturnABI {}; ///< Return value ABI classification.
    bool callHasSret { false }; ///< True when caller supplies sret pointer.
    bool callIsVariadic { false }; ///< True for variadic callees.
    bool hasAggRetDest { false }; ///< True when aggregate return destination is appended.
};

/**
 * @brief Landing-pad state passed across try-statement dispatch helpers.
 */
struct TryDispatchState {
    uint32_t outerDispatch { 0xFFFFFFFFu }; ///< Outer enclosing dispatch block or sentinel.
    bool tryFallsThrough { false }; ///< True when the try body does not end in a terminator.
    uint32_t tryEndBlock { 0 }; ///< Active basic block at the end of the try body.
};

/**
 * @brief Stateful builder constructing one SSAFunction CFG from an HIRFunction.
 */
class FunctionSSABuilder {
public:
    /**
     * @brief Construct a function SSA builder.
     * @param hirFn Source HIR function.
     */
    explicit FunctionSSABuilder(const compiler::hir::HIRFunction& hirFn);

    /**
     * @brief Build all basic blocks and SSA instructions for the function.
     * @return Completed SSAFunction.
     */
    SSAFunction build();

private:
    /** @brief Allocate all HIR local stack slots in the entry block. */
    void emitEntryAllocas();
    /** @brief Materialize incoming function parameters into their entry local slots. */
    void emitParamStores();
    /** @brief Emit an implicit return instruction when a function body falls through. */
    void emitImplicitReturn();
    /** @brief Populate CFG predecessor and successor lists from block terminators. */
    void rebuildBlockCfgEdges();

    /** @brief Allocate a fresh SSA value identifier. @return Unique non-zero SSA value id. */
    uint32_t nextId();
    /** @brief Allocate a temporary Alloca slot at entry block 0. @param kind Scalar TypeKind. @param bytes Storage
     * width in bytes. @return SSA id of the temporary Alloca. */
    uint32_t allocateEntryTemp(compiler::parse::TypeKind kind, uint64_t bytes);
    /** @brief Create a new basic block and return its index. @param label Human-readable block label. @return Block
     * index in ssaFn_.blocks. */
    uint32_t createBlock(std::string label);
    /** @brief Check if the active basic block already ends with a terminator. @return True when current block has a
     * terminator. */
    bool currentBlockTerminated() const;
    /** @brief Append an SSAInstruction to the current basic block. @param inst Instruction to append. */
    void emit(SSAInstruction inst);
    /** @brief Apply per-slot width, signedness, float, and volatile attributes. @param inst Instruction to decorate.
     * @param localIndex Local slot index. @param richType Fallback HIR rich type descriptor. */
    void applySlotAttrs(SSAInstruction& inst, size_t localIndex, const compiler::parse::Type& richType) const;
    /** @brief Normalise an arbitrary scalar SSA value into a 1-bit boolean value. @param valId Input SSA value
     * identifier. @return SSA value holding 0 or 1. */
    uint32_t emitToBool(uint32_t valId);

    /** @brief Lower an integer, floating-point, or boolean constant expression. @param expr Candidate HIR expression.
     * @return SSA value id if matched. */
    std::optional<uint32_t> tryLowerConstExpr(const compiler::hir::HIRExpr* expr);
    /** @brief Lower a local load, local address, or global address expression. @param expr Candidate HIR expression.
     * @return SSA value id if matched. */
    std::optional<uint32_t> tryLowerRefExpr(const compiler::hir::HIRExpr* expr);
    /** @brief Lower a cast expression. @param castExpr Cast HIR expression. @return SSA value id of the cast result. */
    uint32_t lowerCastExpr(const compiler::hir::HIRCastExpr* castExpr);
    /** @brief Lower a binary arithmetic, bitwise, or comparison expression. @param binary Binary HIR expression.
     * @return SSA value id of the binary result. */
    uint32_t lowerBinaryExpr(const compiler::hir::HIRBinaryExpr* binary);
    /** @brief Lower a memory load, store, cast, unary, or binary expression. @param expr Candidate HIR expression.
     * @return SSA value id if matched. */
    std::optional<uint32_t> tryLowerMemOrOpExpr(const compiler::hir::HIRExpr* expr);
    /** @brief Store a boolean result into a short-circuit temp slot and branch to merge. @param tempSlot Destination
     * 1-byte bool slot. @param boolValId Boolean SSA value to store. @param mergeBlock Continuation basic block id. */
    void emitBoolStoreAndBranch(uint32_t tempSlot, uint32_t boolValId, uint32_t mergeBlock);
    /** @brief Lower a short-circuit logical && or || expression. @param logical Logical HIR expression. @return SSA
     * value id holding the boolean result. */
    uint32_t lowerLogicalExpr(const compiler::hir::HIRLogicalExpr* logical);
    /** @brief Lower one arm of a ternary expression and branch to merge. @param armExpr Expression in the then or else
     * arm. @param target Shared ternary metadata. */
    void lowerTernaryArm(const compiler::hir::HIRExpr* armExpr, const TernaryTarget& target);
    /** @brief Lower a ternary conditional expression. @param tern Ternary HIR expression. @return SSA value id of the
     * selected result, or 0 for void. */
    uint32_t lowerTernaryExpr(const compiler::hir::HIRTernaryExpr* tern);
    /** @brief Lower a logical, ternary, or local assignment expression. @param expr Candidate HIR expression. @return
     * SSA value id if matched. */
    std::optional<uint32_t> tryLowerControlOrAssignExpr(const compiler::hir::HIRExpr* expr);
    /** @brief Emit a direct or indirect SSA call instruction. @param opcode Call or CallIndirect opcode. @param meta
     * Extracted call metadata. @param opIds Lowered operand identifiers. @param argTypes Lowered argument TypeKinds.
     * @return SSA value id or 0. */
    uint32_t emitCallInst(SSAOpcode opcode, CallMetadata meta, std::vector<uint32_t> opIds,
        std::vector<compiler::parse::TypeKind> argTypes);
    /** @brief Lower arguments and optional aggregate destination for a call. @param args Argument expression list.
     * @param aggRetDest Optional aggregate return destination. @param opIds Output operand ids. @param argTypes Output
     * argument TypeKinds. */
    void lowerCallArgs(const std::vector<std::unique_ptr<compiler::hir::HIRExpr>>& args,
        const compiler::hir::HIRExpr* aggRetDest, std::vector<uint32_t>& opIds,
        std::vector<compiler::parse::TypeKind>& argTypes);
    /** @brief Lower an atomic fetch-add or fetch-sub expression. @param at Atomic HIR expression. @param ptrId Target
     * pointer SSA id. @param valId Operand value SSA id. @return SSA value id of previous value. */
    uint32_t lowerAtomicFetchAddOrSub(const compiler::hir::HIRAtomicExpr* at, uint32_t ptrId, uint32_t valId);
    /** @brief Lower an atomic fence, load, store, exchange, RMW, or CAS expression. @param at Atomic HIR expression.
     * @return SSA value id or 0 for void ops. */
    uint32_t lowerAtomicExpr(const compiler::hir::HIRAtomicExpr* at);
    /** @brief Lower a direct or indirect call expression. @param expr Candidate HIR expression. @return SSA value id if
     * matched. */
    std::optional<uint32_t> tryLowerCallExpr(const compiler::hir::HIRExpr* expr);
    /** @brief Lower atomic, va_start, dynamic_cast, throw, or sequence expressions. @param expr Candidate HIR
     * expression. @return SSA value id if matched. */
    std::optional<uint32_t> tryLowerSpecialExpr(const compiler::hir::HIRExpr* expr);
    /** @brief Lower an HIR expression and return its SSA value id. @param expr Input HIR expression. @return SSA value
     * id. */
    uint32_t lowerExpr(const compiler::hir::HIRExpr* expr);

    /** @brief Lower a sequence of HIR statements while the current block is open. @param stmts Statement list to lower.
     */
    void lowerStmtList(const std::vector<std::unique_ptr<compiler::hir::HIRStmt>>& stmts);
    /** @brief Emit a load of the active EH exception pointer. @return SSA value id holding _Unwind_Exception*. */
    uint32_t emitLoadEhEx();
    /** @brief Emit a load of the active EH landing-pad selector. @return SSA value id holding the selector index. */
    uint32_t emitLoadEhSel();
    /** @brief Chain to an outer dispatch block or emit Resume. @param outerDispatch Outer dispatch block index or
     * sentinel. */
    void emitEhResumeOrChain(uint32_t outerDispatch);
    /** @brief Populate a landing-pad entry block storing RAX and RDX. @param lpadBlock Landing-pad block index. @param
     * dispatchBlock Handler dispatch block index. */
    void emitLandingPadEntry(uint32_t lpadBlock, uint32_t dispatchBlock);
    /** @brief Build landing-pad action entries for a try statement. @param tryStmt Try statement HIR node. @param
     * myActions Output local actions. @param combinedActions Output local plus inherited outer actions. */
    void buildLandingPadActions(const compiler::hir::HIRTryStmt* tryStmt, std::vector<SSALandingPadAction>& myActions,
        std::vector<SSALandingPadAction>& combinedActions);
    /** @brief Copy an aggregate caught exception object in aligned chunks. @param objPtr Source caught object pointer
     * SSA id. @param dstAddr Destination local slot address SSA id. @param totalBytes Total object size in bytes. */
    void emitStructChunkCopy(uint32_t objPtr, uint32_t dstAddr, uint64_t totalBytes);
    /** @brief Bind a caught exception object pointer into the handler's local slot. @param h Catch handler HIR
     * descriptor. @param objPtr Pointer returned by __cxa_begin_catch. */
    void emitCatchLocalBinding(const compiler::hir::HIRCatchHandler& h, uint32_t objPtr);
    /** @brief Lower one catch handler selector check and body. @param h Catch handler HIR descriptor. @param tIdx LSDA
     * type-table index. @param checkBlock Current selector comparison block id. @param handlerEnds Output exit blocks
     * and fallthrough flags. @return Next selector comparison block id. */
    uint32_t lowerSingleCatchHandler(const compiler::hir::HIRCatchHandler& h, uint32_t tIdx, uint32_t checkBlock,
        std::vector<std::pair<uint32_t, bool>>& handlerEnds);
    /** @brief Connect falling-through try and catch blocks into a merge block. @param state Try body fallthrough state.
     * @param handlerEnds Handler exit blocks and fallthrough flags. */
    void emitTryMergeBlock(const TryDispatchState& state, const std::vector<std::pair<uint32_t, bool>>& handlerEnds);
    /** @brief Populate a noexcept-terminate landing-pad dispatch block. @param state Try body fallthrough state. */
    void lowerNoexceptTryDispatch(const TryDispatchState& state);
    /** @brief Lower a try, cleanup, or noexcept-terminate statement. @param tryStmt Try statement HIR node. */
    void lowerTryStmt(const compiler::hir::HIRTryStmt* tryStmt);

    /** @brief Lower an inline assembly statement. @param asmStmt Inline asm HIR node. */
    void lowerAsmStmt(const compiler::hir::HIRAsmStmt* asmStmt);
    /** @brief Lower a switch statement into sequential comparisons and fallthrough arms. @param sw Switch statement HIR
     * node. */
    void lowerSwitchStmt(const compiler::hir::HIRSwitchStmt* sw);
    /** @brief Lower a do-while loop statement. @param dw Do-while HIR node. */
    void lowerDoWhileStmt(const compiler::hir::HIRDoWhileStmt* dw);
    /** @brief Lower a while loop statement. @param whileStmt While HIR node. */
    void lowerWhileStmt(const compiler::hir::HIRWhileStmt* whileStmt);
    /** @brief Lower a for loop statement. @param forStmt For HIR node. */
    void lowerForStmt(const compiler::hir::HIRForStmt* forStmt);
    /** @brief Lower an if statement with optional else branch. @param ifStmt If HIR node. */
    void lowerIfStmt(const compiler::hir::HIRIfStmt* ifStmt);
    /** @brief Lower variable declaration, return, expression, block, or asm statements. @param stmt Candidate HIR
     * statement. @return True if handled. */
    bool tryLowerSimpleStmt(const compiler::hir::HIRStmt* stmt);
    /** @brief Lower break, continue, label, and goto statements. @param stmt Candidate HIR statement. @return True if
     * handled. */
    bool tryLowerJumpStmt(const compiler::hir::HIRStmt* stmt);
    /** @brief Lower structured control-flow and exception-handling statements. @param stmt Candidate HIR statement.
     * @return True if handled. */
    bool tryLowerControlStmt(const compiler::hir::HIRStmt* stmt);
    /** @brief Lower one HIR statement into SSA instructions and basic blocks. @param stmt HIR statement pointer. */
    void lowerStmt(const compiler::hir::HIRStmt* stmt);
    /** @brief Check iteratively if an HIRStmt subtree contains any HIRLabelStmt. @param stmt Root HIR statement
     * pointer. @return True when a label exists. */
    static bool containsLabelStmt(const compiler::hir::HIRStmt* stmt);
    /** @brief Pre-create SSA basic blocks for every HIRLabelStmt in a statement list. @param stmts Statement list to
     * scan. */
    void precollectLabelBlocks(const std::vector<std::unique_ptr<compiler::hir::HIRStmt>>& stmts);

    struct UnwindFrame {
        uint32_t lpadBlock { 0 };
        uint32_t dispatchBlock { 0 };
        std::vector<SSALandingPadAction> actions;
    };

    /** @brief Lazily allocate entry-block EH spill slots. */
    void ensureEhSlots();
    /** @brief Return or assign a 1-based LSDA type-table index for an RTTI symbol. @param rttiSym Mangled RTTI symbol
     * name. @return 1-based LSDA index. */
    uint32_t getOrAddEhType(const std::string& rttiSym);

    const compiler::hir::HIRFunction& hirFn_; ///< Input HIR function.
    SSAFunction ssaFn_; ///< Output SSA function.
    uint32_t currentBlock_ { 0 }; ///< Active basic block index.
    size_t entryAllocaInsertPos_ { 0 }; ///< Entry-block insertion offset for temp slots.
    uint32_t nextSlotIndex_ { 0 }; ///< Monotonic local/temp slot counter.
    std::vector<uint32_t> slotValues_; ///< Alloca SSA ids indexed by HIR localIndex.
    std::vector<uint8_t> slotSizes_; ///< Scalar byte widths indexed by HIR localIndex.
    std::vector<bool> slotUnsigned_; ///< Unsigned flags indexed by HIR localIndex.
    std::vector<bool> slotFloat_; ///< Floating-point flags indexed by HIR localIndex.
    std::vector<LoopTargets> loopStack_; ///< Active enclosing loop continue/break targets.
    std::vector<UnwindFrame> unwindStack_; ///< Active enclosing try/cleanup landing-pad frames.
    std::unordered_map<std::string, uint32_t> ehTypeIndex_; ///< 1-based LSDA type-table indices.
    bool hasEhSlots_ { false }; ///< True once entry EH spill slots are allocated.
    uint32_t ehExSlot_ { 0 }; ///< Entry alloca holding caught _Unwind_Exception*.
    uint32_t ehSelSlot_ { 0 }; ///< Entry alloca holding landing-pad selector index.
    std::unordered_map<std::string, uint32_t> labelBlocks_; ///< Pre-allocated SSA blocks for goto labels.
};

} // namespace detail
} // namespace compiler::ssa
/// @endcond
