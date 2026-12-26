/**
 * @file ABIInfo.hpp
 * @brief System V AMD64 ABI and Itanium C++ ABI layout, classification, and mangling rules.
 */
#pragma once

#include "compiler/parse/AST.hpp"
#include "compiler/target/TargetInfo.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace compiler::hir {

/**
 * @brief System V AMD64 parameter and eightbyte classification.
 * @satisfies REQ-SYSV-3.2.3-01-L01
 */
enum class SysVArgClass {
    Integer, ///< Passed in general-purpose integer registers.
    SSE, ///< Passed in XMM floating-point registers.
    X87, ///< Passed in x87 floating-point stack or memory.
    Memory, ///< Passed or returned through stack memory or hidden sret pointer.
    NoClass ///< Void or empty classification.
};

/**
 * @brief Itanium C++ ABI constructor and destructor entry-point variant.
 * @satisfies REQ-ITAN-2.5-01-L01
 */
enum class CtorDtorVariant {
    Complete, ///< Complete object variant (C1 / D1).
    Base, ///< Base object subobject variant (C2 / D2).
    Deleting ///< Deleting destructor variant (D0).
};

/**
 * @brief System V AMD64 classification result for an aggregate type.
 * @satisfies REQ-SYSV-3.2.3-01-L01
 */
struct SysVAggregateABI {
    bool isAggregate { false }; ///< True when the type is a struct, class, or union.
    bool isMemory { false }; ///< True when passed on stack or returned through hidden sret pointer.
    bool isNonTrivialForCalls { false }; ///< True when Itanium ABI requires passing by invisible reference.
    uint64_t sizeBytes { 0 }; ///< Storage size of the aggregate in bytes.
    uint64_t alignBytes { 1 }; ///< Alignment requirement in bytes.
    uint8_t eightbyteCount { 0 }; ///< Count of classified eightbytes (0, 1, or 2).
    SysVArgClass eightbytes[2] { SysVArgClass::NoClass, SysVArgClass::NoClass }; ///< Per-eightbyte register class.
};

/**
 * @brief System V AMD64 classification result for one function parameter.
 * @satisfies REQ-SYSV-3.2.3-01-L01
 */
struct SysVParamABI {
    SysVArgClass argClass { SysVArgClass::Integer }; ///< Scalar class when not an aggregate.
    bool isAggregate { false }; ///< True for trivially copyable struct/union passed by value.
    bool isMemory { false }; ///< True when passed on the caller stack.
    bool isNonTrivialForCalls { false }; ///< True when passed by invisible pointer in a GPR.
    uint64_t sizeBytes { 8 }; ///< Parameter value size in bytes.
    uint64_t alignBytes { 8 }; ///< Parameter alignment in bytes.
    uint8_t eightbyteCount { 1 }; ///< Number of register eightbytes when in registers.
    SysVArgClass eightbytes[2] { SysVArgClass::Integer, SysVArgClass::NoClass }; ///< Eightbyte classes.
};

/**
 * @brief Size and alignment of a lowered type in bytes.
 * @satisfies REQ-ITAN-2.5-01-L01
 */
struct TypeLayout {
    uint64_t sizeBytes { 0 }; ///< Storage size in bytes.
    uint64_t alignBytes { 1 }; ///< Alignment requirement in bytes.
};

/**
 * @brief Computes ABI layouts, SysV eightbyte classifications, and Itanium C++ mangled names.
 * @satisfies REQ-SYSV-3.2.3-01-L01
 * @satisfies REQ-ITAN-2.5-01-L01
 */
class ABIInfo {
public:
    /**
     * @brief Construct ABIInfo bound to a TargetInfo instance.
     * @param target Target ABI configuration.
     * @satisfies REQ-ITAN-2.5-01-L01
     */
    explicit ABIInfo(const compiler::target::TargetInfo& target);

    /**
     * @brief Return the active target configuration.
     * @return Reference to the active TargetInfo.
     * @satisfies REQ-ITAN-2.5-01-L01
     */
    const compiler::target::TargetInfo& target() const
    {
        return target_;
    }

    /**
     * @brief Check whether -fno-threadsafe-statics disables static-local guard acquisition.
     * @return True when static local guards use direct non-atomic byte flags.
     * @satisfies REQ-ITAN-3.3.2-01-L02
     */
    bool noThreadsafeStatics() const
    {
        return target_.noThreadsafeStatics;
    }

    /**
     * @brief Check whether -fno-builtin suppresses implicit C runtime builtin folding.
     * @return True when implicit standard library call synthesis is disabled.
     * @satisfies REQ-ITAN-3.3.2-01-L02
     */
    bool noBuiltin() const
    {
        return target_.noBuiltin;
    }

