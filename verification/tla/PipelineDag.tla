---- MODULE PipelineDag ----
EXTENDS Naturals, Sequences, FiniteSets

Modules == {
    "target", "diag", "lex", "parse", "sema", "hir", "ssa", "x64", "driver"
}

\* Direct dependency relation matching models/sysml/architecture/pipeline.sysml ModuleDagSpec.
Deps(m) ==
    CASE m = "target" -> {}
      [] m = "diag"   -> {}
      [] m = "lex"    -> {"diag"}
      [] m = "parse"  -> {"lex", "diag"}
      [] m = "sema"   -> {"parse", "target", "diag"}
      [] m = "hir"    -> {"parse", "target", "diag"}
      [] m = "ssa"    -> {"hir", "diag"}
      [] m = "x64"    -> {"ssa", "target", "diag"}
      [] m = "driver" -> {"target", "diag", "lex", "parse", "sema", "hir", "ssa", "x64"}
      [] OTHER        -> {}

\* Strict topological stage order from low-level foundation to top-level driver.
StageOrder == <<
    "target", "diag", "lex", "parse", "sema", "hir", "ssa", "x64", "driver"
>>

\* Direct edge predicate: m depends directly on d.
Edge(m, d) == d \in Deps(m)

\* Transitive closure of dependency edges bounded by module cardinality.
RECURSIVE Reach(_, _, _)
Reach(m, targetMod, fuel) ==
    IF fuel = 0 THEN FALSE
    ELSE IF targetMod \in Deps(m) THEN TRUE
         ELSE \E d \in Deps(m): Reach(d, targetMod, fuel - 1)

VARIABLES built

Init ==
    built = {}

BuildNext ==
    \E m \in Modules:
        /\ m \notin built
        /\ Deps(m) \subseteq built
        /\ built' = built \cup {m}

Next ==
    \/ BuildNext
    \/ (built = Modules /\ UNCHANGED built)

Spec == Init /\ [][Next]_built

NoSelfDependency ==
    \A m \in Modules: m \notin Deps(m)

AcyclicTransitiveClosure ==
    \A m \in Modules: ~Reach(m, m, Cardinality(Modules))

ValidTopologicalStageOrder ==
    \A i \in 1..Len(StageOrder):
        \A d \in Deps(StageOrder[i]):
            \E j \in 1..(i - 1): StageOrder[j] = d

BuiltClosedUnderDeps ==
    \A m \in built: Deps(m) \subseteq built

====
