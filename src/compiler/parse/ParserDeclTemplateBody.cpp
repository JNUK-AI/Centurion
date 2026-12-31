/**
 * @file ParserDeclTemplateBody.cpp
 * @brief C++23 template constructors, template bodies, explicit instantiations, and struct headers.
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

struct ParserDeclTplBodyLocalTag { };

size_t skipBalancedTokenParens(const std::vector<compiler::lex::Token>& tokens, size_t idx)
{
    if ((idx >= tokens.size()) || (tokens[idx].kind != compiler::lex::TokenKind::LParen)) {
        return idx;
    }
    int depth = 1;
    ++idx;
    while ((idx < tokens.size()) && (depth > 0)) {
        if (tokens[idx].kind == compiler::lex::TokenKind::LParen) {
            ++depth;
        } else if (tokens[idx].kind == compiler::lex::TokenKind::RParen) {
            --depth;
        } else {
            // Non-parenthesis token inside balanced attribute/alignas skip.
        }
        ++idx;
    }
    return idx;
}

bool isStructForwardDeclKeyword(compiler::lex::TokenKind tk)
{
    return (tk == compiler::lex::TokenKind::KwStruct) || (tk == compiler::lex::TokenKind::KwClass)
        || (tk == compiler::lex::TokenKind::KwUnion) || (tk == compiler::lex::TokenKind::KwEnum);
}

void pushUniqueNestedName(
    std::vector<std::string>& forwardNestedTypes, const std::string& tname, std::vector<std::string>& outToPush)
{
    if (std::find(forwardNestedTypes.begin(), forwardNestedTypes.end(), tname) == forwardNestedTypes.end()) {
        forwardNestedTypes.push_back(tname);
        outToPush.push_back(tname);
    }
}

void collectNestedTagName(const std::vector<compiler::lex::Token>& tokens, size_t scan, compiler::lex::TokenKind tk,
    std::vector<std::string>& forwardNestedTypes, std::vector<std::string>& outToPush)
{
    size_t nameIdx = scan + 1u;
    while (nameIdx < tokens.size()) {
        const compiler::lex::TokenKind nk = tokens[nameIdx].kind;
        if ((nk == compiler::lex::TokenKind::KwAlignas) || (nk == compiler::lex::TokenKind::KwAttribute)) {
            nameIdx = skipBalancedTokenParens(tokens, nameIdx + 1u);
            continue;
        }
        if ((tk == compiler::lex::TokenKind::KwEnum)
            && ((nk == compiler::lex::TokenKind::KwClass) || (nk == compiler::lex::TokenKind::KwStruct))) {
            ++nameIdx;
            continue;
        }
        break;
    }
    if ((nameIdx < tokens.size()) && (tokens[nameIdx].kind == compiler::lex::TokenKind::Identifier)) {
        pushUniqueNestedName(forwardNestedTypes, tokens[nameIdx].lexeme, outToPush);
    }
}

void registerTemplateDecl(Parser&, TranslationUnit* tu, TemplateDecl* tmpl, StructDecl* sd, bool isExported)
{
    tmpl->name               = sd->name;
    tmpl->qualifiedName      = sd->qualifiedName;
    tmpl->isExported         = isExported;
    sd->isExported           = isExported;
    tmpl->templatedStruct    = sd;
    tmpl->specializationArgs = sd->templateSpecArgs;
    if (!tmpl->specializationArgs.empty() && !tmpl->isExplicitSpecialization) {
        tmpl->isPartialSpecialization = true;
    }
    tu->templates.push_back(tmpl);
}

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserDeclTplBodyLocalTag> {
    static bool consumeMemInitTemplateArgs(Parser& p, std::string& memberName)
    {
        if (!p.check(compiler::lex::TokenKind::Less)) {
            return true;
        }
        int depth = 0;
        while (!p.check(compiler::lex::TokenKind::EndOfFile)) {
            const compiler::lex::Token tok = p.advance();
            memberName.append(tok.lexeme);
            if (tok.kind == compiler::lex::TokenKind::Less) {
                ++depth;
            } else if (tok.kind == compiler::lex::TokenKind::Greater) {
                if (--depth <= 0) {
                    return true;
                }
            } else if (tok.kind == compiler::lex::TokenKind::ShiftRight) {
                depth -= 2;
                if (depth <= 0) {
                    return true;
                }
            } else {
                // Non-angle token inside mem-initializer template arguments.
            }
        }
        return false;
    }

    static bool parseCtorMemberInit(Parser& p, FunctionDecl* ctor)
    {
        if (!p.check(compiler::lex::TokenKind::Identifier)) {
            return false;
        }
        MemberInit init;
        init.memberName = p.advance().lexeme;
        // [ISO/IEC 14882:2024 §11.9.3] Allow qualified and template-id base-class names in mem-initialiser-id.
        if (!consumeMemInitTemplateArgs(p, init.memberName)) {
            return false;
        }
        while (p.match(compiler::lex::TokenKind::ColonColon)) {
            if (!p.check(compiler::lex::TokenKind::Identifier)) {
                return false;
            }
            init.memberName.append("::");
            init.memberName.append(p.advance().lexeme);
            if (!consumeMemInitTemplateArgs(p, init.memberName)) {
                return false;
            }
        }
        const bool isBraced = p.match(compiler::lex::TokenKind::LBrace);
        if (!isBraced && !p.expect(compiler::lex::TokenKind::LParen, "(")) {
            return false;
        }
        const compiler::lex::TokenKind closeKind
            = isBraced ? compiler::lex::TokenKind::RBrace : compiler::lex::TokenKind::RParen;
        const char* closeDetail = isBraced ? "}" : ")";
        if (!p.check(closeKind) && !parseMemInitArgList(p, init)) {
            return false;
        }
        if (!p.expect(closeKind, closeDetail)) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::Ellipsis)) {
            init.isPackExpansion = true;
        }
        if (init.args.empty()) {
            auto* zeroLit     = p.context_.create<IntLiteralExpr>();
            zeroLit->location = p.current().location;
            zeroLit->value    = 0;
            init.value        = zeroLit;
        } else {
            init.value = init.args[0];
        }
        ctor->memberInits.push_back(std::move(init));
        return true;
    }

    static bool parseMemInitArgList(Parser& p, MemberInit& init)
    {
        while (true) {
            Expr* arg = p.parseExpression();
            if (arg == nullptr) {
                return false;
            }
            // [ISO/IEC 14882:2024 §13.7.4] Wrap pack-expanded mem-initialiser argument for expandExprList.
            if (p.match(compiler::lex::TokenKind::Ellipsis)) {
                auto* pe     = p.context_.create<PackExpansionExpr>();
                pe->location = arg->location;
                pe->pattern  = arg;
                arg          = pe;
            }
            init.args.push_back(arg);
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        return true;
    }

    static bool parseCtorMemberInitList(Parser& p, FunctionDecl* ctor)
    {
        while (true) {
            if (!parseCtorMemberInit(p, ctor)) {
                return false;
            }
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        return true;
    }

    static bool parseTemplateCtor(Parser& p, TranslationUnit* tu, TemplateDecl* tmpl, const TemplateDeclSpecs& specs)
    {
        auto* ctor           = p.context_.create<FunctionDecl>();
        ctor->location       = p.current().location;
        ctor->name           = p.advance().lexeme;
        ctor->qualifiedName  = p.qualifyName(ctor->name);
        ctor->returnRichType = Type::fromTypeKind(TypeKind::Void);
        ctor->returnType     = TypeKind::Void;
        ctor->isConstructor  = true;
        ctor->isMemberMethod = true;
        ctor->isInline       = specs.isInline;
        ctor->isConstexpr    = specs.isConstexpr;
        ctor->isConsteval    = specs.isConsteval;
        // [class.conv.ctor] Conversion checks need the constructor template specifier.
        // @satisfies REQ-CPP23-13.7-01-L09
        ctor->isExplicit      = specs.isExplicitConv;
        ctor->explicitCond    = specs.explicitConvCond;
        ctor->scopeNamespaces = tmpl->scopeNamespaces;
        if (!p.expect(compiler::lex::TokenKind::LParen, "(") || !p.parseParamList(ctor->params, false, true)) {
            return false;
        }
        if ((p.check(compiler::lex::TokenKind::KwNoexcept) || p.check(compiler::lex::TokenKind::KwThrow))
            && !p.parseNoexceptSpecifier(ctor->isNoexcept)) {
            return false;
        }
        // [ISO/IEC 14882:2024 §11.4.5] Support trailing requires-clause on member template constructors.
        if (p.match(compiler::lex::TokenKind::KwRequires)) {
            ScopedBoolGuard reqGuard(p.inRequiresClause_, true);
            ctor->requiresClause = p.parseLogicalOr();
            if (ctor->requiresClause == nullptr) {
                return false;
            }
        }
        if (p.match(compiler::lex::TokenKind::Colon) && !parseCtorMemberInitList(p, ctor)) {
            return false;
        }
        if (!p.parseFunctionBodyOrEnding(ctor, true, false)) {
            return false;
        }
        ctor->requiresClause = tmpl->requiresClause;
        tmpl->name           = ctor->name;
        tmpl->qualifiedName  = ctor->qualifiedName;
        tmpl->isExported     = p.parsingExport_;
        ctor->isExported     = p.parsingExport_;
        applyTemplateFlagsToFunc(ctor, specs);
        tmpl->templatedFunction = ctor;
        tu->templates.push_back(tmpl);
        return true;
    }

    static bool finalizeTemplateScratch(Parser& p, TranslationUnit* tu, TemplateDecl* tmpl,
        const TemplateDeclSpecs& specs, Expr*& implicitConstraint, TranslationUnit& scratch)
    {
        if (!scratch.functions.empty()) {
            FunctionDecl* fn     = scratch.functions[0];
            TemplateDecl* abbrev = p.tryBuildAbbreviatedTemplate(fn);
            if (abbrev != nullptr) {
                for (TemplateParam& ap : abbrev->params) {
                    tmpl->params.push_back(std::move(ap));
                }
                appendConstraintBinary(p.context_, implicitConstraint, abbrev->requiresClause);
            }
            if (fn->requiresClause != nullptr) {
                appendConstraintBinary(p.context_, implicitConstraint, fn->requiresClause);
            }
            fn->requiresClause   = implicitConstraint;
            tmpl->requiresClause = implicitConstraint;
            tmpl->name           = fn->name;
            tmpl->qualifiedName  = fn->qualifiedName;
            tmpl->isExported     = p.parsingExport_;
            fn->isExported       = p.parsingExport_;
            applyTemplateFlagsToFunc(fn, specs);
            tmpl->templatedFunction = fn;
            if (detail::attachTemplateOperator(tu, tmpl, fn)) {
                return true;
            }
            tu->templates.push_back(tmpl);
            p.addKnownFuncTemplateName(fn->name);
            return true;
        }
        if (!scratch.globals.empty()) {
            GlobalVarDecl* gv             = scratch.globals[0];
            gv->isConstinit               = gv->isConstinit || specs.isConstinit;
            gv->isThreadLocal             = gv->isThreadLocal || specs.isThreadLocal;
            tmpl->name                    = gv->name;
            tmpl->qualifiedName           = gv->qualifiedName;
            tmpl->isExported              = p.parsingExport_;
            gv->isExported                = p.parsingExport_;
            tmpl->isPartialSpecialization = !tmpl->isExplicitSpecialization && !tmpl->specializationArgs.empty();
            tmpl->templatedVar            = gv;
            tu->templates.push_back(tmpl);
            p.pushKnownTypeName(tmpl->name);
            p.pushKnownTypeName(tmpl->qualifiedName);
            return true;
        }
        return false;
    }

    static bool tryParseTemplateLeadingEntity(Parser& p, TranslationUnit* tu, TemplateDecl* tmpl,
        const compiler::diag::SourceLocation& startLoc, bool& handled)
    {
        if (p.match(compiler::lex::TokenKind::KwFriend)) {
            tmpl->isFriend = true;
            if (p.match(compiler::lex::TokenKind::KwStruct) || p.match(compiler::lex::TokenKind::KwClass)
                || p.match(compiler::lex::TokenKind::KwUnion)) {
                handled = true;
                std::vector<std::string> scopes;
                std::vector<std::vector<Type>> scopeArgs;
                std::string fName;
                std::vector<Type> fArgs;
                if (!p.parseQualifiedName(scopes, scopeArgs, fName, fArgs)
                    || !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
                    return false;
                }
                tmpl->name          = fName;
                tmpl->qualifiedName = p.qualifyName(fName);
                tu->templates.push_back(tmpl);
                return true;
            }
        }
        if (p.match(compiler::lex::TokenKind::KwConcept)) {
            handled = true;
            return detail::parseConceptDecl(p, tu, tmpl, startLoc);
        }
        if (tmpl->isExplicitSpecialization && p.check(compiler::lex::TokenKind::KwEnum)) {
            handled = true;
            return detail::parseExplicitEnumSpec(p, tu);
        }
        return true;
    }

    static bool tryParseTemplateTypeEntity(Parser& p, TranslationUnit* tu, TemplateDecl* tmpl, bool& handled)
    {
        if (isTagKeyword(p.current().kind)) {
            handled            = true;
            const bool isClass = p.check(compiler::lex::TokenKind::KwClass);
            const bool isUnion = p.check(compiler::lex::TokenKind::KwUnion);
            StructDecl* sd     = p.parseStructDecl(isClass, isUnion);
            if (sd == nullptr) {
                return false;
            }
            registerTemplateDecl(p, tu, tmpl, sd, p.parsingExport_);
            p.pushKnownTypeName(tmpl->name);
            p.pushKnownTypeName(tmpl->qualifiedName);
            return true;
        }
        if (p.check(compiler::lex::TokenKind::KwUsing)) {
            handled              = true;
            TypeAliasDecl* alias = nullptr;
            if (!p.parseUsingDeclOrAlias(nullptr, true, &alias, nullptr) || (alias == nullptr)) {
                return false;
            }
            tmpl->name           = alias->name;
            tmpl->qualifiedName  = alias->qualifiedName;
            tmpl->templatedAlias = alias;
            tu->templates.push_back(tmpl);
            p.pushKnownTypeName(tmpl->name);
            p.pushKnownTypeName(tmpl->qualifiedName);
            return true;
        }
        return true;
    }

    static bool parseStructSpecArgList(Parser& p, std::vector<Type>& outArgs)
    {
        while (!p.check(compiler::lex::TokenKind::Greater) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
            Type argType;
            if (p.check(compiler::lex::TokenKind::KwTrue) || p.check(compiler::lex::TokenKind::KwFalse)
                || p.check(compiler::lex::TokenKind::IntLiteral)) {
                const compiler::lex::Token tok = p.advance();
                argType.base                   = BaseTypeKind::TemplateParam;
                if (tok.kind == compiler::lex::TokenKind::KwTrue) {
                    argType.structName = "true";
                } else if (tok.kind == compiler::lex::TokenKind::KwFalse) {
                    argType.structName = "false";
                } else {
                    argType.structName = std::to_string(tok.intValue);
                }
            } else if (!p.parseTypeId(argType)) {
                return false;
            } else {
                // Parsed type argument.
            }
            if (p.match(compiler::lex::TokenKind::Ellipsis)) {
                argType.isPackExpansion = true;
            }
            outArgs.push_back(std::move(argType));
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        return p.expectTemplateGreater();
    }

    static bool parseStructHeaderName(
        Parser& p, StructDecl* sd, bool isClass, bool isUnion, std::string& qualPrefix, bool& hasLeadingColons)
    {
        hasLeadingColons = p.match(compiler::lex::TokenKind::ColonColon);
        while (p.check(compiler::lex::TokenKind::Identifier)
            && (p.peekToken(1).kind == compiler::lex::TokenKind::ColonColon)) {
            qualPrefix.append(p.advance().lexeme);
            qualPrefix.append("::");
            p.advance();
        }
        if (p.check(compiler::lex::TokenKind::Identifier)) {
            sd->name = p.advance().lexeme;
        } else if (!hasLeadingColons && qualPrefix.empty() && p.check(compiler::lex::TokenKind::LBrace)) {
            sd->name = "__anon_record_" + std::to_string(p.anonRecordCounter_++);
        } else {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location,
                isUnion ? "union name" : (isClass ? "class name" : "struct name"));
            return false;
        }
        if (p.match(compiler::lex::TokenKind::Less) && !parseStructSpecArgList(p, sd->templateSpecArgs)) {
            return false;
        }
        // [ISO/IEC 14882:2024 §13.7.3] Support out-of-line nested class definitions like Outer<T>::Inner.
        while (p.match(compiler::lex::TokenKind::ColonColon)) {
            qualPrefix.append(sd->name);
            qualPrefix.append("::");
            sd->templateSpecArgs.clear();
            if (!p.check(compiler::lex::TokenKind::Identifier)) {
                p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "nested class name");
                return false;
            }
            sd->name = p.advance().lexeme;
            if (p.match(compiler::lex::TokenKind::Less) && !parseStructSpecArgList(p, sd->templateSpecArgs)) {
                return false;
            }
        }
        return true;
    }

    static bool parseStructBaseList(Parser& p, StructDecl* sd, bool isClass)
    {
        while (true) {
            BaseClassSpec baseSpec;
            baseSpec.access = isClass ? AccessSpecifier::Private : AccessSpecifier::Public;
            while (p.check(compiler::lex::TokenKind::KwPublic) || p.check(compiler::lex::TokenKind::KwProtected)
                || p.check(compiler::lex::TokenKind::KwPrivate) || p.check(compiler::lex::TokenKind::KwVirtual)) {
                if (p.match(compiler::lex::TokenKind::KwPublic)) {
                    baseSpec.access = AccessSpecifier::Public;
                } else if (p.match(compiler::lex::TokenKind::KwProtected)) {
                    baseSpec.access = AccessSpecifier::Protected;
                } else if (p.match(compiler::lex::TokenKind::KwPrivate)) {
                    baseSpec.access = AccessSpecifier::Private;
                } else if (p.match(compiler::lex::TokenKind::KwVirtual)) {
                    baseSpec.isVirtual = true;
                } else {
                    // No action required for other base specifier tokens.
                }
            }
            Type baseType;
            if (!p.parseType(baseType)) {
                return false;
            }
            baseSpec.baseName = baseType.structName;
            baseSpec.baseType = std::move(baseType);
            if (p.match(compiler::lex::TokenKind::Ellipsis)) {
                baseSpec.isPackExpansion = true;
            }
            sd->bases.push_back(std::move(baseSpec));
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        if (!sd->bases.empty()) {
            sd->baseStructName = sd->bases[0].baseName;
        }
        return true;
    }

    static void preRegisterNestedTypes(Parser& p, std::vector<std::string>& forwardNestedTypes)
    {
        // [ISO/IEC 14882:2024 §11.4.1] Pre-register nested type names for complete-class visibility.
        std::vector<std::string> toPush;
        int braceDepth = 0;
        for (size_t scan = p.cursor_; scan < p.tokens_.size(); ++scan) {
            const compiler::lex::TokenKind tk = p.tokens_[scan].kind;
            if (tk == compiler::lex::TokenKind::LBrace) {
                ++braceDepth;
                continue;
            }
            if (tk == compiler::lex::TokenKind::RBrace) {
                if (braceDepth == 0) {
                    break;
                }
                --braceDepth;
                continue;
            }
            if (braceDepth != 0) {
                continue;
            }
            if (isStructForwardDeclKeyword(tk)) {
                collectNestedTagName(p.tokens_, scan, tk, forwardNestedTypes, toPush);
                continue;
            }
            const bool isUsingAlias = (tk == compiler::lex::TokenKind::KwUsing) && ((scan + 2u) < p.tokens_.size())
                && (p.tokens_[scan + 1u].kind == compiler::lex::TokenKind::Identifier)
                && (p.tokens_[scan + 2u].kind == compiler::lex::TokenKind::Equal);
            if (isUsingAlias) {
                pushUniqueNestedName(forwardNestedTypes, p.tokens_[scan + 1u].lexeme, toPush);
            }
        }
        for (const std::string& tname : toPush) {
            p.pushKnownTypeName(tname);
        }
    }

    static bool parseNestedRecordMember(
        Parser& p, StructDecl* sd, const std::string& baseName, AccessSpecifier currentAccess, bool& handled)
    {
        if (!isTagKeyword(p.current().kind)) {
            return true;
        }
        const bool nestedIsClass = p.check(compiler::lex::TokenKind::KwClass);
        const bool nestedIsUnion = p.check(compiler::lex::TokenKind::KwUnion);
        const size_t saved       = p.cursor_;
        p.advance();
        bool dummyPacked = false;
        p.parseAttributes(dummyPacked);
        uint64_t dummyAlign = 0;
        if (p.check(compiler::lex::TokenKind::KwAlignas) && !p.parseAlignas(dummyAlign)) {
            handled = true;
            return false;
        }
        const bool isDef = p.check(compiler::lex::TokenKind::LBrace)
            || (p.check(compiler::lex::TokenKind::Identifier) && isNestedTagFollow(p.peekToken(1).kind));
        p.cursor_ = saved;
        if (!isDef) {
            return true;
        }
        handled = true;
        return finishNestedRecordMember(p, sd, baseName, currentAccess, nestedIsClass, nestedIsUnion);
    }

    static bool finishNestedRecordMember(Parser& p, StructDecl* sd, const std::string& baseName,
        AccessSpecifier currentAccess, bool nestedIsClass, bool nestedIsUnion)
    {
        p.namespaceStack_.push_back(baseName);
        StructDecl* nested = p.parseStructDecl(nestedIsClass, nestedIsUnion, false);
        p.namespaceStack_.pop_back();
        if (nested == nullptr) {
            return false;
        }
        nested->isExported = p.parsingExport_;
        p.pendingStructs_.push_back(nested);
        // [ISO/IEC 14882:2024 §11.5.2] Anonymous/inline union or struct contributes a field.
        if (p.check(compiler::lex::TokenKind::Identifier)) {
            StructField namedInline;
            namedInline.name               = p.advance().lexeme;
            namedInline.type.base          = BaseTypeKind::Struct;
            namedInline.type.structName    = nested->qualifiedName;
            namedInline.type.canonicalType = p.context_.types().getRecordType(nested->qualifiedName);
            namedInline.access             = currentAccess;
            while (p.match(compiler::lex::TokenKind::LBracket)) {
                if (p.check(compiler::lex::TokenKind::IntLiteral)) {
                    namedInline.type.arrayLength = static_cast<uint64_t>(p.advance().intValue);
                }
                if (!p.expect(compiler::lex::TokenKind::RBracket, "]")) {
                    return false;
                }
            }
            if (!p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
                return false;
            }
            sd->fields.push_back(std::move(namedInline));
            return true;
        }
        if (!nested->isForwardDecl && !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return false;
        }
        if (nested->name.starts_with("__anon_record_")) {
            StructField anonField;
            anonField.type.base          = BaseTypeKind::Struct;
            anonField.type.structName    = nested->qualifiedName;
            anonField.type.canonicalType = p.context_.types().getRecordType(nested->qualifiedName);
            anonField.access             = currentAccess;
            sd->fields.push_back(std::move(anonField));
        }
        return true;
    }

    static bool parseTemplateDeclBody(Parser& p, TranslationUnit* tu, TemplateDecl* tmpl,
        const compiler::diag::SourceLocation& startLoc, const std::string& enclosingStructName,
        std::vector<std::string>& localTypeNames, Expr*& implicitConstraint)
    {
        if (p.match(compiler::lex::TokenKind::KwRequires)) {
            Expr* reqClause = p.parseLogicalOr();
            if (reqClause == nullptr) {
                return false;
            }
            appendConstraintBinary(p.context_, implicitConstraint, reqClause);
        }
        tmpl->requiresClause = implicitConstraint;
        TemplateDeclSpecs specs;
        bool ignoredPacked = false;
        p.parseAttributes(
            ignoredPacked, nullptr, &specs.isWeak, &specs.isNoReturn, &specs.isNoDiscard, &specs.isDeprecated);
        if (!detail::parseChainedTemplateHeads(p, tmpl, localTypeNames, implicitConstraint, specs)) {
            return false;
        }
        bool handled      = false;
        const bool okLead = tryParseTemplateLeadingEntity(p, tu, tmpl, startLoc, handled);
        if (handled) {
            return okLead;
        }
        const bool okType = tryParseTemplateTypeEntity(p, tu, tmpl, handled);
        if (handled) {
            return okType;
        }
        return parseTemplateValueOrFunc(p, tu, tmpl, enclosingStructName, specs, implicitConstraint);
    }

    static bool parseTemplateValueOrFunc(Parser& p, TranslationUnit* tu, TemplateDecl* tmpl,
        const std::string& enclosingStructName, TemplateDeclSpecs& specs, Expr*& implicitConstraint)
    {
        bool handled = false;
        if (enclosingStructName.empty()) {
            const bool okGuide = detail::tryParseTemplatedDeductionGuide(p, tu, tmpl, handled);
            if (handled) {
                return okGuide;
            }
        }
        while (isTemplateDeclSpecStart(p.current().kind, !enclosingStructName.empty())) {
            if (!detail::stepTemplateDeclSpec(p, specs)) {
                return false;
            }
        }
        const bool okConv
            = detail::tryParseTemplateConvOp(p, tu, tmpl, enclosingStructName, specs, implicitConstraint, handled);
        if (handled) {
            return okConv;
        }
        if (!enclosingStructName.empty() && p.check(compiler::lex::TokenKind::Identifier)
            && (p.current().lexeme == enclosingStructName)
            && (p.peekToken(1).kind == compiler::lex::TokenKind::LParen)) {
            return parseTemplateCtor(p, tu, tmpl, specs);
        }
        TranslationUnit scratch;
        if (!p.parseFunctionOrGlobal(&scratch, LinkageKind::CPlusPlus, specs.isStatic, specs.isInline,
                specs.isConstexpr, false, specs.isConsteval, &tmpl->specializationArgs)) {
            return false;
        }
        return finalizeTemplateScratch(p, tu, tmpl, specs, implicitConstraint, scratch);
    }
};

namespace detail {

// clean-allow: CC-002 (pre-existing ParserAccess helper signature)
bool parseStructHeaderName(
    Parser& p, StructDecl* sd, bool isClass, bool isUnion, std::string& qualPrefix, bool& hasLeadingColons)
{
    return ParserAccess<ParserDeclTplBodyLocalTag>::parseStructHeaderName(
        p, sd, isClass, isUnion, qualPrefix, hasLeadingColons);
}

// clean-allow: CC-002 (pre-existing ParserAccess helper signature)
bool parseTemplateDeclBody(Parser& p, TranslationUnit* tu, TemplateDecl* tmpl,
    const compiler::diag::SourceLocation& startLoc, const std::string& enclosingStructName,
    std::vector<std::string>& localTypeNames, Expr*& implicitConstraint)
{
    return ParserAccess<ParserDeclTplBodyLocalTag>::parseTemplateDeclBody(
        p, tu, tmpl, startLoc, enclosingStructName, localTypeNames, implicitConstraint);
}

bool parseCtorMemberInitList(Parser& p, FunctionDecl* ctor)
{
    return ParserAccess<ParserDeclTplBodyLocalTag>::parseCtorMemberInitList(p, ctor);
}

bool parseNestedRecordMember(
    Parser& p, StructDecl* sd, const std::string& baseName, AccessSpecifier currentAccess, bool& handled)
{
    return ParserAccess<ParserDeclTplBodyLocalTag>::parseNestedRecordMember(p, sd, baseName, currentAccess, handled);
}

bool parseStructBaseList(Parser& p, StructDecl* sd, bool isClass)
{
    return ParserAccess<ParserDeclTplBodyLocalTag>::parseStructBaseList(p, sd, isClass);
}

void preRegisterNestedTypes(Parser& p, std::vector<std::string>& forwardNestedTypes)
{
    ParserAccess<ParserDeclTplBodyLocalTag>::preRegisterNestedTypes(p, forwardNestedTypes);
}

} // namespace detail

/// @endcond

} // namespace compiler::parse
