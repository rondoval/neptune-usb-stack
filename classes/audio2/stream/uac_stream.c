/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the stream service
 *----------------------------------------------------------------------------
 * Ports; uac_stream.h has the terms, uac_stream_internal.h the parts. A
 * pair's state machine, and its sequence (design §8.5): open, start, stop
 * and close run the parts' step tables, chosen at open, and move the
 * machine; a release lets the pair's device go.
 */

#include "stream/uac_stream_internal.h"
#include "model/uac_error.h"

const struct ClsTransition UacPairMachine[] =
{
    { UACR_CLOSED, UACRE_OPEN, UACR_OPEN },
    { UACR_OPEN, UACRE_START, UACR_RUNNING },
    { UACR_OPEN, UACRE_CLOSE, UACR_CLOSED },
    { UACR_RUNNING, UACRE_STOP, UACR_OPEN },
    { UACR_RUNNING, UACRE_CLOSE, UACR_CLOSED },
    { UACR_RUNNING, UACRE_UNPLUG, UACR_TIMER },
    { UACR_RUNNING, UACRE_FAIL, UACR_TIMER },
    { UACR_TIMER, UACRE_STOP, UACR_OPEN },
    { UACR_TIMER, UACRE_CLOSE, UACR_CLOSED },
};

const ULONG UacPairMachineSize = CLS_COUNT(UacPairMachine);

/**
 * uacStreamLog() - Write a line to the class's log.
 * @pair: the pair.
 * @level: a UACLOG_* level.
 * @text: the line.
 */
void uacStreamLog(const struct UacOpenPair *pair, ULONG level, const char *text)
{
    const struct UacStreamServices *services = pair->uop_Services;

    services->usv_System->usy_Log(services->usv_SystemContext, level, text);
}

/**
 * uacStreamOpen() - Open a pair (design §8.5), in the order its model says.
 * @pair: the pair, cleared.
 * @services: what it runs on.
 * @request: what it is opened with; copied.
 *
 * Return: 0, or the failed step's error: the steps done are undone.
 */
LONG uacStreamOpen(struct UacOpenPair *pair, const struct UacStreamServices *services,
                   const struct UacOpenRequest *request)
{
    pair->uop_Services = services;
    pair->uop_Request = *request;
    pair->uop_Tables = uacOpenTables(services->usv_Clock.ucc_Function);
    pair->uop_Start = uacStartSteps(services->usv_Clock.ucc_Function);
    const struct UacSteps *open = &pair->uop_Tables->uot_Open;
    LONG error = clsStepsRun(open->ust_Steps, open->ust_Count, pair, &pair->uop_OpenDone);

    if(error)
    {
        pair->uop_OpenDone = 0;
        return error;
    }
    clsTransition(UacPairMachine, UacPairMachineSize, &pair->uop_State, UACRE_OPEN);
    return 0;
}

/**
 * uacStreamPass() - Set the pass length and the low water from AHI's player
 * rate (design §9.2): at Start, and at AHI's Update, from its caller.
 * @pair: the pair, open.
 * @playerFreq: AHI's player rate, 16.16 Hz.
 */
void uacStreamPass(struct UacOpenPair *pair, ULONG playerFreq)
{
    uacPlayPass(&pair->uop_Play, pair->uop_Request.uor_Rate, playerFreq);
}

/**
 * uacStreamDirections() - Put the directions that run in force: AHI's hooks
 * while playing, the sampler while recording (design §9.7).
 * @pair: the pair.
 * @directions: AHISF_PLAY and AHISF_RECORD bits.
 */
static void uacStreamDirections(struct UacOpenPair *pair, ULONG directions)
{
    pair->uop_Directions = (UBYTE) directions;
    pair->uop_Play.upb_Playing = (directions & AHISF_PLAY) ? TRUE : FALSE;
    pair->uop_Play.upb_Capture.ucp_Recording = (directions & AHISF_RECORD) ? TRUE : FALSE;
}

/**
 * uacStreamAdd() - Start a direction on a running pair: a recording starts
 * the record half's own endpoint, and is refused if the HCD refuses it.
 * @pair: the pair, running.
 * @playerFreq: AHI's player rate, 16.16 Hz.
 * @directions: AHISF_PLAY and AHISF_RECORD bits.
 *
 * Return: 0, or UACERR_ISO: the directions are as they were then.
 */
static LONG uacStreamAdd(struct UacOpenPair *pair, ULONG playerFreq, ULONG directions)
{
    ULONG before = pair->uop_Directions;

    uacStreamPass(pair, playerFreq);
    uacStreamDirections(pair, before | directions);
    LONG error = uacStreamCapture(pair);

    if(error)
    {
        uacStreamDirections(pair, before);
    }
    return error;
}

