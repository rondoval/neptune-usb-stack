/*
 *----------------------------------------------------------------------------
 *              USBAudio2Test: the class
 *----------------------------------------------------------------------------
 * LOAD, UNLOAD, DUMP, FIXES and WINDOW, and what the other commands ask the
 * class. A Neptune class is a library; besides the methods every class
 * serves (neptune_class.h), usbaudio2.usbclass serves three of its own for
 * this rig (usbaudio2.h, design §15.1): its dump, its forced fixes, and a
 * unit's interface. The rig names a unit by its number, the one AHI's
 * AudioIDs carry; the interface leads to the binding and to the device.
 */

#include <string.h>

#include <exec/execbase.h>
#include <exec/memory.h>
#include <libraries/neptune.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/neptune.h>

#define NEPTUNE_CLASS_BASE_NAME classBase   /* the class a method goes to */
#include <proto/neptune_class.h>

#include "usbaudio2.h"
#include "rig.h"

#define RIG_DUMP_START   65536              /* bytes of the first try at a dump; it grows to fit */
#define RIG_WAIT         5                  /* s LOAD waits for a unit */
#define RIG_EXPUNGE_WAIT 3                  /* s UNLOAD tries the expunge again, while AHI lets go */
#define RIG_DRIVER_ID    0xffff0000         /* an AudioID's upper word: the AHI driver it belongs to */

/* Why a dump wasn't written: the negative answers of rigClassDump() and rigDumpWrite() */
#define RIG_NO_UNIT      (-1)               /* no such unit is bound */
#define RIG_NO_ROOM      (-2)               /* memory ran out */
#define RIG_NOT_WRITTEN  (-3)               /* the file couldn't be written */

/* LOAD's arguments: FILE/A,WAIT/N */
struct RigLoadArguments
{
    const char *rla_File;       /* the class file */
    LONG *rla_Wait;             /* s to wait for a unit */
};

/* UNLOAD's arguments: CLASS/K */
struct RigUnloadArguments
{
    const char *rua_Class;      /* the class's library name; NULL: this class */
};

/* DUMP's arguments: UNIT/N/A,TO/A,DESCRIPTORS/S */
struct RigDumpArguments
{
    LONG *rda_Unit;             /* the unit */
    const char *rda_To;         /* the file the dump goes to */
    LONG rda_Descriptors;       /* TRUE: the descriptor set after it */
};

/* FIXES' arguments: UNIT/N/A,ON/K,OFF/K */
struct RigFixesArguments
{
    LONG *rfa_Unit;             /* the unit */
    const char *rfa_On;         /* UACQ_* bits forced on, a number as text */
    const char *rfa_Off;        /* UACQ_* bits forced off */
};

/* WINDOW's arguments: UNIT/N/A */
struct RigWindowArguments
{
    LONG *rwa_Unit;             /* the unit */
};

RIG_ARGUMENTS_FIT(struct RigLoadArguments);
RIG_ARGUMENTS_FIT(struct RigUnloadArguments);
RIG_ARGUMENTS_FIT(struct RigDumpArguments);
RIG_ARGUMENTS_FIT(struct RigFixesArguments);
RIG_ARGUMENTS_FIT(struct RigWindowArguments);

/* What a wait on a unit asks about */
struct RigUnitQuestion
{
    struct Library *ruq_Class;  /* usbaudio2.usbclass, opened */
    ULONG ruq_Unit;             /* the unit */
    LONG ruq_Wanted;            /* the answer waited for: a RIG_UNIT_* state, or TRUE or FALSE for bound */
};

/**
 * rigClassDump() - Ask the class for one unit's dump (UCM_UacDump), growing
 * the buffer until it fits.
 * @classBase: usbaudio2.usbclass, opened.
 * @unit: the unit.
 * @flags: UACDUMPF_* flags.
 * @buffer: an AllocVec() buffer, replaced by a larger one when needed; the
 *          caller frees it with FreeVec().
 * @size: its size, updated.
 *
 * Return: the dump's length, RIG_NO_UNIT when no such unit is bound,
 * RIG_NO_ROOM when memory ran out (*buffer is NULL then).
 */
