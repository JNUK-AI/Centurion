---- MODULE MacroHidingSet ----
EXTENDS Naturals, Sequences, FiniteSets

\* Finite model of ISO/IEC 14882:2024 §15.6.1 macro expansion with hiding set (blue-paint rule).
Macros == {"A", "B", "C", "D"}
MaxDepth == 4

\* Macro bodies: A is self-recursive, B<->C are mutually recursive, D invokes B and A.
Body(m) ==
    CASE m = "A" -> {"A"}
      [] m = "B" -> {"C"}
      [] m = "C" -> {"B"}
      [] m = "D" -> {"B", "A"}
      [] OTHER -> {}

VARIABLES stack, active, work, depth, done

Init ==
    /\ stack = <<>>
    /\ active = {}
    /\ work = {"D"}
    /\ depth = 0
    /\ done = FALSE

ExpandMacro ==
    /\ ~done
    /\ depth < MaxDepth
    /\ \E m \in work :
        /\ m \notin active
        /\ stack' = Append(stack, m)
        /\ active' = active \cup {m}
        /\ work' = (work \ {m}) \cup (Body(m) \ (active \cup {m}))
        /\ depth' = depth + 1
        /\ done' = FALSE

SkipHiddenMacro ==
    /\ ~done
    /\ \E m \in work :
        /\ m \in active
        /\ work' = work \ {m}
        /\ UNCHANGED <<stack, active, depth, done>>

PopMacro ==
    /\ ~done
    /\ depth > 0
    /\ LET top == stack[Len(stack)]
       IN /\ stack' = SubSeq(stack, 1, Len(stack) - 1)
          /\ active' = active \ {top}
          /\ depth' = depth - 1
          /\ UNCHANGED <<work, done>>

Finish ==
    /\ ~done
    /\ work = {}
    /\ stack = <<>>
    /\ active = {}
    /\ depth = 0
    /\ done' = TRUE
    /\ UNCHANGED <<stack, active, work, depth>>

Done ==
    /\ done
    /\ UNCHANGED <<stack, active, work, depth, done>>

Next == ExpandMacro \/ SkipHiddenMacro \/ PopMacro \/ Finish \/ Done

Spec == Init /\ [][Next]_<<stack, active, work, depth, done>>

TypeOK ==
    /\ stack \in Seq(Macros)
    /\ active \subseteq Macros
    /\ work \subseteq Macros
    /\ depth \in 0..MaxDepth
    /\ done \in BOOLEAN

DepthBounded ==
    /\ depth <= MaxDepth
    /\ Len(stack) = depth

ActiveMatchesStack ==
    active = {stack[i] : i \in 1..Len(stack)}

StackNoDuplicates ==
    \A i, j \in 1..Len(stack) : i /= j => stack[i] /= stack[j]

CleanTermination ==
    done => (stack = <<>> /\ active = {} /\ depth = 0)

====
