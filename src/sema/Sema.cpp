/**
 * @file Sema.cpp
 * @brief Semantic analysis, template instantiation, constexpr evaluation, and struct layout.
 */
#include "compiler/sema/Sema.hpp"

#include <algorithm>
#include <charconv>
#include <memory>
#include <queue>
#include <unordered_set>

namespace compiler {

namespace {

    /**
     * @brief Check if a resolved Type can participate in scalar arithmetic or pointer operations.
     * @param t Type descriptor.
     * @return True for scalar integers, booleans, enums, pointers, and nullptr_t.
     */
    bool isScalarOrPointer(const Type& t)
    {
        Type u = t;
        u.isReference = false;
        return !u.isArray()
            && (u.isPointer() || u.isIntegral() || u.isFloatingPoint()
                || u.base == BaseTypeKind::Enum || u.base == BaseTypeKind::NullPtr);
    }

    /**
     * @brief Compute usual arithmetic conversion type for two scalar operands.
     * @param lhs Left operand type.
     * @param rhs Right operand type.
     * @return Common promoted Type.
     */
    Type promoteScalarTypes(const Type& lhs, const Type& rhs)
    {
        auto decayIfArray = [](const Type& t) -> Type {
            if (t.isArray() && t.pointerDepth == 0) {
                Type out = t;
                out.arrayLength = 0;
                out.pointerDepth = 1;
                return out;
            }
            return t;
        };
        const Type dLhs = decayIfArray(lhs);
        const Type dRhs = decayIfArray(rhs);
        if (dLhs.isPointer()) {
            return dLhs;
        }
        if (dRhs.isPointer()) {
            return dRhs;
        }
        // [ISO/IEC 14882:2024 §7.4] Floating-point usual arithmetic conversions.
        if (lhs.isFloatingPoint() || rhs.isFloatingPoint()) {
            if (lhs.base == BaseTypeKind::Float64 || rhs.base == BaseTypeKind::Float64) {
                return Type::fromTypeKind(TypeKind::Float64);
            }
            return Type::fromTypeKind(TypeKind::Float32);
        }
        const uint64_t lsz = lhs.scalarSizeBytes();
        const uint64_t rsz = rhs.scalarSizeBytes();
        if (lsz == 8 || rsz == 8) {
            Type out { };
            if ((lsz == 8 && lhs.isUnsigned()) || (rsz == 8 && rhs.isUnsigned())) {
                out.base = BaseTypeKind::UInt64;
            } else {
                out.base = BaseTypeKind::Int64;
            }
            return out;
        }
        Type out { };
        if ((lsz == 4 && lhs.isUnsigned()) || (rsz == 4 && rhs.isUnsigned())) {
            out.base = BaseTypeKind::UInt32;
        } else {
            out.base = BaseTypeKind::Int32;
        }
        return out;
    }

    /**
     * @brief Format a Type deterministically for instantiated template cache keys.
     * @param t Resolved Type descriptor.
     * @return Unique readable type string.
     */
    std::string formatTypeKey(const Type& t)
    {
        if (t.base == BaseTypeKind::TemplateParam) {
            return t.structName;
        }
        std::string s;
        if (t.isPointeeConst || (t.pointerDepth == 0 && t.isConst)) {
            s.append("const ");
        }
        switch (t.base) {
        case BaseTypeKind::Void:
            s.append("void");
            break;
        case BaseTypeKind::Bool:
            s.append("bool");
            break;
        case BaseTypeKind::Int8:
            s.append("int8");
            break;
        case BaseTypeKind::UInt8:
            s.append("uint8");
            break;
        case BaseTypeKind::Int16:
            s.append("int16");
            break;
        case BaseTypeKind::UInt16:
            s.append("uint16");
            break;
        case BaseTypeKind::Int32:
            s.append("int32");
            break;
        case BaseTypeKind::UInt32:
            s.append("uint32");
            break;
        case BaseTypeKind::Int64:
            s.append("int64");
            break;
        case BaseTypeKind::UInt64:
            s.append("uint64");
            break;
        case BaseTypeKind::Float32:
            s.append("float");
            break;
        case BaseTypeKind::Float64:
            s.append("double");
            break;
        case BaseTypeKind::LongDouble:
            s.append("long double");
            break;
        case BaseTypeKind::Char8:
            s.append("char8_t");
            break;
        case BaseTypeKind::Char16:
            s.append("char16_t");
            break;
        case BaseTypeKind::Char32:
            s.append("char32_t");
            break;
        case BaseTypeKind::Wchar:
            s.append("wchar_t");
            break;
        case BaseTypeKind::NullPtr:
            s.append("nullptr_t");
            break;
        case BaseTypeKind::Struct:
        case BaseTypeKind::Enum:
            s.append(t.structName);
            break;
        case BaseTypeKind::TemplateParam:
            s.append(t.structName);
            break;
        case BaseTypeKind::Auto:
            s.append("auto");
            break;
        case BaseTypeKind::Function:
            s.append("fn");
            break;
        case BaseTypeKind::MemberPointer:
            s.append("memptr");
            break;
        }
        for (uint8_t i = 0; i < t.pointerDepth; ++i) {
            s.push_back('*');
        }
        if (t.isReference) {
            s.push_back('&');
        }
        return s;
    }

    /**
     * @brief Bound type, value, and expression parameter packs for template instantiation.
     */
    struct PackBindings {
        std::unordered_map<std::string, std::vector<Type>> typePacks; ///< Expanded type pack arguments by name.
        std::unordered_map<std::string, std::vector<int64_t>> valPacks; ///< Expanded non-type value pack arguments.
        std::unordered_map<std::string, std::vector<std::string>> exprParamPacks; ///< Expanded function parameter names.
        std::unordered_map<std::string, std::string> exprNameRemap; ///< Active element name mapping during pack expansion.
    };

    /**
     * @brief Parse an encoded integer or boolean literal template argument.
     * @param arg Template argument descriptor.
     * @return Parsed signed 64-bit value, or 0 on parse failure.
     */
    int64_t parseNonTypeInt(const Type& arg)
    {
        if (arg.structName == "true") {
            return 1;
        }
        if (arg.structName == "false" || arg.structName.empty()) {
            return 0;
        }
        int64_t val = 0;
        const char* begin = arg.structName.data();
        const char* end = begin + arg.structName.size();
        const auto fc = std::from_chars(begin, end, val);
        if (fc.ec != std::errc() || fc.ptr != end) {
            return 0;
        }
        return val;
    }

    /**
     * @brief Locate the first bound type pack name referenced inside a Type pattern.
     * @param t Pattern type descriptor.
     * @param packs Active pack bindings.
     * @return Matching type pack name, or empty string when none appears.
     */
    std::string findTypePackName(const Type& t, const PackBindings& packs)
    {
        if (packs.typePacks.contains(t.structName)) {
            return t.structName;
        }
        for (const Type& arg : t.templateArgs) {
            const std::string found = findTypePackName(arg, packs);
            if (!found.empty()) {
                return found;
            }
        }
        return "";
    }

    Type substituteType(
        const Type& t,
        const std::unordered_map<std::string, Type>& typeBindings,
        const PackBindings* packs = nullptr);

    /**
     * @brief Substitute and expand parameter pack arguments inside a template argument list.
     * @param patternArgs Uninstantiated template argument list.
     * @param typeBindings Bound single template type parameters.
     * @param packs Optional active pack bindings.
     * @return Substituted and expanded template argument vector.
     */
    std::vector<Type> expandTypeList(
        const std::vector<Type>& patternArgs,
        const std::unordered_map<std::string, Type>& typeBindings,
        const PackBindings* packs)
    {
        std::vector<Type> expanded;
        for (const Type& arg : patternArgs) {
            if (arg.isPackExpansion && packs != nullptr) {
                const std::string packName = findTypePackName(arg, *packs);
                const auto packIt = packs->typePacks.find(packName);
                if (packIt != packs->typePacks.end()) {
                    for (const Type& elem : packIt->second) {
                        auto localTypes = typeBindings;
                        localTypes[packName] = elem;
                        Type item = arg;
                        item.isPackExpansion = false;
                        expanded.push_back(substituteType(item, localTypes, packs));
                    }
                    continue;
                }
            }
            Type item = arg;
            item.isPackExpansion = false;
            expanded.push_back(substituteType(item, typeBindings, packs));
        }
        return expanded;
    }

    /**
     * @brief Substitute template parameter bindings into a Type.
     * @param t Pattern Type.
     * @param typeBindings Map from template parameter name to concrete Type.
     * @param packs Optional active parameter pack bindings.
     * @return Substituted Type.
     */
    Type substituteType(
        const Type& t,
        const std::unordered_map<std::string, Type>& typeBindings,
        const PackBindings* packs)
    {
        if ((t.base == BaseTypeKind::Struct || t.base == BaseTypeKind::TemplateParam) && !t.hasTemplateArgs
            && t.templateArgs.empty()) {
            const auto it = typeBindings.find(t.structName);
            if (it != typeBindings.end()) {
                Type out = it->second;
                out.isPackExpansion = false;
                if (t.pointerDepth > 0) {
                    out.isPointeeConst = out.isPointeeConst || out.isConst || t.isPointeeConst;
                    out.isPointeeVolatile = out.isPointeeVolatile || out.isVolatile || t.isPointeeVolatile;
                    out.isConst = t.isConst;
                    out.isVolatile = t.isVolatile;
                    out.pointerDepth = static_cast<uint8_t>(out.pointerDepth + t.pointerDepth);
                } else {
                    out.isConst = out.isConst || t.isConst;
                    out.isVolatile = out.isVolatile || t.isVolatile;
                    out.isPointeeConst = out.isPointeeConst || t.isPointeeConst;
                    out.isPointeeVolatile = out.isPointeeVolatile || t.isPointeeVolatile;
                }
                out.canonicalType = QualType { };
                out.isReference = out.isReference || t.isReference;
                out.isRvalueRef = out.isRvalueRef || t.isRvalueRef;
                if (t.arrayLength > 0) {
                    out.arrayLength = t.arrayLength;
                }
                if (!t.arrayLengthParam.empty()) {
                    out.arrayLengthParam = t.arrayLengthParam;
                }
                return out;
            }
        }
        Type out = t;
        out.isPackExpansion = false;
        const bool hadArgs = t.hasTemplateArgs || !t.templateArgs.empty();
        out.templateArgs = expandTypeList(t.templateArgs, typeBindings, packs);
        out.hasTemplateArgs = hadArgs;
        return out;
    }

    /**
     * @brief Match a template specialization pattern type against a concrete argument type.
     * @param pattern Pattern Type from specialization header.
     * @param concrete Concrete resolved Type argument.
     * @param params Declared template parameters of the specialization.
     * @param outBindings Accumulated bindings from template parameter name to concrete Type.
     * @return True if pattern matches concrete cleanly.
     */
    bool matchPatternType(
        const Type& pattern,
        const Type& concrete,
        const std::vector<TemplateParam>& params,
        std::unordered_map<std::string, Type>& outBindings)
    {
        auto isTmplParam = [&](const std::string& name) -> bool {
            for (const auto& p : params) {
                if (p.name == name) {
                    return true;
                }
            }
            return false;
        };

        if ((pattern.base == BaseTypeKind::Struct || pattern.base == BaseTypeKind::TemplateParam)
            && isTmplParam(pattern.structName)) {
            // Require qualifiers/pointers on the pattern to be present on concrete.
            if (pattern.pointerDepth > concrete.pointerDepth) {
                return false;
            }
            if (pattern.isReference && !concrete.isReference) {
                return false;
            }
            Type stripped = concrete;
            if (pattern.pointerDepth > 0) {
                stripped.pointerDepth = static_cast<uint8_t>(concrete.pointerDepth - pattern.pointerDepth);
                if (stripped.pointerDepth == 0) {
                    stripped.isConst = concrete.isPointeeConst;
                    stripped.isVolatile = concrete.isPointeeVolatile;
                    stripped.isPointeeConst = false;
                    stripped.isPointeeVolatile = false;
                }
            }
            if (pattern.isReference) {
                stripped.isReference = false;
                stripped.isConst = concrete.isPointeeConst || concrete.isConst;
                stripped.isPointeeConst = false;
            }
            if (pattern.isConst) {
                if (!(stripped.isConst || (stripped.pointerDepth > 0 && stripped.isConst))) {
                    return false;
                }
                stripped.isConst = false;
            }
            if (pattern.isVolatile) {
                if (!stripped.isVolatile) {
                    return false;
                }
                stripped.isVolatile = false;
            }

            const auto existing = outBindings.find(pattern.structName);
            if (existing != outBindings.end()) {
                return existing->second == stripped;
            }
            outBindings[pattern.structName] = stripped;
            return true;
        }

        return pattern == concrete;
    }

