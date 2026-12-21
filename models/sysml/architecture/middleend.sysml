package CenturionMiddleendArchitecture {
    doc /* Detailed architectural units and actions for hir and ssa modules. */
    private import CenturionSysVItaniumAbi::*;
    private import CenturionCompilerIr::*;

    action def ComputeItaniumLayoutAndSysVClass {
        doc /* Compute Itanium class layout, mangled symbols, and SysV argument classes. */
    }

    part def AbiInfoUnit {
        doc /* System V AMD64 and Itanium C++ ABI unit with packed unaligned-field MEMORY classification and target accessor. */
        part argClasses : SysVArgClassValues;
        part ctorDtorVariants : CtorDtorVariantValues;
        action computeAbi : ComputeItaniumLayoutAndSysVClass;
    }

    action def LowerAstToHir {
        doc /* Lower verified AST nodes into ABI-aware HIR modules. */
    }

    part def HirBuilderUnit {
        doc /* AST-to-HIR lowering for linkage, weak undefs, data relocations, indirect calls, qualified decay, offset-0 addresses, in-place value-init, P2718R2 range-for temporary lifetime extension with single-evaluation range lowering, direct prvalue non-trivial argument passing, cookie-free placement new[], value-initialized new T[n](), lambda init-captures, and single-evaluation array/reference structured bindings. */
        part sections : SectionKindValues;
        part linkagePolicy : SymbolLinkagePolicy;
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
        doc /* SSA IR representation and construction preserving linkage and weak undefined symbol metadata. */
        part opcodes : SSAOpcodeValues;
        part linkagePolicy : SymbolLinkagePolicy;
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
