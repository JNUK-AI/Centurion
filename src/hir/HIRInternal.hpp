/**
 * @file HIRInternal.hpp
 * @brief Internal shared declarations for modular AST-to-HIR lowering units.
 */
#pragma once

#include "compiler/hir/HIR.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace compiler::hir_detail {

/**
 * @brief Layout metadata describing primary and secondary address points inside _ZTV.
 * @satisfies REQ-ABI-ITANIUM-03
 */
struct VtableLayoutInfo {
    uint64_t primaryAddrPoint { 16u }; ///< Byte offset from _ZTV start to primary vptr target.
    std::vector<uint64_t> secAddrPoints; ///< Byte offsets to secondary vtable vptr targets.
    uint64_t totalBytes { 16u }; ///< Total byte size of the emitted _ZTV global.
};

/**
 * @brief Append an integer value in little-endian byte order into a byte vector.
 * @param out Destination byte vector.
 * @param val Integer payload.
 * @param sizeBytes Byte width (1, 2, 4, or 8).
 * @satisfies REQ-ABI-ITANIUM-03
 */
void appendIntBytes(std::vector<uint8_t>& out, uint64_t val, uint64_t sizeBytes);

/**
 * @brief Write a signed 64-bit value in little-endian order at byteOffset inside out.
 * @param out Destination byte vector.
 * @param byteOffset Start offset in bytes.
 * @param val Signed 64-bit value to encode.
 * @satisfies REQ-ABI-ITANIUM-03
 */
void writeInt64LE(std::vector<uint8_t>& out, uint64_t byteOffset, int64_t val);

/**
 * @brief Compute primary and secondary vtable section offsets for a class.
 * @param sd Target StructDecl.
 * @param tu Active TranslationUnit.
 * @return Populated VtableLayoutInfo descriptor.
 * @satisfies REQ-ABI-ITANIUM-03
 */
VtableLayoutInfo computeVtableLayout(const StructDecl* sd, const TranslationUnit& tu);

/**
 * @brief Find byte offset of a direct base class subobject within derivedSd.
 * @param derivedSd Complete derived StructDecl.
 * @param baseName Qualified name of direct non-virtual base class.
 * @return Byte offset of base subobject, or zero if not found.
 * @satisfies REQ-ABI-ITANIUM-03
 */
uint64_t findDirectBaseSubobjOffset(const StructDecl* derivedSd, const std::string& baseName);

/**
 * @brief Find base class constructor FunctionDecl matching initializer arguments best.
 * @param bSd Target base StructDecl.
 * @param baseInit Optional base MemberInit node, or nullptr for zero-arg default ctor.
 * @return Matching constructor FunctionDecl pointer or nullptr.
 * @satisfies REQ-ABI-ITANIUM-03
 */
const FunctionDecl* findMatchingBaseCtorDecl(const StructDecl* bSd, const MemberInit* baseInit);

/**
 * @brief Compute Itanium _ZTI and _ZTS ELF symbol names and NTBS string for any Type.
 * @param type AST Type descriptor.
 * @param abi ABI calculator for struct mangling.
 * @param outRttiSym Output _ZTI symbol name.
 * @param outZtsSym Output _ZTS symbol name.
 * @param outZtsText Output null-terminated _ZTS payload without NUL.
 * @satisfies REQ-ABI-ITANIUM-03
 */
void computeTypeInfoNames(
    const Type& type,
    const ABIInfo& abi,
    std::string& outRttiSym,
    std::string& outZtsSym,
    std::string& outZtsText);

/**
 * @brief Find a StructDecl by name, preferring a complete definition over a forward declaration.
 * @param tu Enclosing TranslationUnit.
 * @param structName Struct name to search.
 * @return Pointer to matching StructDecl or nullptr.
 * @satisfies REQ-ABI-ITANIUM-03
 */
const StructDecl* findStructDecl(const TranslationUnit& tu, const std::string& structName);

