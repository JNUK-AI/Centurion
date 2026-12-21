/**
 * @file SemaTemplate.cpp
 * @brief C++23 template instantiation, deduction, SFINAE, partial ordering, fold/pack expansion, CTAD, and concepts.
 */
#include "compiler/sema/Sema.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <functional>
#include <memory>
#include <unordered_set>

namespace compiler {

namespace {

    /**
     * @brief Check if a bound TemplateParam holds a symbolic non-numeric identifier.
     * @param t Bound template argument type.
     * @return True when t represents a symbolic non-type argument such as a function name.
     */
    bool isSymbolicNonTypeArg(const Type& t)
    {
        if (t.base != BaseTypeKind::TemplateParam || t.structName.empty()) {
            return false;
        }
        if (t.structName == "true" || t.structName == "false") {
            return false;
        }
        const char c = t.structName[0];
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
    }

    /**
     * @brief RAII scope guard saving and rolling back diagnostics on SFINAE substitution failures.
     */
    class SFINAEGuard {
    public:
        /**
         * @brief Snapshot current diagnostic error count.
         * @param diag Active DiagnosticsEngine reference.
         */
        explicit SFINAEGuard(DiagnosticsEngine& diag)
            : diag_(diag)
            , snap_(diag.snapshot())
        {
        }

        /**
         * @brief Restore diagnostics if substitution did not commit.
         */
        ~SFINAEGuard()
        {
            if (!committed_) {
                diag_.restore(snap_);
            }
        }

        /**
         * @brief Retain diagnostics produced inside this guard.
         */
        void commit() { committed_ = true; }

