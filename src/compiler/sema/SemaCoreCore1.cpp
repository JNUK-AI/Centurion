/**
 * @file SemaCoreCore1.cpp
 * @brief Core Sema lookup, lambda closure, goto validation, and overload address helpers (part 1 of 3).
 */
#include "SemaCoreInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreCore1LocalTag { };

template <> struct SemaAccess<SemaCoreCore1LocalTag> {
    using LambdaCaptureState = detail::LambdaCaptureState;

    static std::pair<uint64_t, uint64_t> computeElemSizeAndAlign(const Sema& self, const compiler::parse::Type& type)
    {
        if ((type.pointerDepth > 0) || type.isReference || (type.base == compiler::parse::BaseTypeKind::NullPtr)) {
            return { 8, 8 };
        }
        if (type.base == compiler::parse::BaseTypeKind::Struct) {
            const decltype((self.structs_).end()) it = self.structs_.find(type.structName);
            if (it != self.structs_.end()) {
                return { it->second->sizeBytes, it->second->alignBytes };
            }
            return { 8, 8 };
        }
        if (type.base == compiler::parse::BaseTypeKind::Enum) {
            const decltype((self.enums_).end()) it = self.enums_.find(type.structName);
            if (it != self.enums_.end()) {
                return { it->second->underlyingType.scalarSizeBytes(), it->second->underlyingType.scalarAlignBytes() };
            }
            return { 4, 4 };
        }
        return { type.scalarSizeBytes(), type.scalarAlignBytes() };
    }

    static bool computeNestedArrayCount(const Sema& self, const compiler::parse::Type& type, uint64_t& outCount)
    {
        if ((self.tu_ == nullptr) || (self.tu_->typeSystem == nullptr) || !type.canonicalType.isValid()) {
            return false;
        }
        if (self.tu_->typeSystem->kindOf(type.canonicalType) != compiler::parse::TypeNodeKind::Array) {
            return false;
        }
        uint64_t totalCount           = 1;
        compiler::parse::QualType cur = type.canonicalType;
        bool validNested              = false;
        while (cur.isValid() && (self.tu_->typeSystem->kindOf(cur) == compiler::parse::TypeNodeKind::Array)) {
            const compiler::parse::TypeNode& arrNode = self.tu_->typeSystem->nodeOf(cur.id);
            if (arrNode.arrayLength > 0) {
                totalCount *= arrNode.arrayLength;
                validNested = true;
            }
            cur = arrNode.elementType;
        }
        if (!validNested) {
            return false;
        }
        outCount = totalCount;
        return true;
    }

    static bool lookupInStructBases(const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
        const std::unordered_map<std::string, compiler::parse::Type>& globals, const std::string& owner,
        const std::string& leaf, compiler::parse::Type& outType)
    {
        const decltype((structs).end()) sit = structs.find(owner);
        if ((sit == structs.end()) || (sit->second == nullptr)) {
            return false;
        }
        std::vector<std::string> baseNames;
        collectBaseClassNames(sit->second, structs, baseNames);
        for (const std::string& baseName : baseNames) {
            const decltype((globals).end()) bit = globals.find(baseName + "::" + leaf);
            if (bit != globals.end()) {
                outType = bit->second;
                return true;
            }
        }
        return false;
    }

    static bool lookupVarInNamespaces(const Sema& self, const std::string& name, compiler::parse::Type& outType)
    {
        for (size_t n = self.activeNamespaces_.size(); n > 0; --n) {
            std::string prefix;
            for (size_t i = 0; i < n; ++i) {
                prefix.append(self.activeNamespaces_[i]);
                prefix.append("::");
            }
            const decltype((self.globals_).end()) nsIt = self.globals_.find(prefix + name);
            if (nsIt != self.globals_.end()) {
                outType = nsIt->second;
                return true;
            }
        }
        std::string sgKey;
        if (self.scopeGraph_.resolveValueOrConstantName(name, self.activeNamespaces_, self.blockUsings_, sgKey)) {
            const decltype((self.globals_).end()) sgIt = self.globals_.find(sgKey);
            if (sgIt != self.globals_.end()) {
                outType = sgIt->second;
                return true;
            }
        }
        return false;
    }

    static bool lookupConstInStructBases(const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
        const std::unordered_map<std::string, int64_t>& constants, const std::string& owner, const std::string& leaf,
        int64_t& outValue)
    {
        const decltype((structs).end()) sit = structs.find(owner);
        if ((sit == structs.end()) || (sit->second == nullptr)) {
            return false;
        }
        std::vector<std::string> baseNames;
        collectBaseClassNames(sit->second, structs, baseNames);
        for (const std::string& baseName : baseNames) {
            const decltype((constants).end()) bit = constants.find(baseName + "::" + leaf);
            if (bit != constants.end()) {
                outValue = bit->second;
                return true;
            }
        }
        return false;
    }

    static bool lookupConstInScopes(const Sema& self, const std::string& name, int64_t& outValue)
    {
        using lcitIter = decltype((self.localConstValues_).rbegin());
        for (lcitIter lcit = self.localConstValues_.rbegin(); lcit != self.localConstValues_.rend(); ++lcit) {
            const decltype((*lcit).end()) lit = lcit->find(name);
            if ((lit != lcit->end()) && lit->second.toInt64(outValue)) {
                return true;
            }
        }
        const decltype((self.constants_).end()) it = self.constants_.find(name);
        if (it != self.constants_.end()) {
            outValue = it->second;
            return true;
        }
        return false;
    }

    static bool lookupConstInNamespaces(const Sema& self, const std::string& name, int64_t& outValue)
    {
        for (size_t n = self.activeNamespaces_.size(); n > 0; --n) {
            std::string prefix;
            for (size_t i = 0; i < n; ++i) {
                prefix.append(self.activeNamespaces_[i]);
                prefix.append("::");
            }
            const decltype((self.constants_).end()) nit = self.constants_.find(prefix + name);
            if (nit != self.constants_.end()) {
                outValue = nit->second;
                return true;
            }
        }
        std::string sgKey;
        if (self.scopeGraph_.resolveValueOrConstantName(name, self.activeNamespaces_, self.blockUsings_, sgKey)) {
            const decltype((self.constants_).end()) sgIt = self.constants_.find(sgKey);
            if (sgIt != self.constants_.end()) {
                outValue = sgIt->second;
                return true;
            }
        }
        return false;
    }

    static void enqueueBaseClassNames(const compiler::parse::StructDecl* sd, std::vector<std::string>& classQueue,
        std::unordered_set<std::string>& visitedClasses)
    {
        if (sd == nullptr) {
            return;
        }
        if (!sd->baseStructName.empty() && visitedClasses.insert(sd->baseStructName).second) {
            classQueue.push_back(sd->baseStructName);
        }
        for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
            if (!bs.baseName.empty() && visitedClasses.insert(bs.baseName).second) {
                classQueue.push_back(bs.baseName);
            }
        }
    }

    static const Sema::FunctionSignature* findOperatorBool(
        Sema& self, const compiler::parse::Expr* expr, std::string& outOpSym, bool& outAmbiguous)
    {
        const bool isConstRec = expr->richType.isConst || expr->richType.isPointeeConst;
        std::vector<std::string> classQueue { expr->richType.structName };
        std::unordered_set<std::string> visitedClasses { expr->richType.structName };
        for (size_t qi = 0; qi < classQueue.size(); ++qi) {
            const std::string& curClass = classQueue[qi];
            const std::string cand      = curClass + "::operator bool";
            if (self.overloads_.contains(cand)) {
                const Sema::FunctionSignature* sig
                    = self.resolveOverload(cand, {}, isConstRec, expr->location, outAmbiguous);
                if (outAmbiguous) {
                    return nullptr;
                }
                if (sig != nullptr) {
                    outOpSym = cand;
                    return sig;
                }
            }
            const decltype((self.structs_).end()) sit = self.structs_.find(curClass);
            if (sit != self.structs_.end()) {
                enqueueBaseClassNames(sit->second, classQueue, visitedClasses);
            }
        }
        return nullptr;
    }

    static bool isStructMemberOnlyCapture(const Sema& self, size_t foundDepth, const std::string& name)
    {
        if ((foundDepth != 0u) || (self.scopes_.size() <= 1u) || self.activeStruct_.empty()
            || self.activeStruct_.starts_with("__lambda_")) {
            return false;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(self.activeStruct_);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return false;
        }
        for (const compiler::parse::StructField& f : sit->second->fields) {
            if (f.name == name) {
                return true;
            }
        }
        return false;
    }

    static void collectImplicitLambdaCaptures(
        const Sema& self, const compiler::parse::LambdaExpr* lambda, LambdaCaptureState& cap)
    {
        std::unordered_set<std::string> bound;
        for (const compiler::parse::ParamDecl& p : lambda->params) {
            bound.insert(p.name);
        }
        std::vector<std::string> freeVars;
        std::unordered_set<std::string> seenFree;
        collectFreeVarsInStmt(lambda->body, bound, freeVars, seenFree);
        for (const std::string& name : freeVars) {
            if (cap.byRef.contains(name) || self.constants_.contains(name)) {
                continue;
            }
            size_t foundDepth = 0u;
            bool inLocal      = false;
            for (size_t depth = self.scopes_.size(); depth > 0u; --depth) {
                if (self.scopes_[depth - 1u].contains(name)) {
                    inLocal    = true;
                    foundDepth = depth - 1u;
                    break;
                }
            }
            if (!inLocal) {
                continue;
            }
            const bool isClassMemberOnly = isStructMemberOnlyCapture(self, foundDepth, name);
            if ((lambda->captureDefault == compiler::parse::CaptureDefault::None) && !isClassMemberOnly) {
                continue;
            }
            // [ISO/IEC 14882:2024 §7.5.5.2] Member access in [=] or [this] aliases enclosing this.
            cap.byRef[name] = isClassMemberOnly || (lambda->captureDefault == compiler::parse::CaptureDefault::ByRef);
            cap.order.push_back(name);
        }
    }

    static void appendEnclosingThisField(
        Sema& self, compiler::parse::LambdaExpr* lambda, compiler::parse::StructDecl* sd, bool hasExplicitThis)
    {
        if (((lambda->captureDefault == compiler::parse::CaptureDefault::None) && !hasExplicitThis)
            || self.activeStruct_.empty()) {
            return;
        }
        const bool nestedLambda = self.activeStruct_.starts_with("__lambda_");
        const char* lookupName  = nestedLambda ? "__enclosing_this" : "this";
        const char* capName     = nestedLambda ? "__enclosing_this" : "this";
        compiler::parse::Type thisT {};
        if (self.lookupVar(lookupName, thisT) && thisT.isPointer()) {
            compiler::parse::StructField thisFld;
            thisFld.name        = "__enclosing_this";
            thisFld.type        = thisT;
            thisFld.ownerStruct = sd->qualifiedName;
            sd->fields.push_back(std::move(thisFld));
            lambda->resolvedCaptureNames.push_back(capName);
            lambda->resolvedCaptureByRef.push_back(false);
        }
    }

    static bool resolveSingleLambdaCaptureType(Sema& self, const std::string& capName,
        const std::unordered_map<std::string, compiler::parse::Expr*>& initExpr, compiler::parse::Type& outType)
    {
        const decltype((initExpr).end()) iit = initExpr.find(capName);
        if ((iit != initExpr.end()) && (iit->second != nullptr)) {
            if (!self.analyzeExpr(iit->second)) {
                return false;
            }
            outType = iit->second->richType;
            return true;
        }
        using RevIt = decltype((self.scopes_).rbegin());
        for (RevIt it = self.scopes_.rbegin(); it != self.scopes_.rend(); ++it) {
            const decltype((*it).end()) f = it->find(capName);
            if (f != it->end()) {
                outType = f->second;
                return true;
            }
        }
        return false;
    }

    static bool populateLambdaCaptureFields(
        Sema& self, compiler::parse::LambdaExpr* lambda, compiler::parse::StructDecl* sd, LambdaCaptureState& cap)
    {
        for (const std::string& capName : cap.order) {
            if (capName == "this") {
                continue;
            }
            compiler::parse::Type srcT {};
            if (!resolveSingleLambdaCaptureType(self, capName, cap.initExpr, srcT)) {
                if (!self.diagnostics_.hasErrors()) {
                    self.diagnostics_.emitError(
                        compiler::diag::DiagnosticId::UndeclaredIdentifier, lambda->location, capName);
                }
                return false;
            }
            const bool byRef = cap.byRef[capName];
            compiler::parse::StructField sf;
            sf.name             = capName;
            sf.type             = srcT;
            sf.type.isReference = byRef;
            sf.type.isConst     = byRef ? false : !lambda->isMutable;
            sd->fields.push_back(std::move(sf));
            lambda->resolvedCaptureNames.push_back(capName);
            lambda->resolvedCaptureByRef.push_back(byRef);
        }
        return true;
    }

    static void appendLambdaConstraint(Sema& self, compiler::parse::Expr*& extraConstraint, compiler::parse::Expr* rhs)
    {
        if (rhs == nullptr) {
            return;
        }
        if (extraConstraint == nullptr) {
            extraConstraint = rhs;
            return;
        }
        auto comb       = std::make_unique<compiler::parse::BinaryExpr>();
        comb->location  = rhs->location;
        comb->op        = compiler::parse::BinaryOp::LogicalAnd;
        comb->lhs       = extraConstraint;
        comb->rhs       = rhs;
        extraConstraint = comb.get();
        self.tu_->synthesizedNodes.push_back(std::move(comb));
    }

    static bool isNameInLambdaParamsOrTemplates(const std::string& name,
        const std::vector<compiler::parse::ParamDecl>& params,
        const std::vector<compiler::parse::TemplateParam>& tparams)
    {
        for (const compiler::parse::ParamDecl& p : params) {
            if (p.name == name) {
                return true;
            }
        }
        for (const compiler::parse::TemplateParam& tp : tparams) {
            if (tp.name == name) {
                return true;
            }
        }
        return false;
    }

    static bool isNameInOuterScopes(const Sema& self, const std::string& name)
    {
        for (size_t d = self.scopes_.size(); d > 0u; --d) {
            if (self.scopes_[d - 1u].contains(name)) {
                return true;
            }
        }
        return false;
    }

    static void pushOuterLocalExprChildren(
        const compiler::parse::Expr* e, std::vector<const compiler::parse::Expr*>& work)
    {
        const auto* bin = dynamic_cast<const compiler::parse::BinaryExpr*>(e);
        if (bin != nullptr) {
            work.push_back(bin->rhs);
            work.push_back(bin->lhs);
            return;
        }
        const auto* un = dynamic_cast<const compiler::parse::UnaryExpr*>(e);
        if (un != nullptr) {
            work.push_back(un->operand);
            return;
        }
        const auto* me = dynamic_cast<const compiler::parse::MemberExpr*>(e);
        if (me != nullptr) {
            work.push_back(me->base);
        }
    }

    static bool exprReferencesOuterLocal(const Sema& self, const compiler::parse::Expr* root,
        const std::vector<compiler::parse::ParamDecl>& params,
        const std::vector<compiler::parse::TemplateParam>& tparams)
    {
        std::vector<const compiler::parse::Expr*> work;
        work.push_back(root);
        while (!work.empty()) {
            const compiler::parse::Expr* e = work.back();
            work.pop_back();
            if (e == nullptr) {
                continue;
            }
            const auto* dr = dynamic_cast<const compiler::parse::DeclRefExpr*>(e);
            if (dr != nullptr) {
                if (!isNameInLambdaParamsOrTemplates(dr->name, params, tparams)
                    && isNameInOuterScopes(self, dr->name)) {
                    return true;
                }
                continue;
            }
            const auto* ce = dynamic_cast<const compiler::parse::CallExpr*>(e);
            if (ce != nullptr) {
                if (!ce->callee.empty() && !isNameInLambdaParamsOrTemplates(ce->callee, params, {})
                    && isNameInOuterScopes(self, ce->callee)) {
                    return true;
                }
                work.push_back(ce->calleeExpr);
                work.insert(work.end(), ce->args.begin(), ce->args.end());
                continue;
            }
            pushOuterLocalExprChildren(e, work);
        }
        return false;
    }

    static void rewriteAutoLambdaParam(Sema& self, compiler::parse::ParamDecl& p, compiler::parse::TemplateDecl* tmpl,
        uint32_t& autoIdx, compiler::parse::Expr*& extraConstraint)
    {
        if (p.richType.base != compiler::parse::BaseTypeKind::Auto) {
            return;
        }
        compiler::parse::TemplateParam tp;
        tp.name            = "__lam_auto_" + std::to_string(autoIdx++);
        tp.isTypeParam     = true;
        tp.isParameterPack = p.isPackExpansion;
        tmpl->params.push_back(tp);
        if (p.placeholderConstraint != nullptr) {
            const auto* qref = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(p.placeholderConstraint);
            if (qref != nullptr) {
                auto qcopy = std::make_unique<compiler::parse::QualifiedRefExpr>(*qref);
                compiler::parse::Type argT {};
                argT.base       = compiler::parse::BaseTypeKind::TemplateParam;
                argT.structName = tp.name;
                qcopy->templateArgs.insert(qcopy->templateArgs.begin(), std::move(argT));
                compiler::parse::Expr* qcopyRaw = qcopy.get();
                self.tu_->synthesizedNodes.push_back(std::move(qcopy));
                appendLambdaConstraint(self, extraConstraint, qcopyRaw);
            } else {
                appendLambdaConstraint(self, extraConstraint, p.placeholderConstraint);
            }
        }
        p.richType.base          = compiler::parse::BaseTypeKind::TemplateParam;
        p.richType.structName    = tp.name;
        p.richType.canonicalType = compiler::parse::QualType {};
        p.type                   = p.richType.toTypeKind();
    }

    static bool convertToBoolIfStruct(Sema& self, compiler::parse::Expr*& expr)
    {
        if ((expr == nullptr) || (expr->richType.base != compiler::parse::BaseTypeKind::Struct)
            || expr->richType.isPointer()) {
            return true;
        }
        // [ISO/IEC 14882:2024 §7.3.15] Search contextual operator bool in the class and its bases.
        std::string opSym;
        bool ambiguous                     = false;
        const Sema::FunctionSignature* sig = findOperatorBool(self, expr, opSym, ambiguous);
        if (ambiguous) {
            return false;
        }
        if (sig == nullptr) {
            return true;
        }
        auto memOwned                    = std::make_unique<compiler::parse::MemberExpr>();
        memOwned->location               = expr->location;
        memOwned->base                   = expr;
        memOwned->memberName             = "operator bool";
        memOwned->isArrow                = false;
        compiler::parse::MemberExpr* mem = memOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(memOwned));

        auto callOwned                 = std::make_unique<compiler::parse::CallExpr>();
        callOwned->location            = expr->location;
        callOwned->callee              = "operator bool";
        callOwned->calleeExpr          = mem;
        callOwned->resolvedDecl        = sig->decl;
        callOwned->resolvedCallee      = opSym;
        callOwned->richType            = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
        callOwned->inferredType        = compiler::parse::TypeKind::Bool;
        compiler::parse::Expr* callPtr = callOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(callOwned));
        expr = callPtr;
        return true;
    }
};

