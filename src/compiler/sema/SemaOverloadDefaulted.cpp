/**
 * @file SemaOverloadDefaulted.cpp
 * @brief Synthesis of defaulted assignment, equality, and three-way comparison operators.
 */
#include "SemaOverloadInternal.hpp"

#include <algorithm>
#include <memory>

namespace compiler::sema {

/// @cond INTERNAL
/**
 * @brief Return true when a type is a non-pointer struct or enum type.
 * @param type Type descriptor to test.
 * @return True for value/reference struct or enum types.
 */
bool isUserDefinedValueType(const compiler::parse::Type& type)
{
    const bool isStructOrEnum
        = (type.base == compiler::parse::BaseTypeKind::Struct) || (type.base == compiler::parse::BaseTypeKind::Enum);
    return isStructOrEnum && !type.isPointer();
}
/// @endcond

/// @cond INTERNAL
namespace {

struct SemaOverloadDefaultedTag { };

/**
 * @brief Context bundle for defaulted comparison synthesis helpers.
 */
struct DefaultedCompCtx {
    compiler::parse::FunctionDecl* fn { nullptr };
    const compiler::parse::StructDecl* sd { nullptr };
    bool isBinaryFriend { false };
    const std::string& lhsName;
    const std::string& rhsName;
};

/**
 * @brief Return true when a FunctionDecl requires defaulted assignment body synthesis.
 * @param fn Candidate assignment operator declaration.
 * @param tu Active translation unit.
 * @return True when fn is an empty defaulted member operator=.
 */
bool needsDefaultedAssignBody(const compiler::parse::FunctionDecl* fn, const compiler::parse::TranslationUnit* tu)
{
    if ((fn == nullptr) || (tu == nullptr)) {
        return false;
    }
    const bool emptyBody = (fn->body == nullptr) || fn->body->statements.empty();
    return fn->isDefaulted && fn->isMemberMethod && (fn->name == "operator=") && emptyBody;
}

/** @brief Name the explicit receiver of a defaulted assignment.
 * @satisfies REQ-CPP23-11-02-L02
 */
compiler::parse::Expr* explicitReceiver(compiler::parse::TranslationUnit* tu, const compiler::parse::FunctionDecl* fn)
{
    auto ref                      = std::make_unique<compiler::parse::DeclRefExpr>();
    ref->location                 = fn->location;
    ref->name                     = fn->params.front().name;
    compiler::parse::Expr* result = ref.get();
    tu->synthesizedNodes.push_back(std::move(ref));
    return result;
}

/** @brief Build the receiver expression for a field access.
 * @satisfies REQ-CPP23-11-02-L02
 */
compiler::parse::Expr* fieldReceiver(compiler::parse::TranslationUnit* tu, const compiler::parse::FunctionDecl* fn)
{
    if (fn->params.front().isExplicitObject) {
        return explicitReceiver(tu, fn);
    }
    auto self                     = std::make_unique<compiler::parse::ThisExpr>();
    self->location                = fn->location;
    compiler::parse::Expr* result = self.get();
    tu->synthesizedNodes.push_back(std::move(self));
    return result;
}

/** @brief Preserve the source value category for defaulted move assignment.
 * @satisfies REQ-CPP23-11-02-L02
 */
compiler::parse::Expr* assignmentSource(compiler::parse::TranslationUnit* tu, const compiler::parse::FunctionDecl* fn,
    compiler::parse::Expr* field, const compiler::parse::Type& type)
{
    if (!fn->params.front().isExplicitObject || !fn->params.back().richType.isRvalueRef || type.isReference) {
        return field;
    }
    auto cast                     = std::make_unique<compiler::parse::CastExpr>();
    cast->location                = fn->location;
    cast->targetType              = type;
    cast->targetType.isReference  = true;
    cast->targetType.isRvalueRef  = true;
    cast->expr                    = field;
    compiler::parse::Expr* result = cast.get();
    tu->synthesizedNodes.push_back(std::move(cast));
    return result;
}

/**
 * @brief Append an assignment statement `this->field = rhs.field;` into a synthesized body.
 * @param tu Owning translation unit.
 * @param fn Function declaration receiving the statement.
 * @param rhsName Source parameter name.
 * @param field Struct field declaration.
 * @param body Destination compound statement body.
 */
void emitFieldAssignStmt(compiler::parse::TranslationUnit* tu, const compiler::parse::FunctionDecl* fn,
    const std::string& rhsName, const compiler::parse::StructField& field, compiler::parse::CompoundStmt* body)
{
    auto lhsMemOwned                       = std::make_unique<compiler::parse::MemberExpr>();
    lhsMemOwned->location                  = fn->location;
    lhsMemOwned->base                      = fieldReceiver(tu, fn);
    lhsMemOwned->memberName                = field.name;
    lhsMemOwned->isArrow                   = !fn->params.front().isExplicitObject;
    compiler::parse::MemberExpr* lhsMemRaw = lhsMemOwned.get();
    tu->synthesizedNodes.push_back(std::move(lhsMemOwned));

    auto rhsRefOwned                        = std::make_unique<compiler::parse::DeclRefExpr>();
    rhsRefOwned->location                   = fn->location;
    rhsRefOwned->name                       = rhsName;
    compiler::parse::DeclRefExpr* rhsRefRaw = rhsRefOwned.get();
    tu->synthesizedNodes.push_back(std::move(rhsRefOwned));

    auto rhsMemOwned                       = std::make_unique<compiler::parse::MemberExpr>();
    rhsMemOwned->location                  = fn->location;
    rhsMemOwned->base                      = rhsRefRaw;
    rhsMemOwned->memberName                = field.name;
    rhsMemOwned->isArrow                   = false;
    compiler::parse::MemberExpr* rhsMemRaw = rhsMemOwned.get();
    tu->synthesizedNodes.push_back(std::move(rhsMemOwned));

    auto assignOwned                       = std::make_unique<compiler::parse::BinaryExpr>();
    assignOwned->location                  = fn->location;
    assignOwned->op                        = compiler::parse::BinaryOp::Assign;
    assignOwned->lhs                       = lhsMemRaw;
    assignOwned->rhs                       = assignmentSource(tu, fn, rhsMemRaw, field.type);
    compiler::parse::BinaryExpr* assignRaw = assignOwned.get();
    tu->synthesizedNodes.push_back(std::move(assignOwned));

    auto esOwned                     = std::make_unique<compiler::parse::ExprStmt>();
    esOwned->location                = fn->location;
    esOwned->expr                    = assignRaw;
    compiler::parse::ExprStmt* esRaw = esOwned.get();
    tu->synthesizedNodes.push_back(std::move(esOwned));
    body->statements.push_back(esRaw);
}

/**
 * @brief Append `return *this;` into a synthesized assignment body.
 * @param tu Owning translation unit.
 * @param fn Function declaration receiving the return statement.
 * @param body Destination compound statement body.
 */
void emitReturnDerefedThis(
    compiler::parse::TranslationUnit* tu, const compiler::parse::FunctionDecl* fn, compiler::parse::CompoundStmt* body)
{
    if (!fn->params.empty() && fn->params.front().isExplicitObject) {
        auto ret      = std::make_unique<compiler::parse::ReturnStmt>();
        ret->location = fn->location;
        ret->value    = explicitReceiver(tu, fn);
        body->statements.push_back(ret.get());
        tu->synthesizedNodes.push_back(std::move(ret));
        return;
    }
    auto retThisOwned                     = std::make_unique<compiler::parse::ThisExpr>();
    retThisOwned->location                = fn->location;
    compiler::parse::ThisExpr* retThisRaw = retThisOwned.get();
    tu->synthesizedNodes.push_back(std::move(retThisOwned));

    auto derefOwned                      = std::make_unique<compiler::parse::UnaryExpr>();
    derefOwned->location                 = fn->location;
    derefOwned->op                       = compiler::parse::UnaryOp::Deref;
    derefOwned->operand                  = retThisRaw;
    compiler::parse::UnaryExpr* derefRaw = derefOwned.get();
    tu->synthesizedNodes.push_back(std::move(derefOwned));

    auto retOwned                       = std::make_unique<compiler::parse::ReturnStmt>();
    retOwned->location                  = fn->location;
    retOwned->value                     = derefRaw;
    compiler::parse::ReturnStmt* retRaw = retOwned.get();
    tu->synthesizedNodes.push_back(std::move(retOwned));
    body->statements.push_back(retRaw);
}

/**
 * @brief Synthesize a field access expression for a defaulted comparison operator.
 * @param tu Owning translation unit.
 * @param ctx Defaulted comparison synthesis context.
 * @param onRhs True to access the right-hand operand field.
 * @param field Field declaration descriptor.
 * @return Synthesized MemberExpr pointer.
 */
compiler::parse::Expr* makeCompFieldAccess(compiler::parse::TranslationUnit* tu, const DefaultedCompCtx& ctx,
    bool onRhs, const compiler::parse::StructField& field)
{
    compiler::parse::Expr* baseExpr = nullptr;
    if (onRhs || ctx.isBinaryFriend) {
        auto ref      = std::make_unique<compiler::parse::DeclRefExpr>();
        ref->location = ctx.fn->location;
        ref->name     = onRhs ? ctx.rhsName : ctx.lhsName;
        baseExpr      = ref.get();
        tu->synthesizedNodes.push_back(std::move(ref));
    } else {
        auto th      = std::make_unique<compiler::parse::ThisExpr>();
        th->location = ctx.fn->location;
        baseExpr     = th.get();
        tu->synthesizedNodes.push_back(std::move(th));
    }
    auto mem                   = std::make_unique<compiler::parse::MemberExpr>();
    mem->location              = ctx.fn->location;
    mem->base                  = baseExpr;
    mem->memberName            = field.name;
    mem->isArrow               = !(onRhs || ctx.isBinaryFriend);
    mem->richType              = field.type;
    mem->inferredType          = field.type.toTypeKind();
    mem->isLValue              = true;
    compiler::parse::Expr* raw = mem.get();
    tu->synthesizedNodes.push_back(std::move(mem));
    return raw;
}

/** @brief Build the logical negation of the selected equality expression.
 * @satisfies REQ-CPP23-12-03-L06
 */
void synthesizeInequality(compiler::parse::TranslationUnit* tu, const DefaultedCompCtx& ctx)
{
    // [class.compare.secondary] Reuse the selected equality operator, including user definitions.
    auto self                = std::make_unique<compiler::parse::ThisExpr>();
    self->location           = ctx.fn->location;
    auto lhs                 = std::make_unique<compiler::parse::UnaryExpr>();
    lhs->location            = self->location;
    lhs->op                  = compiler::parse::UnaryOp::Deref;
    lhs->operand             = self.get();
    auto rhs                 = std::make_unique<compiler::parse::DeclRefExpr>();
    rhs->location            = self->location;
    rhs->name                = ctx.rhsName;
    auto eq                  = std::make_unique<compiler::parse::BinaryExpr>();
    eq->location             = self->location;
    eq->op                   = compiler::parse::BinaryOp::Eq;
    eq->lhs                  = lhs.get();
    eq->rhs                  = rhs.get();
    auto negate              = std::make_unique<compiler::parse::UnaryExpr>();
    negate->location         = self->location;
    negate->op               = compiler::parse::UnaryOp::LogicalNot;
    negate->operand          = eq.get();
    auto ret                 = std::make_unique<compiler::parse::ReturnStmt>();
    ret->location            = self->location;
    ret->value               = negate.get();
    ctx.fn->body->statements = { ret.get() };
    tu->synthesizedNodes.push_back(std::move(self));
    tu->synthesizedNodes.push_back(std::move(lhs));
    tu->synthesizedNodes.push_back(std::move(rhs));
    tu->synthesizedNodes.push_back(std::move(eq));
    tu->synthesizedNodes.push_back(std::move(negate));
    tu->synthesizedNodes.push_back(std::move(ret));
}

/** @brief Select comparisons that cannot compare all subobjects.
 * @satisfies REQ-CPP23-12-03-L06
 */
bool deletedComparison(const compiler::parse::StructDecl& sd, const compiler::parse::FunctionDecl& fn)
{
    if (fn.name == "operator!=") {
        return false;
    }
    // [class.spaceship] An arithmetic field produces a category with no Boolean or pointer conversion.
    if ((fn.name == "operator<=>")
        && (fn.returnRichType.isPointer() || (fn.returnType == compiler::parse::TypeKind::Bool))
        && std::any_of(sd.fields.begin(), sd.fields.end(),
            [](const compiler::parse::StructField& field) { return field.type.isArithmetic(); })) {
        return true;
    }
    // [class.compare.default] Variant members and reference members prevent defaulted primary comparisons.
    return (sd.isUnion && !sd.fields.empty())
        || std::any_of(sd.fields.begin(), sd.fields.end(), [](const compiler::parse::StructField& field) {
               return field.type.isReference || field.type.isUnboundedArray;
           });
}

/**
 * @brief Populate body statements for a defaulted operator==.
 * @param tu Owning translation unit.
 * @param ctx Defaulted comparison synthesis context.
 */
void synthesizeDefaultedEquality(compiler::parse::TranslationUnit* tu, const DefaultedCompCtx& ctx)
{
    compiler::parse::Expr* combined = nullptr;
    for (const compiler::parse::StructField& field : ctx.sd->fields) {
        auto eq                      = std::make_unique<compiler::parse::BinaryExpr>();
        eq->location                 = ctx.fn->location;
        eq->op                       = compiler::parse::BinaryOp::Eq;
        eq->lhs                      = makeCompFieldAccess(tu, ctx, false, field);
        eq->rhs                      = makeCompFieldAccess(tu, ctx, true, field);
        compiler::parse::Expr* eqRaw = eq.get();
        tu->synthesizedNodes.push_back(std::move(eq));
        if (combined == nullptr) {
            combined = eqRaw;
        } else {
            auto land      = std::make_unique<compiler::parse::BinaryExpr>();
            land->location = ctx.fn->location;
            land->op       = compiler::parse::BinaryOp::LogicalAnd;
            land->lhs      = combined;
            land->rhs      = eqRaw;
            combined       = land.get();
            tu->synthesizedNodes.push_back(std::move(land));
        }
    }
    if (combined == nullptr) {
        auto b      = std::make_unique<compiler::parse::BoolLiteralExpr>();
        b->location = ctx.fn->location;
        b->value    = true;
        combined    = b.get();
        tu->synthesizedNodes.push_back(std::move(b));
    }
    auto ret      = std::make_unique<compiler::parse::ReturnStmt>();
    ret->location = ctx.fn->location;
    ret->value    = combined;
    ctx.fn->body->statements.clear();
    ctx.fn->body->statements.push_back(ret.get());
    tu->synthesizedNodes.push_back(std::move(ret));
}

/**
 * @brief Append one relational branch `if (lhs.f op rhs.f) return code;` for defaulted operator<=>.
 * @param tu Owning translation unit.
 * @param ctx Defaulted comparison synthesis context.
 * @param field Struct field to compare.
 * @param cmpOp Relational comparison operator.
 * @param code Ordering code to return when comparison holds.
 */
void emitSpaceshipBranch(compiler::parse::TranslationUnit* tu, const DefaultedCompCtx& ctx,
    const compiler::parse::StructField& field, compiler::parse::BinaryOp cmpOp, int64_t code)
{
    auto cmp      = std::make_unique<compiler::parse::BinaryExpr>();
    cmp->location = ctx.fn->location;
    cmp->op       = cmpOp;
    cmp->lhs      = makeCompFieldAccess(tu, ctx, false, field);
    cmp->rhs      = makeCompFieldAccess(tu, ctx, true, field);

    auto lit      = std::make_unique<compiler::parse::IntLiteralExpr>();
    lit->location = ctx.fn->location;
    lit->value    = code;

    auto ret      = std::make_unique<compiler::parse::ReturnStmt>();
    ret->location = ctx.fn->location;
    ret->value    = lit.get();

    auto block      = std::make_unique<compiler::parse::CompoundStmt>();
    block->location = ctx.fn->location;
    block->statements.push_back(ret.get());

    auto ifs        = std::make_unique<compiler::parse::IfStmt>();
    ifs->location   = ctx.fn->location;
    ifs->condition  = cmp.get();
    ifs->thenBranch = block.get();

    ctx.fn->body->statements.push_back(ifs.get());
    tu->synthesizedNodes.push_back(std::move(cmp));
    tu->synthesizedNodes.push_back(std::move(lit));
    tu->synthesizedNodes.push_back(std::move(ret));
    tu->synthesizedNodes.push_back(std::move(block));
    tu->synthesizedNodes.push_back(std::move(ifs));
}

/**
 * @brief Populate body statements for a defaulted operator<=>.
 * @param tu Owning translation unit.
 * @param ctx Defaulted comparison synthesis context.
 */
void synthesizeDefaultedSpaceship(compiler::parse::TranslationUnit* tu, const DefaultedCompCtx& ctx)
{
    if (ctx.fn->returnRichType.base == compiler::parse::BaseTypeKind::Auto) {
        ctx.fn->returnRichType = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32);
        ctx.fn->returnType     = compiler::parse::TypeKind::Int32;
    }
    ctx.fn->body->statements.clear();
    for (const compiler::parse::StructField& field : ctx.sd->fields) {
        emitSpaceshipBranch(tu, ctx, field, compiler::parse::BinaryOp::Lt, -1);
        emitSpaceshipBranch(tu, ctx, field, compiler::parse::BinaryOp::Gt, 1);
    }
    auto zero          = std::make_unique<compiler::parse::IntLiteralExpr>();
    zero->location     = ctx.fn->location;
    zero->value        = 0;
    auto finalRet      = std::make_unique<compiler::parse::ReturnStmt>();
    finalRet->location = ctx.fn->location;
    finalRet->value    = zero.get();
    ctx.fn->body->statements.push_back(finalRet.get());
    tu->synthesizedNodes.push_back(std::move(zero));
    tu->synthesizedNodes.push_back(std::move(finalRet));
}

} // namespace
/// @endcond

