/**
 * @file Parser.cpp
 * @brief Recursive-descent C++23 parser implementation.
 */
#include "compiler/parse/Parser.hpp"

#include <algorithm>
#include <limits>

namespace compiler {

namespace {

    /**
     * @brief Check if a token kind starts a built-in C++ type specifier or cv-qualifier.
     * @param kind TokenKind to inspect.
     * @return True if token can begin a type specifier.
     */
    bool isBuiltinTypeToken(TokenKind kind)
    {
        switch (kind) {
        case TokenKind::KwInt:
        case TokenKind::KwLong:
        case TokenKind::KwShort:
        case TokenKind::KwChar:
        case TokenKind::KwSigned:
        case TokenKind::KwUnsigned:
        case TokenKind::KwBool:
        case TokenKind::KwFloat:
        case TokenKind::KwDouble:
        case TokenKind::KwVoid:
        case TokenKind::KwConst:
        case TokenKind::KwVolatile:
        case TokenKind::KwStruct:
        case TokenKind::KwClass:
        case TokenKind::KwEnum:
        case TokenKind::KwTypename:
        case TokenKind::KwDecltype:
            return true;
        default:
            return false;
        }
    }

    /**
     * @brief Check if a token is a compound assignment operator.
     * @param kind TokenKind to inspect.
     * @param outOp Matching BinaryOp when true.
     * @return True for '=' and compound assignment tokens.
     */
    bool tokenToAssignOp(TokenKind kind, BinaryOp& outOp)
    {
        switch (kind) {
        case TokenKind::Equal:
            outOp = BinaryOp::Assign;
            return true;
        case TokenKind::PlusEqual:
            outOp = BinaryOp::CompoundAdd;
            return true;
        case TokenKind::MinusEqual:
            outOp = BinaryOp::CompoundSub;
            return true;
        case TokenKind::StarEqual:
            outOp = BinaryOp::CompoundMul;
            return true;
        case TokenKind::SlashEqual:
            outOp = BinaryOp::CompoundDiv;
            return true;
        case TokenKind::PercentEqual:
            outOp = BinaryOp::CompoundMod;
            return true;
        case TokenKind::AmpEqual:
            outOp = BinaryOp::CompoundBitAnd;
            return true;
        case TokenKind::PipeEqual:
            outOp = BinaryOp::CompoundBitOr;
            return true;
        case TokenKind::CaretEqual:
            outOp = BinaryOp::CompoundBitXor;
            return true;
        case TokenKind::ShiftLeftEqual:
            outOp = BinaryOp::CompoundShl;
            return true;
        case TokenKind::ShiftRightEqual:
            outOp = BinaryOp::CompoundShr;
            return true;
        default:
            return false;
        }
    }

} // namespace

Parser::Parser(const std::vector<Token>& tokens, ASTContext& context, DiagnosticsEngine& diagnostics)
    : tokens_(tokens)
    , context_(context)
    , diagnostics_(diagnostics)
{
}

TranslationUnit* Parser::parseTranslationUnit()
{
    pendingTemplates_.clear();
    pendingStructs_.clear();
    parsingExport_ = false;
    auto* tu = context_.create<TranslationUnit>();
    if (!tokens_.empty()) {
        tu->location = tokens_[0].location;
    }

    while (!check(TokenKind::EndOfFile)) {
        if (!parseTopLevelItem(tu, LinkageKind::CPlusPlus)) {
            return nullptr;
        }
        for (StructDecl* nestedSd : pendingStructs_) {
            tu->structs.push_back(nestedSd);
        }
        pendingStructs_.clear();
    }
    for (TemplateDecl* td : pendingTemplates_) {
        tu->templates.push_back(td);
    }
    return diagnostics_.hasErrors() ? nullptr : tu;
}

bool Parser::parseTopLevelItem(TranslationUnit* tu, LinkageKind defaultLinkage)
{
    if (match(TokenKind::Semicolon)) {
        return true;
    }
    bool ignoredPacked = false;
    parseAttributes(ignoredPacked);
    if (match(TokenKind::Semicolon)) {
        return true;
    }

    auto parseDottedModuleName = [&]() -> std::string {
        if (!check(TokenKind::Identifier)) {
            reportError(DiagnosticId::ExpectedToken, current().location, "module name");
            return "";
        }
        std::string name = advance().lexeme;
        while (match(TokenKind::Dot)) {
            if (!check(TokenKind::Identifier)) {
                reportError(DiagnosticId::ExpectedToken, current().location, "module segment");
                return "";
            }
            name.push_back('.');
            name.append(advance().lexeme);
        }
        if (match(TokenKind::Colon)) {
            if (!check(TokenKind::Identifier)) {
                reportError(DiagnosticId::ExpectedToken, current().location, "partition name");
                return "";
            }
            name.push_back(':');
            name.append(advance().lexeme);
        }
        return name;
    };

    if (match(TokenKind::KwExport)) {
        const SourceLocation expLoc = current().location;
        if (check(TokenKind::Identifier) && current().lexeme == "module"
            && peekToken(1).kind == TokenKind::Identifier) {
            advance();
            const std::string mName = parseDottedModuleName();
            if (mName.empty() || !expect(TokenKind::Semicolon, ";")) {
                return false;
            }
            auto* md = context_.create<ModuleDecl>();
            md->location = expLoc;
            md->moduleName = mName;
            md->isInterface = true;
            md->isPartition = (mName.find(':') != std::string::npos);
            tu->moduleDecl = md;
            return true;
        }
        if (check(TokenKind::Identifier) && current().lexeme == "import"
            && peekToken(1).kind == TokenKind::Identifier) {
            advance();
            const std::string mName = parseDottedModuleName();
            if (mName.empty() || !expect(TokenKind::Semicolon, ";")) {
                return false;
            }
            auto* imp = context_.create<ImportDecl>();
            imp->location = expLoc;
            imp->moduleName = mName;
            imp->isExported = true;
            tu->imports.push_back(imp);
            return true;
        }
        if (match(TokenKind::LBrace)) {
            const bool prevExport = parsingExport_;
            parsingExport_ = true;
            while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                if (!parseTopLevelItem(tu, defaultLinkage)) {
                    parsingExport_ = prevExport;
                    return false;
                }
            }
            parsingExport_ = prevExport;
            return expect(TokenKind::RBrace, "}");
        }
        const bool prevExport = parsingExport_;
        parsingExport_ = true;
        const bool ok = parseTopLevelItem(tu, defaultLinkage);
        parsingExport_ = prevExport;
        return ok;
    }

    if (check(TokenKind::Identifier) && current().lexeme == "module"
        && peekToken(1).kind == TokenKind::Identifier
        && (peekToken(2).kind == TokenKind::Semicolon || peekToken(2).kind == TokenKind::Dot
            || peekToken(2).kind == TokenKind::Colon)) {
        const SourceLocation modLoc = current().location;
        advance();
        const std::string mName = parseDottedModuleName();
        if (mName.empty() || !expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        auto* md = context_.create<ModuleDecl>();
        md->location = modLoc;
        md->moduleName = mName;
        md->isInterface = false;
        md->isPartition = (mName.find(':') != std::string::npos);
        tu->moduleDecl = md;
        return true;
    }

    if (check(TokenKind::Identifier) && current().lexeme == "import"
        && peekToken(1).kind == TokenKind::Identifier
        && (peekToken(2).kind == TokenKind::Semicolon || peekToken(2).kind == TokenKind::Dot
            || peekToken(2).kind == TokenKind::Colon)) {
        const SourceLocation impLoc = current().location;
        advance();
        const std::string mName = parseDottedModuleName();
        if (mName.empty() || !expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        auto* imp = context_.create<ImportDecl>();
        imp->location = impLoc;
        imp->moduleName = mName;
        imp->isExported = parsingExport_;
        tu->imports.push_back(imp);
        return true;
    }

    if (check(TokenKind::KwNamespace)) {
        return parseNamespaceDecl(tu);
    }

    if (check(TokenKind::KwTemplate)) {
        return parseTemplateDecl(tu);
    }

    if (check(TokenKind::KwStaticAssert)) {
        StaticAssertDecl* sa = parseStaticAssert();
        if (sa == nullptr) {
            return false;
        }
        tu->staticAsserts.push_back(sa);
        return true;
    }

    if (check(TokenKind::KwUsing)) {
        TypeAliasDecl* alias = parseUsingAlias();
        if (alias == nullptr) {
            return false;
        }
        tu->aliases.push_back(alias);
        alias->isExported = parsingExport_;
        return true;
    }

    if (check(TokenKind::KwTypedef)) {
        TypeAliasDecl* alias = parseTypedefDecl();
        if (alias == nullptr) {
            return false;
        }
        alias->isExported = parsingExport_;
        tu->aliases.push_back(alias);
        return true;
    }

    // [ISO/IEC 14882:2024 §9.11] Linkage specification extern "C" [ { ... } | decl ].
    LinkageKind linkage = defaultLinkage;
    bool isExtern = false;
    if (match(TokenKind::KwExtern)) {
        if (check(TokenKind::StringLiteral)) {
            if (current().lexeme != "C") {
                reportError(DiagnosticId::ExpectedToken, current().location, "\"C\"");
                return false;
            }
            advance();
            linkage = LinkageKind::ExternC;
            if (match(TokenKind::LBrace)) {
                while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                    if (!parseTopLevelItem(tu, LinkageKind::ExternC)) {
                        return false;
                    }
                }
                return expect(TokenKind::RBrace, "}");
            }
        } else {
            isExtern = true;
        }
    }

    if (check(TokenKind::KwEnum)) {
        EnumDecl* ed = parseEnumDecl();
        if (ed == nullptr) {
            return false;
        }
        tu->enums.push_back(ed);
        return true;
    }

    if (check(TokenKind::KwStruct) || check(TokenKind::KwClass)) {
        // Distinguish "struct Foo { ... };" or "struct Foo;" from "struct Foo func(...)".
        const bool isClass = check(TokenKind::KwClass);
        const size_t saved = cursor_;
        advance();
        bool dummyPacked = false;
        parseAttributes(dummyPacked);
        if (check(TokenKind::Identifier)
            && (peekToken(1).kind == TokenKind::LBrace || peekToken(1).kind == TokenKind::Semicolon
                || peekToken(1).kind == TokenKind::Colon || peekToken(1).kind == TokenKind::KwFinal)) {
            cursor_ = saved;
            StructDecl* sd = parseStructDecl(isClass);
            if (sd == nullptr) {
                return false;
            }
            sd->isExported = parsingExport_;
            tu->structs.push_back(sd);
            return true;
        }
        cursor_ = saved;
    }

    bool isStatic = false;
    bool isInline = false;
    bool isConstexpr = false;
    bool isConsteval = false;
    while (check(TokenKind::KwStatic) || check(TokenKind::KwInline) || check(TokenKind::KwConstexpr) || check(TokenKind::KwConsteval)) {
        if (match(TokenKind::KwStatic)) {
            isStatic = true;
        } else if (match(TokenKind::KwInline)) {
            isInline = true;
        } else if (match(TokenKind::KwConstexpr)) {
            isConstexpr = true;
        } else if (match(TokenKind::KwConsteval)) {
            isConsteval = true;
        }
    }

    return parseFunctionOrGlobal(tu, linkage, isStatic, isInline, isConstexpr, isExtern, isConsteval);
}

bool Parser::parseNamespaceDecl(TranslationUnit* tu)
{
    if (!expect(TokenKind::KwNamespace, "namespace")) {
        return false;
    }
    if (!check(TokenKind::Identifier)) {
        reportError(DiagnosticId::ExpectedToken, current().location, "namespace identifier");
        return false;
    }
    const std::string nsName = advance().lexeme;
    if (!expect(TokenKind::LBrace, "{")) {
        return false;
    }

    namespaceStack_.push_back(nsName);
    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        if (!parseTopLevelItem(tu, LinkageKind::CPlusPlus)) {
            namespaceStack_.pop_back();
            return false;
        }
    }
    namespaceStack_.pop_back();
    return expect(TokenKind::RBrace, "}");
}

