/**
 * @file SemaCoreHelpers.cpp
 * @brief Shared scalar, base-class, coroutine, label, and operator helpers for Sema.
 */
#include "SemaCoreInternal.hpp"

/// @cond INTERNAL
namespace compiler::sema {

/**
 * @brief Collect unique transitive base class qualified names in derived-to-base order.
 * @param sd Starting class or struct declaration.
 * @param structs Registered struct table keyed by qualified name.
 * @param outBases Output vector receiving base qualified names excluding sd itself.
 */
void collectBaseClassNames(const compiler::parse::StructDecl* sd,
    const std::unordered_map<std::string, compiler::parse::StructDecl*>& structs, std::vector<std::string>& outBases)
{
    outBases.clear();
    if (sd == nullptr) {
        return;
    }
    std::queue<std::string> pending;
    std::unordered_set<std::string> visited;
    visited.insert(sd->qualifiedName);

    auto enqueue = [&](const std::string& bname) {
        if (!bname.empty() && (visited.size() < 64u) && visited.insert(bname).second) {
            pending.push(bname);
        }
    };

    auto enqueueFrom = [&](const compiler::parse::StructDecl* cur) {
        for (const compiler::parse::BaseSubobjectInfo& sub : cur->baseSubobjects) {
            enqueue(sub.baseQualifiedName);
        }
        for (const compiler::parse::BaseSubobjectInfo& vb : cur->virtualBases) {
            enqueue(vb.baseQualifiedName);
        }
        for (const compiler::parse::BaseClassSpec& bs : cur->bases) {
            enqueue(bs.baseName);
        }
        if (!cur->baseStructName.empty()) {
            enqueue(cur->baseStructName);
        }
    };

    enqueueFrom(sd);
    while (!pending.empty()) {
        const std::string curName = pending.front();
        pending.pop();
        outBases.push_back(curName);
        const decltype((structs).end()) it = structs.find(curName);
        if (it != structs.end() && (it->second != nullptr)) {
            enqueueFrom(it->second);
        }
    }
}

/**
 * @brief Check if a resolved Type can participate in scalar arithmetic or pointer operations.
 * @param t Type descriptor.
 * @return True for scalar integers, booleans, enums, pointers, and nullptr_t.
 */
bool isScalarOrPointer(const compiler::parse::Type& t)
{
    compiler::parse::Type u = t;
    u.isReference           = false;
    return !u.isArray()
        && (u.isPointer() || u.isIntegral() || u.isFloatingPoint() || (u.base == compiler::parse::BaseTypeKind::Enum)
            || (u.base == compiler::parse::BaseTypeKind::NullPtr)
            || (u.base == compiler::parse::BaseTypeKind::Function));
}

/**
 * @brief Decay an array type to a pointer type without mutating non-array types.
 * @param t Input operand type.
 * @return Decayed operand Type.
 */
static compiler::parse::Type decayIfArrayType(const compiler::parse::Type& t)
{
    compiler::parse::Type out = t;
    out.isReference           = false;
    out.isRvalueRef           = false;
    if (out.isArray() && (out.pointerDepth == 0)) {
        out.arrayLength       = 0;
        out.pointerDepth      = 1;
        out.isPointeeConst    = out.isPointeeConst || out.isConst;
        out.isPointeeVolatile = out.isPointeeVolatile || out.isVolatile;
        out.isConst           = false;
        out.isVolatile        = false;
        out.canonicalType     = compiler::parse::QualType {};
    }
    return out;
}

static compiler::parse::Type promoteFloatingScalar(const compiler::parse::Type& dLhs, const compiler::parse::Type& dRhs)
{
    if ((dLhs.base == compiler::parse::BaseTypeKind::LongDouble)
        || (dRhs.base == compiler::parse::BaseTypeKind::LongDouble)) {
        compiler::parse::Type ld {};
        ld.base = compiler::parse::BaseTypeKind::LongDouble;
        return ld;
    }
    if ((dLhs.base == compiler::parse::BaseTypeKind::Float64)
        || (dRhs.base == compiler::parse::BaseTypeKind::Float64)) {
        return compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Float64);
    }
    return compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Float32);
}

static compiler::parse::Type promoteIntegerScalar(const compiler::parse::Type& dLhs, const compiler::parse::Type& dRhs)
{
    const uint64_t lsz = dLhs.scalarSizeBytes();
    const uint64_t rsz = dRhs.scalarSizeBytes();
    compiler::parse::Type out {};
    if ((lsz == 8) || (rsz == 8)) {
        const bool isU64 = ((lsz == 8) && dLhs.isUnsigned()) || ((rsz == 8) && dRhs.isUnsigned());
        out.base         = isU64 ? compiler::parse::BaseTypeKind::UInt64 : compiler::parse::BaseTypeKind::Int64;
        out.isLongLong   = dLhs.isLongLong || dRhs.isLongLong;
        return out;
    }
    const bool isU32 = ((lsz == 4) && dLhs.isUnsigned()) || ((rsz == 4) && dRhs.isUnsigned());
    out.base         = isU32 ? compiler::parse::BaseTypeKind::UInt32 : compiler::parse::BaseTypeKind::Int32;
    return out;
}

