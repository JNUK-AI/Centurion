/**
 * @file SemaTemplateDeductCloneExpr.cpp
 * @brief Template AST expression cloning and fold expansion.
 */
#include "SemaTemplateDeductInternal.hpp"

namespace compiler::sema {
namespace detail {

/// @cond INTERNAL

std::shared_ptr<const CloneEnv> makeCloneEnv(const TypeMap& types, const ValMap& vals, const detail::PackBindings* p)
{
    auto env          = std::make_shared<CloneEnv>();
    env->typeBindings = types;
    env->valBindings  = vals;
    if (p != nullptr) {
        env->hasPacks = true;
        env->packs    = *p;
    }
    return env;
}

std::shared_ptr<const CloneEnv> makePackElementEnv(size_t k, size_t packLen, const CloneEnv& base)
{
    auto local      = std::make_shared<CloneEnv>();
    local->hasPacks = true;
    detail::bindPackElement(k, packLen, base.typeBindings, base.valBindings, base.packs, local->typeBindings,
        local->valBindings, local->packs);
    return local;
}

void enqueueExpr(CloneState& state, const std::shared_ptr<const CloneEnv>& env, const compiler::parse::Expr* src,
    compiler::parse::Expr*& dst)
{
    if (src == nullptr) {
        dst = nullptr;
        return;
    }
    CloneWork w;
    w.env     = env;
    w.srcExpr = src;
    w.dstExpr = &dst;
    state.worklist.push_back(std::move(w));
}

void enqueueStmt(CloneState& state, const std::shared_ptr<const CloneEnv>& env, const compiler::parse::Stmt* src,
    compiler::parse::Stmt*& dst)
{
    if (src == nullptr) {
        dst = nullptr;
        return;
    }
    CloneWork w;
    w.env     = env;
    w.srcStmt = src;
    w.dstStmt = &dst;
    state.worklist.push_back(std::move(w));
}

void enqueueCompoundStmt(CloneState& state, const std::shared_ptr<const CloneEnv>& env,
    const compiler::parse::Stmt* src, compiler::parse::CompoundStmt*& dst)
{
    if (src == nullptr) {
        dst = nullptr;
        return;
    }
    CloneWork w;
    w.env         = env;
    w.srcStmt     = src;
    w.dstCompound = &dst;
    state.worklist.push_back(std::move(w));
}

std::vector<PlannedExpr> planExpandedExprList(
    const std::vector<compiler::parse::Expr*>& exprs, const std::shared_ptr<const CloneEnv>& env)
{
    std::vector<PlannedExpr> plan;
    for (const compiler::parse::Expr* e : exprs) {
        const auto* pe = dynamic_cast<const compiler::parse::PackExpansionExpr*>(e);
        if ((pe != nullptr) && env->hasPacks) {
            size_t packLen = 0u;
            if (detail::findPackLengthInExpr(pe->pattern, env->packs, packLen)) {
                for (size_t k = 0u; k < packLen; ++k) {
                    PlannedExpr item;
                    item.src = pe->pattern;
                    item.env = makePackElementEnv(k, packLen, *env);
                    plan.push_back(std::move(item));
                }
                continue;
            }
        }
        PlannedExpr item;
        item.src = e;
        item.env = env;
        plan.push_back(std::move(item));
    }
    return plan;
}

void enqueueExpandedExprList(CloneState& state, const std::shared_ptr<const CloneEnv>& env,
    const std::vector<compiler::parse::Expr*>& exprs, std::vector<compiler::parse::Expr*>& outVec)
{
    const std::vector<PlannedExpr> plan = planExpandedExprList(exprs, env);
    outVec.assign(plan.size(), nullptr);
    for (size_t i = 0u; i < plan.size(); ++i) {
        enqueueExpr(state, plan[i].env, plan[i].src, outVec[i]);
    }
}

namespace {

compiler::parse::Expr* makeEmptyFoldExpr(const compiler::parse::FoldExpr* fe, compiler::parse::TranslationUnit* owner)
{
    if (fe->op == compiler::parse::BinaryOp::LogicalAnd) {
        auto b      = std::make_unique<compiler::parse::BoolLiteralExpr>();
        b->location = fe->location;
        b->value    = true;
        return keepExpr(owner, std::move(b));
    }
    if (fe->op == compiler::parse::BinaryOp::LogicalOr) {
        auto b      = std::make_unique<compiler::parse::BoolLiteralExpr>();
        b->location = fe->location;
        b->value    = false;
        return keepExpr(owner, std::move(b));
    }
    auto zero            = std::make_unique<compiler::parse::IntLiteralExpr>();
    zero->location       = fe->location;
    zero->value          = 0;
    auto voidCast        = std::make_unique<compiler::parse::CastExpr>();
    voidCast->location   = fe->location;
    voidCast->kind       = compiler::parse::CastKind::Static;
    voidCast->targetType = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
    voidCast->expr       = keepExpr(owner, std::move(zero));
    return keepExpr(owner, std::move(voidCast));
}

struct FoldTreeSpec {
    const compiler::parse::FoldExpr* fe { nullptr };
    const compiler::parse::Expr* packExpr { nullptr };
    const compiler::parse::Expr* initExpr { nullptr };
    size_t packLen { 0u };
    std::shared_ptr<const CloneEnv> env;
};

compiler::parse::BinaryExpr* makeFoldBinaryNode(CloneState& state, const compiler::parse::FoldExpr* fe)
{
    auto bin                         = std::make_unique<compiler::parse::BinaryExpr>();
    bin->location                    = fe->location;
    bin->op                          = fe->op;
    compiler::parse::BinaryExpr* raw = bin.get();
    state.owner->synthesizedNodes.push_back(std::move(bin));
    return raw;
}

void enqueueFoldPackElem(CloneState& state, const FoldTreeSpec& spec, size_t idx, compiler::parse::Expr*& dst)
{
    enqueueExpr(state, makePackElementEnv(idx, spec.packLen, *spec.env), spec.packExpr, dst);
}

void enqueueLeftFoldTree(CloneState& state, const FoldTreeSpec& spec, compiler::parse::Expr*& dst)
{
    if ((spec.packLen == 1u) && (spec.initExpr == nullptr)) {
        enqueueFoldPackElem(state, spec, 0u, dst);
        return;
    }
    compiler::parse::BinaryExpr* acc = makeFoldBinaryNode(state, spec.fe);
    size_t startIdx                  = 0u;
    if (spec.initExpr != nullptr) {
        enqueueExpr(state, spec.env, spec.initExpr, acc->lhs);
        enqueueFoldPackElem(state, spec, 0u, acc->rhs);
        startIdx = 1u;
    } else {
        enqueueFoldPackElem(state, spec, 0u, acc->lhs);
        enqueueFoldPackElem(state, spec, 1u, acc->rhs);
        startIdx = 2u;
    }
    for (size_t k = startIdx; k < spec.packLen; ++k) {
        compiler::parse::BinaryExpr* next = makeFoldBinaryNode(state, spec.fe);
        next->lhs                         = acc;
        enqueueFoldPackElem(state, spec, k, next->rhs);
        acc = next;
    }
    dst = acc;
}

void enqueueRightFoldTree(CloneState& state, const FoldTreeSpec& spec, compiler::parse::Expr*& dst)
{
    if ((spec.packLen == 1u) && (spec.initExpr == nullptr)) {
        enqueueFoldPackElem(state, spec, 0u, dst);
        return;
    }
    compiler::parse::Expr** tailSlot = &dst;
    const size_t binCount            = (spec.initExpr != nullptr) ? spec.packLen : (spec.packLen - 1u);
    for (size_t k = 0u; k < binCount; ++k) {
        compiler::parse::BinaryExpr* raw = makeFoldBinaryNode(state, spec.fe);
        *tailSlot                        = raw;
        enqueueFoldPackElem(state, spec, k, raw->lhs);
        tailSlot = &raw->rhs;
    }
    if (spec.initExpr != nullptr) {
        enqueueExpr(state, spec.env, spec.initExpr, *tailSlot);
    } else {
        enqueueFoldPackElem(state, spec, spec.packLen - 1u, *tailSlot);
    }
}

} // namespace

void enqueueFoldExpr(CloneState& state, const std::shared_ptr<const CloneEnv>& env, const compiler::parse::FoldExpr* fe,
    compiler::parse::Expr*& dst)
{
    const compiler::parse::Expr* packExpr = fe->pattern;
    const compiler::parse::Expr* initExpr = fe->init;
    bool isLeftAssoc                      = fe->isLeftFold;
    size_t packLen                        = 0u;
    bool foundPack                        = false;
    if (env->hasPacks) {
        foundPack = detail::findPackLengthInExpr(packExpr, env->packs, packLen);
    }
    if (!foundPack && (fe->init != nullptr) && env->hasPacks
        && detail::findPackLengthInExpr(fe->init, env->packs, packLen)) {
        packExpr    = fe->init;
        initExpr    = fe->pattern;
        isLeftAssoc = false;
        foundPack   = true;
    }
    if (!foundPack) {
        auto n = std::make_unique<compiler::parse::FoldExpr>(*fe);
        enqueueExpr(state, env, fe->pattern, n->pattern);
        if (fe->init != nullptr) {
            enqueueExpr(state, env, fe->init, n->init);
        }
        dst = keepExpr(state.owner, std::move(n));
        return;
    }
    if (packLen == 0u) {
        if (initExpr != nullptr) {
            enqueueExpr(state, env, initExpr, dst);
            return;
        }
        dst = makeEmptyFoldExpr(fe, state.owner);
        return;
    }
    FoldTreeSpec spec;
    spec.fe       = fe;
    spec.packExpr = packExpr;
    spec.initExpr = initExpr;
    spec.packLen  = packLen;
    spec.env      = env;
    if (isLeftAssoc) {
        enqueueLeftFoldTree(state, spec, dst);
    } else {
        enqueueRightFoldTree(state, spec, dst);
    }
}

bool tryCloneLiteralOrThisExpr(
    const compiler::parse::Expr* expr, compiler::parse::TranslationUnit* owner, compiler::parse::Expr** dst)
{
    const auto* il = dynamic_cast<const compiler::parse::IntLiteralExpr*>(expr);
    if (il != nullptr) {
        *dst = keepExpr(owner, std::make_unique<compiler::parse::IntLiteralExpr>(*il));
        return true;
    }
    const auto* fl = dynamic_cast<const compiler::parse::FloatLiteralExpr*>(expr);
    if (fl != nullptr) {
        *dst = keepExpr(owner, std::make_unique<compiler::parse::FloatLiteralExpr>(*fl));
        return true;
    }
    const auto* bl = dynamic_cast<const compiler::parse::BoolLiteralExpr*>(expr);
    if (bl != nullptr) {
        *dst = keepExpr(owner, std::make_unique<compiler::parse::BoolLiteralExpr>(*bl));
        return true;
    }
    const auto* nl = dynamic_cast<const compiler::parse::NullLiteralExpr*>(expr);
    if (nl != nullptr) {
        *dst = keepExpr(owner, std::make_unique<compiler::parse::NullLiteralExpr>(*nl));
        return true;
    }
    const auto* sl = dynamic_cast<const compiler::parse::StringLiteralExpr*>(expr);
    if (sl != nullptr) {
        *dst = keepExpr(owner, std::make_unique<compiler::parse::StringLiteralExpr>(*sl));
        return true;
    }
    const auto* te = dynamic_cast<const compiler::parse::ThisExpr*>(expr);
    if (te != nullptr) {
        *dst = keepExpr(owner, std::make_unique<compiler::parse::ThisExpr>(*te));
        return true;
    }
    return false;
}

namespace {

/**
 * @brief Apply integer argument width and sign during substitution [temp.arg.nontype].
 * @param literal Cloned integer expression.
 * @param env Active template bindings.
 * @param name Parameter name.
 * @satisfies REQ-CPP23-13-03-L17
 */
void applyBoundIntegerType(compiler::parse::IntLiteralExpr& literal, const CloneEnv& env, const std::string& name)
{
    const TypeMap::const_iterator bound = env.packs.wideIntegers.find(name);
    if (bound != env.packs.wideIntegers.end()) {
        literal.is64Bit    = bound->second.scalarSizeBytes() == 8u;
        literal.isUnsigned = bound->second.isUnsigned();
        literal.isLongLong = bound->second.isLongLong;
    }
}

void cloneDeclRefExpr(const compiler::parse::DeclRefExpr* ref, const CloneEnv& env,
    compiler::parse::TranslationUnit* owner, compiler::parse::Expr** dst)
{
    if (env.hasPacks) {
        const std::unordered_map<std::string, std::string>::const_iterator rit
            = env.packs.exprNameRemap.find(ref->name);
        if (rit != env.packs.exprNameRemap.end()) {
            auto n  = std::make_unique<compiler::parse::DeclRefExpr>(*ref);
            n->name = rit->second;
            *dst    = keepExpr(owner, std::move(n));
            return;
        }
    }
    if (env.valBindings.contains(ref->name)) {
        const TypeMap::const_iterator tit = env.typeBindings.find(ref->name);
        if ((tit != env.typeBindings.end()) && detail::isSymbolicNonTypeArg(tit->second)) {
            const std::string& sym = tit->second.structName;
            if (sym.starts_with("__nttp_f:") && (sym.size() > 10u)) {
                *dst = makeFloatLiteralFromNttp(sym, ref->location, owner);
                return;
            }
            if (sym.starts_with("__nttp_s:") || sym.starts_with("__nttp_a:") || (sym == "__nttp_null")) {
                *dst = parseNttpExpr(sym, ref->location, owner);
                return;
            }
            auto n  = std::make_unique<compiler::parse::DeclRefExpr>(*ref);
            n->name = sym;
            *dst    = keepExpr(owner, std::move(n));
            return;
        }
    }
    const ValMap::const_iterator vit = env.valBindings.find(ref->name);
    if (vit != env.valBindings.end()) {
        auto n      = std::make_unique<compiler::parse::IntLiteralExpr>();
        n->location = ref->location;
        n->value    = vit->second;
        applyBoundIntegerType(*n, env, ref->name);
        *dst = keepExpr(owner, std::move(n));
        return;
    }
    *dst = keepExpr(owner, std::make_unique<compiler::parse::DeclRefExpr>(*ref));
}

bool cloneQualifiedRefExpr(CloneState& state, const CloneWork& item, const compiler::parse::QualifiedRefExpr* qref)
{
    auto n = std::make_unique<compiler::parse::QualifiedRefExpr>(*qref);
    n->resolvedQualifiedName.clear();
    n->isConceptId   = false;
    n->conceptValue  = false;
    n->hasConstValue = false;
    n->constValue    = 0;
    bool firstFlag   = false;
    if (!qref->scopeHasTemplateArgs.empty()) {
        firstFlag = qref->scopeHasTemplateArgs[0];
    }
    const bool firstNonEmpty     = !qref->scopeTemplateArgs.empty() && !qref->scopeTemplateArgs[0].empty();
    const bool hasFirstScopeArgs = firstFlag || firstNonEmpty;
    if (!qref->scopes.empty() && !hasFirstScopeArgs) {
        const TypeMap::const_iterator sit = item.env->typeBindings.find(qref->scopes[0]);
        if ((sit != item.env->typeBindings.end()) && (sit->second.base == compiler::parse::BaseTypeKind::Struct)) {
            n->scopes[0] = sit->second.structName;
        }
    }
    n->scopeHasTemplateArgs.resize(n->scopeTemplateArgs.size(), false);
    for (size_t i = 0u; i < n->scopeTemplateArgs.size(); ++i) {
        const bool flagSet         = (i < qref->scopeHasTemplateArgs.size()) && (qref->scopeHasTemplateArgs[i]);
        const bool had             = flagSet || !qref->scopeTemplateArgs[i].empty();
        n->scopeTemplateArgs[i]    = detail::expandTypeList(qref->scopeTemplateArgs[i], item.env->typeBindings,
               item.env->packPtr(), &item.env->valBindings, state.owner);
        n->scopeHasTemplateArgs[i] = had;
    }
    const bool hadTerm = qref->hasTemplateArgs || !qref->templateArgs.empty();
    n->templateArgs    = detail::expandTypeList(
        qref->templateArgs, item.env->typeBindings, item.env->packPtr(), &item.env->valBindings, state.owner);
    n->hasTemplateArgs = hadTerm;
    enqueueExpr(state, item.env, qref->scopeDecltypeExpr, n->scopeDecltypeExpr);
    *item.dstExpr = keepExpr(state.owner, std::move(n));
    return true;
}

} // namespace

bool tryCloneDeclOrQualRefExpr(CloneState& state, const CloneWork& item)
{
    const auto* ref = dynamic_cast<const compiler::parse::DeclRefExpr*>(item.srcExpr);
    if (ref != nullptr) {
        cloneDeclRefExpr(ref, *item.env, state.owner, item.dstExpr);
        return true;
    }
    const auto* qref = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(item.srcExpr);
    if (qref != nullptr) {
        return cloneQualifiedRefExpr(state, item, qref);
    }
    return false;
}

namespace {

template <typename NodeT, typename FieldFn>
bool tryCloneUnaryNode(CloneState& state, const CloneWork& item, FieldFn fieldFn)
{
    const auto* src = dynamic_cast<const NodeT*>(item.srcExpr);
    if (src == nullptr) {
        return false;
    }
    auto n = std::make_unique<NodeT>(*src);
    enqueueExpr(state, item.env, fieldFn(src), fieldFn(n.get()));
    *item.dstExpr = keepExpr(state.owner, std::move(n));
    return true;
}

} // namespace

bool tryCloneSimpleUnaryOrBinaryExpr(CloneState& state, const CloneWork& item)
{
    if (tryCloneUnaryNode<compiler::parse::NoexceptExpr>(state, item, [](auto* x) -> auto& { return x->operand; })) {
        return true;
    }
    if (tryCloneUnaryNode<compiler::parse::PackExpansionExpr>(
            state, item, [](auto* x) -> auto& { return x->pattern; })) {
        return true;
    }
    if (tryCloneUnaryNode<compiler::parse::UnaryExpr>(state, item, [](auto* x) -> auto& { return x->operand; })) {
        return true;
    }
    if (tryCloneUnaryNode<compiler::parse::IncDecExpr>(state, item, [](auto* x) -> auto& { return x->operand; })) {
        return true;
    }
    if (tryCloneUnaryNode<compiler::parse::AutoDecayExpr>(state, item, [](auto* x) -> auto& { return x->operand; })) {
        return true;
    }
    if (tryCloneUnaryNode<compiler::parse::CoYieldExpr>(state, item, [](auto* x) -> auto& { return x->value; })) {
        return true;
    }
    if (tryCloneUnaryNode<compiler::parse::CoAwaitExpr>(state, item, [](auto* x) -> auto& { return x->operand; })) {
        return true;
    }
    if (tryCloneUnaryNode<compiler::parse::ThrowExpr>(state, item, [](auto* x) -> auto& { return x->value; })) {
        return true;
    }
    if (tryCloneUnaryNode<compiler::parse::DeleteExpr>(state, item, [](auto* x) -> auto& { return x->operand; })) {
        return true;
    }
    const auto* bin = dynamic_cast<const compiler::parse::BinaryExpr*>(item.srcExpr);
    if (bin != nullptr) {
        auto n = std::make_unique<compiler::parse::BinaryExpr>(*bin);
        enqueueExpr(state, item.env, bin->lhs, n->lhs);
        enqueueExpr(state, item.env, bin->rhs, n->rhs);
        *item.dstExpr = keepExpr(state.owner, std::move(n));
        return true;
    }
    const auto* tern = dynamic_cast<const compiler::parse::TernaryExpr*>(item.srcExpr);
    if (tern != nullptr) {
        auto n = std::make_unique<compiler::parse::TernaryExpr>(*tern);
        enqueueExpr(state, item.env, tern->condition, n->condition);
        enqueueExpr(state, item.env, tern->thenExpr, n->thenExpr);
        enqueueExpr(state, item.env, tern->elseExpr, n->elseExpr);
        *item.dstExpr = keepExpr(state.owner, std::move(n));
        return true;
    }
    return false;
}

bool tryCloneTypeCastOrSizeofExpr(CloneState& state, const CloneWork& item)
{
    const CloneEnv& env = *item.env;
    const auto* cast    = dynamic_cast<const compiler::parse::CastExpr*>(item.srcExpr);
    if (cast != nullptr) {
        auto n = std::make_unique<compiler::parse::CastExpr>(*cast);
        n->targetType
            = detail::substituteType(cast->targetType, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
        enqueueExpr(state, item.env, cast->expr, n->expr);
        *item.dstExpr = keepExpr(state.owner, std::move(n));
        return true;
    }
    const auto* sz = dynamic_cast<const compiler::parse::SizeofExpr*>(item.srcExpr);
    if (sz != nullptr) {
        auto n = std::make_unique<compiler::parse::SizeofExpr>(*sz);
        if (sz->isPackSize && env.hasPacks) {
            size_t packSize = 0u;
            if (lookupPackSize(sz->packName, env.packs, packSize)) {
                n->computedSize = static_cast<uint64_t>(packSize);
            }
            *item.dstExpr = keepExpr(state.owner, std::move(n));
            return true;
        }
        n->queryType
            = detail::substituteType(sz->queryType, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
        enqueueExpr(state, item.env, sz->queryExpr, n->queryExpr);
        *item.dstExpr = keepExpr(state.owner, std::move(n));
        return true;
    }
    const auto* dc = dynamic_cast<const compiler::parse::DynamicCastExpr*>(item.srcExpr);
    if (dc != nullptr) {
        auto n = std::make_unique<compiler::parse::DynamicCastExpr>(*dc);
        n->targetType
            = detail::substituteType(dc->targetType, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
        enqueueExpr(state, item.env, dc->expr, n->expr);
        *item.dstExpr = keepExpr(state.owner, std::move(n));
        return true;
    }
    const auto* ti = dynamic_cast<const compiler::parse::TypeidExpr*>(item.srcExpr);
    if (ti != nullptr) {
        auto n = std::make_unique<compiler::parse::TypeidExpr>(*ti);
        n->queryType
            = detail::substituteType(ti->queryType, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
        enqueueExpr(state, item.env, ti->queryExpr, n->queryExpr);
        *item.dstExpr = keepExpr(state.owner, std::move(n));
        return true;
    }
    return false;
}

bool tryCloneTypeQueryOrVaExpr(CloneState& state, const CloneWork& item)
{
    const CloneEnv& env = *item.env;
    const auto* al      = dynamic_cast<const compiler::parse::AlignofExpr*>(item.srcExpr);
    if (al != nullptr) {
        auto n = std::make_unique<compiler::parse::AlignofExpr>(*al);
        n->queryType
            = detail::substituteType(al->queryType, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
        *item.dstExpr = keepExpr(state.owner, std::move(n));
        return true;
    }
    const auto* tt = dynamic_cast<const compiler::parse::TypeTraitExpr*>(item.srcExpr);
    if (tt != nullptr) {
        auto n = std::make_unique<compiler::parse::TypeTraitExpr>(*tt);
        n->lhsType
            = detail::substituteType(tt->lhsType, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
        if (tt->hasRhsType) {
            n->rhsType
                = detail::substituteType(tt->rhsType, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
        }
        if (!tt->extraArgs.empty()) {
            n->extraArgs
                = detail::expandTypeList(tt->extraArgs, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
        }
        *item.dstExpr = keepExpr(state.owner, std::move(n));
        return true;
    }
    const auto* off = dynamic_cast<const compiler::parse::OffsetofExpr*>(item.srcExpr);
    if (off != nullptr) {
        auto n = std::make_unique<compiler::parse::OffsetofExpr>(*off);
        n->targetType
            = detail::substituteType(off->targetType, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
        *item.dstExpr = keepExpr(state.owner, std::move(n));
        return true;
    }
    const auto* va = dynamic_cast<const compiler::parse::BuiltinVaExpr*>(item.srcExpr);
    if (va != nullptr) {
        auto n = std::make_unique<compiler::parse::BuiltinVaExpr>(*va);
        n->targetType
            = detail::substituteType(va->targetType, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
        enqueueExpr(state, item.env, va->listExpr, n->listExpr);
        enqueueExpr(state, item.env, va->secondExpr, n->secondExpr);
        *item.dstExpr = keepExpr(state.owner, std::move(n));
        return true;
    }
    return false;
}

namespace {

bool tryCloneSymbolicCallExpr(CloneState& state, const CloneWork& item, const compiler::parse::CallExpr* call)
{
    const CloneEnv& env = *item.env;
    if (!call->templateArgs.empty() || call->hasTemplateArgs || !env.valBindings.contains(call->callee)) {
        return false;
    }
    const TypeMap::const_iterator tit = env.typeBindings.find(call->callee);
    if ((tit == env.typeBindings.end()) || !detail::isSymbolicNonTypeArg(tit->second)) {
        return false;
    }
    auto n    = std::make_unique<compiler::parse::CallExpr>(*call);
    n->callee = tit->second.structName;
    enqueueExpr(state, item.env, call->calleeExpr, n->calleeExpr);
    enqueueExpandedExprList(state, item.env, call->args, n->args);
    *item.dstExpr = keepExpr(state.owner, std::move(n));
    return true;
}

bool tryCloneTypeCtorCallExpr(CloneState& state, const CloneWork& item, const compiler::parse::CallExpr* call)
{
    const CloneEnv& env = *item.env;
    if ((call->args.size() > 1u) || !call->templateArgs.empty() || call->hasTemplateArgs) {
        return false;
    }
    const TypeMap::const_iterator tit = env.typeBindings.find(call->callee);
    if (tit == env.typeBindings.end()) {
        return false;
    }
    if ((tit->second.base == compiler::parse::BaseTypeKind::Struct) && (tit->second.pointerDepth == 0u)) {
        auto n          = std::make_unique<compiler::parse::CallExpr>(*call);
        n->callee       = tit->second.structName;
        const auto* ref = dynamic_cast<const compiler::parse::DeclRefExpr*>(call->calleeExpr);
        if (ref != nullptr) {
            auto rcopy    = std::make_unique<compiler::parse::DeclRefExpr>(*ref);
            rcopy->name   = tit->second.structName;
            n->calleeExpr = keepExpr(state.owner, std::move(rcopy));
        } else {
            enqueueExpr(state, item.env, call->calleeExpr, n->calleeExpr);
        }
        enqueueExpandedExprList(state, item.env, call->args, n->args);
        *item.dstExpr = keepExpr(state.owner, std::move(n));
        return true;
    }
    auto castNode        = std::make_unique<compiler::parse::CastExpr>();
    castNode->location   = call->location;
    castNode->kind       = compiler::parse::CastKind::Static;
    castNode->targetType = tit->second;
    if (call->args.empty()) {
        auto zero      = std::make_unique<compiler::parse::IntLiteralExpr>();
        zero->location = call->location;
        zero->value    = 0;
        castNode->expr = keepExpr(state.owner, std::move(zero));
    } else {
        enqueueExpr(state, item.env, call->args[0], castNode->expr);
    }
    *item.dstExpr = keepExpr(state.owner, std::move(castNode));
    return true;
}

} // namespace

void cloneCallExpr(CloneState& state, const CloneWork& item, const compiler::parse::CallExpr* call)
{
    if (tryCloneSymbolicCallExpr(state, item, call) || tryCloneTypeCtorCallExpr(state, item, call)) {
        return;
    }
    const CloneEnv& env = *item.env;
    auto n              = std::make_unique<compiler::parse::CallExpr>(*call);
    n->templateArgs
        = detail::expandTypeList(call->templateArgs, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
    n->hasTemplateArgs = call->hasTemplateArgs || !call->templateArgs.empty();
    enqueueExpr(state, item.env, call->calleeExpr, n->calleeExpr);
    enqueueExpandedExprList(state, item.env, call->args, n->args);
    *item.dstExpr = keepExpr(state.owner, std::move(n));
}

/// @endcond

} // namespace detail
} // namespace compiler::sema
