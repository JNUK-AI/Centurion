/**
 * @file ParserDeclInternal.hpp
 * @brief Internal shared guards, structs, tables, and helpers for split ParserDecl translation units.
 */
#pragma once

#include "ParserInternal.hpp"
#include "compiler/parse/Parser.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace compiler::parse {

/// @cond INTERNAL

struct ScopedNamespacePop {
    std::vector<std::string>& stack;
    size_t count { 0u };
    explicit ScopedNamespacePop(std::vector<std::string>& s)
        : stack(s)
    {
    }
    ScopedNamespacePop(const ScopedNamespacePop&)            = delete;
    ScopedNamespacePop& operator=(const ScopedNamespacePop&) = delete;
    ScopedNamespacePop(ScopedNamespacePop&&)                 = delete;
    ScopedNamespacePop& operator=(ScopedNamespacePop&&)      = delete;
    ~ScopedNamespacePop()
    {
        for (size_t i = 0; (i < count) && !stack.empty(); ++i) {
            stack.pop_back();
        }
    }
};

struct ScopedKnownTypePop {
    std::vector<std::string>& names;
    std::unordered_map<std::string, uint32_t>& counts;
    const std::vector<std::string>& toRemove;
    ScopedKnownTypePop(std::vector<std::string>& n, std::unordered_map<std::string, uint32_t>& c,
        const std::vector<std::string>& removeList)
        : names(n)
        , counts(c)
        , toRemove(removeList)
    {
    }
    ScopedKnownTypePop(const ScopedKnownTypePop&)            = delete;
    ScopedKnownTypePop& operator=(const ScopedKnownTypePop&) = delete;
    ScopedKnownTypePop(ScopedKnownTypePop&&)                 = delete;
    ScopedKnownTypePop& operator=(ScopedKnownTypePop&&)      = delete;
    ~ScopedKnownTypePop()
    {
        for (size_t i = 0u; i < toRemove.size(); ++i) {
            const std::string& target         = toRemove[i];
            const decltype((counts).end()) it = counts.find(target);
            if (it == counts.end()) {
                continue;
            }
            if (it->second <= 1u) {
                counts.erase(it);
            } else {
                --it->second;
            }
            for (size_t j = names.size(); j > 0u; --j) {
                if (names[j - 1u] == target) {
                    names.erase(names.begin() + static_cast<std::ptrdiff_t>(j - 1u));
                    break;
                }
            }
        }
    }
};

struct ScopedBoolGuard {
    bool& flag;
    bool saved;
    ScopedBoolGuard(bool& f, bool value)
        : flag(f)
        , saved(f)
    {
        flag = value;
    }
    ScopedBoolGuard(const ScopedBoolGuard&)            = delete;
    ScopedBoolGuard& operator=(const ScopedBoolGuard&) = delete;
    ScopedBoolGuard(ScopedBoolGuard&&)                 = delete;
    ScopedBoolGuard& operator=(ScopedBoolGuard&&)      = delete;
    ~ScopedBoolGuard()
    {
        flag = saved;
    }
};

struct TemplateDeclSpecs {
    bool isInline { false };
    bool isConstexpr { false };
    bool isConsteval { false };
    bool isStatic { false };
    bool isConstinit { false };
    bool isThreadLocal { false };
    bool isExplicitConv { false };
    Expr* explicitConvCond { nullptr };
    bool isWeak { false };
    bool isNoReturn { false };
    bool isNoDiscard { false };
    bool isDeprecated { false };
};

struct MemberAttrs {
    bool ignoredPacked { false };
    bool noUnique { false };
    bool isNoReturn { false };
    bool isNoDiscard { false };
    bool isDeprecated { false };
    bool isWeak { false };
};

struct MemberSpecs {
    bool isFriend { false };
    bool isStatic { false };
    bool isConstexpr { false };
    bool isConsteval { false };
    bool isConstinit { false };
    bool isThreadLocal { false };
    bool isInline { false };
    bool isVirtual { false };
    bool isMutable { false };
    bool isExplicit { false };
    Expr* explicitCond { nullptr };
    uint64_t alignBytes { 0 };
};

struct DeclSpecFlags {
    bool sawConst { false };
    bool sawVolatile { false };
    bool sawSigned { false };
    bool sawUnsigned { false };
    bool sawShort { false };
    int longCount { 0 };
    bool sawInt { false };
    bool sawChar { false };
    bool sawChar8 { false };
    bool sawChar16 { false };
    bool sawChar32 { false };
    bool sawWchar { false };
    bool sawBool { false };
    bool sawFloat { false };
    bool sawDouble { false };
    bool sawVoid { false };
    bool sawInt128 { false };
    bool sawTypename { false };
};

