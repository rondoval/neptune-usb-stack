/*
 *----------------------------------------------------------------------------
 *              neptune.library suite: the power budget's runner
 *----------------------------------------------------------------------------
 * Builds a tree of devices from a script, then lets the library's own
 * psdCalculatePower(), built out of neptune.library.c by clstest.whitebox,
 * share out the power.
 *
 * Script, one command a line:
 *   device <name> <hub>|- usb2|usb3 self|bus <bMaxPower>
 *                 a device on a hub added before it, "-" for a root hub; at
 *                 SuperSpeed (usb3) or slower; its current configuration's
 *                 power source and its descriptor's bMaxPower, in the
 *                 descriptor's units
 *   suspend <name>
 *   calculate     psdCalculatePower(), then each device's budget
 *
 * Lines: "lowpower <name>" for each EHMB_DEVICELOWPW event, "power <name>
 * <supply> <drain> ok|low" in mA for each device, the models' "fault" lines,
 * and "end".
 */

#include "wbl_folds.h"
#include "neptune.library.h"
#include <proto/exec.h>
#include "wbl.h"
#include "power_folds.h"

#define LINE_SIZE   128
#define NAME_SIZE   32
#define MAX_DEVICES 16

/**
 * struct PowerDevice - A device of the run, with its one configuration.
 * @pwd_Device: the library's device
 * @pwd_Config: its current configuration
 * @pwd_Name: its name, the product string
 */
struct PowerDevice
{
    struct PsdDevice pwd_Device;
    struct PsdConfig pwd_Config;
    char pwd_Name[NAME_SIZE];
};

const char libname[] = "neptune.library";

static struct PsdBase base;
static struct PsdHardware hardware;
static struct PowerDevice devices[MAX_DEVICES];
static ULONG deviceCount;
static LONG baseLocks;

/**
 * powerConfigMaxPower() - bMaxPower as the library read it before pConfigMaxPower(): in 2 mA units.
 * @pd: the device
 * @maxpower: its configuration's bMaxPower
 *
 * Return: what the configuration draws, in mA
 */
__attribute__((weak)) UWORD powerConfigMaxPower(const struct PsdDevice *pd, UBYTE maxpower)
{
    (void) pd;
    return (UWORD) (maxpower << 1);
}

/**
 * psdLockReadPBase() - Count a read lock of the library's base.
 * @ps: library base
 */
VOID (psdLockReadPBase)(struct PsdBase *ps)
{
    (void) ps;
    baseLocks++;
}

/**
 * psdUnlockPBase() - Count the lock's release.
 * @ps: library base
 */
VOID (psdUnlockPBase)(struct PsdBase *ps)
{
    (void) ps;
    baseLocks--;
}

/**
 * psdAddErrorMsg() - An error message, not printed: the event and the flag tell the same.
 * @ps: library base
 * @level: its RETURN_* level
 * @origin: who reports it
 * @fmtstr: its Exec format; the arguments follow
 *
 * Return: NULL
 */
APTR (psdAddErrorMsg)(struct PsdBase *ps, UWORD level, STRPTR origin, STRPTR fmtstr, ...)
{
    (void) ps;
    (void) level;
    (void) origin;
    (void) fmtstr;
    return NULL;
}

/**
 * psdSendEvent() - Print the event: a device's low power is the only one the budget sends.
 * @ehmt: the event
 * @param1: the device
 * @param2: NULL
 * @ps: library base
 */
VOID (psdSendEvent)(ULONG ehmt, APTR param1, APTR param2, struct PsdBase *ps)
{
    (void) ps;
    if(ehmt != EHMB_DEVICELOWPW || param2)
    {
        wbFault("event %u", (unsigned) ehmt);
        return;
    }
    wbOut("lowpower %s", (const char *) ((struct PsdDevice *) param1)->pd_ProductStr);
}

/**
 * findDevice() - A device by its name.
 * @name: the name
 *
 * Return: the device, NULL if the script added none of that name
 */
static struct PsdDevice *findDevice(const char *name)
{
    for(ULONG index = 0; index < deviceCount; index++)
    {
        if(!strcmp(devices[index].pwd_Name, name))
        {
            return &devices[index].pwd_Device;
        }
    }
    return NULL;
}

/**
 * addDevice() - "device <name> <hub>|- usb2|usb3 self|bus <bMaxPower>": a device in the tree.
 * @line: the line
 *
 * Return: TRUE if the line was right
 */
static BOOL addDevice(const char *line)
{
    struct PowerDevice *pwd = &devices[deviceCount];
    struct PsdDevice *pd = &pwd->pwd_Device;
    char hub[NAME_SIZE];
    char speed[NAME_SIZE];
    char source[NAME_SIZE];
    unsigned int maxpower;

    if(deviceCount >= MAX_DEVICES ||
       sscanf(line, "device %31s %31s %31s %31s %u", pwd->pwd_Name, hub, speed, source, &maxpower) != 5)
    {
        return FALSE;
    }
    pd->pd_Hub = findDevice(hub);
    if(!pd->pd_Hub && strcmp(hub, "-"))
    {
        return FALSE;
    }
    pd->pd_Hardware = &hardware;
    pd->pd_ProductStr = (STRPTR) pwd->pwd_Name;
    pd->pd_CurrentConfig = &pwd->pwd_Config;
    pd->pd_Flags = strcmp(speed, "usb3") ? 0 : PDFF_SUPERSPEED;
    pwd->pwd_Config.pc_Attr = strcmp(source, "self") ? USCAF_ONE : (USCAF_ONE | USCAF_SELF_POWERED);
    pwd->pwd_Config.pc_MaxPower = powerConfigMaxPower(pd, (UBYTE) maxpower);
    AddTail(&hardware.phw_Devices, &pd->pd_Node);
    deviceCount++;
    return TRUE;
}

/**
 * suspend() - "suspend <name>": put a device to sleep.
 * @line: the line
 *
 * Return: TRUE if the line named a device
 */
static BOOL suspend(const char *line)
{
    char name[NAME_SIZE];
    struct PsdDevice *pd = (sscanf(line, "suspend %31s", name) == 1) ? findDevice(name) : NULL;

    if(!pd)
    {
        return FALSE;
    }
    pd->pd_Flags |= PDFF_SUSPENDED;
    return TRUE;
}

/**
 * calculate() - "calculate": share out the power and print each device's budget.
 */
static void calculate(void)
{
    struct PsdBase *ps = &base;

    psdCalculatePower(&hardware);
    if(baseLocks)
    {
        wbFault("%d PBase locks still held", (int) baseLocks);
    }
    for(ULONG index = 0; index < deviceCount; index++)
    {
        const struct PsdDevice *pd = &devices[index].pwd_Device;

        wbOut("power %s %u %u %s", devices[index].pwd_Name, pd->pd_PowerSupply, pd->pd_PowerDrain,
              (pd->pd_Flags & PDFF_LOWPOWER) ? "low" : "ok");
    }
}

/**
 * main() - Run the script on standard input.
 *
 * Return: 0, or 1 for a line the runner does not know
 */
int main(void)
{
    char line[LINE_SIZE];

    NEWLIST(&hardware.phw_Devices);
    while(fgets(line, sizeof(line), stdin))
    {
        if(!strcmp(line, "calculate\n"))
        {
            calculate();
        }
        else if(!addDevice(line) && !suspend(line))
        {
            wbOut("bad line: %s", line);
            return 1;
        }
    }
    wbOut("end");
    return 0;
}
