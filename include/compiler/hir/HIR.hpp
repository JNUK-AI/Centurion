/**
 * @file HIR.hpp
 * @brief High-level Intermediate Representation with resolved ABI symbols, globals, and types.
 */
#pragma once

#include "compiler/hir/ABIInfo.hpp"
#include "compiler/parse/AST.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace compiler::hir {

/**
 * @brief ELF64 section placement for lowered code and static data objects.
 * @satisfies REQ-ARCH-HIR-01-L01
 */
enum class SectionKind {
    Text, ///< Executable machine instructions (.text).
    Rodata, ///< Read-only constants and string literals (.rodata).
    Data, ///< Initialised mutable global data (.data).
    Bss, ///< Zero-initialised mutable global data (.bss).
    InitArray, ///< Dynamic constructor pointer array (.init_array).
    TData, ///< Initialised thread-local data (.tdata).
    TBss ///< Zero-initialised thread-local data (.tbss).
};

/**
 * @brief Pointer relocation embedded inside an HIR global data object.
 * @satisfies REQ-ARCH-HIR-01-L01
 */
struct HIRDataReloc {
    uint64_t offset { 0 }; ///< Byte offset inside global bytes.
    std::string symbolName; ///< Target ELF symbol name.
    int64_t addend { 0 }; ///< Signed byte addend added to symbol address.
};

/**
 * @brief Global variable or string literal lowered into HIR.
 * @satisfies REQ-ARCH-HIR-01-L01
 */
struct HIRGlobal {
    std::string symbolName; ///< Unique ELF symbol name.
    SectionKind section { SectionKind::Rodata }; ///< Target ELF section.
    uint64_t sizeBytes { 0 }; ///< Storage size in bytes.
    uint64_t alignBytes { 1 }; ///< Alignment requirement in bytes.
    std::vector<uint8_t> bytes; ///< Initial bytes for .rodata and .data.
    std::vector<HIRDataReloc> relocations; ///< 64-bit pointer relocations for vtables and RTTI.
    std::string comdatGroup; ///< Non-empty ELF SHT_GROUP COMDAT signature symbol.
    bool isWeak { false }; ///< True when emitted with STB_WEAK linkage.
    bool isLocal { false }; ///< True when emitted with STB_LOCAL internal linkage.
    /**
     * @brief True when hidden symbol visibility (STV_HIDDEN) applies.
     * @satisfies REQ-ELF-4.3-02-L01
     */
    bool isHiddenVisibility { false };
};

/**
 * @brief Base class for High-level IR expressions.
 * @satisfies REQ-ARCH-HIR-01-L01
 */
struct HIRExpr {
    compiler::parse::TypeKind type { compiler::parse::TypeKind::Int32 }; ///< Legacy Phase 0 scalar type.
    /// Full C++23 scalar or pointer type.
    compiler::parse::Type richType { compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32) };

    /**
     * @brief Virtual destructor for polymorphic HIR expression storage.
     * @satisfies REQ-ARCH-HIR-01-L01
     */
    virtual ~HIRExpr() = default;

    /** @brief Default constructor. @satisfies REQ-ARCH-HIR-01-L08 */
    HIRExpr() = default;
    /** @brief Defaulted copy constructor. @satisfies REQ-ARCH-HIR-01-L08 */
    HIRExpr(const HIRExpr&) = default;
    /** @brief Defaulted copy assignment operator. @return Reference to this expression. @satisfies REQ-ARCH-HIR-01-L08
     */
    HIRExpr& operator=(const HIRExpr&) = default;
    /** @brief Defaulted move constructor. @satisfies REQ-ARCH-HIR-01-L08 */
    HIRExpr(HIRExpr&&) noexcept = default;
    /** @brief Defaulted move assignment operator. @return Reference to this expression. @satisfies REQ-ARCH-HIR-01-L08
     */
    HIRExpr& operator=(HIRExpr&&) noexcept = default;
};

/**
 * @brief Integer constant literal in HIR.
 * @satisfies REQ-ARCH-HIR-01-L01
 */
struct HIRIntConst : HIRExpr {
    int64_t value { 0 }; ///< Signed/unsigned 64-bit integer payload.
};

/**
 * @brief IEEE-754 floating-point constant literal in HIR.
 * @satisfies REQ-ARCH-HIR-01-L01
 */
