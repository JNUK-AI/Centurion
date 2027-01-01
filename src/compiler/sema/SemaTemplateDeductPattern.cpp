/**
 * @file SemaTemplateDeductPattern.cpp
 * @brief Template argument deduction, alias expansion, base matching, and variadic rules.
 */
#include "SemaTemplateDeductInternal.hpp"

namespace compiler::sema {
namespace detail {

/// @cond INTERNAL

namespace {

// ---------- Iterative deducePatternAgainstArgType helpers ----------

bool isForwardingReferencePattern(const compiler::parse::Type& pt, const NameSet& typeParamNames)
{
    return isStructOrTemplateParam(pt) && pt.isReference && pt.isRvalueRef && !pt.isConst && !pt.isVolatile
        && !pt.isPointeeConst && !pt.isPointeeVolatile && (pt.pointerDepth == 0u) && !pt.hasTemplateArgs
        && pt.templateArgs.empty() && typeParamNames.contains(pt.structName);
}

bool recordDeducedBinding(TypeMap& deducedMap, const std::string& name, compiler::parse::Type bound)
{
    const TypeMap::const_iterator existing = deducedMap.find(name);
    if (existing != deducedMap.end()) {
        return existing->second == bound;
    }
    deducedMap.emplace(name, std::move(bound));
    return true;
}

bool isAliasTemplateNameMatch(
    const compiler::parse::TemplateDecl* candTd, const std::string& ptName, size_t ptSep, const std::string& ptLeaf)
{
    return (candTd->qualifiedName == ptName) || (candTd->name == ptName)
        || candTd->qualifiedName.ends_with("::" + ptName) || ((ptSep == std::string::npos) && (candTd->name == ptLeaf));
}

const compiler::parse::TemplateDecl* findMatchingAliasTemplate(
    const compiler::parse::Type& pt, const std::vector<compiler::parse::TemplateDecl*>& allTemplates)
{
    const size_t ptSep       = pt.structName.rfind("::");
    const std::string ptLeaf = (ptSep == std::string::npos) ? pt.structName : pt.structName.substr(ptSep + 2u);
    for (const compiler::parse::TemplateDecl* candTd : allTemplates) {
        if ((candTd == nullptr) || (candTd->templatedAlias == nullptr) || candTd->isExplicitSpecialization
            || candTd->isPartialSpecialization || (candTd->params.size() != pt.templateArgs.size())) {
            continue;
        }
        if (isAliasTemplateNameMatch(candTd, pt.structName, ptSep, ptLeaf)) {
            return candTd;
        }
    }
    return nullptr;
}

} // namespace

bool tryExpandAliasPattern(DeductionItem& item, const DeductionCtx& ctx)
{
    if ((ctx.allTemplates == nullptr) || ctx.tpNames.contains(item.pt.structName)) {
        return false;
    }
    const compiler::parse::TemplateDecl* aliasTd = findMatchingAliasTemplate(item.pt, *ctx.allTemplates);
    if (aliasTd == nullptr) {
        return false;
    }
    TypeMap aTypes;
    for (size_t i = 0u; i < aliasTd->params.size(); ++i) {
        aTypes[aliasTd->params[i].name] = item.pt.templateArgs[i];
    }
    compiler::parse::Type expanded = detail::substituteType(aliasTd->templatedAlias->targetType, aTypes);
    expanded.pointerDepth          = static_cast<uint8_t>(expanded.pointerDepth + item.pt.pointerDepth);
    expanded.isReference           = expanded.isReference || item.pt.isReference;
    expanded.isRvalueRef           = expanded.isRvalueRef || item.pt.isRvalueRef;
    expanded.isConst               = expanded.isConst || item.pt.isConst;
    expanded.isPointeeConst        = expanded.isPointeeConst || item.pt.isPointeeConst;
    if (expanded.structName == item.pt.structName) {
        return false;
    }
    item.pt = std::move(expanded);
    return true;
}

namespace {

const compiler::parse::TemplateDecl* findPrimaryStructTemplate(
    const std::string& baseName, const std::vector<compiler::parse::TemplateDecl*>* allTemplates)
{
    if (allTemplates == nullptr) {
        return nullptr;
    }
    for (const compiler::parse::TemplateDecl* candTd : *allTemplates) {
        if ((candTd != nullptr) && (candTd->templatedStruct != nullptr) && !candTd->isExplicitSpecialization
            && !candTd->isPartialSpecialization
            && ((candTd->qualifiedName == baseName) || (candTd->name == baseName))) {
            return candTd;
        }
    }
    return nullptr;
}

bool hasDefaultedTrailingClassArg(const compiler::parse::TemplateDecl* primTmpl, size_t suppliedSize)
{
    return (primTmpl != nullptr) && (suppliedSize < primTmpl->params.size())
        && (primTmpl->params[suppliedSize].hasDefault || primTmpl->params[suppliedSize].isParameterPack);
}

std::vector<const compiler::parse::StructDecl*> collectBaseStructDecls(const compiler::parse::StructDecl* argSd,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs)
{
    std::vector<const compiler::parse::StructDecl*> out;
    if (!argSd->baseSubobjects.empty()) {
        for (const compiler::parse::BaseSubobjectInfo& sub : argSd->baseSubobjects) {
            const std::unordered_map<std::string, compiler::parse::StructDecl*>::const_iterator bsit
                = structs.find(sub.baseQualifiedName);
            if ((bsit != structs.end()) && (bsit->second != nullptr)) {
                out.push_back(bsit->second);
            }
        }
        return out;
    }
    for (const compiler::parse::BaseClassSpec& bs : argSd->bases) {
        const std::unordered_map<std::string, compiler::parse::StructDecl*>::const_iterator bsit
            = structs.find(bs.baseName);
        if ((bsit != structs.end()) && (bsit->second != nullptr)) {
            out.push_back(bsit->second);
        }
    }
    return out;
}

const compiler::parse::StructDecl* findUniqueMatchingBase(
    const compiler::parse::StructDecl* argSd, const compiler::parse::Type& pt, const DeductionCtx& ctx)
{
    const std::vector<const compiler::parse::StructDecl*> bases = collectBaseStructDecls(argSd, *ctx.structs);
    const compiler::parse::StructDecl* matchedBase              = nullptr;
    for (const compiler::parse::StructDecl* bSd : bases) {
        const std::string bBase = detail::stripTemplateSpecializationSuffix(bSd->qualifiedName);
        if ((bBase != pt.structName) && !bBase.ends_with("::" + pt.structName)) {
            continue;
        }
        bool baseArityOk = (bSd->templateSpecArgs.size() == pt.templateArgs.size());
        if (!baseArityOk && (pt.templateArgs.size() < bSd->templateSpecArgs.size())) {
            baseArityOk = hasDefaultedTrailingClassArg(
                findPrimaryStructTemplate(bBase, ctx.allTemplates), pt.templateArgs.size());
        }
        if (!baseArityOk) {
            continue;
        }
        if ((matchedBase != nullptr) && (matchedBase != bSd)) {
            return nullptr;
        }
        matchedBase = bSd;
    }
    return matchedBase;
}

bool nttpPatternArgMatchesPrimary(const compiler::parse::Type& patArg,
    const std::vector<compiler::parse::TemplateParam>& fnParams, const compiler::parse::TemplateDecl* argPrimaryTmpl,
    size_t argIdx)
{
    if (!isStructOrTemplateParam(patArg) || !patArg.templateArgs.empty() || patArg.hasTemplateArgs) {
        return true;
    }
    const size_t fnTpIdx = detail::findTemplateParamIndex(fnParams, patArg.structName);
    if ((fnTpIdx >= fnParams.size()) || fnParams[fnTpIdx].isTypeParam || (argPrimaryTmpl == nullptr)
        || (argIdx >= argPrimaryTmpl->params.size())) {
        return true;
    }
    const compiler::parse::TemplateParam& primParam = argPrimaryTmpl->params[argIdx];
    const compiler::parse::TemplateParam& fnParam   = fnParams[fnTpIdx];
    if (primParam.isTypeParam != fnParam.isTypeParam) {
        return false;
    }
    return fnParam.isAutoNTTP || (primParam.nonType == fnParam.nonType);
}

bool enqueueBaseClassDeduction(DeductionItem item, const compiler::parse::StructDecl* argSd, const DeductionCtx& ctx,
    std::vector<DeductionItem>& work)
{
    if (item.inTemplateArgList) {
        return false;
    }
    const compiler::parse::StructDecl* matchedBase = findUniqueMatchingBase(argSd, item.pt, ctx);
    if (matchedBase == nullptr) {
        return false;
    }
    DeductionItem baseItem;
    baseItem.pt                 = std::move(item.pt);
    baseItem.argType            = std::move(item.argType);
    baseItem.argType.structName = matchedBase->qualifiedName;
    baseItem.isLValueArg        = item.isLValueArg;
    baseItem.inTemplateArgList  = false;
    work.push_back(std::move(baseItem));
    return true;
}

bool enqueueTemplateArgChildren(const DeductionItem& item, const compiler::parse::StructDecl* argSd,
    const compiler::parse::TemplateDecl* argPrim, const DeductionCtx& ctx, std::vector<DeductionItem>& work)
{
    for (size_t j = item.pt.templateArgs.size(); j > 0u; --j) {
        const size_t idx = j - 1u;
        if (!nttpPatternArgMatchesPrimary(item.pt.templateArgs[idx], ctx.fnParams, argPrim, idx)) {
            return false;
        }
        DeductionItem child;
        child.pt                = item.pt.templateArgs[idx];
        child.argType           = argSd->templateSpecArgs[idx];
        child.isLValueArg       = false;
        child.inTemplateArgList = true;
        work.push_back(std::move(child));
    }
    return true;
}

bool checkTemplateIdArity(
    const compiler::parse::StructDecl* argSd, const compiler::parse::TemplateDecl* argPrim, size_t patternArgCount)
{
    if (argSd->templateSpecArgs.size() == patternArgCount) {
        return true;
    }
    return (patternArgCount < argSd->templateSpecArgs.size()) && hasDefaultedTrailingClassArg(argPrim, patternArgCount);
}

bool bindTemplateTemplateIfNeeded(const DeductionItem& item, const std::string& argBase, const DeductionCtx& ctx)
{
    if (!ctx.tpNames.contains(item.pt.structName)) {
        return true;
    }
    compiler::parse::Type ttType;
    ttType.base       = compiler::parse::BaseTypeKind::Struct;
    ttType.structName = argBase;
    return recordDeducedBinding(ctx.deducedMap, item.pt.structName, std::move(ttType));
}

} // namespace

bool stepDeduceTemplateId(DeductionItem item, const DeductionCtx& ctx, std::vector<DeductionItem>& work)
{
    if (tryExpandAliasPattern(item, ctx)) {
        work.push_back(std::move(item));
        return true;
    }
    if ((item.argType.base != compiler::parse::BaseTypeKind::Struct) || (ctx.structs == nullptr)
        || (item.pt.pointerDepth != item.argType.pointerDepth)) {
        return false;
    }
    const std::unordered_map<std::string, compiler::parse::StructDecl*>::const_iterator sit
        = ctx.structs->find(item.argType.structName);
    if ((sit == ctx.structs->end()) || (sit->second == nullptr)) {
        return false;
    }
    const compiler::parse::StructDecl* argSd = sit->second;
    const std::string argBase                = detail::stripTemplateSpecializationSuffix(argSd->qualifiedName);
    if (!ctx.tpNames.contains(item.pt.structName) && (argBase != item.pt.structName)
        && !argBase.ends_with("::" + item.pt.structName)) {
        return enqueueBaseClassDeduction(std::move(item), argSd, ctx, work);
    }
    const compiler::parse::TemplateDecl* argPrim = findPrimaryStructTemplate(argBase, ctx.allTemplates);
    if (!checkTemplateIdArity(argSd, argPrim, item.pt.templateArgs.size())
        || !bindTemplateTemplateIfNeeded(item, argBase, ctx)) {
        return false;
    }
    return enqueueTemplateArgChildren(item, argSd, argPrim, ctx, work);
}

namespace {

const compiler::parse::StructDecl* findParamStructDecl(
    const std::string& structName, const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs)
{
    const std::unordered_map<std::string, compiler::parse::StructDecl*>::const_iterator pit = structs.find(structName);
    if (pit != structs.end()) {
        return pit->second;
    }
    if (structName.find("::") != std::string::npos) {
        return nullptr;
    }
    const std::unordered_map<std::string, compiler::parse::StructDecl*>::const_iterator sit
        = structs.find("std::" + structName);
    return (sit != structs.end()) ? sit->second : nullptr;
}

bool hasStructConvertingCtor(
    const std::string& structName, const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs)
{
    if (structs == nullptr) {
        return true;
    }
    const compiler::parse::StructDecl* paramSd = findParamStructDecl(structName, *structs);
    if ((paramSd == nullptr) || paramSd->isForwardDecl) {
        return true;
    }
    for (const compiler::parse::FunctionDecl* m : paramSd->methods) {
        const bool isConverting = (m != nullptr) && m->isConstructor && !m->isExplicit && !m->isDeleted
            && (m->params.size() == 1u) && (m->params[0].richType.base != compiler::parse::BaseTypeKind::Struct);
        if (isConverting) {
            return true;
        }
    }
    return false;
}

bool peelArrayBoundBinding(DeductionItem& item, const DeductionCtx& ctx)
{
    if (item.pt.arrayLengthParam.empty() || !item.argType.isArray() || (item.argType.arrayLength == 0u)) {
        return true;
    }
    compiler::parse::Type boundVal;
    boundVal.base       = compiler::parse::BaseTypeKind::TemplateParam;
    boundVal.structName = std::to_string(item.argType.arrayLength);
    if (!recordDeducedBinding(ctx.deducedMap, item.pt.arrayLengthParam, std::move(boundVal))) {
        return false;
    }
    item.argType.arrayLength      = 0u;
    item.argType.isUnboundedArray = false;
    item.argType.arrayLengthParam.clear();
    item.argType.canonicalType = compiler::parse::QualType {};
    return true;
}

bool tryDeduceArrayAdjustedArg(
    const DeductionItem& item, compiler::parse::Type& argType, const DeductionCtx& ctx, bool& outHandled)
{
    outHandled = false;
    if ((item.pt.pointerDepth > 0u) && argType.isArray() && ((argType.pointerDepth + 1u) >= item.pt.pointerDepth)) {
        outHandled             = true;
        argType.arrayLength    = 0u;
        argType.canonicalType  = compiler::parse::QualType {};
        argType.pointerDepth   = static_cast<uint8_t>((argType.pointerDepth + 1u) - item.pt.pointerDepth);
        argType.isPointeeConst = false;
        return recordDeducedBinding(ctx.deducedMap, item.pt.structName, std::move(argType));
    }
    if (!item.inTemplateArgList && !item.pt.isReference && (item.pt.pointerDepth == 0u) && argType.isArray()) {
        outHandled             = true;
        argType.arrayLength    = 0u;
        argType.canonicalType  = compiler::parse::QualType {};
        argType.pointerDepth   = 1u;
        argType.isPointeeConst = argType.isPointeeConst || argType.isConst;
        argType.isConst        = false;
        return recordDeducedBinding(ctx.deducedMap, item.pt.structName, std::move(argType));
    }
    return false;
}

bool deducePointerAdjustedArg(const DeductionItem& item, compiler::parse::Type& argType, const DeductionCtx& ctx)
{
    bool handled = false;
    if (tryDeduceArrayAdjustedArg(item, argType, ctx, handled)) {
        return true;
    }
    if (handled || (item.pt.pointerDepth > argType.pointerDepth)) {
        return false;
    }
    if (item.pt.pointerDepth > 0u) {
        argType.pointerDepth = static_cast<uint8_t>(argType.pointerDepth - item.pt.pointerDepth);
        if (argType.pointerDepth == 0u) {
            argType.isConst           = argType.isPointeeConst && !item.pt.isPointeeConst;
            argType.isVolatile        = argType.isPointeeVolatile && !item.pt.isPointeeVolatile;
            argType.isPointeeConst    = false;
            argType.isPointeeVolatile = false;
        }
    }
    if (item.pt.isReference && (item.pt.isPointeeConst || item.pt.isConst)) {
        argType.isConst = false;
        if (argType.pointerDepth == 0u) {
            argType.isPointeeConst = false;
        }
    }
    return recordDeducedBinding(ctx.deducedMap, item.pt.structName, std::move(argType));
}

bool isNonDeducedParamItem(const DeductionItem& item, const DeductionCtx& ctx)
{
    const bool allowedName = item.inTemplateArgList ? ctx.tpNames.contains(item.pt.structName)
                                                    : ctx.typeParamNames.contains(item.pt.structName);
    return !isStructOrTemplateParam(item.pt) || !allowedName;
}

bool acceptsNonDeducedArg(const DeductionItem& item, const DeductionCtx& ctx)
{
    const bool checkCtor = !item.inTemplateArgList && (item.pt.base == compiler::parse::BaseTypeKind::Struct)
        && !item.pt.isPointer() && (item.argType.base != compiler::parse::BaseTypeKind::Struct);
    return !checkCtor || hasStructConvertingCtor(item.pt.structName, ctx.structs);
}

void stripTopLevelCvForValueParam(const DeductionItem& item, compiler::parse::Type& argType)
{
    if (!item.inTemplateArgList && !item.pt.isReference && (item.pt.pointerDepth == 0u) && !argType.isArray()) {
        argType.isConst    = false;
        argType.isVolatile = false;
    }
}

} // namespace

bool stepDeduceLeafParam(DeductionItem& item, const DeductionCtx& ctx)
{
    if (!peelArrayBoundBinding(item, ctx)) {
        return false;
    }
    if (isNonDeducedParamItem(item, ctx)) {
        return acceptsNonDeducedArg(item, ctx);
    }
    if (isForwardingReferencePattern(item.pt, ctx.typeParamNames)) {
        compiler::parse::Type deduced = item.argType;
        deduced.isRvalueRef           = false;
        deduced.isReference           = item.isLValueArg;
        return recordDeducedBinding(ctx.deducedMap, item.pt.structName, std::move(deduced));
    }
    compiler::parse::Type argType = item.argType;
    argType.isReference           = false;
    argType.isRvalueRef           = false;
    stripTopLevelCvForValueParam(item, argType);
    return deducePointerAdjustedArg(item, argType, ctx);
}

namespace {

bool shouldSkipNonDependentInitList(
    const FnDeductionArgs& req, size_t argIdx, const compiler::parse::Type& pType, const NameSet& tpNames)
{
    if ((req.argIsInitList == nullptr) || (argIdx >= req.argIsInitList->size())) {
        return false;
    }
    if (!(*req.argIsInitList)[argIdx]) {
        return false;
    }
    return !pType.hasTemplateArgs && pType.templateArgs.empty() && !tpNames.contains(pType.structName)
        && (pType.base == compiler::parse::BaseTypeKind::Struct);
}

bool collectTemplateArgsInOrder(
    const compiler::parse::TemplateDecl* td, const TypeMap& deducedMap, std::vector<compiler::parse::Type>& outArgs)
{
    outArgs.clear();
    outArgs.reserve(td->params.size());
    for (const compiler::parse::TemplateParam& tp : td->params) {
        const TypeMap::const_iterator dit = deducedMap.find(tp.name);
        if (dit == deducedMap.end()) {
            if (tp.hasDefault) {
                continue;
            }
            return false;
        }
        outArgs.push_back(dit->second);
    }
    return true;
}

bool hasDefaultedTrailingFnParams(const compiler::parse::FunctionDecl* fn, size_t argCount)
{
    for (size_t k = argCount; k < fn->params.size(); ++k) {
        if (fn->params[k].defaultValue == nullptr) {
            return false;
        }
    }
    return true;
}

} // namespace

bool deduceNonVariadicFnTemplate(const FnDeductionArgs& req, const NameSet& typeParamNames, const NameSet& tpNames)
{
    const compiler::parse::TemplateDecl* td = req.td;
    const compiler::parse::FunctionDecl* fn = td->templatedFunction;
    if ((td->params.size() < req.explicitArgs.size()) || (req.argTypes.size() > fn->params.size())
        || !hasDefaultedTrailingFnParams(fn, req.argTypes.size())) {
        return false;
    }
    if (td->params.size() == req.explicitArgs.size()) {
        req.outTemplateArgs = req.explicitArgs;
        return true;
    }
    TypeMap deducedMap;
    for (size_t i = 0u; i < req.explicitArgs.size(); ++i) {
        deducedMap.emplace(td->params[i].name, req.explicitArgs[i]);
    }
    for (size_t k = 0u; k < req.argTypes.size(); ++k) {
        // [ISO/IEC 14882:2024 §13.10.3.2/5] Braced-init-list against non-dependent parameter is non-deduced.
        const compiler::parse::Type& pType = fn->params[k].richType;
        if (shouldSkipNonDependentInitList(req, k, pType, tpNames)) {
            continue;
        }
        const bool isLVal = (k < req.argLValues.size()) && (req.argLValues[k]);
        if (!detail::deducePatternAgainstArgType(pType, req.argTypes[k], isLVal, td->params, typeParamNames, tpNames,
                deducedMap, req.structs, req.allTemplates)) {
            return false;
        }
    }
    return collectTemplateArgsInOrder(td, deducedMap, req.outTemplateArgs);
}

namespace {

bool deduceVariadicFnPackTail(const FnDeductionArgs& req, size_t fixedT, size_t fnPackIdx)
{
    const size_t explicitPackCount = (req.explicitArgs.size() > fixedT) ? (req.explicitArgs.size() - fixedT) : 0u;
    const size_t packArgCount      = req.argTypes.size() - fnPackIdx;
    if (explicitPackCount > packArgCount) {
        return false;
    }
    for (size_t i = fixedT; i < req.explicitArgs.size(); ++i) {
        req.outTemplateArgs.push_back(req.explicitArgs[i]);
    }
    const compiler::parse::Type& packParamType = req.td->templatedFunction->params[fnPackIdx].richType;
    const std::string packParamName            = req.td->params.back().name;
    NameSet packOnlyNames { packParamName };
    for (size_t k = explicitPackCount; k < packArgCount; ++k) {
        TypeMap elemMap;
        const size_t argIdx = fnPackIdx + k;
        const bool isLVal   = (argIdx < req.argLValues.size()) && (req.argLValues[argIdx]);
        if (!detail::deducePatternAgainstArgType(packParamType, req.argTypes[argIdx], isLVal, req.td->params,
                packOnlyNames, packOnlyNames, elemMap, req.structs, req.allTemplates)) {
            return false;
        }
        const TypeMap::const_iterator eit = elemMap.find(packParamName);
        req.outTemplateArgs.push_back((eit != elemMap.end()) ? eit->second : req.argTypes[argIdx]);
    }
    return true;
}

size_t findFnPackParamIndex(const compiler::parse::FunctionDecl* fn)
{
    for (size_t i = 0u; i < fn->params.size(); ++i) {
        if (fn->params[i].isPackExpansion) {
            return i;
        }
    }
    return fn->params.size();
}

bool deduceVariadicFixedPrefix(const FnDeductionArgs& req, size_t fixedT, size_t fnPackIdx)
{
    const compiler::parse::TemplateDecl* td = req.td;
    const compiler::parse::FunctionDecl* fn = td->templatedFunction;
    TypeMap deducedMap;
    NameSet fixedNames;
    NameSet fixedTypeNames;
    for (size_t i = 0u; i < fixedT; ++i) {
        fixedNames.insert(td->params[i].name);
        if (td->params[i].isTypeParam) {
            fixedTypeNames.insert(td->params[i].name);
        }
    }
    const size_t boundExplicitFixed = std::min(req.explicitArgs.size(), fixedT);
    for (size_t i = 0u; i < boundExplicitFixed; ++i) {
        deducedMap.emplace(td->params[i].name, req.explicitArgs[i]);
    }
    for (size_t k = 0u; k < fnPackIdx; ++k) {
        const bool isLVal = (k < req.argLValues.size()) && (req.argLValues[k]);
        if (!detail::deducePatternAgainstArgType(fn->params[k].richType, req.argTypes[k], isLVal, td->params,
                fixedTypeNames, fixedNames, deducedMap, req.structs, req.allTemplates)) {
            return false;
        }
    }
    req.outTemplateArgs.clear();
    for (size_t i = 0u; i < fixedT; ++i) {
        const TypeMap::const_iterator dit = deducedMap.find(td->params[i].name);
        if (dit == deducedMap.end()) {
            return false;
        }
        req.outTemplateArgs.push_back(dit->second);
    }
    return true;
}

} // namespace

const compiler::parse::StructDecl* findMatchingBaseStructSpec(const compiler::parse::StructDecl* startSd,
    const std::string& patName, const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs)
{
    std::vector<const compiler::parse::StructDecl*> queue { startSd };
    std::unordered_set<const compiler::parse::StructDecl*> visited { startSd };
    for (size_t qi = 0u; qi < queue.size(); ++qi) {
        const compiler::parse::StructDecl* cur = queue[qi];
        const std::string curBase              = detail::stripTemplateSpecializationSuffix(cur->qualifiedName);
        if ((curBase == patName) || curBase.ends_with("::" + patName)) {
            return cur;
        }
        auto enqueueBase = [&](const std::string& baseName) {
            if (baseName.empty()) {
                return;
            }
            const std::unordered_map<std::string, compiler::parse::StructDecl*>::const_iterator bit
                = structs.find(baseName);
            if ((bit != structs.end()) && (bit->second != nullptr) && visited.insert(bit->second).second) {
                queue.push_back(bit->second);
            }
        };
        enqueueBase(cur->baseStructName);
        for (const compiler::parse::BaseClassSpec& bs : cur->bases) {
            enqueueBase(bs.baseName);
        }
    }
    return nullptr;
}

namespace {

void seedFixedTemplateDeduction(
    const FnDeductionArgs& req, size_t fixedT, NameSet& fixedNames, NameSet& fixedTypes, TypeMap& deducedMap)
{
    for (size_t i = 0u; i < fixedT; ++i) {
        fixedNames.insert(req.td->params[i].name);
        if (req.td->params[i].isTypeParam) {
            fixedTypes.insert(req.td->params[i].name);
        }
        if (i < req.explicitArgs.size()) {
            deducedMap.emplace(req.td->params[i].name, req.explicitArgs[i]);
        }
    }
}

bool collectDeducedClassPackOut(const FnDeductionArgs& req, size_t fixedT, const TypeMap& deducedMap,
    const std::vector<compiler::parse::Type>& packArgs)
{
    req.outTemplateArgs.clear();
    for (size_t i = 0u; i < fixedT; ++i) {
        const TypeMap::const_iterator dit = deducedMap.find(req.td->params[i].name);
        if (dit == deducedMap.end()) {
            return false;
        }
        req.outTemplateArgs.push_back(dit->second);
    }
    req.outTemplateArgs.insert(req.outTemplateArgs.end(), packArgs.begin(), packArgs.end());
    return true;
}

bool deduceVariadicClassTemplateArgs(const FnDeductionArgs& req, size_t fixedT)
{
    const compiler::parse::TemplateDecl* td = req.td;
    const compiler::parse::FunctionDecl* fn = td->templatedFunction;
    if ((req.argTypes.size() > fn->params.size()) || !hasDefaultedTrailingFnParams(fn, req.argTypes.size())) {
        return false;
    }
    const std::string packName = td->params.back().name;
    TypeMap deducedMap;
    NameSet fixedNames;
    NameSet fixedTypes;
    seedFixedTemplateDeduction(req, fixedT, fixedNames, fixedTypes, deducedMap);
    std::vector<compiler::parse::Type> packArgs;
    bool matchedPack = false;
    if (req.explicitArgs.size() > fixedT) {
        matchedPack = true;
        packArgs.assign(req.explicitArgs.begin() + static_cast<ptrdiff_t>(fixedT), req.explicitArgs.end());
    }
    ClassTemplatePackState packState { packName, deducedMap, packArgs, matchedPack };
    for (size_t k = 0u; k < req.argTypes.size(); ++k) {
        const bool isLVal = (k < req.argLValues.size()) && (req.argLValues[k]);
        if (matchClassTemplatePackParam(req, fn->params[k].richType, req.argTypes[k], packState)) {
            continue;
        }
        if (!detail::deducePatternAgainstArgType(fn->params[k].richType, req.argTypes[k], isLVal, td->params,
                fixedTypes, fixedNames, deducedMap, req.structs, req.allTemplates)) {
            return false;
        }
    }
    return matchedPack && collectDeducedClassPackOut(req, fixedT, deducedMap, packArgs);
}

bool fnHasClassTemplatePack(const compiler::parse::FunctionDecl* fn, const std::string& packName)
{
    for (const compiler::parse::ParamDecl& p : fn->params) {
        const compiler::parse::Type& t = p.richType;
        if (!t.templateArgs.empty() && t.templateArgs.back().isPackExpansion
            && (t.templateArgs.back().structName == packName)) {
            return true;
        }
    }
    return false;
}

} // namespace

bool deduceVariadicFnTemplate(const FnDeductionArgs& req)
{
    const compiler::parse::TemplateDecl* td = req.td;
    const compiler::parse::FunctionDecl* fn = td->templatedFunction;
    const size_t fixedT                     = td->params.size() - 1u;
    const size_t fnPackIdx                  = findFnPackParamIndex(fn);
    if (fnPackIdx == fn->params.size()) {
        if (deduceVariadicClassTemplateArgs(req, fixedT)) {
            return true;
        }
        if ((req.argTypes.size() > fn->params.size()) || (req.explicitArgs.size() < fixedT)
            || !hasDefaultedTrailingFnParams(fn, req.argTypes.size())
            || fnHasClassTemplatePack(fn, td->params.back().name)) {
            return false;
        }
        req.outTemplateArgs = req.explicitArgs;
        return true;
    }
    if ((req.argTypes.size() < fnPackIdx) || !deduceVariadicFixedPrefix(req, fixedT, fnPackIdx)) {
        return false;
    }
    return deduceVariadicFnPackTail(req, fixedT, fnPackIdx);
}

// ---------- Partial ordering helpers ----------

int scoreSpecializationTie(const compiler::parse::FunctionDecl* lhsFn, const compiler::parse::FunctionDecl* rhsFn)
{
    int score = 0;
    for (size_t i = 0u; i < lhsFn->params.size(); ++i) {
        const compiler::parse::Type& lp = lhsFn->params[i].richType;
        const compiler::parse::Type& rp = rhsFn->params[i].richType;
        const bool lArr                 = !lp.arrayLengthParam.empty() || (lp.arrayLength > 0u);
        const bool rArr                 = !rp.arrayLengthParam.empty() || (rp.arrayLength > 0u);
        if (lArr != rArr) {
            score += lArr ? 2 : -2;
        }
        if (lp.isReference && rp.isReference) {
            const bool lConst = lp.isPointeeConst || lp.isConst;
            const bool rConst = rp.isPointeeConst || rp.isConst;
            if (lConst != rConst) {
                score += lConst ? 1 : -1;
            }
        }
    }
    return score;
}

bool partialSpecMatchesOther(const compiler::parse::TemplateDecl* src, const compiler::parse::TemplateDecl* dst,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs, size_t count, bool bindPacks)
{
    TypeMap synthMap;
    detail::PackBindings synthPacks;
    for (size_t i = 0u; i < src->params.size(); ++i) {
        compiler::parse::Type u;
        u.base       = compiler::parse::BaseTypeKind::Struct;
        u.structName = "__po_spec_" + std::to_string(i);
        if (bindPacks && src->params[i].isParameterPack) {
            synthPacks.typePacks[src->params[i].name] = { u };
        } else {
            synthMap[src->params[i].name] = std::move(u);
        }
    }
    TypeMap dstBinds;
    for (size_t i = 0u; i < count; ++i) {
        const compiler::parse::Type concreteArg
            = detail::substituteType(src->specializationArgs[i], synthMap, &synthPacks);
        if (!detail::matchPatternType(dst->specializationArgs[i], concreteArg, dst->params, dstBinds, structs)) {
            return false;
        }
    }
    return true;
}

/// @endcond

} // namespace detail
} // namespace compiler::sema