    /**
     * @brief Check if an expression references any bound parameter pack and return pack length.
     * @param expr Expression pattern subtree.
     * @param packs Active parameter pack bindings.
     * @param outPackLen Receives pack element count when found.
     * @return True when at least one bound pack appears inside expr.
     */
    bool findPackLengthInExpr(const Expr* expr, const PackBindings& packs, size_t& outPackLen)
    {
        if (expr == nullptr) {
            return false;
        }
        if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
            if (const auto it = packs.exprParamPacks.find(ref->name); it != packs.exprParamPacks.end()) {
                outPackLen = it->second.size();
                return true;
            }
            if (const auto it = packs.valPacks.find(ref->name); it != packs.valPacks.end()) {
                outPackLen = it->second.size();
                return true;
            }
            return false;
        }
        if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr)) {
            for (const auto& vec : qref->scopeTemplateArgs) {
                for (const Type& t : vec) {
                    const std::string pn = findTypePackName(t, packs);
                    if (!pn.empty()) {
                        outPackLen = packs.typePacks.at(pn).size();
                        return true;
                    }
                }
            }
            for (const Type& t : qref->templateArgs) {
                const std::string pn = findTypePackName(t, packs);
                if (!pn.empty()) {
                    outPackLen = packs.typePacks.at(pn).size();
                    return true;
                }
            }
            return false;
        }
        if (const auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
            return findPackLengthInExpr(un->operand, packs, outPackLen);
        }
        if (const auto* inc = dynamic_cast<const IncDecExpr*>(expr)) {
            return findPackLengthInExpr(inc->operand, packs, outPackLen);
        }
        if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
            return findPackLengthInExpr(bin->lhs, packs, outPackLen)
                || findPackLengthInExpr(bin->rhs, packs, outPackLen);
        }
        if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
            return findPackLengthInExpr(tern->condition, packs, outPackLen)
                || findPackLengthInExpr(tern->thenExpr, packs, outPackLen)
                || findPackLengthInExpr(tern->elseExpr, packs, outPackLen);
        }
        if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
            const std::string pn = findTypePackName(cast->targetType, packs);
            if (!pn.empty()) {
                outPackLen = packs.typePacks.at(pn).size();
                return true;
            }
            return findPackLengthInExpr(cast->expr, packs, outPackLen);
        }
        if (const auto* sz = dynamic_cast<const SizeofExpr*>(expr)) {
            if (sz->isType) {
                const std::string pn = findTypePackName(sz->queryType, packs);
                if (!pn.empty()) {
                    outPackLen = packs.typePacks.at(pn).size();
                    return true;
                }
                return false;
            }
            return findPackLengthInExpr(sz->queryExpr, packs, outPackLen);
        }
        if (const auto* al = dynamic_cast<const AlignofExpr*>(expr)) {
            const std::string pn = findTypePackName(al->queryType, packs);
            if (!pn.empty()) {
                outPackLen = packs.typePacks.at(pn).size();
                return true;
            }
            return false;
        }
        if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
            return findPackLengthInExpr(mem->base, packs, outPackLen);
        }
        if (const auto* sub = dynamic_cast<const SubscriptExpr*>(expr)) {
            return findPackLengthInExpr(sub->base, packs, outPackLen)
                || findPackLengthInExpr(sub->index, packs, outPackLen);
        }
        if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
            if (findPackLengthInExpr(call->calleeExpr, packs, outPackLen)) {
                return true;
            }
            for (const Type& t : call->templateArgs) {
                const std::string pn = findTypePackName(t, packs);
                if (!pn.empty()) {
                    outPackLen = packs.typePacks.at(pn).size();
                    return true;
                }
            }
            for (const Expr* a : call->args) {
                if (findPackLengthInExpr(a, packs, outPackLen)) {
                    return true;
                }
            }
            return false;
        }
        if (const auto* il = dynamic_cast<const InitListExpr*>(expr)) {
            for (const Expr* e : il->elements) {
                if (findPackLengthInExpr(e, packs, outPackLen)) {
                    return true;
                }
            }
            return false;
        }
        if (const auto* ne = dynamic_cast<const NewExpr*>(expr)) {
            const std::string pn = findTypePackName(ne->allocType, packs);
            if (!pn.empty()) {
                outPackLen = packs.typePacks.at(pn).size();
                return true;
            }
            for (const Expr* a : ne->args) {
                if (findPackLengthInExpr(a, packs, outPackLen)) {
                    return true;
                }
            }
            return false;
        }
        if (const auto* pe = dynamic_cast<const PackExpansionExpr*>(expr)) {
            return findPackLengthInExpr(pe->pattern, packs, outPackLen);
        }
        return false;
    }

    /**
     * @brief Query element count of a named type, value, or expression pack.
     * @param packName Parameter pack identifier.
     * @param packs Active parameter pack bindings.
     * @param outSize Receives pack length when found.
     * @return True if packName names a bound pack.
     */
    bool lookupPackSize(const std::string& packName, const PackBindings& packs, size_t& outSize)
    {
        if (const auto it = packs.typePacks.find(packName); it != packs.typePacks.end()) {
            outSize = it->second.size();
            return true;
        }
        if (const auto it = packs.valPacks.find(packName); it != packs.valPacks.end()) {
            outSize = it->second.size();
            return true;
        }
        if (const auto it = packs.exprParamPacks.find(packName); it != packs.exprParamPacks.end()) {
            outSize = it->second.size();
            return true;
        }
        return false;
    }

    Stmt* cloneStmt(
        const Stmt* stmt,
        const std::unordered_map<std::string, Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings,
        TranslationUnit* owner,
        const PackBindings* packBindings = nullptr);

    Expr* cloneExpr(
        const Expr* expr,
        const std::unordered_map<std::string, Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings,
        TranslationUnit* owner,
        const PackBindings* packBindings = nullptr);

    /**
     * @brief Clone an argument expression list while expanding any PackExpansionExpr items.
     * @param exprs Source expression pointers.
     * @param typeBindings Active single type parameter bindings.
     * @param valBindings Active single value parameter bindings.
     * @param packBindings Optional active parameter pack bindings.
     * @param owner TranslationUnit owning synthesized AST nodes.
     * @return Cloned and expanded expression pointer vector.
     */
    std::vector<Expr*> expandExprList(
        const std::vector<Expr*>& exprs,
        const std::unordered_map<std::string, Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings,
        const PackBindings* packBindings,
        TranslationUnit* owner)
    {
        std::vector<Expr*> out;
        for (const Expr* e : exprs) {
            if (const auto* pe = dynamic_cast<const PackExpansionExpr*>(e); pe != nullptr && packBindings != nullptr) {
                size_t packLen = 0;
                if (findPackLengthInExpr(pe->pattern, *packBindings, packLen)) {
                    for (size_t k = 0; k < packLen; ++k) {
                        auto localTypes = typeBindings;
                        auto localVals = valBindings;
                        PackBindings localPacks = *packBindings;
                        for (const auto& [name, vec] : packBindings->typePacks) {
                            if (vec.size() == packLen) {
                                localTypes[name] = vec[k];
                            }
                        }
                        for (const auto& [name, vec] : packBindings->valPacks) {
                            if (vec.size() == packLen) {
                                localVals[name] = vec[k];
                            }
                        }
                        for (const auto& [name, vec] : packBindings->exprParamPacks) {
                            if (vec.size() == packLen) {
                                localPacks.exprNameRemap[name] = vec[k];
                            }
                        }
                        out.push_back(cloneExpr(pe->pattern, localTypes, localVals, owner, &localPacks));
                    }
                    continue;
                }
            }
            out.push_back(cloneExpr(e, typeBindings, valBindings, owner, packBindings));
        }
        return out;
    }

    /**
     * @brief Clone an Expr AST subtree while substituting template type and value parameters.
     * @param expr Source expression.
     * @param typeBindings Type parameter map.
     * @param valBindings Non-type parameter integer map.
     * @param owner TranslationUnit owning newly allocated AST nodes.
     * @param packBindings Optional active parameter pack bindings.
     * @return Cloned Expr pointer.
     */
    Expr* cloneExpr(
        const Expr* expr,
        const std::unordered_map<std::string, Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings,
        TranslationUnit* owner,
        const PackBindings* packBindings)
    {
        if (expr == nullptr) {
            return nullptr;
        }
        auto keep = [&](std::unique_ptr<Expr> ptr) -> Expr* {
            auto* raw = ptr.get();
            owner->synthesizedNodes.push_back(std::move(ptr));
            return raw;
        };

        if (const auto* il = dynamic_cast<const IntLiteralExpr*>(expr)) {
            auto n = std::make_unique<IntLiteralExpr>(*il);
            return keep(std::move(n));
        }
        if (const auto* fl = dynamic_cast<const FloatLiteralExpr*>(expr)) {
            return keep(std::make_unique<FloatLiteralExpr>(*fl));
        }
        if (const auto* bl = dynamic_cast<const BoolLiteralExpr*>(expr)) {
            return keep(std::make_unique<BoolLiteralExpr>(*bl));
        }
        if (const auto* nl = dynamic_cast<const NullLiteralExpr*>(expr)) {
            return keep(std::make_unique<NullLiteralExpr>(*nl));
        }
        if (const auto* sl = dynamic_cast<const StringLiteralExpr*>(expr)) {
            return keep(std::make_unique<StringLiteralExpr>(*sl));
        }
        if (const auto* te = dynamic_cast<const ThisExpr*>(expr)) {
            return keep(std::make_unique<ThisExpr>(*te));
        }
        if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
            if (packBindings != nullptr) {
                const auto rit = packBindings->exprNameRemap.find(ref->name);
                if (rit != packBindings->exprNameRemap.end()) {
                    auto n = std::make_unique<DeclRefExpr>(*ref);
                    n->name = rit->second;
                    return keep(std::move(n));
                }
            }
            const auto vit = valBindings.find(ref->name);
            if (vit != valBindings.end()) {
                auto n = std::make_unique<IntLiteralExpr>();
                n->location = ref->location;
                n->value = vit->second;
                return keep(std::move(n));
            }
            return keep(std::make_unique<DeclRefExpr>(*ref));
        }
        if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr)) {
            auto n = std::make_unique<QualifiedRefExpr>(*qref);
            n->scopeHasTemplateArgs.resize(n->scopeTemplateArgs.size(), false);
            for (size_t i = 0; i < n->scopeTemplateArgs.size(); ++i) {
                const bool had = (i < qref->scopeHasTemplateArgs.size() && qref->scopeHasTemplateArgs[i])
                    || !qref->scopeTemplateArgs[i].empty();
                n->scopeTemplateArgs[i] = expandTypeList(qref->scopeTemplateArgs[i], typeBindings, packBindings);
                n->scopeHasTemplateArgs[i] = had;
            }
            const bool hadTerm = qref->hasTemplateArgs || !qref->templateArgs.empty();
            n->templateArgs = expandTypeList(qref->templateArgs, typeBindings, packBindings);
            n->hasTemplateArgs = hadTerm;
            return keep(std::move(n));
        }
        if (const auto* pe = dynamic_cast<const PackExpansionExpr*>(expr)) {
            return cloneExpr(pe->pattern, typeBindings, valBindings, owner, packBindings);
        }
        if (const auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
            auto n = std::make_unique<UnaryExpr>(*un);
            n->operand = cloneExpr(un->operand, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* inc = dynamic_cast<const IncDecExpr*>(expr)) {
            auto n = std::make_unique<IncDecExpr>(*inc);
            n->operand = cloneExpr(inc->operand, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
            auto n = std::make_unique<BinaryExpr>(*bin);
            n->lhs = cloneExpr(bin->lhs, typeBindings, valBindings, owner, packBindings);
            n->rhs = cloneExpr(bin->rhs, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
            auto n = std::make_unique<TernaryExpr>(*tern);
            n->condition = cloneExpr(tern->condition, typeBindings, valBindings, owner, packBindings);
            n->thenExpr = cloneExpr(tern->thenExpr, typeBindings, valBindings, owner, packBindings);
            n->elseExpr = cloneExpr(tern->elseExpr, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
            auto n = std::make_unique<CastExpr>(*cast);
            n->targetType = substituteType(cast->targetType, typeBindings, packBindings);
            n->expr = cloneExpr(cast->expr, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* sz = dynamic_cast<const SizeofExpr*>(expr)) {
            auto n = std::make_unique<SizeofExpr>(*sz);
            if (sz->isPackSize && packBindings != nullptr) {
                size_t packSize = 0;
                if (lookupPackSize(sz->packName, *packBindings, packSize)) {
                    n->computedSize = static_cast<uint64_t>(packSize);
                }
                return keep(std::move(n));
            }
            n->queryType = substituteType(sz->queryType, typeBindings, packBindings);
            n->queryExpr = cloneExpr(sz->queryExpr, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* al = dynamic_cast<const AlignofExpr*>(expr)) {
            auto n = std::make_unique<AlignofExpr>(*al);
            n->queryType = substituteType(al->queryType, typeBindings, packBindings);
            return keep(std::move(n));
        }
        if (const auto* off = dynamic_cast<const OffsetofExpr*>(expr)) {
            auto n = std::make_unique<OffsetofExpr>(*off);
            n->targetType = substituteType(off->targetType, typeBindings, packBindings);
            return keep(std::move(n));
        }
        if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
            auto n = std::make_unique<MemberExpr>(*mem);
            n->base = cloneExpr(mem->base, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* sub = dynamic_cast<const SubscriptExpr*>(expr)) {
            auto n = std::make_unique<SubscriptExpr>(*sub);
            n->base = cloneExpr(sub->base, typeBindings, valBindings, owner, packBindings);
            n->index = cloneExpr(sub->index, typeBindings, valBindings, owner, packBindings);
            for (Expr*& idx : n->indices) {
                idx = cloneExpr(idx, typeBindings, valBindings, owner, packBindings);
            }
            if (!n->indices.empty() && n->index == nullptr) {
                n->index = n->indices[0];
            }
            return keep(std::move(n));
        }
        if (const auto* ad = dynamic_cast<const AutoDecayExpr*>(expr)) {
            auto n = std::make_unique<AutoDecayExpr>(*ad);
            n->operand = cloneExpr(ad->operand, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* fe = dynamic_cast<const FoldExpr*>(expr)) {
            auto n = std::make_unique<FoldExpr>(*fe);
            n->init = cloneExpr(fe->init, typeBindings, valBindings, owner, packBindings);
            n->pattern = cloneExpr(fe->pattern, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
            if (call->args.empty() && call->templateArgs.empty() && !call->hasTemplateArgs) {
                const auto tit = typeBindings.find(call->callee);
                if (tit != typeBindings.end()) {
                    if (tit->second.base == BaseTypeKind::Struct && tit->second.pointerDepth == 0) {
                        auto n = std::make_unique<CallExpr>(*call);
                        n->callee = tit->second.structName;
                        if (auto* ref = dynamic_cast<const DeclRefExpr*>(call->calleeExpr)) {
                            auto rcopy = std::make_unique<DeclRefExpr>(*ref);
                            rcopy->name = tit->second.structName;
                            n->calleeExpr = keep(std::move(rcopy));
                        } else {
                            n->calleeExpr = cloneExpr(call->calleeExpr, typeBindings, valBindings, owner, packBindings);
                        }
                        return keep(std::move(n));
                    }
                    auto zero = std::make_unique<IntLiteralExpr>();
                    zero->location = call->location;
                    zero->value = 0;
                    Expr* zeroRaw = keep(std::move(zero));
                    auto castNode = std::make_unique<CastExpr>();
                    castNode->location = call->location;
                    castNode->kind = CastKind::Static;
                    castNode->targetType = tit->second;
                    castNode->expr = zeroRaw;
                    return keep(std::move(castNode));
                }
            }
            auto n = std::make_unique<CallExpr>(*call);
            n->calleeExpr = cloneExpr(call->calleeExpr, typeBindings, valBindings, owner, packBindings);
            n->templateArgs = expandTypeList(call->templateArgs, typeBindings, packBindings);
            n->hasTemplateArgs = call->hasTemplateArgs || !call->templateArgs.empty();
            n->args = expandExprList(call->args, typeBindings, valBindings, packBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* dc = dynamic_cast<const DynamicCastExpr*>(expr)) {
            auto n = std::make_unique<DynamicCastExpr>(*dc);
            n->targetType = substituteType(dc->targetType, typeBindings, packBindings);
            n->expr = cloneExpr(dc->expr, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* ti = dynamic_cast<const TypeidExpr*>(expr)) {
            auto n = std::make_unique<TypeidExpr>(*ti);
            n->queryType = substituteType(ti->queryType, typeBindings, packBindings);
            n->queryExpr = cloneExpr(ti->queryExpr, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* th = dynamic_cast<const ThrowExpr*>(expr)) {
            auto n = std::make_unique<ThrowExpr>(*th);
            n->value = cloneExpr(th->value, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* ne = dynamic_cast<const NewExpr*>(expr)) {
            auto n = std::make_unique<NewExpr>(*ne);
            n->allocType = substituteType(ne->allocType, typeBindings, packBindings);
            n->arrayCount = cloneExpr(ne->arrayCount, typeBindings, valBindings, owner, packBindings);
            n->args = expandExprList(ne->args, typeBindings, valBindings, packBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* de = dynamic_cast<const DeleteExpr*>(expr)) {
            auto n = std::make_unique<DeleteExpr>(*de);
            n->operand = cloneExpr(de->operand, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* rq = dynamic_cast<const RequiresExpr*>(expr)) {
            auto n = std::make_unique<RequiresExpr>(*rq);
            for (ParamDecl& p : n->params) {
                p.richType = substituteType(p.richType, typeBindings, packBindings);
                p.type = p.richType.toTypeKind();
            }
            for (RequiresRequirement& r : n->requirements) {
                r.expr = cloneExpr(r.expr, typeBindings, valBindings, owner, packBindings);
            }
            return keep(std::move(n));
        }
        if (const auto* il = dynamic_cast<const InitListExpr*>(expr)) {
            auto n = std::make_unique<InitListExpr>(*il);
            n->templateArgs = expandTypeList(il->templateArgs, typeBindings, packBindings);
            n->elements = expandExprList(il->elements, typeBindings, valBindings, packBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* cy = dynamic_cast<const CoYieldExpr*>(expr)) {
            auto n = std::make_unique<CoYieldExpr>(*cy);
            n->value = cloneExpr(cy->value, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* ca = dynamic_cast<const CoAwaitExpr*>(expr)) {
            auto n = std::make_unique<CoAwaitExpr>(*ca);
            n->operand = cloneExpr(ca->operand, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* lam = dynamic_cast<const LambdaExpr*>(expr)) {
            auto n = std::make_unique<LambdaExpr>(*lam);
            for (ParamDecl& p : n->params) {
                p.richType = substituteType(p.richType, typeBindings, packBindings);
                p.type = p.richType.toTypeKind();
            }
            if (n->hasExplicitReturnType) {
                n->returnType = substituteType(n->returnType, typeBindings, packBindings);
            }
            n->body = dynamic_cast<CompoundStmt*>(cloneStmt(lam->body, typeBindings, valBindings, owner, packBindings));
            n->synthesizedStructName.clear();
            return keep(std::move(n));
        }
        return nullptr;
    }

    /**
     * @brief Clone a Stmt AST subtree while substituting template type and value parameters.
     * @param stmt Source statement.
     * @param typeBindings Type parameter map.
     * @param valBindings Non-type parameter integer map.
     * @param owner TranslationUnit owning newly allocated AST nodes.
     * @param packBindings Optional active parameter pack bindings.
     * @return Cloned Stmt pointer.
     */
    Stmt* cloneStmt(
        const Stmt* stmt,
        const std::unordered_map<std::string, Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings,
        TranslationUnit* owner,
        const PackBindings* packBindings)
    {
        if (stmt == nullptr) {
            return nullptr;
        }
        auto keep = [&](std::unique_ptr<Stmt> ptr) -> Stmt* {
            auto* raw = ptr.get();
            owner->synthesizedNodes.push_back(std::move(ptr));
            return raw;
        };

        if (const auto* block = dynamic_cast<const CompoundStmt*>(stmt)) {
            auto n = std::make_unique<CompoundStmt>();
            n->location = block->location;
            for (const Stmt* s : block->statements) {
                n->statements.push_back(cloneStmt(s, typeBindings, valBindings, owner, packBindings));
            }
            return keep(std::move(n));
        }
        if (const auto* vd = dynamic_cast<const VarDeclStmt*>(stmt)) {
            auto n = std::make_unique<VarDeclStmt>(*vd);
            n->richType = substituteType(vd->richType, typeBindings, packBindings);
            n->type = n->richType.toTypeKind();
            n->initializer = cloneExpr(vd->initializer, typeBindings, valBindings, owner, packBindings);
            for (Expr*& e : n->initValues) {
                e = cloneExpr(e, typeBindings, valBindings, owner, packBindings);
            }
            return keep(std::move(n));
        }
        if (const auto* ret = dynamic_cast<const ReturnStmt*>(stmt)) {
            auto n = std::make_unique<ReturnStmt>();
            n->location = ret->location;
            n->value = cloneExpr(ret->value, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* es = dynamic_cast<const ExprStmt*>(stmt)) {
            auto n = std::make_unique<ExprStmt>();
            n->location = es->location;
            n->expr = cloneExpr(es->expr, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
            auto n = std::make_unique<IfStmt>();
            n->location = ifs->location;
            n->isConstexpr = ifs->isConstexpr;
            n->init = cloneStmt(ifs->init, typeBindings, valBindings, owner, packBindings);
            n->condition = cloneExpr(ifs->condition, typeBindings, valBindings, owner, packBindings);
            n->thenBranch = cloneStmt(ifs->thenBranch, typeBindings, valBindings, owner, packBindings);
            n->elseBranch = cloneStmt(ifs->elseBranch, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
            auto n = std::make_unique<WhileStmt>();
            n->location = ws->location;
            n->condition = cloneExpr(ws->condition, typeBindings, valBindings, owner, packBindings);
            n->body = cloneStmt(ws->body, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* dw = dynamic_cast<const DoWhileStmt*>(stmt)) {
            auto n = std::make_unique<DoWhileStmt>();
            n->location = dw->location;
            n->body = cloneStmt(dw->body, typeBindings, valBindings, owner, packBindings);
            n->condition = cloneExpr(dw->condition, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* sw = dynamic_cast<const SwitchStmt*>(stmt)) {
            auto n = std::make_unique<SwitchStmt>();
            n->location = sw->location;
            n->init = cloneStmt(sw->init, typeBindings, valBindings, owner, packBindings);
            n->condition = cloneExpr(sw->condition, typeBindings, valBindings, owner, packBindings);
            for (const SwitchCase& sc : sw->cases) {
                SwitchCase copy = sc;
                copy.value = cloneExpr(sc.value, typeBindings, valBindings, owner, packBindings);
                copy.body.clear();
                for (const Stmt* s : sc.body) {
                    copy.body.push_back(cloneStmt(s, typeBindings, valBindings, owner, packBindings));
                }
                n->cases.push_back(std::move(copy));
            }
            return keep(std::move(n));
        }
        if (const auto* ls = dynamic_cast<const LabelStmt*>(stmt)) {
            auto n = std::make_unique<LabelStmt>();
            n->location = ls->location;
            n->labelName = ls->labelName;
            n->stmt = cloneStmt(ls->stmt, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* gs = dynamic_cast<const GotoStmt*>(stmt)) {
            return keep(std::make_unique<GotoStmt>(*gs));
        }
        if (const auto* rf = dynamic_cast<const RangeForStmt*>(stmt)) {
            auto n = std::make_unique<RangeForStmt>(*rf);
            n->init = cloneStmt(rf->init, typeBindings, valBindings, owner, packBindings);
            n->varType = substituteType(rf->varType, typeBindings, packBindings);
            n->rangeExpr = cloneExpr(rf->rangeExpr, typeBindings, valBindings, owner, packBindings);
            n->body = cloneStmt(rf->body, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* sb = dynamic_cast<const StructuredBindingStmt*>(stmt)) {
            auto n = std::make_unique<StructuredBindingStmt>(*sb);
            n->declType = substituteType(sb->declType, typeBindings, packBindings);
            n->initializer = cloneExpr(sb->initializer, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* as = dynamic_cast<const AssumeStmt*>(stmt)) {
            auto n = std::make_unique<AssumeStmt>(*as);
            n->condition = cloneExpr(as->condition, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* ud = dynamic_cast<const UsingDecl*>(stmt)) {
            return keep(std::make_unique<UsingDecl>(*ud));
        }
        if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
            auto n = std::make_unique<ForStmt>();
            n->location = fs->location;
            n->init = cloneStmt(fs->init, typeBindings, valBindings, owner, packBindings);
            n->condition = cloneExpr(fs->condition, typeBindings, valBindings, owner, packBindings);
            n->increment = cloneExpr(fs->increment, typeBindings, valBindings, owner, packBindings);
            n->body = cloneStmt(fs->body, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* bs = dynamic_cast<const BreakStmt*>(stmt)) {
            return keep(std::make_unique<BreakStmt>(*bs));
        }
        if (const auto* cs = dynamic_cast<const ContinueStmt*>(stmt)) {
            return keep(std::make_unique<ContinueStmt>(*cs));
        }
        if (const auto* sa = dynamic_cast<const StaticAssertDecl*>(stmt)) {
            auto n = std::make_unique<StaticAssertDecl>(*sa);
            n->condition = cloneExpr(sa->condition, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* ic = dynamic_cast<const IfConstevalStmt*>(stmt)) {
            auto n = std::make_unique<IfConstevalStmt>();
            n->location = ic->location;
            n->isNegated = ic->isNegated;
            n->constevalBranch = cloneStmt(ic->constevalBranch, typeBindings, valBindings, owner, packBindings);
            n->runtimeBranch = cloneStmt(ic->runtimeBranch, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* ts = dynamic_cast<const TryStmt*>(stmt)) {
            auto n = std::make_unique<TryStmt>();
            n->location = ts->location;
            n->tryBody = cloneStmt(ts->tryBody, typeBindings, valBindings, owner, packBindings);
            for (const CatchClause& cc : ts->catches) {
                CatchClause copy = cc;
                copy.catchType = substituteType(cc.catchType, typeBindings, packBindings);
                copy.body = cloneStmt(cc.body, typeBindings, valBindings, owner, packBindings);
                n->catches.push_back(std::move(copy));
            }
            return keep(std::move(n));
        }
        if (const auto* asms = dynamic_cast<const AsmStmt*>(stmt)) {
            auto n = std::make_unique<AsmStmt>(*asms);
            for (auto& op : n->outputs) {
                op.expr = cloneExpr(op.expr, typeBindings, valBindings, owner, packBindings);
            }
            for (auto& op : n->inputs) {
                op.expr = cloneExpr(op.expr, typeBindings, valBindings, owner, packBindings);
            }
            return keep(std::move(n));
        }
        if (const auto* cr = dynamic_cast<const CoReturnStmt*>(stmt)) {
            auto n = std::make_unique<CoReturnStmt>(*cr);
            n->value = cloneExpr(cr->value, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        return nullptr;
    }

    /**
     * @brief Bind ordered concrete template arguments against fixed and variadic template parameters.
     * @param params Declared template parameters.
     * @param args Concrete template argument list (may append defaulted trailing types).
     * @param typeBindings Output map for type parameter bindings.
     * @param valBindings Output map for non-type integer parameter bindings.
     * @param packBindings Output pack bindings for variadic parameter packs.
     * @param appendDefaults True to populate missing trailing parameters using default arguments.
     * @param defaultResolver Callback resolving substituted default Type arguments.
     * @return True when argument counts and packs bind cleanly.
     */
    template <typename DefaultResolver>
    bool bindTemplateParams(
        const std::vector<TemplateParam>& params,
        std::vector<Type>& args,
        std::unordered_map<std::string, Type>& typeBindings,
        std::unordered_map<std::string, int64_t>& valBindings,
        PackBindings& packBindings,
        bool appendDefaults,
        DefaultResolver&& defaultResolver)
    {
        if (!params.empty() && params.back().isParameterPack) {
            const size_t fixedCount = params.size() - 1;
            if (args.size() < fixedCount) {
                return false;
            }
            for (size_t i = 0; i < fixedCount; ++i) {
                if (params[i].isTypeParam) {
                    typeBindings[params[i].name] = args[i];
                } else {
                    typeBindings[params[i].name] = args[i];
                    valBindings[params[i].name] = parseNonTypeInt(args[i]);
                }
            }
            std::vector<Type> tPack;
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

        if (args.size() > params.size()) {
            return false;
        }
        if (args.size() < params.size()) {
            if (!appendDefaults) {
                return false;
            }
            for (size_t i = args.size(); i < params.size(); ++i) {
                if (!params[i].hasDefault) {
                    return false;
                }
            }
        }
        for (size_t i = 0; i < args.size(); ++i) {
            if (params[i].isTypeParam) {
                typeBindings[params[i].name] = args[i];
            } else {
                typeBindings[params[i].name] = args[i];
                valBindings[params[i].name] = parseNonTypeInt(args[i]);
            }
        }
        for (size_t i = args.size(); i < params.size(); ++i) {
            Type defT = defaultResolver(substituteType(params[i].defaultType, typeBindings));
            typeBindings[params[i].name] = defT;
            args.push_back(std::move(defT));
        }
        return true;
    }

    /**
     * @brief Check if a function declaration accepts a given call argument count with pack parameters.
     * @param fn Candidate templated function declaration.
     * @param argCount Call-site argument count.
     * @return True when argCount satisfies parameter arity.
     */
    bool matchesTemplateFnArity(const FunctionDecl* fn, size_t argCount)
    {
        if (fn == nullptr) {
            return false;
        }
        size_t nonPack = 0;
        bool hasPack = false;
        for (const ParamDecl& p : fn->params) {
            if (p.isPackExpansion) {
                hasPack = true;
            } else {
                ++nonPack;
            }
        }
        return hasPack ? (argCount >= nonPack) : (argCount == nonPack);
    }

    /**
     * @brief Deduce template arguments from one call argument type against one parameter pattern.
     * @param pt Uninstantiated parameter Type.
     * @param callArgType Call-site argument Type.
     * @param outType Output deduced Type.
     * @return True if pattern structure matches callArgType.
     */
    bool stripPatternForDeduction(const Type& pt, Type callArgType, Type& outType)
    {
        callArgType.isReference = false;
        callArgType.isConst = false;
        if (pt.pointerDepth > 0 && callArgType.isArray() && callArgType.pointerDepth + 1 >= pt.pointerDepth) {
            callArgType.arrayLength = 0;
            callArgType.pointerDepth = static_cast<uint8_t>(callArgType.pointerDepth + 1 - pt.pointerDepth);
            callArgType.isPointeeConst = false;
            outType = std::move(callArgType);
            return true;
        }
        if (!pt.isReference && pt.pointerDepth == 0 && callArgType.isArray()) {
            callArgType.arrayLength = 0;
            callArgType.pointerDepth = 1;
            callArgType.isPointeeConst = false;
            outType = std::move(callArgType);
            return true;
        }
        if (pt.pointerDepth == 0 || callArgType.pointerDepth >= pt.pointerDepth) {
            callArgType.pointerDepth = static_cast<uint8_t>(callArgType.pointerDepth - pt.pointerDepth);
            if (pt.pointerDepth > 0) {
                callArgType.isPointeeConst = false;
            }
            outType = std::move(callArgType);
            return true;
        }
        return false;
    }

    /**
     * @brief Deduce all template arguments for a candidate function template call.
     * @param td Candidate template declaration.
     * @param explicitArgs Explicit template arguments provided at the call site.
     * @param callArgs Call-site expression arguments.
     * @param outTemplateArgs Output template argument list on deduction success.
     * @return True when deduction succeeds.
     */
    bool deduceFunctionTemplateArgs(
        const TemplateDecl* td,
        const std::vector<Type>& explicitArgs,
        const std::vector<Expr*>& callArgs,
        std::vector<Type>& outTemplateArgs,
        const std::unordered_map<std::string, StructDecl*>* structs = nullptr)
    {
        if (td == nullptr || td->templatedFunction == nullptr) {
            return false;
        }
        const FunctionDecl* fn = td->templatedFunction;
        const bool hasTPack = !td->params.empty() && td->params.back().isParameterPack;
        if (!hasTPack) {
            if (td->params.size() < explicitArgs.size() || fn->params.size() != callArgs.size()) {
                return false;
            }
            if (td->params.size() == explicitArgs.size()) {
                outTemplateArgs = explicitArgs;
                return true;
            }
            std::unordered_map<std::string, Type> deducedMap;
            std::unordered_set<std::string> tpNames;
            std::unordered_set<std::string> typeParamNames;
            for (const TemplateParam& tp : td->params) {
                tpNames.insert(tp.name);
                if (tp.isTypeParam) {
                    typeParamNames.insert(tp.name);
                }
            }
            for (size_t i = 0; i < explicitArgs.size(); ++i) {
                deducedMap.emplace(td->params[i].name, explicitArgs[i]);
            }
            for (size_t k = 0; k < fn->params.size(); ++k) {
                const Type& pt = fn->params[k].richType;
                if ((pt.base == BaseTypeKind::TemplateParam || pt.base == BaseTypeKind::Struct)
                    && tpNames.contains(pt.structName)
                    && !deducedMap.contains(pt.structName)) {
                    Type deduced;
                    if (stripPatternForDeduction(pt, callArgs[k]->richType, deduced)) {
                        deducedMap.emplace(pt.structName, std::move(deduced));
                    }
                } else if (!pt.templateArgs.empty() && callArgs[k]->richType.base == BaseTypeKind::Struct
                    && structs != nullptr) {
                    const auto sit = structs->find(callArgs[k]->richType.structName);
                    if (sit != structs->end() && sit->second != nullptr
                        && sit->second->templateSpecArgs.size() == pt.templateArgs.size()) {
                        for (size_t j = 0; j < pt.templateArgs.size(); ++j) {
                            const Type& patArg = pt.templateArgs[j];
                            if ((patArg.base == BaseTypeKind::TemplateParam || patArg.base == BaseTypeKind::Struct)
                                && typeParamNames.contains(patArg.structName)
                                && !deducedMap.contains(patArg.structName)) {
                                Type deducedArg;
                                if (stripPatternForDeduction(patArg, sit->second->templateSpecArgs[j], deducedArg)) {
                                    deducedMap.emplace(patArg.structName, std::move(deducedArg));
                                }
                            }
                        }
                    }
                }
            }
            outTemplateArgs.clear();
            outTemplateArgs.reserve(td->params.size());
            for (const TemplateParam& tp : td->params) {
                const auto dit = deducedMap.find(tp.name);
                if (dit == deducedMap.end()) {
                    return false;
                }
                outTemplateArgs.push_back(dit->second);
            }
            return true;
        }

        const size_t fixedT = td->params.size() - 1;
        size_t fnPackIdx = fn->params.size();
        for (size_t i = 0; i < fn->params.size(); ++i) {
            if (fn->params[i].isPackExpansion) {
                fnPackIdx = i;
                break;
            }
        }
        if (fnPackIdx == fn->params.size()) {
            if (fn->params.size() != callArgs.size() || explicitArgs.size() < fixedT) {
                return false;
            }
            outTemplateArgs = explicitArgs;
            return true;
        }
        if (callArgs.size() < fnPackIdx) {
            return false;
        }

        std::unordered_map<std::string, Type> deducedMap;
        std::unordered_set<std::string> fixedNames;
        for (size_t i = 0; i < fixedT; ++i) {
            fixedNames.insert(td->params[i].name);
        }
        const size_t boundExplicitFixed = std::min(explicitArgs.size(), fixedT);
        for (size_t i = 0; i < boundExplicitFixed; ++i) {
            deducedMap.emplace(td->params[i].name, explicitArgs[i]);
        }
        for (size_t k = 0; k < fnPackIdx; ++k) {
            const Type& pt = fn->params[k].richType;
            if ((pt.base == BaseTypeKind::TemplateParam || pt.base == BaseTypeKind::Struct)
                && fixedNames.contains(pt.structName)
                && !deducedMap.contains(pt.structName)) {
                Type deduced;
                if (stripPatternForDeduction(pt, callArgs[k]->richType, deduced)) {
                    deducedMap.emplace(pt.structName, std::move(deduced));
                }
            }
        }
        outTemplateArgs.clear();
        for (size_t i = 0; i < fixedT; ++i) {
            const auto dit = deducedMap.find(td->params[i].name);
            if (dit == deducedMap.end()) {
                return false;
            }
            outTemplateArgs.push_back(dit->second);
        }

        const size_t explicitPackCount = explicitArgs.size() > fixedT ? (explicitArgs.size() - fixedT) : 0;
        const size_t packArgCount = callArgs.size() - fnPackIdx;
        if (explicitPackCount > packArgCount) {
            return false;
        }
        for (size_t i = fixedT; i < explicitArgs.size(); ++i) {
            outTemplateArgs.push_back(explicitArgs[i]);
        }
        const Type& packParamType = fn->params[fnPackIdx].richType;
        for (size_t k = explicitPackCount; k < packArgCount; ++k) {
            Type deduced;
            if (!stripPatternForDeduction(packParamType, callArgs[fnPackIdx + k]->richType, deduced)) {
                return false;
            }
            outTemplateArgs.push_back(std::move(deduced));
        }
        return true;
    }

    /**
     * @brief Expand function parameter packs into concrete parameters and register pack names.
     * @param srcParams Source template function parameters.
     * @param typeBindings Active single type parameter bindings.
     * @param packBindings Active parameter pack bindings updated with expanded parameter names.
     * @param outParams Output expanded parameter declarations.
     * @param outTypes Output resolved parameter types.
     * @param resolveFn Callback resolving substituted Type descriptors.
     */
    template <typename ResolveFn>
    void expandFunctionParams(
        const std::vector<ParamDecl>& srcParams,
        const std::unordered_map<std::string, Type>& typeBindings,
        PackBindings& packBindings,
        std::vector<ParamDecl>& outParams,
        std::vector<Type>& outTypes,
        ResolveFn&& resolveFn)
    {
        outParams.clear();
        outTypes.clear();
        for (const ParamDecl& p : srcParams) {
            if (p.isPackExpansion) {
                const std::string packName = findTypePackName(p.richType, packBindings);
                const auto packIt = packBindings.typePacks.find(packName);
                std::vector<std::string> expandedNames;
                if (packIt != packBindings.typePacks.end()) {
                    for (size_t k = 0; k < packIt->second.size(); ++k) {
                        auto localTypes = typeBindings;
                        localTypes[packName] = packIt->second[k];
                        ParamDecl cp = p;
                        cp.isPackExpansion = false;
                        cp.name = p.name + "__pack_" + std::to_string(k);
                        cp.richType = resolveFn(substituteType(p.richType, localTypes, &packBindings));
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
            ParamDecl cp = p;
            cp.richType = resolveFn(substituteType(p.richType, typeBindings, &packBindings));
            cp.type = cp.richType.toTypeKind();
            outTypes.push_back(cp.richType);
            outParams.push_back(std::move(cp));
        }
    }

    /**
     * @brief Check struct pointer initializer compatibility including derived-to-base conversions.
     * @param targetType Destination pointer type descriptor.
     * @param initType Initializer pointer type descriptor.
     * @param isDerived Predicate testing derived-to-base inheritance.
     * @return True if initialization is compatible under C++23 pointer rules.
     */
    template <typename DerivedFn>
    bool isCompatibleStructPtrInit(const Type& targetType, const Type& initType, DerivedFn&& isDerived)
    {
        if (!targetType.isPointer() || targetType.base != BaseTypeKind::Struct
            || !initType.isPointer() || initType.base != BaseTypeKind::Struct) {
            return true;
        }
        if (targetType.pointerDepth != initType.pointerDepth) {
            return false;
        }
        if (targetType.structName == initType.structName) {
            return true;
        }
        return targetType.pointerDepth == 1 && isDerived(initType.structName, targetType.structName);
    }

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
        std::shared_ptr<NormalizedConstraintNode> left; ///< Left child for Conj or Disj.
        std::shared_ptr<NormalizedConstraintNode> right; ///< Right child for Conj or Disj.
    };

    /**
     * @brief Expand a constraint expression into conjunction/disjunction normal form.
     * @param expr Constraint AST node.
     * @param concepts Known concept definitions by name.
     * @param depth Recursion depth limit guard.
     * @return Root normalized constraint node.
     */
    std::shared_ptr<NormalizedConstraintNode> normalizeConstraintNode(
        const Expr* expr,
        const std::unordered_map<std::string, ConceptDecl*>& concepts,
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
                node->left = normalizeConstraintNode(bin->lhs, concepts, depth + 1);
                node->right = normalizeConstraintNode(bin->rhs, concepts, depth + 1);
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
                return normalizeConstraintNode(it->second->constraintExpr, concepts, depth + 1);
            }
        }
        auto atom = std::make_shared<NormalizedConstraintNode>();
        atom->kind = NormalizedConstraintNode::Kind::Atom;
        atom->atom = expr;
        return atom;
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
        return lhs->atom != nullptr && lhs->atom == rhs->atom;
    }

    /**
     * @brief Check if an AST expression depends on any template parameter.
     * @param expr Expression AST node.
     * @param tparams Active template parameter names.
     * @return True when expression depends on a template parameter or this.
     */
    bool isExprDependent(const Expr* expr, const std::unordered_set<std::string>& tparams)
    {
        if (expr == nullptr) {
            return false;
        }
        if (dynamic_cast<const ThisExpr*>(expr) != nullptr) {
            return true;
        }
        if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
            return tparams.contains(ref->name);
        }
        if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr)) {
            for (const std::string& s : qref->scopes) {
                if (tparams.contains(s)) {
                    return true;
                }
            }
            for (const Type& t : qref->templateArgs) {
                if (t.base == BaseTypeKind::TemplateParam || tparams.contains(t.structName)) {
                    return true;
                }
            }
            return tparams.contains(qref->name);
        }
        if (const auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
            return isExprDependent(un->operand, tparams);
        }
        if (const auto* inc = dynamic_cast<const IncDecExpr*>(expr)) {
            return isExprDependent(inc->operand, tparams);
        }
        if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
            return isExprDependent(bin->lhs, tparams) || isExprDependent(bin->rhs, tparams);
        }
        if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
            return isExprDependent(tern->condition, tparams)
                || isExprDependent(tern->thenExpr, tparams)
                || isExprDependent(tern->elseExpr, tparams);
        }
        if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
            return (cast->targetType.base == BaseTypeKind::TemplateParam)
                || tparams.contains(cast->targetType.structName)
                || isExprDependent(cast->expr, tparams);
        }
        if (const auto* sz = dynamic_cast<const SizeofExpr*>(expr)) {
            if (sz->isPackSize) {
                return true;
            }
            return sz->isType
                ? (sz->queryType.base == BaseTypeKind::TemplateParam || tparams.contains(sz->queryType.structName))
                : isExprDependent(sz->queryExpr, tparams);
        }
        if (const auto* off = dynamic_cast<const OffsetofExpr*>(expr)) {
            return off->targetType.base == BaseTypeKind::TemplateParam || tparams.contains(off->targetType.structName);
        }
        if (dynamic_cast<const PackExpansionExpr*>(expr) != nullptr) {
            return true;
        }
        if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
            return isExprDependent(mem->base, tparams);
        }
        if (const auto* sub = dynamic_cast<const SubscriptExpr*>(expr)) {
            return isExprDependent(sub->base, tparams) || isExprDependent(sub->index, tparams);
        }
        if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
            if (isExprDependent(call->calleeExpr, tparams)) {
                return true;
            }
            for (const Type& t : call->templateArgs) {
                if (t.base == BaseTypeKind::TemplateParam || tparams.contains(t.structName)) {
                    return true;
                }
            }
            for (const Expr* a : call->args) {
                if (isExprDependent(a, tparams)) {
                    return true;
                }
            }
            return tparams.contains(call->callee);
        }
        return false;
    }

    /**
     * @brief Scan an expression subtree for co_await or co_yield keywords.
     * @param expr Input AST expression.
     * @return True when any descendant node uses coroutine suspension.
     */
    bool containsCoroutineExpr(const Expr* expr)
    {
        if (expr == nullptr) {
            return false;
        }
        if (dynamic_cast<const CoAwaitExpr*>(expr) != nullptr
            || dynamic_cast<const CoYieldExpr*>(expr) != nullptr) {
            return true;
        }
        if (const auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
            return containsCoroutineExpr(un->operand);
        }
        if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
            return containsCoroutineExpr(bin->lhs) || containsCoroutineExpr(bin->rhs);
        }
        if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
            return containsCoroutineExpr(tern->condition)
                || containsCoroutineExpr(tern->thenExpr)
                || containsCoroutineExpr(tern->elseExpr);
        }
        if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
            for (const Expr* a : call->args) {
                if (containsCoroutineExpr(a)) {
                    return true;
                }
            }
        }
        if (const auto* init = dynamic_cast<const InitListExpr*>(expr)) {
            for (const Expr* e : init->elements) {
                if (containsCoroutineExpr(e)) {
                    return true;
                }
            }
        }
        return false;
    }

    /**
     * @brief Scan a statement subtree for coroutine keywords (co_await, co_yield, co_return).
     * @param stmt Input AST statement.
     * @return True when any descendant node is a coroutine keyword.
     */
    bool containsCoroutineOps(const Stmt* stmt)
    {
        if (stmt == nullptr) {
            return false;
        }
        if (dynamic_cast<const CoReturnStmt*>(stmt) != nullptr) {
            return true;
        }
        if (const auto* blk = dynamic_cast<const CompoundStmt*>(stmt)) {
            for (const Stmt* s : blk->statements) {
                if (containsCoroutineOps(s)) {
                    return true;
                }
            }
            return false;
        }
        if (const auto* vd = dynamic_cast<const VarDeclStmt*>(stmt)) {
            return containsCoroutineExpr(vd->initializer);
        }
        if (const auto* es = dynamic_cast<const ExprStmt*>(stmt)) {
            return containsCoroutineExpr(es->expr);
        }
        if (const auto* ret = dynamic_cast<const ReturnStmt*>(stmt)) {
            return containsCoroutineExpr(ret->value);
        }
        if (const auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
            return containsCoroutineExpr(ifs->condition)
                || containsCoroutineOps(ifs->thenBranch)
                || containsCoroutineOps(ifs->elseBranch);
        }
        if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
            return containsCoroutineExpr(ws->condition) || containsCoroutineOps(ws->body);
        }
        if (const auto* dw = dynamic_cast<const DoWhileStmt*>(stmt)) {
            return containsCoroutineOps(dw->body) || containsCoroutineExpr(dw->condition);
        }
        if (const auto* sw = dynamic_cast<const SwitchStmt*>(stmt)) {
            if (containsCoroutineExpr(sw->condition)) {
                return true;
            }
            for (const SwitchCase& sc : sw->cases) {
                for (const Stmt* s : sc.body) {
                    if (containsCoroutineOps(s)) {
                        return true;
                    }
                }
            }
            return false;
        }
        if (const auto* ls = dynamic_cast<const LabelStmt*>(stmt)) {
            return containsCoroutineOps(ls->stmt);
        }
        if (const auto* rf = dynamic_cast<const RangeForStmt*>(stmt)) {
            return containsCoroutineExpr(rf->rangeExpr) || containsCoroutineOps(rf->body);
        }
        if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
            return containsCoroutineOps(fs->init) || containsCoroutineExpr(fs->condition)
                || containsCoroutineExpr(fs->increment) || containsCoroutineOps(fs->body);
        }
        return false;
    }

    /**
     * @brief Collect all label identifiers inside a function body and reject duplicates.
     * @param stmt Current statement subtree.
     * @param outLabels Set of seen label names.
     * @param diag Diagnostic sink.
     * @return True when all labels are unique.
     */
    bool collectLabelsInStmt(const Stmt* stmt, std::unordered_set<std::string>& outLabels, DiagnosticsEngine& diag)
    {
        if (stmt == nullptr) {
            return true;
        }
        if (const auto* ls = dynamic_cast<const LabelStmt*>(stmt)) {
            if (!outLabels.insert(ls->labelName).second) {
                diag.emitError(DiagnosticId::DuplicateDeclaration, ls->location, ls->labelName);
                return false;
            }
            return collectLabelsInStmt(ls->stmt, outLabels, diag);
        }
        if (const auto* blk = dynamic_cast<const CompoundStmt*>(stmt)) {
            for (const Stmt* s : blk->statements) {
                if (!collectLabelsInStmt(s, outLabels, diag)) {
                    return false;
                }
            }
        } else if (const auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
            return collectLabelsInStmt(ifs->thenBranch, outLabels, diag)
                && collectLabelsInStmt(ifs->elseBranch, outLabels, diag);
        } else if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
            return collectLabelsInStmt(ws->body, outLabels, diag);
        } else if (const auto* dw = dynamic_cast<const DoWhileStmt*>(stmt)) {
            return collectLabelsInStmt(dw->body, outLabels, diag);
        } else if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
            return collectLabelsInStmt(fs->body, outLabels, diag);
        } else if (const auto* rf = dynamic_cast<const RangeForStmt*>(stmt)) {
            return collectLabelsInStmt(rf->body, outLabels, diag);
        } else if (const auto* sw = dynamic_cast<const SwitchStmt*>(stmt)) {
            for (const SwitchCase& sc : sw->cases) {
                for (const Stmt* s : sc.body) {
                    if (!collectLabelsInStmt(s, outLabels, diag)) {
                        return false;
                    }
                }
            }
        } else if (const auto* ts = dynamic_cast<const TryStmt*>(stmt)) {
            if (!collectLabelsInStmt(ts->tryBody, outLabels, diag)) {
                return false;
            }
            for (const CatchClause& cc : ts->catches) {
                if (!collectLabelsInStmt(cc.body, outLabels, diag)) {
                    return false;
                }
            }
        }
        return true;
    }

    /**
     * @brief Map BinaryOp to its overloaded C++ operator function name.
     * @param op Binary operator kind.
     * @return Operator function name such as "operator+", or empty if non-overloadable.
     */
    std::string binaryOpToOperatorName(BinaryOp op)
    {
        switch (op) {
        case BinaryOp::Add:
            return "operator+";
        case BinaryOp::Sub:
            return "operator-";
        case BinaryOp::Mul:
            return "operator*";
        case BinaryOp::Div:
            return "operator/";
        case BinaryOp::Mod:
            return "operator%";
        case BinaryOp::BitAnd:
            return "operator&";
        case BinaryOp::BitOr:
            return "operator|";
        case BinaryOp::BitXor:
            return "operator^";
        case BinaryOp::Shl:
            return "operator<<";
        case BinaryOp::Shr:
            return "operator>>";
        case BinaryOp::Eq:
            return "operator==";
        case BinaryOp::Ne:
            return "operator!=";
        case BinaryOp::Lt:
            return "operator<";
        case BinaryOp::Le:
            return "operator<=";
        case BinaryOp::Gt:
            return "operator>";
        case BinaryOp::Ge:
            return "operator>=";
        case BinaryOp::Spaceship:
            return "operator<=>";
        case BinaryOp::ArrowStar:
            return "operator->*";
        case BinaryOp::LogicalAnd:
            return "operator&&";
        case BinaryOp::LogicalOr:
            return "operator||";
        case BinaryOp::Comma:
            return "operator,";
        case BinaryOp::CompoundAdd:
            return "operator+=";
        case BinaryOp::CompoundSub:
            return "operator-=";
        case BinaryOp::CompoundMul:
            return "operator*=";
        case BinaryOp::CompoundDiv:
            return "operator/=";
        case BinaryOp::CompoundMod:
            return "operator%=";
        case BinaryOp::CompoundBitAnd:
            return "operator&=";
        case BinaryOp::CompoundBitOr:
            return "operator|=";
        case BinaryOp::CompoundBitXor:
            return "operator^=";
        case BinaryOp::CompoundShl:
            return "operator<<=";
        case BinaryOp::CompoundShr:
            return "operator>>=";
        case BinaryOp::Assign:
            return "operator=";
        default:
            return "";
        }
    }

    /**
     * @brief Collect free identifier names referenced inside a lambda body for default captures.
     * @param expr Expression subtree inside lambda body.
     * @param bound Names bound by lambda parameters or inner local declarations.
     * @param outFree Ordered list of distinct free identifier names.
     * @param seenFree Membership set preventing duplicate entries.
     */
    void collectFreeVarsInExpr(
        const Expr* expr,
        const std::unordered_set<std::string>& bound,
        std::vector<std::string>& outFree,
        std::unordered_set<std::string>& seenFree);

    /**
     * @brief Collect free identifier names referenced across lambda statements.
     * @param stmt Current statement subtree.
     * @param bound Mutable set of locally bound names in the active lambda block.
     * @param outFree Ordered list of distinct free identifier names.
     * @param seenFree Membership set preventing duplicate entries.
     */
    void collectFreeVarsInStmt(
        const Stmt* stmt,
        std::unordered_set<std::string>& bound,
        std::vector<std::string>& outFree,
        std::unordered_set<std::string>& seenFree)
    {
        if (stmt == nullptr) {
            return;
        }
        if (const auto* blk = dynamic_cast<const CompoundStmt*>(stmt)) {
            std::unordered_set<std::string> innerBound = bound;
            for (const Stmt* s : blk->statements) {
                collectFreeVarsInStmt(s, innerBound, outFree, seenFree);
            }
            return;
        }
        if (const auto* vd = dynamic_cast<const VarDeclStmt*>(stmt)) {
            collectFreeVarsInExpr(vd->initializer, bound, outFree, seenFree);
            for (const Expr* e : vd->initValues) {
                collectFreeVarsInExpr(e, bound, outFree, seenFree);
            }
            bound.insert(vd->name);
            return;
        }
        if (const auto* es = dynamic_cast<const ExprStmt*>(stmt)) {
            collectFreeVarsInExpr(es->expr, bound, outFree, seenFree);
            return;
        }
        if (const auto* rs = dynamic_cast<const ReturnStmt*>(stmt)) {
            collectFreeVarsInExpr(rs->value, bound, outFree, seenFree);
            return;
        }
        if (const auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
            collectFreeVarsInExpr(ifs->condition, bound, outFree, seenFree);
            collectFreeVarsInStmt(ifs->thenBranch, bound, outFree, seenFree);
            collectFreeVarsInStmt(ifs->elseBranch, bound, outFree, seenFree);
            return;
        }
        if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
            collectFreeVarsInExpr(ws->condition, bound, outFree, seenFree);
            collectFreeVarsInStmt(ws->body, bound, outFree, seenFree);
            return;
        }
        if (const auto* dw = dynamic_cast<const DoWhileStmt*>(stmt)) {
            collectFreeVarsInStmt(dw->body, bound, outFree, seenFree);
            collectFreeVarsInExpr(dw->condition, bound, outFree, seenFree);
            return;
        }
        if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
            std::unordered_set<std::string> forBound = bound;
            collectFreeVarsInStmt(fs->init, forBound, outFree, seenFree);
            collectFreeVarsInExpr(fs->condition, forBound, outFree, seenFree);
            collectFreeVarsInExpr(fs->increment, forBound, outFree, seenFree);
            collectFreeVarsInStmt(fs->body, forBound, outFree, seenFree);
            return;
        }
        if (const auto* rf = dynamic_cast<const RangeForStmt*>(stmt)) {
            collectFreeVarsInExpr(rf->rangeExpr, bound, outFree, seenFree);
            std::unordered_set<std::string> rfBound = bound;
            rfBound.insert(rf->varName);
            collectFreeVarsInStmt(rf->body, rfBound, outFree, seenFree);
            return;
        }
        if (const auto* sw = dynamic_cast<const SwitchStmt*>(stmt)) {
            collectFreeVarsInExpr(sw->condition, bound, outFree, seenFree);
            std::unordered_set<std::string> swBound = bound;
            for (const SwitchCase& sc : sw->cases) {
                collectFreeVarsInExpr(sc.value, swBound, outFree, seenFree);
                for (const Stmt* s : sc.body) {
                    collectFreeVarsInStmt(s, swBound, outFree, seenFree);
                }
            }
            return;
        }
        if (const auto* ls = dynamic_cast<const LabelStmt*>(stmt)) {
            collectFreeVarsInStmt(ls->stmt, bound, outFree, seenFree);
            return;
        }
        if (const auto* ts = dynamic_cast<const TryStmt*>(stmt)) {
            collectFreeVarsInStmt(ts->tryBody, bound, outFree, seenFree);
            for (const CatchClause& cc : ts->catches) {
                std::unordered_set<std::string> catchBound = bound;
                if (!cc.varName.empty()) {
                    catchBound.insert(cc.varName);
                }
                collectFreeVarsInStmt(cc.body, catchBound, outFree, seenFree);
            }
        }
    }

    /**
     * @brief Collect free identifier names referenced inside a lambda expression subtree.
     * @param expr Current expression node.
     * @param bound Names bound in the enclosing lambda scope.
     * @param outFree Ordered list of distinct free identifier names.
     * @param seenFree Membership set preventing duplicate entries.
     */
    void collectFreeVarsInExpr(
        const Expr* expr,
        const std::unordered_set<std::string>& bound,
        std::vector<std::string>& outFree,
        std::unordered_set<std::string>& seenFree)
    {
        if (expr == nullptr) {
            return;
        }
        if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
            if (!bound.contains(ref->name) && seenFree.insert(ref->name).second) {
                outFree.push_back(ref->name);
            }
            return;
        }
        if (const auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
            collectFreeVarsInExpr(un->operand, bound, outFree, seenFree);
            return;
        }
        if (const auto* inc = dynamic_cast<const IncDecExpr*>(expr)) {
            collectFreeVarsInExpr(inc->operand, bound, outFree, seenFree);
            return;
        }
        if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
            collectFreeVarsInExpr(bin->lhs, bound, outFree, seenFree);
            collectFreeVarsInExpr(bin->rhs, bound, outFree, seenFree);
            return;
        }
        if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
            collectFreeVarsInExpr(tern->condition, bound, outFree, seenFree);
            collectFreeVarsInExpr(tern->thenExpr, bound, outFree, seenFree);
            collectFreeVarsInExpr(tern->elseExpr, bound, outFree, seenFree);
            return;
        }
        if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
            collectFreeVarsInExpr(cast->expr, bound, outFree, seenFree);
            return;
        }
        if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
            collectFreeVarsInExpr(mem->base, bound, outFree, seenFree);
            return;
        }
        if (const auto* sub = dynamic_cast<const SubscriptExpr*>(expr)) {
            collectFreeVarsInExpr(sub->base, bound, outFree, seenFree);
            if (!sub->indices.empty()) {
                for (const Expr* idx : sub->indices) {
                    collectFreeVarsInExpr(idx, bound, outFree, seenFree);
                }
            } else {
                collectFreeVarsInExpr(sub->index, bound, outFree, seenFree);
            }
            return;
        }
        if (const auto* ad = dynamic_cast<const AutoDecayExpr*>(expr)) {
            collectFreeVarsInExpr(ad->operand, bound, outFree, seenFree);
            return;
        }
        if (const auto* fe = dynamic_cast<const FoldExpr*>(expr)) {
            collectFreeVarsInExpr(fe->init, bound, outFree, seenFree);
            collectFreeVarsInExpr(fe->pattern, bound, outFree, seenFree);
            return;
        }
        if (const auto* init = dynamic_cast<const InitListExpr*>(expr)) {
            for (const Expr* e : init->elements) {
                collectFreeVarsInExpr(e, bound, outFree, seenFree);
            }
            return;
        }
        if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
            collectFreeVarsInExpr(call->calleeExpr, bound, outFree, seenFree);
            for (const Expr* a : call->args) {
                collectFreeVarsInExpr(a, bound, outFree, seenFree);
            }
            return;
        }
        if (const auto* ne = dynamic_cast<const NewExpr*>(expr)) {
            collectFreeVarsInExpr(ne->arrayCount, bound, outFree, seenFree);
            for (const Expr* a : ne->args) {
                collectFreeVarsInExpr(a, bound, outFree, seenFree);
            }
            return;
        }
        if (const auto* de = dynamic_cast<const DeleteExpr*>(expr)) {
            collectFreeVarsInExpr(de->operand, bound, outFree, seenFree);
            return;
        }
        if (const auto* lam = dynamic_cast<const LambdaExpr*>(expr)) {
            for (const LambdaCapture& c : lam->captures) {
                if (!bound.contains(c.name) && seenFree.insert(c.name).second) {
                    outFree.push_back(c.name);
                }
            }
            std::unordered_set<std::string> innerBound = bound;
            for (const ParamDecl& p : lam->params) {
                innerBound.insert(p.name);
            }
            collectFreeVarsInStmt(lam->body, innerBound, outFree, seenFree);
        }
    }

} // namespace

Sema::Sema(const TargetInfo& target, DiagnosticsEngine& diagnostics)
    : target_(target)
    , diagnostics_(diagnostics)
{
}

bool Sema::analyze(TranslationUnit* tu)
{
    (void)target_;
    if (tu == nullptr) {
        return false;
    }

    tu_ = tu;
    functions_.clear();
    overloads_.clear();
    globals_.clear();
    constants_.clear();
    aliases_.clear();
    structs_.clear();
    enums_.clear();
    concepts_.clear();
    analyzedFunctions_.clear();
    lambdaCounter_ = 0;
    templates_.clear();
    scopes_.clear();
    blockUsings_.clear();
    scopeGraph_.clear();
    activeNamespaces_.clear();
    activeStruct_.clear();
    loopDepth_ = 0;
    inConstEvalContext_ = false;
    laidOutStructs_.clear();

    // 1. Register concepts and templates.
    for (ConceptDecl* cd : tu->concepts) {
        concepts_[cd->qualifiedName] = cd;
        if (cd->name != cd->qualifiedName && !concepts_.contains(cd->name)) {
            concepts_[cd->name] = cd;
        }
    }
    for (TemplateDecl* tmpl : tu->templates) {
        templates_.push_back(tmpl);
    }

    // 2. Register type aliases.
    for (TypeAliasDecl* alias : tu->aliases) {
        const Type resolved = resolveType(alias->targetType, { });
        aliases_[alias->qualifiedName] = resolved;
        if (alias->name != alias->qualifiedName && !aliases_.contains(alias->name)) {
            aliases_[alias->name] = resolved;
        }
    }

    // 3. Register enums and enumerator constants.
    for (EnumDecl* ed : tu->enums) {
        ed->underlyingType = resolveType(ed->underlyingType, { });
        enums_[ed->qualifiedName] = ed;
        if (ed->name != ed->qualifiedName && !enums_.contains(ed->name)) {
            enums_[ed->name] = ed;
        }
        for (const auto& [ename, eval] : ed->enumerators) {
            const std::string qConst = ed->qualifiedName + "::" + ename;
            constants_[qConst] = eval;
            if (!ed->isScoped) {
                constants_[ename] = eval;
            }
        }
    }

    // 4. Register structs and lay out fields.
    for (StructDecl* sd : tu->structs) {
        structs_[sd->qualifiedName] = sd;
        if (sd->name != sd->qualifiedName && !structs_.contains(sd->name)) {
            structs_[sd->name] = sd;
        }
    }
    for (StructDecl* sd : tu->structs) {
        if (!layoutStruct(sd)) {
            return false;
        }
    }
    buildScopeGraph();

    // Helper to register a FunctionDecl signature.
    auto registerFunc = [&](FunctionDecl* fn) -> bool {
        fn->returnRichType = resolveType(fn->returnRichType, fn->scopeNamespaces);
        fn->returnType = fn->returnRichType.toTypeKind();
        if (fn->qualifiedName.empty()) {
            fn->qualifiedName = fn->name;
        }
        std::vector<Type> paramTypes;
        paramTypes.reserve(fn->params.size());
        for (ParamDecl& param : fn->params) {
            param.richType = resolveType(param.richType, fn->scopeNamespaces);
            param.type = param.richType.toTypeKind();
            paramTypes.push_back(param.richType);
        }

        const std::string funcKey = fn->isConstructor
            ? (fn->qualifiedName + "#" + std::to_string(paramTypes.size()))
            : fn->qualifiedName;
        const std::string regKey = (!fn->isConstructor && fn->isConstMethod)
            ? (funcKey + "#const")
            : funcKey;

        if (fn->isFriend) {
            FunctionSignature sig {
                fn->returnRichType,
                paramTypes,
                fn->linkage,
                !fn->isDeclarationOnly,
                fn->isConstexpr || fn->isConsteval,
                false,
                fn->ownerStruct,
                fn,
                false
            };
            if (!functions_.contains(regKey)) {
                functions_.emplace(regKey, std::move(sig));
            } else if (!fn->isDeclarationOnly && !functions_[regKey].hasBody) {
                functions_[regKey] = std::move(sig);
            }
            return true;
        }

        auto& ovList = overloads_[fn->qualifiedName];
        bool matchedExisting = false;
        for (FunctionSignature& existing : ovList) {
            if (existing.paramTypes == paramTypes && existing.isConstMethod == fn->isConstMethod) {
                if (!fn->isDeclarationOnly && existing.hasBody) {
                    diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, fn->location, fn->name);
                    return false;
                }
                if (existing.returnType != fn->returnRichType) {
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, fn->location, fn->name);
                    return false;
                }
                if (!fn->isDeclarationOnly) {
                    existing.hasBody = true;
                    existing.decl = fn;
                }
                matchedExisting = true;
                break;
            }
        }
        if (!matchedExisting) {
            FunctionSignature sig {
                fn->returnRichType,
                paramTypes,
                fn->linkage,
                !fn->isDeclarationOnly,
                fn->isConstexpr || fn->isConsteval,
                fn->isMemberMethod,
                fn->ownerStruct,
                fn,
                fn->isConstMethod
            };
            ovList.push_back(sig);
            if (fn->isConstructor && !fn->ownerStruct.empty()) {
                const std::string ctorAlias = fn->ownerStruct + "::__ctor";
                if (fn->qualifiedName != ctorAlias) {
                    overloads_[ctorAlias].push_back(sig);
                }
            }
            if (!functions_.contains(regKey)) {
                functions_.emplace(regKey, sig);
            } else if (!fn->isDeclarationOnly && !functions_[regKey].hasBody) {
                functions_[regKey] = sig;
            }
            if (!fn->isConstructor && fn->isConstMethod && !functions_.contains(funcKey)) {
                functions_.emplace(funcKey, std::move(sig));
            } else if (!fn->isConstructor && !fn->isConstMethod && !functions_.contains(funcKey)) {
                functions_[funcKey] = std::move(sig);
            }
        } else {
            const auto fit = functions_.find(regKey);
            if (fit != functions_.end() && fit->second.paramTypes == paramTypes && !fn->isDeclarationOnly) {
                fit->second.hasBody = true;
                fit->second.decl = fn;
            }
        }
        return true;
    };

    // 5. Register struct methods, hidden friends, and free functions.
    for (StructDecl* sd : tu->structs) {
        if (sd->isTemplateInstantiation) {
            continue;
        }
        for (FunctionDecl* method : sd->methods) {
            if (!registerFunc(method)) {
                return false;
            }
            if (method->isDefaulted && (method->name == "operator==" || method->name == "operator<=>")) {
                synthesizeDefaultedComparison(method, sd->qualifiedName);
            }
        }
        for (FunctionDecl* friendFn : sd->friendFunctions) {
            if (!registerFunc(friendFn)) {
                return false;
            }
        }
    }
    for (FunctionDecl* fn : tu->functions) {
        if (!registerFunc(fn)) {
            return false;
        }
    }
    buildScopeGraph();
    for (StructDecl* sd : tu->structs) {
        if (!sd->isTemplateInstantiation) {
            declareImplicitSpecialMembers(sd);
        }
    }

    // 6. Register and check global variables.
    for (GlobalVarDecl* gv : tu->globals) {
        std::vector<std::string> gvNamespaces;
        size_t nsPos = 0;
        while (true) {
            const size_t sep = gv->qualifiedName.find("::", nsPos);
            if (sep == std::string::npos) {
                break;
            }
            gvNamespaces.push_back(gv->qualifiedName.substr(nsPos, sep - nsPos));
            nsPos = sep + 2;
        }
        gv->type = resolveType(gv->type, gvNamespaces);
        globals_[gv->qualifiedName] = gv->type;
        if (gv->initializer != nullptr) {
            if (!analyzeExpr(gv->initializer)) {
                return false;
            }
            if (!isCompatibleStructPtrInit(
                    gv->type,
                    gv->initializer->richType,
                    [&](const std::string& d, const std::string& b) { return isDerivedFrom(d, b); })) {
                // [ISO/IEC 14882:2024 §7.3.12] Reject unrelated struct pointer conversion.
                diagnostics_.emitError(DiagnosticId::TypeMismatch, gv->location, gv->qualifiedName);
                return false;
            }
            if (gv->isConstexpr || gv->type.isIntegral() || gv->type.base == BaseTypeKind::Enum) {
                int64_t val = 0;
                if (evalConstExpr(gv->initializer, val)) {
                    constants_[gv->qualifiedName] = val;
                }
            }
        }
        if (gv->type.base == BaseTypeKind::Struct && !gv->type.isPointer() && !gv->type.isReference) {
            const auto sit = structs_.find(gv->type.structName);
            if (sit != structs_.end() && sit->second->isAbstract) {
                diagnostics_.emitError(DiagnosticId::AbstractClassInstantiation, gv->location, gv->type.structName);
                return false;
            }
        }
        for (Expr* elem : gv->initValues) {
            if (!analyzeExpr(elem)) {
                return false;
            }
        }
    }
    buildScopeGraph();

    // 6b. Check partial specialization identity rules and two-phase non-dependent names.
    for (TemplateDecl* tmpl : tu->templates) {
        if (tmpl->isPartialSpecialization && tmpl->templatedStruct != nullptr
            && tmpl->specializationArgs.size() == tmpl->params.size()) {
            const TemplateDecl* primary = nullptr;
            for (const TemplateDecl* cand : templates_) {
                if (cand != tmpl && !cand->isPartialSpecialization && !cand->isExplicitSpecialization
                    && cand->templatedStruct != nullptr
                    && (cand->qualifiedName == tmpl->qualifiedName || cand->name == tmpl->name)) {
                    primary = cand;
                    break;
                }
            }
            if (primary != nullptr && primary->params.size() == tmpl->params.size()) {
                bool identicalToPrimary = true;
                for (size_t i = 0; i < tmpl->params.size(); ++i) {
                    const Type& arg = tmpl->specializationArgs[i];
                    if (primary->params[i].isTypeParam != tmpl->params[i].isTypeParam
                        || primary->params[i].isParameterPack != tmpl->params[i].isParameterPack
                        || arg.pointerDepth != 0 || arg.isReference || arg.isConst || arg.isVolatile
                        || arg.isPointeeConst || arg.isPointeeVolatile || arg.arrayLength != 0
                        || !arg.templateArgs.empty() || arg.structName != tmpl->params[i].name
                        || arg.isPackExpansion != tmpl->params[i].isParameterPack) {
                        identicalToPrimary = false;
                        break;
                    }
                }
                if (identicalToPrimary) {
                    // [ISO/IEC 14882:2024 §13.7.6.1] Reject partial specialization identical to primary template.
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, tmpl->location, tmpl->qualifiedName);
                    return false;
                }
            }
        }
        if (!checkTemplateDefinitionPhase1(tmpl)) {
            return false;
        }
    }

    // 7. Evaluate file-scope static_assert declarations.
    for (StaticAssertDecl* sa : tu->staticAsserts) {
        if (!analyzeExpr(sa->condition)) {
            return false;
        }
        int64_t condVal = 0;
        if (!evalConstExpr(sa->condition, condVal) || condVal == 0) {
            diagnostics_.emitError(DiagnosticId::StaticAssertFailed, sa->location, sa->message);
            return false;
        }
    }

    // 8. Analyze function bodies and struct methods to a fixed point so templates instantiated
    // by struct methods or free functions both receive complete semantic analysis.
    size_t fnIdx = 0;
    size_t sIdx = 0;
    while (fnIdx < tu->functions.size() || sIdx < tu->structs.size()) {
        while (fnIdx < tu->functions.size()) {
            FunctionDecl* fn = tu->functions[fnIdx++];
            if (!fn->isDeclarationOnly) {
                if (!analyzeFunction(fn)) {
                    return false;
                }
            }
        }
        while (sIdx < tu->structs.size()) {
            StructDecl* sd = tu->structs[sIdx++];
            for (size_t mIdx = 0; mIdx < sd->methods.size(); ++mIdx) {
                FunctionDecl* method = sd->methods[mIdx];
                if (!method->isDeclarationOnly) {
                    if (!analyzeFunction(method)) {
                        return false;
                    }
                }
            }
            for (size_t fIdx = 0; fIdx < sd->friendFunctions.size(); ++fIdx) {
                FunctionDecl* friendFn = sd->friendFunctions[fIdx];
                if (!friendFn->isDeclarationOnly) {
                    if (!analyzeFunction(friendFn)) {
                        return false;
                    }
                }
            }
        }
    }

    return true;
}

Type Sema::resolveType(Type type, const std::vector<std::string>& scopeNamespaces)
{
    if (type.base != BaseTypeKind::Struct) {
        return type;
    }

    // Resolve template arguments recursively first.
    for (Type& arg : type.templateArgs) {
        if (arg.base != BaseTypeKind::TemplateParam) {
            arg = resolveType(arg, scopeNamespaces);
        }
    }

    auto tryLookupAlias = [&](const std::string& name, Type& outAliased) -> bool {
        const auto it = aliases_.find(name);
        if (it != aliases_.end()) {
            outAliased = it->second;
            return true;
        }
        return false;
    };

    auto applyQualifiers = [](Type base, const Type& wrapper) -> Type {
        if (wrapper.pointerDepth > 0) {
            base.isPointeeConst = base.isPointeeConst || base.isConst || wrapper.isPointeeConst;
            base.isPointeeVolatile = base.isPointeeVolatile || base.isVolatile || wrapper.isPointeeVolatile;
            base.isConst = wrapper.isConst;
            base.isVolatile = wrapper.isVolatile;
            base.pointerDepth = static_cast<uint8_t>(base.pointerDepth + wrapper.pointerDepth);
        } else {
            base.isConst = base.isConst || wrapper.isConst;
            base.isVolatile = base.isVolatile || wrapper.isVolatile;
            base.isPointeeConst = base.isPointeeConst || wrapper.isPointeeConst;
            base.isPointeeVolatile = base.isPointeeVolatile || wrapper.isPointeeVolatile;
        }
        base.isReference = base.isReference || wrapper.isReference;
        base.isRvalueRef = base.isRvalueRef || wrapper.isRvalueRef;
        if (wrapper.arrayLength > 0) {
            base.arrayLength = wrapper.arrayLength;
        }
        base.memberTypeName.clear();
        return base;
    };

    if (type.hasTemplateArgs || !type.templateArgs.empty()) {
        const std::string instName = instantiateStructTemplate(type.structName, type.templateArgs, scopeNamespaces);
        if (!instName.empty()) {
            Type aliased;
            if (!type.memberTypeName.empty() && tryLookupAlias(instName + "::" + type.memberTypeName, aliased)) {
                return applyQualifiers(aliased, type);
            }
            if (tryLookupAlias(instName, aliased)) {
                return applyQualifiers(aliased, type);
            }
            type.structName = instName;
            type.memberTypeName.clear();
            type.templateArgs.clear();
            type.hasTemplateArgs = false;
            return type;
        }
    }

    // Try qualified lookup across ScopeGraph (aliases, inline namespaces, using-decls/directives) and active namespaces.
    std::string sgResolved;
    if (scopeGraph_.resolveTypeName(type.structName, scopeNamespaces, blockUsings_, sgResolved)) {
        Type aliased;
        if (tryLookupAlias(sgResolved, aliased)) {
            return applyQualifiers(aliased, type);
        }
        if (enums_.contains(sgResolved)) {
            type.base = BaseTypeKind::Enum;
            type.structName = sgResolved;
            return type;
        }
        if (structs_.contains(sgResolved)) {
            type.structName = sgResolved;
            return type;
        }
    }

    std::vector<std::string> candidates;
    std::string prefix;
    for (size_t n = scopeNamespaces.size(); n > 0; --n) {
        prefix.clear();
        for (size_t i = 0; i < n; ++i) {
            prefix.append(scopeNamespaces[i]);
            prefix.append("::");
        }
        candidates.push_back(prefix + type.structName);
    }
    candidates.push_back(type.structName);

    for (const std::string& cand : candidates) {
        Type aliased;
        if (tryLookupAlias(cand, aliased)) {
            return applyQualifiers(aliased, type);
        }
        if (enums_.contains(cand)) {
            type.base = BaseTypeKind::Enum;
            type.structName = cand;
            return type;
        }
        if (structs_.contains(cand)) {
            type.structName = cand;
            return type;
        }
    }

    return type;
}

std::string Sema::instantiateStructTemplate(
    const std::string& tmplName,
    const std::vector<Type>& rawArgs,
    const std::vector<std::string>& scopeNamespaces)
{
    std::vector<Type> args = rawArgs;
    for (Type& a : args) {
        if (a.base != BaseTypeKind::TemplateParam) {
            a = resolveType(a, scopeNamespaces);
        }
    }

    // Resolve template base name across enclosing namespaces.
    std::vector<std::string> nameCandidates;
    for (size_t n = scopeNamespaces.size(); n > 0; --n) {
        std::string p;
        for (size_t i = 0; i < n; ++i) {
            p.append(scopeNamespaces[i]);
            p.append("::");
        }
        nameCandidates.push_back(p + tmplName);
    }
    nameCandidates.push_back(tmplName);

    TemplateDecl* chosen = nullptr;
    std::unordered_map<std::string, Type> typeBindings;
    std::unordered_map<std::string, int64_t> valBindings;
    PackBindings packBindings;

    // 1. Try explicit specialization first.
    for (const std::string& cand : nameCandidates) {
        for (TemplateDecl* td : templates_) {
            if ((td->templatedStruct == nullptr && td->templatedAlias == nullptr)
                || (td->qualifiedName != cand && td->name != cand) || !td->isExplicitSpecialization) {
                continue;
            }
            if (td->specializationArgs.size() == args.size()) {
                bool match = true;
                for (size_t i = 0; i < args.size(); ++i) {
                    const Type specResolved = resolveType(td->specializationArgs[i], td->scopeNamespaces);
                    if (!(specResolved == args[i])) {
                        match = false;
                        break;
                    }
                }
                if (match) {
                    chosen = td;
                    break;
                }
            }
        }
        if (chosen != nullptr) {
            break;
        }
    }

    // 2. Try partial specialization next.
    if (chosen == nullptr) {
        for (const std::string& cand : nameCandidates) {
            for (TemplateDecl* td : templates_) {
                if (td->templatedStruct == nullptr || (td->qualifiedName != cand && td->name != cand)
                    || !td->isPartialSpecialization || td->specializationArgs.empty()) {
                    continue;
                }
                const bool hasVariadicSpec = td->specializationArgs.back().isPackExpansion;
                if (hasVariadicSpec) {
                    const size_t packPos = td->specializationArgs.size() - 1;
                    if (args.size() < packPos) {
                        continue;
                    }
                    std::unordered_map<std::string, Type> localBindings;
                    bool match = true;
                    for (size_t i = 0; i < packPos; ++i) {
                        if (!matchPatternType(td->specializationArgs[i], args[i], td->params, localBindings)) {
                            match = false;
                            break;
                        }
                    }
                    if (!match) {
                        continue;
                    }
                    PackBindings localPacks;
                    const std::string packName = td->specializationArgs[packPos].structName;
                    std::vector<Type> packItems;
                    packItems.reserve(args.size() - packPos);
                    for (size_t i = packPos; i < args.size(); ++i) {
                        std::unordered_map<std::string, Type> elemBind;
                        Type pat = td->specializationArgs[packPos];
                        pat.isPackExpansion = false;
                        if (!matchPatternType(pat, args[i], td->params, elemBind)) {
                            match = false;
                            break;
                        }
                        const auto eit = elemBind.find(packName);
                        packItems.push_back(eit != elemBind.end() ? eit->second : args[i]);
                    }
                    if (!match) {
                        continue;
                    }
                    localPacks.typePacks[packName] = std::move(packItems);
                    chosen = td;
                    typeBindings = std::move(localBindings);
                    packBindings = std::move(localPacks);
                    break;
                }
                if (td->specializationArgs.size() != args.size()) {
                    continue;
                }
                std::unordered_map<std::string, Type> localBindings;
                bool match = true;
                for (size_t i = 0; i < args.size(); ++i) {
                    if (!matchPatternType(td->specializationArgs[i], args[i], td->params, localBindings)) {
                        match = false;
                        break;
                    }
                }
                if (match) {
                    chosen = td;
                    typeBindings = std::move(localBindings);
                    break;
                }
            }
            if (chosen != nullptr) {
                break;
            }
        }
    }

    // 3. Fall back to primary template.
    if (chosen == nullptr) {
        for (const std::string& cand : nameCandidates) {
            for (TemplateDecl* td : templates_) {
                if ((td->templatedStruct == nullptr && td->templatedAlias == nullptr)
                    || (td->qualifiedName != cand && td->name != cand)
                    || td->isExplicitSpecialization || td->isPartialSpecialization) {
                    continue;
                }
                std::unordered_map<std::string, Type> localTypes;
                std::unordered_map<std::string, int64_t> localVals;
                PackBindings localPacks;
                std::vector<Type> boundArgs = args;
                const bool bound = bindTemplateParams(
                    td->params,
                    boundArgs,
                    localTypes,
                    localVals,
                    localPacks,
                    true,
                    [&](const Type& defT) { return resolveType(defT, td->scopeNamespaces); });
                if (bound) {
                    chosen = td;
                    args = std::move(boundArgs);
                    typeBindings = std::move(localTypes);
                    valBindings = std::move(localVals);
                    packBindings = std::move(localPacks);
                    break;
                }
            }
            if (chosen != nullptr) {
                break;
            }
        }
    }

    if (chosen == nullptr) {
        return "";
    }

    if (chosen->requiresClause != nullptr && !satisfiesConstraint(chosen->requiresClause, typeBindings, valBindings)) {
        diagnostics_.emitError(DiagnosticId::ConstraintNotSatisfied, chosen->location, chosen->qualifiedName);
        return "";
    }

    std::string instKey = chosen->qualifiedName + "<";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) {
            instKey.push_back(',');
        }
        instKey.append(formatTypeKey(args[i]));
    }
    instKey.push_back('>');

    if (structs_.contains(instKey) || aliases_.contains(instKey)) {
        return instKey;
    }

    if (chosen->templatedAlias != nullptr) {
        const Type resolvedAlias = resolveType(
            substituteType(chosen->templatedAlias->targetType, typeBindings, &packBindings),
            chosen->scopeNamespaces);
        aliases_[instKey] = resolvedAlias;
        return instKey;
    }

    const StructDecl* tmplSd = chosen->templatedStruct;
    auto instSdOwned = std::make_unique<StructDecl>();
    StructDecl* instSd = instSdOwned.get();
    tu_->synthesizedNodes.push_back(std::move(instSdOwned));

    instSd->location = tmplSd->location;
    instSd->name = instKey;
    instSd->qualifiedName = instKey;
    instSd->baseStructName = tmplSd->baseStructName;
    instSd->bases = tmplSd->bases;
    instSd->memberUsings = tmplSd->memberUsings;
    instSd->templateSpecArgs = args;
    instSd->isFinal = tmplSd->isFinal;
    instSd->isPacked = tmplSd->isPacked;
    instSd->isTemplateInstantiation = true;

    {
        Type injectedType;
        injectedType.base = BaseTypeKind::Struct;
        injectedType.structName = instKey;
        typeBindings.try_emplace(tmplSd->name, injectedType);
        typeBindings.try_emplace(tmplSd->qualifiedName, injectedType);
    }

    for (const StructField& f : tmplSd->fields) {
        StructField cf = f;
        cf.type = resolveType(substituteType(f.type, typeBindings, &packBindings), chosen->scopeNamespaces);
        if (!cf.type.arrayLengthParam.empty()) {
            const auto vit = valBindings.find(cf.type.arrayLengthParam);
            if (vit != valBindings.end() && vit->second >= 0) {
                cf.type.arrayLength = static_cast<uint64_t>(vit->second);
            }
            cf.type.arrayLengthParam.clear();
        }
        cf.defaultInit = cloneExpr(f.defaultInit, typeBindings, valBindings, tu_, &packBindings);
        instSd->fields.push_back(std::move(cf));
    }

    for (const VarDeclStmt* sc : tmplSd->staticConstants) {
        if (sc->name.starts_with("__type_alias__:")) {
            const std::string aliasShort = sc->name.substr(15);
            const Type aliased = resolveType(
                substituteType(sc->richType, typeBindings, &packBindings),
                chosen->scopeNamespaces);
            aliases_[instKey + "::" + aliasShort] = aliased;
            continue;
        }
        auto scOwned = std::make_unique<VarDeclStmt>(*sc);
        scOwned->richType = resolveType(
            substituteType(sc->richType, typeBindings, &packBindings),
            chosen->scopeNamespaces);
        scOwned->type = scOwned->richType.toTypeKind();
        scOwned->initializer = cloneExpr(sc->initializer, typeBindings, valBindings, tu_, &packBindings);
        VarDeclStmt* scRaw = scOwned.get();
        tu_->synthesizedNodes.push_back(std::move(scOwned));
        instSd->staticConstants.push_back(scRaw);
        if (scRaw->initializer != nullptr) {
            const auto savedNs = activeNamespaces_;
            activeNamespaces_ = chosen->scopeNamespaces;
            if (analyzeExpr(scRaw->initializer)) {
                int64_t val = 0;
                if (evalConstExpr(scRaw->initializer, val)) {
                    constants_[instKey + "::" + scRaw->name] = val;
                }
            }
            activeNamespaces_ = savedNs;
        }
    }

    structs_[instKey] = instSd;
    layoutStruct(instSd);

    for (const FunctionDecl* m : tmplSd->methods) {
        auto mOwned = std::make_unique<FunctionDecl>();
        FunctionDecl* cm = mOwned.get();
        tu_->synthesizedNodes.push_back(std::move(mOwned));

        cm->location = m->location;
        cm->name = m->isConstructor ? instKey : m->name;
        cm->qualifiedName = instKey + "::" + (m->isConstructor ? std::string("__ctor") : m->name);
        cm->returnRichType = resolveType(
            substituteType(m->returnRichType, typeBindings, &packBindings),
            chosen->scopeNamespaces);
        cm->returnType = cm->returnRichType.toTypeKind();
        cm->linkage = LinkageKind::CPlusPlus;
        cm->isInline = true;
        cm->isConstexpr = m->isConstexpr;
        cm->isConsteval = m->isConsteval;
        cm->isStatic = m->isStatic;
        cm->isMemberMethod = m->isMemberMethod;
        cm->isConstMethod = m->isConstMethod;
        cm->isConstructor = m->isConstructor;
        cm->isDestructor = m->isDestructor;
        cm->isVirtual = m->isVirtual;
        cm->isOverride = m->isOverride;
        cm->isFinal = m->isFinal;
        cm->isPureVirtual = m->isPureVirtual;
        cm->isNoexcept = m->isNoexcept;
        cm->access = m->access;
        cm->vtableSlot = m->vtableSlot;
        cm->ownerStruct = instKey;
        cm->scopeNamespaces = chosen->scopeNamespaces;
        cm->isDeclarationOnly = m->isDeclarationOnly;
        cm->isDeleted = m->isDeleted;
        cm->isDefaulted = m->isDefaulted;

        PackBindings methodPacks = packBindings;
        std::vector<Type> pTypes;
        expandFunctionParams(
            m->params,
            typeBindings,
            methodPacks,
            cm->params,
            pTypes,
            [&](const Type& t) { return resolveType(t, chosen->scopeNamespaces); });
        for (const MemberInit& mi : m->memberInits) {
            MemberInit cmi;
            cmi.memberName = mi.memberName;
            cmi.value = cloneExpr(mi.value, typeBindings, valBindings, tu_, &methodPacks);
            cm->memberInits.push_back(std::move(cmi));
        }
        cm->body = dynamic_cast<CompoundStmt*>(cloneStmt(m->body, typeBindings, valBindings, tu_, &methodPacks));

        const std::string funcKey = cm->isConstructor
            ? (cm->qualifiedName + "#" + std::to_string(cm->params.size()))
            : cm->qualifiedName;
        FunctionSignature sig {
            cm->returnRichType,
            std::move(pTypes),
            cm->linkage,
            !cm->isDeclarationOnly,
            cm->isConstexpr || cm->isConsteval,
            cm->isMemberMethod,
            cm->ownerStruct,
            cm,
            cm->isConstMethod
        };
        overloads_[cm->qualifiedName].push_back(sig);
        if (!cm->isConstructor && cm->isConstMethod) {
            functions_[funcKey + "#const"] = sig;
            if (!functions_.contains(funcKey)) {
                functions_[funcKey] = std::move(sig);
            }
        } else {
            functions_[funcKey] = std::move(sig);
        }
        if (cm->isDestructor) {
            instSd->destructor = cm;
            instSd->hasDestructor = true;
        }
        instSd->methods.push_back(cm);
    }

    declareImplicitSpecialMembers(instSd);
    tu_->structs.push_back(instSd);
    return instKey;
}

std::string Sema::instantiateFunctionTemplate(
    const std::string& tmplName,
    const std::vector<Type>& rawArgs,
    const std::vector<std::string>& scopeNamespaces,
    size_t expectedArgCount)
{
    std::vector<Type> args = rawArgs;
    for (Type& a : args) {
        a = resolveType(a, scopeNamespaces);
    }

    std::vector<std::string> nameCandidates;
    for (size_t n = scopeNamespaces.size(); n > 0; --n) {
        std::string p;
        for (size_t i = 0; i < n; ++i) {
            p.append(scopeNamespaces[i]);
            p.append("::");
        }
        nameCandidates.push_back(p + tmplName);
    }
    nameCandidates.push_back(tmplName);

    std::vector<TemplateDecl*> candidates;
    for (const std::string& cand : nameCandidates) {
        for (TemplateDecl* td : templates_) {
            if (td->templatedFunction == nullptr || (td->qualifiedName != cand && td->name != cand)) {
                continue;
            }
            const bool isVariadic = !td->params.empty() && td->params.back().isParameterPack;
            const bool arityOk = isVariadic ? (args.size() >= td->params.size() - 1) : (td->params.size() == args.size());
            if (arityOk) {
                candidates.push_back(td);
            }
        }
        if (!candidates.empty()) {
            break;
        }
    }
    if (candidates.empty()) {
        return "";
    }
    if (expectedArgCount != static_cast<size_t>(-1)) {
        std::vector<TemplateDecl*> arityMatches;
        for (TemplateDecl* td : candidates) {
            if (matchesTemplateFnArity(td->templatedFunction, expectedArgCount)) {
                arityMatches.push_back(td);
            }
        }
        if (!arityMatches.empty()) {
            candidates = std::move(arityMatches);
        }
    }

    // [ISO/IEC 14882:2024 §13.7.7.2] Prefer non-variadic candidates over variadic templates when both match.
    {
        std::vector<TemplateDecl*> nonVariadic;
        for (TemplateDecl* td : candidates) {
            if (td->params.empty() || !td->params.back().isParameterPack) {
                nonVariadic.push_back(td);
            }
        }
        if (!nonVariadic.empty()) {
            candidates = std::move(nonVariadic);
        }
    }

    std::vector<TemplateDecl*> passing;
    for (TemplateDecl* cand : candidates) {
        std::unordered_map<std::string, Type> cTypeBindings;
        std::unordered_map<std::string, int64_t> cValBindings;
        PackBindings cPackBindings;
        std::vector<Type> cArgs = args;
        if (!bindTemplateParams(
                cand->params,
                cArgs,
                cTypeBindings,
                cValBindings,
                cPackBindings,
                false,
                [&](const Type& defT) { return resolveType(defT, cand->scopeNamespaces); })) {
            continue;
        }
        if (cand->requiresClause == nullptr
            || satisfiesConstraint(cand->requiresClause, cTypeBindings, cValBindings)) {
            passing.push_back(cand);
        }
    }

    if (passing.empty()) {
        diagnostics_.emitError(DiagnosticId::ConstraintNotSatisfied, candidates[0]->location, tmplName);
        return "";
    }

    TemplateDecl* chosen = nullptr;
    if (passing.size() == 1) {
        chosen = passing[0];
    } else {
        for (size_t i = 0; i < passing.size(); ++i) {
            bool beatsAll = true;
            for (size_t j = 0; j < passing.size(); ++j) {
                if (i == j) {
                    continue;
                }
                const bool iSubsumesJ = subsumesConstraint(passing[i]->requiresClause, passing[j]->requiresClause);
                const bool jSubsumesI = subsumesConstraint(passing[j]->requiresClause, passing[i]->requiresClause);
                if (!iSubsumesJ || jSubsumesI) {
                    beatsAll = false;
                    break;
                }
            }
            if (beatsAll) {
                chosen = passing[i];
                break;
            }
        }
        if (chosen == nullptr) {
            diagnostics_.emitError(DiagnosticId::AmbiguousOverload, passing[0]->location, tmplName);
            return "";
        }
    }

    std::string instKey = chosen->qualifiedName + "<";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) {
            instKey.push_back(',');
        }
        instKey.append(formatTypeKey(args[i]));
    }
    instKey.push_back('>');

    std::unordered_map<std::string, Type> typeBindings;
    std::unordered_map<std::string, int64_t> valBindings;
    PackBindings packBindings;
    std::vector<Type> boundArgs = args;
    if (!bindTemplateParams(
            chosen->params,
            boundArgs,
            typeBindings,
            valBindings,
            packBindings,
            false,
            [&](const Type& defT) { return resolveType(defT, chosen->scopeNamespaces); })) {
        return "";
    }

    const FunctionDecl* tmplFn = chosen->templatedFunction;
    std::vector<ParamDecl> expandedParams;
    std::vector<Type> expectedParams;
    expandFunctionParams(
        tmplFn->params,
        typeBindings,
        packBindings,
        expandedParams,
        expectedParams,
        [&](const Type& t) { return resolveType(t, chosen->scopeNamespaces); });
    if (const auto ovIt = overloads_.find(instKey); ovIt != overloads_.end()) {
        for (const FunctionSignature& existing : ovIt->second) {
            if (existing.paramTypes == expectedParams) {
                return instKey;
            }
        }
    }
    auto fnOwned = std::make_unique<FunctionDecl>();
    FunctionDecl* cf = fnOwned.get();
    tu_->synthesizedNodes.push_back(std::move(fnOwned));

    cf->location = tmplFn->location;
    cf->name = instKey;
    cf->qualifiedName = instKey;
    cf->returnRichType = resolveType(
        substituteType(tmplFn->returnRichType, typeBindings, &packBindings),
        chosen->scopeNamespaces);
    cf->returnType = cf->returnRichType.toTypeKind();
    cf->linkage = LinkageKind::CPlusPlus;
    cf->isInline = true;
    cf->isConstexpr = tmplFn->isConstexpr;
    cf->isConsteval = tmplFn->isConsteval;
    cf->isNoexcept = tmplFn->isNoexcept;
    cf->scopeNamespaces = chosen->scopeNamespaces;
    cf->isDeclarationOnly = tmplFn->isDeclarationOnly;
    cf->isDeleted = tmplFn->isDeleted;
    cf->isDefaulted = tmplFn->isDefaulted;
    cf->isVariadic = tmplFn->isVariadic;
    cf->isTemplateInstantiation = true;

    cf->params = std::move(expandedParams);
    cf->body = dynamic_cast<CompoundStmt*>(cloneStmt(tmplFn->body, typeBindings, valBindings, tu_, &packBindings));

    FunctionSignature fnSig {
        cf->returnRichType,
        std::move(expectedParams),
        cf->linkage,
        !cf->isDeclarationOnly,
        cf->isConstexpr || cf->isConsteval,
        false,
        "",
        cf,
        false
    };
    overloads_[instKey].push_back(fnSig);
    functions_[instKey] = std::move(fnSig);
    tu_->functions.push_back(cf);
    return instKey;
}