bool Parser::parseTemplateDecl(TranslationUnit* tu, const std::string& enclosingStructName)
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwTemplate, "template")) {
        return false;
    }
    if (!expect(TokenKind::Less, "<")) {
        return false;
    }

    auto* tmpl = context_.create<TemplateDecl>();
    tmpl->location = startLoc;
    tmpl->scopeNamespaces = namespaceStack_;

    std::vector<std::string> localTypeNames;
    Expr* implicitConstraint = nullptr;
    auto appendConstraintAnd = [&](Expr* rhs) {
        if (rhs == nullptr) {
            return;
        }
        if (implicitConstraint == nullptr) {
            implicitConstraint = rhs;
        } else {
            auto* comb = context_.create<BinaryExpr>();
            comb->location = rhs->location;
            comb->op = BinaryOp::LogicalAnd;
            comb->lhs = implicitConstraint;
            comb->rhs = rhs;
            implicitConstraint = comb;
        }
    };

    if (check(TokenKind::Greater)) {
        tmpl->isExplicitSpecialization = true;
        advance();
    } else {
        insideTemplateHeader_ = true;
        while (true) {
            TemplateParam param;
            auto bindTemplateParamName = [&](const char* errLabel) -> bool {
                if (check(TokenKind::Identifier)) {
                    param.name = advance().lexeme;
                    localTypeNames.push_back(param.name);
                    knownTypeNames_.push_back(param.name);
                    return true;
                }
                if (check(TokenKind::Comma) || check(TokenKind::Greater) || check(TokenKind::Equal)) {
                    // [ISO/IEC 14882:2024 §13.2] Synthesize placeholder name for unnamed template parameter.
                    param.name = "__anon_tparam_" + std::to_string(tmpl->params.size());
                    return true;
                }
                insideTemplateHeader_ = false;
                reportError(DiagnosticId::ExpectedToken, current().location, errLabel);
                return false;
            };
            if (match(TokenKind::KwTypename) || match(TokenKind::KwClass)) {
                param.isTypeParam = true;
                // [ISO/IEC 14882:2024 §13.7.4] Parse template type parameter pack (typename... or class...).
                if (match(TokenKind::Ellipsis)) {
                    param.isParameterPack = true;
                }
                if (!bindTemplateParamName("template parameter name")) {
                    return false;
                }
                if (match(TokenKind::Equal)) {
                    param.hasDefault = true;
                    if (!parseType(param.defaultType)) {
                        insideTemplateHeader_ = false;
                        return false;
                    }
                }
            } else if (check(TokenKind::Identifier)
                && (std::find(knownConceptNames_.begin(), knownConceptNames_.end(), current().lexeme) != knownConceptNames_.end()
                    || peekToken(1).kind == TokenKind::ColonColon)) {
                std::vector<std::string> cScopes;
                std::vector<std::vector<Type>> cScopeArgs;
                std::string cName;
                std::vector<Type> cArgs;
                const size_t savedPos = cursor_;
                if (parseQualifiedName(cScopes, cScopeArgs, cName, cArgs)
                    && (check(TokenKind::Identifier) || check(TokenKind::Ellipsis)
                        || (std::find(knownConceptNames_.begin(), knownConceptNames_.end(), cName) != knownConceptNames_.end()
                            && (check(TokenKind::Comma) || check(TokenKind::Greater) || check(TokenKind::Equal))))) {
                    param.isTypeParam = true;
                    if (match(TokenKind::Ellipsis)) {
                        param.isParameterPack = true;
                    }
                    if (!bindTemplateParamName("template parameter name")) {
                        return false;
                    }

                    Type argType;
                    argType.base = BaseTypeKind::TemplateParam;
                    argType.structName = param.name;
                    auto* qref = context_.create<QualifiedRefExpr>();
                    qref->location = startLoc;
                    qref->scopes = std::move(cScopes);
                    qref->scopeTemplateArgs = std::move(cScopeArgs);
                    qref->name = std::move(cName);
                    qref->templateArgs = std::move(cArgs);
                    qref->templateArgs.push_back(std::move(argType));
                    appendConstraintAnd(qref);
                    if (match(TokenKind::Equal)) {
                        param.hasDefault = true;
                        if (!parseType(param.defaultType)) {
                            insideTemplateHeader_ = false;
                            return false;
                        }
                    }
                } else {
                    cursor_ = savedPos;
                    param.isTypeParam = false;
                    if (!parseType(param.nonType)) {
                        insideTemplateHeader_ = false;
                        return false;
                    }
                    if (match(TokenKind::Ellipsis)) {
                        param.isParameterPack = true;
                    }
                    if (!bindTemplateParamName("template parameter")) {
                        return false;
                    }
                    if (match(TokenKind::Equal)) {
                        param.hasDefault = true;
                        if (!parseType(param.defaultType)) {
                            insideTemplateHeader_ = false;
                            return false;
                        }
                    }
                }
            } else {
                param.isTypeParam = false;
                if (!parseType(param.nonType)) {
                    insideTemplateHeader_ = false;
                    return false;
                }
                if (match(TokenKind::Ellipsis)) {
                    param.isParameterPack = true;
                }
                if (!bindTemplateParamName("non-type template parameter")) {
                    return false;
                }
                if (match(TokenKind::Equal)) {
                    param.hasDefault = true;
                    if (!parseType(param.defaultType)) {
                        insideTemplateHeader_ = false;
                        return false;
                    }
                }
            }
            tmpl->params.push_back(std::move(param));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        insideTemplateHeader_ = false;
        if (!expect(TokenKind::Greater, ">")) {
            return false;
        }
    }

    auto restoreLocalTypes = [&]() {
        for (size_t i = 0; i < localTypeNames.size(); ++i) {
            if (!knownTypeNames_.empty()) {
                knownTypeNames_.pop_back();
            }
        }
    };

    if (match(TokenKind::KwRequires)) {
        Expr* reqClause = parseLogicalOr();
        if (reqClause == nullptr) {
            restoreLocalTypes();
            return false;
        }
        appendConstraintAnd(reqClause);
    }
    tmpl->requiresClause = implicitConstraint;

    // Parse C++20/23 concept definition: template <...> concept Name = constraint_expr;
    if (match(TokenKind::KwConcept)) {
        if (!check(TokenKind::Identifier)) {
            restoreLocalTypes();
            reportError(DiagnosticId::ExpectedToken, current().location, "concept identifier");
            return false;
        }
        auto* cd = context_.create<ConceptDecl>();
        cd->location = startLoc;
        cd->name = advance().lexeme;
        cd->qualifiedName = qualifyName(cd->name);
        cd->params = std::move(tmpl->params);
        cd->scopeNamespaces = std::move(tmpl->scopeNamespaces);
        if (!expect(TokenKind::Equal, "=")) {
            restoreLocalTypes();
            return false;
        }
        cd->constraintExpr = parseExpression();
        restoreLocalTypes();
        if (cd->constraintExpr == nullptr || !expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        cd->isExported = parsingExport_;
        knownConceptNames_.push_back(cd->name);
        knownConceptNames_.push_back(cd->qualifiedName);
        tu->concepts.push_back(cd);
        return true;
    }

    if (check(TokenKind::KwStruct) || check(TokenKind::KwClass)) {
        const bool isClass = check(TokenKind::KwClass);
        StructDecl* sd = parseStructDecl(isClass);
        restoreLocalTypes();
        if (sd == nullptr) {
            return false;
        }
        tmpl->name = sd->name;
        tmpl->qualifiedName = sd->qualifiedName;
        tmpl->isExported = parsingExport_;
        sd->isExported = parsingExport_;
        tmpl->templatedStruct = sd;
        tmpl->specializationArgs = sd->templateSpecArgs;
        if (!tmpl->specializationArgs.empty() && !tmpl->isExplicitSpecialization) {
            tmpl->isPartialSpecialization = true;
        }
        tu->templates.push_back(tmpl);
        knownTypeNames_.push_back(tmpl->name);
        knownTypeNames_.push_back(tmpl->qualifiedName);
        return true;
    }

    if (check(TokenKind::KwUsing)) {
        TypeAliasDecl* alias = parseUsingAlias();
        restoreLocalTypes();
        if (alias == nullptr) {
            return false;
        }
        tmpl->name = alias->name;
        tmpl->qualifiedName = alias->qualifiedName;
        tmpl->templatedAlias = alias;
        tu->templates.push_back(tmpl);
        knownTypeNames_.push_back(tmpl->name);
        knownTypeNames_.push_back(tmpl->qualifiedName);
        return true;
    }

    // Parse templated function, templated constructor, or templated inline constexpr/consteval variable.
    bool isInline = false;
    bool isConstexpr = false;
    bool isConsteval = false;
    bool isStatic = false;
    while (check(TokenKind::KwInline) || check(TokenKind::KwConstexpr) || check(TokenKind::KwConsteval)
        || check(TokenKind::KwStatic)
        || (!enclosingStructName.empty() && check(TokenKind::Identifier) && current().lexeme == "explicit")) {
        if (match(TokenKind::KwInline)) {
            isInline = true;
        } else if (match(TokenKind::KwConstexpr)) {
            isConstexpr = true;
        } else if (match(TokenKind::KwConsteval)) {
            isConsteval = true;
        } else if (match(TokenKind::KwStatic)) {
            isStatic = true;
        } else {
            advance();
        }
    }

    if (!enclosingStructName.empty() && check(TokenKind::Identifier)
        && current().lexeme == enclosingStructName && peekToken(1).kind == TokenKind::LParen) {
        auto* ctor = context_.create<FunctionDecl>();
        ctor->location = current().location;
        ctor->name = advance().lexeme;
        ctor->qualifiedName = qualifyName(ctor->name);
        ctor->returnRichType = Type::fromTypeKind(TypeKind::Void);
        ctor->returnType = TypeKind::Void;
        ctor->isConstructor = true;
        ctor->isMemberMethod = true;
        ctor->isInline = isInline;
        ctor->isConstexpr = isConstexpr;
        ctor->isConsteval = isConsteval;
        ctor->scopeNamespaces = tmpl->scopeNamespaces;
        if (!expect(TokenKind::LParen, "(") || !parseParamList(ctor->params, false, true)) {
            restoreLocalTypes();
            return false;
        }
        if (match(TokenKind::KwNoexcept)) {
            ctor->isNoexcept = true;
        }
        if (match(TokenKind::Colon)) {
            while (true) {
                if (!check(TokenKind::Identifier)) {
                    restoreLocalTypes();
                    return false;
                }
                MemberInit init;
                init.memberName = advance().lexeme;
                if (!expect(TokenKind::LParen, "(")) {
                    restoreLocalTypes();
                    return false;
                }
                init.value = parseExpression();
                if (init.value == nullptr || !expect(TokenKind::RParen, ")")) {
                    restoreLocalTypes();
                    return false;
                }
                ctor->memberInits.push_back(std::move(init));
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
        }
        if (!parseFunctionBodyOrEnding(ctor, true, false)) {
            restoreLocalTypes();
            return false;
        }
        restoreLocalTypes();
        ctor->requiresClause = tmpl->requiresClause;
        tmpl->name = ctor->name;
        tmpl->qualifiedName = ctor->qualifiedName;
        tmpl->isExported = parsingExport_;
        ctor->isExported = parsingExport_;
        tmpl->templatedFunction = ctor;
        tu->templates.push_back(tmpl);
        return true;
    }

    TranslationUnit scratch;
    if (!parseFunctionOrGlobal(&scratch, LinkageKind::CPlusPlus, isStatic, isInline, isConstexpr, false, isConsteval)) {
        restoreLocalTypes();
        return false;
    }
    restoreLocalTypes();

    if (!scratch.functions.empty()) {
        FunctionDecl* fn = scratch.functions[0];
        if (fn->requiresClause != nullptr) {
            appendConstraintAnd(fn->requiresClause);
            fn->requiresClause = implicitConstraint;
            tmpl->requiresClause = implicitConstraint;
        } else {
            fn->requiresClause = tmpl->requiresClause;
        }
        tmpl->name = fn->name;
        tmpl->qualifiedName = fn->qualifiedName;
        tmpl->isExported = parsingExport_;
        fn->isExported = parsingExport_;
        tmpl->templatedFunction = fn;
        tu->templates.push_back(tmpl);
        return true;
    }
    if (!scratch.globals.empty()) {
        GlobalVarDecl* gv = scratch.globals[0];
        tmpl->name = gv->name;
        tmpl->qualifiedName = gv->qualifiedName;
        tmpl->isExported = parsingExport_;
        gv->isExported = parsingExport_;
        tmpl->templatedVar = gv;
        tu->templates.push_back(tmpl);
        knownTypeNames_.push_back(tmpl->name);
        knownTypeNames_.push_back(tmpl->qualifiedName);
        return true;
    }
    return false;
}

StructDecl* Parser::parseStructDecl(bool isClass)
{
    const SourceLocation startLoc = current().location;
    advance(); // struct or class

    bool isPacked = false;
    parseAttributes(isPacked);

    if (!check(TokenKind::Identifier)) {
        reportError(DiagnosticId::ExpectedToken, current().location, isClass ? "class name" : "struct name");
        return nullptr;
    }

    auto* sd = context_.create<StructDecl>();
    sd->location = startLoc;
    sd->isPacked = isPacked;
    sd->name = advance().lexeme;

    // Handle template specialization syntax: struct is_same<T, T> { ... } or struct conditional<false, T, F> { ... }.
    if (match(TokenKind::Less)) {
        while (!check(TokenKind::Greater) && !check(TokenKind::EndOfFile)) {
            Type argType;
            if (check(TokenKind::KwTrue) || check(TokenKind::KwFalse) || check(TokenKind::IntLiteral)) {
                const Token tok = advance();
                argType.base = BaseTypeKind::TemplateParam;
                argType.structName = (tok.kind == TokenKind::KwTrue)
                    ? "true"
                    : (tok.kind == TokenKind::KwFalse ? "false" : std::to_string(tok.intValue));
            } else if (!parseType(argType)) {
                return nullptr;
            }
            if (match(TokenKind::Ellipsis)) {
                argType.isPackExpansion = true;
            }
            sd->templateSpecArgs.push_back(std::move(argType));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!expect(TokenKind::Greater, ">")) {
            return nullptr;
        }
    }

    parseAttributes(isPacked);
    sd->isPacked = sd->isPacked || isPacked;
    if (match(TokenKind::KwFinal)) {
        sd->isFinal = true;
    }

    const std::string baseName = sd->name;
    sd->qualifiedName = qualifyName(baseName);
    knownTypeNames_.push_back(baseName);
    knownTypeNames_.push_back(sd->qualifiedName);

    if (match(TokenKind::Semicolon)) {
        return sd;
    }

    if (match(TokenKind::Colon)) {
        if (match(TokenKind::KwPublic) || match(TokenKind::KwPrivate)) {
            // Optional access specifier.
        }
        Type baseType;
        if (!parseType(baseType)) {
            return nullptr;
        }
        sd->baseStructName = baseType.structName;
    }

    if (!expect(TokenKind::LBrace, "{")) {
        return nullptr;
    }

    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        if (match(TokenKind::Semicolon)) {
            continue;
        }
        if (match(TokenKind::KwPublic) || match(TokenKind::KwPrivate)) {
            if (!expect(TokenKind::Colon, ":")) {
                return nullptr;
            }
            continue;
        }
        bool ignoredMemberPacked = false;
        parseAttributes(ignoredMemberPacked);
        if (match(TokenKind::Semicolon)) {
            continue;
        }

        // Nested struct or class declaration: struct promise_type { ... };
        if (check(TokenKind::KwStruct) || check(TokenKind::KwClass)) {
            const bool nestedIsClass = check(TokenKind::KwClass);
            const size_t saved = cursor_;
            advance();
            bool dummyPacked = false;
            parseAttributes(dummyPacked);
            if (check(TokenKind::Identifier)
                && (peekToken(1).kind == TokenKind::LBrace || peekToken(1).kind == TokenKind::Semicolon
                    || peekToken(1).kind == TokenKind::Colon || peekToken(1).kind == TokenKind::KwFinal)) {
                cursor_ = saved;
                namespaceStack_.push_back(baseName);
                StructDecl* nested = parseStructDecl(nestedIsClass);
                namespaceStack_.pop_back();
                if (nested == nullptr) {
                    return nullptr;
                }
                nested->isExported = parsingExport_;
                pendingStructs_.push_back(nested);
                continue;
            }
            cursor_ = saved;
        }

        // Constructor: [explicit] StructName(...) [: member_(arg)] [{ ... } | = default;]
        if ((check(TokenKind::Identifier) && current().lexeme == "explicit" && peekToken(1).kind == TokenKind::Identifier && peekToken(1).lexeme == baseName && peekToken(2).kind == TokenKind::LParen)
            || (check(TokenKind::Identifier) && current().lexeme == baseName && peekToken(1).kind == TokenKind::LParen)) {
            if (check(TokenKind::Identifier) && current().lexeme == "explicit") {
                advance();
            }
            auto* ctor = context_.create<FunctionDecl>();
            ctor->location = current().location;
            ctor->name = advance().lexeme;
            ctor->qualifiedName = sd->qualifiedName + "::" + ctor->name;
            ctor->returnRichType = Type::fromTypeKind(TypeKind::Void);
            ctor->returnType = TypeKind::Void;
            ctor->isConstructor = true;
            ctor->isMemberMethod = true;
            ctor->ownerStruct = sd->qualifiedName;
            ctor->scopeNamespaces = namespaceStack_;
            ctor->scopeNamespaces.push_back(sd->qualifiedName);
            if (!expect(TokenKind::LParen, "(") || !parseParamList(ctor->params, false)) {
                return nullptr;
            }
            if (match(TokenKind::KwNoexcept)) {
                ctor->isNoexcept = true;
            }
            if (match(TokenKind::Colon)) {
                while (true) {
                    if (!check(TokenKind::Identifier)) {
                        return nullptr;
                    }
                    MemberInit init;
                    init.memberName = advance().lexeme;
                    if (!expect(TokenKind::LParen, "(")) {
                        return nullptr;
                    }
                    init.value = parseExpression();
                    if (init.value == nullptr || !expect(TokenKind::RParen, ")")) {
                        return nullptr;
                    }
                    ctor->memberInits.push_back(std::move(init));
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
            }
            if (!parseFunctionBodyOrEnding(ctor, true, false)) {
                return nullptr;
            }
            sd->methods.push_back(ctor);
            continue;
        }

        if (check(TokenKind::KwTemplate)) {
            TranslationUnit scratchTu;
            if (!parseTemplateDecl(&scratchTu, baseName)) {
                return nullptr;
            }
            for (TemplateDecl* td : scratchTu.templates) {
                td->scopeNamespaces.push_back(sd->qualifiedName);
                if (td->templatedFunction != nullptr) {
                    td->templatedFunction->ownerStruct = sd->qualifiedName;
                    td->templatedFunction->qualifiedName = td->templatedFunction->isConstructor
                        ? (sd->qualifiedName + "::__ctor")
                        : (sd->qualifiedName + "::" + td->templatedFunction->name);
                    td->qualifiedName = td->templatedFunction->qualifiedName;
                    td->templatedFunction->isMemberMethod = !td->templatedFunction->isStatic;
                    if (!td->templatedFunction->params.empty() && td->templatedFunction->params[0].isExplicitObject) {
                        td->templatedFunction->isMemberMethod = true;
                    }
                }
                pendingTemplates_.push_back(td);
            }
            continue;
        }

        bool isStatic = false;
        bool isConstexpr = false;
        bool isConsteval = false;
        bool isInline = false;
        bool isVirtual = false;
        while (check(TokenKind::KwStatic) || check(TokenKind::KwConstexpr) || check(TokenKind::KwConsteval)
            || check(TokenKind::KwInline) || check(TokenKind::KwVirtual)
            || (check(TokenKind::Identifier) && current().lexeme == "explicit")) {
            if (match(TokenKind::KwStatic)) {
                isStatic = true;
            } else if (match(TokenKind::KwConstexpr)) {
                isConstexpr = true;
            } else if (match(TokenKind::KwConsteval)) {
                isConsteval = true;
            } else if (match(TokenKind::KwInline)) {
                isInline = true;
            } else if (match(TokenKind::KwVirtual)) {
                isVirtual = true;
            } else {
                advance();
            }
        }

        // Conversion operator: [explicit] [constexpr] operator bool() [const] [noexcept] { ... }
        if (check(TokenKind::Identifier) && current().lexeme == "operator" && peekToken(1).kind == TokenKind::KwBool) {
            const SourceLocation convLoc = current().location;
            advance();
            advance();
            auto* conv = context_.create<FunctionDecl>();
            conv->location = convLoc;
            conv->name = "operator bool";
            conv->qualifiedName = sd->qualifiedName + "::operator bool";
            conv->returnRichType = Type::fromTypeKind(TypeKind::Bool);
            conv->returnType = TypeKind::Bool;
            conv->isConstexpr = isConstexpr;
            conv->isInline = isInline;
            conv->isMemberMethod = true;
            conv->ownerStruct = sd->qualifiedName;
            conv->scopeNamespaces = namespaceStack_;
            conv->scopeNamespaces.push_back(sd->qualifiedName);
            if (!expect(TokenKind::LParen, "(") || !expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            while (check(TokenKind::KwConst) || check(TokenKind::KwNoexcept)) {
                if (match(TokenKind::KwConst)) {
                    conv->isConstMethod = true;
                } else if (match(TokenKind::KwNoexcept)) {
                    conv->isNoexcept = true;
                }
            }
            if (!parseFunctionBodyOrEnding(conv, true, true)) {
                return nullptr;
            }
            sd->methods.push_back(conv);
            continue;
        }

        // Destructor: [virtual] ~ClassName() [noexcept] [override] [final] [{ ... } | = default; | = 0;]
        if (match(TokenKind::Tilde)) {
            if (!check(TokenKind::Identifier) || current().lexeme != baseName) {
                reportError(DiagnosticId::ExpectedToken, current().location, "~" + baseName);
                return nullptr;
            }
            auto* dtor = context_.create<FunctionDecl>();
            dtor->location = startLoc;
            dtor->name = "~" + advance().lexeme;
            dtor->qualifiedName = sd->qualifiedName + "::" + dtor->name;
            dtor->returnRichType = Type::fromTypeKind(TypeKind::Void);
            dtor->returnType = TypeKind::Void;
            dtor->isDestructor = true;
            dtor->isMemberMethod = true;
            dtor->isVirtual = isVirtual;
            dtor->isInline = isInline;
            dtor->ownerStruct = sd->qualifiedName;
            dtor->scopeNamespaces = namespaceStack_;
            dtor->scopeNamespaces.push_back(sd->qualifiedName);
            if (!expect(TokenKind::LParen, "(") || !expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            while (check(TokenKind::KwNoexcept) || check(TokenKind::KwOverride) || check(TokenKind::KwFinal)) {
                if (match(TokenKind::KwNoexcept)) {
                    dtor->isNoexcept = true;
                } else if (match(TokenKind::KwOverride)) {
                    dtor->isOverride = true;
                    dtor->isVirtual = true;
                } else if (match(TokenKind::KwFinal)) {
                    dtor->isFinal = true;
                }
            }
            if (!parseFunctionBodyOrEnding(dtor, true, true)) {
                return nullptr;
            }
            sd->destructor = dtor;
            sd->methods.push_back(dtor);
            continue;
        }

        // Constructor preceded by constexpr: constexpr span(...) ...
        if (check(TokenKind::Identifier) && current().lexeme == baseName && peekToken(1).kind == TokenKind::LParen) {
            auto* ctor = context_.create<FunctionDecl>();
            ctor->location = current().location;
            ctor->name = advance().lexeme;
            ctor->qualifiedName = sd->qualifiedName + "::" + ctor->name;
            ctor->returnRichType = Type::fromTypeKind(TypeKind::Void);
            ctor->returnType = TypeKind::Void;
            ctor->isConstructor = true;
            ctor->isConstexpr = isConstexpr;
            ctor->isMemberMethod = true;
            ctor->ownerStruct = sd->qualifiedName;
            ctor->scopeNamespaces = namespaceStack_;
            ctor->scopeNamespaces.push_back(sd->qualifiedName);
            if (!expect(TokenKind::LParen, "(") || !parseParamList(ctor->params, false)) {
                return nullptr;
            }
            if (match(TokenKind::KwNoexcept)) {
                ctor->isNoexcept = true;
            }
            if (match(TokenKind::Colon)) {
                while (true) {
                    if (!check(TokenKind::Identifier)) {
                        return nullptr;
                    }
                    MemberInit init;
                    init.memberName = advance().lexeme;
                    if (!expect(TokenKind::LParen, "(")) {
                        return nullptr;
                    }
                    init.value = parseExpression();
                    if (init.value == nullptr || !expect(TokenKind::RParen, ")")) {
                        return nullptr;
                    }
                    ctor->memberInits.push_back(std::move(init));
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
            }
            if (!parseFunctionBodyOrEnding(ctor, true, false)) {
                return nullptr;
            }
            sd->methods.push_back(ctor);
            continue;
        }

        if (check(TokenKind::KwUsing)) {
            TypeAliasDecl* memberAlias = parseUsingAlias();
            if (memberAlias == nullptr) {
                return nullptr;
            }
            // Represent `using type = T;` inside traits by attaching a synthetic static constant or storing in alias table later.
            // Store inside staticConstants via VarDeclStmt with name = "__using__" + name and richType = targetType.
            auto* aliasHolder = context_.create<VarDeclStmt>();
            aliasHolder->location = memberAlias->location;
            aliasHolder->name = "__type_alias__:" + memberAlias->name;
            aliasHolder->richType = memberAlias->targetType;
            aliasHolder->type = memberAlias->targetType.toTypeKind();
            aliasHolder->isStatic = true;
            sd->staticConstants.push_back(aliasHolder);
            continue;
        }

        Type memberType;
        if (!parseType(memberType)) {
            return nullptr;
        }

        std::string memberName;
        if (check(TokenKind::Identifier) && current().lexeme == "operator") {
            if (!parseOperatorName(memberName)) {
                return nullptr;
            }
        } else if (check(TokenKind::Identifier)) {
            memberName = advance().lexeme;
        } else {
            reportError(DiagnosticId::ExpectedToken, current().location, "member identifier");
            return nullptr;
        }

        if (match(TokenKind::LParen)) {
            auto* method = context_.create<FunctionDecl>();
            method->location = startLoc;
            method->name = memberName;
            method->qualifiedName = sd->qualifiedName + "::" + memberName;
            method->returnRichType = memberType;
            method->returnType = memberType.toTypeKind();
            method->isStatic = isStatic;
            method->isConstexpr = isConstexpr;
            method->isConsteval = isConsteval;
            method->isInline = isInline;
            method->isVirtual = isVirtual;
            method->isMemberMethod = !isStatic;
            method->ownerStruct = sd->qualifiedName;
            method->scopeNamespaces = namespaceStack_;
            method->scopeNamespaces.push_back(sd->qualifiedName);

            if (!parseParamList(method->params, !isStatic, true)) {
                return nullptr;
            }
            if (!method->params.empty() && method->params[0].isExplicitObject) {
                // Explicit object parameter receives &obj directly.
                method->isMemberMethod = true;
            }
            while (check(TokenKind::KwConst) || check(TokenKind::KwNoexcept) || check(TokenKind::KwOverride) || check(TokenKind::KwFinal)) {
                if (match(TokenKind::KwConst)) {
                    method->isConstMethod = true;
                } else if (match(TokenKind::KwNoexcept)) {
                    method->isNoexcept = true;
                } else if (match(TokenKind::KwOverride)) {
                    method->isOverride = true;
                    method->isVirtual = true;
                } else if (match(TokenKind::KwFinal)) {
                    method->isFinal = true;
                }
            }
            if (match(TokenKind::KwRequires)) {
                method->requiresClause = parseLogicalOr();
                if (method->requiresClause == nullptr) {
                    return nullptr;
                }
            }
            if (!parseFunctionBodyOrEnding(method, true, true)) {
                return nullptr;
            }
            if (!method->params.empty() && method->params[0].isExplicitObject
                && method->params[0].richType.base == BaseTypeKind::Auto) {
                auto* synthTmpl = context_.create<TemplateDecl>();
                synthTmpl->location = method->location;
                synthTmpl->name = method->name;
                synthTmpl->qualifiedName = method->qualifiedName;
                synthTmpl->scopeNamespaces = namespaceStack_;
                synthTmpl->scopeNamespaces.push_back(sd->qualifiedName);
                TemplateParam selfParam;
                selfParam.isTypeParam = true;
                selfParam.name = "__deduced_self";
                synthTmpl->params.push_back(std::move(selfParam));
                method->params[0].richType.base = BaseTypeKind::TemplateParam;
                method->params[0].richType.structName = "__deduced_self";
                synthTmpl->templatedFunction = method;
                pendingTemplates_.push_back(synthTmpl);
                continue;
            }
            sd->methods.push_back(method);
            continue;
        }

        // Data member or static constexpr constant.
        if (match(TokenKind::LBracket)) {
            if (check(TokenKind::IntLiteral)) {
                memberType.arrayLength = static_cast<uint64_t>(advance().intValue);
            } else if (check(TokenKind::Identifier)) {
                memberType.arrayLengthParam = advance().lexeme;
            } else {
                reportError(DiagnosticId::ExpectedExpression, current().location, "array length");
                return nullptr;
            }
            if (!expect(TokenKind::RBracket, "]")) {
                return nullptr;
            }
        }

        Expr* init = nullptr;
        if (match(TokenKind::Equal)) {
            init = parseExpression();
            if (init == nullptr) {
                return nullptr;
            }
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }

        if (isStatic) {
            auto* sc = context_.create<VarDeclStmt>();
            sc->location = startLoc;
            sc->name = memberName;
            sc->richType = memberType;
            sc->type = memberType.toTypeKind();
            sc->initializer = init;
            sc->isStatic = true;
            sc->isConstexpr = isConstexpr;
            sd->staticConstants.push_back(sc);
        } else {
            sd->fields.push_back(StructField { memberType, memberName, init, 0 });
        }
    }

    if (!expect(TokenKind::RBrace, "}")) {
        return nullptr;
    }
    bool trailingPacked = false;
    parseAttributes(trailingPacked);
    sd->isPacked = sd->isPacked || trailingPacked;
    if (!expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return sd;
}

EnumDecl* Parser::parseEnumDecl()
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwEnum, "enum")) {
        return nullptr;
    }
    auto* ed = context_.create<EnumDecl>();
    ed->location = startLoc;
    ed->isScoped = match(TokenKind::KwClass);
    ed->underlyingType = Type::fromTypeKind(TypeKind::Int32);

    if (check(TokenKind::Identifier)) {
        ed->name = advance().lexeme;
        ed->qualifiedName = qualifyName(ed->name);
        knownTypeNames_.push_back(ed->name);
        knownTypeNames_.push_back(ed->qualifiedName);
    }

    if (match(TokenKind::Colon)) {
        if (!parseType(ed->underlyingType)) {
            return nullptr;
        }
    }

    if (!expect(TokenKind::LBrace, "{")) {
        return nullptr;
    }
    int64_t nextValue = 0;
    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        if (!check(TokenKind::Identifier)) {
            reportError(DiagnosticId::ExpectedToken, current().location, "enumerator");
            return nullptr;
        }
        const std::string eName = advance().lexeme;
        if (match(TokenKind::Equal)) {
            if (check(TokenKind::IntLiteral)) {
                nextValue = advance().intValue;
            } else if (match(TokenKind::Minus) && check(TokenKind::IntLiteral)) {
                nextValue = -advance().intValue;
            } else {
                reportError(DiagnosticId::ExpectedExpression, current().location, "enum value");
                return nullptr;
            }
        }
        ed->enumerators.emplace_back(eName, nextValue);
        ++nextValue;
        if (!match(TokenKind::Comma)) {
            break;
        }
    }
    if (!expect(TokenKind::RBrace, "}") || !expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return ed;
}

TypeAliasDecl* Parser::parseUsingAlias()
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwUsing, "using")) {
        return nullptr;
    }
    if (!check(TokenKind::Identifier)) {
        reportError(DiagnosticId::ExpectedToken, current().location, "alias identifier");
        return nullptr;
    }
    auto* alias = context_.create<TypeAliasDecl>();
    alias->location = startLoc;
    alias->name = advance().lexeme;
    alias->qualifiedName = qualifyName(alias->name);
    if (!expect(TokenKind::Equal, "=")) {
        return nullptr;
    }
    if (!parseType(alias->targetType)) {
        return nullptr;
    }
    if (!expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    knownTypeNames_.push_back(alias->name);
    knownTypeNames_.push_back(alias->qualifiedName);
    return alias;
}

TypeAliasDecl* Parser::parseTypedefDecl()
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwTypedef, "typedef")) {
        return nullptr;
    }
    auto* alias = context_.create<TypeAliasDecl>();
    alias->location = startLoc;
    if (!parseType(alias->targetType)) {
        return nullptr;
    }
    if (!check(TokenKind::Identifier)) {
        reportError(DiagnosticId::ExpectedToken, current().location, "typedef name");
        return nullptr;
    }
    alias->name = advance().lexeme;
    alias->qualifiedName = qualifyName(alias->name);
    if (!expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    knownTypeNames_.push_back(alias->name);
    knownTypeNames_.push_back(alias->qualifiedName);
    return alias;
}

