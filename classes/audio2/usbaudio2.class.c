/*
 *----------------------------------------------------------------------------
 *                        usbaudio2 class for Neptune
 *----------------------------------------------------------------------------
 * USB Audio Class functions, ADC 1.0 and 2.0, as AHI modes. The class's
 * documents are in docs/usbaudio2/: "arch §n" in the comments is
 * architecture.md, "design §n" design.md, "tests §n" and "test-strategy §n"
 * test-strategy.md, "behaviour §n" device-behaviour.md.
 *
 * The class's entry points, as Neptune calls them. Neptune offers each new
 * interface to its classes (UCM_AttemptInterfaceBinding); this class takes
 * the AudioControl interface of a function whose ADC version it serves. The
 * function's streaming interfaces are reached through it and never claimed.
 * A taken interface is a unit, numbered 0 to 15 (the number is in its
 * modes' AudioIDs), and runs a binding task of its own (glue/uac_unit.c)
 * until Neptune releases it (UCM_ReleaseInterfaceBinding: the device was
 * unplugged, or the user unbound it).
 *
 * Besides binding and releasing, this file answers Neptune's queries about
 * the class, serves its methods (the windows, suspend and resume, the
 * settings changed, and the class's own for the test rig), and carries
 * commands to a unit's task: from AHI's sub-driver, usbaudio2.audio, which
 * the class makes as it opens (ahi/), and from the methods. The settings
 * the class stores in Neptune's prefs are glue/uac_store.c's.
 */

#include "glue/uac_glue.h"
#include "common/cls_count.h"
#include "model/uac_error.h"
#include "binding/uac_apply.h"
#include "portmap/uac_attr.h"
#include "model/uac_wire.h"

#define UAC_DUMP_UNIT        0     /* UCM_UacDump's arguments */
#define UAC_DUMP_BUFFER      1
#define UAC_DUMP_SIZE        2
#define UAC_DUMP_FLAGS       3
#define UAC_FIXES_UNIT       0     /* UCM_UacForceFixes' arguments */
#define UAC_FIXES_ON         1
#define UAC_FIXES_OFF        2
#define UAC_NO_UNIT          (-1)
#define UAC_UTILITY_VERSION  39
#define UAC_CLASS_PRIORITY   (-1)  /* below usbaudio.usbclass's 0: Neptune asks that class first, so an ADC 1.0
                                      function is this class's only when that one is absent or declines, or
                                      when the user forces the binding */

/**
 * libInit() - Set the class base up: utility.library, the unit list and its
 * semaphore, and the AHI sub-driver usbaudio2.audio (design §11.1).
 * @base: the base, cleared by MakeLibrary().
 *
 * Return: FALSE if utility.library or the sub-driver can't be had.
 */
int libInit(struct NepAudio2Base *base)
{
    struct ExecBase *SysBase = UAC_ABS_EXEC_BASE;

    base->nh_SysBase = SysBase;
    base->nh_UtilityBase = OpenLibrary("utility.library", UAC_UTILITY_VERSION);
    InitSemaphore(&base->nh_Lock);
    NewList((struct List *) &base->nh_Units);
    base->nh_Ahi = base->nh_UtilityBase ? uacAhiMake(base, VERSION_STRING, EXEC_BASE_NAME, base->nh_UtilityBase) : NULL;
    if(!base->nh_Ahi)
    {
        CloseLibrary(base->nh_UtilityBase);
        return FALSE;
    }
    return TRUE;
}

/**
 * libExpunge() - Let the class go, unless AHI still holds its sub-driver:
 * nothing is bound while the class has no opener.
 * @base: the base.
 *
 * Return: FALSE while AHI holds usbaudio2.audio.
 */
int libExpunge(struct NepAudio2Base *base)
{
    struct ExecBase *SysBase = base->nh_SysBase;

    if(!uacAhiRemove(base->nh_Ahi))
    {
        return FALSE;
    }
    CloseLibrary(base->nh_UtilityBase);
    return TRUE;
}

