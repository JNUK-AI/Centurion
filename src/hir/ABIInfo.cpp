/**
 * @file ABIInfo.cpp
 * @brief System V AMD64 ABI and Itanium C++ ABI layout, classification, and mangling rules.
 */
#include "compiler/hir/ABIInfo.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_map>

namespace compiler {

namespace {

    /**
     * @brief Find a StructDecl by qualified or unqualified name in a TranslationUnit.
     * @param tu TranslationUnit to search, or nullptr.
     * @param name Qualified or unqualified struct name.
     * @return Matching StructDecl pointer, or nullptr.
     */
    const StructDecl* findStructInTU(const TranslationUnit* tu, std::string_view name)
    {
        if (tu == nullptr || name.empty()) {
            return nullptr;
        }
        // [ISO/IEC 14882:2024 §6.2] Prefer complete struct definition over earlier forward declaration.
        const StructDecl* fallback = nullptr;
        for (const StructDecl* sd : tu->structs) {
            if (sd != nullptr && (sd->qualifiedName == name || sd->name == name)) {
                if (!sd->isForwardDecl) {
                    return sd;
                }
                if (fallback == nullptr) {
                    fallback = sd;
                }
            }
        }
        return fallback;
    }

    /**
     * @brief Merge two SysV AMD64 eightbyte classes according to SysV ABI §3.2.3.
     * @param a First eightbyte class.
     * @param b Second eightbyte class.
     * @return Merged SysVArgClass.
     */
    SysVArgClass mergeSysVClass(SysVArgClass a, SysVArgClass b)
    {
        if (a == b) {
            return a;
        }
        if (a == SysVArgClass::NoClass) {
            return b;
        }
        if (b == SysVArgClass::NoClass) {
            return a;
        }
        if (a == SysVArgClass::Memory || b == SysVArgClass::Memory) {
            return SysVArgClass::Memory;
        }
        if (a == SysVArgClass::Integer || b == SysVArgClass::Integer) {
            return SysVArgClass::Integer;
        }
        if (a == SysVArgClass::X87 || b == SysVArgClass::X87) {
            return SysVArgClass::X87;
        }
        return SysVArgClass::SSE;
    }

    /**
     * @brief Accumulate SysV eightbyte classes across scalar and aggregate fields recursively.
     * @param type Current field or element Type.
     * @param byteOffset Byte offset relative to the outermost aggregate.
     * @param tu Enclosing TranslationUnit for nested struct lookup.
     * @param ebClasses Two-element array of accumulated eightbyte classes.
     * @param isBitfield True when classifying a bitfield member.
     * @return False if classification falls back to Memory immediately.
     */
    bool classifyFieldsRecursive(
        const Type& type,
        uint64_t byteOffset,
        const TranslationUnit* tu,
        SysVArgClass ebClasses[2],
        bool isBitfield = false)
    {
        if (type.isPointer() || type.isReference || type.base == BaseTypeKind::NullPtr
            || type.base == BaseTypeKind::Function || type.base == BaseTypeKind::MemberPointer) {
            if (!isBitfield && (byteOffset % 8u) != 0u) {
                // [SysV AMD64 ABI §3.2.3] Unaligned fields force MEMORY classification.
                return false;
            }
            const size_t startEb = static_cast<size_t>(byteOffset / 8u);
            const size_t endEb = static_cast<size_t>((byteOffset + 7u) / 8u);
            if (endEb >= 2u) {
                return false;
            }
            for (size_t eb = startEb; eb <= endEb; ++eb) {
                ebClasses[eb] = mergeSysVClass(ebClasses[eb], SysVArgClass::Integer);
            }
            return true;
        }

        if (type.isArray()) {
            Type elem = type;
            elem.arrayLength = 0;
            uint64_t elemSz = 1u;
            if (elem.base == BaseTypeKind::Struct && !elem.isPointer() && !elem.isReference) {
                const StructDecl* elemSd = findStructInTU(tu, elem.structName);
                elemSz = (elemSd != nullptr) ? std::max<uint64_t>(1u, elemSd->sizeBytes) : 1u;
            } else {
                elemSz = std::max<uint64_t>(1u, elem.scalarSizeBytes());
            }
            for (uint64_t i = 0; i < type.arrayLength; ++i) {
                if (!classifyFieldsRecursive(elem, byteOffset + i * elemSz, tu, ebClasses, false)) {
                    return false;
                }
            }
            return true;
        }

        if (type.base == BaseTypeKind::Struct) {
            const StructDecl* sd = findStructInTU(tu, type.structName);
            if (sd == nullptr) {
                const size_t ebIdx = static_cast<size_t>(byteOffset / 8u);
                if (ebIdx >= 2u) {
                    return false;
                }
                ebClasses[ebIdx] = mergeSysVClass(ebClasses[ebIdx], SysVArgClass::Integer);
                return true;
            }
            for (const BaseSubobjectInfo& base : sd->baseSubobjects) {
                const StructDecl* bSd = findStructInTU(tu, base.baseQualifiedName);
                if (bSd == nullptr) {
                    continue;
                }
                for (size_t fi = bSd->ownFieldStartIndex; fi < bSd->ownFieldEndIndex && fi < bSd->fields.size(); ++fi) {
                    const StructField& f = bSd->fields[fi];
                    if (!classifyFieldsRecursive(f.type, byteOffset + base.offsetBytes + f.offsetBytes, tu, ebClasses, f.isBitfield)) {
                        return false;
                    }
                }
            }
            for (size_t fi = sd->ownFieldStartIndex; fi < sd->ownFieldEndIndex && fi < sd->fields.size(); ++fi) {
                const StructField& f = sd->fields[fi];
                if (!classifyFieldsRecursive(f.type, byteOffset + f.offsetBytes, tu, ebClasses, f.isBitfield)) {
                    return false;
                }
            }
            if (sd->ownFieldStartIndex == 0 && sd->ownFieldEndIndex == 0) {
                for (const StructField& f : sd->fields) {
                    if (!classifyFieldsRecursive(f.type, byteOffset + f.offsetBytes, tu, ebClasses, f.isBitfield)) {
                        return false;
                    }
                }
            }
            return true;
        }

        const uint64_t sz = std::max<uint64_t>(1u, type.scalarSizeBytes());
        const uint64_t align = std::max<uint64_t>(1u, type.scalarAlignBytes());
        if (!isBitfield && align > 1u && (byteOffset % align) != 0u) {
            // [SysV AMD64 ABI §3.2.3] Unaligned fields force MEMORY classification.
            return false;
        }
        const size_t startEb = static_cast<size_t>(byteOffset / 8u);
        const size_t endEb = static_cast<size_t>((byteOffset + sz - 1u) / 8u);
        if (endEb >= 2u) {
            return false;
        }
        SysVArgClass cls = SysVArgClass::Integer;
        if (type.base == BaseTypeKind::Float32 || type.base == BaseTypeKind::Float64) {
            cls = SysVArgClass::SSE;
        } else if (type.base == BaseTypeKind::LongDouble) {
            cls = SysVArgClass::X87;
        } else if (type.base == BaseTypeKind::Void) {
            cls = SysVArgClass::NoClass;
        }
        for (size_t eb = startEb; eb <= endEb; ++eb) {
            ebClasses[eb] = mergeSysVClass(ebClasses[eb], cls);
        }
        return true;
    }

