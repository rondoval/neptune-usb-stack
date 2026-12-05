/*
 *----------------------------------------------------------------------------
 *              class blocks: a task's own timer
 *----------------------------------------------------------------------------
 * See cls_timer.h.
 */

#include <exec/execbase.h>
#include <devices/timer.h>

#define EXEC_BASE_NAME SysBase

#include <proto/exec.h>

#include "common/cls_timer.h"

/**
 * clsTimerOpen() - Take a port, a timer request and the timer for the calling
 * task: all three, or none.
 * @timer: the timer, cleared.
 * @sysBase: exec, kept in the timer for every call that follows.
 */
void clsTimerOpen(struct ClsTimer *timer, struct ExecBase *sysBase)
{
    struct ExecBase *SysBase = sysBase;
    struct MsgPort *port = CreateMsgPort();
    struct timerequest *request = port ? CreateIORequest(port, sizeof(*request)) : NULL;

    timer->ctm_SysBase = sysBase;
    timer->ctm_Armed = FALSE;
    if(request && !OpenDevice((STRPTR) TIMERNAME, UNIT_VBLANK, (struct IORequest *) request, 0))
    {
        timer->ctm_Port = port;
        timer->ctm_Request = request;
        return;
    }
    DeleteIORequest((struct IORequest *) request);
    DeleteMsgPort(port);
    timer->ctm_Port = NULL;
    timer->ctm_Request = NULL;
}

/**
 * clsTimerClose() - Give the timer back, taking an armed request back first.
 * @timer: the timer; one without a request (never opened, failed to open,
 *         or closed) holds nothing.
 */
void clsTimerClose(struct ClsTimer *timer)
{
    struct ExecBase *SysBase = timer->ctm_SysBase;

    if(!timer->ctm_Request)
    {
        return;
    }
    if(timer->ctm_Armed)
    {
        AbortIO((struct IORequest *) timer->ctm_Request);
        WaitIO((struct IORequest *) timer->ctm_Request);
    }
    CloseDevice((struct IORequest *) timer->ctm_Request);
    DeleteIORequest((struct IORequest *) timer->ctm_Request);
    DeleteMsgPort(timer->ctm_Port);
    timer->ctm_Port = NULL;
    timer->ctm_Request = NULL;
    timer->ctm_Armed = FALSE;
}

/**
 * clsTimerArm() - Send the request, unless it is out already or there is
 * none.
 * @timer: the timer.
 * @seconds: when it comes back.
 * @micros: and the microseconds, below one million (timer.device's rule).
 */
void clsTimerArm(struct ClsTimer *timer, ULONG seconds, ULONG micros)
{
    struct ExecBase *SysBase = timer->ctm_SysBase;

    if(timer->ctm_Request && !timer->ctm_Armed)
    {
        timer->ctm_Request->tr_node.io_Command = TR_ADDREQUEST;
        timer->ctm_Request->tr_time.tv_secs = seconds;
        timer->ctm_Request->tr_time.tv_micro = micros;
        SendIO((struct IORequest *) timer->ctm_Request);
        timer->ctm_Armed = TRUE;
    }
}

/**
 * clsTimerCame() - Take the request back if CheckIO() says it came, whatever
 * the signal said: off the port, so the next arm starts clean.
 * @timer: the timer.
 *
 * Return: TRUE if it came back.
 */
BOOL clsTimerCame(struct ClsTimer *timer)
{
    struct ExecBase *SysBase = timer->ctm_SysBase;

    if(!timer->ctm_Armed || !CheckIO((struct IORequest *) timer->ctm_Request))
    {
        return FALSE;
    }
    WaitIO((struct IORequest *) timer->ctm_Request);
    timer->ctm_Armed = FALSE;
    return TRUE;
}

/**
 * clsTimerSignal() - Give the signal the timer comes back on.
 * @timer: the timer.
 *
 * Return: the mask, 0 without a timer.
 */
ULONG clsTimerSignal(const struct ClsTimer *timer)
{
    return timer->ctm_Request ? 1UL << timer->ctm_Port->mp_SigBit : 0;
}