/// @cond INTERNAL
template <typename Tag> struct SemaAccess;

template <> struct SemaAccess<SemaOverloadDefaultedTag> {
    static void finalizeSynthesizedComparison(
        Sema& sema, compiler::parse::BinaryExpr* binary, const OverloadCandidate* winner)
    {
        if ((winner->decl->returnRichType.base == compiler::parse::BaseTypeKind::Auto)
            && (winner->decl->body != nullptr) && !winner->decl->isAnalyzed) {
            const auto savedScopes                           = sema.scopes_;
            const auto savedBlockUsings                      = sema.blockUsings_;
            const auto savedLocalConsts                      = sema.localConstValues_;
            const auto savedActiveNs                         = sema.activeNamespaces_;
            const auto savedActiveStruct                     = sema.activeStruct_;
            const auto savedActiveFn                         = sema.activeFunction_;
            compiler::parse::FunctionDecl* savedActiveFnDecl = sema.activeFuncDecl_;
            compiler::parse::Type* savedDedRet               = sema.activeDeducedReturn_;
            const int savedLoop                              = sema.loopDepth_;
            const int savedSwitch                            = sema.switchDepth_;
            sema.analyzeFunction(winner->decl);
            sema.scopes_              = savedScopes;
            sema.blockUsings_         = savedBlockUsings;
            sema.localConstValues_    = savedLocalConsts;
            sema.activeNamespaces_    = savedActiveNs;
            sema.activeStruct_        = savedActiveStruct;
            sema.activeFunction_      = savedActiveFn;
            sema.activeFuncDecl_      = savedActiveFnDecl;
            sema.activeDeducedReturn_ = savedDedRet;
            sema.loopDepth_           = savedLoop;
            sema.switchDepth_         = savedSwitch;
        }
        const compiler::parse::Type& ordRet = winner->decl->returnRichType;
        if ((ordRet.base == compiler::parse::BaseTypeKind::Struct) && !ordRet.isPointer()) {
            const std::string relKey = ordRet.structName + "::" + cmpOpName(binary->synthesizedCompareOp);
            const decltype((sema.overloads_).end()) ovIt = sema.overloads_.find(relKey);
            if (ovIt != sema.overloads_.end()) {
                for (const Sema::FunctionSignature& sig : ovIt->second) {
                    if ((sig.decl != nullptr) && (sig.paramTypes.size() == 1u)) {
                        binary->synthesizedRelDecl = sig.decl;
                        break;
                    }
                }
            }
        }
        binary->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
        binary->inferredType = compiler::parse::TypeKind::Bool;
    }
};

