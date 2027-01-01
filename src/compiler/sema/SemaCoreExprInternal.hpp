/**
 * @file SemaCoreExprInternal.hpp
 * @brief Internal expression-analysis helper declarations for split Sema expression units.
 */
#pragma once

#include "SemaCoreInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

namespace detail {

bool analyzeBuiltinVaExpr(Sema& self, compiler::parse::BuiltinVaExpr* bva);
bool analyzeCastExpr(Sema& self, compiler::parse::CastExpr* cast);
bool analyzeCoAwaitExpr(Sema& self, compiler::parse::CoAwaitExpr* ca);
bool analyzeCoYieldExpr(Sema& self, compiler::parse::CoYieldExpr* cy);
bool analyzeDeclRefExpr(Sema& self, compiler::parse::DeclRefExpr* ref);
bool analyzeIncDecExpr(Sema& self, compiler::parse::IncDecExpr* inc);
bool analyzeInitListExpr(Sema& self, compiler::parse::InitListExpr* init);
bool analyzeIntLiteral(compiler::parse::IntLiteralExpr* lit);
bool analyzeMemberExpr(Sema& self, compiler::parse::MemberExpr* mem);
bool analyzeNewExpr(Sema& self, compiler::parse::NewExpr* ne);
bool analyzeNoexceptExpr(Sema& self, compiler::parse::NoexceptExpr* nx);
bool analyzeQualifiedRefExpr(Sema& self, compiler::parse::QualifiedRefExpr* qref);
bool analyzeSizeofExpr(Sema& self, compiler::parse::SizeofExpr* sz);
bool analyzeStringLiteral(compiler::parse::StringLiteralExpr* lit);
bool analyzeSubscriptExpr(Sema& self, compiler::parse::SubscriptExpr* sub);
bool analyzeTernaryExpr(Sema& self, compiler::parse::TernaryExpr* tern);
bool analyzeThisExpr(Sema& self, compiler::parse::ThisExpr* te);
bool analyzeUnaryExpr(Sema& self, compiler::parse::UnaryExpr* unary);
bool applyOwnerEnumType(const Sema& self, const std::string& key, compiler::parse::Type& constT);
bool checkCastBaseOffset(Sema& self, compiler::parse::CastExpr* cast);
bool checkConstevalAddrOf(Sema& self, const compiler::parse::UnaryExpr* unary, compiler::parse::FunctionDecl* targetFn);
bool dispatchExprHead(Sema& self, compiler::parse::Expr* expr, bool& outHandled);
std::string joinUsingScopes(const compiler::parse::UsingDecl* ud, bool includeName);
bool materializeSubscriptArgs(
    Sema& self, compiler::parse::SubscriptExpr* sub, const compiler::parse::FunctionDecl* decl);
void recordDeclRefGlobalName(const Sema& self, compiler::parse::DeclRefExpr* ref);
compiler::parse::Type resolveDeclRefConstantType(const Sema& self, const std::string& name);
bool tryResolveDeclRefFunc(const Sema& self, compiler::parse::DeclRefExpr* ref);
bool tryResolveDeclRefMember(Sema& self, compiler::parse::DeclRefExpr* ref, bool& outResolved);
struct StdInitListCtorResult {
    compiler::parse::FunctionDecl* decl { nullptr };
    std::unique_ptr<compiler::parse::InitListExpr> initList;
};

bool hasTemplateCtorForKey(const Sema& self, const std::string& ctorKey);
bool resolveNamedInitListCtor(Sema& self, compiler::parse::InitListExpr* init, const compiler::parse::Type& t);
bool pickBestStdInitListCtor(Sema& self, const std::string& ctorKey, const std::vector<compiler::parse::Expr*>& elems,
    compiler::diag::SourceLocation loc, StdInitListCtorResult& outResult);
bool tryResolveMemberPointerAddrOf(Sema& self, compiler::parse::UnaryExpr* unary, bool& outHandled);

} // namespace detail

/// @endcond

} // namespace compiler::sema