static LONG rigClassDump(struct Library *classBase, ULONG unit, ULONG flags, char **buffer, ULONG *size)
{
    for(;;)
    {
        IPTR arguments[] = { unit, (IPTR) *buffer, *size, flags };
        LONG needed = (LONG) usbDoMethodA(UCM_UacDump, arguments);

        if((needed < 0) || ((ULONG) needed < *size))
        {
            return (needed < 0) ? RIG_NO_UNIT : needed;
        }
        FreeVec(*buffer);
        *size = (ULONG) needed + 1;
        *buffer = AllocVec(*size, MEMF_ANY);
        if(!*buffer)
        {
            return RIG_NO_ROOM;
        }
    }
}

/**
 * rigClassBound() - Test whether a unit is bound: a dump of no bytes asks.
 * @classBase: usbaudio2.usbclass, opened.
 * @unit: the unit.
 *
 * Return: TRUE if the class has a ready binding with that number.
 */
static BOOL rigClassBound(struct Library *classBase, ULONG unit)
{
    IPTR arguments[] = { unit, 0, 0, 0 };

    return ((LONG) usbDoMethodA(UCM_UacDump, arguments) >= 0) ? TRUE : FALSE;
}

/**
 * rigClassInterface() - Give a unit's AudioControl interface
 * (UCM_UacUnitInterface).
 * @classBase: usbaudio2.usbclass, opened.
 * @unit: the unit.
 *
 * Return: its struct PsdInterface, or NULL for no such unit.
 */
static APTR rigClassInterface(struct Library *classBase, ULONG unit)
{
    IPTR arguments[] = { unit };

    return (APTR) usbDoMethodA(UCM_UacUnitInterface, arguments);
}

/**
 * rigClassMode() - Tell whether an AudioID is one of the class's modes.
 * @id: the AudioID.
 *
 * Return: TRUE when its upper word is the class's.
 */
BOOL rigClassMode(ULONG id)
{
    return ((id & RIG_DRIVER_ID) == UAC_AUDIO_ID_BASE) ? TRUE : FALSE;
}

/**
 * rigModeUnit() - Give the unit a mode of the class belongs to.
 * @id: the mode's AudioID.
 *
 * Return: the unit number the AudioID carries.
 */
ULONG rigModeUnit(ULONG id)
{
    return UAC_AUDIO_ID_UNIT(id);
}

/**
 * rigUnitDevice() - Give a unit's device: its interface's configuration's.
 * @ps: neptune.library.
 * @classBase: usbaudio2.usbclass, opened.
 * @unit: the unit.
 *
 * Return: its struct PsdDevice, or NULL for no such unit.
 */
APTR rigUnitDevice(struct Library *ps, struct Library *classBase, ULONG unit)
{
    APTR interface = rigClassInterface(classBase, unit);
    APTR config = NULL;
    APTR device = NULL;

    if(interface)
    {
        psdGetAttrs(PGA_INTERFACE, interface, IFA_Config, &config, TAG_END);
    }
    if(config)
    {
        psdGetAttrs(PGA_CONFIG, config, CA_Device, &device, TAG_END);
    }
    return device;
}

/**
 * rigUnits() - Count the units the class has bound.
 *
 * Return: how many; 0 when the class is not in memory.
 */
static LONG rigUnits(void)
{
    struct Library *classBase = OpenLibrary((STRPTR) RIG_CLASS, 0);
    LONG units = 0;

    for(ULONG unit = 0; classBase && (unit < UAC_UNITS); unit++)
    {
        units += rigClassBound(classBase, unit) ? 1 : 0;
    }
    CloseLibrary(classBase);
    return units;
}

