/**
 * @file ParserStmt.cpp
 * @brief C++23 statement, local declaration, structured binding, and inline asm parsing.
 */
#include "ParserInternal.hpp"
#include "compiler/parse/Parser.hpp"

#include <algorithm>
#include <limits>

namespace compiler {

using parser_detail::isBuiltinTypeToken;
using parser_detail::tokenToAssignOp;

CompoundStmt* Parser::parseCompoundStmt()
{
    const SourceLocation startLoc = current().location;
    if (nestingDepth_ >= TranslationLimits::kMaxParserNestingDepth) {
        // [ISO/IEC 14882:2024 Annex B] Enforce maximum nested compound statement depth.
        reportError(DiagnosticId::VerifierFailure, startLoc, "translation limit exceeded: nesting depth");
        return nullptr;
    }
    struct NestingDepthGuard {
        uint32_t& depth;
        explicit NestingDepthGuard(uint32_t& d)
            : depth(d)
        {
            ++depth;
        }
        ~NestingDepthGuard()
        {
            --depth;
        }
    } depthGuard(nestingDepth_);
    if (!expect(TokenKind::LBrace, "{")) {
        return nullptr;
    }

    auto* block = context_.create<CompoundStmt>();
    block->location = startLoc;
    localTypeScopes_.emplace_back();

    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        const size_t beforePos = cursor_;
        Stmt* stmt = parseStatement();
        if (stmt == nullptr) {
            auto* errStmt = context_.create<ErrorStmt>();
            errStmt->location = current().location;
            errStmt->detail = current().lexeme;
            block->statements.push_back(errStmt);
            if (diagnostics_.errorCount() >= 32u) {
                break;
            }
            synchronizeToStatementBoundary();
            if (cursor_ == beforePos && !check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                advance();
            }
            continue;
        }
        block->statements.push_back(stmt);
    }

    localTypeScopes_.pop_back();
    if (!expect(TokenKind::RBrace, "}")) {
        return nullptr;
    }
    return block;
}

bool Parser::looksLikeDeclaration()
{
    if (check(TokenKind::KwTypename)) {
        const size_t saved = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        Type dummy;
        const bool okType = parseType(dummy);
        const bool isDeclFollow = okType
            && (check(TokenKind::Identifier) || check(TokenKind::Star)
                || check(TokenKind::Amp) || check(TokenKind::AmpAmp));
        silentProbe_ = oldProbe;
        cursor_ = saved;
        return isDeclFollow;
    }
    if (check(TokenKind::KwStatic) || check(TokenKind::KwConstexpr) || check(TokenKind::KwConstinit)
        || check(TokenKind::KwThreadLocal) || check(TokenKind::KwAlignas) || check(TokenKind::KwConst)
        || check(TokenKind::KwVolatile) || check(TokenKind::KwStruct) || check(TokenKind::KwClass)
        || check(TokenKind::KwUnion) || check(TokenKind::KwEnum) || check(TokenKind::KwDecltype)
        || (check(TokenKind::Identifier) && current().lexeme == "register")
        || (check(TokenKind::KwAuto) && peekToken(1).kind != TokenKind::LParen && peekToken(1).kind != TokenKind::LBrace)
        || (check(TokenKind::KwVoid)
            && (peekToken(1).kind == TokenKind::Star
                || (peekToken(1).kind == TokenKind::LParen && peekToken(2).kind == TokenKind::Star)))) {
        return true;
    }
    if (check(TokenKind::KwStruct) || check(TokenKind::KwClass) || check(TokenKind::KwUnion)) {
        return true;
    }
    if (check(TokenKind::KwInt) || check(TokenKind::KwLong) || check(TokenKind::KwShort)
        || check(TokenKind::KwChar) || check(TokenKind::KwChar8) || check(TokenKind::KwChar16)
        || check(TokenKind::KwChar32) || check(TokenKind::KwWchar) || check(TokenKind::KwSigned)
        || check(TokenKind::KwUnsigned) || check(TokenKind::KwBool) || check(TokenKind::KwFloat)
        || check(TokenKind::KwDouble)) {
        // Distinguish functional cast expression `int(2.5);` from declaration `int (*fp)(int);` / `int (C::*fp)(int);` / `int x;`.
        if (peekToken(1).kind == TokenKind::LParen && peekToken(2).kind != TokenKind::Star
            && peekToken(2).kind != TokenKind::Amp && peekToken(2).kind != TokenKind::AmpAmp) {
            size_t look = 2;
            if (peekToken(look).kind == TokenKind::ColonColon) {
                ++look;
            }
            bool isPmf = false;
            while (peekToken(look).kind == TokenKind::Identifier
                && peekToken(look + 1).kind == TokenKind::ColonColon) {
                look += 2;
                if (peekToken(look).kind == TokenKind::Star) {
                    isPmf = true;
                    break;
                }
            }
            return isPmf;
        }
        return true;
    }
    if (!check(TokenKind::Identifier) && !(check(TokenKind::ColonColon) && peekToken(1).kind == TokenKind::Identifier)) {
        return false;
    }
    const size_t saved = cursor_;
    const bool oldProbe = silentProbe_;
    silentProbe_ = true;
    Type dummy;
    const bool parsedType = parseType(dummy);
    bool isDeclFollow = false;
    if (parsedType) {
        const bool isKnownT = isKnownTypeName(dummy.structName);
        if (check(TokenKind::Identifier)) {
            isDeclFollow = true;
        } else if (isKnownT && (check(TokenKind::Star) || check(TokenKind::Amp) || check(TokenKind::AmpAmp))) {
            isDeclFollow = true;
        } else if (isKnownT && check(TokenKind::LParen)
            && (peekToken(1).kind == TokenKind::Star || peekToken(1).kind == TokenKind::Amp
                || peekToken(1).kind == TokenKind::AmpAmp)) {
            int depth = 0;
            size_t scan = cursor_;
            while (scan < tokens_.size()) {
                if (tokens_[scan].kind == TokenKind::LParen) {
                    ++depth;
                } else if (tokens_[scan].kind == TokenKind::RParen) {
                    --depth;
                    if (depth == 0) {
                        ++scan;
                        break;
                    }
                }
                ++scan;
            }
            if (scan < tokens_.size()
                && (tokens_[scan].kind == TokenKind::LBracket || tokens_[scan].kind == TokenKind::LParen
                    || tokens_[scan].kind == TokenKind::Equal)) {
                isDeclFollow = true;
            }
        }
    }
    silentProbe_ = oldProbe;
    cursor_ = saved;
    return isDeclFollow;
}

