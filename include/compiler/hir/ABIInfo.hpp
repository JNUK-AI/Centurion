/**
 * @file ABIInfo.hpp
 * @brief System V AMD64 ABI and Itanium C++ ABI layout and mangling rules.
 */
#pragma once

#include "compiler/parse/AST.hpp"
#include "compiler/target/TargetInfo.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace compiler {

/**
 * @brief System V AMD64 parameter classification.
 */
enum class SysVArgClass {
    Integer, ///< Passed in general-purpose integer registers.
    SSE, ///< Passed in XMM floating-point registers.
    NoClass ///< Void or empty classification.
};

/**
 * @brief Size and alignment of a lowered type in bytes.
 */
struct TypeLayout {
    uint64_t sizeBytes { 0 }; ///< Storage size in bytes.
    uint64_t alignBytes { 1 }; ///< Alignment requirement in bytes.
};

/**
 * @brief Computes ABI layouts, Itanium C++ mangled names, and SysV register slots.
 */
class ABIInfo {
public:
    /**
     * @brief Construct ABIInfo bound to a TargetInfo instance.
     * @param target Target ABI configuration.
     */
    explicit ABIInfo(const TargetInfo& target);

    /**
     * @brief Compute Itanium ABI size and alignment for a Phase 0 scalar type.
     * @param type Scalar type kind.
     * @return Byte size and alignment under LP64.
     */
    TypeLayout computeItaniumLayout(TypeKind type) const;

    /**
     * @brief Compute Itanium ABI size and alignment for a full Type.
     * @param type Full C++23 Type descriptor.
     * @return Byte size and alignment under LP64.
     */
    TypeLayout computeItaniumLayout(const Type& type) const;

    /**
     * @brief Compute Itanium ABI size and alignment for a canonical QualType.
     * @param type Canonical QualType descriptor.
     * @param types Owning TypeSystem arena.
     * @return Byte size and alignment under LP64.
     */
    TypeLayout computeItaniumLayout(QualType type, const TypeSystem& types) const;

    /**
     * @brief Mangle one canonical QualType under Itanium C++ ABI rules.
     * @param type Canonical QualType descriptor.
     * @param types Owning TypeSystem arena.
     * @return Itanium-encoded type substring.
     */
    std::string mangleCanonicalType(QualType type, const TypeSystem& types) const;

    /**
     * @brief Mangle a function name according to Itanium C++ ABI rules.
     * @param func Function declaration metadata.
     * @return Mangled ELF symbol name, or unmangled name for main and extern "C".
     */
    std::string mangleItaniumSymbol(const FunctionDecl& func) const;

    /**
     * @brief Mangle a class virtual table symbol (_ZTV...) under Itanium C++ ABI §2.5.2.
     * @param qualifiedName Qualified struct or class name.
     * @return Mangled _ZTV symbol name.
     */
    std::string mangleVtableSymbol(std::string_view qualifiedName) const;

    /**
     * @brief Mangle a class RTTI type_info object symbol (_ZTI...) under Itanium C++ ABI §2.9.5.
     * @param qualifiedName Qualified struct or class name.
     * @return Mangled _ZTI symbol name.
     */
    std::string mangleTypeInfoSymbol(std::string_view qualifiedName) const;

    /**
     * @brief Mangle a class RTTI type_info name string symbol (_ZTS...) under Itanium C++ ABI §2.9.5.
     * @param qualifiedName Qualified struct or class name.
     * @return Mangled _ZTS symbol name.
     */
    std::string mangleTypeInfoNameSymbol(std::string_view qualifiedName) const;

    /**
     * @brief Classify a scalar parameter under the System V AMD64 ABI.
     * @param type Parameter type.
     * @return SysV parameter class.
     */
    SysVArgClass classifySysVArg(TypeKind type) const;

    /**
     * @brief Return the SysV integer argument register index (0..5) or -1 for stack.
     * @param paramIndex Zero-based parameter index.
     * @return Register slot index from 0 to 5, or -1 if passed on stack.
     */
    static int sysVParamRegisterIndex(size_t paramIndex);

    /**
     * @brief Return the SysV SSE argument register index (0..7) or -1 for stack.
     * @param fpIndex Zero-based floating-point parameter index.
     * @return Register slot index from 0 to 7, or -1 if passed on stack.
     */
    static int sysVFloatParamRegisterIndex(size_t fpIndex);

private:
    const TargetInfo& target_; ///< Active target configuration.
};

} // namespace compiler
