/*
 *----------------------------------------------------------------------------
 *              hub suite: the link runner
 *----------------------------------------------------------------------------
 * Drives how hubss.usbclass recovers a port whose SuperSpeed link failed:
 * nFollowLink() and what it calls down to the warm reset and the
 * enumeration, built out of hubss.class.c by clstest.whitebox. The runner
 * plays port 1 of the hub, the device on it, and the hub task's part: it takes
 * each change the hub reports, and sets up a device that has connected.
 *
 * The port's link fails again a moment after each reset, as with a bad
 * cable, until the script's "mend": the hub reports that as a new change.
 *
 * Script, one command a line, the words in hex:
 *   broken <status> <change>  what the port reads when its link has failed,
 *                             and what the hub then reports as changed
 *   mend <n>                  the n-th reset from here brings the link up,
 *                             with a device; the link stays up
 *   device                    a device is set up at the port
 *   report <status> <change>  the port is now like this; the hub reports it,
 *                             and each change that comes of it, until the
 *                             port is quiet or MAX_REPORTS were taken
 * Lines: "warm-reset" and "reset" for the class's resets; "device set up" and
 * "device freed"; "quiet" when the port is, "busy" after MAX_REPORTS; the
 * models' "log", "delay" and "fault" lines; "end" when the script is over.
 */

#include "whitebox_folds.h"

#include "hubss.class.h"
#include <devices/usb_hub.h>

#include <stdio.h>
#include <string.h>

#define PORT 1

/* the reports after which a port that never gets quiet is given up */
#define MAX_REPORTS 50

/* wPortStatus of a port with an enabled device, its link in U0 */
#define WORKING (UPSF_PORT_CONNECTION|UPSF_PORT_ENABLE|UPSF_SS_PORT_POWER)

LONG nTakePortChange(struct NepClassHubSS *nch, UWORD port, struct UsbPortStatus *uhps);
BOOL nFollowLink(struct NepClassHubSS *nch, UWORD port, struct UsbPortStatus *uhps);
struct PsdDevice *nConfigurePort(struct NepClassHubSS *nch, UWORD port);

LONG linkSetAttrs(ULONG type, APTR psdstruct, Tag tag1, ...);
LONG linkGetAttrs(ULONG type, APTR psdstruct, Tag tag1, ...);
void nNotifyPeerTwinEvict(struct NepClassHubSS *nch, UWORD port);

/**
 * struct LinkPort - The port the runner plays.
 * @now:      what it reads now
 * @broken:   what it reads when its link has failed, and the changes of that
 * @mend:     the resets until the link comes up; 0 for never
 * @relapses: TRUE after a reset that did not help: the link is about to fail
 */
struct LinkPort
{
    struct UsbPortStatus now;
    struct UsbPortStatus broken;
    unsigned int         mend;
    BOOL                 relapses;
};

static struct LinkPort port;
static struct PsdDevice device;
static BOOL deviceMade;
static struct PsdDevice *downstream[PORT];
static struct NepClassHubSS binding;

/**
 * linkSetAttrs() - psdSetAttrs() of the device: nothing the runner looks at.
 * @type:      PGA_DEVICE; any other is a fault
 * @psdstruct: the device
 * @tag1:      ignored
 *
 * Return: 0
 */
LONG linkSetAttrs(ULONG type, APTR psdstruct, Tag tag1, ...)
{
    (void) tag1;
    if((type != PGA_DEVICE) || (psdstruct != &device) || !deviceMade)
    {
        wbFault("psdSetAttrs(%u) of something else than the device", type);
    }
    return 0;
}

/**
 * linkGetAttrs() - psdGetAttrs() of the device: it has no name.
 * @type:      PGA_DEVICE; any other is a fault
 * @psdstruct: the device
 * @tag1:      ignored
 *
 * Return: 0
 */
LONG linkGetAttrs(ULONG type, APTR psdstruct, Tag tag1, ...)
{
    return linkSetAttrs(type, psdstruct, tag1);
}

