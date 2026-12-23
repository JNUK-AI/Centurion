/**
 * @file ParserDecl.cpp
 * @brief C++23 declaration, type, template, class, enum, and declarator parsing.
 */
#include "ParserInternal.hpp"
#include "compiler/parse/Parser.hpp"

#include <algorithm>
#include <limits>

namespace compiler {

using parser_detail::isBuiltinTypeToken;
using parser_detail::tokenToAssignOp;

bool Parser::parseNamespaceDecl(TranslationUnit* tu, bool isInline)
{
    if (!expect(TokenKind::KwNamespace, "namespace")) {
        return false;
    }

    // [ISO/IEC 14882:2024 §9.8.1] Anonymous namespace: namespace { ... }.
    if (match(TokenKind::LBrace)) {
        const bool prevAnon = insideAnonNamespace_;
        insideAnonNamespace_ = true;
        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            if (!parseTopLevelItem(tu, LinkageKind::CPlusPlus)) {
                insideAnonNamespace_ = prevAnon;
                return false;
            }
        }
        insideAnonNamespace_ = prevAnon;
        return expect(TokenKind::RBrace, "}");
    }

    if (!check(TokenKind::Identifier)) {
        reportError(DiagnosticId::ExpectedToken, current().location, "namespace identifier");
        return false;
    }

    const std::string firstSeg = advance().lexeme;

    // [ISO/IEC 14882:2024 §9.8.3] Namespace alias definition: namespace Alias = QualifiedName;.
    if (match(TokenKind::Equal)) {
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> scopeArgs;
        std::string targetName;
        std::vector<Type> targetArgs;
        if (!parseQualifiedName(scopes, scopeArgs, targetName, targetArgs)
            || !expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        auto* ud = context_.create<UsingDecl>();
        ud->location = tokens_[cursor_ - 1].location;
        ud->isDirective = false;
        ud->isNamespaceAlias = true;
        ud->scopes = std::move(scopes);
        if (!targetName.empty()) {
            ud->scopes.push_back(targetName);
        }
        ud->name = firstSeg;
        ud->enclosingNamespaces = namespaceStack_;
        tu->usingDecls.push_back(ud);
        return true;
    }

    std::vector<std::string> pushedSegments;
    pushedSegments.push_back(firstSeg);
    namespaceStack_.push_back(firstSeg);
    if (isInline) {
        tu->inlineNamespaces.push_back(qualifyName(""));
        if (!tu->inlineNamespaces.back().empty()) {
            tu->inlineNamespaces.back().pop_back();
            tu->inlineNamespaces.back().pop_back();
        }
    }

    // [ISO/IEC 14882:2024 §9.8.1] Nested namespace definition: namespace A::inline B::C { ... }.
    while (match(TokenKind::ColonColon)) {
        const bool segInline = match(TokenKind::KwInline);
        if (!check(TokenKind::Identifier)) {
            for (size_t i = 0; i < pushedSegments.size(); ++i) {
                namespaceStack_.pop_back();
            }
            reportError(DiagnosticId::ExpectedToken, current().location, "namespace identifier");
            return false;
        }
        const std::string seg = advance().lexeme;
        pushedSegments.push_back(seg);
        namespaceStack_.push_back(seg);
        if (segInline) {
            std::string q = qualifyName("");
            if (q.size() >= 2U) {
                q.resize(q.size() - 2U);
            }
            tu->inlineNamespaces.push_back(std::move(q));
        }
    }

    if (!expect(TokenKind::LBrace, "{")) {
        for (size_t i = 0; i < pushedSegments.size(); ++i) {
            namespaceStack_.pop_back();
        }
        return false;
    }

    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        if (!parseTopLevelItem(tu, LinkageKind::CPlusPlus)) {
            for (size_t i = 0; i < pushedSegments.size(); ++i) {
                namespaceStack_.pop_back();
            }
            return false;
        }
    }
    for (size_t i = 0; i < pushedSegments.size(); ++i) {
        namespaceStack_.pop_back();
    }
    return expect(TokenKind::RBrace, "}");
}

bool Parser::parseTemplateParamList(
    std::vector<TemplateParam>& outParams,
    std::vector<std::string>& outLocalTypeNames,
    Expr** outImplicitConstraint)
{
    if (!expect(TokenKind::Less, "<")) {
        return false;
    }

    auto appendConstraint = [&](Expr* rhs) {
        if (rhs == nullptr || outImplicitConstraint == nullptr) {
            return;
        }
        if (*outImplicitConstraint == nullptr) {
            *outImplicitConstraint = rhs;
        } else {
            auto* comb = context_.create<BinaryExpr>();
            comb->location = rhs->location;
            comb->op = BinaryOp::LogicalAnd;
            comb->lhs = *outImplicitConstraint;
            comb->rhs = rhs;
            *outImplicitConstraint = comb;
        }
    };

    if (check(TokenKind::Greater)) {
        advance();
        return true;
    }

    insideTemplateHeader_ = true;
    while (true) {
        TemplateParam param;
        auto bindTemplateParamName = [&](const char* errLabel) -> bool {
            if (check(TokenKind::Identifier)) {
                param.name = advance().lexeme;
                outLocalTypeNames.push_back(param.name);
                pushKnownTypeName(param.name);
                return true;
            }
            if (check(TokenKind::Comma) || check(TokenKind::Greater) || check(TokenKind::ShiftRight) || check(TokenKind::Equal)) {
                // [ISO/IEC 14882:2024 §13.2] Synthesize placeholder name for unnamed template parameter.
                param.name = "__anon_tparam_" + std::to_string(outParams.size());
                return true;
            }
            insideTemplateHeader_ = false;
            reportError(DiagnosticId::ExpectedToken, current().location, errLabel);
            return false;
        };
        if (match(TokenKind::KwTemplate)) {
            param.isTypeParam = true;
            param.isTemplateTemplate = true;
            std::vector<std::string> innerNames;
            if (!parseTemplateParamList(param.templateTemplateParams, innerNames, nullptr)) {
                insideTemplateHeader_ = false;
                return false;
            }
            for (size_t i = 0; i < innerNames.size(); ++i) {
                popKnownTypeName();
            }
            insideTemplateHeader_ = true;
            if (!match(TokenKind::KwClass) && !match(TokenKind::KwTypename)) {
                insideTemplateHeader_ = false;
                reportError(DiagnosticId::ExpectedToken, current().location, "class or typename");
                return false;
            }
            if (match(TokenKind::Ellipsis)) {
                param.isParameterPack = true;
            }
            if (!bindTemplateParamName("template template parameter name")) {
                return false;
            }
            if (match(TokenKind::Equal)) {
                param.hasDefault = true;
                if (!parseTypeId(param.defaultType)) {
                    insideTemplateHeader_ = false;
                    return false;
                }
            }
        } else if (match(TokenKind::KwTypename) || match(TokenKind::KwClass)) {
            param.isTypeParam = true;
            // [ISO/IEC 14882:2024 §13.7.4] Parse template type parameter pack (typename... or class...).
            if (match(TokenKind::Ellipsis)) {
                param.isParameterPack = true;
            }
            if (!bindTemplateParamName("template parameter name")) {
                return false;
            }
            if (match(TokenKind::Equal)) {
                param.hasDefault = true;
                if (!parseTypeId(param.defaultType)) {
                    insideTemplateHeader_ = false;
                    return false;
                }
            }
        } else if (match(TokenKind::KwAuto)) {
            param.isTypeParam = false;
            param.isAutoNTTP = true;
            if (match(TokenKind::Ellipsis)) {
                param.isParameterPack = true;
            }
            if (!bindTemplateParamName("non-type template parameter")) {
                return false;
            }
            if (match(TokenKind::Equal)) {
                param.hasDefault = true;
                param.defaultExpr = parseShift();
                if (param.defaultExpr == nullptr) {
                    insideTemplateHeader_ = false;
                    return false;
                }
            }
        } else if (check(TokenKind::Identifier)
            && (isKnownConceptName(current().lexeme)
                || peekToken(1).kind == TokenKind::ColonColon)) {
            std::vector<std::string> cScopes;
            std::vector<std::vector<Type>> cScopeArgs;
            std::string cName;
            std::vector<Type> cArgs;
            const size_t savedPos = cursor_;
            const bool savedPendingGreater = pendingRightAngle_;
            const SourceLocation qLoc = current().location;
            if (parseQualifiedName(cScopes, cScopeArgs, cName, cArgs)
                && (check(TokenKind::Identifier) || check(TokenKind::Ellipsis) || check(TokenKind::KwAuto)
                    || (isKnownConceptName(cName)
                        && (check(TokenKind::Comma) || check(TokenKind::Greater) || check(TokenKind::ShiftRight) || check(TokenKind::Equal))))) {
                if (match(TokenKind::KwAuto)) {
                    param.isTypeParam = false;
                    param.isAutoNTTP = true;
                } else {
                    param.isTypeParam = true;
                }
                if (match(TokenKind::Ellipsis)) {
                    param.isParameterPack = true;
                }
                if (!bindTemplateParamName("template parameter name")) {
                    return false;
                }

                Type argType;
                argType.base = BaseTypeKind::TemplateParam;
                argType.structName = param.name;
                auto* qref = context_.create<QualifiedRefExpr>();
                qref->location = qLoc;
                qref->scopes = std::move(cScopes);
                qref->scopeTemplateArgs = std::move(cScopeArgs);
                qref->name = std::move(cName);
                qref->templateArgs = std::move(cArgs);
                // [ISO/IEC 14882:2024 §13.4.2] Constrained parameter placeholder binds first concept argument.
                qref->templateArgs.insert(qref->templateArgs.begin(), std::move(argType));
                appendConstraint(qref);
                if (match(TokenKind::Equal)) {
                    param.hasDefault = true;
                    if (param.isTypeParam) {
                        if (!parseTypeId(param.defaultType)) {
                            insideTemplateHeader_ = false;
                            return false;
                        }
                    } else {
                        param.defaultExpr = parseShift();
                        if (param.defaultExpr == nullptr) {
                            insideTemplateHeader_ = false;
                            return false;
                        }
                    }
                }
            } else {
                cursor_ = savedPos;
                pendingRightAngle_ = savedPendingGreater;
                param.isTypeParam = false;
                if (!parseTypeId(param.nonType)) {
                    insideTemplateHeader_ = false;
                    return false;
                }
                if (match(TokenKind::Ellipsis)) {
                    param.isParameterPack = true;
                }
                if (!bindTemplateParamName("template parameter")) {
                    return false;
                }
                if (match(TokenKind::Equal)) {
                    param.hasDefault = true;
                    param.defaultExpr = parseShift();
                    if (param.defaultExpr == nullptr) {
                        insideTemplateHeader_ = false;
                        return false;
                    }
                }
            }
        } else {
            param.isTypeParam = false;
            if (!parseTypeId(param.nonType)) {
                insideTemplateHeader_ = false;
                return false;
            }
            if (match(TokenKind::Ellipsis)) {
                param.isParameterPack = true;
            }
            if (!bindTemplateParamName("non-type template parameter")) {
                return false;
            }
            if (match(TokenKind::Equal)) {
                param.hasDefault = true;
                param.defaultExpr = parseShift();
                if (param.defaultExpr == nullptr) {
                    insideTemplateHeader_ = false;
                    return false;
                }
            }
        }
        outParams.push_back(std::move(param));
        if (!match(TokenKind::Comma)) {
            break;
        }
    }
    insideTemplateHeader_ = false;
    return expectTemplateGreater();
}

