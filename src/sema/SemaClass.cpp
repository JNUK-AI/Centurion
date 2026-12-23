/**
 * @file SemaClass.cpp
 * @brief Itanium class layout, multiple/virtual inheritance, access control, and special members.
 */
#include "compiler/sema/Sema.hpp"

#include <algorithm>
#include <queue>
#include <unordered_set>

namespace compiler {

namespace {

    /**
     * @brief Align an unsigned byte offset upward to an alignment boundary.
     * @param value Raw byte offset or size.
     * @param align Power-of-two alignment requirement.
     * @return Aligned byte offset.
     */
    uint64_t alignUp(uint64_t value, uint64_t align)
    {
        if (align <= 1) {
            return value;
        }
        return ((value + align - 1u) / align) * align;
    }

    /**
     * @brief Return the stricter of two C++ access specifiers along a base path.
     * @param baseAccess Access specifier of the base edge.
     * @param memberAccess Access specifier inherited or declared below.
     * @return Most restrictive effective AccessSpecifier.
     */
    AccessSpecifier combineAccess(AccessSpecifier baseAccess, AccessSpecifier memberAccess)
    {
        if (baseAccess == AccessSpecifier::Private || memberAccess == AccessSpecifier::Private) {
            return AccessSpecifier::Private;
        }
        if (baseAccess == AccessSpecifier::Protected || memberAccess == AccessSpecifier::Protected) {
            return AccessSpecifier::Protected;
        }
        return AccessSpecifier::Public;
    }