    /**
     * @brief Compute Itanium ABI size and alignment for a Phase 0 scalar type.
     * @param type Scalar type kind.
     * @return Byte size and alignment under LP64.
     * @satisfies REQ-ITAN-2.5-01-L01
     */
    TypeLayout computeItaniumLayout(compiler::parse::TypeKind type) const;

    /**
     * @brief Compute Itanium ABI size and alignment for a full Type.
     * @param type Full C++23 Type descriptor.
     * @return Byte size and alignment under LP64.
     * @satisfies REQ-ITAN-2.5-01-L01
     */
    TypeLayout computeItaniumLayout(const compiler::parse::Type& type) const;

    /**
     * @brief Compute Itanium ABI size and alignment for a canonical QualType.
     * @param type Canonical QualType descriptor.
     * @param types Owning TypeSystem arena.
     * @return Byte size and alignment under LP64.
     * @satisfies REQ-ITAN-2.5-01-L02
     */
    TypeLayout computeItaniumLayout(compiler::parse::QualType type, const compiler::parse::TypeSystem& types) const;

    /**
     * @brief Check if a record type is non-trivial for calls under Itanium C++ ABI §3.1.1.
     * @param sd Struct declaration to inspect.
     * @param tu Enclosing TranslationUnit for recursive base and field lookup.
     * @return True when passed and returned by invisible reference.
     * @satisfies REQ-ITAN-2.5-01-L02
     */
    bool isNonTrivialForCalls(const compiler::parse::StructDecl* sd, const compiler::parse::TranslationUnit* tu) const;

    /**
     * @brief Classify a struct or union under System V AMD64 ABI §3.2.3.
     * @param sd Struct declaration to classify.
     * @param tu Enclosing TranslationUnit for nested field and base lookup.
     * @return Eightbyte and memory classification descriptor.
     * @satisfies REQ-SYSV-3.2.3-01-L01
     */
    SysVAggregateABI classifySysVStruct(
        const compiler::parse::StructDecl* sd, const compiler::parse::TranslationUnit* tu) const;

    /**
     * @brief Classify any C++23 parameter or return Type under System V AMD64 ABI §3.2.3.
     * @param type Type descriptor to classify.
     * @param tu Enclosing TranslationUnit for record lookup.
     * @return Complete parameter ABI descriptor.
     * @satisfies REQ-SYSV-3.2.3-01-L01
     */
    SysVParamABI classifySysVType(const compiler::parse::Type& type, const compiler::parse::TranslationUnit* tu) const;

    /**
     * @brief Mangle one canonical QualType under Itanium C++ ABI rules.
     * @param type Canonical QualType descriptor.
     * @param types Owning TypeSystem arena.
     * @return Itanium-encoded type substring.
     * @satisfies REQ-ITAN-2.5-01-L02
     */
    std::string mangleCanonicalType(compiler::parse::QualType type, const compiler::parse::TypeSystem& types) const;

    /**
     * @brief Mangle a function name according to Itanium C++ ABI rules.
     * @param func Function declaration metadata.
     * @return Mangled ELF symbol name, or unmangled name for main and extern "C".
     * @satisfies REQ-ITAN-2.5-01-L02
     */
    std::string mangleItaniumSymbol(const compiler::parse::FunctionDecl& func) const;

    /**
     * @brief Mangle a constructor symbol (C1 or C2) under Itanium C++ ABI §5.1.4.
     * @param func Constructor declaration metadata.
     * @param variant Complete (C1) or Base (C2) constructor variant.
     * @return Mangled constructor ELF symbol name.
     * @satisfies REQ-ITAN-2.5-01-L02
     */
    std::string mangleCtorSymbol(const compiler::parse::FunctionDecl& func, CtorDtorVariant variant) const;

    /**
     * @brief Mangle a destructor symbol (D0, D1, or D2) under Itanium C++ ABI §5.1.4.
     * @param func Destructor declaration metadata.
     * @param variant Complete (D1), Base (D2), or Deleting (D0) destructor variant.
     * @return Mangled destructor ELF symbol name.
     * @satisfies REQ-ITAN-2.5-01-L02
     */
    std::string mangleDtorSymbol(const compiler::parse::FunctionDecl& func, CtorDtorVariant variant) const;

    /**
     * @brief Mangle a class virtual table symbol (_ZTV...) under Itanium C++ ABI §2.5.2.
     * @param qualifiedName Qualified struct or class name.
     * @return Mangled _ZTV symbol name.
     * @satisfies REQ-ITAN-2.5-01-L02
     */
    std::string mangleVtableSymbol(std::string_view qualifiedName) const;

