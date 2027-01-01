/**
 * @file SemaTemplateDeductInternal.hpp
 * @brief Internal shared declarations for split C++23 template deduction translation units.
 */
#pragma once

#include "SemaTemplateInternal.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <memory>
#include <optional>
#include <sstream>
#include <type_traits>
#include <unordered_set>
#include <utility>

namespace compiler::sema {

/// @cond INTERNAL

struct SemaDeductTag { };

template <typename Tag> struct SemaAccess;

template <> struct SemaAccess<SemaDeductTag> {
    using Sig = Sema::FunctionSignature;

    static auto& templates(Sema& s)
    {
        return s.templates_;
    }
    static auto& indexedFuncTemplateCount(Sema& s)
    {
        return s.indexedFuncTemplateCount_;
    }
    static auto& funcTemplatesByName(Sema& s)
    {
        return s.funcTemplatesByName_;
    }
    static auto& tu(Sema& s)
    {
        return s.tu_;
    }
    static auto& activeNamespaces(Sema& s)
    {
        return s.activeNamespaces_;
    }
    static auto& activeStruct(Sema& s)
    {
        return s.activeStruct_;
    }
    static const auto& activeFuncDecl(const Sema& s)
    {
        return s.activeFuncDecl_;
    }
    static const auto& blockUsings(const Sema& s)
    {
        return s.blockUsings_;
    }
    static const auto& scopeGraph(const Sema& s)
    {
        return s.scopeGraph_;
    }
    static auto& structs(Sema& s)
    {
        return s.structs_;
    }
    static auto& diagnostics(Sema& s)
    {
        return s.diagnostics_;
    }
    static auto& scopes(Sema& s)
    {
        return s.scopes_;
    }
    static auto& overloads(Sema& s)
    {
        return s.overloads_;
    }
    static auto& functions(Sema& s)
    {
        return s.functions_;
    }
    static compiler::parse::Type resolveType(
        Sema& s, const compiler::parse::Type& t, const std::vector<std::string>& ns)
    {
        return s.resolveType(t, ns);
    }
    static bool lookupConstant(const Sema& s, const std::string& name, int64_t& out)
    {
        return s.lookupConstant(name, out);
    }
    static bool evalConstExpr(
        Sema& s, compiler::parse::Expr* expr, int64_t& out, const std::unordered_map<std::string, int64_t>* vals)
    {
        return s.evalConstExpr(expr, out, vals);
    }
    static bool analyzeExpr(Sema& s, compiler::parse::Expr* expr)
    {
        return s.analyzeExpr(expr);
    }
    static ImplicitConversionSequence buildICS(Sema& s, compiler::parse::Expr* argExpr,
        const compiler::parse::Type& argType, const compiler::parse::Type& paramType)
    {
        return s.buildICS(argExpr, argType, paramType, true, false, true);
    }
    static bool satisfiesConstraint(Sema& s, const compiler::parse::Expr* constraint,
        const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings)
    {
        return s.satisfiesConstraint(constraint, typeBindings, valBindings);
    }
    static bool subsumesConstraint(const Sema& s, const compiler::parse::Expr* lhs, const compiler::parse::Expr* rhs)
    {
        return s.subsumesConstraint(lhs, rhs);
    }
    static void layoutStruct(Sema& s, compiler::parse::StructDecl* sd)
    {
        (void)s.layoutStruct(sd);
    }
    static std::string instantiateStructTemplate(Sema& s, const std::string& name,
        const std::vector<compiler::parse::Type>& args, const std::vector<std::string>& ns)
    {
        return s.instantiateStructTemplate(name, args, ns);
    }
    static int rankConversion(Sema& s, const compiler::parse::Type& from, const compiler::parse::Type& to)
    {
        return s.rankConversion(from, to);
    }
};

namespace detail {

using TypeMap = std::unordered_map<std::string, compiler::parse::Type>;
using ValMap  = std::unordered_map<std::string, int64_t>;
using NameSet = std::unordered_set<std::string>;
// ---------- Iterative matchPatternType helpers ----------

using PatternPair = std::pair<compiler::parse::Type, compiler::parse::Type>;

// ---------- Iterative substituteType engine ----------

struct SubstEnv {
    std::shared_ptr<const TypeMap> typeBindings;
    const detail::PackBindings* packs { nullptr };
    const ValMap* valBindings { nullptr };
    compiler::parse::TranslationUnit* owner { nullptr };

