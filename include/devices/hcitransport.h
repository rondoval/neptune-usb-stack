/* SPDX-License-Identifier: MPL-2.0 */
/*
 * hcitransport.h - the HCI transport interface, version 1.
 *
 * The contract between a Bluetooth host stack and the driver of one
 * controller's bus (USB, UART). A transport moves complete HCI packets and
 * knows nothing about Bluetooth above packet framing.
 *
 * A transport is a classic Exec device. One unit is one controller.
 *
 *   OpenDevice(unit)          exclusive: a second open of the unit fails
 *     -> HCIT_CMD_QUERY       identity, capabilities, limits
 *     -> CMD_READ x N         the stack keeps N reads queued
 *     -> CMD_WRITE ...
 *     -> AbortIO() each pending request
 *   CloseDevice()
 *
 * Opening a unit starts reception; closing it stops it. Every request is a
 * plain struct IOStdReq.
 *
 * Packets: a packet in io_Data starts with one octet of packet type
 * (enum HciTransportPacket, the numbers of the UART transport layer),
 * followed by the HCI packet. A UART driver passes that octet through; a
 * USB driver adds and removes it.
 *
 *   CMD_WRITE   one packet, io_Length octets. The driver copies it and
 *               replies once it is in its own queue: a reply means
 *               "accepted", not "sent".
 *   CMD_READ    replied with one complete packet, io_Actual octets. A
 *               buffer too small for the packet fails the request with
 *               HCITERR_BAD_PACKET and the packet is counted as dropped.
 *   CMD_FLUSH   discard buffered input and restart framing.
 *   AbortIO()   returns a pending request with IOERR_ABORTED.
 *
 * Packets of one type are delivered in arrival order; there is no order
 * between types. Reception never depends on a read being queued: the
 * driver receives into a ring of its own and drops the newest packet, and
 * counts it, when the ring is full.
 *
 * Once a controller is gone (unplugged, or recovery given up) every pending
 * and later request fails with HCITERR_GONE until the unit is closed.
 *
 * BeginIO marks every request it keeps as NT_MESSAGE, so WaitIO() is safe.
 *
 * A transport also answers NSCMD_DEVICEQUERY (devices/newstyle.h) with the
 * commands it implements.
 *
 * Finding controllers: transports list theirs in a public registry, the
 * named semaphore HCIT_REGISTRY_NAME, with the helpers at the end of this
 * file. A stack reads the registry and opens what it lists.
 */

#ifndef DEVICES_HCITRANSPORT_H
#define DEVICES_HCITRANSPORT_H

#include <exec/types.h>
#include <exec/lists.h>
#include <exec/memory.h>
#include <exec/nodes.h>
#include <exec/semaphores.h>
#include <exec/tasks.h>
#include <proto/exec.h>

#define HCIT_VERSION 1u /* the interface version in struct HciTransportQuery */

/* The block of command numbers in the third-party range. */
#define HCIT_CMD_BASE 0x8A00u

/* The interface's own commands; io_Data and io_Length as stated. */
enum HciTransportCommand : UWORD
{
    HCIT_CMD_QUERY = HCIT_CMD_BASE,  /* struct HciTransportQuery, filled by the driver */
    HCIT_CMD_SET_BAUD,               /* struct HciTransportBaud; UART only */
    HCIT_CMD_POWER_CYCLE,            /* no payload: controller off and on again */
    HCIT_CMD_SET_AUDIO,              /* reserved: the synchronous-audio configuration */
    HCIT_CMD_GET_STATS,              /* struct HciTransportStats, filled by the driver */
};

/* The first octet of every packet. */
enum HciTransportPacket : UBYTE
{
    HCIT_PACKET_COMMAND = 1,     /* HCI Command packet, host to controller */
    HCIT_PACKET_ACL = 2,         /* HCI ACL Data packet */
    HCIT_PACKET_SYNCHRONOUS = 3, /* HCI Synchronous Data packet */
    HCIT_PACKET_EVENT = 4,       /* HCI Event packet, controller to host */
    HCIT_PACKET_ISO = 5,         /* HCI ISO Data packet */
};

#define HCIT_PACKET_TYPES 5u /* how many packet types there are */

