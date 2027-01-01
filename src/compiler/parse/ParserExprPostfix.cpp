/**
 * @file ParserExprPostfix.cpp
 * @brief C++23 postfix calls, subscripts, member access, literals, casts, and identifier primaries.
 */
#include "ParserExprInternal.hpp"
#include "ParserInternal.hpp"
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

struct ParserExprPostfixLocalTag { };

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserExprPostfixLocalTag> {
    static Expr* parseCallPostfix(Parser& p, Expr* expr)
    {
        auto* call       = p.context_.create<CallExpr>();
        call->location   = expr->location;
        call->calleeExpr = expr;
        populateCallCalleeInfo(call, expr);
        return detail::parseParenExprList(p, call->args) ? call : nullptr;
    }

    static Expr* parseSubscriptPostfix(Parser& p, Expr* expr)
    {
        const compiler::diag::SourceLocation loc = p.tokens_[p.cursor_ - 1u].location;
        auto* sub                                = p.context_.create<SubscriptExpr>();
        sub->location                            = loc;
        sub->base                                = std::exchange(expr, nullptr);
        if (!p.check(compiler::lex::TokenKind::RBracket)) {
            while (true) {
                Expr* idx = p.parseExpression();
                if (idx == nullptr) {
                    return nullptr;
                }
                sub->indices.push_back(detail::wrapIfPack(p, idx));
                if (!p.match(compiler::lex::TokenKind::Comma)) {
                    break;
                }
            }
        }
        if (!p.expect(compiler::lex::TokenKind::RBracket, "]")) {
            return nullptr;
        }
        sub->index = sub->indices.empty() ? nullptr : sub->indices[0];
        return sub;
    }

    static bool parseMemberOpTemplateArg(Parser& p, Type& arg)
    {
        if (p.check(compiler::lex::TokenKind::KwTrue) || p.check(compiler::lex::TokenKind::KwFalse)
            || p.check(compiler::lex::TokenKind::IntLiteral)) {
            const compiler::lex::Token tok = p.advance();
            arg.base                       = BaseTypeKind::TemplateParam;
            if (tok.kind == compiler::lex::TokenKind::KwTrue) {
                arg.structName = "true";
            } else if (tok.kind == compiler::lex::TokenKind::KwFalse) {
                arg.structName = "false";
            } else {
                arg.structName = std::to_string(tok.intValue);
            }
            return true;
        }
        return p.parseTypeId(arg);
    }

    static bool parseMemberOpTemplateArgs(Parser& p, MemberExpr* mem, bool sawDotTemplate)
    {
        // [ISO/IEC 14882:2024 §13.3] Parse explicit template arguments on member operator calls.
        const size_t saved             = p.cursor_;
        const bool savedPendingGreater = p.pendingRightAngle_;
        const bool oldProbe            = p.silentProbe_;
        if (!sawDotTemplate) {
            p.silentProbe_ = true;
        }
        std::vector<Type> opArgs;
        bool ok = true;
        p.advance();
        if (!p.matchTemplateGreater()) {
            while (ok) {
                Type arg;
                if (!parseMemberOpTemplateArg(p, arg)) {
                    ok = false;
                    break;
                }
                if (p.match(compiler::lex::TokenKind::Ellipsis)) {
                    arg.isPackExpansion = true;
                }
                opArgs.push_back(std::move(arg));
                if (!p.match(compiler::lex::TokenKind::Comma)) {
                    break;
                }
            }
            ok = ok && p.matchTemplateGreater();
        }
        if (!sawDotTemplate) {
            p.silentProbe_ = oldProbe;
            if (!ok || !p.check(compiler::lex::TokenKind::LParen)) {
                p.cursor_            = saved;
                p.pendingRightAngle_ = savedPendingGreater;
                return true;
            }
        } else if (!ok) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, ">");
            return false;
        } else {
            // Explicit .template operator<...> succeeded.
        }
        mem->templateArgs    = std::move(opArgs);
        mem->hasTemplateArgs = true;
        return true;
    }

    static Expr* parseMemberPostfix(Parser& p, Expr* expr)
    {
        const compiler::lex::Token opTok = p.advance();
        auto* mem                        = p.context_.create<MemberExpr>();
        mem->location                    = opTok.location;
        mem->base                        = std::exchange(expr, nullptr);
        mem->isArrow                     = (opTok.kind == compiler::lex::TokenKind::Arrow);
        const bool sawDotTemplate        = p.match(compiler::lex::TokenKind::KwTemplate);
        if (p.match(compiler::lex::TokenKind::Tilde)) {
            if (!p.check(compiler::lex::TokenKind::Identifier)) {
                p.reportError(
                    compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "destructor identifier");
                return nullptr;
            }
            mem->memberName = "~" + p.advance().lexeme;
            return mem;
        }
        if (p.check(compiler::lex::TokenKind::Identifier) && (p.current().lexeme == "operator")) {
            if (!p.parseOperatorName(mem->memberName)) {
                return nullptr;
            }
            if (p.check(compiler::lex::TokenKind::Less) && !parseMemberOpTemplateArgs(p, mem, sawDotTemplate)) {
                return nullptr;
            }
            return mem;
        }
        if (p.check(compiler::lex::TokenKind::Identifier) || p.check(compiler::lex::TokenKind::ColonColon)) {
            std::vector<std::string> scopes;
            std::vector<std::vector<Type>> scopeArgs;
            std::string mName;
            std::vector<Type> mArgs;
            if (!p.parseQualifiedName(scopes, scopeArgs, mName, mArgs)) {
                return nullptr;
            }
            mem->memberName = joinScopeList(scopes, mName);
            if (!mArgs.empty()) {
                mem->templateArgs    = std::move(mArgs);
                mem->hasTemplateArgs = true;
            }
            return mem;
        }
        p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "member name");
        return nullptr;
    }

    static Expr* parseNamedCastPrimary(Parser& p)
    {
        // [ISO/IEC 14882:2024 §7.6.1.1] Named casts are postfix-expressions supporting trailing [i], ., ->, ().
        const compiler::lex::Token castTok = p.advance();
        Type targetType;
        if (!p.expect(compiler::lex::TokenKind::Less, "<") || !p.parseTypeId(targetType)
            || !p.expect(compiler::lex::TokenKind::Greater, ">") || !p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return nullptr;
        }
        Expr* inner = p.parseCommaExpression();
        if ((inner == nullptr) || !p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return nullptr;
        }
        if (castTok.kind == compiler::lex::TokenKind::KwDynamicCast) {
            auto* dcast       = p.context_.create<DynamicCastExpr>();
            dcast->location   = castTok.location;
            dcast->targetType = targetType;
            dcast->expr       = inner;
            return dcast;
        }
        auto* castExpr       = p.context_.create<CastExpr>();
        castExpr->location   = castTok.location;
        castExpr->targetType = targetType;
        castExpr->expr       = inner;
        if (castTok.kind == compiler::lex::TokenKind::KwStaticCast) {
            castExpr->kind = CastKind::Static;
        } else if (castTok.kind == compiler::lex::TokenKind::KwReinterpretCast) {
            castExpr->kind = CastKind::Reinterpret;
        } else {
            castExpr->kind = CastKind::Const;
        }
        return castExpr;
    }

    static Expr* parseIntLiteralPrimary(Parser& p)
    {
        const compiler::lex::Token tok = p.advance();
        auto* lit                      = p.context_.create<IntLiteralExpr>();
        lit->location                  = tok.location;
        lit->value                     = tok.intValue;
        lit->isUnsigned                = tok.isUnsigned;
        lit->isLongLong                = tok.isLongLong;
        lit->is64Bit                   = isIntLiteral64Bit(tok);
        if (tok.udlSuffix.empty()) {
            return lit;
        }
        // [ISO/IEC 14882:2024 §5.13.8] Rewrite integer user-defined literal to operator""suffix call.
        if ((tok.udlSuffix.front() != '_') && !isStdLiteralSuffix(tok.udlSuffix)) {
            p.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, tok.location, "reserved literal suffix " + tok.udlSuffix);
        }
        lit->isUnsigned = true;
        lit->isLongLong = true;
        lit->is64Bit    = true;
        auto* call      = p.context_.create<CallExpr>();
        call->location  = tok.location;
        call->callee    = "operator\"\"" + tok.udlSuffix;
        call->args.push_back(lit);
        return call;
    }

    static Expr* parseFloatLiteralPrimary(Parser& p)
    {
        const compiler::lex::Token tok = p.advance();
        auto* lit                      = p.context_.create<FloatLiteralExpr>();
        lit->location                  = tok.location;
        lit->value                     = tok.floatValue;
        lit->isFloat32                 = tok.isFloat32;
        if (tok.udlSuffix.empty()) {
            return lit;
        }
        // [ISO/IEC 14882:2024 §5.13.8] Rewrite floating-point UDL to operator""suffix call.
        if ((tok.udlSuffix.front() != '_') && !isStdLiteralSuffix(tok.udlSuffix)) {
            p.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, tok.location, "reserved literal suffix " + tok.udlSuffix);
        }
        lit->isFloat32     = false;
        lit->richType.base = BaseTypeKind::LongDouble;
        auto* call         = p.context_.create<CallExpr>();
        call->location     = tok.location;
        call->callee       = "operator\"\"" + tok.udlSuffix;
        call->args.push_back(lit);
        return call;
    }

    static Expr* parseCharLiteralPrimary(Parser& p)
    {
        const compiler::lex::Token tok = p.advance();
        auto* lit                      = p.context_.create<IntLiteralExpr>();
        lit->location                  = tok.location;
        lit->value                     = tok.intValue;
        lit->is64Bit                   = false;
        applyCharLiteralEncoding(tok, lit);
        if (tok.udlSuffix.empty()) {
            return lit;
        }
        auto* call     = p.context_.create<CallExpr>();
        call->location = tok.location;
        call->callee   = "operator\"\"" + tok.udlSuffix;
        call->args.push_back(lit);
        return call;
    }

    static Expr* parseStringLiteralPrimary(Parser& p)
    {
        const compiler::lex::Token first      = p.advance();
        std::string udlSuffix                 = first.udlSuffix;
        std::string combined                  = first.lexeme;
        compiler::lex::LiteralEncoding litEnc = first.encoding;
        while (p.check(compiler::lex::TokenKind::StringLiteral)) {
            const compiler::lex::Token nextStr = p.advance();
            if (!nextStr.udlSuffix.empty()) {
                if (udlSuffix.empty()) {
                    udlSuffix = nextStr.udlSuffix;
                } else if (udlSuffix != nextStr.udlSuffix) {
                    p.reportError(compiler::diag::DiagnosticId::ExpectedToken, nextStr.location, "matching UDL suffix");
                    return nullptr;
                } else {
                    // Matching UDL suffix accepted.
                }
            }
            if ((litEnc == compiler::lex::LiteralEncoding::Ordinary)
                && (nextStr.encoding != compiler::lex::LiteralEncoding::Ordinary)) {
                litEnc = nextStr.encoding;
            }
            combined.append(nextStr.lexeme);
        }
        auto* lit         = p.context_.create<StringLiteralExpr>();
        lit->location     = first.location;
        lit->value        = std::move(combined);
        lit->encodingKind = static_cast<uint8_t>(litEnc);
        if (udlSuffix.empty()) {
            return lit;
        }
        // [ISO/IEC 14882:2024 §5.13.8] Rewrite string UDL to operator""suffix(ptr, len) call.
        auto* lenLit       = p.context_.create<IntLiteralExpr>();
        lenLit->location   = first.location;
        lenLit->value      = static_cast<int64_t>(lit->value.size());
        lenLit->isUnsigned = true;
        lenLit->is64Bit    = true;
        auto* call         = p.context_.create<CallExpr>();
        call->location     = first.location;
        call->callee       = "operator\"\"" + udlSuffix;
        call->args.push_back(lit);
        call->args.push_back(lenLit);
        return call;
    }

    static Expr* parseAutoDecayPrimary(Parser& p)
    {
        const compiler::diag::SourceLocation loc = p.tokens_[p.cursor_ - 1u].location;
        const bool isBraced                      = p.match(compiler::lex::TokenKind::LBrace);
        if (!isBraced && !p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return nullptr;
        }
        const compiler::lex::TokenKind closeKind
            = isBraced ? compiler::lex::TokenKind::RBrace : compiler::lex::TokenKind::RParen;
        const char* closeDetail = isBraced ? "}" : ")";
        if (p.check(closeKind)) {
            p.reportError(
                compiler::diag::DiagnosticId::ExpectedExpression, p.current().location, "auto decay-copy operand");
            return nullptr;
        }
        Expr* operand = p.parseExpression();
        if ((operand == nullptr) || !p.expect(closeKind, closeDetail)) {
            return nullptr;
        }
        auto* ad     = p.context_.create<AutoDecayExpr>();
        ad->location = loc;
        ad->operand  = operand;
        ad->isBraced = isBraced;
        return ad;
    }

    static void probeDecltypeTemplateArgs(Parser& p, QualifiedRefExpr* qref)
    {
        if (!p.check(compiler::lex::TokenKind::Less)) {
            return;
        }
        const size_t savedArgs = p.cursor_;
        const bool oldProbe    = p.silentProbe_;
        p.silentProbe_         = true;
        p.advance();
        std::vector<Type> parsedArgs;
        bool okArgs = true;
        while (!p.check(compiler::lex::TokenKind::Greater) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
            Type argT;
            if (!p.parseTypeId(argT)) {
                okArgs = false;
                break;
            }
            parsedArgs.push_back(std::move(argT));
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        if (okArgs && p.expectTemplateGreater()) {
            qref->hasTemplateArgs = true;
            qref->templateArgs    = std::move(parsedArgs);
        } else {
            p.cursor_ = savedArgs;
        }
        p.silentProbe_ = oldProbe;
    }

    static Expr* parseDecltypeQualifiedRef(Parser& p, const compiler::diag::SourceLocation& loc, const Type& dt)
    {
        auto* qref              = p.context_.create<QualifiedRefExpr>();
        qref->location          = loc;
        qref->scopeDecltypeExpr = dt.decltypeExpr;
        if (p.check(compiler::lex::TokenKind::Identifier) && (p.current().lexeme == "operator")) {
            if (!p.parseOperatorName(qref->name)) {
                return nullptr;
            }
        } else if (p.check(compiler::lex::TokenKind::Identifier)) {
            qref->name = p.advance().lexeme;
        } else {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "qualified identifier");
            return nullptr;
        }
        probeDecltypeTemplateArgs(p, qref);
        return qref;
    }

    static Expr* parseDecltypePrimary(Parser& p)
    {
        // [ISO/IEC 14882:2024 §9.2.9.5] Support decltype(expr)::member and decltype(expr)(...) in expressions.
        const compiler::diag::SourceLocation loc = p.current().location;
        Type dt;
        if (!p.parseType(dt)) {
            return nullptr;
        }
        if (!dt.memberTypeName.empty() && !p.check(compiler::lex::TokenKind::LParen)
            && !p.check(compiler::lex::TokenKind::LBrace)) {
            auto* qref              = p.context_.create<QualifiedRefExpr>();
            qref->location          = loc;
            qref->scopeDecltypeExpr = dt.decltypeExpr;
            qref->name              = dt.memberTypeName;
            probeDecltypeTemplateArgs(p, qref);
            return qref;
        }
        if (p.match(compiler::lex::TokenKind::ColonColon)) {
            return parseDecltypeQualifiedRef(p, loc, dt);
        }
        const bool isBraced = p.match(compiler::lex::TokenKind::LBrace);
        if (!isBraced && !p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return nullptr;
        }
        const compiler::lex::TokenKind closeKind
            = isBraced ? compiler::lex::TokenKind::RBrace : compiler::lex::TokenKind::RParen;
        const char* closeDetail = isBraced ? "}" : ")";
        std::vector<Expr*> args;
        if (!p.check(closeKind)) {
            while (true) {
                Expr* arg = p.parseAssignment();
                if (arg == nullptr) {
                    return nullptr;
                }
                args.push_back(arg);
                if (!p.match(compiler::lex::TokenKind::Comma)) {
                    break;
                }
            }
        }
        if (!p.expect(closeKind, closeDetail)) {
            return nullptr;
        }
        if (!isBraced && (args.size() == 1u)) {
            auto* castExpr       = p.context_.create<CastExpr>();
            castExpr->location   = loc;
            castExpr->kind       = CastKind::Static;
            castExpr->targetType = dt;
            castExpr->expr       = args[0];
            return castExpr;
        }
        auto* il     = p.context_.create<InitListExpr>();
        il->location = loc;
        il->richType = dt;
        il->elements = std::move(args);
        return il;
    }

    static Expr* makeDefaultFunctionalCastValue(
        Parser& p, const compiler::diag::SourceLocation& loc, const Type& castType)
    {
        if ((castType.base == BaseTypeKind::Void) && !castType.isPointer()) {
            // [ISO/IEC 14882:2024 §7.6.1.4] Functional-style cast to cv-void discards operand.
            auto* dummy          = p.context_.create<IntLiteralExpr>();
            dummy->location      = loc;
            dummy->value         = 0;
            auto* castExpr       = p.context_.create<CastExpr>();
            castExpr->location   = loc;
            castExpr->kind       = CastKind::Static;
            castExpr->targetType = castType;
            castExpr->expr       = dummy;
            return castExpr;
        }
        if (castType.isFloatingPoint()) {
            auto* fl      = p.context_.create<FloatLiteralExpr>();
            fl->location  = loc;
            fl->value     = 0.0;
            fl->isFloat32 = (castType.base == BaseTypeKind::Float32);
            fl->richType  = castType;
            return fl;
        }
        if (castType.base == BaseTypeKind::Bool) {
            auto* bl     = p.context_.create<BoolLiteralExpr>();
            bl->location = loc;
            bl->value    = false;
            return bl;
        }
        auto* il       = p.context_.create<IntLiteralExpr>();
        il->location   = loc;
        il->value      = 0;
        il->is64Bit    = ((castType.base == BaseTypeKind::Int64) || (castType.base == BaseTypeKind::UInt64));
        il->isUnsigned = castType.isUnsigned();
        il->richType   = castType;
        return il;
    }

    static Expr* parseFunctionalCastPrimary(Parser& p)
    {
        const compiler::diag::SourceLocation loc = p.current().location;
        Type castType;
        if (!p.parseType(castType)) {
            return nullptr;
        }
        const bool isBraced = p.match(compiler::lex::TokenKind::LBrace);
        if (!isBraced && !p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return nullptr;
        }
        const compiler::lex::TokenKind closeKind
            = isBraced ? compiler::lex::TokenKind::RBrace : compiler::lex::TokenKind::RParen;
        const char* closeDetail = isBraced ? "}" : ")";
        if (p.match(closeKind)) {
            return makeDefaultFunctionalCastValue(p, loc, castType);
        }
        Expr* inner = p.parseExpression();
        if ((inner == nullptr) || !p.expect(closeKind, closeDetail)) {
            return nullptr;
        }
        auto* castExpr       = p.context_.create<CastExpr>();
        castExpr->location   = loc;
        castExpr->kind       = CastKind::Static;
        castExpr->targetType = castType;
        castExpr->expr       = inner;
        return castExpr;
    }

    static Expr* parseOperatorRefPrimary(Parser& p)
    {
        const compiler::diag::SourceLocation loc = p.current().location;
        const bool isGlobalQualified             = p.match(compiler::lex::TokenKind::ColonColon);
        std::string opName;
        if (!p.parseOperatorName(opName)) {
            return nullptr;
        }
        if (isGlobalQualified) {
            auto* qref              = p.context_.create<QualifiedRefExpr>();
            qref->location          = loc;
            qref->name              = std::move(opName);
            qref->isGlobalQualified = true;
            return qref;
        }
        auto* ref     = p.context_.create<DeclRefExpr>();
        ref->location = loc;
        ref->name     = std::move(opName);
        return ref;
    }

    static bool parseDesignatedInitListBody(Parser& p, InitListExpr* init)
    {
        while (!p.check(compiler::lex::TokenKind::RBrace) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
            std::string desig;
            if (p.match(compiler::lex::TokenKind::Dot)) {
                if (!p.check(compiler::lex::TokenKind::Identifier)) {
                    p.reportError(
                        compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "field designator");
                    return false;
                }
                desig = p.advance().lexeme;
                if (!p.match(compiler::lex::TokenKind::Equal) && !p.check(compiler::lex::TokenKind::LBrace)) {
                    p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "=");
                    return false;
                }
            }
            Expr* elem = p.parseExpression();
            if (elem == nullptr) {
                return false;
            }
            init->elements.push_back(detail::wrapIfPack(p, elem));
            init->designators.push_back(std::move(desig));
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        return p.expect(compiler::lex::TokenKind::RBrace, "}");
    }

    static std::string resolveLocalTypeAlias(
        const Parser& p, const std::vector<std::string>& scopes, const std::string& name)
    {
        std::string fullName = joinScopeList(scopes, name);
        if (!scopes.empty()) {
            return fullName;
        }
        using RevIter = decltype((p.localTypeScopes_).rbegin());
        for (RevIter it = p.localTypeScopes_.rbegin(); it != p.localTypeScopes_.rend(); ++it) {
            const decltype((*it).end()) lit = it->find(name);
            if (lit != it->end()) {
                return lit->second;
            }
        }
        return fullName;
    }

    static Expr* parseIdentifierPrimary(Parser& p)
    {
        const compiler::diag::SourceLocation loc = p.current().location;
        const bool isGlobalQualified             = p.check(compiler::lex::TokenKind::ColonColon);
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> scopeArgs;
        std::vector<bool> scopeHasArgs;
        std::string name;
        std::vector<Type> tArgs;
        bool hasArgs = false;
        if (!p.parseQualifiedName(scopes, scopeArgs, name, tArgs, &hasArgs, &scopeHasArgs)) {
            return nullptr;
        }
        std::string fullName  = resolveLocalTypeAlias(p, scopes, name);
        const bool isTypeInit = p.isKnownTypeName(name) || p.isKnownTypeName(fullName);
        // [ISO/IEC 14882:2024 §13.5.3] Keep '{' for function body inside a requires-clause.
        if (p.check(compiler::lex::TokenKind::LBrace) && isTypeInit && !p.inRequiresClause_) {
            p.advance();
            auto* init         = p.context_.create<InitListExpr>();
            init->location     = loc;
            init->typeName     = fullName;
            init->templateArgs = std::move(tArgs);
            return parseDesignatedInitListBody(p, init) ? init : nullptr;
        }
        if (!isGlobalQualified && scopes.empty() && tArgs.empty() && !hasArgs) {
            auto* ref     = p.context_.create<DeclRefExpr>();
            ref->location = loc;
            if (fullName != name) {
                ref->name = std::move(fullName);
            } else {
                ref->name = std::move(name);
            }
            return ref;
        }
        auto* qref                 = p.context_.create<QualifiedRefExpr>();
        qref->location             = loc;
        qref->scopes               = std::move(scopes);
        qref->scopeTemplateArgs    = std::move(scopeArgs);
        qref->scopeHasTemplateArgs = std::move(scopeHasArgs);
        qref->name                 = std::move(name);
        qref->templateArgs         = std::move(tArgs);
        qref->hasTemplateArgs      = hasArgs;
        qref->isGlobalQualified    = isGlobalQualified;
        return qref;
    }
};