StaticAssertDecl* Parser::parseStaticAssert()
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwStaticAssert, "static_assert")) {
        return nullptr;
    }
    if (!expect(TokenKind::LParen, "(")) {
        return nullptr;
    }
    auto* sa = context_.create<StaticAssertDecl>();
    sa->location = startLoc;
    sa->condition = parseExpression();
    if (sa->condition == nullptr) {
        return nullptr;
    }
    if (match(TokenKind::Comma)) {
        if (!check(TokenKind::StringLiteral)) {
            reportError(DiagnosticId::ExpectedToken, current().location, "static_assert message");
            return nullptr;
        }
        sa->message = advance().lexeme;
    }
    if (!expect(TokenKind::RParen, ")") || !expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return sa;
}

bool Parser::parseFunctionOrGlobal(
    TranslationUnit* tu,
    LinkageKind linkage,
    bool isStatic,
    bool isInline,
    bool isConstexpr,
    bool isExtern,
    bool isConsteval)
{
    const SourceLocation startLoc = current().location;
    Type declType;
    if (!parseType(declType)) {
        return false;
    }

    std::string declName;
    if (check(TokenKind::Identifier) && current().lexeme == "operator") {
        if (!parseOperatorName(declName)) {
            return false;
        }
    } else if (check(TokenKind::Identifier)) {
        declName = advance().lexeme;
    } else {
        reportError(DiagnosticId::ExpectedToken, current().location, "declaration identifier");
        return false;
    }

    if (match(TokenKind::LParen)) {
        auto* fn = context_.create<FunctionDecl>();
        fn->location = startLoc;
        fn->name = std::move(declName);
        fn->qualifiedName = (linkage == LinkageKind::ExternC || fn->name == "main") ? fn->name : qualifyName(fn->name);
        fn->returnRichType = declType;
        fn->returnType = declType.toTypeKind();
        fn->linkage = linkage;
        fn->isStatic = isStatic;
        fn->isInline = isInline;
        fn->isConstexpr = isConstexpr;
        fn->isConsteval = isConsteval;
        fn->isExported = parsingExport_;
        fn->scopeNamespaces = namespaceStack_;

        if (!parseParamList(fn->params, true, true)) {
            return false;
        }

        if (match(TokenKind::KwNoexcept)) {
            fn->isNoexcept = true;
        }
        if (match(TokenKind::KwRequires)) {
            fn->requiresClause = parseLogicalOr();
            if (fn->requiresClause == nullptr) {
                return false;
            }
        }

        if (!parseFunctionBodyOrEnding(fn, false, false)) {
            return false;
        }
        tu->functions.push_back(fn);
        return true;
    }

    // Global variable declaration.
    auto* gv = context_.create<GlobalVarDecl>();
    gv->location = startLoc;
    gv->name = std::move(declName);
    gv->qualifiedName = (linkage == LinkageKind::ExternC) ? gv->name : qualifyName(gv->name);
    gv->type = declType;
    gv->isStatic = isStatic;
    gv->isConstexpr = isConstexpr;
    gv->isExtern = isExtern;
    gv->isExported = parsingExport_;

    if (match(TokenKind::LBracket)) {
        if (!check(TokenKind::RBracket)) {
            if (!check(TokenKind::IntLiteral)) {
                reportError(DiagnosticId::ExpectedExpression, current().location, "array size");
                return false;
            }
            gv->type.arrayLength = static_cast<uint64_t>(advance().intValue);
        }
        if (!expect(TokenKind::RBracket, "]")) {
            return false;
        }
    }

    if (match(TokenKind::Equal)) {
        if (match(TokenKind::LBrace)) {
            while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                Expr* elem = parseExpression();
                if (elem == nullptr) {
                    return false;
                }
                gv->initValues.push_back(elem);
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
            if (!expect(TokenKind::RBrace, "}")) {
                return false;
            }
            if (gv->type.arrayLength == 0 && !gv->initValues.empty()) {
                gv->type.arrayLength = gv->initValues.size();
            }
        } else {
            gv->initializer = parseExpression();
            if (gv->initializer == nullptr) {
                return false;
            }
        }
    }

    if (!expect(TokenKind::Semicolon, ";")) {
        return false;
    }
    tu->globals.push_back(gv);
    return true;
}

