/**
 * @file Parser.cpp
 * @brief Recursive-descent C++23 parser core, token navigation, and recovery.
 */
#include "compiler/parse/Parser.hpp"
#include "ParserInternal.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace compiler::parse {

/// @cond INTERNAL
namespace {

struct ParserCoreTag { };

struct SyncDepths {
    int paren { 0 };
    int bracket { 0 };
    int brace { 0 };
};

bool isZeroDepth(const SyncDepths& depths)
{
    return (depths.paren == 0) && (depths.bracket == 0) && (depths.brace == 0);
}

void updateSyncDepth(compiler::lex::TokenKind kind, SyncDepths& depths)
{
    switch (kind) {
    case compiler::lex::TokenKind::LParen:
        ++depths.paren;
        break;
    case compiler::lex::TokenKind::RParen:
        depths.paren -= (depths.paren > 0) ? 1 : 0;
        break;
    case compiler::lex::TokenKind::LBracket:
        ++depths.bracket;
        break;
    case compiler::lex::TokenKind::RBracket:
        depths.bracket -= (depths.bracket > 0) ? 1 : 0;
        break;
    case compiler::lex::TokenKind::LBrace:
        ++depths.brace;
        break;
    case compiler::lex::TokenKind::RBrace:
        depths.brace -= (depths.brace > 0) ? 1 : 0;
        break;
    default:
        break;
    }
}

} // namespace
/// @endcond

/// @cond INTERNAL
template <> struct ParserAccess<ParserCoreTag> {
    static void appendAndConstraint(Parser& p, Expr*& target, Expr* rhs)
    {
        if (target == nullptr) {
            target = rhs;
            return;
        }
        auto* comb     = p.context_.create<BinaryExpr>();
        comb->location = rhs->location;
        comb->op       = BinaryOp::LogicalAnd;
        comb->lhs      = target;
        comb->rhs      = rhs;
        target         = comb;
    }

    static void collectAbbrevParam(
        Parser& p, ParamDecl& param, std::vector<TemplateParam>& autoParams, Expr*& extraConstraint)
    {
        if (param.isExplicitObject || (param.richType.base != BaseTypeKind::Auto)) {
            return;
        }
        TemplateParam tp;
        tp.isTypeParam            = true;
        tp.isParameterPack        = param.isPackExpansion;
        tp.name                   = "__auto_tparam_" + std::to_string(autoParams.size());
        param.richType.base       = BaseTypeKind::TemplateParam;
        param.richType.structName = tp.name;
        if (param.placeholderConstraint != nullptr) {
            auto* qref = dynamic_cast<QualifiedRefExpr*>(param.placeholderConstraint);
            if (qref != nullptr) {
                Type argT;
                argT.base       = BaseTypeKind::TemplateParam;
                argT.structName = tp.name;
                qref->templateArgs.insert(qref->templateArgs.begin(), std::move(argT));
            }
            appendAndConstraint(p, extraConstraint, param.placeholderConstraint);
        }
        autoParams.push_back(std::move(tp));
    }

    static void synchronizeToBoundary(Parser& p, bool consumeClosingBrace)
    {
        SyncDepths depths;
        while (!p.check(compiler::lex::TokenKind::EndOfFile)) {
            const compiler::lex::TokenKind kind = p.current().kind;
            if ((kind == compiler::lex::TokenKind::RBrace) && isZeroDepth(depths)) {
                if (consumeClosingBrace) {
                    p.advance();
                }
                return;
            }
            if ((kind == compiler::lex::TokenKind::Semicolon) && isZeroDepth(depths)) {
                p.advance();
                return;
            }
            updateSyncDepth(kind, depths);
            p.advance();
        }
    }
};
/// @endcond

