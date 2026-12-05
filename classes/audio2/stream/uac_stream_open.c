/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: a pair's open
 *----------------------------------------------------------------------------
 * Ports; uac_stream.h has the terms. The open's steps and their undos
 * (design §8.5): the plan, the engine's memory, pitch, the clock, the valid
 * alternates, the alternates and the RT-ISO handlers; and each open order's
 * tables, its open's and its re-setup's.
 */

#include "stream/uac_stream_internal.h"
#include "model/uac_error.h"
#include "quirks/uac_quirks.h"

#define UAC_ZERO_ALT     0          /* alternate 0: no endpoint, no bandwidth */
#define UAC_PITCH_ON     1          /* the pitch control's value that enables it */

/* The hook entries each kind of handler runs (design §9.3-9.5) */
const struct UacIsoEntries UacIsoKinds[UACI_KINDS] =
{
    [UACI_OUT_NOMINAL] = { uacOutNominal, uacOutDone, uacReleaseHook },
    [UACI_OUT_EXPLICIT] = { uacOutExplicit, uacOutDone, uacReleaseHook },
    [UACI_OUT_IMPLICIT] = { uacOutImplicit, uacOutDone, uacReleaseHook },
    [UACI_FEEDBACK] = { uacFeedbackRequest, uacFeedbackDone, uacReleaseHook },
    [UACI_PARTNER] = { uacPartnerRequest, uacPartnerDone, uacReleaseHook },
    [UACI_CAPTURE] = { uacCaptureRequest, uacCaptureDone, uacReleaseHook },
    [UACI_SYNCH] = { uacSynchRequest, uacSynchDone, uacReleaseHook },
};

/**
 * uacPairStream() - The stream a pair is opened on: its playback, or a
 * record-only pair's record stream.
 * @pair: the pair.
 *
 * Return: the stream.
 */
static const struct UacStreamIf *uacPairStream(const struct UacOpenPair *pair)
{
    return pair->uop_Request.uor_Playback ? pair->uop_Request.uor_Playback : pair->uop_Request.uor_Record;
}

/**
 * uacPairFunction() - The model a pair is opened on.
 * @pair: the pair.
 *
 * Return: the model.
 */
static const struct UacFunction *uacPairFunction(const struct UacOpenPair *pair)
{
    return pair->uop_Services->usv_Clock.ucc_Function;
}

/**
 * uacOpenPlan() - Plan the pair (open step; uacStreamPlanPair()), and log a
 * playback whose device clock will drift against it.
 * @context: the pair.
 *
 * Return: 0, or UACERR_NO_PLAN.
 */
static LONG uacOpenPlan(APTR context)
{
    struct UacOpenPair *pair = context;
    LONG error = uacStreamPlanPair(pair, uacPairFunction(pair));

    if(!error && uacStreamDrifts(pair))
    {
        uacStreamLog(pair, UACLOG_WARNING, "asynchronous playback with neither feedback nor a capture partner: "
                     "paced at the nominal rate, the device's clock will drift against it");
    }
    return error;
}

/**
 * uacCloseRings() - Free the timer, the mix context and the engine's block.
 * @context: the pair.
 */
static void uacCloseRings(APTR context)
{
    struct UacOpenPair *pair = context;
    const struct UacStreamServices *services = pair->uop_Services;
    const struct UacSystemOps *system = services->usv_System;

    system->usy_FreeTimer(services->usv_SystemContext, pair->uop_Timer);
    system->usy_FreeInterrupt(services->usv_SystemContext, pair->uop_Interrupt);
    system->usy_Free(services->usv_SystemContext, pair->uop_Block);
    pair->uop_Timer = NULL;
    pair->uop_Interrupt = NULL;
    pair->uop_Block = NULL;
}

/**
 * uacOpenRings() - Allocate the engine's block in Fast RAM, its mix context
 * and the timer clock's timer, and set the engine up (open step): there is
 * always a clock (design §9.9).
 * @context: the pair.
 *
 * Return: 0, or UACERR_NO_MEMORY.
 */
