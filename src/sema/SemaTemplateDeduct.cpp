/**
 * @file SemaTemplateDeduct.cpp
 * @brief C++23 template argument deduction, pattern matching, pack expansion, cloning, and partial ordering.
 */
#include "SemaTemplateInternal.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <functional>
#include <memory>
#include <unordered_set>

namespace compiler {

namespace sema_template_detail {

    /** @satisfies REQ-CPP23-13-03 */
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

    /** @satisfies REQ-CPP23-13-03 */
    std::string formatTypeKey(const Type& t)
    {
        if (t.base == BaseTypeKind::TemplateParam) {
            return t.structName;
        }
        if (t.decltypeExpr != nullptr) {
            return "decltype#" + std::to_string(reinterpret_cast<uintptr_t>(t.decltypeExpr));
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
            if (t.canonicalType.isValid()) {
                s.push_back('#');
                s.append(std::to_string(t.canonicalType.id));
            }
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

    /** @satisfies REQ-CPP23-13-03 */
    std::string stripTemplateSpecializationSuffix(const std::string& instName)
    {
        const size_t pos = instName.find('<');
        return (pos == std::string::npos) ? instName : instName.substr(0, pos);
    }

    /** @satisfies REQ-CPP23-13-03 */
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

    /** @satisfies REQ-CPP23-13-03 */
    int64_t parseNonTypeInt(const Type& arg)
    {
        int64_t val = 0;
        return tryParseNonTypeInt(arg.structName, val) ? val : 0;
    }

    /** @satisfies REQ-CPP23-13-03 */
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

    /** @satisfies REQ-CPP23-13-03 */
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

    /** @satisfies REQ-CPP23-13-03 */
    std::vector<Type> expandTypeList(
        const std::vector<Type>& patternArgs,
        const std::unordered_map<std::string, Type>& typeBindings,
        const PackBindings* packs,
        const std::unordered_map<std::string, int64_t>* valBindings,
        TranslationUnit* owner)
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

    /** @satisfies REQ-CPP23-13-03 */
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

    /** @satisfies REQ-CPP23-13-03 */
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
                    if (out.pointerDepth > 0) {
                        // [ISO/IEC 14882:2024 §9.3.4.3] `const T*` with `T = U*` preserves U's pointee qualifiers.
                        out.isConst = t.isConst;
                        out.isVolatile = t.isVolatile;
                    } else {
                        out.isPointeeConst = out.isPointeeConst || out.isConst || t.isPointeeConst;
                        out.isPointeeVolatile = out.isPointeeVolatile || out.isVolatile || t.isPointeeVolatile;
                        out.isConst = t.isConst;
                        out.isVolatile = t.isVolatile;
                    }
                    out.pointerDepth = static_cast<uint8_t>(out.pointerDepth + t.pointerDepth);
                } else if (out.pointerDepth > 0 && t.isReference) {
                    // [ISO/IEC 14882:2024 §9.3.4.3] `const T&` with `T = U*` is `U* const&` (top-level const pointer, not const pointee).
                    out.isConst = out.isConst || t.isConst || t.isPointeeConst;
                    out.isVolatile = out.isVolatile || t.isVolatile || t.isPointeeVolatile;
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
        if (t.decltypeExpr != nullptr && owner != nullptr) {
            static const std::unordered_map<std::string, int64_t> emptyVals;
            out.decltypeExpr = cloneExpr(
                t.decltypeExpr,
                typeBindings,
                valBindings != nullptr ? *valBindings : emptyVals,
                owner,
                packs);
            out.isDecltypeParenthesized = t.isDecltypeParenthesized;
        }
        resolveArrayBound(out);
        // [ISO/IEC 14882:2024 §13.9.2] Substitute template parameters inside canonical function and member-pointer types.
        if (out.canonicalType.isValid() && owner != nullptr && owner->typeSystem != nullptr) {
            TypeSystem& ts = *owner->typeSystem;
            auto substQualType = [&](auto&& self, QualType qt, bool& changed) -> QualType {
                if (!qt.isValid()) {
                    return qt;
                }
                const TypeNode node = ts.nodeOf(qt.id);
                if (node.kind == TypeNodeKind::Pointer) {
                    bool innerChanged = false;
                    const QualType sub = self(self, node.pointee, innerChanged);
                    if (innerChanged) {
                        changed = true;
                        return ts.getPointerTo(sub, qt.quals);
                    }
                    return qt;
                }
                if (node.kind == TypeNodeKind::LValueRef) {
                    bool innerChanged = false;
                    const QualType sub = self(self, node.pointee, innerChanged);
                    if (innerChanged) {
                        changed = true;
                        return ts.getLValueRefTo(sub);
                    }
                    return qt;
                }
                if (node.kind == TypeNodeKind::RValueRef) {
                    bool innerChanged = false;
                    const QualType sub = self(self, node.pointee, innerChanged);
                    if (innerChanged) {
                        changed = true;
                        return ts.getRValueRefTo(sub);
                    }
                    return qt;
                }
                if (node.kind == TypeNodeKind::Array) {
                    bool innerChanged = false;
                    const QualType sub = self(self, node.elementType, innerChanged);
                    if (innerChanged) {
                        changed = true;
                        return ts.getArrayOf(sub, node.arrayLength, node.arrayLengthParam);
                    }
                    return qt;
                }
                if (node.kind == TypeNodeKind::Function) {
                    Type retLeg = ts.toLegacyType(node.returnType);
                    retLeg.canonicalType = QualType { };
                    const Type retSub = substituteType(retLeg, typeBindings, packs, valBindings, owner);
                    const QualType newRet = ts.internLegacyType(retSub);
                    std::vector<QualType> newParams;
                    newParams.reserve(node.paramTypes.size());
                    for (const QualType pQt : node.paramTypes) {
                        Type pLeg = ts.toLegacyType(pQt);
                        pLeg.canonicalType = QualType { };
                        if (pLeg.isPackExpansion && packs != nullptr) {
                            const std::string packName = findTypePackName(pLeg, *packs);
                            if (const auto pit = packs->typePacks.find(packName); pit != packs->typePacks.end()) {
                                for (const Type& elem : pit->second) {
                                    auto localTypes = typeBindings;
                                    localTypes[packName] = elem;
                                    Type item = pLeg;
                                    item.isPackExpansion = false;
                                    newParams.push_back(ts.internLegacyType(
                                        substituteType(item, localTypes, packs, valBindings, owner)));
                                }
                                continue;
                            }
                        }
                        const Type pSub = substituteType(pLeg, typeBindings, packs, valBindings, owner);
                        newParams.push_back(ts.internLegacyType(pSub));
                    }
                    if (newRet != node.returnType || newParams != node.paramTypes) {
                        changed = true;
                        return ts.getFunctionType(
                            newRet, std::move(newParams), node.isVariadic, node.isNoexcept, node.methodQuals, node.refQual);
                    }
                    return qt;
                }
                if (node.kind == TypeNodeKind::MemberPointer) {
                    Type clsLeg = ts.toLegacyType(node.classType);
                    Type memLeg = ts.toLegacyType(node.memberType);
                    clsLeg.canonicalType = QualType { };
                    memLeg.canonicalType = QualType { };
                    const QualType newCls = ts.internLegacyType(substituteType(clsLeg, typeBindings, packs, valBindings, owner));
                    const QualType newMem = ts.internLegacyType(substituteType(memLeg, typeBindings, packs, valBindings, owner));
                    if (newCls != node.classType || newMem != node.memberType) {
                        changed = true;
                        return ts.getMemberPointerTo(newCls, newMem, qt.quals);
                    }
                    return qt;
                }
                if (node.kind == TypeNodeKind::Dependent || node.kind == TypeNodeKind::TemplateParam
                    || node.kind == TypeNodeKind::Record || node.kind == TypeNodeKind::TemplateSpec) {
                    Type leg = ts.toLegacyType(qt);
                    leg.canonicalType = QualType { };
                    const Type sub = substituteType(leg, typeBindings, packs, valBindings, owner);
                    if (!(sub == leg)) {
                        changed = true;
                        return ts.internLegacyType(sub);
                    }
                }
                return qt;
            };
            bool qtChanged = false;
            const QualType newQt = substQualType(substQualType, out.canonicalType, qtChanged);
            if (qtChanged) {
                out.canonicalType = newQt;
            }
        }
        return out;
    }

    /** @satisfies REQ-CPP23-13-03 */
    size_t findTemplateParamIndex(const std::vector<TemplateParam>& params, const std::string& name)
    {
        for (size_t i = 0; i < params.size(); ++i) {
            if (params[i].name == name) {
                return i;
            }
        }
        return params.size();
    }

    /** @satisfies REQ-CPP23-13-03 */
    bool matchPatternType(
        const Type& pattern,
        const Type& concrete,
        const std::vector<TemplateParam>& params,
        std::unordered_map<std::string, Type>& outBindings,
        const std::unordered_map<std::string, StructDecl*>* structs,
        const TypeSystem* typeSystem)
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
                } else if (cBase != pattern.structName && !cBase.ends_with("::" + pattern.structName)) {
                    return false;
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

    // Exposed in sema_template_detail for SemaTemplateInstantiate.cpp.

    /** @satisfies REQ-CPP23-13-03 */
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
    /** @satisfies REQ-CPP23-13-03 */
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

    /** @satisfies REQ-CPP23-13-03 */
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
    /** @satisfies REQ-CPP23-13-03 */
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
    /** @satisfies REQ-CPP23-13-03 */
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

    /** @satisfies REQ-CPP23-13-03 */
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
                    auto parseU64Safe = [](std::string_view sv, uint64_t& out) -> bool {
                        if (sv.empty()) {
                            return false;
                        }
                        const char* begin = sv.data();
                        const char* end = begin + sv.size();
                        const auto res = std::from_chars(begin, end, out);
                        return res.ec == std::errc { } && res.ptr == end;
                    };
                    auto parseI64Safe = [](std::string_view sv, int64_t& out) -> bool {
                        if (sv.empty()) {
                            return false;
                        }
                        const char* begin = sv.data();
                        const char* end = begin + sv.size();
                        const auto res = std::from_chars(begin, end, out);
                        return res.ec == std::errc { } && res.ptr == end;
                    };
                    // [ISO/IEC 14882:2024 §13.4.3] Materialize floating-point and structural class NTTPs.
                    if (sym.starts_with("__nttp_f:") && sym.size() > 10u) {
                        const bool isF32 = (sym.back() == 'f');
                        uint64_t bits = 0u;
                        parseU64Safe(std::string_view(sym).substr(9u, sym.size() - 10u), bits);
                        auto fl = std::make_unique<FloatLiteralExpr>();
                        fl->location = ref->location;
                        fl->value = std::bit_cast<double>(bits);
                        fl->isFloat32 = isF32;
                        fl->richType = Type::fromTypeKind(isF32 ? TypeKind::Float32 : TypeKind::Float64);
                        fl->inferredType = fl->richType.toTypeKind();
                        return keep(std::move(fl));
                    }
                    if (sym.starts_with("__nttp_s:") || sym.starts_with("__nttp_a:") || sym == "__nttp_null") {
                        std::function<Expr*(const std::string&)> parseNttp = [&](const std::string& text) -> Expr* {
                            if (text == "__nttp_null") {
                                auto nl = std::make_unique<NullLiteralExpr>();
                                nl->location = ref->location;
                                nl->richType.base = BaseTypeKind::NullPtr;
                                return keep(std::move(nl));
                            }
                            if (text.starts_with("__nttp_f:") && text.size() > 10u) {
                                const bool isF32 = (text.back() == 'f');
                                uint64_t bits = 0u;
                                parseU64Safe(std::string_view(text).substr(9u, text.size() - 10u), bits);
                                auto fl = std::make_unique<FloatLiteralExpr>();
                                fl->location = ref->location;
                                fl->value = std::bit_cast<double>(bits);
                                fl->isFloat32 = isF32;
                                fl->richType = Type::fromTypeKind(isF32 ? TypeKind::Float32 : TypeKind::Float64);
                                fl->inferredType = fl->richType.toTypeKind();
                                return keep(std::move(fl));
                            }
                            if (text.starts_with("__nttp_a:{")) {
                                const size_t brace = text.find('{');
                                const size_t endBrace = text.rfind('}');
                                if (brace != std::string::npos && endBrace != std::string::npos && endBrace >= brace) {
                                    auto il = std::make_unique<InitListExpr>();
                                    il->location = ref->location;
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
                                        if (!entry.empty()) {
                                            il->elements.push_back(parseNttp(entry));
                                        }
                                        pos = end + 1u;
                                    }
                                    return keep(std::move(il));
                                }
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
                            int64_t val = 0;
                            parseI64Safe(text, val);
                            il->value = val;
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
            n->scopeDecltypeExpr = cloneExpr(qref->scopeDecltypeExpr, typeBindings, valBindings, owner, packBindings);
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
            // [ISO/IEC 14882:2024 §13.9.2] Substitute dependent type-id in functional cast / braced-init T{...}.
            if (!il->typeName.empty() && il->templateArgs.empty()) {
                if (const auto tit = typeBindings.find(il->typeName); tit != typeBindings.end()) {
                    const Type sub = substituteType(tit->second, typeBindings, packBindings, &valBindings, owner);
                    if (sub.base == BaseTypeKind::Struct && !sub.isPointer() && !sub.isReference && !sub.isArray()) {
                        n->typeName = sub.structName;
                        n->templateArgs = sub.templateArgs;
                    } else if (!sub.isReference && !sub.isArray() && (n->elements.empty() || n->elements.size() == 1u)) {
                        // [ISO/IEC 14882:2024 §7.6.1.4] Materialize scalar/pointer T{} or T{e} as a typed value expression
                        // so overload resolution does not mistake it for an untyped braced-init-list.
                        Expr* inner = nullptr;
                        if (n->elements.size() == 1u) {
                            inner = n->elements[0];
                        } else if (sub.isPointer()) {
                            auto nl = std::make_unique<NullLiteralExpr>();
                            nl->location = il->location;
                            nl->richType.base = BaseTypeKind::NullPtr;
                            nl->inferredType = TypeKind::Int64;
                            inner = keep(std::move(nl));
                        } else if (sub.base == BaseTypeKind::Bool) {
                            auto bl = std::make_unique<BoolLiteralExpr>();
                            bl->location = il->location;
                            bl->value = false;
                            bl->richType = sub;
                            bl->inferredType = TypeKind::Bool;
                            inner = keep(std::move(bl));
                        } else if (sub.isFloatingPoint()) {
                            auto fl = std::make_unique<FloatLiteralExpr>();
                            fl->location = il->location;
                            fl->value = 0.0;
                            fl->isFloat32 = (sub.base == BaseTypeKind::Float32);
                            fl->richType = sub;
                            fl->inferredType = sub.toTypeKind();
                            inner = keep(std::move(fl));
                        } else {
                            auto zl = std::make_unique<IntLiteralExpr>();
                            zl->location = il->location;
                            zl->value = 0;
                            zl->richType = sub;
                            zl->inferredType = sub.toTypeKind();
                            inner = keep(std::move(zl));
                        }
                        auto cast = std::make_unique<CastExpr>();
                        cast->location = il->location;
                        cast->kind = CastKind::Static;
                        cast->targetType = sub;
                        cast->expr = inner;
                        cast->richType = sub;
                        cast->inferredType = sub.toTypeKind();
                        return keep(std::move(cast));
                    } else {
                        n->typeName.clear();
                    }
                    n->richType = sub;
                    n->inferredType = sub.toTypeKind();
                }
            } else if (il->richType.base == BaseTypeKind::TemplateParam) {
                n->richType = substituteType(il->richType, typeBindings, packBindings, &valBindings, owner);
                n->inferredType = n->richType.toTypeKind();
            }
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
                p.placeholderConstraint = cloneExpr(p.placeholderConstraint, typeBindings, valBindings, owner, &lamPacks);
            }
            n->templateRequiresClause = cloneExpr(lam->templateRequiresClause, typeBindings, valBindings, owner, &lamPacks);
            n->trailingRequiresClause = cloneExpr(lam->trailingRequiresClause, typeBindings, valBindings, owner, &lamPacks);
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

    /** @satisfies REQ-CPP23-13-03 */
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

    /** @satisfies REQ-CPP23-13-03 */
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

    namespace {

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

    } // namespace

    /** @satisfies REQ-CPP23-13-03 */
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
        bool inTemplateArgList)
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
            // [ISO/IEC 14882:2024 §13.10.3.2] Expand alias template-ids (e.g. sys_time<D>) before matching.
            if (allTemplates != nullptr && !tpNames.contains(pt.structName)) {
                const size_t ptSep = pt.structName.rfind("::");
                const std::string ptLeaf = (ptSep == std::string::npos) ? pt.structName : pt.structName.substr(ptSep + 2);
                const TemplateDecl* aliasTd = nullptr;
                for (const TemplateDecl* candTd : *allTemplates) {
                    if (candTd == nullptr || candTd->templatedAlias == nullptr
                        || candTd->isExplicitSpecialization || candTd->isPartialSpecialization) {
                        continue;
                    }
                    if (candTd->qualifiedName == pt.structName || candTd->name == pt.structName
                        || candTd->qualifiedName.ends_with("::" + pt.structName)
                        || (ptSep == std::string::npos && candTd->name == ptLeaf)) {
                        if (candTd->params.size() == pt.templateArgs.size()) {
                            aliasTd = candTd;
                            break;
                        }
                    }
                }
                if (aliasTd != nullptr) {
                    std::unordered_map<std::string, Type> aTypes;
                    for (size_t i = 0; i < aliasTd->params.size(); ++i) {
                        aTypes[aliasTd->params[i].name] = pt.templateArgs[i];
                    }
                    Type expanded = substituteType(aliasTd->templatedAlias->targetType, aTypes);
                    expanded.pointerDepth = static_cast<uint8_t>(expanded.pointerDepth + pt.pointerDepth);
                    expanded.isReference = expanded.isReference || pt.isReference;
                    expanded.isRvalueRef = expanded.isRvalueRef || pt.isRvalueRef;
                    expanded.isConst = expanded.isConst || pt.isConst;
                    expanded.isPointeeConst = expanded.isPointeeConst || pt.isPointeeConst;
                    if (expanded.structName != pt.structName) {
                        return deducePatternAgainstArgType(
                            expanded,
                            argType,
                            isLValueArg,
                            fnParams,
                            typeParamNames,
                            tpNames,
                            deducedMap,
                            structs,
                            allTemplates,
                            inTemplateArgList);
                    }
                }
            }
            if (argType.base != BaseTypeKind::Struct || structs == nullptr) {
                return false;
            }
            if (pt.pointerDepth != argType.pointerDepth) {
                return false;
            }
            const auto sit = structs->find(argType.structName);
            if (sit == structs->end() || sit->second == nullptr) {
                return false;
            }
            const StructDecl* argSd = sit->second;
            const std::string argBase = stripTemplateSpecializationSuffix(argSd->qualifiedName);
            if (!tpNames.contains(pt.structName) && argBase != pt.structName
                && !argBase.ends_with("::" + pt.structName)) {
                // [ISO/IEC 14882:2024 §13.10.3.6/4.3] Deduce template arguments from a unique base class of a function parameter.
                if (inTemplateArgList) {
                    return false;
                }
                const StructDecl* matchedBase = nullptr;
                std::vector<const StructDecl*> basesToCheck;
                if (!argSd->baseSubobjects.empty()) {
                    for (const BaseSubobjectInfo& sub : argSd->baseSubobjects) {
                        if (const auto bsit = structs->find(sub.baseQualifiedName);
                            bsit != structs->end() && bsit->second != nullptr) {
                            basesToCheck.push_back(bsit->second);
                        }
                    }
                } else {
                    for (const BaseClassSpec& bs : argSd->bases) {
                        if (const auto bsit = structs->find(bs.baseName);
                            bsit != structs->end() && bsit->second != nullptr) {
                            basesToCheck.push_back(bsit->second);
                        }
                    }
                }
                for (const StructDecl* bSd : basesToCheck) {
                    const std::string bBase = stripTemplateSpecializationSuffix(bSd->qualifiedName);
                    if (bBase != pt.structName && !bBase.ends_with("::" + pt.structName)) {
                        continue;
                    }
                    bool baseArityOk = (bSd->templateSpecArgs.size() == pt.templateArgs.size());
                    if (!baseArityOk && pt.templateArgs.size() < bSd->templateSpecArgs.size() && allTemplates != nullptr) {
                        // [ISO/IEC 14882:2024 §13.10.3.2] Allow omitted defaulted trailing class-template arguments during pattern deduction.
                        for (const TemplateDecl* candTd : *allTemplates) {
                            if (candTd != nullptr && candTd->templatedStruct != nullptr
                                && !candTd->isExplicitSpecialization && !candTd->isPartialSpecialization
                                && (candTd->qualifiedName == bBase || candTd->name == bBase)) {
                                if (pt.templateArgs.size() < candTd->params.size()
                                    && (candTd->params[pt.templateArgs.size()].hasDefault
                                        || candTd->params[pt.templateArgs.size()].isParameterPack)) {
                                    baseArityOk = true;
                                }
                                break;
                            }
                        }
                    }
                    if (!baseArityOk) {
                        continue;
                    }
                    if (matchedBase != nullptr && matchedBase != bSd) {
                        return false;
                    }
                    matchedBase = bSd;
                }
                if (matchedBase == nullptr) {
                    return false;
                }
                Type baseArgType = argType;
                baseArgType.structName = matchedBase->qualifiedName;
                return deducePatternAgainstArgType(
                    pt,
                    baseArgType,
                    isLValueArg,
                    fnParams,
                    typeParamNames,
                    tpNames,
                    deducedMap,
                    structs,
                    allTemplates,
                    false);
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
            if (argSd->templateSpecArgs.size() != pt.templateArgs.size()) {
                // [ISO/IEC 14882:2024 §13.10.3.2] Allow omitted defaulted trailing class-template arguments during pattern deduction.
                const bool hasDefaultedTail = pt.templateArgs.size() < argSd->templateSpecArgs.size()
                    && argPrimaryTmpl != nullptr
                    && pt.templateArgs.size() < argPrimaryTmpl->params.size()
                    && (argPrimaryTmpl->params[pt.templateArgs.size()].hasDefault
                        || argPrimaryTmpl->params[pt.templateArgs.size()].isParameterPack);
                if (!hasDefaultedTail) {
                    return false;
                }
            }
            if (tpNames.contains(pt.structName)) {
                Type ttType;
                ttType.base = BaseTypeKind::Struct;
                ttType.structName = argBase;
                if (!recordBinding(pt.structName, std::move(ttType))) {
                    return false;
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
            argType.arrayLength = 0;
            argType.isUnboundedArray = false;
            argType.arrayLengthParam.clear();
            argType.canonicalType = QualType { };
        }

        const bool allowedName = inTemplateArgList ? tpNames.contains(pt.structName) : typeParamNames.contains(pt.structName);
        if ((pt.base != BaseTypeKind::TemplateParam && pt.base != BaseTypeKind::Struct) || !allowedName) {
            if (!inTemplateArgList && pt.base == BaseTypeKind::Struct && !pt.isPointer()
                && argType.base != BaseTypeKind::Struct && structs != nullptr) {
                const StructDecl* paramSd = nullptr;
                if (const auto pit = structs->find(pt.structName); pit != structs->end()) {
                    paramSd = pit->second;
                } else if (pt.structName.find("::") == std::string::npos) {
                    if (const auto sit = structs->find("std::" + pt.structName); sit != structs->end()) {
                        paramSd = sit->second;
                    }
                }
                if (paramSd != nullptr && !paramSd->isForwardDecl) {
                    bool hasConvertingCtor = false;
                    for (const FunctionDecl* m : paramSd->methods) {
                        if (m != nullptr && m->isConstructor && !m->isExplicit && !m->isDeleted
                            && m->params.size() == 1u && m->params[0].richType.base != BaseTypeKind::Struct) {
                            hasConvertingCtor = true;
                            break;
                        }
                    }
                    if (!hasConvertingCtor) {
                        return false;
                    }
                }
            }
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
        // [ISO/IEC 14882:2024 §13.10.3.2] Strip top-level cv-qualifiers only on function parameters, not template arguments.
        if (!inTemplateArgList && !pt.isReference && pt.pointerDepth == 0) {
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
        if (!inTemplateArgList && !pt.isReference && pt.pointerDepth == 0 && argType.isArray()) {
            argType.arrayLength = 0;
            argType.canonicalType = QualType { };
            argType.pointerDepth = 1;
            argType.isPointeeConst = argType.isPointeeConst || argType.isConst;
            argType.isConst = false;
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
            // [ISO/IEC 14882:2024 §13.10.3.2] For `const T&` with pointer arg `const U*`, keep pointee const on T.
            argType.isConst = false;
            if (argType.pointerDepth == 0) {
                argType.isPointeeConst = false;
            }
        }
        return recordBinding(pt.structName, std::move(argType));
    }

    /** @satisfies REQ-CPP23-13-03 */
    bool deduceFunctionTemplateFromTypes(
        const TemplateDecl* td,
        const std::vector<Type>& explicitArgs,
        const std::vector<Type>& argTypes,
        const std::vector<bool>& argLValues,
        std::vector<Type>& outTemplateArgs,
        const std::unordered_map<std::string, StructDecl*>* structs,
        const std::vector<TemplateDecl*>* allTemplates)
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

    /** @satisfies REQ-CPP23-13-03 */
    bool deduceFunctionTemplateArgs(
        const TemplateDecl* td,
        const std::vector<Type>& explicitArgs,
        const std::vector<Expr*>& callArgs,
        std::vector<Type>& outTemplateArgs,
        const std::unordered_map<std::string, StructDecl*>* structs,
        const std::vector<TemplateDecl*>* allTemplates)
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

    /** @satisfies REQ-CPP23-13-03 */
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
            } else if (!srcTemplate->params[i].isTypeParam) {
                Type nttp;
                nttp.base = BaseTypeKind::TemplateParam;
                nttp.structName = std::to_string(1000u + i);
                synthBindings[srcTemplate->params[i].name] = std::move(nttp);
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

    /** @satisfies REQ-CPP23-13-03 */
    bool isMoreSpecializedFunctionTemplate(
        const TemplateDecl* lhs,
        const TemplateDecl* rhs,
        const std::unordered_map<std::string, StructDecl*>* structs)
    {
        const bool rhsFromLhs = canDeduceTemplateFromTemplate(lhs, rhs, structs);
        const bool lhsFromRhs = canDeduceTemplateFromTemplate(rhs, lhs, structs);
        if (rhsFromLhs != lhsFromRhs) {
            return rhsFromLhs;
        }
        // [ISO/IEC 14882:2024 §13.10.3.5/9] Prefer array-ref and more cv-qualified reference parameters on ties.
        if (rhsFromLhs && lhsFromRhs && lhs->templatedFunction != nullptr && rhs->templatedFunction != nullptr
            && lhs->templatedFunction->params.size() == rhs->templatedFunction->params.size()) {
            int score = 0;
            for (size_t i = 0; i < lhs->templatedFunction->params.size(); ++i) {
                const Type& lp = lhs->templatedFunction->params[i].richType;
                const Type& rp = rhs->templatedFunction->params[i].richType;
                const bool lArr = !lp.arrayLengthParam.empty() || lp.arrayLength > 0;
                const bool rArr = !rp.arrayLengthParam.empty() || rp.arrayLength > 0;
                if (lArr != rArr) {
                    score += lArr ? 2 : -2;
                }
                if (lp.isReference && rp.isReference) {
                    const bool lConst = lp.isPointeeConst || lp.isConst;
                    const bool rConst = rp.isPointeeConst || rp.isConst;
                    if (lConst != rConst) {
                        score += lConst ? 1 : -1;
                    }
                }
            }
            return score > 0;
        }
        return false;
    }

    /** @satisfies REQ-CPP23-13-03 */
    bool isMoreSpecializedPartialSpec(
        const TemplateDecl* lhs,
        const TemplateDecl* rhs,
        const std::unordered_map<std::string, StructDecl*>* structs)
    {
        if (lhs == nullptr || rhs == nullptr) {
            return false;
        }
        const bool lhsPack = !lhs->specializationArgs.empty() && lhs->specializationArgs.back().isPackExpansion;
        const bool rhsPack = !rhs->specializationArgs.empty() && rhs->specializationArgs.back().isPackExpansion;
        // [ISO/IEC 14882:2024 §13.7.6.2] Non-variadic fixed-arity partial spec is more specialized than trailing pack.
        if (!lhsPack && rhsPack && lhs->specializationArgs.size() + 1u == rhs->specializationArgs.size()) {
            const size_t n = lhs->specializationArgs.size();
            std::unordered_map<std::string, Type> synthMap;
            PackBindings synthPacks;
            for (size_t i = 0; i < lhs->params.size(); ++i) {
                Type u;
                u.base = BaseTypeKind::Struct;
                u.structName = "__po_spec_" + std::to_string(i);
                synthMap[lhs->params[i].name] = u;
            }
            std::unordered_map<std::string, Type> dstBinds;
            bool prefixMatches = true;
            for (size_t i = 0; i < n; ++i) {
                const Type concreteArg = substituteType(lhs->specializationArgs[i], synthMap, &synthPacks);
                if (!matchPatternType(rhs->specializationArgs[i], concreteArg, rhs->params, dstBinds, structs)) {
                    prefixMatches = false;
                    break;
                }
            }
            if (prefixMatches) {
                return true;
            }
        }
        if (lhsPack && !rhsPack && rhs->specializationArgs.size() + 1u == lhs->specializationArgs.size()) {
            return false;
        }
        if (lhs->specializationArgs.size() != rhs->specializationArgs.size()) {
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

    /** @satisfies REQ-CPP23-13-03 */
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

    /** @satisfies REQ-CPP23-13-03 */
    bool hasDependentFailure(const Type& t)
    {
        if (t.structName.starts_with("__dependent_failure::")) {
            return true;
        }
        for (const Type& arg : t.templateArgs) {
            if (hasDependentFailure(arg)) {
                return true;
            }
        }
        return false;
    }

    /** @satisfies REQ-CPP23-13-03 */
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

} // namespace sema_template_detail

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

Expr* Sema::cloneSubstitutedExpr(
    const Expr* expr,
    const std::unordered_map<std::string, Type>& typeBindings,
    const std::unordered_map<std::string, int64_t>& valBindings)
{
    return cloneExpr(expr, typeBindings, valBindings, tu_);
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

    while (indexedFuncTemplateCount_ < templates_.size()) {
        TemplateDecl* td = templates_[indexedFuncTemplateCount_++];
        if (td == nullptr || td->templatedFunction == nullptr) {
            continue;
        }
        funcTemplatesByName_[td->name].push_back(td);
        if (!td->qualifiedName.empty() && td->qualifiedName != td->name) {
            funcTemplatesByName_[td->qualifiedName].push_back(td);
        }
        if (td->templatedFunction->isConstructor) {
            funcTemplatesByName_["__ctor"].push_back(td);
        }
    }
    const size_t leafSep = lookupName.rfind("::");
    const std::string leafKey = (leafSep == std::string::npos) ? lookupName : lookupName.substr(leafSep + 2);
    if (!funcTemplatesByName_.contains(leafKey) && !funcTemplatesByName_.contains(lookupName)) {
        return false;
    }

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
    // [ISO/IEC 14882:2024 §6.5.2] Prefer enclosing class member function templates before unqualified namespace lookup.
    const std::string activeStructMemberName = (!activeStruct_.empty() && lookupName.find("::") == std::string::npos)
        ? (activeStruct_ + "::" + lookupName)
        : std::string { };
    if (!activeStructMemberName.empty()) {
        searchNames.push_back(activeStructMemberName);
    }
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
        // [ISO/IEC 14882:2024 §9.9] Include function templates imported via using-declarations.
        if (tu_ != nullptr && lookupName.find("::") == std::string::npos) {
            for (const UsingDecl* ud : tu_->usingDecls) {
                if (ud == nullptr || ud->isDirective || ud->isTypeAlias || ud->name != lookupName || ud->scopes.empty()) {
                    continue;
                }
                std::string prefix;
                for (size_t i = 0; i < ud->scopes.size(); ++i) {
                    if (i > 0) {
                        prefix.append("::");
                    }
                    prefix.append(ud->scopes[i]);
                }
                const std::string directCand = prefix + "::" + ud->name;
                if (std::find(searchNames.begin(), searchNames.end(), directCand) == searchNames.end()) {
                    searchNames.push_back(directCand);
                }
                std::string encPrefix;
                for (size_t i = 0; i < ud->enclosingNamespaces.size(); ++i) {
                    if (i > 0) {
                        encPrefix.append("::");
                    }
                    encPrefix.append(ud->enclosingNamespaces[i]);
                }
                if (!encPrefix.empty()) {
                    const std::string relCand = encPrefix + "::" + directCand;
                    if (std::find(searchNames.begin(), searchNames.end(), relCand) == searchNames.end()) {
                        searchNames.push_back(relCand);
                    }
                }
            }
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

    // [ISO/IEC 14882:2024 §13.8.4.2] Phase-1 definition-point visibility for unqualified template calls.
    const bool enforcePhase1DefPoint = lookupName.find("::") == std::string::npos
        && activeFuncDecl_ != nullptr
        && activeFuncDecl_->isTemplateInstantiation
        && activeFuncDecl_->templateDefOffset > 0u;
    std::unordered_set<std::string> adlNamespaces;
    if (enforcePhase1DefPoint) {
        for (const Expr* arg : callArgs) {
            if (arg != nullptr && (arg->richType.base == BaseTypeKind::Struct || arg->richType.base == BaseTypeKind::Enum)) {
                const size_t sep = arg->richType.structName.rfind("::");
                adlNamespaces.insert(sep == std::string::npos ? std::string { } : arg->richType.structName.substr(0, sep));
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
        const auto bucketIt = funcTemplatesByName_.find(candName);
        if (bucketIt == funcTemplatesByName_.end()) {
            continue;
        }
        const size_t beforeCount = rawCands.size();
        for (TemplateDecl* td : bucketIt->second) {
            if (td == nullptr || td->templatedFunction == nullptr || seenTds.contains(td)) {
                continue;
            }
            if (td->templatedFunction->isConstructor && candName.find("::__ctor") == std::string::npos) {
                continue;
            }
            if (td->qualifiedName != candName && td->name != candName) {
                continue;
            }
            if (enforcePhase1DefPoint && td->templatedFunction->ownerStruct.empty()) {
                const uint32_t defFile = activeFuncDecl_->templateDefFileId;
                const uint32_t defOff = activeFuncDecl_->templateDefOffset;
                if (td->location.fileId == defFile && td->location.offset > defOff) {
                    bool hasEarlierDecl = false;
                    for (const TemplateDecl* other : bucketIt->second) {
                        if (other != nullptr && other->qualifiedName == td->qualifiedName
                            && (other->location.fileId != defFile || other->location.offset <= defOff)) {
                            hasEarlierDecl = true;
                            break;
                        }
                    }
                    std::string tdNs;
                    for (size_t i = 0; i < td->scopeNamespaces.size(); ++i) {
                        if (i > 0u) {
                            tdNs.append("::");
                        }
                        tdNs.append(td->scopeNamespaces[i]);
                    }
                    if (!hasEarlierDecl && !adlNamespaces.contains(tdNs)) {
                        continue;
                    }
                }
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
        if (!activeStructMemberName.empty() && candName == activeStructMemberName && rawCands.size() > beforeCount) {
            break;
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
            // [ISO/IEC 14882:2024 §13.10.3.2] Check non-dependent parameter conversions before constraints.
            bool nonDepViable = true;
            if (cand.td->templatedFunction != nullptr) {
                for (size_t pi = 0; pi < cand.td->templatedFunction->params.size() && pi < callArgs.size(); ++pi) {
                    const ParamDecl& p = cand.td->templatedFunction->params[pi];
                    if (p.isPackExpansion) {
                        break;
                    }
                    const Type& pt = p.richType;
                    const bool isDependentParam = (pt.base == BaseTypeKind::TemplateParam)
                        || (pt.base == BaseTypeKind::Auto)
                        || pt.hasTemplateArgs || !pt.templateArgs.empty()
                        || !pt.memberTypeName.empty()
                        || pt.decltypeExpr != nullptr || pt.arrayLengthExpr != nullptr
                        || !pt.arrayLengthParam.empty()
                        || pt.base == BaseTypeKind::Function
                        || pt.base == BaseTypeKind::MemberPointer
                        || cTypes.contains(pt.structName);
                    if (isDependentParam || callArgs[pi] == nullptr) {
                        continue;
                    }
                    const Type resolvedParam = resolveType(pt, candTypeLookupNs);
                    if (resolvedParam.base == BaseTypeKind::TemplateParam) {
                        continue;
                    }
                    const ImplicitConversionSequence ics = buildICS(
                        callArgs[pi], callArgs[pi]->richType, resolvedParam, true, false, true);
                    if (!ics.isValid()) {
                        nonDepViable = false;
                        break;
                    }
                }
            }
            if (!nonDepViable) {
                continue;
            }
            const auto savedNs = activeNamespaces_;
            const std::string savedStruct = activeStruct_;
            if (!cand.td->scopeNamespaces.empty()) {
                activeNamespaces_ = cand.td->scopeNamespaces;
                if (cand.td->templatedFunction != nullptr && !cand.td->templatedFunction->ownerStruct.empty()) {
                    activeStruct_ = cand.td->templatedFunction->ownerStruct;
                }
            }
            // [ISO/IEC 14882:2024 §13.5.3] Expose deduced non-pack parameter names for trailing requires-clauses.
            scopes_.emplace_back();
            if (cand.td->templatedFunction != nullptr) {
                for (const ParamDecl& p : cand.td->templatedFunction->params) {
                    if (!p.isPackExpansion && !p.name.empty()) {
                        const Type pSub = substituteType(p.richType, cTypes, &cPacks, &cVals, tu_);
                        scopes_.back()[p.name] = resolveType(pSub, candTypeLookupNs);
                    }
                }
            }
            const bool constraintOk = satisfiesConstraint(cand.td->requiresClause, cTypes, cVals);
            scopes_.pop_back();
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
            &valBindings,
            tu_);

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
            if (tpar.isParameterPack) {
                // [Itanium C++ ABI §5.1.5] Expand variadic pack arguments so instantiations get distinct mangled symbols.
                if (!tpar.isTypeParam && !tpar.isTemplateTemplate) {
                    if (const auto vpit = packBindings.valPacks.find(tpar.name); vpit != packBindings.valPacks.end()) {
                        for (int64_t val : vpit->second) {
                            Type nt = tpar.nonType;
                            nt.hasConstVal = true;
                            nt.constVal = val;
                            cf->templateArgs.push_back(std::move(nt));
                        }
                    }
                } else if (const auto tpit = packBindings.typePacks.find(tpar.name); tpit != packBindings.typePacks.end()) {
                    for (const Type& elem : tpit->second) {
                        cf->templateArgs.push_back(elem);
                    }
                }
            } else if (!tpar.isTypeParam && !tpar.isTemplateTemplate) {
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
            if (!origMi.args.empty()) {
                // [ISO/IEC 14882:2024 §13.7.4] Expand parameter packs inside constructor mem-initializer arguments.
                mi.args = expandExprList(origMi.args, typeBindings, valBindings, &packBindings, tu_);
                mi.value = mi.args.empty() ? nullptr : mi.args[0];
            } else if (origMi.value != nullptr) {
                mi.value = cloneExpr(origMi.value, typeBindings, valBindings, tu_, &packBindings);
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

} // namespace compiler
