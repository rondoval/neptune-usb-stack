/*
 *----------------------------------------------------------------------------
 *                bthci: the stack's requests on a unit's task
 *----------------------------------------------------------------------------
 * The requests a unit's task holds for the stack (devices/hcitransport.h):
 * parked until they can be served, where AbortIO() may take them back,
 * and replied. Writes are copied into the send queues; reads are served
 * from the ring of received packets. The lowest layer of the task: it
 * knows nothing of USB.
 */

#include "common.h"

#include "hci_requests.h"

/* Exec comes from the class base or the unit, as a local SysBase */
#undef EXEC_BASE_NAME
#define EXEC_BASE_NAME SysBase

#define HCI_NOT_HELD 0   /* ln_Type of a request the task works on: AbortIO() leaves it alone */

/**
 * hciReply() - End a request the task took.
 * @unit: the unit.
 * @ioreq: the request, on no list.
 * @error: its io_Error.
 */
void hciReply(struct NepHciUnit *unit, struct IOStdReq *ioreq, LONG error)
{
    struct ExecBase *SysBase = unit->hu_SysBase;

    ioreq->io_Error = (BYTE) error;
    ReplyMsg(&ioreq->io_Message);
}

/**
 * hciPark() - Keep a request until it can be served; AbortIO() may take it back.
 * @unit: the unit.
 * @list: hu_Reads or hu_Writes.
 * @ioreq: the request.
 */
void hciPark(struct NepHciUnit *unit, struct List *list, struct IOStdReq *ioreq)
{
    struct ExecBase *SysBase = unit->hu_SysBase;

    Forbid();
    ioreq->io_Message.mn_Node.ln_Type = NT_MESSAGE;
    AddTail(list, &ioreq->io_Message.mn_Node);
    Permit();
}

/**
 * hciPutBack() - Return a request taken off a list to its head, where it was, so it keeps its turn.
 * @unit: the unit.
 * @list: the list it was taken off.
 * @ioreq: the request, from hciUnpark(); AbortIO() may take it back again.
 */
static void hciPutBack(struct NepHciUnit *unit, struct List *list, struct IOStdReq *ioreq)
{
    struct ExecBase *SysBase = unit->hu_SysBase;

    Forbid();
    ioreq->io_Message.mn_Node.ln_Type = NT_MESSAGE;
    AddHead(list, &ioreq->io_Message.mn_Node);
    Permit();
}

/**
 * hciUnpark() - Take the oldest request off a list to work on it.
 * @unit: the unit.
 * @list: hu_Reads, hu_Writes, or the unit port's list.
 *
 * Return: the request, out of AbortIO()'s reach; NULL when the list is empty.
 */
struct IOStdReq *hciUnpark(struct NepHciUnit *unit, struct List *list)
{
    struct ExecBase *SysBase = unit->hu_SysBase;

    Forbid();
    struct IOStdReq *ioreq = (struct IOStdReq *) RemHead(list);

    if(ioreq)
    {
        ioreq->io_Message.mn_Node.ln_Type = HCI_NOT_HELD;
    }
    Permit();
    return ioreq;
}

/**
 * hciReplyAll() - End every request the unit holds or has waiting.
 * @unit: the unit.
 * @error: their io_Error.
 */
void hciReplyAll(struct NepHciUnit *unit, LONG error)
{
    struct List *lists[] = { &unit->hu_Reads, &unit->hu_Writes, &unit->hu_Unit.unit_MsgPort.mp_MsgList };

    for(ULONG index = 0; index < sizeof(lists) / sizeof(lists[0]); index++)
    {
        struct IOStdReq *ioreq;

        while((ioreq = hciUnpark(unit, lists[index])))
        {
            hciReply(unit, ioreq, error);
        }
    }
}

/**
 * hciServeReads() - Give the ring's packets to the reads that wait.
 * @unit: the unit.
 *
 * A read whose buffer is too small for the packet fails, and the packet
 * is dropped and counted.
 */