struct OpNameEntry {
    compiler::lex::TokenKind kind;
    const char* name;
};

struct StdAttrTargets {
    bool* outPacked { nullptr };
    bool* outNoUniqueAddress { nullptr };
    bool* outNoReturn { nullptr };
    bool* outNoDiscard { nullptr };
    bool* outDeprecated { nullptr };
};

inline StdAttrTargets makeStdAttrTargets(
    bool* outPacked, bool* outNoUniqueAddress, bool* outNoReturn, bool* outNoDiscard, bool* outDeprecated)
{
    StdAttrTargets targets;
    targets.outPacked          = std::exchange(outPacked, nullptr);
    targets.outNoUniqueAddress = std::exchange(outNoUniqueAddress, nullptr);
    targets.outNoReturn        = std::exchange(outNoReturn, nullptr);
    targets.outNoDiscard       = std::exchange(outNoDiscard, nullptr);
    targets.outDeprecated      = std::exchange(outDeprecated, nullptr);
    return targets;
}

inline constexpr std::array<compiler::lex::TokenKind, 14> kBuiltinSpecKeywords = { {
    compiler::lex::TokenKind::KwSigned,
    compiler::lex::TokenKind::KwUnsigned,
    compiler::lex::TokenKind::KwShort,
    compiler::lex::TokenKind::KwLong,
    compiler::lex::TokenKind::KwInt,
    compiler::lex::TokenKind::KwChar,
    compiler::lex::TokenKind::KwChar8,
    compiler::lex::TokenKind::KwChar16,
    compiler::lex::TokenKind::KwChar32,
    compiler::lex::TokenKind::KwWchar,
    compiler::lex::TokenKind::KwBool,
    compiler::lex::TokenKind::KwFloat,
    compiler::lex::TokenKind::KwDouble,
    compiler::lex::TokenKind::KwVoid,
} };

inline constexpr std::array<compiler::lex::TokenKind, 11> kMemberSpecKeywords = { {
    compiler::lex::TokenKind::KwFriend,
    compiler::lex::TokenKind::KwStatic,
    compiler::lex::TokenKind::KwConstexpr,
    compiler::lex::TokenKind::KwConsteval,
    compiler::lex::TokenKind::KwConstinit,
    compiler::lex::TokenKind::KwThreadLocal,
    compiler::lex::TokenKind::KwInline,
    compiler::lex::TokenKind::KwVirtual,
    compiler::lex::TokenKind::KwMutable,
    compiler::lex::TokenKind::KwExplicit,
    compiler::lex::TokenKind::KwAlignas,
} };

inline bool tokenIn(compiler::lex::TokenKind kind, const compiler::lex::TokenKind* items, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (items[i] == kind) {
            return true;
        }
    }
    return false;
}

inline bool isBuiltinSpecStart(const compiler::lex::Token& tok)
{
    if (tokenIn(tok.kind, kBuiltinSpecKeywords.data(), kBuiltinSpecKeywords.size())) {
        return true;
    }
    if (tok.kind != compiler::lex::TokenKind::Identifier) {
        return false;
    }
    return (tok.lexeme == "__complex__") || (tok.lexeme == "_Complex") || (tok.lexeme == "__int128")
        || (tok.lexeme == "__int128_t") || (tok.lexeme == "__uint128_t");
}

inline bool isLeadingTypeQualOrExt(const compiler::lex::Token& tok)
{
    if ((tok.kind == compiler::lex::TokenKind::KwConst) || (tok.kind == compiler::lex::TokenKind::KwVolatile)
        || (tok.kind == compiler::lex::TokenKind::KwTypename)) {
        return true;
    }
    return (tok.kind == compiler::lex::TokenKind::Identifier)
        && ((tok.lexeme == "__extension__") || (tok.lexeme == "__complex__") || (tok.lexeme == "_Complex"));
}

inline bool isTagKeyword(compiler::lex::TokenKind kind)
{
    return (kind == compiler::lex::TokenKind::KwStruct) || (kind == compiler::lex::TokenKind::KwClass)
        || (kind == compiler::lex::TokenKind::KwUnion);
}

inline bool isNestedTagFollow(compiler::lex::TokenKind kind)
{
    return (kind == compiler::lex::TokenKind::LBrace) || (kind == compiler::lex::TokenKind::Semicolon)
        || (kind == compiler::lex::TokenKind::Colon) || (kind == compiler::lex::TokenKind::KwFinal)
        || (kind == compiler::lex::TokenKind::KwAlignas);
}

