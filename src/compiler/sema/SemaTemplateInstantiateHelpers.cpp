/**
 * @file SemaTemplateInstantiateHelpers.cpp
 * @brief Helper predicates and metadata cloning utilities for template instantiation.
 */
#include "SemaTemplateInstantiateInternal.hpp"

namespace compiler::sema {
namespace detail {

/// @cond INTERNAL

/** @brief Format a canonical template instantiation key using angle-bracketed argument keys. */
std::string buildInstKey(
    const std::string& baseName, const std::vector<compiler::parse::Type>& args, const compiler::parse::TypeSystem* ts)
{
    std::string key = baseName + "<";
    for (size_t i = 0u; i < args.size(); ++i) {
        if (i > 0u) {
            key.push_back(',');
        }
        key.append(formatTypeKey(args[i], ts));
    }
    key.push_back('>');
    return key;
}

/** @brief Push namespace-qualified candidate prefixes for unqualified template lookup. */
void appendNamespacePrefixes(
    const std::string& baseName, const std::vector<std::string>& scopeNamespaces, std::vector<std::string>& out)
{
    for (size_t n = scopeNamespaces.size(); n > 0u; --n) {
        std::string p;
        if (scopeNamespaces[n - 1u].find("::") != std::string::npos) {
            p = scopeNamespaces[n - 1u];
            p.append("::");
        } else {
            for (size_t i = 0u; i < n; ++i) {
                p.append(scopeNamespaces[i]);
                p.append("::");
            }
        }
        out.push_back(p + baseName);
    }
    out.push_back(baseName);
}

/** @brief Test whether a string represents a signed decimal integer literal. */
bool isDecimalIntString(const std::string& s)
{
    if (s.empty()) {
        return false;
    }
    size_t di = ((s[0] == '-') && (s.size() > 1u)) ? 1u : 0u;
    for (; di < s.size(); ++di) {
        if ((s[di] < '0') || (s[di] > '9')) {
            return false;
        }
    }
    return true;
}

/** @brief Test whether a resolved class template argument is an unbound type template parameter. */
bool isUnboundTemplateArg(const compiler::parse::Type& a)
{
    if ((a.base != compiler::parse::BaseTypeKind::TemplateParam) || a.hasConstVal || a.structName.empty()) {
        return false;
    }
    if (a.structName.starts_with("__nttp_") || (a.structName == "true") || (a.structName == "false")) {
        return false;
    }
    return !isDecimalIntString(a.structName);
}

/** @brief Check whether a variable template parameter list accepts argCount arguments. */
bool matchesVarTmplArity(const compiler::parse::TemplateDecl* td, size_t argCount)
{
    const bool isVariadic = !td->params.empty() && td->params.back().isParameterPack;
    size_t required       = td->params.size();
    while ((required > 0u) && td->params[required - 1u].hasDefault && !td->params[required - 1u].isParameterPack) {
        --required;
    }
    if (isVariadic) {
        return argCount >= (td->params.size() - 1u);
    }
    return (argCount >= required) && (argCount <= td->params.size());
}

/** @brief Populate non-type integer bindings from specialization typeBindings. */
void extractNonTypeBindings(const std::vector<compiler::parse::TemplateParam>& params,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
    std::unordered_map<std::string, int64_t>& valBindings)
{
    for (const compiler::parse::TemplateParam& tp : params) {
        if (tp.isTypeParam) {
            continue;
        }
        const decltype((typeBindings).end()) it = typeBindings.find(tp.name);
        if (it == typeBindings.end()) {
            continue;
        }
        int64_t v = 0;
        if (tryParseNonTypeInt(it->second.structName, v)) {
            valBindings[tp.name] = v;
        }
    }
}

/**
 * @brief Test whether a template argument vector contains any unbound template parameter.
 * @param args Template argument list to inspect.
 * @return True when any argument or nested template argument is an unbound template parameter.
 * @satisfies REQ-CPP23-13.8-03-L01
 */
bool hasDependentTemplateArg(const std::vector<compiler::parse::Type>& args)
{
    std::vector<const compiler::parse::Type*> work;
    work.reserve(args.size());
    for (const compiler::parse::Type& arg : args) {
        work.push_back(&arg);
    }
    while (!work.empty()) {
        const compiler::parse::Type* cur = work.back();
        work.pop_back();
        if (isUnboundTemplateArg(*cur)) {
            return true;
        }
        for (const compiler::parse::Type& nested : cur->templateArgs) {
            work.push_back(&nested);
        }
    }
    return false;
}

/** @brief Test whether a member function template with the given signature/location was already cloned. */
bool isMemberFuncTemplateAlreadyCloned(const std::vector<compiler::parse::TemplateDecl*>& templates,
    const std::string& memberQual, const compiler::parse::TemplateDecl* mtd)
{
    for (const compiler::parse::TemplateDecl* existing : templates) {
        if ((existing == nullptr) || (existing->qualifiedName != memberQual)
            || (existing->params.size() != mtd->params.size()) || (existing->templatedFunction == nullptr)) {
            continue;
        }
        if ((existing->templatedFunction->params.size() == mtd->templatedFunction->params.size())
            && (existing->location.line == mtd->location.line) && (existing->location.column == mtd->location.column)) {
            return true;
        }
    }
    return false;
}

/** @brief Test whether a member alias/struct template with qualified name memberQual already exists. */
bool hasTemplateWithQualName(
    const std::vector<compiler::parse::TemplateDecl*>& templates, const std::string& memberQual)
{
    for (const compiler::parse::TemplateDecl* existing : templates) {
        if ((existing != nullptr) && (existing->qualifiedName == memberQual)) {
            return true;
        }
    }
    return false;
}

/** @brief Test whether a method list already declares a matching operator== for a defaulted operator<=>. */
bool hasMatchingEqualityOperator(
    const std::vector<compiler::parse::FunctionDecl*>& methods, const compiler::parse::FunctionDecl* spaceshp)
{
    for (const compiler::parse::FunctionDecl* other : methods) {
        if ((other != nullptr) && (other->name == "operator==") && (other->params.size() == spaceshp->params.size())
            && (other->isConstMethod == spaceshp->isConstMethod)) {
            return true;
        }
    }
    return false;
}

/** @brief Join namespace segments with '::'. */
std::string joinScopePrefix(const std::vector<std::string>& scopes)
{
    std::string out;
    for (size_t ni = 0u; ni < scopes.size(); ++ni) {
        if (ni > 0u) {
            out.append("::");
        }
        out.append(scopes[ni]);
    }
    return out;
}

/** @brief Copy shared declaration flags from a template function onto an instantiated clone. */
void copyFunctionFlags(const compiler::parse::FunctionDecl* src, compiler::parse::FunctionDecl* dst)
{
    dst->linkage           = compiler::parse::LinkageKind::CPlusPlus;
    dst->isInline          = true;
    dst->isConstexpr       = src->isConstexpr;
    dst->isConsteval       = src->isConsteval;
    dst->isNoexcept        = src->isNoexcept;
    dst->isNoDiscard       = src->isNoDiscard;
    dst->isNoReturn        = src->isNoReturn;
    dst->isDeprecated      = src->isDeprecated;
    dst->isWeak            = src->isWeak;
    dst->isDeclarationOnly = src->isDeclarationOnly;
    dst->isDeleted         = src->isDeleted;
    dst->isDefaulted       = src->isDefaulted;
    dst->isVariadic        = src->isVariadic;
}

/** @brief Copy template instantiation provenance metadata onto a synthesized FunctionDecl. */
void copyInstantiationMetadata(const compiler::parse::TemplateDecl* td, const compiler::parse::FunctionDecl* tmplFn,
    compiler::parse::FunctionDecl* cf)
{
    cf->isTemplateInstantiation = true;
    cf->templateDefFileId       = td->location.fileId;
    cf->templateDefOffset       = td->location.offset;
    cf->templateBaseName        = tmplFn->qualifiedName.empty() ? tmplFn->name : tmplFn->qualifiedName;
    cf->templateReturnPattern   = tmplFn->returnRichType;
    for (const compiler::parse::ParamDecl& tp : tmplFn->params) {
        cf->templateParamPatterns.push_back(tp.richType);
    }
}

/** @brief Append expanded pack arguments of a template parameter to cf->templateArgs. */
void appendPackTemplateArgs(const compiler::parse::TemplateParam& tpar, const TemplateBindings& bindings,
    std::vector<compiler::parse::Type>& outArgs)
{
    if (!tpar.isTypeParam && !tpar.isTemplateTemplate) {
        const decltype((bindings.packs.valPacks).end()) vpit = bindings.packs.valPacks.find(tpar.name);
        if (vpit == bindings.packs.valPacks.end()) {
            return;
        }
        for (int64_t val : vpit->second) {
            compiler::parse::Type nt = tpar.nonType;
            nt.hasConstVal           = true;
            nt.constVal              = val;
            outArgs.push_back(std::move(nt));
        }
        return;
    }
    const decltype((bindings.packs.typePacks).end()) tpit = bindings.packs.typePacks.find(tpar.name);
    if (tpit == bindings.packs.typePacks.end()) {
        return;
    }
    for (const compiler::parse::Type& elem : tpit->second) {
        outArgs.push_back(elem);
    }
}

/** @brief Populate cf->templateParamNames and cf->templateArgs from bound template parameters. */
void populateInstTemplateArgs(const compiler::parse::TemplateDecl* td, const TemplateBindings& bindings,
    compiler::parse::FunctionDecl* cf, bool expandPacks)
{
    for (const compiler::parse::TemplateParam& tpar : td->params) {
        cf->templateParamNames.push_back(tpar.name);
        if (expandPacks && tpar.isParameterPack) {
            appendPackTemplateArgs(tpar, bindings, cf->templateArgs);
        } else if (!tpar.isTypeParam && !tpar.isTemplateTemplate) {
            compiler::parse::Type nt = tpar.nonType;
            nt.hasConstVal           = true;

            const decltype((bindings.vals).end()) vit = bindings.vals.find(tpar.name);
            nt.constVal                               = (vit != bindings.vals.end()) ? vit->second : 0;
            cf->templateArgs.push_back(std::move(nt));
        } else {
            const decltype((bindings.types).end()) tit = bindings.types.find(tpar.name);
            cf->templateArgs.push_back(tit != bindings.types.end()
                    ? tit->second
                    : compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32));
        }
    }
}

/** @brief Strip trailing '<__spec_...' suffix from an owner struct template key. */
std::string stripSpecOwnerSuffix(const std::string& ownerKey)
{
    const size_t specPos
        = (!ownerKey.empty() && (ownerKey.back() == '>')) ? ownerKey.find("<__spec_") : std::string::npos;
    return (specPos == std::string::npos) ? ownerKey : ownerKey.substr(0u, specPos);
}

/** @brief Test whether a template declaration matches an owner struct key (including __spec_ offset). */
bool matchOwnerStructTemplate(const compiler::parse::TemplateDecl* ctd, const std::string& ownerKey)
{
    if ((ctd == nullptr) || (ctd->templatedStruct == nullptr)) {
        return false;
    }
    const size_t specPos
        = (!ownerKey.empty() && (ownerKey.back() == '>')) ? ownerKey.find("<__spec_") : std::string::npos;
    if (specPos == std::string::npos) {
        return (ctd->qualifiedName == ownerKey) || (ctd->templatedStruct->qualifiedName == ownerKey);
    }
    const std::string baseOwner = ownerKey.substr(0u, specPos);
    if ((ctd->qualifiedName != baseOwner) && (ctd->templatedStruct->qualifiedName != baseOwner)) {
        return false;
    }
    const std::string offStr         = ownerKey.substr(specPos + 8u);
    size_t specOff                   = 0u;
    const std::from_chars_result res = std::from_chars(offStr.data(), offStr.data() + offStr.size(), specOff);
    return (res.ec == std::errc {}) && (ctd->templatedStruct->location.offset == specOff);
}

/** @brief Iteratively test whether a Type references any template parameter name in tparams. */
bool typeDependsOnTemplateParams(const compiler::parse::Type& root, const std::unordered_set<std::string>& tparams)
{
    std::vector<const compiler::parse::Type*> work;
    work.push_back(&root);
    while (!work.empty()) {
        const compiler::parse::Type* cur = work.back();
        work.pop_back();
        if ((cur->base == compiler::parse::BaseTypeKind::TemplateParam) || tparams.contains(cur->structName)) {
            return true;
        }
        for (const compiler::parse::Type& arg : cur->templateArgs) {
            work.push_back(&arg);
        }
    }
    return false;
}

/** @brief Erase inner template parameter names from an outer binding snapshot. */
void shadowInnerTemplateParams(const std::vector<compiler::parse::TemplateParam>& params, TemplateBindings& bindings)
{
    for (const compiler::parse::TemplateParam& tp : params) {
        bindings.types.erase(tp.name);
        bindings.vals.erase(tp.name);
        bindings.packs.typePacks.erase(tp.name);
        bindings.packs.valPacks.erase(tp.name);
    }
}

/** @brief Copy class-template self injected name into a member template outer binding snapshot. */
void injectEnclosingClassType(const std::string& tmplName, const std::string& tmplQual, const std::string& instKey,
    std::unordered_map<std::string, compiler::parse::Type>& outerTypes)
{
    if (!outerTypes.contains(tmplName)) {
        compiler::parse::Type injected {};
        injected.base        = compiler::parse::BaseTypeKind::Struct;
        injected.structName  = instKey;
        outerTypes[tmplName] = injected;
        outerTypes[tmplQual] = std::move(injected);
    }
}

/** @brief Return true if a member name is already an own field name of dstOwnerSd. */
bool isOwnFieldName(const compiler::parse::StructDecl* dstOwnerSd, const std::string& memberName)
{
    if (dstOwnerSd == nullptr) {
        return false;
    }
    for (const compiler::parse::StructField& f : dstOwnerSd->fields) {
        if (f.name == memberName) {
            return true;
        }
    }
    return false;
}

/** @brief Enqueue direct child statements of a control-flow statement onto a work stack. */
void pushControlFlowChildren(const compiler::parse::Stmt* s, std::vector<compiler::parse::Stmt*>& stack)
{
    const auto* blk = dynamic_cast<const compiler::parse::CompoundStmt*>(s);
    if (blk != nullptr) {
        for (compiler::parse::Stmt* child : blk->statements) {
            stack.push_back(child);
        }
        return;
    }
    const auto* ifs = dynamic_cast<const compiler::parse::IfStmt*>(s);
    if (ifs != nullptr) {
        stack.push_back(ifs->init);
        stack.push_back(ifs->thenBranch);
        stack.push_back(ifs->elseBranch);
        return;
    }
    const auto* ws = dynamic_cast<const compiler::parse::WhileStmt*>(s);
    if (ws != nullptr) {
        stack.push_back(ws->body);
        return;
    }
    const auto* dw = dynamic_cast<const compiler::parse::DoWhileStmt*>(s);
    if (dw != nullptr) {
        stack.push_back(dw->body);
        return;
    }
    const auto* fs = dynamic_cast<const compiler::parse::ForStmt*>(s);
    if (fs != nullptr) {
        stack.push_back(fs->init);
        stack.push_back(fs->body);
    }
}

/** @brief Test whether a struct contains any field depending on template parameters or dependent array bounds. */
bool structHasDependentField(const compiler::parse::StructDecl* origSd)
{
    for (const compiler::parse::StructField& f : origSd->fields) {
        if ((f.type.base == compiler::parse::BaseTypeKind::TemplateParam)
            || ((f.type.arrayLength == 0u)
                && ((f.type.arrayLengthExpr != nullptr) || !f.type.arrayLengthParam.empty()))) {
            return true;
        }
    }
    return false;
}

/** @brief Collect candidate struct/member names inside a single scope struct for Phase-1 lookup. */
bool structDeclContainsSymbol(const compiler::parse::StructDecl* sd, const std::string& name, bool checkFields)
{
    for (const compiler::parse::FunctionDecl* m : sd->methods) {
        if ((m != nullptr) && (m->name == name)) {
            return true;
        }
    }
    for (const compiler::parse::VarDeclStmt* sc : sd->staticConstants) {
        if ((sc != nullptr) && (sc->name == name)) {
            return true;
        }
    }
    if (checkFields) {
        for (const compiler::parse::StructField& f : sd->fields) {
            if (f.name == name) {
                return true;
            }
        }
    }
    return false;
}

/** @brief Enqueue base class names of sd onto the Phase-1 lookup stack if unvisited. */
void pushStructBases(const compiler::parse::StructDecl* sd, std::unordered_set<std::string>& visited,
    std::vector<std::string>& baseStack)
{
    if (!sd->baseStructName.empty() && visited.insert(sd->baseStructName).second) {
        baseStack.push_back(sd->baseStructName);
    }
    for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
        if (!bs.baseName.empty() && visited.insert(bs.baseName).second) {
            baseStack.push_back(bs.baseName);
        }
    }
}