static LONG uacOpenRings(APTR context)
{
    struct UacOpenPair *pair = context;
    const struct UacStreamServices *services = pair->uop_Services;
    const struct UacSystemOps *system = services->usv_System;
    struct UacPlayback *play = &pair->uop_Play;
    const struct UacFormat *format = &pair->uop_Plan.upl_Alt->ua_Format;
    struct UacPlayLayout layout;

    uacPlayLayout(&pair->uop_Setup, &layout);
    pair->uop_Block = system->usy_AllocFast(services->usv_SystemContext, layout.uly_Size);
    pair->uop_Interrupt = pair->uop_Block ? system->usy_MakeInterrupt(services->usv_SystemContext, uacMixPass, play)
                                          : NULL;
    pair->uop_Timer = pair->uop_Interrupt ? system->usy_MakeTimer(services->usv_SystemContext, pair->uop_Interrupt)
                                          : NULL;
    if(!pair->uop_Timer)
    {
        uacCloseRings(pair);
        return UACERR_NO_MEMORY;
    }
    uacPlayInit(play, &pair->uop_Setup, pair->uop_Block);
    play->upb_Cause = system->usy_Cause;
    play->upb_Interrupt = pair->uop_Interrupt;
    play->upb_Timer = pair->uop_Timer;
    play->upb_Arm = system->usy_ArmTimer;
    play->upb_Mix = pair->uop_Request.uor_Mix;
    play->upb_Audio = pair->uop_Request.uor_Audio;
    play->upb_Convert = uacPlayConverter(pair->uop_Request.uor_SampleBits, format->ufo_Subslot, FALSE);
    play->upb_ConvertSetup.ucv_Route = pair->uop_Route;
    play->upb_ConvertSetup.ucv_InChannels = pair->uop_Request.uor_Slots;
    play->upb_ConvertSetup.ucv_OutChannels = format->ufo_Channels;
    return 0;
}

/**
 * uacOpenPitch() - Enable pitch on the data endpoint, if it has a writable
 * pitch control and the quirk "no pitch" is clear (open step; behaviour §8).
 * Pitch lets an adaptive endpoint follow small changes of the rate it is
 * fed at.
 * @context: the pair.
 *
 * Return: 0: a device that refuses keeps its pitch off.
 */
static LONG uacOpenPitch(APTR context)
{
    struct UacOpenPair *pair = context;
    const struct UacClockCall *call = &pair->uop_Services->usv_Clock;
    const struct UacAlt *alt = pair->uop_Plan.upl_Alt;
    struct UacAddress address = { .uad_Kind = UACC_PITCH, .uad_Endpoint = alt->ua_Data.uep_Address };

    if((alt->ua_Pitch & UACA_WRITE) && !(uacPairFunction(pair)->uf_Quirks.uq_Bits & UACQ_NO_PITCH))
    {
        call->ucc_Codec->uco_Set(call->ucc_Context, &address, UAC_PITCH_ON);
    }
    return 0;
}

/**
 * uacZeroAlternate() - Select alternate 0 of an interface, unless the quirk
 * "never alternate 0" says no (behaviour §8).
 * @pair: the pair.
 * @interface: the interface.
 */
static void uacZeroAlternate(struct UacOpenPair *pair, UacInterfaceNumber interface)
{
    if(!(uacPairFunction(pair)->uf_Quirks.uq_Bits & UACQ_NEVER_ALT0))
    {
        clsEp0SetAlternate(pair->uop_Services->usv_Clock.ucc_Ep0, interface, UAC_ZERO_ALT);
    }
}

/**
 * uacDropCapture() - Leave the pair playing only: its record half can't be
 * set up.
 * @pair: the pair.
 */
static void uacDropCapture(struct UacOpenPair *pair)
{
    pair->uop_Capture.usa_Alt = NULL;
    pair->uop_Play.upb_Capture.ucp_Ring = NULL;
}