inline bool isTemplateDeclSpecStart(compiler::lex::TokenKind kind, bool allowExplicit)
{
    if ((kind == compiler::lex::TokenKind::KwInline) || (kind == compiler::lex::TokenKind::KwConstexpr)
        || (kind == compiler::lex::TokenKind::KwConsteval) || (kind == compiler::lex::TokenKind::KwStatic)
        || (kind == compiler::lex::TokenKind::KwConstinit) || (kind == compiler::lex::TokenKind::KwThreadLocal)) {
        return true;
    }
    return allowExplicit && (kind == compiler::lex::TokenKind::KwExplicit);
}

inline bool isMethodQualToken(compiler::lex::TokenKind kind)
{
    return (kind == compiler::lex::TokenKind::KwConst) || (kind == compiler::lex::TokenKind::KwVolatile)
        || (kind == compiler::lex::TokenKind::KwNoexcept) || (kind == compiler::lex::TokenKind::KwThrow)
        || (kind == compiler::lex::TokenKind::KwOverride) || (kind == compiler::lex::TokenKind::KwFinal)
        || (kind == compiler::lex::TokenKind::Amp) || (kind == compiler::lex::TokenKind::AmpAmp);
}

inline bool isFnChunkQualToken(compiler::lex::TokenKind kind)
{
    return (kind == compiler::lex::TokenKind::KwConst) || (kind == compiler::lex::TokenKind::KwVolatile)
        || (kind == compiler::lex::TokenKind::KwNoexcept) || (kind == compiler::lex::TokenKind::KwThrow)
        || (kind == compiler::lex::TokenKind::Amp) || (kind == compiler::lex::TokenKind::AmpAmp);
}

inline bool isQualDeclFollow(compiler::lex::TokenKind kind)
{
    return (kind == compiler::lex::TokenKind::LParen) || (kind == compiler::lex::TokenKind::Equal)
        || (kind == compiler::lex::TokenKind::Semicolon) || (kind == compiler::lex::TokenKind::LBrace)
        || (kind == compiler::lex::TokenKind::LBracket) || (kind == compiler::lex::TokenKind::Less);
}

inline bool isParamEndFollow(compiler::lex::TokenKind kind)
{
    return (kind == compiler::lex::TokenKind::Comma) || (kind == compiler::lex::TokenKind::Greater)
        || (kind == compiler::lex::TokenKind::ShiftRight) || (kind == compiler::lex::TokenKind::Equal);
}

inline bool isConceptAutoFollow(compiler::lex::TokenKind kind)
{
    return (kind == compiler::lex::TokenKind::Identifier) || (kind == compiler::lex::TokenKind::Ellipsis)
        || (kind == compiler::lex::TokenKind::KwAuto);
}

inline std::string joinScopes(const std::vector<std::string>& scopes, const std::string& tail)
{
    std::string full;
    for (size_t i = 0; i < scopes.size(); ++i) {
        if (i > 0) {
            full.append("::");
        }
        full.append(scopes[i]);
    }
    if (!full.empty() && !tail.empty()) {
        full.append("::");
    }
    full.append(tail);
    return full;
}

inline bool structMatchesKey(const StructDecl* cand, const std::string& qCls, const std::string& clsPart)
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

inline bool hasTopLevelLogicalOp(const Expr* e)
{
    const auto* bin = dynamic_cast<const BinaryExpr*>(e);
    return (bin != nullptr) && ((bin->op == BinaryOp::LogicalAnd) || (bin->op == BinaryOp::LogicalOr));
}

inline void appendConstraintBinary(ASTContext& ctx, Expr*& target, Expr* rhs)
{
    if (rhs == nullptr) {
        return;
    }
    if (target == nullptr) {
        target = rhs;
        return;
    }
    auto* comb     = ctx.create<BinaryExpr>();
    comb->location = rhs->location;
    comb->op       = BinaryOp::LogicalAnd;
    comb->lhs      = target;
    comb->rhs      = rhs;
    target         = comb;
}

inline void applyTemplateFlagsToFunc(FunctionDecl* fn, const TemplateDeclSpecs& specs)
{
    fn->isWeak       = fn->isWeak || specs.isWeak;
    fn->isNoReturn   = fn->isNoReturn || specs.isNoReturn;
    fn->isNoDiscard  = fn->isNoDiscard || specs.isNoDiscard;
    fn->isDeprecated = fn->isDeprecated || specs.isDeprecated;
}

