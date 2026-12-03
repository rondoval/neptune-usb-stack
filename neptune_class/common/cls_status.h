#ifndef CLS_STATUS_H
#define CLS_STATUS_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: the status port
 *----------------------------------------------------------------------------
 * The device port's share for a status endpoint (design §12.4): start
 * listening on it, stop. The Amiga listener is common/cls_status_psd.
 * Generic: no class type appears here.
 */

#include <exec/types.h>

#define CLS_STATUS_ROOM    64       /* the most one status transfer brings */

/* The listener's operations, the device port's share for it */
struct ClsStatusOps
{
    LONG (*cso_Start)(APTR context, UBYTE endpoint);   /* the endpoint address; 0 or an error */
    void (*cso_Stop)(APTR context);                    /* aborts and collects the transfer in flight, frees the pipe */
};

#endif /* CLS_STATUS_H */
