package CenturionMiddleendArchitecture {
    doc /* Detailed architectural units and actions for hir and ssa modules. */
    private import CenturionSysVItaniumAbi::*;
    private import CenturionCompilerIr::*;

    action def ComputeItaniumLayoutAndSysVClass {
        doc /* Compute Itanium class layout, mangled symbols, and SysV argument classes. */
    }

    part def AbiInfoUnit {
        doc /* System V AMD64 and Itanium C++ ABI classification and layout unit. */
        part argClasses : SysVArgClassValues;
        part ctorDtorVariants : CtorDtorVariantValues;
        action computeAbi : ComputeItaniumLayoutAndSysVClass;
    }

    action def LowerAstToHir {
        doc /* Lower verified AST nodes into ABI-aware HIR modules. */
    }

    part def HirBuilderUnit {
        doc /* AST-to-HIR lowering unit for control flow, lifetime, EH, and coroutines. */
        part sections : SectionKindValues;
        action lowerHir : LowerAstToHir;
    }

    action def VerifyHirInvariants {
        doc /* Check HIR type, section, and ABI invariants before SSA construction. */
    }

    part def HirVerifierUnit {
        doc /* Mandatory structural verifier at the HIR-to-SSA boundary. */
        action verifyHir : VerifyHirInvariants;
    }

    action def ConstructSsaModule {
        doc /* Convert verified HIR functions into immutable SSA basic blocks. */
    }

    part def SsaBuilderUnit {
        doc /* SSA IR representation and construction component. */
        part opcodes : SSAOpcodeValues;
        action buildSsa : ConstructSsaModule;
    }

    action def OptimizeSsaPasses {
        doc /* Execute Mem2Reg, constant folding, CSE, DCE, CFG cleanup, and inlining. */
    }

    part def SsaOptimizerUnit {
        doc /* Semantics-preserving SSA optimization pass pipeline. */
        action optimize : OptimizeSsaPasses;
    }

    action def VerifySsaDominanceAndDefs {
        doc /* Check SSA single-definition, dominance, and terminator invariants. */
    }

    part def SsaVerifierUnit {
        doc /* Mandatory structural verifier at the SSA-to-MIR boundary. */
        action verifySsa : VerifySsaDominanceAndDefs;
    }
}
