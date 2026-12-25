package CenturionCpp23StdlibHostedRequirements {
    doc /* Normative ISO/IEC 14882:2024 requirements for hosted standard library clauses 29-33. */
    private import VanguardNormative::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-CPP23-29-01'> StdlibTimeChronoAndCalendars {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "29";
            normType = "shall";
        }
        doc /* Sovereign chrono headers shall supply clocks, durations, calendars, time zones, and formatting. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-30-01'> StdlibLocalisationAndFacets {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "30";
            normType = "shall";
        }
        doc /* Sovereign locale headers shall supply std::locale and standard formatting facets. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-31-01'> StdlibIostreamsPrintAndSpanstream {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* Sovereign I/O headers shall supply streams, spanstream, syncstream, print, and cstdio. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-31.12-01'> StdlibFilesystemLibrary {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.12";
            normType = "shall";
        }
        doc /* Sovereign filesystem header shall supply paths, errors, directory iterators, and file operations. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-32-01'> StdlibRegularExpressionsLibrary {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "32";
            normType = "shall";
        }
        doc /* Sovereign regex header shall supply regular expressions, match results, and standard grammars. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-33-01'> StdlibConcurrencyAtomicsThreadsAndSync {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "33";
            normType = "shall";
        }
        doc /* Sovereign concurrency headers shall supply atomics, threads, mutexes, semaphores, and futures. */
        subject stdlib : StdlibModule;
    }

    requirement def <'REQ-CPP23-STDLIB-17C'> StdlibNumericsTimeLocaleIoFsRegexConcurrencyConformance {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-33";
            normType = "shall";
        }
        doc /* Sovereign stdlib shall satisfy Clauses 27-33 conformance across numerics and concurrency headers. */
        subject stdlib : StdlibModule;
    }
}