/** @brief Check whether a template parameter list contains a non-variadic candidate subset. */
std::vector<compiler::parse::TemplateDecl*> filterNonVariadicCandidates(
    const std::vector<compiler::parse::TemplateDecl*>& candidates)
{
    std::vector<compiler::parse::TemplateDecl*> nonVariadic;
    for (compiler::parse::TemplateDecl* td : candidates) {
        if (td->params.empty() || !td->params.back().isParameterPack) {
            nonVariadic.push_back(td);
        }
    }
    return nonVariadic;
}

/** @brief Copy simple metadata fields onto a cloned method declaration. */
void copyMethodDeclFlags(const compiler::parse::FunctionDecl* src, compiler::parse::FunctionDecl* dst)
{
    dst->linkage           = compiler::parse::LinkageKind::CPlusPlus;
    dst->isInline          = true;
    dst->isConstexpr       = src->isConstexpr;
    dst->isConsteval       = src->isConsteval;
    dst->isStatic          = src->isStatic;
    dst->requiresClause    = src->requiresClause;
    dst->isMemberMethod    = src->isMemberMethod;
    dst->isConstMethod     = src->isConstMethod;
    dst->refQualifier      = src->refQualifier;
    dst->isConstructor     = src->isConstructor;
    dst->isDestructor      = src->isDestructor;
    dst->isVirtual         = src->isVirtual;
    dst->isOverride        = src->isOverride;
    dst->isFinal           = src->isFinal;
    dst->isPureVirtual     = src->isPureVirtual;
    dst->isNoexcept        = src->isNoexcept;
    dst->isExplicit        = src->isExplicit;
    dst->isNoDiscard       = src->isNoDiscard;
    dst->isDeprecated      = src->isDeprecated;
    dst->access            = src->access;
    dst->vtableSlot        = src->vtableSlot;
    dst->isDeclarationOnly = src->isDeclarationOnly;
    dst->isDeleted         = src->isDeleted;
    dst->isDefaulted       = src->isDefaulted;
}

