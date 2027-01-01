/**
 * @file SemaCoreExpr3.cpp
 * @brief Expression analysis helpers for expression analysis (part 3 of 6).
 */
#include "SemaCoreCallInternal.hpp"
#include "SemaCoreExprInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreExpr3LocalTag { };

template <> struct SemaAccess<SemaCoreExpr3LocalTag> {
    static compiler::parse::FunctionDecl* findUniqueConstevalAddrTarget(const Sema& self, const std::string& refName)
    {
        const decltype((self.overloads_).end()) ovIt = self.overloads_.find(refName);
        if (ovIt != self.overloads_.end()) {
            compiler::parse::FunctionDecl* uniqueNonFriend = nullptr;
            size_t nonFriendCount                          = 0;
            bool allConsteval                              = true;
            for (const Sema::FunctionSignature& sig : ovIt->second) {
                if ((sig.decl != nullptr) && !sig.decl->isFriend) {
                    ++nonFriendCount;
                    uniqueNonFriend = sig.decl;
                    allConsteval    = allConsteval && sig.decl->isConsteval;
                }
            }
            if ((nonFriendCount == 1) || ((nonFriendCount > 0) && allConsteval)) {
                return uniqueNonFriend;
            }
        }
        const decltype((self.functions_).end()) fit = self.functions_.find(refName);
        return (fit != self.functions_.end()) ? fit->second.decl : nullptr;
    }

    static bool isFuncDesignatorAddrOf(const compiler::parse::UnaryExpr* unary, const compiler::parse::Type& opT)
    {
        if ((opT.base != compiler::parse::BaseTypeKind::Void) || (opT.pointerDepth != 1)) {
            return false;
        }
        return (dynamic_cast<const compiler::parse::DeclRefExpr*>(unary->operand) != nullptr)
            || (dynamic_cast<const compiler::parse::QualifiedRefExpr*>(unary->operand) != nullptr);
    }

    static bool isArrayLValueOperand(const compiler::parse::Expr* op, const compiler::parse::Type& opT)
    {
        if (!opT.isArray()) {
            return false;
        }
        return (dynamic_cast<const compiler::parse::DeclRefExpr*>(op) != nullptr)
            || (dynamic_cast<const compiler::parse::QualifiedRefExpr*>(op) != nullptr)
            || (dynamic_cast<const compiler::parse::MemberExpr*>(op) != nullptr)
            || (dynamic_cast<const compiler::parse::SubscriptExpr*>(op) != nullptr);
    }

    static bool analyzeUnaryAddressOf(Sema& self, compiler::parse::UnaryExpr* unary)
    {
        const compiler::parse::Type& opT = unary->operand->richType;
        if (!unary->operand->isLValue) {
            if (isFuncDesignatorAddrOf(unary, opT)) {
                return analyzeFuncDesignatorAddrOf(self, unary, opT);
            }
            if (isArrayLValueOperand(unary->operand, opT)) {
                compiler::parse::Type ptrT = opT;
                ptrT.arrayLength           = 0;
                ++ptrT.pointerDepth;
                unary->richType     = ptrT;
                unary->inferredType = compiler::parse::TypeKind::Int64;
                return true;
            }
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, unary->location, "address-of rvalue");
            return false;
        }
        compiler::parse::Type ptrT = opT;
        ptrT.isReference           = false;
        ptrT.isRvalueRef           = false;
        if (ptrT.pointerDepth == 0) {
            ptrT.isPointeeConst    = ptrT.isConst;
            ptrT.isPointeeVolatile = ptrT.isVolatile;
            ptrT.isConst           = false;
            ptrT.isVolatile        = false;
        }
        ++ptrT.pointerDepth;
        ptrT.canonicalType
            = ((self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr) && ptrT.canonicalType.isValid())
            ? self.tu_->typeSystem->getPointerTo(ptrT.canonicalType)
            : compiler::parse::QualType {};
        unary->richType     = ptrT;
        unary->inferredType = compiler::parse::TypeKind::Int64;
        return true;
    }

    static bool analyzeFuncDesignatorAddrOf(
        Sema& self, compiler::parse::UnaryExpr* unary, const compiler::parse::Type& opT)
    {
        compiler::parse::FunctionDecl* targetFn = nullptr;
        std::string refName;
        const auto* dr = dynamic_cast<const compiler::parse::DeclRefExpr*>(unary->operand);
        if (dr != nullptr) {
            targetFn = dr->resolvedFuncDecl;
            refName  = !dr->resolvedGlobalName.empty() ? dr->resolvedGlobalName : dr->name;
        } else {
            const auto* qr = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(unary->operand);
            if (qr != nullptr) {
                targetFn = qr->resolvedFuncDecl;
                refName  = !qr->resolvedQualifiedName.empty() ? qr->resolvedQualifiedName : qr->name;
            }
        }
        // [basic.start.main] Taking the address of the global entry point is ill-formed.
        if ((refName == "main") && self.overloads_.contains("main")) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, unary->location, "address of main");
            return false;
        }
        if ((targetFn == nullptr) && !refName.empty()) {
            targetFn = findUniqueConstevalAddrTarget(self, refName);
        }
        if (!detail::checkConstevalAddrOf(self, unary, targetFn)) {
            return false;
        }
        unary->richType     = opT;
        unary->inferredType = compiler::parse::TypeKind::Int64;
        return true;
    }

    static bool analyzeUnaryDeref(Sema& self, compiler::parse::UnaryExpr* unary)
    {
        const compiler::parse::Type& opT = unary->operand->richType;
        if (!opT.isPointer() && (opT.base == compiler::parse::BaseTypeKind::Struct)) {
            bool handled  = false;
            const bool ok = tryOverloadedDeref(self, unary, opT, handled);
            if (handled) {
                return ok;
            }
        }
        if (!opT.isPointer()) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, unary->location, "dereference non-pointer");
            return false;
        }
        compiler::parse::Type valT = opT;
        --valT.pointerDepth;
        valT.isReference = false;
        valT.isRvalueRef = false;
        if (valT.canonicalType.isValid() && (self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr)) {
            const compiler::parse::TypeSystem& ts = *self.tu_->typeSystem;
            compiler::parse::QualType curQt       = valT.canonicalType;
            if ((ts.kindOf(curQt) == compiler::parse::TypeNodeKind::LValueRef)
                || (ts.kindOf(curQt) == compiler::parse::TypeNodeKind::RValueRef)) {
                curQt = ts.nodeOf(curQt.id).pointee;
            }
            if ((ts.kindOf(curQt) == compiler::parse::TypeNodeKind::Pointer) && ts.nodeOf(curQt.id).pointee.isValid()) {
                valT.canonicalType = ts.nodeOf(curQt.id).pointee;
            }
        }
        if (valT.pointerDepth == 0) {
            valT.isConst           = opT.isPointeeConst;
            valT.isVolatile        = opT.isPointeeVolatile;
            valT.isPointeeConst    = false;
            valT.isPointeeVolatile = false;
        }
        unary->richType     = valT;
        unary->inferredType = valT.toTypeKind();
        unary->isLValue     = true;
        return true;
    }

    static bool tryOverloadedDeref(
        Sema& self, compiler::parse::UnaryExpr* unary, const compiler::parse::Type& opT, bool& outHandled)
    {
        outHandled            = false;
        bool ambiguous        = false;
        const bool isConstRec = opT.isConst || opT.isPointeeConst;
        const Sema::FunctionSignature* sig
            = self.resolveOverload(opT.structName + "::operator*", {}, isConstRec, unary->location, ambiguous);
        if (ambiguous) {
            outHandled = true;
            return false;
        }
        if (sig != nullptr) {
            // [dcl.spec.auto] Resolve a placeholder before the dereference enters a constraint.
            // @satisfies REQ-CPP23-7-02-L15
            unary->resolvedDecl = sig->decl;
            unary->richType     = sig->returnType;
            if ((unary->resolvedDecl != nullptr) && (unary->richType.base == compiler::parse::BaseTypeKind::Auto)) {
                if (!detail::deduceAutoReturn(self, unary->resolvedDecl, true, true)) {
                    outHandled = true;
                    return false;
                }
                unary->richType = unary->resolvedDecl->returnRichType;
            }
            unary->inferredType = unary->richType.toTypeKind();
            unary->isLValue     = unary->richType.isReference && !unary->richType.isRvalueRef;
            outHandled          = true;
            return true;
        }
        std::vector<compiler::parse::FunctionDecl*> tmplDecls;
        bool tmplAmbig      = false;
        std::string tmplKey = opT.structName + "::operator*";
        if (self.resolveFunctionTemplateCall(tmplKey, {}, {}, tmplDecls, tmplAmbig, unary->location, false)
            && !tmplDecls.empty() && (tmplDecls[0] != nullptr)) {
            unary->resolvedDecl = tmplDecls[0];
            unary->richType     = tmplDecls[0]->returnRichType;
            unary->inferredType = unary->richType.toTypeKind();
            unary->isLValue     = unary->richType.isReference && !unary->richType.isRvalueRef;
            outHandled          = true;
            return true;
        }
        if (tmplAmbig) {
            outHandled = true;
            return false;
        }
        return true;
    }

    static bool tryOverloadedUnaryOp(
        Sema& self, compiler::parse::UnaryExpr* unary, const compiler::parse::Type& opT, bool& outHandled)
    {
        outHandled = false;
        if (opT.isPointer()) {
            return true;
        }
        if ((unary->op == compiler::parse::UnaryOp::Negate) && (opT.base == compiler::parse::BaseTypeKind::Struct)) {
            return tryUnaryNegateOverload(self, unary, opT, outHandled);
        }
        if ((unary->op == compiler::parse::UnaryOp::LogicalNot)
            && (opT.base == compiler::parse::BaseTypeKind::Struct)) {
            return tryUnaryNotOverload(self, unary, opT, outHandled);
        }
        if (((unary->op == compiler::parse::UnaryOp::BitNot) || (unary->op == compiler::parse::UnaryOp::Negate)
                || (unary->op == compiler::parse::UnaryOp::Plus))
            && ((opT.base == compiler::parse::BaseTypeKind::Struct)
                || (opT.base == compiler::parse::BaseTypeKind::Enum))) {
            return tryUnaryGenericOverload(self, unary, opT, outHandled);
        }
        return true;
    }

    static bool tryUnaryNegateOverload(
        Sema& self, compiler::parse::UnaryExpr* unary, const compiler::parse::Type& opT, bool& outHandled)
    {
        bool ambiguous        = false;
        const bool isConstRec = opT.isConst || opT.isPointeeConst;
        const Sema::FunctionSignature* sig
            = self.resolveOverload(opT.structName + "::operator-", {}, isConstRec, unary->location, ambiguous);
        if (ambiguous) {
            outHandled = true;
            return false;
        }
        if (sig == nullptr) {
            sig = self.resolveOverload("operator-", { opT }, false, unary->location, ambiguous);
            if (ambiguous) {
                outHandled = true;
                return false;
            }
        }
        if (sig != nullptr) {
            unary->resolvedDecl = sig->decl;
            unary->richType     = sig->returnType;
            unary->inferredType = sig->returnType.toTypeKind();
            outHandled          = true;
        }
        return true;
    }

    static bool tryUnaryNotOverload(
        Sema& self, compiler::parse::UnaryExpr* unary, const compiler::parse::Type& opT, bool& outHandled)
    {
        bool ambiguous        = false;
        const bool isConstRec = opT.isConst || opT.isPointeeConst;
        const Sema::FunctionSignature* sig
            = self.resolveOverload(opT.structName + "::operator!", {}, isConstRec, unary->location, ambiguous);
        if (ambiguous) {
            outHandled = true;
            return false;
        }
        if (sig != nullptr) {
            unary->resolvedDecl = sig->decl;
            unary->richType     = sig->returnType;
            unary->inferredType = sig->returnType.toTypeKind();
            outHandled          = true;
            return true;
        }
        if (!self.convertToBoolIfStruct(unary->operand)) {
            outHandled = true;
            return false;
        }
        return true;
    }

    static bool tryUnaryGenericOverload(
        Sema& self, compiler::parse::UnaryExpr* unary, const compiler::parse::Type& opT, bool& outHandled)
    {
        const std::string opName = (unary->op == compiler::parse::UnaryOp::BitNot)
            ? "operator~"
            : ((unary->op == compiler::parse::UnaryOp::Negate) ? "operator-" : "operator+");
        if (opT.base == compiler::parse::BaseTypeKind::Struct) {
            bool ambiguous        = false;
            const bool isConstRec = opT.isConst || opT.isPointeeConst;
            const Sema::FunctionSignature* sig
                = self.resolveOverload(opT.structName + "::" + opName, {}, isConstRec, unary->location, ambiguous);
            if (ambiguous) {
                outHandled = true;
                return false;
            }
            if (sig != nullptr) {
                unary->resolvedDecl = sig->decl;
                unary->richType     = sig->returnType;
                unary->inferredType = sig->returnType.toTypeKind();
                outHandled          = true;
                return true;
            }
        }
        return tryUnaryAdlOverload(self, unary, opT, opName, outHandled);
    }

    static bool tryUnaryAdlOverload(Sema& self, compiler::parse::UnaryExpr* unary, const compiler::parse::Type& opT,
        const std::string& opName, bool& outHandled)
    {
        std::vector<compiler::parse::FunctionDecl*> freeDecls;
        self.scopeGraph_.collectUnqualifiedFunctions(opName, self.activeNamespaces_, self.blockUsings_, freeDecls);
        self.scopeGraph_.collectADLFunctions(
            opName, { opT }, self.structs_, self.tu_ != nullptr ? self.tu_->typeSystem : nullptr, freeDecls);
        if (freeDecls.empty()) {
            return true;
        }
        std::vector<OverloadCandidate> cands;
        for (compiler::parse::FunctionDecl* fn : freeDecls) {
            if ((fn == nullptr) || (fn->params.size() != 1u)) {
                continue;
            }
            OverloadCandidate c;
            c.decl                    = fn;
            c.isTemplateInstantiation = fn->isTemplateInstantiation;
            c.resolvedKey             = fn->qualifiedName.empty() ? opName : fn->qualifiedName;
            c.icsList.push_back(
                self.buildICS(unary->operand, opT, fn->params[0].richType, true, false, c.isTemplateInstantiation));
            cands.push_back(std::move(c));
        }
        bool ambiguous               = false;
        const OverloadCandidate* win = self.resolveOverloadCandidates(cands, false, unary->location, ambiguous);
        if (ambiguous) {
            outHandled = true;
            return false;
        }
        if ((win != nullptr) && (win->decl != nullptr)) {
            unary->resolvedDecl = win->decl;
            unary->richType     = win->decl->returnRichType;
            unary->inferredType = win->decl->returnRichType.toTypeKind();
            unary->isLValue     = unary->richType.isReference && !unary->richType.isRvalueRef;
            outHandled          = true;
        }
        return true;
    }

    static bool analyzeUnaryExpr(Sema& self, compiler::parse::UnaryExpr* unary)
    {
        if (unary->op == compiler::parse::UnaryOp::AddressOf) {
            bool mpHandled  = false;
            const bool mpOk = detail::tryResolveMemberPointerAddrOf(self, unary, mpHandled);
            if (mpHandled) {
                return mpOk;
            }
        }
        if (!self.analyzeExpr(unary->operand)) {
            return false;
        }
        if (unary->op == compiler::parse::UnaryOp::AddressOf) {
            return analyzeUnaryAddressOf(self, unary);
        }
        if (unary->op == compiler::parse::UnaryOp::Deref) {
            return analyzeUnaryDeref(self, unary);
        }
        const compiler::parse::Type& opT = unary->operand->richType;
        bool ovHandled                   = false;
        const bool ovOk                  = tryOverloadedUnaryOp(self, unary, opT, ovHandled);
        if (ovHandled) {
            return ovOk;
        }
        return finalizeBuiltinUnary(self, unary);
    }

    static bool finalizeBuiltinUnary(Sema& self, compiler::parse::UnaryExpr* unary)
    {
        const compiler::parse::Type& checkedOpT = unary->operand->richType;
        if (!isScalarOrPointer(checkedOpT)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, unary->location, "unary operand");
            return false;
        }
        if ((unary->op == compiler::parse::UnaryOp::BitNot) && checkedOpT.isFloatingPoint()) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, unary->location, "bitwise not on float");
            return false;
        }
        compiler::parse::Type opVal = checkedOpT;
        opVal.isReference           = false;
        opVal.isRvalueRef           = false;
        if (unary->op == compiler::parse::UnaryOp::LogicalNot) {
            unary->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
            unary->inferredType = compiler::parse::TypeKind::Bool;
            return true;
        }
        if (opVal.isFloatingPoint()) {
            unary->richType     = opVal;
            unary->inferredType = opVal.toTypeKind();
            return true;
        }
        const auto* bfMem = dynamic_cast<const compiler::parse::MemberExpr*>(unary->operand);
        if ((bfMem != nullptr) && bfMem->isBitfield && (bfMem->bitWidth < 32u) && opVal.isIntegral()
            && (opVal.base != compiler::parse::BaseTypeKind::Enum)) {
            unary->richType = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32);
        } else {
            unary->richType = (opVal.scalarSizeBytes() < 4)
                ? compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32)
                : opVal;
        }
        unary->inferredType = unary->richType.toTypeKind();
        return true;
    }

    static bool analyzeIncDecExpr(Sema& self, compiler::parse::IncDecExpr* inc)
    {
        if (!self.analyzeExpr(inc->operand) || !inc->operand->isLValue) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, inc->location, "inc/dec operand");
            return false;
        }
        const compiler::parse::Type& opT = inc->operand->richType;
        if ((opT.base == compiler::parse::BaseTypeKind::Struct) && !opT.isPointer()) {
            return analyzeStructIncDec(self, inc, opT);
        }
        if (!isScalarOrPointer(opT)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, inc->location, "inc/dec operand");
            return false;
        }
        inc->richType     = opT;
        inc->inferredType = inc->richType.toTypeKind();
        inc->isLValue     = inc->isPrefix;
        return true;
    }

    static bool analyzeStructIncDec(Sema& self, compiler::parse::IncDecExpr* inc, const compiler::parse::Type& opT)
    {
        const std::string opName = inc->isIncrement ? "operator++" : "operator--";
        std::vector<compiler::parse::Type> memArgs;
        if (!inc->isPrefix) {
            memArgs.push_back(compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32));
        }
        bool ambiguous = false;
        const Sema::FunctionSignature* sig
            = self.resolveOverload(opT.structName + "::" + opName, memArgs, false, inc->location, ambiguous);
        if (ambiguous) {
            return false;
        }
        if (sig == nullptr) {
            std::vector<compiler::parse::Type> freeArgs { opT };
            if (!inc->isPrefix) {
                freeArgs.push_back(compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32));
            }
            sig = self.resolveOverload(opName, freeArgs, false, inc->location, ambiguous);
            if (ambiguous) {
                return false;
            }
        }
        if (sig == nullptr) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, inc->location, "inc/dec operand");
            return false;
        }
        inc->resolvedDecl = sig->decl;
        inc->richType     = sig->returnType;
        inc->inferredType = sig->returnType.toTypeKind();
        inc->isLValue     = inc->richType.isReference && !inc->richType.isRvalueRef;
        return true;
    }

    static bool needsCastBaseOffsetCheck(const compiler::parse::Type& srcBase, const compiler::parse::Type& dstBase)
    {
        return (srcBase.isPointer() == dstBase.isPointer()) && (srcBase.isPointer() || dstBase.isReference)
            && (srcBase.base == compiler::parse::BaseTypeKind::Struct)
            && (dstBase.base == compiler::parse::BaseTypeKind::Struct) && (srcBase.structName != dstBase.structName);
    }

    static bool checkCastBaseOffset(Sema& self, compiler::parse::CastExpr* cast)
    {
        const compiler::parse::Type& srcBase = cast->expr->richType;
        const compiler::parse::Type& dstBase = cast->targetType;
        if (!needsCastBaseOffsetCheck(srcBase, dstBase)) {
            return true;
        }
        const bool isUp   = self.isDerivedFrom(srcBase.structName, dstBase.structName);
        const bool isDown = !isUp && self.isDerivedFrom(dstBase.structName, srcBase.structName);
        if (!isUp && !isDown) {
            return true;
        }
        const std::string& derivedName       = isUp ? srcBase.structName : dstBase.structName;
        const std::string& baseName          = isUp ? dstBase.structName : srcBase.structName;
        uint64_t off                         = 0;
        bool ambig                           = false;
        compiler::parse::AccessSpecifier acc = compiler::parse::AccessSpecifier::Public;
        if (!self.findBaseSubobjectOffset(derivedName, baseName, off, ambig, acc)) {
            if (ambig) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::AmbiguousMember, cast->location, dstBase.structName);
                return false;
            }
            return true;
        }
        if ((acc == compiler::parse::AccessSpecifier::Private) && !self.isFriendOf(derivedName)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::AccessViolation, cast->location, baseName);
            return false;
        }
        cast->baseOffsetDelta = isUp ? static_cast<int64_t>(off) : -static_cast<int64_t>(off);
        return true;
    }
};

namespace detail {

bool analyzeIncDecExpr(Sema& self, compiler::parse::IncDecExpr* inc)
{
    return SemaAccess<SemaCoreExpr3LocalTag>::analyzeIncDecExpr(self, inc);
}

bool analyzeUnaryExpr(Sema& self, compiler::parse::UnaryExpr* unary)
{
    return SemaAccess<SemaCoreExpr3LocalTag>::analyzeUnaryExpr(self, unary);
}

bool checkCastBaseOffset(Sema& self, compiler::parse::CastExpr* cast)
{
    return SemaAccess<SemaCoreExpr3LocalTag>::checkCastBaseOffset(self, cast);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
