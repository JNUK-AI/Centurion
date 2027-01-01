/**
 * @file SemaTemplateInstantiateInternal.hpp
 * @brief Internal shared declarations for split C++23 template instantiation translation units.
 */
#pragma once

#include "SemaTemplateInternal.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <functional>
#include <memory>
#include <type_traits>
#include <unordered_set>
#include <utility>

namespace compiler::sema {

/// @cond INTERNAL

namespace detail {

/** @brief RAII scope guard incrementing and decrementing a uint32_t template instantiation depth counter. */
struct DepthGuardU32 {
    uint32_t& depth;
    explicit DepthGuardU32(uint32_t& d)
        : depth(d)
    {
        ++depth;
    }
    DepthGuardU32(const DepthGuardU32&)            = delete;
    DepthGuardU32& operator=(const DepthGuardU32&) = delete;
    DepthGuardU32(DepthGuardU32&&)                 = delete;
    DepthGuardU32& operator=(DepthGuardU32&&)      = delete;
    ~DepthGuardU32()
    {
        --depth;
    }
};
/** @brief RAII scope guard incrementing and decrementing an int recursion guard. */
struct DepthGuardInt {
    int& depth;
    explicit DepthGuardInt(int& d)
        : depth(d)
    {
        ++depth;
    }
    DepthGuardInt(const DepthGuardInt&)            = delete;
    DepthGuardInt& operator=(const DepthGuardInt&) = delete;
    DepthGuardInt(DepthGuardInt&&)                 = delete;
    DepthGuardInt& operator=(DepthGuardInt&&)      = delete;
    ~DepthGuardInt()
    {
        --depth;
    }
};
/** @brief RAII scope guard tracking a struct currently being instantiated. */
struct InstantiatingStructGuard {
    std::unordered_set<const compiler::parse::StructDecl*>& set;
    const compiler::parse::StructDecl* sd;
    bool active { true };
    InstantiatingStructGuard(
        std::unordered_set<const compiler::parse::StructDecl*>& s, const compiler::parse::StructDecl* d)
        : set(s)
        , sd(d)
    {
        set.insert(sd);
    }
    InstantiatingStructGuard(const InstantiatingStructGuard&)            = delete;
    InstantiatingStructGuard& operator=(const InstantiatingStructGuard&) = delete;
    InstantiatingStructGuard(InstantiatingStructGuard&&)                 = delete;
    InstantiatingStructGuard& operator=(InstantiatingStructGuard&&)      = delete;
    void release()
    {
        if (active) {
            set.erase(sd);
            active = false;
        }
    }
    ~InstantiatingStructGuard()
    {
        release();
    }
};
/** @brief Bound template arguments produced during template selection. */
struct TemplateBindings {
    std::unordered_map<std::string, compiler::parse::Type> types;
    std::unordered_map<std::string, int64_t> vals;
    PackBindings packs;
};
/** @brief Candidate partial specialization matched against concrete template arguments. */
struct PartialSpecCandidate {
    compiler::parse::TemplateDecl* td { nullptr };
    TemplateBindings bindings;
};
/** @brief Selected class template declaration plus bound arguments. */
struct SelectedClassTemplate {
    compiler::parse::TemplateDecl* chosen { nullptr };
    compiler::parse::TemplateDecl* chosenForward { nullptr };
    std::vector<compiler::parse::Type> args;
    TemplateBindings bindings;
};
/** @brief Context shared while populating a concrete class template instantiation. */
struct ClassInstContext {
    compiler::parse::TemplateDecl* chosen { nullptr };
    const compiler::parse::StructDecl* tmplSd { nullptr };
    compiler::parse::StructDecl* instSd { nullptr };
    compiler::parse::FunctionDecl* synthDtor { nullptr };
    std::string instKey;
    std::vector<std::string> instMemberNs;
    TemplateBindings bindings;
};
/** @brief Descriptor for an instantiated nested struct belonging to a class template specialization. */
struct InstantiatedNestedInfo {
    std::string srcOwnerQual;
    std::string srcOwnerShort;
    std::string dstOwnerQual;
    const compiler::parse::StructDecl* dstOwnerSd { nullptr };
    std::vector<std::string> dstScopeNs;
};
/** @brief Context for cloning member function templates into an instantiated owner struct. */
struct MemberFuncCloneTarget {
    std::string srcOwnerQual;
    std::string srcOwnerShort;
    std::string dstOwnerQual;
    const compiler::parse::StructDecl* dstOwnerSd { nullptr };
    std::vector<std::string> dstScopeNs;
};
/** @brief Context for Phase-1 template definition name checking. */
struct Phase1Context {
    compiler::parse::TemplateDecl* tmpl { nullptr };
    std::unordered_set<std::string> tparams;
    std::unordered_set<std::string> depExprNames;
    std::unordered_set<std::string> localVars;
};
/** @brief Work item for iterative Phase-1 statement and expression checking. */
struct Phase1WorkItem {
    const compiler::parse::Stmt* stmt { nullptr };
    const compiler::parse::Expr* expr { nullptr };
};

std::string buildInstKey(const std::string& baseName, const std::vector<compiler::parse::Type>& args,
    const compiler::parse::TypeSystem* ts = nullptr);
void appendNamespacePrefixes(
    const std::string& baseName, const std::vector<std::string>& scopeNamespaces, std::vector<std::string>& out);
bool isDecimalIntString(const std::string& s);
bool isUnboundTemplateArg(const compiler::parse::Type& a);
bool matchesVarTmplArity(const compiler::parse::TemplateDecl* td, size_t argCount);
void extractNonTypeBindings(const std::vector<compiler::parse::TemplateParam>& params,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
    std::unordered_map<std::string, int64_t>& valBindings);
bool hasDependentTemplateArg(const std::vector<compiler::parse::Type>& args);
bool isMemberFuncTemplateAlreadyCloned(const std::vector<compiler::parse::TemplateDecl*>& templates,
    const std::string& memberQual, const compiler::parse::TemplateDecl* mtd);
bool hasTemplateWithQualName(
    const std::vector<compiler::parse::TemplateDecl*>& templates, const std::string& memberQual);
bool hasMatchingEqualityOperator(
    const std::vector<compiler::parse::FunctionDecl*>& methods, const compiler::parse::FunctionDecl* spaceshp);
std::string joinScopePrefix(const std::vector<std::string>& scopes);
void copyFunctionFlags(const compiler::parse::FunctionDecl* src, compiler::parse::FunctionDecl* dst);
void copyInstantiationMetadata(const compiler::parse::TemplateDecl* td, const compiler::parse::FunctionDecl* tmplFn,
    compiler::parse::FunctionDecl* cf);
void appendPackTemplateArgs(const compiler::parse::TemplateParam& tpar, const TemplateBindings& bindings,
    std::vector<compiler::parse::Type>& outArgs);
void populateInstTemplateArgs(const compiler::parse::TemplateDecl* td, const TemplateBindings& bindings,
    compiler::parse::FunctionDecl* cf, bool expandPacks);
std::string stripSpecOwnerSuffix(const std::string& ownerKey);
bool matchOwnerStructTemplate(const compiler::parse::TemplateDecl* ctd, const std::string& ownerKey);
bool typeDependsOnTemplateParams(const compiler::parse::Type& root, const std::unordered_set<std::string>& tparams);
void shadowInnerTemplateParams(const std::vector<compiler::parse::TemplateParam>& params, TemplateBindings& bindings);
void injectEnclosingClassType(const std::string& tmplName, const std::string& tmplQual, const std::string& instKey,
    std::unordered_map<std::string, compiler::parse::Type>& outerTypes);
bool isOwnFieldName(const compiler::parse::StructDecl* dstOwnerSd, const std::string& memberName);
void pushControlFlowChildren(const compiler::parse::Stmt* s, std::vector<compiler::parse::Stmt*>& stack);
bool structHasDependentField(const compiler::parse::StructDecl* origSd);
bool structDeclContainsSymbol(const compiler::parse::StructDecl* sd, const std::string& name, bool checkFields);
void pushStructBases(const compiler::parse::StructDecl* sd, std::unordered_set<std::string>& visited,
    std::vector<std::string>& baseStack);
std::vector<compiler::parse::TemplateDecl*> filterNonVariadicCandidates(
    const std::vector<compiler::parse::TemplateDecl*>& candidates);
void copyMethodDeclFlags(const compiler::parse::FunctionDecl* src, compiler::parse::FunctionDecl* dst);
void copyClassDeclMetadata(const compiler::parse::StructDecl* tmplSd, compiler::parse::StructDecl* instSd,
    const std::string& instKey, const std::vector<compiler::parse::Type>& args);
void copyNestedStructMetadata(
    const compiler::parse::StructDecl* nb, compiler::parse::StructDecl* nInst, const std::string& nInstKey);
void copyFriendFuncMetadata(
    const compiler::parse::FunctionDecl* f, compiler::parse::FunctionDecl* cf, const std::string& instKey);
void cloneSimpleMemberInit(const compiler::parse::MemberInit& mi, const std::string& memberName,
    const TemplateBindings& bindings, compiler::parse::TranslationUnit* tu, compiler::parse::FunctionDecl* dstFn);
bool matchesFuncTmplArity(const compiler::parse::TemplateDecl* td, size_t argCount);
bool checkSimplePhase1Expr(const compiler::parse::Expr* e, std::vector<const compiler::parse::Expr*>& stack);

} // namespace detail

template <typename Tag> struct SemaAccess;

namespace detail {

bool callEvalConst(Sema& self, compiler::parse::Expr* expr, int64_t& outVal,
    const std::unordered_map<std::string, int64_t>* vals, const std::vector<std::string>* scopeNs = nullptr);
compiler::parse::Type callResolveType(Sema& self, const compiler::parse::Type& t, const std::vector<std::string>& ns);
std::vector<std::string> buildNameCandidates(const Sema& self, const std::string& tmplName,
    const std::vector<std::string>& scopeNamespaces, bool prependScopeGraph);
bool isClassTemplateNameIter(
    const Sema& self, const std::string& name, const std::vector<std::string>& scopeNamespaces);
std::vector<std::string> buildVarTemplateCandidates(const Sema& self, const std::string& fullName);
compiler::parse::TemplateDecl* findMatchingVarTemplate(
    const Sema& self, const std::vector<std::string>& varCandidates, size_t argCount);
void padVarTemplateDefaults(
    Sema& self, const compiler::parse::TemplateDecl* matchedVarTmpl, std::vector<compiler::parse::Type>& resolvedArgs);
compiler::parse::TemplateDecl* matchVarExplicitSpec(
    Sema& self, const compiler::parse::TemplateDecl* primary, const std::vector<compiler::parse::Type>& resolvedArgs);
compiler::parse::TemplateDecl* matchVarPartialSpec(Sema& self, const compiler::parse::TemplateDecl* primary,
    const std::vector<compiler::parse::Type>& resolvedArgs,
    std::unordered_map<std::string, compiler::parse::Type>& outBindings);
// clean-allow: CC-002 (pre-existing SemaAccess helper signature)
void evaluateVarTemplateConstant(Sema& self, compiler::parse::TemplateDecl* chosenVarTmpl,
    std::vector<compiler::parse::Type>& resolvedArgs, const std::string& instKey,
    std::unordered_map<std::string, compiler::parse::Type> specTypeBindings, bool usedSpecBindings);
bool resolveClassTemplateArgs(Sema& self, const std::vector<compiler::parse::Type>& rawArgs,
    const std::vector<std::string>& scopeNamespaces, std::vector<compiler::parse::Type>& outArgs);
compiler::parse::TemplateDecl* findPrimaryClassTemplate(
    const Sema& self, const std::vector<std::string>& nameCandidates);
void padPrimaryClassArgs(
    Sema& self, const compiler::parse::TemplateDecl* primaryTd, std::vector<compiler::parse::Type>& args);
void matchExplicitClassSpec(Sema& self, const std::vector<std::string>& nameCandidates,
    const compiler::parse::TemplateDecl* primaryTd, detail::SelectedClassTemplate& sel);
bool tryMatchFuncPartialSpec(Sema& self, compiler::parse::TemplateDecl* td,
    const std::vector<compiler::parse::Type>& args, std::vector<detail::PartialSpecCandidate>& outCands);
bool tryMatchVariadicPartialSpec(Sema& self, compiler::parse::TemplateDecl* td,
    const std::vector<compiler::parse::Type>& args, std::vector<detail::PartialSpecCandidate>& outCands);
void tryMatchSimplePartialSpec(Sema& self, compiler::parse::TemplateDecl* td,
    const compiler::parse::TemplateDecl* primaryTd, const std::vector<compiler::parse::Type>& args,
    std::vector<detail::PartialSpecCandidate>& outCands);
bool selectPartialClassSpec(Sema& self, const std::vector<std::string>& nameCandidates,
    const compiler::parse::TemplateDecl* primaryTd, const std::string& tmplName, detail::SelectedClassTemplate& sel);
void selectPrimaryClassFallback(
    Sema& self, const std::vector<std::string>& nameCandidates, detail::SelectedClassTemplate& sel);
std::string instantiateAliasTemplate(Sema& self, const detail::SelectedClassTemplate& sel, const std::string& instKey);
void applyTemplateAlignAsTypes(Sema& self, const detail::ClassInstContext& ctx);
void expandInstantiatedBases(Sema& self, detail::ClassInstContext& ctx);
void expandInstantiatedUsings(Sema& self, detail::ClassInstContext& ctx);
void collectNestedBlueprints(Sema& self, detail::ClassInstContext& ctx,
    std::vector<const compiler::parse::StructDecl*>& nestedBlueprints, std::vector<std::string>& nestedInstKeys);
void cloneMemberTypeTemplates(Sema& self, const detail::ClassInstContext& ctx, const std::string& srcMemberOwnerKey);
bool resolveMemberAliasesAndConstants(Sema& self, detail::ClassInstContext& ctx);
std::vector<detail::InstantiatedNestedInfo> instantiateNestedStructs(Sema& self, const detail::ClassInstContext& ctx,
    const std::vector<const compiler::parse::StructDecl*>& nestedBlueprints,
    const std::vector<std::string>& nestedInstKeys);
void cloneNestedMethod(Sema& self, const detail::ClassInstContext& ctx, const compiler::parse::FunctionDecl* nm,
    compiler::parse::StructDecl* nInst, const std::vector<std::string>& nInstMemberNs);
void removeSynthesizedDestructor(Sema& self, compiler::parse::StructDecl* sd, compiler::parse::FunctionDecl* synthDtor);
std::vector<compiler::parse::StructField> resolveInstantiatedFields(Sema& self, const detail::ClassInstContext& ctx);
void relayoutDeferredDependents(Sema& self, compiler::parse::StructDecl* instSd);
bool evaluateClassStaticAsserts(Sema& self, const detail::ClassInstContext& ctx);
void instantiateClassMethods(Sema& self, const detail::ClassInstContext& ctx);
void instantiateFriendFunctions(Sema& self, const detail::ClassInstContext& ctx);
void evaluateCompleteClassSpecs(Sema& self, const detail::ClassInstContext& ctx);
void relayoutIfPolymorphic(Sema& self, compiler::parse::StructDecl* instSd);
void cloneMemberFuncTemplates(
    Sema& self, const detail::ClassInstContext& ctx, const detail::MemberFuncCloneTarget& target);
void populateClonedMemberFunc(Sema& self, const detail::MemberFuncCloneTarget& target,
    const compiler::parse::FunctionDecl* srcFn, compiler::parse::FunctionDecl* clonedFn,
    const detail::TemplateBindings& outer);
std::string buildConcreteClassInst(Sema& self, const detail::SelectedClassTemplate& sel, const std::string& instKey);
std::vector<compiler::parse::TemplateDecl*> collectFuncTemplateCandidates(
    const Sema& self, const std::vector<std::string>& nameCandidates, size_t argCount, size_t expectedArgCount);
std::vector<compiler::parse::TemplateDecl*> filterSatisfiedFuncCandidates(Sema& self,
    const std::vector<compiler::parse::TemplateDecl*>& candidates, const std::vector<compiler::parse::Type>& args);
compiler::parse::TemplateDecl* selectBestFuncCandidate(
    Sema& self, const std::vector<compiler::parse::TemplateDecl*>& passing, const std::string& tmplName);
void rewriteLocalStructsIter(Sema& self, compiler::parse::Stmt* root, const detail::TemplateBindings& bindings);
void seedPhase1Context(const Sema& self, detail::Phase1Context& ctx);
bool checkPhase1Stmt(Sema& self, detail::Phase1Context& ctx, const compiler::parse::Stmt* root);
bool processPhase1BranchStmt(const compiler::parse::Stmt* st, std::vector<Phase1WorkItem>& stack);

} // namespace detail

/// @endcond

} // namespace compiler::sema
