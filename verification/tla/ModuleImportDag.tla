---- MODULE ModuleImportDag ----
EXTENDS Naturals, FiniteSets

Modules == {"base", "util", "app"}

\* Direct module imports and export-imports.
DirectImports(m) ==
    CASE m = "base" -> {}
      [] m = "util" -> {"base"}
      [] m = "app"  -> {"util"}
      [] OTHER      -> {}

ExportImports(m) ==
    CASE m = "base" -> {}
      [] m = "util" -> {"base"}
      [] m = "app"  -> {}
      [] OTHER      -> {}

ExportedSyms(m) ==
    CASE m = "base" -> {"base_pub"}
      [] m = "util" -> {"util_pub"}
      [] m = "app"  -> {"app_pub"}
      [] OTHER      -> {}

PrivateSyms(m) ==
    CASE m = "base" -> {"base_priv"}
      [] m = "util" -> {"util_priv"}
      [] m = "app"  -> {"app_priv"}
      [] OTHER      -> {}

RECURSIVE Reach(_, _, _)
Reach(m, targetMod, fuel) ==
    IF fuel = 0 THEN FALSE
    ELSE IF targetMod \in DirectImports(m) THEN TRUE
         ELSE \E d \in DirectImports(m): Reach(d, targetMod, fuel - 1)

RECURSIVE VisibleExported(_, _)
VisibleExported(m, fuel) ==
    IF fuel = 0 THEN ExportedSyms(m)
    ELSE ExportedSyms(m) \cup UNION {VisibleExported(d, fuel - 1) : d \in ExportImports(m)}

VisibleTo(m) ==
    ExportedSyms(m) \cup PrivateSyms(m)
    \cup UNION {VisibleExported(d, Cardinality(Modules)) : d \in DirectImports(m)}

VARIABLES compiled

Init == compiled = {}

CompileNext ==
    \E m \in Modules:
        /\ m \notin compiled
        /\ DirectImports(m) \subseteq compiled
        /\ compiled' = compiled \cup {m}

Next ==
    \/ CompileNext
    \/ (compiled = Modules /\ UNCHANGED compiled)

Spec == Init /\ [][Next]_compiled

NoSelfImport ==
    \A m \in Modules: m \notin DirectImports(m)

AcyclicModuleImports ==
    \A m \in Modules: ~Reach(m, m, Cardinality(Modules))

PrivateSymbolsHiddenExternally ==
    \A m \in Modules:
        \A other \in Modules \ {m}:
            PrivateSyms(other) \cap VisibleTo(m) = {}

TransitiveExportVisibility ==
    "base_pub" \in VisibleTo("app")

CompiledClosedUnderImports ==
    \A m \in compiled: DirectImports(m) \subseteq compiled

====