compiler::parse::Type promoteScalarTypes(const compiler::parse::Type& lhs, const compiler::parse::Type& rhs)
{
    // [ISO/IEC 14882:2024 §7.2.2] Strip reference qualifiers before array decay and usual arithmetic conversions.
    const compiler::parse::Type dLhs = decayIfArrayType(lhs);
    const compiler::parse::Type dRhs = decayIfArrayType(rhs);
    if (dLhs.isPointer()) {
        return dLhs;
    }
    if (dRhs.isPointer()) {
        return dRhs;
    }
    // [ISO/IEC 14882:2024 §7.4] Floating-point usual arithmetic conversions.
    if (dLhs.isFloatingPoint() || dRhs.isFloatingPoint()) {
        return promoteFloatingScalar(dLhs, dRhs);
    }
    return promoteIntegerScalar(dLhs, dRhs);
}

/**
 * @brief Check whether struct pointer initialisation requires a derived-to-base lookup.
 * @param targetType Destination pointer type descriptor.
 * @param initType Initialiser pointer type descriptor.
 * @return True when both types are distinct single-indirection struct pointers.
 */
bool needsDerivedStructPtrCheck(const compiler::parse::Type& targetType, const compiler::parse::Type& initType)
{
    return (targetType.pointerDepth == 1) && (targetType.base == compiler::parse::BaseTypeKind::Struct)
        && (initType.pointerDepth == 1) && (initType.base == compiler::parse::BaseTypeKind::Struct)
        && (targetType.structName != initType.structName);
}

/**
 * @brief Check struct pointer initialiser compatibility including derived-to-base conversions.
 * @param targetType Destination pointer type descriptor.
 * @param initType Initialiser pointer type descriptor.
 * @param derivedOk Precomputed derived-to-base inheritance match.
 * @return True if initialisation is compatible under C++23 pointer rules.
 */
bool isCompatibleStructPtrInit(
    const compiler::parse::Type& targetType, const compiler::parse::Type& initType, const bool derivedOk)
{
    if (!targetType.isPointer() || (targetType.base != compiler::parse::BaseTypeKind::Struct) || !initType.isPointer()
        || (initType.base != compiler::parse::BaseTypeKind::Struct)) {
        return true;
    }
    if (targetType.pointerDepth != initType.pointerDepth) {
        return false;
    }
    if (targetType.structName == initType.structName) {
        return true;
    }
    return (targetType.pointerDepth == 1) && derivedOk;
}

static void pushCoroutineExprChildren(
    const compiler::parse::Expr* expr, std::vector<const compiler::parse::Expr*>& work)
{
    const auto* un = dynamic_cast<const compiler::parse::UnaryExpr*>(expr);
    if (un != nullptr) {
        work.push_back(un->operand);
        return;
    }
    const auto* bin = dynamic_cast<const compiler::parse::BinaryExpr*>(expr);
    if (bin != nullptr) {
        work.push_back(bin->rhs);
        work.push_back(bin->lhs);
        return;
    }
    const auto* tern = dynamic_cast<const compiler::parse::TernaryExpr*>(expr);
    if (tern != nullptr) {
        work.push_back(tern->elseExpr);
        work.push_back(tern->thenExpr);
        work.push_back(tern->condition);
        return;
    }
    const auto* call = dynamic_cast<const compiler::parse::CallExpr*>(expr);
    if (call != nullptr) {
        for (const compiler::parse::Expr* a : call->args) {
            work.push_back(a);
        }
        return;
    }
    const auto* init = dynamic_cast<const compiler::parse::InitListExpr*>(expr);
    if (init != nullptr) {
        for (const compiler::parse::Expr* e : init->elements) {
            work.push_back(e);
        }
    }
}

/**
 * @brief Scan an expression subtree for co_await or co_yield keywords.
 * @param expr Input AST expression.
 * @return True when any descendant node uses coroutine suspension.
 */
static bool containsCoroutineExpr(const compiler::parse::Expr* expr)
{
    std::vector<const compiler::parse::Expr*> work;
    work.push_back(expr);
    while (!work.empty()) {
        const compiler::parse::Expr* cur = work.back();
        work.pop_back();
        if (cur == nullptr) {
            continue;
        }
        if ((dynamic_cast<const compiler::parse::CoAwaitExpr*>(cur) != nullptr)
            || (dynamic_cast<const compiler::parse::CoYieldExpr*>(cur) != nullptr)) {
            return true;
        }
        pushCoroutineExprChildren(cur, work);
    }
    return false;
}

