/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the binding task
 *----------------------------------------------------------------------------
 * Each bound AudioControl interface is a unit, and each unit runs a task of
 * its own (design §10.2) that owns its binding: it binds through the ports
 * (binding/), publishes the AHI modes, then serves until the release. The
 * binding's work happens on this task: everyone else (AHI's sub-driver, the
 * device window, the rig's methods) sends it a command and waits for the
 * reply. Only what is answered from memory is read from outside: AHI's
 * attributes under the unit semaphore, and whether the device may be
 * suspended while Neptune holds it.
 *
 * The task's loop waits on a signal per row (common/cls_task.h):
 *
 *   the command port   commands from the glue, AHI's sub-driver, the window
 *   the status port    a status endpoint's message (design §12.4)
 *   CTRL-E             AHI set a level or a choice on an open pair
 *   CTRL-D             the settings changed (design §14.3)
 *   the poll timer     the jack and signal rows, while the Status page looks
 *   CTRL-F             the device came back from suspend (design §10.5)
 *   CTRL-C             the release: the loop ends
 *
 * A CTRL_WAIT is a command the task keeps instead of replying: it replies
 * when the control cache moves past what the sender has seen, so a window
 * learns of a change without polling. The task looks after each pass of the
 * loop, whatever it served (uacUnitWake()).
 *
 * After CTRL-C the binding is dying: the task lets the device go, and while
 * a program still holds one of its modes it serves the commands that program
 * can send, then seals the unit and ends (design §10.4).
 */

#include "glue/uac_glue.h"
#include "binding/uac_apply.h"
#include "common/cls_count.h"
#include "model/uac_error.h"

#define UAC_EP0_TIMEOUT      5000  /* ms per request (behaviour §3) */
#define UAC_POLL_SECONDS     1     /* the Status page's poll of the jack and signal rows (design §14.6) */

/**
 * uacUnitPorts() - Take what the task talks to the device through:
 * neptune.library, the command port, the EP0 pipe and its reply port, and
 * the status listener's port.
 * @unit: the unit.
 *
 * Return: the EP0 pipe; NULL if any of it could not be had, and what was
 * taken stays in the unit for uacUnitClose().
 */
static APTR uacUnitPorts(struct UacUnit *unit)
{
    struct ExecBase *SysBase = unit->uu_Base->nh_SysBase;
    struct Library *ps = OpenLibrary(NEPTUNENAME, NEPTUNE_LIB_MIN_VERSION);
    APTR pipe = NULL;

    unit->uu_NeptuneBase = ps;
    unit->uu_Commands = ps ? CreateMsgPort() : NULL;
    unit->uu_Replies = unit->uu_Commands ? CreateMsgPort() : NULL;
    unit->uu_StatusPort = unit->uu_Replies ? CreateMsgPort() : NULL;
    pipe = unit->uu_StatusPort ? psdAllocPipe(unit->uu_Device, unit->uu_Replies, NULL) : NULL;
    if(pipe)
    {
        psdSetAttrs(PGA_PIPE, pipe,
                    PPA_NakTimeout, TRUE,
                    PPA_NakTimeoutTime, UAC_EP0_TIMEOUT,
                    PPA_AllowRuntPackets, TRUE,
                    TAG_END);
    }
    return pipe;
}

/**
 * uacUnitRequest() - Set the binding up for its bind: the ports' contexts in
 * the unit (the descriptors, the EP0 pipe, the status listener, the Amiga
 * adapters for isochronous transfers, the system and AHI), the port table
 * over them, the settings in force and the user's stored control values.
 * @unit: the unit, its ports taken.
 * @pipe: the EP0 pipe.
 */
static void uacUnitRequest(struct UacUnit *unit, APTR pipe)
{
    struct ExecBase *SysBase = unit->uu_Base->nh_SysBase;
    struct Library *ps = unit->uu_NeptuneBase;
    struct UacSource source = { SysBase, ps, unit->uu_Device, unit->uu_Interface, pipe, NULL };
    struct ClsEp0Psd ep0 = { ps, unit->uu_Device, pipe };
    struct ClsStatusPsd status = { SysBase, ps, unit->uu_Device, unit->uu_Interface, unit->uu_StatusPort, NULL, 0, 0,
                                   { 0 } };
    struct UacAmiga adapters = { EXEC_BASE_NAME, ps, unit->uu_Device, NULL, NULL, NULL };
    struct UacBindRequest request;

    unit->uu_Source = source;
    unit->uu_Ep0 = ep0;
    unit->uu_Status = status;
    unit->uu_Amiga = adapters;
    memset(&request, 0, sizeof(request));
    struct UacPorts ports = { &UacSourceOps, &ClsEp0PsdOps, &ClsStatusPsdOps, &UacAmigaIsoOps, &UacAmigaSystemOps,
                              &UacAmigaAhiOps, &unit->uu_Source, &unit->uu_Ep0, &unit->uu_Status, &unit->uu_Amiga,
                              &unit->uu_Amiga, &unit->uu_Amiga };

    request.ubr_Ports = ports;
    uacUnitSettings(ps, unit, &request.ubr_Settings);
    uacUnitValues(ps, unit);
    request.ubr_Values = unit->uu_Values;
    request.ubr_ValueCount = unit->uu_ValueCount;
    request.ubr_Task = FindTask(NULL);
    request.ubr_ControlSignal = UAC_CONTROL_SIGNAL;
    request.ubr_Protocol = unit->uu_Protocol;
    request.ubr_Unit = unit->uu_Number;
    uacBindingInit(&unit->uu_Binding, &request);
}

