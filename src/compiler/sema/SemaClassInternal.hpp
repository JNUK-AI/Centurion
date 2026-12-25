/**
 * @file SemaClassInternal.hpp
 * @brief Internal shared helper declarations for split Sema class translation units.
 */
#pragma once

#include "compiler/sema/Sema.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace compiler::sema {

/// @cond INTERNAL
/**
 * @brief Bundled arguments for Sema::evaluateTypeTrait delegation helpers.
 */
struct TraitQuery {
    compiler::parse::TypeTraitKind kind;
    const compiler::parse::Type& lhs;
    const compiler::parse::Type& rhs;
    const std::vector<compiler::parse::Type>& extraArgs;
};

/**
 * @brief Bundled state for step-by-step struct layout calculations.
 */
struct StructLayoutState {
    uint64_t offset { 0u };
    uint64_t maxAlign { 1u };
    uint64_t dataSize { 0u };
    uint64_t bfUnitOffset { 0u };
    uint64_t bfUnitBytes { 0u };
    uint32_t bfNextBit { 0u };
    bool inBitfieldUnit { false };
    std::vector<std::pair<std::string, uint64_t>> occupiedEmptyOffsets;
};

/**
 * @brief Bundled target base info when appending base subobjects into a derived layout.
 */
struct BasePlacement {
    const compiler::parse::StructDecl* baseSd { nullptr };
    uint64_t offsetBytes { 0u };
    compiler::parse::AccessSpecifier access { compiler::parse::AccessSpecifier::Public };
    bool isPrimary { false };
};

/**
 * @brief Check whether a non-virtual member struct's special members trigger union deletion.
 */
struct SpecialMemberChecks {
    bool checkDtor { false };
    bool checkCopy { false };
    bool checkMove { false };
    bool checkDefault { false };
};

/**
 * @brief Special member kind selector for defaulted special-member deletion diagnostics.
 */
enum class SpecialMemberKind : uint8_t {
    DefaultCtor = 0,
    CopyCtor    = 1,
    MoveCtor    = 2,
    CopyAssign  = 3,
    MoveAssign  = 4,
    Destructor  = 5
};

/**
 * @brief Return whether text starts with any prefix in the supplied fixed table.
 * @param text Candidate string slice.
 * @param prefixes Prefix candidates to test.
 * @return True when one prefix matches.
 */
template <size_t N> bool startsWithAny(std::string_view text, const std::array<std::string_view, N>& prefixes)
{
    for (const std::string_view prefix : prefixes) {
        if (text.starts_with(prefix)) {
            return true;
        }
    }
    return false;
}

std::string leafName(const std::string& qname);
std::string joinScopes(const std::vector<std::string>& scopes);
compiler::parse::AccessSpecifier combineAccess(
    compiler::parse::AccessSpecifier baseAccess, compiler::parse::AccessSpecifier memberAccess);
bool classParamsMatch(
    const std::vector<compiler::parse::ParamDecl>& lhs, const std::vector<compiler::parse::ParamDecl>& rhs);
size_t operatorPrefixLen(std::string_view s);
void collectVirtualBasesPreOrder(const compiler::parse::StructDecl* sd,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs,
    std::unordered_set<std::string>& visited, std::vector<std::string>& outOrder);
bool isCopyOrMoveCtor(const compiler::parse::FunctionDecl* ctor, const std::string& ownerStruct, bool& outIsMove);
bool isCopyOrMoveAssign(const compiler::parse::FunctionDecl* method, const std::string& ownerStruct, bool& outIsMove);
bool isScalarLikeType(const compiler::parse::Type& t);
compiler::parse::Type stripCvRefType(compiler::parse::Type t);
std::string_view stripTmplArgsView(const std::string& s);
bool isVoidOrFuncType(const compiler::parse::Type& t);
compiler::parse::Type extractArrayElementType(
    const compiler::parse::Type& target, const compiler::parse::TranslationUnit* tu);
