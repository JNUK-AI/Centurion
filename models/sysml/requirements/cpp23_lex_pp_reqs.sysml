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
}
