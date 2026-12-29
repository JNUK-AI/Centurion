/**
 * @file SemaCoreStmt1.cpp
 * @brief Statement analysis helpers for statement analysis (part 1 of 4).
 */
#include "SemaCoreStmtInternal.hpp"

/// @cond INTERNAL
namespace compiler::sema {

struct SemaCoreStmt1LocalTag { };

template <> struct SemaAccess<SemaCoreStmt1LocalTag> {
    using TmplCtorPickCtx  = detail::TmplCtorPickCtx;
    using UserConvInitOpts = detail::UserConvInitOpts;
    using VarDeclState     = detail::VarDeclState;

    static bool isNestedLoopOrSwitch(const compiler::parse::Stmt* st)
    {
        return (dynamic_cast<const compiler::parse::WhileStmt*>(st) != nullptr)
            || (dynamic_cast<const compiler::parse::ForStmt*>(st) != nullptr)
            || (dynamic_cast<const compiler::parse::DoWhileStmt*>(st) != nullptr)
            || (dynamic_cast<const compiler::parse::RangeForStmt*>(st) != nullptr)
            || (dynamic_cast<const compiler::parse::SwitchStmt*>(st) != nullptr);
    }

    static bool stmtHasDirectBreak(const compiler::parse::Stmt* root)
    {
        std::vector<const compiler::parse::Stmt*> work;
        work.push_back(root);
        while (!work.empty()) {
            const compiler::parse::Stmt* st = work.back();
            work.pop_back();
            if ((st == nullptr) || isNestedLoopOrSwitch(st)) {
                continue;
            }
            if (dynamic_cast<const compiler::parse::BreakStmt*>(st) != nullptr) {
                return true;
            }
            const auto* blk = dynamic_cast<const compiler::parse::CompoundStmt*>(st);
            if (blk != nullptr) {
                work.insert(work.end(), blk->statements.begin(), blk->statements.end());
                continue;
            }
            const auto* ifs = dynamic_cast<const compiler::parse::IfStmt*>(st);
            if (ifs != nullptr) {
                work.push_back(ifs->thenBranch);
                work.push_back(ifs->elseBranch);
                continue;
            }
            const auto* ls = dynamic_cast<const compiler::parse::LabelStmt*>(st);
            if (ls != nullptr) {
                work.push_back(ls->stmt);
            }
        }
        return false;
    }

    static compiler::parse::Expr* wrapWithUserConvCall(
        Sema& self, compiler::parse::Expr* srcExpr, compiler::parse::FunctionDecl* convDecl)
    {
        auto memOwned                       = std::make_unique<compiler::parse::MemberExpr>();
        memOwned->location                  = srcExpr->location;
        memOwned->base                      = srcExpr;
        memOwned->memberName                = convDecl->name;
        memOwned->isArrow                   = false;
        compiler::parse::MemberExpr* memRaw = memOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(memOwned));

        auto convCall            = std::make_unique<compiler::parse::CallExpr>();
        convCall->location       = srcExpr->location;
        convCall->callee         = convDecl->name;
        convCall->calleeExpr     = memRaw;
        convCall->resolvedDecl   = convDecl;
        convCall->resolvedCallee = convDecl->qualifiedName;
        convCall->richType       = convDecl->returnRichType;
        convCall->inferredType   = convDecl->returnRichType.toTypeKind();
        compiler::parse::Expr* r = convCall.get();
        self.tu_->synthesizedNodes.push_back(std::move(convCall));
        return r;
    }

    static bool hasTemplateCtorFor(const Sema& self, const std::string& ctorKey)
    {
        for (const compiler::parse::TemplateDecl* td : self.templates_) {
            if ((td != nullptr) && (td->templatedFunction != nullptr) && td->templatedFunction->isConstructor
                && (td->qualifiedName == ctorKey)) {
                return true;
            }
        }
        return false;
    }

