/**
 * @file SemaCoreBinaryExpr1.cpp
 * @brief Binary operator semantic analysis helpers for expression analysis (part 1 of 2).
 */
#include "SemaCoreInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreBinaryExpr1LocalTag { };

template <> struct SemaAccess<SemaCoreBinaryExpr1LocalTag> {
    struct BinOpTmplDepthGuard {
        int& depth;
        explicit BinOpTmplDepthGuard(int& d)
            : depth(d)
        {
            ++depth;
        }
        BinOpTmplDepthGuard(const BinOpTmplDepthGuard&)            = delete;
        BinOpTmplDepthGuard& operator=(const BinOpTmplDepthGuard&) = delete;
        BinOpTmplDepthGuard(BinOpTmplDepthGuard&&)                 = delete;
        BinOpTmplDepthGuard& operator=(BinOpTmplDepthGuard&&)      = delete;
        ~BinOpTmplDepthGuard()
        {
            --depth;
        }
    };
    struct BinOpOverloadCtx {
        compiler::parse::BinaryExpr* binary { nullptr };
        const compiler::parse::Type* lhsT { nullptr };
        const compiler::parse::Type* rhsT { nullptr };
        const std::string* opName { nullptr };
        std::vector<OverloadCandidate> cands {};
        std::unordered_set<const compiler::parse::FunctionDecl*> seenDecls {};
    };

    static ImplicitConversionSequence buildMemberObjIcs(Sema& self, const BinOpOverloadCtx& ctx,
        const std::string& curClass, bool isConstRec, const compiler::parse::FunctionDecl* decl)
    {
        ImplicitConversionSequence objIcs;
        if (decl->refQualifier == compiler::parse::RefQualifier::None) {
            objIcs.isReferenceBinding = true;
            objIcs.addsConst          = (!isConstRec && decl->isConstMethod);
            if (ctx.lhsT->structName == curClass) {
                objIcs.rank        = ConversionRank::ExactMatch;
                objIcs.primaryKind = objIcs.addsConst ? ConversionKind::Qualification : ConversionKind::Identity;
            } else {
                objIcs.rank             = ConversionRank::StandardConversion;
                objIcs.primaryKind      = ConversionKind::DerivedToBase;
                objIcs.isDerivedToBase  = true;
                objIcs.inheritanceDepth = self.inheritanceDepth(ctx.lhsT->structName, curClass);
            }
            return objIcs;
        }
        compiler::parse::Type recType {};
        recType.base        = compiler::parse::BaseTypeKind::Struct;
        recType.structName  = curClass;
        recType.isReference = true;
        recType.isConst     = decl->isConstMethod;
        recType.isRvalueRef = (decl->refQualifier == compiler::parse::RefQualifier::RValue);
        return self.buildICS(ctx.binary->lhs, *ctx.lhsT, recType, true, false, decl->isTemplateInstantiation);
    }

    static void enqueueBinOpBases(const Sema& self, const std::string& curClass, std::vector<std::string>& classQueue,
        std::unordered_set<std::string>& visited)
    {
        const decltype((self.structs_).end()) sit = self.structs_.find(curClass);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return;
        }
        const compiler::parse::StructDecl* sd = sit->second;
        if (!sd->baseStructName.empty() && visited.insert(sd->baseStructName).second) {
            classQueue.push_back(sd->baseStructName);
        }
        for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
            if (!bs.baseName.empty() && visited.insert(bs.baseName).second) {
                classQueue.push_back(bs.baseName);
            }
        }
    }

    static void collectMemberBinaryCandidates(Sema& self, BinOpOverloadCtx& ctx)
    {
        if ((ctx.lhsT->base != compiler::parse::BaseTypeKind::Struct) || ctx.lhsT->isPointer()) {
            return;
        }
        const bool isConstRec = (ctx.binary->op < compiler::parse::BinaryOp::CompoundAdd)
            && (ctx.lhsT->isConst || ctx.lhsT->isPointeeConst);
        std::vector<std::string> classQueue { ctx.lhsT->structName };
        std::unordered_set<std::string> visited { ctx.lhsT->structName };
        for (size_t qi = 0; qi < classQueue.size(); ++qi) {
            const std::string& curClass = classQueue[qi];
            collectMemberBinaryCandsForClass(self, ctx, curClass, isConstRec);
            enqueueBinOpBases(self, curClass, classQueue, visited);
        }
    }

    static void collectMemberBinaryCandsForClass(
        Sema& self, BinOpOverloadCtx& ctx, const std::string& curClass, bool isConstRec)
    {
        const std::string memKey                     = curClass + "::" + *ctx.opName;
        const decltype((self.overloads_).end()) ovIt = self.overloads_.find(memKey);
        if (ovIt != self.overloads_.end()) {
            for (const Sema::FunctionSignature& sig : ovIt->second) {
                addOneMemberBinaryCand(self, ctx, curClass, memKey, isConstRec, sig.decl);
            }
        }
        tryInstantiateMemberBinaryTemplates(self, ctx, curClass, memKey, isConstRec);
    }

    static void addOneMemberBinaryCand(Sema& self, BinOpOverloadCtx& ctx, const std::string& curClass,
        const std::string& memKey, bool isConstRec, compiler::parse::FunctionDecl* decl)
    {
        if ((decl == nullptr) || !decl->isMemberMethod || decl->params.empty()) {
            return;
        }
        const bool explicitObject = decl->params.front().isExplicitObject;
        if ((decl->params.size() != (explicitObject ? 2u : 1u))
            || (!explicitObject && isConstRec && !decl->isConstMethod) || !ctx.seenDecls.insert(decl).second) {
            return;
        }
        ImplicitConversionSequence objIcs = explicitObject
            ? self.buildICS(
                  ctx.binary->lhs, *ctx.lhsT, decl->params.front().richType, true, false, decl->isTemplateInstantiation)
            : buildMemberObjIcs(self, ctx, curClass, isConstRec, decl);
        OverloadCandidate c;
        c.decl                    = decl;
        c.isTemplateInstantiation = decl->isTemplateInstantiation;
        c.resolvedKey             = decl->qualifiedName.empty() ? memKey : decl->qualifiedName;
        c.icsList.push_back(std::move(objIcs));
        c.icsList.push_back(self.buildICS(
            ctx.binary->rhs, *ctx.rhsT, decl->params.back().richType, true, false, c.isTemplateInstantiation));
        ctx.cands.push_back(std::move(c));
    }

    static void tryInstantiateMemberBinaryTemplates(
        Sema& self, BinOpOverloadCtx& ctx, const std::string& curClass, const std::string& memKey, bool isConstRec)
    {
        if (!hasMemberOpTemplate(self, memKey)) {
            return;
        }
        std::string lookupKey = memKey;
        std::vector<compiler::parse::FunctionDecl*> tmplDecls;
        bool tmplAmbig = false;
        std::vector<compiler::parse::Expr*> callArgs { ctx.binary->rhs };
        const size_t savedDiags = self.diagnostics_.snapshot();
        const bool resolved     = self.resolveFunctionTemplateCall(
            lookupKey, {}, callArgs, tmplDecls, tmplAmbig, ctx.binary->location, true);
        self.diagnostics_.restore(savedDiags);
        if (!resolved || tmplAmbig) {
            return;
        }
        for (compiler::parse::FunctionDecl* tfn : tmplDecls) {
            addOneMemberBinaryCand(self, ctx, curClass, memKey, isConstRec, tfn);
        }
    }

    static bool isClassOrEnumNonPtr(const compiler::parse::Type& t)
    {
        return !t.isPointer()
            && ((t.base == compiler::parse::BaseTypeKind::Struct) || (t.base == compiler::parse::BaseTypeKind::Enum));
    }

    static bool hasMatchingFreeBinOpTemplate(const Sema& self, const std::string& opName, const std::string& candKey)
    {
        for (const compiler::parse::TemplateDecl* td : self.templates_) {
            if ((td == nullptr) || (td->templatedFunction == nullptr)) {
                continue;
            }
            if ((td->name != opName) && (td->qualifiedName != candKey)) {
                continue;
            }
            if ((candKey.find("::") != std::string::npos) && (td->qualifiedName != candKey)) {
                continue;
            }
            if (td->templatedFunction->params.size() == 2u) {
                return true;
            }
        }
        return false;
    }

    static void instantiateFreeBinOpTemplates(Sema& self, const BinOpOverloadCtx& ctx,
        std::vector<compiler::parse::FunctionDecl*>& freeDecls,
        std::unordered_set<const compiler::parse::FunctionDecl*>& seenFree)
    {
        static thread_local int s_binOpTmplDepth = 0;
        if (s_binOpTmplDepth >= 8) {
            return;
        }
        BinOpTmplDepthGuard guard(s_binOpTmplDepth);
        std::unordered_set<std::string> assocNs;
        std::unordered_set<std::string> assocClasses;
        self.scopeGraph_.collectAssociatedNamespacesAndClasses({ *ctx.lhsT, *ctx.rhsT }, self.structs_,
            self.tu_ != nullptr ? self.tu_->typeSystem : nullptr, assocNs, assocClasses);
        std::vector<std::string> tmplKeys { *ctx.opName };
        std::unordered_set<std::string> seenKeys { *ctx.opName };
        for (const std::string& ns : assocNs) {
            const std::string k = ns + "::" + *ctx.opName;
            if (!ns.empty() && seenKeys.insert(k).second) {
                tmplKeys.push_back(k);
            }
        }
        for (const std::string& candKey : tmplKeys) {
            tryInstantiateOneBinOpTemplate(self, ctx, candKey, freeDecls, seenFree);
        }
    }

    static void tryInstantiateOneBinOpTemplate(Sema& self, const BinOpOverloadCtx& ctx, const std::string& candKey,
        std::vector<compiler::parse::FunctionDecl*>& freeDecls,
        std::unordered_set<const compiler::parse::FunctionDecl*>& seenFree)
    {
        if (!hasMatchingFreeBinOpTemplate(self, *ctx.opName, candKey)) {
            return;
        }
        std::string lookupKey = candKey;
        std::vector<compiler::parse::FunctionDecl*> tmplDecls;
        bool tmplAmbig = false;
        std::vector<compiler::parse::Expr*> callArgs { ctx.binary->lhs, ctx.binary->rhs };
        const size_t savedDiags = self.diagnostics_.snapshot();
        const bool resolvedTmpl = self.resolveFunctionTemplateCall(
            lookupKey, {}, callArgs, tmplDecls, tmplAmbig, ctx.binary->location, true);
        self.diagnostics_.restore(savedDiags);
        if (!resolvedTmpl) {
            return;
        }
        for (compiler::parse::FunctionDecl* tfn : tmplDecls) {
            if ((tfn != nullptr) && (tfn->params.size() == 2u) && seenFree.insert(tfn).second) {
                freeDecls.push_back(tfn);
            }
        }
    }

    static void collectFreeBinaryCandidates(Sema& self, BinOpOverloadCtx& ctx)
    {
        if ((*ctx.opName == "operator=") || (!isClassOrEnumNonPtr(*ctx.lhsT) && !isClassOrEnumNonPtr(*ctx.rhsT))) {
            return;
        }
        std::vector<compiler::parse::FunctionDecl*> freeDecls;
        self.scopeGraph_.collectUnqualifiedFunctions(*ctx.opName, self.activeNamespaces_, self.blockUsings_, freeDecls);
        self.scopeGraph_.collectADLFunctions(*ctx.opName, { *ctx.lhsT, *ctx.rhsT }, self.structs_,
            self.tu_ != nullptr ? self.tu_->typeSystem : nullptr, freeDecls);
        std::unordered_set<const compiler::parse::FunctionDecl*> seenFree;
        for (compiler::parse::FunctionDecl* fn : freeDecls) {
            if (fn != nullptr) {
                seenFree.insert(fn);
            }
        }
        instantiateFreeBinOpTemplates(self, ctx, freeDecls, seenFree);
        for (compiler::parse::FunctionDecl* fn : freeDecls) {
            if ((fn == nullptr) || (fn->params.size() != 2u) || !ctx.seenDecls.insert(fn).second) {
                continue;
            }
            OverloadCandidate c;
            c.decl                    = fn;
            c.isTemplateInstantiation = fn->isTemplateInstantiation;
            c.resolvedKey             = fn->qualifiedName.empty() ? *ctx.opName : fn->qualifiedName;
            c.icsList.push_back(self.buildICS(
                ctx.binary->lhs, *ctx.lhsT, fn->params[0].richType, true, false, c.isTemplateInstantiation));
            c.icsList.push_back(self.buildICS(
                ctx.binary->rhs, *ctx.rhsT, fn->params[1].richType, true, false, c.isTemplateInstantiation));
            ctx.cands.push_back(std::move(c));
        }
    }

    static bool materializeBinaryWinnerArgs(
        Sema& self, compiler::parse::BinaryExpr* binary, const compiler::parse::FunctionDecl* decl)
    {
        if (decl->isMemberMethod && (decl->params.size() == 1u)) {
            return self.materializeOperandConversion(
                binary->rhs, decl->params[0].richType, decl->isTemplateInstantiation);
        }
        if ((decl->params.size() >= 2u) && (!decl->isMemberMethod || decl->params.front().isExplicitObject)) {
            return self.materializeOperandConversion(
                       binary->lhs, decl->params[0].richType, decl->isTemplateInstantiation)
                && self.materializeOperandConversion(
                    binary->rhs, decl->params[1].richType, decl->isTemplateInstantiation);
        }
        return true;
    }

    static int tryBinaryOverload(Sema& self, compiler::parse::BinaryExpr* binary, const compiler::parse::Type& lhsT,
        const compiler::parse::Type& rhsT, const std::string& opName)
    {
        BinOpOverloadCtx ctx {};
        ctx.binary = binary;
        ctx.lhsT   = &lhsT;
        ctx.rhsT   = &rhsT;
        ctx.opName = &opName;
        collectMemberBinaryCandidates(self, ctx);
        collectFreeBinaryCandidates(self, ctx);
        if (ctx.cands.empty()) {
            return 0;
        }
        bool ambiguous               = false;
        const OverloadCandidate* win = self.resolveOverloadCandidates(ctx.cands, false, binary->location, ambiguous);
        if (ambiguous) {
            return -1;
        }
        if ((win == nullptr) || (win->decl == nullptr)) {
            return 0;
        }
        if (!materializeBinaryWinnerArgs(self, binary, win->decl)) {
            return -1;
        }
        binary->resolvedDecl = win->decl;
        binary->richType     = win->decl->returnRichType;
        binary->inferredType = win->decl->returnRichType.toTypeKind();
        binary->isLValue     = win->decl->returnRichType.isReference && !win->decl->returnRichType.isRvalueRef;
        return 1;
    }

    static bool analyzeCommaBinary(Sema& self, compiler::parse::BinaryExpr* binary)
    {
        if (!self.analyzeExpr(binary->lhs) || !self.analyzeExpr(binary->rhs)) {
            return false;
        }
        if ((binary->lhs->richType.base == compiler::parse::BaseTypeKind::Struct)
            && !binary->lhs->richType.isPointer()) {
            const int ov = tryBinaryOverload(self, binary, binary->lhs->richType, binary->rhs->richType, "operator,");
            if (ov < 0) {
                return false;
            }
            if (ov > 0) {
                return true;
            }
        }
        binary->richType     = binary->rhs->richType;
        binary->inferredType = binary->richType.toTypeKind();
        binary->isLValue     = binary->rhs->isLValue;
        return true;
    }

    static bool isValidMemberPtrAccess(const Sema& self, compiler::parse::BinaryOp op,
        const compiler::parse::Type& lhsT, const compiler::parse::Type& rhsT)
    {
        if ((rhsT.base != compiler::parse::BaseTypeKind::MemberPointer)
            || (lhsT.base != compiler::parse::BaseTypeKind::Struct)) {
            return false;
        }
        const bool okLhs = ((op == compiler::parse::BinaryOp::DotStar) && !lhsT.isPointer())
            || ((op == compiler::parse::BinaryOp::ArrowStar) && (lhsT.pointerDepth == 1));
        return okLhs
            && (rhsT.structName.empty() || (lhsT.structName == rhsT.structName)
                || self.isDerivedFrom(lhsT.structName, rhsT.structName));
    }

    static compiler::parse::Type extractMemberPtrFieldType(const Sema& self, const compiler::parse::Type& rhsT)
    {
        if ((self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr) && rhsT.canonicalType.isValid()
            && self.tu_->typeSystem->isMemberPointer(rhsT.canonicalType)) {
            return self.tu_->typeSystem->toLegacyType(self.tu_->typeSystem->nodeOf(rhsT.canonicalType.id).memberType);
        }
        return compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int64);
    }

    static bool analyzeMemberPtrBinary(Sema& self, compiler::parse::BinaryExpr* binary)
    {
        if (!self.analyzeExpr(binary->lhs) || !self.analyzeExpr(binary->rhs)) {
            return false;
        }
        const compiler::parse::Type& lhsT = binary->lhs->richType;
        const compiler::parse::Type& rhsT = binary->rhs->richType;
        if (isValidMemberPtrAccess(self, binary->op, lhsT, rhsT)) {
            const compiler::parse::Type fieldT = extractMemberPtrFieldType(self, rhsT);
            binary->richType                   = fieldT;
            binary->inferredType               = fieldT.toTypeKind();
            binary->isLValue                   = true;
            return true;
        }
        if ((binary->op == compiler::parse::BinaryOp::ArrowStar) && (lhsT.base == compiler::parse::BaseTypeKind::Struct)
            && !lhsT.isPointer()) {
            const int ov = tryBinaryOverload(self, binary, lhsT, rhsT, "operator->*");
            if (ov < 0) {
                return false;
            }
            if (ov > 0) {
                return true;
            }
        }
        self.diagnostics_.emitError(
            compiler::diag::DiagnosticId::TypeMismatch, binary->location, "pointer-to-member operand");
        return false;
    }

    static bool checkAssignLhsValid(Sema& self, compiler::parse::BinaryExpr* binary)
    {
        if (!self.analyzeExpr(binary->lhs)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, binary->location, "assignment");
            return false;
        }
        const bool lhsProxy = !binary->lhs->isLValue
            && (binary->lhs->richType.base == compiler::parse::BaseTypeKind::Struct)
            && !binary->lhs->richType.isPointer()
            && ((binary->op >= compiler::parse::BinaryOp::CompoundAdd)
                || self.overloads_.contains(binary->lhs->richType.structName + "::operator=")
                || hasMemberOpTemplateInHierarchy(self, binary->lhs->richType.structName, "operator="));
        if (!binary->lhs->isLValue && !lhsProxy) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, binary->location, "assignment");
            return false;
        }
        if (!self.analyzeExpr(binary->rhs)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, binary->location, "assignment");
            return false;
        }
        return true;
    }

    static bool hasMemberOpTemplate(const Sema& self, const std::string& memKey)
    {
        for (const compiler::parse::TemplateDecl* td : self.templates_) {
            if ((td != nullptr) && (td->templatedFunction != nullptr) && (td->qualifiedName == memKey)) {
                return true;
            }
        }
        return false;
    }

    static bool hasMemberOpTemplateInHierarchy(
        const Sema& self, const std::string& structName, const std::string& opName)
    {
        std::vector<std::string> classQueue { structName };
        std::unordered_set<std::string> visited { structName };
        for (size_t qi = 0u; qi < classQueue.size(); ++qi) {
            if (hasMemberOpTemplate(self, classQueue[qi] + "::" + opName)) {
                return true;
            }
            enqueueBinOpBases(self, classQueue[qi], classQueue, visited);
        }
        return false;
    }

    static bool tryAssignStructOverload(Sema& self, compiler::parse::BinaryExpr* binary, bool& outHandled)
    {
        outHandled = false;
        if (binary->lhs->richType.isPointer()) {
            return true;
        }
        const bool isCompound = (binary->op >= compiler::parse::BinaryOp::CompoundAdd);
        const bool isStruct   = (binary->lhs->richType.base == compiler::parse::BaseTypeKind::Struct);
        const bool isEnum     = (binary->lhs->richType.base == compiler::parse::BaseTypeKind::Enum);
        if (!isStruct && !(isCompound && isEnum)) {
            return true;
        }
        const std::string opName = binaryOpToOperatorName(binary->op);
        const std::string memKey = binary->lhs->richType.structName + "::" + opName;
        if (opName.empty()
            || (!isCompound && !self.overloads_.contains(memKey)
                && !hasMemberOpTemplateInHierarchy(self, binary->lhs->richType.structName, opName))) {
            return true;
        }
        compiler::parse::Type rhsArgT = binary->rhs->richType;
        rhsArgT.isRvalueRef           = !binary->rhs->isLValue;
        const int ov                  = tryBinaryOverload(self, binary, binary->lhs->richType, rhsArgT, opName);
        if (ov != 0) {
            outHandled = true;
            return ov > 0;
        }
        return true;
    }
};