bool Parser::parseTemplateDecl(TranslationUnit* tu, const std::string& enclosingStructName)
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwTemplate, "template")) {
        return false;
    }

    auto* tmpl = context_.create<TemplateDecl>();
    tmpl->location = startLoc;
    tmpl->scopeNamespaces = namespaceStack_;

    std::vector<std::string> localTypeNames;
    Expr* implicitConstraint = nullptr;
    auto appendConstraintAnd = [&](Expr* rhs) {
        if (rhs == nullptr) {
            return;
        }
        if (implicitConstraint == nullptr) {
            implicitConstraint = rhs;
        } else {
            auto* comb = context_.create<BinaryExpr>();
            comb->location = rhs->location;
            comb->op = BinaryOp::LogicalAnd;
            comb->lhs = implicitConstraint;
            comb->rhs = rhs;
            implicitConstraint = comb;
        }
    };

    if (check(TokenKind::Less) && peekToken(1).kind == TokenKind::Greater) {
        tmpl->isExplicitSpecialization = true;
        advance();
        advance();
    } else if (check(TokenKind::Less)) {
        if (!parseTemplateParamList(tmpl->params, localTypeNames, &implicitConstraint)) {
            return false;
        }
    } else {
        // [ISO/IEC 14882:2024 §13.9.3] Explicit template instantiation without angle brackets after template keyword.
        --cursor_;
        return parseExplicitInstantiation(tu, false);
    }

    auto restoreLocalTypes = [&]() {
        for (size_t i = 0; i < localTypeNames.size(); ++i) {
            popKnownTypeName();
        }
    };

    if (match(TokenKind::KwRequires)) {
        Expr* reqClause = parseLogicalOr();
        if (reqClause == nullptr) {
            restoreLocalTypes();
            return false;
        }
        appendConstraintAnd(reqClause);
    }
    tmpl->requiresClause = implicitConstraint;

    // [ISO/IEC 14882:2024 §9.12] Allow attributes between template-head and templated declaration.
    bool tmplIsWeak = false;
    bool tmplIsNoReturn = false;
    bool tmplIsNoDiscard = false;
    bool tmplIsDeprecated = false;
    {
        bool ignoredPacked = false;
        parseAttributes(ignoredPacked, nullptr, &tmplIsWeak, &tmplIsNoReturn, &tmplIsNoDiscard, &tmplIsDeprecated);
    }

    // [ISO/IEC 14882:2024 §13.7.3] Support chained template-heads for out-of-line member templates.
    while (check(TokenKind::KwTemplate)) {
        advance();
        if (check(TokenKind::Less) && peekToken(1).kind == TokenKind::Greater) {
            advance();
            advance();
        } else if (check(TokenKind::Less)) {
            if (!parseTemplateParamList(tmpl->params, localTypeNames, &implicitConstraint)) {
                restoreLocalTypes();
                return false;
            }
        } else {
            restoreLocalTypes();
            reportError(DiagnosticId::ExpectedToken, current().location, "<");
            return false;
        }
        if (match(TokenKind::KwRequires)) {
            Expr* innerReq = parseLogicalOr();
            if (innerReq == nullptr) {
                restoreLocalTypes();
                return false;
            }
            appendConstraintAnd(innerReq);
        }
        tmpl->requiresClause = implicitConstraint;
        bool ignoredPacked = false;
        parseAttributes(ignoredPacked, nullptr, &tmplIsWeak, &tmplIsNoReturn, &tmplIsNoDiscard, &tmplIsDeprecated);
    }

    // [ISO/IEC 14882:2024 §11.8.4] Friend template declaration inside a class body.
    if (match(TokenKind::KwFriend)) {
        tmpl->isFriend = true;
        if (match(TokenKind::KwStruct) || match(TokenKind::KwClass) || match(TokenKind::KwUnion)) {
            std::vector<std::string> scopes;
            std::vector<std::vector<Type>> scopeArgs;
            std::string fName;
            std::vector<Type> fArgs;
            const bool okName = parseQualifiedName(scopes, scopeArgs, fName, fArgs)
                && expect(TokenKind::Semicolon, ";");
            restoreLocalTypes();
            if (!okName) {
                return false;
            }
            tmpl->name = fName;
            tmpl->qualifiedName = qualifyName(fName);
            tu->templates.push_back(tmpl);
            return true;
        }
    }

    // Parse C++20/23 concept definition: template <...> concept Name = constraint_expr;
    if (match(TokenKind::KwConcept)) {
        if (!check(TokenKind::Identifier)) {
            restoreLocalTypes();
            reportError(DiagnosticId::ExpectedToken, current().location, "concept identifier");
            return false;
        }
        auto* cd = context_.create<ConceptDecl>();
        cd->location = startLoc;
        cd->name = advance().lexeme;
        cd->qualifiedName = qualifyName(cd->name);
        cd->params = std::move(tmpl->params);
        cd->scopeNamespaces = std::move(tmpl->scopeNamespaces);
        if (!expect(TokenKind::Equal, "=")) {
            restoreLocalTypes();
            return false;
        }
        cd->constraintExpr = parseExpression();
        restoreLocalTypes();
        if (cd->constraintExpr == nullptr || !expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        cd->isExported = parsingExport_;
        addKnownConceptName(cd->name);
        addKnownConceptName(cd->qualifiedName);
        tu->concepts.push_back(cd);
        return true;
    }

    if (tmpl->isExplicitSpecialization && check(TokenKind::KwEnum)) {
        // [ISO/IEC 14882:2024 §13.9.4] Accept explicit specialization of member enumerations.
        const SourceLocation enumLoc = advance().location;
        auto* ed = context_.create<EnumDecl>();
        ed->location = enumLoc;
        ed->isScoped = match(TokenKind::KwClass) || match(TokenKind::KwStruct);
        ed->underlyingType = Type::fromTypeKind(TypeKind::Int32);
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> scopeArgs;
        std::string eName;
        std::vector<Type> eArgs;
        if (!parseQualifiedName(scopes, scopeArgs, eName, eArgs)) {
            restoreLocalTypes();
            return false;
        }
        std::string qual;
        for (const std::string& s : scopes) {
            qual.append(s);
            qual.append("::");
        }
        qual.append(eName);
        ed->name = eName;
        ed->qualifiedName = qualifyName(qual);
        if (match(TokenKind::Colon) && !parseType(ed->underlyingType)) {
            restoreLocalTypes();
            return false;
        }
        if (match(TokenKind::Semicolon)) {
            restoreLocalTypes();
            tu->enums.push_back(ed);
            return true;
        }
        if (!expect(TokenKind::LBrace, "{")) {
            restoreLocalTypes();
            return false;
        }
        int64_t nextValue = 0;
        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            if (!check(TokenKind::Identifier)) {
                reportError(DiagnosticId::ExpectedToken, current().location, "enumerator");
                restoreLocalTypes();
                return false;
            }
            const std::string en = advance().lexeme;
            if (match(TokenKind::Equal)) {
                Expr* initExpr = parseAssignment();
                if (initExpr == nullptr) {
                    restoreLocalTypes();
                    return false;
                }
                int64_t evaluated = 0;
                if (evaluateEnumInitExpr(initExpr, ed->enumerators, evaluated)) {
                    nextValue = evaluated;
                }
            }
            ed->enumerators.emplace_back(en, nextValue++);
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!expect(TokenKind::RBrace, "}") || !expect(TokenKind::Semicolon, ";")) {
            restoreLocalTypes();
            return false;
        }
        restoreLocalTypes();
        tu->enums.push_back(ed);
        return true;
    }

    if (check(TokenKind::KwStruct) || check(TokenKind::KwClass) || check(TokenKind::KwUnion)) {
        const bool isClass = check(TokenKind::KwClass);
        const bool isUnion = check(TokenKind::KwUnion);
        StructDecl* sd = parseStructDecl(isClass, isUnion);
        restoreLocalTypes();
        if (sd == nullptr) {
            return false;
        }
        tmpl->name = sd->name;
        tmpl->qualifiedName = sd->qualifiedName;
        tmpl->isExported = parsingExport_;
        sd->isExported = parsingExport_;
        tmpl->templatedStruct = sd;
        tmpl->specializationArgs = sd->templateSpecArgs;
        if (!tmpl->specializationArgs.empty() && !tmpl->isExplicitSpecialization) {
            tmpl->isPartialSpecialization = true;
        }
        tu->templates.push_back(tmpl);
        pushKnownTypeName(tmpl->name);
        pushKnownTypeName(tmpl->qualifiedName);
        return true;
    }

    if (check(TokenKind::KwUsing)) {
        TypeAliasDecl* alias = nullptr;
        if (!parseUsingDeclOrAlias(nullptr, true, &alias, nullptr) || alias == nullptr) {
            restoreLocalTypes();
            return false;
        }
        restoreLocalTypes();
        if (!alias->name.empty()) {
            pushKnownTypeName(alias->name);
            pushKnownTypeName(alias->qualifiedName);
        }
        tmpl->name = alias->name;
        tmpl->qualifiedName = alias->qualifiedName;
        tmpl->templatedAlias = alias;
        tu->templates.push_back(tmpl);
        pushKnownTypeName(tmpl->name);
        pushKnownTypeName(tmpl->qualifiedName);
        return true;
    }

    // Check templated class template argument deduction guide at namespace scope.
    if (enclosingStructName.empty()
        && ((check(TokenKind::KwExplicit) && peekToken(1).kind == TokenKind::Identifier && peekToken(2).kind == TokenKind::LParen)
            || (check(TokenKind::Identifier) && peekToken(1).kind == TokenKind::LParen
                && isKnownTypeName(current().lexeme)))) {
        const size_t savedGuide = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        const bool isGuideExplicit = match(TokenKind::KwExplicit);
        const SourceLocation guideLoc = current().location;
        const std::string guideName = check(TokenKind::Identifier) ? advance().lexeme : "";
        std::vector<ParamDecl> guideParams;
        Type guideTarget;
        if (!guideName.empty() && match(TokenKind::LParen) && parseParamList(guideParams, false, true)
            && match(TokenKind::Arrow) && parseTypeId(guideTarget) && match(TokenKind::Semicolon)) {
            silentProbe_ = oldProbe;
            restoreLocalTypes();
            auto* dg = context_.create<DeductionGuideDecl>();
            dg->location = guideLoc;
            dg->name = guideName;
            dg->qualifiedName = qualifyName(guideName);
            dg->templateParams = std::move(tmpl->params);
            dg->params = std::move(guideParams);
            dg->targetType = std::move(guideTarget);
            dg->isExplicit = isGuideExplicit;
            dg->requiresClause = tmpl->requiresClause;
            dg->scopeNamespaces = std::move(tmpl->scopeNamespaces);
            tu->deductionGuides.push_back(dg);
            return true;
        }
        silentProbe_ = oldProbe;
        cursor_ = savedGuide;
    }

    // Parse templated function, templated constructor, or templated inline constexpr/consteval variable.
    bool isInline = false;
    bool isConstexpr = false;
    bool isConsteval = false;
    bool isStatic = false;
    bool isConstinit = false;
    bool isThreadLocal = false;
    bool isExplicitConv = false;
    Expr* explicitConvCond = nullptr;
    while (check(TokenKind::KwInline) || check(TokenKind::KwConstexpr) || check(TokenKind::KwConsteval)
        || check(TokenKind::KwStatic) || check(TokenKind::KwConstinit) || check(TokenKind::KwThreadLocal)
        || (!enclosingStructName.empty() && check(TokenKind::KwExplicit))) {
        if (match(TokenKind::KwInline)) {
            isInline = true;
        } else if (match(TokenKind::KwConstexpr)) {
            isConstexpr = true;
        } else if (match(TokenKind::KwConsteval)) {
            isConsteval = true;
        } else if (match(TokenKind::KwStatic)) {
            isStatic = true;
        } else if (match(TokenKind::KwConstinit)) {
            isConstinit = true;
        } else if (match(TokenKind::KwThreadLocal)) {
            isThreadLocal = true;
        } else {
            advance();
            isExplicitConv = true;
            if (match(TokenKind::LParen)) {
                explicitConvCond = parseExpression();
                if (explicitConvCond == nullptr || !expect(TokenKind::RParen, ")")) {
                    restoreLocalTypes();
                    return false;
                }
            }
        }
    }

    // [ISO/IEC 14882:2024 §11.4.8.3] Parse conversion operator templates inside class definitions.
    if (!enclosingStructName.empty() && check(TokenKind::Identifier) && current().lexeme == "operator") {
        const size_t savedConv = cursor_;
        const SourceLocation convLoc = current().location;
        advance(); // "operator"
        Type convTarget;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        bool parsedConvType = parseType(convTarget);
        if (parsedConvType) {
            if (check(TokenKind::Identifier) && peekToken(1).kind == TokenKind::ColonColon
                && peekToken(2).kind == TokenKind::Star) {
                advance();
                advance();
                advance();
                convTarget.base = BaseTypeKind::MemberPointer;
            }
            while (match(TokenKind::KwConst) || match(TokenKind::KwVolatile)) {
            }
            parsedConvType = check(TokenKind::LParen);
        }
        silentProbe_ = oldProbe;
        if (parsedConvType) {
            auto* conv = context_.create<FunctionDecl>();
            conv->location = convLoc;
            conv->name = "operator " + (convTarget.canonicalType.isValid() ? context_.types().formatType(convTarget.canonicalType) : convTarget.structName);
            conv->qualifiedName = qualifyName(enclosingStructName + "::" + conv->name);
            conv->returnRichType = convTarget;
            conv->returnType = convTarget.toTypeKind();
            conv->isConstexpr = isConstexpr;
            conv->isConsteval = isConsteval;
            conv->isInline = isInline;
            conv->isExplicit = isExplicitConv;
            conv->explicitCond = explicitConvCond;
            conv->isMemberMethod = true;
            conv->ownerStruct = qualifyName(enclosingStructName);
            conv->scopeNamespaces = tmpl->scopeNamespaces;
            conv->scopeNamespaces.push_back(conv->ownerStruct);
            if (!expect(TokenKind::LParen, "(") || !expect(TokenKind::RParen, ")")) {
                restoreLocalTypes();
                return false;
            }
            while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile) || check(TokenKind::KwNoexcept)
                || check(TokenKind::KwThrow) || check(TokenKind::KwOverride) || check(TokenKind::KwFinal)
                || check(TokenKind::Amp) || check(TokenKind::AmpAmp)) {
                if (match(TokenKind::KwConst)) {
                    conv->isConstMethod = true;
                } else if (match(TokenKind::KwVolatile)) {
                    conv->isVolatileMethod = true;
                } else if (check(TokenKind::KwNoexcept) || check(TokenKind::KwThrow)) {
                    if (!parseNoexceptSpecifier(conv->isNoexcept, &conv->noexceptExpr)) {
                        restoreLocalTypes();
                        return false;
                    }
                } else if (match(TokenKind::KwOverride)) {
                    conv->isOverride = true;
                    conv->isVirtual = true;
                } else if (match(TokenKind::KwFinal)) {
                    conv->isFinal = true;
                } else if (match(TokenKind::AmpAmp)) {
                    conv->refQualifier = RefQualifier::RValue;
                } else if (match(TokenKind::Amp)) {
                    conv->refQualifier = RefQualifier::LValue;
                }
            }
            if (match(TokenKind::KwRequires)) {
                const bool savedReq = inRequiresClause_;
                inRequiresClause_ = true;
                conv->requiresClause = parseLogicalOr();
                inRequiresClause_ = savedReq;
                if (conv->requiresClause == nullptr) {
                    restoreLocalTypes();
                    return false;
                }
                appendConstraintAnd(conv->requiresClause);
            }
            if (!parseFunctionBodyOrEnding(conv, true, true)) {
                restoreLocalTypes();
                return false;
            }
            restoreLocalTypes();
            conv->requiresClause = tmpl->requiresClause = implicitConstraint;
            tmpl->name = conv->name;
            tmpl->qualifiedName = conv->qualifiedName;
            tmpl->isExported = parsingExport_;
            conv->isExported = parsingExport_;
            tmpl->templatedFunction = conv;
            tu->templates.push_back(tmpl);
            return true;
        }
        cursor_ = savedConv;
    }

    if (!enclosingStructName.empty() && check(TokenKind::Identifier)
        && current().lexeme == enclosingStructName && peekToken(1).kind == TokenKind::LParen) {
        auto* ctor = context_.create<FunctionDecl>();
        ctor->location = current().location;
        ctor->name = advance().lexeme;
        ctor->qualifiedName = qualifyName(ctor->name);
        ctor->returnRichType = Type::fromTypeKind(TypeKind::Void);
        ctor->returnType = TypeKind::Void;
        ctor->isConstructor = true;
        ctor->isMemberMethod = true;
        ctor->isInline = isInline;
        ctor->isConstexpr = isConstexpr;
        ctor->isConsteval = isConsteval;
        ctor->scopeNamespaces = tmpl->scopeNamespaces;
        if (!expect(TokenKind::LParen, "(") || !parseParamList(ctor->params, false, true)) {
            restoreLocalTypes();
            return false;
        }
        if ((check(TokenKind::KwNoexcept) || check(TokenKind::KwThrow))
            && !parseNoexceptSpecifier(ctor->isNoexcept)) {
            restoreLocalTypes();
            return false;
        }
        // [ISO/IEC 14882:2024 §11.4.5] Support trailing requires-clause on member template constructors.
        if (match(TokenKind::KwRequires)) {
            const bool savedReq = inRequiresClause_;
            inRequiresClause_ = true;
            ctor->requiresClause = parseLogicalOr();
            inRequiresClause_ = savedReq;
            if (ctor->requiresClause == nullptr) {
                restoreLocalTypes();
                return false;
            }
        }
        if (match(TokenKind::Colon)) {
            while (true) {
                if (!check(TokenKind::Identifier)) {
                    restoreLocalTypes();
                    return false;
                }
                MemberInit init;
                init.memberName = advance().lexeme;
                // [ISO/IEC 14882:2024 §11.9.3] Allow qualified and template-id base-class names in mem-initializer-id.
                auto consumeTemplateArgs = [&]() -> bool {
                    if (!check(TokenKind::Less)) {
                        return true;
                    }
                    int depth = 0;
                    while (!check(TokenKind::EndOfFile)) {
                        const Token tok = advance();
                        init.memberName.append(tok.lexeme);
                        if (tok.kind == TokenKind::Less) {
                            ++depth;
                        } else if (tok.kind == TokenKind::Greater) {
                            if (--depth <= 0) {
                                return true;
                            }
                        } else if (tok.kind == TokenKind::ShiftRight) {
                            depth -= 2;
                            if (depth <= 0) {
                                return true;
                            }
                        }
                    }
                    return false;
                };
                if (!consumeTemplateArgs()) {
                    restoreLocalTypes();
                    return false;
                }
                while (match(TokenKind::ColonColon)) {
                    if (!check(TokenKind::Identifier)) {
                        restoreLocalTypes();
                        return false;
                    }
                    init.memberName.append("::");
                    init.memberName.append(advance().lexeme);
                    if (!consumeTemplateArgs()) {
                        restoreLocalTypes();
                        return false;
                    }
                }
                const bool isBraced = match(TokenKind::LBrace);
                if (!isBraced && !expect(TokenKind::LParen, "(")) {
                    restoreLocalTypes();
                    return false;
                }
                const TokenKind closeKind = isBraced ? TokenKind::RBrace : TokenKind::RParen;
                const char* closeDetail = isBraced ? "}" : ")";
                if (!check(closeKind)) {
                    while (true) {
                        Expr* arg = parseExpression();
                        if (arg == nullptr) {
                            restoreLocalTypes();
                            return false;
                        }
                        // [ISO/IEC 14882:2024 §13.7.4] Wrap pack-expanded mem-initializer argument for expandExprList.
                        if (match(TokenKind::Ellipsis)) {
                            auto* pe = context_.create<PackExpansionExpr>();
                            pe->location = arg->location;
                            pe->pattern = arg;
                            arg = pe;
                        }
                        init.args.push_back(arg);
                        if (!match(TokenKind::Comma)) {
                            break;
                        }
                    }
                }
                if (!expect(closeKind, closeDetail)) {
                    restoreLocalTypes();
                    return false;
                }
                if (match(TokenKind::Ellipsis)) {
                    init.isPackExpansion = true;
                }
                if (init.args.empty()) {
                    auto* zeroLit = context_.create<IntLiteralExpr>();
                    zeroLit->location = current().location;
                    zeroLit->value = 0;
                    init.value = zeroLit;
                } else {
                    init.value = init.args[0];
                }
                ctor->memberInits.push_back(std::move(init));
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
        }
        if (!parseFunctionBodyOrEnding(ctor, true, false)) {
            restoreLocalTypes();
            return false;
        }
        restoreLocalTypes();
        ctor->requiresClause = tmpl->requiresClause;
        tmpl->name = ctor->name;
        tmpl->qualifiedName = ctor->qualifiedName;
        tmpl->isExported = parsingExport_;
        ctor->isExported = parsingExport_;
        ctor->isWeak = ctor->isWeak || tmplIsWeak;
        ctor->isNoReturn = ctor->isNoReturn || tmplIsNoReturn;
        ctor->isNoDiscard = ctor->isNoDiscard || tmplIsNoDiscard;
        ctor->isDeprecated = ctor->isDeprecated || tmplIsDeprecated;
        tmpl->templatedFunction = ctor;
        tu->templates.push_back(tmpl);
        return true;
    }

    TranslationUnit scratch;
    if (!parseFunctionOrGlobal(
            &scratch, LinkageKind::CPlusPlus, isStatic, isInline, isConstexpr, false, isConsteval, &tmpl->specializationArgs)) {
        restoreLocalTypes();
        return false;
    }
    restoreLocalTypes();

    if (!scratch.functions.empty()) {
        FunctionDecl* fn = scratch.functions[0];
        if (TemplateDecl* abbrev = tryBuildAbbreviatedTemplate(fn)) {
            for (TemplateParam& ap : abbrev->params) {
                tmpl->params.push_back(std::move(ap));
            }
            if (abbrev->requiresClause != nullptr) {
                appendConstraintAnd(abbrev->requiresClause);
            }
        }
        if (fn->requiresClause != nullptr) {
            appendConstraintAnd(fn->requiresClause);
            fn->requiresClause = implicitConstraint;
            tmpl->requiresClause = implicitConstraint;
        } else {
            fn->requiresClause = tmpl->requiresClause = implicitConstraint;
        }
        tmpl->name = fn->name;
        tmpl->qualifiedName = fn->qualifiedName;
        tmpl->isExported = parsingExport_;
        fn->isExported = parsingExport_;
        fn->isWeak = fn->isWeak || tmplIsWeak;
        fn->isNoReturn = fn->isNoReturn || tmplIsNoReturn;
        fn->isNoDiscard = fn->isNoDiscard || tmplIsNoDiscard;
        fn->isDeprecated = fn->isDeprecated || tmplIsDeprecated;
        tmpl->templatedFunction = fn;
        tu->templates.push_back(tmpl);
        addKnownFuncTemplateName(fn->name);
        return true;
    }
    if (!scratch.globals.empty()) {
        GlobalVarDecl* gv = scratch.globals[0];
        if (isConstinit) {
            gv->isConstinit = true;
        }
        if (isThreadLocal) {
            gv->isThreadLocal = true;
        }
        tmpl->name = gv->name;
        tmpl->qualifiedName = gv->qualifiedName;
        tmpl->isExported = parsingExport_;
        gv->isExported = parsingExport_;
        tmpl->isPartialSpecialization = !tmpl->isExplicitSpecialization && !tmpl->specializationArgs.empty();
        tmpl->templatedVar = gv;
        tu->templates.push_back(tmpl);
        pushKnownTypeName(tmpl->name);
        pushKnownTypeName(tmpl->qualifiedName);
        return true;
    }
    return false;
}

bool Parser::parseExplicitInstantiation(TranslationUnit* tu, bool isExtern)
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwTemplate, "template")) {
        return false;
    }
    auto* ei = context_.create<ExplicitInstantiationDecl>();
    ei->location = startLoc;
    ei->isExtern = isExtern;
    ei->scopeNamespaces = namespaceStack_;

    if (match(TokenKind::KwStruct) || match(TokenKind::KwClass) || match(TokenKind::KwUnion)) {
        ei->isStruct = true;
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> scopeArgs;
        std::string name;
        if (!parseQualifiedName(scopes, scopeArgs, name, ei->templateArgs)) {
            return false;
        }
        std::string fullName;
        for (size_t i = 0; i < scopes.size(); ++i) {
            if (i > 0) {
                fullName.append("::");
            }
            fullName.append(scopes[i]);
        }
        if (!fullName.empty()) {
            fullName.append("::");
        }
        fullName.append(name);
        ei->name = qualifyName(fullName);
        if (!expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        tu->explicitInstantiations.push_back(ei);
        return true;
    }

    Type retType;
    if (!parseType(retType)) {
        return false;
    }
    std::vector<std::string> scopes;
    std::vector<std::vector<Type>> scopeArgs;
    std::string name;
    if (!parseQualifiedName(scopes, scopeArgs, name, ei->templateArgs)) {
        return false;
    }
    std::string fullName;
    for (size_t i = 0; i < scopes.size(); ++i) {
        if (i > 0) {
            fullName.append("::");
        }
        fullName.append(scopes[i]);
    }
    if (!fullName.empty()) {
        fullName.append("::");
    }
    fullName.append(name);
    ei->name = qualifyName(fullName);
    if (!expect(TokenKind::LParen, "(")) {
        return false;
    }
    std::vector<ParamDecl> params;
    if (!parseParamList(params, false, true)) {
        return false;
    }
    for (const ParamDecl& p : params) {
        ei->funcParamTypes.push_back(p.richType);
    }
    while (match(TokenKind::KwConst) || match(TokenKind::KwVolatile)) {
    }
    if (check(TokenKind::KwNoexcept) || check(TokenKind::KwThrow)) {
        bool ignored = false;
        if (!parseNoexceptSpecifier(ignored)) {
            return false;
        }
    }
    if (!expect(TokenKind::Semicolon, ";")) {
        return false;
    }
    tu->explicitInstantiations.push_back(ei);
    return true;
}

