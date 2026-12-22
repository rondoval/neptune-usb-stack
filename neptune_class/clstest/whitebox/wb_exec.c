/*
 *----------------------------------------------------------------------------
 *              class suites: the whitebox model of Exec
 *----------------------------------------------------------------------------
 * Lists, message ports, signals, software interrupts and memory as Exec keeps
 * them, for the one task a whitebox run has. Wait() plays the runner's script
 * until a signal it waits for is set. Devices are the runner's, found by
 * name: DoIO() and SendIO() hand them requests as Exec does, and a request a
 * device does not finish at once comes back on its port. A library opens
 * whatever its name. ColdReboot() does not return, as on the Amiga: it jumps
 * back to the runner, or ends the run.
 *
 * Kept rules: a message is replied once, a signal freed only when allocated;
 * a run that keeps waking without end, or waits for a signal nothing will
 * set, is stopped with a fault. An AllocVec() block is exactly its size, and
 * without MEMF_CLEAR holds junk, so the sanitizers see a fold read past it or
 * rely on memory it never wrote. A runner whose folds hand pointers back in a
 * ULONG, as the 68k's 32-bit interfaces do, calls wbLowMemory() first.
 */

#include "whitebox.h"

#include <sanitizer/asan_interface.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

/* Exec keeps signals 0 to 15 for itself (SIGBREAKF_CTRL_C among them) */
#define SYSTEM_SIGNALS 0x0000FFFFUL
#define LAST_SIGNAL    31
/* what an AllocVec() block without MEMF_CLEAR holds */
#define JUNK 0xA5

/* the low arena (wbLowMemory()): its size, the poisoned gap after each block, and the
   header before it, which keeps the block's size and whether it is still allocated */
#define LOW_ARENA_SIZE (64UL << 20)
#define LOW_REDZONE    32
#define LOW_HEADER     16
#define LOW_LIVE       0x4C495645UL /* 'LIVE' */
#define LOW_FREED      0x46524545UL /* 'FREE' */

static ULONG pendingSignals;
static ULONG allocatedSignals = SYSTEM_SIGNALS;
static struct Task classTask;
static ULONG wakeups;
static ULONG forbidCount;
static jmp_buf *rebootJump;
static struct List devices;
static struct List softInts;
static UBYTE *lowArena;
static ULONG lowUsed;

/**
 * wbSetReboot() - Name where ColdReboot() goes back to.
 * @jump: a setjmp() of the runner's; NULL to end the run at a reboot
 */
void wbSetReboot(jmp_buf *jump)
{
    rebootJump = jump;
}

/**
 * wbTask() - Give the one task of the run, the class's: what FindTask(NULL) finds.
 *
 * Return: the task; the runner sets its tc_UserData as the class's binding does
 */
struct Task *wbTask(void)
{
    return &classTask;
}

/**
 * FindTask() - Find the running task: the class's, the one task of the run.
 * @name: NULL for the running task; a named one is none of the run's
 *
 * Return: the task, or NULL for a name
 */
struct Task *FindTask(CONST_STRPTR name)
{
    return name ? NULL : &classTask;
}

/**
 * AllocSignal() - Take a signal bit for the task: the one asked for, or the highest free.
 * @signalNum: the bit, or -1 for any
 *
 * Return: the bit, or -1 if it is taken or none is free
 */
BYTE AllocSignal(LONG signalNum)
{
    LONG bit = signalNum;

    if(bit < 0)
    {
        for(bit = LAST_SIGNAL; bit >= 0 && (allocatedSignals & (1UL << bit)); bit--)
        {
        }
    }
    if(bit < 0 || bit > LAST_SIGNAL || (allocatedSignals & (1UL << bit)))
    {
        return -1;
    }
    allocatedSignals |= 1UL << bit;
    pendingSignals &= ~(1UL << bit);
    wbHold(WB_SIGNALS, 1);
    return (BYTE) bit;
}

/**
 * FreeSignal() - Give back a signal bit; freeing one not allocated is a fault.
 * @signalNum: the bit, or -1 for nothing
 */
