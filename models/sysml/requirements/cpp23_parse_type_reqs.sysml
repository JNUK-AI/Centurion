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

    requirement def <'REQ-CPP23-7-02'> Cpp23FullExpressionAndDeclarationGrammar {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /*
         * Parser shall parse noexcept(expr), explicit(bool-expr), UDL operator
         * declarations, placement new, new T[n](), friend templates, ::template
         * dependent template-ids, attributes on templates, lambdas, and statements,
         * multidimensional operator[], auto(x) and auto{x}, and pack expansions
         * in all ISO C++23 grammar contexts.
         */
        subject parse : ParseModule;
    }

    requirement def <'REQ-CPP23-8-01'> Cpp23StatementsAndLifetimeExtension {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "8";
            normType = "shall";
        }
        doc /*
         * Parser and Sema shall support if consteval and if !consteval, init-statements
         * with alias-declarations, range-based for temporary lifetime extension (P2718),
         * constexpr if branch discarding in templates, goto and switch initialization
         * bypass diagnostics, and [[assume(expr)]].
         */
        subject parse : ParseModule;
    }

    requirement def <'REQ-CPP23-9-01'> Cpp23DeclaratorsCtadStructuredBindingsAndAttributes {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /*
         * Sema shall implement constinit, thread_local, inline variables, class
         * template argument deduction (including aggregate and alias CTAD),
         * structured bindings (arrays, tuple-like, data members, static, thread_local,
         * and lambda capture), using enum, extern "C" linkage, explicit(bool-expr),
         * and standard [[...]] attribute semantics.
         */
        subject sema : SemaModule;
    }

    requirement def <'REQ-CPP23-7-03'> ParserErrorRecoveryAndModernInitialization {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7";
            normType = "shall";
        }
        doc /*
         * Parser shall construct ErrorExpr and ErrorStmt recovery nodes at
         * synchronization boundaries and parse nested braced-init-lists,
         * designated initializers, and C++23 auto(x) and auto{x} expressions.
         */
        subject parse : ParseModule;
    }

    requirement def <'REQ-CPP23-9-03'> Cpp23DeclaratorsAttributesAndGranularDiagnostics {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /*
         * Parser and DiagnosticsEngine shall parse constant enumerator expressions,
         * parenthesized requires clauses, complex declarators, and GNU C sysroot
         * extensions while emitting refined ASD-STE100 DiagnosticId codes.
         */
        subject parse : ParseModule;
    }
}
