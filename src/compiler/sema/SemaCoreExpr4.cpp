/**
 * @file SemaCoreExpr4.cpp
 * @brief Expression analysis helpers for expression analysis (part 4 of 6).
 */
#include "SemaCoreExprInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreExpr4LocalTag { };

template <> struct SemaAccess<SemaCoreExpr4LocalTag> {
    static bool analyzeCastExpr(Sema& self, compiler::parse::CastExpr* cast)
    {
        if (cast->targetType.base == compiler::parse::BaseTypeKind::Auto) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, cast->location, "decltype(auto) cast");
            return false;
        }
        if (!self.analyzeExpr(cast->expr)) {
            return false;
        }
        cast->targetType = self.resolveType(cast->targetType, self.activeNamespaces_);
        deduceUnboundedCastArray(self, cast);
        if ((cast->targetType.base == compiler::parse::BaseTypeKind::Bool) && !cast->targetType.isPointer()
            && !self.convertToBoolIfStruct(cast->expr)) {
            return false;
        }
        // [expr.static.cast] Direct initialisation can select an explicit conversion function.
        if ((cast->kind == compiler::parse::CastKind::Static) && cast->targetType.isArithmetic()
            && !cast->targetType.isReference && (cast->targetType.base != compiler::parse::BaseTypeKind::Bool)
            && (cast->expr->richType.base == compiler::parse::BaseTypeKind::Struct) && !cast->expr->richType.isPointer()
            && !self.materializeOperandConversion(cast->expr, cast->targetType, false, true)) {
            return false;
        }
        if (!detail::checkCastBaseOffset(self, cast)) {
            return false;
        }
        cast->richType     = cast->targetType;
        cast->inferredType = cast->targetType.toTypeKind();
        cast->isLValue     = cast->targetType.isReference && !cast->targetType.isRvalueRef;
        return true;
    }

    static void deduceUnboundedCastArray(Sema& self, compiler::parse::CastExpr* cast)
    {
        if (((cast->kind != compiler::parse::CastKind::Static) && (cast->kind != compiler::parse::CastKind::CStyle))
            || !cast->targetType.isUnboundedArray || cast->targetType.isPointer() || cast->targetType.isReference) {
            return;
        }
        cast->targetType.arrayLength      = 1u;
        cast->targetType.isUnboundedArray = false;
        if ((self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr) && cast->targetType.canonicalType.isValid()
            && (self.tu_->typeSystem->kindOf(cast->targetType.canonicalType) == compiler::parse::TypeNodeKind::Array)) {
            const compiler::parse::QualType elemQt
                = self.tu_->typeSystem->nodeOf(cast->targetType.canonicalType.id).elementType;
            cast->targetType.canonicalType = self.tu_->typeSystem->getArrayOf(elemQt, 1u);
        }
    }

    static bool isExprNothrowIterative(const compiler::parse::Expr* root)
    {
        std::vector<const compiler::parse::Expr*> work;
        work.push_back(root);
        while (!work.empty()) {
            const compiler::parse::Expr* e = work.back();
            work.pop_back();
            if ((e == nullptr) || (dynamic_cast<const compiler::parse::NoexceptExpr*>(e) != nullptr)
                || (dynamic_cast<const compiler::parse::SizeofExpr*>(e) != nullptr)
                || (dynamic_cast<const compiler::parse::AlignofExpr*>(e) != nullptr)
                || (dynamic_cast<const compiler::parse::TypeTraitExpr*>(e) != nullptr)) {
                continue;
            }
            if (!pushNothrowChildren(e, work)) {
                return false;
            }
        }
        return true;
    }

    static bool pushNothrowChildren(const compiler::parse::Expr* e, std::vector<const compiler::parse::Expr*>& work)
    {
        if (dynamic_cast<const compiler::parse::ThrowExpr*>(e) != nullptr) {
            return false;
        }
        const auto* call = dynamic_cast<const compiler::parse::CallExpr*>(e);
        if (call != nullptr) {
            if ((call->resolvedDecl != nullptr) && !call->resolvedDecl->isNoexcept) {
                return false;
            }
            work.insert(work.end(), call->args.begin(), call->args.end());
            return true;
        }
        const auto* ne = dynamic_cast<const compiler::parse::NewExpr*>(e);
        if (ne != nullptr) {
            if (ne->placementAddr == nullptr) {
                return false;
            }
            work.push_back(ne->placementAddr);
            work.insert(work.end(), ne->args.begin(), ne->args.end());
            return true;
        }
        return pushNothrowSimpleChildren(e, work);
    }

    static bool pushNothrowSimpleChildren(
        const compiler::parse::Expr* e, std::vector<const compiler::parse::Expr*>& work)
    {
        const auto* dc = dynamic_cast<const compiler::parse::DynamicCastExpr*>(e);
        if (dc != nullptr) {
            if (dc->targetType.isReference) {
                return false;
            }
            work.push_back(dc->expr);
            return true;
        }
        const auto* cast = dynamic_cast<const compiler::parse::CastExpr*>(e);
        if (cast != nullptr) {
            work.push_back(cast->expr);
            return true;
        }
        const auto* un = dynamic_cast<const compiler::parse::UnaryExpr*>(e);
        if (un != nullptr) {
            work.push_back(un->operand);
            return true;
        }
        const auto* bin = dynamic_cast<const compiler::parse::BinaryExpr*>(e);
        if (bin != nullptr) {
            work.push_back(bin->lhs);
            work.push_back(bin->rhs);
            return true;
        }
        const auto* tern = dynamic_cast<const compiler::parse::TernaryExpr*>(e);
        if (tern != nullptr) {
            work.push_back(tern->condition);
            work.push_back(tern->thenExpr);
            work.push_back(tern->elseExpr);
            return true;
        }
        const auto* fold = dynamic_cast<const compiler::parse::FoldExpr*>(e);
        if (fold != nullptr) {
            work.push_back(fold->init);
            work.push_back(fold->pattern);
        }
        return true;
    }

    static bool analyzeNoexceptExpr(Sema& self, compiler::parse::NoexceptExpr* nx)
    {
        const bool savedUneval     = self.inUnevaluatedContext_;
        self.inUnevaluatedContext_ = true;
        const bool ok              = self.analyzeExpr(nx->operand);
        self.inUnevaluatedContext_ = savedUneval;
        if (!ok) {
            return false;
        }
        const bool isNothrow = isExprNothrowIterative(nx->operand);
        nx->evaluatedValue   = isNothrow;
        nx->richType         = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
        nx->inferredType     = compiler::parse::TypeKind::Bool;
        nx->hasConstValue    = true;
        nx->constValue       = isNothrow ? 1 : 0;
        return true;
    }

    static bool analyzeSizeofExpr(Sema& self, compiler::parse::SizeofExpr* sz)
    {
        if (sz->isPackSize) {
            compiler::parse::Type t {};
            t.base           = compiler::parse::BaseTypeKind::UInt64;
            sz->richType     = t;
            sz->inferredType = compiler::parse::TypeKind::Int64;
            return true;
        }
        compiler::parse::Type qT {};
        if (sz->isType) {
            sz->queryType = self.resolveType(sz->queryType, self.activeNamespaces_);
            qT            = sz->queryType;
        } else {
            const bool prevUneval      = self.inUnevaluatedContext_;
            self.inUnevaluatedContext_ = true;
            const bool ok              = self.analyzeExpr(sz->queryExpr);
            self.inUnevaluatedContext_ = prevUneval;
            if (!ok) {
                return false;
            }
            qT = sz->queryExpr->richType;
        }
        qT.isReference   = false;
        qT.isRvalueRef   = false;
        sz->computedSize = self.typeSizeAndAlign(qT).first;
        compiler::parse::Type t {};
        t.base           = compiler::parse::BaseTypeKind::UInt64;
        sz->richType     = t;
        sz->inferredType = compiler::parse::TypeKind::Int64;
        return true;
    }

    static bool analyzeBuiltinVaExpr(Sema& self, compiler::parse::BuiltinVaExpr* bva)
    {
        if (!self.analyzeExpr(bva->listExpr)) {
            return false;
        }
        if (((bva->kind == compiler::parse::VaBuiltinKind::Start)
                || (bva->kind == compiler::parse::VaBuiltinKind::Copy))
            && !self.analyzeExpr(bva->secondExpr)) {
            return false;
        }
        if ((bva->kind == compiler::parse::VaBuiltinKind::Start)
            && ((self.activeFuncDecl_ == nullptr) || !self.activeFuncDecl_->isVariadic)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, bva->location, "__builtin_va_start");
            return false;
        }
        if (bva->kind == compiler::parse::VaBuiltinKind::Arg) {
            bva->targetType   = self.resolveType(bva->targetType, self.activeNamespaces_);
            bva->richType     = bva->targetType;
            bva->inferredType = bva->richType.toTypeKind();
        } else {
            bva->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
            bva->inferredType = compiler::parse::TypeKind::Void;
        }
        bva->isLValue = false;
        return true;
    }

    static compiler::parse::Type lookupStaticConstTypeInStruct(
        const Sema& self, const std::string& curName, const std::string& memberName, compiler::parse::Type fallback)
    {
        const decltype((self.structs_).end()) csit = self.structs_.find(curName);
        if ((csit == self.structs_.end()) || (csit->second == nullptr)) {
            return fallback;
        }
        for (const compiler::parse::VarDeclStmt* sc : csit->second->staticConstants) {
            if ((sc != nullptr) && (sc->name == memberName)) {
                return sc->richType;
            }
        }
        return fallback;
    }

    static bool lookupMemberStaticConstant(
        Sema& self, compiler::parse::MemberExpr* mem, const compiler::parse::StructDecl* rootSd)
    {
        std::queue<std::string> cQueue;
        std::unordered_set<std::string> cSeen;
        cQueue.push(rootSd->qualifiedName);
        cSeen.insert(rootSd->qualifiedName);
        while (!cQueue.empty()) {
            const std::string curName = std::move(cQueue.front());
            cQueue.pop();
            const decltype((self.constants_).end()) cit = self.constants_.find(curName + "::" + mem->memberName);
            if (cit != self.constants_.end()) {
                compiler::parse::Type constT {};
                constT.base        = compiler::parse::BaseTypeKind::UInt64;
                constT             = lookupStaticConstTypeInStruct(self, curName, mem->memberName, constT);
                mem->richType      = constT;
                mem->inferredType  = constT.toTypeKind();
                mem->isLValue      = false;
                mem->hasConstValue = true;
                mem->constValue    = cit->second;
                return true;
            }
            enqueueMemberConstBases(self, curName, cQueue, cSeen);
        }
        return false;
    }

    static void enqueueMemberConstBases(const Sema& self, const std::string& curName, std::queue<std::string>& cQueue,
        std::unordered_set<std::string>& cSeen)
    {
        const decltype((self.structs_).end()) bsit = self.structs_.find(curName);
        if ((bsit == self.structs_.end()) || (bsit->second == nullptr)) {
            return;
        }
        if (!bsit->second->baseStructName.empty() && cSeen.insert(bsit->second->baseStructName).second) {
            cQueue.push(bsit->second->baseStructName);
        }
        for (const compiler::parse::BaseClassSpec& bs : bsit->second->bases) {
            if (!bs.baseName.empty() && cSeen.insert(bs.baseName).second) {
                cQueue.push(bs.baseName);
            }
        }
    }

    static bool drillMemberArrowChain(Sema& self, compiler::parse::MemberExpr* mem, compiler::parse::Type& baseT)
    {
        constexpr int kMaxArrowHops = 64;
        for (int arrowHops = 0;
            !baseT.isPointer() && (baseT.base == compiler::parse::BaseTypeKind::Struct) && (arrowHops < kMaxArrowHops);
            ++arrowHops) {
            bool done = false;
            if (!stepMemberArrowHop(self, mem, baseT, done)) {
                return false;
            }
            if (done) {
                break;
            }
        }
        if (!baseT.isPointer()) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, mem->location, "arrow on non-pointer");
            return false;
        }
        --baseT.pointerDepth;
        return true;
    }

    static compiler::parse::FunctionDecl* findArrowOpDecl(Sema& self, const compiler::parse::MemberExpr* mem,
        const compiler::parse::Type& baseT, compiler::parse::Type& outRet, bool& outAmbiguous)
    {
        const bool isConstRec = baseT.isConst || baseT.isPointeeConst;
        const Sema::FunctionSignature* sig
            = self.resolveOverload(baseT.structName + "::operator->", {}, isConstRec, mem->location, outAmbiguous);
        if (outAmbiguous) {
            return nullptr;
        }
        if ((sig != nullptr) && (sig->decl != nullptr)) {
            outRet = sig->returnType;
            return sig->decl;
        }
        std::vector<compiler::parse::FunctionDecl*> tmplDecls;
        bool tmplAmbig      = false;
        std::string tmplKey = baseT.structName + "::operator->";

        const size_t savedDiags = self.diagnostics_.snapshot();
        const bool okTmpl
            = self.resolveFunctionTemplateCall(tmplKey, {}, {}, tmplDecls, tmplAmbig, mem->location, true);
        self.diagnostics_.restore(savedDiags);
        if (okTmpl && !tmplDecls.empty() && (tmplDecls[0] != nullptr)) {
            outRet = tmplDecls[0]->returnRichType;
            return tmplDecls[0];
        }
        return nullptr;
    }

    static bool stepMemberArrowHop(
        Sema& self, compiler::parse::MemberExpr* mem, compiler::parse::Type& baseT, bool& outDone)
    {
        bool ambiguous = false;
        compiler::parse::Type arrowRet {};
        compiler::parse::FunctionDecl* arrowDecl = findArrowOpDecl(self, mem, baseT, arrowRet, ambiguous);
        if (ambiguous) {
            return false;
        }
        if (arrowDecl == nullptr) {
            outDone = true;
            return true;
        }
        compiler::parse::Type effRet = arrowRet;
        effRet.isReference           = false;
        effRet.isRvalueRef           = false;
        if (effRet.isPointer()) {
            if (effRet.isArray() || effRet.isUnboundedArray) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, mem->location, mem->memberName);
                return false;
            }
            mem->resolvedDecl = arrowDecl;
            baseT             = effRet;
            outDone           = true;
            return true;
        }
        if (effRet.base != compiler::parse::BaseTypeKind::Struct) {
            outDone = true;
            return true;
        }
        wrapMemberArrowBase(self, mem, arrowDecl, arrowRet);
        baseT = effRet;
        return true;
    }

    static void wrapMemberArrowBase(Sema& self, compiler::parse::MemberExpr* mem,
        compiler::parse::FunctionDecl* arrowDecl, const compiler::parse::Type& arrowRet)
    {
        auto interMem                            = std::make_unique<compiler::parse::MemberExpr>();
        interMem->location                       = mem->location;
        interMem->base                           = mem->base;
        interMem->memberName                     = "operator->";
        interMem->isArrow                        = false;
        compiler::parse::MemberExpr* interMemRaw = interMem.get();
        self.tu_->synthesizedNodes.push_back(std::move(interMem));

        auto interCall            = std::make_unique<compiler::parse::CallExpr>();
        interCall->location       = mem->location;
        interCall->callee         = "operator->";
        interCall->calleeExpr     = interMemRaw;
        interCall->resolvedDecl   = arrowDecl;
        interCall->resolvedCallee = arrowDecl->qualifiedName;
        interCall->richType       = arrowRet;
        interCall->inferredType   = arrowRet.toTypeKind();
        interCall->isLValue       = arrowRet.isReference && !arrowRet.isRvalueRef;
        mem->base                 = interCall.get();
        self.tu_->synthesizedNodes.push_back(std::move(interCall));
    }

    static bool finalizeMemberFieldAccess(Sema& self, compiler::parse::MemberExpr* mem,
        const compiler::parse::Type& baseT, const compiler::parse::StructField& fld)
    {
        if (!self.checkMemberAccess(
                fld.ownerStruct, fld.access, mem->location, baseT.structName + "::" + mem->memberName)) {
            return false;
        }
        mem->resolvedOffsetBytes = fld.offsetBytes;
        mem->isBitfield          = fld.isBitfield;
        mem->bitOffset           = fld.bitOffset;
        mem->bitWidth            = fld.bitfieldWidthBits;
        mem->bitStorageSizeBytes = fld.isBitfield ? std::max<uint64_t>(1u, self.typeSizeAndAlign(fld.type).first) : 0u;
        mem->richType            = fld.type;
        const bool baseIsConst   = mem->isArrow ? mem->base->richType.isPointeeConst : mem->base->richType.isConst;
        if (baseIsConst && !fld.isMutable) {
            mem->richType.isConst = true;
        }
        mem->inferredType = fld.type.toTypeKind();
        mem->isLValue     = true;
        return true;
    }

    static bool analyzeMemberExpr(Sema& self, compiler::parse::MemberExpr* mem)
    {
        if (!self.analyzeExpr(mem->base)) {
            return false;
        }
        compiler::parse::Type baseT = mem->base->richType;
        if (mem->isArrow && !drillMemberArrowChain(self, mem, baseT)) {
            return false;
        }
        if (baseT.base != compiler::parse::BaseTypeKind::Struct) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, mem->location, "member on non-struct");
            return false;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(baseT.structName);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::UndeclaredIdentifier, mem->location, baseT.structName);
            return false;
        }
        compiler::parse::StructField fld;
        bool ambig = false;
        if (!self.resolveFieldLookup(sit->second, mem->memberName, fld, ambig)) {
            if (!ambig && lookupMemberStaticConstant(self, mem, sit->second)) {
                return true;
            }
            self.diagnostics_.emitError(ambig ? compiler::diag::DiagnosticId::AmbiguousMember
                                              : compiler::diag::DiagnosticId::UndeclaredIdentifier,
                mem->location, mem->memberName);
            return false;
        }
        return finalizeMemberFieldAccess(self, mem, baseT, fld);
    }

    static bool materializeSubscriptArgs(
        Sema& self, compiler::parse::SubscriptExpr* sub, const compiler::parse::FunctionDecl* decl)
    {
        if (sub->indices.size() != 1u) {
            for (size_t i = 0; (i < sub->indices.size()) && (i < decl->params.size()); ++i) {
                if (!self.materializeOperandConversion(
                        sub->indices[i], decl->params[i].richType, decl->isTemplateInstantiation)) {
                    return false;
                }
            }
            return true;
        }
        if (decl->params.empty()) {
            return true;
        }
        if (!self.materializeOperandConversion(sub->index, decl->params[0].richType, decl->isTemplateInstantiation)) {
            return false;
        }
        sub->indices[0] = sub->index;
        return true;
    }
};