    /**
     * @brief Encode one unqualified C++ operator or identifier component without substitutions.
     * @param part Unqualified identifier or operator string.
     * @return Itanium-encoded component substring.
     */
    std::string encodeOperatorOrIdent(std::string_view part)
    {
        // [Itanium C++ ABI §5.1.5] Two-character operator encodings replace C++ operator punctuation.
        if (part == "operator+") {
            return "pl";
        }
        if (part == "operator-") {
            return "mi";
        }
        if (part == "operator*") {
            return "ml";
        }
        if (part == "operator/") {
            return "dv";
        }
        if (part == "operator%") {
            return "rm";
        }
        if (part == "operator==") {
            return "eq";
        }
        if (part == "operator<=>") {
            return "ss";
        }
        if (part == "operator=") {
            return "aS";
        }
        if (part == "operator!=") {
            return "ne";
        }
        if (part == "operator!") {
            return "nt";
        }
        if (part == "operator bool") {
            return "cvb";
        }
        if (part == "operator<") {
            return "lt";
        }
        if (part == "operator<=") {
            return "le";
        }
        if (part == "operator>") {
            return "gt";
        }
        if (part == "operator>=") {
            return "ge";
        }
        if (part == "operator[]") {
            return "ix";
        }
        if (part == "operator()") {
            return "cl";
        }
        if (part == "operator->") {
            return "pt";
        }
        if (part == "operator++") {
            return "pp";
        }
        if (part == "operator--") {
            return "mm";
        }
        if (part == "operator+=") {
            return "pL";
        }
        if (part == "operator-=") {
            return "mI";
        }
        if (part == "operator*=") {
            return "mL";
        }
        if (part == "operator/=") {
            return "dV";
        }
        if (part == "operator%=") {
            return "rM";
        }
        if (part == "operator new") {
            return "nw";
        }
        if (part == "operator new[]") {
            return "na";
        }
        if (part == "operator delete") {
            return "dl";
        }
        if (part == "operator delete[]") {
            return "da";
        }

        std::string s;
        for (char ch : part) {
            s.push_back((ch == '<' || ch == '>' || ch == ',' || ch == ' ' || ch == '*' || ch == '&') ? '_' : ch);
        }
        return std::to_string(s.size()) + s;
    }

    /**
     * @brief Split a qualified C++ name by "::" while respecting angle-bracket template arguments.
     * @param name Qualified C++ name string.
     * @return Ordered scope and leaf name components.
     */
    std::vector<std::string> splitQualifiedRespectingTemplates(std::string_view name)
    {
        std::vector<std::string> parts;
        size_t start = 0;
        int depth = 0;
        for (size_t i = 0; i < name.size(); ++i) {
            if (name[i] == '<') {
                ++depth;
            } else if (name[i] == '>' && depth > 0) {
                --depth;
            } else if (depth == 0 && name[i] == ':' && i + 1 < name.size() && name[i + 1] == ':') {
                parts.emplace_back(name.substr(start, i - start));
                start = i + 2;
                ++i;
            }
        }
        if (start <= name.size()) {
            parts.emplace_back(name.substr(start));
        }
        return parts;
    }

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

    /**
     * @brief Stateful Itanium C++ ABI §5.1.8 substitution and mangling engine.
     */
    class ItaniumMangler {
    public:
        /**
         * @brief Encode a substitution index as S_, S0_, S1_, ..., SA_, etc.
         * @param idx Zero-based substitution table index.
         * @return Encoded Itanium substitution token.
         */
        static std::string formatSub(size_t idx)
        {
            if (idx == 0u) {
                return "S_";
            }
            size_t n = idx - 1u;
            std::string digits;
            do {
                const size_t rem = n % 36u;
                digits.push_back(rem < 10u ? static_cast<char>('0' + rem) : static_cast<char>('A' + (rem - 10u)));
                n /= 36u;
            } while (n > 0u);
            std::reverse(digits.begin(), digits.end());
            return "S" + digits + "_";
        }

        /**
         * @brief Look up a previously recorded substitution key.
         * @param key Canonical mangled substring key.
         * @param outSub Receives formatted S..._ token on hit.
         * @return True if key is already in the substitution table.
         */
        bool findSub(const std::string& key, std::string& outSub) const
        {
            const auto it = subIndex_.find(key);
            if (it == subIndex_.end()) {
                return false;
            }
            outSub = formatSub(it->second);
            return true;
        }