bool Parser::parseParamList(std::vector<ParamDecl>& outParams, bool allowExplicitObject, bool allowUnnamed)
{
    if (!check(TokenKind::RParen)) {
        while (true) {
            if (match(TokenKind::Ellipsis)) {
                break;
            }
            ParamDecl param;
            param.location = current().location;
            if (allowExplicitObject && outParams.empty() && match(TokenKind::KwThis)) {
                param.isExplicitObject = true;
            }
            if (!parseType(param.richType)) {
                return false;
            }
            if (match(TokenKind::Ellipsis)) {
                // [ISO/IEC 14882:2024 §13.7.4] Mark function parameter pack expansion.
                param.isPackExpansion = true;
            }
            if (outParams.empty() && !param.isExplicitObject && !param.richType.isPointer()
                && !param.richType.isReference && param.richType.base == BaseTypeKind::Void
                && check(TokenKind::RParen)) {
                // [ISO/IEC 14882:2024 §9.3.4.6] Single unnamed void parameter denotes an empty parameter list.
                break;
            }
            param.type = param.richType.toTypeKind();
            if (check(TokenKind::Identifier)) {
                param.name = advance().lexeme;
            } else if (allowUnnamed && (check(TokenKind::Comma) || check(TokenKind::RParen))) {
                // [ISO/IEC 14882:2024 §9.3.4.6] Synthesize unique placeholder for omitted parameter name.
                param.name = "__anon_param_" + std::to_string(outParams.size());
            } else {
                reportError(DiagnosticId::ExpectedToken, current().location, "parameter identifier");
                return false;
            }
            outParams.push_back(std::move(param));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
    }
    return expect(TokenKind::RParen, ")");
}

bool Parser::parseFunctionBodyOrEnding(FunctionDecl* fn, bool allowDefault, bool allowPureVirtual)
{
    // [ISO/IEC 14882:2024 §9.5.2–§9.5.3] Parse defaulted, deleted, pure virtual, prototype, or compound body.
    if (match(TokenKind::Equal)) {
        if (match(TokenKind::KwDelete)) {
            if (!expect(TokenKind::Semicolon, ";")) {
                return false;
            }
            fn->isDeleted = true;
            fn->isDeclarationOnly = true;
            return true;
        }
        if (allowDefault && match(TokenKind::KwDefault)) {
            if (!expect(TokenKind::Semicolon, ";")) {
                return false;
            }
            fn->isDefaulted = true;
            fn->isDeclarationOnly = false;
            fn->body = context_.create<CompoundStmt>();
            fn->body->location = fn->location;
            return true;
        }
        if (allowPureVirtual && check(TokenKind::IntLiteral) && current().intValue == 0) {
            advance();
            if (!expect(TokenKind::Semicolon, ";")) {
                return false;
            }
            fn->isPureVirtual = true;
            fn->isVirtual = true;
            fn->isDeclarationOnly = true;
            return true;
        }
        reportError(DiagnosticId::ExpectedToken, current().location, "= delete; or = default;");
        return false;
    }
    if (match(TokenKind::Semicolon)) {
        fn->isDeclarationOnly = true;
        return true;
    }
    fn->body = parseCompoundStmt();
    if (fn->body == nullptr) {
        return false;
    }
    fn->isDeclarationOnly = false;
    return true;
}

void Parser::parseAttributes(bool& outPacked)
{
    // [ISO/IEC 14882:2024 §9.12] Consume balanced [[...]] and GNU __attribute__((...)) sequences.
    while (true) {
        if (match(TokenKind::KwAttribute)) {
            if (match(TokenKind::LParen) && match(TokenKind::LParen)) {
                int parenDepth = 2;
                while (parenDepth > 0 && !check(TokenKind::EndOfFile)) {
                    if (check(TokenKind::LParen)) {
                        ++parenDepth;
                    } else if (check(TokenKind::RParen)) {
                        --parenDepth;
                    } else if (check(TokenKind::Identifier) && current().lexeme == "packed") {
                        outPacked = true;
                    }
                    advance();
                }
            }
            continue;
        }
        if (check(TokenKind::LBracket) && peekToken(1).kind == TokenKind::LBracket) {
            advance();
            advance();
            int parenDepth = 0;
            int bracketDepth = 0;
            bool sawAssume = false;
            while (!check(TokenKind::EndOfFile)) {
                if (check(TokenKind::LParen)) {
                    ++parenDepth;
                    advance();
                    continue;
                }
                if (check(TokenKind::RParen)) {
                    if (parenDepth > 0) {
                        --parenDepth;
                    }
                    advance();
                    continue;
                }
                if (check(TokenKind::LBracket)) {
                    ++bracketDepth;
                    advance();
                    continue;
                }
                if (check(TokenKind::RBracket)) {
                    if (bracketDepth > 0) {
                        --bracketDepth;
                        advance();
                        continue;
                    }
                    if (parenDepth == 0 && peekToken(1).kind == TokenKind::RBracket) {
                        break;
                    }
                    advance();
                    continue;
                }
                if (parenDepth == 0 && bracketDepth == 0) {
                    if (check(TokenKind::Identifier)) {
                        if (current().lexeme == "assume") {
                            sawAssume = true;
                        } else if (current().lexeme == "packed") {
                            outPacked = true;
                        }
                    } else if (check(TokenKind::Comma)) {
                        sawAssume = false;
                    } else if (sawAssume && check(TokenKind::Ellipsis)) {
                        // [ISO/IEC 14882:2024 §9.12.3] Reject pack expansion on [[assume(...)]] attributes.
                        reportError(DiagnosticId::ExpectedToken, current().location, "non-pack assume attribute");
                    }
                } else if (check(TokenKind::Identifier) && current().lexeme == "packed") {
                    outPacked = true;
                }
                advance();
            }
            match(TokenKind::RBracket);
            match(TokenKind::RBracket);
            continue;
        }
        break;
    }
}

bool Parser::parseType(Type& outType)
{
    outType = Type { };
    bool sawConst = false;
    bool sawVolatile = false;
    bool sawSigned = false;
    bool sawUnsigned = false;
    bool sawShort = false;
    int longCount = 0;
    bool sawInt = false;
    bool sawChar = false;
    bool sawBool = false;
    bool sawFloat = false;
    bool sawDouble = false;
    bool sawVoid = false;

    bool sawTypename = false;
    while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile) || check(TokenKind::KwTypename)) {
        if (match(TokenKind::KwConst)) {
            sawConst = true;
        } else if (match(TokenKind::KwVolatile)) {
            sawVolatile = true;
        } else {
            sawTypename = true;
            advance();
        }
    }

    if (match(TokenKind::KwDecltype)) {
        if (!expect(TokenKind::LParen, "(")) {
            return false;
        }
        Expr* expr = parseExpression();
        if (expr == nullptr || !expect(TokenKind::RParen, ")")) {
            return false;
        }
        if (dynamic_cast<NullLiteralExpr*>(expr) != nullptr) {
            outType.base = BaseTypeKind::NullPtr;
        } else {
            outType.base = BaseTypeKind::Int64;
        }
    } else if (match(TokenKind::KwStruct) || match(TokenKind::KwClass) || match(TokenKind::KwEnum)) {
        if (!check(TokenKind::Identifier)) {
            reportError(DiagnosticId::ExpectedType, current().location, current().lexeme);
            return false;
        }
        outType.base = BaseTypeKind::Struct;
        outType.structName = advance().lexeme;
    } else {
        while (check(TokenKind::KwSigned) || check(TokenKind::KwUnsigned) || check(TokenKind::KwShort)
            || check(TokenKind::KwLong) || check(TokenKind::KwInt) || check(TokenKind::KwChar)
            || check(TokenKind::KwBool) || check(TokenKind::KwFloat) || check(TokenKind::KwDouble)
            || check(TokenKind::KwVoid)) {
            if (match(TokenKind::KwSigned)) {
                sawSigned = true;
            } else if (match(TokenKind::KwUnsigned)) {
                sawUnsigned = true;
            } else if (match(TokenKind::KwShort)) {
                sawShort = true;
            } else if (match(TokenKind::KwLong)) {
                ++longCount;
            } else if (match(TokenKind::KwInt)) {
                sawInt = true;
            } else if (match(TokenKind::KwChar)) {
                sawChar = true;
            } else if (match(TokenKind::KwBool)) {
                sawBool = true;
            } else if (match(TokenKind::KwFloat)) {
                sawFloat = true;
            } else if (match(TokenKind::KwDouble)) {
                sawDouble = true;
            } else if (match(TokenKind::KwVoid)) {
                sawVoid = true;
            }
        }

        if (sawVoid) {
            outType.base = BaseTypeKind::Void;
        } else if (match(TokenKind::KwAuto)) {
            outType.base = BaseTypeKind::Auto;
        } else if (sawBool) {
            outType.base = BaseTypeKind::Bool;
        } else if (sawFloat) {
            outType.base = BaseTypeKind::Float32;
        } else if (sawDouble) {
            outType.base = BaseTypeKind::Float64;
        } else if (sawChar) {
            outType.base = sawUnsigned ? BaseTypeKind::UInt8 : BaseTypeKind::Int8;
        } else if (sawShort) {
            outType.base = sawUnsigned ? BaseTypeKind::UInt16 : BaseTypeKind::Int16;
        } else if (longCount > 0) {
            outType.base = sawUnsigned ? BaseTypeKind::UInt64 : BaseTypeKind::Int64;
        } else if (sawSigned || sawUnsigned || sawInt) {
            outType.base = sawUnsigned ? BaseTypeKind::UInt32 : BaseTypeKind::Int32;
        } else if (check(TokenKind::Identifier)
            && (sawTypename || insideTemplateHeader_ || peekToken(1).kind == TokenKind::ColonColon
                || std::find(knownTypeNames_.begin(), knownTypeNames_.end(), current().lexeme) != knownTypeNames_.end())) {
            std::vector<std::string> scopes;
            std::vector<std::vector<Type>> scopeArgs;
            std::vector<bool> scopeHasArgs;
            std::string name;
            std::vector<Type> tArgs;
            bool hasArgs = false;
            if (!parseQualifiedName(scopes, scopeArgs, name, tArgs, &hasArgs, &scopeHasArgs)) {
                return false;
            }
            std::string full;
            for (size_t i = 0; i < scopes.size(); ++i) {
                if (i > 0) {
                    full.append("::");
                }
                full.append(scopes[i]);
            }
            outType.base = BaseTypeKind::Struct;
            if (!hasArgs && tArgs.empty() && !scopeArgs.empty()
                && (!scopeArgs.back().empty() || (!scopeHasArgs.empty() && scopeHasArgs.back()))) {
                outType.structName = full;
                outType.templateArgs = std::move(scopeArgs.back());
                outType.hasTemplateArgs = true;
                outType.memberTypeName = name;
            } else {
                if (!full.empty()) {
                    full.append("::");
                }
                full.append(name);
                outType.structName = full;
                outType.templateArgs = std::move(tArgs);
                outType.hasTemplateArgs = hasArgs;
            }
        } else {
            reportError(DiagnosticId::ExpectedType, current().location, current().lexeme);
            return false;
        }
    }

    while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile)) {
        if (match(TokenKind::KwConst)) {
            sawConst = true;
        } else if (match(TokenKind::KwVolatile)) {
            sawVolatile = true;
        }
    }

    while (match(TokenKind::Star)) {
        if (outType.pointerDepth == 0) {
            outType.isPointeeConst = sawConst;
            outType.isPointeeVolatile = sawVolatile;
            sawConst = false;
            sawVolatile = false;
        }
        ++outType.pointerDepth;
        while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile)) {
            if (match(TokenKind::KwConst)) {
                sawConst = true;
            } else if (match(TokenKind::KwVolatile)) {
                sawVolatile = true;
            }
        }
    }

    const bool sawRvalueRef = match(TokenKind::AmpAmp);
    if (sawRvalueRef || match(TokenKind::Amp)) {
        if (outType.pointerDepth == 0) {
            outType.isPointeeConst = sawConst;
            outType.isPointeeVolatile = sawVolatile;
            sawConst = false;
            sawVolatile = false;
        }
        outType.isReference = true;
        outType.isRvalueRef = sawRvalueRef;
    }

    outType.isConst = sawConst;
    outType.isVolatile = sawVolatile;
    return true;
}