void hciServeReads(struct NepHciUnit *unit)
{
    struct IOStdReq *ioreq;
    ULONG length;

    /* a packet waiting, and a read for it */
    while((length = hciRingNext(&unit->hu_Ring)) && (ioreq = hciUnpark(unit, &unit->hu_Reads)))
    {
        if(ioreq->io_Length < length)
        {
            hciRingTake(&unit->hu_Ring, NULL);
            unit->hu_Stats.droppedReadTooSmall++;
            hciReply(unit, ioreq, HCITERR_BAD_PACKET);
        }
        else
        {
            hciRingTake(&unit->hu_Ring, ioreq->io_Data);
            ioreq->io_Actual = length;
            hciReply(unit, ioreq, 0);
        }
    }
}

/**
 * hciWriteQueue() - Find the queue a packet to send belongs in.
 * @unit: the unit.
 * @data: the packet, type octet first.
 * @length: its length in octets.
 *
 * A packet must be a command or ACL data, as long as its own header says,
 * and fit a slot of its queue.
 *
 * Return: the queue, or NULL for a packet that is malformed, of a type not carried, or too large.
 */
static struct HciSendQueue *hciWriteQueue(struct NepHciUnit *unit, const UBYTE *data, ULONG length)
{
    struct HciSendQueue *queue = NULL;
    const struct HciFrameShape *shape = NULL;

    if(length <= HCI_TYPE_OCTETS)
    {
        return NULL;
    }
    if(data[0] == HCIT_PACKET_COMMAND)
    {
        queue = &unit->hu_Commands;
        shape = &hciCommandShape;
    }
    else if(data[0] == HCIT_PACKET_ACL)
    {
        queue = &unit->hu_AclOut;
        shape = &hciAclShape;
    }
    ULONG packet = length - HCI_TYPE_OCTETS;

    if(!queue || hciShapeLength(shape, data + HCI_TYPE_OCTETS, packet) != packet || packet > queue->hsq_SlotSize)
    {
        return NULL;
    }
    return queue;
}

/**
 * hciWrite() - Take a CMD_WRITE: copy its packet into the queue and end it.
 * @unit: the unit.
 * @ioreq: the request.
 *
 * Return: FALSE when the packet's queue is full: the request is to wait.
 */
BOOL hciWrite(struct NepHciUnit *unit, struct IOStdReq *ioreq)
{
    const UBYTE *data = ioreq->io_Data;
    struct HciSendQueue *queue = data ? hciWriteQueue(unit, data, ioreq->io_Length) : NULL;

    if(!queue)
    {
        hciReply(unit, ioreq, HCITERR_BAD_PACKET);
        return TRUE;
    }
    if(queue->hsq_Count == HCI_SEND_SLOTS)
    {
        return FALSE;
    }
    UBYTE slot = (UBYTE) ((queue->hsq_Head + queue->hsq_Count) % HCI_SEND_SLOTS);

    memcpy(queue->hsq_Slots + (ULONG) slot * queue->hsq_SlotSize, data + HCI_TYPE_OCTETS,
           ioreq->io_Length - HCI_TYPE_OCTETS);
    queue->hsq_Length[slot] = (UWORD) (ioreq->io_Length - HCI_TYPE_OCTETS);
    queue->hsq_Count++;
    ioreq->io_Actual = ioreq->io_Length;
    hciReply(unit, ioreq, 0);
    return TRUE;
}

/**
 * hciWaitingWrites() - Take the writes that waited for a free slot, oldest first.
 * @unit: the unit.
 */
void hciWaitingWrites(struct NepHciUnit *unit)
{
    struct IOStdReq *ioreq;

    while((ioreq = hciUnpark(unit, &unit->hu_Writes)))
    {
        if(!hciWrite(unit, ioreq))
        {
            /* its queue is full: it stays the oldest, ahead of the writes after it */
            hciPutBack(unit, &unit->hu_Writes, ioreq);
            return;
        }
    }
}
