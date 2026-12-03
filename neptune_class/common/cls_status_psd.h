#ifndef CLS_STATUS_PSD_H
#define CLS_STATUS_PSD_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: the status listener on neptune.library
 *----------------------------------------------------------------------------
 * The device port's status operations on the Amiga (design §12.4): one
 * interrupt IN transfer in flight on a status endpoint, sent again after
 * each completion and after errors, stopped only when aborted. Its replies
 * come to a port of their own, whose signal the binding task waits on.
 * Generic: no class type appears here.
 */

#include "common/cls_status.h"

struct ExecBase;
struct Library;
struct MsgPort;

#define CLS_STATUS_NONE    (-2)     /* clsStatusPsdTake(): no reply waiting */
#define CLS_STATUS_FAILED  (-1)     /* clsStatusPsdTake(): the transfer failed */

/* The listener's state: the library, the device and the pipe it listens on */
struct ClsStatusPsd
{
    struct ExecBase *csp_SysBase;   /* exec, cached: a read of $4 crosses the Chip bus on Emu68 */
    struct Library *csp_Base;       /* neptune.library, opened by the task */
    APTR csp_Device;                /* struct PsdDevice */
    APTR csp_Interface;             /* the interface whose endpoint it is */
    struct MsgPort *csp_Port;       /* the replies' port, the task's */
    APTR csp_Pipe;                  /* while it listens */
    ULONG csp_Length;               /* a transfer's length: the endpoint's packet, at most CLS_STATUS_ROOM */
    ULONG csp_Errors;               /* transfers that failed */
    UBYTE csp_Buffer[CLS_STATUS_ROOM];  /* the transfer in flight receives here */
};

extern const struct ClsStatusOps ClsStatusPsdOps;

LONG clsStatusPsdTake(struct ClsStatusPsd *listener, UBYTE *message, ULONG room);

#endif /* CLS_STATUS_PSD_H */
