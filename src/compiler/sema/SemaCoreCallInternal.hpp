/**
 * @file SemaCoreCallInternal.hpp
 * @brief Internal call-expression helper declarations for split Sema call expression units.
 */
#pragma once

#include "SemaCoreInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

namespace detail {

struct CallCtx {
    Sema& self;
    compiler::parse::CallExpr* call;
    const std::vector<compiler::parse::Type>& argTypes;
};

struct MemberSearchState {
    compiler::parse::MemberExpr* mem;
    const compiler::parse::Type& objT;
    bool isConstRec       = false;
    bool sawCandidateName = false;
    bool fatalError       = false;
    std::string resolvedMethodSym {};
    compiler::parse::FunctionDecl* matchedDecl = nullptr;
    OverloadCandidate winningCand {};
};

struct CallResolveResult {
    OverloadCandidate winner {};
    bool ambiguous = false;
    bool sawAny    = false;
};

bool analyzeFunctionSavingState(Sema& self, compiler::parse::FunctionDecl* fn, bool restoreFnName, bool restoreDeduced);
bool analyzeCallExpr(Sema& self, compiler::parse::CallExpr* call);
void appendEllipsisICS(OverloadCandidate& c, size_t argCount, size_t maxParams);
void appendMemberOverloadsFromKey(const CallCtx& ctx, const std::string& sym, std::vector<OverloadCandidate>& memCands,
    std::unordered_set<std::string>& visitedKeys, bool& sawCandidateName);
void appendMemberUsingOverloads(const CallCtx& ctx, const std::string& curStruct, MemberSearchState& ms,
    std::vector<OverloadCandidate>& memCands, std::unordered_set<std::string>& visitedKeys);
void appendSingleMemberTemplateFn(
    const CallCtx& ctx, compiler::parse::FunctionDecl* instFn, std::vector<OverloadCandidate>& memCands);
std::string buildNsPrefix(const std::vector<std::string>& activeNs, size_t n);
bool collectCtorDecls(Sema& self, const std::string& ctorKey, compiler::parse::CallExpr* call,
    std::vector<compiler::parse::FunctionDecl*>& ctorDecls);
bool deduceAutoReturn(Sema& self, compiler::parse::FunctionDecl* fn, bool skipSelf, bool restoreDeduced);
bool drillArrowOperators(
    Sema& self, compiler::parse::CallExpr* call, compiler::parse::MemberExpr* mem, compiler::parse::Type& objT);
void enqueueVectorBases(const Sema& self, const std::string& curClass, std::vector<std::string>& baseQueue,
    std::unordered_set<std::string>& visited);
bool finalizeCtorOverloadCall(const CallCtx& ctx, const std::string& ctorKey, const compiler::parse::Type& stType,
    const std::vector<compiler::parse::FunctionDecl*>& ctorDecls);
bool handleConstevalCall(Sema& self, compiler::parse::CallExpr* callNode, compiler::parse::FunctionDecl* callee);
bool handleDeclRefCallee(const CallCtx& ctx, compiler::parse::DeclRefExpr* refCallee, bool& handled);
bool handleExplicitDtorCall(Sema& self, compiler::parse::CallExpr* call, const compiler::parse::MemberExpr* mem,
    const compiler::parse::Type& objT);
bool handleIndirectCallee(const CallCtx& ctx, bool& handled);
bool handleLambdaCallee(const CallCtx& ctx, compiler::parse::LambdaExpr* lamCallee);
bool handleMemberCall(const CallCtx& ctx, compiler::parse::MemberExpr* mem);
bool hasRegularMemberTemplate(const Sema& self, const std::string& candSym);
bool hasRequiredDefaults(const compiler::parse::FunctionDecl* fn, size_t argCount, size_t off);
bool isCanonicalTypeName(const Sema& self, const std::string& s);
bool isEligibleUnqualifiedMethodCall(const Sema& self, const compiler::parse::CallExpr* call);
bool isStructNameHiddenByFn(const Sema& self, const compiler::parse::CallExpr* call, const std::string& name);
std::string joinScopes(const std::vector<std::string>& scopes);
bool resolveCallAgainstDecls(const CallCtx& ctx, const std::vector<compiler::parse::FunctionDecl*>& decls,
    bool allowExplicit, CallResolveResult& out);
std::string resolveCtorStructKey(Sema& self, const compiler::parse::CallExpr* call, const std::string& lookupName);
std::string resolveMemberUsingBase(
    Sema& self, const std::string& curStruct, const compiler::parse::UsingDecl* mud, bool allowCurStructPrefix);
std::string resolveQualifiedCallName(Sema& self, compiler::parse::CallExpr* call);
bool resolveScopeFromBlockAlias(const Sema& self, std::string& scopeStr);
void rewriteImplicitMemberCall(Sema& self, compiler::parse::CallExpr* call);
void seedEnclosingClassQueue(
    const std::string& activeStruct, std::vector<std::string>& baseQueue, std::unordered_set<std::string>& visited);
void setCallDeclResult(
    compiler::parse::CallExpr* call, compiler::parse::FunctionDecl* decl, const std::string& sym, bool setLValue);
void setVoidResult(compiler::parse::CallExpr* call, const std::string& resolved);
bool tryAtomicBuiltin(Sema& self, compiler::parse::CallExpr* call, bool& handled);
bool tryBitAndMemBuiltin(compiler::parse::CallExpr* call, bool& handled);
bool tryBuiltinCall(Sema& self, compiler::parse::CallExpr* call, bool& handled);
bool tryCoroBuiltin(compiler::parse::CallExpr* call, bool& handled);
bool tryIntrospectionBuiltin(Sema& self, compiler::parse::CallExpr* call, bool& handled);
bool tryMatchClassScopeCand(const Sema& self, const std::string& cand, std::string& scopeStr);
bool tryMathBuiltin(compiler::parse::CallExpr* call, bool& handled);
bool trySimpleControlBuiltin(Sema& self, compiler::parse::CallExpr* call, bool& handled);
bool trySourceLocBuiltin(const Sema& self, compiler::parse::CallExpr* call, bool& handled);

} // namespace detail

/// @endcond

} // namespace compiler::sema
