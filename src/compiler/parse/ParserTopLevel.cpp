/**
 * @file ParserTopLevel.cpp
 * @brief Top-level extern linkage, tag definitions, global initialisers, and out-of-line ctor/dtor parsing.
 */
#include "ParserDeclInternal.hpp"
#include "ParserInternal.hpp"

#include <array>

namespace compiler::parse {

namespace {

struct ParserTopLevelLocalTag { };

bool isSpecAfterCvToken(compiler::lex::TokenKind kind)
{
    switch (kind) {
    case compiler::lex::TokenKind::KwConstinit:
    case compiler::lex::TokenKind::KwConstexpr:
    case compiler::lex::TokenKind::KwConsteval:
    case compiler::lex::TokenKind::KwStatic:
    case compiler::lex::TokenKind::KwInline:
    case compiler::lex::TokenKind::KwExtern:
    case compiler::lex::TokenKind::KwThreadLocal:
        return true;
    default:
        return false;
    }
}

bool isTagBodyFollowToken(compiler::lex::TokenKind kind)
{
    switch (kind) {
    case compiler::lex::TokenKind::LBrace:
    case compiler::lex::TokenKind::Semicolon:
    case compiler::lex::TokenKind::Colon:
    case compiler::lex::TokenKind::KwFinal:
    case compiler::lex::TokenKind::KwAlignas:
        return true;
    default:
        return false;
    }
}

bool matchesOwnerStruct(const StructDecl* cand, const std::string& qCls, const std::string& clsPart)
{
    if (cand == nullptr) {
        return false;
    }
    if ((cand->qualifiedName == qCls) || (cand->qualifiedName == clsPart) || (cand->name == clsPart)) {
        return true;
    }
    const size_t suffixLen = clsPart.size() + 2u;
    if (cand->qualifiedName.size() <= suffixLen) {
        return false;
    }
    return cand->qualifiedName.compare(cand->qualifiedName.size() - suffixLen, suffixLen, "::" + clsPart) == 0;
}

StructDecl* findOwnerStruct(const TranslationUnit* tu, const std::string& qCls, const std::string& clsPart)
{
    StructDecl* fwdMatch = nullptr;
    for (StructDecl* cand : tu->structs) {
        if (!matchesOwnerStruct(cand, qCls, clsPart)) {
            continue;
        }
        if (!cand->isForwardDecl) {
            return cand;
        }
        if (fwdMatch == nullptr) {
            fwdMatch = cand;
        }
    }
    return fwdMatch;
}

std::string joinClassParts(const std::vector<std::string>& parts)
{
    std::string clsPart;
    for (size_t i = 0; (i + 1u) < parts.size(); ++i) {
        if (i > 0) {
            clsPart.append("::");
        }
        clsPart.append(parts[i]);
    }
    return clsPart;
}

void mergeCtorDtorIntoExisting(FunctionDecl* existing, FunctionDecl* fn)
{
    existing->body        = fn->body;
    existing->memberInits = std::move(fn->memberInits);
    for (size_t pi = 0; (pi < existing->params.size()) && (pi < fn->params.size()); ++pi) {
        if ((fn->params[pi].defaultValue == nullptr) && (existing->params[pi].defaultValue != nullptr)) {
            fn->params[pi].defaultValue = existing->params[pi].defaultValue;
        }
    }
    existing->params            = std::move(fn->params);
    existing->isDeclarationOnly = false;
    existing->isDefaulted       = existing->isDefaulted || fn->isDefaulted;
    if (fn->isDefaulted) {
        existing->isOutOfLineDefaulted = true;
    }
    existing->isNoexcept = existing->isNoexcept || fn->isNoexcept;
    existing->isInline   = existing->isInline || fn->isInline;
    existing->location   = fn->location;
}

void attachOutOfLineCtorDtor(TranslationUnit* tu, StructDecl* owner, FunctionDecl* fn)
{
    if (owner == nullptr) {
        tu->functions.push_back(fn);
        return;
    }
    for (FunctionDecl* existing : owner->methods) {
        if ((existing != nullptr) && (existing->isConstructor == fn->isConstructor)
            && (existing->isDestructor == fn->isDestructor) && existing->isDeclarationOnly
            && (fn->isDestructor || detail::ctorParamTypesRoughlyMatch(existing, fn))) {
            mergeCtorDtorIntoExisting(existing, fn);
            return;
        }
    }
    if (fn->isDefaulted) {
        fn->isOutOfLineDefaulted = true;
    }
    owner->methods.push_back(fn);
}

void applyGlobalPostSpecs(GlobalVarDecl* gv, const LeadingDeclSpecs& specs, const TopLevelAttrs& attrs, bool inAnonNs)
{
    gv->isConstinit   = specs.isConstinit;
    gv->isThreadLocal = specs.isThreadLocal;
    gv->alignAsBytes  = specs.leadingAlign;
    gv->isWeak        = gv->isWeak || attrs.isWeak;
    if (specs.leadingConst) {
        if (gv->type.isPointer() || gv->type.isReference) {
            gv->type.isPointeeConst = true;
        } else {
            gv->type.isConst = true;
        }
    }
    if (specs.leadingVolatile) {
        gv->type.isVolatile = true;
    }
    if (inAnonNs && !gv->isExtern) {
        gv->isStatic = true;
    }
}

void applyFuncPostAttrs(FunctionDecl* fn, const TopLevelAttrs& attrs, bool inAnonNs)
{
    fn->isWeak       = fn->isWeak || attrs.isWeak;
    fn->isNoReturn   = fn->isNoReturn || attrs.isNoReturn;
    fn->isNoDiscard  = fn->isNoDiscard || attrs.isNoDiscard;
    fn->isDeprecated = fn->isDeprecated || attrs.isDeprecated;
    if (inAnonNs) {
        fn->isStatic = true;
    }
}

bool isTrailingDeclaratorStart(const Parser& p, compiler::lex::TokenKind kind)
{
    (void)p;
    return (kind == compiler::lex::TokenKind::Identifier) || (kind == compiler::lex::TokenKind::Star)
        || (kind == compiler::lex::TokenKind::Amp) || (kind == compiler::lex::TokenKind::AmpAmp);
}

bool isLeadingDeclSpecKeyword(compiler::lex::TokenKind kind)
{
    static const std::array<compiler::lex::TokenKind, 9> kSpecs = { {
        compiler::lex::TokenKind::KwStatic,
        compiler::lex::TokenKind::KwInline,
        compiler::lex::TokenKind::KwExtern,
        compiler::lex::TokenKind::KwConstexpr,
        compiler::lex::TokenKind::KwConsteval,
        compiler::lex::TokenKind::KwConstinit,
        compiler::lex::TokenKind::KwThreadLocal,
        compiler::lex::TokenKind::KwAlignas,
        compiler::lex::TokenKind::KwAttribute,
    } };
    for (const compiler::lex::TokenKind spec : kSpecs) {
        if (kind == spec) {
            return true;
        }
    }
    return false;
}

bool isLeadingDeclSpecStart(compiler::lex::TokenKind kind, compiler::lex::TokenKind next1)
{
    if (isLeadingDeclSpecKeyword(kind)) {
        return true;
    }
    if (kind == compiler::lex::TokenKind::LBracket) {
        return next1 == compiler::lex::TokenKind::LBracket;
    }
    if ((kind == compiler::lex::TokenKind::KwConst) || (kind == compiler::lex::TokenKind::KwVolatile)) {
        return isSpecAfterCvToken(next1);
    }
    return false;
}

} // namespace

/// @cond INTERNAL
template <> struct ParserAccess<ParserTopLevelLocalTag> {
    static bool parseExternSpec(Parser& p, TranslationUnit* tu, LeadingDeclSpecs& specs, bool& handled)
    {
        if (!p.match(compiler::lex::TokenKind::KwExtern)) {
            return true;
        }
        if (!p.check(compiler::lex::TokenKind::StringLiteral)) {
            specs.isExtern = true;
            if (p.check(compiler::lex::TokenKind::KwTemplate)) {
                handled = true;
                return p.parseExplicitInstantiation(tu, true);
            }
            return true;
        }
        if (p.current().lexeme == "C") {
            specs.linkage = LinkageKind::ExternC;
        } else if (p.current().lexeme == "C++") {
            specs.linkage = LinkageKind::CPlusPlus;
        } else {
            handled = true;
            p.reportError(compiler::diag::DiagnosticId::ExpectedToken, p.current().location, "\"C\"");
            return false;
        }
        p.advance();
        if (p.match(compiler::lex::TokenKind::LBrace)) {
            handled = true;
            while (!p.check(compiler::lex::TokenKind::RBrace) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
                if (!p.parseTopLevelItem(tu, specs.linkage)) {
                    return false;
                }
            }
            return p.expect(compiler::lex::TokenKind::RBrace, "}");
        }
        // [ISO/IEC 14882:2024 §9.11/7] Single-declaration linkage-specification implies extern.
        specs.isExtern = true;
        if (p.check(compiler::lex::TokenKind::KwTemplate)) {
            handled = true;
            return p.parseExplicitInstantiation(tu, true);
        }
        return true;
    }

    static bool tryParseEnumDef(Parser& p, TranslationUnit* tu, bool& handled)
    {
        if (!p.check(compiler::lex::TokenKind::KwEnum)) {
            return true;
        }
        const compiler::lex::TokenKind k1 = p.peekToken(1).kind;
        const compiler::lex::TokenKind k2 = p.peekToken(2).kind;
        const bool isEnumDefOrOpaque      = (k1 == compiler::lex::TokenKind::LBrace)
            || (k1 == compiler::lex::TokenKind::Colon) || (k1 == compiler::lex::TokenKind::KwClass)
            || (k1 == compiler::lex::TokenKind::KwStruct)
            || ((k1 == compiler::lex::TokenKind::Identifier)
                && ((k2 == compiler::lex::TokenKind::LBrace) || (k2 == compiler::lex::TokenKind::Colon)
                    || (k2 == compiler::lex::TokenKind::Semicolon)));
        if (!isEnumDefOrOpaque) {
            return true;
        }
        handled = true;
        // [ISO/IEC 14882:2024 §9.7.1] Unnamed fixed-underlying-type enums register into active namespace.
        EnumDecl* ed = p.parseEnumDecl();
        if (ed == nullptr) {
            return false;
        }
        tu->enums.push_back(ed);
        return true;
    }

    static bool parseGlobalBraceInit(Parser& p, GlobalVarDecl* gv)
    {
        gv->hasBraceInit = true;
        while (!p.check(compiler::lex::TokenKind::RBrace) && !p.check(compiler::lex::TokenKind::EndOfFile)) {
            Expr* elem = p.parseExpression();
            if (elem == nullptr) {
                return false;
            }
            gv->initValues.push_back(elem);
            gv->initDesignators.emplace_back();
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        return p.expect(compiler::lex::TokenKind::RBrace, "}");
    }

    static bool parseGlobalParenInit(Parser& p, GlobalVarDecl* gv)
    {
        if (!p.check(compiler::lex::TokenKind::RParen)) {
            while (true) {
                Expr* arg = p.parseExpression();
                if (arg == nullptr) {
                    return false;
                }
                gv->initValues.push_back(arg);
                gv->initDesignators.emplace_back();
                if (!p.match(compiler::lex::TokenKind::Comma)) {
                    break;
                }
            }
        }
        return p.expect(compiler::lex::TokenKind::RParen, ")");
    }

    static bool parseGlobalInit(Parser& p, GlobalVarDecl* gv)
    {
        if (p.match(compiler::lex::TokenKind::Equal)) {
            if (p.match(compiler::lex::TokenKind::LBrace)) {
                return parseGlobalBraceInit(p, gv);
            }
            gv->initializer = p.parseExpression();
            return gv->initializer != nullptr;
        }
        if (p.match(compiler::lex::TokenKind::LParen)) {
            return parseGlobalParenInit(p, gv);
        }
        if (p.match(compiler::lex::TokenKind::LBrace)) {
            return parseGlobalBraceInit(p, gv);
        }
        return true;
    }

    static bool parseTrailingTagDeclarators(Parser& p, TranslationUnit* tu, const StructDecl* sd)
    {
        // [ISO/IEC 14882:2024 §9.1] Support trailing declarators after struct/class/union definitions.
        while (true) {
            Type baseT;
            baseT.base          = BaseTypeKind::Struct;
            baseT.structName    = sd->qualifiedName;
            baseT.canonicalType = p.context_.types().getRecordType(sd->qualifiedName);
            std::string declName;
            std::vector<Parser::DeclaratorChunk> chunks;
            if (!p.parseDeclarator(declName, chunks, true, false, false)) {
                return false;
            }
            p.applyDeclaratorChunks(baseT, chunks);
            auto* gv          = p.context_.create<GlobalVarDecl>();
            gv->location      = p.current().location;
            gv->name          = std::move(declName);
            gv->qualifiedName = p.qualifyName(gv->name);
            gv->type          = baseT;
            gv->isExported    = p.parsingExport_;
            if (!parseGlobalInit(p, gv)) {
                return false;
            }
            tu->globals.push_back(gv);
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        return p.expect(compiler::lex::TokenKind::Semicolon, ";");
    }

    static bool isQualifiedTagDefHeader(Parser& p)
    {
        if (p.check(compiler::lex::TokenKind::LBrace)) {
            return true;
        }
        size_t idx = p.cursor_;
        if ((idx < p.tokens_.size()) && (p.tokens_[idx].kind == compiler::lex::TokenKind::ColonColon)) {
            ++idx;
        }
        bool sawName = false;
        while ((idx < p.tokens_.size()) && (p.tokens_[idx].kind == compiler::lex::TokenKind::Identifier)) {
            sawName = true;
            ++idx;
            if ((idx < p.tokens_.size()) && (p.tokens_[idx].kind == compiler::lex::TokenKind::Less)) {
                int depth = 1;
                ++idx;
                while ((idx < p.tokens_.size()) && (depth > 0)) {
                    if (p.tokens_[idx].kind == compiler::lex::TokenKind::Less) {
                        ++depth;
                    } else if (p.tokens_[idx].kind == compiler::lex::TokenKind::Greater) {
                        --depth;
                    } else if (p.tokens_[idx].kind == compiler::lex::TokenKind::ShiftRight) {
                        depth -= 2;
                    } else {
                        // Other template argument token.
                    }
                    ++idx;
                }
            }
            if ((idx < p.tokens_.size()) && (p.tokens_[idx].kind == compiler::lex::TokenKind::ColonColon)) {
                ++idx;
                continue;
            }
            break;
        }
        return sawName && (idx < p.tokens_.size()) && isTagBodyFollowToken(p.tokens_[idx].kind);
    }

    static bool tryParseTagDef(Parser& p, TranslationUnit* tu, const LeadingDeclSpecs& specs, bool& handled)
    {
        const bool isTag = p.check(compiler::lex::TokenKind::KwStruct) || p.check(compiler::lex::TokenKind::KwClass)
            || p.check(compiler::lex::TokenKind::KwUnion);
        if (!isTag) {
            return true;
        }
        const bool isClass = p.check(compiler::lex::TokenKind::KwClass);
        const bool isUnion = p.check(compiler::lex::TokenKind::KwUnion);
        const size_t saved = p.cursor_;
        p.advance();
        bool dummyPacked = false;
        p.parseAttributes(dummyPacked);
        uint64_t dummyAlign = 0;
        if (p.check(compiler::lex::TokenKind::KwAlignas) && !p.parseAlignas(dummyAlign)) {
            handled = true;
            return false;
        }
        const bool isDef = isQualifiedTagDefHeader(p);
        p.cursor_        = saved;
        if (!isDef) {
            return true;
        }
        handled        = true;
        StructDecl* sd = p.parseStructDecl(isClass, isUnion, false);
        if (sd == nullptr) {
            return false;
        }
        if (specs.leadingAlign > sd->alignAsBytes) {
            sd->alignAsBytes = specs.leadingAlign;
        }
        if ((specs.leadingAlignExpr != nullptr) && (sd->alignAsExpr == nullptr)) {
            sd->alignAsExpr = specs.leadingAlignExpr;
        }
        sd->isExported = p.parsingExport_;
        tu->structs.push_back(sd);
        if (sd->isForwardDecl || p.match(compiler::lex::TokenKind::Semicolon)) {
            return true;
        }
        if (isTrailingDeclaratorStart(p, p.current().kind)) {
            return parseTrailingTagDeclarators(p, tu, sd);
        }
        return p.expect(compiler::lex::TokenKind::Semicolon, ";");
    }

    static bool stepLeadingSpec(
        Parser& p, TranslationUnit* tu, LeadingDeclSpecs& specs, TopLevelAttrs& attrs, bool& handled)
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
        if (p.match(compiler::lex::TokenKind::KwInline)) {
            specs.isInline = true;
            return true;
        }
        if (p.match(compiler::lex::TokenKind::KwExtern)) {
            specs.isExtern = true;
            if (p.check(compiler::lex::TokenKind::KwTemplate)) {
                handled = true;
                return p.parseExplicitInstantiation(tu, true);
            }
            return true;
        }
        if (p.match(compiler::lex::TokenKind::KwConstexpr)) {
            specs.isConstexpr = true;
            return true;
        }
        if (p.match(compiler::lex::TokenKind::KwConsteval)) {
            specs.isConsteval = true;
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
        if (p.check(compiler::lex::TokenKind::KwAttribute)
            || (p.check(compiler::lex::TokenKind::LBracket)
                && (p.peekToken(1).kind == compiler::lex::TokenKind::LBracket))) {
            bool ignoredPacked = false;
            p.parseAttributes(ignoredPacked, nullptr, &attrs.isWeak, &attrs.isNoReturn);
            return true;
        }
        return p.parseAlignas(specs.leadingAlign);
    }

    static bool parseLeadingSpecsLoop(
        Parser& p, TranslationUnit* tu, LeadingDeclSpecs& specs, TopLevelAttrs& attrs, bool& handled)
    {
        while (isLeadingDeclSpecStart(p.current().kind, p.peekToken(1).kind)) {
            if (!stepLeadingSpec(p, tu, specs, attrs, handled)) {
                return false;
            }
            if (handled) {
                return true;
            }
        }
        return true;
    }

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
                // Non-angle token inside template-argument list.
            }
        }
        return false;
    }