std::pair<uint64_t, uint64_t> Sema::typeSizeAndAlign(const Type& type) const
{
    uint64_t elemSize = 0;
    uint64_t elemAlign = 1;
    if (type.pointerDepth > 0 || type.isReference || type.base == BaseTypeKind::NullPtr) {
        elemSize = 8;
        elemAlign = 8;
    } else if (type.base == BaseTypeKind::Struct) {
        const auto it = structs_.find(type.structName);
        if (it != structs_.end()) {
            elemSize = it->second->sizeBytes;
            elemAlign = it->second->alignBytes;
        } else {
            elemSize = 8;
            elemAlign = 8;
        }
    } else if (type.base == BaseTypeKind::Enum) {
        const auto it = enums_.find(type.structName);
        if (it != enums_.end()) {
            elemSize = it->second->underlyingType.scalarSizeBytes();
            elemAlign = it->second->underlyingType.scalarAlignBytes();
        } else {
            elemSize = 4;
            elemAlign = 4;
        }
    } else {
        elemSize = type.scalarSizeBytes();
        elemAlign = type.scalarAlignBytes();
    }

    if (type.arrayLength > 0) {
        return { elemSize * type.arrayLength, elemAlign };
    }
    return { elemSize, elemAlign };
}

bool Sema::checkTemplateDefinitionPhase1(TemplateDecl* tmpl)
{
    if (tmpl == nullptr || tmpl->templatedFunction == nullptr || tmpl->templatedFunction->body == nullptr) {
        return true;
    }
    // [ISO/IEC 14882:2024 §13.8.3] Check non-dependent names at template definition point.
    std::unordered_set<std::string> tparams;
    for (const TemplateParam& tp : tmpl->params) {
        tparams.insert(tp.name);
    }
    std::unordered_set<std::string> localVars;
    for (const ParamDecl& p : tmpl->templatedFunction->params) {
        localVars.insert(p.name);
        if (p.richType.base == BaseTypeKind::TemplateParam) {
            tparams.insert(p.richType.structName);
        }
    }
    if (!tmpl->templatedFunction->ownerStruct.empty()) {
        const auto sit = structs_.find(tmpl->templatedFunction->ownerStruct);
        if (sit != structs_.end()) {
            for (const StructField& f : sit->second->fields) {
                localVars.insert(f.name);
            }
        }
    }

    auto hasNamespaceSymbol = [&](const std::string& name) -> bool {
        if (functions_.contains(name) || globals_.contains(name) || constants_.contains(name)
            || structs_.contains(name) || enums_.contains(name) || concepts_.contains(name)) {
            return true;
        }
        for (const TemplateDecl* td : templates_) {
            if (td->name == name || td->qualifiedName == name) {
                return true;
            }
        }
        for (size_t n = tmpl->scopeNamespaces.size(); n > 0; --n) {
            std::string prefix;
            for (size_t i = 0; i < n; ++i) {
                prefix.append(tmpl->scopeNamespaces[i]);
                prefix.append("::");
            }
            const std::string qn = prefix + name;
            if (functions_.contains(qn) || globals_.contains(qn) || constants_.contains(qn)
                || structs_.contains(qn) || enums_.contains(qn) || concepts_.contains(qn)) {
                return true;
            }
        }
        return false;
    };

    auto checkExpr = [&](auto& selfExpr, const Expr* e) -> bool {
        if (e == nullptr) {
            return true;
        }
        if (const auto* ref = dynamic_cast<const DeclRefExpr*>(e)) {
            if (!tparams.contains(ref->name) && !localVars.contains(ref->name) && !hasNamespaceSymbol(ref->name)) {
                diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, ref->location, ref->name);
                return false;
            }
            return true;
        }
        if (const auto* un = dynamic_cast<const UnaryExpr*>(e)) {
            return selfExpr(selfExpr, un->operand);
        }
        if (const auto* inc = dynamic_cast<const IncDecExpr*>(e)) {
            return selfExpr(selfExpr, inc->operand);
        }
        if (const auto* bin = dynamic_cast<const BinaryExpr*>(e)) {
            return selfExpr(selfExpr, bin->lhs) && selfExpr(selfExpr, bin->rhs);
        }
        if (const auto* tern = dynamic_cast<const TernaryExpr*>(e)) {
            return selfExpr(selfExpr, tern->condition) && selfExpr(selfExpr, tern->thenExpr) && selfExpr(selfExpr, tern->elseExpr);
        }
        if (const auto* cast = dynamic_cast<const CastExpr*>(e)) {
            return selfExpr(selfExpr, cast->expr);
        }
        if (const auto* sz = dynamic_cast<const SizeofExpr*>(e)) {
            if (sz->isPackSize) {
                if (!tparams.contains(sz->packName) && !localVars.contains(sz->packName)) {
                    diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, sz->location, sz->packName);
                    return false;
                }
                return true;
            }
            return sz->isType ? true : selfExpr(selfExpr, sz->queryExpr);
        }
        if (const auto* pe = dynamic_cast<const PackExpansionExpr*>(e)) {
            return selfExpr(selfExpr, pe->pattern);
        }
        if (const auto* call = dynamic_cast<const CallExpr*>(e)) {
            bool anyArgDep = false;
            for (const Expr* a : call->args) {
                if (isExprDependent(a, tparams)) {
                    anyArgDep = true;
                }
                if (!selfExpr(selfExpr, a)) {
                    return false;
                }
            }
            if (const auto* memCallee = dynamic_cast<const MemberExpr*>(call->calleeExpr)) {
                if (!selfExpr(selfExpr, memCallee->base)) {
                    return false;
                }
            } else if ((call->calleeExpr == nullptr || dynamic_cast<const DeclRefExpr*>(call->calleeExpr) != nullptr)
                && !call->callee.empty() && !anyArgDep && !tparams.contains(call->callee)
                && !localVars.contains(call->callee) && !hasNamespaceSymbol(call->callee)) {
                diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, call->location, call->callee);
                return false;
            }
        }
        return true;
    };

    auto checkStmt = [&](auto& selfStmt, const Stmt* st) -> bool {
        if (st == nullptr) {
            return true;
        }
        if (const auto* blk = dynamic_cast<const CompoundStmt*>(st)) {
            for (const Stmt* s : blk->statements) {
                if (!selfStmt(selfStmt, s)) {
                    return false;
                }
            }
            return true;
        }
        if (const auto* vd = dynamic_cast<const VarDeclStmt*>(st)) {
            localVars.insert(vd->name);
            return checkExpr(checkExpr, vd->initializer);
        }
        if (const auto* rs = dynamic_cast<const ReturnStmt*>(st)) {
            return checkExpr(checkExpr, rs->value);
        }
        if (const auto* es = dynamic_cast<const ExprStmt*>(st)) {
            return checkExpr(checkExpr, es->expr);
        }
        if (const auto* ifs = dynamic_cast<const IfStmt*>(st)) {
            return checkExpr(checkExpr, ifs->condition) && selfStmt(selfStmt, ifs->thenBranch) && selfStmt(selfStmt, ifs->elseBranch);
        }
        if (const auto* ws = dynamic_cast<const WhileStmt*>(st)) {
            return checkExpr(checkExpr, ws->condition) && selfStmt(selfStmt, ws->body);
        }
        if (const auto* fs = dynamic_cast<const ForStmt*>(st)) {
            return selfStmt(selfStmt, fs->init) && checkExpr(checkExpr, fs->condition) && checkExpr(checkExpr, fs->increment) && selfStmt(selfStmt, fs->body);
        }
        return true;
    };

    return checkStmt(checkStmt, tmpl->templatedFunction->body);
}

