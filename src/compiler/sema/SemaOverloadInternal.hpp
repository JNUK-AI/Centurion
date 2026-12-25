/**
 * @file SemaOverloadInternal.hpp
 * @brief Internal shared helper declarations for split Sema overload translation units.
 */
#pragma once

#include "compiler/sema/Sema.hpp"

#include <queue>
#include <string>
#include <unordered_set>
#include <utility>

namespace compiler::sema {

/// @cond INTERNAL
struct BuildIcsCtx {
    compiler::parse::Expr* argExpr { nullptr };
    const compiler::parse::Type& argType;
    const compiler::parse::Type& paramType;
    bool allowUserDefined { false };
    bool allowExplicit { false };
    bool isTemplateInst { false };
    bool argIsRValue { false };
    bool paramIsLValueRef { false };
    bool paramIsRValueRef { false };
    ImplicitConversionSequence ics;
};

struct CompareCandCtx {
    const compiler::parse::BinaryExpr* binary { nullptr };
    const std::string& opName;
    bool isRewritten { false };
    bool isReversed { false };
    compiler::parse::BinaryOp synthOp { compiler::parse::BinaryOp::Eq };
    const compiler::parse::Type& effL;
    const compiler::parse::Type& effR;
    compiler::parse::Expr* effLExpr { nullptr };
    compiler::parse::Expr* effRExpr { nullptr };
    std::vector<OverloadCandidate>& candidates;
};

std::string cmpOpName(compiler::parse::BinaryOp op);
bool isStdInitializerListType(const compiler::parse::Type& t);
void enqueueUniqueBase(std::queue<std::pair<std::string, int>>& work, std::unordered_set<std::string>& visited,
    const std::string& baseName, int depth);
void applyTempRefBindingFlags(
    ImplicitConversionSequence& ics, const compiler::parse::Type& paramType, bool paramIsRValueRef);
bool canBindTemporary(const compiler::parse::Type& paramType, bool paramIsRValueRef);
compiler::parse::Type stripRefAndConst(const compiler::parse::Type& type);
bool isUserDefinedValueType(const compiler::parse::Type& type);
bool hasTrailingDefaults(const compiler::parse::FunctionDecl* decl, size_t paramCount, size_t startIdx);

ImplicitConversionSequence overloadBuildInitListICS(
    Sema& sema, BuildIcsCtx& ctx, const compiler::parse::InitListExpr* il);
bool overloadApplyUserConvToComparisonOperand(Sema& sema, compiler::parse::Expr*& operand,
    const ImplicitConversionSequence& ics, const compiler::parse::Type& paramType);
void overloadFinalizeSynthesizedComparison(
    Sema& sema, compiler::parse::BinaryExpr* binary, const OverloadCandidate* winner);
/// @endcond

} // namespace compiler::sema
