#ifndef CLS_STEPS_H
#define CLS_STEPS_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: step tables and state machines
 *----------------------------------------------------------------------------
 * Sequences as const step tables with an undo per step (design §17.2,
 * pattern 8): a sequence runs forward, and on a failure the steps done are
 * undone backward, so teardown is designed with setup (arch rule 8). And
 * explicit state machines (pattern 6): one transition function over a const
 * table. Generic: no class type appears here.
 */

#include <exec/types.h>

typedef LONG (*ClsStepDo)(APTR context);     /* 0, or an error */
typedef void (*ClsStepUndo)(APTR context);   /* NULL: nothing to undo */

struct ClsStep
{
    const char *cs_Name;    /* the step's name in the log when it fails */
    ClsStepDo cs_Do;        /* the step's work, run forward */
    ClsStepUndo cs_Undo;    /* takes it back, last step first; NULL: nothing to undo */
};

/* One allowed transition: in a state, an event leads to the next state; the
   machine's owner does the work when clsTransition() allows it */
struct ClsTransition
{
    UBYTE ctr_State;        /* the state it applies in */
    UBYTE ctr_Event;        /* the event that triggers it */
    UBYTE ctr_Next;         /* the state the machine moves to */
};

LONG clsStepsRun(const struct ClsStep *steps, ULONG count, APTR context, ULONG *done);
void clsStepsUndo(const struct ClsStep *steps, ULONG done, APTR context);
BOOL clsTransition(const struct ClsTransition *table, ULONG count, UBYTE *state, UBYTE event);

#endif /* CLS_STEPS_H */