    static bool analyzeCompoundStmt(Sema& self, compiler::parse::CompoundStmt* block,
        const compiler::parse::Type& expectedReturn, bool& outAlwaysReturns)
    {
        compiler::parse::CompoundStmt* target = std::exchange(block, nullptr);
        const bool pushScope                  = !target->isTransparentScope;
        if (pushScope) {
            self.scopes_.emplace_back();
            self.localConstValues_.emplace_back();
            self.blockUsings_.emplace_back();
        }
        bool ok = true;
        for (compiler::parse::Stmt* child : target->statements) {
            bool childReturns = false;
            if (!self.analyzeStmt(child, expectedReturn, childReturns)) {
                ok = false;
                break;
            }
            outAlwaysReturns = outAlwaysReturns || childReturns;
        }
        if (pushScope) {
            self.blockUsings_.pop_back();
            self.localConstValues_.pop_back();
            self.scopes_.pop_back();
        }
        return ok;
    }

    static bool analyzeStaticAssertStmt(Sema& self, compiler::parse::StaticAssertDecl* sa)
    {
        if (!self.analyzeExpr(sa->condition)) {
            return false;
        }
        int64_t val = 0;
        if (!self.evalConstExpr(sa->condition, val) || (val == 0)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::StaticAssertFailed, sa->location, sa->message);
            return false;
        }
        return true;
    }

    static bool deduceAutoVarType(Sema& self, compiler::parse::VarDeclStmt* varDecl)
    {
        if ((varDecl->initializer == nullptr) || !self.analyzeExpr(varDecl->initializer)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
            return false;
        }
        compiler::parse::Type deduced = varDecl->initializer->richType;
        deduced.isConst               = varDecl->richType.isConst;
        deduced.isReference           = varDecl->richType.isReference;
        if (deduced.isReference || deduced.isPointer()) {
            deduced.isPointeeConst = deduced.isPointeeConst || varDecl->richType.isPointeeConst;
        } else {
            deduced.isPointeeConst = false;
        }
        varDecl->richType = deduced;
        return true;
    }

    static bool performVarCtad(Sema& self, compiler::parse::VarDeclStmt* varDecl, VarDeclState& vst)
    {
        if (varDecl->initializer != nullptr) {
            if (!self.analyzeExpr(varDecl->initializer)) {
                return false;
            }
            vst.ctadAnalyzedInit               = true;
            const std::string& tName           = varDecl->richType.structName;
            const compiler::parse::Type& initT = varDecl->initializer->richType;
            if ((initT.base == compiler::parse::BaseTypeKind::Struct)
                && (initT.structName.starts_with(tName + "<")
                    || (initT.structName.find("::" + tName + "<") != std::string::npos))) {
                varDecl->richType.structName = initT.structName;
                varDecl->type                = varDecl->richType.toTypeKind();
                return true;
            }
            std::vector<compiler::parse::Expr*> cArgs { varDecl->initializer };
            auto* il = dynamic_cast<compiler::parse::InitListExpr*>(varDecl->initializer);
            if (il != nullptr) {
                cArgs = il->elements;
            }
            const std::string deduced = self.deduceClassTemplateArgs(tName, cArgs, self.activeNamespaces_);
            if (!deduced.empty()) {
                varDecl->richType.structName = deduced;
                varDecl->type                = varDecl->richType.toTypeKind();
            }
            return true;
        }
        for (compiler::parse::Expr* elem : varDecl->initValues) {
            if (!self.analyzeExpr(elem)) {
                return false;
            }
        }
        vst.ctadAnalyzedValues = true;
        const std::string deduced
            = self.deduceClassTemplateArgs(varDecl->richType.structName, varDecl->initValues, self.activeNamespaces_);
        if (!deduced.empty()) {
            varDecl->richType.structName = deduced;
            varDecl->type                = varDecl->richType.toTypeKind();
        }
        return true;
    }

    static bool isUnspecializedTemplateName(const Sema& self, const std::string& name)
    {
        for (const compiler::parse::TemplateDecl* td : self.templates_) {
            if (((td->templatedStruct != nullptr) || (td->templatedAlias != nullptr))
                && ((td->qualifiedName == name) || (td->name == name))) {
                return true;
            }
        }
        return false;
    }

    static void warnIfDeprecatedStructVar(
        Sema& self, const compiler::parse::StructDecl* sd, const compiler::diag::SourceLocation& loc)
    {
        std::string depName;
        if (sd->isDeprecated) {
            depName = sd->qualifiedName;
        } else {
            for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
                const decltype((self.structs_).end()) bit = self.structs_.find(bs.baseName);
                if ((bit != self.structs_.end()) && (bit->second != nullptr) && bit->second->isDeprecated) {
                    depName = bit->second->qualifiedName;
                    break;
                }
            }
        }
        if (!depName.empty()) {
            self.diagnostics_.emit(compiler::diag::DiagnosticId::PreprocessorWarning,
                compiler::diag::DiagnosticSeverity::Warning, loc, "deprecated: " + depName);
        }
    }

    static bool validateVarStructType(Sema& self, compiler::parse::VarDeclStmt* varDecl, VarDeclState& vst)
    {
        if ((varDecl->richType.base != compiler::parse::BaseTypeKind::Struct) || varDecl->richType.isPointer()
            || varDecl->richType.isReference) {
            return true;
        }
        decltype((self.structs_).end()) sit = self.structs_.find(varDecl->richType.structName);
        if ((sit == self.structs_.end()) && !varDecl->richType.hasTemplateArgs && varDecl->richType.templateArgs.empty()
            && self.isClassTemplateName(varDecl->richType.structName, self.activeNamespaces_)) {
            if (!performVarCtad(self, varDecl, vst)) {
                return false;
            }
            sit = self.structs_.find(varDecl->richType.structName);
        }
        if (sit == self.structs_.end()) {
            if (isUnspecializedTemplateName(self, varDecl->richType.structName)) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::TypeMismatch, varDecl->location, varDecl->richType.structName);
                return false;
            }
            return true;
        }
        // [basic.types.general] Pointers and references can name incomplete classes. Objects need a definition.
        if (sit->second->isForwardDecl) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::IncompleteType, varDecl->location, varDecl->richType.structName);
            return false;
        }
        if (sit->second->isAbstract) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::AbstractClassInstantiation, varDecl->location,
                varDecl->richType.structName);
            return false;
        }
        warnIfDeprecatedStructVar(self, sit->second, varDecl->location);
        return true;
    }

    static bool checkVarDerivedPtrAccess(Sema& self, const compiler::parse::VarDeclStmt* varDecl)
    {
        if (!varDecl->richType.isPointer() || !varDecl->initializer->richType.isPointer()
            || (varDecl->richType.base != compiler::parse::BaseTypeKind::Struct)
            || (varDecl->initializer->richType.base != compiler::parse::BaseTypeKind::Struct)
            || (varDecl->richType.structName == varDecl->initializer->richType.structName)) {
            return true;
        }
        uint64_t off                             = 0;
        bool ambig                               = false;
        compiler::parse::AccessSpecifier baseAcc = compiler::parse::AccessSpecifier::Public;
        if (!self.findBaseSubobjectOffset(
                varDecl->initializer->richType.structName, varDecl->richType.structName, off, ambig, baseAcc)) {
            self.diagnostics_.emitError(
                ambig ? compiler::diag::DiagnosticId::AmbiguousMember : compiler::diag::DiagnosticId::TypeMismatch,
                varDecl->location, varDecl->name);
            return false;
        }
        if ((baseAcc == compiler::parse::AccessSpecifier::Private)
            && !self.isFriendOf(varDecl->initializer->richType.structName)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::AccessViolation, varDecl->location, varDecl->richType.structName);
            return false;
        }
        return true;
    }

    static bool resolveTemplateVarCtor(Sema& self, const TmplCtorPickCtx& ctx, bool& outConverted)
    {
        const std::string ctorKey = ctx.varDecl->richType.structName + "::__ctor";
        if (!hasTemplateCtorFor(self, ctorKey)) {
            return true;
        }
        std::string ctorLookup = ctorKey;
        std::vector<compiler::parse::FunctionDecl*> tmplCtorDecls;
        bool tmplAmbig = false;
        self.resolveFunctionTemplateCall(
            ctorLookup, {}, *ctx.args, tmplCtorDecls, tmplAmbig, ctx.varDecl->location, true);
        if (tmplAmbig) {
            return false;
        }
        if (tmplCtorDecls.empty()) {
            return true;
        }
        return pickTemplateVarCtor(self, ctx, tmplCtorDecls, outConverted);
    }

    static bool applyPickedTemplateVarCtor(
        Sema& self, const TmplCtorPickCtx& ctx, compiler::parse::FunctionDecl* decl, bool& outConverted)
    {
        const std::string ctorKey = ctx.varDecl->richType.structName + "::__ctor";
        if (!self.checkMemberAccess(decl->ownerStruct, decl->access, ctx.varDecl->location, ctorKey)) {
            return false;
        }
        ctx.varDecl->resolvedDecl = decl;
        if (ctx.isDirect) {
            for (size_t ai = 0; (ai < ctx.args->size()) && (ai < decl->params.size()); ++ai) {
                if (!self.materializeOperandConversion(
                        ctx.varDecl->initValues[ai], decl->params[ai].richType, decl->isTemplateInstantiation)) {
                    return false;
                }
            }
        }
        if (!self.appendCtorDefaultArgs(ctx.varDecl->initValues, decl, ctx.args->size(), ctx.varDecl->location)) {
            return false;
        }
        outConverted = true;
        return true;
    }

    static bool pickTemplateVarCtor(Sema& self, const TmplCtorPickCtx& ctx,
        const std::vector<compiler::parse::FunctionDecl*>& decls, bool& outConverted)
    {
        std::vector<OverloadCandidate> cands;
        for (compiler::parse::FunctionDecl* tcd : decls) {
            if ((tcd == nullptr) || (tcd->params.size() < ctx.args->size())
                || (!ctx.isDirect && self.isExplicitConstructorOrOp(tcd))) {
                continue;
            }
            OverloadCandidate c;
            c.decl                    = tcd;
            c.isTemplateInstantiation = true;
            c.resolvedKey             = tcd->qualifiedName;
            for (size_t i = 0; i < ctx.args->size(); ++i) {
                c.icsList.push_back(self.buildICS(
                    (*ctx.args)[i], (*ctx.argTypes)[i], tcd->params[i].richType, true, ctx.isDirect, true));
            }
            cands.push_back(std::move(c));
        }
        bool cAmbig                  = false;
        const OverloadCandidate* win = self.resolveOverloadCandidates(cands, false, ctx.varDecl->location, cAmbig);
        if (cAmbig) {
            return false;
        }
        if ((win == nullptr) || (win->decl == nullptr)) {
            return true;
        }
        return applyPickedTemplateVarCtor(self, ctx, win->decl, outConverted);
    }

    static bool tryUserConvOnVarInit(Sema& self, compiler::parse::VarDeclStmt* varDecl, compiler::parse::Expr* srcExpr,
        const UserConvInitOpts& opts, bool& outConverted)
    {
        if ((srcExpr->richType.base != compiler::parse::BaseTypeKind::Struct) || srcExpr->richType.isPointer()) {
            return true;
        }
        const ImplicitConversionSequence convIcs
            = self.buildICS(srcExpr, srcExpr->richType, varDecl->richType, true, opts.allowExplicit, false);
        if (convIcs.isValid() && (convIcs.rank == ConversionRank::UserDefined) && (convIcs.userConvDecl != nullptr)
            && !convIcs.isUserConvCtor) {
            varDecl->initializer = wrapWithUserConvCall(self, srcExpr, convIcs.userConvDecl);
            if (opts.clearInitValues) {
                varDecl->initValues.clear();
            }
            outConverted = true;
        }
        return true;
    }

    static bool resolveCopyInitStructVar(Sema& self, compiler::parse::VarDeclStmt* varDecl)
    {
        // ISO/IEC 14882:2024 [over.match.copy]. A conversion can produce the destination directly.
        if (varDecl->initializer->richType.structName != varDecl->richType.structName) {
            bool converted = false;
            tryUserConvOnVarInit(self, varDecl, varDecl->initializer, UserConvInitOpts {}, converted);
            if (converted) {
                return true;
            }
        }
        const bool isElided = !varDecl->initializer->isLValue && !varDecl->initializer->richType.isReference
            && (varDecl->initializer->richType.base == compiler::parse::BaseTypeKind::Struct)
            && !varDecl->initializer->richType.isPointer()
            && (varDecl->initializer->richType.structName == varDecl->richType.structName);
        const std::string ctorKey = varDecl->richType.structName + "::__ctor";
        if (isElided || !self.overloads_.contains(ctorKey)) {
            return true;
        }
        compiler::parse::Type initArgT = varDecl->initializer->richType;
        initArgT.isRvalueRef           = !varDecl->initializer->isLValue;
        bool ambiguous                 = false;
        const Sema::FunctionSignature* ctorSig
            = self.resolveOverload(ctorKey, { initArgT }, false, varDecl->location, ambiguous);
        if (ambiguous) {
            return false;
        }
        if (ctorSig != nullptr) {
            if ((ctorSig->decl != nullptr) && self.isExplicitConstructorOrOp(ctorSig->decl)) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                return false;
            }
            if (!self.checkMemberAccess(
                    ctorSig->decl->ownerStruct, ctorSig->decl->access, varDecl->location, ctorKey)) {
                return false;
            }
            varDecl->resolvedDecl = ctorSig->decl;
            return self.appendCtorDefaultArgs(varDecl->initValues, ctorSig->decl, 1u, varDecl->location);
        }
        return fallbackCopyInitStructVar(self, varDecl, initArgT);
    }

    static bool fallbackCopyInitStructVar(
        Sema& self, compiler::parse::VarDeclStmt* varDecl, const compiler::parse::Type& initArgT)
    {
        if (varDecl->initializer->richType.structName == varDecl->richType.structName) {
            return true;
        }
        bool converted = false;
        const std::vector<compiler::parse::Expr*> args { varDecl->initializer };
        const std::vector<compiler::parse::Type> argTypes { initArgT };
        TmplCtorPickCtx ctx {};
        ctx.varDecl  = varDecl;
        ctx.args     = &args;
        ctx.argTypes = &argTypes;
        ctx.isDirect = false;
        if (!resolveTemplateVarCtor(self, ctx, converted)) {
            return false;
        }
        if (!converted) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
            return false;
        }
        return true;
    }

    /**
     * @brief Test whether a variable declaration pre-inserts a lambda name into the active scope.
     * @param varDecl Variable declaration statement to inspect.
     * @return True for named non-auto declarations initialised by a LambdaExpr.
     */
    static bool isLambdaVarPreInsertable(const compiler::parse::VarDeclStmt* varDecl)
    {
        return !varDecl->name.empty() && (varDecl->richType.base != compiler::parse::BaseTypeKind::Auto)
            && (dynamic_cast<const compiler::parse::LambdaExpr*>(varDecl->initializer) != nullptr);
    }

    static bool analyzeVarSingleInitializer(Sema& self, compiler::parse::VarDeclStmt* varDecl, VarDeclState& vst)
    {
        if (isLambdaVarPreInsertable(varDecl) && !self.scopes_.back().contains(varDecl->name)) {
            self.scopes_.back().emplace(varDecl->name, varDecl->richType);
            vst.preInsertedLambdaVar = true;
        }
        if (!vst.ctadAnalyzedInit && !self.analyzeExpr(varDecl->initializer)) {
            return false;
        }
        if ((varDecl->initializer->richType.base == compiler::parse::BaseTypeKind::Void)
            && !varDecl->initializer->richType.isPointer()) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
            return false;
        }
        const bool derivedOk = needsDerivedStructPtrCheck(varDecl->richType, varDecl->initializer->richType)
            && self.isDerivedFrom(varDecl->initializer->richType.structName, varDecl->richType.structName);
        if (!isCompatibleStructPtrInit(varDecl->richType, varDecl->initializer->richType, derivedOk)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
            return false;
        }
        if (!checkVarDerivedPtrAccess(self, varDecl)) {
            return false;
        }
        if (!resolveVarInitStructConv(self, varDecl)) {
            return false;
        }
        self.resolveOverloadedFunctionAddress(varDecl->initializer, varDecl->richType);
        return true;
    }

    static bool resolveVarInitStructConv(Sema& self, compiler::parse::VarDeclStmt* varDecl)
    {
        if ((varDecl->richType.base == compiler::parse::BaseTypeKind::Struct) && !varDecl->richType.isPointer()
            && !varDecl->richType.isReference) {
            return resolveCopyInitStructVar(self, varDecl);
        }
        if (!varDecl->richType.isPointer() && !varDecl->richType.isReference
            && (varDecl->initializer->richType.base == compiler::parse::BaseTypeKind::Struct)
            && !varDecl->initializer->richType.isPointer()) {
            bool converted = false;
            UserConvInitOpts opts {};
            tryUserConvOnVarInit(self, varDecl, varDecl->initializer, opts, converted);
            if (!converted) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                return false;
            }
        }
        return true;
    }
};