Parser::Parser(const std::vector<compiler::lex::Token>& tokens, ASTContext& context,
    compiler::diag::DiagnosticsEngine& diagnostics)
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
    parsingExport_       = false;
    insideAnonNamespace_ = false;
    anonRecordCounter_   = 0;
    auto* tu             = context_.create<TranslationUnit>();
    tu->typeSystem       = &context_.types();
    if (!tokens_.empty()) {
        tu->location = tokens_[0].location;
    }

    while (!check(compiler::lex::TokenKind::EndOfFile)) {
        const size_t beforePos = cursor_;
        if (!parseTopLevelItem(tu, LinkageKind::CPlusPlus)) {
            if (diagnostics_.errorCount() >= 32u) {
                break;
            }
            synchronizeToDeclBoundary();
            if ((cursor_ == beforePos) && !check(compiler::lex::TokenKind::EndOfFile)) {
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
    if (match(compiler::lex::TokenKind::Semicolon)) {
        return true;
    }
    if (check(compiler::lex::TokenKind::Identifier)) {
        const std::string& lex = current().lexeme;
        if ((lex == "__ccc_pragma_visibility_push_hidden") || (lex == "__ccc_pragma_visibility_push_default")
            || (lex == "__ccc_pragma_visibility_pop")) {
            const compiler::diag::SourceLocation loc = advance().location;
            match(compiler::lex::TokenKind::Semicolon);
            if (lex == "__ccc_pragma_visibility_pop") {
                if (visibilityStack_.empty()) {
                    reportError(compiler::diag::DiagnosticId::ExpectedToken, loc, "matching visibility push pragma");
                } else {
                    visibilityStack_.pop_back();
                }
            } else {
                visibilityStack_.push_back(lex == "__ccc_pragma_visibility_push_hidden");
            }
            return true;
        }
    }
    pendingNoStackProtector_ = false;
    pendingVisibility_       = 0;
    bool ignoredPacked       = false;
    TopLevelAttrs attrs;
    parseAttributes(ignoredPacked, nullptr, &attrs.isWeak, &attrs.isNoReturn, &attrs.isNoDiscard, &attrs.isDeprecated);
    if (match(compiler::lex::TokenKind::Semicolon)) {
        return true;
    }
    bool handled     = false;
    const bool hdrOk = detail::tryParseLeadingHeader(*this, tu, defaultLinkage, handled);
    if (handled) {
        return hdrOk;
    }
    LeadingDeclSpecs specs;
    specs.linkage     = defaultLinkage;
    const bool bodyOk = detail::tryParseTopLevelBody(*this, tu, specs, attrs, handled);
    if (handled) {
        return bodyOk;
    }
    const bool ctorOk = detail::tryParseStaticAnonUnionOrCtor(*this, tu, specs, handled);
    if (handled) {
        return ctorOk;
    }
    return detail::parseDeclWithSpecs(*this, tu, specs, attrs);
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

void Parser::reportError(compiler::diag::DiagnosticId id, compiler::diag::SourceLocation loc, std::string_view detail)
{
    if (!silentProbe_) {
        diagnostics_.emitError(id, loc, detail);
    }
}

bool Parser::matchTemplateGreater()
{
    if (match(compiler::lex::TokenKind::Greater)) {
        return true;
    }
    if (!pendingRightAngle_ && check(compiler::lex::TokenKind::ShiftRight)) {
        pendingGreaterToken_.kind     = compiler::lex::TokenKind::Greater;
        pendingGreaterToken_.lexeme   = ">";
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
    reportError(compiler::diag::DiagnosticId::ExpectedToken, current().location, ">");
    return false;
}

TemplateDecl* Parser::tryBuildAbbreviatedTemplate(FunctionDecl* fn)
{
    if (fn == nullptr) {
        return nullptr;
    }
    std::vector<TemplateParam> autoParams;
    Expr* extraConstraint = nullptr;
    for (ParamDecl& param : fn->params) {
        ParserAccess<ParserCoreTag>::collectAbbrevParam(*this, param, autoParams, extraConstraint);
    }
    if (autoParams.empty()) {
        return nullptr;
    }
    auto* tmpl            = context_.create<TemplateDecl>();
    tmpl->location        = fn->location;
    tmpl->name            = fn->name;
    tmpl->qualifiedName   = fn->qualifiedName;
    tmpl->params          = std::move(autoParams);
    tmpl->scopeNamespaces = fn->scopeNamespaces;
    tmpl->isExported      = fn->isExported;
    if (extraConstraint != nullptr) {
        ParserAccess<ParserCoreTag>::appendAndConstraint(*this, fn->requiresClause, extraConstraint);
    }
    tmpl->requiresClause    = fn->requiresClause;
    tmpl->templatedFunction = fn;
    return tmpl;
}

const compiler::lex::Token& Parser::current() const
{
    if (pendingRightAngle_) {
        return pendingGreaterToken_;
    }
    if (cursor_ < tokens_.size()) {
        return tokens_[cursor_];
    }
    return tokens_.back();
}

const compiler::lex::Token& Parser::peekToken(size_t offset) const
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

bool Parser::check(compiler::lex::TokenKind kind) const
{
    return current().kind == kind;
}

bool Parser::match(compiler::lex::TokenKind kind)
{
    if (!check(kind)) {
        return false;
    }
    advance();
    return true;
}

bool Parser::expect(compiler::lex::TokenKind kind, const char* detail)
{
    if (match(kind)) {
        return true;
    }
    reportError(compiler::diag::DiagnosticId::ExpectedToken, current().location, detail);
    return false;
}

const compiler::lex::Token& Parser::advance()
{
    if (pendingRightAngle_) {
        pendingRightAngle_ = false;
        return pendingGreaterToken_;
    }
    const compiler::lex::Token& tok = current();
    if (cursor_ + 1 < tokens_.size()) {
        ++cursor_;
    }
    return tok;
}

void Parser::synchronizeToStatementBoundary()
{
    ParserAccess<ParserCoreTag>::synchronizeToBoundary(*this, false);
}

void Parser::synchronizeToDeclBoundary()
{
    ParserAccess<ParserCoreTag>::synchronizeToBoundary(*this, true);
}

} // namespace compiler::parse