namespace detail {

bool analyzeCommaBinary(Sema& self, compiler::parse::BinaryExpr* binary)
{
    return SemaAccess<SemaCoreBinaryExpr1LocalTag>::analyzeCommaBinary(self, binary);
}

bool analyzeMemberPtrBinary(Sema& self, compiler::parse::BinaryExpr* binary)
{
    return SemaAccess<SemaCoreBinaryExpr1LocalTag>::analyzeMemberPtrBinary(self, binary);
}

bool checkAssignLhsValid(Sema& self, compiler::parse::BinaryExpr* binary)
{
    return SemaAccess<SemaCoreBinaryExpr1LocalTag>::checkAssignLhsValid(self, binary);
}

bool isClassOrEnumNonPtr(const compiler::parse::Type& t)
{
    return SemaAccess<SemaCoreBinaryExpr1LocalTag>::isClassOrEnumNonPtr(t);
}

bool tryAssignStructOverload(Sema& self, compiler::parse::BinaryExpr* binary, bool& outHandled)
{
    return SemaAccess<SemaCoreBinaryExpr1LocalTag>::tryAssignStructOverload(self, binary, outHandled);
}

int tryBinaryOverload(Sema& self, compiler::parse::BinaryExpr* binary, const compiler::parse::Type& lhsT,
    const compiler::parse::Type& rhsT, const std::string& opName)
{
    return SemaAccess<SemaCoreBinaryExpr1LocalTag>::tryBinaryOverload(self, binary, lhsT, rhsT, opName);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
