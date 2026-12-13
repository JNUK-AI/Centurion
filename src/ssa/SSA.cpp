/**
 * @file SSA.cpp
 * @brief HIR-to-SSA control-flow graph construction.
 */
#include "compiler/ssa/SSA.hpp"

#include <algorithm>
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
        return op == SSAOpcode::Return || op == SSAOpcode::Branch || op == SSAOpcode::CondBranch || op == SSAOpcode::EhThrow;
    }

    /**
     * @brief Compute scalar or pointer byte width for a Type.
     * @param t Input type descriptor.
     * @return Width in bytes (1, 2, 4, or 8).
     */
    uint8_t sizeOfRich(const Type& t)
    {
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
        return t.isUnsigned() || t.isPointer() || t.base == BaseTypeKind::NullPtr || t.base == BaseTypeKind::Bool;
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
            return 4;
        case TypeKind::Int64:
        case TypeKind::Void:
            return 8;
        }
        return 8;
    }

    /**
     * @brief Check if a BinaryOp compares two scalar or pointer values.
     * @param op Binary operator kind.
     * @return True for relational and equality comparisons.
     */
    bool isComparisonOp(BinaryOp op)
    {
        return op == BinaryOp::Eq || op == BinaryOp::Ne || op == BinaryOp::Lt || op == BinaryOp::Le
            || op == BinaryOp::Gt || op == BinaryOp::Ge;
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
                emit(std::move(allocInst));
                slotValues_.push_back(allocaId);
                slotSizes_.push_back(slotSize > 8 ? 8 : static_cast<uint8_t>(slotSize));
                slotUnsigned_.push_back(slotUns);
            }
            nextSlotIndex_ = static_cast<uint32_t>(hirFn_.localTypes.size());
            entryAllocaInsertPos_ = ssaFn_.blocks[0].instructions.size();

            // Store incoming parameters into their local slots.
            for (size_t idx = 0; idx < hirFn_.paramTypes.size(); ++idx) {
                const uint32_t paramVal = nextId();
                SSAInstruction pInst {
                    paramVal, SSAOpcode::Param, hirFn_.paramTypes[idx], static_cast<int64_t>(idx), { }, { }, { }, "", 0, 0, true
                };
                pInst.sizeBytes = slotSizes_[idx];
                pInst.isUnsigned = slotUnsigned_[idx];
                emit(std::move(pInst));

                SSAInstruction sInst {
                    0, SSAOpcode::Store, hirFn_.paramTypes[idx], 0, { }, { }, { slotValues_[idx], paramVal }, "", 0, 0, false
                };
                sInst.sizeBytes = slotSizes_[idx];
                sInst.isUnsigned = slotUnsigned_[idx];
                emit(std::move(sInst));
            }

            lowerStmtList(hirFn_.body);

            if (!currentBlockTerminated()) {
                if (hirFn_.returnType == TypeKind::Void) {
                    emit(SSAInstruction { 0, SSAOpcode::Return, TypeKind::Void, 0, { }, { }, { }, "", 0, 0, false });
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
            ssaFn_.blocks.push_back(SSABasicBlock { id, std::move(label), { }, { }, { } });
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
            if (const auto* intConst = dynamic_cast<const HIRIntConst*>(expr)) {
                const uint32_t id = nextId();
                SSAInstruction inst { id, SSAOpcode::ConstInt, intConst->type, intConst->value, { }, { }, { }, "", 0, 0, true };
                inst.sizeBytes = sizeOfRich(intConst->richType);
                inst.isUnsigned = isUnsignedRich(intConst->richType);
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
                inst.srcSizeBytes = sizeOfRich(castExpr->value->richType);
                inst.srcUnsigned = isUnsignedRich(castExpr->value->richType);
                emit(std::move(inst));
                return id;
            }
            if (const auto* unary = dynamic_cast<const HIRUnaryExpr*>(expr)) {
                const uint32_t opVal = lowerExpr(unary->operand.get());
                const uint32_t id = nextId();
                SSAInstruction inst { id, SSAOpcode::Unary, unary->type, 0, unary->op, { }, { opVal }, "", 0, 0, true };
                inst.sizeBytes = sizeOfRich(unary->richType);
                inst.isUnsigned = isUnsignedRich(unary->richType);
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
                    // Use the wider operand width and unsigned flag for integer comparisons.
                    inst.sizeBytes = std::max(sizeOfRich(binary->lhs->richType), sizeOfRich(binary->rhs->richType));
                    inst.isUnsigned = isUnsignedRich(binary->lhs->richType) || isUnsignedRich(binary->rhs->richType);
                } else {
                    inst.sizeBytes = sizeOfRich(binary->richType);
                    inst.isUnsigned = isUnsignedRich(binary->richType);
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
                const uint64_t width = sizeOfRich(tern->richType);
                const bool hasVal = tern->type != TypeKind::Void;
                const uint32_t tempSlot = hasVal ? allocateEntryTemp(tern->type, width) : 0;
                const uint32_t condVal = lowerExpr(tern->condition.get());
                const uint32_t thenBlock = createBlock("tern.then");
                const uint32_t elseBlock = createBlock("tern.else");
                const uint32_t mergeBlock = createBlock("tern.merge");

                emit(SSAInstruction { 0, SSAOpcode::CondBranch, TypeKind::Bool, 0, { }, { }, { condVal }, "", thenBlock, elseBlock, false });

                currentBlock_ = thenBlock;
                const uint32_t thenVal = lowerExpr(tern->thenExpr.get());
                if (hasVal) {
                    SSAInstruction st { 0, SSAOpcode::Store, tern->type, 0, { }, { }, { tempSlot, thenVal }, "", 0, 0, false };
                    st.sizeBytes = width;
                    st.isUnsigned = isUnsignedRich(tern->richType);
                    emit(std::move(st));
                }
                emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", mergeBlock, 0, false });

                currentBlock_ = elseBlock;
                const uint32_t elseVal = lowerExpr(tern->elseExpr.get());
                if (hasVal) {
                    SSAInstruction st { 0, SSAOpcode::Store, tern->type, 0, { }, { }, { tempSlot, elseVal }, "", 0, 0, false };
                    st.sizeBytes = width;
                    st.isUnsigned = isUnsignedRich(tern->richType);
                    emit(std::move(st));
                }
                emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", mergeBlock, 0, false });

                currentBlock_ = mergeBlock;
                if (!hasVal) {
                    return 0;
                }
                const uint32_t resId = nextId();
                SSAInstruction ld { resId, SSAOpcode::Load, tern->type, 0, { }, { }, { tempSlot }, "", 0, 0, true };
                ld.sizeBytes = width;
                ld.isUnsigned = isUnsignedRich(tern->richType);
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
                emit(std::move(st));
                return rhsVal;
            }
            if (const auto* call = dynamic_cast<const HIRCallExpr*>(expr)) {
                std::vector<uint32_t> argIds;
                argIds.reserve(call->args.size());
                for (const auto& arg : call->args) {
                    argIds.push_back(lowerExpr(arg.get()));
                }
                const bool returnsValue = call->type != TypeKind::Void;
                const uint32_t id = returnsValue ? nextId() : 0;
                SSAInstruction inst {
                    id, SSAOpcode::Call, call->type, 0, { }, { }, std::move(argIds), call->calleeSymbol, 0, 0, returnsValue
                };
                inst.sizeBytes = sizeOfRich(call->richType);
                inst.isUnsigned = isUnsignedRich(call->richType);
                emit(std::move(inst));
                return id;
            }
            if (const auto* icall = dynamic_cast<const HIRCallIndirectExpr*>(expr)) {
                std::vector<uint32_t> opIds;
                opIds.reserve(1u + icall->args.size());
                opIds.push_back(lowerExpr(icall->calleeAddr.get()));
                for (const auto& arg : icall->args) {
                    opIds.push_back(lowerExpr(arg.get()));
                }
                const bool returnsValue = icall->type != TypeKind::Void;
                const uint32_t id = returnsValue ? nextId() : 0;
                SSAInstruction inst {
                    id, SSAOpcode::CallIndirect, icall->type, 0, { }, { }, std::move(opIds), "", 0, 0, returnsValue
                };
                inst.sizeBytes = sizeOfRich(icall->richType);
                inst.isUnsigned = isUnsignedRich(icall->richType);
                emit(std::move(inst));
                return id;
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
                std::vector<uint32_t> opIds;
                if (th->value != nullptr) {
                    opIds.push_back(lowerExpr(th->value.get()));
                }
                SSAInstruction inst {
                    0,
                    SSAOpcode::EhThrow,
                    TypeKind::Void,
                    th->value == nullptr ? 1 : 0,
                    { },
                    { },
                    std::move(opIds),
                    th->thrownRttiSym,
                    0,
                    0,
                    false
                };
                emit(std::move(inst));
                return 0;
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
                if (currentBlockTerminated()) {
                    break;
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
                    emit(std::move(st));
                }
                return;
            }
            if (const auto* ret = dynamic_cast<const HIRReturnStmt*>(stmt)) {
                if (ret->value != nullptr) {
                    const uint32_t val = lowerExpr(ret->value.get());
                    for (auto it = ehFrameStack_.rbegin(); it != ehFrameStack_.rend(); ++it) {
                        emit(SSAInstruction { 0, SSAOpcode::EhPop, TypeKind::Void, 0, { }, { }, { *it }, "", 0, 0, false });
                    }
                    emit(SSAInstruction { 0, SSAOpcode::Return, hirFn_.returnType, 0, { }, { }, { val }, "", 0, 0, false });
                } else {
                    for (auto it = ehFrameStack_.rbegin(); it != ehFrameStack_.rend(); ++it) {
                        emit(SSAInstruction { 0, SSAOpcode::EhPop, TypeKind::Void, 0, { }, { }, { *it }, "", 0, 0, false });
                    }
                    emit(SSAInstruction { 0, SSAOpcode::Return, TypeKind::Void, 0, { }, { }, { }, "", 0, 0, false });
                }
                return;
            }
            if (const auto* tryStmt = dynamic_cast<const HIRTryStmt*>(stmt)) {
                const uint32_t frameSlot = allocateEntryTemp(TypeKind::Int64, 80);
                const uint32_t tryBlock = createBlock("eh.try");
                const uint32_t catchBlock = createBlock("eh.catch");

                emit(SSAInstruction {
                    0,
                    SSAOpcode::EhPush,
                    TypeKind::Void,
                    tryStmt->catchIsAll ? 1 : 0,
                    { },
                    { },
                    { frameSlot },
                    tryStmt->catchIsAll ? "" : tryStmt->catchRttiSym,
                    catchBlock,
                    0,
                    false });
                emit(SSAInstruction { 0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", tryBlock, 0, false });

                ehFrameStack_.push_back(frameSlot);
                currentBlock_ = tryBlock;
                lowerStmtList(tryStmt->tryBody);
                ehFrameStack_.pop_back();
                const bool tryFallsThrough = !currentBlockTerminated();
                const uint32_t tryEndBlock = currentBlock_;
                if (tryFallsThrough) {
                    emit(SSAInstruction { 0, SSAOpcode::EhPop, TypeKind::Void, 0, { }, { }, { frameSlot }, "", 0, 0, false });
                }

                currentBlock_ = catchBlock;
                if (tryStmt->hasCatchLocal && tryStmt->catchLocalIndex < slotValues_.size()) {
                    const uint32_t exId = nextId();
                    SSAInstruction ldEx {
                        exId,
                        SSAOpcode::EhLoadValue,
                        hirFn_.localTypes[tryStmt->catchLocalIndex],
                        0,
                        { },
                        { },
                        { },
                        "",
                        0,
                        0,
                        true
                    };
                    ldEx.sizeBytes = slotSizes_[tryStmt->catchLocalIndex];
                    ldEx.isUnsigned = slotUnsigned_[tryStmt->catchLocalIndex];
                    emit(std::move(ldEx));
                    SSAInstruction stEx {
                        0,
                        SSAOpcode::Store,
                        hirFn_.localTypes[tryStmt->catchLocalIndex],
                        0,
                        { },
                        { },
                        { slotValues_[tryStmt->catchLocalIndex], exId },
                        "",
                        0,
                        0,
                        false
                    };
                    stEx.sizeBytes = slotSizes_[tryStmt->catchLocalIndex];
                    stEx.isUnsigned = slotUnsigned_[tryStmt->catchLocalIndex];
                    emit(std::move(stEx));
                }
                lowerStmtList(tryStmt->catchBody);
                const bool catchFallsThrough = !currentBlockTerminated();
                const uint32_t catchEndBlock = currentBlock_;

                if (tryFallsThrough || catchFallsThrough) {
                    const uint32_t afterBlock = createBlock("eh.after");
                    if (tryFallsThrough) {
                        ssaFn_.blocks[tryEndBlock].instructions.push_back(SSAInstruction {
                            0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", afterBlock, 0, false });
                    }
                    if (catchFallsThrough) {
                        ssaFn_.blocks[catchEndBlock].instructions.push_back(SSAInstruction {
                            0, SSAOpcode::Branch, TypeKind::Void, 0, { }, { }, { }, "", afterBlock, 0, false });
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

        const HIRFunction& hirFn_; ///< Input HIR function.
        SSAFunction ssaFn_; ///< Output SSA function.
        uint32_t currentBlock_ { 0 }; ///< Active basic block index.
        size_t entryAllocaInsertPos_ { 0 }; ///< Entry-block insertion offset for temp slots.
        uint32_t nextSlotIndex_ { 0 }; ///< Monotonic local/temp slot counter.
        std::vector<uint32_t> slotValues_; ///< Alloca SSA ids indexed by HIR localIndex.
        std::vector<uint8_t> slotSizes_; ///< Scalar byte widths indexed by HIR localIndex.
        std::vector<bool> slotUnsigned_; ///< Unsigned flags indexed by HIR localIndex.
        std::vector<LoopTargets> loopStack_; ///< Active enclosing loop continue/break targets.
        std::vector<uint32_t> ehFrameStack_; ///< Active enclosing try frame slots for return cleanup.
    };

} // namespace

SSAModule SSABuilder::build(const HIRModule& hir)
{
    SSAModule module;
    module.globals.reserve(hir.globals.size() + 3u);
    for (const HIRGlobal& g : hir.globals) {
        module.globals.push_back(SSAGlobal { g.symbolName, g.section, g.sizeBytes, g.alignBytes, g.bytes, g.relocations });
    }
    module.functions.reserve(hir.functions.size());
    bool usesEh = false;
    for (const HIRFunction& hirFn : hir.functions) {
        FunctionSSABuilder builder(hirFn);
        SSAFunction ssaFn = builder.build();
        if (!usesEh) {
            for (const SSABasicBlock& bb : ssaFn.blocks) {
                for (const SSAInstruction& inst : bb.instructions) {
                    if (inst.opcode == SSAOpcode::EhPush || inst.opcode == SSAOpcode::EhThrow
                        || inst.opcode == SSAOpcode::EhPop || inst.opcode == SSAOpcode::EhLoadValue) {
                        usesEh = true;
                        break;
                    }
                }
                if (usesEh) {
                    break;
                }
            }
        }
        module.functions.push_back(std::move(ssaFn));
    }
    if (usesEh) {
        module.globals.push_back(SSAGlobal { "__posixcc_eh_head", SectionKind::Bss, 8, 8, { }, { } });
        module.globals.push_back(SSAGlobal { "__posixcc_eh_val", SectionKind::Bss, 8, 8, { }, { } });
        module.globals.push_back(SSAGlobal { "__posixcc_eh_rtti", SectionKind::Bss, 8, 8, { }, { } });
    }
    return module;
}

} // namespace compiler