    static bool parseMemInitArgs(Parser& p, MemberInit& init, compiler::lex::TokenKind closeTok, const char* closeStr)
    {
        if (!p.check(closeTok)) {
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
        }
        if (!p.expect(closeTok, closeStr)) {
            return false;
        }
        if (p.match(compiler::lex::TokenKind::Ellipsis)) {
            init.isPackExpansion = true;
        }
        return true;
    }

    static bool parseOneMemberInit(Parser& p, FunctionDecl* fn)
    {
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
        if (p.match(compiler::lex::TokenKind::LParen)) {
            if (!parseMemInitArgs(p, init, compiler::lex::TokenKind::RParen, ")")) {
                return false;
            }
        } else if (p.match(compiler::lex::TokenKind::LBrace)) {
            if (!parseMemInitArgs(p, init, compiler::lex::TokenKind::RBrace, "}")) {
                return false;
            }
        } else {
            // Empty initializer defaults to zero below.
        }
        if (init.args.empty()) {
            auto* zeroLit     = p.context_.create<IntLiteralExpr>();
            zeroLit->location = p.current().location;
            zeroLit->value    = 0;
            init.value        = zeroLit;
        } else {
            init.value = init.args[0];
        }
        fn->memberInits.push_back(std::move(init));
        return true;
    }

