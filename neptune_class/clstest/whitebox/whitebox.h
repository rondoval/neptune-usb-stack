#ifndef CLSTEST_WHITEBOX_H
#define CLSTEST_WHITEBOX_H
/*
 *----------------------------------------------------------------------------
 *              class suites: host models of Exec and neptune.library
 *----------------------------------------------------------------------------
 * A whitebox suite (clstest/whitebox.py) builds a class's folds with these
 * models. They define the library calls the folds make, with the prototypes
 * the Amiga build uses (see the stand-in common.h), and keep the rules a class
 * must keep: a broken one prints a "fault" line. The suite's runner owns the
 * world: it sets the hooks, adds the devices and endpoints, and plays the
 * device's side of the bus.
 *
 * There is one task, the class's: Forbid() and Permit() have nothing to
 * exclude, but the model counts them, so a runner can check that the task
 * edits what other tasks also edit only inside them; a signal is for that
 * task whatever task it names. Everything the models see goes to stdout, one
 * line per event, for the suite to read.
 */

#include "common.h"

#include <setjmp.h>
#include <stdlib.h>

/* the wake-ups a run may take before the model calls the task stuck and ends the run */
#define WB_MAX_WAKEUPS 100000

/* the most lines and faults a run prints before the model ends it: a fold that loops
   without waiting would otherwise print without end, into the suite's memory */
#define WB_MAX_LINES  200000
#define WB_MAX_FAULTS 100

/* the exit status of a run the model ended: stuck, waiting for good, or printing without end */
#define WB_EXIT_STUCK 3

/* the packet size of a pipe with no endpoint: the default control pipe's */
#define WB_EP0_MAXPKT 64

/**
 * struct WbHooks - What the runner does when a fold reaches outside itself.
 * @wh_Step:     Wait() found none of the signals it waits for: play the next
 *               step of the script; FALSE when the script is over
 * @wh_Replied:  ReplyMsg() is about to move this message; NULL for nothing
 * @wh_Sent:     psdSendPipe() has armed this pipe; NULL for nothing
 * @wh_Removing: Remove() is about to unlink this node; NULL for nothing
 * @wh_Copying:  CopyMem() is about to write these octets; NULL for nothing
 */
struct WbHooks
{
    BOOL (*wh_Step)(void);
    void (*wh_Replied)(struct Message *message);
    void (*wh_Sent)(struct PsdPipe *pipe);
    void (*wh_Removing)(struct Node *node);
    void (*wh_Copying)(APTR dest, ULONG size);
};

/**
 * enum WbResource - What a fold allocates and must give back.
 * @WB_PIPES:     psdAllocPipe()'s pipes
 * @WB_VECS:      AllocVec()'s blocks
 * @WB_SIGNALS:   AllocSignal()'s signals, a port's included
 * @WB_PORTS:     CreateMsgPort()'s ports
 * @WB_LIBRARIES: OpenLibrary()'s opens
 * @WB_RESOURCES: how many kinds there are
 */
enum WbResource
{
    WB_PIPES,
    WB_VECS,
    WB_SIGNALS,
    WB_PORTS,
    WB_LIBRARIES,
    WB_RESOURCES
};

/**
 * struct WbDevice - A device that OpenDevice() finds by name.
 * @wd_Device:  Exec's part; its node, named, links the model's device list
 * @wd_BeginIO: carries out a request, as DoIO() and SendIO() run it: one it
 *              finishes later it clears IOF_QUICK of, and replies when done
 * @wd_AbortIO: ends a request it holds early, as AbortIO() asks; NULL for a
 *              device that never holds one (wbAddDevice() sets it so)
 */
struct WbDevice
{
    struct Device wd_Device;
    void (*wd_BeginIO)(struct IORequest *request);
    void (*wd_AbortIO)(struct IORequest *request);
};

/**
 * struct WbEndpoint - An endpoint of the interface the class is bound to.
 * @we_Endpoint: what the class holds
 * @we_IsIn:     TRUE for an IN endpoint
 * @we_Type:     its transfer type, USEAF_CONTROL to USEAF_INTERRUPT
 * @we_Number:   its number, 1 to 15
 * @we_MaxPkt:   its maximum packet size
 */
struct WbEndpoint
{
    struct PsdEndpoint we_Endpoint;
    BOOL               we_IsIn;
    ULONG              we_Type;
    ULONG              we_Number;
    ULONG              we_MaxPkt;
};

/**
 * struct WbPipe - A pipe in the neptune.library model: one transfer at a time.
 * @wp_Pipe:             what the class holds; the message comes back on @wp_Port
 * @wp_Port:             the class's port for the pipe
 * @wp_Endpoint:         its endpoint, NULL for the default control pipe
 * @wp_Data:             the transfer's buffer
 * @wp_Length:           the octets the transfer asked for
 * @wp_Actual:           the octets it has moved so far
 * @wp_MaxPkt:           the endpoint's maximum packet size
 * @wp_Error:            how the last transfer ended: 0, or a UHIOERR_ or IOERR_ code
 * @wp_InFlight:         TRUE while the host controller holds the transfer
 * @wp_NakTimeout:       PPA_NakTimeout, as the class set it
 * @wp_NakTimeoutTime:   PPA_NakTimeoutTime, in milliseconds
 * @wp_NoZeroPktTerm:    PPA_NoZeroPktTerm
 * @wp_AllowRuntPackets: PPA_AllowRuntPackets
 * @wp_Setup:            the control request psdPipeSetup() last gave it, in the CPU's byte
 *                       order; wLength is the octets of the transfer that sent it
 */
struct WbPipe
{
    struct PsdPipe     wp_Pipe;
    struct MsgPort    *wp_Port;
    struct WbEndpoint *wp_Endpoint;
    UBYTE             *wp_Data;
    ULONG              wp_Length;
    ULONG              wp_Actual;
    ULONG              wp_MaxPkt;
    LONG               wp_Error;
    BOOL               wp_InFlight;
    BOOL               wp_NakTimeout;
    ULONG              wp_NakTimeoutTime;
    BOOL               wp_NoZeroPktTerm;
    BOOL               wp_AllowRuntPackets;
    struct UsbSetupData wp_Setup;
};

void wbOut(const char *format, ...) __attribute__((format(printf, 1, 2)));
void wbFault(const char *format, ...) __attribute__((format(printf, 1, 2)));
void wbSetHooks(const struct WbHooks *hooks);
const struct WbHooks *wbHooks(void);
void wbHold(enum WbResource kind, LONG delta);
void wbCheckReleased(void);

void wbSetReboot(jmp_buf *jump);
void wbLowMemory(void);
struct Task *wbTask(void);
BOOL wbForbidden(void);
void wbTaskEnded(void);
void wbAddDevice(struct WbDevice *device, const char *name, void (*beginio)(struct IORequest *request));
void wbInitPort(struct MsgPort *port, UBYTE flags);
BOOL wbInList(const struct List *list, const struct Node *node);

void wbSetEndpoints(struct WbEndpoint *endpoints, ULONG count);
void wbPipeComplete(struct WbPipe *pipe, LONG error);
ULONG wbPipeDeliver(struct WbPipe *pipe, const UBYTE *data, ULONG length);

#endif /* CLSTEST_WHITEBOX_H */
