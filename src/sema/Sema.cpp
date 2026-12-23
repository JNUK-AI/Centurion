/**
 * @file Sema.cpp
 * @brief Semantic analysis, template instantiation, constexpr evaluation, and struct layout.
 */
#include "compiler/sema/Sema.hpp"
#include "SemaTemplateInternal.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <functional>
#include <memory>
#include <queue>
#include <unordered_set>

namespace compiler {

namespace {

    /**
     * @brief Collect unique transitive base class qualified names in derived-to-base order.
     * @param sd Starting class or struct declaration.
     * @param structs Registered struct table keyed by qualified name.
     * @param outBases Output vector receiving base qualified names excluding sd itself.
     */
    void collectBaseClassNames(
        const StructDecl* sd,
        const std::unordered_map<std::string, StructDecl*>& structs,
        std::vector<std::string>& outBases)
    {
        outBases.clear();
        if (sd == nullptr) {
            return;
        }
        std::queue<std::string> pending;
        std::unordered_set<std::string> visited;
        visited.insert(sd->qualifiedName);

        auto enqueue = [&](const std::string& bname) {
            if (!bname.empty() && visited.size() < 64u && visited.insert(bname).second) {
                pending.push(bname);
            }
        };

        auto enqueueFrom = [&](const StructDecl* cur) {
            for (const BaseSubobjectInfo& sub : cur->baseSubobjects) {
                enqueue(sub.baseQualifiedName);
            }
            for (const BaseSubobjectInfo& vb : cur->virtualBases) {
                enqueue(vb.baseQualifiedName);
            }
            for (const BaseClassSpec& bs : cur->bases) {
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
            const auto it = structs.find(curName);
            if (it != structs.end() && it->second != nullptr) {
                enqueueFrom(it->second);
            }
        }
    }

    /**
     * @brief Check if a resolved Type can participate in scalar arithmetic or pointer operations.
     * @param t Type descriptor.
     * @return True for scalar integers, booleans, enums, pointers, and nullptr_t.
     */
    bool isScalarOrPointer(const Type& t)
    {
        Type u = t;
        u.isReference = false;
        return !u.isArray()
            && (u.isPointer() || u.isIntegral() || u.isFloatingPoint()
                || u.base == BaseTypeKind::Enum || u.base == BaseTypeKind::NullPtr
                || u.base == BaseTypeKind::Function);
    }

    /**
     * @brief Compute usual arithmetic conversion type for two scalar operands.
     * @param lhs Left operand type.
     * @param rhs Right operand type.
     * @return Common promoted Type.
     */
    Type promoteScalarTypes(const Type& lhs, const Type& rhs)
    {
        // [ISO/IEC 14882:2024 §7.2.2] Strip reference qualifiers before array decay and usual arithmetic conversions.
        auto decayIfArray = [](const Type& t) -> Type {
            Type out = t;
            out.isReference = false;
            out.isRvalueRef = false;
            if (out.isArray() && out.pointerDepth == 0) {
                out.arrayLength = 0;
                out.pointerDepth = 1;
                out.canonicalType = QualType { };
            }
            return out;
        };
        const Type dLhs = decayIfArray(lhs);
        const Type dRhs = decayIfArray(rhs);
        if (dLhs.isPointer()) {
            return dLhs;
        }
        if (dRhs.isPointer()) {
            return dRhs;
        }
        // [ISO/IEC 14882:2024 §7.4] Floating-point usual arithmetic conversions.
        if (dLhs.isFloatingPoint() || dRhs.isFloatingPoint()) {
            if (dLhs.base == BaseTypeKind::LongDouble || dRhs.base == BaseTypeKind::LongDouble) {
                Type ld { };
                ld.base = BaseTypeKind::LongDouble;
                return ld;
            }
            if (dLhs.base == BaseTypeKind::Float64 || dRhs.base == BaseTypeKind::Float64) {
                return Type::fromTypeKind(TypeKind::Float64);
            }
            return Type::fromTypeKind(TypeKind::Float32);
        }
        const uint64_t lsz = dLhs.scalarSizeBytes();
        const uint64_t rsz = dRhs.scalarSizeBytes();
        if (lsz == 8 || rsz == 8) {
            Type out { };
            if ((lsz == 8 && dLhs.isUnsigned()) || (rsz == 8 && dRhs.isUnsigned())) {
                out.base = BaseTypeKind::UInt64;
            } else {
                out.base = BaseTypeKind::Int64;
            }
            out.isLongLong = dLhs.isLongLong || dRhs.isLongLong;
            return out;
        }
        Type out { };
        if ((lsz == 4 && dLhs.isUnsigned()) || (rsz == 4 && dRhs.isUnsigned())) {
            out.base = BaseTypeKind::UInt32;
        } else {
            out.base = BaseTypeKind::Int32;
        }
        return out;
    }

    /**
     * @brief Check struct pointer initializer compatibility including derived-to-base conversions.
     * @param targetType Destination pointer type descriptor.
     * @param initType Initializer pointer type descriptor.
     * @param isDerived Predicate testing derived-to-base inheritance.
     * @return True if initialization is compatible under C++23 pointer rules.
     */
    template <typename DerivedFn>
    bool isCompatibleStructPtrInit(const Type& targetType, const Type& initType, DerivedFn&& isDerived)
    {
        if (!targetType.isPointer() || targetType.base != BaseTypeKind::Struct
            || !initType.isPointer() || initType.base != BaseTypeKind::Struct) {
            return true;
        }
        if (targetType.pointerDepth != initType.pointerDepth) {
            return false;
        }
        if (targetType.structName == initType.structName) {
            return true;
        }
        return targetType.pointerDepth == 1 && isDerived(initType.structName, targetType.structName);
    }

    /**
     * @brief Scan an expression subtree for co_await or co_yield keywords.
     * @param expr Input AST expression.
     * @return True when any descendant node uses coroutine suspension.
     */
    bool containsCoroutineExpr(const Expr* expr)
    {
        if (expr == nullptr) {
            return false;
        }
        if (dynamic_cast<const CoAwaitExpr*>(expr) != nullptr
            || dynamic_cast<const CoYieldExpr*>(expr) != nullptr) {
            return true;
        }
        if (const auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
            return containsCoroutineExpr(un->operand);
        }
        if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
            return containsCoroutineExpr(bin->lhs) || containsCoroutineExpr(bin->rhs);
        }
        if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
            return containsCoroutineExpr(tern->condition)
                || containsCoroutineExpr(tern->thenExpr)
                || containsCoroutineExpr(tern->elseExpr);
        }
        if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
            for (const Expr* a : call->args) {
                if (containsCoroutineExpr(a)) {
                    return true;
                }
            }
        }
        if (const auto* init = dynamic_cast<const InitListExpr*>(expr)) {
            for (const Expr* e : init->elements) {
                if (containsCoroutineExpr(e)) {
                    return true;
                }
            }
        }
        return false;
    }

    /**
     * @brief Scan a statement subtree for coroutine keywords (co_await, co_yield, co_return).
     * @param stmt Input AST statement.
     * @return True when any descendant node is a coroutine keyword.
     */
    bool containsCoroutineOps(const Stmt* stmt)
    {
        if (stmt == nullptr) {
            return false;
        }
        if (dynamic_cast<const CoReturnStmt*>(stmt) != nullptr) {
            return true;
        }
        if (const auto* blk = dynamic_cast<const CompoundStmt*>(stmt)) {
            for (const Stmt* s : blk->statements) {
                if (containsCoroutineOps(s)) {
                    return true;
                }
            }
            return false;
        }
        if (const auto* vd = dynamic_cast<const VarDeclStmt*>(stmt)) {
            return containsCoroutineExpr(vd->initializer);
        }
        if (const auto* es = dynamic_cast<const ExprStmt*>(stmt)) {
            return containsCoroutineExpr(es->expr);
        }
        if (const auto* ret = dynamic_cast<const ReturnStmt*>(stmt)) {
            return containsCoroutineExpr(ret->value);
        }
        if (const auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
            return containsCoroutineExpr(ifs->condition)
                || containsCoroutineOps(ifs->thenBranch)
                || containsCoroutineOps(ifs->elseBranch);
        }
        if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
            return containsCoroutineExpr(ws->condition) || containsCoroutineOps(ws->body);
        }
        if (const auto* dw = dynamic_cast<const DoWhileStmt*>(stmt)) {
            return containsCoroutineOps(dw->body) || containsCoroutineExpr(dw->condition);
        }
        if (const auto* sw = dynamic_cast<const SwitchStmt*>(stmt)) {
            if (containsCoroutineExpr(sw->condition)) {
                return true;
            }
            for (const SwitchCase& sc : sw->cases) {
                for (const Stmt* s : sc.body) {
                    if (containsCoroutineOps(s)) {
                        return true;
                    }
                }
            }
            return false;
        }
        if (const auto* ls = dynamic_cast<const LabelStmt*>(stmt)) {
            return containsCoroutineOps(ls->stmt);
        }
        if (const auto* rf = dynamic_cast<const RangeForStmt*>(stmt)) {
            return containsCoroutineExpr(rf->rangeExpr) || containsCoroutineOps(rf->body);
        }
        if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
            return containsCoroutineOps(fs->init) || containsCoroutineExpr(fs->condition)
                || containsCoroutineExpr(fs->increment) || containsCoroutineOps(fs->body);
        }
        return false;
    }

    /**
     * @brief Collect all label identifiers inside a function body and reject duplicates.
     * @param stmt Current statement subtree.
     * @param outLabels Set of seen label names.
     * @param diag Diagnostic sink.
     * @return True when all labels are unique.
     */
    bool collectLabelsInStmt(const Stmt* stmt, std::unordered_set<std::string>& outLabels, DiagnosticsEngine& diag)
    {
        if (stmt == nullptr) {
            return true;
        }
        if (const auto* ls = dynamic_cast<const LabelStmt*>(stmt)) {
            if (!outLabels.insert(ls->labelName).second) {
                diag.emitError(DiagnosticId::DuplicateDeclaration, ls->location, ls->labelName);
                return false;
            }
            return collectLabelsInStmt(ls->stmt, outLabels, diag);
        }
        if (const auto* blk = dynamic_cast<const CompoundStmt*>(stmt)) {
            for (const Stmt* s : blk->statements) {
                if (!collectLabelsInStmt(s, outLabels, diag)) {
                    return false;
                }
            }
        } else if (const auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
            return collectLabelsInStmt(ifs->thenBranch, outLabels, diag)
                && collectLabelsInStmt(ifs->elseBranch, outLabels, diag);
        } else if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
            return collectLabelsInStmt(ws->body, outLabels, diag);
        } else if (const auto* dw = dynamic_cast<const DoWhileStmt*>(stmt)) {
            return collectLabelsInStmt(dw->body, outLabels, diag);
        } else if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
            return collectLabelsInStmt(fs->body, outLabels, diag);
        } else if (const auto* rf = dynamic_cast<const RangeForStmt*>(stmt)) {
            return collectLabelsInStmt(rf->body, outLabels, diag);
        } else if (const auto* sw = dynamic_cast<const SwitchStmt*>(stmt)) {
            for (const SwitchCase& sc : sw->cases) {
                for (const Stmt* s : sc.body) {
                    if (!collectLabelsInStmt(s, outLabels, diag)) {
                        return false;
                    }
                }
            }
        } else if (const auto* ts = dynamic_cast<const TryStmt*>(stmt)) {
            if (!collectLabelsInStmt(ts->tryBody, outLabels, diag)) {
                return false;
            }
            for (const CatchClause& cc : ts->catches) {
                if (!collectLabelsInStmt(cc.body, outLabels, diag)) {
                    return false;
                }
            }
        }
        return true;
    }

    /**
     * @brief Map BinaryOp to its overloaded C++ operator function name.
     * @param op Binary operator kind.
     * @return Operator function name such as "operator+", or empty if non-overloadable.
     */
    std::string binaryOpToOperatorName(BinaryOp op)
    {
        switch (op) {
        case BinaryOp::Add:
            return "operator+";
        case BinaryOp::Sub:
            return "operator-";
        case BinaryOp::Mul:
            return "operator*";
        case BinaryOp::Div:
            return "operator/";
        case BinaryOp::Mod:
            return "operator%";
        case BinaryOp::BitAnd:
            return "operator&";
        case BinaryOp::BitOr:
            return "operator|";
        case BinaryOp::BitXor:
            return "operator^";
        case BinaryOp::Shl:
            return "operator<<";
        case BinaryOp::Shr:
            return "operator>>";
        case BinaryOp::Eq:
            return "operator==";
        case BinaryOp::Ne:
            return "operator!=";
        case BinaryOp::Lt:
            return "operator<";
        case BinaryOp::Le:
            return "operator<=";
        case BinaryOp::Gt:
            return "operator>";
        case BinaryOp::Ge:
            return "operator>=";
        case BinaryOp::Spaceship:
            return "operator<=>";
        case BinaryOp::ArrowStar:
            return "operator->*";
        case BinaryOp::LogicalAnd:
            return "operator&&";
        case BinaryOp::LogicalOr:
            return "operator||";
        case BinaryOp::Comma:
            return "operator,";
        case BinaryOp::CompoundAdd:
            return "operator+=";
        case BinaryOp::CompoundSub:
            return "operator-=";
        case BinaryOp::CompoundMul:
            return "operator*=";
        case BinaryOp::CompoundDiv:
            return "operator/=";
        case BinaryOp::CompoundMod:
            return "operator%=";
        case BinaryOp::CompoundBitAnd:
            return "operator&=";
        case BinaryOp::CompoundBitOr:
            return "operator|=";
        case BinaryOp::CompoundBitXor:
            return "operator^=";
        case BinaryOp::CompoundShl:
            return "operator<<=";
        case BinaryOp::CompoundShr:
            return "operator>>=";
        case BinaryOp::Assign:
            return "operator=";
        default:
            return "";
        }
    }

    /**
     * @brief Collect free identifier names referenced inside a lambda body for default captures.
     * @param expr Expression subtree inside lambda body.
     * @param bound Names bound by lambda parameters or inner local declarations.
     * @param outFree Ordered list of distinct free identifier names.
     * @param seenFree Membership set preventing duplicate entries.
     */
    void collectFreeVarsInExpr(
        const Expr* expr,
        const std::unordered_set<std::string>& bound,
        std::vector<std::string>& outFree,
        std::unordered_set<std::string>& seenFree);

    /**
     * @brief Collect free identifier names referenced across lambda statements.
     * @param stmt Current statement subtree.
     * @param bound Mutable set of locally bound names in the active lambda block.
     * @param outFree Ordered list of distinct free identifier names.
     * @param seenFree Membership set preventing duplicate entries.
     */
    void collectFreeVarsInStmt(
        const Stmt* stmt,
        std::unordered_set<std::string>& bound,
        std::vector<std::string>& outFree,
        std::unordered_set<std::string>& seenFree)
    {
        if (stmt == nullptr) {
            return;
        }
        if (const auto* blk = dynamic_cast<const CompoundStmt*>(stmt)) {
            std::unordered_set<std::string> innerBound = bound;
            for (const Stmt* s : blk->statements) {
                collectFreeVarsInStmt(s, innerBound, outFree, seenFree);
            }
            return;
        }
        if (const auto* vd = dynamic_cast<const VarDeclStmt*>(stmt)) {
            collectFreeVarsInExpr(vd->initializer, bound, outFree, seenFree);
            for (const Expr* e : vd->initValues) {
                collectFreeVarsInExpr(e, bound, outFree, seenFree);
            }
            bound.insert(vd->name);
            return;
        }
        if (const auto* es = dynamic_cast<const ExprStmt*>(stmt)) {
            collectFreeVarsInExpr(es->expr, bound, outFree, seenFree);
            return;
        }
        if (const auto* rs = dynamic_cast<const ReturnStmt*>(stmt)) {
            collectFreeVarsInExpr(rs->value, bound, outFree, seenFree);
            return;
        }
        if (const auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
            std::unordered_set<std::string> ifBound = bound;
            collectFreeVarsInStmt(ifs->init, ifBound, outFree, seenFree);
            collectFreeVarsInExpr(ifs->condition, ifBound, outFree, seenFree);
            collectFreeVarsInStmt(ifs->thenBranch, ifBound, outFree, seenFree);
            collectFreeVarsInStmt(ifs->elseBranch, ifBound, outFree, seenFree);
            return;
        }
        if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
            collectFreeVarsInExpr(ws->condition, bound, outFree, seenFree);
            collectFreeVarsInStmt(ws->body, bound, outFree, seenFree);
            return;
        }
        if (const auto* dw = dynamic_cast<const DoWhileStmt*>(stmt)) {
            collectFreeVarsInStmt(dw->body, bound, outFree, seenFree);
            collectFreeVarsInExpr(dw->condition, bound, outFree, seenFree);
            return;
        }
        if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
            std::unordered_set<std::string> forBound = bound;
            collectFreeVarsInStmt(fs->init, forBound, outFree, seenFree);
            collectFreeVarsInExpr(fs->condition, forBound, outFree, seenFree);
            collectFreeVarsInExpr(fs->increment, forBound, outFree, seenFree);
            collectFreeVarsInStmt(fs->body, forBound, outFree, seenFree);
            return;
        }
        if (const auto* rf = dynamic_cast<const RangeForStmt*>(stmt)) {
            collectFreeVarsInExpr(rf->rangeExpr, bound, outFree, seenFree);
            std::unordered_set<std::string> rfBound = bound;
            rfBound.insert(rf->varName);
            collectFreeVarsInStmt(rf->body, rfBound, outFree, seenFree);
            return;
        }
        if (const auto* sw = dynamic_cast<const SwitchStmt*>(stmt)) {
            collectFreeVarsInExpr(sw->condition, bound, outFree, seenFree);
            std::unordered_set<std::string> swBound = bound;
            for (const SwitchCase& sc : sw->cases) {
                collectFreeVarsInExpr(sc.value, swBound, outFree, seenFree);
                for (const Stmt* s : sc.body) {
                    collectFreeVarsInStmt(s, swBound, outFree, seenFree);
                }
            }
            return;
        }
        if (const auto* ls = dynamic_cast<const LabelStmt*>(stmt)) {
            collectFreeVarsInStmt(ls->stmt, bound, outFree, seenFree);
            return;
        }
        if (const auto* ts = dynamic_cast<const TryStmt*>(stmt)) {
            collectFreeVarsInStmt(ts->tryBody, bound, outFree, seenFree);
            for (const CatchClause& cc : ts->catches) {
                std::unordered_set<std::string> catchBound = bound;
                if (!cc.varName.empty()) {
                    catchBound.insert(cc.varName);
                }
                collectFreeVarsInStmt(cc.body, catchBound, outFree, seenFree);
            }
        }
    }

    /**
     * @brief Collect free identifier names referenced inside a lambda expression subtree.
     * @param expr Current expression node.
     * @param bound Names bound in the enclosing lambda scope.
     * @param outFree Ordered list of distinct free identifier names.
     * @param seenFree Membership set preventing duplicate entries.
     */
    void collectFreeVarsInExpr(
        const Expr* expr,
        const std::unordered_set<std::string>& bound,
        std::vector<std::string>& outFree,
        std::unordered_set<std::string>& seenFree)
    {
        if (expr == nullptr) {
            return;
        }
        if (const auto* ref = dynamic_cast<const DeclRefExpr*>(expr)) {
            if (!bound.contains(ref->name) && seenFree.insert(ref->name).second) {
                outFree.push_back(ref->name);
            }
            return;
        }
        if (const auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
            collectFreeVarsInExpr(un->operand, bound, outFree, seenFree);
            return;
        }
        if (const auto* inc = dynamic_cast<const IncDecExpr*>(expr)) {
            collectFreeVarsInExpr(inc->operand, bound, outFree, seenFree);
            return;
        }
        if (const auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
            collectFreeVarsInExpr(bin->lhs, bound, outFree, seenFree);
            collectFreeVarsInExpr(bin->rhs, bound, outFree, seenFree);
            return;
        }
        if (const auto* tern = dynamic_cast<const TernaryExpr*>(expr)) {
            collectFreeVarsInExpr(tern->condition, bound, outFree, seenFree);
            collectFreeVarsInExpr(tern->thenExpr, bound, outFree, seenFree);
            collectFreeVarsInExpr(tern->elseExpr, bound, outFree, seenFree);
            return;
        }
        if (const auto* cast = dynamic_cast<const CastExpr*>(expr)) {
            collectFreeVarsInExpr(cast->expr, bound, outFree, seenFree);
            return;
        }
        if (const auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
            collectFreeVarsInExpr(mem->base, bound, outFree, seenFree);
            return;
        }
        if (const auto* sub = dynamic_cast<const SubscriptExpr*>(expr)) {
            collectFreeVarsInExpr(sub->base, bound, outFree, seenFree);
            if (!sub->indices.empty()) {
                for (const Expr* idx : sub->indices) {
                    collectFreeVarsInExpr(idx, bound, outFree, seenFree);
                }
            } else {
                collectFreeVarsInExpr(sub->index, bound, outFree, seenFree);
            }
            return;
        }
        if (const auto* ad = dynamic_cast<const AutoDecayExpr*>(expr)) {
            collectFreeVarsInExpr(ad->operand, bound, outFree, seenFree);
            return;
        }
        if (const auto* fe = dynamic_cast<const FoldExpr*>(expr)) {
            collectFreeVarsInExpr(fe->init, bound, outFree, seenFree);
            collectFreeVarsInExpr(fe->pattern, bound, outFree, seenFree);
            return;
        }
        if (const auto* init = dynamic_cast<const InitListExpr*>(expr)) {
            for (const Expr* e : init->elements) {
                collectFreeVarsInExpr(e, bound, outFree, seenFree);
            }
            return;
        }
        if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
            collectFreeVarsInExpr(call->calleeExpr, bound, outFree, seenFree);
            for (const Expr* a : call->args) {
                collectFreeVarsInExpr(a, bound, outFree, seenFree);
            }
            return;
        }
        if (const auto* ne = dynamic_cast<const NewExpr*>(expr)) {
            collectFreeVarsInExpr(ne->placementAddr, bound, outFree, seenFree);
            collectFreeVarsInExpr(ne->arrayCount, bound, outFree, seenFree);
            for (const Expr* a : ne->args) {
                collectFreeVarsInExpr(a, bound, outFree, seenFree);
            }
            return;
        }
        if (const auto* de = dynamic_cast<const DeleteExpr*>(expr)) {
            collectFreeVarsInExpr(de->operand, bound, outFree, seenFree);
            return;
        }
        if (const auto* lam = dynamic_cast<const LambdaExpr*>(expr)) {
            for (const LambdaCapture& c : lam->captures) {
                if (!bound.contains(c.name) && seenFree.insert(c.name).second) {
                    outFree.push_back(c.name);
                }
            }
            std::unordered_set<std::string> innerBound = bound;
            for (const ParamDecl& p : lam->params) {
                innerBound.insert(p.name);
            }
            collectFreeVarsInStmt(lam->body, innerBound, outFree, seenFree);
        }
    }

} // namespace

Sema::Sema(const TargetInfo& target, DiagnosticsEngine& diagnostics)
    : target_(target)
    , diagnostics_(diagnostics)
{
}

bool Sema::analyze(TranslationUnit* tu)
{
    (void)target_;
    if (tu == nullptr) {
        return false;
    }

    tu_ = tu;
    functions_.clear();
    overloads_.clear();
    globals_.clear();
    constants_.clear();
    unscopedEnumeratorOwners_.clear();
    constValues_.clear();
    localConstValues_.clear();
    aliases_.clear();
    pendingAliases_.clear();
    structs_.clear();
    enums_.clear();
    concepts_.clear();
    analyzedFunctions_.clear();
    lambdaCounter_ = 0;
    templates_.clear();
    indexedFuncTemplateCount_ = 0u;
    funcTemplatesByName_.clear();
    scopes_.clear();
    blockUsings_.clear();
    scopeGraph_.clear();
    activeNamespaces_.clear();
    activeStruct_.clear();
    activeFunction_.clear();
    activeFuncDecl_ = nullptr;
    loopDepth_ = 0;
    inConstEvalContext_ = false;
    laidOutStructs_.clear();
    declaredOwnFields_.clear();
    instantiatingStructs_.clear();
    deferredRelayoutDependents_.clear();

    // 1. Register concepts and templates.
    for (ConceptDecl* cd : tu->concepts) {
        concepts_[cd->qualifiedName] = cd;
        if (cd->name != cd->qualifiedName && !concepts_.contains(cd->name)) {
            concepts_[cd->name] = cd;
        }
    }
    // [ISO/IEC 14882:2024 §6.3] Track primary class and variable template definitions for single-TU ODR.
    std::unordered_set<std::string> seenPrimaryStructTmpls;
    std::unordered_set<std::string> seenPrimaryVarTmpls;
    for (TemplateDecl* tmpl : tu->templates) {
        if (tmpl->templatedStruct != nullptr && !tmpl->templatedStruct->isForwardDecl
            && !tmpl->isExplicitSpecialization && !tmpl->isPartialSpecialization) {
            if (!seenPrimaryStructTmpls.insert(tmpl->qualifiedName).second) {
                diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, tmpl->location, tmpl->qualifiedName);
                return false;
            }
        }
        if (tmpl->templatedVar != nullptr && !tmpl->isExplicitSpecialization && !tmpl->isPartialSpecialization) {
            if (!seenPrimaryVarTmpls.insert(tmpl->qualifiedName).second) {
                diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, tmpl->location, tmpl->qualifiedName);
                return false;
            }
        }
        // [ISO/IEC 14882:2024 §13.2/12] Merge default template arguments from earlier forward declarations.
        if (tmpl->templatedStruct != nullptr && !tmpl->templatedStruct->isForwardDecl
            && !tmpl->isExplicitSpecialization && !tmpl->isPartialSpecialization) {
            for (TemplateDecl* prev : templates_) {
                if (prev->templatedStruct != nullptr && prev->templatedStruct->isForwardDecl
                    && !prev->isExplicitSpecialization && !prev->isPartialSpecialization
                    && prev->qualifiedName == tmpl->qualifiedName && prev->params.size() == tmpl->params.size()) {
                    for (size_t pi = 0; pi < tmpl->params.size(); ++pi) {
                        if (!tmpl->params[pi].hasDefault && prev->params[pi].hasDefault) {
                            tmpl->params[pi].hasDefault = true;
                            tmpl->params[pi].defaultType = prev->params[pi].defaultType;
                            tmpl->params[pi].defaultExpr = prev->params[pi].defaultExpr;
                        }
                    }
                }
            }
        }
        // [ISO/IEC 14882:2024 §13.10.3] Deduplicate identical declaration-only function template redeclarations.
        if (tmpl->templatedFunction != nullptr && tmpl->templatedFunction->isDeclarationOnly
            && !tmpl->isExplicitSpecialization && !tmpl->isPartialSpecialization) {
            bool dupDeclOnly = false;
            for (const TemplateDecl* prev : templates_) {
                if (prev != nullptr && prev->templatedFunction != nullptr
                    && !prev->isExplicitSpecialization && !prev->isPartialSpecialization
                    && prev->qualifiedName == tmpl->qualifiedName
                    && prev->params.size() == tmpl->params.size()
                    && prev->templatedFunction->params.size() == tmpl->templatedFunction->params.size()) {
                    bool sameParams = true;
                    for (size_t ti = 0; ti < tmpl->params.size(); ++ti) {
                        const TemplateParam& tpA = prev->params[ti];
                        const TemplateParam& tpB = tmpl->params[ti];
                        if (tpA.isTypeParam != tpB.isTypeParam
                            || tpA.isTemplateTemplate != tpB.isTemplateTemplate
                            || tpA.isAutoNTTP != tpB.isAutoNTTP
                            || tpA.isParameterPack != tpB.isParameterPack
                            || (!tpA.isTypeParam && !tpA.isTemplateTemplate && !(tpA.nonType == tpB.nonType))) {
                            sameParams = false;
                            break;
                        }
                    }
                    if (sameParams) {
                        for (size_t pi = 0; pi < tmpl->templatedFunction->params.size(); ++pi) {
                            if (!(prev->templatedFunction->params[pi].richType == tmpl->templatedFunction->params[pi].richType)) {
                                sameParams = false;
                                break;
                            }
                        }
                    }
                    if (sameParams) {
                        dupDeclOnly = true;
                        break;
                    }
                }
            }
            if (dupDeclOnly) {
                continue;
            }
        }
        templates_.push_back(tmpl);
    }

    auto extractEnclosingNs = [](const std::string& qname) -> std::vector<std::string> {
        std::vector<std::string> ns;
        size_t pos = 0;
        while (true) {
            const size_t sep = qname.find("::", pos);
            if (sep == std::string::npos) {
                break;
            }
            if (sep > pos) {
                ns.push_back(qname.substr(pos, sep - pos));
            }
            pos = sep + 2;
        }
        return ns;
    };

    // 2. Pre-register enums and enumerator constants before alias resolution.
    std::unordered_set<std::string> seenEnumDefs;
    for (EnumDecl* ed : tu->enums) {
        if (!ed->name.empty() && !ed->enumerators.empty() && !seenEnumDefs.insert(ed->qualifiedName).second) {
            diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, ed->location, ed->qualifiedName);
            return false;
        }
        const auto prevEit = enums_.find(ed->qualifiedName);
        if (prevEit == enums_.end() || prevEit->second == nullptr
            || (prevEit->second->enumerators.empty() && !ed->enumerators.empty())) {
            enums_[ed->qualifiedName] = ed;
        }
        if (ed->name != ed->qualifiedName && !enums_.contains(ed->name)) {
            enums_[ed->name] = ed;
        }
        for (const auto& [ename, eval] : ed->enumerators) {
            const std::string qConst = ed->qualifiedName + "::" + ename;
            constants_[qConst] = eval;
            if (!ed->isScoped) {
                // [ISO/IEC 14882:2024 §9.7.1] Unscoped enumerators are visible in the enclosing scope.
                constants_[ename] = eval;
                if (!ed->qualifiedName.empty()) {
                    // [ISO/IEC 14882:2024 §9.7.1] Preserve unscoped enum type for enumerators in enclosing scope.
                    if (!unscopedEnumeratorOwners_.contains(ename)) {
                        unscopedEnumeratorOwners_[ename] = ed->qualifiedName;
                    }
                    if (const size_t sep = ed->qualifiedName.rfind("::"); sep != std::string::npos) {
                        const std::string encKey = ed->qualifiedName.substr(0, sep) + "::" + ename;
                        constants_[encKey] = eval;
                        unscopedEnumeratorOwners_[encKey] = ed->qualifiedName;
                    }
                } else if (const size_t sep = ed->qualifiedName.rfind("::"); sep != std::string::npos) {
                    constants_[ed->qualifiedName.substr(0, sep) + "::" + ename] = eval;
                }
            }
        }
    }

    // 3. Pre-register structs before alias resolution so templates can reference sibling types.
    std::unordered_map<std::string, StructDecl*> seenStructDefs;
    for (StructDecl* sd : tu->structs) {
        if (!sd->isTemplateInstantiation && !sd->name.empty() && !sd->isForwardDecl) {
            if (const auto prevIt = seenStructDefs.find(sd->qualifiedName);
                prevIt != seenStructDefs.end() && prevIt->second != sd) {
                diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, sd->location, sd->qualifiedName);
                return false;
            }
            seenStructDefs[sd->qualifiedName] = sd;
            std::unordered_set<std::string> seenFields;
            for (const StructField& f : sd->fields) {
                if (!f.name.empty() && !seenFields.insert(f.name).second) {
                    diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, sd->location, sd->qualifiedName + "::" + f.name);
                    return false;
                }
            }
        }
        const auto existingIt = structs_.find(sd->qualifiedName);
        if (existingIt == structs_.end() || existingIt->second == nullptr
            || (existingIt->second->isForwardDecl && !sd->isForwardDecl)) {
            structs_[sd->qualifiedName] = sd;
        }
        if (sd->name != sd->qualifiedName) {
            const auto shortIt = structs_.find(sd->name);
            if (shortIt == structs_.end() || shortIt->second == nullptr
                || (shortIt->second->isForwardDecl && !sd->isForwardDecl)) {
                structs_[sd->name] = sd;
            }
        }
    }

    // 4. Register type aliases with enclosing namespace scope.
    // Pass 4a: resolve non-template-id aliases first so constexpr helper signatures see them.
    // Pre-register constexpr free functions before Pass 4b so template aliases like std::milli can call them.
    std::unordered_map<std::string, Type> seenAliasDefs;
    auto registerAliasDecl = [&](TypeAliasDecl* alias) -> bool {
        pendingAliases_.erase(alias->qualifiedName);
        if (alias->name != alias->qualifiedName) {
            if (const auto sit = pendingAliases_.find(alias->name);
                sit != pendingAliases_.end() && sit->second == alias) {
                pendingAliases_.erase(sit);
            }
        }
        const std::vector<std::string> aliasNs = extractEnclosingNs(alias->qualifiedName);
        const Type resolved = resolveType(alias->targetType, aliasNs);
        if (const auto prevIt = seenAliasDefs.find(alias->qualifiedName); prevIt != seenAliasDefs.end()) {
            // [ISO/IEC 14882:2024 §9.2.4] Permit alias redeclaration when types match or involve unevaluated decltype/CTAD.
            auto isUnresolvedAliasType = [&](const Type& t) -> bool {
                if (t.structName.find("decltype(") != std::string::npos
                    || t.structName == "__dependent_failure::decltype"
                    || t.decltypeExpr != nullptr
                    || t.base == BaseTypeKind::Auto
                    || t.base == BaseTypeKind::TemplateParam) {
                    return true;
                }
                if (t.canonicalType.isValid() && tu_ != nullptr && tu_->typeSystem != nullptr) {
                    const TypeNodeKind kind = tu_->typeSystem->kindOf(t.canonicalType);
                    if (kind == TypeNodeKind::Decltype || kind == TypeNodeKind::Dependent || kind == TypeNodeKind::Auto) {
                        return true;
                    }
                }
                return false;
            };
            if (!isUnresolvedAliasType(prevIt->second) && !isUnresolvedAliasType(resolved) && !(prevIt->second == resolved)) {
                diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, alias->location, alias->qualifiedName);
                return false;
            }
        } else {
            seenAliasDefs.emplace(alias->qualifiedName, resolved);
        }
        aliases_[alias->qualifiedName] = resolved;
        if (alias->name != alias->qualifiedName && !aliases_.contains(alias->name)) {
            aliases_[alias->name] = resolved;
        }
        return true;
    };
    std::vector<TypeAliasDecl*> deferredTmplAliases;
    for (size_t ai = 0; ai < tu->aliases.size(); ++ai) {
        TypeAliasDecl* alias = tu->aliases[ai];
        if (alias->targetType.hasTemplateArgs || !alias->targetType.templateArgs.empty()
            || !alias->targetType.memberTypeName.empty() || alias->targetType.decltypeExpr != nullptr) {
            deferredTmplAliases.push_back(alias);
            continue;
        }
        if (!registerAliasDecl(alias)) {
            return false;
        }
    }
    // [ISO/IEC 14882:2024 §13.7.3] Build scopeGraph_ before constexpr pre-registration and defer template-id
    // signatures until Pass 5 so early resolveType cannot cache incomplete instantiations such as std::ratio<1, 1>.
    buildScopeGraph();
    auto hasTemplateIdPart = [](const Type& t) -> bool {
        return t.hasTemplateArgs || !t.templateArgs.empty() || !t.memberTypeName.empty();
    };
    const size_t constexprPreRegCount = tu->functions.size();
    for (size_t fi = 0; fi < constexprPreRegCount; ++fi) {
        FunctionDecl* fn = tu->functions[fi];
        if (fn == nullptr || fn->isMemberMethod || fn->isConstructor || fn->isDestructor || !fn->isConstexpr) {
            continue;
        }
        bool deferForTemplateId = hasTemplateIdPart(fn->returnRichType);
        for (const ParamDecl& p : fn->params) {
            if (hasTemplateIdPart(p.richType)) {
                deferForTemplateId = true;
                break;
            }
        }
        if (deferForTemplateId) {
            continue;
        }
        const std::vector<std::string> fnNs = extractEnclosingNs(fn->qualifiedName);
        const size_t snap = diagnostics_.snapshot();
        Type retT = resolveType(fn->returnRichType, fnNs);
        std::vector<Type> pTypes;
        pTypes.reserve(fn->params.size());
        bool typesOk = (diagnostics_.snapshot() == snap);
        for (const ParamDecl& p : fn->params) {
            pTypes.push_back(resolveType(p.richType, fnNs));
        }
        if (diagnostics_.snapshot() != snap || !typesOk) {
            diagnostics_.restore(snap);
            continue;
        }
        fn->returnRichType = retT;
        fn->returnType = retT.toTypeKind();
        for (size_t pi = 0; pi < fn->params.size(); ++pi) {
            fn->params[pi].richType = pTypes[pi];
            fn->params[pi].type = pTypes[pi].toTypeKind();
        }
        FunctionSignature sig {
            retT,
            std::move(pTypes),
            fn->linkage,
            !fn->isDeclarationOnly,
            true,
            false,
            "",
            fn,
            false
        };
        if (!functions_.contains(fn->qualifiedName)) {
            functions_.emplace(fn->qualifiedName, sig);
        }
        overloads_[fn->qualifiedName].push_back(std::move(sig));
    }
    for (TypeAliasDecl* alias : deferredTmplAliases) {
        if (alias == nullptr) {
            continue;
        }
        pendingAliases_.emplace(alias->qualifiedName, alias);
        if (alias->name != alias->qualifiedName) {
            pendingAliases_.emplace(alias->name, alias);
        }
    }
    for (TypeAliasDecl* alias : deferredTmplAliases) {
        if (alias == nullptr) {
            continue;
        }
        if (aliases_.contains(alias->qualifiedName) && !seenAliasDefs.contains(alias->qualifiedName)) {
            seenAliasDefs.emplace(alias->qualifiedName, aliases_[alias->qualifiedName]);
            continue;
        }
        if (!registerAliasDecl(alias)) {
            pendingAliases_.clear();
            return false;
        }
    }
    pendingAliases_.clear();
    buildScopeGraph();

    // 5. Resolve enum underlying types after aliases are registered.
    for (size_t ei = 0; ei < tu->enums.size(); ++ei) {
        EnumDecl* ed = tu->enums[ei];
        ed->underlyingType = resolveType(ed->underlyingType, extractEnclosingNs(ed->qualifiedName));
    }
    for (auto& [aliasKey, aliasType] : aliases_) {
        (void)aliasKey;
        if (aliasType.base == BaseTypeKind::Enum) {
            if (const auto eit = enums_.find(aliasType.structName); eit != enums_.end() && eit->second != nullptr) {
                aliasType.enumUnderlyingBase = eit->second->underlyingType.base;
            }
        }
    }

    // Helper to detect nested or local classes declared inside uninstantiated templates.
    auto isDependentTemplateNestedStruct = [&](const StructDecl* sd) -> bool {
        if (sd == nullptr || sd->isTemplateInstantiation) {
            return false;
        }
        if (sd->qualifiedName.starts_with("__local_")
            || sd->qualifiedName.find("::__local_") != std::string::npos) {
            for (const StructField& f : sd->fields) {
                if (f.type.base == BaseTypeKind::TemplateParam
                    || (f.type.arrayLength == 0 && f.type.arrayLengthExpr != nullptr)) {
                    return true;
                }
            }
        }
        for (const TemplateDecl* td : tu->templates) {
            if (td != nullptr && td->templatedStruct != nullptr
                && !td->templatedStruct->qualifiedName.empty()
                && sd->qualifiedName.starts_with(td->templatedStruct->qualifiedName + "::")) {
                return true;
            }
        }
        return false;
    };

    // Pre-register scalar integral constexpr globals into constants_ before layoutStruct runs.
    for (const GlobalVarDecl* gv : tu->globals) {
        if (gv == nullptr || !gv->isConstexpr || gv->initializer == nullptr) {
            continue;
        }
        if (const auto* il = dynamic_cast<const IntLiteralExpr*>(gv->initializer)) {
            constants_[gv->qualifiedName] = il->value;
        }
    }
    buildScopeGraph();
    // Second pass: evaluate simple integral/enum constexpr globals after scope graph is built.
    for (const GlobalVarDecl* gv : tu->globals) {
        if (gv == nullptr || !gv->isConstexpr || gv->initializer == nullptr
            || constants_.contains(gv->qualifiedName)) {
            continue;
        }
        const auto savedNs = activeNamespaces_;
        activeNamespaces_ = extractEnclosingNs(gv->qualifiedName);
        const Type resolvedGvT = resolveType(gv->type, activeNamespaces_);
        if (resolvedGvT.isIntegral() || resolvedGvT.base == BaseTypeKind::Enum) {
            const size_t savedDiags = diagnostics_.snapshot();
            const auto savedAnalyzed = analyzedFunctions_;
            int64_t val = 0;
            const bool evalOk = evalConstExpr(gv->initializer, val);
            if (evalOk) {
                constants_[gv->qualifiedName] = val;
            } else {
                // [ISO/IEC 14882:2024 §7.7] Roll back early analysis marks when speculative pre-registration fails.
                for (const FunctionDecl* fn : analyzedFunctions_) {
                    if (fn != nullptr && !savedAnalyzed.contains(fn)) {
                        const_cast<FunctionDecl*>(fn)->isAnalyzed = false;
                    }
                }
                analyzedFunctions_ = savedAnalyzed;
            }
            diagnostics_.restore(savedDiags);
        }
        activeNamespaces_ = savedNs;
    }

    // 6. Lay out complete struct definitions.
    for (size_t i = 0; i < tu->structs.size(); ++i) {
        if (!tu->structs[i]->isForwardDecl && !isDependentTemplateNestedStruct(tu->structs[i])
            && !layoutStruct(tu->structs[i])) {
            return false;
        }
    }
    buildScopeGraph();

    // [ISO/IEC 14882:2024 §9.9/8] Reject namespace-scope using-declarations that name a class member.
    for (const UsingDecl* ud : tu->usingDecls) {
        if (ud == nullptr || ud->isDirective || ud->isNamespaceAlias || ud->isEnum || ud->scopes.empty()) {
            continue;
        }
        std::string scopePath;
        for (size_t i = 0; i < ud->scopes.size(); ++i) {
            if (i > 0) {
                scopePath.append("::");
            }
            scopePath.append(ud->scopes[i]);
        }
        bool namesClass = structs_.contains(scopePath);
        if (!namesClass) {
            for (size_t n = ud->enclosingNamespaces.size(); n > 0; --n) {
                std::string prefix;
                for (size_t i = 0; i < n; ++i) {
                    prefix.append(ud->enclosingNamespaces[i]);
                    prefix.append("::");
                }
                if (structs_.contains(prefix + scopePath)) {
                    namesClass = true;
                    break;
                }
            }
        }
        if (namesClass) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, ud->location, "using declaration cannot refer to class member");
            return false;
        }
    }

    // Helper to register a FunctionDecl signature.
    auto registerFunc = [&](FunctionDecl* fn) -> bool {
        fn->returnRichType = resolveType(fn->returnRichType, fn->scopeNamespaces);
        fn->returnType = fn->returnRichType.toTypeKind();
        if (fn->isMemberMethod && fn->ownerStruct.ends_with("::promise_type")
            && (fn->name == "operator new" || fn->name == "operator new[]"
                || fn->name == "operator delete" || fn->name == "operator delete[]")) {
            // [ISO/IEC 14882:2024 §11.4.11] Coroutine promise allocation hooks are implicitly static.
            fn->isStatic = true;
        }
        if (fn->qualifiedName.empty()) {
            fn->qualifiedName = fn->name;
        }
        std::vector<Type> paramTypes;
        paramTypes.reserve(fn->params.size());
        for (ParamDecl& param : fn->params) {
            param.richType = resolveType(param.richType, fn->scopeNamespaces);
            // [ISO/IEC 14882:2024 §9.3.4.6] Adjust non-reference array parameter T[N] (including va_list) to pointer T*.
            if (!param.richType.isReference && param.richType.isArray()) {
                param.richType.arrayLength = 0;
                param.richType.arrayLengthParam.clear();
                param.richType.arrayLengthExpr = nullptr;
                ++param.richType.pointerDepth;
                param.richType.canonicalType = QualType { };
            }
            param.type = param.richType.toTypeKind();
            paramTypes.push_back(param.richType);
        }

        const std::string funcKey = fn->isConstructor
            ? (fn->qualifiedName + "#" + std::to_string(paramTypes.size()))
            : fn->qualifiedName;
        std::string regKey = funcKey;
        if (!fn->isConstructor && fn->isConstMethod) {
            regKey += "#const";
        }
        if (!fn->isConstructor && fn->isVolatileMethod) {
            regKey += "#volatile";
        }

        if (fn->isFriend) {
            FunctionSignature sig {
                fn->returnRichType,
                paramTypes,
                fn->linkage,
                !fn->isDeclarationOnly,
                fn->isConstexpr || fn->isConsteval,
                false,
                fn->ownerStruct,
                fn,
                false
            };
            if (!functions_.contains(regKey)) {
                functions_.emplace(regKey, std::move(sig));
            } else if (!fn->isDeclarationOnly && !functions_[regKey].hasBody) {
                functions_[regKey] = std::move(sig);
            }
            return true;
        }

        auto& ovList = overloads_[fn->qualifiedName];
        bool matchedExisting = false;
        for (FunctionSignature& existing : ovList) {
            // [ISO/IEC 14882:2024 §16.4.6.1] Distinguish const, volatile, and ref-qualified member overloads.
            if (existing.paramTypes == paramTypes && existing.isConstMethod == fn->isConstMethod
                && (existing.decl == nullptr
                    || (existing.decl->isVolatileMethod == fn->isVolatileMethod
                        && existing.decl->refQualifier == fn->refQualifier))) {
                if (existing.decl == fn) {
                    matchedExisting = true;
                    break;
                }
                if (!fn->isDeclarationOnly && existing.hasBody) {
                    diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, fn->location, fn->name);
                    return false;
                }
                if (existing.returnType != fn->returnRichType) {
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, fn->location, fn->name);
                    return false;
                }
                // [ISO/IEC 14882:2024 §9.3.4.7] Merge default arguments across redeclarations and definition.
                if (existing.decl != nullptr) {
                    for (size_t pi = 0; pi < fn->params.size() && pi < existing.decl->params.size(); ++pi) {
                        if (fn->params[pi].defaultValue == nullptr && existing.decl->params[pi].defaultValue != nullptr) {
                            fn->params[pi].defaultValue = existing.decl->params[pi].defaultValue;
                        } else if (existing.decl->params[pi].defaultValue == nullptr && fn->params[pi].defaultValue != nullptr) {
                            existing.decl->params[pi].defaultValue = fn->params[pi].defaultValue;
                        }
                    }
                }
                if (!fn->isDeclarationOnly) {
                    existing.hasBody = true;
                    existing.decl = fn;
                }
                matchedExisting = true;
                break;
            }
        }
        if (!matchedExisting) {
            FunctionSignature sig {
                fn->returnRichType,
                paramTypes,
                fn->linkage,
                !fn->isDeclarationOnly,
                fn->isConstexpr || fn->isConsteval,
                fn->isMemberMethod,
                fn->ownerStruct,
                fn,
                fn->isConstMethod
            };
            ovList.push_back(sig);
            if (fn->isConstructor && !fn->ownerStruct.empty()) {
                const std::string ctorAlias = fn->ownerStruct + "::__ctor";
                if (fn->qualifiedName != ctorAlias) {
                    overloads_[ctorAlias].push_back(sig);
                }
            }
            if (!functions_.contains(regKey)) {
                functions_.emplace(regKey, sig);
            } else if (!fn->isDeclarationOnly && !functions_[regKey].hasBody) {
                functions_[regKey] = sig;
            }
            if (!fn->isConstructor && fn->isConstMethod && !functions_.contains(funcKey)) {
                functions_.emplace(funcKey, std::move(sig));
            } else if (!fn->isConstructor && !fn->isConstMethod && !functions_.contains(funcKey)) {
                functions_[funcKey] = std::move(sig);
            }
        } else {
            const auto fit = functions_.find(regKey);
            if (fit != functions_.end() && fit->second.paramTypes == paramTypes && !fn->isDeclarationOnly) {
                fit->second.hasBody = true;
                fit->second.decl = fn;
            }
        }
        return true;
    };

    // 5. Register struct methods, hidden friends, and free functions.
    // [ISO/IEC 14882:2024 §6.7.5.5/2] Predeclare global allocation and deallocation functions.
    {
        auto predeclareGlobalAlloc = [&](const char* name, const Type& retT, std::vector<Type> pTypes, bool isNoexcept) {
            auto fn = std::make_unique<FunctionDecl>();
            fn->name = name;
            fn->qualifiedName = name;
            fn->returnRichType = retT;
            fn->returnType = retT.toTypeKind();
            fn->isDeclarationOnly = true;
            fn->isNoexcept = isNoexcept;
            for (const Type& pt : pTypes) {
                ParamDecl pd;
                pd.richType = pt;
                pd.type = pt.toTypeKind();
                fn->params.push_back(std::move(pd));
            }
            FunctionDecl* raw = fn.get();
            tu->synthesizedNodes.push_back(std::move(fn));
            registerFunc(raw);
        };
        Type voidT { };
        voidT.base = BaseTypeKind::Void;
        Type voidPtrT { };
        voidPtrT.base = BaseTypeKind::Void;
        voidPtrT.pointerDepth = 1;
        Type sizeT { };
        sizeT.base = BaseTypeKind::UInt64;
        predeclareGlobalAlloc("operator new", voidPtrT, { sizeT }, false);
        predeclareGlobalAlloc("operator new[]", voidPtrT, { sizeT }, false);
        predeclareGlobalAlloc("operator delete", voidT, { voidPtrT }, true);
        predeclareGlobalAlloc("operator delete[]", voidT, { voidPtrT }, true);
        predeclareGlobalAlloc("operator delete", voidT, { voidPtrT, sizeT }, true);
        predeclareGlobalAlloc("operator delete[]", voidT, { voidPtrT, sizeT }, true);
    }
    const size_t regStructCount = tu->structs.size();
    for (size_t si = 0; si < regStructCount; ++si) {
        StructDecl* sd = tu->structs[si];
        if (sd->isTemplateInstantiation || isDependentTemplateNestedStruct(sd)) {
            continue;
        }
        std::vector<FunctionDecl*> synthEqMethods;
        const size_t regMethodCount = sd->methods.size();
        for (size_t mi = 0; mi < regMethodCount; ++mi) {
            FunctionDecl* method = sd->methods[mi];
            if (!registerFunc(method)) {
                return false;
            }
            if (method->isDefaulted && (method->name == "operator==" || method->name == "operator<=>")) {
                synthesizeDefaultedComparison(method, sd->qualifiedName);
            }
            // [ISO/IEC 14882:2024 §11.10.1/1] Defaulted operator<=> implicitly declares defaulted operator==.
            if (method->isDefaulted && method->name == "operator<=>") {
                bool hasEq = false;
                for (const FunctionDecl* other : sd->methods) {
                    if (other != nullptr && other->name == "operator=="
                        && other->params.size() == method->params.size()
                        && other->isConstMethod == method->isConstMethod) {
                        hasEq = true;
                        break;
                    }
                }
                if (!hasEq) {
                    auto eqOwned = std::make_unique<FunctionDecl>();
                    FunctionDecl* eqFn = eqOwned.get();
                    eqFn->location = method->location;
                    eqFn->name = "operator==";
                    eqFn->qualifiedName = sd->qualifiedName + "::operator==";
                    eqFn->returnRichType = Type::fromTypeKind(TypeKind::Bool);
                    eqFn->returnType = TypeKind::Bool;
                    eqFn->isDefaulted = true;
                    eqFn->isInline = true;
                    eqFn->isConstexpr = method->isConstexpr;
                    eqFn->isNoexcept = method->isNoexcept;
                    eqFn->isMemberMethod = true;
                    eqFn->isConstMethod = method->isConstMethod;
                    eqFn->ownerStruct = sd->qualifiedName;
                    eqFn->scopeNamespaces = method->scopeNamespaces;
                    eqFn->params = method->params;
                    auto bodyOwned = std::make_unique<CompoundStmt>();
                    bodyOwned->location = method->location;
                    eqFn->body = bodyOwned.get();
                    tu->synthesizedNodes.push_back(std::move(bodyOwned));
                    tu->synthesizedNodes.push_back(std::move(eqOwned));
                    synthEqMethods.push_back(eqFn);
                }
            }
            if (method->isDefaulted && method->name == "operator=") {
                synthesizeDefaultedAssign(method, sd->qualifiedName);
            }
        }
        for (FunctionDecl* eqFn : synthEqMethods) {
            if (!registerFunc(eqFn)) {
                return false;
            }
            synthesizeDefaultedComparison(eqFn, sd->qualifiedName);
            sd->methods.push_back(eqFn);
        }
        const size_t regFriendCount = sd->friendFunctions.size();
        for (size_t fri = 0; fri < regFriendCount; ++fri) {
            FunctionDecl* friendFn = sd->friendFunctions[fri];
            if (!registerFunc(friendFn)) {
                return false;
            }
        }
    }
    const size_t regFnCount = tu->functions.size();
    for (size_t fi = 0; fi < regFnCount; ++fi) {
        FunctionDecl* fn = tu->functions[fi];
        if (!registerFunc(fn)) {
            return false;
        }
    }
    buildScopeGraph();
    const size_t implicitStructCount = tu->structs.size();
    for (size_t si = 0; si < implicitStructCount; ++si) {
        StructDecl* sd = tu->structs[si];
        if (!sd->isTemplateInstantiation && !isDependentTemplateNestedStruct(sd)) {
            declareImplicitSpecialMembers(sd);
        }
    }

    // Pre-analyze in-class default member initializers so Pass 6 global constexpr evaluation
    // sees resolved types (such as typeid(*this) NSDMIs); defer failures to Pass 8.
    std::unordered_set<const Expr*> analyzedDefaultInits;
    for (StructDecl* sd : tu->structs) {
        if (sd == nullptr || sd->isForwardDecl || isDependentTemplateNestedStruct(sd)) {
            continue;
        }
        for (StructField& f : sd->fields) {
            if (f.defaultInit != nullptr && !analyzedDefaultInits.contains(f.defaultInit)) {
                const auto savedNs = activeNamespaces_;
                const std::string savedStruct = activeStruct_;
                const size_t snap = diagnostics_.snapshot();
                activeNamespaces_ = extractEnclosingNs(sd->qualifiedName);
                activeStruct_ = sd->qualifiedName;
                const bool okDefault = analyzeExpr(f.defaultInit);
                if (okDefault && diagnostics_.snapshot() == snap) {
                    if (auto* il = dynamic_cast<InitListExpr*>(f.defaultInit); il != nullptr && il->typeName.empty()) {
                        il->richType = f.type;
                        il->inferredType = f.type.toTypeKind();
                    }
                    if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer() && !f.type.isReference) {
                        coerceAggregateElem(f.defaultInit, f.type);
                    }
                    analyzedDefaultInits.insert(f.defaultInit);
                } else {
                    diagnostics_.restore(snap);
                }
                activeNamespaces_ = savedNs;
                activeStruct_ = savedStruct;
            }
        }
    }

    // 6. Register and check global variables.
    bool hasGlobalConstError = false;
    std::unordered_set<std::string> seenGlobalDefs;
    std::unordered_set<std::string> externDeclaredGlobals;
    const size_t regGlobalCount = tu->globals.size();
    for (size_t gi = 0; gi < regGlobalCount; ++gi) {
        GlobalVarDecl* gv = tu->globals[gi];
        if (gv->isExtern || gv->hasExplicitExtern) {
            externDeclaredGlobals.insert(gv->qualifiedName);
        }
        if (externDeclaredGlobals.contains(gv->qualifiedName)) {
            // [ISO/IEC 14882:2024 §6.6/3.2] Prior extern declaration gives const definition external linkage.
            gv->hasExplicitExtern = true;
        }
        const bool isGlobalDef = !gv->isExtern || gv->initializer != nullptr || !gv->initValues.empty();
        if (isGlobalDef && !gv->name.empty() && !seenGlobalDefs.insert(gv->qualifiedName).second) {
            diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, gv->location, gv->qualifiedName);
            return false;
        }
        std::vector<std::string> gvNamespaces;
        size_t nsPos = 0;
        while (true) {
            const size_t sep = gv->qualifiedName.find("::", nsPos);
            if (sep == std::string::npos) {
                break;
            }
            gvNamespaces.push_back(gv->qualifiedName.substr(nsPos, sep - nsPos));
            nsPos = sep + 2;
        }
        gv->type = resolveType(gv->type, gvNamespaces);
        globals_[gv->qualifiedName] = gv->type;
        if (gv->isConstexpr && gv->isConstinit) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, gv->location, gv->qualifiedName);
            return false;
        }
        if ((gv->type.isReference || gv->type.isRvalueRef)
            && !gv->isExtern && !gv->hasBraceInit && gv->initializer == nullptr && gv->initValues.empty()) {
            // [ISO/IEC 14882:2024 §9.4.4/3] Reference variable definition requires an initializer.
            diagnostics_.emitError(DiagnosticId::NonConstLValueBind, gv->location, gv->qualifiedName);
            return false;
        }
        if (gv->initializer != nullptr) {
            const auto savedNs = activeNamespaces_;
            activeNamespaces_ = gvNamespaces;
            const bool okInit = analyzeExpr(gv->initializer);
            activeNamespaces_ = savedNs;
            if (!okInit) {
                return false;
            }
            if (gv->type.base == BaseTypeKind::Auto) {
                Type deduced = gv->initializer->richType;
                if (gv->type.pointerDepth > 0 && deduced.pointerDepth >= gv->type.pointerDepth) {
                    deduced.isPointeeConst = deduced.isPointeeConst || gv->type.isPointeeConst;
                    deduced.isPointeeVolatile = deduced.isPointeeVolatile || gv->type.isPointeeVolatile;
                } else {
                    deduced.isReference = gv->type.isReference;
                    deduced.isRvalueRef = gv->type.isRvalueRef;
                }
                deduced.isConst = deduced.isConst || gv->type.isConst;
                deduced.isVolatile = deduced.isVolatile || gv->type.isVolatile;
                gv->type = deduced;
                globals_[gv->qualifiedName] = gv->type;
            }
            if (!isCompatibleStructPtrInit(
                    gv->type,
                    gv->initializer->richType,
                    [&](const std::string& d, const std::string& b) { return isDerivedFrom(d, b); })) {
                // [ISO/IEC 14882:2024 §7.3.12] Reject unrelated struct pointer conversion.
                diagnostics_.emitError(DiagnosticId::TypeMismatch, gv->location, gv->qualifiedName);
                return false;
            }
            resolveOverloadedFunctionAddress(gv->initializer, gv->type);
        }
        if (gv->type.base == BaseTypeKind::Struct && !gv->type.isPointer() && !gv->type.isReference) {
            const auto sit = structs_.find(gv->type.structName);
            if (sit != structs_.end() && sit->second->isAbstract) {
                diagnostics_.emitError(DiagnosticId::AbstractClassInstantiation, gv->location, gv->type.structName);
                return false;
            }
        }
        for (Expr* elem : gv->initValues) {
            const auto savedNs = activeNamespaces_;
            activeNamespaces_ = gvNamespaces;
            const bool okElem = analyzeExpr(elem);
            activeNamespaces_ = savedNs;
            if (!okElem) {
                return false;
            }
        }
        if (!gv->initValues.empty() && !gv->type.isPointer() && !gv->type.isReference) {
            // [ISO/IEC 14882:2024 §9.4.2] Copy-initialize aggregate and array elements, propagating target types to nested braced-init-lists.
            const auto savedNs = activeNamespaces_;
            activeNamespaces_ = gvNamespaces;
            bool coerceOk = true;
            if (gv->type.isArray()) {
                Type elemT = gv->type;
                elemT.arrayLength = 0;
                elemT.isConst = false;
                elemT.canonicalType = QualType { };
                for (Expr*& elem : gv->initValues) {
                    if (!coerceAggregateElem(elem, elemT)) {
                        coerceOk = false;
                        break;
                    }
                }
            } else if (gv->type.base == BaseTypeKind::Struct && !overloads_.contains(gv->type.structName + "::__ctor")) {
                const auto sit = structs_.find(gv->type.structName);
                if (sit != structs_.end() && sit->second != nullptr) {
                    const StructDecl* sd = sit->second;
                    // [ISO/IEC 14882:2024 §11.4.10 / §9.4.2] Reject excess positional aggregate initializers.
                    bool isTmplBlueprint = (sd->fields.empty()
                        && (sd->isForwardDecl || sd->qualifiedName.find('<') != std::string::npos));
                    if (!isTmplBlueprint) {
                        for (const TemplateDecl* td : templates_) {
                            if (td != nullptr && td->templatedStruct != nullptr
                                && (td->templatedStruct == sd || td->qualifiedName == sd->qualifiedName
                                    || (sd->fields.empty() && td->name == sd->name))) {
                                isTmplBlueprint = true;
                                break;
                            }
                        }
                    }
                    if (!isTmplBlueprint && !sd->isUnion && sd->bases.empty()) {
                        size_t initableFields = 0;
                        for (const StructField& f : sd->fields) {
                            if (!(f.isBitfield && f.name.empty())) {
                                ++initableFields;
                            }
                        }
                        bool hasAnyDesig = false;
                        for (const std::string& d : gv->initDesignators) {
                            if (!d.empty()) {
                                hasAnyDesig = true;
                                break;
                            }
                        }
                        if (!hasAnyDesig && gv->initValues.size() > initableFields) {
                            diagnostics_.emitError(DiagnosticId::TypeMismatch, gv->location, "excess aggregate initializer");
                            activeNamespaces_ = savedNs;
                            return false;
                        }
                    }
                    for (size_t i = 0; i < gv->initValues.size(); ++i) {
                        const StructField* fPtr = nullptr;
                        if (i < gv->initDesignators.size() && !gv->initDesignators[i].empty()) {
                            for (const StructField& f : sd->fields) {
                                if (f.name == gv->initDesignators[i]) {
                                    fPtr = &f;
                                    break;
                                }
                            }
                        } else if (i < sd->fields.size()) {
                            fPtr = &sd->fields[i];
                        }
                        if (fPtr != nullptr && gv->initValues[i] != nullptr) {
                            if (!coerceAggregateElem(gv->initValues[i], fPtr->type)) {
                                coerceOk = false;
                                break;
                            }
                        }
                    }
                }
            }
            activeNamespaces_ = savedNs;
            if (!coerceOk) {
                return false;
            }
        }
        FunctionDecl* gvCtor = nullptr;
        if (!gv->type.isArray() && gv->type.base == BaseTypeKind::Struct && !gv->type.isPointer() && !gv->type.isReference) {
            const std::string ctorKey = gv->type.structName + "::__ctor";
            if (overloads_.contains(ctorKey)) {
                std::vector<Type> ctorArgs;
                if (gv->initializer != nullptr) {
                    Type et = gv->initializer->richType;
                    if (!gv->initializer->isLValue) {
                        et.isRvalueRef = true;
                    }
                    ctorArgs.push_back(std::move(et));
                } else {
                    for (const Expr* elem : gv->initValues) {
                        Type et = elem->richType;
                        if (!elem->isLValue) {
                            et.isRvalueRef = true;
                        }
                        ctorArgs.push_back(std::move(et));
                    }
                }
                const bool isEmptyDefaultInit = (gv->initializer == nullptr && gv->initValues.empty());
                const size_t ctorSnap = diagnostics_.snapshot();
                bool ambig = false;
                const FunctionSignature* ctorSig = resolveOverload(ctorKey, ctorArgs, false, gv->location, ambig);
                if (isEmptyDefaultInit && (ctorSig == nullptr || ambig)) {
                    diagnostics_.restore(ctorSnap);
                } else if (ctorSig != nullptr) {
                    gvCtor = ctorSig->decl;
                    gv->resolvedCtorDecl = gvCtor;
                }
            }
        }
        auto serializeAPValueToBytes = [&](auto&& self, const Type& t, const APValue& val, std::vector<uint8_t>& buf, uint64_t baseOffset) -> bool {
            if (val.kind == APValueKind::Uninitialized) {
                return true;
            }
            if (val.kind == APValueKind::Int) {
                const uint64_t sz = t.scalarSizeBytes();
                if (sz == 0 || baseOffset + sz > buf.size()) {
                    return false;
                }
                const uint64_t bits = static_cast<uint64_t>(val.intVal);
                for (uint64_t bi = 0; bi < sz; ++bi) {
                    buf[static_cast<size_t>(baseOffset + bi)] = static_cast<uint8_t>((bits >> (bi * 8u)) & 0xFFu);
                }
                return true;
            }
            if (val.kind == APValueKind::Float) {
                if (t.base == BaseTypeKind::Float32) {
                    if (baseOffset + 4u > buf.size()) {
                        return false;
                    }
                    const float fv = static_cast<float>(val.floatVal);
                    std::memcpy(buf.data() + baseOffset, &fv, 4u);
                    return true;
                }
                if (baseOffset + 8u > buf.size()) {
                    return false;
                }
                std::memcpy(buf.data() + baseOffset, &val.floatVal, 8u);
                return true;
            }
            if (val.kind == APValueKind::Pointer) {
                if (val.objectId == 0 && !val.isFunctionPtr && val.fnTarget == nullptr) {
                    return baseOffset + 8u <= buf.size();
                }
                return false;
            }
            if (val.kind == APValueKind::Array) {
                Type elemT = t;
                elemT.arrayLength = 0;
                uint64_t elemSz = elemT.scalarSizeBytes();
                if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                    const auto esit = structs_.find(elemT.structName);
                    if (esit == structs_.end() || esit->second == nullptr) {
                        return false;
                    }
                    elemSz = esit->second->sizeBytes;
                }
                for (size_t i = 0; i < val.elements.size(); ++i) {
                    if (!self(self, elemT, val.elements[i], buf, baseOffset + static_cast<uint64_t>(i) * elemSz)) {
                        return false;
                    }
                }
                return true;
            }
            if (val.kind == APValueKind::Struct) {
                const auto sit = structs_.find(t.structName);
                if (sit == structs_.end() || sit->second == nullptr) {
                    return false;
                }
                const StructDecl* sd = sit->second;
                if (sd->isPolymorphic || !sd->bases.empty()) {
                    return false;
                }
                for (const StructField& f : sd->fields) {
                    const auto fit = val.fields.find(f.name);
                    if (fit != val.fields.end()) {
                        if (!self(self, f.type, fit->second, buf, baseOffset + f.offsetBytes)) {
                            return false;
                        }
                    }
                }
                return true;
            }
            return false;
        };
        const StructDecl* gvSd = nullptr;
        if (!gv->type.isReference && gv->type.base == BaseTypeKind::Struct && !gv->type.isPointer()) {
            const auto sit = structs_.find(gv->type.structName);
            if (sit != structs_.end() && sit->second != nullptr) {
                gvSd = sit->second;
            }
        }
        const uint64_t gvTotalSz = gv->type.isReference ? 8u : typeSizeAndAlign(gv->type).first;
        if (gv->isConstexpr || (gv->isConstinit && !gv->isExtern)) {
            const auto savedNs = activeNamespaces_;
            activeNamespaces_ = gvNamespaces;
            APValue initAP;
            const bool initOk = evalConstVarInit(
                gv->type,
                gv->initializer,
                gv->initValues,
                gvCtor,
                initAP,
                gv->isConstinit && !gv->isConstexpr);
            activeNamespaces_ = savedNs;
            if (!initOk) {
                diagnostics_.emitError(DiagnosticId::ConstEvalRequired, gv->location, gv->qualifiedName);
                hasGlobalConstError = true;
                continue;
            }
            if (gv->isConstexpr || (gv->type.isConst && (gv->type.isIntegral() || gv->type.base == BaseTypeKind::Enum))) {
                // [ISO/IEC 14882:2024 §7.7 / §9.2.7] Mutable constinit variables are not constant expressions.
                constValues_[gv->qualifiedName] = initAP;
                int64_t iv = 0;
                if (initAP.toInt64(iv)) {
                    constants_[gv->qualifiedName] = iv;
                }
            }
            if (!gv->type.isReference && gvTotalSz > 0 && gvTotalSz <= 65536u) {
                std::vector<uint8_t> bytes(static_cast<size_t>(gvTotalSz), 0u);
                if (serializeAPValueToBytes(serializeAPValueToBytes, gv->type, initAP, bytes, 0u)) {
                    gv->constInitBytes = std::move(bytes);
                    gv->hasConstInitBytes = true;
                }
            }
        } else {
            // [ISO/IEC 14882:2024 §6.9.3.2] Attempt static constant initialization for non-constexpr globals.
            std::unordered_set<std::string> visitedDefaultInit;
            auto hasDefaultMemberInit = [&](auto&& self, const StructDecl* sd) -> bool {
                if (sd == nullptr || !visitedDefaultInit.insert(sd->qualifiedName).second) {
                    return false;
                }
                for (const StructField& f : sd->fields) {
                    if (f.defaultInit != nullptr) {
                        return true;
                    }
                    if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer() && !f.type.isReference) {
                        if (const auto nsit = structs_.find(f.type.structName);
                            nsit != structs_.end() && self(self, nsit->second)) {
                            return true;
                        }
                    }
                }
                return false;
            };
            if (!gv->isExtern && !gv->type.isReference && gvTotalSz > 0 && gvTotalSz <= 65536u
                && (gv->initializer != nullptr || !gv->initValues.empty() || gvCtor != nullptr
                    || (gvSd != nullptr && hasDefaultMemberInit(hasDefaultMemberInit, gvSd)))
                && (gvSd == nullptr || !gvSd->hasDestructor)
                && (gvCtor == nullptr || gvCtor->isConstexpr || gvCtor->isConsteval || gvCtor->isDefaulted)) {
                const size_t snap = diagnostics_.snapshot();
                const auto savedNs = activeNamespaces_;
                activeNamespaces_ = gvNamespaces;
                APValue initAP;
                const bool initOk = evalConstVarInit(gv->type, gv->initializer, gv->initValues, gvCtor, initAP);
                activeNamespaces_ = savedNs;
                diagnostics_.restore(snap);
                if (initOk) {
                    std::vector<uint8_t> bytes(static_cast<size_t>(gvTotalSz), 0u);
                    if (serializeAPValueToBytes(serializeAPValueToBytes, gv->type, initAP, bytes, 0u)) {
                        gv->constInitBytes = std::move(bytes);
                        gv->hasConstInitBytes = true;
                    }
                }
            }
            if (gv->initializer != nullptr && gv->type.isConst && (gv->type.isIntegral() || gv->type.base == BaseTypeKind::Enum)) {
                int64_t val = 0;
                if (evalConstExpr(gv->initializer, val)) {
                    constants_[gv->qualifiedName] = val;
                }
            }
        }
    }
    buildScopeGraph();

    // 6b. Check partial specialization identity rules and two-phase non-dependent names.
    for (TemplateDecl* tmpl : tu->templates) {
        if (tmpl->isPartialSpecialization && tmpl->templatedStruct != nullptr
            && tmpl->specializationArgs.size() == tmpl->params.size()) {
            const TemplateDecl* primary = nullptr;
            for (const TemplateDecl* cand : templates_) {
                if (cand != tmpl && !cand->isPartialSpecialization && !cand->isExplicitSpecialization
                    && cand->templatedStruct != nullptr
                    && (cand->qualifiedName == tmpl->qualifiedName || cand->name == tmpl->name)) {
                    primary = cand;
                    break;
                }
            }
            if (primary != nullptr && primary->params.size() == tmpl->params.size()) {
                bool identicalToPrimary = true;
                for (size_t i = 0; i < tmpl->params.size(); ++i) {
                    const Type& arg = tmpl->specializationArgs[i];
                    if (primary->params[i].isTypeParam != tmpl->params[i].isTypeParam
                        || primary->params[i].isParameterPack != tmpl->params[i].isParameterPack
                        || arg.pointerDepth != 0 || arg.isReference || arg.isConst || arg.isVolatile
                        || arg.isPointeeConst || arg.isPointeeVolatile || arg.arrayLength != 0
                        || arg.isUnboundedArray
                        || !arg.templateArgs.empty() || arg.structName != tmpl->params[i].name
                        || arg.isPackExpansion != tmpl->params[i].isParameterPack) {
                        identicalToPrimary = false;
                        break;
                    }
                }
                if (identicalToPrimary) {
                    bool rejectIdentical = (tmpl->requiresClause == nullptr);
                    if (!rejectIdentical && primary->requiresClause != nullptr) {
                        std::unordered_map<std::string, Type> renameMap;
                        for (size_t i = 0; i < tmpl->params.size(); ++i) {
                            if (!primary->params[i].name.empty() && primary->params[i].name != tmpl->params[i].name) {
                                Type tp;
                                tp.base = BaseTypeKind::TemplateParam;
                                tp.structName = tmpl->params[i].name;
                                renameMap[primary->params[i].name] = std::move(tp);
                            }
                        }
                        const Expr* alignedPrimaryReq = renameMap.empty()
                            ? primary->requiresClause
                            : sema_template_detail::cloneExpr(primary->requiresClause, renameMap, { }, tu_);
                        if (!subsumesConstraint(tmpl->requiresClause, alignedPrimaryReq)) {
                            rejectIdentical = true;
                        }
                    }
                    if (rejectIdentical) {
                        // [ISO/IEC 14882:2024 §13.7.6.1] Reject partial specialization not more constrained than primary template.
                        diagnostics_.emitError(DiagnosticId::TypeMismatch, tmpl->location, tmpl->qualifiedName);
                        return false;
                    }
                }
            }
        }
        if (!checkTemplateDefinitionPhase1(tmpl)) {
            return false;
        }
    }

    // 7. Evaluate conditional noexcept(expr) in complete-class context and static_assert declarations.
    auto evalDeferredNoexcept = [&](FunctionDecl* fn) {
        if (fn == nullptr || fn->noexceptExpr == nullptr) {
            return;
        }
        const auto savedNs = activeNamespaces_;
        const std::string savedStruct = activeStruct_;
        activeNamespaces_ = fn->scopeNamespaces;
        activeStruct_ = fn->ownerStruct;
        const size_t savedDiags = diagnostics_.snapshot();
        int64_t val = 0;
        if (analyzeExpr(fn->noexceptExpr) && evalConstExpr(fn->noexceptExpr, val)) {
            fn->isNoexcept = (val != 0);
        }
        diagnostics_.restore(savedDiags);
        fn->noexceptExpr = nullptr;
        activeNamespaces_ = savedNs;
        activeStruct_ = savedStruct;
    };
    for (StructDecl* sd : tu->structs) {
        if (sd == nullptr || sd->isTemplateInstantiation || isDependentTemplateNestedStruct(sd)) {
            continue;
        }
        for (FunctionDecl* m : sd->methods) {
            evalDeferredNoexcept(m);
        }
        for (FunctionDecl* f : sd->friendFunctions) {
            evalDeferredNoexcept(f);
        }
    }
    for (FunctionDecl* fn : tu->functions) {
        evalDeferredNoexcept(fn);
    }

    for (StructDecl* sd : tu->structs) {
        if (sd == nullptr || sd->isTemplateInstantiation) {
            continue;
        }
        const std::string savedStruct = activeStruct_;
        activeStruct_ = sd->qualifiedName;
        for (StaticAssertDecl* sa : sd->staticAsserts) {
            if (sa == nullptr || !analyzeExpr(sa->condition)) {
                activeStruct_ = savedStruct;
                return false;
            }
            int64_t condVal = 0;
            if (!evalConstExpr(sa->condition, condVal) || condVal == 0) {
                diagnostics_.emitError(DiagnosticId::StaticAssertFailed, sa->location, sa->message);
                activeStruct_ = savedStruct;
                return false;
            }
        }
        activeStruct_ = savedStruct;
    }
    for (StaticAssertDecl* sa : tu->staticAsserts) {
        const auto savedNs = activeNamespaces_;
        activeNamespaces_ = sa->scopeNamespaces;
        if (!analyzeExpr(sa->condition)) {
            activeNamespaces_ = savedNs;
            return false;
        }
        int64_t condVal = 0;
        if (!evalConstExpr(sa->condition, condVal) || condVal == 0) {
            diagnostics_.emitError(DiagnosticId::StaticAssertFailed, sa->location, sa->message);
            activeNamespaces_ = savedNs;
            return false;
        }
        activeNamespaces_ = savedNs;
    }

    // 8. Analyze function bodies and struct methods to a fixed point so templates instantiated
    // by struct methods or free functions both receive complete semantic analysis.
    // Analyze in-class default member initializers for complete structs before function bodies.
    for (StructDecl* sd : tu->structs) {
        if (sd == nullptr || sd->isForwardDecl || isDependentTemplateNestedStruct(sd)) {
            continue;
        }
        for (StructField& f : sd->fields) {
            if (f.defaultInit != nullptr && !analyzedDefaultInits.contains(f.defaultInit)) {
                const auto savedNs = activeNamespaces_;
                const std::string savedStruct = activeStruct_;
                activeNamespaces_ = extractEnclosingNs(sd->qualifiedName);
                activeStruct_ = sd->qualifiedName;
                analyzeExpr(f.defaultInit);
                if (auto* il = dynamic_cast<InitListExpr*>(f.defaultInit); il != nullptr && il->typeName.empty()) {
                    il->richType = f.type;
                    il->inferredType = f.type.toTypeKind();
                }
                if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer() && !f.type.isReference) {
                    coerceAggregateElem(f.defaultInit, f.type);
                }
                activeNamespaces_ = savedNs;
                activeStruct_ = savedStruct;
            }
        }
    }

    // [ISO/IEC 14882:2024 §13.9.3] Process explicit template instantiation definitions.
    for (ExplicitInstantiationDecl* ei : tu->explicitInstantiations) {
        if (ei == nullptr || ei->isExtern) {
            continue;
        }
        if (ei->isStruct) {
            const std::string instName = instantiateStructTemplate(ei->name, ei->templateArgs, ei->scopeNamespaces);
            if (instName.empty()) {
                diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, ei->location, ei->name);
                return false;
            }
            if (const auto sit = structs_.find(instName); sit != structs_.end() && sit->second != nullptr) {
                for (FunctionDecl* m : sit->second->methods) {
                    if (m != nullptr && !m->isDeclarationOnly && m->body != nullptr) {
                        m->isExplicitInstantiation = true;
                    }
                }
            }
        } else {
            const std::string instName = instantiateFunctionTemplate(
                ei->name, ei->templateArgs, ei->scopeNamespaces, ei->funcParamTypes.size());
            if (instName.empty()) {
                diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, ei->location, ei->name);
                return false;
            }
            if (const auto fit = functions_.find(instName); fit != functions_.end() && fit->second.decl != nullptr) {
                fit->second.decl->isExplicitInstantiation = true;
            }
        }
    }

    // [ISO/IEC 14882:2024 §13.9.2/2] Lazily analyze class template member functions only when ODR-used.
    std::unordered_set<FunctionDecl*> speculativeOdrUsed;
    bool collectingSpeculative = false;
    auto markFnOdrUsed = [&](FunctionDecl* fn) {
        if (fn != nullptr) {
            if (collectingSpeculative) {
                speculativeOdrUsed.insert(fn);
            } else {
                fn->isOdrUsed = true;
            }
        }
    };
    auto markSymbolOdrUsed = [&](const std::string& sym) {
        if (sym.empty()) {
            return;
        }
        if (const auto oit = overloads_.find(sym); oit != overloads_.end()) {
            for (const FunctionSignature& sig : oit->second) {
                markFnOdrUsed(sig.decl);
            }
        }
        if (const auto fit = functions_.find(sym); fit != functions_.end()) {
            markFnOdrUsed(fit->second.decl);
        }
    };
    std::function<void(const Expr*)> collectExprOdrUsed;
    std::function<void(const Stmt*)> collectStmtOdrUsed;
    std::unordered_set<std::string> visitedDefaultCtorStructs;
    std::function<void(const Type&)> markDefaultCtorAndDtor;
    markDefaultCtorAndDtor = [&](const Type& t) {
        if (t.base != BaseTypeKind::Struct || t.isPointer() || t.isReference || t.structName.empty()) {
            return;
        }
        if (!visitedDefaultCtorStructs.insert(t.structName).second) {
            return;
        }
        const auto sit = structs_.find(t.structName);
        if (sit == structs_.end() || sit->second == nullptr) {
            return;
        }
        const StructDecl* sd = sit->second;
        markFnOdrUsed(sd->destructor);
        for (FunctionDecl* m : sd->methods) {
            if (m != nullptr && m->isConstructor) {
                bool canZeroArg = true;
                for (const ParamDecl& p : m->params) {
                    if (p.defaultValue == nullptr) {
                        canZeroArg = false;
                        break;
                    }
                }
                if (canZeroArg) {
                    markFnOdrUsed(m);
                }
            }
        }
        // [ISO/IEC 14882:2024 §13.9.2] Default-constructing a class ODR-uses default member initializers,
        // member default constructors, and base class default constructors.
        for (const StructField& f : sd->fields) {
            collectExprOdrUsed(f.defaultInit);
            markDefaultCtorAndDtor(f.type);
        }
        if (!sd->baseStructName.empty()) {
            Type baseT;
            baseT.base = BaseTypeKind::Struct;
            baseT.structName = sd->baseStructName;
            markDefaultCtorAndDtor(baseT);
        }
        for (const BaseClassSpec& bs : sd->bases) {
            if (!bs.baseName.empty()) {
                Type baseT;
                baseT.base = BaseTypeKind::Struct;
                baseT.structName = bs.baseName;
                markDefaultCtorAndDtor(baseT);
            }
        }
    };
    collectExprOdrUsed = [&](const Expr* expr) {
        if (expr == nullptr) {
            return;
        }
        if (const auto* d = dynamic_cast<const DeclRefExpr*>(expr)) {
            markFnOdrUsed(d->resolvedFuncDecl);
        } else if (const auto* q = dynamic_cast<const QualifiedRefExpr*>(expr)) {
            markFnOdrUsed(q->resolvedFuncDecl);
        } else if (const auto* u = dynamic_cast<const UnaryExpr*>(expr)) {
            markFnOdrUsed(u->resolvedDecl);
            collectExprOdrUsed(u->operand);
        } else if (const auto* id = dynamic_cast<const IncDecExpr*>(expr)) {
            markFnOdrUsed(id->resolvedDecl);
            collectExprOdrUsed(id->operand);
        } else if (const auto* b = dynamic_cast<const BinaryExpr*>(expr)) {
            markFnOdrUsed(b->resolvedDecl);
            markFnOdrUsed(b->synthesizedRelDecl);
            collectExprOdrUsed(b->lhs);
            collectExprOdrUsed(b->rhs);
        } else if (const auto* t = dynamic_cast<const TernaryExpr*>(expr)) {
            collectExprOdrUsed(t->condition);
            collectExprOdrUsed(t->thenExpr);
            collectExprOdrUsed(t->elseExpr);
        } else if (const auto* c = dynamic_cast<const CastExpr*>(expr)) {
            collectExprOdrUsed(c->expr);
        } else if (const auto* m = dynamic_cast<const MemberExpr*>(expr)) {
            markFnOdrUsed(m->resolvedDecl);
            collectExprOdrUsed(m->base);
        } else if (const auto* sub = dynamic_cast<const SubscriptExpr*>(expr)) {
            markFnOdrUsed(sub->resolvedDecl);
            collectExprOdrUsed(sub->base);
            collectExprOdrUsed(sub->index);
            for (const Expr* idx : sub->indices) {
                collectExprOdrUsed(idx);
            }
        } else if (const auto* ad = dynamic_cast<const AutoDecayExpr*>(expr)) {
            collectExprOdrUsed(ad->operand);
        } else if (const auto* il = dynamic_cast<const InitListExpr*>(expr)) {
            for (const Expr* el : il->elements) {
                collectExprOdrUsed(el);
            }
        } else if (const auto* call = dynamic_cast<const CallExpr*>(expr)) {
            markFnOdrUsed(call->resolvedDecl);
            collectExprOdrUsed(call->calleeExpr);
            for (const Expr* a : call->args) {
                collectExprOdrUsed(a);
            }
        } else if (const auto* cy = dynamic_cast<const CoYieldExpr*>(expr)) {
            collectExprOdrUsed(cy->value);
        } else if (const auto* ca = dynamic_cast<const CoAwaitExpr*>(expr)) {
            markFnOdrUsed(ca->awaitTransformDecl);
            collectExprOdrUsed(ca->operand);
        } else if (const auto* dc = dynamic_cast<const DynamicCastExpr*>(expr)) {
            collectExprOdrUsed(dc->expr);
        } else if (const auto* th = dynamic_cast<const ThrowExpr*>(expr)) {
            collectExprOdrUsed(th->value);
        } else if (const auto* nw = dynamic_cast<const NewExpr*>(expr)) {
            markFnOdrUsed(nw->resolvedCtorDecl);
            collectExprOdrUsed(nw->placementAddr);
            collectExprOdrUsed(nw->arrayCount);
            for (const Expr* a : nw->args) {
                collectExprOdrUsed(a);
            }
        } else if (const auto* del = dynamic_cast<const DeleteExpr*>(expr)) {
            collectExprOdrUsed(del->operand);
        }
    };
    collectStmtOdrUsed = [&](const Stmt* stmt) {
        if (stmt == nullptr) {
            return;
        }
        if (const auto* vd = dynamic_cast<const VarDeclStmt*>(stmt)) {
            markFnOdrUsed(vd->resolvedDecl);
            if (vd->resolvedDecl == nullptr) {
                markDefaultCtorAndDtor(vd->richType);
            }
            collectExprOdrUsed(vd->initializer);
            for (const Expr* iv : vd->initValues) {
                collectExprOdrUsed(iv);
            }
        } else if (const auto* ret = dynamic_cast<const ReturnStmt*>(stmt)) {
            collectExprOdrUsed(ret->value);
        } else if (const auto* coret = dynamic_cast<const CoReturnStmt*>(stmt)) {
            collectExprOdrUsed(coret->value);
        } else if (const auto* es = dynamic_cast<const ExprStmt*>(stmt)) {
            collectExprOdrUsed(es->expr);
        } else if (const auto* ifs = dynamic_cast<const IfStmt*>(stmt)) {
            collectStmtOdrUsed(ifs->init);
            collectExprOdrUsed(ifs->condition);
            collectStmtOdrUsed(ifs->thenBranch);
            collectStmtOdrUsed(ifs->elseBranch);
        } else if (const auto* ws = dynamic_cast<const WhileStmt*>(stmt)) {
            collectExprOdrUsed(ws->condition);
            collectStmtOdrUsed(ws->body);
        } else if (const auto* fs = dynamic_cast<const ForStmt*>(stmt)) {
            collectStmtOdrUsed(fs->init);
            collectExprOdrUsed(fs->condition);
            collectExprOdrUsed(fs->increment);
            collectStmtOdrUsed(fs->body);
        } else if (const auto* dw = dynamic_cast<const DoWhileStmt*>(stmt)) {
            collectStmtOdrUsed(dw->body);
            collectExprOdrUsed(dw->condition);
        } else if (const auto* sw = dynamic_cast<const SwitchStmt*>(stmt)) {
            collectStmtOdrUsed(sw->init);
            collectExprOdrUsed(sw->condition);
            for (const Stmt* ls : sw->leadingStmts) {
                collectStmtOdrUsed(ls);
            }
            for (const SwitchCase& sc : sw->cases) {
                for (const Stmt* cs : sc.body) {
                    collectStmtOdrUsed(cs);
                }
            }
        } else if (const auto* lb = dynamic_cast<const LabelStmt*>(stmt)) {
            collectStmtOdrUsed(lb->stmt);
        } else if (const auto* rf = dynamic_cast<const RangeForStmt*>(stmt)) {
            collectStmtOdrUsed(rf->init);
            collectExprOdrUsed(rf->rangeExpr);
            markSymbolOdrUsed(rf->beginCallee);
            markSymbolOdrUsed(rf->endCallee);
            markSymbolOdrUsed(rf->dataCallee);
            markSymbolOdrUsed(rf->sizeCallee);
            markSymbolOdrUsed(rf->iterDerefCallee);
            markSymbolOdrUsed(rf->iterIncCallee);
            markFnOdrUsed(rf->iterIncDecl);
            markSymbolOdrUsed(rf->iterNeCallee);
            markFnOdrUsed(rf->elemConvDecl);
            collectStmtOdrUsed(rf->body);
        } else if (const auto* sb = dynamic_cast<const StructuredBindingStmt*>(stmt)) {
            collectExprOdrUsed(sb->initializer);
        } else if (const auto* cs = dynamic_cast<const CompoundStmt*>(stmt)) {
            for (const Stmt* child : cs->statements) {
                collectStmtOdrUsed(child);
            }
        } else if (const auto* ic = dynamic_cast<const IfConstevalStmt*>(stmt)) {
            collectStmtOdrUsed(ic->constevalBranch);
            collectStmtOdrUsed(ic->runtimeBranch);
        } else if (const auto* ts = dynamic_cast<const TryStmt*>(stmt)) {
            collectStmtOdrUsed(ts->tryBody);
            for (const CatchClause& cc : ts->catches) {
                collectStmtOdrUsed(cc.body);
            }
        }
    };
    auto collectFunctionOdrUsed = [&](const FunctionDecl* fn) {
        if (fn == nullptr) {
            return;
        }
        markFnOdrUsed(fn->delegatingTargetDecl);
        if (fn->isConstructor && !fn->ownerStruct.empty()) {
            if (const auto osit = structs_.find(fn->ownerStruct);
                osit != structs_.end() && osit->second != nullptr) {
                const StructDecl* ownerSd = osit->second;
                for (const StructField& f : ownerSd->fields) {
                    collectExprOdrUsed(f.defaultInit);
                    markDefaultCtorAndDtor(f.type);
                }
                if (!ownerSd->baseStructName.empty()) {
                    Type baseT;
                    baseT.base = BaseTypeKind::Struct;
                    baseT.structName = ownerSd->baseStructName;
                    markDefaultCtorAndDtor(baseT);
                }
                for (const BaseClassSpec& bs : ownerSd->bases) {
                    if (!bs.baseName.empty()) {
                        Type baseT;
                        baseT.base = BaseTypeKind::Struct;
                        baseT.structName = bs.baseName;
                        markDefaultCtorAndDtor(baseT);
                    }
                }
            }
        }
        for (const MemberInit& mi : fn->memberInits) {
            collectExprOdrUsed(mi.value);
            for (const Expr* a : mi.args) {
                collectExprOdrUsed(a);
            }
        }
        collectStmtOdrUsed(fn->body);
        for (const CatchClause& cc : fn->functionTryCatches) {
            collectStmtOdrUsed(cc.body);
        }
    };

    for (const GlobalVarDecl* gv : tu->globals) {
        if (gv == nullptr) {
            continue;
        }
        markFnOdrUsed(gv->resolvedCtorDecl);
        if (gv->resolvedCtorDecl == nullptr) {
            markDefaultCtorAndDtor(gv->type);
        }
        collectExprOdrUsed(gv->initializer);
        for (const Expr* iv : gv->initValues) {
            collectExprOdrUsed(iv);
        }
    }
    for (const StructDecl* sd : tu->structs) {
        if (sd == nullptr || sd->isTemplateInstantiation || isDependentTemplateNestedStruct(sd)) {
            continue;
        }
        for (const StructField& f : sd->fields) {
            collectExprOdrUsed(f.defaultInit);
        }
    }

    std::unordered_set<const FunctionDecl*> collectedOdrFuncs;
    auto collectNewAnalyzedOdrUses = [&]() {
        for (const FunctionDecl* fn : analyzedFunctions_) {
            if (fn != nullptr && collectedOdrFuncs.insert(fn).second) {
                collectFunctionOdrUsed(fn);
            }
        }
    };

    std::unordered_set<FunctionDecl*> skippedUnusableCtors;
    std::unordered_set<FunctionDecl*> speculativeFunctions;
    bool progressed = true;
    while (progressed) {
        progressed = false;
        for (size_t i = 0; i < tu->functions.size(); ++i) {
            FunctionDecl* fn = tu->functions[i];
            if (fn == nullptr || fn->isDeclarationOnly || fn->isAnalyzed) {
                continue;
            }
            if (speculativeFunctions.contains(fn) && !fn->isOdrUsed) {
                continue;
            }
            if (!analyzeFunction(fn)) {
                return false;
            }
            progressed = true;
        }
        collectNewAnalyzedOdrUses();
        for (size_t sIdx = 0; sIdx < tu->structs.size(); ++sIdx) {
            StructDecl* sd = tu->structs[sIdx];
            if (isDependentTemplateNestedStruct(sd)) {
                continue;
            }
            for (size_t mIdx = 0; mIdx < sd->methods.size(); ++mIdx) {
                FunctionDecl* method = sd->methods[mIdx];
                if (method == nullptr || method->isDeclarationOnly || method->isAnalyzed) {
                    continue;
                }
                if (sd->isTemplateInstantiation && !method->isExplicitInstantiation
                    && !method->isVirtual && !method->isPureVirtual && !method->isOverride
                    && !method->isDestructor && !method->isOdrUsed) {
                    continue;
                }
                if (!analyzeFunction(method)) {
                    return false;
                }
                progressed = true;
                collectNewAnalyzedOdrUses();
            }
            for (size_t fIdx = 0; fIdx < sd->friendFunctions.size(); ++fIdx) {
                FunctionDecl* friendFn = sd->friendFunctions[fIdx];
                if (friendFn == nullptr || friendFn->isDeclarationOnly || friendFn->isAnalyzed) {
                    continue;
                }
                if (!analyzeFunction(friendFn)) {
                    return false;
                }
                progressed = true;
                collectNewAnalyzedOdrUses();
            }
        }
        // [ISO/IEC 14882:2024 §13.9.2] Speculatively analyze uncalled special members and their callees without promoting hard ODR errors.
        if (!progressed) {
            const size_t structSnapshot = tu->structs.size();
            for (size_t sIdx = 0; sIdx < structSnapshot; ++sIdx) {
                StructDecl* sd = tu->structs[sIdx];
                if (sd == nullptr || !sd->isTemplateInstantiation) {
                    continue;
                }
                for (size_t mIdx = 0; mIdx < sd->methods.size(); ++mIdx) {
                    FunctionDecl* method = sd->methods[mIdx];
                    if (method == nullptr
                        || (!method->isConstructor && !method->isDestructor && method->name != "operator=" && !speculativeOdrUsed.contains(method))
                        || method->isDeleted || method->isDeclarationOnly || method->body == nullptr
                        || method->isAnalyzed || skippedUnusableCtors.contains(method)) {
                        continue;
                    }
                    const size_t snap = diagnostics_.snapshot();
                    const size_t fnCountBefore = tu->functions.size();
                    const bool ok = analyzeFunction(method);
                    for (size_t ni = fnCountBefore; ni < tu->functions.size(); ++ni) {
                        speculativeFunctions.insert(tu->functions[ni]);
                    }
                    if (!ok || diagnostics_.snapshot() != snap) {
                        diagnostics_.restore(snap);
                        analyzedFunctions_.erase(method);
                        method->isAnalyzed = false;
                        skippedUnusableCtors.insert(method);
                    } else {
                        progressed = true;
                        collectingSpeculative = true;
                        collectNewAnalyzedOdrUses();
                        collectingSpeculative = false;
                    }
                }
            }
            // [ISO/IEC 14882:2024 §13.9.2] Iterate tu->functions in deterministic insertion order.
            const size_t specFnSnapshot = tu->functions.size();
            for (size_t fi = 0; fi < specFnSnapshot; ++fi) {
                FunctionDecl* specFn = tu->functions[fi];
                if (specFn == nullptr || !speculativeFunctions.contains(specFn)
                    || specFn->isDeleted || specFn->isDeclarationOnly
                    || specFn->body == nullptr || specFn->isAnalyzed || skippedUnusableCtors.contains(specFn)) {
                    continue;
                }
                const size_t snap = diagnostics_.snapshot();
                const size_t fnCountBefore = tu->functions.size();
                const bool ok = analyzeFunction(specFn);
                for (size_t ni = fnCountBefore; ni < tu->functions.size(); ++ni) {
                    speculativeFunctions.insert(tu->functions[ni]);
                }
                if (!ok || diagnostics_.snapshot() != snap) {
                    diagnostics_.restore(snap);
                    analyzedFunctions_.erase(specFn);
                    specFn->isAnalyzed = false;
                    skippedUnusableCtors.insert(specFn);
                } else {
                    progressed = true;
                    collectingSpeculative = true;
                    collectNewAnalyzedOdrUses();
                    collectingSpeculative = false;
                }
            }
        }
    }

    return !hasGlobalConstError && !diagnostics_.hasErrors();
}

Type Sema::resolveType(Type type, const std::vector<std::string>& scopeNamespaces)
{
    if (type.decltypeExpr != nullptr) {
        // [ISO/IEC 14882:2024 §9.2.9.5] Evaluate decltype(expr) in an unevaluated context.
        static thread_local uint32_t s_decltypeDepth = 0u;
        if (s_decltypeDepth < 16u) {
            struct DecltypeGuard {
                uint32_t& depth;
                bool& uneval;
                bool savedUneval;
                std::vector<std::string>& activeNs;
                std::vector<std::string> savedNs;
                DecltypeGuard(uint32_t& d, bool& u, std::vector<std::string>& ns, const std::vector<std::string>& newNs)
                    : depth(d)
                    , uneval(u)
                    , savedUneval(u)
                    , activeNs(ns)
                    , savedNs(ns)
                {
                    ++depth;
                    uneval = true;
                    if (!newNs.empty()) {
                        activeNs = newNs;
                    }
                }
                ~DecltypeGuard()
                {
                    --depth;
                    uneval = savedUneval;
                    activeNs = std::move(savedNs);
                }
            } guard(s_decltypeDepth, inUnevaluatedContext_, activeNamespaces_, scopeNamespaces);
            const size_t savedDiags = diagnostics_.snapshot();
            const bool ok = analyzeExpr(type.decltypeExpr) && (diagnostics_.snapshot() == savedDiags);
            if (ok) {
                Type dt = type.decltypeExpr->richType;
                const bool isIdExpr = dynamic_cast<const DeclRefExpr*>(type.decltypeExpr) != nullptr
                    || dynamic_cast<const QualifiedRefExpr*>(type.decltypeExpr) != nullptr
                    || dynamic_cast<const MemberExpr*>(type.decltypeExpr) != nullptr;
                if (!isIdExpr || type.isDecltypeParenthesized) {
                    if (!dt.isReference && type.decltypeExpr->isLValue) {
                        dt.isReference = true;
                        dt.isRvalueRef = false;
                        if (dt.isConst && !dt.isPointer()) {
                            dt.isPointeeConst = true;
                            dt.isConst = false;
                        }
                    }
                } else if (const auto* dref = dynamic_cast<const DeclRefExpr*>(type.decltypeExpr);
                    dref != nullptr && !dt.isReference && !dt.isPointer() && nttpValues_.contains(dref->name)) {
                    // [ISO/IEC 14882:2024 §9.2.9.5] decltype(id-expr) of a class NTTP yields the declared non-const type.
                    dt.isConst = false;
                }
                if (type.pointerDepth > 0) {
                    dt.pointerDepth = static_cast<uint8_t>(dt.pointerDepth + type.pointerDepth);
                    dt.isReference = false;
                    dt.isRvalueRef = false;
                }
                if (type.isReference) {
                    if (dt.isReference) {
                        // [ISO/IEC 14882:2024 §9.3.4.3/6] Reference collapsing.
                        dt.isRvalueRef = dt.isRvalueRef && type.isRvalueRef;
                    } else {
                        dt.isReference = true;
                        dt.isRvalueRef = type.isRvalueRef;
                    }
                }
                if (!dt.isReference) {
                    dt.isConst = dt.isConst || type.isConst;
                    dt.isVolatile = dt.isVolatile || type.isVolatile;
                }
                if (dt.isReference || dt.isPointer()) {
                    dt.isPointeeConst = dt.isPointeeConst || type.isPointeeConst;
                    dt.isPointeeVolatile = dt.isPointeeVolatile || type.isPointeeVolatile;
                }
                dt.decltypeExpr = nullptr;
                dt.isDecltypeParenthesized = false;
                dt.canonicalType = QualType { };
                return resolveType(dt, scopeNamespaces);
            }
            diagnostics_.restore(savedDiags);
            Type failT { };
            failT.base = BaseTypeKind::Struct;
            failT.structName = "__dependent_failure::decltype";
            return failT;
        }
    }
    if (type.nonTypeExpr != nullptr) {
        std::function<std::string(const APValue&)> formatNttpKey = [&](const APValue& ap) -> std::string {
            if (ap.kind == APValueKind::Int) {
                return std::to_string(ap.intVal);
            }
            if (ap.kind == APValueKind::Float) {
                return "__nttp_f:" + std::to_string(std::bit_cast<uint64_t>(ap.floatVal)) + (ap.isFloat32 ? "f" : "d");
            }
            if (ap.kind == APValueKind::Struct) {
                std::string k = "__nttp_s:" + ap.valueType.structName + "{";
                std::vector<std::string> fNames;
                fNames.reserve(ap.fields.size());
                for (const auto& [fname, fval] : ap.fields) {
                    (void)fval;
                    fNames.push_back(fname);
                }
                std::sort(fNames.begin(), fNames.end());
                bool first = true;
                for (const std::string& fname : fNames) {
                    if (!first) {
                        k.push_back(',');
                    }
                    first = false;
                    k.append(fname);
                    k.push_back('=');
                    k.append(formatNttpKey(ap.fields.at(fname)));
                }
                k.push_back('}');
                return k;
            }
            if (ap.kind == APValueKind::Array) {
                std::string k = "__nttp_a:{";
                for (size_t i = 0u; i < ap.elements.size(); ++i) {
                    if (i > 0u) {
                        k.push_back(',');
                    }
                    k.append(formatNttpKey(ap.elements[i]));
                }
                k.push_back('}');
                return k;
            }
            if (ap.kind == APValueKind::Pointer || ap.kind == APValueKind::MemberPointer) {
                if (ap.objectId == 0u && ap.memberName.empty() && ap.globalObjectName.empty()) {
                    return "__nttp_null";
                }
            }
            return "__nttp_v";
        };
        if (analyzeExpr(type.nonTypeExpr)) {
            int64_t val = 0;
            APValue apVal;
            if (evalConstExpr(type.nonTypeExpr, val)) {
                type.base = BaseTypeKind::TemplateParam;
                type.structName = (type.nonTypeExpr->richType.base == BaseTypeKind::Bool)
                    ? (val != 0 ? "true" : "false")
                    : std::to_string(val);
                type.nonTypeExpr = nullptr;
            } else if (evalConstValue(type.nonTypeExpr, apVal)
                && (apVal.kind == APValueKind::Float || apVal.kind == APValueKind::Struct)) {
                // [ISO/IEC 14882:2024 §13.4.3] Accept floating-point and structural class NTTPs.
                const std::string key = formatNttpKey(apVal);
                nttpValues_[key] = apVal;
                type.base = BaseTypeKind::TemplateParam;
                type.structName = key;
                type.nonTypeExpr = nullptr;
            } else if (type.nonTypeExpr->richType.base == BaseTypeKind::Void
                && type.nonTypeExpr->richType.pointerDepth == 1
                && (dynamic_cast<const DeclRefExpr*>(type.nonTypeExpr) != nullptr
                    || dynamic_cast<const QualifiedRefExpr*>(type.nonTypeExpr) != nullptr)) {
                // [ISO/IEC 14882:2024 §13.4.3] Accept function pointer as non-type template argument.
                std::string fnKey;
                if (const auto* dr = dynamic_cast<const DeclRefExpr*>(type.nonTypeExpr)) {
                    fnKey = dr->name;
                } else if (const auto* qr = dynamic_cast<const QualifiedRefExpr*>(type.nonTypeExpr)) {
                    fnKey = qr->resolvedQualifiedName.empty() ? qr->name : qr->resolvedQualifiedName;
                }
                type.base = BaseTypeKind::TemplateParam;
                type.structName = std::move(fnKey);
                type.nonTypeExpr = nullptr;
            } else {
                // [ISO/IEC 14882:2024 §13.4.3] Non-type template arguments require constant expressions.
                diagnostics_.emitError(DiagnosticId::ConstEvalRequired, type.nonTypeExpr->location, "non-type template argument");
            }
        }
        return type;
    }

    // [ISO/IEC 14882:2024 §21.3.7.7] Resolve __underlying_type(Enum) intrinsic type specifier.
    if (type.isUnderlyingType && !type.templateArgs.empty()) {
        const Type inner = resolveType(type.templateArgs[0], scopeNamespaces);
        if (inner.base == BaseTypeKind::Enum && !inner.isPointer() && !inner.isReference) {
            Type baseOut { };
            baseOut.base = inner.enumUnderlyingBase;
            if (const auto eit = enums_.find(inner.structName); eit != enums_.end() && eit->second != nullptr) {
                baseOut = eit->second->underlyingType;
            }
            baseOut.isConst = type.isConst;
            baseOut.isVolatile = type.isVolatile;
            baseOut.isPointeeConst = type.isPointeeConst;
            baseOut.isPointeeVolatile = type.isPointeeVolatile;
            baseOut.pointerDepth = type.pointerDepth;
            baseOut.isReference = type.isReference;
            baseOut.isRvalueRef = type.isRvalueRef;
            baseOut.arrayLength = type.arrayLength;
            baseOut.canonicalType = QualType { };
            return baseOut;
        }
        type.templateArgs[0] = inner;
        return type;
    }

    if (type.canonicalType.isValid() && tu_ != nullptr && tu_->typeSystem != nullptr) {
        // [ISO/IEC 14882:2024 §9.3.4.6] Resolve aliases inside canonical function return and parameter types.
        auto& ts = *tu_->typeSystem;
        bool reachesFn = false;
        QualType probe = type.canonicalType;
        while (probe.isValid()) {
            const TypeNodeKind pk = ts.kindOf(probe);
            if (pk == TypeNodeKind::Function) {
                reachesFn = true;
                break;
            }
            if (pk == TypeNodeKind::LValueRef || pk == TypeNodeKind::RValueRef || pk == TypeNodeKind::Pointer) {
                probe = ts.nodeOf(probe.id).pointee;
                continue;
            }
            if (pk == TypeNodeKind::Array) {
                probe = ts.nodeOf(probe.id).elementType;
                continue;
            }
            break;
        }
        if (reachesFn) {
            std::function<QualType(QualType)> resolveFnWrapper;
            resolveFnWrapper = [&](QualType qt) -> QualType {
                if (!qt.isValid()) {
                    return qt;
                }
                const TypeNode node = ts.nodeOf(qt.id);
                if (node.kind == TypeNodeKind::LValueRef) {
                    return ts.getLValueRefTo(resolveFnWrapper(node.pointee));
                }
                if (node.kind == TypeNodeKind::RValueRef) {
                    return ts.getRValueRefTo(resolveFnWrapper(node.pointee));
                }
                if (node.kind == TypeNodeKind::Pointer) {
                    return ts.getPointerTo(resolveFnWrapper(node.pointee), qt.quals);
                }
                if (node.kind == TypeNodeKind::Array) {
                    return ts.getArrayOf(resolveFnWrapper(node.elementType), node.arrayLength, node.arrayLengthParam);
                }
                if (node.kind == TypeNodeKind::Function) {
                    QualType retQt = node.returnType;
                    if (retQt.isValid()) {
                        Type retT = resolveType(ts.toLegacyType(retQt), scopeNamespaces);
                        if ((retT.base == BaseTypeKind::Function || retT.base == BaseTypeKind::MemberPointer)
                            && retT.canonicalType.isValid()) {
                            retQt = retT.canonicalType;
                        } else {
                            retT.canonicalType = QualType { };
                            retQt = ts.internLegacyType(retT);
                        }
                    }
                    std::vector<QualType> resolvedParams;
                    resolvedParams.reserve(node.paramTypes.size());
                    for (const QualType pqt : node.paramTypes) {
                        if (!pqt.isValid()) {
                            resolvedParams.push_back(pqt);
                            continue;
                        }
                        Type pt = resolveType(ts.toLegacyType(pqt), scopeNamespaces);
                        QualType rPqt { };
                        if ((pt.base == BaseTypeKind::Function || pt.base == BaseTypeKind::MemberPointer)
                            && pt.canonicalType.isValid()) {
                            rPqt = pt.canonicalType;
                        } else {
                            pt.canonicalType = QualType { };
                            rPqt = ts.internLegacyType(pt);
                        }
                        resolvedParams.push_back(rPqt);
                    }
                    return ts.getFunctionType(
                        retQt, std::move(resolvedParams), node.isVariadic, node.isNoexcept, node.methodQuals, node.refQual);
                }
                return qt;
            };
            type.canonicalType = resolveFnWrapper(type.canonicalType);
            return type;
        }
    }

    // Resolve symbolic constant array bounds (e.g. char buf[kMaxPath]) recursively.
    auto resolveConstArrayBound = [&](const std::string& pname, uint64_t& outLen) -> bool {
        int64_t resolvedLen = 0;
        bool foundLen = false;
        for (auto it = localConstValues_.rbegin(); it != localConstValues_.rend() && !foundLen; ++it) {
            if (const auto lit = it->find(pname); lit != it->end() && lit->second.toInt64(resolvedLen)) {
                foundLen = true;
            }
        }
        if (!foundLen) {
            if (const auto cit = constants_.find(pname); cit != constants_.end()) {
                resolvedLen = cit->second;
                foundLen = true;
            }
        }
        if (!foundLen && !activeStruct_.empty()) {
            if (const auto cit = constants_.find(activeStruct_ + "::" + pname); cit != constants_.end()) {
                resolvedLen = cit->second;
                foundLen = true;
            }
        }
        auto tryNsList = [&](const std::vector<std::string>& nsList) {
            for (size_t n = nsList.size(); n > 0 && !foundLen; --n) {
                std::string prefix;
                if (nsList[n - 1].find("::") != std::string::npos) {
                    prefix = nsList[n - 1];
                } else {
                    for (size_t i = 0; i < n; ++i) {
                        if (i > 0) {
                            prefix.append("::");
                        }
                        prefix.append(nsList[i]);
                    }
                }
                if (const auto cit = constants_.find(prefix + "::" + pname); cit != constants_.end()) {
                    resolvedLen = cit->second;
                    foundLen = true;
                    break;
                }
            }
        };
        if (!foundLen) {
            tryNsList(scopeNamespaces);
        }
        if (!foundLen) {
            tryNsList(activeNamespaces_);
        }
        if (!foundLen) {
            for (auto bit = blockUsings_.rbegin(); bit != blockUsings_.rend() && !foundLen; ++bit) {
                for (const UsingDecl* ud : *bit) {
                    if (ud == nullptr || !ud->isDirective || ud->name.empty()) {
                        continue;
                    }
                    std::string nsTarget;
                    for (const std::string& seg : ud->scopes) {
                        if (!nsTarget.empty()) {
                            nsTarget.append("::");
                        }
                        nsTarget.append(seg);
                    }
                    if (!nsTarget.empty()) {
                        nsTarget.append("::");
                    }
                    nsTarget.append(ud->name);
                    if (const auto cit = constants_.find(nsTarget + "::" + pname); cit != constants_.end()) {
                        resolvedLen = cit->second;
                        foundLen = true;
                        break;
                    }
                }
            }
        }
        if (foundLen && resolvedLen > 0) {
            outLen = static_cast<uint64_t>(resolvedLen);
            return true;
        }
        return false;
    };

    if ((type.isArray() || !type.arrayLengthParam.empty())
        && type.canonicalType.isValid() && tu_ != nullptr && tu_->typeSystem != nullptr
        && tu_->typeSystem->kindOf(type.canonicalType) == TypeNodeKind::Array) {
        auto resolveCanonicalArray = [&](auto&& self, QualType qt) -> QualType {
            if (!qt.isValid() || tu_->typeSystem->kindOf(qt) != TypeNodeKind::Array) {
                return qt;
            }
            const TypeNode node = tu_->typeSystem->nodeOf(qt.id);
            const QualType inner = self(self, node.elementType);
            uint64_t sz = node.arrayLength;
            std::string param = node.arrayLengthParam;
            if (sz == 0 && !param.empty() && resolveConstArrayBound(param, sz)) {
                param.clear();
            }
            if (inner.id == node.elementType.id && sz == node.arrayLength && param == node.arrayLengthParam) {
                return qt;
            }
            return tu_->typeSystem->getArrayOf(inner, sz, param);
        };
        type.canonicalType = resolveCanonicalArray(resolveCanonicalArray, type.canonicalType);
        const auto& outerNode = tu_->typeSystem->nodeOf(type.canonicalType.id);
        if (outerNode.arrayLength > 0) {
            type.arrayLength = outerNode.arrayLength;
            type.arrayLengthParam.clear();
        }
    } else if (type.isPointer() && type.canonicalType.isValid() && tu_ != nullptr && tu_->typeSystem != nullptr
        && tu_->typeSystem->kindOf(type.canonicalType) == TypeNodeKind::Pointer) {
        const QualType pointeeQt = tu_->typeSystem->nodeOf(type.canonicalType.id).pointee;
        if (pointeeQt.isValid() && tu_->typeSystem->kindOf(pointeeQt) == TypeNodeKind::Array) {
            auto resolvePointeeArray = [&](auto&& self, QualType qt) -> QualType {
                if (!qt.isValid() || tu_->typeSystem->kindOf(qt) != TypeNodeKind::Array) {
                    return qt;
                }
                const TypeNode node = tu_->typeSystem->nodeOf(qt.id);
                const QualType inner = self(self, node.elementType);
                uint64_t sz = node.arrayLength;
                std::string param = node.arrayLengthParam;
                if (sz == 0 && !param.empty() && resolveConstArrayBound(param, sz)) {
                    param.clear();
                }
                if (inner.id == node.elementType.id && sz == node.arrayLength && param == node.arrayLengthParam) {
                    return qt;
                }
                return tu_->typeSystem->getArrayOf(inner, sz, param);
            };
            const QualType resolvedPointee = resolvePointeeArray(resolvePointeeArray, pointeeQt);
            if (resolvedPointee.id != pointeeQt.id) {
                QualType newPtr = tu_->typeSystem->getPointerTo(resolvedPointee);
                newPtr.quals = type.canonicalType.quals;
                type.canonicalType = newPtr;
            }
        }
    } else if (type.arrayLength == 0 && !type.arrayLengthParam.empty()) {
        uint64_t resolvedLen = 0;
        if (resolveConstArrayBound(type.arrayLengthParam, resolvedLen)) {
            type.arrayLength = resolvedLen;
            type.arrayLengthParam.clear();
        }
    }

    // Evaluate unresolved constant-expression array bounds (e.g. char root[ns::kMax]).
    if (type.arrayLength == 0 && type.arrayLengthExpr != nullptr) {
        const auto savedNs = activeNamespaces_;
        if (!scopeNamespaces.empty()) {
            activeNamespaces_ = scopeNamespaces;
        }
        int64_t arrLen = 0;
        bool resolvedArrExpr = false;
        {
            const size_t savedDiags = diagnostics_.snapshot();
            if (analyzeExpr(type.arrayLengthExpr) && evalConstExpr(type.arrayLengthExpr, arrLen) && arrLen > 0) {
                resolvedArrExpr = true;
            }
            diagnostics_.restore(savedDiags);
        }
        activeNamespaces_ = savedNs;
        if (resolvedArrExpr) {
            type.arrayLength = static_cast<uint64_t>(arrLen);
            type.arrayLengthExpr = nullptr;
            if (type.canonicalType.isValid() && tu_ != nullptr && tu_->typeSystem != nullptr
                && tu_->typeSystem->kindOf(type.canonicalType) == TypeNodeKind::Array) {
                const QualType elemQt = tu_->typeSystem->nodeOf(type.canonicalType.id).elementType;
                type.canonicalType = tu_->typeSystem->getArrayOf(elemQt, type.arrayLength);
            }
        }
    }

    auto tryLookupAlias = [&](const std::string& name, Type& outAliased) -> bool {
        for (auto bit = blockUsings_.rbegin(); bit != blockUsings_.rend(); ++bit) {
            for (auto uit = bit->rbegin(); uit != bit->rend(); ++uit) {
                const UsingDecl* ud = *uit;
                if (ud != nullptr && ud->isTypeAlias && ud->name == name) {
                    outAliased = ud->aliasTarget;
                    return true;
                }
            }
        }
        const auto it = aliases_.find(name);
        if (it != aliases_.end()) {
            outAliased = it->second;
            return true;
        }
        // [ISO/IEC 14882:2024 §13.7.3] Resolve deferred template-id aliases on demand to avoid header-order failures.
        if (const auto pit = pendingAliases_.find(name); pit != pendingAliases_.end() && pit->second != nullptr) {
            TypeAliasDecl* pendingDecl = pit->second;
            pendingAliases_.erase(pendingDecl->qualifiedName);
            if (pendingDecl->name != pendingDecl->qualifiedName) {
                if (const auto sit = pendingAliases_.find(pendingDecl->name);
                    sit != pendingAliases_.end() && sit->second == pendingDecl) {
                    pendingAliases_.erase(sit);
                }
            }
            std::vector<std::string> aliasNs;
            const size_t sep = pendingDecl->qualifiedName.rfind("::");
            if (sep != std::string::npos) {
                const std::string prefix = pendingDecl->qualifiedName.substr(0, sep);
                size_t pos = 0;
                while (pos < prefix.size()) {
                    const size_t next = prefix.find("::", pos);
                    if (next == std::string::npos) {
                        aliasNs.push_back(prefix.substr(pos));
                        break;
                    }
                    if (next > pos) {
                        aliasNs.push_back(prefix.substr(pos, next - pos));
                    }
                    pos = next + 2;
                }
            }
            const Type resolved = resolveType(pendingDecl->targetType, aliasNs);
            aliases_[pendingDecl->qualifiedName] = resolved;
            if (pendingDecl->name != pendingDecl->qualifiedName && !aliases_.contains(pendingDecl->name)) {
                aliases_[pendingDecl->name] = resolved;
            }
            outAliased = resolved;
            return true;
        }
        return false;
    };

    auto validateElaboratedClassTag = [&](const StructDecl* sd, uint8_t elabTag) {
        if (sd == nullptr || (elabTag != 1u && elabTag != 2u)) {
            return;
        }
        if ((elabTag == 2u) != sd->isUnion) {
            diagnostics_.emitError(DiagnosticId::ExpectedType, SourceLocation { }, "elaborated tag mismatch");
        }
    };

    if (type.base != BaseTypeKind::Struct) {
        if (type.base == BaseTypeKind::Enum) {
            // [ISO/IEC 14882:2024 §6.5.5 / §9.2.9.4] Resolve and validate elaborated enum specifiers.
            std::vector<std::string> enumCandidates;
            std::string sgEnum;
            if (scopeGraph_.resolveTypeName(type.structName, scopeNamespaces, blockUsings_, sgEnum)) {
                enumCandidates.push_back(sgEnum);
            }
            std::string prefix;
            for (size_t n = scopeNamespaces.size(); n > 0; --n) {
                prefix.clear();
                if (scopeNamespaces[n - 1].find("::") != std::string::npos) {
                    prefix = scopeNamespaces[n - 1];
                    prefix.append("::");
                } else {
                    for (size_t i = 0; i < n; ++i) {
                        prefix.append(scopeNamespaces[i]);
                        prefix.append("::");
                    }
                }
                enumCandidates.push_back(prefix + type.structName);
            }
            enumCandidates.push_back(type.structName);

            for (const std::string& cand : enumCandidates) {
                if (const auto eit = enums_.find(cand); eit != enums_.end() && eit->second != nullptr) {
                    type.structName = cand;
                    type.enumUnderlyingBase = eit->second->underlyingType.base;
                    type.elaboratedTag = 0;
                    return type;
                }
            }
            if (type.elaboratedTag == 3u) {
                for (const std::string& cand : enumCandidates) {
                    if (structs_.contains(cand)) {
                        diagnostics_.emitError(DiagnosticId::ExpectedType, SourceLocation { }, "elaborated enum cannot name class");
                        type.elaboratedTag = 0;
                        return type;
                    }
                    Type aliased;
                    if (tryLookupAlias(cand, aliased)) {
                        diagnostics_.emitError(DiagnosticId::ExpectedType, SourceLocation { }, "elaborated enum cannot name alias");
                        type.elaboratedTag = 0;
                        return type;
                    }
                }
            }
        }
        type.elaboratedTag = 0;
        return type;
    }

    // Resolve template arguments recursively first.
    for (Type& arg : type.templateArgs) {
        if (arg.base != BaseTypeKind::TemplateParam || arg.nonTypeExpr != nullptr) {
            arg = resolveType(arg, scopeNamespaces);
        }
    }

    auto applyQualifiers = [this](Type base, const Type& wrapper) -> Type {
        if (wrapper.pointerDepth > 0) {
            base.isPointeeConst = base.isPointeeConst || base.isConst || wrapper.isPointeeConst;
            base.isPointeeVolatile = base.isPointeeVolatile || base.isVolatile || wrapper.isPointeeVolatile;
            base.isConst = wrapper.isConst;
            base.isVolatile = wrapper.isVolatile;
            base.pointerDepth = static_cast<uint8_t>(base.pointerDepth + wrapper.pointerDepth);
        } else {
            base.isConst = base.isConst || wrapper.isConst;
            base.isVolatile = base.isVolatile || wrapper.isVolatile;
            base.isPointeeConst = base.isPointeeConst || wrapper.isPointeeConst;
            base.isPointeeVolatile = base.isPointeeVolatile || wrapper.isPointeeVolatile;
        }
        base.isReference = base.isReference || wrapper.isReference;
        base.isRvalueRef = base.isRvalueRef || wrapper.isRvalueRef;
        if (wrapper.arrayLength > 0) {
            base.arrayLength = wrapper.arrayLength;
        }
        if (!wrapper.arrayLengthParam.empty()) {
            base.arrayLengthParam = wrapper.arrayLengthParam;
        }
        if (wrapper.arrayLengthExpr != nullptr) {
            base.arrayLengthExpr = wrapper.arrayLengthExpr;
        }
        if (tu_ != nullptr && tu_->typeSystem != nullptr && wrapper.canonicalType.isValid()
            && tu_->typeSystem->kindOf(wrapper.canonicalType) == TypeNodeKind::Array) {
            auto rewrapArray = [&](auto&& self, QualType wQt, QualType leafQt) -> QualType {
                if (!wQt.isValid() || tu_->typeSystem->kindOf(wQt) != TypeNodeKind::Array) {
                    return leafQt;
                }
                const TypeNode wn = tu_->typeSystem->nodeOf(wQt.id);
                const QualType inner = self(self, wn.elementType, leafQt);
                return tu_->typeSystem->getArrayOf(inner, wn.arrayLength, wn.arrayLengthParam);
            };
            const QualType baseLeaf = base.canonicalType.isValid()
                ? base.canonicalType
                : tu_->typeSystem->internLegacyType(base);
            base.canonicalType = rewrapArray(rewrapArray, wrapper.canonicalType, baseLeaf);
        }
        if (base.canonicalType.isValid() && tu_ != nullptr && tu_->typeSystem != nullptr) {
            for (uint8_t pi = 0; pi < wrapper.pointerDepth; ++pi) {
                const CVQualifiers ptrQuals = (pi + 1 == wrapper.pointerDepth && !wrapper.isReference)
                    ? CVQualifiers { wrapper.isConst, wrapper.isVolatile }
                    : CVQualifiers { };
                base.canonicalType = tu_->typeSystem->getPointerTo(base.canonicalType, ptrQuals);
            }
            if (wrapper.isReference) {
                base.canonicalType = wrapper.isRvalueRef
                    ? tu_->typeSystem->getRValueRefTo(base.canonicalType)
                    : tu_->typeSystem->getLValueRefTo(base.canonicalType);
            }
        }
        base.memberTypeName.clear();
        return base;
    };

    auto resolveMemberInStruct = [&](const StructDecl* sd, const std::string& memberLeaf, Type& outType) -> bool {
        if (sd == nullptr || memberLeaf.empty()) {
            return false;
        }
        auto tryOwner = [&](const std::string& ownerName) -> bool {
            const std::string memberKey = ownerName + "::" + memberLeaf;
            Type memberAliased;
            if (tryLookupAlias(memberKey, memberAliased)) {
                outType = applyQualifiers(memberAliased, type);
                return true;
            }
            static thread_local int s_memberAliasDepth = 0;
            if (s_memberAliasDepth < 8) {
                if (const auto osit = structs_.find(ownerName);
                    osit != structs_.end() && osit->second != nullptr && !osit->second->isTemplateInstantiation) {
                    const std::string targetTag = "__type_alias__:" + memberLeaf;
                    for (const VarDeclStmt* sc : osit->second->staticConstants) {
                        if (sc != nullptr && sc->name == targetTag) {
                            struct MemberAliasDepthGuard {
                                int& depth;
                                explicit MemberAliasDepthGuard(int& d)
                                    : depth(d)
                                {
                                    ++depth;
                                }
                                ~MemberAliasDepthGuard() { --depth; }
                            } guard(s_memberAliasDepth);
                            const std::string baseOwner = ownerName.substr(0, ownerName.find('<'));
                            std::vector<std::string> ownerNs;
                            size_t nsPos = 0;
                            while (true) {
                                const size_t sep = baseOwner.find("::", nsPos);
                                if (sep == std::string::npos) {
                                    if (nsPos < baseOwner.size()) {
                                        ownerNs.push_back(baseOwner.substr(nsPos));
                                    }
                                    break;
                                }
                                if (sep > nsPos) {
                                    ownerNs.push_back(baseOwner.substr(nsPos, sep - nsPos));
                                }
                                nsPos = sep + 2;
                            }
                            const Type resolved = resolveType(sc->richType, ownerNs);
                            if (resolved.base != BaseTypeKind::TemplateParam) {
                                aliases_[memberKey] = resolved;
                                outType = applyQualifiers(resolved, type);
                                return true;
                            }
                            break;
                        }
                    }
                }
            }
            if (enums_.contains(memberKey)) {
                outType = type;
                outType.base = BaseTypeKind::Enum;
                outType.structName = memberKey;
                outType.memberTypeName.clear();
                if (const auto eit = enums_.find(memberKey); eit != enums_.end() && eit->second != nullptr) {
                    outType.enumUnderlyingBase = eit->second->underlyingType.base;
                }
                return true;
            }
            if (structs_.contains(memberKey)) {
                outType = type;
                outType.base = BaseTypeKind::Struct;
                outType.structName = memberKey;
                outType.memberTypeName.clear();
                return true;
            }
            if (const auto cit = constants_.find(memberKey); cit != constants_.end()) {
                outType = Type { };
                outType.base = BaseTypeKind::TemplateParam;
                outType.structName = std::to_string(cit->second);
                return true;
            }
            return false;
        };
        if (tryOwner(sd->qualifiedName)) {
            return true;
        }
        std::vector<std::string> baseNames;
        collectBaseClassNames(sd, structs_, baseNames);
        for (const std::string& baseName : baseNames) {
            if (tryOwner(baseName)) {
                return true;
            }
        }
        return false;
    };

    if (type.hasTemplateArgs || !type.templateArgs.empty()) {
        const std::string instName = instantiateStructTemplate(type.structName, type.templateArgs, scopeNamespaces);
        if (!instName.empty()) {
            Type aliased;
            if (!type.memberTypeName.empty()) {
                if (tryLookupAlias(instName + "::" + type.memberTypeName, aliased)) {
                    return applyQualifiers(aliased, type);
                }
                if (const auto cit = constants_.find(instName + "::" + type.memberTypeName);
                    cit != constants_.end()) {
                    Type valT;
                    valT.base = BaseTypeKind::TemplateParam;
                    valT.structName = std::to_string(cit->second);
                    return valT;
                }
                if (const auto sit = structs_.find(instName); sit != structs_.end() && sit->second != nullptr) {
                    Type resolvedMem;
                    if (resolveMemberInStruct(sit->second, type.memberTypeName, resolvedMem)) {
                        return resolvedMem;
                    }
                }
                type.structName = instName;
                type.templateArgs.clear();
                type.hasTemplateArgs = false;
                return type;
            }
            if (tryLookupAlias(instName, aliased)) {
                if (type.elaboratedTag == 1u || type.elaboratedTag == 2u) {
                    if (!structs_.contains(instName)) {
                        diagnostics_.emitError(DiagnosticId::ExpectedType, SourceLocation { }, "elaborated class cannot name alias");
                        type.elaboratedTag = 0;
                        return type;
                    }
                    validateElaboratedClassTag(structs_.at(instName), type.elaboratedTag);
                    type.structName = instName;
                    type.memberTypeName.clear();
                    type.templateArgs.clear();
                    type.hasTemplateArgs = false;
                    type.elaboratedTag = 0;
                    return type;
                }
                return applyQualifiers(aliased, type);
            }
            if (type.elaboratedTag == 1u || type.elaboratedTag == 2u) {
                if (const auto sit = structs_.find(instName); sit != structs_.end()) {
                    validateElaboratedClassTag(sit->second, type.elaboratedTag);
                }
            }
            type.structName = instName;
            type.memberTypeName.clear();
            type.templateArgs.clear();
            type.hasTemplateArgs = false;
            type.elaboratedTag = 0;
            return type;
        }
        // [ISO/IEC 14882:2024 §13.7.4] Evaluate variable templates used as non-type template arguments (e.g., is_integral_v<T>).
        if (type.memberTypeName.empty()) {
            std::vector<std::string> varCands;
            std::string sgVar;
            if (scopeGraph_.resolveValueOrConstantName(type.structName, scopeNamespaces, blockUsings_, sgVar) && !sgVar.empty()) {
                varCands.push_back(sgVar);
            }
            for (size_t n = scopeNamespaces.size(); n > 0; --n) {
                std::string prefix;
                for (size_t i = 0; i < n; ++i) {
                    if (i > 0) {
                        prefix.append("::");
                    }
                    prefix.append(scopeNamespaces[i]);
                }
                if (!prefix.empty()) {
                    varCands.push_back(prefix + "::" + type.structName);
                }
            }
            varCands.push_back(type.structName);
            for (const std::string& vc : varCands) {
                bool isVarTmpl = false;
                for (const TemplateDecl* td : templates_) {
                    if (td != nullptr && td->templatedVar != nullptr
                        && (td->qualifiedName == vc || td->name == vc)) {
                        isVarTmpl = true;
                        break;
                    }
                }
                if (!isVarTmpl) {
                    continue;
                }
                QualifiedRefExpr tmpQref;
                tmpQref.name = type.structName;
                tmpQref.templateArgs = type.templateArgs;
                tmpQref.hasTemplateArgs = true;
                const size_t snap = diagnostics_.snapshot();
                const bool okVar = instantiateVarTemplate(&tmpQref, vc);
                if (!okVar) {
                    diagnostics_.restore(snap);
                    continue;
                }
                if (tmpQref.hasConstValue) {
                    Type valT;
                    valT.base = BaseTypeKind::TemplateParam;
                    valT.structName = (tmpQref.richType.base == BaseTypeKind::Bool)
                        ? (tmpQref.constValue != 0 ? "true" : "false")
                        : std::to_string(tmpQref.constValue);
                    return valT;
                }
            }
        }
    }

    auto resolveMemberOnAlias = [&](const Type& aliased, const std::string& memberLeaf, Type& outType) -> bool {
        if (aliased.base != BaseTypeKind::Struct || aliased.structName.empty() || memberLeaf.empty()) {
            return false;
        }
        const std::string memberKey = aliased.structName + "::" + memberLeaf;
        Type memberAliased;
        if (tryLookupAlias(memberKey, memberAliased)) {
            outType = applyQualifiers(memberAliased, type);
            return true;
        }
        if (enums_.contains(memberKey)) {
            outType = type;
            outType.base = BaseTypeKind::Enum;
            outType.structName = memberKey;
            outType.memberTypeName.clear();
            if (const auto eit = enums_.find(memberKey); eit != enums_.end() && eit->second != nullptr) {
                outType.enumUnderlyingBase = eit->second->underlyingType.base;
            }
            return true;
        }
        if (structs_.contains(memberKey)) {
            outType = type;
            outType.base = BaseTypeKind::Struct;
            outType.structName = memberKey;
            outType.memberTypeName.clear();
            return true;
        }
        if (const auto sit = structs_.find(aliased.structName); sit != structs_.end() && sit->second != nullptr) {
            return resolveMemberInStruct(sit->second, memberLeaf, outType);
        }
        return false;
    };

    // Try qualified lookup across ScopeGraph (aliases, inline namespaces, using-decls/directives) and active namespaces.
    std::string sgResolved;
    if (scopeGraph_.resolveTypeName(type.structName, scopeNamespaces, blockUsings_, sgResolved)) {
        if (type.elaboratedTag == 1u || type.elaboratedTag == 2u) {
            if (const auto sit = structs_.find(sgResolved); sit != structs_.end() && sit->second != nullptr) {
                validateElaboratedClassTag(sit->second, type.elaboratedTag);
                type.structName = sgResolved;
                type.elaboratedTag = 0;
                return type;
            }
            if (enums_.contains(sgResolved)) {
                diagnostics_.emitError(DiagnosticId::ExpectedType, SourceLocation { }, "elaborated class cannot name enum");
                type.elaboratedTag = 0;
                return type;
            }
            Type aliased;
            if (tryLookupAlias(sgResolved, aliased)) {
                diagnostics_.emitError(DiagnosticId::ExpectedType, SourceLocation { }, "elaborated class cannot name alias");
                type.elaboratedTag = 0;
                return type;
            }
        }
        Type aliased;
        if (tryLookupAlias(sgResolved, aliased)) {
            if (!type.memberTypeName.empty()) {
                Type resolvedMem;
                if (resolveMemberOnAlias(aliased, type.memberTypeName, resolvedMem)) {
                    return resolvedMem;
                }
            }
            return applyQualifiers(aliased, type);
        }
        if (enums_.contains(sgResolved)) {
            type.base = BaseTypeKind::Enum;
            type.structName = sgResolved;
            if (const auto eit = enums_.find(sgResolved); eit != enums_.end() && eit->second != nullptr) {
                type.enumUnderlyingBase = eit->second->underlyingType.base;
            }
            type.elaboratedTag = 0;
            return type;
        }
        if (structs_.contains(sgResolved)) {
            type.structName = sgResolved;
            type.elaboratedTag = 0;
            return type;
        }
    }

    std::vector<std::string> candidates;
    std::string prefix;
    for (size_t n = scopeNamespaces.size(); n > 0; --n) {
        prefix.clear();
        if (scopeNamespaces[n - 1].find("::") != std::string::npos) {
            prefix = scopeNamespaces[n - 1];
            prefix.append("::");
        } else {
            for (size_t i = 0; i < n; ++i) {
                prefix.append(scopeNamespaces[i]);
                prefix.append("::");
            }
        }
        candidates.push_back(prefix + type.structName);
    }
    candidates.push_back(type.structName);

    for (const std::string& cand : candidates) {
        if (type.elaboratedTag == 1u || type.elaboratedTag == 2u) {
            if (const auto sit = structs_.find(cand); sit != structs_.end() && sit->second != nullptr) {
                validateElaboratedClassTag(sit->second, type.elaboratedTag);
                type.structName = cand;
                type.elaboratedTag = 0;
                return type;
            }
            if (enums_.contains(cand)) {
                diagnostics_.emitError(DiagnosticId::ExpectedType, SourceLocation { }, "elaborated class cannot name enum");
                type.elaboratedTag = 0;
                return type;
            }
            Type aliased;
            if (tryLookupAlias(cand, aliased)) {
                diagnostics_.emitError(DiagnosticId::ExpectedType, SourceLocation { }, "elaborated class cannot name alias");
                type.elaboratedTag = 0;
                return type;
            }
            continue;
        }
        Type aliased;
        if (tryLookupAlias(cand, aliased)) {
            if (!type.memberTypeName.empty()) {
                Type resolvedMem;
                if (resolveMemberOnAlias(aliased, type.memberTypeName, resolvedMem)) {
                    return resolvedMem;
                }
            }
            return applyQualifiers(aliased, type);
        }
        if (enums_.contains(cand)) {
            type.base = BaseTypeKind::Enum;
            type.structName = cand;
            if (const auto eit = enums_.find(cand); eit != enums_.end() && eit->second != nullptr) {
                type.enumUnderlyingBase = eit->second->underlyingType.base;
            }
            type.elaboratedTag = 0;
            return type;
        }
        if (structs_.contains(cand)) {
            type.structName = cand;
            type.elaboratedTag = 0;
            return type;
        }
    }

    // Resolve nested member types referenced through a type alias (for example, string::size_type).
    for (const std::string& cand : candidates) {
        const size_t sep = cand.rfind("::");
        if (sep == std::string::npos || sep == 0) {
            continue;
        }
        const std::string parentName = cand.substr(0, sep);
        const std::string memberLeaf = cand.substr(sep + 2);
        Type parentAliased;
        bool hasParent = tryLookupAlias(parentName, parentAliased);
        if (!hasParent) {
            std::string sgParent;
            if (scopeGraph_.resolveTypeName(parentName, scopeNamespaces, blockUsings_, sgParent)) {
                hasParent = tryLookupAlias(sgParent, parentAliased);
            }
        }
        if (hasParent) {
            Type resolvedMem;
            if (resolveMemberOnAlias(parentAliased, memberLeaf, resolvedMem)) {
                return resolvedMem;
            }
        }
        auto sit = structs_.find(parentName);
        if (sit == structs_.end() || sit->second == nullptr) {
            std::string sgParent;
            if (scopeGraph_.resolveTypeName(parentName, scopeNamespaces, blockUsings_, sgParent)) {
                sit = structs_.find(sgParent);
            }
        }
        if (sit != structs_.end() && sit->second != nullptr) {
            Type resolvedMem;
            if (resolveMemberInStruct(sit->second, memberLeaf, resolvedMem)) {
                return resolvedMem;
            }
        }
    }

    type.elaboratedTag = 0;
    return type;
}

std::pair<uint64_t, uint64_t> Sema::typeSizeAndAlign(const Type& type) const
{
    uint64_t elemSize = 0;
    uint64_t elemAlign = 1;
    if (type.pointerDepth > 0 || type.isReference || type.base == BaseTypeKind::NullPtr) {
        elemSize = 8;
        elemAlign = 8;
    } else if (type.base == BaseTypeKind::Struct) {
        const auto it = structs_.find(type.structName);
        if (it != structs_.end()) {
            elemSize = it->second->sizeBytes;
            elemAlign = it->second->alignBytes;
        } else {
            elemSize = 8;
            elemAlign = 8;
        }
    } else if (type.base == BaseTypeKind::Enum) {
        const auto it = enums_.find(type.structName);
        if (it != enums_.end()) {
            elemSize = it->second->underlyingType.scalarSizeBytes();
            elemAlign = it->second->underlyingType.scalarAlignBytes();
        } else {
            elemSize = 4;
            elemAlign = 4;
        }
    } else {
        elemSize = type.scalarSizeBytes();
        elemAlign = type.scalarAlignBytes();
    }

    if (tu_ != nullptr && tu_->typeSystem != nullptr && type.canonicalType.isValid()
        && tu_->typeSystem->kindOf(type.canonicalType) == TypeNodeKind::Array) {
        uint64_t totalCount = 1;
        QualType cur = type.canonicalType;
        bool validNested = false;
        while (cur.isValid() && tu_->typeSystem->kindOf(cur) == TypeNodeKind::Array) {
            const auto& arrNode = tu_->typeSystem->nodeOf(cur.id);
            if (arrNode.arrayLength > 0) {
                totalCount *= arrNode.arrayLength;
                validNested = true;
            }
            cur = arrNode.elementType;
        }
        if (validNested) {
            return { elemSize * totalCount, elemAlign };
        }
    }
    if (type.arrayLength > 0) {
        return { elemSize * type.arrayLength, elemAlign };
    }
    return { elemSize, elemAlign };
}

bool Sema::analyzeFunction(FunctionDecl* func)
{
    if (!analyzedFunctions_.insert(func).second) {
        return true;
    }
    func->isAnalyzed = true;
    if (func->isDefaulted && (func->name == "operator==" || func->name == "operator<=>")
        && (func->body == nullptr || func->body->statements.empty())) {
        synthesizeDefaultedComparison(func, func->ownerStruct);
    }
    const bool isLambdaOp = func->ownerStruct.starts_with("__lambda_");
    scopes_.clear();
    scopes_.emplace_back();
    if (!isLambdaOp) {
        localConstValues_.clear();
        localConstValues_.emplace_back();
        blockUsings_.clear();
        blockUsings_.emplace_back();
    }
    activeNamespaces_ = func->scopeNamespaces;
    const std::string savedActiveStruct = activeStruct_;
    const std::string savedActiveFunction = activeFunction_;
    FunctionDecl* savedActiveFuncDecl = activeFuncDecl_;
    activeStruct_ = func->ownerStruct;
    activeFunction_ = func->qualifiedName.empty() ? func->name : func->qualifiedName;
    activeFuncDecl_ = func;
    const bool savedConstEval = inConstEvalContext_;
    Type* savedDeduced = activeDeducedReturn_;
    struct ScopedFuncRestore {
        std::string& aStruct;
        std::string savedStruct;
        std::string& aFunc;
        std::string savedFunc;
        FunctionDecl*& aFuncDecl;
        FunctionDecl* savedFuncDecl;
        bool& inCE;
        bool savedCE;
        Type*& dedRet;
        Type* savedDedRet;
        ~ScopedFuncRestore()
        {
            aStruct = savedStruct;
            aFunc = savedFunc;
            aFuncDecl = savedFuncDecl;
            inCE = savedCE;
            dedRet = savedDedRet;
        }
    } funcRestore { activeStruct_, savedActiveStruct, activeFunction_, savedActiveFunction, activeFuncDecl_, savedActiveFuncDecl, inConstEvalContext_, savedConstEval, activeDeducedReturn_, savedDeduced };

    Type deducedRet { };
    deducedRet.base = BaseTypeKind::Auto;
    if (func->returnRichType.base == BaseTypeKind::Auto && func->returnRichType.pointerDepth == 0) {
        activeDeducedReturn_ = &deducedRet;
    }

    const bool isExplicitObj = !func->params.empty() && func->params[0].isExplicitObject;
    if (func->isMemberMethod && !func->isStatic && !func->ownerStruct.empty() && !isExplicitObj) {
        Type thisPtr { };
        thisPtr.base = BaseTypeKind::Struct;
        thisPtr.structName = func->ownerStruct;
        thisPtr.pointerDepth = 1;
        thisPtr.isPointeeConst = func->isConstMethod;
        scopes_.back()["this"] = thisPtr;

        const auto sit = structs_.find(func->ownerStruct);
        if (sit != structs_.end()) {
            // [ISO/IEC 14882:2024 §6.5.2] Own class members shadow inherited (including virtual base) members.
            const StructDecl* ownerSd = sit->second;
            for (const StructField& field : ownerSd->fields) {
                if (field.ownerStruct != func->ownerStruct) {
                    scopes_.back()[field.name] = field.type;
                }
            }
            for (const StructField& field : ownerSd->fields) {
                if (field.ownerStruct == func->ownerStruct) {
                    scopes_.back()[field.name] = field.type;
                }
            }
        }
        // [ISO/IEC 14882:2024 §6.4.1] Parameters may shadow class members.
        scopes_.emplace_back();
    }

    for (ParamDecl& param : func->params) {
        // [ISO/IEC 14882:2024 §9.3.4.6] Adjust non-reference array parameter T[N] (including va_list) to pointer T*.
        if (!param.richType.isReference && param.richType.isArray()) {
            param.richType.arrayLength = 0;
            param.richType.arrayLengthParam.clear();
            param.richType.arrayLengthExpr = nullptr;
            ++param.richType.pointerDepth;
            param.richType.canonicalType = QualType { };
            param.type = param.richType.toTypeKind();
        }
        if (!param.richType.isPointer() && !param.richType.isReference && param.richType.base == BaseTypeKind::Struct) {
            const auto sit = structs_.find(param.richType.structName);
            if (sit != structs_.end() && sit->second->isAbstract) {
                diagnostics_.emitError(DiagnosticId::AbstractClassInstantiation, param.location, param.richType.structName);
                return false;
            }
        }
        if (!scopes_.back().emplace(param.name, param.richType).second) {
            diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, param.location, param.name);
            return false;
        }
    }

    for (MemberInit& mi : func->memberInits) {
        // [ISO/IEC 14882:2024 §11.9.3] Resolve base-class alias in constructor mem-initializer.
        if (func->isConstructor && !func->ownerStruct.empty()) {
            bool isOwnField = false;
            if (const auto osit = structs_.find(func->ownerStruct); osit != structs_.end() && osit->second != nullptr) {
                const StructDecl* osd = osit->second;
                const size_t fStart = std::min(osd->ownFieldStartIndex, osd->fields.size());
                const size_t fEnd = std::min(osd->ownFieldEndIndex, osd->fields.size());
                for (size_t fi = fStart; fi < fEnd; ++fi) {
                    if (osd->fields[fi].name == mi.memberName) {
                        isOwnField = true;
                        break;
                    }
                }
            }
            if (!isOwnField) {
                const auto ait = aliases_.find(func->ownerStruct + "::" + mi.memberName);
                if (ait != aliases_.end() && ait->second.base == BaseTypeKind::Struct
                    && !ait->second.isPointer() && !ait->second.isReference
                    && structs_.contains(ait->second.structName)) {
                    mi.memberName = ait->second.structName;
                }
            }
        }
        for (Expr* arg : mi.args) {
            if (!analyzeExpr(arg)) {
                activeStruct_ = savedActiveStruct;
                activeFunction_ = savedActiveFunction;
                return false;
            }
        }
        if (mi.value != nullptr && mi.args.empty()) {
            if (!analyzeExpr(mi.value)) {
                activeStruct_ = savedActiveStruct;
                activeFunction_ = savedActiveFunction;
                return false;
            }
        }
    }
    if (func->isConstructor && !func->ownerStruct.empty()) {
        const size_t sep = func->ownerStruct.rfind("::");
        const std::string ownerLeaf = (sep == std::string::npos) ? func->ownerStruct : func->ownerStruct.substr(sep + 2);
        for (const MemberInit& mi : func->memberInits) {
            if (mi.memberName == func->ownerStruct || mi.memberName == ownerLeaf) {
                if (func->memberInits.size() > 1) {
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, func->location, "delegating constructor");
                    activeStruct_ = savedActiveStruct;
                    activeFunction_ = savedActiveFunction;
                    return false;
                }
                std::vector<Type> dArgs;
                dArgs.reserve(mi.args.size());
                for (const Expr* arg : mi.args) {
                    Type at = arg->richType;
                    if (!arg->isLValue) {
                        at.isRvalueRef = true;
                    }
                    dArgs.push_back(std::move(at));
                }
                bool ambig = false;
                const FunctionSignature* targetSig = resolveOverload(
                    func->ownerStruct + "::__ctor",
                    dArgs,
                    false,
                    func->location,
                    ambig);
                if (ambig) {
                    activeStruct_ = savedActiveStruct;
                    activeFunction_ = savedActiveFunction;
                    return false;
                }
                if (targetSig == nullptr || targetSig->decl == nullptr || targetSig->decl == func) {
                    diagnostics_.emitError(DiagnosticId::ArgumentCountMismatch, func->location, func->ownerStruct);
                    activeStruct_ = savedActiveStruct;
                    activeFunction_ = savedActiveFunction;
                    return false;
                }
                func->isDelegatingCtor = true;
                func->delegatingTargetDecl = targetSig->decl;
                break;
            }
        }
    }

    if (func->isConsteval) {
        inConstEvalContext_ = true;
    }

    if (containsCoroutineOps(func->body)) {
        func->isCoroutine = true;
        if (func->isVariadic || func->isConstexpr || func->isConsteval
            || func->isConstructor || func->isDestructor || func->name == "main") {
            // [ISO/IEC 14882:2024 §9.5.4] Reject disallowed coroutine function kinds.
            diagnostics_.emitError(DiagnosticId::InvalidCoroutine, func->location, func->name);
            return false;
        }
        if (func->returnRichType.base != BaseTypeKind::Struct || func->returnRichType.isPointer()
            || func->returnRichType.isReference || func->returnRichType.structName.empty()) {
            diagnostics_.emitError(DiagnosticId::InvalidCoroutine, func->location, func->name);
            return false;
        }
        std::string promiseName = func->returnRichType.structName + "::promise_type";
        auto pit = structs_.find(promiseName);
        if (pit == structs_.end()) {
            const auto ait = aliases_.find(promiseName);
            if (ait != aliases_.end() && ait->second.base == BaseTypeKind::Struct) {
                promiseName = ait->second.structName;
                pit = structs_.find(promiseName);
            }
        }
        if (pit == structs_.end()) {
            const std::string traitsAlias = "std::coroutine_traits<" + func->returnRichType.structName + ">::promise_type";
            const auto tait = aliases_.find(traitsAlias);
            if (tait != aliases_.end() && tait->second.base == BaseTypeKind::Struct) {
                promiseName = tait->second.structName;
                pit = structs_.find(promiseName);
            }
        }
        if (pit == structs_.end()) {
            diagnostics_.emitError(DiagnosticId::InvalidCoroutine, func->location, func->returnRichType.structName);
            return false;
        }
        func->promiseStructName = promiseName;
    }

    functionLabels_.clear();
    if (!collectLabelsInStmt(func->body, functionLabels_, diagnostics_)) {
        return false;
    }

    bool alwaysReturns = false;
    for (Stmt* stmt : func->body->statements) {
        bool stmtReturns = false;
        if (!analyzeStmt(stmt, func->returnRichType, stmtReturns)) {
            return false;
        }
        alwaysReturns = alwaysReturns || stmtReturns;
    }

    if (!checkGotoInitBypass(func->body)) {
        return false;
    }

    if (activeDeducedReturn_ == &deducedRet) {
        if (deducedRet.base == BaseTypeKind::Auto) {
            deducedRet = Type::fromTypeKind(TypeKind::Void);
        }
        func->returnRichType = deducedRet;
        func->returnType = deducedRet.toTypeKind();
    }
    if (!func->isCoroutine && func->returnRichType.base != BaseTypeKind::Void && !func->returnRichType.isPointer() && !alwaysReturns) {
        // [ISO/IEC 14882:2024 §6.9.3.1] Falling off the end of main returns 0 implicitly.
        if (func->name != "main") {
            if (func->isTemplateInstantiation) {
                // [ISO/IEC 14882:2024 §8.7.4] Flowing off a non-void template function is runtime UB, not ill-formed.
                diagnostics_.emit(DiagnosticId::MissingReturnStatement, DiagnosticSeverity::Warning, func->location, func->name);
            } else {
                diagnostics_.emitError(DiagnosticId::MissingReturnStatement, func->location, func->name);
                return false;
            }
        }
    }
    for (CatchClause& cc : func->functionTryCatches) {
        if (target_.noExceptions) {
            diagnostics_.emitError(DiagnosticId::ExceptionsDisabled, func->location, "try");
            return false;
        }
        scopes_.emplace_back();
        if (!cc.isCatchAll) {
            cc.catchType = resolveType(cc.catchType, activeNamespaces_);
            if (!cc.varName.empty()) {
                scopes_.back()[cc.varName] = cc.catchType;
            }
        }
        bool catchRet = false;
        if (!analyzeStmt(cc.body, func->returnRichType, catchRet)) {
            scopes_.pop_back();
            return false;
        }
        scopes_.pop_back();
    }
    return true;
}

bool Sema::analyzeStmt(Stmt* stmt, const Type& expectedReturn, bool& outAlwaysReturns)
{
    outAlwaysReturns = false;

    if (auto* block = dynamic_cast<CompoundStmt*>(stmt)) {
        scopes_.emplace_back();
        localConstValues_.emplace_back();
        blockUsings_.emplace_back();
        for (Stmt* child : block->statements) {
            bool childReturns = false;
            if (!analyzeStmt(child, expectedReturn, childReturns)) {
                blockUsings_.pop_back();
                localConstValues_.pop_back();
                scopes_.pop_back();
                return false;
            }
            outAlwaysReturns = outAlwaysReturns || childReturns;
        }
        blockUsings_.pop_back();
        localConstValues_.pop_back();
        scopes_.pop_back();
        return true;
    }

    if (auto* sa = dynamic_cast<StaticAssertDecl*>(stmt)) {
        if (!analyzeExpr(sa->condition)) {
            return false;
        }
        int64_t val = 0;
        if (!evalConstExpr(sa->condition, val) || val == 0) {
            diagnostics_.emitError(DiagnosticId::StaticAssertFailed, sa->location, sa->message);
            return false;
        }
        return true;
    }

    if (auto* varDecl = dynamic_cast<VarDeclStmt*>(stmt)) {
        varDecl->richType = resolveType(varDecl->richType, activeNamespaces_);
        if (varDecl->richType.base == BaseTypeKind::Auto) {
            if (varDecl->initializer == nullptr || !analyzeExpr(varDecl->initializer)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                return false;
            }
            Type deduced = varDecl->initializer->richType;
            deduced.isConst = varDecl->richType.isConst;
            deduced.isReference = varDecl->richType.isReference;
            if (deduced.isReference || deduced.isPointer()) {
                deduced.isPointeeConst = deduced.isPointeeConst || varDecl->richType.isPointeeConst;
            } else {
                deduced.isPointeeConst = false;
            }
            varDecl->richType = deduced;
        }
        varDecl->type = varDecl->richType.toTypeKind();
        if (varDecl->richType.base == BaseTypeKind::Void && !varDecl->richType.isPointer()) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
            return false;
        }
        bool ctadAnalyzedInit = false;
        bool ctadAnalyzedValues = false;
        if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer() && !varDecl->richType.isReference) {
            auto sit = structs_.find(varDecl->richType.structName);
            if (sit == structs_.end() && !varDecl->richType.hasTemplateArgs && varDecl->richType.templateArgs.empty()
                && isClassTemplateName(varDecl->richType.structName, activeNamespaces_)) {
                // [ISO/IEC 14882:2024 §13.7.2.3] Perform class template argument deduction (CTAD).
                if (varDecl->initializer != nullptr) {
                    if (!analyzeExpr(varDecl->initializer)) {
                        return false;
                    }
                    ctadAnalyzedInit = true;
                    const std::string& tName = varDecl->richType.structName;
                    const Type& initT = varDecl->initializer->richType;
                    if (initT.base == BaseTypeKind::Struct
                        && (initT.structName.starts_with(tName + "<")
                            || initT.structName.find("::" + tName + "<") != std::string::npos)) {
                        varDecl->richType.structName = initT.structName;
                        varDecl->type = varDecl->richType.toTypeKind();
                    } else {
                        std::vector<Expr*> cArgs { varDecl->initializer };
                        if (auto* il = dynamic_cast<InitListExpr*>(varDecl->initializer)) {
                            cArgs = il->elements;
                        }
                        const std::string deducedClass = deduceClassTemplateArgs(tName, cArgs, activeNamespaces_);
                        if (!deducedClass.empty()) {
                            varDecl->richType.structName = deducedClass;
                            varDecl->type = varDecl->richType.toTypeKind();
                        }
                    }
                } else {
                    for (Expr* elem : varDecl->initValues) {
                        if (!analyzeExpr(elem)) {
                            return false;
                        }
                    }
                    ctadAnalyzedValues = true;
                    const std::string deducedClass = deduceClassTemplateArgs(
                        varDecl->richType.structName, varDecl->initValues, activeNamespaces_);
                    if (!deducedClass.empty()) {
                        varDecl->richType.structName = deducedClass;
                        varDecl->type = varDecl->richType.toTypeKind();
                    }
                }
                sit = structs_.find(varDecl->richType.structName);
            }
            if (sit == structs_.end()) {
                for (const TemplateDecl* td : templates_) {
                    if ((td->templatedStruct != nullptr || td->templatedAlias != nullptr)
                        && (td->qualifiedName == varDecl->richType.structName || td->name == varDecl->richType.structName)) {
                        // [ISO/IEC 14882:2024 §13.7.1] Reject unspecialized class/alias template as concrete variable type.
                        diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->richType.structName);
                        return false;
                    }
                }
            } else if (sit->second->isAbstract) {
                diagnostics_.emitError(DiagnosticId::AbstractClassInstantiation, varDecl->location, varDecl->richType.structName);
                return false;
            } else {
                // [ISO/IEC 14882:2024 §9.12.5] Warn when instantiating a [[deprecated]] class or derived wrapper.
                std::string depName;
                if (sit->second->isDeprecated) {
                    depName = sit->second->qualifiedName;
                } else {
                    for (const BaseClassSpec& bs : sit->second->bases) {
                        if (const auto bit = structs_.find(bs.baseName);
                            bit != structs_.end() && bit->second != nullptr && bit->second->isDeprecated) {
                            depName = bit->second->qualifiedName;
                            break;
                        }
                    }
                }
                if (!depName.empty()) {
                    diagnostics_.emit(
                        DiagnosticId::PreprocessorWarning,
                        DiagnosticSeverity::Warning,
                        varDecl->location,
                        "deprecated: " + depName);
                }
            }
        }
        bool preInsertedLambdaVar = false;
        if (varDecl->initializer != nullptr) {
            if (!varDecl->name.empty()
                && varDecl->richType.base != BaseTypeKind::Auto
                && dynamic_cast<const LambdaExpr*>(varDecl->initializer) != nullptr
                && !scopes_.back().contains(varDecl->name)) {
                // [ISO/IEC 14882:2024 §6.4.2/1] Point of declaration precedes initializer for recursive callable wrappers.
                scopes_.back().emplace(varDecl->name, varDecl->richType);
                preInsertedLambdaVar = true;
            }
            if (!ctadAnalyzedInit && !analyzeExpr(varDecl->initializer)) {
                return false;
            }
            if (varDecl->initializer->richType.base == BaseTypeKind::Void && !varDecl->initializer->richType.isPointer()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                return false;
            }
            if (!isCompatibleStructPtrInit(
                    varDecl->richType,
                    varDecl->initializer->richType,
                    [&](const std::string& d, const std::string& b) { return isDerivedFrom(d, b); })) {
                // [ISO/IEC 14882:2024 §7.3.12] Reject unrelated struct pointer conversion.
                diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                return false;
            }
            if (varDecl->richType.isPointer() && varDecl->initializer->richType.isPointer()
                && varDecl->richType.base == BaseTypeKind::Struct
                && varDecl->initializer->richType.base == BaseTypeKind::Struct
                && varDecl->richType.structName != varDecl->initializer->richType.structName) {
                uint64_t off = 0;
                bool ambig = false;
                AccessSpecifier baseAcc = AccessSpecifier::Public;
                if (!findBaseSubobjectOffset(
                        varDecl->initializer->richType.structName,
                        varDecl->richType.structName,
                        off,
                        ambig,
                        baseAcc)) {
                    diagnostics_.emitError(
                        ambig ? DiagnosticId::AmbiguousMember : DiagnosticId::TypeMismatch,
                        varDecl->location,
                        varDecl->name);
                    return false;
                }
                if (baseAcc == AccessSpecifier::Private && !isFriendOf(varDecl->initializer->richType.structName)) {
                    diagnostics_.emitError(DiagnosticId::AccessViolation, varDecl->location, varDecl->richType.structName);
                    return false;
                }
            }
            if (varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer()
                && !varDecl->richType.isReference) {
                const bool isGuaranteedCopyElision = !varDecl->initializer->isLValue
                    && !varDecl->initializer->richType.isReference
                    && varDecl->initializer->richType.base == BaseTypeKind::Struct
                    && !varDecl->initializer->richType.isPointer()
                    && varDecl->initializer->richType.structName == varDecl->richType.structName;
                const std::string ctorKey = varDecl->richType.structName + "::__ctor";
                if (!isGuaranteedCopyElision && overloads_.contains(ctorKey)) {
                    Type initArgT = varDecl->initializer->richType;
                    initArgT.isRvalueRef = !varDecl->initializer->isLValue;
                    bool ambiguous = false;
                    const FunctionSignature* ctorSig = resolveOverload(
                        ctorKey,
                        { initArgT },
                        false,
                        varDecl->location,
                        ambiguous);
                    if (ambiguous) {
                        return false;
                    }
                    if (ctorSig != nullptr && ctorSig->decl != nullptr && isExplicitConstructorOrOp(ctorSig->decl)) {
                        diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                        return false;
                    }
                    if (ctorSig != nullptr) {
                        if (!checkMemberAccess(ctorSig->decl->ownerStruct, ctorSig->decl->access, varDecl->location, ctorKey)) {
                            return false;
                        }
                        varDecl->resolvedDecl = ctorSig->decl;
                        if (!appendCtorDefaultArgs(varDecl->initValues, ctorSig->decl, 1u, varDecl->location)) {
                            return false;
                        }
                    } else if (varDecl->initializer->richType.structName != varDecl->richType.structName) {
                        bool converted = false;
                        // [ISO/IEC 14882:2024 §11.4.5] Include constructor templates in overload resolution.
                        bool hasTmplCtor = false;
                        for (const TemplateDecl* td : templates_) {
                            if (td != nullptr && td->templatedFunction != nullptr
                                && td->templatedFunction->isConstructor && td->qualifiedName == ctorKey) {
                                hasTmplCtor = true;
                                break;
                            }
                        }
                        if (hasTmplCtor) {
                            std::string ctorLookup = ctorKey;
                            std::vector<Expr*> initExprs { varDecl->initializer };
                            std::vector<FunctionDecl*> tmplCtorDecls;
                            bool tmplAmbig = false;
                            resolveFunctionTemplateCall(ctorLookup, { }, initExprs, tmplCtorDecls, tmplAmbig, varDecl->location, true);
                            if (tmplAmbig) {
                                return false;
                            }
                            if (!tmplCtorDecls.empty()) {
                                std::vector<OverloadCandidate> cands;
                                for (FunctionDecl* tcd : tmplCtorDecls) {
                                    if (tcd == nullptr || tcd->params.size() < 1 || isExplicitConstructorOrOp(tcd)) {
                                        continue;
                                    }
                                    OverloadCandidate c;
                                    c.decl = tcd;
                                    c.isTemplateInstantiation = true;
                                    c.resolvedKey = tcd->qualifiedName;
                                    c.icsList.push_back(buildICS(varDecl->initializer, initArgT, tcd->params[0].richType, true, false, true));
                                    cands.push_back(std::move(c));
                                }
                                bool cAmbig = false;
                                const OverloadCandidate* win = resolveOverloadCandidates(cands, false, varDecl->location, cAmbig);
                                if (cAmbig) {
                                    return false;
                                }
                                if (win != nullptr && win->decl != nullptr) {
                                    if (!checkMemberAccess(win->decl->ownerStruct, win->decl->access, varDecl->location, ctorKey)) {
                                        return false;
                                    }
                                    varDecl->resolvedDecl = win->decl;
                                    if (!appendCtorDefaultArgs(varDecl->initValues, win->decl, 1u, varDecl->location)) {
                                        return false;
                                    }
                                    converted = true;
                                }
                            }
                        }
                        if (!converted && varDecl->initializer->richType.base == BaseTypeKind::Struct
                            && !varDecl->initializer->richType.isPointer()) {
                            // [ISO/IEC 14882:2024 §11.4.8.3] User-defined conversion function during initialization.
                            const ImplicitConversionSequence convIcs = buildICS(
                                varDecl->initializer,
                                varDecl->initializer->richType,
                                varDecl->richType,
                                true,
                                false,
                                false);
                            if (convIcs.isValid() && convIcs.rank == ConversionRank::UserDefined
                                && convIcs.userConvDecl != nullptr && !convIcs.isUserConvCtor) {
                                auto memOwned = std::make_unique<MemberExpr>();
                                memOwned->location = varDecl->initializer->location;
                                memOwned->base = varDecl->initializer;
                                memOwned->memberName = convIcs.userConvDecl->name;
                                memOwned->isArrow = false;
                                MemberExpr* memRaw = memOwned.get();
                                tu_->synthesizedNodes.push_back(std::move(memOwned));

                                auto convCall = std::make_unique<CallExpr>();
                                convCall->location = varDecl->initializer->location;
                                convCall->callee = convIcs.userConvDecl->name;
                                convCall->calleeExpr = memRaw;
                                convCall->resolvedDecl = convIcs.userConvDecl;
                                convCall->resolvedCallee = convIcs.userConvDecl->qualifiedName;
                                convCall->richType = convIcs.userConvDecl->returnRichType;
                                convCall->inferredType = convIcs.userConvDecl->returnRichType.toTypeKind();
                                varDecl->initializer = convCall.get();
                                tu_->synthesizedNodes.push_back(std::move(convCall));
                                converted = true;
                            }
                        }
                        if (!converted) {
                            diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                            return false;
                        }
                    }
                }
            } else if (!varDecl->richType.isPointer() && !varDecl->richType.isReference
                && varDecl->initializer->richType.base == BaseTypeKind::Struct
                && !varDecl->initializer->richType.isPointer()) {
                const ImplicitConversionSequence convIcs = buildICS(
                    varDecl->initializer,
                    varDecl->initializer->richType,
                    varDecl->richType,
                    true,
                    false,
                    false);
                if (convIcs.isValid() && convIcs.rank == ConversionRank::UserDefined
                    && convIcs.userConvDecl != nullptr && !convIcs.isUserConvCtor) {
                    auto memOwned = std::make_unique<MemberExpr>();
                    memOwned->location = varDecl->initializer->location;
                    memOwned->base = varDecl->initializer;
                    memOwned->memberName = convIcs.userConvDecl->name;
                    memOwned->isArrow = false;
                    MemberExpr* memRaw = memOwned.get();
                    tu_->synthesizedNodes.push_back(std::move(memOwned));

                    auto convCall = std::make_unique<CallExpr>();
                    convCall->location = varDecl->initializer->location;
                    convCall->callee = convIcs.userConvDecl->name;
                    convCall->calleeExpr = memRaw;
                    convCall->resolvedDecl = convIcs.userConvDecl;
                    convCall->resolvedCallee = convIcs.userConvDecl->qualifiedName;
                    convCall->richType = convIcs.userConvDecl->returnRichType;
                    convCall->inferredType = convIcs.userConvDecl->returnRichType.toTypeKind();
                    varDecl->initializer = convCall.get();
                    tu_->synthesizedNodes.push_back(std::move(convCall));
                } else {
                    // [ISO/IEC 14882:2024 §9.4.1] Reject copy-initialization from struct without non-explicit conversion.
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                    return false;
                }
            }
            resolveOverloadedFunctionAddress(varDecl->initializer, varDecl->richType);
        }
        if (varDecl->isConstexpr && varDecl->isConstinit) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
            return false;
        }
        if (varDecl->isConstinit && !varDecl->isStatic && !varDecl->isThreadLocal) {
            diagnostics_.emitError(DiagnosticId::ConstEvalRequired, varDecl->location, varDecl->name);
            return false;
        }
        if (!ctadAnalyzedValues) {
            for (Expr* elem : varDecl->initValues) {
                if (!analyzeExpr(elem)) {
                    return false;
                }
            }
        }
        if (varDecl->hasBraceInit && varDecl->initValues.size() == 1
            && !varDecl->richType.isPointer() && !varDecl->richType.isReference
            && !varDecl->richType.isArray() && varDecl->richType.isIntegral()) {
            // [ISO/IEC 14882:2024 §9.4.5] Reject narrowing conversions in list-initialization.
            Expr* initExpr = varDecl->initValues[0];
            if (initExpr != nullptr) {
                const Type& initT = initExpr->richType;
                if (initT.isFloatingPoint()) {
                    diagnostics_.emitError(DiagnosticId::NarrowingConversion, initExpr->location, varDecl->name);
                    return false;
                }
                if (varDecl->richType.isUnsigned() && initT.isIntegral() && !initT.isUnsigned()) {
                    int64_t constVal = 0;
                    const bool isConstInt = initExpr->hasConstValue
                        ? (constVal = initExpr->constValue, true)
                        : evalConstExpr(initExpr, constVal);
                    if (isConstInt && constVal < 0) {
                        diagnostics_.emitError(DiagnosticId::NarrowingConversion, initExpr->location, varDecl->name);
                        return false;
                    }
                }
            }
        }
        if (!varDecl->initValues.empty() && !varDecl->richType.isPointer() && !varDecl->richType.isReference) {
            // [ISO/IEC 14882:2024 §9.4.2] Copy-initialize aggregate and array elements using the shared coercion helper.
            if (varDecl->richType.isArray()) {
                Type elemT = varDecl->richType;
                elemT.arrayLength = 0;
                elemT.isConst = false;
                elemT.canonicalType = QualType { };
                for (Expr*& elem : varDecl->initValues) {
                    if (!coerceAggregateElem(elem, elemT)) {
                        return false;
                    }
                }
            } else if (varDecl->richType.base == BaseTypeKind::Struct
                && !overloads_.contains(varDecl->richType.structName + "::__ctor")) {
                const auto sit = structs_.find(varDecl->richType.structName);
                if (sit != structs_.end() && sit->second != nullptr) {
                    const StructDecl* sd = sit->second;
                    for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                        const StructField* fPtr = nullptr;
                        if (i < varDecl->initDesignators.size() && !varDecl->initDesignators[i].empty()) {
                            for (const StructField& f : sd->fields) {
                                if (f.name == varDecl->initDesignators[i]) {
                                    fPtr = &f;
                                    break;
                                }
                            }
                        } else if (i < sd->fields.size()) {
                            fPtr = &sd->fields[i];
                        }
                        if (fPtr != nullptr && varDecl->initValues[i] != nullptr) {
                            if (!coerceAggregateElem(varDecl->initValues[i], fPtr->type)) {
                                return false;
                            }
                        }
                    }
                }
            }
        }
        if (!varDecl->richType.isArray() && varDecl->richType.base == BaseTypeKind::Struct && !varDecl->richType.isPointer()
            && !varDecl->richType.isReference && !varDecl->initValues.empty()) {
            const std::string ctorKey = varDecl->richType.structName + "::__ctor";
            if (overloads_.contains(ctorKey)) {
                // [ISO/IEC 14882:2024 §12.2.4.1.5] List-initialization prefers std::initializer_list constructors.
                bool handledInitList = false;
                if (varDecl->hasBraceInit) {
                    const auto ovIt = overloads_.find(ctorKey);
                    for (const FunctionSignature& sig : ovIt->second) {
                        if (sig.decl == nullptr || sig.paramTypes.size() != 1u) {
                            continue;
                        }
                        const Type& p0 = sig.paramTypes[0];
                        if (p0.base == BaseTypeKind::Struct && !p0.isPointer()
                            && p0.structName.rfind("std::initializer_list", 0) == 0) {
                            auto ilOwned = std::make_unique<InitListExpr>();
                            ilOwned->location = varDecl->location;
                            ilOwned->elements = varDecl->initValues;
                            InitListExpr* ilRaw = ilOwned.get();
                            const ImplicitConversionSequence ilIcs = buildICS(ilRaw, ilRaw->richType, p0, false, false, false);
                            if (ilIcs.isValid() && ilIcs.isInitListParam) {
                                ilRaw->richType = p0;
                                ilRaw->inferredType = p0.toTypeKind();
                                varDecl->resolvedDecl = sig.decl;
                                varDecl->initValues.clear();
                                varDecl->initValues.push_back(ilRaw);
                                tu_->synthesizedNodes.push_back(std::move(ilOwned));
                                if (!appendCtorDefaultArgs(varDecl->initValues, sig.decl, 1u, varDecl->location)) {
                                    return false;
                                }
                                handledInitList = true;
                                break;
                            }
                        }
                    }
                }
                if (!handledInitList) {
                    std::vector<Type> ctorArgs;
                    ctorArgs.reserve(varDecl->initValues.size());
                    for (const Expr* elem : varDecl->initValues) {
                        Type et = elem->richType;
                        et.isRvalueRef = !elem->isLValue;
                        ctorArgs.push_back(std::move(et));
                    }
                    bool ambiguous = false;
                    const FunctionSignature* ctorSig = resolveOverload(ctorKey, ctorArgs, false, varDecl->location, ambiguous);
                    if (ambiguous) {
                        return false;
                    }
                    if (ctorSig == nullptr) {
                        bool handledDirect = false;
                        // [ISO/IEC 14882:2024 §11.4.5] Include constructor templates in overload resolution.
                        bool hasTmplCtor = false;
                        for (const TemplateDecl* td : templates_) {
                            if (td != nullptr && td->templatedFunction != nullptr
                                && td->templatedFunction->isConstructor && td->qualifiedName == ctorKey) {
                                hasTmplCtor = true;
                                break;
                            }
                        }
                        if (hasTmplCtor) {
                            std::string ctorLookup = ctorKey;
                            std::vector<FunctionDecl*> tmplCtorDecls;
                            bool tmplAmbig = false;
                            resolveFunctionTemplateCall(ctorLookup, { }, varDecl->initValues, tmplCtorDecls, tmplAmbig, varDecl->location, true);
                            if (tmplAmbig) {
                                return false;
                            }
                            if (!tmplCtorDecls.empty()) {
                                std::vector<OverloadCandidate> cands;
                                for (FunctionDecl* tcd : tmplCtorDecls) {
                                    if (tcd == nullptr || tcd->params.size() < varDecl->initValues.size()) {
                                        continue;
                                    }
                                    OverloadCandidate c;
                                    c.decl = tcd;
                                    c.isTemplateInstantiation = true;
                                    c.resolvedKey = tcd->qualifiedName;
                                    for (size_t i = 0; i < varDecl->initValues.size(); ++i) {
                                        c.icsList.push_back(buildICS(varDecl->initValues[i], ctorArgs[i], tcd->params[i].richType, true, true, true));
                                    }
                                    cands.push_back(std::move(c));
                                }
                                bool cAmbig = false;
                                const OverloadCandidate* win = resolveOverloadCandidates(cands, false, varDecl->location, cAmbig);
                                if (cAmbig) {
                                    return false;
                                }
                                if (win != nullptr && win->decl != nullptr) {
                                    if (!checkMemberAccess(win->decl->ownerStruct, win->decl->access, varDecl->location, ctorKey)) {
                                        return false;
                                    }
                                    varDecl->resolvedDecl = win->decl;
                                    const size_t origInitCount = varDecl->initValues.size();
                                    for (size_t ai = 0; ai < origInitCount && ai < win->decl->params.size(); ++ai) {
                                        if (!materializeOperandConversion(varDecl->initValues[ai], win->decl->params[ai].richType, win->decl->isTemplateInstantiation)) {
                                            return false;
                                        }
                                    }
                                    if (!appendCtorDefaultArgs(varDecl->initValues, win->decl, origInitCount, varDecl->location)) {
                                        return false;
                                    }
                                    handledDirect = true;
                                }
                            }
                        }
                        if (!handledDirect && varDecl->initValues.size() == 1
                            && varDecl->initValues[0]->richType.base == BaseTypeKind::Struct
                            && !varDecl->initValues[0]->richType.isPointer()) {
                            if (varDecl->initValues[0]->richType.structName == varDecl->richType.structName) {
                                varDecl->initializer = varDecl->initValues[0];
                                varDecl->initValues.clear();
                                handledDirect = true;
                            } else {
                                // [ISO/IEC 14882:2024 §11.4.8.3] User-defined conversion function during initialization.
                                const ImplicitConversionSequence convIcs = buildICS(
                                    varDecl->initValues[0],
                                    varDecl->initValues[0]->richType,
                                    varDecl->richType,
                                    true,
                                    true,
                                    false);
                                if (convIcs.isValid() && convIcs.rank == ConversionRank::UserDefined
                                    && convIcs.userConvDecl != nullptr && !convIcs.isUserConvCtor) {
                                    auto memOwned = std::make_unique<MemberExpr>();
                                    memOwned->location = varDecl->initValues[0]->location;
                                    memOwned->base = varDecl->initValues[0];
                                    memOwned->memberName = convIcs.userConvDecl->name;
                                    memOwned->isArrow = false;
                                    MemberExpr* memRaw = memOwned.get();
                                    tu_->synthesizedNodes.push_back(std::move(memOwned));

                                    auto convCall = std::make_unique<CallExpr>();
                                    convCall->location = varDecl->initValues[0]->location;
                                    convCall->callee = convIcs.userConvDecl->name;
                                    convCall->calleeExpr = memRaw;
                                    convCall->resolvedDecl = convIcs.userConvDecl;
                                    convCall->resolvedCallee = convIcs.userConvDecl->qualifiedName;
                                    convCall->richType = convIcs.userConvDecl->returnRichType;
                                    convCall->inferredType = convIcs.userConvDecl->returnRichType.toTypeKind();
                                    varDecl->initializer = convCall.get();
                                    varDecl->initValues.clear();
                                    tu_->synthesizedNodes.push_back(std::move(convCall));
                                    handledDirect = true;
                                }
                            }
                        }
                        if (!handledDirect) {
                            diagnostics_.emitError(DiagnosticId::TypeMismatch, varDecl->location, varDecl->name);
                            return false;
                        }
                    } else {
                        if (!checkMemberAccess(ctorSig->decl->ownerStruct, ctorSig->decl->access, varDecl->location, ctorKey)) {
                            return false;
                        }
                        varDecl->resolvedDecl = ctorSig->decl;
                        const size_t origInitCount = varDecl->initValues.size();
                        for (size_t ai = 0; ai < origInitCount && ai < ctorSig->decl->params.size(); ++ai) {
                            if (!materializeOperandConversion(varDecl->initValues[ai], ctorSig->decl->params[ai].richType, ctorSig->decl->isTemplateInstantiation)) {
                                return false;
                            }
                        }
                        if (!appendCtorDefaultArgs(varDecl->initValues, ctorSig->decl, origInitCount, varDecl->location)) {
                            return false;
                        }
                    }
                }
            }
        }
        if (varDecl->isConstexpr || varDecl->isConstinit) {
            APValue initAP;
            if (!evalConstVarInit(
                    varDecl->richType,
                    varDecl->initializer,
                    varDecl->initValues,
                    varDecl->resolvedDecl,
                    initAP,
                    varDecl->isConstinit && !varDecl->isConstexpr)) {
                diagnostics_.emitError(DiagnosticId::ConstEvalRequired, varDecl->location, varDecl->name);
                return false;
            }
            if (varDecl->isConstexpr
                || (varDecl->richType.isConst && (varDecl->richType.isIntegral() || varDecl->richType.base == BaseTypeKind::Enum))) {
                // [ISO/IEC 14882:2024 §7.7 / §9.2.7] Mutable static constinit locals are not usable in constant expressions.
                if (localConstValues_.empty()) {
                    localConstValues_.emplace_back();
                }
                localConstValues_.back()[varDecl->name] = initAP;
            }
            if (varDecl->isConstexpr && varDecl->initializer != nullptr) {
                if (varDecl->richType.isIntegral() && initAP.kind == APValueKind::Int) {
                    auto folded = std::make_unique<IntLiteralExpr>();
                    folded->location = varDecl->initializer->location;
                    folded->value = initAP.intVal;
                    folded->richType = varDecl->richType;
                    folded->inferredType = varDecl->richType.toTypeKind();
                    folded->is64Bit = (varDecl->richType.scalarSizeBytes() == 8);
                    folded->isUnsigned = varDecl->richType.isUnsigned();
                    varDecl->initializer = folded.get();
                    tu_->synthesizedNodes.push_back(std::move(folded));
                } else if (varDecl->richType.isFloatingPoint() && initAP.kind == APValueKind::Float) {
                    auto folded = std::make_unique<FloatLiteralExpr>();
                    folded->location = varDecl->initializer->location;
                    folded->value = initAP.floatVal;
                    folded->isFloat32 = initAP.isFloat32;
                    folded->richType = varDecl->richType;
                    folded->inferredType = varDecl->richType.toTypeKind();
                    varDecl->initializer = folded.get();
                    tu_->synthesizedNodes.push_back(std::move(folded));
                }
            }
        } else if (varDecl->initializer != nullptr && varDecl->richType.isConst && varDecl->richType.isIntegral()) {
            int64_t val = 0;
            if (evalConstExpr(varDecl->initializer, val)) {
                if (localConstValues_.empty()) {
                    localConstValues_.emplace_back();
                }
                bool isUns = varDecl->richType.isUnsigned();
                uint8_t bits = static_cast<uint8_t>(varDecl->richType.scalarSizeBytes() * 8);
                localConstValues_.back()[varDecl->name] = APValue::makeInt(val, isUns, bits == 0 ? 32 : bits, varDecl->richType);
            }
        }
        if (!preInsertedLambdaVar && !scopes_.back().emplace(varDecl->name, varDecl->richType).second) {
            diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, varDecl->location, varDecl->name);
            return false;
        }
        return true;
    }

    if (auto* ret = dynamic_cast<ReturnStmt*>(stmt)) {
        if (activeFuncDecl_ != nullptr && activeFuncDecl_->isCoroutine) {
            // [ISO/IEC 14882:2024 §9.5.4] A return statement is ill-formed inside a coroutine.
            diagnostics_.emitError(DiagnosticId::InvalidCoroutine, ret->location, "return in coroutine");
            return false;
        }
        const bool autoReturn = (expectedReturn.base == BaseTypeKind::Auto && expectedReturn.pointerDepth == 0);
        const bool voidReturn = (expectedReturn.base == BaseTypeKind::Void && expectedReturn.pointerDepth == 0);
        if (autoReturn) {
            if (ret->value == nullptr) {
                if (activeDeducedReturn_ != nullptr && activeDeducedReturn_->base == BaseTypeKind::Auto) {
                    *activeDeducedReturn_ = Type::fromTypeKind(TypeKind::Void);
                }
            } else {
                if (!analyzeExpr(ret->value)) {
                    return false;
                }
                if (activeDeducedReturn_ != nullptr && activeDeducedReturn_->base == BaseTypeKind::Auto) {
                    Type deduced = ret->value->richType;
                    if (expectedReturn.isReference) {
                        // [ISO/IEC 14882:2024 §9.2.9.6] Preserve reference and const qualification for auto& / auto&&.
                        deduced.isReference = true;
                        deduced.isRvalueRef = expectedReturn.isRvalueRef && !ret->value->isLValue;
                        deduced.isConst = expectedReturn.isConst || ret->value->richType.isConst;
                    } else {
                        deduced.isReference = false;
                        deduced.isRvalueRef = false;
                        deduced.isConst = false;
                    }
                    *activeDeducedReturn_ = deduced;
                }
            }
        } else if (voidReturn) {
            if (ret->value != nullptr) {
                // [ISO/IEC 14882:2024 §8.7.4/2] Permit returning a void expression from a void function.
                if (!analyzeExpr(ret->value)) {
                    return false;
                }
                if (ret->value->richType.base != BaseTypeKind::Void || ret->value->richType.isPointer()) {
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, ret->location, "void return");
                    return false;
                }
            }
        } else {
            if (auto* initList = dynamic_cast<InitListExpr*>(ret->value); initList != nullptr && initList->typeName.empty()) {
                initList->richType = expectedReturn;
                initList->inferredType = expectedReturn.toTypeKind();
            }
            if (ret->value == nullptr || !analyzeExpr(ret->value)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, ret->location, "return value");
                return false;
            }
            resolveOverloadedFunctionAddress(ret->value, expectedReturn);
            if (!expectedReturn.isReference && dynamic_cast<InitListExpr*>(ret->value) != nullptr) {
                if (!coerceAggregateElem(ret->value, expectedReturn)) {
                    return false;
                }
            }
            if (ret->value->richType.base == BaseTypeKind::Void && ret->value->richType.pointerDepth == 0) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, ret->location, "void return value");
                return false;
            }
            if (!expectedReturn.isPointer() && !expectedReturn.isReference
                && expectedReturn.base == BaseTypeKind::Struct
                && (ret->value->richType.base != BaseTypeKind::Struct
                    || ret->value->richType.structName != expectedReturn.structName)) {
                const std::string ctorKey = expectedReturn.structName + "::__ctor";
                if (overloads_.contains(ctorKey)) {
                    Type retArgT = ret->value->richType;
                    // [ISO/IEC 14882:2024 §11.9.5.3] P2266R1 implicit move treats returned local id-expression as xvalue.
                    const bool isLocalIdReturn = (dynamic_cast<const DeclRefExpr*>(ret->value) != nullptr
                        && !ret->value->richType.isReference
                        && !ret->value->richType.isConst);
                    if (!ret->value->isLValue || isLocalIdReturn) {
                        retArgT.isRvalueRef = true;
                    }
                    bool ambiguous = false;
                    const FunctionSignature* ctorSig = resolveOverload(
                        ctorKey,
                        { retArgT },
                        false,
                        ret->location,
                        ambiguous);
                    if (ambiguous) {
                        return false;
                    }
                    if (ctorSig != nullptr) {
                        if (ctorSig->decl != nullptr && isExplicitConstructorOrOp(ctorSig->decl)) {
                            diagnostics_.emitError(DiagnosticId::TypeMismatch, ret->location, "explicit constructor");
                            return false;
                        }
                        auto convOwned = std::make_unique<CallExpr>();
                        convOwned->location = ret->value->location;
                        convOwned->callee = expectedReturn.structName;
                        convOwned->args.push_back(ret->value);
                        convOwned->resolvedDecl = ctorSig->decl;
                        convOwned->resolvedCallee = ctorKey;
                        convOwned->richType = expectedReturn;
                        convOwned->inferredType = TypeKind::Int64;
                        ret->value = convOwned.get();
                        tu_->synthesizedNodes.push_back(std::move(convOwned));
                    }
                }
            }
        }
        outAlwaysReturns = true;
        return true;
    }

    if (auto* coRet = dynamic_cast<CoReturnStmt*>(stmt)) {
        if (activeFuncDecl_ == nullptr) {
            diagnostics_.emitError(DiagnosticId::InvalidCoroutine, coRet->location, "coroutine outside function");
            return false;
        }
        if (coRet->value != nullptr && !analyzeExpr(coRet->value)) {
            return false;
        }
        outAlwaysReturns = true;
        return true;
    }

    if (auto* exprStmt = dynamic_cast<ExprStmt*>(stmt)) {
        if (!analyzeExpr(exprStmt->expr)) {
            return false;
        }
        if (const auto* call = dynamic_cast<const CallExpr*>(exprStmt->expr); call != nullptr) {
            if ((call->resolvedDecl != nullptr && call->resolvedDecl->isNoReturn)
                || call->resolvedCallee == "__builtin_unreachable"
                || call->callee == "__builtin_abort") {
                outAlwaysReturns = true;
            }
            // [ISO/IEC 14882:2024 §9.12.9] Warn when discarding a [[nodiscard]] function or type result.
            bool isNoDiscard = (call->resolvedDecl != nullptr && call->resolvedDecl->isNoDiscard);
            if (!isNoDiscard && call->richType.base == BaseTypeKind::Struct
                && !call->richType.isPointer() && !call->richType.isReference) {
                if (const auto sit = structs_.find(call->richType.structName);
                    sit != structs_.end() && sit->second != nullptr && sit->second->isNoDiscard) {
                    isNoDiscard = true;
                }
            }
            if (isNoDiscard) {
                diagnostics_.emit(
                    DiagnosticId::PreprocessorWarning,
                    DiagnosticSeverity::Warning,
                    call->location,
                    "nodiscard return value discarded");
            }
        }
        return true;
    }

    if (auto* ifStmt = dynamic_cast<IfStmt*>(stmt)) {
        if (ifStmt->init != nullptr) {
            scopes_.emplace_back();
            blockUsings_.emplace_back();
            bool dummyRet = false;
            if (!analyzeStmt(ifStmt->init, expectedReturn, dummyRet)) {
                blockUsings_.pop_back();
                scopes_.pop_back();
                return false;
            }
        }
        if (!analyzeExpr(ifStmt->condition) || !convertToBoolIfStruct(ifStmt->condition)
            || !isScalarOrPointer(ifStmt->condition->richType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, ifStmt->location, "if condition");
            if (ifStmt->init != nullptr) {
                blockUsings_.pop_back();
                scopes_.pop_back();
            }
            return false;
        }
        if (ifStmt->isConstexpr) {
            int64_t condVal = 0;
            if (!evalConstExpr(ifStmt->condition, condVal)) {
                diagnostics_.emitError(DiagnosticId::ConstEvalRequired, ifStmt->condition->location, "if constexpr condition");
                if (ifStmt->init != nullptr) {
                    blockUsings_.pop_back();
                    scopes_.pop_back();
                }
                return false;
            }
            ifStmt->condition->hasConstValue = true;
            ifStmt->condition->constValue = condVal;
            bool branchRet = false;
            bool ok = true;
            if (condVal != 0) {
                ok = analyzeStmt(ifStmt->thenBranch, expectedReturn, branchRet);
            } else if (ifStmt->elseBranch != nullptr) {
                ok = analyzeStmt(ifStmt->elseBranch, expectedReturn, branchRet);
            }
            if (ifStmt->init != nullptr) {
                blockUsings_.pop_back();
                scopes_.pop_back();
            }
            outAlwaysReturns = branchRet;
            return ok;
        }
        bool thenReturns = false;
        if (!analyzeStmt(ifStmt->thenBranch, expectedReturn, thenReturns)) {
            if (ifStmt->init != nullptr) {
                blockUsings_.pop_back();
                scopes_.pop_back();
            }
            return false;
        }
        bool elseReturns = false;
        if (ifStmt->elseBranch != nullptr) {
            if (!analyzeStmt(ifStmt->elseBranch, expectedReturn, elseReturns)) {
                if (ifStmt->init != nullptr) {
                    blockUsings_.pop_back();
                    scopes_.pop_back();
                }
                return false;
            }
        }
        if (ifStmt->init != nullptr) {
            blockUsings_.pop_back();
            scopes_.pop_back();
        }
        outAlwaysReturns = thenReturns && elseReturns;
        return true;
    }

    if (auto* ws = dynamic_cast<WhileStmt*>(stmt)) {
        if (!analyzeExpr(ws->condition) || !convertToBoolIfStruct(ws->condition)
            || !isScalarOrPointer(ws->condition->richType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, ws->location, "while condition");
            return false;
        }
        ++loopDepth_;
        bool bodyReturns = false;
        const bool ok = analyzeStmt(ws->body, expectedReturn, bodyReturns);
        --loopDepth_;
        if (ok) {
            bool isInf = false;
            if (const auto* bl = dynamic_cast<const BoolLiteralExpr*>(ws->condition)) {
                isInf = bl->value;
            } else if (const auto* il = dynamic_cast<const IntLiteralExpr*>(ws->condition)) {
                isInf = (il->value != 0);
            }
            if (isInf) {
                auto hasDirectBreak = [](auto& self, const Stmt* st) -> bool {
                    if (st == nullptr) {
                        return false;
                    }
                    if (dynamic_cast<const BreakStmt*>(st) != nullptr) {
                        return true;
                    }
                    if (dynamic_cast<const WhileStmt*>(st) != nullptr
                        || dynamic_cast<const ForStmt*>(st) != nullptr
                        || dynamic_cast<const DoWhileStmt*>(st) != nullptr
                        || dynamic_cast<const RangeForStmt*>(st) != nullptr
                        || dynamic_cast<const SwitchStmt*>(st) != nullptr) {
                        return false;
                    }
                    if (const auto* blk = dynamic_cast<const CompoundStmt*>(st)) {
                        for (const Stmt* c : blk->statements) {
                            if (self(self, c)) {
                                return true;
                            }
                        }
                        return false;
                    }
                    if (const auto* ifs = dynamic_cast<const IfStmt*>(st)) {
                        return self(self, ifs->thenBranch) || self(self, ifs->elseBranch);
                    }
                    if (const auto* ls = dynamic_cast<const LabelStmt*>(st)) {
                        return self(self, ls->stmt);
                    }
                    return false;
                };
                if (!hasDirectBreak(hasDirectBreak, ws->body)) {
                    outAlwaysReturns = true;
                }
            }
        }
        return ok;
    }

    if (auto* fs = dynamic_cast<ForStmt*>(stmt)) {
        scopes_.emplace_back();
        blockUsings_.emplace_back();
        if (fs->init != nullptr) {
            bool dummyRet = false;
            if (!analyzeStmt(fs->init, expectedReturn, dummyRet)) {
                blockUsings_.pop_back();
                scopes_.pop_back();
                return false;
            }
        }
        if (fs->condition != nullptr) {
            if (!analyzeExpr(fs->condition) || !convertToBoolIfStruct(fs->condition)
                || !isScalarOrPointer(fs->condition->richType)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, fs->location, "for condition");
                blockUsings_.pop_back();
                scopes_.pop_back();
                return false;
            }
        }
        if (fs->increment != nullptr && !analyzeExpr(fs->increment)) {
            blockUsings_.pop_back();
            scopes_.pop_back();
            return false;
        }
        ++loopDepth_;
        bool bodyReturns = false;
        const bool ok = analyzeStmt(fs->body, expectedReturn, bodyReturns);
        --loopDepth_;
        blockUsings_.pop_back();
        scopes_.pop_back();
        // [ISO/IEC 14882:2024 §8.6.4] for (;;) without a direct break never falls through.
        if (ok && fs->condition == nullptr) {
            auto hasDirectBreak = [](auto& self, const Stmt* st) -> bool {
                if (st == nullptr) {
                    return false;
                }
                if (dynamic_cast<const BreakStmt*>(st) != nullptr) {
                    return true;
                }
                if (dynamic_cast<const WhileStmt*>(st) != nullptr
                    || dynamic_cast<const ForStmt*>(st) != nullptr
                    || dynamic_cast<const DoWhileStmt*>(st) != nullptr
                    || dynamic_cast<const RangeForStmt*>(st) != nullptr
                    || dynamic_cast<const SwitchStmt*>(st) != nullptr) {
                    return false;
                }
                if (const auto* blk = dynamic_cast<const CompoundStmt*>(st)) {
                    for (const Stmt* c : blk->statements) {
                        if (self(self, c)) {
                            return true;
                        }
                    }
                    return false;
                }
                if (const auto* ifs = dynamic_cast<const IfStmt*>(st)) {
                    return self(self, ifs->thenBranch) || self(self, ifs->elseBranch);
                }
                if (const auto* ls = dynamic_cast<const LabelStmt*>(st)) {
                    return self(self, ls->stmt);
                }
                return false;
            };
            if (!hasDirectBreak(hasDirectBreak, fs->body)) {
                outAlwaysReturns = true;
            }
        }
        return ok;
    }

    if (auto* bs = dynamic_cast<BreakStmt*>(stmt)) {
        if (loopDepth_ <= 0 && switchDepth_ <= 0) {
            diagnostics_.emitError(DiagnosticId::VerifierFailure, bs->location, "break outside loop or switch");
            return false;
        }
        return true;
    }

    if (auto* cs = dynamic_cast<ContinueStmt*>(stmt)) {
        if (loopDepth_ <= 0) {
            diagnostics_.emitError(DiagnosticId::VerifierFailure, cs->location, "continue outside loop");
            return false;
        }
        return true;
    }

    if (auto* dw = dynamic_cast<DoWhileStmt*>(stmt)) {
        ++loopDepth_;
        bool bodyReturns = false;
        const bool ok = analyzeStmt(dw->body, expectedReturn, bodyReturns);
        --loopDepth_;
        if (!ok) {
            return false;
        }
        if (!analyzeExpr(dw->condition) || !convertToBoolIfStruct(dw->condition)
            || !isScalarOrPointer(dw->condition->richType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, dw->location, "do-while condition");
            return false;
        }
        return true;
    }

    if (auto* sw = dynamic_cast<SwitchStmt*>(stmt)) {
        struct SwitchScopeGuard {
            std::vector<std::unordered_map<std::string, Type>>& scopes;
            std::vector<std::vector<const UsingDecl*>>& usings;
            int& depth;
            bool hasInit;
            bool bodyActive { false };
            ~SwitchScopeGuard()
            {
                if (bodyActive) {
                    --depth;
                    usings.pop_back();
                    scopes.pop_back();
                }
                if (hasInit) {
                    usings.pop_back();
                    scopes.pop_back();
                }
            }
        } swGuard { scopes_, blockUsings_, switchDepth_, sw->init != nullptr };
        if (sw->init != nullptr) {
            scopes_.emplace_back();
            blockUsings_.emplace_back();
            bool dummyRet = false;
            if (!analyzeStmt(sw->init, expectedReturn, dummyRet)) {
                return false;
            }
        }
        if (!analyzeExpr(sw->condition)) {
            return false;
        }
        // [ISO/IEC 14882:2024 §8.5.3] Apply lvalue-to-rvalue conversion when checking switch condition type.
        Type condT = sw->condition->richType;
        condT.isReference = false;
        condT.isRvalueRef = false;
        if (!condT.isIntegral() && condT.base != BaseTypeKind::Enum) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, sw->location, "switch condition");
            return false;
        }
        std::unordered_set<int64_t> seenCases;
        bool seenDefault = false;
        bool hasDirectBreak = false;
        auto stmtHasDirectBreak = [](auto& self, const Stmt* st) -> bool {
            if (st == nullptr) {
                return false;
            }
            if (dynamic_cast<const BreakStmt*>(st) != nullptr) {
                return true;
            }
            if (dynamic_cast<const WhileStmt*>(st) != nullptr
                || dynamic_cast<const ForStmt*>(st) != nullptr
                || dynamic_cast<const DoWhileStmt*>(st) != nullptr
                || dynamic_cast<const RangeForStmt*>(st) != nullptr
                || dynamic_cast<const SwitchStmt*>(st) != nullptr) {
                return false;
            }
            if (const auto* blk = dynamic_cast<const CompoundStmt*>(st)) {
                for (const Stmt* c : blk->statements) {
                    if (self(self, c)) {
                        return true;
                    }
                }
                return false;
            }
            if (const auto* ifs = dynamic_cast<const IfStmt*>(st)) {
                return self(self, ifs->thenBranch) || self(self, ifs->elseBranch);
            }
            if (const auto* ls = dynamic_cast<const LabelStmt*>(st)) {
                return self(self, ls->stmt);
            }
            return false;
        };
        std::vector<bool> caseHasBody;
        std::vector<bool> caseAlwaysRet;
        ++switchDepth_;
        scopes_.emplace_back();
        blockUsings_.emplace_back();
        swGuard.bodyActive = true;

        // [ISO/IEC 14882:2024 §8.8] Reject switch cases that bypass non-vacuous initialization.
        bool seenNonVacuousDecl = false;
        std::string bypassedName;
        auto recordDirectDecl = [&](const Stmt* s) {
            const Stmt* cur = s;
            while (const auto* ls = dynamic_cast<const LabelStmt*>(cur)) {
                cur = ls->stmt;
            }
            if (const auto* vd = dynamic_cast<const VarDeclStmt*>(cur)) {
                if (varDeclHasNonVacuousInit(vd)) {
                    seenNonVacuousDecl = true;
                    bypassedName = vd->name;
                }
            } else if (const auto* sb = dynamic_cast<const StructuredBindingStmt*>(cur)) {
                seenNonVacuousDecl = true;
                bypassedName = sb->names.empty() ? "binding" : sb->names[0];
            }
        };
        for (Stmt* leading : sw->leadingStmts) {
            bool leadingRet = false;
            if (!analyzeStmt(leading, expectedReturn, leadingRet)) {
                return false;
            }
            recordDirectDecl(leading);
        }

        for (SwitchCase& sc : sw->cases) {
            if (seenNonVacuousDecl) {
                diagnostics_.emitError(DiagnosticId::VerifierFailure, sw->location, "switch case bypasses initialization of " + bypassedName);
                return false;
            }
            if (sc.isDefault) {
                if (seenDefault) {
                    diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, sw->location, "default");
                    return false;
                }
                seenDefault = true;
            } else {
                if (!analyzeExpr(sc.value) || !evalConstExpr(sc.value, sc.evaluatedValue)) {
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, sw->location, "case constant");
                    return false;
                }
                if (!seenCases.insert(sc.evaluatedValue).second) {
                    diagnostics_.emitError(DiagnosticId::DuplicateDeclaration, sw->location, "case");
                    return false;
                }
            }
            bool thisCaseRet = false;
            for (Stmt* child : sc.body) {
                bool childRet = false;
                if (!analyzeStmt(child, expectedReturn, childRet)) {
                    return false;
                }
                recordDirectDecl(child);
                if (childRet) {
                    thisCaseRet = true;
                }
                if (stmtHasDirectBreak(stmtHasDirectBreak, child)) {
                    hasDirectBreak = true;
                }
            }
            caseHasBody.push_back(!sc.body.empty());
            caseAlwaysRet.push_back(thisCaseRet);
        }
        // [ISO/IEC 14882:2024 §8.5.2] Exhaustive switch with default and no direct break always returns.
        if (seenDefault && !hasDirectBreak && !caseAlwaysRet.empty() && caseAlwaysRet.back()) {
            bool allReturn = true;
            for (size_t i = 0; i < caseHasBody.size(); ++i) {
                if (caseHasBody[i] && !caseAlwaysRet[i]) {
                    allReturn = false;
                    break;
                }
            }
            if (allReturn) {
                outAlwaysReturns = true;
            }
        }
        return true;
    }

    if (auto* ls = dynamic_cast<LabelStmt*>(stmt)) {
        bool dummyRet = false;
        const bool ok = analyzeStmt(ls->stmt, expectedReturn, dummyRet);
        outAlwaysReturns = dummyRet;
        return ok;
    }

    if (auto* gs = dynamic_cast<GotoStmt*>(stmt)) {
        if (!functionLabels_.contains(gs->targetLabel)) {
            diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, gs->location, gs->targetLabel);
            return false;
        }
        return true;
    }

    if (auto* rf = dynamic_cast<RangeForStmt*>(stmt)) {
        if (rf->init != nullptr) {
            scopes_.emplace_back();
            blockUsings_.emplace_back();
            bool dummyRet = false;
            if (!analyzeStmt(rf->init, expectedReturn, dummyRet)) {
                blockUsings_.pop_back();
                scopes_.pop_back();
                return false;
            }
        }
        if (!analyzeExpr(rf->rangeExpr)) {
            if (rf->init != nullptr) {
                blockUsings_.pop_back();
                scopes_.pop_back();
            }
            return false;
        }
        Type rangeT = rf->rangeExpr->richType;
        rangeT.isReference = false;
        Type elemT;
        if (rangeT.isArray()) {
            elemT = rangeT;
            elemT.arrayLength = 0;
        } else if (rangeT.base == BaseTypeKind::Struct && !rangeT.isPointer()) {
            const bool isConstRange = rangeT.isConst || rangeT.isPointeeConst;
            auto lookupMemFn = [&](const std::string& structName, const std::string& memName, std::string& outKey) -> const FunctionSignature* {
                const std::string baseKey = structName + "::" + memName;
                if (isConstRange) {
                    const auto cit = functions_.find(baseKey + "#const");
                    if (cit != functions_.end()) {
                        outKey = baseKey + "#const";
                        return &cit->second;
                    }
                }
                const auto fit = functions_.find(baseKey);
                if (fit != functions_.end()) {
                    outKey = baseKey;
                    return &fit->second;
                }
                const auto cit = functions_.find(baseKey + "#const");
                if (cit != functions_.end()) {
                    outKey = baseKey + "#const";
                    return &cit->second;
                }
                return nullptr;
            };
            std::string beginKey;
            std::string endKey;
            const FunctionSignature* bSig = lookupMemFn(rangeT.structName, "begin", beginKey);
            const FunctionSignature* eSig = lookupMemFn(rangeT.structName, "end", endKey);
            Type beginRetT;
            bool haveBeginEnd = false;
            if (bSig != nullptr && eSig != nullptr) {
                beginRetT = bSig->returnType;
                haveBeginEnd = true;
            } else {
                // [ISO/IEC 14882:2024 §8.6.5] Fall back to unqualified and ADL free begin()/end().
                auto resolveFreeRangeFn = [&](const std::string& fnName) -> FunctionDecl* {
                    std::vector<FunctionDecl*> candsDecls;
                    scopeGraph_.collectUnqualifiedFunctions(fnName, activeNamespaces_, blockUsings_, candsDecls);
                    scopeGraph_.collectADLFunctions(fnName, { rangeT }, structs_, tu_ != nullptr ? tu_->typeSystem : nullptr, candsDecls);
                    std::vector<OverloadCandidate> cands;
                    Type argT = rangeT;
                    argT.isRvalueRef = !rf->rangeExpr->isLValue;
                    for (FunctionDecl* fn : candsDecls) {
                        if (fn == nullptr || fn->params.size() != 1u) {
                            continue;
                        }
                        OverloadCandidate c;
                        c.decl = fn;
                        c.isTemplateInstantiation = fn->isTemplateInstantiation;
                        c.resolvedKey = fn->qualifiedName.empty() ? fnName : fn->qualifiedName;
                        c.icsList.push_back(buildICS(rf->rangeExpr, argT, fn->params[0].richType, true, false, c.isTemplateInstantiation));
                        cands.push_back(std::move(c));
                    }
                    bool ambig = false;
                    const OverloadCandidate* win = resolveOverloadCandidates(cands, false, rf->location, ambig);
                    return (!ambig && win != nullptr) ? win->decl : nullptr;
                };
                FunctionDecl* bDecl = resolveFreeRangeFn("begin");
                FunctionDecl* eDecl = resolveFreeRangeFn("end");
                if (bDecl != nullptr && eDecl != nullptr) {
                    rf->beginEndAreFree = true;
                    rf->beginDecl = bDecl;
                    rf->endDecl = eDecl;
                    beginKey = bDecl->qualifiedName;
                    endKey = eDecl->qualifiedName;
                    beginRetT = bDecl->returnRichType;
                    haveBeginEnd = true;
                }
            }
            if (haveBeginEnd && beginRetT.isPointer()) {
                rf->hasBeginEnd = true;
                rf->beginCallee = beginKey;
                rf->endCallee = endKey;
                elemT = beginRetT;
                --elemT.pointerDepth;
                elemT.isConst = elemT.isPointeeConst;
                elemT.isPointeeConst = false;
            } else if (haveBeginEnd
                && beginRetT.base == BaseTypeKind::Struct && !beginRetT.isPointer()) {
                // [ISO/IEC 14882:2024 §8.6.5] Support class-type iterators via operator*, operator++, and operator!= / operator==.
                const Type iterT = beginRetT;
                auto findIterOp = [&](const std::string& opName, std::string& outKey) -> const FunctionSignature* {
                    const std::string baseKey = iterT.structName + "::" + opName;
                    if (const auto cit = functions_.find(baseKey + "#const"); cit != functions_.end()) {
                        outKey = baseKey + "#const";
                        return &cit->second;
                    }
                    if (const auto fit = functions_.find(baseKey); fit != functions_.end()) {
                        outKey = baseKey;
                        return &fit->second;
                    }
                    return nullptr;
                };
                std::string derefKey;
                std::string incKey;
                std::string neKey;
                bool neNegated = false;
                const FunctionSignature* derefSig = findIterOp("operator*", derefKey);
                const FunctionSignature* incSig = findIterOp("operator++", incKey);
                // [ISO/IEC 14882:2024 §8.6.5] Range-for strictly requires prefix operator++() with zero parameters.
                if (const auto ovIt = overloads_.find(iterT.structName + "::operator++"); ovIt != overloads_.end()) {
                    for (const FunctionSignature& cand : ovIt->second) {
                        if (cand.decl != nullptr && cand.paramTypes.empty()) {
                            incSig = &cand;
                            incKey = iterT.structName + "::operator++";
                            break;
                        }
                    }
                }
                const FunctionSignature* neSig = findIterOp("operator!=", neKey);
                if (neSig == nullptr) {
                    neSig = findIterOp("operator==", neKey);
                    neNegated = (neSig != nullptr);
                }
                if (derefSig != nullptr && incSig != nullptr && neSig != nullptr) {
                    rf->hasBeginEnd = true;
                    rf->hasClassIterator = true;
                    rf->beginCallee = beginKey;
                    rf->endCallee = endKey;
                    rf->iteratorType = iterT;
                    rf->iterDerefCallee = derefKey;
                    rf->iterIncCallee = incKey;
                    rf->iterIncDecl = incSig->decl;
                    rf->iterNeCallee = neKey;
                    rf->iterNeNegated = neNegated;
                    elemT = derefSig->returnType;
                } else {
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, rf->location, "range-for expression");
                    if (rf->init != nullptr) {
                        blockUsings_.pop_back();
                        scopes_.pop_back();
                    }
                    return false;
                }
            } else {
                const std::string dataSym = rangeT.structName + "::data";
                const std::string sizeSym = rangeT.structName + "::size";
                const auto dit = functions_.find(dataSym);
                const auto sit = functions_.find(sizeSym);
                if (dit != functions_.end() && sit != functions_.end() && dit->second.returnType.isPointer()) {
                    rf->hasDataSize = true;
                    rf->dataCallee = dataSym;
                    rf->sizeCallee = sizeSym;
                    elemT = dit->second.returnType;
                    --elemT.pointerDepth;
                    elemT.isConst = elemT.isPointeeConst;
                    elemT.isPointeeConst = false;
                } else {
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, rf->location, "range-for expression");
                    if (rf->init != nullptr) {
                        blockUsings_.pop_back();
                        scopes_.pop_back();
                    }
                    return false;
                }
            }
        } else {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, rf->location, "range-for expression");
            if (rf->init != nullptr) {
                blockUsings_.pop_back();
                scopes_.pop_back();
            }
            return false;
        }
        rf->elemType = elemT;
        rf->varType = resolveType(rf->varType, activeNamespaces_);
        if (rf->varType.base == BaseTypeKind::Auto) {
            Type deduced = elemT;
            deduced.isConst = rf->varType.isConst || elemT.isConst;
            deduced.isReference = rf->isRef;
            rf->varType = deduced;
        }
        if (rf->bindingNames.empty() && !rf->isRef && !rf->varType.isReference
            && (rf->varType.base != BaseTypeKind::Struct || rf->varType.isPointer())
            && elemT.base == BaseTypeKind::Struct && !elemT.isPointer()) {
            // [ISO/IEC 14882:2024 §8.6.5 / §11.4.8.3] Record element-to-variable conversion operator for ODR-use.
            if (const auto esit = structs_.find(elemT.structName); esit != structs_.end() && esit->second != nullptr) {
                FunctionDecl* matchedConv = nullptr;
                for (FunctionDecl* m : esit->second->methods) {
                    if (m == nullptr || !m->params.empty() || m->name.rfind("operator ", 0) != 0) {
                        continue;
                    }
                    if (m->returnRichType.base == rf->varType.base
                        && m->returnRichType.pointerDepth == rf->varType.pointerDepth) {
                        matchedConv = m;
                        break;
                    }
                    if (matchedConv == nullptr && (m->returnRichType.isArithmetic() || m->returnRichType.isPointer())) {
                        matchedConv = m;
                    }
                }
                rf->elemConvDecl = matchedConv;
            }
        }
        scopes_.emplace_back();
        if (!rf->bindingNames.empty()) {
            const Type& bt = elemT;
            if (bt.base == BaseTypeKind::Struct && !bt.isPointer()) {
                const auto sit = structs_.find(bt.structName);
                if (sit == structs_.end() || sit->second->fields.size() != rf->bindingNames.size()) {
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, rf->location, "structured binding range element");
                    scopes_.pop_back();
                    if (rf->init != nullptr) {
                        blockUsings_.pop_back();
                        scopes_.pop_back();
                    }
                    return false;
                }
                const bool isRefBind = rf->isRef || rf->varType.isReference;
                // [ISO/IEC 14882:2024 §8.6.5] Propagate reference and cv-qualifiers to range-for structured bindings.
                for (size_t i = 0; i < rf->bindingNames.size(); ++i) {
                    Type bt = sit->second->fields[i].type;
                    bt.isConst = bt.isConst || rf->varType.isConst;
                    bt.isReference = bt.isReference || isRefBind;
                    scopes_.back()[rf->bindingNames[i]] = bt;
                }
            } else {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, rf->location, "structured binding range element");
                scopes_.pop_back();
                if (rf->init != nullptr) {
                    blockUsings_.pop_back();
                    scopes_.pop_back();
                }
                return false;
            }
        } else {
            scopes_.back()[rf->varName] = rf->varType;
        }
        ++loopDepth_;
        bool bodyRet = false;
        const bool ok = analyzeStmt(rf->body, expectedReturn, bodyRet);
        --loopDepth_;
        scopes_.pop_back();
        if (rf->init != nullptr) {
            blockUsings_.pop_back();
            scopes_.pop_back();
        }
        return ok;
    }

    if (auto* sb = dynamic_cast<StructuredBindingStmt*>(stmt)) {
        if (!analyzeExpr(sb->initializer)) {
            return false;
        }
        Type initT = sb->initializer->richType;
        initT.isReference = false;
        initT.isRvalueRef = false;
        if (initT.base == BaseTypeKind::Struct && !initT.isPointer()) {
            const auto sit = structs_.find(initT.structName);
            if (sit == structs_.end() || sit->second->fields.size() != sb->names.size()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, sb->location, "structured binding arity");
                return false;
            }
            for (size_t i = 0; i < sb->names.size(); ++i) {
                Type bt = sit->second->fields[i].type;
                bt.isConst = bt.isConst || sb->declType.isConst;
                bt.isReference = sb->declType.isReference;
                scopes_.back()[sb->names[i]] = bt;
            }
            return true;
        }
        if (initT.isArray() && initT.arrayLength == sb->names.size()) {
            Type elemT = initT;
            elemT.arrayLength = 0;
            elemT.isConst = elemT.isConst || sb->declType.isConst;
            elemT.isReference = sb->declType.isReference;
            for (const std::string& bname : sb->names) {
                scopes_.back()[bname] = elemT;
            }
            return true;
        }
        diagnostics_.emitError(DiagnosticId::TypeMismatch, sb->location, "structured binding initializer");
        return false;
    }

    if (dynamic_cast<ErrorStmt*>(stmt) != nullptr) {
        return false;
    }

    if (auto* as = dynamic_cast<AssumeStmt*>(stmt)) {
        return analyzeExpr(as->condition);
    }

    if (auto* ud = dynamic_cast<UsingDecl*>(stmt)) {
        if (ud->isTypeAlias) {
            ud->aliasTarget = resolveType(ud->aliasTarget, activeNamespaces_);
        }
        if (!blockUsings_.empty()) {
            blockUsings_.back().push_back(ud);
        }
        return true;
    }

    if (auto* ic = dynamic_cast<IfConstevalStmt*>(stmt)) {
        const bool saved = inConstEvalContext_;
        const bool enclosingConsteval = (activeFuncDecl_ != nullptr && activeFuncDecl_->isConsteval);
        // [ISO/IEC 14882:2024 §8.5.2] The consteval branch is manifestly constant-evaluated;
        // the runtime branch is not unless the enclosing function itself is consteval.
        inConstEvalContext_ = ic->isNegated ? enclosingConsteval : true;
        bool thenRet = false;
        if (!analyzeStmt(ic->constevalBranch, expectedReturn, thenRet)) {
            inConstEvalContext_ = saved;
            return false;
        }
        bool elseRet = false;
        if (ic->runtimeBranch != nullptr) {
            inConstEvalContext_ = ic->isNegated ? true : enclosingConsteval;
            if (!analyzeStmt(ic->runtimeBranch, expectedReturn, elseRet)) {
                inConstEvalContext_ = saved;
                return false;
            }
        }
        inConstEvalContext_ = saved;
        outAlwaysReturns = thenRet && (ic->runtimeBranch != nullptr && elseRet);
        return true;
    }

    if (auto* ts = dynamic_cast<TryStmt*>(stmt)) {
        if (target_.noExceptions) {
            diagnostics_.emitError(DiagnosticId::ExceptionsDisabled, ts->location, "try");
            return false;
        }
        bool tryRet = false;
        if (!analyzeStmt(ts->tryBody, expectedReturn, tryRet)) {
            return false;
        }
        bool allCatchesRet = !ts->catches.empty();
        for (CatchClause& cc : ts->catches) {
            scopes_.emplace_back();
            if (!cc.isCatchAll) {
                cc.catchType = resolveType(cc.catchType, activeNamespaces_);
                if (!cc.varName.empty()) {
                    scopes_.back()[cc.varName] = cc.catchType;
                }
            }
            bool catchRet = false;
            if (!analyzeStmt(cc.body, expectedReturn, catchRet)) {
                scopes_.pop_back();
                return false;
            }
            allCatchesRet = allCatchesRet && catchRet;
            scopes_.pop_back();
        }
        outAlwaysReturns = tryRet && allCatchesRet;
        return true;
    }

    if (auto* asms = dynamic_cast<AsmStmt*>(stmt)) {
        for (AsmOperand& outOp : asms->outputs) {
            if (!analyzeExpr(outOp.expr) || !outOp.expr->isLValue) {
                diagnostics_.emitError(DiagnosticId::InvalidInlineAsm, asms->location, "non-lvalue output");
                return false;
            }
        }
        for (AsmOperand& inOp : asms->inputs) {
            if (!analyzeExpr(inOp.expr)) {
                diagnostics_.emitError(DiagnosticId::InvalidInlineAsm, asms->location, "invalid input");
                return false;
            }
        }
        return true;
    }

    return false;
}

bool Sema::analyzeExpr(Expr* expr)
{
    if (expr == nullptr) {
        return false;
    }

    if (auto* lit = dynamic_cast<IntLiteralExpr*>(expr)) {
        if (lit->richType.base == BaseTypeKind::Int8 || lit->richType.base == BaseTypeKind::Char8
            || lit->richType.base == BaseTypeKind::Char16 || lit->richType.base == BaseTypeKind::Char32
            || lit->richType.base == BaseTypeKind::Wchar) {
            lit->inferredType = TypeKind::Int32;
            return true;
        }
        Type t { };
        if (lit->is64Bit) {
            t.base = lit->isUnsigned ? BaseTypeKind::UInt64 : BaseTypeKind::Int64;
            t.isLongLong = lit->isLongLong;
        } else {
            t.base = lit->isUnsigned ? BaseTypeKind::UInt32 : BaseTypeKind::Int32;
        }
        lit->richType = t;
        lit->inferredType = t.toTypeKind();
        return true;
    }

    if (auto* fl = dynamic_cast<FloatLiteralExpr*>(expr)) {
        fl->richType = Type::fromTypeKind(fl->isFloat32 ? TypeKind::Float32 : TypeKind::Float64);
        fl->inferredType = fl->richType.toTypeKind();
        return true;
    }

    if (auto* lit = dynamic_cast<BoolLiteralExpr*>(expr)) {
        lit->richType = Type::fromTypeKind(TypeKind::Bool);
        lit->inferredType = TypeKind::Bool;
        return true;
    }

    if (auto* lit = dynamic_cast<NullLiteralExpr*>(expr)) {
        lit->richType.base = BaseTypeKind::NullPtr;
        lit->inferredType = TypeKind::Int64;
        return true;
    }

    if (auto* init = dynamic_cast<InitListExpr*>(expr)) {
        if (init->richType.base == BaseTypeKind::Auto) {
            // [ISO/IEC 14882:2024 §9.2.9.4] decltype(auto) is invalid in list-initialization.
            diagnostics_.emitError(DiagnosticId::TypeMismatch, init->location, "decltype(auto) initializer");
            return false;
        }
        for (Expr* elem : init->elements) {
            if (!analyzeExpr(elem)) {
                return false;
            }
        }
        if (!init->typeName.empty()) {
            Type t { };
            t.base = BaseTypeKind::Struct;
            t.structName = init->typeName;
            t.templateArgs = init->templateArgs;
            std::vector<std::string> searchNs = activeNamespaces_;
            if (!activeStruct_.empty()
                && std::find(searchNs.begin(), searchNs.end(), activeStruct_) == searchNs.end()) {
                searchNs.push_back(activeStruct_);
            }
            t = resolveType(t, searchNs);
            if (!structs_.contains(t.structName) && init->templateArgs.empty()
                && isClassTemplateName(init->typeName, searchNs)) {
                const std::string deducedClass = deduceClassTemplateArgs(init->typeName, init->elements, searchNs);
                if (!deducedClass.empty()) {
                    t.structName = deducedClass;
                }
            }
            init->richType = t;
            init->inferredType = t.toTypeKind();
            // [ISO/IEC 14882:2024 §9.4.2] Propagate aggregate field types into nested braced-init-lists.
            if (t.base == BaseTypeKind::Struct && !t.isPointer() && !t.isReference && !t.isArray()
                && !overloads_.contains(t.structName + "::__ctor")) {
                const auto sit = structs_.find(t.structName);
                if (sit != structs_.end() && sit->second != nullptr) {
                    const StructDecl* sd = sit->second;
                    for (size_t i = 0; i < init->elements.size(); ++i) {
                        const StructField* fPtr = nullptr;
                        if (i < init->designators.size() && !init->designators[i].empty()) {
                            for (const StructField& f : sd->fields) {
                                if (f.name == init->designators[i]) {
                                    fPtr = &f;
                                    break;
                                }
                            }
                        } else if (i < sd->fields.size()) {
                            fPtr = &sd->fields[i];
                        }
                        if (fPtr != nullptr && init->elements[i] != nullptr) {
                            if (!coerceAggregateElem(init->elements[i], fPtr->type)) {
                                return false;
                            }
                        }
                    }
                }
            }
        } else {
            init->inferredType = init->richType.toTypeKind();
        }
        return true;
    }

    if (auto* cy = dynamic_cast<CoYieldExpr*>(expr)) {
        if (activeFuncDecl_ == nullptr) {
            diagnostics_.emitError(DiagnosticId::InvalidCoroutine, cy->location, "coroutine outside function");
            return false;
        }
        if (cy->value != nullptr && !analyzeExpr(cy->value)) {
            return false;
        }
        // [ISO/IEC 14882:2024 §7.6.17] co_yield e is equivalent to co_await p.yield_value(e).
        Type resultType = Type::fromTypeKind(TypeKind::Void);
        if (activeFuncDecl_ != nullptr && !activeFuncDecl_->promiseStructName.empty()) {
            const auto pit = structs_.find(activeFuncDecl_->promiseStructName);
            if (pit != structs_.end() && pit->second != nullptr) {
                for (const FunctionDecl* m : pit->second->methods) {
                    if (m != nullptr && m->name == "yield_value" && m->returnRichType.base == BaseTypeKind::Struct
                        && !m->returnRichType.isPointer()) {
                        const auto ait = structs_.find(m->returnRichType.structName);
                        if (ait != structs_.end() && ait->second != nullptr) {
                            for (const FunctionDecl* am : ait->second->methods) {
                                if (am != nullptr && am->name == "await_resume") {
                                    resultType = am->returnRichType;
                                    break;
                                }
                            }
                        }
                        break;
                    }
                }
            }
        }
        cy->richType = resultType;
        cy->inferredType = resultType.toTypeKind();
        return true;
    }

    if (auto* ca = dynamic_cast<CoAwaitExpr*>(expr)) {
        if (activeFuncDecl_ == nullptr) {
            diagnostics_.emitError(DiagnosticId::InvalidCoroutine, ca->location, "coroutine outside function");
            return false;
        }
        if (ca->operand != nullptr && !analyzeExpr(ca->operand)) {
            return false;
        }
        // [ISO/IEC 14882:2024 §7.6.2.4] Apply promise_type::await_transform if present, then operator co_await and await_resume().
        Type awaitableType = (ca->operand != nullptr) ? ca->operand->richType : Type::fromTypeKind(TypeKind::Void);
        if (activeFuncDecl_ != nullptr && !activeFuncDecl_->promiseStructName.empty() && ca->operand != nullptr) {
            const std::string atKey = activeFuncDecl_->promiseStructName + "::await_transform";
            if (overloads_.contains(atKey)) {
                bool atAmbig = false;
                const FunctionSignature* atSig = resolveOverload(atKey, { ca->operand->richType }, false, ca->location, atAmbig);
                if (atAmbig) {
                    return false;
                }
                if (atSig != nullptr && atSig->decl != nullptr) {
                    ca->awaitTransformDecl = atSig->decl;
                    awaitableType = atSig->returnType;
                }
            }
        }
        Type resultType = Type::fromTypeKind(TypeKind::Void);
        if (awaitableType.base == BaseTypeKind::Struct && !awaitableType.isPointer()) {
            std::string awaiterName = awaitableType.structName;
            auto ait = structs_.find(awaiterName);
            if (ait != structs_.end() && ait->second != nullptr) {
                for (const FunctionDecl* m : ait->second->methods) {
                    if (m != nullptr && m->name == "operator co_await" && m->returnRichType.base == BaseTypeKind::Struct
                        && !m->returnRichType.isPointer()) {
                        awaiterName = m->returnRichType.structName;
                        ait = structs_.find(awaiterName);
                        break;
                    }
                }
            }
            if (ait != structs_.end() && ait->second != nullptr) {
                for (const FunctionDecl* m : ait->second->methods) {
                    if (m != nullptr && m->name == "await_resume") {
                        resultType = m->returnRichType;
                        break;
                    }
                }
            }
        }
        ca->richType = resultType;
        ca->inferredType = resultType.toTypeKind();
        return true;
    }

    if (auto* lit = dynamic_cast<StringLiteralExpr*>(expr)) {
        Type t { };
        switch (lit->encodingKind) {
        case 1:
            t.base = BaseTypeKind::Char8;
            break;
        case 2:
            t.base = BaseTypeKind::Char16;
            break;
        case 3:
            t.base = BaseTypeKind::Char32;
            break;
        case 4:
            t.base = BaseTypeKind::Wchar;
            break;
        default:
            t.base = BaseTypeKind::Int8;
            break;
        }
        t.pointerDepth = 1;
        t.isPointeeConst = true;
        lit->richType = t;
        lit->inferredType = TypeKind::Int64;
        return true;
    }

    if (auto* te = dynamic_cast<ThisExpr*>(expr)) {
        Type found { };
        if (!lookupVar("this", found)) {
            if (!activeStruct_.empty()) {
                // [ISO/IEC 14882:2024 §7.5.2/2] Allow this inside default member initializers and complete-class contexts.
                found.base = BaseTypeKind::Struct;
                found.structName = activeStruct_;
                found.pointerDepth = 1;
            } else {
                diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, te->location, "this");
                return false;
            }
        }
        te->richType = found;
        te->inferredType = TypeKind::Int64;
        return true;
    }

    if (auto* ref = dynamic_cast<DeclRefExpr*>(expr)) {
        Type found { };
        if (lookupVar(ref->name, found)) {
            bool isLocal = false;
            for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
                if (it->contains(ref->name)) {
                    isLocal = true;
                    break;
                }
            }
            if (!isLocal && !globals_.contains(ref->name)) {
                if (!activeStruct_.empty() && globals_.contains(activeStruct_ + "::" + ref->name)) {
                    ref->resolvedGlobalName = activeStruct_ + "::" + ref->name;
                } else {
                    for (size_t n = activeNamespaces_.size(); n > 0; --n) {
                        std::string prefix;
                        for (size_t i = 0; i < n; ++i) {
                            prefix.append(activeNamespaces_[i]);
                            prefix.append("::");
                        }
                        if (globals_.contains(prefix + ref->name)) {
                            ref->resolvedGlobalName = prefix + ref->name;
                            break;
                        }
                    }
                }
            }
            ref->richType = found;
            ref->inferredType = found.toTypeKind();
            ref->isLValue = !found.isArray();
            return true;
        }
        int64_t cval = 0;
        if (lookupConstant(ref->name, cval)) {
            Type constT = Type::fromTypeKind(TypeKind::Int64);
            std::string sgKey;
            if (scopeGraph_.resolveValueOrConstantName(ref->name, activeNamespaces_, blockUsings_, sgKey)) {
                const size_t sep = sgKey.rfind("::");
                if (sep != std::string::npos) {
                    const std::string enumQName = sgKey.substr(0, sep);
                    const auto eit = enums_.find(enumQName);
                    if (eit != enums_.end() && eit->second != nullptr) {
                        constT = eit->second->underlyingType;
                        constT.base = BaseTypeKind::Enum;
                        constT.enumUnderlyingBase = eit->second->underlyingType.base;
                        constT.structName = enumQName;
                    }
                }
            }
            if (constT.base != BaseTypeKind::Enum) {
                // [ISO/IEC 14882:2024 §9.7.1] Preserve unscoped enum type for enumerators in enclosing scope.
                auto applyOwnerEnum = [&](const std::string& key) -> bool {
                    const auto oit = unscopedEnumeratorOwners_.find(key);
                    if (oit == unscopedEnumeratorOwners_.end()) {
                        return false;
                    }
                    const auto eit = enums_.find(oit->second);
                    if (eit == enums_.end() || eit->second == nullptr || eit->second->name.empty()) {
                        return false;
                    }
                    constT = eit->second->underlyingType;
                    constT.base = BaseTypeKind::Enum;
                    constT.enumUnderlyingBase = eit->second->underlyingType.base;
                    constT.structName = oit->second;
                    return true;
                };
                bool matchedOwner = false;
                if (!sgKey.empty()) {
                    matchedOwner = applyOwnerEnum(sgKey);
                }
                if (!matchedOwner && !activeStruct_.empty()) {
                    matchedOwner = applyOwnerEnum(activeStruct_ + "::" + ref->name);
                }
                if (!matchedOwner) {
                    for (size_t n = activeNamespaces_.size(); n > 0; --n) {
                        std::string prefix;
                        for (size_t i = 0; i < n; ++i) {
                            prefix.append(activeNamespaces_[i]);
                            prefix.append("::");
                        }
                        if (applyOwnerEnum(prefix + ref->name)) {
                            matchedOwner = true;
                            break;
                        }
                    }
                }
                if (!matchedOwner) {
                    applyOwnerEnum(ref->name);
                }
            }
            ref->richType = constT;
            ref->inferredType = constT.toTypeKind();
            ref->hasConstValue = true;
            ref->constValue = cval;
            return true;
        }
        if (!activeStruct_.empty()) {
            const auto sit = structs_.find(activeStruct_);
            if (sit != structs_.end() && sit->second != nullptr) {
                StructField fld;
                bool ambig = false;
                if (resolveFieldLookup(sit->second, ref->name, fld, ambig)) {
                    if (!checkMemberAccess(fld.ownerStruct, fld.access, ref->location, ref->name)) {
                        return false;
                    }
                    ref->richType = fld.type;
                    ref->inferredType = fld.type.toTypeKind();
                    ref->isLValue = !fld.type.isArray();
                    return true;
                }
                if (ambig) {
                    diagnostics_.emitError(DiagnosticId::AmbiguousMember, ref->location, ref->name);
                    return false;
                }
                const std::string staticGlobalKey = activeStruct_ + "::" + ref->name;
                if (const auto sgit = globals_.find(staticGlobalKey); sgit != globals_.end()) {
                    ref->richType = sgit->second;
                    ref->inferredType = sgit->second.toTypeKind();
                    ref->isLValue = !sgit->second.isArray();
                    ref->resolvedGlobalName = staticGlobalKey;
                    return true;
                }
            }
        }
        auto tryResolveFuncOverload = [&](const std::string& fnKey) -> bool {
            const auto ovIt = overloads_.find(fnKey);
            if (ovIt == overloads_.end() || ovIt->second.empty()) {
                return false;
            }
            // [ISO/IEC 14882:2024 §7.3.13] Function-to-pointer decay allows noexcept functions.
            Type fnPtrT;
            fnPtrT.base = BaseTypeKind::Void;
            fnPtrT.pointerDepth = 1;
            ref->richType = fnPtrT;
            ref->inferredType = TypeKind::Int64;
            ref->isLValue = false;
            return true;
        };
        if (tryResolveFuncOverload(ref->name)) {
            return true;
        }
        for (size_t n = activeNamespaces_.size(); n > 0; --n) {
            std::string prefix;
            if (activeNamespaces_[n - 1].find("::") != std::string::npos) {
                prefix = activeNamespaces_[n - 1];
            } else {
                for (size_t i = 0; i < n; ++i) {
                    if (i > 0) {
                        prefix.append("::");
                    }
                    prefix.append(activeNamespaces_[i]);
                }
            }
            if (tryResolveFuncOverload(prefix + "::" + ref->name)) {
                return true;
            }
        }
        for (auto it = blockUsings_.rbegin(); it != blockUsings_.rend(); ++it) {
            for (const UsingDecl* ud : *it) {
                if (ud == nullptr) {
                    continue;
                }
                if (ud->isDirective && !ud->name.empty()) {
                    std::string nsTarget;
                    for (const std::string& seg : ud->scopes) {
                        if (!nsTarget.empty()) {
                            nsTarget.append("::");
                        }
                        nsTarget.append(seg);
                    }
                    if (!nsTarget.empty()) {
                        nsTarget.append("::");
                    }
                    nsTarget.append(ud->name);
                    if (tryResolveFuncOverload(nsTarget + "::" + ref->name)) {
                        return true;
                    }
                } else if (!ud->isDirective && !ud->isNamespaceAlias && !ud->isEnum
                    && ud->name == ref->name && !ud->scopes.empty()) {
                    std::string nsTarget;
                    for (const std::string& seg : ud->scopes) {
                        if (!nsTarget.empty()) {
                            nsTarget.append("::");
                        }
                        nsTarget.append(seg);
                    }
                    if (tryResolveFuncOverload(nsTarget + "::" + ref->name)) {
                        return true;
                    }
                }
            }
        }
        for (const auto& [ovKey, ovList] : overloads_) {
            if (ovList.empty()) {
                continue;
            }
            const std::string suffix = "::" + ref->name;
            if (ovKey.size() > suffix.size()
                && ovKey.compare(ovKey.size() - suffix.size(), suffix.size(), suffix) == 0
                && ovKey.find("__anon_ns_") == 0) {
                if (tryResolveFuncOverload(ovKey)) {
                    return true;
                }
            }
        }
        diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, ref->location, ref->name);
        return false;
    }

    if (auto* qref = dynamic_cast<QualifiedRefExpr*>(expr)) {
        if (qref->scopeDecltypeExpr != nullptr && qref->scopes.empty()) {
            // [ISO/IEC 14882:2024 §9.2.9.5] Resolve decltype(expr)::member scope in unevaluated context.
            const bool savedUneval = inUnevaluatedContext_;
            inUnevaluatedContext_ = true;
            const bool okDt = analyzeExpr(qref->scopeDecltypeExpr);
            inUnevaluatedContext_ = savedUneval;
            if (!okDt) {
                return false;
            }
            const Type dt = resolveType(qref->scopeDecltypeExpr->richType, activeNamespaces_);
            if ((dt.base == BaseTypeKind::Struct || dt.base == BaseTypeKind::Enum) && !dt.structName.empty()) {
                qref->scopes.push_back(dt.structName);
                qref->scopeHasTemplateArgs.push_back(false);
                qref->scopeTemplateArgs.emplace_back();
            }
        }
        // Resolve template struct scope like std::is_same<A, B>::value.
        std::string scopeStr;
        for (size_t i = 0; i < qref->scopes.size(); ++i) {
            if (i > 0) {
                scopeStr.append("::");
            }
            const bool hasScopeArgs = (i < qref->scopeHasTemplateArgs.size() && qref->scopeHasTemplateArgs[i])
                || (i < qref->scopeTemplateArgs.size() && !qref->scopeTemplateArgs[i].empty());
            if (hasScopeArgs) {
                const std::string base = scopeStr + qref->scopes[i];
                const std::vector<Type> emptyArgs;
                const auto& scopeArgs = i < qref->scopeTemplateArgs.size() ? qref->scopeTemplateArgs[i] : emptyArgs;
                const std::string inst = instantiateStructTemplate(base, scopeArgs, activeNamespaces_);
                if (!inst.empty()) {
                    scopeStr = inst;
                    continue;
                }
            }
            scopeStr.append(qref->scopes[i]);
        }

        if (!scopeStr.empty()) {
            scopeStr = scopeGraph_.canonicalizeNamespace(scopeStr, activeNamespaces_);
            auto isCanonicalType = [&](const std::string& s) -> bool {
                if (const auto sit = structs_.find(s); sit != structs_.end() && sit->second != nullptr
                    && sit->second->qualifiedName == s) {
                    return true;
                }
                if (const auto eit = enums_.find(s); eit != enums_.end() && eit->second != nullptr
                    && eit->second->qualifiedName == s) {
                    return true;
                }
                return false;
            };
            if (!isCanonicalType(scopeStr)) {
                for (auto bit = blockUsings_.rbegin(); bit != blockUsings_.rend(); ++bit) {
                    bool resolvedLocalAlias = false;
                    for (auto uit = bit->rbegin(); uit != bit->rend(); ++uit) {
                        const UsingDecl* ud = *uit;
                        if (ud != nullptr && ud->isTypeAlias && ud->name == scopeStr && !ud->aliasTarget.structName.empty()) {
                            scopeStr = ud->aliasTarget.structName;
                            resolvedLocalAlias = true;
                            break;
                        }
                    }
                    if (resolvedLocalAlias) {
                        break;
                    }
                }
            }
            if (!isCanonicalType(scopeStr)) {
                std::string resolvedType;
                if (scopeGraph_.resolveTypeName(scopeStr, activeNamespaces_, blockUsings_, resolvedType)) {
                    scopeStr = std::move(resolvedType);
                } else {
                    auto tryPrefix = [&](std::string prefix) -> bool {
                        while (!prefix.empty()) {
                            const std::string cand = prefix + "::" + scopeStr;
                            if (isCanonicalType(cand)) {
                                scopeStr = cand;
                                return true;
                            }
                            const size_t sep = prefix.rfind("::");
                            if (sep == std::string::npos) {
                                break;
                            }
                            prefix.resize(sep);
                        }
                        return false;
                    };
                    bool foundEnclosing = !activeStruct_.empty() && tryPrefix(activeStruct_);
                    if (!foundEnclosing && activeFuncDecl_ != nullptr) {
                        for (auto nit = activeFuncDecl_->scopeNamespaces.rbegin();
                            nit != activeFuncDecl_->scopeNamespaces.rend() && !foundEnclosing;
                            ++nit) {
                            foundEnclosing = tryPrefix(*nit);
                        }
                    }
                    if (!foundEnclosing) {
                        for (auto it = blockUsings_.rbegin(); it != blockUsings_.rend(); ++it) {
                            for (const UsingDecl* ud : *it) {
                                if (ud == nullptr) {
                                    continue;
                                }
                                if (ud->isTypeAlias && ud->name == scopeStr && !ud->aliasTarget.structName.empty()) {
                                    scopeStr = ud->aliasTarget.structName;
                                    break;
                                }
                                if (ud->isDirective && !ud->name.empty()) {
                                    std::string nsTarget;
                                    for (const std::string& seg : ud->scopes) {
                                        if (!nsTarget.empty()) {
                                            nsTarget.append("::");
                                        }
                                        nsTarget.append(seg);
                                    }
                                    if (!nsTarget.empty()) {
                                        nsTarget.append("::");
                                    }
                                    nsTarget.append(ud->name);
                                    const std::string cand = nsTarget + "::" + scopeStr;
                                    if (isCanonicalType(cand)) {
                                        scopeStr = cand;
                                        break;
                                    }
                                } else if (!ud->isDirective && ud->name == scopeStr && !ud->scopes.empty()) {
                                    std::string cand;
                                    for (const std::string& seg : ud->scopes) {
                                        if (!cand.empty()) {
                                            cand.append("::");
                                        }
                                        cand.append(seg);
                                    }
                                    cand.append("::");
                                    cand.append(ud->name);
                                    if (isCanonicalType(cand)) {
                                        scopeStr = cand;
                                        break;
                                    }
                                }
                            }
                            if (isCanonicalType(scopeStr)) {
                                break;
                            }
                        }
                    }
                }
            }
            // [ISO/IEC 14882:2024 §6.5.3] Dereference type aliases targeting a class or enum scope.
            if (!isCanonicalType(scopeStr)) {
                if (const auto ait = aliases_.find(scopeStr); ait != aliases_.end()
                    && (ait->second.base == BaseTypeKind::Struct || ait->second.base == BaseTypeKind::Enum)
                    && !ait->second.structName.empty()) {
                    scopeStr = ait->second.structName;
                }
            }
            // [ISO/IEC 14882:2024 §6.5.2] Search enclosing classes and base classes for nested enum, class, or alias scopes.
            if (!isCanonicalType(scopeStr) && !activeStruct_.empty()) {
                auto tryClassScope = [&](const std::string& cand) -> bool {
                    if (isCanonicalType(cand)) {
                        scopeStr = cand;
                        return true;
                    }
                    if (const auto ait = aliases_.find(cand); ait != aliases_.end()
                        && (ait->second.base == BaseTypeKind::Struct || ait->second.base == BaseTypeKind::Enum)
                        && !ait->second.structName.empty()) {
                        scopeStr = ait->second.structName;
                        return true;
                    }
                    return false;
                };
                std::string prefix = activeStruct_;
                while (!prefix.empty()) {
                    if (tryClassScope(prefix + "::" + scopeStr)) {
                        break;
                    }
                    const size_t sep = prefix.rfind("::");
                    if (sep == std::string::npos) {
                        break;
                    }
                    prefix.resize(sep);
                }
                if (!isCanonicalType(scopeStr)) {
                    if (const auto sit = structs_.find(activeStruct_); sit != structs_.end() && sit->second != nullptr) {
                        std::vector<std::string> baseNames;
                        collectBaseClassNames(sit->second, structs_, baseNames);
                        for (const std::string& bName : baseNames) {
                            if (tryClassScope(bName + "::" + scopeStr)) {
                                break;
                            }
                        }
                    }
                }
            }
        }
        const std::string full = scopeStr.empty() ? qref->name : (scopeStr + "::" + qref->name);
        qref->resolvedQualifiedName = full;

        if (instantiateVarTemplate(qref, full)) {
            return true;
        }
        if (qref->hasTemplateArgs || !qref->templateArgs.empty()) {
            bool conceptRes = false;
            if (evaluateConceptId(qref, { }, { }, conceptRes)) {
                qref->isConceptId = true;
                qref->conceptValue = conceptRes;
                qref->richType = Type::fromTypeKind(TypeKind::Bool);
                qref->inferredType = TypeKind::Bool;
                qref->hasConstValue = true;
                qref->constValue = conceptRes ? 1 : 0;
                return true;
            }
        }

        int64_t cval = 0;
        if (lookupConstant(full, cval)) {
            Type constT = Type::fromTypeKind(TypeKind::Int64);
            if (!scopeStr.empty()) {
                const auto eit = enums_.find(scopeStr);
                if (eit != enums_.end() && eit->second != nullptr) {
                    constT = eit->second->underlyingType;
                    constT.base = BaseTypeKind::Enum;
                    constT.enumUnderlyingBase = eit->second->underlyingType.base;
                    constT.structName = scopeStr;
                }
            }
            if (constT.base != BaseTypeKind::Enum) {
                // [ISO/IEC 14882:2024 §9.7.1] Preserve unscoped enum type for enumerators in enclosing scope.
                if (const auto oit = unscopedEnumeratorOwners_.find(full); oit != unscopedEnumeratorOwners_.end()) {
                    const auto eit = enums_.find(oit->second);
                    if (eit != enums_.end() && eit->second != nullptr && !eit->second->name.empty()) {
                        constT = eit->second->underlyingType;
                        constT.base = BaseTypeKind::Enum;
                        constT.enumUnderlyingBase = eit->second->underlyingType.base;
                        constT.structName = oit->second;
                    }
                }
            }
            qref->richType = constT;
            qref->inferredType = constT.toTypeKind();
            qref->hasConstValue = true;
            qref->constValue = cval;
            return true;
        }
        Type gType { };
        if (lookupVar(full, gType)) {
            if (!scopeStr.empty() && !globals_.contains(full)) {
                if (const auto sit = structs_.find(scopeStr); sit != structs_.end() && sit->second != nullptr) {
                    std::vector<std::string> baseNames;
                    collectBaseClassNames(sit->second, structs_, baseNames);
                    for (const std::string& baseName : baseNames) {
                        const std::string cand = baseName + "::" + qref->name;
                        if (globals_.contains(cand)) {
                            qref->resolvedQualifiedName = cand;
                            break;
                        }
                    }
                }
            }
            qref->richType = gType;
            qref->inferredType = gType.toTypeKind();
            qref->isLValue = !gType.isArray();
            return true;
        }
        if (const auto ovIt = overloads_.find(full); ovIt != overloads_.end() && !ovIt->second.empty()) {
            // [ISO/IEC 14882:2024 §7.3.4] Qualified function designator decays to pointer.
            Type fnPtrT;
            fnPtrT.base = BaseTypeKind::Void;
            fnPtrT.pointerDepth = 1;
            qref->resolvedQualifiedName = full;
            qref->richType = fnPtrT;
            qref->inferredType = TypeKind::Int64;
            qref->isLValue = false;
            return true;
        }
        if (!qref->templateArgs.empty()) {
            const std::string fnInst = instantiateFunctionTemplate(full, qref->templateArgs, activeNamespaces_, 0);
            if (!fnInst.empty()) {
                Type fnPtrT;
                fnPtrT.base = BaseTypeKind::Void;
                fnPtrT.pointerDepth = 1;
                qref->resolvedQualifiedName = fnInst;
                qref->richType = fnPtrT;
                qref->inferredType = TypeKind::Int64;
                qref->isLValue = false;
                return true;
            }
        }
        diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, qref->location, full);
        return false;
    }

    if (auto* unary = dynamic_cast<UnaryExpr*>(expr)) {
        auto checkConstevalAddrOf = [&](FunctionDecl* targetFn) -> bool {
            if (targetFn != nullptr && targetFn->isConsteval && !inConstEvalContext_ && !inUnevaluatedContext_) {
                // [ISO/IEC 14882:2024 P2564R3] Escalate immediate-escalating functions taking &consteval_fn.
                if (activeFuncDecl_ != nullptr && !activeFuncDecl_->isConsteval
                    && (activeFuncDecl_->isTemplateInstantiation || activeFuncDecl_->isDefaulted
                        || (activeFuncDecl_->isMemberMethod && activeFuncDecl_->name == "operator()"))) {
                    activeFuncDecl_->isConsteval = true;
                } else if (activeFuncDecl_ == nullptr || !activeFuncDecl_->isConsteval) {
                    diagnostics_.emitError(DiagnosticId::ConstEvalRequired, unary->location, targetFn->qualifiedName);
                    return false;
                }
            }
            return true;
        };
        if (unary->op == UnaryOp::AddressOf) {
            if (auto* qref = dynamic_cast<QualifiedRefExpr*>(unary->operand)) {
                if (qref->scopeDecltypeExpr != nullptr && qref->scopes.empty()) {
                    const bool savedUneval = inUnevaluatedContext_;
                    inUnevaluatedContext_ = true;
                    const bool okDt = analyzeExpr(qref->scopeDecltypeExpr);
                    inUnevaluatedContext_ = savedUneval;
                    if (!okDt) {
                        return false;
                    }
                    const Type dt = resolveType(qref->scopeDecltypeExpr->richType, activeNamespaces_);
                    if ((dt.base == BaseTypeKind::Struct || dt.base == BaseTypeKind::Enum) && !dt.structName.empty()) {
                        qref->scopes.push_back(dt.structName);
                        qref->scopeHasTemplateArgs.push_back(false);
                        qref->scopeTemplateArgs.emplace_back();
                    }
                }
                std::string clsName;
                for (size_t i = 0; i < qref->scopes.size(); ++i) {
                    if (i > 0) {
                        clsName.append("::");
                    }
                    clsName.append(qref->scopes[i]);
                }
                std::string resolvedCls = clsName;
                if (!structs_.contains(resolvedCls)) {
                    scopeGraph_.resolveTypeName(clsName, activeNamespaces_, blockUsings_, resolvedCls);
                }
                const auto sit = structs_.find(resolvedCls);
                if (sit != structs_.end() && sit->second != nullptr) {
                    StructField fld;
                    bool ambig = false;
                    if (resolveFieldLookup(sit->second, qref->name, fld, ambig) && !ambig) {
                        qref->resolvedQualifiedName = sit->second->qualifiedName + "::" + fld.name;
                        qref->richType = fld.type;
                        qref->inferredType = fld.type.toTypeKind();
                        Type mpT;
                        mpT.base = BaseTypeKind::MemberPointer;
                        mpT.structName = sit->second->qualifiedName;
                        if (tu_ != nullptr && tu_->typeSystem != nullptr) {
                            const QualType clsQt = tu_->typeSystem->getRecordType(sit->second->qualifiedName);
                            const QualType memQt = fld.type.canonicalType.isValid()
                                ? fld.type.canonicalType
                                : tu_->typeSystem->internLegacyType(fld.type);
                            mpT.canonicalType = tu_->typeSystem->getMemberPointerTo(clsQt, memQt);
                        }
                        unary->richType = mpT;
                        unary->inferredType = TypeKind::Int64;
                        return true;
                    }
                    // [ISO/IEC 14882:2024 §7.6.2.2] Address of non-static member function yields pointer-to-member-function.
                    for (FunctionDecl* m : sit->second->methods) {
                        if (m != nullptr && !m->isStatic && !m->isConstructor && !m->isDestructor && m->name == qref->name) {
                            if (!checkConstevalAddrOf(m)) {
                                return false;
                            }
                            qref->resolvedQualifiedName = sit->second->qualifiedName + "::" + m->name;
                            qref->resolvedFuncDecl = m;
                            Type mpT;
                            mpT.base = BaseTypeKind::MemberPointer;
                            mpT.structName = sit->second->qualifiedName;
                            if (tu_ != nullptr && tu_->typeSystem != nullptr) {
                                const QualType clsQt = tu_->typeSystem->getRecordType(sit->second->qualifiedName);
                                const QualType retQt = m->returnRichType.canonicalType.isValid()
                                    ? m->returnRichType.canonicalType
                                    : tu_->typeSystem->internLegacyType(m->returnRichType);
                                std::vector<QualType> paramQts;
                                paramQts.reserve(m->params.size());
                                for (const ParamDecl& p : m->params) {
                                    paramQts.push_back(p.richType.canonicalType.isValid()
                                            ? p.richType.canonicalType
                                            : tu_->typeSystem->internLegacyType(p.richType));
                                }
                                const QualType fnQt = tu_->typeSystem->getFunctionType(retQt, paramQts, m->isVariadic);
                                mpT.canonicalType = tu_->typeSystem->getMemberPointerTo(clsQt, fnQt);
                            }
                            qref->richType = mpT;
                            qref->inferredType = TypeKind::Int64;
                            unary->richType = mpT;
                            unary->inferredType = TypeKind::Int64;
                            return true;
                        }
                    }
                }
            }
        }
        if (!analyzeExpr(unary->operand)) {
            return false;
        }
        const Type& opT = unary->operand->richType;
        if (unary->op == UnaryOp::AddressOf) {
            if (!unary->operand->isLValue) {
                // [ISO/IEC 14882:2024 §7.6.2.2] Allow unary & on a function designator.
                const bool isFuncRef = (dynamic_cast<const DeclRefExpr*>(unary->operand) != nullptr
                                           || dynamic_cast<const QualifiedRefExpr*>(unary->operand) != nullptr)
                    && opT.base == BaseTypeKind::Void && opT.pointerDepth == 1;
                if (isFuncRef) {
                    FunctionDecl* targetFn = nullptr;
                    std::string refName;
                    if (const auto* dr = dynamic_cast<const DeclRefExpr*>(unary->operand)) {
                        targetFn = dr->resolvedFuncDecl;
                        refName = !dr->resolvedGlobalName.empty() ? dr->resolvedGlobalName : dr->name;
                    } else if (const auto* qr = dynamic_cast<const QualifiedRefExpr*>(unary->operand)) {
                        targetFn = qr->resolvedFuncDecl;
                        refName = !qr->resolvedQualifiedName.empty() ? qr->resolvedQualifiedName : qr->name;
                    }
                    if (targetFn == nullptr && !refName.empty()) {
                        if (const auto ovIt = overloads_.find(refName); ovIt != overloads_.end()) {
                            FunctionDecl* uniqueNonFriend = nullptr;
                            size_t nonFriendCount = 0;
                            bool allConsteval = true;
                            for (const FunctionSignature& sig : ovIt->second) {
                                if (sig.decl != nullptr && !sig.decl->isFriend) {
                                    ++nonFriendCount;
                                    uniqueNonFriend = sig.decl;
                                    if (!sig.decl->isConsteval) {
                                        allConsteval = false;
                                    }
                                }
                            }
                            if (nonFriendCount == 1 || (nonFriendCount > 0 && allConsteval)) {
                                targetFn = uniqueNonFriend;
                            }
                        }
                        if (targetFn == nullptr) {
                            if (const auto fit = functions_.find(refName); fit != functions_.end()) {
                                targetFn = fit->second.decl;
                            }
                        }
                    }
                    if (!checkConstevalAddrOf(targetFn)) {
                        return false;
                    }
                    unary->richType = opT;
                    unary->inferredType = TypeKind::Int64;
                    return true;
                }
                // [ISO/IEC 14882:2024 §7.6.2.2] Allow unary & on array lvalues.
                const bool isArrLVal = opT.isArray()
                    && (dynamic_cast<const DeclRefExpr*>(unary->operand) != nullptr
                        || dynamic_cast<const QualifiedRefExpr*>(unary->operand) != nullptr
                        || dynamic_cast<const MemberExpr*>(unary->operand) != nullptr
                        || dynamic_cast<const SubscriptExpr*>(unary->operand) != nullptr);
                if (isArrLVal) {
                    Type ptrT = opT;
                    ptrT.arrayLength = 0;
                    ++ptrT.pointerDepth;
                    unary->richType = ptrT;
                    unary->inferredType = TypeKind::Int64;
                    return true;
                }
                diagnostics_.emitError(DiagnosticId::TypeMismatch, unary->location, "address-of rvalue");
                return false;
            }
            Type ptrT = opT;
            ptrT.isReference = false;
            ptrT.isRvalueRef = false;
            if (ptrT.pointerDepth == 0) {
                ptrT.isPointeeConst = ptrT.isConst;
                ptrT.isPointeeVolatile = ptrT.isVolatile;
                ptrT.isConst = false;
                ptrT.isVolatile = false;
            }
            ++ptrT.pointerDepth;
            if (tu_ != nullptr && tu_->typeSystem != nullptr && ptrT.canonicalType.isValid()) {
                ptrT.canonicalType = tu_->typeSystem->getPointerTo(ptrT.canonicalType);
            } else {
                ptrT.canonicalType = QualType { };
            }
            unary->richType = ptrT;
            unary->inferredType = TypeKind::Int64;
            return true;
        }
        if (unary->op == UnaryOp::Deref) {
            if (!opT.isPointer() && opT.base == BaseTypeKind::Struct) {
                bool ambiguous = false;
                const bool isConstRec = opT.isConst || opT.isPointeeConst;
                const FunctionSignature* sig = resolveOverload(opT.structName + "::operator*", { }, isConstRec, unary->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
                if (sig != nullptr) {
                    unary->resolvedDecl = sig->decl;
                    unary->richType = sig->returnType;
                    unary->inferredType = sig->returnType.toTypeKind();
                    // [ISO/IEC 14882:2024 §7.2.1] Rvalue reference result is an xvalue, not an lvalue.
                    unary->isLValue = unary->richType.isReference && !unary->richType.isRvalueRef;
                    return true;
                }
                std::vector<FunctionDecl*> tmplDecls;
                bool tmplAmbig = false;
                std::string tmplKey = opT.structName + "::operator*";
                if (resolveFunctionTemplateCall(tmplKey, { }, { }, tmplDecls, tmplAmbig, unary->location, false)
                    && !tmplDecls.empty() && tmplDecls[0] != nullptr) {
                    unary->resolvedDecl = tmplDecls[0];
                    unary->richType = tmplDecls[0]->returnRichType;
                    unary->inferredType = unary->richType.toTypeKind();
                    // [ISO/IEC 14882:2024 §7.2.1] Rvalue reference result is an xvalue, not an lvalue.
                    unary->isLValue = unary->richType.isReference && !unary->richType.isRvalueRef;
                    return true;
                }
                if (tmplAmbig) {
                    return false;
                }
            }
            if (!opT.isPointer()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, unary->location, "dereference non-pointer");
                return false;
            }
            Type valT = opT;
            --valT.pointerDepth;
            // [ISO/IEC 14882:2024 §7.6.2.2] Indirection yields the pointed-to object type, not a reference.
            valT.isReference = false;
            valT.isRvalueRef = false;
            if (valT.pointerDepth == 0) {
                valT.isConst = opT.isPointeeConst;
                valT.isVolatile = opT.isPointeeVolatile;
                valT.isPointeeConst = false;
                valT.isPointeeVolatile = false;
            }
            unary->richType = valT;
            unary->inferredType = valT.toTypeKind();
            unary->isLValue = true;
            return true;
        }
        if (unary->op == UnaryOp::Negate && opT.base == BaseTypeKind::Struct && !opT.isPointer()) {
            bool ambiguous = false;
            const bool isConstRec = opT.isConst || opT.isPointeeConst;
            const FunctionSignature* sig = resolveOverload(opT.structName + "::operator-", { }, isConstRec, unary->location, ambiguous);
            if (ambiguous) {
                return false;
            }
            if (sig == nullptr) {
                sig = resolveOverload("operator-", { opT }, false, unary->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
            }
            if (sig != nullptr) {
                unary->resolvedDecl = sig->decl;
                unary->richType = sig->returnType;
                unary->inferredType = sig->returnType.toTypeKind();
                return true;
            }
        }
        if (unary->op == UnaryOp::LogicalNot && opT.base == BaseTypeKind::Struct && !opT.isPointer()) {
            bool ambiguous = false;
            const bool isConstRec = opT.isConst || opT.isPointeeConst;
            const FunctionSignature* sig = resolveOverload(opT.structName + "::operator!", { }, isConstRec, unary->location, ambiguous);
            if (ambiguous) {
                return false;
            }
            if (sig != nullptr) {
                unary->resolvedDecl = sig->decl;
                unary->richType = sig->returnType;
                unary->inferredType = sig->returnType.toTypeKind();
                return true;
            }
            if (!convertToBoolIfStruct(unary->operand)) {
                return false;
            }
        }
        if ((unary->op == UnaryOp::BitNot || unary->op == UnaryOp::Negate || unary->op == UnaryOp::Plus)
            && (opT.base == BaseTypeKind::Struct || opT.base == BaseTypeKind::Enum) && !opT.isPointer()) {
            // [ISO/IEC 14882:2024 §12.2.2.2 / §6.5.4] Resolve overloaded unary operators via member and ADL lookup.
            const std::string opName = (unary->op == UnaryOp::BitNot)
                ? "operator~"
                : ((unary->op == UnaryOp::Negate) ? "operator-" : "operator+");
            if (opT.base == BaseTypeKind::Struct) {
                bool ambiguous = false;
                const bool isConstRec = opT.isConst || opT.isPointeeConst;
                const FunctionSignature* memSig = resolveOverload(opT.structName + "::" + opName, { }, isConstRec, unary->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
                if (memSig != nullptr) {
                    unary->resolvedDecl = memSig->decl;
                    unary->richType = memSig->returnType;
                    unary->inferredType = memSig->returnType.toTypeKind();
                    return true;
                }
            }
            std::vector<FunctionDecl*> freeDecls;
            scopeGraph_.collectUnqualifiedFunctions(opName, activeNamespaces_, blockUsings_, freeDecls);
            scopeGraph_.collectADLFunctions(opName, { opT }, structs_, tu_ != nullptr ? tu_->typeSystem : nullptr, freeDecls);
            if (!freeDecls.empty()) {
                std::vector<OverloadCandidate> cands;
                for (FunctionDecl* fn : freeDecls) {
                    if (fn == nullptr || fn->params.size() != 1u) {
                        continue;
                    }
                    OverloadCandidate c;
                    c.decl = fn;
                    c.isTemplateInstantiation = fn->isTemplateInstantiation;
                    c.resolvedKey = fn->qualifiedName.empty() ? opName : fn->qualifiedName;
                    c.icsList.push_back(buildICS(unary->operand, opT, fn->params[0].richType, true, false, c.isTemplateInstantiation));
                    cands.push_back(std::move(c));
                }
                bool ambiguous = false;
                const OverloadCandidate* win = resolveOverloadCandidates(cands, false, unary->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
                if (win != nullptr && win->decl != nullptr) {
                    unary->resolvedDecl = win->decl;
                    unary->richType = win->decl->returnRichType;
                    unary->inferredType = win->decl->returnRichType.toTypeKind();
                    unary->isLValue = unary->richType.isReference && !unary->richType.isRvalueRef;
                    return true;
                }
            }
        }
        const Type& checkedOpT = unary->operand->richType;
        if (!isScalarOrPointer(checkedOpT)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, unary->location, "unary operand");
            return false;
        }
        if (unary->op == UnaryOp::BitNot && checkedOpT.isFloatingPoint()) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, unary->location, "bitwise not on float");
            return false;
        }
        // [ISO/IEC 14882:2024 §7.6.2.1] Unary arithmetic and bitwise operators yield non-reference prvalues.
        Type opVal = checkedOpT;
        opVal.isReference = false;
        opVal.isRvalueRef = false;
        if (unary->op == UnaryOp::LogicalNot) {
            unary->richType = Type::fromTypeKind(TypeKind::Bool);
            unary->inferredType = TypeKind::Bool;
        } else if (opVal.isFloatingPoint()) {
            unary->richType = opVal;
            unary->inferredType = opVal.toTypeKind();
        } else {
            if (const auto* bfMem = dynamic_cast<const MemberExpr*>(unary->operand);
                bfMem != nullptr && bfMem->isBitfield && bfMem->bitWidth < 32u
                && opVal.isIntegral() && opVal.base != BaseTypeKind::Enum) {
                // [ISO/IEC 14882:2024 §7.3.7/5] Promote narrow integral bit-fields to int.
                unary->richType = Type::fromTypeKind(TypeKind::Int32);
            } else {
                unary->richType = (opVal.scalarSizeBytes() < 4) ? Type::fromTypeKind(TypeKind::Int32) : opVal;
            }
            unary->inferredType = unary->richType.toTypeKind();
        }
        return true;
    }

    if (auto* inc = dynamic_cast<IncDecExpr*>(expr)) {
        if (!analyzeExpr(inc->operand) || !inc->operand->isLValue) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, inc->location, "inc/dec operand");
            return false;
        }
        const Type& opT = inc->operand->richType;
        if (opT.base == BaseTypeKind::Struct && !opT.isPointer()) {
            const std::string opName = inc->isIncrement ? "operator++" : "operator--";
            std::vector<Type> memArgs;
            if (!inc->isPrefix) {
                memArgs.push_back(Type::fromTypeKind(TypeKind::Int32));
            }
            bool ambiguous = false;
            const FunctionSignature* sig = resolveOverload(opT.structName + "::" + opName, memArgs, false, inc->location, ambiguous);
            if (ambiguous) {
                return false;
            }
            if (sig == nullptr) {
                std::vector<Type> freeArgs { opT };
                if (!inc->isPrefix) {
                    freeArgs.push_back(Type::fromTypeKind(TypeKind::Int32));
                }
                sig = resolveOverload(opName, freeArgs, false, inc->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
            }
            if (sig == nullptr) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, inc->location, "inc/dec operand");
                return false;
            }
            inc->resolvedDecl = sig->decl;
            inc->richType = sig->returnType;
            inc->inferredType = sig->returnType.toTypeKind();
            inc->isLValue = inc->richType.isReference && !inc->richType.isRvalueRef;
            return true;
        }
        if (!isScalarOrPointer(opT)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, inc->location, "inc/dec operand");
            return false;
        }
        inc->richType = opT;
        inc->inferredType = inc->richType.toTypeKind();
        inc->isLValue = inc->isPrefix;
        return true;
    }

    if (auto* cast = dynamic_cast<CastExpr*>(expr)) {
        if (cast->targetType.base == BaseTypeKind::Auto) {
            // [ISO/IEC 14882:2024 §9.2.9.4] decltype(auto) is invalid in cast target.
            diagnostics_.emitError(DiagnosticId::TypeMismatch, cast->location, "decltype(auto) cast");
            return false;
        }
        if (!analyzeExpr(cast->expr)) {
            return false;
        }
        cast->targetType = resolveType(cast->targetType, activeNamespaces_);
        // [ISO/IEC 14882:2024 §7.6.1.9/4] Deduce bound 1 for static_cast<T[]>(expr).
        if ((cast->kind == CastKind::Static || cast->kind == CastKind::CStyle)
            && cast->targetType.isUnboundedArray && !cast->targetType.isPointer() && !cast->targetType.isReference) {
            cast->targetType.arrayLength = 1u;
            cast->targetType.isUnboundedArray = false;
            if (tu_ != nullptr && tu_->typeSystem != nullptr && cast->targetType.canonicalType.isValid()
                && tu_->typeSystem->kindOf(cast->targetType.canonicalType) == TypeNodeKind::Array) {
                const QualType elemQt = tu_->typeSystem->nodeOf(cast->targetType.canonicalType.id).elementType;
                cast->targetType.canonicalType = tu_->typeSystem->getArrayOf(elemQt, 1u);
            }
        }
        if (cast->targetType.base == BaseTypeKind::Bool && !cast->targetType.isPointer()) {
            if (!convertToBoolIfStruct(cast->expr)) {
                return false;
            }
        }
        const Type& srcBase = cast->expr->richType;
        const Type& dstBase = cast->targetType;
        if (srcBase.isPointer() == dstBase.isPointer()
            && (srcBase.isPointer() || dstBase.isReference)
            && srcBase.base == BaseTypeKind::Struct && dstBase.base == BaseTypeKind::Struct
            && srcBase.structName != dstBase.structName) {
            uint64_t off = 0;
            bool ambig = false;
            AccessSpecifier acc = AccessSpecifier::Public;
            if (isDerivedFrom(srcBase.structName, dstBase.structName)) {
                if (!findBaseSubobjectOffset(srcBase.structName, dstBase.structName, off, ambig, acc)) {
                    if (ambig) {
                        diagnostics_.emitError(DiagnosticId::AmbiguousMember, cast->location, dstBase.structName);
                        return false;
                    }
                } else {
                    if (acc == AccessSpecifier::Private && !isFriendOf(srcBase.structName)) {
                        diagnostics_.emitError(DiagnosticId::AccessViolation, cast->location, dstBase.structName);
                        return false;
                    }
                    cast->baseOffsetDelta = static_cast<int64_t>(off);
                }
            } else if (isDerivedFrom(dstBase.structName, srcBase.structName)) {
                if (!findBaseSubobjectOffset(dstBase.structName, srcBase.structName, off, ambig, acc)) {
                    if (ambig) {
                        diagnostics_.emitError(DiagnosticId::AmbiguousMember, cast->location, dstBase.structName);
                        return false;
                    }
                } else {
                    if (acc == AccessSpecifier::Private && !isFriendOf(dstBase.structName)) {
                        diagnostics_.emitError(DiagnosticId::AccessViolation, cast->location, srcBase.structName);
                        return false;
                    }
                    cast->baseOffsetDelta = -static_cast<int64_t>(off);
                }
            }
        }
        cast->richType = cast->targetType;
        cast->inferredType = cast->targetType.toTypeKind();
        // [ISO/IEC 14882:2024 §7.6.1.9/1] A cast to an lvalue reference type is an lvalue.
        cast->isLValue = cast->targetType.isReference && !cast->targetType.isRvalueRef;
        return true;
    }

    if (auto* offExpr = dynamic_cast<OffsetofExpr*>(expr)) {
        offExpr->targetType = resolveType(offExpr->targetType, activeNamespaces_);
        int64_t evalOff = 0;
        if (!evalConstExpr(offExpr, evalOff)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, offExpr->location, "__builtin_offsetof");
            return false;
        }
        offExpr->computedOffset = static_cast<uint64_t>(evalOff);
        Type t { };
        t.base = BaseTypeKind::UInt64;
        offExpr->richType = t;
        offExpr->inferredType = TypeKind::Int64;
        offExpr->hasConstValue = true;
        offExpr->constValue = evalOff;
        return true;
    }

    if (auto* bva = dynamic_cast<BuiltinVaExpr*>(expr)) {
        if (!analyzeExpr(bva->listExpr)) {
            return false;
        }
        if (bva->kind == VaBuiltinKind::Start || bva->kind == VaBuiltinKind::Copy) {
            if (!analyzeExpr(bva->secondExpr)) {
                return false;
            }
        }
        if (bva->kind == VaBuiltinKind::Start && (activeFuncDecl_ == nullptr || !activeFuncDecl_->isVariadic)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, bva->location, "__builtin_va_start");
            return false;
        }
        if (bva->kind == VaBuiltinKind::Arg) {
            bva->targetType = resolveType(bva->targetType, activeNamespaces_);
            bva->richType = bva->targetType;
            bva->inferredType = bva->richType.toTypeKind();
            bva->isLValue = false;
        } else {
            bva->richType = Type::fromTypeKind(TypeKind::Void);
            bva->inferredType = TypeKind::Void;
            bva->isLValue = false;
        }
        return true;
    }

    if (auto* sz = dynamic_cast<SizeofExpr*>(expr)) {
        if (sz->isPackSize) {
            Type t { };
            t.base = BaseTypeKind::UInt64;
            sz->richType = t;
            sz->inferredType = TypeKind::Int64;
            return true;
        }
        if (sz->isType) {
            sz->queryType = resolveType(sz->queryType, activeNamespaces_);
            // [ISO/IEC 14882:2024 §7.6.2.5/2] sizeof(reference) yields the size of the referenced type.
            Type qT = sz->queryType;
            qT.isReference = false;
            qT.isRvalueRef = false;
            sz->computedSize = typeSizeAndAlign(qT).first;
        } else {
            const bool prevUneval = inUnevaluatedContext_;
            inUnevaluatedContext_ = true;
            const bool ok = analyzeExpr(sz->queryExpr);
            inUnevaluatedContext_ = prevUneval;
            if (!ok) {
                return false;
            }
            Type qT = sz->queryExpr->richType;
            qT.isReference = false;
            qT.isRvalueRef = false;
            sz->computedSize = typeSizeAndAlign(qT).first;
        }
        Type t { };
        t.base = BaseTypeKind::UInt64;
        sz->richType = t;
        sz->inferredType = TypeKind::Int64;
        return true;
    }

    if (auto* nx = dynamic_cast<NoexceptExpr*>(expr)) {
        // [ISO/IEC 14882:2024 §7.6.2.7] Evaluate noexcept(expr) in an unevaluated context.
        const bool savedUneval = inUnevaluatedContext_;
        inUnevaluatedContext_ = true;
        const bool ok = analyzeExpr(nx->operand);
        inUnevaluatedContext_ = savedUneval;
        if (!ok) {
            return false;
        }
        auto isExprNothrow = [&](auto& self, const Expr* e) -> bool {
            if (e == nullptr) {
                return true;
            }
            if (dynamic_cast<const ThrowExpr*>(e) != nullptr) {
                return false;
            }
            if (const auto* call = dynamic_cast<const CallExpr*>(e)) {
                if (call->resolvedDecl != nullptr && !call->resolvedDecl->isNoexcept) {
                    return false;
                }
                for (const Expr* a : call->args) {
                    if (!self(self, a)) {
                        return false;
                    }
                }
                return true;
            }
            if (const auto* ne = dynamic_cast<const NewExpr*>(e)) {
                if (ne->placementAddr == nullptr) {
                    return false;
                }
                if (!self(self, ne->placementAddr)) {
                    return false;
                }
                for (const Expr* a : ne->args) {
                    if (!self(self, a)) {
                        return false;
                    }
                }
                return true;
            }
            if (const auto* dc = dynamic_cast<const DynamicCastExpr*>(e)) {
                if (dc->targetType.isReference) {
                    return false;
                }
                return self(self, dc->expr);
            }
            if (const auto* cast = dynamic_cast<const CastExpr*>(e)) {
                return self(self, cast->expr);
            }
            if (const auto* un = dynamic_cast<const UnaryExpr*>(e)) {
                return self(self, un->operand);
            }
            if (const auto* bin = dynamic_cast<const BinaryExpr*>(e)) {
                return self(self, bin->lhs) && self(self, bin->rhs);
            }
            if (const auto* tern = dynamic_cast<const TernaryExpr*>(e)) {
                return self(self, tern->condition) && self(self, tern->thenExpr) && self(self, tern->elseExpr);
            }
            if (const auto* fold = dynamic_cast<const FoldExpr*>(e)) {
                return self(self, fold->init) && self(self, fold->pattern);
            }
            if (dynamic_cast<const NoexceptExpr*>(e) != nullptr
                || dynamic_cast<const SizeofExpr*>(e) != nullptr
                || dynamic_cast<const AlignofExpr*>(e) != nullptr
                || dynamic_cast<const TypeTraitExpr*>(e) != nullptr) {
                return true;
            }
            return true;
        };
        const bool isNothrow = isExprNothrow(isExprNothrow, nx->operand);
        nx->evaluatedValue = isNothrow;
        nx->richType = Type::fromTypeKind(TypeKind::Bool);
        nx->inferredType = TypeKind::Bool;
        nx->hasConstValue = true;
        nx->constValue = isNothrow ? 1 : 0;
        return true;
    }

    if (auto* al = dynamic_cast<AlignofExpr*>(expr)) {
        al->queryType = resolveType(al->queryType, activeNamespaces_);
        al->computedAlign = typeSizeAndAlign(al->queryType).second;
        Type t { };
        t.base = BaseTypeKind::UInt64;
        al->richType = t;
        al->inferredType = TypeKind::Int64;
        return true;
    }

    if (auto* tt = dynamic_cast<TypeTraitExpr*>(expr)) {
        tt->lhsType = resolveType(tt->lhsType, activeNamespaces_);
        if (tt->hasRhsType) {
            tt->rhsType = resolveType(tt->rhsType, activeNamespaces_);
        }
        for (Type& extra : tt->extraArgs) {
            extra = resolveType(extra, activeNamespaces_);
        }
        tt->computedValue = evaluateTypeTrait(tt->kind, tt->lhsType, tt->rhsType, tt->extraArgs);
        tt->richType = Type::fromTypeKind(TypeKind::Bool);
        tt->inferredType = TypeKind::Bool;
        return true;
    }

    if (auto* mem = dynamic_cast<MemberExpr*>(expr)) {
        if (!analyzeExpr(mem->base)) {
            return false;
        }
        Type baseT = mem->base->richType;
        if (mem->isArrow) {
            // [ISO/IEC 14882:2024 §12.4.5] Iteratively drill through class-returning operator->() with bounded hops.
            int arrowHops = 0;
            constexpr int kMaxArrowHops = 64;
            while (!baseT.isPointer() && baseT.base == BaseTypeKind::Struct && arrowHops < kMaxArrowHops) {
                bool ambiguous = false;
                const bool isConstRec = baseT.isConst || baseT.isPointeeConst;
                FunctionDecl* arrowDecl = nullptr;
                Type arrowRet { };
                const FunctionSignature* arrowSig = resolveOverload(baseT.structName + "::operator->", { }, isConstRec, mem->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
                if (arrowSig != nullptr && arrowSig->decl != nullptr) {
                    arrowDecl = arrowSig->decl;
                    arrowRet = arrowSig->returnType;
                } else if (arrowSig == nullptr) {
                    std::vector<FunctionDecl*> tmplDecls;
                    bool tmplAmbig = false;
                    std::string tmplKey = baseT.structName + "::operator->";
                    const size_t savedDiags = diagnostics_.snapshot();
                    const bool okTmpl = resolveFunctionTemplateCall(tmplKey, { }, { }, tmplDecls, tmplAmbig, mem->location, true);
                    diagnostics_.restore(savedDiags);
                    if (okTmpl && !tmplDecls.empty() && tmplDecls[0] != nullptr) {
                        arrowDecl = tmplDecls[0];
                        arrowRet = arrowDecl->returnRichType;
                    }
                }
                if (arrowDecl == nullptr) {
                    break;
                }
                Type effRet = arrowRet;
                effRet.isReference = false;
                effRet.isRvalueRef = false;
                if (effRet.isPointer()) {
                    if (effRet.isArray() || effRet.isUnboundedArray) {
                        // [ISO/IEC 14882:2024 §7.6.1.5] Arrow member access cannot dereference a pointer to array.
                        diagnostics_.emitError(DiagnosticId::TypeMismatch, mem->location, mem->memberName);
                        return false;
                    }
                    mem->resolvedDecl = arrowDecl;
                    baseT = effRet;
                    break;
                }
                if (effRet.base == BaseTypeKind::Struct) {
                    auto interMem = std::make_unique<MemberExpr>();
                    interMem->location = mem->location;
                    interMem->base = mem->base;
                    interMem->memberName = "operator->";
                    interMem->isArrow = false;
                    MemberExpr* interMemRaw = interMem.get();
                    tu_->synthesizedNodes.push_back(std::move(interMem));

                    auto interCall = std::make_unique<CallExpr>();
                    interCall->location = mem->location;
                    interCall->callee = "operator->";
                    interCall->calleeExpr = interMemRaw;
                    interCall->resolvedDecl = arrowDecl;
                    interCall->resolvedCallee = arrowDecl->qualifiedName;
                    interCall->richType = arrowRet;
                    interCall->inferredType = arrowRet.toTypeKind();
                    interCall->isLValue = arrowRet.isReference && !arrowRet.isRvalueRef;
                    mem->base = interCall.get();
                    tu_->synthesizedNodes.push_back(std::move(interCall));
                    baseT = effRet;
                    ++arrowHops;
                    continue;
                }
                break;
            }
            if (!baseT.isPointer()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, mem->location, "arrow on non-pointer");
                return false;
            }
            --baseT.pointerDepth;
        }
        if (baseT.base != BaseTypeKind::Struct) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, mem->location, "member on non-struct");
            return false;
        }
        const auto sit = structs_.find(baseT.structName);
        if (sit == structs_.end() || sit->second == nullptr) {
            diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, mem->location, baseT.structName);
            return false;
        }
        StructField fld;
        bool ambig = false;
        if (!resolveFieldLookup(sit->second, mem->memberName, fld, ambig)) {
            if (!ambig) {
                std::queue<std::string> cQueue;
                std::unordered_set<std::string> cSeen;
                cQueue.push(sit->second->qualifiedName);
                cSeen.insert(sit->second->qualifiedName);
                while (!cQueue.empty()) {
                    const std::string curName = std::move(cQueue.front());
                    cQueue.pop();
                    if (const auto cit = constants_.find(curName + "::" + mem->memberName); cit != constants_.end()) {
                        Type constT { };
                        constT.base = BaseTypeKind::UInt64;
                        if (const auto csit = structs_.find(curName); csit != structs_.end() && csit->second != nullptr) {
                            for (const VarDeclStmt* sc : csit->second->staticConstants) {
                                if (sc != nullptr && sc->name == mem->memberName) {
                                    constT = sc->richType;
                                    break;
                                }
                            }
                        }
                        mem->richType = constT;
                        mem->inferredType = constT.toTypeKind();
                        mem->isLValue = false;
                        mem->hasConstValue = true;
                        mem->constValue = cit->second;
                        return true;
                    }
                    if (const auto bsit = structs_.find(curName); bsit != structs_.end() && bsit->second != nullptr) {
                        if (!bsit->second->baseStructName.empty() && cSeen.insert(bsit->second->baseStructName).second) {
                            cQueue.push(bsit->second->baseStructName);
                        }
                        for (const BaseClassSpec& bs : bsit->second->bases) {
                            if (!bs.baseName.empty() && cSeen.insert(bs.baseName).second) {
                                cQueue.push(bs.baseName);
                            }
                        }
                    }
                }
            }
            diagnostics_.emitError(
                ambig ? DiagnosticId::AmbiguousMember : DiagnosticId::UndeclaredIdentifier,
                mem->location,
                mem->memberName);
            return false;
        }
        if (!checkMemberAccess(fld.ownerStruct, fld.access, mem->location, baseT.structName + "::" + mem->memberName)) {
            return false;
        }
        mem->resolvedOffsetBytes = fld.offsetBytes;
        mem->isBitfield = fld.isBitfield;
        mem->bitOffset = fld.bitOffset;
        mem->bitWidth = fld.bitfieldWidthBits;
        mem->bitStorageSizeBytes = fld.isBitfield ? std::max<uint64_t>(1u, typeSizeAndAlign(fld.type).first) : 0u;
        mem->richType = fld.type;
        const bool baseIsConst = mem->isArrow ? mem->base->richType.isPointeeConst : mem->base->richType.isConst;
        if (baseIsConst && !fld.isMutable) {
            mem->richType.isConst = true;
        }
        mem->inferredType = fld.type.toTypeKind();
        mem->isLValue = true;
        return true;
    }

    if (auto* sub = dynamic_cast<SubscriptExpr*>(expr)) {
        if (!analyzeExpr(sub->base)) {
            return false;
        }
        const Type& baseT = sub->base->richType;
        if (sub->indices.size() != 1U) {
            std::vector<Type> argTypes;
            argTypes.reserve(sub->indices.size());
            for (Expr* idx : sub->indices) {
                if (!analyzeExpr(idx)) {
                    return false;
                }
                argTypes.push_back(idx->richType);
            }
            if (baseT.base == BaseTypeKind::Struct && !baseT.isPointer()) {
                const std::string opSym = baseT.structName + "::operator[]";
                const bool isConstRec = baseT.isConst || baseT.isPointeeConst;
                bool ambiguous = false;
                const FunctionSignature* sig = resolveOverload(opSym, argTypes, isConstRec, sub->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
                if (sig != nullptr) {
                    if (sig->decl != nullptr) {
                        for (size_t i = 0; i < sub->indices.size() && i < sig->decl->params.size(); ++i) {
                            if (!materializeOperandConversion(sub->indices[i], sig->decl->params[i].richType, sig->decl->isTemplateInstantiation)) {
                                return false;
                            }
                        }
                    }
                    sub->resolvedDecl = sig->decl;
                    sub->resolvedOperatorSymbol = sig->isConstMethod ? (opSym + "#const") : opSym;
                    sub->richType = sig->returnType;
                    sub->inferredType = sub->richType.toTypeKind();
                    sub->isLValue = sub->richType.isReference && !sub->richType.isRvalueRef;
                    return true;
                }
            }
            diagnostics_.emitError(DiagnosticId::TypeMismatch, sub->location, "multi-dimensional subscript");
            return false;
        }
        if (!analyzeExpr(sub->index)) {
            return false;
        }
        // [ISO/IEC 14882:2024 §12.4.6] Check overloaded member operator[] before built-in scalar index rules.
        if (baseT.base == BaseTypeKind::Struct && !baseT.isPointer()) {
            const std::string opSym = baseT.structName + "::operator[]";
            const bool isConstRec = baseT.isConst || baseT.isPointeeConst;
            bool ambiguous = false;
            const FunctionSignature* sig = resolveOverload(opSym, { sub->index->richType }, isConstRec, sub->location, ambiguous);
            if (ambiguous) {
                return false;
            }
            if (sig != nullptr) {
                if (sig->decl != nullptr && !sig->decl->params.empty()) {
                    if (!materializeOperandConversion(sub->index, sig->decl->params[0].richType, sig->decl->isTemplateInstantiation)) {
                        return false;
                    }
                    if (sub->indices.size() == 1u) {
                        sub->indices[0] = sub->index;
                    }
                }
                sub->resolvedDecl = sig->decl;
                sub->resolvedOperatorSymbol = sig->isConstMethod ? (opSym + "#const") : opSym;
                sub->richType = sig->returnType;
                sub->inferredType = sub->richType.toTypeKind();
                sub->isLValue = sub->richType.isReference && !sub->richType.isRvalueRef;
                return true;
            }
        }
        if (!isScalarOrPointer(sub->index->richType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, sub->location, "subscript index");
            return false;
        }
        const bool isCanonicalArray = tu_ != nullptr && tu_->typeSystem != nullptr
            && baseT.canonicalType.isValid()
            && tu_->typeSystem->kindOf(baseT.canonicalType) == TypeNodeKind::Array;
        if (baseT.isPointer() || baseT.isArray() || isCanonicalArray) {
            Type elemT = baseT;
            // [ISO/IEC 14882:2024 §7.6.1.2] Built-in subscript yields the element object type, not a reference.
            elemT.isReference = false;
            elemT.isRvalueRef = false;
            elemT.arrayLengthParam.clear();
            elemT.arrayLengthExpr = nullptr;
            if (elemT.isArray() || isCanonicalArray) {
                elemT.arrayLength = 0;
                if (tu_ != nullptr && tu_->typeSystem != nullptr && baseT.canonicalType.isValid()
                    && tu_->typeSystem->kindOf(baseT.canonicalType) == TypeNodeKind::Array) {
                    const QualType unwrapped = tu_->typeSystem->nodeOf(baseT.canonicalType.id).elementType;
                    elemT.canonicalType = unwrapped;
                    if (unwrapped.isValid() && tu_->typeSystem->kindOf(unwrapped) == TypeNodeKind::Array) {
                        const auto& arrNode = tu_->typeSystem->nodeOf(unwrapped.id);
                        elemT.arrayLength = arrNode.arrayLength;
                        elemT.arrayLengthParam = arrNode.arrayLengthParam;
                    }
                }
            } else {
                --elemT.pointerDepth;
                elemT.isConst = baseT.isPointeeConst;
                elemT.isVolatile = baseT.isPointeeVolatile;
                elemT.isPointeeConst = false;
                elemT.isPointeeVolatile = false;
                if (tu_ != nullptr && tu_->typeSystem != nullptr && baseT.canonicalType.isValid()
                    && tu_->typeSystem->kindOf(baseT.canonicalType) == TypeNodeKind::Pointer) {
                    const QualType unwrapped = tu_->typeSystem->nodeOf(baseT.canonicalType.id).pointee;
                    elemT.canonicalType = unwrapped;
                    if (unwrapped.isValid() && tu_->typeSystem->kindOf(unwrapped) == TypeNodeKind::Array) {
                        const auto& arrNode = tu_->typeSystem->nodeOf(unwrapped.id);
                        elemT.arrayLength = arrNode.arrayLength;
                        elemT.arrayLengthParam = arrNode.arrayLengthParam;
                    }
                }
            }
            sub->richType = elemT;
            sub->inferredType = elemT.toTypeKind();
            sub->isLValue = true;
            return true;
        }
        if (baseT.base == BaseTypeKind::Struct) {
            const std::string opSym = baseT.structName + "::operator[]";
            const bool isConstRec = baseT.isConst || baseT.isPointeeConst;
            bool ambiguous = false;
            const FunctionSignature* sig = resolveOverload(opSym, { sub->index->richType }, isConstRec, sub->location, ambiguous);
            if (ambiguous) {
                return false;
            }
            if (sig != nullptr) {
                if (sig->decl != nullptr && !sig->decl->params.empty()) {
                    if (!materializeOperandConversion(sub->index, sig->decl->params[0].richType, sig->decl->isTemplateInstantiation)) {
                        return false;
                    }
                    if (sub->indices.size() == 1u) {
                        sub->indices[0] = sub->index;
                    }
                }
                sub->resolvedDecl = sig->decl;
                sub->resolvedOperatorSymbol = sig->isConstMethod ? (opSym + "#const") : opSym;
                sub->richType = sig->returnType;
                sub->inferredType = sub->richType.toTypeKind();
                sub->isLValue = sub->richType.isReference && !sub->richType.isRvalueRef;
                return true;
            }
        }
        diagnostics_.emitError(DiagnosticId::TypeMismatch, sub->location, "subscript base");
        return false;
    }

    if (auto* errExpr = dynamic_cast<ErrorExpr*>(expr)) {
        errExpr->isLValue = false;
        errExpr->hasConstValue = false;
        return false;
    }

    if (auto* ad = dynamic_cast<AutoDecayExpr*>(expr)) {
        if (!analyzeExpr(ad->operand)) {
            return false;
        }
        Type t = ad->operand->richType;
        t.isReference = false;
        t.isRvalueRef = false;
        t.isConst = false;
        t.isVolatile = false;
        if (t.isArray()) {
            t.arrayLength = 0;
            ++t.pointerDepth;
        }
        ad->richType = t;
        ad->inferredType = t.toTypeKind();
        ad->isLValue = false;
        ad->hasConstValue = ad->operand->hasConstValue;
        ad->constValue = ad->operand->constValue;
        return true;
    }

    if (auto* fe = dynamic_cast<FoldExpr*>(expr)) {
        diagnostics_.emitError(DiagnosticId::TypeMismatch, fe->location, "unexpanded fold expression");
        return false;
    }

    if (auto* tern = dynamic_cast<TernaryExpr*>(expr)) {
        if (!analyzeExpr(tern->condition) || !convertToBoolIfStruct(tern->condition)
            || !analyzeExpr(tern->thenExpr) || !analyzeExpr(tern->elseExpr)) {
            return false;
        }
        if (!isScalarOrPointer(tern->condition->richType)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, tern->location, "ternary condition");
            return false;
        }
        if (tern->thenExpr->richType.base == BaseTypeKind::Void && !tern->thenExpr->richType.isPointer()
            && tern->elseExpr->richType.base == BaseTypeKind::Void && !tern->elseExpr->richType.isPointer()) {
            // [ISO/IEC 14882:2024 §7.6.16] Conditional expression with both void operands has type void.
            tern->richType = Type::fromTypeKind(TypeKind::Void);
        } else if (dynamic_cast<const ThrowExpr*>(tern->thenExpr) != nullptr
            && dynamic_cast<const ThrowExpr*>(tern->elseExpr) == nullptr) {
            // [ISO/IEC 14882:2024 §7.6.16/2] Throw branch adopts the other operand type and value category.
            tern->richType = tern->elseExpr->richType;
            tern->isLValue = tern->elseExpr->isLValue;
        } else if (dynamic_cast<const ThrowExpr*>(tern->elseExpr) != nullptr
            && dynamic_cast<const ThrowExpr*>(tern->thenExpr) == nullptr) {
            tern->richType = tern->thenExpr->richType;
            tern->isLValue = tern->thenExpr->isLValue;
        } else if (tern->thenExpr->isLValue && tern->elseExpr->isLValue
            && tern->thenExpr->richType.base == tern->elseExpr->richType.base
            && tern->thenExpr->richType.pointerDepth == tern->elseExpr->richType.pointerDepth
            && tern->thenExpr->richType.structName == tern->elseExpr->richType.structName) {
            tern->richType = tern->thenExpr->richType;
            tern->isLValue = true;
        } else if (tern->thenExpr->richType.isReference && tern->thenExpr->richType.isRvalueRef
            && tern->elseExpr->richType.isReference && tern->elseExpr->richType.isRvalueRef
            && tern->thenExpr->richType.base == tern->elseExpr->richType.base
            && tern->thenExpr->richType.pointerDepth == tern->elseExpr->richType.pointerDepth
            && tern->thenExpr->richType.structName == tern->elseExpr->richType.structName) {
            // [ISO/IEC 14882:2024 §7.6.16/4] Matching xvalue operands yield an xvalue T&&.
            tern->richType = tern->thenExpr->richType;
            tern->isLValue = false;
        } else if (tern->thenExpr->richType.base == BaseTypeKind::Struct && !tern->thenExpr->richType.isPointer()
            && !(tern->elseExpr->richType.base == BaseTypeKind::Struct && !tern->elseExpr->richType.isPointer())) {
            // [ISO/IEC 14882:2024 §7.6.16/5] Convert non-class branch to class prvalue type when valid (e.g., cond ? string : const char*).
            Type st = tern->thenExpr->richType;
            st.isReference = false;
            st.isRvalueRef = false;
            st.isConst = false;
            st.isPointeeConst = false;
            st.canonicalType = QualType { };
            if (buildICS(tern->elseExpr, tern->elseExpr->richType, st, true, false, false).isValid()) {
                if (!materializeOperandConversion(tern->elseExpr, st, false)) {
                    return false;
                }
                tern->richType = st;
            } else {
                Type targetT = tern->elseExpr->richType;
                targetT.isReference = false;
                targetT.isRvalueRef = false;
                targetT.isConst = false;
                targetT.canonicalType = QualType { };
                if (buildICS(tern->thenExpr, tern->thenExpr->richType, targetT, true, false, false).isValid()) {
                    // [ISO/IEC 14882:2024 §7.6.16/5] Convert class branch to non-class target type (e.g., proxy operator bool()).
                    if (!materializeOperandConversion(tern->thenExpr, targetT, false)) {
                        return false;
                    }
                    tern->richType = targetT;
                } else if (tern->elseExpr->richType.isPointer()) {
                    tern->richType = tern->elseExpr->richType;
                } else {
                    tern->richType = promoteScalarTypes(tern->thenExpr->richType, tern->elseExpr->richType);
                }
            }
        } else if (tern->elseExpr->richType.base == BaseTypeKind::Struct && !tern->elseExpr->richType.isPointer()
            && !(tern->thenExpr->richType.base == BaseTypeKind::Struct && !tern->thenExpr->richType.isPointer())) {
            Type st = tern->elseExpr->richType;
            st.isReference = false;
            st.isRvalueRef = false;
            st.isConst = false;
            st.isPointeeConst = false;
            st.canonicalType = QualType { };
            if (buildICS(tern->thenExpr, tern->thenExpr->richType, st, true, false, false).isValid()) {
                if (!materializeOperandConversion(tern->thenExpr, st, false)) {
                    return false;
                }
                tern->richType = st;
            } else {
                Type targetT = tern->thenExpr->richType;
                targetT.isReference = false;
                targetT.isRvalueRef = false;
                targetT.isConst = false;
                targetT.canonicalType = QualType { };
                if (buildICS(tern->elseExpr, tern->elseExpr->richType, targetT, true, false, false).isValid()) {
                    // [ISO/IEC 14882:2024 §7.6.16/5] Convert class branch to non-class target type (e.g., proxy operator bool()).
                    if (!materializeOperandConversion(tern->elseExpr, targetT, false)) {
                        return false;
                    }
                    tern->richType = targetT;
                } else if (tern->thenExpr->richType.isPointer()) {
                    tern->richType = tern->thenExpr->richType;
                } else {
                    tern->richType = promoteScalarTypes(tern->thenExpr->richType, tern->elseExpr->richType);
                }
            }
        } else if (tern->thenExpr->richType.isPointer()) {
            tern->richType = tern->thenExpr->richType;
        } else if (tern->elseExpr->richType.isPointer()) {
            tern->richType = tern->elseExpr->richType;
        } else if (tern->thenExpr->richType.base == BaseTypeKind::Struct && !tern->thenExpr->richType.isPointer()
            && tern->elseExpr->richType.base == BaseTypeKind::Struct && !tern->elseExpr->richType.isPointer()
            && tern->thenExpr->richType.structName == tern->elseExpr->richType.structName) {
            tern->richType = tern->thenExpr->richType;
            tern->richType.isReference = false;
            tern->richType.isRvalueRef = false;
            tern->richType.isPointeeConst = false;
            tern->richType.canonicalType = QualType { };
        } else if (tern->thenExpr->richType.base == BaseTypeKind::Enum && !tern->thenExpr->richType.isPointer()
            && tern->elseExpr->richType.base == BaseTypeKind::Enum && !tern->elseExpr->richType.isPointer()
            && tern->thenExpr->richType.structName == tern->elseExpr->richType.structName) {
            // [ISO/IEC 14882:2024 §7.6.16] Conditional expression of matching enum types preserves that enum type.
            tern->richType = tern->thenExpr->richType;
            tern->richType.isReference = false;
            tern->richType.isRvalueRef = false;
            tern->richType.isPointeeConst = false;
            tern->richType.canonicalType = QualType { };
        } else {
            auto bfProm = [](const Expr* e) -> Type {
                if (const auto* bfMem = dynamic_cast<const MemberExpr*>(e);
                    bfMem != nullptr && bfMem->isBitfield && bfMem->bitWidth < 32u
                    && bfMem->richType.isIntegral() && bfMem->richType.base != BaseTypeKind::Enum) {
                    return Type::fromTypeKind(TypeKind::Int32);
                }
                return e->richType;
            };
            tern->richType = promoteScalarTypes(bfProm(tern->thenExpr), bfProm(tern->elseExpr));
        }
        tern->inferredType = tern->richType.toTypeKind();
        return true;
    }

    if (auto* th = dynamic_cast<ThrowExpr*>(expr)) {
        if (target_.noExceptions) {
            diagnostics_.emitError(DiagnosticId::ExceptionsDisabled, th->location, "throw");
            return false;
        }
        if (!th->isRethrow && th->value != nullptr) {
            if (!analyzeExpr(th->value)) {
                return false;
            }
        }
        th->richType = Type::fromTypeKind(TypeKind::Void);
        th->inferredType = TypeKind::Void;
        return true;
    }

    if (auto* ne = dynamic_cast<NewExpr*>(expr)) {
        if (ne->placementAddr != nullptr) {
            if (!analyzeExpr(ne->placementAddr)
                || (!ne->placementAddr->richType.isPointer()
                    && !ne->placementAddr->richType.isArray()
                    && ne->placementAddr->richType.base != BaseTypeKind::NullPtr)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, ne->location, "placement new address");
                return false;
            }
        }
        ne->allocType = resolveType(ne->allocType, activeNamespaces_);
        if (ne->allocType.base == BaseTypeKind::Void && !ne->allocType.isPointer()) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, ne->location, "new void");
            return false;
        }
        if (ne->allocType.base == BaseTypeKind::Struct && !ne->allocType.isPointer()) {
            const auto sit = structs_.find(ne->allocType.structName);
            if (sit != structs_.end() && sit->second->isAbstract) {
                diagnostics_.emitError(DiagnosticId::AbstractClassInstantiation, ne->location, ne->allocType.structName);
                return false;
            }
        }
        if (ne->isArray) {
            if (!analyzeExpr(ne->arrayCount) || !ne->arrayCount->richType.isIntegral()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, ne->location, "new[] count");
                return false;
            }
            for (Expr* arg : ne->args) {
                if (!analyzeExpr(arg)) {
                    return false;
                }
            }
        } else {
            for (Expr* arg : ne->args) {
                if (!analyzeExpr(arg)) {
                    return false;
                }
            }
            if (ne->allocType.base == BaseTypeKind::Struct && !ne->allocType.isPointer()) {
                const std::string ctorKey = ne->allocType.structName + "::__ctor";
                std::vector<Type> ctorArgs;
                ctorArgs.reserve(ne->args.size());
                for (const Expr* arg : ne->args) {
                    ctorArgs.push_back(arg->richType);
                }
                bool ambiguous = false;
                const FunctionSignature* cit = resolveOverload(ctorKey, ctorArgs, false, ne->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
                if (cit != nullptr) {
                    ne->resolvedCtor = ctorKey + "#" + std::to_string(ne->args.size());
                    ne->resolvedCtorDecl = cit->decl;
                    if (!appendCtorDefaultArgs(ne->args, cit->decl, ne->args.size(), ne->location)) {
                        return false;
                    }
                } else if (!ne->args.empty()) {
                    bool handledNew = false;
                    // [ISO/IEC 14882:2024 §11.4.5] Try constructor templates before implicit special/aggregate init.
                    bool hasTmplCtor = false;
                    for (const TemplateDecl* td : templates_) {
                        if (td != nullptr && td->templatedFunction != nullptr
                            && td->templatedFunction->isConstructor && td->qualifiedName == ctorKey) {
                            hasTmplCtor = true;
                            break;
                        }
                    }
                    if (hasTmplCtor) {
                        std::string ctorLookup = ctorKey;
                        std::vector<FunctionDecl*> tmplDecls;
                        bool tmplAmbig = false;
                        const size_t savedDiags = diagnostics_.snapshot();
                        resolveFunctionTemplateCall(ctorLookup, { }, ne->args, tmplDecls, tmplAmbig, ne->location, true);
                        diagnostics_.restore(savedDiags);
                        if (!tmplAmbig && !tmplDecls.empty()) {
                            std::vector<OverloadCandidate> cands;
                            for (FunctionDecl* tcd : tmplDecls) {
                                if (tcd == nullptr || tcd->params.size() < ne->args.size()) {
                                    continue;
                                }
                                OverloadCandidate c;
                                c.decl = tcd;
                                c.isTemplateInstantiation = true;
                                c.resolvedKey = tcd->qualifiedName;
                                for (size_t i = 0; i < ne->args.size(); ++i) {
                                    Type at = ctorArgs[i];
                                    at.isRvalueRef = !ne->args[i]->isLValue;
                                    c.icsList.push_back(buildICS(ne->args[i], at, tcd->params[i].richType, true, true, true));
                                }
                                cands.push_back(std::move(c));
                            }
                            bool cAmbig = false;
                            const OverloadCandidate* win = resolveOverloadCandidates(cands, false, ne->location, cAmbig);
                            if (cAmbig) {
                                return false;
                            }
                            if (win != nullptr && win->decl != nullptr) {
                                ne->resolvedCtor = ctorKey + "#" + std::to_string(ne->args.size());
                                ne->resolvedCtorDecl = win->decl;
                                if (!appendCtorDefaultArgs(ne->args, win->decl, ne->args.size(), ne->location)) {
                                    return false;
                                }
                                handledNew = true;
                            }
                        }
                    }
                    if (!handledNew) {
                        const auto sit = structs_.find(ne->allocType.structName);
                        const StructDecl* sd = (sit != structs_.end()) ? sit->second : nullptr;
                        if (sd != nullptr) {
                            // [ISO/IEC 14882:2024 §11.4.5.3] Implicit copy/move construction in new-expressions.
                            if (ne->args.size() == 1u && ne->args[0] != nullptr
                                && ne->args[0]->richType.base == BaseTypeKind::Struct
                                && !ne->args[0]->richType.isPointer()
                                && (ne->args[0]->richType.structName == sd->qualifiedName
                                    || isDerivedFrom(ne->args[0]->richType.structName, sd->qualifiedName))) {
                                const bool deletedCtor = (!ne->args[0]->isLValue && sd->moveCtorDeleted && sd->copyCtorDeleted)
                                    || (ne->args[0]->isLValue && sd->copyCtorDeleted);
                                if (deletedCtor) {
                                    diagnostics_.emitError(DiagnosticId::DeletedFunctionCall, ne->location, ctorKey);
                                    return false;
                                }
                                handledNew = true;
                            } else if (!sd->hasUserDeclaredCtor && !sd->isPolymorphic
                                && sd->bases.empty() && ne->args.size() <= sd->fields.size()) {
                                // [ISO/IEC 14882:2024 §9.4.1 / §7.6.2.8] C++20 parenthesized aggregate initialization.
                                handledNew = true;
                            }
                        }
                    }
                    if (!handledNew) {
                        diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, ne->location, ctorKey);
                        return false;
                    }
                }
            }
        }
        ne->richType = ne->allocType;
        ++ne->richType.pointerDepth;
        ne->inferredType = TypeKind::Int64;
        return true;
    }

    if (auto* de = dynamic_cast<DeleteExpr*>(expr)) {
        if (!analyzeExpr(de->operand)) {
            return false;
        }
        if (!de->operand->richType.isPointer() && de->operand->richType.base != BaseTypeKind::NullPtr) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, de->location, "delete operand");
            return false;
        }
        // [ISO/IEC 14882:2024 §7.6.2.9] Reject deleting a class whose class-specific operator delete is deleted.
        if (de->operand->richType.isPointer() && de->operand->richType.base == BaseTypeKind::Struct) {
            if (const auto sit = structs_.find(de->operand->richType.structName);
                sit != structs_.end() && sit->second != nullptr) {
                const std::string delName = de->isArray ? "operator delete[]" : "operator delete";
                bool sawDel = false;
                bool allDeleted = true;
                for (const FunctionDecl* m : sit->second->methods) {
                    if (m != nullptr && m->name == delName) {
                        sawDel = true;
                        if (!m->isDeleted) {
                            allDeleted = false;
                            break;
                        }
                    }
                }
                if (sawDel && allDeleted) {
                    diagnostics_.emitError(DiagnosticId::DeletedFunctionCall, de->location, sit->second->qualifiedName + "::" + delName);
                    return false;
                }
            }
        }
        de->richType = Type::fromTypeKind(TypeKind::Void);
        de->inferredType = TypeKind::Void;
        return true;
    }

    if (auto* dc = dynamic_cast<DynamicCastExpr*>(expr)) {
        if (target_.noRtti) {
            diagnostics_.emitError(DiagnosticId::RttiDisabled, dc->location, "dynamic_cast");
            return false;
        }
        if (!analyzeExpr(dc->expr)) {
            return false;
        }
        dc->targetType = resolveType(dc->targetType, activeNamespaces_);
        const bool ptrCast = dc->expr->richType.isPointer() && dc->targetType.isPointer();
        const bool refCast = (dc->targetType.isReference || dc->targetType.isRvalueRef)
            && !dc->expr->richType.isPointer()
            && dc->expr->richType.base == BaseTypeKind::Struct
            && dc->targetType.base == BaseTypeKind::Struct;
        if (!ptrCast && !refCast) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, dc->location, "dynamic_cast");
            return false;
        }
        dc->richType = dc->targetType;
        dc->inferredType = dc->targetType.toTypeKind();
        dc->isLValue = refCast && !dc->targetType.isRvalueRef;
        return true;
    }

    if (auto* ti = dynamic_cast<TypeidExpr*>(expr)) {
        if (target_.noRtti) {
            diagnostics_.emitError(DiagnosticId::RttiDisabled, ti->location, "typeid");
            return false;
        }
        if (ti->isType) {
            ti->queryType = resolveType(ti->queryType, activeNamespaces_);
        } else if (!analyzeExpr(ti->queryExpr)) {
            return false;
        }
        Type tinfo { };
        tinfo.base = BaseTypeKind::Struct;
        tinfo.structName = "std::type_info";
        tinfo.isReference = true;
        tinfo.isPointeeConst = true;
        ti->richType = tinfo;
        ti->inferredType = TypeKind::Int64;
        // [ISO/IEC 14882:2024 §7.6.1.8] The result of typeid is an lvalue referring to const std::type_info.
        ti->isLValue = true;
        return true;
    }

    if (auto* rq = dynamic_cast<RequiresExpr*>(expr)) {
        rq->cachedResult = satisfiesConstraint(rq, { }, { });
        rq->richType = Type::fromTypeKind(TypeKind::Bool);
        rq->inferredType = TypeKind::Bool;
        rq->hasConstValue = true;
        rq->constValue = rq->cachedResult ? 1 : 0;
        return true;
    }

    if (auto* lam = dynamic_cast<LambdaExpr*>(expr)) {
        return synthesizeLambdaClosure(lam);
    }

    if (auto* binary = dynamic_cast<BinaryExpr*>(expr)) {
        const auto tryBinaryOverload = [&](const Type& lhsT, const Type& rhsT, const std::string& opName, FunctionDecl*& outDecl, Type& outRet) -> int {
            // [ISO/IEC 14882:2024 §12.2.2.2] Rank member and non-member/ADL binary operator candidates together.
            std::vector<OverloadCandidate> cands;
            std::unordered_set<const FunctionDecl*> seenDecls;
            if (lhsT.base == BaseTypeKind::Struct && !lhsT.isPointer()) {
                const bool isConstRec = (binary->op < BinaryOp::CompoundAdd) && (lhsT.isConst || lhsT.isPointeeConst);
                std::vector<std::string> classQueue { lhsT.structName };
                std::unordered_set<std::string> visitedClasses { lhsT.structName };
                for (size_t qi = 0; qi < classQueue.size(); ++qi) {
                    const std::string& curClass = classQueue[qi];
                    const std::string memKey = curClass + "::" + opName;
                    if (const auto ovIt = overloads_.find(memKey); ovIt != overloads_.end()) {
                        for (const FunctionSignature& sig : ovIt->second) {
                            if (sig.decl == nullptr || !sig.decl->isMemberMethod || sig.decl->params.size() != 1u) {
                                continue;
                            }
                            if (isConstRec && !sig.decl->isConstMethod) {
                                continue;
                            }
                            if (!seenDecls.insert(sig.decl).second) {
                                continue;
                            }
                            ImplicitConversionSequence objIcs;
                            if (sig.decl->refQualifier == RefQualifier::None) {
                                objIcs.isReferenceBinding = true;
                                objIcs.addsConst = (!isConstRec && sig.decl->isConstMethod);
                                if (lhsT.structName == curClass) {
                                    objIcs.rank = ConversionRank::ExactMatch;
                                    objIcs.primaryKind = objIcs.addsConst
                                        ? ConversionKind::Qualification
                                        : ConversionKind::Identity;
                                } else {
                                    objIcs.rank = ConversionRank::StandardConversion;
                                    objIcs.primaryKind = ConversionKind::DerivedToBase;
                                    objIcs.isDerivedToBase = true;
                                    objIcs.inheritanceDepth = inheritanceDepth(lhsT.structName, curClass);
                                }
                            } else {
                                Type recType { };
                                recType.base = BaseTypeKind::Struct;
                                recType.structName = curClass;
                                recType.isReference = true;
                                recType.isConst = sig.decl->isConstMethod;
                                recType.isRvalueRef = (sig.decl->refQualifier == RefQualifier::RValue);
                                objIcs = buildICS(binary->lhs, lhsT, recType, true, false, sig.decl->isTemplateInstantiation);
                            }
                            OverloadCandidate c;
                            c.decl = sig.decl;
                            c.isTemplateInstantiation = sig.decl->isTemplateInstantiation;
                            c.resolvedKey = sig.decl->qualifiedName.empty() ? memKey : sig.decl->qualifiedName;
                            c.icsList.push_back(std::move(objIcs));
                            c.icsList.push_back(buildICS(binary->rhs, rhsT, sig.decl->params[0].richType, true, false, c.isTemplateInstantiation));
                            cands.push_back(std::move(c));
                        }
                    }
                    const auto sit = structs_.find(curClass);
                    if (sit != structs_.end() && sit->second != nullptr) {
                        const StructDecl* sd = sit->second;
                        if (!sd->baseStructName.empty() && visitedClasses.insert(sd->baseStructName).second) {
                            classQueue.push_back(sd->baseStructName);
                        }
                        for (const BaseClassSpec& bs : sd->bases) {
                            if (!bs.baseName.empty() && visitedClasses.insert(bs.baseName).second) {
                                classQueue.push_back(bs.baseName);
                            }
                        }
                    }
                }
            }
            if (opName != "operator="
                && ((lhsT.base == BaseTypeKind::Struct && !lhsT.isPointer())
                    || (rhsT.base == BaseTypeKind::Struct && !rhsT.isPointer())
                    || (lhsT.base == BaseTypeKind::Enum && !lhsT.isPointer())
                    || (rhsT.base == BaseTypeKind::Enum && !rhsT.isPointer()))) {
                std::vector<FunctionDecl*> freeDecls;
                scopeGraph_.collectUnqualifiedFunctions(opName, activeNamespaces_, blockUsings_, freeDecls);
                scopeGraph_.collectADLFunctions(opName, { lhsT, rhsT }, structs_, tu_ != nullptr ? tu_->typeSystem : nullptr, freeDecls);
                std::unordered_set<const FunctionDecl*> seenFreeDecls;
                for (FunctionDecl* fn : freeDecls) {
                    if (fn != nullptr) {
                        seenFreeDecls.insert(fn);
                    }
                }
                // [ISO/IEC 14882:2024 §12.2.2.2 / §6.5.4] Instantiate non-member operator templates via ADL.
                static thread_local int s_binOpTmplDepth = 0;
                if (s_binOpTmplDepth < 8) {
                    struct BinOpTmplDepthGuard {
                        int& depth;
                        explicit BinOpTmplDepthGuard(int& d)
                            : depth(d)
                        {
                            ++depth;
                        }
                        ~BinOpTmplDepthGuard()
                        {
                            --depth;
                        }
                    } depthGuard(s_binOpTmplDepth);
                    std::unordered_set<std::string> assocNs;
                    std::unordered_set<std::string> assocClasses;
                    scopeGraph_.collectAssociatedNamespacesAndClasses(
                        { lhsT, rhsT }, structs_, tu_ != nullptr ? tu_->typeSystem : nullptr, assocNs, assocClasses);
                    std::vector<std::string> tmplKeys;
                    std::unordered_set<std::string> seenKeys;
                    auto addTmplKey = [&](const std::string& k) {
                        if (!k.empty() && seenKeys.insert(k).second) {
                            tmplKeys.push_back(k);
                        }
                    };
                    addTmplKey(opName);
                    for (const std::string& ns : assocNs) {
                        addTmplKey(ns + "::" + opName);
                    }
                    for (const std::string& candKey : tmplKeys) {
                        bool hasMatchingTmpl = false;
                        for (const TemplateDecl* td : templates_) {
                            if (td == nullptr || td->templatedFunction == nullptr) {
                                continue;
                            }
                            if (td->name != opName && td->qualifiedName != candKey) {
                                continue;
                            }
                            if (candKey.find("::") != std::string::npos && td->qualifiedName != candKey) {
                                continue;
                            }
                            if (td->templatedFunction->params.size() == 2u) {
                                hasMatchingTmpl = true;
                                break;
                            }
                        }
                        if (!hasMatchingTmpl) {
                            continue;
                        }
                        std::string lookupKey = candKey;
                        std::vector<FunctionDecl*> tmplDecls;
                        bool tmplAmbig = false;
                        std::vector<Expr*> callArgs { binary->lhs, binary->rhs };
                        const size_t savedDiags = diagnostics_.snapshot();
                        const bool resolvedTmpl = resolveFunctionTemplateCall(
                            lookupKey, { }, callArgs, tmplDecls, tmplAmbig, binary->location, true);
                        diagnostics_.restore(savedDiags);
                        if (resolvedTmpl) {
                            for (FunctionDecl* tfn : tmplDecls) {
                                if (tfn != nullptr && tfn->params.size() == 2u && seenFreeDecls.insert(tfn).second) {
                                    freeDecls.push_back(tfn);
                                }
                            }
                        }
                    }
                }
                for (FunctionDecl* fn : freeDecls) {
                    if (fn == nullptr || fn->params.size() != 2u || !seenDecls.insert(fn).second) {
                        continue;
                    }
                    OverloadCandidate c;
                    c.decl = fn;
                    c.isTemplateInstantiation = fn->isTemplateInstantiation;
                    c.resolvedKey = fn->qualifiedName.empty() ? opName : fn->qualifiedName;
                    c.icsList.push_back(buildICS(binary->lhs, lhsT, fn->params[0].richType, true, false, c.isTemplateInstantiation));
                    c.icsList.push_back(buildICS(binary->rhs, rhsT, fn->params[1].richType, true, false, c.isTemplateInstantiation));
                    cands.push_back(std::move(c));
                }
            }
            if (!cands.empty()) {
                bool ambiguous = false;
                const OverloadCandidate* win = resolveOverloadCandidates(cands, false, binary->location, ambiguous);
                if (ambiguous) {
                    return -1;
                }
                if (win != nullptr && win->decl != nullptr) {
                    if (win->decl->isMemberMethod && win->decl->params.size() == 1u) {
                        if (!materializeOperandConversion(binary->rhs, win->decl->params[0].richType, win->decl->isTemplateInstantiation)) {
                            return -1;
                        }
                    } else if (!win->decl->isMemberMethod && win->decl->params.size() >= 2u) {
                        // [ISO/IEC 14882:2024 §12.2.2.2] Materialize user-defined operand conversions for free binary operators.
                        if (!materializeOperandConversion(binary->lhs, win->decl->params[0].richType, win->decl->isTemplateInstantiation)
                            || !materializeOperandConversion(binary->rhs, win->decl->params[1].richType, win->decl->isTemplateInstantiation)) {
                            return -1;
                        }
                    }
                    outDecl = win->decl;
                    outRet = win->decl->returnRichType;
                    return 1;
                }
            }
            return 0;
        };

        if (binary->op == BinaryOp::Comma) {
            if (!analyzeExpr(binary->lhs) || !analyzeExpr(binary->rhs)) {
                return false;
            }
            if (binary->lhs->richType.base == BaseTypeKind::Struct && !binary->lhs->richType.isPointer()) {
                FunctionDecl* resolved = nullptr;
                Type retT { };
                const int ovStatus = tryBinaryOverload(binary->lhs->richType, binary->rhs->richType, "operator,", resolved, retT);
                if (ovStatus < 0) {
                    return false;
                }
                if (ovStatus > 0) {
                    binary->resolvedDecl = resolved;
                    binary->richType = retT;
                    binary->inferredType = retT.toTypeKind();
                    binary->isLValue = retT.isReference && !retT.isRvalueRef;
                    return true;
                }
            }
            binary->richType = binary->rhs->richType;
            binary->inferredType = binary->richType.toTypeKind();
            binary->isLValue = binary->rhs->isLValue;
            return true;
        }

        if (binary->op == BinaryOp::DotStar || binary->op == BinaryOp::ArrowStar) {
            if (!analyzeExpr(binary->lhs) || !analyzeExpr(binary->rhs)) {
                return false;
            }
            const Type& lhsT = binary->lhs->richType;
            const Type& rhsT = binary->rhs->richType;
            if (rhsT.base == BaseTypeKind::MemberPointer && lhsT.base == BaseTypeKind::Struct
                && ((binary->op == BinaryOp::DotStar && !lhsT.isPointer())
                    || (binary->op == BinaryOp::ArrowStar && lhsT.pointerDepth == 1))
                && (rhsT.structName.empty() || lhsT.structName == rhsT.structName
                    || isDerivedFrom(lhsT.structName, rhsT.structName))) {
                Type fieldT = Type::fromTypeKind(TypeKind::Int64);
                if (tu_ != nullptr && tu_->typeSystem != nullptr && rhsT.canonicalType.isValid()
                    && tu_->typeSystem->isMemberPointer(rhsT.canonicalType)) {
                    fieldT = tu_->typeSystem->toLegacyType(tu_->typeSystem->nodeOf(rhsT.canonicalType.id).memberType);
                }
                binary->richType = fieldT;
                binary->inferredType = fieldT.toTypeKind();
                binary->isLValue = true;
                return true;
            }
            if (binary->op == BinaryOp::ArrowStar
                && binary->lhs->richType.base == BaseTypeKind::Struct && !binary->lhs->richType.isPointer()) {
                FunctionDecl* resolved = nullptr;
                Type retT { };
                const int ovStatus = tryBinaryOverload(binary->lhs->richType, binary->rhs->richType, "operator->*", resolved, retT);
                if (ovStatus < 0) {
                    return false;
                }
                if (ovStatus > 0) {
                    binary->resolvedDecl = resolved;
                    binary->richType = retT;
                    binary->inferredType = retT.toTypeKind();
                    binary->isLValue = retT.isReference && !retT.isRvalueRef;
                    return true;
                }
            }
            diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "pointer-to-member operand");
            return false;
        }

        if (binary->op == BinaryOp::Assign || binary->op >= BinaryOp::CompoundAdd) {
            if (!analyzeExpr(binary->lhs)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "assignment");
                return false;
            }
            const bool lhsProxyStruct = !binary->lhs->isLValue
                && binary->lhs->richType.base == BaseTypeKind::Struct
                && !binary->lhs->richType.isPointer()
                && binary->op == BinaryOp::Assign
                && overloads_.contains(binary->lhs->richType.structName + "::operator=");
            if (!binary->lhs->isLValue && !lhsProxyStruct) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "assignment");
                return false;
            }
            if (!analyzeExpr(binary->rhs)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "assignment");
                return false;
            }
            if (binary->op == BinaryOp::Assign) {
                resolveOverloadedFunctionAddress(binary->rhs, binary->lhs->richType);
            }
            Type assignTarget = binary->lhs->richType;
            assignTarget.isReference = false;
            assignTarget.isRvalueRef = false;
            assignTarget.isConst = false;
            assignTarget.canonicalType = QualType { };
            if (binary->op == BinaryOp::Assign) {
                if (auto* il = dynamic_cast<InitListExpr*>(binary->rhs); il != nullptr && il->typeName.empty()) {
                    // [ISO/IEC 14882:2024 §7.6.19] Propagate assignment target type to braced-init-list rhs.
                    il->richType = assignTarget;
                    il->inferredType = assignTarget.toTypeKind();
                    if (assignTarget.base == BaseTypeKind::Struct && !assignTarget.isPointer() && !assignTarget.isArray()) {
                        if (!coerceAggregateElem(binary->rhs, assignTarget)) {
                            return false;
                        }
                    }
                }
            }
            if ((binary->op == BinaryOp::Assign || binary->op >= BinaryOp::CompoundAdd)
                && !binary->lhs->richType.isPointer()
                && (binary->lhs->richType.base == BaseTypeKind::Struct
                    || (binary->op >= BinaryOp::CompoundAdd && binary->lhs->richType.base == BaseTypeKind::Enum))) {
                const std::string opName = binaryOpToOperatorName(binary->op);
                const bool tryEnumCompound = (binary->lhs->richType.base == BaseTypeKind::Enum && binary->op >= BinaryOp::CompoundAdd);
                const std::string memKey = binary->lhs->richType.structName + "::" + opName;
                if (!opName.empty() && (binary->op >= BinaryOp::CompoundAdd || overloads_.contains(memKey) || tryEnumCompound)) {
                    FunctionDecl* resolved = nullptr;
                    Type retT { };
                    Type rhsArgT = binary->rhs->richType;
                    rhsArgT.isRvalueRef = !binary->rhs->isLValue;
                    const int ovStatus = tryBinaryOverload(binary->lhs->richType, rhsArgT, opName, resolved, retT);
                    if (ovStatus < 0) {
                        return false;
                    }
                    if (ovStatus > 0) {
                        binary->resolvedDecl = resolved;
                        binary->richType = retT;
                        binary->inferredType = retT.toTypeKind();
                        binary->isLValue = retT.isReference && !retT.isRvalueRef;
                        return true;
                    }
                }
            }
            if (binary->op == BinaryOp::Assign && assignTarget.base == BaseTypeKind::Struct
                && !assignTarget.isPointer() && !assignTarget.isArray()
                && (binary->rhs->richType.base != BaseTypeKind::Struct
                    || binary->rhs->richType.isPointer()
                    || binary->rhs->richType.structName != assignTarget.structName)) {
                if (!coerceAggregateElem(binary->rhs, assignTarget)) {
                    return false;
                }
            } else if (binary->op == BinaryOp::Assign
                && (assignTarget.base != BaseTypeKind::Struct || assignTarget.isPointer())
                && !assignTarget.isArray()
                && binary->rhs->richType.base == BaseTypeKind::Struct && !binary->rhs->richType.isPointer()) {
                // [ISO/IEC 14882:2024 §7.6.19] Materialize user-defined conversion from class RHS to scalar or pointer LHS.
                Type scalarTarget = assignTarget;
                scalarTarget.isReference = false;
                scalarTarget.isRvalueRef = false;
                scalarTarget.isConst = false;
                scalarTarget.canonicalType = QualType { };
                if (buildICS(binary->rhs, binary->rhs->richType, scalarTarget, true, false, false).isValid()) {
                    if (!materializeOperandConversion(binary->rhs, scalarTarget, false)) {
                        return false;
                    }
                }
            }
            // [ISO/IEC 14882:2024 §7.3.3] Array-to-pointer conversion on assignment rhs.
            const bool isArrayToPtrAssign = (binary->op == BinaryOp::Assign
                && binary->lhs->richType.isPointer() && binary->rhs->richType.isArray());
            if (!isScalarOrPointer(binary->rhs->richType)
                && binary->rhs->richType.base != BaseTypeKind::Struct
                && binary->rhs->richType.base != BaseTypeKind::MemberPointer
                && !isArrayToPtrAssign) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "assignment rhs");
                return false;
            }
            if (binary->op >= BinaryOp::CompoundMod && binary->op <= BinaryOp::CompoundShr
                && (binary->lhs->richType.isFloatingPoint() || binary->rhs->richType.isFloatingPoint())) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "bitwise/mod compound assignment on float");
                return false;
            }
            binary->richType = binary->lhs->richType;
            binary->inferredType = binary->richType.toTypeKind();
            return true;
        }

        if (!analyzeExpr(binary->lhs) || !analyzeExpr(binary->rhs)) {
            return false;
        }
        if ((binary->op == BinaryOp::Eq || binary->op == BinaryOp::Ne)
            && binary->lhs->richType.structName == "std::type_info"
            && binary->rhs->richType.structName == "std::type_info") {
            binary->richType = Type::fromTypeKind(TypeKind::Bool);
            binary->inferredType = TypeKind::Bool;
            return true;
        }
        if ((binary->lhs->richType.base == BaseTypeKind::Struct && !binary->lhs->richType.isPointer())
            || (binary->rhs->richType.base == BaseTypeKind::Struct && !binary->rhs->richType.isPointer())
            || (binary->lhs->richType.base == BaseTypeKind::Enum && !binary->lhs->richType.isPointer())
            || (binary->rhs->richType.base == BaseTypeKind::Enum && !binary->rhs->richType.isPointer())) {
            const int cmpStatus = resolveBinaryComparison(binary);
            if (cmpStatus < 0) {
                return false;
            }
            if (cmpStatus > 0) {
                return true;
            }
            const std::string opName = binaryOpToOperatorName(binary->op);
            if (!opName.empty()) {
                FunctionDecl* resolved = nullptr;
                Type retT { };
                const int ovStatus = tryBinaryOverload(binary->lhs->richType, binary->rhs->richType, opName, resolved, retT);
                if (ovStatus < 0) {
                    return false;
                }
                if (ovStatus > 0) {
                    binary->resolvedDecl = resolved;
                    binary->richType = retT;
                    binary->inferredType = retT.toTypeKind();
                    binary->isLValue = retT.isReference && !retT.isRvalueRef;
                    return true;
                }
            }
        }
        if (binary->op == BinaryOp::LogicalAnd || binary->op == BinaryOp::LogicalOr) {
            if (!convertToBoolIfStruct(binary->lhs) || !convertToBoolIfStruct(binary->rhs)) {
                return false;
            }
        }
        auto convertOperandViaOperator = [&](Expr*& side) {
            if (side == nullptr || side->richType.base != BaseTypeKind::Struct || side->richType.isPointer()) {
                return;
            }
            const auto sit = structs_.find(side->richType.structName);
            if (sit == structs_.end() || sit->second == nullptr) {
                return;
            }
            const bool isConstSide = side->richType.isConst || side->richType.isPointeeConst;
            FunctionDecl* matchedConv = nullptr;
            for (FunctionDecl* m : sit->second->methods) {
                if (m == nullptr || m->name.rfind("operator ", 0) != 0 || !m->params.empty()) {
                    continue;
                }
                if ((isConstSide && !m->isConstMethod) || isExplicitConstructorOrOp(m)) {
                    continue;
                }
                if (m->returnRichType.isArithmetic() || m->returnRichType.isPointer()) {
                    if (matchedConv != nullptr) {
                        return;
                    }
                    matchedConv = m;
                }
            }
            if (matchedConv != nullptr) {
                auto memOwned = std::make_unique<MemberExpr>();
                memOwned->location = side->location;
                memOwned->base = side;
                memOwned->memberName = matchedConv->name;
                memOwned->isArrow = false;
                MemberExpr* memRaw = memOwned.get();
                tu_->synthesizedNodes.push_back(std::move(memOwned));

                auto convCall = std::make_unique<CallExpr>();
                convCall->location = side->location;
                convCall->callee = matchedConv->name;
                convCall->calleeExpr = memRaw;
                convCall->resolvedDecl = matchedConv;
                convCall->resolvedCallee = matchedConv->qualifiedName;
                convCall->richType = matchedConv->returnRichType;
                convCall->inferredType = matchedConv->returnRichType.toTypeKind();
                side = convCall.get();
                tu_->synthesizedNodes.push_back(std::move(convCall));
            }
        };
        if (binary->op != BinaryOp::Assign && binary->op < BinaryOp::CompoundAdd) {
            convertOperandViaOperator(binary->lhs);
            convertOperandViaOperator(binary->rhs);
        }
        if ((binary->op == BinaryOp::Eq || binary->op == BinaryOp::Ne)
            && (binary->lhs->richType.base == BaseTypeKind::MemberPointer
                || binary->rhs->richType.base == BaseTypeKind::MemberPointer)) {
            binary->richType = Type::fromTypeKind(TypeKind::Bool);
            binary->inferredType = TypeKind::Bool;
            return true;
        }
        const bool lhsCanonArr = tu_ != nullptr && tu_->typeSystem != nullptr
            && binary->lhs->richType.canonicalType.isValid()
            && tu_->typeSystem->kindOf(binary->lhs->richType.canonicalType) == TypeNodeKind::Array;
        const bool rhsCanonArr = tu_ != nullptr && tu_->typeSystem != nullptr
            && binary->rhs->richType.canonicalType.isValid()
            && tu_->typeSystem->kindOf(binary->rhs->richType.canonicalType) == TypeNodeKind::Array;
        if ((!isScalarOrPointer(binary->lhs->richType) && !binary->lhs->richType.isArray() && !lhsCanonArr)
            || (!isScalarOrPointer(binary->rhs->richType) && !binary->rhs->richType.isArray() && !rhsCanonArr)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "binary operand");
            return false;
        }
        if ((binary->lhs->richType.isFloatingPoint() || binary->rhs->richType.isFloatingPoint())
            && (binary->op == BinaryOp::Mod || binary->op == BinaryOp::BitAnd || binary->op == BinaryOp::BitOr
                || binary->op == BinaryOp::BitXor || binary->op == BinaryOp::Shl || binary->op == BinaryOp::Shr)) {
            diagnostics_.emitError(DiagnosticId::TypeMismatch, binary->location, "integral operator on float");
            return false;
        }

        switch (binary->op) {
        case BinaryOp::Eq:
        case BinaryOp::Ne:
        case BinaryOp::Lt:
        case BinaryOp::Le:
        case BinaryOp::Gt:
        case BinaryOp::Ge:
        case BinaryOp::LogicalAnd:
        case BinaryOp::LogicalOr:
            binary->richType = Type::fromTypeKind(TypeKind::Bool);
            binary->inferredType = TypeKind::Bool;
            break;
        case BinaryOp::Spaceship:
            binary->richType = Type::fromTypeKind(TypeKind::Int32);
            binary->inferredType = TypeKind::Int32;
            break;
        case BinaryOp::Shl:
        case BinaryOp::Shr: {
            // [ISO/IEC 14882:2024 §7.6.7] Strip reference qualifiers before integral promotion on shift operands.
            Type lhsVal = binary->lhs->richType;
            lhsVal.isReference = false;
            lhsVal.isRvalueRef = false;
            binary->richType = (lhsVal.scalarSizeBytes() < 4)
                ? Type::fromTypeKind(TypeKind::Int32)
                : lhsVal;
            binary->inferredType = binary->richType.toTypeKind();
            break;
        }
        case BinaryOp::Sub:
            if ((binary->lhs->richType.isPointer() || binary->lhs->richType.isArray())
                && (binary->rhs->richType.isPointer() || binary->rhs->richType.isArray())) {
                binary->richType = Type::fromTypeKind(TypeKind::Int64);
                binary->inferredType = TypeKind::Int64;
            } else {
                binary->richType = promoteScalarTypes(binary->lhs->richType, binary->rhs->richType);
                binary->inferredType = binary->richType.toTypeKind();
            }
            break;
        default: {
            auto bfProm = [](const Expr* e) -> Type {
                if (const auto* bfMem = dynamic_cast<const MemberExpr*>(e);
                    bfMem != nullptr && bfMem->isBitfield && bfMem->bitWidth < 32u
                    && bfMem->richType.isIntegral() && bfMem->richType.base != BaseTypeKind::Enum) {
                    return Type::fromTypeKind(TypeKind::Int32);
                }
                return e->richType;
            };
            binary->richType = promoteScalarTypes(bfProm(binary->lhs), bfProm(binary->rhs));
            binary->inferredType = binary->richType.toTypeKind();
            break;
        }
        }
        return true;
    }

    if (auto* call = dynamic_cast<CallExpr*>(expr)) {
        std::vector<Type> argTypes;
        argTypes.reserve(call->args.size());
        for (Expr* arg : call->args) {
            if (!analyzeExpr(arg) || (!isScalarOrPointer(arg->richType) && !arg->richType.isArray() && arg->richType.base != BaseTypeKind::Struct)) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, call->location, call->callee);
                return false;
            }
            Type at = arg->richType;
            at.isRvalueRef = !arg->isLValue;
            argTypes.push_back(std::move(at));
        }

        if (call->callee == "__centurion_coro_call" && call->args.size() == 2) {
            call->resolvedCallee = "__centurion_coro_call";
            call->richType = Type::fromTypeKind(TypeKind::Void);
            call->inferredType = TypeKind::Void;
            return true;
        }
        // [ISO/IEC 14882:2024 §17.12] Support coroutine frame intrinsics matching Centurion's [0]=resume,[8]=destroy,[16]=promise layout.
        if (call->callee == "__builtin_coro_promise" && call->args.size() == 3) {
            call->resolvedCallee = call->callee;
            Type voidPtrT;
            voidPtrT.base = BaseTypeKind::Void;
            voidPtrT.pointerDepth = 1;
            call->richType = voidPtrT;
            call->inferredType = TypeKind::Int64;
            return true;
        }
        if (call->callee == "__builtin_coro_done" && call->args.size() == 1) {
            call->resolvedCallee = call->callee;
            call->richType = Type::fromTypeKind(TypeKind::Bool);
            call->inferredType = TypeKind::Bool;
            return true;
        }
        if ((call->callee == "__builtin_coro_resume" || call->callee == "__builtin_coro_destroy")
            && call->args.size() == 1) {
            call->resolvedCallee = call->callee;
            call->richType = Type::fromTypeKind(TypeKind::Void);
            call->inferredType = TypeKind::Void;
            return true;
        }

        auto pointeeOf = [](Type ptrType) -> Type {
            if (ptrType.pointerDepth > 0) {
                --ptrType.pointerDepth;
            }
            ptrType.isReference = false;
            ptrType.isRvalueRef = false;
            ptrType.isPointeeConst = false;
            return ptrType;
        };

        if ((call->callee == "__atomic_load_n" && call->args.size() == 2)
            || (call->callee == "__atomic_exchange_n" && call->args.size() == 3)
            || (call->callee == "__atomic_fetch_add" && call->args.size() == 3)
            || (call->callee == "__atomic_fetch_sub" && call->args.size() == 3)
            || (call->callee == "__atomic_sub_fetch" && call->args.size() == 3)
            || (call->callee == "__atomic_and_fetch" && call->args.size() == 3)) {
            if (!call->args[0]->richType.isPointer()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, call->location, call->callee);
                return false;
            }
            call->resolvedCallee = call->callee;
            call->richType = pointeeOf(call->args[0]->richType);
            call->inferredType = call->richType.toTypeKind();
            return true;
        }
        if ((call->callee == "__builtin_ctz" || call->callee == "__builtin_ctzl" || call->callee == "__builtin_ctzll"
                || call->callee == "__builtin_clz" || call->callee == "__builtin_clzl" || call->callee == "__builtin_clzll"
                || call->callee == "__builtin_popcount" || call->callee == "__builtin_popcountl"
                || call->callee == "__builtin_popcountll")
            && call->args.size() == 1) {
            call->resolvedCallee = call->callee;
            call->richType = Type::fromTypeKind(TypeKind::Int32);
            call->inferredType = TypeKind::Int32;
            return true;
        }
        if ((call->callee == "__builtin_bswap16" || call->callee == "__builtin_bswap32"
                || call->callee == "__builtin_bswap64")
            && call->args.size() == 1) {
            call->resolvedCallee = call->callee;
            Type rt { };
            rt.base = (call->callee == "__builtin_bswap16") ? BaseTypeKind::UInt16
                : (call->callee == "__builtin_bswap32")     ? BaseTypeKind::UInt32
                                                            : BaseTypeKind::UInt64;
            call->richType = rt;
            call->inferredType = rt.toTypeKind();
            return true;
        }
        if (call->callee == "__builtin_memcpy" && call->args.size() == 3) {
            call->resolvedCallee = "memcpy";
            Type vp { };
            vp.base = BaseTypeKind::Void;
            vp.pointerDepth = 1;
            call->richType = vp;
            call->inferredType = vp.toTypeKind();
            return true;
        }
        if (call->callee == "__builtin_memcmp" && call->args.size() == 3) {
            call->resolvedCallee = "memcmp";
            call->richType = Type::fromTypeKind(TypeKind::Int32);
            call->inferredType = TypeKind::Int32;
            return true;
        }
        if (call->callee == "__builtin_unreachable" && call->args.empty()) {
            call->resolvedCallee = "__builtin_unreachable";
            call->richType = Type::fromTypeKind(TypeKind::Void);
            call->inferredType = TypeKind::Void;
            return true;
        }
        if (call->callee == "__builtin_abort" && call->args.empty()) {
            call->resolvedCallee = "abort";
            call->richType = Type::fromTypeKind(TypeKind::Void);
            call->inferredType = TypeKind::Void;
            return true;
        }
        if (call->callee == "__builtin_assume" && call->args.size() == 1) {
            call->resolvedCallee = "__builtin_assume";
            call->richType = Type::fromTypeKind(TypeKind::Void);
            call->inferredType = TypeKind::Void;
            return true;
        }
        if (call->callee == "__builtin_launder" && call->args.size() == 1) {
            if (!call->args[0]->richType.isPointer()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, call->location, call->callee);
                return false;
            }
            call->resolvedCallee = "__builtin_launder";
            call->richType = call->args[0]->richType;
            call->inferredType = call->richType.toTypeKind();
            return true;
        }
        if (call->callee == "__builtin_constant_p" && call->args.size() == 1) {
            int64_t folded = 0;
            call->resolvedCallee = "__builtin_constant_p";
            call->builtinIntValue = evalConstExpr(call->args[0], folded) ? 1u : 0u;
            call->richType = Type::fromTypeKind(TypeKind::Int32);
            call->inferredType = TypeKind::Int32;
            return true;
        }
        if (call->callee == "__builtin_source_location" && call->args.empty()) {
            // [ISO/IEC 14882:2024 §17.9.2] Require std::source_location declaration before using __builtin_source_location().
            if (!structs_.contains("std::source_location::__impl") && !structs_.contains("std::source_location")) {
                diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, call->location, "std::source_location");
                return false;
            }
            Type vp { };
            vp.base = BaseTypeKind::Void;
            vp.pointerDepth = 1;
            vp.isPointeeConst = true;
            call->resolvedCallee = "__builtin_source_location";
            call->richType = vp;
            call->inferredType = vp.toTypeKind();
            return true;
        }
        if (call->callee == "__builtin_is_constant_evaluated" && call->args.empty()) {
            call->resolvedCallee = "__builtin_is_constant_evaluated";
            call->richType = Type::fromTypeKind(TypeKind::Bool);
            call->inferredType = TypeKind::Bool;
            return true;
        }
        if (call->callee == "__builtin_addressof" && call->args.size() == 1) {
            Type ptrT = call->args[0]->richType;
            ptrT.isReference = false;
            ptrT.isRvalueRef = false;
            if (ptrT.pointerDepth == 0) {
                ptrT.isPointeeConst = ptrT.isConst;
                ptrT.isPointeeVolatile = ptrT.isVolatile;
                ptrT.isConst = false;
                ptrT.isVolatile = false;
            }
            ++ptrT.pointerDepth;
            ptrT.canonicalType = QualType { };
            call->resolvedCallee = "__builtin_addressof";
            call->richType = ptrT;
            call->inferredType = ptrT.toTypeKind();
            return true;
        }
        if ((call->callee == "__builtin_FILE" || call->callee == "__builtin_FUNCTION") && call->args.empty()) {
            Type cstrT { };
            cstrT.base = BaseTypeKind::Int8;
            cstrT.pointerDepth = 1;
            cstrT.isPointeeConst = true;
            call->resolvedCallee = call->callee;
            call->builtinStringValue = (call->callee == "__builtin_FILE")
                ? ((tu_ != nullptr && !tu_->sourceFilePath.empty()) ? tu_->sourceFilePath : "input.cpp")
                : (!activeFunction_.empty() ? activeFunction_
                                            : (activeFuncDecl_ != nullptr ? activeFuncDecl_->name : ""));
            call->richType = cstrT;
            call->inferredType = cstrT.toTypeKind();
            return true;
        }
        if ((call->callee == "__builtin_LINE" || call->callee == "__builtin_COLUMN") && call->args.empty()) {
            Type u32T { };
            u32T.base = BaseTypeKind::UInt32;
            call->resolvedCallee = call->callee;
            call->builtinIntValue = (call->callee == "__builtin_LINE") ? call->location.line : call->location.column;
            call->richType = u32T;
            call->inferredType = u32T.toTypeKind();
            return true;
        }
        if ((call->callee == "__builtin_huge_val" || call->callee == "__builtin_inf"
                || call->callee == "__builtin_huge_vall" || call->callee == "__builtin_infl"
                || call->callee == "__builtin_huge_valf" || call->callee == "__builtin_inff")
            && call->args.empty()) {
            const bool isF32 = (call->callee == "__builtin_huge_valf" || call->callee == "__builtin_inff");
            call->resolvedCallee = call->callee;
            call->richType = Type::fromTypeKind(isF32 ? TypeKind::Float32 : TypeKind::Float64);
            call->inferredType = isF32 ? TypeKind::Float32 : TypeKind::Float64;
            return true;
        }
        if ((call->callee == "__builtin_nan" || call->callee == "__builtin_nanl"
                || call->callee == "__builtin_nanf")
            && call->args.size() == 1) {
            const bool isF32 = (call->callee == "__builtin_nanf");
            call->resolvedCallee = call->callee;
            call->richType = Type::fromTypeKind(isF32 ? TypeKind::Float32 : TypeKind::Float64);
            call->inferredType = isF32 ? TypeKind::Float32 : TypeKind::Float64;
            return true;
        }
        if ((call->callee == "__builtin_isnan" || call->callee == "__builtin_isinf"
                || call->callee == "__builtin_isfinite" || call->callee == "__builtin_isnormal"
                || call->callee == "__builtin_signbit")
            && call->args.size() == 1) {
            call->resolvedCallee = call->callee;
            call->richType = Type::fromTypeKind(TypeKind::Int32);
            call->inferredType = TypeKind::Int32;
            return true;
        }
        if ((call->callee == "__builtin_fabs" || call->callee == "__builtin_fabsf") && call->args.size() == 1) {
            const bool isF32 = (call->callee == "__builtin_fabsf");
            call->resolvedCallee = call->callee;
            call->richType = Type::fromTypeKind(isF32 ? TypeKind::Float32 : TypeKind::Float64);
            call->inferredType = isF32 ? TypeKind::Float32 : TypeKind::Float64;
            return true;
        }
        if ((call->callee == "__builtin_copysign" || call->callee == "__builtin_copysignf") && call->args.size() == 2) {
            const bool isF32 = (call->callee == "__builtin_copysignf");
            call->resolvedCallee = call->callee;
            call->richType = Type::fromTypeKind(isF32 ? TypeKind::Float32 : TypeKind::Float64);
            call->inferredType = isF32 ? TypeKind::Float32 : TypeKind::Float64;
            return true;
        }
        if ((call->callee == "__builtin_isgreater" || call->callee == "__builtin_isgreaterequal"
                || call->callee == "__builtin_isless" || call->callee == "__builtin_islessequal"
                || call->callee == "__builtin_islessgreater" || call->callee == "__builtin_isunordered")
            && call->args.size() == 2) {
            call->resolvedCallee = call->callee;
            call->richType = Type::fromTypeKind(TypeKind::Int32);
            call->inferredType = TypeKind::Int32;
            return true;
        }
        if (call->callee == "__builtin_fpclassify" && call->args.size() == 6) {
            call->resolvedCallee = call->callee;
            call->richType = Type::fromTypeKind(TypeKind::Int32);
            call->inferredType = TypeKind::Int32;
            return true;
        }
        if ((call->callee == "__builtin_creal" || call->callee == "__builtin_crealf" || call->callee == "__builtin_creall"
                || call->callee == "__builtin_cimag" || call->callee == "__builtin_cimagf" || call->callee == "__builtin_cimagl"
                || call->callee == "__builtin_conj")
            && call->args.size() == 1) {
            const bool isF32 = (call->callee == "__builtin_crealf" || call->callee == "__builtin_cimagf");
            call->resolvedCallee = call->callee;
            call->richType = Type::fromTypeKind(isF32 ? TypeKind::Float32 : TypeKind::Float64);
            call->inferredType = isF32 ? TypeKind::Float32 : TypeKind::Float64;
            return true;
        }
        if (call->callee == "__builtin_complex" && call->args.size() == 2) {
            call->resolvedCallee = call->callee;
            call->richType = Type::fromTypeKind(TypeKind::Float64);
            call->inferredType = TypeKind::Float64;
            return true;
        }
        if (call->callee == "__builtin_alloca" && call->args.size() == 1) {
            call->resolvedCallee = call->callee;
            Type vp { };
            vp.base = BaseTypeKind::Void;
            vp.pointerDepth = 1;
            call->richType = vp;
            call->inferredType = vp.toTypeKind();
            return true;
        }
        if (call->callee == "__atomic_store_n" && call->args.size() == 3) {
            if (!call->args[0]->richType.isPointer()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, call->location, call->callee);
                return false;
            }
            call->resolvedCallee = call->callee;
            call->richType = Type::fromTypeKind(TypeKind::Void);
            call->inferredType = TypeKind::Void;
            return true;
        }
        if (call->callee == "__atomic_compare_exchange_n" && call->args.size() == 6) {
            if (!call->args[0]->richType.isPointer() || !call->args[1]->richType.isPointer()) {
                diagnostics_.emitError(DiagnosticId::TypeMismatch, call->location, call->callee);
                return false;
            }
            call->resolvedCallee = call->callee;
            call->richType = Type::fromTypeKind(TypeKind::Bool);
            call->inferredType = TypeKind::Bool;
            return true;
        }
        if (call->callee == "__atomic_thread_fence" && call->args.size() == 1) {
            call->resolvedCallee = call->callee;
            call->richType = Type::fromTypeKind(TypeKind::Void);
            call->inferredType = TypeKind::Void;
            return true;
        }

        // Lambda literal or functor object call: obj(args) via operator().
        if (auto* lamCallee = dynamic_cast<LambdaExpr*>(call->calleeExpr)) {
            if (!synthesizeLambdaClosure(lamCallee)) {
                return false;
            }
            const std::string opSym = lamCallee->synthesizedStructName + "::operator()";
            bool ambiguous = false;
            std::vector<OverloadCandidate> opCands;
            if (const auto ovIt = overloads_.find(opSym); ovIt != overloads_.end()) {
                for (const FunctionSignature& sig : ovIt->second) {
                    if (sig.decl == nullptr) {
                        continue;
                    }
                    const bool isVar = sig.decl->isVariadic;
                    const size_t maxParams = sig.decl->params.size();
                    if (call->args.size() > maxParams && !isVar) {
                        continue;
                    }
                    bool defOk = true;
                    for (size_t k = call->args.size(); k < maxParams; ++k) {
                        if (sig.decl->params[k].defaultValue == nullptr) {
                            defOk = false;
                            break;
                        }
                    }
                    if (!defOk) {
                        continue;
                    }
                    OverloadCandidate c;
                    c.decl = sig.decl;
                    c.isMemberMethod = sig.isMemberMethod;
                    c.isConstMethod = sig.isConstMethod;
                    c.isTemplateInstantiation = sig.decl->isTemplateInstantiation;
                    c.resolvedKey = opSym;
                    const size_t nCheck = std::min(call->args.size(), maxParams);
                    for (size_t i = 0; i < nCheck; ++i) {
                        c.icsList.push_back(buildICS(call->args[i], argTypes[i], sig.decl->params[i].richType, true, false, c.isTemplateInstantiation));
                    }
                    opCands.push_back(std::move(c));
                }
            }
            const OverloadCandidate* opWin = resolveOverloadCandidates(opCands, false, call->location, ambiguous);
            if (ambiguous) {
                return false;
            }
            if (opWin == nullptr) {
                std::vector<FunctionDecl*> tmplDecls;
                bool tmplAmbig = false;
                std::string lookupSym = opSym;
                resolveFunctionTemplateCall(lookupSym, call->templateArgs, call->args, tmplDecls, tmplAmbig, call->location, true);
                if (tmplAmbig) {
                    return false;
                }
                if (!tmplDecls.empty()) {
                    std::vector<OverloadCandidate> cands;
                    for (FunctionDecl* td : tmplDecls) {
                        if (td == nullptr) {
                            continue;
                        }
                        td->isMemberMethod = true;
                        td->ownerStruct = lamCallee->synthesizedStructName;
                        OverloadCandidate c;
                        c.decl = td;
                        c.isTemplateInstantiation = true;
                        c.resolvedKey = opSym;
                        for (size_t i = 0; i < call->args.size() && i < td->params.size(); ++i) {
                            c.icsList.push_back(buildICS(call->args[i], argTypes[i], td->params[i].richType, true, false, true));
                        }
                        cands.push_back(std::move(c));
                    }
                    bool cAmbig = false;
                    const OverloadCandidate* win = resolveOverloadCandidates(cands, false, call->location, cAmbig);
                    if (cAmbig) {
                        return false;
                    }
                    if (win != nullptr && win->decl != nullptr) {
                        if (!applyDefaultArgsAndConversions(call, *win)) {
                            return false;
                        }
                        if (win->decl->returnRichType.base == BaseTypeKind::Auto && win->decl->body != nullptr
                            && win->decl != activeFuncDecl_) {
                            // [ISO/IEC 14882:2024 §9.2.9.6] Deduce placeholder return type before using call result type.
                            const auto savedScopes = scopes_;
                            const auto savedLocalConsts = localConstValues_;
                            const auto savedBlockUsings = blockUsings_;
                            const std::string savedStruct = activeStruct_;
                            const auto savedNs = activeNamespaces_;
                            const int savedLoop = loopDepth_;
                            const int savedSwitch = switchDepth_;
                            const auto savedLabels = functionLabels_;
                            const bool savedConstEval = inConstEvalContext_;
                            FunctionDecl* savedFuncDecl = activeFuncDecl_;
                            Type* savedDeducedReturn = activeDeducedReturn_;
                            loopDepth_ = 0;
                            switchDepth_ = 0;
                            const bool bodyOk = analyzeFunction(win->decl);
                            scopes_ = savedScopes;
                            localConstValues_ = savedLocalConsts;
                            blockUsings_ = savedBlockUsings;
                            activeStruct_ = savedStruct;
                            activeNamespaces_ = savedNs;
                            loopDepth_ = savedLoop;
                            switchDepth_ = savedSwitch;
                            functionLabels_ = savedLabels;
                            inConstEvalContext_ = savedConstEval;
                            activeFuncDecl_ = savedFuncDecl;
                            activeDeducedReturn_ = savedDeducedReturn;
                            if (!bodyOk) {
                                return false;
                            }
                        }
                        call->resolvedDecl = win->decl;
                        call->resolvedCallee = opSym;
                        call->richType = win->decl->returnRichType;
                        call->inferredType = call->richType.toTypeKind();
                        return true;
                    }
                }
                diagnostics_.emitError(DiagnosticId::ArgumentCountMismatch, call->location, opSym);
                return false;
            }
            if (!applyDefaultArgsAndConversions(call, *opWin)) {
                return false;
            }
            call->resolvedDecl = opWin->decl;
            call->resolvedCallee = opSym;
            call->richType = opWin->decl->returnRichType;
            call->inferredType = call->richType.toTypeKind();
            return true;
        }
        if (auto* refCallee = dynamic_cast<DeclRefExpr*>(call->calleeExpr)) {
            Type varT { };
            if (lookupVar(refCallee->name, varT)) {
                if (varT.canonicalType.isValid() && tu_ != nullptr && tu_->typeSystem != nullptr) {
                    const auto& ts = *tu_->typeSystem;
                    QualType curFnQt = varT.canonicalType;
                    if (ts.kindOf(curFnQt) == TypeNodeKind::LValueRef || ts.kindOf(curFnQt) == TypeNodeKind::RValueRef) {
                        curFnQt = ts.nodeOf(curFnQt.id).pointee;
                    }
                    if (ts.kindOf(curFnQt) == TypeNodeKind::Pointer && ts.nodeOf(curFnQt.id).pointee.isValid()) {
                        curFnQt = ts.nodeOf(curFnQt.id).pointee;
                    }
                    if (curFnQt.isValid() && ts.kindOf(curFnQt) == TypeNodeKind::Function) {
                        const QualType fnRetQt = ts.nodeOf(curFnQt.id).returnType;
                        if (!analyzeExpr(refCallee)) {
                            return false;
                        }
                        Type retT = Type::fromTypeKind(TypeKind::Void);
                        if (fnRetQt.isValid()) {
                            retT = resolveType(tu_->typeSystem->toLegacyType(fnRetQt), activeNamespaces_);
                        }
                        call->richType = retT;
                        call->inferredType = retT.toTypeKind();
                        call->resolvedCallee = "__centurion_fp_call";
                        return true;
                    }
                }
                if (varT.base == BaseTypeKind::Function
                    || (varT.base == BaseTypeKind::Void && varT.pointerDepth == 1)) {
                    // [ISO/IEC 14882:2024 §7.6.1.3] Allow indirect call through a decayed function-pointer variable (mirrors arbitrary-expr path).
                    if (!analyzeExpr(refCallee)) {
                        return false;
                    }
                    call->richType = Type::fromTypeKind(TypeKind::Void);
                    call->inferredType = TypeKind::Void;
                    call->resolvedCallee = "__centurion_fp_call";
                    return true;
                }
            }
            if (lookupVar(refCallee->name, varT) && varT.base == BaseTypeKind::Struct && !varT.isPointer()) {
                if (!analyzeExpr(refCallee)) {
                    return false;
                }
                const std::string opSym = varT.structName + "::operator()";
                bool ambiguous = false;
                const bool isConstObj = varT.isConst || varT.isPointeeConst;
                std::vector<OverloadCandidate> opCands;
                if (const auto ovIt = overloads_.find(opSym); ovIt != overloads_.end()) {
                    for (const FunctionSignature& sig : ovIt->second) {
                        if (sig.decl == nullptr) {
                            continue;
                        }
                        const bool isVar = sig.decl->isVariadic;
                        const size_t maxParams = sig.decl->params.size();
                        if (call->args.size() > maxParams && !isVar) {
                            continue;
                        }
                        bool defOk = true;
                        for (size_t k = call->args.size(); k < maxParams; ++k) {
                            if (sig.decl->params[k].defaultValue == nullptr) {
                                defOk = false;
                                break;
                            }
                        }
                        if (!defOk) {
                            continue;
                        }
                        OverloadCandidate c;
                        c.decl = sig.decl;
                        c.isMemberMethod = sig.isMemberMethod;
                        c.isConstMethod = sig.isConstMethod;
                        c.isTemplateInstantiation = sig.decl->isTemplateInstantiation;
                        c.resolvedKey = opSym;
                        const size_t nCheck = std::min(call->args.size(), maxParams);
                        for (size_t i = 0; i < nCheck; ++i) {
                            c.icsList.push_back(buildICS(call->args[i], argTypes[i], sig.decl->params[i].richType, true, false, c.isTemplateInstantiation));
                        }
                        opCands.push_back(std::move(c));
                    }
                }
                const OverloadCandidate* opWin = resolveOverloadCandidates(opCands, isConstObj, call->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
                if (opWin == nullptr) {
                    std::vector<FunctionDecl*> tmplDecls;
                    bool tmplAmbig = false;
                    std::string lookupSym = opSym;
                    resolveFunctionTemplateCall(lookupSym, call->templateArgs, call->args, tmplDecls, tmplAmbig, call->location, true);
                    if (tmplAmbig) {
                        return false;
                    }
                    if (!tmplDecls.empty()) {
                        std::vector<OverloadCandidate> cands;
                        for (FunctionDecl* td : tmplDecls) {
                            if (td == nullptr) {
                                continue;
                            }
                            td->isMemberMethod = true;
                            td->ownerStruct = varT.structName;
                            OverloadCandidate c;
                            c.decl = td;
                            c.isTemplateInstantiation = true;
                            c.resolvedKey = opSym;
                            for (size_t i = 0; i < call->args.size() && i < td->params.size(); ++i) {
                                c.icsList.push_back(buildICS(call->args[i], argTypes[i], td->params[i].richType, true, false, true));
                            }
                            cands.push_back(std::move(c));
                        }
                        bool cAmbig = false;
                        const OverloadCandidate* win = resolveOverloadCandidates(cands, isConstObj, call->location, cAmbig);
                        if (cAmbig) {
                            return false;
                        }
                        if (win != nullptr && win->decl != nullptr) {
                            if (!applyDefaultArgsAndConversions(call, *win)) {
                                return false;
                            }
                            if (win->decl->returnRichType.base == BaseTypeKind::Auto && win->decl->body != nullptr) {
                                const auto savedScopes = scopes_;
                                const auto savedLocalConsts = localConstValues_;
                                const auto savedBlockUsings = blockUsings_;
                                const std::string savedStruct = activeStruct_;
                                const auto savedNs = activeNamespaces_;
                                const int savedLoop = loopDepth_;
                                const int savedSwitch = switchDepth_;
                                const auto savedLabels = functionLabels_;
                                const bool savedConstEval = inConstEvalContext_;
                                FunctionDecl* savedFuncDecl = activeFuncDecl_;
                                loopDepth_ = 0;
                                switchDepth_ = 0;
                                const bool bodyOk = analyzeFunction(win->decl);
                                scopes_ = savedScopes;
                                localConstValues_ = savedLocalConsts;
                                blockUsings_ = savedBlockUsings;
                                activeStruct_ = savedStruct;
                                activeNamespaces_ = savedNs;
                                loopDepth_ = savedLoop;
                                switchDepth_ = savedSwitch;
                                functionLabels_ = savedLabels;
                                inConstEvalContext_ = savedConstEval;
                                activeFuncDecl_ = savedFuncDecl;
                                if (!bodyOk) {
                                    return false;
                                }
                            }
                            call->resolvedDecl = win->decl;
                            call->resolvedCallee = opSym;
                            call->richType = win->decl->returnRichType;
                            call->inferredType = call->richType.toTypeKind();
                            return true;
                        }
                    }
                    diagnostics_.emitError(DiagnosticId::ArgumentCountMismatch, call->location, opSym);
                    return false;
                }
                if (!applyDefaultArgsAndConversions(call, *opWin)) {
                    return false;
                }
                call->resolvedDecl = opWin->decl;
                call->resolvedCallee = opSym;
                call->richType = opWin->decl->returnRichType;
                call->inferredType = call->richType.toTypeKind();
                return true;
            }
        }

        // Arbitrary expression indirect call: (*fn)(args), fn_arr[i](args), etc.
        if (call->calleeExpr != nullptr
            && dynamic_cast<DeclRefExpr*>(call->calleeExpr) == nullptr
            && dynamic_cast<MemberExpr*>(call->calleeExpr) == nullptr
            && dynamic_cast<QualifiedRefExpr*>(call->calleeExpr) == nullptr
            && dynamic_cast<LambdaExpr*>(call->calleeExpr) == nullptr) {
            if (!analyzeExpr(call->calleeExpr)) {
                return false;
            }
            const Type& ct = call->calleeExpr->richType;
            bool isFnPtr = false;
            QualType fnQt { };
            if (tu_ != nullptr && tu_->typeSystem != nullptr && ct.canonicalType.isValid()) {
                const auto& ts = *tu_->typeSystem;
                const auto& node = ts.nodeOf(ct.canonicalType.id);
                if (node.kind == TypeNodeKind::Function) {
                    isFnPtr = true;
                    fnQt = ct.canonicalType;
                } else if (node.kind == TypeNodeKind::Pointer && node.pointee.isValid()
                    && ts.kindOf(node.pointee) == TypeNodeKind::Function) {
                    isFnPtr = true;
                    fnQt = node.pointee;
                } else if (node.kind == TypeNodeKind::MemberPointer && node.memberType.isValid()
                    && ts.kindOf(node.memberType) == TypeNodeKind::Function) {
                    isFnPtr = true;
                    fnQt = node.memberType;
                }
            }
            if (!isFnPtr && (ct.base == BaseTypeKind::Function || (ct.base == BaseTypeKind::Void && ct.pointerDepth == 1))) {
                isFnPtr = true;
            }
            if (isFnPtr) {
                Type retT = Type::fromTypeKind(TypeKind::Void);
                if (fnQt.isValid() && tu_ != nullptr && tu_->typeSystem != nullptr) {
                    const QualType fnRetQt = tu_->typeSystem->nodeOf(fnQt.id).returnType;
                    if (fnRetQt.isValid()) {
                        retT = resolveType(tu_->typeSystem->toLegacyType(fnRetQt), activeNamespaces_);
                    }
                }
                call->richType = retT;
                call->inferredType = retT.toTypeKind();
                call->resolvedCallee = "__centurion_fp_call";
                return true;
            }
        }

        if (call->calleeExpr != nullptr
            && dynamic_cast<MemberExpr*>(call->calleeExpr) == nullptr
            && dynamic_cast<QualifiedRefExpr*>(call->calleeExpr) == nullptr
            && dynamic_cast<DeclRefExpr*>(call->calleeExpr) == nullptr) {
            if (!analyzeExpr(call->calleeExpr)) {
                return false;
            }
            const Type& fnT = call->calleeExpr->richType;
            if (fnT.base == BaseTypeKind::Struct && !fnT.isPointer()) {
                const std::string opSym = fnT.structName + "::operator()";
                bool ambiguous = false;
                const bool isConstObj = fnT.isConst || fnT.isPointeeConst;
                const FunctionSignature* opSig = resolveOverload(opSym, argTypes, isConstObj, call->location, ambiguous);
                if (ambiguous) {
                    return false;
                }
                if (opSig == nullptr) {
                    std::vector<FunctionDecl*> tmplDecls;
                    bool tmplAmbig = false;
                    std::string lookupSym = opSym;
                    resolveFunctionTemplateCall(lookupSym, call->templateArgs, call->args, tmplDecls, tmplAmbig, call->location, true);
                    if (tmplAmbig) {
                        return false;
                    }
                    if (!tmplDecls.empty()) {
                        std::vector<OverloadCandidate> cands;
                        for (FunctionDecl* td : tmplDecls) {
                            if (td == nullptr) {
                                continue;
                            }
                            td->isMemberMethod = true;
                            td->ownerStruct = fnT.structName;
                            OverloadCandidate c;
                            c.decl = td;
                            c.isTemplateInstantiation = true;
                            c.resolvedKey = opSym;
                            for (size_t i = 0; i < call->args.size() && i < td->params.size(); ++i) {
                                c.icsList.push_back(buildICS(call->args[i], argTypes[i], td->params[i].richType, true, false, true));
                            }
                            cands.push_back(std::move(c));
                        }
                        bool cAmbig = false;
                        const OverloadCandidate* win = resolveOverloadCandidates(cands, isConstObj, call->location, cAmbig);
                        if (cAmbig) {
                            return false;
                        }
                        if (win != nullptr && win->decl != nullptr) {
                            if (win->decl->returnRichType.base == BaseTypeKind::Auto && win->decl->body != nullptr) {
                                const auto savedScopes = scopes_;
                                const auto savedLocalConsts = localConstValues_;
                                const auto savedBlockUsings = blockUsings_;
                                const std::string savedStruct = activeStruct_;
                                const auto savedNs = activeNamespaces_;
                                const int savedLoop = loopDepth_;
                                const int savedSwitch = switchDepth_;
                                const auto savedLabels = functionLabels_;
                                const bool savedConstEval = inConstEvalContext_;
                                FunctionDecl* savedFuncDecl = activeFuncDecl_;
                                loopDepth_ = 0;
                                switchDepth_ = 0;
                                const bool bodyOk = analyzeFunction(win->decl);
                                scopes_ = savedScopes;
                                localConstValues_ = savedLocalConsts;
                                blockUsings_ = savedBlockUsings;
                                activeStruct_ = savedStruct;
                                activeNamespaces_ = savedNs;
                                loopDepth_ = savedLoop;
                                switchDepth_ = savedSwitch;
                                functionLabels_ = savedLabels;
                                inConstEvalContext_ = savedConstEval;
                                activeFuncDecl_ = savedFuncDecl;
                                if (!bodyOk) {
                                    return false;
                                }
                            }
                            call->resolvedDecl = win->decl;
                            call->resolvedCallee = opSym;
                            call->richType = win->decl->returnRichType;
                            call->inferredType = call->richType.toTypeKind();
                            return true;
                        }
                    }
                    diagnostics_.emitError(DiagnosticId::ArgumentCountMismatch, call->location, opSym);
                    return false;
                }
                call->resolvedDecl = opSig->decl;
                call->resolvedCallee = opSym;
                call->richType = opSig->returnType;
                call->inferredType = call->richType.toTypeKind();
                return true;
            }
        }

        auto handleConstevalCall = [&](CallExpr* callNode, FunctionDecl* callee) -> bool {
            if (callee == nullptr) {
                return true;
            }
            if (!callee->isDeclarationOnly && callee->body != nullptr
                && (callee->isConsteval
                    || (callee->isConstexpr
                        && (callee->isTemplateInstantiation || callee->isDefaulted
                            || (callee->isMemberMethod && callee->name == "operator()"))))
                && !analyzedFunctions_.contains(callee)) {
                const auto savedScopes = scopes_;
                const auto savedLocalConsts = localConstValues_;
                const auto savedBlockUsings = blockUsings_;
                const auto savedNs = activeNamespaces_;
                const std::string savedStruct = activeStruct_;
                const std::string savedFn = activeFunction_;
                FunctionDecl* savedFnDecl = activeFuncDecl_;
                const int savedLoop = loopDepth_;
                const int savedSwitch = switchDepth_;
                const auto savedLabels = functionLabels_;
                const bool savedCE = inConstEvalContext_;
                Type* savedDed = activeDeducedReturn_;
                const bool bodyOk = analyzeFunction(callee);
                scopes_ = savedScopes;
                localConstValues_ = savedLocalConsts;
                blockUsings_ = savedBlockUsings;
                activeNamespaces_ = savedNs;
                activeStruct_ = savedStruct;
                activeFunction_ = savedFn;
                activeFuncDecl_ = savedFnDecl;
                loopDepth_ = savedLoop;
                switchDepth_ = savedSwitch;
                functionLabels_ = savedLabels;
                inConstEvalContext_ = savedCE;
                activeDeducedReturn_ = savedDed;
                if (!bodyOk) {
                    return false;
                }
            }
            if (!callee->isConsteval) {
                return true;
            }
            APValue ceVal;
            if (evalConstValue(callNode, ceVal)) {
                if (ceVal.kind == APValueKind::Int) {
                    callNode->hasConstevalValue = true;
                    callNode->constevalValue = ceVal.intVal;
                } else if (ceVal.kind == APValueKind::Float) {
                    callNode->hasConstevalFloat = true;
                    callNode->constevalFloat = ceVal.floatVal;
                }
                return true;
            }
            if (inConstEvalContext_) {
                return true;
            }
            // [ISO/IEC 14882:2024 P2564R3] Escalate immediate-escalating functions calling consteval expressions.
            if (activeFuncDecl_ != nullptr && !activeFuncDecl_->isConsteval
                && (activeFuncDecl_->isTemplateInstantiation || activeFuncDecl_->isDefaulted
                    || (activeFuncDecl_->isMemberMethod && activeFuncDecl_->name == "operator()"))) {
                activeFuncDecl_->isConsteval = true;
                return true;
            }
            diagnostics_.emitError(DiagnosticId::ConstEvalRequired, callNode->location, callNode->resolvedCallee);
            return false;
        };

        // [ISO/IEC 14882:2024 §11.4.3.2] Rewrite unqualified static sibling calls inside methods to Class::name(...).
        if (!activeStruct_.empty() && activeFuncDecl_ != nullptr && !activeFuncDecl_->isFriend
            && (call->calleeExpr == nullptr || dynamic_cast<DeclRefExpr*>(call->calleeExpr) != nullptr)
            && !call->callee.empty() && call->callee.find("::") == std::string::npos
            && call->callee != "operator delete" && call->callee != "operator delete[]"
            && call->callee != "operator new" && call->callee != "operator new[]") {
            Type localShadowT { };
            if (!lookupVar(call->callee, localShadowT)) {
                std::string foundStaticOwner;
                std::queue<std::string> baseQueue;
                std::unordered_set<std::string> visitedBases;
                baseQueue.push(activeStruct_);
                visitedBases.insert(activeStruct_);
                while (!baseQueue.empty() && foundStaticOwner.empty()) {
                    const std::string cur = std::move(baseQueue.front());
                    baseQueue.pop();
                    if (const auto ovIt = overloads_.find(cur + "::" + call->callee); ovIt != overloads_.end()) {
                        for (const FunctionSignature& sig : ovIt->second) {
                            if (sig.decl != nullptr && sig.decl->isStatic && !sig.decl->isFriend) {
                                foundStaticOwner = cur;
                                break;
                            }
                        }
                    }
                    if (foundStaticOwner.empty()) {
                        if (const auto sit = structs_.find(cur); sit != structs_.end() && sit->second != nullptr) {
                            if (!sit->second->baseStructName.empty() && visitedBases.insert(sit->second->baseStructName).second) {
                                baseQueue.push(sit->second->baseStructName);
                            }
                            for (const BaseClassSpec& bs : sit->second->bases) {
                                if (!bs.baseName.empty() && visitedBases.insert(bs.baseName).second) {
                                    baseQueue.push(bs.baseName);
                                }
                            }
                        }
                    }
                }
                if (!foundStaticOwner.empty()) {
                    call->callee = foundStaticOwner + "::" + call->callee;
                    call->calleeExpr = nullptr;
                }
            }
        }

        // [ISO/IEC 14882:2024 §11.4.3.2] Rewrite unqualified non-static member calls inside methods to this->name(...).
        if (!activeStruct_.empty() && activeFuncDecl_ != nullptr && activeFuncDecl_->isMemberMethod
            && !activeFuncDecl_->isStatic
            && (call->calleeExpr == nullptr || dynamic_cast<DeclRefExpr*>(call->calleeExpr) != nullptr)
            && !call->callee.empty() && call->callee.find("::") == std::string::npos
            && call->callee != "operator delete" && call->callee != "operator delete[]"
            && call->callee != "operator new" && call->callee != "operator new[]") {
            Type localShadowT { };
            bool shadowedByBlockUsing = false;
            // [ISO/IEC 14882:2024 §6.5.3] Block-local using-declaration hides enclosing class member names.
            for (const auto& frame : blockUsings_) {
                for (const UsingDecl* ud : frame) {
                    if (ud != nullptr && !ud->isDirective && !ud->isNamespaceAlias && ud->name == call->callee) {
                        shadowedByBlockUsing = true;
                        break;
                    }
                }
                if (shadowedByBlockUsing) {
                    break;
                }
            }
            if (!lookupVar(call->callee, localShadowT) && !shadowedByBlockUsing) {
                bool foundMemberMethod = false;
                std::queue<std::string> baseQueue;
                std::unordered_set<std::string> visitedBases;
                baseQueue.push(activeStruct_);
                visitedBases.insert(activeStruct_);
                while (!baseQueue.empty() && !foundMemberMethod) {
                    const std::string cur = std::move(baseQueue.front());
                    baseQueue.pop();
                    if (const auto ovIt = overloads_.find(cur + "::" + call->callee); ovIt != overloads_.end()) {
                        for (const FunctionSignature& sig : ovIt->second) {
                            if (sig.decl != nullptr && sig.decl->isMemberMethod && !sig.decl->isStatic
                                && !sig.decl->isConstructor) {
                                foundMemberMethod = true;
                                break;
                            }
                        }
                    }
                    if (!foundMemberMethod) {
                        for (const TemplateDecl* td : templates_) {
                            if (td != nullptr && td->templatedFunction != nullptr
                                && td->templatedFunction->isMemberMethod && !td->templatedFunction->isStatic
                                && !td->templatedFunction->isConstructor
                                && td->templatedFunction->ownerStruct == cur && td->name == call->callee) {
                                foundMemberMethod = true;
                                break;
                            }
                        }
                    }
                    if (!foundMemberMethod) {
                        if (const auto sit = structs_.find(cur); sit != structs_.end() && sit->second != nullptr) {
                            if (!sit->second->baseStructName.empty() && visitedBases.insert(sit->second->baseStructName).second) {
                                baseQueue.push(sit->second->baseStructName);
                            }
                            for (const BaseClassSpec& bs : sit->second->bases) {
                                if (!bs.baseName.empty() && visitedBases.insert(bs.baseName).second) {
                                    baseQueue.push(bs.baseName);
                                }
                            }
                        }
                    }
                }
                if (foundMemberMethod) {
                    auto thisOwned = std::make_unique<ThisExpr>();
                    thisOwned->location = call->location;
                    ThisExpr* thisRaw = thisOwned.get();
                    tu_->synthesizedNodes.push_back(std::move(thisOwned));

                    auto memOwned = std::make_unique<MemberExpr>();
                    memOwned->location = call->location;
                    memOwned->base = thisRaw;
                    memOwned->memberName = call->callee;
                    memOwned->isArrow = true;
                    MemberExpr* memRaw = memOwned.get();
                    tu_->synthesizedNodes.push_back(std::move(memOwned));
                    call->calleeExpr = memRaw;
                } else if (activeStruct_.starts_with("__lambda_")) {
                    Type encThisT { };
                    if (lookupVar("__enclosing_this", encThisT) && encThisT.isPointer()
                        && encThisT.base == BaseTypeKind::Struct) {
                        const std::string encSym = encThisT.structName + "::" + call->callee;
                        if (overloads_.contains(encSym)) {
                            auto refOwned = std::make_unique<DeclRefExpr>();
                            refOwned->location = call->location;
                            refOwned->name = "__enclosing_this";
                            DeclRefExpr* refRaw = refOwned.get();
                            tu_->synthesizedNodes.push_back(std::move(refOwned));

                            auto memOwned = std::make_unique<MemberExpr>();
                            memOwned->location = call->location;
                            memOwned->base = refRaw;
                            memOwned->memberName = call->callee;
                            memOwned->isArrow = true;
                            MemberExpr* memRaw = memOwned.get();
                            tu_->synthesizedNodes.push_back(std::move(memOwned));
                            call->calleeExpr = memRaw;
                        }
                    }
                }
            }
        }

        // Member call: obj.method(args) or ptr->method(args)
        if (auto* mem = dynamic_cast<MemberExpr*>(call->calleeExpr)) {
            if (!analyzeExpr(mem->base)) {
                return false;
            }
            Type objT = mem->base->richType;
            objT.isReference = false;
            if (mem->isArrow) {
                // [ISO/IEC 14882:2024 §12.4.5] Iteratively drill through class-returning operator->() with bounded hops.
                int arrowHops = 0;
                constexpr int kMaxArrowHops = 64;
                while (!objT.isPointer() && objT.base == BaseTypeKind::Struct && arrowHops < kMaxArrowHops) {
                    bool arrowAmbiguous = false;
                    const bool isConstObj = objT.isConst || objT.isPointeeConst;
                    FunctionDecl* arrowDecl = nullptr;
                    Type arrowRet { };
                    const FunctionSignature* arrowSig = resolveOverload(objT.structName + "::operator->", { }, isConstObj, call->location, arrowAmbiguous);
                    if (arrowAmbiguous) {
                        return false;
                    }
                    if (arrowSig != nullptr && arrowSig->decl != nullptr) {
                        arrowDecl = arrowSig->decl;
                        arrowRet = arrowSig->returnType;
                    } else if (arrowSig == nullptr) {
                        std::vector<FunctionDecl*> tmplDecls;
                        bool tmplAmbig = false;
                        std::string tmplKey = objT.structName + "::operator->";
                        const size_t savedDiags = diagnostics_.snapshot();
                        const bool okTmpl = resolveFunctionTemplateCall(tmplKey, { }, { }, tmplDecls, tmplAmbig, call->location, true);
                        diagnostics_.restore(savedDiags);
                        if (okTmpl && !tmplDecls.empty() && tmplDecls[0] != nullptr) {
                            arrowDecl = tmplDecls[0];
                            arrowRet = arrowDecl->returnRichType;
                        }
                    }
                    if (arrowDecl == nullptr) {
                        break;
                    }
                    Type effRet = arrowRet;
                    effRet.isReference = false;
                    effRet.isRvalueRef = false;
                    if (effRet.isPointer()) {
                        if (effRet.isArray() || effRet.isUnboundedArray) {
                            // [ISO/IEC 14882:2024 §7.6.1.5] Arrow member access cannot dereference a pointer to array.
                            diagnostics_.emitError(DiagnosticId::TypeMismatch, mem->location, mem->memberName);
                            return false;
                        }
                        mem->resolvedDecl = arrowDecl;
                        objT = effRet;
                        break;
                    }
                    if (effRet.base == BaseTypeKind::Struct) {
                        auto interMem = std::make_unique<MemberExpr>();
                        interMem->location = mem->location;
                        interMem->base = mem->base;
                        interMem->memberName = "operator->";
                        interMem->isArrow = false;
                        MemberExpr* interMemRaw = interMem.get();
                        tu_->synthesizedNodes.push_back(std::move(interMem));

                        auto interCall = std::make_unique<CallExpr>();
                        interCall->location = call->location;
                        interCall->callee = "operator->";
                        interCall->calleeExpr = interMemRaw;
                        interCall->resolvedDecl = arrowDecl;
                        interCall->resolvedCallee = arrowDecl->qualifiedName;
                        interCall->richType = arrowRet;
                        interCall->inferredType = arrowRet.toTypeKind();
                        interCall->isLValue = arrowRet.isReference && !arrowRet.isRvalueRef;
                        mem->base = interCall.get();
                        tu_->synthesizedNodes.push_back(std::move(interCall));
                        objT = effRet;
                        ++arrowHops;
                        continue;
                    }
                    break;
                }
                if (!objT.isPointer()) {
                    diagnostics_.emitError(DiagnosticId::TypeMismatch, call->location, mem->memberName);
                    return false;
                }
                --objT.pointerDepth;
            }
            if (!mem->memberName.empty() && mem->memberName[0] == '~') {
                if (objT.base != BaseTypeKind::Struct) {
                    // [ISO/IEC 14882:2024 §7.6.1.1] Pseudo-destructor call on a scalar type is a no-op returning void.
                    call->resolvedCallee = "__pseudo_dtor";
                } else {
                    // [ISO/IEC 14882:2024 §11.4.7] Explicit destructor call resolves to user destructor or trivial no-op.
                    const auto sdIt = structs_.find(objT.structName);
                    if (sdIt != structs_.end() && sdIt->second != nullptr && sdIt->second->destructor != nullptr) {
                        if (sdIt->second->destructor->isDeleted) {
                            diagnostics_.emitError(DiagnosticId::DeletedFunctionCall, call->location, mem->memberName);
                            return false;
                        }
                        if (!checkMemberAccess(sdIt->second->qualifiedName, sdIt->second->destructor->access, call->location, mem->memberName)) {
                            return false;
                        }
                        call->resolvedDecl = sdIt->second->destructor;
                        call->resolvedCallee = sdIt->second->destructor->qualifiedName;
                    } else {
                        call->resolvedCallee = "__pseudo_dtor";
                    }
                }
                call->richType = Type::fromTypeKind(TypeKind::Void);
                call->inferredType = TypeKind::Void;
                call->isLValue = false;
                return true;
            }
            if (objT.structName == "std::type_info" && mem->memberName == "name") {
                if (!call->args.empty()) {
                    diagnostics_.emitError(DiagnosticId::ArgumentCountMismatch, call->location, "std::type_info::name");
                    return false;
                }
                call->resolvedCallee = "std::type_info::name";
                Type strT { };
                strT.base = BaseTypeKind::Int8;
                strT.pointerDepth = 1;
                strT.isPointeeConst = true;
                call->richType = strT;
                call->inferredType = TypeKind::Int64;
                return true;
            }

            std::string resolvedMethodSym;
            FunctionDecl* matchedDecl = nullptr;
            OverloadCandidate winningCand;
            bool sawCandidateName = false;
            const bool isConstRec = objT.isConst || objT.isPointeeConst;
            // [ISO/IEC 14882:2024 §11.7.3] Handle qualified member calls such as xp->Base::f().
            std::string searchStartStruct = objT.structName;
            std::string searchMemberName = mem->memberName;
            if (const size_t qSep = mem->memberName.rfind("::"); qSep != std::string::npos) {
                const std::string qualPrefix = mem->memberName.substr(0u, qSep);
                const std::string leafMember = mem->memberName.substr(qSep + 2u);
                std::string resolvedQual = qualPrefix;
                Type qType;
                qType.base = BaseTypeKind::Struct;
                qType.structName = qualPrefix;
                qType = resolveType(qType, activeNamespaces_);
                if (!qType.structName.empty() && structs_.contains(qType.structName)) {
                    resolvedQual = qType.structName;
                }
                if (resolvedQual == objT.structName || isDerivedFrom(objT.structName, resolvedQual)) {
                    searchStartStruct = resolvedQual;
                    searchMemberName = leafMember;
                }
            }
            std::queue<std::string> baseQueue;
            std::unordered_set<std::string> visitedStructs;
            if (!searchStartStruct.empty()) {
                baseQueue.push(searchStartStruct);
                visitedStructs.insert(searchStartStruct);
            }
            while (!baseQueue.empty()) {
                const std::string curStruct = std::move(baseQueue.front());
                baseQueue.pop();
                const std::string candSym = curStruct + "::" + searchMemberName;
                std::vector<OverloadCandidate> memCands;
                std::unordered_set<std::string> visitedKeys;
                auto appendOverloadsFromKey = [&](const std::string& sym) {
                    if (!visitedKeys.insert(sym).second) {
                        return;
                    }
                    const auto ovIt = overloads_.find(sym);
                    if (ovIt == overloads_.end()) {
                        return;
                    }
                    sawCandidateName = true;
                    for (const FunctionSignature& sig : ovIt->second) {
                        const bool isExp = sig.decl != nullptr && !sig.decl->params.empty() && sig.decl->params[0].isExplicitObject;
                        const size_t off = isExp ? 1u : 0u;
                        const bool isVar = sig.decl != nullptr && sig.decl->isVariadic;
                        const size_t maxParams = sig.paramTypes.size() - off;
                        if (call->args.size() > maxParams && !isVar) {
                            continue;
                        }
                        bool defOk = true;
                        for (size_t k = call->args.size() + off; k < sig.paramTypes.size(); ++k) {
                            if (sig.decl == nullptr || k >= sig.decl->params.size() || sig.decl->params[k].defaultValue == nullptr) {
                                defOk = false;
                                break;
                            }
                        }
                        if (!defOk) {
                            continue;
                        }
                        OverloadCandidate c;
                        c.decl = sig.decl;
                        c.isMemberMethod = sig.isMemberMethod;
                        c.isConstMethod = sig.isConstMethod;
                        c.isTemplateInstantiation = sig.decl != nullptr && sig.decl->isTemplateInstantiation;
                        c.resolvedKey = sym;
                        const size_t nCheck = std::min(call->args.size(), maxParams);
                        for (size_t i = 0; i < nCheck; ++i) {
                            c.icsList.push_back(buildICS(call->args[i], argTypes[i], sig.paramTypes[i + off], true, false, c.isTemplateInstantiation));
                        }
                        if (isVar && call->args.size() > maxParams) {
                            for (size_t i = maxParams; i < call->args.size(); ++i) {
                                ImplicitConversionSequence ell;
                                ell.rank = ConversionRank::Ellipsis;
                                ell.primaryKind = ConversionKind::EllipsisConv;
                                c.icsList.push_back(ell);
                            }
                        }
                        memCands.push_back(std::move(c));
                    }
                };
                appendOverloadsFromKey(candSym);

                // [ISO/IEC 14882:2024 §9.9] Include base class overloads imported via member using-declarations.
                if (const auto sitCur = structs_.find(curStruct); sitCur != structs_.end() && sitCur->second != nullptr) {
                    for (const UsingDecl* mud : sitCur->second->memberUsings) {
                        if (mud == nullptr || mud->isDirective || mud->name != mem->memberName || mud->scopes.empty()) {
                            continue;
                        }
                        std::string rawBase;
                        for (size_t si = 0; si < mud->scopes.size(); ++si) {
                            if (si > 0) {
                                rawBase.append("::");
                            }
                            rawBase.append(mud->scopes[si]);
                        }
                        std::string targetBase;
                        std::string sgBase;
                        if (scopeGraph_.resolveTypeName(rawBase, mud->enclosingNamespaces, { }, sgBase) && structs_.contains(sgBase)) {
                            targetBase = structs_.at(sgBase)->qualifiedName;
                        } else if (const size_t pos = curStruct.rfind("::"); pos != std::string::npos
                            && structs_.contains(curStruct.substr(0, pos + 2) + rawBase)) {
                            targetBase = structs_.at(curStruct.substr(0, pos + 2) + rawBase)->qualifiedName;
                        } else if (const auto rbit = structs_.find(rawBase); rbit != structs_.end() && rbit->second != nullptr) {
                            targetBase = rbit->second->qualifiedName;
                        }
                        std::string walkBase = targetBase;
                        int baseDepth = 0;
                        while (!walkBase.empty() && baseDepth++ < 64) {
                            const std::string baseSym = walkBase + "::" + mem->memberName;
                            if (overloads_.contains(baseSym)) {
                                appendOverloadsFromKey(baseSym);
                                break;
                            }
                            const auto bsit = structs_.find(walkBase);
                            if (bsit == structs_.end() || bsit->second == nullptr) {
                                break;
                            }
                            walkBase = bsit->second->baseStructName;
                        }
                    }
                }

                // [ISO/IEC 14882:2024 §13.10.3] Include regular member function templates in overload resolution.
                bool hasMemberTmpl = false;
                for (const TemplateDecl* td : templates_) {
                    if (td != nullptr && td->templatedFunction != nullptr && td->qualifiedName == candSym
                        && (td->templatedFunction->params.empty() || !td->templatedFunction->params[0].isExplicitObject)) {
                        hasMemberTmpl = true;
                        break;
                    }
                }
                if (hasMemberTmpl) {
                    sawCandidateName = true;
                    if (call->templateArgs.empty() && (mem->hasTemplateArgs || !mem->templateArgs.empty())) {
                        call->templateArgs = mem->templateArgs;
                        call->hasTemplateArgs = true;
                        for (Type& ta : call->templateArgs) {
                            if (ta.base != BaseTypeKind::TemplateParam || ta.nonTypeExpr != nullptr) {
                                ta = resolveType(ta, activeNamespaces_);
                            }
                        }
                    }
                    std::string tmplLookup = candSym;
                    std::vector<FunctionDecl*> instDecls;
                    bool tmplAmbig = false;
                    resolveFunctionTemplateCall(
                        tmplLookup,
                        call->templateArgs,
                        call->args,
                        instDecls,
                        tmplAmbig,
                        call->location,
                        !memCands.empty());
                    if (tmplAmbig) {
                        return false;
                    }
                    for (FunctionDecl* instFn : instDecls) {
                        if (instFn == nullptr) {
                            continue;
                        }
                        const bool isVar = instFn->isVariadic;
                        const size_t maxParams = instFn->params.size();
                        if (call->args.size() > maxParams && !isVar) {
                            continue;
                        }
                        bool defOk = true;
                        for (size_t k = call->args.size(); k < maxParams; ++k) {
                            if (instFn->params[k].defaultValue == nullptr) {
                                defOk = false;
                                break;
                            }
                        }
                        if (!defOk) {
                            continue;
                        }
                        OverloadCandidate c;
                        c.decl = instFn;
                        c.isMemberMethod = instFn->isMemberMethod;
                        c.isConstMethod = instFn->isConstMethod;
                        c.isTemplateInstantiation = true;
                        c.resolvedKey = instFn->qualifiedName;
                        const size_t nCheck = std::min(call->args.size(), maxParams);
                        for (size_t i = 0; i < nCheck; ++i) {
                            c.icsList.push_back(buildICS(call->args[i], argTypes[i], instFn->params[i].richType, true, false, true));
                        }
                        if (isVar && call->args.size() > maxParams) {
                            for (size_t i = maxParams; i < call->args.size(); ++i) {
                                ImplicitConversionSequence ell;
                                ell.rank = ConversionRank::Ellipsis;
                                ell.primaryKind = ConversionKind::EllipsisConv;
                                c.icsList.push_back(ell);
                            }
                        }
                        memCands.push_back(std::move(c));
                    }
                }

                if (!memCands.empty()) {
                    // [ISO/IEC 14882:2024 §12.2.2.2] Enforce member function ref-qualifiers (& / &&) on receiver value category.
                    const bool isRValueRec = !mem->isArrow && !mem->base->isLValue;
                    for (OverloadCandidate& c : memCands) {
                        if (c.decl == nullptr) {
                            continue;
                        }
                        if (c.decl->refQualifier == RefQualifier::LValue && isRValueRec && !c.isConstMethod) {
                            c.viable = false;
                        } else if (c.decl->refQualifier == RefQualifier::RValue && !isRValueRec) {
                            c.viable = false;
                        }
                    }
                    bool ambiguous = false;
                    const OverloadCandidate* win = resolveOverloadCandidates(memCands, isConstRec, call->location, ambiguous);
                    if (ambiguous) {
                        return false;
                    }
                    if (win != nullptr && win->decl != nullptr) {
                        winningCand = *win;
                        matchedDecl = win->decl;
                        resolvedMethodSym = win->resolvedKey;
                        break;
                    }
                }
                for (TemplateDecl* td : templates_) {
                    if (td->templatedFunction != nullptr && td->qualifiedName == candSym
                        && !td->templatedFunction->params.empty() && td->templatedFunction->params[0].isExplicitObject) {
                        const std::string instSym = instantiateMemberTemplate(td, call->templateArgs, objT.structName, isConstRec);
                        if (!instSym.empty()) {
                            const auto fit = functions_.find(instSym);
                            if (fit != functions_.end() && fit->second.decl != nullptr) {
                                resolvedMethodSym = instSym;
                                matchedDecl = fit->second.decl;
                                winningCand.decl = matchedDecl;
                                winningCand.resolvedKey = instSym;
                            }
                        }
                        break;
                    }
                }
                // [ISO/IEC 14882:2024 §6.5.2] Derived class member declarations hide base members of the same name.
                if (matchedDecl != nullptr || sawCandidateName) {
                    break;
                }
                const auto sit = structs_.find(curStruct);
                if (sit == structs_.end() || sit->second == nullptr) {
                    continue;
                }
                for (const BaseClassSpec& bs : sit->second->bases) {
                    if (!bs.baseName.empty() && visitedStructs.insert(bs.baseName).second) {
                        baseQueue.push(bs.baseName);
                    }
                }
                if (sit->second->bases.empty() && !sit->second->baseStructName.empty()
                    && visitedStructs.insert(sit->second->baseStructName).second) {
                    baseQueue.push(sit->second->baseStructName);
                }
            }

            if (matchedDecl == nullptr) {
                // [ISO/IEC 14882:2024 §12.4.4] Support invoking callable data member via operator().
                if (!sawCandidateName && !objT.structName.empty()) {
                    if (const auto sitObj = structs_.find(objT.structName); sitObj != structs_.end() && sitObj->second != nullptr) {
                        for (const StructField& fld : sitObj->second->fields) {
                            if (fld.name == mem->memberName && fld.type.base == BaseTypeKind::Struct && !fld.type.isPointer()) {
                                const std::string opCallKey = fld.type.structName + "::operator()";
                                if (overloads_.contains(opCallKey)) {
                                    auto origMem = std::make_unique<MemberExpr>(*mem);
                                    MemberExpr* origRaw = origMem.get();
                                    tu_->synthesizedNodes.push_back(std::move(origMem));
                                    mem->base = origRaw;
                                    mem->memberName = "operator()";
                                    mem->isArrow = false;
                                    call->callee = "operator()";
                                    return analyzeExpr(call);
                                }
                                break;
                            }
                            if (fld.name == mem->memberName && fld.type.isPointer()
                                && fld.type.canonicalType.isValid() && tu_ != nullptr && tu_->typeSystem != nullptr) {
                                const auto& ts = *tu_->typeSystem;
                                const auto& ptrNode = ts.nodeOf(fld.type.canonicalType.id);
                                if (ptrNode.kind == TypeNodeKind::Pointer && ptrNode.pointee.isValid()) {
                                    const auto& fnNode = ts.nodeOf(ptrNode.pointee.id);
                                    if (fnNode.kind == TypeNodeKind::Function) {
                                        const QualType fnRetQt = fnNode.returnType;
                                        if (!analyzeExpr(mem)) {
                                            return false;
                                        }
                                        Type retT = Type::fromTypeKind(TypeKind::Void);
                                        if (fnRetQt.isValid()) {
                                            retT = resolveType(tu_->typeSystem->toLegacyType(fnRetQt), activeNamespaces_);
                                        }
                                        call->richType = retT;
                                        call->inferredType = retT.toTypeKind();
                                        call->resolvedCallee = "__centurion_fp_call";
                                        return true;
                                    }
                                }
                            }
                        }
                    }
                }
                diagnostics_.emitError(
                    sawCandidateName ? DiagnosticId::ArgumentCountMismatch : DiagnosticId::UndeclaredIdentifier,
                    call->location,
                    objT.structName + "::" + mem->memberName);
                return false;
            }
            std::string accessOwner = matchedDecl->ownerStruct;
            AccessSpecifier effectiveAccess = matchedDecl->access;
            // [ISO/IEC 14882:2024 §9.9] A member using-declaration re-declares the base member with its own access.
            if (matchedDecl->ownerStruct != objT.structName) {
                if (const auto sitObj = structs_.find(objT.structName); sitObj != structs_.end() && sitObj->second != nullptr) {
                    for (const UsingDecl* mud : sitObj->second->memberUsings) {
                        if (mud == nullptr || mud->isDirective || mud->name != mem->memberName || mud->scopes.empty()) {
                            continue;
                        }
                        std::string rawBase;
                        for (size_t si = 0; si < mud->scopes.size(); ++si) {
                            if (si > 0) {
                                rawBase.append("::");
                            }
                            rawBase.append(mud->scopes[si]);
                        }
                        std::string targetBase;
                        std::string sgBase;
                        if (scopeGraph_.resolveTypeName(rawBase, mud->enclosingNamespaces, { }, sgBase) && structs_.contains(sgBase)) {
                            targetBase = structs_.at(sgBase)->qualifiedName;
                        } else if (const auto rbit = structs_.find(rawBase); rbit != structs_.end() && rbit->second != nullptr) {
                            targetBase = rbit->second->qualifiedName;
                        }
                        if (!targetBase.empty()
                            && (targetBase == matchedDecl->ownerStruct || isDerivedFrom(targetBase, matchedDecl->ownerStruct))) {
                            accessOwner = objT.structName;
                            effectiveAccess = mud->access;
                            break;
                        }
                    }
                }
            }
            if (!checkMemberAccess(accessOwner, effectiveAccess, call->location, resolvedMethodSym)) {
                return false;
            }
            if (matchedDecl->isDeprecated) {
                // [ISO/IEC 14882:2024 §9.12.5] Warn when calling a [[deprecated]] member function.
                diagnostics_.emit(
                    DiagnosticId::PreprocessorWarning,
                    DiagnosticSeverity::Warning,
                    call->location,
                    "deprecated function called");
            }
            if (!applyDefaultArgsAndConversions(call, winningCand)) {
                return false;
            }
            auto* resolvedMemberDecl = const_cast<FunctionDecl*>(matchedDecl);
            if (resolvedMemberDecl->returnRichType.base == BaseTypeKind::Auto && resolvedMemberDecl->body != nullptr
                && resolvedMemberDecl != activeFuncDecl_) {
                // [ISO/IEC 14882:2024 §9.2.9.6] Deduce placeholder return type before using call result type.
                const auto savedScopes = scopes_;
                const auto savedLocalConsts = localConstValues_;
                const auto savedBlockUsings = blockUsings_;
                const std::string savedStruct = activeStruct_;
                const auto savedNs = activeNamespaces_;
                const int savedLoop = loopDepth_;
                const int savedSwitch = switchDepth_;
                const auto savedLabels = functionLabels_;
                const bool savedConstEval = inConstEvalContext_;
                FunctionDecl* savedFuncDecl = activeFuncDecl_;
                Type* savedDeducedReturn = activeDeducedReturn_;
                loopDepth_ = 0;
                switchDepth_ = 0;
                const bool bodyOk = analyzeFunction(resolvedMemberDecl);
                scopes_ = savedScopes;
                localConstValues_ = savedLocalConsts;
                blockUsings_ = savedBlockUsings;
                activeStruct_ = savedStruct;
                activeNamespaces_ = savedNs;
                loopDepth_ = savedLoop;
                switchDepth_ = savedSwitch;
                functionLabels_ = savedLabels;
                inConstEvalContext_ = savedConstEval;
                activeFuncDecl_ = savedFuncDecl;
                activeDeducedReturn_ = savedDeducedReturn;
                if (!bodyOk) {
                    return false;
                }
            }
            call->resolvedDecl = resolvedMemberDecl;
            call->resolvedCallee = resolvedMethodSym;
            call->richType = resolvedMemberDecl->returnRichType;
            call->inferredType = call->richType.toTypeKind();
            // [ISO/IEC 14882:2024 §7.2.1] Rvalue reference result is an xvalue, not an lvalue.
            call->isLValue = call->richType.isReference && !call->richType.isRvalueRef;
            return handleConstevalCall(call, call->resolvedDecl);
        }

        // Qualified or templated free function call.
        std::string lookupName = call->callee;
        if (!activeStruct_.empty()) {
            const size_t firstSep = lookupName.find("::");
            if (firstSep != std::string::npos) {
                const std::string firstSeg = lookupName.substr(0, firstSep);
                const std::string restSeg = lookupName.substr(firstSep + 2);
                std::string prefix = activeStruct_;
                while (!prefix.empty()) {
                    const auto ait = aliases_.find(prefix + "::" + firstSeg);
                    if (ait != aliases_.end() && ait->second.base == BaseTypeKind::Struct
                        && !ait->second.structName.empty()) {
                        lookupName = ait->second.structName + "::" + restSeg;
                        break;
                    }
                    const size_t cut = prefix.rfind("::");
                    if (cut == std::string::npos) {
                        break;
                    }
                    prefix = prefix.substr(0, cut);
                }
            }
        }
        if (auto* qref = dynamic_cast<QualifiedRefExpr*>(call->calleeExpr)) {
            std::string scopeStr;
            for (size_t i = 0; i < qref->scopes.size(); ++i) {
                if (i > 0) {
                    scopeStr.append("::");
                }
                scopeStr.append(qref->scopes[i]);
                const bool hasScopeArgs = (i < qref->scopeHasTemplateArgs.size() && qref->scopeHasTemplateArgs[i])
                    || (i < qref->scopeTemplateArgs.size() && !qref->scopeTemplateArgs[i].empty());
                if (hasScopeArgs) {
                    const std::vector<Type> emptyArgs;
                    const auto& scopeArgs = i < qref->scopeTemplateArgs.size() ? qref->scopeTemplateArgs[i] : emptyArgs;
                    const std::string instScope = instantiateStructTemplate(scopeStr, scopeArgs, activeNamespaces_);
                    if (!instScope.empty()) {
                        scopeStr = instScope;
                    }
                }
            }
            if (!scopeStr.empty()) {
                scopeStr = scopeGraph_.canonicalizeNamespace(scopeStr, activeNamespaces_);
                auto isCanonicalType = [&](const std::string& s) -> bool {
                    if (const auto sit = structs_.find(s); sit != structs_.end() && sit->second != nullptr
                        && sit->second->qualifiedName == s) {
                        return true;
                    }
                    if (const auto eit = enums_.find(s); eit != enums_.end() && eit->second != nullptr
                        && eit->second->qualifiedName == s) {
                        return true;
                    }
                    return false;
                };
                if (!isCanonicalType(scopeStr)) {
                    for (auto bit = blockUsings_.rbegin(); bit != blockUsings_.rend(); ++bit) {
                        bool resolvedLocalAlias = false;
                        for (auto uit = bit->rbegin(); uit != bit->rend(); ++uit) {
                            const UsingDecl* ud = *uit;
                            if (ud != nullptr && ud->isTypeAlias && ud->name == scopeStr && !ud->aliasTarget.structName.empty()) {
                                scopeStr = ud->aliasTarget.structName;
                                resolvedLocalAlias = true;
                                break;
                            }
                        }
                        if (resolvedLocalAlias) {
                            break;
                        }
                    }
                }
                if (!isCanonicalType(scopeStr) && !activeStruct_.empty()) {
                    // [ISO/IEC 14882:2024 §6.5.2] Search enclosing classes and base classes for qualified call scopes.
                    std::vector<std::string> baseQueue;
                    std::unordered_set<std::string> visitedBases;
                    std::string prefix = activeStruct_;
                    while (!prefix.empty()) {
                        if (visitedBases.insert(prefix).second) {
                            baseQueue.push_back(prefix);
                        }
                        const size_t sep = prefix.rfind("::");
                        if (sep == std::string::npos) {
                            break;
                        }
                        prefix.resize(sep);
                    }
                    for (size_t qi = 0; qi < baseQueue.size(); ++qi) {
                        const std::string& curClass = baseQueue[qi];
                        const std::string cand = curClass + "::" + scopeStr;
                        if (const auto ait = aliases_.find(cand);
                            ait != aliases_.end()
                            && (ait->second.base == BaseTypeKind::Struct || ait->second.base == BaseTypeKind::Enum)
                            && !ait->second.structName.empty()) {
                            scopeStr = ait->second.structName;
                            break;
                        }
                        if (structs_.contains(cand)) {
                            scopeStr = cand;
                            break;
                        }
                        const auto sit = structs_.find(curClass);
                        if (sit != structs_.end() && sit->second != nullptr) {
                            const StructDecl* sd = sit->second;
                            if (!sd->baseStructName.empty() && visitedBases.insert(sd->baseStructName).second) {
                                baseQueue.push_back(sd->baseStructName);
                            }
                            for (const BaseClassSpec& bs : sd->bases) {
                                if (!bs.baseName.empty() && visitedBases.insert(bs.baseName).second) {
                                    baseQueue.push_back(bs.baseName);
                                }
                            }
                        }
                    }
                }
                if (!isCanonicalType(scopeStr)) {
                    std::string resolvedType;
                    if (scopeGraph_.resolveTypeName(scopeStr, activeNamespaces_, blockUsings_, resolvedType)) {
                        scopeStr = std::move(resolvedType);
                    } else {
                        for (auto it = blockUsings_.rbegin(); it != blockUsings_.rend(); ++it) {
                            for (const UsingDecl* ud : *it) {
                                if (ud == nullptr) {
                                    continue;
                                }
                                if (ud->isTypeAlias && ud->name == scopeStr && !ud->aliasTarget.structName.empty()) {
                                    scopeStr = ud->aliasTarget.structName;
                                    break;
                                }
                                if (ud->isDirective && !ud->name.empty()) {
                                    std::string nsTarget;
                                    for (const std::string& seg : ud->scopes) {
                                        if (!nsTarget.empty()) {
                                            nsTarget.append("::");
                                        }
                                        nsTarget.append(seg);
                                    }
                                    if (!nsTarget.empty()) {
                                        nsTarget.append("::");
                                    }
                                    nsTarget.append(ud->name);
                                    const std::string cand = nsTarget + "::" + scopeStr;
                                    if (isCanonicalType(cand)) {
                                        scopeStr = cand;
                                        break;
                                    }
                                }
                            }
                            if (isCanonicalType(scopeStr)) {
                                break;
                            }
                        }
                    }
                }
            }
            lookupName = scopeStr.empty() ? qref->name : (scopeStr + "::" + qref->name);
            if (call->templateArgs.empty() && (qref->hasTemplateArgs || !qref->templateArgs.empty())) {
                call->templateArgs = qref->templateArgs;
                call->hasTemplateArgs = true;
            }
        }

        auto resolveCallAgainstDecls = [&](
                                           const std::vector<FunctionDecl*>& decls,
                                           bool allowExplicit,
                                           OverloadCandidate& outWinner,
                                           bool& outAmbig,
                                           bool& outSawAny) -> bool {
            outAmbig = false;
            outSawAny = !decls.empty();
            std::vector<OverloadCandidate> cands;
            for (FunctionDecl* fn : decls) {
                if (fn == nullptr) {
                    continue;
                }
                const bool isVar = fn->isVariadic;
                const size_t maxParams = fn->params.size();
                if (call->args.size() > maxParams && !isVar) {
                    continue;
                }
                bool defOk = true;
                for (size_t k = call->args.size(); k < maxParams; ++k) {
                    if (fn->params[k].defaultValue == nullptr) {
                        defOk = false;
                        break;
                    }
                }
                if (!defOk) {
                    continue;
                }
                OverloadCandidate c;
                c.decl = fn;
                c.isTemplateInstantiation = fn->isTemplateInstantiation;
                c.resolvedKey = fn->qualifiedName.empty() ? fn->name : fn->qualifiedName;
                const size_t nCheck = std::min(call->args.size(), maxParams);
                for (size_t i = 0; i < nCheck; ++i) {
                    c.icsList.push_back(buildICS(call->args[i], argTypes[i], fn->params[i].richType, true, allowExplicit, c.isTemplateInstantiation));
                }
                if (isVar && call->args.size() > maxParams) {
                    for (size_t i = maxParams; i < call->args.size(); ++i) {
                        ImplicitConversionSequence ell;
                        ell.rank = ConversionRank::Ellipsis;
                        ell.primaryKind = ConversionKind::EllipsisConv;
                        c.icsList.push_back(ell);
                    }
                }
                cands.push_back(std::move(c));
            }
            const OverloadCandidate* win = resolveOverloadCandidates(cands, false, call->location, outAmbig);
            if (win != nullptr) {
                outWinner = *win;
                return true;
            }
            return false;
        };

        // [ISO/IEC 14882:2024 §6.4.1 / §6.5.5] A non-friend function declaration hides a class name of the same spelling.
        bool fnHidesStruct = false;
        if (!call->hasTemplateArgs && call->templateArgs.empty()) {
            if (const auto ovIt = overloads_.find(lookupName); ovIt != overloads_.end()) {
                for (const FunctionSignature& sig : ovIt->second) {
                    if (sig.decl != nullptr && !sig.decl->isFriend && !sig.isMemberMethod) {
                        fnHidesStruct = true;
                        break;
                    }
                }
            }
        }
        // Functional-style temporary struct construction: StructName(args...)
        if (!fnHidesStruct) {
            std::string structKey = lookupName;
            // [ISO/IEC 14882:2024 §11.4.12] Check nested class/alias inside active class before outer namespaces.
            if (!activeStruct_.empty() && call->callee.find("::") == std::string::npos) {
                const std::string nestedCand = activeStruct_ + "::" + call->callee;
                if (structs_.contains(nestedCand)) {
                    structKey = nestedCand;
                } else if (const auto ait = aliases_.find(nestedCand);
                    ait != aliases_.end() && ait->second.base == BaseTypeKind::Struct
                    && !ait->second.isPointer() && !ait->second.isReference
                    && structs_.contains(ait->second.structName)) {
                    structKey = ait->second.structName;
                }
            }
            // [ISO/IEC 14882:2024 §13.8.1] Injected-class-name refers to current class specialization.
            if (!structs_.contains(structKey) && !activeStruct_.empty() && structs_.contains(activeStruct_)) {
                std::string injected = activeStruct_;
                if (const size_t ltPos = injected.find('<'); ltPos != std::string::npos) {
                    injected = injected.substr(0, ltPos);
                }
                if (const size_t sepPos = injected.rfind("::"); sepPos != std::string::npos) {
                    injected = injected.substr(sepPos + 2);
                }
                if (lookupName == injected) {
                    structKey = activeStruct_;
                }
            }
            auto tryResolveStructAlias = [&](const std::string& candName) -> bool {
                const auto ait = aliases_.find(candName);
                if (ait != aliases_.end() && ait->second.base == BaseTypeKind::Struct
                    && !ait->second.isPointer() && !ait->second.isReference
                    && structs_.contains(ait->second.structName)) {
                    structKey = ait->second.structName;
                    return true;
                }
                return false;
            };
            if (!structs_.contains(structKey) && tryResolveStructAlias(structKey)) {
                // Resolved direct alias to a struct type.
            } else if (!structs_.contains(structKey)) {
                // [ISO/IEC 14882:2024 §9.8.2] Resolve function-local type aliases in functional-style casts (e.g. CT(lhs)).
                for (auto bit = blockUsings_.rbegin(); bit != blockUsings_.rend(); ++bit) {
                    bool resolvedLocal = false;
                    for (auto uit = bit->rbegin(); uit != bit->rend(); ++uit) {
                        const UsingDecl* ud = *uit;
                        if (ud != nullptr && ud->isTypeAlias && ud->name == structKey
                            && ud->aliasTarget.base == BaseTypeKind::Struct
                            && !ud->aliasTarget.isPointer() && !ud->aliasTarget.isReference
                            && structs_.contains(ud->aliasTarget.structName)) {
                            structKey = ud->aliasTarget.structName;
                            resolvedLocal = true;
                            break;
                        }
                    }
                    if (resolvedLocal) {
                        break;
                    }
                }
            }
            if (!structs_.contains(structKey) && !activeStruct_.empty()
                && tryResolveStructAlias(activeStruct_ + "::" + structKey)) {
                // Resolved member alias to a struct type (e.g. UserAddressSpace<B>::OwnedFrame).
            } else if (!structs_.contains(structKey) && !activeStruct_.empty()
                && structs_.contains(activeStruct_ + "::" + structKey)) {
                // [ISO/IEC 14882:2024 §11.4.12] Resolve nested class name inside its enclosing class.
                structKey = activeStruct_ + "::" + structKey;
            } else if (!structs_.contains(structKey) && (call->hasTemplateArgs || !call->templateArgs.empty())) {
                std::vector<std::string> searchNs = activeNamespaces_;
                if (!activeStruct_.empty()
                    && std::find(searchNs.begin(), searchNs.end(), activeStruct_) == searchNs.end()) {
                    searchNs.push_back(activeStruct_);
                }
                const std::string inst = instantiateStructTemplate(lookupName, call->templateArgs, searchNs);
                if (!inst.empty()) {
                    structKey = inst;
                    if (!structs_.contains(structKey)) {
                        tryResolveStructAlias(structKey);
                    }
                }
            } else if (!structs_.contains(structKey) && !call->hasTemplateArgs && call->templateArgs.empty()
                && isClassTemplateName(structKey, activeNamespaces_)) {
                const std::string deducedClass = deduceClassTemplateArgs(structKey, call->args, activeNamespaces_);
                if (!deducedClass.empty()) {
                    structKey = deducedClass;
                }
            }
            if (!structs_.contains(structKey)) {
                std::string sgType;
                if (scopeGraph_.resolveTypeName(structKey, activeNamespaces_, blockUsings_, sgType)) {
                    if (structs_.contains(sgType)) {
                        structKey = sgType;
                    } else {
                        tryResolveStructAlias(sgType);
                    }
                }
            }
            if (!structs_.contains(structKey) && !activeNamespaces_.empty()) {
                for (size_t n = activeNamespaces_.size(); n > 0; --n) {
                    std::string prefix;
                    if (activeNamespaces_[n - 1].find("::") != std::string::npos) {
                        prefix = activeNamespaces_[n - 1];
                        prefix.append("::");
                    } else {
                        for (size_t i = 0; i < n; ++i) {
                            prefix.append(activeNamespaces_[i]);
                            prefix.append("::");
                        }
                    }
                    if (structs_.contains(prefix + structKey)) {
                        structKey = prefix + structKey;
                        break;
                    }
                    if (tryResolveStructAlias(prefix + structKey)) {
                        break;
                    }
                }
            }
            const auto stIt = structs_.find(structKey);
            if (stIt != structs_.end()) {
                if (stIt->second->isAbstract) {
                    diagnostics_.emitError(DiagnosticId::AbstractClassInstantiation, call->location, stIt->second->qualifiedName);
                    return false;
                }
                const std::string ctorKey = stIt->second->qualifiedName + "::__ctor";
                Type stType { };
                stType.base = BaseTypeKind::Struct;
                stType.structName = stIt->second->qualifiedName;
                std::vector<FunctionDecl*> ctorDecls;
                if (const auto ovIt = overloads_.find(ctorKey); ovIt != overloads_.end()) {
                    for (const FunctionSignature& s : ovIt->second) {
                        if (s.decl != nullptr) {
                            ctorDecls.push_back(s.decl);
                        }
                    }
                }
                // [ISO/IEC 14882:2024 §11.4.5] Include constructor templates in overload resolution.
                bool hasTmplCtor = false;
                for (const TemplateDecl* td : templates_) {
                    if (td != nullptr && td->templatedFunction != nullptr
                        && td->templatedFunction->isConstructor && td->qualifiedName == ctorKey) {
                        hasTmplCtor = true;
                        break;
                    }
                }
                if (hasTmplCtor) {
                    std::string ctorLookup = ctorKey;
                    std::vector<FunctionDecl*> tmplCtorDecls;
                    bool tmplCtorAmbig = false;
                    resolveFunctionTemplateCall(
                        ctorLookup,
                        { },
                        call->args,
                        tmplCtorDecls,
                        tmplCtorAmbig,
                        call->location,
                        !ctorDecls.empty());
                    if (tmplCtorAmbig) {
                        return false;
                    }
                    for (FunctionDecl* tcd : tmplCtorDecls) {
                        if (tcd != nullptr) {
                            ctorDecls.push_back(tcd);
                        }
                    }
                }
                if (!ctorDecls.empty()) {
                    OverloadCandidate ctorWinner;
                    bool ctorAmbig = false;
                    bool sawCtor = false;
                    if (!resolveCallAgainstDecls(ctorDecls, true, ctorWinner, ctorAmbig, sawCtor)) {
                        if (ctorAmbig) {
                            return false;
                        }
                        // [ISO/IEC 14882:2024 §7.6.1.4 / §11.4.8.3] Functional-style cast via user-defined conversion operator.
                        if (call->args.size() == 1 && call->args[0] != nullptr
                            && call->args[0]->richType.base == BaseTypeKind::Struct
                            && !call->args[0]->richType.isPointer()) {
                            const ImplicitConversionSequence convIcs = buildICS(
                                call->args[0], call->args[0]->richType, stType, true, true, false);
                            if (convIcs.isValid() && convIcs.rank == ConversionRank::UserDefined
                                && !convIcs.isUserConvCtor && convIcs.userConvDecl != nullptr) {
                                auto memOwned = std::make_unique<MemberExpr>();
                                memOwned->location = call->location;
                                memOwned->base = call->args[0];
                                memOwned->memberName = convIcs.userConvDecl->name;
                                memOwned->isArrow = false;
                                MemberExpr* memRaw = memOwned.get();
                                tu_->synthesizedNodes.push_back(std::move(memOwned));
                                call->callee = convIcs.userConvDecl->name;
                                call->calleeExpr = memRaw;
                                call->args.clear();
                                call->resolvedDecl = convIcs.userConvDecl;
                                call->resolvedCallee = convIcs.userConvDecl->qualifiedName;
                                call->richType = stType;
                                call->inferredType = stType.toTypeKind();
                                return true;
                            }
                        }
                        diagnostics_.emitError(DiagnosticId::ArgumentCountMismatch, call->location, ctorKey);
                        return false;
                    }
                    if (!applyDefaultArgsAndConversions(call, ctorWinner)) {
                        return false;
                    }
                    if (ctorWinner.decl != nullptr
                        && !checkMemberAccess(ctorWinner.decl->ownerStruct, ctorWinner.decl->access, call->location, ctorKey)) {
                        return false;
                    }
                    call->resolvedDecl = ctorWinner.decl;
                    call->resolvedCallee = ctorKey;
                    call->richType = stType;
                    call->inferredType = TypeKind::Int64;
                    return true;
                }
                if (call->args.empty()) {
                    call->resolvedCallee = "__ctor_default:" + stIt->second->qualifiedName;
                    call->richType = stType;
                    call->inferredType = TypeKind::Int64;
                    return true;
                }
                if (call->args.size() == 1u && call->args[0] != nullptr
                    && call->args[0]->richType.base == BaseTypeKind::Struct
                    && !call->args[0]->richType.isPointer()
                    && (call->args[0]->richType.structName == stIt->second->qualifiedName
                        || isDerivedFrom(call->args[0]->richType.structName, stIt->second->qualifiedName))) {
                    // [ISO/IEC 14882:2024 §11.4.5.3] Implicit copy/move construction for functional cast T(val).
                    const bool isRval = !call->args[0]->isLValue;
                    const bool blocked = isRval
                        ? (stIt->second->moveCtorDeleted && stIt->second->copyCtorDeleted)
                        : stIt->second->copyCtorDeleted;
                    if (blocked) {
                        diagnostics_.emitError(DiagnosticId::DeletedFunctionCall, call->location, ctorKey);
                        return false;
                    }
                    call->resolvedCallee = "__ctor_copy:" + stIt->second->qualifiedName;
                    call->richType = stType;
                    call->inferredType = TypeKind::Int64;
                    return true;
                }
            }
        }

        const bool explicitTemplateCall = call->hasTemplateArgs || !call->templateArgs.empty();
        // [ISO/IEC 14882:2024 §7.6.1.4] Functional-style type conversion for scalar/alias types such as size_t(3U).
        if (!explicitTemplateCall && call->args.size() <= 1 && !lookupName.empty()) {
            Type probeT;
            probeT.base = BaseTypeKind::Struct;
            probeT.structName = lookupName;
            const Type resolvedAlias = resolveType(probeT, activeNamespaces_);
            if (resolvedAlias.base != BaseTypeKind::Struct && resolvedAlias.base != BaseTypeKind::Void) {
                call->resolvedCallee = "__functional_cast";
                call->richType = resolvedAlias;
                call->inferredType = resolvedAlias.toTypeKind();
                call->isLValue = false;
                return true;
            }
        }
        std::vector<FunctionDecl*> candidateDecls;
        if (!explicitTemplateCall) {
            collectCallCandidates(call, lookupName, argTypes, candidateDecls);
            if (candidateDecls.empty()) {
                if (const auto ovIt = overloads_.find(lookupName); ovIt != overloads_.end()) {
                    for (const FunctionSignature& sig : ovIt->second) {
                        if (sig.decl != nullptr && !sig.decl->isFriend) {
                            candidateDecls.push_back(sig.decl);
                        }
                    }
                }
            }
        }

        bool sawAmbiguous = false;
        bool sawOverloadName = false;
        OverloadCandidate winningFreeCand;
        bool matchedFree = false;

        const auto* calleeQRef = dynamic_cast<const QualifiedRefExpr*>(call->calleeExpr);
        const bool isQualifiedCall = (calleeQRef != nullptr && !calleeQRef->scopes.empty())
            || (lookupName.find("::") != std::string::npos);
        if (!explicitTemplateCall && !isQualifiedCall && candidateDecls.empty() && !activeNamespaces_.empty()) {
            for (size_t n = activeNamespaces_.size(); n > 0; --n) {
                std::string prefix;
                if (activeNamespaces_[n - 1].find("::") != std::string::npos) {
                    prefix = activeNamespaces_[n - 1];
                    prefix.append("::");
                } else {
                    for (size_t i = 0; i < n; ++i) {
                        prefix.append(activeNamespaces_[i]);
                        prefix.append("::");
                    }
                }
                if (const auto ovIt = overloads_.find(prefix + lookupName); ovIt != overloads_.end()) {
                    lookupName = prefix + lookupName;
                    for (const FunctionSignature& sig : ovIt->second) {
                        if (sig.decl != nullptr && !sig.decl->isFriend) {
                            candidateDecls.push_back(sig.decl);
                        }
                    }
                    break;
                }
            }
        }

        // [ISO/IEC 14882:2024 §12.2.2] Gather function template candidates before final overload
        // ranking so deleted non-template overloads (e.g., to_chars(..., bool) = delete) do not
        // preempt better template candidates (e.g., to_chars<unsigned long long>).
        {
            std::vector<FunctionDecl*> tmplDecls;
            bool tmplAmbiguous = false;
            std::string tmplLookup = lookupName;
            const bool hasNonTmplCands = !candidateDecls.empty();
            const size_t preTmplErrs = diagnostics_.snapshot();
            if (resolveFunctionTemplateCall(
                    tmplLookup,
                    call->templateArgs,
                    call->args,
                    tmplDecls,
                    tmplAmbiguous,
                    call->location,
                    hasNonTmplCands)) {
                for (FunctionDecl* d : tmplDecls) {
                    if (d != nullptr) {
                        candidateDecls.push_back(d);
                    }
                }
                if (!candidateDecls.empty()) {
                    matchedFree = resolveCallAgainstDecls(candidateDecls, false, winningFreeCand, sawAmbiguous, sawOverloadName);
                    if (sawAmbiguous) {
                        return false;
                    }
                    if (matchedFree && !winningFreeCand.resolvedKey.empty()) {
                        lookupName = winningFreeCand.resolvedKey;
                    } else if (matchedFree && !tmplLookup.empty()) {
                        lookupName = tmplLookup;
                    }
                }
            } else if (tmplAmbiguous || (!hasNonTmplCands && diagnostics_.snapshot() > preTmplErrs)) {
                return false;
            } else {
                if (!candidateDecls.empty()) {
                    matchedFree = resolveCallAgainstDecls(candidateDecls, false, winningFreeCand, sawAmbiguous, sawOverloadName);
                    if (sawAmbiguous) {
                        return false;
                    }
                }
                if (!matchedFree && explicitTemplateCall) {
                    bool allowFallbackInst = true;
                    // [ISO/IEC 14882:2024 §13.8.4.2] Do not bypass Phase-1 definition-point visibility in explicit template-id fallback.
                    if (!isQualifiedCall && activeFuncDecl_ != nullptr
                        && activeFuncDecl_->isTemplateInstantiation
                        && activeFuncDecl_->templateDefOffset > 0u) {
                        const uint32_t defFile = activeFuncDecl_->templateDefFileId;
                        const uint32_t defOff = activeFuncDecl_->templateDefOffset;
                        std::unordered_set<std::string> adlNamespaces;
                        for (const Expr* arg : call->args) {
                            if (arg != nullptr && (arg->richType.base == BaseTypeKind::Struct || arg->richType.base == BaseTypeKind::Enum)) {
                                const size_t sep = arg->richType.structName.rfind("::");
                                adlNamespaces.insert(sep == std::string::npos ? std::string { } : arg->richType.structName.substr(0, sep));
                            }
                        }
                        std::string activePrefix;
                        for (size_t i = 0; i < activeNamespaces_.size(); ++i) {
                            if (i > 0u) {
                                activePrefix.append("::");
                            }
                            activePrefix.append(activeNamespaces_[i]);
                        }
                        const std::string nsQualified = activePrefix.empty() ? lookupName : (activePrefix + "::" + lookupName);
                        bool sawVisible = false;
                        for (const TemplateDecl* td : templates_) {
                            if (td == nullptr || td->templatedFunction == nullptr || !td->templatedFunction->ownerStruct.empty()) {
                                continue;
                            }
                            if (td->name != lookupName && td->qualifiedName != lookupName && td->qualifiedName != nsQualified) {
                                continue;
                            }
                            std::string tdNs;
                            for (size_t i = 0; i < td->scopeNamespaces.size(); ++i) {
                                if (i > 0u) {
                                    tdNs.append("::");
                                }
                                tdNs.append(td->scopeNamespaces[i]);
                            }
                            if (td->location.fileId != defFile || td->location.offset <= defOff || adlNamespaces.contains(tdNs)) {
                                sawVisible = true;
                                break;
                            }
                        }
                        allowFallbackInst = sawVisible;
                    }
                    if (allowFallbackInst) {
                        const std::string fallbackInst = instantiateFunctionTemplate(
                            lookupName, call->templateArgs, activeNamespaces_, call->args.size());
                        if (!fallbackInst.empty()) {
                            lookupName = fallbackInst;
                            if (const auto ovIt = overloads_.find(lookupName); ovIt != overloads_.end()) {
                                std::vector<FunctionDecl*> fbDecls;
                                for (const FunctionSignature& sig : ovIt->second) {
                                    if (sig.decl != nullptr) {
                                        fbDecls.push_back(sig.decl);
                                    }
                                }
                                matchedFree = resolveCallAgainstDecls(fbDecls, false, winningFreeCand, sawAmbiguous, sawOverloadName);
                                if (sawAmbiguous) {
                                    return false;
                                }
                            }
                        }
                    }
                }
            }
        }

        if (!matchedFree || winningFreeCand.decl == nullptr) {
            diagnostics_.emitError(
                sawOverloadName ? DiagnosticId::ArgumentCountMismatch : DiagnosticId::UndeclaredIdentifier,
                call->location,
                lookupName);
            return false;
        }
        if (winningFreeCand.decl->isDeleted) {
            diagnostics_.emitError(DiagnosticId::DeletedFunctionCall, call->location, lookupName);
            return false;
        }
        if (!inUnevaluatedContext_
            && (winningFreeCand.decl->qualifiedName == "std::declval"
                || winningFreeCand.decl->qualifiedName.starts_with("std::declval<"))) {
            // [ISO/IEC 14882:2024 §22.2.6] Reject odr-use of std::declval outside unevaluated contexts.
            diagnostics_.emitError(
                DiagnosticId::StaticAssertFailed,
                call->location,
                "std::declval can only be used in an unevaluated context");
            return false;
        }
        if (winningFreeCand.decl->isDeprecated) {
            // [ISO/IEC 14882:2024 §9.12.5] Warn when calling a [[deprecated]] function.
            diagnostics_.emit(
                DiagnosticId::PreprocessorWarning,
                DiagnosticSeverity::Warning,
                call->location,
                "deprecated function called");
        }
        if (!applyDefaultArgsAndConversions(call, winningFreeCand)) {
            return false;
        }
        if (winningFreeCand.decl->returnRichType.base == BaseTypeKind::Auto && winningFreeCand.decl->body != nullptr
            && winningFreeCand.decl != activeFuncDecl_) {
            // [ISO/IEC 14882:2024 §9.2.9.6] Deduce placeholder return type before using call result type.
            const auto savedScopes = scopes_;
            const auto savedLocalConsts = localConstValues_;
            const auto savedBlockUsings = blockUsings_;
            const std::string savedStruct = activeStruct_;
            const auto savedNs = activeNamespaces_;
            const int savedLoop = loopDepth_;
            const int savedSwitch = switchDepth_;
            const auto savedLabels = functionLabels_;
            const bool savedConstEval = inConstEvalContext_;
            FunctionDecl* savedFuncDecl = activeFuncDecl_;
            Type* savedDeducedReturn = activeDeducedReturn_;
            loopDepth_ = 0;
            switchDepth_ = 0;
            const bool bodyOk = analyzeFunction(winningFreeCand.decl);
            scopes_ = savedScopes;
            localConstValues_ = savedLocalConsts;
            blockUsings_ = savedBlockUsings;
            activeStruct_ = savedStruct;
            activeNamespaces_ = savedNs;
            loopDepth_ = savedLoop;
            switchDepth_ = savedSwitch;
            functionLabels_ = savedLabels;
            inConstEvalContext_ = savedConstEval;
            activeFuncDecl_ = savedFuncDecl;
            activeDeducedReturn_ = savedDeducedReturn;
            if (!bodyOk) {
                return false;
            }
        }
        call->resolvedDecl = winningFreeCand.decl;
        call->resolvedCallee = winningFreeCand.resolvedKey.empty() ? lookupName : winningFreeCand.resolvedKey;
        call->richType = winningFreeCand.decl->returnRichType;
        call->inferredType = call->richType.toTypeKind();
        // [ISO/IEC 14882:2024 §7.2.1] Rvalue reference result is an xvalue, not an lvalue.
        call->isLValue = call->richType.isReference && !call->richType.isRvalueRef;
        return handleConstevalCall(call, winningFreeCand.decl);
    }

    return false;
}

bool Sema::lookupVar(const std::string& name, Type& outType) const
{
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        const auto found = it->find(name);
        if (found != it->end()) {
            outType = found->second;
            return true;
        }
    }
    const auto gIt = globals_.find(name);
    if (gIt != globals_.end()) {
        outType = gIt->second;
        return true;
    }
    if (!activeStruct_.empty() && name.find("::") == std::string::npos) {
        if (const auto sit = structs_.find(activeStruct_); sit != structs_.end() && sit->second != nullptr) {
            std::vector<std::string> baseNames;
            collectBaseClassNames(sit->second, structs_, baseNames);
            for (const std::string& baseName : baseNames) {
                if (const auto bit = globals_.find(baseName + "::" + name); bit != globals_.end()) {
                    outType = bit->second;
                    return true;
                }
            }
        }
    }
    if (const size_t sep = name.rfind("::"); sep != std::string::npos) {
        const std::string owner = name.substr(0, sep);
        const std::string leaf = name.substr(sep + 2);
        if (const auto sit = structs_.find(owner); sit != structs_.end() && sit->second != nullptr) {
            std::vector<std::string> baseNames;
            collectBaseClassNames(sit->second, structs_, baseNames);
            for (const std::string& baseName : baseNames) {
                if (const auto bit = globals_.find(baseName + "::" + leaf); bit != globals_.end()) {
                    outType = bit->second;
                    return true;
                }
            }
        }
    }
    for (size_t n = activeNamespaces_.size(); n > 0; --n) {
        std::string prefix;
        for (size_t i = 0; i < n; ++i) {
            prefix.append(activeNamespaces_[i]);
            prefix.append("::");
        }
        const auto nsIt = globals_.find(prefix + name);
        if (nsIt != globals_.end()) {
            outType = nsIt->second;
            return true;
        }
    }
    std::string sgKey;
    if (scopeGraph_.resolveValueOrConstantName(name, activeNamespaces_, blockUsings_, sgKey)) {
        const auto sgIt = globals_.find(sgKey);
        if (sgIt != globals_.end()) {
            outType = sgIt->second;
            return true;
        }
    }
    return false;
}

bool Sema::lookupConstant(const std::string& name, int64_t& outValue) const
{
    for (auto lcit = localConstValues_.rbegin(); lcit != localConstValues_.rend(); ++lcit) {
        if (const auto lit = lcit->find(name); lit != lcit->end()) {
            if (lit->second.toInt64(outValue)) {
                return true;
            }
        }
    }
    const auto it = constants_.find(name);
    if (it != constants_.end()) {
        outValue = it->second;
        return true;
    }
    if (!activeStruct_.empty()) {
        const auto sit = constants_.find(activeStruct_ + "::" + name);
        if (sit != constants_.end()) {
            outValue = sit->second;
            return true;
        }
        if (name.find("::") == std::string::npos) {
            if (const auto stIt = structs_.find(activeStruct_); stIt != structs_.end() && stIt->second != nullptr) {
                std::vector<std::string> baseNames;
                collectBaseClassNames(stIt->second, structs_, baseNames);
                for (const std::string& baseName : baseNames) {
                    if (const auto bit = constants_.find(baseName + "::" + name); bit != constants_.end()) {
                        outValue = bit->second;
                        return true;
                    }
                }
            }
        }
    }
    if (const size_t sep = name.rfind("::"); sep != std::string::npos) {
        const std::string owner = name.substr(0, sep);
        const std::string leaf = name.substr(sep + 2);
        if (const auto stIt = structs_.find(owner); stIt != structs_.end() && stIt->second != nullptr) {
            std::vector<std::string> baseNames;
            collectBaseClassNames(stIt->second, structs_, baseNames);
            for (const std::string& baseName : baseNames) {
                if (const auto bit = constants_.find(baseName + "::" + leaf); bit != constants_.end()) {
                    outValue = bit->second;
                    return true;
                }
            }
        }
    }
    for (size_t n = activeNamespaces_.size(); n > 0; --n) {
        std::string prefix;
        for (size_t i = 0; i < n; ++i) {
            prefix.append(activeNamespaces_[i]);
            prefix.append("::");
        }
        const auto nit = constants_.find(prefix + name);
        if (nit != constants_.end()) {
            outValue = nit->second;
            return true;
        }
    }
    std::string sgKey;
    if (scopeGraph_.resolveValueOrConstantName(name, activeNamespaces_, blockUsings_, sgKey)) {
        const auto sgIt = constants_.find(sgKey);
        if (sgIt != constants_.end()) {
            outValue = sgIt->second;
            return true;
        }
    }
    return false;
}

bool Sema::convertToBoolIfStruct(Expr*& expr)
{
    if (expr == nullptr || expr->richType.base != BaseTypeKind::Struct || expr->richType.isPointer()) {
        return true;
    }
    // [ISO/IEC 14882:2024 §7.3.15] Search contextual operator bool in the class and its bases.
    std::string opSym;
    const FunctionSignature* sig = nullptr;
    bool ambiguous = false;
    const bool isConstRec = expr->richType.isConst || expr->richType.isPointeeConst;
    std::vector<std::string> classQueue { expr->richType.structName };
    std::unordered_set<std::string> visitedClasses { expr->richType.structName };
    for (size_t qi = 0; qi < classQueue.size(); ++qi) {
        const std::string& curClass = classQueue[qi];
        const std::string cand = curClass + "::operator bool";
        if (overloads_.contains(cand)) {
            sig = resolveOverload(cand, { }, isConstRec, expr->location, ambiguous);
            if (ambiguous) {
                return false;
            }
            if (sig != nullptr) {
                opSym = cand;
                break;
            }
        }
        const auto sit = structs_.find(curClass);
        if (sit != structs_.end() && sit->second != nullptr) {
            const StructDecl* sd = sit->second;
            if (!sd->baseStructName.empty() && visitedClasses.insert(sd->baseStructName).second) {
                classQueue.push_back(sd->baseStructName);
            }
            for (const BaseClassSpec& bs : sd->bases) {
                if (!bs.baseName.empty() && visitedClasses.insert(bs.baseName).second) {
                    classQueue.push_back(bs.baseName);
                }
            }
        }
    }
    if (sig == nullptr) {
        return true;
    }
    auto memOwned = std::make_unique<MemberExpr>();
    memOwned->location = expr->location;
    memOwned->base = expr;
    memOwned->memberName = "operator bool";
    memOwned->isArrow = false;
    MemberExpr* mem = memOwned.get();
    tu_->synthesizedNodes.push_back(std::move(memOwned));

    auto callOwned = std::make_unique<CallExpr>();
    callOwned->location = expr->location;
    callOwned->callee = "operator bool";
    callOwned->calleeExpr = mem;
    callOwned->resolvedDecl = sig->decl;
    callOwned->resolvedCallee = opSym;
    callOwned->richType = Type::fromTypeKind(TypeKind::Bool);
    callOwned->inferredType = TypeKind::Bool;
    Expr* callPtr = callOwned.get();
    tu_->synthesizedNodes.push_back(std::move(callOwned));
    expr = callPtr;
    return true;
}

bool Sema::synthesizeLambdaClosure(LambdaExpr* lambda)
{
    if (!lambda->synthesizedStructName.empty()) {
        Type closureType { };
        closureType.base = BaseTypeKind::Struct;
        closureType.structName = lambda->synthesizedStructName;
        lambda->richType = closureType;
        lambda->inferredType = TypeKind::Int64;
        return true;
    }

    const std::string closureName = "__lambda_" + std::to_string(++lambdaCounter_);
    std::vector<std::string> captureOrder;
    std::unordered_map<std::string, bool> captureByRef;
    std::unordered_map<std::string, Expr*> captureInitExpr;

    for (const LambdaCapture& cap : lambda->captures) {
        if (captureByRef.emplace(cap.name, cap.byRef).second) {
            captureOrder.push_back(cap.name);
            if (cap.initExpr != nullptr) {
                captureInitExpr[cap.name] = cap.initExpr;
            }
        }
    }

    const bool hasExplicitThis = std::any_of(lambda->captures.begin(), lambda->captures.end(), [](const LambdaCapture& c) {
        return c.name == "this";
    });
    if (lambda->captureDefault != CaptureDefault::None || hasExplicitThis) {
        std::unordered_set<std::string> bound;
        for (const ParamDecl& p : lambda->params) {
            bound.insert(p.name);
        }
        std::vector<std::string> freeVars;
        std::unordered_set<std::string> seenFree;
        collectFreeVarsInStmt(lambda->body, bound, freeVars, seenFree);
        for (const std::string& name : freeVars) {
            if (captureByRef.contains(name)) {
                continue;
            }
            bool inLocalScope = false;
            size_t foundDepth = 0u;
            for (size_t depth = scopes_.size(); depth > 0u; --depth) {
                if (scopes_[depth - 1u].contains(name)) {
                    inLocalScope = true;
                    foundDepth = depth - 1u;
                    break;
                }
            }
            if (inLocalScope && !constants_.contains(name)) {
                bool isClassMemberOnly = false;
                if (foundDepth == 0u && scopes_.size() > 1u
                    && !activeStruct_.empty() && !activeStruct_.starts_with("__lambda_")) {
                    if (const auto sit = structs_.find(activeStruct_); sit != structs_.end() && sit->second != nullptr) {
                        for (const StructField& f : sit->second->fields) {
                            if (f.name == name) {
                                isClassMemberOnly = true;
                                break;
                            }
                        }
                    }
                }
                if (lambda->captureDefault == CaptureDefault::None && !isClassMemberOnly) {
                    continue;
                }
                // [ISO/IEC 14882:2024 §7.5.5.2] Member access in [=] or [this] aliases enclosing this.
                captureByRef[name] = isClassMemberOnly || (lambda->captureDefault == CaptureDefault::ByRef);
                captureOrder.push_back(name);
            }
        }
    }

    auto sdOwned = std::make_unique<StructDecl>();
    StructDecl* sd = sdOwned.get();
    sd->location = lambda->location;
    sd->name = closureName;
    sd->qualifiedName = closureName;
    sd->isTemplateInstantiation = true;

    lambda->resolvedCaptureNames.clear();
    lambda->resolvedCaptureByRef.clear();

    if ((lambda->captureDefault != CaptureDefault::None || hasExplicitThis) && !activeStruct_.empty()) {
        if (!activeStruct_.starts_with("__lambda_")) {
            Type thisT { };
            if (lookupVar("this", thisT) && thisT.isPointer()) {
                StructField thisFld;
                thisFld.name = "__enclosing_this";
                thisFld.type = thisT;
                thisFld.ownerStruct = closureName;
                sd->fields.push_back(std::move(thisFld));
                lambda->resolvedCaptureNames.push_back("this");
                lambda->resolvedCaptureByRef.push_back(false);
            }
        } else {
            // [ISO/IEC 14882:2024 §7.5.5.2] Propagate enclosing class this pointer through nested lambdas.
            Type encThisT { };
            if (lookupVar("__enclosing_this", encThisT) && encThisT.isPointer()) {
                StructField thisFld;
                thisFld.name = "__enclosing_this";
                thisFld.type = encThisT;
                thisFld.ownerStruct = closureName;
                sd->fields.push_back(std::move(thisFld));
                lambda->resolvedCaptureNames.push_back("__enclosing_this");
                lambda->resolvedCaptureByRef.push_back(false);
            }
        }
    }

    for (const std::string& capName : captureOrder) {
        if (capName == "this") {
            continue;
        }
        Type srcT { };
        bool foundInLocal = false;
        if (const auto iit = captureInitExpr.find(capName); iit != captureInitExpr.end() && iit->second != nullptr) {
            if (!analyzeExpr(iit->second)) {
                return false;
            }
            srcT = iit->second->richType;
            foundInLocal = true;
        } else {
            for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
                const auto f = it->find(capName);
                if (f != it->end()) {
                    srcT = f->second;
                    foundInLocal = true;
                    break;
                }
            }
        }
        if (!foundInLocal) {
            diagnostics_.emitError(DiagnosticId::UndeclaredIdentifier, lambda->location, capName);
            return false;
        }
        const bool byRef = captureByRef[capName];
        StructField sf;
        sf.name = capName;
        sf.type = srcT;
        if (byRef) {
            sf.type.isReference = true;
            sf.type.isConst = false;
        } else {
            sf.type.isReference = false;
            sf.type.isConst = !lambda->isMutable;
        }
        sd->fields.push_back(std::move(sf));
        lambda->resolvedCaptureNames.push_back(capName);
        lambda->resolvedCaptureByRef.push_back(byRef);
    }

    for (ParamDecl& p : lambda->params) {
        p.richType = resolveType(p.richType, activeNamespaces_);
        // [ISO/IEC 14882:2024 §9.3.4.6] Adjust non-reference array parameter T[N] (including va_list) to pointer T*.
        if (!p.richType.isReference && p.richType.isArray()) {
            p.richType.arrayLength = 0;
            p.richType.arrayLengthParam.clear();
            p.richType.arrayLengthExpr = nullptr;
            ++p.richType.pointerDepth;
            p.richType.canonicalType = QualType { };
        }
        p.type = p.richType.toTypeKind();
    }

    Type retT { };
    if (lambda->hasExplicitReturnType) {
        lambda->returnType = resolveType(lambda->returnType, activeNamespaces_);
        retT = lambda->returnType;
    } else {
        retT.base = BaseTypeKind::Auto;
    }

    auto fnOwned = std::make_unique<FunctionDecl>();
    FunctionDecl* opCall = fnOwned.get();
    opCall->location = lambda->location;
    opCall->name = "operator()";
    opCall->qualifiedName = closureName + "::operator()";
    opCall->returnRichType = retT;
    opCall->returnType = retT.toTypeKind();
    opCall->params = lambda->params;
    opCall->body = lambda->body;
    opCall->isMemberMethod = true;
    opCall->isConstMethod = !lambda->isMutable;
    opCall->isConstexpr = lambda->isConstexpr || lambda->isConsteval;
    opCall->isConsteval = lambda->isConsteval;
    opCall->ownerStruct = closureName;
    opCall->scopeNamespaces = activeNamespaces_;
    if (!activeStruct_.empty() && !activeStruct_.starts_with("__lambda_")
        && std::find(opCall->scopeNamespaces.begin(), opCall->scopeNamespaces.end(), activeStruct_)
            == opCall->scopeNamespaces.end()) {
        opCall->scopeNamespaces.push_back(activeStruct_);
    }

    std::vector<Type> paramTypes;
    paramTypes.reserve(opCall->params.size());
    for (const ParamDecl& p : opCall->params) {
        paramTypes.push_back(p.richType);
    }

    const bool isGenericLambda = !lambda->templateParams.empty()
        || std::any_of(opCall->params.begin(), opCall->params.end(), [](const ParamDecl& p) {
               return p.richType.base == BaseTypeKind::Auto;
           });
    if (isGenericLambda) {
        // [ISO/IEC 14882:2024 §7.5.5.1] Generic and templated lambdas synthesize a member operator() template.
        auto tmplOwned = std::make_unique<TemplateDecl>();
        TemplateDecl* tmpl = tmplOwned.get();
        tmpl->location = lambda->location;
        tmpl->name = "operator()";
        tmpl->qualifiedName = closureName + "::operator()";
        tmpl->scopeNamespaces = opCall->scopeNamespaces;
        tmpl->params = lambda->templateParams;
        // [ISO/IEC 14882:2024 §7.5.5.1] Propagate generic lambda template, placeholder, and trailing constraints.
        Expr* extraConstraint = nullptr;
        auto appendConstraint = [&](Expr* rhs) {
            if (rhs == nullptr) {
                return;
            }
            if (extraConstraint == nullptr) {
                extraConstraint = rhs;
            } else {
                auto comb = std::make_unique<BinaryExpr>();
                comb->location = rhs->location;
                comb->op = BinaryOp::LogicalAnd;
                comb->lhs = extraConstraint;
                comb->rhs = rhs;
                extraConstraint = comb.get();
                tu_->synthesizedNodes.push_back(std::move(comb));
            }
        };
        appendConstraint(lambda->templateRequiresClause);
        uint32_t autoIdx = 0u;
        for (ParamDecl& p : opCall->params) {
            if (p.richType.base == BaseTypeKind::Auto) {
                TemplateParam tp;
                tp.name = "__lam_auto_" + std::to_string(autoIdx++);
                tp.isTypeParam = true;
                tp.isParameterPack = p.isPackExpansion;
                tmpl->params.push_back(tp);
                if (p.placeholderConstraint != nullptr) {
                    if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(p.placeholderConstraint)) {
                        auto qcopy = std::make_unique<QualifiedRefExpr>(*qref);
                        Type argT { };
                        argT.base = BaseTypeKind::TemplateParam;
                        argT.structName = tp.name;
                        qcopy->templateArgs.insert(qcopy->templateArgs.begin(), std::move(argT));
                        Expr* qcopyRaw = qcopy.get();
                        tu_->synthesizedNodes.push_back(std::move(qcopy));
                        appendConstraint(qcopyRaw);
                    } else {
                        appendConstraint(p.placeholderConstraint);
                    }
                }
                p.richType.base = BaseTypeKind::TemplateParam;
                p.richType.structName = tp.name;
                p.richType.canonicalType = QualType { };
                p.type = p.richType.toTypeKind();
            }
        }
        // [ISO/IEC 14882:2024 §7.5.5.1] Attach trailing requires-clause to generic lambda template when independent of outer local variables.
        if (lambda->trailingRequiresClause != nullptr) {
            std::function<bool(const Expr*)> referencesOuterLocal;
            referencesOuterLocal = [&](const Expr* e) -> bool {
                if (e == nullptr) {
                    return false;
                }
                if (const auto* dr = dynamic_cast<const DeclRefExpr*>(e)) {
                    for (const ParamDecl& p : opCall->params) {
                        if (p.name == dr->name) {
                            return false;
                        }
                    }
                    for (const TemplateParam& tp : tmpl->params) {
                        if (tp.name == dr->name) {
                            return false;
                        }
                    }
                    for (size_t d = scopes_.size(); d > 0u; --d) {
                        if (scopes_[d - 1u].contains(dr->name)) {
                            return true;
                        }
                    }
                    return false;
                }
                if (const auto* bin = dynamic_cast<const BinaryExpr*>(e)) {
                    return referencesOuterLocal(bin->lhs) || referencesOuterLocal(bin->rhs);
                }
                if (const auto* un = dynamic_cast<const UnaryExpr*>(e)) {
                    return referencesOuterLocal(un->operand);
                }
                if (const auto* ce = dynamic_cast<const CallExpr*>(e)) {
                    if (!ce->callee.empty()) {
                        bool isLamParam = false;
                        for (const ParamDecl& p : opCall->params) {
                            if (p.name == ce->callee) {
                                isLamParam = true;
                                break;
                            }
                        }
                        if (!isLamParam) {
                            for (size_t d = scopes_.size(); d > 0u; --d) {
                                if (scopes_[d - 1u].contains(ce->callee)) {
                                    return true;
                                }
                            }
                        }
                    }
                    if (referencesOuterLocal(ce->calleeExpr)) {
                        return true;
                    }
                    for (const Expr* a : ce->args) {
                        if (referencesOuterLocal(a)) {
                            return true;
                        }
                    }
                    return false;
                }
                if (const auto* me = dynamic_cast<const MemberExpr*>(e)) {
                    return referencesOuterLocal(me->base);
                }
                return false;
            };
            if (!referencesOuterLocal(lambda->trailingRequiresClause)) {
                appendConstraint(lambda->trailingRequiresClause);
            }
        }
        if (extraConstraint != nullptr) {
            tmpl->requiresClause = extraConstraint;
            opCall->requiresClause = extraConstraint;
        }
        tmpl->templatedFunction = opCall;
        structs_[closureName] = sd;
        if (!layoutStruct(sd)) {
            return false;
        }
        tu_->structs.push_back(sd);
        tu_->templates.push_back(tmpl);
        templates_.push_back(tmpl);
        tu_->synthesizedNodes.push_back(std::move(sdOwned));
        tu_->synthesizedNodes.push_back(std::move(fnOwned));
        tu_->synthesizedNodes.push_back(std::move(tmplOwned));
        lambda->synthesizedStructName = closureName;
        Type closureType { };
        closureType.base = BaseTypeKind::Struct;
        closureType.structName = closureName;
        lambda->richType = closureType;
        lambda->inferredType = TypeKind::Int64;
        return true;
    }

    structs_[closureName] = sd;
    if (!layoutStruct(sd)) {
        return false;
    }
    sd->methods.push_back(opCall);
    tu_->structs.push_back(sd);
    tu_->synthesizedNodes.push_back(std::move(sdOwned));
    tu_->synthesizedNodes.push_back(std::move(fnOwned));

    FunctionSignature sig {
        opCall->returnRichType,
        paramTypes,
        LinkageKind::CPlusPlus,
        true,
        opCall->isConstexpr,
        true,
        closureName,
        opCall,
        opCall->isConstMethod
    };
    overloads_[opCall->qualifiedName].push_back(sig);
    functions_[opCall->qualifiedName] = sig;
    if (opCall->isConstMethod) {
        functions_[opCall->qualifiedName + "#const"] = sig;
    }

    const auto savedScopes = scopes_;
    const auto savedLocalConsts = localConstValues_;
    const auto savedBlockUsings = blockUsings_;
    const std::string savedStruct = activeStruct_;
    const auto savedNs = activeNamespaces_;
    const int savedLoop = loopDepth_;
    const int savedSwitch = switchDepth_;
    const auto savedLabels = functionLabels_;
    const bool savedConstEval = inConstEvalContext_;
    FunctionDecl* savedFuncDecl = activeFuncDecl_;

    loopDepth_ = 0;
    switchDepth_ = 0;
    const bool bodyOk = analyzeFunction(opCall);

    scopes_ = savedScopes;
    localConstValues_ = savedLocalConsts;
    blockUsings_ = savedBlockUsings;
    activeStruct_ = savedStruct;
    activeNamespaces_ = savedNs;
    loopDepth_ = savedLoop;
    switchDepth_ = savedSwitch;
    functionLabels_ = savedLabels;
    inConstEvalContext_ = savedConstEval;
    activeFuncDecl_ = savedFuncDecl;

    if (!bodyOk) {
        return false;
    }

    lambda->returnType = opCall->returnRichType;
    lambda->synthesizedStructName = closureName;
    for (FunctionSignature& cand : overloads_[opCall->qualifiedName]) {
        if (cand.decl == opCall) {
            cand.returnType = opCall->returnRichType;
        }
    }
    functions_[opCall->qualifiedName].returnType = opCall->returnRichType;
    if (opCall->isConstMethod) {
        functions_[opCall->qualifiedName + "#const"].returnType = opCall->returnRichType;
    }

    Type closureType { };
    closureType.base = BaseTypeKind::Struct;
    closureType.structName = closureName;
    lambda->richType = closureType;
    lambda->inferredType = TypeKind::Int64;
    return true;
}

bool Sema::varDeclHasNonVacuousInit(const VarDeclStmt* vd) const
{
    // [ISO/IEC 14882:2024 §8.8] Check whether automatic variable initialization is non-vacuous.
    if (vd == nullptr || vd->isStatic || vd->isThreadLocal) {
        return false;
    }
    if (vd->initializer != nullptr || vd->hasBraceInit || !vd->initValues.empty()
        || vd->richType.isReference) {
        return true;
    }
    if (vd->richType.base == BaseTypeKind::Struct && !vd->richType.isPointer()) {
        const auto sit = structs_.find(vd->richType.structName);
        if (sit != structs_.end() && sit->second != nullptr) {
            const StructDecl* sd = sit->second;
            if (sd->hasDestructor || (vd->resolvedDecl != nullptr && !vd->resolvedDecl->isDefaulted)) {
                return true;
            }
            for (const StructField& field : sd->fields) {
                if (field.defaultInit != nullptr) {
                    return true;
                }
            }
        }
    }
    return false;
}

bool Sema::checkGotoInitBypass(const CompoundStmt* body)
{
    if (body == nullptr) {
        return true;
    }
    struct ScopeStep {
        const void* scopeId;
        size_t nonVacuousCount;
    };
    struct GotoRecord {
        const GotoStmt* stmt;
        std::vector<ScopeStep> path;
    };

    std::vector<ScopeStep> stack;
    stack.push_back(ScopeStep { body, 0u });
    std::unordered_map<std::string, std::vector<ScopeStep>> labelPaths;
    std::vector<GotoRecord> gotos;

    auto stmtIsNonVacuousDecl = [&](const Stmt* s) -> bool {
        if (const auto* vd = dynamic_cast<const VarDeclStmt*>(s)) {
            return varDeclHasNonVacuousInit(vd);
        }
        return dynamic_cast<const StructuredBindingStmt*>(s) != nullptr;
    };

    auto walk = [&](auto& self, const Stmt* s) -> void {
        if (s == nullptr) {
            return;
        }
        if (const auto* ls = dynamic_cast<const LabelStmt*>(s)) {
            labelPaths[ls->labelName] = stack;
            self(self, ls->stmt);
            return;
        }
        if (const auto* gs = dynamic_cast<const GotoStmt*>(s)) {
            gotos.push_back(GotoRecord { gs, stack });
            return;
        }
        if (stmtIsNonVacuousDecl(s)) {
            ++stack.back().nonVacuousCount;
            return;
        }
        if (const auto* blk = dynamic_cast<const CompoundStmt*>(s)) {
            stack.push_back(ScopeStep { blk, 0u });
            for (const Stmt* child : blk->statements) {
                self(self, child);
            }
            stack.pop_back();
            return;
        }
        if (const auto* ifs = dynamic_cast<const IfStmt*>(s)) {
            stack.push_back(ScopeStep { ifs, 0u });
            if (ifs->init != nullptr) {
                self(self, ifs->init);
            }
            if (ifs->isConstexpr && ifs->condition != nullptr && ifs->condition->hasConstValue) {
                const Stmt* active = (ifs->condition->constValue != 0) ? ifs->thenBranch : ifs->elseBranch;
                if (active != nullptr) {
                    if (dynamic_cast<const CompoundStmt*>(active) != nullptr) {
                        self(self, active);
                    } else {
                        stack.push_back(ScopeStep { active, 0u });
                        self(self, active);
                        stack.pop_back();
                    }
                }
            } else {
                if (ifs->thenBranch != nullptr) {
                    if (dynamic_cast<const CompoundStmt*>(ifs->thenBranch) != nullptr) {
                        self(self, ifs->thenBranch);
                    } else {
                        stack.push_back(ScopeStep { ifs->thenBranch, 0u });
                        self(self, ifs->thenBranch);
                        stack.pop_back();
                    }
                }
                if (ifs->elseBranch != nullptr) {
                    if (dynamic_cast<const CompoundStmt*>(ifs->elseBranch) != nullptr) {
                        self(self, ifs->elseBranch);
                    } else {
                        stack.push_back(ScopeStep { ifs->elseBranch, 0u });
                        self(self, ifs->elseBranch);
                        stack.pop_back();
                    }
                }
            }
            stack.pop_back();
            return;
        }
        if (const auto* ic = dynamic_cast<const IfConstevalStmt*>(s)) {
            self(self, ic->constevalBranch);
            self(self, ic->runtimeBranch);
            return;
        }
        if (const auto* ws = dynamic_cast<const WhileStmt*>(s)) {
            stack.push_back(ScopeStep { ws, 0u });
            self(self, ws->body);
            stack.pop_back();
            return;
        }
        if (const auto* dw = dynamic_cast<const DoWhileStmt*>(s)) {
            stack.push_back(ScopeStep { dw, 0u });
            self(self, dw->body);
            stack.pop_back();
            return;
        }
        if (const auto* fs = dynamic_cast<const ForStmt*>(s)) {
            stack.push_back(ScopeStep { fs, 0u });
            if (fs->init != nullptr) {
                self(self, fs->init);
            }
            self(self, fs->body);
            stack.pop_back();
            return;
        }
        if (const auto* rf = dynamic_cast<const RangeForStmt*>(s)) {
            stack.push_back(ScopeStep { rf, 0u });
            if (rf->init != nullptr) {
                self(self, rf->init);
            }
            // [ISO/IEC 14882:2024 §8.6.5] Range-for always initializes its hidden range and loop variable.
            ++stack.back().nonVacuousCount;
            self(self, rf->body);
            stack.pop_back();
            return;
        }
        if (const auto* sw = dynamic_cast<const SwitchStmt*>(s)) {
            stack.push_back(ScopeStep { sw, 0u });
            if (sw->init != nullptr) {
                self(self, sw->init);
            }
            stack.push_back(ScopeStep { &sw->cases, 0u });
            for (const Stmt* ls : sw->leadingStmts) {
                self(self, ls);
            }
            for (const SwitchCase& sc : sw->cases) {
                for (const Stmt* child : sc.body) {
                    self(self, child);
                }
            }
            stack.pop_back();
            stack.pop_back();
            return;
        }
        if (const auto* ts = dynamic_cast<const TryStmt*>(s)) {
            // [ISO/IEC 14882:2024 §14.1] Goto cannot enter a try block or catch handler.
            stack.push_back(ScopeStep { ts->tryBody, 1u });
            self(self, ts->tryBody);
            stack.pop_back();
            for (const CatchClause& cc : ts->catches) {
                stack.push_back(ScopeStep { &cc, 1u });
                self(self, cc.body);
                stack.pop_back();
            }
            return;
        }
    };

    for (const Stmt* stmt : body->statements) {
        walk(walk, stmt);
    }

    for (const GotoRecord& g : gotos) {
        const auto it = labelPaths.find(g.stmt->targetLabel);
        if (it == labelPaths.end()) {
            continue;
        }
        const auto& lPath = it->second;
        size_t lca = 0u;
        while (lca < g.path.size() && lca < lPath.size() && g.path[lca].scopeId == lPath[lca].scopeId) {
            ++lca;
        }
        if (lca > 0u && lPath[lca - 1u].nonVacuousCount > g.path[lca - 1u].nonVacuousCount) {
            diagnostics_.emitError(DiagnosticId::VerifierFailure, g.stmt->location, "goto bypasses variable initialization");
            return false;
        }
        for (size_t k = lca; k < lPath.size(); ++k) {
            if (lPath[k].nonVacuousCount > 0u) {
                diagnostics_.emitError(DiagnosticId::VerifierFailure, g.stmt->location, "goto bypasses variable initialization");
                return false;
            }
        }
    }
    return true;
}

void Sema::resolveOverloadedFunctionAddress(Expr* expr, const Type& targetType)
{
    if (expr == nullptr || tu_ == nullptr || tu_->typeSystem == nullptr) {
        return;
    }
    const auto& ts = *tu_->typeSystem;
    QualType fnQt { };
    if (targetType.canonicalType.isValid()) {
        const auto& tNode = ts.nodeOf(targetType.canonicalType.id);
        if (tNode.kind == TypeNodeKind::Function) {
            fnQt = targetType.canonicalType;
        } else if (tNode.kind == TypeNodeKind::Pointer && tNode.pointee.isValid()
            && ts.kindOf(tNode.pointee) == TypeNodeKind::Function) {
            fnQt = tNode.pointee;
        } else if (tNode.kind == TypeNodeKind::MemberPointer && tNode.memberType.isValid()
            && ts.kindOf(tNode.memberType) == TypeNodeKind::Function) {
            fnQt = tNode.memberType;
        }
    }
    if (!fnQt.isValid()) {
        return;
    }
    const auto& fnNode = ts.nodeOf(fnQt.id);

    Expr* inner = expr;
    if (auto* un = dynamic_cast<UnaryExpr*>(expr); un != nullptr && un->op == UnaryOp::AddressOf) {
        inner = un->operand;
    }

    auto matchCandidates = [&](const std::vector<FunctionSignature>& cands) -> FunctionDecl* {
        FunctionDecl* matched = nullptr;
        for (const FunctionSignature& sig : cands) {
            if (sig.decl == nullptr || sig.paramTypes.size() != fnNode.paramTypes.size()) {
                continue;
            }
            bool allMatch = true;
            for (size_t i = 0; i < fnNode.paramTypes.size(); ++i) {
                const Type tgtP = ts.toLegacyType(fnNode.paramTypes[i]);
                const Type& candP = sig.paramTypes[i];
                if (candP.base != tgtP.base || candP.pointerDepth != tgtP.pointerDepth
                    || candP.isReference != tgtP.isReference || candP.structName != tgtP.structName) {
                    allMatch = false;
                    break;
                }
            }
            if (allMatch) {
                matched = sig.decl;
                break;
            }
        }
        return matched;
    };

    if (auto* ref = dynamic_cast<DeclRefExpr*>(inner)) {
        if (ref->resolvedFuncDecl != nullptr) {
            return;
        }
        if (const auto ovIt = overloads_.find(ref->name); ovIt != overloads_.end()) {
            if (FunctionDecl* d = matchCandidates(ovIt->second); d != nullptr) {
                ref->resolvedFuncDecl = d;
                return;
            }
        }
        for (size_t n = activeNamespaces_.size(); n > 0; --n) {
            std::string prefix;
            if (activeNamespaces_[n - 1].find("::") != std::string::npos) {
                prefix = activeNamespaces_[n - 1];
            } else {
                for (size_t i = 0; i < n; ++i) {
                    if (i > 0) {
                        prefix.append("::");
                    }
                    prefix.append(activeNamespaces_[i]);
                }
            }
            if (const auto ovIt = overloads_.find(prefix + "::" + ref->name); ovIt != overloads_.end()) {
                if (FunctionDecl* d = matchCandidates(ovIt->second); d != nullptr) {
                    ref->resolvedFuncDecl = d;
                    return;
                }
            }
        }
    } else if (auto* qref = dynamic_cast<QualifiedRefExpr*>(inner)) {
        if (qref->resolvedFuncDecl != nullptr) {
            return;
        }
        const std::string& key = qref->resolvedQualifiedName.empty() ? qref->name : qref->resolvedQualifiedName;
        if (const auto ovIt = overloads_.find(key); ovIt != overloads_.end()) {
            if (FunctionDecl* d = matchCandidates(ovIt->second); d != nullptr) {
                qref->resolvedFuncDecl = d;
            }
        }
    }
}

} // namespace compiler