StructDecl* Parser::parseStructDecl(bool isClass, bool isUnion, bool expectTrailingSemicolon)
{
    const SourceLocation startLoc = current().location;
    advance(); // struct, class, or union

    auto* sd = context_.create<StructDecl>();
    sd->location = startLoc;
    sd->isClass = isClass;
    sd->isUnion = isUnion;

    bool isPacked = false;
    bool isNoDiscard = false;
    bool isDeprecated = false;
    parseAttributes(isPacked, nullptr, nullptr, nullptr, &isNoDiscard, &isDeprecated);
    uint64_t alignBytes = 0;
    Expr* alignExpr = nullptr;
    std::vector<Type> alignTypes;
    if (check(TokenKind::KwAlignas) && !parseAlignas(alignBytes, &alignExpr, &alignTypes)) {
        return nullptr;
    }
    parseAttributes(isPacked, nullptr, nullptr, nullptr, &isNoDiscard, &isDeprecated);
    sd->isPacked = isPacked;
    sd->isNoDiscard = isNoDiscard;
    sd->isDeprecated = isDeprecated;
    sd->alignAsBytes = alignBytes;
    sd->alignAsExpr = alignExpr;
    sd->alignAsTypes = std::move(alignTypes);

    const bool hasLeadingColons = match(TokenKind::ColonColon);
    std::string qualPrefix;
    while (check(TokenKind::Identifier) && peekToken(1).kind == TokenKind::ColonColon) {
        qualPrefix.append(advance().lexeme);
        qualPrefix.append("::");
        advance(); // '::'
    }
    if (check(TokenKind::Identifier)) {
        sd->name = advance().lexeme;
    } else if (!hasLeadingColons && qualPrefix.empty() && check(TokenKind::LBrace)) {
        sd->name = "__anon_record_" + std::to_string(anonRecordCounter_++);
    } else {
        reportError(DiagnosticId::ExpectedToken, current().location, isUnion ? "union name" : (isClass ? "class name" : "struct name"));
        return nullptr;
    }

    // Handle template specialization syntax: struct is_same<T, T> { ... } or struct conditional<false, T, F> { ... }.
    auto parseSpecArgList = [&](std::vector<Type>& outArgs) -> bool {
        while (!check(TokenKind::Greater) && !check(TokenKind::EndOfFile)) {
            Type argType;
            if (check(TokenKind::KwTrue) || check(TokenKind::KwFalse) || check(TokenKind::IntLiteral)) {
                const Token tok = advance();
                argType.base = BaseTypeKind::TemplateParam;
                argType.structName = (tok.kind == TokenKind::KwTrue)
                    ? "true"
                    : (tok.kind == TokenKind::KwFalse ? "false" : std::to_string(tok.intValue));
            } else if (!parseTypeId(argType)) {
                return false;
            }
            if (match(TokenKind::Ellipsis)) {
                argType.isPackExpansion = true;
            }
            outArgs.push_back(std::move(argType));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        return expectTemplateGreater();
    };
    if (match(TokenKind::Less) && !parseSpecArgList(sd->templateSpecArgs)) {
        return nullptr;
    }
    // [ISO/IEC 14882:2024 §13.7.3] Support out-of-line nested class definitions like Outer<T>::Inner.
    while (match(TokenKind::ColonColon)) {
        qualPrefix.append(sd->name);
        qualPrefix.append("::");
        sd->templateSpecArgs.clear();
        if (!check(TokenKind::Identifier)) {
            reportError(DiagnosticId::ExpectedToken, current().location, "nested class name");
            return nullptr;
        }
        sd->name = advance().lexeme;
        if (match(TokenKind::Less) && !parseSpecArgList(sd->templateSpecArgs)) {
            return nullptr;
        }
    }

    parseAttributes(isPacked);
    sd->isPacked = sd->isPacked || isPacked;
    if (check(TokenKind::KwAlignas)) {
        if (!parseAlignas(sd->alignAsBytes, &sd->alignAsExpr, &sd->alignAsTypes)) {
            return nullptr;
        }
    }
    if (match(TokenKind::KwFinal)) {
        sd->isFinal = true;
    }

    const std::string baseName = sd->name;
    sd->qualifiedName = (hasLeadingColons || !qualPrefix.empty()) ? (qualPrefix + baseName) : qualifyName(baseName);
    pushKnownTypeName(baseName);
    pushKnownTypeName(sd->qualifiedName);

    if (match(TokenKind::Semicolon)) {
        sd->isForwardDecl = true;
        return sd;
    }

    if (match(TokenKind::Colon)) {
        while (true) {
            BaseClassSpec baseSpec;
            baseSpec.access = isClass ? AccessSpecifier::Private : AccessSpecifier::Public;
            while (check(TokenKind::KwPublic) || check(TokenKind::KwProtected)
                || check(TokenKind::KwPrivate) || check(TokenKind::KwVirtual)) {
                if (match(TokenKind::KwPublic)) {
                    baseSpec.access = AccessSpecifier::Public;
                } else if (match(TokenKind::KwProtected)) {
                    baseSpec.access = AccessSpecifier::Protected;
                } else if (match(TokenKind::KwPrivate)) {
                    baseSpec.access = AccessSpecifier::Private;
                } else if (match(TokenKind::KwVirtual)) {
                    baseSpec.isVirtual = true;
                }
            }
            Type baseType;
            if (!parseType(baseType)) {
                return nullptr;
            }
            baseSpec.baseName = baseType.structName;
            baseSpec.baseType = std::move(baseType);
            if (match(TokenKind::Ellipsis)) {
                baseSpec.isPackExpansion = true;
            }
            sd->bases.push_back(std::move(baseSpec));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!sd->bases.empty()) {
            sd->baseStructName = sd->bases[0].baseName;
        }
    }

    if (!expect(TokenKind::LBrace, "{")) {
        return nullptr;
    }

    // [ISO/IEC 14882:2024 §11.4.1] Pre-register nested type names for complete-class visibility.
    std::vector<std::string> forwardNestedTypes;
    struct ScopedNestedTypes {
        std::vector<std::string>& names;
        std::unordered_map<std::string, uint32_t>& counts;
        const std::vector<std::string>& added;
        ~ScopedNestedTypes()
        {
            for (size_t i = 0; i < added.size(); ++i) {
                if (names.empty()) {
                    break;
                }
                const std::string back = std::move(names.back());
                names.pop_back();
                if (const auto it = counts.find(back); it != counts.end()) {
                    if (it->second <= 1u) {
                        counts.erase(back);
                    } else {
                        --it->second;
                    }
                }
            }
        }
    } nestedTypeGuard { knownTypeNames_, knownTypeNameCounts_, forwardNestedTypes };
    {
        int braceDepth = 0;
        size_t scan = cursor_;
        while (scan < tokens_.size()) {
            const TokenKind tk = tokens_[scan].kind;
            if (tk == TokenKind::LBrace) {
                ++braceDepth;
                ++scan;
                continue;
            }
            if (tk == TokenKind::RBrace) {
                if (braceDepth == 0) {
                    break;
                }
                --braceDepth;
                ++scan;
                continue;
            }
            if (braceDepth == 0
                && (tk == TokenKind::KwStruct || tk == TokenKind::KwClass || tk == TokenKind::KwUnion
                    || tk == TokenKind::KwEnum)) {
                size_t nameIdx = scan + 1;
                while (nameIdx < tokens_.size()) {
                    const TokenKind nk = tokens_[nameIdx].kind;
                    if (nk == TokenKind::KwAlignas) {
                        ++nameIdx;
                        if (nameIdx < tokens_.size() && tokens_[nameIdx].kind == TokenKind::LParen) {
                            int pd = 1;
                            ++nameIdx;
                            while (nameIdx < tokens_.size() && pd > 0) {
                                if (tokens_[nameIdx].kind == TokenKind::LParen) {
                                    ++pd;
                                } else if (tokens_[nameIdx].kind == TokenKind::RParen) {
                                    --pd;
                                }
                                ++nameIdx;
                            }
                            continue;
                        }
                    } else if (nk == TokenKind::KwAttribute) {
                        ++nameIdx;
                        if (nameIdx < tokens_.size() && tokens_[nameIdx].kind == TokenKind::LParen) {
                            int pd = 1;
                            ++nameIdx;
                            while (nameIdx < tokens_.size() && pd > 0) {
                                if (tokens_[nameIdx].kind == TokenKind::LParen) {
                                    ++pd;
                                } else if (tokens_[nameIdx].kind == TokenKind::RParen) {
                                    --pd;
                                }
                                ++nameIdx;
                            }
                            continue;
                        }
                    } else if (tk == TokenKind::KwEnum && (nk == TokenKind::KwClass || nk == TokenKind::KwStruct)) {
                        ++nameIdx;
                        continue;
                    }
                    break;
                }
                if (nameIdx < tokens_.size() && tokens_[nameIdx].kind == TokenKind::Identifier) {
                    const std::string& tname = tokens_[nameIdx].lexeme;
                    if (std::find(forwardNestedTypes.begin(), forwardNestedTypes.end(), tname) == forwardNestedTypes.end()) {
                        forwardNestedTypes.push_back(tname);
                        pushKnownTypeName(tname);
                    }
                }
            } else if (braceDepth == 0 && tk == TokenKind::KwUsing
                && scan + 2 < tokens_.size()
                && tokens_[scan + 1].kind == TokenKind::Identifier
                && tokens_[scan + 2].kind == TokenKind::Equal) {
                const std::string& tname = tokens_[scan + 1].lexeme;
                if (std::find(forwardNestedTypes.begin(), forwardNestedTypes.end(), tname) == forwardNestedTypes.end()) {
                    forwardNestedTypes.push_back(tname);
                    pushKnownTypeName(tname);
                }
            }
            ++scan;
        }
    }

    AccessSpecifier currentAccess = isClass ? AccessSpecifier::Private : AccessSpecifier::Public;

    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        if (match(TokenKind::Semicolon)) {
            continue;
        }
        if (check(TokenKind::KwPublic) || check(TokenKind::KwProtected) || check(TokenKind::KwPrivate)) {
            if (match(TokenKind::KwPublic)) {
                currentAccess = AccessSpecifier::Public;
            } else if (match(TokenKind::KwProtected)) {
                currentAccess = AccessSpecifier::Protected;
            } else if (match(TokenKind::KwPrivate)) {
                currentAccess = AccessSpecifier::Private;
            }
            if (!expect(TokenKind::Colon, ":")) {
                return nullptr;
            }
            continue;
        }
        if (check(TokenKind::KwStaticAssert)) {
            StaticAssertDecl* sa = parseStaticAssert();
            if (sa == nullptr) {
                return nullptr;
            }
            sd->staticAsserts.push_back(sa);
            continue;
        }
        bool ignoredMemberPacked = false;
        bool memberNoUnique = false;
        bool isMemberNoReturn = false;
        bool isMemberNoDiscard = false;
        bool isMemberDeprecated = false;
        bool isMemberWeak = false;
        parseAttributes(ignoredMemberPacked, &memberNoUnique, &isMemberWeak, &isMemberNoReturn, &isMemberNoDiscard, &isMemberDeprecated);
        if (match(TokenKind::Semicolon)) {
            continue;
        }

        // Nested struct, class, or union declaration: struct promise_type { ... }; or anonymous union { ... };.
        if (check(TokenKind::KwStruct) || check(TokenKind::KwClass) || check(TokenKind::KwUnion)) {
            const bool nestedIsClass = check(TokenKind::KwClass);
            const bool nestedIsUnion = check(TokenKind::KwUnion);
            const size_t saved = cursor_;
            advance();
            bool dummyPacked = false;
            parseAttributes(dummyPacked);
            uint64_t dummyAlign = 0;
            if (check(TokenKind::KwAlignas) && !parseAlignas(dummyAlign)) {
                return nullptr;
            }
            if (check(TokenKind::LBrace)
                || (check(TokenKind::Identifier)
                    && (peekToken(1).kind == TokenKind::LBrace || peekToken(1).kind == TokenKind::Semicolon
                        || peekToken(1).kind == TokenKind::Colon || peekToken(1).kind == TokenKind::KwFinal
                        || peekToken(1).kind == TokenKind::KwAlignas))) {
                cursor_ = saved;
                namespaceStack_.push_back(baseName);
                StructDecl* nested = parseStructDecl(nestedIsClass, nestedIsUnion, false);
                namespaceStack_.pop_back();
                if (nested == nullptr) {
                    return nullptr;
                }
                nested->isExported = parsingExport_;
                pendingStructs_.push_back(nested);
                // [ISO/IEC 14882:2024 §11.5.2] Anonymous/inline union or struct contributes a field.
                if (check(TokenKind::Identifier)) {
                    StructField namedInline;
                    namedInline.name = advance().lexeme;
                    namedInline.type.base = BaseTypeKind::Struct;
                    namedInline.type.structName = nested->qualifiedName;
                    namedInline.type.canonicalType = context_.types().getRecordType(nested->qualifiedName);
                    namedInline.access = currentAccess;
                    while (match(TokenKind::LBracket)) {
                        if (check(TokenKind::IntLiteral)) {
                            namedInline.type.arrayLength = static_cast<uint64_t>(advance().intValue);
                        }
                        if (!expect(TokenKind::RBracket, "]")) {
                            return nullptr;
                        }
                    }
                    if (!expect(TokenKind::Semicolon, ";")) {
                        return nullptr;
                    }
                    sd->fields.push_back(std::move(namedInline));
                } else {
                    if (!nested->isForwardDecl && !expect(TokenKind::Semicolon, ";")) {
                        return nullptr;
                    }
                    if (nested->name.starts_with("__anon_record_")) {
                        StructField anonField;
                        anonField.type.base = BaseTypeKind::Struct;
                        anonField.type.structName = nested->qualifiedName;
                        anonField.type.canonicalType = context_.types().getRecordType(nested->qualifiedName);
                        anonField.access = currentAccess;
                        sd->fields.push_back(std::move(anonField));
                    }
                }
                continue;
            }
            cursor_ = saved;
        }

        if (check(TokenKind::KwEnum)) {
            namespaceStack_.push_back(baseName);
            EnumDecl* nestedEd = parseEnumDecl();
            namespaceStack_.pop_back();
            if (nestedEd == nullptr) {
                return nullptr;
            }
            pendingEnums_.push_back(nestedEd);
            continue;
        }

        if (check(TokenKind::KwTypedef)) {
            if (parseTypedefDecl() == nullptr) {
                return nullptr;
            }
            continue;
        }

        if (check(TokenKind::KwTemplate)) {
            TranslationUnit scratchTu;
            if (!parseTemplateDecl(&scratchTu, baseName)) {
                return nullptr;
            }
            for (TemplateDecl* td : scratchTu.templates) {
                if (td->isFriend) {
                    sd->friendDecls.push_back(td->name);
                    if (td->templatedFunction != nullptr && !td->templatedFunction->isDeclarationOnly) {
                        td->templatedFunction->ownerStruct.clear();
                        td->templatedFunction->isMemberMethod = false;
                        td->templatedFunction->qualifiedName = qualifyName(td->templatedFunction->name);
                        td->qualifiedName = td->templatedFunction->qualifiedName;
                        pendingTemplates_.push_back(td);
                    }
                    continue;
                }
                // [ISO/IEC 14882:2024 §13.9.4] Scope member templates of explicit/partial specializations separately from the primary template.
                const std::string memberOwnerKey = sd->templateSpecArgs.empty()
                    ? sd->qualifiedName
                    : (sd->qualifiedName + "<__spec_" + std::to_string(sd->location.offset) + ">");
                td->scopeNamespaces.push_back(memberOwnerKey);
                if (td->templatedFunction != nullptr) {
                    td->templatedFunction->ownerStruct = memberOwnerKey;
                    td->templatedFunction->qualifiedName = td->templatedFunction->isConstructor
                        ? (memberOwnerKey + "::__ctor")
                        : (memberOwnerKey + "::" + td->templatedFunction->name);
                    td->qualifiedName = td->templatedFunction->qualifiedName;
                    td->templatedFunction->isMemberMethod = !td->templatedFunction->isStatic;
                    if (!td->templatedFunction->params.empty() && td->templatedFunction->params[0].isExplicitObject) {
                        td->templatedFunction->isMemberMethod = true;
                    }
                } else {
                    td->qualifiedName = memberOwnerKey + "::" + td->name;
                    if (td->templatedStruct != nullptr) {
                        td->templatedStruct->qualifiedName = td->qualifiedName;
                    }
                    if (td->templatedAlias != nullptr) {
                        td->templatedAlias->qualifiedName = td->qualifiedName;
                    }
                }
                pendingTemplates_.push_back(td);
            }
            continue;
        }

        if (check(TokenKind::KwUsing)) {
            TypeAliasDecl* memberAlias = nullptr;
            UsingDecl* memberUsing = nullptr;
            if (!parseUsingDeclOrAlias(nullptr, true, &memberAlias, &memberUsing)) {
                return nullptr;
            }
            if (memberAlias != nullptr) {
                // Represent `using type = T;` inside traits by attaching a synthetic static entry.
                auto* aliasHolder = context_.create<VarDeclStmt>();
                aliasHolder->location = memberAlias->location;
                aliasHolder->name = "__type_alias__:" + memberAlias->name;
                aliasHolder->richType = memberAlias->targetType;
                aliasHolder->type = memberAlias->targetType.toTypeKind();
                aliasHolder->isStatic = true;
                sd->staticConstants.push_back(aliasHolder);
            }
            if (memberUsing != nullptr) {
                memberUsing->access = currentAccess;
                sd->memberUsings.push_back(memberUsing);
            }
            continue;
        }

        bool isFriend = false;
        bool isStatic = false;
        bool isConstexpr = false;
        bool isConsteval = false;
        bool isConstinit = false;
        bool isThreadLocal = false;
        bool isInline = false;
        bool isVirtual = false;
        bool isMutable = false;
        bool isExplicit = false;
        Expr* explicitCond = nullptr;
        uint64_t memberAlign = 0;

        // Parse leading C++11/23 attributes before member specifiers (e.g. [[nodiscard]] constexpr bool empty()).
        parseAttributes(ignoredMemberPacked, &memberNoUnique, &isMemberWeak, &isMemberNoReturn, &isMemberNoDiscard, &isMemberDeprecated);
        while (check(TokenKind::KwFriend) || check(TokenKind::KwStatic) || check(TokenKind::KwConstexpr)
            || check(TokenKind::KwConsteval) || check(TokenKind::KwConstinit) || check(TokenKind::KwThreadLocal)
            || check(TokenKind::KwInline) || check(TokenKind::KwVirtual)
            || check(TokenKind::KwMutable) || check(TokenKind::KwExplicit) || check(TokenKind::KwAlignas)) {
            if (match(TokenKind::KwFriend)) {
                isFriend = true;
            } else if (match(TokenKind::KwStatic)) {
                isStatic = true;
            } else if (match(TokenKind::KwConstexpr)) {
                isConstexpr = true;
            } else if (match(TokenKind::KwConsteval)) {
                isConsteval = true;
            } else if (match(TokenKind::KwConstinit)) {
                isConstinit = true;
            } else if (match(TokenKind::KwThreadLocal)) {
                isThreadLocal = true;
            } else if (match(TokenKind::KwInline)) {
                isInline = true;
            } else if (match(TokenKind::KwVirtual)) {
                isVirtual = true;
            } else if (match(TokenKind::KwMutable)) {
                isMutable = true;
            } else if (check(TokenKind::KwAlignas)) {
                if (!parseAlignas(memberAlign)) {
                    return nullptr;
                }
            } else if (match(TokenKind::KwExplicit)) {
                isExplicit = true;
                if (match(TokenKind::LParen)) {
                    explicitCond = parseExpression();
                    if (explicitCond == nullptr || !expect(TokenKind::RParen, ")")) {
                        return nullptr;
                    }
                }
            }
            parseAttributes(ignoredMemberPacked, &memberNoUnique, &isMemberWeak, &isMemberNoReturn, &isMemberNoDiscard, &isMemberDeprecated);
        }

        // [ISO/IEC 14882:2024 §11.5.2] Allow static anonymous union member declarations.
        if (isStatic && check(TokenKind::KwUnion) && peekToken(1).kind == TokenKind::LBrace) {
            namespaceStack_.push_back(baseName);
            StructDecl* nested = parseStructDecl(false, true, true);
            namespaceStack_.pop_back();
            if (nested == nullptr) {
                return nullptr;
            }
            pendingStructs_.push_back(nested);
            StructField anonField;
            anonField.type.base = BaseTypeKind::Struct;
            anonField.type.structName = nested->qualifiedName;
            anonField.type.canonicalType = context_.types().getRecordType(nested->qualifiedName);
            anonField.access = currentAccess;
            sd->fields.push_back(std::move(anonField));
            continue;
        }

        // [ISO/IEC 14882:2024 §11.8.4] Friend type or template declaration inside a class.
        if (isFriend) {
            if (match(TokenKind::KwClass) || match(TokenKind::KwStruct) || match(TokenKind::KwUnion)) {
                std::vector<std::string> scopes;
                std::vector<std::vector<Type>> scopeArgs;
                std::string fName;
                std::vector<Type> fArgs;
                if (!parseQualifiedName(scopes, scopeArgs, fName, fArgs)
                    || !expect(TokenKind::Semicolon, ";")) {
                    return nullptr;
                }
                sd->friendDecls.push_back(std::move(fName));
                continue;
            }
            if (check(TokenKind::Identifier) && peekToken(1).kind == TokenKind::Semicolon) {
                sd->friendDecls.push_back(advance().lexeme);
                advance();
                continue;
            }
            if (check(TokenKind::KwTemplate)) {
                TranslationUnit scratchTu;
                if (!parseTemplateDecl(&scratchTu, baseName)) {
                    return nullptr;
                }
                for (TemplateDecl* td : scratchTu.templates) {
                    if (td != nullptr) {
                        sd->friendDecls.push_back(td->name);
                    }
                }
                continue;
            }
        }

        // Conversion operator: [explicit[(expr)]] [constexpr] operator Type() [cv] [&/&&] [noexcept] ...
        if (check(TokenKind::Identifier) && current().lexeme == "operator") {
            const size_t savedConv = cursor_;
            const SourceLocation convLoc = current().location;
            advance(); // "operator"
            Type convTarget;
            const bool oldProbe = silentProbe_;
            silentProbe_ = true;
            bool parsedConvType = parseType(convTarget);
            if (parsedConvType) {
                if (check(TokenKind::Identifier) && peekToken(1).kind == TokenKind::ColonColon
                    && peekToken(2).kind == TokenKind::Star) {
                    advance();
                    advance();
                    advance();
                    convTarget.base = BaseTypeKind::MemberPointer;
                }
                while (match(TokenKind::KwConst) || match(TokenKind::KwVolatile)) {
                }
                parsedConvType = check(TokenKind::LParen);
            }
            silentProbe_ = oldProbe;
            if (parsedConvType) {
                auto* conv = context_.create<FunctionDecl>();
                conv->location = convLoc;
                conv->name = "operator " + (convTarget.canonicalType.isValid() ? context_.types().formatType(convTarget.canonicalType) : convTarget.structName);
                conv->qualifiedName = sd->qualifiedName + "::" + conv->name;
                conv->returnRichType = convTarget;
                conv->returnType = convTarget.toTypeKind();
                conv->isConstexpr = isConstexpr;
                conv->isConsteval = isConsteval;
                conv->isInline = isInline;
                conv->isExplicit = isExplicit;
                conv->explicitCond = explicitCond;
                conv->isMemberMethod = true;
                conv->ownerStruct = sd->qualifiedName;
                conv->access = currentAccess;
                conv->scopeNamespaces = namespaceStack_;
                conv->scopeNamespaces.push_back(sd->qualifiedName);
                if (!expect(TokenKind::LParen, "(") || !expect(TokenKind::RParen, ")")) {
                    return nullptr;
                }
                while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile) || check(TokenKind::KwNoexcept)
                    || check(TokenKind::KwThrow) || check(TokenKind::KwOverride) || check(TokenKind::KwFinal)
                    || check(TokenKind::Amp) || check(TokenKind::AmpAmp)) {
                    if (match(TokenKind::KwConst)) {
                        conv->isConstMethod = true;
                    } else if (match(TokenKind::KwVolatile)) {
                        conv->isVolatileMethod = true;
                    } else if (check(TokenKind::KwNoexcept) || check(TokenKind::KwThrow)) {
                        if (!parseNoexceptSpecifier(conv->isNoexcept, &conv->noexceptExpr)) {
                            return nullptr;
                        }
                    } else if (match(TokenKind::KwOverride)) {
                        conv->isOverride = true;
                        conv->isVirtual = true;
                    } else if (match(TokenKind::KwFinal)) {
                        conv->isFinal = true;
                    } else if (match(TokenKind::AmpAmp)) {
                        conv->refQualifier = RefQualifier::RValue;
                    } else if (match(TokenKind::Amp)) {
                        conv->refQualifier = RefQualifier::LValue;
                    }
                }
                if (match(TokenKind::KwRequires)) {
                    const bool savedReq = inRequiresClause_;
                    inRequiresClause_ = true;
                    conv->requiresClause = parseLogicalOr();
                    inRequiresClause_ = savedReq;
                    if (conv->requiresClause == nullptr) {
                        return nullptr;
                    }
                }
                if (!parseFunctionBodyOrEnding(conv, true, true)) {
                    return nullptr;
                }
                if (!conv->isDeclarationOnly && conv->body != nullptr) {
                    // [ISO/IEC 14882:2024 §11.4.2/2] Functions defined in a class definition are implicitly inline.
                    conv->isInline = true;
                }
                sd->methods.push_back(conv);
                continue;
            }
            cursor_ = savedConv;
        }

        // Destructor: [virtual] ~ClassName() [noexcept] [override] [final] [{ ... } | = default; | = 0;]
        if (match(TokenKind::Tilde)) {
            if (!check(TokenKind::Identifier) || current().lexeme != baseName) {
                reportError(DiagnosticId::ExpectedToken, current().location, "~" + baseName);
                return nullptr;
            }
            auto* dtor = context_.create<FunctionDecl>();
            dtor->location = startLoc;
            dtor->name = "~" + advance().lexeme;
            dtor->qualifiedName = sd->qualifiedName + "::" + dtor->name;
            dtor->returnRichType = Type::fromTypeKind(TypeKind::Void);
            dtor->returnType = TypeKind::Void;
            dtor->isDestructor = true;
            dtor->isMemberMethod = true;
            dtor->isVirtual = isVirtual;
            dtor->isInline = isInline;
            dtor->isConstexpr = isConstexpr;
            dtor->ownerStruct = sd->qualifiedName;
            dtor->access = currentAccess;
            dtor->scopeNamespaces = namespaceStack_;
            dtor->scopeNamespaces.push_back(sd->qualifiedName);
            if (!expect(TokenKind::LParen, "(") || !expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            while (check(TokenKind::KwNoexcept) || check(TokenKind::KwThrow)
                || check(TokenKind::KwOverride) || check(TokenKind::KwFinal)) {
                if (check(TokenKind::KwNoexcept) || check(TokenKind::KwThrow)) {
                    if (!parseNoexceptSpecifier(dtor->isNoexcept, &dtor->noexceptExpr)) {
                        return nullptr;
                    }
                } else if (match(TokenKind::KwOverride)) {
                    dtor->isOverride = true;
                    dtor->isVirtual = true;
                } else if (match(TokenKind::KwFinal)) {
                    dtor->isFinal = true;
                }
            }
            if (match(TokenKind::KwRequires)) {
                // [ISO/IEC 14882:2024 §11.4.4/6] Parse trailing requires clause on destructor.
                const bool savedReq = inRequiresClause_;
                inRequiresClause_ = true;
                dtor->requiresClause = parseLogicalOr();
                inRequiresClause_ = savedReq;
                if (dtor->requiresClause == nullptr) {
                    return nullptr;
                }
            }
            if (!parseFunctionBodyOrEnding(dtor, true, true)) {
                return nullptr;
            }
            sd->destructor = dtor;
            if (!dtor->isDeclarationOnly && dtor->body != nullptr) {
                dtor->isInline = true;
            }
            sd->methods.push_back(dtor);
            continue;
        }

        // Constructor: [explicit[(cond)]] [constexpr] StructName(...) [: member_(arg)] [{ ... } | = default;]
        if (check(TokenKind::Identifier) && current().lexeme == baseName && peekToken(1).kind == TokenKind::LParen) {
            auto* ctor = context_.create<FunctionDecl>();
            ctor->location = current().location;
            ctor->name = advance().lexeme;
            ctor->qualifiedName = sd->qualifiedName + "::" + ctor->name;
            ctor->returnRichType = Type::fromTypeKind(TypeKind::Void);
            ctor->returnType = TypeKind::Void;
            ctor->isConstructor = true;
            ctor->isConstexpr = isConstexpr;
            ctor->isConsteval = isConsteval;
            ctor->isInline = isInline;
            ctor->isExplicit = isExplicit;
            ctor->explicitCond = explicitCond;
            ctor->isMemberMethod = true;
            ctor->ownerStruct = sd->qualifiedName;
            ctor->access = currentAccess;
            ctor->scopeNamespaces = namespaceStack_;
            ctor->scopeNamespaces.push_back(sd->qualifiedName);
            if (!expect(TokenKind::LParen, "(") || !parseParamList(ctor->params, false)) {
                return nullptr;
            }
            if ((check(TokenKind::KwNoexcept) || check(TokenKind::KwThrow))
                && !parseNoexceptSpecifier(ctor->isNoexcept, &ctor->noexceptExpr)) {
                return nullptr;
            }
            // [ISO/IEC 14882:2024 §11.4.5] Support trailing requires-clause on constructors.
            if (match(TokenKind::KwRequires)) {
                const bool savedReq = inRequiresClause_;
                inRequiresClause_ = true;
                ctor->requiresClause = parseLogicalOr();
                inRequiresClause_ = savedReq;
                if (ctor->requiresClause == nullptr) {
                    return nullptr;
                }
            }
            const bool isCtorTry = match(TokenKind::KwTry);
            if (match(TokenKind::Colon)) {
                while (true) {
                    if (!check(TokenKind::Identifier)) {
                        return nullptr;
                    }
                    MemberInit init;
                    init.memberName = advance().lexeme;
                    // [ISO/IEC 14882:2024 §11.9.3] Allow qualified and template-id base-class names in mem-initializer-id.
                    auto consumeTemplateArgs = [&]() -> bool {
                        if (!check(TokenKind::Less)) {
                            return true;
                        }
                        int depth = 0;
                        while (!check(TokenKind::EndOfFile)) {
                            const Token tok = advance();
                            init.memberName.append(tok.lexeme);
                            if (tok.kind == TokenKind::Less) {
                                ++depth;
                            } else if (tok.kind == TokenKind::Greater) {
                                if (--depth <= 0) {
                                    return true;
                                }
                            } else if (tok.kind == TokenKind::ShiftRight) {
                                depth -= 2;
                                if (depth <= 0) {
                                    return true;
                                }
                            }
                        }
                        return false;
                    };
                    if (!consumeTemplateArgs()) {
                        return nullptr;
                    }
                    while (match(TokenKind::ColonColon)) {
                        if (!check(TokenKind::Identifier)) {
                            return nullptr;
                        }
                        init.memberName.append("::");
                        init.memberName.append(advance().lexeme);
                        if (!consumeTemplateArgs()) {
                            return nullptr;
                        }
                    }
                    const bool isBraced = match(TokenKind::LBrace);
                    if (!isBraced && !expect(TokenKind::LParen, "(")) {
                        return nullptr;
                    }
                    const TokenKind closeKind = isBraced ? TokenKind::RBrace : TokenKind::RParen;
                    const char* closeDetail = isBraced ? "}" : ")";
                    if (!check(closeKind)) {
                        while (true) {
                            Expr* arg = parseExpression();
                            if (arg == nullptr) {
                                return nullptr;
                            }
                            // [ISO/IEC 14882:2024 §13.7.4] Wrap pack-expanded mem-initializer argument for expandExprList.
                            if (match(TokenKind::Ellipsis)) {
                                auto* pe = context_.create<PackExpansionExpr>();
                                pe->location = arg->location;
                                pe->pattern = arg;
                                arg = pe;
                            }
                            init.args.push_back(arg);
                            if (!match(TokenKind::Comma)) {
                                break;
                            }
                        }
                    }
                    if (!expect(closeKind, closeDetail)) {
                        return nullptr;
                    }
                    if (match(TokenKind::Ellipsis)) {
                        init.isPackExpansion = true;
                    }
                    if (init.args.empty()) {
                        auto* zeroLit = context_.create<IntLiteralExpr>();
                        zeroLit->location = current().location;
                        zeroLit->value = 0;
                        init.value = zeroLit;
                    } else {
                        init.value = init.args[0];
                    }
                    ctor->memberInits.push_back(std::move(init));
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
            }
            if (!parseFunctionBodyOrEnding(ctor, true, false)) {
                return nullptr;
            }
            if (isCtorTry) {
                ctor->isFunctionTryBlock = true;
                if (!parseCatchClauses(ctor->functionTryCatches)) {
                    return nullptr;
                }
            }
            if (!ctor->isDeclarationOnly && ctor->body != nullptr) {
                ctor->isInline = true;
            }
            sd->methods.push_back(ctor);
            continue;
        }

        const SourceLocation memberLoc = current().location;
        Type memberType;
        if (!parseType(memberType)) {
            return nullptr;
        }
        parseAttributes(ignoredMemberPacked, &memberNoUnique);

        // Unnamed bit-field: Type : width ;
        if (match(TokenKind::Colon)) {
            Expr* bw = parseTernary();
            if (bw == nullptr || !expect(TokenKind::Semicolon, ";")) {
                return nullptr;
            }
            StructField bf;
            bf.type = memberType;
            bf.bitfieldWidth = bw;
            bf.alignAsBytes = memberAlign;
            bf.access = currentAccess;
            sd->fields.push_back(std::move(bf));
            continue;
        }

        std::string memberName;
        std::vector<DeclaratorChunk> chunks;
        if (check(TokenKind::Identifier) && current().lexeme == "operator") {
            if (!parseOperatorName(memberName)) {
                return nullptr;
            }
            if (match(TokenKind::LParen)) {
                DeclaratorChunk fnChunk;
                fnChunk.kind = DeclaratorChunkKind::Function;
                if (!parseParamList(fnChunk.params, !isStatic, true, &fnChunk.isVariadic)) {
                    return nullptr;
                }
                while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile) || check(TokenKind::KwNoexcept)
                    || check(TokenKind::KwThrow) || check(TokenKind::Amp) || check(TokenKind::AmpAmp)) {
                    if (match(TokenKind::KwConst)) {
                        fnChunk.quals.isConst = true;
                    } else if (match(TokenKind::KwVolatile)) {
                        fnChunk.quals.isVolatile = true;
                    } else if (check(TokenKind::KwNoexcept) || check(TokenKind::KwThrow)) {
                        if (!parseNoexceptSpecifier(fnChunk.isNoexcept, &fnChunk.noexceptExpr)) {
                            return nullptr;
                        }
                    } else if (match(TokenKind::AmpAmp)) {
                        fnChunk.refQual = RefQualifier::RValue;
                    } else if (match(TokenKind::Amp)) {
                        fnChunk.refQual = RefQualifier::LValue;
                    }
                }
                if (match(TokenKind::Arrow)) {
                    fnChunk.hasTrailingReturn = true;
                    if (!parseTypeId(fnChunk.trailingReturn)) {
                        return nullptr;
                    }
                }
                chunks.push_back(std::move(fnChunk));
            }
        } else {
            if (!parseDeclarator(memberName, chunks, true, false, true)) {
                return nullptr;
            }
        }

        if (!chunks.empty() && chunks.back().kind == DeclaratorChunkKind::Function) {
            DeclaratorChunk fnChunk = std::move(chunks.back());
            chunks.pop_back();
            Type retType = memberType;
            if (fnChunk.hasTrailingReturn) {
                retType = fnChunk.trailingReturn;
            } else if (!chunks.empty()) {
                applyDeclaratorChunks(retType, chunks);
            }

            auto* method = context_.create<FunctionDecl>();
            method->location = memberLoc;
            method->name = memberName;
            method->qualifiedName = isFriend ? qualifyName(memberName) : (sd->qualifiedName + "::" + memberName);
            method->returnRichType = retType;
            method->returnType = retType.toTypeKind();
            method->hasTrailingReturn = fnChunk.hasTrailingReturn;
            method->isStatic = isStatic;
            method->isConstexpr = isConstexpr;
            method->isConsteval = isConsteval;
            method->isInline = isInline;
            method->isVirtual = isVirtual;
            method->isExplicit = isExplicit;
            method->isNoReturn = isMemberNoReturn;
            method->isNoDiscard = isMemberNoDiscard;
            method->isDeprecated = isMemberDeprecated;
            method->isWeak = isMemberWeak;
            method->explicitCond = explicitCond;
            method->isFriend = isFriend;
            method->isVariadic = fnChunk.isVariadic;
            method->isMemberMethod = !isStatic && !isFriend;
            method->isConstMethod = fnChunk.quals.isConst;
            method->isVolatileMethod = fnChunk.quals.isVolatile;
            method->isNoexcept = fnChunk.isNoexcept;
            method->noexceptExpr = fnChunk.noexceptExpr;
            method->refQualifier = fnChunk.refQual;
            method->ownerStruct = sd->qualifiedName;
            method->access = currentAccess;
            method->scopeNamespaces = namespaceStack_;
            if (!isFriend) {
                method->scopeNamespaces.push_back(sd->qualifiedName);
            }
            method->params = std::move(fnChunk.params);
            if (!method->params.empty() && method->params[0].isExplicitObject) {
                method->isMemberMethod = true;
            }
            while (check(TokenKind::KwOverride) || check(TokenKind::KwFinal)) {
                if (match(TokenKind::KwOverride)) {
                    method->isOverride = true;
                    method->isVirtual = true;
                } else if (match(TokenKind::KwFinal)) {
                    method->isFinal = true;
                }
            }
            if (match(TokenKind::KwRequires)) {
                const bool savedReq = inRequiresClause_;
                inRequiresClause_ = true;
                method->requiresClause = parseLogicalOr();
                inRequiresClause_ = savedReq;
                if (method->requiresClause == nullptr) {
                    return nullptr;
                }
            }
            {
                bool ignoredPacked = false;
                parseAttributes(ignoredPacked, nullptr, &method->isWeak);
            }
            if (!parseFunctionBodyOrEnding(method, true, !isFriend)) {
                return nullptr;
            }
            if (isFriend) {
                sd->friendDecls.push_back(method->name);
                sd->friendFunctions.push_back(method);
                continue;
            }
            if (!method->params.empty() && method->params[0].isExplicitObject
                && method->params[0].richType.base == BaseTypeKind::Auto) {
                auto* synthTmpl = context_.create<TemplateDecl>();
                synthTmpl->location = method->location;
                synthTmpl->name = method->name;
                synthTmpl->qualifiedName = method->qualifiedName;
                synthTmpl->scopeNamespaces = namespaceStack_;
                synthTmpl->scopeNamespaces.push_back(sd->qualifiedName);
                TemplateParam selfParam;
                selfParam.isTypeParam = true;
                selfParam.name = "__deduced_self";
                synthTmpl->params.push_back(std::move(selfParam));
                method->params[0].richType.base = BaseTypeKind::TemplateParam;
                method->params[0].richType.structName = "__deduced_self";
                synthTmpl->templatedFunction = method;
                pendingTemplates_.push_back(synthTmpl);
                continue;
            }
            if (TemplateDecl* abbrev = tryBuildAbbreviatedTemplate(method)) {
                abbrev->scopeNamespaces = namespaceStack_;
                abbrev->scopeNamespaces.push_back(sd->qualifiedName);
                pendingTemplates_.push_back(abbrev);
                continue;
            }
            if (!method->isDeclarationOnly && method->body != nullptr) {
                method->isInline = true;
            }
            sd->methods.push_back(method);
            continue;
        }

        const Type baseMemberType = memberType;
        auto emitMemberVar = [&](const std::string& mName, const Type& mType, Expr* bfWidth, Expr* mInit) {
            if (isMutable && (mType.isConst || mType.isReference || mType.isRvalueRef || isStatic)) {
                // [ISO/IEC 14882:2024 §9.2.2/9] mutable cannot apply to const, reference, or static members.
                diagnostics_.emitError(DiagnosticId::TypeMismatch, memberLoc, "mutable member");
            }
            if (isStatic) {
                auto* sc = context_.create<VarDeclStmt>();
                sc->location = memberLoc;
                sc->name = mName;
                sc->richType = mType;
                sc->type = mType.toTypeKind();
                sc->initializer = mInit;
                sc->isStatic = true;
                sc->isConstexpr = isConstexpr;
                sc->isConstinit = isConstinit;
                sc->isThreadLocal = isThreadLocal;
                sc->alignAsBytes = memberAlign;
                sd->staticConstants.push_back(sc);
            } else {
                StructField field;
                field.type = mType;
                field.name = mName;
                field.defaultInit = mInit;
                field.offsetBytes = 0;
                field.isMutable = isMutable;
                field.noUniqueAddress = memberNoUnique;
                field.bitfieldWidth = bfWidth;
                field.alignAsBytes = memberAlign;
                field.access = currentAccess;
                sd->fields.push_back(std::move(field));
            }
        };

        // [ISO/IEC 14882:2024 §11.4] Support comma-separated member declarators (e.g. int x, y;).
        applyDeclaratorChunks(memberType, chunks);
        for (;;) {
            Expr* bitfieldWidth = nullptr;
            if (match(TokenKind::Colon)) {
                bitfieldWidth = parseTernary();
                if (bitfieldWidth == nullptr) {
                    return nullptr;
                }
            }

            Expr* init = nullptr;
            if (match(TokenKind::Equal)) {
                init = parseAssignment();
                if (init == nullptr) {
                    return nullptr;
                }
            } else if (check(TokenKind::LBrace)) {
                // [ISO/IEC 14882:2024 §11.4.2] Parse brace-enclosed default member initializer.
                init = parsePrimary();
                if (init == nullptr) {
                    return nullptr;
                }
            }
            emitMemberVar(memberName, memberType, bitfieldWidth, init);
            if (!match(TokenKind::Comma)) {
                break;
            }
            memberName.clear();
            chunks.clear();
            memberType = baseMemberType;
            if (!parseDeclarator(memberName, chunks, true, false, false)) {
                return nullptr;
            }
            applyDeclaratorChunks(memberType, chunks);
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
    }

    if (!expect(TokenKind::RBrace, "}")) {
        return nullptr;
    }
    bool trailingPacked = false;
    parseAttributes(trailingPacked);
    sd->isPacked = sd->isPacked || trailingPacked;
    if (expectTrailingSemicolon && !expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return sd;
}