void overloadFinalizeSynthesizedComparison(
    Sema& sema, compiler::parse::BinaryExpr* binary, const OverloadCandidate* winner)
{
    SemaAccess<SemaOverloadDefaultedTag>::finalizeSynthesizedComparison(sema, binary, winner);
}
/// @endcond

void Sema::synthesizeDefaultedAssign(compiler::parse::FunctionDecl* fn, const std::string& structName)
{
    if (!needsDefaultedAssignBody(fn, tu_)) {
        return;
    }
    const decltype((structs_).end()) sit = structs_.find(structName);
    if ((sit == structs_.end()) || (sit->second == nullptr)) {
        return;
    }
    if (!fn->params.empty() && fn->params.back().name.empty()) {
        fn->params.back().name = "__rhs";
    }
    auto bodyOwned      = std::make_unique<compiler::parse::CompoundStmt>();
    bodyOwned->location = fn->location;
    if (!fn->params.empty()) {
        for (const compiler::parse::StructField& fld : sit->second->fields) {
            emitFieldAssignStmt(tu_, fn, fn->params.back().name, fld, bodyOwned.get());
        }
    }
    emitReturnDerefedThis(tu_, fn, bodyOwned.get());
    fn->body              = bodyOwned.get();
    fn->isDeclarationOnly = false;
    tu_->synthesizedNodes.push_back(std::move(bodyOwned));
}

