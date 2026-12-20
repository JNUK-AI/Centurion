---- MODULE SsaDominance ----
EXTENDS Naturals, FiniteSets

\* 5-block CFG: 0=entry, 1=condThen, 2=loopBody, 3=unwindLandingPad, 4=exit.
Blocks == 0..4

Preds(b) ==
    CASE b = 0 -> {}
      [] b = 1 -> {0}
      [] b = 2 -> {1, 2}
      [] b = 3 -> {1}
      [] b = 4 -> {2, 3}
      [] OTHER -> {}

VARIABLES dom, converged

Init ==
    /\ dom = [b \in Blocks |-> IF b = 0 THEN {0} ELSE Blocks]
    /\ converged = FALSE

Step ==
    /\ ~converged
    /\ LET nextDom == [b \in Blocks |->
            IF b = 0 THEN {0}
            ELSE {b} \cup {d \in Blocks : \A p \in Preds(b) : d \in dom[p]}]
       IN IF nextDom = dom
          THEN /\ converged' = TRUE
               /\ UNCHANGED dom
          ELSE /\ dom' = nextDom
               /\ UNCHANGED converged

Done ==
    /\ converged
    /\ UNCHANGED <<dom, converged>>

Next == Step \/ Done

Spec == Init /\ [][Next]_<<dom, converged>>

EntryAlwaysDominatesSelf == 0 \in dom[0]
ReachableSubsetOfBlocks == \A b \in Blocks : dom[b] \subseteq Blocks
ReflexiveDominance == \A b \in Blocks : b \in dom[b]
EntryDominatesAllWhenConverged == converged => (\A b \in Blocks : 0 \in dom[b])
ValidSsaUseDominatedByDef ==
    converged => (0 \in dom[4] /\ 1 \in dom[2] /\ 1 \in dom[3])

====