static bool enqueueCoroutineStmtExprs(
    const compiler::parse::Stmt* stmt, std::vector<const compiler::parse::Stmt*>& work)
{
    const auto* vd = dynamic_cast<const compiler::parse::VarDeclStmt*>(stmt);
    if (vd != nullptr) {
        return containsCoroutineExpr(vd->initializer);
    }
    const auto* es = dynamic_cast<const compiler::parse::ExprStmt*>(stmt);
    if (es != nullptr) {
        return containsCoroutineExpr(es->expr);
    }
    const auto* ret = dynamic_cast<const compiler::parse::ReturnStmt*>(stmt);
    if (ret != nullptr) {
        return containsCoroutineExpr(ret->value);
    }
    const auto* ls = dynamic_cast<const compiler::parse::LabelStmt*>(stmt);
    if (ls != nullptr) {
        work.push_back(ls->stmt);
        return false;
    }
    const auto* blk = dynamic_cast<const compiler::parse::CompoundStmt*>(stmt);
    if (blk != nullptr) {
        for (const compiler::parse::Stmt* s : blk->statements) {
            work.push_back(s);
        }
    }
    return false;
}

static bool enqueueCoroutineControlStmt(
    const compiler::parse::Stmt* stmt, std::vector<const compiler::parse::Stmt*>& work)
{
    const auto* ifs = dynamic_cast<const compiler::parse::IfStmt*>(stmt);
    if (ifs != nullptr) {
        work.push_back(ifs->elseBranch);
        work.push_back(ifs->thenBranch);
        return containsCoroutineExpr(ifs->condition);
    }
    const auto* ws = dynamic_cast<const compiler::parse::WhileStmt*>(stmt);
    if (ws != nullptr) {
        work.push_back(ws->body);
        return containsCoroutineExpr(ws->condition);
    }
    const auto* dw = dynamic_cast<const compiler::parse::DoWhileStmt*>(stmt);
    if (dw != nullptr) {
        work.push_back(dw->body);
        return containsCoroutineExpr(dw->condition);
    }
    const auto* sw = dynamic_cast<const compiler::parse::SwitchStmt*>(stmt);
    if (sw != nullptr) {
        for (const compiler::parse::SwitchCase& sc : sw->cases) {
            for (const compiler::parse::Stmt* s : sc.body) {
                work.push_back(s);
            }
        }
        return containsCoroutineExpr(sw->condition);
    }
    const auto* rf = dynamic_cast<const compiler::parse::RangeForStmt*>(stmt);
    if (rf != nullptr) {
        work.push_back(rf->body);
        return containsCoroutineExpr(rf->rangeExpr);
    }
    const auto* fs = dynamic_cast<const compiler::parse::ForStmt*>(stmt);
    if (fs != nullptr) {
        work.push_back(fs->body);
        work.push_back(fs->init);
        return containsCoroutineExpr(fs->condition) || containsCoroutineExpr(fs->increment);
    }
    return false;
}

/**
 * @brief Scan a statement subtree for coroutine keywords (co_await, co_yield, co_return).
 * @param stmt Input AST statement.
 * @return True when any descendant node is a coroutine keyword.
 */
bool containsCoroutineOps(const compiler::parse::Stmt* stmt)
{
    std::vector<const compiler::parse::Stmt*> work;
    work.push_back(stmt);
    while (!work.empty()) {
        const compiler::parse::Stmt* cur = work.back();
        work.pop_back();
        if (cur == nullptr) {
            continue;
        }
        if (dynamic_cast<const compiler::parse::CoReturnStmt*>(cur) != nullptr) {
            return true;
        }
        if (enqueueCoroutineStmtExprs(cur, work) || enqueueCoroutineControlStmt(cur, work)) {
            return true;
        }
    }
    return false;
}

static void pushLabelLoopChildren(const compiler::parse::Stmt* stmt, std::vector<const compiler::parse::Stmt*>& work)
{
    const auto* ws = dynamic_cast<const compiler::parse::WhileStmt*>(stmt);
    if (ws != nullptr) {
        work.push_back(ws->body);
        return;
    }
    const auto* dw = dynamic_cast<const compiler::parse::DoWhileStmt*>(stmt);
    if (dw != nullptr) {
        work.push_back(dw->body);
        return;
    }
    const auto* fs = dynamic_cast<const compiler::parse::ForStmt*>(stmt);
    if (fs != nullptr) {
        work.push_back(fs->body);
        return;
    }
    const auto* rf = dynamic_cast<const compiler::parse::RangeForStmt*>(stmt);
    if (rf != nullptr) {
        work.push_back(rf->body);
    }
}

