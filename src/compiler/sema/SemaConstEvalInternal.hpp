/**
 * @file SemaConstEvalInternal.hpp
 * @brief Internal shared declarations for split C++23 constexpr evaluator translation units.
 */
#pragma once

#include "compiler/sema/Sema.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace compiler::sema {

/// @cond INTERNAL

namespace detail {

void integerMetrics(const compiler::parse::Type& ty, bool& outUnsigned, uint8_t& outBits);
std::string canonicalTypeIdKey(const compiler::parse::Type& rawTy);
bool isGlobalOrNullPointer(const APValue& val, const std::vector<ConstEvalObject>& objects);
bool containsOnlyGlobalPointers(const APValue& rootVal, const std::vector<ConstEvalObject>& objects);
APValue buildScalarDefaultValue(const compiler::parse::Type& ty, bool zeroInit);
APValue buildDefaultObjectValue(const compiler::parse::Type& rawTy, bool zeroInit);
std::string memberLeafName(const std::string& memberName);
bool returnsReference(const compiler::parse::FunctionDecl* decl);
bool isAssignOp(compiler::parse::BinaryOp op);
bool mapCompoundToBaseOp(compiler::parse::BinaryOp op, compiler::parse::BinaryOp& outBaseOp);
bool mulOverflow64(int64_t lhs, int64_t rhs);
APValue evalUnsignedArith(
    compiler::parse::BinaryOp op, int64_t lhs, int64_t rhs, uint8_t bits, const compiler::parse::Type& resType);
bool evalSigned32Arith(
    compiler::parse::BinaryOp op, int64_t lhs, int64_t rhs, const compiler::parse::Type& resType, APValue& outValue);
template <typename NodeT> const NodeT* asConstNode(const compiler::parse::Expr* expr)
{
    return dynamic_cast<const NodeT*>(expr);
}
template <typename NodeT> NodeT* asMutNode(compiler::parse::Expr* expr)
{
    return dynamic_cast<NodeT*>(expr);
}
template <typename StmtT> const StmtT* asConstStmt(const compiler::parse::Stmt* stmt)
{
    return dynamic_cast<const StmtT*>(stmt);
}
bool signedAddOverflow64(int64_t lhs, int64_t rhs);
bool signedSubOverflow64(int64_t lhs, int64_t rhs);
bool evalSigned64Arith(
    compiler::parse::BinaryOp op, int64_t lhs, int64_t rhs, const compiler::parse::Type& resType, APValue& outValue);
bool checkedIntArith(
    compiler::parse::BinaryOp op, int64_t lhs, int64_t rhs, const compiler::parse::Type& resType, APValue& outValue);
bool sameArrayPointerPrefix(const APValue& lhs, const APValue& rhs);
bool apValueToDouble(const APValue& val, double& outDouble);
bool floatsEqual(double lf, double rf);
bool evalFloatCmp(compiler::parse::BinaryOp op, double lf, double rf, APValue& outValue);
/**
 * @brief Context describing operands and promoted type for integer binary operations.
 */
struct IntBinaryCtx {
    int64_t lv { 0 };
    int64_t rv { 0 };
    bool isUns { false };
    uint8_t opBits { 32 };
    uint8_t lhsBits { 32 };
    bool lhsUns { false };
    compiler::parse::Type opTy {};
};
APValue evalUnsignedDivMod(bool isDiv, const IntBinaryCtx& ctx);
bool evalIntDivMod(compiler::parse::BinaryOp op, const IntBinaryCtx& ctx, APValue& outValue);
bool evalIntShift(compiler::parse::BinaryOp op, const IntBinaryCtx& ctx, APValue& outValue);
int64_t compareOrderedInt(const IntBinaryCtx& ctx);
bool evalIntCmp(compiler::parse::BinaryOp op, const IntBinaryCtx& ctx, APValue& outValue);
bool evalPointerRel(compiler::parse::BinaryOp op, const APValue& lhs, const APValue& rhs, APValue& outValue);
bool isNullMemberPtrOperand(const APValue& val);
bool evalMemberPtrBinary(compiler::parse::BinaryOp op, const APValue& lhs, const APValue& rhs, APValue& outValue);
bool convertToPointer(const APValue& src, const compiler::parse::Type& target, APValue& out);
bool convertToMemberPointer(const APValue& src, const compiler::parse::Type& target, APValue& out);
bool convertToFloat(const APValue& src, const compiler::parse::Type& target, APValue& out);
bool convertToInt(const APValue& src, const compiler::parse::Type& target, APValue& out);
bool matchesVirtualSignature(
    const compiler::parse::FunctionDecl* candidate, const compiler::parse::FunctionDecl* baseMethod);
std::string buildQualifiedRefName(const compiler::parse::QualifiedRefExpr* qref);
bool evalIntLiteral(const compiler::parse::IntLiteralExpr* il, APValue& outValue);
bool extractBitCastRawBits(const compiler::parse::CastExpr* cast, const APValue& inner, uint64_t& outBits);
uint64_t unsignedScalarMask(uint64_t sizeBytes);
bool evalBitCast(const compiler::parse::CastExpr* cast, const APValue& inner, const compiler::parse::Type& targetT,
    APValue& outValue);
APValue makeLookupIntAPValue(int64_t val, const compiler::parse::Type& refType);
size_t findGotoTargetIndex(const compiler::parse::CompoundStmt* blk, const std::string& targetLabel);
bool argCountFitsMethod(const compiler::parse::FunctionDecl* method, size_t argCount);
compiler::parse::FunctionDecl* findSingleArgCtor(const compiler::parse::StructDecl* allocSd);

} // namespace detail

