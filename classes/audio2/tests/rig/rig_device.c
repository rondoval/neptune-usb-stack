/*
 *----------------------------------------------------------------------------
 *              USBAudio2Test: the device
 *----------------------------------------------------------------------------
 * UNPLUG, CYCLE, FORCE, REPLUG, SUSPEND and POPUPS: what happens to the
 * device under the class. A hub's class can power-cycle one of its ports
 * (UCM_HubPowerCyclePort, as Neptune USB's notify window does): the device
 * behind it goes as if unplugged and comes back, so unplugging needs no
 * hands. Neptune suspends an idle device through psdSuspendDevice(), as its
 * idle sweep does. The pop-ups are the windows Neptune opens when a device
 * comes, goes or dies, set per stack in its global configuration.
 */

#include <libraries/neptune.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/neptune.h>

#define NEPTUNE_CLASS_BASE_NAME hubBase     /* the hub class a port method goes to */
#include <proto/neptune_class.h>

#include "rig.h"

#define RIG_POPUP_KINDS  3                  /* the device pop-ups: new, gone, death */
#define RIG_SUSPEND_DUMP "RAM:uac2/suspend.dump"
#define RIG_SUSPEND_HOLD 1                  /* s SUSPEND keeps the device suspended when HOLD is left out */

/* UNPLUG's and REPLUG's arguments: UNIT/N/A,WAIT/N */
struct RigUnitWaitArguments
{
    LONG *ruw_Unit;             /* the unit */
    LONG *ruw_Wait;             /* s to wait for it to go, and as long to come back */
};

/* CYCLE's arguments: VENDOR/A,PRODUCT/A,WAIT/N */
struct RigCycleArguments
{
    const char *rcy_Vendor;     /* the device's vendor ID, hex with 0x */
    const char *rcy_Product;    /* its product ID */
    LONG *rcy_Wait;             /* s to wait for it to go, and as long to come back */
};

/* FORCE's arguments: VENDOR/A,PRODUCT/A,INTERFACE/N,CLASS/K */
struct RigForceArguments
{
    const char *rfo_Vendor;     /* the device's vendor ID, hex with 0x */
    const char *rfo_Product;    /* its product ID */
    LONG *rfo_Interface;        /* the interface's number; 0 when left out */
    const char *rfo_Class;      /* the class to force, by its file name; left out: the forced binding is removed */
};

/* SUSPEND's arguments: UNIT/N/A,HOLD/N,TO/K */
struct RigSuspendArguments
{
    LONG *rsa_Unit;             /* the unit */
    LONG *rsa_Hold;             /* s the device stays suspended */
    const char *rsa_To;         /* the file the dump goes to */
};

/* POPUPS' arguments: NEW/N,GONE/N,DEATH/N */
struct RigPopupsArguments
{
    LONG *rpo_Kinds[RIG_POPUP_KINDS];   /* per pop-up in PopupTags' order, its setting, or NULL to keep it */
};

RIG_ARGUMENTS_FIT(struct RigUnitWaitArguments);
RIG_ARGUMENTS_FIT(struct RigCycleArguments);
RIG_ARGUMENTS_FIT(struct RigSuspendArguments);
RIG_ARGUMENTS_FIT(struct RigPopupsArguments);

/* What a wait on a device by its IDs asks about */
struct RigDeviceQuestion
{
    struct Library *rdq_Neptune;    /* neptune.library */
    ULONG rdq_Vendor;               /* the vendor ID */
    ULONG rdq_Product;              /* the product ID */
    BOOL rdq_Attached;              /* the answer waited for: TRUE for there, FALSE for gone */
};

/**
 * rigHubCycle() - Power-cycle a device's hub port through its hub's class, as
 * Neptune USB's notify window does: the device goes, as if unplugged, and
 * comes back.
 * @ps: neptune.library.
 * @device: the device (struct PsdDevice).
 *
 * Return: TRUE when the hub class took the method.
 */