        /**
         * @brief Record a substitution candidate key if not already registered.
         * @param key Canonical mangled substring key.
         */
        void addSub(const std::string& key)
        {
            if (key.empty() || subIndex_.contains(key)) {
                return;
            }
            subIndex_[key] = subs_.size();
            subs_.push_back(key);
        }

        /**
         * @brief Mangle a complete FunctionDecl into its ELF symbol name.
         * @param func Function declaration metadata.
         * @param specialSuffix Optional C1/C2/D0/D1/D2 encoding for constructors/destructors.
         * @return Complete Itanium-mangled symbol name.
         */
        std::string mangleFunction(const FunctionDecl& func, std::string_view specialSuffix = { })
        {
            // [ISO/IEC 14882:2024 §6.9.3.1, §9.11] main and extern "C" symbols keep unmangled names.
            if (func.linkage == LinkageKind::ExternC || func.name == "main") {
                return func.name;
            }

            std::string out = "_Z";
            if (!specialSuffix.empty() && !func.ownerStruct.empty()) {
                std::string ownerEnc = encodeName(func.ownerStruct, false, false);
                if (ownerEnc.size() >= 2u && ownerEnc.front() == 'N' && ownerEnc.back() == 'E') {
                    ownerEnc.pop_back();
                    out.append(ownerEnc);
                } else {
                    out.push_back('N');
                    out.append(ownerEnc);
                }
                out.append(specialSuffix);
                out.push_back('E');
            } else if (func.isTemplateInstantiation && !func.templateBaseName.empty()) {
                std::string nameEnc = encodeTemplateFunctionName(func);
                out.append(nameEnc);
                out.append(encodePatternType(func.templateReturnPattern, func.templateParamNames, func.returnRichType));
                if (func.params.empty() && !func.isVariadic) {
                    out.push_back('v');
                } else {
                    for (size_t i = 0; i < func.params.size(); ++i) {
                        const Type& eff = effectiveParamType(func.params[i]);
                        if (i < func.templateParamPatterns.size()) {
                            out.append(encodePatternType(func.templateParamPatterns[i], func.templateParamNames, eff));
                        } else {
                            out.append(encodeType(eff));
                        }
                    }
                    if (func.isVariadic) {
                        out.push_back('z');
                    }
                }
                return out;
            } else {
                const std::string& full = func.qualifiedName.empty() ? func.name : func.qualifiedName;
                out.append(encodeName(
                    full,
                    func.isMemberMethod && func.isConstMethod,
                    func.isMemberMethod && func.isVolatileMethod,
                    func.isMemberMethod ? func.refQualifier : RefQualifier::None));
            }

            if (func.params.empty() && !func.isVariadic) {
                out.push_back('v');
                return out;
            }
            for (const ParamDecl& param : func.params) {
                out.append(encodeType(effectiveParamType(param)));
            }
            if (func.isVariadic) {
                out.push_back('z');
            }
            return out;
        }

    private:
        std::vector<std::string> subs_;
        std::unordered_map<std::string, size_t> subIndex_;

        /**
         * @brief Return the effective Type of a ParamDecl accounting for legacy TypeKind fallback.
         * @param param Parameter declaration.
         * @return Effective Type descriptor.
         */
        static Type effectiveParamType(const ParamDecl& param)
        {
            if (param.richType.base == BaseTypeKind::Int32 && param.richType == Type::fromTypeKind(TypeKind::Int32)
                && param.type != TypeKind::Int32) {
                return Type::fromTypeKind(param.type);
            }
            return param.richType;
        }

        /**
         * @brief Encode an integral or boolean non-type template argument as L <type> [n]<val> E.
         * @param t Type holding constVal.
         * @return Itanium-encoded literal substring.
         */
        std::string encodeLiteralNTTP(const Type& t)
        {
            std::string code = "i";
            switch (t.base) {
            case BaseTypeKind::Bool:
                code = "b";
                break;
            case BaseTypeKind::Int8:
                code = "a";
                break;
            case BaseTypeKind::UInt8:
                code = "h";
                break;
            case BaseTypeKind::Int16:
                code = "s";
                break;
            case BaseTypeKind::UInt16:
                code = "t";
                break;
            case BaseTypeKind::Int32:
                code = "i";
                break;
            case BaseTypeKind::UInt32:
                code = "j";
                break;
            case BaseTypeKind::Int64:
                code = t.isLongLong ? "x" : "l";
                break;
            case BaseTypeKind::UInt64:
                code = t.isLongLong ? "y" : "m";
                break;
            default:
                break;
            }
            std::string out = "L" + code;
            if (t.constVal < 0) {
                out.push_back('n');
                out.append(std::to_string(static_cast<uint64_t>(-t.constVal)));
            } else {
                out.append(std::to_string(t.constVal));
            }
            out.push_back('E');
            return out;
        }

        /**
         * @brief Encode a template argument list inside I ... E.
         * @param args Ordered template argument Type list.
         * @return Encoded I...E substring.
         */
        std::string encodeTemplateArgs(const std::vector<Type>& args)
        {
            std::string out = "I";
            for (const Type& arg : args) {
                if (arg.hasConstVal) {
                    out.append(encodeLiteralNTTP(arg));
                } else {
                    out.append(encodeType(arg));
                }
            }
            out.push_back('E');
            return out;
        }

        /**
         * @brief Encode a template-id function name with prefix substitution tracking.
         * @param func Instantiated FunctionDecl.
         * @return Encoded function template-id prefix.
         */
        std::string encodeTemplateFunctionName(const FunctionDecl& func)
        {
            const std::vector<std::string> parts = splitQualifiedRespectingTemplates(func.templateBaseName);
            const std::string tArgs = encodeTemplateArgs(func.templateArgs);
            if (parts.size() <= 1u) {
                const std::string baseEnc = encodeOperatorOrIdent(func.templateBaseName);
                addSub(baseEnc);
                return baseEnc + tArgs;
            }
            std::string out = "N";
            std::string prefixKey;
            if (func.isMemberMethod && func.isConstMethod) {
                out.push_back('K');
            }
            if (func.isMemberMethod && func.isVolatileMethod) {
                out.push_back('V');
            }
            for (size_t i = 0; i < parts.size(); ++i) {
                const std::string seg = encodeOperatorOrIdent(parts[i]);
                if (i == 0 && parts[i] == "std") {
                    out.append("St");
                    prefixKey = "St";
                    continue;
                }
                prefixKey.append(seg);
                std::string subTok;
                if (findSub(prefixKey, subTok)) {
                    out = "N" + subTok;
                } else {
                    out.append(seg);
                    addSub(prefixKey);
                }
            }
            out.append(tArgs);
            out.push_back('E');
            return out;
        }

