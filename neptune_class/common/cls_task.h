#ifndef CLS_TASK_H
#define CLS_TASK_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: a binding task's lifecycle and loop
 *----------------------------------------------------------------------------
 * Start with a ready handshake, stop by CTRL-C and a wait for the task to
 * be gone (design §10.2). The waiting side allocates a signal of its own
 * for each wait: SIGF_SINGLE belongs to Exec's semaphores. The task's loop
 * is a small Reactor: a const table of signal and handler, and one call
 * after each pass, for what follows from anything served. Exec is kept in
 * the record. Generic: no class type appears here.
 */

#include <exec/types.h>

struct ExecBase;
struct Task;
struct Library;

/* A task as its starter and stopper see it */
struct ClsTask
{
    struct Task *ct_Task;          /* the task while it runs, NULL once gone; others signal it by clsTaskSignal() */
    struct Task *ct_Waiter;        /* who waits for it to be ready or gone */
    ULONG ct_WaitMask;             /* the waiter's signal */
    struct ExecBase *ct_SysBase;   /* exec, from the start: a read of $4 crosses the Chip bus on Emu68 */
    BOOL ct_Ready;                 /* it set itself up */
    UBYTE ct_Pad[2];               /* padding: rounds the size up to a multiple of four bytes */
};

/* One row of a task's loop: the signal it serves and its handler. A row
   whose signal is fixed gives it in crr_Mask, with no crr_Signal; a row with
   no handler ends the loop when its signal comes */
struct ClsReactorRow
{
    ULONG (*crr_Signal)(APTR context);   /* gives the signal mask the row waits on; NULL: crr_Mask is it */
    BOOL (*crr_Handler)(APTR context);   /* serves it; FALSE ends the loop; NULL: the signal ends it */
    ULONG crr_Mask;                      /* the mask, when crr_Signal is NULL */
};

BOOL clsTaskStart(struct ClsTask *task, struct ExecBase *sysBase, struct Library *ps, STRPTR name, APTR entry,
                  APTR userdata);
void clsTaskReady(struct ClsTask *task);
void clsTaskStop(struct ClsTask *task, struct Library *ps);
void clsTaskGone(struct ClsTask *task);
void clsTaskSignal(struct ClsTask *task, ULONG signals);
void clsTaskPriorityFloor(struct ClsTask *task, LONG floor);
void clsTaskLoop(struct ClsTask *task, const struct ClsReactorRow *rows, ULONG count, void (*after)(APTR context),
                 APTR context);

#endif /* CLS_TASK_H */
