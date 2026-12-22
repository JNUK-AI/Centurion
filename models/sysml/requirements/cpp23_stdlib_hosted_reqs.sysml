package CenturionCpp23StdlibHostedRequirements {
    doc /* Normative ISO/IEC 14882:2024 requirements for hosted standard library clauses 29-33. */
    private import CenturionNormativeRef::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-CPP23-29-01'> StdlibTimeChronoAndCalendars {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "29";
            normType = "shall";
        }
        doc /*
         * Sovereign stdlib shall provide <chrono> (durations, time points, system,
         * steady, high_resolution, utc, tai, gps, and file clocks, calendars, time
         * zones, formatting, and UDLs) and <ctime>.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-30-01'> StdlibLocalizationAndFacets {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "30";
            normType = "shall";
        }
        doc /*
         * Sovereign stdlib shall provide <locale> and <clocale> including
         * std::locale, use_facet, has_facet, ctype, codecvt, num_get, num_put,
         * numpunct, collate, time_get, time_put, money_get, money_put, and messages.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-31-01'> StdlibIostreamsPrintAndSpanstream {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /*
         * Sovereign stdlib shall provide <iosfwd>, <ios>, <streambuf>, <istream>,
         * <ostream>, <iostream>, <iomanip>, <sstream>, <fstream>, <spanstream>,
         * <syncstream>, <print> (std::print and std::println), <cstdio>, and
         * <cinttypes>.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-31.12-01'> StdlibFilesystemLibrary {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.12";
            normType = "shall";
        }
        doc /*
         * Sovereign stdlib shall provide <filesystem> including path,
         * filesystem_error, directory_entry, directory_iterator,
         * recursive_directory_iterator, file_status, space_info, and filesystem
         * operations.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-32-01'> StdlibRegularExpressionsLibrary {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "32";
            normType = "shall";
        }
        doc /*
         * Sovereign stdlib shall provide <regex> including basic_regex, sub_match,
         * match_results, regex_match, regex_search, regex_replace, regex_iterator,
         * regex_token_iterator, and standard regex grammars.
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-33-01'> StdlibConcurrencyAtomicsThreadsAndSync {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "33";
            normType = "shall";
        }
        doc /*
         * Sovereign stdlib shall provide <atomic> (atomic, atomic_ref, atomic_flag,
         * wait and notify), <thread> (thread and jthread), <stop_token>, <mutex>,
         * <shared_mutex>, <condition_variable>, <semaphore>, <latch>, <barrier>,
         * and <future> (promise, future, shared_future, packaged_task, and async).
         */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-STDLIB-17C'> StdlibNumericsTimeLocaleIoFsRegexConcurrencyConformance {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-33";
            normType = "shall";
        }
        doc /*
         * Sovereign stdlib shall satisfy Clauses 27-33 and Annex D conformance for
         * <cmath>, <random>, <valarray>, <chrono>, <locale>, <iomanip>, <sstream>,
         * <filesystem>, <regex>, <atomic>, concurrency primitives, and C headers.
         */
        subject stdlib : StdlibModule;
    }
}