    static bool parseMemberInitList(Parser& p, FunctionDecl* fn)
    {
        while (p.check(compiler::lex::TokenKind::Identifier)) {
            if (!parseOneMemberInit(p, fn)) {
                return false;
            }
            if (!p.match(compiler::lex::TokenKind::Comma)) {
                break;
            }
        }
        return true;
    }

    static bool tryParseOutOfLineCtorDtor(Parser& p, TranslationUnit* tu, const LeadingDeclSpecs& specs, bool& handled)
    {
        if (!p.check(compiler::lex::TokenKind::Identifier)
            || (p.peekToken(1).kind != compiler::lex::TokenKind::ColonColon)) {
            return true;
        }
        const size_t savedCtor = p.cursor_;
        std::vector<std::string> parts;
        bool isDtor = false;
        while (p.check(compiler::lex::TokenKind::Identifier)) {
            parts.push_back(p.advance().lexeme);
            if (!p.match(compiler::lex::TokenKind::ColonColon)) {
                break;
            }
            if (p.match(compiler::lex::TokenKind::Tilde)) {
                isDtor = true;
                if (p.check(compiler::lex::TokenKind::Identifier)) {
                    parts.push_back(p.advance().lexeme);
                }
                break;
            }
        }
        if ((parts.size() < 2u) || (parts.back() != parts[parts.size() - 2u])
            || !p.match(compiler::lex::TokenKind::LParen)) {
            p.cursor_ = savedCtor;
            return true;
        }
        handled                = true;
        const std::string cls  = joinClassParts(parts);
        const std::string qCls = p.qualifyName(cls);
        StructDecl* owner      = findOwnerStruct(tu, qCls, cls);
        auto* fn               = p.context_.create<FunctionDecl>();
        fn->location           = p.tokens_[savedCtor].location;
        fn->isConstructor      = !isDtor;
        fn->isDestructor       = isDtor;
        fn->isMemberMethod     = true;
        fn->isInline           = specs.isInline;
        fn->isConstexpr        = specs.isConstexpr;
        fn->name               = isDtor ? "__dtor" : "__ctor";
        fn->ownerStruct        = (owner != nullptr) ? owner->qualifiedName : qCls;
        fn->qualifiedName      = fn->ownerStruct + "::" + fn->name;
        fn->returnRichType     = Type::fromTypeKind(TypeKind::Void);
        fn->returnType         = TypeKind::Void;
        fn->scopeNamespaces    = p.namespaceStack_;
        const bool paramsOk    = p.parseParamList(fn->params, false, true, &fn->isVariadic);
        const bool hasNoexcept
            = p.check(compiler::lex::TokenKind::KwNoexcept) || p.check(compiler::lex::TokenKind::KwThrow);
        if (!paramsOk || (hasNoexcept && !p.parseNoexceptSpecifier(fn->isNoexcept, &fn->noexceptExpr))) {
            return false;
        }
        if (!isDtor && p.match(compiler::lex::TokenKind::Colon) && !parseMemberInitList(p, fn)) {
            return false;
        }
        // [ISO/IEC 14882:2024 §9.5.2] Out-of-line constructors and destructors may be defaulted.
        if (!p.parseFunctionBodyOrEnding(fn, true, false)) {
            return false;
        }
        attachOutOfLineCtorDtor(tu, owner, fn);
        return true;
    }
    static bool tryParseTopLevelBody(
        Parser& p, TranslationUnit* tu, LeadingDeclSpecs& specs, TopLevelAttrs& attrs, bool& handled)
    {
        const bool extOk = parseExternSpec(p, tu, specs, handled);
        if (handled) {
            return extOk;
        }
        const bool enumOk = tryParseEnumDef(p, tu, handled);
        if (handled) {
            return enumOk;
        }
        if (p.check(compiler::lex::TokenKind::KwAlignas)
            && !p.parseAlignas(specs.leadingAlign, &specs.leadingAlignExpr)) {
            handled = true;
            return false;
        }
        const bool tagOk = tryParseTagDef(p, tu, specs, handled);
        if (handled) {
            return tagOk;
        }
        const bool specOk = parseLeadingSpecsLoop(p, tu, specs, attrs, handled);
        if (!specOk || handled) {
            handled = true;
            return specOk;
        }
        return true;
    }

