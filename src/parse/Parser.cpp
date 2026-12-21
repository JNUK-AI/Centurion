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
        case TokenKind::KwChar8:
        case TokenKind::KwChar16:
        case TokenKind::KwChar32:
        case TokenKind::KwWchar:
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
        case TokenKind::KwUnion:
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
    knownTypeNames_.emplace_back("__builtin_va_list");
    knownTypeNames_.emplace_back("__underlying_type");
}

TranslationUnit* Parser::parseTranslationUnit()
{
    pendingTemplates_.clear();
    pendingStructs_.clear();
    pendingFunctions_.clear();
    parsingExport_ = false;
    insideAnonNamespace_ = false;
    anonRecordCounter_ = 0;
    auto* tu = context_.create<TranslationUnit>();
    tu->typeSystem = &context_.types();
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
        for (FunctionDecl* extFn : pendingFunctions_) {
            tu->functions.push_back(extFn);
        }
        pendingFunctions_.clear();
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
    bool isWeak = false;
    bool isNoReturn = false;
    bool isNoDiscard = false;
    bool isDeprecated = false;
    parseAttributes(ignoredPacked, nullptr, &isWeak, &isNoReturn, &isNoDiscard, &isDeprecated);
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

    auto parseHeaderUnitImport = [&](bool isExported, SourceLocation impLoc) -> bool {
        std::string hdr;
        if (check(TokenKind::StringLiteral)) {
            hdr = advance().lexeme;
            if (hdr.size() >= 2u && hdr.front() == '"' && hdr.back() == '"') {
                hdr = hdr.substr(1u, hdr.size() - 2u);
            }
        } else if (match(TokenKind::Less)) {
            while (!check(TokenKind::Greater) && !check(TokenKind::Semicolon) && !check(TokenKind::EndOfFile)) {
                hdr.append(advance().lexeme);
            }
            if (!expect(TokenKind::Greater, ">")) {
                return false;
            }
        }
        if (hdr.empty() || !expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        auto* imp = context_.create<ImportDecl>();
        imp->location = impLoc;
        imp->moduleName = hdr;
        imp->headerName = hdr;
        imp->isExported = isExported;
        imp->isHeaderUnit = true;
        tu->imports.push_back(imp);
        return true;
    };

    auto parsePartitionImport = [&](bool isExported, SourceLocation impLoc) -> bool {
        advance(); // consume ':'
        if (!check(TokenKind::Identifier)) {
            reportError(DiagnosticId::ExpectedToken, current().location, "partition name");
            return false;
        }
        const std::string partName = advance().lexeme;
        if (!expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        std::string fullName = ":" + partName;
        if (tu->moduleDecl != nullptr && !tu->moduleDecl->moduleName.empty()) {
            const size_t colonPos = tu->moduleDecl->moduleName.find(':');
            const std::string primary = (colonPos == std::string::npos)
                ? tu->moduleDecl->moduleName
                : tu->moduleDecl->moduleName.substr(0u, colonPos);
            fullName = primary + ":" + partName;
        }
        auto* imp = context_.create<ImportDecl>();
        imp->location = impLoc;
        imp->moduleName = fullName;
        imp->isExported = isExported;
        imp->isPartition = true;
        tu->imports.push_back(imp);
        return true;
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
            const size_t colonPos = mName.find(':');
            md->isPartition = (colonPos != std::string::npos);
            if (md->isPartition) {
                md->partitionName = mName.substr(colonPos + 1u);
            }
            tu->moduleDecl = md;
            return true;
        }
        if (check(TokenKind::Identifier) && current().lexeme == "import") {
            if (peekToken(1).kind == TokenKind::Colon) {
                advance();
                return parsePartitionImport(true, expLoc);
            }
            if (peekToken(1).kind == TokenKind::StringLiteral || peekToken(1).kind == TokenKind::Less) {
                advance();
                return parseHeaderUnitImport(true, expLoc);
            }
            if (peekToken(1).kind == TokenKind::Identifier) {
                advance();
                const std::string mName = parseDottedModuleName();
                if (mName.empty() || !expect(TokenKind::Semicolon, ";")) {
                    return false;
                }
                auto* imp = context_.create<ImportDecl>();
                imp->location = expLoc;
                imp->moduleName = mName;
                imp->isExported = true;
                imp->isPartition = (mName.find(':') != std::string::npos);
                tu->imports.push_back(imp);
                return true;
            }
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

    // [ISO/IEC 14882:2024 §10.4] Global module fragment: 'module;'
    if (check(TokenKind::Identifier) && current().lexeme == "module"
        && peekToken(1).kind == TokenKind::Semicolon) {
        advance();
        advance();
        return true;
    }

    // [ISO/IEC 14882:2024 §10.4] Private module fragment: 'module :private;'
    if (check(TokenKind::Identifier) && current().lexeme == "module"
        && peekToken(1).kind == TokenKind::Colon
        && (peekToken(2).kind == TokenKind::KwPrivate
            || (peekToken(2).kind == TokenKind::Identifier && peekToken(2).lexeme == "private"))
        && peekToken(3).kind == TokenKind::Semicolon) {
        advance();
        advance();
        advance();
        advance();
        if (tu->moduleDecl != nullptr) {
            tu->moduleDecl->hasPrivateFragment = true;
        }
        parsingExport_ = false;
        return true;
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
        const size_t colonPos = mName.find(':');
        md->isPartition = (colonPos != std::string::npos);
        if (md->isPartition) {
            md->partitionName = mName.substr(colonPos + 1u);
        }
        tu->moduleDecl = md;
        return true;
    }

    if (check(TokenKind::Identifier) && current().lexeme == "import") {
        const SourceLocation impLoc = current().location;
        if (peekToken(1).kind == TokenKind::Colon) {
            advance();
            return parsePartitionImport(parsingExport_, impLoc);
        }
        if (peekToken(1).kind == TokenKind::StringLiteral || peekToken(1).kind == TokenKind::Less) {
            advance();
            return parseHeaderUnitImport(parsingExport_, impLoc);
        }
        if (peekToken(1).kind == TokenKind::Identifier
            && (peekToken(2).kind == TokenKind::Semicolon || peekToken(2).kind == TokenKind::Dot
                || peekToken(2).kind == TokenKind::Colon)) {
            advance();
            const std::string mName = parseDottedModuleName();
            if (mName.empty() || !expect(TokenKind::Semicolon, ";")) {
                return false;
            }
            auto* imp = context_.create<ImportDecl>();
            imp->location = impLoc;
            imp->moduleName = mName;
            imp->isExported = parsingExport_;
            imp->isPartition = (mName.find(':') != std::string::npos);
            tu->imports.push_back(imp);
            return true;
        }
    }

    if (check(TokenKind::KwInline) && peekToken(1).kind == TokenKind::KwNamespace) {
        advance();
        return parseNamespaceDecl(tu, true);
    }

    while (check(TokenKind::Identifier) && current().lexeme == "__extension__") {
        advance();
    }

    if (check(TokenKind::KwNamespace)) {
        return parseNamespaceDecl(tu, false);
    }

    if (check(TokenKind::KwTemplate)) {
        return parseTemplateDecl(tu);
    }

    // [ISO/IEC 14882:2024 §13.7.2.3] Non-template explicit deduction guide: [explicit] Name(Params) -> TargetType;
    if ((check(TokenKind::KwExplicit) && peekToken(1).kind == TokenKind::Identifier && peekToken(2).kind == TokenKind::LParen)
        || (check(TokenKind::Identifier) && peekToken(1).kind == TokenKind::LParen
            && std::find(knownTypeNames_.begin(), knownTypeNames_.end(), current().lexeme) != knownTypeNames_.end())) {
        const size_t savedGuide = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        const bool isGuideExplicit = match(TokenKind::KwExplicit);
        const SourceLocation guideLoc = current().location;
        const std::string guideName = check(TokenKind::Identifier) ? advance().lexeme : "";
        std::vector<ParamDecl> guideParams;
        Type guideTarget;
        if (!guideName.empty() && match(TokenKind::LParen) && parseParamList(guideParams, false, true)
            && match(TokenKind::Arrow) && parseTypeId(guideTarget) && match(TokenKind::Semicolon)) {
            silentProbe_ = oldProbe;
            auto* dg = context_.create<DeductionGuideDecl>();
            dg->location = guideLoc;
            dg->name = guideName;
            dg->qualifiedName = qualifyName(guideName);
            dg->params = std::move(guideParams);
            dg->targetType = std::move(guideTarget);
            dg->isExplicit = isGuideExplicit;
            dg->scopeNamespaces = namespaceStack_;
            tu->deductionGuides.push_back(dg);
            return true;
        }
        silentProbe_ = oldProbe;
        cursor_ = savedGuide;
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
        TypeAliasDecl* alias = nullptr;
        UsingDecl* udecl = nullptr;
        if (!parseUsingDeclOrAlias(tu, true, &alias, &udecl)) {
            return false;
        }
        if (alias != nullptr) {
            alias->isExported = parsingExport_;
            tu->aliases.push_back(alias);
        }
        if (udecl != nullptr) {
            tu->usingDecls.push_back(udecl);
        }
        return true;
    }

    if (check(TokenKind::KwTypedef)) {
        TypeAliasDecl* alias = parseTypedefDecl(tu);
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
            // [ISO/IEC 14882:2024 §9.11/7] Single-declaration linkage-specification implies extern.
            isExtern = true;
            if (check(TokenKind::KwTemplate)) {
                return parseExplicitInstantiation(tu, true);
            }
        } else {
            isExtern = true;
            if (check(TokenKind::KwTemplate)) {
                return parseExplicitInstantiation(tu, true);
            }
        }
    }

    if (check(TokenKind::KwEnum)) {
        const bool isEnumDefOrOpaque = peekToken(1).kind == TokenKind::LBrace
            || peekToken(1).kind == TokenKind::KwClass
            || peekToken(1).kind == TokenKind::KwStruct
            || (peekToken(1).kind == TokenKind::Identifier
                && (peekToken(2).kind == TokenKind::LBrace
                    || peekToken(2).kind == TokenKind::Colon
                    || peekToken(2).kind == TokenKind::Semicolon));
        if (isEnumDefOrOpaque) {
            EnumDecl* ed = parseEnumDecl();
            if (ed == nullptr) {
                return false;
            }
            tu->enums.push_back(ed);
            return true;
        }
    }

    uint64_t leadingAlign = 0;
    Expr* leadingAlignExpr = nullptr;
    if (check(TokenKind::KwAlignas)) {
        if (!parseAlignas(leadingAlign, &leadingAlignExpr)) {
            return false;
        }
    }

    if (check(TokenKind::KwStruct) || check(TokenKind::KwClass) || check(TokenKind::KwUnion)) {
        // Distinguish "struct/union Foo { ... };" or "struct Foo;" from "struct Foo func(...)".
        const bool isClass = check(TokenKind::KwClass);
        const bool isUnion = check(TokenKind::KwUnion);
        const size_t saved = cursor_;
        advance();
        bool dummyPacked = false;
        parseAttributes(dummyPacked);
        uint64_t dummyAlign = 0;
        if (check(TokenKind::KwAlignas) && !parseAlignas(dummyAlign)) {
            return false;
        }
        if (check(TokenKind::LBrace)
            || (check(TokenKind::Identifier)
                && (peekToken(1).kind == TokenKind::LBrace || peekToken(1).kind == TokenKind::Semicolon
                    || peekToken(1).kind == TokenKind::Colon || peekToken(1).kind == TokenKind::KwFinal
                    || peekToken(1).kind == TokenKind::KwAlignas))) {
            cursor_ = saved;
            StructDecl* sd = parseStructDecl(isClass, isUnion);
            if (sd == nullptr) {
                return false;
            }
            if (leadingAlign > sd->alignAsBytes) {
                sd->alignAsBytes = leadingAlign;
            }
            if (leadingAlignExpr != nullptr && sd->alignAsExpr == nullptr) {
                sd->alignAsExpr = leadingAlignExpr;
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
    bool isConstinit = false;
    bool isThreadLocal = false;
    while (check(TokenKind::KwStatic) || check(TokenKind::KwInline) || check(TokenKind::KwExtern)
        || check(TokenKind::KwConstexpr) || check(TokenKind::KwConsteval) || check(TokenKind::KwConstinit)
        || check(TokenKind::KwThreadLocal) || check(TokenKind::KwAlignas) || check(TokenKind::KwAttribute)
        || (check(TokenKind::LBracket) && peekToken(1).kind == TokenKind::LBracket)) {
        if (match(TokenKind::KwStatic)) {
            isStatic = true;
        } else if (match(TokenKind::KwInline)) {
            isInline = true;
        } else if (match(TokenKind::KwExtern)) {
            isExtern = true;
            if (check(TokenKind::KwTemplate)) {
                return parseExplicitInstantiation(tu, true);
            }
        } else if (match(TokenKind::KwConstexpr)) {
            isConstexpr = true;
        } else if (match(TokenKind::KwConsteval)) {
            isConsteval = true;
        } else if (match(TokenKind::KwConstinit)) {
            isConstinit = true;
        } else if (match(TokenKind::KwThreadLocal)) {
            isThreadLocal = true;
        } else if (check(TokenKind::KwAttribute)
            || (check(TokenKind::LBracket) && peekToken(1).kind == TokenKind::LBracket)) {
            bool ignoredPacked = false;
            parseAttributes(ignoredPacked, nullptr, &isWeak, &isNoReturn);
        } else if (!parseAlignas(leadingAlign)) {
            return false;
        }
    }

    // Out-of-line constructor or destructor definition: [Ns::]*ClassName::[~]ClassName(...)
    if (check(TokenKind::Identifier) && peekToken(1).kind == TokenKind::ColonColon) {
        const size_t savedCtor = cursor_;
        std::vector<std::string> parts;
        bool isDtor = false;
        while (check(TokenKind::Identifier)) {
            parts.push_back(advance().lexeme);
            if (!match(TokenKind::ColonColon)) {
                break;
            }
            if (match(TokenKind::Tilde)) {
                isDtor = true;
                if (check(TokenKind::Identifier)) {
                    parts.push_back(advance().lexeme);
                }
                break;
            }
        }
        if (parts.size() >= 2 && parts.back() == parts[parts.size() - 2] && match(TokenKind::LParen)) {
            std::string clsPart;
            for (size_t i = 0; i + 1 < parts.size(); ++i) {
                if (i > 0) {
                    clsPart.append("::");
                }
                clsPart.append(parts[i]);
            }
            const std::string qCls = qualifyName(clsPart);
            StructDecl* owner = nullptr;
            for (StructDecl* cand : tu->structs) {
                if (cand == nullptr) {
                    continue;
                }
                if (cand->qualifiedName == qCls || cand->qualifiedName == clsPart || cand->name == clsPart
                    || (cand->qualifiedName.size() > clsPart.size() + 2
                        && cand->qualifiedName.compare(cand->qualifiedName.size() - clsPart.size() - 2, clsPart.size() + 2, "::" + clsPart) == 0)) {
                    owner = cand;
                    break;
                }
            }
            auto* fn = context_.create<FunctionDecl>();
            fn->location = tokens_[savedCtor].location;
            fn->isConstructor = !isDtor;
            fn->isDestructor = isDtor;
            fn->isMemberMethod = true;
            fn->isInline = isInline;
            fn->isConstexpr = isConstexpr;
            fn->name = isDtor ? "__dtor" : "__ctor";
            fn->ownerStruct = owner != nullptr ? owner->qualifiedName : qCls;
            fn->qualifiedName = fn->ownerStruct + "::" + fn->name;
            fn->returnRichType = Type::fromTypeKind(TypeKind::Void);
            fn->returnType = TypeKind::Void;
            fn->scopeNamespaces = namespaceStack_;
            if (!parseParamList(fn->params, false, true, &fn->isVariadic)) {
                return false;
            }
            if (check(TokenKind::KwNoexcept) && !parseNoexceptSpecifier(fn->isNoexcept, &fn->noexceptExpr)) {
                return false;
            }
            if (!isDtor && match(TokenKind::Colon)) {
                while (true) {
                    if (!check(TokenKind::Identifier)) {
                        break;
                    }
                    MemberInit init;
                    init.memberName = advance().lexeme;
                    // [ISO/IEC 14882:2024 §11.9.3] Allow qualified and template-id base-class names in mem-initializer-id.
                    auto consumeTemplateArgs = [&]() -> bool {
                        if (!check(TokenKind::Less)) {
                            return true;
                        }
                        int depth = 0;
                        while (!check(TokenKind::EndOfFile)) {
                            const Token tok = advance();
                            init.memberName.append(tok.lexeme);
                            if (tok.kind == TokenKind::Less) {
                                ++depth;
                            } else if (tok.kind == TokenKind::Greater) {
                                if (--depth <= 0) {
                                    return true;
                                }
                            } else if (tok.kind == TokenKind::ShiftRight) {
                                depth -= 2;
                                if (depth <= 0) {
                                    return true;
                                }
                            }
                        }
                        return false;
                    };
                    if (!consumeTemplateArgs()) {
                        return false;
                    }
                    while (match(TokenKind::ColonColon)) {
                        if (!check(TokenKind::Identifier)) {
                            return false;
                        }
                        init.memberName.append("::");
                        init.memberName.append(advance().lexeme);
                        if (!consumeTemplateArgs()) {
                            return false;
                        }
                    }
                    if (match(TokenKind::LParen)) {
                        if (!check(TokenKind::RParen)) {
                            while (true) {
                                Expr* arg = parseExpression();
                                if (arg == nullptr) {
                                    return false;
                                }
                                if (match(TokenKind::Ellipsis)) {
                                    init.isPackExpansion = true;
                                }
                                init.args.push_back(arg);
                                if (!match(TokenKind::Comma)) {
                                    break;
                                }
                            }
                        }
                        if (!expect(TokenKind::RParen, ")")) {
                            return false;
                        }
                    } else if (match(TokenKind::LBrace)) {
                        if (!check(TokenKind::RBrace)) {
                            while (true) {
                                Expr* arg = parseExpression();
                                if (arg == nullptr) {
                                    return false;
                                }
                                if (match(TokenKind::Ellipsis)) {
                                    init.isPackExpansion = true;
                                }
                                init.args.push_back(arg);
                                if (!match(TokenKind::Comma)) {
                                    break;
                                }
                            }
                        }
                        if (!expect(TokenKind::RBrace, "}")) {
                            return false;
                        }
                    }
                    fn->memberInits.push_back(std::move(init));
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
            }
            if (!parseFunctionBodyOrEnding(fn, false, false)) {
                return false;
            }
            if (owner != nullptr) {
                for (FunctionDecl* existing : owner->methods) {
                    if (existing != nullptr && existing->isConstructor == fn->isConstructor
                        && existing->isDestructor == fn->isDestructor
                        && existing->params.size() == fn->params.size()) {
                        existing->body = fn->body;
                        existing->memberInits = std::move(fn->memberInits);
                        existing->params = std::move(fn->params);
                        existing->isDeclarationOnly = false;
                        existing->isNoexcept = existing->isNoexcept || fn->isNoexcept;
                        existing->isInline = existing->isInline || fn->isInline;
                        existing->location = fn->location;
                        return true;
                    }
                }
                owner->methods.push_back(fn);
                return true;
            }
            tu->functions.push_back(fn);
            return true;
        }
        cursor_ = savedCtor;
    }

    const size_t prevGlobals = tu->globals.size();
    const size_t prevFuncs = tu->functions.size();
    if (!parseFunctionOrGlobal(tu, linkage, isStatic, isInline, isConstexpr, isExtern, isConsteval)) {
        return false;
    }
    if (tu->globals.size() > prevGlobals) {
        GlobalVarDecl* gv = tu->globals.back();
        gv->isConstinit = isConstinit;
        gv->isThreadLocal = isThreadLocal;
        gv->alignAsBytes = leadingAlign;
        gv->isWeak = gv->isWeak || isWeak;
        if (insideAnonNamespace_ && !gv->isExtern) {
            gv->isStatic = true;
        }
    } else if (tu->functions.size() > prevFuncs) {
        FunctionDecl* parsedFn = tu->functions.back();
        parsedFn->isWeak = parsedFn->isWeak || isWeak;
        parsedFn->isNoReturn = parsedFn->isNoReturn || isNoReturn;
        parsedFn->isNoDiscard = parsedFn->isNoDiscard || isNoDiscard;
        parsedFn->isDeprecated = parsedFn->isDeprecated || isDeprecated;
        if (insideAnonNamespace_) {
            parsedFn->isStatic = true;
        }
        if (TemplateDecl* abbrev = tryBuildAbbreviatedTemplate(parsedFn)) {
            tu->functions.pop_back();
            tu->templates.push_back(abbrev);
        }
    }
    return true;
}

bool Parser::parseNamespaceDecl(TranslationUnit* tu, bool isInline)
{
    if (!expect(TokenKind::KwNamespace, "namespace")) {
        return false;
    }

    // [ISO/IEC 14882:2024 §9.8.1] Anonymous namespace: namespace { ... }.
    if (match(TokenKind::LBrace)) {
        const bool prevAnon = insideAnonNamespace_;
        insideAnonNamespace_ = true;
        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            if (!parseTopLevelItem(tu, LinkageKind::CPlusPlus)) {
                insideAnonNamespace_ = prevAnon;
                return false;
            }
        }
        insideAnonNamespace_ = prevAnon;
        return expect(TokenKind::RBrace, "}");
    }

    if (!check(TokenKind::Identifier)) {
        reportError(DiagnosticId::ExpectedToken, current().location, "namespace identifier");
        return false;
    }

    const std::string firstSeg = advance().lexeme;

    // [ISO/IEC 14882:2024 §9.8.3] Namespace alias definition: namespace Alias = QualifiedName;.
    if (match(TokenKind::Equal)) {
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> scopeArgs;
        std::string targetName;
        std::vector<Type> targetArgs;
        if (!parseQualifiedName(scopes, scopeArgs, targetName, targetArgs)
            || !expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        auto* ud = context_.create<UsingDecl>();
        ud->location = tokens_[cursor_ - 1].location;
        ud->isDirective = false;
        ud->isNamespaceAlias = true;
        ud->scopes = std::move(scopes);
        if (!targetName.empty()) {
            ud->scopes.push_back(targetName);
        }
        ud->name = firstSeg;
        ud->enclosingNamespaces = namespaceStack_;
        tu->usingDecls.push_back(ud);
        return true;
    }

    std::vector<std::string> pushedSegments;
    pushedSegments.push_back(firstSeg);
    namespaceStack_.push_back(firstSeg);
    if (isInline) {
        tu->inlineNamespaces.push_back(qualifyName(""));
        if (!tu->inlineNamespaces.back().empty()) {
            tu->inlineNamespaces.back().pop_back();
            tu->inlineNamespaces.back().pop_back();
        }
    }

    // [ISO/IEC 14882:2024 §9.8.1] Nested namespace definition: namespace A::inline B::C { ... }.
    while (match(TokenKind::ColonColon)) {
        const bool segInline = match(TokenKind::KwInline);
        if (!check(TokenKind::Identifier)) {
            for (size_t i = 0; i < pushedSegments.size(); ++i) {
                namespaceStack_.pop_back();
            }
            reportError(DiagnosticId::ExpectedToken, current().location, "namespace identifier");
            return false;
        }
        const std::string seg = advance().lexeme;
        pushedSegments.push_back(seg);
        namespaceStack_.push_back(seg);
        if (segInline) {
            std::string q = qualifyName("");
            if (q.size() >= 2U) {
                q.resize(q.size() - 2U);
            }
            tu->inlineNamespaces.push_back(std::move(q));
        }
    }

    if (!expect(TokenKind::LBrace, "{")) {
        for (size_t i = 0; i < pushedSegments.size(); ++i) {
            namespaceStack_.pop_back();
        }
        return false;
    }

    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        if (!parseTopLevelItem(tu, LinkageKind::CPlusPlus)) {
            for (size_t i = 0; i < pushedSegments.size(); ++i) {
                namespaceStack_.pop_back();
            }
            return false;
        }
    }
    for (size_t i = 0; i < pushedSegments.size(); ++i) {
        namespaceStack_.pop_back();
    }
    return expect(TokenKind::RBrace, "}");
}

bool Parser::parseTemplateParamList(
    std::vector<TemplateParam>& outParams,
    std::vector<std::string>& outLocalTypeNames,
    Expr** outImplicitConstraint)
{
    if (!expect(TokenKind::Less, "<")) {
        return false;
    }

    auto appendConstraint = [&](Expr* rhs) {
        if (rhs == nullptr || outImplicitConstraint == nullptr) {
            return;
        }
        if (*outImplicitConstraint == nullptr) {
            *outImplicitConstraint = rhs;
        } else {
            auto* comb = context_.create<BinaryExpr>();
            comb->location = rhs->location;
            comb->op = BinaryOp::LogicalAnd;
            comb->lhs = *outImplicitConstraint;
            comb->rhs = rhs;
            *outImplicitConstraint = comb;
        }
    };

    if (check(TokenKind::Greater)) {
        advance();
        return true;
    }

    insideTemplateHeader_ = true;
    while (true) {
        TemplateParam param;
        auto bindTemplateParamName = [&](const char* errLabel) -> bool {
            if (check(TokenKind::Identifier)) {
                param.name = advance().lexeme;
                outLocalTypeNames.push_back(param.name);
                knownTypeNames_.push_back(param.name);
                return true;
            }
            if (check(TokenKind::Comma) || check(TokenKind::Greater) || check(TokenKind::ShiftRight) || check(TokenKind::Equal)) {
                // [ISO/IEC 14882:2024 §13.2] Synthesize placeholder name for unnamed template parameter.
                param.name = "__anon_tparam_" + std::to_string(outParams.size());
                return true;
            }
            insideTemplateHeader_ = false;
            reportError(DiagnosticId::ExpectedToken, current().location, errLabel);
            return false;
        };
        if (match(TokenKind::KwTemplate)) {
            param.isTypeParam = true;
            param.isTemplateTemplate = true;
            std::vector<std::string> innerNames;
            if (!parseTemplateParamList(param.templateTemplateParams, innerNames, nullptr)) {
                insideTemplateHeader_ = false;
                return false;
            }
            for (size_t i = 0; i < innerNames.size(); ++i) {
                if (!knownTypeNames_.empty()) {
                    knownTypeNames_.pop_back();
                }
            }
            insideTemplateHeader_ = true;
            if (!match(TokenKind::KwClass) && !match(TokenKind::KwTypename)) {
                insideTemplateHeader_ = false;
                reportError(DiagnosticId::ExpectedToken, current().location, "class or typename");
                return false;
            }
            if (match(TokenKind::Ellipsis)) {
                param.isParameterPack = true;
            }
            if (!bindTemplateParamName("template template parameter name")) {
                return false;
            }
            if (match(TokenKind::Equal)) {
                param.hasDefault = true;
                if (!parseTypeId(param.defaultType)) {
                    insideTemplateHeader_ = false;
                    return false;
                }
            }
        } else if (match(TokenKind::KwTypename) || match(TokenKind::KwClass)) {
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
                if (!parseTypeId(param.defaultType)) {
                    insideTemplateHeader_ = false;
                    return false;
                }
            }
        } else if (match(TokenKind::KwAuto)) {
            param.isTypeParam = false;
            param.isAutoNTTP = true;
            if (match(TokenKind::Ellipsis)) {
                param.isParameterPack = true;
            }
            if (!bindTemplateParamName("non-type template parameter")) {
                return false;
            }
            if (match(TokenKind::Equal)) {
                param.hasDefault = true;
                param.defaultExpr = parseShift();
                if (param.defaultExpr == nullptr) {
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
            const bool savedPendingGreater = pendingRightAngle_;
            const SourceLocation qLoc = current().location;
            if (parseQualifiedName(cScopes, cScopeArgs, cName, cArgs)
                && (check(TokenKind::Identifier) || check(TokenKind::Ellipsis) || check(TokenKind::KwAuto)
                    || (std::find(knownConceptNames_.begin(), knownConceptNames_.end(), cName) != knownConceptNames_.end()
                        && (check(TokenKind::Comma) || check(TokenKind::Greater) || check(TokenKind::ShiftRight) || check(TokenKind::Equal))))) {
                if (match(TokenKind::KwAuto)) {
                    param.isTypeParam = false;
                    param.isAutoNTTP = true;
                } else {
                    param.isTypeParam = true;
                }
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
                qref->location = qLoc;
                qref->scopes = std::move(cScopes);
                qref->scopeTemplateArgs = std::move(cScopeArgs);
                qref->name = std::move(cName);
                qref->templateArgs = std::move(cArgs);
                // [ISO/IEC 14882:2024 §13.4.2] Constrained parameter placeholder binds first concept argument.
                qref->templateArgs.insert(qref->templateArgs.begin(), std::move(argType));
                appendConstraint(qref);
                if (match(TokenKind::Equal)) {
                    param.hasDefault = true;
                    if (param.isTypeParam) {
                        if (!parseTypeId(param.defaultType)) {
                            insideTemplateHeader_ = false;
                            return false;
                        }
                    } else {
                        param.defaultExpr = parseShift();
                        if (param.defaultExpr == nullptr) {
                            insideTemplateHeader_ = false;
                            return false;
                        }
                    }
                }
            } else {
                cursor_ = savedPos;
                pendingRightAngle_ = savedPendingGreater;
                param.isTypeParam = false;
                if (!parseTypeId(param.nonType)) {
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
                    param.defaultExpr = parseShift();
                    if (param.defaultExpr == nullptr) {
                        insideTemplateHeader_ = false;
                        return false;
                    }
                }
            }
        } else {
            param.isTypeParam = false;
            if (!parseTypeId(param.nonType)) {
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
                param.defaultExpr = parseShift();
                if (param.defaultExpr == nullptr) {
                    insideTemplateHeader_ = false;
                    return false;
                }
            }
        }
        outParams.push_back(std::move(param));
        if (!match(TokenKind::Comma)) {
            break;
        }
    }
    insideTemplateHeader_ = false;
    return expectTemplateGreater();
}

bool Parser::parseTemplateDecl(TranslationUnit* tu, const std::string& enclosingStructName)
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwTemplate, "template")) {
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

    if (check(TokenKind::Less) && peekToken(1).kind == TokenKind::Greater) {
        tmpl->isExplicitSpecialization = true;
        advance();
        advance();
    } else if (check(TokenKind::Less)) {
        if (!parseTemplateParamList(tmpl->params, localTypeNames, &implicitConstraint)) {
            return false;
        }
    } else {
        // [ISO/IEC 14882:2024 §13.9.3] Explicit template instantiation without angle brackets after template keyword.
        --cursor_;
        return parseExplicitInstantiation(tu, false);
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

    // [ISO/IEC 14882:2024 §9.12] Allow attributes between template-head and templated declaration.
    bool tmplIsWeak = false;
    bool tmplIsNoReturn = false;
    bool tmplIsNoDiscard = false;
    bool tmplIsDeprecated = false;
    {
        bool ignoredPacked = false;
        parseAttributes(ignoredPacked, nullptr, &tmplIsWeak, &tmplIsNoReturn, &tmplIsNoDiscard, &tmplIsDeprecated);
    }

    // [ISO/IEC 14882:2024 §11.8.4] Friend template declaration inside a class body.
    if (match(TokenKind::KwFriend)) {
        tmpl->isFriend = true;
        if (match(TokenKind::KwStruct) || match(TokenKind::KwClass) || match(TokenKind::KwUnion)) {
            std::vector<std::string> scopes;
            std::vector<std::vector<Type>> scopeArgs;
            std::string fName;
            std::vector<Type> fArgs;
            const bool okName = parseQualifiedName(scopes, scopeArgs, fName, fArgs)
                && expect(TokenKind::Semicolon, ";");
            restoreLocalTypes();
            if (!okName) {
                return false;
            }
            tmpl->name = fName;
            tmpl->qualifiedName = qualifyName(fName);
            tu->templates.push_back(tmpl);
            return true;
        }
    }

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

    if (check(TokenKind::KwStruct) || check(TokenKind::KwClass) || check(TokenKind::KwUnion)) {
        const bool isClass = check(TokenKind::KwClass);
        const bool isUnion = check(TokenKind::KwUnion);
        StructDecl* sd = parseStructDecl(isClass, isUnion);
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
        TypeAliasDecl* alias = nullptr;
        if (!parseUsingDeclOrAlias(nullptr, true, &alias, nullptr) || alias == nullptr) {
            restoreLocalTypes();
            return false;
        }
        restoreLocalTypes();
        if (!alias->name.empty()) {
            knownTypeNames_.push_back(alias->name);
            knownTypeNames_.push_back(alias->qualifiedName);
        }
        tmpl->name = alias->name;
        tmpl->qualifiedName = alias->qualifiedName;
        tmpl->templatedAlias = alias;
        tu->templates.push_back(tmpl);
        knownTypeNames_.push_back(tmpl->name);
        knownTypeNames_.push_back(tmpl->qualifiedName);
        return true;
    }

    // Check templated class template argument deduction guide at namespace scope.
    if (enclosingStructName.empty()
        && ((check(TokenKind::KwExplicit) && peekToken(1).kind == TokenKind::Identifier && peekToken(2).kind == TokenKind::LParen)
            || (check(TokenKind::Identifier) && peekToken(1).kind == TokenKind::LParen
                && std::find(knownTypeNames_.begin(), knownTypeNames_.end(), current().lexeme) != knownTypeNames_.end()))) {
        const size_t savedGuide = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        const bool isGuideExplicit = match(TokenKind::KwExplicit);
        const SourceLocation guideLoc = current().location;
        const std::string guideName = check(TokenKind::Identifier) ? advance().lexeme : "";
        std::vector<ParamDecl> guideParams;
        Type guideTarget;
        if (!guideName.empty() && match(TokenKind::LParen) && parseParamList(guideParams, false, true)
            && match(TokenKind::Arrow) && parseTypeId(guideTarget) && match(TokenKind::Semicolon)) {
            silentProbe_ = oldProbe;
            restoreLocalTypes();
            auto* dg = context_.create<DeductionGuideDecl>();
            dg->location = guideLoc;
            dg->name = guideName;
            dg->qualifiedName = qualifyName(guideName);
            dg->templateParams = std::move(tmpl->params);
            dg->params = std::move(guideParams);
            dg->targetType = std::move(guideTarget);
            dg->isExplicit = isGuideExplicit;
            dg->requiresClause = tmpl->requiresClause;
            dg->scopeNamespaces = std::move(tmpl->scopeNamespaces);
            tu->deductionGuides.push_back(dg);
            return true;
        }
        silentProbe_ = oldProbe;
        cursor_ = savedGuide;
    }

    // Parse templated function, templated constructor, or templated inline constexpr/consteval variable.
    bool isInline = false;
    bool isConstexpr = false;
    bool isConsteval = false;
    bool isStatic = false;
    while (check(TokenKind::KwInline) || check(TokenKind::KwConstexpr) || check(TokenKind::KwConsteval)
        || check(TokenKind::KwStatic)
        || (!enclosingStructName.empty() && check(TokenKind::KwExplicit))) {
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
                // [ISO/IEC 14882:2024 §11.9.3] Allow qualified and template-id base-class names in mem-initializer-id.
                auto consumeTemplateArgs = [&]() -> bool {
                    if (!check(TokenKind::Less)) {
                        return true;
                    }
                    int depth = 0;
                    while (!check(TokenKind::EndOfFile)) {
                        const Token tok = advance();
                        init.memberName.append(tok.lexeme);
                        if (tok.kind == TokenKind::Less) {
                            ++depth;
                        } else if (tok.kind == TokenKind::Greater) {
                            if (--depth <= 0) {
                                return true;
                            }
                        } else if (tok.kind == TokenKind::ShiftRight) {
                            depth -= 2;
                            if (depth <= 0) {
                                return true;
                            }
                        }
                    }
                    return false;
                };
                if (!consumeTemplateArgs()) {
                    restoreLocalTypes();
                    return false;
                }
                while (match(TokenKind::ColonColon)) {
                    if (!check(TokenKind::Identifier)) {
                        restoreLocalTypes();
                        return false;
                    }
                    init.memberName.append("::");
                    init.memberName.append(advance().lexeme);
                    if (!consumeTemplateArgs()) {
                        restoreLocalTypes();
                        return false;
                    }
                }
                const bool isBraced = match(TokenKind::LBrace);
                if (!isBraced && !expect(TokenKind::LParen, "(")) {
                    restoreLocalTypes();
                    return false;
                }
                const TokenKind closeKind = isBraced ? TokenKind::RBrace : TokenKind::RParen;
                const char* closeDetail = isBraced ? "}" : ")";
                if (!check(closeKind)) {
                    while (true) {
                        Expr* arg = parseExpression();
                        if (arg == nullptr) {
                            restoreLocalTypes();
                            return false;
                        }
                        // [ISO/IEC 14882:2024 §13.7.4] Allow pack expansion inside mem-initializer arguments.
                        if (match(TokenKind::Ellipsis)) {
                            init.isPackExpansion = true;
                        }
                        init.args.push_back(arg);
                        if (!match(TokenKind::Comma)) {
                            break;
                        }
                    }
                }
                if (!expect(closeKind, closeDetail)) {
                    restoreLocalTypes();
                    return false;
                }
                if (match(TokenKind::Ellipsis)) {
                    init.isPackExpansion = true;
                }
                if (init.args.empty()) {
                    auto* zeroLit = context_.create<IntLiteralExpr>();
                    zeroLit->location = current().location;
                    zeroLit->value = 0;
                    init.value = zeroLit;
                } else {
                    init.value = init.args[0];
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
        ctor->isWeak = ctor->isWeak || tmplIsWeak;
        ctor->isNoReturn = ctor->isNoReturn || tmplIsNoReturn;
        ctor->isNoDiscard = ctor->isNoDiscard || tmplIsNoDiscard;
        ctor->isDeprecated = ctor->isDeprecated || tmplIsDeprecated;
        tmpl->templatedFunction = ctor;
        tu->templates.push_back(tmpl);
        return true;
    }

    TranslationUnit scratch;
    if (!parseFunctionOrGlobal(
            &scratch, LinkageKind::CPlusPlus, isStatic, isInline, isConstexpr, false, isConsteval, &tmpl->specializationArgs)) {
        restoreLocalTypes();
        return false;
    }
    restoreLocalTypes();

    if (!scratch.functions.empty()) {
        FunctionDecl* fn = scratch.functions[0];
        if (TemplateDecl* abbrev = tryBuildAbbreviatedTemplate(fn)) {
            for (TemplateParam& ap : abbrev->params) {
                tmpl->params.push_back(std::move(ap));
            }
            if (abbrev->requiresClause != nullptr) {
                appendConstraintAnd(abbrev->requiresClause);
            }
        }
        if (fn->requiresClause != nullptr) {
            appendConstraintAnd(fn->requiresClause);
            fn->requiresClause = implicitConstraint;
            tmpl->requiresClause = implicitConstraint;
        } else {
            fn->requiresClause = tmpl->requiresClause = implicitConstraint;
        }
        tmpl->name = fn->name;
        tmpl->qualifiedName = fn->qualifiedName;
        tmpl->isExported = parsingExport_;
        fn->isExported = parsingExport_;
        fn->isWeak = fn->isWeak || tmplIsWeak;
        fn->isNoReturn = fn->isNoReturn || tmplIsNoReturn;
        fn->isNoDiscard = fn->isNoDiscard || tmplIsNoDiscard;
        fn->isDeprecated = fn->isDeprecated || tmplIsDeprecated;
        tmpl->templatedFunction = fn;
        tu->templates.push_back(tmpl);
        knownFuncTemplateNames_.push_back(fn->name);
        return true;
    }
    if (!scratch.globals.empty()) {
        GlobalVarDecl* gv = scratch.globals[0];
        tmpl->name = gv->name;
        tmpl->qualifiedName = gv->qualifiedName;
        tmpl->isExported = parsingExport_;
        gv->isExported = parsingExport_;
        tmpl->isPartialSpecialization = !tmpl->isExplicitSpecialization && !tmpl->specializationArgs.empty();
        tmpl->templatedVar = gv;
        tu->templates.push_back(tmpl);
        knownTypeNames_.push_back(tmpl->name);
        knownTypeNames_.push_back(tmpl->qualifiedName);
        return true;
    }
    return false;
}

bool Parser::parseExplicitInstantiation(TranslationUnit* tu, bool isExtern)
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwTemplate, "template")) {
        return false;
    }
    auto* ei = context_.create<ExplicitInstantiationDecl>();
    ei->location = startLoc;
    ei->isExtern = isExtern;
    ei->scopeNamespaces = namespaceStack_;

    if (match(TokenKind::KwStruct) || match(TokenKind::KwClass) || match(TokenKind::KwUnion)) {
        ei->isStruct = true;
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> scopeArgs;
        std::string name;
        if (!parseQualifiedName(scopes, scopeArgs, name, ei->templateArgs)) {
            return false;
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
        ei->name = qualifyName(fullName);
        if (!expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        tu->explicitInstantiations.push_back(ei);
        return true;
    }

    Type retType;
    if (!parseType(retType)) {
        return false;
    }
    std::vector<std::string> scopes;
    std::vector<std::vector<Type>> scopeArgs;
    std::string name;
    if (!parseQualifiedName(scopes, scopeArgs, name, ei->templateArgs)) {
        return false;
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
    ei->name = qualifyName(fullName);
    if (!expect(TokenKind::LParen, "(")) {
        return false;
    }
    std::vector<ParamDecl> params;
    if (!parseParamList(params, false, true)) {
        return false;
    }
    for (const ParamDecl& p : params) {
        ei->funcParamTypes.push_back(p.richType);
    }
    while (match(TokenKind::KwConst) || match(TokenKind::KwVolatile)) {
    }
    if (check(TokenKind::KwNoexcept)) {
        bool ignored = false;
        if (!parseNoexceptSpecifier(ignored)) {
            return false;
        }
    }
    if (!expect(TokenKind::Semicolon, ";")) {
        return false;
    }
    tu->explicitInstantiations.push_back(ei);
    return true;
}

StructDecl* Parser::parseStructDecl(bool isClass, bool isUnion, bool expectTrailingSemicolon)
{
    const SourceLocation startLoc = current().location;
    advance(); // struct, class, or union

    auto* sd = context_.create<StructDecl>();
    sd->location = startLoc;
    sd->isClass = isClass;
    sd->isUnion = isUnion;

    bool isPacked = false;
    bool isNoDiscard = false;
    bool isDeprecated = false;
    parseAttributes(isPacked, nullptr, nullptr, nullptr, &isNoDiscard, &isDeprecated);
    uint64_t alignBytes = 0;
    Expr* alignExpr = nullptr;
    std::vector<Type> alignTypes;
    if (check(TokenKind::KwAlignas) && !parseAlignas(alignBytes, &alignExpr, &alignTypes)) {
        return nullptr;
    }
    parseAttributes(isPacked, nullptr, nullptr, nullptr, &isNoDiscard, &isDeprecated);
    sd->isPacked = isPacked;
    sd->isNoDiscard = isNoDiscard;
    sd->isDeprecated = isDeprecated;
    sd->alignAsBytes = alignBytes;
    sd->alignAsExpr = alignExpr;
    sd->alignAsTypes = std::move(alignTypes);

    if (check(TokenKind::Identifier)) {
        sd->name = advance().lexeme;
    } else if (check(TokenKind::LBrace)) {
        sd->name = "__anon_record_" + std::to_string(anonRecordCounter_++);
    } else {
        reportError(DiagnosticId::ExpectedToken, current().location, isUnion ? "union name" : (isClass ? "class name" : "struct name"));
        return nullptr;
    }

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
            } else if (!parseTypeId(argType)) {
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
        if (!expectTemplateGreater()) {
            return nullptr;
        }
    }

    parseAttributes(isPacked);
    sd->isPacked = sd->isPacked || isPacked;
    if (check(TokenKind::KwAlignas)) {
        if (!parseAlignas(sd->alignAsBytes, &sd->alignAsExpr, &sd->alignAsTypes)) {
            return nullptr;
        }
    }
    if (match(TokenKind::KwFinal)) {
        sd->isFinal = true;
    }

    const std::string baseName = sd->name;
    sd->qualifiedName = qualifyName(baseName);
    knownTypeNames_.push_back(baseName);
    knownTypeNames_.push_back(sd->qualifiedName);

    if (match(TokenKind::Semicolon)) {
        sd->isForwardDecl = true;
        return sd;
    }

    if (match(TokenKind::Colon)) {
        while (true) {
            BaseClassSpec baseSpec;
            baseSpec.access = isClass ? AccessSpecifier::Private : AccessSpecifier::Public;
            while (check(TokenKind::KwPublic) || check(TokenKind::KwProtected)
                || check(TokenKind::KwPrivate) || check(TokenKind::KwVirtual)) {
                if (match(TokenKind::KwPublic)) {
                    baseSpec.access = AccessSpecifier::Public;
                } else if (match(TokenKind::KwProtected)) {
                    baseSpec.access = AccessSpecifier::Protected;
                } else if (match(TokenKind::KwPrivate)) {
                    baseSpec.access = AccessSpecifier::Private;
                } else if (match(TokenKind::KwVirtual)) {
                    baseSpec.isVirtual = true;
                }
            }
            Type baseType;
            if (!parseType(baseType)) {
                return nullptr;
            }
            baseSpec.baseName = baseType.structName;
            baseSpec.baseType = std::move(baseType);
            if (match(TokenKind::Ellipsis)) {
                baseSpec.isPackExpansion = true;
            }
            sd->bases.push_back(std::move(baseSpec));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!sd->bases.empty()) {
            sd->baseStructName = sd->bases[0].baseName;
        }
    }

    if (!expect(TokenKind::LBrace, "{")) {
        return nullptr;
    }

    // [ISO/IEC 14882:2024 §11.4.1] Pre-register nested type names for complete-class visibility.
    std::vector<std::string> forwardNestedTypes;
    struct ScopedNestedTypes {
        std::vector<std::string>& target;
        const std::vector<std::string>& added;
        ~ScopedNestedTypes()
        {
            for (size_t i = 0; i < added.size(); ++i) {
                if (!target.empty()) {
                    target.pop_back();
                }
            }
        }
    } nestedTypeGuard { knownTypeNames_, forwardNestedTypes };
    {
        int braceDepth = 0;
        size_t scan = cursor_;
        while (scan < tokens_.size()) {
            const TokenKind tk = tokens_[scan].kind;
            if (tk == TokenKind::LBrace) {
                ++braceDepth;
                ++scan;
                continue;
            }
            if (tk == TokenKind::RBrace) {
                if (braceDepth == 0) {
                    break;
                }
                --braceDepth;
                ++scan;
                continue;
            }
            if (braceDepth == 0
                && (tk == TokenKind::KwStruct || tk == TokenKind::KwClass || tk == TokenKind::KwUnion
                    || tk == TokenKind::KwEnum)) {
                size_t nameIdx = scan + 1;
                while (nameIdx < tokens_.size()) {
                    const TokenKind nk = tokens_[nameIdx].kind;
                    if (nk == TokenKind::KwAlignas) {
                        ++nameIdx;
                        if (nameIdx < tokens_.size() && tokens_[nameIdx].kind == TokenKind::LParen) {
                            int pd = 1;
                            ++nameIdx;
                            while (nameIdx < tokens_.size() && pd > 0) {
                                if (tokens_[nameIdx].kind == TokenKind::LParen) {
                                    ++pd;
                                } else if (tokens_[nameIdx].kind == TokenKind::RParen) {
                                    --pd;
                                }
                                ++nameIdx;
                            }
                            continue;
                        }
                    } else if (nk == TokenKind::KwAttribute) {
                        ++nameIdx;
                        if (nameIdx < tokens_.size() && tokens_[nameIdx].kind == TokenKind::LParen) {
                            int pd = 1;
                            ++nameIdx;
                            while (nameIdx < tokens_.size() && pd > 0) {
                                if (tokens_[nameIdx].kind == TokenKind::LParen) {
                                    ++pd;
                                } else if (tokens_[nameIdx].kind == TokenKind::RParen) {
                                    --pd;
                                }
                                ++nameIdx;
                            }
                            continue;
                        }
                    } else if (tk == TokenKind::KwEnum && (nk == TokenKind::KwClass || nk == TokenKind::KwStruct)) {
                        ++nameIdx;
                        continue;
                    }
                    break;
                }
                if (nameIdx < tokens_.size() && tokens_[nameIdx].kind == TokenKind::Identifier) {
                    const std::string& tname = tokens_[nameIdx].lexeme;
                    if (std::find(forwardNestedTypes.begin(), forwardNestedTypes.end(), tname) == forwardNestedTypes.end()) {
                        forwardNestedTypes.push_back(tname);
                        knownTypeNames_.push_back(tname);
                    }
                }
            } else if (braceDepth == 0 && tk == TokenKind::KwUsing
                && scan + 2 < tokens_.size()
                && tokens_[scan + 1].kind == TokenKind::Identifier
                && tokens_[scan + 2].kind == TokenKind::Equal) {
                const std::string& tname = tokens_[scan + 1].lexeme;
                if (std::find(forwardNestedTypes.begin(), forwardNestedTypes.end(), tname) == forwardNestedTypes.end()) {
                    forwardNestedTypes.push_back(tname);
                    knownTypeNames_.push_back(tname);
                }
            }
            ++scan;
        }
    }

    AccessSpecifier currentAccess = isClass ? AccessSpecifier::Private : AccessSpecifier::Public;

    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        if (match(TokenKind::Semicolon)) {
            continue;
        }
        if (check(TokenKind::KwPublic) || check(TokenKind::KwProtected) || check(TokenKind::KwPrivate)) {
            if (match(TokenKind::KwPublic)) {
                currentAccess = AccessSpecifier::Public;
            } else if (match(TokenKind::KwProtected)) {
                currentAccess = AccessSpecifier::Protected;
            } else if (match(TokenKind::KwPrivate)) {
                currentAccess = AccessSpecifier::Private;
            }
            if (!expect(TokenKind::Colon, ":")) {
                return nullptr;
            }
            continue;
        }
        if (check(TokenKind::KwStaticAssert)) {
            StaticAssertDecl* sa = parseStaticAssert();
            if (sa == nullptr) {
                return nullptr;
            }
            sd->staticAsserts.push_back(sa);
            continue;
        }
        bool ignoredMemberPacked = false;
        bool memberNoUnique = false;
        bool isMemberNoReturn = false;
        bool isMemberNoDiscard = false;
        bool isMemberDeprecated = false;
        bool isMemberWeak = false;
        parseAttributes(ignoredMemberPacked, &memberNoUnique, &isMemberWeak, &isMemberNoReturn, &isMemberNoDiscard, &isMemberDeprecated);
        if (match(TokenKind::Semicolon)) {
            continue;
        }

        // Nested struct, class, or union declaration: struct promise_type { ... }; or anonymous union { ... };.
        if (check(TokenKind::KwStruct) || check(TokenKind::KwClass) || check(TokenKind::KwUnion)) {
            const bool nestedIsClass = check(TokenKind::KwClass);
            const bool nestedIsUnion = check(TokenKind::KwUnion);
            const size_t saved = cursor_;
            advance();
            bool dummyPacked = false;
            parseAttributes(dummyPacked);
            uint64_t dummyAlign = 0;
            if (check(TokenKind::KwAlignas) && !parseAlignas(dummyAlign)) {
                return nullptr;
            }
            if (check(TokenKind::LBrace)
                || (check(TokenKind::Identifier)
                    && (peekToken(1).kind == TokenKind::LBrace || peekToken(1).kind == TokenKind::Semicolon
                        || peekToken(1).kind == TokenKind::Colon || peekToken(1).kind == TokenKind::KwFinal
                        || peekToken(1).kind == TokenKind::KwAlignas))) {
                cursor_ = saved;
                namespaceStack_.push_back(baseName);
                StructDecl* nested = parseStructDecl(nestedIsClass, nestedIsUnion);
                namespaceStack_.pop_back();
                if (nested == nullptr) {
                    return nullptr;
                }
                nested->isExported = parsingExport_;
                pendingStructs_.push_back(nested);
                // [ISO/IEC 14882:2024 §11.5.2] Anonymous union/struct contributes an unnamed field.
                if (nested->name.starts_with("__anon_record_")) {
                    StructField anonField;
                    anonField.type.base = BaseTypeKind::Struct;
                    anonField.type.structName = nested->qualifiedName;
                    anonField.type.canonicalType = context_.types().getRecordType(nested->qualifiedName);
                    anonField.access = currentAccess;
                    sd->fields.push_back(std::move(anonField));
                }
                continue;
            }
            cursor_ = saved;
        }

        if (check(TokenKind::KwEnum)) {
            if (parseEnumDecl() == nullptr) {
                return nullptr;
            }
            continue;
        }

        if (check(TokenKind::KwTypedef)) {
            if (parseTypedefDecl() == nullptr) {
                return nullptr;
            }
            continue;
        }

        if (check(TokenKind::KwTemplate)) {
            TranslationUnit scratchTu;
            if (!parseTemplateDecl(&scratchTu, baseName)) {
                return nullptr;
            }
            for (TemplateDecl* td : scratchTu.templates) {
                if (td->isFriend) {
                    sd->friendDecls.push_back(td->name);
                    if (td->templatedFunction != nullptr && !td->templatedFunction->isDeclarationOnly) {
                        td->templatedFunction->ownerStruct.clear();
                        td->templatedFunction->isMemberMethod = false;
                        td->templatedFunction->qualifiedName = qualifyName(td->templatedFunction->name);
                        td->qualifiedName = td->templatedFunction->qualifiedName;
                        pendingTemplates_.push_back(td);
                    }
                    continue;
                }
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
                } else {
                    td->qualifiedName = sd->qualifiedName + "::" + td->name;
                    if (td->templatedStruct != nullptr) {
                        td->templatedStruct->qualifiedName = td->qualifiedName;
                    }
                    if (td->templatedAlias != nullptr) {
                        td->templatedAlias->qualifiedName = td->qualifiedName;
                    }
                }
                pendingTemplates_.push_back(td);
            }
            continue;
        }

        if (check(TokenKind::KwUsing)) {
            TypeAliasDecl* memberAlias = nullptr;
            UsingDecl* memberUsing = nullptr;
            if (!parseUsingDeclOrAlias(nullptr, true, &memberAlias, &memberUsing)) {
                return nullptr;
            }
            if (memberAlias != nullptr) {
                // Represent `using type = T;` inside traits by attaching a synthetic static entry.
                auto* aliasHolder = context_.create<VarDeclStmt>();
                aliasHolder->location = memberAlias->location;
                aliasHolder->name = "__type_alias__:" + memberAlias->name;
                aliasHolder->richType = memberAlias->targetType;
                aliasHolder->type = memberAlias->targetType.toTypeKind();
                aliasHolder->isStatic = true;
                sd->staticConstants.push_back(aliasHolder);
            }
            if (memberUsing != nullptr) {
                memberUsing->access = currentAccess;
                sd->memberUsings.push_back(memberUsing);
            }
            continue;
        }

        bool isFriend = false;
        bool isStatic = false;
        bool isConstexpr = false;
        bool isConsteval = false;
        bool isInline = false;
        bool isVirtual = false;
        bool isMutable = false;
        bool isExplicit = false;
        Expr* explicitCond = nullptr;
        uint64_t memberAlign = 0;

        // Parse leading C++11/23 attributes before member specifiers (e.g. [[nodiscard]] constexpr bool empty()).
        parseAttributes(ignoredMemberPacked, &memberNoUnique, &isMemberWeak, &isMemberNoReturn, &isMemberNoDiscard, &isMemberDeprecated);
        while (check(TokenKind::KwFriend) || check(TokenKind::KwStatic) || check(TokenKind::KwConstexpr)
            || check(TokenKind::KwConsteval) || check(TokenKind::KwInline) || check(TokenKind::KwVirtual)
            || check(TokenKind::KwMutable) || check(TokenKind::KwExplicit) || check(TokenKind::KwAlignas)) {
            if (match(TokenKind::KwFriend)) {
                isFriend = true;
            } else if (match(TokenKind::KwStatic)) {
                isStatic = true;
            } else if (match(TokenKind::KwConstexpr)) {
                isConstexpr = true;
            } else if (match(TokenKind::KwConsteval)) {
                isConsteval = true;
            } else if (match(TokenKind::KwInline)) {
                isInline = true;
            } else if (match(TokenKind::KwVirtual)) {
                isVirtual = true;
            } else if (match(TokenKind::KwMutable)) {
                isMutable = true;
            } else if (check(TokenKind::KwAlignas)) {
                if (!parseAlignas(memberAlign)) {
                    return nullptr;
                }
            } else if (match(TokenKind::KwExplicit)) {
                isExplicit = true;
                if (match(TokenKind::LParen)) {
                    explicitCond = parseExpression();
                    if (explicitCond == nullptr || !expect(TokenKind::RParen, ")")) {
                        return nullptr;
                    }
                }
            }
            parseAttributes(ignoredMemberPacked, &memberNoUnique, &isMemberWeak, &isMemberNoReturn, &isMemberNoDiscard, &isMemberDeprecated);
        }

        // [ISO/IEC 14882:2024 §11.8.4] Friend type or template declaration inside a class.
        if (isFriend) {
            if (match(TokenKind::KwClass) || match(TokenKind::KwStruct) || match(TokenKind::KwUnion)) {
                std::vector<std::string> scopes;
                std::vector<std::vector<Type>> scopeArgs;
                std::string fName;
                std::vector<Type> fArgs;
                if (!parseQualifiedName(scopes, scopeArgs, fName, fArgs)
                    || !expect(TokenKind::Semicolon, ";")) {
                    return nullptr;
                }
                sd->friendDecls.push_back(std::move(fName));
                continue;
            }
            if (check(TokenKind::Identifier) && peekToken(1).kind == TokenKind::Semicolon) {
                sd->friendDecls.push_back(advance().lexeme);
                advance();
                continue;
            }
            if (check(TokenKind::KwTemplate)) {
                TranslationUnit scratchTu;
                if (!parseTemplateDecl(&scratchTu, baseName)) {
                    return nullptr;
                }
                continue;
            }
        }

        // Conversion operator: [explicit[(expr)]] [constexpr] operator Type() [cv] [&/&&] [noexcept] ...
        if (check(TokenKind::Identifier) && current().lexeme == "operator") {
            const size_t savedConv = cursor_;
            const SourceLocation convLoc = current().location;
            advance(); // "operator"
            Type convTarget;
            const bool oldProbe = silentProbe_;
            silentProbe_ = true;
            const bool parsedConvType = parseType(convTarget) && check(TokenKind::LParen);
            silentProbe_ = oldProbe;
            if (parsedConvType) {
                auto* conv = context_.create<FunctionDecl>();
                conv->location = convLoc;
                conv->name = "operator " + (convTarget.canonicalType.isValid() ? context_.types().formatType(convTarget.canonicalType) : convTarget.structName);
                conv->qualifiedName = sd->qualifiedName + "::" + conv->name;
                conv->returnRichType = convTarget;
                conv->returnType = convTarget.toTypeKind();
                conv->isConstexpr = isConstexpr;
                conv->isConsteval = isConsteval;
                conv->isInline = isInline;
                conv->isExplicit = isExplicit;
                conv->explicitCond = explicitCond;
                conv->isMemberMethod = true;
                conv->ownerStruct = sd->qualifiedName;
                conv->access = currentAccess;
                conv->scopeNamespaces = namespaceStack_;
                conv->scopeNamespaces.push_back(sd->qualifiedName);
                if (!expect(TokenKind::LParen, "(") || !expect(TokenKind::RParen, ")")) {
                    return nullptr;
                }
                while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile) || check(TokenKind::KwNoexcept)
                    || check(TokenKind::KwOverride) || check(TokenKind::KwFinal)
                    || check(TokenKind::Amp) || check(TokenKind::AmpAmp)) {
                    if (match(TokenKind::KwConst)) {
                        conv->isConstMethod = true;
                    } else if (match(TokenKind::KwVolatile)) {
                        conv->isVolatileMethod = true;
                    } else if (check(TokenKind::KwNoexcept)) {
                        if (!parseNoexceptSpecifier(conv->isNoexcept, &conv->noexceptExpr)) {
                            return nullptr;
                        }
                    } else if (match(TokenKind::KwOverride)) {
                        conv->isOverride = true;
                        conv->isVirtual = true;
                    } else if (match(TokenKind::KwFinal)) {
                        conv->isFinal = true;
                    } else if (match(TokenKind::AmpAmp)) {
                        conv->refQualifier = RefQualifier::RValue;
                    } else if (match(TokenKind::Amp)) {
                        conv->refQualifier = RefQualifier::LValue;
                    }
                }
                if (!parseFunctionBodyOrEnding(conv, true, true)) {
                    return nullptr;
                }
                if (!conv->isDeclarationOnly && conv->body != nullptr) {
                    // [ISO/IEC 14882:2024 §11.4.2/2] Functions defined in a class definition are implicitly inline.
                    conv->isInline = true;
                }
                sd->methods.push_back(conv);
                continue;
            }
            cursor_ = savedConv;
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
            dtor->isConstexpr = isConstexpr;
            dtor->ownerStruct = sd->qualifiedName;
            dtor->access = currentAccess;
            dtor->scopeNamespaces = namespaceStack_;
            dtor->scopeNamespaces.push_back(sd->qualifiedName);
            if (!expect(TokenKind::LParen, "(") || !expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            while (check(TokenKind::KwNoexcept) || check(TokenKind::KwOverride) || check(TokenKind::KwFinal)) {
                if (check(TokenKind::KwNoexcept)) {
                    if (!parseNoexceptSpecifier(dtor->isNoexcept, &dtor->noexceptExpr)) {
                        return nullptr;
                    }
                } else if (match(TokenKind::KwOverride)) {
                    dtor->isOverride = true;
                    dtor->isVirtual = true;
                } else if (match(TokenKind::KwFinal)) {
                    dtor->isFinal = true;
                }
            }
            if (match(TokenKind::KwRequires)) {
                // [ISO/IEC 14882:2024 §11.4.4/6] Parse trailing requires clause on destructor.
                dtor->requiresClause = parseLogicalOr();
                if (dtor->requiresClause == nullptr) {
                    return nullptr;
                }
            }
            if (!parseFunctionBodyOrEnding(dtor, true, true)) {
                return nullptr;
            }
            sd->destructor = dtor;
            if (!dtor->isDeclarationOnly && dtor->body != nullptr) {
                dtor->isInline = true;
            }
            sd->methods.push_back(dtor);
            continue;
        }

        // Constructor: [explicit[(cond)]] [constexpr] StructName(...) [: member_(arg)] [{ ... } | = default;]
        if (check(TokenKind::Identifier) && current().lexeme == baseName && peekToken(1).kind == TokenKind::LParen) {
            auto* ctor = context_.create<FunctionDecl>();
            ctor->location = current().location;
            ctor->name = advance().lexeme;
            ctor->qualifiedName = sd->qualifiedName + "::" + ctor->name;
            ctor->returnRichType = Type::fromTypeKind(TypeKind::Void);
            ctor->returnType = TypeKind::Void;
            ctor->isConstructor = true;
            ctor->isConstexpr = isConstexpr;
            ctor->isConsteval = isConsteval;
            ctor->isInline = isInline;
            ctor->isExplicit = isExplicit;
            ctor->explicitCond = explicitCond;
            ctor->isMemberMethod = true;
            ctor->ownerStruct = sd->qualifiedName;
            ctor->access = currentAccess;
            ctor->scopeNamespaces = namespaceStack_;
            ctor->scopeNamespaces.push_back(sd->qualifiedName);
            if (!expect(TokenKind::LParen, "(") || !parseParamList(ctor->params, false)) {
                return nullptr;
            }
            if (check(TokenKind::KwNoexcept) && !parseNoexceptSpecifier(ctor->isNoexcept, &ctor->noexceptExpr)) {
                return nullptr;
            }
            const bool isCtorTry = match(TokenKind::KwTry);
            if (match(TokenKind::Colon)) {
                while (true) {
                    if (!check(TokenKind::Identifier)) {
                        return nullptr;
                    }
                    MemberInit init;
                    init.memberName = advance().lexeme;
                    // [ISO/IEC 14882:2024 §11.9.3] Allow qualified and template-id base-class names in mem-initializer-id.
                    auto consumeTemplateArgs = [&]() -> bool {
                        if (!check(TokenKind::Less)) {
                            return true;
                        }
                        int depth = 0;
                        while (!check(TokenKind::EndOfFile)) {
                            const Token tok = advance();
                            init.memberName.append(tok.lexeme);
                            if (tok.kind == TokenKind::Less) {
                                ++depth;
                            } else if (tok.kind == TokenKind::Greater) {
                                if (--depth <= 0) {
                                    return true;
                                }
                            } else if (tok.kind == TokenKind::ShiftRight) {
                                depth -= 2;
                                if (depth <= 0) {
                                    return true;
                                }
                            }
                        }
                        return false;
                    };
                    if (!consumeTemplateArgs()) {
                        return nullptr;
                    }
                    while (match(TokenKind::ColonColon)) {
                        if (!check(TokenKind::Identifier)) {
                            return nullptr;
                        }
                        init.memberName.append("::");
                        init.memberName.append(advance().lexeme);
                        if (!consumeTemplateArgs()) {
                            return nullptr;
                        }
                    }
                    const bool isBraced = match(TokenKind::LBrace);
                    if (!isBraced && !expect(TokenKind::LParen, "(")) {
                        return nullptr;
                    }
                    const TokenKind closeKind = isBraced ? TokenKind::RBrace : TokenKind::RParen;
                    const char* closeDetail = isBraced ? "}" : ")";
                    if (!check(closeKind)) {
                        while (true) {
                            Expr* arg = parseExpression();
                            if (arg == nullptr) {
                                return nullptr;
                            }
                            // [ISO/IEC 14882:2024 §13.7.4] Allow pack expansion inside mem-initializer arguments.
                            if (match(TokenKind::Ellipsis)) {
                                init.isPackExpansion = true;
                            }
                            init.args.push_back(arg);
                            if (!match(TokenKind::Comma)) {
                                break;
                            }
                        }
                    }
                    if (!expect(closeKind, closeDetail)) {
                        return nullptr;
                    }
                    if (match(TokenKind::Ellipsis)) {
                        init.isPackExpansion = true;
                    }
                    if (init.args.empty()) {
                        auto* zeroLit = context_.create<IntLiteralExpr>();
                        zeroLit->location = current().location;
                        zeroLit->value = 0;
                        init.value = zeroLit;
                    } else {
                        init.value = init.args[0];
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
            if (isCtorTry) {
                ctor->isFunctionTryBlock = true;
                if (!parseCatchClauses(ctor->functionTryCatches)) {
                    return nullptr;
                }
            }
            if (!ctor->isDeclarationOnly && ctor->body != nullptr) {
                ctor->isInline = true;
            }
            sd->methods.push_back(ctor);
            continue;
        }

        const SourceLocation memberLoc = current().location;
        Type memberType;
        if (!parseType(memberType)) {
            return nullptr;
        }
        parseAttributes(ignoredMemberPacked, &memberNoUnique);

        // Unnamed bit-field: Type : width ;
        if (match(TokenKind::Colon)) {
            Expr* bw = parseTernary();
            if (bw == nullptr || !expect(TokenKind::Semicolon, ";")) {
                return nullptr;
            }
            StructField bf;
            bf.type = memberType;
            bf.bitfieldWidth = bw;
            bf.alignAsBytes = memberAlign;
            bf.access = currentAccess;
            sd->fields.push_back(std::move(bf));
            continue;
        }

        std::string memberName;
        std::vector<DeclaratorChunk> chunks;
        if (check(TokenKind::Identifier) && current().lexeme == "operator") {
            if (!parseOperatorName(memberName)) {
                return nullptr;
            }
            if (match(TokenKind::LParen)) {
                DeclaratorChunk fnChunk;
                fnChunk.kind = DeclaratorChunkKind::Function;
                if (!parseParamList(fnChunk.params, !isStatic, true, &fnChunk.isVariadic)) {
                    return nullptr;
                }
                while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile) || check(TokenKind::KwNoexcept)
                    || check(TokenKind::Amp) || check(TokenKind::AmpAmp)) {
                    if (match(TokenKind::KwConst)) {
                        fnChunk.quals.isConst = true;
                    } else if (match(TokenKind::KwVolatile)) {
                        fnChunk.quals.isVolatile = true;
                    } else if (check(TokenKind::KwNoexcept)) {
                        if (!parseNoexceptSpecifier(fnChunk.isNoexcept, &fnChunk.noexceptExpr)) {
                            return nullptr;
                        }
                    } else if (match(TokenKind::AmpAmp)) {
                        fnChunk.refQual = RefQualifier::RValue;
                    } else if (match(TokenKind::Amp)) {
                        fnChunk.refQual = RefQualifier::LValue;
                    }
                }
                if (match(TokenKind::Arrow)) {
                    fnChunk.hasTrailingReturn = true;
                    if (!parseTypeId(fnChunk.trailingReturn)) {
                        return nullptr;
                    }
                }
                chunks.push_back(std::move(fnChunk));
            }
        } else {
            if (!parseDeclarator(memberName, chunks, true, false, true)) {
                return nullptr;
            }
        }

        if (!chunks.empty() && chunks.back().kind == DeclaratorChunkKind::Function) {
            DeclaratorChunk fnChunk = std::move(chunks.back());
            chunks.pop_back();
            Type retType = memberType;
            if (fnChunk.hasTrailingReturn) {
                retType = fnChunk.trailingReturn;
            } else if (!chunks.empty()) {
                applyDeclaratorChunks(retType, chunks);
            }

            auto* method = context_.create<FunctionDecl>();
            method->location = memberLoc;
            method->name = memberName;
            method->qualifiedName = isFriend ? qualifyName(memberName) : (sd->qualifiedName + "::" + memberName);
            method->returnRichType = retType;
            method->returnType = retType.toTypeKind();
            method->hasTrailingReturn = fnChunk.hasTrailingReturn;
            method->isStatic = isStatic;
            method->isConstexpr = isConstexpr;
            method->isConsteval = isConsteval;
            method->isInline = isInline;
            method->isVirtual = isVirtual;
            method->isExplicit = isExplicit;
            method->isNoReturn = isMemberNoReturn;
            method->isNoDiscard = isMemberNoDiscard;
            method->isDeprecated = isMemberDeprecated;
            method->isWeak = isMemberWeak;
            method->explicitCond = explicitCond;
            method->isFriend = isFriend;
            method->isVariadic = fnChunk.isVariadic;
            method->isMemberMethod = !isStatic && !isFriend;
            method->isConstMethod = fnChunk.quals.isConst;
            method->isVolatileMethod = fnChunk.quals.isVolatile;
            method->isNoexcept = fnChunk.isNoexcept;
            method->noexceptExpr = fnChunk.noexceptExpr;
            method->refQualifier = fnChunk.refQual;
            method->ownerStruct = sd->qualifiedName;
            method->access = currentAccess;
            method->scopeNamespaces = namespaceStack_;
            if (!isFriend) {
                method->scopeNamespaces.push_back(sd->qualifiedName);
            }
            method->params = std::move(fnChunk.params);
            if (!method->params.empty() && method->params[0].isExplicitObject) {
                method->isMemberMethod = true;
            }
            while (check(TokenKind::KwOverride) || check(TokenKind::KwFinal)) {
                if (match(TokenKind::KwOverride)) {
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
            {
                bool ignoredPacked = false;
                parseAttributes(ignoredPacked, nullptr, &method->isWeak);
            }
            if (!parseFunctionBodyOrEnding(method, true, !isFriend)) {
                return nullptr;
            }
            if (isFriend) {
                sd->friendDecls.push_back(method->name);
                sd->friendFunctions.push_back(method);
                continue;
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
            if (TemplateDecl* abbrev = tryBuildAbbreviatedTemplate(method)) {
                abbrev->scopeNamespaces = namespaceStack_;
                abbrev->scopeNamespaces.push_back(sd->qualifiedName);
                pendingTemplates_.push_back(abbrev);
                continue;
            }
            if (!method->isDeclarationOnly && method->body != nullptr) {
                method->isInline = true;
            }
            sd->methods.push_back(method);
            continue;
        }

        applyDeclaratorChunks(memberType, chunks);

        Expr* bitfieldWidth = nullptr;
        if (match(TokenKind::Colon)) {
            bitfieldWidth = parseTernary();
            if (bitfieldWidth == nullptr) {
                return nullptr;
            }
        }

        Expr* init = nullptr;
        if (match(TokenKind::Equal)) {
            init = parseExpression();
            if (init == nullptr) {
                return nullptr;
            }
        } else if (check(TokenKind::LBrace)) {
            // [ISO/IEC 14882:2024 §11.4.2] Parse brace-enclosed default member initializer.
            init = parsePrimary();
            if (init == nullptr) {
                return nullptr;
            }
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }

        if (isStatic) {
            auto* sc = context_.create<VarDeclStmt>();
            sc->location = memberLoc;
            sc->name = memberName;
            sc->richType = memberType;
            sc->type = memberType.toTypeKind();
            sc->initializer = init;
            sc->isStatic = true;
            sc->isConstexpr = isConstexpr;
            sc->alignAsBytes = memberAlign;
            sd->staticConstants.push_back(sc);
        } else {
            StructField field;
            field.type = memberType;
            field.name = memberName;
            field.defaultInit = init;
            field.offsetBytes = 0;
            field.isMutable = isMutable;
            field.noUniqueAddress = memberNoUnique;
            field.bitfieldWidth = bitfieldWidth;
            field.alignAsBytes = memberAlign;
            field.access = currentAccess;
            sd->fields.push_back(std::move(field));
        }
    }

    if (!expect(TokenKind::RBrace, "}")) {
        return nullptr;
    }
    bool trailingPacked = false;
    parseAttributes(trailingPacked);
    sd->isPacked = sd->isPacked || trailingPacked;
    if (expectTrailingSemicolon && !expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return sd;
}

EnumDecl* Parser::parseEnumDecl(bool expectTrailingSemicolon)
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwEnum, "enum")) {
        return nullptr;
    }
    auto* ed = context_.create<EnumDecl>();
    ed->location = startLoc;
    ed->isScoped = match(TokenKind::KwClass) || match(TokenKind::KwStruct);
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
    if (!expect(TokenKind::RBrace, "}")) {
        return nullptr;
    }
    if (expectTrailingSemicolon && !expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return ed;
}

bool Parser::parseUsingDeclOrAlias(
    TranslationUnit* tu,
    bool allowAlias,
    TypeAliasDecl** outAlias,
    UsingDecl** outUsing)
{
    if (outAlias != nullptr) {
        *outAlias = nullptr;
    }
    if (outUsing != nullptr) {
        *outUsing = nullptr;
    }
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwUsing, "using")) {
        return false;
    }

    // [ISO/IEC 14882:2024 §9.8.4] Using-directive: using namespace [::] ns;
    if (match(TokenKind::KwNamespace)) {
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> sArgs;
        std::string targetName;
        std::vector<Type> tArgs;
        if (!parseQualifiedName(scopes, sArgs, targetName, tArgs)
            || !expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        auto* ud = context_.create<UsingDecl>();
        ud->location = startLoc;
        ud->isDirective = true;
        ud->scopes = std::move(scopes);
        ud->name = std::move(targetName);
        ud->enclosingNamespaces = namespaceStack_;
        if (outUsing != nullptr) {
            *outUsing = ud;
        }
        (void)tu;
        return true;
    }

    // [ISO/IEC 14882:2024 §9.9] using enum [::] EnumType;
    if (match(TokenKind::KwEnum)) {
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> sArgs;
        std::string targetName;
        std::vector<Type> tArgs;
        if (!parseQualifiedName(scopes, sArgs, targetName, tArgs)
            || !expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        auto* ud = context_.create<UsingDecl>();
        ud->location = startLoc;
        ud->isEnum = true;
        ud->scopes = std::move(scopes);
        ud->name = std::move(targetName);
        ud->enclosingNamespaces = namespaceStack_;
        if (outUsing != nullptr) {
            *outUsing = ud;
        }
        return true;
    }

    // Alias declaration: using Alias = TypeId;
    if (allowAlias && check(TokenKind::Identifier) && peekToken(1).kind == TokenKind::Equal) {
        auto* alias = context_.create<TypeAliasDecl>();
        alias->location = startLoc;
        alias->name = advance().lexeme;
        alias->qualifiedName = qualifyName(alias->name);
        if (!expect(TokenKind::Equal, "=")) {
            return false;
        }
        if (!parseTypeId(alias->targetType)) {
            return false;
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        knownTypeNames_.push_back(alias->name);
        knownTypeNames_.push_back(alias->qualifiedName);
        if (outAlias != nullptr) {
            *outAlias = alias;
        }
        return true;
    }

    // [ISO/IEC 14882:2024 §9.9] Using-declaration: using [typename] [::] ns::sym [, ...];
    UsingDecl* firstDecl = nullptr;
    while (true) {
        match(TokenKind::KwTypename);
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> sArgs;
        std::string symName;
        std::vector<Type> tArgs;
        if (!parseQualifiedName(scopes, sArgs, symName, tArgs)) {
            return false;
        }
        if (symName == "operator") {
            if (match(TokenKind::LParen) && match(TokenKind::RParen)) {
                symName = "operator()";
            } else if (match(TokenKind::LBracket) && match(TokenKind::RBracket)) {
                symName = "operator[]";
            }
        }
        auto* ud = context_.create<UsingDecl>();
        ud->location = startLoc;
        ud->isDirective = false;
        ud->scopes = std::move(scopes);
        ud->name = std::move(symName);
        ud->enclosingNamespaces = namespaceStack_;
        if (match(TokenKind::Ellipsis)) {
            ud->isPackExpansion = true;
        }
        if (firstDecl == nullptr) {
            firstDecl = ud;
        } else if (tu != nullptr) {
            tu->usingDecls.push_back(ud);
        }
        if (!match(TokenKind::Comma)) {
            break;
        }
    }
    if (!expect(TokenKind::Semicolon, ";")) {
        return false;
    }
    if (outUsing != nullptr) {
        *outUsing = firstDecl;
    }
    return true;
}

TypeAliasDecl* Parser::parseUsingAlias()
{
    TypeAliasDecl* alias = nullptr;
    if (!parseUsingDeclOrAlias(nullptr, true, &alias, nullptr) || alias == nullptr) {
        return nullptr;
    }
    return alias;
}

TypeAliasDecl* Parser::parseTypedefDecl(TranslationUnit* tu)
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwTypedef, "typedef")) {
        return nullptr;
    }
    auto* alias = context_.create<TypeAliasDecl>();
    alias->location = startLoc;

    const bool isTagStruct = check(TokenKind::KwStruct) || check(TokenKind::KwClass) || check(TokenKind::KwUnion);
    const bool hasInlineStructDef = isTagStruct
        && (peekToken(1).kind == TokenKind::LBrace
            || (peekToken(1).kind == TokenKind::Identifier && peekToken(2).kind == TokenKind::LBrace));
    const bool hasInlineEnumDef = check(TokenKind::KwEnum)
        && (peekToken(1).kind == TokenKind::LBrace
            || (peekToken(1).kind == TokenKind::Identifier && peekToken(2).kind == TokenKind::LBrace));

    if (hasInlineStructDef) {
        const bool isClass = check(TokenKind::KwClass);
        const bool isUnion = check(TokenKind::KwUnion);
        StructDecl* sd = parseStructDecl(isClass, isUnion, false);
        if (sd == nullptr) {
            return nullptr;
        }
        if (tu != nullptr) {
            sd->isExported = parsingExport_;
            tu->structs.push_back(sd);
        } else {
            pendingStructs_.push_back(sd);
        }
        alias->targetType.base = BaseTypeKind::Struct;
        alias->targetType.structName = sd->qualifiedName;
    } else if (hasInlineEnumDef) {
        EnumDecl* ed = parseEnumDecl(false);
        if (ed == nullptr) {
            return nullptr;
        }
        if (ed->name.empty()) {
            ed->name = "__anon_enum_" + std::to_string(anonRecordCounter_++);
            ed->qualifiedName = qualifyName(ed->name);
            knownTypeNames_.push_back(ed->name);
            knownTypeNames_.push_back(ed->qualifiedName);
        }
        if (tu != nullptr) {
            tu->enums.push_back(ed);
        }
        alias->targetType.base = BaseTypeKind::Enum;
        alias->targetType.structName = ed->qualifiedName;
    } else if (!parseType(alias->targetType)) {
        return nullptr;
    }
    std::vector<DeclaratorChunk> chunks;
    if (!parseDeclarator(alias->name, chunks, true, false, true)) {
        return nullptr;
    }
    applyDeclaratorChunks(alias->targetType, chunks);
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
    sa->scopeNamespaces = namespaceStack_;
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
    bool isConsteval,
    std::vector<Type>* outVarSpecArgs)
{
    const SourceLocation startLoc = current().location;
    Type declType;
    if (!parseType(declType)) {
        return false;
    }

    std::string declName;
    std::vector<DeclaratorChunk> chunks;
    if (!parseDeclarator(declName, chunks, true, false, true)) {
        return false;
    }

    // [ISO/IEC 14882:2024 §13.7.6] Parse variable template specialization arguments: tag<T*>.
    if (chunks.empty() && outVarSpecArgs != nullptr && match(TokenKind::Less)) {
        while (!check(TokenKind::Greater) && !check(TokenKind::ShiftRight) && !check(TokenKind::EndOfFile)) {
            Type specArg;
            if (!parseTypeId(specArg)) {
                Expr* nttp = parseLogicalOr();
                if (nttp == nullptr) {
                    return false;
                }
                specArg.base = BaseTypeKind::TemplateParam;
                specArg.nonTypeExpr = nttp;
            }
            outVarSpecArgs->push_back(std::move(specArg));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!expectTemplateGreater()) {
            return false;
        }
    }

    if (!chunks.empty() && chunks.back().kind == DeclaratorChunkKind::Function) {
        DeclaratorChunk fnChunk = std::move(chunks.back());
        chunks.pop_back();
        Type retType = declType;
        if (fnChunk.hasTrailingReturn) {
            retType = fnChunk.trailingReturn;
        } else if (!chunks.empty()) {
            applyDeclaratorChunks(retType, chunks);
        }

        auto* fn = context_.create<FunctionDecl>();
        fn->location = startLoc;
        fn->name = std::move(declName);
        fn->qualifiedName = (linkage == LinkageKind::ExternC || fn->name == "main") ? fn->name : qualifyName(fn->name);
        fn->returnRichType = retType;
        fn->returnType = retType.toTypeKind();
        fn->hasTrailingReturn = fnChunk.hasTrailingReturn;
        fn->linkage = linkage;
        fn->isStatic = isStatic;
        fn->isInline = isInline;
        fn->isConstexpr = isConstexpr;
        fn->isConsteval = isConsteval;
        fn->isConstMethod = fnChunk.quals.isConst;
        fn->isVolatileMethod = fnChunk.quals.isVolatile;
        fn->refQualifier = fnChunk.refQual;
        fn->isNoexcept = fnChunk.isNoexcept;
        fn->noexceptExpr = fnChunk.noexceptExpr;
        fn->isVariadic = fnChunk.isVariadic;
        fn->isExported = parsingExport_;
        fn->scopeNamespaces = namespaceStack_;
        fn->params = std::move(fnChunk.params);

        {
            bool ignoredPacked = false;
            parseAttributes(ignoredPacked, nullptr, &fn->isWeak, &fn->isNoReturn, &fn->isNoDiscard, &fn->isDeprecated);
        }

        if (match(TokenKind::KwRequires)) {
            fn->requiresClause = parseLogicalOr();
            if (fn->requiresClause == nullptr) {
                return false;
            }
        }

        {
            bool ignoredPacked = false;
            parseAttributes(ignoredPacked, nullptr, &fn->isWeak, &fn->isNoReturn, &fn->isNoDiscard, &fn->isDeprecated);
        }

        if (!parseFunctionBodyOrEnding(fn, false, false)) {
            return false;
        }
        const size_t sep = fn->name.rfind("::");
        if (sep != std::string::npos) {
            const std::string clsPart = fn->name.substr(0, sep);
            const std::string memName = fn->name.substr(sep + 2);
            const std::string qCls = qualifyName(clsPart);
            StructDecl* owner = nullptr;
            for (StructDecl* cand : tu->structs) {
                if (cand == nullptr) {
                    continue;
                }
                if (cand->qualifiedName == qCls || cand->qualifiedName == clsPart || cand->name == clsPart
                    || (cand->qualifiedName.size() > clsPart.size() + 2
                        && cand->qualifiedName.compare(cand->qualifiedName.size() - clsPart.size() - 2, clsPart.size() + 2, "::" + clsPart) == 0)) {
                    owner = cand;
                    break;
                }
            }
            if (owner != nullptr) {
                fn->name = memName;
                fn->ownerStruct = owner->qualifiedName;
                fn->qualifiedName = owner->qualifiedName + "::" + memName;
                fn->isMemberMethod = true;
                fn->isConstMethod = fnChunk.quals.isConst;
                for (FunctionDecl* existing : owner->methods) {
                    if (existing != nullptr && existing->name == memName
                        && existing->params.size() == fn->params.size()
                        && existing->isConstMethod == fn->isConstMethod) {
                        existing->body = fn->body;
                        existing->params = fn->params;
                        existing->isDeclarationOnly = false;
                        existing->isNoexcept = existing->isNoexcept || fn->isNoexcept;
                        existing->isInline = existing->isInline || fn->isInline;
                        existing->isStatic = existing->isStatic || fn->isStatic;
                        existing->location = fn->location;
                        return true;
                    }
                }
                owner->methods.push_back(fn);
                return true;
            }
        }
        tu->functions.push_back(fn);
        return true;
    }

    applyDeclaratorChunks(declType, chunks);

    // Global variable declaration.
    auto* gv = context_.create<GlobalVarDecl>();
    gv->location = startLoc;
    gv->name = std::move(declName);
    gv->qualifiedName = (linkage == LinkageKind::ExternC) ? gv->name : qualifyName(gv->name);
    gv->type = declType;
    gv->isStatic = isStatic;
    gv->isInline = isInline;
    gv->isConstexpr = isConstexpr;
    gv->isExtern = isExtern;
    gv->hasExplicitExtern = isExtern;
    gv->isExported = parsingExport_;

    if (match(TokenKind::Equal)) {
        if (match(TokenKind::LBrace)) {
            while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                std::string desig;
                if (match(TokenKind::Dot)) {
                    if (!check(TokenKind::Identifier)) {
                        reportError(DiagnosticId::ExpectedToken, current().location, "field designator");
                        return false;
                    }
                    desig = advance().lexeme;
                    if (!match(TokenKind::Equal) && !check(TokenKind::LBrace)) {
                        reportError(DiagnosticId::ExpectedToken, current().location, "=");
                        return false;
                    }
                }
                Expr* elem = parseExpression();
                if (elem == nullptr) {
                    return false;
                }
                gv->initValues.push_back(elem);
                gv->initDesignators.push_back(std::move(desig));
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
            if (!expect(TokenKind::RBrace, "}")) {
                return false;
            }
            if (gv->type.arrayLength == 0 && !gv->initValues.empty()
                && gv->type.canonicalType.isValid()
                && context_.types().kindOf(gv->type.canonicalType) == TypeNodeKind::Array) {
                gv->type.arrayLength = gv->initValues.size();
                if (gv->type.canonicalType.isValid()
                    && context_.types().kindOf(gv->type.canonicalType) == TypeNodeKind::Array) {
                    const QualType elemQt = context_.types().nodeOf(gv->type.canonicalType.id).elementType;
                    gv->type.canonicalType = context_.types().getArrayOf(elemQt, gv->type.arrayLength);
                } else if (gv->type.canonicalType.isValid()) {
                    gv->type.canonicalType = context_.types().getArrayOf(
                        gv->type.canonicalType, gv->type.arrayLength, gv->type.arrayLengthParam);
                }
            }
        } else {
            gv->initializer = parseExpression();
            if (gv->initializer == nullptr) {
                return false;
            }
            if (auto* strLit = dynamic_cast<StringLiteralExpr*>(gv->initializer);
                strLit != nullptr && gv->type.arrayLength == 0 && gv->type.arrayLengthParam.empty()
                && gv->type.arrayLengthExpr == nullptr && gv->type.canonicalType.isValid()
                && context_.types().kindOf(gv->type.canonicalType) == TypeNodeKind::Array) {
                // [ISO/IEC 14882:2024 §9.4.3] Deduce char array bound from string literal initializer.
                gv->type.arrayLength = strLit->value.size() + 1u;
                const QualType elemQt = context_.types().nodeOf(gv->type.canonicalType.id).elementType;
                gv->type.canonicalType = context_.types().getArrayOf(elemQt, gv->type.arrayLength);
            }
        }
        // [ISO/IEC 14882:2024 §6.2/2] An extern variable declaration with an initializer is a definition.
        gv->isExtern = false;
    } else if (match(TokenKind::LParen)) {
        if (!check(TokenKind::RParen)) {
            while (true) {
                Expr* arg = parseExpression();
                if (arg == nullptr) {
                    return false;
                }
                gv->initValues.push_back(arg);
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
        }
        if (!expect(TokenKind::RParen, ")")) {
            return false;
        }
        if (gv->initValues.size() == 1 && gv->type.base != BaseTypeKind::Struct) {
            gv->initializer = gv->initValues[0];
            gv->initValues.clear();
        }
        // [ISO/IEC 14882:2024 §6.2/2] An extern variable declaration with an initializer is a definition.
        gv->isExtern = false;
    } else if (match(TokenKind::LBrace)) {
        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            std::string desig;
            if (match(TokenKind::Dot)) {
                if (!check(TokenKind::Identifier)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "field designator");
                    return false;
                }
                desig = advance().lexeme;
                if (!match(TokenKind::Equal) && !check(TokenKind::LBrace)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "=");
                    return false;
                }
            }
            Expr* elem = parseExpression();
            if (elem == nullptr) {
                return false;
            }
            gv->initValues.push_back(elem);
            gv->initDesignators.push_back(std::move(desig));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!expect(TokenKind::RBrace, "}")) {
            return false;
        }
    }

    if (!expect(TokenKind::Semicolon, ";")) {
        return false;
    }
    tu->globals.push_back(gv);
    return true;
}

bool Parser::parseParamList(std::vector<ParamDecl>& outParams, bool allowExplicitObject, bool allowUnnamed, bool* outIsVariadic)
{
    if (outIsVariadic != nullptr) {
        *outIsVariadic = false;
    }
    if (!check(TokenKind::RParen)) {
        while (true) {
            if (match(TokenKind::Ellipsis)) {
                if (outIsVariadic != nullptr) {
                    *outIsVariadic = true;
                }
                break;
            }
            ParamDecl param;
            param.location = current().location;
            {
                bool ignoredPacked = false;
                parseAttributes(ignoredPacked);
            }
            if (allowExplicitObject && outParams.empty() && match(TokenKind::KwThis)) {
                param.isExplicitObject = true;
            }
            if (!parseType(param.richType, &param.placeholderConstraint)) {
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
            std::vector<DeclaratorChunk> paramChunks;
            if (!parseDeclarator(param.name, paramChunks, true, allowUnnamed, true)) {
                return false;
            }
            if (match(TokenKind::Ellipsis)) {
                param.isPackExpansion = true;
            }
            applyDeclaratorChunks(param.richType, paramChunks);
            // [ISO/IEC 14882:2024 §9.3.4.6] Adjust array-of-T parameter to pointer-to-T.
            if (param.richType.canonicalType.isValid()
                && context_.types().kindOf(param.richType.canonicalType) == TypeNodeKind::Array) {
                const QualType elemQt = context_.types().nodeOf(param.richType.canonicalType.id).elementType;
                param.richType.canonicalType = context_.types().getPointerTo(elemQt);
                if (param.richType.pointerDepth == 0) {
                    param.richType.isPointeeConst = param.richType.isPointeeConst || param.richType.isConst;
                    param.richType.isPointeeVolatile = param.richType.isPointeeVolatile || param.richType.isVolatile;
                }
                param.richType.isConst = false;
                param.richType.isVolatile = false;
                ++param.richType.pointerDepth;
                param.richType.arrayLength = 0;
                param.richType.arrayLengthParam.clear();
                param.richType.arrayLengthExpr = nullptr;
            }
            param.type = param.richType.toTypeKind();
            if (param.name.empty() && allowUnnamed
                && (check(TokenKind::Comma) || check(TokenKind::RParen) || check(TokenKind::Equal))) {
                // [ISO/IEC 14882:2024 §9.3.4.6] Synthesize unique placeholder for omitted parameter name.
                param.name = "__anon_param_" + std::to_string(outParams.size());
            } else if (param.name.empty()) {
                reportError(DiagnosticId::ExpectedToken, current().location, "parameter identifier");
                return false;
            }
            if (match(TokenKind::Equal)) {
                param.defaultValue = parseExpression();
                if (param.defaultValue == nullptr) {
                    return false;
                }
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
    const LinkageKind savedFnLinkage = currentFunctionLinkage_;
    currentFunctionLinkage_ = fn->linkage;
    if (check(TokenKind::KwTry)) {
        auto* ts = context_.create<TryStmt>();
        ts->location = current().location;
        advance();
        ts->tryBody = parseCompoundStmt();
        if (ts->tryBody == nullptr || !parseCatchClauses(ts->catches)) {
            currentFunctionLinkage_ = savedFnLinkage;
            return false;
        }
        auto* wrapper = context_.create<CompoundStmt>();
        wrapper->location = ts->location;
        wrapper->statements.push_back(ts);
        fn->body = wrapper;
        fn->isFunctionTryBlock = true;
        fn->isDeclarationOnly = false;
        currentFunctionLinkage_ = savedFnLinkage;
        return true;
    }
    fn->body = parseCompoundStmt();
    currentFunctionLinkage_ = savedFnLinkage;
    if (fn->body == nullptr) {
        return false;
    }
    fn->isDeclarationOnly = false;
    return true;
}

bool Parser::parseAlignas(uint64_t& outAlign, Expr** outAlignExpr, std::vector<Type>* outAlignTypes)
{
    if (!expect(TokenKind::KwAlignas, "alignas") || !expect(TokenKind::LParen, "(")) {
        return false;
    }
    const size_t saved = cursor_;
    const bool oldProbe = silentProbe_;
    silentProbe_ = true;
    Type alignType;
    const bool parsedType = parseTypeId(alignType);
    const bool isTypePack = parsedType && match(TokenKind::Ellipsis);
    if (parsedType && match(TokenKind::RParen)) {
        silentProbe_ = oldProbe;
        if (isTypePack) {
            alignType.isPackExpansion = true;
            if (outAlignTypes != nullptr) {
                outAlignTypes->push_back(alignType);
            }
            if (outAlign == 0) {
                outAlign = 8;
            }
            return true;
        }
        uint64_t a = alignType.scalarAlignBytes();
        if (alignType.canonicalType.isValid()) {
            a = context_.types().scalarSizeAndAlign(alignType.canonicalType).second;
        }
        if (a > outAlign) {
            outAlign = a;
        }
        if (outAlignTypes != nullptr) {
            outAlignTypes->push_back(alignType);
        }
        return true;
    }
    silentProbe_ = oldProbe;
    cursor_ = saved;

    Expr* expr = parseExpression();
    if (expr == nullptr) {
        return false;
    }
    match(TokenKind::Ellipsis);
    if (!expect(TokenKind::RParen, ")")) {
        return false;
    }
    if (const auto* il = dynamic_cast<const IntLiteralExpr*>(expr)) {
        if (il->value > 0 && static_cast<uint64_t>(il->value) > outAlign) {
            outAlign = static_cast<uint64_t>(il->value);
        }
    } else if (outAlignExpr != nullptr) {
        *outAlignExpr = expr;
    } else if (outAlign == 0) {
        outAlign = 8;
    }
    return true;
}

bool Parser::parseCatchClauses(std::vector<CatchClause>& outCatches)
{
    while (match(TokenKind::KwCatch)) {
        CatchClause cc;
        if (!expect(TokenKind::LParen, "(")) {
            return false;
        }
        if (match(TokenKind::Ellipsis)) {
            cc.isCatchAll = true;
        } else {
            if (!parseTypeId(cc.catchType)) {
                return false;
            }
            if (check(TokenKind::Identifier)) {
                cc.varName = advance().lexeme;
            }
        }
        if (!expect(TokenKind::RParen, ")")) {
            return false;
        }
        cc.body = parseCompoundStmt();
        if (cc.body == nullptr) {
            return false;
        }
        outCatches.push_back(std::move(cc));
    }
    if (outCatches.empty()) {
        reportError(DiagnosticId::ExpectedToken, current().location, "catch");
        return false;
    }
    return true;
}

bool Parser::parseNoexceptSpecifier(bool& outIsNoexcept, Expr** outNoexceptExpr)
{
    if (!expect(TokenKind::KwNoexcept, "noexcept")) {
        return false;
    }
    outIsNoexcept = true;
    if (match(TokenKind::LParen)) {
        Expr* cond = parseExpression();
        if (cond == nullptr || !expect(TokenKind::RParen, ")")) {
            return false;
        }
        if (const auto* bl = dynamic_cast<const BoolLiteralExpr*>(cond)) {
            outIsNoexcept = bl->value;
        } else if (const auto* il = dynamic_cast<const IntLiteralExpr*>(cond)) {
            outIsNoexcept = (il->value != 0);
        } else if (outNoexceptExpr != nullptr) {
            *outNoexceptExpr = cond;
        }
    }
    return true;
}

void Parser::parseAttributes(
    bool& outPacked,
    bool* outNoUniqueAddress,
    bool* outWeak,
    bool* outNoReturn,
    bool* outNoDiscard,
    bool* outDeprecated)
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
                    } else if (check(TokenKind::Identifier)
                        && (current().lexeme == "weak" || current().lexeme == "__weak__")
                        && outWeak != nullptr) {
                        *outWeak = true;
                    } else if (check(TokenKind::Identifier)
                        && (current().lexeme == "noreturn" || current().lexeme == "__noreturn__")
                        && outNoReturn != nullptr) {
                        *outNoReturn = true;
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
                        } else if (current().lexeme == "no_unique_address" && outNoUniqueAddress != nullptr) {
                            *outNoUniqueAddress = true;
                        } else if ((current().lexeme == "noreturn" || current().lexeme == "_Noreturn")
                            && outNoReturn != nullptr) {
                            *outNoReturn = true;
                        } else if (current().lexeme == "nodiscard" && outNoDiscard != nullptr) {
                            *outNoDiscard = true;
                        } else if (current().lexeme == "deprecated" && outDeprecated != nullptr) {
                            *outDeprecated = true;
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

bool Parser::parseType(Type& outType, Expr** outPlaceholderConstraint)
{
    if (outPlaceholderConstraint != nullptr) {
        *outPlaceholderConstraint = nullptr;
    }
    outType = Type { };
    bool sawConst = false;
    bool sawVolatile = false;
    bool sawSigned = false;
    bool sawUnsigned = false;
    bool sawShort = false;
    int longCount = 0;
    bool sawInt = false;
    bool sawChar = false;
    bool sawChar8 = false;
    bool sawChar16 = false;
    bool sawChar32 = false;
    bool sawWchar = false;
    bool sawBool = false;
    bool sawFloat = false;
    bool sawDouble = false;
    bool sawVoid = false;
    bool sawInt128 = false;

    bool sawTypename = false;
    while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile) || check(TokenKind::KwTypename)
        || (check(TokenKind::Identifier)
            && (current().lexeme == "__extension__" || current().lexeme == "__complex__"
                || current().lexeme == "_Complex"))) {
        if (match(TokenKind::KwConst)) {
            sawConst = true;
        } else if (match(TokenKind::KwVolatile)) {
            sawVolatile = true;
        } else if (check(TokenKind::KwTypename)) {
            sawTypename = true;
            advance();
        } else {
            advance();
        }
    }

    QualType qt;
    if (match(TokenKind::KwDecltype)) {
        if (!expect(TokenKind::LParen, "(")) {
            return false;
        }
        if (match(TokenKind::KwAuto)) {
            if (!expect(TokenKind::RParen, ")")) {
                return false;
            }
            outType.base = BaseTypeKind::Auto;
            qt = context_.types().getAutoType(true);
        } else {
            Expr* expr = parseExpression();
            if (expr == nullptr || !expect(TokenKind::RParen, ")")) {
                return false;
            }
            if (dynamic_cast<NullLiteralExpr*>(expr) != nullptr) {
                outType.base = BaseTypeKind::NullPtr;
                qt = context_.types().getBuiltin(BuiltinTypeKind::NullPtr);
            } else {
                outType.base = BaseTypeKind::Int64;
                qt = context_.types().getDecltypeType("expr", context_.types().getBuiltin(BuiltinTypeKind::Long));
            }
        }
    } else if (check(TokenKind::Identifier) && current().lexeme == "__underlying_type") {
        // [ISO/IEC 14882:2024 §21.3.7.7] Parse __underlying_type(Enum) compiler intrinsic type specifier.
        advance();
        Type innerType;
        if (!expect(TokenKind::LParen, "(") || !parseTypeId(innerType) || !expect(TokenKind::RParen, ")")) {
            return false;
        }
        outType.base = BaseTypeKind::Struct;
        outType.isUnderlyingType = true;
        outType.structName = "__underlying_type";
        outType.templateArgs = { innerType };
        outType.hasTemplateArgs = true;
        qt = context_.types().getTemplateSpecType(
            outType.structName, { context_.types().internLegacyType(innerType) }, "", true);
    } else if (match(TokenKind::KwStruct) || match(TokenKind::KwClass)
        || match(TokenKind::KwUnion) || match(TokenKind::KwEnum)) {
        // [ISO/IEC 14882:2024 §6.5.5 / §9.2.9.4] Qualified and template elaborated type specifiers.
        const TokenKind tagKind = tokens_[cursor_ - 1].kind;
        if (!check(TokenKind::Identifier) && !check(TokenKind::ColonColon)) {
            reportError(DiagnosticId::ExpectedType, current().location, current().lexeme);
            return false;
        }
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
        outType.base = (tagKind == TokenKind::KwEnum) ? BaseTypeKind::Enum : BaseTypeKind::Struct;
        outType.elaboratedTag = (tagKind == TokenKind::KwEnum)
            ? 3u
            : ((tagKind == TokenKind::KwUnion) ? 2u : 1u);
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
            if (scopes.empty()) {
                for (auto it = localTypeScopes_.rbegin(); it != localTypeScopes_.rend(); ++it) {
                    if (const auto lit = it->find(name); lit != it->end()) {
                        full = lit->second;
                        break;
                    }
                }
            }
            outType.structName = full;
            outType.templateArgs = std::move(tArgs);
            outType.hasTemplateArgs = hasArgs;
        }
        if (tagKind == TokenKind::KwEnum) {
            qt = context_.types().getEnumType(outType.structName);
        } else if (outType.hasTemplateArgs || !outType.templateArgs.empty() || !outType.memberTypeName.empty()) {
            std::vector<QualType> qArgs;
            qArgs.reserve(outType.templateArgs.size());
            for (const Type& arg : outType.templateArgs) {
                qArgs.push_back(context_.types().internLegacyType(arg));
            }
            qt = context_.types().getTemplateSpecType(
                outType.structName, std::move(qArgs), outType.memberTypeName, outType.hasTemplateArgs);
        } else {
            qt = context_.types().getRecordType(outType.structName);
        }
    } else {
        while (check(TokenKind::KwSigned) || check(TokenKind::KwUnsigned) || check(TokenKind::KwShort)
            || check(TokenKind::KwLong) || check(TokenKind::KwInt) || check(TokenKind::KwChar)
            || check(TokenKind::KwChar8) || check(TokenKind::KwChar16) || check(TokenKind::KwChar32)
            || check(TokenKind::KwWchar) || check(TokenKind::KwBool) || check(TokenKind::KwFloat)
            || check(TokenKind::KwDouble) || check(TokenKind::KwVoid)
            || (check(TokenKind::Identifier)
                && (current().lexeme == "__complex__" || current().lexeme == "_Complex"
                    || current().lexeme == "__int128" || current().lexeme == "__int128_t"
                    || current().lexeme == "__uint128_t"))) {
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
            } else if (match(TokenKind::KwChar8)) {
                sawChar8 = true;
            } else if (match(TokenKind::KwChar16)) {
                sawChar16 = true;
            } else if (match(TokenKind::KwChar32)) {
                sawChar32 = true;
            } else if (match(TokenKind::KwWchar)) {
                sawWchar = true;
            } else if (match(TokenKind::KwBool)) {
                sawBool = true;
            } else if (match(TokenKind::KwFloat)) {
                sawFloat = true;
            } else if (match(TokenKind::KwDouble)) {
                sawDouble = true;
            } else if (match(TokenKind::KwVoid)) {
                sawVoid = true;
            } else if (check(TokenKind::Identifier)
                && (current().lexeme == "__int128" || current().lexeme == "__int128_t"
                    || current().lexeme == "__uint128_t")) {
                sawInt128 = true;
                if (current().lexeme == "__uint128_t") {
                    sawUnsigned = true;
                }
                advance();
            } else if (check(TokenKind::Identifier)
                && (current().lexeme == "__complex__" || current().lexeme == "_Complex")) {
                advance();
            }
        }

        if (sawVoid) {
            outType.base = BaseTypeKind::Void;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Void);
        } else if (match(TokenKind::KwAuto)) {
            outType.base = BaseTypeKind::Auto;
            qt = context_.types().getAutoType(false);
        } else if ((check(TokenKind::Identifier)
                       || (check(TokenKind::ColonColon) && peekToken(1).kind == TokenKind::Identifier))
                && [&]() -> bool {
                       const size_t saved = cursor_;
                       const bool savedPendingGreater = pendingRightAngle_;
                       const bool oldProbe = silentProbe_;
                       silentProbe_ = true;
                       std::vector<std::string> cScopes;
                       std::vector<std::vector<Type>> cScopeArgs;
                       std::string cName;
                       std::vector<Type> cArgs;
                       const SourceLocation cLoc = current().location;
                       std::string cFull;
                       bool matchedConceptAuto = false;
                       if (parseQualifiedName(cScopes, cScopeArgs, cName, cArgs) && check(TokenKind::KwAuto)) {
                           for (size_t i = 0; i < cScopes.size(); ++i) {
                               if (i > 0) {
                                   cFull.append("::");
                               }
                               cFull.append(cScopes[i]);
                           }
                           if (!cFull.empty()) {
                               cFull.append("::");
                           }
                           cFull.append(cName);
                           if (std::find(knownConceptNames_.begin(), knownConceptNames_.end(), cName) != knownConceptNames_.end()
                               || std::find(knownConceptNames_.begin(), knownConceptNames_.end(), cFull) != knownConceptNames_.end()) {
                               advance(); // 'auto'
                               matchedConceptAuto = true;
                               outType.base = BaseTypeKind::Auto;
                               qt = context_.types().getAutoType(false);
                               if (outPlaceholderConstraint != nullptr) {
                                   auto* qref = context_.create<QualifiedRefExpr>();
                                   qref->location = cLoc;
                                   qref->scopes = std::move(cScopes);
                                   qref->scopeTemplateArgs = std::move(cScopeArgs);
                                   qref->name = std::move(cName);
                                   qref->templateArgs = std::move(cArgs);
                                   *outPlaceholderConstraint = qref;
                               }
                           }
                       }
                       silentProbe_ = oldProbe;
                       if (!matchedConceptAuto) {
                           cursor_ = saved;
                           pendingRightAngle_ = savedPendingGreater;
                       }
                       return matchedConceptAuto;
                   }()) {
        } else if (sawBool) {
            outType.base = BaseTypeKind::Bool;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Bool);
        } else if (sawFloat) {
            outType.base = BaseTypeKind::Float32;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Float32);
        } else if (sawDouble && longCount > 0) {
            outType.base = BaseTypeKind::LongDouble;
            qt = context_.types().getBuiltin(BuiltinTypeKind::LongDouble);
        } else if (sawDouble) {
            outType.base = BaseTypeKind::Float64;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Float64);
        } else if (sawChar8) {
            outType.base = BaseTypeKind::Char8;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Char8);
        } else if (sawChar16) {
            outType.base = BaseTypeKind::Char16;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Char16);
        } else if (sawChar32) {
            outType.base = BaseTypeKind::Char32;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Char32);
        } else if (sawWchar) {
            outType.base = BaseTypeKind::Wchar;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Wchar);
        } else if (sawChar) {
            outType.base = sawUnsigned ? BaseTypeKind::UInt8 : BaseTypeKind::Int8;
            qt = context_.types().getBuiltin(
                sawUnsigned ? BuiltinTypeKind::UnsignedChar : (sawSigned ? BuiltinTypeKind::SignedChar : BuiltinTypeKind::Char));
        } else if (sawShort) {
            outType.base = sawUnsigned ? BaseTypeKind::UInt16 : BaseTypeKind::Int16;
            qt = context_.types().getBuiltin(sawUnsigned ? BuiltinTypeKind::UShort : BuiltinTypeKind::Short);
        } else if (sawInt128) {
            outType.base = sawUnsigned ? BaseTypeKind::UInt64 : BaseTypeKind::Int64;
            outType.isLongLong = true;
            qt = context_.types().getBuiltin(sawUnsigned ? BuiltinTypeKind::ULongLong : BuiltinTypeKind::LongLong);
        } else if (longCount > 0) {
            outType.base = sawUnsigned ? BaseTypeKind::UInt64 : BaseTypeKind::Int64;
            outType.isLongLong = (longCount >= 2);
            if (longCount >= 2) {
                qt = context_.types().getBuiltin(sawUnsigned ? BuiltinTypeKind::ULongLong : BuiltinTypeKind::LongLong);
            } else {
                qt = context_.types().getBuiltin(sawUnsigned ? BuiltinTypeKind::ULong : BuiltinTypeKind::Long);
            }
        } else if (sawSigned || sawUnsigned || sawInt) {
            outType.base = sawUnsigned ? BaseTypeKind::UInt32 : BaseTypeKind::Int32;
            qt = context_.types().getBuiltin(sawUnsigned ? BuiltinTypeKind::UInt : BuiltinTypeKind::Int);
        } else if ((check(TokenKind::Identifier)
                       && (sawTypename || insideTemplateHeader_ || peekToken(1).kind == TokenKind::ColonColon
                           || std::find(knownTypeNames_.begin(), knownTypeNames_.end(), current().lexeme) != knownTypeNames_.end()))
            || (check(TokenKind::ColonColon) && peekToken(1).kind == TokenKind::Identifier)) {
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
                if (scopes.empty()) {
                    for (auto it = localTypeScopes_.rbegin(); it != localTypeScopes_.rend(); ++it) {
                        if (const auto lit = it->find(name); lit != it->end()) {
                            full = lit->second;
                            break;
                        }
                    }
                }
                outType.structName = full;
                outType.templateArgs = std::move(tArgs);
                outType.hasTemplateArgs = hasArgs;
            }
            if (outType.hasTemplateArgs || !outType.templateArgs.empty() || !outType.memberTypeName.empty()) {
                std::vector<QualType> qArgs;
                qArgs.reserve(outType.templateArgs.size());
                for (const Type& arg : outType.templateArgs) {
                    qArgs.push_back(context_.types().internLegacyType(arg));
                }
                qt = context_.types().getTemplateSpecType(
                    outType.structName, std::move(qArgs), outType.memberTypeName, outType.hasTemplateArgs);
            } else {
                qt = context_.types().getRecordType(outType.structName);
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
    qt.quals = CVQualifiers { sawConst, sawVolatile };

    while (match(TokenKind::Star)) {
        if (outType.pointerDepth == 0) {
            outType.isPointeeConst = sawConst;
            outType.isPointeeVolatile = sawVolatile;
            sawConst = false;
            sawVolatile = false;
        }
        qt = context_.types().getPointerTo(qt);
        ++outType.pointerDepth;
        bool ptrConst = false;
        bool ptrVolatile = false;
        while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile)
            || (check(TokenKind::Identifier)
                && (current().lexeme == "__restrict" || current().lexeme == "__restrict__"
                    || current().lexeme == "restrict"))) {
            if (match(TokenKind::KwConst)) {
                sawConst = true;
                ptrConst = true;
            } else if (match(TokenKind::KwVolatile)) {
                sawVolatile = true;
                ptrVolatile = true;
            } else {
                advance();
            }
        }
        qt.quals = CVQualifiers { ptrConst, ptrVolatile };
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
        qt = sawRvalueRef ? context_.types().getRValueRefTo(qt) : context_.types().getLValueRefTo(qt);
    }

    outType.isConst = sawConst;
    outType.isVolatile = sawVolatile;
    outType.canonicalType = qt;
    return true;
}