Stmt* Parser::parseStatement()
{
    if (check(TokenKind::LBracket) && peekToken(1).kind == TokenKind::LBracket
        && peekToken(2).kind == TokenKind::Identifier && peekToken(2).lexeme == "assume"
        && peekToken(3).kind == TokenKind::LParen) {
        const SourceLocation loc = current().location;
        advance(); // '['
        advance(); // '['
        advance(); // "assume"
        advance(); // '('
        Expr* cond = parseCommaExpression();
        if (cond == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        if (check(TokenKind::Ellipsis)) {
            // [ISO/IEC 14882:2024 §9.12.3] Reject pack expansion on [[assume(...)]] attributes.
            reportError(DiagnosticId::ExpectedToken, current().location, "non-pack assume attribute");
            return nullptr;
        }
        if (!expect(TokenKind::RBracket, "]") || !expect(TokenKind::RBracket, "]") || !expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        auto* as = context_.create<AssumeStmt>();
        as->location = loc;
        as->condition = cond;
        return as;
    }

    bool ignoredPacked = false;
    parseAttributes(ignoredPacked);
    if (match(TokenKind::Semicolon)) {
        auto* empty = context_.create<CompoundStmt>();
        empty->location = tokens_[cursor_ - 1].location;
        return empty;
    }

    if (check(TokenKind::LBrace)) {
        return parseCompoundStmt();
    }

    if (check(TokenKind::KwStaticAssert)) {
        return parseStaticAssert();
    }

    if (check(TokenKind::KwUsing)) {
        TypeAliasDecl* alias = nullptr;
        UsingDecl* ud = nullptr;
        if (!parseUsingDeclOrAlias(nullptr, true, &alias, &ud)) {
            return nullptr;
        }
        if (ud != nullptr) {
            return ud;
        }
        if (alias != nullptr) {
            auto* aliasStmt = context_.create<UsingDecl>();
            aliasStmt->location = alias->location;
            aliasStmt->isTypeAlias = true;
            aliasStmt->name = alias->name;
            aliasStmt->aliasTarget = alias->targetType;
            aliasStmt->enclosingNamespaces = namespaceStack_;
            return aliasStmt;
        }
        auto* empty = context_.create<CompoundStmt>();
        empty->location = current().location;
        return empty;
    }

    if (match(TokenKind::KwExtern)) {
        // [ISO/IEC 14882:2024 §6.5] Parse and register block-local extern function prototypes.
        const SourceLocation extLoc = tokens_[cursor_ - 1].location;
        LinkageKind extLink = currentFunctionLinkage_;
        if (check(TokenKind::StringLiteral)) {
            if (current().lexeme == "C") {
                extLink = LinkageKind::ExternC;
            }
            advance();
        }
        const size_t savedExt = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        Type retT;
        std::string fnName;
        std::vector<DeclaratorChunk> chunks;
        const bool okDecl = parseType(retT) && parseDeclarator(fnName, chunks, true, false, true);
        silentProbe_ = oldProbe;
        if (okDecl && !chunks.empty() && chunks.back().kind == DeclaratorChunkKind::Function
            && check(TokenKind::Semicolon)) {
            DeclaratorChunk fnChunk = std::move(chunks.back());
            chunks.pop_back();
            if (fnChunk.hasTrailingReturn) {
                retT = fnChunk.trailingReturn;
            } else if (!chunks.empty()) {
                applyDeclaratorChunks(retT, chunks);
            }
            advance(); // ';'
            auto* fn = context_.create<FunctionDecl>();
            fn->location = extLoc;
            fn->name = std::move(fnName);
            fn->qualifiedName = (extLink == LinkageKind::ExternC) ? fn->name : qualifyName(fn->name);
            fn->returnRichType = retT;
            fn->returnType = retT.toTypeKind();
            fn->linkage = extLink;
            fn->isDeclarationOnly = true;
            fn->isNoexcept = fnChunk.isNoexcept;
            fn->noexceptExpr = fnChunk.noexceptExpr;
            fn->isVariadic = fnChunk.isVariadic;
            fn->scopeNamespaces = namespaceStack_;
            fn->params = std::move(fnChunk.params);
            pendingFunctions_.push_back(fn);
            auto* empty = context_.create<CompoundStmt>();
            empty->location = extLoc;
            return empty;
        }
        cursor_ = savedExt;
        while (!check(TokenKind::Semicolon) && !check(TokenKind::EndOfFile)) {
            advance();
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        auto* empty = context_.create<CompoundStmt>();
        empty->location = extLoc;
        return empty;
    }

    if (check(TokenKind::KwTypedef)) {
        TypeAliasDecl* alias = parseTypedefDecl(nullptr);
        if (alias == nullptr) {
            return nullptr;
        }
        auto* empty = context_.create<CompoundStmt>();
        empty->location = alias->location;
        return empty;
    }

    if (check(TokenKind::KwEnum)) {
        const bool isEnumDefOrOpaque = peekToken(1).kind == TokenKind::LBrace
            || peekToken(1).kind == TokenKind::KwClass
            || peekToken(1).kind == TokenKind::KwStruct
            || (peekToken(1).kind == TokenKind::Identifier
                && (peekToken(2).kind == TokenKind::LBrace
                    || peekToken(2).kind == TokenKind::Colon
                    || peekToken(2).kind == TokenKind::Semicolon));
        if (isEnumDefOrOpaque) {
            EnumDecl* ed = parseEnumDecl();
            if (ed == nullptr) {
                return nullptr;
            }
            auto* empty = context_.create<CompoundStmt>();
            empty->location = ed->location;
            return empty;
        }
    }

    if (check(TokenKind::KwStruct) || check(TokenKind::KwClass) || check(TokenKind::KwUnion)) {
        const bool isClass = check(TokenKind::KwClass);
        const bool isUnion = check(TokenKind::KwUnion);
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
            const std::string localTag = "__local_" + std::to_string(localClassCounter_++);
            namespaceStack_.push_back(localTag);
            StructDecl* localSd = parseStructDecl(isClass, isUnion, false);
            namespaceStack_.pop_back();
            if (localSd == nullptr) {
                return nullptr;
            }
            if (!localTypeScopes_.empty() && !localSd->name.empty()) {
                localTypeScopes_.back()[localSd->name] = localSd->qualifiedName;
            }
            pendingStructs_.push_back(localSd);
            if (match(TokenKind::Semicolon)) {
                auto* empty = context_.create<CompoundStmt>();
                empty->location = localSd->location;
                return empty;
            }
            // [ISO/IEC 14882:2024 §9.3] Parse inline variable declarator after local class definition.
            auto* decl = context_.create<VarDeclStmt>();
            decl->location = current().location;
            decl->richType.base = BaseTypeKind::Struct;
            decl->richType.structName = localSd->qualifiedName;
            decl->richType.canonicalType = context_.types().getRecordType(localSd->qualifiedName);
            std::vector<DeclaratorChunk> chunks;
            if (!parseDeclarator(decl->name, chunks, true, false, false)) {
                return nullptr;
            }
            applyDeclaratorChunks(decl->richType, chunks);
            decl->type = decl->richType.toTypeKind();
            if (match(TokenKind::Equal)) {
                if (match(TokenKind::LBrace)) {
                    decl->hasBraceInit = true;
                    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                        Expr* elem = parseExpression();
                        if (elem == nullptr) {
                            return nullptr;
                        }
                        if (match(TokenKind::Ellipsis)) {
                            auto* pack = context_.create<PackExpansionExpr>();
                            pack->location = elem->location;
                            pack->pattern = elem;
                            elem = pack;
                        }
                        decl->initValues.push_back(elem);
                        if (!match(TokenKind::Comma)) {
                            break;
                        }
                    }
                    if (!expect(TokenKind::RBrace, "}")) {
                        return nullptr;
                    }
                } else {
                    decl->initializer = parseExpression();
                    if (decl->initializer == nullptr) {
                        return nullptr;
                    }
                }
            } else if (match(TokenKind::LBrace)) {
                decl->hasBraceInit = true;
                while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                    Expr* elem = parseExpression();
                    if (elem == nullptr) {
                        return nullptr;
                    }
                    if (match(TokenKind::Ellipsis)) {
                        auto* pack = context_.create<PackExpansionExpr>();
                        pack->location = elem->location;
                        pack->pattern = elem;
                        elem = pack;
                    }
                    decl->initValues.push_back(elem);
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
                if (!expect(TokenKind::RBrace, "}")) {
                    return nullptr;
                }
            } else if (match(TokenKind::LParen)) {
                while (!check(TokenKind::RParen) && !check(TokenKind::EndOfFile)) {
                    Expr* arg = parseExpression();
                    if (arg == nullptr) {
                        return nullptr;
                    }
                    decl->initValues.push_back(arg);
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
                if (!expect(TokenKind::RParen, ")")) {
                    return nullptr;
                }
            }
            if (!expect(TokenKind::Semicolon, ";")) {
                return nullptr;
            }
            return decl;
        }
        cursor_ = saved;
    }

    if (check(TokenKind::Identifier) && peekToken(1).kind == TokenKind::Colon) {
        const Token lbl = advance();
        advance();
        auto* ls = context_.create<LabelStmt>();
        ls->location = lbl.location;
        ls->labelName = lbl.lexeme;
        if (check(TokenKind::RBrace)) {
            auto* empty = context_.create<CompoundStmt>();
            empty->location = current().location;
            ls->stmt = empty;
        } else {
            ls->stmt = parseStatement();
            if (ls->stmt == nullptr) {
                return nullptr;
            }
        }
        return ls;
    }

    if (looksLikeDeclaration()) {
        return parseVarDeclStmt();
    }

    if (match(TokenKind::KwReturn)) {
        auto* ret = context_.create<ReturnStmt>();
        ret->location = current().location;
        if (!check(TokenKind::Semicolon)) {
            ret->value = parseCommaExpression();
            if (ret->value == nullptr) {
                return nullptr;
            }
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return ret;
    }

    if (match(TokenKind::KwCoReturn)) {
        auto* cret = context_.create<CoReturnStmt>();
        cret->location = current().location;
        if (!check(TokenKind::Semicolon)) {
            cret->value = parseCommaExpression();
            if (cret->value == nullptr) {
                return nullptr;
            }
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return cret;
    }

    struct KnownTypeScopeGuard {
        std::vector<std::string>& names; ///< Active parser type-name list.
        std::unordered_map<std::string, uint32_t>& counts; ///< Reference-counted index for names.
        size_t savedSize; ///< Entry size restored on scope exit.
        ~KnownTypeScopeGuard()
        {
            while (names.size() > savedSize) {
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
    };

    auto parseInitAliasStmt = [&]() -> Stmt* {
        // [ISO/IEC 14882:2024 §8.5.1] Init-statements accept alias-declarations, not using-directives (P2360R0).
        TypeAliasDecl* alias = nullptr;
        UsingDecl* ud = nullptr;
        if (!parseUsingDeclOrAlias(nullptr, true, &alias, &ud)) {
            return nullptr;
        }
        if (alias == nullptr || ud != nullptr) {
            reportError(DiagnosticId::ExpectedToken, current().location, "=");
            return nullptr;
        }
        auto* aliasStmt = context_.create<UsingDecl>();
        aliasStmt->location = alias->location;
        aliasStmt->isTypeAlias = true;
        aliasStmt->name = alias->name;
        aliasStmt->aliasTarget = alias->targetType;
        aliasStmt->enclosingNamespaces = namespaceStack_;
        return aliasStmt;
    };

    auto parseConditionDecl = [&](Stmt*& outDecl, Expr*& outRef) -> bool {
        auto* condDecl = context_.create<VarDeclStmt>();
        condDecl->location = current().location;
        if (!parseType(condDecl->richType)) {
            return false;
        }
        std::vector<DeclaratorChunk> chunks;
        if (!parseDeclarator(condDecl->name, chunks, true, false, false)) {
            return false;
        }
        applyDeclaratorChunks(condDecl->richType, chunks);
        condDecl->type = condDecl->richType.toTypeKind();
        if (match(TokenKind::Equal)) {
            condDecl->initializer = parseExpression();
            if (condDecl->initializer == nullptr) {
                return false;
            }
        } else if (match(TokenKind::LBrace)) {
            condDecl->hasBraceInit = true;
            while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                Expr* elem = parseExpression();
                if (elem == nullptr) {
                    return false;
                }
                condDecl->initValues.push_back(elem);
                condDecl->initDesignators.emplace_back();
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
            if (!expect(TokenKind::RBrace, "}")) {
                return false;
            }
        } else {
            return false;
        }
        outDecl = condDecl;
        auto* ref = context_.create<DeclRefExpr>();
        ref->location = condDecl->location;
        ref->name = condDecl->name;
        outRef = ref;
        return true;
    };

    auto parseConditionOrInit = [&](Stmt*& outOuterInit, Stmt*& outInit, Expr*& outCond) -> bool {
        outOuterInit = nullptr;
        outInit = nullptr;
        outCond = nullptr;
        auto parseConditionAfterInit = [&](Stmt* initStmt) -> bool {
            const size_t savedAfterInit = cursor_;
            if (looksLikeDeclaration()) {
                const bool oldProbe = silentProbe_;
                silentProbe_ = true;
                Stmt* condDecl = nullptr;
                Expr* condRef = nullptr;
                const bool okDecl = parseConditionDecl(condDecl, condRef);
                silentProbe_ = oldProbe;
                if (okDecl && check(TokenKind::RParen)) {
                    outOuterInit = initStmt;
                    outInit = condDecl;
                    outCond = condRef;
                    return true;
                }
                cursor_ = savedAfterInit;
            }
            outInit = initStmt;
            outCond = parseCommaExpression();
            return outCond != nullptr;
        };
        if (match(TokenKind::Semicolon)) {
            outCond = parseCommaExpression();
            return outCond != nullptr;
        }
        if (check(TokenKind::KwUsing)) {
            Stmt* aliasStmt = parseInitAliasStmt();
            if (aliasStmt == nullptr) {
                return false;
            }
            return parseConditionAfterInit(aliasStmt);
        }
        const size_t savedCond = cursor_;
        if (looksLikeDeclaration()) {
            const bool oldProbe = silentProbe_;
            silentProbe_ = true;
            Stmt* initDecl = parseVarDeclStmt();
            silentProbe_ = oldProbe;
            if (initDecl != nullptr) {
                return parseConditionAfterInit(initDecl);
            }
            cursor_ = savedCond;
            // Condition declaration without trailing semicolon: `if (int* p = get())`.
            return parseConditionDecl(outInit, outCond);
        }

        Expr* first = parseCommaExpression();
        if (first == nullptr) {
            return false;
        }
        if (match(TokenKind::Semicolon)) {
            auto* es = context_.create<ExprStmt>();
            es->location = first->location;
            es->expr = first;
            return parseConditionAfterInit(es);
        }
        outCond = first;
        return true;
    };

    // [ISO/IEC 14882:2024 §8.5.2] Selection statements: if [!] consteval, if constexpr, or if ([init;] cond).
    if (match(TokenKind::KwIf)) {
        const SourceLocation ifLoc = tokens_[cursor_ - 1].location;
        if (match(TokenKind::KwConsteval)
            || (check(TokenKind::Bang) && peekToken(1).kind == TokenKind::KwConsteval)) {
            auto* ic = context_.create<IfConstevalStmt>();
            ic->location = ifLoc;
            if (tokens_[cursor_ - 1].kind != TokenKind::KwConsteval) {
                advance(); // !
                advance(); // consteval
                ic->isNegated = true;
            }
            ic->constevalBranch = parseCompoundStmt();
            if (ic->constevalBranch == nullptr) {
                return nullptr;
            }
            if (match(TokenKind::KwElse)) {
                ic->runtimeBranch = parseCompoundStmt();
                if (ic->runtimeBranch == nullptr) {
                    return nullptr;
                }
            }
            return ic;
        }
        KnownTypeScopeGuard ifTypeGuard { knownTypeNames_, knownTypeNameCounts_, knownTypeNames_.size() };
        auto* ifStmt = context_.create<IfStmt>();
        ifStmt->location = ifLoc;
        ifStmt->isConstexpr = match(TokenKind::KwConstexpr);
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        Stmt* outerInit = nullptr;
        if (!parseConditionOrInit(outerInit, ifStmt->init, ifStmt->condition) || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        ifStmt->thenBranch = parseStatement();
        if (ifStmt->thenBranch == nullptr) {
            return nullptr;
        }
        if (match(TokenKind::KwElse)) {
            ifStmt->elseBranch = parseStatement();
            if (ifStmt->elseBranch == nullptr) {
                return nullptr;
            }
        }
        if (outerInit != nullptr) {
            auto* wrap = context_.create<CompoundStmt>();
            wrap->location = ifLoc;
            wrap->statements.push_back(outerInit);
            wrap->statements.push_back(ifStmt);
            return wrap;
        }
        return ifStmt;
    }

    // [ISO/IEC 14882:2024 §14] Structured exception handling try { ... } catch (...) { ... }.
    if (match(TokenKind::KwTry)) {
        auto* ts = context_.create<TryStmt>();
        ts->location = tokens_[cursor_ - 1].location;
        ts->tryBody = parseCompoundStmt();
        if (ts->tryBody == nullptr || !parseCatchClauses(ts->catches)) {
            return nullptr;
        }
        return ts;
    }

    // [ISO/IEC 14882:2024 §8.5.2] Switch selection statement with optional init-statement.
    if (match(TokenKind::KwSwitch)) {
        KnownTypeScopeGuard switchTypeGuard { knownTypeNames_, knownTypeNameCounts_, knownTypeNames_.size() };
        auto* sw = context_.create<SwitchStmt>();
        sw->location = tokens_[cursor_ - 1].location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        Stmt* outerInit = nullptr;
        if (!parseConditionOrInit(outerInit, sw->init, sw->condition)
            || !expect(TokenKind::RParen, ")")
            || !expect(TokenKind::LBrace, "{")) {
            return nullptr;
        }
        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            if (match(TokenKind::KwCase)) {
                SwitchCase sc;
                sc.isDefault = false;
                sc.value = parseExpression();
                if (sc.value == nullptr || !expect(TokenKind::Colon, ":")) {
                    return nullptr;
                }
                sw->cases.push_back(std::move(sc));
            } else if (match(TokenKind::KwDefault)) {
                SwitchCase sc;
                sc.isDefault = true;
                if (!expect(TokenKind::Colon, ":")) {
                    return nullptr;
                }
                sw->cases.push_back(std::move(sc));
            } else {
                Stmt* s = parseStatement();
                if (s == nullptr) {
                    return nullptr;
                }
                if (!sw->cases.empty()) {
                    sw->cases.back().body.push_back(s);
                } else {
                    sw->leadingStmts.push_back(s);
                }
            }
        }
        if (!expect(TokenKind::RBrace, "}")) {
            return nullptr;
        }
        if (outerInit != nullptr) {
            auto* wrap = context_.create<CompoundStmt>();
            wrap->location = sw->location;
            wrap->statements.push_back(outerInit);
            wrap->statements.push_back(sw);
            return wrap;
        }
        return sw;
    }

    // [ISO/IEC 14882:2024 §8.6.3] Do-while iteration statement.
    if (match(TokenKind::KwDo)) {
        auto* dw = context_.create<DoWhileStmt>();
        dw->location = tokens_[cursor_ - 1].location;
        dw->body = parseStatement();
        if (dw->body == nullptr || !expect(TokenKind::KwWhile, "while") || !expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        dw->condition = parseCommaExpression();
        if (dw->condition == nullptr || !expect(TokenKind::RParen, ")") || !expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return dw;
    }

    // [ISO/IEC 14882:2024 §8.6.2] While loop statement with optional condition declaration.
    if (match(TokenKind::KwWhile)) {
        const SourceLocation whileLoc = tokens_[cursor_ - 1].location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        if (looksLikeDeclaration()) {
            const SourceLocation declLoc = current().location;
            Type condType;
            if (!parseType(condType)) {
                return nullptr;
            }
            std::string condName;
            std::vector<DeclaratorChunk> condChunks;
            if (!parseDeclarator(condName, condChunks, true, false, false)) {
                return nullptr;
            }
            applyDeclaratorChunks(condType, condChunks);
            auto* condDecl = context_.create<VarDeclStmt>();
            condDecl->location = declLoc;
            condDecl->name = condName;
            condDecl->richType = condType;
            condDecl->type = condType.toTypeKind();
            if (match(TokenKind::Equal)) {
                condDecl->initializer = parseExpression();
                if (condDecl->initializer == nullptr) {
                    return nullptr;
                }
            } else if (match(TokenKind::LBrace)) {
                condDecl->hasBraceInit = true;
                while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                    Expr* elem = parseExpression();
                    if (elem == nullptr) {
                        return nullptr;
                    }
                    condDecl->initValues.push_back(elem);
                    condDecl->initDesignators.emplace_back();
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
                if (!expect(TokenKind::RBrace, "}")) {
                    return nullptr;
                }
            } else {
                reportError(DiagnosticId::ExpectedToken, current().location, "=");
                return nullptr;
            }
            if (!expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            Stmt* origBody = parseStatement();
            if (origBody == nullptr) {
                return nullptr;
            }
            auto* condRef = context_.create<DeclRefExpr>();
            condRef->location = declLoc;
            condRef->name = condName;
            auto* notCond = context_.create<UnaryExpr>();
            notCond->location = declLoc;
            notCond->op = UnaryOp::LogicalNot;
            notCond->operand = condRef;
            auto* brk = context_.create<BreakStmt>();
            brk->location = declLoc;
            auto* checkIf = context_.create<IfStmt>();
            checkIf->location = declLoc;
            checkIf->condition = notCond;
            checkIf->thenBranch = brk;
            auto* wrap = context_.create<CompoundStmt>();
            wrap->location = whileLoc;
            wrap->statements.push_back(condDecl);
            wrap->statements.push_back(checkIf);
            wrap->statements.push_back(origBody);
            auto* alwaysTrue = context_.create<BoolLiteralExpr>();
            alwaysTrue->location = whileLoc;
            alwaysTrue->value = true;
            auto* ws = context_.create<WhileStmt>();
            ws->location = whileLoc;
            ws->condition = alwaysTrue;
            ws->body = wrap;
            return ws;
        }
        auto* ws = context_.create<WhileStmt>();
        ws->location = whileLoc;
        ws->condition = parseCommaExpression();
        if (ws->condition == nullptr || !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        ws->body = parseStatement();
        if (ws->body == nullptr) {
            return nullptr;
        }
        return ws;
    }

    // [ISO/IEC 14882:2024 §8.6.4, §8.6.5] Classic and range-based for loop statements with init-statement.
    if (match(TokenKind::KwFor)) {
        KnownTypeScopeGuard forTypeGuard { knownTypeNames_, knownTypeNameCounts_, knownTypeNames_.size() };
        const SourceLocation forLoc = tokens_[cursor_ - 1].location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        auto tryParseRangeFor = [&](Stmt* initStmt) -> RangeForStmt* {
            const size_t saved = cursor_;
            const bool oldProbe = silentProbe_;
            silentProbe_ = true;
            bool hasIllegalStorage = false;
            SourceLocation storageLoc = forLoc;
            while (check(TokenKind::KwExtern) || check(TokenKind::KwStatic)
                || check(TokenKind::KwThreadLocal)
                || (check(TokenKind::Identifier) && current().lexeme == "register")) {
                hasIllegalStorage = true;
                storageLoc = current().location;
                advance();
            }
            Type probeType;
            const bool gotType = parseType(probeType);
            std::string probeName;
            std::vector<std::string> bindingNames;
            bool gotBinding = false;
            if (gotType && probeType.base == BaseTypeKind::Auto && match(TokenKind::LBracket)) {
                while (check(TokenKind::Identifier)) {
                    bindingNames.push_back(advance().lexeme);
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
                gotBinding = !bindingNames.empty() && match(TokenKind::RBracket);
            } else if (gotType && check(TokenKind::Identifier)) {
                probeName = advance().lexeme;
                gotBinding = true;
            }
            const bool isRangeFor = gotBinding && match(TokenKind::Colon);
            silentProbe_ = oldProbe;
            if (!isRangeFor) {
                cursor_ = saved;
                return nullptr;
            }
            if (hasIllegalStorage) {
                // [ISO/IEC 14882:2024 §8.6.5] Range-for declaration cannot use storage-class specifiers.
                diagnostics_.emitError(DiagnosticId::TypeMismatch, storageLoc, "range-for variable storage class");
            }
            auto* rf = context_.create<RangeForStmt>();
            rf->location = forLoc;
            rf->init = initStmt;
            rf->varType = probeType;
            rf->varName = std::move(probeName);
            rf->bindingNames = std::move(bindingNames);
            rf->isRef = probeType.isReference;
            rf->rangeExpr = parseCommaExpression();
            if (rf->rangeExpr == nullptr || !expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            rf->body = parseStatement();
            if (rf->body == nullptr) {
                return nullptr;
            }
            return rf;
        };

        if (!check(TokenKind::Semicolon)) {
            if (RangeForStmt* rf = tryParseRangeFor(nullptr)) {
                return rf;
            }
        }
        Stmt* initStmt = nullptr;
        if (!match(TokenKind::Semicolon)) {
            if (check(TokenKind::KwUsing)) {
                initStmt = parseInitAliasStmt();
            } else if (looksLikeDeclaration()) {
                initStmt = parseVarDeclStmt();
            } else {
                auto* initExpr = context_.create<ExprStmt>();
                initExpr->location = current().location;
                initExpr->expr = parseCommaExpression();
                if (initExpr->expr == nullptr || !expect(TokenKind::Semicolon, ";")) {
                    return nullptr;
                }
                initStmt = initExpr;
            }
            if (initStmt == nullptr) {
                return nullptr;
            }
            if (!check(TokenKind::Semicolon)) {
                if (RangeForStmt* rf = tryParseRangeFor(initStmt)) {
                    return rf;
                }
            }
        }
        auto* fs = context_.create<ForStmt>();
        fs->location = forLoc;
        fs->init = initStmt;
        if (!check(TokenKind::Semicolon)) {
            fs->condition = parseCommaExpression();
            if (fs->condition == nullptr) {
                return nullptr;
            }
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        if (!check(TokenKind::RParen)) {
            fs->increment = parseCommaExpression();
            if (fs->increment == nullptr) {
                return nullptr;
            }
        }
        if (!expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        fs->body = parseStatement();
        if (fs->body == nullptr) {
            return nullptr;
        }
        return fs;
    }

    if (match(TokenKind::KwGoto)) {
        auto* gs = context_.create<GotoStmt>();
        gs->location = tokens_[cursor_ - 1].location;
        if (!check(TokenKind::Identifier)) {
            reportError(DiagnosticId::ExpectedToken, current().location, "label");
            return nullptr;
        }
        gs->targetLabel = advance().lexeme;
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return gs;
    }

    if (match(TokenKind::KwBreak)) {
        auto* bs = context_.create<BreakStmt>();
        bs->location = tokens_[cursor_ - 1].location;
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return bs;
    }

    if (match(TokenKind::KwContinue)) {
        auto* cs = context_.create<ContinueStmt>();
        cs->location = tokens_[cursor_ - 1].location;
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return cs;
    }

    if (check(TokenKind::KwAsm)) {
        return parseAsmStmt();
    }

    auto* exprStmt = context_.create<ExprStmt>();
    exprStmt->location = current().location;
    exprStmt->expr = parseCommaExpression();
    if (exprStmt->expr == nullptr) {
        return nullptr;
    }
    if (!expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return exprStmt;
}

Stmt* Parser::parseStructuredBindingStmt(bool isStatic, bool isThreadLocal)
{
    auto* sb = context_.create<StructuredBindingStmt>();
    sb->location = current().location;
    sb->isStatic = isStatic;
    sb->isThreadLocal = isThreadLocal;
    if (!parseType(sb->declType)) {
        return nullptr;
    }
    if (!expect(TokenKind::LBracket, "[")) {
        return nullptr;
    }
    while (!check(TokenKind::RBracket) && !check(TokenKind::EndOfFile)) {
        if (!check(TokenKind::Identifier)) {
            reportError(DiagnosticId::ExpectedToken, current().location, "structured binding identifier");
            return nullptr;
        }
        sb->names.push_back(advance().lexeme);
        if (!match(TokenKind::Comma)) {
            break;
        }
    }
    if (sb->names.empty()) {
        reportError(DiagnosticId::ExpectedToken, current().location, "structured binding identifier");
        return nullptr;
    }
    if (!expect(TokenKind::RBracket, "]")) {
        return nullptr;
    }
    if (match(TokenKind::Equal) || match(TokenKind::LBrace) || match(TokenKind::LParen)) {
        const TokenKind openTok = tokens_[cursor_ - 1].kind;
        sb->initializer = parseExpression();
        if (sb->initializer == nullptr) {
            return nullptr;
        }
        if (openTok == TokenKind::LBrace && !expect(TokenKind::RBrace, "}")) {
            return nullptr;
        }
        if (openTok == TokenKind::LParen && !expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
    } else {
        reportError(DiagnosticId::ExpectedToken, current().location, "=");
        return nullptr;
    }
    if (!expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return sb;
}

Stmt* Parser::parseVarDeclStmt(
    bool isStatic,
    bool isConstexpr,
    bool isConstinit,
    bool isThreadLocal,
    uint64_t alignAsBytes)
{
    const SourceLocation startLoc = current().location;
    bool leadingConst = false;
    bool leadingVolatile = false;
    while (check(TokenKind::KwStatic) || check(TokenKind::KwConstexpr) || check(TokenKind::KwConstinit)
        || check(TokenKind::KwThreadLocal) || check(TokenKind::KwAlignas)
        || (check(TokenKind::Identifier) && current().lexeme == "register")
        || ((check(TokenKind::KwConst) || check(TokenKind::KwVolatile))
            && (peekToken(1).kind == TokenKind::KwConstinit || peekToken(1).kind == TokenKind::KwConstexpr
                || peekToken(1).kind == TokenKind::KwStatic || peekToken(1).kind == TokenKind::KwThreadLocal))) {
        if (match(TokenKind::KwConst)) {
            leadingConst = true;
        } else if (match(TokenKind::KwVolatile)) {
            leadingVolatile = true;
        } else if (match(TokenKind::KwStatic)) {
            isStatic = true;
        } else if (match(TokenKind::KwConstexpr)) {
            isConstexpr = true;
        } else if (match(TokenKind::KwConstinit)) {
            isConstinit = true;
        } else if (match(TokenKind::KwThreadLocal)) {
            isThreadLocal = true;
        } else if (check(TokenKind::Identifier) && current().lexeme == "register") {
            advance();
        } else if (!parseAlignas(alignAsBytes)) {
            return nullptr;
        }
    }

    // Check for C++17/23 structured binding: [cv] auto [&/&&] [id0, id1, ...] = expr;.
    {
        const size_t savedBind = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        Type probeAuto;
        const bool isSb = parseType(probeAuto) && probeAuto.base == BaseTypeKind::Auto && check(TokenKind::LBracket);
        silentProbe_ = oldProbe;
        cursor_ = savedBind;
        if (isSb) {
            return parseStructuredBindingStmt(isStatic, isThreadLocal);
        }
    }

    auto* decl = context_.create<VarDeclStmt>();
    decl->location = startLoc;
    decl->isStatic = isStatic;
    decl->isConstexpr = isConstexpr;
    decl->isConstinit = isConstinit;
    decl->isThreadLocal = isThreadLocal;
    decl->alignAsBytes = alignAsBytes;

    if (!parseType(decl->richType)) {
        return nullptr;
    }
    if (leadingConst) {
        if (decl->richType.isPointer() || decl->richType.isReference) {
            decl->richType.isPointeeConst = true;
        } else {
            decl->richType.isConst = true;
        }
    }
    if (leadingVolatile) {
        decl->richType.isVolatile = true;
    }

    const Type baseVarType = decl->richType;
    std::vector<DeclaratorChunk> chunks;
    if (!parseDeclarator(decl->name, chunks, true, false, false)) {
        return nullptr;
    }
    applyDeclaratorChunks(decl->richType, chunks);
    decl->type = decl->richType.toTypeKind();
    {
        bool ignoredPacked = false;
        parseAttributes(ignoredPacked);
    }

    // [ISO/IEC 14882:2024 §6.5] Handle block-scope function prototype (e.g. int f(int);).
    if (check(TokenKind::LParen)) {
        const size_t savedFn = cursor_;
        const bool oldProbe = silentProbe_;
        silentProbe_ = true;
        advance(); // '('
        bool looksLikeProto = isBuiltinTypeToken(current().kind) || check(TokenKind::KwAuto);
        if (!looksLikeProto && check(TokenKind::Identifier)) {
            looksLikeProto = isKnownTypeName(current().lexeme);
        }
        std::vector<ParamDecl> protoParams;
        bool protoVariadic = false;
        bool okProto = looksLikeProto && parseParamList(protoParams, false, true, &protoVariadic)
            && check(TokenKind::Semicolon);
        if (okProto) {
            // [ISO/IEC 14882:2024 §8.9] Reject unresolved qualified non-type names in block-scope prototype probe.
            for (const ParamDecl& p : protoParams) {
                if (p.name.rfind("__anon_param_", 0) == 0
                    && p.richType.base == BaseTypeKind::Struct
                    && !p.richType.hasTemplateArgs) {
                    const size_t sep = p.richType.structName.rfind("::");
                    const std::string leaf = (sep == std::string::npos)
                        ? p.richType.structName
                        : p.richType.structName.substr(sep + 2);
                    if (!isKnownTypeName(p.richType.structName) && !isKnownTypeName(leaf)) {
                        okProto = false;
                        break;
                    }
                }
            }
        }
        silentProbe_ = oldProbe;
        if (okProto) {
            auto* proto = context_.create<FunctionDecl>();
            proto->location = startLoc;
            proto->name = decl->name;
            proto->qualifiedName = decl->name;
            proto->linkage = currentFunctionLinkage_;
            proto->returnRichType = decl->richType;
            proto->returnType = decl->richType.toTypeKind();
            proto->params = std::move(protoParams);
            proto->isVariadic = protoVariadic;
            proto->isDeclarationOnly = true;
            pendingFunctions_.push_back(proto);
            advance(); // ';'
            auto* empty = context_.create<CompoundStmt>();
            empty->location = startLoc;
            return empty;
        }
        cursor_ = savedFn;
    }

    // Parse optional GNU register asm binding: register uint64_t r10 asm("r10") = val;
    if (match(TokenKind::KwAsm)) {
        if (!expect(TokenKind::LParen, "(") || !check(TokenKind::StringLiteral)) {
            reportError(DiagnosticId::InvalidInlineAsm, current().location, "register asm binding");
            return nullptr;
        }
        decl->asmRegister = advance().lexeme;
        if (!expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
    }

    if (match(TokenKind::Equal)) {
        if (match(TokenKind::LBrace)) {
            while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
                std::string desig;
                if (match(TokenKind::Dot)) {
                    if (!check(TokenKind::Identifier)) {
                        reportError(DiagnosticId::ExpectedToken, current().location, "field designator");
                        return nullptr;
                    }
                    desig = advance().lexeme;
                    if (!match(TokenKind::Equal) && !check(TokenKind::LBrace)) {
                        reportError(DiagnosticId::ExpectedToken, current().location, "=");
                        return nullptr;
                    }
                }
                Expr* elem = parseExpression();
                if (elem == nullptr) {
                    return nullptr;
                }
                if (match(TokenKind::Ellipsis)) {
                    auto* pack = context_.create<PackExpansionExpr>();
                    pack->location = elem->location;
                    pack->pattern = elem;
                    elem = pack;
                }
                decl->initValues.push_back(elem);
                decl->initDesignators.push_back(std::move(desig));
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
            decl->hasBraceInit = true;
            if (!expect(TokenKind::RBrace, "}")) {
                return nullptr;
            }
            bool hasPackElem = false;
            for (const Expr* iv : decl->initValues) {
                if (dynamic_cast<const PackExpansionExpr*>(iv) != nullptr) {
                    hasPackElem = true;
                    break;
                }
            }
            if (!hasPackElem && decl->richType.arrayLength == 0 && !decl->initValues.empty()
                && decl->richType.canonicalType.isValid()
                && context_.types().kindOf(decl->richType.canonicalType) == TypeNodeKind::Array) {
                decl->richType.arrayLength = decl->initValues.size();
                if (decl->richType.canonicalType.isValid()
                    && context_.types().kindOf(decl->richType.canonicalType) == TypeNodeKind::Array) {
                    const QualType elemQt = context_.types().nodeOf(decl->richType.canonicalType.id).elementType;
                    decl->richType.canonicalType = context_.types().getArrayOf(elemQt, decl->richType.arrayLength);
                } else if (decl->richType.canonicalType.isValid()) {
                    decl->richType.canonicalType = context_.types().getArrayOf(
                        decl->richType.canonicalType, decl->richType.arrayLength, decl->richType.arrayLengthParam);
                }
            }
        } else {
            decl->initializer = parseExpression();
            if (decl->initializer == nullptr) {
                return nullptr;
            }
            if (auto* strLit = dynamic_cast<StringLiteralExpr*>(decl->initializer);
                strLit != nullptr && decl->richType.arrayLength == 0 && decl->richType.arrayLengthParam.empty()
                && decl->richType.arrayLengthExpr == nullptr && decl->richType.canonicalType.isValid()
                && context_.types().kindOf(decl->richType.canonicalType) == TypeNodeKind::Array) {
                // [ISO/IEC 14882:2024 §9.4.3] Deduce char array bound from string literal initializer.
                decl->richType.arrayLength = strLit->value.size() + 1u;
                const QualType elemQt = context_.types().nodeOf(decl->richType.canonicalType.id).elementType;
                decl->richType.canonicalType = context_.types().getArrayOf(elemQt, decl->richType.arrayLength);
            }
        }
    } else if (match(TokenKind::LParen)) {
        if (!check(TokenKind::RParen)) {
            while (true) {
                Expr* arg = parseExpression();
                if (arg == nullptr) {
                    return nullptr;
                }
                decl->initValues.push_back(arg);
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
        }
        if (!expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        if (decl->initValues.size() == 1 && decl->richType.base != BaseTypeKind::Struct) {
            decl->initializer = decl->initValues[0];
            decl->initValues.clear();
        }
    } else if (match(TokenKind::LBrace)) {
        decl->hasBraceInit = true;
        while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
            std::string desig;
            if (match(TokenKind::Dot)) {
                if (!check(TokenKind::Identifier)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "field designator");
                    return nullptr;
                }
                desig = advance().lexeme;
                if (!match(TokenKind::Equal) && !check(TokenKind::LBrace)) {
                    reportError(DiagnosticId::ExpectedToken, current().location, "=");
                    return nullptr;
                }
            }
            Expr* elem = parseExpression();
            if (elem == nullptr) {
                return nullptr;
            }
            if (match(TokenKind::Ellipsis)) {
                auto* pack = context_.create<PackExpansionExpr>();
                pack->location = elem->location;
                pack->pattern = elem;
                elem = pack;
            }
            decl->initValues.push_back(elem);
            decl->initDesignators.push_back(std::move(desig));
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        if (!expect(TokenKind::RBrace, "}")) {
            return nullptr;
        }
    }

    if (check(TokenKind::Comma)) {
        // [ISO/IEC 14882:2024 §9.3] Support comma-separated local declarators (e.g. int a = 1, b = 2;).
        auto* wrap = context_.create<CompoundStmt>();
        wrap->location = startLoc;
        wrap->statements.push_back(decl);
        while (match(TokenKind::Comma)) {
            auto* nextDecl = context_.create<VarDeclStmt>();
            nextDecl->location = current().location;
            nextDecl->isStatic = isStatic;
            nextDecl->isConstexpr = isConstexpr;
            nextDecl->isConstinit = isConstinit;
            nextDecl->isThreadLocal = isThreadLocal;
            nextDecl->alignAsBytes = alignAsBytes;
            nextDecl->richType = baseVarType;
            std::vector<DeclaratorChunk> nextChunks;
            if (!parseDeclarator(nextDecl->name, nextChunks, true, false, false)) {
                return nullptr;
            }
            applyDeclaratorChunks(nextDecl->richType, nextChunks);
            nextDecl->type = nextDecl->richType.toTypeKind();
            if (match(TokenKind::Equal)) {
                if (match(TokenKind::LBrace)) {
                    InitListExpr* il = parseBracedInitList(tokens_[cursor_ - 1].location);
                    if (il == nullptr) {
                        return nullptr;
                    }
                    nextDecl->initValues = std::move(il->elements);
                    nextDecl->initDesignators = std::move(il->designators);
                    nextDecl->hasBraceInit = true;
                } else {
                    nextDecl->initializer = parseAssignment();
                    if (nextDecl->initializer == nullptr) {
                        return nullptr;
                    }
                }
            } else if (match(TokenKind::LBrace)) {
                InitListExpr* il = parseBracedInitList(tokens_[cursor_ - 1].location);
                if (il == nullptr) {
                    return nullptr;
                }
                nextDecl->initValues = std::move(il->elements);
                nextDecl->initDesignators = std::move(il->designators);
                nextDecl->hasBraceInit = true;
            } else if (match(TokenKind::LParen)) {
                if (!check(TokenKind::RParen)) {
                    while (true) {
                        Expr* arg = parseAssignment();
                        if (arg == nullptr) {
                            return nullptr;
                        }
                        nextDecl->initValues.push_back(arg);
                        if (!match(TokenKind::Comma)) {
                            break;
                        }
                    }
                }
                if (!expect(TokenKind::RParen, ")")) {
                    return nullptr;
                }
                if (nextDecl->initValues.size() == 1 && nextDecl->richType.base != BaseTypeKind::Struct) {
                    nextDecl->initializer = nextDecl->initValues[0];
                    nextDecl->initValues.clear();
                }
            }
            wrap->statements.push_back(nextDecl);
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return wrap;
    }

    if (!expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return decl;
}

Stmt* Parser::parseAsmStmt()
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::KwAsm, "asm")) {
        return nullptr;
    }
    auto* stmt = context_.create<AsmStmt>();
    stmt->location = startLoc;
    stmt->isVolatile = match(TokenKind::KwVolatile);

    if (!expect(TokenKind::LParen, "(")) {
        return nullptr;
    }
    if (!check(TokenKind::StringLiteral)) {
        reportError(DiagnosticId::InvalidInlineAsm, current().location, "assembly template");
        return nullptr;
    }
    while (check(TokenKind::StringLiteral)) {
        stmt->asmTemplate.append(advance().lexeme);
    }

    std::vector<std::pair<std::string, size_t>> namedOperands;
    size_t operandIndex = 0;
    auto parseOperandList = [&](std::vector<AsmOperand>& outList) -> bool {
        if (check(TokenKind::Colon) || check(TokenKind::ColonColon) || check(TokenKind::RParen)) {
            return true;
        }
        while (true) {
            if (match(TokenKind::LBracket)) {
                if (!check(TokenKind::Identifier)) {
                    reportError(DiagnosticId::InvalidInlineAsm, current().location, "operand name");
                    return false;
                }
                namedOperands.emplace_back(advance().lexeme, operandIndex);
                if (!expect(TokenKind::RBracket, "]")) {
                    return false;
                }
            }
            if (!check(TokenKind::StringLiteral)) {
                reportError(DiagnosticId::InvalidInlineAsm, current().location, "operand constraint");
                return false;
            }
            AsmOperand op;
            op.constraint = advance().lexeme;
            if (!expect(TokenKind::LParen, "(")) {
                return false;
            }
            op.expr = parseExpression();
            if (op.expr == nullptr || !expect(TokenKind::RParen, ")")) {
                return false;
            }
            outList.push_back(std::move(op));
            ++operandIndex;
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
        return true;
    };

    auto parseClobbers = [&]() {
        while (check(TokenKind::StringLiteral)) {
            stmt->clobbers.push_back(advance().lexeme);
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
    };

    if (match(TokenKind::Colon)) {
        if (!parseOperandList(stmt->outputs)) {
            return nullptr;
        }
        if (match(TokenKind::Colon)) {
            if (!parseOperandList(stmt->inputs)) {
                return nullptr;
            }
            if (match(TokenKind::Colon)) {
                parseClobbers();
            }
        } else if (match(TokenKind::ColonColon)) {
            parseClobbers();
        }
    } else if (match(TokenKind::ColonColon)) {
        if (match(TokenKind::Colon)) {
            parseClobbers();
        } else {
            if (!parseOperandList(stmt->inputs)) {
                return nullptr;
            }
            if (match(TokenKind::Colon)) {
                parseClobbers();
            }
        }
    }

    // Rewrite GNU named operand references (%[name]) to numeric operand indices (%N).
    for (const auto& [opName, opIdx] : namedOperands) {
        const std::string needle = "%[" + opName + "]";
        const std::string repl = "%" + std::to_string(opIdx);
        size_t pos = 0;
        while ((pos = stmt->asmTemplate.find(needle, pos)) != std::string::npos) {
            stmt->asmTemplate.replace(pos, needle.size(), repl);
            pos += repl.size();
        }
    }

    if (!expect(TokenKind::RParen, ")") || !expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return stmt;
}

} // namespace compiler
