/*
 *----------------------------------------------------------------------------
 *                         bthci class for Neptune
 *----------------------------------------------------------------------------
 * Bluetooth controllers on USB as units of bthci.device, an HCI transport
 * (devices/hcitransport.h). A host stack finds the units in the transport
 * registry and exchanges whole HCI packets with CMD_READ and CMD_WRITE.
 *
 * Each binding runs a task that owns the four pipes: commands go to the
 * default control pipe, ACL data to and from the bulk pipes, events come
 * from the interrupt pipe. Reception never depends on a read being queued:
 * packets are put together from the transfers (hci_frame.c) into a ring
 * (hci_ring.c) and reads are served from it. Every completion arms its
 * pipe again, errors included; after too many failures in a row the
 * controller is reported gone.
 *
 * Suspend: the class never lets Neptune suspend a controller, and always
 * takes a resume.
 *
 * The class is in layers, each file calling only the ones below it:
 *
 *   bthci.class.c   Neptune's side: the library, binding and release, attributes, methods
 *   hci_unit.c      a binding's task: set-up, the loop, tear-down, the requests dispatched
 *   hci_pipes.c     USB: the IN pipes armed, packets received, the send queues sent, failures
 *   hci_requests.c  the stack's requests: parked, replied, writes queued, reads served
 *   hci_frame.c     pure: HCI packets put together from USB transfers
 *   hci_ring.c      pure: the ring of received packets
 *
 * dev.c is bthci.device's vectors.
 */

#include "common.h"

#include "bthci.h"
#include "hci_unit.h"

/* Exec comes from the class base or the unit, as a local SysBase */
#undef EXEC_BASE_NAME
#define EXEC_BASE_NAME SysBase

#define HCI_UTILITY_VERSION  39
#define HCI_VENDOR_CLASSCODE 0xFF

static const char hciDescription[] = "Bluetooth controllers for a host stack, as " HCI_DEVICE_NAME;

/*
 * The USB vendor IDs under which controllers with the vendor class code are
 * sold: Broadcom's own and those of the makers that use its chips.
 */
static const UWORD hciVendorClassIds[] =
{
    0x0489, /* Foxconn / Hon Hai */
    0x04CA, /* Lite-On */
    0x050D, /* Belkin */
    0x05AC, /* Apple */
    0x0930, /* Toshiba */
    0x0A5C, /* Broadcom */
    0x0B05, /* ASUS */
    0x0BB4, /* HTC */
    0x105B, /* Foxconn International */
    0x13D3, /* IMC Networks */
    0x413C  /* Dell */
};

#define HCI_VENDOR_CLASS_IDS (sizeof(hciVendorClassIds) / sizeof(hciVendorClassIds[0]))

/**
 * libInit() - Set the class base up and make bthci.device.
 * @base: the base, cleared by MakeLibrary().
 *
 * Return: FALSE if another USB stack provides the device already, or
 * without utility.library or memory.
 */
int libInit(struct NepHciBase *base)
{
    struct ExecBase *SysBase = HCI_ABS_EXEC_BASE;

    if(nDevNameTaken(HCI_DEVICE_NAME))
    {
        return FALSE;
    }
    base->nh_SysBase = SysBase;
    InitSemaphore(&base->nh_Lock);
    base->nh_UtilityBase = OpenLibrary("utility.library", HCI_UTILITY_VERSION);
    base->nh_Device = base->nh_UtilityBase ? hciDeviceMake(base) : NULL;
    if(!base->nh_Device)
    {
        CloseLibrary(base->nh_UtilityBase);
        return FALSE;
    }
    return TRUE;
}

/**
 * libExpunge() - Let the class go, unless a unit still exists or a program has the device open.
 * @base: the base.
 *
 * Return: FALSE while the class cannot go.
 */
int libExpunge(struct NepHciBase *base)
{
    struct ExecBase *SysBase = base->nh_SysBase;

    for(ULONG number = 0; number < HCI_UNITS; number++)
    {
        if(base->nh_Units[number])
        {
            return FALSE;
        }
    }
    if(!hciDeviceRemove(base))
    {
        return FALSE;
    }
    CloseLibrary(base->nh_UtilityBase);
    return TRUE;
}

/**
 * hciUnitNumber() - Take the lowest free unit number for a unit.
 * @base: the class base, its semaphore held.
 * @unit: the unit.
 *
 * Return: the number, or HCI_NO_UNIT when all are taken.
 */