/** @brief Copy simple class attributes from tmplSd onto instSd. */
void copyClassDeclMetadata(const compiler::parse::StructDecl* tmplSd, compiler::parse::StructDecl* instSd,
    const std::string& instKey, const std::vector<compiler::parse::Type>& args)
{
    instSd->location                = tmplSd->location;
    instSd->name                    = instKey;
    instSd->qualifiedName           = instKey;
    instSd->baseStructName          = tmplSd->baseStructName;
    instSd->memberUsings            = tmplSd->memberUsings;
    instSd->templateSpecArgs        = args;
    instSd->isFinal                 = tmplSd->isFinal;
    instSd->isPacked                = tmplSd->isPacked;
    instSd->isNoDiscard             = tmplSd->isNoDiscard;
    instSd->isDeprecated            = tmplSd->isDeprecated;
    instSd->alignAsBytes            = tmplSd->alignAsBytes;
    instSd->isTemplateInstantiation = true;
    instSd->isForwardDecl           = tmplSd->isForwardDecl;
    instSd->friendDecls             = tmplSd->friendDecls;
}

/** @brief Copy nested struct attributes from blueprint nb onto nInst. */
void copyNestedStructMetadata(
    const compiler::parse::StructDecl* nb, compiler::parse::StructDecl* nInst, const std::string& nInstKey)
{
    nInst->location                = nb->location;
    nInst->name                    = nb->name;
    nInst->qualifiedName           = nInstKey;
    nInst->isClass                 = nb->isClass;
    nInst->isUnion                 = nb->isUnion;
    nInst->isPacked                = nb->isPacked;
    nInst->alignAsBytes            = nb->alignAsBytes;
    nInst->isFinal                 = nb->isFinal;
    nInst->isTemplateInstantiation = true;
    nInst->friendDecls             = nb->friendDecls;
}