bool Parser::parseTypeId(Type& outType)
{
    if (!parseType(outType)) {
        return false;
    }
    std::string dummyName;
    std::vector<DeclaratorChunk> chunks;
    if (!parseDeclarator(dummyName, chunks, false, true, true)) {
        return false;
    }
    applyDeclaratorChunks(outType, chunks);
    return true;
}

bool Parser::parseDeclarator(
    std::string& outName,
    std::vector<DeclaratorChunk>& outChunks,
    bool allowName,
    bool allowAbstract,
    bool allowFuncSuffix,
    bool* outVariadic)
{
    outName.clear();
    outChunks.clear();
    if (outVariadic != nullptr) {
        *outVariadic = false;
    }

    std::vector<DeclaratorChunk> prefixChunks;

    auto tryConsumeMemberPointer = [&]() -> bool {
        if (!check(TokenKind::Identifier) && !check(TokenKind::ColonColon)) {
            return false;
        }
        const size_t saved = cursor_;
        match(TokenKind::ColonColon);
        std::string cls;
        while (check(TokenKind::Identifier)) {
            if (!cls.empty()) {
                cls.append("::");
            }
            cls.append(advance().lexeme);
            if (!match(TokenKind::ColonColon)) {
                cursor_ = saved;
                return false;
            }
            if (match(TokenKind::Star)) {
                DeclaratorChunk mp;
                mp.kind = DeclaratorChunkKind::MemberPointer;
                mp.memberClass = std::move(cls);
                while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile)) {
                    if (match(TokenKind::KwConst)) {
                        mp.quals.isConst = true;
                    } else if (match(TokenKind::KwVolatile)) {
                        mp.quals.isVolatile = true;
                    }
                }
                prefixChunks.push_back(std::move(mp));
                return true;
            }
        }
        cursor_ = saved;
        return false;
    };

    while (true) {
        if (check(TokenKind::KwAttribute)
            || (check(TokenKind::LBracket) && peekToken(1).kind == TokenKind::LBracket)) {
            bool dummyPacked = false;
            parseAttributes(dummyPacked);
            continue;
        }
        if (match(TokenKind::Star)) {
            DeclaratorChunk ptr;
            ptr.kind = DeclaratorChunkKind::Pointer;
            while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile)) {
                if (match(TokenKind::KwConst)) {
                    ptr.quals.isConst = true;
                } else if (match(TokenKind::KwVolatile)) {
                    ptr.quals.isVolatile = true;
                }
            }
            prefixChunks.push_back(std::move(ptr));
            continue;
        }
        if (match(TokenKind::AmpAmp)) {
            DeclaratorChunk rref;
            rref.kind = DeclaratorChunkKind::RValueRef;
            prefixChunks.push_back(std::move(rref));
            continue;
        }
        if (match(TokenKind::Amp)) {
            DeclaratorChunk lref;
            lref.kind = DeclaratorChunkKind::LValueRef;
            prefixChunks.push_back(std::move(lref));
            continue;
        }
        if (tryConsumeMemberPointer()) {
            continue;
        }
        break;
    }

    auto looksLikeGroupedDeclarator = [&]() -> bool {
        if (!check(TokenKind::LParen)) {
            return false;
        }
        const TokenKind next1 = peekToken(1).kind;
        if (next1 == TokenKind::Star || next1 == TokenKind::Amp || next1 == TokenKind::AmpAmp
            || next1 == TokenKind::LParen || next1 == TokenKind::KwAttribute) {
            return true;
        }
        const size_t saved = cursor_;
        advance(); // '('
        bool isMemPtr = false;
        match(TokenKind::ColonColon);
        while (check(TokenKind::Identifier)) {
            advance();
            if (!match(TokenKind::ColonColon)) {
                break;
            }
            if (check(TokenKind::Star)) {
                isMemPtr = true;
                break;
            }
        }
        cursor_ = saved;
        return isMemPtr;
    };

    std::vector<DeclaratorChunk> innerChunks;
    bool hasGrouped = false;
    if (looksLikeGroupedDeclarator()) {
        hasGrouped = true;
        advance(); // '('
        if (!parseDeclarator(outName, innerChunks, allowName, allowAbstract, true, outVariadic)) {
            return false;
        }
        if (!expect(TokenKind::RParen, ")")) {
            return false;
        }
    } else if (allowName) {
        if (check(TokenKind::Identifier) && current().lexeme == "operator") {
            if (!parseOperatorName(outName)) {
                return false;
            }
        } else if (check(TokenKind::Identifier)) {
            const size_t savedQual = cursor_;
            std::string qualName = advance().lexeme;
            if (check(TokenKind::ColonColon) && (peekToken(1).kind == TokenKind::Identifier || peekToken(1).kind == TokenKind::Tilde)) {
                bool sawTilde = false;
                while (match(TokenKind::ColonColon)) {
                    if (match(TokenKind::Tilde)) {
                        sawTilde = true;
                    }
                    if (check(TokenKind::Identifier) && current().lexeme == "operator") {
                        std::string opName;
                        if (!parseOperatorName(opName)) {
                            cursor_ = savedQual;
                            outName = advance().lexeme;
                            break;
                        }
                        qualName.append("::");
                        qualName.append(opName);
                        break;
                    }
                    if (!check(TokenKind::Identifier)) {
                        break;
                    }
                    qualName.append("::");
                    if (sawTilde) {
                        qualName.push_back('~');
                        sawTilde = false;
                    }
                    qualName.append(advance().lexeme);
                }
                if (check(TokenKind::LParen) || check(TokenKind::Equal) || check(TokenKind::Semicolon)
                    || check(TokenKind::LBrace) || check(TokenKind::LBracket)) {
                    outName = std::move(qualName);
                } else {
                    cursor_ = savedQual;
                    outName = advance().lexeme;
                }
            } else {
                outName = std::move(qualName);
            }
        } else if (!allowAbstract) {
            reportError(DiagnosticId::ExpectedToken, current().location, "declarator identifier");
            return false;
        }
    }

    std::vector<DeclaratorChunk> postfixChunks;
    const bool enableFuncSuffix = allowFuncSuffix || hasGrouped;
    while (true) {
        if (match(TokenKind::LBracket)) {
            DeclaratorChunk arr;
            arr.kind = DeclaratorChunkKind::Array;
            if (!check(TokenKind::RBracket)) {
                if (check(TokenKind::IntLiteral) && peekToken(1).kind == TokenKind::RBracket) {
                    arr.arrayLength = static_cast<uint64_t>(advance().intValue);
                } else if (check(TokenKind::Identifier) && peekToken(1).kind == TokenKind::RBracket) {
                    arr.arrayLengthParam = advance().lexeme;
                } else {
                    Expr* lenExpr = parseExpression();
                    if (lenExpr == nullptr) {
                        return false;
                    }
                    arr.arrayLengthExpr = lenExpr;
                    if (const auto* il = dynamic_cast<const IntLiteralExpr*>(lenExpr)) {
                        arr.arrayLength = static_cast<uint64_t>(il->value);
                    }
                }
            }
            if (!expect(TokenKind::RBracket, "]")) {
                return false;
            }
            postfixChunks.push_back(std::move(arr));
            continue;
        }
        if (enableFuncSuffix && check(TokenKind::LParen)) {
            const size_t savedFn = cursor_;
            const bool oldProbe = silentProbe_;
            if (allowName) {
                silentProbe_ = true;
            }
            advance(); // '('
            DeclaratorChunk fn;
            fn.kind = DeclaratorChunkKind::Function;
            const bool okParams = parseParamList(fn.params, true, true, &fn.isVariadic);
            silentProbe_ = oldProbe;
            if (!okParams) {
                if (allowName) {
                    cursor_ = savedFn;
                    break;
                }
                return false;
            }
            while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile) || check(TokenKind::KwNoexcept)
                || check(TokenKind::Amp) || check(TokenKind::AmpAmp)) {
                if (match(TokenKind::KwConst)) {
                    fn.quals.isConst = true;
                } else if (match(TokenKind::KwVolatile)) {
                    fn.quals.isVolatile = true;
                } else if (check(TokenKind::KwNoexcept)) {
                    if (!parseNoexceptSpecifier(fn.isNoexcept, &fn.noexceptExpr)) {
                        return false;
                    }
                } else if (match(TokenKind::AmpAmp)) {
                    fn.refQual = RefQualifier::RValue;
                } else if (match(TokenKind::Amp)) {
                    fn.refQual = RefQualifier::LValue;
                }
            }
            if (match(TokenKind::Arrow)) {
                fn.hasTrailingReturn = true;
                if (!parseTypeId(fn.trailingReturn)) {
                    return false;
                }
            }
            postfixChunks.push_back(std::move(fn));
            continue;
        }
        break;
    }

    for (const DeclaratorChunk& pc : prefixChunks) {
        outChunks.push_back(pc);
    }
    for (auto it = postfixChunks.rbegin(); it != postfixChunks.rend(); ++it) {
        outChunks.push_back(std::move(*it));
    }
    for (DeclaratorChunk& ic : innerChunks) {
        outChunks.push_back(std::move(ic));
    }
    return true;
}

