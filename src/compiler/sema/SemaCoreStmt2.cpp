/**
 * @file SemaCoreStmt2.cpp
 * @brief Statement analysis helpers for statement analysis (part 2 of 4).
 */
#include "SemaCoreExprInternal.hpp"
#include "SemaCoreStmtInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreStmt2LocalTag { };

template <> struct SemaAccess<SemaCoreStmt2LocalTag> {
    using TmplCtorPickCtx  = detail::TmplCtorPickCtx;
    using UserConvInitOpts = detail::UserConvInitOpts;
    using VarDeclState     = detail::VarDeclState;

    static bool isScalarIntegralBraceInit(const compiler::parse::VarDeclStmt* varDecl)
    {
        return varDecl->hasBraceInit && (varDecl->initValues.size() == 1) && !varDecl->richType.isPointer()
            && !varDecl->richType.isReference && !varDecl->richType.isArray() && varDecl->richType.isIntegral();
    }

    static bool checkNarrowingBraceInit(Sema& self, const compiler::parse::VarDeclStmt* varDecl)
    {
        if (!isScalarIntegralBraceInit(varDecl) || (varDecl->initValues[0] == nullptr)) {
            return true;
        }
        compiler::parse::Expr* initExpr    = varDecl->initValues[0];
        const compiler::parse::Type& initT = initExpr->richType;
        if (initT.isFloatingPoint()) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::NarrowingConversion, initExpr->location, varDecl->name);
            return false;
        }
        if (varDecl->richType.isUnsigned() && initT.isIntegral() && !initT.isUnsigned()) {
            int64_t constVal = 0;
            bool isConstInt  = false;
            if (initExpr->hasConstValue) {
                constVal   = initExpr->constValue;
                isConstInt = true;
            } else {
                isConstInt = self.evalConstExpr(initExpr, constVal);
            }
            if (isConstInt && (constVal < 0)) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::NarrowingConversion, initExpr->location, varDecl->name);
                return false;
            }
        }
        return true;
    }

    static bool coerceVarInitListElements(Sema& self, compiler::parse::VarDeclStmt* varDecl)
    {
        if (varDecl->initValues.empty() || varDecl->richType.isPointer() || varDecl->richType.isReference) {
            return true;
        }
        if (varDecl->richType.isArray()) {
            compiler::parse::Type elemT = varDecl->richType;
            elemT.arrayLength           = 0;
            elemT.isConst               = false;
            elemT.canonicalType         = compiler::parse::QualType {};
            for (compiler::parse::Expr*& elem : varDecl->initValues) {
                if (!self.coerceAggregateElem(elem, elemT)) {
                    return false;
                }
            }
            return true;
        }
        if ((varDecl->richType.base != compiler::parse::BaseTypeKind::Struct)
            || self.overloads_.contains(varDecl->richType.structName + "::__ctor")) {
            return true;
        }
        return coerceVarStructAggregate(self, varDecl);
    }

    static bool coerceVarStructAggregate(Sema& self, compiler::parse::VarDeclStmt* varDecl)
    {
        const decltype((self.structs_).end()) sit = self.structs_.find(varDecl->richType.structName);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return true;
        }
        const compiler::parse::StructDecl* sd = sit->second;
        const bool hasAnyDesig = std::any_of(varDecl->initDesignators.begin(), varDecl->initDesignators.end(),
            [](const std::string& d) { return !d.empty(); });
        if (hasAnyDesig) {
            for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                const compiler::parse::StructField* fPtr = findStructFieldForInit(varDecl, sd, i);
                if ((fPtr != nullptr) && (varDecl->initValues[i] != nullptr)
                    && !self.coerceAggregateElem(varDecl->initValues[i], fPtr->type)) {
                    return false;
                }
            }
            return true;
        }
        size_t elemIdx = 0;
        for (size_t fi = 0; (fi < sd->fields.size()) && (elemIdx < varDecl->initValues.size()); ++fi) {
            const compiler::parse::StructField& f = sd->fields[fi];
            if (f.type.isArray() && !f.type.isPointer() && !f.type.isReference && (f.type.arrayLength > 0)) {
                if (dynamic_cast<compiler::parse::InitListExpr*>(varDecl->initValues[elemIdx]) != nullptr) {
                    if (!self.coerceAggregateElem(varDecl->initValues[elemIdx], f.type)) {
                        return false;
                    }
                    ++elemIdx;
                    continue;
                }
                // [ISO/IEC 14882:2024 §9.4.2/14] Brace-elided elements for array subobjects.
                compiler::parse::Type elemT = f.type;
                elemT.arrayLength           = 0;
                elemT.isConst               = false;
                elemT.canonicalType         = compiler::parse::QualType {};
                for (size_t ai = 0;
                    (ai < static_cast<size_t>(f.type.arrayLength)) && (elemIdx < varDecl->initValues.size()); ++ai) {
                    if ((varDecl->initValues[elemIdx] != nullptr)
                        && !self.coerceAggregateElem(varDecl->initValues[elemIdx], elemT)) {
                        return false;
                    }
                    ++elemIdx;
                }
            } else {
                if ((varDecl->initValues[elemIdx] != nullptr)
                    && !self.coerceAggregateElem(varDecl->initValues[elemIdx], f.type)) {
                    return false;
                }
                ++elemIdx;
            }
        }
        return true;
    }

    static const compiler::parse::StructField* findStructFieldForInit(
        const compiler::parse::VarDeclStmt* varDecl, const compiler::parse::StructDecl* sd, size_t i)
    {
        if ((i < varDecl->initDesignators.size()) && !varDecl->initDesignators[i].empty()) {
            for (const compiler::parse::StructField& f : sd->fields) {
                if (f.name == varDecl->initDesignators[i]) {
                    return &f;
                }
            }
            return nullptr;
        }
        return (i < sd->fields.size()) ? &sd->fields[i] : nullptr;
    }

    static bool tryInitListCtorOnVar(
        Sema& self, compiler::parse::VarDeclStmt* varDecl, const std::string& ctorKey, bool& outHandled)
    {
        if (!varDecl->hasBraceInit) {
            return true;
        }
        detail::StdInitListCtorResult ilRes;
        if (!detail::pickBestStdInitListCtor(self, ctorKey, varDecl->initValues, varDecl->location, ilRes)) {
            return false;
        }
        if (ilRes.decl == nullptr) {
            return true;
        }
        varDecl->resolvedDecl = ilRes.decl;
        varDecl->initValues.clear();
        varDecl->initValues.push_back(ilRes.initList.get());
        self.tu_->synthesizedNodes.push_back(std::move(ilRes.initList));
        outHandled = true;
        return self.appendCtorDefaultArgs(varDecl->initValues, ilRes.decl, 1u, varDecl->location);
    }

    /**
     * @brief Identify default constructors that need arguments at the call site [class.default.ctor].
     * @param candidates Registered constructors of the declared class.
     * @return True when a constructor has only defaulted parameters.
     * @satisfies REQ-CPP23-11-03-L02
     */
    static bool needsDefaultArguments(const std::vector<Sema::FunctionSignature>& candidates)
    {
        for (const Sema::FunctionSignature& candidate : candidates) {
            const compiler::parse::FunctionDecl* decl = candidate.decl;
            if ((decl != nullptr) && !decl->params.empty() && (decl->params.front().defaultValue != nullptr)) {
                return true;
            }
        }
        return false;
    }

    static bool resolveDirectVarCtor(Sema& self, compiler::parse::VarDeclStmt* varDecl)
    {
        if (varDecl->richType.isArray() || (varDecl->richType.base != compiler::parse::BaseTypeKind::Struct)
            || varDecl->richType.isPointer() || varDecl->richType.isReference) {
            return true;
        }
        const std::string ctorKey = varDecl->richType.structName + "::__ctor";
        const bool hasTmplCtor    = detail::hasTemplateCtorForKey(self, ctorKey);
        if (!self.overloads_.contains(ctorKey) && !hasTmplCtor) {
            return true;
        }
        if (varDecl->initValues.empty()) {
            if (!self.overloads_.contains(ctorKey) || (varDecl->initializer != nullptr)
                || !needsDefaultArguments(self.overloads_.at(ctorKey))) {
                return true;
            }
            return resolveDirectVarCtorOverload(self, varDecl, ctorKey);
        }
        bool handledInitList = false;
        if (!tryInitListCtorOnVar(self, varDecl, ctorKey, handledInitList)) {
            return false;
        }
        if (handledInitList) {
            return true;
        }
        return resolveDirectVarCtorOverload(self, varDecl, ctorKey);
    }

    static bool resolveDirectVarCtorOverload(
        Sema& self, compiler::parse::VarDeclStmt* varDecl, const std::string& ctorKey)
    {
        std::vector<compiler::parse::Type> ctorArgs;
        ctorArgs.reserve(varDecl->initValues.size());
        for (const compiler::parse::Expr* elem : varDecl->initValues) {
            compiler::parse::Type et = elem->richType;
            et.isRvalueRef           = !elem->isLValue;
            ctorArgs.push_back(std::move(et));
        }
        bool ambiguous                         = false;
        const Sema::FunctionSignature* ctorSig = self.resolveWithOperands(
            ctorKey, { ctorArgs, &varDecl->initValues }, false, varDecl->location, ambiguous);
        if (ambiguous) {
            return false;
        }
        if (ctorSig == nullptr) {
            return fallbackDirectVarCtor(self, varDecl, ctorArgs);
        }
        if (!self.checkMemberAccess(ctorSig->decl->ownerStruct, ctorSig->decl->access, varDecl->location, ctorKey)) {
            return false;
        }
        varDecl->resolvedDecl      = ctorSig->decl;
        const size_t origInitCount = varDecl->initValues.size();
        for (size_t ai = 0; (ai < origInitCount) && (ai < ctorSig->decl->params.size()); ++ai) {
            if (!self.materializeOperandConversion(varDecl->initValues[ai], ctorSig->decl->params[ai].richType,
                    ctorSig->decl->isTemplateInstantiation)) {
                return false;
            }
        }
        return self.appendCtorDefaultArgs(varDecl->initValues, ctorSig->decl, origInitCount, varDecl->location);
    }

    static bool fallbackDirectVarCtor(
        Sema& self, compiler::parse::VarDeclStmt* varDecl, const std::vector<compiler::parse::Type>& ctorArgs)
    {
        bool handled = false;
        TmplCtorPickCtx ctx {};
        ctx.varDecl  = varDecl;
        ctx.args     = &varDecl->initValues;
        ctx.argTypes = &ctorArgs;
        ctx.isDirect = true;
        if (!detail::resolveTemplateVarCtor(self, ctx, handled)) {
            return false;
        }
        if (!handled && (varDecl->initValues.size() == 1)
            && (varDecl->initValues[0]->richType.base == compiler::parse::BaseTypeKind::Struct)
            && !varDecl->initValues[0]->richType.isPointer()) {
            if (varDecl->initValues[0]->richType.structName == varDecl->richType.structName) {
                varDecl->initializer = varDecl->initValues[0];
                varDecl->initValues.clear();
                handled = true;
            } else {
                UserConvInitOpts opts {};
                opts.allowExplicit   = true;
                opts.clearInitValues = true;
                detail::tryUserConvOnVarInit(self, varDecl, varDecl->initValues[0], opts, handled);
            }
        }
        if (!handled) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
            return false;
        }
        return true;
    }

    static void foldConstexprVarInit(Sema& self, compiler::parse::VarDeclStmt* varDecl, const APValue& initAP)
    {
        if (!varDecl->isConstexpr || (varDecl->initializer == nullptr)) {
            return;
        }
        if (varDecl->richType.isIntegral() && (initAP.kind == APValueKind::Int)) {
            auto folded          = std::make_unique<compiler::parse::IntLiteralExpr>();
            folded->location     = varDecl->initializer->location;
            folded->value        = initAP.intVal;
            folded->richType     = varDecl->richType;
            folded->inferredType = varDecl->richType.toTypeKind();
            folded->is64Bit      = (varDecl->richType.scalarSizeBytes() == 8);
            folded->isUnsigned   = varDecl->richType.isUnsigned();
            varDecl->initializer = folded.get();
            self.tu_->synthesizedNodes.push_back(std::move(folded));
        } else if (varDecl->richType.isFloatingPoint() && (initAP.kind == APValueKind::Float)) {
            auto folded          = std::make_unique<compiler::parse::FloatLiteralExpr>();
            folded->location     = varDecl->initializer->location;
            folded->value        = initAP.floatVal;
            folded->isFloat32    = initAP.isFloat32;
            folded->richType     = varDecl->richType;
            folded->inferredType = varDecl->richType.toTypeKind();
            varDecl->initializer = folded.get();
            self.tu_->synthesizedNodes.push_back(std::move(folded));
        }
        // No action required for remaining cases.
    }

    static void recordLocalConstValue(Sema& self, const std::string& name, const APValue& val)
    {
        if (self.localConstValues_.empty()) {
            self.localConstValues_.emplace_back();
        }
        self.localConstValues_.back()[name] = val;
    }

    static bool isConstantUsableVar(const compiler::parse::VarDeclStmt* vd)
    {
        return vd->isConstexpr
            || (vd->richType.isConst
                && (vd->richType.isIntegral() || (vd->richType.base == compiler::parse::BaseTypeKind::Enum)));
    }

    static bool evaluateLocalConstVar(Sema& self, compiler::parse::VarDeclStmt* varDecl)
    {
        if (varDecl->isConstexpr || varDecl->isConstinit) {
            APValue initAP;
            if (!self.evalConstVarInit(varDecl->richType, varDecl->initializer, varDecl->initValues,
                    varDecl->resolvedDecl, initAP, varDecl->isConstinit && !varDecl->isConstexpr)) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::ConstEvalRequired, varDecl->location, varDecl->name);
                return false;
            }
            if (isConstantUsableVar(varDecl)) {
                recordLocalConstValue(self, varDecl->name, initAP);
            }
            foldConstexprVarInit(self, varDecl, initAP);
            return true;
        }
        // [dcl.init] A single direct initialiser can supply an integral constant.
        // @satisfies REQ-CPP23-9-01-L14
        compiler::parse::Expr* scalar = varDecl->initializer;
        if ((scalar == nullptr) && (varDecl->initValues.size() == 1)) {
            scalar = varDecl->initValues.front();
        }
        if ((scalar != nullptr) && varDecl->richType.isConst && varDecl->richType.isIntegral()) {
            int64_t val = 0;
            if (self.evalConstExpr(scalar, val)) {
                const uint8_t bits = static_cast<uint8_t>(varDecl->richType.scalarSizeBytes() * 8);
                recordLocalConstValue(self, varDecl->name,
                    APValue::makeInt(val, varDecl->richType.isUnsigned(), static_cast<uint8_t>(bits == 0 ? 32 : bits),
                        varDecl->richType));
            }
        }
        return true;
    }

    static bool analyzeVarDeclStmt(Sema& self, compiler::parse::VarDeclStmt* varDecl)
    {
        varDecl->richType = self.resolveType(varDecl->richType, self.activeNamespaces_);
        if ((varDecl->richType.base == compiler::parse::BaseTypeKind::Auto)
            && !detail::deduceAutoVarType(self, varDecl)) {
            return false;
        }
        varDecl->type = varDecl->richType.toTypeKind();
        if ((varDecl->richType.base == compiler::parse::BaseTypeKind::Void) && !varDecl->richType.isPointer()) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
            return false;
        }
        VarDeclState vst {};
        if (!detail::validateVarStructType(self, varDecl, vst)) {
            return false;
        }
        if ((varDecl->initializer != nullptr) && !detail::analyzeVarSingleInitializer(self, varDecl, vst)) {
            return false;
        }
        if (!validateVarConstModifiers(self, varDecl, vst) || !evaluateLocalConstVar(self, varDecl)) {
            return false;
        }
        if (!vst.preInsertedLambdaVar && !self.scopes_.back().emplace(varDecl->name, varDecl->richType).second) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::DuplicateDeclaration, varDecl->location, varDecl->name);
            return false;
        }
        return true;
    }

    static bool validateVarConstModifiers(Sema& self, compiler::parse::VarDeclStmt* varDecl, const VarDeclState& vst)
    {
        if (varDecl->isConstexpr && varDecl->isConstinit) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
            return false;
        }
        if (varDecl->isConstinit && !varDecl->isStatic && !varDecl->isThreadLocal) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::ConstEvalRequired, varDecl->location, varDecl->name);
            return false;
        }
        if (!vst.ctadAnalyzedValues) {
            for (compiler::parse::Expr* elem : varDecl->initValues) {
                if (!self.analyzeExpr(elem)) {
                    return false;
                }
            }
        }
        return checkNarrowingBraceInit(self, varDecl) && coerceVarInitListElements(self, varDecl)
            && resolveDirectVarCtor(self, varDecl);
    }

    static bool analyzeAutoReturnStmt(
        Sema& self, compiler::parse::ReturnStmt* ret, const compiler::parse::Type& expectedReturn)
    {
        if (ret->value == nullptr) {
            if ((self.activeDeducedReturn_ != nullptr)
                && (self.activeDeducedReturn_->base == compiler::parse::BaseTypeKind::Auto)) {
                *self.activeDeducedReturn_ = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
            }
            return true;
        }
        if (!self.analyzeExpr(ret->value)) {
            return false;
        }
        if ((self.activeDeducedReturn_ != nullptr)
            && (self.activeDeducedReturn_->base == compiler::parse::BaseTypeKind::Auto)) {
            compiler::parse::Type deduced = ret->value->richType;
            // [dcl.spec.auto] Deduce decltype(auto) from the expression without decay.
            // @satisfies REQ-CPP23-9-01-L13
            const compiler::parse::TypeSystem* ts = self.tu_ == nullptr ? nullptr : self.tu_->typeSystem;
            if ((ts != nullptr) && expectedReturn.canonicalType.isValid()
                && ts->nodeOf(expectedReturn.canonicalType.id).isAutoDecltype) {
                if (ret->value->isLValue && !deduced.isReference
                    && (dynamic_cast<compiler::parse::DeclRefExpr*>(ret->value) == nullptr)
                    && (dynamic_cast<compiler::parse::MemberExpr*>(ret->value) == nullptr)
                    && (dynamic_cast<compiler::parse::QualifiedRefExpr*>(ret->value) == nullptr)) {
                    deduced.isReference = true;
                    deduced.isRvalueRef = false;
                }
            } else if (expectedReturn.isReference) {
                deduced.isReference = true;
                deduced.isRvalueRef = expectedReturn.isRvalueRef && !ret->value->isLValue;
                deduced.isConst     = expectedReturn.isConst || ret->value->richType.isConst;
            } else {
                deduced.isReference = false;
                deduced.isRvalueRef = false;
                deduced.isConst     = false;
            }
            *self.activeDeducedReturn_ = deduced;
        }
        return true;
    }

    static bool analyzeValueReturnStmt(
        Sema& self, compiler::parse::ReturnStmt* ret, const compiler::parse::Type& expectedReturn)
    {
        auto* initList = dynamic_cast<compiler::parse::InitListExpr*>(ret->value);
        if ((initList != nullptr) && initList->typeName.empty()) {
            initList->richType     = expectedReturn;
            initList->inferredType = expectedReturn.toTypeKind();
        }
        if ((ret->value == nullptr) || !self.analyzeExpr(ret->value)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, ret->location, "return value");
            return false;
        }
        self.resolveOverloadedFunctionAddress(ret->value, expectedReturn);
        if (!expectedReturn.isReference && (dynamic_cast<compiler::parse::InitListExpr*>(ret->value) != nullptr)
            && !self.coerceAggregateElem(ret->value, expectedReturn)) {
            return false;
        }
        if ((ret->value->richType.base == compiler::parse::BaseTypeKind::Void)
            && (ret->value->richType.pointerDepth == 0)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, ret->location, "void return value");
            return false;
        }
        return convertReturnValueStruct(self, ret, expectedReturn);
    }

    static bool needsReturnStructConv(const compiler::parse::Expr* val, const compiler::parse::Type& expectedReturn)
    {
        if (expectedReturn.isPointer() || expectedReturn.isReference
            || (expectedReturn.base != compiler::parse::BaseTypeKind::Struct)) {
            return false;
        }
        return (val->richType.base != compiler::parse::BaseTypeKind::Struct)
            || (val->richType.structName != expectedReturn.structName);
    }

    static bool convertReturnValueStruct(
        Sema& self, compiler::parse::ReturnStmt* ret, const compiler::parse::Type& expectedReturn)
    {
        if (!needsReturnStructConv(ret->value, expectedReturn)) {
            if (!expectedReturn.isReference && (ret->value->richType.base == compiler::parse::BaseTypeKind::Struct)
                && !ret->value->richType.isPointer()
                && (expectedReturn.base != compiler::parse::BaseTypeKind::Struct)) {
                return self.materializeOperandConversion(ret->value, expectedReturn, false, false);
            }
            return true;
        }
        const std::string ctorKey = expectedReturn.structName + "::__ctor";
        if (!self.overloads_.contains(ctorKey)) {
            return self.materializeOperandConversion(ret->value, expectedReturn, false, false);
        }
        compiler::parse::Type retArgT = ret->value->richType;
        const bool isLocalId          = (dynamic_cast<const compiler::parse::DeclRefExpr*>(ret->value) != nullptr)
            && !ret->value->richType.isReference && !ret->value->richType.isConst;
        retArgT.isRvalueRef = !ret->value->isLValue || isLocalId;
        bool ambiguous      = false;
        const Sema::FunctionSignature* ctorSig
            = self.resolveOverload(ctorKey, { retArgT }, false, ret->location, ambiguous);
        if (ambiguous) {
            return false;
        }
        if (ctorSig == nullptr) {
            return self.materializeOperandConversion(ret->value, expectedReturn, false, false);
        }
        if ((ctorSig->decl != nullptr) && self.isExplicitConstructorOrOp(ctorSig->decl)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, ret->location, "explicit constructor");
            return false;
        }
        auto convOwned      = std::make_unique<compiler::parse::CallExpr>();
        convOwned->location = ret->value->location;
        convOwned->callee   = expectedReturn.structName;
        convOwned->args.push_back(ret->value);
        if (!self.appendCtorDefaultArgs(convOwned->args, ctorSig->decl, 1u, ret->location)) {
            return false;
        }
        convOwned->resolvedDecl   = ctorSig->decl;
        convOwned->resolvedCallee = ctorKey;
        convOwned->richType       = expectedReturn;
        convOwned->inferredType   = compiler::parse::TypeKind::Int64;
        ret->value                = convOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(convOwned));
        return true;
    }

    static bool analyzeReturnStmt(Sema& self, compiler::parse::ReturnStmt* ret,
        const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
    {
        if ((self.activeFuncDecl_ != nullptr) && self.activeFuncDecl_->isCoroutine) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::InvalidCoroutine, ret->location, "return in coroutine");
            return false;
        }
        const bool autoReturn
            = (expectedReturn.base == compiler::parse::BaseTypeKind::Auto) && (expectedReturn.pointerDepth == 0);
        const bool voidReturn
            = (expectedReturn.base == compiler::parse::BaseTypeKind::Void) && (expectedReturn.pointerDepth == 0);
        bool ok = false;
        if (autoReturn) {
            ok = analyzeAutoReturnStmt(self, ret, expectedReturn);
        } else if (voidReturn) {
            ok = detail::analyzeVoidReturnStmt(self, ret);
        } else {
            ok = analyzeValueReturnStmt(self, ret, expectedReturn);
        }
        outAlwaysReturns = ok;
        return ok;
    }
};

namespace detail {

bool analyzeReturnStmt(
    Sema& self, compiler::parse::ReturnStmt* ret, const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
{
    return SemaAccess<SemaCoreStmt2LocalTag>::analyzeReturnStmt(self, ret, expectedReturn, outAlwaysReturns);
}

bool analyzeVarDeclStmt(Sema& self, compiler::parse::VarDeclStmt* varDecl)
{
    return SemaAccess<SemaCoreStmt2LocalTag>::analyzeVarDeclStmt(self, varDecl);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