template <typename Tag> struct ParserAccess;

namespace detail {
/// @brief Attach an operator definition to its class template pattern.
/// @satisfies REQ-CPP23-12-01-L04
bool attachTemplateOperator(const TranslationUnit* tu, const TemplateDecl* tmpl, FunctionDecl* fn);

/// @brief Forwarded internal parser helper parseAnonNamespace.
bool parseAnonNamespace(Parser& p, TranslationUnit* tu);
/// @brief Forwarded internal parser helper parseEnumBodyEntries.
bool parseEnumBodyEntries(Parser& p, EnumDecl* ed, bool parseAttrs);
/// @brief Forwarded internal parser helper parseNamespaceAlias.
bool parseNamespaceAlias(Parser& p, TranslationUnit* tu, const std::string& aliasName);
/// @brief Forwarded internal parser helper parseNestedNamespaceSegments.
bool parseNestedNamespaceSegments(Parser& p, TranslationUnit* tu, ScopedNamespacePop& nsGuard);
/// @brief Forwarded internal parser helper parseOneTemplateParam.
bool parseOneTemplateParam(Parser& p, TemplateParam& param, std::vector<TemplateParam>& outParams,
    std::vector<std::string>& outLocalTypeNames, Expr** outImplicitConstraint);
/// @brief Forwarded internal parser helper recordInlineNamespace.
void recordInlineNamespace(Parser& p, TranslationUnit* tu);
/// @brief Forwarded internal parser helper parseChainedTemplateHeads.
bool parseChainedTemplateHeads(Parser& p, TemplateDecl* tmpl, std::vector<std::string>& localTypeNames,
    Expr*& implicitConstraint, TemplateDeclSpecs& specs);
/// @brief Forwarded internal parser helper parseConceptDecl.
bool parseConceptDecl(
    Parser& p, TranslationUnit* tu, TemplateDecl* tmpl, const compiler::diag::SourceLocation& startLoc);
/// @brief Forwarded internal parser helper parseExplicitEnumSpec.
bool parseExplicitEnumSpec(Parser& p, TranslationUnit* tu);
/// @brief Forwarded internal parser helper stepTemplateDeclSpec.
bool stepTemplateDeclSpec(Parser& p, TemplateDeclSpecs& specs);
/// @brief Forwarded internal parser helper tryParseTemplateConvOp.
bool tryParseTemplateConvOp(Parser& p, TranslationUnit* tu, TemplateDecl* tmpl, const std::string& enclosingStructName,
    const TemplateDeclSpecs& specs, Expr*& implicitConstraint, bool& handled);
/// @brief Forwarded internal parser helper tryParseTemplatedDeductionGuide.
bool tryParseTemplatedDeductionGuide(Parser& p, TranslationUnit* tu, TemplateDecl* tmpl, bool& handled);
/// @brief Forwarded internal parser helper makeConvOpDecl.
FunctionDecl* makeConvOpDecl(Parser& p, const compiler::diag::SourceLocation& convLoc, const Type& convTarget,
    const std::string& ownerQual, const std::vector<std::string>& scopeNs);
/// @brief Forwarded internal parser helper parseConvOpQuals.
bool parseConvOpQuals(Parser& p, FunctionDecl* conv);
/// @brief Forwarded internal parser helper probeConvOperatorTarget.
bool probeConvOperatorTarget(Parser& p, Type& convTarget);

/// @brief Forwarded internal parser helper parseStructHeaderName.
bool parseStructHeaderName(
    Parser& p, StructDecl* sd, bool isClass, bool isUnion, std::string& qualPrefix, bool& hasLeadingColons);
/// @brief Forwarded internal parser helper parseTemplateDeclBody.
bool parseTemplateDeclBody(Parser& p, TranslationUnit* tu, TemplateDecl* tmpl,
    const compiler::diag::SourceLocation& startLoc, const std::string& enclosingStructName,
    std::vector<std::string>& localTypeNames, Expr*& implicitConstraint);
/// @brief Forwarded internal parser helper parseCtorMemberInitList.
bool parseCtorMemberInitList(Parser& p, FunctionDecl* ctor);
/// @brief Forwarded internal parser helper parseNestedRecordMember.
bool parseNestedRecordMember(
    Parser& p, StructDecl* sd, const std::string& baseName, AccessSpecifier currentAccess, bool& handled);
/// @brief Forwarded internal parser helper parseStructBaseList.
bool parseStructBaseList(Parser& p, StructDecl* sd, bool isClass);
/// @brief Forwarded internal parser helper preRegisterNestedTypes.
void preRegisterNestedTypes(Parser& p, std::vector<std::string>& forwardNestedTypes);

/// @brief Forwarded internal parser helper finishMemberMethodDecl.
bool finishMemberMethodDecl(Parser& p, StructDecl* sd, AccessSpecifier currentAccess, const MemberSpecs& specs,
    const MemberAttrs& attrs, const compiler::diag::SourceLocation& memberLoc, const std::string& memberName,
    const Type& memberType, std::vector<Parser::DeclaratorChunk>& chunks);
/// @brief Forwarded internal parser helper parseMemberCtor.
bool parseMemberCtor(Parser& p, StructDecl* sd, AccessSpecifier currentAccess, const MemberSpecs& specs);
/// @brief Forwarded internal parser helper parseMemberDtor.
bool parseMemberDtor(Parser& p, StructDecl* sd, const std::string& baseName, AccessSpecifier currentAccess,
    const MemberSpecs& specs, const compiler::diag::SourceLocation& startLoc);
/// @brief Forwarded internal parser helper parseMemberOperatorDeclarator.
bool parseMemberOperatorDeclarator(
    Parser& p, const MemberSpecs& specs, std::string& memberName, std::vector<Parser::DeclaratorChunk>& chunks);
/// @brief Forwarded internal parser helper parseMemberSpecLoop.
bool parseMemberSpecLoop(Parser& p, MemberSpecs& specs, MemberAttrs& attrs);
/// @brief Forwarded internal parser helper parseMemberTemplateDecl.
bool parseMemberTemplateDecl(Parser& p, StructDecl* sd, const std::string& baseName);
/// @brief Forwarded internal parser helper parseMemberVarList.
bool parseMemberVarList(Parser& p, StructDecl* sd, AccessSpecifier currentAccess, const MemberSpecs& specs,
    const MemberAttrs& attrs, const compiler::diag::SourceLocation& memberLoc, const Type& baseMemberType,
    std::string& memberName, std::vector<Parser::DeclaratorChunk>& chunks);
/// @brief Forwarded internal parser helper tryParseMemberConvOp.
bool tryParseMemberConvOp(
    Parser& p, StructDecl* sd, AccessSpecifier currentAccess, const MemberSpecs& specs, bool& handled);
/// @brief Forwarded internal parser helper tryParseMemberFriend.
bool tryParseMemberFriend(Parser& p, StructDecl* sd, const std::string& baseName, bool& handled);
/// @brief Forwarded internal parser helper tryParseStructMetaItem.
bool tryParseStructMetaItem(
    Parser& p, StructDecl* sd, const std::string& baseName, AccessSpecifier& currentAccess, bool& handled);
/// @brief Forwarded internal parser helper parseFnChunkQuals.
bool parseFnChunkQuals(Parser& p, Parser::DeclaratorChunk& fnChunk);

/// @brief Forwarded internal parser helper parseEnumDeclName.
bool parseEnumDeclName(Parser& p, EnumDecl* ed, const compiler::diag::SourceLocation& startLoc);
/// @brief Forwarded internal parser helper parseTopLevelFunctionDecl.
bool parseTopLevelFunctionDecl(Parser& p, TranslationUnit* tu, const compiler::diag::SourceLocation& startLoc,
    LinkageKind linkage, const TemplateDeclSpecs& specs, const Type& declType, std::string& declName,
    std::vector<Parser::DeclaratorChunk>& chunks);
/// @brief Forwarded internal parser helper parseTypedefBaseType.
bool parseTypedefBaseType(Parser& p, TranslationUnit* tu, TypeAliasDecl* alias);
/// @brief Forwarded internal parser helper parseUsingDeclList.
bool parseUsingDeclList(
    Parser& p, TranslationUnit* tu, const compiler::diag::SourceLocation& startLoc, UsingDecl** outUsing);
/// @brief Forwarded internal parser helper parseUsingDirectiveOrEnum.
bool parseUsingDirectiveOrEnum(
    Parser& p, const compiler::diag::SourceLocation& startLoc, bool isEnum, UsingDecl** outUsing);
/// @brief Parse a template argument list and any following function declarator.
/// @satisfies REQ-CPP23-13.7-01-L05
bool parseSpecialisationSuffix(Parser& p, std::vector<Type>* args, std::vector<Parser::DeclaratorChunk>& chunks);
/// @brief Forwarded internal parser helper parseOneStructMember.
bool parseOneStructMember(Parser& p, StructDecl* sd, const std::string& baseName, AccessSpecifier& currentAccess,
    const compiler::diag::SourceLocation& startLoc);
/// @brief Forwarded internal parser helper parseNestedOrTemplateMember.
bool parseNestedOrTemplateMember(
    Parser& p, StructDecl* sd, const std::string& baseName, AccessSpecifier currentAccess, bool& handled);

/// @brief Forwarded internal parser helper consumeGnuAttributes.
void consumeGnuAttributes(Parser& p, bool& outPacked, bool* outWeak, bool* outNoReturn);
/// @brief Forwarded internal parser helper consumeStdAttributes.
void consumeStdAttributes(Parser& p, const StdAttrTargets& targets);
/// @brief Forwarded internal parser helper isDecltypeOrTypeofStart.
bool isDecltypeOrTypeofStart(const Parser& p);
/// @brief Forwarded internal parser helper parseBuiltinOrNamedType.
bool parseBuiltinOrNamedType(
    Parser& p, DeclSpecFlags& flags, Type& outType, QualType& qt, Expr** outPlaceholderConstraint);
/// @brief Forwarded internal parser helper parseDecltypeSpecifier.
bool parseDecltypeSpecifier(Parser& p, Type& outType, QualType& qt);
/// @brief Forwarded internal parser helper parseElaboratedTagType.
bool parseElaboratedTagType(Parser& p, compiler::lex::TokenKind tagKind, Type& outType, QualType& qt);
/// @brief Forwarded internal parser helper parseTrailingTypePtrsAndRefs.
void parseTrailingTypePtrsAndRefs(Parser& p, DeclSpecFlags& flags, Type& outType, QualType& qt);

/// @brief Forwarded internal parser helper parseExplicitFuncInstantiation.
bool parseExplicitFuncInstantiation(Parser& p, TranslationUnit* tu, ExplicitInstantiationDecl* eid);
/// @brief Forwarded internal parser helper parseStructBodyAndTrailer.
bool parseStructBodyAndTrailer(Parser& p, StructDecl* sd, bool isClass, bool expectTrailingSemicolon,
    const compiler::diag::SourceLocation& startLoc);
/// @brief Forwarded internal parser helper looksLikeGroupedDeclarator.
bool looksLikeGroupedDeclarator(Parser& p);
/// @brief Forwarded internal parser helper parseDeclaratorPostfixChunks.
bool parseDeclaratorPostfixChunks(
    Parser& p, std::vector<Parser::DeclaratorChunk>& postfixChunks, bool allowName, bool enableFuncSuffix);
/// @brief Forwarded internal parser helper parseDeclaratorPrefixChunks.
void parseDeclaratorPrefixChunks(Parser& p, std::vector<Parser::DeclaratorChunk>& prefixChunks);
/// @brief Forwarded internal parser helper parseQualifiedDeclaratorId.
bool parseQualifiedDeclaratorId(Parser& p, std::string& outName);
/// @brief Forwarded internal parser helper tryAttachSegmentArgs.
void tryAttachSegmentArgs(
    Parser& p, const std::string& name, std::vector<Type>& dstArgs, bool& dstHasArgs, bool forceTemplate);

/// @brief Forwarded internal parser helper parseThrowExceptionSpec.
bool parseThrowExceptionSpec(Parser& p, bool& outIsNoexcept);
/// @brief Forwarded internal parser helper parseUsingAliasDecl.
bool parseUsingAliasDecl(Parser& p, const compiler::diag::SourceLocation& startLoc, TypeAliasDecl** outAlias);
/// @brief Forwarded internal parser helper parseEqFunctionEnding.
bool parseEqFunctionEnding(Parser& p, FunctionDecl* fn, bool allowDefault, bool allowPureVirtual);
/// @brief Forwarded internal parser helper parseOneParam.
bool parseOneParam(
    Parser& p, std::vector<ParamDecl>& outParams, bool allowExplicitObject, bool allowUnnamed, bool& stopList);
/// @brief Forwarded internal parser helper probeAlignasType.
bool probeAlignasType(Parser& p, uint64_t& outAlign, std::vector<Type>* outAlignTypes, bool& matched);
/// @brief Check whether two constructor declarations have compatible parameter types.
bool ctorParamTypesRoughlyMatch(const FunctionDecl* existing, const FunctionDecl* fn);

} // namespace detail

/// @endcond

} // namespace compiler::parse
