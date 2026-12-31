/**
 * @file ParserDeclMember.cpp
 * @brief C++23 class member templates, constructors, destructors, operators, methods, and fields.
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

struct ParserDeclMemberLocalTag { };

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserDeclMemberLocalTag> {
    static bool parseMemberTemplateDecl(Parser& p, StructDecl* sd, const std::string& baseName)
    {
        TranslationUnit scratchTu;
        if (!p.parseTemplateDecl(&scratchTu, baseName)) {
            return false;
        }
        for (TemplateDecl* td : scratchTu.templates) {
            if (td->isFriend) {
                sd->friendDecls.push_back(td->name);
                if ((td->templatedFunction != nullptr) && !td->templatedFunction->isDeclarationOnly) {
                    td->templatedFunction->ownerStruct.clear();
                    td->templatedFunction->isMemberMethod = false;
                    td->templatedFunction->qualifiedName  = p.qualifyName(td->templatedFunction->name);
                    td->qualifiedName                     = td->templatedFunction->qualifiedName;
                    p.pendingTemplates_.push_back(td);
                }
                continue;
            }
            // [ISO/IEC 14882:2024 §13.9.4] Scope member templates of specialisations separately.
            const std::string ownerKey = sd->templateSpecArgs.empty()
                ? sd->qualifiedName
                : (sd->qualifiedName + "<__spec_" + std::to_string(sd->location.offset) + ">");
            attachMemberTemplateOwner(td, ownerKey);
            p.pendingTemplates_.push_back(td);
        }
        return true;
    }

    static void attachMemberTemplateOwner(TemplateDecl* td, const std::string& ownerKey)
    {
        td->scopeNamespaces.push_back(ownerKey);
        if (td->templatedFunction != nullptr) {
            td->templatedFunction->ownerStruct    = ownerKey;
            td->templatedFunction->qualifiedName  = td->templatedFunction->isConstructor
                 ? (ownerKey + "::__ctor")
                 : (ownerKey + "::" + td->templatedFunction->name);
            td->qualifiedName                     = td->templatedFunction->qualifiedName;
            td->templatedFunction->isMemberMethod = !td->templatedFunction->isStatic;
            if (!td->templatedFunction->params.empty() && td->templatedFunction->params[0].isExplicitObject) {
                td->templatedFunction->isMemberMethod = true;
            }
            return;
        }
        td->qualifiedName = ownerKey + "::" + td->name;
        if (td->templatedStruct != nullptr) {
            td->templatedStruct->qualifiedName = td->qualifiedName;
        }
        if (td->templatedAlias != nullptr) {
            td->templatedAlias->qualifiedName = td->qualifiedName;
        }
    }

    static bool stepMemberSpec(Parser& p, MemberSpecs& specs)
    {
        if (p.match(compiler::lex::TokenKind::KwFriend)) {
            specs.isFriend = true;
        } else if (p.match(compiler::lex::TokenKind::KwStatic)) {
            specs.isStatic = true;
        } else if (p.match(compiler::lex::TokenKind::KwConstexpr)) {
            specs.isConstexpr = true;
        } else if (p.match(compiler::lex::TokenKind::KwConsteval)) {
            specs.isConsteval = true;
        } else if (p.match(compiler::lex::TokenKind::KwConstinit)) {
            specs.isConstinit = true;
        } else if (p.match(compiler::lex::TokenKind::KwThreadLocal)) {
            specs.isThreadLocal = true;
        } else if (p.match(compiler::lex::TokenKind::KwInline)) {
            specs.isInline = true;
        } else if (p.match(compiler::lex::TokenKind::KwVirtual)) {
            specs.isVirtual = true;
        } else if (p.match(compiler::lex::TokenKind::KwMutable)) {
            specs.isMutable = true;
        } else if (p.check(compiler::lex::TokenKind::KwAlignas)) {
            return p.parseAlignas(specs.alignBytes);
        } else if (p.match(compiler::lex::TokenKind::KwExplicit)) {
            specs.isExplicit = true;
            if (p.match(compiler::lex::TokenKind::LParen)) {
                specs.explicitCond = p.parseExpression();
                return (specs.explicitCond != nullptr) && p.expect(compiler::lex::TokenKind::RParen, ")");
            }
        } else {
            // No action required.
        }
        return true;
    }

    static bool parseMemberSpecLoop(Parser& p, MemberSpecs& specs, MemberAttrs& attrs)
    {
        p.parseAttributes(attrs.ignoredPacked, &attrs.noUnique, &attrs.isWeak, &attrs.isNoReturn, &attrs.isNoDiscard,
            &attrs.isDeprecated);
        while (tokenIn(p.current().kind, kMemberSpecKeywords.data(), kMemberSpecKeywords.size())) {
            if (!stepMemberSpec(p, specs)) {
                return false;
            }
            p.parseAttributes(attrs.ignoredPacked, &attrs.noUnique, &attrs.isWeak, &attrs.isNoReturn,
                &attrs.isNoDiscard, &attrs.isDeprecated);
        }
        return true;
    }

    static bool tryParseMemberFriend(Parser& p, StructDecl* sd, const std::string& baseName, bool& handled)
    {
        if (p.match(compiler::lex::TokenKind::KwClass) || p.match(compiler::lex::TokenKind::KwStruct)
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
            sd->friendDecls.push_back(std::move(fName));
            return true;
        }
        if (p.check(compiler::lex::TokenKind::Identifier)
            && (p.peekToken(1).kind == compiler::lex::TokenKind::Semicolon)) {
            handled = true;
            sd->friendDecls.push_back(p.advance().lexeme);
            p.advance();
            return true;
        }
        if (p.check(compiler::lex::TokenKind::KwTemplate)) {
            handled = true;
            TranslationUnit scratchTu;
            if (!p.parseTemplateDecl(&scratchTu, baseName)) {
                return false;
            }
            for (TemplateDecl* td : scratchTu.templates) {
                if (td != nullptr) {
                    sd->friendDecls.push_back(td->name);
                }
            }
            return true;
        }
        return true;
    }

    static bool tryParseMemberConvOp(
        Parser& p, StructDecl* sd, AccessSpecifier currentAccess, const MemberSpecs& specs, bool& handled)
    {
        if (!p.check(compiler::lex::TokenKind::Identifier) || (p.current().lexeme != "operator")) {
            return true;
        }
        const size_t savedConv                       = p.cursor_;
        const compiler::diag::SourceLocation convLoc = p.current().location;
        p.advance();
        Type convTarget;
        if (!detail::probeConvOperatorTarget(p, convTarget)) {
            p.cursor_ = savedConv;
            return true;
        }
        handled            = true;
        FunctionDecl* conv = detail::makeConvOpDecl(p, convLoc, convTarget, sd->qualifiedName, p.namespaceStack_);
        conv->isConstexpr  = specs.isConstexpr;
        conv->isConsteval  = specs.isConsteval;
        conv->isInline     = specs.isInline;
        conv->isExplicit   = specs.isExplicit;
        conv->explicitCond = specs.explicitCond;
        conv->access       = currentAccess;
        if (!p.expect(compiler::lex::TokenKind::LParen, "(") || !p.expect(compiler::lex::TokenKind::RParen, ")")
            || !detail::parseConvOpQuals(p, conv)) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::KwRequires)) {
            ScopedBoolGuard reqGuard(p.inRequiresClause_, true);
            conv->requiresClause = p.parseLogicalOr();
            if (conv->requiresClause == nullptr) {
                return false;
            }
        }
        if (!p.parseFunctionBodyOrEnding(conv, true, true)) {
            return false;
        }
        if (!conv->isDeclarationOnly && (conv->body != nullptr)) {
            // [ISO/IEC 14882:2024 §11.4.2/2] Functions defined in a class definition are implicitly inline.
            conv->isInline = true;
        }
        sd->methods.push_back(conv);
        return true;
    }

    static bool parseMemberDtor(Parser& p, StructDecl* sd, const std::string& baseName, AccessSpecifier currentAccess,
        const MemberSpecs& specs, const compiler::diag::SourceLocation& startLoc)
    {
        if (!p.check(compiler::lex::TokenKind::Identifier) || (p.current().lexeme != baseName)) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "~" + baseName);
            return false;
        }
        auto* dtor            = p.context_.create<FunctionDecl>();
        dtor->location        = startLoc;
        dtor->name            = "~" + p.advance().lexeme;
        dtor->qualifiedName   = sd->qualifiedName + "::" + dtor->name;
        dtor->returnRichType  = Type::fromTypeKind(TypeKind::Void);
        dtor->returnType      = TypeKind::Void;
        dtor->isDestructor    = true;
        dtor->isMemberMethod  = true;
        dtor->isVirtual       = specs.isVirtual;
        dtor->isInline        = specs.isInline;
        dtor->isConstexpr     = specs.isConstexpr;
        dtor->ownerStruct     = sd->qualifiedName;
        dtor->access          = currentAccess;
        dtor->scopeNamespaces = p.namespaceStack_;
        dtor->scopeNamespaces.push_back(sd->qualifiedName);
        if (p.pendingNoStackProtector_) {
            dtor->noStackProtector     = true;
            p.pendingNoStackProtector_ = false;
        }
        if (!p.expect(compiler::lex::TokenKind::LParen, "(") || !p.expect(compiler::lex::TokenKind::RParen, ")")
            || !detail::parseConvOpQuals(p, dtor)) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::KwRequires)) {
            // [ISO/IEC 14882:2024 §11.4.4/6] Parse trailing requires clause on destructor.
            ScopedBoolGuard reqGuard(p.inRequiresClause_, true);
            dtor->requiresClause = p.parseLogicalOr();
            if (dtor->requiresClause == nullptr) {
                return false;
            }
        }
        if (!p.parseFunctionBodyOrEnding(dtor, true, true)) {
            return false;
        }
        sd->destructor = dtor;
        if (!dtor->isDeclarationOnly && (dtor->body != nullptr)) {
            dtor->isInline = true;
        }
        sd->methods.push_back(dtor);
        return true;
    }

    static bool parseMemberCtor(Parser& p, StructDecl* sd, AccessSpecifier currentAccess, const MemberSpecs& specs)
    {
        auto* ctor            = p.context_.create<FunctionDecl>();
        ctor->location        = p.current().location;
        ctor->name            = p.advance().lexeme;
        ctor->qualifiedName   = sd->qualifiedName + "::" + ctor->name;
        ctor->returnRichType  = Type::fromTypeKind(TypeKind::Void);
        ctor->returnType      = TypeKind::Void;
        ctor->isConstructor   = true;
        ctor->isConstexpr     = specs.isConstexpr;
        ctor->isConsteval     = specs.isConsteval;
        ctor->isInline        = specs.isInline;
        ctor->isExplicit      = specs.isExplicit;
        ctor->explicitCond    = specs.explicitCond;
        ctor->isMemberMethod  = true;
        ctor->ownerStruct     = sd->qualifiedName;
        ctor->access          = currentAccess;
        ctor->scopeNamespaces = p.namespaceStack_;
        ctor->scopeNamespaces.push_back(sd->qualifiedName);
        if (p.pendingNoStackProtector_) {
            ctor->noStackProtector     = true;
            p.pendingNoStackProtector_ = false;
        }
        if (!p.expect(compiler::lex::TokenKind::LParen, "(") || !p.parseParamList(ctor->params, false)) {
            return false;
        }
        if ((p.check(compiler::lex::TokenKind::KwNoexcept) || p.check(compiler::lex::TokenKind::KwThrow))
            && !p.parseNoexceptSpecifier(ctor->isNoexcept, &ctor->noexceptExpr)) {
            return false;
        }
        // [ISO/IEC 14882:2024 §11.4.5] Support trailing requires-clause on constructors.
        if (p.match(compiler::lex::TokenKind::KwRequires)) {
            ScopedBoolGuard reqGuard(p.inRequiresClause_, true);
            ctor->requiresClause = p.parseLogicalOr();
            if (ctor->requiresClause == nullptr) {
                return false;
            }
        }
        const bool isCtorTry = p.match(compiler::lex::TokenKind::KwTry);
        if (p.match(compiler::lex::TokenKind::Colon) && !detail::parseCtorMemberInitList(p, ctor)) {
            return false;
        }
        if (!p.parseFunctionBodyOrEnding(ctor, true, false)) {
            return false;
        }
        if (isCtorTry) {
            ctor->isFunctionTryBlock = true;
            if (!p.parseCatchClauses(ctor->functionTryCatches)) {
                return false;
            }
        }
        if (!ctor->isDeclarationOnly && (ctor->body != nullptr)) {
            ctor->isInline = true;
        }
        sd->methods.push_back(ctor);
        return true;
    }

    static bool parseFnChunkQuals(Parser& p, Parser::DeclaratorChunk& fnChunk)
    {
        while (isFnChunkQualToken(p.current().kind)) {
            if (p.match(compiler::lex::TokenKind::KwConst)) {
                fnChunk.quals.isConst = true;
            } else if (p.match(compiler::lex::TokenKind::KwVolatile)) {
                fnChunk.quals.isVolatile = true;
            } else if (p.check(compiler::lex::TokenKind::KwNoexcept) || p.check(compiler::lex::TokenKind::KwThrow)) {
                if (!p.parseNoexceptSpecifier(fnChunk.isNoexcept, &fnChunk.noexceptExpr)) {
                    return false;
                }
            } else if (p.match(compiler::lex::TokenKind::AmpAmp)) {
                fnChunk.refQual = RefQualifier::RValue;
            } else if (p.match(compiler::lex::TokenKind::Amp)) {
                fnChunk.refQual = RefQualifier::LValue;
            } else {
                // No action required.
            }
        }
        if (p.match(compiler::lex::TokenKind::Arrow)) {
            fnChunk.hasTrailingReturn = true;
            return p.parseTypeId(fnChunk.trailingReturn);
        }
        return true;
    }

    static bool parseMemberOperatorDeclarator(
        Parser& p, const MemberSpecs& specs, std::string& memberName, std::vector<Parser::DeclaratorChunk>& chunks)
    {
        if (!p.parseOperatorName(memberName)) {
            return false;
        }
        if (!p.match(compiler::lex::TokenKind::LParen)) {
            return true;
        }
        Parser::DeclaratorChunk fnChunk;
        fnChunk.kind = Parser::DeclaratorChunkKind::Function;
        if (!p.parseParamList(fnChunk.params, !specs.isStatic, true, &fnChunk.isVariadic)
            || !parseFnChunkQuals(p, fnChunk)) {
            return false;
        }
        chunks.push_back(std::move(fnChunk));
        return true;
    }

    static FunctionDecl* makeMemberMethodDecl(Parser& p, StructDecl* sd, AccessSpecifier currentAccess,
        const MemberSpecs& specs, const MemberAttrs& attrs, const compiler::diag::SourceLocation& memberLoc,
        const std::string& memberName, const Type& retType, Parser::DeclaratorChunk& fnChunk)
    {
        auto* method           = p.context_.create<FunctionDecl>();
        method->location       = memberLoc;
        method->name           = memberName;
        method->qualifiedName  = specs.isFriend ? p.qualifyName(memberName) : (sd->qualifiedName + "::" + memberName);
        method->returnRichType = retType;
        method->returnType     = retType.toTypeKind();
        method->hasTrailingReturn = fnChunk.hasTrailingReturn;
        method->isStatic          = specs.isStatic;
        method->isConstexpr       = specs.isConstexpr;
        method->isConsteval       = specs.isConsteval;
        method->isInline          = specs.isInline;
        method->isVirtual         = specs.isVirtual;
        method->isExplicit        = specs.isExplicit;
        method->isNoReturn        = attrs.isNoReturn;
        method->isNoDiscard       = attrs.isNoDiscard;
        method->isDeprecated      = attrs.isDeprecated;
        method->isWeak            = attrs.isWeak;
        method->explicitCond      = specs.explicitCond;
        method->isFriend          = specs.isFriend;
        method->isVariadic        = fnChunk.isVariadic;
        method->isMemberMethod    = !specs.isStatic && !specs.isFriend;
        method->isConstMethod     = fnChunk.quals.isConst;
        method->isVolatileMethod  = fnChunk.quals.isVolatile;
        method->isNoexcept        = fnChunk.isNoexcept;
        method->noexceptExpr      = fnChunk.noexceptExpr;
        method->refQualifier      = fnChunk.refQual;
        method->ownerStruct       = sd->qualifiedName;
        method->access            = currentAccess;
        method->scopeNamespaces   = p.namespaceStack_;
        if (specs.isFriend) {
            // [class.friend] Lookup in an inline friend includes the enclosing class.
            // @satisfies REQ-CPP23-6.5-02-L13
            method->scopeNamespaces.push_back(sd->name);
        } else {
            method->scopeNamespaces.push_back(sd->qualifiedName);
        }
        method->params = std::move(fnChunk.params);
        if (!method->params.empty() && method->params[0].isExplicitObject) {
            method->isMemberMethod = true;
        }
        return method;
    }

    static bool finishMemberMethodDecl(Parser& p, StructDecl* sd, AccessSpecifier currentAccess,
        const MemberSpecs& specs, const MemberAttrs& attrs, const compiler::diag::SourceLocation& memberLoc,
        const std::string& memberName, const Type& memberType, std::vector<Parser::DeclaratorChunk>& chunks)
    {
        Parser::DeclaratorChunk fnChunk = std::move(chunks.back());
        chunks.pop_back();
        Type retType = memberType;
        if (fnChunk.hasTrailingReturn) {
            retType = fnChunk.trailingReturn;
        } else if (!chunks.empty()) {
            p.applyDeclaratorChunks(retType, chunks);
        } else {
            // Base member type is the return type.
        }
        FunctionDecl* method
            = makeMemberMethodDecl(p, sd, currentAccess, specs, attrs, memberLoc, memberName, retType, fnChunk);
        while (p.check(compiler::lex::TokenKind::KwOverride) || p.check(compiler::lex::TokenKind::KwFinal)) {
            if (p.match(compiler::lex::TokenKind::KwOverride)) {
                method->isOverride = true;
                method->isVirtual  = true;
            } else if (p.match(compiler::lex::TokenKind::KwFinal)) {
                method->isFinal = true;
            } else {
                // No action required.
            }
        }
        if (p.match(compiler::lex::TokenKind::KwRequires)) {
            ScopedBoolGuard reqGuard(p.inRequiresClause_, true);
            method->requiresClause = p.parseLogicalOr();
            if (method->requiresClause == nullptr) {
                return false;
            }
        }
        bool ignoredPacked = false;
        p.parseAttributes(ignoredPacked, nullptr, &method->isWeak);
        if (p.pendingNoStackProtector_) {
            method->noStackProtector   = true;
            p.pendingNoStackProtector_ = false;
        }
        if (!p.parseFunctionBodyOrEnding(method, true, !specs.isFriend)) {
            return false;
        }
        registerMemberMethod(p, sd, specs.isFriend, method);
        return true;
    }

    static void registerMemberMethod(Parser& p, StructDecl* sd, bool isFriend, FunctionDecl* method)
    {
        if (isFriend) {
            sd->friendDecls.push_back(method->name);
            sd->friendFunctions.push_back(method);
            return;
        }
        if (!method->params.empty() && method->params[0].isExplicitObject
            && (method->params[0].richType.base == BaseTypeKind::Auto)) {
            auto* synthTmpl            = p.context_.create<TemplateDecl>();
            synthTmpl->location        = method->location;
            synthTmpl->name            = method->name;
            synthTmpl->qualifiedName   = method->qualifiedName;
            synthTmpl->scopeNamespaces = p.namespaceStack_;
            synthTmpl->scopeNamespaces.push_back(sd->qualifiedName);
            TemplateParam selfParam;
            selfParam.isTypeParam = true;
            selfParam.name        = "__deduced_self";
            synthTmpl->params.push_back(std::move(selfParam));
            method->params[0].richType.base       = BaseTypeKind::TemplateParam;
            method->params[0].richType.structName = "__deduced_self";
            synthTmpl->templatedFunction          = method;
            p.pendingTemplates_.push_back(synthTmpl);
            return;
        }
        TemplateDecl* abbrev = p.tryBuildAbbreviatedTemplate(method);
        if (abbrev != nullptr) {
            abbrev->scopeNamespaces = p.namespaceStack_;
            abbrev->scopeNamespaces.push_back(sd->qualifiedName);
            p.pendingTemplates_.push_back(abbrev);
            return;
        }
        if (!method->isDeclarationOnly && (method->body != nullptr)) {
            method->isInline = true;
        }
        sd->methods.push_back(method);
    }

    static void emitMemberVarDecl(Parser& p, StructDecl* sd, AccessSpecifier currentAccess, const MemberSpecs& specs,
        const MemberAttrs& attrs, const compiler::diag::SourceLocation& memberLoc, const std::string& mName,
        const Type& mType, Expr* bfWidth, Expr* mInit)
    {
        if (specs.isMutable && (mType.isConst || mType.isReference || mType.isRvalueRef || specs.isStatic)) {
            // [ISO/IEC 14882:2024 §9.2.2/9] mutable cannot apply to const, reference, or static members.
            p.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, memberLoc, "mutable member");
        }
        if (specs.isStatic) {
            auto* sc          = p.context_.create<VarDeclStmt>();
            sc->location      = memberLoc;
            sc->name          = mName;
            sc->richType      = mType;
            sc->type          = mType.toTypeKind();
            sc->initializer   = std::exchange(mInit, nullptr);
            sc->isStatic      = true;
            sc->isConstexpr   = specs.isConstexpr;
            sc->isConstinit   = specs.isConstinit;
            sc->isThreadLocal = specs.isThreadLocal;
            sc->alignAsBytes  = specs.alignBytes;
            sd->staticConstants.push_back(sc);
            return;
        }
        StructField field;
        field.type            = mType;
        field.name            = mName;
        field.defaultInit     = std::exchange(mInit, nullptr);
        field.offsetBytes     = 0;
        field.isMutable       = specs.isMutable;
        field.noUniqueAddress = attrs.noUnique;
        field.bitfieldWidth   = std::exchange(bfWidth, nullptr);
        field.alignAsBytes    = specs.alignBytes;
        field.access          = currentAccess;
        sd->fields.push_back(std::move(field));
    }

    static bool parseMemberVarList(Parser& p, StructDecl* sd, AccessSpecifier currentAccess, const MemberSpecs& specs,
        const MemberAttrs& attrs, const compiler::diag::SourceLocation& memberLoc, const Type& baseMemberType,
        std::string& memberName, std::vector<Parser::DeclaratorChunk>& chunks)
    {
        // [ISO/IEC 14882:2024 §11.4] Support comma-separated member declarators (e.g. int x, y;).
        Type memberType = baseMemberType;
        p.applyDeclaratorChunks(memberType, chunks);
        for (;;) {
            Expr* bitfieldWidth = nullptr;
            if (p.match(compiler::lex::TokenKind::Colon)) {
                bitfieldWidth = p.parseTernary();
                if (bitfieldWidth == nullptr) {
                    return false;
                }
            }
            Expr* init = nullptr;
            if (p.match(compiler::lex::TokenKind::Equal)) {
                init = p.parseAssignment();
                if (init == nullptr) {
                    return false;
                }
            } else if (p.check(compiler::lex::TokenKind::LBrace)) {
                // [ISO/IEC 14882:2024 §11.4.2] Parse brace-enclosed default member initialiser.
                init = p.parsePrimary();
                if (init == nullptr) {
                    return false;
                }
            } else {
                // No default member initializer.
            }
            emitMemberVarDecl(
                p, sd, currentAccess, specs, attrs, memberLoc, memberName, memberType, bitfieldWidth, init);
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
            memberName.clear();
            chunks.clear();
            memberType = baseMemberType;
            if (!p.parseDeclarator(memberName, chunks, true, false, false)) {
                return false;
            }
            p.applyDeclaratorChunks(memberType, chunks);
        }
        return p.expect(compiler::lex::TokenKind::Semicolon, ";");
    }

    static bool tryParseStructMetaItem(
        Parser& p, StructDecl* sd, const std::string& baseName, AccessSpecifier& currentAccess, bool& handled)
    {
        if (p.match(compiler::lex::TokenKind::Semicolon)) {
            handled = true;
            return true;
        }
        if (p.check(compiler::lex::TokenKind::KwPublic) || p.check(compiler::lex::TokenKind::KwProtected)
            || p.check(compiler::lex::TokenKind::KwPrivate)) {
            handled = true;
            if (p.match(compiler::lex::TokenKind::KwPublic)) {
                currentAccess = AccessSpecifier::Public;
            } else if (p.match(compiler::lex::TokenKind::KwProtected)) {
                currentAccess = AccessSpecifier::Protected;
            } else if (p.match(compiler::lex::TokenKind::KwPrivate)) {
                currentAccess = AccessSpecifier::Private;
            } else {
                // Unreachable access keyword fallback.
            }
            return p.expect(compiler::lex::TokenKind::Colon, ":");
        }
        if (p.check(compiler::lex::TokenKind::KwStaticAssert)) {
            handled              = true;
            StaticAssertDecl* sa = p.parseStaticAssert();
            if (sa == nullptr) {
                return false;
            }
            sd->staticAsserts.push_back(sa);
            return true;
        }
        return detail::parseNestedOrTemplateMember(p, sd, baseName, currentAccess, handled);
    }
};

namespace detail {

// clean-allow: CC-002 (pre-existing ParserAccess helper signature)
bool finishMemberMethodDecl(Parser& p, StructDecl* sd, AccessSpecifier currentAccess, const MemberSpecs& specs,
    const MemberAttrs& attrs, const compiler::diag::SourceLocation& memberLoc, const std::string& memberName,
    const Type& memberType, std::vector<Parser::DeclaratorChunk>& chunks)
{
    return ParserAccess<ParserDeclMemberLocalTag>::finishMemberMethodDecl(
        p, sd, currentAccess, specs, attrs, memberLoc, memberName, memberType, chunks);
}

bool parseMemberCtor(Parser& p, StructDecl* sd, AccessSpecifier currentAccess, const MemberSpecs& specs)
{
    return ParserAccess<ParserDeclMemberLocalTag>::parseMemberCtor(p, sd, currentAccess, specs);
}

// clean-allow: CC-002 (pre-existing ParserAccess helper signature)
bool parseMemberDtor(Parser& p, StructDecl* sd, const std::string& baseName, AccessSpecifier currentAccess,
    const MemberSpecs& specs, const compiler::diag::SourceLocation& startLoc)
{
    return ParserAccess<ParserDeclMemberLocalTag>::parseMemberDtor(p, sd, baseName, currentAccess, specs, startLoc);
}

bool parseMemberOperatorDeclarator(
    Parser& p, const MemberSpecs& specs, std::string& memberName, std::vector<Parser::DeclaratorChunk>& chunks)
{
    return ParserAccess<ParserDeclMemberLocalTag>::parseMemberOperatorDeclarator(p, specs, memberName, chunks);
}

bool parseMemberSpecLoop(Parser& p, MemberSpecs& specs, MemberAttrs& attrs)
{
    return ParserAccess<ParserDeclMemberLocalTag>::parseMemberSpecLoop(p, specs, attrs);
}

bool parseMemberTemplateDecl(Parser& p, StructDecl* sd, const std::string& baseName)
{
    return ParserAccess<ParserDeclMemberLocalTag>::parseMemberTemplateDecl(p, sd, baseName);
}

// clean-allow: CC-002 (pre-existing ParserAccess helper signature)
bool parseMemberVarList(Parser& p, StructDecl* sd, AccessSpecifier currentAccess, const MemberSpecs& specs,
    const MemberAttrs& attrs, const compiler::diag::SourceLocation& memberLoc, const Type& baseMemberType,
    std::string& memberName, std::vector<Parser::DeclaratorChunk>& chunks)
{
    return ParserAccess<ParserDeclMemberLocalTag>::parseMemberVarList(
        p, sd, currentAccess, specs, attrs, memberLoc, baseMemberType, memberName, chunks);
}

bool tryParseMemberConvOp(
    Parser& p, StructDecl* sd, AccessSpecifier currentAccess, const MemberSpecs& specs, bool& handled)
{
    return ParserAccess<ParserDeclMemberLocalTag>::tryParseMemberConvOp(p, sd, currentAccess, specs, handled);
}

bool tryParseMemberFriend(Parser& p, StructDecl* sd, const std::string& baseName, bool& handled)
{
    return ParserAccess<ParserDeclMemberLocalTag>::tryParseMemberFriend(p, sd, baseName, handled);
}

bool tryParseStructMetaItem(
    Parser& p, StructDecl* sd, const std::string& baseName, AccessSpecifier& currentAccess, bool& handled)
{
    return ParserAccess<ParserDeclMemberLocalTag>::tryParseStructMetaItem(p, sd, baseName, currentAccess, handled);
}

bool parseFnChunkQuals(Parser& p, Parser::DeclaratorChunk& fnChunk)
{
    return ParserAccess<ParserDeclMemberLocalTag>::parseFnChunkQuals(p, fnChunk);
}

} // namespace detail

/// @endcond

} // namespace compiler::parse
