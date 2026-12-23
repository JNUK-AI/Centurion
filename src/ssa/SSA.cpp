/**
 * @file SSA.cpp
 * @brief HIR-to-SSA control-flow graph construction.
 */
#include "compiler/ssa/SSA.hpp"

#include <algorithm>
#include <bit>
#include <utility>

namespace compiler {

namespace {

    /**
     * @brief Check if an SSA opcode terminates a basic block.
     * @param op Instruction opcode.
     * @return True for Return, Branch, and CondBranch.
     */
    bool isTerminator(SSAOpcode op)
    {
        return op == SSAOpcode::Return || op == SSAOpcode::Branch || op == SSAOpcode::CondBranch || op == SSAOpcode::Resume;
    }

    /**
     * @brief Compute scalar or pointer byte width for a Type.
     * @param t Input type descriptor.
     * @return Width in bytes (1, 2, 4, or 8).
     */
    uint8_t sizeOfRich(const Type& t)
    {
        // [ISO/IEC 14882:2024 §7.3.3] Decayed array, pointer, and reference SSA values are 64-bit addresses.
        if (t.isArray() || t.isPointer() || t.isReference) {
            return 8;
        }
        const uint64_t sz = t.scalarSizeBytes();
        if (sz == 0 || sz > 8) {
            return 8;
        }
        return static_cast<uint8_t>(sz);
    }

    /**
     * @brief Check if a Type requires unsigned integer semantics.
     * @param t Input type descriptor.
     * @return True for unsigned scalars, pointers, bool, and nullptr_t.
     */
    bool isUnsignedRich(const Type& t)
    {
        return t.isUnsigned() || t.isPointer() || t.isArray() || t.isReference
            || t.base == BaseTypeKind::NullPtr || t.base == BaseTypeKind::Bool;
    }

    /**
     * @brief Return byte width for a Phase 0 TypeKind fallback.
     * @param kind Scalar TypeKind.
     * @return Byte size (1, 4, or 8).
     */
    uint8_t sizeOfTypeKind(TypeKind kind)
    {
        switch (kind) {
        case TypeKind::Bool:
            return 1;
        case TypeKind::Int32:
        case TypeKind::Float32:
            return 4;
        case TypeKind::Int64:
        case TypeKind::Float64:
        case TypeKind::Void:
            return 8;
        }
        return 8;
    }

    /**
     * @brief Check if a TypeKind uses IEEE-754 floating-point representation.
     * @param kind Scalar TypeKind.
     * @return True for Float32 and Float64.
     */
    bool isFloatTypeKind(TypeKind kind)
    {
        return kind == TypeKind::Float32 || kind == TypeKind::Float64;
    }

    /**
     * @brief Check if a BinaryOp compares two scalar or pointer values.
     * @param op Binary operator kind.
     * @return True for relational and equality comparisons.
     */
    bool isComparisonOp(BinaryOp op)
    {
        return op == BinaryOp::Eq || op == BinaryOp::Ne || op == BinaryOp::Lt || op == BinaryOp::Le
            || op == BinaryOp::Gt || op == BinaryOp::Ge || op == BinaryOp::Spaceship;
    }

    /**
     * @brief Break and continue basic block targets for an enclosing loop.
     */
    struct LoopTargets {
        uint32_t continueBlock { 0 }; ///< Target block for continue statements.
        uint32_t breakBlock { 0 }; ///< Target block for break statements.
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
        explicit FunctionSSABuilder(const HIRFunction& hirFn)
            : hirFn_(hirFn)
        {
            ssaFn_.symbolName = hirFn.symbolName;
            ssaFn_.returnType = hirFn.returnType;
            ssaFn_.paramTypes = hirFn.paramTypes;
            ssaFn_.hasBody = hirFn.hasBody;
            ssaFn_.isVariadic = hirFn.isVariadic;
            ssaFn_.hasSretParam = hirFn.hasSretParam;
            ssaFn_.returnABI = hirFn.returnABI;
            ssaFn_.paramABIs = hirFn.paramABIs;
            ssaFn_.comdatGroup = hirFn.comdatGroup;
            ssaFn_.isWeak = hirFn.isWeak;
            ssaFn_.isLocal = hirFn.isLocal;
        }

        /**
         * @brief Build all basic blocks and SSA instructions for the function.
         * @return Completed SSAFunction.
         */
        SSAFunction build()
        {
            if (!hirFn_.hasBody) {
                return std::move(ssaFn_);
            }

            const uint32_t entryId = createBlock("entry");
            currentBlock_ = entryId;

            // Allocate stack slots in the entry block so every use is dominated by its Alloca.
            slotValues_.reserve(hirFn_.localTypes.size());
            slotSizes_.reserve(hirFn_.localTypes.size());
            slotUnsigned_.reserve(hirFn_.localTypes.size());
            for (size_t idx = 0; idx < hirFn_.localTypes.size(); ++idx) {
                const uint32_t allocaId = nextId();
                uint64_t slotSize = sizeOfTypeKind(hirFn_.localTypes[idx]);
                bool slotUns = (hirFn_.localTypes[idx] == TypeKind::Bool);
                if (idx < hirFn_.localSizes.size() && hirFn_.localSizes[idx] > 0) {
                    slotSize = hirFn_.localSizes[idx];
                }
                if (idx < hirFn_.localRichTypes.size()) {
                    slotUns = isUnsignedRich(hirFn_.localRichTypes[idx]);
                }
                SSAInstruction allocInst {
                    allocaId, SSAOpcode::Alloca, hirFn_.localTypes[idx], static_cast<int64_t>(idx), { }, { }, { }, "", 0, 0, true
                };
                allocInst.sizeBytes = slotSize;
                allocInst.isUnsigned = slotUns;
                allocInst.isFloat = isFloatTypeKind(hirFn_.localTypes[idx]);
                emit(std::move(allocInst));
                slotValues_.push_back(allocaId);
                slotSizes_.push_back(slotSize > 8 ? 8 : static_cast<uint8_t>(slotSize));
                slotUnsigned_.push_back(slotUns);
                slotFloat_.push_back(allocInst.isFloat && slotSize <= 8);
            }
            nextSlotIndex_ = static_cast<uint32_t>(hirFn_.localTypes.size());
            entryAllocaInsertPos_ = ssaFn_.blocks[0].instructions.size();

            // Store incoming parameters into their local slots.
            for (size_t idx = 0; idx < hirFn_.paramTypes.size(); ++idx) {
                const bool isAggParam = idx < hirFn_.paramABIs.size()
                    && hirFn_.paramABIs[idx].isAggregate
                    && !hirFn_.paramABIs[idx].isNonTrivialForCalls;
                if (isAggParam) {
                    SSAInstruction pInst {
                        0, SSAOpcode::Param, hirFn_.paramTypes[idx], static_cast<int64_t>(idx), { }, { }, { slotValues_[idx] }, "", 0, 0, false
                    };
                    pInst.sizeBytes = hirFn_.paramABIs[idx].sizeBytes;
                    emit(std::move(pInst));
                    continue;
                }
                const uint32_t paramVal = nextId();
                SSAInstruction pInst {
                    paramVal, SSAOpcode::Param, hirFn_.paramTypes[idx], static_cast<int64_t>(idx), { }, { }, { }, "", 0, 0, true
                };
                pInst.sizeBytes = slotSizes_[idx];
                pInst.isUnsigned = slotUnsigned_[idx];
                pInst.isFloat = slotFloat_[idx];
                emit(std::move(pInst));

                SSAInstruction sInst {
                    0, SSAOpcode::Store, hirFn_.paramTypes[idx], 0, { }, { }, { slotValues_[idx], paramVal }, "", 0, 0, false
                };
                sInst.sizeBytes = slotSizes_[idx];
                sInst.isUnsigned = slotUnsigned_[idx];
                sInst.isFloat = slotFloat_[idx];
                emit(std::move(sInst));
            }

            // Pre-create basic blocks for all HIRLabelStmt targets to support forward gotos.
            precollectLabelBlocks(hirFn_.body);

            lowerStmtList(hirFn_.body);

            if (!currentBlockTerminated()) {
                if (hirFn_.returnType == TypeKind::Void) {
                    emit(SSAInstruction { 0, SSAOpcode::Return, TypeKind::Void, 0, { }, { }, { }, "", 0, 0, false });
                } else if (isFloatTypeKind(hirFn_.returnType)) {
                    const uint32_t zeroId = nextId();
                    SSAInstruction zInst { zeroId, SSAOpcode::ConstFloat, hirFn_.returnType, 0, { }, { }, { }, "", 0, 0, true };
                    zInst.sizeBytes = (hirFn_.returnType == TypeKind::Float32) ? 4 : 8;
                    zInst.isFloat = true;
                    emit(std::move(zInst));
                    SSAInstruction rInst { 0, SSAOpcode::Return, hirFn_.returnType, 0, { }, { }, { zeroId }, "", 0, 0, false };
                    rInst.isFloat = true;
                    emit(std::move(rInst));
                } else {
                    const uint32_t zeroId = nextId();
                    emit(SSAInstruction { zeroId, SSAOpcode::ConstInt, hirFn_.returnType, 0, { }, { }, { }, "", 0, 0, true });
                    emit(SSAInstruction { 0, SSAOpcode::Return, hirFn_.returnType, 0, { }, { }, { zeroId }, "", 0, 0, false });
                }
            }

            // Populate CFG predecessor and successor lists from block terminators.
            for (SSABasicBlock& bb : ssaFn_.blocks) {
                bb.predecessors.clear();
                bb.successors.clear();
            }
            for (SSABasicBlock& bb : ssaFn_.blocks) {
                if (bb.instructions.empty()) {
                    continue;
                }
                const SSAInstruction& term = bb.instructions.back();
                if (term.opcode == SSAOpcode::Branch) {
                    bb.successors.push_back(term.targetBlockA);
                    ssaFn_.blocks[term.targetBlockA].predecessors.push_back(bb.id);
                } else if (term.opcode == SSAOpcode::CondBranch) {
                    bb.successors.push_back(term.targetBlockA);
                    bb.successors.push_back(term.targetBlockB);
                    ssaFn_.blocks[term.targetBlockA].predecessors.push_back(bb.id);
                    ssaFn_.blocks[term.targetBlockB].predecessors.push_back(bb.id);
                }
            }

            return std::move(ssaFn_);
        }