bool Parser::parseQualifiedName(
    std::vector<std::string>& outScopes,
    std::vector<std::vector<Type>>& outScopeArgs,
    std::string& outName,
    std::vector<Type>& outArgs,
    bool* outHasArgs,
    std::vector<bool>* outScopeHasArgs)
{
    outScopes.clear();
    outScopeArgs.clear();
    outArgs.clear();
    if (outHasArgs != nullptr) {
        *outHasArgs = false;
    }
    if (outScopeHasArgs != nullptr) {
        outScopeHasArgs->clear();
    }

    if (!check(TokenKind::Identifier)) {
        reportError(DiagnosticId::ExpectedToken, current().location, "identifier");
        return false;
    }

    std::string segName = advance().lexeme;
    std::vector<Type> segArgs;
    bool segHasArgs = false;

    auto maybeParseTemplateArgs = [&](std::vector<Type>& dstArgs, bool& outHadArgs) -> bool {
        outHadArgs = false;
        if (!check(TokenKind::Less)) {
            return true;
        }
        const size_t saved = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        advance(); // '<'
        if (check(TokenKind::Greater)) {
            advance();
            silentProbe_ = oldProbe;
            outHadArgs = true;
            return true;
        }
        while (true) {
            Type arg;
            // Support simple integer/boolean non-type template arguments (`true`, `false`, `123`) as well as types.
            if (check(TokenKind::KwTrue) || check(TokenKind::KwFalse) || check(TokenKind::IntLiteral)) {
                const Token tok = advance();
                arg.base = BaseTypeKind::TemplateParam;
                arg.structName = (tok.kind == TokenKind::KwTrue)
                    ? "true"
                    : (tok.kind == TokenKind::KwFalse ? "false" : std::to_string(tok.intValue));
            } else if (!parseType(arg)) {
                cursor_ = saved;
                dstArgs.clear();
                silentProbe_ = oldProbe;
                return false;
            }
            if (match(TokenKind::Ellipsis)) {
                arg.isPackExpansion = true;
            }
            dstArgs.push_back(std::move(arg));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!match(TokenKind::Greater)) {
            cursor_ = saved;
            dstArgs.clear();
            silentProbe_ = oldProbe;
            return false;
        }
        silentProbe_ = oldProbe;
        outHadArgs = true;
        return true;
    };

    // Only parse '<...>' eagerly when the base identifier is a known template/type or followed by '::'.
    if (check(TokenKind::Less)) {
        const size_t saved = cursor_;
        std::vector<Type> candidateArgs;
        bool candHadArgs = false;
        if (maybeParseTemplateArgs(candidateArgs, candHadArgs)
            && (check(TokenKind::ColonColon) || std::find(knownTypeNames_.begin(), knownTypeNames_.end(), segName) != knownTypeNames_.end()
                || check(TokenKind::LParen) || check(TokenKind::Identifier) || check(TokenKind::Star) || check(TokenKind::Amp)
                || check(TokenKind::Ellipsis) || check(TokenKind::Comma) || check(TokenKind::Greater) || check(TokenKind::RParen)
                || check(TokenKind::Semicolon) || check(TokenKind::AmpAmp) || check(TokenKind::PipePipe)
                || check(TokenKind::EqualEqual) || check(TokenKind::BangEqual) || check(TokenKind::LBrace))) {
            segArgs = std::move(candidateArgs);
            segHasArgs = candHadArgs;
        } else {
            cursor_ = saved;
        }
    }

    while (match(TokenKind::ColonColon)) {
        outScopes.push_back(std::move(segName));
        outScopeArgs.push_back(std::move(segArgs));
        if (outScopeHasArgs != nullptr) {
            outScopeHasArgs->push_back(segHasArgs);
        }
        segArgs.clear();
        segHasArgs = false;
        if (!check(TokenKind::Identifier)) {
            reportError(DiagnosticId::ExpectedToken, current().location, "qualified identifier");
            return false;
        }
        segName = advance().lexeme;
        if (check(TokenKind::Less)) {
            const size_t saved = cursor_;
            std::vector<Type> candidateArgs;
            bool candHadArgs = false;
            if (maybeParseTemplateArgs(candidateArgs, candHadArgs)
                && (check(TokenKind::ColonColon) || check(TokenKind::LParen) || check(TokenKind::Identifier)
                    || check(TokenKind::Star) || check(TokenKind::Amp) || check(TokenKind::Ellipsis)
                    || check(TokenKind::Comma) || check(TokenKind::Greater) || check(TokenKind::RParen)
                    || check(TokenKind::Semicolon) || check(TokenKind::AmpAmp) || check(TokenKind::PipePipe)
                    || check(TokenKind::EqualEqual) || check(TokenKind::BangEqual) || check(TokenKind::LBrace))) {
                segArgs = std::move(candidateArgs);
                segHasArgs = candHadArgs;
            } else {
                cursor_ = saved;
            }
        }
    }

    outName = std::move(segName);
    outArgs = std::move(segArgs);
    if (outHasArgs != nullptr) {
        *outHasArgs = segHasArgs;
    }
    return true;
}

CompoundStmt* Parser::parseCompoundStmt()
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::LBrace, "{")) {
        return nullptr;
    }

    auto* block = context_.create<CompoundStmt>();
    block->location = startLoc;

    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        Stmt* stmt = parseStatement();
        if (stmt == nullptr) {
            return nullptr;
        }
        block->statements.push_back(stmt);
    }

    if (!expect(TokenKind::RBrace, "}")) {
        return nullptr;
    }
    return block;
}

bool Parser::looksLikeDeclaration()
{
    if (check(TokenKind::KwStatic) || check(TokenKind::KwConstexpr) || check(TokenKind::KwConst)
        || check(TokenKind::KwVolatile) || check(TokenKind::KwInt) || check(TokenKind::KwLong)
        || check(TokenKind::KwShort) || check(TokenKind::KwChar) || check(TokenKind::KwSigned)
        || check(TokenKind::KwUnsigned) || check(TokenKind::KwBool) || check(TokenKind::KwFloat)
        || check(TokenKind::KwDouble) || check(TokenKind::KwStruct)
        || check(TokenKind::KwClass) || check(TokenKind::KwEnum) || check(TokenKind::KwAuto)
        || (check(TokenKind::KwVoid) && peekToken(1).kind == TokenKind::Star)) {
        return true;
    }
    if (!check(TokenKind::Identifier)) {
        return false;
    }
    const size_t saved = cursor_;
    const bool oldProbe = silentProbe_;
    silentProbe_ = true;
    Type dummy;
    const bool parsedType = parseType(dummy);
    const bool followedByIdent = parsedType && check(TokenKind::Identifier);
    silentProbe_ = oldProbe;
    cursor_ = saved;
    return followedByIdent;
}

