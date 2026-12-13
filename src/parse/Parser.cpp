/**
 * @file Parser.cpp
 * @brief Recursive-descent C++23 parser implementation.
 */
#include "compiler/parse/Parser.hpp"

#include <limits>

namespace compiler {

Parser::Parser(const std::vector<Token>& tokens, ASTContext& context, DiagnosticsEngine& diagnostics)
    : tokens_(tokens)
    , context_(context)
    , diagnostics_(diagnostics)
{
}

TranslationUnit* Parser::parseTranslationUnit()
{
    auto* tu = context_.create<TranslationUnit>();
    if (!tokens_.empty()) {
        tu->location = tokens_[0].location;
    }

    while (!check(TokenKind::EndOfFile)) {
        FunctionDecl* fn = parseFunctionDecl();
        if (fn == nullptr) {
            return nullptr;
        }
        tu->functions.push_back(fn);
    }
    return tu;
}

FunctionDecl* Parser::parseFunctionDecl()
{
    auto* fn = context_.create<FunctionDecl>();
    fn->location = current().location;

    // [ISO/IEC 14882:2024 §9.11] Linkage specification: extern "C".
    if (match(TokenKind::KwExtern)) {
        if (!check(TokenKind::StringLiteral) || current().lexeme != "C") {
            diagnostics_.emitError(DiagnosticId::ExpectedToken, current().location, "\"C\"");
            return nullptr;
        }
        advance();
        fn->linkage = LinkageKind::ExternC;
    }

    if (!parseType(fn->returnType)) {
        return nullptr;
    }

    if (!check(TokenKind::Identifier)) {
        diagnostics_.emitError(DiagnosticId::ExpectedToken, current().location, "function identifier");
        return nullptr;
    }
    fn->name = advance().lexeme;

    if (!expect(TokenKind::LParen, "(")) {
        return nullptr;
    }

    if (!check(TokenKind::RParen)) {
        while (true) {
            ParamDecl param;
            param.location = current().location;
            if (!parseType(param.type)) {
                return nullptr;
            }
            if (!check(TokenKind::Identifier)) {
                diagnostics_.emitError(DiagnosticId::ExpectedToken, current().location, "parameter identifier");
                return nullptr;
            }
            param.name = advance().lexeme;
            fn->params.push_back(std::move(param));

            if (!match(TokenKind::Comma)) {
                break;
            }
        }
    }

    if (!expect(TokenKind::RParen, ")")) {
        return nullptr;
    }

    if (match(TokenKind::Semicolon)) {
        fn->isDeclarationOnly = true;
        return fn;
    }

    fn->body = parseCompoundStmt();
    if (fn->body == nullptr) {
        return nullptr;
    }
    fn->isDeclarationOnly = false;
    return fn;
}

bool Parser::parseType(TypeKind& outType)
{
    if (match(TokenKind::KwInt)) {
        outType = TypeKind::Int32;
        return true;
    }
    if (match(TokenKind::KwLong)) {
        outType = TypeKind::Int64;
        return true;
    }
    if (match(TokenKind::KwBool)) {
        outType = TypeKind::Bool;
        return true;
    }
    if (match(TokenKind::KwVoid)) {
        outType = TypeKind::Void;
        return true;
    }
    diagnostics_.emitError(DiagnosticId::ExpectedType, current().location, current().lexeme);
    return false;
}

CompoundStmt* Parser::parseCompoundStmt()
{
    const SourceLocation startLoc = current().location;
    if (!expect(TokenKind::LBrace, "{")) {
        return nullptr;
    }

    auto* block = context_.create<CompoundStmt>();
    block->location = startLoc;

    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        Stmt* stmt = parseStatement();
        if (stmt == nullptr) {
            return nullptr;
        }
        block->statements.push_back(stmt);
    }

    if (!expect(TokenKind::RBrace, "}")) {
        return nullptr;
    }
    return block;
}