/**
 * uacOpenEndpointRates() - Tell the pair's data endpoints the rate, on a
 * domain whose rate is set there (design §6.4): the pair's stream's, an
 * implicit partner's, and a record half's on an interface of its own. A
 * record half that doesn't take it leaves the pair playing only, as one
 * whose alternate can't be selected does.
 * @pair: the pair, open on its domain; in the order that selects the
 *        alternates first.
 * @domain: the domain.
 *
 * Return: 0, or the error of the pair's stream's endpoint or its partner's.
 */
static LONG uacOpenEndpointRates(struct UacOpenPair *pair, struct UacDomain *domain)
{
    const struct UacStreamServices *services = pair->uop_Services;
    LONG error = uacClockEndpointRate(&services->usv_Clock, services->usv_Clocks, domain, pair->uop_Plan.upl_Alt);

    if(!error && pair->uop_Implicit)
    {
        error = uacClockEndpointRate(&services->usv_Clock, services->usv_Clocks, domain,
                                     pair->uop_Plan.upl_Partner.usa_Alt);
    }
    if(!error && uacOwnCapture(pair) && pair->uop_Selected &&
       uacClockEndpointRate(&services->usv_Clock, services->usv_Clocks, domain, pair->uop_Capture.usa_Alt))
    {
        uacZeroAlternate(pair, pair->uop_Capture.usa_Stream->usi_Interface);
        uacDropCapture(pair);
    }
    return error;
}

/**
 * uacOpenClock() - Open the stream on its clock domain (open step; design
 * §6.2 to §6.4): the first stream sets the rate, and a domain whose rate is
 * set on the endpoints tells them (uacOpenEndpointRates()).
 * @context: the pair.
 *
 * Return: 0, or UACERR_CLOCK when the rate can't be set or the domain runs at
 * another one.
 */
static LONG uacOpenClock(APTR context)
{
    struct UacOpenPair *pair = context;
    struct UacClockTable *clocks = pair->uop_Services->usv_Clocks;
    UacDomainRef ref = uacClockStreamRef(clocks, uacPairFunction(pair), uacPairStream(pair));
    struct UacDomain *domain = ref ? &clocks->uck_Domains[UAC_INDEX(ref)] : NULL;
    ULONG running = 0;

    if(!domain || uacClockOpen(&pair->uop_Services->usv_Clock, domain, pair->uop_Request.uor_Rate, &running))
    {
        return UACERR_CLOCK;
    }
    if((running != pair->uop_Request.uor_Rate) || uacOpenEndpointRates(pair, domain))
    {
        uacClockClose(domain);
        return UACERR_CLOCK;
    }
    pair->uop_Domain = domain;
    return 0;
}

/**
 * uacCloseClock() - Close the stream on its domain, if it holds it open.
 * @context: the pair.
 */
static void uacCloseClock(APTR context)
{
    struct UacOpenPair *pair = context;

    if(pair->uop_Domain)
    {
        uacClockClose(pair->uop_Domain);
        pair->uop_Domain = NULL;
    }
}

/**
 * uacValidMask() - Read which of a stream's alternates the device says it
 * can't run at the rate now set (ADC 2.0 §5.2.6.1.2; design §8.2,
 * behaviour §5). The stream's Valid Alternate Settings control answers a
 * bitmap, bit N set while alternate N works at the current rate; selecting
 * one that doesn't stalls SET_INTERFACE. The codec gives the bitmap as a
 * number.
 * @pair: the pair, its clock set, alternate 0 selected.
 * @stream: the stream.
 *
 * Return: the bitmap turned round, bit N set for each alternate the plan is
 * to leave out; 0, leaving none out, when the stream has no such control or
 * its read fails.
 */
static ULONG uacValidMask(const struct UacOpenPair *pair, const struct UacStreamIf *stream)
{
    const struct UacClockCall *call = &pair->uop_Services->usv_Clock;
    struct UacAddress address = { .uad_Kind = UACC_VALID_ALTERNATES, .uad_Interface = stream->usi_Interface };
    LONG valid = 0;

    if(!(stream->usi_ValidAlts & UACA_READ) || call->ucc_Codec->uco_Get(call->ucc_Context, &address, &valid))
    {
        return 0;
    }
    return ~(ULONG) valid;
}