/**
 * rigAnyUnit() - A wait's question: has the class bound a unit?
 * @context: unused.
 *
 * Return: TRUE when it has.
 */
static BOOL rigAnyUnit(const void *context)
{
    (void) context;
    return (rigUnits() > 0) ? TRUE : FALSE;
}

/**
 * rigFindClass() - Find a class in Neptune's class list.
 * @ps: neptune.library.
 * @name: the class's library name.
 *
 * Return: the class (struct PsdUsbClass), or NULL.
 */
static APTR rigFindClass(struct Library *ps, const char *name)
{
    struct List *classes = NULL;
    struct Node *found = NULL;

    psdLockReadPBase();
    psdGetAttrs(PGA_STACK, NULL, PA_ClassList, &classes, TAG_END);
    for(struct Node *node = classes->lh_Head; !found && node->ln_Succ; node = node->ln_Succ)
    {
        found = (node->ln_Name && !strcmp(node->ln_Name, name)) ? node : NULL;
    }
    psdUnlockPBase();
    return found;
}

/**
 * rigLoad() - LOAD: add a class from a file, offer it the unbound
 * interfaces, and wait for a unit of this class: a device behind a hub is
 * bound on that hub's task, after psdClassScan() returned.
 * @open: neptune.library.
 * @arguments: struct RigLoadArguments.
 *
 * Return: PASS when the class is listed afterwards.
 */
LONG rigLoad(const struct RigOpen *open, const void *arguments)
{
    const struct RigLoadArguments *given = arguments;
    struct Library *ps = open->ro_Neptune;
    BOOL listed = rigFindClass(ps, (const char *) FilePart((STRPTR) given->rla_File)) ||
                  psdAddClass((STRPTR) given->rla_File, 0);

    if(listed)
    {
        psdClassScan();
        rigWaitFor(rigAnyUnit, NULL, (ULONG) rigOptional(given->rla_Wait, RIG_WAIT) * RIG_TICKS);
    }
    rigNumber("loaded", listed);
    rigNumber("units", listed ? rigUnits() : 0);
    return listed ? RIG_PASS : RIG_FAIL;
}

/**
 * rigExpunge() - Expunge a class if no one has it open. While AHI still
 * holds this class's sub-driver, which AHI lets go just after a program's
 * close, the class stays, to go at a later try or at a memory flush.
 * @name: the class's library name.
 *
 * Return: the class if it is still in memory, else NULL.
 */
static struct Library *rigExpunge(const char *name)
{
    Forbid();
    struct Library *left = (struct Library *) FindName(&SysBase->LibList, (STRPTR) name);

    if(left && !left->lib_OpenCnt)
    {
        RemLibrary(left);
        left = (struct Library *) FindName(&SysBase->LibList, (STRPTR) name);
    }
    Permit();
    return left;
}

/**
 * rigExpunged() - A wait's question: is the class gone from memory? Each
 * asking tries the expunge again.
 * @context: the class's library name.
 *
 * Return: TRUE when it is gone.
 */
static BOOL rigExpunged(const void *context)
{
    return rigExpunge(context) ? FALSE : TRUE;
}

/**
 * rigUnload() - UNLOAD: remove a class, this one unless CLASS names
 * another, which releases its bindings, and expunge it once nobody holds it.
 * @open: neptune.library.
 * @arguments: struct RigUnloadArguments.
 *
 * Return: PASS when the class is gone from memory.
 */
LONG rigUnload(const struct RigOpen *open, const void *arguments)
{
    const struct RigUnloadArguments *given = arguments;
    struct Library *ps = open->ro_Neptune;
    const char *name = given->rua_Class ? given->rua_Class : RIG_CLASS;
    APTR found = rigFindClass(ps, name);

    if(found)
    {
        psdRemClass(found);
    }
    BOOL expunged = (rigWaitFor(rigExpunged, name, RIG_EXPUNGE_WAIT * RIG_TICKS) >= 0) ? TRUE : FALSE;

    rigNumber("removed", found ? 1 : 0);
    rigNumber("expunged", expunged ? 1 : 0);
    return expunged ? RIG_PASS : RIG_FAIL;
}

