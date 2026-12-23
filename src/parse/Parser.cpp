/**
 * @file Parser.cpp
 * @brief Recursive-descent C++23 parser core, token navigation, and recovery.
 */
#include "compiler/parse/Parser.hpp"
#include "ParserInternal.hpp"

#include <algorithm>
#include <limits>

namespace compiler {

using parser_detail::isBuiltinTypeToken;
using parser_detail::tokenToAssignOp;

Parser::Parser(const std::vector<Token>& tokens, ASTContext& context, DiagnosticsEngine& diagnostics)
    : tokens_(tokens)
    , context_(context)
    , diagnostics_(diagnostics)
{
    pushKnownTypeName("__builtin_va_list");
    pushKnownTypeName("__underlying_type");
}

TranslationUnit* Parser::parseTranslationUnit()
{
    pendingTemplates_.clear();
    pendingStructs_.clear();
    pendingEnums_.clear();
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
        const size_t beforePos = cursor_;
        if (!parseTopLevelItem(tu, LinkageKind::CPlusPlus)) {
            if (diagnostics_.errorCount() >= 32u) {
                break;
            }
            synchronizeToDeclBoundary();
            if (cursor_ == beforePos && !check(TokenKind::EndOfFile)) {
                advance();
            }
            continue;
        }
        for (StructDecl* nestedSd : pendingStructs_) {
            tu->structs.push_back(nestedSd);
        }
        pendingStructs_.clear();
        for (EnumDecl* nestedEd : pendingEnums_) {
            tu->enums.push_back(nestedEd);
        }
        pendingEnums_.clear();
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
            && isKnownTypeName(current().lexeme))) {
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

    // [ISO/IEC 14882:2024 §9.11] Linkage specification extern "C" / extern "C++" [ { ... } | decl ].
    LinkageKind linkage = defaultLinkage;
    bool isExtern = false;
    if (match(TokenKind::KwExtern)) {
        if (check(TokenKind::StringLiteral)) {
            if (current().lexeme == "C") {
                linkage = LinkageKind::ExternC;
            } else if (current().lexeme == "C++") {
                linkage = LinkageKind::CPlusPlus;
            } else {
                reportError(DiagnosticId::ExpectedToken, current().location, "\"C\"");
                return false;
            }
            advance();
            if (match(TokenKind::LBrace)) {
                while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                    if (!parseTopLevelItem(tu, linkage)) {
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
            StructDecl* sd = parseStructDecl(isClass, isUnion, false);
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
            if (!sd->isForwardDecl) {
                if (match(TokenKind::Semicolon)) {
                    return true;
                }
                // [ISO/IEC 14882:2024 §9.1] Support trailing declarators after struct/class/union definitions.
                if (check(TokenKind::Identifier) || check(TokenKind::Star)
                    || check(TokenKind::Amp) || check(TokenKind::AmpAmp)) {
                    while (true) {
                        Type baseT;
                        baseT.base = BaseTypeKind::Struct;
                        baseT.structName = sd->qualifiedName;
                        baseT.canonicalType = context_.types().getRecordType(sd->qualifiedName);
                        std::string declName;
                        std::vector<DeclaratorChunk> chunks;
                        if (!parseDeclarator(declName, chunks, true, false, false)) {
                            return false;
                        }
                        applyDeclaratorChunks(baseT, chunks);
                        auto* gv = context_.create<GlobalVarDecl>();
                        gv->location = current().location;
                        gv->name = std::move(declName);
                        gv->qualifiedName = qualifyName(gv->name);
                        gv->type = baseT;
                        gv->isExported = parsingExport_;
                        if (match(TokenKind::Equal)) {
                            if (match(TokenKind::LBrace)) {
                                gv->hasBraceInit = true;
                                while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                                    Expr* elem = parseExpression();
                                    if (elem == nullptr) {
                                        return false;
                                    }
                                    gv->initValues.push_back(elem);
                                    gv->initDesignators.emplace_back();
                                    if (!match(TokenKind::Comma)) {
                                        break;
                                    }
                                }
                                if (!expect(TokenKind::RBrace, "}")) {
                                    return false;
                                }
                            } else {
                                gv->initializer = parseExpression();
                                if (gv->initializer == nullptr) {
                                    return false;
                                }
                            }
                        } else if (match(TokenKind::LParen)) {
                            if (!check(TokenKind::RParen)) {
                                while (true) {
                                    Expr* arg = parseExpression();
                                    if (arg == nullptr) {
                                        return false;
                                    }
                                    gv->initValues.push_back(arg);
                                    gv->initDesignators.emplace_back();
                                    if (!match(TokenKind::Comma)) {
                                        break;
                                    }
                                }
                            }
                            if (!expect(TokenKind::RParen, ")")) {
                                return false;
                            }
                        } else if (match(TokenKind::LBrace)) {
                            gv->hasBraceInit = true;
                            while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                                Expr* elem = parseExpression();
                                if (elem == nullptr) {
                                    return false;
                                }
                                gv->initValues.push_back(elem);
                                gv->initDesignators.emplace_back();
                                if (!match(TokenKind::Comma)) {
                                    break;
                                }
                            }
                            if (!expect(TokenKind::RBrace, "}")) {
                                return false;
                            }
                        }
                        tu->globals.push_back(gv);
                        if (!match(TokenKind::Comma)) {
                            break;
                        }
                    }
                    return expect(TokenKind::Semicolon, ";");
                }
                if (!expect(TokenKind::Semicolon, ";")) {
                    return false;
                }
            }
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
    bool leadingConst = false;
    bool leadingVolatile = false;
    while (check(TokenKind::KwStatic) || check(TokenKind::KwInline) || check(TokenKind::KwExtern)
        || check(TokenKind::KwConstexpr) || check(TokenKind::KwConsteval) || check(TokenKind::KwConstinit)
        || check(TokenKind::KwThreadLocal) || check(TokenKind::KwAlignas) || check(TokenKind::KwAttribute)
        || (check(TokenKind::LBracket) && peekToken(1).kind == TokenKind::LBracket)
        || ((check(TokenKind::KwConst) || check(TokenKind::KwVolatile))
            && (peekToken(1).kind == TokenKind::KwConstinit || peekToken(1).kind == TokenKind::KwConstexpr
                || peekToken(1).kind == TokenKind::KwConsteval || peekToken(1).kind == TokenKind::KwStatic
                || peekToken(1).kind == TokenKind::KwInline || peekToken(1).kind == TokenKind::KwExtern
                || peekToken(1).kind == TokenKind::KwThreadLocal))) {
        if (match(TokenKind::KwConst)) {
            leadingConst = true;
        } else if (match(TokenKind::KwVolatile)) {
            leadingVolatile = true;
        } else if (match(TokenKind::KwStatic)) {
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

    // [ISO/IEC 14882:2024 §11.5.2] Allow namespace-scope static anonymous union declarations.
    if (isStatic && check(TokenKind::KwUnion) && peekToken(1).kind == TokenKind::LBrace) {
        StructDecl* sd = parseStructDecl(false, true, true);
        if (sd == nullptr) {
            return false;
        }
        sd->isExported = parsingExport_;
        tu->structs.push_back(sd);
        return true;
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
            if ((check(TokenKind::KwNoexcept) || check(TokenKind::KwThrow))
                && !parseNoexceptSpecifier(fn->isNoexcept, &fn->noexceptExpr)) {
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
                                // [ISO/IEC 14882:2024 §13.7.4] Wrap pack-expanded mem-initializer argument for expandExprList.
                                if (match(TokenKind::Ellipsis)) {
                                    auto* pe = context_.create<PackExpansionExpr>();
                                    pe->location = arg->location;
                                    pe->pattern = arg;
                                    arg = pe;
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
                        if (match(TokenKind::Ellipsis)) {
                            init.isPackExpansion = true;
                        }
                    } else if (match(TokenKind::LBrace)) {
                        if (!check(TokenKind::RBrace)) {
                            while (true) {
                                Expr* arg = parseExpression();
                                if (arg == nullptr) {
                                    return false;
                                }
                                // [ISO/IEC 14882:2024 §13.7.4] Wrap pack-expanded mem-initializer argument for expandExprList.
                                if (match(TokenKind::Ellipsis)) {
                                    auto* pe = context_.create<PackExpansionExpr>();
                                    pe->location = arg->location;
                                    pe->pattern = arg;
                                    arg = pe;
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
                        if (match(TokenKind::Ellipsis)) {
                            init.isPackExpansion = true;
                        }
                    }
                    if (init.args.empty()) {
                        auto* zeroLit = context_.create<IntLiteralExpr>();
                        zeroLit->location = current().location;
                        zeroLit->value = 0;
                        init.value = zeroLit;
                    } else {
                        init.value = init.args[0];
                    }
                    fn->memberInits.push_back(std::move(init));
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
            }
            // [ISO/IEC 14882:2024 §9.5.2] Out-of-line constructors and destructors may be defaulted.
            if (!parseFunctionBodyOrEnding(fn, true, false)) {
                return false;
            }
            if (owner != nullptr) {
                for (FunctionDecl* existing : owner->methods) {
                    if (existing != nullptr && existing->isConstructor == fn->isConstructor
                        && existing->isDestructor == fn->isDestructor
                        && existing->params.size() == fn->params.size()) {
                        existing->body = fn->body;
                        existing->memberInits = std::move(fn->memberInits);
                        for (size_t pi = 0; pi < existing->params.size() && pi < fn->params.size(); ++pi) {
                            if (fn->params[pi].defaultValue == nullptr && existing->params[pi].defaultValue != nullptr) {
                                fn->params[pi].defaultValue = existing->params[pi].defaultValue;
                            }
                        }
                        existing->params = std::move(fn->params);
                        existing->isDeclarationOnly = false;
                        existing->isDefaulted = existing->isDefaulted || fn->isDefaulted;
                        if (fn->isDefaulted) {
                            existing->isOutOfLineDefaulted = true;
                        }
                        existing->isNoexcept = existing->isNoexcept || fn->isNoexcept;
                        existing->isInline = existing->isInline || fn->isInline;
                        existing->location = fn->location;
                        return true;
                    }
                }
                if (fn->isDefaulted) {
                    fn->isOutOfLineDefaulted = true;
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
        if (leadingConst) {
            if (gv->type.isPointer() || gv->type.isReference) {
                gv->type.isPointeeConst = true;
            } else {
                gv->type.isConst = true;
            }
        }
        if (leadingVolatile) {
            gv->type.isVolatile = true;
        }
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

void Parser::synchronizeToStatementBoundary()
{
    int parenDepth = 0;
    int bracketDepth = 0;
    int braceDepth = 0;
    while (!check(TokenKind::EndOfFile)) {
        if (check(TokenKind::LParen)) {
            ++parenDepth;
        } else if (check(TokenKind::RParen) && parenDepth > 0) {
            --parenDepth;
        } else if (check(TokenKind::LBracket)) {
            ++bracketDepth;
        } else if (check(TokenKind::RBracket) && bracketDepth > 0) {
            --bracketDepth;
        } else if (check(TokenKind::LBrace)) {
            ++braceDepth;
        } else if (check(TokenKind::RBrace)) {
            if (braceDepth == 0 && parenDepth == 0 && bracketDepth == 0) {
                return;
            }
            if (braceDepth > 0) {
                --braceDepth;
            }
        } else if (check(TokenKind::Semicolon) && parenDepth == 0 && bracketDepth == 0 && braceDepth == 0) {
            advance();
            return;
        }
        advance();
    }
}

void Parser::synchronizeToDeclBoundary()
{
    int parenDepth = 0;
    int bracketDepth = 0;
    int braceDepth = 0;
    while (!check(TokenKind::EndOfFile)) {
        if (check(TokenKind::LParen)) {
            ++parenDepth;
        } else if (check(TokenKind::RParen) && parenDepth > 0) {
            --parenDepth;
        } else if (check(TokenKind::LBracket)) {
            ++bracketDepth;
        } else if (check(TokenKind::RBracket) && bracketDepth > 0) {
            --bracketDepth;
        } else if (check(TokenKind::LBrace)) {
            ++braceDepth;
        } else if (check(TokenKind::RBrace)) {
            if (braceDepth == 0 && parenDepth == 0 && bracketDepth == 0) {
                advance();
                return;
            }
            if (braceDepth > 0) {
                --braceDepth;
            }
        } else if (check(TokenKind::Semicolon) && parenDepth == 0 && bracketDepth == 0 && braceDepth == 0) {
            advance();
            return;
        }
        advance();
    }
}

} // namespace compiler
