/**
 * @file ParserStmt.cpp
 * @brief C++23 compound statement, dispatch, and entry-point parsing.
 */
#include "ParserInternal.hpp"
#include "ParserStmtInternal.hpp"
#include "compiler/parse/Parser.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <type_traits>
#include <utility>

namespace compiler::parse {

using compiler::parse::detail::isBuiltinTypeToken;
using compiler::parse::detail::tokenToAssignOp;

namespace {

struct ParserStmtLocalTag { };

void rewriteAsmNamedOperands(std::string& asmTemplate, const std::vector<std::pair<std::string, size_t>>& namedOperands)
{
    // Rewrite GNU named operand references (%[name]) to numeric operand indices (%N).
    for (const std::pair<std::string, size_t>& entry : namedOperands) {
        const std::string needle = "%[" + entry.first + "]";
        const std::string repl   = "%" + std::to_string(entry.second);
        size_t pos               = 0;
        while (true) {
            pos = asmTemplate.find(needle, pos);
            if (pos == std::string::npos) {
                break;
            }
            asmTemplate.replace(pos, needle.size(), repl);
            pos += repl.size();
        }
    }
}

void appendParsedStatement(std::vector<Stmt*>& out, Stmt* stmt)
{
    const auto* declGroup = dynamic_cast<const CompoundStmt*>(stmt);
    if ((declGroup != nullptr) && declGroup->isTransparentScope) {
        out.insert(out.end(), declGroup->statements.begin(), declGroup->statements.end());
        return;
    }
    out.push_back(stmt);
}

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserStmtLocalTag> {
    static CompoundStmt* makeEmptyCompound(Parser& p, const compiler::diag::SourceLocation& loc)
    {
        auto* empty     = p.context_.create<CompoundStmt>();
        empty->location = loc;
        return empty;
    }

    static bool probeTypenameDecl(Parser& p)
    {
        const size_t saved  = p.cursor_;
        const bool oldProbe = p.silentProbe_;
        p.silentProbe_      = true;
        Type dummy;
        const bool okType = p.parseType(dummy);
        const bool isDeclFollow
            = okType && (p.check(compiler::lex::TokenKind::Identifier) || isPtrOrRefToken(p.current().kind));
        p.silentProbe_ = oldProbe;
        p.cursor_      = saved;
        return isDeclFollow;
    }

    static bool looksLikeVoidOrAutoDecl(const Parser& p)
    {
        if (p.check(compiler::lex::TokenKind::Identifier) && (p.current().lexeme == "register")) {
            return true;
        }
        if (p.check(compiler::lex::TokenKind::KwAuto)) {
            const compiler::lex::TokenKind k1 = p.peekToken(1).kind;
            return (k1 != compiler::lex::TokenKind::LParen) && (k1 != compiler::lex::TokenKind::LBrace);
        }
        if (p.check(compiler::lex::TokenKind::KwVoid)) {
            const compiler::lex::TokenKind k1 = p.peekToken(1).kind;
            return (k1 == compiler::lex::TokenKind::Star)
                || ((k1 == compiler::lex::TokenKind::LParen)
                    && (p.peekToken(2).kind == compiler::lex::TokenKind::Star));
        }
        return false;
    }

    static bool looksLikePrimitiveDecl(const Parser& p)
    {
        // Distinguish functional cast expression `int(2.5);` from `int (*fp)(int);` / `int (C::*fp)(int);` / `int x;`.
        if ((p.peekToken(1).kind != compiler::lex::TokenKind::LParen) || isPtrOrRefToken(p.peekToken(2).kind)) {
            return true;
        }
        size_t look = 2u;
        if (p.peekToken(look).kind == compiler::lex::TokenKind::ColonColon) {
            ++look;
        }
        while ((p.peekToken(look).kind == compiler::lex::TokenKind::Identifier)
            && (p.peekToken(look + 1u).kind == compiler::lex::TokenKind::ColonColon)) {
            look += 2u;
            if (p.peekToken(look).kind == compiler::lex::TokenKind::Star) {
                return true;
            }
        }
        return false;
    }

    static bool looksLikeQualifiedIdDecl(Parser& p)
    {
        const size_t saved  = p.cursor_;
        const bool oldProbe = p.silentProbe_;
        p.silentProbe_      = true;
        Type dummy;
        const bool parsedType = p.parseType(dummy);
        bool isDeclFollow     = false;
        if (parsedType) {
            const bool isKnownT = p.isKnownTypeName(dummy.structName);
            if (p.check(compiler::lex::TokenKind::Identifier)) {
                isDeclFollow = true;
            } else if (isKnownT && isPtrOrRefToken(p.current().kind)) {
                isDeclFollow = true;
            } else if (isKnownT && p.check(compiler::lex::TokenKind::LParen) && isPtrOrRefToken(p.peekToken(1).kind)) {
                isDeclFollow = isDeclFollowAfterBalancedParens(p.tokens_, p.cursor_);
            } else {
                // Remaining token patterns are expressions rather than declarations.
            }
        }
        p.silentProbe_ = oldProbe;
        p.cursor_      = saved;
        return isDeclFollow;
    }

    static bool isAssumeAttributeStart(const Parser& p)
    {
        return p.check(compiler::lex::TokenKind::LBracket)
            && (p.peekToken(1).kind == compiler::lex::TokenKind::LBracket)
            && (p.peekToken(2).kind == compiler::lex::TokenKind::Identifier) && (p.peekToken(2).lexeme == "assume")
            && (p.peekToken(3).kind == compiler::lex::TokenKind::LParen);
    }

    static Stmt* parseAssumeStmt(Parser& p)
    {
        const compiler::diag::SourceLocation loc = p.current().location;
        p.advance();
        p.advance();
        p.advance();
        p.advance();
        Expr* cond = p.parseCommaExpression();
        if ((cond == nullptr) || !p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return nullptr;
        }
        if (p.check(compiler::lex::TokenKind::Ellipsis)) {
            // [ISO/IEC 14882:2024 §9.12.3] Reject pack expansion on [[assume(...)]] attributes.
            p.reportError(
                compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "non-pack assume attribute");
            return nullptr;
        }
        if (!p.expect(compiler::lex::TokenKind::RBracket, "]") || !p.expect(compiler::lex::TokenKind::RBracket, "]")
            || !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        auto* as      = p.context_.create<AssumeStmt>();
        as->location  = loc;
        as->condition = cond;
        return as;
    }

    static Stmt* parseUsingStmt(Parser& p)
    {
        TypeAliasDecl* alias = nullptr;
        UsingDecl* ud        = nullptr;
        if (!p.parseUsingDeclOrAlias(nullptr, true, &alias, &ud)) {
            return nullptr;
        }
        if (ud != nullptr) {
            return ud;
        }
        if (alias != nullptr) {
            auto* aliasStmt                = p.context_.create<UsingDecl>();
            aliasStmt->location            = alias->location;
            aliasStmt->isTypeAlias         = true;
            aliasStmt->name                = alias->name;
            aliasStmt->aliasTarget         = alias->targetType;
            aliasStmt->enclosingNamespaces = p.namespaceStack_;
            return aliasStmt;
        }
        return makeEmptyCompound(p, p.current().location);
    }

    static Stmt* parseExternBlockStmt(Parser& p)
    {
        // [ISO/IEC 14882:2024 §6.5] Parse and register block-local extern function prototypes.
        const compiler::diag::SourceLocation extLoc = p.tokens_[p.cursor_ - 1u].location;
        LinkageKind extLink                         = p.currentFunctionLinkage_;
        if (p.check(compiler::lex::TokenKind::StringLiteral)) {
            if (p.current().lexeme == "C") {
                extLink = LinkageKind::ExternC;
            }
            p.advance();
        }
        const size_t savedExt = p.cursor_;
        const bool oldProbe   = p.silentProbe_;
        p.silentProbe_        = true;
        Type retT;
        std::string fnName;
        std::vector<Parser::DeclaratorChunk> chunks;
        const bool okDecl = p.parseType(retT) && p.parseDeclarator(fnName, chunks, true, false, true);
        p.silentProbe_    = oldProbe;
        if (okDecl && !chunks.empty() && (chunks.back().kind == Parser::DeclaratorChunkKind::Function)
            && p.check(compiler::lex::TokenKind::Semicolon)) {
            emitExternBlockPrototype(p, extLoc, extLink, retT, fnName, chunks);
            return makeEmptyCompound(p, extLoc);
        }
        p.cursor_ = savedExt;
        while (!p.check(compiler::lex::TokenKind::Semicolon) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
            p.advance();
        }
        if (!p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return makeEmptyCompound(p, extLoc);
    }

    static void emitExternBlockPrototype(Parser& p, const compiler::diag::SourceLocation& extLoc, LinkageKind extLink,
        Type& retT, std::string& fnName, std::vector<Parser::DeclaratorChunk>& chunks)
    {
        Parser::DeclaratorChunk fnChunk = std::move(chunks.back());
        chunks.pop_back();
        if (fnChunk.hasTrailingReturn) {
            retT = fnChunk.trailingReturn;
        } else if (!chunks.empty()) {
            p.applyDeclaratorChunks(retT, chunks);
        } else {
            // No additional declarator chunks precede the function chunk.
        }
        p.advance();
        auto* fn              = p.context_.create<FunctionDecl>();
        fn->location          = extLoc;
        fn->name              = std::move(fnName);
        fn->qualifiedName     = (extLink == LinkageKind::ExternC) ? fn->name : p.qualifyName(fn->name);
        fn->returnRichType    = retT;
        fn->returnType        = retT.toTypeKind();
        fn->linkage           = extLink;
        fn->isDeclarationOnly = true;
        fn->isNoexcept        = fnChunk.isNoexcept;
        fn->noexceptExpr      = fnChunk.noexceptExpr;
        fn->isVariadic        = fnChunk.isVariadic;
        fn->scopeNamespaces   = p.namespaceStack_;
        fn->params            = std::move(fnChunk.params);
        p.pendingFunctions_.push_back(fn);
    }

    static bool isEnumDefStart(const Parser& p)
    {
        const compiler::lex::TokenKind k1 = p.peekToken(1).kind;
        const compiler::lex::TokenKind k2 = p.peekToken(2).kind;
        return (k1 == compiler::lex::TokenKind::LBrace) || (k1 == compiler::lex::TokenKind::KwClass)
            || (k1 == compiler::lex::TokenKind::KwStruct)
            || ((k1 == compiler::lex::TokenKind::Identifier)
                && ((k2 == compiler::lex::TokenKind::LBrace) || (k2 == compiler::lex::TokenKind::Colon)
                    || (k2 == compiler::lex::TokenKind::Semicolon)));
    }

    static bool parseLocalTagInlineInit(Parser& p, VarDeclStmt* decl)
    {
        if (p.match(compiler::lex::TokenKind::Equal)) {
            if (p.match(compiler::lex::TokenKind::LBrace)) {
                return detail::parseSimpleBraceInitValues(p, decl, true);
            }
            decl->initializer = p.parseExpression();
            return decl->initializer != nullptr;
        }
        if (p.match(compiler::lex::TokenKind::LBrace)) {
            return detail::parseSimpleBraceInitValues(p, decl, true);
        }
        if (p.match(compiler::lex::TokenKind::LParen)) {
            while (!p.check(compiler::lex::TokenKind::RParen) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
                Expr* arg = p.parseExpression();
                if (arg == nullptr) {
                    return false;
                }
                decl->initValues.push_back(arg);
                if (!p.match(compiler::lex::TokenKind::Comma)) {
                    break;
                }
            }
            return p.expect(compiler::lex::TokenKind::RParen, ")");
        }
        return true;
    }

    static Stmt* tryParseLocalTagStmt(Parser& p, bool& handled)
    {
        const bool isTag = p.check(compiler::lex::TokenKind::KwStruct) || p.check(compiler::lex::TokenKind::KwClass)
            || p.check(compiler::lex::TokenKind::KwUnion);
        if (!isTag) {
            return nullptr;
        }
        const bool isClass = p.check(compiler::lex::TokenKind::KwClass);
        const bool isUnion = p.check(compiler::lex::TokenKind::KwUnion);
        const size_t saved = p.cursor_;
        p.advance();
        bool dummyPacked = false;
        p.parseAttributes(dummyPacked);
        uint64_t dummyAlign = 0;
        if (p.check(compiler::lex::TokenKind::KwAlignas) && !p.parseAlignas(dummyAlign)) {
            handled = true;
            return nullptr;
        }
        const bool isDef = p.check(compiler::lex::TokenKind::LBrace)
            || (p.check(compiler::lex::TokenKind::Identifier) && isLocalTagFollowToken(p.peekToken(1).kind));
        p.cursor_ = saved;
        if (!isDef) {
            return nullptr;
        }
        handled = true;
        return finishLocalTagStmt(p, isClass, isUnion);
    }

    static Stmt* finishLocalTagStmt(Parser& p, bool isClass, bool isUnion)
    {
        const std::string localTag = "__local_" + std::to_string(p.localClassCounter_++);
        p.namespaceStack_.push_back(localTag);
        StructDecl* localSd = p.parseStructDecl(isClass, isUnion, false);
        p.namespaceStack_.pop_back();
        if (localSd == nullptr) {
            return nullptr;
        }
        if (!p.localTypeScopes_.empty() && !localSd->name.empty()) {
            p.localTypeScopes_.back()[localSd->name] = localSd->qualifiedName;
        }
        p.pendingStructs_.push_back(localSd);
        if (p.match(compiler::lex::TokenKind::Semicolon)) {
            return makeEmptyCompound(p, localSd->location);
        }
        // [ISO/IEC 14882:2024 §9.3] Parse inline variable declarator after local class definition.
        auto* decl                   = p.context_.create<VarDeclStmt>();
        decl->location               = p.current().location;
        decl->richType.base          = BaseTypeKind::Struct;
        decl->richType.structName    = localSd->qualifiedName;
        decl->richType.canonicalType = p.context_.types().getRecordType(localSd->qualifiedName);
        std::vector<Parser::DeclaratorChunk> chunks;
        if (!p.parseDeclarator(decl->name, chunks, true, false, false)) {
            return nullptr;
        }
        p.applyDeclaratorChunks(decl->richType, chunks);
        decl->type = decl->richType.toTypeKind();
        if (!parseLocalTagInlineInit(p, decl) || !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return decl;
    }

    static Stmt* parseLabelStmt(Parser& p)
    {
        const compiler::lex::Token lbl = p.advance();
        p.advance();
        auto* ls      = p.context_.create<LabelStmt>();
        ls->location  = lbl.location;
        ls->labelName = lbl.lexeme;
        if (p.check(compiler::lex::TokenKind::RBrace)) {
            ls->stmt = makeEmptyCompound(p, p.current().location);
            return ls;
        }
        ls->stmt = p.parseStatement();
        return (ls->stmt != nullptr) ? ls : nullptr;
    }

    static Stmt* parseReturnStmt(Parser& p, bool isCoReturn)
    {
        const compiler::diag::SourceLocation loc = p.current().location;
        Expr* val                                = nullptr;
        if (!p.check(compiler::lex::TokenKind::Semicolon)) {
            val = p.parseCommaExpression();
            if (val == nullptr) {
                return nullptr;
            }
        }
        if (!p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        if (isCoReturn) {
            auto* cret     = p.context_.create<CoReturnStmt>();
            cret->location = loc;
            cret->value    = val;
            return cret;
        }
        auto* ret     = p.context_.create<ReturnStmt>();
        ret->location = loc;
        ret->value    = val;
        return ret;
    }

    static Stmt* parseGotoStmt(Parser& p)
    {
        auto* gs     = p.context_.create<GotoStmt>();
        gs->location = p.tokens_[p.cursor_ - 1u].location;
        if (!p.check(compiler::lex::TokenKind::Identifier)) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "label");
            return nullptr;
        }
        gs->targetLabel = p.advance().lexeme;
        return p.expect(compiler::lex::TokenKind::Semicolon, ";") ? gs : nullptr;
    }

    static Stmt* parseLeadingStmtForm(Parser& p, bool& handled)
    {
        if (isAssumeAttributeStart(p)) {
            handled = true;
            return parseAssumeStmt(p);
        }
        bool ignoredPacked = false;
        p.parseAttributes(ignoredPacked);
        if (p.match(compiler::lex::TokenKind::Semicolon)) {
            handled = true;
            return makeEmptyCompound(p, p.tokens_[p.cursor_ - 1u].location);
        }
        if (p.check(compiler::lex::TokenKind::LBrace)) {
            handled = true;
            return p.parseCompoundStmt();
        }
        if (p.check(compiler::lex::TokenKind::KwStaticAssert)) {
            handled = true;
            return p.parseStaticAssert();
        }
        if (p.check(compiler::lex::TokenKind::KwUsing)) {
            handled = true;
            return parseUsingStmt(p);
        }
        if (p.match(compiler::lex::TokenKind::KwExtern)) {
            handled = true;
            return parseExternBlockStmt(p);
        }
        return nullptr;
    }

    static Stmt* parseTypeOrLabelStmtForm(Parser& p, bool& handled)
    {
        if (p.check(compiler::lex::TokenKind::KwTypedef)) {
            handled              = true;
            TypeAliasDecl* alias = p.parseTypedefDecl(nullptr);
            if (alias == nullptr) {
                return nullptr;
            }
            auto* aliasStmt                = p.context_.create<UsingDecl>();
            aliasStmt->location            = alias->location;
            aliasStmt->isTypeAlias         = true;
            aliasStmt->name                = alias->name;
            aliasStmt->aliasTarget         = alias->targetType;
            aliasStmt->enclosingNamespaces = p.namespaceStack_;
            return aliasStmt;
        }
        if (p.check(compiler::lex::TokenKind::KwEnum) && isEnumDefStart(p)) {
            handled      = true;
            EnumDecl* ed = p.parseEnumDecl();
            return (ed != nullptr) ? makeEmptyCompound(p, ed->location) : nullptr;
        }
        Stmt* localTag = tryParseLocalTagStmt(p, handled);
        if (handled) {
            return localTag;
        }
        if (p.check(compiler::lex::TokenKind::Identifier) && (p.peekToken(1).kind == compiler::lex::TokenKind::Colon)) {
            handled = true;
            return parseLabelStmt(p);
        }
        if (p.looksLikeDeclaration()) {
            handled = true;
            return p.parseVarDeclStmt();
        }
        return nullptr;
    }

    static Stmt* parseControlFlowStmtForm(Parser& p, bool& handled)
    {
        if (p.match(compiler::lex::TokenKind::KwReturn)) {
            handled = true;
            return parseReturnStmt(p, false);
        }
        if (p.match(compiler::lex::TokenKind::KwCoReturn)) {
            handled = true;
            return parseReturnStmt(p, true);
        }
        if (p.match(compiler::lex::TokenKind::KwIf)) {
            handled = true;
            return detail::parseIfStmt(p);
        }
        if (p.match(compiler::lex::TokenKind::KwTry)) {
            handled = true;
            return detail::parseTryStmt(p);
        }
        if (p.match(compiler::lex::TokenKind::KwSwitch)) {
            handled = true;
            return detail::parseSwitchStmt(p);
        }
        if (p.match(compiler::lex::TokenKind::KwDo)) {
            handled = true;
            return detail::parseDoWhileStmt(p);
        }
        if (p.match(compiler::lex::TokenKind::KwWhile)) {
            handled = true;
            return detail::parseWhileStmt(p);
        }
        if (p.match(compiler::lex::TokenKind::KwFor)) {
            handled = true;
            return detail::parseForStmt(p);
        }
        return nullptr;
    }

    static Stmt* parseJumpOrAsmStmtForm(Parser& p, bool& handled)
    {
        if (p.match(compiler::lex::TokenKind::KwGoto)) {
            handled = true;
            return parseGotoStmt(p);
        }
        if (p.match(compiler::lex::TokenKind::KwBreak)) {
            handled      = true;
            auto* bs     = p.context_.create<BreakStmt>();
            bs->location = p.tokens_[p.cursor_ - 1u].location;
            return p.expect(compiler::lex::TokenKind::Semicolon, ";") ? bs : nullptr;
        }
        if (p.match(compiler::lex::TokenKind::KwContinue)) {
            handled      = true;
            auto* cs     = p.context_.create<ContinueStmt>();
            cs->location = p.tokens_[p.cursor_ - 1u].location;
            return p.expect(compiler::lex::TokenKind::Semicolon, ";") ? cs : nullptr;
        }
        if (p.check(compiler::lex::TokenKind::KwAsm)) {
            handled = true;
            return p.parseAsmStmt();
        }
        return nullptr;
    }
};

namespace detail {

CompoundStmt* makeEmptyCompound(Parser& p, const compiler::diag::SourceLocation& loc)
{
    return ParserAccess<ParserStmtLocalTag>::makeEmptyCompound(p, loc);
}

} // namespace detail

/// @endcond

CompoundStmt* Parser::parseCompoundStmt()
{
    const compiler::diag::SourceLocation startLoc = current().location;
    if (nestingDepth_ >= compiler::diag::TranslationLimits::kMaxParserNestingDepth) {
        // [ISO/IEC 14882:2024 Annex B] Enforce maximum nested compound statement depth.
        reportError(
            compiler::diag::DiagnosticId::VerifierFailure, startLoc, "translation limit exceeded: nesting depth");
        return nullptr;
    }
    NestingDepthGuard depthGuard(nestingDepth_);
    if (!expect(compiler::lex::TokenKind::LBrace, "{")) {
        return nullptr;
    }
    auto* block     = context_.create<CompoundStmt>();
    block->location = startLoc;
    localTypeScopes_.emplace_back();
    while (!check(compiler::lex::TokenKind::RBrace) && !check(compiler::lex::TokenKind::EndOfFile)) {
        const size_t beforePos = cursor_;
        Stmt* stmt             = parseStatement();
        if (stmt != nullptr) {
            appendParsedStatement(block->statements, stmt);
            continue;
        }
        auto* errStmt     = context_.create<ErrorStmt>();
        errStmt->location = current().location;
        errStmt->detail   = current().lexeme;
        block->statements.push_back(errStmt);
        if (diagnostics_.errorCount() >= 32u) {
            break;
        }
        synchronizeToStatementBoundary();
        if ((cursor_ == beforePos) && !check(compiler::lex::TokenKind::RBrace)
            && !check(compiler::lex::TokenKind::EndOfFile)) {
            advance();
        }
    }
    localTypeScopes_.pop_back();
    return expect(compiler::lex::TokenKind::RBrace, "}") ? block : nullptr;
}

bool Parser::looksLikeDeclaration()
{
    if (check(compiler::lex::TokenKind::KwTypename)) {
        return ParserAccess<ParserStmtLocalTag>::probeTypenameDecl(*this);
    }
    if (isAlwaysDeclKeyword(current().kind) || ParserAccess<ParserStmtLocalTag>::looksLikeVoidOrAutoDecl(*this)) {
        return true;
    }
    if (isPrimitiveDeclKeyword(current().kind)) {
        return ParserAccess<ParserStmtLocalTag>::looksLikePrimitiveDecl(*this);
    }
    const bool startsId = check(compiler::lex::TokenKind::Identifier)
        || (check(compiler::lex::TokenKind::ColonColon) && (peekToken(1).kind == compiler::lex::TokenKind::Identifier));
    if (!startsId) {
        return false;
    }
    return ParserAccess<ParserStmtLocalTag>::looksLikeQualifiedIdDecl(*this);
}

Stmt* Parser::parseStatement()
{
    bool handled = false;
    Stmt* res    = ParserAccess<ParserStmtLocalTag>::parseLeadingStmtForm(*this, handled);
    if (handled) {
        return res;
    }
    res = ParserAccess<ParserStmtLocalTag>::parseTypeOrLabelStmtForm(*this, handled);
    if (handled) {
        return res;
    }
    res = ParserAccess<ParserStmtLocalTag>::parseControlFlowStmtForm(*this, handled);
    if (handled) {
        return res;
    }
    res = ParserAccess<ParserStmtLocalTag>::parseJumpOrAsmStmtForm(*this, handled);
    if (handled) {
        return res;
    }
    auto* exprStmt     = context_.create<ExprStmt>();
    exprStmt->location = current().location;
    exprStmt->expr     = parseCommaExpression();
    if ((exprStmt->expr == nullptr) || !expect(compiler::lex::TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return exprStmt;
}

Stmt* Parser::parseStructuredBindingStmt(bool isStatic, bool isThreadLocal)
{
    auto* sb          = context_.create<StructuredBindingStmt>();
    sb->location      = current().location;
    sb->isStatic      = isStatic;
    sb->isThreadLocal = isThreadLocal;
    if (!parseType(sb->declType) || !expect(compiler::lex::TokenKind::LBracket, "[")) {
        return nullptr;
    }
    while (!check(compiler::lex::TokenKind::RBracket) && !check(compiler::lex::TokenKind::EndOfFile)) {
        if (!check(compiler::lex::TokenKind::Identifier)) {
            reportError(
                compiler::diag::DiagnosticId::ExpectedToken, current().location, "structured binding identifier");
            return nullptr;
        }
        sb->names.push_back(advance().lexeme);
        if (!match(compiler::lex::TokenKind::Comma)) {
            break;
        }
    }
    if (sb->names.empty()) {
        reportError(compiler::diag::DiagnosticId::ExpectedToken, current().location, "structured binding identifier");
        return nullptr;
    }
    if (!expect(compiler::lex::TokenKind::RBracket, "]") || !detail::parseBindingInit(*this, sb)) {
        return nullptr;
    }
    return sb;
}

Stmt* Parser::parseVarDeclStmt(
    bool isStatic, bool isConstexpr, bool isConstinit, bool isThreadLocal, uint64_t alignAsBytes)
{
    const compiler::diag::SourceLocation startLoc = current().location;
    VarLeadingSpecs specs;
    specs.isStatic      = isStatic;
    specs.isConstexpr   = isConstexpr;
    specs.isConstinit   = isConstinit;
    specs.isThreadLocal = isThreadLocal;
    specs.alignAsBytes  = alignAsBytes;
    while (isVarSpecLoopStart(current(), peekToken(1))) {
        if (!detail::stepVarLeadingSpec(*this, specs)) {
            return nullptr;
        }
    }
    // Check for C++17/23 structured binding: [cv] auto [&/&&] [id0, id1, ...] = expr;.
    if (detail::isStructuredBindingStart(*this)) {
        return parseStructuredBindingStmt(specs.isStatic, specs.isThreadLocal);
    }
    auto* decl          = context_.create<VarDeclStmt>();
    decl->location      = startLoc;
    decl->isStatic      = specs.isStatic;
    decl->isConstexpr   = specs.isConstexpr;
    decl->isConstinit   = specs.isConstinit;
    decl->isThreadLocal = specs.isThreadLocal;
    decl->alignAsBytes  = specs.alignAsBytes;
    if (!parseType(decl->richType)) {
        return nullptr;
    }
    applyLeadingCvQuals(decl->richType, specs);
    const Type baseVarType = decl->richType;
    std::vector<Parser::DeclaratorChunk> chunks;
    if (!parseDeclarator(decl->name, chunks, true, false, false)) {
        return nullptr;
    }
    applyDeclaratorChunks(decl->richType, chunks);
    decl->type = decl->richType.toTypeKind();
    return detail::finishVarDecl(*this, startLoc, decl, specs, baseVarType);
}

Stmt* Parser::parseAsmStmt()
{
    const compiler::diag::SourceLocation startLoc = current().location;
    if (!expect(compiler::lex::TokenKind::KwAsm, "asm")) {
        return nullptr;
    }
    auto* stmt       = context_.create<AsmStmt>();
    stmt->location   = startLoc;
    stmt->isVolatile = match(compiler::lex::TokenKind::KwVolatile);
    if (!expect(compiler::lex::TokenKind::LParen, "(")) {
        return nullptr;
    }
    if (!check(compiler::lex::TokenKind::StringLiteral)) {
        reportError(compiler::diag::DiagnosticId::InvalidInlineAsm, current().location, "assembly template");
        return nullptr;
    }
    while (check(compiler::lex::TokenKind::StringLiteral)) {
        stmt->asmTemplate.append(advance().lexeme);
    }
    std::vector<std::pair<std::string, size_t>> namedOperands;
    if (!detail::parseAsmOperandsSection(*this, stmt, namedOperands)) {
        return nullptr;
    }
    rewriteAsmNamedOperands(stmt->asmTemplate, namedOperands);
    if (!expect(compiler::lex::TokenKind::RParen, ")") || !expect(compiler::lex::TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return stmt;
}

} // namespace compiler::parse
