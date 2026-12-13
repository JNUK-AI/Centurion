/**
 * @file HIR.cpp
 * @brief AST-to-HIR lowering with resolved lexical local slots and mangled ELF symbols.
 */
#include "compiler/hir/HIR.hpp"

namespace compiler {

namespace {

    /**
     * @brief Tracks lexical variable-to-slot mappings during AST-to-HIR lowering.
     */
    class LoweringState {
    public:
        /**
         * @brief Construct lowering state for one function.
         * @param symbols Translation-unit symbol map.
         * @param outFunc Target HIRFunction receiving localTypes.
         */
        LoweringState(const std::unordered_map<std::string, std::string>& symbols, HIRFunction& outFunc)
            : symbols_(symbols)
            , func_(outFunc)
        {
            scopes_.emplace_back();
        }

        /**
         * @brief Allocate a local variable slot in the current lexical scope.
         * @param name Variable identifier.
         * @param type Variable scalar type.
         * @return Assigned zero-based local slot index.
         */
        uint32_t declareLocal(const std::string& name, TypeKind type)
        {
            const uint32_t idx = static_cast<uint32_t>(func_.localTypes.size());
            func_.localTypes.push_back(type);
            scopes_.back()[name] = idx;
            return idx;
        }

        /**
         * @brief Find the local slot index for a variable identifier.
         * @param name Variable identifier.
         * @return Assigned local slot index.
         */
        uint32_t resolveLocal(const std::string& name) const
        {
            for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
                const auto found = it->find(name);
                if (found != it->end()) {
                    return found->second;
                }
            }
            return 0;
        }

