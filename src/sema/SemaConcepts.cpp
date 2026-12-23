/**
 * @file SemaConcepts.cpp
 * @brief C++23 concept evaluation, constraint normalization, parameter mapping, and subsumption.
 */
#include "SemaTemplateInternal.hpp"

#include <algorithm>
#include <functional>
#include <memory>
#include <unordered_set>

namespace compiler {

using sema_template_detail::applyReferenceCollapsing;
using sema_template_detail::bindTemplateParams;
using sema_template_detail::canDeduceTemplateFromTemplate;
using sema_template_detail::cloneExpr;
using sema_template_detail::cloneStmt;
using sema_template_detail::deduceFunctionTemplateArgs;
using sema_template_detail::deduceFunctionTemplateFromTypes;
using sema_template_detail::deducePatternAgainstArgType;
using sema_template_detail::expandFunctionParams;
using sema_template_detail::expandTypeList;
using sema_template_detail::findTemplateParamIndex;
using sema_template_detail::findTypePackName;
using sema_template_detail::formatTypeKey;
using sema_template_detail::isExprDependent;
using sema_template_detail::isExprNoexcept;
using sema_template_detail::isMoreSpecializedFunctionTemplate;
using sema_template_detail::isMoreSpecializedPartialSpec;
using sema_template_detail::isSymbolicNonTypeArg;
using sema_template_detail::matchesTemplateFnArity;
using sema_template_detail::matchPatternType;
using sema_template_detail::PackBindings;
using sema_template_detail::parseNonTypeInt;
using sema_template_detail::sameTemplateArgOrValue;
using sema_template_detail::SFINAEGuard;
using sema_template_detail::stripTemplateSpecializationSuffix;
using sema_template_detail::substituteType;
using sema_template_detail::tryParseNonTypeInt;

namespace {

    /**
     * @brief Normalized constraint tree node per ISO C++23 §13.7.7.3.
     */
    struct NormalizedConstraintNode {
        enum class Kind {
            Atom, ///< Atomic constraint predicate.
            Conj, ///< Conjunction (lhs && rhs).
            Disj ///< Disjunction (lhs || rhs).
        };
        Kind kind { Kind::Atom }; ///< Node kind.
        const Expr* atom { nullptr }; ///< Underlying atomic constraint AST pointer.
        std::unordered_map<std::string, Type> paramMapping; ///< Concept parameter mapping onto enclosing params.
        std::shared_ptr<NormalizedConstraintNode> left; ///< Left child for Conj or Disj.
        std::shared_ptr<NormalizedConstraintNode> right; ///< Right child for Conj or Disj.
    };

