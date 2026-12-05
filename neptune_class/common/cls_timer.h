#ifndef CLS_TIMER_H
#define CLS_TIMER_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: a task's own timer
 *----------------------------------------------------------------------------
 * One timer.device request a task sends again and again: armed, it comes
 * back to the task's port, so every call comes from the task that opened
 * it. clsTimerCame() trusts CheckIO(), not the signal, which WaitIO() may
 * leave set: a stray wake does nothing. It takes the request off the port
 * with WaitIO() before the request is sent again. The open takes all of it
 * or nothing: a task that can't have a timer runs without one and holds no
 * signal for it. Generic: no class type appears here.
 */

#include <exec/types.h>

struct ExecBase;
struct MsgPort;
struct timerequest;

struct ClsTimer
{
    struct MsgPort *ctm_Port;           /* the opening task's reply port; NULL: no timer */
    struct timerequest *ctm_Request;    /* NULL: no timer */
    struct ExecBase *ctm_SysBase;       /* exec, from the open: a read of $4 crosses the Chip bus on Emu68 */
    BOOL ctm_Armed;                     /* the request is with the timer */
    UBYTE ctm_Pad[2];                   /* padding: rounds the size up to a multiple of four bytes */
};

void clsTimerOpen(struct ClsTimer *timer, struct ExecBase *sysBase);
void clsTimerClose(struct ClsTimer *timer);
void clsTimerArm(struct ClsTimer *timer, ULONG seconds, ULONG micros);
BOOL clsTimerCame(struct ClsTimer *timer);
ULONG clsTimerSignal(const struct ClsTimer *timer);

#endif /* CLS_TIMER_H */