/**
 * uacFindUnit() - Find a unit that takes commands by number: ready, or dying
 * while it waits for a program's close (design §10.4), until its task seals
 * it; the caller holds the unit semaphore.
 * @base: the class base.
 * @number: the unit number; UAC_UNIT_NONE finds none.
 *
 * Return: the unit, or NULL if none has the number or it no longer takes
 * commands.
 */
static struct UacUnit *uacFindUnit(struct NepAudio2Base *base, UBYTE number)
{
    for(struct MinNode *node = base->nh_Units.mlh_Head; node->mln_Succ; node = node->mln_Succ)
    {
        struct UacUnit *unit = (struct UacUnit *) node;
        enum UacBindingState state = unit->uu_Binding.ub_State;

        if((unit->uu_Number == number) && !unit->uu_Sealed && ((state == UACB_READY) || (state == UACB_DYING)))
        {
            return unit;
        }
    }
    return NULL;
}

/**
 * uacArgumentUnit() - Read a unit number from a method's arguments.
 * @argument: the argument.
 *
 * Return: the number; UAC_UNIT_NONE, which no unit has, for one past
 * UAC_UNITS.
 */
static UacUnitNumber uacArgumentUnit(IPTR argument)
{
    return (argument < UAC_UNITS) ? (UBYTE) argument : UAC_UNIT_NONE;
}

/**
 * uacUnitNumberTake() - Take a unit number for a new binding, under the unit
 * semaphore: the one its device's settings name when it is free, else the
 * lowest free one (design §10.1).
 * @base: the class base.
 * @wanted: the stored number, or UAC_UNIT_NONE.
 *
 * Return: the number; UAC_UNIT_NONE when all are taken.
 */
static UacUnitNumber uacUnitNumberTake(struct NepAudio2Base *base, UacUnitNumber wanted)
{
    struct ExecBase *SysBase = base->nh_SysBase;
    UacUnitNumber number;

    ObtainSemaphore(&base->nh_Lock);
    number = uacUnitTake(&base->nh_UnitMap, wanted);
    ReleaseSemaphore(&base->nh_Lock);
    return number;
}

/**
 * uacUnitNumberGive() - Give a unit number back, under the unit semaphore.
 * @base: the class base.
 * @number: the number.
 */
static void uacUnitNumberGive(struct NepAudio2Base *base, UacUnitNumber number)
{
    struct ExecBase *SysBase = base->nh_SysBase;

    ObtainSemaphore(&base->nh_Lock);
    uacUnitGive(&base->nh_UnitMap, number);
    ReleaseSemaphore(&base->nh_Lock);
}

/**
 * usbForceInterfaceBinding() - Bind an AudioControl interface: a unit number,
 * the stored one when it is free, then the binding task, which binds up to
 * ready.
 * @base: the class base.
 * @interface: the interface (struct PsdInterface).
 *
 * Return: the unit, or NULL when the bind declined.
 */
struct UacUnit *usbForceInterfaceBinding(struct NepAudio2Base *base, APTR interface)
{
    struct ExecBase *SysBase = base->nh_SysBase;
    struct Library *ps = OpenLibrary(NEPTUNENAME, NEPTUNE_LIB_MIN_VERSION);
    struct UacUnit *unit = ps ? psdAllocVec(sizeof(*unit)) : NULL;
    APTR config = NULL;
    STRPTR name = NULL;
    IPTR protocol = 0;

    if(!unit)
    {
        CloseLibrary(ps);
        return NULL;
    }
    psdGetAttrs(PGA_INTERFACE, interface, IFA_Config, &config, IFA_Protocol, &protocol, TAG_END);
    psdGetAttrs(PGA_CONFIG, config, CA_Device, &unit->uu_Device, TAG_END);
    psdGetAttrs(PGA_DEVICE, unit->uu_Device, DA_ProductName, &name, TAG_END);
    unit->uu_Base = base;
    unit->uu_Interface = interface;
    unit->uu_Protocol = (UBYTE) protocol;
    struct UacDeviceSettings stored;

