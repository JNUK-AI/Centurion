/**
 * @file SemaCoreInternal.hpp
 * @brief Internal shared helper and namespace declarations for split Sema core translation units.
 */
#pragma once

#include "SemaTemplateInternal.hpp"
#include "compiler/sema/Sema.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <functional>
#include <memory>
#include <queue>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace compiler::sema {

/// @cond INTERNAL

template <typename Tag> struct SemaAccess;

void collectBaseClassNames(const compiler::parse::StructDecl* sd,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs, std::vector<std::string>& outBases);
bool isScalarOrPointer(const compiler::parse::Type& t);
compiler::parse::Type promoteScalarTypes(const compiler::parse::Type& lhs, const compiler::parse::Type& rhs);
bool needsDerivedStructPtrCheck(const compiler::parse::Type& targetType, const compiler::parse::Type& initType);
bool isCompatibleStructPtrInit(
    const compiler::parse::Type& targetType, const compiler::parse::Type& initType, const bool derivedOk);
bool containsCoroutineOps(const compiler::parse::Stmt* stmt);
bool collectLabelsInStmt(const compiler::parse::Stmt* stmt, std::unordered_set<std::string>& outLabels,
    compiler::diag::DiagnosticsEngine& diag);
std::string binaryOpToOperatorName(compiler::parse::BinaryOp op);
void collectFreeVarsInStmt(const compiler::parse::Stmt* stmt, std::unordered_set<std::string>& bound,
    std::vector<std::string>& outFree, std::unordered_set<std::string>& seenFree);

namespace detail {

enum class GotoTaskKind {
    Visit,
    PushScope,
    PopScope,
    IncCount,
};

struct LambdaCaptureState {
    std::vector<std::string> order {};
    std::unordered_map<std::string, bool> byRef {};
    std::unordered_map<std::string, compiler::parse::Expr*> initExpr {};
    bool hasExplicitThis { false };
};

struct GotoScopeStep {
    const void* scopeId { nullptr };
    size_t nonVacuousCount { 0u };
};

struct GotoRecord {
    const compiler::parse::GotoStmt* stmt { nullptr };
    std::vector<GotoScopeStep> path {};
};

struct GotoTask {
    GotoTaskKind kind { GotoTaskKind::Visit };
    const compiler::parse::Stmt* stmt { nullptr };
    const void* scopeId { nullptr };
    size_t initCount { 0u };
};

struct GotoWalkState {
    std::vector<GotoScopeStep> stack {};
    std::unordered_map<std::string, std::vector<GotoScopeStep>> labelPaths {};
    std::vector<GotoRecord> gotos {};
    std::vector<GotoTask> work {};
};

bool convertToBoolIfStruct(Sema& self, compiler::parse::Expr*& expr);
bool analyzeFunctionImpl(Sema& self, compiler::parse::FunctionDecl* func);
void appendEnclosingThisField(
    Sema& self, compiler::parse::LambdaExpr* lambda, compiler::parse::StructDecl* sd, bool hasExplicitThis);
void appendLambdaConstraint(Sema& self, compiler::parse::Expr*& extraConstraint, compiler::parse::Expr* rhs);
std::unique_ptr<compiler::parse::FunctionDecl> buildLambdaOpCall(
    Sema& self, compiler::parse::LambdaExpr* lambda, const std::string& closureName);
void collectImplicitLambdaCaptures(
    const Sema& self, const compiler::parse::LambdaExpr* lambda, LambdaCaptureState& cap);
std::pair<uint64_t, uint64_t> computeElemSizeAndAlign(const Sema& self, const compiler::parse::Type& type);
bool computeNestedArrayCount(const Sema& self, const compiler::parse::Type& type, uint64_t& outCount);
void expandGotoStmtNode(const Sema& self, const compiler::parse::Stmt* s, GotoWalkState& ws);
bool exprReferencesOuterLocal(const Sema& self, const compiler::parse::Expr* root,
    const std::vector<compiler::parse::ParamDecl>& params, const std::vector<compiler::parse::TemplateParam>& tparams);
compiler::parse::QualType extractTargetFunctionQualType(
    const compiler::parse::TypeSystem& ts, const compiler::parse::Type& targetType);
bool finalizeConcreteLambda(Sema& self, compiler::parse::LambdaExpr* lambda,
    std::unique_ptr<compiler::parse::StructDecl> sdOwned, std::unique_ptr<compiler::parse::FunctionDecl> fnOwned);
bool finalizeGenericLambda(Sema& self, compiler::parse::LambdaExpr* lambda,
    std::unique_ptr<compiler::parse::StructDecl> sdOwned, std::unique_ptr<compiler::parse::FunctionDecl> fnOwned);
void finalizeLambdaClosureType(compiler::parse::LambdaExpr* lambda, const std::string& closureName);
bool lookupConstInNamespaces(const Sema& self, const std::string& name, int64_t& outValue);
bool lookupConstInScopes(const Sema& self, const std::string& name, int64_t& outValue);
bool lookupConstInStructBases(const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
    const std::unordered_map<std::string, int64_t>& constants, const std::string& owner, const std::string& leaf,
    int64_t& outValue);
bool lookupInStructBases(const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
    const std::unordered_map<std::string, compiler::parse::Type>& globals, const std::string& owner,
    const std::string& leaf, compiler::parse::Type& outType);
bool lookupVarInNamespaces(const Sema& self, const std::string& name, compiler::parse::Type& outType);
bool populateLambdaCaptureFields(
    Sema& self, compiler::parse::LambdaExpr* lambda, compiler::parse::StructDecl* sd, LambdaCaptureState& cap);
void pushGotoVisit(std::vector<GotoTask>& work, const compiler::parse::Stmt* s);
void resolveOverloadAddrImpl(Sema& self, compiler::parse::Expr* expr, const compiler::parse::Type& targetType);
void rewriteAutoLambdaParam(Sema& self, compiler::parse::ParamDecl& p, compiler::parse::TemplateDecl* tmpl,
    uint32_t& autoIdx, compiler::parse::Expr*& extraConstraint);
bool structVarHasNonVacuousInit(const Sema& self, const compiler::parse::VarDeclStmt* vd);
bool verifyGotoRecords(Sema& self, const std::vector<GotoRecord>& gotos,
    const std::unordered_map<std::string, std::vector<GotoScopeStep>>& labelPaths);

bool analyzeBinaryExpr(Sema& self, compiler::parse::BinaryExpr* binary);
bool analyzeCommaBinary(Sema& self, compiler::parse::BinaryExpr* binary);
bool analyzeMemberPtrBinary(Sema& self, compiler::parse::BinaryExpr* binary);
bool checkAssignLhsValid(Sema& self, compiler::parse::BinaryExpr* binary);
bool isClassOrEnumNonPtr(const compiler::parse::Type& t);
bool tryAssignStructOverload(Sema& self, compiler::parse::BinaryExpr* binary, bool& outHandled);
int tryBinaryOverload(Sema& self, compiler::parse::BinaryExpr* binary, const compiler::parse::Type& lhsT,
    const compiler::parse::Type& rhsT, const std::string& opName);

} // namespace detail

/// @endcond

} // namespace compiler::sema
