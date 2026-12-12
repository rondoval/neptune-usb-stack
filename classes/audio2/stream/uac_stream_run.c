/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: a pair's transport
 *----------------------------------------------------------------------------
 * Ports; uac_stream.h has the terms. The start's steps and their undos
 * (design §8.5, §9.6): the prefill, the mix context's clock and the
 * endpoints, the record half's own handlers only while AHI records; and the
 * full re-setup, which the supervisor uses too.
 */

#include "stream/uac_stream_internal.h"
#include "common/cls_memory.h"
#include "model/uac_error.h"
#include "quirks/uac_quirks.h"

/**
 * uacStartPrefill() - Reset the engine for a start, its ring prefilled
 * (start step).
 * @context: the pair.
 *
 * Return: 0.
 */
static LONG uacStartPrefill(APTR context)
{
    struct UacOpenPair *pair = context;

    uacPlayStart(&pair->uop_Play, &pair->uop_Setup);
    return 0;
}

/**
 * uacStartHandler() - Start one RT-ISO handler.
 * @pair: the pair.
 * @handler: one of its handlers.
 *
 * Return: FALSE if the HCD refused it.
 */
static BOOL uacStartHandler(struct UacOpenPair *pair, APTR handler)
{
    const struct UacStreamServices *services = pair->uop_Services;

    return services->usv_Iso->uio_Start(services->usv_IsoContext, handler) ? FALSE : TRUE;
}

/**
 * uacStopHandler() - Stop one RT-ISO handler.
 * @pair: the pair.
 * @handler: one of its handlers.
 */
static void uacStopHandler(struct UacOpenPair *pair, APTR handler)
{
    const struct UacStreamServices *services = pair->uop_Services;

    services->usv_Iso->uio_Stop(services->usv_IsoContext, handler);
}

/**
 * uacCaptureSide() - Tell whether a handler is the record half's own, its
 * data endpoint's or its synch endpoint's, which run only while AHI
 * records.
 * @pair: the pair.
 * @handler: one of its handlers.
 *
 * Return: TRUE if it is.
 */
static BOOL uacCaptureSide(const struct UacOpenPair *pair, APTR handler)
{
    return (handler == pair->uop_CaptureHandler) || (handler == pair->uop_SynchHandler);
}

/**
 * uacStartCapture() - Start the record half's own handlers while AHI
 * records (design §9.6), so a pair that only plays costs the HCD no IN
 * transfers: the data endpoint, then an adaptive one's synch endpoint.
 * @pair: the pair.
 *
 * Return: FALSE if the HCD refused one; neither runs then.
 */
static BOOL uacStartCapture(struct UacOpenPair *pair)
{
    if(!pair->uop_CaptureHandler || pair->uop_CaptureRuns || !uacPlayStoring(&pair->uop_Play))
    {
        return TRUE;
    }
    if(!uacStartHandler(pair, pair->uop_CaptureHandler))
    {
        return FALSE;
    }
    if(pair->uop_SynchHandler && !uacStartHandler(pair, pair->uop_SynchHandler))
    {
        uacStopHandler(pair, pair->uop_CaptureHandler);
        return FALSE;
    }
    pair->uop_CaptureRuns = TRUE;
    return TRUE;
}

/**
 * uacStopCapture() - Stop the record half's own handlers, if they run: the
 * synch endpoint, then the data endpoint.
 * @pair: the pair.
 */
static void uacStopCapture(struct UacOpenPair *pair)
{
    if(!pair->uop_CaptureRuns)
    {
        return;
    }
    if(pair->uop_SynchHandler)
    {
        uacStopHandler(pair, pair->uop_SynchHandler);
    }
    uacStopHandler(pair, pair->uop_CaptureHandler);
    pair->uop_CaptureRuns = FALSE;
}

/**
 * uacStopOthers() - Stop the handlers that run whenever the pair does, last
 * started first: all but the record half's own.
 * @pair: the pair.
 * @count: how many of its handlers, from the first, were started.
 */
static void uacStopOthers(struct UacOpenPair *pair, ULONG count)
{
    for(ULONG i = count; i--;)
    {
        if(!uacCaptureSide(pair, pair->uop_Handlers[i]))
        {
            uacStopHandler(pair, pair->uop_Handlers[i]);
        }
    }
}

/**
 * uacStopEndpoints() - Stop the RT-ISO handlers, last started first: the
 * record half's own, then the others.
 * @context: the pair.
 */
void uacStopEndpoints(APTR context)
{
    struct UacOpenPair *pair = context;

    uacStopCapture(pair);
    uacStopOthers(pair, pair->uop_HandlerCount);
}

/**
 * uacStartEndpoints() - Start the RT-ISO handlers in their order (start
 * step): those that run whenever the pair does, then the record half's own
 * while AHI records.
 * @context: the pair.
 *
 * Return: 0, or UACERR_ISO; those started are stopped again.
 */
static LONG uacStartEndpoints(APTR context)
{
    struct UacOpenPair *pair = context;

    for(ULONG i = 0; i < pair->uop_HandlerCount; i++)
    {
        if(!uacCaptureSide(pair, pair->uop_Handlers[i]) && !uacStartHandler(pair, pair->uop_Handlers[i]))
        {
            uacStopOthers(pair, i);
            return UACERR_ISO;
        }
    }
    if(!uacStartCapture(pair))
    {
        uacStopOthers(pair, pair->uop_HandlerCount);
        return UACERR_ISO;
    }
    return 0;
}