/**
 * uacUnitOpen() - Set up what the task needs before it binds: its ports
 * (uacUnitPorts()), the binding (uacUnitRequest()), the Status page's poll
 * timer.
 * @unit: the unit.
 *
 * Return: FALSE if the ports could not be had.
 */
static BOOL uacUnitOpen(struct UacUnit *unit)
{
    APTR pipe = uacUnitPorts(unit);

    if(!pipe)
    {
        return FALSE;
    }
    uacUnitRequest(unit, pipe);
    clsTimerOpen(&unit->uu_Poll, unit->uu_Base->nh_SysBase);
    return TRUE;
}

/**
 * uacUnitClose() - Give back what uacUnitOpen() took, as much as there is.
 * @unit: the unit.
 */
static void uacUnitClose(struct UacUnit *unit)
{
    struct ExecBase *SysBase = unit->uu_Base->nh_SysBase;
    struct Library *ps = unit->uu_NeptuneBase;

    clsTimerClose(&unit->uu_Poll);
    if(ps)
    {
        psdFreePipe(unit->uu_Ep0.cpd_Pipe);
    }
    DeleteMsgPort(unit->uu_StatusPort);
    DeleteMsgPort(unit->uu_Replies);
    DeleteMsgPort(unit->uu_Commands);
    CloseLibrary(ps);
    unit->uu_StatusPort = NULL;
    unit->uu_Replies = NULL;
    unit->uu_Commands = NULL;
    unit->uu_NeptuneBase = NULL;
}

/**
 * uacUnitPollArm() - Send the poll timer for the next second while the
 * Status page watches (design §14.6); it stops by not being sent again.
 * @unit: the unit.
 */
static void uacUnitPollArm(struct UacUnit *unit)
{
    if(unit->uu_Binding.ub_Watching)
    {
        clsTimerArm(&unit->uu_Poll, UAC_POLL_SECONDS, 0);
    }
}

/**
 * uacUnitCommandSignal() - The command port's signal (a loop row).
 * @context: the unit.
 *
 * Return: the signal mask.
 */
static ULONG uacUnitCommandSignal(APTR context)
{
    struct UacUnit *unit = context;

    return 1UL << unit->uu_Commands->mp_SigBit;
}

/**
 * uacUnitWake() - Reply the kept commands that are due (design §14.5): a
 * CTRL_WAIT once the control cache moved past what its sender has seen. The
 * loop's call after each pass: a command, a status message, AHI's controls,
 * the poll or a resume may each have changed the cache.
 * @context: the unit.
 */
static void uacUnitWake(APTR context)
{
    struct UacUnit *unit = context;
    struct ExecBase *SysBase = unit->uu_Base->nh_SysBase;
    struct MinNode *next = NULL;

    for(struct MinNode *node = unit->uu_Kept.mlh_Head; (next = node->mln_Succ); node = next)
    {
        struct UacCommandMessage *message = (struct UacCommandMessage *) node;

        if(uacBindingWaited(&unit->uu_Binding, &message->ucm_Command))
        {
            Remove((struct Node *) node);
            ReplyMsg(&message->ucm_Message);
        }
    }
}

/**
 * uacUnitWakeKept() - Reply one kept command now, if it is still kept: a
 * window takes its CTRL_WAIT back before it closes (UACCMD_WAKE).
 * @unit: the unit.
 * @kept: the kept command's message.
 */
static void uacUnitWakeKept(struct UacUnit *unit, APTR kept)
{
    struct ExecBase *SysBase = unit->uu_Base->nh_SysBase;

    for(struct MinNode *node = unit->uu_Kept.mlh_Head; node->mln_Succ; node = node->mln_Succ)
    {
        if(node == kept)
        {
            Remove((struct Node *) node);
            ReplyMsg((struct Message *) node);
            return;
        }
    }
}

/**
 * uacUnitAnswerKept() - Reply every kept command, as the binding goes.
 * @unit: the unit.
 */
