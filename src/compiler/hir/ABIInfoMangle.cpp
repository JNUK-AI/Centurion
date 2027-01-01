/**
 * @file ABIInfoMangle.cpp
 * @brief Itanium C++ ABI name, operator, template, and function symbol mangling.
 */
#include "ABIInfoInternal.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <type_traits>
#include <unordered_map>

/// @cond INTERNAL
namespace compiler::hir {

namespace {

struct StringCodePair {
    std::string_view key;
    std::string_view code;
};

struct BaseCodePair {
    compiler::parse::BaseTypeKind kind;
    std::string_view code;
};

constexpr std::array<StringCodePair, 29u> kOperatorCodes { {
    { "operator+", "pl" },
    { "operator-", "mi" },
    { "operator*", "ml" },
    { "operator/", "dv" },
    { "operator%", "rm" },
    { "operator==", "eq" },
    { "operator<=>", "ss" },
    { "operator=", "aS" },
    { "operator!=", "ne" },
    { "operator!", "nt" },
    { "operator bool", "cvb" },
    { "operator<", "lt" },
    { "operator<=", "le" },
    { "operator>", "gt" },
    { "operator>=", "ge" },
    { "operator[]", "ix" },
    { "operator()", "cl" },
    { "operator->", "pt" },
    { "operator++", "pp" },
    { "operator--", "mm" },
    { "operator+=", "pL" },
    { "operator-=", "mI" },
    { "operator*=", "mL" },
    { "operator/=", "dV" },
    { "operator%=", "rM" },
    { "operator co_await", "aw" },
    { "operator new", "nw" },
    { "operator new[]", "na" },
    { "operator delete", "dl" },
} };

constexpr std::array<StringCodePair, 9u> kTypeStringCodes { {
    { "int", "i" },
    { "long", "l" },
    { "unsigned int", "j" },
    { "unsigned long", "m" },
    { "double", "d" },
    { "float", "f" },
    { "bool", "b" },
    { "char", "c" },
    { "void", "v" },
} };

constexpr std::array<BaseCodePair, 19u> kBaseTypeCodes { {
    { compiler::parse::BaseTypeKind::Void, "v" },
    { compiler::parse::BaseTypeKind::Bool, "b" },
    { compiler::parse::BaseTypeKind::Int8, "a" },
    { compiler::parse::BaseTypeKind::UInt8, "h" },
    { compiler::parse::BaseTypeKind::Int16, "s" },
    { compiler::parse::BaseTypeKind::UInt16, "t" },
    { compiler::parse::BaseTypeKind::Int32, "i" },
    { compiler::parse::BaseTypeKind::UInt32, "j" },
    { compiler::parse::BaseTypeKind::Int64, "l" },
    { compiler::parse::BaseTypeKind::UInt64, "m" },
    { compiler::parse::BaseTypeKind::Float32, "f" },
    { compiler::parse::BaseTypeKind::Float64, "d" },
    { compiler::parse::BaseTypeKind::LongDouble, "e" },
    { compiler::parse::BaseTypeKind::Char8, "Du" },
    { compiler::parse::BaseTypeKind::Char16, "Ds" },
    { compiler::parse::BaseTypeKind::Char32, "Di" },
    { compiler::parse::BaseTypeKind::Wchar, "w" },
    { compiler::parse::BaseTypeKind::NullPtr, "Dn" },
    { compiler::parse::BaseTypeKind::Auto, "Da" },
} };

constexpr std::array<BaseCodePair, 7u> kLiteralNTTPCodes { {
    { compiler::parse::BaseTypeKind::Bool, "b" },
    { compiler::parse::BaseTypeKind::Int8, "a" },
    { compiler::parse::BaseTypeKind::UInt8, "h" },
    { compiler::parse::BaseTypeKind::Int16, "s" },
    { compiler::parse::BaseTypeKind::UInt16, "t" },
    { compiler::parse::BaseTypeKind::Int32, "i" },
    { compiler::parse::BaseTypeKind::UInt32, "j" },
} };

/**
 * @brief Encode one unqualified C++ operator or identifier component without substitutions.
 * @param part Unqualified identifier or operator string.
 * @return Itanium-encoded component substring.
 */
std::string encodeOperatorOrIdent(std::string_view part)
{
    // [Itanium C++ ABI §5.1.5] Two-character operator encodings replace C++ operator punctuation.
    if (part == "operator delete[]") {
        return "da";
    }
    for (const StringCodePair& entry : kOperatorCodes) {
        if (part == entry.key) {
            return std::string(entry.code);
        }
    }
    std::string sanitized;
    for (const char ch : part) {
        const bool replace = (ch == '<') || (ch == '>') || (ch == ',') || (ch == ' ') || (ch == '*') || (ch == '&');
        sanitized.push_back(replace ? '_' : ch);
    }
    return std::to_string(sanitized.size()) + sanitized;
}

/**
 * @brief Split a qualified C++ name by "::" while respecting angle-bracket template arguments.
 * @param name Qualified C++ name string.
 * @return Ordered scope and leaf name components.
 */
std::vector<std::string> splitQualifiedRespectingTemplates(std::string_view name)
{
    std::vector<std::string> parts;
    size_t start = 0u;
    int depth    = 0;
    for (size_t idx = 0u; idx < name.size(); ++idx) {
        if (name[idx] == '<') {
            ++depth;
        } else if ((name[idx] == '>') && (depth > 0)) {
            --depth;
        } else if ((depth == 0) && (name[idx] == ':') && ((idx + 1u) < name.size()) && (name[idx + 1u] == ':')) {
            parts.emplace_back(name.substr(start, idx - start));
            start = idx + 2u;
            ++idx;
        } else {
            // Character remains part of current segment.
        }
    }
    if (start <= name.size()) {
        parts.emplace_back(name.substr(start));
    }
    return parts;
}

std::string_view trimSpaces(std::string_view text)
{
    while ((!text.empty()) && (text.front() == ' ')) {
        text.remove_prefix(1u);
    }
    while ((!text.empty()) && (text.back() == ' ')) {
        text.remove_suffix(1u);
    }
    return text;
}

std::string encodeBaseTypeCode(const compiler::parse::Type& type)
{
    if (type.base == compiler::parse::BaseTypeKind::Int64) {
        return type.isLongLong ? "x" : "l";
    }
    if (type.base == compiler::parse::BaseTypeKind::UInt64) {
        return type.isLongLong ? "y" : "m";
    }
    for (const BaseCodePair& entry : kBaseTypeCodes) {
        if (type.base == entry.kind) {
            return std::string(entry.code);
        }
    }
    return "i";
}

std::string encodeLiteralTypeCode(const compiler::parse::Type& type)
{
    if (type.base == compiler::parse::BaseTypeKind::Int64) {
        return type.isLongLong ? "x" : "l";
    }
    if (type.base == compiler::parse::BaseTypeKind::UInt64) {
        return type.isLongLong ? "y" : "m";
    }
    for (const BaseCodePair& entry : kLiteralNTTPCodes) {
        if (type.base == entry.kind) {
            return std::string(entry.code);
        }
    }
    return "i";
}

bool isRecordOrSpecialType(const compiler::parse::Type& type)
{
    return (type.base == compiler::parse::BaseTypeKind::Struct) || (type.base == compiler::parse::BaseTypeKind::Enum)
        || (type.base == compiler::parse::BaseTypeKind::TemplateParam)
        || (type.base == compiler::parse::BaseTypeKind::Function)
        || (type.base == compiler::parse::BaseTypeKind::MemberPointer);
}

bool isPlainBuiltinType(const compiler::parse::Type& type)
{
    return (!type.isReference) && (type.pointerDepth == 0u) && (type.arrayLength == 0u) && (!type.isConst)
        && (!type.isVolatile) && (!type.isPointeeConst) && (!type.isPointeeVolatile) && (!isRecordOrSpecialType(type));
}

std::string nestedQualPrefix(bool isConst, bool isVolatile, compiler::parse::RefQualifier refQual)
{
    std::string out = "N";
    if (isConst) {
        out.push_back('K');
    }
    if (isVolatile) {
        out.push_back('V');
    }
    // [Itanium C++ ABI §5.1.5.2] Encode member function ref-qualifiers (& -> R, && -> O).
    if (refQual == compiler::parse::RefQualifier::LValue) {
        out.push_back('R');
    } else if (refQual == compiler::parse::RefQualifier::RValue) {
        out.push_back('O');
    } else {
        // No ref-qualifier prefix needed.
    }
    return out;
}

size_t findTemplateParamIndex(const compiler::parse::Type& pat, const std::vector<std::string>& paramNames)
{
    if ((pat.base != compiler::parse::BaseTypeKind::TemplateParam)
        && (pat.base != compiler::parse::BaseTypeKind::Struct)) {
        return paramNames.size();
    }
    for (size_t idx = 0u; idx < paramNames.size(); ++idx) {
        if (paramNames[idx] == pat.structName) {
            return idx;
        }
    }
    if (pat.base == compiler::parse::BaseTypeKind::TemplateParam) {
        return 0u;
    }
    return paramNames.size();
}

std::string buildPatternPrefix(const compiler::parse::Type& pat)
{
    std::string prefix;
    if (pat.isReference) {
        prefix.push_back(pat.isRvalueRef ? 'O' : 'R');
    }
    for (uint8_t idx = 0u; idx < pat.pointerDepth; ++idx) {
        prefix.push_back('P');
    }
    const bool applyConst = pat.isPointeeConst || ((pat.pointerDepth == 0u) && (!pat.isReference) && pat.isConst);
    if (applyConst) {
        prefix.push_back('K');
    }
    const bool applyVol = pat.isPointeeVolatile || ((pat.pointerDepth == 0u) && (!pat.isReference) && pat.isVolatile);
    if (applyVol) {
        prefix.push_back('V');
    }
    return prefix;
}

/**
 * @brief Stateful Itanium C++ ABI §5.1.8 substitution and mangling engine.
 */
class ItaniumMangler {
public:
    static std::string formatSub(size_t idx)
    {
        if (idx == 0u) {
            return "S_";
        }
        size_t num = idx - 1u;
        std::string digits;
        do {
            const size_t rem = num % 36u;
            const char ch    = (rem < 10u) ? static_cast<char>(static_cast<size_t>('0') + rem)
                                           : static_cast<char>(static_cast<size_t>('A') + (rem - 10u));
            digits.push_back(ch);
            num /= 36u;
        } while (num > 0u);
        std::reverse(digits.begin(), digits.end());
        return "S" + digits + "_";
    }

