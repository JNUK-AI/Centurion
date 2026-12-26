/**
 * @file ABIInfo.cpp
 * @brief System V AMD64 ABI layout, classification, and ABIInfo public entry points.
 */
#include "ABIInfoInternal.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <limits>
#include <type_traits>
#include <unordered_map>

namespace compiler::hir {
/// @cond INTERNAL
namespace {

struct ClassifyWorkItem {
    compiler::parse::Type type;
    uint64_t byteOffset { 0u };
    bool isBitfield { false };
};

/**
 * @brief Find a StructDecl by qualified or unqualified name in a TranslationUnit.
 * @param tu TranslationUnit to search, or nullptr.
 * @param name Qualified or unqualified struct name.
 * @return Matching StructDecl pointer, or nullptr.
 */
const compiler::parse::StructDecl* findStructInTU(const compiler::parse::TranslationUnit* tu, std::string_view name)
{
    if ((tu == nullptr) || name.empty()) {
        return nullptr;
    }
    // [ISO/IEC 14882:2024 §6.2] Prefer complete struct definition over earlier forward declaration.
    const compiler::parse::StructDecl* fallback = nullptr;
    for (const compiler::parse::StructDecl* sd : tu->structs) {
        if ((sd != nullptr) && ((sd->qualifiedName == name) || (sd->name == name))) {
            if (!sd->isForwardDecl) {
                return sd;
            }
            if (fallback == nullptr) {
                fallback = sd;
            }
        }
    }
    return fallback;
}

/**
 * @brief Merge two SysV AMD64 eightbyte classes according to SysV ABI §3.2.3.
 * @param first First eightbyte class.
 * @param second Second eightbyte class.
 * @return Merged SysVArgClass.
 */
SysVArgClass mergeSysVClass(SysVArgClass first, SysVArgClass second)
{
    if (first == second) {
        return first;
    }
    if (first == SysVArgClass::NoClass) {
        return second;
    }
    if (second == SysVArgClass::NoClass) {
        return first;
    }
    if ((first == SysVArgClass::Memory) || (second == SysVArgClass::Memory)) {
        return SysVArgClass::Memory;
    }
    if ((first == SysVArgClass::Integer) || (second == SysVArgClass::Integer)) {
        return SysVArgClass::Integer;
    }
    if ((first == SysVArgClass::X87) || (second == SysVArgClass::X87)) {
        return SysVArgClass::X87;
    }
    return SysVArgClass::SSE;
}

bool isPointerLikeType(const compiler::parse::Type& type)
{
    return type.isPointer() || type.isReference || (type.base == compiler::parse::BaseTypeKind::NullPtr)
        || (type.base == compiler::parse::BaseTypeKind::Function)
        || (type.base == compiler::parse::BaseTypeKind::MemberPointer);
}

bool markEightbyteRange(uint64_t byteOffset, uint64_t sizeBytes, SysVArgClass cls, SysVArgClass ebClasses[2])
{
    if (sizeBytes == 0u) {
        return true;
    }
    const uint64_t span = sizeBytes - 1u;
    if (byteOffset > (std::numeric_limits<uint64_t>::max() - span)) {
        return false;
    }
    const size_t startEb = static_cast<size_t>(byteOffset / 8u);
    const size_t endEb   = static_cast<size_t>((byteOffset + span) / 8u);
    if (endEb >= 2u) {
        return false;
    }
    for (size_t eb = startEb; eb <= endEb; ++eb) {
        ebClasses[eb] = mergeSysVClass(ebClasses[eb], cls);
    }
    return true;
}

void pushFieldRange(const compiler::parse::StructDecl* sd, uint64_t baseOffset, std::vector<ClassifyWorkItem>& work)
{
    const size_t startIdx = sd->ownFieldStartIndex;
    const size_t endIdx   = std::min(sd->ownFieldEndIndex, sd->fields.size());
    for (size_t fi = endIdx; fi > startIdx; --fi) {
        const compiler::parse::StructField& field = sd->fields[fi - 1u];
        ClassifyWorkItem item {};
        item.type       = field.type;
        item.byteOffset = baseOffset + field.offsetBytes;
        item.isBitfield = field.isBitfield;
        work.push_back(item);
    }
}

void pushArrayWorkItems(
    const ClassifyWorkItem& item, const compiler::parse::TranslationUnit* tu, std::vector<ClassifyWorkItem>& work)
{
    compiler::parse::Type elem = item.type;
    elem.arrayLength           = 0;
    uint64_t elemSz            = 1u;
    if ((elem.base == compiler::parse::BaseTypeKind::Struct) && (!elem.isPointer()) && (!elem.isReference)) {
        const compiler::parse::StructDecl* elemSd = findStructInTU(tu, elem.structName);
        elemSz = (elemSd != nullptr) ? std::max<uint64_t>(1u, elemSd->sizeBytes) : 1u;
    } else {
        elemSz = std::max<uint64_t>(1u, elem.scalarSizeBytes());
    }
    for (uint64_t idx = item.type.arrayLength; idx > 0u; --idx) {
        ClassifyWorkItem next {};
        next.type       = elem;
        next.byteOffset = item.byteOffset + ((idx - 1u) * elemSz);
        next.isBitfield = false;
        work.push_back(next);
    }
}

bool pushStructWorkItems(const ClassifyWorkItem& item, const compiler::parse::TranslationUnit* tu,
    SysVArgClass ebClasses[2], std::vector<ClassifyWorkItem>& work)
{
    const compiler::parse::StructDecl* sd = findStructInTU(tu, item.type.structName);
    if (sd == nullptr) {
        const size_t ebIdx = static_cast<size_t>(item.byteOffset / 8u);
        if (ebIdx >= 2u) {
            return false;
        }
        ebClasses[ebIdx] = mergeSysVClass(ebClasses[ebIdx], SysVArgClass::Integer);
        return true;
    }
    if ((sd->ownFieldStartIndex == 0u) && (sd->ownFieldEndIndex == 0u)) {
        for (size_t fi = sd->fields.size(); fi > 0u; --fi) {
            const compiler::parse::StructField& field = sd->fields[fi - 1u];
            ClassifyWorkItem next {};
            next.type       = field.type;
            next.byteOffset = item.byteOffset + field.offsetBytes;
            next.isBitfield = field.isBitfield;
            work.push_back(next);
        }
    }
    pushFieldRange(sd, item.byteOffset, work);
    for (size_t bi = sd->baseSubobjects.size(); bi > 0u; --bi) {
        const compiler::parse::BaseSubobjectInfo& base = sd->baseSubobjects[bi - 1u];
        const compiler::parse::StructDecl* bSd         = findStructInTU(tu, base.baseQualifiedName);
        if (bSd != nullptr) {
            pushFieldRange(bSd, item.byteOffset + base.offsetBytes, work);
        }
    }
    return true;
}

bool classifyScalarItem(const ClassifyWorkItem& item, SysVArgClass ebClasses[2])
{
    const uint64_t sz    = std::max<uint64_t>(1u, item.type.scalarSizeBytes());
    const uint64_t align = std::max<uint64_t>(1u, item.type.scalarAlignBytes());
    if ((!item.isBitfield) && (align > 1u) && ((item.byteOffset % align) != 0u)) {
        // [SysV AMD64 ABI §3.2.3] Unaligned fields force MEMORY classification.
        return false;
    }
    SysVArgClass cls = SysVArgClass::Integer;
    if ((item.type.base == compiler::parse::BaseTypeKind::Float32)
        || (item.type.base == compiler::parse::BaseTypeKind::Float64)) {
        cls = SysVArgClass::SSE;
    } else if (item.type.base == compiler::parse::BaseTypeKind::LongDouble) {
        cls = SysVArgClass::X87;
    } else if (item.type.base == compiler::parse::BaseTypeKind::Void) {
        cls = SysVArgClass::NoClass;
    } else {
        // Remaining fundamental scalar types classify as INTEGER.
    }
    return markEightbyteRange(item.byteOffset, sz, cls, ebClasses);
}

/**
 * @brief Accumulate SysV eightbyte classes across scalar and aggregate fields iteratively.
 * @param type Root aggregate or field Type.
 * @param byteOffset Byte offset relative to the outermost aggregate.
 * @param tu Enclosing TranslationUnit for nested struct lookup.
 * @param ebClasses Two-element array of accumulated eightbyte classes.
 * @return False if classification falls back to Memory immediately.
 */
bool classifyFieldsIterative(const compiler::parse::Type& type, uint64_t byteOffset,
    const compiler::parse::TranslationUnit* tu, SysVArgClass ebClasses[2])
{
    std::vector<ClassifyWorkItem> work;
    ClassifyWorkItem root {};
    root.type       = type;
    root.byteOffset = byteOffset;
    root.isBitfield = false;
    work.push_back(root);
    while (!work.empty()) {
        const ClassifyWorkItem item = work.back();
        work.pop_back();
        if (isPointerLikeType(item.type)) {
            if ((!item.isBitfield) && ((item.byteOffset % 8u) != 0u)) {
                return false;
            }
            if (!markEightbyteRange(item.byteOffset, 8u, SysVArgClass::Integer, ebClasses)) {
                return false;
            }
        } else if (item.type.isArray()) {
            pushArrayWorkItems(item, tu, work);
        } else if (item.type.base == compiler::parse::BaseTypeKind::Struct) {
            if (!pushStructWorkItems(item, tu, ebClasses, work)) {
                return false;
            }
        } else if (!classifyScalarItem(item, ebClasses)) {
            return false;
        } else {
            // Item classified into ebClasses without overflow.
        }
    }
    return true;
}

bool hasDirectNonTrivialFlags(const compiler::parse::StructDecl* sd)
{
    return sd->isPolymorphic || (!sd->virtualBases.empty()) || sd->hasUserDeclaredCopyCtor
        || sd->hasUserDeclaredMoveCtor || sd->hasUserDeclaredDtor;
}

SysVParamABI makeScalarParamABI(SysVArgClass cls, uint64_t sizeBytes, uint64_t alignBytes)
{
    SysVParamABI out;
    out.argClass       = cls;
    out.sizeBytes      = sizeBytes;
    out.alignBytes     = alignBytes;
    out.eightbyteCount = static_cast<uint8_t>((cls == SysVArgClass::NoClass) ? 0u : 1u);
    out.eightbytes[0]  = cls;
    return out;
}

SysVParamABI makeStructParamABI(const SysVAggregateABI& agg)
{
    SysVParamABI out;
    out.isAggregate          = true;
    out.isMemory             = agg.isMemory;
    out.isNonTrivialForCalls = agg.isNonTrivialForCalls;
    out.sizeBytes            = agg.sizeBytes;
    out.alignBytes           = agg.alignBytes;
    out.eightbyteCount       = agg.eightbyteCount;
    out.eightbytes[0]        = agg.eightbytes[0];
    out.eightbytes[1]        = agg.eightbytes[1];
    out.argClass             = agg.isMemory ? SysVArgClass::Memory : agg.eightbytes[0];
    return out;
}

} // namespace
/// @endcond

ABIInfo::ABIInfo(const compiler::target::TargetInfo& target)
    : target_(target)
{
}

TypeLayout ABIInfo::computeItaniumLayout(compiler::parse::TypeKind type) const
{
    // [SysV AMD64 ABI §3.1.2] LP64 fundamental type sizes and alignments.
    switch (type) {
    case compiler::parse::TypeKind::Void:
        return TypeLayout { 0, 1 };
    case compiler::parse::TypeKind::Bool:
        return TypeLayout { target_.layout.boolSizeBytes, target_.layout.boolAlignBytes };
    case compiler::parse::TypeKind::Int32:
        return TypeLayout { target_.layout.intSizeBytes, target_.layout.intAlignBytes };
    case compiler::parse::TypeKind::Int64:
        return TypeLayout { target_.layout.longSizeBytes, target_.layout.longAlignBytes };
    case compiler::parse::TypeKind::Float32:
        return TypeLayout { 4, 4 };
    case compiler::parse::TypeKind::Float64:
        return TypeLayout { 8, 8 };
    default:
        break;
    }
    return TypeLayout {};
}

TypeLayout ABIInfo::computeItaniumLayout(const compiler::parse::Type& type) const
{
    (void)target_;
    return TypeLayout { type.scalarSizeBytes(), type.scalarAlignBytes() };
}

TypeLayout ABIInfo::computeItaniumLayout(compiler::parse::QualType type, const compiler::parse::TypeSystem& types) const
{
    (void)target_;
    const std::pair<uint64_t, uint64_t> layout = types.scalarSizeAndAlign(type);
    return TypeLayout { layout.first, layout.second };
}

bool ABIInfo::isNonTrivialForCalls(
    const compiler::parse::StructDecl* sd, const compiler::parse::TranslationUnit* tu) const
{
    (void)target_;
    if (sd == nullptr) {
        return false;
    }
    // [Itanium C++ ABI §3.1.1] Non-trivial copy/move/dtor, virtual bases, or vptrs require invisible reference.
    std::vector<const compiler::parse::StructDecl*> work;
    work.push_back(sd);
    while (!work.empty()) {
        const compiler::parse::StructDecl* cur = work.back();
        work.pop_back();
        if (hasDirectNonTrivialFlags(cur)) {
            return true;
        }
        for (const compiler::parse::BaseSubobjectInfo& base : cur->baseSubobjects) {
            const compiler::parse::StructDecl* bSd = findStructInTU(tu, base.baseQualifiedName);
            if (bSd != nullptr) {
                work.push_back(bSd);
            }
        }
        for (const compiler::parse::StructField& field : cur->fields) {
            if ((!field.type.isPointer()) && (!field.type.isReference)
                && (field.type.base == compiler::parse::BaseTypeKind::Struct)) {
                const compiler::parse::StructDecl* fSd = findStructInTU(tu, field.type.structName);
                if (fSd != nullptr) {
                    work.push_back(fSd);
                }
            }
        }
    }
    return false;
}

SysVAggregateABI ABIInfo::classifySysVStruct(
    const compiler::parse::StructDecl* sd, const compiler::parse::TranslationUnit* tu) const
{
    (void)target_;
    SysVAggregateABI res;
    if (sd == nullptr) {
        return res;
    }
    res.isAggregate          = true;
    res.sizeBytes            = std::max<uint64_t>(1u, sd->sizeBytes);
    res.alignBytes           = std::max<uint64_t>(1u, sd->alignBytes);
    res.isNonTrivialForCalls = isNonTrivialForCalls(sd, tu);

    // [SysV AMD64 ABI §3.2.3] Aggregates > 16 bytes or non-trivial for calls pass/return in MEMORY.
    if (res.isNonTrivialForCalls || (res.sizeBytes > 16u)) {
        res.isMemory       = true;
        res.eightbyteCount = 0;
        res.eightbytes[0]  = SysVArgClass::Memory;
        res.eightbytes[1]  = SysVArgClass::Memory;
        return res;
    }

    compiler::parse::Type wrapT {};
    wrapT.base       = compiler::parse::BaseTypeKind::Struct;
    wrapT.structName = sd->qualifiedName.empty() ? sd->name : sd->qualifiedName;
    SysVArgClass ebs[2] { SysVArgClass::NoClass, SysVArgClass::NoClass };
    if (!classifyFieldsIterative(wrapT, 0u, tu, ebs)) {
        res.isMemory       = true;
        res.eightbyteCount = 0;
        res.eightbytes[0]  = SysVArgClass::Memory;
        return res;
    }

    res.eightbytes[0] = ebs[0];
    res.eightbytes[1] = ebs[1];
    if (ebs[1] != SysVArgClass::NoClass) {
        res.eightbyteCount = 2;
    } else if (ebs[0] != SysVArgClass::NoClass) {
        res.eightbyteCount = 1;
    } else {
        res.eightbyteCount = 1;
        res.eightbytes[0]  = SysVArgClass::Integer;
    }
    return res;
}

SysVParamABI ABIInfo::classifySysVType(
    const compiler::parse::Type& type, const compiler::parse::TranslationUnit* tu) const
{
    if (isPointerLikeType(type) || type.isArray()) {
        return makeScalarParamABI(SysVArgClass::Integer, 8u, 8u);
    }
    if (type.base == compiler::parse::BaseTypeKind::Struct) {
        const compiler::parse::StructDecl* sd = findStructInTU(tu, type.structName);
        return (sd == nullptr) ? SysVParamABI {} : makeStructParamABI(classifySysVStruct(sd, tu));
    }
    if (type.base == compiler::parse::BaseTypeKind::Void) {
        return makeScalarParamABI(SysVArgClass::NoClass, 0u, 1u);
    }
    if ((type.base == compiler::parse::BaseTypeKind::Float32)
        || (type.base == compiler::parse::BaseTypeKind::Float64)) {
        return makeScalarParamABI(SysVArgClass::SSE, type.scalarSizeBytes(), type.scalarAlignBytes());
    }
    if (type.base == compiler::parse::BaseTypeKind::LongDouble) {
        SysVParamABI out   = makeScalarParamABI(SysVArgClass::X87, 16u, 16u);
        out.eightbyteCount = 2u;
        out.eightbytes[1]  = SysVArgClass::X87;
        return out;
    }
    return makeScalarParamABI(SysVArgClass::Integer, type.scalarSizeBytes(), type.scalarAlignBytes());
}

std::string ABIInfo::mangleVtableSymbol(std::string_view qualifiedName) const
{
    (void)target_;
    // [Itanium C++ ABI §5.1.4] Virtual table object symbol prefix _ZTV.
    return "_ZTV" + detail::encodeItaniumQualifiedName(qualifiedName);
}

std::string ABIInfo::mangleVttSymbol(std::string_view qualifiedName) const
{
    (void)target_;
    // [Itanium C++ ABI §2.6.2] Construction virtual table table symbol prefix _ZTT.
    return "_ZTT" + detail::encodeItaniumQualifiedName(qualifiedName);
}

std::string ABIInfo::mangleTypeInfoSymbol(std::string_view qualifiedName) const
{
    (void)target_;
    // [Itanium C++ ABI §5.1.4] Typeinfo object symbol prefix _ZTI.
    return "_ZTI" + detail::encodeItaniumQualifiedName(qualifiedName);
}

std::string ABIInfo::mangleTypeInfoNameSymbol(std::string_view qualifiedName) const
{
    (void)target_;
    // [Itanium C++ ABI §5.1.4] Typeinfo NTBS name symbol prefix _ZTS.
    return "_ZTS" + detail::encodeItaniumQualifiedName(qualifiedName);
}

std::string ABIInfo::mangleNonVirtualThunkSymbol(int64_t thisDelta, std::string_view targetMangled) const
{
    (void)target_;
    if (targetMangled.rfind("_Z", 0) == 0) {
        targetMangled.remove_prefix(2);
    }
    const uint64_t absDelta = static_cast<uint64_t>(thisDelta < 0 ? -thisDelta : thisDelta);
    return "_ZTh" + std::string(thisDelta < 0 ? "n" : "") + std::to_string(absDelta) + "_" + std::string(targetMangled);
}

std::string ABIInfo::mangleVirtualThunkSymbol(
    int64_t thisDelta, int64_t vcallOffset, std::string_view targetMangled) const
{
    (void)target_;
    if (targetMangled.rfind("_Z", 0) == 0) {
        targetMangled.remove_prefix(2);
    }
    const uint64_t absThis  = static_cast<uint64_t>(thisDelta < 0 ? -thisDelta : thisDelta);
    const uint64_t absVcall = static_cast<uint64_t>(vcallOffset < 0 ? -vcallOffset : vcallOffset);
    return "_ZTv" + std::string(thisDelta < 0 ? "n" : "") + std::to_string(absThis) + "_"
        + std::string(vcallOffset < 0 ? "n" : "") + std::to_string(absVcall) + "_" + std::string(targetMangled);
}

std::string ABIInfo::mangleStaticLocalSymbol(
    const compiler::parse::FunctionDecl& func, std::string_view varName, uint32_t disambiguator) const
{
    std::string fnMangled = mangleItaniumSymbol(func);
    if (fnMangled.rfind("_Z", 0) == 0) {
        fnMangled.erase(0, 2);
    }
    std::string out = "_ZZ" + fnMangled + "E" + std::to_string(varName.size()) + std::string(varName);
    if (disambiguator > 0u) {
        out.push_back('_');
        out.append(std::to_string(disambiguator - 1u));
    }
    return out;
}

std::string ABIInfo::mangleGuardSymbol(
    const compiler::parse::FunctionDecl& func, std::string_view varName, uint32_t disambiguator) const
{
    std::string fnMangled = mangleItaniumSymbol(func);
    if (fnMangled.rfind("_Z", 0) == 0) {
        fnMangled.erase(0, 2);
    }
    std::string out = "_ZGVZ" + fnMangled + "E" + std::to_string(varName.size()) + std::string(varName);
    if (disambiguator > 0u) {
        out.push_back('_');
        out.append(std::to_string(disambiguator - 1u));
    }
    return out;
}

SysVArgClass ABIInfo::classifySysVArg(compiler::parse::TypeKind type) const
{
    (void)target_;
    if (type == compiler::parse::TypeKind::Void) {
        return SysVArgClass::NoClass;
    }
    if ((type == compiler::parse::TypeKind::Float32) || (type == compiler::parse::TypeKind::Float64)) {
        // [SysV AMD64 ABI §3.2.3] Scalar float and double types classify as SSE.
        return SysVArgClass::SSE;
    }
    // [SysV AMD64 ABI §3.2.3] Scalar integral and boolean types classify as INTEGER.
    return SysVArgClass::Integer;
}

int ABIInfo::sysVParamRegisterIndex(size_t paramIndex)
{
    // [SysV AMD64 ABI §3.2.3] First 6 integer arguments pass in RDI, RSI, RDX, RCX, R8, R9.
    if (paramIndex < 6) {
        return static_cast<int>(paramIndex);
    }
    return -1;
}

int ABIInfo::sysVFloatParamRegisterIndex(size_t fpIndex)
{
    // [SysV AMD64 ABI §3.2.3] First 8 floating-point arguments pass in XMM0 through XMM7.
    if (fpIndex < 8) {
        return static_cast<int>(fpIndex);
    }
    return -1;
}

} // namespace compiler::hir