bool Sema::satisfiesConstraint(
    const Expr* constraint,
    const std::unordered_map<std::string, Type>& typeBindings,
    const std::unordered_map<std::string, int64_t>& valBindings)
{
    if (constraint == nullptr) {
        return true;
    }
    if (const auto* bin = dynamic_cast<const BinaryExpr*>(constraint)) {
        if (bin->op == BinaryOp::LogicalAnd) {
            return satisfiesConstraint(bin->lhs, typeBindings, valBindings)
                && satisfiesConstraint(bin->rhs, typeBindings, valBindings);
        }
        if (bin->op == BinaryOp::LogicalOr) {
            return satisfiesConstraint(bin->lhs, typeBindings, valBindings)
                || satisfiesConstraint(bin->rhs, typeBindings, valBindings);
        }
    }
    if (const auto* un = dynamic_cast<const UnaryExpr*>(constraint)) {
        if (un->op == UnaryOp::LogicalNot) {
            return !satisfiesConstraint(un->operand, typeBindings, valBindings);
        }
    }
    if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(constraint)) {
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
        if (cit != concepts_.end() && cit->second != nullptr) {
            ConceptDecl* cd = cit->second;
            std::unordered_map<std::string, Type> nestedTypes;
            std::unordered_map<std::string, int64_t> nestedVals;
            for (size_t i = 0; i < cd->params.size() && i < qref->templateArgs.size(); ++i) {
                Type argT = resolveType(substituteType(qref->templateArgs[i], typeBindings), cd->scopeNamespaces);
                nestedTypes[cd->params[i].name] = argT;
            }
            return satisfiesConstraint(cd->constraintExpr, nestedTypes, nestedVals);
        }
    }
    if (const auto* rq = dynamic_cast<const RequiresExpr*>(constraint)) {
        scopes_.emplace_back();
        for (const ParamDecl& p : rq->params) {
            Type pT = resolveType(substituteType(p.richType, typeBindings), activeNamespaces_);
            pT.isReference = false;
            scopes_.back()[p.name] = pT;
        }
        bool ok = true;
        for (const RequiresRequirement& req : rq->requirements) {
            Expr* cloned = cloneExpr(req.expr, typeBindings, valBindings, tu_);
            const size_t snap = diagnostics_.snapshot();
            if (cloned == nullptr || !analyzeExpr(cloned)) {
                diagnostics_.restore(snap);
                ok = false;
                break;
            }
            if (req.hasReturnConstraint && !req.returnConceptName.empty()) {
                auto rit = concepts_.find(req.returnConceptName);
                if (rit != concepts_.end() && rit->second != nullptr && !rit->second->params.empty()) {
                    std::unordered_map<std::string, Type> retBind;
                    retBind[rit->second->params[0].name] = cloned->richType;
                    if (!satisfiesConstraint(rit->second->constraintExpr, retBind, { })) {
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
    const size_t snap = diagnostics_.snapshot();
    if (!analyzeExpr(cloned)) {
        diagnostics_.restore(snap);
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

std::string Sema::instantiateMemberTemplate(
    TemplateDecl* td,
    const std::vector<Type>& explicitArgs,
    const std::string& receiverStruct,
    bool isConstReceiver)
{
    if (td == nullptr || td->templatedFunction == nullptr) {
        return "";
    }
    Type selfType { };
    selfType.base = BaseTypeKind::Struct;
    selfType.structName = receiverStruct;
    selfType.isConst = isConstReceiver;

    std::vector<Type> args;
    args.push_back(selfType);
    for (const Type& a : explicitArgs) {
        args.push_back(resolveType(a, td->scopeNamespaces));
    }
    while (args.size() < td->params.size()) {
        args.push_back(selfType);
    }

    std::unordered_map<std::string, Type> typeBindings;
    std::unordered_map<std::string, int64_t> valBindings;
    for (size_t i = 0; i < td->params.size() && i < args.size(); ++i) {
        typeBindings[td->params[i].name] = args[i];
    }
    if (td->requiresClause != nullptr && !satisfiesConstraint(td->requiresClause, typeBindings, valBindings)) {
        diagnostics_.emitError(DiagnosticId::ConstraintNotSatisfied, td->location, td->qualifiedName);
        return "";
    }

    std::string instKey = td->qualifiedName + "<";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) {
            instKey.push_back(',');
        }
        instKey.append(formatTypeKey(args[i]));
    }
    instKey.push_back('>');
    if (functions_.contains(instKey)) {
        return instKey;
    }

    const FunctionDecl* tmplFn = td->templatedFunction;
    auto fnOwned = std::make_unique<FunctionDecl>();
    FunctionDecl* cf = fnOwned.get();
    tu_->synthesizedNodes.push_back(std::move(fnOwned));

    cf->location = tmplFn->location;
    cf->name = instKey;
    cf->qualifiedName = instKey;
    cf->returnRichType = resolveType(substituteType(tmplFn->returnRichType, typeBindings), td->scopeNamespaces);
    cf->returnType = cf->returnRichType.toTypeKind();
    cf->linkage = LinkageKind::CPlusPlus;
    cf->isInline = true;
    cf->isConstexpr = tmplFn->isConstexpr;
    cf->isConsteval = tmplFn->isConsteval;
    cf->isNoexcept = tmplFn->isNoexcept;
    cf->isMemberMethod = true;
    cf->ownerStruct = receiverStruct;
    cf->scopeNamespaces = td->scopeNamespaces;
    cf->isDeclarationOnly = tmplFn->isDeclarationOnly;
    cf->isDeleted = tmplFn->isDeleted;
    cf->isDefaulted = tmplFn->isDefaulted;
    cf->isVariadic = tmplFn->isVariadic;
    cf->isTemplateInstantiation = true;

    std::vector<Type> pTypes;
    for (const ParamDecl& p : tmplFn->params) {
        ParamDecl cp = p;
        cp.richType = resolveType(substituteType(p.richType, typeBindings), td->scopeNamespaces);
        cp.type = cp.richType.toTypeKind();
        pTypes.push_back(cp.richType);
        cf->params.push_back(std::move(cp));
    }
    cf->body = dynamic_cast<CompoundStmt*>(cloneStmt(tmplFn->body, typeBindings, valBindings, tu_));

    FunctionSignature memSig {
        cf->returnRichType,
        std::move(pTypes),
        cf->linkage,
        !cf->isDeclarationOnly,
        cf->isConstexpr || cf->isConsteval,
        true,
        receiverStruct,
        cf,
        cf->isConstMethod
    };
    overloads_[instKey].push_back(memSig);
    functions_[instKey] = std::move(memSig);
    tu_->functions.push_back(cf);
    return instKey;
}

bool Sema::evalConstExpr(
    Expr* expr,
    int64_t& outValue,
    const std::unordered_map<std::string, int64_t>* env)
{
    if (expr == nullptr) {
        return false;
    }
    if (const auto* il = dynamic_cast<const IntLiteralExpr*>(expr)) {
        outValue = il->value;
        return true;
    }
    if (const auto* bl = dynamic_cast<const BoolLiteralExpr*>(expr)) {
        outValue = bl->value ? 1 : 0;
        return true;
    }
    if (dynamic_cast<const NullLiteralExpr*>(expr) != nullptr) {
        outValue = 0;
        return true;
    }
    if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
        if (env != nullptr) {
            const auto it = env->find(ref->name);
            if (it != env->end()) {
                outValue = it->second;
                return true;
            }
        }
        return lookupConstant(ref->name, outValue);
    }
    if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr)) {
        if (!qref->resolvedQualifiedName.empty() && constants_.contains(qref->resolvedQualifiedName)) {
            outValue = constants_[qref->resolvedQualifiedName];
            return true;
        }
        std::string full;
        for (size_t i = 0; i < qref->scopes.size(); ++i) {
            if (i > 0) {
                full.append("::");
            }
            full.append(qref->scopes[i]);
        }
        if (!full.empty()) {
            full.append("::");
        }
        full.append(qref->name);
        return lookupConstant(full, outValue);
    }
    if (const auto* sz = dynamic_cast<const SizeofExpr*>(expr)) {
        if (sz->isPackSize || sz->computedSize > 0) {
            outValue = static_cast<int64_t>(sz->computedSize);
            return true;
        }
        const Type resolved = sz->isType ? resolveType(sz->queryType, activeNamespaces_) : sz->queryExpr->richType;
        outValue = static_cast<int64_t>(typeSizeAndAlign(resolved).first);
        return true;
    }
    if (const auto* al = dynamic_cast<const AlignofExpr*>(expr)) {
        if (al->computedAlign > 0) {
            outValue = static_cast<int64_t>(al->computedAlign);
            return true;
        }
        const Type resolved = resolveType(al->queryType, activeNamespaces_);
        outValue = static_cast<int64_t>(typeSizeAndAlign(resolved).second);
        return true;
    }
    if (const auto* off = dynamic_cast<const OffsetofExpr*>(expr)) {
        const Type resolved = resolveType(off->targetType, activeNamespaces_);
        if (resolved.base != BaseTypeKind::Struct || resolved.isPointer()) {
            return false;
        }
        const auto sit = structs_.find(resolved.structName);
        if (sit == structs_.end() || sit->second == nullptr || off->memberPath.empty()) {
            return false;
        }
        const StructDecl* curSd = sit->second;
        uint64_t totalOff = 0;
        for (size_t i = 0; i < off->memberPath.size(); ++i) {
            StructField fld;
            bool ambig = false;
            if (!resolveFieldLookup(curSd, off->memberPath[i], fld, ambig) || ambig) {
                return false;
            }
            if (fld.isBitfield && fld.bitOffset != 0) {
                return false;
            }
            totalOff += fld.offsetBytes;
            if (i + 1 < off->memberPath.size()) {
                if (fld.type.base != BaseTypeKind::Struct || fld.type.isPointer()
                    || !structs_.contains(fld.type.structName)) {
                    return false;
                }
                curSd = structs_.at(fld.type.structName);
            }
        }
        outValue = static_cast<int64_t>(totalOff);
        return true;
    }
    if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
        int64_t inner = 0;
        if (!evalConstExpr(cast->expr, inner, env)) {
            return false;
        }
        const Type t = resolveType(cast->targetType, activeNamespaces_);
        if (t.base == BaseTypeKind::Bool) {
            outValue = inner != 0 ? 1 : 0;
        } else if (t.base == BaseTypeKind::UInt8) {
            outValue = static_cast<int64_t>(static_cast<uint8_t>(inner));
        } else if (t.base == BaseTypeKind::Int8) {
            outValue = static_cast<int64_t>(static_cast<int8_t>(inner));
        } else if (t.base == BaseTypeKind::UInt16) {
            outValue = static_cast<int64_t>(static_cast<uint16_t>(inner));
        } else if (t.base == BaseTypeKind::Int16) {
            outValue = static_cast<int64_t>(static_cast<int16_t>(inner));
        } else if (t.base == BaseTypeKind::UInt32) {
            outValue = static_cast<int64_t>(static_cast<uint32_t>(inner));
        } else if (t.base == BaseTypeKind::Int32) {
            outValue = static_cast<int64_t>(static_cast<int32_t>(inner));
        } else {
            outValue = inner;
        }
        return true;
    }
    if (const auto* ad = dynamic_cast<const AutoDecayExpr*>(expr)) {
        return evalConstExpr(ad->operand, outValue, env);
    }
    if (const auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
        int64_t v = 0;
        if (!evalConstExpr(un->operand, v, env)) {
            return false;
        }
        if (un->op == UnaryOp::Plus) {
            outValue = v;
            return true;
        }
        if (un->op == UnaryOp::Negate) {
            outValue = -v;
            return true;
        }
        if (un->op == UnaryOp::BitNot) {
            outValue = ~v;
            return true;
        }
        if (un->op == UnaryOp::LogicalNot) {
            outValue = (v == 0) ? 1 : 0;
            return true;
        }
        return false;
    }
    if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
        int64_t c = 0;
        if (!evalConstExpr(tern->condition, c, env)) {
            return false;
        }
        return evalConstExpr(c != 0 ? tern->thenExpr : tern->elseExpr, outValue, env);
    }
    if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
        int64_t lhs = 0;
        int64_t rhs = 0;
        if (bin->op == BinaryOp::LogicalAnd) {
            if (!evalConstExpr(bin->lhs, lhs, env)) {
                return false;
            }
            if (lhs == 0) {
                outValue = 0;
                return true;
            }
            if (!evalConstExpr(bin->rhs, rhs, env)) {
                return false;
            }
            outValue = (rhs != 0) ? 1 : 0;
            return true;
        }
        if (bin->op == BinaryOp::LogicalOr) {
            if (!evalConstExpr(bin->lhs, lhs, env)) {
                return false;
            }
            if (lhs != 0) {
                outValue = 1;
                return true;
            }
            if (!evalConstExpr(bin->rhs, rhs, env)) {
                return false;
            }
            outValue = (rhs != 0) ? 1 : 0;
            return true;
        }
        if (!evalConstExpr(bin->lhs, lhs, env) || !evalConstExpr(bin->rhs, rhs, env)) {
            return false;
        }
        const bool isUns = bin->lhs->richType.isUnsigned() || bin->rhs->richType.isUnsigned();
        switch (bin->op) {
        case BinaryOp::Add:
            outValue = lhs + rhs;
            return true;
        case BinaryOp::Sub:
            outValue = lhs - rhs;
            return true;
        case BinaryOp::Mul:
            outValue = lhs * rhs;
            return true;
        case BinaryOp::Div:
            if (rhs == 0) {
                return false;
            }
            outValue = isUns ? static_cast<int64_t>(static_cast<uint64_t>(lhs) / static_cast<uint64_t>(rhs)) : (lhs / rhs);
            return true;
        case BinaryOp::Mod:
            if (rhs == 0) {
                return false;
            }
            outValue = isUns ? static_cast<int64_t>(static_cast<uint64_t>(lhs) % static_cast<uint64_t>(rhs)) : (lhs % rhs);
            return true;
        case BinaryOp::BitAnd:
            outValue = lhs & rhs;
            return true;
        case BinaryOp::BitOr:
            outValue = lhs | rhs;
            return true;
        case BinaryOp::BitXor:
            outValue = lhs ^ rhs;
            return true;
        case BinaryOp::Shl:
            outValue = static_cast<int64_t>(static_cast<uint64_t>(lhs) << (rhs & 63));
            return true;
        case BinaryOp::Shr:
            outValue = isUns ? static_cast<int64_t>(static_cast<uint64_t>(lhs) >> (rhs & 63)) : (lhs >> (rhs & 63));
            return true;
        case BinaryOp::Eq:
            outValue = (lhs == rhs) ? 1 : 0;
            return true;
        case BinaryOp::Ne:
            outValue = (lhs != rhs) ? 1 : 0;
            return true;
        case BinaryOp::Lt:
            outValue = (isUns ? (static_cast<uint64_t>(lhs) < static_cast<uint64_t>(rhs)) : (lhs < rhs)) ? 1 : 0;
            return true;
        case BinaryOp::Le:
            outValue = (isUns ? (static_cast<uint64_t>(lhs) <= static_cast<uint64_t>(rhs)) : (lhs <= rhs)) ? 1 : 0;
            return true;
        case BinaryOp::Gt:
            outValue = (isUns ? (static_cast<uint64_t>(lhs) > static_cast<uint64_t>(rhs)) : (lhs > rhs)) ? 1 : 0;
            return true;
        case BinaryOp::Ge:
            outValue = (isUns ? (static_cast<uint64_t>(lhs) >= static_cast<uint64_t>(rhs)) : (lhs >= rhs)) ? 1 : 0;
            return true;
        case BinaryOp::Spaceship:
            if (isUns) {
                const uint64_t ul = static_cast<uint64_t>(lhs);
                const uint64_t ur = static_cast<uint64_t>(rhs);
                outValue = (ul < ur) ? -1 : ((ul > ur) ? 1 : 0);
            } else {
                outValue = (lhs < rhs) ? -1 : ((lhs > rhs) ? 1 : 0);
            }
            return true;
        case BinaryOp::Comma:
            outValue = rhs;
            return true;
        default:
            return false;
        }
    }
    if (auto* call = dynamic_cast<CallExpr*>(expr)) {
        const std::string& sym = !call->resolvedCallee.empty() ? call->resolvedCallee : call->callee;
        const auto it = functions_.find(sym);
        FunctionDecl* fn = call->resolvedDecl != nullptr
            ? call->resolvedDecl
            : (it != functions_.end() ? it->second.decl : nullptr);
        if (fn == nullptr || (!fn->isConstexpr && !fn->isConsteval) || fn->body == nullptr) {
            return false;
        }
        if (!analyzedFunctions_.contains(fn) && !fn->isDeclarationOnly) {
            // [ISO/IEC 14882:2024 §7.7] Analyze synthesized constexpr functions before constant evaluation.
            const auto savedScopes = scopes_;
            const auto savedNamespaces = activeNamespaces_;
            const std::string savedStruct = activeStruct_;
            const int savedLoopDepth = loopDepth_;
            const int savedSwitchDepth = switchDepth_;
            const auto savedLabels = functionLabels_;
            const bool savedConstEval = inConstEvalContext_;
            Type* savedDeduced = activeDeducedReturn_;
            const bool okAnalyze = analyzeFunction(fn);
            scopes_ = savedScopes;
            activeNamespaces_ = savedNamespaces;
            activeStruct_ = savedStruct;
            loopDepth_ = savedLoopDepth;
            switchDepth_ = savedSwitchDepth;
            functionLabels_ = savedLabels;
            inConstEvalContext_ = savedConstEval;
            activeDeducedReturn_ = savedDeduced;
            if (!okAnalyze) {
                return false;
            }
        }
        if (call->args.size() != fn->params.size()) {
            return false;
        }
        std::unordered_map<std::string, int64_t> localEnv;
        for (size_t i = 0; i < fn->params.size(); ++i) {
            int64_t argVal = 0;
            if (!evalConstExpr(call->args[i], argVal, env)) {
                return false;
            }
            localEnv[fn->params[i].name] = argVal;
        }

        int steps = 0;
        bool didReturn = false;
        bool didBreak = false;
        bool didContinue = false;
        int64_t retVal = 0;

        auto maskWidth = [](int64_t v, const Type& t) -> int64_t {
            if (t.base == BaseTypeKind::UInt8) {
                return static_cast<int64_t>(static_cast<uint8_t>(v));
            }
            if (t.base == BaseTypeKind::UInt16) {
                return static_cast<int64_t>(static_cast<uint16_t>(v));
            }
            if (t.base == BaseTypeKind::UInt32) {
                return static_cast<int64_t>(static_cast<uint32_t>(v));
            }
            if (t.base == BaseTypeKind::Int32) {
                return static_cast<int64_t>(static_cast<int32_t>(v));
            }
            return v;
        };

        auto evalStmt = [&](auto& self, const Stmt* st) -> bool {
            if (++steps > 10000) {
                return false;
            }
            if (const auto* blk = dynamic_cast<const CompoundStmt*>(st)) {
                for (const Stmt* ch : blk->statements) {
                    if (!self(self, ch)) {
                        return false;
                    }
                    if (didReturn || didBreak || didContinue) {
                        return true;
                    }
                }
                return true;
            }
            if (const auto* vd = dynamic_cast<const VarDeclStmt*>(st)) {
                int64_t initV = 0;
                if (vd->initializer != nullptr && !evalConstExpr(vd->initializer, initV, &localEnv)) {
                    return false;
                }
                localEnv[vd->name] = maskWidth(initV, vd->richType);
                return true;
            }
            if (const auto* rs = dynamic_cast<const ReturnStmt*>(st)) {
                if (rs->value != nullptr && !evalConstExpr(rs->value, retVal, &localEnv)) {
                    return false;
                }
                didReturn = true;
                return true;
            }
            if (const auto* es = dynamic_cast<const ExprStmt*>(st)) {
                if (const auto* be = dynamic_cast<const BinaryExpr*>(es->expr)) {
                    if (const auto* lhsRef = dynamic_cast<const DeclRefExpr*>(be->lhs)) {
                        int64_t rVal = 0;
                        if (!evalConstExpr(be->rhs, rVal, &localEnv)) {
                            return false;
                        }
                        if (be->op == BinaryOp::Assign) {
                            localEnv[lhsRef->name] = rVal;
                            return true;
                        }
                        if (be->op == BinaryOp::CompoundAdd) {
                            localEnv[lhsRef->name] += rVal;
                            return true;
                        }
                        if (be->op == BinaryOp::CompoundSub) {
                            localEnv[lhsRef->name] -= rVal;
                            return true;
                        }
                        if (be->op == BinaryOp::CompoundShr) {
                            localEnv[lhsRef->name] = static_cast<int64_t>(static_cast<uint64_t>(localEnv[lhsRef->name]) >> (rVal & 63));
                            return true;
                        }
                        if (be->op == BinaryOp::CompoundShl) {
                            localEnv[lhsRef->name] = static_cast<int64_t>(static_cast<uint64_t>(localEnv[lhsRef->name]) << (rVal & 63));
                            return true;
                        }
                        if (be->op == BinaryOp::CompoundMul) {
                            localEnv[lhsRef->name] *= rVal;
                            return true;
                        }
                        if (be->op == BinaryOp::CompoundDiv && rVal != 0) {
                            localEnv[lhsRef->name] /= rVal;
                            return true;
                        }
                        if (be->op == BinaryOp::CompoundBitAnd) {
                            localEnv[lhsRef->name] &= rVal;
                            return true;
                        }
                        if (be->op == BinaryOp::CompoundBitOr) {
                            localEnv[lhsRef->name] |= rVal;
                            return true;
                        }
                        if (be->op == BinaryOp::CompoundBitXor) {
                            localEnv[lhsRef->name] ^= rVal;
                            return true;
                        }
                    }
                }
                if (const auto* inc = dynamic_cast<const IncDecExpr*>(es->expr)) {
                    if (const auto* lhsRef = dynamic_cast<const DeclRefExpr*>(inc->operand)) {
                        localEnv[lhsRef->name] += inc->isIncrement ? 1 : -1;
                        return true;
                    }
                }
                int64_t dummy = 0;
                return evalConstExpr(es->expr, dummy, &localEnv);
            }
            if (const auto* ifs = dynamic_cast<const IfStmt*>(st)) {
                int64_t c = 0;
                if (!evalConstExpr(ifs->condition, c, &localEnv)) {
                    return false;
                }
                if (c != 0) {
                    return self(self, ifs->thenBranch);
                }
                if (ifs->elseBranch != nullptr) {
                    return self(self, ifs->elseBranch);
                }
                return true;
            }
            if (const auto* ws = dynamic_cast<const WhileStmt*>(st)) {
                while (true) {
                    int64_t c = 0;
                    if (!evalConstExpr(ws->condition, c, &localEnv)) {
                        return false;
                    }
                    if (c == 0) {
                        break;
                    }
                    if (!self(self, ws->body)) {
                        return false;
                    }
                    if (didReturn) {
                        return true;
                    }
                    if (didBreak) {
                        didBreak = false;
                        break;
                    }
                    didContinue = false;
                }
                return true;
            }
            if (const auto* fs = dynamic_cast<const ForStmt*>(st)) {
                if (fs->init != nullptr && !self(self, fs->init)) {
                    return false;
                }
                while (true) {
                    if (fs->condition != nullptr) {
                        int64_t c = 0;
                        if (!evalConstExpr(fs->condition, c, &localEnv)) {
                            return false;
                        }
                        if (c == 0) {
                            break;
                        }
                    }
                    if (!self(self, fs->body)) {
                        return false;
                    }
                    if (didReturn) {
                        return true;
                    }
                    if (didBreak) {
                        didBreak = false;
                        break;
                    }
                    didContinue = false;
                    if (fs->increment != nullptr) {
                        if (const auto* inc = dynamic_cast<const IncDecExpr*>(fs->increment)) {
                            if (const auto* lhsRef = dynamic_cast<const DeclRefExpr*>(inc->operand)) {
                                localEnv[lhsRef->name] += inc->isIncrement ? 1 : -1;
                            }
                        } else {
                            int64_t dummy = 0;
                            evalConstExpr(fs->increment, dummy, &localEnv);
                        }
                    }
                }
                return true;
            }
            if (const auto* ic = dynamic_cast<const IfConstevalStmt*>(st)) {
                const Stmt* chosenBranch = ic->isNegated ? ic->runtimeBranch : ic->constevalBranch;
                return chosenBranch == nullptr || self(self, chosenBranch);
            }
            if (dynamic_cast<const BreakStmt*>(st) != nullptr) {
                didBreak = true;
                return true;
            }
            if (dynamic_cast<const ContinueStmt*>(st) != nullptr) {
                didContinue = true;
                return true;
            }
            return false;
        };

        if (!evalStmt(evalStmt, fn->body) || !didReturn) {
            return false;
        }
        outValue = maskWidth(retVal, fn->returnRichType);
        return true;
    }
    return false;
}

