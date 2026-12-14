#ifndef BTHCI_H
#define BTHCI_H
/*
 *----------------------------------------------------------------------------
 *                         bthci class for Neptune
 *----------------------------------------------------------------------------
 * Bluetooth controllers on USB as units of bthci.device, an HCI transport
 * (devices/hcitransport.h): whole HCI packets by CMD_READ and CMD_WRITE.
 * The class knows USB and packet framing, and nothing of Bluetooth above.
 */

#include <exec/types.h>
#include <exec/devices.h>
#include <exec/io.h>
#include <exec/libraries.h>
#include <exec/lists.h>
#include <exec/ports.h>
#include <exec/semaphores.h>
#include <dos/dos.h>

#include <devices/hcitransport.h>

#include "common/cls_clock.h"
#include "common/cls_failures.h"
#include "common/cls_task.h"
#include "hci_frame.h"
#include "hci_ring.h"

#define HCI_ABS_EXEC_BASE  (*(struct ExecBase **) 4UL)   /* exec, read once by the class and by each task */
#define HCI_DEVICE_NAME    "bthci.device"
#define HCI_UNITS          8        /* controllers at a time */
#define HCI_NO_UNIT        HCI_UNITS

#define HCI_TYPE_OCTETS    1        /* the packet-type octet before each packet in io_Data */
#define HCI_COMMAND_SIZE   258      /* an HCI Command packet: header 3, parameters 255 */
#define HCI_EVENT_SIZE     257      /* an HCI Event packet: header 2, parameters 255 */
#define HCI_ACL_SIZE       1028     /* an HCI ACL Data packet: header 4, data 1024 */
#define HCI_RING_SIZE      16384    /* received packets waiting for a read: a burst's worth */
#define HCI_SEND_SLOTS     8        /* packets of one kind waiting for the bus */
#define HCI_TASK_NAME_SIZE 32
#define HCI_TASK_PRIORITY  9        /* a floor above Executive's band, and above the stack the task feeds */

/* Packets of one kind on their way to the bus: a ring of slots */
struct HciSendQueue
{
    UBYTE *hsq_Slots;                  /* HCI_SEND_SLOTS packets of hsq_SlotSize each */
    UWORD hsq_Length[HCI_SEND_SLOTS];  /* each packet's length */
    UWORD hsq_SlotSize;                /* room for one packet */
    UBYTE hsq_Head;                    /* the oldest packet's slot */
    UBYTE hsq_Count;                   /* packets queued, the one on the bus included */
    BOOL hsq_Busy;                     /* the oldest packet is on the bus */
};

struct NepHciBase;

/* One controller: a unit of the device, alive while it is bound or open */
struct NepHciUnit
{
    struct Unit hu_Unit;                     /* its port takes the requests; the first field, as io_Unit */
    struct NepHciBase *hu_Base;              /* the class */
    struct ExecBase *hu_SysBase;             /* exec */
    struct Library *hu_Neptune;              /* neptune.library, the task's own open */
    struct ClsTask hu_Task;                  /* the binding's task */
    APTR hu_Device;                          /* the USB device (struct PsdDevice) */
    APTR hu_Interface;                       /* the HCI interface (struct PsdInterface) */
    APTR hu_CommandPipe;                     /* the default control pipe: commands */
    APTR hu_AclOutPipe;                      /* bulk OUT: ACL data to the controller */
    APTR hu_AclInPipe;                       /* bulk IN: ACL data from it */
    APTR hu_EventPipe;                       /* interrupt IN: events */
    struct MsgPort *hu_PipePort;             /* where the pipes come back */
    struct List hu_Reads;                    /* CMD_READ requests waiting for a packet */
    struct List hu_Writes;                   /* CMD_WRITE requests waiting for a free slot */
    struct HciRing hu_Ring;                  /* received packets */
    struct HciFrame hu_EventFrame;           /* the event under assembly */
    struct HciFrame hu_AclFrame;             /* the ACL packet under assembly */
    struct HciSendQueue hu_Commands;         /* commands on their way out */
    struct HciSendQueue hu_AclOut;           /* ACL data on its way out */
    struct HciTransportStats hu_Stats;       /* the counters of HCIT_CMD_GET_STATS */
    struct ClsClock hu_Clock;                /* the time, for the pauses between failures */
    struct ClsFailures hu_Failures;          /* failed transfers in a row */
    ULONG hu_Number;                         /* the unit number */
    ULONG hu_EventMaxPacket;                 /* the interrupt endpoint's maximum packet size */
    ULONG hu_AclMaxPacket;                   /* the bulk IN endpoint's */
    UWORD hu_Vendor;                         /* USB idVendor */
    UWORD hu_Product;                        /* USB idProduct */
    UWORD hu_Release;                        /* USB bcdDevice */
    BOOL hu_Bound;                           /* the binding is alive */
    BOOL hu_Gone;                            /* the controller is gone: every request fails */
    BOOL hu_Receiving;                       /* the unit is open: the IN pipes are kept armed */
    BOOL hu_EventArmed;                      /* the event pipe is under way */
    BOOL hu_AclArmed;                        /* the ACL IN pipe is under way */
    BOOL hu_Retry;                           /* a transfer failed: pause before arming again */
    char hu_TaskName[HCI_TASK_NAME_SIZE];    /* the task's name */
    UBYTE hu_EventTransfer[HCI_EVENT_SIZE];  /* what the event pipe reads into */
    UBYTE hu_AclTransfer[HCI_ACL_SIZE];      /* what the ACL IN pipe reads into */
    UBYTE hu_EventPacket[HCI_EVENT_SIZE];    /* the event frame's buffer */
    UBYTE hu_AclPacket[HCI_ACL_SIZE];        /* the ACL frame's buffer */
    UBYTE hu_CommandSlots[HCI_SEND_SLOTS * HCI_COMMAND_SIZE];  /* the command queue's slots */
    UBYTE hu_AclSlots[HCI_SEND_SLOTS * HCI_ACL_SIZE];          /* the ACL queue's slots */
    UBYTE hu_RingStore[HCI_RING_SIZE];       /* the ring's storage */
};

/* bthci.device's base */
struct NepHciDevBase
{
    struct Library hd_Library;       /* the device node */
    struct NepHciBase *hd_Class;     /* the class that made it */
};

/* The class base */
struct NepHciBase
{
    struct Library nh_Library;                /* the class library node */
    BPTR nh_SegList;                          /* for the skeleton's expunge */
    struct ExecBase *nh_SysBase;              /* exec, read from $4 once */
    struct Library *nh_UtilityBase;           /* utility.library, for the tag queries */
    struct NepHciDevBase *nh_Device;          /* bthci.device */
    struct SignalSemaphore nh_Lock;           /* guards nh_Units and each unit's bound and open state */
    struct NepHciUnit *nh_Units[HCI_UNITS];   /* by unit number */
};

/* dev.c */
struct NepHciDevBase *hciDeviceMake(struct NepHciBase *base);
BOOL hciDeviceRemove(struct NepHciBase *base);


#endif /* BTHCI_H */
