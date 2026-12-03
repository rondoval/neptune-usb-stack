/*
 *----------------------------------------------------------------------------
 *              class blocks: the status listener on neptune.library
 *----------------------------------------------------------------------------
 * Amiga, on the binding task. The interrupt pipe has no NAK timeout: the
 * device answers when something changed. After a failed transfer the next
 * waits a moment, so a device gone doesn't keep the task busy until the
 * release comes.
 */

#include <exec/ports.h>
#include <devices/usb.h>
#include <devices/usbhcd_common.h>
#include <libraries/neptune.h>
#include <utility/tagitem.h>

#define EXEC_BASE_NAME SysBase

#include <proto/exec.h>
#include <proto/neptune.h>

#include "common/cls_status_psd.h"

#define CLS_STATUS_BACKOFF   10       /* ms after a failed transfer */
#define CLS_STATUS_NUMBER    0x0f     /* an endpoint address's number */

/**
 * clsStatusPsdSend() - Put the next transfer in flight.
 * @listener: the listener, running.
 */
static void clsStatusPsdSend(struct ClsStatusPsd *listener)
{
    struct Library *ps = listener->csp_Base;

    psdSendPipe(listener->csp_Pipe, listener->csp_Buffer, listener->csp_Length);
}

/**
 * clsStatusPsdStart() - Start listening on an interrupt IN endpoint of the
 * interface.
 * @context: the ClsStatusPsd.
 * @endpoint: the endpoint address.
 *
 * Return: 0, UHIOERR_BADPARAMS when the interface has no such endpoint, or
 * UHIOERR_OUTOFMEMORY when no pipe could be had.
 */
static LONG clsStatusPsdStart(APTR context, UBYTE endpoint)
{
    struct ClsStatusPsd *listener = context;
    struct Library *ps = listener->csp_Base;
    APTR found = psdFindEndpoint(listener->csp_Interface, NULL,
                                 EA_IsIn, TRUE,
                                 EA_EndpointNum, endpoint & CLS_STATUS_NUMBER,
                                 EA_TransferType, USEAF_INTERRUPT,
                                 TAG_END);
    IPTR packet = 0;

    if(!found)
    {
        return UHIOERR_BADPARAMS;
    }
    listener->csp_Pipe = psdAllocPipe(listener->csp_Device, listener->csp_Port, found);
    if(!listener->csp_Pipe)
    {
        return UHIOERR_OUTOFMEMORY;
    }
    psdGetAttrs(PGA_ENDPOINT, found, EA_MaxPktSize, &packet, TAG_END);
    psdSetAttrs(PGA_PIPE, listener->csp_Pipe, PPA_AllowRuntPackets, TRUE, TAG_END);
    listener->csp_Length = (packet && (packet < CLS_STATUS_ROOM)) ? (ULONG) packet : CLS_STATUS_ROOM;
    clsStatusPsdSend(listener);
    return 0;
}

/**
 * clsStatusPsdStop() - Stop listening: the transfer in flight is aborted and
 * waited for, the pipe freed.
 * @context: the ClsStatusPsd.
 */
static void clsStatusPsdStop(APTR context)
{
    struct ClsStatusPsd *listener = context;
    struct Library *ps = listener->csp_Base;

    if(listener->csp_Pipe)
    {
        psdAbortPipe(listener->csp_Pipe);
        psdWaitPipe(listener->csp_Pipe);
        psdFreePipe(listener->csp_Pipe);
        listener->csp_Pipe = NULL;
    }
}

/**
 * clsStatusPsdTake() - Take the transfer that came back, and send the next.
 * @listener: the listener, running.
 * @message: where its bytes go.
 * @room: how many fit.
 *
 * One transfer is in flight, so a signal of the port brings at most one:
 * the caller takes one per signal and goes back to its wait. Taking until
 * none is left would never end once the device is gone: its transfers fail
 * at once, so each is back before the next look, and the task would never
 * see the CTRL-C that releases it.
 *
 * Return: the message's length, CLS_STATUS_FAILED for a failed transfer, or
 * CLS_STATUS_NONE when no transfer is waiting.
 */
LONG clsStatusPsdTake(struct ClsStatusPsd *listener, UBYTE *message, ULONG room)
{
    struct ExecBase *SysBase = listener->csp_SysBase;
    struct Library *ps = listener->csp_Base;
    APTR pipe = GetMsg(listener->csp_Port);
    LONG result = CLS_STATUS_FAILED;

    if(!pipe)
    {
        return CLS_STATUS_NONE;
    }
    if(psdGetPipeError(pipe))
    {
        listener->csp_Errors++;
        psdDelayMS(CLS_STATUS_BACKOFF);
    }
    else
    {
        ULONG actual = psdGetPipeActual(pipe);

        result = (LONG) ((actual < room) ? actual : room);
        CopyMem(listener->csp_Buffer, message, (ULONG) result);
    }
    clsStatusPsdSend(listener);
    return result;
}

const struct ClsStatusOps ClsStatusPsdOps = { clsStatusPsdStart, clsStatusPsdStop };
