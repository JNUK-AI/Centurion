/**
 * @file SemaTemplateDeduct.cpp
 * @brief Public Sema template deduction entry points and shared detail namespace implementations.
 */
#include "SemaTemplateDeductInternal.hpp"

namespace compiler::sema {

using detail::appendBaseTypeKey;
using detail::appendTypeSuffixKey;
using detail::buildClassNameCandidates;
using detail::buildPendingTypeArgs;
using detail::buildTemplateSearchNames;
using detail::CallArgPack;
using detail::CandidateQuery;
using detail::checkDirectDependentExpr;
using detail::checkPackLengthOnNodeDirect;
using detail::checkPackLengthTypeExprChildren;
using detail::CloneState;
using detail::collectArgTypesAndValueCategories;
using detail::collectPhase1AdlNamespaces;
using detail::collectRawTemplateCandidates;
using detail::deduceNonVariadicFnTemplate;
using detail::deduceVariadicFnTemplate;
using detail::DeductionCtx;
using detail::DeductionItem;
using detail::enqueueExpr;
using detail::enqueueStmt;
using detail::filterViableCandidatesBySfinae;
using detail::finalizeResolvedTemplateCall;
using detail::findClassOrAliasTemplate;
using detail::FnDeductionArgs;
using detail::GuideQuery;
using detail::indexFunctionTemplates;
using detail::isFixedMoreSpecializedThanPack;
using detail::makeCloneEnv;
using detail::makeTypeFrame;
using detail::MatchCtx;
using detail::NameSet;
using detail::parseI64Exact;
using detail::partialSpecMatchesOther;
using detail::PatternPair;
using detail::PendingTypeArg;
using detail::preferDefinedOverForwardDecls;
using detail::preferNonVariadicTemplates;
using detail::pushPackExprChildren;
using detail::ResolvedCallOut;
using detail::resolveExplicitArgs;
using detail::runCloneWorklist;
using detail::scoreSpecializationTie;
using detail::stepDeduceLeafParam;
using detail::stepDeduceTemplateId;
using detail::stepDependentChildExpr;
using detail::stepNoexceptExpr;
using detail::stepOnePatternPair;
using detail::stepQualFrame;
using detail::stepTypeFrame;
using detail::SubstEnv;
using detail::TemplateLookupTables;
using detail::tryDeduceExplicitGuides;
using detail::tryDeduceImplicitCtorsOrAggregate;
using detail::trySubstituteSimpleType;
using detail::TypeMap;
using detail::TypeSubstFrame;
using detail::verifyAliasChainConstraints;
using detail::ViableTmpl;

namespace detail {

/** @satisfies REQ-CPP23-13-03-L02 */
bool isSymbolicNonTypeArg(const compiler::parse::Type& t)
{
    if ((t.base != compiler::parse::BaseTypeKind::TemplateParam) || t.structName.empty()) {
        return false;
    }
    if ((t.structName == "true") || (t.structName == "false")) {
        return false;
    }
    const char c = t.structName[0];
    return ((c >= 'A') && (c <= 'Z')) || ((c >= 'a') && (c <= 'z')) || (c == '_');
}

/** @satisfies REQ-CPP23-13-03-L02 */
std::string formatTypeKey(const compiler::parse::Type& t, const compiler::parse::TypeSystem* ts)
{
    if (t.base == compiler::parse::BaseTypeKind::TemplateParam) {
        return t.structName;
    }
    if (t.decltypeExpr != nullptr) {
        std::ostringstream ptrStream;
        ptrStream << static_cast<const void*>(t.decltypeExpr);
        return "decltype#" + ptrStream.str();
    }
    std::string s;
    if (t.isPointeeConst || ((t.pointerDepth == 0u) && t.isConst)) {
        s.append("const ");
    }
    appendBaseTypeKey(t, s, ts);
    appendTypeSuffixKey(t, s);
    return s;
}

/** @satisfies REQ-CPP23-13-03-L02 */
std::string stripTemplateSpecializationSuffix(const std::string& instName)
{
    const size_t pos = instName.find('<');
    return (pos == std::string::npos) ? instName : instName.substr(0u, pos);
}

/** @satisfies REQ-CPP23-13-03-L03 */
bool tryParseNonTypeInt(const std::string& text, int64_t& outValue)
{
    if (text == "true") {
        outValue = 1;
        return true;
    }
    if (text == "false") {
        outValue = 0;
        return true;
    }
    int64_t val = 0;
    if (!parseI64Exact(text, val)) {
        return false;
    }
    outValue = val;
    return true;
}

/** @satisfies REQ-CPP23-13-03-L03 */
int64_t parseNonTypeInt(const compiler::parse::Type& arg)
{
    int64_t val = 0;
    return tryParseNonTypeInt(arg.structName, val) ? val : 0;
}

/** @satisfies REQ-CPP23-13-03-L03 */
bool sameTemplateArgOrValue(const compiler::parse::Type& a, const compiler::parse::Type& b)
{
    if (a == b) {
        return true;
    }
    if ((a.base == compiler::parse::BaseTypeKind::TemplateParam)
        && (b.base == compiler::parse::BaseTypeKind::TemplateParam) && (a.pointerDepth == b.pointerDepth)
        && (a.isReference == b.isReference) && !a.hasTemplateArgs && !b.hasTemplateArgs && (a.nonTypeExpr == nullptr)
        && (b.nonTypeExpr == nullptr)) {
        int64_t va = 0;
        int64_t vb = 0;
        if (tryParseNonTypeInt(a.structName, va) && tryParseNonTypeInt(b.structName, vb)) {
            return va == vb;
        }
    }
    return false;
}

/** @satisfies REQ-CPP23-13-03-L04 */
std::string findTypePackName(const compiler::parse::Type& t, const PackBindings& packs)
{
    std::vector<const compiler::parse::Type*> work;
    work.push_back(&t);
    while (!work.empty()) {
        const compiler::parse::Type* cur = work.back();
        work.pop_back();
        if (packs.typePacks.contains(cur->structName) || packs.valPacks.contains(cur->structName)) {
            return cur->structName;
        }
        for (size_t i = cur->templateArgs.size(); i > 0u; --i) {
            work.push_back(&cur->templateArgs[i - 1u]);
        }
    }
    return "";
}

/** @satisfies REQ-CPP23-13-03-L04 */
std::vector<compiler::parse::Type> expandTypeList(const std::vector<compiler::parse::Type>& patternArgs,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings, const PackBindings* packs,
    const std::unordered_map<std::string, int64_t>* valBindings, compiler::parse::TranslationUnit* owner)
{
    std::vector<compiler::parse::Type> expanded;
    SubstEnv env;
    env.typeBindings = std::make_shared<TypeMap>(typeBindings);
    env.packs        = packs;
    env.valBindings  = valBindings;
    env.owner        = owner;
    std::vector<PendingTypeArg> pending;
    buildPendingTypeArgs(patternArgs, env, pending);
    for (const PendingTypeArg& item : pending) {
        compiler::parse::Type sub = substituteType(item.pattern, *item.envTypes, packs, valBindings, owner);
        if (item.keepPackExpansion) {
            sub.isPackExpansion = true;
        }
        expanded.push_back(std::move(sub));
    }
    return expanded;
}

/** @satisfies REQ-CPP23-13-03-L04 */
void applyReferenceCollapsing(
    const compiler::parse::Type& bound, const compiler::parse::Type& pattern, compiler::parse::Type& out)
{
    const bool anyRef = bound.isReference || pattern.isReference;
    out.isReference   = anyRef;
    if (!anyRef) {
        out.isRvalueRef = false;
        return;
    }
    out.isRvalueRef = !((bound.isReference && !bound.isRvalueRef) || (pattern.isReference && !pattern.isRvalueRef));
}

/** @satisfies REQ-CPP23-13-03-L05 */
compiler::parse::Type substituteType(const compiler::parse::Type& t,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings, const PackBindings* packs,
    const std::unordered_map<std::string, int64_t>* valBindings, compiler::parse::TranslationUnit* owner)
{
    SubstEnv rootEnv;
    rootEnv.typeBindings = std::make_shared<TypeMap>(typeBindings);
    rootEnv.packs        = packs;
    rootEnv.valBindings  = valBindings;
    rootEnv.owner        = std::exchange(owner, nullptr);
    compiler::parse::Type rootOut;
    if (trySubstituteSimpleType(t, rootEnv, rootOut)) {
        return rootOut;
    }
    std::vector<TypeSubstFrame> stack;
    stack.push_back(makeTypeFrame(t, rootEnv));
    while (!stack.empty()) {
        if (stack.back().isQualMode) {
            stepQualFrame(stack);
        } else {
            stepTypeFrame(stack, rootOut);
        }
    }
    return rootOut;
}

/** @satisfies REQ-CPP23-13-03-L05 */
size_t findTemplateParamIndex(const std::vector<compiler::parse::TemplateParam>& params, const std::string& name)
{
    for (size_t i = 0u; i < params.size(); ++i) {
        if (params[i].name == name) {
            return i;
        }
    }
    return params.size();
}

/** @satisfies REQ-CPP23-13-03-L05 */
// clean-allow: CC-002 (header signature fixed in SemaTemplateInternal.hpp)
bool matchPatternType(const compiler::parse::Type& pattern, const compiler::parse::Type& concrete,
    const std::vector<compiler::parse::TemplateParam>& params,
    std::unordered_map<std::string, compiler::parse::Type>& outBindings,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs,
    const compiler::parse::TypeSystem* typeSystem, PackBindings* outPacks)
{
    const MatchCtx ctx(params, outBindings, structs, typeSystem, outPacks);
    std::vector<PatternPair> work;
    work.emplace_back(pattern, concrete);
    while (!work.empty()) {
        PatternPair item = std::move(work.back());
        work.pop_back();
        if (!stepOnePatternPair(item, ctx, work)) {
            return false;
        }
    }
    return true;
}

/** @satisfies REQ-CPP23-13-03-L06 */
bool findPackLengthInExpr(const compiler::parse::Expr* expr, const PackBindings& packs, size_t& outPackLen)
{
    std::vector<const compiler::parse::Expr*> work;
    work.push_back(expr);
    while (!work.empty()) {
        const compiler::parse::Expr* cur = work.back();
        work.pop_back();
        if (cur == nullptr) {
            continue;
        }
        bool handled = false;
        if (checkPackLengthOnNodeDirect(cur, packs, outPackLen, handled)) {
            return true;
        }
        if (handled) {
            continue;
        }
        if (checkPackLengthTypeExprChildren(cur, packs, outPackLen, work, handled)) {
            return true;
        }
        if (!handled) {
            pushPackExprChildren(cur, work);
        }
    }
    return false;
}

/** @satisfies REQ-CPP23-13-03-L06 */
// clean-allow: CC-002 (header signature fixed in SemaTemplateInternal.hpp)
void bindPackElement(size_t k, size_t packLen,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
    const std::unordered_map<std::string, int64_t>& valBindings, const PackBindings& packBindings,
    std::unordered_map<std::string, compiler::parse::Type>& outTypes, std::unordered_map<std::string, int64_t>& outVals,
    PackBindings& outPacks)
{
    outTypes = typeBindings;
    outVals  = valBindings;
    outPacks = packBindings;
    for (const auto& [name, vec] : packBindings.typePacks) {
        if (vec.size() == packLen) {
            outTypes[name] = vec[k];
        }
    }
    for (const auto& [name, vec] : packBindings.valPacks) {
        if (vec.size() == packLen) {
            outVals[name] = vec[k];
            compiler::parse::Type vt;
            vt.base        = compiler::parse::BaseTypeKind::TemplateParam;
            vt.structName  = std::to_string(vec[k]);
            outTypes[name] = std::move(vt);
        }
    }
    for (const auto& [name, vec] : packBindings.exprParamPacks) {
        if (vec.size() == packLen) {
            outPacks.exprNameRemap[name] = vec[k];
        }
    }
}

/** @satisfies REQ-CPP23-13-03-L07 */
compiler::parse::Expr* cloneExpr(const compiler::parse::Expr* expr,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
    const std::unordered_map<std::string, int64_t>& valBindings, compiler::parse::TranslationUnit* owner,
    const PackBindings* packBindings)
{
    if (expr == nullptr) {
        return nullptr;
    }
    compiler::parse::Expr* result = nullptr;
    CloneState state;
    state.owner = std::exchange(owner, nullptr);
    enqueueExpr(state, makeCloneEnv(typeBindings, valBindings, packBindings), expr, result);
    runCloneWorklist(state);
    return result;
}

/** @satisfies REQ-CPP23-13-03-L07 */
compiler::parse::Stmt* cloneStmt(const compiler::parse::Stmt* stmt,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
    const std::unordered_map<std::string, int64_t>& valBindings, compiler::parse::TranslationUnit* owner,
    const PackBindings* packBindings)
{
    if (stmt == nullptr) {
        return nullptr;
    }
    compiler::parse::Stmt* result = nullptr;
    CloneState state;
    state.owner = std::exchange(owner, nullptr);
    enqueueStmt(state, makeCloneEnv(typeBindings, valBindings, packBindings), stmt, result);
    runCloneWorklist(state);
    return result;
}

/** @satisfies REQ-CPP23-13-03-L07 */
bool matchesTemplateFnArity(const compiler::parse::FunctionDecl* fn, size_t argCount)
{
    if (fn == nullptr) {
        return false;
    }
    size_t requiredNonPack = 0u;
    size_t totalNonPack    = 0u;
    bool hasPack           = false;
    for (const compiler::parse::ParamDecl& p : fn->params) {
        if (p.isPackExpansion) {
            hasPack = true;
        } else {
            ++totalNonPack;
            if (p.defaultValue == nullptr) {
                ++requiredNonPack;
            }
        }
    }
    return hasPack ? (argCount >= requiredNonPack) : ((argCount >= requiredNonPack) && (argCount <= totalNonPack));
}

/** @satisfies REQ-CPP23-13-03-L08 */
// clean-allow: CC-002 (header signature fixed in SemaTemplateInternal.hpp)
bool deducePatternAgainstArgType(const compiler::parse::Type& pt, compiler::parse::Type argType, bool isLValueArg,
    const std::vector<compiler::parse::TemplateParam>& fnParams, const std::unordered_set<std::string>& typeParamNames,
    const std::unordered_set<std::string>& tpNames, std::unordered_map<std::string, compiler::parse::Type>& deducedMap,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs,
    const std::vector<compiler::parse::TemplateDecl*>* allTemplates, bool inTemplateArgList)
{
    const TemplateLookupTables tables(structs, allTemplates);
    const DeductionCtx ctx(fnParams, typeParamNames, tpNames, deducedMap, tables);
    std::vector<DeductionItem> work;
    DeductionItem root;
    root.pt                = pt;
    root.argType           = std::move(argType);
    root.isLValueArg       = isLValueArg;
    root.inTemplateArgList = inTemplateArgList;
    work.push_back(std::move(root));
    while (!work.empty()) {
        DeductionItem item = std::move(work.back());
        work.pop_back();
        if (!item.pt.templateArgs.empty() || item.pt.hasTemplateArgs) {
            if (!stepDeduceTemplateId(std::move(item), ctx, work)) {
                return false;
            }
        } else if (!stepDeduceLeafParam(item, ctx)) {
            return false;
        } else {
            // Item deduced successfully.
        }
    }
    return true;
}

namespace {

bool isNumericNonTypeTemplateArg(const compiler::parse::Type& arg)
{
    int64_t parsed = 0;
    return (arg.base == compiler::parse::BaseTypeKind::TemplateParam) && !arg.isPointer() && !arg.isReference
        && !arg.isArray() && !arg.hasTemplateArgs && arg.templateArgs.empty()
        && tryParseNonTypeInt(arg.structName, parsed);
}

bool explicitArgMatchesParamKind(const compiler::parse::TemplateParam& tp, const compiler::parse::Type& arg)
{
    if (tp.isTemplateTemplate) {
        return true;
    }
    const bool isNumericNtt = isNumericNonTypeTemplateArg(arg);
    const bool isNonTypeArg = (arg.nonTypeExpr != nullptr) || isNumericNtt;
    if (tp.isTypeParam) {
        return !isNonTypeArg;
    }
    return isNonTypeArg || (arg.base == compiler::parse::BaseTypeKind::TemplateParam);
}

bool explicitArgsMatchParamKinds(
    const compiler::parse::TemplateDecl* td, const std::vector<compiler::parse::Type>& explicitArgs)
{
    for (size_t i = 0u; i < explicitArgs.size(); ++i) {
        size_t paramIdx = i;
        if (i >= td->params.size()) {
            if (td->params.empty() || !td->params.back().isParameterPack) {
                return false;
            }
            paramIdx = td->params.size() - 1u;
        }
        if (!explicitArgMatchesParamKind(td->params[paramIdx], explicitArgs[i])) {
            return false;
        }
    }
    return true;
}

bool isParamReferencedInFnParams(const std::string& name, const compiler::parse::FunctionDecl* fn)
{
    std::vector<const compiler::parse::Type*> work;
    for (const compiler::parse::ParamDecl& p : fn->params) {
        work.push_back(&p.richType);
    }
    while (!work.empty()) {
        const compiler::parse::Type* t = work.back();
        work.pop_back();
        if ((t->structName == name) || t->structName.starts_with(name + "::") || (t->arrayLengthParam == name)
            || (t->nonTypeExpr != nullptr) || (t->decltypeExpr != nullptr)) {
            return true;
        }
        for (const compiler::parse::Type& arg : t->templateArgs) {
            work.push_back(&arg);
        }
    }
    return false;
}

std::vector<compiler::parse::Type> buildSynthExplicitPrefix(const compiler::parse::TemplateDecl* targetTemplate)
{
    std::vector<compiler::parse::Type> prefix;
    for (size_t i = 0u; i < targetTemplate->params.size(); ++i) {
        const compiler::parse::TemplateParam& tp = targetTemplate->params[i];
        if (tp.isParameterPack || isParamReferencedInFnParams(tp.name, targetTemplate->templatedFunction)) {
            break;
        }
        compiler::parse::Type synth;
        if (!tp.isTypeParam) {
            synth.base       = compiler::parse::BaseTypeKind::TemplateParam;
            synth.structName = std::to_string(1000u + i);
        } else {
            synth.base       = compiler::parse::BaseTypeKind::Struct;
            synth.structName = "__po_synth_t_" + std::to_string(i);
        }
        prefix.push_back(std::move(synth));
    }
    return prefix;
}

} // namespace

/** @satisfies REQ-CPP23-13-03-L08 */
// clean-allow: CC-002 (header signature fixed in SemaTemplateInternal.hpp)
bool deduceFunctionTemplateFromTypes(const compiler::parse::TemplateDecl* td,
    const std::vector<compiler::parse::Type>& explicitArgs, const std::vector<compiler::parse::Type>& argTypes,
    const std::vector<bool>& argLValues, std::vector<compiler::parse::Type>& outTemplateArgs,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs,
    const std::vector<compiler::parse::TemplateDecl*>* allTemplates)
{
    if ((td == nullptr) || (td->templatedFunction == nullptr) || !explicitArgsMatchParamKinds(td, explicitArgs)) {
        return false;
    }
    const CallArgPack callPack(explicitArgs, argTypes, argLValues);
    const TemplateLookupTables tables(structs, allTemplates);
    const FnDeductionArgs req(td, callPack, outTemplateArgs, tables);
    if (!td->params.empty() && td->params.back().isParameterPack) {
        return deduceVariadicFnTemplate(req);
    }
    NameSet tpNames;
    NameSet typeParamNames;
    for (const compiler::parse::TemplateParam& tp : td->params) {
        tpNames.insert(tp.name);
        if (tp.isTypeParam) {
            typeParamNames.insert(tp.name);
        }
    }
    return deduceNonVariadicFnTemplate(req, typeParamNames, tpNames);
}

/** @satisfies REQ-CPP23-13-03-L08 */
// clean-allow: CC-002 (header signature fixed in SemaTemplateInternal.hpp)
bool deduceFunctionTemplateArgs(const compiler::parse::TemplateDecl* td,
    const std::vector<compiler::parse::Type>& explicitArgs, const std::vector<compiler::parse::Expr*>& callArgs,
    std::vector<compiler::parse::Type>& outTemplateArgs,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs,
    const std::vector<compiler::parse::TemplateDecl*>* allTemplates)
{
    if ((td == nullptr) || (td->templatedFunction == nullptr) || !explicitArgsMatchParamKinds(td, explicitArgs)) {
        return false;
    }
    std::vector<compiler::parse::Type> argTypes;
    std::vector<bool> argLVals;
    collectArgTypesAndValueCategories(callArgs, argTypes, argLVals);
    std::vector<bool> argInitLists;
    argInitLists.reserve(callArgs.size());
    for (const compiler::parse::Expr* e : callArgs) {
        argInitLists.push_back(dynamic_cast<const compiler::parse::InitListExpr*>(e) != nullptr);
    }
    const CallArgPack callPack(explicitArgs, argTypes, argLVals, &argInitLists);
    const TemplateLookupTables tables(structs, allTemplates);
    const FnDeductionArgs req(td, callPack, outTemplateArgs, tables);
    if (!td->params.empty() && td->params.back().isParameterPack) {
        return deduceVariadicFnTemplate(req);
    }
    NameSet tpNames;
    NameSet typeParamNames;
    for (const compiler::parse::TemplateParam& tp : td->params) {
        tpNames.insert(tp.name);
        if (tp.isTypeParam) {
            typeParamNames.insert(tp.name);
        }
    }
    return deduceNonVariadicFnTemplate(req, typeParamNames, tpNames);
}

/** @satisfies REQ-CPP23-13-03-L09 */
bool canDeduceTemplateFromTemplate(const compiler::parse::TemplateDecl* srcTemplate,
    const compiler::parse::TemplateDecl* targetTemplate,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs)
{
    if ((srcTemplate == nullptr) || (targetTemplate == nullptr) || (srcTemplate->templatedFunction == nullptr)
        || (targetTemplate->templatedFunction == nullptr)) {
        return false;
    }
    TypeMap synthBindings;
    PackBindings synthPacks;
    for (size_t i = 0u; i < srcTemplate->params.size(); ++i) {
        compiler::parse::Type uniq;
        uniq.base       = compiler::parse::BaseTypeKind::Struct;
        uniq.structName = "__po_synth_t_" + std::to_string(i);
        if (srcTemplate->params[i].isParameterPack) {
            synthPacks.typePacks[srcTemplate->params[i].name] = { uniq };
        } else if (!srcTemplate->params[i].isTypeParam) {
            compiler::parse::Type nttp;
            nttp.base                                  = compiler::parse::BaseTypeKind::TemplateParam;
            nttp.structName                            = std::to_string(1000u + i);
            synthBindings[srcTemplate->params[i].name] = std::move(nttp);
        } else {
            synthBindings[srcTemplate->params[i].name] = std::move(uniq);
        }
    }
    std::vector<compiler::parse::Type> synthArgTypes;
    std::vector<bool> synthLVals;
    for (const compiler::parse::ParamDecl& p : srcTemplate->templatedFunction->params) {
        compiler::parse::Type st = substituteType(p.richType, synthBindings, &synthPacks);
        const bool isLVal        = st.isReference && !st.isRvalueRef;
        synthArgTypes.push_back(std::move(st));
        synthLVals.push_back(isLVal);
    }
    std::vector<compiler::parse::Type> dummyOut;
    const std::vector<compiler::parse::Type> synthPrefix = buildSynthExplicitPrefix(targetTemplate);
    return deduceFunctionTemplateFromTypes(targetTemplate, synthPrefix, synthArgTypes, synthLVals, dummyOut, structs);
}

/** @satisfies REQ-CPP23-13-03-L09 */
bool isMoreSpecializedFunctionTemplate(const compiler::parse::TemplateDecl* lhs,
    const compiler::parse::TemplateDecl* rhs,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs)
{
    const bool rhsFromLhs = canDeduceTemplateFromTemplate(lhs, rhs, structs);
    const bool lhsFromRhs = canDeduceTemplateFromTemplate(rhs, lhs, structs);
    if (rhsFromLhs != lhsFromRhs) {
        return rhsFromLhs;
    }
    if (rhsFromLhs && lhsFromRhs && (lhs->templatedFunction != nullptr) && (rhs->templatedFunction != nullptr)
        && (lhs->templatedFunction->params.size() == rhs->templatedFunction->params.size())) {
        return scoreSpecializationTie(lhs->templatedFunction, rhs->templatedFunction) > 0;
    }
    return false;
}

/** @satisfies REQ-CPP23-13-03-L09 */
bool isMoreSpecializedPartialSpec(const compiler::parse::TemplateDecl* lhs, const compiler::parse::TemplateDecl* rhs,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs)
{
    if ((lhs == nullptr) || (rhs == nullptr)) {
        return false;
    }
    if (isFixedMoreSpecializedThanPack(lhs, rhs, structs)) {
        return true;
    }
    if (isFixedMoreSpecializedThanPack(rhs, lhs, structs)
        || (lhs->specializationArgs.size() != rhs->specializationArgs.size())) {
        return false;
    }
    const size_t n = lhs->specializationArgs.size();
    return partialSpecMatchesOther(lhs, rhs, structs, n, true) && !partialSpecMatchesOther(rhs, lhs, structs, n, true);
}

/** @satisfies REQ-CPP23-13-03-L10 */
bool isExprNoexcept(const compiler::parse::Expr* expr)
{
    std::vector<const compiler::parse::Expr*> work;
    work.push_back(expr);
    while (!work.empty()) {
        const compiler::parse::Expr* cur = work.back();
        work.pop_back();
        if (!stepNoexceptExpr(cur, work)) {
            return false;
        }
    }
    return true;
}

/** @satisfies REQ-CPP23-13-03-L10 */
bool hasDependentFailure(const compiler::parse::Type& t)
{
    std::vector<const compiler::parse::Type*> work;
    work.push_back(&t);
    while (!work.empty()) {
        const compiler::parse::Type* cur = work.back();
        work.pop_back();
        if (cur->structName.starts_with("__dependent_failure::")) {
            return true;
        }
        for (size_t i = cur->templateArgs.size(); i > 0u; --i) {
            work.push_back(&cur->templateArgs[i - 1u]);
        }
    }
    return false;
}

/** @satisfies REQ-CPP23-13-03-L10 */
bool isExprDependent(const compiler::parse::Expr* expr, const std::unordered_set<std::string>& tparams)
{
    std::vector<const compiler::parse::Expr*> work;
    work.push_back(expr);
    while (!work.empty()) {
        const compiler::parse::Expr* cur = work.back();
        work.pop_back();
        if (cur == nullptr) {
            continue;
        }
        bool handled = false;
        if (checkDirectDependentExpr(cur, tparams, handled)) {
            return true;
        }
        if (!handled && stepDependentChildExpr(cur, tparams, work)) {
            return true;
        }
    }
    return false;
}

} // namespace detail

compiler::parse::Expr* Sema::cloneSubstitutedExpr(const compiler::parse::Expr* expr,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
    const std::unordered_map<std::string, int64_t>& valBindings)
{
    return detail::cloneExpr(expr, typeBindings, valBindings, tu_);
}

// clean-allow: CC-002 (header signature fixed in Sema.hpp)
bool Sema::resolveFunctionTemplateCall(std::string& lookupName, const std::vector<compiler::parse::Type>& explicitArgs,
    const std::vector<compiler::parse::Expr*>& callArgs, std::vector<compiler::parse::FunctionDecl*>& outInstDecls,
    bool& outAmbiguous, compiler::diag::SourceLocation callLoc, bool suppressConstraintDiag)
{
    outInstDecls.clear();
    outAmbiguous = false;
    indexFunctionTemplates(*this);
    const size_t leafSep      = lookupName.rfind("::");
    const std::string leafKey = (leafSep == std::string::npos) ? lookupName : lookupName.substr(leafSep + 2u);
    if (!funcTemplatesByName_.contains(leafKey) && !funcTemplatesByName_.contains(lookupName)) {
        return false;
    }
    const std::vector<compiler::parse::Type> resolvedExplicit = resolveExplicitArgs(*this, explicitArgs);
    std::string activeStructMember;
    const std::vector<std::string> searchNames
        = buildTemplateSearchNames(*this, lookupName, callArgs, activeStructMember);
    bool enforcePhase1          = false;
    const NameSet adlNamespaces = collectPhase1AdlNamespaces(*this, lookupName, callArgs, enforcePhase1);
    const CandidateQuery query {
        .resolvedExplicit   = resolvedExplicit,
        .callArgs           = callArgs,
        .activeStructMember = activeStructMember,
        .enforcePhase1      = enforcePhase1,
        .adlNamespaces      = adlNamespaces,
    };
    std::vector<ViableTmpl> rawCands = collectRawTemplateCandidates(*this, searchNames, query);
    if (rawCands.empty()) {
        return false;
    }
    bool hadConstraintFailure = false;
    compiler::diag::SourceLocation constraintFailLoc {};
    std::vector<ViableTmpl> viable
        = filterViableCandidatesBySfinae(*this, rawCands, callArgs, hadConstraintFailure, constraintFailLoc);
    if (viable.empty()) {
        if (!suppressConstraintDiag && hadConstraintFailure && (rawCands.size() == 1u)) {
            const compiler::diag::SourceLocation diagLoc = (callLoc.line > 0u) ? callLoc : constraintFailLoc;
            diagnostics_.emitError(compiler::diag::DiagnosticId::ConstraintNotSatisfied, diagLoc, lookupName);
        }
        return false;
    }
    preferDefinedOverForwardDecls(viable);
    preferNonVariadicTemplates(viable);
    const ResolvedCallOut resolvedOut(lookupName, outInstDecls, outAmbiguous);
    return finalizeResolvedTemplateCall(*this, viable, callArgs, resolvedOut);
}

std::string Sema::deduceClassTemplateArgs(const std::string& tmplName,
    const std::vector<compiler::parse::Expr*>& ctorArgs, const std::vector<std::string>& scopeNamespaces)
{
    std::string currentName = tmplName;
    std::vector<compiler::parse::TemplateDecl*> aliasStack;
    NameSet visitedAliases;
    compiler::parse::TemplateDecl* primary = nullptr;
    while (primary == nullptr) {
        const std::vector<std::string> nameCandidates = buildClassNameCandidates(*this, currentName, scopeNamespaces);
        primary                                       = findClassOrAliasTemplate(*this, nameCandidates, false);
        if (primary != nullptr) {
            break;
        }
        compiler::parse::TemplateDecl* aliasTmpl = findClassOrAliasTemplate(*this, nameCandidates, true);
        if ((aliasTmpl == nullptr) || !visitedAliases.insert(aliasTmpl->qualifiedName).second) {
            return "";
        }
        const compiler::parse::Type& aliasTarget = aliasTmpl->templatedAlias->targetType;
        if ((aliasTarget.base != compiler::parse::BaseTypeKind::Struct) || aliasTarget.structName.empty()) {
            return "";
        }
        aliasStack.push_back(aliasTmpl);
        currentName = aliasTarget.structName;
    }
    std::vector<compiler::parse::Type> argTypes;
    std::vector<bool> argLVals;
    collectArgTypesAndValueCategories(ctorArgs, argTypes, argLVals);
    const GuideQuery guideQuery {
        .tmplName        = currentName,
        .primary         = primary,
        .argTypes        = argTypes,
        .argLVals        = argLVals,
        .scopeNamespaces = scopeNamespaces,
    };
    std::string inst = tryDeduceExplicitGuides(*this, guideQuery);
    if (inst.empty()) {
        inst = tryDeduceImplicitCtorsOrAggregate(*this, guideQuery);
    }
    if (inst.empty() || !verifyAliasChainConstraints(*this, aliasStack, inst)) {
        return "";
    }
    return inst;
}

} // namespace compiler::sema