/**
 * uacOpenValidAlts() - Ask the device which alternates work at the rate
 * just set (open step, only in the open order of the quirk "valid
 * alternates", which sets the rate first; design §8.2): for the pair's
 * stream, and for a record half on an interface of its own. The plan step
 * after it leaves the others out; a mask that leaves none is a firmware
 * bug, and the plan then ignores it. A record-only pair's record stream is
 * the pair's stream, so it is read once, as the pair's.
 * @context: the pair, its clock set.
 *
 * Return: 0: a control that can't be read leaves every alternate in.
 */
static LONG uacOpenValidAlts(APTR context)
{
    struct UacOpenPair *pair = context;
    const struct UacStreamIf *record = pair->uop_Request.uor_Record;

    pair->uop_Invalid[UACV_PAIR] = uacValidMask(pair, uacPairStream(pair));
    pair->uop_Invalid[UACV_RECORD] = (record && (record != uacPairStream(pair))) ? uacValidMask(pair, record) : 0;
    return 0;
}

/**
 * uacOwnCapture() - Tell whether the record half runs on its own interface
 * and endpoint, apart from the implicit partner and from the pair's stream
 * (a record-only pair's is its record stream).
 * @pair: the pair.
 *
 * Return: TRUE if it does.
 */
BOOL uacOwnCapture(const struct UacOpenPair *pair)
{
    return pair->uop_Capture.usa_Alt && !pair->uop_SharedCapture && !pair->uop_RecordOnly;
}

/**
 * uacOpenAlternate() - Select the playback's alternate, the implicit
 * partner's, and the record half's (open step); a record half that can't be
 * selected leaves the pair playing only.
 * @context: the pair.
 *
 * Return: 0, or UACERR_ALTERNATE; the playback is back on alternate 0 then.
 */
static LONG uacOpenAlternate(APTR context)
{
    struct UacOpenPair *pair = context;
    struct ClsEp0 *ep0 = pair->uop_Services->usv_Clock.ucc_Ep0;
    const struct UacPlan *plan = &pair->uop_Plan;

    if(clsEp0SetAlternate(ep0, plan->upl_Stream->usi_Interface, plan->upl_Alt->ua_Number))
    {
        return UACERR_ALTERNATE;
    }
    if(pair->uop_Implicit &&
       clsEp0SetAlternate(ep0, plan->upl_Partner.usa_Stream->usi_Interface, plan->upl_Partner.usa_Alt->ua_Number))
    {
        uacZeroAlternate(pair, plan->upl_Stream->usi_Interface);
        return UACERR_ALTERNATE;
    }
    if(uacOwnCapture(pair) &&
       clsEp0SetAlternate(ep0, pair->uop_Capture.usa_Stream->usi_Interface, pair->uop_Capture.usa_Alt->ua_Number))
    {
        uacDropCapture(pair);
    }
    pair->uop_Selected = TRUE;
    return 0;
}

/**
 * uacCloseAlternate() - Back to alternate 0, the partner's interface too, if
 * the alternates are selected; nothing once the device was let go.
 * @context: the pair.
 */
static void uacCloseAlternate(APTR context)
{
    struct UacOpenPair *pair = context;

    if(!pair->uop_Selected || pair->uop_Gone)
    {
        return;
    }
    pair->uop_Selected = FALSE;
    uacZeroAlternate(pair, pair->uop_Plan.upl_Stream->usi_Interface);
    if(pair->uop_Implicit)
    {
        uacZeroAlternate(pair, pair->uop_Plan.upl_Partner.usa_Stream->usi_Interface);
    }
    if(uacOwnCapture(pair))
    {
        uacZeroAlternate(pair, pair->uop_Capture.usa_Stream->usi_Interface);
    }
}

/**
 * uacCloseHandlers() - Free the RT-ISO handlers it holds.
 * @context: the pair.
 */
