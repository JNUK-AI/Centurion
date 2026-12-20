/**
 * @file test_type_system.cpp
 * @brief TDD unit tests for canonical recursive TypeSystem, QualType, and ABIInfo.
 * @verifies REQ-CPP23-6.8-01
 */

#include "TestHarness.hpp"
#include "compiler/diag/Diagnostics.hpp"
#include "compiler/diag/SourceManager.hpp"
#include "compiler/hir/ABIInfo.hpp"
#include "compiler/lex/Lexer.hpp"
#include "compiler/parse/ASTVerifier.hpp"
#include "compiler/parse/Parser.hpp"
#include "compiler/parse/TypeSystem.hpp"
#include "compiler/target/TargetInfo.hpp"

int main()
{
    {
        // Canonical arena interning across all composite type kinds.
        compiler::TypeSystem ts;
        const compiler::QualType intT = ts.getBuiltin(compiler::BuiltinTypeKind::Int);
        const compiler::QualType intT2 = ts.getBuiltin(compiler::BuiltinTypeKind::Int);
        COMPILER_EXPECT_EQ(intT.id, intT2.id);
        COMPILER_EXPECT_TRUE(intT.isValid());

        const compiler::QualType p1 = ts.getPointerTo(intT);
        const compiler::QualType p2 = ts.getPointerTo(intT2);
        COMPILER_EXPECT_EQ(p1.id, p2.id);

        const compiler::QualType cp = ts.getPointerTo(intT.withConst());
        COMPILER_EXPECT_TRUE(cp.id != p1.id);

        const compiler::QualType a1 = ts.getArrayOf(intT, 4);
        const compiler::QualType a2 = ts.getArrayOf(intT, 4);
        const compiler::QualType a3 = ts.getArrayOf(intT, 5);
        COMPILER_EXPECT_EQ(a1.id, a2.id);
        COMPILER_EXPECT_TRUE(a1.id != a3.id);

        const compiler::QualType dblT = ts.getBuiltin(compiler::BuiltinTypeKind::Float64);
        const compiler::QualType fn1 = ts.getFunctionType(intT, { intT, dblT }, false, true);
        const compiler::QualType fn2 = ts.getFunctionType(intT, { intT, dblT }, false, true);
        const compiler::QualType fn3 = ts.getFunctionType(intT, { intT, dblT }, false, false);
        COMPILER_EXPECT_EQ(fn1.id, fn2.id);
        COMPILER_EXPECT_TRUE(fn1.id != fn3.id);

        const compiler::QualType rec = ts.getRecordType("ns::Widget");
        const compiler::QualType rec2 = ts.getRecordType("ns::Widget");
        COMPILER_EXPECT_EQ(rec.id, rec2.id);

        const compiler::QualType enm = ts.getEnumType("ns::Color");
        const compiler::QualType enm2 = ts.getEnumType("ns::Color");
        COMPILER_EXPECT_EQ(enm.id, enm2.id);

        const compiler::QualType mp1 = ts.getMemberPointerTo(rec, intT);
        const compiler::QualType mp2 = ts.getMemberPointerTo(rec, intT);
        COMPILER_EXPECT_EQ(mp1.id, mp2.id);

        const compiler::QualType tp = ts.getTemplateParamType("T");
        const compiler::QualType spec1 = ts.getTemplateSpecType("Box", { intT }, "value_type");
        const compiler::QualType spec2 = ts.getTemplateSpecType("Box", { intT }, "value_type");
        COMPILER_EXPECT_EQ(spec1.id, spec2.id);
        COMPILER_EXPECT_TRUE(tp.isValid());

        const compiler::QualType dep1 = ts.getDependentType("T::type", { tp });
        const compiler::QualType dep2 = ts.getDependentType("T::type", { tp });
        COMPILER_EXPECT_EQ(dep1.id, dep2.id);

        const compiler::QualType pack1 = ts.getPackExpansionType(tp);
        const compiler::QualType pack2 = ts.getPackExpansionType(tp);
        COMPILER_EXPECT_EQ(pack1.id, pack2.id);

        const compiler::QualType auto1 = ts.getAutoType(false);
        const compiler::QualType declAuto = ts.getAutoType(true);
        COMPILER_EXPECT_TRUE(auto1.id != declAuto.id);

        const compiler::QualType dt1 = ts.getDecltypeType("x", intT);
        const compiler::QualType dt2 = ts.getDecltypeType("x", intT);
        COMPILER_EXPECT_EQ(dt1.id, dt2.id);
    }

    {
        // Multi-level pointer cv-qualifiers and ISO §7.3.6 qualification conversion.
        compiler::TypeSystem ts;
        const compiler::QualType intT = ts.getBuiltin(compiler::BuiltinTypeKind::Int);
        const compiler::QualType pInt = ts.getPointerTo(intT);
        const compiler::QualType ppInt = ts.getPointerTo(pInt); // int **
        const compiler::QualType pConstInt = ts.getPointerTo(intT.withConst()); // const int *
        const compiler::QualType pConstPtrConstInt = ts.getPointerTo(pConstInt.withConst()); // const int * const *
        const compiler::QualType ppConstInt = ts.getPointerTo(pConstInt); // const int **

        COMPILER_EXPECT_TRUE(ts.multiLevelQualificationConvertible(ppInt, pConstPtrConstInt));
        COMPILER_EXPECT_FALSE(ts.multiLevelQualificationConvertible(ppInt, ppConstInt));

        const compiler::QualType ptrConstPtrVol = ts.getPointerTo(pInt.withConst()).withVolatile(); // int * const * volatile
        COMPILER_EXPECT_TRUE(ptrConstPtrVol.quals.isVolatile);
        const compiler::QualType innerPtr = ts.pointeeOf(ptrConstPtrVol);
        COMPILER_EXPECT_TRUE(innerPtr.quals.isConst);
        COMPILER_EXPECT_FALSE(ts.pointeeOf(innerPtr).quals.isConst);
    }

    {
        // Multi-dimensional arrays, pointer-to-array vs array-of-pointers, and ISO §7.3.2/§7.3.3 decay.
        compiler::TypeSystem ts;
        const compiler::QualType intT = ts.getBuiltin(compiler::BuiltinTypeKind::Int);
        const compiler::QualType arr4 = ts.getArrayOf(intT, 4);
        const compiler::QualType arr3x4 = ts.getArrayOf(arr4, 3); // int[3][4]
        const compiler::QualType ptrToArr4 = ts.getPointerTo(arr4); // int (*)[4]
        const compiler::QualType arrOfPtr4 = ts.getArrayOf(ts.getPointerTo(intT), 4); // int *[4]

        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(arr3x4).first, 48u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(arr3x4).second, 4u);
        COMPILER_EXPECT_TRUE(ts.decay(arr3x4) == ptrToArr4);
        COMPILER_EXPECT_TRUE(ptrToArr4.id != arrOfPtr4.id);

        const compiler::QualType fnT = ts.getFunctionType(intT, { intT }, false, false);
        const compiler::QualType fnPtrT = ts.getPointerTo(fnT);
        COMPILER_EXPECT_TRUE(ts.isFunction(fnT));
        COMPILER_EXPECT_TRUE(ts.decay(fnT) == fnPtrT);
        COMPILER_EXPECT_TRUE(ts.isFunctionPointer(fnPtrT));
        COMPILER_EXPECT_TRUE(ts.decay(intT.withConst()) == intT);
    }

    {
        // ISO §9.3.4.3 reference collapsing.
        compiler::TypeSystem ts;
        const compiler::QualType intT = ts.getBuiltin(compiler::BuiltinTypeKind::Int);
        const compiler::QualType lref = ts.getLValueRefTo(intT);
        const compiler::QualType rref = ts.getRValueRefTo(intT);

        COMPILER_EXPECT_TRUE(ts.getLValueRefTo(lref) == lref);
        COMPILER_EXPECT_TRUE(ts.getLValueRefTo(rref) == lref);
        COMPILER_EXPECT_TRUE(ts.getRValueRefTo(lref) == lref);
        COMPILER_EXPECT_TRUE(ts.getRValueRefTo(rref) == rref);
        COMPILER_EXPECT_TRUE(ts.nonReferenceType(lref) == intT);
        COMPILER_EXPECT_TRUE(ts.isLValueRef(lref));
        COMPILER_EXPECT_TRUE(ts.isRValueRef(rref));
    }

    {
        // LP64 sizes/alignments for C++23 character/float types and member pointers.
        compiler::TypeSystem ts;
        const compiler::QualType c8 = ts.getBuiltin(compiler::BuiltinTypeKind::Char8);
        const compiler::QualType c16 = ts.getBuiltin(compiler::BuiltinTypeKind::Char16);
        const compiler::QualType c32 = ts.getBuiltin(compiler::BuiltinTypeKind::Char32);
        const compiler::QualType wc = ts.getBuiltin(compiler::BuiltinTypeKind::Wchar);
        const compiler::QualType ld = ts.getBuiltin(compiler::BuiltinTypeKind::LongDouble);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(c8).first, 1u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(c16).first, 2u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(c32).first, 4u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(wc).first, 4u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(ld).first, 16u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(ld).second, 16u);

        const compiler::QualType cls = ts.getRecordType("C");
        const compiler::QualType intT = ts.getBuiltin(compiler::BuiltinTypeKind::Int);
        const compiler::QualType dataMemPtr = ts.getMemberPointerTo(cls, intT);
        const compiler::QualType mfnT = ts.getFunctionType(
            ts.getBuiltin(compiler::BuiltinTypeKind::Void), { intT }, false, false,
            compiler::CVQualifiers { true, false }, compiler::RefQualifier::None);
        const compiler::QualType fnMemPtr = ts.getMemberPointerTo(cls, mfnT);

        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(dataMemPtr).first, 8u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(dataMemPtr).second, 8u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(fnMemPtr).first, 16u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(fnMemPtr).second, 8u);
    }

    {
        // Bidirectional legacy Type bridge and ABIInfo canonical layout + mangling.
        compiler::TypeSystem ts;
        compiler::Type legacy;
        legacy.base = compiler::BaseTypeKind::Int32;
        legacy.pointerDepth = 2;
        legacy.isPointeeConst = true;
        const compiler::QualType bridged = ts.internLegacyType(legacy);
        COMPILER_EXPECT_TRUE(bridged.isValid());
        const compiler::Type roundTrip = ts.toLegacyType(bridged);
        COMPILER_EXPECT_EQ(roundTrip.pointerDepth, 2u);
        COMPILER_EXPECT_TRUE(roundTrip.isPointeeConst);

        const compiler::TargetInfo target = compiler::TargetInfo::forVictoriosUserspace();
        const compiler::ABIInfo abi(target);

        const compiler::QualType intT = ts.getBuiltin(compiler::BuiltinTypeKind::Int);
        const compiler::QualType pConstInt = ts.getPointerTo(intT.withConst());
        const compiler::QualType pConstPtrInt = ts.getPointerTo(pConstInt);
        COMPILER_EXPECT_EQ(abi.mangleCanonicalType(pConstPtrInt, ts), std::string("PPKi"));

        const compiler::QualType pkpi = ts.getPointerTo(ts.getPointerTo(intT).withConst());
        COMPILER_EXPECT_EQ(abi.mangleCanonicalType(pkpi, ts), std::string("PKPi"));

        const compiler::QualType arr3x4 = ts.getArrayOf(ts.getArrayOf(intT, 4), 3);
        COMPILER_EXPECT_EQ(abi.mangleCanonicalType(arr3x4, ts), std::string("A3_A4_i"));
        const compiler::TypeLayout arrLayout = abi.computeItaniumLayout(arr3x4, ts);
        COMPILER_EXPECT_EQ(arrLayout.sizeBytes, 48u);
        COMPILER_EXPECT_EQ(arrLayout.alignBytes, 4u);

        const compiler::QualType fnPtr = ts.getPointerTo(
            ts.getFunctionType(intT, { ts.getBuiltin(compiler::BuiltinTypeKind::Float64) }, false, false));
        COMPILER_EXPECT_EQ(abi.mangleCanonicalType(fnPtr, ts), std::string("PFidE"));

        const compiler::QualType cls = ts.getRecordType("C");
        const compiler::QualType memPtr = ts.getMemberPointerTo(cls, intT);
        COMPILER_EXPECT_EQ(abi.mangleCanonicalType(memPtr, ts), std::string("M1Ci"));

        COMPILER_EXPECT_EQ(abi.mangleCanonicalType(ts.getBuiltin(compiler::BuiltinTypeKind::Char8), ts), std::string("Du"));
        COMPILER_EXPECT_EQ(abi.mangleCanonicalType(ts.getBuiltin(compiler::BuiltinTypeKind::Char16), ts), std::string("Ds"));
        COMPILER_EXPECT_EQ(abi.mangleCanonicalType(ts.getBuiltin(compiler::BuiltinTypeKind::Char32), ts), std::string("Di"));
        COMPILER_EXPECT_EQ(abi.mangleCanonicalType(ts.getBuiltin(compiler::BuiltinTypeKind::Wchar), ts), std::string("w"));
        COMPILER_EXPECT_EQ(abi.mangleCanonicalType(ts.getBuiltin(compiler::BuiltinTypeKind::LongDouble), ts), std::string("e"));
    }

    {
        // End-to-end Parser + ASTVerifier populating tu->typeSystem for C++23 types and multi-level pointers.
        compiler::SourceManager sm;
        compiler::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("types.cpp",
            "char8_t c8;\n"
            "char16_t c16;\n"
            "char32_t c32;\n"
            "wchar_t wc;\n"
            "long double ld;\n"
            "int * const * volatile pp;\n");
        compiler::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::ASTContext ctx;
        compiler::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(compiler::ASTVerifier::verify(tu, diag));
        COMPILER_EXPECT_TRUE(tu->typeSystem != nullptr);
        COMPILER_EXPECT_EQ(tu->globals.size(), 6u);
        COMPILER_EXPECT_TRUE(tu->globals[0]->type.canonicalType.isValid());
        COMPILER_EXPECT_TRUE(tu->globals[4]->type.canonicalType.isValid());
        COMPILER_EXPECT_EQ(tu->typeSystem->scalarSizeAndAlign(tu->globals[4]->type.canonicalType).first, 16u);
        const compiler::QualType ppQt = tu->globals[5]->type.canonicalType;
        COMPILER_EXPECT_TRUE(ppQt.isValid());
        COMPILER_EXPECT_TRUE(ppQt.quals.isVolatile);
        const compiler::QualType innerQt = tu->typeSystem->pointeeOf(ppQt);
        COMPILER_EXPECT_TRUE(innerQt.quals.isConst);
        COMPILER_EXPECT_FALSE(tu->typeSystem->pointeeOf(innerQt).quals.isConst);
    }

    return 0;
}
