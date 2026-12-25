/**
 * @file ParserModules.cpp
 * @brief C++23 module, import, export, and leading top-level header parsing helpers.
 */
#include "ParserInternal.hpp"

namespace compiler::parse {

namespace {

struct ParserModulesLocalTag { };

bool isModuleNameContinue(compiler::lex::TokenKind kind)
{
    return (kind == compiler::lex::TokenKind::Semicolon) || (kind == compiler::lex::TokenKind::Dot)
        || (kind == compiler::lex::TokenKind::Colon);
}

ModuleDecl* makeModuleDecl(
    ASTContext& ctx, const compiler::diag::SourceLocation& loc, const std::string& mName, bool isInterface)
{
    auto* md              = ctx.create<ModuleDecl>();
    md->location          = loc;
    md->moduleName        = mName;
    md->isInterface       = isInterface;
    const size_t colonPos = mName.find(':');
    md->isPartition       = (colonPos != std::string::npos);
    if (md->isPartition) {
        md->partitionName = mName.substr(colonPos + 1u);
    }
    return md;
}

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserModulesLocalTag> {
    static std::string parseDottedModuleName(Parser& p)
    {
        if (!p.check(compiler::lex::TokenKind::Identifier)) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "module name");
            return "";
        }
        std::string name = p.advance().lexeme;
        while (p.match(compiler::lex::TokenKind::Dot)) {
            if (!p.check(compiler::lex::TokenKind::Identifier)) {
                p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "module segment");
                return "";
            }
            name.push_back('.');
            name.append(p.advance().lexeme);
        }
        if (!p.match(compiler::lex::TokenKind::Colon)) {
            return name;
        }
        if (!p.check(compiler::lex::TokenKind::Identifier)) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "partition name");
            return "";
        }
        name.push_back(':');
        name.append(p.advance().lexeme);
        return name;
    }

    static bool parseHeaderUnitImport(
        Parser& p, TranslationUnit* tu, bool isExported, compiler::diag::SourceLocation impLoc)
    {
        std::string hdr;
        if (p.check(compiler::lex::TokenKind::StringLiteral)) {
            hdr = p.advance().lexeme;
            if ((hdr.size() >= 2u) && (hdr.front() == '"') && (hdr.back() == '"')) {
                hdr = hdr.substr(1u, hdr.size() - 2u);
            }
        } else if (p.match(compiler::lex::TokenKind::Less)) {
            while (!p.check(compiler::lex::TokenKind::Greater) && !p.check(compiler::lex::TokenKind::Semicolon)
                && !p.check(compiler::lex::TokenKind::EndOfFile)) {
                hdr.append(p.advance().lexeme);
            }
            if (!p.expect(compiler::lex::TokenKind::Greater, ">")) {
                return false;
            }
        } else {
            // Remaining tokens fail the empty-header check below.
        }
        if (hdr.empty() || !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return false;
        }
        auto* imp         = p.context_.create<ImportDecl>();
        imp->location     = impLoc;
        imp->moduleName   = hdr;
        imp->headerName   = hdr;
        imp->isExported   = isExported;
        imp->isHeaderUnit = true;
        tu->imports.push_back(imp);
        return true;
    }

    static bool parsePartitionImport(
        Parser& p, TranslationUnit* tu, bool isExported, compiler::diag::SourceLocation impLoc)
    {
        p.advance();
        if (!p.check(compiler::lex::TokenKind::Identifier)) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "partition name");
            return false;
        }
        const std::string partName = p.advance().lexeme;
        if (!p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return false;
        }
        std::string fullName = ":" + partName;
        if ((tu->moduleDecl != nullptr) && !tu->moduleDecl->moduleName.empty()) {
            const size_t colonPos = tu->moduleDecl->moduleName.find(':');
            std::string primary   = tu->moduleDecl->moduleName;
            if (colonPos != std::string::npos) {
                primary = primary.substr(0u, colonPos);
            }
            fullName = primary + ":" + partName;
        }
        auto* imp        = p.context_.create<ImportDecl>();
        imp->location    = impLoc;
        imp->moduleName  = fullName;
        imp->isExported  = isExported;
        imp->isPartition = true;
        tu->imports.push_back(imp);
        return true;
    }

    static bool parseNamedImport(Parser& p, TranslationUnit* tu, bool isExported, compiler::diag::SourceLocation impLoc)
    {
        p.advance();
        const std::string mName = parseDottedModuleName(p);
        if (mName.empty() || !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return false;
        }
        auto* imp        = p.context_.create<ImportDecl>();
        imp->location    = impLoc;
        imp->moduleName  = mName;
        imp->isExported  = isExported;
        imp->isPartition = (mName.find(':') != std::string::npos);
        tu->imports.push_back(imp);
        return true;
    }

    static bool tryParseExportImport(
        Parser& p, TranslationUnit* tu, const compiler::diag::SourceLocation& expLoc, bool& handled)
    {
        if (!p.check(compiler::lex::TokenKind::Identifier) || (p.current().lexeme != "import")) {
            return true;
        }
        const compiler::lex::TokenKind next = p.peekToken(1).kind;
        if (next == compiler::lex::TokenKind::Colon) {
            handled = true;
            p.advance();
            return parsePartitionImport(p, tu, true, expLoc);
        }
        if ((next == compiler::lex::TokenKind::StringLiteral) || (next == compiler::lex::TokenKind::Less)) {
            handled = true;
            p.advance();
            return parseHeaderUnitImport(p, tu, true, expLoc);
        }
        if (next == compiler::lex::TokenKind::Identifier) {
            handled = true;
            return parseNamedImport(p, tu, true, expLoc);
        }
        return true;
    }

    static bool parseExportBlockOrDecl(Parser& p, TranslationUnit* tu, LinkageKind defaultLinkage)
    {
        const bool prevExport = p.parsingExport_;
        p.parsingExport_      = true;
        if (p.match(compiler::lex::TokenKind::LBrace)) {
            while (!p.check(compiler::lex::TokenKind::RBrace) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
                if (!p.parseTopLevelItem(tu, defaultLinkage)) {
                    p.parsingExport_ = prevExport;
                    return false;
                }
            }
            p.parsingExport_ = prevExport;
            return p.expect(compiler::lex::TokenKind::RBrace, "}");
        }
        const bool ok    = p.parseTopLevelItem(tu, defaultLinkage);
        p.parsingExport_ = prevExport;
        return ok;
    }

    static bool parseExportDecl(Parser& p, TranslationUnit* tu, LinkageKind defaultLinkage)
    {
        const compiler::diag::SourceLocation expLoc = p.current().location;
        if (p.check(compiler::lex::TokenKind::Identifier) && (p.current().lexeme == "module")
            && (p.peekToken(1).kind == compiler::lex::TokenKind::Identifier)) {
            p.advance();
            const std::string mName = parseDottedModuleName(p);
            if (mName.empty() || !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
                return false;
            }
            tu->moduleDecl = makeModuleDecl(p.context_, expLoc, mName, true);
            return true;
        }
        bool handled  = false;
        const bool ok = tryParseExportImport(p, tu, expLoc, handled);
        if (handled) {
            return ok;
        }
        return parseExportBlockOrDecl(p, tu, defaultLinkage);
    }

    static bool isPrivateFragment(const Parser& p)
    {
        const compiler::lex::Token& t2 = p.peekToken(2);
        const bool isPrivateTok        = (t2.kind == compiler::lex::TokenKind::KwPrivate)
            || ((t2.kind == compiler::lex::TokenKind::Identifier) && (t2.lexeme == "private"));
        return (p.peekToken(1).kind == compiler::lex::TokenKind::Colon) && isPrivateTok
            && (p.peekToken(3).kind == compiler::lex::TokenKind::Semicolon);
    }

    static bool tryParseModuleStmt(Parser& p, TranslationUnit* tu, bool& handled)
    {
        if (!p.check(compiler::lex::TokenKind::Identifier) || (p.current().lexeme != "module")) {
            return true;
        }
        // [ISO/IEC 14882:2024 §10.4] Global module fragment: 'module;'
        if (p.peekToken(1).kind == compiler::lex::TokenKind::Semicolon) {
            handled = true;
            p.advance();
            p.advance();
            return true;
        }
        // [ISO/IEC 14882:2024 §10.4] Private module fragment: 'module :private;'
        if (isPrivateFragment(p)) {
            handled = true;
            p.advance();
            p.advance();
            p.advance();
            p.advance();
            if (tu->moduleDecl != nullptr) {
                tu->moduleDecl->hasPrivateFragment = true;
            }
            p.parsingExport_ = false;
            return true;
        }
        if ((p.peekToken(1).kind == compiler::lex::TokenKind::Identifier)
            && isModuleNameContinue(p.peekToken(2).kind)) {
            handled                                     = true;
            const compiler::diag::SourceLocation modLoc = p.current().location;
            p.advance();
            const std::string mName = parseDottedModuleName(p);
            if (mName.empty() || !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
                return false;
            }
            tu->moduleDecl = makeModuleDecl(p.context_, modLoc, mName, false);
        }
        return true;
    }

    static bool tryParseImportStmt(Parser& p, TranslationUnit* tu, bool& handled)
    {
        if (!p.check(compiler::lex::TokenKind::Identifier) || (p.current().lexeme != "import")) {
            return true;
        }
        const compiler::diag::SourceLocation impLoc = p.current().location;
        const compiler::lex::TokenKind next         = p.peekToken(1).kind;
        if (next == compiler::lex::TokenKind::Colon) {
            handled = true;
            p.advance();
            return parsePartitionImport(p, tu, p.parsingExport_, impLoc);
        }
        if ((next == compiler::lex::TokenKind::StringLiteral) || (next == compiler::lex::TokenKind::Less)) {
            handled = true;
            p.advance();
            return parseHeaderUnitImport(p, tu, p.parsingExport_, impLoc);
        }
        if ((next == compiler::lex::TokenKind::Identifier) && isModuleNameContinue(p.peekToken(2).kind)) {
            handled = true;
            return parseNamedImport(p, tu, p.parsingExport_, impLoc);
        }
        return true;
    }

    static bool tryParseDeductionGuide(Parser& p, TranslationUnit* tu, bool& handled)
    {
        const bool startsExplicit = p.check(compiler::lex::TokenKind::KwExplicit)
            && (p.peekToken(1).kind == compiler::lex::TokenKind::Identifier)
            && (p.peekToken(2).kind == compiler::lex::TokenKind::LParen);
        const bool startsNamed = p.check(compiler::lex::TokenKind::Identifier)
            && (p.peekToken(1).kind == compiler::lex::TokenKind::LParen) && p.isKnownTypeName(p.current().lexeme);
        if (!startsExplicit && !startsNamed) {
            return true;
        }
        const size_t savedGuide                       = p.cursor_;
        const bool oldProbe                           = p.silentProbe_;
        p.silentProbe_                                = true;
        const bool isGuideExplicit                    = p.match(compiler::lex::TokenKind::KwExplicit);
        const compiler::diag::SourceLocation guideLoc = p.current().location;
        std::string guideName;
        if (p.check(compiler::lex::TokenKind::Identifier)) {
            guideName = p.advance().lexeme;
        }
        std::vector<ParamDecl> guideParams;
        Type guideTarget;
        const bool matched = !guideName.empty() && p.match(compiler::lex::TokenKind::LParen)
            && p.parseParamList(guideParams, false, true) && p.match(compiler::lex::TokenKind::Arrow)
            && p.parseTypeId(guideTarget) && p.match(compiler::lex::TokenKind::Semicolon);

        p.silentProbe_ = oldProbe;
        if (!matched) {
            p.cursor_ = savedGuide;
            return true;
        }
        handled             = true;
        auto* dg            = p.context_.create<DeductionGuideDecl>();
        dg->location        = guideLoc;
        dg->name            = guideName;
        dg->qualifiedName   = p.qualifyName(guideName);
        dg->params          = std::move(guideParams);
        dg->targetType      = std::move(guideTarget);
        dg->isExplicit      = isGuideExplicit;
        dg->scopeNamespaces = p.namespaceStack_;
        tu->deductionGuides.push_back(dg);
        return true;
    }

    static bool tryParseSimpleTopLevelDecl(Parser& p, TranslationUnit* tu, bool& handled)
    {
        if (p.check(compiler::lex::TokenKind::KwInline)
            && (p.peekToken(1).kind == compiler::lex::TokenKind::KwNamespace)) {
            handled = true;
            p.advance();
            return p.parseNamespaceDecl(tu, true);
        }
        while (p.check(compiler::lex::TokenKind::Identifier) && (p.current().lexeme == "__extension__")) {
            p.advance();
        }
        if (p.check(compiler::lex::TokenKind::KwNamespace)) {
            handled = true;
            return p.parseNamespaceDecl(tu, false);
        }
        if (p.check(compiler::lex::TokenKind::KwTemplate)) {
            handled = true;
            return p.parseTemplateDecl(tu);
        }
        return tryParseDeductionGuide(p, tu, handled);
    }

    static bool tryParseUsingOrTypedefOrAssert(Parser& p, TranslationUnit* tu, bool& handled)
    {
        if (p.check(compiler::lex::TokenKind::KwStaticAssert)) {
            handled              = true;
            StaticAssertDecl* sa = p.parseStaticAssert();
            if (sa == nullptr) {
                return false;
            }
            tu->staticAsserts.push_back(sa);
            return true;
        }
        if (p.check(compiler::lex::TokenKind::KwUsing)) {
            handled              = true;
            TypeAliasDecl* alias = nullptr;
            UsingDecl* udecl     = nullptr;
            if (!p.parseUsingDeclOrAlias(tu, true, &alias, &udecl)) {
                return false;
            }
            if (alias != nullptr) {
                alias->isExported = p.parsingExport_;
                tu->aliases.push_back(alias);
            }
            if (udecl != nullptr) {
                tu->usingDecls.push_back(udecl);
            }
            return true;
        }
        if (p.check(compiler::lex::TokenKind::KwTypedef)) {
            handled              = true;
            TypeAliasDecl* alias = p.parseTypedefDecl(tu);
            if (alias == nullptr) {
                return false;
            }
            alias->isExported = p.parsingExport_;
            tu->aliases.push_back(alias);
            return true;
        }
        return true;
    }
    static bool tryParseLeadingHeader(Parser& p, TranslationUnit* tu, LinkageKind defaultLinkage, bool& handled)
    {
        if (p.match(compiler::lex::TokenKind::KwExport)) {
            handled = true;
            return parseExportDecl(p, tu, defaultLinkage);
        }
        const bool modOk = tryParseModuleStmt(p, tu, handled);
        if (handled) {
            return modOk;
        }
        const bool impOk = tryParseImportStmt(p, tu, handled);
        if (handled) {
            return impOk;
        }
        const bool simpleOk = tryParseSimpleTopLevelDecl(p, tu, handled);
        if (handled) {
            return simpleOk;
        }
        return tryParseUsingOrTypedefOrAssert(p, tu, handled);
    }
};

namespace detail {

bool tryParseLeadingHeader(Parser& p, TranslationUnit* tu, LinkageKind defaultLinkage, bool& handled)
{
    return ParserAccess<ParserModulesLocalTag>::tryParseLeadingHeader(p, tu, defaultLinkage, handled);
}

} // namespace detail
/// @endcond

} // namespace compiler::parse