    private:
        DiagnosticsEngine& diag_; ///< Target diagnostic sink.
        size_t snap_ { 0 }; ///< Saved error count at entry.
        bool committed_ { false }; ///< True once substitution succeeds.
    };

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
            s.append(t.isLongLong ? "int64_ll" : "int64");
            break;
        case BaseTypeKind::UInt64:
            s.append(t.isLongLong ? "uint64_ll" : "uint64");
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
            s.append("memptr<");
            s.append(t.structName);
            if (t.canonicalType.isValid()) {
                s.push_back('#');
                s.append(std::to_string(t.canonicalType.id));
            }
            s.push_back('>');
            break;
        }
        if (t.isUnboundedArray) {
            s.append("[]");
        } else if (t.arrayLength > 0) {
            s.push_back('[');
            s.append(std::to_string(t.arrayLength));
            s.push_back(']');
        } else if (!t.arrayLengthParam.empty()) {
            s.push_back('[');
            s.append(t.arrayLengthParam);
            s.push_back(']');
        }
        for (uint8_t i = 0; i < t.pointerDepth; ++i) {
            s.push_back('*');
        }
        if (t.isReference) {
            s.append(t.isRvalueRef ? "&&" : "&");
        }
        return s;
    }

    /**
     * @brief Extract the base template qualified name before template angle brackets.
     * @param instName Instantiated struct or template qualified name.
     * @return Base qualified name without trailing template argument list.
     */
    std::string stripTemplateSpecializationSuffix(const std::string& instName)
    {
        const size_t pos = instName.find('<');
        return (pos == std::string::npos) ? instName : instName.substr(0, pos);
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
     * @brief Try parsing an encoded integer or boolean literal template argument.
     * @param text Encoded argument text.
     * @param outValue Receives parsed signed 64-bit value on success.
     * @return True when text represents a boolean or integer constant.
     */
    bool tryParseNonTypeInt(const std::string& text, int64_t& outValue)
    {
        if (text == "true") {
            outValue = 1;
            return true;
        }
        if (text == "false") {
            outValue = 0;
            return true;
        }
        if (text.empty()) {
            return false;
        }
        int64_t val = 0;
        const char* begin = text.data();
        const char* end = begin + text.size();
        const auto fc = std::from_chars(begin, end, val);
        if (fc.ec != std::errc() || fc.ptr != end) {
            return false;
        }
        outValue = val;
        return true;
    }

    /**
     * @brief Parse an encoded integer or boolean literal template argument.
     * @param arg Template argument descriptor.
     * @return Parsed signed 64-bit value, or zero on parse failure.
     */
    int64_t parseNonTypeInt(const Type& arg)
    {
        int64_t val = 0;
        return tryParseNonTypeInt(arg.structName, val) ? val : 0;
    }

    /**
     * @brief Compare two resolved template arguments, unifying boolean and integer non-type encodings.
     * @param a First template argument.
     * @param b Second template argument.
     * @return True when both denote the same type or constant value.
     */
    bool sameTemplateArgOrValue(const Type& a, const Type& b)
    {
        if (a == b) {
            return true;
        }
        if (a.base == BaseTypeKind::TemplateParam && b.base == BaseTypeKind::TemplateParam
            && a.pointerDepth == b.pointerDepth && a.isReference == b.isReference
            && !a.hasTemplateArgs && !b.hasTemplateArgs
            && a.nonTypeExpr == nullptr && b.nonTypeExpr == nullptr) {
            int64_t va = 0;
            int64_t vb = 0;
            if (tryParseNonTypeInt(a.structName, va) && tryParseNonTypeInt(b.structName, vb)) {
                return va == vb;
            }
        }
        return false;
    }

    /**
     * @brief Locate the first bound type or value pack name referenced inside a Type pattern.
     * @param t Pattern type descriptor.
     * @param packs Active pack bindings.
     * @return Matching pack name, or empty string when none appears.
     */
    std::string findTypePackName(const Type& t, const PackBindings& packs)
    {
        if (packs.typePacks.contains(t.structName) || packs.valPacks.contains(t.structName)) {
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

    Expr* cloneExpr(
        const Expr* expr,
        const std::unordered_map<std::string, Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings,
        TranslationUnit* owner,
        const PackBindings* packBindings = nullptr);

    Type substituteType(
        const Type& t,
        const std::unordered_map<std::string, Type>& typeBindings,
        const PackBindings* packs = nullptr,
        const std::unordered_map<std::string, int64_t>* valBindings = nullptr,
        TranslationUnit* owner = nullptr);

    /**
     * @brief Substitute and expand parameter pack arguments inside a template argument list.
     * @param patternArgs Uninstantiated template argument list.
     * @param typeBindings Bound single template type parameters.
     * @param packs Optional active pack bindings.
     * @param valBindings Optional non-type value bindings for expression NTTP cloning.
     * @param owner Optional TranslationUnit owning cloned AST nodes.
     * @return Substituted and expanded template argument vector.
     */
    std::vector<Type> expandTypeList(
        const std::vector<Type>& patternArgs,
        const std::unordered_map<std::string, Type>& typeBindings,
        const PackBindings* packs,
        const std::unordered_map<std::string, int64_t>* valBindings = nullptr,
        TranslationUnit* owner = nullptr)
    {
        std::vector<Type> expanded;
        for (const Type& arg : patternArgs) {
            if (arg.isPackExpansion && packs != nullptr) {
                const std::string packName = findTypePackName(arg, *packs);
                if (const auto packIt = packs->typePacks.find(packName); packIt != packs->typePacks.end()) {
                    for (const Type& elem : packIt->second) {
                        auto localTypes = typeBindings;
                        localTypes[packName] = elem;
                        Type item = arg;
                        item.isPackExpansion = false;
                        expanded.push_back(substituteType(item, localTypes, packs, valBindings, owner));
                    }
                    continue;
                }
                if (const auto vpackIt = packs->valPacks.find(packName); vpackIt != packs->valPacks.end()) {
                    for (int64_t val : vpackIt->second) {
                        auto localTypes = typeBindings;
                        Type valT;
                        valT.base = BaseTypeKind::TemplateParam;
                        valT.structName = std::to_string(val);
                        localTypes[packName] = std::move(valT);
                        Type item = arg;
                        item.isPackExpansion = false;
                        expanded.push_back(substituteType(item, localTypes, packs, valBindings, owner));
                    }
                    continue;
                }
            }
            Type item = arg;
            const bool keepPackExpansion = arg.isPackExpansion;
            item.isPackExpansion = false;
            Type sub = substituteType(item, typeBindings, packs, valBindings, owner);
            if (keepPackExpansion) {
                sub.isPackExpansion = true;
            }
            expanded.push_back(std::move(sub));
        }
        return expanded;
    }

    /**
     * @brief Collapse lvalue and rvalue references on substitution per ISO C++23 §9.3.4.3.
     * @param bound Substituted argument type that may carry reference flags.
     * @param pattern Original pattern type that may add reference qualifiers.
     * @param out Output type receiving collapsed reference flags.
     */
    void applyReferenceCollapsing(const Type& bound, const Type& pattern, Type& out)
    {
        const bool anyRef = bound.isReference || pattern.isReference;
        out.isReference = anyRef;
        if (!anyRef) {
            out.isRvalueRef = false;
            return;
        }
        if ((bound.isReference && !bound.isRvalueRef) || (pattern.isReference && !pattern.isRvalueRef)) {
            out.isRvalueRef = false;
        } else {
            out.isRvalueRef = true;
        }
    }

    /**
     * @brief Substitute template parameter bindings into a Type.
     * @param t Pattern Type.
     * @param typeBindings Map from template parameter name to concrete Type.
     * @param packs Optional active parameter pack bindings.
     * @param valBindings Optional non-type value bindings for expression NTTP cloning.
     * @param owner Optional TranslationUnit owning cloned AST nodes.
     * @return Substituted Type.
     */
    Type substituteType(
        const Type& t,
        const std::unordered_map<std::string, Type>& typeBindings,
        const PackBindings* packs,
        const std::unordered_map<std::string, int64_t>* valBindings,
        TranslationUnit* owner)
    {
        auto resolveArrayBound = [&](Type& ty) {
            if (ty.arrayLength == 0 && !ty.arrayLengthParam.empty()) {
                if (valBindings != nullptr) {
                    if (const auto vit = valBindings->find(ty.arrayLengthParam); vit != valBindings->end() && vit->second > 0) {
                        ty.arrayLength = static_cast<uint64_t>(vit->second);
                        ty.arrayLengthParam.clear();
                        ty.canonicalType = QualType { };
                        return;
                    }
                }
                if (const auto tit = typeBindings.find(ty.arrayLengthParam); tit != typeBindings.end()) {
                    int64_t parsed = 0;
                    if (tryParseNonTypeInt(tit->second.structName, parsed) && parsed > 0) {
                        ty.arrayLength = static_cast<uint64_t>(parsed);
                        ty.arrayLengthParam.clear();
                        ty.canonicalType = QualType { };
                    }
                }
            }
        };
        if ((t.base == BaseTypeKind::Struct || t.base == BaseTypeKind::TemplateParam) && !t.hasTemplateArgs
            && t.templateArgs.empty() && t.nonTypeExpr == nullptr) {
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
                applyReferenceCollapsing(it->second, t, out);
                if (!t.memberTypeName.empty()) {
                    out.memberTypeName = t.memberTypeName;
                }
                if (t.arrayLength > 0) {
                    out.arrayLength = t.arrayLength;
                }
                if (!t.arrayLengthParam.empty()) {
                    out.arrayLengthParam = t.arrayLengthParam;
                }
                if (t.arrayLengthExpr != nullptr) {
                    out.arrayLengthExpr = t.arrayLengthExpr;
                }
                resolveArrayBound(out);
                return out;
            }

            // Rewrite dependent member type names such as `T::value_type`.
            const size_t sep = t.structName.find("::");
            if (sep != std::string::npos) {
                const std::string head = t.structName.substr(0, sep);
                const auto hit = typeBindings.find(head);
                if (hit != typeBindings.end()) {
                    Type out = t;
                    out.isPackExpansion = false;
                    out.canonicalType = QualType { };
                    if (hit->second.base == BaseTypeKind::Struct && hit->second.pointerDepth == 0) {
                        out.structName = hit->second.structName + t.structName.substr(sep);
                    } else {
                        out.structName = "__dependent_failure::" + t.structName.substr(sep + 2);
                    }
                    return out;
                }
            }
        }

        Type out = t;
        out.isPackExpansion = false;
        // Rewrite dependent member template names such as `T::template Inner<int>`.
        if ((out.base == BaseTypeKind::Struct || out.base == BaseTypeKind::TemplateParam)
            && !out.isUnderlyingType) {
            const size_t sep = out.structName.find("::");
            if (sep != std::string::npos) {
                const std::string head = out.structName.substr(0, sep);
                const auto hit = typeBindings.find(head);
                if (hit != typeBindings.end()) {
                    out.canonicalType = QualType { };
                    if (hit->second.base == BaseTypeKind::Struct && hit->second.pointerDepth == 0) {
                        out.structName = hit->second.structName + out.structName.substr(sep);
                    } else {
                        out.structName = "__dependent_failure::" + out.structName.substr(sep + 2);
                    }
                }
            }
        }
        if ((t.base == BaseTypeKind::Struct || t.base == BaseTypeKind::TemplateParam)
            && !t.isUnderlyingType
            && (t.hasTemplateArgs || !t.templateArgs.empty())) {
            const auto ttIt = typeBindings.find(t.structName);
            if (ttIt != typeBindings.end() && !ttIt->second.structName.empty()
                && ttIt->second.structName.find('<') == std::string::npos) {
                out.structName = ttIt->second.structName;
            }
        }
        const bool hadArgs = t.hasTemplateArgs || !t.templateArgs.empty();
        out.templateArgs = expandTypeList(t.templateArgs, typeBindings, packs, valBindings, owner);
        out.hasTemplateArgs = hadArgs;
        if (t.nonTypeExpr != nullptr && owner != nullptr) {
            static const std::unordered_map<std::string, int64_t> emptyVals;
            out.nonTypeExpr = cloneExpr(
                t.nonTypeExpr,
                typeBindings,
                valBindings != nullptr ? *valBindings : emptyVals,
                owner,
                packs);
        }
        resolveArrayBound(out);
        return out;
    }

    /**
     * @brief Check if a type name belongs to any template parameter in params.
     * @param params Template parameter list.
     * @param name Candidate identifier.
     * @return Index of matching TemplateParam, or params.size() if not found.
     */
    size_t findTemplateParamIndex(const std::vector<TemplateParam>& params, const std::string& name)
    {
        for (size_t i = 0; i < params.size(); ++i) {
            if (params[i].name == name) {
                return i;
            }
        }
        return params.size();
    }

    /**
     * @brief Match a template specialization pattern type against a concrete argument type.
     * @param pattern Pattern Type from specialization header.
     * @param concrete Concrete resolved Type argument.
     * @param params Declared template parameters of the specialization.
     * @param outBindings Accumulated bindings from template parameter name to concrete Type.
     * @param structs Optional struct table for matching nested template specialization arguments.
     * @return True if pattern matches concrete cleanly.
     */
    bool matchPatternType(
        const Type& pattern,
        const Type& concrete,
        const std::vector<TemplateParam>& params,
        std::unordered_map<std::string, Type>& outBindings,
        const std::unordered_map<std::string, StructDecl*>* structs = nullptr,
        const TypeSystem* typeSystem = nullptr)
    {
        // [ISO/IEC 14882:2024 §13.7.6] Match unbounded array partial specialization T[].
        if (pattern.isUnboundedArray) {
            if (!concrete.isUnboundedArray || concrete.arrayLength > 0
                || pattern.pointerDepth != concrete.pointerDepth
                || pattern.isReference != concrete.isReference) {
                return false;
            }
            Type patElem = pattern;
            patElem.isUnboundedArray = false;
            patElem.canonicalType = QualType { };
            Type conElem = concrete;
            conElem.isUnboundedArray = false;
            conElem.canonicalType = QualType { };
            return matchPatternType(patElem, conElem, params, outBindings, structs, typeSystem);
        }

        // [ISO/IEC 14882:2024 §13.7.6] Match bounded array partial specialization T[N].
        if (pattern.arrayLength > 0 || !pattern.arrayLengthParam.empty()) {
            if (concrete.arrayLength == 0 || pattern.pointerDepth != concrete.pointerDepth
                || pattern.isReference != concrete.isReference) {
                return false;
            }
            if (!pattern.arrayLengthParam.empty()) {
                const size_t nIdx = findTemplateParamIndex(params, pattern.arrayLengthParam);
                if (nIdx >= params.size()) {
                    return false;
                }
                Type nVal { };
                nVal.base = BaseTypeKind::TemplateParam;
                nVal.structName = std::to_string(concrete.arrayLength);
                const auto existing = outBindings.find(pattern.arrayLengthParam);
                if (existing != outBindings.end() && existing->second.structName != nVal.structName) {
                    return false;
                }
                outBindings[pattern.arrayLengthParam] = std::move(nVal);
            } else if (pattern.arrayLength != concrete.arrayLength) {
                return false;
            }
            Type patElem = pattern;
            patElem.arrayLength = 0;
            patElem.arrayLengthParam.clear();
            patElem.canonicalType = QualType { };
            Type conElem = concrete;
            conElem.arrayLength = 0;
            conElem.arrayLengthParam.clear();
            conElem.canonicalType = QualType { };
            return matchPatternType(patElem, conElem, params, outBindings, structs, typeSystem);
        }

        // [ISO/IEC 14882:2024 §13.7.6] Match pointer-to-member partial specialization R (C::*)(Args...).
        if (pattern.base == BaseTypeKind::MemberPointer) {
            if (concrete.base != BaseTypeKind::MemberPointer
                || pattern.isConst != concrete.isConst
                || pattern.isVolatile != concrete.isVolatile) {
                return false;
            }
            Type patCls { };
            patCls.base = BaseTypeKind::Struct;
            patCls.structName = pattern.structName;
            Type conCls { };
            conCls.base = BaseTypeKind::Struct;
            conCls.structName = concrete.structName;
            if (!matchPatternType(patCls, conCls, params, outBindings, structs, typeSystem)) {
                return false;
            }
            if (typeSystem != nullptr && pattern.canonicalType.isValid() && concrete.canonicalType.isValid()) {
                const TypeNode& pn = typeSystem->nodeOf(pattern.canonicalType.id);
                const TypeNode& cn = typeSystem->nodeOf(concrete.canonicalType.id);
                if (pn.kind != TypeNodeKind::MemberPointer || cn.kind != TypeNodeKind::MemberPointer) {
                    return false;
                }
                if (pn.pointee.isValid() && cn.pointee.isValid()) {
                    const TypeNode& pPt = typeSystem->nodeOf(pn.pointee.id);
                    const TypeNode& cPt = typeSystem->nodeOf(cn.pointee.id);
                    if (pPt.kind == TypeNodeKind::Function && cPt.kind == TypeNodeKind::Function) {
                        if (pPt.paramTypes.size() != cPt.paramTypes.size()) {
                            return false;
                        }
                        if (!matchPatternType(
                                typeSystem->toLegacyType(pPt.returnType),
                                typeSystem->toLegacyType(cPt.returnType),
                                params,
                                outBindings,
                                structs,
                                typeSystem)) {
                            return false;
                        }
                        for (size_t i = 0; i < pPt.paramTypes.size(); ++i) {
                            if (!matchPatternType(
                                    typeSystem->toLegacyType(pPt.paramTypes[i]),
                                    typeSystem->toLegacyType(cPt.paramTypes[i]),
                                    params,
                                    outBindings,
                                    structs,
                                    typeSystem)) {
                                return false;
                            }
                        }
                        return true;
                    }
                    return matchPatternType(
                        typeSystem->toLegacyType(pn.pointee),
                        typeSystem->toLegacyType(cn.pointee),
                        params,
                        outBindings,
                        structs,
                        typeSystem);
                }
            }
            return true;
        }

        const size_t tpIdx = findTemplateParamIndex(params, pattern.structName);
        if ((pattern.base == BaseTypeKind::Struct || pattern.base == BaseTypeKind::TemplateParam)
            && tpIdx < params.size() && !pattern.hasTemplateArgs && pattern.templateArgs.empty()) {
            if (pattern.pointerDepth > concrete.pointerDepth) {
                return false;
            }
            if (pattern.isReference && !concrete.isReference) {
                return false;
            }
            if (pattern.isReference && pattern.isRvalueRef != concrete.isRvalueRef) {
                return false;
            }
            Type stripped = concrete;
            if (pattern.pointerDepth > 0) {
                stripped.pointerDepth = static_cast<uint8_t>(concrete.pointerDepth - pattern.pointerDepth);
                if (stripped.pointerDepth == 0) {
                    if ((pattern.isPointeeConst && !concrete.isPointeeConst)
                        || (pattern.isPointeeVolatile && !concrete.isPointeeVolatile)) {
                        return false;
                    }
                    stripped.isConst = concrete.isPointeeConst && !pattern.isPointeeConst;
                    stripped.isVolatile = concrete.isPointeeVolatile && !pattern.isPointeeVolatile;
                    stripped.isPointeeConst = false;
                    stripped.isPointeeVolatile = false;
                }
            }
            if (pattern.isReference) {
                stripped.isReference = false;
                stripped.isRvalueRef = false;
                stripped.isConst = concrete.isPointeeConst || concrete.isConst;
                stripped.isPointeeConst = false;
            }
            if (pattern.isConst) {
                if (!stripped.isConst) {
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

        // Match template-template or concrete nested specialization arguments: `C<T>` or `Box<T>`.
        if ((pattern.hasTemplateArgs || !pattern.templateArgs.empty())
            && concrete.base == BaseTypeKind::Struct && structs != nullptr) {
            if (pattern.pointerDepth != concrete.pointerDepth
                || pattern.isReference != concrete.isReference) {
                return false;
            }
            const auto sit = structs->find(concrete.structName);
            if (sit != structs->end() && sit->second != nullptr && !sit->second->templateSpecArgs.empty()) {
                const StructDecl* cSd = sit->second;
                const std::string cBase = stripTemplateSpecializationSuffix(cSd->qualifiedName);
                const bool isTTParam = (tpIdx < params.size() && params[tpIdx].isTemplateTemplate);
                if (isTTParam) {
                    Type ttBinding;
                    ttBinding.base = BaseTypeKind::Struct;
                    ttBinding.structName = cBase;
                    const auto existing = outBindings.find(pattern.structName);
                    if (existing != outBindings.end() && existing->second.structName != cBase) {
                        return false;
                    }
                    outBindings[pattern.structName] = ttBinding;
                } else if (cBase != pattern.structName
                    && cBase.substr(cBase.rfind("::") + 2) != pattern.structName) {
                    const size_t sep = cBase.rfind("::");
                    const std::string leaf = (sep == std::string::npos) ? cBase : cBase.substr(sep + 2);
                    if (leaf != pattern.structName) {
                        return false;
                    }
                }
                if (cSd->templateSpecArgs.size() != pattern.templateArgs.size()) {
                    return false;
                }
                for (size_t i = 0; i < pattern.templateArgs.size(); ++i) {
                    if (!matchPatternType(pattern.templateArgs[i], cSd->templateSpecArgs[i], params, outBindings, structs, typeSystem)) {
                        return false;
                    }
                }
                return true;
            }
        }

        return sameTemplateArgOrValue(pattern, concrete);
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
                        outPackLen = packs.typePacks.contains(pn)
                            ? packs.typePacks.at(pn).size()
                            : packs.valPacks.at(pn).size();
                        return true;
                    }
                }
            }
            for (const Type& t : qref->templateArgs) {
                const std::string pn = findTypePackName(t, packs);
                if (!pn.empty()) {
                    outPackLen = packs.typePacks.contains(pn)
                        ? packs.typePacks.at(pn).size()
                        : packs.valPacks.at(pn).size();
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
                outPackLen = packs.typePacks.contains(pn)
                    ? packs.typePacks.at(pn).size()
                    : packs.valPacks.at(pn).size();
                return true;
            }
            return findPackLengthInExpr(cast->expr, packs, outPackLen);
        }
        if (const auto* sz = dynamic_cast<const SizeofExpr*>(expr)) {
            if (sz->isType) {
                const std::string pn = findTypePackName(sz->queryType, packs);
                if (!pn.empty()) {
                    outPackLen = packs.typePacks.contains(pn)
                        ? packs.typePacks.at(pn).size()
                        : packs.valPacks.at(pn).size();
                    return true;
                }
                return false;
            }
            return findPackLengthInExpr(sz->queryExpr, packs, outPackLen);
        }
        if (const auto* al = dynamic_cast<const AlignofExpr*>(expr)) {
            const std::string pn = findTypePackName(al->queryType, packs);
            if (!pn.empty()) {
                outPackLen = packs.typePacks.contains(pn)
                    ? packs.typePacks.at(pn).size()
                    : packs.valPacks.at(pn).size();
                return true;
            }
            return false;
        }
        if (const auto* tt = dynamic_cast<const TypeTraitExpr*>(expr)) {
            std::string pn = findTypePackName(tt->lhsType, packs);
            if (pn.empty() && tt->hasRhsType) {
                pn = findTypePackName(tt->rhsType, packs);
            }
            for (const Type& extra : tt->extraArgs) {
                if (!pn.empty()) {
                    break;
                }
                pn = findTypePackName(extra, packs);
            }
            if (!pn.empty()) {
                outPackLen = packs.typePacks.contains(pn)
                    ? packs.typePacks.at(pn).size()
                    : packs.valPacks.at(pn).size();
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
                    outPackLen = packs.typePacks.contains(pn)
                        ? packs.typePacks.at(pn).size()
                        : packs.valPacks.at(pn).size();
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
            if (ne->placementAddr != nullptr && findPackLengthInExpr(ne->placementAddr, packs, outPackLen)) {
                return true;
            }
            const std::string pn = findTypePackName(ne->allocType, packs);
            if (!pn.empty()) {
                outPackLen = packs.typePacks.contains(pn)
                    ? packs.typePacks.at(pn).size()
                    : packs.valPacks.at(pn).size();
                return true;
            }
            for (const Expr* a : ne->args) {
                if (findPackLengthInExpr(a, packs, outPackLen)) {
                    return true;
                }
            }
            return false;
        }
        if (const auto* nx = dynamic_cast<const NoexceptExpr*>(expr)) {
            return findPackLengthInExpr(nx->operand, packs, outPackLen);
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
     */
    void bindPackElement(
        size_t k,
        size_t packLen,
        const std::unordered_map<std::string, Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings,
        const PackBindings& packBindings,
        std::unordered_map<std::string, Type>& outTypes,
        std::unordered_map<std::string, int64_t>& outVals,
        PackBindings& outPacks)
    {
        outTypes = typeBindings;
        outVals = valBindings;
        outPacks = packBindings;
        for (const auto& [name, vec] : packBindings.typePacks) {
            if (vec.size() == packLen) {
                outTypes[name] = vec[k];
            }
        }
        for (const auto& [name, vec] : packBindings.valPacks) {
            if (vec.size() == packLen) {
                outVals[name] = vec[k];
            }
        }
        for (const auto& [name, vec] : packBindings.exprParamPacks) {
            if (vec.size() == packLen) {
                outPacks.exprNameRemap[name] = vec[k];
            }
        }
    }

    /**
     * @brief Expand a C++17/23 fold expression across all pack elements into left- or right-associated AST nodes.
     * @param fe Parsed FoldExpr AST node.
     * @param typeBindings Active single type parameter bindings.
     * @param valBindings Active single value parameter bindings.
     * @param owner TranslationUnit owning synthesized AST nodes.
     * @param packBindings Optional active pack bindings.
     * @return Expanded Expr pointer representing the fold evaluation tree.
     */
    Expr* expandFoldExpr(
        const FoldExpr* fe,
        const std::unordered_map<std::string, Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings,
        TranslationUnit* owner,
        const PackBindings* packBindings)
    {
        auto keep = [&](std::unique_ptr<Expr> ptr) -> Expr* {
            auto* raw = ptr.get();
            owner->synthesizedNodes.push_back(std::move(ptr));
            return raw;
        };

        const Expr* packExpr = fe->pattern;
        const Expr* initExpr = fe->init;
        bool isLeftAssoc = fe->isLeftFold;
        size_t packLen = 0;
        bool foundPack = (packBindings != nullptr) && findPackLengthInExpr(packExpr, *packBindings, packLen);

        if (!foundPack && fe->init != nullptr && packBindings != nullptr
            && findPackLengthInExpr(fe->init, *packBindings, packLen)) {
            // Parser stores `pattern` in `init` for binary right folds `(pack op ... op init)`.
            packExpr = fe->init;
            initExpr = fe->pattern;
            isLeftAssoc = false;
            foundPack = true;
        }

        if (!foundPack || packLen == 0) {
            if (initExpr != nullptr) {
                return cloneExpr(initExpr, typeBindings, valBindings, owner, packBindings);
            }
            if (fe->op == BinaryOp::LogicalAnd) {
                auto b = std::make_unique<BoolLiteralExpr>();
                b->location = fe->location;
                b->value = true;
                return keep(std::move(b));
            }
            if (fe->op == BinaryOp::LogicalOr) {
                auto b = std::make_unique<BoolLiteralExpr>();
                b->location = fe->location;
                b->value = false;
                return keep(std::move(b));
            }
            auto zero = std::make_unique<IntLiteralExpr>();
            zero->location = fe->location;
            zero->value = 0;
            auto voidCast = std::make_unique<CastExpr>();
            voidCast->location = fe->location;
            voidCast->kind = CastKind::Static;
            voidCast->targetType = Type::fromTypeKind(TypeKind::Void);
            voidCast->expr = keep(std::move(zero));
            return keep(std::move(voidCast));
        }

        std::vector<Expr*> items;
        items.reserve(packLen);
        for (size_t k = 0; k < packLen; ++k) {
            std::unordered_map<std::string, Type> localTypes;
            std::unordered_map<std::string, int64_t> localVals;
            PackBindings localPacks;
            bindPackElement(k, packLen, typeBindings, valBindings, *packBindings, localTypes, localVals, localPacks);
            items.push_back(cloneExpr(packExpr, localTypes, localVals, owner, &localPacks));
        }

        auto makeBin = [&](Expr* lhs, Expr* rhs) -> Expr* {
            auto bin = std::make_unique<BinaryExpr>();
            bin->location = fe->location;
            bin->op = fe->op;
            bin->lhs = lhs;
            bin->rhs = rhs;
            return keep(std::move(bin));
        };

        if (isLeftAssoc) {
            Expr* acc = nullptr;
            size_t startIdx = 0;
            if (initExpr != nullptr) {
                acc = cloneExpr(initExpr, typeBindings, valBindings, owner, packBindings);
            } else {
                acc = items[0];
                startIdx = 1;
            }
            for (size_t i = startIdx; i < items.size(); ++i) {
                acc = makeBin(acc, items[i]);
            }
            return acc;
        }

        Expr* acc = nullptr;
        size_t endIdx = items.size();
        if (initExpr != nullptr) {
            acc = cloneExpr(initExpr, typeBindings, valBindings, owner, packBindings);
        } else {
            acc = items.back();
            endIdx = items.size() - 1;
        }
        for (size_t i = endIdx; i > 0; --i) {
            acc = makeBin(items[i - 1], acc);
        }
        return acc;
    }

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
                        std::unordered_map<std::string, Type> localTypes;
                        std::unordered_map<std::string, int64_t> localVals;
                        PackBindings localPacks;
                        bindPackElement(k, packLen, typeBindings, valBindings, *packBindings, localTypes, localVals, localPacks);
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
            return keep(std::make_unique<IntLiteralExpr>(*il));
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
            if (valBindings.contains(ref->name)) {
                const auto tit = typeBindings.find(ref->name);
                if (tit != typeBindings.end() && isSymbolicNonTypeArg(tit->second)) {
                    const std::string& sym = tit->second.structName;
                    // [ISO/IEC 14882:2024 §13.4.3] Materialize floating-point and structural class NTTPs.
                    if (sym.starts_with("__nttp_f:") && sym.size() > 10u) {
                        const bool isF32 = (sym.back() == 'f');
                        const uint64_t bits = std::stoull(sym.substr(9u, sym.size() - 10u));
                        auto fl = std::make_unique<FloatLiteralExpr>();
                        fl->location = ref->location;
                        fl->value = std::bit_cast<double>(bits);
                        fl->isFloat32 = isF32;
                        fl->richType = Type::fromTypeKind(isF32 ? TypeKind::Float32 : TypeKind::Float64);
                        fl->inferredType = fl->richType.toTypeKind();
                        return keep(std::move(fl));
                    }
                    if (sym.starts_with("__nttp_s:")) {
                        std::function<Expr*(const std::string&)> parseNttp = [&](const std::string& text) -> Expr* {
                            if (text.starts_with("__nttp_f:") && text.size() > 10u) {
                                const bool isF32 = (text.back() == 'f');
                                const uint64_t bits = std::stoull(text.substr(9u, text.size() - 10u));
                                auto fl = std::make_unique<FloatLiteralExpr>();
                                fl->location = ref->location;
                                fl->value = std::bit_cast<double>(bits);
                                fl->isFloat32 = isF32;
                                fl->richType = Type::fromTypeKind(isF32 ? TypeKind::Float32 : TypeKind::Float64);
                                fl->inferredType = fl->richType.toTypeKind();
                                return keep(std::move(fl));
                            }
                            if (text.starts_with("__nttp_s:")) {
                                const size_t brace = text.find('{');
                                const size_t endBrace = text.rfind('}');
                                if (brace != std::string::npos && endBrace != std::string::npos && endBrace >= brace) {
                                    auto il = std::make_unique<InitListExpr>();
                                    il->location = ref->location;
                                    il->typeName = text.substr(9u, brace - 9u);
                                    il->richType.base = BaseTypeKind::Struct;
                                    il->richType.structName = il->typeName;
                                    il->inferredType = TypeKind::Int64;
                                    const std::string body = text.substr(brace + 1u, endBrace - brace - 1u);
                                    size_t pos = 0;
                                    while (pos < body.size()) {
                                        size_t depth = 0;
                                        size_t end = pos;
                                        while (end < body.size()) {
                                            if (body[end] == '{') {
                                                ++depth;
                                            } else if (body[end] == '}') {
                                                if (depth > 0) {
                                                    --depth;
                                                }
                                            } else if (body[end] == ',' && depth == 0) {
                                                break;
                                            }
                                            ++end;
                                        }
                                        const std::string entry = body.substr(pos, end - pos);
                                        const size_t eq = entry.find('=');
                                        if (eq != std::string::npos) {
                                            il->designators.push_back(entry.substr(0u, eq));
                                            il->elements.push_back(parseNttp(entry.substr(eq + 1u)));
                                        }
                                        pos = end + 1u;
                                    }
                                    return keep(std::move(il));
                                }
                            }
                            auto il = std::make_unique<IntLiteralExpr>();
                            il->location = ref->location;
                            il->value = std::stoll(text);
                            return keep(std::move(il));
                        };
                        return parseNttp(sym);
                    }
                    auto n = std::make_unique<DeclRefExpr>(*ref);
                    n->name = sym;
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
            n->resolvedQualifiedName.clear();
            n->isConceptId = false;
            n->conceptValue = false;
            n->hasConstValue = false;
            n->constValue = 0;
            const bool hasFirstScopeArgs = (!qref->scopeHasTemplateArgs.empty() && qref->scopeHasTemplateArgs[0])
                || (!qref->scopeTemplateArgs.empty() && !qref->scopeTemplateArgs[0].empty());
            if (!qref->scopes.empty() && !hasFirstScopeArgs) {
                const auto sit = typeBindings.find(qref->scopes[0]);
                if (sit != typeBindings.end() && sit->second.base == BaseTypeKind::Struct) {
                    n->scopes[0] = sit->second.structName;
                }
            }
            n->scopeHasTemplateArgs.resize(n->scopeTemplateArgs.size(), false);
            for (size_t i = 0; i < n->scopeTemplateArgs.size(); ++i) {
                const bool had = (i < qref->scopeHasTemplateArgs.size() && qref->scopeHasTemplateArgs[i])
                    || !qref->scopeTemplateArgs[i].empty();
                n->scopeTemplateArgs[i] = expandTypeList(qref->scopeTemplateArgs[i], typeBindings, packBindings, &valBindings, owner);
                n->scopeHasTemplateArgs[i] = had;
            }
            const bool hadTerm = qref->hasTemplateArgs || !qref->templateArgs.empty();
            n->templateArgs = expandTypeList(qref->templateArgs, typeBindings, packBindings, &valBindings, owner);
            n->hasTemplateArgs = hadTerm;
            return keep(std::move(n));
        }
        if (const auto* nx = dynamic_cast<const NoexceptExpr*>(expr)) {
            auto n = std::make_unique<NoexceptExpr>(*nx);
            n->operand = cloneExpr(nx->operand, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* pe = dynamic_cast<const PackExpansionExpr*>(expr)) {
            auto n = std::make_unique<PackExpansionExpr>(*pe);
            n->pattern = cloneExpr(pe->pattern, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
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
            n->targetType = substituteType(cast->targetType, typeBindings, packBindings, &valBindings, owner);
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
            n->queryType = substituteType(sz->queryType, typeBindings, packBindings, &valBindings, owner);
            n->queryExpr = cloneExpr(sz->queryExpr, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* al = dynamic_cast<const AlignofExpr*>(expr)) {
            auto n = std::make_unique<AlignofExpr>(*al);
            n->queryType = substituteType(al->queryType, typeBindings, packBindings, &valBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* tt = dynamic_cast<const TypeTraitExpr*>(expr)) {
            auto n = std::make_unique<TypeTraitExpr>(*tt);
            n->lhsType = substituteType(tt->lhsType, typeBindings, packBindings, &valBindings, owner);
            if (tt->hasRhsType) {
                n->rhsType = substituteType(tt->rhsType, typeBindings, packBindings, &valBindings, owner);
            }
            if (!tt->extraArgs.empty()) {
                n->extraArgs = expandTypeList(tt->extraArgs, typeBindings, packBindings, &valBindings, owner);
            }
            return keep(std::move(n));
        }
        if (const auto* off = dynamic_cast<const OffsetofExpr*>(expr)) {
            auto n = std::make_unique<OffsetofExpr>(*off);
            n->targetType = substituteType(off->targetType, typeBindings, packBindings, &valBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
            auto n = std::make_unique<MemberExpr>(*mem);
            n->base = cloneExpr(mem->base, typeBindings, valBindings, owner, packBindings);
            n->templateArgs = expandTypeList(mem->templateArgs, typeBindings, packBindings, &valBindings, owner);
            n->hasTemplateArgs = mem->hasTemplateArgs || !n->templateArgs.empty();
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
            return expandFoldExpr(fe, typeBindings, valBindings, owner, packBindings);
        }
        if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
            if (call->templateArgs.empty() && !call->hasTemplateArgs && valBindings.contains(call->callee)) {
                const auto tit = typeBindings.find(call->callee);
                if (tit != typeBindings.end() && isSymbolicNonTypeArg(tit->second)) {
                    auto n = std::make_unique<CallExpr>(*call);
                    n->callee = tit->second.structName;
                    n->calleeExpr = cloneExpr(call->calleeExpr, typeBindings, valBindings, owner, packBindings);
                    n->args = expandExprList(call->args, typeBindings, valBindings, packBindings, owner);
                    return keep(std::move(n));
                }
            }
            if (call->args.size() <= 1 && call->templateArgs.empty() && !call->hasTemplateArgs) {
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
                        n->args = expandExprList(call->args, typeBindings, valBindings, packBindings, owner);
                        return keep(std::move(n));
                    }
                    auto castNode = std::make_unique<CastExpr>();
                    castNode->location = call->location;
                    castNode->kind = CastKind::Static;
                    castNode->targetType = tit->second;
                    if (call->args.empty()) {
                        auto zero = std::make_unique<IntLiteralExpr>();
                        zero->location = call->location;
                        zero->value = 0;
                        castNode->expr = keep(std::move(zero));
                    } else {
                        castNode->expr = cloneExpr(call->args[0], typeBindings, valBindings, owner, packBindings);
                    }
                    return keep(std::move(castNode));
                }
            }
            auto n = std::make_unique<CallExpr>(*call);
            n->calleeExpr = cloneExpr(call->calleeExpr, typeBindings, valBindings, owner, packBindings);
            n->templateArgs = expandTypeList(call->templateArgs, typeBindings, packBindings, &valBindings, owner);
            n->hasTemplateArgs = call->hasTemplateArgs || !call->templateArgs.empty();
            n->args = expandExprList(call->args, typeBindings, valBindings, packBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* dc = dynamic_cast<const DynamicCastExpr*>(expr)) {
            auto n = std::make_unique<DynamicCastExpr>(*dc);
            n->targetType = substituteType(dc->targetType, typeBindings, packBindings, &valBindings, owner);
            n->expr = cloneExpr(dc->expr, typeBindings, valBindings, owner, packBindings);
            return keep(std::move(n));
        }
        if (const auto* ti = dynamic_cast<const TypeidExpr*>(expr)) {
            auto n = std::make_unique<TypeidExpr>(*ti);
            n->queryType = substituteType(ti->queryType, typeBindings, packBindings, &valBindings, owner);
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
            n->allocType = substituteType(ne->allocType, typeBindings, packBindings, &valBindings, owner);
            n->placementAddr = cloneExpr(ne->placementAddr, typeBindings, valBindings, owner, packBindings);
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
                if (r.kind == RequiresRequirementKind::Type) {
                    r.typeReq = substituteType(r.typeReq, typeBindings, packBindings);
                } else {
                    r.expr = cloneExpr(r.expr, typeBindings, valBindings, owner, packBindings);
                }
                for (Type& rca : r.returnConceptArgs) {
                    rca = substituteType(rca, typeBindings, packBindings);
                }
            }
            return keep(std::move(n));
        }
        if (const auto* il = dynamic_cast<const InitListExpr*>(expr)) {
            auto n = std::make_unique<InitListExpr>(*il);
            n->templateArgs = expandTypeList(il->templateArgs, typeBindings, packBindings, &valBindings, owner);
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
            PackBindings lamPacks = (packBindings != nullptr) ? *packBindings : PackBindings { };
            std::vector<LambdaCapture> expandedCaps;
            for (const LambdaCapture& c : n->captures) {
                if (c.isPackExpansion && c.initExpr != nullptr && packBindings != nullptr) {
                    size_t packLen = 0;
                    if (findPackLengthInExpr(c.initExpr, *packBindings, packLen)) {
                        for (size_t k = 0; k < packLen; ++k) {
                            std::unordered_map<std::string, Type> localTypes;
                            std::unordered_map<std::string, int64_t> localVals;
                            PackBindings localPacks;
                            bindPackElement(k, packLen, typeBindings, valBindings, *packBindings, localTypes, localVals, localPacks);
                            LambdaCapture ec = c;
                            ec.isPackExpansion = false;
                            ec.name = c.name + "#" + std::to_string(k);
                            ec.initExpr = cloneExpr(c.initExpr, localTypes, localVals, owner, &localPacks);
                            lamPacks.exprParamPacks[c.name].push_back(ec.name);
                            expandedCaps.push_back(std::move(ec));
                        }
                        continue;
                    }
                }
                if (c.isPackExpansion && packBindings != nullptr) {
                    const auto it = packBindings->exprParamPacks.find(c.name);
                    if (it != packBindings->exprParamPacks.end()) {
                        for (const std::string& elemName : it->second) {
                            LambdaCapture ec = c;
                            ec.name = elemName;
                            ec.isPackExpansion = false;
                            ec.initExpr = cloneExpr(c.initExpr, typeBindings, valBindings, owner, packBindings);
                            expandedCaps.push_back(std::move(ec));
                        }
                        continue;
                    }
                }
                LambdaCapture copy = c;
                copy.initExpr = cloneExpr(c.initExpr, typeBindings, valBindings, owner, packBindings);
                expandedCaps.push_back(std::move(copy));
            }
            n->captures = std::move(expandedCaps);
            for (ParamDecl& p : n->params) {
                p.richType = substituteType(p.richType, typeBindings, packBindings);
                p.type = p.richType.toTypeKind();
            }
            if (n->hasExplicitReturnType) {
                n->returnType = substituteType(n->returnType, typeBindings, packBindings);
            }
            n->body = dynamic_cast<CompoundStmt*>(cloneStmt(lam->body, typeBindings, valBindings, owner, &lamPacks));
            n->synthesizedStructName.clear();
            return keep(std::move(n));
        }
        if (const auto* va = dynamic_cast<const BuiltinVaExpr*>(expr)) {
            auto n = std::make_unique<BuiltinVaExpr>(*va);
            n->listExpr = cloneExpr(va->listExpr, typeBindings, valBindings, owner, packBindings);
            n->secondExpr = cloneExpr(va->secondExpr, typeBindings, valBindings, owner, packBindings);
            n->targetType = substituteType(va->targetType, typeBindings, packBindings, &valBindings, owner);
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
            n->initValues = expandExprList(vd->initValues, typeBindings, valBindings, packBindings, owner);
            if (n->initDesignators.size() < n->initValues.size()) {
                n->initDesignators.resize(n->initValues.size());
            }
            if (n->richType.arrayLength == 0 && !n->initValues.empty()
                && owner != nullptr && owner->typeSystem != nullptr
                && n->richType.canonicalType.isValid()
                && owner->typeSystem->kindOf(n->richType.canonicalType) == TypeNodeKind::Array) {
                n->richType.arrayLength = n->initValues.size();
                const QualType elemQt = owner->typeSystem->nodeOf(n->richType.canonicalType.id).elementType;
                n->richType.canonicalType = owner->typeSystem->getArrayOf(elemQt, n->richType.arrayLength);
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
            for (Stmt* ls : sw->leadingStmts) {
                n->leadingStmts.push_back(cloneStmt(ls, typeBindings, valBindings, owner, packBindings));
            }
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
            auto n = std::make_unique<UsingDecl>(*ud);
            if (n->isTypeAlias) {
                n->aliasTarget = substituteType(ud->aliasTarget, typeBindings, packBindings, &valBindings, owner);
            }
            return keep(std::move(n));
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
     * @param args Concrete template argument list (may append defaulted trailing args).
     * @param typeBindings Output map for type parameter bindings.
     * @param valBindings Output map for non-type integer parameter bindings.
     * @param packBindings Output pack bindings for variadic parameter packs.
     * @param appendDefaults True to populate missing trailing parameters from defaults.
     * @param defaultResolver Callback resolving substituted default Type arguments.
     * @param valResolver Callback evaluating default value expressions.
     * @return True when argument counts and packs bind cleanly.
     */
    template <typename DefaultResolver, typename ValResolver>
    bool bindTemplateParams(
        const std::vector<TemplateParam>& params,
        std::vector<Type>& args,
        std::unordered_map<std::string, Type>& typeBindings,
        std::unordered_map<std::string, int64_t>& valBindings,
        PackBindings& packBindings,
        bool appendDefaults,
        DefaultResolver&& defaultResolver,
        ValResolver&& valResolver,
        TranslationUnit* owner = nullptr)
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
            if (!params[i].isTypeParam && params[i].defaultExpr != nullptr) {
                int64_t defVal = 0;
                if (!valResolver(params[i].defaultExpr, typeBindings, valBindings, defVal)) {
                    return false;
                }
                valBindings[params[i].name] = defVal;
                Type defT;
                defT.base = BaseTypeKind::TemplateParam;
                defT.structName = std::to_string(defVal);
                typeBindings[params[i].name] = defT;
                args.push_back(std::move(defT));
                continue;
            }
            const Type subDef = substituteType(params[i].defaultType, typeBindings, &packBindings, &valBindings, owner);
            if (subDef.structName.starts_with("__dependent_failure::")) {
                return false;
            }
            const bool needsRes = subDef.hasTemplateArgs || !subDef.templateArgs.empty() || !subDef.memberTypeName.empty();
            Type defT = defaultResolver(subDef);
            if (needsRes && (!defT.memberTypeName.empty() || defT.hasTemplateArgs)) {
                return false;
            }
            typeBindings[params[i].name] = defT;
            if (!params[i].isTypeParam) {
                valBindings[params[i].name] = parseNonTypeInt(defT);
            }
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
        // [ISO/IEC 14882:2024 §13.10.3] Honor trailing default arguments during template arity check.
        size_t requiredNonPack = 0;
        size_t totalNonPack = 0;
        bool hasPack = false;
        for (const ParamDecl& p : fn->params) {
            if (p.isPackExpansion) {
                hasPack = true;
            } else {
                ++totalNonPack;
                if (p.defaultValue == nullptr) {
                    ++requiredNonPack;
                }
            }
        }
        return hasPack ? (argCount >= requiredNonPack) : (argCount >= requiredNonPack && argCount <= totalNonPack);
    }

    /**
     * @brief Test if parameter pattern pt represents an ISO forwarding reference T&&.
     * @param pt Uninstantiated parameter Type.
     * @param typeParamNames Declared template type parameter names.
     * @return True when pt is an unconstrained rvalue reference directly naming a type parameter.
     */
    bool isForwardingReferencePattern(const Type& pt, const std::unordered_set<std::string>& typeParamNames)
    {
        return (pt.base == BaseTypeKind::TemplateParam || pt.base == BaseTypeKind::Struct)
            && pt.isReference && pt.isRvalueRef && !pt.isConst && !pt.isVolatile
            && !pt.isPointeeConst && !pt.isPointeeVolatile && pt.pointerDepth == 0
            && !pt.hasTemplateArgs && pt.templateArgs.empty()
            && typeParamNames.contains(pt.structName);
    }

    /**
     * @brief Deduce template arguments from one call argument against one parameter pattern.
     * @param pt Uninstantiated parameter Type.
     * @param argType Call-site argument Type.
     * @param isLValueArg True when call-site argument is an lvalue expression.
     * @param fnParams Declared template parameters of the enclosing function template.
     * @param typeParamNames Declared template type parameter names for forwarding reference rules.
     * @param tpNames Declared all template parameter names for pattern matching.
     * @param deducedMap Output map checked for consistent repeated deductions.
     * @param structs Optional struct table for matching nested template specialization types.
     * @param allTemplates Optional full template registry for verifying nested NTTP types.
     * @param inTemplateArgList True when matching inside a nested template argument list.
     * @return True if pattern structure matches and stays consistent with prior deductions.
     */
    bool deducePatternAgainstArgType(
        const Type& pt,
        Type argType,
        bool isLValueArg,
        const std::vector<TemplateParam>& fnParams,
        const std::unordered_set<std::string>& typeParamNames,
        const std::unordered_set<std::string>& tpNames,
        std::unordered_map<std::string, Type>& deducedMap,
        const std::unordered_map<std::string, StructDecl*>* structs,
        const std::vector<TemplateDecl*>* allTemplates,
        bool inTemplateArgList = false)
    {
        auto recordBinding = [&](const std::string& name, Type bound) -> bool {
            const auto existing = deducedMap.find(name);
            if (existing != deducedMap.end()) {
                return existing->second == bound;
            }
            deducedMap.emplace(name, std::move(bound));
            return true;
        };

        // Nested template-id parameter pattern such as Box<T> or C<T>.
        if (!pt.templateArgs.empty() || pt.hasTemplateArgs) {
            if (argType.base != BaseTypeKind::Struct || structs == nullptr) {
                return false;
            }
            if (pt.pointerDepth > argType.pointerDepth) {
                return false;
            }
            const auto sit = structs->find(argType.structName);
            if (sit == structs->end() || sit->second == nullptr) {
                return false;
            }
            const StructDecl* argSd = sit->second;
            if (argSd->templateSpecArgs.size() != pt.templateArgs.size()) {
                return false;
            }
            const std::string argBase = stripTemplateSpecializationSuffix(argSd->qualifiedName);
            const size_t sep = argBase.rfind("::");
            const std::string argLeaf = (sep == std::string::npos) ? argBase : argBase.substr(sep + 2);
            if (tpNames.contains(pt.structName)) {
                Type ttType;
                ttType.base = BaseTypeKind::Struct;
                ttType.structName = argBase;
                if (!recordBinding(pt.structName, std::move(ttType))) {
                    return false;
                }
            } else if (argBase != pt.structName && argLeaf != pt.structName) {
                return false;
            }
            const TemplateDecl* argPrimaryTmpl = nullptr;
            if (allTemplates != nullptr) {
                for (const TemplateDecl* candTd : *allTemplates) {
                    if (candTd != nullptr && candTd->templatedStruct != nullptr
                        && !candTd->isExplicitSpecialization && !candTd->isPartialSpecialization
                        && (candTd->qualifiedName == argBase || candTd->name == argBase)) {
                        argPrimaryTmpl = candTd;
                        break;
                    }
                }
            }
            for (size_t j = 0; j < pt.templateArgs.size(); ++j) {
                const Type& patArg = pt.templateArgs[j];
                if ((patArg.base == BaseTypeKind::TemplateParam || patArg.base == BaseTypeKind::Struct)
                    && patArg.templateArgs.empty() && !patArg.hasTemplateArgs) {
                    const size_t fnTpIdx = findTemplateParamIndex(fnParams, patArg.structName);
                    if (fnTpIdx < fnParams.size() && !fnParams[fnTpIdx].isTypeParam && argPrimaryTmpl != nullptr
                        && j < argPrimaryTmpl->params.size()) {
                        const TemplateParam& primParam = argPrimaryTmpl->params[j];
                        const TemplateParam& fnParam = fnParams[fnTpIdx];
                        if (primParam.isTypeParam != fnParam.isTypeParam) {
                            return false;
                        }
                        if (!fnParam.isAutoNTTP && !(primParam.nonType == fnParam.nonType)) {
                            return false;
                        }
                    }
                }
                if (!deducePatternAgainstArgType(
                        patArg,
                        argSd->templateSpecArgs[j],
                        false,
                        fnParams,
                        typeParamNames,
                        tpNames,
                        deducedMap,
                        structs,
                        allTemplates,
                        true)) {
                    return false;
                }
            }
            return true;
        }

        // [ISO/IEC 14882:2024 §13.10.3.2] Deduce non-type array bound N from T (&arr)[N].
        if (!pt.arrayLengthParam.empty() && argType.isArray() && argType.arrayLength > 0) {
            Type boundVal;
            boundVal.base = BaseTypeKind::TemplateParam;
            boundVal.structName = std::to_string(argType.arrayLength);
            if (!recordBinding(pt.arrayLengthParam, std::move(boundVal))) {
                return false;
            }
        }

        const bool allowedName = inTemplateArgList ? tpNames.contains(pt.structName) : typeParamNames.contains(pt.structName);
        if ((pt.base != BaseTypeKind::TemplateParam && pt.base != BaseTypeKind::Struct) || !allowedName) {
            return true;
        }

        // [ISO/IEC 14882:2024 §13.10.3.2] Forwarding reference T&& deduces U& for lvalue arguments.
        if (isForwardingReferencePattern(pt, typeParamNames)) {
            Type deduced = argType;
            deduced.isRvalueRef = false;
            deduced.isReference = isLValueArg;
            return recordBinding(pt.structName, std::move(deduced));
        }

        argType.isReference = false;
        argType.isRvalueRef = false;
        if (!pt.isReference && pt.pointerDepth == 0) {
            argType.isConst = false;
            argType.isVolatile = false;
        }
        if (pt.pointerDepth > 0 && argType.isArray() && argType.pointerDepth + 1 >= pt.pointerDepth) {
            argType.arrayLength = 0;
            argType.canonicalType = QualType { };
            argType.pointerDepth = static_cast<uint8_t>(argType.pointerDepth + 1 - pt.pointerDepth);
            argType.isPointeeConst = false;
            return recordBinding(pt.structName, std::move(argType));
        }
        if (!pt.isReference && pt.pointerDepth == 0 && argType.isArray()) {
            argType.arrayLength = 0;
            argType.canonicalType = QualType { };
            argType.pointerDepth = 1;
            argType.isPointeeConst = false;
            return recordBinding(pt.structName, std::move(argType));
        }
        if (pt.pointerDepth > argType.pointerDepth) {
            return false;
        }
        if (pt.pointerDepth > 0) {
            argType.pointerDepth = static_cast<uint8_t>(argType.pointerDepth - pt.pointerDepth);
            if (argType.pointerDepth == 0) {
                argType.isConst = argType.isPointeeConst && !pt.isPointeeConst;
                argType.isVolatile = argType.isPointeeVolatile && !pt.isPointeeVolatile;
                argType.isPointeeConst = false;
                argType.isPointeeVolatile = false;
            }
        }
        if (pt.isReference && (pt.isPointeeConst || pt.isConst)) {
            argType.isConst = false;
            argType.isPointeeConst = false;
        }
        return recordBinding(pt.structName, std::move(argType));
    }

    /**
     * @brief Deduce all template arguments from typed argument descriptors and optional call expressions.
     * @param td Candidate function template declaration.
     * @param explicitArgs Explicit template arguments provided at call site.
     * @param argTypes Evaluated argument types in call order.
     * @param argLValues Optional per-argument lvalue flags for forwarding references.
     * @param outTemplateArgs Output template argument vector on success.
     * @param structs Registered struct table for nested template pattern deduction.
     * @param allTemplates Optional template table for checking nested NTTP parameter types.
     * @return True when all required template parameters deduce consistently.
     */
    bool deduceFunctionTemplateFromTypes(
        const TemplateDecl* td,
        const std::vector<Type>& explicitArgs,
        const std::vector<Type>& argTypes,
        const std::vector<bool>& argLValues,
        std::vector<Type>& outTemplateArgs,
        const std::unordered_map<std::string, StructDecl*>* structs,
        const std::vector<TemplateDecl*>* allTemplates = nullptr)
    {
        if (td == nullptr || td->templatedFunction == nullptr) {
            return false;
        }
        const FunctionDecl* fn = td->templatedFunction;
        const bool hasTPack = !td->params.empty() && td->params.back().isParameterPack;
        std::unordered_set<std::string> tpNames;
        std::unordered_set<std::string> typeParamNames;
        for (const TemplateParam& tp : td->params) {
            tpNames.insert(tp.name);
            if (tp.isTypeParam) {
                typeParamNames.insert(tp.name);
            }
        }

        if (!hasTPack) {
            if (td->params.size() < explicitArgs.size() || argTypes.size() > fn->params.size()) {
                return false;
            }
            for (size_t k = argTypes.size(); k < fn->params.size(); ++k) {
                if (fn->params[k].defaultValue == nullptr) {
                    return false;
                }
            }
            if (td->params.size() == explicitArgs.size()) {
                outTemplateArgs = explicitArgs;
                return true;
            }
            std::unordered_map<std::string, Type> deducedMap;
            for (size_t i = 0; i < explicitArgs.size(); ++i) {
                deducedMap.emplace(td->params[i].name, explicitArgs[i]);
            }
            for (size_t k = 0; k < argTypes.size(); ++k) {
                const bool isLVal = (k < argLValues.size()) ? argLValues[k] : false;
                if (!deducePatternAgainstArgType(
                        fn->params[k].richType,
                        argTypes[k],
                        isLVal,
                        td->params,
                        typeParamNames,
                        tpNames,
                        deducedMap,
                        structs,
                        allTemplates)) {
                    return false;
                }
            }
            outTemplateArgs.clear();
            outTemplateArgs.reserve(td->params.size());
            for (const TemplateParam& tp : td->params) {
                const auto dit = deducedMap.find(tp.name);
                if (dit == deducedMap.end()) {
                    if (tp.hasDefault) {
                        continue;
                    }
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
            if (argTypes.size() > fn->params.size() || explicitArgs.size() < fixedT) {
                return false;
            }
            for (size_t k = argTypes.size(); k < fn->params.size(); ++k) {
                if (fn->params[k].defaultValue == nullptr) {
                    return false;
                }
            }
            outTemplateArgs = explicitArgs;
            return true;
        }
        if (argTypes.size() < fnPackIdx) {
            return false;
        }

        std::unordered_map<std::string, Type> deducedMap;
        std::unordered_set<std::string> fixedNames;
        std::unordered_set<std::string> fixedTypeNames;
        for (size_t i = 0; i < fixedT; ++i) {
            fixedNames.insert(td->params[i].name);
            if (td->params[i].isTypeParam) {
                fixedTypeNames.insert(td->params[i].name);
            }
        }
        const size_t boundExplicitFixed = std::min(explicitArgs.size(), fixedT);
        for (size_t i = 0; i < boundExplicitFixed; ++i) {
            deducedMap.emplace(td->params[i].name, explicitArgs[i]);
        }
        for (size_t k = 0; k < fnPackIdx; ++k) {
            const bool isLVal = (k < argLValues.size()) ? argLValues[k] : false;
            if (!deducePatternAgainstArgType(
                    fn->params[k].richType,
                    argTypes[k],
                    isLVal,
                    td->params,
                    fixedTypeNames,
                    fixedNames,
                    deducedMap,
                    structs,
                    allTemplates)) {
                return false;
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
        const size_t packArgCount = argTypes.size() - fnPackIdx;
        if (explicitPackCount > packArgCount) {
            return false;
        }
        for (size_t i = fixedT; i < explicitArgs.size(); ++i) {
            outTemplateArgs.push_back(explicitArgs[i]);
        }
        const Type& packParamType = fn->params[fnPackIdx].richType;
        const std::string packParamName = td->params.back().name;
        std::unordered_set<std::string> packOnlyNames { packParamName };
        for (size_t k = explicitPackCount; k < packArgCount; ++k) {
            std::unordered_map<std::string, Type> elemMap;
            const bool isLVal = ((fnPackIdx + k) < argLValues.size()) ? argLValues[fnPackIdx + k] : false;
            if (!deducePatternAgainstArgType(
                    packParamType,
                    argTypes[fnPackIdx + k],
                    isLVal,
                    td->params,
                    packOnlyNames,
                    packOnlyNames,
                    elemMap,
                    structs,
                    allTemplates)) {
                return false;
            }
            const auto eit = elemMap.find(packParamName);
            outTemplateArgs.push_back(eit != elemMap.end() ? eit->second : argTypes[fnPackIdx + k]);
        }
        return true;
    }

    /**
     * @brief Deduce all template arguments for a candidate function template call.
     * @param td Candidate template declaration.
     * @param explicitArgs Explicit template arguments provided at the call site.
     * @param callArgs Call-site expression arguments.
     * @param outTemplateArgs Output template argument list on deduction success.
     * @param structs Registered struct table for nested template matching.
     * @param allTemplates Optional template table for checking nested NTTP parameter types.
     * @return True when deduction succeeds.
     */
    bool deduceFunctionTemplateArgs(
        const TemplateDecl* td,
        const std::vector<Type>& explicitArgs,
        const std::vector<Expr*>& callArgs,
        std::vector<Type>& outTemplateArgs,
        const std::unordered_map<std::string, StructDecl*>* structs = nullptr,
        const std::vector<TemplateDecl*>* allTemplates = nullptr)
    {
        std::vector<Type> argTypes;
        std::vector<bool> argLVals;
        argTypes.reserve(callArgs.size());
        argLVals.reserve(callArgs.size());
        for (const Expr* e : callArgs) {
            argTypes.push_back(e != nullptr ? e->richType : Type { });
            argLVals.push_back(e != nullptr && (e->isLValue || (e->richType.isReference && !e->richType.isRvalueRef)));
        }
        return deduceFunctionTemplateFromTypes(
            td, explicitArgs, argTypes, argLVals, outTemplateArgs, structs, allTemplates);
    }

    /**
     * @brief Synthesize unique placeholder parameter types for template A and check if template B deduces them.
     * @param srcTemplate Template supplying synthesized argument types.
     * @param targetTemplate Template attempting deduction from synthesized parameters.
     * @param structs Registered struct table.
     * @return True when targetTemplate is at least as general as srcTemplate on src parameters.
     */
    bool canDeduceTemplateFromTemplate(
        const TemplateDecl* srcTemplate,
        const TemplateDecl* targetTemplate,
        const std::unordered_map<std::string, StructDecl*>* structs)
    {
        if (srcTemplate == nullptr || targetTemplate == nullptr
            || srcTemplate->templatedFunction == nullptr || targetTemplate->templatedFunction == nullptr) {
            return false;
        }
        std::unordered_map<std::string, Type> synthBindings;
        PackBindings synthPacks;
        for (size_t i = 0; i < srcTemplate->params.size(); ++i) {
            Type uniq;
            uniq.base = BaseTypeKind::Struct;
            uniq.structName = "__po_synth_t_" + std::to_string(i);
            if (srcTemplate->params[i].isParameterPack) {
                synthPacks.typePacks[srcTemplate->params[i].name] = { uniq };
            } else {
                synthBindings[srcTemplate->params[i].name] = uniq;
            }
        }
        std::vector<Type> synthArgTypes;
        std::vector<bool> synthLVals;
        for (const ParamDecl& p : srcTemplate->templatedFunction->params) {
            Type st = substituteType(p.richType, synthBindings, &synthPacks);
            const bool isLVal = st.isReference && !st.isRvalueRef;
            synthArgTypes.push_back(std::move(st));
            synthLVals.push_back(isLVal);
        }
        std::vector<Type> dummyOut;
        return deduceFunctionTemplateFromTypes(targetTemplate, { }, synthArgTypes, synthLVals, dummyOut, structs);
    }

    /**
     * @brief Determine if function template lhs is strictly more specialized than rhs per ISO C++23 §13.7.7.2.
     * @param lhs Left candidate function template.
     * @param rhs Right candidate function template.
     * @param structs Registered struct table.
     * @return True when lhs parameters match rhs only in reverse (lhs strictly more specialized).
     */
    bool isMoreSpecializedFunctionTemplate(
        const TemplateDecl* lhs,
        const TemplateDecl* rhs,
        const std::unordered_map<std::string, StructDecl*>* structs)
    {
        const bool rhsFromLhs = canDeduceTemplateFromTemplate(lhs, rhs, structs);
        const bool lhsFromRhs = canDeduceTemplateFromTemplate(rhs, lhs, structs);
        return rhsFromLhs && !lhsFromRhs;
    }

    /**
     * @brief Check if class template partial specialization lhs is strictly more specialized than rhs.
     * @param lhs First candidate partial specialization.
     * @param rhs Second candidate partial specialization.
     * @param structs Registered struct table.
     * @return True when rhs matches synthesized lhs specialization args while lhs rejects rhs args.
     */
    bool isMoreSpecializedPartialSpec(
        const TemplateDecl* lhs,
        const TemplateDecl* rhs,
        const std::unordered_map<std::string, StructDecl*>* structs)
    {
        if (lhs == nullptr || rhs == nullptr || lhs->specializationArgs.size() != rhs->specializationArgs.size()) {
            return false;
        }
        auto matchesOther = [&](const TemplateDecl* src, const TemplateDecl* dst) -> bool {
            std::unordered_map<std::string, Type> synthMap;
            PackBindings synthPacks;
            for (size_t i = 0; i < src->params.size(); ++i) {
                Type u;
                u.base = BaseTypeKind::Struct;
                u.structName = "__po_spec_" + std::to_string(i);
                if (src->params[i].isParameterPack) {
                    synthPacks.typePacks[src->params[i].name] = { u };
                } else {
                    synthMap[src->params[i].name] = u;
                }
            }
            std::unordered_map<std::string, Type> dstBinds;
            for (size_t i = 0; i < src->specializationArgs.size(); ++i) {
                const Type concreteArg = substituteType(src->specializationArgs[i], synthMap, &synthPacks);
                if (!matchPatternType(dst->specializationArgs[i], concreteArg, dst->params, dstBinds, structs)) {
                    return false;
                }
            }
            return true;
        };
        return matchesOther(lhs, rhs) && !matchesOther(rhs, lhs);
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
        ResolveFn&& resolveFn,
        const std::unordered_map<std::string, int64_t>* valBindings = nullptr)
    {
        outParams.clear();
        outTypes.clear();
        auto adjustArrayParam = [](Type& t) {
            // [ISO/IEC 14882:2024 §9.3.4.6] Adjust non-reference array parameter T[N] (including va_list) to pointer T*.
            if (!t.isReference && t.isArray()) {
                t.arrayLength = 0;
                t.arrayLengthParam.clear();
                t.arrayLengthExpr = nullptr;
                ++t.pointerDepth;
                t.canonicalType = QualType { };
            }
        };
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
                        cp.richType = resolveFn(substituteType(p.richType, localTypes, &packBindings, valBindings));
                        adjustArrayParam(cp.richType);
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
            cp.richType = resolveFn(substituteType(p.richType, typeBindings, &packBindings, valBindings));
            adjustArrayParam(cp.richType);
            cp.type = cp.richType.toTypeKind();
            outTypes.push_back(cp.richType);
            outParams.push_back(std::move(cp));
        }
    }

    /**
     * @brief Check if an analyzed expression subtree uses only noexcept operations.
     * @param expr Analyzed candidate expression in a compound requirement.
     * @return True when expr cannot throw an exception.
     */
    bool isExprNoexcept(const Expr* expr)
    {
        if (expr == nullptr) {
            return true;
        }
        if (dynamic_cast<const IntLiteralExpr*>(expr) != nullptr
            || dynamic_cast<const FloatLiteralExpr*>(expr) != nullptr
            || dynamic_cast<const BoolLiteralExpr*>(expr) != nullptr
            || dynamic_cast<const NullLiteralExpr*>(expr) != nullptr
            || dynamic_cast<const StringLiteralExpr*>(expr) != nullptr
            || dynamic_cast<const DeclRefExpr*>(expr) != nullptr
            || dynamic_cast<const QualifiedRefExpr*>(expr) != nullptr
            || dynamic_cast<const ThisExpr*>(expr) != nullptr
            || dynamic_cast<const SizeofExpr*>(expr) != nullptr
            || dynamic_cast<const AlignofExpr*>(expr) != nullptr
            || dynamic_cast<const TypeTraitExpr*>(expr) != nullptr
            || dynamic_cast<const OffsetofExpr*>(expr) != nullptr
            || dynamic_cast<const RequiresExpr*>(expr) != nullptr) {
            return true;
        }
        if (dynamic_cast<const ThrowExpr*>(expr) != nullptr) {
            return false;
        }
        if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
            if (call->resolvedDecl == nullptr || !call->resolvedDecl->isNoexcept) {
                return false;
            }
            for (const Expr* a : call->args) {
                if (!isExprNoexcept(a)) {
                    return false;
                }
            }
            return true;
        }
        if (const auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
            if (un->resolvedDecl != nullptr && !un->resolvedDecl->isNoexcept) {
                return false;
            }
            return isExprNoexcept(un->operand);
        }
        if (const auto* inc = dynamic_cast<const IncDecExpr*>(expr)) {
            if (inc->resolvedDecl != nullptr && !inc->resolvedDecl->isNoexcept) {
                return false;
            }
            return isExprNoexcept(inc->operand);
        }
        if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
            if (bin->resolvedDecl != nullptr && !bin->resolvedDecl->isNoexcept) {
                return false;
            }
            return isExprNoexcept(bin->lhs) && isExprNoexcept(bin->rhs);
        }
        if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
            return isExprNoexcept(tern->condition) && isExprNoexcept(tern->thenExpr) && isExprNoexcept(tern->elseExpr);
        }
        if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
            return isExprNoexcept(cast->expr);
        }
        if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
            return isExprNoexcept(mem->base);
        }
        if (const auto* sub = dynamic_cast<const SubscriptExpr*>(expr)) {
            return isExprNoexcept(sub->base) && isExprNoexcept(sub->index);
        }
        return true;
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
        if (const auto* tt = dynamic_cast<const TypeTraitExpr*>(expr)) {
            const bool lhsDep = tt->lhsType.base == BaseTypeKind::TemplateParam
                || tparams.contains(tt->lhsType.structName)
                || tt->lhsType.hasTemplateArgs;
            const bool rhsDep = tt->hasRhsType
                && (tt->rhsType.base == BaseTypeKind::TemplateParam
                    || tparams.contains(tt->rhsType.structName)
                    || tt->rhsType.hasTemplateArgs);
            bool extraDep = false;
            for (const Type& extra : tt->extraArgs) {
                if (extra.base == BaseTypeKind::TemplateParam || tparams.contains(extra.structName)
                    || extra.hasTemplateArgs || extra.isPackExpansion) {
                    extraDep = true;
                    break;
                }
            }
            return lhsDep || rhsDep || extraDep;
        }
        if (const auto* off = dynamic_cast<const OffsetofExpr*>(expr)) {
            return off->targetType.base == BaseTypeKind::TemplateParam || tparams.contains(off->targetType.structName);
        }
        if (dynamic_cast<const PackExpansionExpr*>(expr) != nullptr
            || dynamic_cast<const FoldExpr*>(expr) != nullptr) {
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

} // namespace

bool Sema::isClassTemplateName(const std::string& name, const std::vector<std::string>& scopeNamespaces) const
{
    if (name.empty()) {
        return false;
    }
    auto checkDepth = [&](auto& self, const std::string& targetName, int depth) -> bool {
        if (targetName.empty() || depth > 8) {
            return false;
        }
        std::vector<std::string> candidates;
        std::string sgResolved;
        if (scopeGraph_.resolveTypeName(targetName, scopeNamespaces, blockUsings_, sgResolved) && !sgResolved.empty()) {
            candidates.push_back(sgResolved);
        }
        for (size_t n = scopeNamespaces.size(); n > 0; --n) {
            std::string p;
            for (size_t i = 0; i < n; ++i) {
                p.append(scopeNamespaces[i]);
                p.append("::");
            }
            candidates.push_back(p + targetName);
        }
        candidates.push_back(targetName);
        for (const std::string& cand : candidates) {
            for (const TemplateDecl* td : templates_) {
                if (td == nullptr || td->isPartialSpecialization || td->isExplicitSpecialization) {
                    continue;
                }
                if (td->qualifiedName != cand && td->name != cand) {
                    continue;
                }
                if (td->templatedStruct != nullptr) {
                    return true;
                }
                // [ISO/IEC 14882:2024 §13.7.2.3] Support alias CTAD (P1814R0).
                if (td->templatedAlias != nullptr
                    && td->templatedAlias->targetType.base == BaseTypeKind::Struct
                    && !td->templatedAlias->targetType.structName.empty()
                    && self(self, td->templatedAlias->targetType.structName, depth + 1)) {
                    return true;
                }
            }
        }
        return false;
    };
    return checkDepth(checkDepth, name, 0);
}

bool Sema::instantiateVarTemplate(QualifiedRefExpr* qref, const std::string& fullName)
{
    if (qref == nullptr || (!qref->hasTemplateArgs && qref->templateArgs.empty())) {
        return false;
    }
    std::vector<Type> resolvedArgs = qref->templateArgs;
    for (Type& a : resolvedArgs) {
        if (a.base != BaseTypeKind::TemplateParam || a.nonTypeExpr != nullptr) {
            a = resolveType(a, activeNamespaces_);
        }
    }
    std::vector<std::string> varCandidates;
    {
        std::string sgVal;
        if (scopeGraph_.resolveValueOrConstantName(fullName, activeNamespaces_, blockUsings_, sgVal) && !sgVal.empty()) {
            varCandidates.push_back(sgVal);
        }
        std::string sgTyp;
        if (scopeGraph_.resolveTypeName(fullName, activeNamespaces_, blockUsings_, sgTyp) && !sgTyp.empty()
            && std::find(varCandidates.begin(), varCandidates.end(), sgTyp) == varCandidates.end()) {
            varCandidates.push_back(sgTyp);
        }
    }
    if (std::find(varCandidates.begin(), varCandidates.end(), fullName) == varCandidates.end()) {
        varCandidates.push_back(fullName);
    }
    TemplateDecl* matchedVarTmpl = nullptr;
    for (const std::string& vcand : varCandidates) {
        for (TemplateDecl* td : templates_) {
            if (td->templatedVar != nullptr && !td->isExplicitSpecialization && !td->isPartialSpecialization
                && (td->qualifiedName == vcand || td->name == vcand)) {
                const bool isVariadic = !td->params.empty() && td->params.back().isParameterPack;
                size_t required = td->params.size();
                while (required > 0 && td->params[required - 1].hasDefault && !td->params[required - 1].isParameterPack) {
                    --required;
                }
                const bool arityOk = isVariadic ? (resolvedArgs.size() >= td->params.size() - 1)
                                                : (resolvedArgs.size() >= required && resolvedArgs.size() <= td->params.size());
                if (arityOk) {
                    matchedVarTmpl = td;
                    break;
                }
            }
        }
        if (matchedVarTmpl != nullptr) {
            break;
        }
    }
    if (matchedVarTmpl == nullptr) {
        return false;
    }

    // Pad trailing default template arguments for canonical specialization lookup and cache key.
    while (resolvedArgs.size() < matchedVarTmpl->params.size()
        && matchedVarTmpl->params[resolvedArgs.size()].hasDefault
        && !matchedVarTmpl->params[resolvedArgs.size()].isParameterPack) {
        const TemplateParam& dp = matchedVarTmpl->params[resolvedArgs.size()];
        if (dp.isTypeParam) {
            resolvedArgs.push_back(resolveType(dp.defaultType, matchedVarTmpl->scopeNamespaces));
        } else if (dp.defaultExpr != nullptr) {
            int64_t dv = 0;
            if (evalConstExpr(dp.defaultExpr, dv)) {
                Type nt { };
                nt.base = BaseTypeKind::TemplateParam;
                nt.structName = std::to_string(dv);
                resolvedArgs.push_back(std::move(nt));
            } else {
                break;
            }
        } else {
            break;
        }
    }

    // [ISO/IEC 14882:2024 §13.7.6] Select matching explicit or partial variable template specialization.
    TemplateDecl* chosenVarTmpl = matchedVarTmpl;
    std::unordered_map<std::string, Type> specTypeBindings;
    bool usedSpecBindings = false;
    for (TemplateDecl* td : templates_) {
        if (td->templatedVar == nullptr || !td->isExplicitSpecialization
            || td->qualifiedName != matchedVarTmpl->qualifiedName) {
            continue;
        }
        if (td->specializationArgs.size() != resolvedArgs.size()) {
            continue;
        }
        bool allMatch = true;
        for (size_t i = 0; i < resolvedArgs.size(); ++i) {
            const Type specResolved = resolveType(td->specializationArgs[i], td->scopeNamespaces);
            if (!sameTemplateArgOrValue(specResolved, resolvedArgs[i])) {
                allMatch = false;
                break;
            }
        }
        if (allMatch) {
            chosenVarTmpl = td;
            usedSpecBindings = true;
            break;
        }
    }
    if (!usedSpecBindings) {
        for (TemplateDecl* td : templates_) {
            if (td->templatedVar == nullptr || !td->isPartialSpecialization
                || td->qualifiedName != matchedVarTmpl->qualifiedName) {
                continue;
            }
            if (td->specializationArgs.size() != resolvedArgs.size()) {
                continue;
            }
            std::unordered_map<std::string, Type> localBind;
            bool allMatch = true;
            for (size_t i = 0; i < resolvedArgs.size(); ++i) {
                const Type patT = resolveType(td->specializationArgs[i], td->scopeNamespaces);
                if (!matchPatternType(patT, resolvedArgs[i], td->params, localBind, &structs_, tu_ != nullptr ? tu_->typeSystem : nullptr)) {
                    allMatch = false;
                    break;
                }
            }
            if (allMatch) {
                chosenVarTmpl = td;
                specTypeBindings = std::move(localBind);
                usedSpecBindings = true;
                break;
            }
        }
    }

    std::string instKey = matchedVarTmpl->qualifiedName + "<";
    for (size_t i = 0; i < resolvedArgs.size(); ++i) {
        if (i > 0) {
            instKey.push_back(',');
        }
        instKey.append(formatTypeKey(resolvedArgs[i]));
    }
    instKey.push_back('>');

    if (!constants_.contains(instKey)) {
        std::unordered_map<std::string, Type> typeBindings = std::move(specTypeBindings);
        std::unordered_map<std::string, int64_t> valBindings;
        PackBindings packBindings;
        if (!usedSpecBindings) {
            auto valEval = [&](Expr* defExpr, const std::unordered_map<std::string, Type>&, const std::unordered_map<std::string, int64_t>& vals, int64_t& outV) -> bool {
                return evalConstExpr(defExpr, outV, &vals);
            };
            bindTemplateParams(
                chosenVarTmpl->params,
                resolvedArgs,
                typeBindings,
                valBindings,
                packBindings,
                true,
                [&](const Type& defT) { return resolveType(defT, chosenVarTmpl->scopeNamespaces); },
                valEval,
                tu_);
        } else {
            for (const TemplateParam& tp : chosenVarTmpl->params) {
                if (!tp.isTypeParam) {
                    if (const auto it = typeBindings.find(tp.name); it != typeBindings.end()) {
                        int64_t v = 0;
                        if (tryParseNonTypeInt(it->second.structName, v)) {
                            valBindings[tp.name] = v;
                        }
                    }
                }
            }
        }
        Expr* clonedInit = cloneExpr(
            chosenVarTmpl->templatedVar->initializer,
            typeBindings,
            valBindings,
            tu_,
            &packBindings);
        const auto savedNs = activeNamespaces_;
        activeNamespaces_ = chosenVarTmpl->scopeNamespaces;
        if (clonedInit != nullptr && analyzeExpr(clonedInit)) {
            int64_t val = 0;
            if (evalConstExpr(clonedInit, val)) {
                constants_[instKey] = val;
            }
        }
        activeNamespaces_ = savedNs;
    }
    qref->resolvedQualifiedName = instKey;
    qref->richType = resolveType(chosenVarTmpl->templatedVar->type, chosenVarTmpl->scopeNamespaces);
    qref->inferredType = qref->richType.toTypeKind();
    const auto cvIt = constants_.find(instKey);
    if (cvIt != constants_.end()) {
        qref->hasConstValue = true;
        qref->constValue = cvIt->second;
    }
    return true;
}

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

Expr* Sema::cloneSubstitutedExpr(
    const Expr* expr,
    const std::unordered_map<std::string, Type>& typeBindings,
    const std::unordered_map<std::string, int64_t>& valBindings)
{
    return cloneExpr(expr, typeBindings, valBindings, tu_);
}

std::string Sema::instantiateStructTemplate(
    const std::string& tmplName,
    const std::vector<Type>& rawArgs,
    const std::vector<std::string>& scopeNamespaces)
{
    if (templateInstantiationDepth_ >= TranslationLimits::kMaxTemplateInstantiationDepth) {
        // [ISO/IEC 14882:2024 Annex B] Enforce maximum recursive class template instantiation depth.
        diagnostics_.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "translation limit exceeded: template instantiation depth");
        return "";
    }
    struct InstDepthGuard {
        uint32_t& depth;
        explicit InstDepthGuard(uint32_t& d)
            : depth(d)
        {
            ++depth;
        }
        ~InstDepthGuard()
        {
            --depth;
        }
    } instDepthGuard(templateInstantiationDepth_);
    std::vector<Type> args = rawArgs;
    for (Type& a : args) {
        if (a.nonTypeExpr != nullptr || a.base != BaseTypeKind::TemplateParam) {
            a = resolveType(a, scopeNamespaces);
        } else if (!a.structName.empty()) {
            int64_t cval = 0;
            if (lookupConstant(a.structName, cval)) {
                a.structName = std::to_string(cval);
            }
        }
    }

    // Resolve template base name across enclosing namespaces.
    std::vector<std::string> nameCandidates;
    {
        std::string sgFn;
        if (scopeGraph_.resolveValueOrConstantName(tmplName, scopeNamespaces, blockUsings_, sgFn) && !sgFn.empty()) {
            nameCandidates.push_back(sgFn);
        }
        std::string sgTy;
        if (scopeGraph_.resolveTypeName(tmplName, scopeNamespaces, blockUsings_, sgTy) && !sgTy.empty()
            && std::find(nameCandidates.begin(), nameCandidates.end(), sgTy) == nameCandidates.end()) {
            nameCandidates.push_back(sgTy);
        }
    }
    for (size_t n = scopeNamespaces.size(); n > 0; --n) {
        std::string p;
        if (scopeNamespaces[n - 1].find("::") != std::string::npos) {
            p = scopeNamespaces[n - 1];
            p.append("::");
        } else {
            for (size_t i = 0; i < n; ++i) {
                p.append(scopeNamespaces[i]);
                p.append("::");
            }
        }
        nameCandidates.push_back(p + tmplName);
    }
    nameCandidates.push_back(tmplName);
    {
        std::string sgType;
        if (scopeGraph_.resolveTypeName(tmplName, scopeNamespaces, blockUsings_, sgType) && !sgType.empty()
            && std::find(nameCandidates.begin(), nameCandidates.end(), sgType) == nameCandidates.end()) {
            nameCandidates.insert(nameCandidates.begin(), sgType);
        }
        std::string sgVal;
        if (scopeGraph_.resolveValueOrConstantName(tmplName, scopeNamespaces, blockUsings_, sgVal) && !sgVal.empty()
            && std::find(nameCandidates.begin(), nameCandidates.end(), sgVal) == nameCandidates.end()) {
            nameCandidates.insert(nameCandidates.begin(), sgVal);
        }
    }

    // [ISO/IEC 14882:2024 §13.7.6] Pad default template arguments from primary template before specialization lookup.
    TemplateDecl* primaryTd = nullptr;
    {
        TemplateDecl* primaryFwd = nullptr;
        for (const std::string& cand : nameCandidates) {
            for (TemplateDecl* td : templates_) {
                if ((td->templatedStruct == nullptr && td->templatedAlias == nullptr)
                    || (td->qualifiedName != cand && td->name != cand)
                    || td->isExplicitSpecialization || td->isPartialSpecialization) {
                    continue;
                }
                if (td->templatedStruct != nullptr && td->templatedStruct->isForwardDecl) {
                    if (primaryFwd == nullptr) {
                        primaryFwd = td;
                    }
                    continue;
                }
                primaryTd = td;
                break;
            }
            if (primaryTd != nullptr) {
                break;
            }
        }
        if (primaryTd == nullptr) {
            primaryTd = primaryFwd;
        }
        if (primaryTd != nullptr && args.size() < primaryTd->params.size()
            && !primaryTd->params[args.size()].isParameterPack && primaryTd->params[args.size()].hasDefault) {
            SFINAEGuard sfinae(diagnostics_);
            std::unordered_map<std::string, Type> padTypes;
            std::unordered_map<std::string, int64_t> padVals;
            PackBindings padPacks;
            std::vector<Type> paddedArgs = args;
            auto valEval = [&](Expr* defExpr, const std::unordered_map<std::string, Type>&, const std::unordered_map<std::string, int64_t>& vals, int64_t& outV) -> bool {
                return evalConstExpr(defExpr, outV, &vals);
            };
            if (bindTemplateParams(
                    primaryTd->params,
                    paddedArgs,
                    padTypes,
                    padVals,
                    padPacks,
                    true,
                    [&](const Type& defT) { return resolveType(defT, primaryTd->scopeNamespaces); },
                    valEval,
                    tu_)
                && paddedArgs.size() > args.size()) {
                args = std::move(paddedArgs);
            }
        }
    }

    // [ISO/IEC 14882:2024 §13.7.6.1] Pad omitted trailing arguments in specializations with primary defaults.
    auto padSpecArgs = [&](const std::vector<Type>& rawSpecArgs) -> std::vector<Type> {
        std::vector<Type> out = rawSpecArgs;
        if (primaryTd == nullptr || out.size() >= args.size()) {
            return out;
        }
        while (out.size() < args.size() && out.size() < primaryTd->params.size()) {
            const TemplateParam& pp = primaryTd->params[out.size()];
            if (pp.isParameterPack || !pp.hasDefault) {
                break;
            }
            if (pp.isTypeParam) {
                std::unordered_map<std::string, Type> localBind;
                for (size_t bi = 0; bi < out.size(); ++bi) {
                    localBind[primaryTd->params[bi].name] = out[bi];
                }
                const Type subDef = substituteType(pp.defaultType, localBind, nullptr, nullptr, tu_);
                out.push_back(resolveType(subDef, primaryTd->scopeNamespaces));
            } else {
                int64_t val = 0;
                if (pp.defaultExpr != nullptr && evalConstExpr(pp.defaultExpr, val)) {
                    Type valT;
                    valT.base = BaseTypeKind::TemplateParam;
                    valT.structName = std::to_string(val);
                    out.push_back(std::move(valT));
                } else {
                    out.push_back(pp.defaultType);
                }
            }
        }
        return out;
    };

    TemplateDecl* chosen = nullptr;
    std::unordered_map<std::string, Type> typeBindings;
    std::unordered_map<std::string, int64_t> valBindings;
    PackBindings packBindings;

    // 1. Try explicit specialization first, preferring complete definitions over forward declarations.
    TemplateDecl* chosenForward = nullptr;
    for (const std::string& cand : nameCandidates) {
        for (TemplateDecl* td : templates_) {
            if ((td->templatedStruct == nullptr && td->templatedAlias == nullptr)
                || (td->qualifiedName != cand && td->name != cand) || !td->isExplicitSpecialization) {
                continue;
            }
            const std::vector<Type> specArgs = padSpecArgs(td->specializationArgs);
            if (specArgs.size() == args.size()) {
                bool match = true;
                for (size_t i = 0; i < args.size(); ++i) {
                    const Type specResolved = resolveType(specArgs[i], td->scopeNamespaces);
                    if (!sameTemplateArgOrValue(specResolved, args[i])) {
                        match = false;
                        break;
                    }
                }
                if (match) {
                    if (td->templatedStruct != nullptr && td->templatedStruct->isForwardDecl) {
                        if (chosenForward == nullptr) {
                            chosenForward = td;
                        }
                        continue;
                    }
                    chosen = td;
                    break;
                }
            }
        }
        if (chosen != nullptr) {
            break;
        }
    }

    // 2. Collect all matching partial specializations and select the most specialized via ISO §13.7.6.2.
    if (chosen == nullptr) {
        struct PartialCand {
            TemplateDecl* td { nullptr };
            std::unordered_map<std::string, Type> types;
            std::unordered_map<std::string, int64_t> vals;
            PackBindings packs;
        };
        std::vector<PartialCand> partialCands;
        for (const std::string& cand : nameCandidates) {
            for (TemplateDecl* td : templates_) {
                if (td->templatedStruct == nullptr || (td->qualifiedName != cand && td->name != cand)
                    || !td->isPartialSpecialization || td->specializationArgs.empty()
                    || td->templatedStruct->isForwardDecl) {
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
                        if (!matchPatternType(td->specializationArgs[i], args[i], td->params, localBindings, &structs_, tu_ != nullptr ? tu_->typeSystem : nullptr)) {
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
                        if (!matchPatternType(pat, args[i], td->params, elemBind, &structs_, tu_ != nullptr ? tu_->typeSystem : nullptr)) {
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
                    if (td->requiresClause != nullptr) {
                        SFINAEGuard sfinae(diagnostics_);
                        if (!satisfiesConstraint(td->requiresClause, localBindings, { })) {
                            continue;
                        }
                    }
                    partialCands.push_back(PartialCand { td, std::move(localBindings), { }, std::move(localPacks) });
                    continue;
                }
                const std::vector<Type> specArgs = padSpecArgs(td->specializationArgs);
                if (specArgs.size() != args.size()) {
                    continue;
                }
                std::unordered_map<std::string, Type> localBindings;
                std::unordered_map<std::string, int64_t> localVals;
                bool match = true;
                for (size_t i = 0; i < args.size(); ++i) {
                    if (!matchPatternType(specArgs[i], args[i], td->params, localBindings, &structs_, tu_ != nullptr ? tu_->typeSystem : nullptr)) {
                        match = false;
                        break;
                    }
                }
                if (!match) {
                    continue;
                }
                for (const TemplateParam& tp : td->params) {
                    if (!tp.isTypeParam) {
                        if (const auto lit = localBindings.find(tp.name); lit != localBindings.end()) {
                            localVals[tp.name] = parseNonTypeInt(lit->second);
                        }
                    }
                }
                if (td->requiresClause != nullptr) {
                    SFINAEGuard sfinae(diagnostics_);
                    if (!satisfiesConstraint(td->requiresClause, localBindings, localVals)) {
                        continue;
                    }
                }
                partialCands.push_back(PartialCand { td, std::move(localBindings), std::move(localVals), { } });
            }
            if (!partialCands.empty()) {
                break;
            }
        }
        if (partialCands.size() == 1) {
            chosen = partialCands[0].td;
            typeBindings = std::move(partialCands[0].types);
            valBindings = std::move(partialCands[0].vals);
            packBindings = std::move(partialCands[0].packs);
        } else if (partialCands.size() > 1) {
            size_t winnerIdx = partialCands.size();
            for (size_t i = 0; i < partialCands.size(); ++i) {
                bool beatsAll = true;
                for (size_t j = 0; j < partialCands.size(); ++j) {
                    if (i == j) {
                        continue;
                    }
                    const bool iMore = isMoreSpecializedPartialSpec(partialCands[i].td, partialCands[j].td, &structs_);
                    const bool jMore = isMoreSpecializedPartialSpec(partialCands[j].td, partialCands[i].td, &structs_);
                    if (iMore && !jMore) {
                        continue;
                    }
                    if (!iMore && !jMore) {
                        const bool iSub = subsumesConstraint(partialCands[i].td->requiresClause, partialCands[j].td->requiresClause);
                        const bool jSub = subsumesConstraint(partialCands[j].td->requiresClause, partialCands[i].td->requiresClause);
                        if (iSub && !jSub) {
                            continue;
                        }
                    }
                    beatsAll = false;
                    break;
                }
                if (beatsAll) {
                    winnerIdx = i;
                    break;
                }
            }
            if (winnerIdx == partialCands.size()) {
                diagnostics_.emitError(DiagnosticId::AmbiguousOverload, partialCands[0].td->location, tmplName);
                return "";
            }
            chosen = partialCands[winnerIdx].td;
            typeBindings = std::move(partialCands[winnerIdx].types);
            valBindings = std::move(partialCands[winnerIdx].vals);
            packBindings = std::move(partialCands[winnerIdx].packs);
        }
    }

    // 3. Fall back to primary template, preferring complete definitions over forward declarations.
    if (chosen == nullptr) {
        auto valEval = [&](Expr* defExpr, const std::unordered_map<std::string, Type>&, const std::unordered_map<std::string, int64_t>& vals, int64_t& outV) -> bool {
            return evalConstExpr(defExpr, outV, &vals);
        };
        std::vector<Type> fwdArgs;
        std::unordered_map<std::string, Type> fwdTypes;
        std::unordered_map<std::string, int64_t> fwdVals;
        PackBindings fwdPacks;
        for (int exactPass = 0; exactPass < 2 && chosen == nullptr; ++exactPass) {
            for (const std::string& cand : nameCandidates) {
                for (TemplateDecl* td : templates_) {
                    const bool nameHit = (exactPass == 0) ? (td->qualifiedName == cand) : (td->name == cand);
                    if ((td->templatedStruct == nullptr && td->templatedAlias == nullptr)
                        || !nameHit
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
                        [&](const Type& defT) { return resolveType(defT, td->scopeNamespaces); },
                        valEval,
                        tu_);
                    if (bound) {
                        if (td->templatedStruct != nullptr && td->templatedStruct->isForwardDecl) {
                            if (chosenForward == nullptr) {
                                chosenForward = td;
                                fwdArgs = std::move(boundArgs);
                                fwdTypes = std::move(localTypes);
                                fwdVals = std::move(localVals);
                                fwdPacks = std::move(localPacks);
                            }
                            continue;
                        }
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
        if (chosen == nullptr && chosenForward != nullptr) {
            chosen = chosenForward;
            if (!fwdArgs.empty()) {
                args = std::move(fwdArgs);
                typeBindings = std::move(fwdTypes);
                valBindings = std::move(fwdVals);
                packBindings = std::move(fwdPacks);
            }
        }
    }

    if (chosen == nullptr) {
        return "";
    }

    if (chosen->requiresClause != nullptr) {
        bool hasDependentArg = false;
        for (const Type& arg : args) {
            if (arg.base == BaseTypeKind::TemplateParam) {
                hasDependentArg = true;
                break;
            }
        }
        if (hasDependentArg) {
            return "";
        }
        if (!satisfiesConstraint(chosen->requiresClause, typeBindings, valBindings)) {
            diagnostics_.emitError(DiagnosticId::ConstraintNotSatisfied, chosen->location, chosen->qualifiedName);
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

    if (aliases_.contains(instKey)) {
        return instKey;
    }
    if (const auto sit = structs_.find(instKey); sit != structs_.end() && sit->second != nullptr) {
        if (!sit->second->isForwardDecl || (chosen->templatedStruct != nullptr && chosen->templatedStruct->isForwardDecl)) {
            return instKey;
        }
    }

    if (chosen->templatedAlias != nullptr) {
        const Type substitutedAlias = substituteType(chosen->templatedAlias->targetType, typeBindings, &packBindings);
        if (substitutedAlias.structName.find("::") != std::string::npos
            && substitutedAlias.structName.starts_with("__dependent_failure::")) {
            return "";
        }
        const Type resolvedAlias = resolveType(substitutedAlias, chosen->scopeNamespaces);
        if (!resolvedAlias.memberTypeName.empty()) {
            return "";
        }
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
    instSd->memberUsings = tmplSd->memberUsings;
    instSd->templateSpecArgs = args;
    instSd->isFinal = tmplSd->isFinal;
    instSd->isPacked = tmplSd->isPacked;
    instSd->isNoDiscard = tmplSd->isNoDiscard;
    instSd->isDeprecated = tmplSd->isDeprecated;
    instSd->alignAsBytes = tmplSd->alignAsBytes;
    if (!tmplSd->alignAsTypes.empty()) {
        const std::vector<Type> expandedAligns = expandTypeList(
            tmplSd->alignAsTypes, typeBindings, &packBindings, &valBindings, tu_);
        for (const Type& at : expandedAligns) {
            const Type resolvedAt = resolveType(at, chosen->scopeNamespaces);
            const uint64_t a = typeSizeAndAlign(resolvedAt).second;
            if (a > instSd->alignAsBytes) {
                instSd->alignAsBytes = a;
            }
        }
    }
    instSd->isTemplateInstantiation = true;
    instSd->isForwardDecl = tmplSd->isForwardDecl;
    instSd->friendDecls = tmplSd->friendDecls;
    if (instSd->isForwardDecl) {
        structs_[instKey] = instSd;
        tu_->structs.push_back(instSd);
        return instKey;
    }

    // Expand variadic base class packs and resolve substituted base class types.
    for (const BaseClassSpec& bs : tmplSd->bases) {
        if (bs.isPackExpansion) {
            const std::string packName = findTypePackName(
                bs.baseType.base != BaseTypeKind::Void ? bs.baseType : [&]() {
                    Type tmp;
                    tmp.base = BaseTypeKind::Struct;
                    tmp.structName = bs.baseName;
                    return tmp;
                }(),
                packBindings);
            if (const auto pit = packBindings.typePacks.find(packName); pit != packBindings.typePacks.end()) {
                for (const Type& elemT : pit->second) {
                    BaseClassSpec expanded = bs;
                    expanded.isPackExpansion = false;
                    Type elemResolved = resolveType(elemT, chosen->scopeNamespaces);
                    expanded.baseType = elemResolved;
                    expanded.baseName = elemResolved.structName;
                    instSd->bases.push_back(std::move(expanded));
                }
                continue;
            }
        }
        BaseClassSpec copy = bs;
        copy.isPackExpansion = false;
        Type srcBaseT = bs.baseType;
        if (srcBaseT.structName.empty() && !bs.baseName.empty()) {
            srcBaseT.base = BaseTypeKind::Struct;
            srcBaseT.structName = bs.baseName;
        }
        Type resolvedBase = resolveType(substituteType(srcBaseT, typeBindings, &packBindings), chosen->scopeNamespaces);
        copy.baseType = resolvedBase;
        copy.baseName = resolvedBase.structName;
        instSd->bases.push_back(std::move(copy));
    }
    if (!instSd->bases.empty()) {
        instSd->baseStructName = instSd->bases[0].baseName;
    }

    // Expand variadic using-declarations such as `using Bases::operator()...;`.
    instSd->memberUsings.clear();
    for (UsingDecl* ud : tmplSd->memberUsings) {
        if (ud == nullptr) {
            continue;
        }
        if (ud->isPackExpansion && !ud->scopes.empty() && packBindings.typePacks.contains(ud->scopes[0])) {
            for (const Type& elemT : packBindings.typePacks.at(ud->scopes[0])) {
                auto uOwned = std::make_unique<UsingDecl>(*ud);
                uOwned->isPackExpansion = false;
                const Type resolvedBase = resolveType(elemT, chosen->scopeNamespaces);
                uOwned->scopes[0] = resolvedBase.structName;
                instSd->memberUsings.push_back(uOwned.get());
                tu_->synthesizedNodes.push_back(std::move(uOwned));
            }
            continue;
        }
        auto uOwned = std::make_unique<UsingDecl>(*ud);
        uOwned->isPackExpansion = false;
        if (!uOwned->scopes.empty()) {
            if (const auto bit = typeBindings.find(uOwned->scopes[0]); bit != typeBindings.end()) {
                uOwned->scopes[0] = bit->second.structName;
            }
        }
        instSd->memberUsings.push_back(uOwned.get());
        tu_->synthesizedNodes.push_back(std::move(uOwned));
    }

    {
        Type injectedType;
        injectedType.base = BaseTypeKind::Struct;
        injectedType.structName = instKey;
        typeBindings.try_emplace(tmplSd->name, injectedType);
        typeBindings.try_emplace(tmplSd->qualifiedName, injectedType);
    }

    // Pre-register nested class/union names before resolving member type aliases (e.g. OwnedFrame using FrameDeleter).
    const std::string nestedPrefix = tmplSd->qualifiedName + "::";
    std::vector<const StructDecl*> nestedBlueprints;
    std::vector<std::string> nestedInstKeys;
    {
        const size_t origStructCount = tu_->structs.size();
        for (size_t si = 0; si < origStructCount; ++si) {
            const StructDecl* cand = tu_->structs[si];
            if (cand != nullptr && !cand->isTemplateInstantiation
                && cand->qualifiedName.starts_with(nestedPrefix)) {
                nestedBlueprints.push_back(cand);
            }
        }
        nestedInstKeys.reserve(nestedBlueprints.size());
        for (const StructDecl* nb : nestedBlueprints) {
            const std::string relPath = nb->qualifiedName.substr(nestedPrefix.size());
            const std::string nInstKey = instKey + "::" + relPath;
            nestedInstKeys.push_back(nInstKey);
            Type nType { };
            nType.base = BaseTypeKind::Struct;
            nType.structName = nInstKey;
            typeBindings[nb->qualifiedName] = nType;
            aliases_[nInstKey] = nType;
            if (relPath.find("::") == std::string::npos) {
                typeBindings[nb->name] = nType;
            }
        }
    }

    // [ISO/IEC 14882:2024 §13.9.2] Bind member type aliases before resolving fields, constants, and methods.
    std::vector<std::string> instMemberNs = chosen->scopeNamespaces;
    if (std::find(instMemberNs.begin(), instMemberNs.end(), instKey) == instMemberNs.end()) {
        instMemberNs.push_back(instKey);
    }
    // Pre-clone member struct/alias templates before resolving member aliases and methods.
    {
        const size_t origTmplCount = templates_.size();
        for (size_t ti = 0; ti < origTmplCount; ++ti) {
            TemplateDecl* mtd = templates_[ti];
            if (mtd == nullptr) {
                continue;
            }
            const bool isMemberAliasOrStruct = mtd->templatedFunction == nullptr
                && (mtd->templatedAlias != nullptr || mtd->templatedStruct != nullptr)
                && !mtd->scopeNamespaces.empty()
                && mtd->scopeNamespaces.back() == tmplSd->qualifiedName;
            if (!isMemberAliasOrStruct) {
                continue;
            }
            const std::string memberQual = instKey + "::" + mtd->name;
            bool alreadyClonedTypeTmpl = false;
            for (const TemplateDecl* existing : templates_) {
                if (existing != nullptr && existing->qualifiedName == memberQual) {
                    alreadyClonedTypeTmpl = true;
                    break;
                }
            }
            if (alreadyClonedTypeTmpl) {
                continue;
            }
            auto outerTypes = typeBindings;
            auto outerVals = valBindings;
            auto outerPacks = packBindings;
            if (!outerTypes.contains(tmplSd->name)) {
                Type injected { };
                injected.base = BaseTypeKind::Struct;
                injected.structName = instKey;
                outerTypes[tmplSd->name] = injected;
                outerTypes[tmplSd->qualifiedName] = std::move(injected);
            }
            for (const TemplateParam& tp : mtd->params) {
                outerTypes.erase(tp.name);
                outerVals.erase(tp.name);
                outerPacks.typePacks.erase(tp.name);
                outerPacks.valPacks.erase(tp.name);
            }
            auto mtdOwned = std::make_unique<TemplateDecl>(*mtd);
            TemplateDecl* clonedTd = mtdOwned.get();
            tu_->synthesizedNodes.push_back(std::move(mtdOwned));
            clonedTd->qualifiedName = memberQual;
            clonedTd->scopeNamespaces = instMemberNs;
            for (TemplateParam& tp : clonedTd->params) {
                if (tp.isTypeParam && tp.defaultType.base != BaseTypeKind::Void) {
                    tp.defaultType = substituteType(tp.defaultType, outerTypes, &outerPacks, &outerVals, tu_);
                }
            }
            clonedTd->requiresClause = cloneExpr(mtd->requiresClause, outerTypes, outerVals, tu_, &outerPacks);
            if (mtd->templatedAlias != nullptr) {
                auto aliasOwned = std::make_unique<TypeAliasDecl>(*mtd->templatedAlias);
                TypeAliasDecl* clonedAlias = aliasOwned.get();
                tu_->synthesizedNodes.push_back(std::move(aliasOwned));
                clonedAlias->qualifiedName = memberQual;
                clonedAlias->targetType = substituteType(mtd->templatedAlias->targetType, outerTypes, &outerPacks, &outerVals, tu_);
                clonedTd->templatedAlias = clonedAlias;
            } else if (mtd->templatedStruct != nullptr) {
                const StructDecl* srcSd = mtd->templatedStruct;
                auto sdOwned = std::make_unique<StructDecl>(*srcSd);
                StructDecl* clonedSd = sdOwned.get();
                tu_->synthesizedNodes.push_back(std::move(sdOwned));
                clonedSd->qualifiedName = memberQual;
                clonedSd->fields.clear();
                for (const StructField& f : srcSd->fields) {
                    StructField cf = f;
                    cf.type = substituteType(f.type, outerTypes, &outerPacks, &outerVals, tu_);
                    cf.ownerStruct = memberQual;
                    cf.defaultInit = cloneExpr(f.defaultInit, outerTypes, outerVals, tu_, &outerPacks);
                    clonedSd->fields.push_back(std::move(cf));
                }
                clonedSd->staticConstants.clear();
                for (const VarDeclStmt* sc : srcSd->staticConstants) {
                    auto scOwned = std::make_unique<VarDeclStmt>(*sc);
                    scOwned->richType = substituteType(sc->richType, outerTypes, &outerPacks, &outerVals, tu_);
                    scOwned->initializer = cloneExpr(sc->initializer, outerTypes, outerVals, tu_, &outerPacks);
                    clonedSd->staticConstants.push_back(scOwned.get());
                    tu_->synthesizedNodes.push_back(std::move(scOwned));
                }
                clonedSd->methods.clear();
                for (const FunctionDecl* sm : srcSd->methods) {
                    auto smOwned = std::make_unique<FunctionDecl>(*sm);
                    FunctionDecl* csm = smOwned.get();
                    tu_->synthesizedNodes.push_back(std::move(smOwned));
                    csm->ownerStruct = memberQual;
                    csm->qualifiedName = memberQual + "::" + (csm->isConstructor ? std::string("__ctor") : csm->name);
                    csm->scopeNamespaces = clonedTd->scopeNamespaces;
                    csm->returnRichType = substituteType(sm->returnRichType, outerTypes, &outerPacks, &outerVals, tu_);
                    csm->returnType = csm->returnRichType.toTypeKind();
                    for (ParamDecl& p : csm->params) {
                        p.richType = substituteType(p.richType, outerTypes, &outerPacks, &outerVals, tu_);
                        p.type = p.richType.toTypeKind();
                        p.defaultValue = cloneExpr(p.defaultValue, outerTypes, outerVals, tu_, &outerPacks);
                    }
                    csm->body = dynamic_cast<CompoundStmt*>(cloneStmt(sm->body, outerTypes, outerVals, tu_, &outerPacks));
                    clonedSd->methods.push_back(csm);
                }
                clonedTd->templatedStruct = clonedSd;
            }
            templates_.push_back(clonedTd);
            tu_->templates.push_back(clonedTd);
        }
    }
    for (const VarDeclStmt* sc : tmplSd->staticConstants) {
        if (!sc->name.starts_with("__type_alias__:")) {
            continue;
        }
        const std::string aliasShort = sc->name.substr(15);
        const Type subT = substituteType(sc->richType, typeBindings, &packBindings);
        if (subT.structName.starts_with("__dependent_failure::")) {
            return "";
        }
        const Type aliased = resolveType(subT, chosen->scopeNamespaces);
        aliases_[instKey + "::" + aliasShort] = aliased;
        typeBindings[aliasShort] = aliased;
    }

    // [ISO/IEC 14882:2024 §13.9.2] Instantiate nested class/union members of a class template specialization.
    {
        for (size_t ni = 0; ni < nestedBlueprints.size(); ++ni) {
            const StructDecl* nb = nestedBlueprints[ni];
            const std::string& nInstKey = nestedInstKeys[ni];
            if (structs_.contains(nInstKey)) {
                continue;
            }
            auto nOwned = std::make_unique<StructDecl>();
            StructDecl* nInst = nOwned.get();
            tu_->synthesizedNodes.push_back(std::move(nOwned));
            nInst->location = nb->location;
            nInst->name = nb->name;
            nInst->qualifiedName = nInstKey;
            nInst->isClass = nb->isClass;
            nInst->isUnion = nb->isUnion;
            nInst->isPacked = nb->isPacked;
            nInst->alignAsBytes = nb->alignAsBytes;
            nInst->alignAsExpr = cloneExpr(nb->alignAsExpr, typeBindings, valBindings, tu_, &packBindings);
            nInst->isFinal = nb->isFinal;
            nInst->isTemplateInstantiation = true;
            nInst->bases = nb->bases;
            nInst->baseStructName = nb->baseStructName;
            nInst->friendDecls = nb->friendDecls;
            nInst->friendFunctions = nb->friendFunctions;
            // [ISO/IEC 14882:2024 §13.9.2] Include enclosing and nested instantiated class scopes when resolving member types.
            std::vector<std::string> nInstMemberNs = instMemberNs;
            nInstMemberNs.push_back(nInstKey);
            for (const VarDeclStmt* sc : nb->staticConstants) {
                if (sc->name.starts_with("__type_alias__:")) {
                    const std::string aliasShort = sc->name.substr(15);
                    const Type subT = substituteType(sc->richType, typeBindings, &packBindings);
                    if (!subT.structName.starts_with("__dependent_failure::")) {
                        aliases_[nInstKey + "::" + aliasShort] = resolveType(subT, nInstMemberNs);
                    }
                    continue;
                }
                auto scOwned = std::make_unique<VarDeclStmt>(*sc);
                scOwned->richType = resolveType(
                    substituteType(sc->richType, typeBindings, &packBindings),
                    nInstMemberNs);
                scOwned->type = scOwned->richType.toTypeKind();
                scOwned->initializer = cloneExpr(sc->initializer, typeBindings, valBindings, tu_, &packBindings);
                VarDeclStmt* scRaw = scOwned.get();
                tu_->synthesizedNodes.push_back(std::move(scOwned));
                nInst->staticConstants.push_back(scRaw);
            }
            for (const StructField& f : nb->fields) {
                StructField cf = f;
                cf.type = resolveType(substituteType(f.type, typeBindings, &packBindings), nInstMemberNs);
                cf.ownerStruct = nInstKey;
                cf.defaultInit = cloneExpr(f.defaultInit, typeBindings, valBindings, tu_, &packBindings);
                nInst->fields.push_back(std::move(cf));
            }
            structs_[nInstKey] = nInst;
            layoutStruct(nInst);
            for (const FunctionDecl* nm : nb->methods) {
                auto nmOwned = std::make_unique<FunctionDecl>();
                FunctionDecl* cnm = nmOwned.get();
                tu_->synthesizedNodes.push_back(std::move(nmOwned));
                cnm->location = nm->location;
                cnm->name = nm->isConstructor ? nInstKey : nm->name;
                cnm->qualifiedName = nInstKey + "::" + (nm->isConstructor ? std::string("__ctor") : nm->name);
                cnm->returnRichType = resolveType(
                    substituteType(nm->returnRichType, typeBindings, &packBindings),
                    nInstMemberNs);
                cnm->returnType = cnm->returnRichType.toTypeKind();
                cnm->linkage = LinkageKind::CPlusPlus;
                cnm->isInline = true;
                cnm->isConstexpr = nm->isConstexpr;
                cnm->isConsteval = nm->isConsteval;
                cnm->isStatic = nm->isStatic;
                cnm->isMemberMethod = nm->isMemberMethod;
                cnm->isConstMethod = nm->isConstMethod;
                cnm->refQualifier = nm->refQualifier;
                cnm->isConstructor = nm->isConstructor;
                cnm->isDestructor = nm->isDestructor;
                cnm->isNoexcept = nm->isNoexcept;
                cnm->access = nm->access;
                cnm->ownerStruct = nInstKey;
                cnm->scopeNamespaces = nInstMemberNs;
                cnm->isDeclarationOnly = nm->isDeclarationOnly;
                cnm->isDeleted = nm->isDeleted;
                cnm->isDefaulted = nm->isDefaulted;
                PackBindings nMethodPacks = packBindings;
                std::vector<Type> npTypes;
                expandFunctionParams(
                    nm->params,
                    typeBindings,
                    nMethodPacks,
                    cnm->params,
                    npTypes,
                    [&](const Type& t) { return resolveType(t, nInstMemberNs); },
                    &valBindings);
                for (ParamDecl& cp : cnm->params) {
                    if (cp.defaultValue != nullptr) {
                        cp.defaultValue = cloneExpr(cp.defaultValue, typeBindings, valBindings, tu_, &nMethodPacks);
                    }
                }
                for (const MemberInit& mi : nm->memberInits) {
                    MemberInit cmi;
                    cmi.memberName = mi.memberName;
                    if (!mi.args.empty()) {
                        for (const Expr* a : mi.args) {
                            cmi.args.push_back(cloneExpr(a, typeBindings, valBindings, tu_, &nMethodPacks));
                        }
                        cmi.value = cmi.args[0];
                    } else {
                        cmi.value = cloneExpr(mi.value, typeBindings, valBindings, tu_, &nMethodPacks);
                    }
                    cnm->memberInits.push_back(std::move(cmi));
                }
                cnm->body = dynamic_cast<CompoundStmt*>(cloneStmt(nm->body, typeBindings, valBindings, tu_, &nMethodPacks));
                const std::string nFuncKey = cnm->isConstructor
                    ? (cnm->qualifiedName + "#" + std::to_string(cnm->params.size()))
                    : cnm->qualifiedName;
                FunctionSignature nSig {
                    cnm->returnRichType,
                    std::move(npTypes),
                    cnm->linkage,
                    !cnm->isDeclarationOnly,
                    cnm->isConstexpr || cnm->isConsteval,
                    cnm->isMemberMethod,
                    cnm->ownerStruct,
                    cnm,
                    cnm->isConstMethod
                };
                overloads_[cnm->qualifiedName].push_back(nSig);
                if (!cnm->isConstructor && cnm->isConstMethod) {
                    functions_[nFuncKey + "#const"] = nSig;
                    if (!functions_.contains(nFuncKey)) {
                        functions_[nFuncKey] = std::move(nSig);
                    }
                } else {
                    functions_[nFuncKey] = std::move(nSig);
                }
                if (cnm->isDestructor) {
                    nInst->destructor = cnm;
                    nInst->hasDestructor = true;
                }
                nInst->methods.push_back(cnm);
            }
            declareImplicitSpecialMembers(nInst);
            tu_->structs.push_back(nInst);
        }
    }

    // [ISO/IEC 14882:2024 §13.9.2] Evaluate non-alias static constexpr constants before fields so array bounds see them.
    for (const VarDeclStmt* sc : tmplSd->staticConstants) {
        if (sc->name.starts_with("__type_alias__:")) {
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
            const std::string savedStruct = activeStruct_;
            activeNamespaces_ = chosen->scopeNamespaces;
            activeStruct_ = instKey;
            if (analyzeExpr(scRaw->initializer)) {
                int64_t val = 0;
                if (evalConstExpr(scRaw->initializer, val)) {
                    constants_[instKey + "::" + scRaw->name] = val;
                    valBindings[scRaw->name] = val;
                }
            }
            activeNamespaces_ = savedNs;
            activeStruct_ = savedStruct;
        }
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
        if (cf.type.arrayLength == 0 && cf.type.arrayLengthExpr != nullptr) {
            Expr* clonedBound = cloneExpr(cf.type.arrayLengthExpr, typeBindings, valBindings, tu_, &packBindings);
            const auto savedNs = activeNamespaces_;
            const std::string savedStruct = activeStruct_;
            activeNamespaces_ = chosen->scopeNamespaces;
            activeStruct_ = instKey;
            if (clonedBound != nullptr && analyzeExpr(clonedBound)) {
                int64_t arrLen = 0;
                if (evalConstExpr(clonedBound, arrLen) && arrLen > 0) {
                    cf.type.arrayLength = static_cast<uint64_t>(arrLen);
                }
            }
            activeNamespaces_ = savedNs;
            activeStruct_ = savedStruct;
            cf.type.arrayLengthExpr = nullptr;
        }
        cf.defaultInit = cloneExpr(f.defaultInit, typeBindings, valBindings, tu_, &packBindings);
        instSd->fields.push_back(std::move(cf));
    }

    structs_[instKey] = instSd;
    layoutStruct(instSd);

    // Clone and evaluate class-scope static_assert declarations for the concrete specialization.
    for (const StaticAssertDecl* sa : tmplSd->staticAsserts) {
        if (sa == nullptr) {
            continue;
        }
        auto saOwned = std::make_unique<StaticAssertDecl>(*sa);
        saOwned->condition = cloneExpr(sa->condition, typeBindings, valBindings, tu_, &packBindings);
        StaticAssertDecl* saRaw = saOwned.get();
        tu_->synthesizedNodes.push_back(std::move(saOwned));
        instSd->staticAsserts.push_back(saRaw);
        const auto savedNs = activeNamespaces_;
        const std::string savedStruct = activeStruct_;
        activeNamespaces_ = chosen->scopeNamespaces;
        activeStruct_ = instKey;
        const bool analyzed = (saRaw->condition != nullptr) && analyzeExpr(saRaw->condition);
        int64_t condVal = 0;
        const bool okVal = analyzed && evalConstExpr(saRaw->condition, condVal) && (condVal != 0);
        activeNamespaces_ = savedNs;
        activeStruct_ = savedStruct;
        if (!okVal) {
            diagnostics_.emitError(DiagnosticId::StaticAssertFailed, saRaw->location, saRaw->message);
            return "";
        }
    }

    bool selectedDtorConstrained = false;
    std::vector<FunctionDecl*> synthEqMethods;
    for (const FunctionDecl* m : tmplSd->methods) {
        if (m->requiresClause != nullptr) {
            // [ISO/IEC 14882:2024 §11.4.4/6] Skip constrained special members and methods whose constraint fails.
            const auto savedNs = activeNamespaces_;
            const std::string savedStruct = activeStruct_;
            activeNamespaces_ = chosen->scopeNamespaces;
            activeStruct_ = instKey;
            bool satisfied = false;
            {
                SFINAEGuard sfinae(diagnostics_);
                satisfied = satisfiesConstraint(m->requiresClause, typeBindings, valBindings);
            }
            activeNamespaces_ = savedNs;
            activeStruct_ = savedStruct;
            if (!satisfied) {
                continue;
            }
        }
        auto mOwned = std::make_unique<FunctionDecl>();
        FunctionDecl* cm = mOwned.get();
        tu_->synthesizedNodes.push_back(std::move(mOwned));

        cm->location = m->location;
        cm->name = m->isConstructor ? instKey : m->name;
        cm->qualifiedName = instKey + "::" + (m->isConstructor ? std::string("__ctor") : m->name);
        cm->returnRichType = resolveType(
            substituteType(m->returnRichType, typeBindings, &packBindings),
            instMemberNs);
        cm->returnType = cm->returnRichType.toTypeKind();
        cm->linkage = LinkageKind::CPlusPlus;
        cm->isInline = true;
        cm->isConstexpr = m->isConstexpr;
        cm->isConsteval = m->isConsteval;
        cm->isStatic = m->isStatic;
        cm->isMemberMethod = m->isMemberMethod;
        cm->isConstMethod = m->isConstMethod;
        cm->refQualifier = m->refQualifier;
        cm->isConstructor = m->isConstructor;
        cm->isDestructor = m->isDestructor;
        cm->isVirtual = m->isVirtual;
        cm->isOverride = m->isOverride;
        cm->isFinal = m->isFinal;
        cm->isPureVirtual = m->isPureVirtual;
        cm->isNoexcept = m->isNoexcept;
        cm->noexceptExpr = cloneExpr(m->noexceptExpr, typeBindings, valBindings, tu_, &packBindings);
        cm->isExplicit = m->isExplicit;
        cm->explicitCond = cloneExpr(m->explicitCond, typeBindings, valBindings, tu_, &packBindings);
        cm->isNoDiscard = m->isNoDiscard;
        cm->isDeprecated = m->isDeprecated;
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
            [&](const Type& t) { return resolveType(t, instMemberNs); },
            &valBindings);
        for (ParamDecl& cp : cm->params) {
            if (cp.defaultValue != nullptr) {
                cp.defaultValue = cloneExpr(cp.defaultValue, typeBindings, valBindings, tu_, &methodPacks);
            }
        }
        for (const MemberInit& mi : m->memberInits) {
            if (mi.isPackExpansion && methodPacks.typePacks.contains(mi.memberName)) {
                const auto& baseTypes = methodPacks.typePacks.at(mi.memberName);
                size_t packArgLen = 0;
                const bool hasArgPack = !mi.args.empty() && findPackLengthInExpr(mi.args[0], methodPacks, packArgLen)
                    && packArgLen == baseTypes.size();
                for (size_t bi = 0; bi < baseTypes.size(); ++bi) {
                    MemberInit emi;
                    emi.memberName = resolveType(baseTypes[bi], chosen->scopeNamespaces).structName;
                    if (hasArgPack) {
                        std::unordered_map<std::string, Type> localTypes;
                        std::unordered_map<std::string, int64_t> localVals;
                        PackBindings localPacks;
                        bindPackElement(
                            bi, packArgLen, typeBindings, valBindings, methodPacks, localTypes, localVals, localPacks);
                        emi.value = cloneExpr(mi.value, localTypes, localVals, tu_, &localPacks);
                        emi.args.push_back(emi.value);
                    } else {
                        emi.value = cloneExpr(mi.value, typeBindings, valBindings, tu_, &methodPacks);
                        emi.args.push_back(emi.value);
                    }
                    cm->memberInits.push_back(std::move(emi));
                }
                continue;
            }
            MemberInit cmi;
            cmi.memberName = mi.memberName;
            // [ISO/IEC 14882:2024 §11.9.3] Resolve base-class alias in cloned constructor mem-initializer.
            if (cm->isConstructor) {
                bool isOwnField = false;
                for (const StructField& f : instSd->fields) {
                    if (f.name == cmi.memberName) {
                        isOwnField = true;
                        break;
                    }
                }
                if (!isOwnField) {
                    if (const auto bit = typeBindings.find(cmi.memberName);
                        bit != typeBindings.end() && bit->second.base == BaseTypeKind::Struct
                        && !bit->second.isPointer() && !bit->second.isReference
                        && structs_.contains(bit->second.structName)) {
                        cmi.memberName = bit->second.structName;
                    }
                }
            }
            if (!mi.args.empty()) {
                for (const Expr* a : mi.args) {
                    cmi.args.push_back(cloneExpr(a, typeBindings, valBindings, tu_, &methodPacks));
                }
                cmi.value = cmi.args[0];
            } else {
                cmi.value = cloneExpr(mi.value, typeBindings, valBindings, tu_, &methodPacks);
            }
            cm->memberInits.push_back(std::move(cmi));
        }
        cm->body = dynamic_cast<CompoundStmt*>(cloneStmt(m->body, typeBindings, valBindings, tu_, &methodPacks));
        if (cm->isDefaulted && (cm->name == "operator==" || cm->name == "operator<=>")) {
            synthesizeDefaultedComparison(cm, instKey);
        }
        if (cm->isDefaulted && cm->name == "operator<=>") {
            bool hasEq = false;
            for (const FunctionDecl* other : tmplSd->methods) {
                if (other != nullptr && other->name == "operator=="
                    && other->params.size() == cm->params.size()
                    && other->isConstMethod == cm->isConstMethod) {
                    hasEq = true;
                    break;
                }
            }
            if (!hasEq) {
                auto eqOwned = std::make_unique<FunctionDecl>();
                FunctionDecl* eqFn = eqOwned.get();
                eqFn->location = cm->location;
                eqFn->name = "operator==";
                eqFn->qualifiedName = instKey + "::operator==";
                eqFn->returnRichType = Type::fromTypeKind(TypeKind::Bool);
                eqFn->returnType = TypeKind::Bool;
                eqFn->isDefaulted = true;
                eqFn->isInline = true;
                eqFn->isConstexpr = cm->isConstexpr;
                eqFn->isNoexcept = cm->isNoexcept;
                eqFn->isMemberMethod = true;
                eqFn->isConstMethod = cm->isConstMethod;
                eqFn->ownerStruct = instKey;
                eqFn->scopeNamespaces = chosen->scopeNamespaces;
                eqFn->params = cm->params;
                auto bodyOwned = std::make_unique<CompoundStmt>();
                bodyOwned->location = cm->location;
                eqFn->body = bodyOwned.get();
                tu_->synthesizedNodes.push_back(std::move(bodyOwned));
                tu_->synthesizedNodes.push_back(std::move(eqOwned));
                synthEqMethods.push_back(eqFn);
            }
        }
        if (cm->isDefaulted && cm->name == "operator=") {
            synthesizeDefaultedAssign(cm, instKey);
        }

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
            if (instSd->destructor == nullptr || (m->requiresClause != nullptr && !selectedDtorConstrained)) {
                if (instSd->destructor != nullptr) {
                    const FunctionDecl* oldDtor = instSd->destructor;
                    instSd->methods.erase(
                        std::remove(instSd->methods.begin(), instSd->methods.end(), oldDtor),
                        instSd->methods.end());
                }
                instSd->destructor = cm;
                instSd->hasDestructor = !cm->isDefaulted || !cm->isDeleted;
                selectedDtorConstrained = (m->requiresClause != nullptr);
            } else {
                continue;
            }
        }
        instSd->methods.push_back(cm);
    }
    for (FunctionDecl* eqFn : synthEqMethods) {
        std::vector<Type> eqPTypes;
        for (const ParamDecl& p : eqFn->params) {
            eqPTypes.push_back(p.richType);
        }
        synthesizeDefaultedComparison(eqFn, instKey);
        FunctionSignature eqSig {
            eqFn->returnRichType,
            std::move(eqPTypes),
            eqFn->linkage,
            true,
            eqFn->isConstexpr,
            true,
            instKey,
            eqFn,
            eqFn->isConstMethod
        };
        overloads_[eqFn->qualifiedName].push_back(eqSig);
        if (eqFn->isConstMethod) {
            functions_[eqFn->qualifiedName + "#const"] = eqSig;
        }
        if (!functions_.contains(eqFn->qualifiedName)) {
            functions_[eqFn->qualifiedName] = std::move(eqSig);
        }
        instSd->methods.push_back(eqFn);
    }

    // [ISO/IEC 14882:2024 §6.5.4 / §11.8.4] Instantiate hidden friend functions for this specialization.
    for (const FunctionDecl* f : tmplSd->friendFunctions) {
        if (f == nullptr) {
            continue;
        }
        auto fOwned = std::make_unique<FunctionDecl>();
        FunctionDecl* cf = fOwned.get();
        tu_->synthesizedNodes.push_back(std::move(fOwned));

        std::string enclosingPrefix;
        for (size_t ni = 0; ni < chosen->scopeNamespaces.size(); ++ni) {
            if (ni > 0) {
                enclosingPrefix.append("::");
            }
            enclosingPrefix.append(chosen->scopeNamespaces[ni]);
        }

        cf->location = f->location;
        cf->name = f->name;
        cf->qualifiedName = enclosingPrefix.empty() ? f->name : (enclosingPrefix + "::" + f->name);
        cf->returnRichType = resolveType(
            substituteType(f->returnRichType, typeBindings, &packBindings),
            instMemberNs);
        cf->returnType = cf->returnRichType.toTypeKind();
        cf->linkage = LinkageKind::CPlusPlus;
        cf->isInline = true;
        cf->isConstexpr = f->isConstexpr;
        cf->isConsteval = f->isConsteval;
        cf->isFriend = true;
        cf->isMemberMethod = false;
        cf->isNoexcept = f->isNoexcept;
        cf->noexceptExpr = cloneExpr(f->noexceptExpr, typeBindings, valBindings, tu_, &packBindings);
        cf->isVariadic = f->isVariadic;
        cf->ownerStruct = instKey;
        cf->access = f->access;
        cf->scopeNamespaces = chosen->scopeNamespaces;
        cf->isDeclarationOnly = f->isDeclarationOnly;
        cf->isDeleted = f->isDeleted;
        cf->isDefaulted = f->isDefaulted;

        PackBindings friendPacks = packBindings;
        std::vector<Type> pTypes;
        expandFunctionParams(
            f->params,
            typeBindings,
            friendPacks,
            cf->params,
            pTypes,
            [&](const Type& t) { return resolveType(t, instMemberNs); },
            &valBindings);
        for (ParamDecl& cp : cf->params) {
            if (cp.defaultValue != nullptr) {
                cp.defaultValue = cloneExpr(cp.defaultValue, typeBindings, valBindings, tu_, &friendPacks);
            }
        }
        cf->body = dynamic_cast<CompoundStmt*>(cloneStmt(f->body, typeBindings, valBindings, tu_, &friendPacks));

        FunctionSignature sig {
            cf->returnRichType,
            std::move(pTypes),
            cf->linkage,
            !cf->isDeclarationOnly,
            cf->isConstexpr || cf->isConsteval,
            false,
            instKey,
            cf,
            false
        };
        overloads_[cf->qualifiedName].push_back(sig);
        if (!functions_.contains(cf->qualifiedName)) {
            functions_[cf->qualifiedName] = std::move(sig);
        }
        instSd->friendDecls.push_back(cf->name);
        instSd->friendFunctions.push_back(cf);
        scopeGraph_.registerHiddenFriend(instKey, cf);
    }

    // [ISO/IEC 14882:2024 §6.4.7 / §11.4.1] Evaluate NSDMIs and conditional noexcept(expr) in complete-class context.
    {
        const auto savedNs = activeNamespaces_;
        const std::string savedStruct = activeStruct_;
        activeNamespaces_ = chosen->scopeNamespaces;
        activeStruct_ = instKey;
        auto evalNoexcept = [&](FunctionDecl* fn) {
            if (fn == nullptr) {
                return;
            }
            if (fn->noexceptExpr != nullptr) {
                const size_t savedDiags = diagnostics_.snapshot();
                int64_t val = 0;
                if (analyzeExpr(fn->noexceptExpr) && evalConstExpr(fn->noexceptExpr, val)) {
                    fn->isNoexcept = (val != 0);
                }
                diagnostics_.restore(savedDiags);
                fn->noexceptExpr = nullptr;
            }
            if (fn->isExplicit && fn->explicitCond != nullptr) {
                const size_t savedDiags = diagnostics_.snapshot();
                int64_t val = 1;
                if (analyzeExpr(fn->explicitCond) && evalConstExpr(fn->explicitCond, val)) {
                    fn->isExplicit = (val != 0);
                }
                diagnostics_.restore(savedDiags);
                fn->explicitCond = nullptr;
            }
        };
        for (FunctionDecl* cm : instSd->methods) {
            evalNoexcept(cm);
        }
        for (FunctionDecl* cf : instSd->friendFunctions) {
            evalNoexcept(cf);
        }
        for (StructField& cf : instSd->fields) {
            if (cf.defaultInit != nullptr) {
                analyzeExpr(cf.defaultInit);
                if (auto* il = dynamic_cast<InitListExpr*>(cf.defaultInit); il != nullptr && il->typeName.empty()) {
                    il->richType = cf.type;
                    il->inferredType = cf.type.toTypeKind();
                }
            }
        }
        activeNamespaces_ = savedNs;
        activeStruct_ = savedStruct;
    }

    // Recompute polymorphic layout and isAbstract after cloned methods are attached.
    if (instSd->isAbstract || instSd->isPolymorphic) {
        layoutPolymorphicClass(instSd);
    }

    // Clone member function templates owned by the class template for this concrete instantiation.
    const size_t origTmplCount = templates_.size();
    for (size_t ti = 0; ti < origTmplCount; ++ti) {
        TemplateDecl* mtd = templates_[ti];
        if (mtd == nullptr) {
            continue;
        }
        if (mtd->templatedFunction == nullptr
            || mtd->templatedFunction->ownerStruct != tmplSd->qualifiedName) {
            continue;
        }
        const std::string memberQual = mtd->templatedFunction->isConstructor
            ? (instKey + "::__ctor")
            : (instKey + "::" + mtd->name);
        bool alreadyCloned = false;
        for (const TemplateDecl* existing : templates_) {
            if (existing != nullptr && existing->qualifiedName == memberQual
                && existing->params.size() == mtd->params.size()
                && existing->templatedFunction != nullptr
                && existing->templatedFunction->params.size() == mtd->templatedFunction->params.size()
                && existing->location.line == mtd->location.line
                && existing->location.column == mtd->location.column) {
                alreadyCloned = true;
                break;
            }
        }
        if (alreadyCloned) {
            continue;
        }

        auto outerTypes = typeBindings;
        auto outerVals = valBindings;
        auto outerPacks = packBindings;
        if (!outerTypes.contains(tmplSd->name)) {
            Type injected { };
            injected.base = BaseTypeKind::Struct;
            injected.structName = instKey;
            outerTypes[tmplSd->name] = std::move(injected);
        }
        for (const TemplateParam& tp : mtd->params) {
            outerTypes.erase(tp.name);
            outerVals.erase(tp.name);
            outerPacks.typePacks.erase(tp.name);
            outerPacks.valPacks.erase(tp.name);
        }

        auto mtdOwned = std::make_unique<TemplateDecl>(*mtd);
        auto fnOwned = std::make_unique<FunctionDecl>(*mtd->templatedFunction);
        TemplateDecl* clonedTd = mtdOwned.get();
        FunctionDecl* clonedFn = fnOwned.get();
        tu_->synthesizedNodes.push_back(std::move(mtdOwned));
        tu_->synthesizedNodes.push_back(std::move(fnOwned));

        clonedTd->scopeNamespaces = chosen->scopeNamespaces;
        clonedTd->qualifiedName = memberQual;
        for (TemplateParam& tp : clonedTd->params) {
            if (tp.isTypeParam && tp.defaultType.base != BaseTypeKind::Void) {
                tp.defaultType = substituteType(tp.defaultType, outerTypes, &outerPacks, &outerVals, tu_);
            }
        }
        clonedTd->requiresClause = cloneExpr(mtd->requiresClause, outerTypes, outerVals, tu_, &outerPacks);

        clonedFn->ownerStruct = instKey;
        clonedFn->qualifiedName = memberQual;
        clonedFn->scopeNamespaces = chosen->scopeNamespaces;
        clonedFn->requiresClause = clonedTd->requiresClause;
        clonedFn->returnRichType = substituteType(mtd->templatedFunction->returnRichType, outerTypes, &outerPacks, &outerVals, tu_);
        clonedFn->returnType = clonedFn->returnRichType.toTypeKind();
        for (ParamDecl& p : clonedFn->params) {
            p.richType = substituteType(p.richType, outerTypes, &outerPacks, &outerVals, tu_);
            p.type = p.richType.toTypeKind();
            p.defaultValue = cloneExpr(p.defaultValue, outerTypes, outerVals, tu_, &outerPacks);
        }
        for (MemberInit& mi : clonedFn->memberInits) {
            if (clonedFn->isConstructor) {
                bool isOwnField = false;
                for (const StructField& f : instSd->fields) {
                    if (f.name == mi.memberName) {
                        isOwnField = true;
                        break;
                    }
                }
                if (!isOwnField) {
                    if (const auto bit = outerTypes.find(mi.memberName);
                        bit != outerTypes.end() && bit->second.base == BaseTypeKind::Struct
                        && !bit->second.isPointer() && !bit->second.isReference
                        && structs_.contains(bit->second.structName)) {
                        mi.memberName = bit->second.structName;
                    }
                }
            }
            if (mi.value != nullptr) {
                mi.value = cloneExpr(mi.value, outerTypes, outerVals, tu_, &outerPacks);
            }
            for (Expr*& a : mi.args) {
                if (a != nullptr) {
                    a = cloneExpr(a, outerTypes, outerVals, tu_, &outerPacks);
                }
            }
        }
        clonedFn->body = dynamic_cast<CompoundStmt*>(cloneStmt(mtd->templatedFunction->body, outerTypes, outerVals, tu_, &outerPacks));
        clonedTd->templatedFunction = clonedFn;

        templates_.push_back(clonedTd);
        tu_->templates.push_back(clonedTd);
    }

    declareImplicitSpecialMembers(instSd);
    tu_->structs.push_back(instSd);
    return instKey;
}

bool Sema::resolveFunctionTemplateCall(
    std::string& lookupName,
    const std::vector<Type>& explicitArgs,
    const std::vector<Expr*>& callArgs,
    std::vector<FunctionDecl*>& outInstDecls,
    bool& outAmbiguous,
    SourceLocation callLoc,
    bool suppressConstraintDiag)
{
    outInstDecls.clear();
    outAmbiguous = false;

    std::vector<Type> resolvedExplicit = explicitArgs;
    for (Type& a : resolvedExplicit) {
        if (a.nonTypeExpr != nullptr || a.base != BaseTypeKind::TemplateParam) {
            a = resolveType(a, activeNamespaces_);
        } else if (!a.structName.empty()) {
            int64_t cval = 0;
            if (lookupConstant(a.structName, cval)) {
                a.structName = std::to_string(cval);
            }
        }
    }

    std::vector<std::string> searchNames;
    {
        std::string sgFn;
        if (scopeGraph_.resolveValueOrConstantName(lookupName, activeNamespaces_, blockUsings_, sgFn) && !sgFn.empty()) {
            searchNames.push_back(sgFn);
        }
        std::string sgTy;
        if (scopeGraph_.resolveTypeName(lookupName, activeNamespaces_, blockUsings_, sgTy) && !sgTy.empty()
            && std::find(searchNames.begin(), searchNames.end(), sgTy) == searchNames.end()) {
            searchNames.push_back(sgTy);
        }
    }
    for (size_t n = activeNamespaces_.size(); n > 0; --n) {
        std::string p;
        for (size_t i = 0; i < n; ++i) {
            p.append(activeNamespaces_[i]);
            p.append("::");
        }
        searchNames.push_back(p + lookupName);
    }
    searchNames.push_back(lookupName);

    // [ISO/IEC 14882:2024 §6.5.4] Include associated namespaces of call arguments for unqualified template lookup.
    if (lookupName.find("::") == std::string::npos) {
        for (const Expr* arg : callArgs) {
            if (arg != nullptr && arg->richType.base == BaseTypeKind::Struct) {
                const size_t sep = arg->richType.structName.rfind("::");
                if (sep != std::string::npos) {
                    const std::string ns = arg->richType.structName.substr(0, sep);
                    searchNames.push_back(ns + "::" + lookupName);
                }
            }
        }
    }

    struct ViableTmpl {
        TemplateDecl* td { nullptr };
        std::vector<Type> args;
        bool isVariadicPack { false };
    };
    std::vector<ViableTmpl> rawCands;
    std::unordered_set<const TemplateDecl*> seenTds;
    for (const std::string& candName : searchNames) {
        for (TemplateDecl* td : templates_) {
            if (td == nullptr || td->templatedFunction == nullptr || seenTds.contains(td)) {
                continue;
            }
            if (td->templatedFunction->isConstructor && candName.find("::__ctor") == std::string::npos) {
                continue;
            }
            if (td->qualifiedName != candName && td->name != candName) {
                continue;
            }
            if (!matchesTemplateFnArity(td->templatedFunction, callArgs.size())) {
                continue;
            }
            std::vector<Type> deducedArgs;
            if (!deduceFunctionTemplateArgs(td, resolvedExplicit, callArgs, deducedArgs, &structs_, &templates_)) {
                continue;
            }
            seenTds.insert(td);
            const bool isVarPack = !td->params.empty() && td->params.back().isParameterPack;
            rawCands.push_back(ViableTmpl { td, std::move(deducedArgs), isVarPack });
        }
    }

    if (rawCands.empty()) {
        return false;
    }

    auto valEval = [&](Expr* defExpr, const std::unordered_map<std::string, Type>&, const std::unordered_map<std::string, int64_t>& vals, int64_t& outV) -> bool {
        return evalConstExpr(defExpr, outV, &vals);
    };

    // [ISO/IEC 14882:2024 §13.10.3] Filter candidates through SFINAE-safe immediate-context substitution & constraints.
    std::vector<ViableTmpl> viable;
    bool hadConstraintFailure = false;
    SourceLocation constraintFailLoc = rawCands[0].td->location;

    for (ViableTmpl& cand : rawCands) {
        SFINAEGuard sfinae(diagnostics_);
        std::unordered_map<std::string, Type> cTypes;
        std::unordered_map<std::string, int64_t> cVals;
        PackBindings cPacks;
        std::vector<Type> cArgs = cand.args;
        std::vector<std::string> candTypeLookupNs = cand.td->scopeNamespaces;
        if (cand.td->templatedFunction != nullptr && !cand.td->templatedFunction->ownerStruct.empty()
            && std::find(candTypeLookupNs.begin(), candTypeLookupNs.end(), cand.td->templatedFunction->ownerStruct) == candTypeLookupNs.end()) {
            candTypeLookupNs.push_back(cand.td->templatedFunction->ownerStruct);
        }
        if (!bindTemplateParams(
                cand.td->params,
                cArgs,
                cTypes,
                cVals,
                cPacks,
                true,
                [&](const Type& defT) { return resolveType(defT, candTypeLookupNs); },
                valEval,
                tu_)) {
            continue;
        }
        cand.args = cArgs;

        if (cand.td->requiresClause != nullptr) {
            const auto savedNs = activeNamespaces_;
            const std::string savedStruct = activeStruct_;
            if (!cand.td->scopeNamespaces.empty()) {
                activeNamespaces_ = cand.td->scopeNamespaces;
                if (cand.td->templatedFunction != nullptr && !cand.td->templatedFunction->ownerStruct.empty()) {
                    activeStruct_ = cand.td->templatedFunction->ownerStruct;
                }
            }
            const bool constraintOk = satisfiesConstraint(cand.td->requiresClause, cTypes, cVals);
            activeNamespaces_ = savedNs;
            activeStruct_ = savedStruct;
            if (!constraintOk) {
                hadConstraintFailure = true;
                constraintFailLoc = cand.td->location;
                continue;
            }
        }

        // Substitute return and parameter types in the immediate context to detect invalid member lookups.
        auto checkImmediateType = [&](const Type& pat) -> bool {
            const Type sub = substituteType(pat, cTypes, &cPacks, &cVals, tu_);
            if (sub.structName.starts_with("__dependent_failure::")) {
                return false;
            }
            const bool needsInstOrMember = sub.hasTemplateArgs || !sub.templateArgs.empty() || !sub.memberTypeName.empty();
            const size_t beforeErrs = diagnostics_.snapshot();
            const Type res = resolveType(sub, candTypeLookupNs);
            if (diagnostics_.snapshot() > beforeErrs) {
                return false;
            }
            if (needsInstOrMember && (!res.memberTypeName.empty() || res.hasTemplateArgs)) {
                return false;
            }
            return true;
        };

        bool immediateOk = checkImmediateType(cand.td->templatedFunction->returnRichType);
        if (immediateOk) {
            for (const ParamDecl& p : cand.td->templatedFunction->params) {
                if (p.isPackExpansion) {
                    const std::string packName = findTypePackName(p.richType, cPacks);
                    if (const auto pit = cPacks.typePacks.find(packName); pit != cPacks.typePacks.end()) {
                        for (const Type& elem : pit->second) {
                            cTypes[packName] = elem;
                            if (!checkImmediateType(p.richType)) {
                                immediateOk = false;
                                break;
                            }
                        }
                    }
                } else if (!checkImmediateType(p.richType)) {
                    immediateOk = false;
                }
                if (!immediateOk) {
                    break;
                }
            }
        }
        if (!immediateOk) {
            continue;
        }
        viable.push_back(std::move(cand));
    }

    if (viable.empty()) {
        if (!suppressConstraintDiag && hadConstraintFailure && rawCands.size() == 1) {
            const SourceLocation diagLoc = (callLoc.line > 0) ? callLoc : constraintFailLoc;
            diagnostics_.emitError(DiagnosticId::ConstraintNotSatisfied, diagLoc, lookupName);
        }
        return false;
    }

    // Prefer defined function templates over matching forward declarations.
    if (viable.size() > 1) {
        std::vector<ViableTmpl> deduped;
        deduped.reserve(viable.size());
        for (size_t i = 0; i < viable.size(); ++i) {
            const FunctionDecl* fn = viable[i].td->templatedFunction;
            const bool isFwd = fn->isDeclarationOnly || fn->body == nullptr;
            bool shadowedByDef = false;
            if (isFwd) {
                for (size_t j = 0; j < viable.size(); ++j) {
                    if (i == j) {
                        continue;
                    }
                    const FunctionDecl* otherFn = viable[j].td->templatedFunction;
                    if (!otherFn->isDeclarationOnly && otherFn->body != nullptr
                        && viable[j].td->qualifiedName == viable[i].td->qualifiedName
                        && viable[j].td->params.size() == viable[i].td->params.size()
                        && otherFn->params.size() == fn->params.size()) {
                        shadowedByDef = true;
                        break;
                    }
                }
            }
            if (!shadowedByDef) {
                deduped.push_back(std::move(viable[i]));
            }
        }
        if (!deduped.empty()) {
            viable = std::move(deduped);
        }
    }

    // Prefer non-variadic candidates over variadic pack templates when both survive SFINAE.
    {
        std::vector<ViableTmpl> nonVar;
        for (const ViableTmpl& c : viable) {
            if (!c.isVariadicPack) {
                nonVar.push_back(c);
            }
        }
        if (!nonVar.empty()) {
            viable = std::move(nonVar);
        }
    }

    // [ISO/IEC 14882:2024 §13.7.7.2] Partial ordering & constraint subsumption across surviving candidates.
    std::vector<size_t> surviving;
    for (size_t i = 0; i < viable.size(); ++i) {
        bool dominated = false;
        for (size_t j = 0; j < viable.size(); ++j) {
            if (i == j) {
                continue;
            }
            const bool jMore = isMoreSpecializedFunctionTemplate(viable[j].td, viable[i].td, &structs_);
            const bool iMore = isMoreSpecializedFunctionTemplate(viable[i].td, viable[j].td, &structs_);
            if (jMore && !iMore) {
                dominated = true;
                break;
            }
            if (!jMore && !iMore) {
                const bool jSub = subsumesConstraint(viable[j].td->requiresClause, viable[i].td->requiresClause);
                const bool iSub = subsumesConstraint(viable[i].td->requiresClause, viable[j].td->requiresClause);
                if (jSub && !iSub) {
                    dominated = true;
                    break;
                }
            }
        }
        if (!dominated) {
            surviving.push_back(i);
        }
    }

    auto instantiateSurvivingCand = [&](const ViableTmpl& win) -> FunctionDecl* {
        std::string instKey = win.td->qualifiedName + "<";
        for (size_t i = 0; i < win.args.size(); ++i) {
            if (i > 0) {
                instKey.push_back(',');
            }
            instKey.append(formatTypeKey(win.args[i]));
        }
        instKey.push_back('>');

        std::vector<std::string> typeLookupNs = win.td->scopeNamespaces;
        if (win.td->templatedFunction != nullptr && !win.td->templatedFunction->ownerStruct.empty()
            && std::find(typeLookupNs.begin(), typeLookupNs.end(), win.td->templatedFunction->ownerStruct) == typeLookupNs.end()) {
            typeLookupNs.push_back(win.td->templatedFunction->ownerStruct);
        }

        std::unordered_map<std::string, Type> typeBindings;
        std::unordered_map<std::string, int64_t> valBindings;
        PackBindings packBindings;
        std::vector<Type> boundArgs = win.args;
        if (!bindTemplateParams(
                win.td->params,
                boundArgs,
                typeBindings,
                valBindings,
                packBindings,
                true,
                [&](const Type& defT) { return resolveType(defT, typeLookupNs); },
                valEval,
                tu_)) {
            return nullptr;
        }

        const FunctionDecl* tmplFn = win.td->templatedFunction;
        std::vector<ParamDecl> expandedParams;
        std::vector<Type> expectedParams;
        expandFunctionParams(
            tmplFn->params,
            typeBindings,
            packBindings,
            expandedParams,
            expectedParams,
            [&](const Type& t) { return resolveType(t, typeLookupNs); },
            &valBindings);

        if (const auto ovIt = overloads_.find(instKey); ovIt != overloads_.end()) {
            for (const FunctionSignature& existing : ovIt->second) {
                if (existing.paramTypes == expectedParams && existing.decl != nullptr) {
                    return existing.decl;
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
            substituteType(tmplFn->returnRichType, typeBindings, &packBindings, &valBindings, tu_),
            typeLookupNs);
        cf->returnType = cf->returnRichType.toTypeKind();
        cf->linkage = LinkageKind::CPlusPlus;
        cf->isInline = true;
        cf->isConstexpr = tmplFn->isConstexpr;
        cf->isConsteval = tmplFn->isConsteval;
        cf->isNoexcept = tmplFn->isNoexcept;
        cf->isNoDiscard = tmplFn->isNoDiscard;
        cf->isNoReturn = tmplFn->isNoReturn;
        cf->isDeprecated = tmplFn->isDeprecated;
        cf->isWeak = tmplFn->isWeak;
        cf->noexceptExpr = cloneExpr(tmplFn->noexceptExpr, typeBindings, valBindings, tu_, &packBindings);
        cf->isMemberMethod = tmplFn->isMemberMethod;
        cf->isStatic = tmplFn->isStatic;
        cf->isConstMethod = tmplFn->isConstMethod;
        cf->isConstructor = tmplFn->isConstructor;
        cf->isExplicit = tmplFn->isExplicit;
        cf->explicitCond = cloneExpr(tmplFn->explicitCond, typeBindings, valBindings, tu_, &packBindings);
        cf->ownerStruct = tmplFn->ownerStruct;
        cf->scopeNamespaces = win.td->scopeNamespaces;
        cf->isDeclarationOnly = tmplFn->isDeclarationOnly;
        cf->isDeleted = tmplFn->isDeleted;
        cf->isDefaulted = tmplFn->isDefaulted;
        cf->isVariadic = tmplFn->isVariadic;
        cf->isTemplateInstantiation = true;
        cf->templateDefFileId = win.td->location.fileId;
        cf->templateDefOffset = win.td->location.offset;
        cf->templateBaseName = tmplFn->qualifiedName.empty() ? tmplFn->name : tmplFn->qualifiedName;
        cf->templateReturnPattern = tmplFn->returnRichType;
        for (const ParamDecl& tp : tmplFn->params) {
            cf->templateParamPatterns.push_back(tp.richType);
        }
        for (const TemplateParam& tpar : win.td->params) {
            cf->templateParamNames.push_back(tpar.name);
            if (!tpar.isTypeParam && !tpar.isTemplateTemplate) {
                Type nt = tpar.nonType;
                nt.hasConstVal = true;
                const auto vit = valBindings.find(tpar.name);
                nt.constVal = (vit != valBindings.end()) ? vit->second : 0;
                cf->templateArgs.push_back(std::move(nt));
            } else {
                const auto tit = typeBindings.find(tpar.name);
                cf->templateArgs.push_back(tit != typeBindings.end() ? tit->second : Type::fromTypeKind(TypeKind::Int32));
            }
        }
        cf->params = std::move(expandedParams);
        for (const MemberInit& origMi : tmplFn->memberInits) {
            MemberInit mi = origMi;
            if (!mi.args.empty()) {
                for (Expr*& a : mi.args) {
                    if (a != nullptr) {
                        a = cloneExpr(a, typeBindings, valBindings, tu_, &packBindings);
                    }
                }
                mi.value = mi.args[0];
            } else if (mi.value != nullptr) {
                mi.value = cloneExpr(mi.value, typeBindings, valBindings, tu_, &packBindings);
            }
            cf->memberInits.push_back(std::move(mi));
        }
        cf->body = dynamic_cast<CompoundStmt*>(cloneStmt(tmplFn->body, typeBindings, valBindings, tu_, &packBindings));

        // Clone any local structs declared inside the template body whose fields depend on template parameters.
        std::unordered_map<std::string, std::string> localStructMap;
        auto rewriteLocalStructs = [&](auto&& self, Stmt* s) -> void {
            if (s == nullptr) {
                return;
            }
            if (auto* blk = dynamic_cast<CompoundStmt*>(s)) {
                for (Stmt* child : blk->statements) {
                    self(self, child);
                }
                return;
            }
            if (auto* ifs = dynamic_cast<IfStmt*>(s)) {
                self(self, ifs->init);
                self(self, ifs->thenBranch);
                self(self, ifs->elseBranch);
                return;
            }
            if (auto* ws = dynamic_cast<WhileStmt*>(s)) {
                self(self, ws->body);
                return;
            }
            if (auto* dw = dynamic_cast<DoWhileStmt*>(s)) {
                self(self, dw->body);
                return;
            }
            if (auto* fs = dynamic_cast<ForStmt*>(s)) {
                self(self, fs->init);
                self(self, fs->body);
                return;
            }
            if (auto* vd = dynamic_cast<VarDeclStmt*>(s)) {
                if (vd->richType.base == BaseTypeKind::Struct
                    && vd->richType.structName.find("::__local_") != std::string::npos) {
                    const std::string& origName = vd->richType.structName;
                    auto mapIt = localStructMap.find(origName);
                    if (mapIt == localStructMap.end()) {
                        const auto sit = structs_.find(origName);
                        if (sit != structs_.end() && sit->second != nullptr) {
                            const StructDecl* origSd = sit->second;
                            bool hasDependent = false;
                            for (const StructField& f : origSd->fields) {
                                if (f.type.base == BaseTypeKind::TemplateParam
                                    || (f.type.arrayLength == 0 && (f.type.arrayLengthExpr != nullptr || !f.type.arrayLengthParam.empty()))) {
                                    hasDependent = true;
                                    break;
                                }
                            }
                            if (hasDependent) {
                                auto clonedOwned = std::make_unique<StructDecl>(*origSd);
                                StructDecl* clonedSd = clonedOwned.get();
                                const std::string newName = origName + "__inst_" + std::to_string(tu_->structs.size());
                                clonedSd->name = newName;
                                clonedSd->qualifiedName = newName;
                                clonedSd->isTemplateInstantiation = true;
                                for (StructField& f : clonedSd->fields) {
                                    Expr* origLenExpr = f.type.arrayLengthExpr;
                                    f.type = substituteType(f.type, typeBindings, &packBindings);
                                    if (origLenExpr != nullptr) {
                                        f.type.arrayLengthExpr = cloneExpr(origLenExpr, typeBindings, valBindings, tu_, &packBindings);
                                    }
                                }
                                tu_->synthesizedNodes.push_back(std::move(clonedOwned));
                                tu_->structs.push_back(clonedSd);
                                structs_[newName] = clonedSd;
                                layoutStruct(clonedSd);
                                localStructMap[origName] = newName;
                                mapIt = localStructMap.find(origName);
                            }
                        }
                    }
                    if (mapIt != localStructMap.end()) {
                        vd->richType.structName = mapIt->second;
                        if (tu_ != nullptr && tu_->typeSystem != nullptr) {
                            vd->richType.canonicalType = tu_->typeSystem->getRecordType(mapIt->second);
                        }
                    }
                }
            }
        };
        rewriteLocalStructs(rewriteLocalStructs, cf->body);

        FunctionSignature fnSig {
            cf->returnRichType,
            std::move(expectedParams),
            cf->linkage,
            !cf->isDeclarationOnly,
            cf->isConstexpr || cf->isConsteval,
            cf->isMemberMethod,
            cf->ownerStruct,
            cf,
            cf->isConstMethod
        };
        overloads_[instKey].push_back(fnSig);
        functions_[instKey] = std::move(fnSig);
        tu_->functions.push_back(cf);
        return cf;
    };

    if (surviving.size() > 1) {
        std::vector<FunctionDecl*> multiDecls;
        multiDecls.reserve(surviving.size());
        for (size_t idx : surviving) {
            if (FunctionDecl* d = instantiateSurvivingCand(viable[idx])) {
                multiDecls.push_back(d);
            }
        }
        if (multiDecls.size() >= 2) {
            bool sameConcreteParams = true;
            for (size_t mi = 1; mi < multiDecls.size(); ++mi) {
                if (multiDecls[mi]->params.size() != multiDecls[0]->params.size()) {
                    sameConcreteParams = false;
                    break;
                }
                for (size_t pi = 0; pi < multiDecls[0]->params.size(); ++pi) {
                    if (!(multiDecls[mi]->params[pi].richType == multiDecls[0]->params[pi].richType)) {
                        sameConcreteParams = false;
                        break;
                    }
                }
                if (!sameConcreteParams) {
                    break;
                }
            }
            if (sameConcreteParams) {
                outAmbiguous = true;
                diagnostics_.emitError(DiagnosticId::AmbiguousOverload, callArgs.empty() ? viable[surviving[0]].td->location : callArgs[0]->location, lookupName);
                return false;
            }
        }
        outInstDecls = std::move(multiDecls);
        if (!outInstDecls.empty()) {
            lookupName = outInstDecls.front()->qualifiedName;
        }
        return !outInstDecls.empty();
    }

    const ViableTmpl& win = viable[surviving.front()];
    lookupName = win.td->qualifiedName;
    if (FunctionDecl* cf = instantiateSurvivingCand(win)) {
        outInstDecls.push_back(cf);
    }
    return !outInstDecls.empty();
}

std::string Sema::instantiateFunctionTemplate(
    const std::string& tmplName,
    const std::vector<Type>& rawArgs,
    const std::vector<std::string>& scopeNamespaces,
    size_t expectedArgCount)
{
    if (templateInstantiationDepth_ >= TranslationLimits::kMaxTemplateInstantiationDepth) {
        // [ISO/IEC 14882:2024 Annex B] Enforce maximum recursive function template instantiation depth.
        diagnostics_.emitError(DiagnosticId::VerifierFailure, SourceLocation { }, "translation limit exceeded: template instantiation depth");
        return "";
    }
    struct FnInstDepthGuard {
        uint32_t& depth;
        explicit FnInstDepthGuard(uint32_t& d)
            : depth(d)
        {
            ++depth;
        }
        ~FnInstDepthGuard()
        {
            --depth;
        }
    } fnInstDepthGuard(templateInstantiationDepth_);
    std::vector<Type> args = rawArgs;
    for (Type& a : args) {
        a = resolveType(a, scopeNamespaces);
    }

    std::vector<std::string> nameCandidates;
    {
        std::string sgFn;
        if (scopeGraph_.resolveValueOrConstantName(tmplName, scopeNamespaces, blockUsings_, sgFn) && !sgFn.empty()) {
            nameCandidates.push_back(sgFn);
        }
        std::string sgTy;
        if (scopeGraph_.resolveTypeName(tmplName, scopeNamespaces, blockUsings_, sgTy) && !sgTy.empty()
            && std::find(nameCandidates.begin(), nameCandidates.end(), sgTy) == nameCandidates.end()) {
            nameCandidates.push_back(sgTy);
        }
    }
    for (size_t n = scopeNamespaces.size(); n > 0; --n) {
        std::string p;
        if (scopeNamespaces[n - 1].find("::") != std::string::npos) {
            p = scopeNamespaces[n - 1];
            p.append("::");
        } else {
            for (size_t i = 0; i < n; ++i) {
                p.append(scopeNamespaces[i]);
                p.append("::");
            }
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

    auto valEval = [&](Expr* defExpr, const std::unordered_map<std::string, Type>&, const std::unordered_map<std::string, int64_t>& vals, int64_t& outV) -> bool {
        return evalConstExpr(defExpr, outV, &vals);
    };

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
                [&](const Type& defT) { return resolveType(defT, cand->scopeNamespaces); },
                valEval,
                tu_)) {
            continue;
        }
        SFINAEGuard sfinae(diagnostics_);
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
                const bool iMore = isMoreSpecializedFunctionTemplate(passing[i], passing[j], &structs_);
                const bool jMore = isMoreSpecializedFunctionTemplate(passing[j], passing[i], &structs_);
                if (iMore && !jMore) {
                    continue;
                }
                if (jMore && !iMore) {
                    beatsAll = false;
                    break;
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

    std::vector<std::string> typeLookupNs = chosen->scopeNamespaces;
    if (chosen->templatedFunction != nullptr && !chosen->templatedFunction->ownerStruct.empty()
        && std::find(typeLookupNs.begin(), typeLookupNs.end(), chosen->templatedFunction->ownerStruct) == typeLookupNs.end()) {
        typeLookupNs.push_back(chosen->templatedFunction->ownerStruct);
    }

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
            [&](const Type& defT) { return resolveType(defT, typeLookupNs); },
            valEval,
            tu_)) {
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
        [&](const Type& t) { return resolveType(t, typeLookupNs); },
        &valBindings);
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
        substituteType(tmplFn->returnRichType, typeBindings, &packBindings, &valBindings, tu_),
        typeLookupNs);
    cf->returnType = cf->returnRichType.toTypeKind();
    cf->linkage = LinkageKind::CPlusPlus;
    cf->isInline = true;
    cf->isConstexpr = tmplFn->isConstexpr;
    cf->isConsteval = tmplFn->isConsteval;
    cf->isNoexcept = tmplFn->isNoexcept;
    cf->isNoDiscard = tmplFn->isNoDiscard;
    cf->isNoReturn = tmplFn->isNoReturn;
    cf->isDeprecated = tmplFn->isDeprecated;
    cf->isWeak = tmplFn->isWeak;
    cf->scopeNamespaces = chosen->scopeNamespaces;
    cf->isDeclarationOnly = tmplFn->isDeclarationOnly;
    cf->isDeleted = tmplFn->isDeleted;
    cf->isDefaulted = tmplFn->isDefaulted;
    cf->isVariadic = tmplFn->isVariadic;
    cf->isTemplateInstantiation = true;
    cf->templateDefFileId = chosen->location.fileId;
    cf->templateDefOffset = chosen->location.offset;
    cf->templateBaseName = tmplFn->qualifiedName.empty() ? tmplFn->name : tmplFn->qualifiedName;
    cf->templateReturnPattern = tmplFn->returnRichType;
    for (const ParamDecl& tp : tmplFn->params) {
        cf->templateParamPatterns.push_back(tp.richType);
    }
    for (const TemplateParam& tpar : chosen->params) {
        cf->templateParamNames.push_back(tpar.name);
        if (!tpar.isTypeParam && !tpar.isTemplateTemplate) {
            Type nt = tpar.nonType;
            nt.hasConstVal = true;
            const auto vit = valBindings.find(tpar.name);
            nt.constVal = (vit != valBindings.end()) ? vit->second : 0;
            cf->templateArgs.push_back(std::move(nt));
        } else {
            const auto tit = typeBindings.find(tpar.name);
            cf->templateArgs.push_back(tit != typeBindings.end() ? tit->second : Type::fromTypeKind(TypeKind::Int32));
        }
    }

    cf->params = std::move(expandedParams);
    for (ParamDecl& cp : cf->params) {
        if (cp.defaultValue != nullptr) {
            cp.defaultValue = cloneExpr(cp.defaultValue, typeBindings, valBindings, tu_, &packBindings);
        }
    }
    cf->body = dynamic_cast<CompoundStmt*>(cloneStmt(tmplFn->body, typeBindings, valBindings, tu_, &packBindings));

    // Clone any local structs declared inside the template body whose fields depend on template parameters.
    std::unordered_map<std::string, std::string> localStructMap;
    auto rewriteLocalStructs = [&](auto&& self, Stmt* s) -> void {
        if (s == nullptr) {
            return;
        }
        if (auto* blk = dynamic_cast<CompoundStmt*>(s)) {
            for (Stmt* child : blk->statements) {
                self(self, child);
            }
            return;
        }
        if (auto* ifs = dynamic_cast<IfStmt*>(s)) {
            self(self, ifs->init);
            self(self, ifs->thenBranch);
            self(self, ifs->elseBranch);
            return;
        }
        if (auto* ws = dynamic_cast<WhileStmt*>(s)) {
            self(self, ws->body);
            return;
        }
        if (auto* dw = dynamic_cast<DoWhileStmt*>(s)) {
            self(self, dw->body);
            return;
        }
        if (auto* fs = dynamic_cast<ForStmt*>(s)) {
            self(self, fs->init);
            self(self, fs->body);
            return;
        }
        if (auto* vd = dynamic_cast<VarDeclStmt*>(s)) {
            if (vd->richType.base == BaseTypeKind::Struct
                && (vd->richType.structName.starts_with("__local_")
                    || vd->richType.structName.find("::__local_") != std::string::npos)) {
                const std::string& origName = vd->richType.structName;
                auto mapIt = localStructMap.find(origName);
                if (mapIt == localStructMap.end()) {
                    const auto sit = structs_.find(origName);
                    if (sit != structs_.end() && sit->second != nullptr) {
                        const StructDecl* origSd = sit->second;
                        bool hasDependent = false;
                        for (const StructField& f : origSd->fields) {
                            if (f.type.base == BaseTypeKind::TemplateParam
                                || (f.type.arrayLength == 0 && (f.type.arrayLengthExpr != nullptr || !f.type.arrayLengthParam.empty()))) {
                                hasDependent = true;
                                break;
                            }
                        }
                        if (hasDependent) {
                            auto clonedOwned = std::make_unique<StructDecl>(*origSd);
                            StructDecl* clonedSd = clonedOwned.get();
                            const std::string newName = origName + "__inst_" + std::to_string(tu_->structs.size());
                            clonedSd->name = newName;
                            clonedSd->qualifiedName = newName;
                            clonedSd->isTemplateInstantiation = true;
                            for (StructField& f : clonedSd->fields) {
                                Expr* origLenExpr = f.type.arrayLengthExpr;
                                f.type = substituteType(f.type, typeBindings, &packBindings);
                                if (origLenExpr != nullptr) {
                                    f.type.arrayLengthExpr = cloneExpr(origLenExpr, typeBindings, valBindings, tu_, &packBindings);
                                }
                            }
                            tu_->synthesizedNodes.push_back(std::move(clonedOwned));
                            tu_->structs.push_back(clonedSd);
                            structs_[newName] = clonedSd;
                            layoutStruct(clonedSd);
                            localStructMap[origName] = newName;
                            mapIt = localStructMap.find(origName);
                        }
                    }
                }
                if (mapIt != localStructMap.end()) {
                    vd->richType.structName = mapIt->second;
                    if (tu_ != nullptr && tu_->typeSystem != nullptr) {
                        vd->richType.canonicalType = tu_->typeSystem->getRecordType(mapIt->second);
                    }
                }
            }
        }
    };
    rewriteLocalStructs(rewriteLocalStructs, cf->body);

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

std::string Sema::deduceClassTemplateArgs(
    const std::string& tmplName,
    const std::vector<Expr*>& ctorArgs,
    const std::vector<std::string>& scopeNamespaces)
{
    std::vector<std::string> nameCandidates;
    {
        std::string sgFn;
        if (scopeGraph_.resolveValueOrConstantName(tmplName, scopeNamespaces, blockUsings_, sgFn) && !sgFn.empty()) {
            nameCandidates.push_back(sgFn);
        }
        std::string sgTy;
        if (scopeGraph_.resolveTypeName(tmplName, scopeNamespaces, blockUsings_, sgTy) && !sgTy.empty()
            && std::find(nameCandidates.begin(), nameCandidates.end(), sgTy) == nameCandidates.end()) {
            nameCandidates.push_back(sgTy);
        }
    }
    for (size_t n = scopeNamespaces.size(); n > 0; --n) {
        std::string p;
        if (scopeNamespaces[n - 1].find("::") != std::string::npos) {
            p = scopeNamespaces[n - 1];
            p.append("::");
        } else {
            for (size_t i = 0; i < n; ++i) {
                p.append(scopeNamespaces[i]);
                p.append("::");
            }
        }
        nameCandidates.push_back(p + tmplName);
    }
    nameCandidates.push_back(tmplName);

    TemplateDecl* primary = nullptr;
    for (const std::string& cand : nameCandidates) {
        for (TemplateDecl* td : templates_) {
            if (td != nullptr && td->templatedStruct != nullptr
                && !td->isExplicitSpecialization && !td->isPartialSpecialization
                && (td->qualifiedName == cand || td->name == cand)) {
                primary = td;
                break;
            }
        }
        if (primary != nullptr) {
            break;
        }
    }
    if (primary == nullptr) {
        // [ISO/IEC 14882:2024 §13.7.2.3] Alias CTAD (P1814R0).
        TemplateDecl* aliasTmpl = nullptr;
        for (const std::string& cand : nameCandidates) {
            for (TemplateDecl* td : templates_) {
                if (td != nullptr && td->templatedAlias != nullptr
                    && (td->qualifiedName == cand || td->name == cand)) {
                    aliasTmpl = td;
                    break;
                }
            }
            if (aliasTmpl != nullptr) {
                break;
            }
        }
        if (aliasTmpl == nullptr) {
            return "";
        }
        const Type& aliasTarget = aliasTmpl->templatedAlias->targetType;
        if (aliasTarget.base != BaseTypeKind::Struct || aliasTarget.structName.empty()) {
            return "";
        }
        const std::string baseInst = deduceClassTemplateArgs(aliasTarget.structName, ctorArgs, scopeNamespaces);
        if (baseInst.empty()) {
            return "";
        }
        const auto sit = structs_.find(baseInst);
        if (sit == structs_.end() || sit->second == nullptr) {
            return "";
        }
        const StructDecl* instSd = sit->second;
        if (aliasTarget.templateArgs.size() > instSd->templateSpecArgs.size()) {
            return "";
        }
        std::unordered_set<std::string> tpNames;
        std::unordered_set<std::string> typeParamNames;
        for (const TemplateParam& tp : aliasTmpl->params) {
            tpNames.insert(tp.name);
            if (tp.isTypeParam) {
                typeParamNames.insert(tp.name);
            }
        }
        std::unordered_map<std::string, Type> deducedMap;
        for (size_t i = 0; i < aliasTarget.templateArgs.size(); ++i) {
            if (!deducePatternAgainstArgType(
                    aliasTarget.templateArgs[i],
                    instSd->templateSpecArgs[i],
                    false,
                    aliasTmpl->params,
                    typeParamNames,
                    tpNames,
                    deducedMap,
                    &structs_,
                    &templates_)) {
                return "";
            }
        }
        if (aliasTmpl->requiresClause != nullptr) {
            std::unordered_map<std::string, int64_t> vBinds;
            SFINAEGuard sfinae(diagnostics_);
            if (!satisfiesConstraint(aliasTmpl->requiresClause, deducedMap, vBinds)) {
                return "";
            }
        }
        return baseInst;
    }

    std::vector<Type> argTypes;
    std::vector<bool> argLVals;
    argTypes.reserve(ctorArgs.size());
    argLVals.reserve(ctorArgs.size());
    for (const Expr* a : ctorArgs) {
        argTypes.push_back(a != nullptr ? a->richType : Type { });
        argLVals.push_back(a != nullptr && (a->isLValue || (a->richType.isReference && !a->richType.isRvalueRef)));
    }

    // 1. [ISO/IEC 14882:2024 §13.7.2.3] Try explicit user-declared deduction guides first.
    if (tu_ != nullptr) {
        for (const DeductionGuideDecl* dg : tu_->deductionGuides) {
            if (dg == nullptr || (dg->name != tmplName && dg->qualifiedName != primary->qualifiedName)) {
                continue;
            }
            if (dg->templateParams.empty()) {
                if (dg->params.size() != argTypes.size()) {
                    continue;
                }
                bool allMatch = true;
                for (size_t i = 0; i < argTypes.size(); ++i) {
                    const Type pT = resolveType(dg->params[i].richType, scopeNamespaces);
                    if (rankConversion(argTypes[i], pT) < 0) {
                        allMatch = false;
                        break;
                    }
                }
                if (!allMatch) {
                    continue;
                }
                std::vector<Type> targetArgs;
                targetArgs.reserve(dg->targetType.templateArgs.size());
                for (const Type& ta : dg->targetType.templateArgs) {
                    targetArgs.push_back(resolveType(ta, scopeNamespaces));
                }
                return instantiateStructTemplate(dg->targetType.structName, targetArgs, scopeNamespaces);
            }
            FunctionDecl synthGuideFn;
            synthGuideFn.params = dg->params;
            TemplateDecl synthGuideTmpl;
            synthGuideTmpl.params = dg->templateParams;
            synthGuideTmpl.templatedFunction = &synthGuideFn;
            std::vector<Type> deducedGuideArgs;
            if (!deduceFunctionTemplateFromTypes(&synthGuideTmpl, { }, argTypes, argLVals, deducedGuideArgs, &structs_)) {
                continue;
            }
            std::unordered_map<std::string, Type> tBinds;
            std::unordered_map<std::string, int64_t> vBinds;
            PackBindings pBinds;
            for (size_t i = 0; i < synthGuideTmpl.params.size() && i < deducedGuideArgs.size(); ++i) {
                tBinds[synthGuideTmpl.params[i].name] = deducedGuideArgs[i];
            }
            if (dg->requiresClause != nullptr) {
                SFINAEGuard sfinae(diagnostics_);
                if (!satisfiesConstraint(dg->requiresClause, tBinds, vBinds)) {
                    continue;
                }
            }
            const Type targetT = substituteType(dg->targetType, tBinds, &pBinds);
            return instantiateStructTemplate(targetT.structName, targetT.templateArgs, scopeNamespaces);
        }
    }

    // 2. Try implicit deduction guides synthesized from constructors of primary class template.
    const StructDecl* tmplSd = primary->templatedStruct;
    bool hasAnyCtor = false;
    for (const FunctionDecl* m : tmplSd->methods) {
        if (m == nullptr || !m->isConstructor) {
            continue;
        }
        hasAnyCtor = true;
        if (m->params.size() != ctorArgs.size()) {
            continue;
        }
        TemplateDecl synthTmpl;
        synthTmpl.params = primary->params;
        synthTmpl.templatedFunction = const_cast<FunctionDecl*>(m);
        std::vector<Type> deducedArgs;
        if (deduceFunctionTemplateFromTypes(&synthTmpl, { }, argTypes, argLVals, deducedArgs, &structs_, &templates_)) {
            return instantiateStructTemplate(primary->qualifiedName, deducedArgs, scopeNamespaces);
        }
    }

    // 3. Implicit aggregate deduction guide when no user constructors exist.
    if (!hasAnyCtor && ctorArgs.size() <= tmplSd->fields.size()) {
        std::unordered_set<std::string> tpNames;
        std::unordered_set<std::string> typeParamNames;
        for (const TemplateParam& tp : primary->params) {
            tpNames.insert(tp.name);
            if (tp.isTypeParam) {
                typeParamNames.insert(tp.name);
            }
        }
        std::unordered_map<std::string, Type> deducedMap;
        bool ok = true;
        for (size_t i = 0; i < ctorArgs.size(); ++i) {
            if (!deducePatternAgainstArgType(
                    tmplSd->fields[i].type,
                    argTypes[i],
                    argLVals[i],
                    primary->params,
                    typeParamNames,
                    tpNames,
                    deducedMap,
                    &structs_,
                    &templates_)) {
                ok = false;
                break;
            }
        }
        if (ok) {
            std::vector<Type> deducedArgs;
            for (const TemplateParam& tp : primary->params) {
                const auto it = deducedMap.find(tp.name);
                if (it == deducedMap.end()) {
                    if (tp.hasDefault) {
                        continue;
                    }
                    ok = false;
                    break;
                }
                deducedArgs.push_back(it->second);
            }
            if (ok) {
                return instantiateStructTemplate(primary->qualifiedName, deducedArgs, scopeNamespaces);
            }
        }
    }

    return "";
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
    auto typeDependsOnTParam = [&](auto& selfType, const Type& t) -> bool {
        if (t.base == BaseTypeKind::TemplateParam || tparams.contains(t.structName)) {
            return true;
        }
        for (const Type& arg : t.templateArgs) {
            if (selfType(selfType, arg)) {
                return true;
            }
        }
        return false;
    };
    std::unordered_set<std::string> depExprNames = tparams;
    std::unordered_set<std::string> localVars;
    for (const ParamDecl& p : tmpl->templatedFunction->params) {
        localVars.insert(p.name);
        if (p.richType.base == BaseTypeKind::TemplateParam) {
            tparams.insert(p.richType.structName);
        }
        if (typeDependsOnTParam(typeDependsOnTParam, p.richType)) {
            depExprNames.insert(p.name);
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
        if (name.starts_with("__builtin_") || name.starts_with("__atomic_")) {
            return true;
        }
        // [ISO/IEC 14882:2024 §13.8.3] Check enclosing class and base members inside member templates.
        if (!tmpl->templatedFunction->ownerStruct.empty()) {
            std::vector<std::string> baseStack;
            std::unordered_set<std::string> visited;
            baseStack.push_back(tmpl->templatedFunction->ownerStruct);
            visited.insert(tmpl->templatedFunction->ownerStruct);
            while (!baseStack.empty()) {
                const std::string owner = std::move(baseStack.back());
                baseStack.pop_back();
                const std::string qn = owner + "::" + name;
                if (functions_.contains(qn) || overloads_.contains(qn) || globals_.contains(qn)
                    || constants_.contains(qn) || structs_.contains(qn) || enums_.contains(qn)
                    || concepts_.contains(qn) || aliases_.contains(qn)) {
                    return true;
                }
                for (const TemplateDecl* td : templates_) {
                    if (td != nullptr && td->templatedFunction != nullptr
                        && td->templatedFunction->ownerStruct == owner && td->name == name) {
                        return true;
                    }
                }
                if (const auto sit = structs_.find(owner); sit != structs_.end() && sit->second != nullptr) {
                    for (const FunctionDecl* m : sit->second->methods) {
                        if (m != nullptr && m->name == name) {
                            return true;
                        }
                    }
                    for (const VarDeclStmt* sc : sit->second->staticConstants) {
                        if (sc != nullptr && sc->name == name) {
                            return true;
                        }
                    }
                    if (!sit->second->baseStructName.empty() && visited.insert(sit->second->baseStructName).second) {
                        baseStack.push_back(sit->second->baseStructName);
                    }
                    for (const BaseClassSpec& bs : sit->second->bases) {
                        if (!bs.baseName.empty() && visited.insert(bs.baseName).second) {
                            baseStack.push_back(bs.baseName);
                        }
                    }
                }
                for (const TemplateDecl* ctd : templates_) {
                    if (ctd == nullptr || ctd->templatedStruct == nullptr) {
                        continue;
                    }
                    if (ctd->qualifiedName != owner && ctd->templatedStruct->qualifiedName != owner) {
                        continue;
                    }
                    const StructDecl* tsd = ctd->templatedStruct;
                    for (const FunctionDecl* m : tsd->methods) {
                        if (m != nullptr && m->name == name) {
                            return true;
                        }
                    }
                    for (const VarDeclStmt* sc : tsd->staticConstants) {
                        if (sc != nullptr && sc->name == name) {
                            return true;
                        }
                    }
                    for (const StructField& f : tsd->fields) {
                        if (f.name == name) {
                            return true;
                        }
                    }
                    if (!tsd->baseStructName.empty() && visited.insert(tsd->baseStructName).second) {
                        baseStack.push_back(tsd->baseStructName);
                    }
                    for (const BaseClassSpec& bs : tsd->bases) {
                        if (!bs.baseName.empty() && visited.insert(bs.baseName).second) {
                            baseStack.push_back(bs.baseName);
                        }
                    }
                }
            }
        }
        if (functions_.contains(name) || overloads_.contains(name) || globals_.contains(name)
            || constants_.contains(name) || structs_.contains(name) || enums_.contains(name)
            || concepts_.contains(name) || aliases_.contains(name)) {
            return true;
        }
        for (const TemplateDecl* td : templates_) {
            if (td->name == name || td->qualifiedName == name) {
                return true;
            }
        }
        for (size_t n = tmpl->scopeNamespaces.size(); n > 0; --n) {
            std::string prefix;
            if (tmpl->scopeNamespaces[n - 1].find("::") != std::string::npos) {
                prefix = tmpl->scopeNamespaces[n - 1];
                prefix.append("::");
            } else {
                for (size_t i = 0; i < n; ++i) {
                    prefix.append(tmpl->scopeNamespaces[i]);
                    prefix.append("::");
                }
            }
            const std::string qn = prefix + name;
            if (functions_.contains(qn) || overloads_.contains(qn) || globals_.contains(qn)
                || constants_.contains(qn) || structs_.contains(qn) || enums_.contains(qn)
                || concepts_.contains(qn) || aliases_.contains(qn)) {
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
                if (isExprDependent(a, depExprNames)) {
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
        // [ISO/IEC 14882:2024 P2593R1] Defer static_assert(false) inside templates until instantiation.
        if (dynamic_cast<const StaticAssertDecl*>(st) != nullptr) {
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
            if (typeDependsOnTParam(typeDependsOnTParam, vd->richType)
                || isExprDependent(vd->initializer, depExprNames)) {
                depExprNames.insert(vd->name);
            }
            return checkExpr(checkExpr, vd->initializer);
        }
        if (const auto* rs = dynamic_cast<const ReturnStmt*>(st)) {
            return checkExpr(checkExpr, rs->value);
        }
        if (const auto* es = dynamic_cast<const ExprStmt*>(st)) {
            return checkExpr(checkExpr, es->expr);
        }
        if (const auto* ifs = dynamic_cast<const IfStmt*>(st)) {
            return selfStmt(selfStmt, ifs->init) && checkExpr(checkExpr, ifs->condition) && selfStmt(selfStmt, ifs->thenBranch) && selfStmt(selfStmt, ifs->elseBranch);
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
                    retBind[rit->second->params[0].name] = cloned->richType;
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
    cf->isNoDiscard = tmplFn->isNoDiscard;
    cf->isNoReturn = tmplFn->isNoReturn;
    cf->isDeprecated = tmplFn->isDeprecated;
    cf->isWeak = tmplFn->isWeak;
    cf->isMemberMethod = true;
    cf->ownerStruct = receiverStruct;
    cf->scopeNamespaces = td->scopeNamespaces;
    cf->isDeclarationOnly = tmplFn->isDeclarationOnly;
    cf->isDeleted = tmplFn->isDeleted;
    cf->isDefaulted = tmplFn->isDefaulted;
    cf->isVariadic = tmplFn->isVariadic;
    cf->isTemplateInstantiation = true;
    cf->templateDefFileId = td->location.fileId;
    cf->templateDefOffset = td->location.offset;
    cf->templateBaseName = tmplFn->qualifiedName.empty() ? tmplFn->name : tmplFn->qualifiedName;
    cf->templateReturnPattern = tmplFn->returnRichType;
    for (const ParamDecl& tp : tmplFn->params) {
        cf->templateParamPatterns.push_back(tp.richType);
    }
    for (const TemplateParam& tpar : td->params) {
        cf->templateParamNames.push_back(tpar.name);
        if (!tpar.isTypeParam && !tpar.isTemplateTemplate) {
            Type nt = tpar.nonType;
            nt.hasConstVal = true;
            const auto vit = valBindings.find(tpar.name);
            nt.constVal = (vit != valBindings.end()) ? vit->second : 0;
            cf->templateArgs.push_back(std::move(nt));
        } else {
            const auto tit = typeBindings.find(tpar.name);
            cf->templateArgs.push_back(tit != typeBindings.end() ? tit->second : Type::fromTypeKind(TypeKind::Int32));
        }
    }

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

} // namespace compiler