static void uacUnitAnswerKept(struct UacUnit *unit)
{
    struct ExecBase *SysBase = unit->uu_Base->nh_SysBase;
    struct UacCommandMessage *message;

    while((message = (struct UacCommandMessage *) RemHead((struct List *) &unit->uu_Kept)))
    {
        message->ucm_Command.ucd_Result = UACERR_DYING;
        ReplyMsg(&message->ucm_Message);
    }
}

/**
 * uacUnitCommands() - Serve every command in the port (a loop row): the
 * binding's, which it replies or keeps, and the glue's own UACCMD_WAKE.
 * @context: the unit.
 *
 * Return: TRUE: the loop goes on.
 */
static BOOL uacUnitCommands(APTR context)
{
    struct UacUnit *unit = context;
    struct ExecBase *SysBase = unit->uu_Base->nh_SysBase;
    struct UacCommandMessage *message;

    while((message = (struct UacCommandMessage *) GetMsg(unit->uu_Commands)))
    {
        if(message->ucm_Command.ucd_Code == UACCMD_WAKE)
        {
            uacUnitWakeKept(unit, message->ucm_Command.ucd_Arguments.ucd_Wait.uwa_Kept);
            ReplyMsg(&message->ucm_Message);
        }
        else if(uacBindingCommand(&unit->uu_Binding, &message->ucm_Command) == UACCMD_KEPT)
        {
            AddTail((struct List *) &unit->uu_Kept, &message->ucm_Message.mn_Node);
        }
        else
        {
            ReplyMsg(&message->ucm_Message);
        }
    }
    uacUnitPollArm(unit);
    return TRUE;
}

/**
 * uacUnitStatusSignal() - The status listener's port signal (a loop row).
 * @context: the unit.
 *
 * Return: the signal mask.
 */
static ULONG uacUnitStatusSignal(APTR context)
{
    struct UacUnit *unit = context;

    return 1UL << unit->uu_StatusPort->mp_SigBit;
}

/**
 * uacUnitStatus() - Serve the status transfer that came back (a loop row),
 * one per signal: the listener sends the next, and a device gone, whose
 * transfers fail at once, still leaves the loop its CTRL-C between them.
 * @context: the unit.
 *
 * Return: TRUE: the loop goes on.
 */
static BOOL uacUnitStatus(APTR context)
{
    struct UacUnit *unit = context;
    UBYTE message[CLS_STATUS_ROOM];
    LONG length = clsStatusPsdTake(&unit->uu_Status, message, sizeof(message));

    if(length >= 0)
    {
        uacBindingStatus(&unit->uu_Binding, message, (ULONG) length);
    }
    return TRUE;
}

/**
 * uacUnitControls() - Apply what AHI set on the unit's open pairs (a loop
 * row; design §12.3).
 * @context: the unit.
 *
 * Return: TRUE: the loop goes on.
 */
static BOOL uacUnitControls(APTR context)
{
    struct UacUnit *unit = context;

    uacApplyPending(&unit->uu_Binding);
    return TRUE;
}

/**
 * uacUnitPollSignal() - The poll timer's port signal (a loop row); none
 * without a timer.
 * @context: the unit.
 *
 * Return: the signal mask.
 */
static ULONG uacUnitPollSignal(APTR context)
{
    struct UacUnit *unit = context;

    return clsTimerSignal(&unit->uu_Poll);
}

/**
 * uacUnitPoll() - The poll timer came back (a loop row; design §14.6): read
 * the jack and signal rows while the page watches, and send the timer again.
 * @context: the unit.
 *
 * Return: TRUE: the loop goes on.
 */
static BOOL uacUnitPoll(APTR context)
{
    struct UacUnit *unit = context;

    if(clsTimerCame(&unit->uu_Poll) && unit->uu_Binding.ub_Watching)
    {
        uacBindingPoll(&unit->uu_Binding);
    }
    uacUnitPollArm(unit);
    return TRUE;
}

/**
 * uacUnitSettingsChanged() - Read the unit's settings again and put them in
 * force (a loop row; design §14.3).
 * @context: the unit.
 *
 * Return: TRUE: the loop goes on.
 */
static BOOL uacUnitSettingsChanged(APTR context)
{
    struct UacUnit *unit = context;
    struct UacDeviceSettings settings;

    uacUnitSettings(unit->uu_NeptuneBase, unit, &settings);
    uacBindingSettings(&unit->uu_Binding, &settings);
    return TRUE;
}

/**
 * uacUnitResumed() - Write the controls back after a resume (a loop row;
 * design §10.5).
 * @context: the unit.
 *
 * Return: TRUE: the loop goes on.
 */
static BOOL uacUnitResumed(APTR context)
{
    struct UacUnit *unit = context;

    uacBindingResumed(&unit->uu_Binding);
    return TRUE;
}

/**
 * uacUnitDyingCommands() - Serve the commands of a dying unit (a loop row).
 * @context: the unit.
 *
 * Return: TRUE while a program still holds a mode: the loop goes on.
 */
