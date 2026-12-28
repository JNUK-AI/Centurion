package CenturionCpp23SemaRequirements {
    doc /* Normative ISO/IEC 14882:2024 requirements for semantic analysis modules. */
    private import VanguardNormative::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-CPP23-6.5-01'> ScopeGraphAndQualifiedAdlLookup {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* ScopeGraph and SemaLookup shall resolve unqualified, qualified, namespace, and ADL lookups. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-7.7-01'> ConstantExpressionEvaluation {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* ConstEval and SemaConstEval shall evaluate constant expressions using bounded APValue steps. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-11-01'> ClassHierarchyAccessAndSpecialMembers {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11";
            normType = "shall";
        }
        doc /*
         * SemaClass shall validate inheritance hierarchies, virtual overrides,
         * abstract classes, access control, and special member functions.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-12.2-01'> OverloadResolutionAndConversionRanking {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2";
            normType = "shall";
        }
        doc /* Overload and SemaOverload shall rank conversion sequences and select the best viable candidate. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-13.7.7.3-01'> TemplatesSfinaeAndConceptSubsumption {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7.7.3";
            normType = "shall";
        }
        doc /* SemaTemplate shall perform template argument deduction, SFINAE, and normalised concept subsumption. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-ARCH-SEMA-01'> SemanticAnalysisCoordinator {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Sema";
            clause = "1";
            normType = "shall";
        }
        doc /* Sema shall coordinate type checking, diagnostics, and AST annotation across semantic passes. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-6.9.3.2-01'> StaticConstantInitAndAggregateNsdmi {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.9.3.2 / 9.4.2";
            normType = "shall";
        }
        doc /* Sema, ConstEval, and HIR shall perform static constant initialisation of global aggregates. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-6.3-01'> OdrScopesAndCompleteClassLookup {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.3 / 6.4";
            normType = "shall";
        }
        doc /* Sema shall enforce the One Definition Rule, redeclarations, and complete-class lookup. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-6.5-02'> QualifiedUsingInheritedStaticAndHiddenFriendLookup {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* SemaLookup shall resolve using-declarations, inherited static members, and hidden-friend ADL. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-6.6-01'> LinkageStorageDurationsObjectLifetimesAndInitOrder {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.6 / 6.7 / 6.9";
            normType = "shall";
        }
        doc /* HirModule shall enforce linkage, storage durations, lifetimes, and dynamic initialisation order. */
        subject hir : HirModule;
    }

    requirement def <'REQ-CPP23-7.2-01'> ValueCategoriesCopyElisionAndOperators {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.2 / 7.5 / 7.6";
            normType = "shall";
        }
        doc /* Sema shall enforce value categories, copy elision, operators, lambdas, and requires-expressions. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-7.7-02'> FullCpp23ConstexprAndConstevalEngine {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* SemaConstEval shall support constexpr allocation, virtual dispatch, unions, and immediate escalation. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-11-02'> Cpp23ClassFeaturesDeducingThisAndComparisons {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 11.10";
            normType = "shall";
        }
        doc /* SemaClass shall support deducing this, defaulted comparisons, virtual bases, bit-fields, and friend templates. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-12-01'> FullCpp23OverloadRewritingAndUdlResolution {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.6";
            normType = "shall";
        }
        doc /* SemaOverload shall resolve rewritten comparisons, user-defined conversions, ref-qualified methods, and UDL calls. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-13.7-01'> TemplatePartialSpecVariadicPacksAndClassNttps {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.2 / 13.7";
            normType = "shall";
        }
        doc /* SemaTemplate shall support partial specialisations, variadic packs, class NTTPs, and explicit instantiations. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-13.8-01'> TwoPhaseTemplateLookupAndDependentExpressions {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.8 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplate shall enforce two-phase lookup, dependent template syntax, and constraint caching. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-6-03'> EnclosingClassLookupAdlAndFriendVisibility {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* SemaLookup shall resolve enclosing-class members, ADL candidates, and friend visibility. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-11-03'> ClassImplicitSpecialMembersAndAggregateNew {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 9.4";
            normType = "shall";
        }
        doc /* SemaClass shall support implicit special members, aggregate new-expressions, and member access checks. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-12-03'> OverloadStrictWeakOrderArrowChainingAndTemplateOps {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.4";
            normType = "shall";
        }
        doc /* SemaOverload shall preserve conversion strict weak ordering and resolve rewritten operator templates. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-13-03'> TemplateOverloadSetsDeductionAndSfinae {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplate shall instantiate template overload sets, perform deduction, and isolate SFINAE failures. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-13.7-03'> ConceptNormalisationParameterMappingAndDepth {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7.7.3";
            normType = "shall";
        }
        doc /* SemaConcepts shall normalise constraints, compute subsumption order, and bound recursion depth. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-21.3-01'> CompilerTypeTraitIntrinsicsAndCoreBuiltins {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21.3 / 15.2";
            normType = "shall";
        }
        doc /* The compiler shall evaluate ISO type-trait intrinsics and core builtin functions. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-7.7-03'> ConstEvalObjectModelAndLifetimeSafety {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7 / 6.9.3.2";
            normType = "shall";
        }
        doc /* ConstEvalVM shall reject ended lifetimes, double frees, and invalid constant initialisers. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-13.8-02'> StructFieldConceptsAndDefaultEnclosingNttps {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.5.3 / 13.8";
            normType = "shall";
        }
        doc /* SemaModule shall resolve struct-field concept constraints, empty-angle default NTTPs, and enclosing class NTTPs. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-33.5-01'> PostOperationAtomicFetchBuiltins {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.7 / 33.5";
            normType = "shall";
        }
        doc /* SemaModule and HirModule shall validate and lower post-operation atomic fetch builtins returning updated values. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-13.8-03'> ConstrainedClassNttpAndCanonicalRecordRefresh {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.8";
            normType = "shall";
        }
        doc /* SemaModule shall instantiate concept-constrained class templates carrying concrete non-type arguments and refresh canonical record types. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-6.5-03'> LinkageBlockUsingAndNamespaceNttpAliasLookup {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5 / 9.11";
            normType = "shall";
        }
        doc /* SemaModule shall resolve namespace constant NTTP arguments in type aliases and honour using-namespace directives inside linkage specifications. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-7.7-04'> ConstEvalFuncPtrAggregatesAndLongDouble {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* SemaModule shall evaluate constexpr aggregate arrays containing function pointers and constexpr long double arithmetic expressions. */
        subject sema : SemaModule;
    }
}
