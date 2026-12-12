/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: planning a pair
 *----------------------------------------------------------------------------
 * Pure; uac_stream.h has the terms. A pair's plans (design §8.1-8.4): its
 * playback, whether its implicit partner paces it, its record half, and the
 * engine's setup from them. The open's plan step runs it, and so does the
 * bus simulation.
 */

#include "stream/uac_stream_internal.h"
#include "common/cls_bits.h"
#include "model/uac_error.h"

/**
 * uacStreamPlaySetup() - Give the engine a playback's setup from its plan
 * and its implicit partner's alternate (design §8.1).
 * @play: the playback's plan.
 * @partner: the implicit partner's alternate, or NULL; without it an
 *           implicit playback is paced at the nominal rate (design §8.3).
 * @quirkBits: the quirk set's bits: the feedback decoder's variants.
 * @passFrames: the longest pass, which the mix buffer holds.
 * @mixFrameBytes: AHI's bytes per frame in the mix buffer.
 * @setup: the setup.
 */
void uacStreamPlaySetup(const struct UacPlan *play, const struct UacAlt *partner, ULONG quirkBits, ULONG passFrames,
                        ULONG mixFrameBytes, struct UacPlaySetup *setup)
{
    enum UacPacing pacing = (play->upl_Sync == UACY_EXPLICIT) ? UACPC_EXPLICIT
                 : ((play->upl_Sync == UACY_IMPLICIT) && partner) ? UACPC_IMPLICIT
                 : UACPC_NOMINAL;
    ULONG frame = partner ? (ULONG) partner->ua_Format.ufo_Subslot * partner->ua_Format.ufo_Channels : 0;
    ULONG span = frame ? partner->ua_Data.uep_Payload / frame * frame : 0;
    struct UacPlaySetup made =
    {
        .ups_Rate = play->upl_Rate,
        .ups_Intervals = play->upl_IntervalsPerSecond,
        .ups_NominalBus = play->upl_NominalBus,
        .ups_MaxFrames = play->upl_MaxFrames,
        .ups_FrameBytes = play->upl_FrameBytes,
        .ups_MaxSpan = play->upl_MaxSpan,
        .ups_Prefetch = play->upl_Prefetch,
        .ups_LockFrames = play->upl_LockFrames,
        .ups_PartnerMaxSpan = span,
        .ups_PartnerFrameBytes = frame,
        .ups_PassFrames = passFrames,
        .ups_MixFrameBytes = mixFrameBytes,
        .ups_QuirkBits = quirkBits,
        .ups_Pacing = pacing,
        .ups_ServiceShift = play->upl_ServiceShift,
        .ups_LowWaterPasses = play->upl_LowWaterPasses,
    };

    *setup = made;
}

/**
 * uacMixFrameBytes() - Give the bytes a frame takes in AHI's mix buffer.
 * @open: what the pair was opened with: AHI's slots and sample size.
 *
 * Return: bytes.
 */
static ULONG uacMixFrameBytes(const struct UacOpenRequest *open)
{
    return (ULONG) open->uor_Slots * open->uor_SampleBits / CLS_BYTE_BITS;
}

/**
 * uacStreamCaptureSetup() - Give the record half's setup from its alternate
 * (design §9.6), its ring as the capture sizes it (uacCaptureRingBytes()).
 * @alt: the record half's alternate.
 * @passFrames: the longest pass.
 * @setup: filled.
 */
void uacStreamCaptureSetup(const struct UacAlt *alt, ULONG passFrames, struct UacCaptureSetup *setup)
{
    ULONG frame = (ULONG) alt->ua_Format.ufo_Subslot * alt->ua_Format.ufo_Channels;

    setup->ucq_RingBytes = uacCaptureRingBytes(passFrames, frame, alt->ua_Data.uep_Payload);
    setup->ucq_MaxPacket = alt->ua_Data.uep_Payload;
    setup->ucq_FrameBytes = frame;
    setup->ucq_Subslot = alt->ua_Format.ufo_Subslot;
    setup->ucq_Channels = alt->ua_Format.ufo_Channels;
}

/**
 * uacPlanSynch() - Take an adaptive record stream's synch endpoint from its
 * plan (design §8.3): the packet the engine sends on it, and its handler's
 * prefetch. A record stream without one sets neither.
 * @pair: the pair.
 * @plan: the record stream's plan.
 */
static void uacPlanSynch(struct UacOpenPair *pair, const struct UacPlan *plan)
{
    struct UacCaptureSetup *capture = &pair->uop_Setup.ups_Capture;

    capture->ucq_Synch = plan->upl_Synch;
    capture->ucq_SynchBytes = plan->upl_SynchBytes;
    pair->uop_SynchPrefetch = plan->upl_SynchBytes ? plan->upl_Prefetch : 0;
}

/**
 * uacPlanCapture() - Choose the record half's alternate (design §8.3): an
 * implicit partner on its interface is it, as one interface runs one
 * alternate; else the record stream is planned at the pair's rate. A record
 * half that can't run at the rate leaves the pair playing only.
 * @pair: the pair, its playback planned.
 * @function: the model.
 * @request: the plan's request.
 */