EnumDecl* Parser::parseEnumDecl(bool expectTrailingSemicolon)
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwEnum, "enum")) {
        return nullptr;
    }
    auto* ed = context_.create<EnumDecl>();
    ed->location = startLoc;
    ed->isScoped = match(TokenKind::KwClass) || match(TokenKind::KwStruct);
    ed->underlyingType = Type::fromTypeKind(TypeKind::Int32);

    if (check(TokenKind::Identifier)) {
        if (peekToken(1).kind == TokenKind::Less || peekToken(1).kind == TokenKind::ColonColon) {
            // [ISO/IEC 14882:2024 §9.7.1 / CWG 1638] Parse qualified enum name and reject non-specialized template syntax.
            std::vector<std::string> scopes;
            std::vector<std::vector<Type>> scopeArgs;
            std::string qName;
            std::vector<Type> qArgs;
            if (!parseQualifiedName(scopes, scopeArgs, qName, qArgs)) {
                return nullptr;
            }
            std::string fullName;
            for (const std::string& s : scopes) {
                fullName.append(s);
                fullName.append("::");
            }
            fullName.append(qName);
            ed->name = qName;
            ed->qualifiedName = qualifyName(fullName);
            if (!scopes.empty()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, startLoc, "qualified enum declaration requires template specialization");
            }
        } else {
            ed->name = advance().lexeme;
            ed->qualifiedName = qualifyName(ed->name);
            pushKnownTypeName(ed->name);
            pushKnownTypeName(ed->qualifiedName);
        }
    }

    if (match(TokenKind::Colon)) {
        if (!parseType(ed->underlyingType)) {
            return nullptr;
        }
    }

    // [ISO/IEC 14882:2024 §9.7.1] Accept opaque-enum-declarations ending in ';'.
    if (match(TokenKind::Semicolon)) {
        return ed;
    }

    if (!expect(TokenKind::LBrace, "{")) {
        return nullptr;
    }
    int64_t nextValue = 0;
    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        if (!check(TokenKind::Identifier)) {
            reportError(DiagnosticId::ExpectedToken, current().location, "enumerator");
            return nullptr;
        }
        const std::string eName = advance().lexeme;
        {
            bool ignoredPacked = false;
            parseAttributes(ignoredPacked);
        }
        if (match(TokenKind::Equal)) {
            Expr* initExpr = parseAssignment();
            if (initExpr == nullptr) {
                return nullptr;
            }
            int64_t evaluated = 0;
            if (evaluateEnumInitExpr(initExpr, ed->enumerators, evaluated)) {
                nextValue = evaluated;
            }
        }
        ed->enumerators.emplace_back(eName, nextValue);
        ++nextValue;
        if (!match(TokenKind::Comma)) {
            break;
        }
    }
    if (!expect(TokenKind::RBrace, "}")) {
        return nullptr;
    }
    if (expectTrailingSemicolon && !expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return ed;
}

