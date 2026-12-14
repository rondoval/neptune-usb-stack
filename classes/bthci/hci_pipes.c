/*
 *----------------------------------------------------------------------------
 *                    bthci: the USB side of a unit's task
 *----------------------------------------------------------------------------
 * The four pipes of a unit: the IN pipes are kept armed while the unit is
 * open, and what they bring is put together into packets (hci_frame.c)
 * for the ring (hci_ring.c); the send queues go out on the default control
 * pipe (commands) and the bulk OUT pipe (ACL data). Every completion arms
 * its pipe again, errors included; after too many failures in a row the
 * controller is given up, and is gone: the requests waiting fail.
 */

#include "common.h"

#include "hci_pipes.h"
#include "hci_requests.h"

/* Exec comes from the class base or the unit, as a local SysBase */
#undef EXEC_BASE_NAME
#define EXEC_BASE_NAME SysBase

#define HCI_ERRORS_MAX 8   /* failed transfers in a row before the controller is given up */
#define HCI_ERRORS_GAP 10  /* seconds without one that end the row; longer than a send takes to time out */

/**
 * hciGone() - The controller is gone: fail what waits, and everything after it.
 * @unit: the unit.
 *
 * The stack that has the unit open learns of it from its requests; the
 * unit comes off the registry so that no stack opens it anew.
 */
void hciGone(struct NepHciUnit *unit)
{
    struct ExecBase *SysBase = unit->hu_SysBase;

    if(unit->hu_Gone)
    {
        return;
    }
    Forbid();
    unit->hu_Gone = TRUE;
    hciReplyAll(unit, HCITERR_GONE);
    Permit();
    hcit_registry_remove(SysBase, HCI_DEVICE_NAME, unit->hu_Number);
}

/**
 * hciTransferFailed() - Count a failed transfer; too many in a row and the controller is given up.
 * @unit: the unit.
 */
static void hciTransferFailed(struct NepHciUnit *unit)
{
    struct Library *ps = unit->hu_Neptune;

    unit->hu_Stats.busErrors++;
    unit->hu_Retry = TRUE;
    if(clsFailuresAdd(&unit->hu_Failures, clsClockSeconds(&unit->hu_Clock), HCI_ERRORS_GAP) >= HCI_ERRORS_MAX)
    {
        psdAddErrorMsg(RETURN_ERROR, (STRPTR) CLASS_NAME, NEP_GIVEUP_TXT);
        hciGone(unit);
    }
}

/**
 * hciSink() - Take a whole received packet into the ring.
 * @context: the unit.
 * @type: the transport's packet type.
 * @packet: the HCI packet.
 * @length: its length in octets.
 *
 * Return: FALSE when the ring was full: the packet is dropped and counted.
 */
static BOOL hciSink(APTR context, UBYTE type, const UBYTE *packet, ULONG length)
{
    struct NepHciUnit *unit = context;

    unit->hu_Stats.received[type - 1]++;
    if(!hciRingPut(&unit->hu_Ring, type, packet, length))
    {
        unit->hu_Stats.droppedRingFull++;
        return FALSE;
    }
    return TRUE;
}

/**
 * hciReceived() - An IN pipe came back: take what it brought.
 * @unit: the unit.
 * @pipe: the pipe.
 * @frame: the pipe's frame.
 * @transfer: what the pipe read into.
 *
 * After a failure the partial packet cannot be trusted: reception starts
 * again at a packet boundary.
 */
static void hciReceived(struct NepHciUnit *unit, APTR pipe, struct HciFrame *frame, const UBYTE *transfer)
{
    struct Library *ps = unit->hu_Neptune;

    if(psdGetPipeError(pipe))
    {
        hciFrameReset(frame);
        hciTransferFailed(unit);
        return;
    }
    clsFailuresClear(&unit->hu_Failures);
    if(!hciFrameFeed(frame, transfer, psdGetPipeActual(pipe), hciSink, unit))
    {
        unit->hu_Stats.framingErrors++;
    }
}

/**
 * hciSendNext() - Put a queue's oldest packet on the bus, unless one is there.
 * @unit: the unit.
 * @queue: hu_Commands or hu_AclOut.
 *
 * A command goes to the default control pipe as a class request to the
 * device; ACL data goes to the bulk OUT pipe.
 */