    /**
     * @brief Check if two parameter lists have matching parameter types in order.
     * @param lhs First parameter list.
     * @param rhs Second parameter list.
     * @return True when parameter counts and types match.
     */
    bool classParamsMatch(const std::vector<ParamDecl>& lhs, const std::vector<ParamDecl>& rhs)
    {
        if (lhs.size() != rhs.size()) {
            return false;
        }
        for (size_t i = 0; i < lhs.size(); ++i) {
            if (!(lhs[i].richType == rhs[i].richType)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Return the character length of an operator name prefix including punctuation.
     * @param s Unqualified function or template-id name.
     * @return Number of leading characters forming the operator name, or zero.
     */
    size_t operatorPrefixLen(std::string_view s)
    {
        if (!s.starts_with("operator")) {
            return 0u;
        }
        const std::string_view rest = s.substr(8u);
        if (rest.starts_with("<=>") || rest.starts_with("<<=") || rest.starts_with(">>=")) {
            return 11u;
        }
        if (rest.starts_with("<<") || rest.starts_with(">>") || rest.starts_with("<=")
            || rest.starts_with(">=") || rest.starts_with("==") || rest.starts_with("!=")) {
            return 10u;
        }
        if (rest.starts_with("<") || rest.starts_with(">")) {
            return 9u;
        }
        return 8u;
    }

    /**
     * @brief Extract the terminal unqualified identifier from a qualified name.
     * @param qname Qualified symbol or class name.
     * @return Terminal identifier slice.
     */
    std::string leafName(const std::string& qname)
    {
        int angleDepth = 0;
        size_t lastTopSep = std::string::npos;
        for (size_t i = 0; i + 1 < qname.size(); ++i) {
            if (angleDepth == 0 && qname[i] == ':' && qname[i + 1] == ':') {
                lastTopSep = i;
                ++i;
                continue;
            }
            if (qname[i] == '<') {
                if (angleDepth == 0) {
                    const size_t start = (lastTopSep == std::string::npos) ? 0u : (lastTopSep + 2u);
                    const size_t opLen = operatorPrefixLen(std::string_view(qname).substr(start));
                    if (opLen > 8u && i >= start + 8u && i < start + opLen) {
                        i = start + opLen - 1u;
                        continue;
                    }
                }
                ++angleDepth;
            } else if (qname[i] == '>' && angleDepth > 0) {
                --angleDepth;
            }
        }
        return (lastTopSep == std::string::npos) ? qname : qname.substr(lastTopSep + 2);
    }

    /**
     * @brief Check if placing an empty subobject of typeName at offset conflicts with an earlier subobject.
     * @param occupied Recorded empty subobject placements inside the enclosing class.
     * @param typeName Candidate empty class qualified name.
     * @param offset Proposed byte offset inside the enclosing class.
     * @return True when the same empty type already occupies offset.
     */
    bool hasEmptyOffsetConflict(
        const std::vector<std::pair<std::string, uint64_t>>& occupied,
        const std::string& typeName,
        uint64_t offset)
    {
        for (const auto& [existingType, existingOff] : occupied) {
            if (existingOff == offset && existingType == typeName) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Collect deduplicated virtual base names in left-to-right inheritance pre-order.
     * @param sd Current derived class declaration.
     * @param structs Registered class table.
     * @param visited Set of already visited virtual base names.
     * @param outOrder Output vector receiving unique virtual base names in construction order.
     */
    void collectVirtualBasesPreOrder(
        const StructDecl* sd,
        const std::unordered_map<std::string, StructDecl*>& structs,
        std::unordered_set<std::string>& visited,
        std::vector<std::string>& outOrder)
    {
        if (sd == nullptr) {
            return;
        }
        for (const BaseClassSpec& bs : sd->bases) {
            const auto bit = structs.find(bs.baseName);
            if (bit == structs.end() || bit->second == nullptr) {
                continue;
            }
            const StructDecl* baseSd = bit->second;
            if (bs.isVirtual) {
                for (const BaseSubobjectInfo& bvb : baseSd->virtualBases) {
                    if (visited.insert(bvb.baseQualifiedName).second) {
                        outOrder.push_back(bvb.baseQualifiedName);
                    }
                }
                if (visited.insert(baseSd->qualifiedName).second) {
                    outOrder.push_back(baseSd->qualifiedName);
                }
            } else {
                collectVirtualBasesPreOrder(baseSd, structs, visited, outOrder);
            }
        }
    }

    /**
     * @brief Check if a field offset matches inside an enclosing struct using its recorded empty subobjects.
     * @param baseSd Nested struct declaration placed at baseOffset.
     * @param baseOffset Offset of baseSd inside the parent struct.
     * @param occupied Target empty placement list of the parent struct.
     */
    void recordEmptySubobjectPlacements(
        const StructDecl* baseSd,
        uint64_t baseOffset,
        std::vector<std::pair<std::string, uint64_t>>& occupied)
    {
        if (baseSd == nullptr) {
            return;
        }
        if (baseSd->isEmpty) {
            occupied.emplace_back(baseSd->qualifiedName, baseOffset);
        }
        for (const BaseSubobjectInfo& sub : baseSd->baseSubobjects) {
            if (sub.isEmpty) {
                occupied.emplace_back(sub.baseQualifiedName, baseOffset + sub.offsetBytes);
            }
        }
    }

    /**
     * @brief Test if a constructor signature represents a copy or move constructor of ownerStruct.
     * @param ctor Candidate constructor declaration.
     * @param ownerStruct Owning class qualified name.
     * @param outIsMove Output flag set true for move constructors, false for copy constructors.
     * @return True when ctor takes a reference to ownerStruct as its sole required parameter.
     */
    bool isCopyOrMoveCtor(const FunctionDecl* ctor, const std::string& ownerStruct, bool& outIsMove)
    {
        if (ctor == nullptr || !ctor->isConstructor || ctor->params.empty()) {
            return false;
        }
        for (size_t i = 1; i < ctor->params.size(); ++i) {
            if (ctor->params[i].defaultValue == nullptr) {
                return false;
            }
        }
        const Type& p0 = ctor->params[0].richType;
        if (!p0.isReference || p0.isPointer() || p0.base != BaseTypeKind::Struct) {
            return false;
        }
        if (p0.structName != ownerStruct && leafName(p0.structName) != leafName(ownerStruct)) {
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
    bool isCopyOrMoveAssign(const FunctionDecl* method, const std::string& ownerStruct, bool& outIsMove)
    {
        if (method == nullptr || method->name != "operator=" || method->params.size() != 1) {
            return false;
        }
        const Type& p0 = method->params[0].richType;
        if (p0.isPointer() || p0.base != BaseTypeKind::Struct) {
            return false;
        }
        if (p0.structName != ownerStruct && leafName(p0.structName) != leafName(ownerStruct)) {
            return false;
        }
        outIsMove = p0.isReference && p0.isRvalueRef;
        return true;
    }

} // namespace

bool Sema::isDerivedFrom(const std::string& derivedStruct, const std::string& baseStruct) const
{
    if (derivedStruct.empty() || baseStruct.empty()) {
        return false;
    }
    if (derivedStruct == baseStruct) {
        return true;
    }
    std::queue<std::string> work;
    std::unordered_set<std::string> visited;
    work.push(derivedStruct);
    visited.insert(derivedStruct);
    while (!work.empty()) {
        const std::string cur = std::move(work.front());
        work.pop();
        const auto it = structs_.find(cur);
        if (it == structs_.end() || it->second == nullptr) {
            continue;
        }
        const StructDecl* sd = it->second;
        if (!sd->baseStructName.empty()) {
            if (sd->baseStructName == baseStruct) {
                return true;
            }
            if (visited.insert(sd->baseStructName).second) {
                work.push(sd->baseStructName);
            }
        }
        for (const BaseClassSpec& bs : sd->bases) {
            if (bs.baseName == baseStruct) {
                return true;
            }
            if (visited.insert(bs.baseName).second) {
                work.push(bs.baseName);
            }
        }
    }
    return false;
}

bool Sema::evaluateTypeTrait(
    TypeTraitKind kind,
    const Type& lhs,
    const Type& rhs,
    const std::vector<Type>& extraArgs)
{
    struct TypeTraitDepthGuard {
        uint32_t& depth;
        explicit TypeTraitDepthGuard(uint32_t& d)
            : depth(d)
        {
            ++depth;
        }
        ~TypeTraitDepthGuard() { --depth; }
    };
    const TypeTraitDepthGuard depthGuard(typeTraitDepth_);
    if (typeTraitDepth_ > 16u) {
        return false;
    }

    auto isScalarLike = [](const Type& t) -> bool {
        return t.isPointer() || (!t.isReference && (t.isArithmetic() || t.base == BaseTypeKind::Enum || t.base == BaseTypeKind::NullPtr));
    };
    auto stripCvRef = [](Type t) -> Type {
        t.isConst = false;
        t.isVolatile = false;
        t.isReference = false;
        t.isRvalueRef = false;
        if (!t.isPointer()) {
            t.isPointeeConst = false;
            t.isPointeeVolatile = false;
        }
        return t;
    };
    auto findRecord = [&](const Type& t) -> StructDecl* {
        if (t.isPointer() || t.isReference || t.base != BaseTypeKind::Struct || t.structName.empty()) {
            return nullptr;
        }
        const auto it = structs_.find(t.structName);
        if (it == structs_.end() || it->second == nullptr) {
            return nullptr;
        }
        if (!it->second->isForwardDecl) {
            layoutStruct(it->second);
        }
        return it->second;
    };
    auto findEnum = [&](const Type& t) -> EnumDecl* {
        if (t.isPointer() || t.isReference || t.base != BaseTypeKind::Enum || t.structName.empty()) {
            return nullptr;
        }
        const auto it = enums_.find(t.structName);
        return (it != enums_.end()) ? it->second : nullptr;
    };
    auto isTriviallyDestructible = [&](auto&& self, const Type& t, uint32_t depth = 0u) -> bool {
        if (depth > 32u) {
            return false;
        }
        if (t.isReference) {
            return true;
        }
        if (t.base == BaseTypeKind::Void && !t.isPointer()) {
            return false;
        }
        if (t.base == BaseTypeKind::Function && !t.isPointer()) {
            return false;
        }
        if (t.isArray() && !t.isPointer()) {
            Type elem = t;
            elem.arrayLength = 0;
            return self(self, elem, depth + 1u);
        }
        if (isScalarLike(t)) {
            return true;
        }
        const StructDecl* sd = findRecord(t);
        if (sd == nullptr || sd->isForwardDecl) {
            return false;
        }
        // [ISO/IEC 14882:2024 §11.4.7] A class is trivially destructible when its destructor is
        // non-virtual and trivial, and all base classes and non-static data members are trivially destructible.
        if (sd->isPolymorphic
            || (sd->destructor != nullptr && (!sd->destructor->isDefaulted || sd->destructor->isDeleted))) {
            return false;
        }
        for (const BaseClassSpec& base : sd->bases) {
            Type baseType;
            baseType.base = BaseTypeKind::Struct;
            baseType.structName = base.baseName;
            if (!self(self, baseType, depth + 1u)) {
                return false;
            }
        }
        for (const StructField& field : sd->fields) {
            if (!self(self, field.type, depth + 1u)) {
                return false;
            }
        }
        return true;
    };
    auto hasUniqueRepr = [&](auto&& self, const Type& t, uint32_t depth = 0u) -> bool {
        if (depth > 32u) {
            return false;
        }
        if (t.isReference || t.isArray()) {
            if (t.isReference) {
                return false;
            }
            Type elem = t;
            elem.arrayLength = 0;
            return self(self, elem, depth + 1u);
        }
        if (t.isPointer()) {
            return true;
        }
        if (t.isIntegral() || t.base == BaseTypeKind::Enum) {
            return true;
        }
        if (t.isFloatingPoint() || t.base == BaseTypeKind::Void || t.base == BaseTypeKind::Function) {
            return false;
        }
        const StructDecl* sd = findRecord(t);
        if (sd == nullptr || sd->isForwardDecl || sd->isPolymorphic || sd->isEmpty
            || !sd->isPodForLayout || sd->sizeBytes == 0) {
            return false;
        }
        uint64_t fieldSum = 0;
        for (const StructField& f : sd->fields) {
            if (!self(self, f.type, depth + 1u)) {
                return false;
            }
            fieldSum += typeSizeAndAlign(f.type).first;
        }
        return fieldSum == sd->sizeBytes;
    };
    auto isLayoutCompat = [&](auto&& self, const Type& a, const Type& b, uint32_t depth = 0u) -> bool {
        if (depth > 32u) {
            return false;
        }
        const Type sa = stripCvRef(a);
        const Type sb = stripCvRef(b);
        if (sa == sb) {
            return true;
        }
        if (sa.base == BaseTypeKind::Enum && sb.base == BaseTypeKind::Enum
            && !sa.isPointer() && !sb.isPointer()) {
            return sa.enumUnderlyingBase == sb.enumUnderlyingBase;
        }
        const StructDecl* sdA = findRecord(sa);
        const StructDecl* sdB = findRecord(sb);
        if (sdA == nullptr || sdB == nullptr || sdA->isForwardDecl || sdB->isForwardDecl) {
            return false;
        }
        if (sdA->isPolymorphic || sdB->isPolymorphic || !sdA->virtualBases.empty() || !sdB->virtualBases.empty()) {
            return false;
        }
        if (sdA->fields.size() != sdB->fields.size()) {
            return false;
        }
        for (size_t i = 0; i < sdA->fields.size(); ++i) {
            if (!self(self, sdA->fields[i].type, sdB->fields[i].type, depth + 1u)) {
                return false;
            }
        }
        return true;
    };

    switch (kind) {
    case TypeTraitKind::IsClass: {
        const StructDecl* sd = findRecord(lhs);
        return sd != nullptr && !sd->isUnion;
    }
    case TypeTraitKind::IsUnion: {
        const StructDecl* sd = findRecord(lhs);
        return sd != nullptr && sd->isUnion;
    }
    case TypeTraitKind::IsEnum:
        return findEnum(lhs) != nullptr;
    case TypeTraitKind::IsScopedEnum: {
        const EnumDecl* ed = findEnum(lhs);
        return ed != nullptr && ed->isScoped;
    }
    case TypeTraitKind::IsTrivial: {
        // [ISO/IEC 14882:2024 §6.8/10] Scalar types and trivial records qualify.
        if (isScalarLike(lhs)) {
            return true;
        }
        const StructDecl* sd = findRecord(lhs);
        return sd != nullptr && sd->isPodForLayout && !sd->isPolymorphic && !sd->hasUserDeclaredCtor;
    }
    case TypeTraitKind::IsTriviallyCopyable: {
        // [ISO/IEC 14882:2024 §11.2/6] Trivially copyable classes disallow non-trivial copy, move, or destructor operations.
        if (isScalarLike(lhs)) {
            return true;
        }
        const StructDecl* sd = findRecord(lhs);
        if (sd == nullptr || sd->isForwardDecl || !sd->isPodForLayout || sd->isPolymorphic) {
            return false;
        }
        if (sd->destructor != nullptr && !sd->destructor->isDefaulted) {
            return false;
        }
        for (const FunctionDecl* m : sd->methods) {
            if (m == nullptr || m->isDefaulted || m->isDeleted) {
                continue;
            }
            bool isMove = false;
            if (m->isConstructor && isCopyOrMoveCtor(m, sd->qualifiedName, isMove)) {
                return false;
            }
            if (m->name == "operator=" && isCopyOrMoveAssign(m, sd->qualifiedName, isMove)) {
                return false;
            }
        }
        return true;
    }
    case TypeTraitKind::IsPod: {
        if (isScalarLike(lhs)) {
            return true;
        }
        const StructDecl* sd = findRecord(lhs);
        return sd != nullptr && sd->isPodForLayout && !sd->isPolymorphic;
    }
    case TypeTraitKind::IsStandardLayout: {
        if (isScalarLike(lhs)) {
            return true;
        }
        const StructDecl* sd = findRecord(lhs);
        return sd != nullptr && !sd->isPolymorphic && sd->virtualBases.empty();
    }
    case TypeTraitKind::IsEmpty: {
        const StructDecl* sd = findRecord(lhs);
        return sd != nullptr && !sd->isUnion && sd->isEmpty;
    }
    case TypeTraitKind::IsPolymorphic: {
        const StructDecl* sd = findRecord(lhs);
        return sd != nullptr && sd->isPolymorphic;
    }
    case TypeTraitKind::IsAbstract: {
        const StructDecl* sd = findRecord(lhs);
        return sd != nullptr && sd->isAbstract;
    }
    case TypeTraitKind::IsFinal: {
        const StructDecl* sd = findRecord(lhs);
        return sd != nullptr && sd->isFinal;
    }
    case TypeTraitKind::IsAggregate: {
        // [ISO/IEC 14882:2024 §9.4.2/1] Aggregates permit public non-virtual base classes.
        if (lhs.isArray() && !lhs.isPointer()) {
            return true;
        }
        const StructDecl* sd = findRecord(lhs);
        if (sd == nullptr || sd->isForwardDecl || sd->isPolymorphic || sd->hasUserDeclaredCtor
            || !sd->virtualBases.empty()) {
            return false;
        }
        for (const BaseClassSpec& base : sd->bases) {
            if (base.isVirtual || base.access != AccessSpecifier::Public) {
                return false;
            }
        }
        for (const StructField& field : sd->fields) {
            if (field.access != AccessSpecifier::Public) {
                return false;
            }
        }
        return true;
    }
    case TypeTraitKind::HasVirtualDestructor: {
        const StructDecl* sd = findRecord(lhs);
        return sd != nullptr && sd->destructor != nullptr && sd->destructor->isVirtual;
    }
    case TypeTraitKind::IsBaseOf: {
        const StructDecl* baseSd = findRecord(lhs);
        const StructDecl* derSd = findRecord(rhs);
        if (baseSd == nullptr || derSd == nullptr || baseSd->isUnion || derSd->isUnion) {
            return false;
        }
        return baseSd->qualifiedName == derSd->qualifiedName || isDerivedFrom(derSd->qualifiedName, baseSd->qualifiedName);
    }
    case TypeTraitKind::IsTriviallyDestructible:
        return isTriviallyDestructible(isTriviallyDestructible, lhs);
    case TypeTraitKind::IsTriviallyConstructible: {
        if ((lhs.base == BaseTypeKind::Void || lhs.base == BaseTypeKind::Function) && !lhs.isPointer()) {
            return false;
        }
        if (extraArgs.empty()) {
            if (lhs.isReference) {
                return false;
            }
            if (lhs.isArray() && !lhs.isPointer()) {
                Type elem = lhs;
                elem.arrayLength = 0;
                return evaluateTypeTrait(TypeTraitKind::IsTriviallyConstructible, elem, { }, { });
            }
            if (isScalarLike(lhs)) {
                return true;
            }
            const StructDecl* sd = findRecord(lhs);
            return sd != nullptr && sd->isPodForLayout && !sd->isPolymorphic
                && !sd->hasUserDeclaredCtor && !sd->defaultCtorDeleted;
        }
        if (extraArgs.size() == 1) {
            const Type rawArg = extraArgs[0];
            const Type arg = stripCvRef(rawArg);
            const Type target = stripCvRef(lhs);
            if (lhs.isReference) {
                if (arg == target) {
                    return true;
                }
                if (target.isArithmetic() && arg.isArithmetic() && (lhs.isPointeeConst || lhs.isRvalueRef)) {
                    return true;
                }
                return false;
            }
            if (isScalarLike(target)) {
                if (target.isPointer() && arg.isPointer()) {
                    return true;
                }
                if (target.isArithmetic() && (arg.isArithmetic() || arg.base == BaseTypeKind::Enum)) {
                    return true;
                }
                if (target.base == BaseTypeKind::Enum && arg == target) {
                    return true;
                }
                return false;
            }
            const StructDecl* sd = findRecord(target);
            if (sd != nullptr && arg.base == BaseTypeKind::Struct && arg.structName == sd->qualifiedName && !arg.isPointer()) {
                const bool isMove = rawArg.isRvalueRef || (!rawArg.isReference);
                return sd->isPodForLayout && !sd->isPolymorphic
                    && (isMove ? !sd->moveCtorDeleted : !sd->copyCtorDeleted);
            }
        }
        return false;
    }
    case TypeTraitKind::IsTriviallyAssignable: {
        if (!lhs.isReference || lhs.isRvalueRef || lhs.isPointeeConst) {
            return false;
        }
        const Type target = stripCvRef(lhs);
        const Type src = stripCvRef(rhs);
        if (isScalarLike(target)) {
            if (target.isPointer() && src.isPointer()) {
                return true;
            }
            if (target.isArithmetic() && (src.isArithmetic() || src.base == BaseTypeKind::Enum)) {
                return true;
            }
            return target == src;
        }
        const StructDecl* sd = findRecord(target);
        return sd != nullptr && src.base == BaseTypeKind::Struct && src.structName == sd->qualifiedName
            && !src.isPointer() && sd->isPodForLayout && !sd->isPolymorphic && !sd->copyAssignDeleted;
    }
    case TypeTraitKind::HasUniqueObjectRepresentations:
        return hasUniqueRepr(hasUniqueRepr, lhs);
    case TypeTraitKind::IsLayoutCompatible:
        return isLayoutCompat(isLayoutCompat, lhs, rhs);
    case TypeTraitKind::IsPointerInterconvertibleBaseOf: {
        const StructDecl* baseSd = findRecord(lhs);
        const StructDecl* derSd = findRecord(rhs);
        if (baseSd == nullptr || derSd == nullptr || baseSd->isUnion || derSd->isUnion) {
            return false;
        }
        if (baseSd->isPolymorphic || derSd->isPolymorphic || !baseSd->virtualBases.empty() || !derSd->virtualBases.empty()) {
            return false;
        }
        uint64_t off = 0;
        bool ambig = false;
        AccessSpecifier acc = AccessSpecifier::Public;
        return findBaseSubobjectOffset(derSd->qualifiedName, baseSd->qualifiedName, off, ambig, acc)
            && !ambig && off == 0;
    }
    case TypeTraitKind::IsImplicitLifetime: {
        if (lhs.isReference || (lhs.base == BaseTypeKind::Void && !lhs.isPointer())
            || (lhs.base == BaseTypeKind::Function && !lhs.isPointer())) {
            return false;
        }
        if (lhs.isArray() || isScalarLike(lhs)) {
            return true;
        }
        const StructDecl* sd = findRecord(lhs);
        if (sd == nullptr || sd->isForwardDecl) {
            return false;
        }
        const bool trivialDtor = (sd->destructor == nullptr || (sd->destructor->isDefaulted && !sd->destructor->isDeleted));
        return trivialDtor && !sd->isPolymorphic && !sd->hasUserDeclaredCtor
            && (sd->bases.empty() || sd->isPodForLayout);
    }
    case TypeTraitKind::ReferenceConstructsFromTemporary:
    case TypeTraitKind::ReferenceConvertsFromTemporary:
    case TypeTraitKind::ReferenceBindsToTemporary: {
        if (!lhs.isReference || (!lhs.isPointeeConst && !lhs.isRvalueRef)) {
            return false;
        }
        const Type target = stripCvRef(lhs);
        const Type src = stripCvRef(rhs);
        if (target == src) {
            return false;
        }
        if (target.base == BaseTypeKind::Struct && src.base == BaseTypeKind::Struct
            && !target.isPointer() && !src.isPointer()
            && isDerivedFrom(src.structName, target.structName)) {
            return false;
        }
        if (target.isArithmetic() && (src.isArithmetic() || src.base == BaseTypeKind::Enum)) {
            return true;
        }
        if (target.isPointer() && (src.isPointer() || src.base == BaseTypeKind::NullPtr)) {
            return true;
        }
        return false;
    }
    case TypeTraitKind::IsFunction:
        return lhs.base == BaseTypeKind::Function && !lhs.isPointer() && !lhs.isReference && !lhs.isArray();
    case TypeTraitKind::IsSame:
        return lhs == rhs;
    case TypeTraitKind::IsConvertible:
    case TypeTraitKind::IsNothrowConvertible: {
        const bool needNothrow = (kind == TypeTraitKind::IsNothrowConvertible);
        const bool fromVoid = (lhs.base == BaseTypeKind::Void && !lhs.isPointer() && !lhs.isReference);
        const bool toVoid = (rhs.base == BaseTypeKind::Void && !rhs.isPointer() && !rhs.isReference);
        if (toVoid) {
            return true;
        }
        if (fromVoid) {
            return false;
        }
        if ((rhs.isArray() || rhs.base == BaseTypeKind::Function) && !rhs.isPointer() && !rhs.isReference) {
            return false;
        }
        if (lhs == rhs) {
            return true;
        }
        const Type fromPlain = stripCvRef(lhs);
        const Type toPlain = stripCvRef(rhs);
        if (rhs.isReference) {
            if (fromPlain == toPlain) {
                if (!rhs.isRvalueRef && !rhs.isPointeeConst && lhs.isPointeeConst) {
                    return false;
                }
                if (!rhs.isRvalueRef && !rhs.isPointeeConst && !lhs.isReference) {
                    return false;
                }
                if (rhs.isRvalueRef && lhs.isReference && !lhs.isRvalueRef) {
                    return false;
                }
                return true;
            }
            if (fromPlain.base == BaseTypeKind::Struct && toPlain.base == BaseTypeKind::Struct
                && !fromPlain.isPointer() && !toPlain.isPointer()
                && isDerivedFrom(fromPlain.structName, toPlain.structName)) {
                return rhs.isPointeeConst || rhs.isRvalueRef || (lhs.isReference && !lhs.isRvalueRef);
            }
            if (rhs.isPointeeConst || rhs.isRvalueRef) {
                return evaluateTypeTrait(
                    needNothrow ? TypeTraitKind::IsNothrowConvertible : TypeTraitKind::IsConvertible,
                    lhs, toPlain, { });
            }
            return false;
        }
        if (fromPlain == toPlain && !toPlain.isPointer()) {
            const StructDecl* sd = findRecord(toPlain);
            if (sd == nullptr) {
                return true;
            }
            const bool isMove = lhs.isRvalueRef || !lhs.isReference;
            if (isMove && !sd->moveCtorDeleted) {
                for (const FunctionDecl* c : sd->methods) {
                    if (c != nullptr && c->isConstructor && c->params.size() == 1 && c->params[0].richType.isRvalueRef
                        && !c->isExplicit && !c->isDeleted) {
                        return !needNothrow || c->isNoexcept;
                    }
                }
                return true;
            }
            if (!sd->copyCtorDeleted) {
                for (const FunctionDecl* c : sd->methods) {
                    if (c != nullptr && c->isConstructor && c->params.size() == 1 && c->params[0].richType.isReference
                        && !c->params[0].richType.isRvalueRef && !c->isExplicit && !c->isDeleted) {
                        return !needNothrow || c->isNoexcept;
                    }
                }
                return true;
            }
            return false;
        }
        if (toPlain.isArithmetic() && fromPlain.isArithmetic()) {
            return true;
        }
        if (toPlain.isArithmetic() && fromPlain.base == BaseTypeKind::Enum && !fromPlain.isPointer()) {
            const EnumDecl* ed = findEnum(fromPlain);
            return ed != nullptr && !ed->isScoped;
        }
        if (toPlain.base == BaseTypeKind::Bool && !toPlain.isPointer()
            && (fromPlain.isPointer() || fromPlain.base == BaseTypeKind::NullPtr)) {
            return true;
        }
        if (toPlain.isPointer()) {
            if (fromPlain.base == BaseTypeKind::NullPtr) {
                return true;
            }
            if (fromPlain.isArray() && !fromPlain.isPointer()) {
                Type decayed = fromPlain;
                decayed.arrayLength = 0;
                decayed.isUnboundedArray = false;
                ++decayed.pointerDepth;
                return evaluateTypeTrait(kind, decayed, rhs, { });
            }
            if (fromPlain.isPointer()) {
                if (toPlain.base == BaseTypeKind::Void && toPlain.pointerDepth == 1) {
                    return true;
                }
                if (fromPlain.base == BaseTypeKind::Struct && toPlain.base == BaseTypeKind::Struct
                    && fromPlain.pointerDepth == toPlain.pointerDepth
                    && isDerivedFrom(fromPlain.structName, toPlain.structName)) {
                    return true;
                }
                return fromPlain.base == toPlain.base && fromPlain.structName == toPlain.structName
                    && fromPlain.pointerDepth == toPlain.pointerDepth;
            }
        }
        // [ISO/IEC 14882:2024 §12.2.4.2] Implicit conversion permits at most one user-defined conversion.
        if (!typeTraitInUserDefined_) {
            struct UserDefinedConvGuard {
                bool& active;
                explicit UserDefinedConvGuard(bool& a)
                    : active(a)
                {
                    active = true;
                }
                ~UserDefinedConvGuard() { active = false; }
            };
            const UserDefinedConvGuard udcGuard(typeTraitInUserDefined_);
            if (const StructDecl* toSd = findRecord(toPlain)) {
                if (fromPlain.base == BaseTypeKind::Struct && !fromPlain.isPointer()
                    && isDerivedFrom(fromPlain.structName, toSd->qualifiedName)) {
                    return !toSd->copyCtorDeleted || !toSd->moveCtorDeleted;
                }
                for (const FunctionDecl* c : toSd->methods) {
                    if (c == nullptr || !c->isConstructor || c->isExplicit || c->isDeleted || c->params.size() != 1) {
                        continue;
                    }
                    if (stripCvRef(c->params[0].richType) == toPlain) {
                        continue;
                    }
                    if (evaluateTypeTrait(kind, lhs, c->params[0].richType, { })) {
                        return !needNothrow || c->isNoexcept;
                    }
                }
            }
            if (const StructDecl* fromSd = findRecord(fromPlain)) {
                for (const FunctionDecl* m : fromSd->methods) {
                    if (m == nullptr || m->isExplicit || m->isDeleted || !m->params.empty()) {
                        continue;
                    }
                    if (m->name.starts_with("operator ") && evaluateTypeTrait(kind, m->returnRichType, rhs, { })) {
                        return !needNothrow || m->isNoexcept;
                    }
                }
            }
        }
        return false;
    }
    case TypeTraitKind::IsConstructible:
    case TypeTraitKind::IsNothrowConstructible: {
        const bool needNothrow = (kind == TypeTraitKind::IsNothrowConstructible);
        if ((lhs.base == BaseTypeKind::Void || lhs.base == BaseTypeKind::Function)
            && !lhs.isPointer() && !lhs.isReference) {
            return false;
        }
        if (lhs.isUnboundedArray && !lhs.isPointer() && !lhs.isReference) {
            return false;
        }
        const Type target = stripCvRef(lhs);
        if (const StructDecl* sd = findRecord(target); sd != nullptr && (sd->isForwardDecl || sd->isAbstract)) {
            if (!lhs.isReference) {
                return false;
            }
        }
        if (extraArgs.empty()) {
            if (lhs.isReference) {
                return false;
            }
            if (lhs.isArray() && !lhs.isPointer()) {
                Type elem = lhs;
                elem.arrayLength = 0;
                return evaluateTypeTrait(kind, elem, { }, { });
            }
            if (isScalarLike(lhs)) {
                return true;
            }
            const StructDecl* sd = findRecord(lhs);
            if (sd == nullptr || sd->isForwardDecl || sd->isAbstract || sd->defaultCtorDeleted) {
                return false;
            }
            if (sd->hasUserDeclaredCtor) {
                for (const FunctionDecl* c : sd->methods) {
                    if (c == nullptr || !c->isConstructor || c->isDeleted) {
                        continue;
                    }
                    const bool zeroCallable = c->params.empty()
                        || (c->params[0].defaultValue != nullptr);
                    if (zeroCallable) {
                        return !needNothrow || c->isNoexcept;
                    }
                }
                return false;
            }
            return true;
        }
        if (extraArgs.size() == 1) {
            const Type rawArg = extraArgs[0];
            const Type argPlain = stripCvRef(rawArg);
            if (lhs.isReference) {
                return evaluateTypeTrait(
                    needNothrow ? TypeTraitKind::IsNothrowConvertible : TypeTraitKind::IsConvertible,
                    rawArg, lhs, { });
            }
            if (isScalarLike(target)) {
                if (evaluateTypeTrait(
                        needNothrow ? TypeTraitKind::IsNothrowConvertible : TypeTraitKind::IsConvertible,
                        rawArg, target, { })) {
                    return true;
                }
                if (target.isArithmetic() && argPlain.base == BaseTypeKind::Enum && !argPlain.isPointer()) {
                    return true;
                }
                if (target.base == BaseTypeKind::Enum && argPlain.isArithmetic()) {
                    return true;
                }
                return false;
            }
            // [ISO/IEC 14882:2024 §9.4.2] Parenthesized initialization of bounded arrays with 1 argument.
            if (target.isArray() && !target.isPointer() && !lhs.isReference) {
                if (extraArgs.size() > target.arrayLength) {
                    return false;
                }
                Type elemT = target;
                if (tu_ != nullptr && tu_->typeSystem != nullptr && elemT.canonicalType.isValid()
                    && tu_->typeSystem->kindOf(elemT.canonicalType) == TypeNodeKind::Array) {
                    elemT = tu_->typeSystem->toLegacyType(tu_->typeSystem->nodeOf(elemT.canonicalType.id).elementType);
                } else {
                    elemT.arrayLength = 0;
                    elemT.isUnboundedArray = false;
                    elemT.canonicalType = QualType { };
                }
                if (!evaluateTypeTrait(kind, elemT, { }, { rawArg })) {
                    return false;
                }
                if (extraArgs.size() < target.arrayLength && !evaluateTypeTrait(kind, elemT, { }, { })) {
                    return false;
                }
                return true;
            }
            const StructDecl* sd = findRecord(target);
            if (sd == nullptr) {
                return false;
            }
            if (argPlain == target && !argPlain.isPointer()) {
                const bool isMove = rawArg.isRvalueRef || !rawArg.isReference;
                if (isMove ? sd->moveCtorDeleted : sd->copyCtorDeleted) {
                    return false;
                }
                if (!needNothrow) {
                    return true;
                }
                for (const FunctionDecl* c : sd->methods) {
                    if (c != nullptr && c->isConstructor && c->params.size() == 1 && !c->isDeleted) {
                        const bool pIsRval = c->params[0].richType.isRvalueRef;
                        const bool pIsLval = c->params[0].richType.isReference && !pIsRval;
                        if ((isMove && pIsRval) || (!isMove && pIsLval)) {
                            return c->isNoexcept;
                        }
                    }
                }
                return true;
            }
            for (const FunctionDecl* c : sd->methods) {
                if (c == nullptr || !c->isConstructor || c->isDeleted || c->params.empty()) {
                    continue;
                }
                if (c->params.size() == 1 || (c->params.size() > 1 && c->params[1].defaultValue != nullptr)) {
                    if (evaluateTypeTrait(
                            needNothrow ? TypeTraitKind::IsNothrowConvertible : TypeTraitKind::IsConvertible,
                            rawArg, c->params[0].richType, { })) {
                        return !needNothrow || c->isNoexcept;
                    }
                }
            }
            // [ISO/IEC 14882:2024 §9.4.2] Fall back to P0960R3 parenthesized aggregate init for 1 argument.
            if (!sd->isForwardDecl && !sd->isAbstract && !sd->hasUserDeclaredCtor && !sd->isPolymorphic) {
                bool isAgg = true;
                std::vector<Type> aggElems;
                std::vector<bool> hasDefInit;
                for (const BaseClassSpec& bs : sd->bases) {
                    if (bs.isVirtual || bs.access != AccessSpecifier::Public) {
                        isAgg = false;
                        break;
                    }
                    Type bT { };
                    bT.base = BaseTypeKind::Struct;
                    bT.structName = bs.baseName;
                    aggElems.push_back(std::move(bT));
                    hasDefInit.push_back(false);
                }
                const size_t ownStart = std::min(sd->ownFieldStartIndex, sd->fields.size());
                const size_t ownEnd = std::min(sd->ownFieldEndIndex, sd->fields.size());
                for (size_t fi = ownStart; isAgg && fi < ownEnd; ++fi) {
                    if (sd->fields[fi].access != AccessSpecifier::Public) {
                        isAgg = false;
                        break;
                    }
                    aggElems.push_back(sd->fields[fi].type);
                    hasDefInit.push_back(sd->fields[fi].defaultInit != nullptr);
                }
                if (isAgg && (sd->isUnion ? extraArgs.size() <= 1u : extraArgs.size() <= aggElems.size())) {
                    if (!aggElems.empty()) {
                        const Type& e0 = aggElems[0];
                        const bool ok0 = (e0.base == BaseTypeKind::Struct || e0.isArray())
                            ? evaluateTypeTrait(kind, e0, { }, { rawArg })
                            : evaluateTypeTrait(
                                  needNothrow ? TypeTraitKind::IsNothrowConvertible : TypeTraitKind::IsConvertible,
                                  rawArg,
                                  e0,
                                  { });
                        if (ok0) {
                            bool tailOk = true;
                            if (!sd->isUnion) {
                                for (size_t j = 1u; j < aggElems.size(); ++j) {
                                    if (!hasDefInit[j] && !evaluateTypeTrait(kind, aggElems[j], { }, { })) {
                                        tailOk = false;
                                        break;
                                    }
                                }
                            }
                            if (tailOk) {
                                return true;
                            }
                        }
                    }
                }
            }
            return false;
        }
        // [ISO/IEC 14882:2024 §9.4.2] Parenthesized initialization of bounded arrays with multiple arguments.
        if (target.isArray() && !target.isPointer() && !lhs.isReference) {
            if (extraArgs.size() > target.arrayLength) {
                return false;
            }
            Type elemT = target;
            if (tu_ != nullptr && tu_->typeSystem != nullptr && elemT.canonicalType.isValid()
                && tu_->typeSystem->kindOf(elemT.canonicalType) == TypeNodeKind::Array) {
                elemT = tu_->typeSystem->toLegacyType(tu_->typeSystem->nodeOf(elemT.canonicalType.id).elementType);
            } else {
                elemT.arrayLength = 0;
                elemT.isUnboundedArray = false;
                elemT.canonicalType = QualType { };
            }
            for (const Type& ea : extraArgs) {
                if (!evaluateTypeTrait(kind, elemT, { }, { ea })) {
                    return false;
                }
            }
            if (extraArgs.size() < target.arrayLength && !evaluateTypeTrait(kind, elemT, { }, { })) {
                return false;
            }
            return true;
        }
        const StructDecl* sd = findRecord(target);
        if (sd == nullptr || sd->isForwardDecl || sd->isAbstract) {
            return false;
        }
        for (const FunctionDecl* c : sd->methods) {
            if (c == nullptr || !c->isConstructor || c->isDeleted) {
                continue;
            }
            if (extraArgs.size() > c->params.size()) {
                continue;
            }
            bool ok = true;
            for (size_t i = 0; i < extraArgs.size(); ++i) {
                if (!evaluateTypeTrait(
                        needNothrow ? TypeTraitKind::IsNothrowConvertible : TypeTraitKind::IsConvertible,
                        extraArgs[i], c->params[i].richType, { })) {
                    ok = false;
                    break;
                }
            }
            if (ok && (extraArgs.size() == c->params.size() || c->params[extraArgs.size()].defaultValue != nullptr)) {
                return !needNothrow || c->isNoexcept;
            }
        }
        // [ISO/IEC 14882:2024 §9.4.2] Fall back to P0960R3 parenthesized aggregate init for multiple arguments.
        if (!sd->hasUserDeclaredCtor && !sd->isPolymorphic && !sd->isUnion) {
            bool isAgg = true;
            std::vector<Type> aggElems;
            std::vector<bool> hasDefInit;
            for (const BaseClassSpec& bs : sd->bases) {
                if (bs.isVirtual || bs.access != AccessSpecifier::Public) {
                    isAgg = false;
                    break;
                }
                Type bT { };
                bT.base = BaseTypeKind::Struct;
                bT.structName = bs.baseName;
                aggElems.push_back(std::move(bT));
                hasDefInit.push_back(false);
            }
            const size_t ownStart = std::min(sd->ownFieldStartIndex, sd->fields.size());
            const size_t ownEnd = std::min(sd->ownFieldEndIndex, sd->fields.size());
            for (size_t fi = ownStart; isAgg && fi < ownEnd; ++fi) {
                if (sd->fields[fi].access != AccessSpecifier::Public) {
                    isAgg = false;
                    break;
                }
                aggElems.push_back(sd->fields[fi].type);
                hasDefInit.push_back(sd->fields[fi].defaultInit != nullptr);
            }
            if (isAgg && extraArgs.size() <= aggElems.size()) {
                bool allOk = true;
                for (size_t i = 0; i < extraArgs.size(); ++i) {
                    const Type& eT = aggElems[i];
                    const bool elemOk = (eT.base == BaseTypeKind::Struct || eT.isArray())
                        ? evaluateTypeTrait(kind, eT, { }, { extraArgs[i] })
                        : evaluateTypeTrait(
                              needNothrow ? TypeTraitKind::IsNothrowConvertible : TypeTraitKind::IsConvertible,
                              extraArgs[i],
                              eT,
                              { });
                    if (!elemOk) {
                        allOk = false;
                        break;
                    }
                }
                if (allOk) {
                    for (size_t j = extraArgs.size(); j < aggElems.size(); ++j) {
                        if (!hasDefInit[j] && !evaluateTypeTrait(kind, aggElems[j], { }, { })) {
                            allOk = false;
                            break;
                        }
                    }
                }
                if (allOk) {
                    return true;
                }
            }
        }
        return false;
    }
    case TypeTraitKind::IsAssignable:
    case TypeTraitKind::IsNothrowAssignable: {
        const bool needNothrow = (kind == TypeTraitKind::IsNothrowAssignable);
        const Type target = stripCvRef(lhs);
        const Type src = stripCvRef(rhs);
        if (target.base == BaseTypeKind::Void || target.base == BaseTypeKind::Function || target.isArray()) {
            if (!target.isPointer()) {
                return false;
            }
        }
        if (lhs.isPointeeConst || (lhs.isConst && !lhs.isReference)) {
            return false;
        }
        if (isScalarLike(target)) {
            if (!lhs.isReference || lhs.isRvalueRef) {
                return false;
            }
            return evaluateTypeTrait(
                needNothrow ? TypeTraitKind::IsNothrowConvertible : TypeTraitKind::IsConvertible,
                rhs, target, { });
        }
        const StructDecl* sd = findRecord(target);
        if (sd == nullptr || sd->isForwardDecl) {
            return false;
        }
        if (target == src && !src.isPointer()) {
            const bool isMove = rhs.isRvalueRef || !rhs.isReference;
            if (isMove ? sd->moveAssignDeleted : sd->copyAssignDeleted) {
                return false;
            }
            for (const FunctionDecl* m : sd->methods) {
                if (m != nullptr && m->name == "operator=" && m->params.size() == 1 && !m->isDeleted) {
                    const bool pIsRval = m->params[0].richType.isRvalueRef;
                    const bool pIsLval = m->params[0].richType.isReference && !pIsRval;
                    if ((isMove && pIsRval) || (!isMove && pIsLval)) {
                        return !needNothrow || m->isNoexcept;
                    }
                }
            }
            return true;
        }
        for (const FunctionDecl* m : sd->methods) {
            if (m == nullptr || m->name != "operator=" || m->params.size() != 1 || m->isDeleted) {
                continue;
            }
            if (evaluateTypeTrait(
                    needNothrow ? TypeTraitKind::IsNothrowConvertible : TypeTraitKind::IsConvertible,
                    rhs, m->params[0].richType, { })) {
                return !needNothrow || m->isNoexcept;
            }
        }
        return false;
    }
    case TypeTraitKind::IsDestructible:
    case TypeTraitKind::IsNothrowDestructible: {
        const bool needNothrow = (kind == TypeTraitKind::IsNothrowDestructible);
        if (lhs.isReference) {
            return true;
        }
        if ((lhs.base == BaseTypeKind::Void || lhs.base == BaseTypeKind::Function || lhs.isUnboundedArray)
            && !lhs.isPointer()) {
            return false;
        }
        if (lhs.isArray() && !lhs.isPointer()) {
            Type elem = lhs;
            elem.arrayLength = 0;
            return evaluateTypeTrait(kind, elem, { }, { });
        }
        if (isScalarLike(lhs)) {
            return true;
        }
        const StructDecl* sd = findRecord(lhs);
        if (sd == nullptr || sd->isForwardDecl) {
            return false;
        }
        if (sd->destructor != nullptr) {
            if (sd->destructor->isDeleted || sd->destructor->access == AccessSpecifier::Private) {
                return false;
            }
            if (needNothrow && !sd->destructor->isDefaulted && !sd->destructor->isNoexcept) {
                return false;
            }
        }
        return true;
    }
    }
    return false;
}

bool Sema::findBaseSubobjectOffset(
    const std::string& derivedStruct,
    const std::string& baseStruct,
    uint64_t& outOffset,
    bool& outAmbiguous,
    AccessSpecifier& outAccess) const
{
    outOffset = 0;
    outAmbiguous = false;
    outAccess = AccessSpecifier::Public;
    if (derivedStruct.empty() || baseStruct.empty()) {
        return false;
    }
    if (derivedStruct == baseStruct) {
        return true;
    }
    const auto sit = structs_.find(derivedStruct);
    if (sit == structs_.end() || sit->second == nullptr) {
        return false;
    }
    const StructDecl* sd = sit->second;

    size_t matchCount = 0;
    uint64_t foundOffset = 0;
    AccessSpecifier foundAccess = AccessSpecifier::Public;
    for (const BaseSubobjectInfo& sub : sd->baseSubobjects) {
        if (sub.baseQualifiedName == baseStruct) {
            ++matchCount;
            if (matchCount == 1) {
                foundOffset = sub.offsetBytes;
                foundAccess = sub.effectiveAccess;
            } else if (foundOffset != sub.offsetBytes) {
                outAmbiguous = true;
                return false;
            } else {
                outAmbiguous = true;
                return false;
            }
        }
    }
    for (const BaseSubobjectInfo& vb : sd->virtualBases) {
        if (vb.baseQualifiedName == baseStruct) {
            if (matchCount > 0) {
                outAmbiguous = true;
                return false;
            }
            ++matchCount;
            foundOffset = vb.offsetBytes;
            foundAccess = vb.effectiveAccess;
        }
    }
    if (matchCount == 0) {
        return false;
    }
    outOffset = foundOffset;
    outAccess = foundAccess;
    return true;
}

bool Sema::resolveFieldLookup(
    const StructDecl* sd,
    const std::string& memberName,
    StructField& outField,
    bool& outAmbiguous) const
{
    outAmbiguous = false;
    if (sd == nullptr || memberName.empty()) {
        return false;
    }

    // [ISO/IEC 14882:2024 §6.5.2] Qualified member lookup through base class or base alias.
    if (const size_t qualSep = memberName.rfind("::"); qualSep != std::string::npos) {
        const std::string qual = memberName.substr(0, qualSep);
        const std::string leaf = memberName.substr(qualSep + 2);
        if (qual.empty() || leaf.empty()) {
            return false;
        }
        std::string targetStructName;
        auto tryAliasStruct = [&](const std::string& key) -> bool {
            const auto ait = aliases_.find(key);
            if (ait != aliases_.end() && ait->second.base == BaseTypeKind::Struct
                && !ait->second.isPointer() && !ait->second.isReference
                && structs_.contains(ait->second.structName)) {
                targetStructName = ait->second.structName;
                return true;
            }
            return false;
        };
        if (!tryAliasStruct(sd->qualifiedName + "::" + qual)) {
            for (const BaseSubobjectInfo& sub : sd->baseSubobjects) {
                if (tryAliasStruct(sub.baseQualifiedName + "::" + qual)) {
                    break;
                }
            }
        }
        if (targetStructName.empty()) {
            if (const auto sit = structs_.find(qual); sit != structs_.end() && sit->second != nullptr) {
                targetStructName = sit->second->qualifiedName;
            } else {
                tryAliasStruct(qual);
            }
        }
        if (targetStructName.empty()) {
            if (qual == sd->qualifiedName || qual == sd->name || qual == leafName(sd->qualifiedName)) {
                targetStructName = sd->qualifiedName;
            } else {
                for (const BaseSubobjectInfo& sub : sd->baseSubobjects) {
                    if (qual == sub.baseQualifiedName || qual == leafName(sub.baseQualifiedName)) {
                        targetStructName = sub.baseQualifiedName;
                        break;
                    }
                }
            }
        }
        if (targetStructName.empty()) {
            for (const BaseSubobjectInfo& vb : sd->virtualBases) {
                if (qual == vb.baseQualifiedName || qual == leafName(vb.baseQualifiedName)) {
                    targetStructName = vb.baseQualifiedName;
                    break;
                }
            }
        }
        const auto tit = structs_.find(targetStructName);
        if (tit == structs_.end() || tit->second == nullptr) {
            return false;
        }
        if (targetStructName == sd->qualifiedName) {
            return resolveFieldLookup(sd, leaf, outField, outAmbiguous);
        }
        uint64_t baseOffset = 0;
        AccessSpecifier baseAccess = AccessSpecifier::Public;
        bool baseAmbig = false;
        if (!findBaseSubobjectOffset(sd->qualifiedName, targetStructName, baseOffset, baseAmbig, baseAccess)) {
            if (baseAmbig) {
                outAmbiguous = true;
            }
            return false;
        }
        StructField baseField;
        bool baseFieldAmbig = false;
        if (!resolveFieldLookup(tit->second, leaf, baseField, baseFieldAmbig)) {
            if (baseFieldAmbig) {
                outAmbiguous = true;
            }
            return false;
        }
        outField = baseField;
        outField.offsetBytes += baseOffset;
        if (outField.ownerStruct.empty()) {
            outField.ownerStruct = targetStructName;
        }
        return true;
    }

    // 1. [ISO/IEC 14882:2024 §6.5.2] Own fields hide base class fields of the same name.
    const size_t start = std::min(sd->ownFieldStartIndex, sd->fields.size());
    const size_t end = std::min(sd->ownFieldEndIndex, sd->fields.size());
    for (size_t i = start; i < end; ++i) {
        if (sd->fields[i].name == memberName) {
            outField = sd->fields[i];
            if (outField.ownerStruct.empty()) {
                outField.ownerStruct = sd->qualifiedName;
            }
            return true;
        }
    }

    // 2. Search inherited fields across non-virtual and virtual base subobjects.
    size_t matchCount = 0;
    StructField winningField;
    for (size_t i = 0; i < sd->fields.size(); ++i) {
        if (i >= start && i < end) {
            continue;
        }
        const StructField& candidate = sd->fields[i];
        if (candidate.name == memberName) {
            if (matchCount == 0) {
                winningField = candidate;
                ++matchCount;
            } else if (candidate.offsetBytes != winningField.offsetBytes
                || candidate.ownerStruct != winningField.ownerStruct) {
                outAmbiguous = true;
                return false;
            }
        }
    }
    if (matchCount > 0) {
        // [ISO/IEC 14882:2024 §9.9] Member using-declarations apply their own class access specifier.
        for (const UsingDecl* mud : sd->memberUsings) {
            if (mud == nullptr || mud->isDirective || mud->name != memberName || mud->scopes.empty()) {
                continue;
            }
            std::string rawBase;
            for (size_t si = 0; si < mud->scopes.size(); ++si) {
                if (si > 0) {
                    rawBase.append("::");
                }
                rawBase.append(mud->scopes[si]);
            }
            if (rawBase == winningField.ownerStruct
                || rawBase == leafName(winningField.ownerStruct)
                || isDerivedFrom(rawBase, winningField.ownerStruct)) {
                winningField.access = mud->access;
                winningField.ownerStruct = sd->qualifiedName;
                break;
            }
        }
        outField = winningField;
        return true;
    }
    return false;
}

bool Sema::isFriendOf(const std::string& ownerStruct) const
{
    if (ownerStruct.empty()) {
        return true;
    }
    if (activeStruct_ == ownerStruct) {
        return true;
    }
    // [ISO/IEC 14882:2024 §11.8.8] Nested classes have member access to enclosing class members.
    if (!activeStruct_.empty() && activeStruct_.starts_with(ownerStruct + "::")) {
        return true;
    }
    // [ISO/IEC 14882:2024 §7.5.5.1/2] A lambda closure type declared in a member function is a member of that class.
    if (activeStruct_.starts_with("__lambda_")
        && std::find(activeNamespaces_.begin(), activeNamespaces_.end(), ownerStruct) != activeNamespaces_.end()) {
        return true;
    }
    // [ISO/IEC 14882:2024 §11.8/2] A local class declared in a member function has access to that class's members.
    if ((activeStruct_.starts_with("__local_") || activeStruct_.find("::__local_") != std::string::npos)
        && (std::find(activeNamespaces_.begin(), activeNamespaces_.end(), ownerStruct) != activeNamespaces_.end()
            || activeStruct_.starts_with(ownerStruct + "::")
            || activeFunction_.starts_with(ownerStruct + "::"))) {
        return true;
    }
    const auto it = structs_.find(ownerStruct);
    if (it == structs_.end() || it->second == nullptr) {
        return false;
    }
    const StructDecl* sd = it->second;
    const std::string fnLeaf = leafName(activeFunction_);
    auto stripTmplArgs = [](const std::string& s) -> std::string_view {
        const size_t searchFrom = operatorPrefixLen(s);
        const size_t pos = s.find('<', searchFrom);
        return (pos == std::string::npos) ? std::string_view(s) : std::string_view(s).substr(0u, pos);
    };
    const std::string_view fnBase = stripTmplArgs(fnLeaf);
    for (const std::string& fdecl : sd->friendDecls) {
        // [ISO/IEC 14882:2024 §11.8.8] Nested classes inherit enclosing-class friendship access.
        std::string cur = activeStruct_;
        while (!cur.empty()) {
            const std::string curLeaf = leafName(cur);
            const std::string_view curBase = stripTmplArgs(curLeaf);
            if (fdecl == cur || fdecl == curLeaf || fdecl == curBase) {
                return true;
            }
            const size_t sep = cur.rfind("::");
            if (sep == std::string::npos) {
                break;
            }
            cur.resize(sep);
        }
        if (!activeFunction_.empty() && (fdecl == activeFunction_ || fdecl == fnLeaf || fdecl == fnBase)) {
            return true;
        }
    }
    for (const FunctionDecl* ffn : sd->friendFunctions) {
        if (ffn == nullptr || activeFunction_.empty()) {
            continue;
        }
        const std::string_view ffnBase = stripTmplArgs(leafName(ffn->name));
        if (ffn->qualifiedName == activeFunction_ || ffn->name == activeFunction_
            || ffn->name == fnLeaf || ffnBase == fnBase) {
            return true;
        }
    }
    return false;
}

bool Sema::checkMemberAccess(
    const std::string& ownerStruct,
    AccessSpecifier access,
    SourceLocation loc,
    const std::string& detail) const
{
    if (access == AccessSpecifier::Public || ownerStruct.empty()) {
        return true;
    }
    if (isFriendOf(ownerStruct)) {
        return true;
    }
    if (access == AccessSpecifier::Protected && !activeStruct_.empty() && isDerivedFrom(activeStruct_, ownerStruct)) {
        return true;
    }
    diagnostics_.emitError(DiagnosticId::AccessViolation, loc, detail);
    return false;
}

bool Sema::layoutPolymorphicClass(StructDecl* sd)
{
    if (sd == nullptr) {
        return false;
    }
    if (sd->isForwardDecl) {
        return true;
    }

    // 1. Resolve all declared bases and validate inheritance constraints.
    if (sd->bases.empty() && !sd->baseStructName.empty()) {
        BaseClassSpec fallback;
        fallback.baseName = sd->baseStructName;
        fallback.access = sd->isClass ? AccessSpecifier::Private : AccessSpecifier::Public;
        sd->bases.push_back(std::move(fallback));
    }

    auto resolveBaseStruct = [&](std::string& ioName) -> StructDecl* {
        auto tryLookup = [&](const std::string& cand) -> StructDecl* {
            if (const auto bit = structs_.find(cand); bit != structs_.end() && bit->second != nullptr) {
                ioName = bit->second->qualifiedName;
                return bit->second;
            }
            if (const auto ait = aliases_.find(cand); ait != aliases_.end()
                && ait->second.base == BaseTypeKind::Struct && !ait->second.isPointer()
                && !ait->second.isReference && !ait->second.structName.empty()) {
                if (const auto bit = structs_.find(ait->second.structName); bit != structs_.end() && bit->second != nullptr) {
                    ioName = bit->second->qualifiedName;
                    return bit->second;
                }
            }
            return nullptr;
        };
        if (ioName.starts_with("::")) {
            return tryLookup(ioName.substr(2));
        }
        // [ISO/IEC 14882:2024 §6.5.2] Search enclosing scopes from innermost to outermost before global fallback.
        const size_t tmplPos = sd->qualifiedName.find('<');
        const std::string outerName = (tmplPos == std::string::npos) ? sd->qualifiedName : sd->qualifiedName.substr(0, tmplPos);
        size_t nsSep = outerName.rfind("::");
        while (nsSep != std::string::npos) {
            if (StructDecl* hit = tryLookup(outerName.substr(0, nsSep + 2) + ioName)) {
                return hit;
            }
            nsSep = (nsSep == 0) ? std::string::npos : outerName.rfind("::", nsSep - 1);
        }
        return tryLookup(ioName);
    };

    auto buildBaseNsHints = [&]() -> std::vector<std::string> {
        std::vector<std::string> baseNsHints;
        const size_t tmplPos = sd->qualifiedName.find('<');
        const std::string outerName = (tmplPos == std::string::npos) ? sd->qualifiedName : sd->qualifiedName.substr(0, tmplPos);
        const size_t nsSep = outerName.rfind("::");
        if (nsSep == std::string::npos) {
            return baseNsHints;
        }
        const std::string prefix = outerName.substr(0, nsSep);
        size_t pos = 0;
        while (pos < prefix.size()) {
            const size_t next = prefix.find("::", pos);
            if (next == std::string::npos) {
                baseNsHints.push_back(prefix.substr(pos));
                break;
            }
            if (next > pos) {
                baseNsHints.push_back(prefix.substr(pos, next - pos));
            }
            pos = next + 2;
        }
        return baseNsHints;
    };

    std::vector<StructDecl*> directBases;
    directBases.reserve(sd->bases.size());
    for (BaseClassSpec& bs : sd->bases) {
        if (bs.baseType.hasTemplateArgs || !bs.baseType.templateArgs.empty()) {
            const Type resolvedBase = resolveType(bs.baseType, buildBaseNsHints());
            bs.baseName = resolvedBase.structName;
        }
        StructDecl* baseSd = resolveBaseStruct(bs.baseName);
        if (baseSd == nullptr) {
            // [ISO/IEC 14882:2024 §11.7.1] Resolve type-alias base specifiers (e.g. true_type/false_type).
            const Type resolvedBase = resolveType(bs.baseType, buildBaseNsHints());
            if (resolvedBase.base == BaseTypeKind::Struct && !resolvedBase.structName.empty()) {
                bs.baseName = resolvedBase.structName;
                baseSd = resolveBaseStruct(bs.baseName);
            }
        }
        if (baseSd == nullptr) {
            diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, sd->location, bs.baseName);
            return false;
        }
        if (baseSd == sd) {
            diagnostics_.emitError(DiagnosticId::OverrideError, sd->location, bs.baseName);
            return false;
        }
        if (baseSd->isFinal || baseSd->isUnion) {
            diagnostics_.emitError(DiagnosticId::OverrideError, sd->location, baseSd->qualifiedName);
            return false;
        }
        if (instantiatingStructs_.contains(baseSd)) {
            deferredRelayoutDependents_[baseSd].push_back(sd);
        }
        if (!layoutStruct(baseSd)) {
            return false;
        }
        bs.baseName = baseSd->qualifiedName;
        directBases.push_back(baseSd);
    }
    if (!sd->bases.empty()) {
        sd->baseStructName = sd->bases[0].baseName;
    }

    // 2. Collect virtual bases and compute virtual/polymorphic status before offset calculation.
    std::vector<std::string> vbaseOrder;
    std::unordered_set<std::string> vbaseSeen;
    collectVirtualBasesPreOrder(sd, structs_, vbaseSeen, vbaseOrder);

    bool anyVirtualMethods = false;
    for (const FunctionDecl* m : sd->methods) {
        if (m != nullptr && (m->isVirtual || m->isOverride || m->isPureVirtual)) {
            anyVirtualMethods = true;
            break;
        }
    }
    bool basePolymorphic = false;
    bool allBasesEmpty = true;
    for (size_t i = 0; i < directBases.size(); ++i) {
        if (directBases[i]->isPolymorphic) {
            basePolymorphic = true;
        }
        if (!directBases[i]->isEmpty || sd->bases[i].isVirtual) {
            allBasesEmpty = false;
        }
    }
    sd->isPolymorphic = anyVirtualMethods || basePolymorphic;

    bool ownNonZeroFields = false;
    bool allPublicOwn = true;
    bool hasDefaultMemberInit = false;
    const auto ownIt = declaredOwnFields_.find(sd);
    const std::vector<StructField>& checkOwnFields = (ownIt != declaredOwnFields_.end()) ? ownIt->second : sd->fields;
    for (const StructField& f : checkOwnFields) {
        if (f.access != AccessSpecifier::Public) {
            allPublicOwn = false;
        }
        if (f.defaultInit != nullptr) {
            hasDefaultMemberInit = true;
        }
        if (f.bitfieldWidth != nullptr) {
            int64_t bw = 1;
            if (evalConstExpr(f.bitfieldWidth, bw) && bw > 0) {
                ownNonZeroFields = true;
            }
        } else {
            ownNonZeroFields = true;
        }
    }
    sd->isEmpty = !sd->isUnion && !sd->isPolymorphic && vbaseOrder.empty() && allBasesEmpty && !ownNonZeroFields;
    sd->isPodForLayout = !sd->isPolymorphic && vbaseOrder.empty() && sd->bases.empty() && allPublicOwn && !hasDefaultMemberInit;

    // 3. Identify primary polymorphic base (Itanium C++ ABI §2.4).
    int64_t primaryBaseIdx = -1;
    for (size_t i = 0; i < directBases.size(); ++i) {
        if (sd->bases[i].isVirtual) {
            continue;
        }
        const bool baseHasVptr = directBases[i]->isPolymorphic || !directBases[i]->virtualBases.empty();
        if (baseHasVptr) {
            primaryBaseIdx = static_cast<int64_t>(i);
            break;
        }
    }

    sd->vtableMethods.clear();
    if (primaryBaseIdx >= 0) {
        sd->vtableMethods = directBases[static_cast<size_t>(primaryBaseIdx)]->vtableMethods;
    }

    auto paramsMatchResolved = [&](const std::vector<ParamDecl>& lhs, const std::vector<ParamDecl>& rhs) -> bool {
        if (lhs.size() != rhs.size()) {
            return false;
        }
        if (classParamsMatch(lhs, rhs)) {
            return true;
        }
        const auto savedNs = activeNamespaces_;
        const std::string savedStruct = activeStruct_;
        const size_t tmplPos = sd->qualifiedName.find('<');
        const std::string outerName = (tmplPos == std::string::npos) ? sd->qualifiedName : sd->qualifiedName.substr(0, tmplPos);
        std::vector<std::string> nsStack;
        if (const size_t sep = outerName.rfind("::"); sep != std::string::npos) {
            size_t pos = 0;
            const std::string prefix = outerName.substr(0, sep);
            while (pos < prefix.size()) {
                const size_t next = prefix.find("::", pos);
                if (next == std::string::npos) {
                    nsStack.push_back(prefix.substr(pos));
                    break;
                }
                nsStack.push_back(prefix.substr(pos, next - pos));
                pos = next + 2;
            }
        }
        activeNamespaces_ = std::move(nsStack);
        activeStruct_ = sd->qualifiedName;
        auto resolveWithBases = [&](const Type& rawT) -> Type {
            if (rawT.base == BaseTypeKind::Struct && !rawT.isPointer() && !structs_.contains(rawT.structName)
                && rawT.structName.find("::") == std::string::npos) {
                for (const StructDecl* bSd : directBases) {
                    if (bSd == nullptr) {
                        continue;
                    }
                    if (const auto ait = aliases_.find(bSd->qualifiedName + "::" + rawT.structName); ait != aliases_.end()) {
                        return ait->second;
                    }
                }
            }
            return resolveType(rawT, activeNamespaces_);
        };
        bool ok = true;
        for (size_t i = 0; i < lhs.size(); ++i) {
            const Type lt = resolveWithBases(lhs[i].richType);
            const Type rt = resolveWithBases(rhs[i].richType);
            if (!(lt == rt)) {
                ok = false;
                break;
            }
        }
        activeNamespaces_ = savedNs;
        activeStruct_ = savedStruct;
        return ok;
    };

    auto matchesAnyBaseVirtual = [&](const FunctionDecl* method) -> bool {
        if (method == nullptr) {
            return false;
        }
        for (const StructDecl* bSd : directBases) {
            for (const FunctionDecl* bvm : bSd->vtableMethods) {
                if (bvm == nullptr) {
                    continue;
                }
                const bool bothDtors = bvm->isDestructor && method->isDestructor;
                if (bothDtors || (bvm->name == method->name && paramsMatchResolved(bvm->params, method->params))) {
                    return true;
                }
            }
            for (const auto& secVtbl : bSd->secondaryVtables) {
                for (const FunctionDecl* bvm : secVtbl) {
                    if (bvm == nullptr) {
                        continue;
                    }
                    const bool bothDtors = bvm->isDestructor && method->isDestructor;
                    if (bothDtors || (bvm->name == method->name && paramsMatchResolved(bvm->params, method->params))) {
                        return true;
                    }
                }
            }
        }
        for (const std::string& vbName : vbaseOrder) {
            const StructDecl* vbSd = structs_.at(vbName);
            for (const FunctionDecl* bvm : vbSd->vtableMethods) {
                if (bvm == nullptr) {
                    continue;
                }
                const bool bothDtors = bvm->isDestructor && method->isDestructor;
                if (bothDtors || (bvm->name == method->name && paramsMatchResolved(bvm->params, method->params))) {
                    return true;
                }
            }
            for (const auto& secVtbl : vbSd->secondaryVtables) {
                for (const FunctionDecl* bvm : secVtbl) {
                    if (bvm == nullptr) {
                        continue;
                    }
                    const bool bothDtors = bvm->isDestructor && method->isDestructor;
                    if (bothDtors || (bvm->name == method->name && paramsMatchResolved(bvm->params, method->params))) {
                        return true;
                    }
                }
            }
        }
        return false;
    };

    for (FunctionDecl* m : sd->methods) {
        int32_t matchedSlot = -1;
        for (size_t i = 0; i < sd->vtableMethods.size(); ++i) {
            const bool bothDtors = sd->vtableMethods[i]->isDestructor && m->isDestructor;
            if (bothDtors || (sd->vtableMethods[i]->name == m->name && paramsMatchResolved(sd->vtableMethods[i]->params, m->params))) {
                matchedSlot = static_cast<int32_t>(i);
                break;
            }
        }
        if (matchedSlot >= 0) {
            if (sd->vtableMethods[static_cast<size_t>(matchedSlot)]->isFinal) {
                diagnostics_.emitError(DiagnosticId::OverrideError, m->location, m->name);
                return false;
            }
            if (sd->vtableMethods[static_cast<size_t>(matchedSlot)]->isDeleted != m->isDeleted) {
                // [ISO/IEC 14882:2024 §11.7.3/16] Deleted and non-deleted virtual functions cannot override each other.
                diagnostics_.emitError(DiagnosticId::OverrideError, m->location, m->name);
                return false;
            }
            const FunctionDecl* baseVirtual = sd->vtableMethods[static_cast<size_t>(matchedSlot)];
            if (baseVirtual->isNoexcept && baseVirtual->noexceptExpr == nullptr
                && !m->isNoexcept && m->noexceptExpr == nullptr && !m->isDestructor) {
                // [ISO/IEC 14882:2024 §14.5/5] Overriding function cannot have a less restrictive exception specification.
                diagnostics_.emitError(DiagnosticId::OverrideError, m->location, m->name);
                return false;
            }
            m->isVirtual = true;
            m->vtableSlot = matchedSlot;
            sd->vtableMethods[static_cast<size_t>(matchedSlot)] = m;
            if (m->isDestructor && static_cast<size_t>(matchedSlot + 1) < sd->vtableMethods.size()
                && sd->vtableMethods[static_cast<size_t>(matchedSlot + 1)] != nullptr
                && sd->vtableMethods[static_cast<size_t>(matchedSlot + 1)]->isDestructor) {
                sd->vtableMethods[static_cast<size_t>(matchedSlot + 1)] = m;
            }
        } else {
            if (m->isOverride && !matchesAnyBaseVirtual(m)) {
                diagnostics_.emitError(DiagnosticId::OverrideError, m->location, m->name);
                return false;
            }
            if (m->isOverride) {
                m->isVirtual = true;
            }
            if (m->isVirtual) {
                m->vtableSlot = static_cast<int32_t>(sd->vtableMethods.size());
                sd->vtableMethods.push_back(m);
                if (m->isDestructor) {
                    // [Itanium C++ ABI §2.5.2] Virtual destructors occupy two vtable slots: D1 (complete) and D0 (deleting).
                    sd->vtableMethods.push_back(m);
                }
            }
        }
    }

    sd->isAbstract = false;
    // [ISO/IEC 14882:2024 §11.7.3] Compute abstract status before derived layout completes.
    for (const FunctionDecl* vm : sd->vtableMethods) {
        if (vm != nullptr && vm->isPureVirtual) {
            sd->isAbstract = true;
            break;
        }
    }
    return true;
}

bool Sema::layoutStruct(StructDecl* sd)
{
    if (sd == nullptr) {
        return false;
    }
    if (laidOutStructs_.contains(sd)) {
        return laidOutStructs_[sd];
    }
    laidOutStructs_[sd] = true;

    if (!layoutPolymorphicClass(sd)) {
        laidOutStructs_[sd] = false;
        return false;
    }

    // Collect deduplicated virtual base names in construction order.
    std::vector<std::string> vbaseOrder;
    std::unordered_set<std::string> vbaseSeen;
    collectVirtualBasesPreOrder(sd, structs_, vbaseSeen, vbaseOrder);
    for (const std::string& vbName : vbaseOrder) {
        if (const auto vbit = structs_.find(vbName); vbit != structs_.end() && vbit->second != nullptr
            && instantiatingStructs_.contains(vbit->second)) {
            deferredRelayoutDependents_[vbit->second].push_back(sd);
        }
    }

    const bool hasVptr = sd->isPolymorphic || !vbaseOrder.empty();
    int64_t primaryBaseIdx = -1;
    for (size_t i = 0; i < sd->bases.size(); ++i) {
        if (sd->bases[i].isVirtual) {
            continue;
        }
        const auto bit = structs_.find(sd->bases[i].baseName);
        if (bit != structs_.end() && bit->second != nullptr
            && (bit->second->isPolymorphic || !bit->second->virtualBases.empty())) {
            primaryBaseIdx = static_cast<int64_t>(i);
            break;
        }
    }

    // Separate user-declared own fields before merging inherited fields.
    std::vector<StructField> ownFields;
    if (const auto dit = declaredOwnFields_.find(sd); dit != declaredOwnFields_.end()) {
        ownFields = dit->second;
    } else {
        ownFields = sd->fields;
        if (!instantiatingStructs_.contains(sd)) {
            declaredOwnFields_[sd] = ownFields;
        }
    }
    std::vector<std::string> fieldScopeHints;
    if (!sd->qualifiedName.empty()) {
        size_t pos = 0;
        while (pos < sd->qualifiedName.size()) {
            const size_t sep = sd->qualifiedName.find("::", pos);
            if (sep == std::string::npos) {
                fieldScopeHints.push_back(sd->qualifiedName.substr(pos));
                break;
            }
            fieldScopeHints.push_back(sd->qualifiedName.substr(pos, sep - pos));
            pos = sep + 2;
        }
    }
    // [ISO/IEC 14882:2024 §11.4.2] Register class-scope type aliases before resolving member field types.
    if (!sd->isTemplateInstantiation) {
        for (VarDeclStmt* sc : sd->staticConstants) {
            if (sc != nullptr && sc->name.starts_with("__type_alias__:")) {
                const std::string aliasShort = sc->name.substr(15);
                const std::string aliasKey = sd->qualifiedName + "::" + aliasShort;
                if (!aliases_.contains(aliasKey)) {
                    const Type resolvedAlias = resolveType(sc->richType, fieldScopeHints);
                    if (resolvedAlias.base != BaseTypeKind::TemplateParam) {
                        aliases_[aliasKey] = resolvedAlias;
                    }
                }
            }
        }
    }
    for (StructField& field : ownFields) {
        field.ownerStruct = sd->qualifiedName;
        field.type = resolveType(field.type, fieldScopeHints);
        if (field.type.arrayLength == 0 && !field.type.arrayLengthParam.empty()) {
            const std::string& pname = field.type.arrayLengthParam;
            int64_t resolvedLen = 0;
            bool foundLen = false;
            if (const auto cit = constants_.find(pname); cit != constants_.end()) {
                resolvedLen = cit->second;
                foundLen = true;
            }
            if (!foundLen && !sd->qualifiedName.empty()) {
                const size_t sep = sd->qualifiedName.rfind("::");
                if (sep != std::string::npos) {
                    std::string prefix = sd->qualifiedName.substr(0, sep);
                    while (!prefix.empty() && !foundLen) {
                        if (const auto cit = constants_.find(prefix + "::" + pname); cit != constants_.end()) {
                            resolvedLen = cit->second;
                            foundLen = true;
                            break;
                        }
                        const size_t prev = prefix.rfind("::");
                        if (prev == std::string::npos) {
                            break;
                        }
                        prefix.resize(prev);
                    }
                }
                if (!foundLen) {
                    if (const auto cit = constants_.find(sd->qualifiedName + "::" + pname); cit != constants_.end()) {
                        resolvedLen = cit->second;
                        foundLen = true;
                    }
                }
            }
            if (foundLen && resolvedLen > 0) {
                field.type.arrayLength = static_cast<uint64_t>(resolvedLen);
                field.type.arrayLengthParam.clear();
            }
        }
        if (field.type.arrayLength == 0 && field.type.arrayLengthExpr != nullptr) {
            const auto savedNs = activeNamespaces_;
            const std::string savedStruct = activeStruct_;
            std::vector<std::string> nsStack;
            if (!sd->qualifiedName.empty()) {
                const size_t sep = sd->qualifiedName.rfind("::");
                if (sep != std::string::npos) {
                    size_t pos = 0;
                    const std::string prefix = sd->qualifiedName.substr(0, sep);
                    while (pos < prefix.size()) {
                        const size_t next = prefix.find("::", pos);
                        if (next == std::string::npos) {
                            nsStack.push_back(prefix.substr(pos));
                            break;
                        }
                        nsStack.push_back(prefix.substr(pos, next - pos));
                        pos = next + 2;
                    }
                }
            }
            activeNamespaces_ = std::move(nsStack);
            activeStruct_ = sd->qualifiedName;
            int64_t arrLen = 0;
            bool resolvedArrLen = false;
            if (analyzeExpr(field.type.arrayLengthExpr) && evalConstExpr(field.type.arrayLengthExpr, arrLen) && arrLen > 0) {
                field.type.arrayLength = static_cast<uint64_t>(arrLen);
                resolvedArrLen = true;
                if (field.type.canonicalType.isValid() && tu_ != nullptr && tu_->typeSystem != nullptr
                    && tu_->typeSystem->kindOf(field.type.canonicalType) == TypeNodeKind::Array) {
                    const QualType elemQt = tu_->typeSystem->nodeOf(field.type.canonicalType.id).elementType;
                    field.type.canonicalType = tu_->typeSystem->getArrayOf(elemQt, field.type.arrayLength);
                }
            }
            activeNamespaces_ = savedNs;
            activeStruct_ = savedStruct;
            if (resolvedArrLen) {
                field.type.arrayLengthExpr = nullptr;
            }
        }
        if (field.type.base == BaseTypeKind::Struct && !field.type.isPointer() && !field.type.isReference) {
            if (const auto fit = structs_.find(field.type.structName); fit != structs_.end() && fit->second != nullptr) {
                layoutStruct(fit->second);
                if (fit->second != sd
                    && (instantiatingStructs_.contains(fit->second)
                        || (laidOutStructs_.contains(fit->second) && fit->second->sizeBytes == 0))) {
                    // [ISO/IEC 14882:2024 §11.4] Defer relayout when a by-value member struct is still incomplete.
                    deferredRelayoutDependents_[fit->second].push_back(sd);
                }
            }
        }
    }
    if (!instantiatingStructs_.contains(sd)) {
        declaredOwnFields_[sd] = ownFields;
    }

    // [Itanium C++ ABI §2.4] Step 1: Allocate vptr or primary base subobject at offset 0.
    sd->baseSubobjects.clear();
    sd->virtualBases.clear();
    sd->secondaryVtables.clear();
    sd->vbaseOffsetEntries.clear();

    uint64_t offset = 0;
    uint64_t maxAlign = 1;
    uint64_t dataSize = 0;
    std::vector<std::pair<std::string, uint64_t>> occupiedEmptyOffsets;

    auto buildSecondaryTable = [&](const std::vector<FunctionDecl*>& baseTable) -> std::vector<FunctionDecl*> {
        std::vector<FunctionDecl*> sec = baseTable;
        for (size_t i = 0; i < sec.size(); ++i) {
            if (sec[i] == nullptr) {
                continue;
            }
            bool replaced = false;
            for (FunctionDecl* m : sd->methods) {
                if (m == nullptr) {
                    continue;
                }
                const bool bothDtors = sec[i]->isDestructor && m->isDestructor;
                if (bothDtors || (sec[i]->name == m->name && classParamsMatch(sec[i]->params, m->params))) {
                    sec[i] = m;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) {
                for (FunctionDecl* m : sd->vtableMethods) {
                    if (m == nullptr || m->isPureVirtual) {
                        continue;
                    }
                    const bool bothDtors = sec[i]->isDestructor && m->isDestructor;
                    if (bothDtors || (sec[i]->name == m->name && classParamsMatch(sec[i]->params, m->params))) {
                        sec[i] = m;
                        replaced = true;
                        break;
                    }
                }
            }
            if (!replaced) {
                for (const BaseClassSpec& bs : sd->bases) {
                    const auto bit = structs_.find(bs.baseName);
                    if (bit == structs_.end() || bit->second == nullptr) {
                        continue;
                    }
                    for (FunctionDecl* m : bit->second->vtableMethods) {
                        if (m == nullptr || m->isPureVirtual) {
                            continue;
                        }
                        const bool bothDtors = sec[i]->isDestructor && m->isDestructor;
                        if (bothDtors || (sec[i]->name == m->name && classParamsMatch(sec[i]->params, m->params))) {
                            sec[i] = m;
                            replaced = true;
                            break;
                        }
                    }
                    if (replaced) {
                        break;
                    }
                }
            }
        }
        return sec;
    };

    auto appendBaseSubobjects = [&](const StructDecl* bSd, uint64_t bOff, AccessSpecifier edgeAccess, bool isPrimary) {
        for (const BaseSubobjectInfo& sub : bSd->baseSubobjects) {
            BaseSubobjectInfo propagated = sub;
            propagated.directParentName = bSd->qualifiedName;
            propagated.offsetBytes += bOff;
            propagated.effectiveAccess = combineAccess(edgeAccess, sub.effectiveAccess);
            propagated.isPrimary = isPrimary && sub.isPrimary;
            if (sub.vptrIndex >= 0) {
                if (propagated.isPrimary) {
                    propagated.vptrIndex = 0;
                } else {
                    const std::vector<FunctionDecl*>& srcVtbl = (sub.vptrIndex == 0)
                        ? bSd->vtableMethods
                        : bSd->secondaryVtables[static_cast<size_t>(sub.vptrIndex - 1)];
                    sd->secondaryVtables.push_back(buildSecondaryTable(srcVtbl));
                    propagated.vptrIndex = static_cast<int32_t>(sd->secondaryVtables.size());
                }
            }
            sd->baseSubobjects.push_back(std::move(propagated));
        }

        BaseSubobjectInfo directInfo;
        directInfo.baseQualifiedName = bSd->qualifiedName;
        directInfo.directParentName = sd->qualifiedName;
        directInfo.offsetBytes = bOff;
        directInfo.sizeBytes = bSd->nvSizeBytes > 0 ? bSd->nvSizeBytes : bSd->sizeBytes;
        directInfo.alignBytes = bSd->nvAlignBytes;
        directInfo.effectiveAccess = edgeAccess;
        directInfo.isVirtual = false;
        directInfo.isPrimary = isPrimary;
        directInfo.isEmpty = bSd->isEmpty;
        const bool bHasVptr = bSd->isPolymorphic || !bSd->virtualBases.empty();
        if (bHasVptr) {
            if (isPrimary) {
                directInfo.vptrIndex = 0;
            } else {
                sd->secondaryVtables.push_back(buildSecondaryTable(bSd->vtableMethods));
                directInfo.vptrIndex = static_cast<int32_t>(sd->secondaryVtables.size());
            }
        }
        sd->baseSubobjects.push_back(std::move(directInfo));
    };

    if (primaryBaseIdx >= 0) {
        const size_t pIdx = static_cast<size_t>(primaryBaseIdx);
        const StructDecl* pBase = structs_.at(sd->bases[pIdx].baseName);
        appendBaseSubobjects(pBase, 0, sd->bases[pIdx].access, true);
        recordEmptySubobjectPlacements(pBase, 0, occupiedEmptyOffsets);
        offset = pBase->isPodForLayout ? pBase->nvSizeBytes : pBase->dataSizeBytes;
        dataSize = pBase->dataSizeBytes;
        maxAlign = std::max(maxAlign, pBase->nvAlignBytes);
    } else if (hasVptr) {
        offset = 8;
        dataSize = 8;
        maxAlign = 8;
    }

    // [Itanium C++ ABI §2.4] Step 2: Place remaining direct non-virtual bases with EBO.
    for (size_t i = 0; i < sd->bases.size(); ++i) {
        if (static_cast<int64_t>(i) == primaryBaseIdx || sd->bases[i].isVirtual) {
            continue;
        }
        const StructDecl* bSd = structs_.at(sd->bases[i].baseName);
        const uint64_t bAlign = std::max<uint64_t>(1, bSd->nvAlignBytes);
        const uint64_t bSize = bSd->nvSizeBytes > 0 ? bSd->nvSizeBytes : bSd->sizeBytes;
        const uint64_t bData = bSd->dataSizeBytes;

        uint64_t chosenOff = 0;
        if (bSd->isEmpty) {
            chosenOff = 0;
            while (hasEmptyOffsetConflict(occupiedEmptyOffsets, bSd->qualifiedName, chosenOff)) {
                chosenOff += bAlign;
            }
            if (chosenOff >= offset) {
                dataSize = std::max(dataSize, chosenOff + 1);
            }
        } else {
            chosenOff = sd->isPacked ? offset : alignUp(offset, bAlign);
            while (true) {
                bool conflict = false;
                for (const BaseSubobjectInfo& sub : bSd->baseSubobjects) {
                    if (sub.isEmpty && hasEmptyOffsetConflict(occupiedEmptyOffsets, sub.baseQualifiedName, chosenOff + sub.offsetBytes)) {
                        conflict = true;
                        break;
                    }
                }
                if (!conflict) {
                    break;
                }
                chosenOff += bAlign;
            }
            offset = chosenOff + (bSd->isPodForLayout ? bSize : bData);
            dataSize = std::max(dataSize, chosenOff + bData);
            maxAlign = std::max(maxAlign, bAlign);
        }

        appendBaseSubobjects(bSd, chosenOff, sd->bases[i].access, false);
        recordEmptySubobjectPlacements(bSd, chosenOff, occupiedEmptyOffsets);
    }

    // [SysV AMD64 ABI §3.1.2] Step 3: Allocate own data members and bit-fields.
    uint64_t bfUnitOffset = 0;
    uint64_t bfUnitBytes = 0;
    uint32_t bfNextBit = 0;
    bool inBitfieldUnit = false;

    for (StructField& field : ownFields) {
        if (field.alignAsBytes != 0 && (field.alignAsBytes & (field.alignAsBytes - 1u)) != 0) {
            // [ISO/IEC 14882:2024 §9.12.2] alignas operand must be a power of two.
            diagnostics_.emitError(DiagnosticId::TypeMismatch, sd->location, "alignas not power of two");
            return false;
        }
        auto [sz, al] = typeSizeAndAlign(field.type);
        sz = std::max<uint64_t>(1, sz);
        if (field.alignAsBytes > al) {
            al = field.alignAsBytes;
        }
        if (sd->isPacked) {
            al = 1;
        }

        if (field.bitfieldWidth != nullptr) {
            int64_t widthVal = 0;
            if (!evalConstExpr(field.bitfieldWidth, widthVal) || widthVal < 0) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, sd->location, field.name);
                return false;
            }
            field.isBitfield = true;
            field.bitfieldWidthBits = static_cast<uint32_t>(widthVal);
            // [ISO/IEC 14882:2024 §11.4.10] Unnamed bit-fields cannot be cv-qualified.
            if (field.name.empty() && (field.type.isConst || field.type.isVolatile)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, sd->location, "cv-qualified unnamed bit-field");
                return false;
            }
            if (widthVal == 0) {
                if (inBitfieldUnit) {
                    offset = std::max(offset, bfUnitOffset + bfUnitBytes);
                }
                offset = alignUp(offset, al);
                field.offsetBytes = offset;
                field.bitOffset = 0;
                dataSize = std::max(dataSize, offset);
                inBitfieldUnit = false;
                continue;
            }
            if (inBitfieldUnit && sz <= bfUnitBytes && (bfNextBit + static_cast<uint32_t>(widthVal)) <= (bfUnitBytes * 8u)) {
                field.offsetBytes = bfUnitOffset;
                field.bitOffset = bfNextBit;
                bfNextBit += static_cast<uint32_t>(widthVal);
                dataSize = std::max(dataSize, bfUnitOffset + ((bfNextBit + 7u) / 8u));
            } else {
                const uint64_t unitOff = sd->isPacked ? offset : alignUp(offset, al);
                bfUnitOffset = unitOff;
                bfUnitBytes = sz;
                bfNextBit = static_cast<uint32_t>(widthVal);
                inBitfieldUnit = true;
                field.offsetBytes = unitOff;
                field.bitOffset = 0;
                offset = unitOff + sz;
                dataSize = std::max(dataSize, unitOff + ((bfNextBit + 7u) / 8u));
            }
            if (!field.name.empty()) {
                maxAlign = std::max(maxAlign, al);
            }
            continue;
        }

        inBitfieldUnit = false;
        const StructDecl* fieldSd = (field.type.base == BaseTypeKind::Struct && !field.type.isPointer() && !field.type.isReference)
            ? (structs_.contains(field.type.structName) ? structs_.at(field.type.structName) : nullptr)
            : nullptr;

        if (sd->isUnion) {
            field.offsetBytes = 0;
            offset = std::max(offset, sz);
            dataSize = std::max(dataSize, offset);
            maxAlign = std::max(maxAlign, al);
            continue;
        }

        if (field.noUniqueAddress && fieldSd != nullptr && fieldSd->isEmpty) {
            uint64_t chosenOff = 0;
            while (hasEmptyOffsetConflict(occupiedEmptyOffsets, fieldSd->qualifiedName, chosenOff)) {
                chosenOff += al;
            }
            field.offsetBytes = chosenOff;
            occupiedEmptyOffsets.emplace_back(fieldSd->qualifiedName, chosenOff);
            dataSize = std::max(dataSize, chosenOff + 1);
            if (chosenOff > 0) {
                offset = std::max(offset, chosenOff + 1);
            }
            maxAlign = std::max(maxAlign, al);
            continue;
        }

        offset = sd->isPacked ? offset : alignUp(offset, al);
        field.offsetBytes = offset;
        const uint64_t advanceSz = (field.noUniqueAddress && fieldSd != nullptr && !fieldSd->isPodForLayout)
            ? std::max<uint64_t>(1, fieldSd->dataSizeBytes)
            : sz;
        if (fieldSd != nullptr) {
            recordEmptySubobjectPlacements(fieldSd, field.offsetBytes, occupiedEmptyOffsets);
        }
        offset += advanceSz;
        dataSize = std::max(dataSize, offset);
        maxAlign = std::max(maxAlign, al);
    }

    if (sd->alignAsExpr != nullptr) {
        const auto savedNs = activeNamespaces_;
        std::vector<std::string> structNs;
        size_t pos = 0;
        while (pos < sd->qualifiedName.size()) {
            const size_t sep = sd->qualifiedName.find("::", pos);
            if (sep == std::string::npos) {
                break;
            }
            structNs.push_back(sd->qualifiedName.substr(pos, sep - pos));
            pos = sep + 2;
        }
        activeNamespaces_ = structNs;
        const size_t savedDiags = diagnostics_.snapshot();
        int64_t evalAlign = 0;
        if (analyzeExpr(sd->alignAsExpr) && evalConstExpr(sd->alignAsExpr, evalAlign) && evalAlign > 0
            && static_cast<uint64_t>(evalAlign) > sd->alignAsBytes) {
            sd->alignAsBytes = static_cast<uint64_t>(evalAlign);
        }
        diagnostics_.restore(savedDiags);
        activeNamespaces_ = savedNs;
    }

    sd->nvAlignBytes = sd->isPacked ? 1 : std::max(maxAlign, sd->alignAsBytes);
    sd->dataSizeBytes = std::max(offset, dataSize);
    if (sd->isEmpty) {
        sd->nvSizeBytes = sd->alignAsBytes > 0 ? sd->alignAsBytes : 1;
    } else if (sd->isPacked) {
        sd->nvSizeBytes = std::max<uint64_t>(1, sd->dataSizeBytes);
    } else {
        sd->nvSizeBytes = alignUp(sd->dataSizeBytes, sd->nvAlignBytes);
        if (sd->nvSizeBytes == 0) {
            sd->nvSizeBytes = 1;
        }
    }

    // [Itanium C++ ABI §2.4] Step 4: Place deduplicated virtual base subobjects.
    uint64_t fullDataSize = sd->dataSizeBytes;
    uint64_t fullMaxAlign = sd->nvAlignBytes;
    for (const std::string& vbName : vbaseOrder) {
        const StructDecl* vbSd = structs_.at(vbName);
        const uint64_t vbAlign = std::max<uint64_t>(1, vbSd->nvAlignBytes);
        const uint64_t vbSize = vbSd->nvSizeBytes > 0 ? vbSd->nvSizeBytes : vbSd->sizeBytes;
        uint64_t vbOff = sd->isPacked ? fullDataSize : alignUp(fullDataSize, vbAlign);
        if (vbSd->isEmpty) {
            vbOff = 0;
            while (hasEmptyOffsetConflict(occupiedEmptyOffsets, vbSd->qualifiedName, vbOff)) {
                vbOff += vbAlign;
            }
            fullDataSize = std::max(fullDataSize, vbOff + 1);
        } else {
            fullDataSize = vbOff + (vbSd->isPodForLayout ? vbSize : vbSd->dataSizeBytes);
            fullMaxAlign = std::max(fullMaxAlign, vbAlign);
        }
        recordEmptySubobjectPlacements(vbSd, vbOff, occupiedEmptyOffsets);

        AccessSpecifier vbAccess = AccessSpecifier::Public;
        for (const BaseClassSpec& bs : sd->bases) {
            if (bs.baseName == vbName) {
                vbAccess = bs.access;
                break;
            }
        }
        BaseSubobjectInfo vbInfo;
        vbInfo.baseQualifiedName = vbName;
        vbInfo.directParentName = sd->qualifiedName;
        vbInfo.offsetBytes = vbOff;
        vbInfo.sizeBytes = vbSize;
        vbInfo.alignBytes = vbAlign;
        vbInfo.effectiveAccess = vbAccess;
        vbInfo.isVirtual = true;
        vbInfo.isEmpty = vbSd->isEmpty;
        if (vbSd->isPolymorphic) {
            sd->secondaryVtables.push_back(buildSecondaryTable(vbSd->vtableMethods));
            vbInfo.vptrIndex = static_cast<int32_t>(sd->secondaryVtables.size());
        }
        sd->virtualBases.push_back(std::move(vbInfo));
        sd->vbaseOffsetEntries.emplace_back(vbName, vbOff);
    }

    if (sd->virtualBases.empty()) {
        sd->alignBytes = sd->nvAlignBytes;
        sd->sizeBytes = sd->nvSizeBytes;
    } else if (sd->isPacked) {
        sd->alignBytes = 1;
        sd->sizeBytes = std::max<uint64_t>(1, fullDataSize);
    } else {
        sd->alignBytes = fullMaxAlign;
        sd->sizeBytes = std::max<uint64_t>(1, alignUp(fullDataSize, sd->alignBytes));
    }

    // Step 5: Assemble flattened field list preserving exact complete-object byte offsets.
    std::vector<StructField> flattened;
    for (size_t i = 0; i < sd->bases.size(); ++i) {
        if (sd->bases[i].isVirtual) {
            continue;
        }
        const StructDecl* bSd = structs_.at(sd->bases[i].baseName);
        uint64_t directOffset = 0;
        for (const BaseSubobjectInfo& sub : sd->baseSubobjects) {
            if (sub.baseQualifiedName == bSd->qualifiedName && sub.directParentName == sd->qualifiedName) {
                directOffset = sub.offsetBytes;
                break;
            }
        }
        const size_t nvLimit = std::min(bSd->ownFieldEndIndex, bSd->fields.size());
        for (size_t fi = 0; fi < nvLimit; ++fi) {
            StructField bf = bSd->fields[fi];
            bf.offsetBytes += directOffset;
            bf.access = combineAccess(sd->bases[i].access, bf.access);
            flattened.push_back(std::move(bf));
        }
    }
    sd->ownFieldStartIndex = flattened.size();
    for (const StructField& f : ownFields) {
        if (f.isBitfield && f.name.empty()) {
            continue;
        }
        flattened.push_back(f);
        // [ISO/IEC 14882:2024 §11.5.2] Inject anonymous union/struct members into enclosing class.
        if (f.name.empty() && f.type.base == BaseTypeKind::Struct && !f.type.isPointer()) {
            if (const auto ait = structs_.find(f.type.structName); ait != structs_.end() && ait->second != nullptr) {
                for (const StructField& sub : ait->second->fields) {
                    if (sub.name.empty()) {
                        continue;
                    }
                    StructField injected = sub;
                    injected.offsetBytes += f.offsetBytes;
                    injected.ownerStruct = sd->qualifiedName;
                    injected.access = combineAccess(f.access, sub.access);
                    flattened.push_back(std::move(injected));
                }
            }
        }
    }
    sd->ownFieldEndIndex = flattened.size();
    for (const BaseSubobjectInfo& vb : sd->virtualBases) {
        const StructDecl* vbSd = structs_.at(vb.baseQualifiedName);
        const size_t vbEnd = std::min(vbSd->ownFieldEndIndex, vbSd->fields.size());
        for (size_t fi = 0; fi < vbEnd; ++fi) {
            StructField vf = vbSd->fields[fi];
            vf.offsetBytes += vb.offsetBytes;
            vf.access = combineAccess(vb.effectiveAccess, vf.access);
            flattened.push_back(std::move(vf));
        }
    }
    sd->fields = std::move(flattened);

    // Determine RAII destructor requirement and synthesize implicit ~T() if needed.
    bool needsDtor = (sd->destructor != nullptr);
    for (const BaseClassSpec& bs : sd->bases) {
        if (const auto bit = structs_.find(bs.baseName); bit != structs_.end() && bit->second != nullptr && bit->second->hasDestructor) {
            needsDtor = true;
        }
    }
    for (const BaseSubobjectInfo& vb : sd->virtualBases) {
        if (const auto bit = structs_.find(vb.baseQualifiedName); bit != structs_.end() && bit->second != nullptr && bit->second->hasDestructor) {
            needsDtor = true;
        }
    }
    for (const StructField& f : sd->fields) {
        if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer() && !f.type.isReference) {
            const auto fit = structs_.find(f.type.structName);
            if (fit != structs_.end() && fit->second != nullptr) {
                layoutStruct(fit->second);
                if (fit->second->hasDestructor) {
                    needsDtor = true;
                }
            }
        }
    }
    sd->hasDestructor = needsDtor;
    if (sd->hasDestructor && sd->destructor == nullptr && tu_ != nullptr) {
        auto dtorOwned = std::make_unique<FunctionDecl>();
        FunctionDecl* dtor = dtorOwned.get();
        dtor->location = sd->location;
        dtor->name = "~" + sd->name;
        dtor->qualifiedName = sd->qualifiedName + "::" + dtor->name;
        dtor->returnRichType = Type::fromTypeKind(TypeKind::Void);
        dtor->returnType = TypeKind::Void;
        dtor->isDestructor = true;
        dtor->isDefaulted = true;
        dtor->isConstexpr = true;
        dtor->isMemberMethod = true;
        dtor->ownerStruct = sd->qualifiedName;
        auto bodyOwned = std::make_unique<CompoundStmt>();
        bodyOwned->location = sd->location;
        dtor->body = bodyOwned.get();
        if (!sd->baseStructName.empty()) {
            const auto bit = structs_.find(sd->baseStructName);
            if (bit != structs_.end() && bit->second != nullptr && bit->second->destructor != nullptr
                && bit->second->destructor->isVirtual) {
                dtor->isVirtual = true;
                const int32_t baseSlot = bit->second->destructor->vtableSlot;
                if (baseSlot >= 0 && static_cast<size_t>(baseSlot) < sd->vtableMethods.size()
                    && sd->vtableMethods[static_cast<size_t>(baseSlot)] != nullptr
                    && sd->vtableMethods[static_cast<size_t>(baseSlot)]->isDestructor) {
                    dtor->vtableSlot = baseSlot;
                    sd->vtableMethods[static_cast<size_t>(baseSlot)] = dtor;
                    if (static_cast<size_t>(baseSlot + 1) < sd->vtableMethods.size()
                        && sd->vtableMethods[static_cast<size_t>(baseSlot + 1)] != nullptr
                        && sd->vtableMethods[static_cast<size_t>(baseSlot + 1)]->isDestructor) {
                        sd->vtableMethods[static_cast<size_t>(baseSlot + 1)] = dtor;
                    }
                } else {
                    dtor->vtableSlot = static_cast<int32_t>(sd->vtableMethods.size());
                    sd->vtableMethods.push_back(dtor);
                    sd->vtableMethods.push_back(dtor);
                }
            }
        }
        sd->destructor = dtor;
        sd->methods.push_back(dtor);
        FunctionSignature dtorSig {
            dtor->returnRichType, { }, LinkageKind::CPlusPlus, true, false, true, sd->qualifiedName, dtor, false
        };
        overloads_[dtor->qualifiedName].push_back(dtorSig);
        functions_[dtor->qualifiedName] = std::move(dtorSig);
        tu_->synthesizedNodes.push_back(std::move(bodyOwned));
        tu_->synthesizedNodes.push_back(std::move(dtorOwned));
    }

    // [ISO/IEC 14882:2024 §11.7.4] Recompute abstract status across primary, secondary, and virtual base subobjects.
    auto matchesPureVirtual = [](const FunctionDecl* cand, const FunctionDecl* pureVm) -> bool {
        if (cand == nullptr || pureVm == nullptr) {
            return false;
        }
        const bool bothDtors = cand->isDestructor && pureVm->isDestructor;
        return bothDtors || (cand->name == pureVm->name && classParamsMatch(pureVm->params, cand->params));
    };
    auto inheritsVirtualBase = [](const StructDecl* subSd, const std::string& vbName) -> bool {
        if (subSd == nullptr) {
            return false;
        }
        for (const BaseSubobjectInfo& subVb : subSd->virtualBases) {
            if (subVb.baseQualifiedName == vbName) {
                return true;
            }
        }
        return false;
    };
    auto isPureVirtualOverriddenInVirtualBase = [&](const FunctionDecl* pureVm, const std::string& vbName) -> bool {
        for (const FunctionDecl* m : sd->methods) {
            if (matchesPureVirtual(m, pureVm)) {
                return !m->isPureVirtual;
            }
        }
        for (const BaseSubobjectInfo& sub : sd->baseSubobjects) {
            const auto sit = structs_.find(sub.baseQualifiedName);
            const StructDecl* subSd = (sit != structs_.end()) ? sit->second : nullptr;
            if (!inheritsVirtualBase(subSd, vbName)) {
                continue;
            }
            for (const FunctionDecl* m : subSd->methods) {
                if (matchesPureVirtual(m, pureVm) && !m->isPureVirtual) {
                    return true;
                }
            }
        }
        for (const BaseSubobjectInfo& otherVb : sd->virtualBases) {
            const auto sit = structs_.find(otherVb.baseQualifiedName);
            const StructDecl* subSd = (sit != structs_.end()) ? sit->second : nullptr;
            if (!inheritsVirtualBase(subSd, vbName)) {
                continue;
            }
            for (const FunctionDecl* m : subSd->methods) {
                if (matchesPureVirtual(m, pureVm) && !m->isPureVirtual) {
                    return true;
                }
            }
        }
        return false;
    };

    sd->isAbstract = false;
    // [ISO/IEC 14882:2024 §11.7.3/2] Reject ambiguous virtual final overriders across multiple base paths.
    if (!sd->virtualBases.empty()) {
        for (const BaseSubobjectInfo& vb : sd->virtualBases) {
            const auto vbit = structs_.find(vb.baseQualifiedName);
            const StructDecl* vbSd = (vbit != structs_.end()) ? vbit->second : nullptr;
            if (vbSd == nullptr) {
                continue;
            }
            std::vector<const FunctionDecl*> vbVirtuals;
            for (const FunctionDecl* vm : vbSd->vtableMethods) {
                if (vm != nullptr && !vm->isDestructor) {
                    vbVirtuals.push_back(vm);
                }
            }
            for (const FunctionDecl* vbVm : vbVirtuals) {
                bool overriddenInSd = false;
                for (const FunctionDecl* m : sd->methods) {
                    if (matchesPureVirtual(m, vbVm)) {
                        overriddenInSd = true;
                        break;
                    }
                }
                if (overriddenInSd) {
                    continue;
                }
                std::vector<std::string> overriders;
                auto addOverrider = [&](const std::string& owner) {
                    if (std::find(overriders.begin(), overriders.end(), owner) == overriders.end()) {
                        overriders.push_back(owner);
                    }
                };
                for (const BaseSubobjectInfo& sub : sd->baseSubobjects) {
                    const auto sit = structs_.find(sub.baseQualifiedName);
                    const StructDecl* subSd = (sit != structs_.end()) ? sit->second : nullptr;
                    if (!inheritsVirtualBase(subSd, vb.baseQualifiedName)) {
                        continue;
                    }
                    for (const FunctionDecl* m : subSd->methods) {
                        if (matchesPureVirtual(m, vbVm)) {
                            addOverrider(subSd->qualifiedName);
                            break;
                        }
                    }
                }
                if (overriders.size() > 1u) {
                    bool hasUniqueFinal = false;
                    for (size_t i = 0; i < overriders.size(); ++i) {
                        bool dominatesAll = true;
                        for (size_t j = 0; j < overriders.size(); ++j) {
                            if (i != j && !isDerivedFrom(overriders[i], overriders[j])) {
                                dominatesAll = false;
                                break;
                            }
                        }
                        if (dominatesAll) {
                            hasUniqueFinal = true;
                            break;
                        }
                    }
                    if (!hasUniqueFinal) {
                        diagnostics_.emitError(DiagnosticId::AmbiguousMember, sd->location, vbVm->name);
                        return false;
                    }
                }
            }
        }
    }
    for (const FunctionDecl* vm : sd->vtableMethods) {
        if (vm != nullptr && vm->isPureVirtual) {
            sd->isAbstract = true;
            break;
        }
    }
    if (!sd->isAbstract) {
        for (const auto& secVtbl : sd->secondaryVtables) {
            for (const FunctionDecl* vm : secVtbl) {
                if (vm == nullptr || !vm->isPureVirtual) {
                    continue;
                }
                if (vm->isDestructor && sd->destructor != nullptr && !sd->destructor->isPureVirtual) {
                    continue;
                }
                sd->isAbstract = true;
                break;
            }
            if (sd->isAbstract) {
                break;
            }
        }
    }
    if (!sd->isAbstract) {
        for (const BaseSubobjectInfo& vb : sd->virtualBases) {
            const auto vbit = structs_.find(vb.baseQualifiedName);
            const StructDecl* vbSd = (vbit != structs_.end()) ? vbit->second : nullptr;
            if (vbSd == nullptr) {
                continue;
            }
            for (const FunctionDecl* vm : vbSd->vtableMethods) {
                if (vm != nullptr && vm->isPureVirtual && !isPureVirtualOverriddenInVirtualBase(vm, vb.baseQualifiedName)) {
                    sd->isAbstract = true;
                    break;
                }
            }
            if (sd->isAbstract) {
                break;
            }
            for (const auto& secVtbl : vbSd->secondaryVtables) {
                for (const FunctionDecl* vm : secVtbl) {
                    if (vm != nullptr && vm->isPureVirtual && !isPureVirtualOverriddenInVirtualBase(vm, vb.baseQualifiedName)) {
                        sd->isAbstract = true;
                        break;
                    }
                }
                if (sd->isAbstract) {
                    break;
                }
            }
            if (sd->isAbstract) {
                break;
            }
        }
    }

    const auto savedNamespaces = activeNamespaces_;
    const std::string savedStruct = activeStruct_;
    std::vector<std::string> enclosingNs;
    {
        size_t pos = 0;
        while (true) {
            const size_t sep = sd->qualifiedName.find("::", pos);
            if (sep == std::string::npos) {
                break;
            }
            if (sep > pos) {
                enclosingNs.push_back(sd->qualifiedName.substr(pos, sep - pos));
            }
            pos = sep + 2;
        }
        while (!enclosingNs.empty()) {
            std::string prefix;
            for (size_t i = 0; i < enclosingNs.size(); ++i) {
                if (i > 0) {
                    prefix.append("::");
                }
                prefix.append(enclosingNs[i]);
            }
            if (!structs_.contains(prefix)) {
                break;
            }
            enclosingNs.pop_back();
        }
    }
    activeNamespaces_ = enclosingNs;
    activeStruct_ = sd->qualifiedName;

    std::vector<std::string> aliasScopeHints;
    {
        size_t pos = 0;
        while (pos < sd->qualifiedName.size()) {
            const size_t sep = sd->qualifiedName.find("::", pos);
            if (sep == std::string::npos) {
                aliasScopeHints.push_back(sd->qualifiedName.substr(pos));
                break;
            }
            if (sep > pos) {
                aliasScopeHints.push_back(sd->qualifiedName.substr(pos, sep - pos));
            }
            pos = sep + 2;
        }
    }
    for (VarDeclStmt* sc : sd->staticConstants) {
        if (sc->name.starts_with("__type_alias__:")) {
            const std::string aliasShort = sc->name.substr(15);
            const std::string aliasKey = sd->qualifiedName + "::" + aliasShort;
            if (!sd->isTemplateInstantiation || !aliases_.contains(aliasKey)) {
                aliases_[aliasKey] = resolveType(sc->richType, aliasScopeHints);
            }
            continue;
        }
        sc->richType = resolveType(sc->richType, activeNamespaces_);
        if (sc->initializer != nullptr) {
            if (!analyzeExpr(sc->initializer)) {
                activeNamespaces_ = savedNamespaces;
                activeStruct_ = savedStruct;
                return false;
            }
            int64_t val = 0;
            if (evalConstExpr(sc->initializer, val)) {
                constants_[sd->qualifiedName + "::" + sc->name] = val;
            }
        }
    }
    activeNamespaces_ = savedNamespaces;
    activeStruct_ = savedStruct;

    // [ISO/IEC 14882:2024 §11.4] Propagate finalized size/alignment to structs laid out while this type was incomplete.
    if (sd->sizeBytes > 0 && !instantiatingStructs_.contains(sd)) {
        std::vector<StructDecl*> relayoutWorklist;
        if (const auto depIt = deferredRelayoutDependents_.find(sd); depIt != deferredRelayoutDependents_.end()) {
            std::vector<StructDecl*> deps = std::move(depIt->second);
            deferredRelayoutDependents_.erase(depIt);
            std::unordered_set<StructDecl*> seenDeps;
            for (StructDecl* dep : deps) {
                if (dep == nullptr || dep == sd || instantiatingStructs_.contains(dep) || !seenDeps.insert(dep).second) {
                    continue;
                }
                const uint64_t prevSz = dep->sizeBytes;
                const uint64_t prevAl = dep->alignBytes;
                laidOutStructs_.erase(dep);
                layoutStruct(dep);
                if (dep->sizeBytes != prevSz || dep->alignBytes != prevAl) {
                    relayoutWorklist.push_back(dep);
                }
            }
        }

        if (!relayoutWorklist.empty() && tu_ != nullptr) {
            auto isDependentNested = [&](const StructDecl* cand) -> bool {
                if (cand == nullptr || cand->isTemplateInstantiation) {
                    return false;
                }
                if (cand->qualifiedName.starts_with("__local_")
                    || cand->qualifiedName.find("::__local_") != std::string::npos) {
                    for (const StructField& f : cand->fields) {
                        if (f.type.base == BaseTypeKind::TemplateParam
                            || (f.type.arrayLength == 0 && f.type.arrayLengthExpr != nullptr)) {
                            return true;
                        }
                    }
                }
                for (const TemplateDecl* td : tu_->templates) {
                    if (td != nullptr && td->templatedStruct != nullptr
                        && !td->templatedStruct->qualifiedName.empty()
                        && cand->qualifiedName.starts_with(td->templatedStruct->qualifiedName + "::")) {
                        return true;
                    }
                }
                return false;
            };
            size_t relayoutSteps = 0;
            constexpr size_t maxRelayoutSteps = 256;
            while (!relayoutWorklist.empty() && relayoutSteps < maxRelayoutSteps) {
                StructDecl* changedSd = relayoutWorklist.back();
                relayoutWorklist.pop_back();
                ++relayoutSteps;
                if (changedSd == nullptr || changedSd->qualifiedName.empty()) {
                    continue;
                }
                for (StructDecl* cand : tu_->structs) {
                    if (cand == nullptr || cand == changedSd || cand == sd || cand->isForwardDecl
                        || instantiatingStructs_.contains(cand) || !laidOutStructs_.contains(cand)
                        || isDependentNested(cand)) {
                        continue;
                    }
                    bool dependsOnChanged = false;
                    for (const BaseClassSpec& bs : cand->bases) {
                        if (!bs.baseName.empty() && bs.baseName == changedSd->qualifiedName) {
                            dependsOnChanged = true;
                            break;
                        }
                    }
                    if (!dependsOnChanged) {
                        const auto ownIt = declaredOwnFields_.find(cand);
                        const std::vector<StructField>& checkFields = (ownIt != declaredOwnFields_.end()) ? ownIt->second : cand->fields;
                        for (const StructField& f : checkFields) {
                            if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer() && !f.type.isReference
                                && f.type.structName == changedSd->qualifiedName) {
                                dependsOnChanged = true;
                                break;
                            }
                        }
                    }
                    if (!dependsOnChanged) {
                        continue;
                    }
                    const uint64_t prevSz = cand->sizeBytes;
                    const uint64_t prevAl = cand->alignBytes;
                    laidOutStructs_.erase(cand);
                    layoutStruct(cand);
                    if (cand->sizeBytes != prevSz || cand->alignBytes != prevAl) {
                        relayoutWorklist.push_back(cand);
                    }
                }
            }
        }
    }

    return true;
}

void Sema::declareImplicitSpecialMembers(StructDecl* sd)
{
    if (sd == nullptr) {
        return;
    }

    sd->hasUserDeclaredDtor = (sd->destructor != nullptr && sd->destructor->body != nullptr && !sd->destructor->isDeleted);
    for (const FunctionDecl* m : sd->methods) {
        if (m == nullptr) {
            continue;
        }
        if (m->isConstructor) {
            sd->hasUserDeclaredCtor = true;
            bool isMove = false;
            if (isCopyOrMoveCtor(m, sd->qualifiedName, isMove)) {
                if (isMove) {
                    sd->hasUserDeclaredMoveCtor = true;
                } else {
                    sd->hasUserDeclaredCopyCtor = true;
                }
            }
        } else if (m->name == "operator=") {
            bool isMove = false;
            if (isCopyOrMoveAssign(m, sd->qualifiedName, isMove)) {
                if (isMove) {
                    sd->hasUserDeclaredMoveAssign = true;
                } else {
                    sd->hasUserDeclaredCopyAssign = true;
                }
            }
        }
    }

    // [ISO/IEC 14882:2024 §11.4.5.3] User-declared move operations implicitly delete copy operations.
    sd->defaultCtorDeleted = sd->hasUserDeclaredCtor;
    for (const FunctionDecl* m : sd->methods) {
        if (m != nullptr && m->isConstructor && m->params.empty()) {
            sd->defaultCtorDeleted = m->isDeleted;
            break;
        }
    }

    sd->copyCtorDeleted = (sd->hasUserDeclaredMoveCtor || sd->hasUserDeclaredMoveAssign) && !sd->hasUserDeclaredCopyCtor;
    sd->copyAssignDeleted = (sd->hasUserDeclaredMoveCtor || sd->hasUserDeclaredMoveAssign) && !sd->hasUserDeclaredCopyAssign;
    sd->moveCtorDeleted = sd->hasUserDeclaredCopyCtor || sd->hasUserDeclaredCopyAssign || sd->hasUserDeclaredDtor;
    sd->moveAssignDeleted = sd->hasUserDeclaredCopyCtor || sd->hasUserDeclaredCopyAssign || sd->hasUserDeclaredDtor;

    for (const FunctionDecl* m : sd->methods) {
        if (m == nullptr || !m->isDeleted) {
            continue;
        }
        bool isMove = false;
        if (m->isConstructor && isCopyOrMoveCtor(m, sd->qualifiedName, isMove)) {
            if (isMove) {
                sd->moveCtorDeleted = true;
            } else {
                sd->copyCtorDeleted = true;
            }
        } else if (m->name == "operator=" && isCopyOrMoveAssign(m, sd->qualifiedName, isMove)) {
            if (isMove) {
                sd->moveAssignDeleted = true;
            } else {
                sd->copyAssignDeleted = true;
            }
        }
    }

    // Synthesize forwarding constructors imported by `using Base::Base;`.
    if (tu_ == nullptr) {
        return;
    }
    for (const UsingDecl* mud : sd->memberUsings) {
        if (mud == nullptr || mud->isDirective || mud->scopes.empty()) {
            continue;
        }
        std::string rawBase;
        for (size_t i = 0; i < mud->scopes.size(); ++i) {
            if (i > 0) {
                rawBase.append("::");
            }
            rawBase.append(mud->scopes[i]);
        }
        std::string targetBase;
        std::string sgBase;
        if (scopeGraph_.resolveTypeName(rawBase, mud->enclosingNamespaces, { }, sgBase) && structs_.contains(sgBase)) {
            targetBase = structs_.at(sgBase)->qualifiedName;
        } else if (const auto rbit = structs_.find(rawBase); rbit != structs_.end() && rbit->second != nullptr) {
            targetBase = rbit->second->qualifiedName;
        }
        const auto bit = structs_.find(targetBase);
        if (bit == structs_.end() || bit->second == nullptr || mud->name != bit->second->name) {
            continue;
        }
        const auto ovIt = overloads_.find(targetBase + "::__ctor");
        if (ovIt == overloads_.end()) {
            continue;
        }
        for (const FunctionSignature& baseSig : ovIt->second) {
            if (baseSig.decl == nullptr) {
                continue;
            }
            bool isMove = false;
            if (isCopyOrMoveCtor(baseSig.decl, targetBase, isMove) && baseSig.decl->params.size() == 1) {
                continue;
            }
            bool alreadyDeclared = false;
            for (const FunctionDecl* dm : sd->methods) {
                if (dm != nullptr && dm->isConstructor && classParamsMatch(dm->params, baseSig.decl->params)) {
                    alreadyDeclared = true;
                    break;
                }
            }
            if (alreadyDeclared) {
                continue;
            }

            auto inhOwned = std::make_unique<FunctionDecl>();
            FunctionDecl* inh = inhOwned.get();
            inh->location = mud->location;
            inh->name = sd->name;
            inh->qualifiedName = sd->qualifiedName + "::" + sd->name;
            inh->returnRichType = Type::fromTypeKind(TypeKind::Void);
            inh->returnType = TypeKind::Void;
            inh->isConstructor = true;
            inh->isMemberMethod = true;
            inh->isConstexpr = baseSig.decl->isConstexpr;
            inh->isConsteval = baseSig.decl->isConsteval;
            inh->access = baseSig.decl->access;
            inh->ownerStruct = sd->qualifiedName;
            inh->scopeNamespaces = sd->methods.empty() ? mud->enclosingNamespaces : sd->methods[0]->scopeNamespaces;
            inh->params = baseSig.decl->params;

            MemberInit baseInit;
            baseInit.memberName = targetBase;
            for (size_t pi = 0; pi < inh->params.size(); ++pi) {
                if (inh->params[pi].name.empty()) {
                    inh->params[pi].name = "__inh_p" + std::to_string(pi);
                }
                auto argOwned = std::make_unique<DeclRefExpr>();
                argOwned->location = mud->location;
                argOwned->name = inh->params[pi].name;
                DeclRefExpr* argRaw = argOwned.get();
                tu_->synthesizedNodes.push_back(std::move(argOwned));
                baseInit.args.push_back(argRaw);
            }
            if (!baseInit.args.empty()) {
                baseInit.value = baseInit.args[0];
            }
            inh->memberInits.push_back(std::move(baseInit));

            auto bodyOwned = std::make_unique<CompoundStmt>();
            bodyOwned->location = mud->location;
            inh->body = bodyOwned.get();

            sd->methods.push_back(inh);
            FunctionSignature sig {
                inh->returnRichType,
                baseSig.paramTypes,
                inh->linkage,
                true,
                inh->isConstexpr || inh->isConsteval,
                true,
                sd->qualifiedName,
                inh,
                false
            };
            overloads_[inh->qualifiedName].push_back(sig);
            overloads_[sd->qualifiedName + "::__ctor"].push_back(sig);
            functions_[inh->qualifiedName + "#" + std::to_string(sig.paramTypes.size())] = std::move(sig);
            tu_->synthesizedNodes.push_back(std::move(bodyOwned));
            tu_->synthesizedNodes.push_back(std::move(inhOwned));
        }
    }

    // [ISO/IEC 14882:2024 §9.5.2/1] Diagnose out-of-line defaulted special members that are implicitly deleted.
    for (const FunctionDecl* m : sd->methods) {
        if (m == nullptr || !m->isOutOfLineDefaulted) {
            continue;
        }
        bool wouldDelete = false;
        auto isNonTrivialStruct = [&](const Type& t, bool checkDtor, bool checkCopy, bool checkMove, bool checkDefault) -> bool {
            if (t.base != BaseTypeKind::Struct || t.isPointer() || t.isReference) {
                return false;
            }
            const auto fit = structs_.find(t.structName);
            if (fit == structs_.end() || fit->second == nullptr) {
                return false;
            }
            const StructDecl* fsd = fit->second;
            if (checkDefault && (fsd->hasUserDeclaredCtor || fsd->defaultCtorDeleted)) {
                return true;
            }
            if (checkCopy && (fsd->hasUserDeclaredCopyCtor || fsd->hasUserDeclaredCopyAssign || fsd->copyCtorDeleted)) {
                return true;
            }
            if (checkMove && (fsd->hasUserDeclaredMoveCtor || fsd->hasUserDeclaredMoveAssign || fsd->moveCtorDeleted)) {
                return true;
            }
            if (checkDtor && fsd->hasUserDeclaredDtor) {
                return true;
            }
            return false;
        };
        auto findBaseSd = [&](const BaseClassSpec& bs) -> const StructDecl* {
            const auto bit = structs_.find(bs.baseName);
            return (bit != structs_.end()) ? bit->second : nullptr;
        };
        auto hasDeletedOrPrivateSpecial = [&](const StructDecl* bsd, int kind) -> bool {
            if (bsd == nullptr) {
                return false;
            }
            if (kind == 0 && bsd->defaultCtorDeleted) {
                return true;
            }
            if (kind == 1 && bsd->copyCtorDeleted) {
                return true;
            }
            if (kind == 2 && bsd->moveCtorDeleted && bsd->copyCtorDeleted) {
                return true;
            }
            if (kind == 3 && bsd->copyAssignDeleted) {
                return true;
            }
            if (kind == 4 && bsd->moveAssignDeleted && bsd->copyAssignDeleted) {
                return true;
            }
            if (kind == 5 && bsd->destructor != nullptr && (bsd->destructor->isDeleted || bsd->destructor->access == AccessSpecifier::Private)) {
                return true;
            }
            for (const FunctionDecl* bm : bsd->methods) {
                if (bm == nullptr || bm->access != AccessSpecifier::Private) {
                    continue;
                }
                bool isMv = false;
                if (kind == 0 && bm->isConstructor && bm->params.empty()) {
                    return true;
                }
                if (kind == 1 && bm->isConstructor && isCopyOrMoveCtor(bm, bsd->qualifiedName, isMv) && !isMv) {
                    return true;
                }
                if (kind == 2 && bm->isConstructor && isCopyOrMoveCtor(bm, bsd->qualifiedName, isMv) && isMv) {
                    return true;
                }
                if (kind == 3 && bm->name == "operator=" && isCopyOrMoveAssign(bm, bsd->qualifiedName, isMv) && !isMv) {
                    return true;
                }
                if (kind == 4 && bm->name == "operator=" && isCopyOrMoveAssign(bm, bsd->qualifiedName, isMv) && isMv) {
                    return true;
                }
            }
            return false;
        };

        bool isMove = false;
        if (m->isConstructor && m->params.empty()) {
            for (const BaseClassSpec& bs : sd->bases) {
                if (hasDeletedOrPrivateSpecial(findBaseSd(bs), 0)) {
                    wouldDelete = true;
                    break;
                }
            }
            for (const StructField& f : sd->fields) {
                if (wouldDelete || f.defaultInit != nullptr) {
                    continue;
                }
                if (f.type.isReference || (f.type.isConst && f.type.base != BaseTypeKind::Struct)) {
                    wouldDelete = true;
                } else if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer()) {
                    if (const auto fit = structs_.find(f.type.structName); fit != structs_.end()) {
                        wouldDelete = hasDeletedOrPrivateSpecial(fit->second, 0)
                            || (sd->isUnion && isNonTrivialStruct(f.type, false, false, false, true));
                    }
                }
            }
        } else if (m->isConstructor && isCopyOrMoveCtor(m, sd->qualifiedName, isMove)) {
            const int bKind = isMove ? 2 : 1;
            for (const BaseClassSpec& bs : sd->bases) {
                if (hasDeletedOrPrivateSpecial(findBaseSd(bs), bKind)) {
                    wouldDelete = true;
                    break;
                }
            }
            for (const StructField& f : sd->fields) {
                if (wouldDelete) {
                    break;
                }
                if (f.type.isVolatile || (!isMove && f.type.isRvalueRef)) {
                    wouldDelete = true;
                } else if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer() && !f.type.isReference) {
                    if (const auto fit = structs_.find(f.type.structName); fit != structs_.end()) {
                        if (isMove) {
                            wouldDelete = (f.type.isConst && hasDeletedOrPrivateSpecial(fit->second, 1))
                                || hasDeletedOrPrivateSpecial(fit->second, 2)
                                || (sd->isUnion && isNonTrivialStruct(f.type, true, true, true, false));
                        } else {
                            wouldDelete = hasDeletedOrPrivateSpecial(fit->second, 1)
                                || (sd->isUnion && isNonTrivialStruct(f.type, true, true, true, false));
                        }
                    }
                }
            }
        } else if (m->name == "operator=" && isCopyOrMoveAssign(m, sd->qualifiedName, isMove)) {
            const int bKind = isMove ? 4 : 3;
            for (const BaseClassSpec& bs : sd->bases) {
                if (hasDeletedOrPrivateSpecial(findBaseSd(bs), bKind)) {
                    wouldDelete = true;
                    break;
                }
            }
            for (const StructField& f : sd->fields) {
                if (wouldDelete) {
                    break;
                }
                if (f.type.isConst || f.type.isVolatile || f.type.isReference) {
                    wouldDelete = true;
                } else if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer() && !f.type.isReference) {
                    if (const auto fit = structs_.find(f.type.structName); fit != structs_.end()) {
                        wouldDelete = hasDeletedOrPrivateSpecial(fit->second, bKind)
                            || (sd->isUnion && isNonTrivialStruct(f.type, true, true, true, false));
                    }
                }
            }
        } else if (m->isDestructor) {
            for (const BaseClassSpec& bs : sd->bases) {
                if (hasDeletedOrPrivateSpecial(findBaseSd(bs), 5)) {
                    wouldDelete = true;
                    break;
                }
            }
            for (const StructField& f : sd->fields) {
                if (wouldDelete) {
                    break;
                }
                if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer() && !f.type.isReference) {
                    if (const auto fit = structs_.find(f.type.structName); fit != structs_.end()) {
                        wouldDelete = hasDeletedOrPrivateSpecial(fit->second, 5)
                            || (sd->isUnion && isNonTrivialStruct(f.type, true, false, false, false));
                    }
                }
            }
        }

        if (wouldDelete) {
            diagnostics_.emitError(DiagnosticId::DeletedFunctionCall, m->location, m->qualifiedName);
        }
    }
}

} // namespace compiler