    private:
        /**
         * @brief Allocate a fresh SSA value identifier.
         * @return Unique non-zero SSA value id.
         */
        uint32_t nextId()
        {
            return ssaFn_.nextValueId++;
        }

        /**
         * @brief Allocate a temporary Alloca slot at entry block 0 for control-flow expressions.
         * @param kind Scalar TypeKind of the temporary.
         * @param bytes Storage width in bytes.
         * @return SSA value identifier of the temporary Alloca.
         */
        uint32_t allocateEntryTemp(TypeKind kind, uint64_t bytes)
        {
            const uint32_t allocaId = nextId();
            const uint32_t slotIdx = nextSlotIndex_++;
            SSAInstruction allocInst {
                allocaId, SSAOpcode::Alloca, kind, static_cast<int64_t>(slotIdx), { }, { }, { }, "", 0, 0, true
            };
            allocInst.sizeBytes = bytes == 0 ? 8 : bytes;
            allocInst.isUnsigned = (kind == TypeKind::Bool);
            allocInst.isFloat = isFloatTypeKind(kind);
            auto& entryInsts = ssaFn_.blocks[0].instructions;
            entryInsts.insert(entryInsts.begin() + static_cast<std::ptrdiff_t>(entryAllocaInsertPos_), std::move(allocInst));
            ++entryAllocaInsertPos_;
            return allocaId;
        }

        /**
         * @brief Create a new basic block and return its index.
         * @param label Human-readable block label.
         * @return Block index in ssaFn_.blocks.
         */
        uint32_t createBlock(std::string label)
        {
            const uint32_t id = static_cast<uint32_t>(ssaFn_.blocks.size());
            ssaFn_.blocks.push_back(SSABasicBlock { id, std::move(label), { }, { }, { }, false, { } });
            return id;
        }

        /**
         * @brief Check if the active basic block already ends with a terminator.
         * @return True when current block has a terminator instruction.
         */
        bool currentBlockTerminated() const
        {
            const auto& insts = ssaFn_.blocks[currentBlock_].instructions;
            return !insts.empty() && isTerminator(insts.back().opcode);
        }

        /**
         * @brief Append an SSAInstruction to the current basic block.
         * @param inst Instruction to append.
         */
        void emit(SSAInstruction inst)
        {
            ssaFn_.blocks[currentBlock_].instructions.push_back(std::move(inst));
        }

        /**
         * @brief Normalize an arbitrary scalar SSA value into a 1-bit boolean value.
         * @param valId Input SSA value identifier.
         * @return SSA value holding 0 or 1.
         */
        uint32_t emitToBool(uint32_t valId)
        {
            const uint32_t zeroId = nextId();
            emit(SSAInstruction { zeroId, SSAOpcode::ConstInt, TypeKind::Int64, 0, { }, { }, { }, "", 0, 0, true });
            const uint32_t boolId = nextId();
            SSAInstruction cmpInst {
                boolId, SSAOpcode::Binary, TypeKind::Bool, 0, { }, BinaryOp::Ne, { valId, zeroId }, "", 0, 0, true
            };
            cmpInst.sizeBytes = 8;
            cmpInst.isUnsigned = true;
            emit(std::move(cmpInst));
            return boolId;
        }