/**
 * @brief Emit deduplicated Itanium _ZTS and _ZTI globals into .rodata for a Type.
 * @param type Target AST Type.
 * @param tu Enclosing TranslationUnit for base-class lookup.
 * @param module Target HIRModule.
 * @param emitted Set of already emitted global symbol names.
 * @param abi ABI calculator for mangling.
 * @return Mangled _ZTI ELF symbol name.
 * @satisfies REQ-ABI-ITANIUM-03
 */
std::string ensureTypeInfoGlobals(
    const Type& type,
    const TranslationUnit& tu,
    HIRModule& module,
    std::unordered_set<std::string>& emitted,
    const ABIInfo& abi);

/**
 * @brief Find an AST FunctionDecl by qualified or unqualified name.
 * @param tu Enclosing TranslationUnit.
 * @param funcName Target function name.
 * @return Pointer to matching FunctionDecl or nullptr.
 * @satisfies REQ-ABI-ITANIUM-03
 */
const FunctionDecl* findFunctionDecl(const TranslationUnit& tu, const std::string& funcName);

/**
 * @brief Tracks lexical variable-to-slot mappings and global symbols during AST-to-HIR lowering.
 * @satisfies REQ-ABI-ITANIUM-03
 */
class LoweringState {
public:
    /**
     * @brief Construct lowering state for one function.
     * @param tu Enclosing translation unit for struct layout lookup.
     * @param module Enclosing HIRModule receiving interned string globals.
     * @param symbols Translation-unit function symbol map.
     * @param globalSymbols Map from global name to ELF symbol name.
     * @param outFunc Target HIRFunction receiving localTypes.
     * @param abi ABI calculator for RTTI and vtable mangling.
     * @param emittedRtti Deduplicated emitted RTTI and vtable symbols.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    LoweringState(
        const TranslationUnit& tu,
        HIRModule& module,
        const std::unordered_map<std::string, std::string>& symbols,
        const std::unordered_map<std::string, std::string>& globalSymbols,
        HIRFunction& outFunc,
        const ABIInfo& abi,
        std::unordered_set<std::string>& emittedRtti);

    /**
     * @brief Compute byte size of any resolved AST Type.
     * @param t Type descriptor.
     * @return Storage size in bytes.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    uint64_t sizeOfType(const Type& t) const;

    /**
     * @brief Allocate a local variable slot in the current lexical scope.
     * @param name Variable identifier.
     * @param richType Full variable Type descriptor.
     * @return Assigned zero-based local slot index.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    uint32_t declareLocal(const std::string& name, const Type& richType);

    /**
     * @brief Check if a variable identifier exists in active local scopes.
     * @param name Variable identifier.
     * @param outIndex Output local slot index.
     * @return True if found locally.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    bool findLocal(const std::string& name, uint32_t& outIndex) const;

    /**
     * @brief Record the active AST FunctionDecl for static-local mangling.
     * @param fn Active AST FunctionDecl.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void setActiveFuncDecl(const FunctionDecl* fn)
    {
        activeFuncDecl_ = fn;
    }

    /**
     * @brief Record the hidden sret output pointer local slot index.
     * @param slot Local slot index holding the sret destination pointer.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void setSretLocalSlot(uint32_t slot)
    {
        sretLocalSlot_ = slot;
        hasSretLocal_ = true;
    }

    /**
     * @brief Mark a local parameter slot as holding an invisible reference for non-trivial structs.
     * @param slot Local slot index.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void markNonTrivialParamSlot(uint32_t slot)
    {
        nonTrivialParamSlots_.insert(slot);
    }

    /**
     * @brief Check if a local slot holds an invisible pointer for a non-trivial struct parameter.
     * @param slot Local slot index.
     * @return True when the slot stores a pointer to the caller's object.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    bool isNonTrivialParamSlot(uint32_t slot) const
    {
        return nonTrivialParamSlots_.contains(slot);
    }

    /**
     * @brief Emit byte-accurate copy stores from srcAddr into dstAddr in 8/4/2/1-byte chunks.
     * @param dstAddr Base destination address expression.
     * @param srcAddr Base source address expression.
     * @param sizeBytes Number of bytes to copy.
     * @param outStmts Output statement list receiving copy stores.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void emitCopyBytes(
        std::unique_ptr<HIRExpr> dstAddr,
        std::unique_ptr<HIRExpr> srcAddr,
        uint64_t sizeBytes,
        std::vector<std::unique_ptr<HIRStmt>>& outStmts);

    /**
     * @brief Zero-initialize a contiguous byte range at the given address.
     * @param dstAddr HIR expression evaluating to the destination base address.
     * @param sizeBytes Number of bytes to clear.
     * @param outStmts Statement vector that receives the zeroing instructions.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void emitZeroBytes(
        std::unique_ptr<HIRExpr> dstAddr,
        uint64_t sizeBytes,
        std::vector<std::unique_ptr<HIRStmt>>& outStmts);

    /**
     * @brief Check if a struct or its aggregate subobjects declare any NSDMI.
     * @param sd Struct declaration to inspect.
     * @return True when at least one non-static field has a default initializer.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    bool structHasAnyNsdmi(const StructDecl* sd) const;

    /**
     * @brief Emit default member initializers (NSDMIs) for omitted aggregate fields.
     * @param sd Target struct declaration.
     * @param baseSlot Local slot index of the outermost object.
     * @param baseOffset Byte offset of this subobject relative to baseSlot.
     * @param skippedFields Field indices that already received explicit initializers.
     * @param alreadyZeroed True when the storage was already zero-initialized.
     * @param outStmts Statement vector that receives the emitted stores.
     * @param baseIsPtr True when baseSlot holds a pointer value rather than local stack storage.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void emitStructDefaultMemberInits(
        const StructDecl* sd,
        uint32_t baseSlot,
        uint64_t baseOffset,
        const std::unordered_set<size_t>& skippedFields,
        bool alreadyZeroed,
        std::vector<std::unique_ptr<HIRStmt>>& outStmts,
        bool baseIsPtr = false);

    /**
     * @brief Emit parenthesized or cast aggregate initialization into target storage.
     * @param sd Target aggregate struct declaration.
     * @param dstPtrSlot Local pointer slot holding the destination object address.
     * @param args Ordered initializer expressions for direct bases and own fields.
     * @param outStmts Statement vector that receives the emitted initialization sequence.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void emitAggregateInitToPtr(
        const StructDecl* sd,
        uint32_t dstPtrSlot,
        const std::vector<Expr*>& args,
        std::vector<std::unique_ptr<HIRStmt>>& outStmts);

    /**
     * @brief Copy- or move-construct a struct object, recursing memberwise for non-trivial implicit types.
     * @param sd Target struct declaration.
     * @param dstPtr Destination object address expression.
     * @param srcPtr Source object address expression.
     * @param preferMove True when moving from an rvalue/xvalue source.
     * @param outStmts Statement vector that receives the emitted construction sequence.
     * @param skipSelfCtor True when synthesizing the body of a defaulted copy/move constructor itself.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void emitStructCopyOrMove(
        const StructDecl* sd,
        std::unique_ptr<HIRExpr> dstPtr,
        std::unique_ptr<HIRExpr> srcPtr,
        bool preferMove,
        std::vector<std::unique_ptr<HIRStmt>>& outStmts,
        bool skipSelfCtor = false);

    /**
     * @brief Copy- or move-assign a struct object, recursing memberwise for non-trivial implicit types.
     * @param sd Target struct declaration.
     * @param dstPtr Destination object address expression.
     * @param srcPtr Source object address expression.
     * @param preferMove True when assigning from an rvalue/xvalue source.
     * @param outStmts Statement vector that receives the emitted assignment sequence.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void emitStructCopyOrMoveAssign(
        const StructDecl* sd,
        std::unique_ptr<HIRExpr> dstPtr,
        std::unique_ptr<HIRExpr> srcPtr,
        bool preferMove,
        std::vector<std::unique_ptr<HIRStmt>>& outStmts);

    /**
     * @brief Lower any struct-valued expression into an address pointing to its storage.
     * @param expr Source struct-typed AST expression.
     * @return HIR expression evaluating to the struct's memory address.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    std::unique_ptr<HIRExpr> lowerStructAddr(const Expr* expr);

    /**
     * @brief Apply ISO §7.6.1.3 default argument promotions for variadic ellipsis arguments.
     * @param argExpr Variadic argument AST expression.
     * @return Lowered and promoted HIR argument expression, plus its promoted Type.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    std::pair<std::unique_ptr<HIRExpr>, Type> lowerVariadicEllipsisArg(const Expr* argExpr);

    /**
     * @brief Lower a call argument expression, materializing temporary storage for reference parameters.
     * @param argExpr Source AST argument expression.
     * @param paramType Target parameter Type descriptor.
     * @return Lowered argument HIRExpr (value or address).
     * @satisfies REQ-ABI-ITANIUM-03
     */
    std::unique_ptr<HIRExpr> lowerArgForParam(const Expr* argExpr, const Type& paramType);

