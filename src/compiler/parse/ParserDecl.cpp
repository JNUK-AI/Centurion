/**
 * @file ParserDecl.cpp
 * @brief C++23 top-level declaration, namespace, template, class, enum, and function entry points.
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

struct ParserDeclCoreLocalTag { };

void deduceGlobalArrayBound(ASTContext& ctx, GlobalVarDecl* gv)
{
    if ((gv->type.arrayLength != 0) || !gv->type.arrayLengthParam.empty() || (gv->type.arrayLengthExpr != nullptr)
        || gv->initValues.empty() || !gv->type.canonicalType.isValid()) {
        return;
    }
    if (ctx.types().kindOf(gv->type.canonicalType) != TypeNodeKind::Array) {
        return;
    }
    gv->type.arrayLength   = gv->initValues.size();
    const QualType elemQt  = ctx.types().nodeOf(gv->type.canonicalType.id).elementType;
    gv->type.canonicalType = ctx.types().getArrayOf(elemQt, gv->type.arrayLength);
}

void deduceGlobalStringArrayBound(ASTContext& ctx, GlobalVarDecl* gv)
{
    auto* strLit = dynamic_cast<StringLiteralExpr*>(gv->initializer);
    if ((strLit == nullptr) || (gv->type.arrayLength != 0) || !gv->type.arrayLengthParam.empty()
        || (gv->type.arrayLengthExpr != nullptr) || !gv->type.canonicalType.isValid()) {
        return;
    }
    if (ctx.types().kindOf(gv->type.canonicalType) != TypeNodeKind::Array) {
        return;
    }
    // [ISO/IEC 14882:2024 §9.4.3] Deduce char array bound from string literal initialiser.
    gv->type.arrayLength   = strLit->value.size() + 1u;
    const QualType elemQt  = ctx.types().nodeOf(gv->type.canonicalType.id).elementType;
    gv->type.canonicalType = ctx.types().getArrayOf(elemQt, gv->type.arrayLength);
}

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserDeclCoreLocalTag> {
    static bool parseGlobalDesignatedBraceInit(Parser& p, GlobalVarDecl* gv)
    {
        gv->hasBraceInit = true;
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
            gv->initValues.push_back(elem);
            gv->initDesignators.push_back(std::move(desig));
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        return p.expect(compiler::lex::TokenKind::RBrace, "}");
    }

    static bool parseGlobalInitClause(Parser& p, GlobalVarDecl* gv)
    {
        if (p.match(compiler::lex::TokenKind::Equal)) {
            if (p.match(compiler::lex::TokenKind::LBrace)) {
                if (!parseGlobalDesignatedBraceInit(p, gv)) {
                    return false;
                }
                deduceGlobalArrayBound(p.context_, gv);
            } else {
                gv->initializer = p.parseExpression();
                if (gv->initializer == nullptr) {
                    return false;
                }
                deduceGlobalStringArrayBound(p.context_, gv);
            }
            // [ISO/IEC 14882:2024 §6.2/2] An extern variable declaration with an initialiser is a definition.
            gv->isExtern = false;
            return true;
        }
        if (p.match(compiler::lex::TokenKind::LParen)) {
            if (!p.check(compiler::lex::TokenKind::RParen)) {
                while (true) {
                    Expr* arg = p.parseExpression();
                    if (arg == nullptr) {
                        return false;
                    }
                    gv->initValues.push_back(arg);
                    if (!p.match(compiler::lex::TokenKind::Comma)) {
                        break;
                    }
                }
            }
            if (!p.expect(compiler::lex::TokenKind::RParen, ")")) {
                return false;
            }
            if ((gv->initValues.size() == 1u) && (gv->type.base != BaseTypeKind::Struct)) {
                gv->initializer = gv->initValues[0];
                gv->initValues.clear();
            }
            gv->isExtern = false;
            return true;
        }
        if (p.match(compiler::lex::TokenKind::LBrace)) {
            return parseGlobalDesignatedBraceInit(p, gv);
        }
        return true;
    }
};
/// @endcond

bool Parser::parseNamespaceDecl(TranslationUnit* tu, bool isInline)
{
    if (!expect(compiler::lex::TokenKind::KwNamespace, "namespace")) {
        return false;
    }
    if (match(compiler::lex::TokenKind::LBrace)) {
        return detail::parseAnonNamespace(*this, tu);
    }
    if (!check(compiler::lex::TokenKind::Identifier)) {
        reportError(compiler::diag::DiagnosticId::ExpectedToken, current().location, "namespace identifier");
        return false;
    }
    const std::string firstSeg = advance().lexeme;
    if (match(compiler::lex::TokenKind::Equal)) {
        return detail::parseNamespaceAlias(*this, tu, firstSeg);
    }
    ScopedNamespacePop nsGuard(namespaceStack_);
    namespaceStack_.push_back(firstSeg);
    ++nsGuard.count;
    if (isInline) {
        detail::recordInlineNamespace(*this, tu);
    }
    if (!detail::parseNestedNamespaceSegments(*this, tu, nsGuard) || !expect(compiler::lex::TokenKind::LBrace, "{")) {
        return false;
    }
    while (!check(compiler::lex::TokenKind::RBrace) && !check(compiler::lex::TokenKind::EndOfFile)) {
        if (!parseTopLevelItem(tu, LinkageKind::CPlusPlus)) {
            return false;
        }
    }
    return expect(compiler::lex::TokenKind::RBrace, "}");
}

bool Parser::parseTemplateParamList(
    std::vector<TemplateParam>& outParams, std::vector<std::string>& outLocalTypeNames, Expr** outImplicitConstraint)
{
    if (!expect(compiler::lex::TokenKind::Less, "<")) {
        return false;
    }
    if (match(compiler::lex::TokenKind::Greater)) {
        return true;
    }
    insideTemplateHeader_ = true;
    while (true) {
        TemplateParam param;
        if (!detail::parseOneTemplateParam(*this, param, outParams, outLocalTypeNames, outImplicitConstraint)) {
            insideTemplateHeader_ = false;
            return false;
        }
        outParams.push_back(std::move(param));
        if (!match(compiler::lex::TokenKind::Comma)) {
            break;
        }
    }
    insideTemplateHeader_ = false;
    return expectTemplateGreater();
}

bool Parser::parseTemplateDecl(TranslationUnit* tu, const std::string& enclosingStructName)
{
    const compiler::diag::SourceLocation startLoc = current().location;
    if (!expect(compiler::lex::TokenKind::KwTemplate, "template")) {
        return false;
    }
    auto* tmpl            = context_.create<TemplateDecl>();
    tmpl->location        = startLoc;
    tmpl->scopeNamespaces = namespaceStack_;
    std::vector<std::string> localTypeNames;
    Expr* implicitConstraint = nullptr;
    ScopedKnownTypePop typeGuard { knownTypeNames_, knownTypeNameCounts_, localTypeNames };
    if (check(compiler::lex::TokenKind::Less) && (peekToken(1).kind == compiler::lex::TokenKind::Greater)) {
        tmpl->isExplicitSpecialization = true;
        advance();
        advance();
    } else if (check(compiler::lex::TokenKind::Less)) {
        if (!parseTemplateParamList(tmpl->params, localTypeNames, &implicitConstraint)) {
            return false;
        }
    } else {
        // [ISO/IEC 14882:2024 §13.9.3] Explicit template instantiation without angle brackets.
        --cursor_;
        return parseExplicitInstantiation(tu, false);
    }
    return detail::parseTemplateDeclBody(
        *this, tu, tmpl, startLoc, enclosingStructName, localTypeNames, implicitConstraint);
}

bool Parser::parseExplicitInstantiation(TranslationUnit* tu, bool isExtern)
{
    const compiler::diag::SourceLocation startLoc = current().location;
    if (!expect(compiler::lex::TokenKind::KwTemplate, "template")) {
        return false;
    }
    auto* ei            = context_.create<ExplicitInstantiationDecl>();
    ei->location        = startLoc;
    ei->isExtern        = isExtern;
    ei->scopeNamespaces = namespaceStack_;
    const bool isTag    = match(compiler::lex::TokenKind::KwStruct) || match(compiler::lex::TokenKind::KwClass)
        || match(compiler::lex::TokenKind::KwUnion);
    if (!isTag) {
        return detail::parseExplicitFuncInstantiation(*this, tu, ei);
    }
    ei->isStruct = true;
    std::vector<std::string> scopes;
    std::vector<std::vector<Type>> scopeArgs;
    std::string name;
    if (!parseQualifiedName(scopes, scopeArgs, name, ei->templateArgs)
        || !expect(compiler::lex::TokenKind::Semicolon, ";")) {
        return false;
    }
    ei->name = qualifyName(joinScopes(scopes, name));
    tu->explicitInstantiations.push_back(ei);
    return true;
}

std::string resolveStructQualifiedName(const std::string& name, const std::string& qualPrefix, bool hasLeadingColons,
    const std::vector<std::string>& namespaceStack, const std::string& nsQual)
{
    if (hasLeadingColons) {
        return qualPrefix + name;
    }
    if (!qualPrefix.empty()) {
        const std::string rawQual  = qualPrefix + name;
        const bool alreadyPrefixed = !namespaceStack.empty() && rawQual.starts_with(namespaceStack[0] + "::");
        return alreadyPrefixed ? rawQual : nsQual;
    }
    return nsQual;
}

StructDecl* Parser::parseStructDecl(bool isClass, bool isUnion, bool expectTrailingSemicolon)
{
    const compiler::diag::SourceLocation startLoc = current().location;
    advance();
    auto* sd          = context_.create<StructDecl>();
    sd->location      = startLoc;
    sd->isClass       = isClass;
    sd->isUnion       = isUnion;
    bool isPacked     = false;
    bool isNoDiscard  = false;
    bool isDeprecated = false;
    parseAttributes(isPacked, nullptr, nullptr, nullptr, &isNoDiscard, &isDeprecated);
    if (check(compiler::lex::TokenKind::KwAlignas)
        && !parseAlignas(sd->alignAsBytes, &sd->alignAsExpr, &sd->alignAsTypes)) {
        return nullptr;
    }
    parseAttributes(isPacked, nullptr, nullptr, nullptr, &isNoDiscard, &isDeprecated);
    sd->isPacked     = isPacked;
    sd->isNoDiscard  = isNoDiscard;
    sd->isDeprecated = isDeprecated;
    std::string qualPrefix;
    bool hasLeadingColons = false;
    if (!detail::parseStructHeaderName(*this, sd, isClass, isUnion, qualPrefix, hasLeadingColons)) {
        return nullptr;
    }
    parseAttributes(isPacked);
    sd->isPacked = sd->isPacked || isPacked;
    if (check(compiler::lex::TokenKind::KwAlignas)
        && !parseAlignas(sd->alignAsBytes, &sd->alignAsExpr, &sd->alignAsTypes)) {
        return nullptr;
    }
    sd->isFinal          = match(compiler::lex::TokenKind::KwFinal);
    const std::string ns = qualifyName(qualPrefix.empty() ? sd->name : (qualPrefix + sd->name));
    sd->qualifiedName    = resolveStructQualifiedName(sd->name, qualPrefix, hasLeadingColons, namespaceStack_, ns);
    pushKnownTypeName(sd->name);
    pushKnownTypeName(sd->qualifiedName);
    if (match(compiler::lex::TokenKind::Semicolon)) {
        sd->isForwardDecl = true;
        return sd;
    }
    return detail::parseStructBodyAndTrailer(*this, sd, isClass, expectTrailingSemicolon, startLoc) ? sd : nullptr;
}

EnumDecl* Parser::parseEnumDecl(bool expectTrailingSemicolon)
{
    const compiler::diag::SourceLocation startLoc = current().location;
    if (!expect(compiler::lex::TokenKind::KwEnum, "enum")) {
        return nullptr;
    }
    auto* ed           = context_.create<EnumDecl>();
    ed->location       = startLoc;
    ed->isScoped       = match(compiler::lex::TokenKind::KwClass) || match(compiler::lex::TokenKind::KwStruct);
    ed->underlyingType = Type::fromTypeKind(TypeKind::Int32);
    if (!detail::parseEnumDeclName(*this, ed, startLoc)) {
        return nullptr;
    }
    if (match(compiler::lex::TokenKind::Colon) && !parseType(ed->underlyingType)) {
        return nullptr;
    }
    // [ISO/IEC 14882:2024 §9.7.1] Accept opaque-enum-declarations ending in ';'.
    if (match(compiler::lex::TokenKind::Semicolon)) {
        return ed;
    }
    if (!expect(compiler::lex::TokenKind::LBrace, "{") || !detail::parseEnumBodyEntries(*this, ed, true)
        || !expect(compiler::lex::TokenKind::RBrace, "}")) {
        return nullptr;
    }
    if (expectTrailingSemicolon && !expect(compiler::lex::TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return ed;
}

bool Parser::parseUsingDeclOrAlias(TranslationUnit* tu, bool allowAlias, TypeAliasDecl** outAlias, UsingDecl** outUsing)
{
    if (outAlias != nullptr) {
        *outAlias = nullptr;
    }
    if (outUsing != nullptr) {
        *outUsing = nullptr;
    }
    const compiler::diag::SourceLocation startLoc = current().location;
    if (!expect(compiler::lex::TokenKind::KwUsing, "using")) {
        return false;
    }
    // [ISO/IEC 14882:2024 §9.8.4] Using-directive: using namespace [::] ns;
    if (match(compiler::lex::TokenKind::KwNamespace)) {
        return detail::parseUsingDirectiveOrEnum(*this, startLoc, false, outUsing);
    }
    // [ISO/IEC 14882:2024 §9.9] using enum [::] EnumType;
    if (match(compiler::lex::TokenKind::KwEnum)) {
        return detail::parseUsingDirectiveOrEnum(*this, startLoc, true, outUsing);
    }
    // Alias declaration: using Alias = TypeId;
    if (allowAlias && check(compiler::lex::TokenKind::Identifier)
        && (peekToken(1).kind == compiler::lex::TokenKind::Equal)) {
        return detail::parseUsingAliasDecl(*this, startLoc, outAlias);
    }
    return detail::parseUsingDeclList(*this, tu, startLoc, outUsing);
}

TypeAliasDecl* Parser::parseUsingAlias()
{
    TypeAliasDecl* alias = nullptr;
    if (!parseUsingDeclOrAlias(nullptr, true, &alias, nullptr) || (alias == nullptr)) {
        return nullptr;
    }
    return alias;
}

TypeAliasDecl* Parser::parseTypedefDecl(TranslationUnit* tu)
{
    const compiler::diag::SourceLocation startLoc = current().location;
    if (!expect(compiler::lex::TokenKind::KwTypedef, "typedef")) {
        return nullptr;
    }
    auto* alias     = context_.create<TypeAliasDecl>();
    alias->location = startLoc;
    if (!detail::parseTypedefBaseType(*this, tu, alias)) {
        return nullptr;
    }
    std::vector<DeclaratorChunk> chunks;
    if (!parseDeclarator(alias->name, chunks, true, false, true)) {
        return nullptr;
    }
    applyDeclaratorChunks(alias->targetType, chunks);
    alias->qualifiedName = qualifyName(alias->name);
    if (check(compiler::lex::TokenKind::KwAlignas)) {
        // [ISO/IEC 14882:2024 §9.12.2/1] alignas cannot apply to a typedef declaration.
        const compiler::diag::SourceLocation alLoc = current().location;
        uint64_t dummyAlign                        = 0;
        parseAlignas(dummyAlign);
        diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, alLoc, "alignas on typedef");
    }
    bool ignoredPacked = false;
    parseAttributes(ignoredPacked);
    if (!expect(compiler::lex::TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    pushKnownTypeName(alias->name);
    pushKnownTypeName(alias->qualifiedName);
    return alias;
}

StaticAssertDecl* Parser::parseStaticAssert()
{
    const compiler::diag::SourceLocation startLoc = current().location;
    if (!expect(compiler::lex::TokenKind::KwStaticAssert, "static_assert")) {
        return nullptr;
    }
    if (!expect(compiler::lex::TokenKind::LParen, "(")) {
        return nullptr;
    }
    auto* sa            = context_.create<StaticAssertDecl>();
    sa->location        = startLoc;
    sa->scopeNamespaces = namespaceStack_;
    sa->condition       = parseExpression();
    if (sa->condition == nullptr) {
        return nullptr;
    }
    if (match(compiler::lex::TokenKind::Comma)) {
        if (!check(compiler::lex::TokenKind::StringLiteral)) {
            reportError(compiler::diag::DiagnosticId::ExpectedToken, current().location, "static_assert message");
            return nullptr;
        }
        sa->message = advance().lexeme;
    }
    if (!expect(compiler::lex::TokenKind::RParen, ")") || !expect(compiler::lex::TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return sa;
}

bool Parser::parseDeclarationType(Type& type, bool& isConstexpr, bool& isConsteval, bool isConstinit)
{
    // ISO/IEC 14882:2024 [dcl.spec.general], [dcl.constexpr].
    if (!parseType(type)) {
        return false;
    }
    const std::array evaluationSpecs { isConstexpr, isConsteval, isConstinit };
    const std::ptrdiff_t count = std::count(evaluationSpecs.begin(), evaluationSpecs.end(), true);
    if (count > 1) {
        reportError(compiler::diag::DiagnosticId::ExpectedToken, current().location, "one evaluation specifier");
        return false;
    }
    const bool constexprToken = check(compiler::lex::TokenKind::KwConstexpr);
    if (!constexprToken && !check(compiler::lex::TokenKind::KwConsteval)) {
        return true;
    }
    if ((count != 0) || type.isPointer() || type.isReference) {
        reportError(compiler::diag::DiagnosticId::ExpectedToken, current().location, "declarator");
        return false;
    }
    isConstexpr = constexprToken;
    isConsteval = !constexprToken;
    advance();
    return true;
}

bool Parser::parseFunctionOrGlobal(
    TranslationUnit* tu, LinkageKind linkage, TemplateDeclSpecs specs, bool isExtern, std::vector<Type>* outSpecArgs)
{
    const compiler::diag::SourceLocation startLoc = current().location;
    Type declType;
    std::string declName;
    std::vector<DeclaratorChunk> chunks;
    if (!parseDeclarationType(declType, specs.isConstexpr, specs.isConsteval, specs.isConstinit)
        || !parseDeclarator(declName, chunks, true, false, true)) {
        return false;
    }
    if (chunks.empty() && !detail::parseSpecialisationSuffix(*this, outSpecArgs, chunks)) {
        return false;
    }
    if (!chunks.empty() && (chunks.back().kind == DeclaratorChunkKind::Function)) {
        return detail::parseTopLevelFunctionDecl(*this, tu, startLoc, linkage, specs, declType, declName, chunks);
    }
    if (specs.isConsteval) {
        reportError(compiler::diag::DiagnosticId::ExpectedToken, startLoc, "function declarator");
        return false;
    }
    applyDeclaratorChunks(declType, chunks);
    auto* gv              = context_.create<GlobalVarDecl>();
    gv->location          = startLoc;
    gv->name              = std::move(declName);
    gv->qualifiedName     = (linkage == LinkageKind::ExternC) ? gv->name : qualifyName(gv->name);
    gv->type              = declType;
    gv->isStatic          = specs.isStatic;
    gv->isInline          = specs.isInline;
    gv->isConstexpr       = specs.isConstexpr;
    gv->isExtern          = isExtern;
    gv->hasExplicitExtern = isExtern;
    gv->isExported        = parsingExport_;
    if (!ParserAccess<ParserDeclCoreLocalTag>::parseGlobalInitClause(*this, gv)
        || !expect(compiler::lex::TokenKind::Semicolon, ";")) {
        return false;
    }
    tu->globals.push_back(gv);
    return true;
}

bool Parser::parseParamList(
    std::vector<ParamDecl>& outParams, bool allowExplicitObject, bool allowUnnamed, bool* outIsVariadic)
{
    if (outIsVariadic != nullptr) {
        *outIsVariadic = false;
    }
    while (!check(compiler::lex::TokenKind::RParen)) {
        if (match(compiler::lex::TokenKind::Ellipsis)) {
            if (outIsVariadic != nullptr) {
                *outIsVariadic = true;
            }
            break;
        }
        bool stopList = false;
        if (!detail::parseOneParam(*this, outParams, allowExplicitObject, allowUnnamed, stopList)) {
            return false;
        }
        if (stopList || !match(compiler::lex::TokenKind::Comma)) {
            break;
        }
    }
    return expect(compiler::lex::TokenKind::RParen, ")");
}

bool Parser::parseFunctionBodyOrEnding(FunctionDecl* fn, bool allowDefault, bool allowPureVirtual)
{
    // [ISO/IEC 14882:2024 §9.5.2–§9.5.3] Parse defaulted, deleted, pure virtual, prototype, or compound body.
    if (match(compiler::lex::TokenKind::Equal)) {
        return detail::parseEqFunctionEnding(*this, fn, allowDefault, allowPureVirtual);
    }
    if (match(compiler::lex::TokenKind::Semicolon)) {
        fn->isDeclarationOnly = true;
        return true;
    }
    const LinkageKind savedFnLinkage = currentFunctionLinkage_;
    currentFunctionLinkage_          = fn->linkage;
    if (check(compiler::lex::TokenKind::KwTry)) {
        auto* ts     = context_.create<TryStmt>();
        ts->location = current().location;
        advance();
        ts->tryBody = parseCompoundStmt();
        if ((ts->tryBody == nullptr) || !parseCatchClauses(ts->catches)) {
            currentFunctionLinkage_ = savedFnLinkage;
            return false;
        }
        auto* wrapper     = context_.create<CompoundStmt>();
        wrapper->location = ts->location;
        wrapper->statements.push_back(ts);
        fn->body                = wrapper;
        fn->isFunctionTryBlock  = true;
        fn->isDeclarationOnly   = false;
        currentFunctionLinkage_ = savedFnLinkage;
        return true;
    }
    fn->body                = parseCompoundStmt();
    currentFunctionLinkage_ = savedFnLinkage;
    if (fn->body == nullptr) {
        return false;
    }
    fn->isDeclarationOnly = false;
    return true;
}

bool Parser::parseAlignas(uint64_t& outAlign, Expr** outAlignExpr, std::vector<Type>* outAlignTypes)
{
    if (!expect(compiler::lex::TokenKind::KwAlignas, "alignas") || !expect(compiler::lex::TokenKind::LParen, "(")) {
        return false;
    }
    bool matchedType = false;
    detail::probeAlignasType(*this, outAlign, outAlignTypes, matchedType);
    if (matchedType) {
        return true;
    }
    Expr* expr = parseExpression();
    if (expr == nullptr) {
        return false;
    }
    match(compiler::lex::TokenKind::Ellipsis);
    if (!expect(compiler::lex::TokenKind::RParen, ")")) {
        return false;
    }
    const auto* il = dynamic_cast<const IntLiteralExpr*>(expr);
    if (il != nullptr) {
        if ((il->value > 0) && (static_cast<uint64_t>(il->value) > outAlign)) {
            outAlign = static_cast<uint64_t>(il->value);
        }
    } else if (outAlignExpr != nullptr) {
        *outAlignExpr = expr;
    } else if (outAlign == 0) {
        outAlign = 8;
    } else {
        // Explicit alignment already exceeds default.
    }
    return true;
}

bool Parser::parseCatchClauses(std::vector<CatchClause>& outCatches)
{
    while (match(compiler::lex::TokenKind::KwCatch)) {
        CatchClause cc;
        if (!expect(compiler::lex::TokenKind::LParen, "(")) {
            return false;
        }
        if (match(compiler::lex::TokenKind::Ellipsis)) {
            cc.isCatchAll = true;
        } else {
            if (!parseTypeId(cc.catchType)) {
                return false;
            }
            if (check(compiler::lex::TokenKind::Identifier)) {
                cc.varName = advance().lexeme;
            }
        }
        if (!expect(compiler::lex::TokenKind::RParen, ")")) {
            return false;
        }
        cc.body = parseCompoundStmt();
        if (cc.body == nullptr) {
            return false;
        }
        outCatches.push_back(std::move(cc));
    }
    if (outCatches.empty()) {
        reportError(compiler::diag::DiagnosticId::ExpectedToken, current().location, "catch");
        return false;
    }
    return true;
}

bool Parser::parseNoexceptSpecifier(bool& outIsNoexcept, Expr** outNoexceptExpr)
{
    if (match(compiler::lex::TokenKind::KwThrow)) {
        return detail::parseThrowExceptionSpec(*this, outIsNoexcept);
    }
    if (!expect(compiler::lex::TokenKind::KwNoexcept, "noexcept")) {
        return false;
    }
    outIsNoexcept = true;
    if (!match(compiler::lex::TokenKind::LParen)) {
        return true;
    }
    Expr* cond = parseExpression();
    if ((cond == nullptr) || !expect(compiler::lex::TokenKind::RParen, ")")) {
        return false;
    }
    const auto* bl = dynamic_cast<const BoolLiteralExpr*>(cond);
    if (bl != nullptr) {
        outIsNoexcept = bl->value;
        return true;
    }
    const auto* il = dynamic_cast<const IntLiteralExpr*>(cond);
    if (il != nullptr) {
        outIsNoexcept = (il->value != 0);
    } else if (outNoexceptExpr != nullptr) {
        *outNoexceptExpr = cond;
    } else {
        // Dependent noexcept expression ignored when caller does not capture it.
    }
    return true;
}

// clean-allow: CC-002 (header signature fixed in Parser.hpp/TypeSystem.hpp)
void Parser::parseAttributes(bool& outPacked, bool* outNoUniqueAddress, bool* outWeak, bool* outNoReturn,
    bool* outNoDiscard, bool* outDeprecated)
{
    // [ISO/IEC 14882:2024 §9.12] Consume balanced [[...]] and GNU __attribute__((...)) sequences.
    while (true) {
        if (match(compiler::lex::TokenKind::KwAttribute)) {
            detail::consumeGnuAttributes(*this, outPacked, outWeak, outNoReturn);
            continue;
        }
        if (check(compiler::lex::TokenKind::LBracket) && (peekToken(1).kind == compiler::lex::TokenKind::LBracket)) {
            const StdAttrTargets targets
                = makeStdAttrTargets(&outPacked, outNoUniqueAddress, outNoReturn, outNoDiscard, outDeprecated);
            detail::consumeStdAttributes(*this, targets);
            continue;
        }
        break;
    }
}

namespace detail {

bool ctorStructNamesMatch(const std::string& a, const std::string& b)
{
    if (a == b) {
        return true;
    }
    return !a.empty() && !b.empty() && (a.ends_with("::" + b) || b.ends_with("::" + a));
}

bool ctorParamTypeCoreMatches(const Type& a, const Type& b)
{
    return (a.base == b.base) && (a.pointerDepth == b.pointerDepth) && (a.isReference == b.isReference)
        && (a.isRvalueRef == b.isRvalueRef) && (a.arrayLength == b.arrayLength);
}

bool ctorParamTypeQualsMatch(const Type& a, const Type& b)
{
    return (a.isConst == b.isConst) && (a.isPointeeConst == b.isPointeeConst) && (a.isVolatile == b.isVolatile)
        && (a.isPointeeVolatile == b.isPointeeVolatile);
}

bool ctorParamTypesRoughlyMatch(const FunctionDecl* existing, const FunctionDecl* fn)
{
    if (existing->params.size() != fn->params.size()) {
        return false;
    }
    for (size_t i = 0u; i < existing->params.size(); ++i) {
        const Type& a = existing->params[i].richType;
        const Type& b = fn->params[i].richType;
        if (!ctorParamTypeCoreMatches(a, b) || !ctorParamTypeQualsMatch(a, b)
            || !ctorStructNamesMatch(a.structName, b.structName)) {
            return false;
        }
    }
    return true;
}

} // namespace detail

} // namespace compiler::parse