bool Sema::synthesizeDefaultedComparison(compiler::parse::FunctionDecl* fn, const std::string& ownerStruct)
{
    if ((fn == nullptr) || ownerStruct.empty()) {
        return false;
    }
    const decltype((structs_).end()) sit = structs_.find(ownerStruct);
    if ((sit == structs_.end()) || (sit->second == nullptr) || fn->params.empty()) {
        return false;
    }
    if (deletedComparison(*sit->second, *fn)) {
        fn->isDeleted         = true;
        fn->isDeclarationOnly = true;
        return true;
    }
    if (fn->params.back().name.empty()) {
        fn->params.back().name = "__rhs";
    }
    const bool isBinaryFriend = fn->isFriend && (fn->params.size() >= 2u);
    const DefaultedCompCtx ctx { fn, sit->second, isBinaryFriend, fn->params[0].name, fn->params.back().name };
    if (fn->name == "operator==") {
        synthesizeDefaultedEquality(tu_, ctx);
    } else if (fn->name == "operator!=") {
        synthesizeInequality(tu_, ctx);
    } else if (fn->name == "operator<=>") {
        synthesizeDefaultedSpaceship(tu_, ctx);
    } else {
        // Other defaulted comparison names require no synthetic body.
    }
    return true;
}

} // namespace compiler::sema