static void pushLabelAggregateChildren(
    const compiler::parse::Stmt* stmt, std::vector<const compiler::parse::Stmt*>& work)
{
    const auto* blk = dynamic_cast<const compiler::parse::CompoundStmt*>(stmt);
    if (blk != nullptr) {
        using RevItit = decltype((blk->statements).rbegin());
        for (RevItit it = blk->statements.rbegin(); it != blk->statements.rend(); ++it) {
            work.push_back(*it);
        }
        return;
    }
    const auto* ifs = dynamic_cast<const compiler::parse::IfStmt*>(stmt);
    if (ifs != nullptr) {
        work.push_back(ifs->elseBranch);
        work.push_back(ifs->thenBranch);
        return;
    }
    const auto* sw = dynamic_cast<const compiler::parse::SwitchStmt*>(stmt);
    if (sw != nullptr) {
        using RevItcit = decltype((sw->cases).rbegin());
        for (RevItcit cit = sw->cases.rbegin(); cit != sw->cases.rend(); ++cit) {
            using RevItsit = decltype((cit->body).rbegin());
            for (RevItsit sit = cit->body.rbegin(); sit != cit->body.rend(); ++sit) {
                work.push_back(*sit);
            }
        }
        return;
    }
    const auto* ts = dynamic_cast<const compiler::parse::TryStmt*>(stmt);
    if (ts != nullptr) {
        using RevItcit = decltype((ts->catches).rbegin());
        for (RevItcit cit = ts->catches.rbegin(); cit != ts->catches.rend(); ++cit) {
            work.push_back(cit->body);
        }
        work.push_back(ts->tryBody);
        return;
    }
    pushLabelLoopChildren(stmt, work);
}

/**
 * @brief Collect all labels in a statement subtree and reject duplicate label names.
 * @param stmt Current statement subtree.
 * @param outLabels Set of seen label names.
 * @param diag Diagnostic sink.
 * @return True when all labels are unique.
 */
bool collectLabelsInStmt(const compiler::parse::Stmt* stmt, std::unordered_set<std::string>& outLabels,
    compiler::diag::DiagnosticsEngine& diag)
{
    std::vector<const compiler::parse::Stmt*> work;
    work.push_back(stmt);
    while (!work.empty()) {
        const compiler::parse::Stmt* cur = work.back();
        work.pop_back();
        if (cur == nullptr) {
            continue;
        }
        const auto* ls = dynamic_cast<const compiler::parse::LabelStmt*>(cur);
        if (ls != nullptr) {
            if (!outLabels.insert(ls->labelName).second) {
                diag.emitError(compiler::diag::DiagnosticId::DuplicateDeclaration, ls->location, ls->labelName);
                return false;
            }
            work.push_back(ls->stmt);
            continue;
        }
        pushLabelAggregateChildren(cur, work);
    }
    return true;
}

/**
 * @brief Map BinaryOp to its overloaded C++ operator function name.
 * @param op Binary operator kind.
 * @return Operator function name such as "operator+", or empty when non-overloadable.
 */
std::string binaryOpToOperatorName(compiler::parse::BinaryOp op)
{
    using Op                                                           = compiler::parse::BinaryOp;
    static constexpr std::array<std::pair<Op, const char*>, 32> kTable = { {
        { Op::Add, "operator+" },
        { Op::Sub, "operator-" },
        { Op::Mul, "operator*" },
        { Op::Div, "operator/" },
        { Op::Mod, "operator%" },
        { Op::BitAnd, "operator&" },
        { Op::BitOr, "operator|" },
        { Op::BitXor, "operator^" },
        { Op::Shl, "operator<<" },
        { Op::Shr, "operator>>" },
        { Op::Eq, "operator==" },
        { Op::Ne, "operator!=" },
        { Op::Lt, "operator<" },
        { Op::Le, "operator<=" },
        { Op::Gt, "operator>" },
        { Op::Ge, "operator>=" },
        { Op::Spaceship, "operator<=>" },
        { Op::ArrowStar, "operator->*" },
        { Op::LogicalAnd, "operator&&" },
        { Op::LogicalOr, "operator||" },
        { Op::Comma, "operator," },
        { Op::CompoundAdd, "operator+=" },
        { Op::CompoundSub, "operator-=" },
        { Op::CompoundMul, "operator*=" },
        { Op::CompoundDiv, "operator/=" },
        { Op::CompoundMod, "operator%=" },
        { Op::CompoundBitAnd, "operator&=" },
        { Op::CompoundBitOr, "operator|=" },
        { Op::CompoundBitXor, "operator^=" },
        { Op::CompoundShl, "operator<<=" },
        { Op::CompoundShr, "operator>>=" },
        { Op::Assign, "operator=" },
    } };
    for (const std::pair<Op, const char*>& entry : kTable) {
        if (entry.first == op) {
            return entry.second;
        }
    }
    return "";
}

} // namespace compiler::sema
/// @endcond