void Parser::applyDeclaratorChunks(Type& baseType, const std::vector<DeclaratorChunk>& chunks)
{
    if (chunks.empty()) {
        return;
    }
    QualType qt = baseType.canonicalType;
    if (!qt.isValid()) {
        qt = context_.types().internLegacyType(baseType);
    }

    for (const DeclaratorChunk& ch : chunks) {
        switch (ch.kind) {
        case DeclaratorChunkKind::Pointer:
            if (baseType.pointerDepth == 0) {
                baseType.isPointeeConst = baseType.isConst;
                baseType.isPointeeVolatile = baseType.isVolatile;
            }
            qt = context_.types().getPointerTo(qt, ch.quals);
            ++baseType.pointerDepth;
            baseType.isReference = false;
            baseType.isRvalueRef = false;
            baseType.isConst = ch.quals.isConst;
            baseType.isVolatile = ch.quals.isVolatile;
            break;
        case DeclaratorChunkKind::LValueRef:
            qt = context_.types().getLValueRefTo(qt);
            baseType.isReference = true;
            baseType.isRvalueRef = false;
            break;
        case DeclaratorChunkKind::RValueRef:
            qt = context_.types().getRValueRefTo(qt);
            baseType.isReference = true;
            baseType.isRvalueRef = true;
            break;
        case DeclaratorChunkKind::MemberPointer: {
            const QualType clsQt = context_.types().getRecordType(ch.memberClass);
            qt = context_.types().getMemberPointerTo(clsQt, qt, ch.quals);
            baseType.base = BaseTypeKind::MemberPointer;
            baseType.structName = ch.memberClass;
            baseType.isConst = ch.quals.isConst;
            baseType.isVolatile = ch.quals.isVolatile;
            break;
        }
        case DeclaratorChunkKind::Array:
            qt = context_.types().getArrayOf(qt, ch.arrayLength, ch.arrayLengthParam);
            baseType.arrayLength = ch.arrayLength;
            baseType.isUnboundedArray = (ch.arrayLength == 0 && ch.arrayLengthParam.empty() && ch.arrayLengthExpr == nullptr);
            baseType.arrayLengthParam = ch.arrayLengthParam;
            baseType.arrayLengthExpr = ch.arrayLengthExpr;
            break;
        case DeclaratorChunkKind::Function: {
            QualType retQt = qt;
            if (ch.hasTrailingReturn) {
                retQt = ch.trailingReturn.canonicalType.isValid()
                    ? ch.trailingReturn.canonicalType
                    : context_.types().internLegacyType(ch.trailingReturn);
            }
            std::vector<QualType> pQts;
            pQts.reserve(ch.params.size());
            for (const ParamDecl& p : ch.params) {
                QualType pqt = p.richType.canonicalType.isValid()
                    ? p.richType.canonicalType
                    : context_.types().internLegacyType(p.richType);
                pQts.push_back(pqt);
            }
            qt = context_.types().getFunctionType(retQt, std::move(pQts), ch.isVariadic, ch.isNoexcept, ch.quals, ch.refQual);
            baseType.base = BaseTypeKind::Function;
            break;
        }
        }
    }
    baseType.canonicalType = qt;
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

    match(TokenKind::ColonColon);

    if (!check(TokenKind::Identifier)) {
        reportError(DiagnosticId::ExpectedToken, current().location, "identifier");
        return false;
    }

    std::string segName;
    if (check(TokenKind::Identifier) && current().lexeme == "operator") {
        if (!parseOperatorName(segName)) {
            return false;
        }
    } else {
        segName = advance().lexeme;
    }
    std::vector<Type> segArgs;
    bool segHasArgs = false;

    auto hasTopLevelLogicalOp = [](const Expr* e) -> bool {
        const auto* bin = dynamic_cast<const BinaryExpr*>(e);
        return bin != nullptr && (bin->op == BinaryOp::LogicalAnd || bin->op == BinaryOp::LogicalOr);
    };

    auto maybeParseTemplateArgs = [&](std::vector<Type>& dstArgs, bool& outHadArgs, bool& outUsedExprArg) -> bool {
        outHadArgs = false;
        outUsedExprArg = false;
        if (!check(TokenKind::Less)) {
            return true;
        }
        const size_t saved = cursor_;
        const bool savedPendingGreater = pendingRightAngle_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        advance(); // '<'
        if (matchTemplateGreater()) {
            silentProbe_ = oldProbe;
            outHadArgs = true;
            return true;
        }
        struct ScopedBoolFlag {
            bool& flag;
            bool savedVal;
            ScopedBoolFlag(bool& f, bool v)
                : flag(f)
                , savedVal(f)
            {
                flag = v;
            }
            ~ScopedBoolFlag()
            {
                flag = savedVal;
            }
        };
        auto atArgBoundary = [&]() -> bool {
            return check(TokenKind::Comma) || check(TokenKind::Greater)
                || check(TokenKind::ShiftRight) || check(TokenKind::Ellipsis) || pendingRightAngle_;
        };
        while (true) {
            const size_t argStart = cursor_;
            const bool argPending = pendingRightAngle_;
            Type arg;
            bool parsedArg = false;
            // Support simple integer/boolean non-type template arguments (`true`, `false`, `123`) when not part of a larger expression.
            if (check(TokenKind::KwTrue) || check(TokenKind::KwFalse) || check(TokenKind::IntLiteral)) {
                const Token tok = advance();
                if (atArgBoundary()) {
                    arg.base = BaseTypeKind::TemplateParam;
                    arg.structName = (tok.kind == TokenKind::KwTrue)
                        ? "true"
                        : (tok.kind == TokenKind::KwFalse ? "false" : std::to_string(tok.intValue));
                    parsedArg = true;
                } else {
                    cursor_ = argStart;
                    pendingRightAngle_ = argPending;
                }
            }
            if (!parsedArg && parseTypeId(arg) && atArgBoundary()) {
                parsedArg = true;
            }
            if (!parsedArg) {
                cursor_ = argStart;
                pendingRightAngle_ = argPending;
                arg = Type { };
                Expr* nttp = nullptr;
                {
                    ScopedBoolFlag tmplExprGuard(parsingTemplateArgExpr_, true);
                    nttp = parseLogicalOr();
                }
                if (nttp == nullptr || !atArgBoundary()) {
                    cursor_ = saved;
                    pendingRightAngle_ = savedPendingGreater;
                    dstArgs.clear();
                    silentProbe_ = oldProbe;
                    return false;
                }
                arg.base = BaseTypeKind::TemplateParam;
                arg.nonTypeExpr = nttp;
                outUsedExprArg = true;
            }
            if (match(TokenKind::Ellipsis)) {
                arg.isPackExpansion = true;
            }
            dstArgs.push_back(std::move(arg));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!matchTemplateGreater()) {
            cursor_ = saved;
            pendingRightAngle_ = savedPendingGreater;
            dstArgs.clear();
            silentProbe_ = oldProbe;
            return false;
        }
        silentProbe_ = oldProbe;
        outHadArgs = true;
        return true;
    };

    auto tryAttachSegmentArgs = [&](const std::string& name, std::vector<Type>& dstArgs, bool& dstHasArgs, bool forceTemplate = false) {
        if (!check(TokenKind::Less)) {
            return;
        }
        const size_t saved = cursor_;
        const bool savedPendingGreater = pendingRightAngle_;
        std::vector<Type> candidateArgs;
        bool candHadArgs = false;
        bool usedExprArg = false;
        const bool isKnownSeg = forceTemplate
            || std::find(knownTypeNames_.begin(), knownTypeNames_.end(), name) != knownTypeNames_.end()
            || std::find(knownConceptNames_.begin(), knownConceptNames_.end(), name) != knownConceptNames_.end()
            || std::find(knownFuncTemplateNames_.begin(), knownFuncTemplateNames_.end(), name) != knownFuncTemplateNames_.end();
        const bool okTemplateArgs = maybeParseTemplateArgs(candidateArgs, candHadArgs, usedExprArg);
        const bool hasLogicalTop = usedExprArg
            && std::any_of(candidateArgs.begin(), candidateArgs.end(), [&](const Type& a) {
                   return a.nonTypeExpr != nullptr && hasTopLevelLogicalOp(a.nonTypeExpr);
               });
        const bool followOk = forceTemplate
            || check(TokenKind::ColonColon)
            || isKnownSeg
            || (usedExprArg
                    ? (!hasLogicalTop && check(TokenKind::LParen))
                    : (check(TokenKind::LParen) || check(TokenKind::Identifier) || check(TokenKind::KwAuto)
                          || check(TokenKind::Star) || check(TokenKind::Amp) || check(TokenKind::AmpAmp)
                          || check(TokenKind::Ellipsis) || check(TokenKind::Comma) || check(TokenKind::Greater)
                          || check(TokenKind::ShiftRight) || check(TokenKind::RParen) || check(TokenKind::Semicolon)
                          || check(TokenKind::PipePipe) || check(TokenKind::Question)
                          || check(TokenKind::Colon) || check(TokenKind::EqualEqual) || check(TokenKind::BangEqual)
                          || check(TokenKind::LBrace)));
        if (okTemplateArgs && followOk) {
            dstArgs = std::move(candidateArgs);
            dstHasArgs = candHadArgs;
        } else {
            cursor_ = saved;
            pendingRightAngle_ = savedPendingGreater;
        }
    };

    tryAttachSegmentArgs(segName, segArgs, segHasArgs, false);

    while (match(TokenKind::ColonColon)) {
        outScopes.push_back(std::move(segName));
        outScopeArgs.push_back(std::move(segArgs));
        if (outScopeHasArgs != nullptr) {
            outScopeHasArgs->push_back(segHasArgs);
        }
        segArgs.clear();
        segHasArgs = false;
        const bool hasTemplateKw = match(TokenKind::KwTemplate);
        if (check(TokenKind::Identifier) && current().lexeme == "operator") {
            if (!parseOperatorName(segName)) {
                return false;
            }
        } else if (check(TokenKind::Identifier)) {
            segName = advance().lexeme;
        } else {
            reportError(DiagnosticId::ExpectedToken, current().location, "qualified identifier");
            return false;
        }
        tryAttachSegmentArgs(segName, segArgs, segHasArgs, hasTemplateKw);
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
    if (nestingDepth_ >= TranslationLimits::kMaxParserNestingDepth) {
        // [ISO/IEC 14882:2024 Annex B] Enforce maximum nested compound statement depth.
        reportError(DiagnosticId::VerifierFailure, startLoc, "translation limit exceeded: nesting depth");
        return nullptr;
    }
    struct NestingDepthGuard {
        uint32_t& depth;
        explicit NestingDepthGuard(uint32_t& d)
            : depth(d)
        {
            ++depth;
        }
        ~NestingDepthGuard()
        {
            --depth;
        }
    } depthGuard(nestingDepth_);
    if (!expect(TokenKind::LBrace, "{")) {
        return nullptr;
    }

    auto* block = context_.create<CompoundStmt>();
    block->location = startLoc;
    localTypeScopes_.emplace_back();

    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        Stmt* stmt = parseStatement();
        if (stmt == nullptr) {
            localTypeScopes_.pop_back();
            return nullptr;
        }
        block->statements.push_back(stmt);
    }

    localTypeScopes_.pop_back();
    if (!expect(TokenKind::RBrace, "}")) {
        return nullptr;
    }
    return block;
}