        /**
         * @brief Encode a qualified or unqualified name with §5.1.8 substitution compression.
         * @param qname Qualified name string.
         * @param isConstMethod True when trailing const applies to nested member name.
         * @param isVolatileMethod True when trailing volatile applies to nested member name.
         * @return Encoded name substring.
         */
        std::string encodeName(
            std::string_view qname,
            bool isConstMethod,
            bool isVolatileMethod,
            RefQualifier refQual = RefQualifier::None)
        {
            const std::vector<std::string> parts = splitQualifiedRespectingTemplates(qname);
            if (parts.size() <= 1u) {
                const std::string leaf = encodeComponentWithTemplate(qname);
                return leaf;
            }

            // [Itanium C++ ABI §5.1.8] Unscoped std::foo encodes as St3foo without N...E.
            if (parts.size() == 2u && parts[0] == "std" && !isConstMethod && !isVolatileMethod
                && refQual == RefQualifier::None) {
                return "St" + encodeComponentWithTemplate(parts[1]);
            }

            std::string out = "N";
            if (isConstMethod) {
                out.push_back('K');
            }
            if (isVolatileMethod) {
                out.push_back('V');
            }
            // [Itanium C++ ABI §5.1.5.2] Encode member function ref-qualifiers (& -> R, && -> O).
            if (refQual == RefQualifier::LValue) {
                out.push_back('R');
            } else if (refQual == RefQualifier::RValue) {
                out.push_back('O');
            }
            std::string prefixKey;
            for (size_t i = 0; i < parts.size(); ++i) {
                if (i == 0 && parts[i] == "std") {
                    out.append("St");
                    prefixKey = "St";
                    continue;
                }
                const std::string seg = encodeComponentWithTemplate(parts[i]);
                prefixKey.append(seg);
                if (i + 1u < parts.size()) {
                    std::string subTok;
                    if (findSub(prefixKey, subTok)) {
                        out = "N";
                        if (isConstMethod) {
                            out.push_back('K');
                        }
                        if (isVolatileMethod) {
                            out.push_back('V');
                        }
                        out.append(subTok);
                    } else {
                        out.append(seg);
                        addSub(prefixKey);
                    }
                } else {
                    out.append(seg);
                }
            }
            out.push_back('E');
            return out;
        }

        /**
         * @brief Encode one component that may carry inline template arguments like Box<int>.
         * @param comp Single component string.
         * @return Itanium-encoded component.
         */
        std::string encodeComponentWithTemplate(std::string_view comp)
        {
            const size_t lt = comp.find('<');
            if (lt == std::string_view::npos || comp.find("operator") == 0u || comp.back() != '>') {
                return encodeOperatorOrIdent(comp);
            }
            const std::string base = std::string(comp.substr(0, lt));
            const std::string baseEnc = encodeOperatorOrIdent(base);
            addSub(baseEnc);
            const std::string_view inner = comp.substr(lt + 1u, comp.size() - lt - 2u);
            std::string argsEnc = "I";
            size_t start = 0;
            int depth = 0;
            for (size_t i = 0; i <= inner.size(); ++i) {
                if (i < inner.size() && inner[i] == '<') {
                    ++depth;
                } else if (i < inner.size() && inner[i] == '>' && depth > 0) {
                    --depth;
                } else if (i == inner.size() || (depth == 0 && inner[i] == ',')) {
                    std::string_view arg = inner.substr(start, i - start);
                    while (!arg.empty() && arg.front() == ' ') {
                        arg.remove_prefix(1);
                    }
                    while (!arg.empty() && arg.back() == ' ') {
                        arg.remove_suffix(1);
                    }
                    argsEnc.append(encodeTypeString(arg));
                    start = i + 1u;
                }
            }
            argsEnc.push_back('E');
            return baseEnc + argsEnc;
        }

        /**
         * @brief Encode a textual type string parsed from an instantiated template name.
         * @param s Trimmed C++ type string.
         * @return Itanium-encoded type substring.
         */
        std::string encodeTypeString(std::string_view s)
        {
            if (s == "int") {
                return "i";
            }
            if (s == "long") {
                return "l";
            }
            if (s == "unsigned int") {
                return "j";
            }
            if (s == "unsigned long") {
                return "m";
            }
            if (s == "double") {
                return "d";
            }
            if (s == "float") {
                return "f";
            }
            if (s == "bool") {
                return "b";
            }
            if (s == "char") {
                return "c";
            }
            if (s == "void") {
                return "v";
            }
            if (!s.empty() && (std::isdigit(static_cast<unsigned char>(s[0])) || s[0] == '-')) {
                std::string out = "Li";
                if (s[0] == '-') {
                    out.push_back('n');
                    out.append(s.substr(1));
                } else {
                    out.append(s);
                }
                out.push_back('E');
                return out;
            }
            return encodeName(s, false, false);
        }