static BOOL rigHubCycle(struct Library *ps, APTR device)
{
    APTR hub = NULL;
    IPTR port = 0;
    APTR hubClass = NULL;
    struct Library *hubBase = NULL;
    BOOL cycled = FALSE;

    psdGetAttrs(PGA_DEVICE, device, DA_HubDevice, &hub, DA_AtHubPortNumber, &port, TAG_END);
    if(hub)
    {
        psdGetAttrs(PGA_DEVICE, hub, DA_BindingClass, &hubClass, TAG_END);
    }
    if(hubClass)
    {
        psdGetAttrs(PGA_USBCLASS, hubClass, UCA_ClassBase, &hubBase, TAG_END);
    }
    if(hubBase && port)
    {
        IPTR cycle[] = { (IPTR) hub, port };

        cycled = usbDoMethodA(UCM_HubPowerCyclePort, cycle) ? TRUE : FALSE;
    }
    rigNumber("port", (LONG) port);
    return cycled;
}

/**
 * rigUnplug() - UNPLUG: power-cycle a unit's hub port, then wait for the unit
 * to go (its release waits for a program that holds a mode) and to come back
 * (test-strategy §9).
 * @open: neptune.library and the class.
 * @arguments: struct RigUnitWaitArguments.
 *
 * Return: PASS when it went and came back.
 */
LONG rigUnplug(const struct RigOpen *open, const void *arguments)
{
    const struct RigUnitWaitArguments *given = arguments;
    struct Library *ps = open->ro_Neptune;
    ULONG unit = (ULONG) *given->ruw_Unit;
    ULONG ticks = (ULONG) rigOptional(given->ruw_Wait, RIG_UNPLUG_WAIT) * RIG_TICKS;
    APTR device = rigUnitDevice(ps, open->ro_Class, unit);
    BOOL cycled = device && rigHubCycle(ps, device);
    LONG gone = cycled ? rigWaitBound(open->ro_Class, unit, FALSE, ticks) : -1;
    LONG back = (gone >= 0) ? rigWaitBound(open->ro_Class, unit, TRUE, ticks) : -1;

    rigNumber("unit", (LONG) unit);
    rigNumber("cycled", cycled ? 1 : 0);
    rigNumber("gone_ticks", gone);
    rigNumber("back_ticks", back);
    return (back >= 0) ? RIG_PASS : RIG_FAIL;
}

/**
 * rigAttached() - A wait's question: is a device with a vendor and product
 * ID attached, or gone, as wanted?
 * @context: struct RigDeviceQuestion.
 *
 * Return: TRUE when it is.
 */
static BOOL rigAttached(const void *context)
{
    const struct RigDeviceQuestion *question = context;
    struct Library *ps = question->rdq_Neptune;

    psdLockReadPBase();
    BOOL attached = psdFindDevice(NULL, DA_VendorID, question->rdq_Vendor, DA_ProductID, question->rdq_Product,
                                  TAG_END) ? TRUE : FALSE;

    psdUnlockPBase();
    return (attached == question->rdq_Attached) ? TRUE : FALSE;
}

/**
 * rigCycle() - CYCLE: power-cycle the hub port of the device with a vendor
 * and product ID, whatever binds to it, and wait for it to go and come back:
 * what a re-enumeration keeps, with this class loaded or not.
 * @open: neptune.library.
 * @arguments: struct RigCycleArguments.
 *
 * Return: PASS when it went and came back.
 */
LONG rigCycle(const struct RigOpen *open, const void *arguments)
{
    const struct RigCycleArguments *given = arguments;
    struct Library *ps = open->ro_Neptune;
    ULONG ticks = (ULONG) rigOptional(given->rcy_Wait, RIG_UNPLUG_WAIT) * RIG_TICKS;
    struct RigDeviceQuestion question =
    {
        .rdq_Neptune = ps,
        .rdq_Vendor = rigTextNumber(given->rcy_Vendor, 0),
        .rdq_Product = rigTextNumber(given->rcy_Product, 0),
    };

    psdLockReadPBase();
    APTR device = psdFindDevice(NULL, DA_VendorID, question.rdq_Vendor, DA_ProductID, question.rdq_Product, TAG_END);
    BOOL cycled = device && rigHubCycle(ps, device);

    psdUnlockPBase();
    question.rdq_Attached = FALSE;
    LONG gone = cycled ? rigWaitFor(rigAttached, &question, ticks) : -1;

    question.rdq_Attached = TRUE;
    LONG back = (gone >= 0) ? rigWaitFor(rigAttached, &question, ticks) : -1;

    rigNumber("cycled", cycled ? 1 : 0);
    rigNumber("gone_ticks", gone);
    rigNumber("back_ticks", back);
    return (back >= 0) ? RIG_PASS : RIG_FAIL;
}

