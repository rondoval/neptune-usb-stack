/*
 *----------------------------------------------------------------------------
 *                          bthci: a binding's task
 *----------------------------------------------------------------------------
 * One task per bound controller: it finds the HCI interface's endpoints and
 * makes the pipes, lists the unit for the stacks, and serves it until the
 * binding is released: each pass takes the pipes that came back, the
 * requests that arrived (dispatched here: reads and writes to the request
 * layer, a flush to the pipes), the writes that waited, and the reads the
 * ring can serve. Then it takes the unit down. The device and the class
 * reach a unit through hciUnitPoke() and hciUnitFree().
 */

#include "common.h"

#include "hci_unit.h"
#include "hci_pipes.h"
#include "hci_requests.h"

/* Exec comes from the class base or the unit, as a local SysBase */
#undef EXEC_BASE_NAME
#define EXEC_BASE_NAME SysBase

#define HCI_SEND_TIMEOUT 5000   /* ms a command or an ACL packet may wait for the controller to take it */
#define HCI_RETRY_MS     20     /* the pause after a failed transfer */

/**
 * hciUnitFree() - Free a unit that is neither bound nor open.
 * @unit: the unit, off the class's table.
 */
void hciUnitFree(struct NepHciUnit *unit)
{
    struct ExecBase *SysBase = unit->hu_SysBase;

    FreeVec(unit);
}

/**
 * hciUnitPoke() - Wake a unit's task, to look at its state and its requests.
 * @unit: the unit, bound.
 */
void hciUnitPoke(struct NepHciUnit *unit)
{
    clsTaskSignal(&unit->hu_Task, 1UL << unit->hu_Unit.unit_MsgPort.mp_SigBit);
}

/**
 * hciRequests() - Take the requests that arrived on the unit's port.
 * @unit: the unit.
 */
static void hciRequests(struct NepHciUnit *unit)
{
    struct IOStdReq *ioreq;

    while((ioreq = hciUnpark(unit, &unit->hu_Unit.unit_MsgPort.mp_MsgList)))
    {
        switch(ioreq->io_Command)
        {
            case CMD_READ:
                hciPark(unit, &unit->hu_Reads, ioreq);
                break;

            case CMD_WRITE:
                if(!IsListEmpty(&unit->hu_Writes) || !hciWrite(unit, ioreq))
                {
                    hciPark(unit, &unit->hu_Writes, ioreq);
                }
                break;

            default:   /* CMD_FLUSH */
                hciStopReception(unit);
                hciReply(unit, ioreq, 0);
                break;
        }
    }
}

/**
 * hciFreePipes() - Free the unit's pipes and their port.
 * @unit: the unit, no pipe under way.
 */
static void hciFreePipes(struct NepHciUnit *unit)
{
    struct ExecBase *SysBase = unit->hu_SysBase;
    struct Library *ps = unit->hu_Neptune;
    APTR *pipes[] = { &unit->hu_CommandPipe, &unit->hu_AclOutPipe, &unit->hu_AclInPipe, &unit->hu_EventPipe };

    for(ULONG index = 0; index < sizeof(pipes) / sizeof(pipes[0]); index++)
    {
        if(*pipes[index])
        {
            psdFreePipe(*pipes[index]);
            *pipes[index] = NULL;
        }
    }
    DeleteMsgPort(unit->hu_PipePort);
    unit->hu_PipePort = NULL;
}

/**
 * hciMakePipes() - Make the four pipes on the unit's pipe port and set them up.
 * @unit: the unit, its pipe port made.
 * @aclIn: the bulk IN endpoint.
 * @aclOut: the bulk OUT endpoint.
 * @events: the interrupt IN endpoint.
 *
 * Return: FALSE when a pipe cannot be had; hciFreePipes() frees what was made.
 */