/** @brief Copy friend function metadata from template friend f onto clone cf. */
void copyFriendFuncMetadata(
    const compiler::parse::FunctionDecl* f, compiler::parse::FunctionDecl* cf, const std::string& instKey)
{
    cf->location          = f->location;
    cf->name              = f->name;
    cf->linkage           = compiler::parse::LinkageKind::CPlusPlus;
    cf->isInline          = true;
    cf->isConstexpr       = f->isConstexpr;
    cf->isConsteval       = f->isConsteval;
    cf->isFriend          = true;
    cf->isMemberMethod    = false;
    cf->isNoexcept        = f->isNoexcept;
    cf->isVariadic        = f->isVariadic;
    cf->ownerStruct       = instKey;
    cf->access            = f->access;
    cf->isDeclarationOnly = f->isDeclarationOnly;
    cf->isDeleted         = f->isDeleted;
    cf->isDefaulted       = f->isDefaulted;
}

/** @brief Push a cloned MemberInit with non-pack argument substitution. */
static void appendExpandedMemberInitArg(const compiler::parse::Expr* arg, const TemplateBindings& bindings,
    compiler::parse::TranslationUnit* tu, std::vector<compiler::parse::Expr*>& outArgs)
{
    const auto* pe = dynamic_cast<const compiler::parse::PackExpansionExpr*>(arg);
    if (pe != nullptr) {
        size_t packLen = 0u;
        if (!findPackLengthInExpr(pe->pattern, bindings.packs, packLen)) {
            return;
        }
        for (size_t idx = 0u; idx < packLen; ++idx) {
            TemplateBindings local;
            bindPackElement(
                idx, packLen, bindings.types, bindings.vals, bindings.packs, local.types, local.vals, local.packs);
            outArgs.push_back(cloneExpr(pe->pattern, local.types, local.vals, tu, &local.packs));
        }
        return;
    }
    outArgs.push_back(cloneExpr(arg, bindings.types, bindings.vals, tu, &bindings.packs));
}