/**
 * uacStreamCapture() - Start or stop a running pair's own capture endpoints
 * as AHI starts or stops recording (design §9.6). The alternate stays set
 * from the open, so nothing goes to the device.
 * @pair: the pair.
 *
 * Return: 0, or UACERR_ISO if the HCD refused the start.
 */
LONG uacStreamCapture(struct UacOpenPair *pair)
{
    if(!pair->uop_CaptureHandler || (pair->uop_State != UACR_RUNNING))
    {
        return 0;
    }
    if(!uacPlayStoring(&pair->uop_Play))
    {
        uacStopCapture(pair);
        return 0;
    }
    return uacStartCapture(pair) ? 0 : UACERR_ISO;
}

/**
 * uacStartClock() - Put the mix context on its clock (start step): the USB
 * clock, which the OUT hook drives; a record-only pair's timer, whose first
 * pass the cause sends (design §9.9).
 * @context: the pair.
 *
 * Return: 0.
 */
static LONG uacStartClock(APTR context)
{
    struct UacOpenPair *pair = context;
    struct UacPlayback *play = &pair->uop_Play;

    play->upb_Clock = pair->uop_RecordOnly ? UACK_TIMER : UACK_USB;
    if(pair->uop_RecordOnly)
    {
        CLS_ORDER();
        play->upb_Cause(play->upb_Interrupt);
    }
    return 0;
}

/**
 * uacStopClock() - Stop the mix context's clock: a pass caused late does
 * nothing, and the timer, which only the mix context arms, is collected.
 * @context: the pair.
 */
static void uacStopClock(APTR context)
{
    struct UacOpenPair *pair = context;
    const struct UacStreamServices *services = pair->uop_Services;

    pair->uop_Play.upb_Clock = UACK_OFF;
    CLS_ORDER();
    services->usv_System->usy_StopTimer(pair->uop_Timer);
}

static const struct ClsStep StartSteps[] =
{
    { "prefill", uacStartPrefill, NULL },
    { "clock", uacStartClock, uacStopClock },
    { "endpoints", uacStartEndpoints, uacStopEndpoints },
};

/**
 * uacStreamResetup() - Set an open pair's device steps up again (the quirk
 * "full re-setup", behaviour §8; and the supervisor, design §8.6): the
 * order's device steps undone backward and run again, so alternate 0 and
 * the alternate go out again and the handlers are had again. The clock
 * step sets the rate again (design §6.2) only on a domain the pair holds
 * alone; on one other streams hold open it rejoins at the running rate
 * (design §6.3) and writes nothing. The undos release only what the pair
 * holds, so this also follows a re-setup that failed half-way; the open's
 * count is left alone, and close undoes the open in full.
 * @pair: the pair, open, its transport stopped.
 *
 * Return: 0, or the failed step's error: the pair is open without its device
 * steps then, and its next start tries again.
 */
LONG uacStreamResetup(struct UacOpenPair *pair)
{
    const struct UacSteps *device = &pair->uop_Tables->uot_Device;
    ULONG redone = 0;

    clsStepsUndo(device->ust_Steps, device->ust_Count, pair);
    LONG error = clsStepsRun(device->ust_Steps, device->ust_Count, pair, &redone);

    pair->uop_Restart = error ? TRUE : FALSE;
    return error;
}

/**
 * uacStartResetup() - The full re-setup's start step: a restart, or a start
 * after a re-setup that failed, sets the stream up in full again; a first
 * start finds it set up by the open, and a pair the supervisor gave up has
 * nothing to set up.
 * @context: the pair.
 *
 * Return: 0, or the re-setup's error.
 */
static LONG uacStartResetup(APTR context)
{
    struct UacOpenPair *pair = context;

    return (pair->uop_Restart && !pair->uop_GaveUp) ? uacStreamResetup(pair) : 0;
}

/* Start with the quirk "full re-setup", chosen at open (design §8.5, §17.2
   pattern 8): the stream set up again before a restart */
static const struct ClsStep ResetupStartSteps[] =
{
    { "re-setup", uacStartResetup, NULL },
    { "prefill", uacStartPrefill, NULL },
    { "clock", uacStartClock, uacStopClock },
    { "endpoints", uacStartEndpoints, uacStopEndpoints },
};

/* The starts, by the quirk "full re-setup" (uacStartSteps()) */
enum UacStartKind : UBYTE
{
    UACSK_PLAIN,                /* the transport alone */
    UACSK_RESETUP               /* a restart sets the stream up in full first */
};

static const struct UacSteps StartTables[] =
{
    [UACSK_PLAIN] = UAC_STEPS(StartSteps),
    [UACSK_RESETUP] = UAC_STEPS(ResetupStartSteps),
};

/**
 * uacStartSteps() - Choose a pair's start (design §8.5, §17.2 pattern 8):
 * with a re-setup first with the quirk "full re-setup".
 * @function: the model.
 *
 * Return: the start's steps.
 */
const struct UacSteps *uacStartSteps(const struct UacFunction *function)
{
    return &StartTables[(function->uf_Quirks.uq_Bits & UACQ_FULL_RESETUP) ? UACSK_RESETUP : UACSK_PLAIN];
}