    /**
     * @brief Classify a parameter type for SysV AMD64 argument lowering.
     * @param paramType Source parameter type to classify.
     * @return SysVParamABI entry; non-trivial aggregates decay to indirect pointer passing.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    SysVParamABI classifyCallArgABI(const Type& paramType) const;

    /**
     * @brief Lower a call argument and record its matching SysV ABI classification.
     * @param call Target HIRCallExpr that receives the argument and ABI metadata.
     * @param argExpr Argument AST expression to lower.
     * @param calleeDecl Optional resolved callee declaration for parameter types.
     * @param paramIdx Zero-based parameter index inside calleeDecl.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void appendCallArgWithABI(
        HIRCallExpr& call,
        const Expr* argExpr,
        const FunctionDecl* calleeDecl,
        size_t paramIdx);

    /**
     * @brief Wrap a call expression returning a SysV aggregate into a temporary local slot.
     * @param call Lowered HIRCallExpr node.
     * @param retType Source return type of the callee.
     * @return Original call if scalar/void, or an HIRSeqExpr returning the aggregate temporary address.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    std::unique_ptr<HIRExpr> wrapCallAggregateReturn(
        std::unique_ptr<HIRCallExpr> call,
        const Type& retType);

    /**
     * @brief Emit store statements initializing captured lambda fields into targetSlot.
     * @param lam Source LambdaExpr AST node.
     * @param targetSlot Local stack slot index holding the closure object.
     * @param stmtsOut Output statement vector receiving initialization stores.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void emitLambdaCaptures(
        const LambdaExpr* lam,
        uint32_t targetSlot,
        std::vector<std::unique_ptr<HIRStmt>>& stmtsOut);

    /**
     * @brief Intern a string literal into .rodata and return its unique ELF symbol.
     * @param str Decoded string bytes.
     * @return Assigned ELF symbol name.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    std::string internString(const std::string& str);

    /**
     * @brief Lower an lvalue AST expression into an address HIRExpr.
     * @param expr Lvalue expression (DeclRef, Deref, Member, or Subscript).
     * @return Owned address HIRExpr.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    std::unique_ptr<HIRExpr> lowerLValueAddr(const Expr* expr);

    /**
     * @brief Wrap an HIR expression in HIRCastExpr when floating-point or bool conversion is needed.
     * @param expr Source HIR expression.
     * @param targetType Destination C++23 Type.
     * @return Original or cast-wrapped HIR expression.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    std::unique_ptr<HIRExpr> wrapImplicitCast(std::unique_ptr<HIRExpr> expr, const Type& targetType);

    /**
     * @brief Dereference a reference-typed scalar or pointer HIR expression into its rvalue.
     * @param expr Source HIR expression.
     * @return Loaded rvalue expression when @p expr is a scalar or pointer reference, otherwise @p expr.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    std::unique_ptr<HIRExpr> derefScalarOrPtrRef(std::unique_ptr<HIRExpr> expr);

    /**
     * @brief Adjust a struct pointer or reference by a static byte offset.
     * @param ptr Lowered base pointer HIR expression.
     * @param delta Signed byte offset delta.
     * @param nullCheck True for pointer conversions that preserve null pointers.
     * @return Adjusted pointer HIR expression.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    std::unique_ptr<HIRExpr> adjustPtrStatic(
        std::unique_ptr<HIRExpr> ptr,
        int64_t delta,
        bool nullCheck);

    /**
     * @brief Adjust a derived struct pointer or reference to match dstType's base subobject.
     * @param ptr Lowered pointer HIR expression.
     * @param srcType Original expression Type.
     * @param dstType Target Type.
     * @param nullCheck True for pointer conversions that preserve null pointers.
     * @return Adjusted pointer HIR expression.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    std::unique_ptr<HIRExpr> adjustStructPtrConversion(
        std::unique_ptr<HIRExpr> ptr,
        const Type& srcType,
        const Type& dstType,
        bool nullCheck);

    /**
     * @brief Extract and optionally sign-extend a bit-field from a raw storage unit load.
     * @param rawUnit Loaded unsigned storage unit expression.
     * @param bitOffset Bit position inside storage unit.
     * @param bitWidth Width of the bit-field in bits.
     * @param fieldType Target field C++23 Type.
     * @return Extracted field HIR expression.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    std::unique_ptr<HIRExpr> emitExtractBitfield(
        std::unique_ptr<HIRExpr> rawUnit,
        uint32_t bitOffset,
        uint32_t bitWidth,
        const Type& fieldType);

    /**
     * @brief Emit a read-modify-write bit-field store preserving adjacent bits.
     * @param addrExpr Lowered address of the backing storage unit.
     * @param unitBytes Storage unit byte size (1, 2, 4, or 8).
     * @param bitOffset Bit offset inside storage unit.
     * @param bitWidth Bit-field width in bits.
     * @param fieldType Field C++23 Type.
     * @param newVal New value expression to store into the bit-field.
     * @return Sequence expression returning the stored field value.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    std::unique_ptr<HIRExpr> emitStoreBitfield(
        std::unique_ptr<HIRExpr> addrExpr,
        uint64_t unitBytes,
        uint32_t bitOffset,
        uint32_t bitWidth,
        const Type& fieldType,
        std::unique_ptr<HIRExpr> newVal);

    /**
     * @brief Lower an AST expression to an owned HIRExpr.
     * @param expr Input AST expression.
     * @return Owned lowered HIRExpr.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    std::unique_ptr<HIRExpr> lowerExpr(const Expr* expr);

    /**
     * @brief Lower an AST statement to an owned HIRStmt.
     * @param stmt Input AST statement.
     * @return Owned lowered HIRStmt.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    std::unique_ptr<HIRStmt> lowerStmt(const Stmt* stmt);

    /**
     * @brief Enable coroutine frame variable lowering inside a resume function.
     * @param frameLocalIdx Local slot index holding the coroutine frame pointer.
     * @param frameOffsets Map from variable name to byte offset in the frame.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void enableCoroutineFrame(
        uint32_t frameLocalIdx,
        std::unordered_map<std::string, uint64_t> frameOffsets)
    {
        inCoroResume_ = true;
        coroFrameLocalIdx_ = frameLocalIdx;
        coroFrameOffsets_ = std::move(frameOffsets);
    }

    /**
     * @brief Read active coroutine frame offsets keyed by variable identifier.
     * @return Const reference to the frame offset map.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    const std::unordered_map<std::string, uint64_t>& coroFrameOffsets() const
    {
        return coroFrameOffsets_;
    }

    /**
     * @brief Record or update a coroutine frame byte offset for a local variable.
     * @param name Local variable identifier.
     * @param offset Byte offset within the coroutine frame.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void setCoroFrameOffset(const std::string& name, uint64_t offset)
    {
        coroFrameOffsets_[name] = offset;
    }

    /**
     * @brief Record if the enclosing AST function is declared consteval.
     * @param flag True when lowering a consteval function body.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void setIsConstevalFunc(bool flag)
    {
        isConstevalFunc_ = flag;
    }

    /**
     * @brief Set enclosing struct qualified name when lowering a struct method.
     * @param ownerStruct Struct qualified name.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void setOwnerStruct(std::string ownerStruct)
    {
        currentOwnerStruct_ = std::move(ownerStruct);
    }

    /**
     * @brief Set the active destructor owner struct and virtual base cleanup flag.
     * @param dtorStruct Owning StructDecl pointer, or nullptr outside destructors.
     * @param destroyVirtualBases True for complete (D1) destructors, false for base-subobject (D2) destructors.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void setDestructorStruct(const StructDecl* dtorStruct, bool destroyVirtualBases = true)
    {
        currentDtorStruct_ = dtorStruct;
        destroyVirtualBases_ = destroyVirtualBases;
    }

    /**
     * @brief Push a root RAII destructor scope for top-level function statements.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void pushDtorScope()
    {
        dtorScopes_.emplace_back();
    }

    /**
     * @brief Pop top RAII destructor scope and emit reverse-order calls into outStmts.
     * @param outStmts Output statement vector receiving destructor calls.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void popAndDestroyScope(std::vector<std::unique_ptr<HIRStmt>>& outStmts);

    /**
     * @brief Emit destruction calls for own fields (reverse order) and base class of a struct.
     * @param sd Owning StructDecl pointer.
     * @param outStmts Output statement vector receiving destructor calls.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void emitDestroyStructMembersAndBase(const StructDecl* sd, std::vector<std::unique_ptr<HIRStmt>>& outStmts);

private:
    /**
     * @brief Recorded destructible local variable slot in an active lexical scope.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    struct ScopeDtorEntry {
        uint32_t localIndex { 0 }; ///< Stack local slot index.
        std::string structName; ///< Qualified StructDecl name.
        uint64_t arrayCount { 0 }; ///< Zero for scalar struct, element count for array.
        bool isEndCatch { false }; ///< True when entry calls __cxa_end_catch on exit or unwind.
    };

public:
    /**
     * @brief Lower a single AST CatchClause into an HIRCatchHandler with __cxa_end_catch RAII.
     * @param cc Parsed AST CatchClause.
     * @param appendRethrow True for constructor/destructor function-try-blocks (ISO §14.1/15).
     * @return Populated HIRCatchHandler.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    HIRCatchHandler lowerCatchClause(const CatchClause& cc, bool appendRethrow);

    /**
     * @brief Lower a slice of AST statements, wrapping remaining statements in RAII cleanup regions.
     * @param stmts Statement list to lower.
     * @param startIdx Starting index in @p stmts.
     * @param outStmts Output HIR statement vector.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void lowerStmtListWithCleanup(
        const std::vector<Stmt*>& stmts,
        size_t startIdx,
        std::vector<std::unique_ptr<HIRStmt>>& outStmts);

    /**
     * @brief Build pointer to element inside a local stack slot at byteOffset.
     * @param slotIdx Local slot index.
     * @param byteOffset Constant byte offset from slot start.
     * @return Owned address HIRExpr.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    std::unique_ptr<HIRExpr> makeElemPtr(uint32_t slotIdx, uint64_t byteOffset);

    /**
     * @brief Check if any scope from minDepth upward contains destructible locals.
     * @param minDepth Inclusive minimum scope stack depth.
     * @return True when at least one destructible local is active.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    bool hasActiveDtorsFrom(size_t minDepth) const;

    /**
     * @brief Check if any active scope contains destructible locals.
     * @return True when at least one destructible local is active.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    bool hasActiveDtors() const;

    /**
     * @brief Emit destructor calls for a list of local entries in reverse declaration order.
     * @param entries Scope entries declared in forward order.
     * @param outStmts Output statement list.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void emitDestroyEntries(const std::vector<ScopeDtorEntry>& entries, std::vector<std::unique_ptr<HIRStmt>>& outStmts);

    /**
     * @brief Emit destructor calls for all active scopes from innermost down to minDepth.
     * @param minDepth Inclusive minimum scope stack depth.
     * @param outStmts Output statement list.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void emitDestroyScopesDownTo(size_t minDepth, std::vector<std::unique_ptr<HIRStmt>>& outStmts);

    /**
     * @brief Register a materialized temporary slot for loop-end destruction under P2718R2.
     * @param slotIdx Local stack slot holding the temporary struct object.
     * @param objType Object type stored in @p slotIdx.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void registerTempDestructorIfExtended(uint32_t slotIdx, const Type& objType);

    /**
     * @brief Lower a branch statement into a target statement list.
     * @param branch Input branch AST statement.
     * @param outStmts Output HIR statement vector.
     * @satisfies REQ-ABI-ITANIUM-03
     */
    void lowerBranchInto(const Stmt* branch, std::vector<std::unique_ptr<HIRStmt>>& outStmts);

private:
    const TranslationUnit& tu_; ///< Enclosing AST translation unit.
    HIRModule& module_; ///< Target HIRModule.
    const std::unordered_map<std::string, std::string>& symbols_; ///< Source-to-ELF symbol map.
    const std::unordered_map<std::string, std::string>& globalSymbols_; ///< Global-to-ELF symbol map.
    HIRFunction& func_; ///< Output HIRFunction.
    const ABIInfo& abi_; ///< ABI calculator for RTTI/vtable mangling.
    std::unordered_set<std::string>& emittedRtti_; ///< Deduplicated emitted RTTI/vtable symbols.
    std::vector<std::unordered_map<std::string, uint32_t>> scopes_; ///< Active variable slot scopes.
    std::unordered_map<std::string, std::string> asmRegBindings_; ///< Active GNU register asm bindings.
    std::vector<std::vector<ScopeDtorEntry>> dtorScopes_; ///< Active RAII destructor scopes.
    std::vector<size_t> loopScopeBase_; ///< Dtor scope stack depths at loop/switch entries.
    const StructDecl* currentDtorStruct_ { nullptr }; ///< Owning struct when lowering a destructor.
    bool destroyVirtualBases_ { true }; ///< True when active destructor destroys virtual base subobjects.
    std::string currentOwnerStruct_; ///< Active owning struct for member methods.
    bool isConstevalFunc_ { false }; ///< True when lowering a consteval function body.
    bool inCoroResume_ { false }; ///< True when lowering a coroutine resume state machine.
    uint32_t coroFrameLocalIdx_ { 0 }; ///< Local slot index storing coroutine frame address.
    std::unordered_map<std::string, uint64_t> coroFrameOffsets_; ///< Frame byte offsets per variable.
    const FunctionDecl* activeFuncDecl_ { nullptr }; ///< Active AST FunctionDecl for static-local mangling.
    uint32_t sretLocalSlot_ { 0 }; ///< Local slot holding hidden sret destination pointer.
    bool hasSretLocal_ { false }; ///< True when current function uses hidden sret pointer.
    std::unique_ptr<HIRExpr> directStructDest_; ///< Destination address for guaranteed copy elision.
    bool directStructConsumed_ { false }; ///< True when prvalue constructed directly into directStructDest_.
    std::unordered_set<uint32_t> nonTrivialParamSlots_; ///< Parameter slots storing invisible object pointers.
    std::unordered_map<std::string, std::string> staticLocalSymbols_; ///< Local static variable symbol map.
    std::unordered_map<std::string, uint32_t> staticLocalDisambig_; ///< Static local name disambiguator counts.
    bool extendRangeForTemps_ { false }; ///< True while lowering a range-for initializer under P2718R2.
};