void cloneSimpleMemberInit(const compiler::parse::MemberInit& mi, const std::string& memberName,
    const TemplateBindings& bindings, compiler::parse::TranslationUnit* tu, compiler::parse::FunctionDecl* dstFn)
{
    compiler::parse::MemberInit cmi;
    cmi.memberName       = memberName;
    cmi.resolvedCtorDecl = nullptr;
    if (!mi.args.empty()) {
        for (const compiler::parse::Expr* a : mi.args) {
            appendExpandedMemberInitArg(a, bindings, tu, cmi.args);
        }
        cmi.value = cmi.args.empty() ? nullptr : cmi.args[0];
    } else if (dynamic_cast<const compiler::parse::PackExpansionExpr*>(mi.value) != nullptr) {
        appendExpandedMemberInitArg(mi.value, bindings, tu, cmi.args);
        cmi.value = cmi.args.empty() ? nullptr : cmi.args[0];
    } else {
        cmi.value = cloneExpr(mi.value, bindings.types, bindings.vals, tu, &bindings.packs);
    }
    dstFn->memberInits.push_back(std::move(cmi));
}

/** @brief Check whether a template parameter list matches exact or variadic arity for raw args. */
bool matchesFuncTmplArity(const compiler::parse::TemplateDecl* td, size_t argCount)
{
    const bool isVariadic = !td->params.empty() && td->params.back().isParameterPack;
    return isVariadic ? (argCount >= (td->params.size() - 1u)) : (td->params.size() == argCount);
}