static BOOL hciMakePipes(struct NepHciUnit *unit, APTR aclIn, APTR aclOut, APTR events)
{
    struct Library *ps = unit->hu_Neptune;

    unit->hu_CommandPipe = psdAllocPipe(unit->hu_Device, unit->hu_PipePort, NULL);
    unit->hu_AclOutPipe = psdAllocPipe(unit->hu_Device, unit->hu_PipePort, aclOut);
    unit->hu_AclInPipe = psdAllocPipe(unit->hu_Device, unit->hu_PipePort, aclIn);
    unit->hu_EventPipe = psdAllocPipe(unit->hu_Device, unit->hu_PipePort, events);
    if(!unit->hu_CommandPipe || !unit->hu_AclOutPipe || !unit->hu_AclInPipe || !unit->hu_EventPipe)
    {
        return FALSE;
    }
    psdSetAttrs(PGA_PIPE, unit->hu_CommandPipe, PPA_NakTimeout, TRUE, PPA_NakTimeoutTime, HCI_SEND_TIMEOUT, TAG_END);
    psdSetAttrs(PGA_PIPE, unit->hu_AclOutPipe, PPA_NoShortPackets, TRUE, PPA_NakTimeout, TRUE, PPA_NakTimeoutTime,
                HCI_SEND_TIMEOUT, TAG_END);
    psdSetAttrs(PGA_PIPE, unit->hu_AclInPipe, PPA_NakTimeout, FALSE, PPA_AllowRuntPackets, TRUE, TAG_END);
    psdSetAttrs(PGA_PIPE, unit->hu_EventPipe, PPA_AllowRuntPackets, TRUE, TAG_END);
    return TRUE;
}

/**
 * hciAllocPipes() - Find the HCI interface's three endpoints and make the four pipes.
 * @unit: the unit.
 *
 * Return: FALSE when an endpoint is missing or a pipe cannot be had; hciFreePipes() frees what was made.
 */
static BOOL hciAllocPipes(struct NepHciUnit *unit)
{
    struct ExecBase *SysBase = unit->hu_SysBase;
    struct Library *ps = unit->hu_Neptune;
    APTR aclIn = psdFindEndpoint(unit->hu_Interface, NULL, EA_IsIn, TRUE, EA_TransferType, USEAF_BULK, TAG_END);
    APTR aclOut = psdFindEndpoint(unit->hu_Interface, NULL, EA_IsIn, FALSE, EA_TransferType, USEAF_BULK, TAG_END);
    APTR events = psdFindEndpoint(unit->hu_Interface, NULL, EA_IsIn, TRUE, EA_TransferType, USEAF_INTERRUPT,
                                  TAG_END);
    IPTR aclMaxPacket = 0;
    IPTR eventMaxPacket = 0;

    unit->hu_PipePort = CreateMsgPort();
    if(!aclIn || !aclOut || !events || !unit->hu_PipePort)
    {
        return FALSE;
    }
    psdGetAttrs(PGA_ENDPOINT, aclIn, EA_MaxPktSize, &aclMaxPacket, TAG_END);
    psdGetAttrs(PGA_ENDPOINT, events, EA_MaxPktSize, &eventMaxPacket, TAG_END);
    unit->hu_AclMaxPacket = aclMaxPacket;
    unit->hu_EventMaxPacket = eventMaxPacket;
    return aclMaxPacket && eventMaxPacket && hciMakePipes(unit, aclIn, aclOut, events);
}

/**
 * hciUnitSetUp() - Set the task's side of the unit up: its port, pipes, frames, ring and queues.
 * @unit: the unit.
 *
 * Return: FALSE when something cannot be had; hciUnitTearDown() frees what was made.
 */
static BOOL hciUnitSetUp(struct NepHciUnit *unit)
{
    struct ExecBase *SysBase = unit->hu_SysBase;
    struct MsgPort *port = &unit->hu_Unit.unit_MsgPort;
    BYTE signal = AllocSignal(-1);

    port->mp_SigBit = (UBYTE) signal;
    unit->hu_Neptune = OpenLibrary(NEPTUNENAME, NEPTUNE_LIB_MIN_VERSION);
    if(signal < 0 || !unit->hu_Neptune)
    {
        return FALSE;
    }
    clsClockOpen(&unit->hu_Clock, SysBase);
    port->mp_Node.ln_Type = NT_MSGPORT;
    port->mp_Flags = PA_SIGNAL;
    port->mp_SigTask = FindTask(NULL);

    hciFrameInit(&unit->hu_EventFrame, unit->hu_EventPacket, HCI_EVENT_SIZE, HCIT_PACKET_EVENT, &hciEventShape);
    hciFrameInit(&unit->hu_AclFrame, unit->hu_AclPacket, HCI_ACL_SIZE, HCIT_PACKET_ACL, &hciAclShape);
    hciRingInit(&unit->hu_Ring, unit->hu_RingStore, HCI_RING_SIZE);
    unit->hu_Commands.hsq_Slots = unit->hu_CommandSlots;
    unit->hu_Commands.hsq_SlotSize = HCI_COMMAND_SIZE;
    unit->hu_AclOut.hsq_Slots = unit->hu_AclSlots;
    unit->hu_AclOut.hsq_SlotSize = HCI_ACL_SIZE;
    return hciAllocPipes(unit);
}

