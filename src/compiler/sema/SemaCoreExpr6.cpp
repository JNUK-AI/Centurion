/**
 * @file SemaCoreExpr6.cpp
 * @brief Expression analysis helpers for expression analysis (part 6 of 6).
 */
#include "SemaCoreExprInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreExpr6LocalTag { };

template <> struct SemaAccess<SemaCoreExpr6LocalTag> {
    static bool checkClassDeleteNotDeleted(Sema& self, const compiler::parse::DeleteExpr* de)
    {
        if (!de->operand->richType.isPointer()
            || (de->operand->richType.base != compiler::parse::BaseTypeKind::Struct)) {
            return true;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(de->operand->richType.structName);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return true;
        }
        const std::string delName = de->isArray ? "operator delete[]" : "operator delete";
        bool sawDel               = false;
        bool allDeleted           = true;
        for (const compiler::parse::FunctionDecl* m : sit->second->methods) {
            if ((m != nullptr) && (m->name == delName)) {
                sawDel     = true;
                allDeleted = allDeleted && m->isDeleted;
            }
        }
        if (sawDel && allDeleted) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::DeletedFunctionCall, de->location,
                sit->second->qualifiedName + "::" + delName);
            return false;
        }
        return true;
    }

    static bool analyzeDeleteExpr(Sema& self, compiler::parse::DeleteExpr* de)
    {
        if (!self.analyzeExpr(de->operand)) {
            return false;
        }
        if (!de->operand->richType.isPointer()
            && (de->operand->richType.base != compiler::parse::BaseTypeKind::NullPtr)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, de->location, "delete operand");
            return false;
        }
        if (!checkClassDeleteNotDeleted(self, de)) {
            return false;
        }
        de->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
        de->inferredType = compiler::parse::TypeKind::Void;
        return true;
    }

    static bool analyzeDynamicCastExpr(Sema& self, compiler::parse::DynamicCastExpr* dc)
    {
        if (self.target_.noRtti) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::RttiDisabled, dc->location, "dynamic_cast");
            return false;
        }
        if (!self.analyzeExpr(dc->expr)) {
            return false;
        }
        dc->targetType     = self.resolveType(dc->targetType, self.activeNamespaces_);
        const bool ptrCast = dc->expr->richType.isPointer() && dc->targetType.isPointer();
        const bool refCast = (dc->targetType.isReference || dc->targetType.isRvalueRef)
            && !dc->expr->richType.isPointer() && (dc->expr->richType.base == compiler::parse::BaseTypeKind::Struct)
            && (dc->targetType.base == compiler::parse::BaseTypeKind::Struct);
        if (!ptrCast && !refCast) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, dc->location, "dynamic_cast");
            return false;
        }
        dc->richType     = dc->targetType;
        dc->inferredType = dc->targetType.toTypeKind();
        dc->isLValue     = refCast && !dc->targetType.isRvalueRef;
        return true;
    }

    static bool analyzeTypeidExpr(Sema& self, compiler::parse::TypeidExpr* ti)
    {
        if (self.target_.noRtti) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::RttiDisabled, ti->location, "typeid");
            return false;
        }
        if (ti->isType) {
            ti->queryType = self.resolveType(ti->queryType, self.activeNamespaces_);
        } else if (!self.analyzeExpr(ti->queryExpr)) {
            return false;
        }
        // No action required for remaining cases.
        compiler::parse::Type tinfo {};
        tinfo.base           = compiler::parse::BaseTypeKind::Struct;
        tinfo.structName     = "std::type_info";
        tinfo.isReference    = true;
        tinfo.isPointeeConst = true;
        ti->richType         = tinfo;
        ti->inferredType     = compiler::parse::TypeKind::Int64;
        ti->isLValue         = true;
        return true;
    }

    static bool dispatchLiteralOrCoroExpr(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
    {
        compiler::parse::Expr* targetNode = std::exchange(expr, nullptr);
        outHandled                        = true;
        auto* lit                         = dynamic_cast<compiler::parse::IntLiteralExpr*>(targetNode);
        if (lit != nullptr) {
            return detail::analyzeIntLiteral(lit);
        }
        auto* fl = dynamic_cast<compiler::parse::FloatLiteralExpr*>(targetNode);
        if (fl != nullptr) {
            fl->richType = compiler::parse::Type::fromTypeKind(
                fl->isFloat32 ? compiler::parse::TypeKind::Float32 : compiler::parse::TypeKind::Float64);
            fl->inferredType = fl->richType.toTypeKind();
            return true;
        }
        auto* bl = dynamic_cast<compiler::parse::BoolLiteralExpr*>(targetNode);
        if (bl != nullptr) {
            bl->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
            bl->inferredType = compiler::parse::TypeKind::Bool;
            return true;
        }
        auto* nl = dynamic_cast<compiler::parse::NullLiteralExpr*>(targetNode);
        if (nl != nullptr) {
            nl->richType.base = compiler::parse::BaseTypeKind::NullPtr;
            nl->inferredType  = compiler::parse::TypeKind::Int64;
            return true;
        }
        auto* init = dynamic_cast<compiler::parse::InitListExpr*>(targetNode);
        if (init != nullptr) {
            return detail::analyzeInitListExpr(self, init);
        }
        auto* cy = dynamic_cast<compiler::parse::CoYieldExpr*>(targetNode);
        if (cy != nullptr) {
            return detail::analyzeCoYieldExpr(self, cy);
        }
        auto* ca = dynamic_cast<compiler::parse::CoAwaitExpr*>(targetNode);
        if (ca != nullptr) {
            return detail::analyzeCoAwaitExpr(self, ca);
        }
        auto* sl = dynamic_cast<compiler::parse::StringLiteralExpr*>(targetNode);
        if (sl != nullptr) {
            return detail::analyzeStringLiteral(sl);
        }
        outHandled = false;
        return false;
    }

    static bool dispatchRefOrOpExpr(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
    {
        compiler::parse::Expr* targetNode = std::exchange(expr, nullptr);
        outHandled                        = true;
        auto* te                          = dynamic_cast<compiler::parse::ThisExpr*>(targetNode);
        if (te != nullptr) {
            return detail::analyzeThisExpr(self, te);
        }
        auto* ref = dynamic_cast<compiler::parse::DeclRefExpr*>(targetNode);
        if (ref != nullptr) {
            return detail::analyzeDeclRefExpr(self, ref);
        }
        auto* qref = dynamic_cast<compiler::parse::QualifiedRefExpr*>(targetNode);
        if (qref != nullptr) {
            return detail::analyzeQualifiedRefExpr(self, qref);
        }
        auto* unary = dynamic_cast<compiler::parse::UnaryExpr*>(targetNode);
        if (unary != nullptr) {
            return detail::analyzeUnaryExpr(self, unary);
        }
        auto* inc = dynamic_cast<compiler::parse::IncDecExpr*>(targetNode);
        if (inc != nullptr) {
            return detail::analyzeIncDecExpr(self, inc);
        }
        auto* cast = dynamic_cast<compiler::parse::CastExpr*>(targetNode);
        if (cast != nullptr) {
            return detail::analyzeCastExpr(self, cast);
        }
        outHandled = false;
        return false;
    }

    static bool analyzeOffsetofExpr(Sema& self, compiler::parse::OffsetofExpr* offExpr)
    {
        offExpr->targetType = self.resolveType(offExpr->targetType, self.activeNamespaces_);
        int64_t evalOff     = 0;
        if (!self.evalConstExpr(offExpr, evalOff)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, offExpr->location, "__builtin_offsetof");
            return false;
        }
        offExpr->computedOffset = static_cast<uint64_t>(evalOff);
        compiler::parse::Type t {};
        t.base                 = compiler::parse::BaseTypeKind::UInt64;
        offExpr->richType      = t;
        offExpr->inferredType  = compiler::parse::TypeKind::Int64;
        offExpr->hasConstValue = true;
        offExpr->constValue    = evalOff;
        return true;
    }

    static bool analyzeTypeTraitExpr(Sema& self, compiler::parse::TypeTraitExpr* tt)
    {
        tt->lhsType = self.resolveType(tt->lhsType, self.activeNamespaces_);
        if (tt->hasRhsType) {
            tt->rhsType = self.resolveType(tt->rhsType, self.activeNamespaces_);
        }
        for (compiler::parse::Type& extra : tt->extraArgs) {
            extra = self.resolveType(extra, self.activeNamespaces_);
        }
        tt->computedValue = self.evaluateTypeTrait(tt->kind, tt->lhsType, tt->rhsType, tt->extraArgs);
        tt->richType      = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
        tt->inferredType  = compiler::parse::TypeKind::Bool;
        return true;
    }

    static bool dispatchQueryExpr(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
    {
        compiler::parse::Expr* targetNode = std::exchange(expr, nullptr);
        outHandled                        = true;
        auto* offExpr                     = dynamic_cast<compiler::parse::OffsetofExpr*>(targetNode);
        if (offExpr != nullptr) {
            return analyzeOffsetofExpr(self, offExpr);
        }
        auto* bva = dynamic_cast<compiler::parse::BuiltinVaExpr*>(targetNode);
        if (bva != nullptr) {
            return detail::analyzeBuiltinVaExpr(self, bva);
        }
        auto* sz = dynamic_cast<compiler::parse::SizeofExpr*>(targetNode);
        if (sz != nullptr) {
            return detail::analyzeSizeofExpr(self, sz);
        }
        auto* nx = dynamic_cast<compiler::parse::NoexceptExpr*>(targetNode);
        if (nx != nullptr) {
            return detail::analyzeNoexceptExpr(self, nx);
        }
        auto* al = dynamic_cast<compiler::parse::AlignofExpr*>(targetNode);
        if (al != nullptr) {
            al->queryType     = self.resolveType(al->queryType, self.activeNamespaces_);
            al->computedAlign = self.typeSizeAndAlign(al->queryType).second;
            compiler::parse::Type t {};
            t.base           = compiler::parse::BaseTypeKind::UInt64;
            al->richType     = t;
            al->inferredType = compiler::parse::TypeKind::Int64;
            return true;
        }
        auto* tt = dynamic_cast<compiler::parse::TypeTraitExpr*>(targetNode);
        if (tt != nullptr) {
            return analyzeTypeTraitExpr(self, tt);
        }
        outHandled = false;
        return false;
    }

    static bool dispatchAccessOrMiscExpr(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
    {
        compiler::parse::Expr* targetNode = std::exchange(expr, nullptr);
        outHandled                        = true;
        auto* mem                         = dynamic_cast<compiler::parse::MemberExpr*>(targetNode);
        if (mem != nullptr) {
            return detail::analyzeMemberExpr(self, mem);
        }
        auto* sub = dynamic_cast<compiler::parse::SubscriptExpr*>(targetNode);
        if (sub != nullptr) {
            return detail::analyzeSubscriptExpr(self, sub);
        }
        auto* errExpr = dynamic_cast<compiler::parse::ErrorExpr*>(targetNode);
        if (errExpr != nullptr) {
            errExpr->isLValue      = false;
            errExpr->hasConstValue = false;
            return false;
        }
        auto* ad = dynamic_cast<compiler::parse::AutoDecayExpr*>(targetNode);
        if (ad != nullptr) {
            if (!self.analyzeExpr(ad->operand)) {
                return false;
            }
            compiler::parse::Type t = ad->operand->richType;
            t.isReference           = false;
            t.isRvalueRef           = false;
            t.isConst               = false;
            t.isVolatile            = false;
            if (t.isArray()) {
                t.arrayLength = 0;
                ++t.pointerDepth;
            }
            ad->richType      = t;
            ad->inferredType  = t.toTypeKind();
            ad->isLValue      = false;
            ad->hasConstValue = ad->operand->hasConstValue;
            ad->constValue    = ad->operand->constValue;
            return true;
        }
        auto* fe = dynamic_cast<compiler::parse::FoldExpr*>(targetNode);
        if (fe != nullptr) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, fe->location, "unexpanded fold expression");
            return false;
        }
        return dispatchTernaryAllocRttiExpr(self, targetNode, outHandled);
    }

    static bool analyzeThrowExpr(Sema& self, compiler::parse::ThrowExpr* th)
    {
        if (self.target_.noExceptions) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::ExceptionsDisabled, th->location, "throw");
            return false;
        }
        if (!th->isRethrow && (th->value != nullptr) && !self.analyzeExpr(th->value)) {
            return false;
        }
        th->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
        th->inferredType = compiler::parse::TypeKind::Void;
        return true;
    }

    static bool dispatchTernaryAllocRttiExpr(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
    {
        auto* tern = dynamic_cast<compiler::parse::TernaryExpr*>(expr);
        if (tern != nullptr) {
            return detail::analyzeTernaryExpr(self, tern);
        }
        auto* th = dynamic_cast<compiler::parse::ThrowExpr*>(expr);
        if (th != nullptr) {
            return analyzeThrowExpr(self, th);
        }
        auto* ne = dynamic_cast<compiler::parse::NewExpr*>(expr);
        if (ne != nullptr) {
            return detail::analyzeNewExpr(self, ne);
        }
        auto* de = dynamic_cast<compiler::parse::DeleteExpr*>(expr);
        if (de != nullptr) {
            return analyzeDeleteExpr(self, de);
        }
        return dispatchRttiOrLambdaExpr(self, expr, outHandled);
    }

    static bool dispatchRttiOrLambdaExpr(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
    {
        compiler::parse::Expr* targetNode = std::exchange(expr, nullptr);
        auto* dc                          = dynamic_cast<compiler::parse::DynamicCastExpr*>(targetNode);
        if (dc != nullptr) {
            return analyzeDynamicCastExpr(self, dc);
        }
        auto* ti = dynamic_cast<compiler::parse::TypeidExpr*>(targetNode);
        if (ti != nullptr) {
            return analyzeTypeidExpr(self, ti);
        }
        auto* rq = dynamic_cast<compiler::parse::RequiresExpr*>(targetNode);
        if (rq != nullptr) {
            rq->cachedResult  = self.satisfiesConstraint(rq, {}, {});
            rq->richType      = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
            rq->inferredType  = compiler::parse::TypeKind::Bool;
            rq->hasConstValue = true;
            rq->constValue    = rq->cachedResult ? 1 : 0;
            return true;
        }
        auto* lam = dynamic_cast<compiler::parse::LambdaExpr*>(targetNode);
        if (lam != nullptr) {
            return self.synthesizeLambdaClosure(lam);
        }
        outHandled = false;
        return false;
    }

    static bool dispatchExprHead(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
    {
        if (expr == nullptr) {
            outHandled = true;
            return false;
        }
        bool ok = dispatchLiteralOrCoroExpr(self, expr, outHandled);
        if (outHandled) {
            return ok;
        }
        ok = dispatchRefOrOpExpr(self, expr, outHandled);
        if (outHandled) {
            return ok;
        }
        ok = dispatchQueryExpr(self, expr, outHandled);
        if (outHandled) {
            return ok;
        }
        return dispatchAccessOrMiscExpr(self, expr, outHandled);
    }
};

namespace detail {

bool dispatchExprHead(Sema& self, compiler::parse::Expr* expr, bool& outHandled)
{
    return SemaAccess<SemaCoreExpr6LocalTag>::dispatchExprHead(self, expr, outHandled);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
