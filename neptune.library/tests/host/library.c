/*
 *----------------------------------------------------------------------------
 *              neptune.library suite: the library around the class scan
 *----------------------------------------------------------------------------
 * The library functions the scan's folds call, played for one device: its
 * locks counted, its control pipe answering SET_CONFIGURATION, SET_INTERFACE
 * and GET_INTERFACE as the script's device does, its error messages printed.
 *
 * Lines: "setcfg <n>" for a configuration set, "setif <interface> <alt>" for
 * an alternate switched to, either with " refused" when the device refuses
 * it, and "error <level> <text>" for an error message.
 */

#include "scan.h"

#include <stdarg.h>

/* the error messages' longest line */
#define MESSAGE_SIZE 256

const char libname[] = "neptune.library";

static LONG deviceLocks;
static LONG baseLocks;
/* link power management taken off for an endpoint change, and not set up again yet */
static LONG linkPowerOffs;
static struct PsdPipe *openPipe;
static UWORD setupRequest;
static UWORD setupValue;
static UWORD setupIndex;
static ULONG pipeActual;
static UBYTE alternates[SCAN_MAX_IFNUM];

/**
 * setInterfaceEndpoints() - The backend's endpoint change before a SET_INTERFACE: nothing to do.
 * @ps: library base
 * @pp: the control pipe
 * @curif: the active setting
 * @pif: the one switched to
 *
 * Return: 0, done
 */
static LONG setInterfaceEndpoints(struct PsdBase *ps, struct PsdPipe *pp, struct PsdInterface *curif,
                                  struct PsdInterface *pif)
{
    (void) ps;
    (void) pp;
    (void) curif;
    (void) pif;
    return 0;
}

static const struct PsdHCDOps hcdOps =
{
    .hop_SetInterface = setInterfaceEndpoints
};

static struct PsdHardware hardware =
{
    .phw_HCDOps = &hcdOps
};

/**
 * unlock() - Give back one hold of a lock, or print a fault if none is held.
 * @holds: the lock's hold count
 * @name: the lock's name, for the fault
 */
static void unlock(LONG *holds, const char *name)
{
    if(*holds <= 0)
    {
        wbFault("%s unlocked without a lock", name);
        return;
    }
    (*holds)--;
}

/**
 * hostFormat() - An Exec format as the host's printf takes it: without the 'l' of %ld, %lx and %lu.
 * @out: where it goes
 * @size: @out's size
 * @format: the Exec format
 *
 * The library's messages pass LONG and ULONG, 32 bits on the host as on the
 * 68k, where the host's long is wider.
 */
static void hostFormat(char *out, size_t size, const char *format)
{
    BOOL conversion = FALSE;
    size_t used = 0;

    for(; *format && used + 1 < size; format++)
    {
        if(conversion && *format == 'l')
        {
            continue;
        }
        if(*format == '%')
        {
            conversion = !conversion;
        }
        else if(conversion && strchr("diouxXcsp", *format))
        {
            conversion = FALSE;
        }
        out[used++] = *format;
    }
    out[used] = '\0';
}

/**
 * printMessage() - Print an error message of the library's.
 * @level: its RETURN_* level
 * @format: its Exec format
 * @args: its arguments
 */
static void printMessage(UWORD level, const char *format, va_list args)
{
    char hostfmt[MESSAGE_SIZE];
    char text[MESSAGE_SIZE];

    hostFormat(hostfmt, sizeof(hostfmt), format);
    vsnprintf(text, sizeof(text), hostfmt, args);
    wbOut("error %u %s", level, text);
}

/**
 * psdLockReadPBase() - Read-lock the library's lists.
 * @ps: library base
 */
VOID (psdLockReadPBase)(struct PsdBase *ps)
{
    (void) ps;
    baseLocks++;
}

/**
 * psdUnlockPBase() - Give back the lock on the library's lists.
 * @ps: library base
 */
VOID (psdUnlockPBase)(struct PsdBase *ps)
{
    (void) ps;
    unlock(&baseLocks, "PBase");
}

/**
 * psdLockWriteDevice() - Write-lock the device.
 * @pd: the device
 * @ps: library base
 */
VOID (psdLockWriteDevice)(APTR pd, struct PsdBase *ps)
{
    (void) ps;
    if(pd != world.sw_Device)
    {
        wbFault("a lock on another device");
    }
    deviceLocks++;
}

/**
 * psdUnlockDevice() - Give back a lock on the device.
 * @pd: the device
 * @ps: library base
 */
VOID (psdUnlockDevice)(APTR pd, struct PsdBase *ps)
{
    (void) pd;
    (void) ps;
    unlock(&deviceLocks, "device");
}

/**
 * pLockListedDevice() - Write-lock the device, which is always listed here.
 * @ps: library base
 * @pd: the device
 *
 * Return: TRUE, the lock held
 */
BOOL pLockListedDevice(struct PsdBase *ps, struct PsdDevice *pd)
{
    psdLockWriteDevice(pd);
    return TRUE;
}

