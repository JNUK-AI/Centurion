/**
 * @file ParserStmtControl.cpp
 * @brief C++23 if, switch, while, do-while, for, range-for, and try statement parsing.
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

struct ParserStmtCtrlLocalTag { };

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserStmtCtrlLocalTag> {
    static Stmt* wrapInitAndStmt(Parser& p, const compiler::diag::SourceLocation& loc, Stmt* outerInit, Stmt* mainStmt)
    {
        if (outerInit == nullptr) {
            return mainStmt;
        }
        auto* wrap     = p.context_.create<CompoundStmt>();
        wrap->location = loc;
        wrap->statements.push_back(outerInit);
        wrap->statements.push_back(mainStmt);
        return wrap;
    }

    static Stmt* parseInitAliasStmt(Parser& p)
    {
        // [ISO/IEC 14882:2024 §8.5.1] Init-statements accept alias-declarations, not using-directives (P2360R0).
        TypeAliasDecl* alias = nullptr;
        UsingDecl* ud        = nullptr;
        if (!p.parseUsingDeclOrAlias(nullptr, true, &alias, &ud)) {
            return nullptr;
        }
        if ((alias == nullptr) || (ud != nullptr)) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "=");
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

    static bool parseConditionDecl(Parser& p, Stmt*& outDecl, Expr*& outRef)
    {
        auto* condDecl     = p.context_.create<VarDeclStmt>();
        condDecl->location = p.current().location;
        if (!p.parseType(condDecl->richType)) {
            return false;
        }
        std::vector<Parser::DeclaratorChunk> chunks;
        if (!p.parseDeclarator(condDecl->name, chunks, true, false, false)) {
            return false;
        }
        p.applyDeclaratorChunks(condDecl->richType, chunks);
        condDecl->type = condDecl->richType.toTypeKind();
        if (p.match(compiler::lex::TokenKind::Equal)) {
            condDecl->initializer = p.parseExpression();
            if (condDecl->initializer == nullptr) {
                return false;
            }
        } else if (p.match(compiler::lex::TokenKind::LBrace)) {
            if (!detail::parseSimpleBraceInitValues(p, condDecl, false)) {
                return false;
            }
        } else {
            return false;
        }
        outDecl       = condDecl;
        auto* ref     = p.context_.create<DeclRefExpr>();
        ref->location = condDecl->location;
        ref->name     = condDecl->name;
        outRef        = ref;
        return true;
    }

    static bool parseConditionAfterInit(Parser& p, Stmt* initStmt, Stmt*& outOuterInit, Stmt*& outInit, Expr*& outCond)
    {
        const size_t savedAfterInit = p.cursor_;
        if (p.looksLikeDeclaration()) {
            const bool oldProbe = p.silentProbe_;
            p.silentProbe_      = true;
            Stmt* condDecl      = nullptr;
            Expr* condRef       = nullptr;
            const bool okDecl   = parseConditionDecl(p, condDecl, condRef);
            p.silentProbe_      = oldProbe;
            if (okDecl && p.check(compiler::lex::TokenKind::RParen)) {
                outOuterInit = std::exchange(initStmt, nullptr);
                outInit      = condDecl;
                outCond      = condRef;
                return true;
            }
            p.cursor_ = savedAfterInit;
        }
        outInit = std::exchange(initStmt, nullptr);
        outCond = p.parseCommaExpression();
        return outCond != nullptr;
    }

    static bool parseConditionOrInit(Parser& p, Stmt*& outOuterInit, Stmt*& outInit, Expr*& outCond)
    {
        outOuterInit = nullptr;
        outInit      = nullptr;
        outCond      = nullptr;
        if (p.match(compiler::lex::TokenKind::Semicolon)) {
            outCond = p.parseCommaExpression();
            return outCond != nullptr;
        }
        if (p.check(compiler::lex::TokenKind::KwUsing)) {
            Stmt* aliasStmt = parseInitAliasStmt(p);
            return (aliasStmt != nullptr) && parseConditionAfterInit(p, aliasStmt, outOuterInit, outInit, outCond);
        }
        const size_t savedCond = p.cursor_;
        if (p.looksLikeDeclaration()) {
            const bool oldProbe = p.silentProbe_;
            p.silentProbe_      = true;
            Stmt* initDecl      = p.parseVarDeclStmt();
            p.silentProbe_      = oldProbe;
            if (initDecl != nullptr) {
                return parseConditionAfterInit(p, initDecl, outOuterInit, outInit, outCond);
            }
            p.cursor_ = savedCond;
            return parseConditionDecl(p, outInit, outCond);
        }
        Expr* first = p.parseCommaExpression();
        if (first == nullptr) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::Semicolon)) {
            auto* es     = p.context_.create<ExprStmt>();
            es->location = first->location;
            es->expr     = first;
            return parseConditionAfterInit(p, es, outOuterInit, outInit, outCond);
        }
        outCond = first;
        return true;
    }

    static Stmt* parseIfConstevalStmt(Parser& p, const compiler::diag::SourceLocation& ifLoc)
    {
        auto* ic     = p.context_.create<IfConstevalStmt>();
        ic->location = ifLoc;
        if (p.tokens_[p.cursor_ - 1u].kind != compiler::lex::TokenKind::KwConsteval) {
            p.advance();
            p.advance();
            ic->isNegated = true;
        }
        ic->constevalBranch = p.parseCompoundStmt();
        if (ic->constevalBranch == nullptr) {
            return nullptr;
        }
        if (p.match(compiler::lex::TokenKind::KwElse)) {
            ic->runtimeBranch = p.parseCompoundStmt();
            if (ic->runtimeBranch == nullptr) {
                return nullptr;
            }
        }
        return ic;
    }

    static Stmt* parseIfStmt(Parser& p)
    {
        // [ISO/IEC 14882:2024 §8.5.2] Selection statements: if [!] consteval, if constexpr, or if ([init;] cond).
        const compiler::diag::SourceLocation ifLoc = p.tokens_[p.cursor_ - 1u].location;
        const bool isConsteval                     = p.match(compiler::lex::TokenKind::KwConsteval)
            || (p.check(compiler::lex::TokenKind::Bang)
                && (p.peekToken(1).kind == compiler::lex::TokenKind::KwConsteval));
        if (isConsteval) {
            return parseIfConstevalStmt(p, ifLoc);
        }
        KnownTypeScopeGuard ifTypeGuard { p.knownTypeNames_, p.knownTypeNameCounts_, p.knownTypeNames_.size() };
        auto* ifStmt        = p.context_.create<IfStmt>();
        ifStmt->location    = ifLoc;
        ifStmt->isConstexpr = p.match(compiler::lex::TokenKind::KwConstexpr);
        Stmt* outerInit     = nullptr;
        if (!p.expect(compiler::lex::TokenKind::LParen, "(")
            || !parseConditionOrInit(p, outerInit, ifStmt->init, ifStmt->condition)
            || !p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return nullptr;
        }
        ifStmt->thenBranch = p.parseStatement();
        if (ifStmt->thenBranch == nullptr) {
            return nullptr;
        }
        if (p.match(compiler::lex::TokenKind::KwElse)) {
            ifStmt->elseBranch = p.parseStatement();
            if (ifStmt->elseBranch == nullptr) {
                return nullptr;
            }
        }
        return wrapInitAndStmt(p, ifLoc, outerInit, ifStmt);
    }

    static Stmt* parseTryStmt(Parser& p)
    {
        auto* ts     = p.context_.create<TryStmt>();
        ts->location = p.tokens_[p.cursor_ - 1u].location;
        ts->tryBody  = p.parseCompoundStmt();
        if ((ts->tryBody == nullptr) || !p.parseCatchClauses(ts->catches)) {
            return nullptr;
        }
        return ts;
    }

    static bool parseSwitchBodyItem(Parser& p, SwitchStmt* sw)
    {
        if (p.match(compiler::lex::TokenKind::KwCase)) {
            SwitchCase sc;
            sc.isDefault = false;
            sc.value     = p.parseExpression();
            if ((sc.value == nullptr) || !p.expect(compiler::lex::TokenKind::Colon, ":")) {
                return false;
            }
            sw->cases.push_back(std::move(sc));
            return true;
        }
        if (p.match(compiler::lex::TokenKind::KwDefault)) {
            SwitchCase sc;
            sc.isDefault = true;
            if (!p.expect(compiler::lex::TokenKind::Colon, ":")) {
                return false;
            }
            sw->cases.push_back(std::move(sc));
            return true;
        }
        Stmt* stmt = p.parseStatement();
        if (stmt == nullptr) {
            return false;
        }
        if (!sw->cases.empty()) {
            sw->cases.back().body.push_back(stmt);
        } else {
            sw->leadingStmts.push_back(stmt);
        }
        return true;
    }

    static Stmt* parseSwitchStmt(Parser& p)
    {
        KnownTypeScopeGuard switchTypeGuard { p.knownTypeNames_, p.knownTypeNameCounts_, p.knownTypeNames_.size() };
        auto* sw        = p.context_.create<SwitchStmt>();
        sw->location    = p.tokens_[p.cursor_ - 1u].location;
        Stmt* outerInit = nullptr;
        if (!p.expect(compiler::lex::TokenKind::LParen, "(")
            || !parseConditionOrInit(p, outerInit, sw->init, sw->condition)
            || !p.expect(compiler::lex::TokenKind::RParen, ")") || !p.expect(compiler::lex::TokenKind::LBrace, "{")) {
            return nullptr;
        }
        while (!p.check(compiler::lex::TokenKind::RBrace) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
            if (!parseSwitchBodyItem(p, sw)) {
                return nullptr;
            }
        }
        if (!p.expect(compiler::lex::TokenKind::RBrace, "}")) {
            return nullptr;
        }
        return wrapInitAndStmt(p, sw->location, outerInit, sw);
    }

    static Stmt* parseDoWhileStmt(Parser& p)
    {
        auto* dw     = p.context_.create<DoWhileStmt>();
        dw->location = p.tokens_[p.cursor_ - 1u].location;
        dw->body     = p.parseStatement();
        if ((dw->body == nullptr) || !p.expect(compiler::lex::TokenKind::KwWhile, "while")
            || !p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return nullptr;
        }
        dw->condition = p.parseCommaExpression();
        if ((dw->condition == nullptr) || !p.expect(compiler::lex::TokenKind::RParen, ")")
            || !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return dw;
    }

    static Stmt* wrapWhileDecl(
        Parser& p, const compiler::diag::SourceLocation& whileLoc, VarDeclStmt* condDecl, Stmt* origBody)
    {
        auto* condRef       = p.context_.create<DeclRefExpr>();
        condRef->location   = condDecl->location;
        condRef->name       = condDecl->name;
        auto* notCond       = p.context_.create<UnaryExpr>();
        notCond->location   = condDecl->location;
        notCond->op         = UnaryOp::LogicalNot;
        notCond->operand    = condRef;
        auto* brk           = p.context_.create<BreakStmt>();
        brk->location       = condDecl->location;
        auto* checkIf       = p.context_.create<IfStmt>();
        checkIf->location   = condDecl->location;
        checkIf->condition  = notCond;
        checkIf->thenBranch = brk;
        auto* wrap          = p.context_.create<CompoundStmt>();
        wrap->location      = whileLoc;
        wrap->statements.push_back(condDecl);
        wrap->statements.push_back(checkIf);
        wrap->statements.push_back(origBody);
        auto* alwaysTrue     = p.context_.create<BoolLiteralExpr>();
        alwaysTrue->location = whileLoc;
        alwaysTrue->value    = true;
        auto* ws             = p.context_.create<WhileStmt>();
        ws->location         = whileLoc;
        ws->condition        = alwaysTrue;
        ws->body             = wrap;
        return ws;
    }

    static Stmt* parseWhileDeclStmt(Parser& p, const compiler::diag::SourceLocation& whileLoc)
    {
        const compiler::diag::SourceLocation declLoc = p.current().location;
        Type condType;
        std::string condName;
        std::vector<Parser::DeclaratorChunk> condChunks;
        if (!p.parseType(condType) || !p.parseDeclarator(condName, condChunks, true, false, false)) {
            return nullptr;
        }
        p.applyDeclaratorChunks(condType, condChunks);
        auto* condDecl     = p.context_.create<VarDeclStmt>();
        condDecl->location = declLoc;
        condDecl->name     = condName;
        condDecl->richType = condType;
        condDecl->type     = condType.toTypeKind();
        if (p.match(compiler::lex::TokenKind::Equal)) {
            condDecl->initializer = p.parseExpression();
            if (condDecl->initializer == nullptr) {
                return nullptr;
            }
        } else if (p.match(compiler::lex::TokenKind::LBrace)) {
            if (!detail::parseSimpleBraceInitValues(p, condDecl, false)) {
                return nullptr;
            }
        } else {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "=");
            return nullptr;
        }
        if (!p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return nullptr;
        }
        Stmt* origBody = p.parseStatement();
        return (origBody != nullptr) ? wrapWhileDecl(p, whileLoc, condDecl, origBody) : nullptr;
    }

    static Stmt* parseWhileStmt(Parser& p)
    {
        const compiler::diag::SourceLocation whileLoc = p.tokens_[p.cursor_ - 1u].location;
        if (!p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return nullptr;
        }
        if (p.looksLikeDeclaration()) {
            return parseWhileDeclStmt(p, whileLoc);
        }
        auto* ws      = p.context_.create<WhileStmt>();
        ws->location  = whileLoc;
        ws->condition = p.parseCommaExpression();
        if ((ws->condition == nullptr) || !p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return nullptr;
        }
        ws->body = p.parseStatement();
        return (ws->body != nullptr) ? ws : nullptr;
    }

    static bool probeRangeForHeader(Parser& p, Type& probeType, std::string& probeName,
        std::vector<std::string>& bindingNames, bool& hasIllegalStorage, compiler::diag::SourceLocation& storageLoc)
    {
        while (isRangeForStorageToken(p.current())) {
            hasIllegalStorage = true;
            storageLoc        = p.current().location;
            p.advance();
        }
        const bool gotType = p.parseType(probeType);
        bool gotBinding    = false;
        if (gotType && (probeType.base == BaseTypeKind::Auto) && p.match(compiler::lex::TokenKind::LBracket)) {
            while (p.check(compiler::lex::TokenKind::Identifier)) {
                bindingNames.push_back(p.advance().lexeme);
                if (!p.match(compiler::lex::TokenKind::Comma)) {
                    break;
                }
            }
            gotBinding = !bindingNames.empty() && p.match(compiler::lex::TokenKind::RBracket);
        } else if (gotType && p.check(compiler::lex::TokenKind::Identifier)) {
            probeName  = p.advance().lexeme;
            gotBinding = true;
        } else {
            // Remaining headers cannot form a range-for binding.
        }
        return gotBinding && p.match(compiler::lex::TokenKind::Colon);
    }

    static RangeForStmt* tryParseRangeFor(Parser& p, const compiler::diag::SourceLocation& forLoc, Stmt* initStmt)
    {
        const size_t saved                        = p.cursor_;
        const bool oldProbe                       = p.silentProbe_;
        p.silentProbe_                            = true;
        bool hasIllegalStorage                    = false;
        compiler::diag::SourceLocation storageLoc = forLoc;
        Type probeType;
        std::string probeName;
        std::vector<std::string> bindingNames;
        const bool isRangeFor
            = probeRangeForHeader(p, probeType, probeName, bindingNames, hasIllegalStorage, storageLoc);
        p.silentProbe_ = oldProbe;
        if (!isRangeFor) {
            p.cursor_ = saved;
            return nullptr;
        }
        if (hasIllegalStorage) {
            // [ISO/IEC 14882:2024 §8.6.5] Range-for declaration cannot use storage-class specifiers.
            p.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, storageLoc, "range-for variable storage class");
        }
        auto* rf         = p.context_.create<RangeForStmt>();
        rf->location     = forLoc;
        rf->init         = std::exchange(initStmt, nullptr);
        rf->varType      = probeType;
        rf->varName      = std::move(probeName);
        rf->bindingNames = std::move(bindingNames);
        rf->isRef        = probeType.isReference;
        rf->rangeExpr    = p.parseCommaExpression();
        if ((rf->rangeExpr == nullptr) || !p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return nullptr;
        }
        rf->body = p.parseStatement();
        return (rf->body != nullptr) ? rf : nullptr;
    }

    static Stmt* parseForInitStmt(Parser& p)
    {
        if (p.check(compiler::lex::TokenKind::KwUsing)) {
            return parseInitAliasStmt(p);
        }
        if (p.looksLikeDeclaration()) {
            return p.parseVarDeclStmt();
        }
        auto* initExpr     = p.context_.create<ExprStmt>();
        initExpr->location = p.current().location;
        initExpr->expr     = p.parseCommaExpression();
        if ((initExpr->expr == nullptr) || !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return initExpr;
    }

    static Stmt* parseForStmt(Parser& p)
    {
        KnownTypeScopeGuard forTypeGuard { p.knownTypeNames_, p.knownTypeNameCounts_, p.knownTypeNames_.size() };
        const compiler::diag::SourceLocation forLoc = p.tokens_[p.cursor_ - 1u].location;
        if (!p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return nullptr;
        }
        if (!p.check(compiler::lex::TokenKind::Semicolon)) {
            RangeForStmt* rf = tryParseRangeFor(p, forLoc, nullptr);
            if (rf != nullptr) {
                return rf;
            }
        }
        Stmt* initStmt = nullptr;
        if (!p.match(compiler::lex::TokenKind::Semicolon)) {
            initStmt = parseForInitStmt(p);
            if (initStmt == nullptr) {
                return nullptr;
            }
            if (!p.check(compiler::lex::TokenKind::Semicolon)) {
                RangeForStmt* rf = tryParseRangeFor(p, forLoc, initStmt);
                if (rf != nullptr) {
                    return rf;
                }
            }
        }
        return finishClassicForStmt(p, forLoc, initStmt);
    }

    static Stmt* finishClassicForStmt(Parser& p, const compiler::diag::SourceLocation& forLoc, Stmt* initStmt)
    {
        auto* fs     = p.context_.create<ForStmt>();
        fs->location = forLoc;
        fs->init     = std::exchange(initStmt, nullptr);
        if (!p.check(compiler::lex::TokenKind::Semicolon)) {
            fs->condition = p.parseCommaExpression();
            if (fs->condition == nullptr) {
                return nullptr;
            }
        }
        if (!p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        if (!p.check(compiler::lex::TokenKind::RParen)) {
            fs->increment = p.parseCommaExpression();
            if (fs->increment == nullptr) {
                return nullptr;
            }
        }
        if (!p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return nullptr;
        }
        fs->body = p.parseStatement();
        return (fs->body != nullptr) ? fs : nullptr;
    }
};

namespace detail {

Stmt* parseDoWhileStmt(Parser& p)
{
    return ParserAccess<ParserStmtCtrlLocalTag>::parseDoWhileStmt(p);
}

Stmt* parseForStmt(Parser& p)
{
    return ParserAccess<ParserStmtCtrlLocalTag>::parseForStmt(p);
}

Stmt* parseIfStmt(Parser& p)
{
    return ParserAccess<ParserStmtCtrlLocalTag>::parseIfStmt(p);
}

Stmt* parseSwitchStmt(Parser& p)
{
    return ParserAccess<ParserStmtCtrlLocalTag>::parseSwitchStmt(p);
}

Stmt* parseTryStmt(Parser& p)
{
    return ParserAccess<ParserStmtCtrlLocalTag>::parseTryStmt(p);
}

Stmt* parseWhileStmt(Parser& p)
{
    return ParserAccess<ParserStmtCtrlLocalTag>::parseWhileStmt(p);
}

} // namespace detail

/// @endcond

} // namespace compiler::parse