        /**
         * @brief Lower an AST expression to an owned HIRExpr.
         * @param expr Input AST expression.
         * @return Owned lowered HIRExpr.
         */
        std::unique_ptr<HIRExpr> lowerExpr(const Expr* expr) const
        {
            if (const auto* lit = dynamic_cast<const IntLiteralExpr*>(expr)) {
                auto node = std::make_unique<HIRIntConst>();
                node->type = lit->inferredType;
                node->value = lit->value;
                return node;
            }
            if (const auto* lit = dynamic_cast<const BoolLiteralExpr*>(expr)) {
                auto node = std::make_unique<HIRBoolConst>();
                node->type = TypeKind::Bool;
                node->value = lit->value;
                return node;
            }
            if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
                auto node = std::make_unique<HIRLocalRef>();
                node->type = ref->inferredType;
                node->localIndex = resolveLocal(ref->name);
                return node;
            }
            if (const auto* unary = dynamic_cast<const UnaryExpr*>(expr)) {
                auto node = std::make_unique<HIRUnaryExpr>();
                node->type = unary->inferredType;
                node->op = unary->op;
                node->operand = lowerExpr(unary->operand);
                return node;
            }
            if (const auto* binary = dynamic_cast<const BinaryExpr*>(expr)) {
                if (binary->op == BinaryOp::Assign) {
                    const auto* lhsRef = dynamic_cast<const DeclRefExpr*>(binary->lhs);
                    auto node = std::make_unique<HIRAssignExpr>();
                    node->type = binary->inferredType;
                    node->localIndex = resolveLocal(lhsRef->name);
                    node->value = lowerExpr(binary->rhs);
                    return node;
                }
                auto node = std::make_unique<HIRBinaryExpr>();
                node->type = binary->inferredType;
                node->op = binary->op;
                node->lhs = lowerExpr(binary->lhs);
                node->rhs = lowerExpr(binary->rhs);
                return node;
            }
            if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
                auto node = std::make_unique<HIRCallExpr>();
                node->type = call->inferredType;
                const auto symIt = symbols_.find(call->callee);
                node->calleeSymbol = (symIt != symbols_.end()) ? symIt->second : call->callee;
                for (const Expr* arg : call->args) {
                    node->args.push_back(lowerExpr(arg));
                }
                return node;
            }
            return nullptr;
        }

        /**
         * @brief Lower an AST statement to an owned HIRStmt.
         * @param stmt Input AST statement.
         * @return Owned lowered HIRStmt.
         */
        std::unique_ptr<HIRStmt> lowerStmt(const Stmt* stmt)
        {
            if (const auto* varDecl = dynamic_cast<const VarDeclStmt*>(stmt)) {
                auto node = std::make_unique<HIRVarDeclStmt>();
                node->type = varDecl->type;
                node->localIndex = declareLocal(varDecl->name, varDecl->type);
                if (varDecl->initializer != nullptr) {
                    node->initializer = lowerExpr(varDecl->initializer);
                }
                return node;
            }
            if (const auto* ret = dynamic_cast<const ReturnStmt*>(stmt)) {
                auto node = std::make_unique<HIRReturnStmt>();
                if (ret->value != nullptr) {
                    node->value = lowerExpr(ret->value);
                }
                return node;
            }
            if (const auto* exprStmt = dynamic_cast<const ExprStmt*>(stmt)) {
                auto node = std::make_unique<HIRExprStmt>();
                node->expr = lowerExpr(exprStmt->expr);
                return node;
            }
            if (const auto* ifStmt = dynamic_cast<const IfStmt*>(stmt)) {
                auto node = std::make_unique<HIRIfStmt>();
                node->condition = lowerExpr(ifStmt->condition);
                lowerBranchInto(ifStmt->thenBranch, node->thenStmts);
                if (ifStmt->elseBranch != nullptr) {
                    lowerBranchInto(ifStmt->elseBranch, node->elseStmts);
                }
                return node;
            }
            if (const auto* block = dynamic_cast<const CompoundStmt*>(stmt)) {
                auto node = std::make_unique<HIRBlockStmt>();
                scopes_.emplace_back();
                for (const Stmt* child : block->statements) {
                    node->stmts.push_back(lowerStmt(child));
                }
                scopes_.pop_back();
                return node;
            }
            return nullptr;
        }

    private:
        /**
         * @brief Lower a branch statement into a target statement list.
         * @param branch Input branch AST statement.
         * @param outStmts Output HIR statement vector.
         */
        void lowerBranchInto(const Stmt* branch, std::vector<std::unique_ptr<HIRStmt>>& outStmts)
        {
            if (const auto* block = dynamic_cast<const CompoundStmt*>(branch)) {
                scopes_.emplace_back();
                for (const Stmt* child : block->statements) {
                    outStmts.push_back(lowerStmt(child));
                }
                scopes_.pop_back();
            } else {
                outStmts.push_back(lowerStmt(branch));
            }
        }

        const std::unordered_map<std::string, std::string>& symbols_; ///< Source-to-ELF symbol map.
        HIRFunction& func_; ///< Output HIRFunction.
        std::vector<std::unordered_map<std::string, uint32_t>> scopes_; ///< Active variable slot scopes.
    };

} // namespace

HIRModule HIRLowerer::lower(const TranslationUnit& tu, const ABIInfo& abi)
{
    HIRModule module;

    for (const FunctionDecl* fn : tu.functions) {
        module.mangledSymbols[fn->name] = abi.mangleItaniumSymbol(*fn);
    }

    for (const FunctionDecl* fn : tu.functions) {
        HIRFunction hirFn;
        hirFn.sourceName = fn->name;
        hirFn.symbolName = module.mangledSymbols[fn->name];
        hirFn.returnType = fn->returnType;
        hirFn.hasBody = !fn->isDeclarationOnly && fn->body != nullptr;

        LoweringState state(module.mangledSymbols, hirFn);
        for (const ParamDecl& param : fn->params) {
            hirFn.paramTypes.push_back(param.type);
            state.declareLocal(param.name, param.type);
        }

        if (hirFn.hasBody) {
            for (const Stmt* stmt : fn->body->statements) {
                hirFn.body.push_back(state.lowerStmt(stmt));
            }
        }
        module.functions.push_back(std::move(hirFn));
    }

    return module;
}

} // namespace compiler
