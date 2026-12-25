package CenturionTargetAbi {
    doc /* Target mode, code model, optimisation level, and LP64 data layout constants. */
    private import ScalarValues::*;

    part def TargetModeValues {
        doc /* Enumerator ordinals for compiler::TargetMode. */
        attribute FreestandingKernel : Integer = 0;
        attribute HostedUserspace : Integer = 1;
    }

    part def CodeModelValues {
        doc /* Enumerator ordinals for compiler::CodeModel. */
        attribute Small : Integer = 0;
        attribute Kernel : Integer = 1;
    }

    part def OptLevelValues {
        doc /* Enumerator ordinals for compiler::OptLevel. */
        attribute O0 : Integer = 0;
        attribute O1 : Integer = 1;
        attribute O2 : Integer = 2;
    }

    part def Lp64DataLayoutConstants {
        doc /* System V AMD64 LP64 fundamental type sizes, alignments, and stack constraints. */
        attribute pointerSizeBytes : Integer = 8;
        attribute pointerAlignBytes : Integer = 8;
        attribute intSizeBytes : Integer = 4;
        attribute intAlignBytes : Integer = 4;
        attribute longSizeBytes : Integer = 8;
        attribute longAlignBytes : Integer = 8;
        attribute boolSizeBytes : Integer = 1;
        attribute boolAlignBytes : Integer = 1;
        attribute stackAlignBytes : Integer = 16;
        attribute redZoneEnabledBytes : Integer = 128;
        attribute redZoneDisabledBytes : Integer = 0;
    }

    part targetModeValues : TargetModeValues;
    part codeModelValues : CodeModelValues;
    part optLevelValues : OptLevelValues;
    part lp64Constants : Lp64DataLayoutConstants;
}