    uacLoadDevice(ps, unit, &stored);
    unit->uu_Number = uacUnitNumberTake(base, stored.usg_Unit);
    LONG number = unit->uu_Number;

    psdSafeRawDoFmt((STRPTR) unit->uu_TaskName, sizeof(unit->uu_TaskName), (STRPTR) CLASS_NAME "<%ld>", number);
    if(unit->uu_Number == UAC_UNIT_NONE)
    {
        psdAddErrorMsg(RETURN_WARN, (STRPTR) CLASS_NAME, (STRPTR) "%s not bound: all %ld units are taken.", name,
                       (LONG) UAC_UNITS);
    }
    else if(clsTaskStart(&unit->uu_Task, SysBase, ps, (STRPTR) unit->uu_TaskName, uacUnitTask, unit))
    {
        psdAddErrorMsg(RETURN_OK, (STRPTR) CLASS_NAME, (STRPTR) NEP_BOUND_TXT, name, (STRPTR) "usbaudio2", number);
        CloseLibrary(ps);
        return unit;
    }
    uacUnitNumberGive(base, unit->uu_Number);
    psdFreeVec(unit);
    CloseLibrary(ps);
    return NULL;
}

/**
 * usbAttemptInterfaceBinding() - Bind the AudioControl interface of a
 * function whose ADC version the class serves (uacBindingServes()); decided
 * on its codes alone, without a request. The binding task then parses, and
 * a function it cannot serve, such as one without an AudioStreaming
 * interface, ends as a fault and no unit.
 * @base: the class base.
 * @interface: the interface offered (struct PsdInterface).
 *
 * Return: the unit, or NULL when the interface is not ours or the bind
 * declined.
 */
struct UacUnit *usbAttemptInterfaceBinding(struct NepAudio2Base *base, APTR interface)
{
    struct ExecBase *SysBase = base->nh_SysBase;
    struct Library *ps = OpenLibrary(NEPTUNENAME, NEPTUNE_LIB_MIN_VERSION);
    IPTR code = 0;
    IPTR subclass = 0;
    IPTR protocol = 0;

    if(!ps)
    {
        return NULL;
    }
    psdGetAttrs(PGA_INTERFACE, interface,
                IFA_Class, &code,
                IFA_SubClass, &subclass,
                IFA_Protocol, &protocol,
                TAG_END);
    CloseLibrary(ps);
    BOOL ours = (code == AUDIO_CLASSCODE) && (subclass == ADC_SUBCLASS_AUDIOCONTROL) &&
                uacBindingServes((UBYTE) protocol);

    return ours ? usbForceInterfaceBinding(base, interface) : NULL;
}

/**
 * usbReleaseInterfaceBinding() - Release a unit (design §10.4): dying under
 * the semaphore, the task stopped and waited for, then unlisted and freed.
 * @base: the class base.
 * @unit: the unit.
 */
void usbReleaseInterfaceBinding(struct NepAudio2Base *base, struct UacUnit *unit)
{
    struct ExecBase *SysBase = base->nh_SysBase;
    struct Library *ps = OpenLibrary(NEPTUNENAME, NEPTUNE_LIB_MIN_VERSION);
    STRPTR name = NULL;

    uacGuiCloseDevice(unit, ps);
    ObtainSemaphore(&base->nh_Lock);
    uacBindingEvent(&unit->uu_Binding, UACBE_RELEASE);
    ReleaseSemaphore(&base->nh_Lock);
    clsTaskStop(&unit->uu_Task, ps);
    uacUnitList(unit, FALSE);
    uacUnitNumberGive(base, unit->uu_Number);
    if(ps)
    {
        psdGetAttrs(PGA_DEVICE, unit->uu_Device, DA_ProductName, &name, TAG_END);
        psdAddErrorMsg(RETURN_OK, (STRPTR) CLASS_NAME, (STRPTR) NEP_RELEASED_TXT, name);
        psdFreeVec(unit);
    }
    CloseLibrary(ps);
}