/**
 * uacStreamStart() - Start a direction of an open pair (design §8.5): the
 * first one starts the transport (the pass length and low water from the
 * player rate, the ring prefilled, the endpoints started: the record half's
 * own only while it records), which runs while either does; a
 * playing pair's OUT stream clocks a recording too.
 * @pair: the pair, open or running.
 * @playerFreq: AHI's player rate, 16.16 Hz.
 * @directions: AHISF_PLAY and AHISF_RECORD bits.
 *
 * Return: 0, UACERR_NO_RECORD for a pair without a record half,
 * UACERR_DYING for a stopped pair whose device is gone or whose stream the
 * supervisor gave up, or the failed step's error: nothing runs then.
 */
LONG uacStreamStart(struct UacOpenPair *pair, ULONG playerFreq, ULONG directions)
{
    const struct UacSteps *start = pair->uop_Start;

    if((directions & AHISF_RECORD) && !pair->uop_Play.upb_Capture.ucp_Ring)
    {
        return UACERR_NO_RECORD;
    }
    if((pair->uop_State == UACR_OPEN) && (pair->uop_Gone || pair->uop_Play.upb_Released))
    {
        return UACERR_DYING;
    }
    if(pair->uop_State == UACR_RUNNING)
    {
        return uacStreamAdd(pair, playerFreq, directions);
    }
    if(pair->uop_State != UACR_OPEN)
    {
        return UACERR_NOT_OPEN;
    }
    uacStreamPass(pair, playerFreq);
    uacStreamDirections(pair, directions);
    LONG error = clsStepsRun(start->ust_Steps, start->ust_Count, pair, &pair->uop_StartDone);

    if(error)
    {
        pair->uop_StartDone = 0;
        uacStreamDirections(pair, 0);
        return error;
    }
    clsTransition(UacPairMachine, UacPairMachineSize, &pair->uop_State, UACRE_START);
    return 0;
}

/**
 * uacStreamStop() - Stop directions of a running pair, on the USB clock or
 * the timer's; the last one stops the transport: the start undone, the
 * endpoints in reverse order (design §8.5); one that leaves the other running
 * stops the record half's own endpoint once its data isn't kept. A pair that
 * isn't running is left alone.
 * @pair: the pair.
 * @directions: AHISF_PLAY and AHISF_RECORD bits.
 */
void uacStreamStop(struct UacOpenPair *pair, ULONG directions)
{
    if((pair->uop_State != UACR_RUNNING) && (pair->uop_State != UACR_TIMER))
    {
        return;
    }
    uacStreamDirections(pair, pair->uop_Directions & ~directions);
    if(pair->uop_Directions)
    {
        uacStreamCapture(pair);
    }
    else if(clsTransition(UacPairMachine, UacPairMachineSize, &pair->uop_State, UACRE_STOP))
    {
        clsStepsUndo(pair->uop_Start->ust_Steps, pair->uop_StartDone, pair);
        pair->uop_StartDone = 0;
        pair->uop_Restart = TRUE;
    }
}

/**
 * uacStreamGone() - Let a pair's device go, at the release (design §9.9,
 * §10.4): a running pair leaves USB for the timer clock, so the program
 * plays into silence until it closes; the RT-ISO handlers are stopped and
 * freed at once; at close nothing goes to the device.
 * @pair: the pair, open or running.
 */
void uacStreamGone(struct UacOpenPair *pair)
{
    pair->uop_Gone = TRUE;
    if(pair->uop_State == UACR_RUNNING)
    {
        uacPlayReleased(&pair->uop_Play);
        clsTransition(UacPairMachine, UacPairMachineSize, &pair->uop_State, UACRE_UNPLUG);
    }
    uacStopEndpoints(pair);
    uacCloseHandlers(pair);
}

/**
 * uacStreamClose() - Close a pair: stopped if it runs, then its open undone
 * (design §8.5).
 * @pair: the pair, open or running.
 */
void uacStreamClose(struct UacOpenPair *pair)
{
    uacStreamStop(pair, UAC_DIRECTIONS);
    if(clsTransition(UacPairMachine, UacPairMachineSize, &pair->uop_State, UACRE_CLOSE))
    {
        clsStepsUndo(pair->uop_Tables->uot_Open.ust_Steps, pair->uop_OpenDone, pair);
        pair->uop_OpenDone = 0;
    }
}