/**
 * rigDumpWrite() - Write a unit's dump into a file.
 * @classBase: usbaudio2.usbclass, opened.
 * @unit: the unit.
 * @flags: UACDUMPF_* flags.
 * @name: the file.
 *
 * Return: the dump's length when all of it was written; else RIG_NO_UNIT,
 * RIG_NO_ROOM or RIG_NOT_WRITTEN.
 */
LONG rigDumpWrite(struct Library *classBase, ULONG unit, ULONG flags, const char *name)
{
    ULONG size = RIG_DUMP_START;
    char *buffer = AllocVec(size, MEMF_ANY);
    LONG length = buffer ? rigClassDump(classBase, unit, flags, &buffer, &size) : RIG_NO_ROOM;
    BPTR file = (length > 0) ? Open((STRPTR) name, MODE_NEWFILE) : 0;
    LONG written = file ? Write(file, buffer, length) : RIG_NOT_WRITTEN;

    if(file)
    {
        Close(file);
    }
    FreeVec(buffer);
    return (length <= 0) ? length : (written == length) ? length : RIG_NOT_WRITTEN;
}

/**
 * rigDump() - DUMP: write a unit's dump into a file.
 * @open: the class.
 * @arguments: struct RigDumpArguments.
 *
 * Return: PASS when the dump was written.
 */
LONG rigDump(const struct RigOpen *open, const void *arguments)
{
    const struct RigDumpArguments *given = arguments;
    LONG length = rigDumpWrite(open->ro_Class, (ULONG) *given->rda_Unit,
                               given->rda_Descriptors ? UACDUMPF_DESCRIPTORS : 0, given->rda_To);

    rigNumber("unit", *given->rda_Unit);
    rigNumber("length", length);
    rigText("file", given->rda_To);
    return (length > 0) ? RIG_PASS : RIG_FAIL;
}

/**
 * rigUnitState() - Read a unit's binding state from its dump.
 * @classBase: usbaudio2.usbclass.
 * @unit: the unit.
 *
 * Return: RIG_UNIT_NONE, RIG_UNIT_READY or RIG_UNIT_DYING.
 */
static LONG rigUnitState(struct Library *classBase, ULONG unit)
{
    ULONG size = RIG_DUMP_START;
    char *buffer = AllocVec(size, MEMF_ANY);
    LONG length = buffer ? rigClassDump(classBase, unit, 0, &buffer, &size) : RIG_NO_ROOM;
    LONG state = (length <= 0) ? RIG_UNIT_NONE : strstr(buffer, "binding dying") ? RIG_UNIT_DYING : RIG_UNIT_READY;

    FreeVec(buffer);
    return state;
}

/**
 * rigStateReached() - A wait's question: is the unit in the state wanted?
 * @context: struct RigUnitQuestion.
 *
 * Return: TRUE when it is.
 */
static BOOL rigStateReached(const void *context)
{
    const struct RigUnitQuestion *question = context;

    return (rigUnitState(question->ruq_Class, question->ruq_Unit) == question->ruq_Wanted) ? TRUE : FALSE;
}

/**
 * rigBoundReached() - A wait's question: is the unit bound, or not, as
 * wanted?
 * @context: struct RigUnitQuestion.
 *
 * Return: TRUE when it is.
 */
static BOOL rigBoundReached(const void *context)
{
    const struct RigUnitQuestion *question = context;

    return (rigClassBound(question->ruq_Class, question->ruq_Unit) == question->ruq_Wanted) ? TRUE : FALSE;
}

/**
 * rigWaitState() - Wait until a unit is in a state.
 * @classBase: usbaudio2.usbclass.
 * @unit: the unit.
 * @state: RIG_UNIT_*.
 * @ticks: how long at most.
 *
 * Return: the ticks it took, or -1 when the time ran out.
 */