/* What the class answers about itself */
struct UacClassAttribute
{
    Tag uca_Tag;        /* UCCA_* or UCBA_* */
    IPTR uca_Value;     /* the answer */
};

static const struct UacClassAttribute ClassAttributes[] =
{
    { UCCA_Priority, UAC_CLASS_PRIORITY },
    { UCCA_Description, (IPTR) "USB Audio devices as AHI modes" },
    { UCCA_HasClassCfgGUI, TRUE },
    { UCCA_HasBindingCfgGUI, TRUE },
    { UCCA_AfterDOSRestart, FALSE },
    { UCCA_UsingDefaultCfg, TRUE },
    { UCCA_SupportsSuspend, TRUE },
};

/**
 * uacAnswerTags() - Answer the tags of a query that a table has values for.
 * @base: the class base, for utility.library.
 * @tags: the query.
 * @answers: the table.
 * @count: its rows.
 *
 * Return: the tags answered.
 */
static LONG uacAnswerTags(struct NepAudio2Base *base, struct TagItem *tags, const struct UacClassAttribute *answers,
                          ULONG count)
{
    struct Library *UtilityBase = base->nh_UtilityBase;
    LONG answered = 0;

    for(ULONG i = 0; i < count; i++)
    {
        struct TagItem *tag = FindTagItem(answers[i].uca_Tag, tags);

        if(tag)
        {
            *((IPTR *) tag->ti_Data) = answers[i].uca_Value;
            answered++;
        }
    }
    return answered;
}

/**
 * usbGetAttrsA() - Answer Neptune's and NeptuneUSB's queries about the class
 * and a binding.
 * @type: UGA_CLASS or UGA_BINDING.
 * @usbstruct: the binding, for UGA_BINDING.
 * @tags: the query.
 * @base: the class base (A6).
 *
 * Return: the tags answered.
 */
LONG usbGetAttrsA(ULONG type asm("d0"), APTR usbstruct asm("a0"), struct TagItem *tags asm("a1"),
                  struct NepAudio2Base *base asm("a6"))
{
    static const struct UacClassAttribute BindingAttributes[] = { { UCBA_UsingDefaultCfg, TRUE } };

    (void) usbstruct;
    return (type == UGA_CLASS) ? uacAnswerTags(base, tags, ClassAttributes, CLS_COUNT(ClassAttributes))
         : (type == UGA_BINDING) ? uacAnswerTags(base, tags, BindingAttributes, CLS_COUNT(BindingAttributes))
         : 0;
}

/**
 * usbSetAttrsA() - Nothing of the class can be set.
 * @type: unused.
 * @usbstruct: unused.
 * @tags: unused.
 * @base: the class base (A6).
 *
 * Return: 0.
 */
LONG usbSetAttrsA(ULONG type asm("d0"), APTR usbstruct asm("a0"), struct TagItem *tags asm("a1"),
                  struct NepAudio2Base *base asm("a6"))
{
    (void) type;
    (void) usbstruct;
    (void) tags;
    (void) base;
    return 0;
}

/**
 * uacUnitSend() - Send a ready unit's task a command and wait for its reply
 * (design §10.3): put under the unit semaphore, waited for without it.
 * @base: the class base.
 * @number: the unit number.
 * @command: the command; its result is set.
 *
 * Return: its result, or UACERR_NO_MODE when no ready unit has the number or
 * no reply port can be had.
 */
