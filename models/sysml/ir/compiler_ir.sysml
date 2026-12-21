package CenturionCompilerIr {
    doc /* Compiler diagnostic, scope, overload, ConstEval, and SSA opcode enumerator constants. */
    private import ScalarValues::*;

    part def DiagnosticSeverityValues {
        doc /* Enumerator ordinals for compiler::DiagnosticSeverity. */
        attribute Note : Integer = 0;
        attribute Warning : Integer = 1;
        attribute Error : Integer = 2;
    }

    part def DiagnosticIdValues {
        doc /* Enumerator ordinals for compiler::DiagnosticId. */
        attribute None : Integer = 0;
        attribute UnexpectedCharacter : Integer = 1;
        attribute UnterminatedBlockComment : Integer = 2;
        attribute ExpectedToken : Integer = 3;
        attribute ExpectedExpression : Integer = 4;
        attribute ExpectedType : Integer = 5;
        attribute UndeclaredIdentifier : Integer = 6;
        attribute DuplicateDeclaration : Integer = 7;
        attribute ArgumentCountMismatch : Integer = 8;
        attribute TypeMismatch : Integer = 9;
        attribute MissingReturnStatement : Integer = 10;
        attribute InvalidRedZoneAccess : Integer = 11;
        attribute InvalidKernelRelocation : Integer = 12;
        attribute IncludeNotFound : Integer = 13;
        attribute PreprocessorError : Integer = 14;
        attribute PreprocessorWarning : Integer = 15;
        attribute StaticAssertFailed : Integer = 16;
        attribute InvalidInlineAsm : Integer = 17;
        attribute ConstraintNotSatisfied : Integer = 18;
        attribute AmbiguousOverload : Integer = 19;
        attribute DeletedFunctionCall : Integer = 20;
        attribute ConstEvalRequired : Integer = 21;
        attribute ExceptionsDisabled : Integer = 22;
        attribute RttiDisabled : Integer = 23;
        attribute OverrideError : Integer = 24;
        attribute AbstractClassInstantiation : Integer = 25;
        attribute ModuleNotFound : Integer = 26;
        attribute ModulePrivateAccess : Integer = 27;
        attribute InvalidCoroutine : Integer = 28;
        attribute AccessViolation : Integer = 29;
        attribute AmbiguousMember : Integer = 30;
        attribute VerifierFailure : Integer = 31;
        attribute NarrowingConversion : Integer = 32;
        attribute IncompleteType : Integer = 33;
        attribute InvalidCast : Integer = 34;
        attribute NonConstLValueBind : Integer = 35;
        attribute ConstEvalFailure : Integer = 36;
        attribute DeductionFailure : Integer = 37;
        attribute OdrRedefinition : Integer = 38;
        attribute PackArityMismatch : Integer = 39;
    }

    part def ScopeKindValues {
        doc /* Enumerator ordinals for compiler::ScopeKind. */
        attribute Global : Integer = 0;
        attribute Namespace : Integer = 1;
        attribute InlineNamespace : Integer = 2;
        attribute Class : Integer = 3;
        attribute Block : Integer = 4;
    }

    part def ConversionRankValues {
        doc /* Enumerator values for compiler::ConversionRank. */
        attribute ExactMatch : Integer = 0;
        attribute Promotion : Integer = 1;
        attribute StandardConversion : Integer = 2;
        attribute UserDefined : Integer = 3;
        attribute Ellipsis : Integer = 4;
        attribute Invalid : Integer = 5;
    }

    part def APValueKindValues {
        doc /* Enumerator ordinals for compiler::APValueKind. */
        attribute Uninitialized : Integer = 0;
        attribute Void : Integer = 1;
        attribute Int : Integer = 2;
        attribute Float : Integer = 3;
        attribute Pointer : Integer = 4;
        attribute MemberPointer : Integer = 5;
        attribute Array : Integer = 6;
        attribute Struct : Integer = 7;
    }

    part def SSAOpcodeValues {
        doc /* Enumerator ordinals for compiler::SSAOpcode. */
        attribute ConstInt : Integer = 0;
        attribute ConstFloat : Integer = 1;
        attribute Param : Integer = 2;
        attribute Alloca : Integer = 3;
        attribute Load : Integer = 4;
        attribute Store : Integer = 5;
        attribute AddrOf : Integer = 6;
        attribute GlobalAddr : Integer = 7;
        attribute LoadMem : Integer = 8;
        attribute StoreMem : Integer = 9;
        attribute Cast : Integer = 10;
        attribute Unary : Integer = 11;
        attribute Binary : Integer = 12;
        attribute Call : Integer = 13;
        attribute CallIndirect : Integer = 14;
        attribute DynCast : Integer = 15;
        attribute LandingPad : Integer = 16;
        attribute EhSelector : Integer = 17;
        attribute Resume : Integer = 18;
        attribute VaStart : Integer = 19;
        attribute AtomicLoad : Integer = 20;
        attribute AtomicStore : Integer = 21;
        attribute AtomicExchange : Integer = 22;
        attribute AtomicFetchAdd : Integer = 23;
        attribute AtomicCompareExchange : Integer = 24;
        attribute AtomicFence : Integer = 25;
        attribute InlineAsm : Integer = 26;
        attribute Branch : Integer = 27;
        attribute CondBranch : Integer = 28;
        attribute Return : Integer = 29;
    }

    part def CastKindValues {
        doc /* Enumerator ordinals for compiler::CastKind. */
        attribute Static : Integer = 0;
        attribute Reinterpret : Integer = 1;
        attribute Const : Integer = 2;
        attribute CStyle : Integer = 3;
        attribute BitCast : Integer = 4;
    }

    part def SymbolLinkagePolicy {
        doc /* Symbol binding and section policy for internal, weak, undefined weak, and per-function sections. */
        attribute internalBinding : String = "STB_LOCAL";
        attribute explicitWeakBinding : String = "STB_WEAK";
        attribute weakUndefReloc : String = "GotPcRel";
        attribute functionSectionsEnabled : Boolean = true;
        attribute comdatForImplicitWeak : Boolean = true;
    }

    part diagnosticSeverityValues : DiagnosticSeverityValues;
    part diagnosticIdValues : DiagnosticIdValues;
    part scopeKindValues : ScopeKindValues;
    part conversionRankValues : ConversionRankValues;
    part apValueKindValues : APValueKindValues;
    part ssaOpcodeValues : SSAOpcodeValues;
    part castKindValues : CastKindValues;
    part symbolLinkagePolicy : SymbolLinkagePolicy;
}
