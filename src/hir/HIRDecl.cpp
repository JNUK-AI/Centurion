/**
 * @file HIRDecl.cpp
 * @brief Function, global variable, vtable, and translation-unit HIR lowering entry points.
 */
#include "HIRInternal.hpp"

namespace compiler::hir_detail {

void lowerFunctionDecl(
    const FunctionDecl* fn,
    const TranslationUnit& tu,
    HIRModule& module,
    const std::unordered_map<std::string, std::string>& globalSymbols,
    const ABIInfo& abi,
    std::unordered_set<std::string>& emittedRtti)
{
    if (fn->isConsteval && !fn->isVirtual) {
        // [ISO/IEC 14882:2024 §7.7] Immediate functions exist only for compile-time evaluation.
        return;
    }
    if (fn->isCoroutine && !fn->isDeclarationOnly && fn->body != nullptr) {
        lowerCoroutineFunction(fn, tu, module, globalSymbols, abi, emittedRtti);
        return;
    }
    auto lowerSingleVariant = [&](CtorDtorVariant variant, bool emitVirtualBases) {
        HIRFunction hirFn;
        hirFn.sourceName = fn->name;
        if (fn->isConstructor && !fn->ownerStruct.empty()) {
            hirFn.symbolName = abi.mangleCtorSymbol(*fn, variant);
        } else if (fn->isDestructor && !fn->ownerStruct.empty()) {
            hirFn.symbolName = abi.mangleDtorSymbol(*fn, variant);
        } else {
            hirFn.symbolName = abi.mangleItaniumSymbol(*fn);
        }
        hirFn.returnType = fn->returnType;
        hirFn.returnRichType = fn->returnRichType;
        hirFn.hasBody = !fn->isDeclarationOnly && fn->body != nullptr;
        hirFn.isVariadic = fn->isVariadic;
        hirFn.isNoexcept = fn->isNoexcept;

        if (fn->isStatic && fn->ownerStruct.empty() && hirFn.hasBody && fn->name != "main") {
            // [ISO/IEC 14882:2024 §6.6/3] File-scope static and anonymous-namespace functions have internal linkage.
            hirFn.isLocal = true;
        } else if (fn->ownerStruct.starts_with("__lambda_") && hirFn.hasBody) {
            // [ISO/IEC 14882:2024 §7.5.5] Lambda closure call operators are unique to their TU.
            hirFn.isLocal = true;
        } else if (fn->isWeak && fn->name != "main") {
            hirFn.comdatGroup = hirFn.symbolName;
            hirFn.isWeak = true;
            hirFn.isExplicitWeak = true;
            if (!hirFn.hasBody) {
                module.weakUndefSymbols.push_back(hirFn.symbolName);
            }
        } else if ((fn->isInline || fn->isConstexpr || fn->isConsteval || fn->isTemplateInstantiation
                       || fn->isFriend || fn->isDefaulted
                       || ((fn->isConstructor || fn->isDestructor) && (fn->isDefaulted || fn->isInline)))
            && fn->name != "main" && fn->linkage != LinkageKind::ExternC) {
            // [ISO/IEC 14882:2024 §9.2.6/2, §11.4.2, §11.8.4/7] Constexpr, inline, friend, and defaulted functions use COMDAT weak linkage.
            hirFn.comdatGroup = hirFn.symbolName;
            hirFn.isWeak = true;
            if (fn->isExplicitInstantiation) {
                hirFn.isExplicitWeak = true;
            }
        }

        const SysVParamABI retParamABI = abi.classifySysVType(fn->returnRichType, &tu);
        hirFn.returnABI.isAggregate = retParamABI.isAggregate;
        hirFn.returnABI.isMemory = retParamABI.isMemory;
        hirFn.returnABI.isNonTrivialForCalls = retParamABI.isNonTrivialForCalls;
        hirFn.returnABI.sizeBytes = retParamABI.sizeBytes;
        hirFn.returnABI.alignBytes = retParamABI.alignBytes;
        hirFn.returnABI.eightbyteCount = retParamABI.eightbyteCount;
        hirFn.returnABI.eightbytes[0] = retParamABI.eightbytes[0];
        hirFn.returnABI.eightbytes[1] = retParamABI.eightbytes[1];

        LoweringState state(tu, module, module.mangledSymbols, globalSymbols, hirFn, abi, emittedRtti);
        state.setActiveFuncDecl(fn);
        state.setOwnerStruct(fn->ownerStruct);
        state.setIsConstevalFunc(fn->isConsteval);

        if (hirFn.returnABI.isAggregate && hirFn.returnABI.isMemory) {
            hirFn.hasSretParam = true;
            hirFn.returnType = TypeKind::Int64;
            Type sretT { };
            sretT.base = BaseTypeKind::UInt64;
            hirFn.paramTypes.push_back(TypeKind::Int64);
            hirFn.paramRichTypes.push_back(sretT);
            hirFn.paramABIs.push_back(SysVParamABI { });
            const uint32_t sretSlot = state.declareLocal("__sret", sretT);
            state.setSretLocalSlot(sretSlot);
        } else if (hirFn.returnABI.isAggregate) {
            hirFn.returnType = TypeKind::Int64;
        }

        const bool isExplicitObj = !fn->params.empty() && fn->params[0].isExplicitObject;
        if (fn->isMemberMethod && !fn->isStatic && !isExplicitObj) {
            Type thisPtr { };
            thisPtr.base = BaseTypeKind::Struct;
            thisPtr.structName = fn->ownerStruct;
            thisPtr.pointerDepth = 1;
            hirFn.paramTypes.push_back(TypeKind::Int64);
            hirFn.paramRichTypes.push_back(thisPtr);
            hirFn.paramABIs.push_back(SysVParamABI { });
            state.declareLocal("this", thisPtr);
        }

        for (const ParamDecl& param : fn->params) {
            const Type effType = (param.richType == Type::fromTypeKind(TypeKind::Int32) && param.type != TypeKind::Int32)
                ? Type::fromTypeKind(param.type)
                : param.richType;
            const SysVParamABI pAbi = abi.classifySysVType(effType, &tu);
            if (pAbi.isAggregate && pAbi.isNonTrivialForCalls) {
                Type ptrT { };
                ptrT.base = BaseTypeKind::UInt64;
                hirFn.paramTypes.push_back(TypeKind::Int64);
                hirFn.paramRichTypes.push_back(ptrT);
                hirFn.paramABIs.push_back(SysVParamABI { });
                const uint32_t slot = state.declareLocal(param.name, ptrT);
                state.markNonTrivialParamSlot(slot);
            } else {
                hirFn.paramTypes.push_back(param.type);
                hirFn.paramRichTypes.push_back(effType);
                hirFn.paramABIs.push_back(pAbi);
                state.declareLocal(param.name, effType);
            }
        }

        if (hirFn.hasBody) {
            // Emit delegating or base/vptr/field initializers in constructors.
            if (fn->isConstructor) {
                const StructDecl* ownerSd = findStructDecl(tu, fn->ownerStruct);
                if (ownerSd != nullptr) {
                    const bool isDefaultedCopyOrMove = fn->isDefaulted && fn->params.size() == 1u
                        && fn->params[0].richType.base == BaseTypeKind::Struct
                        && !fn->params[0].richType.isPointer()
                        && fn->params[0].richType.isReference
                        && fn->params[0].richType.structName == ownerSd->qualifiedName;
                    if (isDefaultedCopyOrMove) {
                        // [ISO/IEC 14882:2024 §11.4.5.3] Synthesize memberwise copy/move for defaulted copy/move constructors.
                        auto thisPtr = std::make_unique<HIRLocalRef>();
                        thisPtr->type = TypeKind::Int64;
                        thisPtr->richType.base = BaseTypeKind::UInt64;
                        thisPtr->localIndex = 0u;
                        auto otherPtr = std::make_unique<HIRLocalRef>();
                        otherPtr->type = TypeKind::Int64;
                        otherPtr->richType.base = BaseTypeKind::UInt64;
                        otherPtr->localIndex = 1u;
                        state.emitStructCopyOrMove(
                            ownerSd,
                            std::move(thisPtr),
                            std::move(otherPtr),
                            fn->params[0].richType.isRvalueRef,
                            hirFn.body,
                            true);
                        if ((ownerSd->isPolymorphic || !ownerSd->virtualBases.empty())
                            && (emitVirtualBases || ownerSd->virtualBases.empty())) {
                            const VtableLayoutInfo vtblInfo = computeVtableLayout(ownerSd, tu);
                            auto storeVptr = [&](uint64_t targetOffset, uint64_t ztvAddrPoint) {
                                auto thisRef = std::make_unique<HIRLocalRef>();
                                thisRef->type = TypeKind::Int64;
                                thisRef->richType.base = BaseTypeKind::UInt64;
                                thisRef->localIndex = 0u;
                                auto ztvAddr = std::make_unique<HIRGlobalAddrExpr>();
                                ztvAddr->type = TypeKind::Int64;
                                ztvAddr->richType.base = BaseTypeKind::UInt64;
                                ztvAddr->symbolName = abi.mangleVtableSymbol(ownerSd->qualifiedName);
                                auto off = std::make_unique<HIRIntConst>();
                                off->type = TypeKind::Int64;
                                off->richType.base = BaseTypeKind::UInt64;
                                off->value = static_cast<int64_t>(ztvAddrPoint);
                                auto vptrVal = std::make_unique<HIRBinaryExpr>();
                                vptrVal->type = TypeKind::Int64;
                                vptrVal->richType.base = BaseTypeKind::UInt64;
                                vptrVal->op = BinaryOp::Add;
                                vptrVal->lhs = std::move(ztvAddr);
                                vptrVal->rhs = std::move(off);
                                auto store = std::make_unique<HIRStoreMemExpr>();
                                store->type = TypeKind::Int64;
                                store->richType.base = BaseTypeKind::UInt64;
                                store->address = state.adjustPtrStatic(std::move(thisRef), static_cast<int64_t>(targetOffset), false);
                                store->value = std::move(vptrVal);
                                store->sizeBytes = 8;
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(store);
                                hirFn.body.push_back(std::move(es));
                            };
                            storeVptr(0u, vtblInfo.primaryAddrPoint);
                            for (const BaseSubobjectInfo& sub : ownerSd->baseSubobjects) {
                                if (sub.vptrIndex > 0 && static_cast<size_t>(sub.vptrIndex - 1) < vtblInfo.secAddrPoints.size()) {
                                    storeVptr(sub.offsetBytes, vtblInfo.secAddrPoints[static_cast<size_t>(sub.vptrIndex - 1)]);
                                }
                            }
                            for (const BaseSubobjectInfo& vb : ownerSd->virtualBases) {
                                if (vb.vptrIndex > 0 && static_cast<size_t>(vb.vptrIndex - 1) < vtblInfo.secAddrPoints.size()) {
                                    storeVptr(vb.offsetBytes, vtblInfo.secAddrPoints[static_cast<size_t>(vb.vptrIndex - 1)]);
                                }
                            }
                        }
                    } else if (fn->isDelegatingCtor && fn->delegatingTargetDecl != nullptr) {
                        auto dCall = std::make_unique<HIRCallExpr>();
                        dCall->type = TypeKind::Void;
                        dCall->richType = Type::fromTypeKind(TypeKind::Void);
                        dCall->calleeSymbol = abi.mangleCtorSymbol(*fn->delegatingTargetDecl, variant);
                        auto thisRef = std::make_unique<HIRLocalRef>();
                        thisRef->type = TypeKind::Int64;
                        thisRef->richType.base = BaseTypeKind::UInt64;
                        thisRef->localIndex = 0;
                        dCall->args.push_back(std::move(thisRef));
                        dCall->callArgABIs.push_back(SysVParamABI { });
                        if (!fn->memberInits.empty()) {
                            const MemberInit& di = fn->memberInits[0];
                            for (size_t ai = 0; ai < di.args.size(); ++ai) {
                                if (ai < fn->delegatingTargetDecl->params.size()) {
                                    const Type& pT = fn->delegatingTargetDecl->params[ai].richType;
                                    dCall->args.push_back(state.lowerArgForParam(di.args[ai], pT));
                                    dCall->callArgABIs.push_back(abi.classifySysVType(pT, &tu));
                                } else {
                                    dCall->args.push_back(state.lowerExpr(di.args[ai]));
                                    dCall->callArgABIs.push_back(SysVParamABI { });
                                }
                            }
                        }
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(dCall);
                        hirFn.body.push_back(std::move(es));
                    } else {
                        auto emitBaseCtorCall = [&](const StructDecl* bSd, uint64_t bOff, bool asBaseSubobj) {
                            if (bSd == nullptr) {
                                return;
                            }
                            auto stripTemplateAndQual = [](std::string_view s) -> std::string_view {
                                const size_t lt = s.find('<');
                                if (lt != std::string_view::npos) {
                                    s = s.substr(0, lt);
                                }
                                const size_t sep = s.rfind("::");
                                if (sep != std::string_view::npos) {
                                    s = s.substr(sep + 2u);
                                }
                                return s;
                            };
                            const MemberInit* baseInit = nullptr;
                            const std::string_view baseStem = stripTemplateAndQual(bSd->name);
                            for (const MemberInit& mi : fn->memberInits) {
                                if (mi.memberName == bSd->qualifiedName || mi.memberName == bSd->name
                                    || (!baseStem.empty() && stripTemplateAndQual(mi.memberName) == baseStem)) {
                                    baseInit = &mi;
                                    break;
                                }
                            }
                            const FunctionDecl* ctorDecl = findMatchingBaseCtorDecl(bSd, baseInit);
                            std::string calleeSym;
                            if (ctorDecl != nullptr) {
                                const CtorDtorVariant bVar = (asBaseSubobj && !bSd->virtualBases.empty())
                                    ? CtorDtorVariant::Base
                                    : CtorDtorVariant::Complete;
                                calleeSym = abi.mangleCtorSymbol(*ctorDecl, bVar);
                            }
                            if (calleeSym.empty()) {
                                // [ISO/IEC 14882:2024 §11.9.3] Initialize base own NSDMIs when base has no user constructor.
                                const size_t bOwnStart = std::min(bSd->ownFieldStartIndex, bSd->fields.size());
                                const size_t bOwnEnd = std::min(bSd->ownFieldEndIndex, bSd->fields.size());
                                for (size_t fi = bOwnStart; fi < bOwnEnd; ++fi) {
                                    const StructField& bf = bSd->fields[fi];
                                    if (bf.defaultInit == nullptr || bf.type.isArray()
                                        || (bf.type.base == BaseTypeKind::Struct && !bf.type.isPointer())) {
                                        continue;
                                    }
                                    const Expr* initExpr = bf.defaultInit;
                                    bool zeroInit = false;
                                    if (const auto* il = dynamic_cast<const InitListExpr*>(initExpr)) {
                                        if (il->elements.empty()) {
                                            zeroInit = true;
                                        } else if (il->elements.size() == 1) {
                                            initExpr = il->elements[0];
                                        } else {
                                            continue;
                                        }
                                    }
                                    auto basePtr = std::make_unique<HIRLocalRef>();
                                    basePtr->type = TypeKind::Int64;
                                    basePtr->richType.base = BaseTypeKind::UInt64;
                                    basePtr->localIndex = 0;
                                    auto store = std::make_unique<HIRStoreMemExpr>();
                                    store->type = bf.type.toTypeKind();
                                    store->richType = bf.type;
                                    store->address = state.adjustPtrStatic(
                                        std::move(basePtr),
                                        static_cast<int64_t>(bOff + bf.offsetBytes),
                                        false);
                                    if (zeroInit) {
                                        auto z = std::make_unique<HIRIntConst>();
                                        z->type = TypeKind::Int64;
                                        z->richType.base = BaseTypeKind::Int64;
                                        z->value = 0;
                                        store->value = state.wrapImplicitCast(std::move(z), bf.type);
                                    } else {
                                        store->value = state.wrapImplicitCast(state.lowerExpr(initExpr), bf.type);
                                    }
                                    store->sizeBytes = static_cast<uint8_t>(bf.type.scalarSizeBytes());
                                    auto es = std::make_unique<HIRExprStmt>();
                                    es->expr = std::move(store);
                                    hirFn.body.push_back(std::move(es));
                                }
                                return;
                            }
                            auto bCall = std::make_unique<HIRCallExpr>();
                            bCall->type = TypeKind::Void;
                            bCall->richType = Type::fromTypeKind(TypeKind::Void);
                            bCall->calleeSymbol = std::move(calleeSym);
                            auto thisRef = std::make_unique<HIRLocalRef>();
                            thisRef->type = TypeKind::Int64;
                            thisRef->richType.base = BaseTypeKind::UInt64;
                            thisRef->localIndex = 0;
                            bCall->args.push_back(state.adjustPtrStatic(std::move(thisRef), static_cast<int64_t>(bOff), false));
                            bCall->callArgABIs.push_back(SysVParamABI { });
                            if (baseInit != nullptr) {
                                if (!baseInit->args.empty()) {
                                    for (size_t ai = 0; ai < baseInit->args.size(); ++ai) {
                                        if (ctorDecl != nullptr && ai < ctorDecl->params.size()) {
                                            const Type& pT = ctorDecl->params[ai].richType;
                                            bCall->args.push_back(state.lowerArgForParam(baseInit->args[ai], pT));
                                            bCall->callArgABIs.push_back(abi.classifySysVType(pT, &tu));
                                        } else {
                                            bCall->args.push_back(state.lowerExpr(baseInit->args[ai]));
                                            bCall->callArgABIs.push_back(SysVParamABI { });
                                        }
                                    }
                                }
                            }
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(bCall);
                            hirFn.body.push_back(std::move(es));
                        };

                        auto emitVptrStores = [&]() {
                            if (!ownerSd->isPolymorphic && ownerSd->virtualBases.empty()) {
                                return;
                            }
                            const VtableLayoutInfo vtblInfo = computeVtableLayout(ownerSd, tu);
                            auto storeVptrAt = [&](uint64_t targetOffset, uint64_t ztvAddrPoint) {
                                auto thisRef = std::make_unique<HIRLocalRef>();
                                thisRef->type = TypeKind::Int64;
                                thisRef->richType.base = BaseTypeKind::UInt64;
                                thisRef->localIndex = 0;

                                auto ztvAddr = std::make_unique<HIRGlobalAddrExpr>();
                                ztvAddr->type = TypeKind::Int64;
                                ztvAddr->richType.base = BaseTypeKind::UInt64;
                                ztvAddr->symbolName = abi.mangleVtableSymbol(ownerSd->qualifiedName);

                                auto off = std::make_unique<HIRIntConst>();
                                off->type = TypeKind::Int64;
                                off->richType.base = BaseTypeKind::UInt64;
                                off->value = static_cast<int64_t>(ztvAddrPoint);

                                auto vptrVal = std::make_unique<HIRBinaryExpr>();
                                vptrVal->type = TypeKind::Int64;
                                vptrVal->richType.base = BaseTypeKind::UInt64;
                                vptrVal->op = BinaryOp::Add;
                                vptrVal->lhs = std::move(ztvAddr);
                                vptrVal->rhs = std::move(off);

                                auto store = std::make_unique<HIRStoreMemExpr>();
                                store->type = TypeKind::Int64;
                                store->richType.base = BaseTypeKind::UInt64;
                                store->address = state.adjustPtrStatic(std::move(thisRef), static_cast<int64_t>(targetOffset), false);
                                store->value = std::move(vptrVal);
                                store->sizeBytes = 8;

                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(store);
                                hirFn.body.push_back(std::move(es));
                            };

                            storeVptrAt(0u, vtblInfo.primaryAddrPoint);
                            for (const BaseSubobjectInfo& sub : ownerSd->baseSubobjects) {
                                if (sub.vptrIndex <= 0) {
                                    continue;
                                }
                                const size_t secIdx = static_cast<size_t>(sub.vptrIndex - 1);
                                if (secIdx < vtblInfo.secAddrPoints.size()) {
                                    storeVptrAt(sub.offsetBytes, vtblInfo.secAddrPoints[secIdx]);
                                }
                            }
                            for (const BaseSubobjectInfo& vb : ownerSd->virtualBases) {
                                if (vb.vptrIndex <= 0) {
                                    continue;
                                }
                                const size_t secIdx = static_cast<size_t>(vb.vptrIndex - 1);
                                if (secIdx < vtblInfo.secAddrPoints.size()) {
                                    storeVptrAt(vb.offsetBytes, vtblInfo.secAddrPoints[secIdx]);
                                }
                            }
                        };

                        if (emitVirtualBases) {
                            for (const BaseSubobjectInfo& vb : ownerSd->virtualBases) {
                                emitBaseCtorCall(findStructDecl(tu, vb.baseQualifiedName), vb.offsetBytes, false);
                            }
                            // [Itanium C++ ABI §2.6.2] Install complete-object vptrs before direct non-virtual base C2 calls
                            // so base constructors read the derived class's true vbase_offset entries.
                            emitVptrStores();
                        }
                        for (const BaseClassSpec& bs : ownerSd->bases) {
                            if (bs.isVirtual) {
                                continue;
                            }
                            const StructDecl* bSd = findStructDecl(tu, bs.baseName);
                            if (bSd != nullptr) {
                                emitBaseCtorCall(bSd, findDirectBaseSubobjOffset(ownerSd, bSd->qualifiedName), true);
                            }
                        }

                        // [Itanium C++ ABI §2.6.2] Preserve caller's derived vptrs inside C2 base constructors
                        // for classes with virtual bases so derived vbase_offset entries remain intact.
                        if (emitVirtualBases || ownerSd->virtualBases.empty()) {
                            emitVptrStores();
                        }

                        const size_t ownStart = std::min(ownerSd->ownFieldStartIndex, ownerSd->fields.size());
                        const size_t ownEnd = std::min(ownerSd->ownFieldEndIndex, ownerSd->fields.size());
                        auto lowerRemainingBody = [&](std::vector<std::unique_ptr<HIRStmt>>& bodyOut) {
                            const StructDecl* dtorOwner = fn->isDestructor ? findStructDecl(tu, fn->ownerStruct) : nullptr;
                            state.setDestructorStruct(dtorOwner);
                            state.pushDtorScope();
                            state.lowerStmtListWithCleanup(fn->body->statements, 0u, bodyOut);
                            state.popAndDestroyScope(bodyOut);
                            if (dtorOwner != nullptr
                                && (bodyOut.empty() || dynamic_cast<const HIRReturnStmt*>(bodyOut.back().get()) == nullptr)) {
                                state.emitDestroyStructMembersAndBase(dtorOwner, bodyOut);
                            }
                        };
                        auto lowerMemberInitsAndBody = [&](auto& selfRef, size_t miIdx, std::vector<std::unique_ptr<HIRStmt>>& outVec) -> void {
                            if (miIdx >= fn->memberInits.size()) {
                                lowerRemainingBody(outVec);
                                return;
                            }
                            const MemberInit& mi = fn->memberInits[miIdx];
                            const StructField* matchedField = nullptr;
                            for (size_t fi = ownStart; fi < ownEnd; ++fi) {
                                if (ownerSd->fields[fi].name == mi.memberName) {
                                    matchedField = &ownerSd->fields[fi];
                                    break;
                                }
                            }
                            std::string memberDtorSym;
                            uint64_t memberOffset = 0u;
                            if (matchedField != nullptr) {
                                const StructField& field = *matchedField;
                                memberOffset = field.offsetBytes;
                                auto basePtr = std::make_unique<HIRLocalRef>();
                                basePtr->type = TypeKind::Int64;
                                basePtr->richType.base = BaseTypeKind::UInt64;
                                basePtr->localIndex = 0;
                                std::unique_ptr<HIRExpr> dstAddr = state.adjustPtrStatic(std::move(basePtr), static_cast<int64_t>(field.offsetBytes), false);
                                if (field.isBitfield) {
                                    auto bf = state.emitStoreBitfield(
                                        std::move(dstAddr),
                                        std::max<uint64_t>(1u, field.type.scalarSizeBytes()),
                                        field.bitOffset,
                                        field.bitfieldWidthBits,
                                        field.type,
                                        state.lowerExpr(mi.value));
                                    auto es = std::make_unique<HIRExprStmt>();
                                    es->expr = std::move(bf);
                                    outVec.push_back(std::move(es));
                                } else if (field.type.base == BaseTypeKind::Struct && !field.type.isPointer() && !field.type.isReference) {
                                    const StructDecl* fSd = findStructDecl(tu, field.type.structName);
                                    if (fSd != nullptr && fSd->destructor != nullptr) {
                                        memberDtorSym = abi.mangleItaniumSymbol(*fSd->destructor);
                                    }
                                    const FunctionDecl* mCtor = (fSd != nullptr) ? findMatchingBaseCtorDecl(fSd, &mi) : nullptr;
                                    if (mCtor != nullptr) {
                                        auto mCall = std::make_unique<HIRCallExpr>();
                                        mCall->type = TypeKind::Void;
                                        mCall->richType = Type::fromTypeKind(TypeKind::Void);
                                        mCall->calleeSymbol = abi.mangleCtorSymbol(*mCtor, CtorDtorVariant::Complete);
                                        mCall->args.push_back(std::move(dstAddr));
                                        mCall->callArgABIs.push_back(SysVParamABI { });
                                        for (size_t ai = 0; ai < mi.args.size(); ++ai) {
                                            if (ai < mCtor->params.size()) {
                                                const Type& pT = mCtor->params[ai].richType;
                                                mCall->args.push_back(state.lowerArgForParam(mi.args[ai], pT));
                                                mCall->callArgABIs.push_back(abi.classifySysVType(pT, &tu));
                                            } else {
                                                mCall->args.push_back(state.lowerExpr(mi.args[ai]));
                                                mCall->callArgABIs.push_back(SysVParamABI { });
                                            }
                                        }
                                        auto es = std::make_unique<HIRExprStmt>();
                                        es->expr = std::move(mCall);
                                        outVec.push_back(std::move(es));
                                    } else if (!mi.args.empty()) {
                                        const std::vector<Expr*>& initArgs = mi.args;
                                        bool isSameOrDerivedStruct = false;
                                        if (initArgs.size() == 1u && initArgs[0] != nullptr && fSd != nullptr
                                            && initArgs[0]->richType.base == BaseTypeKind::Struct
                                            && !initArgs[0]->richType.isPointer()) {
                                            if (initArgs[0]->richType.structName == fSd->qualifiedName) {
                                                isSameOrDerivedStruct = true;
                                            } else if (const StructDecl* argSd = findStructDecl(tu, initArgs[0]->richType.structName); argSd != nullptr) {
                                                for (const BaseSubobjectInfo& sub : argSd->baseSubobjects) {
                                                    if (sub.baseQualifiedName == fSd->qualifiedName) {
                                                        isSameOrDerivedStruct = true;
                                                        break;
                                                    }
                                                }
                                            }
                                        }
                                        const bool isAggField = (fSd != nullptr && !fSd->hasUserDeclaredCtor && !fSd->isPolymorphic);
                                        if (!isSameOrDerivedStruct && isAggField) {
                                            // [ISO/IEC 14882:2024 §9.4.2] Parenthesized aggregate member initialization.
                                            Type ptrT { };
                                            ptrT.base = BaseTypeKind::UInt64;
                                            const uint32_t miDstSlot = state.declareLocal(
                                                "__mi_agg_" + std::to_string(hirFn.localTypes.size()),
                                                ptrT);
                                            auto saveDst = std::make_unique<HIRVarDeclStmt>();
                                            saveDst->type = TypeKind::Int64;
                                            saveDst->richType = ptrT;
                                            saveDst->localIndex = miDstSlot;
                                            saveDst->initializer = std::move(dstAddr);
                                            outVec.push_back(std::move(saveDst));
                                            state.emitAggregateInitToPtr(fSd, miDstSlot, initArgs, outVec);
                                        } else {
                                            auto srcAddr = state.lowerStructAddr(initArgs[0]);
                                            if (srcAddr != nullptr && dynamic_cast<const HIRIntConst*>(srcAddr.get()) == nullptr) {
                                                if (fSd != nullptr && abi.isNonTrivialForCalls(fSd, &tu)) {
                                                    const bool preferMove = !initArgs[0]->isLValue || initArgs[0]->richType.isRvalueRef;
                                                    state.emitStructCopyOrMove(fSd, std::move(dstAddr), std::move(srcAddr), preferMove, outVec);
                                                } else {
                                                    state.emitCopyBytes(std::move(dstAddr), std::move(srcAddr), state.sizeOfType(field.type), outVec);
                                                }
                                            }
                                        }
                                    } else if (mi.args.empty() && fSd != nullptr) {
                                        state.emitZeroBytes(std::move(dstAddr), state.sizeOfType(field.type), outVec);
                                        state.emitStructDefaultMemberInits(fSd, 0u, field.offsetBytes, { }, true, outVec, true);
                                    }
                                } else if (mi.value != nullptr) {
                                    auto store = std::make_unique<HIRStoreMemExpr>();
                                    store->type = field.type.toTypeKind();
                                    store->richType = field.type;
                                    store->address = std::move(dstAddr);
                                    if (field.type.isReference && dynamic_cast<const CallExpr*>(mi.value) == nullptr) {
                                        // [ISO/IEC 14882:2024 §11.9.3] Reference member binds to the lvalue address.
                                        store->value = state.adjustStructPtrConversion(
                                            state.lowerLValueAddr(mi.value), mi.value->richType, field.type, false);
                                    } else {
                                        store->value = state.wrapImplicitCast(state.lowerExpr(mi.value), field.type);
                                    }
                                    store->sizeBytes = static_cast<uint8_t>(field.type.scalarSizeBytes());
                                    auto es = std::make_unique<HIRExprStmt>();
                                    es->expr = std::move(store);
                                    outVec.push_back(std::move(es));
                                }
                            }
                            if (!abi.target().noExceptions && !memberDtorSym.empty()) {
                                auto cleanup = std::make_unique<HIRTryStmt>();
                                cleanup->isCleanupOnly = true;
                                auto dCall = std::make_unique<HIRCallExpr>();
                                dCall->type = TypeKind::Void;
                                dCall->richType = Type::fromTypeKind(TypeKind::Void);
                                dCall->calleeSymbol = std::move(memberDtorSym);
                                auto thisPtr = std::make_unique<HIRLocalRef>();
                                thisPtr->type = TypeKind::Int64;
                                thisPtr->richType.base = BaseTypeKind::UInt64;
                                thisPtr->localIndex = 0;
                                dCall->args.push_back(state.adjustPtrStatic(std::move(thisPtr), static_cast<int64_t>(memberOffset), false));
                                auto es = std::make_unique<HIRExprStmt>();
                                es->expr = std::move(dCall);
                                cleanup->cleanupBody.push_back(std::move(es));
                                selfRef(selfRef, miIdx + 1u, cleanup->tryBody);
                                outVec.push_back(std::move(cleanup));
                            } else {
                                selfRef(selfRef, miIdx + 1u, outVec);
                            }
                        };
                        // [ISO/IEC 14882:2024 §11.9.3] Emit NSDMIs for own scalar/pointer fields omitted from member-initializer list.
                        std::unordered_set<std::string> explicitMembers;
                        for (const MemberInit& mi : fn->memberInits) {
                            explicitMembers.insert(mi.memberName);
                        }
                        auto makeMemberPtr = [&](uint64_t off) -> std::unique_ptr<HIRExpr> {
                            auto basePtr = std::make_unique<HIRLocalRef>();
                            basePtr->type = TypeKind::Int64;
                            basePtr->richType.base = BaseTypeKind::UInt64;
                            basePtr->localIndex = 0;
                            return state.adjustPtrStatic(
                                std::move(basePtr),
                                static_cast<int64_t>(off),
                                false);
                        };
                        for (size_t fi = ownStart; fi < ownEnd; ++fi) {
                            const StructField& field = ownerSd->fields[fi];
                            if (explicitMembers.contains(field.name)) {
                                continue;
                            }
                            if (field.type.isArray()) {
                                if (const auto* il = dynamic_cast<const InitListExpr*>(field.defaultInit);
                                    il != nullptr && il->elements.empty()) {
                                    state.emitZeroBytes(
                                        makeMemberPtr(field.offsetBytes),
                                        state.sizeOfType(field.type),
                                        hirFn.body);
                                }
                                continue;
                            }
                            if (field.type.base == BaseTypeKind::Struct && !field.type.isPointer()
                                && !field.type.isReference) {
                                const StructDecl* mSd = findStructDecl(tu, field.type.structName);
                                if (field.defaultInit != nullptr) {
                                    const auto* il = dynamic_cast<const InitListExpr*>(field.defaultInit);
                                    if (il != nullptr && il->elements.empty()) {
                                        const auto ctorIt = (mSd != nullptr)
                                            ? module.mangledSymbols.find(mSd->qualifiedName + "::__ctor#0")
                                            : module.mangledSymbols.end();
                                        if (mSd != nullptr && ctorIt != module.mangledSymbols.end()) {
                                            auto mCall = std::make_unique<HIRCallExpr>();
                                            mCall->type = TypeKind::Void;
                                            mCall->richType = Type::fromTypeKind(TypeKind::Void);
                                            mCall->calleeSymbol = ctorIt->second;
                                            mCall->args.push_back(makeMemberPtr(field.offsetBytes));
                                            mCall->callArgABIs.push_back(SysVParamABI { });
                                            auto es = std::make_unique<HIRExprStmt>();
                                            es->expr = std::move(mCall);
                                            hirFn.body.push_back(std::move(es));
                                        } else {
                                            state.emitZeroBytes(
                                                makeMemberPtr(field.offsetBytes),
                                                state.sizeOfType(field.type),
                                                hirFn.body);
                                            if (mSd != nullptr && mSd != ownerSd) {
                                                state.emitStructDefaultMemberInits(
                                                    mSd,
                                                    0u,
                                                    field.offsetBytes,
                                                    { },
                                                    true,
                                                    hirFn.body,
                                                    true);
                                            }
                                        }
                                    } else {
                                        state.emitCopyBytes(
                                            makeMemberPtr(field.offsetBytes),
                                            state.lowerStructAddr(field.defaultInit),
                                            state.sizeOfType(field.type),
                                            hirFn.body);
                                    }
                                } else if (mSd != nullptr && mSd != ownerSd) {
                                    // [ISO/IEC 14882:2024 §11.9.3/9] Default-initialize omitted struct members.
                                    if (const auto ctorIt = module.mangledSymbols.find(mSd->qualifiedName + "::__ctor#0");
                                        ctorIt != module.mangledSymbols.end()) {
                                        auto mCall = std::make_unique<HIRCallExpr>();
                                        mCall->type = TypeKind::Void;
                                        mCall->richType = Type::fromTypeKind(TypeKind::Void);
                                        mCall->calleeSymbol = ctorIt->second;
                                        mCall->args.push_back(makeMemberPtr(field.offsetBytes));
                                        mCall->callArgABIs.push_back(SysVParamABI { });
                                        auto es = std::make_unique<HIRExprStmt>();
                                        es->expr = std::move(mCall);
                                        hirFn.body.push_back(std::move(es));
                                    } else if (state.structHasAnyNsdmi(mSd)) {
                                        state.emitStructDefaultMemberInits(
                                            mSd,
                                            0u,
                                            field.offsetBytes,
                                            { },
                                            false,
                                            hirFn.body,
                                            true);
                                    }
                                }
                                continue;
                            }
                            if (field.defaultInit == nullptr) {
                                continue;
                            }
                            const Expr* initExpr = field.defaultInit;
                            bool zeroInit = false;
                            if (const auto* il = dynamic_cast<const InitListExpr*>(initExpr)) {
                                if (il->elements.empty()) {
                                    zeroInit = true;
                                } else if (il->elements.size() == 1) {
                                    initExpr = il->elements[0];
                                } else {
                                    continue;
                                }
                            }
                            auto basePtr = std::make_unique<HIRLocalRef>();
                            basePtr->type = TypeKind::Int64;
                            basePtr->richType.base = BaseTypeKind::UInt64;
                            basePtr->localIndex = 0;
                            auto store = std::make_unique<HIRStoreMemExpr>();
                            store->type = field.type.toTypeKind();
                            store->richType = field.type;
                            store->address = state.adjustPtrStatic(
                                std::move(basePtr),
                                static_cast<int64_t>(field.offsetBytes),
                                false);
                            if (zeroInit) {
                                auto z = std::make_unique<HIRIntConst>();
                                z->type = TypeKind::Int64;
                                z->richType.base = BaseTypeKind::Int64;
                                z->value = 0;
                                store->value = state.wrapImplicitCast(std::move(z), field.type);
                            } else {
                                store->value = state.wrapImplicitCast(state.lowerExpr(initExpr), field.type);
                            }
                            store->sizeBytes = static_cast<uint8_t>(field.type.scalarSizeBytes());
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(store);
                            hirFn.body.push_back(std::move(es));
                        }
                        lowerMemberInitsAndBody(lowerMemberInitsAndBody, 0u, hirFn.body);
                    }
                }
            }

            if (!(fn->isConstructor && !fn->isDelegatingCtor && !fn->ownerStruct.empty() && findStructDecl(tu, fn->ownerStruct) != nullptr)) {
                const StructDecl* dtorOwner = fn->isDestructor ? findStructDecl(tu, fn->ownerStruct) : nullptr;
                state.setDestructorStruct(dtorOwner, emitVirtualBases);
                state.pushDtorScope();
                state.lowerStmtListWithCleanup(fn->body->statements, 0u, hirFn.body);
                state.popAndDestroyScope(hirFn.body);
                if (dtorOwner != nullptr
                    && (hirFn.body.empty() || dynamic_cast<const HIRReturnStmt*>(hirFn.body.back().get()) == nullptr)) {
                    state.emitDestroyStructMembersAndBase(dtorOwner, hirFn.body);
                }
            }
            if (fn->isFunctionTryBlock && !fn->functionTryCatches.empty()) {
                auto ftb = std::make_unique<HIRTryStmt>();
                ftb->tryBody = std::move(hirFn.body);
                for (const CatchClause& cc : fn->functionTryCatches) {
                    ftb->handlers.push_back(state.lowerCatchClause(cc, fn->isConstructor || fn->isDestructor));
                }
                hirFn.body.clear();
                hirFn.body.push_back(std::move(ftb));
            }
            if (hirFn.isNoexcept && !abi.target().noExceptions && !abi.target().isFreestanding) {
                // [ISO/IEC 14882:2024 §14.5] Omit noexcept terminate landing pads under -fno-exceptions and freestanding mode.
                auto noexcWrap = std::make_unique<HIRTryStmt>();
                noexcWrap->isNoexceptTerminate = true;
                noexcWrap->tryBody = std::move(hirFn.body);
                hirFn.body.clear();
                hirFn.body.push_back(std::move(noexcWrap));
            }
        }
        module.functions.push_back(std::move(hirFn));
    };

    if (fn->isConstructor) {
        const StructDecl* ownerSd = findStructDecl(tu, fn->ownerStruct);
        if (ownerSd != nullptr && !ownerSd->virtualBases.empty()) {
            lowerSingleVariant(CtorDtorVariant::Base, false);
        }
        lowerSingleVariant(CtorDtorVariant::Complete, true);
    } else if (fn->isDestructor) {
        // [Itanium C++ ABI §5.1.4] Emit D2 base-subobject destructor when class has virtual bases.
        const StructDecl* ownerSd = findStructDecl(tu, fn->ownerStruct);
        if (ownerSd != nullptr && !ownerSd->virtualBases.empty()) {
            lowerSingleVariant(CtorDtorVariant::Base, false);
        }
        lowerSingleVariant(CtorDtorVariant::Complete, true);
        if (fn->isVirtual && !fn->isDeclarationOnly && fn->body != nullptr && !fn->ownerStruct.empty()) {
            // [Itanium C++ ABI §2.5.2] Emit D0 deleting destructor: calls D1(this) then _ZdlPv(this).
            HIRFunction d0Fn;
            d0Fn.sourceName = fn->name;
            d0Fn.symbolName = abi.mangleDtorSymbol(*fn, CtorDtorVariant::Deleting);
            d0Fn.returnType = TypeKind::Void;
            d0Fn.returnRichType = Type::fromTypeKind(TypeKind::Void);
            d0Fn.hasBody = true;
            d0Fn.comdatGroup = d0Fn.symbolName;
            d0Fn.isWeak = true;

            Type u64T { };
            u64T.base = BaseTypeKind::UInt64;
            d0Fn.paramTypes.push_back(TypeKind::Int64);
            d0Fn.paramRichTypes.push_back(u64T);
            d0Fn.paramABIs.push_back(SysVParamABI { });
            d0Fn.localTypes.push_back(TypeKind::Int64);
            d0Fn.localRichTypes.push_back(u64T);
            d0Fn.localSizes.push_back(8u);

            auto d1Call = std::make_unique<HIRCallExpr>();
            d1Call->type = TypeKind::Void;
            d1Call->richType = Type::fromTypeKind(TypeKind::Void);
            d1Call->calleeSymbol = abi.mangleDtorSymbol(*fn, CtorDtorVariant::Complete);
            auto this1 = std::make_unique<HIRLocalRef>();
            this1->type = TypeKind::Int64;
            this1->richType = u64T;
            this1->localIndex = 0;
            d1Call->args.push_back(std::move(this1));
            d1Call->callArgABIs.push_back(SysVParamABI { });
            auto es1 = std::make_unique<HIRExprStmt>();
            es1->expr = std::move(d1Call);
            d0Fn.body.push_back(std::move(es1));

            auto delCall = std::make_unique<HIRCallExpr>();
            delCall->type = TypeKind::Void;
            delCall->richType = Type::fromTypeKind(TypeKind::Void);
            delCall->calleeSymbol = "_ZdlPv";
            auto this2 = std::make_unique<HIRLocalRef>();
            this2->type = TypeKind::Int64;
            this2->richType = u64T;
            this2->localIndex = 0;
            delCall->args.push_back(std::move(this2));
            delCall->callArgABIs.push_back(SysVParamABI { });
            auto es2 = std::make_unique<HIRExprStmt>();
            es2->expr = std::move(delCall);
            d0Fn.body.push_back(std::move(es2));

            d0Fn.body.push_back(std::make_unique<HIRReturnStmt>());
            module.functions.push_back(std::move(d0Fn));
        }
    } else {
        lowerSingleVariant(CtorDtorVariant::Complete, true);
    }
}

} // namespace compiler::hir_detail