bool Parser::parseUsingDeclOrAlias(
    TranslationUnit* tu,
    bool allowAlias,
    TypeAliasDecl** outAlias,
    UsingDecl** outUsing)
{
    if (outAlias != nullptr) {
        *outAlias = nullptr;
    }
    if (outUsing != nullptr) {
        *outUsing = nullptr;
    }
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwUsing, "using")) {
        return false;
    }

    // [ISO/IEC 14882:2024 §9.8.4] Using-directive: using namespace [::] ns;
    if (match(TokenKind::KwNamespace)) {
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> sArgs;
        std::string targetName;
        std::vector<Type> tArgs;
        if (!parseQualifiedName(scopes, sArgs, targetName, tArgs)
            || !expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        auto* ud = context_.create<UsingDecl>();
        ud->location = startLoc;
        ud->isDirective = true;
        ud->scopes = std::move(scopes);
        ud->name = std::move(targetName);
        ud->enclosingNamespaces = namespaceStack_;
        if (outUsing != nullptr) {
            *outUsing = ud;
        }
        (void)tu;
        return true;
    }

    // [ISO/IEC 14882:2024 §9.9] using enum [::] EnumType;
    if (match(TokenKind::KwEnum)) {
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> sArgs;
        std::string targetName;
        std::vector<Type> tArgs;
        if (!parseQualifiedName(scopes, sArgs, targetName, tArgs)
            || !expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        auto* ud = context_.create<UsingDecl>();
        ud->location = startLoc;
        ud->isEnum = true;
        ud->scopes = std::move(scopes);
        ud->name = std::move(targetName);
        ud->enclosingNamespaces = namespaceStack_;
        if (outUsing != nullptr) {
            *outUsing = ud;
        }
        return true;
    }

    // Alias declaration: using Alias = TypeId;
    if (allowAlias && check(TokenKind::Identifier) && peekToken(1).kind == TokenKind::Equal) {
        auto* alias = context_.create<TypeAliasDecl>();
        alias->location = startLoc;
        alias->name = advance().lexeme;
        alias->qualifiedName = qualifyName(alias->name);
        if (!expect(TokenKind::Equal, "=")) {
            return false;
        }
        if (!parseTypeId(alias->targetType)) {
            return false;
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return false;
        }
        pushKnownTypeName(alias->name);
        pushKnownTypeName(alias->qualifiedName);
        if (outAlias != nullptr) {
            *outAlias = alias;
        }
        return true;
    }

    // [ISO/IEC 14882:2024 §9.9] Using-declaration: using [typename] [::] ns::sym [, ...];
    UsingDecl* firstDecl = nullptr;
    while (true) {
        match(TokenKind::KwTypename);
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> sArgs;
        std::string symName;
        std::vector<Type> tArgs;
        if (!parseQualifiedName(scopes, sArgs, symName, tArgs)) {
            return false;
        }
        if (symName == "operator") {
            if (match(TokenKind::LParen) && match(TokenKind::RParen)) {
                symName = "operator()";
            } else if (match(TokenKind::LBracket) && match(TokenKind::RBracket)) {
                symName = "operator[]";
            } else {
                const size_t savedOp = cursor_;
                const bool oldProbe = silentProbe_;
                silentProbe_ = true;
                Type convT;
                if (parseType(convT) && !check(TokenKind::Semicolon) && !check(TokenKind::Comma)) {
                    silentProbe_ = oldProbe;
                    cursor_ = savedOp;
                } else if (silentProbe_ = oldProbe, true) {
                    if (cursor_ == savedOp) {
                        cursor_ = savedOp;
                        --cursor_; // step back to "operator"
                        if (!parseOperatorName(symName)) {
                            return false;
                        }
                    } else {
                        symName = "operator " + (convT.structName.empty() ? std::string("T") : convT.structName);
                    }
                }
            }
        }
        auto* ud = context_.create<UsingDecl>();
        ud->location = startLoc;
        ud->isDirective = false;
        ud->scopes = std::move(scopes);
        ud->name = std::move(symName);
        ud->enclosingNamespaces = namespaceStack_;
        if (match(TokenKind::Ellipsis)) {
            ud->isPackExpansion = true;
        }
        if (firstDecl == nullptr) {
            firstDecl = ud;
        } else if (tu != nullptr) {
            tu->usingDecls.push_back(ud);
        }
        if (!match(TokenKind::Comma)) {
            break;
        }
    }
    if (!expect(TokenKind::Semicolon, ";")) {
        return false;
    }
    if (outUsing != nullptr) {
        *outUsing = firstDecl;
    }
    return true;
}

TypeAliasDecl* Parser::parseUsingAlias()
{
    TypeAliasDecl* alias = nullptr;
    if (!parseUsingDeclOrAlias(nullptr, true, &alias, nullptr) || alias == nullptr) {
        return nullptr;
    }
    return alias;
}

TypeAliasDecl* Parser::parseTypedefDecl(TranslationUnit* tu)
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwTypedef, "typedef")) {
        return nullptr;
    }
    auto* alias = context_.create<TypeAliasDecl>();
    alias->location = startLoc;

    const bool isTagStruct = check(TokenKind::KwStruct) || check(TokenKind::KwClass) || check(TokenKind::KwUnion);
    const bool hasInlineStructDef = isTagStruct
        && (peekToken(1).kind == TokenKind::LBrace
            || (peekToken(1).kind == TokenKind::Identifier && peekToken(2).kind == TokenKind::LBrace));
    const bool hasInlineEnumDef = check(TokenKind::KwEnum)
        && (peekToken(1).kind == TokenKind::LBrace
            || (peekToken(1).kind == TokenKind::Identifier && peekToken(2).kind == TokenKind::LBrace));

    if (hasInlineStructDef) {
        const bool isClass = check(TokenKind::KwClass);
        const bool isUnion = check(TokenKind::KwUnion);
        StructDecl* sd = parseStructDecl(isClass, isUnion, false);
        if (sd == nullptr) {
            return nullptr;
        }
        if (tu != nullptr) {
            sd->isExported = parsingExport_;
            tu->structs.push_back(sd);
        } else {
            pendingStructs_.push_back(sd);
        }
        alias->targetType.base = BaseTypeKind::Struct;
        alias->targetType.structName = sd->qualifiedName;
    } else if (hasInlineEnumDef) {
        EnumDecl* ed = parseEnumDecl(false);
        if (ed == nullptr) {
            return nullptr;
        }
        if (ed->name.empty()) {
            ed->name = "__anon_enum_" + std::to_string(anonRecordCounter_++);
            ed->qualifiedName = qualifyName(ed->name);
            pushKnownTypeName(ed->name);
            pushKnownTypeName(ed->qualifiedName);
        }
        if (tu != nullptr) {
            tu->enums.push_back(ed);
        }
        alias->targetType.base = BaseTypeKind::Enum;
        alias->targetType.structName = ed->qualifiedName;
    } else if (!parseType(alias->targetType)) {
        return nullptr;
    }
    std::vector<DeclaratorChunk> chunks;
    if (!parseDeclarator(alias->name, chunks, true, false, true)) {
        return nullptr;
    }
    applyDeclaratorChunks(alias->targetType, chunks);
    alias->qualifiedName = qualifyName(alias->name);
    if (check(TokenKind::KwAlignas)) {
        // [ISO/IEC 14882:2024 §9.12.2/1] alignas cannot apply to a typedef declaration.
        const SourceLocation alLoc = current().location;
        uint64_t dummyAlign = 0;
        parseAlignas(dummyAlign);
        diagnostics_.emitError(DiagnosticId::TypeMismatch, alLoc, "alignas on typedef");
    }
    // Consume trailing GNU __attribute__((...)) or C++23 [[...]] attributes on typedef declarations.
    {
        bool ignoredPacked = false;
        parseAttributes(ignoredPacked);
    }
    if (!expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    pushKnownTypeName(alias->name);
    pushKnownTypeName(alias->qualifiedName);
    return alias;
}

StaticAssertDecl* Parser::parseStaticAssert()
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwStaticAssert, "static_assert")) {
        return nullptr;
    }
    if (!expect(TokenKind::LParen, "(")) {
        return nullptr;
    }
    auto* sa = context_.create<StaticAssertDecl>();
    sa->location = startLoc;
    sa->scopeNamespaces = namespaceStack_;
    sa->condition = parseExpression();
    if (sa->condition == nullptr) {
        return nullptr;
    }
    if (match(TokenKind::Comma)) {
        if (!check(TokenKind::StringLiteral)) {
            reportError(DiagnosticId::ExpectedToken, current().location, "static_assert message");
            return nullptr;
        }
        sa->message = advance().lexeme;
    }
    if (!expect(TokenKind::RParen, ")") || !expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return sa;
}

bool Parser::parseFunctionOrGlobal(
    TranslationUnit* tu,
    LinkageKind linkage,
    bool isStatic,
    bool isInline,
    bool isConstexpr,
    bool isExtern,
    bool isConsteval,
    std::vector<Type>* outVarSpecArgs)
{
    const SourceLocation startLoc = current().location;
    Type declType;
    if (!parseType(declType)) {
        return false;
    }

    std::string declName;
    std::vector<DeclaratorChunk> chunks;
    if (!parseDeclarator(declName, chunks, true, false, true)) {
        return false;
    }

    // [ISO/IEC 14882:2024 §13.7.6] Parse variable template specialization arguments: tag<T*>.
    if (chunks.empty() && outVarSpecArgs != nullptr && match(TokenKind::Less)) {
        while (!check(TokenKind::Greater) && !check(TokenKind::ShiftRight) && !check(TokenKind::EndOfFile)) {
            Type specArg;
            if (!parseTypeId(specArg)) {
                Expr* nttp = parseLogicalOr();
                if (nttp == nullptr) {
                    return false;
                }
                specArg.base = BaseTypeKind::TemplateParam;
                specArg.nonTypeExpr = nttp;
            }
            outVarSpecArgs->push_back(std::move(specArg));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!expectTemplateGreater()) {
            return false;
        }
    }

    if (!chunks.empty() && chunks.back().kind == DeclaratorChunkKind::Function) {
        DeclaratorChunk fnChunk = std::move(chunks.back());
        chunks.pop_back();
        Type retType = declType;
        if (fnChunk.hasTrailingReturn) {
            retType = fnChunk.trailingReturn;
        } else if (!chunks.empty()) {
            applyDeclaratorChunks(retType, chunks);
        }

        auto* fn = context_.create<FunctionDecl>();
        fn->location = startLoc;
        fn->name = std::move(declName);
        fn->qualifiedName = (linkage == LinkageKind::ExternC || fn->name == "main") ? fn->name : qualifyName(fn->name);
        fn->returnRichType = retType;
        fn->returnType = retType.toTypeKind();
        fn->hasTrailingReturn = fnChunk.hasTrailingReturn;
        fn->linkage = linkage;
        fn->isStatic = isStatic;
        fn->isInline = isInline;
        fn->isConstexpr = isConstexpr;
        fn->isConsteval = isConsteval;
        fn->isConstMethod = fnChunk.quals.isConst;
        fn->isVolatileMethod = fnChunk.quals.isVolatile;
        fn->refQualifier = fnChunk.refQual;
        fn->isNoexcept = fnChunk.isNoexcept;
        fn->noexceptExpr = fnChunk.noexceptExpr;
        fn->isVariadic = fnChunk.isVariadic;
        fn->isExported = parsingExport_;
        fn->scopeNamespaces = namespaceStack_;
        fn->params = std::move(fnChunk.params);

        {
            bool ignoredPacked = false;
            parseAttributes(ignoredPacked, nullptr, &fn->isWeak, &fn->isNoReturn, &fn->isNoDiscard, &fn->isDeprecated);
        }

        if (match(TokenKind::KwRequires)) {
            const bool savedReq = inRequiresClause_;
            inRequiresClause_ = true;
            fn->requiresClause = parseLogicalOr();
            inRequiresClause_ = savedReq;
            if (fn->requiresClause == nullptr) {
                return false;
            }
        }

        {
            bool ignoredPacked = false;
            parseAttributes(ignoredPacked, nullptr, &fn->isWeak, &fn->isNoReturn, &fn->isNoDiscard, &fn->isDeprecated);
        }

        bool allowOutOfLineDefault = false;
        const size_t sep = fn->name.rfind("::");
        if (sep != std::string::npos) {
            const std::string clsPart = fn->name.substr(0, sep);
            const std::string memName = fn->name.substr(sep + 2);
            // [ISO/IEC 14882:2024 §9.5.2] Permit out-of-line defaulted special members and comparison operators.
            const size_t clsLeafSep = clsPart.rfind("::");
            const std::string clsLeaf = (clsLeafSep == std::string::npos) ? clsPart : clsPart.substr(clsLeafSep + 2);
            allowOutOfLineDefault = (memName == clsLeaf)
                || (memName == "~" + clsLeaf)
                || memName == "operator="
                || memName == "operator=="
                || memName == "operator!="
                || memName == "operator<=>"
                || memName == "operator<"
                || memName == "operator<="
                || memName == "operator>"
                || memName == "operator>=";
        }
        if (!parseFunctionBodyOrEnding(fn, allowOutOfLineDefault, false)) {
            return false;
        }
        if (sep != std::string::npos) {
            const std::string clsPart = fn->name.substr(0, sep);
            const std::string memName = fn->name.substr(sep + 2);
            const std::string qCls = qualifyName(clsPart);
            StructDecl* owner = nullptr;
            for (StructDecl* cand : tu->structs) {
                if (cand == nullptr) {
                    continue;
                }
                if (cand->qualifiedName == qCls || cand->qualifiedName == clsPart || cand->name == clsPart
                    || (cand->qualifiedName.size() > clsPart.size() + 2
                        && cand->qualifiedName.compare(cand->qualifiedName.size() - clsPart.size() - 2, clsPart.size() + 2, "::" + clsPart) == 0)) {
                    owner = cand;
                    break;
                }
            }
            if (owner != nullptr) {
                fn->name = memName;
                fn->ownerStruct = owner->qualifiedName;
                fn->qualifiedName = owner->qualifiedName + "::" + memName;
                fn->isMemberMethod = true;
                fn->isConstMethod = fnChunk.quals.isConst;
                auto paramsCompatible = [](const Type& lhs, const Type& rhs) -> bool {
                    if (lhs.base != rhs.base || lhs.pointerDepth != rhs.pointerDepth
                        || lhs.isReference != rhs.isReference || lhs.isRvalueRef != rhs.isRvalueRef
                        || lhs.isPointeeConst != rhs.isPointeeConst) {
                        return false;
                    }
                    if (lhs.base == BaseTypeKind::Struct || lhs.base == BaseTypeKind::Enum
                        || lhs.base == BaseTypeKind::TemplateParam) {
                        if (lhs.structName == rhs.structName) {
                            return true;
                        }
                        const size_t lsep = lhs.structName.rfind("::");
                        const size_t rsep = rhs.structName.rfind("::");
                        const std::string lLeaf = (lsep == std::string::npos) ? lhs.structName : lhs.structName.substr(lsep + 2);
                        const std::string rLeaf = (rsep == std::string::npos) ? rhs.structName : rhs.structName.substr(rsep + 2);
                        return !lLeaf.empty() && lLeaf == rLeaf;
                    }
                    return true;
                };
                FunctionDecl* matchedExisting = nullptr;
                FunctionDecl* uniqueDeclFallback = nullptr;
                size_t declFallbackCount = 0u;
                for (FunctionDecl* existing : owner->methods) {
                    if (existing == nullptr || existing->name != memName
                        || existing->params.size() != fn->params.size()
                        || existing->isConstMethod != fn->isConstMethod
                        || existing->refQualifier != fn->refQualifier) {
                        continue;
                    }
                    if (existing->isDeclarationOnly) {
                        uniqueDeclFallback = existing;
                        ++declFallbackCount;
                    }
                    bool exactMatch = true;
                    for (size_t pi = 0; pi < existing->params.size(); ++pi) {
                        if (!paramsCompatible(existing->params[pi].richType, fn->params[pi].richType)) {
                            exactMatch = false;
                            break;
                        }
                    }
                    if (exactMatch && existing->isDeclarationOnly) {
                        matchedExisting = existing;
                        break;
                    }
                    if (exactMatch && matchedExisting == nullptr) {
                        matchedExisting = existing;
                    }
                }
                if (matchedExisting == nullptr && declFallbackCount == 1u) {
                    matchedExisting = uniqueDeclFallback;
                }
                if (matchedExisting != nullptr) {
                    matchedExisting->body = fn->body;
                    // [ISO/IEC 14882:2024 §9.3.4.7] Preserve in-class default arguments on out-of-line definitions.
                    for (size_t pi = 0; pi < matchedExisting->params.size() && pi < fn->params.size(); ++pi) {
                        if (fn->params[pi].defaultValue == nullptr && matchedExisting->params[pi].defaultValue != nullptr) {
                            fn->params[pi].defaultValue = matchedExisting->params[pi].defaultValue;
                        }
                    }
                    matchedExisting->params = fn->params;
                    matchedExisting->isDeclarationOnly = false;
                    matchedExisting->isDefaulted = matchedExisting->isDefaulted || fn->isDefaulted;
                    if (fn->isDefaulted) {
                        matchedExisting->isOutOfLineDefaulted = true;
                    }
                    matchedExisting->isNoexcept = matchedExisting->isNoexcept || fn->isNoexcept;
                    matchedExisting->isInline = matchedExisting->isInline || fn->isInline;
                    matchedExisting->isStatic = matchedExisting->isStatic || fn->isStatic;
                    matchedExisting->location = fn->location;
                    return true;
                }
                if (fn->isDefaulted) {
                    fn->isOutOfLineDefaulted = true;
                }
                owner->methods.push_back(fn);
                return true;
            }
        }
        tu->functions.push_back(fn);
        return true;
    }

    applyDeclaratorChunks(declType, chunks);

    // Global variable declaration.
    auto* gv = context_.create<GlobalVarDecl>();
    gv->location = startLoc;
    gv->name = std::move(declName);
    gv->qualifiedName = (linkage == LinkageKind::ExternC) ? gv->name : qualifyName(gv->name);
    gv->type = declType;
    gv->isStatic = isStatic;
    gv->isInline = isInline;
    gv->isConstexpr = isConstexpr;
    gv->isExtern = isExtern;
    gv->hasExplicitExtern = isExtern;
    gv->isExported = parsingExport_;

    if (match(TokenKind::Equal)) {
        if (match(TokenKind::LBrace)) {
            gv->hasBraceInit = true;
            while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                std::string desig;
                if (match(TokenKind::Dot)) {
                    if (!check(TokenKind::Identifier)) {
                        reportError(DiagnosticId::ExpectedToken, current().location, "field designator");
                        return false;
                    }
                    desig = advance().lexeme;
                    if (!match(TokenKind::Equal) && !check(TokenKind::LBrace)) {
                        reportError(DiagnosticId::ExpectedToken, current().location, "=");
                        return false;
                    }
                }
                Expr* elem = parseExpression();
                if (elem == nullptr) {
                    return false;
                }
                gv->initValues.push_back(elem);
                gv->initDesignators.push_back(std::move(desig));
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
            if (!expect(TokenKind::RBrace, "}")) {
                return false;
            }
            if (gv->type.arrayLength == 0 && !gv->initValues.empty()
                && gv->type.canonicalType.isValid()
                && context_.types().kindOf(gv->type.canonicalType) == TypeNodeKind::Array) {
                gv->type.arrayLength = gv->initValues.size();
                if (gv->type.canonicalType.isValid()
                    && context_.types().kindOf(gv->type.canonicalType) == TypeNodeKind::Array) {
                    const QualType elemQt = context_.types().nodeOf(gv->type.canonicalType.id).elementType;
                    gv->type.canonicalType = context_.types().getArrayOf(elemQt, gv->type.arrayLength);
                } else if (gv->type.canonicalType.isValid()) {
                    gv->type.canonicalType = context_.types().getArrayOf(
                        gv->type.canonicalType, gv->type.arrayLength, gv->type.arrayLengthParam);
                }
            }
        } else {
            gv->initializer = parseExpression();
            if (gv->initializer == nullptr) {
                return false;
            }
            if (auto* strLit = dynamic_cast<StringLiteralExpr*>(gv->initializer);
                strLit != nullptr && gv->type.arrayLength == 0 && gv->type.arrayLengthParam.empty()
                && gv->type.arrayLengthExpr == nullptr && gv->type.canonicalType.isValid()
                && context_.types().kindOf(gv->type.canonicalType) == TypeNodeKind::Array) {
                // [ISO/IEC 14882:2024 §9.4.3] Deduce char array bound from string literal initializer.
                gv->type.arrayLength = strLit->value.size() + 1u;
                const QualType elemQt = context_.types().nodeOf(gv->type.canonicalType.id).elementType;
                gv->type.canonicalType = context_.types().getArrayOf(elemQt, gv->type.arrayLength);
            }
        }
        // [ISO/IEC 14882:2024 §6.2/2] An extern variable declaration with an initializer is a definition.
        gv->isExtern = false;
    } else if (match(TokenKind::LParen)) {
        if (!check(TokenKind::RParen)) {
            while (true) {
                Expr* arg = parseExpression();
                if (arg == nullptr) {
                    return false;
                }
                gv->initValues.push_back(arg);
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
        }
        if (!expect(TokenKind::RParen, ")")) {
            return false;
        }
        if (gv->initValues.size() == 1 && gv->type.base != BaseTypeKind::Struct) {
            gv->initializer = gv->initValues[0];
            gv->initValues.clear();
        }
        // [ISO/IEC 14882:2024 §6.2/2] An extern variable declaration with an initializer is a definition.
        gv->isExtern = false;
    } else if (match(TokenKind::LBrace)) {
        gv->hasBraceInit = true;
        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            std::string desig;
            if (match(TokenKind::Dot)) {
                if (!check(TokenKind::Identifier)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "field designator");
                    return false;
                }
                desig = advance().lexeme;
                if (!match(TokenKind::Equal) && !check(TokenKind::LBrace)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "=");
                    return false;
                }
            }
            Expr* elem = parseExpression();
            if (elem == nullptr) {
                return false;
            }
            gv->initValues.push_back(elem);
            gv->initDesignators.push_back(std::move(desig));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!expect(TokenKind::RBrace, "}")) {
            return false;
        }
    }

    if (!expect(TokenKind::Semicolon, ";")) {
        return false;
    }
    tu->globals.push_back(gv);
    return true;
}