    SubstEnv() = default;
    SubstEnv(std::shared_ptr<const TypeMap> tb, const detail::PackBindings* p, const ValMap* vb,
        compiler::parse::TranslationUnit* tuOwner)
        : typeBindings(std::move(tb))
        , packs(p)
        , valBindings(vb)
        , owner(tuOwner)
    {
    }
};
struct PendingTypeArg {
    compiler::parse::Type pattern;
    std::shared_ptr<const TypeMap> envTypes;
    bool keepPackExpansion { false };
};
struct QualSubstFrame {
    compiler::parse::QualType qt;
    compiler::parse::TypeNode node;
    std::vector<compiler::parse::QualType> children;
    size_t nextChild { 0u };
    bool expanded { false };
    compiler::parse::QualType result;
    bool changed { false };
};
struct TypeSubstFrame {
    compiler::parse::Type src;
    compiler::parse::Type out;
    SubstEnv env;
    bool hadArgs { false };
    bool isQualMode { false };
    bool qualPending { false };
    std::vector<PendingTypeArg> pendingArgs;
    size_t nextArg { 0u };
    std::vector<compiler::parse::Type> expandedArgs;
    QualSubstFrame qualFrame;
    std::vector<compiler::parse::QualType> qualResults;
    std::vector<bool> qualChanged;
};
struct MatchCtx {
    const std::vector<compiler::parse::TemplateParam>& params;
    TypeMap& outBindings;
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs { nullptr };
    const compiler::parse::TypeSystem* typeSystem { nullptr };
    detail::PackBindings* outPacks { nullptr };

    MatchCtx(const std::vector<compiler::parse::TemplateParam>& p, TypeMap& bindings,
        const std::unordered_map<std::string, compiler::parse::StructDecl*>* s, const compiler::parse::TypeSystem* ts,
        detail::PackBindings* packs = nullptr)
        : params(p)
        , outBindings(bindings)
        , structs(s)
        , typeSystem(ts)
        , outPacks(packs)
    {
    }
};
struct CloneEnv {
    TypeMap typeBindings;
    ValMap valBindings;
    bool hasPacks { false };
    detail::PackBindings packs;

    const detail::PackBindings* packPtr() const
    {
        return hasPacks ? &packs : nullptr;
    }
};
struct CloneWork {
    std::shared_ptr<const CloneEnv> env;
    const compiler::parse::Expr* srcExpr { nullptr };
    compiler::parse::Expr** dstExpr { nullptr };
    const compiler::parse::Stmt* srcStmt { nullptr };
    compiler::parse::Stmt** dstStmt { nullptr };
    compiler::parse::CompoundStmt** dstCompound { nullptr };
};
struct CloneState {
    compiler::parse::TranslationUnit* owner { nullptr };
    std::vector<CloneWork> worklist;
};
struct PlannedExpr {
    const compiler::parse::Expr* src { nullptr };
    std::shared_ptr<const CloneEnv> env;
};
struct DeductionItem {
    compiler::parse::Type pt;
    compiler::parse::Type argType;
    bool isLValueArg { false };
    bool inTemplateArgList { false };
};
struct TemplateLookupTables {
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs { nullptr };
    const std::vector<compiler::parse::TemplateDecl*>* allTemplates { nullptr };

    TemplateLookupTables(const std::unordered_map<std::string, compiler::parse::StructDecl*>* s,
        const std::vector<compiler::parse::TemplateDecl*>* at)
        : structs(s)
        , allTemplates(at)
    {
    }
};
struct DeductionCtx {
    const std::vector<compiler::parse::TemplateParam>& fnParams;
    const NameSet& typeParamNames;
    const NameSet& tpNames;
    TypeMap& deducedMap;
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs { nullptr };
    const std::vector<compiler::parse::TemplateDecl*>* allTemplates { nullptr };

    DeductionCtx(const std::vector<compiler::parse::TemplateParam>& fp, const NameSet& tpn, const NameSet& tn,
        TypeMap& dm, const TemplateLookupTables& tables)
        : fnParams(fp)
        , typeParamNames(tpn)
        , tpNames(tn)
        , deducedMap(dm)
        , structs(tables.structs)
        , allTemplates(tables.allTemplates)
    {
    }
};
// ---------- Function template deduction helpers ----------

struct CallArgPack {
    const std::vector<compiler::parse::Type>& explicitArgs;
    const std::vector<compiler::parse::Type>& argTypes;
    const std::vector<bool>& argLValues;
    const std::vector<bool>* argIsInitList { nullptr };

