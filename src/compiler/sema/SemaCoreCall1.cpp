/**
 * @file SemaCoreCall1.cpp
 * @brief Call expression resolution and overload helpers for expression analysis (part 1 of 6).
 */
#include "SemaCoreCallInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

struct SemaCoreCall1LocalTag { };

template <> struct SemaAccess<SemaCoreCall1LocalTag> {
    struct SemaSavedState {
        std::vector<std::unordered_map<std::string, compiler::parse::Type>> scopes;
        std::vector<std::unordered_map<std::string, APValue>> localConsts;
        std::vector<std::vector<const compiler::parse::UsingDecl*>> blockUsings;
        std::vector<std::string> ns;
        std::string activeStruct;
        std::string activeFn;
        compiler::parse::FunctionDecl* activeFnDecl = nullptr;
        int loopDepth                               = 0;
        int switchDepth                             = 0;
        std::unordered_set<std::string> labels;
        bool inConstEval                           = false;
        compiler::parse::Type* activeDeducedReturn = nullptr;
    };

    static SemaSavedState saveState(const Sema& self)
    {
        SemaSavedState s;
        s.scopes              = self.scopes_;
        s.localConsts         = self.localConstValues_;
        s.blockUsings         = self.blockUsings_;
        s.ns                  = self.activeNamespaces_;
        s.activeStruct        = self.activeStruct_;
        s.activeFn            = self.activeFunction_;
        s.activeFnDecl        = self.activeFuncDecl_;
        s.loopDepth           = self.loopDepth_;
        s.switchDepth         = self.switchDepth_;
        s.labels              = self.functionLabels_;
        s.inConstEval         = self.inConstEvalContext_;
        s.activeDeducedReturn = self.activeDeducedReturn_;
        return s;
    }

    static void restoreState(Sema& self, const SemaSavedState& s, bool restoreFnName, bool restoreDeduced)
    {
        self.scopes_           = s.scopes;
        self.localConstValues_ = s.localConsts;
        self.blockUsings_      = s.blockUsings;
        self.activeNamespaces_ = s.ns;
        self.activeStruct_     = s.activeStruct;
        if (restoreFnName) {
            self.activeFunction_ = s.activeFn;
        }
        self.activeFuncDecl_     = s.activeFnDecl;
        self.loopDepth_          = s.loopDepth;
        self.switchDepth_        = s.switchDepth;
        self.functionLabels_     = s.labels;
        self.inConstEvalContext_ = s.inConstEval;
        if (restoreDeduced) {
            self.activeDeducedReturn_ = s.activeDeducedReturn;
        }
    }

    static bool deduceAutoReturn(Sema& self, compiler::parse::FunctionDecl* fn, bool skipSelf, bool restoreDeduced)
    {
        if ((fn->returnRichType.base != compiler::parse::BaseTypeKind::Auto) || (fn->body == nullptr)) {
            return true;
        }
        if (skipSelf && (fn == self.activeFuncDecl_)) {
            return true;
        }
        // [ISO/IEC 14882:2024 §9.2.9.6] Deduce placeholder return type before using call result type.
        const SemaSavedState saved = saveState(self);
        self.loopDepth_            = 0;
        self.switchDepth_          = 0;
        const bool bodyOk          = self.analyzeFunction(fn);
        restoreState(self, saved, false, restoreDeduced);
        return bodyOk;
    }

    static void setVoidResult(compiler::parse::CallExpr* call, const std::string& resolved)
    {
        call->resolvedCallee = resolved;
        call->richType       = compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Void);
        call->inferredType   = compiler::parse::TypeKind::Void;
    }

    static void setScalarResult(
        compiler::parse::CallExpr* call, const std::string& resolved, compiler::parse::TypeKind kind)
    {
        call->resolvedCallee = resolved;
        call->richType       = compiler::parse::Type::fromTypeKind(kind);
        call->inferredType   = kind;
    }

    static void setCallDeclResult(
        compiler::parse::CallExpr* call, compiler::parse::FunctionDecl* decl, const std::string& sym, bool setLValue)
    {
        call->resolvedDecl   = decl;
        call->resolvedCallee = sym;
        call->richType       = decl->returnRichType;
        call->inferredType   = call->richType.toTypeKind();
        if (setLValue) {
            // [ISO/IEC 14882:2024 §7.2.1] Rvalue reference result is an xvalue, not an lvalue.
            call->isLValue = call->richType.isReference && !call->richType.isRvalueRef;
        }
    }

    static compiler::parse::Type makeVoidPtr(bool isPointeeConst)
    {
        compiler::parse::Type vp {};
        vp.base           = compiler::parse::BaseTypeKind::Void;
        vp.pointerDepth   = 1;
        vp.isPointeeConst = isPointeeConst;
        return vp;
    }

    static compiler::parse::Type pointeeOf(compiler::parse::Type ptrType)
    {
        if (ptrType.pointerDepth > 0) {
            --ptrType.pointerDepth;
        }
        ptrType.isReference    = false;
        ptrType.isRvalueRef    = false;
        ptrType.isPointeeConst = false;
        return ptrType;
    }

    static bool tryCoroBuiltin(compiler::parse::CallExpr* call, bool& handled)
    {
        const std::string& name = call->callee;
        const size_t argc       = call->args.size();
        if ((name == "__centurion_coro_call") && (argc == 2)) {
            setVoidResult(call, "__centurion_coro_call");
            handled = true;
            return true;
        }
        // [ISO/IEC 14882:2024 §17.12] Support coroutine frame intrinsics.
        if ((name == "__builtin_coro_promise") && (argc == 3)) {
            call->resolvedCallee = name;
            call->richType       = makeVoidPtr(false);
            call->inferredType   = compiler::parse::TypeKind::Int64;
            handled              = true;
            return true;
        }
        if ((name == "__builtin_coro_done") && (argc == 1)) {
            setScalarResult(call, name, compiler::parse::TypeKind::Bool);
            handled = true;
            return true;
        }
        if (((name == "__builtin_coro_resume") || (name == "__builtin_coro_destroy")) && (argc == 1)) {
            setVoidResult(call, name);
            handled = true;
            return true;
        }
        return false;
    }

    static bool isAtomicRmwBuiltin(const std::string& name, size_t argc)
    {
        // @satisfies REQ-CPP23-33.5-01-L01
        if ((name == "__atomic_load_n") && (argc == 2)) {
            return true;
        }
        if (argc != 3) {
            return false;
        }
        return (name == "__atomic_exchange_n") || (name == "__atomic_fetch_add") || (name == "__atomic_fetch_sub")
            || (name == "__atomic_fetch_and") || (name == "__atomic_fetch_or") || (name == "__atomic_fetch_xor")
            || (name == "__atomic_add_fetch") || (name == "__atomic_sub_fetch") || (name == "__atomic_and_fetch")
            || (name == "__atomic_or_fetch") || (name == "__atomic_xor_fetch");
    }

    /**
     * @brief Check generic atomic buffers against the target object width.
     * @satisfies REQ-CPP23-33.5-01-L01
     */
    static bool checkAtomicBuffers(Sema& self, const compiler::parse::CallExpr* call)
    {
        const bool compare  = call->callee == "__atomic_compare_exchange";
        const bool exchange = call->callee == "__atomic_exchange";
        const size_t count  = compare ? 6u : (exchange ? 4u : 3u);
        if (call->args.size() != count) {
            return false;
        }
        const compiler::parse::Type object = pointeeOf(call->args[0]->richType);
        const uint64_t width               = self.typeSizeAndAlign(object).first;
        if ((width != 1u) && (width != 2u) && (width != 4u) && (width != 8u)) {
            return false;
        }
        for (size_t i = 0; i < ((compare || exchange) ? 3u : 2u); ++i) {
            const compiler::parse::Type& type = call->args[i]->richType;
            const bool write                  = ((i == 0u) && (call->callee != "__atomic_load"))
                || ((i == 1u) && (compare || (call->callee == "__atomic_load"))) || ((i == 2u) && exchange);
            if (!type.isPointer() || (write && type.isPointeeConst)
                || (self.typeSizeAndAlign(pointeeOf(type)).first != width)) {
                return false;
            }
        }
        return true;
    }

    static bool tryAtomicBuiltin(Sema& self, compiler::parse::CallExpr* call, bool& handled)
    {
        const std::string& name = call->callee;
        const size_t argc       = call->args.size();
        if ((name == "__atomic_load") || (name == "__atomic_store") || (name == "__atomic_exchange")
            || (name == "__atomic_compare_exchange")) {
            handled = true;
            if (!checkAtomicBuffers(self, call)) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, call->location, name);
                return false;
            }
            if (name == "__atomic_compare_exchange") {
                setScalarResult(call, name, compiler::parse::TypeKind::Bool);
            } else {
                setVoidResult(call, name);
            }
            return true;
        }
        if (isAtomicRmwBuiltin(name, argc)) {
            handled = true;
            if (!call->args[0]->richType.isPointer()) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, call->location, name);
                return false;
            }
            call->resolvedCallee = name;
            call->richType       = pointeeOf(call->args[0]->richType);
            call->inferredType   = call->richType.toTypeKind();
            return true;
        }
        if ((name == "__atomic_store_n") && (argc == 3)) {
            handled = true;
            if (!call->args[0]->richType.isPointer()) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, call->location, name);
                return false;
            }
            setVoidResult(call, name);
            return true;
        }
        if ((name == "__atomic_compare_exchange_n") && (argc == 6)) {
            handled = true;
            if (!call->args[0]->richType.isPointer() || !call->args[1]->richType.isPointer()) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, call->location, name);
                return false;
            }
            setScalarResult(call, name, compiler::parse::TypeKind::Bool);
            return true;
        }
        if ((name == "__atomic_thread_fence") && (argc == 1)) {
            handled = true;
            setVoidResult(call, name);
            return true;
        }
        return false;
    }

    static bool isBitCountBuiltin(const std::string& name)
    {
        return (name == "__builtin_ctz") || (name == "__builtin_ctzl") || (name == "__builtin_ctzll")
            || (name == "__builtin_clz") || (name == "__builtin_clzl") || (name == "__builtin_clzll")
            || (name == "__builtin_popcount") || (name == "__builtin_popcountl") || (name == "__builtin_popcountll");
    }

    static bool tryBswapBuiltin(compiler::parse::CallExpr* call, bool& handled)
    {
        const std::string& name = call->callee;
        if (call->args.size() != 1u) {
            return false;
        }
        compiler::parse::BaseTypeKind bk = compiler::parse::BaseTypeKind::Void;
        if (name == "__builtin_bswap16") {
            bk = compiler::parse::BaseTypeKind::UInt16;
        } else if (name == "__builtin_bswap32") {
            bk = compiler::parse::BaseTypeKind::UInt32;
        } else if (name == "__builtin_bswap64") {
            bk = compiler::parse::BaseTypeKind::UInt64;
        } else {
            return false;
        }
        compiler::parse::Type rt {};
        rt.base              = bk;
        call->resolvedCallee = name;
        call->richType       = rt;
        call->inferredType   = rt.toTypeKind();
        handled              = true;
        return true;
    }

    static bool tryOverflowBuiltin(compiler::parse::CallExpr* call, bool& handled)
    {
        const std::string& name = call->callee;
        const bool isOvf        = (name == "__builtin_add_overflow") || (name == "__builtin_sub_overflow")
            || (name == "__builtin_mul_overflow");
        if (!isOvf || (call->args.size() != 3u)) {
            return false;
        }
        const compiler::parse::Type& outT = call->args[2]->richType;
        if (!call->args[0]->richType.isIntegral() || !call->args[1]->richType.isIntegral() || !outT.isPointer()) {
            return false;
        }
        setScalarResult(call, name, compiler::parse::TypeKind::Bool);
        handled = true;
        return true;
    }

    static bool tryBitAndMemBuiltin(compiler::parse::CallExpr* call, bool& handled)
    {
        const std::string& name = call->callee;
        const size_t argc       = call->args.size();
        if (isBitCountBuiltin(name) && (argc == 1)) {
            setScalarResult(call, name, compiler::parse::TypeKind::Int32);
            handled = true;
            return true;
        }
        if (tryBswapBuiltin(call, handled) || tryOverflowBuiltin(call, handled)) {
            return true;
        }
        if (((name == "__builtin_memcpy") && (argc == 3)) || ((name == "__builtin_alloca") && (argc == 1))) {
            const compiler::parse::Type vp = makeVoidPtr(false);
            call->resolvedCallee           = (name == "__builtin_memcpy") ? "memcpy" : name;
            call->richType                 = vp;
            call->inferredType             = vp.toTypeKind();
            handled                        = true;
            return true;
        }
        if ((name == "__builtin_memcmp") && (argc == 3)) {
            setScalarResult(call, "memcmp", compiler::parse::TypeKind::Int32);
            handled = true;
            return true;
        }
        return false;
    }

    static bool trySimpleControlBuiltin(Sema& self, compiler::parse::CallExpr* call, bool& handled)
    {
        const std::string& name = call->callee;
        const size_t argc       = call->args.size();
        if ((name == "__builtin_unreachable") && (argc == 0)) {
            setVoidResult(call, "__builtin_unreachable");
            handled = true;
            return true;
        }
        if ((name == "__builtin_abort") && (argc == 0)) {
            setVoidResult(call, "abort");
            handled = true;
            return true;
        }
        if ((name == "__builtin_assume") && (argc == 1)) {
            setVoidResult(call, "__builtin_assume");
            handled = true;
            return true;
        }
        if ((name == "__builtin_launder") && (argc == 1)) {
            handled = true;
            if (!call->args[0]->richType.isPointer()) {
                self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, call->location, name);
                return false;
            }
            call->resolvedCallee = "__builtin_launder";
            call->richType       = call->args[0]->richType;
            call->inferredType   = call->richType.toTypeKind();
            return true;
        }
        return false;
    }

    static void applyBuiltinAddressof(compiler::parse::CallExpr* call)
    {
        compiler::parse::Type ptrT = call->args[0]->richType;
        ptrT.isReference           = false;
        ptrT.isRvalueRef           = false;
        if (ptrT.pointerDepth == 0) {
            ptrT.isPointeeConst    = ptrT.isConst;
            ptrT.isPointeeVolatile = ptrT.isVolatile;
            ptrT.isConst           = false;
            ptrT.isVolatile        = false;
        }
        ++ptrT.pointerDepth;
        ptrT.canonicalType   = compiler::parse::QualType {};
        call->resolvedCallee = "__builtin_addressof";
        call->richType       = ptrT;
        call->inferredType   = ptrT.toTypeKind();
    }

    static bool tryIntrospectionBuiltin(Sema& self, compiler::parse::CallExpr* call, bool& handled)
    {
        const std::string& name = call->callee;
        const size_t argc       = call->args.size();
        if ((name == "__builtin_constant_p") && (argc == 1)) {
            int64_t folded        = 0;
            call->builtinIntValue = self.evalConstExpr(call->args[0], folded) ? 1u : 0u;
            setScalarResult(call, "__builtin_constant_p", compiler::parse::TypeKind::Int32);
            handled = true;
            return true;
        }
        if ((name == "__builtin_source_location") && (argc == 0)) {
            handled = true;
            // [ISO/IEC 14882:2024 §17.9.2] Require std::source_location declaration.
            if (!self.structs_.contains("std::source_location::__impl")
                && !self.structs_.contains("std::source_location")) {
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::UndeclaredIdentifier, call->location, "std::source_location");
                return false;
            }
            const compiler::parse::Type vp = makeVoidPtr(true);
            call->resolvedCallee           = "__builtin_source_location";
            call->richType                 = vp;
            call->inferredType             = vp.toTypeKind();
            return true;
        }
        if ((name == "__builtin_is_constant_evaluated") && (argc == 0)) {
            setScalarResult(call, "__builtin_is_constant_evaluated", compiler::parse::TypeKind::Bool);
            handled = true;
            return true;
        }
        if ((name == "__builtin_addressof") && (argc == 1)) {
            applyBuiltinAddressof(call);
            handled = true;
            return true;
        }
        return false;
    }

    static bool trySourceLocBuiltin(const Sema& self, compiler::parse::CallExpr* call, bool& handled)
    {
        const std::string& name = call->callee;
        if (!call->args.empty()) {
            return false;
        }
        if ((name == "__builtin_FILE") || (name == "__builtin_FUNCTION")) {
            compiler::parse::Type cstrT {};
            cstrT.base               = compiler::parse::BaseTypeKind::Int8;
            cstrT.pointerDepth       = 1;
            cstrT.isPointeeConst     = true;
            call->resolvedCallee     = name;
            call->builtinStringValue = (name == "__builtin_FILE")
                ? (((self.tu_ != nullptr) && !self.tu_->sourceFilePath.empty()) ? self.tu_->sourceFilePath
                                                                                : "input.cpp")
                : (!self.activeFunction_.empty() ? self.activeFunction_
                                                 : (self.activeFuncDecl_ != nullptr ? self.activeFuncDecl_->name : ""));
            call->richType           = cstrT;
            call->inferredType       = cstrT.toTypeKind();
            handled                  = true;
            return true;
        }
        if ((name == "__builtin_LINE") || (name == "__builtin_COLUMN")) {
            compiler::parse::Type u32T {};
            u32T.base             = compiler::parse::BaseTypeKind::UInt32;
            call->resolvedCallee  = name;
            call->builtinIntValue = (name == "__builtin_LINE") ? call->location.line : call->location.column;
            call->richType        = u32T;
            call->inferredType    = u32T.toTypeKind();
            handled               = true;
            return true;
        }
        return false;
    }

    static bool isIntMathPredicate1(const std::string& name)
    {
        return (name == "__builtin_isnan") || (name == "__builtin_isinf") || (name == "__builtin_isfinite")
            || (name == "__builtin_isnormal") || (name == "__builtin_signbit");
    }

    static bool isIntMathPredicate2(const std::string& name)
    {
        return (name == "__builtin_isgreater") || (name == "__builtin_isgreaterequal") || (name == "__builtin_isless")
            || (name == "__builtin_islessequal") || (name == "__builtin_islessgreater")
            || (name == "__builtin_isunordered");
    }

    static bool isIntMathPredicate(const std::string& name, size_t argc)
    {
        if (argc == 1u) {
            return isIntMathPredicate1(name);
        }
        if (argc == 2u) {
            return isIntMathPredicate2(name);
        }
        return (name == "__builtin_fpclassify") && (argc == 6u);
    }

    static bool isFloatZeroArgBuiltin(const std::string& name)
    {
        return (name == "__builtin_huge_val") || (name == "__builtin_inf") || (name == "__builtin_huge_vall")
            || (name == "__builtin_infl") || (name == "__builtin_huge_valf") || (name == "__builtin_inff");
    }

    static bool isFloatOneArgBuiltin(const std::string& name)
    {
        return (name == "__builtin_nan") || (name == "__builtin_nanl") || (name == "__builtin_nanf")
            || (name == "__builtin_fabs") || (name == "__builtin_fabsf") || (name == "__builtin_creal")
            || (name == "__builtin_crealf") || (name == "__builtin_creall") || (name == "__builtin_cimag")
            || (name == "__builtin_cimagf") || (name == "__builtin_cimagl") || (name == "__builtin_conj");
    }

    static bool isFloatTwoArgBuiltin(const std::string& name)
    {
        return (name == "__builtin_copysign") || (name == "__builtin_copysignf") || (name == "__builtin_complex");
    }

    static bool isFloat32Builtin(const std::string& name)
    {
        return (name == "__builtin_huge_valf") || (name == "__builtin_inff") || (name == "__builtin_nanf")
            || (name == "__builtin_fabsf") || (name == "__builtin_crealf") || (name == "__builtin_cimagf")
            || (name == "__builtin_copysignf");
    }

    static bool tryMathBuiltin(compiler::parse::CallExpr* call, bool& handled)
    {
        const std::string& name = call->callee;
        const size_t argc       = call->args.size();
        if (isIntMathPredicate(name, argc)) {
            setScalarResult(call, name, compiler::parse::TypeKind::Int32);
            handled = true;
            return true;
        }
        const bool isFloatMatch = ((argc == 0u) && isFloatZeroArgBuiltin(name))
            || ((argc == 1u) && isFloatOneArgBuiltin(name)) || ((argc == 2u) && isFloatTwoArgBuiltin(name));
        if (!isFloatMatch) {
            return false;
        }
        const bool isF32 = isFloat32Builtin(name);
        setScalarResult(call, name, isF32 ? compiler::parse::TypeKind::Float32 : compiler::parse::TypeKind::Float64);
        handled = true;
        return true;
    }

    static bool analyzeFunctionSavingState(
        Sema& self, compiler::parse::FunctionDecl* fn, bool restoreFnName, bool restoreDeduced)
    {
        const SemaSavedState saved = saveState(self);
        const bool bodyOk          = self.analyzeFunction(fn);
        restoreState(self, saved, restoreFnName, restoreDeduced);
        return bodyOk;
    }
};