std::vector<std::string> splitQualifiedComponents(const std::string& qualifiedName, bool includeLeaf);
std::vector<std::string> buildBaseNsHints(const std::string& qualifiedName);
bool matchesVirtualSignature(const compiler::parse::FunctionDecl* cand, const compiler::parse::FunctionDecl* pureVm);
bool inheritsVirtualBase(const compiler::parse::StructDecl* subSd, const std::string& vbName);
bool collectAggregateElements(const compiler::parse::StructDecl* sd, std::vector<compiler::parse::Type>& outElems,
    std::vector<bool>& outHasDefInit);
bool matchesStructName(const std::string& qual, const compiler::parse::StructDecl* sd);
bool secondaryVtableHasPureVirtual(
    const std::vector<compiler::parse::FunctionDecl*>& secVtbl, const compiler::parse::StructDecl* sd);
std::vector<const compiler::parse::FunctionDecl*> collectNonDtorVirtuals(const compiler::parse::StructDecl* vbSd);
bool methodsContainOverride(
    const std::vector<compiler::parse::FunctionDecl*>& methods, const compiler::parse::FunctionDecl* targetVm);
bool canBindSamePlainReference(const compiler::parse::Type& lhs, const compiler::parse::Type& rhs);
bool satisfiesNothrow(const compiler::parse::FunctionDecl* c, bool needNothrow);
bool checkCopyMoveCtorNoexcept(const compiler::parse::StructDecl* sd, bool isMove, bool needNothrow);
bool checkImplicitCopyMoveConvert(const compiler::parse::StructDecl* sd, bool isMove, bool needNothrow);
bool isTriviallyConstructibleScalar(const compiler::parse::Type& target, const compiler::parse::Type& src);
bool checkSameTypeAssign(const compiler::parse::StructDecl* sd, bool isMove, bool needNothrow);

/**
 * @brief Test whether a virtual method entry in baseList matches a candidate method signature.
 * @param methods Vtable method list.
 * @param method Candidate overriding method.
 * @param matcher Signature comparison callback.
 * @return True when a matching virtual slot exists.
 */
