/**
 * @file SemaConcepts.cpp
 * @brief C++23 concept evaluation, constraint normalisation, parameter mapping, and subsumption.
 */
#include "SemaTemplateInternal.hpp"

#include <algorithm>
#include <functional>
#include <memory>
#include <sstream>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace compiler::sema {

using compiler::sema::detail::cloneExpr;
using compiler::sema::detail::formatTypeKey;
using compiler::sema::detail::isExprNoexcept;
using compiler::sema::detail::parseNonTypeInt;
using compiler::sema::detail::SFINAEGuard;
using compiler::sema::detail::substituteType;

namespace {

/// @cond INTERNAL
/**
 * @brief Translation-unit tag specialising SemaAccess for concept helpers.
 */
struct SemaConceptsTag { };

/**
 * @brief Normalised constraint tree node per ISO C++23 §13.7.7.3.
 */
struct NormalizedConstraintNode {
    enum class Kind {
        Atom, ///< Atomic constraint predicate.
        Conj, ///< Conjunction (lhs && rhs).
        Disj ///< Disjunction (lhs || rhs).
    };
    Kind kind { Kind::Atom }; ///< Node kind.
    const compiler::parse::Expr* atom { nullptr }; ///< Underlying atomic constraint AST pointer.
    std::unordered_map<std::string, compiler::parse::Type>
        paramMapping; ///< Concept parameter mapping onto enclosing params.
    std::shared_ptr<NormalizedConstraintNode> left; ///< Left child for Conj or Disj.
    std::shared_ptr<NormalizedConstraintNode> right; ///< Right child for Conj or Disj.
};

/**
 * @brief Worklist task for iterative constraint normalisation.
 */
struct NormalizeTask {
    const compiler::parse::Expr* expr { nullptr }; ///< Expression to normalise.
    std::unordered_map<std::string, compiler::parse::Type> activeMapping; ///< Active substitution map.
    int depth { 0 }; ///< Current concept expansion depth.
    std::shared_ptr<NormalizedConstraintNode>* targetSlot { nullptr }; ///< Output child slot.
};

/**
 * @brief Explicit stack frame for iterative subsumption evaluation.
 */
struct SubsumptionFrame {
    std::shared_ptr<NormalizedConstraintNode> lhs; ///< Left constraint node.
    std::shared_ptr<NormalizedConstraintNode> rhs; ///< Right constraint node.
    bool isAnd { false }; ///< True for conjunction combine, false for disjunction.
    bool expanded { false }; ///< True once the first child has been pushed.
};

/**
 * @brief RAII guard tracking active constraint keys and recursion depth.
 */
class ActiveConstraintGuard final {
public:
    ActiveConstraintGuard(std::unordered_set<std::string>& active, uint32_t& depth, const std::string& key)
        : active_(active)
        , depth_(depth)
        , key_(key)
    {
        active_.insert(key_);
        ++depth_;
    }

    ActiveConstraintGuard(const ActiveConstraintGuard&)            = delete;
    ActiveConstraintGuard& operator=(const ActiveConstraintGuard&) = delete;
    ActiveConstraintGuard(ActiveConstraintGuard&&)                 = delete;
    ActiveConstraintGuard& operator=(ActiveConstraintGuard&&)      = delete;

