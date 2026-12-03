/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the supervisor
 *----------------------------------------------------------------------------
 * Ports; uac_stream.h has the terms. The supervisor (design §8.6): a status
 * event says a stream's active alternate or its clock's validity changed; a
 * running pair whose stream is lost has it set up again, once, and one that
 * can't be goes to the timer clock.
 */

#include "stream/uac_stream_internal.h"

/**
 * uacStreamAlternateOn() - Give the alternate a pair selected on an
 * interface: its stream's, its implicit partner's, or its record half's own.
 * @pair: the pair.
 * @interface: the interface.
 *
 * Return: the alternate's number, or -1 when the pair runs nothing there.
 */
static LONG uacStreamAlternateOn(const struct UacOpenPair *pair, UacInterfaceNumber interface)
{
    const struct UacPlan *plan = &pair->uop_Plan;

    if(plan->upl_Stream->usi_Interface == interface)
    {
        return plan->upl_Alt->ua_Number;
    }
    if(pair->uop_Implicit && (plan->upl_Partner.usa_Stream->usi_Interface == interface))
    {
        return plan->upl_Partner.usa_Alt->ua_Number;
    }
    return (uacOwnCapture(pair) && (pair->uop_Capture.usa_Stream->usi_Interface == interface))
           ? pair->uop_Capture.usa_Alt->ua_Number : -1;
}

/**
 * uacStreamLost() - Tell whether a status event says a running pair lost
 * its stream (design §8.6): one of its interfaces reads another active
 * alternate than the one it selected (a read that fails says nothing), or
 * its clock source is invalid, as the binding read it again for the event.
 * @pair: the pair, running.
 * @event: the event: an active alternate's or a clock validity's value.
 * @concerned: set TRUE when the event names one of its interfaces or its
 *             clock source.
 *
 * Return: TRUE when the stream is lost.
 */
static BOOL uacStreamLost(const struct UacOpenPair *pair, const struct UacEvent *event, BOOL *concerned)
{
    const struct UacClockCall *call = &pair->uop_Services->usv_Clock;
    const struct UacAddress *address = &event->uev_Address;
    const struct UacDomain *domain = pair->uop_Domain;
    LONG selected = (address->uad_Kind == UACC_ACTIVE_ALTERNATE) ? uacStreamAlternateOn(pair, address->uad_Interface)
                                                                  : -1;
    LONG active = 0;

    if(selected >= 0)
    {
        *concerned = TRUE;
        return !call->ucc_Codec->uco_Get(call->ucc_Context, address, &active) && (active != selected);
    }
    *concerned = (address->uad_Kind == UACC_CLOCK_VALIDITY) && domain && (domain->udm_Source == address->uad_Entity);
    return *concerned && (domain->udm_Valid == UACCV_INVALID);
}

/**
 * uacStreamRecover() - Set a running pair's stream up again (design §8.6):
 * the transport stopped as a stop stops it, the order's device steps undone
 * and run again (uacStreamResetup()), and the transport started again, the
 * directions as they were.
 * @pair: the pair, running.
 *
 * Return: 0, or the error that stopped it: the transport is stopped then.
 */
static LONG uacStreamRecover(struct UacOpenPair *pair)
{
    const struct UacSteps *start = pair->uop_Start;

    /* stop the transport as a stop does: the endpoints stopped, the clock word off and a sent timer request
       collected (the prefill has nothing to undo) */
    clsStepsUndo(start->ust_Steps, pair->uop_StartDone, pair);
    pair->uop_StartDone = 0;
    /* the device steps undone, last first (the handlers freed, the alternates back to 0, the stream closed on its
       clock domain), then run again in the open's order (pitch, the domain opened, the alternates, the handlers) */
    LONG error = uacStreamResetup(pair);

    if(!error)
    {
        /* the transport started on the new setup: the engine reset and its ring prefilled, the clock word set,
           the endpoints started; with the quirk "full re-setup" its first step finds the re-setup done and skips */
        error = clsStepsRun(start->ust_Steps, start->ust_Count, pair, &pair->uop_StartDone);
    }
    /* a failed run has undone the steps before the failed one, but its count names that step: none is done */
    pair->uop_StartDone = error ? 0 : pair->uop_StartDone;
    return error;
}

/**
 * uacStreamGiveUp() - Move a pair whose stream could not be set up again to
 * the timer clock (design §8.6, §9.9), as an unplug does: its handlers
 * freed, the transport started again with no endpoint, then let go, so the
 * mix context moves itself to the timer and the program plays into silence
 * until it closes; a later start is refused.
 * @pair: the pair, running, its transport stopped.
 */
static void uacStreamGiveUp(struct UacOpenPair *pair)
{
    const struct UacSteps *start = pair->uop_Start;

    /* the start below skips its re-setup step (the quirk "full re-setup"): the stream stays given up */
    pair->uop_GaveUp = TRUE;
    /* nothing streams from here on; a re-setup that failed has freed them already */
    uacCloseHandlers(pair);
    /* the transport started again with no endpoint: the engine reset, the clock word set (a record-only pair's
       timer, its first pass caused), so a stop undoes it as it undoes any start; with no handler nothing fails */
    (void) clsStepsRun(start->ust_Steps, start->ust_Count, pair, &pair->uop_StartDone);
    /* only now let go: the pass this causes finds the clock word on USB and moves it to the timer (design §9.9);
       caused before the clock step, it would find it off and do nothing, and no OUT hook would cause another */
    uacPlayReleased(&pair->uop_Play);
    /* running on the timer clock until AHI stops or closes it; a later start is refused, as after an unplug */
    clsTransition(UacPairMachine, UacPairMachineSize, &pair->uop_State, UACRE_FAIL);
    uacStreamLog(pair, UACLOG_WARNING, "the device lost a running stream, which could not be set up again: it "
                 "plays into silence until it is closed");
}

/**
 * uacStreamSupervise() - Check a pair after a status event about an active
 * alternate or a clock's validity (design §8.6): a running pair whose
 * stream the event shows lost has it set up again, once; if that fails, the
 * pair goes to the timer clock. Counted for the dump.
 * @pair: the pair.
 * @event: the event; for a clock's validity, the binding has read it again.
 */
void uacStreamSupervise(struct UacOpenPair *pair, const struct UacEvent *event)
{
    struct UacSupervision *supervision = &pair->uop_Supervision;
    BOOL concerned = FALSE;

    if(pair->uop_State != UACR_RUNNING)
    {
        return;
    }
    BOOL lost = uacStreamLost(pair, event, &concerned);

    supervision->usp_Checked += concerned ? 1 : 0;
    if(!lost)
    {
        return;
    }
    /* one try per event; a failed one leaves the transport stopped, and the pair goes to the timer clock */
    if(!uacStreamRecover(pair))
    {
        supervision->usp_Recovered++;
        return;
    }
    supervision->usp_Failed++;
    uacStreamGiveUp(pair);
}
