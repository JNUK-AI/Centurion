---- MODULE TemplateDepth ----
EXTENDS Naturals, Sequences, FiniteSets

\* Finite model of C++23 template instantiation and constraint normalization depth/cycle guard.
Templates == 1..4
MaxDepth == 4
MaxNormDepth == 4

\* Edges include acyclic DAG (1 -> 2, 1 -> 3), mutual cycle (2 <-> 3), and self-recursion (4 -> 4).
Deps(t) ==
    CASE t = 1 -> {2, 3}
      [] t = 2 -> {3}
      [] t = 3 -> {2}
      [] t = 4 -> {4}
      [] OTHER -> {}

Range(s) == {s[i] : i \in 1..Len(s)}

VARIABLES stack, depth, normDepth, memo, status

Init ==
    /\ stack = <<1>>
    /\ depth = 1
    /\ normDepth = 0
    /\ memo = {}
    /\ status = "running"

PushDep ==
    /\ status = "running"
    /\ Len(stack) > 0
    /\ LET cur == stack[Len(stack)]
       IN \E t \in Deps(cur) :
            IF t \in memo
            THEN UNCHANGED <<stack, depth, normDepth, memo, status>>
            ELSE IF t \in Range(stack)
                 THEN /\ status' = "error_cycle"
                      /\ UNCHANGED <<stack, depth, normDepth, memo>>
                 ELSE IF depth = MaxDepth
                      THEN /\ status' = "error_depth"
                           /\ UNCHANGED <<stack, depth, normDepth, memo>>
                      ELSE /\ stack' = Append(stack, t)
                           /\ depth' = depth + 1
                           /\ UNCHANGED <<normDepth, memo, status>>

PopComplete ==
    /\ status = "running"
    /\ Len(stack) > 0
    /\ LET top == stack[Len(stack)]
       IN /\ stack' = SubSeq(stack, 1, Len(stack) - 1)
          /\ depth' = depth - 1
          /\ memo' = memo \cup {top}
          /\ status' = IF depth = 1 THEN "done" ELSE "running"
          /\ UNCHANGED <<normDepth>>

EnterNorm ==
    /\ status = "running"
    /\ IF normDepth = MaxNormDepth
       THEN /\ status' = "error_depth"
            /\ UNCHANGED <<stack, depth, normDepth, memo>>
       ELSE /\ normDepth' = normDepth + 1
            /\ UNCHANGED <<stack, depth, memo, status>>

ExitNorm ==
    /\ status = "running"
    /\ normDepth > 0
    /\ normDepth' = normDepth - 1
    /\ UNCHANGED <<stack, depth, memo, status>>

Halt ==
    /\ status /= "running"
    /\ UNCHANGED <<stack, depth, normDepth, memo, status>>

Next == PushDep \/ PopComplete \/ EnterNorm \/ ExitNorm \/ Halt

Spec == Init /\ [][Next]_<<stack, depth, normDepth, memo, status>>

TypeOK ==
    /\ stack \in Seq(Templates)
    /\ depth \in 0..MaxDepth
    /\ normDepth \in 0..MaxNormDepth
    /\ memo \subseteq Templates
    /\ status \in {"running", "done", "error_depth", "error_cycle"}

DepthWithinLimit ==
    /\ depth <= MaxDepth
    /\ Len(stack) = depth

NormDepthWithinLimit ==
    normDepth <= MaxNormDepth

NoCycleOnActiveStack ==
    \A i, j \in 1..Len(stack) : i /= j => stack[i] /= stack[j]

MemoValid ==
    (memo \cap Range(stack)) = {}

HaltedHasValidStatus ==
    status /= "running" => status \in {"done", "error_depth", "error_cycle"}

====