/**
 * @brief Build a pointer expression at framePtr + byteOffset.
 * @param frameLocalIdx Local slot holding coroutine frame base pointer.
 * @param byteOffset Constant offset from frame base.
 * @return Owned address HIRExpr.
 * @satisfies REQ-ABI-ITANIUM-03
 */
std::unique_ptr<HIRExpr> makeFramePtrAt(uint32_t frameLocalIdx, uint64_t byteOffset);

/**
 * @brief Build a statement storing a 64-bit integer value into [framePtr + byteOffset].
 * @param frameLocalIdx Local slot holding coroutine frame base pointer.
 * @param byteOffset Destination byte offset in frame.
 * @param valueExpr Owned value expression.
 * @param sizeBytes Store width in bytes.
 * @return Owned HIRStmt.
 * @satisfies REQ-ABI-ITANIUM-03
 */
std::unique_ptr<HIRStmt> makeFrameStore(
    uint32_t frameLocalIdx,
    uint64_t byteOffset,
    std::unique_ptr<HIRExpr> valueExpr,
    uint8_t sizeBytes = 8);

/**
 * @brief Build a 64-bit integer constant HIR expression.
 * @param val Integer constant value.
 * @return Owned HIRIntConst.
 * @satisfies REQ-ABI-ITANIUM-03
 */