struct HIRFloatConst : HIRExpr {
    double value { 0.0 }; ///< Floating-point constant payload.
    bool isFloat32 { false }; ///< True for 32-bit float, false for 64-bit double.
};

/**
 * @brief Boolean constant literal in HIR.
 * @satisfies REQ-ARCH-HIR-01-L02
 */
struct HIRBoolConst : HIRExpr {
    bool value { false }; ///< Boolean value.
};

/**
 * @brief Reference to a local variable slot in HIR.
 * @satisfies REQ-ARCH-HIR-01-L02
 */
struct HIRLocalRef : HIRExpr {
    uint32_t localIndex { 0 }; ///< Zero-based local slot index.
};

/**
 * @brief Address of a local stack slot in HIR.
 * @satisfies REQ-ARCH-HIR-01-L02
 */
struct HIRAddrOfLocalExpr : HIRExpr {
    uint32_t localIndex { 0 }; ///< Zero-based local slot index.
};

/**
 * @brief Address of a global object or .rodata string literal in HIR.
 * @satisfies REQ-ARCH-HIR-01-L02
 */
struct HIRGlobalAddrExpr : HIRExpr {
    std::string symbolName; ///< Target global ELF symbol name.
    bool isThreadLocal { false }; ///< True when symbol resides in .tdata/.tbss.
};

/**
 * @brief Atomic operation kind lowered to x86-64 lock-prefixed instructions and fences.
 * @satisfies REQ-ARCH-HIR-01-L02
 */
enum class HIRAtomicOp : uint8_t {
    Load, ///< Atomic load with acquire/seq_cst fence semantics.
    Store, ///< Atomic store with release/seq_cst fence semantics.
    Exchange, ///< Atomic exchange (XCHG [ptr], val).
    FetchAdd, ///< Atomic fetch-and-add (LOCK XADD [ptr], val).
    FetchSub, ///< Atomic fetch-and-sub (LOCK XADD [ptr], -val).
    CompareExchange, ///< Atomic compare-and-exchange (LOCK CMPXCHG [ptr], desired).
    Fence ///< Hardware memory fence (LFENCE, SFENCE, MFENCE).
};

/**
 * @brief Atomic memory operation or fence expression.
 * @satisfies REQ-ARCH-HIR-01-L02
 */
struct HIRAtomicExpr : HIRExpr {
    HIRAtomicOp op { HIRAtomicOp::Load }; ///< Atomic operation kind.
    std::unique_ptr<HIRExpr> ptr; ///< Target memory address expression.
    std::unique_ptr<HIRExpr> value; ///< Value or desired operand expression.
    std::unique_ptr<HIRExpr> expectedPtr; ///< Expected pointer expression for CompareExchange.
    int64_t memoryOrder { 5 }; ///< C++11/23 memory order constant (__ATOMIC_*).
    uint64_t sizeBytes { 8 }; ///< Operand width in bytes (1, 2, 4, or 8).
};

/**
 * @brief Explicit memory load from an address expression.
 * @satisfies REQ-ARCH-HIR-01-L02
 */
struct HIRLoadMemExpr : HIRExpr {
    std::unique_ptr<HIRExpr> address; ///< Address expression.
    uint8_t sizeBytes { 4 }; ///< Load width (1, 2, 4, or 8 bytes).
    bool isSigned { true }; ///< True to sign-extend sub-64-bit values.
    bool isVolatile { false }; ///< True for volatile MMIO access.
};

/**
 * @brief Explicit memory store to an address expression.
 * @satisfies REQ-ARCH-HIR-01-L03
 */
struct HIRStoreMemExpr : HIRExpr {
    std::unique_ptr<HIRExpr> address; ///< Destination address expression.
    std::unique_ptr<HIRExpr> value; ///< Stored value expression.
    uint8_t sizeBytes { 4 }; ///< Store width (1, 2, 4, or 8 bytes).
    bool isVolatile { false }; ///< True for volatile MMIO access.
};

/**
 * @brief Explicit integer or pointer cast in HIR.
 * @satisfies REQ-ARCH-HIR-01-L03
 */
struct HIRCastExpr : HIRExpr {
    std::unique_ptr<HIRExpr> value; ///< Source expression being cast.
};

/**
 * @brief Unary operation expression in HIR.
 * @satisfies REQ-ARCH-HIR-01-L03
 */
