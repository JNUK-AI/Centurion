/**
 * @file SemaTemplateDeductCloneStmt.cpp
 * @brief Template AST init-list, lambda, and statement cloning worklist.
 */
#include "SemaTemplateDeductInternal.hpp"

namespace compiler::sema {
namespace detail {

/// @cond INTERNAL

namespace {

bool tryCloneAccessOrCallExpr(CloneState& state, const CloneWork& item)
{
    const CloneEnv& env = *item.env;
    const auto* mem     = dynamic_cast<const compiler::parse::MemberExpr*>(item.srcExpr);
    if (mem != nullptr) {
        auto n = std::make_unique<compiler::parse::MemberExpr>(*mem);
        n->templateArgs
            = detail::expandTypeList(mem->templateArgs, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
        n->hasTemplateArgs = mem->hasTemplateArgs || !n->templateArgs.empty();
        enqueueExpr(state, item.env, mem->base, n->base);
        *item.dstExpr = keepExpr(state.owner, std::move(n));
        return true;
    }
    const auto* sub = dynamic_cast<const compiler::parse::SubscriptExpr*>(item.srcExpr);
    if (sub != nullptr) {
        auto n = std::make_unique<compiler::parse::SubscriptExpr>(*sub);
        enqueueExpr(state, item.env, sub->base, n->base);
        if (!sub->indices.empty() && (sub->index == nullptr)) {
            enqueueExpr(state, item.env, sub->indices[0], n->index);
        } else {
            enqueueExpr(state, item.env, sub->index, n->index);
        }
        n->indices.assign(sub->indices.size(), nullptr);
        for (size_t i = 0u; i < sub->indices.size(); ++i) {
            enqueueExpr(state, item.env, sub->indices[i], n->indices[i]);
        }
        *item.dstExpr = keepExpr(state.owner, std::move(n));
        return true;
    }
    const auto* fe = dynamic_cast<const compiler::parse::FoldExpr*>(item.srcExpr);
    if (fe != nullptr) {
        enqueueFoldExpr(state, item.env, fe, *item.dstExpr);
        return true;
    }
    const auto* call = dynamic_cast<const compiler::parse::CallExpr*>(item.srcExpr);
    if (call != nullptr) {
        cloneCallExpr(state, item, call);
        return true;
    }
    return false;
}

compiler::parse::Expr* makeScalarZeroExpr(
    const compiler::parse::Type& sub, compiler::diag::SourceLocation loc, compiler::parse::TranslationUnit* owner)
{
    if (sub.isPointer()) {
        auto nl           = std::make_unique<compiler::parse::NullLiteralExpr>();
        nl->location      = loc;
        nl->richType.base = compiler::parse::BaseTypeKind::NullPtr;
        nl->inferredType  = compiler::parse::TypeKind::Int64;
        return keepExpr(owner, std::move(nl));
    }
    if (sub.base == compiler::parse::BaseTypeKind::Bool) {
        auto bl          = std::make_unique<compiler::parse::BoolLiteralExpr>();
        bl->location     = loc;
        bl->value        = false;
        bl->richType     = sub;
        bl->inferredType = compiler::parse::TypeKind::Bool;
        return keepExpr(owner, std::move(bl));
    }
    if (sub.isFloatingPoint()) {
        auto fl          = std::make_unique<compiler::parse::FloatLiteralExpr>();
        fl->location     = loc;
        fl->value        = 0.0;
        fl->isFloat32    = (sub.base == compiler::parse::BaseTypeKind::Float32);
        fl->richType     = sub;
        fl->inferredType = sub.toTypeKind();
        return keepExpr(owner, std::move(fl));
    }
    auto zl          = std::make_unique<compiler::parse::IntLiteralExpr>();
    zl->location     = loc;
    zl->value        = 0;
    zl->richType     = sub;
    zl->inferredType = sub.toTypeKind();
    return keepExpr(owner, std::move(zl));
}

bool emitScalarInitListCast(CloneState& state, const CloneWork& item, const compiler::parse::InitListExpr* il,
    const std::vector<PlannedExpr>& plan, const compiler::parse::Type& sub)
{
    auto cast          = std::make_unique<compiler::parse::CastExpr>();
    cast->location     = il->location;
    cast->kind         = compiler::parse::CastKind::Static;
    cast->targetType   = sub;
    cast->richType     = sub;
    cast->inferredType = sub.toTypeKind();
    if (plan.size() == 1u) {
        enqueueExpr(state, plan[0].env, plan[0].src, cast->expr);
    } else {
        cast->expr = makeScalarZeroExpr(sub, il->location, state.owner);
    }
    *item.dstExpr = keepExpr(state.owner, std::move(cast));
    return true;
}

bool tryApplyInitListNamedType(CloneState& state, const CloneWork& item, const compiler::parse::InitListExpr* il,
    const std::vector<PlannedExpr>& plan, compiler::parse::InitListExpr* n)
{
    if (il->typeName.empty() || !il->templateArgs.empty()) {
        return false;
    }
    const CloneEnv& env               = *item.env;
    const TypeMap::const_iterator tit = env.typeBindings.find(il->typeName);
    if (tit == env.typeBindings.end()) {
        return false;
    }
    const compiler::parse::Type sub
        = detail::substituteType(tit->second, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
    const bool isPlainStruct = (sub.base == compiler::parse::BaseTypeKind::Struct) && !sub.isPointer();
    const bool isPlainValue  = !sub.isReference && !sub.isArray();
    if (isPlainValue && (plan.size() <= 1u) && !isPlainStruct) {
        return emitScalarInitListCast(state, item, il, plan, sub);
    }
    if (isPlainStruct && isPlainValue) {
        n->typeName     = sub.structName;
        n->templateArgs = sub.templateArgs;
    } else {
        n->typeName.clear();
    }
    n->richType     = sub;
    n->inferredType = sub.toTypeKind();
    return false;
}

void cloneInitListExpr(CloneState& state, const CloneWork& item, const compiler::parse::InitListExpr* il)
{
    const CloneEnv& env                 = *item.env;
    const std::vector<PlannedExpr> plan = planExpandedExprList(il->elements, item.env);
    auto n                              = std::make_unique<compiler::parse::InitListExpr>(*il);
    n->templateArgs
        = detail::expandTypeList(il->templateArgs, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
    if (tryApplyInitListNamedType(state, item, il, plan, n.get())) {
        return;
    }
    if (il->typeName.empty() && (il->richType.base == compiler::parse::BaseTypeKind::TemplateParam)) {
        n->richType
            = detail::substituteType(il->richType, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
        n->inferredType = n->richType.toTypeKind();
    } else if (!il->templateArgs.empty() && (il->richType.base == compiler::parse::BaseTypeKind::TemplateParam)) {
        n->richType
            = detail::substituteType(il->richType, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
        n->inferredType = n->richType.toTypeKind();
    } else {
        // Keep existing init-list type metadata.
    }
    n->elements.assign(plan.size(), nullptr);
    for (size_t i = 0u; i < plan.size(); ++i) {
        enqueueExpr(state, plan[i].env, plan[i].src, n->elements[i]);
    }
    *item.dstExpr = keepExpr(state.owner, std::move(n));
}

struct PlannedCapture {
    compiler::parse::LambdaCapture cap;
    const compiler::parse::Expr* srcInit { nullptr };
    std::shared_ptr<const CloneEnv> env;
};

std::vector<PlannedCapture> planLambdaCaptures(
    const compiler::parse::LambdaExpr* lam, const std::shared_ptr<const CloneEnv>& env, detail::PackBindings& lamPacks)
{
    std::vector<PlannedCapture> out;
    for (const compiler::parse::LambdaCapture& c : lam->captures) {
        size_t packLen = 0u;
        if (c.isPackExpansion && (c.initExpr != nullptr) && env->hasPacks
            && detail::findPackLengthInExpr(c.initExpr, env->packs, packLen)) {
            for (size_t k = 0u; k < packLen; ++k) {
                PlannedCapture pc;
                pc.cap                 = c;
                pc.cap.isPackExpansion = false;
                pc.cap.name            = c.name + "#" + std::to_string(k);
                pc.cap.initExpr        = nullptr;
                pc.srcInit             = c.initExpr;
                pc.env                 = makePackElementEnv(k, packLen, *env);
                lamPacks.exprParamPacks[c.name].push_back(pc.cap.name);
                out.push_back(std::move(pc));
            }
            continue;
        }
        if (c.isPackExpansion && env->hasPacks) {
            const std::unordered_map<std::string, std::vector<std::string>>::const_iterator it
                = env->packs.exprParamPacks.find(c.name);
            if (it != env->packs.exprParamPacks.end()) {
                for (const std::string& elemName : it->second) {
                    PlannedCapture pc;
                    pc.cap                 = c;
                    pc.cap.name            = elemName;
                    pc.cap.isPackExpansion = false;
                    pc.cap.initExpr        = nullptr;
                    pc.srcInit             = c.initExpr;
                    pc.env                 = env;
                    out.push_back(std::move(pc));
                }
                continue;
            }
        }
        PlannedCapture pc;
        pc.cap          = c;
        pc.cap.initExpr = nullptr;
        pc.srcInit      = c.initExpr;
        pc.env          = env;
        out.push_back(std::move(pc));
    }
    return out;
}

void cloneLambdaExpr(CloneState& state, const CloneWork& item, const compiler::parse::LambdaExpr* lam)
{
    auto n                              = std::make_unique<compiler::parse::LambdaExpr>(*lam);
    detail::PackBindings lamPacks       = item.env->hasPacks ? item.env->packs : detail::PackBindings {};
    std::vector<PlannedCapture> capPlan = planLambdaCaptures(lam, item.env, lamPacks);
    n->captures.resize(capPlan.size());
    for (size_t i = 0u; i < capPlan.size(); ++i) {
        n->captures[i] = std::move(capPlan[i].cap);
        enqueueExpr(state, capPlan[i].env, capPlan[i].srcInit, n->captures[i].initExpr);
    }
    const std::shared_ptr<const CloneEnv> lamEnv
        = makeCloneEnv(item.env->typeBindings, item.env->valBindings, &lamPacks);
    for (size_t i = 0u; i < n->params.size(); ++i) {
        n->params[i].richType
            = detail::substituteType(n->params[i].richType, item.env->typeBindings, item.env->packPtr());
        n->params[i].type = n->params[i].richType.toTypeKind();
        enqueueExpr(state, lamEnv, lam->params[i].placeholderConstraint, n->params[i].placeholderConstraint);
    }
    enqueueExpr(state, lamEnv, lam->templateRequiresClause, n->templateRequiresClause);
    enqueueExpr(state, lamEnv, lam->trailingRequiresClause, n->trailingRequiresClause);
    if (n->hasExplicitReturnType) {
        n->returnType = detail::substituteType(n->returnType, item.env->typeBindings, item.env->packPtr());
    }
    enqueueCompoundStmt(state, lamEnv, lam->body, n->body);
    n->synthesizedStructName.clear();
    *item.dstExpr = keepExpr(state.owner, std::move(n));
}

bool tryCloneComplexExpr(CloneState& state, const CloneWork& item)
{
    const CloneEnv& env = *item.env;
    const auto* ne      = dynamic_cast<const compiler::parse::NewExpr*>(item.srcExpr);
    if (ne != nullptr) {
        auto n = std::make_unique<compiler::parse::NewExpr>(*ne);
        n->allocType
            = detail::substituteType(ne->allocType, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
        enqueueExpr(state, item.env, ne->placementAddr, n->placementAddr);
        enqueueExpr(state, item.env, ne->arrayCount, n->arrayCount);
        enqueueExpandedExprList(state, item.env, ne->args, n->args);
        *item.dstExpr = keepExpr(state.owner, std::move(n));
        return true;
    }
    const auto* rq = dynamic_cast<const compiler::parse::RequiresExpr*>(item.srcExpr);
    if (rq != nullptr) {
        auto n = std::make_unique<compiler::parse::RequiresExpr>(*rq);
        for (compiler::parse::ParamDecl& p : n->params) {
            p.richType = detail::substituteType(p.richType, env.typeBindings, env.packPtr());
            p.type     = p.richType.toTypeKind();
        }
        for (size_t i = 0u; i < n->requirements.size(); ++i) {
            compiler::parse::RequiresRequirement& r = n->requirements[i];
            if (r.kind == compiler::parse::RequiresRequirementKind::Type) {
                r.typeReq = detail::substituteType(r.typeReq, env.typeBindings, env.packPtr());
            } else {
                enqueueExpr(state, item.env, rq->requirements[i].expr, r.expr);
            }
            for (compiler::parse::Type& rca : r.returnConceptArgs) {
                rca = detail::substituteType(rca, env.typeBindings, env.packPtr());
            }
        }
        *item.dstExpr = keepExpr(state.owner, std::move(n));
        return true;
    }
    const auto* il = dynamic_cast<const compiler::parse::InitListExpr*>(item.srcExpr);
    if (il != nullptr) {
        cloneInitListExpr(state, item, il);
        return true;
    }
    const auto* lam = dynamic_cast<const compiler::parse::LambdaExpr*>(item.srcExpr);
    if (lam != nullptr) {
        cloneLambdaExpr(state, item, lam);
        return true;
    }
    return false;
}

void cloneOneExpr(CloneState& state, const CloneWork& item)
{
    if (tryCloneLiteralOrThisExpr(item.srcExpr, state.owner, item.dstExpr) || tryCloneDeclOrQualRefExpr(state, item)
        || tryCloneSimpleUnaryOrBinaryExpr(state, item) || tryCloneTypeCastOrSizeofExpr(state, item)
        || tryCloneTypeQueryOrVaExpr(state, item) || tryCloneAccessOrCallExpr(state, item)
        || tryCloneComplexExpr(state, item)) {
        return;
    }
    *item.dstExpr = nullptr;
}

void assignClonedStmtSlot(const CloneWork& item, compiler::parse::Stmt* raw)
{
    compiler::parse::Stmt* ptr = std::exchange(raw, nullptr);
    if (item.dstCompound != nullptr) {
        *item.dstCompound = dynamic_cast<compiler::parse::CompoundStmt*>(ptr);
    } else if (item.dstStmt != nullptr) {
        *item.dstStmt = ptr;
    } else {
        // No destination slot provided.
    }
}

bool tryCloneControlLeafStmt(CloneState& state, const CloneWork& item)
{
    const auto* gs = dynamic_cast<const compiler::parse::GotoStmt*>(item.srcStmt);
    if (gs != nullptr) {
        assignClonedStmtSlot(item, keepStmt(state.owner, std::make_unique<compiler::parse::GotoStmt>(*gs)));
        return true;
    }
    const auto* bs = dynamic_cast<const compiler::parse::BreakStmt*>(item.srcStmt);
    if (bs != nullptr) {
        assignClonedStmtSlot(item, keepStmt(state.owner, std::make_unique<compiler::parse::BreakStmt>(*bs)));
        return true;
    }
    const auto* cs = dynamic_cast<const compiler::parse::ContinueStmt*>(item.srcStmt);
    if (cs != nullptr) {
        assignClonedStmtSlot(item, keepStmt(state.owner, std::make_unique<compiler::parse::ContinueStmt>(*cs)));
        return true;
    }
    const auto* ud = dynamic_cast<const compiler::parse::UsingDecl*>(item.srcStmt);
    if (ud != nullptr) {
        const CloneEnv& env = *item.env;
        auto n              = std::make_unique<compiler::parse::UsingDecl>(*ud);
        if (n->isTypeAlias) {
            n->aliasTarget = detail::substituteType(
                ud->aliasTarget, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
        }
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    return false;
}

bool tryCloneLeafOrExprStmt(CloneState& state, const CloneWork& item)
{
    const auto* block = dynamic_cast<const compiler::parse::CompoundStmt*>(item.srcStmt);
    if (block != nullptr) {
        auto n                = std::make_unique<compiler::parse::CompoundStmt>();
        n->location           = block->location;
        n->isTransparentScope = block->isTransparentScope;
        n->statements.assign(block->statements.size(), nullptr);
        for (size_t i = 0u; i < block->statements.size(); ++i) {
            enqueueStmt(state, item.env, block->statements[i], n->statements[i]);
        }
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    const auto* ret = dynamic_cast<const compiler::parse::ReturnStmt*>(item.srcStmt);
    if (ret != nullptr) {
        auto n      = std::make_unique<compiler::parse::ReturnStmt>();
        n->location = ret->location;
        enqueueExpr(state, item.env, ret->value, n->value);
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    const auto* es = dynamic_cast<const compiler::parse::ExprStmt*>(item.srcStmt);
    if (es != nullptr) {
        auto n      = std::make_unique<compiler::parse::ExprStmt>();
        n->location = es->location;
        enqueueExpr(state, item.env, es->expr, n->expr);
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    return tryCloneControlLeafStmt(state, item);
}

void cloneVarDeclStmt(CloneState& state, const CloneWork& item, const compiler::parse::VarDeclStmt* vd)
{
    const CloneEnv& env = *item.env;
    auto n              = std::make_unique<compiler::parse::VarDeclStmt>(*vd);
    n->richType = detail::substituteType(vd->richType, env.typeBindings, env.packPtr(), &env.valBindings, state.owner);
    n->type     = n->richType.toTypeKind();
    enqueueExpr(state, item.env, vd->initializer, n->initializer);
    enqueueExpandedExprList(state, item.env, vd->initValues, n->initValues);
    if (n->initDesignators.size() < n->initValues.size()) {
        n->initDesignators.resize(n->initValues.size());
    }
    const bool needsArrayLen = (n->richType.arrayLength == 0u) && !n->initValues.empty() && (state.owner != nullptr)
        && (state.owner->typeSystem != nullptr) && n->richType.canonicalType.isValid();
    if (needsArrayLen
        && (state.owner->typeSystem->kindOf(n->richType.canonicalType) == compiler::parse::TypeNodeKind::Array)) {
        n->richType.arrayLength = n->initValues.size();
        const compiler::parse::QualType elemQt
            = state.owner->typeSystem->nodeOf(n->richType.canonicalType.id).elementType;
        n->richType.canonicalType = state.owner->typeSystem->getArrayOf(elemQt, n->richType.arrayLength);
    }
    assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
}

bool tryCloneDeclOrSimpleControlStmt(CloneState& state, const CloneWork& item)
{
    const CloneEnv& env = *item.env;
    const auto* vd      = dynamic_cast<const compiler::parse::VarDeclStmt*>(item.srcStmt);
    if (vd != nullptr) {
        cloneVarDeclStmt(state, item, vd);
        return true;
    }
    const auto* sb = dynamic_cast<const compiler::parse::StructuredBindingStmt*>(item.srcStmt);
    if (sb != nullptr) {
        auto n      = std::make_unique<compiler::parse::StructuredBindingStmt>(*sb);
        n->declType = detail::substituteType(sb->declType, env.typeBindings, env.packPtr());
        enqueueExpr(state, item.env, sb->initializer, n->initializer);
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    const auto* as = dynamic_cast<const compiler::parse::AssumeStmt*>(item.srcStmt);
    if (as != nullptr) {
        auto n = std::make_unique<compiler::parse::AssumeStmt>(*as);
        enqueueExpr(state, item.env, as->condition, n->condition);
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    const auto* sa = dynamic_cast<const compiler::parse::StaticAssertDecl*>(item.srcStmt);
    if (sa != nullptr) {
        auto n = std::make_unique<compiler::parse::StaticAssertDecl>(*sa);
        enqueueExpr(state, item.env, sa->condition, n->condition);
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    const auto* cr = dynamic_cast<const compiler::parse::CoReturnStmt*>(item.srcStmt);
    if (cr != nullptr) {
        auto n = std::make_unique<compiler::parse::CoReturnStmt>(*cr);
        enqueueExpr(state, item.env, cr->value, n->value);
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    const auto* ls = dynamic_cast<const compiler::parse::LabelStmt*>(item.srcStmt);
    if (ls != nullptr) {
        auto n       = std::make_unique<compiler::parse::LabelStmt>();
        n->location  = ls->location;
        n->labelName = ls->labelName;
        enqueueStmt(state, item.env, ls->stmt, n->stmt);
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    return false;
}

bool tryCloneLoopOrConstevalStmt(CloneState& state, const CloneWork& item)
{
    const auto* fs = dynamic_cast<const compiler::parse::ForStmt*>(item.srcStmt);
    if (fs != nullptr) {
        auto n      = std::make_unique<compiler::parse::ForStmt>();
        n->location = fs->location;
        enqueueStmt(state, item.env, fs->init, n->init);
        enqueueExpr(state, item.env, fs->condition, n->condition);
        enqueueExpr(state, item.env, fs->increment, n->increment);
        enqueueStmt(state, item.env, fs->body, n->body);
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    const auto* ic = dynamic_cast<const compiler::parse::IfConstevalStmt*>(item.srcStmt);
    if (ic != nullptr) {
        auto n       = std::make_unique<compiler::parse::IfConstevalStmt>();
        n->location  = ic->location;
        n->isNegated = ic->isNegated;
        enqueueStmt(state, item.env, ic->constevalBranch, n->constevalBranch);
        enqueueStmt(state, item.env, ic->runtimeBranch, n->runtimeBranch);
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    return false;
}

bool tryCloneBranchOrLoopStmt(CloneState& state, const CloneWork& item)
{
    const auto* ifs = dynamic_cast<const compiler::parse::IfStmt*>(item.srcStmt);
    if (ifs != nullptr) {
        auto n         = std::make_unique<compiler::parse::IfStmt>();
        n->location    = ifs->location;
        n->isConstexpr = ifs->isConstexpr;
        enqueueStmt(state, item.env, ifs->init, n->init);
        enqueueExpr(state, item.env, ifs->condition, n->condition);
        enqueueStmt(state, item.env, ifs->thenBranch, n->thenBranch);
        enqueueStmt(state, item.env, ifs->elseBranch, n->elseBranch);
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    const auto* ws = dynamic_cast<const compiler::parse::WhileStmt*>(item.srcStmt);
    if (ws != nullptr) {
        auto n      = std::make_unique<compiler::parse::WhileStmt>();
        n->location = ws->location;
        enqueueExpr(state, item.env, ws->condition, n->condition);
        enqueueStmt(state, item.env, ws->body, n->body);
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    const auto* dw = dynamic_cast<const compiler::parse::DoWhileStmt*>(item.srcStmt);
    if (dw != nullptr) {
        auto n      = std::make_unique<compiler::parse::DoWhileStmt>();
        n->location = dw->location;
        enqueueStmt(state, item.env, dw->body, n->body);
        enqueueExpr(state, item.env, dw->condition, n->condition);
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    return tryCloneLoopOrConstevalStmt(state, item);
}

void cloneSwitchStmt(CloneState& state, const CloneWork& item, const compiler::parse::SwitchStmt* sw)
{
    auto n      = std::make_unique<compiler::parse::SwitchStmt>();
    n->location = sw->location;
    enqueueStmt(state, item.env, sw->init, n->init);
    enqueueExpr(state, item.env, sw->condition, n->condition);
    n->leadingStmts.assign(sw->leadingStmts.size(), nullptr);
    for (size_t i = 0u; i < sw->leadingStmts.size(); ++i) {
        enqueueStmt(state, item.env, sw->leadingStmts[i], n->leadingStmts[i]);
    }
    n->cases.resize(sw->cases.size());
    for (size_t i = 0u; i < sw->cases.size(); ++i) {
        n->cases[i] = sw->cases[i];
        enqueueExpr(state, item.env, sw->cases[i].value, n->cases[i].value);
        n->cases[i].body.assign(sw->cases[i].body.size(), nullptr);
        for (size_t j = 0u; j < sw->cases[i].body.size(); ++j) {
            enqueueStmt(state, item.env, sw->cases[i].body[j], n->cases[i].body[j]);
        }
    }
    assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
}

bool tryCloneCompoundControlStmt(CloneState& state, const CloneWork& item)
{
    const CloneEnv& env = *item.env;
    const auto* rf      = dynamic_cast<const compiler::parse::RangeForStmt*>(item.srcStmt);
    if (rf != nullptr) {
        auto n     = std::make_unique<compiler::parse::RangeForStmt>(*rf);
        n->varType = detail::substituteType(rf->varType, env.typeBindings, env.packPtr());
        enqueueStmt(state, item.env, rf->init, n->init);
        enqueueExpr(state, item.env, rf->rangeExpr, n->rangeExpr);
        enqueueStmt(state, item.env, rf->body, n->body);
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    const auto* sw = dynamic_cast<const compiler::parse::SwitchStmt*>(item.srcStmt);
    if (sw != nullptr) {
        cloneSwitchStmt(state, item, sw);
        return true;
    }
    const auto* ts = dynamic_cast<const compiler::parse::TryStmt*>(item.srcStmt);
    if (ts != nullptr) {
        auto n      = std::make_unique<compiler::parse::TryStmt>();
        n->location = ts->location;
        enqueueStmt(state, item.env, ts->tryBody, n->tryBody);
        n->catches.resize(ts->catches.size());
        for (size_t i = 0u; i < ts->catches.size(); ++i) {
            n->catches[i]           = ts->catches[i];
            n->catches[i].catchType = detail::substituteType(ts->catches[i].catchType, env.typeBindings, env.packPtr());
            enqueueStmt(state, item.env, ts->catches[i].body, n->catches[i].body);
        }
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    const auto* asms = dynamic_cast<const compiler::parse::AsmStmt*>(item.srcStmt);
    if (asms != nullptr) {
        auto n = std::make_unique<compiler::parse::AsmStmt>(*asms);
        for (size_t i = 0u; i < n->outputs.size(); ++i) {
            enqueueExpr(state, item.env, asms->outputs[i].expr, n->outputs[i].expr);
        }
        for (size_t i = 0u; i < n->inputs.size(); ++i) {
            enqueueExpr(state, item.env, asms->inputs[i].expr, n->inputs[i].expr);
        }
        assignClonedStmtSlot(item, keepStmt(state.owner, std::move(n)));
        return true;
    }
    return false;
}

void cloneOneStmt(CloneState& state, const CloneWork& item)
{
    if (tryCloneLeafOrExprStmt(state, item) || tryCloneDeclOrSimpleControlStmt(state, item)
        || tryCloneBranchOrLoopStmt(state, item) || tryCloneCompoundControlStmt(state, item)) {
        return;
    }
    assignClonedStmtSlot(item, nullptr);
}

} // namespace

void runCloneWorklist(CloneState& state)
{
    while (!state.worklist.empty()) {
        CloneWork item = std::move(state.worklist.back());
        state.worklist.pop_back();
        if (item.srcExpr != nullptr) {
            cloneOneExpr(state, item);
        } else if (item.srcStmt != nullptr) {
            cloneOneStmt(state, item);
        } else {
            // Empty work item.
        }
    }
}

/// @endcond

} // namespace detail
} // namespace compiler::sema
