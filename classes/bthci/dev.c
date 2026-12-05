/*
 *----------------------------------------------------------------------------
 *                     bthci.device: the device vectors
 *----------------------------------------------------------------------------
 * A classic Exec device over the class's units (devices/hcitransport.h).
 * Identity and counters are answered at once; reads, writes and flushes go
 * to the unit's task. A request the task holds is marked NT_MESSAGE and
 * only then can AbortIO() take it back; the task clears the mark, under
 * Forbid(), the moment it takes a request to work on.
 */

#include "common.h"

#include "bthci.h"
#include "hci_unit.h"

#undef EXEC_BASE_NAME
#define EXEC_BASE_NAME SysBase

#define HCI_NO_POINTER ((APTR) -1)   /* io_Unit and io_Device of a request that is not open */

/* What NSCMD_DEVICEQUERY lists */
static const UWORD hciCommands[] =
{
    CMD_READ, CMD_WRITE, CMD_FLUSH, HCIT_CMD_QUERY, HCIT_CMD_GET_STATS, NSCMD_DEVICEQUERY, 0
};

/**
 * devInit() - Nothing to set up: the class fills the base in.
 * @base: the device base (D0).
 * @seglist: unused; the device is part of the class's module (A0).
 * @SysBase: exec (A6).
 *
 * Return: the base.
 */
static struct NepHciDevBase *devInit(struct NepHciDevBase *base asm("d0"), BPTR seglist asm("a0"),
                                     struct ExecBase *SysBase asm("a6"))
{
    (void) seglist;
    (void) SysBase;
    return base;
}

/**
 * devOpen() - Open a unit, exclusively, and start its reception.
 * @ioreq: the request (A1).
 * @number: the unit number (D0).
 * @flags: unused (D1).
 * @base: the device base (A6).
 *
 * Return: the base; io_Error says how the open went.
 */
static struct NepHciDevBase *devOpen(struct IOStdReq *ioreq asm("a1"), ULONG number asm("d0"), ULONG flags asm("d1"),
                                     struct NepHciDevBase *base asm("a6"))
{
    struct NepHciBase *class = base->hd_Class;
    struct ExecBase *SysBase = class->nh_SysBase;

    (void) flags;
    base->hd_Library.lib_OpenCnt++;
    base->hd_Library.lib_Flags &= ~LIBF_DELEXP;
    ioreq->io_Error = IOERR_OPENFAIL;

    ObtainSemaphore(&class->nh_Lock);
    struct NepHciUnit *unit = (number < HCI_UNITS) ? class->nh_Units[number] : NULL;

    if(unit && unit->hu_Bound && !unit->hu_Gone)
    {
        if(unit->hu_Unit.unit_OpenCnt)
        {
            ioreq->io_Error = IOERR_UNITBUSY;
        }
        else
        {
            unit->hu_Unit.unit_OpenCnt = 1;
            unit->hu_Receiving = TRUE;
            memset(&unit->hu_Stats, 0, sizeof(unit->hu_Stats));
            ioreq->io_Unit = &unit->hu_Unit;
            ioreq->io_Error = 0;
            hciUnitPoke(unit);
        }
    }
    ReleaseSemaphore(&class->nh_Lock);

    ioreq->io_Message.mn_Node.ln_Type = NT_REPLYMSG;
    if(ioreq->io_Error)
    {
        ioreq->io_Unit = HCI_NO_POINTER;
        ioreq->io_Device = HCI_NO_POINTER;
        base->hd_Library.lib_OpenCnt--;
    }
    return base;
}

/**
 * devClose() - Close a unit and stop its reception; a unit whose
 * controller went meanwhile is freed.
 * @ioreq: the request the unit was opened with (A1).
 * @base: the device base (A6).
 *
 * Return: 0: the class decides when the device goes.
 */
static BPTR devClose(struct IOStdReq *ioreq asm("a1"), struct NepHciDevBase *base asm("a6"))
{
    struct NepHciBase *class = base->hd_Class;
    struct ExecBase *SysBase = class->nh_SysBase;
    struct NepHciUnit *unit = (struct NepHciUnit *) ioreq->io_Unit;

    ObtainSemaphore(&class->nh_Lock);
    unit->hu_Unit.unit_OpenCnt = 0;
    unit->hu_Receiving = FALSE;
    if(unit->hu_Bound)
    {
        hciUnitPoke(unit);
    }
    else
    {
        class->nh_Units[unit->hu_Number] = NULL;
        hciUnitFree(unit);
    }
    ReleaseSemaphore(&class->nh_Lock);

    ioreq->io_Unit = HCI_NO_POINTER;
    ioreq->io_Device = HCI_NO_POINTER;
    base->hd_Library.lib_OpenCnt--;
    return 0;
}

