/**
 * @file ParserStmtVar.cpp
 * @brief C++23 local variable declarations, initialisers, structured bindings, and inline asm.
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

struct ParserStmtVarLocalTag { };

bool hasPackInitElem(const std::vector<Expr*>& vals)
{
    for (const Expr* iv : vals) {
        if (dynamic_cast<const PackExpansionExpr*>(iv) != nullptr) {
            return true;
        }
    }
    return false;
}

void deduceLocalArrayLength(ASTContext& ctx, VarDeclStmt* decl)
{
    // @satisfies REQ-CPP23-9.4-01-L01
    if (hasPackInitElem(decl->initValues) || (decl->richType.arrayLength != 0)
        || !decl->richType.arrayLengthParam.empty() || (decl->richType.arrayLengthExpr != nullptr)
        || decl->initValues.empty() || !decl->richType.canonicalType.isValid()) {
        return;
    }
    if (ctx.types().kindOf(decl->richType.canonicalType) != TypeNodeKind::Array) {
        return;
    }
    decl->richType.arrayLength      = decl->initValues.size();
    decl->richType.isUnboundedArray = false;
    const QualType elemQt           = ctx.types().nodeOf(decl->richType.canonicalType.id).elementType;
    decl->richType.canonicalType    = ctx.types().getArrayOf(elemQt, decl->richType.arrayLength);
}

void deduceLocalStringArrayLength(ASTContext& ctx, VarDeclStmt* decl)
{
    auto* strLit = dynamic_cast<StringLiteralExpr*>(decl->initializer);
    if ((strLit == nullptr) || (decl->richType.arrayLength != 0) || !decl->richType.arrayLengthParam.empty()
        || (decl->richType.arrayLengthExpr != nullptr) || !decl->richType.canonicalType.isValid()) {
        return;
    }
    if (ctx.types().kindOf(decl->richType.canonicalType) != TypeNodeKind::Array) {
        return;
    }
    // [ISO/IEC 14882:2024 §9.4.3] Deduce char array bound from string literal initialiser.
    decl->richType.arrayLength      = strLit->value.size() + 1u;
    decl->richType.isUnboundedArray = false;
    const QualType elemQt           = ctx.types().nodeOf(decl->richType.canonicalType.id).elementType;
    decl->richType.canonicalType    = ctx.types().getArrayOf(elemQt, decl->richType.arrayLength);
}

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserStmtVarLocalTag> {
    static bool parseSimpleBraceInitValues(Parser& p, VarDeclStmt* decl, bool allowPack)
    {
        decl->hasBraceInit = true;
        while (!p.check(compiler::lex::TokenKind::RBrace) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
            Expr* elem = p.parseExpression();
            if (elem == nullptr) {
                return false;
            }
            if (allowPack && p.match(compiler::lex::TokenKind::Ellipsis)) {
                auto* pack     = p.context_.create<PackExpansionExpr>();
                pack->location = elem->location;
                pack->pattern  = elem;
                elem           = pack;
            }
            decl->initValues.push_back(elem);
            if (!allowPack) {
                decl->initDesignators.emplace_back();
            }
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        return p.expect(compiler::lex::TokenKind::RBrace, "}");
    }

    static bool parseBindingInit(Parser& p, StructuredBindingStmt* sb)
    {
        if (!p.match(compiler::lex::TokenKind::Equal) && !p.match(compiler::lex::TokenKind::LBrace)
            && !p.match(compiler::lex::TokenKind::LParen)) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "=");
            return false;
        }
        const compiler::lex::TokenKind openTok = p.tokens_[p.cursor_ - 1u].kind;
        sb->initializer                        = p.parseExpression();
        if (sb->initializer == nullptr) {
            return false;
        }
        if ((openTok == compiler::lex::TokenKind::LBrace) && !p.expect(compiler::lex::TokenKind::RBrace, "}")) {
            return false;
        }
        if ((openTok == compiler::lex::TokenKind::LParen) && !p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return false;
        }
        return p.expect(compiler::lex::TokenKind::Semicolon, ";");
    }

    static bool stepVarLeadingSpec(Parser& p, VarLeadingSpecs& specs)
    {
        if (p.match(compiler::lex::TokenKind::KwConst)) {
            specs.leadingConst = true;
            return true;
        }
        if (p.match(compiler::lex::TokenKind::KwVolatile)) {
            specs.leadingVolatile = true;
            return true;
        }
        if (p.match(compiler::lex::TokenKind::KwStatic)) {
            specs.isStatic = true;
            return true;
        }
        if (p.match(compiler::lex::TokenKind::KwConstexpr)) {
            specs.isConstexpr = true;
            return true;
        }
        if (p.match(compiler::lex::TokenKind::KwConstinit)) {
            specs.isConstinit = true;
            return true;
        }
        if (p.match(compiler::lex::TokenKind::KwThreadLocal)) {
            specs.isThreadLocal = true;
            return true;
        }
        if (p.check(compiler::lex::TokenKind::Identifier) && (p.current().lexeme == "register")) {
            p.advance();
            return true;
        }
        return p.parseAlignas(specs.alignAsBytes);
    }

    static bool isStructuredBindingStart(Parser& p)
    {
        const size_t savedBind = p.cursor_;
        const bool oldProbe    = p.silentProbe_;
        p.silentProbe_         = true;
        Type probeAuto;
        const bool isSb = p.parseType(probeAuto) && (probeAuto.base == BaseTypeKind::Auto)
            && p.check(compiler::lex::TokenKind::LBracket);
        p.silentProbe_ = oldProbe;
        p.cursor_      = savedBind;
        return isSb;
    }

    static bool areProtoParamsValid(const Parser& p, const std::vector<ParamDecl>& protoParams)
    {
        // [ISO/IEC 14882:2024 §8.9] Reject unresolved qualified non-type names in block-scope prototype probe.
        for (const ParamDecl& param : protoParams) {
            if ((param.name.rfind("__anon_param_", 0) != 0) || (param.richType.base != BaseTypeKind::Struct)
                || param.richType.hasTemplateArgs) {
                continue;
            }
            const size_t sep = param.richType.structName.rfind("::");
            const std::string leaf
                = (sep == std::string::npos) ? param.richType.structName : param.richType.structName.substr(sep + 2u);
            if (!p.isKnownTypeName(param.richType.structName) && !p.isKnownTypeName(leaf)) {
                return false;
            }
        }
        return true;
    }

    static Stmt* tryParseBlockPrototype(
        Parser& p, const compiler::diag::SourceLocation& startLoc, const VarDeclStmt* decl, bool& handled)
    {
        if (!p.check(compiler::lex::TokenKind::LParen)) {
            return nullptr;
        }
        const size_t savedFn = p.cursor_;
        const bool oldProbe  = p.silentProbe_;
        p.silentProbe_       = true;
        p.advance();
        bool looksLikeProto = isBuiltinTypeToken(p.current().kind) || p.check(compiler::lex::TokenKind::KwAuto);
        if (!looksLikeProto && p.check(compiler::lex::TokenKind::Identifier)) {
            looksLikeProto = p.isKnownTypeName(p.current().lexeme);
        }
        std::vector<ParamDecl> protoParams;
        bool protoVariadic = false;
        bool okProto       = looksLikeProto && p.parseParamList(protoParams, false, true, &protoVariadic)
            && p.check(compiler::lex::TokenKind::Semicolon);
        if (okProto) {
            okProto = areProtoParamsValid(p, protoParams);
        }
        p.silentProbe_ = oldProbe;
        if (!okProto) {
            p.cursor_ = savedFn;
            return nullptr;
        }
        handled                  = true;
        auto* proto              = p.context_.create<FunctionDecl>();
        proto->location          = startLoc;
        proto->name              = decl->name;
        proto->qualifiedName     = decl->name;
        proto->linkage           = p.currentFunctionLinkage_;
        proto->returnRichType    = decl->richType;
        proto->returnType        = decl->richType.toTypeKind();
        proto->params            = std::move(protoParams);
        proto->isVariadic        = protoVariadic;
        proto->isDeclarationOnly = true;
        p.pendingFunctions_.push_back(proto);
        p.advance();
        return detail::makeEmptyCompound(p, startLoc);
    }

    static bool parseDesignatedBraceInit(Parser& p, VarDeclStmt* decl)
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
            if (p.match(compiler::lex::TokenKind::Ellipsis)) {
                auto* pack     = p.context_.create<PackExpansionExpr>();
                pack->location = elem->location;
                pack->pattern  = elem;
                elem           = pack;
            }
            decl->initValues.push_back(elem);
            decl->initDesignators.push_back(std::move(desig));
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        decl->hasBraceInit = true;
        return p.expect(compiler::lex::TokenKind::RBrace, "}");
    }

    static bool parseParenVarInit(Parser& p, VarDeclStmt* decl, bool useAssignment)
    {
        if (!p.check(compiler::lex::TokenKind::RParen)) {
            while (true) {
                Expr* arg = useAssignment ? p.parseAssignment() : p.parseExpression();
                if (arg == nullptr) {
                    return false;
                }
                decl->initValues.push_back(arg);
                if (!p.match(compiler::lex::TokenKind::Comma)) {
                    break;
                }
            }
        }
        if (!p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return false;
        }
        if ((decl->initValues.size() == 1u) && (decl->richType.base != BaseTypeKind::Struct)) {
            decl->initializer = decl->initValues[0];
            decl->initValues.clear();
        }
        return true;
    }

    static bool parsePrimaryVarInit(Parser& p, VarDeclStmt* decl)
    {
        if (p.match(compiler::lex::TokenKind::Equal)) {
            if (p.match(compiler::lex::TokenKind::LBrace)) {
                if (!parseDesignatedBraceInit(p, decl)) {
                    return false;
                }
                deduceLocalArrayLength(p.context_, decl);
                return true;
            }
            decl->initializer = p.parseExpression();
            if (decl->initializer == nullptr) {
                return false;
            }
            deduceLocalStringArrayLength(p.context_, decl);
            return true;
        }
        if (p.match(compiler::lex::TokenKind::LParen)) {
            return parseParenVarInit(p, decl, false);
        }
        if (p.match(compiler::lex::TokenKind::LBrace)) {
            if (!parseDesignatedBraceInit(p, decl)) {
                return false;
            }
            deduceLocalArrayLength(p.context_, decl);
            return true;
        }
        return true;
    }

    static bool parseNextVarInit(Parser& p, VarDeclStmt* nextDecl)
    {
        if (p.match(compiler::lex::TokenKind::Equal)) {
            if (p.match(compiler::lex::TokenKind::LBrace)) {
                InitListExpr* il = p.parseBracedInitList(p.tokens_[p.cursor_ - 1u].location);
                if (il == nullptr) {
                    return false;
                }
                nextDecl->initValues      = std::move(il->elements);
                nextDecl->initDesignators = std::move(il->designators);
                nextDecl->hasBraceInit    = true;
                deduceLocalArrayLength(p.context_, nextDecl);
                return true;
            }
            nextDecl->initializer = p.parseAssignment();
            if (nextDecl->initializer != nullptr) {
                deduceLocalStringArrayLength(p.context_, nextDecl);
            }
            return nextDecl->initializer != nullptr;
        }
        if (p.match(compiler::lex::TokenKind::LBrace)) {
            InitListExpr* il = p.parseBracedInitList(p.tokens_[p.cursor_ - 1u].location);
            if (il == nullptr) {
                return false;
            }
            nextDecl->initValues      = std::move(il->elements);
            nextDecl->initDesignators = std::move(il->designators);
            nextDecl->hasBraceInit    = true;
            deduceLocalArrayLength(p.context_, nextDecl);
            return true;
        }
        if (p.match(compiler::lex::TokenKind::LParen)) {
            return parseParenVarInit(p, nextDecl, true);
        }
        return true;
    }

    static Stmt* parseCommaVarDecls(Parser& p, const compiler::diag::SourceLocation& startLoc, VarDeclStmt* firstDecl,
        const VarLeadingSpecs& specs, const Type& baseVarType)
    {
        // [ISO/IEC 14882:2024 §9.3] Support comma-separated local declarators (e.g. int a = 1, b = 2;).
        auto* wrap               = p.context_.create<CompoundStmt>();
        wrap->location           = startLoc;
        wrap->isTransparentScope = true;
        wrap->statements.push_back(firstDecl);
        while (p.match(compiler::lex::TokenKind::Comma)) {
            auto* nextDecl          = p.context_.create<VarDeclStmt>();
            nextDecl->location      = p.current().location;
            nextDecl->isStatic      = specs.isStatic;
            nextDecl->isConstexpr   = specs.isConstexpr;
            nextDecl->isConstinit   = specs.isConstinit;
            nextDecl->isThreadLocal = specs.isThreadLocal;
            nextDecl->alignAsBytes  = specs.alignAsBytes;
            nextDecl->richType      = baseVarType;
            std::vector<Parser::DeclaratorChunk> nextChunks;
            if (!p.parseDeclarator(nextDecl->name, nextChunks, true, false, false)) {
                return nullptr;
            }
            p.applyDeclaratorChunks(nextDecl->richType, nextChunks);
            nextDecl->type = nextDecl->richType.toTypeKind();
            if (!parseNextVarInit(p, nextDecl)) {
                return nullptr;
            }
            wrap->statements.push_back(nextDecl);
        }
        return p.expect(compiler::lex::TokenKind::Semicolon, ";") ? wrap : nullptr;
    }

    static bool parseAsmOperandList(Parser& p, std::vector<AsmOperand>& outList,
        std::vector<std::pair<std::string, size_t>>& namedOperands, size_t& operandIndex)
    {
        if (p.check(compiler::lex::TokenKind::Colon) || p.check(compiler::lex::TokenKind::ColonColon)
            || p.check(compiler::lex::TokenKind::RParen)) {
            return true;
        }
        while (true) {
            if (p.match(compiler::lex::TokenKind::LBracket)) {
                if (!p.check(compiler::lex::TokenKind::Identifier)) {
                    p.reportError(compiler::diag::DiagnosticId::InvalidInlineAsm, p.current().location, "operand name");
                    return false;
                }
                namedOperands.emplace_back(p.advance().lexeme, operandIndex);
                if (!p.expect(compiler::lex::TokenKind::RBracket, "]")) {
                    return false;
                }
            }
            if (!p.check(compiler::lex::TokenKind::StringLiteral)) {
                p.reportError(
                    compiler::diag::DiagnosticId::InvalidInlineAsm, p.current().location, "operand constraint");
                return false;
            }
            AsmOperand op;
            op.constraint = p.advance().lexeme;
            if (!p.expect(compiler::lex::TokenKind::LParen, "(")) {
                return false;
            }
            op.expr = p.parseExpression();
            if ((op.expr == nullptr) || !p.expect(compiler::lex::TokenKind::RParen, ")")) {
                return false;
            }
            outList.push_back(std::move(op));
            ++operandIndex;
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        return true;
    }

    static void parseAsmClobbers(Parser& p, AsmStmt* stmt)
    {
        while (p.check(compiler::lex::TokenKind::StringLiteral)) {
            stmt->clobbers.push_back(p.advance().lexeme);
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
    }

    static bool parseAsmOperandsSection(
        Parser& p, AsmStmt* stmt, std::vector<std::pair<std::string, size_t>>& namedOperands)
    {
        size_t operandIndex = 0;
        if (p.match(compiler::lex::TokenKind::Colon)) {
            if (!parseAsmOperandList(p, stmt->outputs, namedOperands, operandIndex)) {
                return false;
            }
            if (p.match(compiler::lex::TokenKind::Colon)) {
                if (!parseAsmOperandList(p, stmt->inputs, namedOperands, operandIndex)) {
                    return false;
                }
                if (p.match(compiler::lex::TokenKind::Colon)) {
                    parseAsmClobbers(p, stmt);
                }
            } else if (p.match(compiler::lex::TokenKind::ColonColon)) {
                parseAsmClobbers(p, stmt);
            } else {
                // Output-only asm statement has no input or clobber section.
            }
            return true;
        }
        if (p.match(compiler::lex::TokenKind::ColonColon)) {
            if (p.match(compiler::lex::TokenKind::Colon)) {
                parseAsmClobbers(p, stmt);
                return true;
            }
            if (!parseAsmOperandList(p, stmt->inputs, namedOperands, operandIndex)) {
                return false;
            }
            if (p.match(compiler::lex::TokenKind::Colon)) {
                parseAsmClobbers(p, stmt);
            }
        }
        return true;
    }

    static Stmt* finishVarDecl(Parser& p, const compiler::diag::SourceLocation& startLoc, VarDeclStmt* decl,
        const VarLeadingSpecs& specs, const Type& baseVarType)
    {
        bool ignoredPacked = false;
        p.parseAttributes(ignoredPacked);
        bool handled = false;
        Stmt* proto  = tryParseBlockPrototype(p, startLoc, decl, handled);
        if (handled) {
            return proto;
        }
        if (p.match(compiler::lex::TokenKind::KwAsm)) {
            if (!p.expect(compiler::lex::TokenKind::LParen, "(") || !p.check(compiler::lex::TokenKind::StringLiteral)) {
                p.reportError(
                    compiler::diag::DiagnosticId::InvalidInlineAsm, p.current().location, "register asm binding");
                return nullptr;
            }
            decl->asmRegister = p.advance().lexeme;
            if (!p.expect(compiler::lex::TokenKind::RParen, ")")) {
                return nullptr;
            }
        }
        if (!parsePrimaryVarInit(p, decl)) {
            return nullptr;
        }
        if (p.check(compiler::lex::TokenKind::Comma)) {
            return parseCommaVarDecls(p, startLoc, decl, specs, baseVarType);
        }
        return p.expect(compiler::lex::TokenKind::Semicolon, ";") ? decl : nullptr;
    }
};

namespace detail {

Stmt* finishVarDecl(Parser& p, const compiler::diag::SourceLocation& startLoc, VarDeclStmt* decl,
    const VarLeadingSpecs& specs, const Type& baseVarType)
{
    return ParserAccess<ParserStmtVarLocalTag>::finishVarDecl(p, startLoc, decl, specs, baseVarType);
}

bool isStructuredBindingStart(Parser& p)
{
    return ParserAccess<ParserStmtVarLocalTag>::isStructuredBindingStart(p);
}

bool parseAsmOperandsSection(Parser& p, AsmStmt* stmt, std::vector<std::pair<std::string, size_t>>& namedOperands)
{
    return ParserAccess<ParserStmtVarLocalTag>::parseAsmOperandsSection(p, stmt, namedOperands);
}

bool parseBindingInit(Parser& p, StructuredBindingStmt* sb)
{
    return ParserAccess<ParserStmtVarLocalTag>::parseBindingInit(p, sb);
}

bool parseSimpleBraceInitValues(Parser& p, VarDeclStmt* decl, bool allowPack)
{
    return ParserAccess<ParserStmtVarLocalTag>::parseSimpleBraceInitValues(p, decl, allowPack);
}

bool stepVarLeadingSpec(Parser& p, VarLeadingSpecs& specs)
{
    return ParserAccess<ParserStmtVarLocalTag>::stepVarLeadingSpec(p, specs);
}

} // namespace detail

/// @endcond

} // namespace compiler::parse