bool Sema::analyzeFunction(FunctionDecl* func)
{
    if (!analyzedFunctions_.insert(func).second) {
        return true;
    }
    scopes_.clear();
    scopes_.emplace_back();
    blockUsings_.clear();
    blockUsings_.emplace_back();
    activeNamespaces_ = func->scopeNamespaces;
    const std::string savedActiveStruct = activeStruct_;
    const std::string savedActiveFunction = activeFunction_;
    activeStruct_ = func->ownerStruct;
    activeFunction_ = func->qualifiedName.empty() ? func->name : func->qualifiedName;

    Type deducedRet { };
    deducedRet.base = BaseTypeKind::Auto;
    Type* savedDeduced = activeDeducedReturn_;
    if (func->returnRichType.base == BaseTypeKind::Auto && func->returnRichType.pointerDepth == 0) {
        activeDeducedReturn_ = &deducedRet;
    }

    const bool isExplicitObj = !func->params.empty() && func->params[0].isExplicitObject;
    if (func->isMemberMethod && !func->ownerStruct.empty() && !isExplicitObj) {
        Type thisPtr { };
        thisPtr.base = BaseTypeKind::Struct;
        thisPtr.structName = func->ownerStruct;
        thisPtr.pointerDepth = 1;
        thisPtr.isPointeeConst = func->isConstMethod;
        scopes_.back()["this"] = thisPtr;

        const auto sit = structs_.find(func->ownerStruct);
        if (sit != structs_.end()) {
            for (const StructField& field : sit->second->fields) {
                scopes_.back()[field.name] = field.type;
            }
        }
    }

    for (const ParamDecl& param : func->params) {
        if (!param.richType.isPointer() && !param.richType.isReference && param.richType.base == BaseTypeKind::Struct) {
            const auto sit = structs_.find(param.richType.structName);
            if (sit != structs_.end() && sit->second->isAbstract) {
                diagnostics_.emitError(DiagnosticId::AbstractClassInstantiation, param.location, param.richType.structName);
                return false;
            }
        }
        if (!scopes_.back().emplace(param.name, param.richType).second) {
            diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, param.location, param.name);
            return false;
        }
    }

    for (MemberInit& mi : func->memberInits) {
        for (Expr* arg : mi.args) {
            if (!analyzeExpr(arg)) {
                activeStruct_ = savedActiveStruct;
                activeFunction_ = savedActiveFunction;
                return false;
            }
        }
        if (mi.value != nullptr && mi.args.empty()) {
            if (!analyzeExpr(mi.value)) {
                activeStruct_ = savedActiveStruct;
                activeFunction_ = savedActiveFunction;
                return false;
            }
        }
    }
    if (func->isConstructor && !func->ownerStruct.empty()) {
        const size_t sep = func->ownerStruct.rfind("::");
        const std::string ownerLeaf = (sep == std::string::npos) ? func->ownerStruct : func->ownerStruct.substr(sep + 2);
        for (const MemberInit& mi : func->memberInits) {
            if (mi.memberName == func->ownerStruct || mi.memberName == ownerLeaf) {
                if (func->memberInits.size() > 1) {
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, func->location, "delegating constructor");
                    activeStruct_ = savedActiveStruct;
                    activeFunction_ = savedActiveFunction;
                    return false;
                }
                std::vector<Type> dArgs;
                dArgs.reserve(mi.args.size());
                for (const Expr* arg : mi.args) {
                    Type at = arg->richType;
                    if (!arg->isLValue) {
                        at.isRvalueRef = true;
                    }
                    dArgs.push_back(std::move(at));
                }
                bool ambig = false;
                const FunctionSignature* targetSig = resolveOverload(
                    func->ownerStruct + "::__ctor",
                    dArgs,
                    false,
                    func->location,
                    ambig);
                if (ambig) {
                    activeStruct_ = savedActiveStruct;
                    activeFunction_ = savedActiveFunction;
                    return false;
                }
                if (targetSig == nullptr || targetSig->decl == nullptr || targetSig->decl == func) {
                    diagnostics_.emitError(DiagnosticId::ArgumentCountMismatch, func->location, func->ownerStruct);
                    activeStruct_ = savedActiveStruct;
                    activeFunction_ = savedActiveFunction;
                    return false;
                }
                func->isDelegatingCtor = true;
                func->delegatingTargetDecl = targetSig->decl;
                break;
            }
        }
    }

    const bool savedConstEval = inConstEvalContext_;
    if (func->isConsteval) {
        inConstEvalContext_ = true;
    }

    if (containsCoroutineOps(func->body)) {
        func->isCoroutine = true;
        if (func->returnRichType.base != BaseTypeKind::Struct || func->returnRichType.isPointer()
            || func->returnRichType.isReference || func->returnRichType.structName.empty()) {
            diagnostics_.emitError(DiagnosticId::InvalidCoroutine, func->location, func->name);
            inConstEvalContext_ = savedConstEval;
            activeStruct_.clear();
            return false;
        }
        std::string promiseName = func->returnRichType.structName + "::promise_type";
        auto pit = structs_.find(promiseName);
        if (pit == structs_.end()) {
            const auto ait = aliases_.find(promiseName);
            if (ait != aliases_.end() && ait->second.base == BaseTypeKind::Struct) {
                promiseName = ait->second.structName;
                pit = structs_.find(promiseName);
            }
        }
        if (pit == structs_.end()) {
            diagnostics_.emitError(DiagnosticId::InvalidCoroutine, func->location, func->returnRichType.structName);
            inConstEvalContext_ = savedConstEval;
            activeStruct_.clear();
            return false;
        }
        func->promiseStructName = promiseName;
    }

    functionLabels_.clear();
    if (!collectLabelsInStmt(func->body, functionLabels_, diagnostics_)) {
        inConstEvalContext_ = savedConstEval;
        activeStruct_.clear();
        return false;
    }

    bool alwaysReturns = false;
    for (Stmt* stmt : func->body->statements) {
        bool stmtReturns = false;
        if (!analyzeStmt(stmt, func->returnRichType, stmtReturns)) {
            inConstEvalContext_ = savedConstEval;
            return false;
        }
        alwaysReturns = alwaysReturns || stmtReturns;
    }

    inConstEvalContext_ = savedConstEval;
    activeStruct_ = savedActiveStruct;
    activeFunction_ = savedActiveFunction;
    if (activeDeducedReturn_ == &deducedRet) {
        if (deducedRet.base == BaseTypeKind::Auto) {
            deducedRet = Type::fromTypeKind(TypeKind::Void);
        }
        func->returnRichType = deducedRet;
        func->returnType = deducedRet.toTypeKind();
    }
    activeDeducedReturn_ = savedDeduced;
    if (!func->isCoroutine && func->returnRichType.base != BaseTypeKind::Void && !func->returnRichType.isPointer() && !alwaysReturns) {
        // [ISO/IEC 14882:2024 §6.9.3.1] Falling off the end of main returns 0 implicitly.
        if (func->name != "main") {
            diagnostics_.emitError(DiagnosticId::MissingReturnStatement, func->location, func->name);
            return false;
        }
    }
    return true;
}

