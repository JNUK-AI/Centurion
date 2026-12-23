package CenturionFrontendArchitecture {
    doc /* Detailed architectural units and actions for lex, parse, and sema modules. */
    private import CenturionCompilerIr::*;

    action def TokenizeTranslationUnit {
        doc /* Scan UTF-8 source text into ISO C++23 preprocessing tokens. */
    }

    part def LexerUnit {
        doc /* Lexer component implementing ISO C++23 Phases 1-3 tokenization, UAX #31 XID_Start/XID_Continue Unicode identifiers, \u/\U/\N{...} UCNs, delimited \o{...}/\x{...} escapes, z/uz size suffixes, extended float suffixes (f16/f32/f64/f128/bf16), UTF prefixes, and UDL tokens. */
        action tokenize : TokenizeTranslationUnit;
    }

    action def ExpandMacrosAndDirectives {
        doc /* Evaluate preprocessor directives and expand macros with hiding sets. */
    }

    part def PreprocessorUnit {
        doc /* Preprocessor component implementing ISO C++23 Phase 4, #elifdef/#elifndef/#warning, #include_next, multi-line function-like macro invocation joining, macro-expanded __has_include and __has_cpp_attribute, __has_builtin and __builtin_coro_* probes, non-throwing #line integer parsing, and truthful core __cpp_* feature-test macros. */
        action expand : ExpandMacrosAndDirectives;
    }

    action def InternCanonicalType {
        doc /* Arena-intern canonical recursive C++23 type graph nodes. */
    }

    part def TypeSystemUnit {
        doc /* Canonical recursive TypeSystem tracking enum underlying storage width and function-pointer aliases. */
        action intern : InternCanonicalType;
    }

    action def ParseTranslationUnit {
        doc /* Parse preprocessed tokens into C++23 AST declarations and expressions. */
    }

    part def ParserUnit {
        doc /* Recursive-descent parser supporting void() functional casts, decltype(expr)::member and decltype(expr)(...), conversion operator templates and operator Type names, chained template-heads, out-of-line nested class definitions, static constinit and thread_local member/template specifiers, post-declarator parameter attributes, static anonymous union declarations, bit_cast, weak/noreturn attributes, alignas expressions and packs, designators, string encodings, __underlying_type(T), extended type-trait builtins, P2360R0 init-statement alias-declarations, if [!] consteval, if constexpr, [[assume(expr)]], switch leading statements, noexcept(expr), UDL invocations, placement new[], friend templates, ::template dependent template-ids, out-of-line static data member definitions, explicit template instantiations (template/extern template), variable template specializations, qualified variable template partial specializations, trailing requires-clause versus compound-body brace disambiguation, decltype(comma) expressions, destructor trailing requires clauses, global-qualified ::operator new/delete, pointer-to-member-function declarators, conditional throw expressions, and Annex B nesting limits. */
        part castKinds : CastKindValues;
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
        doc /* Hierarchical scope graph and name lookup component supporting inherited static, type, and method lookup, cycle-safe gatherFunctionsInScope namespace traversal, chained using-declaration templates, elaborated type specifiers, class-template hidden-friend ADL, scoped init-statement blockUsings_, ISO 13.8.4.2 two-phase name lookup (Phase-1 definition-point visibility filtering and Phase-2 ADL), global-qualified :: scope isolation, and ISO 8.8 goto/switch initialization-bypass diagnostics. */
        part scopeKinds : ScopeKindValues;
        action lookup : ResolveQualifiedAndAdlLookup;
    }

    action def RankOverloadCandidates {
        doc /* Compute implicit conversion sequences and select best viable overload. */
    }

    part def OverloadResolverUnit {
        doc /* Overload resolution, partial-ordering, function default-argument merging, ref-qualified (&/&&) member ranking, overloaded function address selection, rewritten/reversed == and <=> candidates, contextual explicit operator bool(), UDL resolution, immediate-context evaluation for consteval default arguments, and caller-site source-location propagation component. */
        part conversionRanks : ConversionRankValues;
        action resolveOverload : RankOverloadCandidates;
    }

    action def CheckClassHierarchyAndAccess {
        doc /* Validate bases, virtual overrides, access control, and special members. */
    }

    part def ClassModelUnit {
        doc /* Class hierarchy, inheritance, access-control, single-TU ODR enforcement, complete-class context lookup (NSDMIs, default arguments, conditional noexcept and explicit), explicit object member functions (deducing this), defaulted operator<=> to operator== synthesis, inherited constexpr and consteval constructors, out-of-line static data members, friend function templates, constrained special-member triviality, bounded recursive extended type-trait evaluation enforcing at most one user-defined conversion (ISO 12.2.4.2), P0960R3 __is_constructible for aggregates and bounded arrays, and [[nodiscard]]/[[deprecated]]/[[noreturn]] attribute semantics. */
        action checkClass : CheckClassHierarchyAndAccess;
    }

    action def InstantiateTemplatesAndSubsumption {
        doc /* Instantiate templates, apply SFINAE, and check concept subsumption. */
    }

    part def TemplateConceptUnit {
        doc /* Template instantiation, array-reference deduction, parameter decay, long double promotions, self-qualified specialization types, specialization default-argument padding, T[], T[N], const T*, T&&, and R (C::*)() partial specializations, constrained partial specialization subsumption, variable template partial/explicit specializations, default/float/class/auto NTTPs, non-throwing array and null-member-pointer structural class NTTP materialization, explicit instantiation, concept subsumption, cyclic and depth-bounded constraint satisfaction guards (ISO 13.5.3), CWG 2369 non-dependent parameter viability checks before constraint evaluation, constraint satisfaction caching, lambda init-capture pack expansion, dependent member template substitution, alignas(T...) expansion, explicit deduction guides, and alias CTAD. */
        action instantiate : InstantiateTemplatesAndSubsumption;
    }

    action def EvaluateConstantExpression {
        doc /* Interpret constexpr and consteval expressions with APValue state. */
    }

    part def ConstEvalUnit {
        doc /* Constant evaluation VM supporting global static initialization, nested braced-init-lists, converting constructors, NSDMIs, P2647R1 static constexpr local variables, P2242R3 constexpr goto, global pointer rebinding across dynamic_cast and member dispatch, virtual pointer-to-member-function dispatch, multi-dimensional array peeling and decay, uninitialized mutable heap dereference writes, initialized new T[N]{...} arrays, static-duration global reference binding, ISO 7.7/5.14 void* cast rejection, freestanding and hosted std::is_constant_evaluated(), __builtin_is_constant_evaluated, __builtin_addressof, and source-location builtins. */
        part valueKinds : APValueKindValues;
        action evaluate : EvaluateConstantExpression;
    }
}