/* io_Error codes of the interface, beside the Exec ones. */
enum HciTransportError : BYTE
{
    HCITERR_GONE = 50,       /* the controller is gone; close the unit */
    HCITERR_BAD_PACKET = 51, /* malformed, of a type not carried, or too large */
};

/* What the controller is attached through. */
enum HciTransportBus : UWORD
{
    HCIT_BUS_USB = 1,     /* identity is the USB vendor, product and release */
    HCIT_BUS_UART = 2,    /* identity is the chip name */
    HCIT_BUS_VIRTUAL = 3, /* a test controller */
};

/* Capability flags in struct HciTransportQuery. */
enum HciTransportCapability : ULONG
{
    HCIT_CAP_SYNCHRONOUS = 1u << 0, /* carries synchronous data packets */
    HCIT_CAP_ISO = 1u << 1,         /* reserved: carries isochronous data packets */
    HCIT_CAP_BAUD = 1u << 2,        /* implements HCIT_CMD_SET_BAUD */
    HCIT_CAP_POWER_CYCLE = 1u << 3, /* implements HCIT_CMD_POWER_CYCLE */
};

#define HCIT_NAME_SIZE 32u /* room for a device or chip name with its NUL */

/*
 * HCIT_CMD_QUERY: who the controller is and what the driver takes. The
 * caller gives the size it knows in io_Length; the driver fills as much of
 * its own structure as fits and returns that size in io_Actual.
 */
struct HciTransportQuery
{
    UWORD version;                         /* HCIT_VERSION of the driver */
    UWORD bus;                             /* enum HciTransportBus */
    ULONG capabilities;                    /* enum HciTransportCapability flags */
    UWORD usbVendor;                       /* USB idVendor, 0 on other buses */
    UWORD usbProduct;                      /* USB idProduct */
    UWORD usbRelease;                      /* USB bcdDevice */
    UWORD maxPacket[HCIT_PACKET_TYPES];    /* largest packet accepted per type, with the type octet; index type - 1; 0 = not carried */
    char  chipName[HCIT_NAME_SIZE];        /* the chip on a UART, "" when the bus identifies it */
};

/* Flags of HCIT_CMD_SET_BAUD. */
enum HciTransportBaudFlag : UWORD
{
    HCIT_BAUD_FLOW_CONTROL = 1u << 0, /* hardware flow control (RTS/CTS) on */
    HCIT_BAUD_EVEN_PARITY = 1u << 1,  /* even parity instead of none */
};

/* HCIT_CMD_SET_BAUD: the line settings from now on. */
struct HciTransportBaud
{
    ULONG baud;  /* bits per second */
    UWORD flags; /* enum HciTransportBaudFlag */
};

/* HCIT_CMD_GET_STATS: counters since the unit was opened. */
struct HciTransportStats
{
    ULONG received[HCIT_PACKET_TYPES]; /* complete packets received per type; index type - 1 */
    ULONG sent[HCIT_PACKET_TYPES];     /* packets handed to the bus per type */
    ULONG droppedRingFull;             /* received packets dropped: the driver's ring was full */
    ULONG droppedReadTooSmall;         /* received packets dropped: the read's buffer was too small */
    ULONG framingErrors;               /* partial or oversized packets discarded */
    ULONG busErrors;                   /* failed bus transfers */
    ULONG overruns;                    /* bytes lost before the driver saw them */
};

_Static_assert(sizeof(struct HciTransportQuery) == 56, "HciTransportQuery layout");
_Static_assert(sizeof(struct HciTransportBaud) == 6, "HciTransportBaud layout");
_Static_assert(sizeof(struct HciTransportStats) == 60, "HciTransportStats layout");

/*
 * The registry: a public named semaphore that guards the list of
 * controllers. Whoever needs it first creates it; it is never removed, and
 * its memory belongs to nobody. Use it only through the helpers below.
 */
#define HCIT_REGISTRY_NAME "harald.transports"

/* One listed controller: what to give OpenDevice(). */
struct HciTransportName
{
    char  device[HCIT_NAME_SIZE]; /* the device's name */
    ULONG unit;                   /* the unit number */
};

/* A registry entry. Private to the helpers. */
struct HciTransportEntry
{
    struct MinNode          node; /* in HciTransportRegistry.entries */
    struct HciTransportName name; /* the controller */
};