LONG rigWaitState(struct Library *classBase, ULONG unit, LONG state, ULONG ticks)
{
    struct RigUnitQuestion question = { .ruq_Class = classBase, .ruq_Unit = unit, .ruq_Wanted = state };

    return rigWaitFor(rigStateReached, &question, ticks);
}

/**
 * rigWaitBound() - Wait until a unit is bound, or isn't.
 * @classBase: usbaudio2.usbclass.
 * @unit: the unit.
 * @bound: what to wait for.
 * @ticks: how long at most.
 *
 * Return: the ticks it took, or -1 when the time ran out.
 */
LONG rigWaitBound(struct Library *classBase, ULONG unit, BOOL bound, ULONG ticks)
{
    struct RigUnitQuestion question = { .ruq_Class = classBase, .ruq_Unit = unit, .ruq_Wanted = bound ? TRUE : FALSE };

    return rigWaitFor(rigBoundReached, &question, ticks);
}

/**
 * rigFixes() - FIXES: store a unit's forced fixes for its device's next bind
 * (design §14.3), through UCM_UacForceFixes.
 * @open: the class.
 * @arguments: struct RigFixesArguments.
 *
 * Return: PASS when the class stored them.
 */
LONG rigFixes(const struct RigOpen *open, const void *arguments)
{
    const struct RigFixesArguments *given = arguments;
    struct Library *classBase = open->ro_Class;
    ULONG unit = (ULONG) *given->rfa_Unit;
    ULONG on = rigTextNumber(given->rfa_On, 0);
    ULONG off = rigTextNumber(given->rfa_Off, 0);
    IPTR fixes[] = { unit, on, off };
    BOOL stored = usbDoMethodA(UCM_UacForceFixes, fixes) ? TRUE : FALSE;

    rigNumber("unit", (LONG) unit);
    rigNumber("on", (LONG) on);
    rigNumber("off", (LONG) off);
    rigNumber("stored", stored ? 1 : 0);
    return stored ? RIG_PASS : RIG_FAIL;
}

/**
 * rigBindingWindow() - Open an interface's binding window as Neptune USB's
 * device window does: the binding and its class from the interface, then
 * the class's UCM_OpenBindingCfgWindow.
 * @ps: neptune.library.
 * @interface: the interface (struct PsdInterface).
 *
 * Return: TRUE when the class started the window.
 */
static BOOL rigBindingWindow(struct Library *ps, APTR interface)
{
    APTR binding = NULL;
    APTR bindingClass = NULL;
    struct Library *classBase = NULL;

    psdGetAttrs(PGA_INTERFACE, interface, IFA_Binding, &binding, IFA_BindingClass, &bindingClass, TAG_END);
    if(bindingClass)
    {
        psdGetAttrs(PGA_USBCLASS, bindingClass, UCA_ClassBase, &classBase, TAG_END);
    }
    IPTR window[] = { (IPTR) binding };

    return (binding && classBase && usbDoMethodA(UCM_OpenBindingCfgWindow, window)) ? TRUE : FALSE;
}

/**
 * rigWindow() - WINDOW: open a unit's device window, as Settings in Neptune
 * USB does, without the windows of the device's other classes.
 * @open: neptune.library and the class.
 * @arguments: struct RigWindowArguments.
 *
 * Return: PASS when the class started it.
 */
LONG rigWindow(const struct RigOpen *open, const void *arguments)
{
    const struct RigWindowArguments *given = arguments;
    ULONG unit = (ULONG) *given->rwa_Unit;
    APTR interface = rigClassInterface(open->ro_Class, unit);
    BOOL opened = interface && rigBindingWindow(open->ro_Neptune, interface);

    rigNumber("unit", (LONG) unit);
    rigNumber("opened", opened ? 1 : 0);
    return opened ? RIG_PASS : RIG_FAIL;
}
