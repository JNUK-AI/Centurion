package CenturionPipeline {
    doc /* Top-level compiler module architecture and single-source-of-truth dependency DAG. */
    private import ScalarValues::*;
    private import CenturionTargetAbi::*;
    private import CenturionCompilerIr::*;
    private import CenturionFrontendArchitecture::*;
    private import CenturionMiddleendArchitecture::*;
    private import CenturionBackendRuntimeArchitecture::*;

    port def TargetInfoPort {
        doc /* Provides target triple, code model, and LP64 layout configuration. */
    }
    port def DiagnosticsPort {
        doc /* Receives ASD-STE100 diagnostics and source locations. */
    }
    port def TokenStreamPort {
        doc /* Delivers preprocessed C++23 tokens from lex to parse. */
    }
    port def AstPort {
        doc /* Delivers verified AST nodes from parse to sema and hir. */
    }
    port def HirPort {
        doc /* Delivers verified HIR modules from hir to ssa. */
    }
    port def SsaPort {
        doc /* Delivers verified SSA modules from ssa to x64. */
    }
    port def ElfArtifactPort {
        doc /* Emits ELF64 relocatable objects and executables. */
    }

    part def ModuleDagSpec {
        doc /* Allowed direct cross-module dependencies read by tools/vanguard. */
        attribute targetDeps : String = "";
        attribute diagDeps : String = "";
        attribute lexDeps : String = "diag";
        attribute parseDeps : String = "lex,diag";
        attribute semaDeps : String = "parse,target,diag";
        attribute hirDeps : String = "parse,target,diag";
        attribute ssaDeps : String = "hir,diag";
        attribute x64Deps : String = "ssa,target,diag";
        attribute driverDeps : String = "target,diag,lex,parse,sema,hir,ssa,x64";
    }

    part def TargetModule {
        doc /* Target ABI, code model, and LP64 layout definitions (target/). */
        port targetOut : TargetInfoPort;
        part modes : TargetModeValues;
        part codeModels : CodeModelValues;
        part optLevels : OptLevelValues;
        part layout : Lp64DataLayoutConstants;
    }

    part def DiagModule {
        doc /* Source file registry, line resolution, and STE100 diagnostics (diag/). */
        port diagOut : DiagnosticsPort;
        part severities : DiagnosticSeverityValues;
    }

    part def LexModule {
        doc /* ISO C++23 Phases 1-4 lexer and preprocessor (lex/). */
        port diagIn : DiagnosticsPort;
        port tokensOut : TokenStreamPort;
        part lexer : LexerUnit;
        part preprocessor : PreprocessorUnit;
    }

    part def ParseModule {
        doc /* Recursive-descent parser, AST, TypeSystem, and ASTVerifier (parse/). */
        port diagIn : DiagnosticsPort;
        port tokensIn : TokenStreamPort;
        port astOut : AstPort;
        part typeSystem : TypeSystemUnit;
        part parser : ParserUnit;
        part verifier : AstVerifierUnit;
    }

    part def SemaModule {
        doc /* Semantic analysis, templates, concepts, overload resolution, and ConstEval (sema/). */
        port targetIn : TargetInfoPort;
        port diagIn : DiagnosticsPort;
        port astIn : AstPort;
        part scopeGraph : ScopeGraphUnit;
        part overload : OverloadResolverUnit;
        part classModel : ClassModelUnit;
        part templates : TemplateConceptUnit;
        part constEval : ConstEvalUnit;
    }

    part def HirModule {
        doc /* High-level IR, SysV/Itanium ABIInfo, and HIRVerifier (hir/). */
        port targetIn : TargetInfoPort;
        port diagIn : DiagnosticsPort;
        port astIn : AstPort;
        port hirOut : HirPort;
        part abiInfo : AbiInfoUnit;
        part builder : HirBuilderUnit;
        part verifier : HirVerifierUnit;
    }

    part def SsaModule {
        doc /* SSA IR, optimization passes, and SSAVerifier (ssa/). */
        port diagIn : DiagnosticsPort;
        port hirIn : HirPort;
        port ssaOut : SsaPort;
        part builder : SsaBuilderUnit;
        part optimizer : SsaOptimizerUnit;
        part verifier : SsaVerifierUnit;
    }

    part def X64Module {
        doc /* x86-64 MIR, MIRVerifier, X64Encoder, and ELF64Writer (x64/). */
        port targetIn : TargetInfoPort;
        port diagIn : DiagnosticsPort;
        port ssaIn : SsaPort;
        port elfOut : ElfArtifactPort;
        part machine : X64MachineUnit;
        part verifier : MirVerifierUnit;
        part encoder : X64EncoderUnit;
        part elfWriter : Elf64WriterUnit;
    }

    part def DriverModule {
        doc /* CLI front-end and end-to-end compilation pipeline orchestrator (driver/). */
        port targetIn : TargetInfoPort;
        port diagIn : DiagnosticsPort;
        port elfIn : ElfArtifactPort;
        part driver : CompilerDriverUnit;
    }

    part def RuntimeModule {
        doc /* Sovereign C++23 ABI runtime object (runtime/cxxabi_runtime.cpp). */
        part cxxabi : CxxAbiRuntimeUnit;
    }

    part def StdlibModule {
        doc /* Sovereign freestanding and hosted C++23 standard library headers (stdlib/). */
        part headers : StdlibCoreUnit;
    }

    part def CompilerSystem {
        doc /* Complete sovereign C++23 x86-64 compiler system and dependency DAG. */
        part dag : ModuleDagSpec;
        part target : TargetModule;
        part diag : DiagModule;
        part lex : LexModule;
        part parse : ParseModule;
        part sema : SemaModule;
        part hir : HirModule;
        part ssa : SsaModule;
        part x64 : X64Module;
        part driver : DriverModule;
        part runtime : RuntimeModule;
        part stdlib : StdlibModule;
    }

    part compilerSystem : CompilerSystem;
}