/**
 * psdAllocDevice() - Make the device.
 * @phw: ignored
 *
 * Return: the device
 */
APTR psdAllocDevice(APTR phw)
{
    (void) phw;
    if(deviceMade)
    {
        wbFault("a second device at the port");
    }
    deviceMade = TRUE;
    return &device;
}

/**
 * psdFreeDevice() - Free the device.
 * @pd: the device
 */
VOID psdFreeDevice(APTR pd)
{
    if((pd != &device) || !deviceMade)
    {
        wbFault("psdFreeDevice() of no device");
    }
    deviceMade = FALSE;
    wbOut("device freed");
}

/**
 * psdEnumerateDevice() - Set the device up, which works once its link does.
 * @pp: its control pipe
 *
 * Return: the device, or NULL
 */
APTR psdEnumerateDevice(APTR pp)
{
    (void) pp;
    if(port.now.wPortStatus != WORKING)
    {
        return NULL;
    }
    wbOut("device set up");
    return &device;
}

/**
 * psdLockWriteDevice() - Lock the device: there is one task.
 * @pd: ignored
 */
VOID psdLockWriteDevice(APTR pd)
{
    (void) pd;
}

/**
 * psdUnlockDevice() - Unlock the device.
 * @pd: ignored
 */
VOID psdUnlockDevice(APTR pd)
{
    (void) pd;
}

/**
 * psdSendEvent() - Tell the rest of the stack: nobody listens.
 * @ehmt:   ignored
 * @param1: ignored
 * @param2: ignored
 */
VOID psdSendEvent(ULONG ehmt, APTR param1, APTR param2)
{
    (void) ehmt;
    (void) param1;
    (void) param2;
}

/**
 * psdClassScan() - Look for classes: there are none.
 */
VOID psdClassScan(void)
{
}

/**
 * nNotifyPeerTwinEvict() - Tell the hub's USB 2.0 half: it has none.
 * @nch:  ignored
 * @num:  ignored
 */
void nNotifyPeerTwinEvict(struct NepClassHubSS *nch, UWORD num)
{
    (void) nch;
    (void) num;
}

/**
 * resetPort() - Reset the port: its link comes up if the script says so, else it will fail again.
 * @feature: UFS_BH_PORT_RESET or UFS_PORT_RESET
 */
static void resetPort(UWORD feature)
{
    BOOL warm = (feature == UFS_BH_PORT_RESET);

    wbOut(warm ? "warm-reset" : "reset");
    port.now.wPortChange |= warm ? UPCF_C_BH_PORT_RESET : UPCF_C_PORT_RESET;
    if(port.now.wPortStatus == WORKING)
    {
        return;
    }
    if(port.mend && !--port.mend)
    {
        port.now.wPortStatus = WORKING;
        port.now.wPortChange |= UPCF_C_PORT_CONNECTION;
        port.relapses = FALSE;
        return;
    }
    port.now.wPortStatus = port.broken.wPortStatus;
    port.relapses = TRUE;
}

/**
 * clearChange() - Clear the change bit of a UFS_C_ feature.
 * @feature: the feature
 */
static void clearChange(UWORD feature)
{
    static const struct { UWORD feature; UWORD change; } changes[] =
    {
        { UFS_C_PORT_CONNECTION,   UPCF_C_PORT_CONNECTION },
        { UFS_C_PORT_OVER_CURRENT, UPCF_C_PORT_OVER_CURRENT },
        { UFS_C_PORT_RESET,        UPCF_C_PORT_RESET },
        { UFS_C_BH_PORT_RESET,     UPCF_C_BH_PORT_RESET },
        { UFS_C_PORT_LINK_STATE,   UPCF_C_PORT_LINK_STATE },
        { UFS_C_PORT_CONFIG_ERROR, UPCF_C_PORT_CONFIG_ERROR },
    };

    for(ULONG at = 0; at < sizeof(changes) / sizeof(changes[0]); at++)
    {
        if(changes[at].feature == feature)
        {
            port.now.wPortChange &= ~changes[at].change;
            return;
        }
    }
    wbFault("CLEAR_FEATURE %u is not played", feature);
}