    CallArgPack(const std::vector<compiler::parse::Type>& expArgs, const std::vector<compiler::parse::Type>& aTypes,
        const std::vector<bool>& aLVals, const std::vector<bool>* aInitList = nullptr)
        : explicitArgs(expArgs)
        , argTypes(aTypes)
        , argLValues(aLVals)
        , argIsInitList(aInitList)
    {
    }
};
struct FnDeductionArgs {
    const compiler::parse::TemplateDecl* td { nullptr };
    const std::vector<compiler::parse::Type>& explicitArgs;
    const std::vector<compiler::parse::Type>& argTypes;
    const std::vector<bool>& argLValues;
    const std::vector<bool>* argIsInitList { nullptr };
    std::vector<compiler::parse::Type>& outTemplateArgs;
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs { nullptr };
    const std::vector<compiler::parse::TemplateDecl*>* allTemplates { nullptr };

    FnDeductionArgs(const compiler::parse::TemplateDecl* tmpl, const CallArgPack& callPack,
        std::vector<compiler::parse::Type>& outArgs, const TemplateLookupTables& tables)
        : td(tmpl)
        , explicitArgs(callPack.explicitArgs)
        , argTypes(callPack.argTypes)
        , argLValues(callPack.argLValues)
        , argIsInitList(callPack.argIsInitList)
        , outTemplateArgs(outArgs)
        , structs(tables.structs)
        , allTemplates(tables.allTemplates)
    {
    }
};
// ---------- Sema::resolveFunctionTemplateCall helpers ----------

struct ViableTmpl {
    compiler::parse::TemplateDecl* td { nullptr };
    std::vector<compiler::parse::Type> args;
    bool isVariadicPack { false };
};
struct CandidateQuery {
    const std::vector<compiler::parse::Type>& resolvedExplicit;
    const std::vector<compiler::parse::Expr*>& callArgs;
    const std::string& activeStructMember;
    bool enforcePhase1 { false };
    const NameSet& adlNamespaces;
};
struct GuideQuery {
    const std::string& tmplName;
    const compiler::parse::TemplateDecl* primary { nullptr };
    const std::vector<compiler::parse::Type>& argTypes;
    const std::vector<bool>& argLVals;
    const std::vector<std::string>& scopeNamespaces;
};
struct ResolvedCallOut {
    std::string& lookupName;
    std::vector<compiler::parse::FunctionDecl*>& outInstDecls;
    bool& outAmbiguous;