    /**
     * @brief Mangle a class VTT symbol (_ZTT...) under Itanium C++ ABI §2.6.2.
     * @param qualifiedName Qualified struct or class name.
     * @return Mangled _ZTT symbol name.
     * @satisfies REQ-ITAN-2.5-01-L03
     */
    std::string mangleVttSymbol(std::string_view qualifiedName) const;

    /**
     * @brief Mangle a class RTTI type_info object symbol (_ZTI...) under Itanium C++ ABI §2.9.5.
     * @param qualifiedName Qualified struct or class name.
     * @return Mangled _ZTI symbol name.
     * @satisfies REQ-ITAN-2.5-01-L03
     */
    std::string mangleTypeInfoSymbol(std::string_view qualifiedName) const;

    /**
     * @brief Mangle a class RTTI type_info name string symbol (_ZTS...) under Itanium C++ ABI §2.9.5.
     * @param qualifiedName Qualified struct or class name.
     * @return Mangled _ZTS symbol name.
     * @satisfies REQ-ITAN-2.5-01-L03
     */
    std::string mangleTypeInfoNameSymbol(std::string_view qualifiedName) const;

    /**
     * @brief Mangle a non-virtual this-adjusting thunk (_ZTh...) under Itanium C++ ABI §5.1.4.
     * @param thisDelta Signed byte adjustment applied to this.
     * @param targetMangled Mangled target function symbol starting with _Z.
     * @return Mangled _ZTh symbol name.
     * @satisfies REQ-ITAN-2.5-01-L03
     */
    std::string mangleNonVirtualThunkSymbol(int64_t thisDelta, std::string_view targetMangled) const;

    /**
     * @brief Mangle a virtual-base this-adjusting thunk (_ZTv...) under Itanium C++ ABI §5.1.4.
     * @param thisDelta Signed static offset adjustment applied to this.
     * @param vcallOffset Signed vcall offset inside the virtual table.
     * @param targetMangled Mangled target function symbol starting with _Z.
     * @return Mangled _ZTv symbol name.
     * @satisfies REQ-ITAN-2.5-01-L03
     */
    std::string mangleVirtualThunkSymbol(int64_t thisDelta, int64_t vcallOffset, std::string_view targetMangled) const;

    /**
     * @brief Mangle a static local variable (_ZZ...E...) under Itanium C++ ABI §5.1.7.
     * @param func Enclosing function declaration.
     * @param varName Local variable identifier.
     * @param disambiguator Zero-based disambiguator for repeated local names.
     * @return Mangled static local ELF symbol name.
     * @satisfies REQ-ITAN-2.5-01-L03
     */
    std::string mangleStaticLocalSymbol(
        const compiler::parse::FunctionDecl& func, std::string_view varName, uint32_t disambiguator = 0) const;

    /**
     * @brief Mangle a static local guard variable (_ZGVZ...E...) under Itanium C++ ABI §5.1.7.
     * @param func Enclosing function declaration.
     * @param varName Local variable identifier.
     * @param disambiguator Zero-based disambiguator for repeated local names.
     * @return Mangled guard variable ELF symbol name.
     * @satisfies REQ-ITAN-2.5-01-L03
     */
    std::string mangleGuardSymbol(
        const compiler::parse::FunctionDecl& func, std::string_view varName, uint32_t disambiguator = 0) const;

    /**
     * @brief Classify a scalar parameter under the System V AMD64 ABI.
     * @param type Parameter type.
     * @return SysV parameter class.
     * @satisfies REQ-SYSV-3.2.3-01-L01
     */
    SysVArgClass classifySysVArg(compiler::parse::TypeKind type) const;

    /**
     * @brief Return the SysV integer argument register index (0..5) or -1 for stack.
     * @param paramIndex Zero-based parameter index.
     * @return Register slot index from 0 to 5, or -1 on stack.
     * @satisfies REQ-SYSV-3.2.3-01-L02
     */
    static int sysVParamRegisterIndex(size_t paramIndex);

    /**
     * @brief Return the SysV SSE argument register index (0..7) or -1 for stack.
     * @param fpIndex Zero-based floating-point parameter index.
     * @return Register slot index from 0 to 7, or -1 on stack.
     * @satisfies REQ-SYSV-3.2.3-01-L02
     */
    static int sysVFloatParamRegisterIndex(size_t fpIndex);

private:
    const compiler::target::TargetInfo& target_; ///< Active target configuration.
};

} // namespace compiler::hir