/**
 * devExpunge() - Not by itself: the class removes the device when it goes.
 * @base: the device base (A6).
 *
 * Return: 0.
 */
static BPTR devExpunge(struct NepHciDevBase *base asm("a6"))
{
    base->hd_Library.lib_Flags |= LIBF_DELEXP;
    return 0;
}

/**
 * devReserved() - The reserved vector.
 *
 * Return: 0.
 */
static ULONG devReserved(void)
{
    return 0;
}

/**
 * devAnswer() - Copy an answer into a request, as much of it as io_Length holds.
 * @ioreq: the request.
 * @answer: the answer.
 * @size: its size.
 */
static void devAnswer(struct IOStdReq *ioreq, const void *answer, ULONG size)
{
    if(!ioreq->io_Data)
    {
        ioreq->io_Error = IOERR_BADADDRESS;
        return;
    }
    ioreq->io_Actual = min(ioreq->io_Length, size);
    memcpy(ioreq->io_Data, answer, ioreq->io_Actual);
}

/**
 * devControllerInfo() - HCIT_CMD_QUERY: who the controller is, and the largest packets the unit takes.
 * @unit: the unit.
 * @ioreq: the request; io_Data takes as much of the answer as io_Length holds.
 */
static void devControllerInfo(const struct NepHciUnit *unit, struct IOStdReq *ioreq)
{
    struct HciTransportQuery query;

    memset(&query, 0, sizeof(query));
    query.version = HCIT_VERSION;
    query.bus = HCIT_BUS_USB;
    query.usbVendor = unit->hu_Vendor;
    query.usbProduct = unit->hu_Product;
    query.usbRelease = unit->hu_Release;
    query.maxPacket[HCIT_PACKET_COMMAND - 1] = HCI_TYPE_OCTETS + HCI_COMMAND_SIZE;
    query.maxPacket[HCIT_PACKET_ACL - 1] = HCI_TYPE_OCTETS + HCI_ACL_SIZE;
    query.maxPacket[HCIT_PACKET_EVENT - 1] = HCI_TYPE_OCTETS + HCI_EVENT_SIZE;
    devAnswer(ioreq, &query, sizeof(query));
}

/**
 * devStats() - HCIT_CMD_GET_STATS: the unit's counters, as they were at one moment.
 * @unit: the unit.
 * @ioreq: the request; io_Data takes as much of them as io_Length holds.
 */
static void devStats(const struct NepHciUnit *unit, struct IOStdReq *ioreq)
{
    struct ExecBase *SysBase = unit->hu_SysBase;
    struct HciTransportStats stats;

    Forbid();
    stats = unit->hu_Stats;
    Permit();
    devAnswer(ioreq, &stats, sizeof(stats));
}

/**
 * devSupportedCommands() - NSCMD_DEVICEQUERY: the list of commands the device implements.
 * @ioreq: the request; io_Data is a struct NSDeviceQueryResult.
 */
static void devSupportedCommands(struct IOStdReq *ioreq)
{
    struct NSDeviceQueryResult *result = ioreq->io_Data;

    if(!result || ioreq->io_Length < sizeof(*result))
    {
        ioreq->io_Error = IOERR_BADLENGTH;
        return;
    }
    result->nsdqr_DevQueryFormat = 0;
    result->nsdqr_SizeAvailable = sizeof(*result);
    result->nsdqr_DeviceType = NSDEVTYPE_UNKNOWN;
    result->nsdqr_DeviceSubType = 0;
    result->nsdqr_SupportedCommands = (UWORD *) hciCommands;
    ioreq->io_Actual = sizeof(*result);
}

/**
 * devToTask() - Hand a request to the unit's task, unless the controller is gone.
 * @unit: the unit.
 * @ioreq: the request.
 *
 * Return: TRUE when the task has it; FALSE with io_Error set.
 */
static BOOL devToTask(struct NepHciUnit *unit, struct IOStdReq *ioreq)
{
    struct ExecBase *SysBase = unit->hu_SysBase;
    BOOL taken = FALSE;

    Forbid();
    if(unit->hu_Gone)
    {
        ioreq->io_Error = HCITERR_GONE;
    }
    else
    {
        ioreq->io_Flags &= ~IOF_QUICK;
        PutMsg(&unit->hu_Unit.unit_MsgPort, &ioreq->io_Message);
        taken = TRUE;
    }
    Permit();
    return taken;
}

/**
 * devBeginIO() - Start a request.
 * @ioreq: the request (A1).
 * @base: the device base (A6).
 */