void uacCloseHandlers(APTR context)
{
    struct UacOpenPair *pair = context;
    const struct UacStreamServices *services = pair->uop_Services;

    while(pair->uop_HandlerCount)
    {
        services->usv_Iso->uio_Free(services->usv_IsoContext, pair->uop_Handlers[--pair->uop_HandlerCount]);
    }
    pair->uop_CaptureHandler = NULL;
    pair->uop_SynchHandler = NULL;
    pair->uop_CaptureRuns = FALSE;
}

/**
 * uacAddHandler() - Allocate one RT-ISO handler and keep it in start order;
 * an OUT one with its prefetch, the synch endpoint's own.
 * @pair: the pair.
 * @stream: its stream.
 * @alt: its alternate.
 * @endpoint: the endpoint address.
 * @kind: a UACI_* kind.
 *
 * Return: TRUE if it was had.
 */
static BOOL uacAddHandler(struct UacOpenPair *pair, const struct UacStreamIf *stream, const struct UacAlt *alt,
                          UacEndpointAddress endpoint, enum UacIsoKind kind)
{
    const struct UacStreamServices *services = pair->uop_Services;
    ULONG prefetch = (kind == UACI_SYNCH) ? pair->uop_SynchPrefetch : pair->uop_Setup.ups_Prefetch;
    APTR handler = services->usv_Iso->uio_Alloc(services->usv_IsoContext, stream->usi_Interface, alt->ua_Number,
                                                endpoint, &UacIsoKinds[kind], &pair->uop_Play, prefetch);

    if(handler)
    {
        pair->uop_Handlers[pair->uop_HandlerCount++] = handler;
    }
    return handler ? TRUE : FALSE;
}

/**
 * uacAddPartner() - Allocate the implicit partner's handler.
 * @pair: the pair, implicit.
 *
 * Return: TRUE if it was had.
 */
static BOOL uacAddPartner(struct UacOpenPair *pair)
{
    const struct UacStreamAlt *partner = &pair->uop_Plan.upl_Partner;

    return uacAddHandler(pair, partner->usa_Stream, partner->usa_Alt, partner->usa_Alt->ua_Data.uep_Address,
                         UACI_PARTNER);
}

/**
 * uacAddOut() - Allocate the playback's data handler, its hooks by its
 * pacing, and its feedback endpoint's when the pacing is explicit.
 * @pair: the pair.
 *
 * Return: TRUE if they were had.
 */
static BOOL uacAddOut(struct UacOpenPair *pair)
{
    static const enum UacIsoKind Kinds[UACPC_KINDS] = { UACI_OUT_NOMINAL, UACI_OUT_EXPLICIT, UACI_OUT_IMPLICIT };
    const struct UacPlan *plan = &pair->uop_Plan;
    const struct UacAlt *alt = plan->upl_Alt;
    enum UacPacing pacing = pair->uop_Setup.ups_Pacing;

    return uacAddHandler(pair, plan->upl_Stream, alt, alt->ua_Data.uep_Address, Kinds[pacing]) &&
           ((pacing != UACPC_EXPLICIT) ||
            uacAddHandler(pair, plan->upl_Stream, alt, alt->ua_Feedback.uep_Address, UACI_FEEDBACK));
}

/**
 * uacAddPlayback() - Allocate the playback's handlers in the order they
 * start: its own (uacAddOut()), and an implicit pair's partner, the capture
 * endpoint whose packets pace it. The partner goes first, so the OUT hook
 * has IN data to pace from (behaviour §6); the devices that need the
 * playback to start first have the quirk "playback first" (the Behringer
 * family, AlphaTheta EUPHONIA, Roland).
 * @pair: the pair, with a playback stream.
 *
 * Return: TRUE if they were had.
 */
static BOOL uacAddPlayback(struct UacOpenPair *pair)
{
    BOOL playbackFirst = (uacPairFunction(pair)->uf_Quirks.uq_Bits & UACQ_PLAYBACK_FIRST) ? TRUE : FALSE;

    if(!pair->uop_Implicit)
    {
        return uacAddOut(pair);
    }
    return playbackFirst ? (uacAddOut(pair) && uacAddPartner(pair)) : (uacAddPartner(pair) && uacAddOut(pair));
}