bool Sema::analyzeStmt(Stmt* stmt, const Type& expectedReturn, bool& outAlwaysReturns)
{
    outAlwaysReturns = false;

    if (auto* block = dynamic_cast<CompoundStmt*>(stmt)) {
        scopes_.emplace_back();
        blockUsings_.emplace_back();
        for (Stmt* child : block->statements) {
            bool childReturns = false;
            if (!analyzeStmt(child, expectedReturn, childReturns)) {
                blockUsings_.pop_back();
                scopes_.pop_back();
                return false;
            }
            outAlwaysReturns = outAlwaysReturns || childReturns;
        }
        blockUsings_.pop_back();
        scopes_.pop_back();
        return true;
    }

    if (auto* sa = dynamic_cast<StaticAssertDecl*>(stmt)) {
        if (!analyzeExpr(sa->condition)) {
            return false;
        }
        int64_t val = 0;
        if (!evalConstExpr(sa->condition, val) || val == 0) {
            diagnostics_.emitError(DiagnosticId::StaticAssertFailed, sa->location, sa->message);
            return false;
        }
        return true;
    }

    if (auto* varDecl = dynamic_cast<VarDeclStmt*>(stmt)) {
        varDecl->richType = resolveType(varDecl->richType, activeNamespaces_);
        if (varDecl->richType.base == BaseTypeKind::Auto) {
            if (varDecl->initializer == nullptr || !analyzeExpr(varDecl->initializer)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                return false;
            }
            Type deduced = varDecl->initializer->richType;
            deduced.isConst = varDecl->richType.isConst;
            deduced.isReference = varDecl->richType.isReference;
            deduced.isPointeeConst = deduced.isPointeeConst || varDecl->richType.isPointeeConst;
            varDecl->richType = deduced;
        }
        varDecl->type = varDecl->richType.toTypeKind();
        if (varDecl->richType.base == BaseTypeKind::Void && !varDecl->richType.isPointer()) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
            return false;
        }
        if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer() && !varDecl->richType.isReference) {
            const auto sit = structs_.find(varDecl->richType.structName);
            if (sit == structs_.end()) {
                for (const TemplateDecl* td : templates_) {
                    if (td->templatedStruct != nullptr
                        && (td->qualifiedName == varDecl->richType.structName || td->name == varDecl->richType.structName)) {
                        // [ISO/IEC 14882:2024 §13.7.1] Reject unspecialized class template as concrete variable type.
                        diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->richType.structName);
                        return false;
                    }
                }
            } else if (sit->second->isAbstract) {
                diagnostics_.emitError(DiagnosticId::AbstractClassInstantiation, varDecl->location, varDecl->richType.structName);
                return false;
            }
        }
        if (varDecl->initializer != nullptr) {
            if (!analyzeExpr(varDecl->initializer)) {
                return false;
            }
            if (varDecl->initializer->richType.base == BaseTypeKind::Void && !varDecl->initializer->richType.isPointer()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                return false;
            }
            if (!isCompatibleStructPtrInit(
                    varDecl->richType,
                    varDecl->initializer->richType,
                    [&](const std::string& d, const std::string& b) { return isDerivedFrom(d, b); })) {
                // [ISO/IEC 14882:2024 §7.3.12] Reject unrelated struct pointer conversion.
                diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                return false;
            }
            if (varDecl->richType.isPointer() && varDecl->initializer->richType.isPointer()
                && varDecl->richType.base == BaseTypeKind::Struct
                && varDecl->initializer->richType.base == BaseTypeKind::Struct
                && varDecl->richType.structName != varDecl->initializer->richType.structName) {
                uint64_t off = 0;
                bool ambig = false;
                AccessSpecifier baseAcc = AccessSpecifier::Public;
                if (!findBaseSubobjectOffset(
                        varDecl->initializer->richType.structName,
                        varDecl->richType.structName,
                        off,
                        ambig,
                        baseAcc)) {
                    diagnostics_.emitError(
                        ambig ? DiagnosticId::AmbiguousMember : DiagnosticId::TypeMismatch,
                        varDecl->location,
                        varDecl->name);
                    return false;
                }
                if (baseAcc == AccessSpecifier::Private && !isFriendOf(varDecl->initializer->richType.structName)) {
                    diagnostics_.emitError(DiagnosticId::AccessViolation, varDecl->location, varDecl->richType.structName);
                    return false;
                }
            }
            if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer()
                && !varDecl->richType.isReference) {
                const std::string ctorKey = varDecl->richType.structName + "::__ctor";
                if (overloads_.contains(ctorKey)) {
                    Type initArgT = varDecl->initializer->richType;
                    if (!varDecl->initializer->isLValue) {
                        initArgT.isRvalueRef = true;
                    }
                    bool ambiguous = false;
                    const FunctionSignature* ctorSig = resolveOverload(
                        ctorKey,
                        { initArgT },
                        false,
                        varDecl->location,
                        ambiguous);
                    if (ambiguous) {
                        return false;
                    }
                    if (ctorSig != nullptr && ctorSig->decl != nullptr && isExplicitConstructorOrOp(ctorSig->decl)) {
                        diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                        return false;
                    }
                    if (ctorSig != nullptr) {
                        if (!checkMemberAccess(ctorSig->decl->ownerStruct, ctorSig->decl->access, varDecl->location, ctorKey)) {
                            return false;
                        }
                        varDecl->resolvedDecl = ctorSig->decl;
                    } else if (varDecl->initializer->richType.structName != varDecl->richType.structName) {
                        diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                        return false;
                    }
                }
            } else if (!varDecl->richType.isPointer() && !varDecl->richType.isReference
                && varDecl->initializer->richType.base == BaseTypeKind::Struct
                && !varDecl->initializer->richType.isPointer()) {
                const ImplicitConversionSequence convIcs = buildICS(
                    varDecl->initializer,
                    varDecl->initializer->richType,
                    varDecl->richType,
                    true,
                    false,
                    false);
                if (convIcs.isValid() && convIcs.rank == ConversionRank::UserDefined
                    && convIcs.userConvDecl != nullptr && !convIcs.isUserConvCtor) {
                    auto memOwned = std::make_unique<MemberExpr>();
                    memOwned->location = varDecl->initializer->location;
                    memOwned->base = varDecl->initializer;
                    memOwned->memberName = convIcs.userConvDecl->name;
                    memOwned->isArrow = false;
                    MemberExpr* memRaw = memOwned.get();
                    tu_->synthesizedNodes.push_back(std::move(memOwned));

                    auto convCall = std::make_unique<CallExpr>();
                    convCall->location = varDecl->initializer->location;
                    convCall->callee = convIcs.userConvDecl->name;
                    convCall->calleeExpr = memRaw;
                    convCall->resolvedDecl = convIcs.userConvDecl;
                    convCall->resolvedCallee = convIcs.userConvDecl->qualifiedName;
                    convCall->richType = convIcs.userConvDecl->returnRichType;
                    convCall->inferredType = convIcs.userConvDecl->returnRichType.toTypeKind();
                    varDecl->initializer = convCall.get();
                    tu_->synthesizedNodes.push_back(std::move(convCall));
                }
            }
            if (varDecl->isConstexpr && varDecl->richType.isIntegral()) {
                int64_t val = 0;
                if (evalConstExpr(varDecl->initializer, val)) {
                    constants_[varDecl->name] = val;
                    auto folded = std::make_unique<IntLiteralExpr>();
                    folded->location = varDecl->initializer->location;
                    folded->value = val;
                    folded->richType = varDecl->richType;
                    folded->inferredType = varDecl->richType.toTypeKind();
                    folded->is64Bit = (varDecl->richType.scalarSizeBytes() == 8);
                    folded->isUnsigned = varDecl->richType.isUnsigned();
                    varDecl->initializer = folded.get();
                    tu_->synthesizedNodes.push_back(std::move(folded));
                }
            }
        }
        for (Expr* elem : varDecl->initValues) {
            if (!analyzeExpr(elem)) {
                return false;
            }
        }
        if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer()
            && !varDecl->richType.isReference && !varDecl->initValues.empty()) {
            const std::string ctorKey = varDecl->richType.structName + "::__ctor";
            if (overloads_.contains(ctorKey)) {
                std::vector<Type> ctorArgs;
                ctorArgs.reserve(varDecl->initValues.size());
                for (const Expr* elem : varDecl->initValues) {
                    Type et = elem->richType;
                    if (!elem->isLValue) {
                        et.isRvalueRef = true;
                    }
                    ctorArgs.push_back(std::move(et));
                }
                bool ambiguous = false;
                const FunctionSignature* ctorSig = resolveOverload(ctorKey, ctorArgs, false, varDecl->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
                if (ctorSig == nullptr) {
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                    return false;
                }
                if (!checkMemberAccess(ctorSig->decl->ownerStruct, ctorSig->decl->access, varDecl->location, ctorKey)) {
                    return false;
                }
                varDecl->resolvedDecl = ctorSig->decl;
            }
        }
        if (!scopes_.back().emplace(varDecl->name, varDecl->richType).second) {
            diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, varDecl->location, varDecl->name);
            return false;
        }
        return true;
    }

    if (auto* ret = dynamic_cast<ReturnStmt*>(stmt)) {
        const bool autoReturn = (expectedReturn.base == BaseTypeKind::Auto && expectedReturn.pointerDepth == 0);
        const bool voidReturn = (expectedReturn.base == BaseTypeKind::Void && expectedReturn.pointerDepth == 0);
        if (autoReturn) {
            if (ret->value == nullptr) {
                if (activeDeducedReturn_ != nullptr && activeDeducedReturn_->base == BaseTypeKind::Auto) {
                    *activeDeducedReturn_ = Type::fromTypeKind(TypeKind::Void);
                }
            } else {
                if (!analyzeExpr(ret->value)) {
                    return false;
                }
                if (activeDeducedReturn_ != nullptr && activeDeducedReturn_->base == BaseTypeKind::Auto) {
                    Type deduced = ret->value->richType;
                    deduced.isReference = false;
                    deduced.isConst = false;
                    *activeDeducedReturn_ = deduced;
                }
            }
        } else if (voidReturn) {
            if (ret->value != nullptr) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, ret->location, "void return");
                return false;
            }
        } else {
            if (auto* initList = dynamic_cast<InitListExpr*>(ret->value); initList != nullptr && initList->typeName.empty()) {
                initList->richType = expectedReturn;
                initList->inferredType = expectedReturn.toTypeKind();
            }
            if (ret->value == nullptr || !analyzeExpr(ret->value)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, ret->location, "return value");
                return false;
            }
            if (ret->value->richType.base == BaseTypeKind::Void && ret->value->richType.pointerDepth == 0) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, ret->location, "void return value");
                return false;
            }
            if (!expectedReturn.isPointer() && !expectedReturn.isReference
                && expectedReturn.base == BaseTypeKind::Struct
                && (ret->value->richType.base != BaseTypeKind::Struct
                    || ret->value->richType.structName != expectedReturn.structName)) {
                const std::string ctorKey = expectedReturn.structName + "::__ctor";
                if (overloads_.contains(ctorKey)) {
                    Type retArgT = ret->value->richType;
                    if (!ret->value->isLValue) {
                        retArgT.isRvalueRef = true;
                    }
                    bool ambiguous = false;
                    const FunctionSignature* ctorSig = resolveOverload(
                        ctorKey,
                        { retArgT },
                        false,
                        ret->location,
                        ambiguous);
                    if (ambiguous) {
                        return false;
                    }
                    if (ctorSig != nullptr) {
                        if (ctorSig->decl != nullptr && isExplicitConstructorOrOp(ctorSig->decl)) {
                            diagnostics_.emitError(DiagnosticId::TypeMismatch, ret->location, "explicit constructor");
                            return false;
                        }
                        auto convOwned = std::make_unique<CallExpr>();
                        convOwned->location = ret->value->location;
                        convOwned->callee = expectedReturn.structName;
                        convOwned->args.push_back(ret->value);
                        convOwned->resolvedDecl = ctorSig->decl;
                        convOwned->resolvedCallee = ctorKey;
                        convOwned->richType = expectedReturn;
                        convOwned->inferredType = TypeKind::Int64;
                        ret->value = convOwned.get();
                        tu_->synthesizedNodes.push_back(std::move(convOwned));
                    }
                }
            }
        }
        outAlwaysReturns = true;
        return true;
    }

    if (auto* coRet = dynamic_cast<CoReturnStmt*>(stmt)) {
        if (coRet->value != nullptr && !analyzeExpr(coRet->value)) {
            return false;
        }
        outAlwaysReturns = true;
        return true;
    }

    if (auto* exprStmt = dynamic_cast<ExprStmt*>(stmt)) {
        return analyzeExpr(exprStmt->expr);
    }

    if (auto* ifStmt = dynamic_cast<IfStmt*>(stmt)) {
        if (ifStmt->init != nullptr) {
            scopes_.emplace_back();
            bool dummyRet = false;
            if (!analyzeStmt(ifStmt->init, expectedReturn, dummyRet)) {
                scopes_.pop_back();
                return false;
            }
        }
        if (!analyzeExpr(ifStmt->condition) || !convertToBoolIfStruct(ifStmt->condition)
            || !isScalarOrPointer(ifStmt->condition->richType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, ifStmt->location, "if condition");
            if (ifStmt->init != nullptr) {
                scopes_.pop_back();
            }
            return false;
        }
        if (ifStmt->isConstexpr) {
            int64_t condVal = 0;
            if (evalConstExpr(ifStmt->condition, condVal)) {
                ifStmt->condition->hasConstValue = true;
                ifStmt->condition->constValue = condVal;
                bool branchRet = false;
                bool ok = true;
                if (condVal != 0) {
                    ok = analyzeStmt(ifStmt->thenBranch, expectedReturn, branchRet);
                } else if (ifStmt->elseBranch != nullptr) {
                    ok = analyzeStmt(ifStmt->elseBranch, expectedReturn, branchRet);
                }
                if (ifStmt->init != nullptr) {
                    scopes_.pop_back();
                }
                outAlwaysReturns = branchRet;
                return ok;
            }
        }
        bool thenReturns = false;
        if (!analyzeStmt(ifStmt->thenBranch, expectedReturn, thenReturns)) {
            if (ifStmt->init != nullptr) {
                scopes_.pop_back();
            }
            return false;
        }
        bool elseReturns = false;
        if (ifStmt->elseBranch != nullptr) {
            if (!analyzeStmt(ifStmt->elseBranch, expectedReturn, elseReturns)) {
                if (ifStmt->init != nullptr) {
                    scopes_.pop_back();
                }
                return false;
            }
        }
        if (ifStmt->init != nullptr) {
            scopes_.pop_back();
        }
        outAlwaysReturns = thenReturns && elseReturns;
        return true;
    }

    if (auto* ws = dynamic_cast<WhileStmt*>(stmt)) {
        if (!analyzeExpr(ws->condition) || !convertToBoolIfStruct(ws->condition)
            || !isScalarOrPointer(ws->condition->richType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, ws->location, "while condition");
            return false;
        }
        ++loopDepth_;
        bool bodyReturns = false;
        const bool ok = analyzeStmt(ws->body, expectedReturn, bodyReturns);
        --loopDepth_;
        return ok;
    }

    if (auto* fs = dynamic_cast<ForStmt*>(stmt)) {
        scopes_.emplace_back();
        if (fs->init != nullptr) {
            bool dummyRet = false;
            if (!analyzeStmt(fs->init, expectedReturn, dummyRet)) {
                scopes_.pop_back();
                return false;
            }
        }
        if (fs->condition != nullptr) {
            if (!analyzeExpr(fs->condition) || !convertToBoolIfStruct(fs->condition)
                || !isScalarOrPointer(fs->condition->richType)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, fs->location, "for condition");
                scopes_.pop_back();
                return false;
            }
        }
        if (fs->increment != nullptr && !analyzeExpr(fs->increment)) {
            scopes_.pop_back();
            return false;
        }
        ++loopDepth_;
        bool bodyReturns = false;
        const bool ok = analyzeStmt(fs->body, expectedReturn, bodyReturns);
        --loopDepth_;
        scopes_.pop_back();
        return ok;
    }

    if (auto* bs = dynamic_cast<BreakStmt*>(stmt)) {
        if (loopDepth_ <= 0 && switchDepth_ <= 0) {
            diagnostics_.emitError(DiagnosticId::VerifierFailure, bs->location, "break outside loop or switch");
            return false;
        }
        return true;
    }

    if (auto* cs = dynamic_cast<ContinueStmt*>(stmt)) {
        if (loopDepth_ <= 0) {
            diagnostics_.emitError(DiagnosticId::VerifierFailure, cs->location, "continue outside loop");
            return false;
        }
        return true;
    }

    if (auto* dw = dynamic_cast<DoWhileStmt*>(stmt)) {
        ++loopDepth_;
        bool bodyReturns = false;
        const bool ok = analyzeStmt(dw->body, expectedReturn, bodyReturns);
        --loopDepth_;
        if (!ok) {
            return false;
        }
        if (!analyzeExpr(dw->condition) || !convertToBoolIfStruct(dw->condition)
            || !isScalarOrPointer(dw->condition->richType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, dw->location, "do-while condition");
            return false;
        }
        return true;
    }

    if (auto* sw = dynamic_cast<SwitchStmt*>(stmt)) {
        if (sw->init != nullptr) {
            scopes_.emplace_back();
            bool dummyRet = false;
            if (!analyzeStmt(sw->init, expectedReturn, dummyRet)) {
                scopes_.pop_back();
                return false;
            }
        }
        if (!analyzeExpr(sw->condition)) {
            if (sw->init != nullptr) {
                scopes_.pop_back();
            }
            return false;
        }
        const Type& condT = sw->condition->richType;
        if (!condT.isIntegral() && condT.base != BaseTypeKind::Enum) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, sw->location, "switch condition");
            if (sw->init != nullptr) {
                scopes_.pop_back();
            }
            return false;
        }
        std::unordered_set<int64_t> seenCases;
        bool seenDefault = false;
        ++switchDepth_;
        scopes_.emplace_back();
        for (SwitchCase& sc : sw->cases) {
            if (sc.isDefault) {
                if (seenDefault) {
                    scopes_.pop_back();
                    --switchDepth_;
                    if (sw->init != nullptr) {
                        scopes_.pop_back();
                    }
                    diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, sw->location, "default");
                    return false;
                }
                seenDefault = true;
            } else {
                if (!analyzeExpr(sc.value) || !evalConstExpr(sc.value, sc.evaluatedValue)) {
                    scopes_.pop_back();
                    --switchDepth_;
                    if (sw->init != nullptr) {
                        scopes_.pop_back();
                    }
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, sw->location, "case constant");
                    return false;
                }
                if (!seenCases.insert(sc.evaluatedValue).second) {
                    scopes_.pop_back();
                    --switchDepth_;
                    if (sw->init != nullptr) {
                        scopes_.pop_back();
                    }
                    diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, sw->location, "case");
                    return false;
                }
            }
            for (Stmt* child : sc.body) {
                bool childRet = false;
                if (!analyzeStmt(child, expectedReturn, childRet)) {
                    scopes_.pop_back();
                    --switchDepth_;
                    if (sw->init != nullptr) {
                        scopes_.pop_back();
                    }
                    return false;
                }
            }
        }
        scopes_.pop_back();
        --switchDepth_;
        if (sw->init != nullptr) {
            scopes_.pop_back();
        }
        return true;
    }

    if (auto* ls = dynamic_cast<LabelStmt*>(stmt)) {
        bool dummyRet = false;
        const bool ok = analyzeStmt(ls->stmt, expectedReturn, dummyRet);
        outAlwaysReturns = dummyRet;
        return ok;
    }

    if (auto* gs = dynamic_cast<GotoStmt*>(stmt)) {
        if (!functionLabels_.contains(gs->targetLabel)) {
            diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, gs->location, gs->targetLabel);
            return false;
        }
        return true;
    }

    if (auto* rf = dynamic_cast<RangeForStmt*>(stmt)) {
        if (rf->init != nullptr) {
            scopes_.emplace_back();
            bool dummyRet = false;
            if (!analyzeStmt(rf->init, expectedReturn, dummyRet)) {
                scopes_.pop_back();
                return false;
            }
        }
        if (!analyzeExpr(rf->rangeExpr)) {
            if (rf->init != nullptr) {
                scopes_.pop_back();
            }
            return false;
        }
        Type rangeT = rf->rangeExpr->richType;
        rangeT.isReference = false;
        Type elemT;
        if (rangeT.isArray()) {
            elemT = rangeT;
            elemT.arrayLength = 0;
        } else if (rangeT.base == BaseTypeKind::Struct && !rangeT.isPointer()) {
            const std::string beginSym = rangeT.structName + "::begin";
            const std::string endSym = rangeT.structName + "::end";
            const std::string dataSym = rangeT.structName + "::data";
            const std::string sizeSym = rangeT.structName + "::size";
            const auto bit = functions_.find(beginSym);
            const auto eit = functions_.find(endSym);
            if (bit != functions_.end() && eit != functions_.end() && bit->second.returnType.isPointer()) {
                rf->hasBeginEnd = true;
                rf->beginCallee = beginSym;
                rf->endCallee = endSym;
                elemT = bit->second.returnType;
                --elemT.pointerDepth;
                elemT.isConst = elemT.isPointeeConst;
                elemT.isPointeeConst = false;
            } else {
                const auto dit = functions_.find(dataSym);
                const auto sit = functions_.find(sizeSym);
                if (dit != functions_.end() && sit != functions_.end() && dit->second.returnType.isPointer()) {
                    rf->hasDataSize = true;
                    rf->dataCallee = dataSym;
                    rf->sizeCallee = sizeSym;
                    elemT = dit->second.returnType;
                    --elemT.pointerDepth;
                    elemT.isConst = elemT.isPointeeConst;
                    elemT.isPointeeConst = false;
                } else {
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, rf->location, "range-for expression");
                    if (rf->init != nullptr) {
                        scopes_.pop_back();
                    }
                    return false;
                }
            }
        } else {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, rf->location, "range-for expression");
            if (rf->init != nullptr) {
                scopes_.pop_back();
            }
            return false;
        }
        rf->elemType = elemT;
        rf->varType = resolveType(rf->varType, activeNamespaces_);
        if (rf->varType.base == BaseTypeKind::Auto) {
            Type deduced = elemT;
            deduced.isConst = rf->varType.isConst || elemT.isConst;
            deduced.isReference = rf->isRef;
            rf->varType = deduced;
        }
        scopes_.emplace_back();
        if (!rf->bindingNames.empty()) {
            const Type& bt = elemT;
            if (bt.base == BaseTypeKind::Struct && !bt.isPointer()) {
                const auto sit = structs_.find(bt.structName);
                if (sit == structs_.end() || sit->second->fields.size() != rf->bindingNames.size()) {
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, rf->location, "structured binding range element");
                    scopes_.pop_back();
                    if (rf->init != nullptr) {
                        scopes_.pop_back();
                    }
                    return false;
                }
                for (size_t i = 0; i < rf->bindingNames.size(); ++i) {
                    scopes_.back()[rf->bindingNames[i]] = sit->second->fields[i].type;
                }
            } else {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, rf->location, "structured binding range element");
                scopes_.pop_back();
                if (rf->init != nullptr) {
                    scopes_.pop_back();
                }
                return false;
            }
        } else {
            scopes_.back()[rf->varName] = rf->varType;
        }
        ++loopDepth_;
        bool bodyRet = false;
        const bool ok = analyzeStmt(rf->body, expectedReturn, bodyRet);
        --loopDepth_;
        scopes_.pop_back();
        if (rf->init != nullptr) {
            scopes_.pop_back();
        }
        return ok;
    }

    if (auto* sb = dynamic_cast<StructuredBindingStmt*>(stmt)) {
        if (!analyzeExpr(sb->initializer)) {
            return false;
        }
        Type initT = sb->initializer->richType;
        initT.isReference = false;
        initT.isRvalueRef = false;
        if (initT.base == BaseTypeKind::Struct && !initT.isPointer()) {
            const auto sit = structs_.find(initT.structName);
            if (sit == structs_.end() || sit->second->fields.size() != sb->names.size()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, sb->location, "structured binding arity");
                return false;
            }
            for (size_t i = 0; i < sb->names.size(); ++i) {
                Type bt = sit->second->fields[i].type;
                bt.isConst = bt.isConst || sb->declType.isConst;
                bt.isReference = sb->declType.isReference;
                scopes_.back()[sb->names[i]] = bt;
            }
            return true;
        }
        if (initT.isArray() && initT.arrayLength == sb->names.size()) {
            Type elemT = initT;
            elemT.arrayLength = 0;
            elemT.isConst = elemT.isConst || sb->declType.isConst;
            elemT.isReference = sb->declType.isReference;
            for (const std::string& bname : sb->names) {
                scopes_.back()[bname] = elemT;
            }
            return true;
        }
        diagnostics_.emitError(DiagnosticId::TypeMismatch, sb->location, "structured binding initializer");
        return false;
    }

    if (auto* as = dynamic_cast<AssumeStmt*>(stmt)) {
        return analyzeExpr(as->condition);
    }

    if (auto* ud = dynamic_cast<UsingDecl*>(stmt)) {
        if (!blockUsings_.empty()) {
            blockUsings_.back().push_back(ud);
        }
        return true;
    }

    if (auto* ic = dynamic_cast<IfConstevalStmt*>(stmt)) {
        const bool saved = inConstEvalContext_;
        if (!ic->isNegated) {
            inConstEvalContext_ = true;
        }
        bool thenRet = false;
        if (!analyzeStmt(ic->constevalBranch, expectedReturn, thenRet)) {
            inConstEvalContext_ = saved;
            return false;
        }
        inConstEvalContext_ = saved;
        bool elseRet = false;
        if (ic->runtimeBranch != nullptr) {
            if (!analyzeStmt(ic->runtimeBranch, expectedReturn, elseRet)) {
                return false;
            }
        }
        outAlwaysReturns = thenRet && (ic->runtimeBranch != nullptr && elseRet);
        return true;
    }

    if (auto* ts = dynamic_cast<TryStmt*>(stmt)) {
        if (target_.noExceptions) {
            diagnostics_.emitError(DiagnosticId::ExceptionsDisabled, ts->location, "try");
            return false;
        }
        bool tryRet = false;
        if (!analyzeStmt(ts->tryBody, expectedReturn, tryRet)) {
            return false;
        }
        for (CatchClause& cc : ts->catches) {
            scopes_.emplace_back();
            if (!cc.isCatchAll) {
                cc.catchType = resolveType(cc.catchType, activeNamespaces_);
                if (!cc.varName.empty()) {
                    Type bindT = cc.catchType;
                    bindT.isReference = false;
                    scopes_.back()[cc.varName] = bindT;
                }
            }
            bool catchRet = false;
            if (!analyzeStmt(cc.body, expectedReturn, catchRet)) {
                scopes_.pop_back();
                return false;
            }
            scopes_.pop_back();
        }
        return true;
    }

    if (auto* asms = dynamic_cast<AsmStmt*>(stmt)) {
        if (asms->asmTemplate.empty()) {
            diagnostics_.emitError(DiagnosticId::InvalidInlineAsm, asms->location, "empty template");
            return false;
        }
        for (AsmOperand& outOp : asms->outputs) {
            if (!analyzeExpr(outOp.expr) || !outOp.expr->isLValue) {
                diagnostics_.emitError(DiagnosticId::InvalidInlineAsm, asms->location, "non-lvalue output");
                return false;
            }
        }
        for (AsmOperand& inOp : asms->inputs) {
            if (!analyzeExpr(inOp.expr)) {
                diagnostics_.emitError(DiagnosticId::InvalidInlineAsm, asms->location, "invalid input");
                return false;
            }
        }
        return true;
    }

    return false;
}

