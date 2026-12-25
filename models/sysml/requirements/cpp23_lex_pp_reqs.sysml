package CenturionCpp23LexPpRequirements {
    doc /* Normative ISO/IEC 14882:2024 requirements for lexer and preprocessor modules. */
    private import VanguardNormative::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-CPP23-5-01'> LexicalPhasesAndTokenization {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5";
            normType = "shall";
        }
        doc /* Lexer and Token shall implement translation phases 1-3, UTF-8 identifiers, and literals. */
        subject lex : LexModule;
    }

    requirement def <'REQ-CPP23-15-01'> PreprocessingDirectivesAndMacros {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15";
            normType = "shall";
        }
        doc /* Preprocessor shall evaluate directives, expand macros with hiding sets, and resolve includes. */
        subject lex : LexModule;
    }

    requirement def <'REQ-CPP23-5-02'> Cpp23UnicodeLiteralsAndUdlTokens {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5.3 / 5.13";
            normType = "shall";
        }
        doc /* Lexer and Token shall support Unicode identifiers, UCNs, size suffixes, and extended floats. */
        subject lex : LexModule;
    }

    requirement def <'REQ-CPP23-15-02'> Cpp23PreprocessingDirectivesAndIntrinsics {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* Preprocessor shall evaluate C++23 directives, expose truthful feature macros, and provide compiler builtins. */
        subject lex : LexModule;
    }

    requirement def <'REQ-CPP23-15-03'> PreprocessorSourceMapAndLineDirectiveFidelity {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.5";
            normType = "shall";
        }
        doc /* Preprocessor and SourceManager shall map preprocessed lines to exact origin files and lines. */
        subject lex : LexModule;
    }

    requirement def <'REQ-CPP23-5-03'> LexerEdgeCasesAndPreprocessorHardening {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5 / 15";
            normType = "shall";
        }
        doc /* Lexer and Preprocessor shall handle macro raw strings, C++23 directives, and float suffixes. */
        subject lex : LexModule;
    }
}