    /**
     * @brief Expand a constraint expression into conjunction/disjunction normal form with parameter mappings.
     * @param expr Constraint AST node.
     * @param concepts Known concept definitions by name.
     * @param activeMapping Active parameter substitution map carried into expanded concepts.
     * @param depth Recursion depth limit guard.
     * @return Root normalized constraint node.
     */
    std::shared_ptr<NormalizedConstraintNode> normalizeConstraintNode(
        const Expr* expr,
        const std::unordered_map<std::string, ConceptDecl*>& concepts,
        const std::unordered_map<std::string, Type>& activeMapping = { },
        int depth = 0)
    {
        if (expr == nullptr || depth > 16) {
            return nullptr;
        }
        if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
            if (bin->op == BinaryOp::LogicalAnd || bin->op == BinaryOp::LogicalOr) {
                auto node = std::make_shared<NormalizedConstraintNode>();
                node->kind = (bin->op == BinaryOp::LogicalAnd)
                    ? NormalizedConstraintNode::Kind::Conj
                    : NormalizedConstraintNode::Kind::Disj;
                node->left = normalizeConstraintNode(bin->lhs, concepts, activeMapping, depth + 1);
                node->right = normalizeConstraintNode(bin->rhs, concepts, activeMapping, depth + 1);
                return node;
            }
        }
        if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr)) {
            std::string full;
            for (size_t i = 0; i < qref->scopes.size(); ++i) {
                if (i > 0) {
                    full.append("::");
                }
                full.append(qref->scopes[i]);
            }
            const std::string qname = full.empty() ? qref->name : (full + "::" + qref->name);
            auto it = concepts.find(qname);
            if (it == concepts.end()) {
                it = concepts.find(qref->name);
            }
            if (it != concepts.end() && it->second != nullptr && it->second->constraintExpr != nullptr) {
                std::unordered_map<std::string, Type> nextMap;
                const ConceptDecl* cd = it->second;
                for (size_t i = 0; i < cd->params.size() && i < qref->templateArgs.size(); ++i) {
                    nextMap[cd->params[i].name] = activeMapping.empty()
                        ? qref->templateArgs[i]
                        : substituteType(qref->templateArgs[i], activeMapping);
                }
                return normalizeConstraintNode(cd->constraintExpr, concepts, nextMap, depth + 1);
            }
        }
        auto atom = std::make_shared<NormalizedConstraintNode>();
        atom->kind = NormalizedConstraintNode::Kind::Atom;
        atom->atom = expr;
        atom->paramMapping = activeMapping;
        return atom;
    }

    /**
     * @brief Compare two atomic constraint parameter mappings after canonical template-parameter normalization.
     * @param lhsMap Parameter mapping of left atomic constraint.
     * @param rhsMap Parameter mapping of right atomic constraint.
     * @return True when mappings match structurally for subsumption per ISO §13.7.7.3.
     */
    bool atomicMappingsMatch(
        const std::unordered_map<std::string, Type>& lhsMap,
        const std::unordered_map<std::string, Type>& rhsMap)
    {
        if (lhsMap.empty() && rhsMap.empty()) {
            return true;
        }
        if (lhsMap.size() != rhsMap.size()) {
            return false;
        }
        for (const auto& [k, lt] : lhsMap) {
            const auto rit = rhsMap.find(k);
            if (rit == rhsMap.end()) {
                return false;
            }
            const Type& rt = rit->second;
            // Two independent template parameters at root position represent equivalent identity mappings.
            const bool lIsRootParam = (lt.base == BaseTypeKind::TemplateParam && lt.pointerDepth == 0
                && !lt.isReference && !lt.isConst && !lt.isVolatile && lt.templateArgs.empty());
            const bool rIsRootParam = (rt.base == BaseTypeKind::TemplateParam && rt.pointerDepth == 0
                && !rt.isReference && !rt.isConst && !rt.isVolatile && rt.templateArgs.empty());
            if (lIsRootParam && rIsRootParam) {
                continue;
            }
            if (!(lt == rt)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Check if normalized constraint lhs subsumes normalized constraint rhs.
     * @param lhs Normalized left constraint.
     * @param rhs Normalized right constraint.
     * @return True when lhs mathematically subsumes rhs.
     */
    bool subsumesNormalized(
        const std::shared_ptr<NormalizedConstraintNode>& lhs,
        const std::shared_ptr<NormalizedConstraintNode>& rhs)
    {
        // [ISO/IEC 14882:2024 §13.7.7.3] Constraint subsumption rules over normal forms.
        if (rhs == nullptr) {
            return true;
        }
        if (lhs == nullptr) {
            return false;
        }
        if (lhs->kind == NormalizedConstraintNode::Kind::Disj) {
            return subsumesNormalized(lhs->left, rhs) && subsumesNormalized(lhs->right, rhs);
        }
        if (rhs->kind == NormalizedConstraintNode::Kind::Conj) {
            return subsumesNormalized(lhs, rhs->left) && subsumesNormalized(lhs, rhs->right);
        }
        if (lhs->kind == NormalizedConstraintNode::Kind::Conj) {
            return subsumesNormalized(lhs->left, rhs) || subsumesNormalized(lhs->right, rhs);
        }
        if (rhs->kind == NormalizedConstraintNode::Kind::Disj) {
            return subsumesNormalized(lhs, rhs->left) || subsumesNormalized(lhs, rhs->right);
        }
        return lhs->atom != nullptr && lhs->atom == rhs->atom
            && atomicMappingsMatch(lhs->paramMapping, rhs->paramMapping);
    }

} // namespace

bool Sema::evaluateConceptId(
    const QualifiedRefExpr* qref,
    const std::unordered_map<std::string, Type>& typeBindings,
    const std::unordered_map<std::string, int64_t>& valBindings,
    bool& outResult)
{
    if (qref == nullptr) {
        return false;
    }
    std::string full;
    for (size_t i = 0; i < qref->scopes.size(); ++i) {
        if (i > 0) {
            full.append("::");
        }
        full.append(qref->scopes[i]);
    }
    const std::string qname = full.empty() ? qref->name : (full + "::" + qref->name);
    auto cit = concepts_.find(qname);
    if (cit == concepts_.end()) {
        cit = concepts_.find(qref->name);
    }
    if (cit == concepts_.end()) {
        for (size_t n = activeNamespaces_.size(); n > 0; --n) {
            std::string prefix;
            for (size_t i = 0; i < n; ++i) {
                prefix.append(activeNamespaces_[i]);
                prefix.append("::");
            }
            cit = concepts_.find(prefix + qname);
            if (cit != concepts_.end()) {
                break;
            }
        }
    }
    if (cit == concepts_.end() || cit->second == nullptr) {
        return false;
    }
    ConceptDecl* cd = cit->second;
    std::unordered_map<std::string, Type> nestedTypes;
    std::unordered_map<std::string, int64_t> nestedVals;
    for (size_t i = 0; i < cd->params.size() && i < qref->templateArgs.size(); ++i) {
        if (cd->params[i].isTypeParam) {
            Type argT = resolveType(substituteType(qref->templateArgs[i], typeBindings, nullptr, &valBindings, tu_), cd->scopeNamespaces);
            nestedTypes[cd->params[i].name] = std::move(argT);
        } else {
            int64_t argV = parseNonTypeInt(qref->templateArgs[i]);
            if (qref->templateArgs[i].nonTypeExpr != nullptr) {
                Expr* clonedArgExpr = cloneExpr(qref->templateArgs[i].nonTypeExpr, typeBindings, valBindings, tu_);
                if (clonedArgExpr != nullptr && analyzeExpr(clonedArgExpr)) {
                    evalConstExpr(clonedArgExpr, argV, &valBindings);
                }
            } else if (const auto vit = valBindings.find(qref->templateArgs[i].structName); vit != valBindings.end()) {
                argV = vit->second;
            }
            nestedVals[cd->params[i].name] = argV;
            Type valT;
            valT.base = BaseTypeKind::TemplateParam;
            valT.structName = std::to_string(argV);
            nestedTypes[cd->params[i].name] = std::move(valT);
        }
    }
    outResult = satisfiesConstraint(cd->constraintExpr, nestedTypes, nestedVals);
    return true;
}

bool Sema::satisfiesConstraint(
    const Expr* constraint,
    const std::unordered_map<std::string, Type>& typeBindings,
    const std::unordered_map<std::string, int64_t>& valBindings)
{
    if (constraint == nullptr) {
        return true;
    }
    // [ISO/IEC 14882:2024 §13.5.3] Memoize constraint satisfaction results by normalized binding key.
    std::string cacheKey = std::to_string(reinterpret_cast<uintptr_t>(constraint));
    if (!typeBindings.empty()) {
        std::vector<std::string> tKeys;
        tKeys.reserve(typeBindings.size());
        for (const auto& [k, v] : typeBindings) {
            tKeys.push_back(k + "=" + formatTypeKey(v));
        }
        std::sort(tKeys.begin(), tKeys.end());
        for (const std::string& tk : tKeys) {
            cacheKey.push_back('|');
            cacheKey.append(tk);
        }
    }
    if (!valBindings.empty()) {
        std::vector<std::string> vKeys;
        vKeys.reserve(valBindings.size());
        for (const auto& [k, v] : valBindings) {
            vKeys.push_back(k + "#" + std::to_string(v));
        }
        std::sort(vKeys.begin(), vKeys.end());
        for (const std::string& vk : vKeys) {
            cacheKey.push_back('|');
            cacheKey.append(vk);
        }
    }
    if (const auto cit = constraintSatisfactionCache_.find(cacheKey); cit != constraintSatisfactionCache_.end()) {
        return cit->second;
    }
    // [ISO/IEC 14882:2024 §13.5.3] Reject cyclic or excessively nested constraint satisfaction.
    if (activeConstraints_.contains(cacheKey)
        || constraintEvalDepth_ >= TranslationLimits::kMaxTemplateInstantiationDepth) {
        diagnostics_.emitError(
            DiagnosticId::ConstraintNotSatisfied,
            constraint->location,
            "recursive constraint satisfaction");
        return false;
    }
    struct ActiveConstraintGuard {
        std::unordered_set<std::string>& active;
        uint32_t& depth;
        const std::string& key;
        ActiveConstraintGuard(std::unordered_set<std::string>& a, uint32_t& d, const std::string& k)
            : active(a)
            , depth(d)
            , key(k)
        {
            active.insert(key);
            ++depth;
        }
        ~ActiveConstraintGuard()
        {
            active.erase(key);
            --depth;
        }
    };
    const ActiveConstraintGuard activeGuard(activeConstraints_, constraintEvalDepth_, cacheKey);
    if (const auto* bin = dynamic_cast<const BinaryExpr*>(constraint)) {
        if (bin->op == BinaryOp::LogicalAnd) {
            const bool res = satisfiesConstraint(bin->lhs, typeBindings, valBindings)
                && satisfiesConstraint(bin->rhs, typeBindings, valBindings);
            constraintSatisfactionCache_[cacheKey] = res;
            return res;
        }
        if (bin->op == BinaryOp::LogicalOr) {
            const bool res = satisfiesConstraint(bin->lhs, typeBindings, valBindings)
                || satisfiesConstraint(bin->rhs, typeBindings, valBindings);
            constraintSatisfactionCache_[cacheKey] = res;
            return res;
        }
    }
    if (const auto* un = dynamic_cast<const UnaryExpr*>(constraint)) {
        if (un->op == UnaryOp::LogicalNot) {
            const bool res = !satisfiesConstraint(un->operand, typeBindings, valBindings);
            constraintSatisfactionCache_[cacheKey] = res;
            return res;
        }
    }
    if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(constraint)) {
        bool conceptRes = false;
        if (evaluateConceptId(qref, typeBindings, valBindings, conceptRes)) {
            return conceptRes;
        }
    }
    if (const auto* rq = dynamic_cast<const RequiresExpr*>(constraint)) {
        auto ensureStructMethodsRegistered = [&](const Type& candT) {
            if (candT.base != BaseTypeKind::Struct) {
                return;
            }
            const auto sit = structs_.find(candT.structName);
            if (sit == structs_.end() || sit->second == nullptr) {
                return;
            }
            StructDecl* sd = sit->second;
            for (FunctionDecl* m : sd->methods) {
                if (m == nullptr || m->qualifiedName.empty()) {
                    continue;
                }
                auto& ovList = overloads_[m->qualifiedName];
                bool exists = false;
                for (const FunctionSignature& s : ovList) {
                    if (s.decl == m) {
                        exists = true;
                        break;
                    }
                }
                if (!exists) {
                    std::vector<Type> expected;
                    expected.reserve(m->params.size());
                    for (const ParamDecl& mp : m->params) {
                        expected.push_back(resolveType(mp.richType, activeNamespaces_));
                    }
                    FunctionSignature sig {
                        resolveType(m->returnRichType, activeNamespaces_),
                        std::move(expected),
                        m->linkage,
                        !m->isDeclarationOnly,
                        m->isConstexpr || m->isConsteval,
                        m->isMemberMethod,
                        m->ownerStruct,
                        m,
                        m->isConstMethod
                    };
                    ovList.push_back(std::move(sig));
                }
            }
        };
        for (const auto& [_, boundT] : typeBindings) {
            ensureStructMethodsRegistered(boundT);
        }
        scopes_.emplace_back();
        for (const ParamDecl& p : rq->params) {
            Type pT = resolveType(substituteType(p.richType, typeBindings), activeNamespaces_);
            if (pT.base == BaseTypeKind::Void && !pT.isPointer()) {
                // [ISO/IEC 14882:2024 §7.5.7.1] Void parameter in requires-expression is a substitution failure.
                scopes_.pop_back();
                return false;
            }
            pT.isReference = false;
            ensureStructMethodsRegistered(pT);
            scopes_.back()[p.name] = pT;
        }
        bool ok = true;
        for (const RequiresRequirement& req : rq->requirements) {
            if (req.kind == RequiresRequirementKind::Type) {
                SFINAEGuard sfinae(diagnostics_);
                const Type subT = substituteType(req.typeReq, typeBindings);
                if (subT.structName.starts_with("__dependent_failure::")) {
                    ok = false;
                    break;
                }
                const Type resT = resolveType(subT, activeNamespaces_);
                if (!resT.memberTypeName.empty()) {
                    ok = false;
                    break;
                }
                if (resT.base == BaseTypeKind::Struct && !resT.isPointer()
                    && !structs_.contains(resT.structName) && !enums_.contains(resT.structName)) {
                    ok = false;
                    break;
                }
                continue;
            }
            if (req.kind == RequiresRequirementKind::Nested) {
                if (req.expr == nullptr || !satisfiesConstraint(req.expr, typeBindings, valBindings)) {
                    ok = false;
                    break;
                }
                continue;
            }

            Expr* cloned = cloneExpr(req.expr, typeBindings, valBindings, tu_);
            SFINAEGuard sfinae(diagnostics_);
            if (cloned == nullptr || !analyzeExpr(cloned)) {
                ok = false;
                break;
            }
            if (req.isNoexcept && !isExprNoexcept(cloned)) {
                ok = false;
                break;
            }
            if (req.hasReturnConstraint && !req.returnConceptName.empty()) {
                auto rit = concepts_.find(req.returnConceptName);
                if (rit != concepts_.end() && rit->second != nullptr && !rit->second->params.empty()) {
                    std::unordered_map<std::string, Type> retBind;
                    std::unordered_map<std::string, int64_t> retVals;
                    Type retConstraintT = cloned->richType;
                    if (cloned->isLValue && !retConstraintT.isReference) {
                        // [ISO/IEC 14882:2024 §7.5.7.3] Compound requirement type-constraint tests decltype((E)).
                        retConstraintT.isReference = true;
                    }
                    retBind[rit->second->params[0].name] = retConstraintT;
                    for (size_t ai = 0; ai < req.returnConceptArgs.size() && (ai + 1) < rit->second->params.size(); ++ai) {
                        const Type argT = resolveType(substituteType(req.returnConceptArgs[ai], typeBindings), activeNamespaces_);
                        retBind[rit->second->params[ai + 1].name] = argT;
                    }
                    if (!satisfiesConstraint(rit->second->constraintExpr, retBind, retVals)) {
                        ok = false;
                        break;
                    }
                }
            }
        }
        scopes_.pop_back();
        return ok;
    }

    Expr* cloned = cloneExpr(constraint, typeBindings, valBindings, tu_);
    if (cloned == nullptr) {
        return false;
    }
    SFINAEGuard sfinae(diagnostics_);
    if (!analyzeExpr(cloned)) {
        return false;
    }
    int64_t val = 0;
    if (!evalConstExpr(cloned, val)) {
        return false;
    }
    return val != 0;
}

bool Sema::subsumesConstraint(const Expr* lhs, const Expr* rhs) const
{
    const auto normLhs = normalizeConstraintNode(lhs, concepts_);
    const auto normRhs = normalizeConstraintNode(rhs, concepts_);
    return subsumesNormalized(normLhs, normRhs);
}

} // namespace compiler