void hciSendNext(struct NepHciUnit *unit, struct HciSendQueue *queue)
{
    struct Library *ps = unit->hu_Neptune;

    if(queue->hsq_Busy || queue->hsq_Count == 0 || unit->hu_Gone)
    {
        return;
    }
    UBYTE *packet = queue->hsq_Slots + (ULONG) queue->hsq_Head * queue->hsq_SlotSize;

    queue->hsq_Busy = TRUE;
    if(queue == &unit->hu_Commands)
    {
        psdPipeSetup(unit->hu_CommandPipe, URTF_CLASS | URTF_DEVICE, 0, 0, 0);
        psdSendPipe(unit->hu_CommandPipe, packet, queue->hsq_Length[queue->hsq_Head]);
    }
    else
    {
        psdSendPipe(unit->hu_AclOutPipe, packet, queue->hsq_Length[queue->hsq_Head]);
    }
}

/**
 * hciSent() - An OUT pipe came back: its packet leaves the queue either way.
 * @unit: the unit.
 * @pipe: the pipe.
 * @queue: the pipe's queue.
 * @type: the transport's packet type, for the counters.
 */
static void hciSent(struct NepHciUnit *unit, APTR pipe, struct HciSendQueue *queue, UBYTE type)
{
    struct Library *ps = unit->hu_Neptune;

    if(psdGetPipeError(pipe))
    {
        hciTransferFailed(unit);
    }
    else
    {
        clsFailuresClear(&unit->hu_Failures);
        unit->hu_Stats.sent[type - 1]++;
    }
    queue->hsq_Head = (UBYTE) ((queue->hsq_Head + 1) % HCI_SEND_SLOTS);
    queue->hsq_Count--;
    queue->hsq_Busy = FALSE;
}

/**
 * hciPipesBack() - Take every pipe that came back.
 * @unit: the unit.
 */
void hciPipesBack(struct NepHciUnit *unit)
{
    struct ExecBase *SysBase = unit->hu_SysBase;
    APTR pipe;

    while((pipe = GetMsg(unit->hu_PipePort)))
    {
        if(pipe == unit->hu_EventPipe)
        {
            unit->hu_EventArmed = FALSE;
            hciReceived(unit, pipe, &unit->hu_EventFrame, unit->hu_EventTransfer);
        }
        else if(pipe == unit->hu_AclInPipe)
        {
            unit->hu_AclArmed = FALSE;
            hciReceived(unit, pipe, &unit->hu_AclFrame, unit->hu_AclTransfer);
        }
        else if(pipe == unit->hu_CommandPipe)
        {
            hciSent(unit, pipe, &unit->hu_Commands, HCIT_PACKET_COMMAND);
        }
        else if(pipe == unit->hu_AclOutPipe)
        {
            hciSent(unit, pipe, &unit->hu_AclOut, HCIT_PACKET_ACL);
        }
    }
}

/**
 * hciStopPipe() - Abort a pipe that is under way and wait for it.
 * @unit: the unit.
 * @pipe: the pipe.
 * @busy: whether it is under way; cleared.
 */
void hciStopPipe(struct NepHciUnit *unit, APTR pipe, BOOL *busy)
{
    struct Library *ps = unit->hu_Neptune;

    if(*busy)
    {
        psdAbortPipe(pipe);
        psdWaitPipe(pipe);
        *busy = FALSE;
    }
}

/**
 * hciStopReception() - Stop both IN pipes and forget what was received.
 * @unit: the unit.
 */
void hciStopReception(struct NepHciUnit *unit)
{
    hciStopPipe(unit, unit->hu_EventPipe, &unit->hu_EventArmed);
    hciStopPipe(unit, unit->hu_AclInPipe, &unit->hu_AclArmed);
    hciFrameReset(&unit->hu_EventFrame);
    hciFrameReset(&unit->hu_AclFrame);
    hciRingClear(&unit->hu_Ring);
}

/**
 * hciArm() - Keep the IN pipes armed while the unit is open, and stopped while it is not.
 * @unit: the unit.
 *
 * A unit that was closed has its leftover reads ended.
 */
void hciArm(struct NepHciUnit *unit)
{
    struct Library *ps = unit->hu_Neptune;

    if(!unit->hu_Receiving || unit->hu_Gone)
    {
        if(unit->hu_EventArmed || unit->hu_AclArmed)
        {
            hciStopReception(unit);
            hciReplyAll(unit, IOERR_ABORTED);
        }
        return;
    }
    if(!unit->hu_EventArmed)
    {
        unit->hu_EventArmed = TRUE;
        psdSendPipe(unit->hu_EventPipe, unit->hu_EventTransfer,
                    hciFrameWant(&unit->hu_EventFrame, unit->hu_EventMaxPacket));
    }
    if(!unit->hu_AclArmed)
    {
        unit->hu_AclArmed = TRUE;
        psdSendPipe(unit->hu_AclInPipe, unit->hu_AclTransfer,
                    hciFrameWant(&unit->hu_AclFrame, unit->hu_AclMaxPacket));
    }
}
