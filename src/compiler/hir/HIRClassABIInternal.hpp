/**
 * @file HIRClassABIInternal.hpp
 * @brief Internal shared declarations for split HIRClassABI.cpp translation units.
 */
#pragma once
/// @cond INTERNAL

#include "HIRInternal.hpp"

namespace compiler::hir {
namespace detail {

compiler::parse::Type makeClassU64Type();

compiler::parse::Type makeClassI64Type();

std::unique_ptr<HIRExpr> makeLocalSlotRef(uint32_t slot, const compiler::parse::Type& richT);

std::unique_ptr<HIRExpr> makeAddrOfSlot(uint32_t slot);

std::unique_ptr<HIRExpr> makeClassTypedIntConst(int64_t value, const compiler::parse::Type& richT);

std::unique_ptr<HIRExpr> makeBinaryI64(compiler::parse::BinaryOp op, std::unique_ptr<HIRExpr> lhs,
    std::unique_ptr<HIRExpr> rhs, const compiler::parse::Type& richT);

std::unique_ptr<HIRStmt> makeClassExprStmt(std::unique_ptr<HIRExpr> expr);

std::unique_ptr<HIRVarDeclStmt> makePtrSlotDecl(uint32_t slot, std::unique_ptr<HIRExpr> init);

std::unique_ptr<HIRCallExpr> makeVoidCall(const std::string& symbol, std::unique_ptr<HIRExpr> thisArg);

uint8_t clampScalarStoreBytes(uint64_t sizeBytes);

void writeU32LE(std::vector<uint8_t>& bytes, uint64_t offset, uint32_t value);

bool isValidCtorCandidate(const compiler::parse::StructDecl* bSd, const compiler::parse::FunctionDecl* method);

const compiler::parse::FunctionDecl* findSameClassCopyCtor(
    const compiler::parse::StructDecl* bSd, const compiler::parse::Expr* arg0Expr);

int scoreCtorCandidate(
    const compiler::parse::FunctionDecl* method, const std::vector<const compiler::parse::Expr*>& initArgs);

const compiler::parse::FunctionDecl* findMethodOrFriendInStruct(
    const compiler::parse::StructDecl* sd, const std::string& funcName);

bool isSingleSameClassArg(
    const compiler::parse::StructDecl* bSd, const std::vector<const compiler::parse::Expr*>& initArgs);

std::unique_ptr<HIRExpr> makeSlotOffsetPtr(uint32_t slot, uint64_t off);

bool isStructNonPtrField(const compiler::parse::StructField& field);

} // namespace detail
} // namespace compiler::hir

/// @endcond
