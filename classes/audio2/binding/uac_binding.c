/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the binding
 *----------------------------------------------------------------------------
 * Ports (design §10). The binding's state machine, its life after bind
 * (suspend, resume, release), the command table the binding task serves
 * through, the dump command, and the status messages' routing. Bind and
 * publish are uac_bind.c's, the pair commands uac_open.c's.
 */

#include "binding/uac_bind.h"
#include "binding/uac_controls.h"
#include "binding/uac_open.h"
#include "binding/uac_watch.h"
#include "common/cls_count.h"
#include "diag/uac_diag.h"
#include "model/uac_error.h"

const struct ClsTransition UacBindingMachine[] =
{
    { UACB_BINDING, UACBE_READY, UACB_READY },
    { UACB_BINDING, UACBE_FAIL, UACB_GONE },
    { UACB_READY, UACBE_RELEASE, UACB_DYING },
    { UACB_DYING, UACBE_EXIT, UACB_GONE },
};

const ULONG UacBindingMachineSize = CLS_COUNT(UacBindingMachine);

const char *const UacBindingStateNames[] = { "binding", "ready", "dying", "gone" };

_Static_assert(CLS_COUNT(UacBindingStateNames) == UACB_STATES, "a name for every binding state");

/**
 * uacBindingInit() - Set a binding up to bind: nothing done, state binding.
 * @binding: the binding, cleared.
 * @request: what the glue gives it; copied.
 */
void uacBindingInit(struct UacBinding *binding, const struct UacBindRequest *request)
{
    binding->ub_Request = *request;
    binding->ub_State = UACB_BINDING;
}

/**
 * uacBindingEvent() - Apply an event to the binding's state machine.
 * @binding: the binding.
 * @event: a UACBE_* event.
 *
 * Return: FALSE if the machine refused it; the state stays.
 */
BOOL uacBindingEvent(struct UacBinding *binding, enum UacBindingEvent event)
{
    return clsTransition(UacBindingMachine, UacBindingMachineSize, &binding->ub_State, event);
}

/**
 * uacBindingHolds() - Tell whether a program holds one of the binding's
 * modes: a pair is open.
 * @binding: the binding.
 *
 * Return: TRUE if one is.
 */