struct HIRUnaryExpr : HIRExpr {
    compiler::parse::UnaryOp op { compiler::parse::UnaryOp::Negate }; ///< Unary operator.
    std::unique_ptr<HIRExpr> operand; ///< Owned operand expression.
};

/**
 * @brief Binary operation expression in HIR.
 * @satisfies REQ-ARCH-HIR-01-L03
 */
struct HIRBinaryExpr : HIRExpr {
    compiler::parse::BinaryOp op { compiler::parse::BinaryOp::Add }; ///< Binary operator.
    std::unique_ptr<HIRExpr> lhs; ///< Owned left-hand side expression.
    std::unique_ptr<HIRExpr> rhs; ///< Owned right-hand side expression.
};

/**
 * @brief Short-circuit logical && or || expression in HIR.
 * @satisfies REQ-ARCH-HIR-01-L03
 */
struct HIRLogicalExpr : HIRExpr {
    bool isOr { false }; ///< True for ||, false for &&.
    std::unique_ptr<HIRExpr> lhs; ///< Left operand evaluated first.
    std::unique_ptr<HIRExpr> rhs; ///< Right operand evaluated conditionally.
};

/**
 * @brief Conditional ternary expression in HIR.
 * @satisfies REQ-ARCH-HIR-01-L03
 */
struct HIRTernaryExpr : HIRExpr {
    std::unique_ptr<HIRExpr> condition; ///< Predicate expression.
    std::unique_ptr<HIRExpr> thenExpr; ///< Value when condition is true.
    std::unique_ptr<HIRExpr> elseExpr; ///< Value when condition is false.
};

/**
 * @brief Local variable assignment expression in HIR.
 * @satisfies REQ-ARCH-HIR-01-L03
 */
struct HIRAssignExpr : HIRExpr {
    uint32_t localIndex { 0 }; ///< Destination local slot index.
    std::unique_ptr<HIRExpr> value; ///< Assigned value expression.
};

/**
 * @brief Direct function call using resolved mangled ELF symbol name.
 * @satisfies REQ-ARCH-HIR-01-L04
 */
struct HIRCallExpr : HIRExpr {
    std::string calleeSymbol; ///< Resolved ELF symbol name.
    std::vector<std::unique_ptr<HIRExpr>> args; ///< Ordered call argument expressions.
    std::vector<SysVParamABI> callArgABIs; ///< SysV parameter ABI descriptors for args.
    SysVAggregateABI callReturnABI; ///< SysV return ABI descriptor.
    bool callHasSret { false }; ///< True when arg 0 is a hidden sret destination pointer.
    bool callIsVariadic { false }; ///< True when calling a variadic function.
    std::unique_ptr<HIRExpr> aggRetDest; ///< Optional destination address for 1-16B aggregate return.
};

/**
 * @brief Indirect virtual method call through an object vtable pointer.
 * @satisfies REQ-ARCH-HIR-01-L04
 */
struct HIRCallIndirectExpr : HIRExpr {
    std::unique_ptr<HIRExpr> calleeAddr; ///< Computed function pointer address expression.
    std::vector<std::unique_ptr<HIRExpr>> args; ///< Ordered call argument expressions (receiver first).
    std::vector<SysVParamABI> callArgABIs; ///< SysV parameter ABI descriptors for args.
    SysVAggregateABI callReturnABI; ///< SysV return ABI descriptor.
    bool callHasSret { false }; ///< True when arg 0 is a hidden sret destination pointer.
    bool callIsVariadic { false }; ///< True when calling a variadic function.
    std::unique_ptr<HIRExpr> aggRetDest; ///< Optional destination address for 1-16B aggregate return.
};

/**
 * @brief Initialises a SysV AMD64 variadic argument descriptor at vaListAddr.
 * @satisfies REQ-ARCH-HIR-01-L04
 */
struct HIRVaStartExpr : HIRExpr {
    std::unique_ptr<HIRExpr> vaListAddr; ///< Address of 24-byte struct __va_list_tag.
};

/**
 * @brief Runtime dynamic_cast expression querying Itanium RTTI inheritance chain.
 * @satisfies REQ-ARCH-HIR-01-L04
 * @satisfies REQ-CPP23-14-01-L08
 */