        /**
         * @brief Encode a dependent template pattern type (T_, T0_) or fall back to concrete type.
         * @param pat Unsubstituted template pattern Type.
         * @param paramNames Ordered template parameter names.
         * @param concrete Substituted concrete Type.
         * @return Itanium-encoded type substring with substitution tracking.
         */
        std::string encodePatternType(
            const Type& pat,
            const std::vector<std::string>& paramNames,
            const Type& concrete)
        {
            size_t idx = paramNames.size();
            if (pat.base == BaseTypeKind::TemplateParam || pat.base == BaseTypeKind::Struct) {
                for (size_t i = 0; i < paramNames.size(); ++i) {
                    if (paramNames[i] == pat.structName) {
                        idx = i;
                        break;
                    }
                }
                if (pat.base == BaseTypeKind::TemplateParam && idx == paramNames.size()) {
                    idx = 0;
                }
            }
            if (idx < paramNames.size()) {
                std::string prefix;
                if (pat.isReference) {
                    prefix.push_back(pat.isRvalueRef ? 'O' : 'R');
                }
                for (uint8_t i = 0; i < pat.pointerDepth; ++i) {
                    prefix.push_back('P');
                }
                if (pat.isPointeeConst || (pat.pointerDepth == 0 && !pat.isReference && pat.isConst)) {
                    prefix.push_back('K');
                }
                if (pat.isPointeeVolatile || (pat.pointerDepth == 0 && !pat.isReference && pat.isVolatile)) {
                    prefix.push_back('V');
                }
                const std::string tCode = (idx == 0u) ? "T_" : ("T" + std::to_string(idx - 1u) + "_");
                std::string subTok;
                if (prefix.empty() && findSub(tCode, subTok)) {
                    return subTok;
                }
                addSub(tCode);
                if (!prefix.empty()) {
                    const std::string full = prefix + tCode;
                    if (findSub(full, subTok)) {
                        return subTok;
                    }
                    addSub(full);
                    return full;
                }
                return tCode;
            }
            return encodeType(concrete);
        }

        /**
         * @brief Encode a concrete C++23 Type with full §5.1.8 substitution compression.
         * @param type Concrete Type descriptor.
         * @return Itanium-encoded type substring.
         */
        std::string encodeType(const Type& type)
        {
            // Builtins without qualifiers or pointers are never added to the substitution table.
            const bool isPlainBuiltin = !type.isReference && type.pointerDepth == 0
                && type.arrayLength == 0
                && !type.isConst && !type.isVolatile && !type.isPointeeConst && !type.isPointeeVolatile
                && type.base != BaseTypeKind::Struct && type.base != BaseTypeKind::Enum
                && type.base != BaseTypeKind::TemplateParam && type.base != BaseTypeKind::Function
                && type.base != BaseTypeKind::MemberPointer;
            if (isPlainBuiltin) {
                return encodeBaseType(type);
            }

            std::string core;
            if (type.base == BaseTypeKind::Struct || type.base == BaseTypeKind::Enum
                || type.base == BaseTypeKind::TemplateParam || type.base == BaseTypeKind::Function
                || type.base == BaseTypeKind::MemberPointer) {
                core = encodeRecordOrSpecial(type);
            } else {
                core = encodeBaseType(type);
            }

            std::string emitCur = core;
            std::string canonCur = core;
            if (core.size() >= 2 && core[0] == 'S' && core.back() == '_') {
                for (const auto& [k, idx] : subIndex_) {
                    if (formatSub(idx) == core) {
                        canonCur = k;
                        break;
                    }
                }
            }
            const bool baseConst = (type.pointerDepth == 0 && !type.isReference) ? type.isConst : type.isPointeeConst;
            const bool baseVol = (type.pointerDepth == 0 && !type.isReference) ? type.isVolatile : type.isPointeeVolatile;
            auto wrapStep = [&](std::string_view pfx) {
                canonCur = std::string(pfx) + canonCur;
                std::string subTok;
                if (findSub(canonCur, subTok)) {
                    emitCur = subTok;
                } else {
                    emitCur = std::string(pfx) + emitCur;
                    addSub(canonCur);
                }
            };
            if (baseVol) {
                wrapStep("V");
            }
            if (baseConst) {
                wrapStep("K");
            }
            for (uint8_t i = 0; i < type.pointerDepth; ++i) {
                wrapStep("P");
            }
            if (type.arrayLength > 0) {
                // [Itanium C++ ABI §5.1.5.2] Array type encoding A<dimension>_<element-type>.
                wrapStep("A" + std::to_string(type.arrayLength) + "_");
            }
            if (type.isReference) {
                wrapStep(type.isRvalueRef ? "O" : "R");
            }
            return emitCur;
        }

        /**
         * @brief Encode a record, enum, or special type with substitution lookup.
         * @param type Record or special Type descriptor.
         * @return Encoded substring or substitution token.
         */
        std::string encodeRecordOrSpecial(const Type& type)
        {
            const std::string raw = encodeName(type.structName, false, false);
            std::string subTok;
            if (findSub(raw, subTok)) {
                return subTok;
            }
            addSub(raw);
            return raw;
        }

