package CenturionCpp23StdlibRequirements {
    doc /* Normative ISO/IEC 14882:2024 requirements covering standard library clauses 16-28 and Annex D. */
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

    requirement def <'REQ-CPP23-16-01'> StdlibComplianceAndFeatureTestMacros {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16 / 17.3.2";
            normType = "shall";
        }
        doc /*
         * Sovereign stdlib headers shall satisfy freestanding and hosted library
         * rules, maintain reserved-name hygiene, export std and std.compat modules,
         * and define only truthful __cpp_lib_* feature-test macros in <version>.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-17-02'> StdlibLanguageSupportFullConformance {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /*
         * Sovereign language-support headers shall provide <csetjmp> and <csignal>,
         * full <compare> (common_comparison_category and <typeinfo> <=>),
         * intrinsic-backed <source_location>, complete <stdfloat> and <limits>
         * (IEEE-754 infinity and NaN), and full std::exception_ptr support.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-18-02'> StdlibConceptsFullConformance {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "18";
            normType = "shall";
        }
        doc /*
         * Sovereign <concepts> header shall implement all ISO Clause 18 concepts
         * including full common_with and common_reference_with constraints verified
         * against libc++ conformance tests.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-19-02'> StdlibDiagnosticsAndStacktraceCapture {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "19";
            normType = "shall";
        }
        doc /*
         * Sovereign diagnostics headers shall capture real stack frames and symbols
         * in <stacktrace> and pass full <system_error> and <stdexcept> conformance.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-20-02'> StdlibMemoryFullCpp23Conformance {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "20";
            normType = "shall";
        }
        doc /*
         * Sovereign memory headers shall provide std::out_ptr, std::inout_ptr,
         * std::start_lifetime_as, std::allocate_at_least, shared_ptr array and
         * atomic specializations, and full allocator_traits without compiler-gap
         * workarounds.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-21-02'> StdlibMetaprogrammingIntrinsicsAndRatio {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21";
            normType = "shall";
        }
        doc /*
         * Sovereign <type_traits> shall use compiler intrinsics for
         * is_constant_evaluated, triviality, layout, enum, nothrow, array, and
         * member-function traits without fallbacks, and stdlib shall provide <ratio>.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-22-02'> StdlibCharconvFormatAndVocabConformance {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /*
         * Sovereign utility library shall provide <charconv> (to_chars, from_chars),
         * <format> (format, format_to, vformat, compile-time format checks),
         * move_only_function, bind_back, and full libc++ conformance for <expected>,
         * <optional>, <variant>, <any>, <tuple>, <utility>, and <functional>.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-23-02'> StdlibStringsCharClassificationAndUdls {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23";
            normType = "shall";
        }
        doc /*
         * Sovereign string library shall provide <cctype>, <cwctype>, <cwchar>,
         * <cuchar>, constexpr std::basic_string, ""s and ""sv UDL operators,
         * contains, resize_and_overwrite, and char, wchar_t, char8_t, char16_t,
         * and char32_t specializations.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-24-02'> StdlibSequenceAssociativeUnorderedAndFlatContainers {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /*
         * Sovereign container library shall provide <deque>, <forward_list>, <list>,
         * <map>, <set>, <unordered_map>, <unordered_set>, <queue>, <stack>,
         * <flat_map>, <flat_set>, from_range_t construction and insertion, and
         * full vector<bool> conformance.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-26-02'> StdlibFullRangesViewsAndGenerator {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "25 / 26";
            normType = "shall";
        }
        doc /*
         * Sovereign iterator and ranges libraries shall provide basic_const_iterator,
         * move_sentinel, zip, zip_transform, adjacent, adjacent_transform, join_with,
         * slide, chunk, chunk_by, as_rvalue, as_const, repeat, stride,
         * cartesian_product, enumerate, ranges::to, and coroutine <generator>.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-27-02'> StdlibExecutionPoliciesAndFullNumerics {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27 / 28";
            normType = "shall";
        }
        doc /*
         * Sovereign algorithms and numerics libraries shall provide <execution>
         * parallel policies, full C++23 <algorithm> (ranges::fold_*, starts_with,
         * ends_with, contains, constexpr algorithms), <complex>, <random>,
         * <valarray>, <numbers>, <cfenv>, and constexpr <cmath>.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-D-02'> StdlibFullAnnexDCCompatibilityHeaders {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /*
         * Sovereign Annex D headers shall provide <assert.h>, <ctype.h>, <errno.h>,
         * <fenv.h>, <float.h>, <inttypes.h>, <limits.h>, <locale.h>, <math.h>,
         * <setjmp.h>, <signal.h>, <stdbool.h>, <stdio.h>, <stdlib.h>, <string.h>,
         * <tgmath.h>, <time.h>, <uchar.h>, <wchar.h>, <wctype.h>, and <strstream>.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-STDLIB-17A'> StdlibLanguageSupportMetaAndUtilitiesConformance {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16-22";
            normType = "shall";
        }
        doc /*
         * Sovereign stdlib shall satisfy Clauses 16-22 conformance for <version>,
         * <type_traits> (integral_constant, bool_constant, basic_common_reference,
         * and variadic common_reference), <utility> (allocator_arg_t and conditional
         * noexcept exchange), <memory>, <functional> (transparent operator functors),
         * <tuple>, <expected>, and hosted <cstdlib> process functions.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-STDLIB-17B'> StdlibStringsContainersIteratorsRangesAlgorithmsConformance {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23-26";
            normType = "shall";
        }
        doc /*
         * Sovereign stdlib shall satisfy Clauses 23-26 conformance for <string>,
         * <string_view>, containers, <iterator> (data and empty for initializer_list),
         * <ranges> (std::views, views::all_t, two-argument iota_view, and istream_view),
         * <algorithm>, and <numeric>.
         */
        subject stdlib : StdlibModule;
    }
}