namespace detail {

bool analyzeCompoundStmt(Sema& self, compiler::parse::CompoundStmt* block, const compiler::parse::Type& expectedReturn,
    bool& outAlwaysReturns)
{
    return SemaAccess<SemaCoreStmt1LocalTag>::analyzeCompoundStmt(self, block, expectedReturn, outAlwaysReturns);
}

bool analyzeStaticAssertStmt(Sema& self, compiler::parse::StaticAssertDecl* sa)
{
    return SemaAccess<SemaCoreStmt1LocalTag>::analyzeStaticAssertStmt(self, sa);
}

bool analyzeVarSingleInitializer(Sema& self, compiler::parse::VarDeclStmt* varDecl, VarDeclState& vst)
{
    return SemaAccess<SemaCoreStmt1LocalTag>::analyzeVarSingleInitializer(self, varDecl, vst);
}

bool deduceAutoVarType(Sema& self, compiler::parse::VarDeclStmt* varDecl)
{
    return SemaAccess<SemaCoreStmt1LocalTag>::deduceAutoVarType(self, varDecl);
}

bool resolveTemplateVarCtor(Sema& self, const TmplCtorPickCtx& ctx, bool& outConverted)
{
    return SemaAccess<SemaCoreStmt1LocalTag>::resolveTemplateVarCtor(self, ctx, outConverted);
}

bool stmtHasDirectBreak(const compiler::parse::Stmt* root)
{
    return SemaAccess<SemaCoreStmt1LocalTag>::stmtHasDirectBreak(root);
}

bool tryUserConvOnVarInit(Sema& self, compiler::parse::VarDeclStmt* varDecl, compiler::parse::Expr* srcExpr,
    const UserConvInitOpts& opts, bool& outConverted)
{
    return SemaAccess<SemaCoreStmt1LocalTag>::tryUserConvOnVarInit(self, varDecl, srcExpr, opts, outConverted);
}

bool validateVarStructType(Sema& self, compiler::parse::VarDeclStmt* varDecl, VarDeclState& vst)
{
    return SemaAccess<SemaCoreStmt1LocalTag>::validateVarStructType(self, varDecl, vst);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
