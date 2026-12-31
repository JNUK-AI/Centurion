/**
 * @file SemaClass.cpp
 * @brief Itanium class layout, multiple/virtual inheritance, access control, and special members.
 */
#include "SemaClassInternal.hpp"

#include <algorithm>
#include <queue>
#include <unordered_set>

namespace compiler::sema {

namespace {
struct SemaClassCoreTag { };

/**
 * @brief Advance past operator angle-bracket characters when scanning at top angle depth.
 * @param qname Full qualified name string.
 * @param idx Current index pointing at '<'.
 * @param lastTopSep Index of the last top-level '::' separator.
 * @return True when idx was advanced across an operator token.
 */
bool skipOperatorAngle(const std::string& qname, size_t& idx, size_t lastTopSep)
{
    const size_t start = (lastTopSep == std::string::npos) ? 0u : (lastTopSep + 2u);
    const size_t opLen = operatorPrefixLen(std::string_view(qname).substr(start));
    if ((opLen > 8u) && (idx >= (start + 8u)) && (idx < (start + opLen))) {
        idx = start + opLen - 1u;
        return true;
    }
    return false;
}
} // namespace

/// @cond INTERNAL
/**
 * @brief Return the stricter of two C++ access specifiers along a base path.
 * @param baseAccess Access specifier of the base edge.
 * @param memberAccess Access specifier inherited or declared below.
 * @return Most restrictive effective AccessSpecifier.
 */
compiler::parse::AccessSpecifier combineAccess(
    compiler::parse::AccessSpecifier baseAccess, compiler::parse::AccessSpecifier memberAccess)
{
    if ((baseAccess == compiler::parse::AccessSpecifier::Private)
        || (memberAccess == compiler::parse::AccessSpecifier::Private)) {
        return compiler::parse::AccessSpecifier::Private;
    }
    if ((baseAccess == compiler::parse::AccessSpecifier::Protected)
        || (memberAccess == compiler::parse::AccessSpecifier::Protected)) {
        return compiler::parse::AccessSpecifier::Protected;
    }
    return compiler::parse::AccessSpecifier::Public;
}

/**
 * @brief Check if two parameter lists have matching parameter types in order.
 * @param lhs First parameter list.
 * @param rhs Second parameter list.
 * @return True when parameter counts and types match.
 */
bool classParamsMatch(
    const std::vector<compiler::parse::ParamDecl>& lhs, const std::vector<compiler::parse::ParamDecl>& rhs)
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
    static const std::array<std::string_view, 3> kThreeChar { { "<=>", "<<=", ">>=" } };
    static const std::array<std::string_view, 6> kTwoChar { { "<<", ">>", "<=", ">=", "==", "!=" } };
    static const std::array<std::string_view, 2> kOneChar { { "<", ">" } };
    const std::string_view rest = s.substr(8u);
    if (startsWithAny(rest, kThreeChar)) {
        return 11u;
    }
    if (startsWithAny(rest, kTwoChar)) {
        return 10u;
    }
    if (startsWithAny(rest, kOneChar)) {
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
    int angleDepth    = 0;
    size_t lastTopSep = std::string::npos;
    for (size_t i = 0; (i + 1u) < qname.size(); ++i) {
        if ((angleDepth == 0) && (qname[i] == ':') && (qname[i + 1u] == ':')) {
            lastTopSep = i;
            ++i;
            continue;
        }
        if (qname[i] == '<') {
            if ((angleDepth == 0) && skipOperatorAngle(qname, i, lastTopSep)) {
                continue;
            }
            ++angleDepth;
        } else if ((qname[i] == '>') && (angleDepth > 0)) {
            --angleDepth;
        } else {
            // Other characters do not affect top-level separator tracking.
        }
    }
    return (lastTopSep == std::string::npos) ? qname : qname.substr(lastTopSep + 2u);
}

/**
 * @brief Split a qualified name prefix before a terminal identifier into namespace components.
 * @param qualifiedName Full qualified name.
 * @param includeLeaf True to include the terminal component in the result.
 * @return Ordered list of scope component strings.
 */
std::vector<std::string> splitQualifiedComponents(const std::string& qualifiedName, bool includeLeaf)
{
    std::vector<std::string> parts;
    size_t pos = 0u;
    while (pos < qualifiedName.size()) {
        const size_t sep = qualifiedName.find("::", pos);
        if (sep == std::string::npos) {
            if (includeLeaf) {
                parts.push_back(qualifiedName.substr(pos));
            }
            break;
        }
        if (sep > pos) {
            parts.push_back(qualifiedName.substr(pos, sep - pos));
        }
        pos = sep + 2u;
    }
    return parts;
}

/**
 * @brief Build enclosing namespace hints from a possibly template-qualified struct name.
 * @param qualifiedName Struct qualified name.
 * @return Namespace components preceding the leaf name.
 */
std::vector<std::string> buildBaseNsHints(const std::string& qualifiedName)
{
    const size_t tmplPos        = qualifiedName.find('<');
    const std::string outerName = (tmplPos == std::string::npos) ? qualifiedName : qualifiedName.substr(0u, tmplPos);
    const size_t nsSep          = outerName.rfind("::");
    if (nsSep == std::string::npos) {
        return {};
    }
    return splitQualifiedComponents(outerName.substr(0u, nsSep), true);
}

/**
 * @brief Join scope segments with '::'.
 * @param scopes Ordered scope segments.
 * @return Joined qualified prefix.
 */
std::string joinScopes(const std::vector<std::string>& scopes)
{
    std::string out;
    for (size_t i = 0u; i < scopes.size(); ++i) {
        if (i > 0u) {
            out.append("::");
        }
        out.append(scopes[i]);
    }
    return out;
}
/// @endcond

namespace {
/**
 * @brief Find the first non-null non-virtual base match for baseStruct in subobjects.
 * @param subobjects Non-virtual base subobject table.
 * @param baseStruct Target base qualified name.
 * @param outOffset Output offset when uniquely found.
 * @param outAccess Output access specifier when uniquely found.
 * @param outAmbiguous Output flag set true on duplicate matches.
 * @return Number of matched base subobjects (0 or 1 on success).
 */
size_t matchNonVirtualBases(const std::vector<compiler::parse::BaseSubobjectInfo>& subobjects,
    const std::string& baseStruct, uint64_t& outOffset, compiler::parse::AccessSpecifier& outAccess, bool& outAmbiguous)
{
    size_t matchCount = 0u;
    for (const compiler::parse::BaseSubobjectInfo& sub : subobjects) {
        if (sub.baseQualifiedName != baseStruct) {
            continue;
        }
        ++matchCount;
        if (matchCount == 1u) {
            outOffset = sub.offsetBytes;
            outAccess = sub.effectiveAccess;
        } else {
            outAmbiguous = true;
            return matchCount;
        }
    }
    return matchCount;
}

/**
 * @brief Check whether a struct's friendDecls grants friendship to any enclosing class or active function.
 * @param sd Target struct declaration.
 * @param activeStruct Currently active class name.
 * @param activeFunction Currently active function name.
 * @return True when a declared friend matches the active context.
 */
bool matchesFriendDeclList(
    const compiler::parse::StructDecl* sd, const std::string& activeStruct, const std::string& activeFunction)
{
    const std::string fnLeaf      = leafName(activeFunction);
    const std::string_view fnBase = stripTmplArgsView(fnLeaf);
    for (const std::string& fdecl : sd->friendDecls) {
        std::string cur = activeStruct;
        while (!cur.empty()) {
            const std::string curLeaf      = leafName(cur);
            const std::string_view curBase = stripTmplArgsView(curLeaf);
            if ((fdecl == cur) || (fdecl == curLeaf) || (fdecl == curBase)) {
                return true;
            }
            const size_t sep = cur.rfind("::");
            if (sep == std::string::npos) {
                break;
            }
            cur.resize(sep);
        }
        if (!activeFunction.empty() && ((fdecl == activeFunction) || (fdecl == fnLeaf) || (fdecl == fnBase))) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Check whether a struct's friendFunctions grants friendship to activeFunction.
 * @param sd Target struct declaration.
 * @param activeFunction Currently active function name.
 * @return True when a declared friend function matches activeFunction.
 */
bool matchesFriendFunctionList(const compiler::parse::StructDecl* sd, const std::string& activeFunction)
{
    if (activeFunction.empty()) {
        return false;
    }
    const std::string fnLeaf      = leafName(activeFunction);
    const std::string_view fnBase = stripTmplArgsView(fnLeaf);
    for (const compiler::parse::FunctionDecl* ffn : sd->friendFunctions) {
        if (ffn == nullptr) {
            continue;
        }
        const std::string_view ffnBase = stripTmplArgsView(leafName(ffn->name));
        if ((ffn->qualifiedName == activeFunction) || (ffn->name == activeFunction) || (ffn->name == fnLeaf)
            || (ffnBase == fnBase)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Search own fields of sd matching memberName.
 * @param sd Target struct declaration.
 * @param memberName Unqualified field name.
 * @param outField Output field descriptor.
 * @return True when an own field matches.
 */
bool findOwnField(
    const compiler::parse::StructDecl* sd, const std::string& memberName, compiler::parse::StructField& outField)
{
    const size_t start = std::min(sd->ownFieldStartIndex, sd->fields.size());
    const size_t end   = std::min(sd->ownFieldEndIndex, sd->fields.size());
    for (size_t i = start; i < end; ++i) {
        if (sd->fields[i].name == memberName) {
            outField = sd->fields[i];
            if (outField.ownerStruct.empty()) {
                outField.ownerStruct = sd->qualifiedName;
            }
            return true;
        }
    }
    return false;
}

/**
 * @brief Search inherited fields outside the own-field range.
 * @param sd Target struct declaration.
 * @param memberName Unqualified field name.
 * @param outField Output winning field descriptor.
 * @param outAmbiguous Output flag set true if two distinct inherited fields match.
 * @return True when a unique inherited field matches.
 */
bool findInheritedField(const compiler::parse::StructDecl* sd, const std::string& memberName,
    compiler::parse::StructField& outField, bool& outAmbiguous)
{
    const size_t start = std::min(sd->ownFieldStartIndex, sd->fields.size());
    const size_t end   = std::min(sd->ownFieldEndIndex, sd->fields.size());
    size_t matchCount  = 0u;
    for (size_t i = 0u; i < sd->fields.size(); ++i) {
        if ((i >= start) && (i < end)) {
            continue;
        }
        const compiler::parse::StructField& candidate = sd->fields[i];
        if (candidate.name != memberName) {
            continue;
        }
        if (matchCount == 0u) {
            outField = candidate;
            ++matchCount;
        } else if ((candidate.offsetBytes != outField.offsetBytes) || (candidate.ownerStruct != outField.ownerStruct)) {
            outAmbiguous = true;
            return false;
        } else {
            // Identical subobject field already recorded via diamond virtual inheritance.
        }
    }
    return matchCount > 0u;
}

/**
 * @brief Check whether a struct is a nested/local lambda or class sharing access with ownerStruct.
 * @param activeStruct Currently active class name.
 * @param activeFunction Currently active function name.
 * @param activeNamespaces Active namespace stack.
 * @param ownerStruct Target owning class qualified name.
 * @return True when member access is granted through enclosing scope rules.
 */
bool isEnclosingOrLocalFriend(const std::string& activeStruct, const std::string& activeFunction,
    const std::vector<std::string>& activeNamespaces, const std::string& ownerStruct)
{
    if ((activeStruct == ownerStruct) || (!activeStruct.empty() && activeStruct.starts_with(ownerStruct + "::"))) {
        return true;
    }
    const bool inOwnerNs
        = std::find(activeNamespaces.begin(), activeNamespaces.end(), ownerStruct) != activeNamespaces.end();
    if (activeStruct.starts_with("__lambda_") && inOwnerNs) {
        return true;
    }
    const bool isLocal = activeStruct.starts_with("__local_") || (activeStruct.find("::__local_") != std::string::npos);
    return isLocal
        && (inOwnerNs || activeStruct.starts_with(ownerStruct + "::")
            || activeFunction.starts_with(ownerStruct + "::"));
}

/**
 * @brief Enqueue direct bases of sd into a BFS worklist, returning true if baseStruct is reached.
 * @param sd Current derived struct declaration.
 * @param baseStruct Target base qualified name.
 * @param work BFS queue.
 * @param visited Visited set.
 * @return True when a direct base matches baseStruct.
 */
bool visitDirectBases(const compiler::parse::StructDecl* sd, const std::string& baseStruct,
    std::queue<std::string>& work, std::unordered_set<std::string>& visited)
{
    if (!sd->baseStructName.empty()) {
        if (sd->baseStructName == baseStruct) {
            return true;
        }
        if (visited.insert(sd->baseStructName).second) {
            work.push(sd->baseStructName);
        }
    }
    for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
        if (bs.baseName == baseStruct) {
            return true;
        }
        if (visited.insert(bs.baseName).second) {
            work.push(bs.baseName);
        }
    }
    return false;
}
} // namespace

/// @cond INTERNAL
template <typename Tag> struct SemaAccess;

template <> struct SemaAccess<SemaClassCoreTag> {
    /**
     * @brief Try resolving a qualified alias key to a registered struct name.
     */
    static bool tryAliasStruct(const Sema& self, const std::string& key, std::string& outName)
    {
        const decltype((self.aliases_).end()) ait = self.aliases_.find(key);
        if ((ait != self.aliases_.end()) && (ait->second.base == compiler::parse::BaseTypeKind::Struct)
            && !ait->second.isPointer() && !ait->second.isReference && self.structs_.contains(ait->second.structName)) {
            outName = ait->second.structName;
            return true;
        }
        return false;
    }

    /**
     * @brief Resolve the qualifier portion of a qualified member lookup to a base or self struct name.
     */
    static std::string findQualifiedTargetStruct(
        const Sema& self, const compiler::parse::StructDecl* sd, const std::string& qual)
    {
        std::string target;
        if (tryAliasStruct(self, sd->qualifiedName + "::" + qual, target)) {
            return target;
        }
        for (const compiler::parse::BaseSubobjectInfo& sub : sd->baseSubobjects) {
            if (tryAliasStruct(self, sub.baseQualifiedName + "::" + qual, target)) {
                return target;
            }
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(qual);
        if ((sit != self.structs_.end()) && (sit->second != nullptr)) {
            return sit->second->qualifiedName;
        }
        if (tryAliasStruct(self, qual, target)) {
            return target;
        }
        if (matchesStructName(qual, sd)) {
            return sd->qualifiedName;
        }
        for (const compiler::parse::BaseSubobjectInfo& sub : sd->baseSubobjects) {
            if ((qual == sub.baseQualifiedName) || (qual == leafName(sub.baseQualifiedName))) {
                return sub.baseQualifiedName;
            }
        }
        for (const compiler::parse::BaseSubobjectInfo& vb : sd->virtualBases) {
            if ((qual == vb.baseQualifiedName) || (qual == leafName(vb.baseQualifiedName))) {
                return vb.baseQualifiedName;
            }
        }
        return "";
    }

    /**
     * @brief Resolve a 'qual::leaf' member lookup through base classes or base aliases.
     */
    static bool resolveQualifiedField(const Sema& self, const compiler::parse::StructDecl* sd,
        const std::string& memberName, compiler::parse::StructField& outField, bool& outAmbiguous)
    {
        const size_t qualSep = memberName.rfind("::");
        if (qualSep == std::string::npos) {
            return false;
        }
        const std::string qual = memberName.substr(0u, qualSep);
        const std::string leaf = memberName.substr(qualSep + 2u);
        if (qual.empty() || leaf.empty()) {
            return false;
        }
        const std::string targetName              = findQualifiedTargetStruct(self, sd, qual);
        const decltype((self.structs_).end()) tit = self.structs_.find(targetName);
        if ((tit == self.structs_.end()) || (tit->second == nullptr)) {
            return false;
        }
        if (targetName == sd->qualifiedName) {
            return self.resolveFieldLookup(sd, leaf, outField, outAmbiguous);
        }
        uint64_t baseOffset                         = 0u;
        compiler::parse::AccessSpecifier baseAccess = compiler::parse::AccessSpecifier::Public;
        bool baseAmbig                              = false;
        if (!self.findBaseSubobjectOffset(sd->qualifiedName, targetName, baseOffset, baseAmbig, baseAccess)) {
            outAmbiguous = baseAmbig;
            return false;
        }
        compiler::parse::StructField baseField;
        bool baseFieldAmbig = false;
        if (!self.resolveFieldLookup(tit->second, leaf, baseField, baseFieldAmbig)) {
            outAmbiguous = baseFieldAmbig;
            return false;
        }
        outField = baseField;
        outField.offsetBytes += baseOffset;
        if (outField.ownerStruct.empty()) {
            outField.ownerStruct = targetName;
        }
        return true;
    }
};
/// @endcond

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
        const decltype((structs_).end()) it = structs_.find(cur);
        if ((it == structs_.end()) || (it->second == nullptr)) {
            continue;
        }
        if (visitDirectBases(it->second, baseStruct, work, visited)) {
            return true;
        }
    }
    return false;
}

bool Sema::findBaseSubobjectOffset(const std::string& derivedStruct, const std::string& baseStruct, uint64_t& outOffset,
    bool& outAmbiguous, compiler::parse::AccessSpecifier& outAccess) const
{
    outOffset    = 0u;
    outAmbiguous = false;
    outAccess    = compiler::parse::AccessSpecifier::Public;
    if (derivedStruct.empty() || baseStruct.empty()) {
        return false;
    }
    if (derivedStruct == baseStruct) {
        return true;
    }
    const decltype((structs_).end()) sit = structs_.find(derivedStruct);
    if ((sit == structs_.end()) || (sit->second == nullptr)) {
        return false;
    }
    uint64_t foundOffset                         = 0u;
    compiler::parse::AccessSpecifier foundAccess = compiler::parse::AccessSpecifier::Public;
    size_t matchCount
        = matchNonVirtualBases(sit->second->baseSubobjects, baseStruct, foundOffset, foundAccess, outAmbiguous);
    if (outAmbiguous) {
        return false;
    }
    for (const compiler::parse::BaseSubobjectInfo& vb : sit->second->virtualBases) {
        if (vb.baseQualifiedName != baseStruct) {
            continue;
        }
        if (matchCount > 0u) {
            outAmbiguous = true;
            return false;
        }
        ++matchCount;
        foundOffset = vb.offsetBytes;
        foundAccess = vb.effectiveAccess;
    }
    if (matchCount == 0u) {
        return false;
    }
    outOffset = foundOffset;
    outAccess = foundAccess;
    return true;
}

bool Sema::resolveFieldLookup(const compiler::parse::StructDecl* sd, const std::string& memberName,
    compiler::parse::StructField& outField, bool& outAmbiguous) const
{
    outAmbiguous = false;
    if ((sd == nullptr) || memberName.empty()) {
        return false;
    }
    // [ISO/IEC 14882:2024 §6.5.2] Qualified member lookup through base class or base alias.
    if (memberName.rfind("::") != std::string::npos) {
        return SemaAccess<SemaClassCoreTag>::resolveQualifiedField(*this, sd, memberName, outField, outAmbiguous);
    }
    // 1. [ISO/IEC 14882:2024 §6.5.2] Own fields hide base class fields of the same name.
    if (findOwnField(sd, memberName, outField)) {
        return true;
    }
    // 2. Search inherited fields across non-virtual and virtual base subobjects.
    compiler::parse::StructField winningField;
    if (!findInheritedField(sd, memberName, winningField, outAmbiguous)) {
        return false;
    }
    // [ISO/IEC 14882:2024 §9.9] Member using-declarations apply their own class access specifier.
    applyMemberUsingAccess(sd, memberName, winningField,
        [this](const std::string& d, const std::string& b) { return isDerivedFrom(d, b); });
    outField = winningField;
    return true;
}

bool Sema::isFriendOf(const std::string& ownerStruct) const
{
    if (ownerStruct.empty()) {
        return true;
    }
    // [ISO/IEC 14882:2024 §11.8.8 / §7.5.5.1/2 / §11.8/2] Enclosing, lambda, and local class member access.
    if (isEnclosingOrLocalFriend(activeStruct_, activeFunction_, activeNamespaces_, ownerStruct)) {
        return true;
    }
    const decltype((structs_).end()) it = structs_.find(ownerStruct);
    if ((it == structs_.end()) || (it->second == nullptr)) {
        return false;
    }
    // [class.friend], [expr.prim.lambda] The closure retains its enclosing class access.
    if (activeStruct_.starts_with("__lambda_") && !activeNamespaces_.empty()) {
        const std::string& enclosing = activeNamespaces_.back();
        if (structs_.contains(enclosing) && matchesFriendDeclList(it->second, enclosing, {})) {
            return true;
        }
    }
    return matchesFriendDeclList(it->second, activeStruct_, activeFunction_)
        || matchesFriendFunctionList(it->second, activeFunction_);
}

bool Sema::checkMemberAccess(const std::string& ownerStruct, compiler::parse::AccessSpecifier access,
    compiler::diag::SourceLocation loc, const std::string& detail) const
{
    if ((access == compiler::parse::AccessSpecifier::Public) || ownerStruct.empty()) {
        return true;
    }
    if (isFriendOf(ownerStruct)) {
        return true;
    }
    if ((access == compiler::parse::AccessSpecifier::Protected) && !activeStruct_.empty()
        && isDerivedFrom(activeStruct_, ownerStruct)) {
        return true;
    }
    diagnostics_.emitError(compiler::diag::DiagnosticId::AccessViolation, loc, detail);
    return false;
}

} // namespace compiler::sema
