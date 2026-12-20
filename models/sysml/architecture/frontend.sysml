package CenturionFrontendArchitecture {
    doc /* Detailed architectural units and actions for lex, parse, and sema modules. */
    private import CenturionCompilerIr::*;

    action def TokenizeTranslationUnit {
        doc /* Scan UTF-8 source text into ISO C++23 preprocessing tokens. */
    }

    part def LexerUnit {
        doc /* Lexer component implementing ISO C++23 Phases 1-3 tokenization. */
        action tokenize : TokenizeTranslationUnit;
    }

    action def ExpandMacrosAndDirectives {
        doc /* Evaluate preprocessor directives and expand macros with hiding sets. */
    }

    part def PreprocessorUnit {
        doc /* Preprocessor component implementing ISO C++23 Phase 4. */
        action expand : ExpandMacrosAndDirectives;
    }

    action def InternCanonicalType {
        doc /* Arena-intern canonical recursive C++23 type graph nodes. */
    }

    part def TypeSystemUnit {
        doc /* Canonical recursive TypeSystem and QualType manager. */
        action intern : InternCanonicalType;
    }

    action def ParseTranslationUnit {
        doc /* Parse preprocessed tokens into C++23 AST declarations and expressions. */
    }

    part def ParserUnit {
        doc /* Recursive-descent parser and AST construction component. */
        action parse : ParseTranslationUnit;
    }

    action def VerifyAstInvariants {
        doc /* Check AST structural consistency before semantic analysis. */
    }

    part def AstVerifierUnit {
        doc /* Mandatory structural verifier at the parse-to-sema boundary. */
        action verifyAst : VerifyAstInvariants;
    }

    action def ResolveQualifiedAndAdlLookup {
        doc /* Resolve qualified, unqualified, and argument-dependent names. */
    }

    part def ScopeGraphUnit {
        doc /* Hierarchical scope graph and name lookup component. */
        part scopeKinds : ScopeKindValues;
        action lookup : ResolveQualifiedAndAdlLookup;
    }

    action def RankOverloadCandidates {
        doc /* Compute implicit conversion sequences and select best viable overload. */
    }

    part def OverloadResolverUnit {
        doc /* Overload resolution and partial-ordering component. */
        part conversionRanks : ConversionRankValues;
        action resolveOverload : RankOverloadCandidates;
    }

    action def CheckClassHierarchyAndAccess {
        doc /* Validate bases, virtual overrides, access control, and special members. */
    }

    part def ClassModelUnit {
        doc /* Class hierarchy, inheritance, and access-control semantic unit. */
        action checkClass : CheckClassHierarchyAndAccess;
    }

    action def InstantiateTemplatesAndSubsumption {
        doc /* Instantiate templates, apply SFINAE, and check concept subsumption. */
    }

    part def TemplateConceptUnit {
        doc /* Template instantiation, deduction, and C++20/23 concept engine. */
        action instantiate : InstantiateTemplatesAndSubsumption;
    }

    action def EvaluateConstantExpression {
        doc /* Interpret constexpr and consteval expressions with APValue state. */
    }

    part def ConstEvalUnit {
        doc /* Compile-time constant evaluation virtual machine. */
        part valueKinds : APValueKindValues;
        action evaluate : EvaluateConstantExpression;
    }
}