static void uacPlanCapture(struct UacOpenPair *pair, const struct UacFunction *function,
                           const struct UacPlanRequest *request)
{
    const struct UacStreamIf *record = pair->uop_Request.uor_Record;
    const struct UacStreamAlt *partner = &pair->uop_Plan.upl_Partner;
    struct UacPlanRequest capture = *request;
    struct UacPlan plan;

    capture.upq_HiFi = FALSE;           /* capture takes the lowest of at least 16 bits (design §8.2) */
    capture.upq_Invalid = pair->uop_Invalid[UACV_RECORD];
    pair->uop_SharedCapture = record && pair->uop_Implicit && (partner->usa_Stream == record);
    pair->uop_Capture.usa_Stream = record;
    pair->uop_Capture.usa_Alt = NULL;
    if(pair->uop_SharedCapture)
    {
        pair->uop_Capture.usa_Alt = partner->usa_Alt;
    }
    else if(record && (uacPlanStream(function, record, &capture, &plan) == UACPE_OK))
    {
        pair->uop_Capture.usa_Alt = plan.upl_Alt;
        uacPlanSynch(pair, &plan);
    }
    if(pair->uop_Capture.usa_Alt)
    {
        uacStreamCaptureSetup(pair->uop_Capture.usa_Alt, pair->uop_Request.uor_PassFrames,
                              &pair->uop_Setup.ups_Capture);
        pair->uop_Setup.ups_PartnerCaptures = pair->uop_SharedCapture;
    }
}

/**
 * uacPlanRecordOnly() - Plan a record-only pair (design §7.1, §9.9): its
 * record stream is the pair's, at the lowest of at least 16 bits, and its
 * own capture; the engine has no playback ring, and the timer clocks it.
 * @pair: the pair.
 * @function: the model.
 * @request: the plan's request.
 *
 * Return: 0, or UACERR_NO_PLAN.
 */
static LONG uacPlanRecordOnly(struct UacOpenPair *pair, const struct UacFunction *function,
                              struct UacPlanRequest *request)
{
    const struct UacOpenRequest *open = &pair->uop_Request;
    struct UacPlaySetup *setup = &pair->uop_Setup;

    request->upq_HiFi = FALSE;
    if(uacPlanStream(function, open->uor_Record, request, &pair->uop_Plan))
    {
        return UACERR_NO_PLAN;
    }
    pair->uop_RecordOnly = TRUE;
    pair->uop_Capture.usa_Stream = open->uor_Record;
    pair->uop_Capture.usa_Alt = pair->uop_Plan.upl_Alt;
    setup->ups_Rate = pair->uop_Plan.upl_Rate;
    setup->ups_Intervals = pair->uop_Plan.upl_IntervalsPerSecond;
    setup->ups_FrameBytes = pair->uop_Plan.upl_FrameBytes;
    setup->ups_PassFrames = open->uor_PassFrames;
    setup->ups_MixFrameBytes = uacMixFrameBytes(open);
    setup->ups_Pacing = UACPC_NOMINAL;
    uacStreamCaptureSetup(pair->uop_Plan.upl_Alt, open->uor_PassFrames, &setup->ups_Capture);
    uacPlanSynch(pair, &pair->uop_Plan);
    return 0;
}

/**
 * uacStreamPlanPair() - Plan a pair (design §8.1-8.4): its playback, whether
 * its implicit partner paces it, its record half, and the engine's setup
 * from them; a pair without a playback stream is record-only. Pure: the
 * open's plan step runs it, and so does the bus simulation.
 * @pair: the pair: its request and its valid-alternates masks set; its
 *        plans, capture and setup are filled.
 * @function: the model.
 *
 * Return: 0, or UACERR_NO_PLAN.
 */
LONG uacStreamPlanPair(struct UacOpenPair *pair, const struct UacFunction *function)
{
    const struct UacOpenRequest *open = &pair->uop_Request;
    struct UacPlanRequest request =
    {
        .upq_Rate = open->uor_Rate,
        .upq_HiFi = open->uor_HiFi,
        .upq_Latency = open->uor_Latency,
        .upq_Invalid = pair->uop_Invalid[UACV_PAIR],
    };

    if(!open->uor_Playback)
    {
        return uacPlanRecordOnly(pair, function, &request);
    }
    if(uacPlanStream(function, open->uor_Playback, &request, &pair->uop_Plan))
    {
        return UACERR_NO_PLAN;
    }
    pair->uop_Implicit = (pair->uop_Plan.upl_Sync == UACY_IMPLICIT) && pair->uop_Plan.upl_Partner.usa_Alt;
    uacStreamPlaySetup(&pair->uop_Plan, pair->uop_Implicit ? pair->uop_Plan.upl_Partner.usa_Alt : NULL,
                       function->uf_Quirks.uq_Bits, open->uor_PassFrames, uacMixFrameBytes(open), &pair->uop_Setup);
    uacPlanCapture(pair, function, &request);
    return 0;
}

/**
 * uacStreamDrifts() - Tell whether a pair's device clock drifts against its
 * playback (design §8.3): an asynchronous endpoint paced at the nominal rate,
 * with neither a feedback endpoint nor a partner that can run.
 * @pair: the pair, its playback set up.
 *
 * Return: TRUE if it does.
 */
BOOL uacStreamDrifts(const struct UacOpenPair *pair)
{
    return !pair->uop_RecordOnly && (pair->uop_Setup.ups_Pacing == UACPC_NOMINAL) &&
           (pair->uop_Plan.upl_Alt->ua_Data.uep_Sync == UACSY_ASYNC);
}