/**
 * onSent() - The hub's side of a request the class sends.
 * @pp: the control pipe
 */
static void onSent(struct PsdPipe *pp)
{
    struct WbPipe *pipe = (struct WbPipe *) pp;
    const struct UsbSetupData *setup = &pipe->wp_Setup;

    if(setup->wIndex != PORT)
    {
        wbFault("a request to port %u", setup->wIndex);
    }
    switch(setup->bRequest)
    {
        case USR_GET_STATUS:    /* the host has the wire's byte order */
            wbPipeDeliver(pipe, (const UBYTE *) &port.now, sizeof(port.now));
            return;
        case USR_SET_FEATURE:
            resetPort(setup->wValue);
            break;
        case USR_CLEAR_FEATURE:
            clearChange(setup->wValue);
            break;
        default:
            wbFault("request %u is not played", setup->bRequest);
    }
    wbPipeComplete(pipe, 0);
}

/**
 * takeReport() - The hub task's part for one report of the port.
 *
 * As nHubssTask() does, a device that connected is set up after the link was looked at.
 */
static void takeReport(void)
{
    struct UsbPortStatus uhps = { 0, 0 };

    nTakePortChange(&binding, PORT, &uhps);
    nFollowLink(&binding, PORT, &uhps);
    if((uhps.wPortChange & UPCF_C_PORT_CONNECTION) && (uhps.wPortStatus & UPSF_PORT_CONNECTION) &&
       !downstream[PORT-1])
    {
        downstream[PORT-1] = nConfigurePort(&binding, PORT);
    }
}

/**
 * report() - Have the class take what the hub reports until the port is quiet.
 */
static void report(void)
{
    for(ULONG reports = 0; reports < MAX_REPORTS; reports++)
    {
        if(!port.now.wPortChange)
        {
            wbOut("quiet");
            return;
        }
        takeReport();
        if(port.relapses)
        {
            port.relapses = FALSE;
            port.now.wPortChange |= port.broken.wPortChange;
        }
    }
    wbOut("busy");
}

/**
 * play() - Play one script line.
 * @line: the line, its newline taken off
 *
 * Return: FALSE for a line that is not a command
 */
static BOOL play(const char *line)
{
    unsigned int status;
    unsigned int change;

    if(sscanf(line, "broken %x %x", &status, &change) == 2)
    {
        port.broken.wPortStatus = status;
        port.broken.wPortChange = change;
        return TRUE;
    }
    if(sscanf(line, "report %x %x", &status, &change) == 2)
    {
        port.now.wPortStatus = status;
        port.now.wPortChange = change;
        report();
        return TRUE;
    }
    if(!strcmp(line, "device"))
    {
        downstream[PORT-1] = psdAllocDevice(NULL);
        return TRUE;
    }
    return sscanf(line, "mend %u", &port.mend) == 1;
}

/**
 * main() - Play the script on stdin against the class's folds.
 *
 * Return: 0 when the script ran to its end, 1 at a line that is not a command
 */
int main(void)
{
    static const struct WbHooks hooks = { .wh_Sent = onSent };
    char line[256];

    wbSetHooks(&hooks);
    binding.nch_NumPorts = PORT;
    binding.nch_IsRootHub = TRUE;
    binding.nch_Downstream = downstream;
    binding.nch_TaskMsgPort = CreateMsgPort();
    binding.nch_EP0Pipe = psdAllocPipe(NULL, binding.nch_TaskMsgPort, NULL);
    while(fgets(line, sizeof(line), stdin))
    {
        line[strcspn(line, "\n")] = 0;
        if(!play(line))
        {
            fprintf(stderr, "not a command: %s\n", line);
            return 1;
        }
    }
    psdFreePipe(binding.nch_EP0Pipe);
    DeleteMsgPort(binding.nch_TaskMsgPort);
    wbCheckReleased();
    wbOut("end");
    return 0;
}
