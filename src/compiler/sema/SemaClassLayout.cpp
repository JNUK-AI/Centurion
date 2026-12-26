/**
 * @file SemaClassLayout.cpp
 * @brief Itanium ABI non-virtual/virtual base placement, bitfield packing, and flattened field layout.
 */
#include "SemaClassInternal.hpp"

#include <algorithm>
#include <unordered_set>

namespace compiler::sema {

namespace {
struct SemaClassLayoutTag { };

/**
 * @brief Align an unsigned byte offset upward to an alignment boundary.
 * @param value Raw byte offset or size.
 * @param align Power-of-two alignment requirement.
 * @return Aligned byte offset.
 */
uint64_t alignUp(uint64_t value, uint64_t align)
{
    if (align <= 1u) {
        return value;
    }
    const uint64_t quot = (value / align) + (((value % align) != 0u) ? 1u : 0u);
    return quot * align;
}

/**
 * @brief Check if placing an empty subobject of typeName at offset conflicts with an earlier subobject.
 * @param occupied Recorded empty subobject placements inside the enclosing class.
 * @param typeName Candidate empty class qualified name.
 * @param offset Proposed byte offset inside the enclosing class.
 * @return True when the same empty type already occupies offset.
 */
bool hasEmptyOffsetConflict(
    const std::vector<std::pair<std::string, uint64_t>>& occupied, const std::string& typeName, uint64_t offset)
{
    for (const auto& [existingType, existingOff] : occupied) {
        if ((existingOff == offset) && (existingType == typeName)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Record empty subobject placements of a nested struct placed at baseOffset.
 * @param baseSd Nested struct declaration placed at baseOffset.
 * @param baseOffset Offset of baseSd inside the parent struct.
 * @param occupied Target empty placement list of the parent struct.
 */
void recordEmptySubobjectPlacements(const compiler::parse::StructDecl* baseSd, uint64_t baseOffset,
    std::vector<std::pair<std::string, uint64_t>>& occupied)
{
    if (baseSd == nullptr) {
        return;
    }
    if (baseSd->isEmpty) {
        occupied.emplace_back(baseSd->qualifiedName, baseOffset);
    }
    for (const compiler::parse::BaseSubobjectInfo& sub : baseSd->baseSubobjects) {
        if (sub.isEmpty) {
            occupied.emplace_back(sub.baseQualifiedName, baseOffset + sub.offsetBytes);
        }
    }
}

/**
 * @brief Return true when a class's direct base offset matches directParentName.
 * @param sd Derived class declaration.
 * @param baseName Qualified name of direct base.
 * @return Recorded direct base offset in bytes.
 */
uint64_t findDirectBaseOffset(const compiler::parse::StructDecl* sd, const std::string& baseName)
{
    for (const compiler::parse::BaseSubobjectInfo& sub : sd->baseSubobjects) {
        if ((sub.baseQualifiedName == baseName) && (sub.directParentName == sd->qualifiedName)) {
            return sub.offsetBytes;
        }
    }
    return 0u;
}

/**
 * @brief Copy a non-virtual or virtual base's fields shifted by offsetBytes and combined access.
 * @param bSd Source base struct declaration.
 * @param offsetBytes Byte offset inside the derived class.
 * @param edgeAccess Access specifier of the inheritance edge.
 * @param outFlattened Target flattened field list.
 */
void appendShiftedBaseFields(const compiler::parse::StructDecl* bSd, uint64_t offsetBytes,
    compiler::parse::AccessSpecifier edgeAccess, std::vector<compiler::parse::StructField>& outFlattened)
{
    const size_t limit = std::min(bSd->ownFieldEndIndex, bSd->fields.size());
    for (size_t fi = 0u; fi < limit; ++fi) {
        compiler::parse::StructField bf = bSd->fields[fi];
        bf.offsetBytes += offsetBytes;
        bf.access = combineAccess(edgeAccess, bf.access);
        outFlattened.push_back(std::move(bf));
    }
}
} // namespace

/// @cond INTERNAL
template <typename Tag> struct SemaAccess;

template <> struct SemaAccess<SemaClassLayoutTag> {
    /**
     * @brief Append propagated nested base subobjects and the direct base subobject into sd.
     */
    static void appendBaseSubobjects(const Sema& self, compiler::parse::StructDecl* sd, const BasePlacement& place)
    {
        const compiler::parse::StructDecl* bSd = place.baseSd;
        for (const compiler::parse::BaseSubobjectInfo& sub : bSd->baseSubobjects) {
            compiler::parse::BaseSubobjectInfo propagated = sub;
            propagated.directParentName                   = bSd->qualifiedName;
            propagated.offsetBytes += place.offsetBytes;
            propagated.effectiveAccess = combineAccess(place.access, sub.effectiveAccess);
            propagated.isPrimary       = place.isPrimary && sub.isPrimary;
            if (sub.vptrIndex >= 0) {
                if (propagated.isPrimary) {
                    propagated.vptrIndex = 0;
                } else {
                    const std::vector<compiler::parse::FunctionDecl*>& srcVtbl = (sub.vptrIndex == 0)
                        ? bSd->vtableMethods
                        : bSd->secondaryVtables[static_cast<size_t>(sub.vptrIndex - 1)];
                    sd->secondaryVtables.push_back(classBuildSecondaryTable(self, sd, srcVtbl));
                    propagated.vptrIndex = static_cast<int32_t>(sd->secondaryVtables.size());
                }
            }
            sd->baseSubobjects.push_back(std::move(propagated));
        }

        compiler::parse::BaseSubobjectInfo directInfo;
        directInfo.baseQualifiedName = bSd->qualifiedName;
        directInfo.directParentName  = sd->qualifiedName;
        directInfo.offsetBytes       = place.offsetBytes;
        directInfo.sizeBytes         = bSd->nvSizeBytes > 0u ? bSd->nvSizeBytes : bSd->sizeBytes;
        directInfo.alignBytes        = bSd->nvAlignBytes;
        directInfo.effectiveAccess   = place.access;
        directInfo.isVirtual         = false;
        directInfo.isPrimary         = place.isPrimary;
        directInfo.isEmpty           = bSd->isEmpty;
        if (bSd->isPolymorphic || !bSd->virtualBases.empty()) {
            if (place.isPrimary) {
                directInfo.vptrIndex = 0;
            } else {
                sd->secondaryVtables.push_back(classBuildSecondaryTable(self, sd, bSd->vtableMethods));
                directInfo.vptrIndex = static_cast<int32_t>(sd->secondaryVtables.size());
            }
        }
        sd->baseSubobjects.push_back(std::move(directInfo));
    }

    /**
     * @brief Place the primary base (or standalone vptr) and remaining non-virtual bases with EBO.
     */
    static void placeNonVirtualBases(
        const Sema& self, compiler::parse::StructDecl* sd, int64_t primaryBaseIdx, bool hasVptr, StructLayoutState& st)
    {
        if (primaryBaseIdx >= 0) {
            const size_t pIdx                        = static_cast<size_t>(primaryBaseIdx);
            const compiler::parse::StructDecl* pBase = self.structs_.at(sd->bases[pIdx].baseName);
            BasePlacement place {};
            place.baseSd      = pBase;
            place.offsetBytes = 0u;
            place.access      = sd->bases[pIdx].access;
            place.isPrimary   = true;
            appendBaseSubobjects(self, sd, place);
            recordEmptySubobjectPlacements(pBase, 0u, st.occupiedEmptyOffsets);
            st.offset   = pBase->isPodForLayout ? pBase->nvSizeBytes : pBase->dataSizeBytes;
            st.dataSize = pBase->dataSizeBytes;
            st.maxAlign = std::max(st.maxAlign, pBase->nvAlignBytes);
        } else if (hasVptr) {
            st.offset   = 8u;
            st.dataSize = 8u;
            st.maxAlign = 8u;
        } else {
            // Non-polymorphic classes without a primary base start at offset zero.
        }
        for (size_t i = 0u; i < sd->bases.size(); ++i) {
            if ((static_cast<int64_t>(i) == primaryBaseIdx) || sd->bases[i].isVirtual) {
                continue;
            }
            placeOneNonVirtualBase(self, sd, sd->bases[i], st);
        }
    }

    /**
     * @brief Compute non-conflicting EBO offset and append one non-primary non-virtual base.
     */
    static void placeOneNonVirtualBase(const Sema& self, compiler::parse::StructDecl* sd,
        const compiler::parse::BaseClassSpec& bs, StructLayoutState& st)
    {
        const compiler::parse::StructDecl* bSd = self.structs_.at(bs.baseName);
        const uint64_t bAlign                  = std::max<uint64_t>(1u, bSd->nvAlignBytes);
        const uint64_t bSize                   = bSd->nvSizeBytes > 0u ? bSd->nvSizeBytes : bSd->sizeBytes;
        const uint64_t bData                   = bSd->dataSizeBytes;
        uint64_t chosenOff                     = 0u;
        if (bSd->isEmpty) {
            while (hasEmptyOffsetConflict(st.occupiedEmptyOffsets, bSd->qualifiedName, chosenOff)) {
                chosenOff += bAlign;
            }
            if (chosenOff >= st.offset) {
                st.dataSize = std::max(st.dataSize, chosenOff + 1u);
            }
        } else {
            chosenOff   = sd->isPacked ? st.offset : alignUp(st.offset, bAlign);
            chosenOff   = resolveNonEmptyBaseOffset(bSd, chosenOff, bAlign, st.occupiedEmptyOffsets);
            st.offset   = chosenOff + (bSd->isPodForLayout ? bSize : bData);
            st.dataSize = std::max(st.dataSize, chosenOff + bData);
            st.maxAlign = std::max(st.maxAlign, bAlign);
        }
        BasePlacement place {};
        place.baseSd      = bSd;
        place.offsetBytes = chosenOff;
        place.access      = bs.access;
        place.isPrimary   = false;
        appendBaseSubobjects(self, sd, place);
        recordEmptySubobjectPlacements(bSd, chosenOff, st.occupiedEmptyOffsets);
    }

    /**
     * @brief Advance chosenOff by bAlign until no empty subobject conflicts occur.
     */
    static uint64_t resolveNonEmptyBaseOffset(const compiler::parse::StructDecl* bSd, uint64_t chosenOff,
        uint64_t bAlign, const std::vector<std::pair<std::string, uint64_t>>& occupied)
    {
        while (true) {
            bool conflict = false;
            for (const compiler::parse::BaseSubobjectInfo& sub : bSd->baseSubobjects) {
                if (sub.isEmpty
                    && hasEmptyOffsetConflict(occupied, sub.baseQualifiedName, chosenOff + sub.offsetBytes)) {
                    conflict = true;
                    break;
                }
            }
            if (!conflict) {
                return chosenOff;
            }
            chosenOff += bAlign;
        }
    }

    /**
     * @brief Lay out one bit-field member inside sd according to SysV AMD64 ABI §3.1.2.
     */
    static bool placeBitfieldField(Sema& self, const compiler::parse::StructDecl* sd,
        compiler::parse::StructField& field, uint64_t sz, uint64_t al, StructLayoutState& st)
    {
        int64_t widthVal = 0;
        if (!self.evalConstExpr(field.bitfieldWidth, widthVal) || (widthVal < 0)) {
            self.diagnostics_.emitError(compiler::diag::DiagnosticId::TypeMismatch, sd->location, field.name);
            return false;
        }
        field.isBitfield        = true;
        field.bitfieldWidthBits = static_cast<uint32_t>(widthVal);
        // [ISO/IEC 14882:2024 §11.4.10] Unnamed bit-fields cannot be cv-qualified.
        if (field.name.empty() && (field.type.isConst || field.type.isVolatile)) {
            self.diagnostics_.emitError(
                compiler::diag::DiagnosticId::TypeMismatch, sd->location, "cv-qualified unnamed bit-field");
            return false;
        }
        if (widthVal == 0) {
            if (st.inBitfieldUnit) {
                st.offset = std::max(st.offset, st.bfUnitOffset + st.bfUnitBytes);
            }
            st.offset         = alignUp(st.offset, al);
            field.offsetBytes = st.offset;
            field.bitOffset   = 0u;
            st.dataSize       = std::max(st.dataSize, st.offset);
            st.inBitfieldUnit = false;
            return true;
        }
        assignNonZeroBitfield(sd, field, static_cast<uint32_t>(widthVal), sz, al, st);
        return true;
    }

    /**
     * @brief Place a non-zero width bit-field into the current or a new storage unit.
     */
    static void assignNonZeroBitfield(const compiler::parse::StructDecl* sd, compiler::parse::StructField& field,
        uint32_t widthBits, uint64_t sz, uint64_t al, StructLayoutState& st)
    {
        if (st.inBitfieldUnit && (sz <= st.bfUnitBytes) && ((st.bfNextBit + widthBits) <= (st.bfUnitBytes * 8u))) {
            field.offsetBytes = st.bfUnitOffset;
            field.bitOffset   = st.bfNextBit;
            st.bfNextBit += widthBits;
            st.dataSize = std::max(st.dataSize, st.bfUnitOffset + ((st.bfNextBit + 7u) / 8u));
        } else {
            const uint64_t unitOff = sd->isPacked ? st.offset : alignUp(st.offset, al);
            st.bfUnitOffset        = unitOff;
            st.bfUnitBytes         = sz;
            st.bfNextBit           = widthBits;
            st.inBitfieldUnit      = true;
            field.offsetBytes      = unitOff;
            field.bitOffset        = 0u;
            st.offset              = unitOff + sz;
            st.dataSize            = std::max(st.dataSize, unitOff + ((st.bfNextBit + 7u) / 8u));
        }
        if (!field.name.empty()) {
            st.maxAlign = std::max(st.maxAlign, al);
        }
    }

    /**
     * @brief Place all own data members and bit-fields of sd.
     */
    static bool placeOwnFields(Sema& self, const compiler::parse::StructDecl* sd,
        std::vector<compiler::parse::StructField>& ownFields, StructLayoutState& st)
    {
        for (size_t i = 0u; i < ownFields.size(); ++i) {
            compiler::parse::StructField& field = ownFields[i];
            if ((field.alignAsBytes != 0u) && ((field.alignAsBytes & (field.alignAsBytes - 1u)) != 0u)) {
                // [ISO/IEC 14882:2024 §9.12.2] alignas operand must be a power of two.
                self.diagnostics_.emitError(
                    compiler::diag::DiagnosticId::TypeMismatch, sd->location, "alignas not power of two");
                return false;
            }
            // [Itanium C++ ABI §2.4] Reference data members occupy LP64 pointer storage regardless of referent array
            // bound.
            auto [sz, al]
                = field.type.isReference ? std::pair<uint64_t, uint64_t> { 8u, 8u } : self.typeSizeAndAlign(field.type);
            sz = std::max<uint64_t>(1u, sz);
            al = sd->isPacked ? 1u : std::max(al, field.alignAsBytes);
            if (field.bitfieldWidth != nullptr) {
                if (!placeBitfieldField(self, sd, ownFields[i], sz, al, st)) {
                    return false;
                }
                continue;
            }
            placeNonBitfieldField(self, sd, ownFields[i], sz, al, st);
        }
        return true;
    }

    /**
     * @brief Place one non-bit-field own member inside a struct or union.
     */
    static void placeNonBitfieldField(const Sema& self, const compiler::parse::StructDecl* sd,
        compiler::parse::StructField& field, uint64_t sz, uint64_t al, StructLayoutState& st)
    {
        st.inBitfieldUnit                          = false;
        const compiler::parse::StructDecl* fieldSd = ((field.type.base == compiler::parse::BaseTypeKind::Struct)
                                                         && !field.type.isPointer() && !field.type.isReference)
            ? (self.structs_.contains(field.type.structName) ? self.structs_.at(field.type.structName) : nullptr)
            : nullptr;
        if (sd->isUnion) {
            field.offsetBytes = 0u;
            st.offset         = std::max(st.offset, sz);
            st.dataSize       = std::max(st.dataSize, st.offset);
            st.maxAlign       = std::max(st.maxAlign, al);
            return;
        }
        if (field.noUniqueAddress && (fieldSd != nullptr) && fieldSd->isEmpty) {
            uint64_t chosenOff = 0u;
            while (hasEmptyOffsetConflict(st.occupiedEmptyOffsets, fieldSd->qualifiedName, chosenOff)) {
                chosenOff += al;
            }
            field.offsetBytes = chosenOff;
            st.occupiedEmptyOffsets.emplace_back(fieldSd->qualifiedName, chosenOff);
            st.dataSize = std::max(st.dataSize, chosenOff + 1u);
            if (chosenOff > 0u) {
                st.offset = std::max(st.offset, chosenOff + 1u);
            }
            st.maxAlign = std::max(st.maxAlign, al);
            return;
        }
        st.offset                = sd->isPacked ? st.offset : alignUp(st.offset, al);
        field.offsetBytes        = st.offset;
        const uint64_t advanceSz = (field.noUniqueAddress && (fieldSd != nullptr) && !fieldSd->isPodForLayout)
            ? std::max<uint64_t>(1u, fieldSd->dataSizeBytes)
            : sz;
        if (fieldSd != nullptr) {
            recordEmptySubobjectPlacements(fieldSd, field.offsetBytes, st.occupiedEmptyOffsets);
        }
        st.offset += advanceSz;
        st.dataSize = std::max(st.dataSize, st.offset);
        st.maxAlign = std::max(st.maxAlign, al);
    }

    /**
     * @brief Evaluate a deferred alignas(expr) specifier on sd and finalize non-virtual size/alignment.
     */
    static void finalizeNonVirtualLayout(Sema& self, compiler::parse::StructDecl* sd, const StructLayoutState& st)
    {
        if (sd->alignAsExpr != nullptr) {
            const auto savedNs      = self.activeNamespaces_;
            self.activeNamespaces_  = buildBaseNsHints(sd->qualifiedName);
            const size_t savedDiags = self.diagnostics_.snapshot();
            int64_t evalAlign       = 0;
            if (self.analyzeExpr(sd->alignAsExpr) && self.evalConstExpr(sd->alignAsExpr, evalAlign) && (evalAlign > 0)
                && (static_cast<uint64_t>(evalAlign) > sd->alignAsBytes)) {
                sd->alignAsBytes = static_cast<uint64_t>(evalAlign);
            }
            self.diagnostics_.restore(savedDiags);
            self.activeNamespaces_ = savedNs;
        }
        sd->nvAlignBytes  = sd->isPacked ? 1u : std::max(st.maxAlign, sd->alignAsBytes);
        sd->dataSizeBytes = std::max(st.offset, st.dataSize);
        if (sd->isEmpty) {
            sd->nvSizeBytes = sd->alignAsBytes > 0u ? sd->alignAsBytes : 1u;
        } else if (sd->isPacked) {
            sd->nvSizeBytes = std::max<uint64_t>(1u, sd->dataSizeBytes);
        } else {
            sd->nvSizeBytes = std::max<uint64_t>(1u, alignUp(sd->dataSizeBytes, sd->nvAlignBytes));
        }
    }

    /**
     * @brief Place deduplicated virtual bases and finalize complete-object size and alignment.
     */
    static void placeVirtualBases(const Sema& self, compiler::parse::StructDecl* sd,
        const std::vector<std::string>& vbaseOrder, StructLayoutState& st)
    {
        uint64_t fullDataSize = sd->dataSizeBytes;
        uint64_t fullMaxAlign = sd->nvAlignBytes;
        for (const std::string& vbName : vbaseOrder) {
            const compiler::parse::StructDecl* vbSd = self.structs_.at(vbName);
            const uint64_t vbAlign                  = std::max<uint64_t>(1u, vbSd->nvAlignBytes);
            const uint64_t vbSize                   = vbSd->nvSizeBytes > 0u ? vbSd->nvSizeBytes : vbSd->sizeBytes;
            uint64_t vbOff                          = sd->isPacked ? fullDataSize : alignUp(fullDataSize, vbAlign);
            if (vbSd->isEmpty) {
                vbOff = 0u;
                while (hasEmptyOffsetConflict(st.occupiedEmptyOffsets, vbSd->qualifiedName, vbOff)) {
                    vbOff += vbAlign;
                }
                fullDataSize = std::max(fullDataSize, vbOff + 1u);
            } else {
                fullDataSize = vbOff + (vbSd->isPodForLayout ? vbSize : vbSd->dataSizeBytes);
                fullMaxAlign = std::max(fullMaxAlign, vbAlign);
            }
            recordEmptySubobjectPlacements(vbSd, vbOff, st.occupiedEmptyOffsets);
            appendVirtualBaseInfo(self, sd, vbSd, vbName, vbOff);
        }
        if (sd->virtualBases.empty()) {
            sd->alignBytes = sd->nvAlignBytes;
            sd->sizeBytes  = sd->nvSizeBytes;
        } else if (sd->isPacked) {
            sd->alignBytes = 1u;
            sd->sizeBytes  = std::max<uint64_t>(1u, fullDataSize);
        } else {
            sd->alignBytes = fullMaxAlign;
            sd->sizeBytes  = std::max<uint64_t>(1u, alignUp(fullDataSize, sd->alignBytes));
        }
    }

    /**
     * @brief Append one placed virtual base descriptor and its vbase-offset entry.
     */
    static void appendVirtualBaseInfo(const Sema& self, compiler::parse::StructDecl* sd,
        const compiler::parse::StructDecl* vbSd, const std::string& vbName, uint64_t vbOff)
    {
        compiler::parse::AccessSpecifier vbAccess = compiler::parse::AccessSpecifier::Public;
        for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
            if (bs.baseName == vbName) {
                vbAccess = bs.access;
                break;
            }
        }
        compiler::parse::BaseSubobjectInfo vbInfo;
        vbInfo.baseQualifiedName = vbName;
        vbInfo.directParentName  = sd->qualifiedName;
        vbInfo.offsetBytes       = vbOff;
        vbInfo.sizeBytes         = vbSd->nvSizeBytes > 0u ? vbSd->nvSizeBytes : vbSd->sizeBytes;
        vbInfo.alignBytes        = std::max<uint64_t>(1u, vbSd->nvAlignBytes);
        vbInfo.effectiveAccess   = vbAccess;
        vbInfo.isVirtual         = true;
        vbInfo.isEmpty           = vbSd->isEmpty;
        if (vbSd->isPolymorphic) {
            sd->secondaryVtables.push_back(classBuildSecondaryTable(self, sd, vbSd->vtableMethods));
            vbInfo.vptrIndex = static_cast<int32_t>(sd->secondaryVtables.size());
        }
        sd->virtualBases.push_back(std::move(vbInfo));
        sd->vbaseOffsetEntries.emplace_back(vbName, vbOff);
    }

    /**
     * @brief Assemble flattened non-virtual, own (plus anonymous member), and virtual base fields.
     */
    static void assembleFlattenedFields(
        const Sema& self, compiler::parse::StructDecl* sd, const std::vector<compiler::parse::StructField>& ownFields)
    {
        std::vector<compiler::parse::StructField> flattened;
        for (const compiler::parse::BaseClassSpec& bs : sd->bases) {
            if (bs.isVirtual) {
                continue;
            }
            const compiler::parse::StructDecl* bSd = self.structs_.at(bs.baseName);
            appendShiftedBaseFields(bSd, findDirectBaseOffset(sd, bSd->qualifiedName), bs.access, flattened);
        }
        sd->ownFieldStartIndex = flattened.size();
        for (const compiler::parse::StructField& f : ownFields) {
            if (f.isBitfield && f.name.empty()) {
                continue;
            }
            flattened.push_back(f);
            // [ISO/IEC 14882:2024 §11.5.2] Inject anonymous union/struct members into enclosing class.
            if (f.name.empty() && (f.type.base == compiler::parse::BaseTypeKind::Struct) && !f.type.isPointer()) {
                injectAnonymousMembers(self, sd, f, flattened);
            }
        }
        sd->ownFieldEndIndex = flattened.size();
        for (const compiler::parse::BaseSubobjectInfo& vb : sd->virtualBases) {
            appendShiftedBaseFields(
                self.structs_.at(vb.baseQualifiedName), vb.offsetBytes, vb.effectiveAccess, flattened);
        }
        sd->fields = std::move(flattened);
    }

    /**
     * @brief Inject named members of an anonymous struct/union field into flattened.
     */
    static void injectAnonymousMembers(const Sema& self, const compiler::parse::StructDecl* sd,
        const compiler::parse::StructField& anonField, std::vector<compiler::parse::StructField>& flattened)
    {
        const decltype((self.structs_).end()) ait = self.structs_.find(anonField.type.structName);
        if ((ait == self.structs_.end()) || (ait->second == nullptr)) {
            return;
        }
        for (const compiler::parse::StructField& sub : ait->second->fields) {
            if (sub.name.empty()) {
                continue;
            }
            compiler::parse::StructField injected = sub;
            injected.offsetBytes += anonField.offsetBytes;
            injected.ownerStruct = sd->qualifiedName;
            injected.access      = combineAccess(anonField.access, sub.access);
            flattened.push_back(std::move(injected));
        }
    }
};
/// @endcond

bool Sema::layoutStruct(compiler::parse::StructDecl* sd)
{
    if (sd == nullptr) {
        return false;
    }
    if (laidOutStructs_.contains(sd)) {
        return laidOutStructs_[sd];
    }
    laidOutStructs_[sd] = true;
    if (!layoutPolymorphicClass(sd)) {
        laidOutStructs_[sd] = false;
        return false;
    }
    std::vector<std::string> vbaseOrder;
    std::unordered_set<std::string> vbaseSeen;
    collectVirtualBasesPreOrder(sd, structs_, vbaseSeen, vbaseOrder);
    classRecordVbaseRelayoutDeps(*this, sd, vbaseOrder);

    const bool hasVptr                                  = sd->isPolymorphic || !vbaseOrder.empty();
    const int64_t primaryBaseIdx                        = classFindPrimaryBaseIdx(*this, sd);
    std::vector<compiler::parse::StructField> ownFields = classResolveOwnFields(*this, sd);

    sd->baseSubobjects.clear();
    sd->virtualBases.clear();
    sd->secondaryVtables.clear();
    sd->vbaseOffsetEntries.clear();

    StructLayoutState state {};
    SemaAccess<SemaClassLayoutTag>::placeNonVirtualBases(*this, sd, primaryBaseIdx, hasVptr, state);
    if (!SemaAccess<SemaClassLayoutTag>::placeOwnFields(*this, sd, ownFields, state)) {
        return false;
    }
    SemaAccess<SemaClassLayoutTag>::finalizeNonVirtualLayout(*this, sd, state);
    SemaAccess<SemaClassLayoutTag>::placeVirtualBases(*this, sd, vbaseOrder, state);
    SemaAccess<SemaClassLayoutTag>::assembleFlattenedFields(*this, sd, ownFields);
    classUpdateDestructorRequirement(*this, sd);
    if (!classRecomputeAbstractStatus(*this, sd)) {
        return false;
    }
    if (!classProcessStaticConstants(*this, sd)) {
        return false;
    }
    classPropagateDeferredRelayout(*this, sd);
    return true;
}

} // namespace compiler::sema
