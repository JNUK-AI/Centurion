/**
 * @file ParserDeclType.cpp
 * @brief C++23 declarator prefix/postfix chunks and template-argument list parsing.
 */
#include "ParserDeclInternal.hpp"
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

struct ParserDeclTypeLocalTag { };

static const std::array<compiler::lex::TokenKind, 20> kTemplateArgFollowTokens = { {
    compiler::lex::TokenKind::LParen,
    compiler::lex::TokenKind::Identifier,
    compiler::lex::TokenKind::KwAuto,
    compiler::lex::TokenKind::Star,
    compiler::lex::TokenKind::Amp,
    compiler::lex::TokenKind::AmpAmp,
    compiler::lex::TokenKind::Ellipsis,
    compiler::lex::TokenKind::Comma,
    compiler::lex::TokenKind::Greater,
    compiler::lex::TokenKind::ShiftRight,
    compiler::lex::TokenKind::RParen,
    compiler::lex::TokenKind::Semicolon,
    compiler::lex::TokenKind::PipePipe,
    compiler::lex::TokenKind::Question,
    compiler::lex::TokenKind::Colon,
    compiler::lex::TokenKind::EqualEqual,
    compiler::lex::TokenKind::BangEqual,
    compiler::lex::TokenKind::LBrace,
    compiler::lex::TokenKind::ColonColon,
    compiler::lex::TokenKind::ColonColon,
} };

