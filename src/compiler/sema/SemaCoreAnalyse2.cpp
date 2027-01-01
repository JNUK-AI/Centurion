/**
 * @file SemaCoreAnalyse2.cpp
 * @brief Translation-unit declaration and template registration helpers for translation-unit analysis (part 2 of 5).
 */
#include "SemaCoreAnalyseInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreAnalyse2LocalTag { };

template <> struct SemaAccess<SemaCoreAnalyse2LocalTag> {
    using AnalyzeState = detail::AnalyzeState;
    using OdrState     = detail::OdrState;

    /**
     * @brief Recognise constant integer expressions before placeholder deduction for [dcl.align].
     * @param expr Initialiser of a constant variable.
     * @return True for arithmetic with integer literal operands.
     * @satisfies REQ-CPP23-7.2-01-L04
     */
    static bool hasIntegerOperands(const compiler::parse::Expr* expr)
    {
        const auto* binary = dynamic_cast<const compiler::parse::BinaryExpr*>(expr);
        return (binary != nullptr) && (dynamic_cast<const compiler::parse::IntLiteralExpr*>(binary->lhs) != nullptr)
            && (dynamic_cast<const compiler::parse::IntLiteralExpr*>(binary->rhs) != nullptr);
    }

    static void speculativeEvalConstexprGlobal(Sema& self, const compiler::parse::GlobalVarDecl* gv)
    {
        if ((gv == nullptr) || !gv->isConstexpr || (gv->initializer == nullptr)
            || self.constants_.contains(gv->qualifiedName)) {
            return;
        }
        const std::vector<std::string> savedNs  = self.activeNamespaces_;
        self.activeNamespaces_                  = detail::extractEnclosingNs(gv->qualifiedName);
        const compiler::parse::Type resolvedGvT = self.resolveType(gv->type, self.activeNamespaces_);
        const bool integerAuto
            = (resolvedGvT.base == compiler::parse::BaseTypeKind::Auto) && hasIntegerOperands(gv->initializer);
        if (integerAuto || resolvedGvT.isIntegral() || (resolvedGvT.base == compiler::parse::BaseTypeKind::Enum)) {
            const size_t savedDiags                                          = self.diagnostics_.snapshot();
            const std::unordered_set<compiler::parse::FunctionDecl*> savedAn = self.analyzedFunctions_;
            int64_t val                                                      = 0;
            if (self.evalConstExpr(gv->initializer, val)) {
                self.constants_[gv->qualifiedName] = val;
            } else {
                // [ISO/IEC 14882:2024 §7.7] Roll back early analysis marks when speculative pre-registration fails.
                for (compiler::parse::FunctionDecl* fn : self.analyzedFunctions_) {
                    if ((fn != nullptr) && !savedAn.contains(fn)) {
                        fn->isAnalyzed = false;
                    }
                }
                self.analyzedFunctions_ = savedAn;
            }
            self.diagnostics_.restore(savedDiags);
        }
        self.activeNamespaces_ = savedNs;
    }

    static bool checkUsingDeclNotClassMember(Sema& self, const compiler::parse::UsingDecl* ud)
    {
        if ((ud == nullptr) || ud->isDirective || ud->isNamespaceAlias || ud->isEnum || ud->scopes.empty()) {
            return true;
        }
        std::string scopePath;
        for (size_t i = 0; i < ud->scopes.size(); ++i) {
            if (i > 0) {
                scopePath.append("::");
            }
            scopePath.append(ud->scopes[i]);
        }
        bool namesClass = self.structs_.contains(scopePath);
        for (size_t n = ud->enclosingNamespaces.size(); (n > 0) && !namesClass; --n) {
            std::string prefix;
            for (size_t i = 0; i < n; ++i) {
                prefix.append(ud->enclosingNamespaces[i]);
                prefix.append("::");
            }
            namesClass = self.structs_.contains(prefix + scopePath);
        }
        if (namesClass) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, ud->location,
                "using declaration cannot refer to class member");
            return false;
        }
        return true;
    }

    static bool layoutAndCheckUsings(Sema& self)
    {
        for (size_t i = 0; i < self.tu_->structs.size(); ++i) {
            if (!self.tu_->structs[i]->isForwardDecl
                && !detail::isDependentTemplateNestedStruct(self, self.tu_->structs[i])
                && !self.layoutStruct(self.tu_->structs[i])) {
                return false;
            }
        }
        self.buildScopeGraph();
        // [ISO/IEC 14882:2024 §9.9/8] Reject namespace-scope using-declarations that name a class member.
        for (const compiler::parse::UsingDecl* ud : self.tu_->usingDecls) {
            if (!checkUsingDeclNotClassMember(self, ud)) {
                return false;
            }
        }
        return true;
    }

    static void resolveFuncParamTypes(
        Sema& self, compiler::parse::FunctionDecl* fn, std::vector<compiler::parse::Type>& outParamTypes)
    {
        outParamTypes.reserve(fn->params.size());
        for (compiler::parse::ParamDecl& param : fn->params) {
            param.richType = self.resolveType(param.richType, fn->scopeNamespaces);
            // [ISO/IEC 14882:2024 §9.3.4.6] Adjust non-reference array parameter T[N] to pointer T*.
            if (!param.richType.isReference && param.richType.isArray()) {
                param.richType.arrayLength = 0;
                param.richType.arrayLengthParam.clear();
                param.richType.arrayLengthExpr = nullptr;
                ++param.richType.pointerDepth;
                param.richType.canonicalType = compiler::parse::QualType {};
            }
            param.type = param.richType.toTypeKind();
            outParamTypes.push_back(param.richType);
        }
    }

    static Sema::FunctionSignature makeFuncSig(
        compiler::parse::FunctionDecl* fn, const std::vector<compiler::parse::Type>& paramTypes, bool isFriend)
    {
        Sema::FunctionSignature sig {};
        sig.returnType     = fn->returnRichType;
        sig.paramTypes     = paramTypes;
        sig.linkage        = fn->linkage;
        sig.hasBody        = !fn->isDeclarationOnly;
        sig.isConstexpr    = fn->isConstexpr || fn->isConsteval;
        sig.isMemberMethod = isFriend ? false : fn->isMemberMethod;
        sig.ownerStruct    = fn->ownerStruct;
        sig.decl           = fn;
        sig.isConstMethod  = isFriend ? false : fn->isConstMethod;
        return sig;
    }

    static bool isMatchingOverloadSig(const Sema::FunctionSignature& existing, const compiler::parse::FunctionDecl* fn,
        const std::vector<compiler::parse::Type>& paramTypes)
    {
        return (existing.paramTypes == paramTypes) && (existing.isConstMethod == fn->isConstMethod)
            && ((existing.decl == nullptr)
                || ((existing.decl->isVolatileMethod == fn->isVolatileMethod)
                    && (existing.decl->refQualifier == fn->refQualifier)));
    }

    static void mergeOverloadDefaultArgs(compiler::parse::FunctionDecl* existingDecl, compiler::parse::FunctionDecl* fn)
    {
        for (size_t pi = 0; (pi < fn->params.size()) && (pi < existingDecl->params.size()); ++pi) {
            if ((fn->params[pi].defaultValue == nullptr) && (existingDecl->params[pi].defaultValue != nullptr)) {
                fn->params[pi].defaultValue = existingDecl->params[pi].defaultValue;
            } else if ((existingDecl->params[pi].defaultValue == nullptr) && (fn->params[pi].defaultValue != nullptr)) {
                existingDecl->params[pi].defaultValue = fn->params[pi].defaultValue;
            } else {
                // No action required for remaining cases.
            }
        }
    }

    static bool mergeExistingOverload(Sema& self, Sema::FunctionSignature& existing, compiler::parse::FunctionDecl* fn)
    {
        if (existing.decl == fn) {
            return true;
        }
        if (!fn->isDeclarationOnly && existing.hasBody) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::DuplicateDeclaration, fn->location, fn->name);
            return false;
        }
        if (existing.returnType != fn->returnRichType) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, fn->location, fn->name);
            return false;
        }
        if (existing.decl != nullptr) {
            mergeOverloadDefaultArgs(existing.decl, fn);
        }
        if (!fn->isDeclarationOnly) {
            existing.hasBody = true;
            existing.decl    = fn;
        }
        return true;
    }

    static void storeNewFuncSignature(Sema& self, compiler::parse::FunctionDecl* fn,
        const std::vector<compiler::parse::Type>& paramTypes, const std::string& funcKey, const std::string& regKey)
    {
        Sema::FunctionSignature sig = makeFuncSig(fn, paramTypes, false);
        self.overloads_[fn->qualifiedName].push_back(sig);
        if (fn->isConstructor && !fn->ownerStruct.empty()) {
            const std::string ctorAlias = fn->ownerStruct + "::__ctor";
            if (fn->qualifiedName != ctorAlias) {
                self.overloads_[ctorAlias].push_back(sig);
            }
        }
        if (!self.functions_.contains(regKey)) {
            self.functions_.emplace(regKey, sig);
        } else if (!fn->isDeclarationOnly && !self.functions_[regKey].hasBody) {
            self.functions_[regKey] = sig;
        }
        // No action required for remaining cases.
        if (!fn->isConstructor && !self.functions_.contains(funcKey)) {
            self.functions_.emplace(funcKey, std::move(sig));
        }
    }

    /** @brief Identify implicitly static allocation functions.
     * @satisfies REQ-CPP23-11-02-L03
     */
    static bool isAllocationFunction(const std::string& name)
    {
        return (name == "operator new") || (name == "operator new[]") || (name == "operator delete")
            || (name == "operator delete[]");
    }

    /** @brief Validate the explicit object declaration before signature registration.
     * @satisfies REQ-CPP23-11-02-L03
     */
    static bool validObjectDeclaration(Sema& self, const compiler::parse::FunctionDecl& fn)
    {
        // ISO/IEC 14882:2024 [dcl.fct], [class.static.mfct], [class.virtual].
        if (fn.params.empty() || !fn.params.front().isExplicitObject) {
            return true;
        }
        if (fn.isStatic || isAllocationFunction(fn.name) || fn.isVirtual || fn.isFriend || !fn.isMemberMethod
            || fn.isConstMethod || fn.isVolatileMethod || (fn.refQualifier != compiler::parse::RefQualifier::None)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, fn.params.front().location, "explicit object parameter");
            return false;
        }
        return true;
    }

    static bool registerFunc(Sema& self, compiler::parse::FunctionDecl* fn)
    {
        if (!validObjectDeclaration(self, *fn)) {
            return false;
        }
        fn->returnRichType = self.resolveType(fn->returnRichType, fn->scopeNamespaces);
        fn->returnType     = fn->returnRichType.toTypeKind();
        if (fn->isMemberMethod && fn->ownerStruct.ends_with("::promise_type") && isAllocationFunction(fn->name)) {
            fn->isStatic = true;
        }
        if (fn->qualifiedName.empty()) {
            fn->qualifiedName = fn->name;
        }
        std::vector<compiler::parse::Type> paramTypes;
        resolveFuncParamTypes(self, fn, paramTypes);
        const std::string funcKey
            = fn->isConstructor ? (fn->qualifiedName + "#" + std::to_string(paramTypes.size())) : fn->qualifiedName;
        const std::string regKey = buildRegKey(fn, funcKey);
        if (fn->isFriend) {
            return registerFriendFunc(self, fn, paramTypes, regKey);
        }
        return registerNonFriendFunc(self, fn, paramTypes, funcKey, regKey);
    }

    static std::string buildRegKey(const compiler::parse::FunctionDecl* fn, const std::string& funcKey)
    {
        std::string regKey = funcKey;
        if (!fn->isConstructor && fn->isConstMethod) {
            regKey += "#const";
        }
        if (!fn->isConstructor && fn->isVolatileMethod) {
            regKey += "#volatile";
        }
        return regKey;
    }

    static bool registerFriendFunc(Sema& self, compiler::parse::FunctionDecl* fn,
        const std::vector<compiler::parse::Type>& paramTypes, const std::string& regKey)
    {
        Sema::FunctionSignature sig = makeFuncSig(fn, paramTypes, true);
        if (!self.functions_.contains(regKey)) {
            self.functions_.emplace(regKey, std::move(sig));
        } else if (!fn->isDeclarationOnly && !self.functions_[regKey].hasBody) {
            self.functions_[regKey] = std::move(sig);
        }
        // No action required for remaining cases.
        return true;
    }

    /** @brief Check whether two declarations have corresponding object parameters.
     * @satisfies REQ-CPP23-11-02-L03
     */
    static bool matchingObjectType(const compiler::parse::Type& object, const compiler::parse::FunctionDecl& other)
    {
        // [basic.scope.scope] A static member has no object parameter.
        if (other.isStatic) {
            return true;
        }
        if ((object.structName != other.ownerStruct)
            || ((object.isConst || object.isPointeeConst) != other.isConstMethod)
            || ((object.isVolatile || object.isPointeeVolatile) != other.isVolatileMethod)) {
            return false;
        }
        return (other.refQualifier == compiler::parse::RefQualifier::None)
            || (object.isReference
                && (object.isRvalueRef == (other.refQualifier == compiler::parse::RefQualifier::RValue)));
    }

    /** @brief Select unconstrained class members before overload registration.
     * @satisfies REQ-CPP23-11-02-L03
     */
    static bool isOrdinaryMember(const compiler::parse::FunctionDecl& fn)
    {
        return !fn.ownerStruct.empty() && !fn.isTemplateInstantiation && (fn.requiresClause == nullptr);
    }

    /** @brief Detect conflicting declarations with one explicit object parameter.
     * @satisfies REQ-CPP23-11-02-L03
     */
    static bool objectDeclarationsConflict(
        const compiler::parse::FunctionDecl& a, const compiler::parse::FunctionDecl& b)
    {
        if ((a.ownerStruct != b.ownerStruct) || !isOrdinaryMember(a) || !isOrdinaryMember(b)) {
            return false;
        }
        const bool first  = !a.params.empty() && a.params.front().isExplicitObject;
        const bool second = !b.params.empty() && b.params.front().isExplicitObject;
        if (first == second) {
            return false;
        }
        const compiler::parse::FunctionDecl& receiver = first ? a : b;
        const compiler::parse::FunctionDecl& other    = first ? b : a;
        if (!matchingObjectType(receiver.params.front().richType, other)) {
            return false;
        }
        return std::equal(receiver.params.begin() + 1, receiver.params.end(), other.params.begin(), other.params.end(),
            [](const compiler::parse::ParamDecl& lhs, const compiler::parse::ParamDecl& rhs) {
                return lhs.richType == rhs.richType;
            });
    }

    static bool registerNonFriendFunc(Sema& self, compiler::parse::FunctionDecl* fn,
        const std::vector<compiler::parse::Type>& paramTypes, const std::string& funcKey, const std::string& regKey)
    {
        std::vector<Sema::FunctionSignature>& ovList = self.overloads_[fn->qualifiedName];
        for (Sema::FunctionSignature& existing : ovList) {
            if ((existing.decl != nullptr) && objectDeclarationsConflict(*existing.decl, *fn)) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::DuplicateDeclaration, fn->location, fn->name);
                return false;
            }
            if (isMatchingOverloadSig(existing, fn, paramTypes)) {
                if (!mergeExistingOverload(self, existing, fn)) {
                    return false;
                }
                const decltype((self.functions_).end()) fit = self.functions_.find(regKey);
                if ((fit != self.functions_.end()) && (fit->second.paramTypes == paramTypes)
                    && !fn->isDeclarationOnly) {
                    fit->second.hasBody = true;
                    fit->second.decl    = fn;
                }
                return true;
            }
        }
        storeNewFuncSignature(self, fn, paramTypes, funcKey, regKey);
        return true;
    }

    static void predeclareOneGlobalAlloc(Sema& self, const char* name, const compiler::parse::Type& retT,
        const std::vector<compiler::parse::Type>& pTypes, bool isNoexcept)
    {
        auto fn               = std::make_unique<compiler::parse::FunctionDecl>();
        fn->name              = name;
        fn->qualifiedName     = name;
        fn->returnRichType    = retT;
        fn->returnType        = retT.toTypeKind();
        fn->isDeclarationOnly = true;
        fn->isNoexcept        = isNoexcept;
        for (const compiler::parse::Type& pt : pTypes) {
            compiler::parse::ParamDecl pd;
            pd.richType = pt;
            pd.type     = pt.toTypeKind();
            fn->params.push_back(std::move(pd));
        }
        compiler::parse::FunctionDecl* raw = fn.get();
        self.tu_->synthesizedNodes.push_back(std::move(fn));
        registerFunc(self, raw);
    }

    static void predeclareGlobalAllocs(Sema& self)
    {
        compiler::parse::Type voidT {};
        voidT.base = compiler::parse::BaseTypeKind::Void;
        compiler::parse::Type voidPtrT {};
        voidPtrT.base         = compiler::parse::BaseTypeKind::Void;
        voidPtrT.pointerDepth = 1;
        compiler::parse::Type sizeT {};
        sizeT.base = compiler::parse::BaseTypeKind::UInt64;
        predeclareOneGlobalAlloc(self, "operator new", voidPtrT, { sizeT }, false);
        predeclareOneGlobalAlloc(self, "operator new[]", voidPtrT, { sizeT }, false);
        predeclareOneGlobalAlloc(self, "operator delete", voidT, { voidPtrT }, true);
        predeclareOneGlobalAlloc(self, "operator delete[]", voidT, { voidPtrT }, true);
        predeclareOneGlobalAlloc(self, "operator delete", voidT, { voidPtrT, sizeT }, true);
        predeclareOneGlobalAlloc(self, "operator delete[]", voidT, { voidPtrT, sizeT }, true);
    }

    static compiler::parse::FunctionDecl* maybeSynthDefaultedEq(
        Sema& self, const compiler::parse::StructDecl* sd, const compiler::parse::FunctionDecl* method)
    {
        if (!method->isDefaulted || (method->name != "operator<=>")) {
            return nullptr;
        }
        for (const compiler::parse::FunctionDecl* other : sd->methods) {
            if ((other != nullptr) && (other->name == "operator==") && (other->params.size() == method->params.size())
                && (other->isConstMethod == method->isConstMethod)) {
                return nullptr;
            }
        }
        auto eqOwned                        = std::make_unique<compiler::parse::FunctionDecl>();
        compiler::parse::FunctionDecl* eqFn = eqOwned.get();
        eqFn->location                      = method->location;
        eqFn->name                          = "operator==";
        eqFn->qualifiedName                 = sd->qualifiedName + "::operator==";
        eqFn->returnRichType                = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
        eqFn->returnType                    = compiler::parse::TypeKind::Bool;
        eqFn->isDefaulted                   = true;
        eqFn->isInline                      = true;
        eqFn->isConstexpr                   = method->isConstexpr;
        eqFn->isNoexcept                    = method->isNoexcept;
        eqFn->isMemberMethod                = true;
        eqFn->isConstMethod                 = method->isConstMethod;
        eqFn->ownerStruct                   = sd->qualifiedName;
        eqFn->scopeNamespaces               = method->scopeNamespaces;
        eqFn->params                        = method->params;
        auto bodyOwned                      = std::make_unique<compiler::parse::CompoundStmt>();
        bodyOwned->location                 = method->location;
        eqFn->body                          = bodyOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(bodyOwned));
        self.tu_->synthesizedNodes.push_back(std::move(eqOwned));
        return eqFn;
    }

    /** @brief Validate defaulted primary and secondary member comparisons.
     * @satisfies REQ-CPP23-12-03-L07
     */
    static bool validComparisonSignature(const compiler::parse::FunctionDecl& method)
    {
        // ISO/IEC 14882:2024 [class.compare.default], [class.eq], [class.compare.secondary].
        if ((method.params.size() != 1u) || !method.isConstMethod || method.isVolatileMethod
            || (method.refQualifier == compiler::parse::RefQualifier::RValue)) {
            return false;
        }
        if ((method.name != "operator<=>") && (method.returnType != compiler::parse::TypeKind::Bool)) {
            return false;
        }
        const compiler::parse::Type& other = method.params.front().richType;
        return other.isReference && !other.isRvalueRef && (other.isConst || other.isPointeeConst)
            && (other.structName == method.ownerStruct) && !other.isPointeeVolatile;
    }

    static bool registerOneStructMethod(Sema& self, const compiler::parse::StructDecl* sd,
        compiler::parse::FunctionDecl* method, std::vector<compiler::parse::FunctionDecl*>& synthEqMethods)
    {
        if (!registerFunc(self, method)) {
            return false;
        }
        if (method->isDefaulted
            && ((method->name == "operator==") || (method->name == "operator<=>") || (method->name == "operator!="))
            && !method->params.empty() && !method->params.front().isExplicitObject) {
            if (!validComparisonSignature(*method)) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::TypeMismatch, method->location, "defaulted comparison signature");
                return false;
            }
            self.synthesizeDefaultedComparison(method, sd->qualifiedName);
        }
        compiler::parse::FunctionDecl* eqFn = maybeSynthDefaultedEq(self, sd, method);
        if (eqFn != nullptr) {
            synthEqMethods.push_back(eqFn);
        }
        if (method->isDefaulted && (method->name == "operator=")) {
            self.synthesizeDefaultedAssign(method, sd->qualifiedName);
        }
        return true;
    }

    static bool registerStructMethods(Sema& self, compiler::parse::StructDecl* sd)
    {
        std::vector<compiler::parse::FunctionDecl*> synthEqMethods;
        const size_t regMethodCount = sd->methods.size();
        for (size_t mi = 0; mi < regMethodCount; ++mi) {
            if (!registerOneStructMethod(self, sd, sd->methods[mi], synthEqMethods)) {
                return false;
            }
        }
        for (compiler::parse::FunctionDecl* eqFn : synthEqMethods) {
            if (!registerFunc(self, eqFn)) {
                return false;
            }
            self.synthesizeDefaultedComparison(eqFn, sd->qualifiedName);
            sd->methods.push_back(eqFn);
        }
        const size_t regFriendCount = sd->friendFunctions.size();
        for (size_t fri = 0; fri < regFriendCount; ++fri) {
            if (!registerFunc(self, sd->friendFunctions[fri])) {
                return false;
            }
        }
        return true;
    }

    static bool registerAllFunctions(Sema& self)
    {
        predeclareGlobalAllocs(self);
        const size_t regStructCount = self.tu_->structs.size();
        for (size_t si = 0; si < regStructCount; ++si) {
            compiler::parse::StructDecl* sd = self.tu_->structs[si];
            if (!sd->isTemplateInstantiation && !detail::isDependentTemplateNestedStruct(self, sd)
                && !registerStructMethods(self, sd)) {
                return false;
            }
        }
        if (!detail::collectFunctionSpecialisations(self)) {
            return false;
        }
        const size_t regFnCount = self.tu_->functions.size();
        for (size_t fi = 0; fi < regFnCount; ++fi) {
            if (!registerFunc(self, self.tu_->functions[fi])) {
                return false;
            }
        }
        self.buildScopeGraph();
        const size_t implicitStructCount = self.tu_->structs.size();
        for (size_t si = 0; si < implicitStructCount; ++si) {
            compiler::parse::StructDecl* sd = self.tu_->structs[si];
            if (!sd->isTemplateInstantiation && !detail::isDependentTemplateNestedStruct(self, sd)) {
                self.declareImplicitSpecialMembers(sd);
            }
        }
        return true;
    }

    static void analyzeDefaultMemberInit(Sema& self, const compiler::parse::StructDecl* sd,
        compiler::parse::StructField& f, AnalyzeState& st, bool speculative)
    {
        if ((f.defaultInit == nullptr) || st.analyzedDefaultInits.contains(f.defaultInit)) {
            return;
        }
        const std::vector<std::string> savedNs = self.activeNamespaces_;
        const std::string savedStruct          = self.activeStruct_;
        const size_t snap                      = self.diagnostics_.snapshot();
        self.activeNamespaces_                 = detail::extractEnclosingNs(sd->qualifiedName);
        self.activeStruct_                     = sd->qualifiedName;
        const bool okDefault                   = self.analyzeExpr(f.defaultInit);
        if (!speculative || (okDefault && (self.diagnostics_.snapshot() == snap))) {
            auto* il = dynamic_cast<compiler::parse::InitListExpr*>(f.defaultInit);
            if ((il != nullptr) && il->typeName.empty()) {
                il->richType     = f.type;
                il->inferredType = f.type.toTypeKind();
            }
            if ((f.type.base == compiler::parse::BaseTypeKind::Struct) && !f.type.isPointer() && !f.type.isReference) {
                self.coerceAggregateElem(f.defaultInit, f.type);
            }
            if (speculative) {
                st.analyzedDefaultInits.insert(f.defaultInit);
            }
        } else {
            self.diagnostics_.restore(snap);
        }
        self.activeNamespaces_ = savedNs;
        self.activeStruct_     = savedStruct;
    }

    static void preAnalyzeDefaultMemberInits(Sema& self, AnalyzeState& st, bool speculative)
    {
        for (compiler::parse::StructDecl* sd : self.tu_->structs) {
            if ((sd == nullptr) || sd->isForwardDecl || detail::isDependentTemplateNestedStruct(self, sd)) {
                continue;
            }
            for (compiler::parse::StructField& f : sd->fields) {
                analyzeDefaultMemberInit(self, sd, f, st, speculative);
            }
        }
    }

    static bool serializeFloatAPValue(
        const compiler::parse::Type& t, const APValue& val, std::vector<uint8_t>& buf, uint64_t offset)
    {
        if (t.base == compiler::parse::BaseTypeKind::Float32) {
            if (offset + 4u > buf.size()) {
                return false;
            }
            const float fv = static_cast<float>(val.floatVal);
            std::memcpy(buf.data() + offset, &fv, 4u);
            return true;
        }
        if (offset + 8u > buf.size()) {
            return false;
        }
        std::memcpy(buf.data() + offset, &val.floatVal, 8u);
        return true;
    }
};

namespace detail {

bool layoutAndCheckUsings(Sema& self)
{
    return SemaAccess<SemaCoreAnalyse2LocalTag>::layoutAndCheckUsings(self);
}

void preAnalyzeDefaultMemberInits(Sema& self, AnalyzeState& st, bool speculative)
{
    SemaAccess<SemaCoreAnalyse2LocalTag>::preAnalyzeDefaultMemberInits(self, st, speculative);
}

bool registerAllFunctions(Sema& self)
{
    return SemaAccess<SemaCoreAnalyse2LocalTag>::registerAllFunctions(self);
}

bool serializeFloatAPValue(
    const compiler::parse::Type& t, const APValue& val, std::vector<uint8_t>& buf, uint64_t offset)
{
    return SemaAccess<SemaCoreAnalyse2LocalTag>::serializeFloatAPValue(t, val, buf, offset);
}

void speculativeEvalConstexprGlobal(Sema& self, const compiler::parse::GlobalVarDecl* gv)
{
    SemaAccess<SemaCoreAnalyse2LocalTag>::speculativeEvalConstexprGlobal(self, gv);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