bool Parser::looksLikeDeclaration()
{
    if (check(TokenKind::KwTypename)) {
        const size_t saved = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        Type dummy;
        const bool okType = parseType(dummy);
        const bool isDeclFollow = okType
            && (check(TokenKind::Identifier) || check(TokenKind::Star)
                || check(TokenKind::Amp) || check(TokenKind::AmpAmp));
        silentProbe_ = oldProbe;
        cursor_ = saved;
        return isDeclFollow;
    }
    if (check(TokenKind::KwStatic) || check(TokenKind::KwConstexpr) || check(TokenKind::KwConstinit)
        || check(TokenKind::KwThreadLocal) || check(TokenKind::KwAlignas) || check(TokenKind::KwConst)
        || check(TokenKind::KwVolatile) || check(TokenKind::KwStruct) || check(TokenKind::KwClass)
        || check(TokenKind::KwUnion) || check(TokenKind::KwEnum) || check(TokenKind::KwDecltype)
        || (check(TokenKind::Identifier) && current().lexeme == "register")
        || (check(TokenKind::KwAuto) && peekToken(1).kind != TokenKind::LParen && peekToken(1).kind != TokenKind::LBrace)
        || (check(TokenKind::KwVoid)
            && (peekToken(1).kind == TokenKind::Star
                || (peekToken(1).kind == TokenKind::LParen && peekToken(2).kind == TokenKind::Star)))) {
        return true;
    }
    if (check(TokenKind::KwStruct) || check(TokenKind::KwClass) || check(TokenKind::KwUnion)) {
        return true;
    }
    if (check(TokenKind::KwInt) || check(TokenKind::KwLong) || check(TokenKind::KwShort)
        || check(TokenKind::KwChar) || check(TokenKind::KwChar8) || check(TokenKind::KwChar16)
        || check(TokenKind::KwChar32) || check(TokenKind::KwWchar) || check(TokenKind::KwSigned)
        || check(TokenKind::KwUnsigned) || check(TokenKind::KwBool) || check(TokenKind::KwFloat)
        || check(TokenKind::KwDouble)) {
        // Distinguish functional cast expression `int(2.5);` from declaration `int (*fp)(int);` / `int (C::*fp)(int);` / `int x;`.
        if (peekToken(1).kind == TokenKind::LParen && peekToken(2).kind != TokenKind::Star
            && peekToken(2).kind != TokenKind::Amp && peekToken(2).kind != TokenKind::AmpAmp) {
            size_t look = 2;
            if (peekToken(look).kind == TokenKind::ColonColon) {
                ++look;
            }
            bool isPmf = false;
            while (peekToken(look).kind == TokenKind::Identifier
                && peekToken(look + 1).kind == TokenKind::ColonColon) {
                look += 2;
                if (peekToken(look).kind == TokenKind::Star) {
                    isPmf = true;
                    break;
                }
            }
            return isPmf;
        }
        return true;
    }
    if (!check(TokenKind::Identifier) && !(check(TokenKind::ColonColon) && peekToken(1).kind == TokenKind::Identifier)) {
        return false;
    }
    const size_t saved = cursor_;
    const bool oldProbe = silentProbe_;
    silentProbe_ = true;
    Type dummy;
    const bool parsedType = parseType(dummy);
    bool isDeclFollow = false;
    if (parsedType) {
        const bool isKnownT = std::find(knownTypeNames_.begin(), knownTypeNames_.end(), dummy.structName) != knownTypeNames_.end();
        if (check(TokenKind::Identifier)) {
            isDeclFollow = true;
        } else if (isKnownT && (check(TokenKind::Star) || check(TokenKind::Amp) || check(TokenKind::AmpAmp))) {
            isDeclFollow = true;
        } else if (isKnownT && check(TokenKind::LParen)
            && (peekToken(1).kind == TokenKind::Star || peekToken(1).kind == TokenKind::Amp
                || peekToken(1).kind == TokenKind::AmpAmp)) {
            int depth = 0;
            size_t scan = cursor_;
            while (scan < tokens_.size()) {
                if (tokens_[scan].kind == TokenKind::LParen) {
                    ++depth;
                } else if (tokens_[scan].kind == TokenKind::RParen) {
                    --depth;
                    if (depth == 0) {
                        ++scan;
                        break;
                    }
                }
                ++scan;
            }
            if (scan < tokens_.size()
                && (tokens_[scan].kind == TokenKind::LBracket || tokens_[scan].kind == TokenKind::LParen
                    || tokens_[scan].kind == TokenKind::Equal)) {
                isDeclFollow = true;
            }
        }
    }
    silentProbe_ = oldProbe;
    cursor_ = saved;
    return isDeclFollow;
}

