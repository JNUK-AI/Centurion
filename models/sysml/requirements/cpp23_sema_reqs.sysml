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

    requirement def <'REQ-CPP23-6.3-01'> OdrScopesAndCompleteClassLookup {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.3 / 6.4";
            normType = "shall";
        }
        doc /*
         * Sema shall enforce the One Definition Rule, match redeclarations including
         * constexpr forward declarations and template redeclarations, and perform
         * complete-class context lookup for member bodies, default arguments, NSDMIs,
         * and exception specifications.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-6.5-02'> QualifiedUsingInheritedStaticAndHiddenFriendLookup {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /*
         * SemaLookup shall resolve qualified names through using-declarations,
         * inherited static members from base classes, hidden-friend ADL,
         * elaborated type specifiers, and self-qualified nested template names.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-6.6-01'> LinkageStorageDurationsObjectLifetimesAndInitOrder {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.6 / 6.7 / 6.9";
            normType = "shall";
        }
        doc /*
         * HirModule shall enforce internal, external, and module linkage, static,
         * thread-local, automatic, and dynamic storage durations, object and
         * implicit-lifetime rules, cross-TU dynamic initialization order, and
         * reverse-order destruction through __cxa_atexit and __cxa_thread_atexit.
         */
        subject hir : HirModule;
    }

    requirement def <'REQ-CPP23-7.2-01'> ValueCategoriesCopyElisionAndOperators {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.2 / 7.5 / 7.6";
            normType = "shall";
        }
        doc /*
         * Sema shall enforce lvalue, xvalue, and prvalue categories, guaranteed copy
         * elision, noexcept(expr), placement, aligned, and destroying new/delete,
         * address of free functions, pointer-to-member operators, typeid, dynamic_cast,
         * three-way comparison, conditional operator rules, generic and templated
         * lambdas, static operator(), and requires-expressions.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-7.7-02'> FullCpp23ConstexprAndConstevalEngine {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /*
         * SemaConstEval shall support std::is_constant_evaluated() and if consteval,
         * transient constexpr dynamic allocation, constexpr virtual dispatch, active
         * union member tracking, constexpr static variables, constexpr goto,
         * immediate function escalation (P2564), arithmetic array bounds, and
         * undefined-behavior rejection.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-11-02'> Cpp23ClassFeaturesDeducingThisAndComparisons {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 11.10";
            normType = "shall";
        }
        doc /*
         * SemaClass shall implement explicit object member functions (deducing this),
         * defaulted == and <=> synthesis, out-of-line member and enclosing-class
         * static member definitions, virtual bases and diamond inheritance, bit-fields,
         * unrestricted unions, friend templates, and constrained special-member triviality.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-12-01'> FullCpp23OverloadRewritingAndUdlResolution {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.6";
            normType = "shall";
        }
        doc /*
         * SemaOverload shall generate rewritten and synthesized == and <=> candidates,
         * rank reference-to-array overloads, handle user-defined and contextual
         * conversions, resolve ref-qualified and explicit-object member overloads,
         * select overloaded function addresses, and resolve UDL operator calls.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-13.7-01'> TemplatePartialSpecVariadicPacksAndClassNttps {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.2 / 13.7";
            normType = "shall";
        }
        doc /*
         * SemaTemplate shall support partial and explicit specializations for class
         * and variable templates (arrays T[] and T[N], member-function pointers,
         * cv-qualified pointers and references, and constrained partial specs),
         * variadic pack expansion in all contexts, class-type, floating-point, and
         * auto NTTPs, default NTTP variables, template template parameters, and
         * explicit instantiation.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-13.8-01'> TwoPhaseTemplateLookupAndDependentExpressions {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.8 / 13.10";
            normType = "shall";
        }
        doc /*
         * SemaTemplate shall enforce two-phase name lookup, dependent member and
         * local operators (++, --, -, ==), dependent ::template and alias
         * template-ids, trailing decltype self-references, template argument
         * deduction, function template partial ordering, and constraint satisfaction
         * caching.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-6-03'> EnclosingClassLookupAdlAndFriendVisibility {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /*
         * SemaLookup shall resolve enclosing-class nested enums, static constants,
         * and type aliases. It shall find ADL candidates across associated
         * namespaces, include non-member operator templates, and enforce friend
         * visibility.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-11-03'> ClassImplicitSpecialMembersAndAggregateNew {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 9.4";
            normType = "shall";
        }
        doc /*
         * SemaClass shall support implicit copy and move construction, C++20
         * parenthesized aggregate initialization in new-expressions, enclosing-scope
         * static constant analysis, and class access checks.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-12-03'> OverloadStrictWeakOrderArrowChainingAndTemplateOps {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.4";
            normType = "shall";
        }
        doc /*
         * SemaOverload shall keep strict weak ordering for standard conversion
         * sequences. It shall resolve non-member function template binary and
         * comparison operators with rewriting, and bound iterative operator->
         * chaining.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-13-03'> TemplateOverloadSetsDeductionAndSfinae {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /*
         * SemaTemplateDeduct and SemaTemplateInstantiate shall instantiate full
         * class template member overload sets, default arguments, and partial or
         * explicit specializations. They shall support function template deduction,
         * pack expansion, partial ordering, and SFINAE snapshot isolation.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-13.7-03'> ConceptNormalizationParameterMappingAndDepth {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7.7.3";
            normType = "shall";
        }
        doc /*
         * SemaConcepts shall normalize constraints with parameter-mapping atomic
         * identity. It shall compute subsumption partial ordering and enforce
         * bounded instantiation and normalization depth.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-21.3-01'> CompilerTypeTraitIntrinsicsAndCoreBuiltins {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21.3 / 15.2";
            normType = "shall";
        }
        doc /*
         * SemaClass, Sema, SemaConstEval, ParserExpr, Preprocessor, and HIR shall
         * support compiler type-trait intrinsics and core builtins including
         * __is_same, __is_convertible, __is_constructible, __is_assignable,
         * __is_destructible, nothrow and trivial variants, __builtin_launder,
         * __builtin_constant_p, __builtin_assume, and __builtin_source_location.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-7.7-03'> ConstEvalObjectModelAndLifetimeSafety {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7 / 6.9.3.2";
            normType = "shall";
        }
        doc /*
         * ConstEvalVM and Sema shall enforce transient constexpr dynamic
         * allocation, lifetime-ended object rejection, double-free detection,
         * constinit constant-initializer checking, constexpr dynamic_cast and
         * typeid, explicit destructor calls, and P2564R3 immediate escalation.
         */
        subject sema : SemaModule;
    }
}
