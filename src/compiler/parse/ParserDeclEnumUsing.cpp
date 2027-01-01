/**
 * @file ParserDeclEnumUsing.cpp
 * @brief C++23 member dispatch, enum/using/typedef declarations, out-of-line methods, and globals.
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

struct ParserDeclEnumUsingLocalTag { };

bool isDefaultedOpName(const std::string& memName, const std::string& clsLeaf)
{
    static const std::array<std::string_view, 8> kOps = { {
        "operator=",
        "operator==",
        "operator!=",
        "operator<=>",
        "operator<",
        "operator<=",
        "operator>",
        "operator>=",
    } };
    if ((memName == clsLeaf) || (memName == ("~" + clsLeaf))) {
        return true;
    }
    for (const std::string_view op : kOps) {
        if (memName == op) {
            return true;
        }
    }
    return false;
}

bool baseNeedsStructNameMatch(BaseTypeKind base)
{
    return (base == BaseTypeKind::Struct) || (base == BaseTypeKind::Enum) || (base == BaseTypeKind::TemplateParam);
}

bool typesCompatibleForOutOfLine(const Type& lhs, const Type& rhs)
{
    const bool shapeDiff = (lhs.base != rhs.base) || (lhs.pointerDepth != rhs.pointerDepth)
        || (lhs.isReference != rhs.isReference) || (lhs.isRvalueRef != rhs.isRvalueRef)
        || (lhs.isPointeeConst != rhs.isPointeeConst);
    if (shapeDiff) {
        return false;
    }
    if (!baseNeedsStructNameMatch(lhs.base) || (lhs.structName == rhs.structName)) {
        return true;
    }
    const size_t lsep       = lhs.structName.rfind("::");
    const size_t rsep       = rhs.structName.rfind("::");
    const std::string lLeaf = (lsep == std::string::npos) ? lhs.structName : lhs.structName.substr(lsep + 2u);
    const std::string rLeaf = (rsep == std::string::npos) ? rhs.structName : rhs.structName.substr(rsep + 2u);
    return !lLeaf.empty() && (lLeaf == rLeaf);
}

bool methodSignatureMatches(const FunctionDecl* existing, const FunctionDecl* fn, const std::string& memName)
{
    if ((existing == nullptr) || (existing->name != memName) || (existing->params.size() != fn->params.size())
        || (existing->isConstMethod != fn->isConstMethod) || (existing->refQualifier != fn->refQualifier)) {
        return false;
    }
    return true;
}

bool paramsAllCompatible(const FunctionDecl* existing, const FunctionDecl* fn)
{
    for (size_t pi = 0; pi < existing->params.size(); ++pi) {
        if (!typesCompatibleForOutOfLine(existing->params[pi].richType, fn->params[pi].richType)) {
            return false;
        }
    }
    return true;
}

void mergeOutOfLineMethod(FunctionDecl* matched, FunctionDecl* fn)
{
    matched->body = fn->body;
    // [ISO/IEC 14882:2024 §9.3.4.7] Preserve in-class default arguments on out-of-line definitions.
    for (size_t pi = 0; (pi < matched->params.size()) && (pi < fn->params.size()); ++pi) {
        if ((fn->params[pi].defaultValue == nullptr) && (matched->params[pi].defaultValue != nullptr)) {
            fn->params[pi].defaultValue = matched->params[pi].defaultValue;
        }
    }
    matched->params            = fn->params;
    matched->isDeclarationOnly = false;
    matched->isDefaulted       = matched->isDefaulted || fn->isDefaulted;
    if (fn->isDefaulted) {
        matched->isOutOfLineDefaulted = true;
    }
    matched->isNoexcept = matched->isNoexcept || fn->isNoexcept;
    matched->isInline   = matched->isInline || fn->isInline;
    matched->isStatic   = matched->isStatic || fn->isStatic;
    matched->location   = fn->location;
}

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserDeclEnumUsingLocalTag> {
    /**
     * @brief Keep unnamed enumerators with the class that owns their values.
     * @param p Parser that owns the syntax nodes.
     * @param sd Class or template pattern.
     * @param ed Unscoped enumeration.
     * @satisfies REQ-CPP23-6.5-01-L01
     */
    static void bindAnonymousEnumerators(Parser& p, StructDecl* sd, const EnumDecl* ed)
    {
        // [dcl.enum] Each specialisation needs its own enclosing scope.
        for (const auto& [name, value] : ed->enumerators) {
            auto* literal       = p.context_.create<IntLiteralExpr>();
            literal->location   = ed->location;
            literal->value      = value;
            auto* member        = p.context_.create<VarDeclStmt>();
            member->location    = ed->location;
            member->name        = name;
            member->richType    = ed->underlyingType;
            member->type        = member->richType.toTypeKind();
            member->initializer = literal;
            member->isStatic    = true;
            member->isConstexpr = true;
            sd->staticConstants.push_back(member);
        }
    }

    static bool parseNestedOrTemplateMember(
        Parser& p, StructDecl* sd, const std::string& baseName, AccessSpecifier currentAccess, bool& handled)
    {
        const bool okNested = detail::parseNestedRecordMember(p, sd, baseName, currentAccess, handled);
        if (handled) {
            return okNested;
        }
        if (p.check(compiler::lex::TokenKind::KwEnum)) {
            handled = true;
            p.namespaceStack_.push_back(baseName);
            EnumDecl* nestedEd = p.parseEnumDecl();
            p.namespaceStack_.pop_back();
            if (nestedEd == nullptr) {
                return false;
            }
            if (nestedEd->name.empty() && !nestedEd->isScoped) {
                bindAnonymousEnumerators(p, sd, nestedEd);
            } else {
                p.pendingEnums_.push_back(nestedEd);
            }
            return true;
        }
        if (p.check(compiler::lex::TokenKind::KwTypedef)) {
            handled                    = true;
            const TypeAliasDecl* alias = p.parseTypedefDecl();
            if (alias == nullptr) {
                return false;
            }
            bindMemberAlias(p, sd, alias);
            return true;
        }
        if (p.check(compiler::lex::TokenKind::KwTemplate)) {
            handled = true;
            return detail::parseMemberTemplateDecl(p, sd, baseName);
        }
        if (p.check(compiler::lex::TokenKind::KwUsing)) {
            handled = true;
            return parseMemberUsingDecl(p, sd, currentAccess);
        }
        return true;
    }

    /**
     * @brief Retain both typedef and using aliases for substitution in the owning class.
     * @satisfies REQ-CPP23-13-03-L01
     */
    static void bindMemberAlias(Parser& p, StructDecl* sd, const TypeAliasDecl* memberAlias)
    {
        auto* aliasHolder     = p.context_.create<VarDeclStmt>();
        aliasHolder->location = memberAlias->location;
        aliasHolder->name     = "__type_alias__:" + memberAlias->name;
        aliasHolder->richType = memberAlias->targetType;
        aliasHolder->type     = memberAlias->targetType.toTypeKind();
        aliasHolder->isStatic = true;
        sd->staticConstants.push_back(aliasHolder);
    }

    static bool parseMemberUsingDecl(Parser& p, StructDecl* sd, AccessSpecifier currentAccess)
    {
        TypeAliasDecl* memberAlias = nullptr;
        UsingDecl* memberUsing     = nullptr;
        if (!p.parseUsingDeclOrAlias(nullptr, true, &memberAlias, &memberUsing)) {
            return false;
        }
        if (memberAlias != nullptr) {
            bindMemberAlias(p, sd, memberAlias);
        }
        if (memberUsing != nullptr) {
            memberUsing->access = currentAccess;
            sd->memberUsings.push_back(memberUsing);
        }
        return true;
    }

    static bool parseOneStructMember(Parser& p, StructDecl* sd, const std::string& baseName,
        AccessSpecifier& currentAccess, const compiler::diag::SourceLocation& startLoc)
    {
        bool handled     = false;
        const bool okPre = detail::tryParseStructMetaItem(p, sd, baseName, currentAccess, handled);
        if (handled) {
            return okPre;
        }
        MemberAttrs attrs;
        p.pendingNoStackProtector_ = false;
        p.parseAttributes(attrs.ignoredPacked, &attrs.noUnique, &attrs.isWeak, &attrs.isNoReturn, &attrs.isNoDiscard,
            &attrs.isDeprecated);
        if (p.match(compiler::lex::TokenKind::Semicolon)) {
            return true;
        }
        const bool okPost = parseNestedOrTemplateMember(p, sd, baseName, currentAccess, handled);
        if (handled) {
            return okPost;
        }
        MemberSpecs specs;
        if (!detail::parseMemberSpecLoop(p, specs, attrs)) {
            return false;
        }
        if (specs.isStatic && p.check(compiler::lex::TokenKind::KwUnion)
            && (p.peekToken(1).kind == compiler::lex::TokenKind::LBrace)) {
            return parseStaticAnonUnionMember(p, sd, baseName, currentAccess);
        }
        if (specs.isFriend) {
            const bool okFriend = detail::tryParseMemberFriend(p, sd, baseName, handled);
            if (handled) {
                return okFriend;
            }
        }
        return parseMemberSpecialOrTyped(p, sd, baseName, currentAccess, specs, attrs, startLoc);
    }

    static bool parseStaticAnonUnionMember(
        Parser& p, StructDecl* sd, const std::string& baseName, AccessSpecifier currentAccess)
    {
        // [ISO/IEC 14882:2024 §11.5.2] Allow static anonymous union member declarations.
        p.namespaceStack_.push_back(baseName);
        StructDecl* nested = p.parseStructDecl(false, true, true);
        p.namespaceStack_.pop_back();
        if (nested == nullptr) {
            return false;
        }
        p.pendingStructs_.push_back(nested);
        StructField anonField;
        anonField.type.base          = BaseTypeKind::Struct;
        anonField.type.structName    = nested->qualifiedName;
        anonField.type.canonicalType = p.context_.types().getRecordType(nested->qualifiedName);
        anonField.access             = currentAccess;
        sd->fields.push_back(std::move(anonField));
        return true;
    }

    /** @brief Parse the width and record an unnamed bit-field.
     * @satisfies REQ-CPP23-9-03-L03
     */
    static bool parseUnnamedBitField(
        Parser& p, StructDecl* sd, AccessSpecifier currentAccess, const MemberSpecs& specs, const Type& memberType)
    {
        Expr* bw = p.parseTernary();
        if ((bw == nullptr) || !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return false;
        }
        StructField bf;
        bf.type          = memberType;
        bf.bitfieldWidth = bw;
        bf.alignAsBytes  = specs.alignBytes;
        bf.access        = currentAccess;
        sd->fields.push_back(std::move(bf));
        return true;
    }

    static bool parseMemberSpecialOrTyped(Parser& p, StructDecl* sd, const std::string& baseName,
        AccessSpecifier currentAccess, MemberSpecs specs, MemberAttrs& attrs,
        const compiler::diag::SourceLocation& startLoc)
    {
        bool handled      = false;
        const bool okConv = detail::tryParseMemberConvOp(p, sd, currentAccess, specs, handled);
        if (handled) {
            return okConv;
        }
        if (p.match(compiler::lex::TokenKind::Tilde)) {
            return detail::parseMemberDtor(p, sd, baseName, currentAccess, specs, startLoc);
        }
        if (p.check(compiler::lex::TokenKind::Identifier) && (p.current().lexeme == baseName)
            && (p.peekToken(1).kind == compiler::lex::TokenKind::LParen)) {
            return detail::parseMemberCtor(p, sd, currentAccess, specs);
        }
        const compiler::diag::SourceLocation memberLoc = p.current().location;
        Type memberType;
        if (!p.parseDeclarationType(memberType, specs.isConstexpr, specs.isConsteval, specs.isConstinit)) {
            return false;
        }
        p.parseAttributes(attrs.ignoredPacked, &attrs.noUnique);
        if (p.match(compiler::lex::TokenKind::Colon)) {
            return parseUnnamedBitField(p, sd, currentAccess, specs, memberType);
        }
        std::string memberName;
        std::vector<Parser::DeclaratorChunk> chunks;
        const bool okDecl = (p.check(compiler::lex::TokenKind::Identifier) && (p.current().lexeme == "operator"))
            ? detail::parseMemberOperatorDeclarator(p, specs, memberName, chunks)
            : p.parseDeclarator(memberName, chunks, true, false, true);
        if (!okDecl) {
            return false;
        }
        if (!chunks.empty() && (chunks.back().kind == Parser::DeclaratorChunkKind::Function)) {
            return detail::finishMemberMethodDecl(
                p, sd, currentAccess, specs, attrs, memberLoc, memberName, memberType, chunks);
        }
        if (specs.isConsteval) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, memberLoc, "function declarator");
            return false;
        }
        return detail::parseMemberVarList(
            p, sd, currentAccess, specs, attrs, memberLoc, memberType, memberName, chunks);
    }

    static bool parseEnumDeclName(Parser& p, EnumDecl* ed, const compiler::diag::SourceLocation& startLoc)
    {
        if (!p.check(compiler::lex::TokenKind::Identifier)) {
            return true;
        }
        const compiler::lex::TokenKind next = p.peekToken(1).kind;
        if ((next != compiler::lex::TokenKind::Less) && (next != compiler::lex::TokenKind::ColonColon)) {
            ed->name          = p.advance().lexeme;
            ed->qualifiedName = p.qualifyName(ed->name);
            p.pushKnownTypeName(ed->name);
            p.pushKnownTypeName(ed->qualifiedName);
            return true;
        }
        // [ISO/IEC 14882:2024 §9.7.1 / CWG 1638] Parse qualified enum name.
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> scopeArgs;
        std::string qName;
        std::vector<Type> qArgs;
        if (!p.parseQualifiedName(scopes, scopeArgs, qName, qArgs)) {
            return false;
        }
        ed->name          = qName;
        ed->qualifiedName = p.qualifyName(joinScopes(scopes, qName));
        if (!scopes.empty()) {
            p.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, startLoc,
                "qualified enum declaration requires template specialization");
        }
        return true;
    }

    static bool parseUsingDirectiveOrEnum(
        Parser& p, const compiler::diag::SourceLocation& startLoc, bool isEnum, UsingDecl** outUsing)
    {
        std::vector<std::string> scopes;
        std::vector<std::vector<Type>> sArgs;
        std::string targetName;
        std::vector<Type> tArgs;
        if (!p.parseQualifiedName(scopes, sArgs, targetName, tArgs)
            || !p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return false;
        }
        auto* ud                = p.context_.create<UsingDecl>();
        ud->location            = startLoc;
        ud->isDirective         = !isEnum;
        ud->isEnum              = isEnum;
        ud->scopes              = std::move(scopes);
        ud->name                = std::move(targetName);
        ud->enclosingNamespaces = p.namespaceStack_;
        if (outUsing != nullptr) {
            *outUsing = ud;
        }
        return true;
    }

    static bool parseUsingOperatorSym(Parser& p, std::string& symName)
    {
        if (p.match(compiler::lex::TokenKind::LParen) && p.match(compiler::lex::TokenKind::RParen)) {
            symName = "operator()";
            return true;
        }
        if (p.match(compiler::lex::TokenKind::LBracket) && p.match(compiler::lex::TokenKind::RBracket)) {
            symName = "operator[]";
            return true;
        }
        const size_t savedOp = p.cursor_;
        const bool oldProbe  = p.silentProbe_;
        p.silentProbe_       = true;
        Type convT;
        const bool okConv = p.parseType(convT) && !p.check(compiler::lex::TokenKind::Semicolon)
            && !p.check(compiler::lex::TokenKind::Comma);
        p.silentProbe_ = oldProbe;
        if (okConv) {
            p.cursor_ = savedOp;
            return true;
        }
        if (p.cursor_ == savedOp) {
            --p.cursor_;
            return p.parseOperatorName(symName);
        }
        symName = "operator " + (convT.structName.empty() ? std::string("T") : convT.structName);
        return true;
    }

    static bool parseUsingDeclList(
        Parser& p, TranslationUnit* tu, const compiler::diag::SourceLocation& startLoc, UsingDecl** outUsing)
    {
        // [ISO/IEC 14882:2024 §9.9] Using-declaration: using [typename] [::] ns::sym [, ...];
        UsingDecl* firstDecl = nullptr;
        while (true) {
            p.match(compiler::lex::TokenKind::KwTypename);
            std::vector<std::string> scopes;
            std::vector<std::vector<Type>> sArgs;
            std::string symName;
            std::vector<Type> tArgs;
            if (!p.parseQualifiedName(scopes, sArgs, symName, tArgs)) {
                return false;
            }
            if ((symName == "operator") && !parseUsingOperatorSym(p, symName)) {
                return false;
            }
            auto* ud                = p.context_.create<UsingDecl>();
            ud->location            = startLoc;
            ud->isDirective         = false;
            ud->scopes              = std::move(scopes);
            ud->name                = std::move(symName);
            ud->enclosingNamespaces = p.namespaceStack_;
            if (p.match(compiler::lex::TokenKind::Ellipsis)) {
                ud->isPackExpansion = true;
            }
            if (firstDecl == nullptr) {
                firstDecl = ud;
            } else if (tu != nullptr) {
                tu->usingDecls.push_back(ud);
            } else {
                // Class/local scope retains only the first using-declaration.
            }
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        if (!p.expect(compiler::lex::TokenKind::Semicolon, ";")) {
            return false;
        }
        if (outUsing != nullptr) {
            *outUsing = firstDecl;
        }
        return true;
    }

    static bool parseTypedefBaseType(Parser& p, TranslationUnit* tu, TypeAliasDecl* alias)
    {
        const compiler::lex::TokenKind k1 = p.peekToken(1).kind;
        const compiler::lex::TokenKind k2 = p.peekToken(2).kind;
        const bool isTagDef               = (k1 == compiler::lex::TokenKind::LBrace)
            || ((k1 == compiler::lex::TokenKind::Identifier) && (k2 == compiler::lex::TokenKind::LBrace));
        const bool isEnumTagDef = isTagDef || (k1 == compiler::lex::TokenKind::Colon);
        if (isTagKeyword(p.current().kind) && isTagDef) {
            StructDecl* sd = p.parseStructDecl(
                p.check(compiler::lex::TokenKind::KwClass), p.check(compiler::lex::TokenKind::KwUnion), false);
            if (sd == nullptr) {
                return false;
            }
            if (tu != nullptr) {
                sd->isExported = p.parsingExport_;
                tu->structs.push_back(sd);
            } else {
                p.pendingStructs_.push_back(sd);
            }
            alias->targetType.base          = BaseTypeKind::Struct;
            alias->targetType.structName    = sd->qualifiedName;
            alias->targetType.canonicalType = p.context_.types().getRecordType(sd->qualifiedName);
            return true;
        }
        if (p.check(compiler::lex::TokenKind::KwEnum) && isEnumTagDef) {
            EnumDecl* ed = p.parseEnumDecl(false);
            if (ed == nullptr) {
                return false;
            }
            if (ed->name.empty()) {
                ed->name          = "__anon_enum_" + std::to_string(p.anonRecordCounter_++);
                ed->qualifiedName = p.qualifyName(ed->name);
                p.pushKnownTypeName(ed->name);
                p.pushKnownTypeName(ed->qualifiedName);
            }
            if (tu != nullptr) {
                tu->enums.push_back(ed);
            }
            alias->targetType.base       = BaseTypeKind::Enum;
            alias->targetType.structName = ed->qualifiedName;
            return true;
        }
        return p.parseType(alias->targetType);
    }

    /** @brief Parse a template-id before the function suffix in an explicit specialisation.
     * @satisfies REQ-CPP23-13.7-01-L05
     */
    static bool parseSpecialisationSuffix(
        Parser& p, std::vector<Type>* args, std::vector<Parser::DeclaratorChunk>& chunks)
    {
        // ISO/IEC 14882:2024 [temp.expl.spec]. Reuse expression argument parsing to avoid speculative diagnostics.
        if ((args == nullptr) || !p.check(compiler::lex::TokenKind::Less)) {
            return true;
        }
        bool parsed = false;
        detail::tryAttachSegmentArgs(p, {}, *args, parsed, true);
        if (!parsed) {
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "template arguments");
            return false;
        }
        return detail::parseDeclaratorPostfixChunks(p, chunks, true, true);
    }

    static FunctionDecl* findOutOfLineMethodMatch(
        const StructDecl* owner, const FunctionDecl* fn, const std::string& memName)
    {
        FunctionDecl* matchedExisting    = nullptr;
        FunctionDecl* uniqueDeclFallback = nullptr;
        size_t declFallbackCount         = 0u;
        for (FunctionDecl* existing : owner->methods) {
            if (!methodSignatureMatches(existing, fn, memName)) {
                continue;
            }
            if (existing->isDeclarationOnly) {
                uniqueDeclFallback = existing;
                ++declFallbackCount;
            }
            const bool exactMatch = paramsAllCompatible(existing, fn);
            if (exactMatch && existing->isDeclarationOnly) {
                return existing;
            }
            if (exactMatch && (matchedExisting == nullptr)) {
                matchedExisting = existing;
            }
        }
        if ((matchedExisting == nullptr) && (declFallbackCount == 1u)) {
            return uniqueDeclFallback;
        }
        return matchedExisting;
    }

    static bool attachTopLevelFunction(
        Parser& p, TranslationUnit* tu, FunctionDecl* fn, const Parser::DeclaratorChunk& fnChunk, size_t sep)
    {
        if (sep == std::string::npos) {
            tu->functions.push_back(fn);
            return true;
        }
        const std::string clsPart = fn->name.substr(0, sep);
        const std::string memName = fn->name.substr(sep + 2u);
        const std::string qCls    = p.qualifyName(clsPart);
        StructDecl* owner         = nullptr;
        for (StructDecl* cand : tu->structs) {
            if (!structMatchesKey(cand, qCls, clsPart)) {
                continue;
            }
            if (!cand->isForwardDecl) {
                owner = cand;
                break;
            }
            if (owner == nullptr) {
                owner = cand;
            }
        }
        if (owner == nullptr) {
            tu->functions.push_back(fn);
            return true;
        }
        fn->name           = memName;
        fn->ownerStruct    = owner->qualifiedName;
        fn->qualifiedName  = owner->qualifiedName + "::" + memName;
        fn->isMemberMethod = true;
        fn->isConstMethod  = fnChunk.quals.isConst;
        FunctionDecl* prev = findOutOfLineMethodMatch(owner, fn, memName);
        if (prev != nullptr) {
            mergeOutOfLineMethod(prev, fn);
            return true;
        }
        if (fn->isDefaulted) {
            fn->isOutOfLineDefaulted = true;
        }
        owner->methods.push_back(fn);
        return true;
    }

    static bool parseTopLevelFunctionDecl(Parser& p, TranslationUnit* tu,
        const compiler::diag::SourceLocation& startLoc, LinkageKind linkage, const TemplateDeclSpecs& specs,
        const Type& declType, std::string& declName, std::vector<Parser::DeclaratorChunk>& chunks)
    {
        Parser::DeclaratorChunk fnChunk = std::move(chunks.back());
        chunks.pop_back();
        Type retType = declType;
        if (fnChunk.hasTrailingReturn) {
            retType = fnChunk.trailingReturn;
        } else if (!chunks.empty()) {
            p.applyDeclaratorChunks(retType, chunks);
        } else {
            // Base declaration type is the return type.
        }
        auto* fn     = p.context_.create<FunctionDecl>();
        fn->location = startLoc;
        fn->name     = std::move(declName);
        fn->qualifiedName
            = ((linkage == LinkageKind::ExternC) || (fn->name == "main")) ? fn->name : p.qualifyName(fn->name);
        fn->returnRichType    = retType;
        fn->returnType        = retType.toTypeKind();
        fn->hasTrailingReturn = fnChunk.hasTrailingReturn;
        fn->linkage           = linkage;
        fn->isStatic          = specs.isStatic;
        fn->isInline          = specs.isInline;
        fn->isConstexpr       = specs.isConstexpr;
        fn->isConsteval       = specs.isConsteval;
        fn->isConstMethod     = fnChunk.quals.isConst;
        fn->isVolatileMethod  = fnChunk.quals.isVolatile;
        fn->refQualifier      = fnChunk.refQual;
        fn->isNoexcept        = fnChunk.isNoexcept;
        fn->noexceptExpr      = fnChunk.noexceptExpr;
        fn->isVariadic        = fnChunk.isVariadic;
        fn->isExported        = p.parsingExport_;
        fn->scopeNamespaces   = p.namespaceStack_;
        fn->params            = std::move(fnChunk.params);
        bool ignoredPacked    = false;
        p.parseAttributes(ignoredPacked, nullptr, &fn->isWeak, &fn->isNoReturn, &fn->isNoDiscard, &fn->isDeprecated);
        if (p.match(compiler::lex::TokenKind::KwRequires)) {
            ScopedBoolGuard reqGuard(p.inRequiresClause_, true);
            fn->requiresClause = p.parseLogicalOr();
            if (fn->requiresClause == nullptr) {
                return false;
            }
        }
        p.parseAttributes(ignoredPacked, nullptr, &fn->isWeak, &fn->isNoReturn, &fn->isNoDiscard, &fn->isDeprecated);
        if (p.pendingNoStackProtector_) {
            fn->noStackProtector       = true;
            p.pendingNoStackProtector_ = false;
        }
        const size_t sep  = fn->name.rfind("::");
        bool allowDefault = false;
        if (sep != std::string::npos) {
            const std::string clsPart = fn->name.substr(0, sep);
            const std::string memName = fn->name.substr(sep + 2u);
            const size_t clsLeafSep   = clsPart.rfind("::");
            const std::string clsLeaf = (clsLeafSep == std::string::npos) ? clsPart : clsPart.substr(clsLeafSep + 2u);
            allowDefault              = isDefaultedOpName(memName, clsLeaf);
        }
        if (!p.parseFunctionBodyOrEnding(fn, allowDefault, false)) {
            return false;
        }
        return attachTopLevelFunction(p, tu, fn, fnChunk, sep);
    }
};