Stmt* Parser::parseStatement()
{
    if (check(TokenKind::LBracket) && peekToken(1).kind == TokenKind::LBracket
        && peekToken(2).kind == TokenKind::Identifier && peekToken(2).lexeme == "assume"
        && peekToken(3).kind == TokenKind::LParen) {
        const SourceLocation loc = current().location;
        advance(); // '['
        advance(); // '['
        advance(); // "assume"
        advance(); // '('
        Expr* cond = parseCommaExpression();
        if (cond == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        if (check(TokenKind::Ellipsis)) {
            // [ISO/IEC 14882:2024 §9.12.3] Reject pack expansion on [[assume(...)]] attributes.
            reportError(DiagnosticId::ExpectedToken, current().location, "non-pack assume attribute");
            return nullptr;
        }
        if (!expect(TokenKind::RBracket, "]") || !expect(TokenKind::RBracket, "]") || !expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        auto* as = context_.create<AssumeStmt>();
        as->location = loc;
        as->condition = cond;
        return as;
    }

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

    if (check(TokenKind::KwUsing)) {
        TypeAliasDecl* alias = nullptr;
        UsingDecl* ud = nullptr;
        if (!parseUsingDeclOrAlias(nullptr, true, &alias, &ud)) {
            return nullptr;
        }
        if (ud != nullptr) {
            return ud;
        }
        if (alias != nullptr) {
            auto* aliasStmt = context_.create<UsingDecl>();
            aliasStmt->location = alias->location;
            aliasStmt->isTypeAlias = true;
            aliasStmt->name = alias->name;
            aliasStmt->aliasTarget = alias->targetType;
            aliasStmt->enclosingNamespaces = namespaceStack_;
            return aliasStmt;
        }
        auto* empty = context_.create<CompoundStmt>();
        empty->location = current().location;
        return empty;
    }

    if (match(TokenKind::KwExtern)) {
        // [ISO/IEC 14882:2024 §6.5] Parse and register block-local extern function prototypes.
        const SourceLocation extLoc = tokens_[cursor_ - 1].location;
        LinkageKind extLink = currentFunctionLinkage_;
        if (check(TokenKind::StringLiteral)) {
            if (current().lexeme == "C") {
                extLink = LinkageKind::ExternC;
            }
            advance();
        }
        const size_t savedExt = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        Type retT;
        std::string fnName;
        std::vector<DeclaratorChunk> chunks;
        const bool okDecl = parseType(retT) && parseDeclarator(fnName, chunks, true, false, true);
        silentProbe_ = oldProbe;
        if (okDecl && !chunks.empty() && chunks.back().kind == DeclaratorChunkKind::Function
            && check(TokenKind::Semicolon)) {
            DeclaratorChunk fnChunk = std::move(chunks.back());
            chunks.pop_back();
            if (fnChunk.hasTrailingReturn) {
                retT = fnChunk.trailingReturn;
            } else if (!chunks.empty()) {
                applyDeclaratorChunks(retT, chunks);
            }
            advance(); // ';'
            auto* fn = context_.create<FunctionDecl>();
            fn->location = extLoc;
            fn->name = std::move(fnName);
            fn->qualifiedName = (extLink == LinkageKind::ExternC) ? fn->name : qualifyName(fn->name);
            fn->returnRichType = retT;
            fn->returnType = retT.toTypeKind();
            fn->linkage = extLink;
            fn->isDeclarationOnly = true;
            fn->isNoexcept = fnChunk.isNoexcept;
            fn->noexceptExpr = fnChunk.noexceptExpr;
            fn->isVariadic = fnChunk.isVariadic;
            fn->scopeNamespaces = namespaceStack_;
            fn->params = std::move(fnChunk.params);
            pendingFunctions_.push_back(fn);
            auto* empty = context_.create<CompoundStmt>();
            empty->location = extLoc;
            return empty;
        }
        cursor_ = savedExt;
        while (!check(TokenKind::Semicolon) && !check(TokenKind::EndOfFile)) {
            advance();
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        auto* empty = context_.create<CompoundStmt>();
        empty->location = extLoc;
        return empty;
    }

    if (check(TokenKind::KwTypedef)) {
        TypeAliasDecl* alias = parseTypedefDecl(nullptr);
        if (alias == nullptr) {
            return nullptr;
        }
        auto* empty = context_.create<CompoundStmt>();
        empty->location = alias->location;
        return empty;
    }

    if (check(TokenKind::KwEnum)) {
        const bool isEnumDefOrOpaque = peekToken(1).kind == TokenKind::LBrace
            || peekToken(1).kind == TokenKind::KwClass
            || peekToken(1).kind == TokenKind::KwStruct
            || (peekToken(1).kind == TokenKind::Identifier
                && (peekToken(2).kind == TokenKind::LBrace
                    || peekToken(2).kind == TokenKind::Colon
                    || peekToken(2).kind == TokenKind::Semicolon));
        if (isEnumDefOrOpaque) {
            EnumDecl* ed = parseEnumDecl();
            if (ed == nullptr) {
                return nullptr;
            }
            auto* empty = context_.create<CompoundStmt>();
            empty->location = ed->location;
            return empty;
        }
    }

    if (check(TokenKind::KwStruct) || check(TokenKind::KwClass) || check(TokenKind::KwUnion)) {
        const bool isClass = check(TokenKind::KwClass);
        const bool isUnion = check(TokenKind::KwUnion);
        const size_t saved = cursor_;
        advance();
        bool dummyPacked = false;
        parseAttributes(dummyPacked);
        uint64_t dummyAlign = 0;
        if (check(TokenKind::KwAlignas) && !parseAlignas(dummyAlign)) {
            return nullptr;
        }
        if (check(TokenKind::LBrace)
            || (check(TokenKind::Identifier)
                && (peekToken(1).kind == TokenKind::LBrace || peekToken(1).kind == TokenKind::Semicolon
                    || peekToken(1).kind == TokenKind::Colon || peekToken(1).kind == TokenKind::KwFinal
                    || peekToken(1).kind == TokenKind::KwAlignas))) {
            cursor_ = saved;
            const std::string localTag = "__local_" + std::to_string(localClassCounter_++);
            namespaceStack_.push_back(localTag);
            StructDecl* localSd = parseStructDecl(isClass, isUnion, false);
            namespaceStack_.pop_back();
            if (localSd == nullptr) {
                return nullptr;
            }
            if (!localTypeScopes_.empty() && !localSd->name.empty()) {
                localTypeScopes_.back()[localSd->name] = localSd->qualifiedName;
            }
            pendingStructs_.push_back(localSd);
            if (match(TokenKind::Semicolon)) {
                auto* empty = context_.create<CompoundStmt>();
                empty->location = localSd->location;
                return empty;
            }
            // [ISO/IEC 14882:2024 §9.3] Parse inline variable declarator after local class definition.
            auto* decl = context_.create<VarDeclStmt>();
            decl->location = current().location;
            decl->richType.base = BaseTypeKind::Struct;
            decl->richType.structName = localSd->qualifiedName;
            decl->richType.canonicalType = context_.types().getRecordType(localSd->qualifiedName);
            std::vector<DeclaratorChunk> chunks;
            if (!parseDeclarator(decl->name, chunks, true, false, false)) {
                return nullptr;
            }
            applyDeclaratorChunks(decl->richType, chunks);
            decl->type = decl->richType.toTypeKind();
            if (match(TokenKind::Equal)) {
                if (match(TokenKind::LBrace)) {
                    decl->hasBraceInit = true;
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
                        decl->initValues.push_back(elem);
                        if (!match(TokenKind::Comma)) {
                            break;
                        }
                    }
                    if (!expect(TokenKind::RBrace, "}")) {
                        return nullptr;
                    }
                } else {
                    decl->initializer = parseExpression();
                    if (decl->initializer == nullptr) {
                        return nullptr;
                    }
                }
            } else if (match(TokenKind::LBrace)) {
                decl->hasBraceInit = true;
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
                    decl->initValues.push_back(elem);
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
                if (!expect(TokenKind::RBrace, "}")) {
                    return nullptr;
                }
            } else if (match(TokenKind::LParen)) {
                while (!check(TokenKind::RParen) && !check(TokenKind::EndOfFile)) {
                    Expr* arg = parseExpression();
                    if (arg == nullptr) {
                        return nullptr;
                    }
                    decl->initValues.push_back(arg);
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
                if (!expect(TokenKind::RParen, ")")) {
                    return nullptr;
                }
            }
            if (!expect(TokenKind::Semicolon, ";")) {
                return nullptr;
            }
            return decl;
        }
        cursor_ = saved;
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
            ret->value = parseCommaExpression();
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
            cret->value = parseCommaExpression();
            if (cret->value == nullptr) {
                return nullptr;
            }
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return cret;
    }

    struct KnownTypeScopeGuard {
        std::vector<std::string>& names; ///< Active parser type-name list.
        size_t savedSize; ///< Entry size restored on scope exit.
        ~KnownTypeScopeGuard()
        {
            if (names.size() > savedSize) {
                names.resize(savedSize);
            }
        }
    };

    auto parseInitAliasStmt = [&]() -> Stmt* {
        // [ISO/IEC 14882:2024 §8.5.1] Init-statements accept alias-declarations, not using-directives (P2360R0).
        TypeAliasDecl* alias = nullptr;
        UsingDecl* ud = nullptr;
        if (!parseUsingDeclOrAlias(nullptr, true, &alias, &ud)) {
            return nullptr;
        }
        if (alias == nullptr || ud != nullptr) {
            reportError(DiagnosticId::ExpectedToken, current().location, "=");
            return nullptr;
        }
        auto* aliasStmt = context_.create<UsingDecl>();
        aliasStmt->location = alias->location;
        aliasStmt->isTypeAlias = true;
        aliasStmt->name = alias->name;
        aliasStmt->aliasTarget = alias->targetType;
        aliasStmt->enclosingNamespaces = namespaceStack_;
        return aliasStmt;
    };

    auto parseConditionDecl = [&](Stmt*& outDecl, Expr*& outRef) -> bool {
        auto* condDecl = context_.create<VarDeclStmt>();
        condDecl->location = current().location;
        if (!parseType(condDecl->richType)) {
            return false;
        }
        std::vector<DeclaratorChunk> chunks;
        if (!parseDeclarator(condDecl->name, chunks, true, false, false)) {
            return false;
        }
        applyDeclaratorChunks(condDecl->richType, chunks);
        condDecl->type = condDecl->richType.toTypeKind();
        if (match(TokenKind::Equal)) {
            condDecl->initializer = parseExpression();
            if (condDecl->initializer == nullptr) {
                return false;
            }
        } else if (match(TokenKind::LBrace)) {
            condDecl->hasBraceInit = true;
            while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                Expr* elem = parseExpression();
                if (elem == nullptr) {
                    return false;
                }
                condDecl->initValues.push_back(elem);
                condDecl->initDesignators.emplace_back();
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
            if (!expect(TokenKind::RBrace, "}")) {
                return false;
            }
        } else {
            return false;
        }
        outDecl = condDecl;
        auto* ref = context_.create<DeclRefExpr>();
        ref->location = condDecl->location;
        ref->name = condDecl->name;
        outRef = ref;
        return true;
    };

    auto parseConditionOrInit = [&](Stmt*& outOuterInit, Stmt*& outInit, Expr*& outCond) -> bool {
        outOuterInit = nullptr;
        outInit = nullptr;
        outCond = nullptr;
        auto parseConditionAfterInit = [&](Stmt* initStmt) -> bool {
            const size_t savedAfterInit = cursor_;
            if (looksLikeDeclaration()) {
                const bool oldProbe = silentProbe_;
                silentProbe_ = true;
                Stmt* condDecl = nullptr;
                Expr* condRef = nullptr;
                const bool okDecl = parseConditionDecl(condDecl, condRef);
                silentProbe_ = oldProbe;
                if (okDecl && check(TokenKind::RParen)) {
                    outOuterInit = initStmt;
                    outInit = condDecl;
                    outCond = condRef;
                    return true;
                }
                cursor_ = savedAfterInit;
            }
            outInit = initStmt;
            outCond = parseCommaExpression();
            return outCond != nullptr;
        };
        if (match(TokenKind::Semicolon)) {
            outCond = parseCommaExpression();
            return outCond != nullptr;
        }
        if (check(TokenKind::KwUsing)) {
            Stmt* aliasStmt = parseInitAliasStmt();
            if (aliasStmt == nullptr) {
                return false;
            }
            return parseConditionAfterInit(aliasStmt);
        }
        const size_t savedCond = cursor_;
        if (looksLikeDeclaration()) {
            const bool oldProbe = silentProbe_;
            silentProbe_ = true;
            Stmt* initDecl = parseVarDeclStmt();
            silentProbe_ = oldProbe;
            if (initDecl != nullptr) {
                return parseConditionAfterInit(initDecl);
            }
            cursor_ = savedCond;
            // Condition declaration without trailing semicolon: `if (int* p = get())`.
            return parseConditionDecl(outInit, outCond);
        }

        Expr* first = parseCommaExpression();
        if (first == nullptr) {
            return false;
        }
        if (match(TokenKind::Semicolon)) {
            auto* es = context_.create<ExprStmt>();
            es->location = first->location;
            es->expr = first;
            return parseConditionAfterInit(es);
        }
        outCond = first;
        return true;
    };

    // [ISO/IEC 14882:2024 §8.5.2] Selection statements: if [!] consteval, if constexpr, or if ([init;] cond).
    if (match(TokenKind::KwIf)) {
        const SourceLocation ifLoc = tokens_[cursor_ - 1].location;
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
                ic->runtimeBranch = parseCompoundStmt();
                if (ic->runtimeBranch == nullptr) {
                    return nullptr;
                }
            }
            return ic;
        }
        KnownTypeScopeGuard ifTypeGuard { knownTypeNames_, knownTypeNames_.size() };
        auto* ifStmt = context_.create<IfStmt>();
        ifStmt->location = ifLoc;
        ifStmt->isConstexpr = match(TokenKind::KwConstexpr);
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        Stmt* outerInit = nullptr;
        if (!parseConditionOrInit(outerInit, ifStmt->init, ifStmt->condition) || !expect(TokenKind::RParen, ")")) {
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
        if (outerInit != nullptr) {
            auto* wrap = context_.create<CompoundStmt>();
            wrap->location = ifLoc;
            wrap->statements.push_back(outerInit);
            wrap->statements.push_back(ifStmt);
            return wrap;
        }
        return ifStmt;
    }

    // [ISO/IEC 14882:2024 §14] Structured exception handling try { ... } catch (...) { ... }.
    if (match(TokenKind::KwTry)) {
        auto* ts = context_.create<TryStmt>();
        ts->location = tokens_[cursor_ - 1].location;
        ts->tryBody = parseCompoundStmt();
        if (ts->tryBody == nullptr || !parseCatchClauses(ts->catches)) {
            return nullptr;
        }
        return ts;
    }

    // [ISO/IEC 14882:2024 §8.5.2] Switch selection statement with optional init-statement.
    if (match(TokenKind::KwSwitch)) {
        KnownTypeScopeGuard switchTypeGuard { knownTypeNames_, knownTypeNames_.size() };
        auto* sw = context_.create<SwitchStmt>();
        sw->location = tokens_[cursor_ - 1].location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        Stmt* outerInit = nullptr;
        if (!parseConditionOrInit(outerInit, sw->init, sw->condition)
            || !expect(TokenKind::RParen, ")")
            || !expect(TokenKind::LBrace, "{")) {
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
                } else {
                    sw->leadingStmts.push_back(s);
                }
            }
        }
        if (!expect(TokenKind::RBrace, "}")) {
            return nullptr;
        }
        if (outerInit != nullptr) {
            auto* wrap = context_.create<CompoundStmt>();
            wrap->location = sw->location;
            wrap->statements.push_back(outerInit);
            wrap->statements.push_back(sw);
            return wrap;
        }
        return sw;
    }

    // [ISO/IEC 14882:2024 §8.6.3] Do-while iteration statement.
    if (match(TokenKind::KwDo)) {
        auto* dw = context_.create<DoWhileStmt>();
        dw->location = tokens_[cursor_ - 1].location;
        dw->body = parseStatement();
        if (dw->body == nullptr || !expect(TokenKind::KwWhile, "while") || !expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        dw->condition = parseCommaExpression();
        if (dw->condition == nullptr || !expect(TokenKind::RParen, ")") || !expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return dw;
    }

    // [ISO/IEC 14882:2024 §8.6.2] While loop statement with optional condition declaration.
    if (match(TokenKind::KwWhile)) {
        const SourceLocation whileLoc = tokens_[cursor_ - 1].location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        if (looksLikeDeclaration()) {
            const SourceLocation declLoc = current().location;
            Type condType;
            if (!parseType(condType)) {
                return nullptr;
            }
            std::string condName;
            std::vector<DeclaratorChunk> condChunks;
            if (!parseDeclarator(condName, condChunks, true, false, false)) {
                return nullptr;
            }
            applyDeclaratorChunks(condType, condChunks);
            auto* condDecl = context_.create<VarDeclStmt>();
            condDecl->location = declLoc;
            condDecl->name = condName;
            condDecl->richType = condType;
            condDecl->type = condType.toTypeKind();
            if (match(TokenKind::Equal)) {
                condDecl->initializer = parseExpression();
                if (condDecl->initializer == nullptr) {
                    return nullptr;
                }
            } else if (match(TokenKind::LBrace)) {
                condDecl->hasBraceInit = true;
                while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                    Expr* elem = parseExpression();
                    if (elem == nullptr) {
                        return nullptr;
                    }
                    condDecl->initValues.push_back(elem);
                    condDecl->initDesignators.emplace_back();
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
                if (!expect(TokenKind::RBrace, "}")) {
                    return nullptr;
                }
            } else {
                reportError(DiagnosticId::ExpectedToken, current().location, "=");
                return nullptr;
            }
            if (!expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            Stmt* origBody = parseStatement();
            if (origBody == nullptr) {
                return nullptr;
            }
            auto* condRef = context_.create<DeclRefExpr>();
            condRef->location = declLoc;
            condRef->name = condName;
            auto* notCond = context_.create<UnaryExpr>();
            notCond->location = declLoc;
            notCond->op = UnaryOp::LogicalNot;
            notCond->operand = condRef;
            auto* brk = context_.create<BreakStmt>();
            brk->location = declLoc;
            auto* checkIf = context_.create<IfStmt>();
            checkIf->location = declLoc;
            checkIf->condition = notCond;
            checkIf->thenBranch = brk;
            auto* wrap = context_.create<CompoundStmt>();
            wrap->location = whileLoc;
            wrap->statements.push_back(condDecl);
            wrap->statements.push_back(checkIf);
            wrap->statements.push_back(origBody);
            auto* alwaysTrue = context_.create<BoolLiteralExpr>();
            alwaysTrue->location = whileLoc;
            alwaysTrue->value = true;
            auto* ws = context_.create<WhileStmt>();
            ws->location = whileLoc;
            ws->condition = alwaysTrue;
            ws->body = wrap;
            return ws;
        }
        auto* ws = context_.create<WhileStmt>();
        ws->location = whileLoc;
        ws->condition = parseCommaExpression();
        if (ws->condition == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        ws->body = parseStatement();
        if (ws->body == nullptr) {
            return nullptr;
        }
        return ws;
    }

    // [ISO/IEC 14882:2024 §8.6.4, §8.6.5] Classic and range-based for loop statements with init-statement.
    if (match(TokenKind::KwFor)) {
        KnownTypeScopeGuard forTypeGuard { knownTypeNames_, knownTypeNames_.size() };
        const SourceLocation forLoc = tokens_[cursor_ - 1].location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto tryParseRangeFor = [&](Stmt* initStmt) -> RangeForStmt* {
            const size_t saved = cursor_;
            const bool oldProbe = silentProbe_;
            silentProbe_ = true;
            Type probeType;
            const bool gotType = parseType(probeType);
            std::string probeName;
            std::vector<std::string> bindingNames;
            bool gotBinding = false;
            if (gotType && probeType.base == BaseTypeKind::Auto && match(TokenKind::LBracket)) {
                while (check(TokenKind::Identifier)) {
                    bindingNames.push_back(advance().lexeme);
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
                gotBinding = !bindingNames.empty() && match(TokenKind::RBracket);
            } else if (gotType && check(TokenKind::Identifier)) {
                probeName = advance().lexeme;
                gotBinding = true;
            }
            const bool isRangeFor = gotBinding && match(TokenKind::Colon);
            silentProbe_ = oldProbe;
            if (!isRangeFor) {
                cursor_ = saved;
                return nullptr;
            }
            auto* rf = context_.create<RangeForStmt>();
            rf->location = forLoc;
            rf->init = initStmt;
            rf->varType = probeType;
            rf->varName = std::move(probeName);
            rf->bindingNames = std::move(bindingNames);
            rf->isRef = probeType.isReference;
            rf->rangeExpr = parseCommaExpression();
            if (rf->rangeExpr == nullptr || !expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            rf->body = parseStatement();
            if (rf->body == nullptr) {
                return nullptr;
            }
            return rf;
        };

        if (!check(TokenKind::Semicolon)) {
            if (RangeForStmt* rf = tryParseRangeFor(nullptr)) {
                return rf;
            }
        }
        Stmt* initStmt = nullptr;
        if (!match(TokenKind::Semicolon)) {
            if (check(TokenKind::KwUsing)) {
                initStmt = parseInitAliasStmt();
            } else if (looksLikeDeclaration()) {
                initStmt = parseVarDeclStmt();
            } else {
                auto* initExpr = context_.create<ExprStmt>();
                initExpr->location = current().location;
                initExpr->expr = parseCommaExpression();
                if (initExpr->expr == nullptr || !expect(TokenKind::Semicolon, ";")) {
                    return nullptr;
                }
                initStmt = initExpr;
            }
            if (initStmt == nullptr) {
                return nullptr;
            }
            if (!check(TokenKind::Semicolon)) {
                if (RangeForStmt* rf = tryParseRangeFor(initStmt)) {
                    return rf;
                }
            }
        }
        auto* fs = context_.create<ForStmt>();
        fs->location = forLoc;
        fs->init = initStmt;
        if (!check(TokenKind::Semicolon)) {
            fs->condition = parseCommaExpression();
            if (fs->condition == nullptr) {
                return nullptr;
            }
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        if (!check(TokenKind::RParen)) {
            fs->increment = parseCommaExpression();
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
        gs->location = tokens_[cursor_ - 1].location;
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
        bs->location = tokens_[cursor_ - 1].location;
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return bs;
    }

    if (match(TokenKind::KwContinue)) {
        auto* cs = context_.create<ContinueStmt>();
        cs->location = tokens_[cursor_ - 1].location;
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
    exprStmt->expr = parseCommaExpression();
    if (exprStmt->expr == nullptr) {
        return nullptr;
    }
    if (!expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return exprStmt;
}

Stmt* Parser::parseStructuredBindingStmt(bool isStatic, bool isThreadLocal)
{
    auto* sb = context_.create<StructuredBindingStmt>();
    sb->location = current().location;
    sb->isStatic = isStatic;
    sb->isThreadLocal = isThreadLocal;
    if (!parseType(sb->declType)) {
        return nullptr;
    }
    if (!expect(TokenKind::LBracket, "[")) {
        return nullptr;
    }
    while (!check(TokenKind::RBracket) && !check(TokenKind::EndOfFile)) {
        if (!check(TokenKind::Identifier)) {
            reportError(DiagnosticId::ExpectedToken, current().location, "structured binding identifier");
            return nullptr;
        }
        sb->names.push_back(advance().lexeme);
        if (!match(TokenKind::Comma)) {
            break;
        }
    }
    if (sb->names.empty()) {
        reportError(DiagnosticId::ExpectedToken, current().location, "structured binding identifier");
        return nullptr;
    }
    if (!expect(TokenKind::RBracket, "]")) {
        return nullptr;
    }
    if (match(TokenKind::Equal) || match(TokenKind::LBrace) || match(TokenKind::LParen)) {
        const TokenKind openTok = tokens_[cursor_ - 1].kind;
        sb->initializer = parseExpression();
        if (sb->initializer == nullptr) {
            return nullptr;
        }
        if (openTok == TokenKind::LBrace && !expect(TokenKind::RBrace, "}")) {
            return nullptr;
        }
        if (openTok == TokenKind::LParen && !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
    } else {
        reportError(DiagnosticId::ExpectedToken, current().location, "=");
        return nullptr;
    }
    if (!expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return sb;
}

Stmt* Parser::parseVarDeclStmt(
    bool isStatic,
    bool isConstexpr,
    bool isConstinit,
    bool isThreadLocal,
    uint64_t alignAsBytes)
{
    const SourceLocation startLoc = current().location;
    while (check(TokenKind::KwStatic) || check(TokenKind::KwConstexpr) || check(TokenKind::KwConstinit)
        || check(TokenKind::KwThreadLocal) || check(TokenKind::KwAlignas)
        || (check(TokenKind::Identifier) && current().lexeme == "register")) {
        if (match(TokenKind::KwStatic)) {
            isStatic = true;
        } else if (match(TokenKind::KwConstexpr)) {
            isConstexpr = true;
        } else if (match(TokenKind::KwConstinit)) {
            isConstinit = true;
        } else if (match(TokenKind::KwThreadLocal)) {
            isThreadLocal = true;
        } else if (check(TokenKind::Identifier) && current().lexeme == "register") {
            advance();
        } else if (!parseAlignas(alignAsBytes)) {
            return nullptr;
        }
    }

    // Check for C++17/23 structured binding: [cv] auto [&/&&] [id0, id1, ...] = expr;.
    {
        const size_t savedBind = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        Type probeAuto;
        const bool isSb = parseType(probeAuto) && probeAuto.base == BaseTypeKind::Auto && check(TokenKind::LBracket);
        silentProbe_ = oldProbe;
        cursor_ = savedBind;
        if (isSb) {
            return parseStructuredBindingStmt(isStatic, isThreadLocal);
        }
    }

    auto* decl = context_.create<VarDeclStmt>();
    decl->location = startLoc;
    decl->isStatic = isStatic;
    decl->isConstexpr = isConstexpr;
    decl->isConstinit = isConstinit;
    decl->isThreadLocal = isThreadLocal;
    decl->alignAsBytes = alignAsBytes;

    if (!parseType(decl->richType)) {
        return nullptr;
    }

    std::vector<DeclaratorChunk> chunks;
    if (!parseDeclarator(decl->name, chunks, true, false, false)) {
        return nullptr;
    }
    applyDeclaratorChunks(decl->richType, chunks);
    decl->type = decl->richType.toTypeKind();

    // Parse optional GNU register asm binding: register uint64_t r10 asm("r10") = val;
    if (match(TokenKind::KwAsm)) {
        if (!expect(TokenKind::LParen, "(") || !check(TokenKind::StringLiteral)) {
            reportError(DiagnosticId::InvalidInlineAsm, current().location, "register asm binding");
            return nullptr;
        }
        decl->asmRegister = advance().lexeme;
        if (!expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
    }

    if (match(TokenKind::Equal)) {
        if (match(TokenKind::LBrace)) {
            while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                std::string desig;
                if (match(TokenKind::Dot)) {
                    if (!check(TokenKind::Identifier)) {
                        reportError(DiagnosticId::ExpectedToken, current().location, "field designator");
                        return nullptr;
                    }
                    desig = advance().lexeme;
                    if (!match(TokenKind::Equal) && !check(TokenKind::LBrace)) {
                        reportError(DiagnosticId::ExpectedToken, current().location, "=");
                        return nullptr;
                    }
                }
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
                decl->initValues.push_back(elem);
                decl->initDesignators.push_back(std::move(desig));
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
            decl->hasBraceInit = true;
            if (!expect(TokenKind::RBrace, "}")) {
                return nullptr;
            }
            bool hasPackElem = false;
            for (const Expr* iv : decl->initValues) {
                if (dynamic_cast<const PackExpansionExpr*>(iv) != nullptr) {
                    hasPackElem = true;
                    break;
                }
            }
            if (!hasPackElem && decl->richType.arrayLength == 0 && !decl->initValues.empty()
                && decl->richType.canonicalType.isValid()
                && context_.types().kindOf(decl->richType.canonicalType) == TypeNodeKind::Array) {
                decl->richType.arrayLength = decl->initValues.size();
                if (decl->richType.canonicalType.isValid()
                    && context_.types().kindOf(decl->richType.canonicalType) == TypeNodeKind::Array) {
                    const QualType elemQt = context_.types().nodeOf(decl->richType.canonicalType.id).elementType;
                    decl->richType.canonicalType = context_.types().getArrayOf(elemQt, decl->richType.arrayLength);
                } else if (decl->richType.canonicalType.isValid()) {
                    decl->richType.canonicalType = context_.types().getArrayOf(
                        decl->richType.canonicalType, decl->richType.arrayLength, decl->richType.arrayLengthParam);
                }
            }
        } else {
            decl->initializer = parseExpression();
            if (decl->initializer == nullptr) {
                return nullptr;
            }
            if (auto* strLit = dynamic_cast<StringLiteralExpr*>(decl->initializer);
                strLit != nullptr && decl->richType.arrayLength == 0 && decl->richType.arrayLengthParam.empty()
                && decl->richType.arrayLengthExpr == nullptr && decl->richType.canonicalType.isValid()
                && context_.types().kindOf(decl->richType.canonicalType) == TypeNodeKind::Array) {
                // [ISO/IEC 14882:2024 §9.4.3] Deduce char array bound from string literal initializer.
                decl->richType.arrayLength = strLit->value.size() + 1u;
                const QualType elemQt = context_.types().nodeOf(decl->richType.canonicalType.id).elementType;
                decl->richType.canonicalType = context_.types().getArrayOf(elemQt, decl->richType.arrayLength);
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
        decl->hasBraceInit = true;
        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            std::string desig;
            if (match(TokenKind::Dot)) {
                if (!check(TokenKind::Identifier)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "field designator");
                    return nullptr;
                }
                desig = advance().lexeme;
                if (!match(TokenKind::Equal) && !check(TokenKind::LBrace)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "=");
                    return nullptr;
                }
            }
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
            decl->initValues.push_back(elem);
            decl->initDesignators.push_back(std::move(desig));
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

    std::vector<std::pair<std::string, size_t>> namedOperands;
    size_t operandIndex = 0;
    auto parseOperandList = [&](std::vector<AsmOperand>& outList) -> bool {
        if (check(TokenKind::Colon) || check(TokenKind::ColonColon) || check(TokenKind::RParen)) {
            return true;
        }
        while (true) {
            if (match(TokenKind::LBracket)) {
                if (!check(TokenKind::Identifier)) {
                    reportError(DiagnosticId::InvalidInlineAsm, current().location, "operand name");
                    return false;
                }
                namedOperands.emplace_back(advance().lexeme, operandIndex);
                if (!expect(TokenKind::RBracket, "]")) {
                    return false;
                }
            }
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
            ++operandIndex;
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        return true;
    };

    auto parseClobbers = [&]() {
        while (check(TokenKind::StringLiteral)) {
            stmt->clobbers.push_back(advance().lexeme);
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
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
                parseClobbers();
            }
        } else if (match(TokenKind::ColonColon)) {
            parseClobbers();
        }
    } else if (match(TokenKind::ColonColon)) {
        if (match(TokenKind::Colon)) {
            parseClobbers();
        } else {
            if (!parseOperandList(stmt->inputs)) {
                return nullptr;
            }
            if (match(TokenKind::Colon)) {
                parseClobbers();
            }
        }
    }

    // Rewrite GNU named operand references (%[name]) to numeric operand indices (%N).
    for (const auto& [opName, opIdx] : namedOperands) {
        const std::string needle = "%[" + opName + "]";
        const std::string repl = "%" + std::to_string(opIdx);
        size_t pos = 0;
        while ((pos = stmt->asmTemplate.find(needle, pos)) != std::string::npos) {
            stmt->asmTemplate.replace(pos, needle.size(), repl);
            pos += repl.size();
        }
    }

    if (!expect(TokenKind::RParen, ")") || !expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return stmt;
}

Expr* Parser::parseCommaExpression()
{
    Expr* lhs = parseExpression();
    if (lhs == nullptr) {
        return nullptr;
    }
    while (match(TokenKind::Comma)) {
        const SourceLocation loc = tokens_[cursor_ - 1].location;
        Expr* rhs = parseExpression();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* comma = context_.create<BinaryExpr>();
        comma->location = loc;
        comma->op = BinaryOp::Comma;
        comma->lhs = lhs;
        comma->rhs = rhs;
        lhs = comma;
    }
    return lhs;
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
    if (tokenToAssignOp(current().kind, assignOp) && peekToken(1).kind != TokenKind::Ellipsis) {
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
        Expr* elseExpr = parseAssignment();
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
    while (check(TokenKind::PipePipe) && peekToken(1).kind != TokenKind::Ellipsis) {
        const SourceLocation loc = advance().location;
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
    while (check(TokenKind::AmpAmp) && peekToken(1).kind != TokenKind::Ellipsis) {
        const SourceLocation loc = advance().location;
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

    while (check(TokenKind::Pipe) && peekToken(1).kind != TokenKind::Ellipsis) {
        advance();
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

    while (check(TokenKind::Caret) && peekToken(1).kind != TokenKind::Ellipsis) {
        advance();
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

    while (check(TokenKind::Amp) && peekToken(1).kind != TokenKind::Ellipsis) {
        advance();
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

    while ((check(TokenKind::EqualEqual) || check(TokenKind::BangEqual)) && peekToken(1).kind != TokenKind::Ellipsis) {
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
    Expr* lhs = parseThreeWay();
    if (lhs == nullptr) {
        return nullptr;
    }

    while ((check(TokenKind::Less) || check(TokenKind::LessEqual)
               || (!parsingTemplateArgExpr_ && check(TokenKind::Greater)) || check(TokenKind::GreaterEqual))
        && peekToken(1).kind != TokenKind::Ellipsis) {
        const Token opTok = advance();
        Expr* rhs = parseThreeWay();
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

Expr* Parser::parseThreeWay()
{
    Expr* lhs = parseShift();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(TokenKind::Spaceship) && peekToken(1).kind != TokenKind::Ellipsis) {
        const Token opTok = advance();
        Expr* rhs = parseShift();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op = BinaryOp::Spaceship;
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

    while ((check(TokenKind::ShiftLeft) || (!parsingTemplateArgExpr_ && check(TokenKind::ShiftRight)))
        && peekToken(1).kind != TokenKind::Ellipsis) {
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

    while ((check(TokenKind::Plus) || check(TokenKind::Minus)) && peekToken(1).kind != TokenKind::Ellipsis) {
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
    Expr* lhs = parsePmExpr();
    if (lhs == nullptr) {
        return nullptr;
    }

    // [ISO/IEC 14882:2024 §7.6.5] Multiplicative operators bind tighter than additive operators.
    while ((check(TokenKind::Star) || check(TokenKind::Slash) || check(TokenKind::Percent))
        && peekToken(1).kind != TokenKind::Ellipsis) {
        const Token opTok = advance();
        Expr* rhs = parsePmExpr();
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

Expr* Parser::parsePmExpr()
{
    Expr* lhs = parseUnary();
    if (lhs == nullptr) {
        return nullptr;
    }

    while ((check(TokenKind::DotStar) || check(TokenKind::ArrowStar))
        && peekToken(1).kind != TokenKind::Ellipsis) {
        const Token opTok = advance();
        Expr* rhs = parseUnary();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op = (opTok.kind == TokenKind::DotStar) ? BinaryOp::DotStar : BinaryOp::ArrowStar;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

bool Parser::peekFoldOp(BinaryOp& outOp) const
{
    if (tokenToAssignOp(current().kind, outOp)) {
        return true;
    }
    switch (current().kind) {
    case TokenKind::Plus:
        outOp = BinaryOp::Add;
        return true;
    case TokenKind::Minus:
        outOp = BinaryOp::Sub;
        return true;
    case TokenKind::Star:
        outOp = BinaryOp::Mul;
        return true;
    case TokenKind::Slash:
        outOp = BinaryOp::Div;
        return true;
    case TokenKind::Percent:
        outOp = BinaryOp::Mod;
        return true;
    case TokenKind::Amp:
        outOp = BinaryOp::BitAnd;
        return true;
    case TokenKind::Pipe:
        outOp = BinaryOp::BitOr;
        return true;
    case TokenKind::Caret:
        outOp = BinaryOp::BitXor;
        return true;
    case TokenKind::ShiftLeft:
        outOp = BinaryOp::Shl;
        return true;
    case TokenKind::ShiftRight:
        outOp = BinaryOp::Shr;
        return true;
    case TokenKind::EqualEqual:
        outOp = BinaryOp::Eq;
        return true;
    case TokenKind::BangEqual:
        outOp = BinaryOp::Ne;
        return true;
    case TokenKind::Less:
        outOp = BinaryOp::Lt;
        return true;
    case TokenKind::LessEqual:
        outOp = BinaryOp::Le;
        return true;
    case TokenKind::Greater:
        outOp = BinaryOp::Gt;
        return true;
    case TokenKind::GreaterEqual:
        outOp = BinaryOp::Ge;
        return true;
    case TokenKind::AmpAmp:
        outOp = BinaryOp::LogicalAnd;
        return true;
    case TokenKind::PipePipe:
        outOp = BinaryOp::LogicalOr;
        return true;
    case TokenKind::Comma:
        outOp = BinaryOp::Comma;
        return true;
    case TokenKind::DotStar:
        outOp = BinaryOp::DotStar;
        return true;
    case TokenKind::ArrowStar:
        outOp = BinaryOp::ArrowStar;
        return true;
    default:
        return false;
    }
}

bool Parser::consumeFoldOp(BinaryOp& outOp)
{
    if (!peekFoldOp(outOp)) {
        return false;
    }
    advance();
    return true;
}

Expr* Parser::parseUnary()
{
    if (check(TokenKind::Identifier) && (current().lexeme == "__real__" || current().lexeme == "__imag__")) {
        advance();
        return parseUnary();
    }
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
        if (check(TokenKind::LParen)) {
            const size_t savedPlace = cursor_;
            const bool oldProbe = silentProbe_;
            silentProbe_ = true;
            advance(); // '('
            Expr* placeExpr = parseExpression();
            bool okExtra = (placeExpr != nullptr);
            while (okExtra && match(TokenKind::Comma)) {
                Expr* extraPlace = parseExpression();
                if (extraPlace == nullptr) {
                    okExtra = false;
                }
            }
            Type candType;
            const bool okPlace = okExtra && match(TokenKind::RParen) && parseType(candType);
            silentProbe_ = oldProbe;
            if (okPlace) {
                ne->placementAddr = placeExpr;
                ne->allocType = std::move(candType);
            } else {
                cursor_ = savedPlace;
                if (!parseType(ne->allocType)) {
                    return nullptr;
                }
            }
        } else if (!parseType(ne->allocType)) {
            return nullptr;
        }
        if (match(TokenKind::LBracket)) {
            ne->isArray = true;
            ne->arrayCount = parseExpression();
            if (ne->arrayCount == nullptr || !expect(TokenKind::RBracket, "]")) {
                return nullptr;
            }
            if (match(TokenKind::LParen)) {
                if (!expect(TokenKind::RParen, ")")) {
                    return nullptr;
                }
                ne->hasValueInit = true;
            } else if (match(TokenKind::LBrace)) {
                ne->hasValueInit = true;
                while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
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
                if (!expect(TokenKind::RBrace, "}")) {
                    return nullptr;
                }
            }
        } else if (match(TokenKind::LParen)) {
            // Leave LParen flow untouched; wrap array canonicalType below.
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
            } else {
                ne->hasValueInit = true;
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

    if (check(TokenKind::Plus) || check(TokenKind::Minus) || check(TokenKind::Tilde)
        || check(TokenKind::Bang) || check(TokenKind::Amp) || check(TokenKind::Star)) {
        const Token opTok = advance();
        Expr* operand = parseUnary();
        if (operand == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<UnaryExpr>();
        expr->location = opTok.location;
        if (opTok.kind == TokenKind::Plus) {
            expr->op = UnaryOp::Plus;
        } else if (opTok.kind == TokenKind::Minus) {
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
        if (parseTypeId(queryType) && match(TokenKind::RParen)) {
            silentProbe_ = oldProbe;
            tid->isType = true;
            tid->queryType = queryType;
            return tid;
        }
        silentProbe_ = oldProbe;
        cursor_ = saved;
        tid->isType = false;
        tid->queryExpr = parseCommaExpression();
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
            && parseTypeId(queryType) && match(TokenKind::RParen)) {
            silentProbe_ = oldProbe;
            sz->isType = true;
            sz->queryType = queryType;
            return sz;
        }
        silentProbe_ = oldProbe;
        cursor_ = saved;
        sz->isType = false;
        sz->queryExpr = parseCommaExpression();
        if (sz->queryExpr == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return sz;
    }

    if (match(TokenKind::KwNoexcept)) {
        // [ISO/IEC 14882:2024 §7.6.2.7] Unevaluated noexcept(expr) unary operator.
        const SourceLocation loc = tokens_[cursor_ - 1].location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* nx = context_.create<NoexceptExpr>();
        nx->location = loc;
        nx->operand = parseExpression();
        if (nx->operand == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return nx;
    }

    if (match(TokenKind::KwAlignof)) {
        const SourceLocation loc = current().location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* al = context_.create<AlignofExpr>();
        al->location = loc;
        if (!parseTypeId(al->queryType) || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return al;
    }

    if (check(TokenKind::Identifier)) {
        const std::string_view tname = current().lexeme;
        TypeTraitKind traitKind = TypeTraitKind::IsTrivial;
        bool isTrait = true;
        bool isBinary = false;
        bool isVariadic = false;
        if (tname == "__is_trivial") {
            traitKind = TypeTraitKind::IsTrivial;
        } else if (tname == "__is_trivially_copyable") {
            traitKind = TypeTraitKind::IsTriviallyCopyable;
        } else if (tname == "__is_pod") {
            traitKind = TypeTraitKind::IsPod;
        } else if (tname == "__is_standard_layout") {
            traitKind = TypeTraitKind::IsStandardLayout;
        } else if (tname == "__is_class") {
            traitKind = TypeTraitKind::IsClass;
        } else if (tname == "__is_union") {
            traitKind = TypeTraitKind::IsUnion;
        } else if (tname == "__is_enum") {
            traitKind = TypeTraitKind::IsEnum;
        } else if (tname == "__is_scoped_enum") {
            traitKind = TypeTraitKind::IsScopedEnum;
        } else if (tname == "__is_empty") {
            traitKind = TypeTraitKind::IsEmpty;
        } else if (tname == "__is_polymorphic") {
            traitKind = TypeTraitKind::IsPolymorphic;
        } else if (tname == "__is_abstract") {
            traitKind = TypeTraitKind::IsAbstract;
        } else if (tname == "__is_final") {
            traitKind = TypeTraitKind::IsFinal;
        } else if (tname == "__is_aggregate") {
            traitKind = TypeTraitKind::IsAggregate;
        } else if (tname == "__has_virtual_destructor") {
            traitKind = TypeTraitKind::HasVirtualDestructor;
        } else if (tname == "__is_base_of") {
            traitKind = TypeTraitKind::IsBaseOf;
            isBinary = true;
        } else if (tname == "__is_trivially_constructible") {
            traitKind = TypeTraitKind::IsTriviallyConstructible;
            isVariadic = true;
        } else if (tname == "__is_trivially_assignable") {
            traitKind = TypeTraitKind::IsTriviallyAssignable;
            isBinary = true;
        } else if (tname == "__is_trivially_destructible") {
            traitKind = TypeTraitKind::IsTriviallyDestructible;
        } else if (tname == "__has_unique_object_representations") {
            traitKind = TypeTraitKind::HasUniqueObjectRepresentations;
        } else if (tname == "__is_layout_compatible") {
            traitKind = TypeTraitKind::IsLayoutCompatible;
            isBinary = true;
        } else if (tname == "__is_pointer_interconvertible_base_of") {
            traitKind = TypeTraitKind::IsPointerInterconvertibleBaseOf;
            isBinary = true;
        } else if (tname == "__builtin_is_implicit_lifetime") {
            traitKind = TypeTraitKind::IsImplicitLifetime;
        } else if (tname == "__reference_constructs_from_temporary") {
            traitKind = TypeTraitKind::ReferenceConstructsFromTemporary;
            isBinary = true;
        } else if (tname == "__reference_converts_from_temporary") {
            traitKind = TypeTraitKind::ReferenceConvertsFromTemporary;
            isBinary = true;
        } else if (tname == "__is_function") {
            traitKind = TypeTraitKind::IsFunction;
        } else {
            isTrait = false;
        }
        if (isTrait) {
            const SourceLocation loc = advance().location;
            if (!expect(TokenKind::LParen, "(")) {
                return nullptr;
            }
            auto* tt = context_.create<TypeTraitExpr>();
            tt->location = loc;
            tt->kind = traitKind;
            tt->hasRhsType = isBinary;
            if (!parseTypeId(tt->lhsType)) {
                return nullptr;
            }
            if (isBinary && (!expect(TokenKind::Comma, ",") || !parseTypeId(tt->rhsType))) {
                return nullptr;
            }
            if (isVariadic) {
                while (match(TokenKind::Comma)) {
                    Type extraArg;
                    if (!parseTypeId(extraArg)) {
                        return nullptr;
                    }
                    if (match(TokenKind::Ellipsis)) {
                        extraArg.isPackExpansion = true;
                    }
                    tt->extraArgs.push_back(std::move(extraArg));
                }
            }
            if (!expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            return tt;
        }
    }

    if (check(TokenKind::Identifier) && current().lexeme == "__builtin_bit_cast") {
        // [ISO/IEC 14882:2024 §22.15.3] Parse __builtin_bit_cast(ToType, fromExpr).
        const SourceLocation loc = advance().location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* cast = context_.create<CastExpr>();
        cast->location = loc;
        cast->kind = CastKind::BitCast;
        if (!parseTypeId(cast->targetType) || !expect(TokenKind::Comma, ",")) {
            return nullptr;
        }
        cast->expr = parseExpression();
        if (cast->expr == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return cast;
    }

    if (check(TokenKind::Identifier) && current().lexeme == "__builtin_offsetof") {
        const SourceLocation loc = advance().location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* off = context_.create<OffsetofExpr>();
        off->location = loc;
        if (!parseTypeId(off->targetType) || !expect(TokenKind::Comma, ",")) {
            return nullptr;
        }
        if (!check(TokenKind::Identifier)) {
            reportError(DiagnosticId::ExpectedToken, current().location, "member name");
            return nullptr;
        }
        off->memberPath.push_back(advance().lexeme);
        while (match(TokenKind::Dot)) {
            if (!check(TokenKind::Identifier)) {
                reportError(DiagnosticId::ExpectedToken, current().location, "member name");
                return nullptr;
            }
            off->memberPath.push_back(advance().lexeme);
        }
        if (!expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return off;
    }

    if (check(TokenKind::Identifier)
        && (current().lexeme == "__builtin_va_start" || current().lexeme == "__builtin_va_end"
            || current().lexeme == "__builtin_va_copy" || current().lexeme == "__builtin_va_arg")) {
        const SourceLocation loc = advance().location;
        const std::string& bname = tokens_[cursor_ - 1].lexeme;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto* va = context_.create<BuiltinVaExpr>();
        va->location = loc;
        if (bname == "__builtin_va_start") {
            va->kind = VaBuiltinKind::Start;
        } else if (bname == "__builtin_va_end") {
            va->kind = VaBuiltinKind::End;
        } else if (bname == "__builtin_va_copy") {
            va->kind = VaBuiltinKind::Copy;
        } else {
            va->kind = VaBuiltinKind::Arg;
        }
        va->listExpr = parseAssignment();
        if (va->listExpr == nullptr) {
            return nullptr;
        }
        if (va->kind == VaBuiltinKind::Start || va->kind == VaBuiltinKind::Copy) {
            if (!expect(TokenKind::Comma, ",")) {
                return nullptr;
            }
            va->secondExpr = parseAssignment();
            if (va->secondExpr == nullptr) {
                return nullptr;
            }
        } else if (va->kind == VaBuiltinKind::Arg) {
            if (!expect(TokenKind::Comma, ",") || !parseTypeId(va->targetType)) {
                return nullptr;
            }
        }
        if (!expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return va;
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
            const bool matchedCast = parseTypeId(targetType) && match(TokenKind::RParen);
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

    const bool canInvokeExpr = dynamic_cast<const IntLiteralExpr*>(expr) == nullptr
        && dynamic_cast<const FloatLiteralExpr*>(expr) == nullptr
        && dynamic_cast<const BoolLiteralExpr*>(expr) == nullptr
        && dynamic_cast<const NullLiteralExpr*>(expr) == nullptr
        && dynamic_cast<const StringLiteralExpr*>(expr) == nullptr;

    while (true) {
        if (canInvokeExpr && match(TokenKind::LParen)) {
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
            const SourceLocation loc = tokens_[cursor_ - 1].location;
            auto* sub = context_.create<SubscriptExpr>();
            sub->location = loc;
            sub->base = expr;
            if (!check(TokenKind::RBracket)) {
                while (true) {
                    Expr* idx = parseExpression();
                    if (idx == nullptr) {
                        return nullptr;
                    }
                    if (match(TokenKind::Ellipsis)) {
                        auto* pack = context_.create<PackExpansionExpr>();
                        pack->location = idx->location;
                        pack->pattern = idx;
                        idx = pack;
                    }
                    sub->indices.push_back(idx);
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
            }
            if (!expect(TokenKind::RBracket, "]")) {
                return nullptr;
            }
            sub->index = sub->indices.empty() ? nullptr : sub->indices[0];
            expr = sub;
            continue;
        }

        if (check(TokenKind::Dot) || check(TokenKind::Arrow)) {
            const Token opTok = advance();
            auto* mem = context_.create<MemberExpr>();
            mem->location = opTok.location;
            mem->base = expr;
            mem->isArrow = (opTok.kind == TokenKind::Arrow);

            match(TokenKind::KwTemplate);
            if (match(TokenKind::Tilde)) {
                if (!check(TokenKind::Identifier)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "destructor identifier");
                    return nullptr;
                }
                mem->memberName = "~" + advance().lexeme;
            } else if (check(TokenKind::Identifier) && current().lexeme == "operator") {
                if (!parseOperatorName(mem->memberName)) {
                    return nullptr;
                }
            } else if (check(TokenKind::Identifier) || check(TokenKind::ColonColon)) {
                std::vector<std::string> scopes;
                std::vector<std::vector<Type>> scopeArgs;
                std::string mName;
                std::vector<Type> mArgs;
                if (!parseQualifiedName(scopes, scopeArgs, mName, mArgs)) {
                    return nullptr;
                }
                std::string fullMember;
                for (const std::string& sc : scopes) {
                    fullMember.append(sc);
                    fullMember.append("::");
                }
                fullMember.append(mName);
                mem->memberName = std::move(fullMember);
                if (!mArgs.empty()) {
                    mem->templateArgs = std::move(mArgs);
                    mem->hasTemplateArgs = true;
                }
            } else {
                reportError(DiagnosticId::ExpectedToken, current().location, "member name");
                return nullptr;
            }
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
    while (check(TokenKind::Identifier) && current().lexeme == "__extension__") {
        advance();
    }
    // [ISO/IEC 14882:2024 §7.6.1.1] Named casts are postfix-expressions supporting trailing [i], ., ->, ().
    if (check(TokenKind::KwStaticCast) || check(TokenKind::KwReinterpretCast)
        || check(TokenKind::KwConstCast) || check(TokenKind::KwDynamicCast)) {
        const Token castTok = advance();
        if (!expect(TokenKind::Less, "<")) {
            return nullptr;
        }
        Type targetType;
        if (!parseTypeId(targetType)) {
            return nullptr;
        }
        if (!expect(TokenKind::Greater, ">") || !expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        Expr* inner = parseCommaExpression();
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
    if (check(TokenKind::IntLiteral)) {
        const Token tok = advance();
        auto* lit = context_.create<IntLiteralExpr>();
        lit->location = tok.location;
        lit->value = tok.intValue;
        lit->isUnsigned = tok.isUnsigned;
        lit->isLongLong = tok.isLongLong;
        const uint64_t uval = static_cast<uint64_t>(tok.intValue);
        lit->is64Bit = tok.isLong || (!tok.isUnsigned && (tok.intValue > std::numeric_limits<int32_t>::max() || tok.intValue < std::numeric_limits<int32_t>::min()))
            || (tok.isUnsigned && uval > std::numeric_limits<uint32_t>::max());
        if (!tok.udlSuffix.empty()) {
            // [ISO/IEC 14882:2024 §5.13.8] Rewrite integer user-defined literal to operator""suffix call.
            lit->isUnsigned = true;
            lit->isLongLong = true;
            lit->is64Bit = true;
            auto* call = context_.create<CallExpr>();
            call->location = tok.location;
            call->callee = "operator\"\"" + tok.udlSuffix;
            call->args.push_back(lit);
            return call;
        }
        return lit;
    }

    if (check(TokenKind::FloatLiteral)) {
        const Token tok = advance();
        auto* lit = context_.create<FloatLiteralExpr>();
        lit->location = tok.location;
        lit->value = tok.floatValue;
        lit->isFloat32 = tok.isFloat32;
        if (!tok.udlSuffix.empty()) {
            // [ISO/IEC 14882:2024 §5.13.8] Rewrite floating-point UDL to operator""suffix call.
            lit->isFloat32 = false;
            lit->richType.base = BaseTypeKind::LongDouble;
            auto* call = context_.create<CallExpr>();
            call->location = tok.location;
            call->callee = "operator\"\"" + tok.udlSuffix;
            call->args.push_back(lit);
            return call;
        }
        return lit;
    }

    if (check(TokenKind::CharLiteral)) {
        const Token tok = advance();
        auto* lit = context_.create<IntLiteralExpr>();
        lit->location = tok.location;
        lit->value = tok.intValue;
        lit->is64Bit = false;
        // [ISO/IEC 14882:2024 §5.13.3] Map literal encoding prefix to its C++23 character type.
        switch (tok.encoding) {
        case LiteralEncoding::Utf8:
            lit->isUnsigned = true;
            lit->richType.base = BaseTypeKind::Char8;
            break;
        case LiteralEncoding::Utf16:
            lit->isUnsigned = true;
            lit->richType.base = BaseTypeKind::Char16;
            break;
        case LiteralEncoding::Utf32:
            lit->isUnsigned = true;
            lit->richType.base = BaseTypeKind::Char32;
            break;
        case LiteralEncoding::Wide:
            lit->isUnsigned = false;
            lit->richType.base = BaseTypeKind::Wchar;
            break;
        case LiteralEncoding::Ordinary:
            lit->isUnsigned = false;
            lit->richType.base = BaseTypeKind::Int8;
            break;
        }
        if (!tok.udlSuffix.empty()) {
            auto* call = context_.create<CallExpr>();
            call->location = tok.location;
            call->callee = "operator\"\"" + tok.udlSuffix;
            call->args.push_back(lit);
            return call;
        }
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
        std::string udlSuffix = first.udlSuffix;
        std::string combined = first.lexeme;
        LiteralEncoding litEnc = first.encoding;
        while (check(TokenKind::StringLiteral)) {
            const Token nextStr = advance();
            if (!nextStr.udlSuffix.empty()) {
                if (udlSuffix.empty()) {
                    udlSuffix = nextStr.udlSuffix;
                } else if (udlSuffix != nextStr.udlSuffix) {
                    reportError(DiagnosticId::ExpectedToken, nextStr.location, "matching UDL suffix");
                    return nullptr;
                }
            }
            if (litEnc == LiteralEncoding::Ordinary && nextStr.encoding != LiteralEncoding::Ordinary) {
                litEnc = nextStr.encoding;
            }
            combined.append(nextStr.lexeme);
        }
        auto* lit = context_.create<StringLiteralExpr>();
        lit->location = first.location;
        lit->value = std::move(combined);
        lit->encodingKind = static_cast<uint8_t>(litEnc);
        if (!udlSuffix.empty()) {
            // [ISO/IEC 14882:2024 §5.13.8] Rewrite string UDL to operator""suffix(ptr, len) call.
            auto* lenLit = context_.create<IntLiteralExpr>();
            lenLit->location = first.location;
            lenLit->value = static_cast<int64_t>(lit->value.size());
            lenLit->isUnsigned = true;
            lenLit->is64Bit = true;
            auto* call = context_.create<CallExpr>();
            call->location = first.location;
            call->callee = "operator\"\"" + udlSuffix;
            call->args.push_back(lit);
            call->args.push_back(lenLit);
            return call;
        }
        return lit;
    }

    if (check(TokenKind::KwThis)) {
        const Token tok = advance();
        auto* t = context_.create<ThisExpr>();
        t->location = tok.location;
        return t;
    }

    if (match(TokenKind::KwAuto)) {
        const SourceLocation loc = tokens_[cursor_ - 1].location;
        const bool isBraced = match(TokenKind::LBrace);
        if (!isBraced && !expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        const TokenKind closeKind = isBraced ? TokenKind::RBrace : TokenKind::RParen;
        const char* closeDetail = isBraced ? "}" : ")";
        if (check(closeKind)) {
            reportError(DiagnosticId::ExpectedExpression, current().location, "auto decay-copy operand");
            return nullptr;
        }
        Expr* operand = parseExpression();
        if (operand == nullptr || !expect(closeKind, closeDetail)) {
            return nullptr;
        }
        auto* ad = context_.create<AutoDecayExpr>();
        ad->location = loc;
        ad->operand = operand;
        ad->isBraced = isBraced;
        return ad;
    }

    if (check(TokenKind::KwBool) || check(TokenKind::KwChar) || check(TokenKind::KwChar8)
        || check(TokenKind::KwChar16) || check(TokenKind::KwChar32) || check(TokenKind::KwWchar)
        || check(TokenKind::KwShort) || check(TokenKind::KwInt) || check(TokenKind::KwLong)
        || check(TokenKind::KwSigned) || check(TokenKind::KwUnsigned) || check(TokenKind::KwFloat)
        || check(TokenKind::KwDouble)) {
        const SourceLocation loc = current().location;
        Type castType;
        if (!parseType(castType)) {
            return nullptr;
        }
        const bool isBraced = match(TokenKind::LBrace);
        if (!isBraced && !expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        const TokenKind closeKind = isBraced ? TokenKind::RBrace : TokenKind::RParen;
        const char* closeDetail = isBraced ? "}" : ")";
        if (match(closeKind)) {
            if (castType.isFloatingPoint()) {
                auto* fl = context_.create<FloatLiteralExpr>();
                fl->location = loc;
                fl->value = 0.0;
                fl->isFloat32 = (castType.base == BaseTypeKind::Float32);
                fl->richType = castType;
                return fl;
            }
            if (castType.base == BaseTypeKind::Bool) {
                auto* bl = context_.create<BoolLiteralExpr>();
                bl->location = loc;
                bl->value = false;
                return bl;
            }
            auto* il = context_.create<IntLiteralExpr>();
            il->location = loc;
            il->value = 0;
            il->is64Bit = (castType.base == BaseTypeKind::Int64 || castType.base == BaseTypeKind::UInt64);
            il->isUnsigned = castType.isUnsigned();
            il->richType = castType;
            return il;
        }
        Expr* inner = parseExpression();
        if (inner == nullptr || !expect(closeKind, closeDetail)) {
            return nullptr;
        }
        auto* castExpr = context_.create<CastExpr>();
        castExpr->location = loc;
        castExpr->kind = CastKind::Static;
        castExpr->targetType = castType;
        castExpr->expr = inner;
        return castExpr;
    }

    if (check(TokenKind::Identifier) || (check(TokenKind::ColonColon) && peekToken(1).kind == TokenKind::Identifier)) {
        const SourceLocation loc = current().location;
        const bool isGlobalQualified = check(TokenKind::ColonColon);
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
        if (scopes.empty()) {
            for (auto it = localTypeScopes_.rbegin(); it != localTypeScopes_.rend(); ++it) {
                if (const auto lit = it->find(name); lit != it->end()) {
                    fullName = lit->second;
                    break;
                }
            }
        }

        const bool isTypeInit = std::find(knownTypeNames_.begin(), knownTypeNames_.end(), name) != knownTypeNames_.end()
            || std::find(knownTypeNames_.begin(), knownTypeNames_.end(), fullName) != knownTypeNames_.end();
        if (check(TokenKind::LBrace) && isTypeInit) {
            advance();
            auto* init = context_.create<InitListExpr>();
            init->location = loc;
            init->typeName = fullName;
            init->templateArgs = std::move(tArgs);
            while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                std::string desig;
                if (match(TokenKind::Dot)) {
                    if (!check(TokenKind::Identifier)) {
                        reportError(DiagnosticId::ExpectedToken, current().location, "field designator");
                        return nullptr;
                    }
                    desig = advance().lexeme;
                    if (!match(TokenKind::Equal) && !check(TokenKind::LBrace)) {
                        reportError(DiagnosticId::ExpectedToken, current().location, "=");
                        return nullptr;
                    }
                }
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
                init->designators.push_back(std::move(desig));
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
            if (!expect(TokenKind::RBrace, "}")) {
                return nullptr;
            }
            return init;
        }

        if (!isGlobalQualified && scopes.empty() && tArgs.empty() && !hasArgs) {
            auto* ref = context_.create<DeclRefExpr>();
            ref->location = loc;
            ref->name = (fullName != name) ? std::move(fullName) : std::move(name);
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
        qref->isGlobalQualified = isGlobalQualified;
        return qref;
    }

    if (match(TokenKind::LParen)) {
        const SourceLocation parenLoc = tokens_[cursor_ - 1].location;
        if (nestingDepth_ >= TranslationLimits::kMaxParserNestingDepth) {
            // [ISO/IEC 14882:2024 Annex B] Enforce maximum nested parenthesized expression depth.
            reportError(DiagnosticId::VerifierFailure, parenLoc, "translation limit exceeded: nesting depth");
            return nullptr;
        }
        struct ParenDepthGuard {
            uint32_t& depth;
            explicit ParenDepthGuard(uint32_t& d)
                : depth(d)
            {
                ++depth;
            }
            ~ParenDepthGuard()
            {
                --depth;
            }
        } parenDepthGuard(nestingDepth_);
        struct ScopedParenTmplReset {
            bool& flag;
            bool saved;
            explicit ScopedParenTmplReset(bool& f)
                : flag(f)
                , saved(f)
            {
                flag = false;
            }
            ~ScopedParenTmplReset()
            {
                flag = saved;
            }
        } parenTmplGuard(parsingTemplateArgExpr_);
        // [ISO/IEC 14882:2024 §7.5.6] Unary left fold: (... op cast-expression).
        if (match(TokenKind::Ellipsis)) {
            BinaryOp foldOp = BinaryOp::Add;
            if (!consumeFoldOp(foldOp)) {
                reportError(DiagnosticId::ExpectedToken, current().location, "fold operator");
                return nullptr;
            }
            Expr* pat = parseExpression();
            if (pat == nullptr || !expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            auto* fe = context_.create<FoldExpr>();
            fe->location = parenLoc;
            fe->op = foldOp;
            fe->isLeftFold = true;
            fe->pattern = pat;
            return fe;
        }

        Expr* inner = parseExpression();
        if (inner == nullptr) {
            return nullptr;
        }

        BinaryOp foldOp = BinaryOp::Add;
        if (peekFoldOp(foldOp) && peekToken(1).kind == TokenKind::Ellipsis) {
            consumeFoldOp(foldOp);
            advance(); // '...'
            if (match(TokenKind::RParen)) {
                auto* fe = context_.create<FoldExpr>();
                fe->location = parenLoc;
                fe->op = foldOp;
                fe->isLeftFold = false;
                fe->pattern = inner;
                return fe;
            }
            BinaryOp rhsOp = BinaryOp::Add;
            if (!consumeFoldOp(rhsOp) || rhsOp != foldOp) {
                reportError(DiagnosticId::ExpectedToken, current().location, "matching fold operator");
                return nullptr;
            }
            Expr* second = parseExpression();
            if (second == nullptr || !expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            auto* fe = context_.create<FoldExpr>();
            fe->location = parenLoc;
            fe->op = foldOp;
            fe->isLeftFold = true;
            fe->init = inner;
            fe->pattern = second;
            return fe;
        }

        while (match(TokenKind::Comma)) {
            const SourceLocation commaLoc = tokens_[cursor_ - 1].location;
            Expr* rhs = parseExpression();
            if (rhs == nullptr) {
                return nullptr;
            }
            auto* commaExpr = context_.create<BinaryExpr>();
            commaExpr->location = commaLoc;
            commaExpr->op = BinaryOp::Comma;
            commaExpr->lhs = inner;
            commaExpr->rhs = rhs;
            inner = commaExpr;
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
                if (match(TokenKind::Ellipsis)) {
                    cap.isPackExpansion = true;
                }
                if (match(TokenKind::Star)) {
                    if (!expect(TokenKind::KwThis, "this")) {
                        return nullptr;
                    }
                    cap.isCopyThis = true;
                    cap.name = "*this";
                } else if (match(TokenKind::KwThis)) {
                    cap.isThis = true;
                    cap.name = "this";
                } else {
                    cap.byRef = match(TokenKind::Amp);
                    if (match(TokenKind::Ellipsis)) {
                        cap.isPackExpansion = true;
                    }
                    if (!check(TokenKind::Identifier)) {
                        reportError(DiagnosticId::ExpectedToken, current().location, "capture identifier");
                        return nullptr;
                    }
                    cap.name = advance().lexeme;
                    if (match(TokenKind::Equal)) {
                        cap.initExpr = parseExpression();
                        if (cap.initExpr == nullptr) {
                            return nullptr;
                        }
                    } else if (match(TokenKind::Ellipsis)) {
                        cap.isPackExpansion = true;
                    }
                }
                lam->captures.push_back(std::move(cap));
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
        }
        if (!expect(TokenKind::RBracket, "]")) {
            return nullptr;
        }

        std::vector<std::string> localLambdaTypes;
        if (check(TokenKind::Less)) {
            if (!parseTemplateParamList(lam->templateParams, localLambdaTypes)) {
                return nullptr;
            }
            if (match(TokenKind::KwRequires)) {
                lam->templateRequiresClause = parseLogicalOr();
                if (lam->templateRequiresClause == nullptr) {
                    for (size_t i = 0; i < localLambdaTypes.size(); ++i) {
                        knownTypeNames_.pop_back();
                    }
                    return nullptr;
                }
            }
        }

        bool dummyPacked = false;
        parseAttributes(dummyPacked);

        if (match(TokenKind::LParen)) {
            lam->hasExplicitParams = true;
            if (!parseParamList(lam->params, true, true)) {
                for (size_t i = 0; i < localLambdaTypes.size(); ++i) {
                    knownTypeNames_.pop_back();
                }
                return nullptr;
            }
        }

        while (check(TokenKind::KwMutable) || check(TokenKind::KwStatic) || check(TokenKind::KwConstexpr)
            || check(TokenKind::KwConsteval) || check(TokenKind::KwNoexcept)
            || (check(TokenKind::LBracket) && peekToken(1).kind == TokenKind::LBracket)) {
            if (match(TokenKind::KwMutable)) {
                lam->isMutable = true;
            } else if (match(TokenKind::KwStatic)) {
                lam->isStatic = true;
            } else if (match(TokenKind::KwConstexpr)) {
                lam->isConstexpr = true;
            } else if (match(TokenKind::KwConsteval)) {
                lam->isConsteval = true;
            } else if (check(TokenKind::KwNoexcept)) {
                if (!parseNoexceptSpecifier(lam->isNoexcept)) {
                    for (size_t i = 0; i < localLambdaTypes.size(); ++i) {
                        knownTypeNames_.pop_back();
                    }
                    return nullptr;
                }
            } else {
                parseAttributes(dummyPacked);
            }
        }

        if (match(TokenKind::Arrow)) {
            lam->hasExplicitReturnType = true;
            if (!parseTypeId(lam->returnType)) {
                for (size_t i = 0; i < localLambdaTypes.size(); ++i) {
                    knownTypeNames_.pop_back();
                }
                return nullptr;
            }
        }
        if (match(TokenKind::KwRequires)) {
            lam->trailingRequiresClause = parseLogicalOr();
            if (lam->trailingRequiresClause == nullptr) {
                for (size_t i = 0; i < localLambdaTypes.size(); ++i) {
                    knownTypeNames_.pop_back();
                }
                return nullptr;
            }
        }
        lam->body = parseCompoundStmt();
        for (size_t i = 0; i < localLambdaTypes.size(); ++i) {
            if (!knownTypeNames_.empty()) {
                knownTypeNames_.pop_back();
            }
        }
        if (lam->body == nullptr) {
            return nullptr;
        }
        return lam;
    }

    if (match(TokenKind::LBrace)) {
        auto* init = context_.create<InitListExpr>();
        init->location = current().location;
        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            std::string desig;
            if (match(TokenKind::Dot)) {
                if (!check(TokenKind::Identifier)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "field designator");
                    return nullptr;
                }
                desig = advance().lexeme;
                if (!match(TokenKind::Equal) && !check(TokenKind::LBrace)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "=");
                    return nullptr;
                }
            }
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
            init->designators.push_back(std::move(desig));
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
            item.kind = RequiresRequirementKind::Compound;
            item.expr = parseExpression();
            if (item.expr == nullptr || !expect(TokenKind::RBrace, "}")) {
                return nullptr;
            }
            if (match(TokenKind::KwNoexcept)) {
                item.isNoexcept = true;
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
                item.returnConceptArgs = std::move(cArgs);
            }
            if (!expect(TokenKind::Semicolon, ";")) {
                return nullptr;
            }
        } else if (match(TokenKind::KwRequires)) {
            item.kind = RequiresRequirementKind::Nested;
            item.expr = parseExpression();
            if (item.expr == nullptr || !expect(TokenKind::Semicolon, ";")) {
                return nullptr;
            }
        } else if (check(TokenKind::KwTypename)) {
            item.kind = RequiresRequirementKind::Type;
            if (!parseTypeId(item.typeReq)) {
                return nullptr;
            }
            while (match(TokenKind::ColonColon)) {
                if (!check(TokenKind::Identifier)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "identifier");
                    return nullptr;
                }
                const std::string tail = advance().lexeme;
                if (item.typeReq.base != BaseTypeKind::Struct && item.typeReq.base != BaseTypeKind::TemplateParam) {
                    item.typeReq.base = BaseTypeKind::Struct;
                    item.typeReq.structName = "__dependent_failure::" + tail;
                }
                item.typeReq.memberTypeName = tail;
            }
            if (!expect(TokenKind::Semicolon, ";")) {
                return nullptr;
            }
        } else {
            item.kind = RequiresRequirementKind::Simple;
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
    if (match(TokenKind::Spaceship)) {
        outName = "operator<=>";
        return true;
    }
    if (match(TokenKind::ArrowStar)) {
        outName = "operator->*";
        return true;
    }
    if (match(TokenKind::Tilde)) {
        outName = "operator~";
        return true;
    }
    if (match(TokenKind::AmpEqual)) {
        outName = "operator&=";
        return true;
    }
    if (match(TokenKind::AmpAmp)) {
        outName = "operator&&";
        return true;
    }
    if (match(TokenKind::Amp)) {
        outName = "operator&";
        return true;
    }
    if (match(TokenKind::PipeEqual)) {
        outName = "operator|=";
        return true;
    }
    if (match(TokenKind::PipePipe)) {
        outName = "operator||";
        return true;
    }
    if (match(TokenKind::Pipe)) {
        outName = "operator|";
        return true;
    }
    if (match(TokenKind::CaretEqual)) {
        outName = "operator^=";
        return true;
    }
    if (match(TokenKind::Caret)) {
        outName = "operator^";
        return true;
    }
    if (match(TokenKind::ShiftLeftEqual)) {
        outName = "operator<<=";
        return true;
    }
    if (match(TokenKind::ShiftLeft)) {
        outName = "operator<<";
        return true;
    }
    if (match(TokenKind::ShiftRightEqual)) {
        outName = "operator>>=";
        return true;
    }
    if (match(TokenKind::ShiftRight)) {
        outName = "operator>>";
        return true;
    }
    if (match(TokenKind::Comma)) {
        outName = "operator,";
        return true;
    }
    if (match(TokenKind::KwNew)) {
        if (match(TokenKind::LBracket)) {
            if (!expect(TokenKind::RBracket, "]")) {
                return false;
            }
            outName = "operator new[]";
            return true;
        }
        outName = "operator new";
        return true;
    }
    if (match(TokenKind::KwDelete)) {
        if (match(TokenKind::LBracket)) {
            if (!expect(TokenKind::RBracket, "]")) {
                return false;
            }
            outName = "operator delete[]";
            return true;
        }
        outName = "operator delete";
        return true;
    }
    if (check(TokenKind::StringLiteral)) {
        // [ISO/IEC 14882:2024 §12.6] User-defined literal operator name.
        const Token tok = advance();
        if (!tok.lexeme.empty()) {
            reportError(DiagnosticId::ExpectedToken, tok.location, "empty string literal \"\"");
            return false;
        }
        if (!tok.udlSuffix.empty()) {
            outName = "operator\"\"" + tok.udlSuffix;
            return true;
        }
        if (check(TokenKind::Identifier)) {
            outName = "operator\"\"" + advance().lexeme;
            return true;
        }
        reportError(DiagnosticId::ExpectedToken, current().location, "literal suffix identifier");
        return false;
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

bool Parser::matchTemplateGreater()
{
    if (match(TokenKind::Greater)) {
        return true;
    }
    if (!pendingRightAngle_ && check(TokenKind::ShiftRight)) {
        pendingGreaterToken_.kind = TokenKind::Greater;
        pendingGreaterToken_.lexeme = ">";
        pendingGreaterToken_.location = current().location;
        advance();
        pendingRightAngle_ = true;
        return true;
    }
    return false;
}

bool Parser::expectTemplateGreater()
{
    if (matchTemplateGreater()) {
        return true;
    }
    reportError(DiagnosticId::ExpectedToken, current().location, ">");
    return false;
}

TemplateDecl* Parser::tryBuildAbbreviatedTemplate(FunctionDecl* fn)
{
    if (fn == nullptr) {
        return nullptr;
    }
    std::vector<TemplateParam> autoParams;
    Expr* extraConstraint = nullptr;
    for (ParamDecl& p : fn->params) {
        if (p.isExplicitObject || p.richType.base != BaseTypeKind::Auto) {
            continue;
        }
        TemplateParam tp;
        tp.isTypeParam = true;
        tp.isParameterPack = p.isPackExpansion;
        tp.name = "__auto_tparam_" + std::to_string(autoParams.size());
        p.richType.base = BaseTypeKind::TemplateParam;
        p.richType.structName = tp.name;
        if (p.placeholderConstraint != nullptr) {
            if (auto* qref = dynamic_cast<QualifiedRefExpr*>(p.placeholderConstraint)) {
                Type argT;
                argT.base = BaseTypeKind::TemplateParam;
                argT.structName = tp.name;
                qref->templateArgs.insert(qref->templateArgs.begin(), std::move(argT));
            }
            if (extraConstraint == nullptr) {
                extraConstraint = p.placeholderConstraint;
            } else {
                auto* comb = context_.create<BinaryExpr>();
                comb->location = p.placeholderConstraint->location;
                comb->op = BinaryOp::LogicalAnd;
                comb->lhs = extraConstraint;
                comb->rhs = p.placeholderConstraint;
                extraConstraint = comb;
            }
        }
        autoParams.push_back(std::move(tp));
    }
    if (autoParams.empty()) {
        return nullptr;
    }
    auto* tmpl = context_.create<TemplateDecl>();
    tmpl->location = fn->location;
    tmpl->name = fn->name;
    tmpl->qualifiedName = fn->qualifiedName;
    tmpl->params = std::move(autoParams);
    tmpl->scopeNamespaces = fn->scopeNamespaces;
    tmpl->isExported = fn->isExported;
    if (extraConstraint != nullptr) {
        if (fn->requiresClause != nullptr) {
            auto* comb = context_.create<BinaryExpr>();
            comb->location = fn->requiresClause->location;
            comb->op = BinaryOp::LogicalAnd;
            comb->lhs = extraConstraint;
            comb->rhs = fn->requiresClause;
            fn->requiresClause = comb;
        } else {
            fn->requiresClause = extraConstraint;
        }
    }
    tmpl->requiresClause = fn->requiresClause;
    tmpl->templatedFunction = fn;
    return tmpl;
}

const Token& Parser::current() const
{
    if (pendingRightAngle_) {
        return pendingGreaterToken_;
    }
    if (cursor_ < tokens_.size()) {
        return tokens_[cursor_];
    }
    return tokens_.back();
}

const Token& Parser::peekToken(size_t offset) const
{
    if (pendingRightAngle_) {
        if (offset == 0) {
            return pendingGreaterToken_;
        }
        const size_t adj = offset - 1;
        if ((cursor_ + adj) < tokens_.size()) {
            return tokens_[cursor_ + adj];
        }
        return tokens_.back();
    }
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
    if (pendingRightAngle_) {
        pendingRightAngle_ = false;
        return pendingGreaterToken_;
    }
    const Token& tok = current();
    if (cursor_ + 1 < tokens_.size()) {
        ++cursor_;
    }
    return tok;
}

} // namespace compiler