bool Parser::parseParamList(std::vector<ParamDecl>& outParams, bool allowExplicitObject, bool allowUnnamed, bool* outIsVariadic)
{
    if (outIsVariadic != nullptr) {
        *outIsVariadic = false;
    }
    if (!check(TokenKind::RParen)) {
        while (true) {
            if (match(TokenKind::Ellipsis)) {
                if (outIsVariadic != nullptr) {
                    *outIsVariadic = true;
                }
                break;
            }
            ParamDecl param;
            param.location = current().location;
            {
                bool ignoredPacked = false;
                parseAttributes(ignoredPacked);
            }
            if (allowExplicitObject && outParams.empty() && match(TokenKind::KwThis)) {
                param.isExplicitObject = true;
            }
            if (!parseType(param.richType, &param.placeholderConstraint)) {
                return false;
            }
            if (match(TokenKind::Ellipsis)) {
                // [ISO/IEC 14882:2024 §13.7.4] Mark function parameter pack expansion.
                param.isPackExpansion = true;
            }
            if (outParams.empty() && !param.isExplicitObject && !param.richType.isPointer()
                && !param.richType.isReference && param.richType.base == BaseTypeKind::Void
                && check(TokenKind::RParen)) {
                // [ISO/IEC 14882:2024 §9.3.4.6] Single unnamed void parameter denotes an empty parameter list.
                break;
            }
            std::vector<DeclaratorChunk> paramChunks;
            if (!parseDeclarator(param.name, paramChunks, true, allowUnnamed, true)) {
                return false;
            }
            if (match(TokenKind::Ellipsis)) {
                param.isPackExpansion = true;
            }
            {
                // [ISO/IEC 14882:2024 §9.12] Allow post-declarator parameter attributes.
                bool ignoredPacked = false;
                parseAttributes(ignoredPacked);
            }
            applyDeclaratorChunks(param.richType, paramChunks);
            // [ISO/IEC 14882:2024 §9.3.4.6] Adjust array-of-T parameter to pointer-to-T.
            if (param.richType.canonicalType.isValid()
                && context_.types().kindOf(param.richType.canonicalType) == TypeNodeKind::Array) {
                const QualType elemQt = context_.types().nodeOf(param.richType.canonicalType.id).elementType;
                param.richType.canonicalType = context_.types().getPointerTo(elemQt);
                if (param.richType.pointerDepth == 0) {
                    param.richType.isPointeeConst = param.richType.isPointeeConst || param.richType.isConst;
                    param.richType.isPointeeVolatile = param.richType.isPointeeVolatile || param.richType.isVolatile;
                }
                param.richType.isConst = false;
                param.richType.isVolatile = false;
                ++param.richType.pointerDepth;
                param.richType.arrayLength = 0;
                param.richType.arrayLengthParam.clear();
                param.richType.arrayLengthExpr = nullptr;
            }
            param.type = param.richType.toTypeKind();
            if (param.name.empty() && allowUnnamed
                && (check(TokenKind::Comma) || check(TokenKind::RParen) || check(TokenKind::Equal))) {
                // [ISO/IEC 14882:2024 §9.3.4.6] Synthesize unique placeholder for omitted parameter name.
                param.name = "__anon_param_" + std::to_string(outParams.size());
            } else if (param.name.empty()) {
                reportError(DiagnosticId::ExpectedToken, current().location, "parameter identifier");
                return false;
            }
            if (match(TokenKind::Equal)) {
                param.defaultValue = parseExpression();
                if (param.defaultValue == nullptr) {
                    return false;
                }
            }
            outParams.push_back(std::move(param));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
    }
    return expect(TokenKind::RParen, ")");
}

bool Parser::parseFunctionBodyOrEnding(FunctionDecl* fn, bool allowDefault, bool allowPureVirtual)
{
    // [ISO/IEC 14882:2024 §9.5.2–§9.5.3] Parse defaulted, deleted, pure virtual, prototype, or compound body.
    if (match(TokenKind::Equal)) {
        if (match(TokenKind::KwDelete)) {
            if (!expect(TokenKind::Semicolon, ";")) {
                return false;
            }
            fn->isDeleted = true;
            fn->isDeclarationOnly = true;
            return true;
        }
        if (match(TokenKind::KwDefault)) {
            if (!expect(TokenKind::Semicolon, ";")) {
                return false;
            }
            if (!allowDefault) {
                // [ISO/IEC 14882:2024 §9.5.2] Only special member functions and comparison operators may be defaulted.
                diagnostics_.emitError(DiagnosticId::TypeMismatch, fn->location, "defaulted non-special function");
                return true;
            }
            fn->isDefaulted = true;
            fn->isDeclarationOnly = false;
            fn->body = context_.create<CompoundStmt>();
            fn->body->location = fn->location;
            return true;
        }
        if (allowPureVirtual && check(TokenKind::IntLiteral) && current().intValue == 0) {
            advance();
            if (!expect(TokenKind::Semicolon, ";")) {
                return false;
            }
            fn->isPureVirtual = true;
            fn->isVirtual = true;
            fn->isDeclarationOnly = true;
            return true;
        }
        reportError(DiagnosticId::ExpectedToken, current().location, "= delete; or = default;");
        return false;
    }
    if (match(TokenKind::Semicolon)) {
        fn->isDeclarationOnly = true;
        return true;
    }
    const LinkageKind savedFnLinkage = currentFunctionLinkage_;
    currentFunctionLinkage_ = fn->linkage;
    if (check(TokenKind::KwTry)) {
        auto* ts = context_.create<TryStmt>();
        ts->location = current().location;
        advance();
        ts->tryBody = parseCompoundStmt();
        if (ts->tryBody == nullptr || !parseCatchClauses(ts->catches)) {
            currentFunctionLinkage_ = savedFnLinkage;
            return false;
        }
        auto* wrapper = context_.create<CompoundStmt>();
        wrapper->location = ts->location;
        wrapper->statements.push_back(ts);
        fn->body = wrapper;
        fn->isFunctionTryBlock = true;
        fn->isDeclarationOnly = false;
        currentFunctionLinkage_ = savedFnLinkage;
        return true;
    }
    fn->body = parseCompoundStmt();
    currentFunctionLinkage_ = savedFnLinkage;
    if (fn->body == nullptr) {
        return false;
    }
    fn->isDeclarationOnly = false;
    return true;
}

bool Parser::parseAlignas(uint64_t& outAlign, Expr** outAlignExpr, std::vector<Type>* outAlignTypes)
{
    if (!expect(TokenKind::KwAlignas, "alignas") || !expect(TokenKind::LParen, "(")) {
        return false;
    }
    const size_t saved = cursor_;
    const bool oldProbe = silentProbe_;
    silentProbe_ = true;
    Type alignType;
    const bool parsedType = parseTypeId(alignType);
    const bool isTypePack = parsedType && match(TokenKind::Ellipsis);
    if (parsedType && match(TokenKind::RParen)) {
        silentProbe_ = oldProbe;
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
        uint64_t a = alignType.scalarAlignBytes();
        if (alignType.canonicalType.isValid()) {
            a = context_.types().scalarSizeAndAlign(alignType.canonicalType).second;
        }
        if (a > outAlign) {
            outAlign = a;
        }
        if (outAlignTypes != nullptr) {
            outAlignTypes->push_back(alignType);
        }
        return true;
    }
    silentProbe_ = oldProbe;
    cursor_ = saved;

    Expr* expr = parseExpression();
    if (expr == nullptr) {
        return false;
    }
    match(TokenKind::Ellipsis);
    if (!expect(TokenKind::RParen, ")")) {
        return false;
    }
    if (const auto* il = dynamic_cast<const IntLiteralExpr*>(expr)) {
        if (il->value > 0 && static_cast<uint64_t>(il->value) > outAlign) {
            outAlign = static_cast<uint64_t>(il->value);
        }
    } else if (outAlignExpr != nullptr) {
        *outAlignExpr = expr;
    } else if (outAlign == 0) {
        outAlign = 8;
    }
    return true;
}

bool Parser::parseCatchClauses(std::vector<CatchClause>& outCatches)
{
    while (match(TokenKind::KwCatch)) {
        CatchClause cc;
        if (!expect(TokenKind::LParen, "(")) {
            return false;
        }
        if (match(TokenKind::Ellipsis)) {
            cc.isCatchAll = true;
        } else {
            if (!parseTypeId(cc.catchType)) {
                return false;
            }
            if (check(TokenKind::Identifier)) {
                cc.varName = advance().lexeme;
            }
        }
        if (!expect(TokenKind::RParen, ")")) {
            return false;
        }
        cc.body = parseCompoundStmt();
        if (cc.body == nullptr) {
            return false;
        }
        outCatches.push_back(std::move(cc));
    }
    if (outCatches.empty()) {
        reportError(DiagnosticId::ExpectedToken, current().location, "catch");
        return false;
    }
    return true;
}

bool Parser::parseNoexceptSpecifier(bool& outIsNoexcept, Expr** outNoexceptExpr)
{
    if (match(TokenKind::KwThrow)) {
        // [ISO/IEC 14882:2024 Annex D / §14.5] Support dynamic exception specification throw(...) and throw().
        if (!expect(TokenKind::LParen, "(")) {
            return false;
        }
        if (match(TokenKind::RParen)) {
            outIsNoexcept = true;
            return true;
        }
        while (!check(TokenKind::RParen) && !check(TokenKind::EndOfFile)) {
            Type dummyT;
            if (!parseTypeId(dummyT)) {
                return false;
            }
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!expect(TokenKind::RParen, ")")) {
            return false;
        }
        outIsNoexcept = false;
        return true;
    }
    if (!expect(TokenKind::KwNoexcept, "noexcept")) {
        return false;
    }
    outIsNoexcept = true;
    if (match(TokenKind::LParen)) {
        Expr* cond = parseExpression();
        if (cond == nullptr || !expect(TokenKind::RParen, ")")) {
            return false;
        }
        if (const auto* bl = dynamic_cast<const BoolLiteralExpr*>(cond)) {
            outIsNoexcept = bl->value;
        } else if (const auto* il = dynamic_cast<const IntLiteralExpr*>(cond)) {
            outIsNoexcept = (il->value != 0);
        } else if (outNoexceptExpr != nullptr) {
            *outNoexceptExpr = cond;
        }
    }
    return true;
}

void Parser::parseAttributes(
    bool& outPacked,
    bool* outNoUniqueAddress,
    bool* outWeak,
    bool* outNoReturn,
    bool* outNoDiscard,
    bool* outDeprecated)
{
    // [ISO/IEC 14882:2024 §9.12] Consume balanced [[...]] and GNU __attribute__((...)) sequences.
    while (true) {
        if (match(TokenKind::KwAttribute)) {
            if (match(TokenKind::LParen) && match(TokenKind::LParen)) {
                int parenDepth = 2;
                while (parenDepth > 0 && !check(TokenKind::EndOfFile)) {
                    if (check(TokenKind::LParen)) {
                        ++parenDepth;
                    } else if (check(TokenKind::RParen)) {
                        --parenDepth;
                    } else if (check(TokenKind::Identifier) && current().lexeme == "packed") {
                        outPacked = true;
                    } else if (check(TokenKind::Identifier)
                        && (current().lexeme == "weak" || current().lexeme == "__weak__")
                        && outWeak != nullptr) {
                        *outWeak = true;
                    } else if (check(TokenKind::Identifier)
                        && (current().lexeme == "noreturn" || current().lexeme == "__noreturn__")
                        && outNoReturn != nullptr) {
                        *outNoReturn = true;
                    }
                    advance();
                }
            }
            continue;
        }
        if (check(TokenKind::LBracket) && peekToken(1).kind == TokenKind::LBracket) {
            advance();
            advance();
            int parenDepth = 0;
            int bracketDepth = 0;
            bool sawAssume = false;
            while (!check(TokenKind::EndOfFile)) {
                if (check(TokenKind::LParen)) {
                    ++parenDepth;
                    advance();
                    continue;
                }
                if (check(TokenKind::RParen)) {
                    if (parenDepth > 0) {
                        --parenDepth;
                    }
                    advance();
                    continue;
                }
                if (check(TokenKind::LBracket)) {
                    ++bracketDepth;
                    advance();
                    continue;
                }
                if (check(TokenKind::RBracket)) {
                    if (bracketDepth > 0) {
                        --bracketDepth;
                        advance();
                        continue;
                    }
                    if (parenDepth == 0 && peekToken(1).kind == TokenKind::RBracket) {
                        break;
                    }
                    advance();
                    continue;
                }
                if (parenDepth == 0 && bracketDepth == 0) {
                    if (check(TokenKind::Identifier)) {
                        if (current().lexeme == "assume") {
                            sawAssume = true;
                        } else if (current().lexeme == "packed") {
                            outPacked = true;
                        } else if (current().lexeme == "no_unique_address" && outNoUniqueAddress != nullptr) {
                            *outNoUniqueAddress = true;
                        } else if ((current().lexeme == "noreturn" || current().lexeme == "_Noreturn")
                            && outNoReturn != nullptr) {
                            *outNoReturn = true;
                        } else if (current().lexeme == "nodiscard" && outNoDiscard != nullptr) {
                            *outNoDiscard = true;
                        } else if (current().lexeme == "deprecated" && outDeprecated != nullptr) {
                            *outDeprecated = true;
                        }
                    } else if (check(TokenKind::Comma)) {
                        sawAssume = false;
                    } else if (sawAssume && check(TokenKind::Ellipsis)) {
                        // [ISO/IEC 14882:2024 §9.12.3] Reject pack expansion on [[assume(...)]] attributes.
                        reportError(DiagnosticId::ExpectedToken, current().location, "non-pack assume attribute");
                    }
                } else if (check(TokenKind::Identifier) && current().lexeme == "packed") {
                    outPacked = true;
                }
                advance();
            }
            match(TokenKind::RBracket);
            match(TokenKind::RBracket);
            continue;
        }
        break;
    }
}

bool Parser::parseType(Type& outType, Expr** outPlaceholderConstraint)
{
    if (outPlaceholderConstraint != nullptr) {
        *outPlaceholderConstraint = nullptr;
    }
    outType = Type { };
    bool sawConst = false;
    bool sawVolatile = false;
    bool sawSigned = false;
    bool sawUnsigned = false;
    bool sawShort = false;
    int longCount = 0;
    bool sawInt = false;
    bool sawChar = false;
    bool sawChar8 = false;
    bool sawChar16 = false;
    bool sawChar32 = false;
    bool sawWchar = false;
    bool sawBool = false;
    bool sawFloat = false;
    bool sawDouble = false;
    bool sawVoid = false;
    bool sawInt128 = false;

    bool sawTypename = false;
    while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile) || check(TokenKind::KwTypename)
        || (check(TokenKind::Identifier)
            && (current().lexeme == "__extension__" || current().lexeme == "__complex__"
                || current().lexeme == "_Complex"))) {
        if (match(TokenKind::KwConst)) {
            sawConst = true;
        } else if (match(TokenKind::KwVolatile)) {
            sawVolatile = true;
        } else if (check(TokenKind::KwTypename)) {
            sawTypename = true;
            advance();
        } else {
            advance();
        }
    }

    QualType qt;
    if (match(TokenKind::KwDecltype)
        || (check(TokenKind::Identifier)
            && (current().lexeme == "__typeof" || current().lexeme == "__typeof__" || current().lexeme == "typeof"))) {
        if (!check(TokenKind::LParen)) {
            advance();
        }
        if (!expect(TokenKind::LParen, "(")) {
            return false;
        }
        if (match(TokenKind::KwAuto)) {
            if (!expect(TokenKind::RParen, ")")) {
                return false;
            }
            outType.base = BaseTypeKind::Auto;
            qt = context_.types().getAutoType(true);
        } else {
            const bool startsWithParen = check(TokenKind::LParen);
            Expr* expr = parseCommaExpression();
            const bool endsWithParen = (cursor_ > 0 && tokens_[cursor_ - 1].kind == TokenKind::RParen);
            if (expr == nullptr || !expect(TokenKind::RParen, ")")) {
                return false;
            }
            if (dynamic_cast<NullLiteralExpr*>(expr) != nullptr) {
                outType.base = BaseTypeKind::NullPtr;
                qt = context_.types().getBuiltin(BuiltinTypeKind::NullPtr);
            } else {
                outType.base = BaseTypeKind::Int64;
                outType.decltypeExpr = expr;
                outType.isDecltypeParenthesized = startsWithParen && endsWithParen
                    && (dynamic_cast<const DeclRefExpr*>(expr) != nullptr
                        || dynamic_cast<const QualifiedRefExpr*>(expr) != nullptr
                        || dynamic_cast<const MemberExpr*>(expr) != nullptr);
                qt = context_.types().getDecltypeType("expr", context_.types().getBuiltin(BuiltinTypeKind::Long));
            }
        }
    } else if (check(TokenKind::Identifier) && current().lexeme == "__underlying_type") {
        // [ISO/IEC 14882:2024 §21.3.7.7] Parse __underlying_type(Enum) compiler intrinsic type specifier.
        advance();
        Type innerType;
        if (!expect(TokenKind::LParen, "(") || !parseTypeId(innerType) || !expect(TokenKind::RParen, ")")) {
            return false;
        }
        outType.base = BaseTypeKind::Struct;
        outType.isUnderlyingType = true;
        outType.structName = "__underlying_type";
        outType.templateArgs = { innerType };
        outType.hasTemplateArgs = true;
        qt = context_.types().getTemplateSpecType(
            outType.structName, { context_.types().internLegacyType(innerType) }, "", true);
    } else if (match(TokenKind::KwStruct) || match(TokenKind::KwClass)
        || match(TokenKind::KwUnion) || match(TokenKind::KwEnum)) {
        // [ISO/IEC 14882:2024 §6.5.5 / §9.2.9.4] Qualified and template elaborated type specifiers.
        const TokenKind tagKind = tokens_[cursor_ - 1].kind;
        if (!check(TokenKind::Identifier) && !check(TokenKind::ColonColon)) {
            reportError(DiagnosticId::ExpectedType, current().location, current().lexeme);
            return false;
        }
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> scopeArgs;
        std::vector<bool> scopeHasArgs;
        std::string name;
        std::vector<Type> tArgs;
        bool hasArgs = false;
        if (!parseQualifiedName(scopes, scopeArgs, name, tArgs, &hasArgs, &scopeHasArgs)) {
            return false;
        }
        std::string full;
        for (size_t i = 0; i < scopes.size(); ++i) {
            if (i > 0) {
                full.append("::");
            }
            full.append(scopes[i]);
        }
        outType.base = (tagKind == TokenKind::KwEnum) ? BaseTypeKind::Enum : BaseTypeKind::Struct;
        outType.elaboratedTag = (tagKind == TokenKind::KwEnum)
            ? 3u
            : ((tagKind == TokenKind::KwUnion) ? 2u : 1u);
        if (!hasArgs && tArgs.empty() && !scopeArgs.empty()
            && (!scopeArgs.back().empty() || (!scopeHasArgs.empty() && scopeHasArgs.back()))) {
            outType.structName = full;
            outType.templateArgs = std::move(scopeArgs.back());
            outType.hasTemplateArgs = true;
            outType.memberTypeName = name;
        } else {
            if (!full.empty()) {
                full.append("::");
            }
            full.append(name);
            if (scopes.empty()) {
                for (auto it = localTypeScopes_.rbegin(); it != localTypeScopes_.rend(); ++it) {
                    if (const auto lit = it->find(name); lit != it->end()) {
                        full = lit->second;
                        break;
                    }
                }
            }
            outType.structName = full;
            outType.templateArgs = std::move(tArgs);
            outType.hasTemplateArgs = hasArgs;
        }
        if (tagKind == TokenKind::KwEnum) {
            qt = context_.types().getEnumType(outType.structName);
        } else if (outType.hasTemplateArgs || !outType.templateArgs.empty() || !outType.memberTypeName.empty()) {
            std::vector<QualType> qArgs;
            qArgs.reserve(outType.templateArgs.size());
            for (const Type& arg : outType.templateArgs) {
                qArgs.push_back(context_.types().internLegacyType(arg));
            }
            qt = context_.types().getTemplateSpecType(
                outType.structName, std::move(qArgs), outType.memberTypeName, outType.hasTemplateArgs);
        } else {
            qt = context_.types().getRecordType(outType.structName);
        }
    } else {
        while (check(TokenKind::KwSigned) || check(TokenKind::KwUnsigned) || check(TokenKind::KwShort)
            || check(TokenKind::KwLong) || check(TokenKind::KwInt) || check(TokenKind::KwChar)
            || check(TokenKind::KwChar8) || check(TokenKind::KwChar16) || check(TokenKind::KwChar32)
            || check(TokenKind::KwWchar) || check(TokenKind::KwBool) || check(TokenKind::KwFloat)
            || check(TokenKind::KwDouble) || check(TokenKind::KwVoid)
            || (check(TokenKind::Identifier)
                && (current().lexeme == "__complex__" || current().lexeme == "_Complex"
                    || current().lexeme == "__int128" || current().lexeme == "__int128_t"
                    || current().lexeme == "__uint128_t"))) {
            if (match(TokenKind::KwSigned)) {
                sawSigned = true;
            } else if (match(TokenKind::KwUnsigned)) {
                sawUnsigned = true;
            } else if (match(TokenKind::KwShort)) {
                sawShort = true;
            } else if (match(TokenKind::KwLong)) {
                ++longCount;
            } else if (match(TokenKind::KwInt)) {
                sawInt = true;
            } else if (match(TokenKind::KwChar)) {
                sawChar = true;
            } else if (match(TokenKind::KwChar8)) {
                sawChar8 = true;
            } else if (match(TokenKind::KwChar16)) {
                sawChar16 = true;
            } else if (match(TokenKind::KwChar32)) {
                sawChar32 = true;
            } else if (match(TokenKind::KwWchar)) {
                sawWchar = true;
            } else if (match(TokenKind::KwBool)) {
                sawBool = true;
            } else if (match(TokenKind::KwFloat)) {
                sawFloat = true;
            } else if (match(TokenKind::KwDouble)) {
                sawDouble = true;
            } else if (match(TokenKind::KwVoid)) {
                sawVoid = true;
            } else if (check(TokenKind::Identifier)
                && (current().lexeme == "__int128" || current().lexeme == "__int128_t"
                    || current().lexeme == "__uint128_t")) {
                sawInt128 = true;
                if (current().lexeme == "__uint128_t") {
                    sawUnsigned = true;
                }
                advance();
            } else if (check(TokenKind::Identifier)
                && (current().lexeme == "__complex__" || current().lexeme == "_Complex")) {
                advance();
            }
        }

        if (sawVoid) {
            outType.base = BaseTypeKind::Void;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Void);
        } else if (match(TokenKind::KwAuto)) {
            outType.base = BaseTypeKind::Auto;
            qt = context_.types().getAutoType(false);
        } else if ((check(TokenKind::Identifier)
                       || (check(TokenKind::ColonColon) && peekToken(1).kind == TokenKind::Identifier))
                && [&]() -> bool {
                       const size_t saved = cursor_;
                       const bool savedPendingGreater = pendingRightAngle_;
                       const bool oldProbe = silentProbe_;
                       silentProbe_ = true;
                       std::vector<std::string> cScopes;
                       std::vector<std::vector<Type>> cScopeArgs;
                       std::string cName;
                       std::vector<Type> cArgs;
                       const SourceLocation cLoc = current().location;
                       std::string cFull;
                       bool matchedConceptAuto = false;
                       if (parseQualifiedName(cScopes, cScopeArgs, cName, cArgs) && check(TokenKind::KwAuto)) {
                           for (size_t i = 0; i < cScopes.size(); ++i) {
                               if (i > 0) {
                                   cFull.append("::");
                               }
                               cFull.append(cScopes[i]);
                           }
                           if (!cFull.empty()) {
                               cFull.append("::");
                           }
                           cFull.append(cName);
                           if (isKnownConceptName(cName) || isKnownConceptName(cFull)) {
                               advance(); // 'auto'
                               matchedConceptAuto = true;
                               outType.base = BaseTypeKind::Auto;
                               qt = context_.types().getAutoType(false);
                               if (outPlaceholderConstraint != nullptr) {
                                   auto* qref = context_.create<QualifiedRefExpr>();
                                   qref->location = cLoc;
                                   qref->scopes = std::move(cScopes);
                                   qref->scopeTemplateArgs = std::move(cScopeArgs);
                                   qref->name = std::move(cName);
                                   qref->templateArgs = std::move(cArgs);
                                   *outPlaceholderConstraint = qref;
                               }
                           }
                       }
                       silentProbe_ = oldProbe;
                       if (!matchedConceptAuto) {
                           cursor_ = saved;
                           pendingRightAngle_ = savedPendingGreater;
                       }
                       return matchedConceptAuto;
                   }()) {
        } else if (sawBool) {
            outType.base = BaseTypeKind::Bool;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Bool);
        } else if (sawFloat) {
            outType.base = BaseTypeKind::Float32;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Float32);
        } else if (sawDouble && longCount > 0) {
            outType.base = BaseTypeKind::LongDouble;
            qt = context_.types().getBuiltin(BuiltinTypeKind::LongDouble);
        } else if (sawDouble) {
            outType.base = BaseTypeKind::Float64;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Float64);
        } else if (sawChar8) {
            outType.base = BaseTypeKind::Char8;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Char8);
        } else if (sawChar16) {
            outType.base = BaseTypeKind::Char16;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Char16);
        } else if (sawChar32) {
            outType.base = BaseTypeKind::Char32;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Char32);
        } else if (sawWchar) {
            outType.base = BaseTypeKind::Wchar;
            qt = context_.types().getBuiltin(BuiltinTypeKind::Wchar);
        } else if (sawChar) {
            outType.base = sawUnsigned ? BaseTypeKind::UInt8 : BaseTypeKind::Int8;
            qt = context_.types().getBuiltin(
                sawUnsigned ? BuiltinTypeKind::UnsignedChar : (sawSigned ? BuiltinTypeKind::SignedChar : BuiltinTypeKind::Char));
        } else if (sawShort) {
            outType.base = sawUnsigned ? BaseTypeKind::UInt16 : BaseTypeKind::Int16;
            qt = context_.types().getBuiltin(sawUnsigned ? BuiltinTypeKind::UShort : BuiltinTypeKind::Short);
        } else if (sawInt128) {
            outType.base = sawUnsigned ? BaseTypeKind::UInt64 : BaseTypeKind::Int64;
            outType.isLongLong = true;
            qt = context_.types().getBuiltin(sawUnsigned ? BuiltinTypeKind::ULongLong : BuiltinTypeKind::LongLong);
        } else if (longCount > 0) {
            outType.base = sawUnsigned ? BaseTypeKind::UInt64 : BaseTypeKind::Int64;
            outType.isLongLong = (longCount >= 2);
            if (longCount >= 2) {
                qt = context_.types().getBuiltin(sawUnsigned ? BuiltinTypeKind::ULongLong : BuiltinTypeKind::LongLong);
            } else {
                qt = context_.types().getBuiltin(sawUnsigned ? BuiltinTypeKind::ULong : BuiltinTypeKind::Long);
            }
        } else if (sawSigned || sawUnsigned || sawInt) {
            outType.base = sawUnsigned ? BaseTypeKind::UInt32 : BaseTypeKind::Int32;
            qt = context_.types().getBuiltin(sawUnsigned ? BuiltinTypeKind::UInt : BuiltinTypeKind::Int);
        } else if ((check(TokenKind::Identifier)
                       && (sawTypename || insideTemplateHeader_ || peekToken(1).kind == TokenKind::ColonColon
                           || isKnownTypeName(current().lexeme)))
            || (check(TokenKind::ColonColon) && peekToken(1).kind == TokenKind::Identifier)) {
            std::vector<std::string> scopes;
            std::vector<std::vector<Type>> scopeArgs;
            std::vector<bool> scopeHasArgs;
            std::string name;
            std::vector<Type> tArgs;
            bool hasArgs = false;
            if (!parseQualifiedName(scopes, scopeArgs, name, tArgs, &hasArgs, &scopeHasArgs)) {
                return false;
            }
            std::string full;
            for (size_t i = 0; i < scopes.size(); ++i) {
                if (i > 0) {
                    full.append("::");
                }
                full.append(scopes[i]);
            }
            outType.base = BaseTypeKind::Struct;
            if (!hasArgs && tArgs.empty() && !scopeArgs.empty()
                && (!scopeArgs.back().empty() || (!scopeHasArgs.empty() && scopeHasArgs.back()))) {
                outType.structName = full;
                outType.templateArgs = std::move(scopeArgs.back());
                outType.hasTemplateArgs = true;
                outType.memberTypeName = name;
            } else {
                if (!full.empty()) {
                    full.append("::");
                }
                full.append(name);
                if (scopes.empty()) {
                    for (auto it = localTypeScopes_.rbegin(); it != localTypeScopes_.rend(); ++it) {
                        if (const auto lit = it->find(name); lit != it->end()) {
                            full = lit->second;
                            break;
                        }
                    }
                }
                outType.structName = full;
                outType.templateArgs = std::move(tArgs);
                outType.hasTemplateArgs = hasArgs;
            }
            if (outType.hasTemplateArgs || !outType.templateArgs.empty() || !outType.memberTypeName.empty()) {
                std::vector<QualType> qArgs;
                qArgs.reserve(outType.templateArgs.size());
                for (const Type& arg : outType.templateArgs) {
                    qArgs.push_back(context_.types().internLegacyType(arg));
                }
                qt = context_.types().getTemplateSpecType(
                    outType.structName, std::move(qArgs), outType.memberTypeName, outType.hasTemplateArgs);
            } else {
                qt = context_.types().getRecordType(outType.structName);
            }
        } else {
            reportError(DiagnosticId::ExpectedType, current().location, current().lexeme);
            return false;
        }
    }

    while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile)) {
        if (match(TokenKind::KwConst)) {
            sawConst = true;
        } else if (match(TokenKind::KwVolatile)) {
            sawVolatile = true;
        }
    }
    qt.quals = CVQualifiers { sawConst, sawVolatile };

    while (match(TokenKind::Star)) {
        if (outType.pointerDepth == 0) {
            outType.isPointeeConst = sawConst;
            outType.isPointeeVolatile = sawVolatile;
            sawConst = false;
            sawVolatile = false;
        }
        qt = context_.types().getPointerTo(qt);
        ++outType.pointerDepth;
        bool ptrConst = false;
        bool ptrVolatile = false;
        while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile)
            || (check(TokenKind::Identifier)
                && (current().lexeme == "__restrict" || current().lexeme == "__restrict__"
                    || current().lexeme == "restrict"))) {
            if (match(TokenKind::KwConst)) {
                sawConst = true;
                ptrConst = true;
            } else if (match(TokenKind::KwVolatile)) {
                sawVolatile = true;
                ptrVolatile = true;
            } else {
                advance();
            }
        }
        qt.quals = CVQualifiers { ptrConst, ptrVolatile };
    }

    const bool sawRvalueRef = match(TokenKind::AmpAmp);
    if (sawRvalueRef || match(TokenKind::Amp)) {
        if (outType.pointerDepth == 0) {
            outType.isPointeeConst = sawConst;
            outType.isPointeeVolatile = sawVolatile;
            sawConst = false;
            sawVolatile = false;
        }
        outType.isReference = true;
        outType.isRvalueRef = sawRvalueRef;
        qt = sawRvalueRef ? context_.types().getRValueRefTo(qt) : context_.types().getLValueRefTo(qt);
    }

    outType.isConst = sawConst;
    outType.isVolatile = sawVolatile;
    outType.canonicalType = qt;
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

