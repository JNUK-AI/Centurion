/**
 * @file SemaCoreBinaryExpr2.cpp
 * @brief Binary operator semantic analysis helpers for expression analysis (part 2 of 2).
 */
#include "SemaCoreInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreBinaryExpr2LocalTag { };

template <> struct SemaAccess<SemaCoreBinaryExpr2LocalTag> {
    static bool isPlainStructValue(const compiler::parse::Type& t)
    {
        return (t.base == compiler::parse::BaseTypeKind::Struct) && !t.isPointer() && !t.isArray();
    }

    static bool coerceAssignRhs(
        Sema& self, compiler::parse::BinaryExpr* binary, const compiler::parse::Type& assignTarget)
    {
        if (binary->op != compiler::parse::BinaryOp::Assign) {
            return true;
        }
        auto* il = dynamic_cast<compiler::parse::InitListExpr*>(binary->rhs);
        if ((il != nullptr) && il->typeName.empty()) {
            il->richType     = assignTarget;
            il->inferredType = assignTarget.toTypeKind();
            if (isPlainStructValue(assignTarget) && !self.coerceAggregateElem(binary->rhs, assignTarget)) {
                return false;
            }
        }
        if (isPlainStructValue(assignTarget)
            && (!isPlainStructValue(binary->rhs->richType)
                || (binary->rhs->richType.structName != assignTarget.structName))) {
            return self.coerceAggregateElem(binary->rhs, assignTarget);
        }
        if (!isPlainStructValue(assignTarget) && !assignTarget.isArray() && isPlainStructValue(binary->rhs->richType)) {
            return coerceStructToScalarAssign(self, binary, assignTarget);
        }
        return true;
    }

    static bool coerceStructToScalarAssign(
        Sema& self, compiler::parse::BinaryExpr* binary, const compiler::parse::Type& assignTarget)
    {
        compiler::parse::Type scalarTarget = assignTarget;
        scalarTarget.isReference           = false;
        scalarTarget.isRvalueRef           = false;
        scalarTarget.isConst               = false;
        scalarTarget.canonicalType         = compiler::parse::QualType {};
        if (self.buildICS(binary->rhs, binary->rhs->richType, scalarTarget, true, false, false).isValid()) {
            return self.materializeOperandConversion(binary->rhs, scalarTarget, false);
        }
        return true;
    }

    static bool analyzeAssignBinary(Sema& self, compiler::parse::BinaryExpr* binary)
    {
        if (!detail::checkAssignLhsValid(self, binary)) {
            return false;
        }
        if (binary->op == compiler::parse::BinaryOp::Assign) {
            self.resolveOverloadedFunctionAddress(binary->rhs, binary->lhs->richType);
        }
        compiler::parse::Type assignTarget = binary->lhs->richType;
        assignTarget.isReference           = false;
        assignTarget.isRvalueRef           = false;
        assignTarget.isConst               = false;
        assignTarget.canonicalType         = compiler::parse::QualType {};
        bool ovHandled                     = false;
        const bool ovOk                    = detail::tryAssignStructOverload(self, binary, ovHandled);
        if (ovHandled) {
            return ovOk;
        }
        if (!coerceAssignRhs(self, binary, assignTarget)) {
            return false;
        }
        return validateBuiltinAssign(self, binary);
    }

    static bool validateBuiltinAssign(Sema& self, compiler::parse::BinaryExpr* binary)
    {
        // @satisfies REQ-CPP23-7-02-L17
        // [expr.ass] A built-in assignment needs a modifiable lvalue.
        if (self.inUnevaluatedContext_ && binary->lhs->richType.isConst) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, binary->location, "const assignment");
            return false;
        }
        if (binary->op >= compiler::parse::BinaryOp::CompoundAdd) {
            if (isPlainStructValue(binary->lhs->richType)) {
                convertLhsViaScalarRefOperator(self, binary->lhs);
                if (isPlainStructValue(binary->lhs->richType)) {
                    self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, binary->location,
                        "compound assignment on class type");
                    return false;
                }
            }
            if (isPlainStructValue(binary->rhs->richType)) {
                convertOperandViaOperator(self, binary->rhs);
                if (isPlainStructValue(binary->rhs->richType)) {
                    self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, binary->location,
                        "compound assignment with class operand");
                    return false;
                }
            }
        }
        const bool isArrayToPtr = (binary->op == compiler::parse::BinaryOp::Assign) && binary->lhs->richType.isPointer()
            && binary->rhs->richType.isArray();
        if (!isScalarOrPointer(binary->rhs->richType)
            && (binary->rhs->richType.base != compiler::parse::BaseTypeKind::Struct)
            && (binary->rhs->richType.base != compiler::parse::BaseTypeKind::MemberPointer) && !isArrayToPtr) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, binary->location, "assignment rhs");
            return false;
        }
        if ((binary->op >= compiler::parse::BinaryOp::CompoundMod)
            && (binary->op <= compiler::parse::BinaryOp::CompoundShr)
            && (binary->lhs->richType.isFloatingPoint() || binary->rhs->richType.isFloatingPoint())) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, binary->location,
                "bitwise/mod compound assignment on float");
            return false;
        }
        // [expr.ass] Assignment yields an lvalue that refers to the left operand.
        binary->isLValue     = true;
        binary->richType     = binary->lhs->richType;
        binary->inferredType = binary->richType.toTypeKind();
        return true;
    }

    static void convertLhsViaScalarRefOperator(Sema& self, compiler::parse::Expr*& side)
    {
        if ((side == nullptr) || !isPlainStructValue(side->richType)) {
            return;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(side->richType.structName);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return;
        }
        compiler::parse::FunctionDecl* matched = findUniqueScalarLValRefConvMethod(self, sit->second, side->richType);
        if (matched == nullptr) {
            return;
        }
        auto memOwned                       = std::make_unique<compiler::parse::MemberExpr>();
        memOwned->location                  = side->location;
        memOwned->base                      = side;
        memOwned->memberName                = matched->name;
        memOwned->isArrow                   = false;
        compiler::parse::MemberExpr* memRaw = memOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(memOwned));

        auto convCall            = std::make_unique<compiler::parse::CallExpr>();
        convCall->location       = side->location;
        convCall->callee         = matched->name;
        convCall->calleeExpr     = memRaw;
        convCall->resolvedDecl   = matched;
        convCall->resolvedCallee = matched->qualifiedName;
        convCall->richType       = matched->returnRichType;
        convCall->inferredType   = matched->returnRichType.toTypeKind();
        convCall->isLValue       = true;
        side                     = convCall.get();
        self.tu_->synthesizedNodes.push_back(std::move(convCall));
    }

    static compiler::parse::FunctionDecl* findUniqueScalarLValRefConvMethod(
        Sema& self, const compiler::parse::StructDecl* sd, const compiler::parse::Type& sideType)
    {
        const bool isConstSide                 = sideType.isConst || sideType.isPointeeConst;
        compiler::parse::FunctionDecl* matched = nullptr;
        for (compiler::parse::FunctionDecl* m : sd->methods) {
            if ((m == nullptr) || (m->name.rfind("operator ", 0) != 0) || !m->params.empty()
                || (isConstSide && !m->isConstMethod) || self.isExplicitConstructorOrOp(m)) {
                continue;
            }
            const compiler::parse::Type& rt = m->returnRichType;
            compiler::parse::Type valRt     = rt;
            valRt.isReference               = false;
            valRt.isRvalueRef               = false;
            const bool isMutScalarRef       = rt.isReference && !rt.isRvalueRef && !rt.isPointeeConst
                && (valRt.isArithmetic() || valRt.isPointer());
            if (isMutScalarRef) {
                if (matched != nullptr) {
                    return nullptr;
                }
                matched = m;
            }
        }
        return matched;
    }

    static void convertOperandViaOperator(Sema& self, compiler::parse::Expr*& side)
    {
        if ((side == nullptr) || (side->richType.base != compiler::parse::BaseTypeKind::Struct)
            || side->richType.isPointer()) {
            return;
        }
        const decltype((self.structs_).end()) sit = self.structs_.find(side->richType.structName);
        if ((sit == self.structs_.end()) || (sit->second == nullptr)) {
            return;
        }
        compiler::parse::FunctionDecl* matched = findUniqueScalarConvMethod(self, sit->second, side->richType);
        if (matched == nullptr) {
            return;
        }
        auto memOwned                       = std::make_unique<compiler::parse::MemberExpr>();
        memOwned->location                  = side->location;
        memOwned->base                      = side;
        memOwned->memberName                = matched->name;
        memOwned->isArrow                   = false;
        compiler::parse::MemberExpr* memRaw = memOwned.get();
        self.tu_->synthesizedNodes.push_back(std::move(memOwned));

        auto convCall            = std::make_unique<compiler::parse::CallExpr>();
        convCall->location       = side->location;
        convCall->callee         = matched->name;
        convCall->calleeExpr     = memRaw;
        convCall->resolvedDecl   = matched;
        convCall->resolvedCallee = matched->qualifiedName;
        convCall->richType       = matched->returnRichType;
        convCall->inferredType   = matched->returnRichType.toTypeKind();
        side                     = convCall.get();
        self.tu_->synthesizedNodes.push_back(std::move(convCall));
    }

    static compiler::parse::FunctionDecl* findUniqueScalarConvMethod(
        Sema& self, const compiler::parse::StructDecl* sd, const compiler::parse::Type& sideType)
    {
        const bool isConstSide                 = sideType.isConst || sideType.isPointeeConst;
        compiler::parse::FunctionDecl* matched = nullptr;
        for (compiler::parse::FunctionDecl* m : sd->methods) {
            if ((m == nullptr) || (m->name.rfind("operator ", 0) != 0) || !m->params.empty()
                || (isConstSide && !m->isConstMethod) || self.isExplicitConstructorOrOp(m)) {
                continue;
            }
            if (m->returnRichType.isArithmetic() || m->returnRichType.isPointer()) {
                if (matched != nullptr) {
                    return nullptr;
                }
                matched = m;
            }
        }
        return matched;
    }

    static compiler::parse::Type promoteBitfieldOperand(const compiler::parse::Expr* e)
    {
        const auto* bfMem = dynamic_cast<const compiler::parse::MemberExpr*>(e);
        if ((bfMem != nullptr) && bfMem->isBitfield && (bfMem->bitWidth < 32u) && bfMem->richType.isIntegral()
            && (bfMem->richType.base != compiler::parse::BaseTypeKind::Enum)) {
            return compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32);
        }
        return e->richType;
    }

    static void setBinarySubResultType(compiler::parse::BinaryExpr* binary)
    {
        if ((binary->lhs->richType.isPointer() || binary->lhs->richType.isArray())
            && (binary->rhs->richType.isPointer() || binary->rhs->richType.isArray())) {
            binary->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int64);
            binary->inferredType = compiler::parse::TypeKind::Int64;
            return;
        }
        binary->richType     = promoteScalarTypes(binary->lhs->richType, binary->rhs->richType);
        binary->inferredType = binary->richType.toTypeKind();
    }

    static void setBinaryShiftResultType(compiler::parse::BinaryExpr* binary)
    {
        compiler::parse::Type lhsVal = binary->lhs->richType;
        lhsVal.isReference           = false;
        lhsVal.isRvalueRef           = false;
        binary->richType             = (lhsVal.scalarSizeBytes() < 4)
                        ? compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32)
                        : lhsVal;
        binary->inferredType         = binary->richType.toTypeKind();
    }

    static bool isBoolResultBinaryOp(compiler::parse::BinaryOp op)
    {
        return (op == compiler::parse::BinaryOp::Eq) || (op == compiler::parse::BinaryOp::Ne)
            || (op == compiler::parse::BinaryOp::Lt) || (op == compiler::parse::BinaryOp::Le)
            || (op == compiler::parse::BinaryOp::Gt) || (op == compiler::parse::BinaryOp::Ge)
            || (op == compiler::parse::BinaryOp::LogicalAnd) || (op == compiler::parse::BinaryOp::LogicalOr);
    }

    static void assignBuiltinBinaryResultType(compiler::parse::BinaryExpr* binary)
    {
        if (isBoolResultBinaryOp(binary->op)) {
            binary->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
            binary->inferredType = compiler::parse::TypeKind::Bool;
            return;
        }
        if (binary->op == compiler::parse::BinaryOp::Spaceship) {
            binary->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32);
            binary->inferredType = compiler::parse::TypeKind::Int32;
            return;
        }
        if ((binary->op == compiler::parse::BinaryOp::Shl) || (binary->op == compiler::parse::BinaryOp::Shr)) {
            setBinaryShiftResultType(binary);
            return;
        }
        if (binary->op == compiler::parse::BinaryOp::Sub) {
            setBinarySubResultType(binary);
            return;
        }
        binary->richType = promoteScalarTypes(promoteBitfieldOperand(binary->lhs), promoteBitfieldOperand(binary->rhs));
        binary->inferredType = binary->richType.toTypeKind();
    }

    static bool isInvalidFloatBitwiseOp(const compiler::parse::BinaryExpr* binary)
    {
        if (!binary->lhs->richType.isFloatingPoint() && !binary->rhs->richType.isFloatingPoint()) {
            return false;
        }
        const compiler::parse::BinaryOp op = binary->op;
        return (op == compiler::parse::BinaryOp::Mod) || (op == compiler::parse::BinaryOp::BitAnd)
            || (op == compiler::parse::BinaryOp::BitOr) || (op == compiler::parse::BinaryOp::BitXor)
            || (op == compiler::parse::BinaryOp::Shl) || (op == compiler::parse::BinaryOp::Shr);
    }

    static bool isCanonicalArrType(const Sema& self, const compiler::parse::Type& t)
    {
        return (self.tu_ != nullptr) && (self.tu_->typeSystem != nullptr) && t.canonicalType.isValid()
            && (self.tu_->typeSystem->kindOf(t.canonicalType) == compiler::parse::TypeNodeKind::Array);
    }

    static bool analyzeBinaryExpr(Sema& self, compiler::parse::BinaryExpr* binary)
    {
        if (binary->op == compiler::parse::BinaryOp::Comma) {
            return detail::analyzeCommaBinary(self, binary);
        }
        if ((binary->op == compiler::parse::BinaryOp::DotStar)
            || (binary->op == compiler::parse::BinaryOp::ArrowStar)) {
            return detail::analyzeMemberPtrBinary(self, binary);
        }
        if ((binary->op == compiler::parse::BinaryOp::Assign)
            || (binary->op >= compiler::parse::BinaryOp::CompoundAdd)) {
            return analyzeAssignBinary(self, binary);
        }
        return analyzeArithmeticOrCmpBinary(self, binary);
    }

    static bool analyzeArithmeticOrCmpBinary(Sema& self, compiler::parse::BinaryExpr* binary)
    {
        if (!self.analyzeExpr(binary->lhs) || !self.analyzeExpr(binary->rhs)) {
            return false;
        }
        const bool isEqNe
            = (binary->op == compiler::parse::BinaryOp::Eq) || (binary->op == compiler::parse::BinaryOp::Ne);
        if (isEqNe && (binary->lhs->richType.structName == "std::type_info")
            && (binary->rhs->richType.structName == "std::type_info")) {
            binary->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
            binary->inferredType = compiler::parse::TypeKind::Bool;
            return true;
        }
        if (detail::isClassOrEnumNonPtr(binary->lhs->richType) || detail::isClassOrEnumNonPtr(binary->rhs->richType)) {
            const int cmpStatus = self.resolveBinaryComparison(binary);
            if (cmpStatus != 0) {
                return cmpStatus > 0;
            }
            const std::string opName = binaryOpToOperatorName(binary->op);
            if (!opName.empty()) {
                const int ov
                    = detail::tryBinaryOverload(self, binary, binary->lhs->richType, binary->rhs->richType, opName);
                if (ov != 0) {
                    return ov > 0;
                }
            }
        }
        return finalizeBuiltinBinary(self, binary, isEqNe);
    }

    static bool isValidBinaryScalarOperand(const Sema& self, const compiler::parse::Type& t)
    {
        return isScalarOrPointer(t) || t.isArray() || isCanonicalArrType(self, t);
    }

    /** @brief Check the operands of a built-in three-way comparison.
     * @satisfies REQ-CPP23-12-03-L04
     */
    static bool invalidNullOrder(const compiler::parse::BinaryExpr& binary)
    {
        // [expr.spaceship] A null pointer literal has no built-in ordering.
        return (binary.op == compiler::parse::BinaryOp::Spaceship)
            && ((binary.lhs->richType.base == compiler::parse::BaseTypeKind::NullPtr)
                || (binary.rhs->richType.base == compiler::parse::BaseTypeKind::NullPtr));
    }

    static bool finalizeBuiltinBinary(Sema& self, compiler::parse::BinaryExpr* binary, bool isEqNe)
    {
        if (((binary->op == compiler::parse::BinaryOp::LogicalAnd)
                || (binary->op == compiler::parse::BinaryOp::LogicalOr))
            && (!self.convertToBoolIfStruct(binary->lhs) || !self.convertToBoolIfStruct(binary->rhs))) {
            return false;
        }
        convertOperandViaOperator(self, binary->lhs);
        convertOperandViaOperator(self, binary->rhs);
        if (isEqNe
            && ((binary->lhs->richType.base == compiler::parse::BaseTypeKind::MemberPointer)
                || (binary->rhs->richType.base == compiler::parse::BaseTypeKind::MemberPointer))) {
            binary->richType     = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Bool);
            binary->inferredType = compiler::parse::TypeKind::Bool;
            return true;
        }
        if (invalidNullOrder(*binary) || !isValidBinaryScalarOperand(self, binary->lhs->richType)
            || !isValidBinaryScalarOperand(self, binary->rhs->richType)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, binary->location, "binary operand");
            return false;
        }
        if (isInvalidFloatBitwiseOp(binary)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, binary->location, "integral operator on float");
            return false;
        }
        assignBuiltinBinaryResultType(binary);
        return true;
    }
};

namespace detail {

bool analyzeBinaryExpr(Sema& self, compiler::parse::BinaryExpr* binary)
{
    return SemaAccess<SemaCoreBinaryExpr2LocalTag>::analyzeBinaryExpr(self, binary);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