VOID FreeSignal(LONG signalNum)
{
    if(signalNum == -1)
    {
        return;
    }
    if(signalNum < 0 || signalNum > LAST_SIGNAL || (SYSTEM_SIGNALS & (1UL << signalNum))
       || !(allocatedSignals & (1UL << signalNum)))
    {
        wbFault("FreeSignal(%d) of a signal not allocated", (int) signalNum);
        return;
    }
    allocatedSignals &= ~(1UL << signalNum);
    wbHold(WB_SIGNALS, -1);
}

/**
 * wbLowMemory() - Serve AllocVec() from now on from memory below 2 GB.
 *
 * For folds that keep a pointer in a ULONG, as the 68k's 32-bit interfaces do
 * (VHI's results): such a pointer comes back whole. The blocks lie in one
 * arena, each with a poisoned gap after it and a poisoned header before it,
 * and stay poisoned once freed, so AddressSanitizer still sees a fold read
 * past a block or use one it freed. The arena is never given back.
 */
void wbLowMemory(void)
{
    void *arena = mmap(NULL, LOW_ARENA_SIZE, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT | MAP_NORESERVE, -1, 0);

    if(arena == MAP_FAILED)
    {
        wbFault("no memory below 2 GB for the low arena");
        return;
    }
    lowArena = arena;
    lowUsed = LOW_REDZONE;
    ASAN_POISON_MEMORY_REGION(lowArena, LOW_ARENA_SIZE);
}

/**
 * lowAlloc() - Take a block from the low arena.
 * @byteSize: its size
 *
 * Return: the block, addressable for exactly @byteSize octets; NULL when the arena is full
 */
static UBYTE *lowAlloc(ULONG byteSize)
{
    ULONG rounded = (byteSize + LOW_HEADER - 1) & ~(ULONG) (LOW_HEADER - 1);
    ULONG *header = (ULONG *) (lowArena + lowUsed);
    UBYTE *block = (UBYTE *) header + LOW_HEADER;

    if(lowUsed + LOW_HEADER + rounded + LOW_REDZONE > LOW_ARENA_SIZE)
    {
        return NULL;
    }
    lowUsed += LOW_HEADER + rounded + LOW_REDZONE;
    ASAN_UNPOISON_MEMORY_REGION(header, LOW_HEADER);
    header[0] = byteSize;
    header[1] = LOW_LIVE;
    ASAN_POISON_MEMORY_REGION(header, LOW_HEADER);
    ASAN_UNPOISON_MEMORY_REGION(block, byteSize);
    return block;
}

/**
 * lowFree() - Give a block back to the low arena: it stays poisoned, and is not used again.
 * @block: the block
 *
 * Return: FALSE, with a fault, for a block freed already or one the arena never gave
 */
static BOOL lowFree(UBYTE *block)
{
    ULONG *header = (ULONG *) (block - LOW_HEADER);
    BOOL live;

    ASAN_UNPOISON_MEMORY_REGION(header, LOW_HEADER);
    live = (header[1] == LOW_LIVE);
    if(live)
    {
        header[1] = LOW_FREED;
        ASAN_POISON_MEMORY_REGION(block, header[0]);
    } else {
        wbFault("FreeVec() of a block that is not allocated");
    }
    ASAN_POISON_MEMORY_REGION(header, LOW_HEADER);
    return live;
}

/**
 * AllocVec() - Allocate a block that remembers its size.
 * @byteSize:     its size
 * @requirements: MEMF_ flags; without MEMF_CLEAR the block holds junk
 *
 * Return: the block, or NULL if out of memory
 */
APTR AllocVec(ULONG byteSize, ULONG requirements)
{
    UBYTE *block = lowArena ? lowAlloc(byteSize) : malloc(byteSize ? byteSize : 1);

    if(block)
    {
        memset(block, (requirements & MEMF_CLEAR) ? 0 : JUNK, byteSize);
        wbHold(WB_VECS, 1);
    }
    return block;
}

/**
 * FreeVec() - Free what AllocVec() allocated.
 * @memoryBlock: the block, or NULL
 */
VOID FreeVec(APTR memoryBlock)
{
    UBYTE *block = memoryBlock;

    if(!block)
    {
        return;
    }
    if(lowArena && (block >= lowArena) && (block < lowArena + LOW_ARENA_SIZE))
    {
        if(!lowFree(block))
        {
            return;
        }
    } else {
        free(block);
    }
    wbHold(WB_VECS, -1);
}