/* The registry. Private to the helpers. */
struct HciTransportRegistry
{
    struct SignalSemaphore semaphore;                         /* guards everything below; public by name */
    struct MinList         entries;                           /* struct HciTransportEntry */
    struct Task           *watcher;                           /* the stack's task while it runs, or NULL */
    ULONG                  watcherSignals;                    /* what to signal it with after an add */
    char                   name[sizeof(HCIT_REGISTRY_NAME)];  /* the semaphore's name, kept with it */
};

/**
 * hcit_copy_name() - Copy a name into a fixed field, always terminated.
 * @to: the field, HCIT_NAME_SIZE octets
 * @from: the name
 */
static inline void hcit_copy_name(char *to, const char *from)
{
    ULONG index = 0;

    while (index < HCIT_NAME_SIZE - 1 && from[index] != '\0')
    {
        to[index] = from[index];
        index++;
    }
    to[index] = '\0';
}

/**
 * hcit_same_name() - Compare two controller names.
 * @device: a device name
 * @unit: its unit
 * @name: the name to compare with
 *
 * Return: TRUE when both name the same unit of the same device.
 */
static inline BOOL hcit_same_name(const char *device, ULONG unit, const struct HciTransportName *name)
{
    if (unit != name->unit)
    {
        return FALSE;
    }

    ULONG index = 0;

    while (index < HCIT_NAME_SIZE - 1 && device[index] != '\0' && device[index] == name->device[index])
    {
        index++;
    }

    return (BOOL)(index == HCIT_NAME_SIZE - 1 || device[index] == name->device[index]);
}

/**
 * hcit_registry() - Find the registry, creating it when it does not exist.
 * @SysBase: exec.library
 *
 * Needs nothing but exec, so it works before DOS.
 *
 * Return: the registry, NULL when there is no memory for it.
 */
static inline struct HciTransportRegistry *hcit_registry(struct ExecBase *SysBase)
{
    (void)SysBase; /* named even where the caller's exec inlines take the base from elsewhere */

    Forbid();
    struct HciTransportRegistry *registry = (struct HciTransportRegistry *)FindSemaphore((STRPTR)HCIT_REGISTRY_NAME);
    Permit();
    if (registry != NULL)
    {
        return registry;
    }

    struct HciTransportRegistry *created = AllocMem(sizeof(*created), MEMF_PUBLIC | MEMF_CLEAR);

    if (created == NULL)
    {
        return NULL;
    }
    for (ULONG index = 0; index < sizeof(HCIT_REGISTRY_NAME); index++)
    {
        created->name[index] = HCIT_REGISTRY_NAME[index];
    }
    created->entries.mlh_Head = (struct MinNode *)&created->entries.mlh_Tail;
    created->entries.mlh_TailPred = (struct MinNode *)&created->entries.mlh_Head;
    created->semaphore.ss_Link.ln_Name = created->name;

    Forbid();
    registry = (struct HciTransportRegistry *)FindSemaphore((STRPTR)HCIT_REGISTRY_NAME);
    if (registry == NULL)
    {
        AddSemaphore(&created->semaphore);
        registry = created;
        created = NULL;
    }
    Permit();

    if (created != NULL)
    {
        FreeMem(created, sizeof(*created));
    }

    return registry;
}

/**
 * hcit_registry_find() - Find a controller's entry. The semaphore is held.
 * @registry: the registry
 * @device: the device's name
 * @unit: the unit number
 *
 * Return: the entry, NULL when the controller is not listed.
 */
static inline struct HciTransportEntry *hcit_registry_find(struct HciTransportRegistry *registry, const char *device,
                                                           ULONG unit)
{
    for (struct MinNode *node = registry->entries.mlh_Head; node->mln_Succ != NULL; node = node->mln_Succ)
    {
        struct HciTransportEntry *entry = (struct HciTransportEntry *)node;

        if (hcit_same_name(device, unit, &entry->name))
        {
            return entry;
        }
    }

    return NULL;
}

/**
 * hcit_registry_add() - List a controller and tell the stack.
 * @SysBase: exec.library
 * @device: the transport device's name
 * @unit: the controller's unit number
 *
 * A transport calls this once the unit can be opened. Listing a controller
 * twice is harmless.
 *
 * Return: FALSE when there is no memory.
 */
