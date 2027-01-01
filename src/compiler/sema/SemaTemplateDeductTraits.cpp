/**
 * @file SemaTemplateDeductTraits.cpp
 * @brief Noexcept and dependence analysis plus template candidate indexing.
 */
#include "SemaTemplateDeductInternal.hpp"

namespace compiler::sema {
namespace detail {

/// @cond INTERNAL

namespace {

// ---------- Iterative noexcept / dependence helpers ----------

bool isNoexceptLiteralOrRef(const compiler::parse::Expr* expr)
{
    return (dynamic_cast<const compiler::parse::IntLiteralExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::FloatLiteralExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::BoolLiteralExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::NullLiteralExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::StringLiteralExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::DeclRefExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::QualifiedRefExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::ThisExpr*>(expr) != nullptr);
}

bool isAlwaysNoexceptLeaf(const compiler::parse::Expr* expr)
{
    return isNoexceptLiteralOrRef(expr) || (dynamic_cast<const compiler::parse::SizeofExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::AlignofExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::TypeTraitExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::OffsetofExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::RequiresExpr*>(expr) != nullptr);
}

bool pushNoexceptUnaryOp(
    const compiler::parse::Expr* expr, std::vector<const compiler::parse::Expr*>& work, bool& outHandled)
{
    outHandled     = true;
    const auto* un = dynamic_cast<const compiler::parse::UnaryExpr*>(expr);
    if (un != nullptr) {
        if ((un->resolvedDecl != nullptr) && !un->resolvedDecl->isNoexcept) {
            return false;
        }
        work.push_back(un->operand);
        return true;
    }
    const auto* inc = dynamic_cast<const compiler::parse::IncDecExpr*>(expr);
    if (inc != nullptr) {
        if ((inc->resolvedDecl != nullptr) && !inc->resolvedDecl->isNoexcept) {
            return false;
        }
        work.push_back(inc->operand);
        return true;
    }
    outHandled = false;
    return true;
}

bool pushNoexceptOpChildren(
    const compiler::parse::Expr* expr, std::vector<const compiler::parse::Expr*>& work, bool& outHandled)
{
    outHandled       = true;
    const auto* call = dynamic_cast<const compiler::parse::CallExpr*>(expr);
    if (call != nullptr) {
        if ((call->resolvedDecl == nullptr) || !call->resolvedDecl->isNoexcept) {
            return false;
        }
        for (const compiler::parse::Expr* a : call->args) {
            work.push_back(a);
        }
        return true;
    }
    const auto* bin = dynamic_cast<const compiler::parse::BinaryExpr*>(expr);
    if (bin != nullptr) {
        if ((bin->resolvedDecl != nullptr) && !bin->resolvedDecl->isNoexcept) {
            return false;
        }
        work.push_back(bin->lhs);
        work.push_back(bin->rhs);
        return true;
    }
    return pushNoexceptUnaryOp(expr, work, outHandled);
}

} // namespace

bool stepNoexceptExpr(const compiler::parse::Expr* expr, std::vector<const compiler::parse::Expr*>& work)
{
    if ((expr == nullptr) || isAlwaysNoexceptLeaf(expr)) {
        return true;
    }
    if (dynamic_cast<const compiler::parse::ThrowExpr*>(expr) != nullptr) {
        return false;
    }
    bool handled = false;
    if (!pushNoexceptOpChildren(expr, work, handled)) {
        return false;
    }
    if (handled) {
        return true;
    }
    const auto* tern = dynamic_cast<const compiler::parse::TernaryExpr*>(expr);
    const auto* cast = dynamic_cast<const compiler::parse::CastExpr*>(expr);
    const auto* mem  = dynamic_cast<const compiler::parse::MemberExpr*>(expr);
    const auto* sub  = dynamic_cast<const compiler::parse::SubscriptExpr*>(expr);
    if (tern != nullptr) {
        work.push_back(tern->condition);
        work.push_back(tern->thenExpr);
        work.push_back(tern->elseExpr);
    } else if (cast != nullptr) {
        work.push_back(cast->expr);
    } else if (mem != nullptr) {
        work.push_back(mem->base);
    } else if (sub != nullptr) {
        work.push_back(sub->base);
        work.push_back(sub->index);
    } else {
        // Unlisted expression kinds default to noexcept in template queries.
    }
    return true;
}

namespace {

bool isTypeDirectlyDependent(const compiler::parse::Type& t, const NameSet& tparams)
{
    return (t.base == compiler::parse::BaseTypeKind::TemplateParam) || tparams.contains(t.structName);
}

bool isQualifiedRefDependent(const compiler::parse::QualifiedRefExpr* qref, const NameSet& tparams)
{
    for (const std::string& s : qref->scopes) {
        if (tparams.contains(s)) {
            return true;
        }
    }
    for (const compiler::parse::Type& t : qref->templateArgs) {
        if (isTypeDirectlyDependent(t, tparams)) {
            return true;
        }
    }
    return tparams.contains(qref->name);
}

bool isTypeTraitDependent(const compiler::parse::TypeTraitExpr* tt, const NameSet& tparams)
{
    if (isTypeDirectlyDependent(tt->lhsType, tparams) || tt->lhsType.hasTemplateArgs) {
        return true;
    }
    if (tt->hasRhsType && (isTypeDirectlyDependent(tt->rhsType, tparams) || tt->rhsType.hasTemplateArgs)) {
        return true;
    }
    for (const compiler::parse::Type& extra : tt->extraArgs) {
        if (isTypeDirectlyDependent(extra, tparams) || extra.hasTemplateArgs || extra.isPackExpansion) {
            return true;
        }
    }
    return false;
}

} // namespace

bool checkDirectDependentExpr(const compiler::parse::Expr* expr, const NameSet& tparams, bool& outHandled)
{
    outHandled = false;
    if ((dynamic_cast<const compiler::parse::ThisExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::PackExpansionExpr*>(expr) != nullptr)
        || (dynamic_cast<const compiler::parse::FoldExpr*>(expr) != nullptr)) {
        outHandled = true;
        return true;
    }
    const auto* ref = dynamic_cast<const compiler::parse::DeclRefExpr*>(expr);
    if (ref != nullptr) {
        outHandled = true;
        return tparams.contains(ref->name);
    }
    const auto* qref = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(expr);
    if (qref != nullptr) {
        outHandled = true;
        return isQualifiedRefDependent(qref, tparams);
    }
    const auto* off = dynamic_cast<const compiler::parse::OffsetofExpr*>(expr);
    if (off != nullptr) {
        outHandled = true;
        return isTypeDirectlyDependent(off->targetType, tparams);
    }
    const auto* tt = dynamic_cast<const compiler::parse::TypeTraitExpr*>(expr);
    if (tt != nullptr) {
        outHandled = true;
        return isTypeTraitDependent(tt, tparams);
    }
    return false;
}

namespace {

bool stepDependentCallOrQueryExpr(const compiler::parse::Expr* expr, const NameSet& tparams,
    std::vector<const compiler::parse::Expr*>& work, bool& outHandled)
{
    outHandled       = true;
    const auto* cast = dynamic_cast<const compiler::parse::CastExpr*>(expr);
    if (cast != nullptr) {
        if (isTypeDirectlyDependent(cast->targetType, tparams)) {
            return true;
        }
        work.push_back(cast->expr);
        return false;
    }
    const auto* sz = dynamic_cast<const compiler::parse::SizeofExpr*>(expr);
    if (sz != nullptr) {
        if (sz->isPackSize) {
            return true;
        }
        if (sz->isType) {
            return isTypeDirectlyDependent(sz->queryType, tparams);
        }
        work.push_back(sz->queryExpr);
        return false;
    }
    const auto* call = dynamic_cast<const compiler::parse::CallExpr*>(expr);
    if (call != nullptr) {
        if (tparams.contains(call->callee)) {
            return true;
        }
        for (const compiler::parse::Type& t : call->templateArgs) {
            if (isTypeDirectlyDependent(t, tparams)) {
                return true;
            }
        }
        for (const compiler::parse::Expr* a : call->args) {
            work.push_back(a);
        }
        work.push_back(call->calleeExpr);
        return false;
    }
    outHandled = false;
    return false;
}

} // namespace

bool stepDependentChildExpr(
    const compiler::parse::Expr* expr, const NameSet& tparams, std::vector<const compiler::parse::Expr*>& work)
{
    bool handled = false;
    if (stepDependentCallOrQueryExpr(expr, tparams, work, handled)) {
        return true;
    }
    if (handled) {
        return false;
    }
    const auto* un   = dynamic_cast<const compiler::parse::UnaryExpr*>(expr);
    const auto* inc  = dynamic_cast<const compiler::parse::IncDecExpr*>(expr);
    const auto* bin  = dynamic_cast<const compiler::parse::BinaryExpr*>(expr);
    const auto* tern = dynamic_cast<const compiler::parse::TernaryExpr*>(expr);
    const auto* mem  = dynamic_cast<const compiler::parse::MemberExpr*>(expr);
    const auto* sub  = dynamic_cast<const compiler::parse::SubscriptExpr*>(expr);
    if (un != nullptr) {
        work.push_back(un->operand);
    } else if (inc != nullptr) {
        work.push_back(inc->operand);
    } else if (bin != nullptr) {
        work.push_back(bin->lhs);
        work.push_back(bin->rhs);
    } else if (tern != nullptr) {
        work.push_back(tern->condition);
        work.push_back(tern->thenExpr);
        work.push_back(tern->elseExpr);
    } else if (mem != nullptr) {
        work.push_back(mem->base);
    } else if (sub != nullptr) {
        work.push_back(sub->base);
        work.push_back(sub->index);
    } else {
        // Non-dependent expression kind.
    }
    return false;
}

void indexFunctionTemplates(Sema& sema)
{
    std::vector<compiler::parse::TemplateDecl*>& allTmpls = SemaAccess<SemaDeductTag>::templates(sema);
    size_t& idx                                           = SemaAccess<SemaDeductTag>::indexedFuncTemplateCount(sema);
    std::unordered_map<std::string, std::vector<compiler::parse::TemplateDecl*>>& byName
        = SemaAccess<SemaDeductTag>::funcTemplatesByName(sema);
    while (idx < allTmpls.size()) {
        compiler::parse::TemplateDecl* td = allTmpls[idx++];
        if ((td == nullptr) || (td->templatedFunction == nullptr)) {
            continue;
        }
        byName[td->name].push_back(td);
        if (!td->qualifiedName.empty() && (td->qualifiedName != td->name)) {
            byName[td->qualifiedName].push_back(td);
        }
        if (td->templatedFunction->isConstructor) {
            byName["__ctor"].push_back(td);
        }
    }
}

std::vector<compiler::parse::Type> resolveExplicitArgs(
    Sema& sema, const std::vector<compiler::parse::Type>& explicitArgs)
{
    std::vector<compiler::parse::Type> resolved = explicitArgs;
    const std::vector<std::string>& activeNs    = SemaAccess<SemaDeductTag>::activeNamespaces(sema);
    for (compiler::parse::Type& a : resolved) {
        if ((a.nonTypeExpr != nullptr) || (a.base != compiler::parse::BaseTypeKind::TemplateParam)) {
            a = SemaAccess<SemaDeductTag>::resolveType(sema, a, activeNs);
        } else if (!a.structName.empty()) {
            int64_t cval = 0;
            if (SemaAccess<SemaDeductTag>::lookupConstant(sema, a.structName, cval)) {
                a.structName = std::to_string(cval);
            }
        } else {
            // Leave empty symbolic argument unchanged.
        }
    }
    return resolved;
}

namespace {

std::string joinNamespacePrefix(const std::vector<std::string>& parts)
{
    std::string prefix;
    for (size_t i = 0u; i < parts.size(); ++i) {
        if (i > 0u) {
            prefix.append("::");
        }
        prefix.append(parts[i]);
    }
    return prefix;
}

} // namespace

void addUniqueName(std::vector<std::string>& names, const std::string& cand)
{
    if (!cand.empty() && (std::find(names.begin(), names.end(), cand) == names.end())) {
        names.push_back(cand);
    }
}

namespace {

void appendUsingDeclarationTargets(Sema& sema, const std::string& lookupName, std::vector<std::string>& searchNames)
{
    const compiler::parse::TranslationUnit* tu = SemaAccess<SemaDeductTag>::tu(sema);
    if ((tu == nullptr) || (lookupName.find("::") != std::string::npos)) {
        return;
    }
    for (const compiler::parse::UsingDecl* ud : tu->usingDecls) {
        if ((ud == nullptr) || ud->isDirective || ud->isTypeAlias || (ud->name != lookupName) || ud->scopes.empty()) {
            continue;
        }
        const std::string directCand = joinNamespacePrefix(ud->scopes) + "::" + ud->name;
        addUniqueName(searchNames, directCand);
        const std::string encPrefix = joinNamespacePrefix(ud->enclosingNamespaces);
        if (!encPrefix.empty()) {
            addUniqueName(searchNames, encPrefix + "::" + directCand);
        }
    }
}

void appendNamespacePrefixesAndAdl(const std::vector<std::string>& activeNs, const std::string& lookupName,
    const std::vector<compiler::parse::Expr*>& callArgs, std::vector<std::string>& searchNames)
{
    for (size_t n = activeNs.size(); n > 0u; --n) {
        std::string p;
        for (size_t i = 0u; i < n; ++i) {
            p.append(activeNs[i]);
            p.append("::");
        }
        searchNames.push_back(p + lookupName);
    }
    searchNames.push_back(lookupName);
    if (lookupName.find("::") != std::string::npos) {
        return;
    }
    for (const compiler::parse::Expr* arg : callArgs) {
        if ((arg != nullptr) && (arg->richType.base == compiler::parse::BaseTypeKind::Struct)) {
            const size_t sep = arg->richType.structName.rfind("::");
            if (sep != std::string::npos) {
                searchNames.push_back(arg->richType.structName.substr(0u, sep) + "::" + lookupName);
            }
        }
    }
}

} // namespace

std::vector<std::string> buildTemplateSearchNames(Sema& sema, const std::string& lookupName,
    const std::vector<compiler::parse::Expr*>& callArgs, std::string& outActiveStructMember)
{
    std::vector<std::string> searchNames;
    const std::vector<std::string>& activeNs = SemaAccess<SemaDeductTag>::activeNamespaces(sema);
    const std::string& activeStr             = SemaAccess<SemaDeductTag>::activeStruct(sema);
    const std::vector<std::vector<const compiler::parse::UsingDecl*>>& blockUsing
        = SemaAccess<SemaDeductTag>::blockUsings(sema);
    const ScopeGraph& sg = SemaAccess<SemaDeductTag>::scopeGraph(sema);

    const bool isUnqualified = (!activeStr.empty()) && (lookupName.find("::") == std::string::npos);
    outActiveStructMember    = isUnqualified ? (activeStr + "::" + lookupName) : std::string {};
    if (!outActiveStructMember.empty()) {
        searchNames.push_back(outActiveStructMember);
    }
    std::string sgFn;
    if (sg.resolveValueOrConstantName(lookupName, activeNs, blockUsing, sgFn) && !sgFn.empty()) {
        searchNames.push_back(sgFn);
    }
    std::string sgTy;
    if (sg.resolveTypeName(lookupName, activeNs, blockUsing, sgTy)) {
        addUniqueName(searchNames, sgTy);
    }
    appendUsingDeclarationTargets(sema, lookupName, searchNames);
    appendNamespacePrefixesAndAdl(activeNs, lookupName, callArgs, searchNames);
    return searchNames;
}

NameSet collectPhase1AdlNamespaces(const Sema& sema, const std::string& lookupName,
    const std::vector<compiler::parse::Expr*>& callArgs, bool& outEnforce)
{
    const compiler::parse::FunctionDecl* activeFn = SemaAccess<SemaDeductTag>::activeFuncDecl(sema);
    outEnforce = (lookupName.find("::") == std::string::npos) && (activeFn != nullptr)
        && activeFn->isTemplateInstantiation && (activeFn->templateDefOffset > 0u);
    NameSet adlNs;
    if (!outEnforce) {
        return adlNs;
    }
    for (const compiler::parse::Expr* arg : callArgs) {
        if ((arg != nullptr)
            && ((arg->richType.base == compiler::parse::BaseTypeKind::Struct)
                || (arg->richType.base == compiler::parse::BaseTypeKind::Enum))) {
            const size_t sep = arg->richType.structName.rfind("::");
            adlNs.insert((sep == std::string::npos) ? std::string {} : arg->richType.structName.substr(0u, sep));
        }
    }
    return adlNs;
}

bool passesPhase1Visibility(const Sema& sema, const compiler::parse::TemplateDecl* td,
    const std::vector<compiler::parse::TemplateDecl*>& bucket, const NameSet& adlNamespaces)
{
    if (!td->templatedFunction->ownerStruct.empty()) {
        return true;
    }
    const compiler::parse::FunctionDecl* activeFn = SemaAccess<SemaDeductTag>::activeFuncDecl(sema);
    const uint32_t defFile                        = activeFn->templateDefFileId;
    const uint32_t defOff                         = activeFn->templateDefOffset;
    if ((td->location.fileId != defFile) || (td->location.offset <= defOff)) {
        return true;
    }
    for (const compiler::parse::TemplateDecl* other : bucket) {
        if ((other != nullptr) && (other->qualifiedName == td->qualifiedName)
            && ((other->location.fileId != defFile) || (other->location.offset <= defOff))) {
            return true;
        }
    }
    return adlNamespaces.contains(joinNamespacePrefix(td->scopeNamespaces));
}

/** @brief Strip outer pointer, reference, and array nodes from a canonical QualType. */
compiler::parse::QualType unwrapToCanonicalBase(const compiler::parse::TypeSystem& ts, compiler::parse::QualType qt)
{
    compiler::parse::QualType cur = qt;
    while (cur.isValid()) {
        const compiler::parse::TypeNode& node = ts.nodeOf(cur.id);
        if ((node.kind == compiler::parse::TypeNodeKind::Pointer)
            || (node.kind == compiler::parse::TypeNodeKind::LValueRef)
            || (node.kind == compiler::parse::TypeNodeKind::RValueRef)) {
            cur = node.pointee;
        } else if (node.kind == compiler::parse::TypeNodeKind::Array) {
            cur = node.elementType;
        } else {
            break;
        }
    }
    return cur;
}

/** @brief Append a deterministic canonical signature key for a Function TypeNode. */
void appendCanonicalFunctionKey(
    const compiler::parse::TypeSystem& ts, const compiler::parse::TypeNode& fn, std::string& s)
{
    s.append("fn<");
    s.append(formatTypeKey(ts.toLegacyType(fn.returnType), &ts));
    for (const compiler::parse::QualType paramQt : fn.paramTypes) {
        s.push_back(',');
        s.append(formatTypeKey(ts.toLegacyType(paramQt), &ts));
    }
    if (fn.isVariadic) {
        s.append(",variadic");
    }
    if (fn.isNoexcept) {
        s.append(",noexcept");
    }
    if (fn.methodQuals.isConst) {
        s.append(",const");
    }
    if (fn.methodQuals.isVolatile) {
        s.append(",volatile");
    }
    if (fn.refQual == compiler::parse::RefQualifier::LValue) {
        s.append(",lref");
    } else if (fn.refQual == compiler::parse::RefQualifier::RValue) {
        s.append(",rref");
    } else {
        // No ref-qualifier suffix required.
    }
    s.push_back('>');
}

/** @brief Append a deterministic canonical key for a MemberPointer TypeNode. */
void appendCanonicalMemberPtrKey(const compiler::parse::TypeSystem& ts, const compiler::parse::Type& t,
    const compiler::parse::TypeNode& mp, std::string& s)
{
    s.append("memptr<");
    s.append(t.structName.empty() ? formatTypeKey(ts.toLegacyType(mp.classType), &ts) : t.structName);
    s.push_back(',');
    s.append(formatTypeKey(ts.toLegacyType(mp.memberType), &ts));
    s.push_back('>');
}

/// @endcond

} // namespace detail
} // namespace compiler::sema
