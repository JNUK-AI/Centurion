/**
 * @file SemaOverload.cpp
 * @brief Implicit conversion sequences, overload resolution, default arguments, and C++23 comparisons.
 */
#include "SemaOverloadInternal.hpp"

#include <algorithm>
#include <limits>
#include <queue>
#include <unordered_set>

namespace compiler::sema {

/// @cond INTERNAL
bool hasTrailingDefaults(const compiler::parse::FunctionDecl* decl, size_t paramCount, size_t startIdx)
{
    for (size_t k = startIdx; k < paramCount; ++k) {
        if ((decl == nullptr) || (k >= decl->params.size()) || (decl->params[k].defaultValue == nullptr)) {
            return false;
        }
    }
    return true;
}
/// @endcond

namespace {

struct SemaOverloadRankTag { };

/**
 * @brief Count cv-qualifiers added by a conversion sequence.
 * @param ics ImplicitConversionSequence to score.
 * @return Added qualifier count (0, 1, or 2).
 */
int cvAddedScore(const ImplicitConversionSequence& ics)
{
    return (ics.addsConst ? 1 : 0) + (ics.addsVolatile ? 1 : 0);
}

/**
 * @brief Compare reference-binding tie-breakers for ExactMatch ICS entries.
 * @param lhs First exact-match ICS.
 * @param rhs Second exact-match ICS.
 * @return Negative when lhs is better, positive when rhs is better, zero when tied.
 */
int compareExactRefTieBreak(const ImplicitConversionSequence& lhs, const ImplicitConversionSequence& rhs)
{
    if (lhs.isReferenceBinding && rhs.isReferenceBinding) {
        if (lhs.bindsRvalueToRvalueRef != rhs.bindsRvalueToRvalueRef) {
            return lhs.bindsRvalueToRvalueRef ? -1 : 1;
        }
        if (lhs.bindsLvalueToLvalueRef != rhs.bindsLvalueToLvalueRef) {
            return lhs.bindsLvalueToLvalueRef ? -1 : 1;
        }
    }
    if (lhs.isReferenceBinding == rhs.isReferenceBinding) {
        const int cvA = cvAddedScore(lhs);
        const int cvB = cvAddedScore(rhs);
        if (cvA != cvB) {
            return cvA - cvB;
        }
    }
    return 0;
}

/**
 * @brief Compare two ExactMatch implicit conversion sequences per ISO §12.2.4.3.
 * @param lhs First exact-match ICS.
 * @param rhs Second exact-match ICS.
 * @return Negative when lhs is better, positive when rhs is better, zero when tied.
 */
int compareExactMatchICS(const ImplicitConversionSequence& lhs, const ImplicitConversionSequence& rhs)
{
    const bool aDecay = ((lhs.primaryKind == ConversionKind::ArrayToPointer)
        || (lhs.primaryKind == ConversionKind::FunctionToPointer));
    const bool bDecay = ((rhs.primaryKind == ConversionKind::ArrayToPointer)
        || (rhs.primaryKind == ConversionKind::FunctionToPointer));
    if (aDecay != bDecay) {
        return aDecay ? 1 : -1;
    }
    return compareExactRefTieBreak(lhs, rhs);
}

/**
 * @brief Compare two StandardConversion implicit conversion sequences per ISO §12.2.4.3.4.
 * @param lhs First standard-conversion ICS.
 * @param rhs Second standard-conversion ICS.
 * @return Negative when lhs is better, positive when rhs is better, zero when tied.
 */
int compareDerivedAndRefICS(const ImplicitConversionSequence& lhs, const ImplicitConversionSequence& rhs)
{
    // [ISO/IEC 14882:2024 §12.2.4.3.3] Prefer T&& over const T& when binding a materialized conversion result.
    if (lhs.bindsRvalueToRvalueRef != rhs.bindsRvalueToRvalueRef) {
        return lhs.bindsRvalueToRvalueRef ? -1 : 1;
    }
    if (lhs.isDerivedToBase && rhs.isDerivedToBase) {
        return compareExactRefTieBreak(lhs, rhs);
    }
    return 0;
}

int compareStandardConversionICS(const ImplicitConversionSequence& lhs, const ImplicitConversionSequence& rhs)
{
    if (lhs.isPointerToBool != rhs.isPointerToBool) {
        return lhs.isPointerToBool ? 1 : -1;
    }
    if (lhs.isDerivedToBase != rhs.isDerivedToBase) {
        return lhs.isDerivedToBase ? -1 : 1;
    }
    if (lhs.isDerivedToBase && rhs.isDerivedToBase && (lhs.inheritanceDepth != rhs.inheritanceDepth)) {
        return lhs.inheritanceDepth - rhs.inheritanceDepth;
    }
    const bool aIsBool = (lhs.primaryKind == ConversionKind::BooleanConversion);
    const bool bIsBool = (rhs.primaryKind == ConversionKind::BooleanConversion);
    if (aIsBool != bIsBool) {
        return aIsBool ? 1 : -1;
    }
    return compareDerivedAndRefICS(lhs, rhs);
}

/**
 * @brief Compare two UserDefined implicit conversion sequences per ISO §12.2.4.3.3.
 * @param lhs First user-defined ICS.
 * @param rhs Second user-defined ICS.
 * @return Negative when lhs is better, positive when rhs is better, zero when tied.
 */
int compareUserDefinedICS(const ImplicitConversionSequence& lhs, const ImplicitConversionSequence& rhs)
{
    if ((lhs.userConvDecl != nullptr) && (lhs.userConvDecl == rhs.userConvDecl)) {
        if (lhs.secondKind != rhs.secondKind) {
            return static_cast<int>(lhs.secondKind) - static_cast<int>(rhs.secondKind);
        }
        if (lhs.bindsRvalueToRvalueRef != rhs.bindsRvalueToRvalueRef) {
            return lhs.bindsRvalueToRvalueRef ? -1 : 1;
        }
    }
    return 0;
}

/**
 * @brief Collect indices of viable overload candidates respecting object constness.
 * @param candidates Candidate list.
 * @param isConstObject True when receiver object is const-qualified.
 * @return Indices of viable candidates with all-valid ICS entries.
 */
std::vector<size_t> collectViableCandidateIndices(const std::vector<OverloadCandidate>& candidates, bool isConstObject)
{
    std::vector<size_t> viableIndices;
    for (size_t i = 0; i < candidates.size(); ++i) {
        const OverloadCandidate& cand = candidates[i];
        if (!cand.viable || (cand.isMemberMethod && isConstObject && !cand.isConstMethod)) {
            continue;
        }
        const bool allValid = std::all_of(cand.icsList.begin(), cand.icsList.end(),
            [](const ImplicitConversionSequence& ics) { return ics.isValid(); });
        if (allValid) {
            viableIndices.push_back(i);
        }
    }
    return viableIndices;
}

/**
 * @brief Check for an explicit object in the selected signature.
 * @param fn Candidate method.
 * @return True when the receiver occupies the first parameter.
 * @satisfies REQ-CPP23-11-02-L04
 */
bool hasExplicitReceiver(const compiler::parse::FunctionDecl& fn)
{
    return !fn.params.empty() && fn.params.front().isExplicitObject;
}

/**
 * @brief Detect corresponding methods with one additional associated constraint.
 * @param lhs First viable candidate.
 * @param rhs Second viable candidate.
 * @return True for equal non-object parameters and different constraint presence.
 * @satisfies REQ-CPP23-11-02-L04
 */
bool compareObjectConstraints(const OverloadCandidate& lhs, const OverloadCandidate& rhs)
{
    // [temp.func.order] Compare associated constraints after the receiver adjustment.
    if ((lhs.decl == nullptr) || (rhs.decl == nullptr) || (lhs.decl->ownerStruct != rhs.decl->ownerStruct)
        || ((lhs.decl->requiresClause != nullptr) == (rhs.decl->requiresClause != nullptr))) {
        return false;
    }
    const bool lhsObject = hasExplicitReceiver(*lhs.decl);
    const bool rhsObject = hasExplicitReceiver(*rhs.decl);
    if (!lhsObject && !rhsObject) {
        return false;
    }
    const std::vector<compiler::parse::ParamDecl>& a = lhs.decl->params;
    const std::vector<compiler::parse::ParamDecl>& b = rhs.decl->params;
    return std::equal(a.begin() + (lhsObject ? 1 : 0), a.end(), b.begin() + (rhsObject ? 1 : 0), b.end(),
        [](const compiler::parse::ParamDecl& first, const compiler::parse::ParamDecl& second) {
            return first.richType == second.richType;
        });
}

/**
 * @brief Compare member-method tie-breakers between two equally ranked overload candidates.
 * @param lhs First candidate.
 * @param rhs Second candidate.
 * @param isConstObject True when receiver object is const-qualified.
 * @return True when lhs strictly beats rhs via member tie-breakers.
 */
bool isMemberTieBreakBetter(const OverloadCandidate& lhs, const OverloadCandidate& rhs, bool isConstObject)
{
    if (compareObjectConstraints(lhs, rhs)) {
        return lhs.decl->requiresClause != nullptr;
    }
    if (!lhs.isMemberMethod || !rhs.isMemberMethod) {
        return false;
    }
    if (!isConstObject && (lhs.isConstMethod != rhs.isConstMethod)) {
        return !lhs.isConstMethod;
    }
    if ((lhs.decl != nullptr) && (rhs.decl != nullptr)) {
        if (lhs.decl->isVolatileMethod != rhs.decl->isVolatileMethod) {
            return !lhs.decl->isVolatileMethod;
        }
        if ((lhs.decl->refQualifier == compiler::parse::RefQualifier::RValue)
            && (rhs.decl->refQualifier == compiler::parse::RefQualifier::LValue)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Return true when overload candidate lhs is strictly better than rhs per ISO §12.2.4.1.
 * @param lhs First candidate.
 * @param rhs Second candidate.
 * @param isConstObject True when receiver object is const-qualified.
 * @return True when lhs strictly beats rhs.
 */
bool isCandidateStrictlyBetter(const OverloadCandidate& lhs, const OverloadCandidate& rhs, bool isConstObject)
{
    const size_t n = std::min(lhs.icsList.size(), rhs.icsList.size());
    bool anyBetter = false;
    for (size_t i = 0; i < n; ++i) {
        const int cmp = compareICS(lhs.icsList[i], rhs.icsList[i]);
        if (cmp > 0) {
            return false;
        }
        if (cmp < 0) {
            anyBetter = true;
        }
    }
    if (anyBetter) {
        return true;
    }
    if (lhs.isTemplateInstantiation != rhs.isTemplateInstantiation) {
        return !lhs.isTemplateInstantiation;
    }
    if (lhs.isRewritten != rhs.isRewritten) {
        return !lhs.isRewritten;
    }
    if (lhs.isReversed != rhs.isReversed) {
        return !lhs.isReversed;
    }
    return isMemberTieBreakBetter(lhs, rhs, isConstObject);
}

} // namespace

/// @cond INTERNAL
template <typename Tag> struct SemaAccess;

template <> struct SemaAccess<SemaOverloadRankTag> {
    static bool buildOverloadCandidate(Sema& sema, const std::string& key, const Sema::FunctionSignature& sig,
        const Sema::OverloadArgs& args, OverloadCandidate& outCand)
    {
        const std::vector<compiler::parse::Type>& argTypes = args.types;
        const bool isExplicitObj
            = (sig.decl != nullptr) && !sig.decl->params.empty() && sig.decl->params[0].isExplicitObject;
        const size_t offset      = isExplicitObj ? 1u : 0u;
        const bool isVariadic    = (sig.decl != nullptr) && sig.decl->isVariadic;
        const size_t totalParams = sig.paramTypes.size() - offset;
        if (((argTypes.size() > totalParams) && !isVariadic)
            || !hasTrailingDefaults(sig.decl, sig.paramTypes.size(), argTypes.size() + offset)) {
            return false;
        }
        outCand.decl                    = sig.decl;
        outCand.isMemberMethod          = sig.isMemberMethod;
        outCand.isConstMethod           = sig.isConstMethod;
        outCand.isTemplateInstantiation = (sig.decl != nullptr) && sig.decl->isTemplateInstantiation;
        outCand.resolvedKey             = key;
        const size_t checkArgs          = std::min(argTypes.size(), totalParams);
        for (size_t i = 0; i < checkArgs; ++i) {
            // [over.ics.list] Retain braced operands for list conversions.
            // @satisfies REQ-CPP23-12-01-L11
            compiler::parse::Expr* expr        = args.expressions == nullptr ? nullptr : (*args.expressions)[i];
            const compiler::parse::Type& pType = sig.paramTypes[i + offset];
            if (!pType.isPointer() && (pType.base != compiler::parse::BaseTypeKind::Struct)
                && (dynamic_cast<compiler::parse::InitListExpr*>(expr) == nullptr)) {
                expr = nullptr;
            }
            outCand.icsList.push_back(sema.buildICS(
                expr, argTypes[i], sig.paramTypes[i + offset], true, false, outCand.isTemplateInstantiation));
        }
        if (isVariadic && (argTypes.size() > totalParams)) {
            for (size_t i = totalParams; i < argTypes.size(); ++i) {
                ImplicitConversionSequence ell;
                ell.rank        = ConversionRank::Ellipsis;
                ell.primaryKind = ConversionKind::EllipsisConv;
                outCand.icsList.push_back(ell);
            }
        }
        return true;
    }
};
/// @endcond

/// @cond INTERNAL
/**
 * @brief Compare list-initialisation and validity pre-rank conditions.
 * @param lhs First ICS.
 * @param rhs Second ICS.
 * @param outCmp Output ordering result when resolved before rank comparison.
 * @return True when outCmp holds the final comparison result.
 */
bool compareICSPreRank(const ImplicitConversionSequence& lhs, const ImplicitConversionSequence& rhs, int& outCmp)
{
    if (!lhs.isValid() && !rhs.isValid()) {
        outCmp = 0;
        return true;
    }
    if (!lhs.isValid() || !rhs.isValid()) {
        outCmp = lhs.isValid() ? -1 : 1;
        return true;
    }
    if (lhs.isListInit && rhs.isListInit && (lhs.isInitListParam != rhs.isInitListParam)) {
        outCmp = lhs.isInitListParam ? -1 : 1;
        return true;
    }
    return false;
}
/// @endcond

/**
 * @satisfies REQ-CPP23-12.2-01-L02
 */
int compareICS(const ImplicitConversionSequence& a, const ImplicitConversionSequence& b)
{
    int preCmp = 0;
    if (compareICSPreRank(a, b, preCmp)) {
        return preCmp;
    }
    if (a.rank != b.rank) {
        return static_cast<int>(a.rank) - static_cast<int>(b.rank);
    }
    switch (a.rank) {
    case ConversionRank::ExactMatch:
        return compareExactMatchICS(a, b);
    case ConversionRank::StandardConversion:
        return compareStandardConversionICS(a, b);
    case ConversionRank::UserDefined:
        return compareUserDefinedICS(a, b);
    default:
        return 0;
    }
}

int Sema::inheritanceDepth(const std::string& derivedStruct, const std::string& baseStruct) const
{
    if (derivedStruct.empty() || baseStruct.empty()) {
        return -1;
    }
    if (derivedStruct == baseStruct) {
        return 0;
    }
    std::queue<std::pair<std::string, int>> work;
    std::unordered_set<std::string> visited;
    work.push(std::make_pair(derivedStruct, 0));
    visited.insert(derivedStruct);
    while (!work.empty()) {
        const std::pair<std::string, int> front = work.front();
        work.pop();
        const decltype((structs_).end()) sit = structs_.find(front.first);
        if ((sit == structs_.end()) || (sit->second == nullptr)) {
            continue;
        }
        const compiler::parse::StructDecl* sd = sit->second;
        if (sd->baseStructName == baseStruct) {
            return front.second + 1;
        }
        enqueueUniqueBase(work, visited, sd->baseStructName, front.second + 1);
        for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
            if (bs.baseName == baseStruct) {
                return front.second + 1;
            }
            enqueueUniqueBase(work, visited, bs.baseName, front.second + 1);
        }
    }
    return -1;
}

bool Sema::isExplicitConstructorOrOp(const compiler::parse::FunctionDecl* decl)
{
    if ((decl == nullptr) || !decl->isExplicit) {
        return false;
    }
    if (decl->explicitCond == nullptr) {
        return true;
    }
    int64_t val = 1;
    if (evalConstExpr(decl->explicitCond, val)) {
        return val != 0;
    }
    return true;
}

const OverloadCandidate* Sema::resolveOverloadCandidates(std::vector<OverloadCandidate>& candidates, bool isConstObject,
    compiler::diag::SourceLocation loc, bool& outAmbiguous) const
{
    outAmbiguous                            = false;
    const std::vector<size_t> viableIndices = collectViableCandidateIndices(candidates, isConstObject);
    if (viableIndices.empty()) {
        return nullptr;
    }
    size_t bestViablePos = 0;
    for (size_t i = 1; i < viableIndices.size(); ++i) {
        if (isCandidateStrictlyBetter(
                candidates[viableIndices[i]], candidates[viableIndices[bestViablePos]], isConstObject)) {
            bestViablePos = i;
        }
    }
    const OverloadCandidate& best = candidates[viableIndices[bestViablePos]];
    for (size_t i = 0; i < viableIndices.size(); ++i) {
        if ((i != bestViablePos) && !isCandidateStrictlyBetter(best, candidates[viableIndices[i]], isConstObject)) {
            diagnostics_.emitError(compiler::diag::DiagnosticId::AmbiguousOverload, loc, best.resolvedKey);
            outAmbiguous = true;
            return nullptr;
        }
    }
    if ((best.decl != nullptr) && best.decl->isDeleted) {
        // [ISO/IEC 14882:2024 §9.5.3] Deleted best viable overload is ill-formed.
        diagnostics_.emitError(compiler::diag::DiagnosticId::DeletedFunctionCall, loc, best.resolvedKey);
        outAmbiguous = true;
        return nullptr;
    }
    return &best;
}

int Sema::rankConversion(const compiler::parse::Type& arg, const compiler::parse::Type& param)
{
    const ImplicitConversionSequence ics = buildICS(nullptr, arg, param, false, false, false);
    if (!ics.isValid()) {
        return -1;
    }
    return static_cast<int>(ics.rank);
}

const Sema::FunctionSignature* Sema::resolveOverload(const std::string& key,
    const std::vector<compiler::parse::Type>& argTypes, bool isConstObject, compiler::diag::SourceLocation loc,
    bool& outAmbiguous)
{
    return resolveWithOperands(key, { argTypes, nullptr }, isConstObject, loc, outAmbiguous);
}

const Sema::FunctionSignature* Sema::resolveWithOperands(const std::string& key, const OverloadArgs& args,
    bool isConstObject, compiler::diag::SourceLocation loc, bool& outAmbiguous)
{
    outAmbiguous                            = false;
    const decltype((overloads_).end()) ovIt = overloads_.find(key);
    if (ovIt == overloads_.end()) {
        return nullptr;
    }
    std::vector<OverloadCandidate> candidates;
    std::vector<const FunctionSignature*> sigPtrs;
    for (const FunctionSignature& sig : ovIt->second) {
        OverloadCandidate cand;
        if (SemaAccess<SemaOverloadRankTag>::buildOverloadCandidate(*this, key, sig, args, cand)) {
            candidates.push_back(std::move(cand));
            sigPtrs.push_back(&sig);
        }
    }
    const OverloadCandidate* winner = resolveOverloadCandidates(candidates, isConstObject, loc, outAmbiguous);
    if (winner == nullptr) {
        return nullptr;
    }
    const size_t idx = static_cast<size_t>(winner - candidates.data());
    return sigPtrs[idx];
}

} // namespace compiler::sema