        /**
         * @brief Encode a fundamental C++23 scalar type code.
         * @param type Scalar Type descriptor.
         * @return Itanium fundamental type code.
         */
        static std::string encodeBaseType(const Type& type)
        {
            switch (type.base) {
            case BaseTypeKind::Void:
                return "v";
            case BaseTypeKind::Bool:
                return "b";
            case BaseTypeKind::Int8:
                return "a";
            case BaseTypeKind::UInt8:
                return "h";
            case BaseTypeKind::Int16:
                return "s";
            case BaseTypeKind::UInt16:
                return "t";
            case BaseTypeKind::Int32:
                return "i";
            case BaseTypeKind::UInt32:
                return "j";
            case BaseTypeKind::Int64:
                return type.isLongLong ? "x" : "l";
            case BaseTypeKind::UInt64:
                return type.isLongLong ? "y" : "m";
            case BaseTypeKind::Float32:
                return "f";
            case BaseTypeKind::Float64:
                return "d";
            case BaseTypeKind::LongDouble:
                return "e";
            case BaseTypeKind::Char8:
                return "Du";
            case BaseTypeKind::Char16:
                return "Ds";
            case BaseTypeKind::Char32:
                return "Di";
            case BaseTypeKind::Wchar:
                return "w";
            case BaseTypeKind::NullPtr:
                return "Dn";
            case BaseTypeKind::Auto:
                return "Da";
            default:
                return "i";
            }
        }
    };

} // namespace

ABIInfo::ABIInfo(const TargetInfo& target)
    : target_(target)
{
}

TypeLayout ABIInfo::computeItaniumLayout(TypeKind type) const
{
    // [SysV AMD64 ABI §3.1.2] LP64 fundamental type sizes and alignments.
    switch (type) {
    case TypeKind::Void:
        return TypeLayout { 0, 1 };
    case TypeKind::Bool:
        return TypeLayout { target_.layout.boolSizeBytes, target_.layout.boolAlignBytes };
    case TypeKind::Int32:
        return TypeLayout { target_.layout.intSizeBytes, target_.layout.intAlignBytes };
    case TypeKind::Int64:
        return TypeLayout { target_.layout.longSizeBytes, target_.layout.longAlignBytes };
    case TypeKind::Float32:
        return TypeLayout { 4, 4 };
    case TypeKind::Float64:
        return TypeLayout { 8, 8 };
    }
    return TypeLayout { };
}

TypeLayout ABIInfo::computeItaniumLayout(const Type& type) const
{
    (void)target_;
    return TypeLayout { type.scalarSizeBytes(), type.scalarAlignBytes() };
}

TypeLayout ABIInfo::computeItaniumLayout(QualType type, const TypeSystem& types) const
{
    (void)target_;
    const auto [sz, align] = types.scalarSizeAndAlign(type);
    return TypeLayout { sz, align };
}

bool ABIInfo::isNonTrivialForCalls(const StructDecl* sd, const TranslationUnit* tu) const
{
    (void)target_;
    if (sd == nullptr) {
        return false;
    }
    // [Itanium C++ ABI §3.1.1] Non-trivial copy/move/dtor, virtual bases, or vptrs require invisible reference.
    if (sd->isPolymorphic || !sd->virtualBases.empty()) {
        return true;
    }
    if (sd->hasUserDeclaredCopyCtor || sd->hasUserDeclaredMoveCtor || sd->hasUserDeclaredDtor) {
        return true;
    }
    for (const BaseSubobjectInfo& base : sd->baseSubobjects) {
        const StructDecl* bSd = findStructInTU(tu, base.baseQualifiedName);
        if (bSd != nullptr && isNonTrivialForCalls(bSd, tu)) {
            return true;
        }
    }
    for (const StructField& f : sd->fields) {
        if (!f.type.isPointer() && !f.type.isReference && f.type.base == BaseTypeKind::Struct) {
            const StructDecl* fSd = findStructInTU(tu, f.type.structName);
            if (fSd != nullptr && isNonTrivialForCalls(fSd, tu)) {
                return true;
            }
        }
    }
    return false;
}

SysVAggregateABI ABIInfo::classifySysVStruct(const StructDecl* sd, const TranslationUnit* tu) const
{
    (void)target_;
    SysVAggregateABI res;
    if (sd == nullptr) {
        return res;
    }
    res.isAggregate = true;
    res.sizeBytes = std::max<uint64_t>(1u, sd->sizeBytes);
    res.alignBytes = std::max<uint64_t>(1u, sd->alignBytes);
    res.isNonTrivialForCalls = isNonTrivialForCalls(sd, tu);

    // [SysV AMD64 ABI §3.2.3] Aggregates > 16 bytes or non-trivial for calls pass/return in MEMORY.
    if (res.isNonTrivialForCalls || res.sizeBytes > 16u) {
        res.isMemory = true;
        res.eightbyteCount = 0;
        res.eightbytes[0] = SysVArgClass::Memory;
        res.eightbytes[1] = SysVArgClass::Memory;
        return res;
    }

    Type wrapT { };
    wrapT.base = BaseTypeKind::Struct;
    wrapT.structName = sd->qualifiedName.empty() ? sd->name : sd->qualifiedName;
    SysVArgClass ebs[2] { SysVArgClass::NoClass, SysVArgClass::NoClass };
    if (!classifyFieldsRecursive(wrapT, 0u, tu, ebs)) {
        res.isMemory = true;
        res.eightbyteCount = 0;
        res.eightbytes[0] = SysVArgClass::Memory;
        return res;
    }

    res.eightbytes[0] = ebs[0];
    res.eightbytes[1] = ebs[1];
    if (ebs[1] != SysVArgClass::NoClass) {
        res.eightbyteCount = 2;
    } else if (ebs[0] != SysVArgClass::NoClass) {
        res.eightbyteCount = 1;
    } else {
        res.eightbyteCount = 1;
        res.eightbytes[0] = SysVArgClass::Integer;
    }
    return res;
}

SysVParamABI ABIInfo::classifySysVType(const Type& type, const TranslationUnit* tu) const
{
    SysVParamABI out;
    if (type.isPointer() || type.isReference || type.isArray()
        || type.base == BaseTypeKind::Function || type.base == BaseTypeKind::MemberPointer
        || type.base == BaseTypeKind::NullPtr) {
        out.argClass = SysVArgClass::Integer;
        out.sizeBytes = 8;
        out.alignBytes = 8;
        out.eightbyteCount = 1;
        out.eightbytes[0] = SysVArgClass::Integer;
        return out;
    }
    if (type.base == BaseTypeKind::Struct) {
        const StructDecl* sd = findStructInTU(tu, type.structName);
        if (sd == nullptr) {
            return out;
        }
        const SysVAggregateABI agg = classifySysVStruct(sd, tu);
        out.isAggregate = true;
        out.isMemory = agg.isMemory;
        out.isNonTrivialForCalls = agg.isNonTrivialForCalls;
        out.sizeBytes = agg.sizeBytes;
        out.alignBytes = agg.alignBytes;
        out.eightbyteCount = agg.eightbyteCount;
        out.eightbytes[0] = agg.eightbytes[0];
        out.eightbytes[1] = agg.eightbytes[1];
        out.argClass = agg.isMemory ? SysVArgClass::Memory : agg.eightbytes[0];
        return out;
    }
    if (type.base == BaseTypeKind::Void) {
        out.argClass = SysVArgClass::NoClass;
        out.sizeBytes = 0;
        out.alignBytes = 1;
        out.eightbyteCount = 0;
        out.eightbytes[0] = SysVArgClass::NoClass;
        return out;
    }
    if (type.base == BaseTypeKind::Float32 || type.base == BaseTypeKind::Float64) {
        out.argClass = SysVArgClass::SSE;
        out.sizeBytes = type.scalarSizeBytes();
        out.alignBytes = type.scalarAlignBytes();
        out.eightbyteCount = 1;
        out.eightbytes[0] = SysVArgClass::SSE;
        return out;
    }
    if (type.base == BaseTypeKind::LongDouble) {
        out.argClass = SysVArgClass::X87;
        out.sizeBytes = 16;
        out.alignBytes = 16;
        out.eightbyteCount = 2;
        out.eightbytes[0] = SysVArgClass::X87;
        out.eightbytes[1] = SysVArgClass::X87;
        return out;
    }
    out.argClass = SysVArgClass::Integer;
    out.sizeBytes = type.scalarSizeBytes();
    out.alignBytes = type.scalarAlignBytes();
    out.eightbyteCount = 1;
    out.eightbytes[0] = SysVArgClass::Integer;
    return out;
}

std::string ABIInfo::mangleCanonicalType(QualType type, const TypeSystem& types) const
{
    (void)target_;
    if (!type.isValid()) {
        return "i";
    }

    std::string prefix;
    if (type.quals.isConst) {
        prefix.push_back('K');
    }
    if (type.quals.isVolatile) {
        prefix.push_back('V');
    }

    const TypeNode& n = types.nodeOf(type.id);
    switch (n.kind) {
    case TypeNodeKind::Builtin:
        switch (n.builtin) {
        case BuiltinTypeKind::Void:
            return prefix + "v";
        case BuiltinTypeKind::Bool:
            return prefix + "b";
        case BuiltinTypeKind::Char:
            return prefix + "c";
        case BuiltinTypeKind::SignedChar:
            return prefix + "a";
        case BuiltinTypeKind::UnsignedChar:
            return prefix + "h";
        case BuiltinTypeKind::Char8:
            return prefix + "Du";
        case BuiltinTypeKind::Char16:
            return prefix + "Ds";
        case BuiltinTypeKind::Char32:
            return prefix + "Di";
        case BuiltinTypeKind::Wchar:
            return prefix + "w";
        case BuiltinTypeKind::Short:
            return prefix + "s";
        case BuiltinTypeKind::UShort:
            return prefix + "t";
        case BuiltinTypeKind::Int:
            return prefix + "i";
        case BuiltinTypeKind::UInt:
            return prefix + "j";
        case BuiltinTypeKind::Long:
            return prefix + "l";
        case BuiltinTypeKind::ULong:
            return prefix + "m";
        case BuiltinTypeKind::LongLong:
            return prefix + "x";
        case BuiltinTypeKind::ULongLong:
            return prefix + "y";
        case BuiltinTypeKind::Float32:
            return prefix + "f";
        case BuiltinTypeKind::Float64:
            return prefix + "d";
        case BuiltinTypeKind::LongDouble:
            return prefix + "e";
        case BuiltinTypeKind::NullPtr:
            return prefix + "Dn";
        }
        return prefix + "i";
    case TypeNodeKind::Pointer:
        return prefix + "P" + mangleCanonicalType(n.pointee, types);
    case TypeNodeKind::LValueRef:
        return "R" + mangleCanonicalType(n.pointee, types);
    case TypeNodeKind::RValueRef:
        return "O" + mangleCanonicalType(n.pointee, types);
    case TypeNodeKind::Array:
        return "A" + std::to_string(n.arrayLength) + "_" + mangleCanonicalType(n.elementType, types);
    case TypeNodeKind::Function: {
        std::string out = "F";
        if (n.methodQuals.isConst) {
            out.push_back('K');
        }
        if (n.methodQuals.isVolatile) {
            out.push_back('V');
        }
        out.append(mangleCanonicalType(n.returnType, types));
        if (n.paramTypes.empty() && !n.isVariadic) {
            out.push_back('v');
        } else {
            for (const QualType& p : n.paramTypes) {
                out.append(mangleCanonicalType(p, types));
            }
            if (n.isVariadic) {
                out.push_back('z');
            }
        }
        out.push_back('E');
        return out;
    }
    case TypeNodeKind::MemberPointer:
        return prefix + "M" + mangleCanonicalType(n.classType, types) + mangleCanonicalType(n.memberType, types);
    case TypeNodeKind::Record:
    case TypeNodeKind::Enum:
    case TypeNodeKind::TemplateParam:
    case TypeNodeKind::TemplateSpec:
    case TypeNodeKind::Dependent:
        return prefix + encodeItaniumQualifiedName(n.name);
    case TypeNodeKind::PackExpansion:
        return "Dp" + mangleCanonicalType(n.pointee, types);
    case TypeNodeKind::Auto:
        return prefix + (n.isAutoDecltype ? "Dc" : "Da");
    case TypeNodeKind::Decltype:
        return n.pointee.isValid() ? mangleCanonicalType(n.pointee, types) : (prefix + "Dt");
    }
    return prefix + "i";
}

std::string ABIInfo::mangleItaniumSymbol(const FunctionDecl& func) const
{
    (void)target_;
    if (func.isConstructor && !func.ownerStruct.empty()) {
        return mangleCtorSymbol(func, CtorDtorVariant::Complete);
    }
    if (func.isDestructor && !func.ownerStruct.empty()) {
        return mangleDtorSymbol(func, CtorDtorVariant::Complete);
    }
    ItaniumMangler mangler;
    return mangler.mangleFunction(func);
}

std::string ABIInfo::mangleCtorSymbol(const FunctionDecl& func, CtorDtorVariant variant) const
{
    (void)target_;
    // [Itanium C++ ABI §5.1.4] Complete object constructor C1, base subobject constructor C2.
    const std::string_view code = (variant == CtorDtorVariant::Base) ? "C2" : "C1";
    ItaniumMangler mangler;
    return mangler.mangleFunction(func, code);
}

std::string ABIInfo::mangleDtorSymbol(const FunctionDecl& func, CtorDtorVariant variant) const
{
    (void)target_;
    // [Itanium C++ ABI §5.1.4] Deleting D0, complete D1, base subobject D2 destructors.
    std::string_view code = "D1";
    if (variant == CtorDtorVariant::Base) {
        code = "D2";
    } else if (variant == CtorDtorVariant::Deleting) {
        code = "D0";
    }
    ItaniumMangler mangler;
    return mangler.mangleFunction(func, code);
}

std::string ABIInfo::mangleVtableSymbol(std::string_view qualifiedName) const
{
    (void)target_;
    // [Itanium C++ ABI §5.1.4] Virtual table object symbol prefix _ZTV.
    return "_ZTV" + encodeItaniumQualifiedName(qualifiedName);
}

std::string ABIInfo::mangleVttSymbol(std::string_view qualifiedName) const
{
    (void)target_;
    // [Itanium C++ ABI §2.6.2] Construction virtual table table symbol prefix _ZTT.
    return "_ZTT" + encodeItaniumQualifiedName(qualifiedName);
}

std::string ABIInfo::mangleTypeInfoSymbol(std::string_view qualifiedName) const
{
    (void)target_;
    // [Itanium C++ ABI §5.1.4] Typeinfo object symbol prefix _ZTI.
    return "_ZTI" + encodeItaniumQualifiedName(qualifiedName);
}

std::string ABIInfo::mangleTypeInfoNameSymbol(std::string_view qualifiedName) const
{
    (void)target_;
    // [Itanium C++ ABI §5.1.4] Typeinfo NTBS name symbol prefix _ZTS.
    return "_ZTS" + encodeItaniumQualifiedName(qualifiedName);
}

std::string ABIInfo::mangleNonVirtualThunkSymbol(int64_t thisDelta, std::string_view targetMangled) const
{
    (void)target_;
    if (targetMangled.rfind("_Z", 0) == 0) {
        targetMangled.remove_prefix(2);
    }
    const uint64_t absDelta = static_cast<uint64_t>(thisDelta < 0 ? -thisDelta : thisDelta);
    return "_ZTh" + std::string(thisDelta < 0 ? "n" : "") + std::to_string(absDelta) + "_" + std::string(targetMangled);
}

std::string ABIInfo::mangleVirtualThunkSymbol(
    int64_t thisDelta,
    int64_t vcallOffset,
    std::string_view targetMangled) const
{
    (void)target_;
    if (targetMangled.rfind("_Z", 0) == 0) {
        targetMangled.remove_prefix(2);
    }
    const uint64_t absThis = static_cast<uint64_t>(thisDelta < 0 ? -thisDelta : thisDelta);
    const uint64_t absVcall = static_cast<uint64_t>(vcallOffset < 0 ? -vcallOffset : vcallOffset);
    return "_ZTv" + std::string(thisDelta < 0 ? "n" : "") + std::to_string(absThis)
        + "_" + std::string(vcallOffset < 0 ? "n" : "") + std::to_string(absVcall)
        + "_" + std::string(targetMangled);
}

std::string ABIInfo::mangleStaticLocalSymbol(
    const FunctionDecl& func,
    std::string_view varName,
    uint32_t disambiguator) const
{
    std::string fnMangled = mangleItaniumSymbol(func);
    if (fnMangled.rfind("_Z", 0) == 0) {
        fnMangled.erase(0, 2);
    }
    std::string out = "_ZZ" + fnMangled + "E" + std::to_string(varName.size()) + std::string(varName);
    if (disambiguator > 0u) {
        out.push_back('_');
        out.append(std::to_string(disambiguator - 1u));
    }
    return out;
}

std::string ABIInfo::mangleGuardSymbol(
    const FunctionDecl& func,
    std::string_view varName,
    uint32_t disambiguator) const
{
    std::string fnMangled = mangleItaniumSymbol(func);
    if (fnMangled.rfind("_Z", 0) == 0) {
        fnMangled.erase(0, 2);
    }
    std::string out = "_ZGVZ" + fnMangled + "E" + std::to_string(varName.size()) + std::string(varName);
    if (disambiguator > 0u) {
        out.push_back('_');
        out.append(std::to_string(disambiguator - 1u));
    }
    return out;
}

SysVArgClass ABIInfo::classifySysVArg(TypeKind type) const
{
    (void)target_;
    if (type == TypeKind::Void) {
        return SysVArgClass::NoClass;
    }
    if (type == TypeKind::Float32 || type == TypeKind::Float64) {
        // [SysV AMD64 ABI §3.2.3] Scalar float and double types classify as SSE.
        return SysVArgClass::SSE;
    }
    // [SysV AMD64 ABI §3.2.3] Scalar integral and boolean types classify as INTEGER.
    return SysVArgClass::Integer;
}

int ABIInfo::sysVParamRegisterIndex(size_t paramIndex)
{
    // [SysV AMD64 ABI §3.2.3] First 6 integer arguments pass in RDI, RSI, RDX, RCX, R8, R9.
    if (paramIndex < 6) {
        return static_cast<int>(paramIndex);
    }
    return -1;
}

int ABIInfo::sysVFloatParamRegisterIndex(size_t fpIndex)
{
    // [SysV AMD64 ABI §3.2.3] First 8 floating-point arguments pass in XMM0 through XMM7.
    if (fpIndex < 8) {
        return static_cast<int>(fpIndex);
    }
    return -1;
}

} // namespace compiler