static LONG uacUnitSend(struct NepAudio2Base *base, UBYTE number, struct UacCommand *command)
{
    struct ExecBase *SysBase = base->nh_SysBase;
    struct MsgPort *reply = CreateMsgPort();
    struct UacCommandMessage message;

    command->ucd_Result = UACERR_NO_MODE;
    if(!reply)
    {
        return UACERR_NO_MODE;
    }
    memset(&message, 0, sizeof(message));
    message.ucm_Message.mn_ReplyPort = reply;
    message.ucm_Message.mn_Length = sizeof(message);
    message.ucm_Command = *command;
    ObtainSemaphore(&base->nh_Lock);
    struct UacUnit *unit = uacFindUnit(base, number);

    if(unit)
    {
        PutMsg(unit->uu_Commands, &message.ucm_Message);
    }
    ReleaseSemaphore(&base->nh_Lock);
    if(unit)
    {
        WaitPort(reply);
        GetMsg(reply);
        *command = message.ucm_Command;
    }
    DeleteMsgPort(reply);
    return command->ucd_Result;
}

/**
 * uacGlueCommand() - The AHI front end's command: to the unit of the mode's
 * AudioID.
 * @base: the class base.
 * @audioID: the mode's AudioID, from AHI's database tags.
 * @command: the command.
 *
 * Return: its result.
 */
LONG uacGlueCommand(struct NepAudio2Base *base, ULONG audioID, struct UacCommand *command)
{
    return uacUnitSend(base, UAC_AUDIO_ID_UNIT(audioID), command);
}

/**
 * uacGlueAttr() - The AHI front end's attribute: answered from the unit's
 * port map under the unit semaphore. A name is the map's, made with it: it
 * stays put while the unit is bound, for AHI to copy.
 * @base: the class base.
 * @audioID: the mode's AudioID, from AHI's database tags.
 * @attribute: a UACAT_* attribute.
 * @argument: its index or frequency.
 * @value: set to a number's answer.
 * @text: set to a name's answer.
 *
 * Return: FALSE when there is no such mode or no answer.
 */
BOOL uacGlueAttr(struct NepAudio2Base *base, ULONG audioID, enum UacAttribute attribute, LONG argument, LONG *value,
                 const char **text)
{
    struct ExecBase *SysBase = base->nh_SysBase;
    BOOL answered = FALSE;

    ObtainSemaphoreShared(&base->nh_Lock);
    struct UacUnit *unit = uacFindUnit(base, UAC_AUDIO_ID_UNIT(audioID));
    LONG mode = unit ? uacBindingMode(&unit->uu_Binding, audioID) : -1;

    if(mode >= 0)
    {
        struct UacLevelRange ranges[UACH_LEVELS];

        uacLevelRanges(&unit->uu_Binding, (ULONG) mode, ranges);
        struct UacAttrQuery query = { .uaq_Function = unit->uu_Binding.ub_Function,
                                      .uaq_Map = unit->uu_Binding.ub_Map, .uaq_Ranges = ranges,
                                      .uaq_TopRate = uacBindingTopRate(&unit->uu_Binding),
                                      .uaq_Mode = (UacModeIndex) mode, .uaq_Attribute = attribute,
                                      .uaq_Argument = argument };

        answered = uacAttr(&query, value, text);
    }
    ReleaseSemaphore(&base->nh_Lock);
    return answered;
}

/**
 * uacMethodDump() - Send a unit's task the dump command and wait for its
 * reply (design §15.1).
 * @base: the class base.
 * @arguments: { unit, buffer, size, flags }.
 *
 * Return: the size the whole dump needs, or a negative error: -1 for no
 * such unit.
 */
static IPTR uacMethodDump(struct NepAudio2Base *base, IPTR *arguments)
{
    struct UacDumpArguments dump = { (char *) arguments[UAC_DUMP_BUFFER], arguments[UAC_DUMP_SIZE],
                                     arguments[UAC_DUMP_FLAGS] };
    struct UacCommand command = { UACCMD_DUMP, 0, { .ucd_Dump = dump } };
    LONG result = uacUnitSend(base, uacArgumentUnit(arguments[UAC_DUMP_UNIT]), &command);

    return (IPTR) ((result == UACERR_NO_MODE) ? UAC_NO_UNIT : result);
}

