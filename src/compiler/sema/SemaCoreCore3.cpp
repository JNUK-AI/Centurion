/**
 * @file SemaCoreCore3.cpp
 * @brief Core Sema lookup, lambda closure, goto validation, and overload address helpers (part 3 of 3).
 */
#include "SemaCoreCallInternal.hpp"
#include "SemaCoreExprInternal.hpp"
#include "SemaCoreInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreCore3LocalTag { };

template <> struct SemaAccess<SemaCoreCore3LocalTag> {
    struct ScopedFuncRestore {
        std::string& aStruct;
        std::string savedStruct;
        std::string& aFunc;
        std::string savedFunc;
        compiler::parse::FunctionDecl*& aFuncDecl;
        compiler::parse::FunctionDecl* savedFuncDecl;
        bool& inCE;
        bool savedCE;
        compiler::parse::Type*& dedRet;
        compiler::parse::Type* savedDedRet;
        explicit ScopedFuncRestore(Sema& self)
            : aStruct(self.activeStruct_)
            , savedStruct(self.activeStruct_)
            , aFunc(self.activeFunction_)
            , savedFunc(self.activeFunction_)
            , aFuncDecl(self.activeFuncDecl_)
            , savedFuncDecl(self.activeFuncDecl_)
            , inCE(self.inConstEvalContext_)
            , savedCE(self.inConstEvalContext_)
            , dedRet(self.activeDeducedReturn_)
            , savedDedRet(self.activeDeducedReturn_)
        {
        }
        ScopedFuncRestore(const ScopedFuncRestore&)            = delete;
        ScopedFuncRestore& operator=(const ScopedFuncRestore&) = delete;
        ScopedFuncRestore(ScopedFuncRestore&&)                 = delete;
        ScopedFuncRestore& operator=(ScopedFuncRestore&&)      = delete;
        ~ScopedFuncRestore()
        {
            aStruct   = savedStruct;
            aFunc     = savedFunc;
            aFuncDecl = savedFuncDecl;
            inCE      = savedCE;
            dedRet    = savedDedRet;
        }
    };

    static void resolveOverloadAddrQRef(Sema& self, const compiler::parse::TypeSystem& ts,
        const compiler::parse::TypeNode& fnNode, compiler::parse::QualifiedRefExpr* qref)
    {
        if (qref->resolvedFuncDecl != nullptr) {
            return;
        }
        const std::string& key = qref->resolvedQualifiedName.empty() ? qref->name : qref->resolvedQualifiedName;
        const decltype((self.overloads_).end()) ovIt = self.overloads_.find(key);
        if (ovIt != self.overloads_.end()) {
            compiler::parse::FunctionDecl* d = matchOverloadAddrCandidates(ts, fnNode, ovIt->second);
            if (d != nullptr) {
                qref->resolvedFuncDecl = d;
            }
        }
    }

    static void resolveOverloadAddrImpl(
        Sema& self, compiler::parse::Expr* expr, const compiler::parse::Type& targetType)
    {
        compiler::parse::Expr* target = std::exchange(expr, nullptr);
        if ((target == nullptr) || (self.tu_ == nullptr) || (self.tu_->typeSystem == nullptr)) {
            return;
        }
        const compiler::parse::TypeSystem& ts = *self.tu_->typeSystem;
        const compiler::parse::QualType fnQt  = detail::extractTargetFunctionQualType(ts, targetType);
        if (!fnQt.isValid()) {
            return;
        }
        const compiler::parse::TypeNode& fnNode = ts.nodeOf(fnQt.id);
        compiler::parse::Expr* inner            = target;
        auto* un                                = dynamic_cast<compiler::parse::UnaryExpr*>(target);
        if ((un != nullptr) && (un->op == compiler::parse::UnaryOp::AddressOf)) {
            inner = un->operand;
        }
        auto* ref = dynamic_cast<compiler::parse::DeclRefExpr*>(inner);
        if (ref != nullptr) {
            resolveOverloadAddrRef(self, ts, fnNode, ref);
            return;
        }
        auto* qref = dynamic_cast<compiler::parse::QualifiedRefExpr*>(inner);
        if (qref != nullptr) {
            resolveOverloadAddrQRef(self, ts, fnNode, qref);
        }
    }

    static void resolveOverloadAddrRef(Sema& self, const compiler::parse::TypeSystem& ts,
        const compiler::parse::TypeNode& fnNode, compiler::parse::DeclRefExpr* ref)
    {
        if (ref->resolvedFuncDecl != nullptr) {
            return;
        }
        const decltype((self.overloads_).end()) direct = self.overloads_.find(ref->name);
        if (direct != self.overloads_.end()) {
            compiler::parse::FunctionDecl* d = matchOverloadAddrCandidates(ts, fnNode, direct->second);
            if (d != nullptr) {
                ref->resolvedFuncDecl = d;
                return;
            }
        }
        for (size_t n = self.activeNamespaces_.size(); n > 0; --n) {
            std::string prefix;
            if (self.activeNamespaces_[n - 1].find("::") != std::string::npos) {
                prefix = self.activeNamespaces_[n - 1];
            } else {
                for (size_t i = 0; i < n; ++i) {
                    if (i > 0) {
                        prefix.append("::");
                    }
                    prefix.append(self.activeNamespaces_[i]);
                }
            }
            const decltype((self.overloads_).end()) ovIt = self.overloads_.find(prefix + "::" + ref->name);
            if (ovIt != self.overloads_.end()) {
                compiler::parse::FunctionDecl* d = matchOverloadAddrCandidates(ts, fnNode, ovIt->second);
                if (d != nullptr) {
                    ref->resolvedFuncDecl = d;
                    return;
                }
            }
        }
    }

    static void seedMemberMethodScope(Sema& self, const compiler::parse::FunctionDecl* func)
    {
        const bool isExplicitObj = !func->params.empty() && func->params[0].isExplicitObject;
        if (!func->isMemberMethod || func->isStatic || func->ownerStruct.empty() || isExplicitObj) {
            return;
        }
        compiler::parse::Type thisPtr {};
        thisPtr.base                              = compiler::parse::BaseTypeKind::Struct;
        thisPtr.structName                        = func->ownerStruct;
        thisPtr.pointerDepth                      = 1;
        thisPtr.isPointeeConst                    = func->isConstMethod;
        self.scopes_.back()["this"]               = thisPtr;
        const decltype((self.structs_).end()) sit = self.structs_.find(func->ownerStruct);
        if (sit != self.structs_.end()) {
            // [ISO/IEC 14882:2024 §6.5.2] Own class members shadow inherited (including virtual base) members.
            const compiler::parse::StructDecl* ownerSd = sit->second;
            for (const compiler::parse::StructField& field : ownerSd->fields) {
                if (field.ownerStruct != func->ownerStruct) {
                    self.scopes_.back()[field.name] = field.type;
                }
            }
            for (const compiler::parse::StructField& field : ownerSd->fields) {
                if (field.ownerStruct == func->ownerStruct) {
                    self.scopes_.back()[field.name] = field.type;
                }
            }
        }
        // [ISO/IEC 14882:2024 §6.4.1] Parameters may shadow class members.
        self.scopes_.emplace_back();
    }

    static bool registerFunctionParams(Sema& self, compiler::parse::FunctionDecl* func)
    {
        compiler::parse::FunctionDecl* target = std::exchange(func, nullptr);
        for (compiler::parse::ParamDecl& param : target->params) {
            // [ISO/IEC 14882:2024 §9.3.4.6] Adjust non-reference array parameter T[N] to pointer T*.
            if (!param.richType.isReference && param.richType.isArray()) {
                param.richType.arrayLength = 0;
                param.richType.arrayLengthParam.clear();
                param.richType.arrayLengthExpr = nullptr;
                ++param.richType.pointerDepth;
                param.richType.canonicalType = compiler::parse::QualType {};
                param.type                   = param.richType.toTypeKind();
            }
            if (!param.richType.isPointer() && !param.richType.isReference
                && (param.richType.base == compiler::parse::BaseTypeKind::Struct)) {
                const decltype((self.structs_).end()) sit = self.structs_.find(param.richType.structName);
                if ((sit != self.structs_.end()) && sit->second->isAbstract) {
                    self.diagnostics_.emitError(compiler::diag::DiagnosticId::AbstractClassInstantiation,
                        param.location, param.richType.structName);
                    return false;
                }
            }
            if (!self.scopes_.back().emplace(param.name, param.richType).second) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::DuplicateDeclaration, param.location, param.name);
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Check the arity before lowering an aliased base initialiser.
     * @satisfies REQ-CPP23-12-01-L06
     */
    static bool acceptsBaseArgs(const compiler::parse::StructDecl& base, size_t count)
    {
        bool declared = false;
        for (const compiler::parse::FunctionDecl* method : base.methods) {
            if ((method == nullptr) || !method->isConstructor) {
                continue;
            }
            declared = true;
            if (method->isVariadic || (method->params.size() >= count)
                || (!method->params.empty() && method->params.back().isPackExpansion)) {
                return true;
            }
        }
        return !declared;
    }

    static bool resolveBaseAliasMemberInit(
        Sema& self, const compiler::parse::FunctionDecl* func, compiler::parse::MemberInit& mi)
    {
        if (!func->isConstructor || func->ownerStruct.empty()) {
            return true;
        }
        const decltype((self.structs_).end()) osit = self.structs_.find(func->ownerStruct);
        if ((osit != self.structs_.end()) && (osit->second != nullptr)) {
            const compiler::parse::StructDecl* osd = osit->second;
            const size_t fStart                    = std::min(osd->ownFieldStartIndex, osd->fields.size());
            const size_t fEnd                      = std::min(osd->ownFieldEndIndex, osd->fields.size());
            for (size_t fi = fStart; fi < fEnd; ++fi) {
                if (osd->fields[fi].name == mi.memberName) {
                    return true;
                }
            }
            for (const compiler::parse::BaseClassSpec& base : osd->bases) {
                if ((base.baseType.structName == mi.memberName) && (base.baseName != mi.memberName)
                    && self.aliases_.contains(mi.memberName)) {
                    mi.memberName                             = base.baseName;
                    const decltype(self.structs_.end()) found = self.structs_.find(base.baseName);
                    return (found == self.structs_.end()) || (found->second == nullptr)
                        || acceptsBaseArgs(*found->second, mi.args.size());
                }
            }
        }
        const decltype((self.aliases_).end()) ait = self.aliases_.find(func->ownerStruct + "::" + mi.memberName);
        if ((ait != self.aliases_.end()) && (ait->second.base == compiler::parse::BaseTypeKind::Struct)
            && !ait->second.isPointer() && !ait->second.isReference && self.structs_.contains(ait->second.structName)) {
            mi.memberName = ait->second.structName;
        }
        return true;
    }

    static bool checkDelegatingCtorInit(Sema& self, compiler::parse::FunctionDecl* func)
    {
        if (!func->isConstructor || func->ownerStruct.empty()) {
            return true;
        }
        const size_t sep = func->ownerStruct.rfind("::");
        const std::string ownerLeaf
            = (sep == std::string::npos) ? func->ownerStruct : func->ownerStruct.substr(sep + 2);
        for (const compiler::parse::MemberInit& mi : func->memberInits) {
            if ((mi.memberName != func->ownerStruct) && (mi.memberName != ownerLeaf)) {
                continue;
            }
            if (func->memberInits.size() > 1) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::TypeMismatch, func->location, "delegating constructor");
                return false;
            }
            return resolveDelegatingCtorTarget(self, func, mi);
        }
        return true;
    }

    static bool resolveDelegatingCtorTarget(
        Sema& self, compiler::parse::FunctionDecl* func, const compiler::parse::MemberInit& mi)
    {
        std::vector<compiler::parse::Type> dArgs;
        dArgs.reserve(mi.args.size());
        for (const compiler::parse::Expr* arg : mi.args) {
            compiler::parse::Type at = arg->richType;
            if (!arg->isLValue) {
                at.isRvalueRef = true;
            }
            dArgs.push_back(std::move(at));
        }
        bool ambig = false;
        const Sema::FunctionSignature* sig
            = self.resolveOverload(func->ownerStruct + "::__ctor", dArgs, false, func->location, ambig);
        if (ambig) {
            return false;
        }
        if ((sig == nullptr) || (sig->decl == nullptr) || (sig->decl == func)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::ArgumentCountMismatch, func->location, func->ownerStruct);
            return false;
        }
        func->isDelegatingCtor     = true;
        func->delegatingTargetDecl = sig->decl;
        return true;
    }

    static bool findMemberInitTargetType(const Sema& self, const compiler::parse::FunctionDecl* func,
        const compiler::parse::MemberInit& mi, compiler::parse::Type& outTarget)
    {
        const decltype((self.structs_).end()) ownerIt = self.structs_.find(func->ownerStruct);
        if ((ownerIt == self.structs_.end()) || (ownerIt->second == nullptr)) {
            return false;
        }
        for (const compiler::parse::StructField& f : ownerIt->second->fields) {
            if (f.name == mi.memberName) {
                if ((f.type.base == compiler::parse::BaseTypeKind::Struct) && !f.type.isPointer()
                    && !f.type.isReference) {
                    outTarget = f.type;
                    return true;
                }
                return false;
            }
        }
        for (const compiler::parse::BaseClassSpec& bs : ownerIt->second->bases) {
            if ((bs.baseName == mi.memberName) || bs.baseName.ends_with("::" + mi.memberName)) {
                outTarget.base       = compiler::parse::BaseTypeKind::Struct;
                outTarget.structName = bs.baseName;
                return true;
            }
        }
        if (self.structs_.contains(mi.memberName)) {
            outTarget.base       = compiler::parse::BaseTypeKind::Struct;
            outTarget.structName = mi.memberName;
            return true;
        }
        return false;
    }

    static bool finalizeMemberInitCtorArgs(Sema& self, const compiler::parse::FunctionDecl* func,
        compiler::parse::MemberInit& mi, const compiler::parse::FunctionDecl* ctorDecl)
    {
        const size_t origCount = mi.args.size();
        for (size_t ai = 0u; (ai < origCount) && (ai < ctorDecl->params.size()); ++ai) {
            const compiler::parse::Type& pT = ctorDecl->params[ai].richType;
            if (!self.materializeOperandConversion(mi.args[ai], pT, ctorDecl->isTemplateInstantiation)) {
                return false;
            }
            auto* subIl = dynamic_cast<compiler::parse::InitListExpr*>(mi.args[ai]);
            if ((subIl != nullptr) && subIl->typeName.empty() && (pT.base == compiler::parse::BaseTypeKind::Struct)
                && !pT.isPointer() && (pT.structName.rfind("std::initializer_list", 0) != 0)) {
                compiler::parse::Type st = pT;
                st.isReference           = false;
                st.isRvalueRef           = false;
                st.isConst               = false;
                st.isPointeeConst        = false;
                st.canonicalType         = compiler::parse::QualType {};
                if (!self.coerceAggregateElem(mi.args[ai], st)) {
                    return false;
                }
            }
        }
        if (!self.appendCtorDefaultArgs(mi.args, ctorDecl, origCount, func->location)) {
            return false;
        }
        if (mi.args.size() == 1u) {
            mi.value = mi.args[0];
        }
        return true;
    }

    static bool materializeMemberInitConversions(
        Sema& self, const compiler::parse::FunctionDecl* func, compiler::parse::MemberInit& mi)
    {
        mi.resolvedCtorDecl = nullptr;
        if (mi.args.empty()) {
            return true;
        }
        compiler::parse::Type targetT {};
        if (!findMemberInitTargetType(self, func, mi, targetT)) {
            return true;
        }
        const std::string ctorKey = targetT.structName + "::__ctor";
        if (self.overloads_.contains(ctorKey) || detail::hasTemplateCtorForKey(self, ctorKey)) {
            const size_t snap = self.diagnostics_.snapshot();
            std::vector<compiler::parse::FunctionDecl*> ctorDecls;
            compiler::parse::CallExpr tmpCall {};
            tmpCall.location = func->location;
            tmpCall.args     = mi.args;
            if (detail::collectCtorDecls(self, ctorKey, &tmpCall, ctorDecls) && !ctorDecls.empty()) {
                std::vector<compiler::parse::Type> argTypes;
                argTypes.reserve(mi.args.size());
                for (const compiler::parse::Expr* arg : mi.args) {
                    compiler::parse::Type at = arg->richType;
                    if (!arg->isLValue) {
                        at.isRvalueRef = true;
                    }
                    argTypes.push_back(std::move(at));
                }
                detail::CallResolveResult res;
                detail::CallCtx callCtx { self, &tmpCall, argTypes };
                const bool matched = detail::resolveCallAgainstDecls(callCtx, ctorDecls, true, res);
                if (res.ambiguous) {
                    return false;
                }
                if (matched && (res.winner.decl != nullptr)) {
                    if (res.winner.decl->isDeleted) {
                        self.diagnostics_.emitError(
                            compiler::diag::DiagnosticId::DeletedFunctionCall, func->location, ctorKey);
                        return false;
                    }
                    mi.resolvedCtorDecl = res.winner.decl;
                    return finalizeMemberInitCtorArgs(self, func, mi, res.winner.decl);
                }
            }
            self.diagnostics_.restore(snap);
        }
        if (mi.args.size() == 1u) {
            if (!self.materializeOperandConversion(mi.args[0], targetT, false, true)) {
                return false;
            }
            mi.value = mi.args[0];
        }
        return true;
    }

    static bool analyzeMemberInits(Sema& self, compiler::parse::FunctionDecl* func)
    {
        for (compiler::parse::MemberInit& mi : func->memberInits) {
            // [ISO/IEC 14882:2024 §11.9.3] Resolve base-class alias in constructor mem-initialiser.
            if (!resolveBaseAliasMemberInit(self, func, mi)) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::ArgumentCountMismatch, func->location, mi.memberName);
                return false;
            }
            for (compiler::parse::Expr* arg : mi.args) {
                if (!self.analyzeExpr(arg)) {
                    return false;
                }
            }
            if ((mi.value != nullptr) && mi.args.empty() && !self.analyzeExpr(mi.value)) {
                return false;
            }
            if (!materializeMemberInitConversions(self, func, mi)) {
                return false;
            }
        }
        return checkDelegatingCtorInit(self, func);
    }

    static bool isValidCoroutineDecl(const compiler::parse::FunctionDecl* func)
    {
        if (func->isVariadic || func->isConstexpr || func->isConsteval || func->isConstructor || func->isDestructor
            || (func->name == "main")) {
            return false;
        }
        return (func->returnRichType.base == compiler::parse::BaseTypeKind::Struct) && !func->returnRichType.isPointer()
            && !func->returnRichType.isReference && !func->returnRichType.structName.empty();
    }

    static bool validateCoroutineSignature(Sema& self, compiler::parse::FunctionDecl* func)
    {
        if (!containsCoroutineOps(func->body)) {
            return true;
        }
        func->isCoroutine = true;
        if (!isValidCoroutineDecl(func)) {
            // [ISO/IEC 14882:2024 §9.5.4] Reject disallowed coroutine function kinds.
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::InvalidCoroutine, func->location, func->name);
            return false;
        }
        std::string promiseName             = func->returnRichType.structName + "::promise_type";
        decltype((self.structs_).end()) pit = self.structs_.find(promiseName);
        if (pit == self.structs_.end()) {
            promiseName = resolvePromiseAlias(self, func->returnRichType.structName, promiseName);
            pit         = self.structs_.find(promiseName);
        }
        if (pit == self.structs_.end()) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::InvalidCoroutine, func->location, func->returnRichType.structName);
            return false;
        }
        func->promiseStructName = promiseName;
        return true;
    }

    static std::string resolvePromiseAlias(
        const Sema& self, const std::string& structName, const std::string& directName)
    {
        const decltype((self.aliases_).end()) ait = self.aliases_.find(directName);
        if ((ait != self.aliases_.end()) && (ait->second.base == compiler::parse::BaseTypeKind::Struct)) {
            return ait->second.structName;
        }
        const std::string traitsAlias              = "std::coroutine_traits<" + structName + ">::promise_type";
        const decltype((self.aliases_).end()) tait = self.aliases_.find(traitsAlias);
        if ((tait != self.aliases_.end()) && (tait->second.base == compiler::parse::BaseTypeKind::Struct)) {
            return tait->second.structName;
        }
        return directName;
    }

    static bool checkMissingReturn(Sema& self, const compiler::parse::FunctionDecl* func, bool alwaysReturns)
    {
        if (func->isCoroutine || (func->returnRichType.base == compiler::parse::BaseTypeKind::Void)
            || func->returnRichType.isPointer() || alwaysReturns || (func->name == "main")) {
            return true;
        }
        if (func->isTemplateInstantiation) {
            // [ISO/IEC 14882:2024 §8.7.4] Flowing off a non-void template function is runtime UB, not ill-formed.
            self.diagnostics_.emit(compiler::diag::DiagnosticId::MissingReturnStatement,
                compiler::diag::DiagnosticSeverity::Warning, func->location, func->name);
            return true;
        }
        self.diagnostics_.emitError(compiler::diag::DiagnosticId::MissingReturnStatement, func->location, func->name);
        return false;
    }

    static bool analyzeFunctionTryCatches(Sema& self, compiler::parse::FunctionDecl* func)
    {
        for (compiler::parse::CatchClause& cc : func->functionTryCatches) {
            if (self.target_.noExceptions) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::ExceptionsDisabled, func->location, "try");
                return false;
            }
            self.scopes_.emplace_back();
            if (!cc.isCatchAll) {
                cc.catchType = self.resolveType(cc.catchType, self.activeNamespaces_);
                if (!cc.varName.empty()) {
                    self.scopes_.back()[cc.varName] = cc.catchType;
                }
            }
            bool catchRet = false;
            const bool ok = self.analyzeStmt(cc.body, func->returnRichType, catchRet);
            self.scopes_.pop_back();
            if (!ok) {
                return false;
            }
        }
        return true;
    }

    static bool analyzeFunctionImpl(Sema& self, compiler::parse::FunctionDecl* func)
    {
        if (!self.analyzedFunctions_.insert(func).second) {
            return true;
        }
        func->isAnalyzed = true;
        if (func->isDefaulted && ((func->name == "operator==") || (func->name == "operator<=>"))
            && ((func->body == nullptr) || func->body->statements.empty())) {
            self.synthesizeDefaultedComparison(func, func->ownerStruct);
            // [class.compare.default] A deleted comparison has no body to analyse.
            if (func->isDeleted) {
                return true;
            }
        }
        const bool isLambdaOp = func->ownerStruct.starts_with("__lambda_");
        self.scopes_.clear();
        self.scopes_.emplace_back();
        if (!isLambdaOp) {
            self.localConstValues_.clear();
            self.localConstValues_.emplace_back();
            self.blockUsings_.clear();
            self.blockUsings_.emplace_back();
        }
        self.activeNamespaces_ = func->scopeNamespaces;
        ScopedFuncRestore funcRestore(self);
        self.activeStruct_   = func->ownerStruct;
        self.activeFunction_ = func->qualifiedName.empty() ? func->name : func->qualifiedName;
        self.activeFuncDecl_ = func;
        return analyzeFunctionBody(self, func);
    }

    static bool analyzeFunctionStmts(Sema& self, const compiler::parse::FunctionDecl* func, bool& outAlwaysReturns)
    {
        outAlwaysReturns = false;
        for (compiler::parse::Stmt* stmt : func->body->statements) {
            bool stmtReturns = false;
            if (!self.analyzeStmt(stmt, func->returnRichType, stmtReturns)) {
                return false;
            }
            outAlwaysReturns = outAlwaysReturns || stmtReturns;
        }
        return self.checkGotoInitBypass(func->body);
    }

    static void applyDeducedFuncReturn(compiler::parse::FunctionDecl* func, compiler::parse::Type& deducedRet)
    {
        if (deducedRet.base == compiler::parse::BaseTypeKind::Auto) {
            deducedRet = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
        }
        func->returnRichType = deducedRet;
        func->returnType     = deducedRet.toTypeKind();
    }

    static bool analyzeFunctionBody(Sema& self, compiler::parse::FunctionDecl* func)
    {
        compiler::parse::Type deducedRet {};
        deducedRet.base = compiler::parse::BaseTypeKind::Auto;
        if ((func->returnRichType.base == compiler::parse::BaseTypeKind::Auto)
            && (func->returnRichType.pointerDepth == 0)) {
            self.activeDeducedReturn_ = &deducedRet;
        }
        seedMemberMethodScope(self, func);
        if (!registerFunctionParams(self, func) || !analyzeMemberInits(self, func)) {
            return false;
        }
        if (func->isConsteval) {
            self.inConstEvalContext_ = true;
        }
        if (!validateCoroutineSignature(self, func)) {
            return false;
        }
        self.functionLabels_.clear();
        if (!collectLabelsInStmt(func->body, self.functionLabels_, self.diagnostics_)) {
            return false;
        }
        bool alwaysReturns = false;
        if (!analyzeFunctionStmts(self, func, alwaysReturns)) {
            return false;
        }
        if (self.activeDeducedReturn_ == &deducedRet) {
            applyDeducedFuncReturn(func, deducedRet);
        }
        return checkMissingReturn(self, func, alwaysReturns) && analyzeFunctionTryCatches(self, func);
    }

    static compiler::parse::FunctionDecl* matchOverloadAddrCandidates(const compiler::parse::TypeSystem& ts,
        const compiler::parse::TypeNode& fnNode, const std::vector<Sema::FunctionSignature>& cands)
    {
        for (const Sema::FunctionSignature& sig : cands) {
            if ((sig.decl == nullptr) || (sig.paramTypes.size() != fnNode.paramTypes.size())) {
                continue;
            }
            bool allMatch = true;
            for (size_t i = 0; i < fnNode.paramTypes.size(); ++i) {
                const compiler::parse::Type tgtP   = ts.toLegacyType(fnNode.paramTypes[i]);
                const compiler::parse::Type& candP = sig.paramTypes[i];
                if ((candP.base != tgtP.base) || (candP.pointerDepth != tgtP.pointerDepth)
                    || (candP.isReference != tgtP.isReference) || (candP.structName != tgtP.structName)) {
                    allMatch = false;
                    break;
                }
            }
            if (allMatch) {
                return sig.decl;
            }
        }
        return nullptr;
    }
};

namespace detail {

bool analyzeFunctionImpl(Sema& self, compiler::parse::FunctionDecl* func)
{
    return SemaAccess<SemaCoreCore3LocalTag>::analyzeFunctionImpl(self, func);
}

void resolveOverloadAddrImpl(Sema& self, compiler::parse::Expr* expr, const compiler::parse::Type& targetType)
{
    SemaAccess<SemaCoreCore3LocalTag>::resolveOverloadAddrImpl(self, expr, targetType);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
