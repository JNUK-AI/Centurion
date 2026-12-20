---- MODULE CoroutineLifecycle ----
EXTENDS Naturals

States == {
    "Allocated", "InitialSuspend", "Running", "Suspended", "FinalSuspend", "Destroyed"
}

VARIABLES state, destroyedCount, resumedAfterFinal, invalidAccess

Init ==
    /\ state = "Allocated"
    /\ destroyedCount = 0
    /\ resumedAfterFinal = FALSE
    /\ invalidAccess = FALSE

EnterInitialSuspend ==
    /\ state = "Allocated"
    /\ state' = "InitialSuspend"
    /\ UNCHANGED <<destroyedCount, resumedAfterFinal, invalidAccess>>

Resume ==
    /\ state \in {"InitialSuspend", "Suspended"}
    /\ state' = "Running"
    /\ UNCHANGED <<destroyedCount, resumedAfterFinal, invalidAccess>>

Suspend ==
    /\ state = "Running"
    /\ state' = "Suspended"
    /\ UNCHANGED <<destroyedCount, resumedAfterFinal, invalidAccess>>

ReachFinalSuspend ==
    /\ state = "Running"
    /\ state' = "FinalSuspend"
    /\ UNCHANGED <<destroyedCount, resumedAfterFinal, invalidAccess>>

Destroy ==
    /\ state \in {"InitialSuspend", "Suspended", "FinalSuspend"}
    /\ state' = "Destroyed"
    /\ destroyedCount' = destroyedCount + 1
    /\ UNCHANGED <<resumedAfterFinal, invalidAccess>>

Done ==
    /\ state = "Destroyed"
    /\ UNCHANGED <<state, destroyedCount, resumedAfterFinal, invalidAccess>>

Next ==
    \/ EnterInitialSuspend
    \/ Resume
    \/ Suspend
    \/ ReachFinalSuspend
    \/ Destroy
    \/ Done

Spec == Init /\ [][Next]_<<state, destroyedCount, resumedAfterFinal, invalidAccess>>

ValidState == state \in States
NeverDestroyTwice == destroyedCount <= 1
NeverResumeAfterFinalSuspend == ~resumedAfterFinal
NoUseAfterDestroy == ~invalidAccess

====