namespace detail {

bool analyzeBuiltinVaExpr(Sema& self, compiler::parse::BuiltinVaExpr* bva)
{
    return SemaAccess<SemaCoreExpr4LocalTag>::analyzeBuiltinVaExpr(self, bva);
}

bool analyzeCastExpr(Sema& self, compiler::parse::CastExpr* cast)
{
    return SemaAccess<SemaCoreExpr4LocalTag>::analyzeCastExpr(self, cast);
}

bool analyzeMemberExpr(Sema& self, compiler::parse::MemberExpr* mem)
{
    return SemaAccess<SemaCoreExpr4LocalTag>::analyzeMemberExpr(self, mem);
}

bool analyzeNoexceptExpr(Sema& self, compiler::parse::NoexceptExpr* nx)
{
    return SemaAccess<SemaCoreExpr4LocalTag>::analyzeNoexceptExpr(self, nx);
}

bool analyzeSizeofExpr(Sema& self, compiler::parse::SizeofExpr* sz)
{
    return SemaAccess<SemaCoreExpr4LocalTag>::analyzeSizeofExpr(self, sz);
}

bool materializeSubscriptArgs(
    Sema& self, compiler::parse::SubscriptExpr* sub, const compiler::parse::FunctionDecl* decl)
{
    return SemaAccess<SemaCoreExpr4LocalTag>::materializeSubscriptArgs(self, sub, decl);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
