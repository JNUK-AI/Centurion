package CenturionCpp23StdlibRequirements {
    doc /* Normative ISO/IEC 14882:2024 requirements covering standard library clauses 16-28 and Annex D. */
    private import VanguardNormative::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-CPP23-17-01'> StdlibLanguageSupport {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* Sovereign language-support headers shall supply types, limits, allocation, RTTI, exceptions, and coroutines. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-18-01'> StdlibConceptsLibrary {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "18";
            normType = "shall";
        }
        doc /*
         * Sovereign concepts header shall define fundamental language and
         * comparison concepts specified by ISO/IEC 14882:2024 clause 18.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-19-01'> StdlibDiagnosticsLibrary {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "19";
            normType = "shall";
        }
        doc /* Sovereign diagnostics headers shall supply assertions, errno, exceptions, system_error, and stacktrace. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-20-01'> StdlibMemoryManagement {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "20";
            normType = "shall";
        }
        doc /* Sovereign memory headers shall supply smart pointers, allocators, and memory resources. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-21-01'> StdlibMetaprogramming {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21";
            normType = "shall";
        }
        doc /*
         * Sovereign type_traits header shall provide compile-time type queries
         * and transformations specified by ISO/IEC 14882:2024 clause 21.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-22-01'> StdlibGeneralUtilitiesAndVocab {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* Sovereign utility headers shall supply pair, tuple, optional, variant, expected, and bitset. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-23-01'> StdlibStringsLibrary {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23";
            normType = "shall";
        }
        doc /* Sovereign string headers shall supply basic_string, basic_string_view, char_traits, and cstring. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-24-01'> StdlibContainersAndViews {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* Sovereign container headers shall supply array, vector, span, and mdspan interfaces. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-25-01'> StdlibIteratorsLibrary {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "25";
            normType = "shall";
        }
        doc /*
         * Sovereign iterator header shall provide iterator concepts, traits,
         * customisation points, and standard adaptors.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-26-01'> StdlibRangesLibrary {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "26";
            normType = "shall";
        }
        doc /*
         * Sovereign ranges header shall provide range concepts, access CPOs,
         * subrange, views, and range adaptor pipelines.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-27-01'> StdlibAlgorithmsAndNumerics {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-28";
            normType = "shall";
        }
        doc /* Sovereign algorithm headers shall supply classic algorithms, ranges algorithms, and numeric reductions. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-D-01'> StdlibCCompatAndInternalDetail {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* Sovereign Annex D headers and detail helpers shall supply freestanding C primitives. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-16-01'> StdlibComplianceAndFeatureTestMacros {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16 / 17.3.2";
            normType = "shall";
        }
        doc /* Sovereign stdlib shall enforce reserved-name hygiene, module exports, and truthful feature-test macros. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-17-02'> StdlibLanguageSupportFullConformance {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* Sovereign language-support headers shall supply compare, source_location, stdfloat, limits, and exception_ptr. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-18-02'> StdlibConceptsFullConformance {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "18";
            normType = "shall";
        }
        doc /* Sovereign concepts header shall implement ISO Clause 18 concepts including common_with constraints. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-19-02'> StdlibDiagnosticsAndStacktraceCapture {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "19";
            normType = "shall";
        }
        doc /* Sovereign diagnostics headers shall capture stack frames and pass system_error conformance. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-20-02'> StdlibMemoryFullCpp23Conformance {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "20";
            normType = "shall";
        }
        doc /* Sovereign memory headers shall supply out_ptr, start_lifetime_as, allocate_at_least, and shared_ptr extensions. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-21-02'> StdlibMetaprogrammingIntrinsicsAndRatio {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21";
            normType = "shall";
        }
        doc /* Sovereign type_traits shall use compiler intrinsics and provide the ratio header. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-22-02'> StdlibCharconvFormatAndVocabConformance {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* Sovereign utility headers shall supply charconv, format, move_only_function, and vocabulary conformance. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-23-02'> StdlibStringsCharClassificationAndUdls {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23";
            normType = "shall";
        }
        doc /* Sovereign string headers shall supply character classification, constexpr strings, and UDL operators. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-24-02'> StdlibSequenceAssociativeUnorderedAndFlatContainers {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* Sovereign container headers shall supply sequence, associative, unordered, and flat containers. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-26-02'> StdlibFullRangesViewsAndGenerator {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "25 / 26";
            normType = "shall";
        }
        doc /* Sovereign ranges headers shall supply C++23 views, ranges::to, and coroutine generator. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-27-02'> StdlibExecutionPoliciesAndFullNumerics {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27 / 28";
            normType = "shall";
        }
        doc /* Sovereign numerics headers shall supply execution policies, constexpr algorithms, complex, and random. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-D-02'> StdlibFullAnnexDCCompatibilityHeaders {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* Sovereign Annex D headers shall supply standard C compatibility and strstream headers. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-STDLIB-17A'> StdlibLanguageSupportMetaAndUtilitiesConformance {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16-22";
            normType = "shall";
        }
        doc /* Sovereign stdlib shall satisfy Clauses 16-22 conformance across support and utility headers. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-STDLIB-17B'> StdlibStringsContainersIteratorsRangesAlgorithmsConformance {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23-26";
            normType = "shall";
        }
        doc /* Sovereign stdlib shall satisfy Clauses 23-26 conformance across string and range headers. */
        subject stdlib : StdlibModule;
    }
}