namespace detail {

/// @brief Require matching primary template parameters before reusing a definition.
/// @satisfies REQ-CPP23-12-01-L04
static bool matchesOperatorOwner(const TemplateDecl* candidate, const TemplateDecl* tmpl, const std::string& pattern)
{
    if ((candidate->templatedStruct == nullptr) || candidate->isPartialSpecialization
        || candidate->isExplicitSpecialization || (candidate->params.size() != tmpl->params.size())) {
        return false;
    }
    std::string owner = candidate->qualifiedName + "<";
    for (size_t index = 0; index < tmpl->params.size(); ++index) {
        const std::string& name = tmpl->params[index].name;
        if (candidate->params[index].name != name) {
            return false;
        }
        owner += name + ",";
    }
    owner.pop_back();
    return owner == pattern;
}

bool attachTemplateOperator(const TranslationUnit* tu, const TemplateDecl* tmpl, FunctionDecl* fn)
{
    // [temp.mem.func] Substitute the definition with its enclosing class.
    const size_t sep = fn->qualifiedName.find(">::operator");
    if ((fn->body == nullptr) || (sep == std::string::npos) || tmpl->params.empty()) {
        return false;
    }
    const std::string pattern = fn->qualifiedName.substr(0, sep);
    const std::string member  = fn->qualifiedName.substr(sep + 3u);
    for (const TemplateDecl* candidate : tu->templates) {
        if (!matchesOperatorOwner(candidate, tmpl, pattern)) {
            continue;
        }
        for (FunctionDecl* method : candidate->templatedStruct->methods) {
            if (methodSignatureMatches(method, fn, member) && method->isDeclarationOnly
                && paramsAllCompatible(method, fn)) {
                mergeOutOfLineMethod(method, fn);
                return true;
            }
        }
    }
    return false;
}

bool parseEnumDeclName(Parser& p, EnumDecl* ed, const compiler::diag::SourceLocation& startLoc)
{
    return ParserAccess<ParserDeclEnumUsingLocalTag>::parseEnumDeclName(p, ed, startLoc);
}

// clean-allow: CC-002 (pre-existing ParserAccess helper signature)
bool parseTopLevelFunctionDecl(Parser& p, TranslationUnit* tu, const compiler::diag::SourceLocation& startLoc,
    LinkageKind linkage, const TemplateDeclSpecs& specs, const Type& declType, std::string& declName,
    std::vector<Parser::DeclaratorChunk>& chunks)
{
    return ParserAccess<ParserDeclEnumUsingLocalTag>::parseTopLevelFunctionDecl(
        p, tu, startLoc, linkage, specs, declType, declName, chunks);
}

bool parseTypedefBaseType(Parser& p, TranslationUnit* tu, TypeAliasDecl* alias)
{
    return ParserAccess<ParserDeclEnumUsingLocalTag>::parseTypedefBaseType(p, tu, alias);
}

bool parseUsingDeclList(
    Parser& p, TranslationUnit* tu, const compiler::diag::SourceLocation& startLoc, UsingDecl** outUsing)
{
    return ParserAccess<ParserDeclEnumUsingLocalTag>::parseUsingDeclList(p, tu, startLoc, outUsing);
}

bool parseUsingDirectiveOrEnum(
    Parser& p, const compiler::diag::SourceLocation& startLoc, bool isEnum, UsingDecl** outUsing)
{
    return ParserAccess<ParserDeclEnumUsingLocalTag>::parseUsingDirectiveOrEnum(p, startLoc, isEnum, outUsing);
}

bool parseSpecialisationSuffix(Parser& p, std::vector<Type>* args, std::vector<Parser::DeclaratorChunk>& chunks)
{
    return ParserAccess<ParserDeclEnumUsingLocalTag>::parseSpecialisationSuffix(p, args, chunks);
}

bool parseOneStructMember(Parser& p, StructDecl* sd, const std::string& baseName, AccessSpecifier& currentAccess,
    const compiler::diag::SourceLocation& startLoc)
{
    return ParserAccess<ParserDeclEnumUsingLocalTag>::parseOneStructMember(p, sd, baseName, currentAccess, startLoc);
}

bool parseNestedOrTemplateMember(
    Parser& p, StructDecl* sd, const std::string& baseName, AccessSpecifier currentAccess, bool& handled)
{
    return ParserAccess<ParserDeclEnumUsingLocalTag>::parseNestedOrTemplateMember(
        p, sd, baseName, currentAccess, handled);
}

} // namespace detail

/// @endcond

} // namespace compiler::parse