/**
 * pIsDeviceStillValid() - Test whether the device is still in the device list: always.
 * @ps: library base
 * @pd: the device
 *
 * Return: TRUE
 */
BOOL pIsDeviceStillValid(struct PsdBase *ps, struct PsdDevice *pd)
{
    (void) ps;
    return pd == world.sw_Device;
}

/**
 * pWakeForBinding() - Wake the device for the classes: it is awake.
 * @ps: library base
 * @pd: the device
 */
void pWakeForBinding(struct PsdBase *ps, struct PsdDevice *pd)
{
    (void) ps;
    (void) pd;
}

/**
 * pLinkPowerOff() - Take link power management off for an endpoint change: counted, as a lock is.
 * @ps: library base
 * @pd: the device
 * @pp: the control pipe
 */
void pLinkPowerOff(struct PsdBase *ps, struct PsdDevice *pd, struct PsdPipe *pp)
{
    (void) ps;
    (void) pd;
    (void) pp;
    linkPowerOffs++;
}

/**
 * pLinkPowerOn() - Set link power management up again after the change: the script's device has none.
 * @ps: library base
 * @pd: the device
 * @pp: the control pipe
 */
void pLinkPowerOn(struct PsdBase *ps, struct PsdDevice *pd, struct PsdPipe *pp)
{
    (void) ps;
    (void) pd;
    (void) pp;
    unlock(&linkPowerOffs, "link power");
}

/**
 * pCopyForcedBinding() - Copy the name of the class the script forced on the device or a setting.
 * @ps: library base
 * @devid: the device's ID string
 * @ifid: the setting's ID string, NULL for the device
 * @buf: where the name goes
 * @size: @buf's size
 *
 * Return: @buf, NULL if nothing is forced there
 */
STRPTR pCopyForcedBinding(struct PsdBase *ps, STRPTR devid, STRPTR ifid, STRPTR buf, ULONG size)
{
    const char *setting = ifid ? (const char *) ifid : "device";

    (void) ps;
    (void) devid;
    for(ULONG index = 0; index < world.sw_ForcedCount; index++)
    {
        if(!strcmp(world.sw_Forced[index].sf_Setting, setting))
        {
            snprintf((char *) buf, size, "%s", world.sw_Forced[index].sf_Class);
            return buf;
        }
    }
    return NULL;
}

/**
 * psdAllocPipe() - Open the device's control pipe.
 * @pd: the device
 * @mp: the port its replies would go to
 * @pep: the endpoint, NULL for the control endpoint
 * @ps: library base
 *
 * Return: the pipe
 */
APTR (psdAllocPipe)(APTR pd, struct MsgPort *mp, APTR pep, struct PsdBase *ps)
{
    (void) mp;
    (void) ps;
    if(pd != world.sw_Device || pep || openPipe)
    {
        wbFault("a pipe other than one control pipe of the device");
    }
    openPipe = calloc(1, sizeof(*openPipe));
    return openPipe;
}

/**
 * psdFreePipe() - Close the control pipe.
 * @pp: the pipe
 * @ps: library base
 *
 * Return: NULL
 */
APTR (psdFreePipe)(APTR pp, struct PsdBase *ps)
{
    (void) ps;
    if(pp != openPipe)
    {
        wbFault("a pipe freed that was not open");
    }
    free(pp);
    openPipe = NULL;
    return NULL;
}

/**
 * psdPipeSetup() - Note the control request the next psdDoPipe() sends.
 * @pp: the pipe
 * @rt: the request type
 * @rq: the request
 * @val: wValue
 * @idx: wIndex
 * @ps: library base
 */
VOID (psdPipeSetup)(APTR pp, UWORD rt, UWORD rq, UWORD val, UWORD idx, struct PsdBase *ps)
{
    (void) pp;
    (void) rt;
    (void) ps;
    setupRequest = rq;
    setupValue = val;
    setupIndex = idx;
}

/**
 * setInterface() - The device's answer to SET_INTERFACE: it switches, unless it refuses that setting.
 *
 * Return: 0, or UHIOERR_STALL for the setting the script refuses, or an interface out of range
 */
static LONG setInterface(void)
{
    char setting[SCAN_NAME_SIZE];

    snprintf(setting, sizeof(setting), "%u.%u.%u", world.sw_Device->pd_CurrCfg, setupIndex, setupValue);
    if(setupIndex >= SCAN_MAX_IFNUM || !strcmp(setting, world.sw_RefusedSetting))
    {
        wbOut("setif %u %u refused", setupIndex, setupValue);
        return UHIOERR_STALL;
    }
    alternates[setupIndex] = (UBYTE) setupValue;
    wbOut("setif %u %u", setupIndex, setupValue);
    return 0;
}

/**
 * psdDoPipe() - Send the noted control request to the device.
 * @pp: the pipe
 * @data: the data stage's buffer
 * @len: its length
 * @ps: library base
 *
 * Return: 0, or the device's error
 */
