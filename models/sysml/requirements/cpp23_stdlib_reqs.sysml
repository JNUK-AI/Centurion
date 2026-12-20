package CenturionCpp23StdlibRequirements {
    doc /* Normative ISO/IEC 14882:2024 requirements covering all 59 sovereign stdlib headers. */
    private import CenturionNormativeRef::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-CPP23-17-01'> StdlibLanguageSupport {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /*
         * Sovereign language-support headers shall provide types, limits,
         * allocation, RTTI, exceptions, comparisons, coroutines, and C wrappers.
         */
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
        doc /*
         * Sovereign diagnostics headers shall provide assertions, errno,
         * standard exceptions, system_error, and stacktrace facilities.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-20-01'> StdlibMemoryManagement {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "20";
            normType = "shall";
        }
        doc /*
         * Sovereign memory headers shall provide smart pointers, allocators,
         * uninitialized algorithms, memory_resource, and scoped_allocator.
         */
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
        doc /*
         * Sovereign utility and vocabulary headers shall provide pair, tuple,
         * optional, variant, any, expected, bitset, bit, functional, and typeindex.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-23-01'> StdlibStringsLibrary {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23";
            normType = "shall";
        }
        doc /*
         * Sovereign string headers shall provide basic_string, basic_string_view,
         * char_traits, and cstring wrappers compliant with clause 23.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-24-01'> StdlibContainersAndViews {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /*
         * Sovereign container and view headers shall provide array, vector,
         * span, and mdspan interfaces compliant with clause 24.
         */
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
         * customization points, and standard adaptors.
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
        doc /*
         * Sovereign algorithm, numeric, cmath, and cstdio headers shall provide
         * classic and ranges algorithms, numeric reductions, and C I/O wrappers.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-D-01'> StdlibCCompatAndInternalDetail {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /*
         * Sovereign Annex D C compatibility headers and stdlib/__detail helpers
         * shall supply freestanding primitives without host STL dependencies.
         */
        subject stdlib : StdlibModule;
    }
}
