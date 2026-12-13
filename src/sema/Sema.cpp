/**
 * @file Sema.cpp
 * @brief Semantic analysis, template instantiation, constexpr evaluation, and struct layout.
 */
#include "compiler/sema/Sema.hpp"

#include <algorithm>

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
        return !u.isArray() && (u.isPointer() || u.isIntegral() || u.base == BaseTypeKind::Enum || u.base == BaseTypeKind::NullPtr);
    }

    /**
     * @brief Compute usual arithmetic conversion type for two scalar operands.
     * @param lhs Left operand type.
     * @param rhs Right operand type.
     * @return Common promoted Type.
     */
    Type promoteScalarTypes(const Type& lhs, const Type& rhs)
    {
        if (lhs.isPointer()) {
            return lhs;
        }
        if (rhs.isPointer()) {
            return rhs;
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
     * @brief Substitute template parameter bindings into a Type.
     * @param t Pattern Type.
     * @param typeBindings Map from template parameter name to concrete Type.
     * @return Substituted Type.
     */
    Type substituteType(const Type& t, const std::unordered_map<std::string, Type>& typeBindings)
    {
        if (t.base == BaseTypeKind::Struct || t.base == BaseTypeKind::TemplateParam) {
            const auto it = typeBindings.find(t.structName);
            if (it != typeBindings.end()) {
                Type out = it->second;
                if (t.pointerDepth > 0) {
                    out.isPointeeConst = out.isPointeeConst || out.isConst || t.isPointeeConst;
                    out.isPointeeVolatile = out.isPointeeVolatile || out.isVolatile || t.isPointeeVolatile;
                    out.isConst = t.isConst;
                    out.isVolatile = t.isVolatile;
                    out.pointerDepth = static_cast<uint8_t>(out.pointerDepth + t.pointerDepth);
                } else {
                    out.isConst = out.isConst || t.isConst;
                    out.isVolatile = out.isVolatile || t.isVolatile;
                }
                out.isReference = out.isReference || t.isReference;
                if (t.arrayLength > 0) {
                    out.arrayLength = t.arrayLength;
                }
                return out;
            }
        }
        Type out = t;
        for (Type& arg : out.templateArgs) {
            arg = substituteType(arg, typeBindings);
        }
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
     * @brief Clone an Expr AST subtree while substituting template type and value parameters.
     * @param expr Source expression.
     * @param typeBindings Type parameter map.
     * @param valBindings Non-type parameter integer map.
     * @param owner TranslationUnit owning newly allocated AST nodes.
     * @return Cloned Expr pointer.
     */
    Expr* cloneExpr(
        const Expr* expr,
        const std::unordered_map<std::string, Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings,
        TranslationUnit* owner)
    {
        if (expr == nullptr) {
            return nullptr;
        }
        auto keep = [&](auto ptr) {
            auto* raw = ptr.get();
            owner->synthesizedNodes.push_back(std::move(ptr));
            return raw;
        };

        if (const auto* il = dynamic_cast<const IntLiteralExpr*>(expr)) {
            auto n = std::make_unique<IntLiteralExpr>(*il);
            return keep(std::move(n));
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
            for (auto& vec : n->scopeTemplateArgs) {
                for (Type& t : vec) {
                    t = substituteType(t, typeBindings);
                }
            }
            for (Type& t : n->templateArgs) {
                t = substituteType(t, typeBindings);
            }
            return keep(std::move(n));
        }
        if (const auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
            auto n = std::make_unique<UnaryExpr>(*un);
            n->operand = cloneExpr(un->operand, typeBindings, valBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* inc = dynamic_cast<const IncDecExpr*>(expr)) {
            auto n = std::make_unique<IncDecExpr>(*inc);
            n->operand = cloneExpr(inc->operand, typeBindings, valBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
            auto n = std::make_unique<BinaryExpr>(*bin);
            n->lhs = cloneExpr(bin->lhs, typeBindings, valBindings, owner);
            n->rhs = cloneExpr(bin->rhs, typeBindings, valBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
            auto n = std::make_unique<TernaryExpr>(*tern);
            n->condition = cloneExpr(tern->condition, typeBindings, valBindings, owner);
            n->thenExpr = cloneExpr(tern->thenExpr, typeBindings, valBindings, owner);
            n->elseExpr = cloneExpr(tern->elseExpr, typeBindings, valBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
            auto n = std::make_unique<CastExpr>(*cast);
            n->targetType = substituteType(cast->targetType, typeBindings);
            n->expr = cloneExpr(cast->expr, typeBindings, valBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* sz = dynamic_cast<const SizeofExpr*>(expr)) {
            auto n = std::make_unique<SizeofExpr>(*sz);
            n->queryType = substituteType(sz->queryType, typeBindings);
            n->queryExpr = cloneExpr(sz->queryExpr, typeBindings, valBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* al = dynamic_cast<const AlignofExpr*>(expr)) {
            auto n = std::make_unique<AlignofExpr>(*al);
            n->queryType = substituteType(al->queryType, typeBindings);
            return keep(std::move(n));
        }
        if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
            auto n = std::make_unique<MemberExpr>(*mem);
            n->base = cloneExpr(mem->base, typeBindings, valBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* sub = dynamic_cast<const SubscriptExpr*>(expr)) {
            auto n = std::make_unique<SubscriptExpr>(*sub);
            n->base = cloneExpr(sub->base, typeBindings, valBindings, owner);
            n->index = cloneExpr(sub->index, typeBindings, valBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
            auto n = std::make_unique<CallExpr>(*call);
            n->calleeExpr = cloneExpr(call->calleeExpr, typeBindings, valBindings, owner);
            for (Type& t : n->templateArgs) {
                t = substituteType(t, typeBindings);
            }
            for (Expr*& arg : n->args) {
                arg = cloneExpr(arg, typeBindings, valBindings, owner);
            }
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
     * @return Cloned Stmt pointer.
     */
    Stmt* cloneStmt(
        const Stmt* stmt,
        const std::unordered_map<std::string, Type>& typeBindings,
        const std::unordered_map<std::string, int64_t>& valBindings,
        TranslationUnit* owner)
    {
        if (stmt == nullptr) {
            return nullptr;
        }
        auto keep = [&](auto ptr) {
            auto* raw = ptr.get();
            owner->synthesizedNodes.push_back(std::move(ptr));
            return raw;
        };

        if (const auto* block = dynamic_cast<const CompoundStmt*>(stmt)) {
            auto n = std::make_unique<CompoundStmt>();
            n->location = block->location;
            for (const Stmt* s : block->statements) {
                n->statements.push_back(cloneStmt(s, typeBindings, valBindings, owner));
            }
            return keep(std::move(n));
        }
        if (const auto* vd = dynamic_cast<const VarDeclStmt*>(stmt)) {
            auto n = std::make_unique<VarDeclStmt>(*vd);
            n->richType = substituteType(vd->richType, typeBindings);
            n->type = n->richType.toTypeKind();
            n->initializer = cloneExpr(vd->initializer, typeBindings, valBindings, owner);
            for (Expr*& e : n->initValues) {
                e = cloneExpr(e, typeBindings, valBindings, owner);
            }
            return keep(std::move(n));
        }
        if (const auto* ret = dynamic_cast<const ReturnStmt*>(stmt)) {
            auto n = std::make_unique<ReturnStmt>();
            n->location = ret->location;
            n->value = cloneExpr(ret->value, typeBindings, valBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* es = dynamic_cast<const ExprStmt*>(stmt)) {
            auto n = std::make_unique<ExprStmt>();
            n->location = es->location;
            n->expr = cloneExpr(es->expr, typeBindings, valBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
            auto n = std::make_unique<IfStmt>();
            n->location = ifs->location;
            n->condition = cloneExpr(ifs->condition, typeBindings, valBindings, owner);
            n->thenBranch = cloneStmt(ifs->thenBranch, typeBindings, valBindings, owner);
            n->elseBranch = cloneStmt(ifs->elseBranch, typeBindings, valBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
            auto n = std::make_unique<WhileStmt>();
            n->location = ws->location;
            n->condition = cloneExpr(ws->condition, typeBindings, valBindings, owner);
            n->body = cloneStmt(ws->body, typeBindings, valBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
            auto n = std::make_unique<ForStmt>();
            n->location = fs->location;
            n->init = cloneStmt(fs->init, typeBindings, valBindings, owner);
            n->condition = cloneExpr(fs->condition, typeBindings, valBindings, owner);
            n->increment = cloneExpr(fs->increment, typeBindings, valBindings, owner);
            n->body = cloneStmt(fs->body, typeBindings, valBindings, owner);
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
            n->condition = cloneExpr(sa->condition, typeBindings, valBindings, owner);
            return keep(std::move(n));
        }
        if (const auto* asms = dynamic_cast<const AsmStmt*>(stmt)) {
            auto n = std::make_unique<AsmStmt>(*asms);
            for (auto& op : n->outputs) {
                op.expr = cloneExpr(op.expr, typeBindings, valBindings, owner);
            }
            for (auto& op : n->inputs) {
                op.expr = cloneExpr(op.expr, typeBindings, valBindings, owner);
            }
            return keep(std::move(n));
        }
        return nullptr;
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
    globals_.clear();
    constants_.clear();
    aliases_.clear();
    structs_.clear();
    enums_.clear();
    templates_.clear();
    scopes_.clear();
    activeNamespaces_.clear();
    activeStruct_.clear();
    loopDepth_ = 0;

    // 1. Register templates.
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

        const auto it = functions_.find(fn->qualifiedName);
        if (it != functions_.end()) {
            if (!fn->isDeclarationOnly && it->second.hasBody) {
                diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, fn->location, fn->name);
                return false;
            }
            if (it->second.returnType != fn->returnRichType || it->second.paramTypes != paramTypes) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, fn->location, fn->name);
                return false;
            }
            if (!fn->isDeclarationOnly) {
                it->second.hasBody = true;
                it->second.decl = fn;
            }
        } else {
            functions_.emplace(
                fn->qualifiedName,
                FunctionSignature {
                    fn->returnRichType,
                    std::move(paramTypes),
                    fn->linkage,
                    !fn->isDeclarationOnly,
                    fn->isConstexpr,
                    fn->isMemberMethod,
                    fn->ownerStruct,
                    fn });
        }
        return true;
    };

    // 5. Register struct methods and free functions.
    for (StructDecl* sd : tu->structs) {
        for (FunctionDecl* method : sd->methods) {
            if (!registerFunc(method)) {
                return false;
            }
        }
    }
    for (FunctionDecl* fn : tu->functions) {
        if (!registerFunc(fn)) {
            return false;
        }
    }

    // 6. Register and check global variables.
    for (GlobalVarDecl* gv : tu->globals) {
        gv->type = resolveType(gv->type, { });
        globals_[gv->qualifiedName] = gv->type;
        if (gv->initializer != nullptr) {
            if (!analyzeExpr(gv->initializer)) {
                return false;
            }
            if (gv->isConstexpr || gv->type.isIntegral() || gv->type.base == BaseTypeKind::Enum) {
                int64_t val = 0;
                if (evalConstExpr(gv->initializer, val)) {
                    constants_[gv->qualifiedName] = val;
                }
            }
        }
        for (Expr* elem : gv->initValues) {
            if (!analyzeExpr(elem)) {
                return false;
            }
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

    // 8. Analyze function bodies (iterate by index because template calls may append instantiated functions).
    for (size_t idx = 0; idx < tu->functions.size(); ++idx) {
        FunctionDecl* fn = tu->functions[idx];
        if (!fn->isDeclarationOnly) {
            if (!analyzeFunction(fn)) {
                return false;
            }
        }
    }

    for (size_t sIdx = 0; sIdx < tu->structs.size(); ++sIdx) {
        StructDecl* sd = tu->structs[sIdx];
        for (size_t mIdx = 0; mIdx < sd->methods.size(); ++mIdx) {
            FunctionDecl* method = sd->methods[mIdx];
            if (!method->isDeclarationOnly) {
                if (!analyzeFunction(method)) {
                    return false;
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
        if (wrapper.arrayLength > 0) {
            base.arrayLength = wrapper.arrayLength;
        }
        base.memberTypeName.clear();
        return base;
    };

    if (!type.templateArgs.empty()) {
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
            return type;
        }
    }

    // Try qualified lookup across active namespaces.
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
                    || !td->isPartialSpecialization) {
                    continue;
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
                if (td->params.size() == args.size()) {
                    chosen = td;
                    for (size_t i = 0; i < args.size(); ++i) {
                        if (td->params[i].isTypeParam) {
                            typeBindings[td->params[i].name] = args[i];
                        } else {
                            typeBindings[td->params[i].name] = args[i];
                            int64_t val = 0;
                            if (args[i].structName == "true") {
                                val = 1;
                            } else if (args[i].structName == "false") {
                                val = 0;
                            } else if (!args[i].structName.empty()) {
                                try {
                                    val = std::stoll(args[i].structName);
                                } catch (...) {
                                    val = 0;
                                }
                            }
                            valBindings[td->params[i].name] = val;
                        }
                    }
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
        const Type resolvedAlias = resolveType(substituteType(chosen->templatedAlias->targetType, typeBindings), chosen->scopeNamespaces);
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
    instSd->isPacked = tmplSd->isPacked;
    instSd->isTemplateInstantiation = true;

    for (const StructField& f : tmplSd->fields) {
        StructField cf = f;
        cf.type = resolveType(substituteType(f.type, typeBindings), chosen->scopeNamespaces);
        cf.defaultInit = cloneExpr(f.defaultInit, typeBindings, valBindings, tu_);
        instSd->fields.push_back(std::move(cf));
    }

    for (const VarDeclStmt* sc : tmplSd->staticConstants) {
        if (sc->name.starts_with("__type_alias__:")) {
            const std::string aliasShort = sc->name.substr(15);
            const Type aliased = resolveType(substituteType(sc->richType, typeBindings), chosen->scopeNamespaces);
            aliases_[instKey + "::" + aliasShort] = aliased;
            continue;
        }
        auto scOwned = std::make_unique<VarDeclStmt>(*sc);
        scOwned->richType = resolveType(substituteType(sc->richType, typeBindings), chosen->scopeNamespaces);
        scOwned->type = scOwned->richType.toTypeKind();
        scOwned->initializer = cloneExpr(sc->initializer, typeBindings, valBindings, tu_);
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
        cm->returnRichType = resolveType(substituteType(m->returnRichType, typeBindings), chosen->scopeNamespaces);
        cm->returnType = cm->returnRichType.toTypeKind();
        cm->linkage = LinkageKind::CPlusPlus;
        cm->isInline = true;
        cm->isConstexpr = m->isConstexpr;
        cm->isStatic = m->isStatic;
        cm->isMemberMethod = m->isMemberMethod;
        cm->isConstMethod = m->isConstMethod;
        cm->isConstructor = m->isConstructor;
        cm->ownerStruct = instKey;
        cm->scopeNamespaces = chosen->scopeNamespaces;
        cm->isDeclarationOnly = m->isDeclarationOnly;

        for (const ParamDecl& p : m->params) {
            ParamDecl cp = p;
            cp.richType = resolveType(substituteType(p.richType, typeBindings), chosen->scopeNamespaces);
            cp.type = cp.richType.toTypeKind();
            cm->params.push_back(std::move(cp));
        }
        for (const MemberInit& mi : m->memberInits) {
            MemberInit cmi;
            cmi.memberName = mi.memberName;
            cmi.value = cloneExpr(mi.value, typeBindings, valBindings, tu_);
            cm->memberInits.push_back(std::move(cmi));
        }
        cm->body = dynamic_cast<CompoundStmt*>(cloneStmt(m->body, typeBindings, valBindings, tu_));

        std::vector<Type> pTypes;
        for (const auto& p : cm->params) {
            pTypes.push_back(p.richType);
        }
        functions_[cm->qualifiedName] = FunctionSignature {
            cm->returnRichType,
            std::move(pTypes),
            cm->linkage,
            !cm->isDeclarationOnly,
            cm->isConstexpr,
            cm->isMemberMethod,
            cm->ownerStruct,
            cm
        };
        instSd->methods.push_back(cm);
    }

    tu_->structs.push_back(instSd);
    return instKey;
}

std::string Sema::instantiateFunctionTemplate(
    const std::string& tmplName,
    const std::vector<Type>& rawArgs,
    const std::vector<std::string>& scopeNamespaces)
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

    TemplateDecl* chosen = nullptr;
    for (const std::string& cand : nameCandidates) {
        for (TemplateDecl* td : templates_) {
            if (td->templatedFunction != nullptr && (td->qualifiedName == cand || td->name == cand)
                && td->params.size() == args.size()) {
                chosen = td;
                break;
            }
        }
        if (chosen != nullptr) {
            break;
        }
    }
    if (chosen == nullptr) {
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

    if (functions_.contains(instKey)) {
        return instKey;
    }

    std::unordered_map<std::string, Type> typeBindings;
    std::unordered_map<std::string, int64_t> valBindings;
    for (size_t i = 0; i < args.size(); ++i) {
        typeBindings[chosen->params[i].name] = args[i];
    }

    const FunctionDecl* tmplFn = chosen->templatedFunction;
    auto fnOwned = std::make_unique<FunctionDecl>();
    FunctionDecl* cf = fnOwned.get();
    tu_->synthesizedNodes.push_back(std::move(fnOwned));

    cf->location = tmplFn->location;
    cf->name = instKey;
    cf->qualifiedName = instKey;
    cf->returnRichType = resolveType(substituteType(tmplFn->returnRichType, typeBindings), chosen->scopeNamespaces);
    cf->returnType = cf->returnRichType.toTypeKind();
    cf->linkage = LinkageKind::CPlusPlus;
    cf->isInline = true;
    cf->isConstexpr = tmplFn->isConstexpr;
    cf->scopeNamespaces = chosen->scopeNamespaces;
    cf->isDeclarationOnly = tmplFn->isDeclarationOnly;

    std::vector<Type> pTypes;
    for (const ParamDecl& p : tmplFn->params) {
        ParamDecl cp = p;
        cp.richType = resolveType(substituteType(p.richType, typeBindings), chosen->scopeNamespaces);
        cp.type = cp.richType.toTypeKind();
        pTypes.push_back(cp.richType);
        cf->params.push_back(std::move(cp));
    }
    cf->body = dynamic_cast<CompoundStmt*>(cloneStmt(tmplFn->body, typeBindings, valBindings, tu_));

    functions_[instKey] = FunctionSignature {
        cf->returnRichType,
        std::move(pTypes),
        cf->linkage,
        !cf->isDeclarationOnly,
        cf->isConstexpr,
        false,
        "",
        cf
    };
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

bool Sema::layoutStruct(StructDecl* sd)
{
    // [SysV AMD64 ABI §3.1.2] Aggregate struct field alignment, padding, and tail alignment.
    uint64_t offset = 0;
    uint64_t maxAlign = 1;

    for (StructField& field : sd->fields) {
        field.type = resolveType(field.type, { });
        auto [sz, al] = typeSizeAndAlign(field.type);
        if (sd->isPacked) {
            al = 1;
        }
        if (al > 1) {
            offset = ((offset + al - 1) / al) * al;
        }
        field.offsetBytes = offset;
        offset += sz;
        maxAlign = std::max(maxAlign, al);
    }

    if (sd->isPacked) {
        sd->alignBytes = 1;
        sd->sizeBytes = offset == 0 ? 1 : offset;
    } else {
        sd->alignBytes = maxAlign;
        sd->sizeBytes = offset == 0 ? 1 : (((offset + maxAlign - 1) / maxAlign) * maxAlign);
    }

    for (VarDeclStmt* sc : sd->staticConstants) {
        if (sc->name.starts_with("__type_alias__:")) {
            const std::string aliasShort = sc->name.substr(15);
            aliases_[sd->qualifiedName + "::" + aliasShort] = resolveType(sc->richType, { });
            continue;
        }
        sc->richType = resolveType(sc->richType, { });
        if (sc->initializer != nullptr) {
            if (!analyzeExpr(sc->initializer)) {
                return false;
            }
            int64_t val = 0;
            if (evalConstExpr(sc->initializer, val)) {
                constants_[sd->qualifiedName + "::" + sc->name] = val;
            }
        }
    }

    return true;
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
        if (sz->computedSize > 0) {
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
    if (const auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
        int64_t v = 0;
        if (!evalConstExpr(un->operand, v, env)) {
            return false;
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
        default:
            return false;
        }
    }
    if (auto* call = dynamic_cast<CallExpr*>(expr)) {
        const std::string& sym = !call->resolvedCallee.empty() ? call->resolvedCallee : call->callee;
        const auto it = functions_.find(sym);
        if (it == functions_.end() || !it->second.isConstexpr || it->second.decl == nullptr || it->second.decl->body == nullptr) {
            return false;
        }
        const FunctionDecl* fn = it->second.decl;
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
    scopes_.clear();
    scopes_.emplace_back();
    activeNamespaces_ = func->scopeNamespaces;
    activeStruct_ = func->isMemberMethod ? func->ownerStruct : "";

    if (func->isMemberMethod && !func->ownerStruct.empty()) {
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
        if (!scopes_.back().emplace(param.name, param.richType).second) {
            diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, param.location, param.name);
            return false;
        }
    }

    for (MemberInit& mi : func->memberInits) {
        if (!analyzeExpr(mi.value)) {
            return false;
        }
    }

    bool alwaysReturns = false;
    for (Stmt* stmt : func->body->statements) {
        bool stmtReturns = false;
        if (!analyzeStmt(stmt, func->returnRichType, stmtReturns)) {
            return false;
        }
        alwaysReturns = alwaysReturns || stmtReturns;
    }

    activeStruct_.clear();
    if (func->returnRichType.base != BaseTypeKind::Void && !func->returnRichType.isPointer() && !alwaysReturns) {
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
        for (Stmt* child : block->statements) {
            bool childReturns = false;
            if (!analyzeStmt(child, expectedReturn, childReturns)) {
                return false;
            }
            outAlwaysReturns = outAlwaysReturns || childReturns;
        }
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
        varDecl->type = varDecl->richType.toTypeKind();
        if (varDecl->richType.base == BaseTypeKind::Void && !varDecl->richType.isPointer()) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
            return false;
        }
        if (varDecl->initializer != nullptr) {
            if (!analyzeExpr(varDecl->initializer)) {
                return false;
            }
            if (varDecl->initializer->richType.base == BaseTypeKind::Void && !varDecl->initializer->richType.isPointer()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                return false;
            }
            if (varDecl->isConstexpr && varDecl->richType.isIntegral()) {
                int64_t val = 0;
                if (evalConstExpr(varDecl->initializer, val)) {
                    constants_[varDecl->name] = val;
                }
            }
        }
        for (Expr* elem : varDecl->initValues) {
            if (!analyzeExpr(elem)) {
                return false;
            }
        }
        if (!scopes_.back().emplace(varDecl->name, varDecl->richType).second) {
            diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, varDecl->location, varDecl->name);
            return false;
        }
        return true;
    }

    if (auto* ret = dynamic_cast<ReturnStmt*>(stmt)) {
        const bool voidReturn = (expectedReturn.base == BaseTypeKind::Void && expectedReturn.pointerDepth == 0);
        if (voidReturn) {
            if (ret->value != nullptr) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, ret->location, "void return");
                return false;
            }
        } else {
            if (ret->value == nullptr || !analyzeExpr(ret->value)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, ret->location, "return value");
                return false;
            }
            if (ret->value->richType.base == BaseTypeKind::Void && ret->value->richType.pointerDepth == 0) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, ret->location, "void return value");
                return false;
            }
        }
        outAlwaysReturns = true;
        return true;
    }

    if (auto* exprStmt = dynamic_cast<ExprStmt*>(stmt)) {
        return analyzeExpr(exprStmt->expr);
    }

    if (auto* ifStmt = dynamic_cast<IfStmt*>(stmt)) {
        if (!analyzeExpr(ifStmt->condition) || !isScalarOrPointer(ifStmt->condition->richType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, ifStmt->location, "if condition");
            return false;
        }
        bool thenReturns = false;
        if (!analyzeStmt(ifStmt->thenBranch, expectedReturn, thenReturns)) {
            return false;
        }
        bool elseReturns = false;
        if (ifStmt->elseBranch != nullptr) {
            if (!analyzeStmt(ifStmt->elseBranch, expectedReturn, elseReturns)) {
                return false;
            }
        }
        outAlwaysReturns = thenReturns && elseReturns;
        return true;
    }

    if (auto* ws = dynamic_cast<WhileStmt*>(stmt)) {
        if (!analyzeExpr(ws->condition) || !isScalarOrPointer(ws->condition->richType)) {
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
            if (!analyzeExpr(fs->condition) || !isScalarOrPointer(fs->condition->richType)) {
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
        if (loopDepth_ <= 0) {
            diagnostics_.emitError(DiagnosticId::VerifierFailure, bs->location, "break outside loop");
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
            ref->richType = Type::fromTypeKind(TypeKind::Int64);
            ref->inferredType = TypeKind::Int64;
            ref->hasConstValue = true;
            ref->constValue = cval;
            return true;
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
            if (i < qref->scopeTemplateArgs.size() && !qref->scopeTemplateArgs[i].empty()) {
                const std::string base = scopeStr + qref->scopes[i];
                const std::string inst = instantiateStructTemplate(base, qref->scopeTemplateArgs[i], activeNamespaces_);
                if (!inst.empty()) {
                    scopeStr = inst;
                    continue;
                }
            }
            scopeStr.append(qref->scopes[i]);
        }

        const std::string full = scopeStr.empty() ? qref->name : (scopeStr + "::" + qref->name);
        qref->resolvedQualifiedName = full;

        if (!qref->templateArgs.empty()) {
            std::vector<Type> resolvedArgs = qref->templateArgs;
            for (Type& a : resolvedArgs) {
                if (a.base != BaseTypeKind::TemplateParam) {
                    a = resolveType(a, activeNamespaces_);
                }
            }
            TemplateDecl* matchedVarTmpl = nullptr;
            for (TemplateDecl* td : templates_) {
                if (td->templatedVar != nullptr && (td->qualifiedName == full || td->name == full)
                    && td->params.size() == resolvedArgs.size()) {
                    matchedVarTmpl = td;
                    break;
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
                    for (size_t i = 0; i < resolvedArgs.size(); ++i) {
                        if (matchedVarTmpl->params[i].isTypeParam) {
                            typeBindings[matchedVarTmpl->params[i].name] = resolvedArgs[i];
                        } else {
                            typeBindings[matchedVarTmpl->params[i].name] = resolvedArgs[i];
                            int64_t v = (resolvedArgs[i].structName == "true") ? 1 : 0;
                            valBindings[matchedVarTmpl->params[i].name] = v;
                        }
                    }
                    Expr* clonedInit = cloneExpr(matchedVarTmpl->templatedVar->initializer, typeBindings, valBindings, tu_);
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
            qref->richType = Type::fromTypeKind(TypeKind::Int64);
            qref->inferredType = TypeKind::Int64;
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
            if (ptrT.pointerDepth == 0) {
                ptrT.isPointeeConst = ptrT.isConst;
                ptrT.isPointeeVolatile = ptrT.isVolatile;
                ptrT.isConst = false;
                ptrT.isVolatile = false;
            }
            ++ptrT.pointerDepth;
            unary->richType = ptrT;
            unary->inferredType = TypeKind::Int64;
            return true;
        }
        if (unary->op == UnaryOp::Deref) {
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
        if (!isScalarOrPointer(opT)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, unary->location, "unary operand");
            return false;
        }
        if (unary->op == UnaryOp::LogicalNot) {
            unary->richType = Type::fromTypeKind(TypeKind::Bool);
            unary->inferredType = TypeKind::Bool;
        } else {
            unary->richType = (opT.scalarSizeBytes() < 4) ? Type::fromTypeKind(TypeKind::Int32) : opT;
            unary->inferredType = unary->richType.toTypeKind();
        }
        return true;
    }

    if (auto* inc = dynamic_cast<IncDecExpr*>(expr)) {
        if (!analyzeExpr(inc->operand) || !inc->operand->isLValue || !isScalarOrPointer(inc->operand->richType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, inc->location, "inc/dec operand");
            return false;
        }
        inc->richType = inc->operand->richType;
        inc->inferredType = inc->richType.toTypeKind();
        inc->isLValue = inc->isPrefix;
        return true;
    }

    if (auto* cast = dynamic_cast<CastExpr*>(expr)) {
        if (!analyzeExpr(cast->expr)) {
            return false;
        }
        cast->targetType = resolveType(cast->targetType, activeNamespaces_);
        cast->richType = cast->targetType;
        cast->inferredType = cast->targetType.toTypeKind();
        return true;
    }

    if (auto* sz = dynamic_cast<SizeofExpr*>(expr)) {
        if (sz->isType) {
            sz->queryType = resolveType(sz->queryType, activeNamespaces_);
            sz->computedSize = typeSizeAndAlign(sz->queryType).first;
        } else {
            if (!analyzeExpr(sz->queryExpr)) {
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
        if (sit == structs_.end()) {
            diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, mem->location, baseT.structName);
            return false;
        }
        for (const StructField& field : sit->second->fields) {
            if (field.name == mem->memberName) {
                mem->resolvedOffsetBytes = field.offsetBytes;
                mem->richType = field.type;
                mem->inferredType = field.type.toTypeKind();
                mem->isLValue = true;
                return true;
            }
        }
        diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, mem->location, mem->memberName);
        return false;
    }

    if (auto* sub = dynamic_cast<SubscriptExpr*>(expr)) {
        if (!analyzeExpr(sub->base) || !analyzeExpr(sub->index)) {
            return false;
        }
        const Type& baseT = sub->base->richType;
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
            const auto fit = functions_.find(opSym);
            if (fit != functions_.end()) {
                sub->resolvedOperatorSymbol = opSym;
                sub->richType = fit->second.returnType;
                sub->inferredType = sub->richType.toTypeKind();
                sub->isLValue = sub->richType.isReference;
                return true;
            }
        }
        diagnostics_.emitError(DiagnosticId::TypeMismatch, sub->location, "subscript base");
        return false;
    }

    if (auto* tern = dynamic_cast<TernaryExpr*>(expr)) {
        if (!analyzeExpr(tern->condition) || !analyzeExpr(tern->thenExpr) || !analyzeExpr(tern->elseExpr)) {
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

    if (auto* binary = dynamic_cast<BinaryExpr*>(expr)) {
        if (binary->op == BinaryOp::Assign || binary->op >= BinaryOp::CompoundAdd) {
            if (!analyzeExpr(binary->lhs) || !binary->lhs->isLValue || !analyzeExpr(binary->rhs)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "assignment");
                return false;
            }
            if (!isScalarOrPointer(binary->rhs->richType) && binary->rhs->richType.base != BaseTypeKind::Struct) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "assignment rhs");
                return false;
            }
            binary->richType = binary->lhs->richType;
            binary->inferredType = binary->richType.toTypeKind();
            return true;
        }

        if (!analyzeExpr(binary->lhs) || !analyzeExpr(binary->rhs)) {
            return false;
        }
        if (!isScalarOrPointer(binary->lhs->richType) || !isScalarOrPointer(binary->rhs->richType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "binary operand");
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
        case BinaryOp::Shl:
        case BinaryOp::Shr:
            binary->richType = (binary->lhs->richType.scalarSizeBytes() < 4)
                ? Type::fromTypeKind(TypeKind::Int32)
                : binary->lhs->richType;
            binary->inferredType = binary->richType.toTypeKind();
            break;
        case BinaryOp::Sub:
            if (binary->lhs->richType.isPointer() && binary->rhs->richType.isPointer()) {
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
        for (Expr* arg : call->args) {
            if (!analyzeExpr(arg) || (!isScalarOrPointer(arg->richType) && arg->richType.base != BaseTypeKind::Struct)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, call->location, call->callee);
                return false;
            }
        }

        // Member call: obj.method(args) or ptr->method(args)
        if (auto* mem = dynamic_cast<MemberExpr*>(call->calleeExpr)) {
            if (!analyzeExpr(mem->base)) {
                return false;
            }
            Type objT = mem->base->richType;
            if (mem->isArrow) {
                if (!objT.isPointer()) {
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, call->location, mem->memberName);
                    return false;
                }
                --objT.pointerDepth;
            }
            const std::string methodSym = objT.structName + "::" + mem->memberName;
            const auto fit = functions_.find(methodSym);
            if (fit == functions_.end()) {
                diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, call->location, methodSym);
                return false;
            }
            if (call->args.size() != fit->second.paramTypes.size()) {
                diagnostics_.emitError(DiagnosticId::ArgumentCountMismatch, call->location, methodSym);
                return false;
            }
            call->resolvedCallee = methodSym;
            call->richType = fit->second.returnType;
            call->inferredType = call->richType.toTypeKind();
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
            }
            lookupName = scopeStr.empty() ? qref->name : (scopeStr + "::" + qref->name);
        }

        // Try explicit or deduced function template instantiation first if templateArgs given or not yet in functions_.
        if (!call->templateArgs.empty() || !functions_.contains(lookupName)) {
            std::vector<Type> instArgs = call->templateArgs;
            if (instArgs.empty() && !call->args.empty()) {
                // Single-parameter template argument deduction from first argument.
                instArgs.push_back(call->args[0]->richType);
            }
            if (!instArgs.empty()) {
                const std::string inst = instantiateFunctionTemplate(lookupName, instArgs, activeNamespaces_);
                if (!inst.empty()) {
                    lookupName = inst;
                }
            }
        }

        auto it = functions_.find(lookupName);
        if (it == functions_.end() && !activeNamespaces_.empty()) {
            for (size_t n = activeNamespaces_.size(); n > 0; --n) {
                std::string prefix;
                for (size_t i = 0; i < n; ++i) {
                    prefix.append(activeNamespaces_[i]);
                    prefix.append("::");
                }
                it = functions_.find(prefix + lookupName);
                if (it != functions_.end()) {
                    lookupName = prefix + lookupName;
                    break;
                }
            }
        }

        if (it == functions_.end()) {
            diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, call->location, lookupName);
            return false;
        }
        if (call->args.size() != it->second.paramTypes.size()) {
            diagnostics_.emitError(DiagnosticId::ArgumentCountMismatch, call->location, lookupName);
            return false;
        }
        call->resolvedCallee = lookupName;
        call->richType = it->second.returnType;
        call->inferredType = call->richType.toTypeKind();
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
    return false;
}

} // namespace compiler
