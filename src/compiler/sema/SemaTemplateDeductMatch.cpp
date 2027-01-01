/**
 * @file SemaTemplateDeductMatch.cpp
 * @brief Template pattern matching, pack expression scanning, and NTTP expression parsing.
 */
#include "SemaTemplateDeductInternal.hpp"

namespace compiler::sema {
namespace detail {

/// @cond INTERNAL

bool stepMatchUnboundedArray(const PatternPair& item, std::vector<PatternPair>& work)
{
    const compiler::parse::Type& pat = item.first;
    const compiler::parse::Type& con = item.second;
    if (!con.isUnboundedArray || (con.arrayLength > 0u) || (pat.pointerDepth != con.pointerDepth)
        || (pat.isReference != con.isReference)) {
        return false;
    }
    compiler::parse::Type pe = pat;
    pe.isUnboundedArray      = false;
    pe.canonicalType         = compiler::parse::QualType {};
    compiler::parse::Type ce = con;
    ce.isUnboundedArray      = false;
    ce.canonicalType         = compiler::parse::QualType {};
    work.emplace_back(std::move(pe), std::move(ce));
    return true;
}

bool stepMatchBoundedArray(const PatternPair& item, const MatchCtx& ctx, std::vector<PatternPair>& work)
{
    const compiler::parse::Type& pat = item.first;
    const compiler::parse::Type& con = item.second;
    if ((con.arrayLength == 0u) || (pat.pointerDepth != con.pointerDepth) || (pat.isReference != con.isReference)) {
        return false;
    }
    if (!pat.arrayLengthParam.empty()) {
        if (detail::findTemplateParamIndex(ctx.params, pat.arrayLengthParam) >= ctx.params.size()) {
            return false;
        }
        compiler::parse::Type nVal;
        nVal.base                              = compiler::parse::BaseTypeKind::TemplateParam;
        nVal.structName                        = std::to_string(con.arrayLength);
        const TypeMap::const_iterator existing = ctx.outBindings.find(pat.arrayLengthParam);
        if ((existing != ctx.outBindings.end()) && (existing->second.structName != nVal.structName)) {
            return false;
        }
        ctx.outBindings[pat.arrayLengthParam] = std::move(nVal);
    } else if (pat.arrayLength != con.arrayLength) {
        return false;
    } else {
        // Fixed array lengths match.
    }
    compiler::parse::Type pe = pat;
    pe.arrayLength           = 0u;
    pe.arrayLengthParam.clear();
    pe.canonicalType         = compiler::parse::QualType {};
    compiler::parse::Type ce = con;
    ce.arrayLength           = 0u;
    ce.arrayLengthParam.clear();
    ce.canonicalType = compiler::parse::QualType {};
    work.emplace_back(std::move(pe), std::move(ce));
    return true;
}

namespace {

bool pushMemberPointerPointeePairs(const compiler::parse::TypeNode& pn, const compiler::parse::TypeNode& cn,
    const compiler::parse::TypeSystem* ts, std::vector<PatternPair>& work)
{
    if (!pn.pointee.isValid() || !cn.pointee.isValid()) {
        return true;
    }
    const compiler::parse::TypeNode& pPt = ts->nodeOf(pn.pointee.id);
    const compiler::parse::TypeNode& cPt = ts->nodeOf(cn.pointee.id);
    if ((pPt.kind != compiler::parse::TypeNodeKind::Function)
        || (cPt.kind != compiler::parse::TypeNodeKind::Function)) {
        work.emplace_back(ts->toLegacyType(pn.pointee), ts->toLegacyType(cn.pointee));
        return true;
    }
    if (pPt.paramTypes.size() != cPt.paramTypes.size()) {
        return false;
    }
    for (size_t i = pPt.paramTypes.size(); i > 0u; --i) {
        work.emplace_back(ts->toLegacyType(pPt.paramTypes[i - 1u]), ts->toLegacyType(cPt.paramTypes[i - 1u]));
    }
    work.emplace_back(ts->toLegacyType(pPt.returnType), ts->toLegacyType(cPt.returnType));
    return true;
}

} // namespace

bool stepMatchMemberPointer(const PatternPair& item, const MatchCtx& ctx, std::vector<PatternPair>& work)
{
    const compiler::parse::Type& pat = item.first;
    const compiler::parse::Type& con = item.second;
    if ((con.base != compiler::parse::BaseTypeKind::MemberPointer) || (pat.isConst != con.isConst)
        || (pat.isVolatile != con.isVolatile)) {
        return false;
    }
    if ((ctx.typeSystem != nullptr) && pat.canonicalType.isValid() && con.canonicalType.isValid()) {
        const compiler::parse::TypeNode& pn = ctx.typeSystem->nodeOf(pat.canonicalType.id);
        const compiler::parse::TypeNode& cn = ctx.typeSystem->nodeOf(con.canonicalType.id);
        if ((pn.kind != compiler::parse::TypeNodeKind::MemberPointer)
            || (cn.kind != compiler::parse::TypeNodeKind::MemberPointer)) {
            return false;
        }
        if (!pushMemberPointerPointeePairs(pn, cn, ctx.typeSystem, work)) {
            return false;
        }
    }
    compiler::parse::Type patCls;
    patCls.base       = compiler::parse::BaseTypeKind::Struct;
    patCls.structName = pat.structName;
    compiler::parse::Type conCls;
    conCls.base       = compiler::parse::BaseTypeKind::Struct;
    conCls.structName = con.structName;
    work.emplace_back(std::move(patCls), std::move(conCls));
    return true;
}

namespace {

bool stripMatchedPointerQualifiers(
    const compiler::parse::Type& pat, const compiler::parse::Type& con, compiler::parse::Type& stripped)
{
    if (pat.pointerDepth == 0u) {
        return true;
    }
    stripped.pointerDepth = static_cast<uint8_t>(con.pointerDepth - pat.pointerDepth);
    if (stripped.pointerDepth != 0u) {
        return true;
    }
    if ((pat.isPointeeConst && !con.isPointeeConst) || (pat.isPointeeVolatile && !con.isPointeeVolatile)) {
        return false;
    }
    stripped.isConst           = con.isPointeeConst && !pat.isPointeeConst;
    stripped.isVolatile        = con.isPointeeVolatile && !pat.isPointeeVolatile;
    stripped.isPointeeConst    = false;
    stripped.isPointeeVolatile = false;
    return true;
}

bool stripMatchedCvQualifiers(const compiler::parse::Type& pat, compiler::parse::Type& stripped)
{
    if ((pat.isConst && !stripped.isConst) || (pat.isVolatile && !stripped.isVolatile)) {
        return false;
    }
    if (pat.isConst) {
        stripped.isConst = false;
    }
    if (pat.isVolatile) {
        stripped.isVolatile = false;
    }
    return true;
}

} // namespace

bool stepMatchTemplateParam(const PatternPair& item, const MatchCtx& ctx)
{
    const compiler::parse::Type& pat = item.first;
    const compiler::parse::Type& con = item.second;
    if ((pat.pointerDepth > con.pointerDepth) || (pat.isReference && !con.isReference)
        || (pat.isReference && (pat.isRvalueRef != con.isRvalueRef))) {
        return false;
    }
    compiler::parse::Type stripped = con;
    if (!stripMatchedPointerQualifiers(pat, con, stripped)) {
        return false;
    }
    if (pat.isReference) {
        stripped.isReference = false;
        stripped.isRvalueRef = false;
        if (stripped.pointerDepth == 0) {
            stripped.isConst        = con.isPointeeConst || con.isConst;
            stripped.isPointeeConst = false;
        }
    }
    if (!stripMatchedCvQualifiers(pat, stripped)) {
        return false;
    }
    const TypeMap::const_iterator existing = ctx.outBindings.find(pat.structName);
    if (existing != ctx.outBindings.end()) {
        return existing->second == stripped;
    }
    ctx.outBindings[pat.structName] = std::move(stripped);
    return true;
}

namespace {

bool bindOrCheckTemplateTemplateMatch(
    const compiler::parse::Type& pat, const std::string& cBase, bool isTTParam, const MatchCtx& ctx)
{
    if (!isTTParam) {
        return (cBase == pat.structName) || cBase.ends_with("::" + pat.structName);
    }
    compiler::parse::Type ttBinding;
    ttBinding.base                         = compiler::parse::BaseTypeKind::Struct;
    ttBinding.structName                   = cBase;
    const TypeMap::const_iterator existing = ctx.outBindings.find(pat.structName);
    if ((existing != ctx.outBindings.end()) && (existing->second.structName != cBase)) {
        return false;
    }
    ctx.outBindings[pat.structName] = std::move(ttBinding);
    return true;
}

bool recordOrVerifySpecPack(const std::string& packName, bool isTypeParam,
    std::vector<compiler::parse::Type>& typeItems, std::vector<int64_t>& valItems, detail::PackBindings& outPacks)
{
    const std::unordered_map<std::string, std::vector<compiler::parse::Type>>::const_iterator existing
        = outPacks.typePacks.find(packName);
    if (existing == outPacks.typePacks.end()) {
        outPacks.typePacks[packName] = std::move(typeItems);
        if (!isTypeParam) {
            outPacks.valPacks[packName] = std::move(valItems);
        }
        return true;
    }
    if (!isTypeParam) {
        const std::unordered_map<std::string, std::vector<int64_t>>::const_iterator vIt
            = outPacks.valPacks.find(packName);
        return (vIt != outPacks.valPacks.end()) && (vIt->second == valItems);
    }
    return existing->second == typeItems;
}

bool matchTemplateSpecPackTail(const compiler::parse::Type& pat, const compiler::parse::StructDecl* cSd,
    const MatchCtx& ctx, std::vector<PatternPair>& work)
{
    const size_t fixed = pat.templateArgs.size() - 1u;
    if (cSd->templateSpecArgs.size() < fixed) {
        return false;
    }
    const compiler::parse::Type& packPat = pat.templateArgs.back();
    if (!isStructOrTemplateParam(packPat) || packPat.hasTemplateArgs || !packPat.templateArgs.empty()) {
        return false;
    }
    const size_t packIdx = detail::findTemplateParamIndex(ctx.params, packPat.structName);
    if ((packIdx >= ctx.params.size()) || !ctx.params[packIdx].isParameterPack) {
        return false;
    }
    std::vector<compiler::parse::Type> typeItems;
    std::vector<int64_t> valItems;
    for (size_t i = fixed; i < cSd->templateSpecArgs.size(); ++i) {
        typeItems.push_back(cSd->templateSpecArgs[i]);
        if (!ctx.params[packIdx].isTypeParam) {
            valItems.push_back(detail::parseNonTypeInt(cSd->templateSpecArgs[i]));
        }
    }
    if (!recordOrVerifySpecPack(
            packPat.structName, ctx.params[packIdx].isTypeParam, typeItems, valItems, *ctx.outPacks)) {
        return false;
    }
    for (size_t i = fixed; i > 0u; --i) {
        work.emplace_back(pat.templateArgs[i - 1u], cSd->templateSpecArgs[i - 1u]);
    }
    return true;
}

bool matchSpecQualifiers(const compiler::parse::Type& pat, const compiler::parse::Type& con)
{
    if ((pat.pointerDepth != con.pointerDepth) || (pat.isReference != con.isReference)) {
        return false;
    }
    return (pat.pointerDepth != 0u) || pat.isReference || (pat.isConst == con.isConst);
}

} // namespace

bool stepMatchTemplateSpec(const PatternPair& item, size_t tpIdx, const MatchCtx& ctx, std::vector<PatternPair>& work)
{
    const compiler::parse::Type& pat = item.first;
    const compiler::parse::Type& con = item.second;
    if (!matchSpecQualifiers(pat, con)) {
        return false;
    }
    const std::unordered_map<std::string, compiler::parse::StructDecl*>::const_iterator sit
        = ctx.structs->find(con.structName);
    if ((sit == ctx.structs->end()) || (sit->second == nullptr) || sit->second->templateSpecArgs.empty()) {
        return detail::sameTemplateArgOrValue(pat, con);
    }
    const compiler::parse::StructDecl* cSd = sit->second;
    const std::string cBase                = detail::stripTemplateSpecializationSuffix(cSd->qualifiedName);
    const bool isTTParam                   = (tpIdx < ctx.params.size()) && ctx.params[tpIdx].isTemplateTemplate;
    if (!bindOrCheckTemplateTemplateMatch(pat, cBase, isTTParam, ctx)) {
        return false;
    }
    if (!pat.templateArgs.empty() && pat.templateArgs.back().isPackExpansion && (ctx.outPacks != nullptr)) {
        return matchTemplateSpecPackTail(pat, cSd, ctx, work);
    }
    if (cSd->templateSpecArgs.size() != pat.templateArgs.size()) {
        return false;
    }
    for (size_t i = pat.templateArgs.size(); i > 0u; --i) {
        work.emplace_back(pat.templateArgs[i - 1u], cSd->templateSpecArgs[i - 1u]);
    }
    return true;
}

namespace {

// ---------- Iterative findPackLengthInExpr helpers ----------

bool checkPackLengthInTypeList(
    const std::vector<compiler::parse::Type>& types, const detail::PackBindings& packs, size_t& outPackLen)
{
    for (const compiler::parse::Type& t : types) {
        if (lookupTypeOrValPackLen(t, packs, outPackLen)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Find a pack in the local parameters of a requires expression.
 * @satisfies REQ-CPP23-13.8-02-L09
 */
bool checkRequirementPack(const compiler::parse::Expr* expr, const detail::PackBindings& packs, size_t& outPackLen)
{
    // [temp.variadic] Local requirement parameters can introduce the only pack use.
    const auto* rq = dynamic_cast<const compiler::parse::RequiresExpr*>(expr);
    if (rq != nullptr) {
        for (const compiler::parse::ParamDecl& param : rq->params) {
            if (lookupTypeOrValPackLen(param.richType, packs, outPackLen)) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

bool checkPackLengthOnNodeDirect(
    const compiler::parse::Expr* expr, const detail::PackBindings& packs, size_t& outPackLen, bool& outHandled)
{
    outHandled      = false;
    const auto* ref = dynamic_cast<const compiler::parse::DeclRefExpr*>(expr);
    if (ref != nullptr) {
        outHandled = true;
        const std::unordered_map<std::string, std::vector<std::string>>::const_iterator epIt
            = packs.exprParamPacks.find(ref->name);
        if (epIt != packs.exprParamPacks.end()) {
            outPackLen = epIt->second.size();
            return true;
        }
        const std::unordered_map<std::string, std::vector<int64_t>>::const_iterator vpIt
            = packs.valPacks.find(ref->name);
        if (vpIt != packs.valPacks.end()) {
            outPackLen = vpIt->second.size();
            return true;
        }
        return false;
    }
    const auto* qref = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(expr);
    if (qref != nullptr) {
        outHandled = true;
        for (const std::vector<compiler::parse::Type>& vec : qref->scopeTemplateArgs) {
            if (checkPackLengthInTypeList(vec, packs, outPackLen)) {
                return true;
            }
        }
        return checkPackLengthInTypeList(qref->templateArgs, packs, outPackLen);
    }
    const auto* al = dynamic_cast<const compiler::parse::AlignofExpr*>(expr);
    if (al != nullptr) {
        outHandled = true;
        return lookupTypeOrValPackLen(al->queryType, packs, outPackLen);
    }
    const auto* tt = dynamic_cast<const compiler::parse::TypeTraitExpr*>(expr);
    if (tt != nullptr) {
        outHandled = true;
        if (lookupTypeOrValPackLen(tt->lhsType, packs, outPackLen)) {
            return true;
        }
        if (tt->hasRhsType && lookupTypeOrValPackLen(tt->rhsType, packs, outPackLen)) {
            return true;
        }
        return checkPackLengthInTypeList(tt->extraArgs, packs, outPackLen);
    }
    return checkRequirementPack(expr, packs, outPackLen);
}

bool checkPackLengthCallOrMember(const compiler::parse::Expr* expr, const detail::PackBindings& packs,
    size_t& outPackLen, std::vector<const compiler::parse::Expr*>& work, bool& outHandled)
{
    const auto* call = dynamic_cast<const compiler::parse::CallExpr*>(expr);
    if (call != nullptr) {
        outHandled = true;
        if (checkPackLengthInTypeList(call->templateArgs, packs, outPackLen)) {
            return true;
        }
        for (size_t i = call->args.size(); i > 0u; --i) {
            work.push_back(call->args[i - 1u]);
        }
        work.push_back(call->calleeExpr);
        return false;
    }
    const auto* mem = dynamic_cast<const compiler::parse::MemberExpr*>(expr);
    if (mem != nullptr) {
        outHandled = true;
        if (checkPackLengthInTypeList(mem->templateArgs, packs, outPackLen)) {
            return true;
        }
        work.push_back(mem->base);
        return false;
    }
    const auto* ne = dynamic_cast<const compiler::parse::NewExpr*>(expr);
    if (ne != nullptr) {
        outHandled = true;
        if (lookupTypeOrValPackLen(ne->allocType, packs, outPackLen)) {
            return true;
        }
        for (size_t i = ne->args.size(); i > 0u; --i) {
            work.push_back(ne->args[i - 1u]);
        }
        if (ne->placementAddr != nullptr) {
            work.push_back(ne->placementAddr);
        }
    }
    return false;
}

bool checkPackLengthTypeExprChildren(const compiler::parse::Expr* expr, const detail::PackBindings& packs,
    size_t& outPackLen, std::vector<const compiler::parse::Expr*>& work, bool& outHandled)
{
    outHandled       = false;
    const auto* cast = dynamic_cast<const compiler::parse::CastExpr*>(expr);
    if (cast != nullptr) {
        outHandled = true;
        if (lookupTypeOrValPackLen(cast->targetType, packs, outPackLen)) {
            return true;
        }
        work.push_back(cast->expr);
        return false;
    }
    const auto* sz = dynamic_cast<const compiler::parse::SizeofExpr*>(expr);
    if (sz != nullptr) {
        outHandled = true;
        if (sz->isType) {
            return lookupTypeOrValPackLen(sz->queryType, packs, outPackLen);
        }
        work.push_back(sz->queryExpr);
        return false;
    }
    return checkPackLengthCallOrMember(expr, packs, outPackLen, work, outHandled);
}

void pushPackExprChildren(const compiler::parse::Expr* expr, std::vector<const compiler::parse::Expr*>& work)
{
    const auto* un   = dynamic_cast<const compiler::parse::UnaryExpr*>(expr);
    const auto* inc  = dynamic_cast<const compiler::parse::IncDecExpr*>(expr);
    const auto* bin  = dynamic_cast<const compiler::parse::BinaryExpr*>(expr);
    const auto* tern = dynamic_cast<const compiler::parse::TernaryExpr*>(expr);
    const auto* sub  = dynamic_cast<const compiler::parse::SubscriptExpr*>(expr);
    const auto* il   = dynamic_cast<const compiler::parse::InitListExpr*>(expr);
    const auto* nx   = dynamic_cast<const compiler::parse::NoexceptExpr*>(expr);
    const auto* pe   = dynamic_cast<const compiler::parse::PackExpansionExpr*>(expr);
    if (un != nullptr) {
        work.push_back(un->operand);
    } else if (inc != nullptr) {
        work.push_back(inc->operand);
    } else if (bin != nullptr) {
        work.push_back(bin->rhs);
        work.push_back(bin->lhs);
    } else if (tern != nullptr) {
        work.push_back(tern->elseExpr);
        work.push_back(tern->thenExpr);
        work.push_back(tern->condition);
    } else if (sub != nullptr) {
        work.push_back(sub->index);
        work.push_back(sub->base);
    } else if (il != nullptr) {
        for (size_t i = il->elements.size(); i > 0u; --i) {
            work.push_back(il->elements[i - 1u]);
        }
    } else if (nx != nullptr) {
        work.push_back(nx->operand);
    } else if (pe != nullptr) {
        work.push_back(pe->pattern);
    } else {
        // Leaf or unrelated expression kind.
    }
}

namespace {

// ---------- Iterative NTTP materialization & AST cloning engine ----------

std::vector<std::string> splitTopLevelBraces(const std::string& body)
{
    std::vector<std::string> entries;
    size_t pos = 0u;
    while (pos < body.size()) {
        size_t depth = 0u;
        size_t end   = pos;
        while (end < body.size()) {
            const char ch = body[end];
            if (ch == '{') {
                ++depth;
            } else if ((ch == '}') && (depth > 0u)) {
                --depth;
            } else if ((ch == ',') && (depth == 0u)) {
                break;
            } else {
                // Continue scanning current entry.
            }
            ++end;
        }
        entries.push_back(body.substr(pos, end - pos));
        pos = end + 1u;
    }
    return entries;
}

} // namespace

compiler::parse::Expr* keepExpr(compiler::parse::TranslationUnit* owner, std::unique_ptr<compiler::parse::Expr> ptr)
{
    compiler::parse::Expr* raw = ptr.get();
    owner->synthesizedNodes.push_back(std::move(ptr));
    return raw;
}

compiler::parse::Stmt* keepStmt(compiler::parse::TranslationUnit* owner, std::unique_ptr<compiler::parse::Stmt> ptr)
{
    compiler::parse::Stmt* raw = ptr.get();
    owner->synthesizedNodes.push_back(std::move(ptr));
    return raw;
}

compiler::parse::Expr* makeFloatLiteralFromNttp(
    const std::string& sym, compiler::diag::SourceLocation loc, compiler::parse::TranslationUnit* owner)
{
    const bool isF32 = (sym.back() == 'f');
    uint64_t bits    = 0u;
    if (!parseU64Exact(std::string_view(sym).substr(9u, sym.size() - 10u), bits)) {
        bits = 0u;
    }
    auto fl       = std::make_unique<compiler::parse::FloatLiteralExpr>();
    fl->location  = loc;
    fl->value     = std::bit_cast<double>(bits);
    fl->isFloat32 = isF32;
    fl->richType  = compiler::parse::Type::fromTypeKind(
        isF32 ? compiler::parse::TypeKind::Float32 : compiler::parse::TypeKind::Float64);
    fl->inferredType = fl->richType.toTypeKind();
    return keepExpr(owner, std::move(fl));
}

namespace {

struct NttpSlot {
    std::string text;
    compiler::parse::Expr** dst { nullptr };
};

struct NttpCtx {
    compiler::diag::SourceLocation loc;
    compiler::parse::TranslationUnit* owner { nullptr };
    std::vector<NttpSlot>& work;
};

void expandNttpAggregateSlot(const NttpSlot& slot, const NttpCtx& ctx, bool isStruct)
{
    const std::string& text = slot.text;
    const size_t brace      = text.find('{');
    const size_t endBrace   = text.rfind('}');
    if ((brace == std::string::npos) || (endBrace == std::string::npos) || (endBrace < brace)) {
        auto il      = std::make_unique<compiler::parse::IntLiteralExpr>();
        il->location = ctx.loc;
        int64_t val  = 0;
        if (!parseI64Exact(text, val)) {
            val = 0;
        }
        il->value = val;
        *slot.dst = keepExpr(ctx.owner, std::move(il));
        return;
    }
    auto il      = std::make_unique<compiler::parse::InitListExpr>();
    il->location = ctx.loc;
    if (isStruct) {
        il->typeName            = text.substr(9u, brace - 9u);
        il->richType.base       = compiler::parse::BaseTypeKind::Struct;
        il->richType.structName = il->typeName;
        il->inferredType        = compiler::parse::TypeKind::Int64;
    }
    const std::vector<std::string> rawEntries = splitTopLevelBraces(text.substr(brace + 1u, endBrace - brace - 1u));
    std::vector<std::string> values;
    for (const std::string& entry : rawEntries) {
        if (isStruct) {
            const size_t eq = entry.find('=');
            if (eq != std::string::npos) {
                il->designators.push_back(entry.substr(0u, eq));
                values.push_back(entry.substr(eq + 1u));
            }
        } else if (!entry.empty()) {
            values.push_back(entry);
        } else {
            // Skip empty array entry.
        }
    }
    il->elements.assign(values.size(), nullptr);
    for (size_t i = 0u; i < values.size(); ++i) {
        NttpSlot child;
        child.text = std::move(values[i]);
        child.dst  = &il->elements[i];
        ctx.work.push_back(std::move(child));
    }
    *slot.dst = keepExpr(ctx.owner, std::move(il));
}

} // namespace

compiler::parse::Expr* parseNttpExpr(
    const std::string& sym, compiler::diag::SourceLocation loc, compiler::parse::TranslationUnit* owner)
{
    compiler::parse::Expr* root = nullptr;
    std::vector<NttpSlot> work;
    work.push_back(NttpSlot { .text = sym, .dst = &root });
    const NttpCtx ctx { .loc = loc, .owner = owner, .work = work };
    while (!work.empty()) {
        NttpSlot item = std::move(work.back());
        work.pop_back();
        if (item.text == "__nttp_null") {
            auto nl           = std::make_unique<compiler::parse::NullLiteralExpr>();
            nl->location      = loc;
            nl->richType.base = compiler::parse::BaseTypeKind::NullPtr;
            *item.dst         = keepExpr(owner, std::move(nl));
        } else if (item.text.starts_with("__nttp_f:") && (item.text.size() > 10u)) {
            *item.dst = makeFloatLiteralFromNttp(item.text, loc, owner);
        } else if (item.text.starts_with("__nttp_a:{")) {
            expandNttpAggregateSlot(item, ctx, false);
        } else if (item.text.starts_with("__nttp_s:")) {
            expandNttpAggregateSlot(item, ctx, true);
        } else {
            auto il      = std::make_unique<compiler::parse::IntLiteralExpr>();
            il->location = loc;
            int64_t val  = 0;
            if (!parseI64Exact(item.text, val)) {
                val = 0;
            }
            il->value = val;
            *item.dst = keepExpr(owner, std::move(il));
        }
    }
    return root;
}

/// @endcond

} // namespace detail
} // namespace compiler::sema
