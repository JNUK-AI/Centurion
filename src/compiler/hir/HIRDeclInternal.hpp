/**
 * @file HIRDeclInternal.hpp
 * @brief Internal shared declarations for split HIRDecl.cpp translation units.
 */
#pragma once
/// @cond INTERNAL

#include "HIRInternal.hpp"

namespace compiler::hir {
namespace detail {

struct CallABICtx {
    LoweringState* state { nullptr };
    const ABIInfo* abi { nullptr };
    const compiler::parse::TranslationUnit* tu { nullptr };
};

struct FuncLowerCtx {
    const compiler::parse::FunctionDecl* fn { nullptr };
    const compiler::parse::TranslationUnit* tu { nullptr };
    HIRModule* module { nullptr };
    const std::unordered_map<std::string, std::string>* globalSymbols { nullptr };
    const ABIInfo* abi { nullptr };
    std::unordered_set<std::string>* emittedRtti { nullptr };
    CtorDtorVariant variant { CtorDtorVariant::Complete };
    bool emitVirtualBases { true };
};

struct BaseCtorCallSpec {
    const compiler::parse::StructDecl* bSd { nullptr };
    uint64_t bOff { 0u };
    bool asBaseSubobj { false };
};

struct MemberInitResult {
    std::vector<std::unique_ptr<HIRStmt>> stmts;
    std::string dtorSym;
    uint64_t offset { 0u };
};

struct MemberInitCtx {
    const FuncLowerCtx* fnCtx { nullptr };
    LoweringState* state { nullptr };
    HIRFunction* hirFn { nullptr };
};

struct ModuleLowerCtx {
    const compiler::parse::TranslationUnit* tu { nullptr };
    const ABIInfo* abi { nullptr };
    HIRModule* module { nullptr };
    std::unordered_map<std::string, std::string> globalSymbols;
    std::vector<const compiler::parse::GlobalVarDecl*> dynamicGlobals;
    std::unordered_set<std::string> emittedRtti;
    std::unordered_set<std::string> emittedThunks;
};

struct DynInitCtx {
    ModuleLowerCtx* modCtx { nullptr };
    compiler::hir::detail::LoweringState* state { nullptr };
    HIRFunction* initFn { nullptr };
};

struct DynArrayInitSpec {
    const compiler::parse::Type* arrType { nullptr };
    uint32_t baseSlot { 0u };
    uint64_t baseOffset { 0u };
    const std::vector<compiler::parse::Expr*>* elems { nullptr };
    bool useGlobalAddr { false };
    const compiler::parse::GlobalVarDecl* gv { nullptr };
};

compiler::parse::Type makeDeclU64Type();

compiler::parse::Type makeDeclI64Type();

std::unique_ptr<HIRLocalRef> makeDeclLocalRef(uint32_t slot, const compiler::parse::Type& richT);

std::unique_ptr<HIRIntConst> makeDeclIntConst(int64_t val, const compiler::parse::Type& richT);

std::unique_ptr<HIRExprStmt> makeDeclExprStmt(std::unique_ptr<HIRExpr> expr);

std::unique_ptr<HIRCallExpr> makeDeclVoidCall(const std::string& symbol, std::unique_ptr<HIRExpr> thisArg);

uint8_t clampStoreWidth(uint64_t sizeBytes);

void appendCallArgWithDeclABI(HIRCallExpr& call, const CallABICtx& aCtx, const compiler::parse::Expr* arg,
    const compiler::parse::FunctionDecl* callee, size_t argIdx);

void assignFunctionSymbol(const FuncLowerCtx& ctx, HIRFunction& hirFn);

void assignFunctionLinkage(const FuncLowerCtx& ctx, HIRFunction& hirFn);

void copyReturnABI(const FuncLowerCtx& ctx, HIRFunction& hirFn);

void setupSretAndParams(const FuncLowerCtx& ctx, LoweringState& state, HIRFunction& hirFn);

void emitAllVptrStores(
    const FuncLowerCtx& ctx, LoweringState& state, const compiler::parse::StructDecl* ownerSd, HIRFunction& hirFn);

bool isDefaultedCopyOrMoveCtor(const compiler::parse::FunctionDecl& fn, const compiler::parse::StructDecl& ownerSd);

void emitDefaultedCopyOrMoveCtor(
    const FuncLowerCtx& ctx, LoweringState& state, const compiler::parse::StructDecl* ownerSd, HIRFunction& hirFn);

void emitDelegatingCtorCall(const FuncLowerCtx& ctx, LoweringState& state, HIRFunction& hirFn);

void emitBaseCtorCall(const FuncLowerCtx& ctx, LoweringState& state, const BaseCtorCallSpec& spec, HIRFunction& hirFn);

void emitOmittedMemberNsdmis(
    const FuncLowerCtx& ctx, LoweringState& state, const compiler::parse::StructDecl* ownerSd, HIRFunction& hirFn);

void emitOneMemberInitField(MemberInitCtx& mCtx, const compiler::parse::StructField& field,
    const compiler::parse::MemberInit& mi, MemberInitResult& res);

bool structNeedsVptrInit(const compiler::parse::TranslationUnit& tu, const compiler::parse::StructDecl* sd, int depth);

bool structNeedsVptrInit(const compiler::parse::TranslationUnit& tu, const compiler::parse::StructDecl* sd, int depth);

void lowerOneGlobalVar(ModuleLowerCtx& ctx, const compiler::parse::GlobalVarDecl* gv);

void emitClassVtableAndRtti(ModuleLowerCtx& ctx, const compiler::parse::StructDecl* sd);

std::unique_ptr<HIRGlobalAddrExpr> makeGlobalAddrExpr(const std::string& sym, bool isThreadLocal);

void emitDynamicGlobalCtor(DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv);

void emitGlobalDirectInit(
    DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv, const compiler::parse::StructDecl* gvSd);

void emitDynamicGlobalArrayElems(DynInitCtx& dCtx, const DynArrayInitSpec& spec);

void emitDynamicGlobalStructBrace(
    DynInitCtx& dCtx, const compiler::parse::GlobalVarDecl* gv, const compiler::parse::StructDecl* gvSd);

} // namespace detail
} // namespace compiler::hir

/// @endcond
