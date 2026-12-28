/**
 * @file HIRExprInternal.hpp
 * @brief Internal shared declarations for split HIRExpr.cpp translation units.
 */
#pragma once
/// @cond INTERNAL

#include "HIRInternal.hpp"

namespace compiler::hir {
namespace detail {

struct ExprCtx {
    LoweringState* self { nullptr };
    const compiler::parse::TranslationUnit* tu { nullptr };
    HIRModule* module { nullptr };
    const std::unordered_map<std::string, std::string>* symbols { nullptr };
    const std::unordered_map<std::string, std::string>* globalSymbols { nullptr };
    HIRFunction* func { nullptr };
    const ABIInfo* abi { nullptr };
    std::unordered_set<std::string>* emittedRtti { nullptr };
    const std::string* currentOwnerStruct { nullptr };
    bool inCoroResume { false };
    uint32_t coroFrameLocalIdx { 0u };
    const std::unordered_map<std::string, uint64_t>* coroFrameOffsets { nullptr };
    const compiler::parse::FunctionDecl* activeFuncDecl { nullptr };
    std::unique_ptr<HIRExpr>* directStructDest { nullptr };
    bool* directStructConsumed { nullptr };
    const std::unordered_map<std::string, std::string>* staticLocalSymbols { nullptr };
};

compiler::parse::Type exprU64Type();

compiler::parse::Type exprI64Type();

compiler::parse::Type exprBoolType();

compiler::parse::Type exprVoidType();

compiler::parse::Type exprI32Type();

compiler::parse::Type exprF64Type();

std::unique_ptr<HIRIntConst> exprIntConst(int64_t val, const compiler::parse::Type& type);

std::unique_ptr<HIRLocalRef> exprLocalRef(uint32_t slot, const compiler::parse::Type& type);

std::unique_ptr<HIRAddrOfLocalExpr> exprAddrOfLocal(uint32_t slot);

std::unique_ptr<HIRGlobalAddrExpr> exprGlobalAddr(const std::string& sym, bool isTls = false);

std::unique_ptr<HIRBinaryExpr> exprBinary(compiler::parse::BinaryOp op, std::unique_ptr<HIRExpr> lhs,
    std::unique_ptr<HIRExpr> rhs, const compiler::parse::Type& type);

std::unique_ptr<HIRExpr> exprPtrPlusOff(std::unique_ptr<HIRExpr> base, uint64_t off);

std::unique_ptr<HIRLoadMemExpr> exprLoadMem(
    std::unique_ptr<HIRExpr> addr, const compiler::parse::Type& type, uint8_t sizeBytes, bool isSigned);

std::unique_ptr<HIRStoreMemExpr> exprStoreMem(
    std::unique_ptr<HIRExpr> addr, std::unique_ptr<HIRExpr> val, const compiler::parse::Type& type, uint8_t sizeBytes);

std::unique_ptr<HIRAssignExpr> exprAssignLocal(
    uint32_t slot, std::unique_ptr<HIRExpr> val, const compiler::parse::Type& type);

std::unique_ptr<HIRExprStmt> exprStmt(std::unique_ptr<HIRExpr> expr);

std::unique_ptr<HIRVarDeclStmt> exprVarDecl(
    uint32_t slot, const compiler::parse::Type& type, std::unique_ptr<HIRExpr> init = nullptr);

std::unique_ptr<HIRCallExpr> exprCall(const std::string& sym, const compiler::parse::Type& retType);

uint32_t declareExprTemp(ExprCtx& ctx, const char* prefix, const compiler::parse::Type& type);

SysVAggregateABI exprToAggABI(const SysVParamABI& param);

bool exprIsThreadLocalGlobal(const HIRModule& module, const std::string& sym);

std::unique_ptr<HIRExpr> lowerInitListArg(
    ExprCtx& ctx, const compiler::parse::InitListExpr* il, const compiler::parse::Type& paramType);

std::unique_ptr<HIRExpr> lowerByValueStructArg(
    ExprCtx& ctx, const compiler::parse::Expr* argExpr, const compiler::parse::Type& paramType);

bool returnsRefAddressExpr(const compiler::parse::Expr* argExpr);

std::unique_ptr<HIRExpr> lowerLValueAddrDispatch(ExprCtx& ctx, const compiler::parse::Expr* expr);

bool needsFloatOrBoolCast(const compiler::parse::Type& src, const compiler::parse::Type& dst);

std::unique_ptr<HIRExpr> unwrapRefLoadForCast(
    ExprCtx& ctx, std::unique_ptr<HIRExpr> expr, const compiler::parse::Type& targetType, bool& returnedStructLoad);

std::unique_ptr<HIRExpr> lowerExprDeclRef(ExprCtx& ctx, const compiler::parse::DeclRefExpr* ref);

std::unique_ptr<HIRExpr> lowerExprQualRef(ExprCtx& ctx, const compiler::parse::QualifiedRefExpr* qref);

std::unique_ptr<HIRExpr> lowerExprCompileTimeQuery(const compiler::parse::Expr* expr);

std::unique_ptr<HIRExpr> lowerExprCast(ExprCtx& ctx, const compiler::parse::CastExpr* cast);

std::unique_ptr<HIRExpr> lowerExprUnary(ExprCtx& ctx, const compiler::parse::UnaryExpr* unary);

std::unique_ptr<HIRExpr> lowerExprIncDec(ExprCtx& ctx, const compiler::parse::IncDecExpr* inc);

std::unique_ptr<HIRExpr> lowerExprMember(ExprCtx& ctx, const compiler::parse::MemberExpr* mem);

std::unique_ptr<HIRExpr> lowerExprSubscript(ExprCtx& ctx, const compiler::parse::SubscriptExpr* sub);

std::unique_ptr<HIRExpr> lowerExprTernary(ExprCtx& ctx, const compiler::parse::TernaryExpr* tern);

std::unique_ptr<HIRExpr> lowerExprPart1(ExprCtx& ctx, const compiler::parse::Expr* expr);

std::unique_ptr<HIRExpr> lowerExprDynamicCast(ExprCtx& ctx, const compiler::parse::DynamicCastExpr* dc);

std::unique_ptr<HIRExpr> lowerExprBuiltinVa(ExprCtx& ctx, const compiler::parse::BuiltinVaExpr* bva);

std::unique_ptr<HIRExpr> lowerExprTypeid(ExprCtx& ctx, const compiler::parse::TypeidExpr* ti);

std::unique_ptr<HIRExpr> lowerExprThrow(ExprCtx& ctx, const compiler::parse::ThrowExpr* th);

std::unique_ptr<HIRExpr> lowerExprNew(ExprCtx& ctx, const compiler::parse::NewExpr* ne);

std::unique_ptr<HIRExpr> lowerExprDelete(ExprCtx& ctx, const compiler::parse::DeleteExpr* de);

std::unique_ptr<HIRExpr> lowerExprPart2(ExprCtx& ctx, const compiler::parse::Expr* expr);

compiler::parse::Type makeExprPrimType(compiler::parse::BaseTypeKind base);

std::unique_ptr<HIRExpr> lowerCallIndirectFp(ExprCtx& ctx, const compiler::parse::CallExpr* call);

std::unique_ptr<HIRExpr> lowerCoroPromiseBuiltin(ExprCtx& ctx, const compiler::parse::CallExpr* call);

std::unique_ptr<HIRExpr> lowerCoroDoneBuiltin(ExprCtx& ctx, const compiler::parse::CallExpr* call);

std::unique_ptr<HIRExpr> lowerCoroResumeOrDestroyBuiltin(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, bool isDestroy);

std::unique_ptr<HIRExpr> lowerFunctionalCastBuiltin(ExprCtx& ctx, const compiler::parse::CallExpr* call);

std::unique_ptr<HIRExpr> lowerCallOverflowBuiltin(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName);

std::unique_ptr<HIRExpr> tryLowerCallAllBuiltins(
    ExprCtx& ctx, const compiler::parse::CallExpr* call, const std::string& targetName);

std::unique_ptr<HIRExpr> lowerExprCall(ExprCtx& ctx, const compiler::parse::CallExpr* call);

} // namespace detail
} // namespace compiler::hir

/// @endcond