struct HIRDynCastExpr : HIRExpr {
    std::unique_ptr<HIRExpr> srcPtr; ///< Source polymorphic object pointer expression.
    std::string targetRttiSym; ///< Target class _ZTI ELF symbol name.
};

/**
 * @brief Throw expression raising an exception value with its RTTI symbol.
 * @satisfies REQ-ARCH-HIR-01-L04
 * @satisfies REQ-CPP23-14-01-L08
 */
struct HIRThrowExpr : HIRExpr {
    std::unique_ptr<HIRExpr> value; ///< Thrown exception value expression, or nullptr for rethrow.
    std::string thrownRttiSym; ///< Exception type _ZTI ELF symbol name.
};

/**
 * @brief Base class for High-level IR statements.
 * @satisfies REQ-ARCH-HIR-01-L04
 */
struct HIRStmt {
    /**
     * @brief Virtual destructor for polymorphic HIR statement storage.
     * @satisfies REQ-ARCH-HIR-01-L04
     */
    virtual ~HIRStmt() = default;

    /** @brief Default constructor. @satisfies REQ-ARCH-HIR-01-L08 */
    HIRStmt() = default;
    /** @brief Defaulted copy constructor. @satisfies REQ-ARCH-HIR-01-L08 */
    HIRStmt(const HIRStmt&) = default;
    /** @brief Defaulted copy assignment operator. @return Reference to this statement. @satisfies REQ-ARCH-HIR-01-L08
     */
    HIRStmt& operator=(const HIRStmt&) = default;
    /** @brief Defaulted move constructor. @satisfies REQ-ARCH-HIR-01-L04 */
    HIRStmt(HIRStmt&&) noexcept = default;
    /** @brief Defaulted move assignment operator. @return Reference to this statement. @satisfies REQ-ARCH-HIR-01-L04
     */
    HIRStmt& operator=(HIRStmt&&) noexcept = default;
};

/**
 * @brief Sequence expression executing statements before yielding a final expression value.
 * @satisfies REQ-ARCH-HIR-01-L05
 */
struct HIRSeqExpr : HIRExpr {
    std::vector<std::unique_ptr<HIRStmt>> stmts; ///< Ordered side-effecting statements.
    std::unique_ptr<HIRExpr> result; ///< Final expression yielding sequence value.
};

/**
 * @brief Local variable declaration with optional initialiser in HIR.
 * @satisfies REQ-ARCH-HIR-01-L05
 */
struct HIRVarDeclStmt : HIRStmt {
    uint32_t localIndex { 0 }; ///< Assigned local variable index.
    compiler::parse::TypeKind type { compiler::parse::TypeKind::Int32 }; ///< Local variable type tag.
    /// Full C++23 local variable type.
    compiler::parse::Type richType { compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32) };
    std::unique_ptr<HIRExpr> initializer; ///< Optional scalar initialiser expression.
    std::vector<std::unique_ptr<HIRExpr>> initValues; ///< Optional aggregate element initializers.
};

/**
 * @brief Return statement in HIR.
 * @satisfies REQ-ARCH-HIR-01-L05
 */
struct HIRReturnStmt : HIRStmt {
    std::unique_ptr<HIRExpr> value; ///< Optional return expression.
};

/**
 * @brief Expression statement in HIR.
 * @satisfies REQ-ARCH-HIR-01-L05
 */
struct HIRExprStmt : HIRStmt {
    std::unique_ptr<HIRExpr> expr; ///< Inner HIR expression.
};

/**
 * @brief Conditional branch statement in HIR.
 * @satisfies REQ-ARCH-HIR-01-L05
 */
struct HIRIfStmt : HIRStmt {
    std::unique_ptr<HIRExpr> condition; ///< Predicate expression.
    std::vector<std::unique_ptr<HIRStmt>> thenStmts; ///< Statements in then branch.
    std::vector<std::unique_ptr<HIRStmt>> elseStmts; ///< Statements in else branch.
};

/**
 * @brief While loop statement in HIR.
 * @satisfies REQ-ARCH-HIR-01-L05
 */
struct HIRWhileStmt : HIRStmt {
    std::unique_ptr<HIRExpr> condition; ///< Loop guard expression.
    std::vector<std::unique_ptr<HIRStmt>> body; ///< Loop body statements.
};

/**
 * @brief For loop statement in HIR.
 * @satisfies REQ-ARCH-HIR-01-L05
 */
