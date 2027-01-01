/**
 * @file SemaCoreAnalyse3.cpp
 * @brief Translation-unit declaration and template registration helpers for translation-unit analysis (part 3 of 5).
 */
#include "SemaCoreAnalyseInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreAnalyse3LocalTag { };

template <> struct SemaAccess<SemaCoreAnalyse3LocalTag> {
    using AnalyzeState = detail::AnalyzeState;
    using OdrState     = detail::OdrState;
    struct SerializeTask {
        const compiler::parse::Type* type { nullptr };
        const APValue* val { nullptr };
        uint64_t offset { 0u };
    };
    struct GlobalConstCtx {
        compiler::parse::GlobalVarDecl* gv { nullptr };
        const std::vector<std::string>* namespaces { nullptr };
        compiler::parse::FunctionDecl* ctor { nullptr };
        const compiler::parse::StructDecl* sd { nullptr };
        uint64_t totalSz { 0u };
    };

    static bool serializeScalarAPValue(
        const compiler::parse::Type& t, const APValue& val, std::vector<uint8_t>& buf, uint64_t offset)
    {
        if (val.kind == APValueKind::Uninitialized) {
            return true;
        }
        if (val.kind == APValueKind::Int) {
            const uint64_t sz = t.scalarSizeBytes();
            if ((sz == 0) || (offset + sz > buf.size())) {
                return false;
            }
            const uint64_t bits = static_cast<uint64_t>(val.intVal);
            for (uint64_t bi = 0; bi < sz; ++bi) {
                buf[static_cast<size_t>(offset + bi)] = static_cast<uint8_t>((bits >> (bi * 8u)) & 0xFFu);
            }
            return true;
        }
        if (val.kind == APValueKind::Float) {
            return detail::serializeFloatAPValue(t, val, buf, offset);
        }
        if (val.kind == APValueKind::Pointer) {
            return (val.objectId == 0) && !val.isFunctionPtr && (val.fnTarget == nullptr)
                && (offset + 8u <= buf.size());
        }
        return false;
    }

    static bool pushSerializeAggregateTasks(const Sema& self, const SerializeTask& task,
        std::vector<SerializeTask>& work, std::vector<compiler::parse::Type>& ownedTypes)
    {
        if (task.val->kind == APValueKind::Array) {
            compiler::parse::Type elemT = *task.type;
            elemT.arrayLength           = 0;
            uint64_t elemSz             = elemT.scalarSizeBytes();
            if ((elemT.base == compiler::parse::BaseTypeKind::Struct) && !elemT.isPointer() && !elemT.isReference) {
                const decltype((self.structs_).end()) esit = self.structs_.find(elemT.structName);
                if ((esit == self.structs_.end()) || (esit->second == nullptr)) {
                    return false;
                }
                elemSz = esit->second->sizeBytes;
            }
            ownedTypes.push_back(elemT);
            const compiler::parse::Type* ep = &ownedTypes.back();
            for (size_t i = 0; i < task.val->elements.size(); ++i) {
                SerializeTask child {};
                child.type   = ep;
                child.val    = &task.val->elements[i];
                child.offset = task.offset + static_cast<uint64_t>(i) * elemSz;
                work.push_back(child);
            }
            return true;
        }
        return pushSerializeStructTasks(self, task, work);
    }

    static bool pushSerializeStructTasks(const Sema& self, const SerializeTask& task, std::vector<SerializeTask>& work)
    {
        const decltype((self.structs_).end()) sit = self.structs_.find(task.type->structName);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return false;
        }
        const compiler::parse::StructDecl* sd = sit->second;
        if (sd->isPolymorphic || !sd->bases.empty()) {
            return false;
        }
        for (const compiler::parse::StructField& f : sd->fields) {
            const decltype((task.val->fields).end()) fit = task.val->fields.find(f.name);
            if (fit != task.val->fields.end()) {
                SerializeTask child {};
                child.type   = &f.type;
                child.val    = &fit->second;
                child.offset = task.offset + f.offsetBytes;
                work.push_back(child);
            }
        }
        return true;
    }

    static bool serializeAPValueToBytes(
        const Sema& self, const compiler::parse::Type& rootT, const APValue& rootVal, std::vector<uint8_t>& buf)
    {
        std::vector<compiler::parse::Type> ownedTypes;
        ownedTypes.reserve(16u);
        std::vector<SerializeTask> work;
        SerializeTask init {};
        init.type = &rootT;
        init.val  = &rootVal;
        work.push_back(init);
        while (!work.empty()) {
            const SerializeTask task = work.back();
            work.pop_back();
            if ((task.val->kind == APValueKind::Array) || (task.val->kind == APValueKind::Struct)) {
                if (!pushSerializeAggregateTasks(self, task, work, ownedTypes)) {
                    return false;
                }
            } else if (!serializeScalarAPValue(*task.type, *task.val, buf, task.offset)) {
                return false;
            }
            // No action required for remaining cases.
        }
        return true;
    }

    static bool structHasDefaultMemberInit(const Sema& self, const compiler::parse::StructDecl* root)
    {
        std::unordered_set<std::string> visited;
        std::vector<const compiler::parse::StructDecl*> work;
        work.push_back(root);
        while (!work.empty()) {
            const compiler::parse::StructDecl* sd = work.back();
            work.pop_back();
            if ((sd == nullptr) || !visited.insert(sd->qualifiedName).second) {
                continue;
            }
            for (const compiler::parse::StructField& f : sd->fields) {
                if (f.defaultInit != nullptr) {
                    return true;
                }
                if ((f.type.base == compiler::parse::BaseTypeKind::Struct) && !f.type.isPointer()
                    && !f.type.isReference) {
                    const decltype((self.structs_).end()) nsit = self.structs_.find(f.type.structName);
                    if (nsit != self.structs_.end()) {
                        work.push_back(nsit->second);
                    }
                }
            }
        }
        return false;
    }

    static bool analyzeGlobalInitializer(
        Sema& self, compiler::parse::GlobalVarDecl* gv, const std::vector<std::string>& gvNamespaces)
    {
        const std::vector<std::string> savedNs = self.activeNamespaces_;
        self.activeNamespaces_                 = gvNamespaces;
        const bool okInit                      = self.analyzeExpr(gv->initializer);
        self.activeNamespaces_                 = savedNs;
        if (!okInit) {
            return false;
        }
        if (gv->type.base == compiler::parse::BaseTypeKind::Auto) {
            compiler::parse::Type deduced = gv->initializer->richType;
            if ((gv->type.pointerDepth > 0) && (deduced.pointerDepth >= gv->type.pointerDepth)) {
                deduced.isPointeeConst    = deduced.isPointeeConst || gv->type.isPointeeConst;
                deduced.isPointeeVolatile = deduced.isPointeeVolatile || gv->type.isPointeeVolatile;
            } else {
                deduced.isReference = gv->type.isReference;
                deduced.isRvalueRef = gv->type.isRvalueRef;
            }
            deduced.isConst                  = deduced.isConst || gv->type.isConst;
            deduced.isVolatile               = deduced.isVolatile || gv->type.isVolatile;
            gv->type                         = deduced;
            self.globals_[gv->qualifiedName] = gv->type;
        }
        const bool derivedOk = needsDerivedStructPtrCheck(gv->type, gv->initializer->richType)
            && self.isDerivedFrom(gv->initializer->richType.structName, gv->type.structName);
        if (!isCompatibleStructPtrInit(gv->type, gv->initializer->richType, derivedOk)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, gv->location, gv->qualifiedName);
            return false;
        }
        self.resolveOverloadedFunctionAddress(gv->initializer, gv->type);
        return true;
    }

    static bool isTemplateBlueprintStruct(const Sema& self, const compiler::parse::StructDecl* sd)
    {
        if (sd->fields.empty() && (sd->isForwardDecl || (sd->qualifiedName.find('<') != std::string::npos))) {
            return true;
        }
        for (const compiler::parse::TemplateDecl* td : self.templates_) {
            if ((td != nullptr) && (td->templatedStruct != nullptr)
                && ((td->templatedStruct == sd) || (td->qualifiedName == sd->qualifiedName)
                    || (sd->fields.empty() && (td->name == sd->name)))) {
                return true;
            }
        }
        return false;
    }

    static size_t countAggregateSlots(const compiler::parse::StructDecl* sd, bool allowBraceElision)
    {
        size_t slots = 0;
        for (const compiler::parse::StructField& f : sd->fields) {
            if (f.isBitfield && f.name.empty()) {
                continue;
            }
            if (allowBraceElision && f.type.isArray() && !f.type.isPointer() && !f.type.isReference
                && (f.type.arrayLength > 0)) {
                slots += static_cast<size_t>(f.type.arrayLength);
            } else {
                ++slots;
            }
        }
        return slots;
    }

    static bool checkExcessAggregateInit(
        Sema& self, const compiler::parse::GlobalVarDecl* gv, const compiler::parse::StructDecl* sd)
    {
        if (isTemplateBlueprintStruct(self, sd) || sd->isUnion || !sd->bases.empty()) {
            return true;
        }
        const bool hasAnyDesig = std::any_of(
            gv->initDesignators.begin(), gv->initDesignators.end(), [](const std::string& d) { return !d.empty(); });
        const size_t initableSlots = countAggregateSlots(sd, !hasAnyDesig);
        if (!hasAnyDesig && (gv->initValues.size() > initableSlots)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, gv->location, "excess aggregate initializer");
            return false;
        }
        return true;
    }

    static bool coerceGlobalStructInitList(
        Sema& self, compiler::parse::GlobalVarDecl* gv, const compiler::parse::StructDecl* sd)
    {
        if (!checkExcessAggregateInit(self, gv, sd)) {
            return false;
        }
        const bool hasAnyDesig = std::any_of(
            gv->initDesignators.begin(), gv->initDesignators.end(), [](const std::string& d) { return !d.empty(); });
        if (hasAnyDesig) {
            for (size_t i = 0; i < gv->initValues.size(); ++i) {
                for (const compiler::parse::StructField& f : sd->fields) {
                    if ((f.name == gv->initDesignators[i]) && (gv->initValues[i] != nullptr)
                        && !self.coerceAggregateElem(gv->initValues[i], f.type)) {
                        return false;
                    }
                }
            }
            return true;
        }
        size_t elemIdx = 0;
        for (size_t fi = 0; (fi < sd->fields.size()) && (elemIdx < gv->initValues.size()); ++fi) {
            const compiler::parse::StructField& f = sd->fields[fi];
            if (f.type.isArray() && !f.type.isPointer() && !f.type.isReference && (f.type.arrayLength > 0)) {
                if (dynamic_cast<compiler::parse::InitListExpr*>(gv->initValues[elemIdx]) != nullptr) {
                    if (!self.coerceAggregateElem(gv->initValues[elemIdx], f.type)) {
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
                const size_t maxElems       = static_cast<size_t>(f.type.arrayLength);
                size_t ai                   = 0u;
                while ((ai < maxElems) && (elemIdx < gv->initValues.size())) {
                    if ((gv->initValues[elemIdx] != nullptr)
                        && !self.coerceAggregateElem(gv->initValues[elemIdx], elemT)) {
                        return false;
                    }
                    ++elemIdx;
                    ++ai;
                }
            } else {
                if ((gv->initValues[elemIdx] != nullptr)
                    && !self.coerceAggregateElem(gv->initValues[elemIdx], f.type)) {
                    return false;
                }
                ++elemIdx;
            }
        }
        return true;
    }

    static bool coerceGlobalArrayInitList(Sema& self, compiler::parse::GlobalVarDecl* gv)
    {
        compiler::parse::Type elemT = gv->type;
        elemT.arrayLength           = 0;
        elemT.isConst               = false;
        elemT.canonicalType         = compiler::parse::QualType {};
        for (compiler::parse::Expr*& elem : gv->initValues) {
            if (!self.coerceAggregateElem(elem, elemT)) {
                return false;
            }
        }
        return true;
    }

    static bool coerceGlobalInitValues(
        Sema& self, compiler::parse::GlobalVarDecl* gv, const std::vector<std::string>& gvNamespaces)
    {
        for (compiler::parse::Expr* elem : gv->initValues) {
            const std::vector<std::string> savedNs = self.activeNamespaces_;
            self.activeNamespaces_                 = gvNamespaces;
            const bool okElem                      = self.analyzeExpr(elem);
            self.activeNamespaces_                 = savedNs;
            if (!okElem) {
                return false;
            }
        }
        if (gv->initValues.empty() || gv->type.isPointer() || gv->type.isReference) {
            return true;
        }
        const std::vector<std::string> savedNs = self.activeNamespaces_;
        self.activeNamespaces_                 = gvNamespaces;
        bool ok                                = true;
        if (gv->type.isArray()) {
            ok                     = coerceGlobalArrayInitList(self, gv);
            self.activeNamespaces_ = savedNs;
            return ok;
        }
        if ((gv->type.base == compiler::parse::BaseTypeKind::Struct)
            && !self.overloads_.contains(gv->type.structName + "::__ctor")) {
            const decltype((self.structs_).end()) sit = self.structs_.find(gv->type.structName);
            if ((sit != self.structs_.end()) && (sit->second != nullptr)) {
                ok = coerceGlobalStructInitList(self, gv, sit->second);
            }
        }
        self.activeNamespaces_ = savedNs;
        return ok;
    }

    static std::vector<compiler::parse::Type> buildGlobalCtorArgs(const compiler::parse::GlobalVarDecl* gv)
    {
        std::vector<compiler::parse::Type> ctorArgs;
        if (gv->initializer != nullptr) {
            compiler::parse::Type et = gv->initializer->richType;
            et.isRvalueRef           = !gv->initializer->isLValue || et.isRvalueRef;
            ctorArgs.push_back(std::move(et));
            return ctorArgs;
        }
        for (const compiler::parse::Expr* elem : gv->initValues) {
            compiler::parse::Type et = elem->richType;
            et.isRvalueRef           = !elem->isLValue || et.isRvalueRef;
            ctorArgs.push_back(std::move(et));
        }
        return ctorArgs;
    }

    static compiler::parse::FunctionDecl* resolveGlobalCtor(Sema& self, compiler::parse::GlobalVarDecl* gv)
    {
        if (gv->type.isArray() || (gv->type.base != compiler::parse::BaseTypeKind::Struct) || gv->type.isPointer()
            || gv->type.isReference) {
            return nullptr;
        }
        const std::string ctorKey = gv->type.structName + "::__ctor";
        if (!self.overloads_.contains(ctorKey)) {
            return nullptr;
        }
        const std::vector<compiler::parse::Type> ctorArgs = buildGlobalCtorArgs(gv);
        const bool isEmpty                                = (gv->initializer == nullptr) && gv->initValues.empty();
        const size_t snap                                 = self.diagnostics_.snapshot();
        bool ambig                                        = false;
        if (ctorKey.empty()) {
            return nullptr;
        }
        const Sema::FunctionSignature* s = self.resolveOverload(ctorKey, ctorArgs, false, gv->location, ambig);
        if (isEmpty && ((s == nullptr) || ambig)) {
            self.diagnostics_.restore(snap);
            return nullptr;
        }
        if (s != nullptr) {
            gv->resolvedCtorDecl = s->decl;
            return s->decl;
        }
        return nullptr;
    }

    static void evaluateConstGlobal(Sema& self, const GlobalConstCtx& ctx, AnalyzeState& st)
    {
        compiler::parse::GlobalVarDecl* gv = ctx.gv;
        if (gv->isConstexpr || (gv->isConstinit && !gv->isExtern)) {
            const std::vector<std::string> savedNs = self.activeNamespaces_;
            self.activeNamespaces_                 = *ctx.namespaces;
            APValue initAP;
            const bool initOk = self.evalConstVarInit(
                gv->type, gv->initializer, gv->initValues, ctx.ctor, initAP, gv->isConstinit && !gv->isConstexpr);
            self.activeNamespaces_ = savedNs;
            if (!initOk) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::ConstEvalRequired, gv->location, gv->qualifiedName);
                st.hasGlobalConstError = true;
                return;
            }
            recordGlobalConstValue(self, gv, initAP, ctx.totalSz);
            return;
        }
        tryStaticConstInitGlobal(self, ctx);
    }

    static void recordGlobalConstValue(
        Sema& self, compiler::parse::GlobalVarDecl* gv, const APValue& initAP, uint64_t gvTotalSz)
    {
        if (gv->isConstexpr
            || (gv->type.isConst
                && (gv->type.isIntegral() || (gv->type.base == compiler::parse::BaseTypeKind::Enum)))) {
            self.constValues_[gv->qualifiedName] = initAP;
            int64_t iv                           = 0;
            if (initAP.toInt64(iv)) {
                self.constants_[gv->qualifiedName] = iv;
            }
        }
        if (!gv->type.isReference && (gvTotalSz > 0) && (gvTotalSz <= 65536u)) {
            std::vector<uint8_t> bytes(static_cast<size_t>(gvTotalSz), 0u);
            if (serializeAPValueToBytes(self, gv->type, initAP, bytes)) {
                gv->constInitBytes    = std::move(bytes);
                gv->hasConstInitBytes = true;
            }
        }
    }

    static bool isCtorConstInitEligible(const compiler::parse::FunctionDecl* ctor)
    {
        return (ctor == nullptr) || ctor->isConstexpr || ctor->isConsteval || ctor->isDefaulted;
    }

    static bool canStaticConstInitGlobal(const Sema& self, const GlobalConstCtx& ctx)
    {
        const compiler::parse::GlobalVarDecl* gv = ctx.gv;
        if (gv->isExtern || gv->type.isReference || (ctx.totalSz == 0) || (ctx.totalSz > 65536u)) {
            return false;
        }
        if (((ctx.sd != nullptr) && ctx.sd->hasDestructor) || !isCtorConstInitEligible(ctx.ctor)) {
            return false;
        }
        return (gv->initializer != nullptr) || !gv->initValues.empty() || (ctx.ctor != nullptr)
            || ((ctx.sd != nullptr) && structHasDefaultMemberInit(self, ctx.sd));
    }

    static void tryStaticConstInitGlobal(Sema& self, const GlobalConstCtx& ctx)
    {
        compiler::parse::GlobalVarDecl* gv = ctx.gv;
        if (canStaticConstInitGlobal(self, ctx)) {
            const size_t snap                      = self.diagnostics_.snapshot();
            const std::vector<std::string> savedNs = self.activeNamespaces_;
            self.activeNamespaces_                 = *ctx.namespaces;
            APValue initAP;
            const bool initOk      = self.evalConstVarInit(gv->type, gv->initializer, gv->initValues, ctx.ctor, initAP);
            self.activeNamespaces_ = savedNs;
            self.diagnostics_.restore(snap);
            if (initOk) {
                std::vector<uint8_t> bytes(static_cast<size_t>(ctx.totalSz), 0u);
                if (serializeAPValueToBytes(self, gv->type, initAP, bytes)) {
                    gv->constInitBytes    = std::move(bytes);
                    gv->hasConstInitBytes = true;
                }
            }
        }
        if ((gv->initializer != nullptr) && gv->type.isConst
            && (gv->type.isIntegral() || (gv->type.base == compiler::parse::BaseTypeKind::Enum))) {
            int64_t val = 0;
            if (self.evalConstExpr(gv->initializer, val)) {
                self.constants_[gv->qualifiedName] = val;
            }
        }
    }

    static bool checkAndRegisterGlobal(Sema& self, compiler::parse::GlobalVarDecl* gv, AnalyzeState& st)
    {
        if (gv->isExtern || gv->hasExplicitExtern) {
            st.externDeclaredGlobals.insert(gv->qualifiedName);
        }
        if (st.externDeclaredGlobals.contains(gv->qualifiedName)) {
            gv->hasExplicitExtern = true;
        }
        const bool isGlobalDef = !gv->isExtern || (gv->initializer != nullptr) || !gv->initValues.empty();
        if (isGlobalDef && !gv->name.empty() && !st.seenGlobalDefs.insert(gv->qualifiedName).second) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::DuplicateDeclaration, gv->location, gv->qualifiedName);
            return false;
        }
        const std::vector<std::string> gvNamespaces = detail::extractEnclosingNs(gv->qualifiedName);
        gv->type                                    = self.resolveType(gv->type, gvNamespaces);
        self.globals_[gv->qualifiedName]            = gv->type;
        if (!detail::validateGlobalDeclHeader(self, gv, gvNamespaces)) {
            return false;
        }
        if (!coerceGlobalInitValues(self, gv, gvNamespaces)) {
            return false;
        }
        GlobalConstCtx gctx {};
        gctx.gv         = gv;
        gctx.namespaces = &gvNamespaces;
        gctx.ctor       = resolveGlobalCtor(self, gv);
        gctx.sd         = detail::findGlobalStructDecl(self, gv);
        gctx.totalSz    = gv->type.isReference ? 8u : self.typeSizeAndAlign(gv->type).first;
        evaluateConstGlobal(self, gctx, st);
        return true;
    }

    static bool isUninitializedGlobalRef(const compiler::parse::GlobalVarDecl* gv)
    {
        return (gv->type.isReference || gv->type.isRvalueRef) && !gv->isExtern && !gv->hasBraceInit
            && (gv->initializer == nullptr) && gv->initValues.empty();
    }

    static bool checkGlobalAbstractStruct(const Sema& self, const compiler::parse::GlobalVarDecl* gv)
    {
        if ((gv->type.base != compiler::parse::BaseTypeKind::Struct) || gv->type.isPointer() || gv->type.isReference) {
            return false;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(gv->type.structName);
        return (sit != self.structs_.end()) && sit->second->isAbstract;
    }
};

namespace detail {

bool analyzeGlobalInitializer(
    Sema& self, compiler::parse::GlobalVarDecl* gv, const std::vector<std::string>& gvNamespaces)
{
    return SemaAccess<SemaCoreAnalyse3LocalTag>::analyzeGlobalInitializer(self, gv, gvNamespaces);
}

bool checkAndRegisterGlobal(Sema& self, compiler::parse::GlobalVarDecl* gv, AnalyzeState& st)
{
    return SemaAccess<SemaCoreAnalyse3LocalTag>::checkAndRegisterGlobal(self, gv, st);
}

bool checkGlobalAbstractStruct(const Sema& self, const compiler::parse::GlobalVarDecl* gv)
{
    return SemaAccess<SemaCoreAnalyse3LocalTag>::checkGlobalAbstractStruct(self, gv);
}

bool isUninitializedGlobalRef(const compiler::parse::GlobalVarDecl* gv)
{
    return SemaAccess<SemaCoreAnalyse3LocalTag>::isUninitializedGlobalRef(gv);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