bool Sema::analyzeExpr(Expr* expr)
{
    if (expr == nullptr) {
        return false;
    }

    if (auto* lit = dynamic_cast<IntLiteralExpr*>(expr)) {
        if (lit->richType.base == BaseTypeKind::Int8) {
            lit->inferredType = TypeKind::Int32;
            return true;
        }
        Type t { };
        if (lit->is64Bit) {
            t.base = lit->isUnsigned ? BaseTypeKind::UInt64 : BaseTypeKind::Int64;
        } else {
            t.base = lit->isUnsigned ? BaseTypeKind::UInt32 : BaseTypeKind::Int32;
        }
        lit->richType = t;
        lit->inferredType = t.toTypeKind();
        return true;
    }

    if (auto* fl = dynamic_cast<FloatLiteralExpr*>(expr)) {
        fl->richType = Type::fromTypeKind(fl->isFloat32 ? TypeKind::Float32 : TypeKind::Float64);
        fl->inferredType = fl->richType.toTypeKind();
        return true;
    }

    if (auto* lit = dynamic_cast<BoolLiteralExpr*>(expr)) {
        lit->richType = Type::fromTypeKind(TypeKind::Bool);
        lit->inferredType = TypeKind::Bool;
        return true;
    }

    if (auto* lit = dynamic_cast<NullLiteralExpr*>(expr)) {
        lit->richType.base = BaseTypeKind::NullPtr;
        lit->inferredType = TypeKind::Int64;
        return true;
    }

    if (auto* init = dynamic_cast<InitListExpr*>(expr)) {
        if (!init->typeName.empty()) {
            Type t { };
            t.base = BaseTypeKind::Struct;
            t.structName = init->typeName;
            t.templateArgs = init->templateArgs;
            t = resolveType(t, activeNamespaces_);
            init->richType = t;
            init->inferredType = t.toTypeKind();
        } else {
            init->inferredType = init->richType.toTypeKind();
        }
        for (Expr* elem : init->elements) {
            if (!analyzeExpr(elem)) {
                return false;
            }
        }
        return true;
    }

    if (auto* cy = dynamic_cast<CoYieldExpr*>(expr)) {
        if (cy->value != nullptr && !analyzeExpr(cy->value)) {
            return false;
        }
        cy->richType = Type::fromTypeKind(TypeKind::Void);
        cy->inferredType = TypeKind::Void;
        return true;
    }

    if (auto* ca = dynamic_cast<CoAwaitExpr*>(expr)) {
        if (ca->operand != nullptr && !analyzeExpr(ca->operand)) {
            return false;
        }
        ca->richType = Type::fromTypeKind(TypeKind::Void);
        ca->inferredType = TypeKind::Void;
        return true;
    }

    if (auto* lit = dynamic_cast<StringLiteralExpr*>(expr)) {
        Type t { };
        t.base = BaseTypeKind::Int8;
        t.pointerDepth = 1;
        t.isPointeeConst = true;
        lit->richType = t;
        lit->inferredType = TypeKind::Int64;
        return true;
    }

    if (auto* te = dynamic_cast<ThisExpr*>(expr)) {
        Type found { };
        if (!lookupVar("this", found)) {
            diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, te->location, "this");
            return false;
        }
        te->richType = found;
        te->inferredType = TypeKind::Int64;
        return true;
    }

    if (auto* ref = dynamic_cast<DeclRefExpr*>(expr)) {
        Type found { };
        if (lookupVar(ref->name, found)) {
            ref->richType = found;
            ref->inferredType = found.toTypeKind();
            ref->isLValue = !found.isArray();
            return true;
        }
        int64_t cval = 0;
        if (lookupConstant(ref->name, cval)) {
            Type constT = Type::fromTypeKind(TypeKind::Int64);
            std::string sgKey;
            if (scopeGraph_.resolveValueOrConstantName(ref->name, activeNamespaces_, blockUsings_, sgKey)) {
                const size_t sep = sgKey.rfind("::");
                if (sep != std::string::npos) {
                    const std::string enumQName = sgKey.substr(0, sep);
                    const auto eit = enums_.find(enumQName);
                    if (eit != enums_.end() && eit->second != nullptr) {
                        constT = eit->second->underlyingType;
                        constT.base = BaseTypeKind::Enum;
                        constT.structName = enumQName;
                    }
                }
            }
            ref->richType = constT;
            ref->inferredType = constT.toTypeKind();
            ref->hasConstValue = true;
            ref->constValue = cval;
            return true;
        }
        if (!activeStruct_.empty()) {
            const auto sit = structs_.find(activeStruct_);
            if (sit != structs_.end() && sit->second != nullptr) {
                StructField fld;
                bool ambig = false;
                if (resolveFieldLookup(sit->second, ref->name, fld, ambig)) {
                    if (!checkMemberAccess(fld.ownerStruct, fld.access, ref->location, ref->name)) {
                        return false;
                    }
                    ref->richType = fld.type;
                    ref->inferredType = fld.type.toTypeKind();
                    ref->isLValue = !fld.type.isArray();
                    return true;
                }
                if (ambig) {
                    diagnostics_.emitError(DiagnosticId::AmbiguousMember, ref->location, ref->name);
                    return false;
                }
            }
        }
        diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, ref->location, ref->name);
        return false;
    }

    if (auto* qref = dynamic_cast<QualifiedRefExpr*>(expr)) {
        // Resolve template struct scope like std::is_same<A, B>::value.
        std::string scopeStr;
        for (size_t i = 0; i < qref->scopes.size(); ++i) {
            if (i > 0) {
                scopeStr.append("::");
            }
            const bool hasScopeArgs = (i < qref->scopeHasTemplateArgs.size() && qref->scopeHasTemplateArgs[i])
                || (i < qref->scopeTemplateArgs.size() && !qref->scopeTemplateArgs[i].empty());
            if (hasScopeArgs) {
                const std::string base = scopeStr + qref->scopes[i];
                const std::vector<Type> emptyArgs;
                const auto& scopeArgs = i < qref->scopeTemplateArgs.size() ? qref->scopeTemplateArgs[i] : emptyArgs;
                const std::string inst = instantiateStructTemplate(base, scopeArgs, activeNamespaces_);
                if (!inst.empty()) {
                    scopeStr = inst;
                    continue;
                }
            }
            scopeStr.append(qref->scopes[i]);
        }

        if (!scopeStr.empty()) {
            scopeStr = scopeGraph_.canonicalizeNamespace(scopeStr, activeNamespaces_);
        }
        const std::string full = scopeStr.empty() ? qref->name : (scopeStr + "::" + qref->name);
        qref->resolvedQualifiedName = full;

        if (qref->hasTemplateArgs || !qref->templateArgs.empty()) {
            std::vector<Type> resolvedArgs = qref->templateArgs;
            for (Type& a : resolvedArgs) {
                if (a.base != BaseTypeKind::TemplateParam) {
                    a = resolveType(a, activeNamespaces_);
                }
            }
            TemplateDecl* matchedVarTmpl = nullptr;
            for (TemplateDecl* td : templates_) {
                if (td->templatedVar != nullptr && (td->qualifiedName == full || td->name == full)) {
                    const bool isVariadic = !td->params.empty() && td->params.back().isParameterPack;
                    const bool arityOk = isVariadic ? (resolvedArgs.size() >= td->params.size() - 1)
                                                    : (td->params.size() == resolvedArgs.size());
                    if (arityOk) {
                        matchedVarTmpl = td;
                        break;
                    }
                }
            }
            if (matchedVarTmpl != nullptr) {
                std::string instKey = matchedVarTmpl->qualifiedName + "<";
                for (size_t i = 0; i < resolvedArgs.size(); ++i) {
                    if (i > 0) {
                        instKey.push_back(',');
                    }
                    instKey.append(formatTypeKey(resolvedArgs[i]));
                }
                instKey.push_back('>');

                if (!constants_.contains(instKey)) {
                    std::unordered_map<std::string, Type> typeBindings;
                    std::unordered_map<std::string, int64_t> valBindings;
                    PackBindings packBindings;
                    bindTemplateParams(
                        matchedVarTmpl->params,
                        resolvedArgs,
                        typeBindings,
                        valBindings,
                        packBindings,
                        false,
                        [&](const Type& defT) { return resolveType(defT, matchedVarTmpl->scopeNamespaces); });
                    Expr* clonedInit = cloneExpr(
                        matchedVarTmpl->templatedVar->initializer,
                        typeBindings,
                        valBindings,
                        tu_,
                        &packBindings);
                    const auto savedNs = activeNamespaces_;
                    activeNamespaces_ = matchedVarTmpl->scopeNamespaces;
                    if (clonedInit != nullptr && analyzeExpr(clonedInit)) {
                        int64_t val = 0;
                        if (evalConstExpr(clonedInit, val)) {
                            constants_[instKey] = val;
                        }
                    }
                    activeNamespaces_ = savedNs;
                }
                qref->resolvedQualifiedName = instKey;
                qref->richType = resolveType(matchedVarTmpl->templatedVar->type, matchedVarTmpl->scopeNamespaces);
                qref->inferredType = qref->richType.toTypeKind();
                const auto cvIt = constants_.find(instKey);
                if (cvIt != constants_.end()) {
                    qref->hasConstValue = true;
                    qref->constValue = cvIt->second;
                }
                return true;
            }
        }

        int64_t cval = 0;
        if (lookupConstant(full, cval)) {
            Type constT = Type::fromTypeKind(TypeKind::Int64);
            if (!scopeStr.empty()) {
                const auto eit = enums_.find(scopeStr);
                if (eit != enums_.end() && eit->second != nullptr) {
                    constT = eit->second->underlyingType;
                    constT.base = BaseTypeKind::Enum;
                    constT.structName = scopeStr;
                }
            }
            qref->richType = constT;
            qref->inferredType = constT.toTypeKind();
            qref->hasConstValue = true;
            qref->constValue = cval;
            return true;
        }
        Type gType { };
        if (lookupVar(full, gType)) {
            qref->richType = gType;
            qref->inferredType = gType.toTypeKind();
            qref->isLValue = !gType.isArray();
            return true;
        }
        diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, qref->location, full);
        return false;
    }

    if (auto* unary = dynamic_cast<UnaryExpr*>(expr)) {
        if (!analyzeExpr(unary->operand)) {
            return false;
        }
        const Type& opT = unary->operand->richType;
        if (unary->op == UnaryOp::AddressOf) {
            if (!unary->operand->isLValue) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, unary->location, "address-of rvalue");
                return false;
            }
            Type ptrT = opT;
            ptrT.isReference = false;
            ptrT.isRvalueRef = false;
            if (ptrT.pointerDepth == 0) {
                ptrT.isPointeeConst = ptrT.isConst;
                ptrT.isPointeeVolatile = ptrT.isVolatile;
                ptrT.isConst = false;
                ptrT.isVolatile = false;
            }
            ++ptrT.pointerDepth;
            if (tu_ != nullptr && tu_->typeSystem != nullptr && ptrT.canonicalType.isValid()) {
                ptrT.canonicalType = tu_->typeSystem->getPointerTo(ptrT.canonicalType);
            } else {
                ptrT.canonicalType = QualType { };
            }
            unary->richType = ptrT;
            unary->inferredType = TypeKind::Int64;
            return true;
        }
        if (unary->op == UnaryOp::Deref) {
            if (!opT.isPointer() && opT.base == BaseTypeKind::Struct) {
                bool ambiguous = false;
                const bool isConstRec = opT.isConst || opT.isPointeeConst;
                const FunctionSignature* sig = resolveOverload(opT.structName + "::operator*", { }, isConstRec, unary->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
                if (sig != nullptr) {
                    unary->resolvedDecl = sig->decl;
                    unary->richType = sig->returnType;
                    unary->inferredType = sig->returnType.toTypeKind();
                    unary->isLValue = unary->richType.isReference;
                    return true;
                }
            }
            if (!opT.isPointer()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, unary->location, "dereference non-pointer");
                return false;
            }
            Type valT = opT;
            --valT.pointerDepth;
            if (valT.pointerDepth == 0) {
                valT.isConst = opT.isPointeeConst;
                valT.isVolatile = opT.isPointeeVolatile;
                valT.isPointeeConst = false;
                valT.isPointeeVolatile = false;
            }
            unary->richType = valT;
            unary->inferredType = valT.toTypeKind();
            unary->isLValue = true;
            return true;
        }
        if (unary->op == UnaryOp::Negate && opT.base == BaseTypeKind::Struct && !opT.isPointer()) {
            bool ambiguous = false;
            const bool isConstRec = opT.isConst || opT.isPointeeConst;
            const FunctionSignature* sig = resolveOverload(opT.structName + "::operator-", { }, isConstRec, unary->location, ambiguous);
            if (ambiguous) {
                return false;
            }
            if (sig == nullptr) {
                sig = resolveOverload("operator-", { opT }, false, unary->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
            }
            if (sig != nullptr) {
                unary->resolvedDecl = sig->decl;
                unary->richType = sig->returnType;
                unary->inferredType = sig->returnType.toTypeKind();
                return true;
            }
        }
        if (unary->op == UnaryOp::LogicalNot && opT.base == BaseTypeKind::Struct && !opT.isPointer()) {
            bool ambiguous = false;
            const bool isConstRec = opT.isConst || opT.isPointeeConst;
            const FunctionSignature* sig = resolveOverload(opT.structName + "::operator!", { }, isConstRec, unary->location, ambiguous);
            if (ambiguous) {
                return false;
            }
            if (sig != nullptr) {
                unary->resolvedDecl = sig->decl;
                unary->richType = sig->returnType;
                unary->inferredType = sig->returnType.toTypeKind();
                return true;
            }
            if (!convertToBoolIfStruct(unary->operand)) {
                return false;
            }
        }
        const Type& checkedOpT = unary->operand->richType;
        if (!isScalarOrPointer(checkedOpT)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, unary->location, "unary operand");
            return false;
        }
        if (unary->op == UnaryOp::BitNot && checkedOpT.isFloatingPoint()) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, unary->location, "bitwise not on float");
            return false;
        }
        if (unary->op == UnaryOp::LogicalNot) {
            unary->richType = Type::fromTypeKind(TypeKind::Bool);
            unary->inferredType = TypeKind::Bool;
        } else if (checkedOpT.isFloatingPoint()) {
            unary->richType = checkedOpT;
            unary->inferredType = checkedOpT.toTypeKind();
        } else {
            unary->richType = (checkedOpT.scalarSizeBytes() < 4) ? Type::fromTypeKind(TypeKind::Int32) : checkedOpT;
            unary->inferredType = unary->richType.toTypeKind();
        }
        return true;
    }

    if (auto* inc = dynamic_cast<IncDecExpr*>(expr)) {
        if (!analyzeExpr(inc->operand) || !inc->operand->isLValue) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, inc->location, "inc/dec operand");
            return false;
        }
        const Type& opT = inc->operand->richType;
        if (opT.base == BaseTypeKind::Struct && !opT.isPointer()) {
            const std::string opName = inc->isIncrement ? "operator++" : "operator--";
            std::vector<Type> memArgs;
            if (!inc->isPrefix) {
                memArgs.push_back(Type::fromTypeKind(TypeKind::Int32));
            }
            bool ambiguous = false;
            const FunctionSignature* sig = resolveOverload(opT.structName + "::" + opName, memArgs, false, inc->location, ambiguous);
            if (ambiguous) {
                return false;
            }
            if (sig == nullptr) {
                std::vector<Type> freeArgs { opT };
                if (!inc->isPrefix) {
                    freeArgs.push_back(Type::fromTypeKind(TypeKind::Int32));
                }
                sig = resolveOverload(opName, freeArgs, false, inc->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
            }
            if (sig == nullptr) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, inc->location, "inc/dec operand");
                return false;
            }
            inc->resolvedDecl = sig->decl;
            inc->richType = sig->returnType;
            inc->inferredType = sig->returnType.toTypeKind();
            inc->isLValue = inc->richType.isReference;
            return true;
        }
        if (!isScalarOrPointer(opT)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, inc->location, "inc/dec operand");
            return false;
        }
        inc->richType = opT;
        inc->inferredType = inc->richType.toTypeKind();
        inc->isLValue = inc->isPrefix;
        return true;
    }

    if (auto* cast = dynamic_cast<CastExpr*>(expr)) {
        if (!analyzeExpr(cast->expr)) {
            return false;
        }
        cast->targetType = resolveType(cast->targetType, activeNamespaces_);
        if (cast->targetType.base == BaseTypeKind::Bool && !cast->targetType.isPointer()) {
            if (!convertToBoolIfStruct(cast->expr)) {
                return false;
            }
        }
        const Type& srcBase = cast->expr->richType;
        const Type& dstBase = cast->targetType;
        if (srcBase.isPointer() == dstBase.isPointer()
            && (srcBase.isPointer() || dstBase.isReference)
            && srcBase.base == BaseTypeKind::Struct && dstBase.base == BaseTypeKind::Struct
            && srcBase.structName != dstBase.structName) {
            uint64_t off = 0;
            bool ambig = false;
            AccessSpecifier acc = AccessSpecifier::Public;
            if (isDerivedFrom(srcBase.structName, dstBase.structName)) {
                if (!findBaseSubobjectOffset(srcBase.structName, dstBase.structName, off, ambig, acc)) {
                    if (ambig) {
                        diagnostics_.emitError(DiagnosticId::AmbiguousMember, cast->location, dstBase.structName);
                        return false;
                    }
                } else {
                    if (acc == AccessSpecifier::Private && !isFriendOf(srcBase.structName)) {
                        diagnostics_.emitError(DiagnosticId::AccessViolation, cast->location, dstBase.structName);
                        return false;
                    }
                    cast->baseOffsetDelta = static_cast<int64_t>(off);
                }
            } else if (isDerivedFrom(dstBase.structName, srcBase.structName)) {
                if (!findBaseSubobjectOffset(dstBase.structName, srcBase.structName, off, ambig, acc)) {
                    if (ambig) {
                        diagnostics_.emitError(DiagnosticId::AmbiguousMember, cast->location, dstBase.structName);
                        return false;
                    }
                } else {
                    if (acc == AccessSpecifier::Private && !isFriendOf(dstBase.structName)) {
                        diagnostics_.emitError(DiagnosticId::AccessViolation, cast->location, srcBase.structName);
                        return false;
                    }
                    cast->baseOffsetDelta = -static_cast<int64_t>(off);
                }
            }
        }
        cast->richType = cast->targetType;
        cast->inferredType = cast->targetType.toTypeKind();
        return true;
    }

    if (auto* offExpr = dynamic_cast<OffsetofExpr*>(expr)) {
        offExpr->targetType = resolveType(offExpr->targetType, activeNamespaces_);
        int64_t evalOff = 0;
        if (!evalConstExpr(offExpr, evalOff)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, offExpr->location, "__builtin_offsetof");
            return false;
        }
        offExpr->computedOffset = static_cast<uint64_t>(evalOff);
        Type t { };
        t.base = BaseTypeKind::UInt64;
        offExpr->richType = t;
        offExpr->inferredType = TypeKind::Int64;
        offExpr->hasConstValue = true;
        offExpr->constValue = evalOff;
        return true;
    }

    if (auto* sz = dynamic_cast<SizeofExpr*>(expr)) {
        if (sz->isPackSize) {
            Type t { };
            t.base = BaseTypeKind::UInt64;
            sz->richType = t;
            sz->inferredType = TypeKind::Int64;
            return true;
        }
        if (sz->isType) {
            sz->queryType = resolveType(sz->queryType, activeNamespaces_);
            sz->computedSize = typeSizeAndAlign(sz->queryType).first;
        } else {
            const bool prevUneval = inUnevaluatedContext_;
            inUnevaluatedContext_ = true;
            const bool ok = analyzeExpr(sz->queryExpr);
            inUnevaluatedContext_ = prevUneval;
            if (!ok) {
                return false;
            }
            sz->computedSize = typeSizeAndAlign(sz->queryExpr->richType).first;
        }
        Type t { };
        t.base = BaseTypeKind::UInt64;
        sz->richType = t;
        sz->inferredType = TypeKind::Int64;
        return true;
    }

    if (auto* al = dynamic_cast<AlignofExpr*>(expr)) {
        al->queryType = resolveType(al->queryType, activeNamespaces_);
        al->computedAlign = typeSizeAndAlign(al->queryType).second;
        Type t { };
        t.base = BaseTypeKind::UInt64;
        al->richType = t;
        al->inferredType = TypeKind::Int64;
        return true;
    }

    if (auto* mem = dynamic_cast<MemberExpr*>(expr)) {
        if (!analyzeExpr(mem->base)) {
            return false;
        }
        Type baseT = mem->base->richType;
        if (mem->isArrow) {
            if (!baseT.isPointer() && baseT.base == BaseTypeKind::Struct) {
                bool ambiguous = false;
                const bool isConstRec = baseT.isConst || baseT.isPointeeConst;
                const FunctionSignature* arrowSig = resolveOverload(baseT.structName + "::operator->", { }, isConstRec, mem->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
                if (arrowSig != nullptr && arrowSig->returnType.isPointer()) {
                    mem->resolvedDecl = arrowSig->decl;
                    baseT = arrowSig->returnType;
                }
            }
            if (!baseT.isPointer()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, mem->location, "arrow on non-pointer");
                return false;
            }
            --baseT.pointerDepth;
        }
        if (baseT.base != BaseTypeKind::Struct) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, mem->location, "member on non-struct");
            return false;
        }
        const auto sit = structs_.find(baseT.structName);
        if (sit == structs_.end() || sit->second == nullptr) {
            diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, mem->location, baseT.structName);
            return false;
        }
        StructField fld;
        bool ambig = false;
        if (!resolveFieldLookup(sit->second, mem->memberName, fld, ambig)) {
            diagnostics_.emitError(
                ambig ? DiagnosticId::AmbiguousMember : DiagnosticId::UndeclaredIdentifier,
                mem->location,
                mem->memberName);
            return false;
        }
        if (!checkMemberAccess(fld.ownerStruct, fld.access, mem->location, baseT.structName + "::" + mem->memberName)) {
            return false;
        }
        mem->resolvedOffsetBytes = fld.offsetBytes;
        mem->isBitfield = fld.isBitfield;
        mem->bitOffset = fld.bitOffset;
        mem->bitWidth = fld.bitfieldWidthBits;
        mem->bitStorageSizeBytes = fld.isBitfield ? std::max<uint64_t>(1u, typeSizeAndAlign(fld.type).first) : 0u;
        mem->richType = fld.type;
        mem->inferredType = fld.type.toTypeKind();
        mem->isLValue = true;
        return true;
    }

    if (auto* sub = dynamic_cast<SubscriptExpr*>(expr)) {
        if (!analyzeExpr(sub->base)) {
            return false;
        }
        const Type& baseT = sub->base->richType;
        if (sub->indices.size() != 1U) {
            std::vector<Type> argTypes;
            argTypes.reserve(sub->indices.size());
            for (Expr* idx : sub->indices) {
                if (!analyzeExpr(idx)) {
                    return false;
                }
                argTypes.push_back(idx->richType);
            }
            if (baseT.base == BaseTypeKind::Struct && !baseT.isPointer()) {
                const std::string opSym = baseT.structName + "::operator[]";
                const bool isConstRec = baseT.isConst || baseT.isPointeeConst;
                bool ambiguous = false;
                const FunctionSignature* sig = resolveOverload(opSym, argTypes, isConstRec, sub->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
                if (sig != nullptr) {
                    sub->resolvedDecl = sig->decl;
                    sub->resolvedOperatorSymbol = sig->isConstMethod ? (opSym + "#const") : opSym;
                    sub->richType = sig->returnType;
                    sub->inferredType = sub->richType.toTypeKind();
                    sub->isLValue = sub->richType.isReference;
                    return true;
                }
            }
            diagnostics_.emitError(DiagnosticId::TypeMismatch, sub->location, "multi-dimensional subscript");
            return false;
        }
        if (!analyzeExpr(sub->index)) {
            return false;
        }
        if (!isScalarOrPointer(sub->index->richType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, sub->location, "subscript index");
            return false;
        }
        if (baseT.isPointer() || baseT.isArray()) {
            Type elemT = baseT;
            if (elemT.isArray()) {
                elemT.arrayLength = 0;
            } else {
                --elemT.pointerDepth;
                elemT.isConst = baseT.isPointeeConst;
                elemT.isVolatile = baseT.isPointeeVolatile;
                elemT.isPointeeConst = false;
                elemT.isPointeeVolatile = false;
            }
            sub->richType = elemT;
            sub->inferredType = elemT.toTypeKind();
            sub->isLValue = true;
            return true;
        }
        if (baseT.base == BaseTypeKind::Struct) {
            const std::string opSym = baseT.structName + "::operator[]";
            const bool isConstRec = baseT.isConst || baseT.isPointeeConst;
            bool ambiguous = false;
            const FunctionSignature* sig = resolveOverload(opSym, { sub->index->richType }, isConstRec, sub->location, ambiguous);
            if (ambiguous) {
                return false;
            }
            if (sig != nullptr) {
                sub->resolvedDecl = sig->decl;
                sub->resolvedOperatorSymbol = sig->isConstMethod ? (opSym + "#const") : opSym;
                sub->richType = sig->returnType;
                sub->inferredType = sub->richType.toTypeKind();
                sub->isLValue = sub->richType.isReference;
                return true;
            }
        }
        diagnostics_.emitError(DiagnosticId::TypeMismatch, sub->location, "subscript base");
        return false;
    }

    if (auto* ad = dynamic_cast<AutoDecayExpr*>(expr)) {
        if (!analyzeExpr(ad->operand)) {
            return false;
        }
        Type t = ad->operand->richType;
        t.isReference = false;
        t.isRvalueRef = false;
        t.isConst = false;
        t.isVolatile = false;
        if (t.isArray()) {
            t.arrayLength = 0;
            ++t.pointerDepth;
        }
        ad->richType = t;
        ad->inferredType = t.toTypeKind();
        ad->isLValue = false;
        ad->hasConstValue = ad->operand->hasConstValue;
        ad->constValue = ad->operand->constValue;
        return true;
    }

    if (auto* fe = dynamic_cast<FoldExpr*>(expr)) {
        diagnostics_.emitError(DiagnosticId::TypeMismatch, fe->location, "unexpanded fold expression");
        return false;
    }

    if (auto* tern = dynamic_cast<TernaryExpr*>(expr)) {
        if (!analyzeExpr(tern->condition) || !convertToBoolIfStruct(tern->condition)
            || !analyzeExpr(tern->thenExpr) || !analyzeExpr(tern->elseExpr)) {
            return false;
        }
        if (!isScalarOrPointer(tern->condition->richType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, tern->location, "ternary condition");
            return false;
        }
        if (tern->thenExpr->richType.isPointer()) {
            tern->richType = tern->thenExpr->richType;
        } else if (tern->elseExpr->richType.isPointer()) {
            tern->richType = tern->elseExpr->richType;
        } else {
            tern->richType = promoteScalarTypes(tern->thenExpr->richType, tern->elseExpr->richType);
        }
        tern->inferredType = tern->richType.toTypeKind();
        return true;
    }

    if (auto* th = dynamic_cast<ThrowExpr*>(expr)) {
        if (target_.noExceptions) {
            diagnostics_.emitError(DiagnosticId::ExceptionsDisabled, th->location, "throw");
            return false;
        }
        if (!th->isRethrow && th->value != nullptr) {
            if (!analyzeExpr(th->value)) {
                return false;
            }
        }
        th->richType = Type::fromTypeKind(TypeKind::Void);
        th->inferredType = TypeKind::Void;
        return true;
    }

    if (auto* ne = dynamic_cast<NewExpr*>(expr)) {
        ne->allocType = resolveType(ne->allocType, activeNamespaces_);
        if (ne->allocType.base == BaseTypeKind::Void && !ne->allocType.isPointer()) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, ne->location, "new void");
            return false;
        }
        if (ne->allocType.base == BaseTypeKind::Struct && !ne->allocType.isPointer()) {
            const auto sit = structs_.find(ne->allocType.structName);
            if (sit != structs_.end() && sit->second->isAbstract) {
                diagnostics_.emitError(DiagnosticId::AbstractClassInstantiation, ne->location, ne->allocType.structName);
                return false;
            }
        }
        if (ne->isArray) {
            if (!analyzeExpr(ne->arrayCount) || !ne->arrayCount->richType.isIntegral()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, ne->location, "new[] count");
                return false;
            }
        } else {
            for (Expr* arg : ne->args) {
                if (!analyzeExpr(arg)) {
                    return false;
                }
            }
            if (ne->allocType.base == BaseTypeKind::Struct && !ne->allocType.isPointer()) {
                const std::string ctorKey = ne->allocType.structName + "::__ctor";
                std::vector<Type> ctorArgs;
                ctorArgs.reserve(ne->args.size());
                for (const Expr* arg : ne->args) {
                    ctorArgs.push_back(arg->richType);
                }
                bool ambiguous = false;
                const FunctionSignature* cit = resolveOverload(ctorKey, ctorArgs, false, ne->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
                if (cit != nullptr) {
                    ne->resolvedCtor = ctorKey + "#" + std::to_string(ne->args.size());
                    ne->resolvedCtorDecl = cit->decl;
                } else if (!ne->args.empty()) {
                    diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, ne->location, ctorKey);
                    return false;
                }
            }
        }
        ne->richType = ne->allocType;
        ++ne->richType.pointerDepth;
        ne->inferredType = TypeKind::Int64;
        return true;
    }

    if (auto* de = dynamic_cast<DeleteExpr*>(expr)) {
        if (!analyzeExpr(de->operand)) {
            return false;
        }
        if (!de->operand->richType.isPointer() && de->operand->richType.base != BaseTypeKind::NullPtr) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, de->location, "delete operand");
            return false;
        }
        de->richType = Type::fromTypeKind(TypeKind::Void);
        de->inferredType = TypeKind::Void;
        return true;
    }

    if (auto* dc = dynamic_cast<DynamicCastExpr*>(expr)) {
        if (target_.noRtti) {
            diagnostics_.emitError(DiagnosticId::RttiDisabled, dc->location, "dynamic_cast");
            return false;
        }
        if (!analyzeExpr(dc->expr)) {
            return false;
        }
        dc->targetType = resolveType(dc->targetType, activeNamespaces_);
        if (!dc->expr->richType.isPointer() || !dc->targetType.isPointer()) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, dc->location, "dynamic_cast");
            return false;
        }
        dc->richType = dc->targetType;
        dc->inferredType = dc->targetType.toTypeKind();
        return true;
    }

    if (auto* ti = dynamic_cast<TypeidExpr*>(expr)) {
        if (target_.noRtti) {
            diagnostics_.emitError(DiagnosticId::RttiDisabled, ti->location, "typeid");
            return false;
        }
        if (ti->isType) {
            ti->queryType = resolveType(ti->queryType, activeNamespaces_);
        } else if (!analyzeExpr(ti->queryExpr)) {
            return false;
        }
        Type tinfo { };
        tinfo.base = BaseTypeKind::Struct;
        tinfo.structName = "std::type_info";
        tinfo.isReference = true;
        tinfo.isPointeeConst = true;
        ti->richType = tinfo;
        ti->inferredType = TypeKind::Int64;
        return true;
    }

    if (auto* rq = dynamic_cast<RequiresExpr*>(expr)) {
        const bool ok = satisfiesConstraint(rq, { }, { });
        rq->richType = Type::fromTypeKind(TypeKind::Bool);
        rq->inferredType = TypeKind::Bool;
        (void)ok;
        return true;
    }

    if (auto* lam = dynamic_cast<LambdaExpr*>(expr)) {
        return synthesizeLambdaClosure(lam);
    }

    if (auto* binary = dynamic_cast<BinaryExpr*>(expr)) {
        const auto tryBinaryOverload = [&](const Type& lhsT, const Type& rhsT, const std::string& opName, FunctionDecl*& outDecl, Type& outRet) -> int {
            if (lhsT.base == BaseTypeKind::Struct && !lhsT.isPointer()) {
                bool ambiguous = false;
                const bool isConstRec = (binary->op < BinaryOp::CompoundAdd) && (lhsT.isConst || lhsT.isPointeeConst);
                const FunctionSignature* memSig = resolveOverload(lhsT.structName + "::" + opName, { rhsT }, isConstRec, binary->location, ambiguous);
                if (ambiguous) {
                    return -1;
                }
                if (memSig != nullptr) {
                    outDecl = memSig->decl;
                    outRet = memSig->returnType;
                    return 1;
                }
            }
            if ((lhsT.base == BaseTypeKind::Struct && !lhsT.isPointer())
                || (rhsT.base == BaseTypeKind::Struct && !rhsT.isPointer())) {
                std::vector<FunctionDecl*> freeDecls;
                scopeGraph_.collectUnqualifiedFunctions(opName, activeNamespaces_, blockUsings_, freeDecls);
                scopeGraph_.collectADLFunctions(opName, { lhsT, rhsT }, structs_, tu_ != nullptr ? tu_->typeSystem : nullptr, freeDecls);
                if (!freeDecls.empty()) {
                    std::vector<OverloadCandidate> cands;
                    for (FunctionDecl* fn : freeDecls) {
                        if (fn == nullptr || fn->params.size() != 2) {
                            continue;
                        }
                        OverloadCandidate c;
                        c.decl = fn;
                        c.isTemplateInstantiation = fn->isTemplateInstantiation;
                        c.resolvedKey = fn->qualifiedName.empty() ? opName : fn->qualifiedName;
                        c.icsList.push_back(buildICS(binary->lhs, lhsT, fn->params[0].richType, true, false, c.isTemplateInstantiation));
                        c.icsList.push_back(buildICS(binary->rhs, rhsT, fn->params[1].richType, true, false, c.isTemplateInstantiation));
                        cands.push_back(std::move(c));
                    }
                    bool ambiguous = false;
                    const OverloadCandidate* win = resolveOverloadCandidates(cands, false, binary->location, ambiguous);
                    if (ambiguous) {
                        return -1;
                    }
                    if (win != nullptr && win->decl != nullptr) {
                        outDecl = win->decl;
                        outRet = win->decl->returnRichType;
                        return 1;
                    }
                }
            }
            return 0;
        };

        if (binary->op == BinaryOp::Comma) {
            if (!analyzeExpr(binary->lhs) || !analyzeExpr(binary->rhs)) {
                return false;
            }
            if (binary->lhs->richType.base == BaseTypeKind::Struct && !binary->lhs->richType.isPointer()) {
                FunctionDecl* resolved = nullptr;
                Type retT { };
                const int ovStatus = tryBinaryOverload(binary->lhs->richType, binary->rhs->richType, "operator,", resolved, retT);
                if (ovStatus < 0) {
                    return false;
                }
                if (ovStatus > 0) {
                    binary->resolvedDecl = resolved;
                    binary->richType = retT;
                    binary->inferredType = retT.toTypeKind();
                    binary->isLValue = retT.isReference;
                    return true;
                }
            }
            binary->richType = binary->rhs->richType;
            binary->inferredType = binary->richType.toTypeKind();
            binary->isLValue = binary->rhs->isLValue;
            return true;
        }

        if (binary->op == BinaryOp::DotStar || binary->op == BinaryOp::ArrowStar) {
            if (!analyzeExpr(binary->lhs) || !analyzeExpr(binary->rhs)) {
                return false;
            }
            if (binary->op == BinaryOp::ArrowStar
                && binary->lhs->richType.base == BaseTypeKind::Struct && !binary->lhs->richType.isPointer()) {
                FunctionDecl* resolved = nullptr;
                Type retT { };
                const int ovStatus = tryBinaryOverload(binary->lhs->richType, binary->rhs->richType, "operator->*", resolved, retT);
                if (ovStatus < 0) {
                    return false;
                }
                if (ovStatus > 0) {
                    binary->resolvedDecl = resolved;
                    binary->richType = retT;
                    binary->inferredType = retT.toTypeKind();
                    binary->isLValue = retT.isReference;
                    return true;
                }
            }
            diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "pointer-to-member operand");
            return false;
        }

        if (binary->op == BinaryOp::Assign || binary->op >= BinaryOp::CompoundAdd) {
            if (!analyzeExpr(binary->lhs) || !binary->lhs->isLValue || !analyzeExpr(binary->rhs)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "assignment");
                return false;
            }
            if ((binary->op == BinaryOp::Assign || binary->op >= BinaryOp::CompoundAdd)
                && binary->lhs->richType.base == BaseTypeKind::Struct && !binary->lhs->richType.isPointer()) {
                const std::string opName = binaryOpToOperatorName(binary->op);
                const std::string memKey = binary->lhs->richType.structName + "::" + opName;
                if (!opName.empty() && (binary->op >= BinaryOp::CompoundAdd || overloads_.contains(memKey))) {
                    FunctionDecl* resolved = nullptr;
                    Type retT { };
                    Type rhsArgT = binary->rhs->richType;
                    if (!binary->rhs->isLValue) {
                        rhsArgT.isRvalueRef = true;
                    }
                    const int ovStatus = tryBinaryOverload(binary->lhs->richType, rhsArgT, opName, resolved, retT);
                    if (ovStatus < 0) {
                        return false;
                    }
                    if (ovStatus > 0) {
                        binary->resolvedDecl = resolved;
                        binary->richType = retT;
                        binary->inferredType = retT.toTypeKind();
                        binary->isLValue = retT.isReference;
                        return true;
                    }
                }
            }
            if (!isScalarOrPointer(binary->rhs->richType) && binary->rhs->richType.base != BaseTypeKind::Struct) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "assignment rhs");
                return false;
            }
            if (binary->op >= BinaryOp::CompoundMod && binary->op <= BinaryOp::CompoundShr
                && (binary->lhs->richType.isFloatingPoint() || binary->rhs->richType.isFloatingPoint())) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "bitwise/mod compound assignment on float");
                return false;
            }
            binary->richType = binary->lhs->richType;
            binary->inferredType = binary->richType.toTypeKind();
            return true;
        }

        if (!analyzeExpr(binary->lhs) || !analyzeExpr(binary->rhs)) {
            return false;
        }
        if ((binary->op == BinaryOp::Eq || binary->op == BinaryOp::Ne)
            && binary->lhs->richType.structName == "std::type_info"
            && binary->rhs->richType.structName == "std::type_info") {
            binary->richType = Type::fromTypeKind(TypeKind::Bool);
            binary->inferredType = TypeKind::Bool;
            return true;
        }
        if ((binary->lhs->richType.base == BaseTypeKind::Struct && !binary->lhs->richType.isPointer())
            || (binary->rhs->richType.base == BaseTypeKind::Struct && !binary->rhs->richType.isPointer())) {
            const int cmpStatus = resolveBinaryComparison(binary);
            if (cmpStatus < 0) {
                return false;
            }
            if (cmpStatus > 0) {
                return true;
            }
            const std::string opName = binaryOpToOperatorName(binary->op);
            if (!opName.empty()) {
                FunctionDecl* resolved = nullptr;
                Type retT { };
                const int ovStatus = tryBinaryOverload(binary->lhs->richType, binary->rhs->richType, opName, resolved, retT);
                if (ovStatus < 0) {
                    return false;
                }
                if (ovStatus > 0) {
                    binary->resolvedDecl = resolved;
                    binary->richType = retT;
                    binary->inferredType = retT.toTypeKind();
                    return true;
                }
            }
        }
        if (binary->op == BinaryOp::LogicalAnd || binary->op == BinaryOp::LogicalOr) {
            if (!convertToBoolIfStruct(binary->lhs) || !convertToBoolIfStruct(binary->rhs)) {
                return false;
            }
        }
        auto convertOperandViaOperator = [&](Expr*& side) {
            if (side == nullptr || side->richType.base != BaseTypeKind::Struct || side->richType.isPointer()) {
                return;
            }
            const auto sit = structs_.find(side->richType.structName);
            if (sit == structs_.end() || sit->second == nullptr) {
                return;
            }
            const bool isConstSide = side->richType.isConst || side->richType.isPointeeConst;
            FunctionDecl* matchedConv = nullptr;
            for (FunctionDecl* m : sit->second->methods) {
                if (m == nullptr || m->name.rfind("operator ", 0) != 0 || !m->params.empty()) {
                    continue;
                }
                if ((isConstSide && !m->isConstMethod) || isExplicitConstructorOrOp(m)) {
                    continue;
                }
                if (m->returnRichType.isArithmetic() || m->returnRichType.isPointer()) {
                    if (matchedConv != nullptr) {
                        return;
                    }
                    matchedConv = m;
                }
            }
            if (matchedConv != nullptr) {
                auto memOwned = std::make_unique<MemberExpr>();
                memOwned->location = side->location;
                memOwned->base = side;
                memOwned->memberName = matchedConv->name;
                memOwned->isArrow = false;
                MemberExpr* memRaw = memOwned.get();
                tu_->synthesizedNodes.push_back(std::move(memOwned));

                auto convCall = std::make_unique<CallExpr>();
                convCall->location = side->location;
                convCall->callee = matchedConv->name;
                convCall->calleeExpr = memRaw;
                convCall->resolvedDecl = matchedConv;
                convCall->resolvedCallee = matchedConv->qualifiedName;
                convCall->richType = matchedConv->returnRichType;
                convCall->inferredType = matchedConv->returnRichType.toTypeKind();
                side = convCall.get();
                tu_->synthesizedNodes.push_back(std::move(convCall));
            }
        };
        if (binary->op != BinaryOp::Assign && binary->op < BinaryOp::CompoundAdd) {
            convertOperandViaOperator(binary->lhs);
            convertOperandViaOperator(binary->rhs);
        }
        if ((!isScalarOrPointer(binary->lhs->richType) && !binary->lhs->richType.isArray())
            || (!isScalarOrPointer(binary->rhs->richType) && !binary->rhs->richType.isArray())) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "binary operand");
            return false;
        }
        if ((binary->lhs->richType.isFloatingPoint() || binary->rhs->richType.isFloatingPoint())
            && (binary->op == BinaryOp::Mod || binary->op == BinaryOp::BitAnd || binary->op == BinaryOp::BitOr
                || binary->op == BinaryOp::BitXor || binary->op == BinaryOp::Shl || binary->op == BinaryOp::Shr)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "integral operator on float");
            return false;
        }

        switch (binary->op) {
        case BinaryOp::Eq:
        case BinaryOp::Ne:
        case BinaryOp::Lt:
        case BinaryOp::Le:
        case BinaryOp::Gt:
        case BinaryOp::Ge:
        case BinaryOp::LogicalAnd:
        case BinaryOp::LogicalOr:
            binary->richType = Type::fromTypeKind(TypeKind::Bool);
            binary->inferredType = TypeKind::Bool;
            break;
        case BinaryOp::Spaceship:
            binary->richType = Type::fromTypeKind(TypeKind::Int32);
            binary->inferredType = TypeKind::Int32;
            break;
        case BinaryOp::Shl:
        case BinaryOp::Shr:
            binary->richType = (binary->lhs->richType.scalarSizeBytes() < 4)
                ? Type::fromTypeKind(TypeKind::Int32)
                : binary->lhs->richType;
            binary->inferredType = binary->richType.toTypeKind();
            break;
        case BinaryOp::Sub:
            if ((binary->lhs->richType.isPointer() || binary->lhs->richType.isArray())
                && (binary->rhs->richType.isPointer() || binary->rhs->richType.isArray())) {
                binary->richType = Type::fromTypeKind(TypeKind::Int64);
                binary->inferredType = TypeKind::Int64;
            } else {
                binary->richType = promoteScalarTypes(binary->lhs->richType, binary->rhs->richType);
                binary->inferredType = binary->richType.toTypeKind();
            }
            break;
        default:
            binary->richType = promoteScalarTypes(binary->lhs->richType, binary->rhs->richType);
            binary->inferredType = binary->richType.toTypeKind();
            break;
        }
        return true;
    }

    if (auto* call = dynamic_cast<CallExpr*>(expr)) {
        std::vector<Type> argTypes;
        argTypes.reserve(call->args.size());
        for (Expr* arg : call->args) {
            if (!analyzeExpr(arg) || (!isScalarOrPointer(arg->richType) && !arg->richType.isArray() && arg->richType.base != BaseTypeKind::Struct)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, call->location, call->callee);
                return false;
            }
            Type at = arg->richType;
            if (!arg->isLValue) {
                at.isRvalueRef = true;
            }
            argTypes.push_back(std::move(at));
        }

        if (call->callee == "__posixcc_coro_call" && call->args.size() == 2) {
            call->resolvedCallee = "__posixcc_coro_call";
            call->richType = Type::fromTypeKind(TypeKind::Void);
            call->inferredType = TypeKind::Void;
            return true;
        }

        // Lambda literal or functor object call: obj(args) via operator().
        if (auto* lamCallee = dynamic_cast<LambdaExpr*>(call->calleeExpr)) {
            if (!synthesizeLambdaClosure(lamCallee)) {
                return false;
            }
            const std::string opSym = lamCallee->synthesizedStructName + "::operator()";
            bool ambiguous = false;
            const FunctionSignature* opSig = resolveOverload(opSym, argTypes, false, call->location, ambiguous);
            if (ambiguous) {
                return false;
            }
            if (opSig == nullptr) {
                diagnostics_.emitError(DiagnosticId::ArgumentCountMismatch, call->location, opSym);
                return false;
            }
            call->resolvedDecl = opSig->decl;
            call->resolvedCallee = opSym;
            call->richType = opSig->returnType;
            call->inferredType = call->richType.toTypeKind();
            return true;
        }
        if (auto* refCallee = dynamic_cast<DeclRefExpr*>(call->calleeExpr)) {
            Type varT { };
            if (lookupVar(refCallee->name, varT) && varT.base == BaseTypeKind::Struct && !varT.isPointer()) {
                if (!analyzeExpr(refCallee)) {
                    return false;
                }
                const std::string opSym = varT.structName + "::operator()";
                bool ambiguous = false;
                const bool isConstObj = varT.isConst || varT.isPointeeConst;
                const FunctionSignature* opSig = resolveOverload(opSym, argTypes, isConstObj, call->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
                if (opSig == nullptr) {
                    diagnostics_.emitError(DiagnosticId::ArgumentCountMismatch, call->location, opSym);
                    return false;
                }
                call->resolvedDecl = opSig->decl;
                call->resolvedCallee = opSym;
                call->richType = opSig->returnType;
                call->inferredType = call->richType.toTypeKind();
                return true;
            }
        }

        if (call->calleeExpr != nullptr
            && dynamic_cast<MemberExpr*>(call->calleeExpr) == nullptr
            && dynamic_cast<QualifiedRefExpr*>(call->calleeExpr) == nullptr
            && dynamic_cast<DeclRefExpr*>(call->calleeExpr) == nullptr) {
            if (!analyzeExpr(call->calleeExpr)) {
                return false;
            }
            const Type& fnT = call->calleeExpr->richType;
            if (fnT.base == BaseTypeKind::Struct && !fnT.isPointer()) {
                const std::string opSym = fnT.structName + "::operator()";
                bool ambiguous = false;
                const bool isConstObj = fnT.isConst || fnT.isPointeeConst;
                const FunctionSignature* opSig = resolveOverload(opSym, argTypes, isConstObj, call->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
                if (opSig == nullptr) {
                    diagnostics_.emitError(DiagnosticId::ArgumentCountMismatch, call->location, opSym);
                    return false;
                }
                call->resolvedDecl = opSig->decl;
                call->resolvedCallee = opSym;
                call->richType = opSig->returnType;
                call->inferredType = call->richType.toTypeKind();
                return true;
            }
        }

        // Member call: obj.method(args) or ptr->method(args)
        if (auto* mem = dynamic_cast<MemberExpr*>(call->calleeExpr)) {
            if (!analyzeExpr(mem->base)) {
                return false;
            }
            Type objT = mem->base->richType;
            objT.isReference = false;
            if (mem->isArrow) {
                if (!objT.isPointer() && objT.base == BaseTypeKind::Struct) {
                    bool arrowAmbiguous = false;
                    const bool isConstObj = objT.isConst || objT.isPointeeConst;
                    const FunctionSignature* arrowSig = resolveOverload(objT.structName + "::operator->", { }, isConstObj, call->location, arrowAmbiguous);
                    if (arrowAmbiguous) {
                        return false;
                    }
                    if (arrowSig != nullptr && arrowSig->returnType.isPointer()) {
                        mem->resolvedDecl = arrowSig->decl;
                        objT = arrowSig->returnType;
                    }
                }
                if (!objT.isPointer()) {
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, call->location, mem->memberName);
                    return false;
                }
                --objT.pointerDepth;
            }
            if (objT.structName == "std::type_info" && mem->memberName == "name") {
                if (!call->args.empty()) {
                    diagnostics_.emitError(DiagnosticId::ArgumentCountMismatch, call->location, "std::type_info::name");
                    return false;
                }
                call->resolvedCallee = "std::type_info::name";
                Type strT { };
                strT.base = BaseTypeKind::Int8;
                strT.pointerDepth = 1;
                strT.isPointeeConst = true;
                call->richType = strT;
                call->inferredType = TypeKind::Int64;
                return true;
            }

            std::string resolvedMethodSym;
            FunctionDecl* matchedDecl = nullptr;
            OverloadCandidate winningCand;
            bool sawCandidateName = false;
            const bool isConstRec = objT.isConst || objT.isPointeeConst;
            std::queue<std::string> baseQueue;
            std::unordered_set<std::string> visitedStructs;
            if (!objT.structName.empty()) {
                baseQueue.push(objT.structName);
                visitedStructs.insert(objT.structName);
            }
            while (!baseQueue.empty()) {
                const std::string curStruct = std::move(baseQueue.front());
                baseQueue.pop();
                const std::string candSym = curStruct + "::" + mem->memberName;
                std::vector<OverloadCandidate> memCands;
                std::unordered_set<std::string> visitedKeys;
                auto appendOverloadsFromKey = [&](const std::string& sym) {
                    if (!visitedKeys.insert(sym).second) {
                        return;
                    }
                    const auto ovIt = overloads_.find(sym);
                    if (ovIt == overloads_.end()) {
                        return;
                    }
                    sawCandidateName = true;
                    for (const FunctionSignature& sig : ovIt->second) {
                        const bool isExp = sig.decl != nullptr && !sig.decl->params.empty() && sig.decl->params[0].isExplicitObject;
                        const size_t off = isExp ? 1u : 0u;
                        const bool isVar = sig.decl != nullptr && sig.decl->isVariadic;
                        const size_t maxParams = sig.paramTypes.size() - off;
                        if (call->args.size() > maxParams && !isVar) {
                            continue;
                        }
                        bool defOk = true;
                        for (size_t k = call->args.size() + off; k < sig.paramTypes.size(); ++k) {
                            if (sig.decl == nullptr || k >= sig.decl->params.size() || sig.decl->params[k].defaultValue == nullptr) {
                                defOk = false;
                                break;
                            }
                        }
                        if (!defOk) {
                            continue;
                        }
                        OverloadCandidate c;
                        c.decl = sig.decl;
                        c.isMemberMethod = sig.isMemberMethod;
                        c.isConstMethod = sig.isConstMethod;
                        c.isTemplateInstantiation = sig.decl != nullptr && sig.decl->isTemplateInstantiation;
                        c.resolvedKey = sym;
                        const size_t nCheck = std::min(call->args.size(), maxParams);
                        for (size_t i = 0; i < nCheck; ++i) {
                            c.icsList.push_back(buildICS(call->args[i], argTypes[i], sig.paramTypes[i + off], true, false, c.isTemplateInstantiation));
                        }
                        if (isVar && call->args.size() > maxParams) {
                            for (size_t i = maxParams; i < call->args.size(); ++i) {
                                ImplicitConversionSequence ell;
                                ell.rank = ConversionRank::Ellipsis;
                                ell.primaryKind = ConversionKind::EllipsisConv;
                                c.icsList.push_back(ell);
                            }
                        }
                        memCands.push_back(std::move(c));
                    }
                };
                appendOverloadsFromKey(candSym);

                // [ISO/IEC 14882:2024 §9.9] Include base class overloads imported via member using-declarations.
                if (const auto sitCur = structs_.find(curStruct); sitCur != structs_.end() && sitCur->second != nullptr) {
                    for (const UsingDecl* mud : sitCur->second->memberUsings) {
                        if (mud == nullptr || mud->isDirective || mud->name != mem->memberName || mud->scopes.empty()) {
                            continue;
                        }
                        std::string rawBase;
                        for (size_t si = 0; si < mud->scopes.size(); ++si) {
                            if (si > 0) {
                                rawBase.append("::");
                            }
                            rawBase.append(mud->scopes[si]);
                        }
                        std::string targetBase;
                        std::string sgBase;
                        if (scopeGraph_.resolveTypeName(rawBase, mud->enclosingNamespaces, { }, sgBase) && structs_.contains(sgBase)) {
                            targetBase = structs_.at(sgBase)->qualifiedName;
                        } else if (const size_t pos = curStruct.rfind("::"); pos != std::string::npos
                            && structs_.contains(curStruct.substr(0, pos + 2) + rawBase)) {
                            targetBase = structs_.at(curStruct.substr(0, pos + 2) + rawBase)->qualifiedName;
                        } else if (const auto rbit = structs_.find(rawBase); rbit != structs_.end() && rbit->second != nullptr) {
                            targetBase = rbit->second->qualifiedName;
                        }
                        std::string walkBase = targetBase;
                        int baseDepth = 0;
                        while (!walkBase.empty() && baseDepth++ < 64) {
                            const std::string baseSym = walkBase + "::" + mem->memberName;
                            if (overloads_.contains(baseSym)) {
                                appendOverloadsFromKey(baseSym);
                                break;
                            }
                            const auto bsit = structs_.find(walkBase);
                            if (bsit == structs_.end() || bsit->second == nullptr) {
                                break;
                            }
                            walkBase = bsit->second->baseStructName;
                        }
                    }
                }

                if (!memCands.empty()) {
                    bool ambiguous = false;
                    const OverloadCandidate* win = resolveOverloadCandidates(memCands, isConstRec, call->location, ambiguous);
                    if (ambiguous) {
                        return false;
                    }
                    if (win != nullptr && win->decl != nullptr) {
                        winningCand = *win;
                        matchedDecl = win->decl;
                        resolvedMethodSym = win->resolvedKey;
                        break;
                    }
                }
                for (TemplateDecl* td : templates_) {
                    if (td->templatedFunction != nullptr && td->qualifiedName == candSym
                        && !td->templatedFunction->params.empty() && td->templatedFunction->params[0].isExplicitObject) {
                        const std::string instSym = instantiateMemberTemplate(td, call->templateArgs, objT.structName, isConstRec);
                        if (!instSym.empty()) {
                            const auto fit = functions_.find(instSym);
                            if (fit != functions_.end() && fit->second.decl != nullptr) {
                                resolvedMethodSym = instSym;
                                matchedDecl = fit->second.decl;
                                winningCand.decl = matchedDecl;
                                winningCand.resolvedKey = instSym;
                            }
                        }
                        break;
                    }
                }
                // [ISO/IEC 14882:2024 §6.5.2] Derived class member declarations hide base members of the same name.
                if (matchedDecl != nullptr || sawCandidateName) {
                    break;
                }
                const auto sit = structs_.find(curStruct);
                if (sit == structs_.end() || sit->second == nullptr) {
                    continue;
                }
                for (const BaseClassSpec& bs : sit->second->bases) {
                    if (!bs.baseName.empty() && visitedStructs.insert(bs.baseName).second) {
                        baseQueue.push(bs.baseName);
                    }
                }
                if (sit->second->bases.empty() && !sit->second->baseStructName.empty()
                    && visitedStructs.insert(sit->second->baseStructName).second) {
                    baseQueue.push(sit->second->baseStructName);
                }
            }

            if (matchedDecl == nullptr) {
                diagnostics_.emitError(
                    sawCandidateName ? DiagnosticId::ArgumentCountMismatch : DiagnosticId::UndeclaredIdentifier,
                    call->location,
                    objT.structName + "::" + mem->memberName);
                return false;
            }
            if (!checkMemberAccess(matchedDecl->ownerStruct, matchedDecl->access, call->location, resolvedMethodSym)) {
                return false;
            }
            if (!applyDefaultArgsAndConversions(call, winningCand)) {
                return false;
            }
            call->resolvedDecl = const_cast<FunctionDecl*>(matchedDecl);
            call->resolvedCallee = resolvedMethodSym;
            call->richType = matchedDecl->returnRichType;
            call->inferredType = call->richType.toTypeKind();
            call->isLValue = call->richType.isReference;
            return true;
        }

        // Qualified or templated free function call.
        std::string lookupName = call->callee;
        if (auto* qref = dynamic_cast<QualifiedRefExpr*>(call->calleeExpr)) {
            std::string scopeStr;
            for (size_t i = 0; i < qref->scopes.size(); ++i) {
                if (i > 0) {
                    scopeStr.append("::");
                }
                scopeStr.append(qref->scopes[i]);
                const bool hasScopeArgs = (i < qref->scopeHasTemplateArgs.size() && qref->scopeHasTemplateArgs[i])
                    || (i < qref->scopeTemplateArgs.size() && !qref->scopeTemplateArgs[i].empty());
                if (hasScopeArgs) {
                    const std::vector<Type> emptyArgs;
                    const auto& scopeArgs = i < qref->scopeTemplateArgs.size() ? qref->scopeTemplateArgs[i] : emptyArgs;
                    const std::string instScope = instantiateStructTemplate(scopeStr, scopeArgs, activeNamespaces_);
                    if (!instScope.empty()) {
                        scopeStr = instScope;
                    }
                }
            }
            if (!scopeStr.empty()) {
                scopeStr = scopeGraph_.canonicalizeNamespace(scopeStr, activeNamespaces_);
            }
            lookupName = scopeStr.empty() ? qref->name : (scopeStr + "::" + qref->name);
        }

        auto resolveCallAgainstDecls = [&](
                                           const std::vector<FunctionDecl*>& decls,
                                           bool allowExplicit,
                                           OverloadCandidate& outWinner,
                                           bool& outAmbig,
                                           bool& outSawAny) -> bool {
            outAmbig = false;
            outSawAny = !decls.empty();
            std::vector<OverloadCandidate> cands;
            for (FunctionDecl* fn : decls) {
                if (fn == nullptr) {
                    continue;
                }
                const bool isVar = fn->isVariadic;
                const size_t maxParams = fn->params.size();
                if (call->args.size() > maxParams && !isVar) {
                    continue;
                }
                bool defOk = true;
                for (size_t k = call->args.size(); k < maxParams; ++k) {
                    if (fn->params[k].defaultValue == nullptr) {
                        defOk = false;
                        break;
                    }
                }
                if (!defOk) {
                    continue;
                }
                OverloadCandidate c;
                c.decl = fn;
                c.isTemplateInstantiation = fn->isTemplateInstantiation;
                c.resolvedKey = fn->qualifiedName.empty() ? fn->name : fn->qualifiedName;
                const size_t nCheck = std::min(call->args.size(), maxParams);
                for (size_t i = 0; i < nCheck; ++i) {
                    c.icsList.push_back(buildICS(call->args[i], argTypes[i], fn->params[i].richType, true, allowExplicit, c.isTemplateInstantiation));
                }
                if (isVar && call->args.size() > maxParams) {
                    for (size_t i = maxParams; i < call->args.size(); ++i) {
                        ImplicitConversionSequence ell;
                        ell.rank = ConversionRank::Ellipsis;
                        ell.primaryKind = ConversionKind::EllipsisConv;
                        c.icsList.push_back(ell);
                    }
                }
                cands.push_back(std::move(c));
            }
            const OverloadCandidate* win = resolveOverloadCandidates(cands, false, call->location, outAmbig);
            if (win != nullptr) {
                outWinner = *win;
                return true;
            }
            return false;
        };

        // Functional-style temporary struct construction: StructName(args...)
        {
            std::string structKey = lookupName;
            if (!structs_.contains(structKey) && (call->hasTemplateArgs || !call->templateArgs.empty())) {
                const std::string inst = instantiateStructTemplate(lookupName, call->templateArgs, activeNamespaces_);
                if (!inst.empty()) {
                    structKey = inst;
                }
            }
            if (!structs_.contains(structKey)) {
                std::string sgType;
                if (scopeGraph_.resolveTypeName(structKey, activeNamespaces_, blockUsings_, sgType) && structs_.contains(sgType)) {
                    structKey = sgType;
                }
            }
            if (!structs_.contains(structKey) && !activeNamespaces_.empty()) {
                for (size_t n = activeNamespaces_.size(); n > 0; --n) {
                    std::string prefix;
                    for (size_t i = 0; i < n; ++i) {
                        prefix.append(activeNamespaces_[i]);
                        prefix.append("::");
                    }
                    if (structs_.contains(prefix + structKey)) {
                        structKey = prefix + structKey;
                        break;
                    }
                }
            }
            const auto stIt = structs_.find(structKey);
            if (stIt != structs_.end()) {
                if (stIt->second->isAbstract) {
                    diagnostics_.emitError(DiagnosticId::AbstractClassInstantiation, call->location, stIt->second->qualifiedName);
                    return false;
                }
                const std::string ctorKey = stIt->second->qualifiedName + "::__ctor";
                Type stType { };
                stType.base = BaseTypeKind::Struct;
                stType.structName = stIt->second->qualifiedName;
                if (const auto ovIt = overloads_.find(ctorKey); ovIt != overloads_.end()) {
                    std::vector<FunctionDecl*> ctorDecls;
                    for (const FunctionSignature& s : ovIt->second) {
                        if (s.decl != nullptr) {
                            ctorDecls.push_back(s.decl);
                        }
                    }
                    OverloadCandidate ctorWinner;
                    bool ctorAmbig = false;
                    bool sawCtor = false;
                    if (!resolveCallAgainstDecls(ctorDecls, true, ctorWinner, ctorAmbig, sawCtor)) {
                        if (ctorAmbig) {
                            return false;
                        }
                        diagnostics_.emitError(DiagnosticId::ArgumentCountMismatch, call->location, ctorKey);
                        return false;
                    }
                    if (!applyDefaultArgsAndConversions(call, ctorWinner)) {
                        return false;
                    }
                    if (ctorWinner.decl != nullptr
                        && !checkMemberAccess(ctorWinner.decl->ownerStruct, ctorWinner.decl->access, call->location, ctorKey)) {
                        return false;
                    }
                    call->resolvedDecl = ctorWinner.decl;
                    call->resolvedCallee = ctorKey;
                    call->richType = stType;
                    call->inferredType = TypeKind::Int64;
                    return true;
                }
                if (call->args.empty()) {
                    call->resolvedCallee = "__ctor_default:" + stIt->second->qualifiedName;
                    call->richType = stType;
                    call->inferredType = TypeKind::Int64;
                    return true;
                }
            }
        }

        std::vector<FunctionDecl*> candidateDecls;
        collectCallCandidates(call, lookupName, argTypes, candidateDecls);
        if (candidateDecls.empty()) {
            if (const auto ovIt = overloads_.find(lookupName); ovIt != overloads_.end()) {
                for (const FunctionSignature& sig : ovIt->second) {
                    if (sig.decl != nullptr && !sig.decl->isFriend) {
                        candidateDecls.push_back(sig.decl);
                    }
                }
            }
        }

        bool sawAmbiguous = false;
        bool sawOverloadName = false;
        OverloadCandidate winningFreeCand;
        bool matchedFree = resolveCallAgainstDecls(candidateDecls, false, winningFreeCand, sawAmbiguous, sawOverloadName);
        if (sawAmbiguous) {
            return false;
        }

        if (!matchedFree && !sawOverloadName && !activeNamespaces_.empty()) {
            for (size_t n = activeNamespaces_.size(); n > 0; --n) {
                std::string prefix;
                for (size_t i = 0; i < n; ++i) {
                    prefix.append(activeNamespaces_[i]);
                    prefix.append("::");
                }
                if (const auto ovIt = overloads_.find(prefix + lookupName); ovIt != overloads_.end()) {
                    lookupName = prefix + lookupName;
                    std::vector<FunctionDecl*> nsDecls;
                    for (const FunctionSignature& sig : ovIt->second) {
                        if (sig.decl != nullptr && !sig.decl->isFriend) {
                            nsDecls.push_back(sig.decl);
                        }
                    }
                    matchedFree = resolveCallAgainstDecls(nsDecls, false, winningFreeCand, sawAmbiguous, sawOverloadName);
                    if (sawAmbiguous) {
                        return false;
                    }
                    break;
                }
            }
        }

        // Instantiate function template when explicit template arguments or matching template exists.
        if (!matchedFree) {
            std::vector<Type> instArgs = call->templateArgs;
            bool matchedTemplate = call->hasTemplateArgs || !call->templateArgs.empty();
            std::vector<Type> deducedArgs;
            for (const bool tryVariadic : { false, true }) {
                bool found = false;
                for (TemplateDecl* td : templates_) {
                    if (td->templatedFunction == nullptr
                        || (td->qualifiedName != lookupName && td->name != lookupName)
                        || td->params.empty()) {
                        continue;
                    }
                    const bool isVariadic = td->params.back().isParameterPack;
                    if (isVariadic != tryVariadic) {
                        continue;
                    }
                    if (deduceFunctionTemplateArgs(td, call->templateArgs, call->args, deducedArgs, &structs_)) {
                        instArgs = std::move(deducedArgs);
                        matchedTemplate = true;
                        found = true;
                        if (td->qualifiedName != lookupName && lookupName.find("::") == std::string::npos) {
                            lookupName = td->qualifiedName;
                        }
                        break;
                    }
                }
                if (found) {
                    break;
                }
            }
            if (!matchedTemplate && !call->args.empty()) {
                size_t dedCount = 1;
                bool matchedAny = false;
                for (TemplateDecl* td : templates_) {
                    if (td->templatedFunction != nullptr
                        && (td->qualifiedName == lookupName || td->name == lookupName)
                        && !td->params.empty()
                        && td->params.size() <= call->args.size()) {
                        dedCount = td->params.size();
                        matchedAny = true;
                        break;
                    }
                }
                if (matchedAny) {
                    for (size_t i = 0; i < dedCount && i < call->args.size(); ++i) {
                        Type deduced = call->args[i]->richType;
                        deduced.isReference = false;
                        deduced.isConst = false;
                        instArgs.push_back(std::move(deduced));
                    }
                    matchedTemplate = !instArgs.empty();
                }
            }
            if (matchedTemplate || !instArgs.empty()) {
                const std::string inst = instantiateFunctionTemplate(lookupName, instArgs, activeNamespaces_, call->args.size());
                if (!inst.empty()) {
                    lookupName = inst;
                    if (const auto ovIt = overloads_.find(lookupName); ovIt != overloads_.end()) {
                        std::vector<FunctionDecl*> tmplDecls;
                        for (const FunctionSignature& sig : ovIt->second) {
                            if (sig.decl != nullptr) {
                                tmplDecls.push_back(sig.decl);
                            }
                        }
                        matchedFree = resolveCallAgainstDecls(tmplDecls, false, winningFreeCand, sawAmbiguous, sawOverloadName);
                        if (sawAmbiguous) {
                            return false;
                        }
                    }
                }
            }
        }

        if (!matchedFree || winningFreeCand.decl == nullptr) {
            diagnostics_.emitError(
                sawOverloadName ? DiagnosticId::ArgumentCountMismatch : DiagnosticId::UndeclaredIdentifier,
                call->location,
                lookupName);
            return false;
        }
        if (!applyDefaultArgsAndConversions(call, winningFreeCand)) {
            return false;
        }
        call->resolvedDecl = winningFreeCand.decl;
        call->resolvedCallee = winningFreeCand.resolvedKey.empty() ? lookupName : winningFreeCand.resolvedKey;
        call->richType = winningFreeCand.decl->returnRichType;
        call->inferredType = call->richType.toTypeKind();
        call->isLValue = call->richType.isReference;
        if (winningFreeCand.decl->isConsteval) {
            int64_t ceVal = 0;
            if (evalConstExpr(call, ceVal)) {
                call->hasConstevalValue = true;
                call->constevalValue = ceVal;
            } else if (!inConstEvalContext_) {
                diagnostics_.emitError(DiagnosticId::ConstEvalRequired, call->location, call->resolvedCallee);
                return false;
            }
        }
        return true;
    }

    return false;
}