namespace detail {

bool deduceAutoReturn(Sema& self, compiler::parse::FunctionDecl* fn, bool skipSelf, bool restoreDeduced)
{
    return SemaAccess<SemaCoreCall1LocalTag>::deduceAutoReturn(self, fn, skipSelf, restoreDeduced);
}

void setCallDeclResult(
    compiler::parse::CallExpr* call, compiler::parse::FunctionDecl* decl, const std::string& sym, bool setLValue)
{
    SemaAccess<SemaCoreCall1LocalTag>::setCallDeclResult(call, decl, sym, setLValue);
}

void setVoidResult(compiler::parse::CallExpr* call, const std::string& resolved)
{
    SemaAccess<SemaCoreCall1LocalTag>::setVoidResult(call, resolved);
}

bool tryAtomicBuiltin(Sema& self, compiler::parse::CallExpr* call, bool& handled)
{
    return SemaAccess<SemaCoreCall1LocalTag>::tryAtomicBuiltin(self, call, handled);
}

bool tryBitAndMemBuiltin(compiler::parse::CallExpr* call, bool& handled)
{
    return SemaAccess<SemaCoreCall1LocalTag>::tryBitAndMemBuiltin(call, handled);
}

bool tryCoroBuiltin(compiler::parse::CallExpr* call, bool& handled)
{
    return SemaAccess<SemaCoreCall1LocalTag>::tryCoroBuiltin(call, handled);
}

bool tryIntrospectionBuiltin(Sema& self, compiler::parse::CallExpr* call, bool& handled)
{
    return SemaAccess<SemaCoreCall1LocalTag>::tryIntrospectionBuiltin(self, call, handled);
}

bool tryMathBuiltin(compiler::parse::CallExpr* call, bool& handled)
{
    return SemaAccess<SemaCoreCall1LocalTag>::tryMathBuiltin(call, handled);
}

bool trySimpleControlBuiltin(Sema& self, compiler::parse::CallExpr* call, bool& handled)
{
    return SemaAccess<SemaCoreCall1LocalTag>::trySimpleControlBuiltin(self, call, handled);
}

bool trySourceLocBuiltin(const Sema& self, compiler::parse::CallExpr* call, bool& handled)
{
    return SemaAccess<SemaCoreCall1LocalTag>::trySourceLocBuiltin(self, call, handled);
}

bool analyzeFunctionSavingState(Sema& self, compiler::parse::FunctionDecl* fn, bool restoreFnName, bool restoreDeduced)
{
    return SemaAccess<SemaCoreCall1LocalTag>::analyzeFunctionSavingState(self, fn, restoreFnName, restoreDeduced);
}

} // namespace detail

/// @endcond

} // namespace compiler::sema