/**
 * rigForce() - FORCE: set or remove the forced binding of one interface of
 * the device with a vendor and product ID, as the interface list of Neptune
 * USB's device window does. It is kept in the stack's configuration in
 * memory, not saved, and takes effect at the device's next class scan (CYCLE
 * brings one).
 * @open: neptune.library.
 * @arguments: struct RigForceArguments.
 *
 * Return: PASS when the stack stored it.
 */
LONG rigForce(const struct RigOpen *open, const void *arguments)
{
    const struct RigForceArguments *given = arguments;
    struct Library *ps = open->ro_Neptune;
    STRPTR deviceId = NULL;
    STRPTR interfaceId = NULL;

    psdLockReadPBase();
    APTR device = psdFindDevice(NULL, DA_VendorID, rigTextNumber(given->rfo_Vendor, 0),
                                DA_ProductID, rigTextNumber(given->rfo_Product, 0), TAG_END);
    APTR interface = device ? psdFindInterface(device, NULL, IFA_InterfaceNum, rigOptional(given->rfo_Interface, 0),
                                               IFA_AlternateNum, 0, TAG_END) : NULL;

    if(interface)
    {
        psdGetAttrs(PGA_DEVICE, device, DA_IDString, &deviceId, TAG_END);
        psdGetAttrs(PGA_INTERFACE, interface, IFA_IDString, &interfaceId, TAG_END);
    }
    BOOL stored = deviceId && interfaceId && psdSetForcedBinding((STRPTR) given->rfo_Class, deviceId, interfaceId);

    psdUnlockPBase();
    rigText("class", given->rfo_Class ? given->rfo_Class : "none");
    rigNumber("stored", stored ? 1 : 0);
    return stored ? RIG_PASS : RIG_FAIL;
}

/**
 * rigReplug() - REPLUG: wait for a unit to go and to come back, while the
 * user unplugs and plugs the device in (the hands tier).
 * @open: the class.
 * @arguments: struct RigUnitWaitArguments.
 *
 * Return: PASS when it went and came back.
 */
LONG rigReplug(const struct RigOpen *open, const void *arguments)
{
    const struct RigUnitWaitArguments *given = arguments;
    ULONG unit = (ULONG) *given->ruw_Unit;
    ULONG ticks = (ULONG) rigOptional(given->ruw_Wait, RIG_UNPLUG_WAIT) * RIG_TICKS;
    LONG gone = rigWaitBound(open->ro_Class, unit, FALSE, ticks);
    LONG back = (gone >= 0) ? rigWaitBound(open->ro_Class, unit, TRUE, ticks) : -1;

    rigNumber("unit", (LONG) unit);
    rigNumber("gone_ticks", gone);
    rigNumber("back_ticks", back);
    return (back >= 0) ? RIG_PASS : RIG_FAIL;
}

/**
 * rigSuspended() - Hold a suspended device, resume it, and give the class a
 * tick to write its controls back.
 * @ps: neptune.library.
 * @device: the device, suspended.
 * @seconds: how long it stays suspended.
 *
 * Return: TRUE when it resumed.
 */
static BOOL rigSuspended(struct Library *ps, APTR device, ULONG seconds)
{
    IPTR asleep = FALSE;

    Delay(seconds * RIG_TICKS);
    psdGetAttrs(PGA_DEVICE, device, DA_IsSuspended, &asleep, TAG_END);
    rigNumber("asleep", asleep ? 1 : 0);
    BOOL resumed = psdResumeDevice(device);

    rigNumber("resumed", resumed ? 1 : 0);
    Delay(RIG_TICKS);
    return resumed;
}

/**
 * rigSuspendDevice() - Ask Neptune to suspend a device, as its idle sweep
 * would; if it did, resume it a while later. Reports whether the device
 * can be suspended and whether it was.
 * @ps: neptune.library.
 * @device: the device.
 * @seconds: how long it stays suspended.
 *
 * Return: FALSE when it was suspended and didn't resume.
 */