    bool findSub(const std::string& key, std::string& outSub) const
    {
        const decltype((subIndex_).end()) it = subIndex_.find(key);
        if (it == subIndex_.end()) {
            return false;
        }
        outSub = formatSub(it->second);
        return true;
    }

    void addSub(const std::string& key)
    {
        if (key.empty() || subIndex_.contains(key)) {
            return;
        }
        subIndex_[key] = subs_.size();
        subs_.push_back(key);
    }

    std::string mangleFunction(const compiler::parse::FunctionDecl& func, std::string_view specialSuffix = {})
    {
        // [ISO/IEC 14882:2024 §6.9.3.1, §9.11] main and extern "C" symbols keep unmangled names.
        if ((func.linkage == compiler::parse::LinkageKind::ExternC) || (func.name == "main")) {
            return func.name;
        }
        if ((!specialSuffix.empty()) && (!func.ownerStruct.empty())) {
            std::string out = "_Z" + encodeSpecialOwner(func.ownerStruct, specialSuffix);
            appendFunctionParams(func, out);
            return out;
        }
        if (func.isTemplateInstantiation && (!func.templateBaseName.empty())) {
            return mangleTemplateFunction(func);
        }
        const std::string& full = func.qualifiedName.empty() ? func.name : func.qualifiedName;
        std::string out         = "_Z"
            + encodeName(full, func.isMemberMethod && func.isConstMethod, func.isMemberMethod && func.isVolatileMethod,
                func.isMemberMethod ? func.refQualifier : compiler::parse::RefQualifier::None);
        appendFunctionParams(func, out);
        return out;
    }

private:
    std::vector<std::string> subs_;
    std::unordered_map<std::string, size_t> subIndex_;