struct HIRForStmt : HIRStmt {
    std::unique_ptr<HIRStmt> init; ///< Optional loop initialisation statement.
    std::unique_ptr<HIRExpr> condition; ///< Optional continuation predicate.
    std::unique_ptr<HIRExpr> increment; ///< Optional post-iteration expression.
    std::vector<std::unique_ptr<HIRStmt>> body; ///< Loop body statements.
};

/**
 * @brief Loop break statement in HIR.
 * @satisfies REQ-ARCH-HIR-01-L06
 */
struct HIRBreakStmt : HIRStmt { };

/**
 * @brief Loop continue statement in HIR.
 * @satisfies REQ-ARCH-HIR-01-L06
 */
struct HIRContinueStmt : HIRStmt { };

/**
 * @brief Do-while post-test loop statement in HIR.
 * @satisfies REQ-ARCH-HIR-01-L06
 */
struct HIRDoWhileStmt : HIRStmt {
    std::vector<std::unique_ptr<HIRStmt>> body; ///< Loop body statements.
    std::unique_ptr<HIRExpr> condition; ///< Loop continuation condition.
};

/**
 * @brief Single case or default arm inside an HIRSwitchStmt.
 * @satisfies REQ-ARCH-HIR-01-L06
 */
struct HIRSwitchCase {
    bool isDefault { false }; ///< True for default arm.
    int64_t value { 0 }; ///< Constant integer case value.
    std::vector<std::unique_ptr<HIRStmt>> body; ///< Statements in this case arm.
};

/**
 * @brief Multi-way branch switch statement in HIR.
 * @satisfies REQ-ARCH-HIR-01-L06
 */
struct HIRSwitchStmt : HIRStmt {
    std::unique_ptr<HIRExpr> condition; ///< Switched scalar expression.
    std::vector<HIRSwitchCase> cases; ///< Ordered case and default arms.
};

/**
 * @brief Named jump target label statement in HIR.
 * @satisfies REQ-ARCH-HIR-01-L06
 */
struct HIRLabelStmt : HIRStmt {
    std::string labelName; ///< Label identifier.
    std::unique_ptr<HIRStmt> stmt; ///< Labelled statement.
};

/**
 * @brief Unconditional jump statement in HIR.
 * @satisfies REQ-ARCH-HIR-01-L06
 */
struct HIRGotoStmt : HIRStmt {
    std::string targetLabel; ///< Target label identifier.
};

/**
 * @brief Privileged inline assembly statement in HIR.
 * @satisfies REQ-ARCH-HIR-01-L07
 */
struct HIRAsmStmt : HIRStmt {
    bool isVolatile { false }; ///< True for asm volatile.
    std::string asmTemplate; ///< Assembly instruction template.
    std::vector<std::string> outputConstraints; ///< Output constraint strings.
    std::vector<std::unique_ptr<HIRExpr>> outputAddrs; ///< Output destination addresses.
    std::vector<std::string> inputConstraints; ///< Input constraint strings.
    std::vector<std::unique_ptr<HIRExpr>> inputs; ///< Input operand value expressions.
    std::vector<std::string> clobbers; ///< Clobber specifications.
};

/**
 * @brief Single ordered catch handler inside an HIRTryStmt.
 * @satisfies REQ-ARCH-HIR-01-L07
 * @satisfies REQ-CPP23-14-01-L08
 */
struct HIRCatchHandler {
    bool isCatchAll { false }; ///< True for catch(...).
    std::string rttiSym; ///< Matched exception _ZTI symbol, or empty for catch(...).
    bool hasLocal { false }; ///< True when catch clause binds a named variable.
    uint32_t localIndex { 0 }; ///< Local slot index receiving the optional caught value.
    bool catchByRef { false }; ///< True when catch parameter is a reference.
    bool catchIsStruct { false }; ///< True when catch parameter is a struct/class value.
    uint64_t catchSizeBytes { 0 }; ///< Byte size of caught value for struct copy.
    std::vector<std::unique_ptr<HIRStmt>> body; ///< Handler statements inside catch block.
};

/**
 * @brief Structured exception try/catch or RAII cleanup region in HIR.
 * @satisfies REQ-ARCH-HIR-01-L07
 * @satisfies REQ-CPP23-14-01-L08
 */