/**
 * @brief Stateful compile-time C++23 object-model interpreter executing expressions and statements.
 * @satisfies REQ-CPP23-7.7-01-L04
 */
class ConstEvalVM {
public:
    /**
     * @brief Execution control state across statements inside one function frame.
     * @satisfies REQ-CPP23-7.7-01-L04
     */
    enum class FlowState {
        Normal, ///< Sequential statement execution continues.
        Break, ///< Loop or switch break requested.
        Continue, ///< Loop iteration continue requested.
        Return, ///< Function return statement executed.
        Goto ///< Jump to named label inside current function requested.
    };
    /**
     * @brief Single activation frame for a constexpr function, constructor, or block call.
     * @satisfies REQ-CPP23-7.7-01-L04
     */
    struct EvalFrame {
        std::unordered_map<std::string, uint64_t> localObjects; ///< Local variable and by-value param object IDs.
        std::unordered_map<std::string, ConstEvalLValue>
            refBindings; ///< Reference parameter and reference variable targets.
        std::vector<std::vector<uint64_t>> scopeStack; ///< Local objects per active lexical scope.
        std::optional<ConstEvalLValue> thisLVal; ///< Bound receiver object when executing a method.
        std::string currentStructName; ///< Declaring class qualified name inside a method.
        uint32_t depth { 0 }; ///< Call nesting depth.
        std::string gotoTarget; ///< Active label name when flow is Goto.
    };
    /**
     * @brief Bundled arguments describing a constexpr variable initialisation request.
     * @satisfies REQ-CPP23-7.7-03-L02
     */
    struct VarInitRequest {
        const compiler::parse::Type* rawVarType; ///< Declared variable type pointer.
        compiler::parse::Expr* initialiser; ///< Optional single initialiser expression.
        const std::vector<compiler::parse::Expr*>* initValues; ///< Optional brace initialiser list.
        compiler::parse::FunctionDecl* ctorDecl; ///< Optional resolved constructor declaration.
        bool zeroInitDefault; ///< True to zero-initialise when no initialiser is given.

        /**
         * @brief Construct a VarInitRequest with explicit fields.
         * @param rt Declared variable type pointer.
         * @param init Optional single initialiser expression.
         * @param vals Optional brace initialiser list pointer.
         * @param ctor Optional resolved constructor declaration.
         * @param zeroDef True to zero-initialise default storage.
         */
        VarInitRequest(const compiler::parse::Type* rt, compiler::parse::Expr* init,
            const std::vector<compiler::parse::Expr*>* vals, compiler::parse::FunctionDecl* ctor, bool zeroDef)
            : rawVarType(rt)
            , initialiser(init)
            , initValues(vals)
            , ctorDecl(ctor)
            , zeroInitDefault(zeroDef)
        {
        }
    };
    /**
     * @brief Construct a ConstEvalVM bound to a Sema instance.
     * @param sema Owning semantic analyser.
     * @satisfies REQ-CPP23-7.7-01-L04
     */
    explicit ConstEvalVM(Sema& sema)
        : sema_(sema)
    {
        ConstEvalObject nullSlot;
        nullSlot.id      = 0;
        nullSlot.isAlive = false;
        objects_.push_back(std::move(nullSlot));
    }
    /**
     * @brief Evaluate a top-level constant expression and verify heap and pointer invariants.
     * @param expr Root expression AST node.
     * @param outValue Receives evaluated APValue on success.
     * @param env Optional scalar environment map from AST evaluator callers.
     * @return True if constant evaluation succeeds without undefined behaviour or leaks.
     * @satisfies REQ-CPP23-7.7-01-L04
     */
    bool evalTopLevel(
        compiler::parse::Expr* expr, APValue& outValue, const std::unordered_map<std::string, int64_t>* env);
    /**
     * @brief Evaluate initialisation of a constexpr or constinit variable.
     * @param req Variable initialisation descriptor.
     * @param outValue Receives evaluated APValue representing the initialised object.
     * @return True when initialisation completes without errors or leaked allocations.
     * @satisfies REQ-CPP23-7.7-03-L02
     */
    bool evalVarInit(const VarInitRequest& req, APValue& outValue);

private:
    struct AllocFlags {
        bool isHeap { false };
        bool isArr { false };
        bool isConst { false };
        bool isGlobal { false };
        uint32_t frameDepth { 0 };
    };
    struct PathCursor {
        APValue* cur { nullptr };
        APValue* parentStruct { nullptr };
    };
    struct CallArgs {
        compiler::parse::FunctionDecl* fn { nullptr };
        const ConstEvalLValue* thisLVal { nullptr };
        const std::vector<compiler::parse::Expr*>* argExprs { nullptr };
        ConstEvalLValue* outRetLVal { nullptr };

        CallArgs(compiler::parse::FunctionDecl* f, const ConstEvalLValue* self,
            const std::vector<compiler::parse::Expr*>* args, ConstEvalLValue* retLV)
            : fn(f)
            , thisLVal(self)
            , argExprs(args)
            , outRetLVal(retLV)
        {
        }
    };
    struct CallOutcome {
        APValue* outRet { nullptr };
        ConstEvalLValue* outRetLVal { nullptr };

