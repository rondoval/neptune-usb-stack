/*
 *----------------------------------------------------------------------------
 *              class blocks: a binding task's lifecycle and loop
 *----------------------------------------------------------------------------
 * Amiga. The task ends under Forbid(): its last act tells the waiter it is
 * gone, and the Forbid() lasts until Exec has removed it, so the waiter may
 * free the task's memory as soon as it wakes. Exec comes from the record:
 * a read of $4 crosses the Chip bus on Emu68.
 */

#include <exec/execbase.h>
#include <exec/tasks.h>
#include <dos/dos.h>
#include <libraries/neptune.h>

#define EXEC_BASE_NAME SysBase

#include <proto/exec.h>
#include <proto/neptune.h>

#include "common/cls_task.h"

#define CLS_TASK_POLL 10       /* ms between looks when no signal is free */

/**
 * clsTaskArm() - Make the calling task the waiter, with a signal of its own.
 * @task: the task waited for.
 *
 * Return: the signal bit, or -1 when none is free.
 */
static BYTE clsTaskArm(struct ClsTask *task)
{
    struct ExecBase *SysBase = task->ct_SysBase;
    BYTE bit = AllocSignal(-1);

    Forbid();
    task->ct_WaitMask = (bit >= 0) ? (1UL << bit) : 0;
    task->ct_Waiter = (bit >= 0) ? FindTask(NULL) : NULL;
    Permit();
    return bit;
}

/**
 * clsTaskDisarm() - Stop being the waiter and free the signal.
 * @task: the task waited for.
 * @bit: the signal bit clsTaskArm() gave, or -1.
 */
static void clsTaskDisarm(struct ClsTask *task, BYTE bit)
{
    struct ExecBase *SysBase = task->ct_SysBase;

    Forbid();
    task->ct_Waiter = NULL;
    task->ct_WaitMask = 0;
    Permit();
    if(bit >= 0)
    {
        FreeSignal(bit);
    }
}

/**
 * clsTaskStart() - Start a task and wait until it is ready or gone, lending
 * it the caller's Neptune locks meanwhile.
 * @task: the task's record, cleared; the task gets it through @userdata.
 * @sysBase: exec, kept in the record for every call that follows.
 * @ps: neptune.library.
 * @name: the task's name.
 * @entry: its code.
 * @userdata: its tc_UserData.
 *
 * Return: TRUE if the task said it is ready; FALSE if it could not start,
 * or set itself up and failed, in which case it is gone.
 */
BOOL clsTaskStart(struct ClsTask *task, struct ExecBase *sysBase, struct Library *ps, STRPTR name, APTR entry,
                  APTR userdata)
{
    task->ct_SysBase = sysBase;
    task->ct_Ready = FALSE;

    BYTE bit = clsTaskArm(task);

    if(bit < 0)
    {
        return FALSE;
    }
    struct Task *started = psdSpawnSubTask(name, entry, userdata);

    if(started)
    {
        psdBorrowLocksWait(started, task->ct_WaitMask);
    }
    clsTaskDisarm(task, bit);
    return task->ct_Ready;
}

/**
 * clsTaskReady() - Tell the starter that the task is set up; called by the
 * task.
 * @task: its record.
 */
void clsTaskReady(struct ClsTask *task)
{
    struct ExecBase *SysBase = task->ct_SysBase;

    Forbid();
    task->ct_Task = FindTask(NULL);
    task->ct_Ready = TRUE;
    if(task->ct_Waiter)
    {
        Signal(task->ct_Waiter, task->ct_WaitMask);
    }
    Permit();
}

/**
 * clsTaskStop() - Send a running task CTRL-C and wait until it is gone,
 * lending it the caller's Neptune locks meanwhile: a release holds the
 * device's, and the task may need it to finish what it is at.
 * @task: its record.
 * @ps: neptune.library.
 */
void clsTaskStop(struct ClsTask *task, struct Library *ps)
{
    struct ExecBase *SysBase = task->ct_SysBase;
    BYTE bit = clsTaskArm(task);

    clsTaskSignal(task, SIGBREAKF_CTRL_C);
    while(task->ct_Task)
    {
        if(bit >= 0)
        {
            psdBorrowLocksWait(task->ct_Task, task->ct_WaitMask);
        }
        else
        {
            psdDelayMS(CLS_TASK_POLL);
        }
    }
    clsTaskDisarm(task, bit);
}

/**
 * clsTaskGone() - Tell the waiter the task is gone; the task's last act.
 * @task: its record.
 *
 * Returns under Forbid(), which lasts until the task has ended.
 */
void clsTaskGone(struct ClsTask *task)
{
    struct ExecBase *SysBase = task->ct_SysBase;

    Forbid();
    task->ct_Task = NULL;
    if(task->ct_Waiter)
    {
        Signal(task->ct_Waiter, task->ct_WaitMask);
    }
}

/**
 * clsTaskSignal() - Signal a running task; nothing once it is gone.
 * @task: its record.
 * @signals: the signals.
 *
 * Under Forbid(): the task clears ct_Task as its last act under Forbid() too,
 * so a task found here lives until it has the signals. A read outside could
 * signal a task Exec has already freed.
 */
void clsTaskSignal(struct ClsTask *task, ULONG signals)
{
    struct ExecBase *SysBase = task->ct_SysBase;

    Forbid();
    if(task->ct_Task)
    {
        Signal(task->ct_Task, signals);
    }
    Permit();
}

/**
 * clsTaskPriorityFloor() - Raise the calling task to a priority, unless it
 * runs higher already; called by the task.
 * @task: its record.
 * @floor: the lowest priority it may have.
 */
void clsTaskPriorityFloor(struct ClsTask *task, LONG floor)
{
    struct ExecBase *SysBase = task->ct_SysBase;
    struct Task *self = FindTask(NULL);

    if(self->tc_Node.ln_Pri < floor)
    {
        SetTaskPri(self, floor);
    }
}

/**
 * clsTaskLoop() - Run a task's loop: wait for any row's signal, serve the
 * rows whose signal came, until a handler says to end.
 * @task: its record; called by the task.
 * @rows: the table; a row that can end the loop goes last, since the rows
 *        after it are not served in that pass and Wait() has taken their
 *        signals. Their signals are taken once, as the loop starts: they
 *        don't change while it runs. A row without a handler ends the loop.
 * @count: its rows, at least one.
 * @after: called after each pass that served its rows and goes on, with
 *         the context; NULL for none.
 * @context: passed to each row.
 */
void clsTaskLoop(struct ClsTask *task, const struct ClsReactorRow *rows, ULONG count, void (*after)(APTR context),
                 APTR context)
{
    struct ExecBase *SysBase = task->ct_SysBase;
    ULONG masks[count];
    ULONG mask = 0;

    for(ULONG i = 0; i < count; i++)
    {
        masks[i] = rows[i].crr_Signal ? rows[i].crr_Signal(context) : rows[i].crr_Mask;
        mask |= masks[i];
    }
    for(;;)
    {
        ULONG signals = Wait(mask);

        for(ULONG i = 0; i < count; i++)
        {
            if(!(signals & masks[i]))
            {
                continue;
            }
            if(!rows[i].crr_Handler || !rows[i].crr_Handler(context))
            {
                return;
            }
        }
        if(after)
        {
            after(context);
        }
    }
}
