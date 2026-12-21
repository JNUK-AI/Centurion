package CenturionCpp23LexPpRequirements {
    doc /* Normative ISO/IEC 14882:2024 requirements for lexer and preprocessor modules. */
    private import CenturionNormativeRef::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-CPP23-5-01'> LexicalPhasesAndTokenization {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5";
            normType = "shall";
        }
        doc /*
         * Lexer and Token shall implement ISO C++23 translation phases 1-3,
         * UTF-8 identifiers, raw strings, numeric literals, and digraphs.
         */
        subject lex : LexModule;
    }

    requirement def <'REQ-CPP23-15-01'> PreprocessingDirectivesAndMacros {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15";
            normType = "shall";
        }
        doc /*
         * Preprocessor shall evaluate directives, expand macros with hiding
         * sets, support __VA_OPT__, and resolve header inclusions deterministically.
         */
        subject lex : LexModule;
    }

    requirement def <'REQ-CPP23-5-02'> Cpp23UnicodeLiteralsAndUdlTokens {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5.3 / 5.13";
            normType = "shall";
        }
        doc /*
         * Lexer and Token shall support XID_Start and XID_Continue Unicode
         * identifiers (P1949), universal character names (\u, \U, \N{...}),
         * delimited escapes (\o{...}, \x{...}), z and uz size suffixes, extended
         * float suffixes (f16, f32, f64, f128, bf16), UTF string and character
         * prefixes (u8, u, U, L), and user-defined literal tokens.
         */
        subject lex : LexModule;
    }

    requirement def <'REQ-CPP23-15-02'> Cpp23PreprocessingDirectivesAndIntrinsics {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /*
         * Preprocessor shall evaluate #elifdef, #elifndef, #warning, __has_include,
         * and __has_cpp_attribute, expose truthful __cpp_* core feature-test macros,
         * and provide required builtins (__builtin_is_constant_evaluated,
         * __builtin_addressof, __underlying_type, __builtin_unreachable,
         * __builtin_FILE/LINE/FUNCTION/COLUMN, and type-trait builtins).
         */
        subject lex : LexModule;
    }

    requirement def <'REQ-CPP23-15-03'> PreprocessorSourceMapAndLineDirectiveFidelity {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.5";
            normType = "shall";
        }
        doc /*
         * Preprocessor and SourceManager shall map every preprocessed line back to its
         * exact origin FileID and logical line across nested #include expansions,
         * line continuations, and #line directives.
         */
        subject lex : LexModule;
    }

    requirement def <'REQ-CPP23-5-03'> LexerEdgeCasesAndPreprocessorHardening {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5 / 15";
            normType = "shall";
        }
        doc /*
         * Lexer and Preprocessor shall handle C++23 UCNs, raw strings in macro
         * arguments, #elifdef/#elifndef, __VA_OPT__, digraph/trigraph rules, and
         * extended floating-point suffixes reliably.
         */
        subject lex : LexModule;
    }
}