namespace detail {

Expr* parseCallPostfix(Parser& p, Expr* expr)
{
    return ParserAccess<ParserExprPostfixLocalTag>::parseCallPostfix(p, expr);
}

bool parseDesignatedInitListBody(Parser& p, InitListExpr* init)
{
    return ParserAccess<ParserExprPostfixLocalTag>::parseDesignatedInitListBody(p, init);
}

Expr* parseMemberPostfix(Parser& p, Expr* expr)
{
    return ParserAccess<ParserExprPostfixLocalTag>::parseMemberPostfix(p, expr);
}

Expr* parseNamedCastPrimary(Parser& p)
{
    return ParserAccess<ParserExprPostfixLocalTag>::parseNamedCastPrimary(p);
}

Expr* parseSubscriptPostfix(Parser& p, Expr* expr)
{
    return ParserAccess<ParserExprPostfixLocalTag>::parseSubscriptPostfix(p, expr);
}

Expr* parseAutoDecayPrimary(Parser& p)
{
    return ParserAccess<ParserExprPostfixLocalTag>::parseAutoDecayPrimary(p);
}

Expr* parseCharLiteralPrimary(Parser& p)
{
    return ParserAccess<ParserExprPostfixLocalTag>::parseCharLiteralPrimary(p);
}

Expr* parseDecltypePrimary(Parser& p)
{
    return ParserAccess<ParserExprPostfixLocalTag>::parseDecltypePrimary(p);
}

Expr* parseFloatLiteralPrimary(Parser& p)
{
    return ParserAccess<ParserExprPostfixLocalTag>::parseFloatLiteralPrimary(p);
}

Expr* parseFunctionalCastPrimary(Parser& p)
{
    return ParserAccess<ParserExprPostfixLocalTag>::parseFunctionalCastPrimary(p);
}

Expr* parseIdentifierPrimary(Parser& p)
{
    return ParserAccess<ParserExprPostfixLocalTag>::parseIdentifierPrimary(p);
}

Expr* parseIntLiteralPrimary(Parser& p)
{
    return ParserAccess<ParserExprPostfixLocalTag>::parseIntLiteralPrimary(p);
}

Expr* parseOperatorRefPrimary(Parser& p)
{
    return ParserAccess<ParserExprPostfixLocalTag>::parseOperatorRefPrimary(p);
}

Expr* parseStringLiteralPrimary(Parser& p)
{
    return ParserAccess<ParserExprPostfixLocalTag>::parseStringLiteralPrimary(p);
}

} // namespace detail

/// @endcond

} // namespace compiler::parse
