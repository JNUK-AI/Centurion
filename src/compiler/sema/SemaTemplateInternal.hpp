/**
 * @file SemaTemplateInternal.hpp
 * @brief Internal shared helper declarations for split Sema template and concept translation units.
 */
#pragma once

#include "compiler/sema/Sema.hpp"

#include <memory>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace compiler::sema {
namespace detail {

/**
 * @brief RAII scope guard saving and rolling back diagnostics on SFINAE substitution failures.
 * @satisfies REQ-CPP23-13-03-L01
 */
class SFINAEGuard {
public:
    /**
     * @brief Snapshot current diagnostic error count.
     * @param diag Active DiagnosticsEngine reference.
     * @satisfies REQ-CPP23-13-03-L01
     */
    explicit SFINAEGuard(compiler::diag::DiagnosticsEngine& diag)
        : diag_(diag)
        , snap_(diag.snapshot())
    {
    }

    /** @brief Deleted copy constructor. @satisfies REQ-CPP23-13-03-L01 */
    SFINAEGuard(const SFINAEGuard&) = delete;
    /** @brief Deleted copy assignment operator. @satisfies REQ-CPP23-13-03-L01 */
    SFINAEGuard& operator=(const SFINAEGuard&) = delete;
    /** @brief Deleted move constructor. @satisfies REQ-CPP23-13-03-L01 */
    SFINAEGuard(SFINAEGuard&&) = delete;
    /** @brief Deleted move assignment operator. @satisfies REQ-CPP23-13-03-L01 */
    SFINAEGuard& operator=(SFINAEGuard&&) = delete;
    /**
     * @brief Restore diagnostics if substitution did not commit.
     * @satisfies REQ-CPP23-13-03-L01
     */
    ~SFINAEGuard()
    {
        if (!committed_) {
            diag_.restore(snap_);
        }
    }