        /**
         * @brief Lower an HIR expression and return the SSA value id holding its result.
         * @param expr Input HIR expression.
         * @return SSA value id of the computed expression.
         */
        uint32_t lowerExpr(const HIRExpr* expr)
        {
            if (expr == nullptr) {
                return 0;
            }
            if (const auto* intConst = dynamic_cast<const HIRIntConst*>(expr)) {
                const uint32_t id = nextId();
                SSAInstruction inst { id, SSAOpcode::ConstInt, intConst->type, intConst->value, { }, { }, { }, "", 0, 0, true };
                inst.sizeBytes = sizeOfRich(intConst->richType);
                inst.isUnsigned = isUnsignedRich(intConst->richType);
                emit(std::move(inst));
                return id;
            }
            if (const auto* floatConst = dynamic_cast<const HIRFloatConst*>(expr)) {
                const uint32_t id = nextId();
                const TypeKind kind = floatConst->isFloat32 ? TypeKind::Float32 : TypeKind::Float64;
                const int64_t rawBits = floatConst->isFloat32
                    ? static_cast<int64_t>(std::bit_cast<uint32_t>(static_cast<float>(floatConst->value)))
                    : std::bit_cast<int64_t>(floatConst->value);
                SSAInstruction inst { id, SSAOpcode::ConstFloat, kind, rawBits, { }, { }, { }, "", 0, 0, true };
                inst.sizeBytes = floatConst->isFloat32 ? 4 : 8;
                inst.isFloat = true;
                emit(std::move(inst));
                return id;
            }
            if (const auto* boolConst = dynamic_cast<const HIRBoolConst*>(expr)) {
                const uint32_t id = nextId();
                SSAInstruction inst { id, SSAOpcode::ConstInt, TypeKind::Bool, boolConst->value ? 1 : 0, { }, { }, { }, "", 0, 0, true };
                inst.sizeBytes = 1;
                inst.isUnsigned = true;
                emit(std::move(inst));
                return id;
            }
            if (const auto* localRef = dynamic_cast<const HIRLocalRef*>(expr)) {
                const uint32_t id = nextId();
                SSAInstruction inst {
                    id, SSAOpcode::Load, localRef->type, 0, { }, { }, { slotValues_[localRef->localIndex] }, "", 0, 0, true
                };
                inst.sizeBytes = localRef->localIndex < slotSizes_.size()
                    ? slotSizes_[localRef->localIndex]
                    : sizeOfRich(localRef->richType);
                inst.isUnsigned = localRef->localIndex < slotUnsigned_.size()
                    ? slotUnsigned_[localRef->localIndex]
                    : isUnsignedRich(localRef->richType);
                inst.isFloat = localRef->localIndex < slotFloat_.size()
                    ? slotFloat_[localRef->localIndex]
                    : localRef->richType.isFloatingPoint();
                inst.isVolatile = localRef->richType.isVolatile;
                emit(std::move(inst));
                return id;
            }
            if (const auto* addrOfLocal = dynamic_cast<const HIRAddrOfLocalExpr*>(expr)) {
                const uint32_t id = nextId();
                SSAInstruction inst {
                    id, SSAOpcode::AddrOf, TypeKind::Int64, 0, { }, { }, { slotValues_[addrOfLocal->localIndex] }, "", 0, 0, true
                };
                inst.sizeBytes = 8;
                inst.isUnsigned = true;
                emit(std::move(inst));
                return id;
            }
            if (const auto* globalAddr = dynamic_cast<const HIRGlobalAddrExpr*>(expr)) {
                const uint32_t id = nextId();
                SSAInstruction inst {
                    id, SSAOpcode::GlobalAddr, TypeKind::Int64, 0, { }, { }, { }, globalAddr->symbolName, 0, 0, true
                };
                inst.sizeBytes = 8;
                inst.isUnsigned = true;
                inst.isThreadLocal = globalAddr->isThreadLocal;
                emit(std::move(inst));
                return id;
            }
            if (const auto* loadMem = dynamic_cast<const HIRLoadMemExpr*>(expr)) {
                const uint32_t addrId = lowerExpr(loadMem->address.get());
                const uint32_t id = nextId();
                SSAInstruction inst {
                    id, SSAOpcode::LoadMem, loadMem->type, 0, { }, { }, { addrId }, "", 0, 0, true
                };
                inst.sizeBytes = loadMem->sizeBytes;
                inst.isUnsigned = !loadMem->isSigned;
                inst.isVolatile = loadMem->isVolatile;
                inst.isFloat = loadMem->richType.isFloatingPoint();
                emit(std::move(inst));
                return id;
            }
            if (const auto* storeMem = dynamic_cast<const HIRStoreMemExpr*>(expr)) {
                const uint32_t addrId = lowerExpr(storeMem->address.get());
                const uint32_t valId = lowerExpr(storeMem->value.get());
                SSAInstruction inst {
                    0, SSAOpcode::StoreMem, storeMem->type, 0, { }, { }, { addrId, valId }, "", 0, 0, false
                };
                inst.sizeBytes = storeMem->sizeBytes;
                inst.isVolatile = storeMem->isVolatile;
                inst.isFloat = storeMem->richType.isFloatingPoint();
                emit(std::move(inst));
                return valId;
            }
            if (const auto* castExpr = dynamic_cast<const HIRCastExpr*>(expr)) {
                const uint32_t srcId = lowerExpr(castExpr->value.get());
                const uint32_t id = nextId();
                SSAInstruction inst {
                    id, SSAOpcode::Cast, castExpr->type, 0, { }, { }, { srcId }, "", 0, 0, true
                };
                inst.sizeBytes = sizeOfRich(castExpr->richType);
                inst.isUnsigned = isUnsignedRich(castExpr->richType);
                if (castExpr->value != nullptr) {
                    inst.srcSizeBytes = sizeOfRich(castExpr->value->richType);
                    inst.srcUnsigned = isUnsignedRich(castExpr->value->richType);
                    inst.srcIsFloat = castExpr->value->richType.isFloatingPoint();
                } else {
                    inst.srcSizeBytes = inst.sizeBytes;
                }
                inst.isFloat = castExpr->richType.isFloatingPoint();
                emit(std::move(inst));
                return id;
            }
            if (const auto* unary = dynamic_cast<const HIRUnaryExpr*>(expr)) {
                const uint32_t opVal = lowerExpr(unary->operand.get());
                const uint32_t id = nextId();
                SSAInstruction inst { id, SSAOpcode::Unary, unary->type, 0, unary->op, { }, { opVal }, "", 0, 0, true };
                inst.sizeBytes = sizeOfRich(unary->richType);
                inst.isUnsigned = isUnsignedRich(unary->richType);
                inst.isFloat = unary->richType.isFloatingPoint();
                emit(std::move(inst));
                return id;
            }
            if (const auto* binary = dynamic_cast<const HIRBinaryExpr*>(expr)) {
                const uint32_t lhsVal = lowerExpr(binary->lhs.get());
                const uint32_t rhsVal = lowerExpr(binary->rhs.get());
                const uint32_t id = nextId();
                SSAInstruction inst {
                    id, SSAOpcode::Binary, binary->type, 0, { }, binary->op, { lhsVal, rhsVal }, "", 0, 0, true
                };
                if (isComparisonOp(binary->op)) {
                    // Use the wider operand width and unsigned/float flags for comparisons.
                    const uint8_t lSz = binary->lhs != nullptr ? sizeOfRich(binary->lhs->richType) : 8u;
                    const uint8_t rSz = binary->rhs != nullptr ? sizeOfRich(binary->rhs->richType) : 8u;
                    inst.sizeBytes = std::max(lSz, rSz);
                    inst.isUnsigned = (binary->lhs != nullptr && isUnsignedRich(binary->lhs->richType))
                        || (binary->rhs != nullptr && isUnsignedRich(binary->rhs->richType));
                    inst.srcIsFloat = (binary->lhs != nullptr && binary->lhs->richType.isFloatingPoint())
                        || (binary->rhs != nullptr && binary->rhs->richType.isFloatingPoint());
                } else {
                    inst.sizeBytes = sizeOfRich(binary->richType);
                    inst.isUnsigned = isUnsignedRich(binary->richType);
                    inst.isFloat = binary->richType.isFloatingPoint();
                }
                emit(std::move(inst));
                return id;
            }
            if (const auto* logical = dynamic_cast<const HIRLogicalExpr*>(expr)) {
                // [ISO/IEC 14882:2024 §7.6.14/§7.6.15] Short-circuit logical && and || evaluation.
                const uint32_t tempSlot = allocateEntryTemp(TypeKind::Bool, 1);
                const uint32_t lhsVal = lowerExpr(logical->lhs.get());
                const uint32_t rhsBlock = createBlock(logical->isOr ? "lor.rhs" : "land.rhs");
                const uint32_t shortBlock = createBlock(logical->isOr ? "lor.true" : "land.false");
                const uint32_t mergeBlock = createBlock(logical->isOr ? "lor.merge" : "land.merge");

                if (logical->isOr) {
                    emit(SSAInstruction { 0, SSAOpcode::CondBranch, TypeKind::Bool, 0, { }, { }, { lhsVal }, "", shortBlock, rhsBlock, false });
                } else {
                    emit(SSAInstruction { 0, SSAOpcode::CondBranch, TypeKind::Bool, 0, { }, { }, { lhsVal }, "", rhsBlock, shortBlock, false });
                }

                currentBlock_ = shortBlock;
                const uint32_t shortConst = nextId();
                emit(SSAInstruction { shortConst, SSAOpcode::ConstInt, TypeKind::Bool, logical->isOr ? 1 : 0, { }, { }, { }, "", 0, 0, true });
                SSAInstruction shortStore { 0, SSAOpcode::Store, TypeKind::Bool, 0, { }, { }, { tempSlot, shortConst }, "", 0, 0, false };
                shortStore.sizeBytes = 1;
                shortStore.isUnsigned = true;
                emit(std::move(shortStore));
                emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", mergeBlock, 0, false });

                currentBlock_ = rhsBlock;
                const uint32_t rhsVal = lowerExpr(logical->rhs.get());
                const uint32_t rhsBool = emitToBool(rhsVal);
                SSAInstruction rhsStore { 0, SSAOpcode::Store, TypeKind::Bool, 0, { }, { }, { tempSlot, rhsBool }, "", 0, 0, false };
                rhsStore.sizeBytes = 1;
                rhsStore.isUnsigned = true;
                emit(std::move(rhsStore));
                emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", mergeBlock, 0, false });

                currentBlock_ = mergeBlock;
                const uint32_t resId = nextId();
                SSAInstruction resLoad { resId, SSAOpcode::Load, TypeKind::Bool, 0, { }, { }, { tempSlot }, "", 0, 0, true };
                resLoad.sizeBytes = 1;
                resLoad.isUnsigned = true;
                emit(std::move(resLoad));
                return resId;
            }
            if (const auto* tern = dynamic_cast<const HIRTernaryExpr*>(expr)) {
                const bool isStructVal = tern->richType.base == BaseTypeKind::Struct
                    && !tern->richType.isPointer() && !tern->richType.isReference;
                const TypeKind slotKind = isStructVal ? TypeKind::Int64 : tern->type;
                const uint64_t width = isStructVal ? 8u : sizeOfRich(tern->richType);
                const bool hasVal = tern->type != TypeKind::Void;
                const uint32_t tempSlot = hasVal ? allocateEntryTemp(slotKind, width) : 0;
                const uint32_t condVal = lowerExpr(tern->condition.get());
                const uint32_t thenBlock = createBlock("tern.then");
                const uint32_t elseBlock = createBlock("tern.else");
                const uint32_t mergeBlock = createBlock("tern.merge");

                emit(SSAInstruction { 0, SSAOpcode::CondBranch, TypeKind::Bool, 0, { }, { }, { condVal }, "", thenBlock, elseBlock, false });

                currentBlock_ = thenBlock;
                const uint32_t thenVal = lowerExpr(tern->thenExpr.get());
                if (hasVal && thenVal != 0u) {
                    SSAInstruction st { 0, SSAOpcode::Store, slotKind, 0, { }, { }, { tempSlot, thenVal }, "", 0, 0, false };
                    st.sizeBytes = width;
                    st.isUnsigned = isUnsignedRich(tern->richType);
                    st.isFloat = tern->richType.isFloatingPoint();
                    emit(std::move(st));
                }
                emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", mergeBlock, 0, false });

                currentBlock_ = elseBlock;
                const uint32_t elseVal = lowerExpr(tern->elseExpr.get());
                if (hasVal && elseVal != 0u) {
                    SSAInstruction st { 0, SSAOpcode::Store, slotKind, 0, { }, { }, { tempSlot, elseVal }, "", 0, 0, false };
                    st.sizeBytes = width;
                    st.isUnsigned = isUnsignedRich(tern->richType);
                    st.isFloat = tern->richType.isFloatingPoint();
                    emit(std::move(st));
                }
                emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", mergeBlock, 0, false });

                currentBlock_ = mergeBlock;
                if (!hasVal) {
                    return 0;
                }
                const uint32_t resId = nextId();
                SSAInstruction ld { resId, SSAOpcode::Load, slotKind, 0, { }, { }, { tempSlot }, "", 0, 0, true };
                ld.sizeBytes = width;
                ld.isUnsigned = isUnsignedRich(tern->richType);
                ld.isFloat = tern->richType.isFloatingPoint();
                emit(std::move(ld));
                return resId;
            }
            if (const auto* assign = dynamic_cast<const HIRAssignExpr*>(expr)) {
                const uint32_t rhsVal = lowerExpr(assign->value.get());
                SSAInstruction st {
                    0, SSAOpcode::Store, assign->type, 0, { }, { }, { slotValues_[assign->localIndex], rhsVal }, "", 0, 0, false
                };
                st.sizeBytes = assign->localIndex < slotSizes_.size()
                    ? slotSizes_[assign->localIndex]
                    : sizeOfRich(assign->richType);
                st.isUnsigned = assign->localIndex < slotUnsigned_.size()
                    ? slotUnsigned_[assign->localIndex]
                    : isUnsignedRich(assign->richType);
                st.isFloat = assign->localIndex < slotFloat_.size()
                    ? slotFloat_[assign->localIndex]
                    : assign->richType.isFloatingPoint();
                st.isVolatile = assign->richType.isVolatile;
                emit(std::move(st));
                return rhsVal;
            }
            if (const auto* call = dynamic_cast<const HIRCallExpr*>(expr)) {
                std::vector<uint32_t> argIds;
                std::vector<TypeKind> argTypes;
                argIds.reserve(call->args.size() + (call->aggRetDest != nullptr ? 1u : 0u));
                argTypes.reserve(call->args.size());
                for (const auto& arg : call->args) {
                    argIds.push_back(lowerExpr(arg.get()));
                    argTypes.push_back(arg->richType.toTypeKind());
                }
                const bool hasAggDest = (call->aggRetDest != nullptr);
                if (hasAggDest) {
                    argIds.push_back(lowerExpr(call->aggRetDest.get()));
                }
                const bool returnsValue = (call->type != TypeKind::Void) && !hasAggDest;
                const uint32_t id = returnsValue ? nextId() : 0;
                SSAInstruction inst {
                    id, SSAOpcode::Call, call->type, 0, { }, { }, std::move(argIds), call->calleeSymbol, 0, 0, returnsValue
                };
                inst.sizeBytes = sizeOfRich(call->richType);
                inst.isUnsigned = isUnsignedRich(call->richType);
                inst.isFloat = call->richType.isFloatingPoint();
                inst.callArgTypes = std::move(argTypes);
                inst.callArgABIs = call->callArgABIs;
                inst.callReturnABI = call->callReturnABI;
                inst.callHasSret = call->callHasSret;
                inst.callIsVariadic = call->callIsVariadic;
                inst.hasAggRetDest = hasAggDest;
                if (!unwindStack_.empty()) {
                    inst.unwindBlock = unwindStack_.back().lpadBlock;
                }
                emit(std::move(inst));
                return id;
            }
            if (const auto* icall = dynamic_cast<const HIRCallIndirectExpr*>(expr)) {
                std::vector<uint32_t> opIds;
                std::vector<TypeKind> argTypes;
                opIds.reserve(1u + icall->args.size() + (icall->aggRetDest != nullptr ? 1u : 0u));
                argTypes.reserve(icall->args.size());
                opIds.push_back(lowerExpr(icall->calleeAddr.get()));
                for (const auto& arg : icall->args) {
                    opIds.push_back(lowerExpr(arg.get()));
                    argTypes.push_back(arg->richType.toTypeKind());
                }
                const bool hasAggDest = (icall->aggRetDest != nullptr);
                if (hasAggDest) {
                    opIds.push_back(lowerExpr(icall->aggRetDest.get()));
                }
                const bool returnsValue = (icall->type != TypeKind::Void) && !hasAggDest;
                const uint32_t id = returnsValue ? nextId() : 0;
                SSAInstruction inst {
                    id, SSAOpcode::CallIndirect, icall->type, 0, { }, { }, std::move(opIds), "", 0, 0, returnsValue
                };
                inst.sizeBytes = sizeOfRich(icall->richType);
                inst.isUnsigned = isUnsignedRich(icall->richType);
                inst.isFloat = icall->richType.isFloatingPoint();
                inst.callArgTypes = std::move(argTypes);
                inst.callArgABIs = icall->callArgABIs;
                inst.callReturnABI = icall->callReturnABI;
                inst.callHasSret = icall->callHasSret;
                inst.callIsVariadic = icall->callIsVariadic;
                inst.hasAggRetDest = hasAggDest;
                if (!unwindStack_.empty()) {
                    inst.unwindBlock = unwindStack_.back().lpadBlock;
                }
                emit(std::move(inst));
                return id;
            }
            if (const auto* at = dynamic_cast<const HIRAtomicExpr*>(expr)) {
                if (at->op == HIRAtomicOp::Fence) {
                    SSAInstruction inst {
                        0, SSAOpcode::AtomicFence, TypeKind::Void, 0, { }, { }, { }, "", 0, 0, false
                    };
                    inst.atomicMemOrder = at->memoryOrder;
                    emit(std::move(inst));
                    return 0;
                }
                const uint32_t ptrId = lowerExpr(at->ptr.get());
                if (at->op == HIRAtomicOp::Load) {
                    const uint32_t id = nextId();
                    SSAInstruction inst {
                        id, SSAOpcode::AtomicLoad, at->type, 0, { }, { }, { ptrId }, "", 0, 0, true
                    };
                    inst.sizeBytes = at->sizeBytes;
                    inst.atomicMemOrder = at->memoryOrder;
                    emit(std::move(inst));
                    return id;
                }
                const uint32_t valId = lowerExpr(at->value.get());
                if (at->op == HIRAtomicOp::Store) {
                    SSAInstruction inst {
                        0, SSAOpcode::AtomicStore, TypeKind::Void, 0, { }, { }, { ptrId, valId }, "", 0, 0, false
                    };
                    inst.sizeBytes = at->sizeBytes;
                    inst.atomicMemOrder = at->memoryOrder;
                    emit(std::move(inst));
                    return 0;
                }
                if (at->op == HIRAtomicOp::Exchange) {
                    const uint32_t id = nextId();
                    SSAInstruction inst {
                        id, SSAOpcode::AtomicExchange, at->type, 0, { }, { }, { ptrId, valId }, "", 0, 0, true
                    };
                    inst.sizeBytes = at->sizeBytes;
                    inst.atomicMemOrder = at->memoryOrder;
                    emit(std::move(inst));
                    return id;
                }
                if (at->op == HIRAtomicOp::FetchAdd || at->op == HIRAtomicOp::FetchSub) {
                    uint32_t effValId = valId;
                    if (at->op == HIRAtomicOp::FetchSub) {
                        const uint32_t negId = nextId();
                        SSAInstruction neg {
                            negId, SSAOpcode::Unary, at->type, 0, UnaryOp::Negate, { }, { valId }, "", 0, 0, true
                        };
                        neg.sizeBytes = at->sizeBytes;
                        emit(std::move(neg));
                        effValId = negId;
                    }
                    const uint32_t id = nextId();
                    SSAInstruction inst {
                        id, SSAOpcode::AtomicFetchAdd, at->type, 0, { }, { }, { ptrId, effValId }, "", 0, 0, true
                    };
                    inst.sizeBytes = at->sizeBytes;
                    inst.atomicMemOrder = at->memoryOrder;
                    emit(std::move(inst));
                    return id;
                }
                // HIRAtomicOp::CompareExchange
                const uint32_t expPtrId = lowerExpr(at->expectedPtr.get());
                const uint32_t id = nextId();
                SSAInstruction inst {
                    id, SSAOpcode::AtomicCompareExchange, TypeKind::Bool, 0, { }, { }, { ptrId, expPtrId, valId }, "", 0, 0, true
                };
                inst.sizeBytes = at->sizeBytes;
                inst.atomicMemOrder = at->memoryOrder;
                emit(std::move(inst));
                return id;
            }
            if (const auto* vas = dynamic_cast<const HIRVaStartExpr*>(expr)) {
                const uint32_t addrId = lowerExpr(vas->vaListAddr.get());
                SSAInstruction inst {
                    0, SSAOpcode::VaStart, TypeKind::Void, 0, { }, { }, { addrId }, "", 0, 0, false
                };
                emit(std::move(inst));
                return 0;
            }
            if (const auto* dc = dynamic_cast<const HIRDynCastExpr*>(expr)) {
                const uint32_t srcId = lowerExpr(dc->srcPtr.get());
                const uint32_t id = nextId();
                SSAInstruction inst {
                    id, SSAOpcode::DynCast, TypeKind::Int64, 0, { }, { }, { srcId }, dc->targetRttiSym, 0, 0, true
                };
                inst.sizeBytes = 8;
                inst.isUnsigned = true;
                emit(std::move(inst));
                return id;
            }
            if (const auto* th = dynamic_cast<const HIRThrowExpr*>(expr)) {
                if (th->value != nullptr) {
                    (void)lowerExpr(th->value.get());
                }
                emit(SSAInstruction { 0, SSAOpcode::Call, TypeKind::Void, 0, { }, { }, { }, "__cxa_rethrow", 0, 0, false });
                return 0;
            }
            if (const auto* seq = dynamic_cast<const HIRSeqExpr*>(expr)) {
                lowerStmtList(seq->stmts);
                return seq->result != nullptr ? lowerExpr(seq->result.get()) : 0u;
            }
            return 0;
        }