Stmt* Parser::parseStatement()
{
    if (check(TokenKind::LBrace)) {
        return parseCompoundStmt();
    }

    if (check(TokenKind::KwInt) || check(TokenKind::KwLong) || check(TokenKind::KwBool)) {
        return parseVarDeclStmt();
    }

    if (match(TokenKind::KwReturn)) {
        auto* ret = context_.create<ReturnStmt>();
        ret->location = current().location;
        if (!check(TokenKind::Semicolon)) {
            ret->value = parseExpression();
            if (ret->value == nullptr) {
                return nullptr;
            }
        }
        if (!expect(TokenKind::Semicolon, ";")) {
            return nullptr;
        }
        return ret;
    }

    // [ISO/IEC 14882:2024 §8.5.2] Selection statement if (condition) stmt [else stmt].
    if (match(TokenKind::KwIf)) {
        auto* ifStmt = context_.create<IfStmt>();
        ifStmt->location = current().location;
        if (!expect(TokenKind::LParen, "(")) {
            return nullptr;
        }
        ifStmt->condition = parseExpression();
        if (ifStmt->condition == nullptr) {
            return nullptr;
        }
        if (!expect(TokenKind::RParen, ")")) {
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
        return ifStmt;
    }

    auto* exprStmt = context_.create<ExprStmt>();
    exprStmt->location = current().location;
    exprStmt->expr = parseExpression();
    if (exprStmt->expr == nullptr) {
        return nullptr;
    }
    if (!expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return exprStmt;
}

Stmt* Parser::parseVarDeclStmt()
{
    auto* decl = context_.create<VarDeclStmt>();
    decl->location = current().location;
    if (!parseType(decl->type)) {
        return nullptr;
    }
    if (!check(TokenKind::Identifier)) {
        diagnostics_.emitError(DiagnosticId::ExpectedToken, current().location, "variable identifier");
        return nullptr;
    }
    decl->name = advance().lexeme;

    if (match(TokenKind::Equal)) {
        decl->initializer = parseExpression();
        if (decl->initializer == nullptr) {
            return nullptr;
        }
    }

    if (!expect(TokenKind::Semicolon, ";")) {
        return nullptr;
    }
    return decl;
}

Expr* Parser::parseExpression()
{
    return parseAssignment();
}

Expr* Parser::parseAssignment()
{
    Expr* lhs = parseEquality();
    if (lhs == nullptr) {
        return nullptr;
    }

    if (match(TokenKind::Equal)) {
        const SourceLocation loc = current().location;
        Expr* rhs = parseAssignment();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* assign = context_.create<BinaryExpr>();
        assign->location = loc;
        assign->op = BinaryOp::Assign;
        assign->lhs = lhs;
        assign->rhs = rhs;
        return assign;
    }
    return lhs;
}

Expr* Parser::parseEquality()
{
    Expr* lhs = parseRelational();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(TokenKind::EqualEqual) || check(TokenKind::BangEqual)) {
        const Token opTok = advance();
        Expr* rhs = parseRelational();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op = (opTok.kind == TokenKind::EqualEqual) ? BinaryOp::Eq : BinaryOp::Ne;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseRelational()
{
    Expr* lhs = parseBitOr();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(TokenKind::Less) || check(TokenKind::LessEqual) || check(TokenKind::Greater) || check(TokenKind::GreaterEqual)) {
        const Token opTok = advance();
        Expr* rhs = parseBitOr();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        if (opTok.kind == TokenKind::Less) {
            expr->op = BinaryOp::Lt;
        } else if (opTok.kind == TokenKind::LessEqual) {
            expr->op = BinaryOp::Le;
        } else if (opTok.kind == TokenKind::Greater) {
            expr->op = BinaryOp::Gt;
        } else {
            expr->op = BinaryOp::Ge;
        }
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseBitOr()
{
    Expr* lhs = parseBitXor();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (match(TokenKind::Pipe)) {
        Expr* rhs = parseBitXor();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = lhs->location;
        expr->op = BinaryOp::BitOr;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseBitXor()
{
    Expr* lhs = parseBitAnd();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (match(TokenKind::Caret)) {
        Expr* rhs = parseBitAnd();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = lhs->location;
        expr->op = BinaryOp::BitXor;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseBitAnd()
{
    Expr* lhs = parseShift();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (match(TokenKind::Amp)) {
        Expr* rhs = parseShift();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = lhs->location;
        expr->op = BinaryOp::BitAnd;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseShift()
{
    Expr* lhs = parseAdditive();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(TokenKind::ShiftLeft) || check(TokenKind::ShiftRight)) {
        const Token opTok = advance();
        Expr* rhs = parseAdditive();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op = (opTok.kind == TokenKind::ShiftLeft) ? BinaryOp::Shl : BinaryOp::Shr;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseAdditive()
{
    Expr* lhs = parseMultiplicative();
    if (lhs == nullptr) {
        return nullptr;
    }

    while (check(TokenKind::Plus) || check(TokenKind::Minus)) {
        const Token opTok = advance();
        Expr* rhs = parseMultiplicative();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        expr->op = (opTok.kind == TokenKind::Plus) ? BinaryOp::Add : BinaryOp::Sub;
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseMultiplicative()
{
    Expr* lhs = parseUnary();
    if (lhs == nullptr) {
        return nullptr;
    }

    // [ISO/IEC 14882:2024 §7.6.5] Multiplicative operators bind tighter than additive operators.
    while (check(TokenKind::Star) || check(TokenKind::Slash) || check(TokenKind::Percent)) {
        const Token opTok = advance();
        Expr* rhs = parseUnary();
        if (rhs == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<BinaryExpr>();
        expr->location = opTok.location;
        if (opTok.kind == TokenKind::Star) {
            expr->op = BinaryOp::Mul;
        } else if (opTok.kind == TokenKind::Slash) {
            expr->op = BinaryOp::Div;
        } else {
            expr->op = BinaryOp::Mod;
        }
        expr->lhs = lhs;
        expr->rhs = rhs;
        lhs = expr;
    }
    return lhs;
}

Expr* Parser::parseUnary()
{
    if (check(TokenKind::Minus) || check(TokenKind::Tilde) || check(TokenKind::Bang)) {
        const Token opTok = advance();
        Expr* operand = parseUnary();
        if (operand == nullptr) {
            return nullptr;
        }
        auto* expr = context_.create<UnaryExpr>();
        expr->location = opTok.location;
        if (opTok.kind == TokenKind::Minus) {
            expr->op = UnaryOp::Negate;
        } else if (opTok.kind == TokenKind::Tilde) {
            expr->op = UnaryOp::BitNot;
        } else {
            expr->op = UnaryOp::LogicalNot;
        }
        expr->operand = operand;
        return expr;
    }
    return parsePrimary();
}

Expr* Parser::parsePrimary()
{
    if (check(TokenKind::IntLiteral)) {
        const Token tok = advance();
        auto* lit = context_.create<IntLiteralExpr>();
        lit->location = tok.location;
        lit->value = tok.intValue;
        lit->is64Bit = tok.intValue > std::numeric_limits<int32_t>::max() || tok.intValue < std::numeric_limits<int32_t>::min();
        return lit;
    }

    if (check(TokenKind::KwTrue) || check(TokenKind::KwFalse)) {
        const Token tok = advance();
        auto* lit = context_.create<BoolLiteralExpr>();
        lit->location = tok.location;
        lit->value = (tok.kind == TokenKind::KwTrue);
        return lit;
    }

    if (check(TokenKind::Identifier)) {
        const Token ident = advance();
        if (match(TokenKind::LParen)) {
            auto* call = context_.create<CallExpr>();
            call->location = ident.location;
            call->callee = ident.lexeme;
            if (!check(TokenKind::RParen)) {
                while (true) {
                    Expr* arg = parseExpression();
                    if (arg == nullptr) {
                        return nullptr;
                    }
                    call->args.push_back(arg);
                    if (!match(TokenKind::Comma)) {
                        break;
                    }
                }
            }
            if (!expect(TokenKind::RParen, ")")) {
                return nullptr;
            }
            return call;
        }

        auto* ref = context_.create<DeclRefExpr>();
        ref->location = ident.location;
        ref->name = ident.lexeme;
        return ref;
    }

    if (match(TokenKind::LParen)) {
        Expr* inner = parseExpression();
        if (inner == nullptr) {
            return nullptr;
        }
        if (!expect(TokenKind::RParen, ")")) {
            return nullptr;
        }
        return inner;
    }

    diagnostics_.emitError(DiagnosticId::ExpectedExpression, current().location, current().lexeme);
    return nullptr;
}

const Token& Parser::current() const
{
    if (cursor_ < tokens_.size()) {
        return tokens_[cursor_];
    }
    return tokens_.back();
}

bool Parser::check(TokenKind kind) const
{
    return current().kind == kind;
}

bool Parser::match(TokenKind kind)
{
    if (!check(kind)) {
        return false;
    }
    advance();
    return true;
}

bool Parser::expect(TokenKind kind, const char* detail)
{
    if (match(kind)) {
        return true;
    }
    diagnostics_.emitError(DiagnosticId::ExpectedToken, current().location, detail);
    return false;
}

const Token& Parser::advance()
{
    const Token& tok = current();
    if (cursor_ + 1 < tokens_.size()) {
        ++cursor_;
    }
    return tok;
}

} // namespace compiler