/** @brief Test whether an expression node has no nested children to check in Phase-1. */
bool checkSimplePhase1Expr(const compiler::parse::Expr* e, std::vector<const compiler::parse::Expr*>& stack)
{
    const auto* un = dynamic_cast<const compiler::parse::UnaryExpr*>(e);
    if (un != nullptr) {
        stack.push_back(un->operand);
        return true;
    }
    const auto* inc = dynamic_cast<const compiler::parse::IncDecExpr*>(e);
    if (inc != nullptr) {
        stack.push_back(inc->operand);
        return true;
    }
    const auto* bin = dynamic_cast<const compiler::parse::BinaryExpr*>(e);
    if (bin != nullptr) {
        stack.push_back(bin->lhs);
        stack.push_back(bin->rhs);
        return true;
    }
    const auto* tern = dynamic_cast<const compiler::parse::TernaryExpr*>(e);
    if (tern != nullptr) {
        stack.push_back(tern->condition);
        stack.push_back(tern->thenExpr);
        stack.push_back(tern->elseExpr);
        return true;
    }
    const auto* cast = dynamic_cast<const compiler::parse::CastExpr*>(e);
    if (cast != nullptr) {
        stack.push_back(cast->expr);
        return true;
    }
    const auto* pe = dynamic_cast<const compiler::parse::PackExpansionExpr*>(e);
    if (pe != nullptr) {
        stack.push_back(pe->pattern);
        return true;
    }
    return false;
}

/// @endcond

} // namespace detail
} // namespace compiler::sema