    std::string encodeSpecialOwner(std::string_view ownerStruct, std::string_view specialSuffix)
    {
        std::string ownerEnc = encodeName(ownerStruct, false, false);
        std::string out;
        if ((ownerEnc.size() >= 2u) && (ownerEnc.front() == 'N') && (ownerEnc.back() == 'E')) {
            ownerEnc.pop_back();
            out = ownerEnc;
        } else {
            out = "N" + ownerEnc;
        }
        out.append(specialSuffix);
        out.push_back('E');
        return out;
    }

    void appendFunctionParams(const compiler::parse::FunctionDecl& func, std::string& out)
    {
        if (func.params.empty() && (!func.isVariadic)) {
            out.push_back('v');
            return;
        }
        for (const compiler::parse::ParamDecl& param : func.params) {
            out.append(encodeType(effectiveParamType(param)));
        }
        if (func.isVariadic) {
            out.push_back('z');
        }
    }

    std::string mangleTemplateFunction(const compiler::parse::FunctionDecl& func)
    {
        std::string out = "_Z" + encodeTemplateFunctionName(func);
        out.append(encodePatternType(func.templateReturnPattern, func.templateParamNames, func.returnRichType));
        if (func.params.empty() && (!func.isVariadic)) {
            out.push_back('v');
            return out;
        }
        for (size_t idx = 0u; idx < func.params.size(); ++idx) {
            const compiler::parse::Type eff = effectiveParamType(func.params[idx]);
            if (idx < func.templateParamPatterns.size()) {
                out.append(encodePatternType(func.templateParamPatterns[idx], func.templateParamNames, eff));
            } else {
                out.append(encodeType(eff));
            }
        }
        if (func.isVariadic) {
            out.push_back('z');
        }
        return out;
    }