/**
 * OpenLibrary() - Open a library: any name opens, at any version.
 * @libName: its name
 * @version: ignored
 *
 * Return: a library base of the name, or NULL if out of memory
 */
struct Library *OpenLibrary(CONST_STRPTR libName, ULONG version)
{
    struct Library *library = calloc(1, sizeof(*library));

    (void) version;
    if(library)
    {
        library->lib_Node.ln_Name = (char *) libName;
        wbHold(WB_LIBRARIES, 1);
    }
    return library;
}

/**
 * CloseLibrary() - Close what OpenLibrary() opened.
 * @library: its base, or NULL
 */
VOID CloseLibrary(struct Library *library)
{
    if(library)
    {
        free(library);
        wbHold(WB_LIBRARIES, -1);
    }
}

/**
 * Alert() - Put up an alert: a fault, whatever it says.
 * @alertNum: the alert's number
 */
VOID Alert(ULONG alertNum)
{
    wbFault("Alert 0x%08x", alertNum);
}

/**
 * deviceList() - Give the device list, made empty on first use.
 *
 * Return: the list of devices wbAddDevice() added
 */
static struct List *deviceList(void)
{
    if(!devices.lh_Head)
    {
        NEWLIST(&devices);
    }
    return &devices;
}

/**
 * wbAddDevice() - Add a device that OpenDevice() finds by its name.
 * @device:  the runner's device, kept until the run ends
 * @name:    the name OpenDevice() looks for
 * @beginio: carries out a request
 */
void wbAddDevice(struct WbDevice *device, const char *name, void (*beginio)(struct IORequest *request))
{
    device->wd_Device.dd_Library.lib_Node.ln_Name = (char *) name;
    device->wd_BeginIO = beginio;
    device->wd_AbortIO = NULL;
    AddTail(deviceList(), &device->wd_Device.dd_Library.lib_Node);
}

/**
 * wbInitPort() - Make a port empty, signalling the task with a bit of its own or not at all.
 * @port:  the port
 * @flags: PA_SIGNAL, or PA_IGNORE for a port whose messages nobody waits for
 */
void wbInitPort(struct MsgPort *port, UBYTE flags)
{
    NEWLIST(&port->mp_MsgList);
    port->mp_Node.ln_Type = NT_MSGPORT;
    port->mp_Flags = flags;
    port->mp_SigTask = &classTask;
    port->mp_SigBit = 0;
    if(flags == PA_SIGNAL)
    {
        BYTE bit = AllocSignal(-1);

        if(bit < 0)
        {
            wbFault("no signal left for a port");
        }
        port->mp_SigBit = (UBYTE) bit;
    }
}

/**
 * wbInList() - Tell whether a node is linked in a list.
 * @list: the list
 * @node: the node
 *
 * Return: TRUE if walking the list meets the node
 */
