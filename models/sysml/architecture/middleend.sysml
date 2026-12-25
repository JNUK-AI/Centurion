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
        doc /* AST-to-HIR lowering for linkage, extern const linkage, .tdata/.tbss TLS with __cxa_thread_atexit, weak undefs, data relocations, indirect calls, qualified decay, offset-0 addresses, RHS-before-LHS assignment sequencing, C++23 static operator[] lowering with base side-effect sequencing (ISO 7.6.1.2 / P2589R1), P0960R3 parenthesized aggregate member initialisation, P1975R0 static_cast aggregate and array temporary materialization with namespace-scope reference lifetime extension, same-class copy/move constructor preference over nullptr_t converting constructors, pure-virtual member-function pointer vtable-offset encoding, pointer-to-array (isArray() and !isPointer()) assignment lowering with defensive null-checked expression lowering, pointer-to-member dot-star and arrow-star lowering, in-place value-init, P2718R2 range-for temporary lifetime extension with single-evaluation range lowering, direct prvalue non-trivial argument passing, cookie-free placement new[], value-initialised new T[n](), over-aligned and destroying operator new/delete, virtual base diamond C2 constructors, coroutine await_transform, nested co_await/co_return co_await/co_yield co_await, __builtin_coro_* intrinsics, non-trivial get_return_object converting-constructor hidden-pointer ABI, and static promise_type operator new/delete, -fno-exceptions and freestanding EH omission, lambda init-captures, and single-evaluation array/reference structured bindings. */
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
        doc /* SSA IR representation and construction preserving linkage, weak undefined symbol metadata, volatile load/store propagation, and conditional throw lowering. */
        part opcodes : SSAOpcodeValues;
        part linkagePolicy : SymbolLinkagePolicy;
        action buildSsa : ConstructSsaModule;
    }

    action def OptimiseSsaPasses {
        doc /* Execute Mem2Reg, constant folding, CSE, DCE, CFG cleanup, and inlining. */
    }

    part def SsaOptimizerUnit {
        doc /* Semantics-preserving SSA optimisation pass pipeline with volatile preservation across Mem2Reg and DCE and guarded INT64_MIN / -1 constant folding. */
        action optimise : OptimiseSsaPasses;
    }

    action def VerifySsaDominanceAndDefs {
        doc /* Check SSA single-definition, dominance, and terminator invariants. */
    }

    part def SsaVerifierUnit {
        doc /* Mandatory structural verifier at the SSA-to-MIR boundary. */
        action verifySsa : VerifySsaDominanceAndDefs;
    }
}