/**
 * uacAddSynch() - Allocate the record stream's synch handler, if it is
 * adaptive with a synch endpoint (design §8.3).
 * @pair: the pair, its record stream in uop_Capture.
 *
 * Return: the handler, or NULL when it isn't needed or wasn't had (the
 * stream's synch packet length tells which).
 */
static APTR uacAddSynch(struct UacOpenPair *pair)
{
    const struct UacStreamAlt *capture = &pair->uop_Capture;

    if(!pair->uop_Setup.ups_Capture.ucq_SynchBytes ||
       !uacAddHandler(pair, capture->usa_Stream, capture->usa_Alt, capture->usa_Alt->ua_Feedback.uep_Address,
                      UACI_SYNCH))
    {
        return NULL;
    }
    return pair->uop_Handlers[pair->uop_HandlerCount - 1];
}

/**
 * uacAddCapture() - Allocate the record half's handlers when it has an
 * endpoint of its own, its data endpoint's and an adaptive one's synch
 * endpoint's, and keep them apart: they start only while their data is kept
 * (uacStartCapture()).
 * @pair: the pair.
 *
 * Return: TRUE if they were had or aren't needed.
 */
static BOOL uacAddCapture(struct UacOpenPair *pair)
{
    const struct UacStreamAlt *capture = &pair->uop_Capture;

    if(!uacOwnCapture(pair))
    {
        return TRUE;
    }
    if(!uacAddHandler(pair, capture->usa_Stream, capture->usa_Alt, capture->usa_Alt->ua_Data.uep_Address,
                      UACI_CAPTURE))
    {
        return FALSE;
    }
    pair->uop_CaptureHandler = pair->uop_Handlers[pair->uop_HandlerCount - 1];
    pair->uop_SynchHandler = uacAddSynch(pair);
    return pair->uop_SynchHandler || !pair->uop_Setup.ups_Capture.ucq_SynchBytes;
}

/**
 * uacAddRecordOnly() - Allocate a record-only pair's handlers: its record
 * endpoint, and an adaptive one's synch endpoint. Both run while the pair
 * does.
 * @pair: the pair, record-only.
 *
 * Return: TRUE if they were had.
 */
static BOOL uacAddRecordOnly(struct UacOpenPair *pair)
{
    const struct UacPlan *plan = &pair->uop_Plan;

    return uacAddHandler(pair, plan->upl_Stream, plan->upl_Alt, plan->upl_Alt->ua_Data.uep_Address, UACI_CAPTURE) &&
           (uacAddSynch(pair) || !pair->uop_Setup.ups_Capture.ucq_SynchBytes);
}

/**
 * uacOpenHandlers() - Allocate the RT-ISO handlers in the order they start
 * (open step; design §8.5): the playback's (uacAddPlayback()), then the
 * record half's own endpoints, if it has any; a record-only pair's record
 * endpoint, and its synch endpoint (uacAddRecordOnly()).
 * @context: the pair.
 *
 * Return: 0, or UACERR_ISO; none is kept then.
 */
static LONG uacOpenHandlers(APTR context)
{
    struct UacOpenPair *pair = context;
    /* handlers start in the order they are added (uacStartEndpoints()); && stops at the first that can't be
       had, and the ones had are freed below */
    BOOL had = pair->uop_RecordOnly ? uacAddRecordOnly(pair)
                                    : (uacAddPlayback(pair) && uacAddCapture(pair));

    if(!had)
    {
        uacCloseHandlers(pair);
        return UACERR_ISO;
    }
    return 0;
}

/* Open in the 2.0 order: pitch, clock, then the alternate (behaviour §8);
   plan and memory first, so nothing goes to the device before they are had */
static const struct ClsStep OpenClockFirst[] =
{
    { "plan", uacOpenPlan, NULL },
    { "rings", uacOpenRings, uacCloseRings },
    { "pitch", uacOpenPitch, NULL },
    { "clock", uacOpenClock, uacCloseClock },
    { "alternate", uacOpenAlternate, uacCloseAlternate },
    { "handlers", uacOpenHandlers, uacCloseHandlers },
};

