/**
 * @file SemaClassTraitsConv.cpp
 * @brief Constructibility, assignability, convertibility, destructibility, and type trait dispatch.
 */
#include "SemaClassInternal.hpp"

#include <algorithm>
#include <type_traits>

namespace compiler::sema {

/// @cond INTERNAL
namespace {
struct SemaClassTraitsConvTag { };

/**
 * @brief RAII scope guard incrementing and decrementing a uint32_t recursion depth counter.
 */
struct TypeTraitDepthGuard {
    uint32_t& depth;
    explicit TypeTraitDepthGuard(uint32_t& d)
        : depth(d)
    {
        ++depth;
    }
    TypeTraitDepthGuard(const TypeTraitDepthGuard&)            = delete;
    TypeTraitDepthGuard& operator=(const TypeTraitDepthGuard&) = delete;
    TypeTraitDepthGuard(TypeTraitDepthGuard&&)                 = delete;
    TypeTraitDepthGuard& operator=(TypeTraitDepthGuard&&)      = delete;
    ~TypeTraitDepthGuard()
    {
        --depth;
    }
};

/**
 * @brief RAII scope guard enabling user-defined conversion recursion prevention.
 */
struct UserDefinedConvGuard {
    bool& active;
    explicit UserDefinedConvGuard(bool& a)
        : active(a)
    {
        active = true;
    }
    UserDefinedConvGuard(const UserDefinedConvGuard&)            = delete;
    UserDefinedConvGuard& operator=(const UserDefinedConvGuard&) = delete;
    UserDefinedConvGuard(UserDefinedConvGuard&&)                 = delete;
    UserDefinedConvGuard& operator=(UserDefinedConvGuard&&)      = delete;
    ~UserDefinedConvGuard()
    {
        active = false;
    }
};
} // namespace
/// @endcond

/// @cond INTERNAL
template <typename Tag> struct SemaAccess;

template <> struct SemaAccess<SemaClassTraitsConvTag> {
    /**
     * @brief Evaluate __is_trivially_assignable.
     */
    static bool evalTriviallyAssignable(Sema& self, const compiler::parse::Type& lhs, const compiler::parse::Type& rhs)
    {
        if (!lhs.isReference || lhs.isRvalueRef || lhs.isPointeeConst) {
            return false;
        }
        const compiler::parse::Type target = stripCvRefType(lhs);
        const compiler::parse::Type src    = stripCvRefType(rhs);
        if (isScalarLikeType(target)) {
            return isTriviallyConstructibleScalar(target, src) || (target == src);
        }
        const compiler::parse::StructDecl* sd = classFindRecord(self, target);
        return (sd != nullptr) && (src.base == compiler::parse::BaseTypeKind::Struct)
            && (src.structName == sd->qualifiedName) && !src.isPointer() && sd->isPodForLayout && !sd->isPolymorphic
            && !sd->copyAssignDeleted;
    }

    /**
     * @brief Evaluate reference temporary binding/conversion traits.
     */
    static bool evalRefTempTrait(Sema& self, const compiler::parse::Type& lhs, const compiler::parse::Type& rhs)
    {
        if (!lhs.isReference || (!lhs.isPointeeConst && !lhs.isRvalueRef)) {
            return false;
        }
        const compiler::parse::Type target = stripCvRefType(lhs);
        const compiler::parse::Type src    = stripCvRefType(rhs);
        if (target == src) {
            return false;
        }
        if ((target.base == compiler::parse::BaseTypeKind::Struct)
            && (src.base == compiler::parse::BaseTypeKind::Struct) && !target.isPointer() && !src.isPointer()
            && self.isDerivedFrom(src.structName, target.structName)) {
            return false;
        }
        if (target.isArithmetic() && (src.isArithmetic() || (src.base == compiler::parse::BaseTypeKind::Enum))) {
            return true;
        }
        return target.isPointer() && (src.isPointer() || (src.base == compiler::parse::BaseTypeKind::NullPtr));
    }

    /**
     * @brief Evaluate pointer-to-pointer conversion rules for is_convertible.
     */
    static bool evalConvertiblePointer(Sema& self, compiler::parse::TypeTraitKind kind,
        const compiler::parse::Type& fromPlain, const compiler::parse::Type& toPlain, const compiler::parse::Type& rhs)
    {
        if (fromPlain.base == compiler::parse::BaseTypeKind::NullPtr) {
            return true;
        }
        if (fromPlain.isArray() && !fromPlain.isPointer()) {
            compiler::parse::Type decayed = fromPlain;
            decayed.arrayLength           = 0u;
            decayed.isUnboundedArray      = false;
            ++decayed.pointerDepth;
            return self.evaluateTypeTrait(kind, decayed, rhs, {});
        }
        if (!fromPlain.isPointer()) {
            return false;
        }
        if ((toPlain.base == compiler::parse::BaseTypeKind::Void) && (toPlain.pointerDepth == 1u)) {
            return true;
        }
        if ((fromPlain.base == compiler::parse::BaseTypeKind::Struct)
            && (toPlain.base == compiler::parse::BaseTypeKind::Struct)
            && (fromPlain.pointerDepth == toPlain.pointerDepth)
            && self.isDerivedFrom(fromPlain.structName, toPlain.structName)) {
            return true;
        }
        return (fromPlain.base == toPlain.base) && (fromPlain.structName == toPlain.structName)
            && (fromPlain.pointerDepth == toPlain.pointerDepth);
    }

    /**
     * @brief Probe a converting constructor template without emitting candidate diagnostics.
     * @satisfies REQ-CPP23-12.2-01-L04
     */
    static bool convertsByTemplate(
        Sema& self, const compiler::parse::Type& lhs, const compiler::parse::StructDecl& record, bool needNothrow)
    {
        compiler::parse::DeclRefExpr arg;
        arg.richType               = lhs;
        arg.richType.isReference   = false;
        arg.richType.isRvalueRef   = false;
        arg.richType.canonicalType = {};
        arg.isLValue               = lhs.isReference && !lhs.isRvalueRef;
        std::string key            = record.qualifiedName + "::__ctor";
        std::vector<compiler::parse::FunctionDecl*> matches;
        bool ambiguous     = false;
        const size_t start = self.diagnostics_.snapshot();
        const bool found   = self.resolveFunctionTemplateCall(key, {}, { &arg }, matches, ambiguous, {}, true);
        self.diagnostics_.restore(start);
        if (!found || ambiguous || (matches.size() != 1u) || (matches.front() == nullptr)) {
            return false;
        }
        const compiler::parse::FunctionDecl* ctor = matches.front();
        return !ctor->isDeleted && !self.isExplicitConstructorOrOp(ctor)
            && (ctor->access == compiler::parse::AccessSpecifier::Public) && satisfiesNothrow(ctor, needNothrow);
    }

    /**
     * @brief Evaluate user-defined converting constructor and conversion operator checks.
     */
    static bool evalUserDefinedConversion(Sema& self, compiler::parse::TypeTraitKind kind,
        const compiler::parse::Type& lhs, const compiler::parse::Type& rhs, bool needNothrow)
    {
        if (self.typeTraitInUserDefined_) {
            return false;
        }
        const UserDefinedConvGuard udcGuard(self.typeTraitInUserDefined_);
        const compiler::parse::Type fromPlain   = stripCvRefType(lhs);
        const compiler::parse::Type toPlain     = stripCvRefType(rhs);
        const compiler::parse::StructDecl* toSd = classFindRecord(self, toPlain);
        if (toSd != nullptr) {
            if ((fromPlain.base == compiler::parse::BaseTypeKind::Struct) && !fromPlain.isPointer()
                && self.isDerivedFrom(fromPlain.structName, toSd->qualifiedName)) {
                return !toSd->copyCtorDeleted || !toSd->moveCtorDeleted;
            }
            for (const compiler::parse::FunctionDecl* c : toSd->methods) {
                if ((c == nullptr) || !c->isConstructor || self.isExplicitConstructorOrOp(c) || c->isDeleted
                    || (c->params.size() != 1u)) {
                    continue;
                }
                if (!(stripCvRefType(c->params[0].richType) == toPlain)
                    && self.evaluateTypeTrait(kind, lhs, c->params[0].richType, {})) {
                    return satisfiesNothrow(c, needNothrow);
                }
            }
            if (convertsByTemplate(self, lhs, *toSd, needNothrow)) {
                return true;
            }
        }
        const compiler::parse::StructDecl* fromSd = classFindRecord(self, fromPlain);
        if (fromSd == nullptr) {
            return false;
        }
        for (const compiler::parse::FunctionDecl* m : fromSd->methods) {
            if ((m != nullptr) && !self.isExplicitConstructorOrOp(m) && !m->isDeleted && m->params.empty()
                && m->name.starts_with("operator ") && self.evaluateTypeTrait(kind, m->returnRichType, rhs, {})) {
                return satisfiesNothrow(m, needNothrow);
            }
        }
        return false;
    }

    /**
     * @brief Evaluate __is_convertible and __is_nothrow_convertible.
     */
    static bool isValueVoidType(const compiler::parse::Type& t)
    {
        return (t.base == compiler::parse::BaseTypeKind::Void) && !t.isPointer() && !t.isReference;
    }

    static bool evalConvertibleTrait(Sema& self, compiler::parse::TypeTraitKind kind, const compiler::parse::Type& lhs,
        const compiler::parse::Type& rhs)
    {
        const bool needNothrow = (kind == compiler::parse::TypeTraitKind::IsNothrowConvertible);
        if (isValueVoidType(rhs)) {
            return true;
        }
        if (isValueVoidType(lhs)
            || ((rhs.isArray() || (rhs.base == compiler::parse::BaseTypeKind::Function)) && !rhs.isPointer()
                && !rhs.isReference)) {
            return false;
        }
        if (lhs == rhs) {
            return true;
        }
        const compiler::parse::Type fromPlain = stripCvRefType(lhs);
        const compiler::parse::Type toPlain   = stripCvRefType(rhs);
        if (rhs.isReference) {
            return evalConvertibleRef(self, lhs, rhs, needNothrow);
        }
        if ((fromPlain == toPlain) && !toPlain.isPointer()) {
            const compiler::parse::StructDecl* sd = classFindRecord(self, toPlain);
            return (sd == nullptr)
                || checkImplicitCopyMoveConvert(sd, lhs.isRvalueRef || !lhs.isReference, needNothrow);
        }
        if (toPlain.isArithmetic() && fromPlain.isArithmetic()) {
            return true;
        }
        if (toPlain.isArithmetic() && (fromPlain.base == compiler::parse::BaseTypeKind::Enum)
            && !fromPlain.isPointer()) {
            const compiler::parse::EnumDecl* ed = classFindEnum(self, fromPlain);
            return (ed != nullptr) && !ed->isScoped;
        }
        if ((toPlain.base == compiler::parse::BaseTypeKind::Bool) && !toPlain.isPointer()
            && (fromPlain.isPointer() || (fromPlain.base == compiler::parse::BaseTypeKind::NullPtr))) {
            return true;
        }
        if (toPlain.isPointer() && evalConvertiblePointer(self, kind, fromPlain, toPlain, rhs)) {
            return true;
        }
        // [ISO/IEC 14882:2024 §12.2.4.2] Implicit conversion permits at most one user-defined conversion.
        return evalUserDefinedConversion(self, kind, lhs, rhs, needNothrow);
    }

    /**
     * @brief Evaluate reference-destination conversion rules for is_convertible.
     */
    static bool evalConvertibleRef(
        Sema& self, const compiler::parse::Type& lhs, const compiler::parse::Type& rhs, bool needNothrow)
    {
        const compiler::parse::Type fromPlain = stripCvRefType(lhs);
        const compiler::parse::Type toPlain   = stripCvRefType(rhs);
        if (fromPlain == toPlain) {
            return canBindSamePlainReference(lhs, rhs);
        }
        if ((fromPlain.base == compiler::parse::BaseTypeKind::Struct)
            && (toPlain.base == compiler::parse::BaseTypeKind::Struct) && !fromPlain.isPointer() && !toPlain.isPointer()
            && self.isDerivedFrom(fromPlain.structName, toPlain.structName)) {
            return rhs.isPointeeConst || rhs.isRvalueRef || (lhs.isReference && !lhs.isRvalueRef);
        }
        if (rhs.isPointeeConst || rhs.isRvalueRef) {
            return self.evaluateTypeTrait(needNothrow ? compiler::parse::TypeTraitKind::IsNothrowConvertible
                                                      : compiler::parse::TypeTraitKind::IsConvertible,
                lhs, toPlain, {});
        }
        return false;
    }

    /**
     * @brief Evaluate default construction (0 args) for is_constructible / is_nothrow_constructible.
     */
    static bool evalDefaultConstruct(
        Sema& self, compiler::parse::TypeTraitKind kind, const compiler::parse::Type& lhs, bool needNothrow)
    {
        if (lhs.isReference) {
            return false;
        }
        if (lhs.isArray() && !lhs.isPointer()) {
            compiler::parse::Type elem = lhs;
            elem.arrayLength           = 0u;
            return self.evaluateTypeTrait(kind, elem, {}, {});
        }
        if (isScalarLikeType(lhs)) {
            return true;
        }
        const compiler::parse::StructDecl* sd = classFindRecord(self, lhs);
        if ((sd == nullptr) || sd->isForwardDecl || sd->isAbstract || sd->defaultCtorDeleted) {
            return false;
        }
        if (!sd->hasUserDeclaredCtor) {
            return true;
        }
        for (const compiler::parse::FunctionDecl* c : sd->methods) {
            if ((c == nullptr) || !c->isConstructor || c->isDeleted) {
                continue;
            }
            if (c->params.empty() || (c->params[0].defaultValue != nullptr)) {
                return satisfiesNothrow(c, needNothrow);
            }
        }
        return false;
    }

    /**
     * @brief Evaluate parenthesized array construction for 1 or more arguments.
     */
    static bool evalArrayConstruct(Sema& self, const TraitQuery& q, const compiler::parse::Type& target)
    {
        if (q.extraArgs.size() > target.arrayLength) {
            return false;
        }
        const compiler::parse::Type elemT = extractArrayElementType(target, self.tu_);
        for (const compiler::parse::Type& ea : q.extraArgs) {
            if (!self.evaluateTypeTrait(q.kind, elemT, {}, { ea })) {
                return false;
            }
        }
        return (q.extraArgs.size() == target.arrayLength) || self.evaluateTypeTrait(q.kind, elemT, {}, {});
    }

    /**
     * @brief Evaluate one aggregate element initialization against a single constructor argument.
     */
    static bool evalAggregateElem(Sema& self, compiler::parse::TypeTraitKind kind, const compiler::parse::Type& elemT,
        const compiler::parse::Type& argT, bool needNothrow)
    {
        if ((elemT.base == compiler::parse::BaseTypeKind::Struct) || elemT.isArray()) {
            return self.evaluateTypeTrait(kind, elemT, {}, { argT });
        }
        return self.evaluateTypeTrait(needNothrow ? compiler::parse::TypeTraitKind::IsNothrowConvertible
                                                  : compiler::parse::TypeTraitKind::IsConvertible,
            argT, elemT, {});
    }

    /**
     * @brief Evaluate P0960R3 parenthesized aggregate initialization for is_constructible.
     */
    static bool evalAggregateConstruct(
        Sema& self, const TraitQuery& q, const compiler::parse::StructDecl* sd, bool needNothrow)
    {
        if (sd->isForwardDecl || sd->isAbstract || sd->hasUserDeclaredCtor || sd->isPolymorphic) {
            return false;
        }
        if (sd->isUnion && (q.extraArgs.size() > 1u)) {
            return false;
        }
        std::vector<compiler::parse::Type> aggElems;
        std::vector<bool> hasDefInit;
        if (!collectAggregateElements(sd, aggElems, hasDefInit) || (q.extraArgs.size() > aggElems.size())) {
            return false;
        }
        for (size_t i = 0u; i < q.extraArgs.size(); ++i) {
            if (!evalAggregateElem(self, q.kind, aggElems[i], q.extraArgs[i], needNothrow)) {
                return false;
            }
        }
        if (sd->isUnion) {
            return true;
        }
        for (size_t j = q.extraArgs.size(); j < aggElems.size(); ++j) {
            if (!hasDefInit[j] && !self.evaluateTypeTrait(q.kind, aggElems[j], {}, {})) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Probe a constructor template for direct-initialization traits without emitting diagnostics.
     */
    static bool constructsByTemplate(
        Sema& self, const TraitQuery& q, const compiler::parse::StructDecl& record, bool needNothrow)
    {
        std::vector<compiler::parse::DeclRefExpr> args(q.extraArgs.size());
        std::vector<compiler::parse::Expr*> argPtrs;
        argPtrs.reserve(q.extraArgs.size());
        for (size_t i = 0u; i < q.extraArgs.size(); ++i) {
            args[i].richType               = q.extraArgs[i];
            args[i].richType.isReference   = false;
            args[i].richType.isRvalueRef   = false;
            args[i].richType.canonicalType = {};
            args[i].isLValue               = q.extraArgs[i].isReference && !q.extraArgs[i].isRvalueRef;
            argPtrs.push_back(&args[i]);
        }
        std::string key = record.qualifiedName + "::__ctor";
        std::vector<compiler::parse::FunctionDecl*> matches;
        bool ambiguous     = false;
        const size_t start = self.diagnostics_.snapshot();
        const bool found   = self.resolveFunctionTemplateCall(key, {}, argPtrs, matches, ambiguous, {}, true);
        self.diagnostics_.restore(start);
        if (!found || ambiguous || (matches.size() != 1u) || (matches.front() == nullptr)) {
            return false;
        }
        const compiler::parse::FunctionDecl* ctor = matches.front();
        return !ctor->isDeleted && (ctor->access == compiler::parse::AccessSpecifier::Public)
            && satisfiesNothrow(ctor, needNothrow);
    }

    /**
     * @brief Check explicit or implicit constructors matching extraArgs.
     */
    static bool matchStructConstructor(
        Sema& self, const TraitQuery& q, const compiler::parse::StructDecl* sd, bool needNothrow)
    {
        const compiler::parse::TypeTraitKind convKind = needNothrow
            ? compiler::parse::TypeTraitKind::IsNothrowConvertible
            : compiler::parse::TypeTraitKind::IsConvertible;
        for (const compiler::parse::FunctionDecl* c : sd->methods) {
            if ((c == nullptr) || !c->isConstructor || c->isDeleted || (q.extraArgs.size() > c->params.size())) {
                continue;
            }
            bool ok = true;
            for (size_t i = 0u; i < q.extraArgs.size(); ++i) {
                if (!self.evaluateTypeTrait(convKind, q.extraArgs[i], c->params[i].richType, {})) {
                    ok = false;
                    break;
                }
            }
            if (ok
                && ((q.extraArgs.size() == c->params.size())
                    || (c->params[q.extraArgs.size()].defaultValue != nullptr))) {
                return satisfiesNothrow(c, needNothrow);
            }
        }
        if (constructsByTemplate(self, q, *sd, needNothrow)) {
            return true;
        }
        return evalAggregateConstruct(self, q, sd, needNothrow);
    }

    /**
     * @brief Evaluate single-argument construction for is_constructible / is_nothrow_constructible.
     */
    static bool evalSingleArgConstruct(
        Sema& self, const TraitQuery& q, const compiler::parse::Type& target, bool needNothrow)
    {
        const compiler::parse::Type rawArg            = q.extraArgs[0];
        const compiler::parse::Type argPlain          = stripCvRefType(rawArg);
        const compiler::parse::TypeTraitKind convKind = needNothrow
            ? compiler::parse::TypeTraitKind::IsNothrowConvertible
            : compiler::parse::TypeTraitKind::IsConvertible;
        if (q.lhs.isReference) {
            return self.evaluateTypeTrait(convKind, rawArg, q.lhs, {});
        }
        if (isScalarLikeType(target)) {
            return self.evaluateTypeTrait(convKind, rawArg, target, {})
                || (target.isArithmetic() && (argPlain.base == compiler::parse::BaseTypeKind::Enum)
                    && !argPlain.isPointer())
                || ((target.base == compiler::parse::BaseTypeKind::Enum) && argPlain.isArithmetic());
        }
        if (target.isArray() && !target.isPointer()) {
            return evalArrayConstruct(self, q, target);
        }
        const compiler::parse::StructDecl* sd = classFindRecord(self, target);
        if (sd == nullptr) {
            return false;
        }
        if ((argPlain == target) && !argPlain.isPointer()) {
            return checkCopyMoveCtorNoexcept(sd, rawArg.isRvalueRef || !rawArg.isReference, needNothrow);
        }
        return matchStructConstructor(self, q, sd, needNothrow);
    }

    /**
     * @brief Evaluate __is_constructible and __is_nothrow_constructible.
     */
    static bool evalConstructTrait(Sema& self, const TraitQuery& q)
    {
        const bool needNothrow = (q.kind == compiler::parse::TypeTraitKind::IsNothrowConstructible);
        if ((isVoidOrFuncType(q.lhs) && !q.lhs.isReference)
            || (q.lhs.isUnboundedArray && !q.lhs.isPointer() && !q.lhs.isReference)) {
            return false;
        }
        const compiler::parse::Type target      = stripCvRefType(q.lhs);
        const compiler::parse::StructDecl* sd_1 = classFindRecord(self, target);
        if ((sd_1 != nullptr) && (sd_1->isForwardDecl || sd_1->isAbstract) && !q.lhs.isReference) {
            return false;
        }
        if (q.extraArgs.empty()) {
            return evalDefaultConstruct(self, q.kind, q.lhs, needNothrow);
        }
        if (q.extraArgs.size() == 1u) {
            return evalSingleArgConstruct(self, q, target, needNothrow);
        }
        if (target.isArray() && !target.isPointer() && !q.lhs.isReference) {
            return evalArrayConstruct(self, q, target);
        }
        const compiler::parse::StructDecl* sd = classFindRecord(self, target);
        return (sd != nullptr) && !sd->isForwardDecl && !sd->isAbstract
            && matchStructConstructor(self, q, sd, needNothrow);
    }

    /**
     * @brief Evaluate __is_assignable and __is_nothrow_assignable.
     */
    static bool evalAssignTrait(Sema& self, compiler::parse::TypeTraitKind kind, const compiler::parse::Type& lhs,
        const compiler::parse::Type& rhs)
    {
        const bool needNothrow             = (kind == compiler::parse::TypeTraitKind::IsNothrowAssignable);
        const compiler::parse::Type target = stripCvRefType(lhs);
        const compiler::parse::Type src    = stripCvRefType(rhs);
        if ((isVoidOrFuncType(target) || (target.isArray() && !target.isPointer()))
            || (lhs.isPointeeConst || (lhs.isConst && !lhs.isReference))) {
            return false;
        }
        const compiler::parse::TypeTraitKind convKind = needNothrow
            ? compiler::parse::TypeTraitKind::IsNothrowConvertible
            : compiler::parse::TypeTraitKind::IsConvertible;
        if (isScalarLikeType(target)) {
            return lhs.isReference && !lhs.isRvalueRef && self.evaluateTypeTrait(convKind, rhs, target, {});
        }
        const compiler::parse::StructDecl* sd = classFindRecord(self, target);
        if ((sd == nullptr) || sd->isForwardDecl) {
            return false;
        }
        if ((target == src) && !src.isPointer()) {
            return checkSameTypeAssign(sd, rhs.isRvalueRef || !rhs.isReference, needNothrow);
        }
        for (const compiler::parse::FunctionDecl* m : sd->methods) {
            if ((m != nullptr) && (m->name == "operator=") && (m->params.size() == 1u) && !m->isDeleted
                && self.evaluateTypeTrait(convKind, rhs, m->params[0].richType, {})) {
                return satisfiesNothrow(m, needNothrow);
            }
        }
        return false;
    }

    /**
     * @brief Evaluate __is_destructible and __is_nothrow_destructible.
     */
    static bool evalDestructTrait(Sema& self, compiler::parse::TypeTraitKind kind, const compiler::parse::Type& lhs)
    {
        const bool needNothrow = (kind == compiler::parse::TypeTraitKind::IsNothrowDestructible);
        if (lhs.isReference) {
            return true;
        }
        if ((isVoidOrFuncType(lhs) || lhs.isUnboundedArray) && !lhs.isPointer()) {
            return false;
        }
        if (lhs.isArray() && !lhs.isPointer()) {
            compiler::parse::Type elem = lhs;
            elem.arrayLength           = 0u;
            return self.evaluateTypeTrait(kind, elem, {}, {});
        }
        if (isScalarLikeType(lhs)) {
            return true;
        }
        const compiler::parse::StructDecl* sd = classFindRecord(self, lhs);
        if ((sd == nullptr) || sd->isForwardDecl) {
            return false;
        }
        if (sd->destructor == nullptr) {
            return true;
        }
        if (sd->destructor->isDeleted || (sd->destructor->access == compiler::parse::AccessSpecifier::Private)) {
            return false;
        }
        return !needNothrow || sd->destructor->isDefaulted || sd->destructor->isNoexcept;
    }

    /**
     * @brief Dispatch a TraitQuery to its specialized handler.
     */
    static bool dispatchTypeTrait(Sema& self, const TraitQuery& q)
    {
        switch (q.kind) {
        case compiler::parse::TypeTraitKind::IsClass:
        case compiler::parse::TypeTraitKind::IsUnion:
        case compiler::parse::TypeTraitKind::IsEmpty:
        case compiler::parse::TypeTraitKind::IsPolymorphic:
        case compiler::parse::TypeTraitKind::IsAbstract:
        case compiler::parse::TypeTraitKind::IsFinal:
        case compiler::parse::TypeTraitKind::HasVirtualDestructor:
            return classEvalRecordPropertyTrait(self, q.kind, q.lhs);
        case compiler::parse::TypeTraitKind::IsEnum:
            return classFindEnum(self, q.lhs) != nullptr;
        case compiler::parse::TypeTraitKind::IsScopedEnum: {
            const compiler::parse::EnumDecl* ed = classFindEnum(self, q.lhs);
            return (ed != nullptr) && ed->isScoped;
        }
        case compiler::parse::TypeTraitKind::IsTrivial:
        case compiler::parse::TypeTraitKind::IsTriviallyCopyable:
        case compiler::parse::TypeTraitKind::IsPod:
        case compiler::parse::TypeTraitKind::IsStandardLayout:
        case compiler::parse::TypeTraitKind::IsAggregate:
        case compiler::parse::TypeTraitKind::IsImplicitLifetime:
            return classEvalTrivialityTrait(self, q.kind, q.lhs);
        case compiler::parse::TypeTraitKind::IsBaseOf:
        case compiler::parse::TypeTraitKind::IsPointerInterconvertibleBaseOf:
            return classEvalInheritanceTrait(self, q.kind, q.lhs, q.rhs);
        case compiler::parse::TypeTraitKind::IsTriviallyDestructible:
            return classIsTriviallyDestructible(self, q.lhs);
        case compiler::parse::TypeTraitKind::IsTriviallyConstructible:
            return classEvalTriviallyConstructible(self, q);
        case compiler::parse::TypeTraitKind::IsTriviallyAssignable:
            return evalTriviallyAssignable(self, q.lhs, q.rhs);
        case compiler::parse::TypeTraitKind::HasUniqueObjectRepresentations:
            return classHasUniqueRepr(self, q.lhs);
        case compiler::parse::TypeTraitKind::IsLayoutCompatible:
            return classIsLayoutCompat(self, q.lhs, q.rhs);
        case compiler::parse::TypeTraitKind::ReferenceConstructsFromTemporary:
        case compiler::parse::TypeTraitKind::ReferenceConvertsFromTemporary:
        case compiler::parse::TypeTraitKind::ReferenceBindsToTemporary:
            return evalRefTempTrait(self, q.lhs, q.rhs);
        case compiler::parse::TypeTraitKind::IsFunction:
            return (q.lhs.base == compiler::parse::BaseTypeKind::Function) && !q.lhs.isPointer() && !q.lhs.isReference
                && !q.lhs.isArray();
        case compiler::parse::TypeTraitKind::IsSame:
            return q.lhs == q.rhs;
        case compiler::parse::TypeTraitKind::IsConvertible:
        case compiler::parse::TypeTraitKind::IsNothrowConvertible:
            return evalConvertibleTrait(self, q.kind, q.lhs, q.rhs);
        case compiler::parse::TypeTraitKind::IsConstructible:
        case compiler::parse::TypeTraitKind::IsNothrowConstructible:
            return evalConstructTrait(self, q);
        case compiler::parse::TypeTraitKind::IsAssignable:
        case compiler::parse::TypeTraitKind::IsNothrowAssignable:
            return evalAssignTrait(self, q.kind, q.lhs, q.rhs);
        case compiler::parse::TypeTraitKind::IsDestructible:
        case compiler::parse::TypeTraitKind::IsNothrowDestructible:
            return evalDestructTrait(self, q.kind, q.lhs);
        default:
            return false;
        }
    }
};
/// @endcond

bool Sema::evaluateTypeTrait(compiler::parse::TypeTraitKind kind, const compiler::parse::Type& lhs,
    const compiler::parse::Type& rhs, const std::vector<compiler::parse::Type>& extraArgs)
{
    const TypeTraitDepthGuard depthGuard(typeTraitDepth_);
    if (typeTraitDepth_ > 16u) {
        return false;
    }
    const TraitQuery query { kind, lhs, rhs, extraArgs };
    return SemaAccess<SemaClassTraitsConvTag>::dispatchTypeTrait(*this, query);
}

} // namespace compiler::sema
