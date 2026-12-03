/*
 *----------------------------------------------------------------------------
 *              class blocks: step tables and state machines
 *----------------------------------------------------------------------------
 * Pure.
 */

#include "common/cls_steps.h"

/**
 * clsStepsUndo() - Undo the first steps of a sequence, last first.
 * @steps: the sequence.
 * @done: how many of its steps are done.
 * @context: passed to each undo.
 *
 * A full undo is how a sequence's opposite runs: close undoes open.
 */
void clsStepsUndo(const struct ClsStep *steps, ULONG done, APTR context)
{
    while(done--)
    {
        if(steps[done].cs_Undo)
        {
            steps[done].cs_Undo(context);
        }
    }
}

/**
 * clsStepsRun() - Run a sequence forward; on a failure undo what was done.
 * @steps: the sequence.
 * @count: its steps.
 * @context: passed to each step.
 * @done: set to the steps done: @count on success, the failed step's index
 *        on failure (its own work is the step's to clean up, the steps before
 *        it are undone here).
 *
 * Return: 0, or the failed step's error.
 */
LONG clsStepsRun(const struct ClsStep *steps, ULONG count, APTR context, ULONG *done)
{
    for(ULONG step = 0; step < count; step++)
    {
        LONG error = steps[step].cs_Do(context);

        if(error)
        {
            clsStepsUndo(steps, step, context);
            *done = step;
            return error;
        }
    }
    *done = count;
    return 0;
}

/**
 * clsTransition() - Apply an event to a state machine.
 * @table: the machine's allowed transitions.
 * @count: how many.
 * @state: the machine's state; moved to the next one when the event is
 *         allowed.
 * @event: the event.
 *
 * Return: TRUE when the event is allowed, the caller then doing its work;
 * FALSE when the table has no transition for this state and event: the event
 * is refused and the state stays.
 */
BOOL clsTransition(const struct ClsTransition *table, ULONG count, UBYTE *state, UBYTE event)
{
    for(ULONG i = 0; i < count; i++)
    {
        if((table[i].ctr_State == *state) && (table[i].ctr_Event == event))
        {
            *state = table[i].ctr_Next;
            return TRUE;
        }
    }
    return FALSE;
}