    static compiler::parse::Type effectiveParamType(const compiler::parse::ParamDecl& param)
    {
        if ((param.richType.base == compiler::parse::BaseTypeKind::Int32)
            && (param.richType == compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32))
            && (param.type != compiler::parse::TypeKind::Int32)) {
            return compiler::parse::Type::fromTypeKind(param.type);
        }
        return param.richType;
    }

    std::string encodeLiteralNTTP(const compiler::parse::Type& type) const
    {
        std::string out = "L" + encodeLiteralTypeCode(type);
        if (type.constVal < 0) {
            out.push_back('n');
            out.append(std::to_string(static_cast<uint64_t>(-type.constVal)));
        } else {
            out.append(std::to_string(type.constVal));
        }
        out.push_back('E');
        return out;
    }

    std::string encodeTemplateArgs(const std::vector<compiler::parse::Type>& args)
    {
        std::string out = "I";
        for (const compiler::parse::Type& arg : args) {
            if (arg.hasConstVal) {
                out.append(encodeLiteralNTTP(arg));
            } else {
                out.append(encodeType(arg));
            }
        }
        out.push_back('E');
        return out;
    }

    std::string encodeTemplateFunctionName(const compiler::parse::FunctionDecl& func)
    {
        const std::vector<std::string> parts = splitQualifiedRespectingTemplates(func.templateBaseName);
        const std::string tArgs              = encodeTemplateArgs(func.templateArgs);
        if (parts.size() <= 1u) {
            const std::string baseEnc = encodeOperatorOrIdent(func.templateBaseName);
            addSub(baseEnc);
            return baseEnc + tArgs;
        }
        NestedSegState state {};
        state.out = nestedQualPrefix(func.isMemberMethod && func.isConstMethod,
            func.isMemberMethod && func.isVolatileMethod, compiler::parse::RefQualifier::None);
        for (size_t idx = 0u; idx < parts.size(); ++idx) {
            appendNestedSegment(parts[idx], idx, true, state);
        }
        state.out.append(tArgs);
        state.out.push_back('E');
        return state.out;
    }

    struct NestedSegState {
        std::string resetPrefix;
        std::string prefixKey;
        std::string out;
    };

    void appendNestedSegment(const std::string& part, size_t idx, bool allowSub, NestedSegState& state)
    {
        if ((idx == 0u) && (part == "std")) {
            state.out.append("St");
            state.prefixKey = "St";
            return;
        }
        const std::string seg = encodeComponentWithTemplate(part);
        state.prefixKey.append(seg);
        if (!allowSub) {
            state.out.append(seg);
            return;
        }
        std::string subTok;
        if (findSub(state.prefixKey, subTok)) {
            state.out = (state.resetPrefix.empty() ? "N" : state.resetPrefix) + subTok;
        } else {
            state.out.append(seg);
            addSub(state.prefixKey);
        }
    }