        CallOutcome(APValue* ret, ConstEvalLValue* retLV)
            : outRet(ret)
            , outRetLVal(retLV)
        {
        }
    };
    struct StmtContext {
        APValue* outRet { nullptr };
        ConstEvalLValue* outRetLVal { nullptr };
        FlowState flow { FlowState::Normal };
        compiler::parse::Type expectedRet {};

        StmtContext(APValue* ret, ConstEvalLValue* retLV, const compiler::parse::Type& expRet)
            : outRet(ret)
            , outRetLVal(retLV)
            , expectedRet(expRet)
        {
        }
    };
    struct BaseWalkItem {
        std::string name;
        bool pathPublic { true };
        uint32_t depth { 0 };
    };
    struct ScopedSelfRestore {
        std::optional<ConstEvalLValue>& tRef;
        std::optional<ConstEvalLValue> savedT;
        std::string& sRef;
        std::string savedS;
        ScopedSelfRestore(
            std::optional<ConstEvalLValue>& tr, std::optional<ConstEvalLValue> st, std::string& sr, std::string ss)
            : tRef(tr)
            , savedT(std::move(st))
            , sRef(sr)
            , savedS(std::move(ss))
        {
        }
        ScopedSelfRestore(const ScopedSelfRestore&)            = delete;
        ScopedSelfRestore& operator=(const ScopedSelfRestore&) = delete;
        ScopedSelfRestore(ScopedSelfRestore&&)                 = delete;
        ScopedSelfRestore& operator=(ScopedSelfRestore&&)      = delete;
        ~ScopedSelfRestore()
        {
            tRef = savedT;
            sRef = savedS;
        }
    };
    struct ScopedConstructFlag {
        std::unordered_set<uint64_t>& set;
        uint64_t id;
        bool skip;
        ScopedConstructFlag(std::unordered_set<uint64_t>& s, uint64_t i, bool sk)
            : set(s)
            , id(i)
            , skip(sk)
        {
        }
        ScopedConstructFlag(const ScopedConstructFlag&)            = delete;
        ScopedConstructFlag& operator=(const ScopedConstructFlag&) = delete;
        ScopedConstructFlag(ScopedConstructFlag&&)                 = delete;
        ScopedConstructFlag& operator=(ScopedConstructFlag&&)      = delete;
        ~ScopedConstructFlag()
        {
            if (!skip) {
                set.erase(id);
            }
        }
    };
    struct ScopedCallDepth {
        uint32_t& depth;
        explicit ScopedCallDepth(uint32_t& d)
            : depth(d)
        {
        }
        ScopedCallDepth(const ScopedCallDepth&)            = delete;
        ScopedCallDepth& operator=(const ScopedCallDepth&) = delete;
        ScopedCallDepth(ScopedCallDepth&&)                 = delete;
        ScopedCallDepth& operator=(ScopedCallDepth&&)      = delete;
        ~ScopedCallDepth()
        {
            --depth;
        }
    };
    struct RestoreNs {
        std::vector<std::string>& active;
        const std::vector<std::string>& saved;
        RestoreNs(std::vector<std::string>& a, const std::vector<std::string>& s)
            : active(a)
            , saved(s)
        {
        }
        RestoreNs(const RestoreNs&)            = delete;
        RestoreNs& operator=(const RestoreNs&) = delete;
        RestoreNs(RestoreNs&&)                 = delete;
        RestoreNs& operator=(RestoreNs&&)      = delete;
        ~RestoreNs()
        {
            active = saved;
        }
    };
    static constexpr uint64_t kMaxSteps
        = compiler::diag::TranslationLimits::kMaxConstEvalSteps; ///< Instruction evaluation step limit.
    static constexpr uint32_t kMaxCallDepth
        = compiler::diag::TranslationLimits::kMaxConstEvalDepth; ///< Recursive constexpr call limit.
    bool tick()
    {
        return ++steps_ <= kMaxSteps;
    }
    void seedEnvironmentLocals(const std::unordered_map<std::string, int64_t>& env, EvalFrame& rootFrame);
    bool evalRefVarInit(
        const compiler::parse::Type& varType, compiler::parse::Expr* initialiser, EvalFrame& frame, APValue& outValue);
    bool evalArrayVarInit(
        const VarInitRequest& req, const compiler::parse::Type& varType, EvalFrame& frame, APValue& outValue);
    bool evalStructVarInitFromExpr(const VarInitRequest& req, const compiler::parse::StructDecl* sd, uint64_t oid,
        EvalFrame& frame, APValue& outValue);
    bool evalStructVarDefaultInit(const compiler::parse::Type& varType, const compiler::parse::StructDecl* sd,
        uint64_t oid, EvalFrame& frame, APValue& outValue);
    bool evalStructVarInitBody(const VarInitRequest& req, const compiler::parse::Type& varType, uint64_t oid,
        EvalFrame& frame, APValue& outValue);
    bool evalStructVarInit(
        const VarInitRequest& req, const compiler::parse::Type& varType, EvalFrame& frame, APValue& outValue);
    bool evalScalarVarInit(
        const VarInitRequest& req, const compiler::parse::Type& varType, EvalFrame& frame, APValue& outValue);
    static void rebindPrvalueSelfPointers(APValue& rootVal, uint64_t oldId, uint64_t newId);
    uint64_t allocateObject(APValue val, const compiler::parse::Type& declType, const AllocFlags& flags);
    const compiler::parse::StructDecl* findStruct(const std::string& name) const;
    compiler::parse::FunctionDecl* findDefaultCtor(const compiler::parse::StructDecl* sd) const;
    compiler::parse::Type peelArrayElementType(const compiler::parse::Type& ty) const;
    APValue initDefaultStructValue(const compiler::parse::Type& ty, bool zeroInit) const;
    APValue initDefaultValue(const compiler::parse::Type& rawTy, bool zeroInit) const;
    uint64_t materializeGlobalValue(const std::string& name, const APValue& val, const compiler::parse::Type& ty);
    void stampGlobalPointer(APValue& ptr) const;
    uint64_t rebindGlobalPointer(const APValue& ptr);
    void activateUnionField(APValue& cur, const std::string& fieldName) const;
    bool stepFieldPath(PathCursor& cursor, const std::string& fieldName, bool isWrite, bool isFinalStep) const;
    bool stepPathOnce(PathCursor& cursor, const SubobjectStep& step, bool isWrite, bool isFinal) const;
    bool isPathAccessPermitted(const ConstEvalObject& obj, const ConstEvalLValue& lval, bool isWrite) const;
    bool resolvePath(const ConstEvalLValue& lval, bool isWrite, APValue*& outPtr, APValue** outOwnerStruct = nullptr);
    bool readLValue(const ConstEvalLValue& lval, APValue& outValue);
    bool writeLValue(const ConstEvalLValue& lval, const APValue& value);
    bool convertNonScalarAPValue(const APValue& src, const compiler::parse::Type& target, APValue& out) const;
    bool convertAPValue(const APValue& src, const compiler::parse::Type& rawTarget, APValue& out) const;
    const APValue* findContainerForOffset(const APValue& basePtr, uint64_t targetOid) const;
    bool computeOffsetIndex(int64_t curIdx, int64_t delta, int64_t arrSize, uint64_t& outIdx) const;
    bool offsetPointer(const APValue& basePtr, int64_t delta, APValue& outPtr);
    bool visitBaseChildren(const BaseWalkItem& item, const std::string& targetBase,
        std::unordered_set<std::string>& visitedVirtual, std::vector<BaseWalkItem>& stack) const;
    bool isUnambiguousPublicBase(const std::string& derived, const std::string& base) const;
    bool tryConvertingCtorForField(const compiler::parse::StructField& f, EvalFrame& frame, APValue& outVal);
    bool evalFieldDefaultInit(const compiler::parse::StructField& f, EvalFrame& frame, APValue& outVal);
    bool applyStructMemberDefaults(
        const compiler::parse::StructDecl* sd, APValue& val, EvalFrame& frame, size_t startFieldIdx);
    bool applyDefaultMemberInits(const compiler::parse::Type& rawTy, APValue& val, EvalFrame& frame,
        size_t startFieldIdx = 0, const ConstEvalLValue* selfLVal = nullptr);
    bool applyUnionAggregateInit(const compiler::parse::StructDecl* sd,
        const std::vector<compiler::parse::Expr*>& elems, EvalFrame& frame, APValue& outStruct);
    bool initAggregateArrayField(const compiler::parse::StructField& field,
        const std::vector<compiler::parse::Expr*>& elems, size_t& elemIdx, EvalFrame& frame, APValue& outArr);
    bool initAggregateSingleField(
        const compiler::parse::StructField& field, compiler::parse::Expr* elem, EvalFrame& frame, APValue& outVal);
    bool applyAggregateInit(const compiler::parse::StructDecl* sd, const compiler::parse::Type& structType,
        const std::vector<compiler::parse::Expr*>& elems, EvalFrame& frame, APValue& outStruct);
    void enqueueBaseStructs(const compiler::parse::StructDecl* cur,
        std::vector<const compiler::parse::StructDecl*>& queue,
        std::unordered_set<const compiler::parse::StructDecl*>& visited) const;
    compiler::parse::FunctionDecl* resolveVirtualDispatch(
        compiler::parse::FunctionDecl* baseMethod, const std::string& dynamicClass) const;
    bool ensureAnalyzed(compiler::parse::FunctionDecl* fn);
    static bool isPrvalueExpr(const compiler::parse::Expr* expr);
    bool materializeTemp(compiler::parse::Expr* expr, EvalFrame& frame, ConstEvalLValue& outLVal);
    bool destroyScope(const std::vector<uint64_t>& objectIds, EvalFrame& frame);
    bool destroyObject(uint64_t oid, EvalFrame& frame);
    bool destroyArraySubobject(const ConstEvalLValue& targetLVal, size_t count, EvalFrame& frame);
    bool runSubobjectDestructor(
        const compiler::parse::StructDecl* sd, const ConstEvalLValue& targetLVal, EvalFrame& frame);
    bool destroyStructFields(
        const compiler::parse::StructDecl* sd, const ConstEvalLValue& targetLVal, EvalFrame& frame);
    bool destroySubobject(const ConstEvalLValue& targetLVal, EvalFrame& frame);
    bool verifyNoLeaks(const APValue& result) const;
    bool rebindRefAPValue(const APValue& refVal, ConstEvalLValue& outLVal);
    bool readRefAPValue(const APValue& refVal, APValue& outValue);
    bool resolveArrowBaseLValue(compiler::parse::Expr* baseExpr, EvalFrame& frame, ConstEvalLValue& outLV);
    bool resolveObjectOrTempLValue(
        compiler::parse::Expr* baseExpr, bool isArrow, EvalFrame& frame, ConstEvalLValue& outLV);
    bool evalDeclRefLValue(const compiler::parse::DeclRefExpr* ref, EvalFrame& frame, ConstEvalLValue& outLVal);
    bool evalConstOrGlobalDeclRefLValue(const compiler::parse::DeclRefExpr* ref, ConstEvalLValue& outLVal);
    bool evalQualifiedRefLValue(const compiler::parse::QualifiedRefExpr* qref, ConstEvalLValue& outLVal);
    bool evalDerefLValue(const compiler::parse::UnaryExpr* un, EvalFrame& frame, ConstEvalLValue& outLVal);
    bool evalMemberLValue(const compiler::parse::MemberExpr* mem, EvalFrame& frame, ConstEvalLValue& outLVal);
    bool evalOverloadedSubscriptLValue(
        const compiler::parse::SubscriptExpr* sub, EvalFrame& frame, ConstEvalLValue& outLVal);
    bool evalSubscriptLValue(const compiler::parse::SubscriptExpr* sub, EvalFrame& frame, ConstEvalLValue& outLVal);
    bool evalBinaryLValue(compiler::parse::BinaryExpr* bin, EvalFrame& frame, ConstEvalLValue& outLVal);
    bool evalTypeidLValue(const compiler::parse::TypeidExpr* ti, EvalFrame& frame, ConstEvalLValue& outLVal);
    bool evalDynamicCastLValue(const compiler::parse::DynamicCastExpr* dc, EvalFrame& frame, ConstEvalLValue& outLVal);
    bool evalCastLValue(const compiler::parse::CastExpr* cast, EvalFrame& frame, ConstEvalLValue& outLVal);
    bool tryEvalPrimaryLValue(
        const compiler::parse::Expr* expr, EvalFrame& frame, ConstEvalLValue& outLVal, bool& handled);
    bool evalCallLValue(compiler::parse::CallExpr* call, EvalFrame& frame, ConstEvalLValue& outLVal);
    bool tryEvalPostfixOrCastLValue(
        compiler::parse::Expr* expr, EvalFrame& frame, ConstEvalLValue& outLVal, bool& handled);
    bool evalLValue(compiler::parse::Expr* expr, EvalFrame& frame, ConstEvalLValue& outLVal);
    bool evalStringLiteral(const compiler::parse::StringLiteralExpr* sl, APValue& outValue);
    bool evalThisExpr(const compiler::parse::ThisExpr* expr, const EvalFrame& frame, APValue& outValue) const;
    bool evalDeclRefFromLocal(
        const compiler::parse::DeclRefExpr* ref, EvalFrame& frame, APValue& outValue, bool& handled);
    bool evalDeclRefExpr(const compiler::parse::DeclRefExpr* ref, EvalFrame& frame, APValue& outValue);
    bool evalDeclRefFromGlobals(const compiler::parse::DeclRefExpr* ref, APValue& outValue);
    bool findConstValueKey(const std::string& name, std::string& outKey) const;
    compiler::parse::FunctionDecl* resolveFuncDeclForConstEval(const compiler::parse::DeclRefExpr* ref) const;
    bool lookupNamedSymbol(const std::string& sym, const compiler::parse::Type& richType, APValue& outValue);
    bool evalQualifiedRefExpr(compiler::parse::QualifiedRefExpr* qref, APValue& outValue);
    bool evalSizeofExpr(const compiler::parse::SizeofExpr* sz, APValue& outValue) const;
    bool evalAlignofExpr(const compiler::parse::AlignofExpr* al, APValue& outValue) const;
    bool evalTypeTraitExpr(const compiler::parse::TypeTraitExpr* tt, APValue& outValue) const;
    bool stepOffsetofField(const compiler::parse::StructDecl*& curSd, const std::string& fieldName, bool hasNext,
        uint64_t& totalOff) const;
    bool evalOffsetofExpr(const compiler::parse::OffsetofExpr* off, APValue& outValue) const;
    bool canDynamicCastTo(
        uint64_t targetOid, const compiler::parse::Type& srcType, const compiler::parse::Type& targetT) const;
    bool evalDynamicCastExpr(compiler::parse::DynamicCastExpr* dc, EvalFrame& frame, APValue& outValue);
    bool isEligibleHeapByteCast(
        const compiler::parse::CastExpr* cast, const APValue& inner, const compiler::parse::Type& targetT) const;
    bool tryHeapByteArrayCast(const compiler::parse::CastExpr* cast, const APValue& inner,
        const compiler::parse::Type& targetT, APValue& outValue);
    static bool isDisallowedVoidPtrCast(
        const compiler::parse::CastExpr* cast, const APValue& inner, const compiler::parse::Type& targetT);
    bool evalCastExpr(const compiler::parse::CastExpr* cast, EvalFrame& frame, APValue& outValue);
    bool evalAddressOfExpr(const compiler::parse::UnaryExpr* un, EvalFrame& frame, APValue& outValue);
    static bool evalUnaryValueOp(
        compiler::parse::UnaryOp op, const APValue& opV, const compiler::parse::Type& richType, APValue& outValue);
    bool evalUnaryExpr(compiler::parse::UnaryExpr* un, EvalFrame& frame, APValue& outValue);
    bool evalIncDecExpr(const compiler::parse::IncDecExpr* inc, EvalFrame& frame, APValue& outValue);
    bool evalMemberExpr(compiler::parse::MemberExpr* mem, EvalFrame& frame, APValue& outValue);
    bool evalSubscriptExpr(compiler::parse::SubscriptExpr* sub, EvalFrame& frame, APValue& outValue);
    bool evalInitListExpr(const compiler::parse::InitListExpr* il, EvalFrame& frame, APValue& outValue);
    bool captureLambdaByRef(const std::string& capName, const EvalFrame& frame, APValue& outCap) const;
    bool evalLambdaExpr(const compiler::parse::LambdaExpr* lam, EvalFrame& frame, APValue& outValue);
    struct StructCtorTarget {
        const compiler::parse::StructDecl* sd;
        compiler::parse::FunctionDecl* ctorDecl;
        const compiler::parse::Type* allocT;