static const struct ClsStep DeviceClockFirst[] =
{
    { "pitch", uacOpenPitch, NULL },
    { "clock", uacOpenClock, uacCloseClock },
    { "alternate", uacOpenAlternate, uacCloseAlternate },
    { "handlers", uacOpenHandlers, uacCloseHandlers },
};

/* Open with the quirk "valid alternates" (design §8.2): the rate first, so
   the device can say which alternates are valid at it, then the plans that
   leave the others out. Its re-setup keeps the plan: the rate is the same,
   so are the valid alternates */
static const struct ClsStep OpenValidFirst[] =
{
    { "clock", uacOpenClock, uacCloseClock },
    { "valid alternates", uacOpenValidAlts, NULL },
    { "plan", uacOpenPlan, NULL },
    { "rings", uacOpenRings, uacCloseRings },
    { "pitch", uacOpenPitch, NULL },
    { "alternate", uacOpenAlternate, uacCloseAlternate },
    { "handlers", uacOpenHandlers, uacCloseHandlers },
};

static const struct ClsStep DeviceValidFirst[] =
{
    { "clock", uacOpenClock, uacCloseClock },
    { "pitch", uacOpenPitch, NULL },
    { "alternate", uacOpenAlternate, uacCloseAlternate },
    { "handlers", uacOpenHandlers, uacCloseHandlers },
};

/* Open in the 1.0 order, which the quirk "legacy order" asks of two 2.0
   devices: the alternate, then pitch and clock */
static const struct ClsStep OpenAlternateFirst[] =
{
    { "plan", uacOpenPlan, NULL },
    { "rings", uacOpenRings, uacCloseRings },
    { "alternate", uacOpenAlternate, uacCloseAlternate },
    { "pitch", uacOpenPitch, NULL },
    { "clock", uacOpenClock, uacCloseClock },
    { "handlers", uacOpenHandlers, uacCloseHandlers },
};

static const struct ClsStep DeviceAlternateFirst[] =
{
    { "alternate", uacOpenAlternate, uacCloseAlternate },
    { "pitch", uacOpenPitch, NULL },
    { "clock", uacOpenClock, uacCloseClock },
    { "handlers", uacOpenHandlers, uacCloseHandlers },
};

/* The open orders, by how the model and the quirk set ask (uacOpenTables()) */
enum UacOrderKind : UBYTE
{
    UACOK_CLOCK_FIRST,          /* the 2.0 order */
    UACOK_VALID_FIRST,          /* the quirk "valid alternates" */
    UACOK_ALTERNATE_FIRST       /* the 1.0 order */
};

static const struct UacOpenTables OpenOrders[] =
{
    [UACOK_CLOCK_FIRST] = { UAC_STEPS(OpenClockFirst), UAC_STEPS(DeviceClockFirst) },
    [UACOK_VALID_FIRST] = { UAC_STEPS(OpenValidFirst), UAC_STEPS(DeviceValidFirst) },
    [UACOK_ALTERNATE_FIRST] = { UAC_STEPS(OpenAlternateFirst), UAC_STEPS(DeviceAlternateFirst) },
};

/**
 * uacOpenTables() - Choose a pair's open tables (design §8.5, §17.2
 * pattern 8): the 2.0 order, the 1.0 order, or the rate before the plans
 * with the quirk "valid alternates"; each with its re-setup's.
 * @function: the model.
 *
 * Return: the open's steps and the re-setup's.
 */
const struct UacOpenTables *uacOpenTables(const struct UacFunction *function)
{
    enum UacOrderKind order = (function->uf_OpenOrder == UACO_ALTERNATE_FIRST) ? UACOK_ALTERNATE_FIRST
                            : (function->uf_Quirks.uq_Bits & UACQ_VALID_ALTS) ? UACOK_VALID_FIRST
                            : UACOK_CLOCK_FIRST;

    return &OpenOrders[order];
}