    std::string encodeName(std::string_view qname, bool isConstMethod, bool isVolatileMethod,
        compiler::parse::RefQualifier refQual = compiler::parse::RefQualifier::None)
    {
        const std::vector<std::string> parts = splitQualifiedRespectingTemplates(qname);
        if (parts.size() <= 1u) {
            return encodeComponentWithTemplate(qname);
        }
        // [Itanium C++ ABI §5.1.8] Unscoped std::foo encodes as St3foo without N...E.
        if ((parts.size() == 2u) && (parts[0] == "std") && (!isConstMethod) && (!isVolatileMethod)
            && (refQual == compiler::parse::RefQualifier::None)) {
            return "St" + encodeComponentWithTemplate(parts[1]);
        }
        NestedSegState state {};
        state.resetPrefix = nestedQualPrefix(isConstMethod, isVolatileMethod, compiler::parse::RefQualifier::None);
        state.out         = nestedQualPrefix(isConstMethod, isVolatileMethod, refQual);
        for (size_t idx = 0u; idx < parts.size(); ++idx) {
            appendNestedSegment(parts[idx], idx, (idx + 1u) < parts.size(), state);
        }
        state.out.push_back('E');
        return state.out;
    }

    std::string encodeInlineTemplateArgs(std::string_view inner)
    {
        std::string argsEnc = "I";
        size_t start        = 0u;
        int depth           = 0;
        for (size_t idx = 0u; idx <= inner.size(); ++idx) {
            const bool hasChar = idx < inner.size();
            if (hasChar && (inner[idx] == '<')) {
                ++depth;
            } else if (hasChar && (inner[idx] == '>') && (depth > 0)) {
                --depth;
            } else if ((!hasChar) || ((depth == 0) && (inner[idx] == ','))) {
                argsEnc.append(encodeTypeString(trimSpaces(inner.substr(start, idx - start))));
                start = idx + 1u;
            } else {
                // Character remains inside current template argument.
            }
        }
        argsEnc.push_back('E');
        return argsEnc;
    }

    std::string encodeComponentWithTemplate(std::string_view comp)
    {
        const size_t ltPos = comp.find('<');
        if ((ltPos == std::string_view::npos) || (comp.find("operator") == 0u) || (comp.back() != '>')) {
            return encodeOperatorOrIdent(comp);
        }
        const std::string baseEnc = encodeOperatorOrIdent(comp.substr(0u, ltPos));
        addSub(baseEnc);
        return baseEnc + encodeInlineTemplateArgs(comp.substr(ltPos + 1u, comp.size() - ltPos - 2u));
    }

    std::string encodeTypeString(std::string_view text)
    {
        for (const StringCodePair& entry : kTypeStringCodes) {
            if (text == entry.key) {
                return std::string(entry.code);
            }
        }
        if ((!text.empty()) && ((std::isdigit(static_cast<unsigned char>(text[0])) != 0) || (text[0] == '-'))) {
            std::string out = "Li";
            if (text[0] == '-') {
                out.push_back('n');
                out.append(text.substr(1u));
            } else {
                out.append(text);
            }
            out.push_back('E');
            return out;
        }
        return encodeName(text, false, false);
    }

    std::string encodePatternType(const compiler::parse::Type& pat, const std::vector<std::string>& paramNames,
        const compiler::parse::Type& concrete)
    {
        const size_t idx = findTemplateParamIndex(pat, paramNames);
        if (idx >= paramNames.size()) {
            return encodeType(concrete);
        }
        const std::string prefix = buildPatternPrefix(pat);
        const std::string tCode  = (idx == 0u) ? "T_" : ("T" + std::to_string(idx - 1u) + "_");
        std::string subTok;
        if (prefix.empty() && findSub(tCode, subTok)) {
            return subTok;
        }
        addSub(tCode);
        if (prefix.empty()) {
            return tCode;
        }
        const std::string full = prefix + tCode;
        if (findSub(full, subTok)) {
            return subTok;
        }
        addSub(full);
        return full;
    }

    std::string resolveCanonicalCore(const std::string& core) const
    {
        if ((core.size() >= 2u) && (core[0] == 'S') && (core.back() == '_')) {
            for (const std::pair<const std::string, size_t>& entry : subIndex_) {
                if (formatSub(entry.second) == core) {
                    return entry.first;
                }
            }
        }
        return core;
    }