        StructCtorTarget(
            const compiler::parse::StructDecl* s, compiler::parse::FunctionDecl* c, const compiler::parse::Type* t)
            : sd(s)
            , ctorDecl(c)
            , allocT(t)
        {
        }
    };
    bool constructStructAt(const StructCtorTarget& target, const std::vector<compiler::parse::Expr*>& args,
        const ConstEvalLValue& targetLV, EvalFrame& frame);
    bool evalPlacementNew(
        const compiler::parse::NewExpr* ne, const compiler::parse::Type& allocT, EvalFrame& frame, APValue& outValue);
    bool evalNewArrayStructElem(
        const compiler::parse::Type& allocT, compiler::parse::Expr* initExpr, EvalFrame& frame, APValue& outItem);
    bool evalNewArrayDefaultElem(const compiler::parse::Type& allocT, bool doZero, EvalFrame& frame, APValue& outItem);
    struct NewArrayCtx {
        const compiler::parse::NewExpr* ne;
        const compiler::parse::Type* allocT;
        const std::vector<compiler::parse::Expr*>* initExprs;
        uint64_t count;

        NewArrayCtx(const compiler::parse::NewExpr* n, const compiler::parse::Type* t,
            const std::vector<compiler::parse::Expr*>* exprs, uint64_t cnt)
            : ne(n)
            , allocT(t)
            , initExprs(exprs)
            , count(cnt)
        {
        }
    };
    bool evalNewArrayElements(const NewArrayCtx& ctx, std::vector<APValue>& elems, EvalFrame& frame);
    bool evalNewArray(
        const compiler::parse::NewExpr* ne, const compiler::parse::Type& allocT, EvalFrame& frame, APValue& outValue);
    bool evalNewScalar(
        const compiler::parse::NewExpr* ne, const compiler::parse::Type& allocT, EvalFrame& frame, APValue& outValue);
    bool evalNewExpr(const compiler::parse::NewExpr* ne, EvalFrame& frame, APValue& outValue);
    bool isValidDeleteTarget(const APValue& ptrV, bool isArrayDelete) const;
    bool evalDeleteExpr(const compiler::parse::DeleteExpr* de, EvalFrame& frame, APValue& outValue);
    bool tryEvalLiteralOrRef(compiler::parse::Expr* expr, EvalFrame& frame, APValue& outValue, bool& handled);
    bool tryEvalTypeQueryExpr(const compiler::parse::Expr* expr, APValue& outValue, bool& handled) const;
    bool tryEvalMetaOrCast(compiler::parse::Expr* expr, EvalFrame& frame, APValue& outValue, bool& handled);
    bool tryEvalOpOrAggregate(compiler::parse::Expr* expr, EvalFrame& frame, APValue& outValue, bool& handled);
    bool tryEvalAllocOrCall(compiler::parse::Expr* expr, EvalFrame& frame, APValue& outValue, bool& handled);
    bool evalExpr(compiler::parse::Expr* expr, EvalFrame& frame, APValue& outValue);
    bool applyRewrittenCompare(const compiler::parse::BinaryExpr* bin, APValue& outValue);
    bool evalOverloadedBinary(const compiler::parse::BinaryExpr* bin, EvalFrame& frame, APValue& outValue);
    bool evalLogicalBinary(const compiler::parse::BinaryExpr* bin, EvalFrame& frame, APValue& outValue);
    bool evalCommaBinary(const compiler::parse::BinaryExpr* bin, EvalFrame& frame, APValue& outValue);
    bool evalAssignBinary(const compiler::parse::BinaryExpr* bin, EvalFrame& frame, APValue& outValue);
    bool evalBinaryExpr(compiler::parse::BinaryExpr* bin, EvalFrame& frame, APValue& outValue);
    bool evalPointerSub(const APValue& lhs, const APValue& rhs, APValue& outValue);
    bool compareTwoPointers(const APValue& lhs, const APValue& rhs);
    static bool isPointerNullValue(const APValue& ptr);
    bool evalPointerEq(compiler::parse::BinaryOp op, const APValue& lhs, const APValue& rhs, APValue& outValue);
    bool evalPointerBinary(compiler::parse::BinaryOp op, const APValue& lhs, const APValue& rhs, APValue& outValue);
    static bool isFloat32Result(const APValue& lhs, const APValue& rhs, const compiler::parse::Type& resType);
    static bool evalFloatBinary(compiler::parse::BinaryOp op, const APValue& lhs, const APValue& rhs,
        const compiler::parse::Type& resType, APValue& outValue);
    static compiler::parse::BaseTypeKind resolveIntOpBase(bool wide, bool isUns);
    static bool isAnyUnsigned64(const APValue& lhs, const APValue& rhs);
    static detail::IntBinaryCtx buildIntBinaryCtx(
        const APValue& lhs, const APValue& rhs, const compiler::parse::Type& resType);
    static bool evalIntBitwise(compiler::parse::BinaryOp op, const detail::IntBinaryCtx& ctx, APValue& outValue);
    static bool isAddSubMulOp(compiler::parse::BinaryOp op);
    static bool isBitwiseOp(compiler::parse::BinaryOp op);
    static bool evalIntBinary(compiler::parse::BinaryOp op, const APValue& lhs, const APValue& rhs,
        const compiler::parse::Type& resType, APValue& outValue);
    bool applyBinaryValues(compiler::parse::BinaryOp op, const APValue& lhs, const APValue& rhs,
        const compiler::parse::Type& rawResType, APValue& outValue);
    bool tryEvalSimpleBuiltin(const compiler::parse::CallExpr* call, EvalFrame& frame, APValue& outRet, bool& handled);
    static bool isSourceLocIntBuiltin(const std::string& name);
    static bool isSourceLocStrBuiltin(const std::string& name);
    bool tryEvalMetaBuiltin(const compiler::parse::CallExpr* call, EvalFrame& frame, APValue& outRet, bool& handled);
    bool evalPseudoDtorCall(const compiler::parse::CallExpr* call, EvalFrame& frame, APValue& outRet);
    bool evalOperatorNewCall(const compiler::parse::CallExpr* call, EvalFrame& frame, APValue& outRet);
    bool isValidOpDeleteTarget(const APValue& ptrV) const;
    bool evalOperatorDeleteCall(const compiler::parse::CallExpr* call, EvalFrame& frame, APValue& outRet);
    compiler::parse::FunctionDecl* lookupMemberPtrMethod(const APValue& mpVal, size_t argCount) const;
    bool evalPtrToMemberCall(const compiler::parse::CallExpr* call, const compiler::parse::BinaryExpr* bin,
        EvalFrame& frame, const CallOutcome& outcome);
    bool evalMemberMethodCall(const compiler::parse::CallExpr* call, const compiler::parse::MemberExpr* mem,
        EvalFrame& frame, const CallOutcome& outcome);
    compiler::parse::FunctionDecl* resolveDirectCallee(const compiler::parse::CallExpr* call, EvalFrame& frame);
    bool evalCtorCallExpr(
        const compiler::parse::CallExpr* call, compiler::parse::FunctionDecl* fn, EvalFrame& frame, APValue& outRet);
    bool tryEvalBuiltinOrAllocCall(
        const compiler::parse::CallExpr* call, EvalFrame& frame, APValue& outRet, bool& handled);
    bool evalSyntheticCtorCall(const compiler::parse::CallExpr* call, EvalFrame& frame, APValue& outRet, bool& handled);
    bool tryEvalCalleeExprCall(
        const compiler::parse::CallExpr* call, EvalFrame& frame, const CallOutcome& outcome, bool& handled);
    bool evalCallExprNode(compiler::parse::CallExpr* call, EvalFrame& frame, const CallOutcome& outcome);
    bool evalDefaultedCtor(const compiler::parse::StructDecl* sd, const ConstEvalLValue& dstLVal,
        const std::vector<compiler::parse::Expr*>& argExprs, EvalFrame& callerFrame);
    bool bindFunctionParams(const compiler::parse::FunctionDecl* fn,
        const std::vector<compiler::parse::Expr*>& argExprs, EvalFrame& callerFrame, EvalFrame& calleeFrame);
    const compiler::parse::StructDecl* findBaseMatch(
        const compiler::parse::StructDecl* sd, const std::string& memberName) const;
    compiler::parse::FunctionDecl* findCtorByArgCount(const std::string& qualName, size_t argCount) const;
    static std::vector<compiler::parse::Expr*> memberInitArgs(const compiler::parse::MemberInit& mi);
    bool initStructFieldMember(const compiler::parse::Type& fldType, const compiler::parse::MemberInit& mi,
        const ConstEvalLValue& memLV, EvalFrame& ctorFrame, bool& handled);
    static compiler::parse::Type lookupStructFieldType(
        const compiler::parse::StructDecl* sd, const std::string& fieldName);
    bool initCtorRefField(const compiler::parse::Type& fldType, compiler::parse::Expr* refExpr,
        const ConstEvalLValue& memLV, EvalFrame& ctorFrame);
    static compiler::parse::Expr* firstMemberInitExpr(const compiler::parse::MemberInit& mi);
    bool initCtorFieldValue(const compiler::parse::Type& fldType, const compiler::parse::MemberInit& mi,
        const ConstEvalLValue& memLV, EvalFrame& ctorFrame);
    bool initOneCtorMember(const compiler::parse::StructDecl* sd, const compiler::parse::MemberInit& mi,
        const ConstEvalLValue& dstLVal, EvalFrame& ctorFrame, std::unordered_set<std::string>& initializedMembers);
    bool initCtorMembers(const compiler::parse::FunctionDecl* ctor, const compiler::parse::StructDecl* sd,
        const ConstEvalLValue& dstLVal, EvalFrame& ctorFrame, bool isBaseSubobject);
    bool canExecuteCtor(compiler::parse::FunctionDecl* ctor, const ConstEvalLValue& dstLVal, size_t argCount);
    void stampDynamicStructName(const ConstEvalLValue& dstLVal, const compiler::parse::StructDecl* sd);
    bool evalCtor(compiler::parse::FunctionDecl* ctor, const ConstEvalLValue& dstLVal,
        const std::vector<compiler::parse::Expr*>& argExprs, EvalFrame& callerFrame, bool isBaseSubobject);
    bool evalDefaultedCopyAssign(const CallArgs& req, EvalFrame& callerFrame, APValue& outRet);
    bool canExecuteCall(compiler::parse::FunctionDecl* fn, size_t argCount);
    static bool finalizeCallReturn(const compiler::parse::Type& retType, FlowState flow, APValue& outRet);
    bool evalCall(const CallArgs& req, EvalFrame& callerFrame, APValue& outRet);
    bool popAndDestroyScope(EvalFrame& frame);
    bool evalCompoundStmt(const compiler::parse::CompoundStmt* blk, EvalFrame& frame, StmtContext& ctx);
    bool evalVarDeclStructFromInit(
        const compiler::parse::VarDeclStmt* vd, const ConstEvalLValue& objLV, uint64_t oid, EvalFrame& frame);
    bool evalVarDeclStructDefault(const compiler::parse::StructDecl* sd, const compiler::parse::Type& declT,
        const ConstEvalLValue& objLV, uint64_t oid, EvalFrame& frame);
    bool evalVarDeclStructInit(
        const compiler::parse::VarDeclStmt* vd, const compiler::parse::Type& declT, uint64_t oid, EvalFrame& frame);
    bool evalVarDeclArrayInit(
        const compiler::parse::VarDeclStmt* vd, const compiler::parse::Type& declT, EvalFrame& frame);
    bool evalVarDeclLocalStruct(const compiler::parse::VarDeclStmt* vd, const compiler::parse::Type& declT,
        const AllocFlags& flags, EvalFrame& frame);
    bool evalVarDeclLocalScalar(const compiler::parse::VarDeclStmt* vd, const compiler::parse::Type& declT,
        const AllocFlags& flags, EvalFrame& frame);
    bool evalVarDeclStmt(const compiler::parse::VarDeclStmt* vd, EvalFrame& frame);
    bool evalReturnStmt(const compiler::parse::ReturnStmt* rs, EvalFrame& frame, StmtContext& ctx);
    bool evalExprStmt(const compiler::parse::ExprStmt* es, EvalFrame& frame);
    bool evalIfStmt(const compiler::parse::IfStmt* ifs, EvalFrame& frame, StmtContext& ctx);
    bool evalWhileStmt(const compiler::parse::WhileStmt* ws, EvalFrame& frame, StmtContext& ctx);
    bool evalDoWhileStmt(const compiler::parse::DoWhileStmt* dws, EvalFrame& frame, StmtContext& ctx);
    bool checkOptionalCondition(compiler::parse::Expr* cond, EvalFrame& frame, bool& outTrue);
    bool stepForIteration(const compiler::parse::ForStmt* fs, EvalFrame& frame, StmtContext& ctx, bool& outDone);
    bool evalForStmt(const compiler::parse::ForStmt* fs, EvalFrame& frame, StmtContext& ctx);
    bool callRangeMethod(const std::string& sym, const ConstEvalLValue& rangeLV, EvalFrame& frame, APValue& outVal);
    bool resolveCustomRangeBounds(const compiler::parse::RangeForStmt* rfs, const ConstEvalLValue& rangeLV,
        EvalFrame& frame, APValue& beginPtr, APValue& endPtr);
    bool resolveRangeBounds(
        const compiler::parse::RangeForStmt* rfs, EvalFrame& frame, APValue& beginPtr, APValue& endPtr);
    bool evalRangeForIteration(
        const compiler::parse::RangeForStmt* rfs, const APValue& curPtr, EvalFrame& frame, StmtContext& ctx);
    bool evalRangeForStmt(const compiler::parse::RangeForStmt* rfs, EvalFrame& frame, StmtContext& ctx);
    bool evalSwitchBody(const compiler::parse::SwitchStmt* sw, int64_t condInt, EvalFrame& frame, StmtContext& ctx);
    bool evalSwitchStmt(const compiler::parse::SwitchStmt* sw, EvalFrame& frame, StmtContext& ctx);
    bool evalStructuredBindingStmt(const compiler::parse::StructuredBindingStmt* sb, EvalFrame& frame);
    bool tryEvalDeclOrSimpleStmt(const compiler::parse::Stmt* stmt, EvalFrame& frame, StmtContext& ctx, bool& handled);
    bool tryEvalLoopStmt(const compiler::parse::Stmt* stmt, EvalFrame& frame, StmtContext& ctx, bool& handled);
    bool tryEvalControlStmt(const compiler::parse::Stmt* stmt, EvalFrame& frame, StmtContext& ctx, bool& handled);
    bool evalStmt(const compiler::parse::Stmt* stmt, EvalFrame& frame, StmtContext& ctx);

    Sema& sema_; ///< Owning semantic analyser context.
    std::vector<ConstEvalObject> objects_; ///< Allocated object table indexed by non-zero object ID.
    uint64_t steps_ { 0 }; ///< Total interpreter steps consumed during this run.
    uint32_t callDepth_ { 0 }; ///< Current constexpr function/ctor call nesting depth.
    std::unordered_set<uint64_t> constructingIds_; ///< Objects inside active constructor execution.
    std::unordered_map<std::string, uint64_t> globalObjectIds_; ///< Materialized global object cache.
    std::unordered_map<std::string, uint64_t> stringLiteralIds_; ///< Materialized string literal cache.
};

/// @endcond

} // namespace compiler::sema
