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
        compiler::parse::TypeSystem ts;
        const compiler::parse::QualType intT  = ts.getBuiltin(compiler::parse::BuiltinTypeKind::Int);
        const compiler::parse::QualType intT2 = ts.getBuiltin(compiler::parse::BuiltinTypeKind::Int);
        COMPILER_EXPECT_EQ(intT.id, intT2.id);
        COMPILER_EXPECT_TRUE(intT.isValid());

        const compiler::parse::QualType p1 = ts.getPointerTo(intT);
        const compiler::parse::QualType p2 = ts.getPointerTo(intT2);
        COMPILER_EXPECT_EQ(p1.id, p2.id);

        const compiler::parse::QualType cp = ts.getPointerTo(intT.withConst());
        COMPILER_EXPECT_TRUE(cp.id != p1.id);

        const compiler::parse::QualType a1 = ts.getArrayOf(intT, 4);
        const compiler::parse::QualType a2 = ts.getArrayOf(intT, 4);
        const compiler::parse::QualType a3 = ts.getArrayOf(intT, 5);
        COMPILER_EXPECT_EQ(a1.id, a2.id);
        COMPILER_EXPECT_TRUE(a1.id != a3.id);

        const compiler::parse::QualType dblT = ts.getBuiltin(compiler::parse::BuiltinTypeKind::Float64);
        const compiler::parse::QualType fn1  = ts.getFunctionType(intT, { intT, dblT }, false, true);
        const compiler::parse::QualType fn2  = ts.getFunctionType(intT, { intT, dblT }, false, true);
        const compiler::parse::QualType fn3  = ts.getFunctionType(intT, { intT, dblT }, false, false);
        COMPILER_EXPECT_EQ(fn1.id, fn2.id);
        COMPILER_EXPECT_TRUE(fn1.id != fn3.id);

        const compiler::parse::QualType rec  = ts.getRecordType("ns::Widget");
        const compiler::parse::QualType rec2 = ts.getRecordType("ns::Widget");
        COMPILER_EXPECT_EQ(rec.id, rec2.id);

        const compiler::parse::QualType enm  = ts.getEnumType("ns::Color");
        const compiler::parse::QualType enm2 = ts.getEnumType("ns::Color");
        COMPILER_EXPECT_EQ(enm.id, enm2.id);

        const compiler::parse::QualType mp1 = ts.getMemberPointerTo(rec, intT);
        const compiler::parse::QualType mp2 = ts.getMemberPointerTo(rec, intT);
        COMPILER_EXPECT_EQ(mp1.id, mp2.id);

        const compiler::parse::QualType tp    = ts.getTemplateParamType("T");
        const compiler::parse::QualType spec1 = ts.getTemplateSpecType("Box", { intT }, "value_type");
        const compiler::parse::QualType spec2 = ts.getTemplateSpecType("Box", { intT }, "value_type");
        COMPILER_EXPECT_EQ(spec1.id, spec2.id);
        COMPILER_EXPECT_TRUE(tp.isValid());

        const compiler::parse::QualType dep1 = ts.getDependentType("T::type", { tp });
        const compiler::parse::QualType dep2 = ts.getDependentType("T::type", { tp });
        COMPILER_EXPECT_EQ(dep1.id, dep2.id);

        const compiler::parse::QualType pack1 = ts.getPackExpansionType(tp);
        const compiler::parse::QualType pack2 = ts.getPackExpansionType(tp);
        COMPILER_EXPECT_EQ(pack1.id, pack2.id);

        const compiler::parse::QualType auto1    = ts.getAutoType(false);
        const compiler::parse::QualType declAuto = ts.getAutoType(true);
        COMPILER_EXPECT_TRUE(auto1.id != declAuto.id);

        const compiler::parse::QualType dt1 = ts.getDecltypeType("x", intT);
        const compiler::parse::QualType dt2 = ts.getDecltypeType("x", intT);
        COMPILER_EXPECT_EQ(dt1.id, dt2.id);
    }

    {
        // Multi-level pointer cv-qualifiers and ISO §7.3.6 qualification conversion.
        compiler::parse::TypeSystem ts;
        const compiler::parse::QualType intT      = ts.getBuiltin(compiler::parse::BuiltinTypeKind::Int);
        const compiler::parse::QualType pInt      = ts.getPointerTo(intT);
        const compiler::parse::QualType ppInt     = ts.getPointerTo(pInt); // int **
        const compiler::parse::QualType pConstInt = ts.getPointerTo(intT.withConst()); // const int *
        const compiler::parse::QualType pConstPtrConstInt
            = ts.getPointerTo(pConstInt.withConst()); // const int * const *
        const compiler::parse::QualType ppConstInt = ts.getPointerTo(pConstInt); // const int **

        COMPILER_EXPECT_TRUE(ts.multiLevelQualificationConvertible(ppInt, pConstPtrConstInt));
        COMPILER_EXPECT_FALSE(ts.multiLevelQualificationConvertible(ppInt, ppConstInt));

        const compiler::parse::QualType ptrConstPtrVol
            = ts.getPointerTo(pInt.withConst()).withVolatile(); // int * const * volatile
        COMPILER_EXPECT_TRUE(ptrConstPtrVol.quals.isVolatile);
        const compiler::parse::QualType innerPtr = ts.pointeeOf(ptrConstPtrVol);
        COMPILER_EXPECT_TRUE(innerPtr.quals.isConst);
        COMPILER_EXPECT_FALSE(ts.pointeeOf(innerPtr).quals.isConst);
    }

    {
        // Multi-dimensional arrays, pointer-to-array vs array-of-pointers, and ISO §7.3.2/§7.3.3 decay.
        compiler::parse::TypeSystem ts;
        const compiler::parse::QualType intT      = ts.getBuiltin(compiler::parse::BuiltinTypeKind::Int);
        const compiler::parse::QualType arr4      = ts.getArrayOf(intT, 4);
        const compiler::parse::QualType arr3x4    = ts.getArrayOf(arr4, 3); // int[3][4]
        const compiler::parse::QualType ptrToArr4 = ts.getPointerTo(arr4); // int (*)[4]
        const compiler::parse::QualType arrOfPtr4 = ts.getArrayOf(ts.getPointerTo(intT), 4); // int *[4]

        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(arr3x4).first, 48u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(arr3x4).second, 4u);
        COMPILER_EXPECT_TRUE(ts.decay(arr3x4) == ptrToArr4);
        COMPILER_EXPECT_TRUE(ptrToArr4.id != arrOfPtr4.id);

        const compiler::parse::QualType fnT    = ts.getFunctionType(intT, { intT }, false, false);
        const compiler::parse::QualType fnPtrT = ts.getPointerTo(fnT);
        COMPILER_EXPECT_TRUE(ts.isFunction(fnT));
        COMPILER_EXPECT_TRUE(ts.decay(fnT) == fnPtrT);
        COMPILER_EXPECT_TRUE(ts.isFunctionPointer(fnPtrT));
        COMPILER_EXPECT_TRUE(ts.decay(intT.withConst()) == intT);
    }

    {
        // ISO §9.3.4.3 reference collapsing.
        compiler::parse::TypeSystem ts;
        const compiler::parse::QualType intT = ts.getBuiltin(compiler::parse::BuiltinTypeKind::Int);
        const compiler::parse::QualType lref = ts.getLValueRefTo(intT);
        const compiler::parse::QualType rref = ts.getRValueRefTo(intT);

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
        compiler::parse::TypeSystem ts;
        const compiler::parse::QualType c8  = ts.getBuiltin(compiler::parse::BuiltinTypeKind::Char8);
        const compiler::parse::QualType c16 = ts.getBuiltin(compiler::parse::BuiltinTypeKind::Char16);
        const compiler::parse::QualType c32 = ts.getBuiltin(compiler::parse::BuiltinTypeKind::Char32);
        const compiler::parse::QualType wc  = ts.getBuiltin(compiler::parse::BuiltinTypeKind::Wchar);
        const compiler::parse::QualType ld  = ts.getBuiltin(compiler::parse::BuiltinTypeKind::LongDouble);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(c8).first, 1u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(c16).first, 2u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(c32).first, 4u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(wc).first, 4u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(ld).first, 16u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(ld).second, 16u);

        const compiler::parse::QualType cls        = ts.getRecordType("C");
        const compiler::parse::QualType intT       = ts.getBuiltin(compiler::parse::BuiltinTypeKind::Int);
        const compiler::parse::QualType dataMemPtr = ts.getMemberPointerTo(cls, intT);
        const compiler::parse::QualType mfnT = ts.getFunctionType(ts.getBuiltin(compiler::parse::BuiltinTypeKind::Void),
            { intT }, false, false, compiler::parse::CVQualifiers { true, false }, compiler::parse::RefQualifier::None);
        const compiler::parse::QualType fnMemPtr = ts.getMemberPointerTo(cls, mfnT);

        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(dataMemPtr).first, 8u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(dataMemPtr).second, 8u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(fnMemPtr).first, 16u);
        COMPILER_EXPECT_EQ(ts.scalarSizeAndAlign(fnMemPtr).second, 8u);
    }

    {
        // Bidirectional legacy Type bridge and ABIInfo canonical layout + mangling.
        compiler::parse::TypeSystem ts;
        compiler::parse::Type legacy;
        legacy.base                             = compiler::parse::BaseTypeKind::Int32;
        legacy.pointerDepth                     = 2;
        legacy.isPointeeConst                   = true;
        const compiler::parse::QualType bridged = ts.internLegacyType(legacy);
        COMPILER_EXPECT_TRUE(bridged.isValid());
        const compiler::parse::Type roundTrip = ts.toLegacyType(bridged);
        COMPILER_EXPECT_EQ(roundTrip.pointerDepth, 2u);
        COMPILER_EXPECT_TRUE(roundTrip.isPointeeConst);

        const compiler::target::TargetInfo target = compiler::target::TargetInfo::forVictoriosUserspace();
        const compiler::hir::ABIInfo abi(target);

        const compiler::parse::QualType intT         = ts.getBuiltin(compiler::parse::BuiltinTypeKind::Int);
        const compiler::parse::QualType pConstInt    = ts.getPointerTo(intT.withConst());
        const compiler::parse::QualType pConstPtrInt = ts.getPointerTo(pConstInt);
        COMPILER_EXPECT_EQ(abi.mangleCanonicalType(pConstPtrInt, ts), std::string("PPKi"));

        const compiler::parse::QualType pkpi = ts.getPointerTo(ts.getPointerTo(intT).withConst());
        COMPILER_EXPECT_EQ(abi.mangleCanonicalType(pkpi, ts), std::string("PKPi"));

        const compiler::parse::QualType arr3x4 = ts.getArrayOf(ts.getArrayOf(intT, 4), 3);
        COMPILER_EXPECT_EQ(abi.mangleCanonicalType(arr3x4, ts), std::string("A3_A4_i"));
        const compiler::hir::TypeLayout arrLayout = abi.computeItaniumLayout(arr3x4, ts);
        COMPILER_EXPECT_EQ(arrLayout.sizeBytes, 48u);
        COMPILER_EXPECT_EQ(arrLayout.alignBytes, 4u);

        const compiler::parse::QualType fnPtr = ts.getPointerTo(
            ts.getFunctionType(intT, { ts.getBuiltin(compiler::parse::BuiltinTypeKind::Float64) }, false, false));
        COMPILER_EXPECT_EQ(abi.mangleCanonicalType(fnPtr, ts), std::string("PFidE"));

        const compiler::parse::QualType cls    = ts.getRecordType("C");
        const compiler::parse::QualType memPtr = ts.getMemberPointerTo(cls, intT);
        COMPILER_EXPECT_EQ(abi.mangleCanonicalType(memPtr, ts), std::string("M1Ci"));

        COMPILER_EXPECT_EQ(
            abi.mangleCanonicalType(ts.getBuiltin(compiler::parse::BuiltinTypeKind::Char8), ts), std::string("Du"));
        COMPILER_EXPECT_EQ(
            abi.mangleCanonicalType(ts.getBuiltin(compiler::parse::BuiltinTypeKind::Char16), ts), std::string("Ds"));
        COMPILER_EXPECT_EQ(
            abi.mangleCanonicalType(ts.getBuiltin(compiler::parse::BuiltinTypeKind::Char32), ts), std::string("Di"));
        COMPILER_EXPECT_EQ(
            abi.mangleCanonicalType(ts.getBuiltin(compiler::parse::BuiltinTypeKind::Wchar), ts), std::string("w"));
        COMPILER_EXPECT_EQ(
            abi.mangleCanonicalType(ts.getBuiltin(compiler::parse::BuiltinTypeKind::LongDouble), ts), std::string("e"));
    }

    {
        // End-to-end Parser + ASTVerifier populating tu->typeSystem for C++23 types and multi-level pointers.
        compiler::diag::SourceManager sm;
        compiler::diag::DiagnosticsEngine diag;
        const uint32_t fid = sm.addFile("types.cpp",
            "char8_t c8;\n"
            "char16_t c16;\n"
            "char32_t c32;\n"
            "wchar_t wc;\n"
            "long double ld;\n"
            "int * const * volatile pp;\n");
        compiler::lex::Lexer lexer(sm, diag, fid);
        auto tokens = lexer.tokenize();
        compiler::parse::ASTContext ctx;
        compiler::parse::Parser parser(tokens, ctx, diag);
        auto* tu = parser.parseTranslationUnit();
        COMPILER_EXPECT_TRUE(tu != nullptr);
        COMPILER_EXPECT_FALSE(diag.hasErrors());
        COMPILER_EXPECT_TRUE(compiler::parse::ASTVerifier::verify(tu, diag));
        COMPILER_EXPECT_TRUE(tu->typeSystem != nullptr);
        COMPILER_EXPECT_EQ(tu->globals.size(), 6u);
        COMPILER_EXPECT_TRUE(tu->globals[0]->type.canonicalType.isValid());
        COMPILER_EXPECT_TRUE(tu->globals[4]->type.canonicalType.isValid());
        COMPILER_EXPECT_EQ(tu->typeSystem->scalarSizeAndAlign(tu->globals[4]->type.canonicalType).first, 16u);
        const compiler::parse::QualType ppQt = tu->globals[5]->type.canonicalType;
        COMPILER_EXPECT_TRUE(ppQt.isValid());
        COMPILER_EXPECT_TRUE(ppQt.quals.isVolatile);
        const compiler::parse::QualType innerQt = tu->typeSystem->pointeeOf(ppQt);
        COMPILER_EXPECT_TRUE(innerQt.quals.isConst);
        COMPILER_EXPECT_FALSE(tu->typeSystem->pointeeOf(innerQt).quals.isConst);
    }

    return 0;
}