    static bool tryParseStaticAnonUnionOrCtor(
        Parser& p, TranslationUnit* tu, const LeadingDeclSpecs& specs, bool& handled)
    {
        // [ISO/IEC 14882:2024 §11.5.2] Allow namespace-scope static anonymous union declarations.
        if (specs.isStatic && p.check(compiler::lex::TokenKind::KwUnion)
            && (p.peekToken(1).kind == compiler::lex::TokenKind::LBrace)) {
            handled        = true;
            StructDecl* sd = p.parseStructDecl(false, true, true);
            if (sd == nullptr) {
                return false;
            }
            sd->isExported = p.parsingExport_;
            tu->structs.push_back(sd);
            return true;
        }
        return tryParseOutOfLineCtorDtor(p, tu, specs, handled);
    }

    static bool parseDeclWithSpecs(
        Parser& p, TranslationUnit* tu, const LeadingDeclSpecs& specs, const TopLevelAttrs& attrs)
    {
        const size_t prevGlobals = tu->globals.size();
        const size_t prevFuncs   = tu->functions.size();
        TemplateDeclSpecs declSpecs;
        declSpecs.isStatic    = specs.isStatic;
        declSpecs.isInline    = specs.isInline;
        declSpecs.isConstexpr = specs.isConstexpr;
        declSpecs.isConsteval = specs.isConsteval;
        declSpecs.isConstinit = specs.isConstinit;
        if (!p.parseFunctionOrGlobal(tu, specs.linkage, declSpecs, specs.isExtern)) {
            return false;
        }
        if (tu->globals.size() > prevGlobals) {
            GlobalVarDecl* parsedGv = tu->globals.back();
            applyGlobalPostSpecs(parsedGv, specs, attrs, p.insideAnonNamespace_);
            parsedGv->isHiddenVisibility
                = (p.pendingVisibility_ == 2) || ((p.pendingVisibility_ == 0) && p.currentHiddenVisibility());
            p.pendingVisibility_       = 0;
            p.pendingNoStackProtector_ = false;
        } else if (tu->functions.size() > prevFuncs) {
            FunctionDecl* parsedFn = tu->functions.back();
            applyFuncPostAttrs(parsedFn, attrs, p.insideAnonNamespace_);
            parsedFn->isHiddenVisibility
                = (p.pendingVisibility_ == 2) || ((p.pendingVisibility_ == 0) && p.currentHiddenVisibility());
            p.pendingVisibility_ = 0;
            if (p.pendingNoStackProtector_) {
                parsedFn->noStackProtector = true;
                p.pendingNoStackProtector_ = false;
            }
            TemplateDecl* abbrev = p.tryBuildAbbreviatedTemplate(parsedFn);
            if (abbrev != nullptr) {
                tu->functions.pop_back();
                tu->templates.push_back(abbrev);
            }
        } else {
            // Forward tag declaration or empty entity requires no post-processing.
        }
        return true;
    }
};

namespace detail {

bool tryParseTopLevelBody(Parser& p, TranslationUnit* tu, LeadingDeclSpecs& specs, TopLevelAttrs& attrs, bool& handled)
{
    return ParserAccess<ParserTopLevelLocalTag>::tryParseTopLevelBody(p, tu, specs, attrs, handled);
}

bool tryParseStaticAnonUnionOrCtor(Parser& p, TranslationUnit* tu, const LeadingDeclSpecs& specs, bool& handled)
{
    return ParserAccess<ParserTopLevelLocalTag>::tryParseStaticAnonUnionOrCtor(p, tu, specs, handled);
}

bool parseDeclWithSpecs(Parser& p, TranslationUnit* tu, const LeadingDeclSpecs& specs, const TopLevelAttrs& attrs)
{
    return ParserAccess<ParserTopLevelLocalTag>::parseDeclWithSpecs(p, tu, specs, attrs);
}

} // namespace detail
/// @endcond

} // namespace compiler::parse