namespace compiler {

using hir_detail::appendIntBytes;
using hir_detail::computeVtableLayout;
using hir_detail::ensureTypeInfoGlobals;
using hir_detail::findDirectBaseSubobjOffset;
using hir_detail::findFunctionDecl;
using hir_detail::findStructDecl;
using hir_detail::lowerFunctionDecl;
using hir_detail::LoweringState;
using hir_detail::VtableLayoutInfo;
using hir_detail::writeInt64LE;

HIRModule HIRLowerer::lower(const TranslationUnit& tu, const ABIInfo& abi)
{
    HIRModule module;

    // 1. Register function ELF symbols (free functions + struct methods).
    for (const FunctionDecl* fn : tu.functions) {
        const std::string& qname = fn->qualifiedName.empty() ? fn->name : fn->qualifiedName;
        module.mangledSymbols[qname] = abi.mangleItaniumSymbol(*fn);
        if (fn->name != qname && !module.mangledSymbols.contains(fn->name)) {
            module.mangledSymbols[fn->name] = module.mangledSymbols[qname];
        }
    }
    for (const StructDecl* sd : tu.structs) {
        for (const FunctionDecl* method : sd->methods) {
            const std::string& qname = method->qualifiedName.empty() ? method->name : method->qualifiedName;
            const std::string sym = abi.mangleItaniumSymbol(*method);
            const std::string argcKey = qname + "#" + std::to_string(method->params.size());
            if (method->isConstMethod) {
                module.mangledSymbols[qname + "#const"] = sym;
                if (!module.mangledSymbols.contains(qname)) {
                    module.mangledSymbols[qname] = sym;
                }
                if (!module.mangledSymbols.contains(argcKey)) {
                    module.mangledSymbols[argcKey] = sym;
                }
            } else {
                module.mangledSymbols[qname] = sym;
                module.mangledSymbols[argcKey] = sym;
            }
            if (method->isConstructor) {
                const std::string ctorKey = sd->qualifiedName + "::__ctor";
                const std::string ctorArgcKey = ctorKey + "#" + std::to_string(method->params.size());
                module.mangledSymbols[ctorKey] = sym;
                module.mangledSymbols[ctorArgcKey] = sym;
            }
        }
        for (const FunctionDecl* friendFn : sd->friendFunctions) {
            const std::string& qname = friendFn->qualifiedName.empty() ? friendFn->name : friendFn->qualifiedName;
            const std::string sym = abi.mangleItaniumSymbol(*friendFn);
            module.mangledSymbols[qname] = sym;
            if (friendFn->name != qname && !module.mangledSymbols.contains(friendFn->name)) {
                module.mangledSymbols[friendFn->name] = sym;
            }
        }
    }

    // 2. Lower global variables into .rodata, .data, .bss, and .init_array for dynamic init.
    std::unordered_map<std::string, std::string> globalSymbols;
    std::vector<const GlobalVarDecl*> dynamicGlobals;
    auto resolveStaticAddrExpr = [&](const Expr* e, std::string& outSym, int64_t& outAddend) -> bool {
        if (e == nullptr) {
            return false;
        }
        auto lookupSym = [&](const std::string& name, bool isFnHint) -> bool {
            if (isFnHint || !globalSymbols.contains(name)) {
                if (const auto mit = module.mangledSymbols.find(name); mit != module.mangledSymbols.end()) {
                    outSym = mit->second;
                    outAddend = 0;
                    return true;
                }
            }
            if (const auto git = globalSymbols.find(name); git != globalSymbols.end()) {
                outSym = git->second;
                outAddend = 0;
                return true;
            }
            return false;
        };
        if (const auto* un = dynamic_cast<const UnaryExpr*>(e); un != nullptr && un->op == UnaryOp::AddressOf) {
            if (const auto* dref = dynamic_cast<const DeclRefExpr*>(un->operand)) {
                return lookupSym(dref->name, dref->richType.base == BaseTypeKind::Function);
            }
            if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(un->operand)) {
                return lookupSym(qref->resolvedQualifiedName, qref->richType.base == BaseTypeKind::Function);
            }
            return false;
        }
        if (const auto* dref = dynamic_cast<const DeclRefExpr*>(e)) {
            if (dref->richType.base == BaseTypeKind::Function) {
                return lookupSym(dref->name, true);
            }
            if (dref->richType.isArray()) {
                return lookupSym(dref->name, false);
            }
            return false;
        }
        if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(e)) {
            if (qref->richType.base == BaseTypeKind::Function) {
                return lookupSym(qref->resolvedQualifiedName, true);
            }
            if (qref->richType.isArray()) {
                return lookupSym(qref->resolvedQualifiedName, false);
            }
            return false;
        }
        return false;
    };
    auto isStaticLiteralExpr = [&](const Expr* e, bool allowAddrReloc = false) -> bool {
        if (e == nullptr) {
            return true;
        }
        if (dynamic_cast<const IntLiteralExpr*>(e) != nullptr
            || dynamic_cast<const FloatLiteralExpr*>(e) != nullptr
            || dynamic_cast<const BoolLiteralExpr*>(e) != nullptr
            || dynamic_cast<const StringLiteralExpr*>(e) != nullptr
            || dynamic_cast<const NullLiteralExpr*>(e) != nullptr
            || e->hasConstValue) {
            return true;
        }
        if (const auto* un = dynamic_cast<const UnaryExpr*>(e); un != nullptr && un->op == UnaryOp::Negate) {
            return dynamic_cast<const IntLiteralExpr*>(un->operand) != nullptr
                || dynamic_cast<const FloatLiteralExpr*>(un->operand) != nullptr;
        }
        if (allowAddrReloc) {
            std::string relSym;
            int64_t relAddend = 0;
            if (resolveStaticAddrExpr(e, relSym, relAddend)) {
                return true;
            }
        }
        return false;
    };

    for (const GlobalVarDecl* gv : tu.globals) {
        if (gv->isExtern) {
            globalSymbols[gv->qualifiedName] = gv->qualifiedName;
            globalSymbols[gv->name] = gv->qualifiedName;
            if (gv->isWeak) {
                module.weakUndefSymbols.push_back(gv->qualifiedName);
            }
            continue;
        }
        const std::string& sym = gv->qualifiedName;
        globalSymbols[gv->qualifiedName] = sym;
        globalSymbols[gv->name] = sym;

        uint64_t elemSz = gv->type.isReference ? 8u : gv->type.scalarSizeBytes();
        uint64_t align = gv->type.isReference ? 8u : gv->type.scalarAlignBytes();
        const StructDecl* gvSd = nullptr;
        if (!gv->type.isReference && gv->type.base == BaseTypeKind::Struct && gv->type.pointerDepth == 0) {
            if (const StructDecl* sd = findStructDecl(tu, gv->type.structName); sd != nullptr) {
                elemSz = sd->sizeBytes;
                align = sd->alignBytes;
                gvSd = sd;
            }
        }
        uint64_t totalCount = 1u;
        if (!gv->type.isReference && gv->type.arrayLength > 0) {
            bool walkedCanonical = false;
            if (tu.typeSystem != nullptr && gv->type.canonicalType.isValid()) {
                QualType cur = gv->type.canonicalType;
                bool first = true;
                while (cur.isValid() && tu.typeSystem->kindOf(cur) == TypeNodeKind::Array) {
                    walkedCanonical = true;
                    const auto& arrNode = tu.typeSystem->nodeOf(cur.id);
                    const uint64_t dim = (arrNode.arrayLength > 0) ? arrNode.arrayLength : (first ? gv->type.arrayLength : 1u);
                    if (dim > 0) {
                        totalCount *= dim;
                    }
                    cur = arrNode.elementType;
                    first = false;
                }
            }
            if (!walkedCanonical) {
                totalCount = gv->type.arrayLength;
            }
        }
        const uint64_t totalSz = elemSz * totalCount;
        const bool isConstData = gv->isConstexpr || gv->type.isConst;
        const bool hasInit = (gv->initializer != nullptr) || !gv->initValues.empty();
        const bool allowAddrReloc = gvSd == nullptr && !gv->isThreadLocal
            && (gv->type.isPointer() || gv->type.base == BaseTypeKind::Function
                || (gv->type.isArray() && elemSz == 8u));
        bool isDynamic = !gv->hasConstInitBytes
            && (gv->resolvedCtorDecl != nullptr
                || (gvSd != nullptr && gvSd->hasDestructor)
                || (gv->initializer != nullptr && !isStaticLiteralExpr(gv->initializer, allowAddrReloc)));
        std::string staticRefTargetSym;
        int64_t staticRefAddend = 0;
        bool hasStaticRefReloc = false;
        if (gv->type.isReference && gv->initializer != nullptr) {
            const Expr* refBase = gv->initializer;
            int64_t refIdx = 0;
            uint64_t refElemSz = 0;
            if (const auto* sub = dynamic_cast<const SubscriptExpr*>(gv->initializer)) {
                refBase = sub->base;
                if (sub->index != nullptr) {
                    if (const auto* il = dynamic_cast<const IntLiteralExpr*>(sub->index)) {
                        refIdx = il->value;
                    } else if (sub->index->hasConstValue) {
                        refIdx = sub->index->constValue;
                    }
                }
                if (sub->richType.base == BaseTypeKind::Struct && sub->richType.pointerDepth == 0) {
                    if (const StructDecl* sd = findStructDecl(tu, sub->richType.structName); sd != nullptr) {
                        refElemSz = sd->sizeBytes;
                    }
                } else {
                    refElemSz = sub->richType.scalarSizeBytes();
                }
            }
            if (const auto* dref = dynamic_cast<const DeclRefExpr*>(refBase)) {
                const auto git = globalSymbols.find(dref->name);
                if (git != globalSymbols.end()) {
                    staticRefTargetSym = git->second;
                    staticRefAddend = refIdx * static_cast<int64_t>(refElemSz);
                    hasStaticRefReloc = true;
                    isDynamic = false;
                }
            } else if (const auto* qref = dynamic_cast<const QualifiedRefExpr*>(refBase)) {
                const auto git = globalSymbols.find(qref->resolvedQualifiedName);
                if (git != globalSymbols.end()) {
                    staticRefTargetSym = git->second;
                    staticRefAddend = refIdx * static_cast<int64_t>(refElemSz);
                    hasStaticRefReloc = true;
                    isDynamic = false;
                }
            }
        }
        if (!isDynamic && !gv->hasConstInitBytes && !gv->initValues.empty()) {
            for (const Expr* elem : gv->initValues) {
                if (!isStaticLiteralExpr(elem, allowAddrReloc)) {
                    isDynamic = true;
                    break;
                }
            }
        }

        HIRGlobal hg;
        hg.symbolName = sym;
        hg.sizeBytes = totalSz;
        if (gv->isStatic && !gv->isWeak) {
            // [ISO/IEC 14882:2024 §6.6/3] File-scope static and anonymous-namespace variables have internal linkage.
            hg.isLocal = true;
        } else if (gv->isWeak || gv->isInline) {
            // [ISO/IEC 14882:2024 §9.2.8] Inline and weak globals use COMDAT weak linkage.
            hg.isWeak = true;
            hg.comdatGroup = sym;
        } else if ((gv->isConstexpr || gv->type.isConst) && !gv->isExtern && !gv->hasExplicitExtern) {
            // [ISO/IEC 14882:2024 §6.6/3] Non-inline const/constexpr namespace-scope variables have internal linkage.
            hg.isLocal = true;
        }
        hg.alignBytes = align;
        const auto* tlsZeroInt = dynamic_cast<const IntLiteralExpr*>(gv->initializer);
        const bool isZeroTlsInit = gv->isThreadLocal && gv->initializer != nullptr
            && !isDynamic
            && ((gv->initializer->hasConstValue && gv->initializer->constValue == 0)
                || (tlsZeroInt != nullptr && tlsZeroInt->value == 0));
        bool constInitAllZero = false;
        if (gv->hasConstInitBytes) {
            constInitAllZero = true;
            for (uint8_t b : gv->constInitBytes) {
                if (b != 0u) {
                    constInitAllZero = false;
                    break;
                }
            }
        }
        if ((!hasInit && !gv->hasConstInitBytes) || isDynamic || isZeroTlsInit || constInitAllZero) {
            hg.section = gv->isThreadLocal ? SectionKind::TBss : SectionKind::Bss;
            if (isDynamic) {
                dynamicGlobals.push_back(gv);
            }
        } else if (gv->hasConstInitBytes) {
            hg.section = gv->isThreadLocal ? SectionKind::TData : (isConstData ? SectionKind::Rodata : SectionKind::Data);
            hg.bytes = gv->constInitBytes;
            while (hg.bytes.size() < totalSz) {
                hg.bytes.push_back(0u);
            }
        } else {
            hg.section = gv->isThreadLocal ? SectionKind::TData : (isConstData ? SectionKind::Rodata : SectionKind::Data);
            auto encodeScalar = [&](const Expr* e, uint64_t w) {
                // [ISO/IEC 14882:2024 §6.9.3.2] Emit static symbol relocation for constant pointer and function address initializers.
                if (w == 8u) {
                    std::string relSym;
                    int64_t relAddend = 0;
                    if (resolveStaticAddrExpr(e, relSym, relAddend)) {
                        hg.relocations.push_back(HIRDataReloc { hg.bytes.size(), std::move(relSym), relAddend });
                        appendIntBytes(hg.bytes, 0ULL, 8u);
                        return;
                    }
                }
                uint64_t val = 0;
                if (const auto* il = dynamic_cast<const IntLiteralExpr*>(e)) {
                    val = static_cast<uint64_t>(il->value);
                } else if (const auto* fl = dynamic_cast<const FloatLiteralExpr*>(e)) {
                    if (w == 4) {
                        val = static_cast<uint64_t>(std::bit_cast<uint32_t>(static_cast<float>(fl->value)));
                    } else {
                        val = static_cast<uint64_t>(std::bit_cast<uint64_t>(fl->value));
                    }
                } else if (const auto* un = dynamic_cast<const UnaryExpr*>(e); un != nullptr && un->op == UnaryOp::Negate) {
                    if (const auto* il = dynamic_cast<const IntLiteralExpr*>(un->operand)) {
                        val = static_cast<uint64_t>(-il->value);
                    } else if (const auto* fl = dynamic_cast<const FloatLiteralExpr*>(un->operand)) {
                        const double neg = -fl->value;
                        if (w == 4) {
                            val = static_cast<uint64_t>(std::bit_cast<uint32_t>(static_cast<float>(neg)));
                        } else {
                            val = static_cast<uint64_t>(std::bit_cast<uint64_t>(neg));
                        }
                    }
                } else if (const auto* bl = dynamic_cast<const BoolLiteralExpr*>(e)) {
                    val = bl->value ? 1ULL : 0ULL;
                } else if (dynamic_cast<const NullLiteralExpr*>(e) != nullptr) {
                    val = 0ULL;
                } else if (e != nullptr && e->hasConstValue) {
                    val = static_cast<uint64_t>(e->constValue);
                }
                appendIntBytes(hg.bytes, val, w);
            };
            if (hasStaticRefReloc) {
                hg.bytes.assign(8u, 0u);
                hg.relocations.push_back(HIRDataReloc { 0u, std::move(staticRefTargetSym), staticRefAddend });
            } else if (const auto* sl = dynamic_cast<const StringLiteralExpr*>(gv->initializer)) {
                hg.bytes.assign(sl->value.begin(), sl->value.end());
                hg.bytes.push_back(0u);
                if (hg.sizeBytes < hg.bytes.size()) {
                    hg.sizeBytes = hg.bytes.size();
                }
                while (hg.bytes.size() < hg.sizeBytes) {
                    hg.bytes.push_back(0u);
                }
            } else if (gv->initializer != nullptr) {
                encodeScalar(gv->initializer, totalSz);
            } else {
                for (const Expr* elem : gv->initValues) {
                    encodeScalar(elem, elemSz);
                }
                while (hg.bytes.size() < totalSz) {
                    hg.bytes.push_back(0u);
                }
            }
        }
        if (!hg.relocations.empty() && hg.section == SectionKind::Rodata) {
            // Keep relocated globals in writable .data to avoid TEXTREL in PIC/PIE objects.
            hg.section = SectionKind::Data;
        }
        module.globals.push_back(std::move(hg));
    }

    // 2b. Emit Itanium ABI RTTI (_ZTS, _ZTI), vtable (_ZTV), and thunks for polymorphic classes.
    std::unordered_set<std::string> emittedRtti;
    std::unordered_set<std::string> emittedThunks;
    for (const StructDecl* sd : tu.structs) {
        if (!sd->isPolymorphic && sd->virtualBases.empty()) {
            continue;
        }
        Type stT { };
        stT.base = BaseTypeKind::Struct;
        stT.structName = sd->qualifiedName;
        const std::string rttiSym = ensureTypeInfoGlobals(stT, tu, module, emittedRtti, abi);
        const std::string ztvSym = abi.mangleVtableSymbol(sd->qualifiedName);
        if (!emittedRtti.contains(ztvSym)) {
            emittedRtti.insert(ztvSym);
            const VtableLayoutInfo vtblInfo = computeVtableLayout(sd, tu);
            HIRGlobal vtbl;
            vtbl.symbolName = ztvSym;
            vtbl.section = SectionKind::Rodata;
            vtbl.sizeBytes = vtblInfo.totalBytes;
            vtbl.alignBytes = 8;
            vtbl.bytes.assign(vtblInfo.totalBytes, 0u);
            vtbl.comdatGroup = ztvSym;
            vtbl.isWeak = true;

            // Emit primary vtable vbase_offset entries, RTTI, and slots.
            for (size_t k = 0; k < sd->virtualBases.size(); ++k) {
                const uint64_t slotOff = vtblInfo.primaryAddrPoint - (24u + k * 8u);
                writeInt64LE(vtbl.bytes, slotOff, static_cast<int64_t>(sd->virtualBases[k].offsetBytes));
            }
            vtbl.relocations.push_back(HIRDataReloc { vtblInfo.primaryAddrPoint - 8u, rttiSym, 0 });
            for (size_t i = 0; i < sd->vtableMethods.size(); ++i) {
                const FunctionDecl* vm = sd->vtableMethods[i];
                if (vm != nullptr && !vm->isPureVirtual) {
                    std::string slotSym;
                    if (vm->isDestructor) {
                        const bool isDeletingSlot = (i > 0 && sd->vtableMethods[i - 1u] == vm);
                        slotSym = abi.mangleDtorSymbol(
                            *vm,
                            isDeletingSlot ? CtorDtorVariant::Deleting : CtorDtorVariant::Complete);
                    } else {
                        slotSym = abi.mangleItaniumSymbol(*vm);
                    }
                    vtbl.relocations.push_back(HIRDataReloc {
                        vtblInfo.primaryAddrPoint + i * 8u,
                        std::move(slotSym),
                        0 });
                }
            }

            // Emit secondary vtables and this-adjusting thunks.
            auto findVBaseCompleteOff = [&](const std::string& vbName) -> int64_t {
                for (const BaseSubobjectInfo& vb : sd->virtualBases) {
                    if (vb.baseQualifiedName == vbName) {
                        return static_cast<int64_t>(vb.offsetBytes);
                    }
                }
                return 0;
            };
            auto emitThunkAndReloc = [&](uint64_t slotByteOff, const FunctionDecl* vm, uint64_t subobjOff, bool isDeletingSlot) {
                const std::string targetSym = vm->isDestructor
                    ? abi.mangleDtorSymbol(*vm, isDeletingSlot ? CtorDtorVariant::Deleting : CtorDtorVariant::Complete)
                    : abi.mangleItaniumSymbol(*vm);
                int64_t ownerOff = 0;
                if (vm->ownerStruct != sd->qualifiedName && !vm->ownerStruct.empty()) {
                    ownerOff = static_cast<int64_t>(findDirectBaseSubobjOffset(sd, vm->ownerStruct));
                    if (ownerOff == 0) {
                        for (const BaseSubobjectInfo& vb : sd->virtualBases) {
                            if (vb.baseQualifiedName == vm->ownerStruct) {
                                ownerOff = static_cast<int64_t>(vb.offsetBytes);
                                break;
                            }
                        }
                    }
                }
                const int64_t delta = ownerOff - static_cast<int64_t>(subobjOff);
                if (delta == 0 && !(isDeletingSlot && subobjOff != 0u)) {
                    vtbl.relocations.push_back(HIRDataReloc { slotByteOff, targetSym, 0 });
                    return;
                }
                if (isDeletingSlot && subobjOff != 0u) {
                    const std::string d1Sym = abi.mangleDtorSymbol(*vm, CtorDtorVariant::Complete);
                    const std::string thunkSym = abi.mangleNonVirtualThunkSymbol(-static_cast<int64_t>(subobjOff), targetSym);
                    if (emittedThunks.insert(thunkSym).second) {
                        HIRFunction thk;
                        thk.sourceName = thunkSym;
                        thk.symbolName = thunkSym;
                        thk.returnType = TypeKind::Void;
                        thk.returnRichType = Type::fromTypeKind(TypeKind::Void);
                        thk.hasBody = true;
                        thk.comdatGroup = thunkSym;
                        thk.isWeak = true;

                        Type u64T { };
                        u64T.base = BaseTypeKind::UInt64;
                        Type i64T { };
                        i64T.base = BaseTypeKind::Int64;
                        thk.paramTypes.push_back(TypeKind::Int64);
                        thk.paramRichTypes.push_back(u64T);
                        thk.localTypes.push_back(TypeKind::Int64);
                        thk.localRichTypes.push_back(u64T);
                        thk.localSizes.push_back(8u);

                        auto makeAdj = [&](int64_t adjVal) -> std::unique_ptr<HIRExpr> {
                            auto thisRef = std::make_unique<HIRLocalRef>();
                            thisRef->type = TypeKind::Int64;
                            thisRef->richType = u64T;
                            thisRef->localIndex = 0;
                            auto deltaC = std::make_unique<HIRIntConst>();
                            deltaC->type = TypeKind::Int64;
                            deltaC->richType = i64T;
                            deltaC->value = adjVal;
                            auto bin = std::make_unique<HIRBinaryExpr>();
                            bin->type = TypeKind::Int64;
                            bin->richType = u64T;
                            bin->op = BinaryOp::Add;
                            bin->lhs = std::move(thisRef);
                            bin->rhs = std::move(deltaC);
                            return bin;
                        };

                        auto d1Call = std::make_unique<HIRCallExpr>();
                        d1Call->type = TypeKind::Void;
                        d1Call->richType = Type::fromTypeKind(TypeKind::Void);
                        d1Call->calleeSymbol = d1Sym;
                        d1Call->args.push_back(makeAdj(delta));
                        auto es1 = std::make_unique<HIRExprStmt>();
                        es1->expr = std::move(d1Call);
                        thk.body.push_back(std::move(es1));

                        auto delCall = std::make_unique<HIRCallExpr>();
                        delCall->type = TypeKind::Void;
                        delCall->richType = Type::fromTypeKind(TypeKind::Void);
                        delCall->calleeSymbol = "_ZdlPv";
                        delCall->args.push_back(makeAdj(-static_cast<int64_t>(subobjOff)));
                        auto es2 = std::make_unique<HIRExprStmt>();
                        es2->expr = std::move(delCall);
                        thk.body.push_back(std::move(es2));
                        thk.body.push_back(std::make_unique<HIRReturnStmt>());
                        module.functions.push_back(std::move(thk));
                    }
                    vtbl.relocations.push_back(HIRDataReloc { slotByteOff, thunkSym, 0 });
                    return;
                }
                const std::string thunkSym = abi.mangleNonVirtualThunkSymbol(delta, targetSym);
                if (emittedThunks.insert(thunkSym).second) {
                    HIRFunction thk;
                    thk.sourceName = thunkSym;
                    thk.symbolName = thunkSym;
                    thk.returnType = vm->returnType;
                    thk.returnRichType = vm->returnRichType;
                    thk.hasBody = true;
                    thk.comdatGroup = thunkSym;
                    thk.isWeak = true;

                    Type u64T { };
                    u64T.base = BaseTypeKind::UInt64;
                    Type i64T { };
                    i64T.base = BaseTypeKind::Int64;
                    thk.paramTypes.push_back(TypeKind::Int64);
                    thk.paramRichTypes.push_back(u64T);
                    thk.localTypes.push_back(TypeKind::Int64);
                    thk.localRichTypes.push_back(u64T);
                    thk.localSizes.push_back(8u);

                    for (const ParamDecl& p : vm->params) {
                        thk.paramTypes.push_back(p.type);
                        thk.paramRichTypes.push_back(p.richType);
                        thk.localTypes.push_back(p.type);
                        thk.localRichTypes.push_back(p.richType);
                        thk.localSizes.push_back(p.richType.isPointer() || p.richType.isReference ? 8u : p.richType.scalarSizeBytes());
                    }

                    auto fwd = std::make_unique<HIRCallExpr>();
                    fwd->type = vm->returnType;
                    fwd->richType = vm->returnRichType;
                    fwd->calleeSymbol = targetSym;

                    auto thisRef = std::make_unique<HIRLocalRef>();
                    thisRef->type = TypeKind::Int64;
                    thisRef->richType = u64T;
                    thisRef->localIndex = 0;
                    auto deltaC = std::make_unique<HIRIntConst>();
                    deltaC->type = TypeKind::Int64;
                    deltaC->richType = i64T;
                    deltaC->value = delta;
                    auto adjThis = std::make_unique<HIRBinaryExpr>();
                    adjThis->type = TypeKind::Int64;
                    adjThis->richType = u64T;
                    adjThis->op = BinaryOp::Add;
                    adjThis->lhs = std::move(thisRef);
                    adjThis->rhs = std::move(deltaC);
                    fwd->args.push_back(std::move(adjThis));

                    for (size_t pi = 0; pi < vm->params.size(); ++pi) {
                        auto pr = std::make_unique<HIRLocalRef>();
                        pr->type = vm->params[pi].type;
                        pr->richType = vm->params[pi].richType;
                        pr->localIndex = static_cast<uint32_t>(pi + 1u);
                        fwd->args.push_back(std::move(pr));
                    }

                    if (vm->returnType == TypeKind::Void && !vm->returnRichType.isPointer() && !vm->returnRichType.isReference) {
                        auto es = std::make_unique<HIRExprStmt>();
                        es->expr = std::move(fwd);
                        thk.body.push_back(std::move(es));
                        thk.body.push_back(std::make_unique<HIRReturnStmt>());
                    } else {
                        auto ret = std::make_unique<HIRReturnStmt>();
                        ret->value = std::move(fwd);
                        thk.body.push_back(std::move(ret));
                    }
                    module.functions.push_back(std::move(thk));
                }
                vtbl.relocations.push_back(HIRDataReloc { slotByteOff, thunkSym, 0 });
            };

            std::vector<bool> secEmitted(sd->secondaryVtables.size(), false);
            auto emitSecVtable = [&](const BaseSubobjectInfo& sub) {
                if (sub.vptrIndex <= 0) {
                    return;
                }
                const size_t secIdx = static_cast<size_t>(sub.vptrIndex - 1);
                if (secIdx >= sd->secondaryVtables.size() || secEmitted[secIdx]) {
                    return;
                }
                secEmitted[secIdx] = true;
                const uint64_t addrPt = vtblInfo.secAddrPoints[secIdx];
                const StructDecl* subSd = findStructDecl(tu, sub.baseQualifiedName);
                if (subSd != nullptr) {
                    for (size_t k = 0; k < subSd->virtualBases.size(); ++k) {
                        const int64_t vbOff = findVBaseCompleteOff(subSd->virtualBases[k].baseQualifiedName);
                        const uint64_t slotOff = addrPt - (24u + k * 8u);
                        writeInt64LE(vtbl.bytes, slotOff, vbOff - static_cast<int64_t>(sub.offsetBytes));
                    }
                }
                writeInt64LE(vtbl.bytes, addrPt - 16u, -static_cast<int64_t>(sub.offsetBytes));
                vtbl.relocations.push_back(HIRDataReloc { addrPt - 8u, rttiSym, 0 });
                for (size_t si = 0; si < sd->secondaryVtables[secIdx].size(); ++si) {
                    const FunctionDecl* vm = sd->secondaryVtables[secIdx][si];
                    if (vm != nullptr && !vm->isPureVirtual) {
                        const bool isDel = vm->isDestructor && si > 0 && sd->secondaryVtables[secIdx][si - 1u] == vm;
                        emitThunkAndReloc(addrPt + si * 8u, vm, sub.offsetBytes, isDel);
                    }
                }
            };
            for (const BaseSubobjectInfo& sub : sd->baseSubobjects) {
                emitSecVtable(sub);
            }
            for (const BaseSubobjectInfo& vb : sd->virtualBases) {
                emitSecVtable(vb);
            }
            module.globals.push_back(std::move(vtbl));

            // [Itanium C++ ABI §2.6.2] Emit _ZTT construction vtable table for classes with virtual bases.
            if (!sd->virtualBases.empty()) {
                const std::string zttSym = abi.mangleVttSymbol(sd->qualifiedName);
                if (!emittedRtti.contains(zttSym)) {
                    emittedRtti.insert(zttSym);
                    HIRGlobal ztt;
                    ztt.symbolName = zttSym;
                    ztt.section = SectionKind::Rodata;
                    ztt.alignBytes = 8u;
                    ztt.comdatGroup = zttSym;
                    ztt.isWeak = true;
                    ztt.relocations.push_back(HIRDataReloc { 0u, ztvSym, static_cast<int64_t>(vtblInfo.primaryAddrPoint) });
                    for (size_t si = 0; si < vtblInfo.secAddrPoints.size(); ++si) {
                        if (vtblInfo.secAddrPoints[si] > 0) {
                            ztt.relocations.push_back(HIRDataReloc {
                                ztt.relocations.size() * 8u,
                                ztvSym,
                                static_cast<int64_t>(vtblInfo.secAddrPoints[si]) });
                        }
                    }
                    ztt.sizeBytes = ztt.relocations.size() * 8u;
                    ztt.bytes.assign(ztt.sizeBytes, 0u);
                    module.globals.push_back(std::move(ztt));
                }
            }
        }
    }

    // 3. Lower struct methods, hidden friend functions, and free functions.
    for (const StructDecl* sd : tu.structs) {
        if (sd == nullptr) {
            continue;
        }
        bool isDependentNested = false;
        if (!sd->isTemplateInstantiation) {
            for (const TemplateDecl* td : tu.templates) {
                if (td != nullptr && td->templatedStruct != nullptr
                    && !td->templatedStruct->qualifiedName.empty()
                    && sd->qualifiedName.starts_with(td->templatedStruct->qualifiedName + "::")) {
                    isDependentNested = true;
                    break;
                }
            }
        }
        if (isDependentNested) {
            continue;
        }
        for (const FunctionDecl* method : sd->methods) {
            if (sd->isTemplateInstantiation && method != nullptr && !method->isAnalyzed) {
                continue;
            }
            lowerFunctionDecl(method, tu, module, globalSymbols, abi, emittedRtti);
        }
        for (const FunctionDecl* friendFn : sd->friendFunctions) {
            if (!friendFn->isDeclarationOnly && friendFn->body != nullptr) {
                lowerFunctionDecl(friendFn, tu, module, globalSymbols, abi, emittedRtti);
            }
        }
    }
    for (const FunctionDecl* fn : tu.functions) {
        lowerFunctionDecl(fn, tu, module, globalSymbols, abi, emittedRtti);
    }

    // 4. Synthesize .init_array dynamic global initializer and __cxa_atexit registrations.
    if (!dynamicGlobals.empty()) {
        HIRFunction initFn;
        initFn.sourceName = "__centurion_global_init";
        initFn.symbolName = "__centurion_global_init";
        initFn.returnType = TypeKind::Void;
        initFn.returnRichType = Type::fromTypeKind(TypeKind::Void);
        initFn.hasBody = true;

        LoweringState initState(tu, module, module.mangledSymbols, globalSymbols, initFn, abi, emittedRtti);
        for (const GlobalVarDecl* gv : dynamicGlobals) {
            const std::string& gSym = gv->qualifiedName;
            auto makeGlobalAddr = [&]() {
                auto g = std::make_unique<HIRGlobalAddrExpr>();
                g->type = TypeKind::Int64;
                g->richType.base = BaseTypeKind::UInt64;
                g->symbolName = gSym;
                g->isThreadLocal = gv->isThreadLocal;
                return g;
            };
            const StructDecl* gvSd = (gv->type.base == BaseTypeKind::Struct && gv->type.pointerDepth == 0)
                ? findStructDecl(tu, gv->type.structName)
                : nullptr;
            if (gv->resolvedCtorDecl != nullptr) {
                auto ccall = std::make_unique<HIRCallExpr>();
                ccall->type = TypeKind::Void;
                ccall->richType = Type::fromTypeKind(TypeKind::Void);
                ccall->calleeSymbol = abi.mangleCtorSymbol(*gv->resolvedCtorDecl, CtorDtorVariant::Complete);
                ccall->args.push_back(makeGlobalAddr());
                ccall->callArgABIs.push_back(SysVParamABI { });
                if (gv->initializer != nullptr) {
                    if (!gv->resolvedCtorDecl->params.empty()) {
                        const Type& pT = gv->resolvedCtorDecl->params[0].richType;
                        ccall->args.push_back(initState.lowerArgForParam(gv->initializer, pT));
                        ccall->callArgABIs.push_back(abi.classifySysVType(pT, &tu));
                    } else {
                        ccall->args.push_back(initState.lowerExpr(gv->initializer));
                        ccall->callArgABIs.push_back(SysVParamABI { });
                    }
                } else {
                    for (size_t ai = 0; ai < gv->initValues.size(); ++ai) {
                        if (ai < gv->resolvedCtorDecl->params.size()) {
                            const Type& pT = gv->resolvedCtorDecl->params[ai].richType;
                            ccall->args.push_back(initState.lowerArgForParam(gv->initValues[ai], pT));
                            ccall->callArgABIs.push_back(abi.classifySysVType(pT, &tu));
                        } else {
                            ccall->args.push_back(initState.lowerExpr(gv->initValues[ai]));
                            ccall->callArgABIs.push_back(SysVParamABI { });
                        }
                    }
                }
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(ccall);
                initFn.body.push_back(std::move(es));
            } else if (gv->initializer != nullptr) {
                const auto* initCast = dynamic_cast<const CastExpr*>(gv->initializer);
                if (gv->type.isReference && initCast != nullptr && initCast->expr != nullptr
                    && !initCast->richType.isReference && !initCast->richType.isPointer()
                    && (initCast->richType.isArray() || initCast->richType.base == BaseTypeKind::Struct)) {
                    // [ISO/IEC 14882:2024 §6.7.7/6] Lifetime-extend namespace-scope reference temporary in static storage.
                    Type refObjT = gv->type;
                    refObjT.isReference = false;
                    refObjT.isRvalueRef = false;
                    const std::string backingSym = "__ref_tmp_" + gSym;
                    HIRGlobal backing;
                    backing.symbolName = backingSym;
                    backing.section = SectionKind::Bss;
                    backing.sizeBytes = std::max<uint64_t>(1u, initState.sizeOfType(refObjT));
                    backing.alignBytes = 8u;
                    backing.isLocal = true;
                    module.globals.push_back(std::move(backing));

                    auto makeBackingAddr = [&]() {
                        auto bg = std::make_unique<HIRGlobalAddrExpr>();
                        bg->type = TypeKind::Int64;
                        bg->richType.base = BaseTypeKind::UInt64;
                        bg->symbolName = backingSym;
                        return bg;
                    };

                    if (refObjT.isArray()) {
                        Type elemT = refObjT;
                        if (elemT.canonicalType.isValid() && tu.typeSystem != nullptr
                            && tu.typeSystem->kindOf(elemT.canonicalType) == TypeNodeKind::Array) {
                            elemT = tu.typeSystem->toLegacyType(tu.typeSystem->nodeOf(elemT.canonicalType.id).elementType);
                        } else {
                            elemT.arrayLength = 0;
                            elemT.isUnboundedArray = false;
                            elemT.canonicalType = QualType { };
                        }
                        if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                            initState.emitCopyBytes(
                                makeBackingAddr(),
                                initState.lowerStructAddr(initCast->expr),
                                std::max<uint64_t>(1u, initState.sizeOfType(elemT)),
                                initFn.body);
                        } else {
                            auto st0 = std::make_unique<HIRStoreMemExpr>();
                            st0->type = elemT.toTypeKind();
                            st0->richType = elemT;
                            st0->address = makeBackingAddr();
                            st0->value = initState.wrapImplicitCast(initState.lowerExpr(initCast->expr), elemT);
                            st0->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemT.scalarSizeBytes())));
                            auto es0 = std::make_unique<HIRExprStmt>();
                            es0->expr = std::move(st0);
                            initFn.body.push_back(std::move(es0));
                        }
                    } else if (const StructDecl* tmpSd = findStructDecl(tu, refObjT.structName); tmpSd != nullptr) {
                        Type ptrT { };
                        ptrT.base = BaseTypeKind::UInt64;
                        const uint32_t bgSlot = initState.declareLocal(
                            "__gref_tmp_" + std::to_string(initFn.localTypes.size()),
                            ptrT);
                        auto saveBg = std::make_unique<HIRVarDeclStmt>();
                        saveBg->type = TypeKind::Int64;
                        saveBg->richType = ptrT;
                        saveBg->localIndex = bgSlot;
                        saveBg->initializer = makeBackingAddr();
                        initFn.body.push_back(std::move(saveBg));
                        MemberInit synMi;
                        synMi.memberName = tmpSd->qualifiedName;
                        synMi.value = initCast->expr;
                        synMi.args.push_back(initCast->expr);
                        if (const FunctionDecl* ctor = hir_detail::findMatchingBaseCtorDecl(tmpSd, &synMi); ctor != nullptr) {
                            auto ccall = std::make_unique<HIRCallExpr>();
                            ccall->type = TypeKind::Void;
                            ccall->richType = Type::fromTypeKind(TypeKind::Void);
                            ccall->calleeSymbol = abi.mangleCtorSymbol(*ctor, CtorDtorVariant::Complete);
                            ccall->args.push_back(makeBackingAddr());
                            ccall->callArgABIs.push_back(SysVParamABI { });
                            if (!ctor->params.empty()) {
                                const Type& pT = ctor->params[0].richType;
                                ccall->args.push_back(initState.lowerArgForParam(initCast->expr, pT));
                                ccall->callArgABIs.push_back(abi.classifySysVType(pT, &tu));
                            }
                            auto esC = std::make_unique<HIRExprStmt>();
                            esC->expr = std::move(ccall);
                            initFn.body.push_back(std::move(esC));
                        } else {
                            initState.emitAggregateInitToPtr(tmpSd, bgSlot, { initCast->expr }, initFn.body);
                        }
                    }

                    auto bindSt = std::make_unique<HIRStoreMemExpr>();
                    bindSt->type = TypeKind::Int64;
                    bindSt->richType = gv->type;
                    bindSt->address = makeGlobalAddr();
                    bindSt->value = makeBackingAddr();
                    bindSt->sizeBytes = 8u;
                    auto bindEs = std::make_unique<HIRExprStmt>();
                    bindEs->expr = std::move(bindSt);
                    initFn.body.push_back(std::move(bindEs));
                } else if (gvSd != nullptr && !gv->type.isReference && !gv->type.isArray()) {
                    initState.emitCopyBytes(
                        makeGlobalAddr(),
                        initState.lowerStructAddr(gv->initializer),
                        gvSd->sizeBytes,
                        initFn.body);
                } else {
                    auto st = std::make_unique<HIRStoreMemExpr>();
                    st->type = gv->type.toTypeKind();
                    st->richType = gv->type;
                    st->address = makeGlobalAddr();
                    st->value = initState.wrapImplicitCast(initState.lowerExpr(gv->initializer), gv->type);
                    st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, gv->type.scalarSizeBytes())));
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(st);
                    initFn.body.push_back(std::move(es));
                }
            } else if (!gv->initValues.empty()) {
                // [ISO/IEC 14882:2024 §6.9.3.3] Emit dynamic aggregate initialization for non-constant global brace initializers.
                if (gvSd != nullptr && !gv->type.isReference && !gv->type.isArray()) {
                    Type ptrT { };
                    ptrT.base = BaseTypeKind::UInt64;
                    const uint32_t gDstSlot = initState.declareLocal(
                        "__ginit_dst_" + std::to_string(initFn.localTypes.size()),
                        ptrT);
                    auto saveDst = std::make_unique<HIRVarDeclStmt>();
                    saveDst->type = TypeKind::Int64;
                    saveDst->richType = ptrT;
                    saveDst->localIndex = gDstSlot;
                    saveDst->initializer = makeGlobalAddr();
                    initFn.body.push_back(std::move(saveDst));
                    auto makeGDstRef = [&]() -> std::unique_ptr<HIRLocalRef> {
                        auto ref = std::make_unique<HIRLocalRef>();
                        ref->type = TypeKind::Int64;
                        ref->richType = ptrT;
                        ref->localIndex = gDstSlot;
                        return ref;
                    };
                    std::unordered_set<size_t> initializedFields;
                    for (size_t i = 0; i < gv->initValues.size(); ++i) {
                        size_t fi = i;
                        if (i < gv->initDesignators.size() && !gv->initDesignators[i].empty()) {
                            bool matched = false;
                            for (size_t k = 0; k < gvSd->fields.size(); ++k) {
                                if (gvSd->fields[k].name == gv->initDesignators[i]) {
                                    fi = k;
                                    matched = true;
                                    break;
                                }
                            }
                            if (!matched) {
                                continue;
                            }
                        }
                        if (fi >= gvSd->fields.size()) {
                            break;
                        }
                        initializedFields.insert(fi);
                        const StructField& f = gvSd->fields[fi];
                        auto fieldAddr = initState.adjustPtrStatic(
                            makeGDstRef(), static_cast<int64_t>(f.offsetBytes), false);
                        if (f.type.base == BaseTypeKind::Struct && !f.type.isPointer()
                            && !f.type.isReference && !f.type.isArray()) {
                            initState.emitCopyBytes(
                                std::move(fieldAddr),
                                initState.lowerStructAddr(gv->initValues[i]),
                                initState.sizeOfType(f.type),
                                initFn.body);
                        } else if (f.type.isArray()) {
                            if (const auto* subIl = dynamic_cast<const InitListExpr*>(gv->initValues[i])) {
                                Type elemT = f.type;
                                elemT.arrayLength = 0;
                                elemT.canonicalType = QualType { };
                                const uint64_t elemSz = std::max<uint64_t>(1u, initState.sizeOfType(elemT));
                                for (size_t ai = 0; ai < subIl->elements.size() && ai < f.type.arrayLength; ++ai) {
                                    auto elemAddr = initState.adjustPtrStatic(
                                        makeGDstRef(),
                                        static_cast<int64_t>(f.offsetBytes + ai * elemSz),
                                        false);
                                    if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                                        initState.emitCopyBytes(
                                            std::move(elemAddr),
                                            initState.lowerStructAddr(subIl->elements[ai]),
                                            elemSz,
                                            initFn.body);
                                    } else {
                                        auto st = std::make_unique<HIRStoreMemExpr>();
                                        st->type = elemT.toTypeKind();
                                        st->richType = elemT;
                                        st->address = std::move(elemAddr);
                                        st->value = initState.wrapImplicitCast(initState.lowerExpr(subIl->elements[ai]), elemT);
                                        st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemT.scalarSizeBytes())));
                                        auto es = std::make_unique<HIRExprStmt>();
                                        es->expr = std::move(st);
                                        initFn.body.push_back(std::move(es));
                                    }
                                }
                            }
                        } else {
                            auto st = std::make_unique<HIRStoreMemExpr>();
                            st->type = f.type.toTypeKind();
                            st->richType = f.type;
                            st->address = std::move(fieldAddr);
                            st->value = initState.wrapImplicitCast(initState.lowerExpr(gv->initValues[i]), f.type);
                            st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, f.type.scalarSizeBytes())));
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(st);
                            initFn.body.push_back(std::move(es));
                        }
                    }
                    initState.emitStructDefaultMemberInits(gvSd, gDstSlot, 0u, initializedFields, true, initFn.body, true);
                } else if (gv->type.isArray() && !gv->type.isReference) {
                    Type elemT = gv->type;
                    elemT.arrayLength = 0;
                    elemT.canonicalType = QualType { };
                    const uint64_t elemSz = std::max<uint64_t>(1u, initState.sizeOfType(elemT));
                    for (size_t i = 0; i < gv->initValues.size(); ++i) {
                        auto elemAddr = initState.adjustPtrStatic(
                            makeGlobalAddr(), static_cast<int64_t>(i * elemSz), false);
                        if (elemT.base == BaseTypeKind::Struct && !elemT.isPointer() && !elemT.isReference) {
                            initState.emitCopyBytes(
                                std::move(elemAddr),
                                initState.lowerStructAddr(gv->initValues[i]),
                                elemSz,
                                initFn.body);
                        } else {
                            auto st = std::make_unique<HIRStoreMemExpr>();
                            st->type = elemT.toTypeKind();
                            st->richType = elemT;
                            st->address = std::move(elemAddr);
                            st->value = initState.wrapImplicitCast(initState.lowerExpr(gv->initValues[i]), elemT);
                            st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, elemT.scalarSizeBytes())));
                            auto es = std::make_unique<HIRExprStmt>();
                            es->expr = std::move(st);
                            initFn.body.push_back(std::move(es));
                        }
                    }
                } else if (gv->initValues.size() == 1u) {
                    auto st = std::make_unique<HIRStoreMemExpr>();
                    st->type = gv->type.toTypeKind();
                    st->richType = gv->type;
                    st->address = makeGlobalAddr();
                    st->value = initState.wrapImplicitCast(initState.lowerExpr(gv->initValues[0]), gv->type);
                    st->sizeBytes = static_cast<uint8_t>(std::max<uint64_t>(1u, std::min<uint64_t>(8u, gv->type.scalarSizeBytes())));
                    auto es = std::make_unique<HIRExprStmt>();
                    es->expr = std::move(st);
                    initFn.body.push_back(std::move(es));
                }
            }

            if (gvSd != nullptr && gvSd->hasDestructor && gvSd->destructor != nullptr) {
                auto atexitCall = std::make_unique<HIRCallExpr>();
                atexitCall->type = TypeKind::Int32;
                atexitCall->richType = Type::fromTypeKind(TypeKind::Int32);
                atexitCall->calleeSymbol = gv->isThreadLocal ? "__cxa_thread_atexit" : "__cxa_atexit";
                auto dtorAddr = std::make_unique<HIRGlobalAddrExpr>();
                dtorAddr->type = TypeKind::Int64;
                dtorAddr->richType.base = BaseTypeKind::UInt64;
                dtorAddr->symbolName = abi.mangleDtorSymbol(*gvSd->destructor, CtorDtorVariant::Complete);
                atexitCall->args.push_back(std::move(dtorAddr));
                atexitCall->callArgABIs.push_back(SysVParamABI { });
                atexitCall->args.push_back(makeGlobalAddr());
                atexitCall->callArgABIs.push_back(SysVParamABI { });
                auto nullDso = std::make_unique<HIRIntConst>();
                nullDso->type = TypeKind::Int64;
                nullDso->richType.base = BaseTypeKind::UInt64;
                nullDso->value = 0;
                atexitCall->args.push_back(std::move(nullDso));
                atexitCall->callArgABIs.push_back(SysVParamABI { });
                auto es = std::make_unique<HIRExprStmt>();
                es->expr = std::move(atexitCall);
                initFn.body.push_back(std::move(es));
            }
        }
        initFn.body.push_back(std::make_unique<HIRReturnStmt>());
        module.functions.push_back(std::move(initFn));

        HIRGlobal initArr;
        initArr.symbolName = ".Linit_array_0";
        initArr.section = SectionKind::InitArray;
        initArr.sizeBytes = 8u;
        initArr.alignBytes = 8u;
        initArr.bytes.assign(8u, 0u);
        initArr.relocations.push_back(HIRDataReloc { 0u, "__centurion_global_init", 0 });
        module.globals.push_back(std::move(initArr));
    }

    // [ISO/IEC 14882:2024 §6.3] Omit unreferenced inline/comdat functions that are not ODR-used.
    {
        struct HIRRefCollector {
            std::unordered_set<std::string> refs;

            void visitExpr(const HIRExpr* e)
            {
                if (e == nullptr) {
                    return;
                }
                if (const auto* g = dynamic_cast<const HIRGlobalAddrExpr*>(e)) {
                    refs.insert(g->symbolName);
                    return;
                }
                if (const auto* c = dynamic_cast<const HIRCallExpr*>(e)) {
                    refs.insert(c->calleeSymbol);
                    for (const auto& a : c->args) {
                        visitExpr(a.get());
                    }
                    visitExpr(c->aggRetDest.get());
                    return;
                }
                if (const auto* ci = dynamic_cast<const HIRCallIndirectExpr*>(e)) {
                    visitExpr(ci->calleeAddr.get());
                    for (const auto& a : ci->args) {
                        visitExpr(a.get());
                    }
                    visitExpr(ci->aggRetDest.get());
                    return;
                }
                if (const auto* at = dynamic_cast<const HIRAtomicExpr*>(e)) {
                    visitExpr(at->ptr.get());
                    visitExpr(at->value.get());
                    visitExpr(at->expectedPtr.get());
                    return;
                }
                if (const auto* ld = dynamic_cast<const HIRLoadMemExpr*>(e)) {
                    visitExpr(ld->address.get());
                    return;
                }
                if (const auto* st = dynamic_cast<const HIRStoreMemExpr*>(e)) {
                    visitExpr(st->address.get());
                    visitExpr(st->value.get());
                    return;
                }
                if (const auto* ca = dynamic_cast<const HIRCastExpr*>(e)) {
                    visitExpr(ca->value.get());
                    return;
                }
                if (const auto* un = dynamic_cast<const HIRUnaryExpr*>(e)) {
                    visitExpr(un->operand.get());
                    return;
                }
                if (const auto* bn = dynamic_cast<const HIRBinaryExpr*>(e)) {
                    visitExpr(bn->lhs.get());
                    visitExpr(bn->rhs.get());
                    return;
                }
                if (const auto* lg = dynamic_cast<const HIRLogicalExpr*>(e)) {
                    visitExpr(lg->lhs.get());
                    visitExpr(lg->rhs.get());
                    return;
                }
                if (const auto* tr = dynamic_cast<const HIRTernaryExpr*>(e)) {
                    visitExpr(tr->condition.get());
                    visitExpr(tr->thenExpr.get());
                    visitExpr(tr->elseExpr.get());
                    return;
                }
                if (const auto* as = dynamic_cast<const HIRAssignExpr*>(e)) {
                    visitExpr(as->value.get());
                    return;
                }
                if (const auto* va = dynamic_cast<const HIRVaStartExpr*>(e)) {
                    visitExpr(va->vaListAddr.get());
                    return;
                }
                if (const auto* dc = dynamic_cast<const HIRDynCastExpr*>(e)) {
                    visitExpr(dc->srcPtr.get());
                    return;
                }
                if (const auto* th = dynamic_cast<const HIRThrowExpr*>(e)) {
                    visitExpr(th->value.get());
                    return;
                }
                if (const auto* sq = dynamic_cast<const HIRSeqExpr*>(e)) {
                    for (const auto& s : sq->stmts) {
                        visitStmt(s.get());
                    }
                    visitExpr(sq->result.get());
                    return;
                }
            }

            void visitStmt(const HIRStmt* s)
            {
                if (s == nullptr) {
                    return;
                }
                if (const auto* vd = dynamic_cast<const HIRVarDeclStmt*>(s)) {
                    visitExpr(vd->initializer.get());
                    for (const auto& iv : vd->initValues) {
                        visitExpr(iv.get());
                    }
                    return;
                }
                if (const auto* rt = dynamic_cast<const HIRReturnStmt*>(s)) {
                    visitExpr(rt->value.get());
                    return;
                }
                if (const auto* es = dynamic_cast<const HIRExprStmt*>(s)) {
                    visitExpr(es->expr.get());
                    return;
                }
                if (const auto* ifs = dynamic_cast<const HIRIfStmt*>(s)) {
                    visitExpr(ifs->condition.get());
                    for (const auto& cs : ifs->thenStmts) {
                        visitStmt(cs.get());
                    }
                    for (const auto& cs : ifs->elseStmts) {
                        visitStmt(cs.get());
                    }
                    return;
                }
                if (const auto* ws = dynamic_cast<const HIRWhileStmt*>(s)) {
                    visitExpr(ws->condition.get());
                    for (const auto& cs : ws->body) {
                        visitStmt(cs.get());
                    }
                    return;
                }
                if (const auto* fs = dynamic_cast<const HIRForStmt*>(s)) {
                    visitStmt(fs->init.get());
                    visitExpr(fs->condition.get());
                    visitExpr(fs->increment.get());
                    for (const auto& cs : fs->body) {
                        visitStmt(cs.get());
                    }
                    return;
                }
                if (const auto* dw = dynamic_cast<const HIRDoWhileStmt*>(s)) {
                    for (const auto& cs : dw->body) {
                        visitStmt(cs.get());
                    }
                    visitExpr(dw->condition.get());
                    return;
                }
                if (const auto* sw = dynamic_cast<const HIRSwitchStmt*>(s)) {
                    visitExpr(sw->condition.get());
                    for (const auto& sc : sw->cases) {
                        for (const auto& cs : sc.body) {
                            visitStmt(cs.get());
                        }
                    }
                    return;
                }
                if (const auto* lb = dynamic_cast<const HIRLabelStmt*>(s)) {
                    visitStmt(lb->stmt.get());
                    return;
                }
                if (const auto* am = dynamic_cast<const HIRAsmStmt*>(s)) {
                    for (const auto& oa : am->outputAddrs) {
                        visitExpr(oa.get());
                    }
                    for (const auto& ia : am->inputs) {
                        visitExpr(ia.get());
                    }
                    return;
                }
                if (const auto* ts = dynamic_cast<const HIRTryStmt*>(s)) {
                    for (const auto& cs : ts->tryBody) {
                        visitStmt(cs.get());
                    }
                    for (const auto& h : ts->handlers) {
                        for (const auto& cs : h.body) {
                            visitStmt(cs.get());
                        }
                    }
                    for (const auto& cs : ts->cleanupBody) {
                        visitStmt(cs.get());
                    }
                    return;
                }
                if (const auto* bl = dynamic_cast<const HIRBlockStmt*>(s)) {
                    for (const auto& cs : bl->stmts) {
                        visitStmt(cs.get());
                    }
                    return;
                }
            }
        };

        std::unordered_map<std::string, std::vector<size_t>> symToFnIdx;
        for (size_t i = 0; i < module.functions.size(); ++i) {
            if (module.functions[i].hasBody) {
                symToFnIdx[module.functions[i].symbolName].push_back(i);
            }
        }
        std::unordered_set<std::string> reachable;
        std::vector<std::string> worklist;
        bool hasStrongRoot = false;
        auto markRoot = [&](const std::string& sym) {
            if (!sym.empty() && reachable.insert(sym).second) {
                worklist.push_back(sym);
            }
        };
        for (const HIRFunction& fn : module.functions) {
            if (fn.hasBody && (!fn.isWeak || fn.isExplicitWeak)) {
                hasStrongRoot = true;
                markRoot(fn.symbolName);
            }
        }
        for (const HIRGlobal& gl : module.globals) {
            for (const HIRDataReloc& rel : gl.relocations) {
                if (!rel.symbolName.empty()) {
                    hasStrongRoot = true;
                    markRoot(rel.symbolName);
                }
            }
        }
        if (hasStrongRoot) {
            while (!worklist.empty()) {
                const std::string sym = std::move(worklist.back());
                worklist.pop_back();
                const auto it = symToFnIdx.find(sym);
                if (it == symToFnIdx.end()) {
                    continue;
                }
                HIRRefCollector collector;
                for (const size_t idx : it->second) {
                    for (const auto& st : module.functions[idx].body) {
                        collector.visitStmt(st.get());
                    }
                }
                for (const std::string& ref : collector.refs) {
                    markRoot(ref);
                }
            }
            std::vector<HIRFunction> kept;
            kept.reserve(module.functions.size());
            for (HIRFunction& fn : module.functions) {
                if (!fn.hasBody || !fn.isWeak || fn.isExplicitWeak || reachable.contains(fn.symbolName)) {
                    kept.push_back(std::move(fn));
                }
            }
            module.functions = std::move(kept);
        }
    }

    return module;
}

} // namespace compiler
