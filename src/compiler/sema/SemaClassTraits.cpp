/**
 * @file SemaClassTraits.cpp
 * @brief Record property, triviality, unique representation, layout compatibility, and inheritance type traits.
 */
#include "SemaClassInternal.hpp"

#include <algorithm>
#include <queue>
#include <unordered_set>
#include <utility>

namespace compiler::sema {

namespace {
struct SemaClassTraitsTag { };

/**
 * @brief Check whether a class has a matching deleted-or-not copy/move ctor or assign operator.
 * @param sd Struct declaration to inspect.
 * @return True when sd satisfies trivially copyable member constraints.
 */
bool hasOnlyTrivialCopyMoveMembers(const compiler::parse::StructDecl* sd)
{
    if ((sd->destructor != nullptr) && !sd->destructor->isDefaulted) {
        return false;
    }
    for (const compiler::parse::FunctionDecl* m : sd->methods) {
        if ((m == nullptr) || m->isDefaulted || m->isDeleted) {
            continue;
        }
        bool isMove = false;
        if (m->isConstructor && isCopyOrMoveCtor(m, sd->qualifiedName, isMove)) {
            return false;
        }
        if ((m->name == "operator=") && isCopyOrMoveAssign(m, sd->qualifiedName, isMove)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Check whether a class satisfies aggregate type-trait conditions.
 * @param sd Target struct declaration.
 * @return True when sd has only public non-virtual bases and public fields.
 */
bool isAggregateStructDecl(const compiler::parse::StructDecl* sd)
{
    if ((sd == nullptr) || sd->isForwardDecl || sd->isPolymorphic || sd->hasUserDeclaredCtor
        || !sd->virtualBases.empty()) {
        return false;
    }
    for (const compiler::parse::BaseClassSpec& base : sd->bases) {
        if (base.isVirtual || (base.access != compiler::parse::AccessSpecifier::Public)) {
            return false;
        }
    }
    for (const compiler::parse::StructField& field : sd->fields) {
        if (field.access != compiler::parse::AccessSpecifier::Public) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Test whether a single-parameter type matches copy (lvalue ref) or move (rvalue ref).
 * @param p0 First parameter type.
 * @param isMove True for rvalue reference check, false for lvalue reference check.
 * @return True when p0 matches the requested reference category.
 */
bool matchesRefDirection(const compiler::parse::Type& p0, bool isMove)
{
    const bool pIsRval = p0.isRvalueRef;
    const bool pIsLval = p0.isReference && !pIsRval;
    return isMove ? pIsRval : pIsLval;
}

/**
 * @brief Test whether a constructor declaration is a viable non-deleted single-arg constructor.
 */
bool isSingleArgCtor(const compiler::parse::FunctionDecl* c, bool rejectExplicit)
{
    return (c != nullptr) && c->isConstructor && (c->params.size() == 1u) && !c->isDeleted
        && (!rejectExplicit || !c->isExplicit);
}

} // namespace

/// @cond INTERNAL
/**
 * @brief Check whether a scalar target can be trivially constructed from a single argument.
 * @param target Unqualified scalar target type.
 * @param arg Unqualified argument type.
 * @return True when trivial conversion holds.
 */
bool isTriviallyConstructibleScalar(const compiler::parse::Type& target, const compiler::parse::Type& arg)
{
    if (target.isPointer() && arg.isPointer()) {
        return true;
    }
    if (target.isArithmetic() && (arg.isArithmetic() || (arg.base == compiler::parse::BaseTypeKind::Enum))) {
        return true;
    }
    return (target.base == compiler::parse::BaseTypeKind::Enum) && (arg == target);
}

/**
 * @brief Test whether a type is scalar-like for type-trait evaluation.
 * @param t Candidate type.
 * @return True for pointers, arithmetic types, enums, and nullptr_t.
 */
bool isScalarLikeType(const compiler::parse::Type& t)
{
    return t.isPointer()
        || (!t.isReference
            && (t.isArithmetic() || (t.base == compiler::parse::BaseTypeKind::Enum)
                || (t.base == compiler::parse::BaseTypeKind::NullPtr)));
}

/**
 * @brief Strip top-level cv-qualifiers and reference qualifiers from a type copy.
 * @param t Input type.
 * @return Plain unqualified type copy.
 */
compiler::parse::Type stripCvRefType(compiler::parse::Type t)
{
    t.isConst     = false;
    t.isVolatile  = false;
    t.isReference = false;
    t.isRvalueRef = false;
    if (!t.isPointer()) {
        t.isPointeeConst    = false;
        t.isPointeeVolatile = false;
    }
    return t;
}

/**
 * @brief Strip trailing template argument lists from a symbol name slice.
 * @param s Full symbol name.
 * @return Slice preceding any template arguments.
 */
std::string_view stripTmplArgsView(const std::string& s)
{
    const size_t searchFrom = operatorPrefixLen(s);
    const size_t pos        = s.find('<', searchFrom);
    return (pos == std::string::npos) ? std::string_view(s) : std::string_view(s).substr(0u, pos);
}

/**
 * @brief Test whether a non-pointer type is void or a function type.
 * @param t Candidate type.
 * @return True when t is an unqualified void or function value type.
 */
bool isVoidOrFuncType(const compiler::parse::Type& t)
{
    return ((t.base == compiler::parse::BaseTypeKind::Void) || (t.base == compiler::parse::BaseTypeKind::Function))
        && !t.isPointer();
}

/**
 * @brief Extract the element type from an array Type descriptor.
 * @param target Array type descriptor.
 * @param tu Active translation unit owning the canonical TypeSystem.
 * @return Element type descriptor.
 */
compiler::parse::Type extractArrayElementType(
    const compiler::parse::Type& target, const compiler::parse::TranslationUnit* tu)
{
    compiler::parse::Type elemT = target;
    if ((tu != nullptr) && (tu->typeSystem != nullptr) && elemT.canonicalType.isValid()
        && (tu->typeSystem->kindOf(elemT.canonicalType) == compiler::parse::TypeNodeKind::Array)) {
        return tu->typeSystem->toLegacyType(tu->typeSystem->nodeOf(elemT.canonicalType.id).elementType);
    }
    elemT.arrayLength      = 0u;
    elemT.isUnboundedArray = false;
    elemT.canonicalType    = compiler::parse::QualType {};
    return elemT;
}

/**
 * @brief Check whether a struct is an aggregate and collect its direct element types.
 * @param sd Target struct declaration.
 * @param outElems Output list of base and own-field element types.
 * @param outHasDefInit Output list of default-member-initializer flags matching outElems.
 * @return True when sd satisfies aggregate rules for parenthesized initialization.
 */
bool collectAggregateElements(const compiler::parse::StructDecl* sd, std::vector<compiler::parse::Type>& outElems,
    std::vector<bool>& outHasDefInit)
{
    for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
        if (bs.isVirtual || (bs.access != compiler::parse::AccessSpecifier::Public)) {
            return false;
        }
        compiler::parse::Type bT {};
        bT.base       = compiler::parse::BaseTypeKind::Struct;
        bT.structName = bs.baseName;
        outElems.push_back(std::move(bT));
        outHasDefInit.push_back(false);
    }
    const size_t ownStart = std::min(sd->ownFieldStartIndex, sd->fields.size());
    const size_t ownEnd   = std::min(sd->ownFieldEndIndex, sd->fields.size());
    for (size_t fi = ownStart; fi < ownEnd; ++fi) {
        if (sd->fields[fi].access != compiler::parse::AccessSpecifier::Public) {
            return false;
        }
        outElems.push_back(sd->fields[fi].type);
        outHasDefInit.push_back(sd->fields[fi].defaultInit != nullptr);
    }
    return true;
}

/**
 * @brief Check whether a single type satisfies scalar/ref conversion rules for is_convertible.
 * @param lhs Source type.
 * @param rhs Target reference type.
 * @return True when reference binding succeeds, false when rejected, nullopt if base conversion applies.
 */
bool canBindSamePlainReference(const compiler::parse::Type& lhs, const compiler::parse::Type& rhs)
{
    if (!rhs.isRvalueRef && !rhs.isPointeeConst && (lhs.isPointeeConst || !lhs.isReference)) {
        return false;
    }
    if (rhs.isRvalueRef && lhs.isReference && !lhs.isRvalueRef) {
        return false;
    }
    return true;
}

/**
 * @brief Check whether a single constructor satisfies noexcept requirements when selected.
 * @param c Constructor declaration.
 * @param needNothrow True for nothrow trait evaluation.
 * @return True when c satisfies the exception specification requirement.
 */
bool satisfiesNothrow(const compiler::parse::FunctionDecl* c, bool needNothrow)
{
    return !needNothrow || c->isNoexcept;
}

/**
 * @brief Find the first matching copy or move constructor on sd and check its noexcept status.
 * @param sd Target struct declaration.
 * @param isMove True to look for move constructor, false for copy constructor.
 * @param needNothrow True for nothrow trait check.
 * @return True when compatible copy or move construction succeeds.
 */
bool checkCopyMoveCtorNoexcept(const compiler::parse::StructDecl* sd, bool isMove, bool needNothrow)
{
    if (isMove ? sd->moveCtorDeleted : sd->copyCtorDeleted) {
        return false;
    }
    if (!needNothrow) {
        return true;
    }
    for (const compiler::parse::FunctionDecl* c : sd->methods) {
        if (isSingleArgCtor(c, false) && matchesRefDirection(c->params[0].richType, isMove)) {
            return c->isNoexcept;
        }
    }
    return true;
}

/**
 * @brief Check implicit copy or move construction for is_convertible.
 * @param sd Target struct declaration.
 * @param isMove True for rvalue/prvalue source.
 * @param needNothrow True for nothrow trait check.
 * @return True when a non-explicit copy or move constructor permits conversion.
 */
bool checkImplicitCopyMoveConvert(const compiler::parse::StructDecl* sd, bool isMove, bool needNothrow)
{
    if (isMove ? sd->moveCtorDeleted : sd->copyCtorDeleted) {
        return false;
    }
    for (const compiler::parse::FunctionDecl* c : sd->methods) {
        if (isSingleArgCtor(c, true) && matchesRefDirection(c->params[0].richType, isMove)) {
            return satisfiesNothrow(c, needNothrow);
        }
    }
    return true;
}

/**
 * @brief Check whether an operator= overload matches a copy or move assignment for noexcept check.
 * @param sd Target struct declaration.
 * @param isMove True for move assignment.
 * @param needNothrow True for nothrow trait check.
 * @return True when assignment succeeds and satisfies exception specification.
 */
bool checkSameTypeAssign(const compiler::parse::StructDecl* sd, bool isMove, bool needNothrow)
{
    if (isMove ? sd->moveAssignDeleted : sd->copyAssignDeleted) {
        return false;
    }
    for (const compiler::parse::FunctionDecl* m : sd->methods) {
        if ((m == nullptr) || (m->name != "operator=") || (m->params.size() != 1u) || m->isDeleted) {
            continue;
        }
        if (matchesRefDirection(m->params[0].richType, isMove)) {
            return satisfiesNothrow(m, needNothrow);
        }
    }
    return true;
}

template <typename Tag> struct SemaAccess;

template <> struct SemaAccess<SemaClassTraitsTag> {
    static bool callEvalConst(Sema& self, compiler::parse::Expr* expr, int64_t& outVal)
    {
        return self.evalConstExpr(expr, outVal);
    }

    /**
     * @brief Look up and lay out a non-pointer, non-reference struct type.
     */
    static compiler::parse::StructDecl* findRecord(Sema& self, const compiler::parse::Type& t)
    {
        if (t.isPointer() || t.isReference || (t.base != compiler::parse::BaseTypeKind::Struct)
            || t.structName.empty()) {
            return nullptr;
        }
        const decltype((self.structs_).end()) it = self.structs_.find(t.structName);
        if ((it == self.structs_.end()) || (it->second == nullptr)) {
            return nullptr;
        }
        if (!it->second->isForwardDecl) {
            self.layoutStruct(it->second);
        }
        return it->second;
    }

    /**
     * @brief Look up a non-pointer, non-reference enum type.
     */
    static compiler::parse::EnumDecl* findEnum(Sema& self, const compiler::parse::Type& t)
    {
        if (t.isPointer() || t.isReference || (t.base != compiler::parse::BaseTypeKind::Enum) || t.structName.empty()) {
            return nullptr;
        }
        const decltype((self.enums_).end()) it = self.enums_.find(t.structName);
        return (it != self.enums_.end()) ? it->second : nullptr;
    }

    /**
     * @brief Check whether a single type node is trivially destructible and push child types.
     */
    static bool checkTriviallyDestructibleNode(Sema& self, const compiler::parse::Type& t, uint32_t depth,
        std::vector<std::pair<compiler::parse::Type, uint32_t>>& work)
    {
        if (depth > 32u) {
            return false;
        }
        if (t.isReference) {
            return true;
        }
        if (isVoidOrFuncType(t)) {
            return false;
        }
        if (t.isArray() && !t.isPointer()) {
            compiler::parse::Type elem = t;
            elem.arrayLength           = 0u;
            work.emplace_back(std::move(elem), depth + 1u);
            return true;
        }
        if (isScalarLikeType(t)) {
            return true;
        }
        const compiler::parse::StructDecl* sd = findRecord(self, t);
        if ((sd == nullptr) || sd->isForwardDecl) {
            return false;
        }
        // [ISO/IEC 14882:2024 §11.4.7] Require non-virtual trivial dtor and trivially destructible subobjects.
        if (sd->isPolymorphic
            || ((sd->destructor != nullptr) && (!sd->destructor->isDefaulted || sd->destructor->isDeleted))) {
            return false;
        }
        for (const compiler::parse::BaseClassSpec& base : sd->bases) {
            compiler::parse::Type baseType {};
            baseType.base       = compiler::parse::BaseTypeKind::Struct;
            baseType.structName = base.baseName;
            work.emplace_back(std::move(baseType), depth + 1u);
        }
        for (const compiler::parse::StructField& field : sd->fields) {
            work.emplace_back(field.type, depth + 1u);
        }
        return true;
    }

    /**
     * @brief Iteratively evaluate __is_trivially_destructible.
     */
    static bool isTriviallyDestructible(Sema& self, const compiler::parse::Type& root)
    {
        std::vector<std::pair<compiler::parse::Type, uint32_t>> work;
        work.emplace_back(root, 0u);
        while (!work.empty()) {
            const auto [cur, depth] = work.back();
            work.pop_back();
            if (!checkTriviallyDestructibleNode(self, cur, depth, work)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Check whether a single type node satisfies unique object representation rules.
     */
    static bool checkUniqueReprNode(Sema& self, const compiler::parse::Type& t, uint32_t depth,
        std::vector<std::pair<compiler::parse::Type, uint32_t>>& work)
    {
        if (depth > 32u) {
            return false;
        }
        if (t.isReference) {
            return false;
        }
        if (t.isArray()) {
            compiler::parse::Type elem = t;
            elem.arrayLength           = 0u;
            work.emplace_back(std::move(elem), depth + 1u);
            return true;
        }
        if (t.isPointer() || t.isIntegral() || (t.base == compiler::parse::BaseTypeKind::Enum)) {
            return true;
        }
        if (t.isFloatingPoint() || (t.base == compiler::parse::BaseTypeKind::Void)
            || (t.base == compiler::parse::BaseTypeKind::Function)) {
            return false;
        }
        const compiler::parse::StructDecl* sd = findRecord(self, t);
        if ((sd == nullptr) || sd->isForwardDecl || sd->isPolymorphic || sd->isEmpty || !sd->isPodForLayout
            || (sd->sizeBytes == 0u)) {
            return false;
        }
        uint64_t fieldSum = 0u;
        for (const compiler::parse::StructField& f : sd->fields) {
            fieldSum += self.typeSizeAndAlign(f.type).first;
            work.emplace_back(f.type, depth + 1u);
        }
        return fieldSum == sd->sizeBytes;
    }

    /**
     * @brief Iteratively evaluate __has_unique_object_representations.
     */
    static bool hasUniqueRepr(Sema& self, const compiler::parse::Type& root)
    {
        std::vector<std::pair<compiler::parse::Type, uint32_t>> work;
        work.emplace_back(root, 0u);
        while (!work.empty()) {
            const auto [cur, depth] = work.back();
            work.pop_back();
            if (!checkUniqueReprNode(self, cur, depth, work)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Iteratively evaluate __is_layout_compatible.
     */
    static bool isLayoutCompat(Sema& self, const compiler::parse::Type& a, const compiler::parse::Type& b)
    {
        struct PairItem {
            compiler::parse::Type lhs;
            compiler::parse::Type rhs;
            uint32_t depth { 0u };
        };
        std::vector<PairItem> work;
        work.push_back(PairItem { a, b, 0u });
        while (!work.empty()) {
            const PairItem item = work.back();
            work.pop_back();
            if (item.depth > 32u) {
                return false;
            }
            const compiler::parse::Type sa = stripCvRefType(item.lhs);
            const compiler::parse::Type sb = stripCvRefType(item.rhs);
            if (sa == sb) {
                continue;
            }
            if ((sa.base == compiler::parse::BaseTypeKind::Enum) && (sb.base == compiler::parse::BaseTypeKind::Enum)
                && !sa.isPointer() && !sb.isPointer()) {
                if (sa.enumUnderlyingBase != sb.enumUnderlyingBase) {
                    return false;
                }
                continue;
            }
            if (!enqueueLayoutCompatFields(self, sa, sb, item.depth, work)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Compare two structs for layout compatibility and push paired fields onto work.
     */
    template <typename WorkVec>
    static bool enqueueLayoutCompatFields(
        Sema& self, const compiler::parse::Type& sa, const compiler::parse::Type& sb, uint32_t depth, WorkVec& work)
    {
        const compiler::parse::StructDecl* sdA = findRecord(self, sa);
        const compiler::parse::StructDecl* sdB = findRecord(self, sb);
        if ((sdA == nullptr) || (sdB == nullptr) || sdA->isForwardDecl || sdB->isForwardDecl) {
            return false;
        }
        if (sdA->isPolymorphic || sdB->isPolymorphic || !sdA->virtualBases.empty() || !sdB->virtualBases.empty()) {
            return false;
        }
        if (sdA->fields.size() != sdB->fields.size()) {
            return false;
        }
        for (size_t i = 0u; i < sdA->fields.size(); ++i) {
            work.push_back({ sdA->fields[i].type, sdB->fields[i].type, depth + 1u });
        }
        return true;
    }

    /**
     * @brief Evaluate unary record/enum property type traits.
     */
    static bool evalRecordPropertyTrait(
        Sema& self, compiler::parse::TypeTraitKind kind, const compiler::parse::Type& lhs)
    {
        const compiler::parse::StructDecl* sd = findRecord(self, lhs);
        switch (kind) {
        case compiler::parse::TypeTraitKind::IsClass:
            return (sd != nullptr) && !sd->isUnion;
        case compiler::parse::TypeTraitKind::IsUnion:
            return (sd != nullptr) && sd->isUnion;
        case compiler::parse::TypeTraitKind::IsEmpty:
            return (sd != nullptr) && !sd->isUnion && sd->isEmpty;
        case compiler::parse::TypeTraitKind::IsPolymorphic:
            return (sd != nullptr) && sd->isPolymorphic;
        case compiler::parse::TypeTraitKind::IsAbstract:
            return (sd != nullptr) && sd->isAbstract;
        case compiler::parse::TypeTraitKind::IsFinal:
            return (sd != nullptr) && sd->isFinal;
        case compiler::parse::TypeTraitKind::HasVirtualDestructor:
            return (sd != nullptr) && (sd->destructor != nullptr) && sd->destructor->isVirtual;
        default:
            return false;
        }
    }

    /**
     * @brief Check the copy operations of each class subobject under [class.prop].
     * @satisfies REQ-CPP23-21.3-01-L11
     */
    static bool isTriviallyCopyable(Sema& self, const compiler::parse::Type& root)
    {
        if (root.isReference) {
            return false;
        }
        std::vector<std::pair<compiler::parse::Type, uint32_t>> work;
        work.emplace_back(root, 0u);
        while (!work.empty()) {
            const auto [type, depth] = work.back();
            work.pop_back();
            if (!checkTriviallyDestructibleNode(self, type, depth, work)) {
                return false;
            }
            if (type.isReference || type.isArray() || isScalarLikeType(type)) {
                continue;
            }
            const compiler::parse::StructDecl* record = findRecord(self, type);
            if ((record == nullptr) || !record->virtualBases.empty() || !hasOnlyTrivialCopyMoveMembers(record)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Evaluate triviality, POD, standard-layout, aggregate, and implicit-lifetime traits.
     */
    static bool evalTrivialityTrait(Sema& self, compiler::parse::TypeTraitKind kind, const compiler::parse::Type& lhs)
    {
        if (kind == compiler::parse::TypeTraitKind::IsAggregate) {
            return (lhs.isArray() && !lhs.isPointer()) || isAggregateStructDecl(findRecord(self, lhs));
        }
        if (kind == compiler::parse::TypeTraitKind::IsImplicitLifetime) {
            return evalImplicitLifetime(self, lhs);
        }
        if (isScalarLikeType(lhs)) {
            return true;
        }
        const compiler::parse::StructDecl* sd = findRecord(self, lhs);
        if (sd == nullptr) {
            return false;
        }
        if (kind == compiler::parse::TypeTraitKind::IsTrivial) {
            return sd->isPodForLayout && !sd->isPolymorphic && !sd->hasUserDeclaredCtor;
        }
        if (kind == compiler::parse::TypeTraitKind::IsPod) {
            return sd->isPodForLayout && !sd->isPolymorphic;
        }
        if (kind == compiler::parse::TypeTraitKind::IsStandardLayout) {
            return !sd->isPolymorphic && sd->virtualBases.empty();
        }
        return isTriviallyCopyable(self, lhs);
    }

    /**
     * @brief Evaluate __is_implicit_lifetime.
     */
    static bool evalImplicitLifetime(Sema& self, const compiler::parse::Type& lhs)
    {
        if (lhs.isReference || isVoidOrFuncType(lhs)) {
            return false;
        }
        if (lhs.isArray() || isScalarLikeType(lhs)) {
            return true;
        }
        const compiler::parse::StructDecl* sd = findRecord(self, lhs);
        if ((sd == nullptr) || sd->isForwardDecl) {
            return false;
        }
        const bool trivialDtor
            = (sd->destructor == nullptr) || (sd->destructor->isDefaulted && !sd->destructor->isDeleted);
        return trivialDtor && !sd->isPolymorphic && !sd->hasUserDeclaredCtor
            && (sd->bases.empty() || sd->isPodForLayout);
    }

    /**
     * @brief Evaluate __is_base_of and __is_pointer_interconvertible_base_of.
     */
    static bool evalInheritanceTrait(Sema& self, compiler::parse::TypeTraitKind kind, const compiler::parse::Type& lhs,
        const compiler::parse::Type& rhs)
    {
        const compiler::parse::StructDecl* baseSd = findRecord(self, lhs);
        const compiler::parse::StructDecl* derSd  = findRecord(self, rhs);
        if ((baseSd == nullptr) || (derSd == nullptr) || baseSd->isUnion || derSd->isUnion) {
            return false;
        }
        if (kind == compiler::parse::TypeTraitKind::IsBaseOf) {
            return (baseSd->qualifiedName == derSd->qualifiedName)
                || self.isDerivedFrom(derSd->qualifiedName, baseSd->qualifiedName);
        }
        if (baseSd->isPolymorphic || derSd->isPolymorphic || !baseSd->virtualBases.empty()
            || !derSd->virtualBases.empty()) {
            return false;
        }
        uint64_t off                         = 0u;
        bool ambig                           = false;
        compiler::parse::AccessSpecifier acc = compiler::parse::AccessSpecifier::Public;
        return self.findBaseSubobjectOffset(derSd->qualifiedName, baseSd->qualifiedName, off, ambig, acc) && !ambig
            && (off == 0u);
    }

    /**
     * @brief Evaluate __is_trivially_constructible.
     */
    static bool evalTriviallyConstructible(Sema& self, const TraitQuery& q)
    {
        if (isVoidOrFuncType(q.lhs)) {
            return false;
        }
        if (q.extraArgs.empty()) {
            if (q.lhs.isReference) {
                return false;
            }
            if (q.lhs.isArray() && !q.lhs.isPointer()) {
                compiler::parse::Type elem = q.lhs;
                elem.arrayLength           = 0u;
                return self.evaluateTypeTrait(compiler::parse::TypeTraitKind::IsTriviallyConstructible, elem, {}, {});
            }
            if (isScalarLikeType(q.lhs)) {
                return true;
            }
            const compiler::parse::StructDecl* sd = findRecord(self, q.lhs);
            return (sd != nullptr) && sd->isPodForLayout && !sd->isPolymorphic && !sd->hasUserDeclaredCtor
                && !sd->defaultCtorDeleted;
        }
        if (q.extraArgs.size() != 1u) {
            return false;
        }
        const compiler::parse::Type rawArg = q.extraArgs[0];
        const compiler::parse::Type arg    = stripCvRefType(rawArg);
        const compiler::parse::Type target = stripCvRefType(q.lhs);
        if (q.lhs.isReference) {
            return (arg == target)
                || (target.isArithmetic() && arg.isArithmetic() && (q.lhs.isPointeeConst || q.lhs.isRvalueRef));
        }
        if (isScalarLikeType(target)) {
            return isTriviallyConstructibleScalar(target, arg);
        }
        const compiler::parse::StructDecl* sd = findRecord(self, target);
        const bool isMove                     = rawArg.isRvalueRef || !rawArg.isReference;
        return (sd != nullptr) && (arg.base == compiler::parse::BaseTypeKind::Struct)
            && (arg.structName == sd->qualifiedName) && !arg.isPointer() && sd->isPodForLayout && !sd->isPolymorphic
            && (isMove ? !sd->moveCtorDeleted : !sd->copyCtorDeleted);
    }
};

bool classEvalConst(Sema& self, compiler::parse::Expr* expr, int64_t& outVal)
{
    return SemaAccess<SemaClassTraitsTag>::callEvalConst(self, expr, outVal);
}
compiler::parse::StructDecl* classFindRecord(Sema& self, const compiler::parse::Type& t)
{
    return SemaAccess<SemaClassTraitsTag>::findRecord(self, t);
}
compiler::parse::EnumDecl* classFindEnum(Sema& self, const compiler::parse::Type& t)
{
    return SemaAccess<SemaClassTraitsTag>::findEnum(self, t);
}
bool classIsTriviallyDestructible(Sema& self, const compiler::parse::Type& root)
{
    return SemaAccess<SemaClassTraitsTag>::isTriviallyDestructible(self, root);
}
bool classHasUniqueRepr(Sema& self, const compiler::parse::Type& root)
{
    return SemaAccess<SemaClassTraitsTag>::hasUniqueRepr(self, root);
}
bool classIsLayoutCompat(Sema& self, const compiler::parse::Type& a, const compiler::parse::Type& b)
{
    return SemaAccess<SemaClassTraitsTag>::isLayoutCompat(self, a, b);
}
bool classEvalRecordPropertyTrait(Sema& self, compiler::parse::TypeTraitKind kind, const compiler::parse::Type& lhs)
{
    return SemaAccess<SemaClassTraitsTag>::evalRecordPropertyTrait(self, kind, lhs);
}
bool classEvalTrivialityTrait(Sema& self, compiler::parse::TypeTraitKind kind, const compiler::parse::Type& lhs)
{
    return SemaAccess<SemaClassTraitsTag>::evalTrivialityTrait(self, kind, lhs);
}
bool classEvalInheritanceTrait(
    Sema& self, compiler::parse::TypeTraitKind kind, const compiler::parse::Type& lhs, const compiler::parse::Type& rhs)
{
    return SemaAccess<SemaClassTraitsTag>::evalInheritanceTrait(self, kind, lhs, rhs);
}
bool classEvalTriviallyConstructible(Sema& self, const TraitQuery& q)
{
    return SemaAccess<SemaClassTraitsTag>::evalTriviallyConstructible(self, q);
}
/// @endcond

} // namespace compiler::sema