    void wrapTypeStep(std::string_view pfx, std::string& canonCur, std::string& emitCur)
    {
        canonCur = std::string(pfx) + canonCur;
        std::string subTok;
        if (findSub(canonCur, subTok)) {
            emitCur = subTok;
        } else {
            emitCur = std::string(pfx) + emitCur;
            addSub(canonCur);
        }
    }

    std::string encodeType(const compiler::parse::Type& type)
    {
        if (isPlainBuiltinType(type)) {
            return encodeBaseTypeCode(type);
        }
        std::string emitCur  = isRecordOrSpecialType(type) ? encodeRecordOrSpecial(type) : encodeBaseTypeCode(type);
        std::string canonCur = resolveCanonicalCore(emitCur);
        const bool isBare    = (type.pointerDepth == 0u) && (!type.isReference);
        if (isBare ? type.isVolatile : type.isPointeeVolatile) {
            wrapTypeStep("V", canonCur, emitCur);
        }
        if (isBare ? type.isConst : type.isPointeeConst) {
            wrapTypeStep("K", canonCur, emitCur);
        }
        for (uint8_t idx = 0u; idx < type.pointerDepth; ++idx) {
            wrapTypeStep("P", canonCur, emitCur);
        }
        if (type.arrayLength > 0u) {
            wrapTypeStep("A" + std::to_string(type.arrayLength) + "_", canonCur, emitCur);
        }
        if (type.isReference) {
            wrapTypeStep(type.isRvalueRef ? "O" : "R", canonCur, emitCur);
        }
        return emitCur;
    }

    std::string encodeRecordOrSpecial(const compiler::parse::Type& type)
    {
        const std::string raw = encodeName(type.structName, false, false);
        std::string subTok;
        if (findSub(raw, subTok)) {
            return subTok;
        }
        addSub(raw);
        return raw;
    }
};

} // namespace

namespace detail {

/**
 * @brief Encode a qualified or unqualified C++ identifier without substitution state.
 * @param qualifiedName Source qualified name (such as "ns::Foo").
 * @return Itanium-encoded substring (using N...E when nested).
 */
std::string encodeItaniumQualifiedName(std::string_view qualifiedName)
{
    const std::vector<std::string> parts = splitQualifiedRespectingTemplates(qualifiedName);
    if (parts.size() <= 1u) {
        return encodeOperatorOrIdent(qualifiedName);
    }
    std::string clean = "N";
    for (const std::string& part : parts) {
        clean.append(encodeOperatorOrIdent(part));
    }
    clean.push_back('E');
    return clean;
}

} // namespace detail

std::string ABIInfo::mangleItaniumSymbol(const compiler::parse::FunctionDecl& func) const
{
    (void)target_;
    if (func.isConstructor && (!func.ownerStruct.empty())) {
        return mangleCtorSymbol(func, CtorDtorVariant::Complete);
    }
    if (func.isDestructor && (!func.ownerStruct.empty())) {
        return mangleDtorSymbol(func, CtorDtorVariant::Complete);
    }
    ItaniumMangler mangler;
    return mangler.mangleFunction(func);
}

std::string ABIInfo::mangleCtorSymbol(const compiler::parse::FunctionDecl& func, CtorDtorVariant variant) const
{
    (void)target_;
    // [Itanium C++ ABI §5.1.4] Complete object constructor C1, base subobject constructor C2.
    const std::string_view code = (variant == CtorDtorVariant::Base) ? "C2" : "C1";
    ItaniumMangler mangler;
    return mangler.mangleFunction(func, code);
}

std::string ABIInfo::mangleDtorSymbol(const compiler::parse::FunctionDecl& func, CtorDtorVariant variant) const
{
    (void)target_;
    // [Itanium C++ ABI §5.1.4] Deleting D0, complete D1, base subobject D2 destructors.
    std::string_view code = "D1";
    if (variant == CtorDtorVariant::Base) {
        code = "D2";
    } else if (variant == CtorDtorVariant::Deleting) {
        code = "D0";
    } else {
        // Default complete object destructor uses D1.
    }
    ItaniumMangler mangler;
    return mangler.mangleFunction(func, code);
}

} // namespace compiler::hir
/// @endcond
