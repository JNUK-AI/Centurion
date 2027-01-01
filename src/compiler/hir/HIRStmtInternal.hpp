/**
 * @file HIRStmtInternal.hpp
 * @brief Internal shared declarations for split HIRStmt.cpp translation units.
 */
#pragma once
/// @cond INTERNAL

#include "HIRInternal.hpp"

namespace compiler::hir {
namespace detail {

/**
 * @brief Build a pointer expression at framePtr + byteOffset.
 */
std::unique_ptr<HIRExpr> makeFramePtrAt(uint32_t frameLocalIdx, uint64_t byteOffset);

/**
 * @brief Build a statement storing a value into [framePtr + byteOffset].
 */
std::unique_ptr<HIRStmt> makeFrameStore(
    uint32_t frameLocalIdx, uint64_t byteOffset, std::unique_ptr<HIRExpr> valueExpr, uint8_t sizeBytes = 8);

/**
 * @brief Build a 64-bit integer constant HIR expression.
 */
std::unique_ptr<HIRExpr> makeI64Const(int64_t val);

/**
 * @brief Recursively collect local variable names and byte sizes inside a coroutine body.
 */
void collectCoroLocals(const compiler::parse::Stmt* stmt, const LoweringState& state,
    std::vector<std::pair<std::string, uint64_t>>& outLocals);

/**
 * @brief Find a named member method on a StructDecl.
 */
const compiler::parse::FunctionDecl* findCoroStructMethod(
    const compiler::parse::StructDecl* sd, const std::string& methodName);

/**
 * @brief Return true when any function in the translation unit contains a throw expression.
 */
bool tuHasThrowExpr(const compiler::parse::TranslationUnit& tu);

struct CoroStateBlock {
    std::vector<std::unique_ptr<HIRStmt>> stmts;
};

struct CoroCtx {
    const compiler::parse::FunctionDecl* fn { nullptr };
    const compiler::parse::TranslationUnit* tu { nullptr };
    HIRModule* module { nullptr };
    const std::unordered_map<std::string, std::string>* globalSymbols { nullptr };
    const ABIInfo* abi { nullptr };
    std::unordered_set<std::string>* emittedRtti { nullptr };
    const compiler::parse::StructDecl* promiseSd { nullptr };
    std::string entrySym;
    std::string resumeSym;
    std::string destroySym;
    uint64_t promisePadded { 8u };
    uint64_t promiseOff { 16u };
    uint64_t stateOff { 24u };
    uint64_t cursor { 32u };
    std::unordered_map<std::string, uint64_t> frameOffsets;
    std::vector<uint64_t> paramOffsets;
    LoweringState* rs { nullptr };
    uint32_t frameSlot { 0u };
    std::vector<CoroStateBlock> states;
    int64_t finalSuspendState { 1 };
};

struct CoroCallTarget {
    uint64_t objOff { 0u };
    std::string structName;
    std::string methodName;
    uint64_t aggDestOff { UINT64_MAX };
    uint32_t scalarDestLocal { UINT32_MAX };
};

struct CoroCallArgs {
    std::vector<std::unique_ptr<HIRExpr>> exprs;
    std::vector<SysVParamABI> abis;
};

struct CoroAwaitSpec {
    std::string awaiterStructName;
    uint64_t awaiterOff { 0u };
    compiler::parse::Type resultRichType;
    uint64_t resultSlotOff { UINT64_MAX };
};

enum class CoroSeqKind : uint8_t {
    Stmt,
    IfThenDone,
    IfElseDone,
    WhileDone,
    ForAfterInit,
    ForDone,
};

struct CoroSeqTask {
    CoroSeqKind kind { CoroSeqKind::Stmt };
    const compiler::parse::Stmt* stmt { nullptr };
    int64_t brkId { -1 };
    int64_t contId { -1 };
    int64_t idA { -1 };
    int64_t idB { -1 };
    int64_t idC { -1 };
};

struct StmtCtx {
    LoweringState* self { nullptr };
    const compiler::parse::TranslationUnit* tu { nullptr };
    HIRModule* module { nullptr };
    const std::unordered_map<std::string, std::string>* symbols { nullptr };
    HIRFunction* func { nullptr };
    const ABIInfo* abi { nullptr };
    std::vector<std::unordered_map<std::string, uint32_t>>* scopes { nullptr };
    std::unordered_map<std::string, std::string>* asmRegBindings { nullptr };
    std::vector<size_t>* loopScopeBase { nullptr };
    const compiler::parse::StructDecl* currentDtorStruct { nullptr };
    bool isConstevalFunc { false };
    const compiler::parse::FunctionDecl* activeFuncDecl { nullptr };
    uint32_t sretLocalSlot { 0u };
    bool hasSretLocal { false };
    std::unique_ptr<HIRExpr>* directStructDest { nullptr };
    bool* directStructConsumed { nullptr };
    std::unordered_map<std::string, std::string>* staticLocalSymbols { nullptr };
    std::unordered_map<std::string, uint32_t>* staticLocalDisambig { nullptr };
    bool* extendRangeForTemps { nullptr };
    std::vector<std::vector<LoweringState::ScopeDtorEntry>>* dtorScopes { nullptr };
};

struct StaticGlobalMeta {
    std::string varSym;
    std::string guardSym;
    std::string varComdat;
    std::string guardComdat;
    bool isTls { false };
    bool fnIsWeak { false };
    bool fnIsLocal { false };
    SectionKind bssSec { SectionKind::Bss };
    SectionKind dataSec { SectionKind::Data };
    SectionKind rodataSec { SectionKind::Rodata };
    uint64_t objSz { 1u };
    uint64_t objAlign { 1u };
    uint32_t disambig { 0u };
    const compiler::parse::StructDecl* staticSd { nullptr };
    bool needsDtor { false };
    bool needsVptrInit { false };
    bool hasDefaultCtor { false };
    bool hasNsdmi { false };
};

struct GlobalEmitSpec {
    std::string sym;
    SectionKind sec { SectionKind::Bss };
    uint64_t sz { 0u };
    uint64_t align { 1u };
    std::vector<uint8_t> bytes;
    std::string comdat;
    bool isWeak { false };
    bool isLocal { false };
};

struct StructDestPair {
    std::unique_ptr<HIRExpr> first;
    std::unique_ptr<HIRExpr> second;
    uint64_t objSz { 1u };
    bool savePrevDest { false };
};

struct BindingEmitSpec {
    std::string name;
    compiler::parse::Type elemType;
    compiler::parse::Type declType;
    compiler::parse::Type ptrType;
    uint32_t ptrSlot { 0u };
    uint64_t offBytes { 0u };
    bool isRefBind { false };
    bool trackDtor { false };
};

compiler::parse::Type makeVoidPtrType();

compiler::parse::Type makeStmtU64Type();

compiler::parse::Type makeU8Type();

compiler::parse::Type makeBoolType();

compiler::parse::Type makeI32Type();

compiler::parse::Type makeStmtI64Type();

compiler::parse::Type makeVoidType();

std::unique_ptr<HIRLocalRef> makeLocalRef(uint32_t slot, const compiler::parse::Type& type);

std::unique_ptr<HIRAddrOfLocalExpr> makeAddrOfLocal(uint32_t slot);

std::unique_ptr<HIRGlobalAddrExpr> makeGlobalAddr(const std::string& sym, bool isTls = false);

std::unique_ptr<HIRIntConst> makeStmtTypedIntConst(int64_t val, const compiler::parse::Type& type);

std::unique_ptr<HIRBoolConst> makeBoolConst(bool val);

std::unique_ptr<HIRBinaryExpr> makeBinary(compiler::parse::BinaryOp op, std::unique_ptr<HIRExpr> lhs,
    std::unique_ptr<HIRExpr> rhs, const compiler::parse::Type& type);

std::unique_ptr<HIRExpr> makePtrPlusOffset(
    std::unique_ptr<HIRExpr> base, uint64_t off, const compiler::parse::Type& ptrType);

std::unique_ptr<HIRLoadMemExpr> makeLoadMem(
    std::unique_ptr<HIRExpr> addr, const compiler::parse::Type& type, uint8_t sizeBytes, bool isSigned);

std::unique_ptr<HIRStoreMemExpr> makeStoreMem(
    std::unique_ptr<HIRExpr> addr, std::unique_ptr<HIRExpr> val, const compiler::parse::Type& type, uint8_t sizeBytes);

std::unique_ptr<HIRAssignExpr> makeAssignLocal(
    uint32_t slot, std::unique_ptr<HIRExpr> val, const compiler::parse::Type& type);

std::unique_ptr<HIRExprStmt> makeStmtExprStmt(std::unique_ptr<HIRExpr> expr);

std::unique_ptr<HIRCallExpr> makeCall(const std::string& sym, const compiler::parse::Type& retType);

std::unique_ptr<HIRVarDeclStmt> makeVarDecl(
    uint32_t slot, const compiler::parse::Type& type, std::unique_ptr<HIRExpr> init = nullptr);

std::unique_ptr<HIRBlockStmt> makeEmptyBlock();

SysVAggregateABI toAggABI(const SysVParamABI& param);

uint64_t allocCoroSlot(CoroCtx& ctx, uint64_t sz);

/** @brief Prepare coroutine frame storage. @satisfies REQ-CPP23-9.5.4-02-L05 */
void storeStructExprToFrame(CoroCtx& ctx, std::unique_ptr<HIRExpr> srcExpr, uint64_t dstOff, uint64_t byteSize,
    std::vector<std::unique_ptr<HIRStmt>>& out);
/** @brief Prepare coroutine frame storage. @satisfies REQ-CPP23-9.5.4-02-L05 */
void initCoroArrayVarDecl(CoroCtx& ctx, const compiler::parse::VarDeclStmt* vd, uint64_t slotOff, int64_t curId);
/** @brief Prepare coroutine frame storage. @satisfies REQ-CPP23-9.5.4-02-L05 */
void initCoroStructVarDecl(CoroCtx& ctx, const compiler::parse::VarDeclStmt* vd, uint64_t slotOff, int64_t curId);

int64_t newCoroState(CoroCtx& ctx);

std::string resolveCoroMethodSym(const CoroCtx& ctx, const std::string& structName, const std::string& methodName);

const compiler::parse::FunctionDecl* emitCoroMethodCall(
    CoroCtx& ctx, const CoroCallTarget& target, CoroCallArgs extra, std::vector<std::unique_ptr<HIRStmt>>& out);

void emitCoroHandleArg(CoroCtx& ctx, LoweringState& ls, const compiler::parse::FunctionDecl* suspDecl,
    CoroCallArgs& callArgs, std::vector<std::unique_ptr<HIRStmt>>& out);

void emitCoroSymTransferResume(
    CoroCtx& ctx, LoweringState& ls, uint64_t nextHandleOff, std::vector<std::unique_ptr<HIRStmt>>& out);

void emitCoroPromiseCall(CoroCtx& ctx, const std::string& methodName, const compiler::parse::Expr* argExpr,
    std::vector<std::unique_ptr<HIRStmt>>& out);

void emitCoroJumpState(CoroCtx& ctx, int64_t curId, int64_t targetId);

void buildCoroSeqIterative(CoroCtx& ctx, const compiler::parse::Stmt* rootStmt, int64_t& curId, bool& term);

HIRGlobal makeHIRGlobal(GlobalEmitSpec spec);

void pushStaticGlobal(HIRModule& module, const StaticGlobalMeta& meta, SectionKind sec, std::vector<uint8_t> initBytes);

bool isGuaranteedCopyElisionInit(const compiler::parse::VarDeclStmt* varDecl);

bool isStructValueType(const compiler::parse::Type& type);

bool isSingleSameStructBraceInit(const compiler::parse::VarDeclStmt* varDecl);

bool isSingleScalarBraceInit(const compiler::parse::VarDeclStmt* varDecl);

bool isEmptyStaticVarInit(const compiler::parse::VarDeclStmt* varDecl);

bool isDirectStaticInitExpr(const compiler::parse::VarDeclStmt* varDecl, bool emptyInit, bool needsVptrInit);

std::string lookupSymbolWithBase(const std::unordered_map<std::string, std::string>& symbols, const std::string& key);

void trackStructDestructor(StmtCtx& ctx, uint32_t slotIdx, const compiler::parse::Type& type, bool allowArray);

void emitZeroAndCopyString(StmtCtx& ctx, uint32_t slotIdx, const compiler::parse::Type& arrType,
    const compiler::parse::StringLiteralExpr* sl, std::vector<std::unique_ptr<HIRStmt>>& outStmts);

void emitPrvalueOrCopyToDest(StmtCtx& ctx, const compiler::parse::StructDecl* sd, const compiler::parse::Expr* valExpr,
    StructDestPair dsts, std::vector<std::unique_ptr<HIRStmt>>& outStmts);

void emitStructInitToDest(StmtCtx& ctx, const compiler::parse::StructDecl* sd, const compiler::parse::Expr* valExpr,
    StructDestPair dsts, std::vector<std::unique_ptr<HIRStmt>>& outStmts);

const compiler::parse::StructField* findStaticFieldByDesignator(
    const compiler::parse::StructDecl* sd, const compiler::parse::VarDeclStmt* varDecl, size_t idx, size_t& cursor);

std::unique_ptr<HIRStmt> lowerStaticLocalVarDecl(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl);

std::unique_ptr<HIRStmt> lowerVarDeclStmt(StmtCtx& ctx, const compiler::parse::VarDeclStmt* varDecl);

void emitSingleBinding(StmtCtx& ctx, const BindingEmitSpec& spec, std::vector<std::unique_ptr<HIRStmt>>& outStmts);

std::unique_ptr<HIRStmt> lowerRangeForStmtNode(StmtCtx& ctx, const compiler::parse::RangeForStmt* rf);

std::unique_ptr<HIRStmt> lowerStmtDispatch(StmtCtx& ctx, const compiler::parse::Stmt* stmt);

} // namespace detail
} // namespace compiler::hir

/// @endcond