    /**
     * @brief Retain diagnostics produced inside this guard.
     * @satisfies REQ-CPP23-13-03-L01
     */
    void commit()
    {
        committed_ = true;
    }

private:
    compiler::diag::DiagnosticsEngine& diag_; ///< Target diagnostic sink.
    size_t snap_ { 0 }; ///< Saved error count at entry.
    bool committed_ { false }; ///< True once substitution succeeds.
};

/**
 * @brief Bound type, value, and expression parameter packs for template instantiation.
 * @satisfies REQ-CPP23-13-03-L01
 */
struct PackBindings {
    std::unordered_map<std::string, compiler::parse::Type>
        wideIntegers; ///< Declared 32-bit and 64-bit non-type parameter types.
    std::unordered_map<std::string, std::vector<compiler::parse::Type>>
        typePacks; ///< Expanded type pack arguments by name.
    std::unordered_map<std::string, std::vector<int64_t>> valPacks; ///< Expanded non-type value pack arguments.
    std::unordered_map<std::string, std::vector<std::string>> exprParamPacks; ///< Expanded function parameter names.
    std::unordered_map<std::string, std::string> exprNameRemap; ///< Active element name mapping during pack expansion.
};

/**
 * @brief Check if a bound TemplateParam holds a symbolic non-numeric identifier.
 * @param t Bound template argument type.
 * @return True when t represents a symbolic non-type argument such as a function name.
 * @satisfies REQ-CPP23-13-03-L12
 */
bool isSymbolicNonTypeArg(const compiler::parse::Type& t);

/**
 * @brief Format a Type deterministically for instantiated template cache keys.
 * @param t Resolved Type descriptor.
 * @param ts Optional TypeSystem used to expand canonical function and member-pointer signatures.
 * @return Unique readable type string.
 * @satisfies REQ-CPP23-13-03-L12
 */
std::string formatTypeKey(const compiler::parse::Type& t, const compiler::parse::TypeSystem* ts = nullptr);

/**
 * @brief Strip template argument suffix from an instantiated class or function name.
 * @param instName Qualified instantiated template name.
 * @return Base qualified name without trailing template argument list.
 * @satisfies REQ-CPP23-13-03-L12
 */
std::string stripTemplateSpecializationSuffix(const std::string& instName);

/**
 * @brief Try parsing an encoded integer or boolean literal template argument.
 * @param text Encoded argument text.
 * @param outValue Receives parsed signed 64-bit value on success.
 * @return True when text represents a boolean or integer constant.
 * @satisfies REQ-CPP23-13-03-L12
 */
bool tryParseNonTypeInt(const std::string& text, int64_t& outValue);

/**
 * @brief Parse an encoded integer or boolean literal template argument.
 * @param arg Template argument descriptor.
 * @return Parsed signed 64-bit value, or zero on parse failure.
 * @satisfies REQ-CPP23-13-03-L12
 */
int64_t parseNonTypeInt(const compiler::parse::Type& arg);

/**
 * @brief Compare two resolved template arguments, unifying boolean and integer non-type encodings.
 * @param a First template argument.
 * @param b Second template argument.
 * @return True when both denote the same type or constant value.
 * @satisfies REQ-CPP23-13-03-L12
 */
bool sameTemplateArgOrValue(const compiler::parse::Type& a, const compiler::parse::Type& b);

/**
 * @brief Locate a parameter pack name referenced anywhere inside a pattern type.
 * @param t Pattern Type to inspect.
 * @param packs Active parameter pack bindings.
 * @return Matching pack name, or empty string when none is found.
 * @satisfies REQ-CPP23-13-03-L12
 */
std::string findTypePackName(const compiler::parse::Type& t, const PackBindings& packs);

/**
 * @brief Clone an AST expression with template parameter substitutions.
 * @param expr Source expression AST node.
 * @param typeBindings Active single type parameter bindings.
 * @param valBindings Active non-type value bindings.
 * @param owner TranslationUnit owning newly allocated AST nodes.
 * @param packBindings Optional active parameter pack bindings.
 * @return Newly cloned expression pointer, or nullptr when expr is null.
 * @satisfies REQ-CPP23-13-03-L13
 */
compiler::parse::Expr* cloneExpr(const compiler::parse::Expr* expr,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
    const std::unordered_map<std::string, int64_t>& valBindings, compiler::parse::TranslationUnit* owner,
    const PackBindings* packBindings = nullptr);

/**
 * @brief Clone an AST statement with template parameter substitutions.
 * @param stmt Source statement AST node.
 * @param typeBindings Active single type parameter bindings.
 * @param valBindings Active non-type value bindings.
 * @param owner TranslationUnit owning newly allocated AST nodes.
 * @param packBindings Optional active parameter pack bindings.
 * @return Newly cloned statement pointer, or nullptr when stmt is null.
 * @satisfies REQ-CPP23-13-03-L13
 */
compiler::parse::Stmt* cloneStmt(const compiler::parse::Stmt* stmt,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
    const std::unordered_map<std::string, int64_t>& valBindings, compiler::parse::TranslationUnit* owner,
    const PackBindings* packBindings = nullptr);

/**
 * @brief Substitute template parameter bindings into a Type.
 * @param t Pattern Type.
 * @param typeBindings Map from template parameter name to concrete Type.
 * @param packs Optional active parameter pack bindings.
 * @param valBindings Optional non-type value bindings for expression NTTP cloning.
 * @param owner Optional TranslationUnit owning cloned AST nodes.
 * @return Substituted Type.
 * @satisfies REQ-CPP23-13-03-L13
 */
compiler::parse::Type substituteType(const compiler::parse::Type& t,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings, const PackBindings* packs = nullptr,
    // clean-allow: CC-008 (clang-format keeps packs default on previous line)
    const std::unordered_map<std::string, int64_t>* valBindings = nullptr,
    // clean-allow: CC-008 (clang-format keeps packs default on previous line)
    compiler::parse::TranslationUnit* owner = nullptr);

/**
 * @brief Substitute and expand parameter pack arguments inside a template argument list.
 * @param patternArgs Uninstantiated template argument list.
 * @param typeBindings Bound single template type parameters.
 * @param packs Optional active pack bindings.
 * @param valBindings Optional non-type value bindings for expression NTTP cloning.
 * @param owner Optional TranslationUnit owning cloned AST nodes.
 * @return Substituted and expanded template argument vector.
 * @satisfies REQ-CPP23-13-03-L13
 */
std::vector<compiler::parse::Type> expandTypeList(const std::vector<compiler::parse::Type>& patternArgs,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings, const PackBindings* packs = nullptr,
    // clean-allow: CC-008 (clang-format keeps packs default on previous line)
    const std::unordered_map<std::string, int64_t>* valBindings = nullptr,
    // clean-allow: CC-008 (clang-format keeps packs default on previous line)
    compiler::parse::TranslationUnit* owner = nullptr);

/**
 * @brief Collapse lvalue and rvalue references on substitution per ISO C++23 §9.3.4.3.
 * @param bound Substituted argument type that carries optional reference flags.
 * @param pattern Original pattern type that adds optional reference qualifiers.
 * @param out Output type receiving collapsed reference flags.
 * @satisfies REQ-CPP23-13-03-L13
 */
void applyReferenceCollapsing(
    const compiler::parse::Type& bound, const compiler::parse::Type& pattern, compiler::parse::Type& out);

/**
 * @brief Find the index of a named template parameter inside params.
 * @param params Declared template parameters.
 * @param name Target parameter identifier.
 * @return Zero-based index, or params.size() when absent.
 * @satisfies REQ-CPP23-13-03-L13
 */
size_t findTemplateParamIndex(const std::vector<compiler::parse::TemplateParam>& params, const std::string& name);

/**
 * @brief Match a template specialisation pattern type against a concrete argument type.
 * @param pattern Pattern Type from specialisation header.
 * @param concrete Concrete resolved Type argument.
 * @param params Declared template parameters of the specialisation.
 * @param outBindings Accumulated bindings from template parameter name to concrete Type.
 * @param structs Optional struct table for matching nested template specialisation arguments.
 * @param typeSystem Optional TypeSystem for canonical equality checks.
 * @param outPacks Optional output pack bindings for nested pack patterns.
 * @return True if pattern matches concrete cleanly.
 * @satisfies REQ-CPP23-13-03-L02
 */
// clean-allow: CC-002 (shared internal template helper signature)
bool matchPatternType(const compiler::parse::Type& pattern, const compiler::parse::Type& concrete,
    const std::vector<compiler::parse::TemplateParam>& params,
    std::unordered_map<std::string, compiler::parse::Type>& outBindings,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs = nullptr,
    const compiler::parse::TypeSystem* typeSystem = nullptr, PackBindings* outPacks = nullptr);

/// @cond INTERNAL
/**
 * @brief Retain the declared integer type during substitution [temp.arg.nontype].
 * @param param Template parameter with its declared type.
 * @param types Bindings for earlier type parameters.
 * @param packs Active substitution metadata.
 * @satisfies REQ-CPP23-13-03-L01
 */
inline void bindWideInteger(const compiler::parse::TemplateParam& param,
    const std::unordered_map<std::string, compiler::parse::Type>& types, PackBindings& packs)
{
    if (param.isTypeParam || param.isAutoNTTP) {
        return;
    }
    const decltype(types.end()) bound = types.find(param.nonType.structName);
    const compiler::parse::Type& type = bound == types.end() ? param.nonType : bound->second;
    if (type.isIntegral() && (type.scalarSizeBytes() >= 4u)) {
        packs.wideIntegers[param.name] = type;
    }
}

inline void bindSingleTemplateArg(const compiler::parse::TemplateParam& param, const compiler::parse::Type& arg,
    std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
    std::unordered_map<std::string, int64_t>& valBindings)
{
    typeBindings[param.name] = arg;
    if (!param.isTypeParam) {
        valBindings[param.name] = parseNonTypeInt(arg);
    }
}

inline bool bindVariadicTemplateParams(const std::vector<compiler::parse::TemplateParam>& params,
    const std::vector<compiler::parse::Type>& args,
    std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
    std::unordered_map<std::string, int64_t>& valBindings, PackBindings& packBindings)
{
    const size_t fixedCount = params.size() - 1u;
    if (args.size() < fixedCount) {
        return false;
    }
    for (size_t i = 0u; i < fixedCount; ++i) {
        bindWideInteger(params[i], typeBindings, packBindings);
        bindSingleTemplateArg(params[i], args[i], typeBindings, valBindings);
    }
    std::vector<compiler::parse::Type> tPack;
    std::vector<int64_t> vPack;
    for (size_t i = fixedCount; i < args.size(); ++i) {
        tPack.push_back(args[i]);
        if (!params.back().isTypeParam) {
            vPack.push_back(parseNonTypeInt(args[i]));
        }
    }
    if (params.back().isTypeParam) {
        packBindings.typePacks[params.back().name] = std::move(tPack);
    } else {
        packBindings.valPacks[params.back().name] = std::move(vPack);
    }
    return true;
}

inline bool hasTrailingTemplateDefaults(
    const std::vector<compiler::parse::TemplateParam>& params, size_t suppliedCount, bool appendDefaults)
{
    if (suppliedCount > params.size()) {
        return false;
    }
    if (suppliedCount == params.size()) {
        return true;
    }
    if (!appendDefaults) {
        return false;
    }
    for (size_t i = suppliedCount; i < params.size(); ++i) {
        if (!params[i].hasDefault) {
            return false;
        }
    }
    return true;
}

struct BindDefaultCtx {
    std::vector<compiler::parse::Type>& args;
    std::unordered_map<std::string, compiler::parse::Type>& typeBindings;
    std::unordered_map<std::string, int64_t>& valBindings;
    PackBindings& packBindings;
    compiler::parse::TranslationUnit* owner;
};

template <typename DefaultResolver, typename ValResolver>
inline bool bindDefaultTemplateArg(const compiler::parse::TemplateParam& param, BindDefaultCtx& ctx,
    DefaultResolver&& defaultResolver, ValResolver&& valResolver)
{
    if (!param.isTypeParam && (param.defaultExpr != nullptr)) {
        int64_t defVal = 0;
        if (!valResolver(param.defaultExpr, ctx.typeBindings, ctx.valBindings, defVal)) {
            return false;
        }
        compiler::parse::Type defT;
        defT.base       = compiler::parse::BaseTypeKind::TemplateParam;
        defT.structName = std::to_string(defVal);
        bindSingleTemplateArg(param, defT, ctx.typeBindings, ctx.valBindings);
        ctx.args.push_back(std::move(defT));
        return true;
    }
    const compiler::parse::Type subDef
        = substituteType(param.defaultType, ctx.typeBindings, &ctx.packBindings, &ctx.valBindings, ctx.owner);
    if (subDef.structName.starts_with("__dependent_failure::")) {
        return false;
    }
    const bool needsRes = subDef.hasTemplateArgs || !subDef.templateArgs.empty() || !subDef.memberTypeName.empty();
    compiler::parse::Type defT = defaultResolver(subDef);
    if (needsRes && (!defT.memberTypeName.empty() || defT.hasTemplateArgs)) {
        return false;
    }
    bindSingleTemplateArg(param, defT, ctx.typeBindings, ctx.valBindings);
    ctx.args.push_back(std::move(defT));
    return true;
}
/// @endcond

/**
 * @brief Bind explicit and default template arguments into type, value, and pack maps.
 * @tparam DefaultResolver Callable resolving substituted default template type arguments.
 * @tparam ValResolver Callable evaluating default non-type template argument expressions.
 * @param params Declared template parameter list.
 * @param args Supplied template argument list (appended with defaults when enabled).
 * @param typeBindings Output map of bound type parameters.
 * @param valBindings Output map of bound non-type integer values.
 * @param packBindings Output parameter pack bindings.
 * @param appendDefaults True to fill trailing parameters from default arguments.
 * @param defaultResolver Resolver callback for default type arguments.
 * @param valResolver Resolver callback for default non-type expressions.
 * @param owner Optional TranslationUnit owning cloned AST nodes.
 * @return True when all parameters bind without conflict.
 * @satisfies REQ-CPP23-13-03-L14
 */
template <typename DefaultResolver, typename ValResolver>
// clean-allow: CC-002 (shared internal template helper signature)
bool bindTemplateParams(const std::vector<compiler::parse::TemplateParam>& params,
    std::vector<compiler::parse::Type>& args, std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
    std::unordered_map<std::string, int64_t>& valBindings, PackBindings& packBindings, bool appendDefaults,
    DefaultResolver&& defaultResolver, ValResolver&& valResolver, compiler::parse::TranslationUnit* owner = nullptr)
{
    if (!params.empty() && params.back().isParameterPack) {
        return bindVariadicTemplateParams(params, args, typeBindings, valBindings, packBindings);
    }
    if (!hasTrailingTemplateDefaults(params, args.size(), appendDefaults)) {
        return false;
    }
    for (size_t i = 0u; i < args.size(); ++i) {
        bindWideInteger(params[i], typeBindings, packBindings);
        bindSingleTemplateArg(params[i], args[i], typeBindings, valBindings);
    }
    BindDefaultCtx ctx { args, typeBindings, valBindings, packBindings, owner };
    for (size_t i = args.size(); i < params.size(); ++i) {
        bindWideInteger(params[i], typeBindings, packBindings);
        if (!bindDefaultTemplateArg(params[i], ctx, defaultResolver, valResolver)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Check if a function declaration accepts a given call argument count with pack parameters.
 * @param fn Candidate templated function declaration.
 * @param argCount Call-site argument count.
 * @return True when argCount satisfies parameter arity.
 * @satisfies REQ-CPP23-13-03-L02
 */
bool matchesTemplateFnArity(const compiler::parse::FunctionDecl* fn, size_t argCount);

/**
 * @brief Deduce template parameters by matching one parameter pattern against one argument type.
 * @param pt Parameter pattern type.
 * @param argType Concrete call argument type.
 * @param isLValueArg True when the call argument expression is an lvalue.
 * @param fnParams Declared template parameters of the candidate function template.
 * @param typeParamNames Set of type template parameter names.
 * @param tpNames Set of all template parameter names.
 * @param deducedMap Accumulated deduced bindings.
 * @param structs Optional struct table for nested specialisation matching.
 * @param allTemplates Optional list of registered templates for alias lookup.
 * @param inTemplateArgList True when recursing inside a template argument list.
 * @return True when deduction succeeds without conflict.
 * @satisfies REQ-CPP23-13-03-L02
 */
bool deducePatternAgainstArgType(const compiler::parse::Type& pt, compiler::parse::Type argType, bool isLValueArg,
    const std::vector<compiler::parse::TemplateParam>& fnParams, const std::unordered_set<std::string>& typeParamNames,
    const std::unordered_set<std::string>& tpNames, std::unordered_map<std::string, compiler::parse::Type>& deducedMap,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs,
    const std::vector<compiler::parse::TemplateDecl*>* allTemplates, bool inTemplateArgList = false);

/**
 * @brief Deduce function template arguments from resolved argument types and value categories.
 * @param td Candidate function template declaration.
 * @param explicitArgs Explicitly provided template arguments.
 * @param argTypes Resolved call argument types.
 * @param argLValues Value-category flags for each call argument.
 * @param outTemplateArgs Output vector of deduced and explicit template arguments.
 * @param structs Optional registered struct table.
 * @param allTemplates Optional list of registered templates.
 * @return True when all required template parameters deduce consistently.
 * @satisfies REQ-CPP23-13-03-L02
 */
bool deduceFunctionTemplateFromTypes(const compiler::parse::TemplateDecl* td,
    const std::vector<compiler::parse::Type>& explicitArgs, const std::vector<compiler::parse::Type>& argTypes,
    const std::vector<bool>& argLValues, std::vector<compiler::parse::Type>& outTemplateArgs,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs,
    const std::vector<compiler::parse::TemplateDecl*>* allTemplates = nullptr);

/**
 * @brief Deduce function template arguments directly from call argument AST expressions.
 * @param td Candidate function template declaration.
 * @param explicitArgs Explicitly provided template arguments.
 * @param callArgs Call argument AST expressions.
 * @param outTemplateArgs Output vector of deduced and explicit template arguments.
 * @param structs Optional registered struct table.
 * @param allTemplates Optional list of registered templates.
 * @return True when deduction succeeds.
 * @satisfies REQ-CPP23-13-03-L02
 */
bool deduceFunctionTemplateArgs(const compiler::parse::TemplateDecl* td,
    const std::vector<compiler::parse::Type>& explicitArgs, const std::vector<compiler::parse::Expr*>& callArgs,
    std::vector<compiler::parse::Type>& outTemplateArgs,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs = nullptr,
    const std::vector<compiler::parse::TemplateDecl*>* allTemplates              = nullptr);

/**
 * @brief Synthesise placeholder parameter types for template A and test template B deduction.
 * @param srcTemplate Template supplying synthesized argument types.
 * @param targetTemplate Template that tries deduction from synthesized parameters.
 * @param structs Registered struct table.
 * @return True when targetTemplate is at least as general as srcTemplate on src parameters.
 * @satisfies REQ-CPP23-13-03-L03
 */
bool canDeduceTemplateFromTemplate(const compiler::parse::TemplateDecl* srcTemplate,
    const compiler::parse::TemplateDecl* targetTemplate,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs);

/**
 * @brief Check if function template lhs is strictly more specialised than rhs.
 * @param lhs First candidate function template.
 * @param rhs Second candidate function template.
 * @param structs Registered struct table.
 * @return True when lhs parameters match rhs only in reverse (lhs strictly more specialised).
 * @satisfies REQ-CPP23-13-03-L03
 */
bool isMoreSpecializedFunctionTemplate(const compiler::parse::TemplateDecl* lhs,
    const compiler::parse::TemplateDecl* rhs,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs);

/**
 * @brief Check if class template partial specialisation lhs is strictly more specialised than rhs.
 * @param lhs First candidate partial specialisation.
 * @param rhs Second candidate partial specialisation.
 * @param structs Registered struct table.
 * @return True when rhs matches synthesized lhs specialisation args while lhs rejects rhs args.
 * @satisfies REQ-CPP23-13-03-L03
 */
bool isMoreSpecializedPartialSpec(const compiler::parse::TemplateDecl* lhs, const compiler::parse::TemplateDecl* rhs,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>* structs);

/// @cond INTERNAL
inline void adjustExpandedArrayParam(compiler::parse::Type& t)
{
    // [ISO/IEC 14882:2024 §9.3.4.6] Adjust non-reference array parameter T[N] to pointer T*.
    if (!t.isReference && t.isArray()) {
        t.arrayLength = 0;
        t.arrayLengthParam.clear();
        t.arrayLengthExpr = nullptr;
        ++t.pointerDepth;
        t.canonicalType = compiler::parse::QualType {};
    }
}
/// @endcond

/**
 * @brief Expand parameter packs inside a function declaration parameter list.
 * @tparam ResolveFn Callable normalising substituted parameter types.
 * @param srcParams Original uninstantiated function parameters.
 * @param typeBindings Active single type parameter bindings.
 * @param packBindings Active parameter pack bindings (receives expanded expression param names).
 * @param outParams Output expanded ParamDecl vector.
 * @param outTypes Output expanded parameter Type vector.
 * @param resolveFn Resolver callback applied to each substituted parameter type.
 * @param valBindings Optional non-type value bindings.
 * @param owner Optional translation unit owning canonical TypeSystem.
 * @satisfies REQ-CPP23-13-03-L15
 */
template <typename ResolveFn>
// clean-allow: CC-002 (shared internal template helper signature)
void expandFunctionParams(const std::vector<compiler::parse::ParamDecl>& srcParams,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings, PackBindings& packBindings,
    std::vector<compiler::parse::ParamDecl>& outParams, std::vector<compiler::parse::Type>& outTypes,
    ResolveFn&& resolveFn, const std::unordered_map<std::string, int64_t>* valBindings = nullptr,
    compiler::parse::TranslationUnit* owner = nullptr)
{
    outParams.clear();
    outTypes.clear();
    for (const compiler::parse::ParamDecl& p : srcParams) {
        if (p.isPackExpansion) {
            const std::string packName                            = findTypePackName(p.richType, packBindings);
            const decltype((packBindings.typePacks).end()) packIt = packBindings.typePacks.find(packName);
            std::vector<std::string> expandedNames;
            if (packIt != packBindings.typePacks.end()) {
                for (size_t k = 0; k < packIt->second.size(); ++k) {
                    auto localTypes      = typeBindings;
                    localTypes[packName] = packIt->second[k];
                    const compiler::parse::Type sub
                        = resolveFn(substituteType(p.richType, localTypes, &packBindings, valBindings, owner));
                    compiler::parse::ParamDecl cp = p;
                    cp.isPackExpansion            = false;
                    cp.name                       = p.name + "__pack_" + std::to_string(k);
                    cp.richType                   = sub;
                    adjustExpandedArrayParam(cp.richType);
                    cp.type = cp.richType.toTypeKind();
                    expandedNames.push_back(cp.name);
                    outTypes.push_back(cp.richType);
                    outParams.push_back(std::move(cp));
                }
            }
            if (!p.name.empty()) {
                packBindings.exprParamPacks[p.name] = std::move(expandedNames);
            }
            continue;
        }
        compiler::parse::ParamDecl cp = p;
        cp.richType = resolveFn(substituteType(p.richType, typeBindings, &packBindings, valBindings, owner));
        adjustExpandedArrayParam(cp.richType);
        cp.type = cp.richType.toTypeKind();
        outTypes.push_back(cp.richType);
        outParams.push_back(std::move(cp));
    }
}

/**
 * @brief Check if an analysed expression subtree uses only noexcept operations.
 * @param expr Analysed candidate expression in a compound requirement.
 * @return True when expr cannot throw an exception.
 * @satisfies REQ-CPP23-13-03-L03
 */
bool isExprNoexcept(const compiler::parse::Expr* expr);

/**
 * @brief Check if an expression references any bound parameter pack and return pack length.
 * @param expr Expression pattern subtree.
 * @param packs Active parameter pack bindings.
 * @param outPackLen Receives pack element count when found.
 * @return True when at least one bound pack appears inside expr.
 * @satisfies REQ-CPP23-13-03-L03
 */
bool findPackLengthInExpr(const compiler::parse::Expr* expr, const PackBindings& packs, size_t& outPackLen);

/**
 * @brief Bind element k of every pack whose length equals packLen into per-element maps.
 * @param k Active element index inside pack.
 * @param packLen Target pack length.
 * @param typeBindings Outer single type bindings.
 * @param valBindings Outer single value bindings.
 * @param packBindings Outer pack bindings.
 * @param outTypes Output per-element type bindings.
 * @param outVals Output per-element value bindings.
 * @param outPacks Output per-element pack remap state.
 * @satisfies REQ-CPP23-13-03-L16
 */
void bindPackElement(size_t k, size_t packLen,
    const std::unordered_map<std::string, compiler::parse::Type>& typeBindings,
    const std::unordered_map<std::string, int64_t>& valBindings, const PackBindings& packBindings,
    std::unordered_map<std::string, compiler::parse::Type>& outTypes, std::unordered_map<std::string, int64_t>& outVals,
    PackBindings& outPacks);

/**
 * @brief Check if a Type or any nested template argument carries a __dependent_failure marker.
 * @param t Type descriptor to inspect.
 * @return True when any part of t represents a failed dependent lookup.
 * @satisfies REQ-CPP23-13-03-L16
 */
bool hasDependentFailure(const compiler::parse::Type& t);

/**
 * @brief Check if an AST expression depends on any template parameter.
 * @param expr Expression AST node.
 * @param tparams Active template parameter names.
 * @return True when expression depends on a template parameter or this.
 * @satisfies REQ-CPP23-13-03-L16
 */
bool isExprDependent(const compiler::parse::Expr* expr, const std::unordered_set<std::string>& tparams);

/**
 * @brief Register a resolved struct method signature and constructor alias without duplicating overloads.
 * @param sema Active semantic analyser.
 * @param method Resolved method declaration.
 * @param expected Resolved parameter types.
 */
void registerStructMethodOverload(
    Sema& sema, compiler::parse::FunctionDecl* method, std::vector<compiler::parse::Type> expected);

} // namespace detail
} // namespace compiler::sema