/**
 * uacMethodFixes() - Store a unit's forced fixes for its next bind.
 * @base: the class base.
 * @arguments: { unit, forced on, forced off }.
 *
 * Return: TRUE when stored; FALSE for no such unit.
 */
static IPTR uacMethodFixes(struct NepAudio2Base *base, IPTR *arguments)
{
    struct ExecBase *SysBase = base->nh_SysBase;
    struct Library *ps = OpenLibrary(NEPTUNENAME, NEPTUNE_LIB_MIN_VERSION);
    BOOL stored = FALSE;

    ObtainSemaphoreShared(&base->nh_Lock);
    struct UacUnit *unit = ps ? uacFindUnit(base, uacArgumentUnit(arguments[UAC_FIXES_UNIT])) : NULL;

    if(unit)
    {
        stored = uacStoreFixes(ps, unit, arguments[UAC_FIXES_ON], arguments[UAC_FIXES_OFF]);
    }
    ReleaseSemaphore(&base->nh_Lock);
    CloseLibrary(ps);
    return stored;
}

/**
 * uacMethodSuspend() - Allow a unit to be suspended (design §10.5): not while
 * a program holds a mode, never with the quirk "no suspend". The library
 * asks holding the device: the binding answers from memory.
 * @base: the class base.
 * @arguments: { unit }.
 *
 * Return: TRUE if it may be suspended.
 */
static IPTR uacMethodSuspend(struct NepAudio2Base *base, IPTR *arguments)
{
    struct UacUnit *unit = (struct UacUnit *) arguments[0];

    (void) base;
    return uacBindingSuspendable(&unit->uu_Binding);
}

/**
 * uacMethodResume() - The device came back from suspend (design §10.5): the
 * unit's task is told, and writes its controls back once the library lets
 * go of the device.
 * @base: the class base.
 * @arguments: { unit }.
 *
 * Return: TRUE.
 */
static IPTR uacMethodResume(struct NepAudio2Base *base, IPTR *arguments)
{
    struct UacUnit *unit = (struct UacUnit *) arguments[0];

    (void) base;
    clsTaskSignal(&unit->uu_Task, UAC_RESUME_SIGNAL);
    return TRUE;
}

/**
 * uacMethodAttempt() - UCM_AttemptInterfaceBinding.
 * @base: the class base.
 * @arguments: { interface }.
 *
 * Return: the unit, or NULL.
 */
static IPTR uacMethodAttempt(struct NepAudio2Base *base, IPTR *arguments)
{
    return (IPTR) usbAttemptInterfaceBinding(base, (APTR) arguments[0]);
}

/**
 * uacMethodForce() - UCM_ForceInterfaceBinding.
 * @base: the class base.
 * @arguments: { interface }.
 *
 * Return: the unit, or NULL.
 */
static IPTR uacMethodForce(struct NepAudio2Base *base, IPTR *arguments)
{
    return (IPTR) usbForceInterfaceBinding(base, (APTR) arguments[0]);
}

/**
 * uacMethodRelease() - UCM_ReleaseInterfaceBinding.
 * @base: the class base.
 * @arguments: { unit }.
 *
 * Return: TRUE.
 */
static IPTR uacMethodRelease(struct NepAudio2Base *base, IPTR *arguments)
{
    usbReleaseInterfaceBinding(base, (struct UacUnit *) arguments[0]);
    return TRUE;
}

/**
 * uacSettingsChanged() - Have every binding task read its settings again
 * (design §14.3): after the library loads them, and after a window's Save
 * or Use.
 * @base: the class base.
 */
void uacSettingsChanged(struct NepAudio2Base *base)
{
    struct ExecBase *SysBase = base->nh_SysBase;

    ObtainSemaphoreShared(&base->nh_Lock);
    for(struct MinNode *node = base->nh_Units.mlh_Head; node->mln_Succ; node = node->mln_Succ)
    {
        clsTaskSignal(&((struct UacUnit *) node)->uu_Task, UAC_SETTINGS_SIGNAL);
    }
    ReleaseSemaphore(&base->nh_Lock);
}

