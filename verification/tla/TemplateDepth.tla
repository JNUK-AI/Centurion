---- MODULE TemplateDepth ----
EXTENDS Naturals, Sequences, FiniteSets

\* Finite model of C++23 template instantiation and constraint normalization depth/cycle guard.
Templates == 1..4
MaxDepth == 4

\* Edges include acyclic DAG (1 -> 2, 1 -> 3), mutual cycle (2 <-> 3), and self-recursion (4 -> 4).
Deps(t) ==
    CASE t = 1 -> {2, 3}
      [] t = 2 -> {3}
      [] t = 3 -> {2}
      [] t = 4 -> {4}
      [] OTHER -> {}

Range(s) == {s[i] : i \in 1..Len(s)}

VARIABLES stack, depth, memo, status

Init ==
    /\ stack = <<1>>
    /\ depth = 1
    /\ memo = {}
    /\ status = "running"

PushDep ==
    /\ status = "running"
    /\ Len(stack) > 0
    /\ LET cur == stack[Len(stack)]
       IN \E t \in Deps(cur) :
            IF t \in memo
            THEN UNCHANGED <<stack, depth, memo, status>>
            ELSE IF t \in Range(stack)
                 THEN /\ status' = "error_cycle"
                      /\ UNCHANGED <<stack, depth, memo>>
                 ELSE IF depth = MaxDepth
                      THEN /\ status' = "error_depth"
                           /\ UNCHANGED <<stack, depth, memo>>
                      ELSE /\ stack' = Append(stack, t)
                           /\ depth' = depth + 1
                           /\ UNCHANGED <<memo, status>>

PopComplete ==
    /\ status = "running"
    /\ Len(stack) > 0
    /\ LET top == stack[Len(stack)]
       IN /\ stack' = SubSeq(stack, 1, Len(stack) - 1)
          /\ depth' = depth - 1
          /\ memo' = memo \cup {top}
          /\ status' = IF depth = 1 THEN "done" ELSE "running"

Halt ==
    /\ status /= "running"
    /\ UNCHANGED <<stack, depth, memo, status>>

Next == PushDep \/ PopComplete \/ Halt

Spec == Init /\ [][Next]_<<stack, depth, memo, status>>

TypeOK ==
    /\ stack \in Seq(Templates)
    /\ depth \in 0..MaxDepth
    /\ memo \subseteq Templates
    /\ status \in {"running", "done", "error_depth", "error_cycle"}

DepthWithinLimit ==
    /\ depth <= MaxDepth
    /\ Len(stack) = depth

NoCycleOnActiveStack ==
    \A i, j \in 1..Len(stack) : i /= j => stack[i] /= stack[j]

MemoValid ==
    memo \subseteq Templates

HaltedHasValidStatus ==
    status /= "running" => status \in {"done", "error_depth", "error_cycle"}

====
