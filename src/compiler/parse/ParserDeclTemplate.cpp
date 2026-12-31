/**
 * @file ParserDeclTemplate.cpp
 * @brief C++23 namespace, template parameter, concept, enum body, and template conversion parsing.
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

struct ParserDeclTplLocalTag { };

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserDeclTplLocalTag> {
    static bool parseAnonNamespace(Parser& p, TranslationUnit* tu)
    {
        // [ISO/IEC 14882:2024 §9.8.1] Anonymous namespace: namespace { ... }.
        ScopedBoolGuard anonGuard(p.insideAnonNamespace_, true);
        while (!p.check(compiler::lex::TokenKind::RBrace) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
            if (!p.parseTopLevelItem(tu, LinkageKind::CPlusPlus)) {
                return false;
            }
        }
        return p.expect(compiler::lex::TokenKind::RBrace, "}");
    }

    static bool parseNamespaceAlias(Parser& p, TranslationUnit* tu, const std::string& aliasName)
    {
        // [ISO/IEC 14882:2024 §9.8.3] Namespace alias definition: namespace Alias = QualifiedName;.
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> scopeArgs;
        std::string targetName;
        std::vector<Type> targetArgs;
        if (!p.parseQualifiedName(scopes, scopeArgs, targetName, targetArgs)
            || !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return false;
        }
        auto* ud             = p.context_.create<UsingDecl>();
        ud->location         = p.tokens_[p.cursor_ - 1u].location;
        ud->isDirective      = false;
        ud->isNamespaceAlias = true;
        ud->scopes           = std::move(scopes);
        if (!targetName.empty()) {
            ud->scopes.push_back(targetName);
        }
        ud->name                = aliasName;
        ud->enclosingNamespaces = p.namespaceStack_;
        tu->usingDecls.push_back(ud);
        return true;
    }

    static void recordInlineNamespace(Parser& p, TranslationUnit* tu)
    {
        std::string q = p.qualifyName("");
        if (q.size() >= 2u) {
            q.resize(q.size() - 2u);
        }
        tu->inlineNamespaces.push_back(std::move(q));
    }

    static bool parseNestedNamespaceSegments(Parser& p, TranslationUnit* tu, ScopedNamespacePop& nsGuard)
    {
        // [ISO/IEC 14882:2024 §9.8.1] Nested namespace definition: namespace A::inline B::C { ... }.
        while (p.match(compiler::lex::TokenKind::ColonColon)) {
            const bool segInline = p.match(compiler::lex::TokenKind::KwInline);
            if (!p.check(compiler::lex::TokenKind::Identifier)) {
                p.reportError(
                    compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "namespace identifier");
                return false;
            }
            p.namespaceStack_.push_back(p.advance().lexeme);
            ++nsGuard.count;
            if (segInline) {
                recordInlineNamespace(p, tu);
            }
        }
        return true;
    }

    static bool bindTemplateParamName(Parser& p, TemplateParam& param, std::vector<TemplateParam>& outParams,
        std::vector<std::string>& outLocalTypeNames, const char* errLabel)
    {
        if (p.check(compiler::lex::TokenKind::Identifier)) {
            param.name = p.advance().lexeme;
            outLocalTypeNames.push_back(param.name);
            p.pushKnownTypeName(param.name);
            return true;
        }
        if (isParamEndFollow(p.current().kind)) {
            // [ISO/IEC 14882:2024 §13.2] Synthesize placeholder name for unnamed template parameter.
            param.name = "__anon_tparam_" + std::to_string(outParams.size());
            return true;
        }
        p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, errLabel);
        return false;
    }

    static bool parseTemplateTemplateParam(Parser& p, TemplateParam& param, std::vector<TemplateParam>& outParams,
        std::vector<std::string>& outLocalTypeNames)
    {
        param.isTypeParam        = true;
        param.isTemplateTemplate = true;
        std::vector<std::string> innerNames;
        if (!p.parseTemplateParamList(param.templateTemplateParams, innerNames, nullptr)) {
            return false;
        }
        for (size_t i = 0; i < innerNames.size(); ++i) {
            p.popKnownTypeName();
        }
        p.insideTemplateHeader_ = true;
        if (!p.match(compiler::lex::TokenKind::KwClass) && !p.match(compiler::lex::TokenKind::KwTypename)) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "class or typename");
            return false;
        }
        param.isParameterPack = p.match(compiler::lex::TokenKind::Ellipsis);
        if (!bindTemplateParamName(p, param, outParams, outLocalTypeNames, "template template parameter name")) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::Equal)) {
            param.hasDefault = true;
            return p.parseTypeId(param.defaultType);
        }
        return true;
    }

    static bool parseTypeTemplateParam(Parser& p, TemplateParam& param, std::vector<TemplateParam>& outParams,
        std::vector<std::string>& outLocalTypeNames)
    {
        param.isTypeParam = true;
        // [ISO/IEC 14882:2024 §13.7.4] Parse template type parameter pack (typename... or class...).
        param.isParameterPack = p.match(compiler::lex::TokenKind::Ellipsis);
        if (!bindTemplateParamName(p, param, outParams, outLocalTypeNames, "template parameter name")) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::Equal)) {
            param.hasDefault = true;
            return p.parseTypeId(param.defaultType);
        }
        return true;
    }

    static bool parseAutoNttpParam(Parser& p, TemplateParam& param, std::vector<TemplateParam>& outParams,
        std::vector<std::string>& outLocalTypeNames)
    {
        param.isTypeParam     = false;
        param.isAutoNTTP      = true;
        param.isParameterPack = p.match(compiler::lex::TokenKind::Ellipsis);
        if (!bindTemplateParamName(p, param, outParams, outLocalTypeNames, "non-type template parameter")) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::Equal)) {
            param.hasDefault  = true;
            param.defaultExpr = p.parseShift();
            return param.defaultExpr != nullptr;
        }
        return true;
    }

    static bool parseNonTypeTemplateParam(Parser& p, TemplateParam& param, std::vector<TemplateParam>& outParams,
        std::vector<std::string>& outLocalTypeNames, const char* errLabel)
    {
        param.isTypeParam = false;
        if (!p.parseTypeId(param.nonType)) {
            return false;
        }
        param.isParameterPack = p.match(compiler::lex::TokenKind::Ellipsis);
        if (!bindTemplateParamName(p, param, outParams, outLocalTypeNames, errLabel)) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::Equal)) {
            param.hasDefault  = true;
            param.defaultExpr = p.parseShift();
            return param.defaultExpr != nullptr;
        }
        return true;
    }

    static bool finishConstrainedTemplateParam(Parser& p, TemplateParam& param, std::vector<TemplateParam>& outParams,
        std::vector<std::string>& outLocalTypeNames, const compiler::diag::SourceLocation& qLoc,
        std::vector<std::string> cScopes, std::vector<std::vector<Type>> cScopeArgs, std::string cName,
        std::vector<Type> cArgs, Expr** outImplicitConstraint)
    {
        if (p.match(compiler::lex::TokenKind::KwAuto)) {
            param.isTypeParam = false;
            param.isAutoNTTP  = true;
        } else {
            param.isTypeParam = true;
        }
        param.isParameterPack = p.match(compiler::lex::TokenKind::Ellipsis);
        if (!bindTemplateParamName(p, param, outParams, outLocalTypeNames, "template parameter name")) {
            return false;
        }
        Type argType;
        argType.base            = BaseTypeKind::TemplateParam;
        argType.structName      = param.name;
        auto* qref              = p.context_.create<QualifiedRefExpr>();
        qref->location          = qLoc;
        qref->scopes            = std::move(cScopes);
        qref->scopeTemplateArgs = std::move(cScopeArgs);
        qref->name              = std::move(cName);
        qref->templateArgs      = std::move(cArgs);
        // [ISO/IEC 14882:2024 §13.4.2] Constrained parameter placeholder binds first concept argument.
        qref->templateArgs.insert(qref->templateArgs.begin(), std::move(argType));
        if (outImplicitConstraint != nullptr) {
            appendConstraintBinary(p.context_, *outImplicitConstraint, qref);
        }
        if (!p.match(compiler::lex::TokenKind::Equal)) {
            return true;
        }
        param.hasDefault = true;
        if (param.isTypeParam) {
            return p.parseTypeId(param.defaultType);
        }
        param.defaultExpr = p.parseShift();
        return param.defaultExpr != nullptr;
    }

    static bool parseConstrainedOrNonTypeParam(Parser& p, TemplateParam& param, std::vector<TemplateParam>& outParams,
        std::vector<std::string>& outLocalTypeNames, Expr** outImplicitConstraint)
    {
        std::vector<std::string> cScopes;
        std::vector<std::vector<Type>> cScopeArgs;
        std::string cName;
        std::vector<Type> cArgs;
        const size_t savedPos                     = p.cursor_;
        const bool savedPendingGreater            = p.pendingRightAngle_;
        const compiler::diag::SourceLocation qLoc = p.current().location;
        // [temp.param] A qualified type followed by a name also introduces a non-type parameter.
        const bool parsedConcept = p.parseQualifiedName(cScopes, cScopeArgs, cName, cArgs)
            && p.isKnownConceptName(joinScopes(cScopes, cName))
            && (isConceptAutoFollow(p.current().kind) || isParamEndFollow(p.current().kind));
        if (parsedConcept) {
            return finishConstrainedTemplateParam(p, param, outParams, outLocalTypeNames, qLoc, std::move(cScopes),
                std::move(cScopeArgs), std::move(cName), std::move(cArgs), outImplicitConstraint);
        }
        p.cursor_            = savedPos;
        p.pendingRightAngle_ = savedPendingGreater;
        return parseNonTypeTemplateParam(p, param, outParams, outLocalTypeNames, "template parameter");
    }

    static bool parseOneTemplateParam(Parser& p, TemplateParam& param, std::vector<TemplateParam>& outParams,
        std::vector<std::string>& outLocalTypeNames, Expr** outImplicitConstraint)
    {
        if (p.match(compiler::lex::TokenKind::KwTemplate)) {
            return parseTemplateTemplateParam(p, param, outParams, outLocalTypeNames);
        }
        if (p.match(compiler::lex::TokenKind::KwTypename) || p.match(compiler::lex::TokenKind::KwClass)) {
            return parseTypeTemplateParam(p, param, outParams, outLocalTypeNames);
        }
        if (p.match(compiler::lex::TokenKind::KwAuto)) {
            return parseAutoNttpParam(p, param, outParams, outLocalTypeNames);
        }
        if (p.check(compiler::lex::TokenKind::Identifier)
            && (p.isKnownConceptName(p.current().lexeme)
                || (p.peekToken(1).kind == compiler::lex::TokenKind::ColonColon))) {
            return parseConstrainedOrNonTypeParam(p, param, outParams, outLocalTypeNames, outImplicitConstraint);
        }
        return parseNonTypeTemplateParam(p, param, outParams, outLocalTypeNames, "non-type template parameter");
    }

    static bool parseChainedTemplateHeads(Parser& p, TemplateDecl* tmpl, std::vector<std::string>& localTypeNames,
        Expr*& implicitConstraint, TemplateDeclSpecs& specs)
    {
        // [ISO/IEC 14882:2024 §13.7.3] Support chained template-heads for out-of-line member templates.
        while (p.check(compiler::lex::TokenKind::KwTemplate)) {
            p.advance();
            if (p.check(compiler::lex::TokenKind::Less) && (p.peekToken(1).kind == compiler::lex::TokenKind::Greater)) {
                p.advance();
                p.advance();
            } else if (p.check(compiler::lex::TokenKind::Less)) {
                Expr* localConstraint = implicitConstraint;
                const bool okParams   = p.parseTemplateParamList(tmpl->params, localTypeNames, &localConstraint);
                implicitConstraint    = localConstraint;
                if (!okParams) {
                    return false;
                }
            } else {
                p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "<");
                return false;
            }
            if (p.match(compiler::lex::TokenKind::KwRequires)) {
                Expr* innerReq = p.parseLogicalOr();
                if (innerReq == nullptr) {
                    return false;
                }
                appendConstraintBinary(p.context_, implicitConstraint, innerReq);
            }
            tmpl->requiresClause = implicitConstraint;
            bool ignoredPacked   = false;
            p.parseAttributes(
                ignoredPacked, nullptr, &specs.isWeak, &specs.isNoReturn, &specs.isNoDiscard, &specs.isDeprecated);
        }
        return true;
    }

    static bool parseConceptDecl(
        Parser& p, TranslationUnit* tu, TemplateDecl* tmpl, const compiler::diag::SourceLocation& startLoc)
    {
        if (!p.check(compiler::lex::TokenKind::Identifier)) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "concept identifier");
            return false;
        }
        auto* cd            = p.context_.create<ConceptDecl>();
        cd->location        = startLoc;
        cd->name            = p.advance().lexeme;
        cd->qualifiedName   = p.qualifyName(cd->name);
        cd->params          = std::move(tmpl->params);
        cd->scopeNamespaces = std::move(tmpl->scopeNamespaces);
        if (!p.expect(compiler::lex::TokenKind::Equal, "=")) {
            return false;
        }
        cd->constraintExpr = p.parseExpression();
        if ((cd->constraintExpr == nullptr) || !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return false;
        }
        cd->isExported = p.parsingExport_;
        p.addKnownConceptName(cd->name);
        p.addKnownConceptName(cd->qualifiedName);
        tu->concepts.push_back(cd);
        return true;
    }

    static bool parseEnumBodyEntries(Parser& p, EnumDecl* ed, bool parseAttrs)
    {
        int64_t nextValue = 0;
        while (!p.check(compiler::lex::TokenKind::RBrace) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
            if (!p.check(compiler::lex::TokenKind::Identifier)) {
                p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "enumerator");
                return false;
            }
            const std::string eName = p.advance().lexeme;
            if (parseAttrs) {
                bool ignoredPacked = false;
                p.parseAttributes(ignoredPacked);
            }
            if (p.match(compiler::lex::TokenKind::Equal)) {
                Expr* initExpr = p.parseAssignment();
                if (initExpr == nullptr) {
                    return false;
                }
                int64_t evaluated = 0;
                if (p.evaluateEnumInitExpr(initExpr, ed->enumerators, evaluated)) {
                    nextValue = evaluated;
                }
            }
            ed->enumerators.emplace_back(eName, nextValue);
            ++nextValue;
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        return true;
    }

    static bool parseExplicitEnumSpec(Parser& p, TranslationUnit* tu)
    {
        // [ISO/IEC 14882:2024 §13.9.4] Accept explicit specialisation of member enumerations.
        const compiler::diag::SourceLocation enumLoc = p.advance().location;
        auto* ed                                     = p.context_.create<EnumDecl>();
        ed->location                                 = enumLoc;
        ed->isScoped       = p.match(compiler::lex::TokenKind::KwClass) || p.match(compiler::lex::TokenKind::KwStruct);
        ed->underlyingType = Type::fromTypeKind(TypeKind::Int32);
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> scopeArgs;
        std::string eName;
        std::vector<Type> eArgs;
        if (!p.parseQualifiedName(scopes, scopeArgs, eName, eArgs)) {
            return false;
        }
        ed->name          = eName;
        ed->qualifiedName = p.qualifyName(joinScopes(scopes, eName));
        if (p.match(compiler::lex::TokenKind::Colon) && !p.parseType(ed->underlyingType)) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::Semicolon)) {
            tu->enums.push_back(ed);
            return true;
        }
        if (!p.expect(compiler::lex::TokenKind::LBrace, "{") || !parseEnumBodyEntries(p, ed, false)
            || !p.expect(compiler::lex::TokenKind::RBrace, "}")
            || !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return false;
        }
        tu->enums.push_back(ed);
        return true;
    }

    static bool tryParseTemplatedDeductionGuide(Parser& p, TranslationUnit* tu, TemplateDecl* tmpl, bool& handled)
    {
        const bool startsExp = p.check(compiler::lex::TokenKind::KwExplicit)
            && (p.peekToken(1).kind == compiler::lex::TokenKind::Identifier)
            && (p.peekToken(2).kind == compiler::lex::TokenKind::LParen);
        const bool startsNamed = p.check(compiler::lex::TokenKind::Identifier)
            && (p.peekToken(1).kind == compiler::lex::TokenKind::LParen) && p.isKnownTypeName(p.current().lexeme);
        if (!startsExp && !startsNamed) {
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
        const bool ok = !guideName.empty() && p.match(compiler::lex::TokenKind::LParen)
            && p.parseParamList(guideParams, false, true) && p.match(compiler::lex::TokenKind::Arrow)
            && p.parseTypeId(guideTarget) && p.match(compiler::lex::TokenKind::Semicolon);
        p.silentProbe_ = oldProbe;
        if (!ok) {
            p.cursor_ = savedGuide;
            return true;
        }
        handled             = true;
        auto* dg            = p.context_.create<DeductionGuideDecl>();
        dg->location        = guideLoc;
        dg->name            = guideName;
        dg->qualifiedName   = p.qualifyName(guideName);
        dg->templateParams  = std::move(tmpl->params);
        dg->params          = std::move(guideParams);
        dg->targetType      = std::move(guideTarget);
        dg->isExplicit      = isGuideExplicit;
        dg->requiresClause  = tmpl->requiresClause;
        dg->scopeNamespaces = std::move(tmpl->scopeNamespaces);
        tu->deductionGuides.push_back(dg);
        return true;
    }

    static bool stepTemplateDeclSpec(Parser& p, TemplateDeclSpecs& specs)
    {
        if (p.match(compiler::lex::TokenKind::KwInline)) {
            specs.isInline = true;
        } else if (p.match(compiler::lex::TokenKind::KwConstexpr)) {
            specs.isConstexpr = true;
        } else if (p.match(compiler::lex::TokenKind::KwConsteval)) {
            specs.isConsteval = true;
        } else if (p.match(compiler::lex::TokenKind::KwStatic)) {
            specs.isStatic = true;
        } else if (p.match(compiler::lex::TokenKind::KwConstinit)) {
            specs.isConstinit = true;
        } else if (p.match(compiler::lex::TokenKind::KwThreadLocal)) {
            specs.isThreadLocal = true;
        } else {
            p.advance();
            specs.isExplicitConv = true;
            if (p.match(compiler::lex::TokenKind::LParen)) {
                specs.explicitConvCond = p.parseExpression();
                if ((specs.explicitConvCond == nullptr) || !p.expect(compiler::lex::TokenKind::RParen, ")")) {
                    return false;
                }
            }
        }
        return true;
    }

    static bool parseConvOpQuals(Parser& p, FunctionDecl* conv)
    {
        while (isMethodQualToken(p.current().kind)) {
            if (p.match(compiler::lex::TokenKind::KwConst)) {
                conv->isConstMethod = true;
            } else if (p.match(compiler::lex::TokenKind::KwVolatile)) {
                conv->isVolatileMethod = true;
            } else if (p.check(compiler::lex::TokenKind::KwNoexcept) || p.check(compiler::lex::TokenKind::KwThrow)) {
                if (!p.parseNoexceptSpecifier(conv->isNoexcept, &conv->noexceptExpr)) {
                    return false;
                }
            } else if (p.match(compiler::lex::TokenKind::KwOverride)) {
                conv->isOverride = true;
                conv->isVirtual  = true;
            } else if (p.match(compiler::lex::TokenKind::KwFinal)) {
                conv->isFinal = true;
            } else if (p.match(compiler::lex::TokenKind::AmpAmp)) {
                conv->refQualifier = RefQualifier::RValue;
            } else if (p.match(compiler::lex::TokenKind::Amp)) {
                conv->refQualifier = RefQualifier::LValue;
            } else {
                // No action required for other method qualifier tokens.
            }
        }
        return true;
    }

    static bool probeConvOperatorTarget(Parser& p, Type& convTarget)
    {
        const bool oldProbe = p.silentProbe_;
        p.silentProbe_      = true;
        bool parsed         = p.parseType(convTarget);
        if (parsed) {
            if (p.check(compiler::lex::TokenKind::Identifier)
                && (p.peekToken(1).kind == compiler::lex::TokenKind::ColonColon)
                && (p.peekToken(2).kind == compiler::lex::TokenKind::Star)) {
                p.advance();
                p.advance();
                p.advance();
                convTarget.base = BaseTypeKind::MemberPointer;
            }
            while (p.match(compiler::lex::TokenKind::KwConst) || p.match(compiler::lex::TokenKind::KwVolatile)) { }
            parsed = p.check(compiler::lex::TokenKind::LParen);
        }
        p.silentProbe_ = oldProbe;
        return parsed;
    }

    static FunctionDecl* makeConvOpDecl(Parser& p, const compiler::diag::SourceLocation& convLoc,
        const Type& convTarget, const std::string& ownerQual, const std::vector<std::string>& scopeNs)
    {
        auto* conv     = p.context_.create<FunctionDecl>();
        conv->location = convLoc;
        conv->name     = "operator "
            + (convTarget.canonicalType.isValid() ? p.context_.types().formatType(convTarget.canonicalType)
                                                  : convTarget.structName);
        conv->qualifiedName   = ownerQual + "::" + conv->name;
        conv->returnRichType  = convTarget;
        conv->returnType      = convTarget.toTypeKind();
        conv->isMemberMethod  = true;
        conv->ownerStruct     = ownerQual;
        conv->scopeNamespaces = scopeNs;
        conv->scopeNamespaces.push_back(ownerQual);
        return conv;
    }

    static bool tryParseTemplateConvOp(Parser& p, TranslationUnit* tu, TemplateDecl* tmpl,
        const std::string& enclosingStructName, const TemplateDeclSpecs& specs, Expr*& implicitConstraint,
        bool& handled)
    {
        if (enclosingStructName.empty() || !p.check(compiler::lex::TokenKind::Identifier)
            || (p.current().lexeme != "operator")) {
            return true;
        }
        const size_t savedConv                       = p.cursor_;
        const compiler::diag::SourceLocation convLoc = p.current().location;
        p.advance();
        Type convTarget;
        if (!probeConvOperatorTarget(p, convTarget)) {
            p.cursor_ = savedConv;
            return true;
        }
        handled = true;
        FunctionDecl* conv
            = makeConvOpDecl(p, convLoc, convTarget, p.qualifyName(enclosingStructName), tmpl->scopeNamespaces);
        conv->isConstexpr  = specs.isConstexpr;
        conv->isConsteval  = specs.isConsteval;
        conv->isInline     = specs.isInline;
        conv->isExplicit   = specs.isExplicitConv;
        conv->explicitCond = specs.explicitConvCond;
        if (!p.expect(compiler::lex::TokenKind::LParen, "(") || !p.expect(compiler::lex::TokenKind::RParen, ")")
            || !parseConvOpQuals(p, conv)) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::KwRequires)) {
            ScopedBoolGuard reqGuard(p.inRequiresClause_, true);
            conv->requiresClause = p.parseLogicalOr();
            if (conv->requiresClause == nullptr) {
                return false;
            }
            appendConstraintBinary(p.context_, implicitConstraint, conv->requiresClause);
        }
        if (!p.parseFunctionBodyOrEnding(conv, true, true)) {
            return false;
        }
        conv->requiresClause    = implicitConstraint;
        tmpl->requiresClause    = implicitConstraint;
        tmpl->name              = conv->name;
        tmpl->qualifiedName     = conv->qualifiedName;
        tmpl->isExported        = p.parsingExport_;
        conv->isExported        = p.parsingExport_;
        tmpl->templatedFunction = conv;
        tu->templates.push_back(tmpl);
        return true;
    }
};

namespace detail {

bool parseAnonNamespace(Parser& p, TranslationUnit* tu)
{
    return ParserAccess<ParserDeclTplLocalTag>::parseAnonNamespace(p, tu);
}

bool parseEnumBodyEntries(Parser& p, EnumDecl* ed, bool parseAttrs)
{
    return ParserAccess<ParserDeclTplLocalTag>::parseEnumBodyEntries(p, ed, parseAttrs);
}

bool parseNamespaceAlias(Parser& p, TranslationUnit* tu, const std::string& aliasName)
{
    return ParserAccess<ParserDeclTplLocalTag>::parseNamespaceAlias(p, tu, aliasName);
}

bool parseNestedNamespaceSegments(Parser& p, TranslationUnit* tu, ScopedNamespacePop& nsGuard)
{
    return ParserAccess<ParserDeclTplLocalTag>::parseNestedNamespaceSegments(p, tu, nsGuard);
}

bool parseOneTemplateParam(Parser& p, TemplateParam& param, std::vector<TemplateParam>& outParams,
    std::vector<std::string>& outLocalTypeNames, Expr** outImplicitConstraint)
{
    return ParserAccess<ParserDeclTplLocalTag>::parseOneTemplateParam(
        p, param, outParams, outLocalTypeNames, outImplicitConstraint);
}

void recordInlineNamespace(Parser& p, TranslationUnit* tu)
{
    ParserAccess<ParserDeclTplLocalTag>::recordInlineNamespace(p, tu);
}

bool parseChainedTemplateHeads(Parser& p, TemplateDecl* tmpl, std::vector<std::string>& localTypeNames,
    Expr*& implicitConstraint, TemplateDeclSpecs& specs)
{
    return ParserAccess<ParserDeclTplLocalTag>::parseChainedTemplateHeads(
        p, tmpl, localTypeNames, implicitConstraint, specs);
}

bool parseConceptDecl(
    Parser& p, TranslationUnit* tu, TemplateDecl* tmpl, const compiler::diag::SourceLocation& startLoc)
{
    return ParserAccess<ParserDeclTplLocalTag>::parseConceptDecl(p, tu, tmpl, startLoc);
}

bool parseExplicitEnumSpec(Parser& p, TranslationUnit* tu)
{
    return ParserAccess<ParserDeclTplLocalTag>::parseExplicitEnumSpec(p, tu);
}

bool stepTemplateDeclSpec(Parser& p, TemplateDeclSpecs& specs)
{
    return ParserAccess<ParserDeclTplLocalTag>::stepTemplateDeclSpec(p, specs);
}

// clean-allow: CC-002 (pre-existing ParserAccess helper signature)
bool tryParseTemplateConvOp(Parser& p, TranslationUnit* tu, TemplateDecl* tmpl, const std::string& enclosingStructName,
    const TemplateDeclSpecs& specs, Expr*& implicitConstraint, bool& handled)
{
    return ParserAccess<ParserDeclTplLocalTag>::tryParseTemplateConvOp(
        p, tu, tmpl, enclosingStructName, specs, implicitConstraint, handled);
}

bool tryParseTemplatedDeductionGuide(Parser& p, TranslationUnit* tu, TemplateDecl* tmpl, bool& handled)
{
    return ParserAccess<ParserDeclTplLocalTag>::tryParseTemplatedDeductionGuide(p, tu, tmpl, handled);
}

FunctionDecl* makeConvOpDecl(Parser& p, const compiler::diag::SourceLocation& convLoc, const Type& convTarget,
    const std::string& ownerQual, const std::vector<std::string>& scopeNs)
{
    return ParserAccess<ParserDeclTplLocalTag>::makeConvOpDecl(p, convLoc, convTarget, ownerQual, scopeNs);
}

bool parseConvOpQuals(Parser& p, FunctionDecl* conv)
{
    return ParserAccess<ParserDeclTplLocalTag>::parseConvOpQuals(p, conv);
}

bool probeConvOperatorTarget(Parser& p, Type& convTarget)
{
    return ParserAccess<ParserDeclTplLocalTag>::probeConvOperatorTarget(p, convTarget);
}

} // namespace detail

/// @endcond

} // namespace compiler::parse