    ~ActiveConstraintGuard() noexcept
    {
        active_.erase(key_);
        --depth_;
    }

private:
    std::unordered_set<std::string>& active_;
    uint32_t& depth_;
    const std::string& key_;
};
/// @endcond

/**
 * @brief Join namespace segments and terminal name of a qualified reference.
 * @param qref Qualified reference AST node.
 * @return Qualified name string.
 */
std::string buildQualifiedConceptName(const compiler::parse::QualifiedRefExpr* qref)
{
    std::string full;
    for (size_t i = 0; i < qref->scopes.size(); ++i) {
        if (i > 0) {
            full.append("::");
        }
        full.append(qref->scopes[i]);
    }
    return full.empty() ? qref->name : (full + "::" + qref->name);
}

/**
 * @brief Build parameter substitution mapping for a referenced concept declaration.
 * @param cd Target concept declaration.
 * @param qref Qualified concept reference carrying template arguments.
 * @param activeMapping Active parameter substitution map from enclosing concept.
 * @return Next parameter mapping for concept body expansion.
 */
std::unordered_map<std::string, compiler::parse::Type> buildConceptParamMapping(const compiler::parse::ConceptDecl* cd,
    const compiler::parse::QualifiedRefExpr* qref,
    const std::unordered_map<std::string, compiler::parse::Type>& activeMapping)
{
    std::unordered_map<std::string, compiler::parse::Type> nextMap;
    for (size_t i = 0; (i < cd->params.size()) && (i < qref->templateArgs.size()); ++i) {
        nextMap[cd->params[i].name]
            = activeMapping.empty() ? qref->templateArgs[i] : substituteType(qref->templateArgs[i], activeMapping);
    }
    return nextMap;
}

/**
 * @brief Look up a concept declaration by qualified name or short name.
 * @param concepts Known concept map.
 * @param qname Fully joined concept name.
 * @param shortName Unqualified concept name.
 * @return Matching ConceptDecl pointer or nullptr.
 */
compiler::parse::ConceptDecl* lookupConceptInMap(
    const std::unordered_map<std::string, compiler::parse::ConceptDecl*>& concepts, const std::string& qname,
    const std::string& shortName)
{
    std::unordered_map<std::string, compiler::parse::ConceptDecl*>::const_iterator it = concepts.find(qname);
    if (it == concepts.end()) {
        it = concepts.find(shortName);
    }
    return (it != concepts.end()) ? it->second : nullptr;
}

/**
 * @brief Process one normalisation worklist task and enqueue any child tasks.
 * @param task Current normalisation task.
 * @param concepts Known concept definitions by name.
 * @param worklist Pending task stack.
 */
void processNormalizeTask(const NormalizeTask& task,
    const std::unordered_map<std::string, compiler::parse::ConceptDecl*>& concepts,
    std::vector<NormalizeTask>& worklist)
{
    const auto* bin = dynamic_cast<const compiler::parse::BinaryExpr*>(task.expr);
    if ((bin != nullptr)
        && ((bin->op == compiler::parse::BinaryOp::LogicalAnd) || (bin->op == compiler::parse::BinaryOp::LogicalOr))) {
        auto node  = std::make_shared<NormalizedConstraintNode>();
        node->kind = (bin->op == compiler::parse::BinaryOp::LogicalAnd) ? NormalizedConstraintNode::Kind::Conj
                                                                        : NormalizedConstraintNode::Kind::Disj;
        NormalizeTask rightTask;
        rightTask.expr          = bin->rhs;
        rightTask.activeMapping = task.activeMapping;
        rightTask.depth         = task.depth + 1;
        rightTask.targetSlot    = &node->right;
        NormalizeTask leftTask;
        leftTask.expr          = bin->lhs;
        leftTask.activeMapping = task.activeMapping;
        leftTask.depth         = task.depth + 1;
        leftTask.targetSlot    = &node->left;
        worklist.push_back(std::move(rightTask));
        worklist.push_back(std::move(leftTask));
        *task.targetSlot = std::move(node);
        return;
    }
    const auto* qref = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(task.expr);
    if (qref != nullptr) {
        const std::string qname                = buildQualifiedConceptName(qref);
        const compiler::parse::ConceptDecl* cd = lookupConceptInMap(concepts, qname, qref->name);
        if ((cd != nullptr) && (cd->constraintExpr != nullptr)) {
            NormalizeTask nextTask;
            nextTask.expr          = cd->constraintExpr;
            nextTask.activeMapping = buildConceptParamMapping(cd, qref, task.activeMapping);
            nextTask.depth         = task.depth + 1;
            nextTask.targetSlot    = task.targetSlot;
            worklist.push_back(std::move(nextTask));
            return;
        }
    }
    auto atom          = std::make_shared<NormalizedConstraintNode>();
    atom->kind         = NormalizedConstraintNode::Kind::Atom;
    atom->atom         = task.expr;
    atom->paramMapping = task.activeMapping;
    *task.targetSlot   = std::move(atom);
}

/**
 * @brief Expand a constraint expression into conjunction/disjunction normal form iteratively.
 * @param expr Constraint AST node.
 * @param concepts Known concept definitions by name.
 * @return Root normalised constraint node.
 */
std::shared_ptr<NormalizedConstraintNode> normalizeConstraintNode(
    const compiler::parse::Expr* expr, const std::unordered_map<std::string, compiler::parse::ConceptDecl*>& concepts)
{
    std::shared_ptr<NormalizedConstraintNode> root;
    std::vector<NormalizeTask> worklist;
    NormalizeTask initial;
    initial.expr       = expr;
    initial.targetSlot = &root;
    worklist.push_back(std::move(initial));
    // Bound recursive concepts and repeated expansion without accepting a partial normal form.
    size_t remaining = 65536u;
    while (!worklist.empty()) {
        NormalizeTask current = std::move(worklist.back());
        if ((current.expr == nullptr) || (current.depth > 256) || (remaining == 0u)) {
            return {};
        }
        --remaining;
        worklist.pop_back();
        processNormalizeTask(current, concepts, worklist);
    }
    return root;
}

/**
 * @brief Check whether a type is a bare root template parameter without qualifiers.
 * @param type Type descriptor to inspect.
 * @return True when type represents an unqualified root template parameter.
 */
bool isRootTemplateParam(const compiler::parse::Type& type)
{
    return (type.base == compiler::parse::BaseTypeKind::TemplateParam) && (type.pointerDepth == 0) && !type.isReference
        && !type.isConst && !type.isVolatile && type.templateArgs.empty();
}

/**
 * @brief Compare two atomic constraint parameter mappings after canonical template-parameter normalisation.
 * @param lhsMap Parameter mapping of left atomic constraint.
 * @param rhsMap Parameter mapping of right atomic constraint.
 * @return True when mappings match structurally for subsumption per ISO §13.7.7.3.
 */
bool atomicMappingsMatch(const std::unordered_map<std::string, compiler::parse::Type>& lhsMap,
    const std::unordered_map<std::string, compiler::parse::Type>& rhsMap)
{
    if (lhsMap.empty() && rhsMap.empty()) {
        return true;
    }
    if (lhsMap.size() != rhsMap.size()) {
        return false;
    }
    for (const auto& [k, lt] : lhsMap) {
        const decltype((rhsMap).end()) rit = rhsMap.find(k);
        if (rit == rhsMap.end()) {
            return false;
        }
        const compiler::parse::Type& rt = rit->second;
        // Two independent template parameters at root position represent equivalent identity mappings.
        if (isRootTemplateParam(lt) && isRootTemplateParam(rt)) {
            continue;
        }
        if (!(lt == rt)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Classify one subsumption frame into a leaf outcome or child pair split.
 * @param frame Current frame to inspect.
 * @param outLeaf Output boolean when frame resolves directly.
 * @param outIsAnd Output conjunction flag when frame splits into children.
 * @param outFirst Output first child frame.
 * @param outSecond Output second child frame.
 * @return True when frame resolved to a leaf boolean, false when split into children.
 */
bool classifySubsumptionFrame(const SubsumptionFrame& frame, bool& outLeaf, bool& outIsAnd, SubsumptionFrame& outFirst,
    SubsumptionFrame& outSecond)
{
    if (frame.rhs == nullptr) {
        outLeaf = true;
        return true;
    }
    if (frame.lhs == nullptr) {
        outLeaf = false;
        return true;
    }
    if (frame.lhs->kind == NormalizedConstraintNode::Kind::Disj) {
        outIsAnd  = true;
        outFirst  = SubsumptionFrame { frame.lhs->left, frame.rhs, false, false };
        outSecond = SubsumptionFrame { frame.lhs->right, frame.rhs, false, false };
        return false;
    }
    if (frame.rhs->kind == NormalizedConstraintNode::Kind::Conj) {
        outIsAnd  = true;
        outFirst  = SubsumptionFrame { frame.lhs, frame.rhs->left, false, false };
        outSecond = SubsumptionFrame { frame.lhs, frame.rhs->right, false, false };
        return false;
    }
    if (frame.lhs->kind == NormalizedConstraintNode::Kind::Conj) {
        outIsAnd  = false;
        outFirst  = SubsumptionFrame { frame.lhs->left, frame.rhs, false, false };
        outSecond = SubsumptionFrame { frame.lhs->right, frame.rhs, false, false };
        return false;
    }
    if (frame.rhs->kind == NormalizedConstraintNode::Kind::Disj) {
        outIsAnd  = false;
        outFirst  = SubsumptionFrame { frame.lhs, frame.rhs->left, false, false };
        outSecond = SubsumptionFrame { frame.lhs, frame.rhs->right, false, false };
        return false;
    }
    outLeaf = (frame.lhs->atom != nullptr) && (frame.lhs->atom == frame.rhs->atom)
        && atomicMappingsMatch(frame.lhs->paramMapping, frame.rhs->paramMapping);
    return true;
}

/**
 * @brief Check if normalised constraint lhs subsumes normalised constraint rhs iteratively.
 * @param lhs Normalised left constraint.
 * @param rhs Normalised right constraint.
 * @return True when lhs mathematically subsumes rhs.
 */
bool subsumesNormalized(
    const std::shared_ptr<NormalizedConstraintNode>& lhs, const std::shared_ptr<NormalizedConstraintNode>& rhs)
{
    // [ISO/IEC 14882:2024 §13.7.7.3] Constraint subsumption rules over normal forms.
    std::vector<SubsumptionFrame> stack;
    stack.push_back(SubsumptionFrame { lhs, rhs, false, false });
    bool hasValue  = false;
    bool lastValue = false;
    while (!stack.empty()) {
        SubsumptionFrame& top = stack.back();
        if (top.expanded) {
            if ((top.isAnd && !lastValue) || (!top.isAnd && lastValue)) {
                stack.pop_back();
                continue;
            }
            SubsumptionFrame dummyFirst;
            SubsumptionFrame second;
            bool leafVal = false;
            bool isAnd   = false;
            if (!classifySubsumptionFrame(top, leafVal, isAnd, dummyFirst, second)) {
                stack.pop_back();
                hasValue = false;
                stack.push_back(std::move(second));
                continue;
            }
            stack.pop_back();
            hasValue = false;
            stack.push_back(std::move(second));
            continue;
        }
        if (hasValue) {
            stack.pop_back();
            continue;
        }
        bool leafVal = false;
        bool isAnd   = false;
        SubsumptionFrame first;
        SubsumptionFrame second;
        if (classifySubsumptionFrame(top, leafVal, isAnd, first, second)) {
            lastValue = leafVal;
            hasValue  = true;
            stack.pop_back();
            continue;
        }
        top.isAnd    = isAnd;
        top.expanded = true;
        stack.push_back(std::move(first));
    }
    return lastValue;
}

/**
 * @brief Build memoisation cache key for constraint satisfaction.
 * @param constraint Constraint expression pointer.
 * @param typeBindings Active type parameter bindings.
 * @param valBindings Active non-type parameter bindings.
 * @return Canonical cache key string.
 */
std::string buildConstraintCacheKey(const compiler::parse::Expr* constraint,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
    const std::unordered_map<std::string, int64_t>& valBindings)
{
    std::ostringstream keyStream;
    keyStream << static_cast<const void*>(constraint);
    std::string cacheKey = keyStream.str();
    std::vector<std::string> keys;
    keys.reserve(typeBindings.size() + valBindings.size());
    for (const auto& [k, v] : typeBindings) {
        keys.push_back(k + "=" + formatTypeKey(v));
    }
    for (const auto& [k, v] : valBindings) {
        keys.push_back(k + "#" + std::to_string(v));
    }
    std::sort(keys.begin(), keys.end());
    for (const std::string& key : keys) {
        cacheKey.push_back('|');
        cacheKey.append(key);
    }
    return cacheKey;
}

} // namespace

/// @cond INTERNAL
template <typename Tag> struct SemaAccess;

template <> struct SemaAccess<SemaConceptsTag> {
    static compiler::parse::ConceptDecl* findConcept(const Sema& sema, const std::string& qname, const std::string& raw)
    {
        compiler::parse::ConceptDecl* cd = lookupConceptInMap(sema.concepts_, qname, raw);
        if (cd != nullptr) {
            return cd;
        }
        for (size_t n = sema.activeNamespaces_.size(); n > 0; --n) {
            std::string prefix;
            for (size_t i = 0; i < n; ++i) {
                prefix.append(sema.activeNamespaces_[i]);
                prefix.append("::");
            }
            const decltype((sema.concepts_).end()) cit = sema.concepts_.find(prefix + qname);
            if (cit != sema.concepts_.end()) {
                return cit->second;
            }
        }
        return nullptr;
    }

    static void bindConceptArg(Sema& sema, const compiler::parse::ConceptDecl* cd,
        const compiler::parse::TemplateParam& param, const compiler::parse::Type& argSpec,
        const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings,
        std::unordered_map<std::string, compiler::parse::Type>& nestedTypes,
        std::unordered_map<std::string, int64_t>& nestedVals)
    {
        if (param.isTypeParam) {
            const compiler::parse::Type subT = substituteType(argSpec, typeBindings, nullptr, &valBindings, sema.tu_);
            compiler::parse::Type argT       = sema.resolveType(subT, sema.activeNamespaces_);
            if ((argT.base == compiler::parse::BaseTypeKind::Struct) && !sema.structs_.contains(argT.structName)
                && !cd->scopeNamespaces.empty()) {
                argT = sema.resolveType(subT, cd->scopeNamespaces);
            }
            nestedTypes[param.name] = std::move(argT);
            return;
        }
        int64_t argV = parseNonTypeInt(argSpec);
        if (argSpec.nonTypeExpr != nullptr) {
            compiler::parse::Expr* clonedArgExpr = cloneExpr(argSpec.nonTypeExpr, typeBindings, valBindings, sema.tu_);
            if ((clonedArgExpr != nullptr) && sema.analyzeExpr(clonedArgExpr)) {
                sema.evalConstExpr(clonedArgExpr, argV, &valBindings);
            }
        } else {
            const decltype((valBindings).end()) vit = valBindings.find(argSpec.structName);
            if (vit != valBindings.end()) {
                argV = vit->second;
            }
        }
        nestedVals[param.name] = argV;
        compiler::parse::Type valT;
        valT.base               = compiler::parse::BaseTypeKind::TemplateParam;
        valT.structName         = std::to_string(argV);
        nestedTypes[param.name] = std::move(valT);
    }

    static void registerStructMethods(Sema& sema, const compiler::parse::Type& candT)
    {
        if (candT.base != compiler::parse::BaseTypeKind::Struct) {
            return;
        }
        const decltype((sema.structs_).end()) sit = sema.structs_.find(candT.structName);
        if ((sit == sema.structs_.end()) || (sit->second == nullptr)) {
            return;
        }
        compiler::parse::StructDecl* targetSd = sit->second;
        const size_t methodSnapshot           = targetSd->methods.size();
        for (size_t mi = 0; mi < methodSnapshot; ++mi) {
            compiler::parse::FunctionDecl* method = targetSd->methods[mi];
            if ((method == nullptr) || method->qualifiedName.empty()) {
                continue;
            }
            // @satisfies REQ-CPP23-13.8-02-L02
            const std::vector<Sema::FunctionSignature>& prevOv = sema.overloads_[method->qualifiedName];
            const bool exists                                  = std::any_of(prevOv.begin(), prevOv.end(),
                                                 [method](const Sema::FunctionSignature& sig) { return sig.decl == method; });
            if (exists) {
                continue;
            }
            const std::vector<std::string>& mNs
                = method->scopeNamespaces.empty() ? sema.activeNamespaces_ : method->scopeNamespaces;
            std::vector<compiler::parse::Type> expected;
            expected.reserve(method->params.size());
            for (compiler::parse::ParamDecl& mp : method->params) {
                mp.richType = sema.resolveType(mp.richType, mNs);
                if (!mp.richType.isReference && mp.richType.isArray()) {
                    mp.richType.arrayLength = 0;
                    mp.richType.arrayLengthParam.clear();
                    mp.richType.arrayLengthExpr = nullptr;
                    ++mp.richType.pointerDepth;
                    mp.richType.canonicalType = compiler::parse::QualType {};
                }
                mp.type = mp.richType.toTypeKind();
                expected.push_back(mp.richType);
            }
            method->returnRichType = sema.resolveType(method->returnRichType, mNs);
            method->returnType     = method->returnRichType.toTypeKind();
            Sema::FunctionSignature sig { method->returnRichType, std::move(expected), method->linkage,
                !method->isDeclarationOnly, method->isConstexpr || method->isConsteval, method->isMemberMethod,
                method->ownerStruct, method, method->isConstMethod };
            if (!sema.functions_.contains(method->qualifiedName)) {
                sema.functions_[method->qualifiedName] = sig;
            }
            sema.overloads_[method->qualifiedName].push_back(std::move(sig));
        }
    }

    static bool bindRequiresParams(Sema& sema, const compiler::parse::RequiresExpr* rq,
        const std::unordered_map<std::string, compiler::parse::Type>& typeBindings)
    {
        for (const auto& [_, boundT] : typeBindings) {
            registerStructMethods(sema, boundT);
        }
        sema.scopes_.emplace_back();
        for (const compiler::parse::ParamDecl& p : rq->params) {
            compiler::parse::Type pT
                = sema.resolveType(substituteType(p.richType, typeBindings), sema.activeNamespaces_);
            if ((pT.base == compiler::parse::BaseTypeKind::Void) && !pT.isPointer()) {
                // [ISO/IEC 14882:2024 §7.5.7.1] Void parameter in requires-expression is a substitution failure.
                sema.scopes_.pop_back();
                return false;
            }
            pT.isReference = false;
            registerStructMethods(sema, pT);
            sema.scopes_.back()[p.name] = pT;
        }
        return true;
    }

    static bool checkTypeRequirement(Sema& sema, const compiler::parse::RequiresRequirement& req,
        const std::unordered_map<std::string, compiler::parse::Type>& typeBindings)
    {
        SFINAEGuard sfinae(sema.diagnostics_);
        const compiler::parse::Type subT = substituteType(req.typeReq, typeBindings);
        if (subT.structName.starts_with("__dependent_failure::")) {
            return false;
        }
        const compiler::parse::Type resT = sema.resolveType(subT, sema.activeNamespaces_);
        if (!resT.memberTypeName.empty()) {
            return false;
        }
        return !((resT.base == compiler::parse::BaseTypeKind::Struct) && !resT.isPointer()
            && !sema.structs_.contains(resT.structName) && !sema.enums_.contains(resT.structName));
    }

    static bool checkReturnConstraint(Sema& sema, const compiler::parse::Expr* cloned,
        const compiler::parse::RequiresRequirement& req,
        const std::unordered_map<std::string, compiler::parse::Type>& typeBindings)
    {
        if (!req.hasReturnConstraint || req.returnConceptName.empty()) {
            return true;
        }
        const decltype((sema.concepts_).end()) rit = sema.concepts_.find(req.returnConceptName);
        if ((rit == sema.concepts_.end()) || (rit->second == nullptr) || rit->second->params.empty()) {
            return true;
        }
        std::unordered_map<std::string, compiler::parse::Type> retBind;
        std::unordered_map<std::string, int64_t> retVals;
        compiler::parse::Type retConstraintT = cloned->richType;
        if (cloned->isLValue && !retConstraintT.isReference) {
            // [ISO/IEC 14882:2024 §7.5.7.3] Compound requirement type-constraint tests decltype((E)).
            retConstraintT.isReference = true;
        }
        retBind[rit->second->params[0].name] = retConstraintT;
        const size_t reqArgLimit             = std::min(req.returnConceptArgs.size(), rit->second->params.size() - 1);
        for (size_t ai = 0; ai < reqArgLimit; ++ai) {
            const compiler::parse::Type argT
                = sema.resolveType(substituteType(req.returnConceptArgs[ai], typeBindings), sema.activeNamespaces_);
            retBind[rit->second->params[ai + 1].name] = argT;
        }
        return sema.satisfiesConstraint(rit->second->constraintExpr, retBind, retVals);
    }

    static bool checkRequiresRequirement(Sema& sema, const compiler::parse::RequiresRequirement& req,
        const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings)
    {
        if (req.kind == compiler::parse::RequiresRequirementKind::Type) {
            return checkTypeRequirement(sema, req, typeBindings);
        }
        if (req.kind == compiler::parse::RequiresRequirementKind::Nested) {
            return (req.expr != nullptr) && sema.satisfiesConstraint(req.expr, typeBindings, valBindings);
        }
        compiler::parse::Expr* cloned = cloneExpr(req.expr, typeBindings, valBindings, sema.tu_);
        SFINAEGuard sfinae(sema.diagnostics_);
        // [expr.prim.req.simple], [expr.prim.req.compound] Both operands are unevaluated.
        // @satisfies REQ-CPP23-13.8-02-L05
        const bool savedUneval     = sema.inUnevaluatedContext_;
        sema.inUnevaluatedContext_ = true;
        const bool valid           = (cloned != nullptr) && sema.analyzeExpr(cloned);
        sema.inUnevaluatedContext_ = savedUneval;
        // [dcl.spec.auto] Calls need a deduced return type even in unevaluated operands.
        // @satisfies REQ-CPP23-13.8-02-L07
        if (!valid
            || ((dynamic_cast<compiler::parse::CallExpr*>(cloned) != nullptr)
                && (cloned->richType.base == compiler::parse::BaseTypeKind::Auto))) {
            return false;
        }
        if (req.isNoexcept && !isExprNoexcept(cloned)) {
            return false;
        }
        return checkReturnConstraint(sema, cloned, req, typeBindings);
    }

    static bool satisfiesRequiresExpr(Sema& sema, const compiler::parse::RequiresExpr* rq,
        const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings)
    {
        if (!bindRequiresParams(sema, rq, typeBindings)) {
            return false;
        }
        bool ok = true;
        for (const compiler::parse::RequiresRequirement& req : rq->requirements) {
            if (!checkRequiresRequirement(sema, req, typeBindings, valBindings)) {
                ok = false;
                break;
            }
        }
        sema.scopes_.pop_back();
        return ok;
    }

    static bool satisfiesAtomicExpr(Sema& sema, const compiler::parse::Expr* constraint,
        const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings)
    {
        compiler::parse::Expr* cloned = cloneExpr(constraint, typeBindings, valBindings, sema.tu_);
        if (cloned == nullptr) {
            return false;
        }
        SFINAEGuard sfinae(sema.diagnostics_);
        if (!sema.analyzeExpr(cloned)) {
            return false;
        }
        int64_t val = 0;
        if (!sema.evalConstExpr(cloned, val)) {
            return false;
        }
        return val != 0;
    }

    static bool satisfiesConstraintBody(Sema& sema, const compiler::parse::Expr* constraint,
        const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings, const std::string& cacheKey)
    {
        const auto* bin = dynamic_cast<const compiler::parse::BinaryExpr*>(constraint);
        if ((bin != nullptr) && (bin->op == compiler::parse::BinaryOp::LogicalAnd)) {
            const bool res = sema.satisfiesConstraint(bin->lhs, typeBindings, valBindings)
                && sema.satisfiesConstraint(bin->rhs, typeBindings, valBindings);
            sema.constraintSatisfactionCache_[cacheKey] = res;
            return res;
        }
        if ((bin != nullptr) && (bin->op == compiler::parse::BinaryOp::LogicalOr)) {
            const bool res = sema.satisfiesConstraint(bin->lhs, typeBindings, valBindings)
                || sema.satisfiesConstraint(bin->rhs, typeBindings, valBindings);
            sema.constraintSatisfactionCache_[cacheKey] = res;
            return res;
        }
        const auto* un = dynamic_cast<const compiler::parse::UnaryExpr*>(constraint);
        if ((un != nullptr) && (un->op == compiler::parse::UnaryOp::LogicalNot)) {
            const bool res = !sema.satisfiesConstraint(un->operand, typeBindings, valBindings);
            sema.constraintSatisfactionCache_[cacheKey] = res;
            return res;
        }
        const auto* qref = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(constraint);
        if (qref != nullptr) {
            bool conceptRes = false;
            if (sema.evaluateConceptId(qref, typeBindings, valBindings, conceptRes)) {
                sema.constraintSatisfactionCache_[cacheKey] = conceptRes;
                return conceptRes;
            }
        }
        const auto* rq = dynamic_cast<const compiler::parse::RequiresExpr*>(constraint);
        if (rq != nullptr) {
            const bool rqRes                            = satisfiesRequiresExpr(sema, rq, typeBindings, valBindings);
            sema.constraintSatisfactionCache_[cacheKey] = rqRes;
            return rqRes;
        }
        const bool atomRes                          = satisfiesAtomicExpr(sema, constraint, typeBindings, valBindings);
        sema.constraintSatisfactionCache_[cacheKey] = atomRes;
        return atomRes;
    }

    static bool evaluateConceptIdImpl(Sema& sema, const compiler::parse::QualifiedRefExpr* qref,
        const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings, bool& outResult)
    {
        if (qref == nullptr) {
            return false;
        }
        const std::string qname          = buildQualifiedConceptName(qref);
        compiler::parse::ConceptDecl* cd = findConcept(sema, qname, qref->name);
        if (cd == nullptr) {
            return false;
        }
        std::unordered_map<std::string, compiler::parse::Type> nestedTypes;
        std::unordered_map<std::string, int64_t> nestedVals;
        for (size_t i = 0; (i < cd->params.size()) && (i < qref->templateArgs.size()); ++i) {
            bindConceptArg(
                sema, cd, cd->params[i], qref->templateArgs[i], typeBindings, valBindings, nestedTypes, nestedVals);
        }
        // [temp.param] Substitute defaults using the previous concept arguments.
        // @satisfies REQ-CPP23-13.8-02-L06
        for (size_t i = qref->templateArgs.size(); i < cd->params.size(); ++i) {
            const compiler::parse::TemplateParam& p = cd->params[i];
            if (p.hasDefault && p.isTypeParam) {
                bindConceptArg(sema, cd, p, p.defaultType, nestedTypes, nestedVals, nestedTypes, nestedVals);
            }
        }
        const std::vector<std::string> savedNs = sema.activeNamespaces_;
        if (!cd->scopeNamespaces.empty()) {
            sema.activeNamespaces_ = cd->scopeNamespaces;
        }
        outResult              = sema.satisfiesConstraint(cd->constraintExpr, nestedTypes, nestedVals);
        sema.activeNamespaces_ = savedNs;
        return true;
    }

    static bool satisfiesConstraintImpl(Sema& sema, const compiler::parse::Expr* constraint,
        const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings)
    {
        if (constraint == nullptr) {
            return true;
        }
        // [ISO/IEC 14882:2024 §13.5.3] Memoize constraint satisfaction results by normalised binding key.
        const std::string cacheKey = buildConstraintCacheKey(constraint, typeBindings, valBindings);
        const decltype((sema.constraintSatisfactionCache_).end()) cit
            = sema.constraintSatisfactionCache_.find(cacheKey);
        if (cit != sema.constraintSatisfactionCache_.end()) {
            return cit->second;
        }
        // [ISO/IEC 14882:2024 §13.5.3] Reject cyclic or excessively nested constraint satisfaction.
        if (sema.activeConstraints_.contains(cacheKey)
            || (sema.constraintEvalDepth_ >= compiler::diag::TranslationLimits::kMaxTemplateInstantiationDepth)) {
            sema.diagnostics_.emitError(compiler::diag::DiagnosticId::ConstraintNotSatisfied, constraint->location,
                "recursive constraint satisfaction");
            return false;
        }
        const ActiveConstraintGuard activeGuard(sema.activeConstraints_, sema.constraintEvalDepth_, cacheKey);
        return satisfiesConstraintBody(sema, constraint, typeBindings, valBindings, cacheKey);
    }
};
/// @endcond

bool Sema::evaluateConceptId(const compiler::parse::QualifiedRefExpr* qref,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
    const std::unordered_map<std::string, int64_t>& valBindings, bool& outResult)
{
    return SemaAccess<SemaConceptsTag>::evaluateConceptIdImpl(*this, qref, typeBindings, valBindings, outResult);
}

bool Sema::satisfiesConstraint(const compiler::parse::Expr* constraint,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
    const std::unordered_map<std::string, int64_t>& valBindings)
{
    return SemaAccess<SemaConceptsTag>::satisfiesConstraintImpl(*this, constraint, typeBindings, valBindings);
}

bool Sema::subsumesConstraint(const compiler::parse::Expr* lhs, const compiler::parse::Expr* rhs) const
{
    const std::shared_ptr<NormalizedConstraintNode> normLhs = normalizeConstraintNode(lhs, concepts_);
    const std::shared_ptr<NormalizedConstraintNode> normRhs = normalizeConstraintNode(rhs, concepts_);
    if (((lhs != nullptr) && !normLhs) || ((rhs != nullptr) && !normRhs)) {
        return false;
    }
    return subsumesNormalized(normLhs, normRhs);
}

} // namespace compiler::sema