static ULONG hciUnitNumber(struct NepHciBase *base, struct NepHciUnit *unit)
{
    for(ULONG number = 0; number < HCI_UNITS; number++)
    {
        if(!base->nh_Units[number])
        {
            base->nh_Units[number] = unit;
            return number;
        }
    }
    return HCI_NO_UNIT;
}

/**
 * hciUnitMake() - A new unit for an HCI interface, filled in from its device; not yet numbered.
 * @base: the class base.
 * @interface: the interface (struct PsdInterface).
 * @ps: neptune.library.
 *
 * Return: the unit, or NULL without memory.
 */
static struct NepHciUnit *hciUnitMake(struct NepHciBase *base, APTR interface, struct Library *ps)
{
    struct ExecBase *SysBase = base->nh_SysBase;
    struct NepHciUnit *unit = AllocVec(sizeof(*unit), MEMF_PUBLIC | MEMF_CLEAR);
    APTR config = NULL;
    IPTR vendor = 0;
    IPTR product = 0;
    IPTR release = 0;

    if(!unit)
    {
        return NULL;
    }
    psdGetAttrs(PGA_INTERFACE, interface, IFA_Config, &config, TAG_END);
    psdGetAttrs(PGA_CONFIG, config, CA_Device, &unit->hu_Device, TAG_END);
    psdGetAttrs(PGA_DEVICE, unit->hu_Device,
                DA_VendorID, &vendor,
                DA_ProductID, &product,
                DA_Version, &release,
                TAG_END);
    unit->hu_Base = base;
    unit->hu_SysBase = SysBase;
    unit->hu_Interface = interface;
    unit->hu_Vendor = (UWORD) vendor;
    unit->hu_Product = (UWORD) product;
    unit->hu_Release = (UWORD) release;
    NewList(&unit->hu_Reads);
    NewList(&unit->hu_Writes);
    NewList(&unit->hu_Unit.unit_MsgPort.mp_MsgList);
    return unit;
}

/**
 * usbForceInterfaceBinding() - Bind an HCI interface: make its unit and start its task.
 * @base: the class base.
 * @interface: the interface (struct PsdInterface).
 *
 * Return: the unit, or NULL when the bind declined.
 */
static struct NepHciUnit *usbForceInterfaceBinding(struct NepHciBase *base, APTR interface)
{
    struct ExecBase *SysBase = base->nh_SysBase;
    struct Library *ps = OpenLibrary(NEPTUNENAME, NEPTUNE_LIB_MIN_VERSION);
    struct NepHciUnit *unit = ps ? hciUnitMake(base, interface, ps) : NULL;
    STRPTR name = NULL;

    if(!unit)
    {
        CloseLibrary(ps);
        return NULL;
    }
    psdGetAttrs(PGA_DEVICE, unit->hu_Device, DA_ProductName, &name, TAG_END);

    /* the lowest free unit number */
    ObtainSemaphore(&base->nh_Lock);
    unit->hu_Number = hciUnitNumber(base, unit);
    ReleaseSemaphore(&base->nh_Lock);
    LONG number = (LONG) unit->hu_Number;

    if(unit->hu_Number == HCI_NO_UNIT)
    {
        psdAddErrorMsg(RETURN_WARN, (STRPTR) CLASS_NAME,
                       (STRPTR) "%s not bound: all %ld units are taken.",
                       name, (LONG) HCI_UNITS);
        FreeVec(unit);
        CloseLibrary(ps);
        return NULL;
    }

    /* the unit's task: it sets the unit up and lists it for the stacks */
    psdSafeRawDoFmt(unit->hu_TaskName, sizeof(unit->hu_TaskName), (STRPTR) CLASS_NAME "<%ld>", number);
    if(clsTaskStart(&unit->hu_Task, SysBase, ps, unit->hu_TaskName, hciUnitTask, unit))
    {
        psdAddErrorMsg(RETURN_OK, (STRPTR) CLASS_NAME, NEP_BOUND_TXT,
                       name, (STRPTR) HCI_DEVICE_NAME, number);
        CloseLibrary(ps);
        return unit;
    }