static const std::array<compiler::lex::TokenKind, 7> kCompareLookalikeTokens = { {
    compiler::lex::TokenKind::IntLiteral,
    compiler::lex::TokenKind::FloatLiteral,
    compiler::lex::TokenKind::StringLiteral,
    compiler::lex::TokenKind::CharLiteral,
    compiler::lex::TokenKind::KwTrue,
    compiler::lex::TokenKind::KwFalse,
    compiler::lex::TokenKind::LParen,
} };

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserDeclTypeLocalTag> {
    static void consumeChunkCvQuals(Parser& p, CVQualifiers& quals)
    {
        while (p.check(compiler::lex::TokenKind::KwConst) || p.check(compiler::lex::TokenKind::KwVolatile)) {
            if (p.match(compiler::lex::TokenKind::KwConst)) {
                quals.isConst = true;
            } else if (p.match(compiler::lex::TokenKind::KwVolatile)) {
                quals.isVolatile = true;
            } else {
                // No action required.
            }
        }
    }

    static bool tryConsumeMemberPointerChunk(Parser& p, std::vector<Parser::DeclaratorChunk>& prefixChunks)
    {
        if (!p.check(compiler::lex::TokenKind::Identifier) && !p.check(compiler::lex::TokenKind::ColonColon)) {
            return false;
        }
        const size_t saved = p.cursor_;
        p.match(compiler::lex::TokenKind::ColonColon);
        std::string cls;
        while (p.check(compiler::lex::TokenKind::Identifier)) {
            if (!cls.empty()) {
                cls.append("::");
            }
            cls.append(p.advance().lexeme);
            if (!p.match(compiler::lex::TokenKind::ColonColon)) {
                p.cursor_ = saved;
                return false;
            }
            if (p.match(compiler::lex::TokenKind::Star)) {
                Parser::DeclaratorChunk mp;
                mp.kind        = Parser::DeclaratorChunkKind::MemberPointer;
                mp.memberClass = std::move(cls);
                consumeChunkCvQuals(p, mp.quals);
                prefixChunks.push_back(std::move(mp));
                return true;
            }
        }
        p.cursor_ = saved;
        return false;
    }

    static void parseDeclaratorPrefixChunks(Parser& p, std::vector<Parser::DeclaratorChunk>& prefixChunks)
    {
        while (true) {
            if (p.check(compiler::lex::TokenKind::KwAttribute)
                || (p.check(compiler::lex::TokenKind::LBracket)
                    && (p.peekToken(1).kind == compiler::lex::TokenKind::LBracket))) {
                bool dummyPacked = false;
                p.parseAttributes(dummyPacked);
                continue;
            }
            if (p.match(compiler::lex::TokenKind::Star)) {
                Parser::DeclaratorChunk ptr;
                ptr.kind = Parser::DeclaratorChunkKind::Pointer;
                consumeChunkCvQuals(p, ptr.quals);
                prefixChunks.push_back(std::move(ptr));
                continue;
            }
            if (p.match(compiler::lex::TokenKind::AmpAmp)) {
                Parser::DeclaratorChunk rref;
                rref.kind = Parser::DeclaratorChunkKind::RValueRef;
                prefixChunks.push_back(std::move(rref));
                continue;
            }
            if (p.match(compiler::lex::TokenKind::Amp)) {
                Parser::DeclaratorChunk lref;
                lref.kind = Parser::DeclaratorChunkKind::LValueRef;
                prefixChunks.push_back(std::move(lref));
                continue;
            }
            if (!tryConsumeMemberPointerChunk(p, prefixChunks)) {
                break;
            }
        }
    }

    static bool looksLikeGroupedDeclarator(Parser& p)
    {
        if (!p.check(compiler::lex::TokenKind::LParen)) {
            return false;
        }
        const compiler::lex::TokenKind next1 = p.peekToken(1).kind;
        if ((next1 == compiler::lex::TokenKind::Star) || (next1 == compiler::lex::TokenKind::Amp)
            || (next1 == compiler::lex::TokenKind::AmpAmp) || (next1 == compiler::lex::TokenKind::LParen)
            || (next1 == compiler::lex::TokenKind::KwAttribute)) {
            return true;
        }
        const size_t saved = p.cursor_;
        p.advance();
        bool isMemPtr = false;
        p.match(compiler::lex::TokenKind::ColonColon);
        while (p.check(compiler::lex::TokenKind::Identifier)) {
            p.advance();
            if (!p.match(compiler::lex::TokenKind::ColonColon)) {
                break;
            }
            if (p.check(compiler::lex::TokenKind::Star)) {
                isMemPtr = true;
                break;
            }
        }
        p.cursor_ = saved;
        return isMemPtr;
    }

    static bool consumeScopeTemplateArgs(Parser& p, std::string& qualName)
    {
        if (!p.check(compiler::lex::TokenKind::Less)) {
            return false;
        }
        const size_t savedArgs = p.cursor_;
        std::string argText;
        int depth = 0;
        while (!p.check(compiler::lex::TokenKind::EndOfFile)) {
            const compiler::lex::Token tok = p.advance();
            argText.append(tok.lexeme);
            if (tok.kind == compiler::lex::TokenKind::Less) {
                ++depth;
                continue;
            }
            if (tok.kind == compiler::lex::TokenKind::Greater) {
                --depth;
                if (depth <= 0) {
                    if (p.check(compiler::lex::TokenKind::ColonColon)) {
                        qualName.append(argText);
                        return true;
                    }
                    break;
                }
                continue;
            }
            if (tok.kind == compiler::lex::TokenKind::ShiftRight) {
                depth -= 2;
                if (depth <= 0) {
                    if (p.check(compiler::lex::TokenKind::ColonColon)) {
                        qualName.append(argText);
                        return true;
                    }
                    break;
                }
                continue;
            }
            if ((tok.kind == compiler::lex::TokenKind::Semicolon) || (tok.kind == compiler::lex::TokenKind::LBrace)
                || (tok.kind == compiler::lex::TokenKind::RBrace)) {
                break;
            }
        }
        p.cursor_ = savedArgs;
        return false;
    }

    static bool parseQualifiedDeclaratorId(Parser& p, std::string& outName)
    {
        const size_t savedQual = p.cursor_;
        std::string qualName   = p.advance().lexeme;
        consumeScopeTemplateArgs(p, qualName);
        const bool hasScope = p.check(compiler::lex::TokenKind::ColonColon)
            && ((p.peekToken(1).kind == compiler::lex::TokenKind::Identifier)
                || (p.peekToken(1).kind == compiler::lex::TokenKind::Tilde));
        if (!hasScope) {
            outName = std::move(qualName);
            return true;
        }
        bool sawTilde = false;
        while (p.match(compiler::lex::TokenKind::ColonColon)) {
            if (p.match(compiler::lex::TokenKind::Tilde)) {
                sawTilde = true;
            }
            if (p.check(compiler::lex::TokenKind::Identifier) && (p.current().lexeme == "operator")) {
                std::string opName;
                if (!p.parseOperatorName(opName)) {
                    p.cursor_ = savedQual;
                    outName   = p.advance().lexeme;
                    return true;
                }
                qualName.append("::");
                qualName.append(opName);
                break;
            }
            if (!p.check(compiler::lex::TokenKind::Identifier)) {
                break;
            }
            qualName.append("::");
            if (sawTilde) {
                qualName.push_back('~');
                sawTilde = false;
            }
            qualName.append(p.advance().lexeme);
            consumeScopeTemplateArgs(p, qualName);
        }
        if (isQualDeclFollow(p.current().kind)) {
            outName = std::move(qualName);
        } else {
            p.cursor_ = savedQual;
            outName   = p.advance().lexeme;
        }
        return true;
    }

    static bool parseArraySuffixChunk(Parser& p, std::vector<Parser::DeclaratorChunk>& postfixChunks)
    {
        Parser::DeclaratorChunk arr;
        arr.kind = Parser::DeclaratorChunkKind::Array;
        if (!p.check(compiler::lex::TokenKind::RBracket)) {
            const bool nextIsRBracket = (p.peekToken(1).kind == compiler::lex::TokenKind::RBracket);
            if (p.check(compiler::lex::TokenKind::IntLiteral) && nextIsRBracket) {
                arr.arrayLength = static_cast<uint64_t>(p.advance().intValue);
            } else if (p.check(compiler::lex::TokenKind::Identifier) && nextIsRBracket) {
                arr.arrayLengthParam = p.advance().lexeme;
            } else {
                Expr* lenExpr = p.parseExpression();
                if (lenExpr == nullptr) {
                    return false;
                }
                arr.arrayLengthExpr = lenExpr;
                const auto* il      = dynamic_cast<const IntLiteralExpr*>(lenExpr);
                const auto* qref    = dynamic_cast<const QualifiedRefExpr*>(lenExpr);
                if (il != nullptr) {
                    arr.arrayLength = static_cast<uint64_t>(il->value);
                } else if ((qref != nullptr) && qref->templateArgs.empty()) {
                    std::string qname;
                    for (size_t si = 0u; si < qref->scopes.size(); ++si) {
                        if (si > 0u) {
                            qname.append("::");
                        }
                        qname.append(qref->scopes[si]);
                    }
                    arr.arrayLengthParam = qname.empty() ? qref->name : (qname + "::" + qref->name);
                } else {
                    // Leave arbitrary non-qualified constant expressions in arrayLengthExpr.
                }
            }
        }
        if (!p.expect(compiler::lex::TokenKind::RBracket, "]")) {
            return false;
        }
        postfixChunks.push_back(std::move(arr));
        return true;
    }

    static bool parseDeclaratorPostfixChunks(
        Parser& p, std::vector<Parser::DeclaratorChunk>& postfixChunks, bool allowName, bool enableFuncSuffix)
    {
        while (true) {
            if (p.check(compiler::lex::TokenKind::LBracket)
                && (p.peekToken(1).kind == compiler::lex::TokenKind::LBracket)) {
                break;
            }
            if (p.match(compiler::lex::TokenKind::LBracket)) {
                if (!parseArraySuffixChunk(p, postfixChunks)) {
                    return false;
                }
                continue;
            }
            if (enableFuncSuffix && p.check(compiler::lex::TokenKind::LParen)) {
                bool stop = false;
                if (!tryParseFunctionSuffixChunk(p, postfixChunks, allowName, stop)) {
                    return false;
                }
                if (stop) {
                    break;
                }
                continue;
            }
            break;
        }
        return true;
    }

    static bool tryParseFunctionSuffixChunk(
        Parser& p, std::vector<Parser::DeclaratorChunk>& postfixChunks, bool allowName, bool& stop)
    {
        const size_t savedFn = p.cursor_;
        const bool oldProbe  = p.silentProbe_;
        if (allowName) {
            p.silentProbe_ = true;
        }
        p.advance();
        Parser::DeclaratorChunk fn;
        fn.kind             = Parser::DeclaratorChunkKind::Function;
        const bool okParams = p.parseParamList(fn.params, true, true, &fn.isVariadic);
        p.silentProbe_      = oldProbe;
        if (!okParams) {
            if (allowName) {
                p.cursor_ = savedFn;
                stop      = true;
                return true;
            }
            return false;
        }
        if (!detail::parseFnChunkQuals(p, fn)) {
            return false;
        }
        postfixChunks.push_back(std::move(fn));
        return true;
    }

    static bool atTemplateArgBoundary(const Parser& p)
    {
        return p.check(compiler::lex::TokenKind::Comma) || p.check(compiler::lex::TokenKind::Greater)
            || p.check(compiler::lex::TokenKind::ShiftRight) || p.check(compiler::lex::TokenKind::Ellipsis)
            || p.pendingRightAngle_;
    }

    static bool tryParseSimpleNttpArg(Parser& p, Type& arg, bool& parsedArg)
    {
        if (!p.check(compiler::lex::TokenKind::KwTrue) && !p.check(compiler::lex::TokenKind::KwFalse)
            && !p.check(compiler::lex::TokenKind::IntLiteral)) {
            return false;
        }
        const size_t argStart          = p.cursor_;
        const bool argPending          = p.pendingRightAngle_;
        const compiler::lex::Token tok = p.advance();
        if (!atTemplateArgBoundary(p)) {
            p.cursor_            = argStart;
            p.pendingRightAngle_ = argPending;
            return false;
        }
        arg.base = BaseTypeKind::TemplateParam;
        if (tok.kind == compiler::lex::TokenKind::KwTrue) {
            arg.structName = "true";
        } else if (tok.kind == compiler::lex::TokenKind::KwFalse) {
            arg.structName = "false";
        } else {
            arg.structName = std::to_string(tok.intValue);
        }
        parsedArg = true;
        return true;
    }

    static bool parseOneTemplateArg(Parser& p, Type& arg, bool& outUsedExprArg)
    {
        const size_t argStart = p.cursor_;
        const bool argPending = p.pendingRightAngle_;
        bool parsedArg        = false;
        tryParseSimpleNttpArg(p, arg, parsedArg);
        if (!parsedArg && p.parseTypeId(arg) && atTemplateArgBoundary(p)) {
            parsedArg = true;
        }
        if (!parsedArg) {
            p.cursor_            = argStart;
            p.pendingRightAngle_ = argPending;
            arg                  = Type {};
            Expr* nttp           = nullptr;
            {
                ScopedBoolGuard tmplExprGuard(p.parsingTemplateArgExpr_, true);
                nttp = p.parseLogicalOr();
            }
            if ((nttp == nullptr) || !atTemplateArgBoundary(p)) {
                return false;
            }
            arg.base        = BaseTypeKind::TemplateParam;
            arg.nonTypeExpr = nttp;
            outUsedExprArg  = true;
        }
        if (p.match(compiler::lex::TokenKind::Ellipsis)) {
            arg.isPackExpansion = true;
        }
        return true;
    }

    static bool maybeParseTemplateArgs(Parser& p, std::vector<Type>& dstArgs, bool& outHadArgs, bool& outUsedExprArg)
    {
        outHadArgs     = false;
        outUsedExprArg = false;
        if (!p.check(compiler::lex::TokenKind::Less)) {
            return true;
        }
        const size_t saved             = p.cursor_;
        const bool savedPendingGreater = p.pendingRightAngle_;
        const bool oldProbe            = p.silentProbe_;
        p.silentProbe_                 = true;
        p.advance();
        if (p.matchTemplateGreater()) {
            p.silentProbe_ = oldProbe;
            outHadArgs     = true;
            return true;
        }
        while (true) {
            Type arg;
            if (!parseOneTemplateArg(p, arg, outUsedExprArg)) {
                p.cursor_            = saved;
                p.pendingRightAngle_ = savedPendingGreater;
                dstArgs.clear();
                p.silentProbe_ = oldProbe;
                return false;
            }
            dstArgs.push_back(std::move(arg));
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        if (!p.matchTemplateGreater()) {
            p.cursor_            = saved;
            p.pendingRightAngle_ = savedPendingGreater;
            dstArgs.clear();
            p.silentProbe_ = oldProbe;
            return false;
        }
        p.silentProbe_ = oldProbe;
        outHadArgs     = true;
        return true;
    }

    static bool isTemplateArgsFollowValid(
        const Parser& p, bool forceTemplate, bool isKnownSeg, bool usedExprArg, bool hasLogicalTop)
    {
        // Reject `x < y || z > 36` misparsed as a template-id when a comparison RHS follows '>'.
        const bool isCompare = hasLogicalTop && !forceTemplate && !p.check(compiler::lex::TokenKind::ColonColon)
            && tokenIn(p.current().kind, kCompareLookalikeTokens.data(), kCompareLookalikeTokens.size());
        if (isCompare) {
            return false;
        }
        if (forceTemplate || p.check(compiler::lex::TokenKind::ColonColon) || isKnownSeg) {
            return true;
        }
        if (usedExprArg) {
            return !hasLogicalTop && p.check(compiler::lex::TokenKind::LParen);
        }
        return tokenIn(p.current().kind, kTemplateArgFollowTokens.data(), kTemplateArgFollowTokens.size());
    }

    static void tryAttachSegmentArgs(
        Parser& p, const std::string& name, std::vector<Type>& dstArgs, bool& dstHasArgs, bool forceTemplate)
    {
        if (!p.check(compiler::lex::TokenKind::Less)) {
            return;
        }
        const size_t saved             = p.cursor_;
        const bool savedPendingGreater = p.pendingRightAngle_;
        std::vector<Type> candidateArgs;
        bool candHadArgs = false;
        bool usedExprArg = false;
        const bool isKnownSeg
            = forceTemplate || p.isKnownTypeName(name) || p.isKnownConceptName(name) || p.isKnownFuncTemplateName(name);
        const bool okTemplateArgs = maybeParseTemplateArgs(p, candidateArgs, candHadArgs, usedExprArg);
        const bool hasLogicalTop  = usedExprArg
            && std::any_of(candidateArgs.begin(), candidateArgs.end(),
                [](const Type& a) { return (a.nonTypeExpr != nullptr) && hasTopLevelLogicalOp(a.nonTypeExpr); });
        if (okTemplateArgs && isTemplateArgsFollowValid(p, forceTemplate, isKnownSeg, usedExprArg, hasLogicalTop)) {
            dstArgs    = std::move(candidateArgs);
            dstHasArgs = candHadArgs;
        } else {
            p.cursor_            = saved;
            p.pendingRightAngle_ = savedPendingGreater;
        }
    }

    static bool parseExplicitFuncInstantiation(Parser& p, TranslationUnit* tu, ExplicitInstantiationDecl* ei)
    {
        Type retType;
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> scopeArgs;
        std::string name;
        std::vector<ParamDecl> params;
        if (!p.parseType(retType) || !p.parseQualifiedName(scopes, scopeArgs, name, ei->templateArgs)
            || !p.expect(compiler::lex::TokenKind::LParen, "(") || !p.parseParamList(params, false, true)) {
            return false;
        }
        ei->name = p.qualifyName(joinScopes(scopes, name));
        for (const ParamDecl& param : params) {
            ei->funcParamTypes.push_back(param.richType);
        }
        while (p.match(compiler::lex::TokenKind::KwConst) || p.match(compiler::lex::TokenKind::KwVolatile)) { }
        if (p.check(compiler::lex::TokenKind::KwNoexcept) || p.check(compiler::lex::TokenKind::KwThrow)) {
            bool ignored = false;
            if (!p.parseNoexceptSpecifier(ignored)) {
                return false;
            }
        }
        if (!p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return false;
        }
        tu->explicitInstantiations.push_back(ei);
        return true;
    }

    static bool parseStructBodyAndTrailer(Parser& p, StructDecl* sd, bool isClass, bool expectTrailingSemicolon,
        const compiler::diag::SourceLocation& startLoc)
    {
        if (p.match(compiler::lex::TokenKind::Colon) && !detail::parseStructBaseList(p, sd, isClass)) {
            return false;
        }
        if (!p.expect(compiler::lex::TokenKind::LBrace, "{")) {
            return false;
        }
        std::vector<std::string> forwardNestedTypes;
        ScopedKnownTypePop nestedGuard { p.knownTypeNames_, p.knownTypeNameCounts_, forwardNestedTypes };
        detail::preRegisterNestedTypes(p, forwardNestedTypes);
        AccessSpecifier currentAccess = isClass ? AccessSpecifier::Private : AccessSpecifier::Public;
        while (!p.check(compiler::lex::TokenKind::RBrace) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
            if (!detail::parseOneStructMember(p, sd, sd->name, currentAccess, startLoc)) {
                return false;
            }
        }
        if (!p.expect(compiler::lex::TokenKind::RBrace, "}")) {
            return false;
        }
        bool trailingPacked = false;
        p.parseAttributes(trailingPacked);
        sd->isPacked = sd->isPacked || trailingPacked;
        return !expectTrailingSemicolon || p.expect(compiler::lex::TokenKind::Semicolon, ";");
    }
};

namespace detail {

bool looksLikeGroupedDeclarator(Parser& p)
{
    return ParserAccess<ParserDeclTypeLocalTag>::looksLikeGroupedDeclarator(p);
}

bool parseDeclaratorPostfixChunks(
    Parser& p, std::vector<Parser::DeclaratorChunk>& postfixChunks, bool allowName, bool enableFuncSuffix)
{
    return ParserAccess<ParserDeclTypeLocalTag>::parseDeclaratorPostfixChunks(
        p, postfixChunks, allowName, enableFuncSuffix);
}

void parseDeclaratorPrefixChunks(Parser& p, std::vector<Parser::DeclaratorChunk>& prefixChunks)
{
    ParserAccess<ParserDeclTypeLocalTag>::parseDeclaratorPrefixChunks(p, prefixChunks);
}

bool parseQualifiedDeclaratorId(Parser& p, std::string& outName)
{
    return ParserAccess<ParserDeclTypeLocalTag>::parseQualifiedDeclaratorId(p, outName);
}

void tryAttachSegmentArgs(
    Parser& p, const std::string& name, std::vector<Type>& dstArgs, bool& dstHasArgs, bool forceTemplate)
{
    ParserAccess<ParserDeclTypeLocalTag>::tryAttachSegmentArgs(p, name, dstArgs, dstHasArgs, forceTemplate);
}

bool parseExplicitFuncInstantiation(Parser& p, TranslationUnit* tu, ExplicitInstantiationDecl* eid)
{
    return ParserAccess<ParserDeclTypeLocalTag>::parseExplicitFuncInstantiation(p, tu, eid);
}

bool parseStructBodyAndTrailer(Parser& p, StructDecl* sd, bool isClass, bool expectTrailingSemicolon,
    const compiler::diag::SourceLocation& startLoc)
{
    return ParserAccess<ParserDeclTypeLocalTag>::parseStructBodyAndTrailer(
        p, sd, isClass, expectTrailingSemicolon, startLoc);
}

} // namespace detail

/// @endcond

} // namespace compiler::parse
