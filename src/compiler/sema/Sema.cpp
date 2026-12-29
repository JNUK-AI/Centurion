/**
 * @file Sema.cpp
 * @brief Semantic analysis entry points delegating to split SemaCore translation units.
 */
#include "SemaCoreAnalyseInternal.hpp"
#include "SemaCoreCallInternal.hpp"
#include "SemaCoreExprInternal.hpp"
#include "SemaCoreInternal.hpp"
#include "SemaCoreStmtInternal.hpp"
#include "SemaCoreTypeInternal.hpp"

namespace compiler::sema {

Sema::Sema(const compiler::target::TargetInfo& target, compiler::diag::DiagnosticsEngine& diagnostics)
    : target_(target)
    , diagnostics_(diagnostics)
{
}

bool Sema::analyze(compiler::parse::TranslationUnit* tu)
{
    (void)target_;
    return detail::analyzeImpl(*this, tu);
}

compiler::parse::Type Sema::resolveType(compiler::parse::Type type, const std::vector<std::string>& scopeNamespaces)
{
    // [temp.point] A later definition cannot supply a member to an earlier constraint check.
    if (assertionSite_.isValid()
        && (!type.memberTypeName.empty() || (type.structName.find("::") != std::string::npos))) {
        const decltype(structs_.end()) owner = structs_.find(
            type.memberTypeName.empty() ? type.structName.substr(0, type.structName.rfind("::")) : type.structName);
        if ((owner != structs_.end()) && (owner->second != nullptr)
            && (owner->second->location.fileId == assertionSite_.fileId)
            && (owner->second->location.offset > assertionSite_.offset)) {
            type.structName    = "__dependent_failure::" + type.structName;
            type.canonicalType = compiler::parse::QualType {};
            return type;
        }
    }
    return detail::resolveTypeImpl(*this, type, scopeNamespaces);
}

std::pair<uint64_t, uint64_t> Sema::typeSizeAndAlign(const compiler::parse::Type& type) const
{
    const std::pair<uint64_t, uint64_t> elem = detail::computeElemSizeAndAlign(*this, type);
    uint64_t nestedCount                     = 0u;
    if (detail::computeNestedArrayCount(*this, type, nestedCount)) {
        return { elem.first * nestedCount, elem.second };
    }
    if (type.arrayLength > 0) {
        return { elem.first * type.arrayLength, elem.second };
    }
    return elem;
}

bool Sema::analyzeFunction(compiler::parse::FunctionDecl* func)
{
    return detail::analyzeFunctionImpl(*this, func);
}

bool Sema::analyzeStmt(compiler::parse::Stmt* stmt, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
{
    return detail::analyzeStmtImpl(*this, stmt, expectedReturn, outAlwaysReturns);
}

bool Sema::analyzeExpr(compiler::parse::Expr* expr)
{
    bool handled  = false;
    const bool ok = detail::dispatchExprHead(*this, expr, handled);
    if (handled) {
        return ok;
    }

    auto* binary = dynamic_cast<compiler::parse::BinaryExpr*>(expr);
    if (binary != nullptr) {
        return detail::analyzeBinaryExpr(*this, binary);
    }

    auto* call = dynamic_cast<compiler::parse::CallExpr*>(expr);
    if (call != nullptr) {
        return detail::analyzeCallExpr(*this, call);
    }

    return false;
}

bool Sema::lookupVar(const std::string& name, compiler::parse::Type& outType) const
{
    using itIter = decltype((scopes_).rbegin());
    for (itIter it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        const decltype((*it).end()) found = it->find(name);
        if (found != it->end()) {
            outType = found->second;
            return true;
        }
    }
    const decltype((globals_).end()) gIt = globals_.find(name);
    if (gIt != globals_.end()) {
        outType = gIt->second;
        return true;
    }
    if (!activeStruct_.empty() && (name.find("::") == std::string::npos)
        && detail::lookupInStructBases(structs_, globals_, activeStruct_, name, outType)) {
        return true;
    }
    const size_t sep = name.rfind("::");
    if ((sep != std::string::npos)
        && detail::lookupInStructBases(structs_, globals_, name.substr(0, sep), name.substr(sep + 2), outType)) {
        return true;
    }
    return detail::lookupVarInNamespaces(*this, name, outType);
}

bool Sema::lookupConstant(const std::string& name, int64_t& outValue) const
{
    if (detail::lookupConstInScopes(*this, name, outValue)) {
        return true;
    }
    std::string cls = activeStruct_;
    while (!cls.empty() && structs_.contains(cls)) {
        const decltype((constants_).end()) sit = constants_.find(cls + "::" + name);
        if (sit != constants_.end()) {
            outValue = sit->second;
            return true;
        }
        if ((name.find("::") == std::string::npos)
            && detail::lookupConstInStructBases(structs_, constants_, cls, name, outValue)) {
            return true;
        }
        const size_t prev = cls.rfind("::");
        cls               = (prev == std::string::npos) ? std::string {} : cls.substr(0u, prev);
    }
    const size_t sep = name.rfind("::");
    if ((sep != std::string::npos)
        && detail::lookupConstInStructBases(
            structs_, constants_, name.substr(0, sep), name.substr(sep + 2), outValue)) {
        return true;
    }
    return detail::lookupConstInNamespaces(*this, name, outValue);
}

bool Sema::convertToBoolIfStruct(compiler::parse::Expr*& expr)
{
    return detail::convertToBoolIfStruct(*this, expr);
}

bool Sema::synthesizeLambdaClosure(compiler::parse::LambdaExpr* lambda)
{
    if (!lambda->synthesizedStructName.empty()) {
        detail::finalizeLambdaClosureType(lambda, lambda->synthesizedStructName);
        return true;
    }
    const std::string closureName = "__lambda_" + std::to_string(++lambdaCounter_);
    detail::LambdaCaptureState cap {};
    for (const compiler::parse::LambdaCapture& c : lambda->captures) {
        if (c.name == "this") {
            cap.hasExplicitThis = true;
        }
        if (cap.byRef.emplace(c.name, c.byRef).second) {
            cap.order.push_back(c.name);
            if (c.initExpr != nullptr) {
                cap.initExpr[c.name] = c.initExpr;
            }
        }
    }
    if ((lambda->captureDefault != compiler::parse::CaptureDefault::None) || cap.hasExplicitThis) {
        detail::collectImplicitLambdaCaptures(*this, lambda, cap);
    }
    auto sdOwned                    = std::make_unique<compiler::parse::StructDecl>();
    compiler::parse::StructDecl* sd = sdOwned.get();
    sd->location                    = lambda->location;
    sd->name                        = closureName;
    sd->qualifiedName               = closureName;
    sd->isTemplateInstantiation     = true;
    lambda->resolvedCaptureNames.clear();
    lambda->resolvedCaptureByRef.clear();
    detail::appendEnclosingThisField(*this, lambda, sd, cap.hasExplicitThis);
    if (!detail::populateLambdaCaptureFields(*this, lambda, sd, cap)) {
        return false;
    }
    std::unique_ptr<compiler::parse::FunctionDecl> fnOwned = detail::buildLambdaOpCall(*this, lambda, closureName);
    const bool isGenericLambda                             = !lambda->templateParams.empty()
        || std::any_of(fnOwned->params.begin(), fnOwned->params.end(), [](const compiler::parse::ParamDecl& pr) {
               return pr.richType.base == compiler::parse::BaseTypeKind::Auto;
           });
    if (isGenericLambda) {
        // [ISO/IEC 14882:2024 §7.5.5.1] Generic and templated lambdas synthesize a member operator() template.
        return detail::finalizeGenericLambda(*this, lambda, std::move(sdOwned), std::move(fnOwned));
    }
    return detail::finalizeConcreteLambda(*this, lambda, std::move(sdOwned), std::move(fnOwned));
}

bool Sema::varDeclHasNonVacuousInit(const compiler::parse::VarDeclStmt* vd) const
{
    // [ISO/IEC 14882:2024 §8.8] Check whether automatic variable initialization is non-vacuous.
    if ((vd == nullptr) || vd->isStatic || vd->isThreadLocal) {
        return false;
    }
    if ((vd->initializer != nullptr) || vd->hasBraceInit || !vd->initValues.empty() || vd->richType.isReference) {
        return true;
    }
    return detail::structVarHasNonVacuousInit(*this, vd);
}

bool Sema::checkGotoInitBypass(const compiler::parse::CompoundStmt* body)
{
    if (body == nullptr) {
        return true;
    }
    detail::GotoWalkState ws {};
    detail::GotoScopeStep rootStep {};
    rootStep.scopeId = body;
    ws.stack.push_back(rootStep);
    using RevItit = decltype((body->statements).rbegin());
    for (RevItit it = body->statements.rbegin(); it != body->statements.rend(); ++it) {
        detail::pushGotoVisit(ws.work, *it);
    }
    while (!ws.work.empty()) {
        const detail::GotoTask task = ws.work.back();
        ws.work.pop_back();
        if (task.kind == detail::GotoTaskKind::PushScope) {
            detail::GotoScopeStep step {};
            step.scopeId         = task.scopeId;
            step.nonVacuousCount = task.initCount;
            ws.stack.push_back(step);
        } else if (task.kind == detail::GotoTaskKind::PopScope) {
            ws.stack.pop_back();
        } else if (task.kind == detail::GotoTaskKind::IncCount) {
            ++ws.stack.back().nonVacuousCount;
        } else if (task.kind == detail::GotoTaskKind::Visit) {
            detail::expandGotoStmtNode(*this, task.stmt, ws);
        } else {
            // Unreachable enumerator.
        }
    }
    return detail::verifyGotoRecords(*this, ws.gotos, ws.labelPaths);
}

void Sema::resolveOverloadedFunctionAddress(compiler::parse::Expr* expr, const compiler::parse::Type& targetType)
{
    detail::resolveOverloadAddrImpl(*this, expr, targetType);
}

} // namespace compiler::sema