/**
 * uacMethodConfigChanged() - UCM_ConfigChangedEvent: the settings changed,
 * so every binding task reads them again (design §14.3).
 * @base: the class base.
 * @arguments: unused.
 *
 * Return: TRUE.
 */
static IPTR uacMethodConfigChanged(struct NepAudio2Base *base, IPTR *arguments)
{
    (void) arguments;
    uacSettingsChanged(base);
    return TRUE;
}

/**
 * uacMethodClassWindow() - UCM_OpenCfgWindow: the class window, with the
 * defaults (design §14).
 * @base: the class base.
 * @arguments: unused.
 *
 * Return: TRUE when it opens.
 */
static IPTR uacMethodClassWindow(struct NepAudio2Base *base, IPTR *arguments)
{
    (void) arguments;
    return uacGuiOpenClass(base);
}

/**
 * uacMethodDeviceWindow() - UCM_OpenBindingCfgWindow: a unit's device
 * window (design §14.4).
 * @base: the class base.
 * @arguments: { unit }.
 *
 * Return: TRUE when it opens.
 */
static IPTR uacMethodDeviceWindow(struct NepAudio2Base *base, IPTR *arguments)
{
    return uacGuiOpenDevice(base, (struct UacUnit *) arguments[0]);
}

/**
 * uacMethodUnitInterface() - Give a unit's AudioControl interface, for the
 * rig: through its binding the rig opens the device window as Neptune USB
 * does, and through its configuration it finds the device it unplugs and
 * suspends.
 * @base: the class base.
 * @arguments: { unit number }.
 *
 * Return: its struct PsdInterface, or NULL for no such unit.
 */
static IPTR uacMethodUnitInterface(struct NepAudio2Base *base, IPTR *arguments)
{
    struct ExecBase *SysBase = base->nh_SysBase;

    ObtainSemaphoreShared(&base->nh_Lock);
    struct UacUnit *unit = uacFindUnit(base, uacArgumentUnit(arguments[0]));
    APTR interface = unit ? unit->uu_Interface : NULL;

    ReleaseSemaphore(&base->nh_Lock);
    return (IPTR) interface;
}

/* The methods the class serves */
struct UacMethod
{
    IPTR (*um_Handler)(struct NepAudio2Base *base, IPTR *arguments);   /* serves it; returns its answer */
    ULONG um_Method;                                                   /* UCM_* */
};

static const struct UacMethod Methods[] =
{
    { uacMethodAttempt, UCM_AttemptInterfaceBinding },
    { uacMethodForce, UCM_ForceInterfaceBinding },
    { uacMethodRelease, UCM_ReleaseInterfaceBinding },
    { uacMethodConfigChanged, UCM_ConfigChangedEvent },
    { uacMethodClassWindow, UCM_OpenCfgWindow },
    { uacMethodDeviceWindow, UCM_OpenBindingCfgWindow },
    { uacMethodSuspend, UCM_AttemptSuspendDevice },
    { uacMethodResume, UCM_AttemptResumeDevice },
    { uacMethodUnitInterface, UCM_UacUnitInterface },
    { uacMethodDump, UCM_UacDump },
    { uacMethodFixes, UCM_UacForceFixes },
};

/**
 * usbDoMethodA() - Serve a method through the table.
 * @methodid: the method.
 * @methoddata: its arguments.
 * @base: the class base (A6).
 *
 * Return: the method's answer, or 0 for a method the class doesn't know.
 */
LONG usbDoMethodA(ULONG methodid asm("d0"), IPTR *methoddata asm("a1"), struct NepAudio2Base *base asm("a6"))
{
    for(ULONG i = 0; i < CLS_COUNT(Methods); i++)
    {
        if(Methods[i].um_Method == methodid)
        {
            return (LONG) Methods[i].um_Handler(base, methoddata);
        }
    }
    return 0;
}