LONG (psdDoPipe)(APTR pp, APTR data, ULONG len, struct PsdBase *ps)
{
    (void) ps;
    if(pp != openPipe)
    {
        wbFault("a request on a pipe that is not open");
    }
    pipeActual = 0;
    if(setupRequest == USR_SET_INTERFACE)
    {
        return setInterface();
    }
    if(setupRequest == USR_GET_INTERFACE && len >= 1 && setupIndex < SCAN_MAX_IFNUM)
    {
        *(UBYTE *) data = alternates[setupIndex];
        pipeActual = 1;
        return 0;
    }
    wbFault("control request %u (value %u, index %u)", setupRequest, setupValue, setupIndex);
    return UHIOERR_STALL;
}

/**
 * psdGetPipeActual() - The length of the last request's data stage.
 * @pp: the pipe
 * @ps: library base
 *
 * Return: the octets moved
 */
ULONG (psdGetPipeActual)(APTR pp, struct PsdBase *ps)
{
    (void) pp;
    (void) ps;
    return pipeActual;
}

/**
 * psdSetDeviceConfig() - Set the device's configuration, unless it refuses that one.
 * @pp: the control pipe
 * @cfgnum: the configuration
 * @ps: library base
 *
 * Return: TRUE if the device took it
 */
BOOL (psdSetDeviceConfig)(APTR pp, UWORD cfgnum, struct PsdBase *ps)
{
    (void) ps;
    if(pp != openPipe)
    {
        wbFault("a configuration set on a pipe that is not open");
    }
    if(cfgnum < SCAN_REFUSABLE_CONFIGS && (world.sw_RefusedConfigs & (1UL << cfgnum)))
    {
        wbOut("setcfg %u refused", cfgnum);
        return FALSE;
    }
    world.sw_Device->pd_CurrCfg = cfgnum;
    scanResetAlternates();
    wbOut("setcfg %u", cfgnum);
    return TRUE;
}

/**
 * psdNumToStr() - The name of a number: the default here.
 * @type: what kind of number
 * @idx: the number
 * @defstr: the default
 * @ps: library base
 *
 * Return: @defstr
 */
STRPTR (psdNumToStr)(UWORD type, LONG idx, STRPTR defstr, struct PsdBase *ps)
{
    (void) type;
    (void) idx;
    (void) ps;
    return defstr;
}

/**
 * psdSendEvent() - Tell the event hooks: a binding is the only event a scan sends.
 * @ehmt: the event
 * @param1: its first parameter
 * @param2: its second parameter
 * @ps: library base
 */
VOID (psdSendEvent)(ULONG ehmt, APTR param1, APTR param2, struct PsdBase *ps)
{
    (void) ps;
    if(ehmt != EHMB_ADDBINDING || param1 != world.sw_Device || param2)
    {
        wbFault("event %u", (unsigned) ehmt);
    }
}

/**
 * psdAddErrorMsgA() - Print an error message.
 * @level: its RETURN_* level
 * @origin: who reports it
 * @fmtstr: its text; with arguments only through psdAddErrorMsg()
 * @fmtdata: NULL
 * @ps: library base
 *
 * Return: NULL
 */
APTR (psdAddErrorMsgA)(UWORD level, STRPTR origin, STRPTR fmtstr, RAWARG fmtdata, struct PsdBase *ps)
{
    (void) origin;
    (void) ps;
    if(fmtdata)
    {
        wbFault("an error message with an argument array");
    }
    wbOut("error %u %s", level, (const char *) fmtstr);
    return NULL;
}

/**
 * psdAddErrorMsg() - Print an error message with its arguments.
 * @ps: library base
 * @level: its RETURN_* level
 * @origin: who reports it
 * @fmtstr: its Exec format; the arguments follow
 *
 * Return: NULL
 */
APTR (psdAddErrorMsg)(struct PsdBase *ps, UWORD level, STRPTR origin, STRPTR fmtstr, ...)
{
    va_list args;

    (void) ps;
    (void) origin;
    va_start(args, fmtstr);
    printMessage(level, (const char *) fmtstr, args);
    va_end(args);
    return NULL;
}

/**
 * scanHardware() - The device's hardware: the backend operations the scan reaches.
 *
 * Return: a hardware whose phw_HCDOps the device can point at
 */
struct PsdHardware *scanHardware(void)
{
    return &hardware;
}

/**
 * scanLocksHeld() - Test whether the device and PBase locks are held, as while a class is asked.
 *
 * Return: TRUE if both are
 */
BOOL scanLocksHeld(void)
{
    return deviceLocks > 0 && baseLocks > 0;
}

/**
 * scanCheckReleased() - Print a fault for each lock or pipe the scan did not give back.
 */
void scanCheckReleased(void)
{
    if(deviceLocks || baseLocks)
    {
        wbFault("%d device and %d PBase locks still held", (int) deviceLocks, (int) baseLocks);
    }
    if(openPipe)
    {
        wbFault("the control pipe still open");
    }
    if(linkPowerOffs)
    {
        wbFault("link power management left off %d times", (int) linkPowerOffs);
    }
}

/**
 * scanResetAlternates() - Every interface at its alternate 0, as after a SET_CONFIGURATION.
 */
void scanResetAlternates(void)
{
    memset(alternates, 0, sizeof(alternates));
}
