/**
 * @file SemaCoreType1.cpp
 * @brief Type resolution and template argument substitution helpers for Sema::resolveType (part 1 of 3).
 */
#include "SemaCoreTypeInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreType1LocalTag { };

template <> struct SemaAccess<SemaCoreType1LocalTag> {
    struct DecltypeGuard {
        uint32_t& depth;
        bool& uneval;
        bool savedUneval;
        std::vector<std::string>& activeNs;
        std::vector<std::string> savedNs;
        DecltypeGuard(uint32_t& d, bool& u, std::vector<std::string>& ns, const std::vector<std::string>& newNs)
            : depth(d)
            , uneval(u)
            , savedUneval(u)
            , activeNs(ns)
            , savedNs(ns)
        {
            ++depth;
            uneval = true;
            if (!newNs.empty()) {
                activeNs = newNs;
            }
        }
        DecltypeGuard(const DecltypeGuard&)            = delete;
        DecltypeGuard& operator=(const DecltypeGuard&) = delete;
        DecltypeGuard(DecltypeGuard&&)                 = delete;
        DecltypeGuard& operator=(DecltypeGuard&&)      = delete;
        ~DecltypeGuard()
        {
            --depth;
            uneval   = savedUneval;
            activeNs = std::move(savedNs);
        }
    };
    struct NttpKeyTask {
        const APValue* ap { nullptr };
        const char* literal { nullptr };
        std::string text {};
    };

    static void applyDecltypeQuals(compiler::parse::Type& dt, const compiler::parse::Type& wrapper)
    {
        if (wrapper.pointerDepth > 0) {
            dt.pointerDepth = static_cast<uint8_t>(dt.pointerDepth + wrapper.pointerDepth);
            dt.isReference  = false;
            dt.isRvalueRef  = false;
        }
        if (wrapper.isReference) {
            if (dt.isReference) {
                // [ISO/IEC 14882:2024 §9.3.4.3/6] Reference collapsing.
                dt.isRvalueRef = dt.isRvalueRef && wrapper.isRvalueRef;
            } else {
                dt.isReference = true;
                dt.isRvalueRef = wrapper.isRvalueRef;
            }
        }
        if (!dt.isReference) {
            dt.isConst    = dt.isConst || wrapper.isConst;
            dt.isVolatile = dt.isVolatile || wrapper.isVolatile;
        }
        if (dt.isReference || dt.isPointer()) {
            dt.isPointeeConst    = dt.isPointeeConst || wrapper.isPointeeConst;
            dt.isPointeeVolatile = dt.isPointeeVolatile || wrapper.isPointeeVolatile;
        }
    }

    static bool isDecltypeIdExpr(const compiler::parse::Expr* expr)
    {
        return (dynamic_cast<const compiler::parse::DeclRefExpr*>(expr) != nullptr)
            || (dynamic_cast<const compiler::parse::QualifiedRefExpr*>(expr) != nullptr)
            || (dynamic_cast<const compiler::parse::MemberExpr*>(expr) != nullptr);
    }

    static compiler::parse::Type resolveDecltypeSpec(
        Sema& self, const compiler::parse::Type& type, const std::vector<std::string>& scopeNamespaces)
    {
        // [ISO/IEC 14882:2024 §9.2.9.5] Evaluate decltype(expr) in an unevaluated context.
        static thread_local uint32_t s_decltypeDepth = 0u;
        if (s_decltypeDepth >= 16u) {
            return type;
        }
        DecltypeGuard guard(s_decltypeDepth, self.inUnevaluatedContext_, self.activeNamespaces_, scopeNamespaces);
        const size_t savedDiags = self.diagnostics_.snapshot();
        const bool ok           = self.analyzeExpr(type.decltypeExpr) && (self.diagnostics_.snapshot() == savedDiags);
        if (!ok) {
            self.diagnostics_.restore(savedDiags);
            compiler::parse::Type failT {};
            failT.base       = compiler::parse::BaseTypeKind::Struct;
            failT.structName = "__dependent_failure::decltype";
            return failT;
        }
        compiler::parse::Type dt   = type.decltypeExpr->richType;
        dt.decltypeExpr            = nullptr;
        dt.isDecltypeParenthesized = false;
        dt.canonicalType           = compiler::parse::QualType {};
        if (!type.memberTypeName.empty()) {
            dt.isReference                   = false;
            dt.isRvalueRef                   = false;
            dt.isConst                       = false;
            dt.isVolatile                    = false;
            dt.isPointeeConst                = false;
            dt.isPointeeVolatile             = false;
            dt.pointerDepth                  = 0;
            dt.memberTypeName                = type.memberTypeName;
            const compiler::parse::Type memT = self.resolveType(dt, scopeNamespaces);
            return detail::applyQualifiers(self, memT, type);
        }
        adjustDecltypeValueCategory(self, type, dt);
        applyDecltypeQuals(dt, type);
        return self.resolveType(dt, scopeNamespaces);
    }

    static void adjustDecltypeValueCategory(
        const Sema& self, const compiler::parse::Type& type, compiler::parse::Type& dt)
    {
        if (!isDecltypeIdExpr(type.decltypeExpr) || type.isDecltypeParenthesized) {
            if (!dt.isReference && type.decltypeExpr->isLValue) {
                dt.isReference = true;
                dt.isRvalueRef = false;
                if (dt.isConst && !dt.isPointer()) {
                    dt.isPointeeConst = true;
                    dt.isConst        = false;
                }
            }
            return;
        }
        const auto* dref = dynamic_cast<const compiler::parse::DeclRefExpr*>(type.decltypeExpr);
        if ((dref != nullptr) && !dt.isReference && !dt.isPointer() && self.nttpValues_.contains(dref->name)) {
            // [ISO/IEC 14882:2024 §9.2.9.5] decltype(id-expr) of a class NTTP yields non-const type.
            dt.isConst = false;
        }
    }

    static void pushNttpLiteral(std::vector<NttpKeyTask>& work, const char* lit)
    {
        NttpKeyTask t {};
        t.literal = lit;
        work.push_back(t);
    }

    static void pushNttpAp(std::vector<NttpKeyTask>& work, const APValue* ap)
    {
        NttpKeyTask t {};
        t.ap = ap;
        work.push_back(t);
    }

    static void pushNttpStructTasks(const APValue& ap, std::vector<NttpKeyTask>& work, std::string& out)
    {
        out.append("__nttp_s:");
        out.append(ap.valueType.structName);
        out.push_back('{');
        std::vector<std::string> fNames;
        fNames.reserve(ap.fields.size());
        for (const auto& [fname, fval] : ap.fields) {
            (void)fval;
            fNames.push_back(fname);
        }
        std::sort(fNames.begin(), fNames.end());
        pushNttpLiteral(work, "}");
        for (size_t i = fNames.size(); i > 0u; --i) {
            const std::string& fname = fNames[i - 1u];
            pushNttpAp(work, &ap.fields.at(fname));
            NttpKeyTask label {};
            label.text = (i > 1u ? "," : "") + fname + "=";
            work.push_back(std::move(label));
        }
    }

    static std::string formatNttpKey(const APValue& root)
    {
        std::string out;
        std::vector<NttpKeyTask> work;
        pushNttpAp(work, &root);
        while (!work.empty()) {
            const NttpKeyTask task = std::move(work.back());
            work.pop_back();
            if (task.literal != nullptr) {
                out.append(task.literal);
                continue;
            }
            if (!task.text.empty()) {
                out.append(task.text);
                continue;
            }
            appendNttpApTask(*task.ap, work, out);
        }
        return out;
    }

    static void pushNttpArrayTasks(const APValue& ap, std::vector<NttpKeyTask>& work, std::string& out)
    {
        out.append("__nttp_a:{");
        pushNttpLiteral(work, "}");
        for (size_t i = ap.elements.size(); i > 0u; --i) {
            pushNttpAp(work, &ap.elements[i - 1u]);
            if (i > 1u) {
                pushNttpLiteral(work, ",");
            }
        }
    }

    static bool isNullNttpPtr(const APValue& ap)
    {
        return ((ap.kind == APValueKind::Pointer) || (ap.kind == APValueKind::MemberPointer)) && (ap.objectId == 0u)
            && ap.memberName.empty() && ap.globalObjectName.empty();
    }

    static void appendNttpApTask(const APValue& ap, std::vector<NttpKeyTask>& work, std::string& out)
    {
        if (ap.kind == APValueKind::Int) {
            out.append(std::to_string(ap.intVal));
            return;
        }
        if (ap.kind == APValueKind::Float) {
            out.append("__nttp_f:" + std::to_string(std::bit_cast<uint64_t>(ap.floatVal)) + (ap.isFloat32 ? "f" : "d"));
            return;
        }
        if (ap.kind == APValueKind::Struct) {
            pushNttpStructTasks(ap, work, out);
            return;
        }
        if (ap.kind == APValueKind::Array) {
            pushNttpArrayTasks(ap, work, out);
            return;
        }
        out.append(isNullNttpPtr(ap) ? "__nttp_null" : "__nttp_v");
    }

    static bool tryResolveFnPtrNttp(compiler::parse::Type& type)
    {
        if ((type.nonTypeExpr->richType.base != compiler::parse::BaseTypeKind::Void)
            || (type.nonTypeExpr->richType.pointerDepth != 1)) {
            return false;
        }
        const auto* dr = dynamic_cast<const compiler::parse::DeclRefExpr*>(type.nonTypeExpr);
        const auto* qr = dynamic_cast<const compiler::parse::QualifiedRefExpr*>(type.nonTypeExpr);
        if ((dr == nullptr) && (qr == nullptr)) {
            return false;
        }
        // [ISO/IEC 14882:2024 §13.4.3] Accept function pointer as non-type template argument.
        std::string fnKey;
        if (dr != nullptr) {
            fnKey = dr->name;
        } else {
            fnKey = qr->resolvedQualifiedName.empty() ? qr->name : qr->resolvedQualifiedName;
        }
        type.base        = compiler::parse::BaseTypeKind::TemplateParam;
        type.structName  = fnKey;
        type.nonTypeExpr = nullptr;
        return true;
    }

    static compiler::parse::Type resolveNonTypeExprType(
        Sema& self, compiler::parse::Type type, const std::vector<std::string>& scopeNamespaces)
    {
        const std::vector<std::string> savedNs = self.activeNamespaces_;
        if (!scopeNamespaces.empty()) {
            self.activeNamespaces_ = scopeNamespaces;
        }
        const compiler::parse::Type result = resolveNonTypeExprTypeBody(self, std::move(type));
        self.activeNamespaces_             = savedNs;
        return result;
    }

    static compiler::parse::Type resolveNonTypeExprTypeBody(Sema& self, compiler::parse::Type type)
    {
        if (!self.analyzeExpr(type.nonTypeExpr)) {
            return type;
        }
        int64_t val = 0;
        APValue apVal;
        if (self.evalConstExpr(type.nonTypeExpr, val)) {
            type.base        = compiler::parse::BaseTypeKind::TemplateParam;
            type.structName  = (type.nonTypeExpr->richType.base == compiler::parse::BaseTypeKind::Bool)
                 ? (val != 0 ? "true" : "false")
                 : std::to_string(val);
            type.nonTypeExpr = nullptr;
            return type;
        }
        if (self.evalConstValue(type.nonTypeExpr, apVal)
            && ((apVal.kind == APValueKind::Float) || (apVal.kind == APValueKind::Struct))) {
            // [ISO/IEC 14882:2024 §13.4.3] Accept floating-point and structural class NTTPs.
            const std::string key = formatNttpKey(apVal);
            self.nttpValues_[key] = apVal;
            type.base             = compiler::parse::BaseTypeKind::TemplateParam;
            type.structName       = key;
            type.nonTypeExpr      = nullptr;
            return type;
        }
        if (!tryResolveFnPtrNttp(type)) {
            // [ISO/IEC 14882:2024 §13.4.3] Non-type template arguments require constant expressions.
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::ConstEvalRequired, type.nonTypeExpr->location,
                "non-type template argument");
        }
        return type;
    }

    static compiler::parse::Type resolveUnderlyingTypeIntrinsic(
        Sema& self, compiler::parse::Type type, const std::vector<std::string>& scopeNamespaces)
    {
        // [ISO/IEC 14882:2024 §21.3.7.7] Resolve __underlying_type(Enum) intrinsic type specifier.
        const compiler::parse::Type inner = self.resolveType(type.templateArgs[0], scopeNamespaces);
        if ((inner.base != compiler::parse::BaseTypeKind::Enum) || inner.isPointer() || inner.isReference) {
            type.templateArgs[0] = inner;
            return type;
        }
        compiler::parse::Type baseOut {};
        baseOut.base                            = inner.enumUnderlyingBase;
        const decltype((self.enums_).end()) eit = self.enums_.find(inner.structName);
        if ((eit != self.enums_.end()) && (eit->second != nullptr)) {
            baseOut = eit->second->underlyingType;
        }
        baseOut.isConst           = type.isConst;
        baseOut.isVolatile        = type.isVolatile;
        baseOut.isPointeeConst    = type.isPointeeConst;
        baseOut.isPointeeVolatile = type.isPointeeVolatile;
        baseOut.pointerDepth      = type.pointerDepth;
        baseOut.isReference       = type.isReference;
        baseOut.isRvalueRef       = type.isRvalueRef;
        baseOut.arrayLength       = type.arrayLength;
        baseOut.canonicalType     = compiler::parse::QualType {};
        return baseOut;
    }

    static bool canonicalReachesFunction(const compiler::parse::TypeSystem& ts, compiler::parse::QualType probe)
    {
        while (probe.isValid()) {
            const compiler::parse::TypeNodeKind pk = ts.kindOf(probe);
            if (pk == compiler::parse::TypeNodeKind::Function) {
                return true;
            }
            if ((pk == compiler::parse::TypeNodeKind::LValueRef) || (pk == compiler::parse::TypeNodeKind::RValueRef)
                || (pk == compiler::parse::TypeNodeKind::Pointer)) {
                probe = ts.nodeOf(probe.id).pointee;
                continue;
            }
            if (pk == compiler::parse::TypeNodeKind::Array) {
                probe = ts.nodeOf(probe.id).elementType;
                continue;
            }
            break;
        }
        return false;
    }

    static compiler::parse::QualType resolveCanonicalFnPart(Sema& self, compiler::parse::TypeSystem& ts,
        compiler::parse::QualType qt, const std::vector<std::string>& scopeNamespaces)
    {
        if (!qt.isValid()) {
            return qt;
        }
        compiler::parse::Type t = self.resolveType(ts.toLegacyType(qt), scopeNamespaces);
        if (((t.base == compiler::parse::BaseTypeKind::Function)
                || (t.base == compiler::parse::BaseTypeKind::MemberPointer))
            && t.canonicalType.isValid()) {
            return t.canonicalType;
        }
        t.canonicalType = compiler::parse::QualType {};
        return ts.internLegacyType(t);
    }

    static compiler::parse::QualType resolveCanonicalFnWrapper(Sema& self, compiler::parse::TypeSystem& ts,
        compiler::parse::QualType root, const std::vector<std::string>& scopeNamespaces)
    {
        std::vector<compiler::parse::TypeNode> wrappers;
        std::vector<compiler::parse::CVQualifiers> quals;
        compiler::parse::QualType cur = root;
        while (cur.isValid() && (ts.kindOf(cur) != compiler::parse::TypeNodeKind::Function)) {
            const compiler::parse::TypeNode node = ts.nodeOf(cur.id);
            wrappers.push_back(node);
            quals.push_back(cur.quals);
            cur = (node.kind == compiler::parse::TypeNodeKind::Array) ? node.elementType : node.pointee;
        }
        if (!cur.isValid()) {
            return root;
        }
        const compiler::parse::TypeNode fnNode = ts.nodeOf(cur.id);
        const compiler::parse::QualType retQt  = resolveCanonicalFnPart(self, ts, fnNode.returnType, scopeNamespaces);
        std::vector<compiler::parse::QualType> params;
        params.reserve(fnNode.paramTypes.size());
        for (const compiler::parse::QualType pqt : fnNode.paramTypes) {
            params.push_back(resolveCanonicalFnPart(self, ts, pqt, scopeNamespaces));
        }
        compiler::parse::QualType rebuilt = ts.getFunctionType(
            retQt, std::move(params), fnNode.isVariadic, fnNode.isNoexcept, fnNode.methodQuals, fnNode.refQual);
        return rewrapCanonicalWrappers(ts, rebuilt, wrappers, quals);
    }

    static compiler::parse::QualType rewrapCanonicalWrappers(compiler::parse::TypeSystem& ts,
        compiler::parse::QualType inner, const std::vector<compiler::parse::TypeNode>& wrappers,
        const std::vector<compiler::parse::CVQualifiers>& quals)
    {
        for (size_t i = wrappers.size(); i > 0u; --i) {
            const compiler::parse::TypeNode& node = wrappers[i - 1u];
            if (node.kind == compiler::parse::TypeNodeKind::LValueRef) {
                inner = ts.getLValueRefTo(inner);
            } else if (node.kind == compiler::parse::TypeNodeKind::RValueRef) {
                inner = ts.getRValueRefTo(inner);
            } else if (node.kind == compiler::parse::TypeNodeKind::Pointer) {
                inner = ts.getPointerTo(inner, quals[i - 1u]);
            } else if (node.kind == compiler::parse::TypeNodeKind::Array) {
                inner = ts.getArrayOf(inner, node.arrayLength, node.arrayLengthParam);
            }
            // No action required for remaining cases.
        }
        return inner;
    }

    static bool lookupArrayBoundInNs(
        const Sema& self, const std::vector<std::string>& nsList, const std::string& pname, int64_t& outLen)
    {
        for (size_t n = nsList.size(); n > 0; --n) {
            std::string prefix;
            if (nsList[n - 1].find("::") != std::string::npos) {
                prefix = nsList[n - 1];
            } else {
                for (size_t i = 0; i < n; ++i) {
                    if (i > 0) {
                        prefix.append("::");
                    }
                    prefix.append(nsList[i]);
                }
            }
            const decltype((self.constants_).end()) cit = self.constants_.find(prefix + "::" + pname);
            if (cit != self.constants_.end()) {
                outLen = cit->second;
                return true;
            }
        }
        return false;
    }

    static bool lookupArrayBoundInUsings(const Sema& self, const std::string& pname, int64_t& outLen)
    {
        using bitIter = decltype((self.blockUsings_).rbegin());
        for (bitIter bit = self.blockUsings_.rbegin(); bit != self.blockUsings_.rend(); ++bit) {
            for (const compiler::parse::UsingDecl* ud : *bit) {
                if ((ud == nullptr) || !ud->isDirective || ud->name.empty()) {
                    continue;
                }
                std::string nsTarget;
                for (const std::string& seg : ud->scopes) {
                    if (!nsTarget.empty()) {
                        nsTarget.append("::");
                    }
                    nsTarget.append(seg);
                }
                if (!nsTarget.empty()) {
                    nsTarget.append("::");
                }
                nsTarget.append(ud->name);
                const decltype((self.constants_).end()) cit = self.constants_.find(nsTarget + "::" + pname);
                if (cit != self.constants_.end()) {
                    outLen = cit->second;
                    return true;
                }
            }
        }
        return false;
    }
};

