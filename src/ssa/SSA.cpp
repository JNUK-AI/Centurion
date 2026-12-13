/**
 * @file SSA.cpp
 * @brief HIR-to-SSA control-flow graph construction.
 */
#include "compiler/ssa/SSA.hpp"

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
        return op == SSAOpcode::Return || op == SSAOpcode::Branch || op == SSAOpcode::CondBranch;
    }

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
            for (size_t idx = 0; idx < hirFn_.localTypes.size(); ++idx) {
                const uint32_t allocaId = nextId();
                emit(SSAInstruction {
                    allocaId, SSAOpcode::Alloca, hirFn_.localTypes[idx], static_cast<int64_t>(idx), { }, { }, { }, "", 0, 0, true });
                slotValues_.push_back(allocaId);
            }

            // Store incoming parameters into their local slots.
            for (size_t idx = 0; idx < hirFn_.paramTypes.size(); ++idx) {
                const uint32_t paramVal = nextId();
                emit(SSAInstruction {
                    paramVal, SSAOpcode::Param, hirFn_.paramTypes[idx], static_cast<int64_t>(idx), { }, { }, { }, "", 0, 0, true });
                emit(SSAInstruction {
                    0, SSAOpcode::Store, hirFn_.paramTypes[idx], 0, { }, { }, { slotValues_[idx], paramVal }, "", 0, 0, false });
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
         * @brief Lower an HIR expression and return the SSA value id holding its result.
         * @param expr Input HIR expression.
         * @return SSA value id of the computed expression.
         */
        uint32_t lowerExpr(const HIRExpr* expr)
        {
            if (const auto* intConst = dynamic_cast<const HIRIntConst*>(expr)) {
                const uint32_t id = nextId();
                emit(SSAInstruction { id, SSAOpcode::ConstInt, intConst->type, intConst->value, { }, { }, { }, "", 0, 0, true });
                return id;
            }
            if (const auto* boolConst = dynamic_cast<const HIRBoolConst*>(expr)) {
                const uint32_t id = nextId();
                emit(SSAInstruction { id, SSAOpcode::ConstInt, TypeKind::Bool, boolConst->value ? 1 : 0, { }, { }, { }, "", 0, 0, true });
                return id;
            }
            if (const auto* localRef = dynamic_cast<const HIRLocalRef*>(expr)) {
                const uint32_t id = nextId();
                emit(SSAInstruction {
                    id, SSAOpcode::Load, localRef->type, 0, { }, { }, { slotValues_[localRef->localIndex] }, "", 0, 0, true });
                return id;
            }
            if (const auto* unary = dynamic_cast<const HIRUnaryExpr*>(expr)) {
                const uint32_t opVal = lowerExpr(unary->operand.get());
                const uint32_t id = nextId();
                emit(SSAInstruction { id, SSAOpcode::Unary, unary->type, 0, unary->op, { }, { opVal }, "", 0, 0, true });
                return id;
            }
            if (const auto* binary = dynamic_cast<const HIRBinaryExpr*>(expr)) {
                const uint32_t lhsVal = lowerExpr(binary->lhs.get());
                const uint32_t rhsVal = lowerExpr(binary->rhs.get());
                const uint32_t id = nextId();
                emit(SSAInstruction {
                    id, SSAOpcode::Binary, binary->type, 0, { }, binary->op, { lhsVal, rhsVal }, "", 0, 0, true });
                return id;
            }
            if (const auto* assign = dynamic_cast<const HIRAssignExpr*>(expr)) {
                const uint32_t rhsVal = lowerExpr(assign->value.get());
                emit(SSAInstruction {
                    0, SSAOpcode::Store, assign->type, 0, { }, { }, { slotValues_[assign->localIndex], rhsVal }, "", 0, 0, false });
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
                emit(SSAInstruction {
                    id, SSAOpcode::Call, call->type, 0, { }, { }, std::move(argIds), call->calleeSymbol, 0, 0, returnsValue });
                return id;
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
                    emit(SSAInstruction {
                        0, SSAOpcode::Store, varDecl->type, 0, { }, { }, { slotValues_[varDecl->localIndex], initVal }, "", 0, 0, false });
                }
                return;
            }
            if (const auto* ret = dynamic_cast<const HIRReturnStmt*>(stmt)) {
                if (ret->value != nullptr) {
                    const uint32_t val = lowerExpr(ret->value.get());
                    emit(SSAInstruction { 0, SSAOpcode::Return, hirFn_.returnType, 0, { }, { }, { val }, "", 0, 0, false });
                } else {
                    emit(SSAInstruction { 0, SSAOpcode::Return, TypeKind::Void, 0, { }, { }, { }, "", 0, 0, false });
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
        std::vector<uint32_t> slotValues_; ///< Alloca SSA ids indexed by HIR localIndex.
    };

} // namespace

SSAModule SSABuilder::build(const HIRModule& hir)
{
    SSAModule module;
    module.functions.reserve(hir.functions.size());
    for (const HIRFunction& hirFn : hir.functions) {
        FunctionSSABuilder builder(hirFn);
        module.functions.push_back(builder.build());
    }
    return module;
}

} // namespace compiler