static BOOL rigSuspendDevice(struct Library *ps, APTR device, ULONG seconds)
{
    IPTR can = FALSE;

    psdGetAttrs(PGA_DEVICE, device, DA_CanSuspend, &can, TAG_END);
    BOOL suspended = psdSuspendDevice(device);
    BOOL resumed = suspended ? rigSuspended(ps, device, seconds) : FALSE;

    rigNumber("cansuspend", can ? 1 : 0);
    rigNumber("suspended", suspended ? 1 : 0);
    return !suspended || resumed;
}

/**
 * rigSuspend() - SUSPEND: ask Neptune to suspend a unit's device, as its idle
 * sweep would; if it did, resume it a while later; then the class's dump
 * (test-strategy §9).
 * @open: neptune.library and the class.
 * @arguments: struct RigSuspendArguments.
 *
 * Return: PASS when the calls ran and a suspended device resumed; whether
 * it was suspended is the test's to judge.
 */
LONG rigSuspend(const struct RigOpen *open, const void *arguments)
{
    const struct RigSuspendArguments *given = arguments;
    struct Library *ps = open->ro_Neptune;
    ULONG unit = (ULONG) *given->rsa_Unit;
    APTR device = rigUnitDevice(ps, open->ro_Class, unit);
    BOOL kept = device && rigSuspendDevice(ps, device, (ULONG) rigOptional(given->rsa_Hold, RIG_SUSPEND_HOLD));

    rigNumber("unit", (LONG) unit);
    rigNumber("dumped", device ? rigDumpWrite(open->ro_Class, unit, 0, given->rsa_To ? given->rsa_To : RIG_SUSPEND_DUMP)
                               : -1);
    return !device ? RIG_ENVIRONMENT : kept ? RIG_PASS : RIG_FAIL;
}

/**
 * rigPopupSettings() - Report the rest of Neptune's pop-up settings: the
 * close delay, activation, to-front, and the two sounds.
 * @ps: neptune.library.
 * @config: its stack configuration, or NULL.
 */
static void rigPopupSettings(struct Library *ps, APTR config)
{
    IPTR delay = 0;
    IPTR activate = 0;
    IPTR front = 0;
    STRPTR inserted = NULL;
    STRPTR removed = NULL;

    if(!config)
    {
        return;
    }
    psdGetAttrs(PGA_STACKCFG, config, GCA_PopupCloseDelay, &delay, GCA_PopupActivateWin, &activate,
                GCA_PopupWinToFront, &front, GCA_InsertionSound, &inserted, GCA_RemovalSound, &removed, TAG_END);
    rigNumber("delay", (LONG) delay);
    rigNumber("activate", (LONG) activate);
    rigNumber("front", (LONG) front);
    rigText("inserted", inserted ? (const char *) inserted : "");
    rigText("removed", removed ? (const char *) removed : "");
}

/**
 * rigPopups() - POPUPS: report Neptune's device pop-up settings, then set
 * those given, in memory only: memory checks with and without the notifier's
 * windows.
 * @open: neptune.library.
 * @arguments: struct RigPopupsArguments.
 *
 * Return: PASS when Neptune gave its configuration.
 */
LONG rigPopups(const struct RigOpen *open, const void *arguments)
{
    static const ULONG PopupTags[RIG_POPUP_KINDS] = { GCA_PopupDeviceNew, GCA_PopupDeviceGone, GCA_PopupDeviceDeath };
    static const char *const PopupNames[RIG_POPUP_KINDS] = { "new", "gone", "death" };
    const struct RigPopupsArguments *given = arguments;
    struct Library *ps = open->ro_Neptune;
    APTR config = NULL;

    psdGetAttrs(PGA_STACK, NULL, PA_GlobalConfig, &config, TAG_END);
    rigPopupSettings(ps, config);
    for(ULONG i = 0; config && (i < RIG_POPUP_KINDS); i++)
    {
        IPTR value = 0;

        psdGetAttrs(PGA_STACKCFG, config, PopupTags[i], &value, TAG_END);
        rigNumber(PopupNames[i], (LONG) value);
        if(given->rpo_Kinds[i])
        {
            psdSetAttrs(PGA_STACKCFG, config, PopupTags[i], (IPTR) *given->rpo_Kinds[i], TAG_END);
        }
    }
    return config ? RIG_PASS : RIG_FAIL;
}