BOOL wbInList(const struct List *list, const struct Node *node)
{
    for(const struct Node *at = list->lh_Head; at && at->ln_Succ; at = at->ln_Succ)
    {
        if(at == node)
        {
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * AddHead() - Link a node in front of a list's first.
 * @list: the list
 * @node: the node
 */
VOID AddHead(struct List *list, struct Node *node)
{
    node->ln_Succ = list->lh_Head;
    node->ln_Pred = (struct Node *) &list->lh_Head;
    list->lh_Head->ln_Pred = node;
    list->lh_Head = node;
}

/**
 * AddTail() - Link a node after a list's last.
 * @list: the list
 * @node: the node
 */
VOID AddTail(struct List *list, struct Node *node)
{
    node->ln_Succ = (struct Node *) &list->lh_Tail;
    node->ln_Pred = list->lh_TailPred;
    list->lh_TailPred->ln_Succ = node;
    list->lh_TailPred = node;
}

/**
 * Insert() - Link a node after another, or in front of a list's first.
 * @list: the list
 * @node: the node
 * @pred: the node to follow; NULL links it first
 */
VOID Insert(struct List *list, struct Node *node, struct Node *pred)
{
    if(!pred)
    {
        AddHead(list, node);
        return;
    }
    node->ln_Succ = pred->ln_Succ;
    node->ln_Pred = pred;
    pred->ln_Succ->ln_Pred = node;
    pred->ln_Succ = node;
}

/**
 * Remove() - Unlink a node from whatever list holds it.
 * @node: the node
 */
VOID Remove(struct Node *node)
{
    if(wbHooks()->wh_Removing)
    {
        wbHooks()->wh_Removing(node);
    }
    node->ln_Pred->ln_Succ = node->ln_Succ;
    node->ln_Succ->ln_Pred = node->ln_Pred;
}

/**
 * RemHead() - Unlink a list's first node.
 * @list: the list
 *
 * Return: the node, or NULL if the list was empty
 */
struct Node *RemHead(struct List *list)
{
    struct Node *node = list->lh_Head;

    if(!node->ln_Succ)
    {
        return NULL;
    }
    Remove(node);
    return node;
}

/**
 * Enqueue() - Link a node by its priority: after every node of the same or a higher one.
 * @list: the list
 * @node: the node; its ln_Pri decides where it goes
 */
VOID Enqueue(struct List *list, struct Node *node)
{
    struct Node *next = list->lh_Head;

    while(next->ln_Succ && next->ln_Pri >= node->ln_Pri)
    {
        next = next->ln_Succ;
    }
    node->ln_Succ = next;
    node->ln_Pred = next->ln_Pred;
    next->ln_Pred->ln_Succ = node;
    next->ln_Pred = node;
}

/**
 * Forbid() - Stop task switching: with one task, nothing to stop; counted for wbForbidden().
 */
VOID Forbid(VOID)
{
    forbidCount++;
}

/**
 * Permit() - Allow task switching again, once as often as Forbid() stopped it.
 *
 * A Permit() with no Forbid() before it is a fault.
 */
VOID Permit(VOID)
{
    if(!forbidCount)
    {
        wbFault("Permit() without a Forbid()");
        return;
    }
    forbidCount--;
}

/**
 * wbForbidden() - Whether the task runs inside Forbid(): no other task could run now.
 *
 * Return: TRUE between a Forbid() and its Permit()
 */
BOOL wbForbidden(void)
{
    return forbidCount > 0;
}

/**
 * wbTaskEnded() - The task's function has returned: its Forbid() ends with it, as Exec ends it.
 *
 * A task that ends inside Forbid(), so its code stays until it is gone, is no
 * fault; the next task the runner starts runs from no Forbid().
 */
void wbTaskEnded(void)
{
    forbidCount = 0;
}

/**
 * Signal() - Set signals of the task; there is only the class's.
 * @task:      ignored: every signal is the class task's
 * @signalSet: the signals to set
 */
VOID Signal(struct Task *task, ULONG signalSet)
{
    (void) task;
    pendingSignals |= signalSet;
}

/**
 * Wait() - Play the runner's script until one of the signals is set, and take them.
 * @signalSet: the signals waited for
 *
 * Ends the run with a fault when the task keeps waking without end, or waits
 * when the script is over and nothing will set a signal.
 *
 * Return: the signals of the set that were set, now cleared
 */
ULONG Wait(ULONG signalSet)
{
    ULONG got;

    if(++wakeups > WB_MAX_WAKEUPS)
    {
        wbFault("the task keeps waking: %u wake-ups", WB_MAX_WAKEUPS);
        exit(WB_EXIT_STUCK);
    }
    while(!(pendingSignals & signalSet))
    {
        if(!wbHooks()->wh_Step || !wbHooks()->wh_Step())
        {
            wbFault("Wait(0x%08x) for good: nothing will set a signal", signalSet);
            exit(WB_EXIT_STUCK);
        }
    }
    got = pendingSignals & signalSet;
    pendingSignals &= ~got;
    return got;
}

/**
 * PutMsg() - Queue a message on a port and signal its task, if the port says so.
 * @port:    the port
 * @message: the message
 */
VOID PutMsg(struct MsgPort *port, struct Message *message)
{
    message->mn_Node.ln_Type = NT_MESSAGE;
    AddTail(&port->mp_MsgList, &message->mn_Node);
    if((port->mp_Flags & PF_ACTION) == PA_SIGNAL)
    {
        Signal(port->mp_SigTask, 1UL << port->mp_SigBit);
    }
}

/**
 * GetMsg() - Take the first message queued on a port.
 * @port: the port
 *
 * Return: the message, or NULL if none was queued
 */
struct Message *GetMsg(struct MsgPort *port)
{
    return (struct Message *) RemHead(&port->mp_MsgList);
}

/**
 * ReplyMsg() - Send a message back to its reply port; a second reply is a fault.
 * @message: the message
 */
VOID ReplyMsg(struct Message *message)
{
    if(wbHooks()->wh_Replied)
    {
        wbHooks()->wh_Replied(message);
    }
    if(message->mn_Node.ln_Type == NT_REPLYMSG)
    {
        wbFault("a message replied twice");
        return;
    }
    if(message->mn_ReplyPort)
    {
        PutMsg(message->mn_ReplyPort, message);
    }
    message->mn_Node.ln_Type = NT_REPLYMSG;
}

/**
 * CopyMem() - Copy memory.
 * @source: where from
 * @dest:   where to
 * @size:   the octets
 */
VOID CopyMem(CONST_APTR source, APTR dest, ULONG size)
{
    if(wbHooks()->wh_Copying)
    {
        wbHooks()->wh_Copying(dest, size);
    }
    memmove(dest, source, size);
}

/**
 * CreateMsgPort() - Make a port that signals the task with a bit of its own.
 *
 * Return: the port, or NULL if out of memory
 */
struct MsgPort *CreateMsgPort(VOID)
{
    struct MsgPort *port = calloc(1, sizeof(*port));

    if(port)
    {
        wbInitPort(port, PA_SIGNAL);
        wbHold(WB_PORTS, 1);
    }
    return port;
}

/**
 * DeleteMsgPort() - Free a port CreateMsgPort() made, and its signal.
 * @port: the port, or NULL
 */
VOID DeleteMsgPort(struct MsgPort *port)
{
    if(port)
    {
        FreeSignal(port->mp_SigBit);
        free(port);
        wbHold(WB_PORTS, -1);
    }
}

/**
 * CreateIORequest() - Make an I/O request that replies to a port.
 * @port: its reply port
 * @size: the request's size, at least an IORequest's
 *
 * Return: the request, or NULL if out of memory or too small
 */
APTR CreateIORequest(struct MsgPort *port, ULONG size)
{
    struct IORequest *request;

    if(size < sizeof(*request) || !(request = calloc(1, size)))
    {
        return NULL;
    }
    request->io_Message.mn_ReplyPort = port;
    request->io_Message.mn_Length = (UWORD) size;
    return request;
}

/**
 * DeleteIORequest() - Free a request CreateIORequest() made.
 * @iorequest: the request, or NULL
 */
VOID DeleteIORequest(APTR iorequest)
{
    free(iorequest);
}

/**
 * OpenDevice() - Open a device the runner added, by name.
 * @devName:   its name
 * @unit:      ignored
 * @ioRequest: gets the device
 * @flags:     ignored
 *
 * Return: 0, or IOERR_OPENFAIL if no device has the name
 */
BYTE OpenDevice(CONST_STRPTR devName, ULONG unit, struct IORequest *ioRequest, ULONG flags)
{
    struct Node *node = deviceList()->lh_Head;

    (void) unit;
    (void) flags;
    while(node->ln_Succ && strcmp(node->ln_Name, (const char *) devName))
    {
        node = node->ln_Succ;
    }
    ioRequest->io_Error = 0;
    ioRequest->io_Device = node->ln_Succ ? (struct Device *) node : NULL;
    return ioRequest->io_Device ? 0 : IOERR_OPENFAIL;
}

/**
 * CloseDevice() - Close what OpenDevice() opened.
 * @ioRequest: the request; loses its device
 */
VOID CloseDevice(struct IORequest *ioRequest)
{
    ioRequest->io_Device = NULL;
}

/**
 * DoIO() - Have the request's device carry it out.
 * @ioRequest: the request; a request no device opened is a fault
 *
 * Return: the request's io_Error
 */
BYTE DoIO(struct IORequest *ioRequest)
{
    struct WbDevice *device = (struct WbDevice *) ioRequest->io_Device;

    if(!device)
    {
        wbFault("DoIO() on a request no device was opened for");
        return IOERR_OPENFAIL;
    }
    ioRequest->io_Flags = IOF_QUICK;
    ioRequest->io_Error = 0;
    device->wd_BeginIO(ioRequest);
    /* a device that clears IOF_QUICK replies the request later */
    return WaitIO(ioRequest);
}

/**
 * SendIO() - Hand a request to its device and return; the device replies it to its port when it is done.
 * @ioRequest: the request; a request no device opened is a fault
 */
VOID SendIO(struct IORequest *ioRequest)
{
    struct WbDevice *device = (struct WbDevice *) ioRequest->io_Device;

    if(!device)
    {
        wbFault("SendIO() on a request no device was opened for");
        return;
    }
    ioRequest->io_Flags = 0;
    ioRequest->io_Error = 0;
    ioRequest->io_Message.mn_Node.ln_Type = NT_MESSAGE;
    device->wd_BeginIO(ioRequest);
}

/**
 * CheckIO() - Tell whether a request is done: done at once, or replied.
 * @ioRequest: the request
 *
 * Return: the request if it is done, NULL while its device holds it
 */
struct IORequest *CheckIO(CONST struct IORequest *ioRequest)
{
    if((ioRequest->io_Flags & IOF_QUICK) || (ioRequest->io_Message.mn_Node.ln_Type == NT_REPLYMSG))
    {
        return (struct IORequest *) ioRequest;
    }
    return NULL;
}

/**
 * WaitIO() - Wait until a request is done, and take its reply off its port.
 * @ioRequest: the request; one whose reply was taken already is just done
 *
 * Return: its io_Error
 */
BYTE WaitIO(struct IORequest *ioRequest)
{
    struct MsgPort *port = ioRequest->io_Message.mn_ReplyPort;

    while(!CheckIO(ioRequest))
    {
        Wait(1UL << port->mp_SigBit);
    }
    if(!(ioRequest->io_Flags & IOF_QUICK) && wbInList(&port->mp_MsgList, &ioRequest->io_Message.mn_Node))
    {
        Remove(&ioRequest->io_Message.mn_Node);
    }
    return ioRequest->io_Error;
}

/**
 * AbortIO() - Ask a request's device to end it early; it still has to be waited for.
 * @ioRequest: the request; its device must have an abort, or it is a fault
 */
VOID AbortIO(struct IORequest *ioRequest)
{
    struct WbDevice *device = (struct WbDevice *) ioRequest->io_Device;

    if(!device || !device->wd_AbortIO)
    {
        wbFault("AbortIO() on a request whose device cannot abort");
        return;
    }
    device->wd_AbortIO(ioRequest);
}

/**
 * SetSignal() - Set or clear signals of the task, or read them.
 * @newSignals: the new state of the signals in @signalSet
 * @signalSet:  the signals to change; 0 changes none
 *
 * Return: the task's signals before the change
 */
ULONG SetSignal(ULONG newSignals, ULONG signalSet)
{
    ULONG old = pendingSignals;

    pendingSignals = (pendingSignals & ~signalSet) | (newSignals & signalSet);
    return old;
}

/**
 * softIntList() - Give Exec's software interrupt queue, made empty on first use.
 *
 * Return: the queue Cause() links an interrupt into until it runs
 */
static struct List *softIntList(void)
{
    if(!softInts.lh_Head)
    {
        NEWLIST(&softInts);
    }
    return &softInts;
}

/**
 * Cause() - Run a software interrupt, as Exec does outside Disable(): link it
 * into the software interrupt queue, then take it off and run it, which here
 * prints its name.
 * @interrupt: the interrupt; one already queued (NT_SOFTINT) is not queued again
 *
 * The node's own links are its way into the queue, so it leaves any list it was
 * on, and Remove() leaves them as they were: afterwards its ln_Succ leads to the
 * queue's tail, not to the node that followed it before.
 */
VOID Cause(CONST struct Interrupt *interrupt)
{
    struct Node *node = (struct Node *) &interrupt->is_Node;

    if(node->ln_Type == NT_SOFTINT)
    {
        return;
    }
    node->ln_Type = NT_SOFTINT;
    Enqueue(softIntList(), node);
    Remove(node);
    node->ln_Type = NT_INTERRUPT;
    wbOut("cause %s", node->ln_Name ? node->ln_Name : "(unnamed)");
}

/**
 * ColdReboot() - Reset the machine: print it, and never come back.
 */
VOID ColdReboot(VOID)
{
    wbOut("reboot");
    if(rebootJump)
    {
        longjmp(*rebootJump, 1);
    }
    exit(0);
}