struct HIRTryStmt : HIRStmt {
    std::vector<std::unique_ptr<HIRStmt>> tryBody; ///< Protected statements inside try or cleanup region.
    std::vector<HIRCatchHandler> handlers; ///< Ordered catch handlers.
    bool isCleanupOnly { false }; ///< True for RAII unwind cleanup region without catch handlers.
    bool isNoexceptTerminate { false }; ///< True for a noexcept boundary calling the abort handler on unwind.
    std::vector<std::unique_ptr<HIRStmt>> cleanupBody; ///< Statements executed on unwind cleanup edge.
};

/**
 * @brief Nested block statement in HIR.
 * @satisfies REQ-ARCH-HIR-01-L07
 */
struct HIRBlockStmt : HIRStmt {
    std::vector<std::unique_ptr<HIRStmt>> stmts; ///< Ordered child statements.
};

/**
 * @brief Lowered function definition or external declaration in HIR.
 * @satisfies REQ-ARCH-HIR-01-L07
 */
struct HIRFunction {
    std::string sourceName; ///< Original C++ source name.
    std::string symbolName; ///< Mangled or extern "C" ELF symbol name.
    compiler::parse::TypeKind returnType { compiler::parse::TypeKind::Int32 }; ///< Legacy return type tag.
    /// Full C++23 return type.
    compiler::parse::Type returnRichType { compiler::parse::Type::fromTypeKind(compiler::parse::TypeKind::Int32) };
    std::vector<compiler::parse::TypeKind> paramTypes; ///< Ordered parameter type tags.
    std::vector<compiler::parse::Type> paramRichTypes; ///< Ordered full C++23 parameter types.
    std::vector<compiler::parse::TypeKind> localTypes; ///< Parameter and local variable types by slot.
    std::vector<compiler::parse::Type> localRichTypes; ///< Full types by local slot.
    std::vector<uint64_t> localSizes; ///< Byte size allocated for each local slot.
    bool hasBody { false }; ///< True when function body exists.
    bool isVariadic { false }; ///< True when function accepts C variadic arguments.
    bool hasSretParam { false }; ///< True when param 0 is a hidden sret output pointer.
    SysVAggregateABI returnABI; ///< SysV aggregate return classification.
    std::vector<SysVParamABI> paramABIs; ///< Ordered SysV parameter ABI descriptors.
    std::string comdatGroup; ///< Non-empty ELF SHT_GROUP COMDAT signature symbol.
    bool isWeak { false }; ///< True when emitted with STB_WEAK linkage.
    bool isLocal { false }; ///< True when emitted with STB_LOCAL internal linkage.
    bool isExplicitWeak { false }; ///< True when marked explicitly with __attribute__((weak)).
    bool isNoexcept { false }; ///< True when the noexcept boundary stops unwinding.
    /**
     * @brief True when marked with no_stack_protector to suppress stack canaries.
     * @satisfies REQ-ITAN-3.3.2-02-L02
     */
    bool noStackProtector { false };
    /**
     * @brief True when hidden symbol visibility (STV_HIDDEN) applies.
     * @satisfies REQ-ELF-4.3-02-L01
     */
    bool isHiddenVisibility { false };
    std::vector<std::unique_ptr<HIRStmt>> body; ///< Top-level body statements.
};

/**
 * @brief Complete lowered HIR translation unit.
 * @satisfies REQ-ARCH-HIR-01-L07
 */
struct HIRModule {
    std::vector<HIRGlobal> globals; ///< Global data and string literals.
    std::vector<HIRFunction> functions; ///< Lowered functions in module order.
    std::unordered_map<std::string, std::string> mangledSymbols; ///< Source-to-ELF symbol map.
    std::vector<std::string> weakUndefSymbols; ///< Undefined external symbols declared with weak linkage.
};

/**
 * @brief Lowers a semantically checked AST into HIR with ABI symbols.
 * @satisfies REQ-ARCH-HIR-01-L07
 */
class HIRLowerer {
public:
    /**
     * @brief Lower a TranslationUnit into an HIRModule.
     * @param tu Analysed AST translation unit.
     * @param abi ABI calculator for Itanium mangling and layout.
     * @return Lowered HIRModule.
     * @satisfies REQ-ARCH-HIR-01-L08
     */
    static HIRModule lower(const compiler::parse::TranslationUnit& tu, const ABIInfo& abi);
};

} // namespace compiler::hir