bool Parser::parseDeclarator(
    std::string& outName,
    std::vector<DeclaratorChunk>& outChunks,
    bool allowName,
    bool allowAbstract,
    bool allowFuncSuffix,
    bool* outVariadic)
{
    outName.clear();
    outChunks.clear();
    if (outVariadic != nullptr) {
        *outVariadic = false;
    }

    std::vector<DeclaratorChunk> prefixChunks;

    auto tryConsumeMemberPointer = [&]() -> bool {
        if (!check(TokenKind::Identifier) && !check(TokenKind::ColonColon)) {
            return false;
        }
        const size_t saved = cursor_;
        match(TokenKind::ColonColon);
        std::string cls;
        while (check(TokenKind::Identifier)) {
            if (!cls.empty()) {
                cls.append("::");
            }
            cls.append(advance().lexeme);
            if (!match(TokenKind::ColonColon)) {
                cursor_ = saved;
                return false;
            }
            if (match(TokenKind::Star)) {
                DeclaratorChunk mp;
                mp.kind = DeclaratorChunkKind::MemberPointer;
                mp.memberClass = std::move(cls);
                while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile)) {
                    if (match(TokenKind::KwConst)) {
                        mp.quals.isConst = true;
                    } else if (match(TokenKind::KwVolatile)) {
                        mp.quals.isVolatile = true;
                    }
                }
                prefixChunks.push_back(std::move(mp));
                return true;
            }
        }
        cursor_ = saved;
        return false;
    };

    while (true) {
        if (check(TokenKind::KwAttribute)
            || (check(TokenKind::LBracket) && peekToken(1).kind == TokenKind::LBracket)) {
            bool dummyPacked = false;
            parseAttributes(dummyPacked);
            continue;
        }
        if (match(TokenKind::Star)) {
            DeclaratorChunk ptr;
            ptr.kind = DeclaratorChunkKind::Pointer;
            while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile)) {
                if (match(TokenKind::KwConst)) {
                    ptr.quals.isConst = true;
                } else if (match(TokenKind::KwVolatile)) {
                    ptr.quals.isVolatile = true;
                }
            }
            prefixChunks.push_back(std::move(ptr));
            continue;
        }
        if (match(TokenKind::AmpAmp)) {
            DeclaratorChunk rref;
            rref.kind = DeclaratorChunkKind::RValueRef;
            prefixChunks.push_back(std::move(rref));
            continue;
        }
        if (match(TokenKind::Amp)) {
            DeclaratorChunk lref;
            lref.kind = DeclaratorChunkKind::LValueRef;
            prefixChunks.push_back(std::move(lref));
            continue;
        }
        if (tryConsumeMemberPointer()) {
            continue;
        }
        break;
    }

    auto looksLikeGroupedDeclarator = [&]() -> bool {
        if (!check(TokenKind::LParen)) {
            return false;
        }
        const TokenKind next1 = peekToken(1).kind;
        if (next1 == TokenKind::Star || next1 == TokenKind::Amp || next1 == TokenKind::AmpAmp
            || next1 == TokenKind::LParen || next1 == TokenKind::KwAttribute) {
            return true;
        }
        const size_t saved = cursor_;
        advance(); // '('
        bool isMemPtr = false;
        match(TokenKind::ColonColon);
        while (check(TokenKind::Identifier)) {
            advance();
            if (!match(TokenKind::ColonColon)) {
                break;
            }
            if (check(TokenKind::Star)) {
                isMemPtr = true;
                break;
            }
        }
        cursor_ = saved;
        return isMemPtr;
    };

    std::vector<DeclaratorChunk> innerChunks;
    bool hasGrouped = false;
    if (looksLikeGroupedDeclarator()) {
        hasGrouped = true;
        advance(); // '('
        if (!parseDeclarator(outName, innerChunks, allowName, allowAbstract, true, outVariadic)) {
            return false;
        }
        if (!expect(TokenKind::RParen, ")")) {
            return false;
        }
    } else if (allowName) {
        if (check(TokenKind::Identifier) && current().lexeme == "operator") {
            if (!parseOperatorName(outName)) {
                return false;
            }
        } else if (check(TokenKind::Identifier)) {
            const size_t savedQual = cursor_;
            std::string qualName = advance().lexeme;
            auto consumeScopeTemplateArgs = [&]() -> bool {
                if (!check(TokenKind::Less)) {
                    return false;
                }
                const size_t savedArgs = cursor_;
                std::string argText;
                int depth = 0;
                while (!check(TokenKind::EndOfFile)) {
                    const Token tok = advance();
                    argText.append(tok.lexeme);
                    if (tok.kind == TokenKind::Less) {
                        ++depth;
                    } else if (tok.kind == TokenKind::Greater) {
                        if (--depth <= 0) {
                            if (check(TokenKind::ColonColon)) {
                                qualName.append(argText);
                                return true;
                            }
                            break;
                        }
                    } else if (tok.kind == TokenKind::ShiftRight) {
                        depth -= 2;
                        if (depth <= 0) {
                            if (check(TokenKind::ColonColon)) {
                                qualName.append(argText);
                                return true;
                            }
                            break;
                        }
                    } else if (tok.kind == TokenKind::Semicolon || tok.kind == TokenKind::LBrace || tok.kind == TokenKind::RBrace) {
                        break;
                    }
                }
                cursor_ = savedArgs;
                return false;
            };
            consumeScopeTemplateArgs();
            if (check(TokenKind::ColonColon) && (peekToken(1).kind == TokenKind::Identifier || peekToken(1).kind == TokenKind::Tilde)) {
                bool sawTilde = false;
                while (match(TokenKind::ColonColon)) {
                    if (match(TokenKind::Tilde)) {
                        sawTilde = true;
                    }
                    if (check(TokenKind::Identifier) && current().lexeme == "operator") {
                        std::string opName;
                        if (!parseOperatorName(opName)) {
                            cursor_ = savedQual;
                            outName = advance().lexeme;
                            break;
                        }
                        qualName.append("::");
                        qualName.append(opName);
                        break;
                    }
                    if (!check(TokenKind::Identifier)) {
                        break;
                    }
                    qualName.append("::");
                    if (sawTilde) {
                        qualName.push_back('~');
                        sawTilde = false;
                    }
                    qualName.append(advance().lexeme);
                    consumeScopeTemplateArgs();
                }
                if (check(TokenKind::LParen) || check(TokenKind::Equal) || check(TokenKind::Semicolon)
                    || check(TokenKind::LBrace) || check(TokenKind::LBracket) || check(TokenKind::Less)) {
                    outName = std::move(qualName);
                } else {
                    cursor_ = savedQual;
                    outName = advance().lexeme;
                }
            } else {
                outName = std::move(qualName);
            }
        } else if (!allowAbstract) {
            reportError(DiagnosticId::ExpectedToken, current().location, "declarator identifier");
            return false;
        }
    }

    std::vector<DeclaratorChunk> postfixChunks;
    const bool enableFuncSuffix = allowFuncSuffix || hasGrouped;
    while (true) {
        if (check(TokenKind::LBracket) && peekToken(1).kind == TokenKind::LBracket) {
            break;
        }
        if (match(TokenKind::LBracket)) {
            DeclaratorChunk arr;
            arr.kind = DeclaratorChunkKind::Array;
            if (!check(TokenKind::RBracket)) {
                if (check(TokenKind::IntLiteral) && peekToken(1).kind == TokenKind::RBracket) {
                    arr.arrayLength = static_cast<uint64_t>(advance().intValue);
                } else if (check(TokenKind::Identifier) && peekToken(1).kind == TokenKind::RBracket) {
                    arr.arrayLengthParam = advance().lexeme;
                } else {
                    Expr* lenExpr = parseExpression();
                    if (lenExpr == nullptr) {
                        return false;
                    }
                    arr.arrayLengthExpr = lenExpr;
                    if (const auto* il = dynamic_cast<const IntLiteralExpr*>(lenExpr)) {
                        arr.arrayLength = static_cast<uint64_t>(il->value);
                    }
                }
            }
            if (!expect(TokenKind::RBracket, "]")) {
                return false;
            }
            postfixChunks.push_back(std::move(arr));
            continue;
        }
        if (enableFuncSuffix && check(TokenKind::LParen)) {
            const size_t savedFn = cursor_;
            const bool oldProbe = silentProbe_;
            if (allowName) {
                silentProbe_ = true;
            }
            advance(); // '('
            DeclaratorChunk fn;
            fn.kind = DeclaratorChunkKind::Function;
            const bool okParams = parseParamList(fn.params, true, true, &fn.isVariadic);
            silentProbe_ = oldProbe;
            if (!okParams) {
                if (allowName) {
                    cursor_ = savedFn;
                    break;
                }
                return false;
            }
            while (check(TokenKind::KwConst) || check(TokenKind::KwVolatile) || check(TokenKind::KwNoexcept)
                || check(TokenKind::KwThrow) || check(TokenKind::Amp) || check(TokenKind::AmpAmp)) {
                if (match(TokenKind::KwConst)) {
                    fn.quals.isConst = true;
                } else if (match(TokenKind::KwVolatile)) {
                    fn.quals.isVolatile = true;
                } else if (check(TokenKind::KwNoexcept) || check(TokenKind::KwThrow)) {
                    if (!parseNoexceptSpecifier(fn.isNoexcept, &fn.noexceptExpr)) {
                        return false;
                    }
                } else if (match(TokenKind::AmpAmp)) {
                    fn.refQual = RefQualifier::RValue;
                } else if (match(TokenKind::Amp)) {
                    fn.refQual = RefQualifier::LValue;
                }
            }
            if (match(TokenKind::Arrow)) {
                fn.hasTrailingReturn = true;
                if (!parseTypeId(fn.trailingReturn)) {
                    return false;
                }
            }
            postfixChunks.push_back(std::move(fn));
            continue;
        }
        break;
    }

    for (const DeclaratorChunk& pc : prefixChunks) {
        outChunks.push_back(pc);
    }
    for (auto it = postfixChunks.rbegin(); it != postfixChunks.rend(); ++it) {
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
            if (baseType.pointerDepth == 0) {
                baseType.isPointeeConst = baseType.isConst;
                baseType.isPointeeVolatile = baseType.isVolatile;
            }
            qt = context_.types().getPointerTo(qt, ch.quals);
            ++baseType.pointerDepth;
            baseType.isReference = false;
            baseType.isRvalueRef = false;
            baseType.isConst = ch.quals.isConst;
            baseType.isVolatile = ch.quals.isVolatile;
            break;
        case DeclaratorChunkKind::LValueRef:
            qt = context_.types().getLValueRefTo(qt);
            baseType.isReference = true;
            baseType.isRvalueRef = false;
            break;
        case DeclaratorChunkKind::RValueRef:
            qt = context_.types().getRValueRefTo(qt);
            baseType.isReference = true;
            baseType.isRvalueRef = true;
            break;
        case DeclaratorChunkKind::MemberPointer: {
            const QualType clsQt = context_.types().getRecordType(ch.memberClass);
            qt = context_.types().getMemberPointerTo(clsQt, qt, ch.quals);
            baseType.base = BaseTypeKind::MemberPointer;
            baseType.structName = ch.memberClass;
            baseType.isConst = ch.quals.isConst;
            baseType.isVolatile = ch.quals.isVolatile;
            break;
        }
        case DeclaratorChunkKind::Array:
            qt = context_.types().getArrayOf(qt, ch.arrayLength, ch.arrayLengthParam);
            baseType.arrayLength = ch.arrayLength;
            baseType.isUnboundedArray = (ch.arrayLength == 0 && ch.arrayLengthParam.empty() && ch.arrayLengthExpr == nullptr);
            baseType.arrayLengthParam = ch.arrayLengthParam;
            baseType.arrayLengthExpr = ch.arrayLengthExpr;
            break;
        case DeclaratorChunkKind::Function: {
            QualType retQt = qt;
            if (ch.hasTrailingReturn) {
                retQt = ch.trailingReturn.canonicalType.isValid()
                    ? ch.trailingReturn.canonicalType
                    : context_.types().internLegacyType(ch.trailingReturn);
            }
            std::vector<QualType> pQts;
            pQts.reserve(ch.params.size());
            for (const ParamDecl& p : ch.params) {
                QualType pqt = p.richType.canonicalType.isValid()
                    ? p.richType.canonicalType
                    : context_.types().internLegacyType(p.richType);
                if ((p.isPackExpansion || p.richType.isPackExpansion)
                    && context_.types().kindOf(pqt) != TypeNodeKind::PackExpansion) {
                    pqt = context_.types().getPackExpansionType(pqt);
                }
                pQts.push_back(pqt);
            }
            qt = context_.types().getFunctionType(retQt, std::move(pQts), ch.isVariadic, ch.isNoexcept, ch.quals, ch.refQual);
            baseType.base = BaseTypeKind::Function;
            baseType.pointerDepth = 0;
            baseType.isReference = false;
            baseType.isRvalueRef = false;
            baseType.isPointeeConst = false;
            baseType.isPointeeVolatile = false;
            baseType.isConst = false;
            baseType.isVolatile = false;
            break;
        }
        }
    }
    baseType.canonicalType = qt;
}