static BOOL uacUnitDyingCommands(APTR context)
{
    struct UacUnit *unit = context;

    uacUnitCommands(unit);
    return uacBindingHolds(&unit->uu_Binding);
}

/* The binding task's loop (design §10.2); CTRL-C, the release, ends it and
   goes last */
static const struct ClsReactorRow UnitLoop[] =
{
    { .crr_Signal = uacUnitCommandSignal, .crr_Handler = uacUnitCommands },
    { .crr_Signal = uacUnitStatusSignal, .crr_Handler = uacUnitStatus },
    { .crr_Mask = UAC_CONTROL_SIGNAL, .crr_Handler = uacUnitControls },
    { .crr_Mask = UAC_SETTINGS_SIGNAL, .crr_Handler = uacUnitSettingsChanged },
    { .crr_Signal = uacUnitPollSignal, .crr_Handler = uacUnitPoll },
    { .crr_Mask = UAC_RESUME_SIGNAL, .crr_Handler = uacUnitResumed },
    { .crr_Mask = SIGBREAKF_CTRL_C },
};

/* The dying task's loop (design §10.4): commands, until no pair is open;
   AHI's controls only signal, and a dying binding applies none. The row
   that ends the loop goes last */
static const struct ClsReactorRow DyingLoop[] =
{
    { .crr_Mask = UAC_CONTROL_SIGNAL, .crr_Handler = uacUnitControls },
    { .crr_Signal = uacUnitCommandSignal, .crr_Handler = uacUnitDyingCommands },
};

/**
 * uacUnitList() - List a bound unit in the base, where the glue finds it, or
 * take it out.
 * @unit: the unit.
 * @listed: TRUE to list it, FALSE to take it out.
 */
void uacUnitList(struct UacUnit *unit, BOOL listed)
{
    struct ExecBase *SysBase = unit->uu_Base->nh_SysBase;
    struct NepAudio2Base *base = unit->uu_Base;

    ObtainSemaphore(&base->nh_Lock);
    if(listed)
    {
        AddTail((struct List *) &base->nh_Units, (struct Node *) &unit->uu_Node);
    }
    else if(unit->uu_Listed)
    {
        Remove((struct Node *) &unit->uu_Node);
    }
    unit->uu_Listed = listed;
    ReleaseSemaphore(&base->nh_Lock);
}

/**
 * uacUnitSeal() - Take no more commands: sealed under the unit semaphore, so
 * no sender finds the unit any more, then every command that came before is
 * served or answered.
 * @unit: the unit, dying, no pair open.
 */
static void uacUnitSeal(struct UacUnit *unit)
{
    struct ExecBase *SysBase = unit->uu_Base->nh_SysBase;

    ObtainSemaphore(&unit->uu_Base->nh_Lock);
    unit->uu_Sealed = TRUE;
    ReleaseSemaphore(&unit->uu_Base->nh_Lock);
    uacUnitCommands(unit);
    uacUnitAnswerKept(unit);
}

/**
 * uacUnitTask() - The binding task (design §10.2, §10.4): bind, publish,
 * serve commands until CTRL-C; then let the device go, serve what a dying
 * binding serves until no program holds a mode, seal the unit, end the
 * release and go. Its unit is in tc_UserData.
 */
void uacUnitTask(void)
{
    struct ExecBase *SysBase = UAC_ABS_EXEC_BASE;
    struct UacUnit *unit = FindTask(NULL)->tc_UserData;

    clsTaskPriorityFloor(&unit->uu_Task, UAC_TASK_PRIORITY);
    NewList((struct List *) &unit->uu_Kept);
    if(uacUnitOpen(unit) && !uacBind(&unit->uu_Binding))
    {
        uacStoreUnit(unit->uu_NeptuneBase, unit);
        uacUnitList(unit, TRUE);
        clsTaskReady(&unit->uu_Task);
        uacPublish(&unit->uu_Binding);
        clsTaskLoop(&unit->uu_Task, UnitLoop, CLS_COUNT(UnitLoop), uacUnitWake, unit);
        uacReleaseBegin(&unit->uu_Binding);
        uacUnitCommands(unit);
        if(uacBindingHolds(&unit->uu_Binding))
        {
            struct Library *ps = unit->uu_NeptuneBase;

            psdAddErrorMsg(RETURN_WARN, (STRPTR) CLASS_NAME,
                           (STRPTR) "Released while a program holds a mode: waiting for it to close.");
            clsTaskLoop(&unit->uu_Task, DyingLoop, CLS_COUNT(DyingLoop), uacUnitWake, unit);
        }
        uacUnitSeal(unit);
        uacReleaseEnd(&unit->uu_Binding);
    }
    uacUnitClose(unit);
    clsTaskGone(&unit->uu_Task);
}
