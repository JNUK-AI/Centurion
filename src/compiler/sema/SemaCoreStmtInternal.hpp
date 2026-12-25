/**
 * @file SemaCoreStmtInternal.hpp
 * @brief Internal statement-analysis helper declarations for split Sema statement units.
 */
#pragma once

#include "SemaCoreInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

namespace detail {

struct VarDeclState {
    bool ctadAnalyzedInit { false };
    bool ctadAnalyzedValues { false };
    bool preInsertedLambdaVar { false };
};

struct TmplCtorPickCtx {
    compiler::parse::VarDeclStmt* varDecl { nullptr };
    const std::vector<compiler::parse::Expr*>* args { nullptr };
    const std::vector<compiler::parse::Type>* argTypes { nullptr };
    bool isDirect { false };
};

struct UserConvInitOpts {
    bool allowExplicit { false };
    bool clearInitValues { false };
};

bool analyzeCompoundStmt(Sema& self, compiler::parse::CompoundStmt* block, const compiler::parse::Type& expectedReturn,
    bool& outAlwaysReturns);
bool analyzeExprStmt(Sema& self, compiler::parse::ExprStmt* exprStmt, bool& outAlwaysReturns);
bool analyzeForStmt(
    Sema& self, compiler::parse::ForStmt* fs, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns);
bool analyzeIfStmt(
    Sema& self, compiler::parse::IfStmt* ifStmt, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns);
bool analyzeReturnStmt(
    Sema& self, compiler::parse::ReturnStmt* ret, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns);
bool analyzeStaticAssertStmt(Sema& self, compiler::parse::StaticAssertDecl* sa);
bool analyzeStmtImpl(
    Sema& self, compiler::parse::Stmt* stmt, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns);
bool analyzeSwitchStmt(
    Sema& self, compiler::parse::SwitchStmt* sw, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns);
bool analyzeVarDeclStmt(Sema& self, compiler::parse::VarDeclStmt* varDecl);
bool analyzeVarSingleInitializer(Sema& self, compiler::parse::VarDeclStmt* varDecl, VarDeclState& vst);
bool analyzeVoidReturnStmt(Sema& self, compiler::parse::ReturnStmt* ret);
bool analyzeWhileStmt(
    Sema& self, compiler::parse::WhileStmt* ws, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns);
bool deduceAutoVarType(Sema& self, compiler::parse::VarDeclStmt* varDecl);
bool resolveRangeStructProtocol(Sema& self, compiler::parse::RangeForStmt* rf, const compiler::parse::Type& rangeT,
    compiler::parse::Type& outElemT);
bool resolveTemplateVarCtor(Sema& self, const TmplCtorPickCtx& ctx, bool& outConverted);
bool stmtHasDirectBreak(const compiler::parse::Stmt* root);
bool tryUserConvOnVarInit(Sema& self, compiler::parse::VarDeclStmt* varDecl, compiler::parse::Expr* srcExpr,
    const UserConvInitOpts& opts, bool& outConverted);
bool validateVarStructType(Sema& self, compiler::parse::VarDeclStmt* varDecl, VarDeclState& vst);

} // namespace detail

/// @endcond

} // namespace compiler::sema