std::unique_ptr<HIRExpr> makeI64Const(int64_t val);

/**
 * @brief Recursively collect local variable names and byte sizes inside a coroutine body.
 * @param stmt Root AST statement.
 * @param state LoweringState for size computation.
 * @param outLocals Ordered map from local name to slot size in bytes.
 * @satisfies REQ-ABI-ITANIUM-03
 */
void collectCoroLocals(
    const Stmt* stmt,
    const LoweringState& state,
    std::vector<std::pair<std::string, uint64_t>>& outLocals);

/**
 * @brief Find a named member method on a StructDecl.
 * @param sd Struct declaration pointer.
 * @param methodName Unqualified method name.
 * @return Matching FunctionDecl pointer, or nullptr.
 * @satisfies REQ-ABI-ITANIUM-03
 */
const FunctionDecl* findCoroStructMethod(const StructDecl* sd, const std::string& methodName);

/**
 * @brief Lower a coroutine FunctionDecl into resume, destroy, and heap-allocating entry HIR functions.
 * @param fn Coroutine FunctionDecl.
 * @param tu Enclosing TranslationUnit.
 * @param module Output HIRModule.
 * @param globalSymbols Global variable symbol map.
 * @param abi ABI calculator for Itanium symbol mangling.
 * @param emittedRtti Deduplicated RTTI global symbol tracker.
 * @satisfies REQ-ABI-ITANIUM-03
 */
void lowerCoroutineFunction(
    const FunctionDecl* fn,
    const TranslationUnit& tu,
    HIRModule& module,
    const std::unordered_map<std::string, std::string>& globalSymbols,
    const ABIInfo& abi,
    std::unordered_set<std::string>& emittedRtti);

/**
 * @brief Lower one AST FunctionDecl into an HIRFunction.
 * @param fn AST FunctionDecl.
 * @param tu Enclosing TranslationUnit.
 * @param module Output HIRModule.
 * @param globalSymbols Global variable symbol map.
 * @param abi ABI calculator for Itanium symbol mangling.
 * @param emittedRtti Deduplicated RTTI global symbol tracker.
 * @satisfies REQ-ABI-ITANIUM-03
 */
void lowerFunctionDecl(
    const FunctionDecl* fn,
    const TranslationUnit& tu,
    HIRModule& module,
    const std::unordered_map<std::string, std::string>& globalSymbols,
    const ABIInfo& abi,
    std::unordered_set<std::string>& emittedRtti);

} // namespace compiler::hir_detail