Stmt* Parser::parseStatement()
{
    bool ignoredPacked = false;
    parseAttributes(ignoredPacked);
    if (match(TokenKind::Semicolon)) {
        auto* empty = context_.create<CompoundStmt>();
        empty->location = tokens_[cursor_ - 1].location;
        return empty;
    }

    if (check(TokenKind::LBrace)) {
        return parseCompoundStmt();
    }

    if (check(TokenKind::KwStaticAssert)) {
        return parseStaticAssert();
    }

    if (check(TokenKind::Identifier) && peekToken(1).kind == TokenKind::Colon) {
        const Token lbl = advance();
        advance();
        auto* ls = context_.create<LabelStmt>();
        ls->location = lbl.location;
        ls->labelName = lbl.lexeme;
        if (check(TokenKind::RBrace)) {
            auto* empty = context_.create<CompoundStmt>();
            empty->location = current().location;
            ls->stmt = empty;
        } else {
            ls->stmt = parseStatement();
            if (ls->stmt == nullptr) {
                return nullptr;
            }
        }
        return ls;
    }

    if (looksLikeDeclaration()) {
        return parseVarDeclStmt();
    }

    if (match(TokenKind::KwReturn)) {
        auto* ret = context_.create<ReturnStmt>();
        ret->location = current().location;
        if (!check(TokenKind::Semicolon)) {
            ret->value = parseExpression();
            if (ret->value == nullptr) {
                return nullptr;
            }
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return ret;
    }

    if (match(TokenKind::KwCoReturn)) {
        auto* cret = context_.create<CoReturnStmt>();
        cret->location = current().location;
        if (!check(TokenKind::Semicolon)) {
            cret->value = parseExpression();
            if (cret->value == nullptr) {
                return nullptr;
            }
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return cret;
    }

    // [ISO/IEC 14882:2024 §8.5.2] Selection statements: if [!] consteval or if (condition).
    if (match(TokenKind::KwIf)) {
        const SourceLocation ifLoc = current().location;
        if (match(TokenKind::KwConsteval)
            || (check(TokenKind::Bang) && peekToken(1).kind == TokenKind::KwConsteval)) {
            auto* ic = context_.create<IfConstevalStmt>();
            ic->location = ifLoc;
            if (tokens_[cursor_ - 1].kind != TokenKind::KwConsteval) {
                advance(); // !
                advance(); // consteval
                ic->isNegated = true;
            }
            ic->constevalBranch = parseCompoundStmt();
            if (ic->constevalBranch == nullptr) {
                return nullptr;
            }
            if (match(TokenKind::KwElse)) {
                ic->runtimeBranch = parseStatement();
                if (ic->runtimeBranch == nullptr) {
                    return nullptr;
                }
            }
            return ic;
        }
        auto* ifStmt = context_.create<IfStmt>();
        ifStmt->location = ifLoc;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        ifStmt->condition = parseExpression();
        if (ifStmt->condition == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        ifStmt->thenBranch = parseStatement();
        if (ifStmt->thenBranch == nullptr) {
            return nullptr;
        }
        if (match(TokenKind::KwElse)) {
            ifStmt->elseBranch = parseStatement();
            if (ifStmt->elseBranch == nullptr) {
                return nullptr;
            }
        }
        return ifStmt;
    }

    // [ISO/IEC 14882:2024 §14] Structured exception handling try { ... } catch (...) { ... }.
    if (match(TokenKind::KwTry)) {
        auto* ts = context_.create<TryStmt>();
        ts->location = current().location;
        ts->tryBody = parseCompoundStmt();
        if (ts->tryBody == nullptr) {
            return nullptr;
        }
        while (match(TokenKind::KwCatch)) {
            CatchClause cc;
            if (!expect(TokenKind::LParen, "(")) {
                return nullptr;
            }
            if (match(TokenKind::Ellipsis)) {
                cc.isCatchAll = true;
            } else {
                if (!parseType(cc.catchType)) {
                    return nullptr;
                }
                if (check(TokenKind::Identifier)) {
                    cc.varName = advance().lexeme;
                }
            }
            if (!expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            cc.body = parseCompoundStmt();
            if (cc.body == nullptr) {
                return nullptr;
            }
            ts->catches.push_back(std::move(cc));
        }
        if (ts->catches.empty()) {
            reportError(DiagnosticId::ExpectedToken, current().location, "catch");
            return nullptr;
        }
        return ts;
    }

    // [ISO/IEC 14882:2024 §8.5.2] Switch selection statement.
    if (match(TokenKind::KwSwitch)) {
        auto* sw = context_.create<SwitchStmt>();
        sw->location = current().location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        sw->condition = parseExpression();
        if (sw->condition == nullptr || !expect(TokenKind::RParen, ")") || !expect(TokenKind::LBrace, "{")) {
            return nullptr;
        }
        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            if (match(TokenKind::KwCase)) {
                SwitchCase sc;
                sc.isDefault = false;
                sc.value = parseExpression();
                if (sc.value == nullptr || !expect(TokenKind::Colon, ":")) {
                    return nullptr;
                }
                sw->cases.push_back(std::move(sc));
            } else if (match(TokenKind::KwDefault)) {
                SwitchCase sc;
                sc.isDefault = true;
                if (!expect(TokenKind::Colon, ":")) {
                    return nullptr;
                }
                sw->cases.push_back(std::move(sc));
            } else {
                Stmt* s = parseStatement();
                if (s == nullptr) {
                    return nullptr;
                }
                if (!sw->cases.empty()) {
                    sw->cases.back().body.push_back(s);
                }
            }
        }
        if (!expect(TokenKind::RBrace, "}")) {
            return nullptr;
        }
        return sw;
    }

    // [ISO/IEC 14882:2024 §8.6.3] Do-while iteration statement.
    if (match(TokenKind::KwDo)) {
        auto* dw = context_.create<DoWhileStmt>();
        dw->location = current().location;
        dw->body = parseStatement();
        if (dw->body == nullptr || !expect(TokenKind::KwWhile, "while") || !expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        dw->condition = parseExpression();
        if (dw->condition == nullptr || !expect(TokenKind::RParen, ")") || !expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return dw;
    }

    // [ISO/IEC 14882:2024 §8.6.2] While loop statement.
    if (match(TokenKind::KwWhile)) {
        auto* ws = context_.create<WhileStmt>();
        ws->location = current().location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        ws->condition = parseExpression();
        if (ws->condition == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        ws->body = parseStatement();
        if (ws->body == nullptr) {
            return nullptr;
        }
        return ws;
    }

    // [ISO/IEC 14882:2024 §8.6.4, §8.6.5] Classic and range-based for loop statements.
    if (match(TokenKind::KwFor)) {
        const SourceLocation forLoc = current().location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        if (!check(TokenKind::Semicolon)) {
            const size_t saved = cursor_;
            const bool oldProbe = silentProbe_;
            silentProbe_ = true;
            Type probeType;
            const bool gotType = parseType(probeType);
            const bool gotIdent = gotType && check(TokenKind::Identifier);
            std::string probeName;
            if (gotIdent) {
                probeName = advance().lexeme;
            }
            const bool isRangeFor = gotIdent && match(TokenKind::Colon);
            silentProbe_ = oldProbe;
            if (isRangeFor) {
                auto* rf = context_.create<RangeForStmt>();
                rf->location = forLoc;
                rf->varType = probeType;
                rf->varName = std::move(probeName);
                rf->isRef = probeType.isReference;
                rf->rangeExpr = parseExpression();
                if (rf->rangeExpr == nullptr || !expect(TokenKind::RParen, ")")) {
                    return nullptr;
                }
                rf->body = parseStatement();
                if (rf->body == nullptr) {
                    return nullptr;
                }
                return rf;
            }
            cursor_ = saved;
        }
        auto* fs = context_.create<ForStmt>();
        fs->location = forLoc;
        if (!match(TokenKind::Semicolon)) {
            if (looksLikeDeclaration()) {
                fs->init = parseVarDeclStmt();
            } else {
                auto* initExpr = context_.create<ExprStmt>();
                initExpr->location = current().location;
                initExpr->expr = parseExpression();
                if (initExpr->expr == nullptr || !expect(TokenKind::Semicolon, ";")) {
                    return nullptr;
                }
                fs->init = initExpr;
            }
            if (fs->init == nullptr) {
                return nullptr;
            }
        }
        if (!check(TokenKind::Semicolon)) {
            fs->condition = parseExpression();
            if (fs->condition == nullptr) {
                return nullptr;
            }
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        if (!check(TokenKind::RParen)) {
            fs->increment = parseExpression();
            if (fs->increment == nullptr) {
                return nullptr;
            }
        }
        if (!expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        fs->body = parseStatement();
        if (fs->body == nullptr) {
            return nullptr;
        }
        return fs;
    }

    if (match(TokenKind::KwGoto)) {
        auto* gs = context_.create<GotoStmt>();
        gs->location = current().location;
        if (!check(TokenKind::Identifier)) {
            reportError(DiagnosticId::ExpectedToken, current().location, "label");
            return nullptr;
        }
        gs->targetLabel = advance().lexeme;
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return gs;
    }

    if (match(TokenKind::KwBreak)) {
        auto* bs = context_.create<BreakStmt>();
        bs->location = current().location;
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return bs;
    }

    if (match(TokenKind::KwContinue)) {
        auto* cs = context_.create<ContinueStmt>();
        cs->location = current().location;
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return cs;
    }

    if (check(TokenKind::KwAsm)) {
        return parseAsmStmt();
    }

    auto* exprStmt = context_.create<ExprStmt>();
    exprStmt->location = current().location;
    exprStmt->expr = parseExpression();
    if (exprStmt->expr == nullptr) {
        return nullptr;
    }
    if (!expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return exprStmt;
}

Stmt* Parser::parseVarDeclStmt()
{
    auto* decl = context_.create<VarDeclStmt>();
    decl->location = current().location;

    while (check(TokenKind::KwStatic) || check(TokenKind::KwConstexpr)) {
        if (match(TokenKind::KwStatic)) {
            decl->isStatic = true;
        } else if (match(TokenKind::KwConstexpr)) {
            decl->isConstexpr = true;
        }
    }

    if (!parseType(decl->richType)) {
        return nullptr;
    }
    decl->type = decl->richType.toTypeKind();

    if (!check(TokenKind::Identifier)) {
        reportError(DiagnosticId::ExpectedToken, current().location, "variable identifier");
        return nullptr;
    }
    decl->name = advance().lexeme;

    if (match(TokenKind::LBracket)) {
        if (!check(TokenKind::RBracket)) {
            if (!check(TokenKind::IntLiteral)) {
                reportError(DiagnosticId::ExpectedExpression, current().location, "array length");
                return nullptr;
            }
            decl->richType.arrayLength = static_cast<uint64_t>(advance().intValue);
        }
        if (!expect(TokenKind::RBracket, "]")) {
            return nullptr;
        }
    }

    if (match(TokenKind::Equal)) {
        if (match(TokenKind::LBrace)) {
            while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                Expr* elem = parseExpression();
                if (elem == nullptr) {
                    return nullptr;
                }
                decl->initValues.push_back(elem);
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
            if (!expect(TokenKind::RBrace, "}")) {
                return nullptr;
            }
            if (decl->richType.arrayLength == 0 && !decl->initValues.empty()) {
                decl->richType.arrayLength = decl->initValues.size();
            }
        } else {
            decl->initializer = parseExpression();
            if (decl->initializer == nullptr) {
                return nullptr;
            }
        }
    } else if (match(TokenKind::LParen)) {
        if (!check(TokenKind::RParen)) {
            while (true) {
                Expr* arg = parseExpression();
                if (arg == nullptr) {
                    return nullptr;
                }
                decl->initValues.push_back(arg);
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
        }
        if (!expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        if (decl->initValues.size() == 1 && decl->richType.base != BaseTypeKind::Struct) {
            decl->initializer = decl->initValues[0];
            decl->initValues.clear();
        }
    } else if (match(TokenKind::LBrace)) {
        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            Expr* elem = parseExpression();
            if (elem == nullptr) {
                return nullptr;
            }
            decl->initValues.push_back(elem);
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!expect(TokenKind::RBrace, "}")) {
            return nullptr;
        }
    }

    if (!expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return decl;
}

Stmt* Parser::parseAsmStmt()
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwAsm, "asm")) {
        return nullptr;
    }
    auto* stmt = context_.create<AsmStmt>();
    stmt->location = startLoc;
    stmt->isVolatile = match(TokenKind::KwVolatile);

    if (!expect(TokenKind::LParen, "(")) {
        return nullptr;
    }
    if (!check(TokenKind::StringLiteral)) {
        reportError(DiagnosticId::InvalidInlineAsm, current().location, "assembly template");
        return nullptr;
    }
    while (check(TokenKind::StringLiteral)) {
        stmt->asmTemplate.append(advance().lexeme);
    }

    auto parseOperandList = [&](std::vector<AsmOperand>& outList) -> bool {
        if (check(TokenKind::Colon) || check(TokenKind::RParen)) {
            return true;
        }
        while (true) {
            if (!check(TokenKind::StringLiteral)) {
                reportError(DiagnosticId::InvalidInlineAsm, current().location, "operand constraint");
                return false;
            }
            AsmOperand op;
            op.constraint = advance().lexeme;
            if (!expect(TokenKind::LParen, "(")) {
                return false;
            }
            op.expr = parseExpression();
            if (op.expr == nullptr || !expect(TokenKind::RParen, ")")) {
                return false;
            }
            outList.push_back(std::move(op));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        return true;
    };

    if (match(TokenKind::Colon)) {
        if (!parseOperandList(stmt->outputs)) {
            return nullptr;
        }
        if (match(TokenKind::Colon)) {
            if (!parseOperandList(stmt->inputs)) {
                return nullptr;
            }
            if (match(TokenKind::Colon)) {
                while (check(TokenKind::StringLiteral)) {
                    stmt->clobbers.push_back(advance().lexeme);
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
            }
        }
    }

    if (!expect(TokenKind::RParen, ")") || !expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return stmt;
}

Expr* Parser::parseExpression()
{
    return parseAssignment();
}

Expr* Parser::parseAssignment()
{
    if (match(TokenKind::KwCoYield)) {
        const SourceLocation loc = current().location;
        Expr* val = parseAssignment();
        if (val == nullptr) {
            return nullptr;
        }
        auto* cy = context_.create<CoYieldExpr>();
        cy->location = loc;
        cy->value = val;
        return cy;
    }

    if (match(TokenKind::KwThrow)) {
        auto* te = context_.create<ThrowExpr>();
        te->location = current().location;
        if (check(TokenKind::Semicolon) || check(TokenKind::RParen) || check(TokenKind::Colon)) {
            te->isRethrow = true;
        } else {
            te->value = parseAssignment();
            if (te->value == nullptr) {
                return nullptr;
            }
        }
        return te;
    }

    Expr* lhs = parseTernary();
    if (lhs == nullptr) {
        return nullptr;
    }

    BinaryOp assignOp = BinaryOp::Assign;
    if (tokenToAssignOp(current().kind, assignOp)) {
        const SourceLocation loc = advance().location;
        Expr* rhs = parseAssignment();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* assign = context_.create<BinaryExpr>();
        assign->location = loc;
        assign->op = assignOp;
        assign->lhs = lhs;
        assign->rhs = rhs;
        return assign;
    }
    return lhs;
}

Expr* Parser::parseTernary()
{
    Expr* cond = parseLogicalOr();
    if (cond == nullptr) {
        return nullptr;
    }
    if (match(TokenKind::Question)) {
        const SourceLocation loc = current().location;
        Expr* thenExpr = parseExpression();
        if (thenExpr == nullptr || !expect(TokenKind::Colon, ":")) {
            return nullptr;
        }
        Expr* elseExpr = parseTernary();
        if (elseExpr == nullptr) {
            return nullptr;
        }
        auto* tern = context_.create<TernaryExpr>();
        tern->location = loc;
        tern->condition = cond;
        tern->thenExpr = thenExpr;
        tern->elseExpr = elseExpr;
        return tern;
    }
    return cond;
}

Expr* Parser::parseLogicalOr()
{
    Expr* lhs = parseLogicalAnd();
    if (lhs == nullptr) {
        return nullptr;
    }
    while (match(TokenKind::PipePipe)) {
        const SourceLocation loc = current().location;
        Expr* rhs = parseLogicalAnd();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = loc;
        expr->op = BinaryOp::LogicalOr;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseLogicalAnd()
{
    Expr* lhs = parseBitOr();
    if (lhs == nullptr) {
        return nullptr;
    }
    while (match(TokenKind::AmpAmp)) {
        const SourceLocation loc = current().location;
        Expr* rhs = parseBitOr();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = loc;
        expr->op = BinaryOp::LogicalAnd;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseBitOr()
{
    Expr* lhs = parseBitXor();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (match(TokenKind::Pipe)) {
        Expr* rhs = parseBitXor();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = lhs->location;
        expr->op = BinaryOp::BitOr;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseBitXor()
{
    Expr* lhs = parseBitAnd();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (match(TokenKind::Caret)) {
        Expr* rhs = parseBitAnd();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = lhs->location;
        expr->op = BinaryOp::BitXor;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseBitAnd()
{
    Expr* lhs = parseEquality();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (match(TokenKind::Amp)) {
        Expr* rhs = parseEquality();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = lhs->location;
        expr->op = BinaryOp::BitAnd;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseEquality()
{
    Expr* lhs = parseRelational();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(TokenKind::EqualEqual) || check(TokenKind::BangEqual)) {
        const Token opTok = advance();
        Expr* rhs = parseRelational();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op = (opTok.kind == TokenKind::EqualEqual) ? BinaryOp::Eq : BinaryOp::Ne;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseRelational()
{
    Expr* lhs = parseShift();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(TokenKind::Less) || check(TokenKind::LessEqual) || check(TokenKind::Greater) || check(TokenKind::GreaterEqual)) {
        const Token opTok = advance();
        Expr* rhs = parseShift();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        if (opTok.kind == TokenKind::Less) {
            expr->op = BinaryOp::Lt;
        } else if (opTok.kind == TokenKind::LessEqual) {
            expr->op = BinaryOp::Le;
        } else if (opTok.kind == TokenKind::Greater) {
            expr->op = BinaryOp::Gt;
        } else {
            expr->op = BinaryOp::Ge;
        }
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseShift()
{
    Expr* lhs = parseAdditive();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(TokenKind::ShiftLeft) || check(TokenKind::ShiftRight)) {
        const Token opTok = advance();
        Expr* rhs = parseAdditive();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op = (opTok.kind == TokenKind::ShiftLeft) ? BinaryOp::Shl : BinaryOp::Shr;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseAdditive()
{
    Expr* lhs = parseMultiplicative();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(TokenKind::Plus) || check(TokenKind::Minus)) {
        const Token opTok = advance();
        Expr* rhs = parseMultiplicative();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op = (opTok.kind == TokenKind::Plus) ? BinaryOp::Add : BinaryOp::Sub;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseMultiplicative()
{
    Expr* lhs = parseUnary();
    if (lhs == nullptr) {
        return nullptr;
    }

    // [ISO/IEC 14882:2024 §7.6.5] Multiplicative operators bind tighter than additive operators.
    while (check(TokenKind::Star) || check(TokenKind::Slash) || check(TokenKind::Percent)) {
        const Token opTok = advance();
        Expr* rhs = parseUnary();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        if (opTok.kind == TokenKind::Star) {
            expr->op = BinaryOp::Mul;
        } else if (opTok.kind == TokenKind::Slash) {
            expr->op = BinaryOp::Div;
        } else {
            expr->op = BinaryOp::Mod;
        }
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseUnary()
{
    if (check(TokenKind::PlusPlus) || check(TokenKind::MinusMinus)) {
        const Token opTok = advance();
        Expr* operand = parseUnary();
        if (operand == nullptr) {
            return nullptr;
        }
        auto* inc = context_.create<IncDecExpr>();
        inc->location = opTok.location;
        inc->isIncrement = (opTok.kind == TokenKind::PlusPlus);
        inc->isPrefix = true;
        inc->operand = operand;
        return inc;
    }

    if (match(TokenKind::KwCoAwait)) {
        const SourceLocation loc = current().location;
        Expr* op = parseUnary();
        if (op == nullptr) {
            return nullptr;
        }
        auto* ca = context_.create<CoAwaitExpr>();
        ca->location = loc;
        ca->operand = op;
        return ca;
    }

    if (match(TokenKind::KwNew)) {
        auto* ne = context_.create<NewExpr>();
        ne->location = current().location;
        if (!parseType(ne->allocType)) {
            return nullptr;
        }
        if (match(TokenKind::LBracket)) {
            ne->isArray = true;
            ne->arrayCount = parseExpression();
            if (ne->arrayCount == nullptr || !expect(TokenKind::RBracket, "]")) {
                return nullptr;
            }
        } else if (match(TokenKind::LParen)) {
            if (!check(TokenKind::RParen)) {
                while (true) {
                    Expr* arg = parseExpression();
                    if (arg == nullptr) {
                        return nullptr;
                    }
                    if (match(TokenKind::Ellipsis)) {
                        auto* pack = context_.create<PackExpansionExpr>();
                        pack->location = arg->location;
                        pack->pattern = arg;
                        arg = pack;
                    }
                    ne->args.push_back(arg);
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
            }
            if (!expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
        }
        return ne;
    }

    if (match(TokenKind::KwDelete)) {
        auto* de = context_.create<DeleteExpr>();
        de->location = current().location;
        if (match(TokenKind::LBracket)) {
            if (!expect(TokenKind::RBracket, "]")) {
                return nullptr;
            }
            de->isArray = true;
        }
        de->operand = parseUnary();
        if (de->operand == nullptr) {
            return nullptr;
        }
        return de;
    }

    if (check(TokenKind::Minus) || check(TokenKind::Tilde) || check(TokenKind::Bang)
        || check(TokenKind::Amp) || check(TokenKind::Star)) {
        const Token opTok = advance();
        Expr* operand = parseUnary();
        if (operand == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<UnaryExpr>();
        expr->location = opTok.location;
        if (opTok.kind == TokenKind::Minus) {
            expr->op = UnaryOp::Negate;
        } else if (opTok.kind == TokenKind::Tilde) {
            expr->op = UnaryOp::BitNot;
        } else if (opTok.kind == TokenKind::Bang) {
            expr->op = UnaryOp::LogicalNot;
        } else if (opTok.kind == TokenKind::Amp) {
            expr->op = UnaryOp::AddressOf;
        } else {
            expr->op = UnaryOp::Deref;
        }
        expr->operand = operand;
        return expr;
    }

    if (check(TokenKind::KwStaticCast) || check(TokenKind::KwReinterpretCast)
        || check(TokenKind::KwConstCast) || check(TokenKind::KwDynamicCast)) {
        const Token castTok = advance();
        if (!expect(TokenKind::Less, "<")) {
            return nullptr;
        }
        Type targetType;
        if (!parseType(targetType)) {
            return nullptr;
        }
        if (!expect(TokenKind::Greater, ">") || !expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        Expr* inner = parseExpression();
        if (inner == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        if (castTok.kind == TokenKind::KwDynamicCast) {
            auto* dcast = context_.create<DynamicCastExpr>();
            dcast->location = castTok.location;
            dcast->targetType = targetType;
            dcast->expr = inner;
            return dcast;
        }
        auto* castExpr = context_.create<CastExpr>();
        castExpr->location = castTok.location;
        castExpr->kind = (castTok.kind == TokenKind::KwStaticCast)
            ? CastKind::Static
            : (castTok.kind == TokenKind::KwReinterpretCast ? CastKind::Reinterpret : CastKind::Const);
        castExpr->targetType = targetType;
        castExpr->expr = inner;
        return castExpr;
    }

    if (match(TokenKind::KwTypeid)) {
        const SourceLocation loc = current().location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* tid = context_.create<TypeidExpr>();
        tid->location = loc;
        const size_t saved = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        Type queryType;
        if (parseType(queryType) && match(TokenKind::RParen)) {
            silentProbe_ = oldProbe;
            tid->isType = true;
            tid->queryType = queryType;
            return tid;
        }
        silentProbe_ = oldProbe;
        cursor_ = saved;
        tid->isType = false;
        tid->queryExpr = parseExpression();
        if (tid->queryExpr == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return tid;
    }

    if (check(TokenKind::KwRequires)) {
        return parseRequiresExpr();
    }

    if (match(TokenKind::KwSizeof)) {
        const SourceLocation loc = current().location;
        if (match(TokenKind::Ellipsis)) {
            // [ISO/IEC 14882:2024 §7.6.2.5] Parse sizeof...(Pack) pack-size query.
            if (!expect(TokenKind::LParen, "(")) {
                return nullptr;
            }
            if (!check(TokenKind::Identifier)) {
                reportError(DiagnosticId::ExpectedToken, current().location, "parameter pack name");
                return nullptr;
            }
            const std::string packName = advance().lexeme;
            if (!expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            auto* sz = context_.create<SizeofExpr>();
            sz->location = loc;
            sz->isType = false;
            sz->isPackSize = true;
            sz->packName = packName;
            return sz;
        }
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* sz = context_.create<SizeofExpr>();
        sz->location = loc;
        const size_t saved = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        Type queryType;
        if ((isBuiltinTypeToken(current().kind)
                || (check(TokenKind::Identifier)
                    && (std::find(knownTypeNames_.begin(), knownTypeNames_.end(), current().lexeme) != knownTypeNames_.end()
                        || peekToken(1).kind == TokenKind::ColonColon)))
            && parseType(queryType) && match(TokenKind::RParen)) {
            silentProbe_ = oldProbe;
            sz->isType = true;
            sz->queryType = queryType;
            return sz;
        }
        silentProbe_ = oldProbe;
        cursor_ = saved;
        sz->isType = false;
        sz->queryExpr = parseExpression();
        if (sz->queryExpr == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return sz;
    }

    if (match(TokenKind::KwAlignof)) {
        const SourceLocation loc = current().location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* al = context_.create<AlignofExpr>();
        al->location = loc;
        if (!parseType(al->queryType) || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return al;
    }

    // C-style cast (Type)unary_expr when parenthesized content is a type followed by ')'.
    if (check(TokenKind::LParen)) {
        const size_t saved = cursor_;
        advance(); // '('
        const bool maybeType = isBuiltinTypeToken(current().kind)
            || (check(TokenKind::Identifier)
                && (std::find(knownTypeNames_.begin(), knownTypeNames_.end(), current().lexeme) != knownTypeNames_.end()
                    || peekToken(1).kind == TokenKind::ColonColon));
        if (maybeType) {
            const bool oldProbe = silentProbe_;
            silentProbe_ = true;
            Type targetType;
            const bool matchedCast = parseType(targetType) && match(TokenKind::RParen);
            silentProbe_ = oldProbe;
            if (matchedCast) {
                Expr* inner = parseUnary();
                if (inner != nullptr) {
                    auto* castExpr = context_.create<CastExpr>();
                    castExpr->location = tokens_[saved].location;
                    castExpr->kind = CastKind::CStyle;
                    castExpr->targetType = targetType;
                    castExpr->expr = inner;
                    return castExpr;
                }
            }
        }
        cursor_ = saved;
    }

    return parsePostfix();
}

Expr* Parser::parsePostfix()
{
    Expr* expr = parsePrimary();
    if (expr == nullptr) {
        return nullptr;
    }

    while (true) {
        if (match(TokenKind::LParen)) {
            auto* call = context_.create<CallExpr>();
            call->location = expr->location;
            call->calleeExpr = expr;
            if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
                call->callee = ref->name;
            } else if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(expr)) {
                call->callee = qref->name;
                call->templateArgs = qref->templateArgs;
                call->hasTemplateArgs = qref->hasTemplateArgs;
            } else if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
                call->callee = mem->memberName;
            }
            if (!check(TokenKind::RParen)) {
                while (true) {
                    Expr* arg = parseExpression();
                    if (arg == nullptr) {
                        return nullptr;
                    }
                    if (match(TokenKind::Ellipsis)) {
                        auto* pack = context_.create<PackExpansionExpr>();
                        pack->location = arg->location;
                        pack->pattern = arg;
                        arg = pack;
                    }
                    call->args.push_back(arg);
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
            }
            if (!expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            expr = call;
            continue;
        }

        if (match(TokenKind::LBracket)) {
            const SourceLocation loc = current().location;
            Expr* idx = parseExpression();
            if (idx == nullptr || !expect(TokenKind::RBracket, "]")) {
                return nullptr;
            }
            auto* sub = context_.create<SubscriptExpr>();
            sub->location = loc;
            sub->base = expr;
            sub->index = idx;
            expr = sub;
            continue;
        }

        if (check(TokenKind::Dot) || check(TokenKind::Arrow)) {
            const Token opTok = advance();
            if (!check(TokenKind::Identifier)) {
                reportError(DiagnosticId::ExpectedToken, current().location, "member name");
                return nullptr;
            }
            auto* mem = context_.create<MemberExpr>();
            mem->location = opTok.location;
            mem->base = expr;
            mem->isArrow = (opTok.kind == TokenKind::Arrow);
            mem->memberName = advance().lexeme;
            expr = mem;
            continue;
        }

        if (check(TokenKind::PlusPlus) || check(TokenKind::MinusMinus)) {
            const Token opTok = advance();
            auto* inc = context_.create<IncDecExpr>();
            inc->location = opTok.location;
            inc->isIncrement = (opTok.kind == TokenKind::PlusPlus);
            inc->isPrefix = false;
            inc->operand = expr;
            expr = inc;
            continue;
        }

        break;
    }
    return expr;
}

Expr* Parser::parsePrimary()
{
    if (check(TokenKind::IntLiteral)) {
        const Token tok = advance();
        auto* lit = context_.create<IntLiteralExpr>();
        lit->location = tok.location;
        lit->value = tok.intValue;
        lit->isUnsigned = tok.isUnsigned;
        const uint64_t uval = static_cast<uint64_t>(tok.intValue);
        lit->is64Bit = tok.isLong || (!tok.isUnsigned && (tok.intValue > std::numeric_limits<int32_t>::max() || tok.intValue < std::numeric_limits<int32_t>::min()))
            || (tok.isUnsigned && uval > std::numeric_limits<uint32_t>::max());
        return lit;
    }

    if (check(TokenKind::FloatLiteral)) {
        const Token tok = advance();
        auto* lit = context_.create<FloatLiteralExpr>();
        lit->location = tok.location;
        lit->value = tok.floatValue;
        lit->isFloat32 = tok.isFloat32;
        return lit;
    }

    if (check(TokenKind::CharLiteral)) {
        const Token tok = advance();
        auto* lit = context_.create<IntLiteralExpr>();
        lit->location = tok.location;
        lit->value = tok.intValue;
        lit->is64Bit = false;
        lit->isUnsigned = false;
        lit->richType.base = BaseTypeKind::Int8;
        return lit;
    }

    if (check(TokenKind::KwTrue) || check(TokenKind::KwFalse)) {
        const Token tok = advance();
        auto* lit = context_.create<BoolLiteralExpr>();
        lit->location = tok.location;
        lit->value = (tok.kind == TokenKind::KwTrue);
        return lit;
    }

    if (check(TokenKind::KwNullptr)) {
        const Token tok = advance();
        auto* lit = context_.create<NullLiteralExpr>();
        lit->location = tok.location;
        lit->richType.base = BaseTypeKind::NullPtr;
        return lit;
    }

    if (check(TokenKind::StringLiteral)) {
        const Token first = advance();
        std::string combined = first.lexeme;
        while (check(TokenKind::StringLiteral)) {
            combined.append(advance().lexeme);
        }
        auto* lit = context_.create<StringLiteralExpr>();
        lit->location = first.location;
        lit->value = std::move(combined);
        return lit;
    }

    if (check(TokenKind::KwThis)) {
        const Token tok = advance();
        auto* t = context_.create<ThisExpr>();
        t->location = tok.location;
        return t;
    }

    if (check(TokenKind::Identifier)) {
        const SourceLocation loc = current().location;
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> scopeArgs;
        std::vector<bool> scopeHasArgs;
        std::string name;
        std::vector<Type> tArgs;
        bool hasArgs = false;
        if (!parseQualifiedName(scopes, scopeArgs, name, tArgs, &hasArgs, &scopeHasArgs)) {
            return nullptr;
        }

        std::string fullName;
        for (size_t i = 0; i < scopes.size(); ++i) {
            if (i > 0) {
                fullName.append("::");
            }
            fullName.append(scopes[i]);
        }
        if (!fullName.empty()) {
            fullName.append("::");
        }
        fullName.append(name);

        const bool isTypeInit = std::find(knownTypeNames_.begin(), knownTypeNames_.end(), name) != knownTypeNames_.end()
            || std::find(knownTypeNames_.begin(), knownTypeNames_.end(), fullName) != knownTypeNames_.end();
        if (check(TokenKind::LBrace) && isTypeInit) {
            advance();
            auto* init = context_.create<InitListExpr>();
            init->location = loc;
            init->typeName = fullName;
            init->templateArgs = std::move(tArgs);
            while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                Expr* elem = parseExpression();
                if (elem == nullptr) {
                    return nullptr;
                }
                if (match(TokenKind::Ellipsis)) {
                    auto* pack = context_.create<PackExpansionExpr>();
                    pack->location = elem->location;
                    pack->pattern = elem;
                    elem = pack;
                }
                init->elements.push_back(elem);
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
            if (!expect(TokenKind::RBrace, "}")) {
                return nullptr;
            }
            return init;
        }

        if (scopes.empty() && tArgs.empty() && !hasArgs) {
            auto* ref = context_.create<DeclRefExpr>();
            ref->location = loc;
            ref->name = std::move(name);
            return ref;
        }

        auto* qref = context_.create<QualifiedRefExpr>();
        qref->location = loc;
        qref->scopes = std::move(scopes);
        qref->scopeTemplateArgs = std::move(scopeArgs);
        qref->scopeHasTemplateArgs = std::move(scopeHasArgs);
        qref->name = std::move(name);
        qref->templateArgs = std::move(tArgs);
        qref->hasTemplateArgs = hasArgs;
        return qref;
    }

    if (match(TokenKind::LParen)) {
        Expr* inner = parseExpression();
        if (inner == nullptr) {
            return nullptr;
        }
        if (!expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return inner;
    }

    if (match(TokenKind::LBracket)) {
        const SourceLocation loc = tokens_[cursor_ - 1].location;
        auto* lam = context_.create<LambdaExpr>();
        lam->location = loc;
        bool parsedDefault = false;
        if (match(TokenKind::Equal)) {
            lam->captureDefault = CaptureDefault::ByValue;
            parsedDefault = true;
        } else if (match(TokenKind::Amp) && (check(TokenKind::RBracket) || check(TokenKind::Comma))) {
            lam->captureDefault = CaptureDefault::ByRef;
            parsedDefault = true;
        }
        if (!parsedDefault || match(TokenKind::Comma)) {
            while (!check(TokenKind::RBracket) && !check(TokenKind::EndOfFile)) {
                LambdaCapture cap;
                cap.byRef = match(TokenKind::Amp);
                if (!check(TokenKind::Identifier)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "capture identifier");
                    return nullptr;
                }
                cap.name = advance().lexeme;
                lam->captures.push_back(std::move(cap));
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
        }
        if (!expect(TokenKind::RBracket, "]")) {
            return nullptr;
        }
        if (match(TokenKind::LParen)) {
            if (!parseParamList(lam->params, false)) {
                return nullptr;
            }
        }
        if (check(TokenKind::Identifier) && current().lexeme == "mutable") {
            advance();
            lam->isMutable = true;
        }
        if (match(TokenKind::Arrow)) {
            lam->hasExplicitReturnType = true;
            if (!parseType(lam->returnType)) {
                return nullptr;
            }
        }
        lam->body = parseCompoundStmt();
        if (lam->body == nullptr) {
            return nullptr;
        }
        return lam;
    }

    if (match(TokenKind::LBrace)) {
        auto* init = context_.create<InitListExpr>();
        init->location = current().location;
        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            Expr* elem = parseExpression();
            if (elem == nullptr) {
                return nullptr;
            }
            init->elements.push_back(elem);
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!expect(TokenKind::RBrace, "}")) {
            return nullptr;
        }
        return init;
    }

    reportError(DiagnosticId::ExpectedExpression, current().location, current().lexeme);
    return nullptr;
}

Expr* Parser::parseRequiresExpr()
{
    const SourceLocation loc = current().location;
    if (!expect(TokenKind::KwRequires, "requires")) {
        return nullptr;
    }
    auto* req = context_.create<RequiresExpr>();
    req->location = loc;

    if (match(TokenKind::LParen)) {
        if (!parseParamList(req->params, false)) {
            return nullptr;
        }
    }
    if (!expect(TokenKind::LBrace, "{")) {
        return nullptr;
    }
    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        RequiresRequirement item;
        if (match(TokenKind::LBrace)) {
            item.expr = parseExpression();
            if (item.expr == nullptr || !expect(TokenKind::RBrace, "}")) {
                return nullptr;
            }
            if (match(TokenKind::Arrow)) {
                item.hasReturnConstraint = true;
                std::vector<std::string> scopes;
                std::vector<std::vector<Type>> sArgs;
                std::string cname;
                std::vector<Type> cArgs;
                if (!parseQualifiedName(scopes, sArgs, cname, cArgs)) {
                    return nullptr;
                }
                std::string full;
                for (const std::string& s : scopes) {
                    full.append(s);
                    full.append("::");
                }
                full.append(cname);
                item.returnConceptName = full;
            }
            if (!expect(TokenKind::Semicolon, ";")) {
                return nullptr;
            }
        } else {
            item.expr = parseExpression();
            if (item.expr == nullptr || !expect(TokenKind::Semicolon, ";")) {
                return nullptr;
            }
        }
        req->requirements.push_back(std::move(item));
    }
    if (!expect(TokenKind::RBrace, "}")) {
        return nullptr;
    }
    return req;
}

bool Parser::parseOperatorName(std::string& outName)
{
    advance();
    if (match(TokenKind::LBracket)) {
        if (!expect(TokenKind::RBracket, "]")) {
            return false;
        }
        outName = "operator[]";
        return true;
    }
    if (match(TokenKind::LParen)) {
        if (!expect(TokenKind::RParen, ")")) {
            return false;
        }
        outName = "operator()";
        return true;
    }
    if (match(TokenKind::Arrow)) {
        outName = "operator->";
        return true;
    }
    if (match(TokenKind::PlusPlus)) {
        outName = "operator++";
        return true;
    }
    if (match(TokenKind::MinusMinus)) {
        outName = "operator--";
        return true;
    }
    if (match(TokenKind::PlusEqual)) {
        outName = "operator+=";
        return true;
    }
    if (match(TokenKind::MinusEqual)) {
        outName = "operator-=";
        return true;
    }
    if (match(TokenKind::StarEqual)) {
        outName = "operator*=";
        return true;
    }
    if (match(TokenKind::SlashEqual)) {
        outName = "operator/=";
        return true;
    }
    if (match(TokenKind::PercentEqual)) {
        outName = "operator%=";
        return true;
    }
    if (match(TokenKind::EqualEqual)) {
        outName = "operator==";
        return true;
    }
    if (match(TokenKind::Equal)) {
        outName = "operator=";
        return true;
    }
    if (match(TokenKind::BangEqual)) {
        outName = "operator!=";
        return true;
    }
    if (match(TokenKind::Bang)) {
        outName = "operator!";
        return true;
    }
    if (match(TokenKind::LessEqual)) {
        outName = "operator<=";
        return true;
    }
    if (match(TokenKind::Less)) {
        outName = "operator<";
        return true;
    }
    if (match(TokenKind::GreaterEqual)) {
        outName = "operator>=";
        return true;
    }
    if (match(TokenKind::Greater)) {
        outName = "operator>";
        return true;
    }
    if (match(TokenKind::Plus)) {
        outName = "operator+";
        return true;
    }
    if (match(TokenKind::Minus)) {
        outName = "operator-";
        return true;
    }
    if (match(TokenKind::Star)) {
        outName = "operator*";
        return true;
    }
    if (match(TokenKind::Slash)) {
        outName = "operator/";
        return true;
    }
    if (match(TokenKind::Percent)) {
        outName = "operator%";
        return true;
    }
    reportError(DiagnosticId::ExpectedToken, current().location, "operator symbol");
    return false;
}

std::string Parser::qualifyName(const std::string& unqualified) const
{
    if (namespaceStack_.empty()) {
        return unqualified;
    }
    std::string out;
    for (const std::string& ns : namespaceStack_) {
        out.append(ns);
        out.append("::");
    }
    out.append(unqualified);
    return out;
}

void Parser::reportError(DiagnosticId id, SourceLocation loc, std::string_view detail)
{
    if (!silentProbe_) {
        diagnostics_.emitError(id, loc, detail);
    }
}

const Token& Parser::current() const
{
    if (cursor_ < tokens_.size()) {
        return tokens_[cursor_];
    }
    return tokens_.back();
}

const Token& Parser::peekToken(size_t offset) const
{
    if ((cursor_ + offset) < tokens_.size()) {
        return tokens_[cursor_ + offset];
    }
    return tokens_.back();
}

bool Parser::check(TokenKind kind) const
{
    return current().kind == kind;
}

bool Parser::match(TokenKind kind)
{
    if (!check(kind)) {
        return false;
    }
    advance();
    return true;
}

bool Parser::expect(TokenKind kind, const char* detail)
{
    if (match(kind)) {
        return true;
    }
    reportError(DiagnosticId::ExpectedToken, current().location, detail);
    return false;
}

const Token& Parser::advance()
{
    const Token& tok = current();
    if (cursor_ + 1 < tokens_.size()) {
        ++cursor_;
    }
    return tok;
}

} // namespace compiler