    ResolvedCallOut(std::string& name, std::vector<compiler::parse::FunctionDecl*>& instDecls, bool& ambiguous)
        : lookupName(name)
        , outInstDecls(instDecls)
        , outAmbiguous(ambiguous)
    {
    }
};

void appendBaseTypeKey(const compiler::parse::Type& t, std::string& s, const compiler::parse::TypeSystem* ts = nullptr);
compiler::parse::QualType unwrapToCanonicalBase(const compiler::parse::TypeSystem& ts, compiler::parse::QualType qt);
void appendCanonicalFunctionKey(
    const compiler::parse::TypeSystem& ts, const compiler::parse::TypeNode& fn, std::string& s);
void appendCanonicalMemberPtrKey(const compiler::parse::TypeSystem& ts, const compiler::parse::Type& t,
    const compiler::parse::TypeNode& mp, std::string& s);
void appendTypeSuffixKey(const compiler::parse::Type& t, std::string& s);
bool parseU64Exact(std::string_view sv, uint64_t& out);
bool parseI64Exact(std::string_view sv, int64_t& out);
bool lookupPackSize(const std::string& packName, const detail::PackBindings& packs, size_t& outSize);
bool lookupTypeOrValPackLen(const compiler::parse::Type& t, const detail::PackBindings& packs, size_t& outPackLen);
bool isStructOrTemplateParam(const compiler::parse::Type& t);
bool trySubstituteSimpleType(const compiler::parse::Type& t, const SubstEnv& env, compiler::parse::Type& outResult);
void buildPendingTypeArgs(const std::vector<compiler::parse::Type>& patternArgs, const SubstEnv& env,
    std::vector<PendingTypeArg>& outPending);
TypeSubstFrame makeTypeFrame(const compiler::parse::Type& src, const SubstEnv& env);
void stepQualFrame(std::vector<TypeSubstFrame>& stack);
void stepTypeFrame(std::vector<TypeSubstFrame>& stack, compiler::parse::Type& rootOut);
bool stepMatchUnboundedArray(const PatternPair& item, std::vector<PatternPair>& work);
bool stepMatchBoundedArray(const PatternPair& item, const MatchCtx& ctx, std::vector<PatternPair>& work);
bool stepMatchMemberPointer(const PatternPair& item, const MatchCtx& ctx, std::vector<PatternPair>& work);
bool stepMatchTemplateParam(const PatternPair& item, const MatchCtx& ctx);
bool stepMatchTemplateSpec(const PatternPair& item, size_t tpIdx, const MatchCtx& ctx, std::vector<PatternPair>& work);
bool checkPackLengthOnNodeDirect(
    const compiler::parse::Expr* expr, const detail::PackBindings& packs, size_t& outPackLen, bool& outHandled);
bool checkPackLengthTypeExprChildren(const compiler::parse::Expr* expr, const detail::PackBindings& packs,
    size_t& outPackLen, std::vector<const compiler::parse::Expr*>& work, bool& outHandled);
void pushPackExprChildren(const compiler::parse::Expr* expr, std::vector<const compiler::parse::Expr*>& work);
compiler::parse::Expr* keepExpr(compiler::parse::TranslationUnit* owner, std::unique_ptr<compiler::parse::Expr> ptr);
compiler::parse::Stmt* keepStmt(compiler::parse::TranslationUnit* owner, std::unique_ptr<compiler::parse::Stmt> ptr);
compiler::parse::Expr* makeFloatLiteralFromNttp(
    const std::string& sym, compiler::diag::SourceLocation loc, compiler::parse::TranslationUnit* owner);
compiler::parse::Expr* parseNttpExpr(
    const std::string& sym, compiler::diag::SourceLocation loc, compiler::parse::TranslationUnit* owner);
std::shared_ptr<const CloneEnv> makeCloneEnv(const TypeMap& types, const ValMap& vals, const detail::PackBindings* p);
std::shared_ptr<const CloneEnv> makePackElementEnv(size_t k, size_t packLen, const CloneEnv& base);
void enqueueExpr(CloneState& state, const std::shared_ptr<const CloneEnv>& env, const compiler::parse::Expr* src,
    compiler::parse::Expr*& dst);
void enqueueStmt(CloneState& state, const std::shared_ptr<const CloneEnv>& env, const compiler::parse::Stmt* src,
    compiler::parse::Stmt*& dst);
void enqueueCompoundStmt(CloneState& state, const std::shared_ptr<const CloneEnv>& env,
    const compiler::parse::Stmt* src, compiler::parse::CompoundStmt*& dst);
std::vector<PlannedExpr> planExpandedExprList(
    const std::vector<compiler::parse::Expr*>& exprs, const std::shared_ptr<const CloneEnv>& env);
void enqueueExpandedExprList(CloneState& state, const std::shared_ptr<const CloneEnv>& env,
    const std::vector<compiler::parse::Expr*>& exprs, std::vector<compiler::parse::Expr*>& outVec);
void enqueueFoldExpr(CloneState& state, const std::shared_ptr<const CloneEnv>& env, const compiler::parse::FoldExpr* fe,
    compiler::parse::Expr*& dst);
bool tryCloneLiteralOrThisExpr(
    const compiler::parse::Expr* expr, compiler::parse::TranslationUnit* owner, compiler::parse::Expr** dst);
bool tryCloneDeclOrQualRefExpr(CloneState& state, const CloneWork& item);
bool tryCloneSimpleUnaryOrBinaryExpr(CloneState& state, const CloneWork& item);
bool tryCloneTypeCastOrSizeofExpr(CloneState& state, const CloneWork& item);
bool tryCloneTypeQueryOrVaExpr(CloneState& state, const CloneWork& item);
void cloneCallExpr(CloneState& state, const CloneWork& item, const compiler::parse::CallExpr* call);
void runCloneWorklist(CloneState& state);
bool stepDeduceTemplateId(DeductionItem item, const DeductionCtx& ctx, std::vector<DeductionItem>& work);
bool stepDeduceLeafParam(DeductionItem& item, const DeductionCtx& ctx);
bool deduceNonVariadicFnTemplate(const FnDeductionArgs& req, const NameSet& typeParamNames, const NameSet& tpNames);
bool deduceVariadicFnTemplate(const FnDeductionArgs& req);
int scoreSpecializationTie(const compiler::parse::FunctionDecl* lhsFn, const compiler::parse::FunctionDecl* rhsFn);
bool partialSpecMatchesOther(const compiler::parse::TemplateDecl* src, const compiler::parse::TemplateDecl* dst,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs, size_t count, bool bindPacks);
bool stepNoexceptExpr(const compiler::parse::Expr* expr, std::vector<const compiler::parse::Expr*>& work);
bool checkDirectDependentExpr(const compiler::parse::Expr* expr, const NameSet& tparams, bool& outHandled);
bool stepDependentChildExpr(
    const compiler::parse::Expr* expr, const NameSet& tparams, std::vector<const compiler::parse::Expr*>& work);
void indexFunctionTemplates(Sema& sema);
std::vector<compiler::parse::Type> resolveExplicitArgs(
    Sema& sema, const std::vector<compiler::parse::Type>& explicitArgs);
void addUniqueName(std::vector<std::string>& names, const std::string& cand);
std::vector<std::string> buildTemplateSearchNames(Sema& sema, const std::string& lookupName,
    const std::vector<compiler::parse::Expr*>& callArgs, std::string& outActiveStructMember);
NameSet collectPhase1AdlNamespaces(const Sema& sema, const std::string& lookupName,
    const std::vector<compiler::parse::Expr*>& callArgs, bool& outEnforce);
bool passesPhase1Visibility(const Sema& sema, const compiler::parse::TemplateDecl* td,
    const std::vector<compiler::parse::TemplateDecl*>& bucket, const NameSet& adlNamespaces);
std::vector<ViableTmpl> collectRawTemplateCandidates(
    Sema& sema, const std::vector<std::string>& searchNames, const CandidateQuery& query);
std::vector<ViableTmpl> filterViableCandidatesBySfinae(Sema& sema, std::vector<ViableTmpl>& rawCands,
    const std::vector<compiler::parse::Expr*>& callArgs, bool& outHadConstraintFailure,
    compiler::diag::SourceLocation& outFailLoc);
void preferDefinedOverForwardDecls(std::vector<ViableTmpl>& viable);
void preferNonVariadicTemplates(std::vector<ViableTmpl>& viable);
std::vector<size_t> selectSurvivingByPartialOrder(Sema& sema, const std::vector<ViableTmpl>& viable);
compiler::parse::FunctionDecl* instantiateSurvivingCandidate(Sema& sema, const ViableTmpl& win);
std::vector<std::string> buildClassNameCandidates(
    const Sema& sema, const std::string& tmplName, const std::vector<std::string>& scopeNamespaces);
compiler::parse::TemplateDecl* findClassOrAliasTemplate(
    Sema& sema, const std::vector<std::string>& nameCandidates, bool wantAlias);
bool verifyAliasChainConstraints(
    Sema& sema, const std::vector<compiler::parse::TemplateDecl*>& aliasStack, const std::string& baseInst);
std::string tryDeduceExplicitGuides(Sema& sema, const GuideQuery& query);
std::string tryDeduceImplicitCtorsOrAggregate(Sema& sema, const GuideQuery& query);
void collectArgTypesAndValueCategories(const std::vector<compiler::parse::Expr*>& exprs,
    std::vector<compiler::parse::Type>& outTypes, std::vector<bool>& outLVals);
bool stepOnePatternPair(const PatternPair& item, const MatchCtx& ctx, std::vector<PatternPair>& work);
bool isFixedMoreSpecializedThanPack(const compiler::parse::TemplateDecl* lhs, const compiler::parse::TemplateDecl* rhs,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs);
struct ClassTemplatePackState {
    const std::string& packName;
    TypeMap& deducedMap;
    std::vector<compiler::parse::Type>& packArgs;
    bool& matchedPack;
};

bool tryExpandAliasPattern(DeductionItem& item, const DeductionCtx& ctx);
bool matchClassTemplatePackParam(const FnDeductionArgs& req, const compiler::parse::Type& rawPat,
    const compiler::parse::Type& arg, ClassTemplatePackState& state);
const compiler::parse::StructDecl* findMatchingBaseStructSpec(const compiler::parse::StructDecl* start,
    const std::string& patName, const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs);
bool finalizeResolvedTemplateCall(Sema& sema, const std::vector<ViableTmpl>& viable,
    const std::vector<compiler::parse::Expr*>& callArgs, const ResolvedCallOut& out);

} // namespace detail

/// @endcond

} // namespace compiler::sema