namespace detail {

bool canonicalReachesFunction(const compiler::parse::TypeSystem& ts, compiler::parse::QualType probe)
{
    return SemaAccess<SemaCoreType1LocalTag>::canonicalReachesFunction(ts, probe);
}

bool lookupArrayBoundInNs(
    const Sema& self, const std::vector<std::string>& nsList, const std::string& pname, int64_t& outLen)
{
    return SemaAccess<SemaCoreType1LocalTag>::lookupArrayBoundInNs(self, nsList, pname, outLen);
}

bool lookupArrayBoundInUsings(const Sema& self, const std::string& pname, int64_t& outLen)
{
    return SemaAccess<SemaCoreType1LocalTag>::lookupArrayBoundInUsings(self, pname, outLen);
}

compiler::parse::QualType resolveCanonicalFnWrapper(Sema& self, compiler::parse::TypeSystem& ts,
    compiler::parse::QualType root, const std::vector<std::string>& scopeNamespaces)
{
    return SemaAccess<SemaCoreType1LocalTag>::resolveCanonicalFnWrapper(self, ts, root, scopeNamespaces);
}

compiler::parse::Type resolveDecltypeSpec(
    Sema& self, const compiler::parse::Type& type, const std::vector<std::string>& scopeNamespaces)
{
    return SemaAccess<SemaCoreType1LocalTag>::resolveDecltypeSpec(self, type, scopeNamespaces);
}

compiler::parse::Type resolveNonTypeExprType(
    Sema& self, compiler::parse::Type type, const std::vector<std::string>& scopeNamespaces)
{
    return SemaAccess<SemaCoreType1LocalTag>::resolveNonTypeExprType(self, type, scopeNamespaces);
}

compiler::parse::Type resolveUnderlyingTypeIntrinsic(
    Sema& self, compiler::parse::Type type, const std::vector<std::string>& scopeNamespaces)
{
    return SemaAccess<SemaCoreType1LocalTag>::resolveUnderlyingTypeIntrinsic(self, type, scopeNamespaces);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