        /**
         * @brief Lower a sequence of HIR statements while the current block is open.
         * @param stmts Statement list to lower.
         */
        void lowerStmtList(const std::vector<std::unique_ptr<HIRStmt>>& stmts)
        {
            for (const auto& stmt : stmts) {
                if (currentBlockTerminated() && !containsLabelStmt(stmt.get())) {
                    continue;
                }
                lowerStmt(stmt.get());
            }
        }

        /**
         * @brief Lower one HIR statement into SSA instructions and basic blocks.
         * @param stmt HIR statement pointer.
         */
        void lowerStmt(const HIRStmt* stmt)
        {
            if (const auto* varDecl = dynamic_cast<const HIRVarDeclStmt*>(stmt)) {
                if (varDecl->initializer != nullptr) {
                    const uint32_t initVal = lowerExpr(varDecl->initializer.get());
                    SSAInstruction st {
                        0, SSAOpcode::Store, varDecl->type, 0, { }, { }, { slotValues_[varDecl->localIndex], initVal }, "", 0, 0, false
                    };
                    st.sizeBytes = varDecl->localIndex < slotSizes_.size()
                        ? slotSizes_[varDecl->localIndex]
                        : sizeOfRich(varDecl->richType);
                    st.isUnsigned = varDecl->localIndex < slotUnsigned_.size()
                        ? slotUnsigned_[varDecl->localIndex]
                        : isUnsignedRich(varDecl->richType);
                    st.isFloat = varDecl->localIndex < slotFloat_.size()
                        ? slotFloat_[varDecl->localIndex]
                        : varDecl->richType.isFloatingPoint();
                    st.isVolatile = varDecl->richType.isVolatile;
                    emit(std::move(st));
                }
                return;
            }
            if (const auto* ret = dynamic_cast<const HIRReturnStmt*>(stmt)) {
                if (ret->value != nullptr) {
                    const uint32_t val = lowerExpr(ret->value.get());
                    SSAInstruction retInst { 0, SSAOpcode::Return, hirFn_.returnType, 0, { }, { }, { val }, "", 0, 0, false };
                    retInst.isFloat = isFloatTypeKind(hirFn_.returnType);
                    emit(std::move(retInst));
                } else {
                    emit(SSAInstruction { 0, SSAOpcode::Return, TypeKind::Void, 0, { }, { }, { }, "", 0, 0, false });
                }
                return;
            }
            if (const auto* tryStmt = dynamic_cast<const HIRTryStmt*>(stmt)) {
                ensureEhSlots();
                ssaFn_.hasExceptionHandling = true;

                std::vector<SSALandingPadAction> myActions;
                if (tryStmt->isNoexceptTerminate) {
                    myActions.push_back(SSALandingPadAction { false, true, "", getOrAddEhType("") });
                } else if (tryStmt->isCleanupOnly) {
                    myActions.push_back(SSALandingPadAction { true, false, "", 0u });
                } else {
                    for (const HIRCatchHandler& h : tryStmt->handlers) {
                        const std::string sym = h.isCatchAll ? "" : h.rttiSym;
                        myActions.push_back(SSALandingPadAction { false, h.isCatchAll, sym, getOrAddEhType(sym) });
                    }
                }

                std::vector<SSALandingPadAction> combinedActions = myActions;
                const uint32_t outerDispatch = (!unwindStack_.empty() && !tryStmt->isNoexceptTerminate)
                    ? unwindStack_.back().dispatchBlock
                    : 0xFFFFFFFFu;
                if (!unwindStack_.empty() && !tryStmt->isNoexceptTerminate) {
                    for (const SSALandingPadAction& act : unwindStack_.back().actions) {
                        combinedActions.push_back(act);
                    }
                }

                const uint32_t lpadBlock = createBlock("eh.lpad");
                const uint32_t dispatchBlock = createBlock("eh.dispatch");
                ssaFn_.blocks[lpadBlock].isLandingPad = true;
                ssaFn_.blocks[lpadBlock].lpActions = combinedActions;

                unwindStack_.push_back(UnwindFrame { lpadBlock, dispatchBlock, combinedActions });
                lowerStmtList(tryStmt->tryBody);
                unwindStack_.pop_back();
                const bool tryFallsThrough = !currentBlockTerminated();
                const uint32_t tryEndBlock = currentBlock_;

                // Populate landing-pad entry block (RAX -> ehExSlot_, RDX -> ehSelSlot_).
                currentBlock_ = lpadBlock;
                const uint32_t lpExId = nextId();
                emit(SSAInstruction { lpExId, SSAOpcode::LandingPad, TypeKind::Int64, 0, { }, { }, { }, "", 0, 0, true });
                const uint32_t lpSelId = nextId();
                emit(SSAInstruction { lpSelId, SSAOpcode::EhSelector, TypeKind::Int32, 0, { }, { }, { }, "", 0, 0, true });
                SSAInstruction stEx { 0, SSAOpcode::Store, TypeKind::Int64, 0, { }, { }, { ehExSlot_, lpExId }, "", 0, 0, false };
                stEx.sizeBytes = 8u;
                emit(std::move(stEx));
                SSAInstruction stSel { 0, SSAOpcode::Store, TypeKind::Int32, 0, { }, { }, { ehSelSlot_, lpSelId }, "", 0, 0, false };
                stSel.sizeBytes = 4u;
                emit(std::move(stSel));
                emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", dispatchBlock, 0, false });

                auto emitLoadEhEx = [&]() -> uint32_t {
                    const uint32_t id = nextId();
                    SSAInstruction ld { id, SSAOpcode::Load, TypeKind::Int64, 0, { }, { }, { ehExSlot_ }, "", 0, 0, true };
                    ld.sizeBytes = 8u;
                    emit(std::move(ld));
                    return id;
                };
                auto emitLoadEhSel = [&]() -> uint32_t {
                    const uint32_t id = nextId();
                    SSAInstruction ld { id, SSAOpcode::Load, TypeKind::Int32, 0, { }, { }, { ehSelSlot_ }, "", 0, 0, true };
                    ld.sizeBytes = 4u;
                    emit(std::move(ld));
                    return id;
                };
                auto emitResumeOrChain = [&]() {
                    if (outerDispatch != 0xFFFFFFFFu) {
                        emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", outerDispatch, 0, false });
                    } else {
                        const uint32_t ex = emitLoadEhEx();
                        emit(SSAInstruction { 0, SSAOpcode::Resume, TypeKind::Void, 0, { }, { }, { ex }, "", 0, 0, false });
                    }
                };

                // Populate dispatch block.
                currentBlock_ = dispatchBlock;
                if (tryStmt->isNoexceptTerminate) {
                    const uint32_t ex = emitLoadEhEx();
                    SSAInstruction beginCall { nextId(), SSAOpcode::Call, TypeKind::Int64, 0, { }, { }, { ex }, "__cxa_begin_catch", 0, 0, true };
                    beginCall.sizeBytes = 8u;
                    emit(std::move(beginCall));
                    emit(SSAInstruction { 0, SSAOpcode::Call, TypeKind::Void, 0, { }, { }, { }, "__centurion_terminate", 0, 0, false });
                    emit(SSAInstruction { 0, SSAOpcode::Resume, TypeKind::Void, 0, { }, { }, { ex }, "", 0, 0, false });
                    if (tryFallsThrough) {
                        currentBlock_ = tryEndBlock;
                    }
                    return;
                }

                if (tryStmt->isCleanupOnly) {
                    lowerStmtList(tryStmt->cleanupBody);
                    if (!currentBlockTerminated()) {
                        emitResumeOrChain();
                    }
                    if (tryFallsThrough) {
                        currentBlock_ = tryEndBlock;
                    }
                    return;
                }

                std::vector<std::pair<uint32_t, bool>> handlerEnds;
                uint32_t checkBlock = dispatchBlock;
                for (size_t hi = 0; hi < tryStmt->handlers.size(); ++hi) {
                    const HIRCatchHandler& h = tryStmt->handlers[hi];
                    const uint32_t tIdx = myActions[hi].ttypeIndex;
                    const uint32_t handlerBlock = createBlock("eh.catch");
                    const uint32_t nextCheck = createBlock("eh.next");

                    currentBlock_ = checkBlock;
                    const uint32_t selVal = emitLoadEhSel();
                    const uint32_t idxConst = nextId();
                    emit(SSAInstruction { idxConst, SSAOpcode::ConstInt, TypeKind::Int32, static_cast<int64_t>(tIdx), { }, { }, { }, "", 0, 0, true });
                    const uint32_t cmpId = nextId();
                    emit(SSAInstruction { cmpId, SSAOpcode::Binary, TypeKind::Bool, 0, UnaryOp::Negate, BinaryOp::Eq, { selVal, idxConst }, "", 0, 0, true });
                    emit(SSAInstruction { 0, SSAOpcode::CondBranch, TypeKind::Void, 0, { }, { }, { cmpId }, "", handlerBlock, nextCheck, false });

                    currentBlock_ = handlerBlock;
                    const uint32_t ex = emitLoadEhEx();
                    const uint32_t objPtr = nextId();
                    SSAInstruction beginCall { objPtr, SSAOpcode::Call, TypeKind::Int64, 0, { }, { }, { ex }, "__cxa_begin_catch", 0, 0, true };
                    beginCall.sizeBytes = 8u;
                    beginCall.callArgTypes = { TypeKind::Int64 };
                    emit(std::move(beginCall));

                    if (h.hasLocal && h.localIndex < slotValues_.size()) {
                        if (h.catchByRef) {
                            SSAInstruction st { 0, SSAOpcode::Store, TypeKind::Int64, 0, { }, { }, { slotValues_[h.localIndex], objPtr }, "", 0, 0, false };
                            st.sizeBytes = 8u;
                            emit(std::move(st));
                        } else if (h.catchIsStruct && h.catchSizeBytes > 0u) {
                            const uint32_t dstAddr = nextId();
                            SSAInstruction ao { dstAddr, SSAOpcode::AddrOf, TypeKind::Int64, 0, { }, { }, { slotValues_[h.localIndex] }, "", 0, 0, true };
                            ao.sizeBytes = 8u;
                            emit(std::move(ao));
                            uint64_t off = 0u;
                            while (off < h.catchSizeBytes) {
                                const uint64_t rem = h.catchSizeBytes - off;
                                const uint8_t chunk = (rem >= 8u) ? 8u : (rem >= 4u ? 4u : (rem >= 2u ? 2u : 1u));
                                uint32_t sAddr = objPtr;
                                uint32_t dAddr = dstAddr;
                                if (off > 0u) {
                                    const uint32_t offC = nextId();
                                    emit(SSAInstruction { offC, SSAOpcode::ConstInt, TypeKind::Int64, static_cast<int64_t>(off), { }, { }, { }, "", 0, 0, true });
                                    sAddr = nextId();
                                    emit(SSAInstruction { sAddr, SSAOpcode::Binary, TypeKind::Int64, 0, UnaryOp::Negate, BinaryOp::Add, { objPtr, offC }, "", 0, 0, true });
                                    dAddr = nextId();
                                    emit(SSAInstruction { dAddr, SSAOpcode::Binary, TypeKind::Int64, 0, UnaryOp::Negate, BinaryOp::Add, { dstAddr, offC }, "", 0, 0, true });
                                }
                                const uint32_t ldChunk = nextId();
                                SSAInstruction ldM { ldChunk, SSAOpcode::LoadMem, TypeKind::Int64, 0, { }, { }, { sAddr }, "", 0, 0, true };
                                ldM.sizeBytes = chunk;
                                emit(std::move(ldM));
                                SSAInstruction stM { 0, SSAOpcode::StoreMem, TypeKind::Int64, 0, { }, { }, { dAddr, ldChunk }, "", 0, 0, false };
                                stM.sizeBytes = chunk;
                                emit(std::move(stM));
                                off += chunk;
                            }
                        } else {
                            const uint32_t ldVal = nextId();
                            SSAInstruction ldM { ldVal, SSAOpcode::LoadMem, hirFn_.localTypes[h.localIndex], 0, { }, { }, { objPtr }, "", 0, 0, true };
                            ldM.sizeBytes = slotSizes_[h.localIndex];
                            ldM.isUnsigned = slotUnsigned_[h.localIndex];
                            ldM.isFloat = slotFloat_[h.localIndex];
                            emit(std::move(ldM));
                            SSAInstruction st { 0, SSAOpcode::Store, hirFn_.localTypes[h.localIndex], 0, { }, { }, { slotValues_[h.localIndex], ldVal }, "", 0, 0, false };
                            st.sizeBytes = slotSizes_[h.localIndex];
                            st.isUnsigned = slotUnsigned_[h.localIndex];
                            st.isFloat = slotFloat_[h.localIndex];
                            emit(std::move(st));
                        }
                    }

                    lowerStmtList(h.body);
                    handlerEnds.emplace_back(currentBlock_, !currentBlockTerminated());
                    checkBlock = nextCheck;
                }

                currentBlock_ = checkBlock;
                emitResumeOrChain();

                bool anyHandlerFallsThrough = false;
                for (const auto& he : handlerEnds) {
                    anyHandlerFallsThrough = anyHandlerFallsThrough || he.second;
                }
                if (tryFallsThrough || anyHandlerFallsThrough) {
                    const uint32_t afterBlock = createBlock("eh.after");
                    if (tryFallsThrough) {
                        ssaFn_.blocks[tryEndBlock].instructions.push_back(SSAInstruction {
                            0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", afterBlock, 0, false });
                    }
                    for (const auto& he : handlerEnds) {
                        if (he.second) {
                            ssaFn_.blocks[he.first].instructions.push_back(SSAInstruction {
                                0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", afterBlock, 0, false });
                        }
                    }
                    currentBlock_ = afterBlock;
                }
                return;
            }
            if (const auto* exprStmt = dynamic_cast<const HIRExprStmt*>(stmt)) {
                lowerExpr(exprStmt->expr.get());
                return;
            }
            if (const auto* block = dynamic_cast<const HIRBlockStmt*>(stmt)) {
                lowerStmtList(block->stmts);
                return;
            }
            if (const auto* asmStmt = dynamic_cast<const HIRAsmStmt*>(stmt)) {
                std::vector<uint32_t> operands;
                operands.reserve(asmStmt->outputAddrs.size() + asmStmt->inputs.size());
                for (const auto& outAddr : asmStmt->outputAddrs) {
                    operands.push_back(lowerExpr(outAddr.get()));
                }
                for (const auto& inExpr : asmStmt->inputs) {
                    operands.push_back(lowerExpr(inExpr.get()));
                }
                SSAInstruction inst;
                inst.opcode = SSAOpcode::InlineAsm;
                inst.type = TypeKind::Void;
                inst.immValue = static_cast<int64_t>(asmStmt->outputAddrs.size());
                inst.operands = std::move(operands);
                inst.hasResult = false;
                inst.isVolatile = asmStmt->isVolatile;
                inst.asmData = SSAAsmPayload {
                    asmStmt->isVolatile,
                    asmStmt->asmTemplate,
                    asmStmt->outputConstraints,
                    asmStmt->inputConstraints,
                    asmStmt->clobbers
                };
                emit(std::move(inst));
                return;
            }
            if (const auto* brk = dynamic_cast<const HIRBreakStmt*>(stmt)) {
                (void)brk;
                if (!loopStack_.empty() && !currentBlockTerminated()) {
                    emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", loopStack_.back().breakBlock, 0, false });
                }
                return;
            }
            if (const auto* cont = dynamic_cast<const HIRContinueStmt*>(stmt)) {
                (void)cont;
                if (!loopStack_.empty() && !currentBlockTerminated()) {
                    emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", loopStack_.back().continueBlock, 0, false });
                }
                return;
            }
            if (const auto* dw = dynamic_cast<const HIRDoWhileStmt*>(stmt)) {
                const uint32_t bodyBlock = createBlock("do.body");
                const uint32_t condBlock = createBlock("do.cond");
                const uint32_t exitBlock = createBlock("do.exit");

                emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", bodyBlock, 0, false });

                loopStack_.push_back(LoopTargets { condBlock, exitBlock });
                currentBlock_ = bodyBlock;
                lowerStmtList(dw->body);
                if (!currentBlockTerminated()) {
                    emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", condBlock, 0, false });
                }
                loopStack_.pop_back();

                currentBlock_ = condBlock;
                const uint32_t condVal = lowerExpr(dw->condition.get());
                emit(SSAInstruction { 0, SSAOpcode::CondBranch, TypeKind::Bool, 0, { }, { }, { condVal }, "", bodyBlock, exitBlock, false });

                currentBlock_ = exitBlock;
                return;
            }
            if (const auto* sw = dynamic_cast<const HIRSwitchStmt*>(stmt)) {
                const uint32_t condVal = lowerExpr(sw->condition.get());
                const uint32_t exitBlock = createBlock("sw.exit");
                uint32_t defaultBlock = exitBlock;

                std::vector<uint32_t> armBlocks;
                armBlocks.reserve(sw->cases.size());
                for (size_t i = 0; i < sw->cases.size(); ++i) {
                    const uint32_t blk = createBlock(sw->cases[i].isDefault ? "sw.default" : "sw.case");
                    armBlocks.push_back(blk);
                    if (sw->cases[i].isDefault) {
                        defaultBlock = blk;
                    }
                }

                for (size_t i = 0; i < sw->cases.size(); ++i) {
                    if (sw->cases[i].isDefault) {
                        continue;
                    }
                    const uint32_t nextCheck = createBlock("sw.next");
                    const uint32_t caseConst = nextId();
                    SSAInstruction cInst { caseConst, SSAOpcode::ConstInt, TypeKind::Int64, sw->cases[i].value, { }, { }, { }, "", 0, 0, true };
                    cInst.sizeBytes = 8;
                    emit(std::move(cInst));
                    const uint32_t eqId = nextId();
                    SSAInstruction cmpInst { eqId, SSAOpcode::Binary, TypeKind::Bool, 0, { }, BinaryOp::Eq, { condVal, caseConst }, "", 0, 0, true };
                    cmpInst.sizeBytes = 8;
                    emit(std::move(cmpInst));
                    emit(SSAInstruction { 0, SSAOpcode::CondBranch, TypeKind::Bool, 0, { }, { }, { eqId }, "", armBlocks[i], nextCheck, false });
                    currentBlock_ = nextCheck;
                }
                emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", defaultBlock, 0, false });

                const uint32_t enclosingContinue = loopStack_.empty() ? 0u : loopStack_.back().continueBlock;
                loopStack_.push_back(LoopTargets { enclosingContinue, exitBlock });
                for (size_t i = 0; i < sw->cases.size(); ++i) {
                    currentBlock_ = armBlocks[i];
                    lowerStmtList(sw->cases[i].body);
                    if (!currentBlockTerminated()) {
                        const uint32_t fallTarget = (i + 1u < armBlocks.size()) ? armBlocks[i + 1u] : exitBlock;
                        emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", fallTarget, 0, false });
                    }
                }
                loopStack_.pop_back();
                currentBlock_ = exitBlock;
                return;
            }
            if (const auto* ls = dynamic_cast<const HIRLabelStmt*>(stmt)) {
                const uint32_t targetBlk = labelBlocks_[ls->labelName];
                if (!currentBlockTerminated()) {
                    emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", targetBlk, 0, false });
                }
                currentBlock_ = targetBlk;
                lowerStmt(ls->stmt.get());
                return;
            }
            if (const auto* gs = dynamic_cast<const HIRGotoStmt*>(stmt)) {
                const auto it = labelBlocks_.find(gs->targetLabel);
                if (it != labelBlocks_.end() && !currentBlockTerminated()) {
                    emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", it->second, 0, false });
                }
                return;
            }
            if (const auto* whileStmt = dynamic_cast<const HIRWhileStmt*>(stmt)) {
                const uint32_t condBlock = createBlock("while.cond");
                const uint32_t bodyBlock = createBlock("while.body");
                const uint32_t exitBlock = createBlock("while.exit");

                emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", condBlock, 0, false });

                currentBlock_ = condBlock;
                const uint32_t condVal = lowerExpr(whileStmt->condition.get());
                emit(SSAInstruction { 0, SSAOpcode::CondBranch, TypeKind::Bool, 0, { }, { }, { condVal }, "", bodyBlock, exitBlock, false });

                loopStack_.push_back(LoopTargets { condBlock, exitBlock });
                currentBlock_ = bodyBlock;
                lowerStmtList(whileStmt->body);
                if (!currentBlockTerminated()) {
                    emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", condBlock, 0, false });
                }
                loopStack_.pop_back();

                currentBlock_ = exitBlock;
                return;
            }
            if (const auto* forStmt = dynamic_cast<const HIRForStmt*>(stmt)) {
                if (forStmt->init != nullptr) {
                    lowerStmt(forStmt->init.get());
                    if (currentBlockTerminated()) {
                        return;
                    }
                }
                const uint32_t condBlock = createBlock("for.cond");
                const uint32_t bodyBlock = createBlock("for.body");
                const uint32_t incBlock = createBlock("for.inc");
                const uint32_t exitBlock = createBlock("for.exit");

                emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", condBlock, 0, false });

                currentBlock_ = condBlock;
                if (forStmt->condition != nullptr) {
                    const uint32_t condVal = lowerExpr(forStmt->condition.get());
                    emit(SSAInstruction { 0, SSAOpcode::CondBranch, TypeKind::Bool, 0, { }, { }, { condVal }, "", bodyBlock, exitBlock, false });
                } else {
                    emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", bodyBlock, 0, false });
                }

                loopStack_.push_back(LoopTargets { incBlock, exitBlock });
                currentBlock_ = bodyBlock;
                lowerStmtList(forStmt->body);
                if (!currentBlockTerminated()) {
                    emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", incBlock, 0, false });
                }
                loopStack_.pop_back();

                currentBlock_ = incBlock;
                if (forStmt->increment != nullptr) {
                    lowerExpr(forStmt->increment.get());
                }
                if (!currentBlockTerminated()) {
                    emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", condBlock, 0, false });
                }

                currentBlock_ = exitBlock;
                return;
            }
            if (const auto* ifStmt = dynamic_cast<const HIRIfStmt*>(stmt)) {
                const uint32_t condVal = lowerExpr(ifStmt->condition.get());
                const uint32_t condBlock = currentBlock_;
                const uint32_t thenBlock = createBlock("if.then");

                if (ifStmt->elseStmts.empty()) {
                    const uint32_t mergeBlock = createBlock("if.merge");
                    ssaFn_.blocks[condBlock].instructions.push_back(SSAInstruction {
                        0, SSAOpcode::CondBranch, TypeKind::Bool, 0, { }, { }, { condVal }, "", thenBlock, mergeBlock, false });

                    currentBlock_ = thenBlock;
                    lowerStmtList(ifStmt->thenStmts);
                    if (!currentBlockTerminated()) {
                        emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", mergeBlock, 0, false });
                    }
                    currentBlock_ = mergeBlock;
                    return;
                }

                const uint32_t elseBlock = createBlock("if.else");
                ssaFn_.blocks[condBlock].instructions.push_back(SSAInstruction {
                    0, SSAOpcode::CondBranch, TypeKind::Bool, 0, { }, { }, { condVal }, "", thenBlock, elseBlock, false });

                currentBlock_ = thenBlock;
                lowerStmtList(ifStmt->thenStmts);
                const bool thenFallsThrough = !currentBlockTerminated();
                const uint32_t thenEndBlock = currentBlock_;

                currentBlock_ = elseBlock;
                lowerStmtList(ifStmt->elseStmts);
                const bool elseFallsThrough = !currentBlockTerminated();
                const uint32_t elseEndBlock = currentBlock_;

                if (thenFallsThrough || elseFallsThrough) {
                    const uint32_t mergeBlock = createBlock("if.merge");
                    if (thenFallsThrough) {
                        ssaFn_.blocks[thenEndBlock].instructions.push_back(SSAInstruction {
                            0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", mergeBlock, 0, false });
                    }
                    if (elseFallsThrough) {
                        ssaFn_.blocks[elseEndBlock].instructions.push_back(SSAInstruction {
                            0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", mergeBlock, 0, false });
                    }
                    currentBlock_ = mergeBlock;
                }
            }
        }

        /**
         * @brief Check if an HIRStmt subtree contains any HIRLabelStmt target.
         * @param stmt HIR statement pointer.
         * @return True when a label exists in stmt.
         */
        static bool containsLabelStmt(const HIRStmt* stmt)
        {
            if (stmt == nullptr) {
                return false;
            }
            if (dynamic_cast<const HIRLabelStmt*>(stmt) != nullptr) {
                return true;
            }
            if (const auto* blk = dynamic_cast<const HIRBlockStmt*>(stmt)) {
                for (const auto& s : blk->stmts) {
                    if (containsLabelStmt(s.get())) {
                        return true;
                    }
                }
            } else if (const auto* ifs = dynamic_cast<const HIRIfStmt*>(stmt)) {
                for (const auto& s : ifs->thenStmts) {
                    if (containsLabelStmt(s.get())) {
                        return true;
                    }
                }
                for (const auto& s : ifs->elseStmts) {
                    if (containsLabelStmt(s.get())) {
                        return true;
                    }
                }
            } else if (const auto* ws = dynamic_cast<const HIRWhileStmt*>(stmt)) {
                for (const auto& s : ws->body) {
                    if (containsLabelStmt(s.get())) {
                        return true;
                    }
                }
            } else if (const auto* dw = dynamic_cast<const HIRDoWhileStmt*>(stmt)) {
                for (const auto& s : dw->body) {
                    if (containsLabelStmt(s.get())) {
                        return true;
                    }
                }
            } else if (const auto* fs = dynamic_cast<const HIRForStmt*>(stmt)) {
                for (const auto& s : fs->body) {
                    if (containsLabelStmt(s.get())) {
                        return true;
                    }
                }
            } else if (const auto* sw = dynamic_cast<const HIRSwitchStmt*>(stmt)) {
                for (const HIRSwitchCase& sc : sw->cases) {
                    for (const auto& s : sc.body) {
                        if (containsLabelStmt(s.get())) {
                            return true;
                        }
                    }
                }
            }
            return false;
        }

        /**
         * @brief Pre-create SSA basic blocks for every HIRLabelStmt inside a statement list.
         * @param stmts Statement list to scan.
         */
        void precollectLabelBlocks(const std::vector<std::unique_ptr<HIRStmt>>& stmts)
        {
            for (const auto& s : stmts) {
                precollectLabelStmt(s.get());
            }
        }

        /**
         * @brief Recursively pre-create SSA basic blocks for one HIRStmt subtree.
         * @param stmt HIR statement pointer.
         */
        void precollectLabelStmt(const HIRStmt* stmt)
        {
            if (stmt == nullptr) {
                return;
            }
            if (const auto* ls = dynamic_cast<const HIRLabelStmt*>(stmt)) {
                if (!labelBlocks_.contains(ls->labelName)) {
                    labelBlocks_[ls->labelName] = createBlock("lbl." + ls->labelName);
                }
                precollectLabelStmt(ls->stmt.get());
            } else if (const auto* blk = dynamic_cast<const HIRBlockStmt*>(stmt)) {
                precollectLabelBlocks(blk->stmts);
            } else if (const auto* ifs = dynamic_cast<const HIRIfStmt*>(stmt)) {
                precollectLabelBlocks(ifs->thenStmts);
                precollectLabelBlocks(ifs->elseStmts);
            } else if (const auto* ws = dynamic_cast<const HIRWhileStmt*>(stmt)) {
                precollectLabelBlocks(ws->body);
            } else if (const auto* dw = dynamic_cast<const HIRDoWhileStmt*>(stmt)) {
                precollectLabelBlocks(dw->body);
            } else if (const auto* fs = dynamic_cast<const HIRForStmt*>(stmt)) {
                precollectLabelStmt(fs->init.get());
                precollectLabelBlocks(fs->body);
            } else if (const auto* sw = dynamic_cast<const HIRSwitchStmt*>(stmt)) {
                for (const HIRSwitchCase& sc : sw->cases) {
                    precollectLabelBlocks(sc.body);
                }
            } else if (const auto* ts = dynamic_cast<const HIRTryStmt*>(stmt)) {
                precollectLabelBlocks(ts->tryBody);
                for (const HIRCatchHandler& h : ts->handlers) {
                    precollectLabelBlocks(h.body);
                }
                precollectLabelBlocks(ts->cleanupBody);
            }
        }

        struct UnwindFrame {
            uint32_t lpadBlock { 0 };
            uint32_t dispatchBlock { 0 };
            std::vector<SSALandingPadAction> actions;
        };

        void ensureEhSlots()
        {
            if (hasEhSlots_) {
                return;
            }
            hasEhSlots_ = true;
            ehExSlot_ = allocateEntryTemp(TypeKind::Int64, 8u);
            ehSelSlot_ = allocateEntryTemp(TypeKind::Int32, 4u);
        }

        uint32_t getOrAddEhType(const std::string& rttiSym)
        {
            const auto it = ehTypeIndex_.find(rttiSym);
            if (it != ehTypeIndex_.end()) {
                return it->second;
            }
            const uint32_t idx = static_cast<uint32_t>(ehTypeIndex_.size() + 1u);
            ehTypeIndex_[rttiSym] = idx;
            return idx;
        }

        const HIRFunction& hirFn_; ///< Input HIR function.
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

} // namespace

SSAModule SSABuilder::build(const HIRModule& hir)
{
    SSAModule module;
    module.weakUndefSymbols = hir.weakUndefSymbols;
    module.globals.reserve(hir.globals.size());
    for (const HIRGlobal& g : hir.globals) {
        module.globals.push_back(SSAGlobal {
            g.symbolName, g.section, g.sizeBytes, g.alignBytes, g.bytes, g.relocations, g.comdatGroup, g.isWeak, g.isLocal });
    }
    module.functions.reserve(hir.functions.size());
    for (const HIRFunction& hirFn : hir.functions) {
        FunctionSSABuilder builder(hirFn);
        module.functions.push_back(builder.build());
    }
    return module;
}

} // namespace compiler