/**
 * hciUnitTearDown() - Undo hciUnitSetUp(): stop every pipe, fail what waits, free the rest.
 * @unit: the unit; its port's signal bit is -1 when none could be had.
 */
static void hciUnitTearDown(struct NepHciUnit *unit)
{
    struct ExecBase *SysBase = unit->hu_SysBase;
    struct MsgPort *port = &unit->hu_Unit.unit_MsgPort;

    hciGone(unit);
    if(unit->hu_Neptune && unit->hu_PipePort)
    {
        hciStopReception(unit);
        hciStopPipe(unit, unit->hu_CommandPipe, &unit->hu_Commands.hsq_Busy);
        hciStopPipe(unit, unit->hu_AclOutPipe, &unit->hu_AclOut.hsq_Busy);
    }
    if(unit->hu_Neptune)
    {
        hciFreePipes(unit);
    }
    Forbid();
    port->mp_SigTask = NULL;
    port->mp_Flags = PA_IGNORE;
    Permit();
    clsClockClose(&unit->hu_Clock, SysBase);
    FreeSignal((BYTE) port->mp_SigBit);
    CloseLibrary(unit->hu_Neptune);
    unit->hu_Neptune = NULL;
}

/**
 * hciUnitLoop() - Serve the unit until the binding is released.
 * @unit: the unit, set up.
 *
 * The pause after a failed transfer is taken here, with every port
 * drained: inside the drain it would keep an unplugged controller's
 * failures coming and the release signal unseen.
 */
static void hciUnitLoop(struct NepHciUnit *unit)
{
    struct ExecBase *SysBase = unit->hu_SysBase;
    struct Library *ps = unit->hu_Neptune;
    ULONG wanted = (1UL << unit->hu_PipePort->mp_SigBit) | (1UL << unit->hu_Unit.unit_MsgPort.mp_SigBit) |
                   SIGBREAKF_CTRL_C;

    for(;;)
    {
        hciArm(unit);
        if(Wait(wanted) & SIGBREAKF_CTRL_C)
        {
            return;
        }
        hciPipesBack(unit);
        hciRequests(unit);
        hciWaitingWrites(unit);
        hciServeReads(unit);
        hciSendNext(unit, &unit->hu_Commands);
        hciSendNext(unit, &unit->hu_AclOut);
        if(unit->hu_Retry)
        {
            unit->hu_Retry = FALSE;
            psdDelayMS(HCI_RETRY_MS);
        }
    }
}

/**
 * hciUnitTask() - A binding's task: set the unit up, list it for the stacks, serve it, take it down.
 */
void hciUnitTask(void)
{
    struct ExecBase *SysBase = HCI_ABS_EXEC_BASE;
    struct NepHciUnit *unit = FindTask(NULL)->tc_UserData;

    clsTaskPriorityFloor(&unit->hu_Task, HCI_TASK_PRIORITY);
    if(hciUnitSetUp(unit))
    {
        /* bound before it is listed: a stack may open the unit the moment it sees it */
        ObtainSemaphore(&unit->hu_Base->nh_Lock);
        unit->hu_Bound = TRUE;
        ReleaseSemaphore(&unit->hu_Base->nh_Lock);
        clsTaskReady(&unit->hu_Task);
        if(!hcit_registry_add(SysBase, HCI_DEVICE_NAME, unit->hu_Number))
        {
            struct Library *ps = unit->hu_Neptune;

            psdAddErrorMsg(RETURN_WARN, (STRPTR) CLASS_NAME, (STRPTR) "No memory to list unit %ld for a stack.",
                           unit->hu_Number);
        }
        hciUnitLoop(unit);
    }
    hciUnitTearDown(unit);
    clsTaskGone(&unit->hu_Task);
}
