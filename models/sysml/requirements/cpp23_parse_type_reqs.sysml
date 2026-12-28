package CenturionCpp23ParseTypeRequirements {
    doc /* Normative requirements for TypeSystem, Parser, AST, and ASTVerifier. */
    private import VanguardNormative::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-CPP23-6.8-01'> CanonicalRecursiveTypeSystem {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.8";
            normType = "shall";
        }
        doc /* Type and TypeSystem shall intern canonical recursive C++23 types and qualifiers. */
        subject parse : ParseModule;
    }

    requirement def <'REQ-CPP23-7-01'> Cpp23GrammarAndAstConstruction {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser and AST shall parse C++23 grammar constructs into typed AST nodes. */
        subject parse : ParseModule;
    }

    requirement def <'REQ-ARCH-AST-01'> AstStructuralVerifier {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Parser";
            clause = "1";
            normType = "shall";
        }
        doc /* ASTVerifier shall check structural consistency and node invariants before semantic analysis. */
        subject parse : ParseModule;
    }

    requirement def <'REQ-CPP23-7-02'> Cpp23FullExpressionAndDeclarationGrammar {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser shall parse noexcept, explicit, UDL operators, placement new, and template attributes. */
        subject parse : ParseModule;
    }

    requirement def <'REQ-CPP23-8-01'> Cpp23StatementsAndLifetimeExtension {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "8";
            normType = "shall";
        }
        doc /* Parser and Sema shall support consteval branches, init-statements, range-for extensions, and assume. */
        subject parse : ParseModule;
    }

    requirement def <'REQ-CPP23-9-01'> Cpp23DeclaratorsCtadStructuredBindingsAndAttributes {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* Sema shall implement constinit, thread_local, CTAD, structured bindings, and standard attributes. */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-7-03'> ParserErrorRecoveryAndModernInitialisation {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7";
            normType = "shall";
        }
        doc /* Parser shall build error recovery nodes and parse modern initialisation syntax. */
        subject parse : ParseModule;
    }

    requirement def <'REQ-CPP23-9-03'> Cpp23DeclaratorsAttributesAndGranularDiagnostics {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* Parser and DiagnosticsEngine shall parse complex declarators and emit granular STE100 diagnostics. */
        subject parse : ParseModule;
    }

    requirement def <'REQ-CPP23-9.4-01'> DirectBraceArrayBoundsAndArrowConstness {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.6.1.5 / 9.4.5";
            normType = "shall";
        }
        doc /* ParseModule and SemaModule shall deduce direct-brace array bounds and preserve pointer-member pointee mutability. */
        subject parse : ParseModule;
    }

    requirement def <'REQ-CPP23-9.12-01'> NoStackProtectorFunctionAttributeParsing {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.12";
            normType = "shall";
        }
        doc /* ParseModule shall record GNU and standard no_stack_protector function attributes on parsed AST declarations. */
        subject parse : ParseModule;
    }

    requirement def <'REQ-CPP23-7.5-01'> BuiltinBitCastPrimaryPostfixParsing {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.5";
            normType = "shall";
        }
        doc /* ParseModule shall parse __builtin_bit_cast as a primary expression so postfix calls and member accesses bind directly. */
        subject parse : ParseModule;
    }

    requirement def <'REQ-CPP23-9.7-01'> UnnamedFixedTypeEnumParsing {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.7.1";
            normType = "shall";
        }
        doc /* ParseModule shall parse unnamed unscoped enumerations carrying an explicit fixed underlying type specifier. */
        subject parse : ParseModule;
    }

    requirement def <'REQ-ARCH-VIS-01'> GnuVisibilityPragmaAndAttributeTracking {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Parse";
            clause = "Visibility";
            normType = "shall";
        }
        doc /* ParseModule shall track GNU visibility pragma push and pop directives onto parsed declaration descriptors. */
        subject parse : ParseModule;
    }
}