static void devBeginIO(struct IOStdReq *ioreq asm("a1"), struct NepHciDevBase *base asm("a6"))
{
    struct ExecBase *SysBase = base->hd_Class->nh_SysBase;
    struct NepHciUnit *unit = (struct NepHciUnit *) ioreq->io_Unit;

    ioreq->io_Message.mn_Node.ln_Type = NT_MESSAGE;
    ioreq->io_Error = 0;
    switch(ioreq->io_Command)
    {
        case CMD_READ:
        case CMD_WRITE:
        case CMD_FLUSH:
            if(devToTask(unit, ioreq))
            {
                return;
            }
            break;

        case HCIT_CMD_QUERY:
            devControllerInfo(unit, ioreq);
            break;

        case HCIT_CMD_GET_STATS:
            devStats(unit, ioreq);
            break;

        case NSCMD_DEVICEQUERY:
            devSupportedCommands(ioreq);
            break;

        default:
            ioreq->io_Error = IOERR_NOCMD;
            break;
    }
    if(!(ioreq->io_Flags & IOF_QUICK))
    {
        ReplyMsg(&ioreq->io_Message);
    }
    else
    {
        ioreq->io_Message.mn_Node.ln_Type = NT_REPLYMSG;
    }
}

/**
 * devAbortIO() - Take back a request the task holds and has not started on.
 * @ioreq: the request (A1).
 * @base: the device base (A6).
 *
 * Return: 0 when the request was taken back, IOERR_NOCMD when it is past that.
 */
static LONG devAbortIO(struct IOStdReq *ioreq asm("a1"), struct NepHciDevBase *base asm("a6"))
{
    struct ExecBase *SysBase = base->hd_Class->nh_SysBase;
    LONG result = IOERR_NOCMD;

    Forbid();
    if(ioreq->io_Message.mn_Node.ln_Type == NT_MESSAGE)
    {
        Remove(&ioreq->io_Message.mn_Node);
        ioreq->io_Error = IOERR_ABORTED;
        ReplyMsg(&ioreq->io_Message);
        result = 0;
    }
    Permit();
    return result;
}

static const APTR hciDeviceVectors[] =
{
    (APTR) devOpen,
    (APTR) devClose,
    (APTR) devExpunge,
    (APTR) devReserved,
    (APTR) devBeginIO,
    (APTR) devAbortIO,
    (APTR) -1,
};

static const char hciDeviceName[] = HCI_DEVICE_NAME;
static const char hciDeviceId[] = VERSION_STRING;

/**
 * hciDeviceMake() - Make bthci.device and add it to the system.
 * @base: the class base.
 *
 * The class counts as an opener, which keeps the device while the class lives.
 *
 * Return: the device base, or NULL without memory.
 */
struct NepHciDevBase *hciDeviceMake(struct NepHciBase *base)
{
    struct ExecBase *SysBase = base->nh_SysBase;
    struct NepHciDevBase *device = (struct NepHciDevBase *) MakeLibrary((APTR) hciDeviceVectors, NULL, (APTR) devInit,
                                                                        sizeof(*device), 0);

    if(!device)
    {
        return NULL;
    }
    device->hd_Class = base;
    device->hd_Library.lib_Node.ln_Type = NT_DEVICE;
    device->hd_Library.lib_Node.ln_Name = (char *) hciDeviceName;
    device->hd_Library.lib_IdString = (APTR) hciDeviceId;
    device->hd_Library.lib_Version = NEPTUNE_VERSION;
    device->hd_Library.lib_Revision = NEPTUNE_REVISION;
    device->hd_Library.lib_Flags = LIBF_SUMUSED | LIBF_CHANGED;
    device->hd_Library.lib_OpenCnt = 1;
    AddDevice((struct Device *) device);
    return device;
}

/**
 * hciDeviceRemove() - Take bthci.device out of the system, unless a program has it open.
 * @base: the class base.
 *
 * Return: FALSE while it is open.
 */
BOOL hciDeviceRemove(struct NepHciBase *base)
{
    struct ExecBase *SysBase = base->nh_SysBase;
    struct Library *device = &base->nh_Device->hd_Library;
    BOOL removed = FALSE;

    Forbid();
    if(device->lib_OpenCnt == 1)
    {
        Remove(&device->lib_Node);
        removed = TRUE;
    }
    Permit();
    if(removed)
    {
        FreeMem((UBYTE *) device - device->lib_NegSize, (ULONG) device->lib_NegSize + device->lib_PosSize);
        base->nh_Device = NULL;
    }
    return removed;
}
