package CenturionCpp23ParseTypeRequirements {
    doc /* Normative requirements for TypeSystem, Parser, AST, and ASTVerifier. */
    private import CenturionNormativeRef::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-CPP23-6.8-01'> CanonicalRecursiveTypeSystem {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.8";
            normType = "shall";
        }
        doc /*
         * Type and TypeSystem shall represent and intern canonical recursive
         * C++23 types, cv-qualifiers, pointers, references, arrays, and functions.
         */
        subject parse : ParseModule;
    }

    requirement def <'REQ-CPP23-7-01'> Cpp23GrammarAndAstConstruction {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /*
         * Parser and AST shall parse C++23 expressions, statements, declarators,
         * classes, templates, lambdas, and fold expressions into typed AST nodes.
         */
        subject parse : ParseModule;
    }

    requirement def <'REQ-ARCH-AST-01'> AstStructuralVerifier {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Parser";
            clause = "1";
            normType = "shall";
        }
        doc /*
         * ASTVerifier shall check structural consistency and required AST node
         * invariants before semantic analysis runs.
         */
        subject parse : ParseModule;
    }
}