bool Parser::parseQualifiedName(
    std::vector<std::string>& outScopes,
    std::vector<std::vector<Type>>& outScopeArgs,
    std::string& outName,
    std::vector<Type>& outArgs,
    bool* outHasArgs,
    std::vector<bool>* outScopeHasArgs)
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

    match(TokenKind::ColonColon);

    if (!check(TokenKind::Identifier)) {
        reportError(DiagnosticId::ExpectedToken, current().location, "identifier");
        return false;
    }

    std::string segName;
    if (check(TokenKind::Identifier) && current().lexeme == "operator") {
        if (!parseOperatorName(segName)) {
            return false;
        }
    } else {
        segName = advance().lexeme;
    }
    std::vector<Type> segArgs;
    bool segHasArgs = false;

    auto hasTopLevelLogicalOp = [](const Expr* e) -> bool {
        const auto* bin = dynamic_cast<const BinaryExpr*>(e);
        return bin != nullptr && (bin->op == BinaryOp::LogicalAnd || bin->op == BinaryOp::LogicalOr);
    };

    auto maybeParseTemplateArgs = [&](std::vector<Type>& dstArgs, bool& outHadArgs, bool& outUsedExprArg) -> bool {
        outHadArgs = false;
        outUsedExprArg = false;
        if (!check(TokenKind::Less)) {
            return true;
        }
        const size_t saved = cursor_;
        const bool savedPendingGreater = pendingRightAngle_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        advance(); // '<'
        if (matchTemplateGreater()) {
            silentProbe_ = oldProbe;
            outHadArgs = true;
            return true;
        }
        struct ScopedBoolFlag {
            bool& flag;
            bool savedVal;
            ScopedBoolFlag(bool& f, bool v)
                : flag(f)
                , savedVal(f)
            {
                flag = v;
            }
            ~ScopedBoolFlag()
            {
                flag = savedVal;
            }
        };
        auto atArgBoundary = [&]() -> bool {
            return check(TokenKind::Comma) || check(TokenKind::Greater)
                || check(TokenKind::ShiftRight) || check(TokenKind::Ellipsis) || pendingRightAngle_;
        };
        while (true) {
            const size_t argStart = cursor_;
            const bool argPending = pendingRightAngle_;
            Type arg;
            bool parsedArg = false;
            // Support simple integer/boolean non-type template arguments (`true`, `false`, `123`) when not part of a larger expression.
            if (check(TokenKind::KwTrue) || check(TokenKind::KwFalse) || check(TokenKind::IntLiteral)) {
                const Token tok = advance();
                if (atArgBoundary()) {
                    arg.base = BaseTypeKind::TemplateParam;
                    arg.structName = (tok.kind == TokenKind::KwTrue)
                        ? "true"
                        : (tok.kind == TokenKind::KwFalse ? "false" : std::to_string(tok.intValue));
                    parsedArg = true;
                } else {
                    cursor_ = argStart;
                    pendingRightAngle_ = argPending;
                }
            }
            if (!parsedArg && parseTypeId(arg) && atArgBoundary()) {
                parsedArg = true;
            }
            if (!parsedArg) {
                cursor_ = argStart;
                pendingRightAngle_ = argPending;
                arg = Type { };
                Expr* nttp = nullptr;
                {
                    ScopedBoolFlag tmplExprGuard(parsingTemplateArgExpr_, true);
                    nttp = parseLogicalOr();
                }
                if (nttp == nullptr || !atArgBoundary()) {
                    cursor_ = saved;
                    pendingRightAngle_ = savedPendingGreater;
                    dstArgs.clear();
                    silentProbe_ = oldProbe;
                    return false;
                }
                arg.base = BaseTypeKind::TemplateParam;
                arg.nonTypeExpr = nttp;
                outUsedExprArg = true;
            }
            if (match(TokenKind::Ellipsis)) {
                arg.isPackExpansion = true;
            }
            dstArgs.push_back(std::move(arg));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!matchTemplateGreater()) {
            cursor_ = saved;
            pendingRightAngle_ = savedPendingGreater;
            dstArgs.clear();
            silentProbe_ = oldProbe;
            return false;
        }
        silentProbe_ = oldProbe;
        outHadArgs = true;
        return true;
    };

    auto tryAttachSegmentArgs = [&](const std::string& name, std::vector<Type>& dstArgs, bool& dstHasArgs, bool forceTemplate = false) {
        if (!check(TokenKind::Less)) {
            return;
        }
        const size_t saved = cursor_;
        const bool savedPendingGreater = pendingRightAngle_;
        std::vector<Type> candidateArgs;
        bool candHadArgs = false;
        bool usedExprArg = false;
        const bool isKnownSeg = forceTemplate
            || isKnownTypeName(name)
            || isKnownConceptName(name)
            || isKnownFuncTemplateName(name);
        const bool okTemplateArgs = maybeParseTemplateArgs(candidateArgs, candHadArgs, usedExprArg);
        const bool hasLogicalTop = usedExprArg
            && std::any_of(candidateArgs.begin(), candidateArgs.end(), [&](const Type& a) {
                   return a.nonTypeExpr != nullptr && hasTopLevelLogicalOp(a.nonTypeExpr);
               });
        // Reject `x < y || z > 36` misparsed as a template-id when a comparison RHS follows '>'.
        const bool isBinaryCompareLookalike = hasLogicalTop
            && !forceTemplate
            && !check(TokenKind::ColonColon)
            && (check(TokenKind::IntLiteral) || check(TokenKind::FloatLiteral)
                || check(TokenKind::StringLiteral) || check(TokenKind::CharLiteral)
                || check(TokenKind::KwTrue) || check(TokenKind::KwFalse)
                || check(TokenKind::LParen));
        const bool followOk = !isBinaryCompareLookalike
            && (forceTemplate
                || check(TokenKind::ColonColon)
                || isKnownSeg
                || (usedExprArg
                        ? (!hasLogicalTop && check(TokenKind::LParen))
                        : (check(TokenKind::LParen) || check(TokenKind::Identifier) || check(TokenKind::KwAuto)
                              || check(TokenKind::Star) || check(TokenKind::Amp) || check(TokenKind::AmpAmp)
                              || check(TokenKind::Ellipsis) || check(TokenKind::Comma) || check(TokenKind::Greater)
                              || check(TokenKind::ShiftRight) || check(TokenKind::RParen) || check(TokenKind::Semicolon)
                              || check(TokenKind::PipePipe) || check(TokenKind::Question)
                              || check(TokenKind::Colon) || check(TokenKind::EqualEqual) || check(TokenKind::BangEqual)
                              || check(TokenKind::LBrace))));
        if (okTemplateArgs && followOk) {
            dstArgs = std::move(candidateArgs);
            dstHasArgs = candHadArgs;
        } else {
            cursor_ = saved;
            pendingRightAngle_ = savedPendingGreater;
        }
    };

    tryAttachSegmentArgs(segName, segArgs, segHasArgs, false);

    while (match(TokenKind::ColonColon)) {
        outScopes.push_back(std::move(segName));
        outScopeArgs.push_back(std::move(segArgs));
        if (outScopeHasArgs != nullptr) {
            outScopeHasArgs->push_back(segHasArgs);
        }
        segArgs.clear();
        segHasArgs = false;
        const bool hasTemplateKw = match(TokenKind::KwTemplate);
        if (check(TokenKind::Identifier) && current().lexeme == "operator") {
            if (!parseOperatorName(segName)) {
                return false;
            }
        } else if (check(TokenKind::Identifier)) {
            segName = advance().lexeme;
        } else {
            reportError(DiagnosticId::ExpectedToken, current().location, "qualified identifier");
            return false;
        }
        tryAttachSegmentArgs(segName, segArgs, segHasArgs, hasTemplateKw);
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
    if (match(TokenKind::LBracket)) {
        if (!expect(TokenKind::RBracket, "]")) {
            return false;
        }
        outName = "operator[]";
        return true;
    }
    if (match(TokenKind::LParen)) {
        if (!expect(TokenKind::RParen, ")")) {
            return false;
        }
        outName = "operator()";
        return true;
    }
    if (match(TokenKind::Arrow)) {
        outName = "operator->";
        return true;
    }
    if (match(TokenKind::PlusPlus)) {
        outName = "operator++";
        return true;
    }
    if (match(TokenKind::MinusMinus)) {
        outName = "operator--";
        return true;
    }
    if (match(TokenKind::PlusEqual)) {
        outName = "operator+=";
        return true;
    }
    if (match(TokenKind::MinusEqual)) {
        outName = "operator-=";
        return true;
    }
    if (match(TokenKind::StarEqual)) {
        outName = "operator*=";
        return true;
    }
    if (match(TokenKind::SlashEqual)) {
        outName = "operator/=";
        return true;
    }
    if (match(TokenKind::PercentEqual)) {
        outName = "operator%=";
        return true;
    }
    if (match(TokenKind::EqualEqual)) {
        outName = "operator==";
        return true;
    }
    if (match(TokenKind::Equal)) {
        outName = "operator=";
        return true;
    }
    if (match(TokenKind::BangEqual)) {
        outName = "operator!=";
        return true;
    }
    if (match(TokenKind::Bang)) {
        outName = "operator!";
        return true;
    }
    if (match(TokenKind::LessEqual)) {
        outName = "operator<=";
        return true;
    }
    if (match(TokenKind::Less)) {
        outName = "operator<";
        return true;
    }
    if (match(TokenKind::GreaterEqual)) {
        outName = "operator>=";
        return true;
    }
    if (match(TokenKind::Greater)) {
        outName = "operator>";
        return true;
    }
    if (match(TokenKind::Plus)) {
        outName = "operator+";
        return true;
    }
    if (match(TokenKind::Minus)) {
        outName = "operator-";
        return true;
    }
    if (match(TokenKind::Star)) {
        outName = "operator*";
        return true;
    }
    if (match(TokenKind::Slash)) {
        outName = "operator/";
        return true;
    }
    if (match(TokenKind::Percent)) {
        outName = "operator%";
        return true;
    }
    if (match(TokenKind::Spaceship)) {
        outName = "operator<=>";
        return true;
    }
    if (match(TokenKind::ArrowStar)) {
        outName = "operator->*";
        return true;
    }
    if (match(TokenKind::Tilde)) {
        outName = "operator~";
        return true;
    }
    if (match(TokenKind::AmpEqual)) {
        outName = "operator&=";
        return true;
    }
    if (match(TokenKind::AmpAmp)) {
        outName = "operator&&";
        return true;
    }
    if (match(TokenKind::Amp)) {
        outName = "operator&";
        return true;
    }
    if (match(TokenKind::PipeEqual)) {
        outName = "operator|=";
        return true;
    }
    if (match(TokenKind::PipePipe)) {
        outName = "operator||";
        return true;
    }
    if (match(TokenKind::Pipe)) {
        outName = "operator|";
        return true;
    }
    if (match(TokenKind::CaretEqual)) {
        outName = "operator^=";
        return true;
    }
    if (match(TokenKind::Caret)) {
        outName = "operator^";
        return true;
    }
    if (match(TokenKind::ShiftLeftEqual)) {
        outName = "operator<<=";
        return true;
    }
    if (match(TokenKind::ShiftLeft)) {
        outName = "operator<<";
        return true;
    }
    if (match(TokenKind::ShiftRightEqual)) {
        outName = "operator>>=";
        return true;
    }
    if (match(TokenKind::ShiftRight)) {
        outName = "operator>>";
        return true;
    }
    if (match(TokenKind::Comma)) {
        outName = "operator,";
        return true;
    }
    if (match(TokenKind::KwNew)) {
        if (match(TokenKind::LBracket)) {
            if (!expect(TokenKind::RBracket, "]")) {
                return false;
            }
            outName = "operator new[]";
            return true;
        }
        outName = "operator new";
        return true;
    }
    if (match(TokenKind::KwDelete)) {
        if (match(TokenKind::LBracket)) {
            if (!expect(TokenKind::RBracket, "]")) {
                return false;
            }
            outName = "operator delete[]";
            return true;
        }
        outName = "operator delete";
        return true;
    }
    if (check(TokenKind::StringLiteral)) {
        // [ISO/IEC 14882:2024 §12.6] User-defined literal operator name.
        const Token tok = advance();
        if (!tok.lexeme.empty()) {
            reportError(DiagnosticId::ExpectedToken, tok.location, "empty string literal \"\"");
            return false;
        }
        if (!tok.udlSuffix.empty()) {
            outName = "operator\"\"" + tok.udlSuffix;
            return true;
        }
        if (check(TokenKind::Identifier)) {
            outName = "operator\"\"" + advance().lexeme;
            return true;
        }
        reportError(DiagnosticId::ExpectedToken, current().location, "literal suffix identifier");
        return false;
    }
    {
        // [ISO/IEC 14882:2024 §11.4.8.3] Fallback to conversion-function-id (e.g. operator int).
        const size_t savedConv = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        Type convT;
        const bool okConv = parseType(convT);
        silentProbe_ = oldProbe;
        if (okConv) {
            outName = "operator " + (convT.canonicalType.isValid() ? context_.types().formatType(convT.canonicalType) : convT.structName);
            return true;
        }
        cursor_ = savedConv;
    }
    reportError(DiagnosticId::ExpectedToken, current().location, "operator symbol");
    return false;
}

} // namespace compiler