template <typename Matcher>
bool matchesAnyVtableSlot(const std::vector<compiler::parse::FunctionDecl*>& methods,
    const compiler::parse::FunctionDecl* method, const Matcher& matcher)
{
    for (const compiler::parse::FunctionDecl* bvm : methods) {
        if (bvm == nullptr) {
            continue;
        }
        const bool bothDtors = bvm->isDestructor && method->isDestructor;
        if (bothDtors || ((bvm->name == method->name) && matcher(bvm->params, method->params))) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Test whether a derived class's direct base or virtual base has a matching virtual method.
 * @param bSd Base struct declaration.
 * @param method Candidate overriding method.
 * @param matcher Signature comparison callback.
 * @return True when any primary or secondary vtable on bSd matches method.
 */
template <typename Matcher>
bool matchesStructVtables(
    const compiler::parse::StructDecl* bSd, const compiler::parse::FunctionDecl* method, const Matcher& matcher)
{
    if (matchesAnyVtableSlot(bSd->vtableMethods, method, matcher)) {
        return true;
    }
    for (const std::vector<compiler::parse::FunctionDecl*>& secVtbl : bSd->secondaryVtables) {
        if (matchesAnyVtableSlot(secVtbl, method, matcher)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Check whether a struct's own fields include non-zero storage, non-public members, or NSDMIs.
 * @param ownFields Own field declarations of the struct.
 * @param allPublic Output flag cleared if any field is non-public.
 * @param hasDefInit Output flag set if any field has a default initializer.
 * @param evalBitfield Callback evaluating bit-field widths.
 * @return True when at least one own field consumes non-zero storage.
 */
template <typename EvalFn>
bool inspectOwnFieldsForFlags(const std::vector<compiler::parse::StructField>& ownFields, bool& allPublic,
    bool& hasDefInit, const EvalFn& evalBitfield)
{
    bool nonZero = false;
    for (const compiler::parse::StructField& f : ownFields) {
        if (f.access != compiler::parse::AccessSpecifier::Public) {
            allPublic = false;
        }
        if (f.defaultInit != nullptr) {
            hasDefInit = true;
        }
        if (f.bitfieldWidth != nullptr) {
            int64_t bw = 1;
            if (evalBitfield(f.bitfieldWidth, bw) && (bw > 0)) {
                nonZero = true;
            }
        } else {
            nonZero = true;
        }
    }
    return nonZero;
}

/**
 * @brief Apply any class-scope using-declaration access override onto an inherited field.
 * @param sd Derived struct declaration.
 * @param memberName Unqualified field name.
 * @param winningField Field descriptor updated in place when matched.
 * @param isDerivedFn Callback checking inheritance relation.
 */
template <typename DerivedFn>
void applyMemberUsingAccess(const compiler::parse::StructDecl* sd, const std::string& memberName,
    compiler::parse::StructField& winningField, const DerivedFn& isDerivedFn)
{
    for (const compiler::parse::UsingDecl* mud : sd->memberUsings) {
        if ((mud == nullptr) || mud->isDirective || (mud->name != memberName) || mud->scopes.empty()) {
            continue;
        }
        const std::string rawBase = joinScopes(mud->scopes);
        if ((rawBase == winningField.ownerStruct) || (rawBase == leafName(winningField.ownerStruct))
            || isDerivedFn(rawBase, winningField.ownerStruct)) {
            winningField.access      = mud->access;
            winningField.ownerStruct = sd->qualifiedName;
            return;
        }
    }
}

// Cross-TU wrappers for SemaAccess helpers
bool classEvalConst(Sema& self, compiler::parse::Expr* expr, int64_t& outVal);
compiler::parse::StructDecl* classFindRecord(Sema& self, const compiler::parse::Type& t);
compiler::parse::EnumDecl* classFindEnum(Sema& self, const compiler::parse::Type& t);
bool classIsTriviallyDestructible(Sema& self, const compiler::parse::Type& root);
bool classHasUniqueRepr(Sema& self, const compiler::parse::Type& root);
bool classIsLayoutCompat(Sema& self, const compiler::parse::Type& a, const compiler::parse::Type& b);
bool classEvalRecordPropertyTrait(Sema& self, compiler::parse::TypeTraitKind kind, const compiler::parse::Type& lhs);
bool classEvalTrivialityTrait(Sema& self, compiler::parse::TypeTraitKind kind, const compiler::parse::Type& lhs);
bool classEvalInheritanceTrait(Sema& self, compiler::parse::TypeTraitKind kind, const compiler::parse::Type& lhs,
    const compiler::parse::Type& rhs);
bool classEvalTriviallyConstructible(Sema& self, const TraitQuery& q);
void classRecordVbaseRelayoutDeps(
    Sema& self, compiler::parse::StructDecl* sd, const std::vector<std::string>& vbaseOrder);
int64_t classFindPrimaryBaseIdx(const Sema& self, const compiler::parse::StructDecl* sd);
std::vector<compiler::parse::FunctionDecl*> classBuildSecondaryTable(const Sema& self,
    const compiler::parse::StructDecl* sd, const std::vector<compiler::parse::FunctionDecl*>& baseTable);
std::vector<compiler::parse::StructField> classResolveOwnFields(Sema& self, compiler::parse::StructDecl* sd);
void classUpdateDestructorRequirement(Sema& self, compiler::parse::StructDecl* sd);
bool classRecomputeAbstractStatus(const Sema& self, compiler::parse::StructDecl* sd);
bool classProcessStaticConstants(Sema& self, const compiler::parse::StructDecl* sd);
void classPropagateDeferredRelayout(Sema& self, const compiler::parse::StructDecl* sd);
void assignDtorVtableSlot(compiler::parse::StructDecl* sd, compiler::parse::FunctionDecl* dtor, int32_t baseSlot);
/// @endcond

} // namespace compiler::sema