BOOL uacBindingHolds(const struct UacBinding *binding)
{
    for(ULONG i = 0; i < UAC_MAX_PAIRS; i++)
    {
        if(binding->ub_Pairs[i])
        {
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * uacBindingSuspendable() - Tell whether the device may be suspended (design
 * §10.5): never while a program holds a mode, never with the quirk "no
 * suspend" (behaviour §14). Answered from memory: the library asks holding
 * the device, so no command may wait on the task.
 * @binding: the binding.
 *
 * Return: TRUE if it may.
 */
BOOL uacBindingSuspendable(const struct UacBinding *binding)
{
    const struct UacFunction *function = binding->ub_Function;

    return !uacBindingHolds(binding) && !(function && (function->uf_Quirks.uq_Bits & UACQ_NO_SUSPEND));
}

/**
 * uacBindingResumed() - The device came back from suspend (design §10.5): the
 * control cache is written back, the channels first and the masters last,
 * connectors read again, and the status listener started again. Clock rates
 * are lost (behaviour §14); no stream is open, and the next open sets them.
 * @binding: the binding.
 */
void uacBindingResumed(struct UacBinding *binding)
{
    if(binding->ub_State != UACB_READY)
    {
        return;
    }
    uacControlRestore(&binding->ub_Controls);
    uacBindUnstatus(binding);
    uacBindStatus(binding);
    uacBindLog(binding, UACLOG_INFO, "resumed: the controls written back", NULL);
}

/**
 * uacReleaseBegin() - The release's first part (design §10.4 step 2), once
 * the binding is dying: the device is let go at once. EP0 sends nothing
 * more, the status listener stops, and every open pair leaves USB for the
 * timer clock with its RT-ISO
 * handlers freed, so a program plays into silence until it closes (arch
 * §7.5). The task then serves what a dying binding serves until no pair is
 * open, and ends the release.
 * @binding: the binding, dying.
 */
void uacReleaseBegin(struct UacBinding *binding)
{
    clsEp0Gone(&binding->ub_Ep0);
    uacBindUnstatus(binding);
    for(ULONG i = 0; i < UAC_MAX_PAIRS; i++)
    {
        if(binding->ub_Pairs[i])
        {
            uacStreamGone(binding->ub_Pairs[i]);
        }
    }
}

/**
 * uacReleaseEnd() - The release's last part, once no pair is open: undo what
 * bind and publish did (uacUnbind()), and let the binding go.
 * @binding: the binding, dying, its device let go.
 */
void uacReleaseEnd(struct UacBinding *binding)
{
    uacUnbind(binding);
    uacBindingEvent(binding, UACBE_EXIT);
}

/**
 * uacRelease() - Release at once: the device let go, a pair still open
 * closed, then the release ended. For a caller that can't wait for a
 * program's close: the host suite's end of a run.
 * @binding: the binding, dying.
 */
void uacRelease(struct UacBinding *binding)
{
    uacReleaseBegin(binding);
    for(ULONG i = 0; i < UAC_MAX_PAIRS; i++)
    {
        if(binding->ub_Pairs[i])
        {
            uacBindLog(binding, UACLOG_WARNING, "a pair still open was closed at the release", NULL);
            uacClosePair(binding, i);
        }
    }
    uacReleaseEnd(binding);
}

/**
 * uacDumpBinding() - Write the dump (design §15.2): the model's sections,
 * then the binding's states and its open pairs.
 * @binding: the binding.
 * @strbuf: the string buffer.
 */
static void uacDumpBinding(struct UacBinding *binding, struct ClsStrBuf *strbuf)
{
    uacDiagDump(strbuf, binding->ub_Function, binding->ub_Clocks, binding->ub_Map, &binding->ub_Controls);
    struct UacDiagStates states = { UacBindingStateNames[binding->ub_State], &binding->ub_Ep0.ce_Counters,
                                    &binding->ub_Status, &binding->ub_Controls.ucc_Counters,
                                    binding->ub_Store.uss_Lost, binding->ub_Values.uvc_Applied,
                                    binding->ub_Values.uvc_Skipped, binding->ub_Values.uvc_Failed,
                                    binding->ub_Listening ? binding->ub_Function->uf_StatusEndpoint : 0, 0 };

    uacDiagStates(strbuf, &states);
    clsStrBufText(strbuf, "open pairs\n");
    for(ULONG i = 0; i < UAC_MAX_PAIRS; i++)
    {
        if(binding->ub_Pairs[i])
        {
            uacDiagOpenPair(strbuf, i, binding->ub_Pairs[i]);
        }
    }
}

/**
 * uacCommandDump() - Write the dump, or the device summary, into the
 * sender's buffer (design §15); the descriptor set after it when asked.
 * @binding: the binding.
 * @command: UACCMD_DUMP with its buffer, size and flags (UACDUMPF_*).
 *
 * Return: the size the whole text needs.
 */
static LONG uacCommandDump(struct UacBinding *binding, struct UacCommand *command)
{
    const struct UacDumpArguments *arguments = &command->ucd_Arguments.ucd_Dump;
    struct ClsStrBuf strbuf;

    clsStrBufBegin(&strbuf, arguments->uda_Buffer, arguments->uda_Size);
    if(arguments->uda_Flags & UACDUMPF_SUMMARY)
    {
        uacDiagSummary(&strbuf, binding->ub_Function, binding->ub_Clocks, binding->ub_Map,
                       binding->ub_Values.uvc_Failed);
    }
    else
    {
        uacDumpBinding(binding, &strbuf);
    }
    if(arguments->uda_Flags & UACDUMPF_DESCRIPTORS)
    {
        uacDiagSet(&strbuf, &binding->ub_Set);
    }
    return (LONG) strbuf.csb_Needed;
}

/**
 * uacBindingTopRate() - Give the highest rate setting in force (design
 * §14.3): the device's, else the class default, as the glue resolved them.
 * @binding: the binding.
 *
 * Return: Hz.
 */
ULONG uacBindingTopRate(const struct UacBinding *binding)
{
    ULONG top = binding->ub_Request.ubr_Settings.usg_TopRate;

    return top ? top : UAC_TOP_RATE;
}

/**
 * uacBindingSettings() - Take the device's settings, read again after the
 * user saved them, for the binding to use from now on (design §14.3).
 * @binding: the binding.
 * @settings: the settings, resolved against the class defaults.
 *
 * Each field takes effect where the binding next reads it:
 *  - usg_TopRate, the highest rate: at once, in the rates AHI's next
 *    queries are given and in the next open (uacBindingTopRate());
 *  - usg_Latency: at the next open;
 *  - usg_Clock, the clock source chosen on each clock selector: at the next
 *    bind, which builds the clock table from it;
 *  - usg_ForcedOn, usg_ForcedOff, usg_RequestPause and
 *    usg_InterfacePause, the fixes and pauses: at the next bind, which
 *    applies them to the quirk set (uacQuirkForce());
 *  - usg_Unit is the glue's: the unit number the device is given when it
 *    is attached.
 *
 * The next bind is a new binding, after the device is attached again; this
 * one keeps the clock table and quirk set it was bound with.
 */
void uacBindingSettings(struct UacBinding *binding, const struct UacDeviceSettings *settings)
{
    binding->ub_Request.ubr_Settings = *settings;
}

/* One command the task serves */
struct UacCommandRow
{
    LONG (*ucr_Handler)(struct UacBinding *binding, struct UacCommand *command);   /* serves it; returns its result */
    enum UacCommandCode ucr_Code; /* the command it serves */
    BOOL ucr_WhenDying;           /* a dying binding still serves it */
    UBYTE ucr_Pad[2];             /* padding: rounds the size up to a multiple of four bytes */
};

static const struct UacCommandRow Commands[] =
{
    { .ucr_Handler = uacCommandDump, .ucr_Code = UACCMD_DUMP, .ucr_WhenDying = TRUE },
    { .ucr_Handler = uacCommandOpen, .ucr_Code = UACCMD_OPEN, .ucr_WhenDying = FALSE },
    { .ucr_Handler = uacCommandStart, .ucr_Code = UACCMD_START, .ucr_WhenDying = FALSE },
    { .ucr_Handler = uacCommandStop, .ucr_Code = UACCMD_STOP, .ucr_WhenDying = TRUE },
    { .ucr_Handler = uacCommandClose, .ucr_Code = UACCMD_CLOSE, .ucr_WhenDying = TRUE },
    { .ucr_Handler = uacCommandList, .ucr_Code = UACCMD_CTRL_LIST, .ucr_WhenDying = FALSE },
    { .ucr_Handler = uacCommandSet, .ucr_Code = UACCMD_CTRL_SET, .ucr_WhenDying = FALSE },
    { .ucr_Handler = uacCommandWait, .ucr_Code = UACCMD_CTRL_WAIT, .ucr_WhenDying = FALSE },
    { .ucr_Handler = uacCommandStatus, .ucr_Code = UACCMD_STATUS, .ucr_WhenDying = FALSE },
    { .ucr_Handler = uacCommandWatch, .ucr_Code = UACCMD_WATCH, .ucr_WhenDying = FALSE },
    { .ucr_Handler = uacCommandName, .ucr_Code = UACCMD_CTRL_NAME, .ucr_WhenDying = FALSE },
    { .ucr_Handler = uacCommandBands, .ucr_Code = UACCMD_CTRL_BANDS, .ucr_WhenDying = FALSE },
};

/**
 * uacFindCommand() - Find the row of the command table that serves a code.
 * @code: the command's code.
 *
 * Return: the row, or NULL for a code the table lacks.
 */
static const struct UacCommandRow *uacFindCommand(enum UacCommandCode code)
{
    for(ULONG i = 0; i < CLS_COUNT(Commands); i++)
    {
        if(Commands[i].ucr_Code == code)
        {
            return &Commands[i];
        }
    }
    return NULL;
}

/**
 * uacBindingCommand() - Serve a command (design §10.3).
 * @binding: the binding, ready or dying.
 * @command: the command; its result is set.
 *
 * Return: the result: what the command answers, or UACERR_NO_COMMAND, or
 * UACERR_DYING when a dying binding doesn't serve it.
 */
LONG uacBindingCommand(struct UacBinding *binding, struct UacCommand *command)
{
    const struct UacCommandRow *row = uacFindCommand(command->ucd_Code);

    if(!row)
    {
        command->ucd_Result = UACERR_NO_COMMAND;
    }
    else if((binding->ub_State != UACB_READY) && !row->ucr_WhenDying)
    {
        /* a dying binding has let its device go: it serves only what a program that is closing needs */
        command->ucd_Result = UACERR_DYING;
    }
    else
    {
        command->ucd_Result = row->ucr_Handler(binding, command);
    }
    return command->ucd_Result;
}

/**
 * uacStatusClock() - A clock frequency's RANGE changed: the rate list stays
 * as read at bind, the new one comes with the next bind (design §6.1).
 * @binding: the binding.
 * @event: the event.
 */
static void uacStatusClock(struct UacBinding *binding, const struct UacEvent *event)
{
    (void) event;
    uacBindLog(binding, UACLOG_INFO, "a clock's rates changed; they are read again at the next bind", NULL);
}

/**
 * uacStatusSupervisor() - A stream's active alternate or a clock source's
 * validity changed (design §8.6): a clock's validity is read again, once,
 * for the Status page and the pairs; then each open pair checks whether it
 * lost its stream, and sets it up again (uacStreamSupervise()).
 * @binding: the binding.
 * @event: the event.
 */
static void uacStatusSupervisor(struct UacBinding *binding, const struct UacEvent *event)
{
    const struct UacStreamServices *services = &binding->ub_Services;

    if(event->uev_Address.uad_Kind == UACC_CLOCK_VALIDITY)
    {
        uacClockRecheck(&services->usv_Clock, services->usv_Clocks, event->uev_Address.uad_Entity);
    }
    for(ULONG i = 0; i < UAC_MAX_PAIRS; i++)
    {
        if(binding->ub_Pairs[i])
        {
            uacStreamSupervise(binding->ub_Pairs[i], event);
        }
    }
}

/* What each target does with an event; NULL: counted only (the events no
   service wants) */
static void (*const StatusHandlers[UACST_TARGETS])(struct UacBinding *binding, const struct UacEvent *event) =
{
    [UACST_CONTROL] = uacStatusControl,
    [UACST_CLOCK] = uacStatusClock,
    [UACST_SUPERVISOR] = uacStatusSupervisor,
    [UACST_CONNECTOR] = uacStatusControl,
};

/**
 * uacStatusAnswer() - Answer a status message, if the version's messages
 * are answered (design §12.4), and count how that went. A refused answer
 * changes nothing: the message is served all the same.
 * @binding: the binding, ready.
 * @message: the message as it came.
 * @length: its length.
 */
static void uacStatusAnswer(struct UacBinding *binding, const UBYTE *message, ULONG length)
{
    const struct UacCodec *codec = binding->ub_Version->uv_Codec;
    BOOL sent = FALSE;
    LONG error = codec->uco_StatusAnswer ? codec->uco_StatusAnswer(&binding->ub_Wire, message, length, &sent) : 0;

    if(sent)
    {
        binding->ub_Status.usc_Answers++;
        binding->ub_Status.usc_AnswersFailed += error ? 1 : 0;
    }
}

/**
 * uacStatusMessage() - Serve one status message (design §12.4): answer it
 * if the version asks for that, decode it by the version, route it, count
 * it.
 * @binding: the binding, ready.
 * @message: the message as it came.
 * @length: its length.
 */
static void uacStatusMessage(struct UacBinding *binding, const UBYTE *message, ULONG length)
{
    struct UacEvent event;

    binding->ub_Status.usc_Messages++;
    uacStatusAnswer(binding, message, length);
    if(!binding->ub_Version->uv_Status(binding->ub_Function, message, length, &event))
    {
        binding->ub_Status.usc_Dropped++;
        return;
    }
    enum UacStatusTarget target = uacStatusRoute(&event);

    binding->ub_Status.usc_Routed[target]++;
    if(StatusHandlers[target])
    {
        StatusHandlers[target](binding, &event);
    }
}

/**
 * uacBindingStatus() - Serve what a transfer on the status endpoint brought
 * (design §12.4): one message, or, for a version whose messages have a
 * fixed size, each of those it holds; bytes left over are dropped.
 * @binding: the binding, ready.
 * @message: the transfer's bytes.
 * @length: how many.
 */
void uacBindingStatus(struct UacBinding *binding, const UBYTE *message, ULONG length)
{
    ULONG size = binding->ub_Version->uv_StatusBytes;

    if(!size)
    {
        uacStatusMessage(binding, message, length);
        return;
    }
    for(ULONG at = 0; at + size <= length; at += size)
    {
        uacStatusMessage(binding, message + at, size);
    }
}