namespace detail {

void appendEnclosingThisField(
    Sema& self, compiler::parse::LambdaExpr* lambda, compiler::parse::StructDecl* sd, bool hasExplicitThis)
{
    SemaAccess<SemaCoreCore1LocalTag>::appendEnclosingThisField(self, lambda, sd, hasExplicitThis);
}

void appendLambdaConstraint(Sema& self, compiler::parse::Expr*& extraConstraint, compiler::parse::Expr* rhs)
{
    SemaAccess<SemaCoreCore1LocalTag>::appendLambdaConstraint(self, extraConstraint, rhs);
}

void collectImplicitLambdaCaptures(const Sema& self, const compiler::parse::LambdaExpr* lambda, LambdaCaptureState& cap)
{
    SemaAccess<SemaCoreCore1LocalTag>::collectImplicitLambdaCaptures(self, lambda, cap);
}

std::pair<uint64_t, uint64_t> computeElemSizeAndAlign(const Sema& self, const compiler::parse::Type& type)
{
    return SemaAccess<SemaCoreCore1LocalTag>::computeElemSizeAndAlign(self, type);
}

bool computeNestedArrayCount(const Sema& self, const compiler::parse::Type& type, uint64_t& outCount)
{
    return SemaAccess<SemaCoreCore1LocalTag>::computeNestedArrayCount(self, type, outCount);
}

bool exprReferencesOuterLocal(const Sema& self, const compiler::parse::Expr* root,
    const std::vector<compiler::parse::ParamDecl>& params, const std::vector<compiler::parse::TemplateParam>& tparams)
{
    return SemaAccess<SemaCoreCore1LocalTag>::exprReferencesOuterLocal(self, root, params, tparams);
}

bool lookupConstInNamespaces(const Sema& self, const std::string& name, int64_t& outValue)
{
    return SemaAccess<SemaCoreCore1LocalTag>::lookupConstInNamespaces(self, name, outValue);
}

bool lookupConstInScopes(const Sema& self, const std::string& name, int64_t& outValue)
{
    return SemaAccess<SemaCoreCore1LocalTag>::lookupConstInScopes(self, name, outValue);
}

bool lookupConstInStructBases(const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
    const std::unordered_map<std::string, int64_t>& constants, const std::string& owner, const std::string& leaf,
    int64_t& outValue)
{
    return SemaAccess<SemaCoreCore1LocalTag>::lookupConstInStructBases(structs, constants, owner, leaf, outValue);
}

bool lookupInStructBases(const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
    const std::unordered_map<std::string, compiler::parse::Type>& globals, const std::string& owner,
    const std::string& leaf, compiler::parse::Type& outType)
{
    return SemaAccess<SemaCoreCore1LocalTag>::lookupInStructBases(structs, globals, owner, leaf, outType);
}

bool lookupVarInNamespaces(const Sema& self, const std::string& name, compiler::parse::Type& outType)
{
    return SemaAccess<SemaCoreCore1LocalTag>::lookupVarInNamespaces(self, name, outType);
}

bool populateLambdaCaptureFields(
    Sema& self, compiler::parse::LambdaExpr* lambda, compiler::parse::StructDecl* sd, LambdaCaptureState& cap)
{
    return SemaAccess<SemaCoreCore1LocalTag>::populateLambdaCaptureFields(self, lambda, sd, cap);
}

void rewriteAutoLambdaParam(Sema& self, compiler::parse::ParamDecl& p, compiler::parse::TemplateDecl* tmpl,
    uint32_t& autoIdx, compiler::parse::Expr*& extraConstraint)
{
    SemaAccess<SemaCoreCore1LocalTag>::rewriteAutoLambdaParam(self, p, tmpl, autoIdx, extraConstraint);
}

bool convertToBoolIfStruct(Sema& self, compiler::parse::Expr*& expr)
{
    return SemaAccess<SemaCoreCore1LocalTag>::convertToBoolIfStruct(self, expr);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