static inline BOOL hcit_registry_add(struct ExecBase *SysBase, const char *device, ULONG unit)
{
    (void)SysBase; /* named even where the caller's exec inlines take the base from elsewhere */

    struct HciTransportRegistry *registry = hcit_registry(SysBase);
    struct HciTransportEntry *entry = AllocMem(sizeof(*entry), MEMF_PUBLIC | MEMF_CLEAR);

    if (registry == NULL || entry == NULL)
    {
        if (entry != NULL)
        {
            FreeMem(entry, sizeof(*entry));
        }
        return FALSE;
    }
    hcit_copy_name(entry->name.device, device);
    entry->name.unit = unit;

    ObtainSemaphore(&registry->semaphore);
    if (hcit_registry_find(registry, device, unit) == NULL)
    {
        AddTail((struct List *)&registry->entries, (struct Node *)&entry->node);
        entry = NULL;
    }
    if (registry->watcher != NULL)
    {
        Signal(registry->watcher, registry->watcherSignals);
    }
    ReleaseSemaphore(&registry->semaphore);

    if (entry != NULL)
    {
        FreeMem(entry, sizeof(*entry));
    }

    return TRUE;
}

/**
 * hcit_registry_remove() - Take a controller off the list.
 * @SysBase: exec.library
 * @device: the transport device's name
 * @unit: the controller's unit number
 *
 * A transport calls this when the controller goes. A stack that has the
 * unit open learns of it through HCITERR_GONE.
 */
static inline void hcit_registry_remove(struct ExecBase *SysBase, const char *device, ULONG unit)
{
    (void)SysBase; /* named even where the caller's exec inlines take the base from elsewhere */

    struct HciTransportRegistry *registry = hcit_registry(SysBase);

    if (registry == NULL)
    {
        return;
    }

    ObtainSemaphore(&registry->semaphore);
    struct HciTransportEntry *entry = hcit_registry_find(registry, device, unit);

    if (entry != NULL)
    {
        Remove((struct Node *)&entry->node);
    }
    ReleaseSemaphore(&registry->semaphore);

    if (entry != NULL)
    {
        FreeMem(entry, sizeof(*entry));
    }
}

/**
 * hcit_registry_watch() - Set or clear the task told about new controllers.
 * @SysBase: exec.library
 * @watcher: the stack's task, NULL to stop watching
 * @signals: the signal set it is told with
 *
 * There is one watcher. The stack sets it while it runs and clears it
 * before it ends.
 *
 * Return: FALSE when there is no registry and no memory for one.
 */
static inline BOOL hcit_registry_watch(struct ExecBase *SysBase, struct Task *watcher, ULONG signals)
{
    (void)SysBase; /* named even where the caller's exec inlines take the base from elsewhere */

    struct HciTransportRegistry *registry = hcit_registry(SysBase);

    if (registry == NULL)
    {
        return FALSE;
    }

    ObtainSemaphore(&registry->semaphore);
    registry->watcher = watcher;
    registry->watcherSignals = signals;
    ReleaseSemaphore(&registry->semaphore);

    return TRUE;
}

/**
 * hcit_registry_list() - Copy the listed controllers out.
 * @SysBase: exec.library
 * @names: where to copy them
 * @max: how many fit there
 *
 * Return: how many controllers are listed, which may be more than @max.
 */
static inline ULONG hcit_registry_list(struct ExecBase *SysBase, struct HciTransportName *names, ULONG max)
{
    (void)SysBase; /* named even where the caller's exec inlines take the base from elsewhere */

    struct HciTransportRegistry *registry = hcit_registry(SysBase);
    ULONG count = 0;

    if (registry == NULL)
    {
        return 0;
    }

    ObtainSemaphoreShared(&registry->semaphore);
    for (struct MinNode *node = registry->entries.mlh_Head; node->mln_Succ != NULL; node = node->mln_Succ)
    {
        if (count < max)
        {
            names[count] = ((struct HciTransportEntry *)node)->name;
        }
        count++;
    }
    ReleaseSemaphore(&registry->semaphore);

    return count;
}

#endif /* DEVICES_HCITRANSPORT_H */
