/**
 * @file ParserDeclDeclarator.cpp
 * @brief C++23 declarator application, qualified names, operator names, and type entry points.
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

struct ParserDeclDeclaratorLocalTag { };

static const std::array<OpNameEntry, 38> kSimpleOperatorNames = { {
    OpNameEntry { .kind = compiler::lex::TokenKind::KwCoAwait, .name = "operator co_await" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Arrow, .name = "operator->" },
    OpNameEntry { .kind = compiler::lex::TokenKind::PlusPlus, .name = "operator++" },
    OpNameEntry { .kind = compiler::lex::TokenKind::MinusMinus, .name = "operator--" },
    OpNameEntry { .kind = compiler::lex::TokenKind::PlusEqual, .name = "operator+=" },
    OpNameEntry { .kind = compiler::lex::TokenKind::MinusEqual, .name = "operator-=" },
    OpNameEntry { .kind = compiler::lex::TokenKind::StarEqual, .name = "operator*=" },
    OpNameEntry { .kind = compiler::lex::TokenKind::SlashEqual, .name = "operator/=" },
    OpNameEntry { .kind = compiler::lex::TokenKind::PercentEqual, .name = "operator%=" },
    OpNameEntry { .kind = compiler::lex::TokenKind::EqualEqual, .name = "operator==" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Equal, .name = "operator=" },
    OpNameEntry { .kind = compiler::lex::TokenKind::BangEqual, .name = "operator!=" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Bang, .name = "operator!" },
    OpNameEntry { .kind = compiler::lex::TokenKind::LessEqual, .name = "operator<=" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Less, .name = "operator<" },
    OpNameEntry { .kind = compiler::lex::TokenKind::GreaterEqual, .name = "operator>=" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Greater, .name = "operator>" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Plus, .name = "operator+" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Minus, .name = "operator-" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Star, .name = "operator*" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Slash, .name = "operator/" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Percent, .name = "operator%" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Spaceship, .name = "operator<=>" },
    OpNameEntry { .kind = compiler::lex::TokenKind::ArrowStar, .name = "operator->*" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Tilde, .name = "operator~" },
    OpNameEntry { .kind = compiler::lex::TokenKind::AmpEqual, .name = "operator&=" },
    OpNameEntry { .kind = compiler::lex::TokenKind::AmpAmp, .name = "operator&&" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Amp, .name = "operator&" },
    OpNameEntry { .kind = compiler::lex::TokenKind::PipeEqual, .name = "operator|=" },
    OpNameEntry { .kind = compiler::lex::TokenKind::PipePipe, .name = "operator||" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Pipe, .name = "operator|" },
    OpNameEntry { .kind = compiler::lex::TokenKind::CaretEqual, .name = "operator^=" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Caret, .name = "operator^" },
    OpNameEntry { .kind = compiler::lex::TokenKind::ShiftLeftEqual, .name = "operator<<=" },
    OpNameEntry { .kind = compiler::lex::TokenKind::ShiftLeft, .name = "operator<<" },
    OpNameEntry { .kind = compiler::lex::TokenKind::ShiftRightEqual, .name = "operator>>=" },
    OpNameEntry { .kind = compiler::lex::TokenKind::ShiftRight, .name = "operator>>" },
    OpNameEntry { .kind = compiler::lex::TokenKind::Comma, .name = "operator," },
} };

void applyPointerChunk(ASTContext& ctx, Type& baseType, QualType& qt, const Parser::DeclaratorChunk& ch)
{
    if (baseType.pointerDepth == 0) {
        baseType.isPointeeConst    = baseType.isConst;
        baseType.isPointeeVolatile = baseType.isVolatile;
    }
    qt = ctx.types().getPointerTo(qt, ch.quals);
    ++baseType.pointerDepth;
    baseType.isReference = false;
    baseType.isRvalueRef = false;
    baseType.isConst     = ch.quals.isConst;
    baseType.isVolatile  = ch.quals.isVolatile;
}

void applyMemberPointerChunk(ASTContext& ctx, Type& baseType, QualType& qt, const Parser::DeclaratorChunk& ch)
{
    const QualType clsQt = ctx.types().getRecordType(ch.memberClass);
    qt                   = ctx.types().getMemberPointerTo(clsQt, qt, ch.quals);
    baseType.base        = BaseTypeKind::MemberPointer;
    baseType.structName  = ch.memberClass;
    baseType.isConst     = ch.quals.isConst;
    baseType.isVolatile  = ch.quals.isVolatile;
}

void applyArrayChunk(ASTContext& ctx, Type& baseType, QualType& qt, const Parser::DeclaratorChunk& ch)
{
    qt                        = ctx.types().getArrayOf(qt, ch.arrayLength, ch.arrayLengthParam);
    baseType.arrayLength      = ch.arrayLength;
    baseType.isUnboundedArray = (ch.arrayLength == 0) && ch.arrayLengthParam.empty() && (ch.arrayLengthExpr == nullptr);
    baseType.arrayLengthParam = ch.arrayLengthParam;
    baseType.arrayLengthExpr  = ch.arrayLengthExpr;
}

void applyFunctionChunk(ASTContext& ctx, Type& baseType, QualType& qt, const Parser::DeclaratorChunk& ch)
{
    QualType retQt = qt;
    if (ch.hasTrailingReturn) {
        retQt = ch.trailingReturn.canonicalType.isValid() ? ch.trailingReturn.canonicalType
                                                          : ctx.types().internLegacyType(ch.trailingReturn);
    }
    std::vector<QualType> pQts;
    pQts.reserve(ch.params.size());
    for (const ParamDecl& p : ch.params) {
        QualType pqt
            = p.richType.canonicalType.isValid() ? p.richType.canonicalType : ctx.types().internLegacyType(p.richType);
        if ((p.isPackExpansion || p.richType.isPackExpansion)
            && (ctx.types().kindOf(pqt) != TypeNodeKind::PackExpansion)) {
            pqt = ctx.types().getPackExpansionType(pqt);
        }
        pQts.push_back(pqt);
    }
    qt = ctx.types().getFunctionType(retQt, std::move(pQts), ch.isVariadic, ch.isNoexcept, ch.quals, ch.refQual);

    baseType.base              = BaseTypeKind::Function;
    baseType.pointerDepth      = 0;
    baseType.isReference       = false;
    baseType.isRvalueRef       = false;
    baseType.isPointeeConst    = false;
    baseType.isPointeeVolatile = false;
    baseType.isConst           = false;
    baseType.isVolatile        = false;
}

bool matchSimpleOperatorToken(compiler::lex::TokenKind kind, std::string& outName)
{
    for (const OpNameEntry& entry : kSimpleOperatorNames) {
        if (entry.kind == kind) {
            outName = entry.name;
            return true;
        }
    }
    return false;
}

void adjustArrayParamToPointer(ASTContext& ctx, ParamDecl& param)
{
    // [ISO/IEC 14882:2024 §9.3.4.6] Adjust array-of-T parameter to pointer-to-T.
    if (!param.richType.canonicalType.isValid()
        || (ctx.types().kindOf(param.richType.canonicalType) != TypeNodeKind::Array)) {
        return;
    }
    const QualType elemQt        = ctx.types().nodeOf(param.richType.canonicalType.id).elementType;
    param.richType.canonicalType = ctx.types().getPointerTo(elemQt);
    if (param.richType.pointerDepth == 0) {
        param.richType.isPointeeConst    = param.richType.isPointeeConst || param.richType.isConst;
        param.richType.isPointeeVolatile = param.richType.isPointeeVolatile || param.richType.isVolatile;
    }
    param.richType.isConst    = false;
    param.richType.isVolatile = false;
    ++param.richType.pointerDepth;
    param.richType.arrayLength = 0;
    param.richType.arrayLengthParam.clear();
    param.richType.arrayLengthExpr = nullptr;
}

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserDeclDeclaratorLocalTag> {
    static bool parseNewDeleteOrUdlOperator(Parser& p, std::string& outName, bool& handled)
    {
        if (p.match(compiler::lex::TokenKind::KwNew)) {
            handled = true;
            if (!p.match(compiler::lex::TokenKind::LBracket)) {
                outName = "operator new";
                return true;
            }
            if (!p.expect(compiler::lex::TokenKind::RBracket, "]")) {
                return false;
            }
            outName = "operator new[]";
            return true;
        }
        if (p.match(compiler::lex::TokenKind::KwDelete)) {
            handled = true;
            if (!p.match(compiler::lex::TokenKind::LBracket)) {
                outName = "operator delete";
                return true;
            }
            if (!p.expect(compiler::lex::TokenKind::RBracket, "]")) {
                return false;
            }
            outName = "operator delete[]";
            return true;
        }
        if (p.check(compiler::lex::TokenKind::StringLiteral)) {
            handled                        = true;
            const compiler::lex::Token tok = p.advance();
            if (!tok.lexeme.empty()) {
                p.reportError(compiler::diag::DiagnosticId::ExpectedToken, tok.location, "empty string literal \"\"");
                return false;
            }
            if (!tok.udlSuffix.empty()) {
                outName = "operator\"\"" + tok.udlSuffix;
                return true;
            }
            if (p.check(compiler::lex::TokenKind::Identifier)) {
                outName = "operator\"\"" + p.advance().lexeme;
                return true;
            }
            p.reportError(
                compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "literal suffix identifier");
            return false;
        }
        return true;
    }

    static bool parseThrowExceptionSpec(Parser& p, bool& outIsNoexcept)
    {
        // [ISO/IEC 14882:2024 Annex D / §14.5] Support dynamic exception specification throw(...) and throw().
        if (!p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::RParen)) {
            outIsNoexcept = true;
            return true;
        }
        while (!p.check(compiler::lex::TokenKind::RParen) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
            Type dummyT;
            if (!p.parseTypeId(dummyT)) {
                return false;
            }
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        outIsNoexcept = false;
        return p.expect(compiler::lex::TokenKind::RParen, ")");
    }

    static bool parseUnderlyingTypeSpecifier(Parser& p, Type& outType, QualType& qt)
    {
        // [ISO/IEC 14882:2024 §21.3.7.7] Parse __underlying_type(Enum) compiler intrinsic type specifier.
        p.advance();
        Type innerType;
        if (!p.expect(compiler::lex::TokenKind::LParen, "(") || !p.parseTypeId(innerType)
            || !p.expect(compiler::lex::TokenKind::RParen, ")")) {
            return false;
        }
        outType.base             = BaseTypeKind::Struct;
        outType.isUnderlyingType = true;
        outType.structName       = "__underlying_type";
        outType.templateArgs     = { innerType };
        outType.hasTemplateArgs  = true;
        qt                       = p.context_.types().getTemplateSpecType(
            outType.structName, { p.context_.types().internLegacyType(innerType) }, "", true);
        return true;
    }

    static bool parseBaseTypeBody(
        Parser& p, DeclSpecFlags& flags, Type& outType, QualType& qt, Expr** outPlaceholderConstraint)
    {
        if (detail::isDecltypeOrTypeofStart(p)) {
            return detail::parseDecltypeSpecifier(p, outType, qt);
        }
        if (p.check(compiler::lex::TokenKind::Identifier) && (p.current().lexeme == "__underlying_type")) {
            return parseUnderlyingTypeSpecifier(p, outType, qt);
        }
        const bool isTag = p.match(compiler::lex::TokenKind::KwStruct) || p.match(compiler::lex::TokenKind::KwClass)
            || p.match(compiler::lex::TokenKind::KwUnion) || p.match(compiler::lex::TokenKind::KwEnum);
        if (isTag) {
            return detail::parseElaboratedTagType(p, p.tokens_[p.cursor_ - 1u].kind, outType, qt);
        }
        return detail::parseBuiltinOrNamedType(p, flags, outType, qt, outPlaceholderConstraint);
    }

    static bool parseCoreDeclaratorId(Parser& p, std::string& outName, bool allowName, bool allowAbstract)
    {
        if (!allowName) {
            return true;
        }
        if (p.check(compiler::lex::TokenKind::Identifier) && (p.current().lexeme == "operator")) {
            return p.parseOperatorName(outName);
        }
        if (p.check(compiler::lex::TokenKind::Identifier)) {
            return detail::parseQualifiedDeclaratorId(p, outName);
        }
        if (!allowAbstract) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "declarator identifier");
            return false;
        }
        return true;
    }

    static bool parseNextQualifiedSegment(Parser& p, std::string& segName, std::vector<Type>& segArgs, bool& segHasArgs)
    {
        const bool hasTemplateKw = p.match(compiler::lex::TokenKind::KwTemplate);
        if (p.check(compiler::lex::TokenKind::Identifier) && (p.current().lexeme == "operator")) {
            if (!p.parseOperatorName(segName)) {
                return false;
            }
        } else if (p.check(compiler::lex::TokenKind::Identifier)) {
            segName = p.advance().lexeme;
        } else {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "qualified identifier");
            return false;
        }
        detail::tryAttachSegmentArgs(p, segName, segArgs, segHasArgs, hasTemplateKw);
        return true;
    }

    static bool parseUsingAliasDecl(Parser& p, const compiler::diag::SourceLocation& startLoc, TypeAliasDecl** outAlias)
    {
        auto* alias          = p.context_.create<TypeAliasDecl>();
        alias->location      = startLoc;
        alias->name          = p.advance().lexeme;
        alias->qualifiedName = p.qualifyName(alias->name);
        if (!p.expect(compiler::lex::TokenKind::Equal, "=") || !p.parseTypeId(alias->targetType)
            || !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return false;
        }
        p.pushKnownTypeName(alias->name);
        p.pushKnownTypeName(alias->qualifiedName);
        if (outAlias != nullptr) {
            *outAlias = alias;
        }
        return true;
    }

    static bool parseOneParam(
        Parser& p, std::vector<ParamDecl>& outParams, bool allowExplicitObject, bool allowUnnamed, bool& stopList)
    {
        ParamDecl param;
        param.location     = p.current().location;
        bool ignoredPacked = false;
        p.parseAttributes(ignoredPacked);
        if (allowExplicitObject && outParams.empty() && p.match(compiler::lex::TokenKind::KwThis)) {
            param.isExplicitObject = true;
        }
        if (!p.parseType(param.richType, &param.placeholderConstraint)) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::Ellipsis)) {
            param.isPackExpansion = true;
        }
        if (outParams.empty() && !param.isExplicitObject && !param.richType.isPointer() && !param.richType.isReference
            && (param.richType.base == BaseTypeKind::Void) && p.check(compiler::lex::TokenKind::RParen)) {
            // [ISO/IEC 14882:2024 §9.3.4.6] Single unnamed void parameter denotes an empty parameter list.
            stopList = true;
            return true;
        }
        std::vector<Parser::DeclaratorChunk> paramChunks;
        if (!p.parseDeclarator(param.name, paramChunks, true, allowUnnamed, true)) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::Ellipsis)) {
            param.isPackExpansion = true;
        }
        p.parseAttributes(ignoredPacked);
        p.applyDeclaratorChunks(param.richType, paramChunks);
        adjustArrayParamToPointer(p.context_, param);
        param.type = param.richType.toTypeKind();
        if (param.name.empty() && allowUnnamed
            && (p.check(compiler::lex::TokenKind::Comma) || p.check(compiler::lex::TokenKind::RParen)
                || p.check(compiler::lex::TokenKind::Equal))) {
            param.name = "__anon_param_" + std::to_string(outParams.size());
        } else if (param.name.empty()) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "parameter identifier");
            return false;
        } else {
            // Explicit parameter identifier parsed.
        }
        if (param.isExplicitObject && (param.isPackExpansion || p.check(compiler::lex::TokenKind::Equal))) {
            p.reportError(compiler::diag::DiagnosticId::TypeMismatch, param.location, "explicit object parameter");
            return false;
        }
        if (p.match(compiler::lex::TokenKind::Equal)) {
            param.defaultValue = p.parseExpression();
            if (param.defaultValue == nullptr) {
                return false;
            }
        }
        outParams.push_back(std::move(param));
        return true;
    }

    static bool parseEqFunctionEnding(Parser& p, FunctionDecl* fn, bool allowDefault, bool allowPureVirtual)
    {
        if (p.match(compiler::lex::TokenKind::KwDelete)) {
            if (!p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
                return false;
            }
            fn->isDeleted         = true;
            fn->isDeclarationOnly = true;
            return true;
        }
        if (p.match(compiler::lex::TokenKind::KwDefault)) {
            if (!p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
                return false;
            }
            if (!allowDefault) {
                p.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::TypeMismatch, fn->location, "defaulted non-special function");
                return true;
            }
            fn->isDefaulted       = true;
            fn->isDeclarationOnly = false;
            fn->body              = p.context_.create<CompoundStmt>();
            fn->body->location    = fn->location;
            return true;
        }
        if (allowPureVirtual && p.check(compiler::lex::TokenKind::IntLiteral) && (p.current().intValue == 0)) {
            p.advance();
            if (!p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
                return false;
            }
            fn->isPureVirtual     = true;
            fn->isVirtual         = true;
            fn->isDeclarationOnly = true;
            return true;
        }
        p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "= delete; or = default;");
        return false;
    }

    static bool probeAlignasType(Parser& p, uint64_t& outAlign, std::vector<Type>* outAlignTypes, bool& matched)
    {
        const size_t saved  = p.cursor_;
        const bool oldProbe = p.silentProbe_;
        p.silentProbe_      = true;
        Type alignType;
        const bool parsedType = p.parseTypeId(alignType);
        const bool isTypePack = parsedType && p.match(compiler::lex::TokenKind::Ellipsis);
        if (!parsedType || !p.match(compiler::lex::TokenKind::RParen)) {
            p.silentProbe_ = oldProbe;
            p.cursor_      = saved;
            return true;
        }
        p.silentProbe_ = oldProbe;
        matched        = true;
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
        uint64_t alignVal = alignType.scalarAlignBytes();
        if (alignType.canonicalType.isValid()) {
            alignVal = p.context_.types().scalarSizeAndAlign(alignType.canonicalType).second;
        }
        if (alignVal > outAlign) {
            outAlign = alignVal;
        }
        if (outAlignTypes != nullptr) {
            outAlignTypes->push_back(alignType);
        }
        return true;
    }
};

namespace detail {

bool parseThrowExceptionSpec(Parser& p, bool& outIsNoexcept)
{
    return ParserAccess<ParserDeclDeclaratorLocalTag>::parseThrowExceptionSpec(p, outIsNoexcept);
}

bool parseUsingAliasDecl(Parser& p, const compiler::diag::SourceLocation& startLoc, TypeAliasDecl** outAlias)
{
    return ParserAccess<ParserDeclDeclaratorLocalTag>::parseUsingAliasDecl(p, startLoc, outAlias);
}

bool parseEqFunctionEnding(Parser& p, FunctionDecl* fn, bool allowDefault, bool allowPureVirtual)
{
    return ParserAccess<ParserDeclDeclaratorLocalTag>::parseEqFunctionEnding(p, fn, allowDefault, allowPureVirtual);
}

bool parseOneParam(
    Parser& p, std::vector<ParamDecl>& outParams, bool allowExplicitObject, bool allowUnnamed, bool& stopList)
{
    return ParserAccess<ParserDeclDeclaratorLocalTag>::parseOneParam(
        p, outParams, allowExplicitObject, allowUnnamed, stopList);
}

bool probeAlignasType(Parser& p, uint64_t& outAlign, std::vector<Type>* outAlignTypes, bool& matched)
{
    return ParserAccess<ParserDeclDeclaratorLocalTag>::probeAlignasType(p, outAlign, outAlignTypes, matched);
}

} // namespace detail

/// @endcond

bool Parser::parseType(Type& outType, Expr** outPlaceholderConstraint)
{
    if (outPlaceholderConstraint != nullptr) {
        *outPlaceholderConstraint = nullptr;
    }
    outType = Type {};
    DeclSpecFlags flags;
    while (isLeadingTypeQualOrExt(current())) {
        if (match(compiler::lex::TokenKind::KwConst)) {
            flags.sawConst = true;
        } else if (match(compiler::lex::TokenKind::KwVolatile)) {
            flags.sawVolatile = true;
        } else if (match(compiler::lex::TokenKind::KwTypename)) {
            flags.sawTypename = true;
        } else {
            advance();
        }
    }
    QualType qt;
    if (!ParserAccess<ParserDeclDeclaratorLocalTag>::parseBaseTypeBody(
            *this, flags, outType, qt, outPlaceholderConstraint)) {
        return false;
    }
    detail::parseTrailingTypePtrsAndRefs(*this, flags, outType, qt);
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

// clean-allow: CC-002 (header signature fixed in Parser.hpp/TypeSystem.hpp)
bool Parser::parseDeclarator(std::string& outName, std::vector<DeclaratorChunk>& outChunks, bool allowName,
    bool allowAbstract, bool allowFuncSuffix, bool* outVariadic)
{
    outName.clear();
    outChunks.clear();
    if (outVariadic != nullptr) {
        *outVariadic = false;
    }
    std::vector<DeclaratorChunk> prefixChunks;
    detail::parseDeclaratorPrefixChunks(*this, prefixChunks);
    std::vector<DeclaratorChunk> innerChunks;
    bool hasGrouped = false;
    if (detail::looksLikeGroupedDeclarator(*this)) {
        hasGrouped = true;
        advance();
        if (!parseDeclarator(outName, innerChunks, allowName, allowAbstract, true, outVariadic)
            || !expect(compiler::lex::TokenKind::RParen, ")")) {
            return false;
        }
    } else {
        if (!ParserAccess<ParserDeclDeclaratorLocalTag>::parseCoreDeclaratorId(
                *this, outName, allowName, allowAbstract)) {
            return false;
        }
    }
    std::vector<DeclaratorChunk> postfixChunks;
    if (!detail::parseDeclaratorPostfixChunks(*this, postfixChunks, allowName, allowFuncSuffix || hasGrouped)) {
        return false;
    }
    for (const DeclaratorChunk& pc : prefixChunks) {
        outChunks.push_back(pc);
    }
    using RevIter = decltype((postfixChunks).rbegin());
    for (RevIter it = postfixChunks.rbegin(); it != postfixChunks.rend(); ++it) {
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
            applyPointerChunk(context_, baseType, qt, ch);
            break;
        case DeclaratorChunkKind::LValueRef:
            qt                   = context_.types().getLValueRefTo(qt);
            baseType.isReference = true;
            baseType.isRvalueRef = false;
            break;
        case DeclaratorChunkKind::RValueRef:
            qt                   = context_.types().getRValueRefTo(qt);
            baseType.isReference = true;
            baseType.isRvalueRef = true;
            break;
        case DeclaratorChunkKind::MemberPointer:
            applyMemberPointerChunk(context_, baseType, qt, ch);
            break;
        case DeclaratorChunkKind::Array:
            applyArrayChunk(context_, baseType, qt, ch);
            break;
        case DeclaratorChunkKind::Function:
            applyFunctionChunk(context_, baseType, qt, ch);
            break;
        default:
            break;
        }
    }
    baseType.canonicalType = qt;
}

// clean-allow: CC-002 (header signature fixed in Parser.hpp/TypeSystem.hpp)
bool Parser::parseQualifiedName(std::vector<std::string>& outScopes, std::vector<std::vector<Type>>& outScopeArgs,
    std::string& outName, std::vector<Type>& outArgs, bool* outHasArgs, std::vector<bool>* outScopeHasArgs)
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
    match(compiler::lex::TokenKind::ColonColon);
    if (!check(compiler::lex::TokenKind::Identifier)) {
        reportError(compiler::diag::DiagnosticId::ExpectedToken, current().location, "identifier");
        return false;
    }
    std::string segName;
    if (current().lexeme == "operator") {
        if (!parseOperatorName(segName)) {
            return false;
        }
    } else {
        segName = advance().lexeme;
    }
    std::vector<Type> segArgs;
    bool segHasArgs = false;
    detail::tryAttachSegmentArgs(*this, segName, segArgs, segHasArgs, false);
    while (match(compiler::lex::TokenKind::ColonColon)) {
        outScopes.push_back(std::move(segName));
        outScopeArgs.push_back(std::move(segArgs));
        if (outScopeHasArgs != nullptr) {
            outScopeHasArgs->push_back(segHasArgs);
        }
        segArgs.clear();
        segHasArgs = false;
        if (!ParserAccess<ParserDeclDeclaratorLocalTag>::parseNextQualifiedSegment(
                *this, segName, segArgs, segHasArgs)) {
            return false;
        }
    }
    outName = std::move(segName);
    outArgs = std::move(segArgs);
    if (outHasArgs != nullptr) {
        *outHasArgs = segHasArgs;
    }
    return true;
}

bool Parser::parseOperatorName(std::string& outName)
{
    advance();
    if (match(compiler::lex::TokenKind::LBracket)) {
        if (!expect(compiler::lex::TokenKind::RBracket, "]")) {
            return false;
        }
        outName = "operator[]";
        return true;
    }
    if (match(compiler::lex::TokenKind::LParen)) {
        if (!expect(compiler::lex::TokenKind::RParen, ")")) {
            return false;
        }
        outName = "operator()";
        return true;
    }
    if (matchSimpleOperatorToken(current().kind, outName)) {
        advance();
        return true;
    }
    bool handled     = false;
    const bool okExt = ParserAccess<ParserDeclDeclaratorLocalTag>::parseNewDeleteOrUdlOperator(*this, outName, handled);
    if (handled) {
        return okExt;
    }
    // [ISO/IEC 14882:2024 §11.4.8.3] Fallback to conversion-function-id (e.g. operator int).
    const size_t savedConv = cursor_;
    const bool oldProbe    = silentProbe_;
    silentProbe_           = true;
    Type convT;
    const bool okConv = parseType(convT);
    silentProbe_      = oldProbe;
    if (okConv) {
        outName = "operator "
            + (convT.canonicalType.isValid() ? context_.types().formatType(convT.canonicalType) : convT.structName);
        return true;
    }
    cursor_ = savedConv;
    reportError(compiler::diag::DiagnosticId::ExpectedToken, current().location, "operator symbol");
    return false;
}

} // namespace compiler::parse