bool Sema::lookupVar(const std::string& name, Type& outType) const
{
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        const auto found = it->find(name);
        if (found != it->end()) {
            outType = found->second;
            return true;
        }
    }
    const auto gIt = globals_.find(name);
    if (gIt != globals_.end()) {
        outType = gIt->second;
        return true;
    }
    for (size_t n = activeNamespaces_.size(); n > 0; --n) {
        std::string prefix;
        for (size_t i = 0; i < n; ++i) {
            prefix.append(activeNamespaces_[i]);
            prefix.append("::");
        }
        const auto nsIt = globals_.find(prefix + name);
        if (nsIt != globals_.end()) {
            outType = nsIt->second;
            return true;
        }
    }
    std::string sgKey;
    if (scopeGraph_.resolveValueOrConstantName(name, activeNamespaces_, blockUsings_, sgKey)) {
        const auto sgIt = globals_.find(sgKey);
        if (sgIt != globals_.end()) {
            outType = sgIt->second;
            return true;
        }
    }
    return false;
}

bool Sema::lookupConstant(const std::string& name, int64_t& outValue) const
{
    const auto it = constants_.find(name);
    if (it != constants_.end()) {
        outValue = it->second;
        return true;
    }
    if (!activeStruct_.empty()) {
        const auto sit = constants_.find(activeStruct_ + "::" + name);
        if (sit != constants_.end()) {
            outValue = sit->second;
            return true;
        }
    }
    for (size_t n = activeNamespaces_.size(); n > 0; --n) {
        std::string prefix;
        for (size_t i = 0; i < n; ++i) {
            prefix.append(activeNamespaces_[i]);
            prefix.append("::");
        }
        const auto nit = constants_.find(prefix + name);
        if (nit != constants_.end()) {
            outValue = nit->second;
            return true;
        }
    }
    std::string sgKey;
    if (scopeGraph_.resolveValueOrConstantName(name, activeNamespaces_, blockUsings_, sgKey)) {
        const auto sgIt = constants_.find(sgKey);
        if (sgIt != constants_.end()) {
            outValue = sgIt->second;
            return true;
        }
    }
    return false;
}

bool Sema::convertToBoolIfStruct(Expr*& expr)
{
    if (expr == nullptr || expr->richType.base != BaseTypeKind::Struct || expr->richType.isPointer()) {
        return true;
    }
    const std::string opSym = expr->richType.structName + "::operator bool";
    if (!overloads_.contains(opSym)) {
        return true;
    }
    bool ambiguous = false;
    const bool isConstRec = expr->richType.isConst || expr->richType.isPointeeConst;
    const FunctionSignature* sig = resolveOverload(opSym, { }, isConstRec, expr->location, ambiguous);
    if (ambiguous) {
        return false;
    }
    if (sig == nullptr) {
        return true;
    }
    auto memOwned = std::make_unique<MemberExpr>();
    memOwned->location = expr->location;
    memOwned->base = expr;
    memOwned->memberName = "operator bool";
    memOwned->isArrow = false;
    MemberExpr* mem = memOwned.get();
    tu_->synthesizedNodes.push_back(std::move(memOwned));

    auto callOwned = std::make_unique<CallExpr>();
    callOwned->location = expr->location;
    callOwned->callee = "operator bool";
    callOwned->calleeExpr = mem;
    callOwned->resolvedDecl = sig->decl;
    callOwned->resolvedCallee = opSym;
    callOwned->richType = Type::fromTypeKind(TypeKind::Bool);
    callOwned->inferredType = TypeKind::Bool;
    Expr* callPtr = callOwned.get();
    tu_->synthesizedNodes.push_back(std::move(callOwned));
    expr = callPtr;
    return true;
}

bool Sema::synthesizeLambdaClosure(LambdaExpr* lambda)
{
    if (!lambda->synthesizedStructName.empty()) {
        Type closureType { };
        closureType.base = BaseTypeKind::Struct;
        closureType.structName = lambda->synthesizedStructName;
        lambda->richType = closureType;
        lambda->inferredType = TypeKind::Int64;
        return true;
    }

    const std::string closureName = "__lambda_" + std::to_string(++lambdaCounter_);
    std::vector<std::string> captureOrder;
    std::unordered_map<std::string, bool> captureByRef;

    for (const LambdaCapture& cap : lambda->captures) {
        if (captureByRef.emplace(cap.name, cap.byRef).second) {
            captureOrder.push_back(cap.name);
        }
    }

    if (lambda->captureDefault != CaptureDefault::None) {
        std::unordered_set<std::string> bound;
        for (const ParamDecl& p : lambda->params) {
            bound.insert(p.name);
        }
        std::vector<std::string> freeVars;
        std::unordered_set<std::string> seenFree;
        collectFreeVarsInStmt(lambda->body, bound, freeVars, seenFree);
        for (const std::string& name : freeVars) {
            if (captureByRef.contains(name)) {
                continue;
            }
            bool inLocalScope = false;
            for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
                if (it->contains(name)) {
                    inLocalScope = true;
                    break;
                }
            }
            if (inLocalScope && !constants_.contains(name)) {
                captureByRef[name] = (lambda->captureDefault == CaptureDefault::ByRef);
                captureOrder.push_back(name);
            }
        }
    }

    auto sdOwned = std::make_unique<StructDecl>();
    StructDecl* sd = sdOwned.get();
    sd->location = lambda->location;
    sd->name = closureName;
    sd->qualifiedName = closureName;
    sd->isTemplateInstantiation = true;

    lambda->resolvedCaptureNames.clear();
    lambda->resolvedCaptureByRef.clear();

    for (const std::string& capName : captureOrder) {
        Type srcT { };
        bool foundInLocal = false;
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            const auto f = it->find(capName);
            if (f != it->end()) {
                srcT = f->second;
                foundInLocal = true;
                break;
            }
        }
        if (!foundInLocal) {
            diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, lambda->location, capName);
            return false;
        }
        const bool byRef = captureByRef[capName];
        StructField sf;
        sf.name = capName;
        sf.type = srcT;
        if (byRef) {
            sf.type.isReference = true;
            sf.type.isConst = false;
        } else {
            sf.type.isReference = false;
            sf.type.isConst = !lambda->isMutable;
        }
        sd->fields.push_back(std::move(sf));
        lambda->resolvedCaptureNames.push_back(capName);
        lambda->resolvedCaptureByRef.push_back(byRef);
    }

    for (ParamDecl& p : lambda->params) {
        p.richType = resolveType(p.richType, activeNamespaces_);
        p.type = p.richType.toTypeKind();
    }

    Type retT { };
    if (lambda->hasExplicitReturnType) {
        lambda->returnType = resolveType(lambda->returnType, activeNamespaces_);
        retT = lambda->returnType;
    } else {
        retT.base = BaseTypeKind::Auto;
    }

    auto fnOwned = std::make_unique<FunctionDecl>();
    FunctionDecl* opCall = fnOwned.get();
    opCall->location = lambda->location;
    opCall->name = "operator()";
    opCall->qualifiedName = closureName + "::operator()";
    opCall->returnRichType = retT;
    opCall->returnType = retT.toTypeKind();
    opCall->params = lambda->params;
    opCall->body = lambda->body;
    opCall->isMemberMethod = true;
    opCall->isConstMethod = !lambda->isMutable;
    opCall->ownerStruct = closureName;
    opCall->scopeNamespaces = activeNamespaces_;

    std::vector<Type> paramTypes;
    paramTypes.reserve(opCall->params.size());
    for (const ParamDecl& p : opCall->params) {
        paramTypes.push_back(p.richType);
    }

    structs_[closureName] = sd;
    if (!layoutStruct(sd)) {
        return false;
    }
    sd->methods.push_back(opCall);
    tu_->structs.push_back(sd);
    tu_->synthesizedNodes.push_back(std::move(sdOwned));
    tu_->synthesizedNodes.push_back(std::move(fnOwned));

    FunctionSignature sig {
        opCall->returnRichType,
        paramTypes,
        LinkageKind::CPlusPlus,
        true,
        false,
        true,
        closureName,
        opCall,
        opCall->isConstMethod
    };
    overloads_[opCall->qualifiedName].push_back(sig);
    functions_[opCall->qualifiedName] = sig;
    if (opCall->isConstMethod) {
        functions_[opCall->qualifiedName + "#const"] = sig;
    }

    const auto savedScopes = scopes_;
    const std::string savedStruct = activeStruct_;
    const auto savedNs = activeNamespaces_;
    const int savedLoop = loopDepth_;
    const int savedSwitch = switchDepth_;
    const auto savedLabels = functionLabels_;
    const bool savedConstEval = inConstEvalContext_;

    loopDepth_ = 0;
    switchDepth_ = 0;
    const bool bodyOk = analyzeFunction(opCall);

    scopes_ = savedScopes;
    activeStruct_ = savedStruct;
    activeNamespaces_ = savedNs;
    loopDepth_ = savedLoop;
    switchDepth_ = savedSwitch;
    functionLabels_ = savedLabels;
    inConstEvalContext_ = savedConstEval;

    if (!bodyOk) {
        return false;
    }

    lambda->returnType = opCall->returnRichType;
    lambda->synthesizedStructName = closureName;
    for (FunctionSignature& cand : overloads_[opCall->qualifiedName]) {
        if (cand.decl == opCall) {
            cand.returnType = opCall->returnRichType;
        }
    }
    functions_[opCall->qualifiedName].returnType = opCall->returnRichType;
    if (opCall->isConstMethod) {
        functions_[opCall->qualifiedName + "#const"].returnType = opCall->returnRichType;
    }

    Type closureType { };
    closureType.base = BaseTypeKind::Struct;
    closureType.structName = closureName;
    lambda->richType = closureType;
    lambda->inferredType = TypeKind::Int64;
    return true;
}

} // namespace compiler
