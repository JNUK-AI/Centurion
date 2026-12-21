package CenturionCpp23SemaRequirements {
    doc /* Normative ISO/IEC 14882:2024 requirements for semantic analysis modules. */
    private import CenturionNormativeRef::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-CPP23-6.5-01'> ScopeGraphAndQualifiedAdlLookup {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /*
         * ScopeGraph and SemaLookup shall resolve unqualified, qualified,
         * namespace, inline namespace, using, and ADL name lookups.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-7.7-01'> ConstantExpressionEvaluation {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /*
         * ConstEval and SemaConstEval shall evaluate constexpr and consteval
         * expressions using APValue objects with bounded step execution.
         */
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
        doc /*
         * Overload and SemaOverload shall rank implicit conversion sequences
         * and select the unique best viable overload or report ambiguity.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-13.7.7.3-01'> TemplatesSfinaeAndConceptSubsumption {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7.7.3";
            normType = "shall";
        }
        doc /*
         * SemaTemplate shall perform template argument deduction, SFINAE,
         * variadic pack expansion, and normalized concept subsumption checks.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-ARCH-SEMA-01'> SemanticAnalysisCoordinator {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Sema";
            clause = "1";
            normType = "shall";
        }
        doc /*
         * Sema shall coordinate type checking, semantic diagnostics, and AST
         * annotation across lookup, overload, class, template, and ConstEval.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-6.9.3.2-01'> StaticConstantInitAndAggregateNsdmi {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.9.3.2 / 9.4.2";
            normType = "shall";
        }
        doc /*
         * Sema, ConstEval, and HIR shall perform static constant initialization
         * of global structs and arrays with default member initializers, nested
         * braced-init-lists, converting constructors, enum storage widths,
         * long double promotions, and function-pointer alias resolution.
         */
        subject sema : SemaModule;
    }
}