    /* the task could not start or set the unit up, and is gone: so is the unit */
    ObtainSemaphore(&base->nh_Lock);
    base->nh_Units[unit->hu_Number] = NULL;
    ReleaseSemaphore(&base->nh_Lock);
    FreeVec(unit);
    CloseLibrary(ps);
    return NULL;
}

/**
 * hciVendorClassKnown() - Whether a vendor's controllers use the vendor class code.
 * @vendor: the device's USB vendor ID.
 *
 * Return: TRUE for a vendor in hciVendorClassIds.
 */
static BOOL hciVendorClassKnown(IPTR vendor)
{
    for(ULONG index = 0; index < HCI_VENDOR_CLASS_IDS; index++)
    {
        if(hciVendorClassIds[index] == vendor)
        {
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * usbAttemptInterfaceBinding() - Bind an interface if it is a Bluetooth controller's HCI interface.
 * @base: the class base.
 * @interface: the interface offered (struct PsdInterface).
 *
 * The Bluetooth class codes, or the vendor class code with the same
 * subclass and protocol, as Broadcom's controllers have under Broadcom's
 * vendor ID and under the ID of whoever sells them (an ASUS USB-BT400 is
 * 0B05:17CB); and the interface must have its three endpoints.
 *
 * Under the vendor class code, the subclass and protocol mean what each
 * vendor chose, and adapters of other kinds can have the same endpoints. So
 * that code is taken only from the vendors in hciVendorClassIds; the user
 * can force the class on a controller of another one.
 *
 * Return: the unit, or NULL when the interface is not ours or the bind declined.
 */
static struct NepHciUnit *usbAttemptInterfaceBinding(struct NepHciBase *base, APTR interface)
{
    struct ExecBase *SysBase = base->nh_SysBase;
    struct Library *ps = OpenLibrary(NEPTUNENAME, NEPTUNE_LIB_MIN_VERSION);
    APTR config = NULL;
    APTR device = NULL;
    IPTR code = 0;
    IPTR subclass = 0;
    IPTR protocol = 0;
    IPTR vendor = 0;

    if(!ps)
    {
        return NULL;
    }
    psdGetAttrs(PGA_INTERFACE, interface, IFA_Class, &code, IFA_SubClass, &subclass, IFA_Protocol, &protocol,
                IFA_Config, &config, TAG_END);
    psdGetAttrs(PGA_CONFIG, config, CA_Device, &device, TAG_END);
    psdGetAttrs(PGA_DEVICE, device, DA_VendorID, &vendor, TAG_END);
    /* the Bluetooth class code, or the vendor code in its place from a vendor known to use it */
    BOOL hciClass = code == BLUETOOTH_CLASSCODE ||
                    (code == HCI_VENDOR_CLASSCODE && hciVendorClassKnown(vendor));
    /* the HCI interface: the RF controller's programming interface */
    BOOL hciInterface = hciClass &&
                        subclass == BLUETOOTH_RF_SUBCLASS &&
                        protocol == BLUETOOTH_PROTO_PRG;
    /* with the three endpoints the class drives: ACL in, ACL out, events */
    BOOL ours = hciInterface &&
                psdFindEndpoint(interface, NULL, EA_IsIn, TRUE, EA_TransferType, USEAF_BULK, TAG_END) &&
                psdFindEndpoint(interface, NULL, EA_IsIn, FALSE, EA_TransferType, USEAF_BULK, TAG_END) &&
                psdFindEndpoint(interface, NULL, EA_IsIn, TRUE, EA_TransferType, USEAF_INTERRUPT, TAG_END);

    CloseLibrary(ps);
    return ours ? usbForceInterfaceBinding(base, interface) : NULL;
}

/**
 * usbReleaseInterfaceBinding() - Release a unit: its task is stopped and waited for.
 * @base: the class base.
 * @unit: the unit.
 *
 * A unit a stack still has open stays, gone, until the stack closes it.
 */
static void usbReleaseInterfaceBinding(struct NepHciBase *base, struct NepHciUnit *unit)
{
    struct ExecBase *SysBase = base->nh_SysBase;
    struct Library *ps = OpenLibrary(NEPTUNENAME, NEPTUNE_LIB_MIN_VERSION);
    STRPTR name = NULL;

    clsTaskStop(&unit->hu_Task, ps);
    if(ps)
    {
        psdGetAttrs(PGA_DEVICE, unit->hu_Device, DA_ProductName, &name, TAG_END);
        psdAddErrorMsg(RETURN_OK, (STRPTR) CLASS_NAME, NEP_RELEASED_TXT, name);
        CloseLibrary(ps);
    }
    ObtainSemaphore(&base->nh_Lock);
    unit->hu_Bound = FALSE;
    if(!unit->hu_Unit.unit_OpenCnt)
    {
        base->nh_Units[unit->hu_Number] = NULL;
        hciUnitFree(unit);
    }
    ReleaseSemaphore(&base->nh_Lock);
}

/**
 * hciAnswer() - Answer one tag of a query, if it was asked.
 * @base: the class base.
 * @tags: the query.
 * @tag: the tag.
 * @value: its answer.
 *
 * Return: 1 if the tag was asked, else 0.
 */
static LONG hciAnswer(struct NepHciBase *base, struct TagItem *tags, ULONG tag, IPTR value)
{
    struct Library *UtilityBase = base->nh_UtilityBase;
    struct TagItem *item = FindTagItem(tag, tags);

    if(!item)
    {
        return 0;
    }
    *((IPTR *) item->ti_Data) = value;
    return 1;
}

/**
 * usbGetAttrsA() - Answer a class or binding query.
 * @type: UGA_CLASS or UGA_BINDING (D0).
 * @usbstruct: the binding, for UGA_BINDING (A0).
 * @tags: the query (A1).
 * @base: the class base (A6).
 *
 * Return: the tags answered.
 */
LONG usbGetAttrsA(ULONG type asm("d0"), APTR usbstruct asm("a0"), struct TagItem *tags asm("a1"),
                  struct NepHciBase *base asm("a6"))
{
    (void) usbstruct;
    if(type == UGA_BINDING)
    {
        return hciAnswer(base, tags, UCBA_UsingDefaultCfg, TRUE);
    }
    if(type != UGA_CLASS)
    {
        return 0;
    }
    return hciAnswer(base, tags, UCCA_Priority, 0) +
           hciAnswer(base, tags, UCCA_Description, (IPTR) hciDescription) +
           hciAnswer(base, tags, UCCA_HasClassCfgGUI, FALSE) +
           hciAnswer(base, tags, UCCA_HasBindingCfgGUI, FALSE) +
           hciAnswer(base, tags, UCCA_AfterDOSRestart, FALSE) +
           hciAnswer(base, tags, UCCA_SupportsSuspend, TRUE) +
           hciAnswer(base, tags, UCCA_UsingDefaultCfg, TRUE);
}

/**
 * usbSetAttrsA() - Nothing of the class can be set.
 * @type: unused (D0).
 * @usbstruct: unused (A0).
 * @tags: unused (A1).
 * @base: the class base (A6).
 *
 * Return: 0.
 */
LONG usbSetAttrsA(ULONG type asm("d0"), APTR usbstruct asm("a0"), struct TagItem *tags asm("a1"),
                  struct NepHciBase *base asm("a6"))
{
    (void) type;
    (void) usbstruct;
    (void) tags;
    (void) base;
    return 0;
}

/**
 * usbDoMethodA() - The class's methods: bind, release, and the answers to
 * suspend and resume.
 * @methodid: the method (D0).
 * @methoddata: its arguments (A1).
 * @base: the class base (A6).
 *
 * A controller is never suspended, open or not: some lose their loaded
 * firmware across a suspend and come back dead (seen on a Realtek
 * RTL8761B, which stops answering and sends a crash dump). A resume is
 * always taken: a class that refuses one loses its binding.
 *
 * Return: by method; 0 for one the class does not have.
 */
LONG usbDoMethodA(ULONG methodid asm("d0"), IPTR *methoddata asm("a1"), struct NepHciBase *base asm("a6"))
{
    switch(methodid)
    {
        case UCM_AttemptInterfaceBinding:
            return (LONG) usbAttemptInterfaceBinding(base, (APTR) methoddata[0]);

        case UCM_ForceInterfaceBinding:
            return (LONG) usbForceInterfaceBinding(base, (APTR) methoddata[0]);

        case UCM_ReleaseInterfaceBinding:
            usbReleaseInterfaceBinding(base, (struct NepHciUnit *) methoddata[0]);
            return TRUE;

        case UCM_AttemptSuspendDevice:
            return FALSE;

        case UCM_AttemptResumeDevice:
            return TRUE;

        default:
            return 0;
    }
}
