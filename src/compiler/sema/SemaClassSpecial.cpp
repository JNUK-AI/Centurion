/**
 * @file SemaClassSpecial.cpp
 * @brief Special member flags, deleted-ness checks, inherited constructors, and defaulted member validation.
 */
#include "SemaClassInternal.hpp"

#include <algorithm>
#include <memory>

namespace compiler::sema {

namespace {
struct SemaClassSpecialTag { };

/**
 * @brief Check whether a struct's own field satisfies a deleted-flag predicate for a special member.
 * @param bsd Base or member struct declaration.
 * @param kind Special member kind.
 * @return True when the special member is deleted directly on bsd.
 */
bool hasDeletedSpecialFlag(const compiler::parse::StructDecl* bsd, SpecialMemberKind kind)
{
    switch (kind) {
    case SpecialMemberKind::DefaultCtor:
        return bsd->defaultCtorDeleted;
    case SpecialMemberKind::CopyCtor:
        return bsd->copyCtorDeleted;
    case SpecialMemberKind::MoveCtor:
        return bsd->moveCtorDeleted && bsd->copyCtorDeleted;
    case SpecialMemberKind::CopyAssign:
        return bsd->copyAssignDeleted;
    case SpecialMemberKind::MoveAssign:
        return bsd->moveAssignDeleted && bsd->copyAssignDeleted;
    case SpecialMemberKind::Destructor:
        return (bsd->destructor != nullptr)
            && (bsd->destructor->isDeleted || (bsd->destructor->access == compiler::parse::AccessSpecifier::Private));
    default:
        return false;
    }
}

/**
 * @brief Match a copy or move constructor/assignment parameter direction against wantMove.
 */
bool matchesCopyMoveDirection(bool matched, bool isMove, bool wantMove)
{
    return matched && (isMove == wantMove);
}

/**
 * @brief Check whether a private method on bsd matches the queried special member kind.
 * @param bm Candidate private method on bsd.
 * @param ownerName Qualified name of bsd.
 * @param kind Special member kind.
 * @return True when bm blocks implicit generation.
 */
bool isPrivateMatchingSpecial(
    const compiler::parse::FunctionDecl* bm, const std::string& ownerName, SpecialMemberKind kind)
{
    bool isMv = false;
    switch (kind) {
    case SpecialMemberKind::DefaultCtor:
        return bm->isConstructor && bm->params.empty();
    case SpecialMemberKind::CopyCtor:
    case SpecialMemberKind::MoveCtor:
        return bm->isConstructor
            && matchesCopyMoveDirection(
                isCopyOrMoveCtor(bm, ownerName, isMv), isMv, kind == SpecialMemberKind::MoveCtor);
    case SpecialMemberKind::CopyAssign:
    case SpecialMemberKind::MoveAssign:
        return (bm->name == "operator=")
            && matchesCopyMoveDirection(
                isCopyOrMoveAssign(bm, ownerName, isMv), isMv, kind == SpecialMemberKind::MoveAssign);
    case SpecialMemberKind::Destructor:
        return false;
    default:
        return false;
    }
}

/**
 * @brief Check whether a base or member struct has a deleted or private special member.
 * @param bsd Target struct declaration.
 * @param kind Special member kind.
 * @return True when the special member is unavailable.
 */
bool hasDeletedOrPrivateSpecial(const compiler::parse::StructDecl* bsd, SpecialMemberKind kind)
{
    if (bsd == nullptr) {
        return false;
    }
    if (hasDeletedSpecialFlag(bsd, kind)) {
        return true;
    }
    for (const compiler::parse::FunctionDecl* bm : bsd->methods) {
        if ((bm == nullptr) || (bm->access != compiler::parse::AccessSpecifier::Private)) {
            continue;
        }
        if (isPrivateMatchingSpecial(bm, bsd->qualifiedName, kind)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Check whether any copy-special-member flag marks fsd non-trivial.
 * @param fsd Target struct declaration.
 * @return True when any copy special member is user-declared or deleted.
 */
bool hasNonTrivialCopyFlag(const compiler::parse::StructDecl* fsd)
{
    return fsd->hasUserDeclaredCopyCtor || fsd->hasUserDeclaredCopyAssign || fsd->copyCtorDeleted;
}

/**
 * @brief Check whether any move-special-member flag marks fsd non-trivial.
 */
bool hasNonTrivialMoveFlag(const compiler::parse::StructDecl* fsd)
{
    return fsd->hasUserDeclaredMoveCtor || fsd->hasUserDeclaredMoveAssign || fsd->moveCtorDeleted;
}

/**
 * @brief Test whether a class is non-trivial for the selected special-member flags.
 * @param fsd Target struct declaration.
 * @param checks Flags indicating which special members to test.
 * @return True when any selected special member is non-trivial.
 */
bool isStructNonTrivial(const compiler::parse::StructDecl* fsd, const SpecialMemberChecks& checks)
{
    if (fsd == nullptr) {
        return false;
    }
    if (checks.checkDefault && (fsd->hasUserDeclaredCtor || fsd->defaultCtorDeleted)) {
        return true;
    }
    if (checks.checkCopy && hasNonTrivialCopyFlag(fsd)) {
        return true;
    }
    if (checks.checkMove && hasNonTrivialMoveFlag(fsd)) {
        return true;
    }
    return checks.checkDtor && fsd->hasUserDeclaredDtor;
}

/**
 * @brief Update hasUserDeclared* flags on sd from a single declared method.
 * @param sd Target struct declaration.
 * @param m Candidate member declaration.
 */
void recordUserDeclaredSpecial(compiler::parse::StructDecl* sd, const compiler::parse::FunctionDecl* m)
{
    bool isMove = false;
    if (m->isConstructor) {
        sd->hasUserDeclaredCtor = true;
        if (isCopyOrMoveCtor(m, sd->qualifiedName, isMove)) {
            if (isMove) {
                sd->hasUserDeclaredMoveCtor = true;
            } else {
                sd->hasUserDeclaredCopyCtor = true;
            }
        }
    } else if ((m->name == "operator=") && isCopyOrMoveAssign(m, sd->qualifiedName, isMove)) {
        if (isMove) {
            sd->hasUserDeclaredMoveAssign = true;
        } else {
            sd->hasUserDeclaredCopyAssign = true;
        }
    } else {
        // Non-special member functions do not affect special-member flags.
    }
}

/**
 * @brief Update deleted flags on sd for explicitly deleted copy or move operations.
 * @param sd Target struct declaration.
 * @param m Candidate deleted member declaration.
 */
void recordExplicitDeletedSpecial(compiler::parse::StructDecl* sd, const compiler::parse::FunctionDecl* m)
{
    bool isMove = false;
    if (m->isConstructor && isCopyOrMoveCtor(m, sd->qualifiedName, isMove)) {
        if (isMove) {
            sd->moveCtorDeleted = true;
        } else {
            sd->copyCtorDeleted = true;
        }
    } else if ((m->name == "operator=") && isCopyOrMoveAssign(m, sd->qualifiedName, isMove)) {
        if (isMove) {
            sd->moveAssignDeleted = true;
        } else {
            sd->copyAssignDeleted = true;
        }
    } else {
        // Other deleted methods do not mark copy or move special members deleted.
    }
}

/**
 * @brief Return true when a class already declares a constructor matching params.
 * @param sd Derived class declaration.
 * @param params Parameter list to check.
 * @return True if an identical constructor signature exists.
 */
bool hasMatchingConstructor(
    const compiler::parse::StructDecl* sd, const std::vector<compiler::parse::ParamDecl>& params)
{
    for (const compiler::parse::FunctionDecl* dm : sd->methods) {
        if ((dm != nullptr) && dm->isConstructor && classParamsMatch(dm->params, params)) {
            return true;
        }
    }
    return false;
}
} // namespace

/// @cond INTERNAL
/**
 * @brief Test if a constructor signature represents a copy or move constructor of ownerStruct.
 * @param ctor Candidate constructor declaration.
 * @param ownerStruct Owning class qualified name.
 * @param outIsMove Output flag set true for move constructors, false for copy constructors.
 * @return True when ctor takes a reference to ownerStruct as its sole required parameter.
 */
bool isCopyOrMoveCtor(const compiler::parse::FunctionDecl* ctor, const std::string& ownerStruct, bool& outIsMove)
{
    if ((ctor == nullptr) || !ctor->isConstructor || ctor->params.empty()) {
        return false;
    }
    for (size_t i = 1u; i < ctor->params.size(); ++i) {
        if (ctor->params[i].defaultValue == nullptr) {
            return false;
        }
    }
    const compiler::parse::Type& p0 = ctor->params[0].richType;
    if (!p0.isReference || p0.isPointer() || (p0.base != compiler::parse::BaseTypeKind::Struct)) {
        return false;
    }
    if ((p0.structName != ownerStruct) && (leafName(p0.structName) != leafName(ownerStruct))) {
        return false;
    }
    outIsMove = p0.isRvalueRef;
    return true;
}

/**
 * @brief Test if a member operator= takes a copy or move parameter of ownerStruct.
 * @param method Candidate member operator=.
 * @param ownerStruct Owning class qualified name.
 * @param outIsMove Output flag set true for move assignment, false for copy assignment.
 * @return True when method is a copy or move assignment operator.
 */
bool isCopyOrMoveAssign(const compiler::parse::FunctionDecl* method, const std::string& ownerStruct, bool& outIsMove)
{
    if ((method == nullptr) || (method->name != "operator=") || method->params.empty()) {
        return false;
    }
    if (method->params.size() != (method->params.front().isExplicitObject ? 2u : 1u)) {
        return false;
    }
    const compiler::parse::Type& p0 = method->params.back().richType;
    if (p0.isPointer() || (p0.base != compiler::parse::BaseTypeKind::Struct)) {
        return false;
    }
    if ((p0.structName != ownerStruct) && (leafName(p0.structName) != leafName(ownerStruct))) {
        return false;
    }
    outIsMove = p0.isReference && p0.isRvalueRef;
    return true;
}

/**
 * @brief Test if a member struct's name matches a derived or enclosing qualified name.
 * @param qual Qualified lookup prefix.
 * @param sd Enclosing struct declaration.
 * @return True when qual names sd directly.
 */
bool matchesStructName(const std::string& qual, const compiler::parse::StructDecl* sd)
{
    return (qual == sd->qualifiedName) || (qual == sd->name) || (qual == leafName(sd->qualifiedName));
}

template <typename Tag> struct SemaAccess;

template <> struct SemaAccess<SemaClassSpecialTag> {
    /**
     * @brief Compute user-declared and implicitly deleted special-member flags on sd.
     */
    static void updateSpecialMemberFlags(compiler::parse::StructDecl* sd)
    {
        sd->hasUserDeclaredDtor
            = (sd->destructor != nullptr) && (sd->destructor->body != nullptr) && !sd->destructor->isDeleted;
        for (const compiler::parse::FunctionDecl* m : sd->methods) {
            if (m != nullptr) {
                recordUserDeclaredSpecial(sd, m);
            }
        }
        // [ISO/IEC 14882:2024 §11.4.5.3] User-declared move operations implicitly delete copy operations.
        sd->defaultCtorDeleted = sd->hasUserDeclaredCtor;
        for (const compiler::parse::FunctionDecl* m : sd->methods) {
            if ((m != nullptr) && m->isConstructor && m->params.empty()) {
                sd->defaultCtorDeleted = m->isDeleted;
                break;
            }
        }
        const bool hasMove    = sd->hasUserDeclaredMoveCtor || sd->hasUserDeclaredMoveAssign;
        const bool blocksMove = sd->hasUserDeclaredCopyCtor || sd->hasUserDeclaredCopyAssign || sd->hasUserDeclaredDtor;
        sd->copyCtorDeleted   = hasMove && !sd->hasUserDeclaredCopyCtor;
        sd->copyAssignDeleted = hasMove && !sd->hasUserDeclaredCopyAssign;
        sd->moveCtorDeleted   = blocksMove;
        sd->moveAssignDeleted = blocksMove;
        for (const compiler::parse::FunctionDecl* m : sd->methods) {
            if ((m != nullptr) && m->isDeleted) {
                recordExplicitDeletedSpecial(sd, m);
            }
        }
    }

    /**
     * @brief Resolve a member using-declaration base class name.
     */
    static std::string resolveUsingBaseStruct(Sema& self, const compiler::parse::UsingDecl* mud)
    {
        const std::string rawBase = joinScopes(mud->scopes);
        std::string sgBase;
        if (self.scopeGraph_.resolveTypeName(rawBase, mud->enclosingNamespaces, {}, sgBase)
            && self.structs_.contains(sgBase)) {
            return self.structs_.at(sgBase)->qualifiedName;
        }
        const decltype((self.structs_).end()) rbit = self.structs_.find(rawBase);
        if ((rbit != self.structs_.end()) && (rbit->second != nullptr)) {
            return rbit->second->qualifiedName;
        }
        return "";
    }

    /**
     * @brief Synthesize one forwarding constructor inherited via `using Base::Base;`.
     */
    static void synthesizeOneInheritedCtor(Sema& self, compiler::parse::StructDecl* sd,
        const compiler::parse::UsingDecl* mud, const std::string& targetBase, const Sema::FunctionSignature& baseSig)
    {
        auto inhOwned                      = std::make_unique<compiler::parse::FunctionDecl>();
        compiler::parse::FunctionDecl* inh = inhOwned.get();
        inh->location                      = mud->location;
        inh->name                          = sd->name;
        inh->qualifiedName                 = sd->qualifiedName + "::" + sd->name;
        inh->returnRichType                = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
        inh->returnType                    = compiler::parse::TypeKind::Void;
        inh->isConstructor                 = true;
        inh->isMemberMethod                = true;
        inh->isConstexpr                   = baseSig.decl->isConstexpr;
        inh->isConsteval                   = baseSig.decl->isConsteval;
        inh->access                        = baseSig.decl->access;
        inh->ownerStruct                   = sd->qualifiedName;
        inh->scopeNamespaces = sd->methods.empty() ? mud->enclosingNamespaces : sd->methods[0]->scopeNamespaces;
        inh->params          = baseSig.decl->params;
        attachInheritedBaseInit(self, mud, targetBase, inh);
        auto bodyOwned      = std::make_unique<compiler::parse::CompoundStmt>();
        bodyOwned->location = mud->location;
        inh->body           = bodyOwned.get();
        registerInheritedCtor(self, sd, inh, baseSig.paramTypes);
        self.tu_->synthesizedNodes.push_back(std::move(bodyOwned));
        self.tu_->synthesizedNodes.push_back(std::move(inhOwned));
    }

    /**
     * @brief Attach forwarded base-constructor member initializer arguments to an inherited constructor.
     */
    static void attachInheritedBaseInit(Sema& self, const compiler::parse::UsingDecl* mud,
        const std::string& targetBase, compiler::parse::FunctionDecl* inh)
    {
        compiler::parse::MemberInit baseInit;
        baseInit.memberName = targetBase;
        for (size_t pi = 0u; pi < inh->params.size(); ++pi) {
            if (inh->params[pi].name.empty()) {
                inh->params[pi].name = "__inh_p" + std::to_string(pi);
            }
            auto argOwned      = std::make_unique<compiler::parse::DeclRefExpr>();
            argOwned->location = mud->location;
            argOwned->name     = inh->params[pi].name;
            baseInit.args.push_back(argOwned.get());
            self.tu_->synthesizedNodes.push_back(std::move(argOwned));
        }
        if (!baseInit.args.empty()) {
            baseInit.value = baseInit.args[0];
        }
        inh->memberInits.push_back(std::move(baseInit));
    }

    /**
     * @brief Register a synthesized inherited constructor on sd and Sema overload tables.
     */
    static void registerInheritedCtor(Sema& self, compiler::parse::StructDecl* sd, compiler::parse::FunctionDecl* inh,
        const std::vector<compiler::parse::Type>& paramTypes)
    {
        sd->methods.push_back(inh);
        Sema::FunctionSignature sig {};
        sig.returnType     = inh->returnRichType;
        sig.paramTypes     = paramTypes;
        sig.linkage        = inh->linkage;
        sig.hasBody        = true;
        sig.isConstexpr    = inh->isConstexpr || inh->isConsteval;
        sig.isMemberMethod = true;
        sig.ownerStruct    = sd->qualifiedName;
        sig.decl           = inh;
        sig.isConstMethod  = false;
        self.overloads_[inh->qualifiedName].push_back(sig);
        self.overloads_[sd->qualifiedName + "::__ctor"].push_back(sig);
        self.functions_[inh->qualifiedName + "#" + std::to_string(sig.paramTypes.size())] = std::move(sig);
    }

    /**
     * @brief Synthesize forwarding constructors imported by `using Base::Base;`.
     */
    static void synthesizeInheritedConstructors(Sema& self, compiler::parse::StructDecl* sd)
    {
        for (const compiler::parse::UsingDecl* mud : sd->memberUsings) {
            if ((mud == nullptr) || mud->isDirective || mud->scopes.empty()) {
                continue;
            }
            const std::string targetBase              = resolveUsingBaseStruct(self, mud);
            const decltype((self.structs_).end()) bit = self.structs_.find(targetBase);
            if ((bit == self.structs_.end()) || (bit->second == nullptr) || (mud->name != bit->second->name)) {
                continue;
            }
            const decltype((self.overloads_).end()) ovIt = self.overloads_.find(targetBase + "::__ctor");
            if (ovIt == self.overloads_.end()) {
                continue;
            }
            for (const Sema::FunctionSignature& baseSig : ovIt->second) {
                bool isMove = false;
                if ((baseSig.decl == nullptr)
                    || (isCopyOrMoveCtor(baseSig.decl, targetBase, isMove) && (baseSig.decl->params.size() == 1u))
                    || hasMatchingConstructor(sd, baseSig.decl->params)) {
                    continue;
                }
                synthesizeOneInheritedCtor(self, sd, mud, targetBase, baseSig);
            }
        }
    }

    /**
     * @brief Check whether any base class of sd has a deleted or private special member of kind.
     */
    static bool anyBaseLacksSpecial(const Sema& self, const compiler::parse::StructDecl* sd, SpecialMemberKind kind)
    {
        for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
            const decltype((self.structs_).end()) bit = self.structs_.find(bs.baseName);
            const compiler::parse::StructDecl* bsd    = (bit != self.structs_.end()) ? bit->second : nullptr;
            if (hasDeletedOrPrivateSpecial(bsd, kind)) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Check whether an out-of-line defaulted default constructor is implicitly deleted.
     */
    static bool wouldDeleteDefaultCtor(const Sema& self, const compiler::parse::StructDecl* sd)
    {
        if (anyBaseLacksSpecial(self, sd, SpecialMemberKind::DefaultCtor)) {
            return true;
        }
        const SpecialMemberChecks checks { false, false, false, true };
        for (const compiler::parse::StructField& f : sd->fields) {
            if (f.defaultInit != nullptr) {
                continue;
            }
            if (f.type.isReference || (f.type.isConst && (f.type.base != compiler::parse::BaseTypeKind::Struct))) {
                return true;
            }
            if ((f.type.base == compiler::parse::BaseTypeKind::Struct) && !f.type.isPointer()) {
                const decltype((self.structs_).end()) fit = self.structs_.find(f.type.structName);
                if ((fit != self.structs_.end())
                    && (hasDeletedOrPrivateSpecial(fit->second, SpecialMemberKind::DefaultCtor)
                        || (sd->isUnion && isStructNonTrivial(fit->second, checks)))) {
                    return true;
                }
            }
        }
        return false;
    }

    /**
     * @brief Check whether an out-of-line defaulted copy or move constructor is implicitly deleted.
     */
    static bool wouldDeleteCopyOrMoveCtor(const Sema& self, const compiler::parse::StructDecl* sd, bool isMove)
    {
        const SpecialMemberKind kind = isMove ? SpecialMemberKind::MoveCtor : SpecialMemberKind::CopyCtor;
        if (anyBaseLacksSpecial(self, sd, kind)) {
            return true;
        }
        const SpecialMemberChecks checks { true, true, true, false };
        for (const compiler::parse::StructField& f : sd->fields) {
            if (f.type.isVolatile || (!isMove && f.type.isRvalueRef)) {
                return true;
            }
            if ((f.type.base != compiler::parse::BaseTypeKind::Struct) || f.type.isPointer() || f.type.isReference) {
                continue;
            }
            const decltype((self.structs_).end()) fit = self.structs_.find(f.type.structName);
            if (fit == self.structs_.end()) {
                continue;
            }
            const bool copyBlocked = hasDeletedOrPrivateSpecial(fit->second, SpecialMemberKind::CopyCtor);
            const bool moveBlocked = isMove
                && ((f.type.isConst && copyBlocked)
                    || hasDeletedOrPrivateSpecial(fit->second, SpecialMemberKind::MoveCtor));
            if ((isMove ? moveBlocked : copyBlocked) || (sd->isUnion && isStructNonTrivial(fit->second, checks))) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Check whether an out-of-line defaulted copy or move assignment operator is implicitly deleted.
     */
    static bool wouldDeleteCopyOrMoveAssign(const Sema& self, const compiler::parse::StructDecl* sd, bool isMove)
    {
        const SpecialMemberKind kind = isMove ? SpecialMemberKind::MoveAssign : SpecialMemberKind::CopyAssign;
        if (anyBaseLacksSpecial(self, sd, kind)) {
            return true;
        }
        const SpecialMemberChecks checks { true, true, true, false };
        for (const compiler::parse::StructField& f : sd->fields) {
            if (f.type.isConst || f.type.isVolatile || f.type.isReference) {
                return true;
            }
            if ((f.type.base != compiler::parse::BaseTypeKind::Struct) || f.type.isPointer()) {
                continue;
            }
            const decltype((self.structs_).end()) fit = self.structs_.find(f.type.structName);
            if ((fit != self.structs_.end())
                && (hasDeletedOrPrivateSpecial(fit->second, kind)
                    || (sd->isUnion && isStructNonTrivial(fit->second, checks)))) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Check whether an out-of-line defaulted destructor is implicitly deleted.
     */
    static bool wouldDeleteDtor(const Sema& self, const compiler::parse::StructDecl* sd)
    {
        if (anyBaseLacksSpecial(self, sd, SpecialMemberKind::Destructor)) {
            return true;
        }
        const SpecialMemberChecks checks { true, false, false, false };
        for (const compiler::parse::StructField& f : sd->fields) {
            if ((f.type.base != compiler::parse::BaseTypeKind::Struct) || f.type.isPointer() || f.type.isReference) {
                continue;
            }
            const decltype((self.structs_).end()) fit = self.structs_.find(f.type.structName);
            if ((fit != self.structs_.end())
                && (hasDeletedOrPrivateSpecial(fit->second, SpecialMemberKind::Destructor)
                    || (sd->isUnion && isStructNonTrivial(fit->second, checks)))) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Diagnose out-of-line defaulted special members that are implicitly deleted.
     */
    static void checkOutOfLineDefaultedMembers(const Sema& self, const compiler::parse::StructDecl* sd)
    {
        // [ISO/IEC 14882:2024 §9.5.2/1] Diagnose out-of-line defaulted special members that are implicitly deleted.
        for (const compiler::parse::FunctionDecl* m : sd->methods) {
            if ((m == nullptr) || !m->isOutOfLineDefaulted) {
                continue;
            }
            bool wouldDelete = false;
            bool isMove      = false;
            if (m->isConstructor && m->params.empty()) {
                wouldDelete = wouldDeleteDefaultCtor(self, sd);
            } else if (m->isConstructor && isCopyOrMoveCtor(m, sd->qualifiedName, isMove)) {
                wouldDelete = wouldDeleteCopyOrMoveCtor(self, sd, isMove);
            } else if ((m->name == "operator=") && isCopyOrMoveAssign(m, sd->qualifiedName, isMove)) {
                wouldDelete = wouldDeleteCopyOrMoveAssign(self, sd, isMove);
            } else if (m->isDestructor) {
                wouldDelete = wouldDeleteDtor(self, sd);
            } else {
                // Non-special defaulted methods are not handled here.
            }
            if (wouldDelete) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::DeletedFunctionCall, m->location, m->qualifiedName);
            }
        }
    }
};
/// @endcond

void Sema::declareImplicitSpecialMembers(compiler::parse::StructDecl* sd)
{
    if (sd == nullptr) {
        return;
    }
    SemaAccess<SemaClassSpecialTag>::updateSpecialMemberFlags(sd);
    if (tu_ == nullptr) {
        return;
    }
    SemaAccess<SemaClassSpecialTag>::synthesizeInheritedConstructors(*this, sd);
    SemaAccess<SemaClassSpecialTag>::checkOutOfLineDefaultedMembers(*this, sd);
}

} // namespace compiler::sema
