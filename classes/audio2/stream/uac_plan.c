/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the stream plan
 *----------------------------------------------------------------------------
 * Pure; see uac_plan.h for the terms. The implicit partner is found by a
 * chain of finders, the first hit winning (design §17.2, pattern 9): the
 * quirk set's fixed partner, the generic 2.0 rule, then the search at
 * interface +-1 (behaviour §6).
 */

#include <string.h>

#include "engine/uac_pacer.h"
#include "stream/uac_plan.h"
#include "model/uac_wire.h"
#include "common/cls_bits.h"
#include "common/cls_count.h"
#include "common/cls_time.h"
#include "quirks/uac_quirks.h"
#include "settings/uac_settings.h"

#define UAC_MODE_MIN_BITS   16     /* the fewest bits a 16-bit mode or a capture streams at (design §8.2) */
#define UAC_FIRST_ALT       1      /* the first alternate with an endpoint: a fixed partner's */
#define UAC_MIN_PREFETCH    2      /* spans the HCD holds ahead at least */

/* Latency settings (design §14.1): low-water passes and prefetch ms */
static const struct
{
    UBYTE ulp_Passes;        /* passes the playback ring keeps ahead of the HCD: its low water */
    UBYTE ulp_PrefetchMs;    /* how far ahead the HCD may take data, in ms */
} LatencySteps[] =
{
    [UACL_LOW] = { 1, 8 },
    [UACL_NORMAL] = { 2, 16 },
    [UACL_SAFE] = { 3, 32 },
};

typedef BOOL (*UacPartnerFinder)(const struct UacFunction *function, const struct UacStreamIf *stream,
                                 const struct UacAlt *alt, struct UacStreamAlt *partner);

/**
 * uacFirstUsable() - Find a stream's first usable alternate.
 * @function: the model.
 * @stream: the stream.
 *
 * Return: the alternate, or NULL if none can stream.
 */
const struct UacAlt *uacFirstUsable(const struct UacFunction *function, const struct UacStreamIf *stream)
{
    for(ULONG i = 0; i < stream->usi_AltCount; i++)
    {
        const struct UacAlt *alt = &function->uf_Alts[stream->usi_FirstAlt + i];

        if(!alt->ua_Unusable)
        {
            return alt;
        }
    }
    return NULL;
}

/**
 * uacStreamChannels() - Give a stream's channel count: the most any of its
 * usable alternates carries.
 * @function: the model.
 * @stream: the stream.
 *
 * Return: the channels, 0 if no alternate can stream.
 */
ULONG uacStreamChannels(const struct UacFunction *function, const struct UacStreamIf *stream)
{
    ULONG channels = 0;

    for(ULONG i = 0; i < stream->usi_AltCount; i++)
    {
        const struct UacAlt *alt = &function->uf_Alts[stream->usi_FirstAlt + i];

        channels = (!alt->ua_Unusable && (alt->ua_Format.ufo_Channels > channels)) ? alt->ua_Format.ufo_Channels
                                                                                   : channels;
    }
    return channels;
}

/**
 * uacAltBits() - Give an alternate's bit resolution; a descriptor that says 0
 * gives its whole subslot.
 * @alt: the alternate.
 *
 * Return: the resolution in bits.
 */
ULONG uacAltBits(const struct UacAlt *alt)
{
    return alt->ua_Format.ufo_Bits ? alt->ua_Format.ufo_Bits : alt->ua_Format.ufo_Subslot * (ULONG) CLS_BYTE_BITS;
}

/**
 * uacModeBits() - Give the bit resolution a mode streams at (design §8.2):
 * HiFi and 7.1 the highest; 16-bit modes and capture the lowest of at least
 * 16 bits, else the highest there is.
 * @function: the model.
 * @stream: the stream, at its channel count.
 * @hifi: TRUE for HiFi and 7.1 modes.
 *
 * Return: the resolution, 0 if no alternate qualifies.
 */
ULONG uacModeBits(const struct UacFunction *function, const struct UacStreamIf *stream, BOOL hifi)
{
    ULONG channels = uacStreamChannels(function, stream);
    ULONG highest = 0;
    ULONG lowest = 0;

    for(ULONG i = 0; i < stream->usi_AltCount; i++)
    {
        const struct UacAlt *alt = &function->uf_Alts[stream->usi_FirstAlt + i];
        ULONG bits = (!alt->ua_Unusable && (alt->ua_Format.ufo_Channels == channels)) ? uacAltBits(alt) : 0;

        highest = (bits > highest) ? bits : highest;
        lowest = ((bits >= UAC_MODE_MIN_BITS) && (!lowest || (bits < lowest))) ? bits : lowest;
    }
    return (hifi || !lowest) ? highest : lowest;
}

/**
 * uacBusPerSecond() - Give an endpoint's bus intervals per second: 1,000 at
 * full speed, 8,000 at high speed.
 * @endpoint: the endpoint.
 *
 * Return: the bus intervals per second.
 */
static ULONG uacBusPerSecond(const struct UacEndpoint *endpoint)
{
    return CLS_MICROS_PER_SECOND / endpoint->uep_BusInterval;
}

/**
 * uacAltLists() - Tell whether a rate is among those an alternate lists
 * itself.
 * @alt: the alternate.
 * @rate: the rate in Hz.
 *
 * Return: TRUE if it is in the list or inside the range, and for an
 * alternate without rates of its own, whose rates are its clock's.
 */
static BOOL uacAltLists(const struct UacAlt *alt, ULONG rate)
{
    if(alt->ua_Flags & UACAF_RATE_RANGE)
    {
        return (rate >= alt->ua_Rates[0]) && (rate <= alt->ua_Rates[1]);
    }
    for(ULONG i = 0; i < alt->ua_RateCount; i++)
    {
        if(alt->ua_Rates[i] == rate)
        {
            return TRUE;
        }
    }
    return !alt->ua_RateCount;
}

/**
 * uacAltHeadroom() - Give the frames an interval may need above the
 * nominal count: one on a playback endpoint the device's clock paces, since
 * that clock may run a little faster than the host's and feedback then asks
 * for the extra frame. None on an adaptive or synchronous endpoint, which
 * runs at the rate the host sends or the bus gives; none on a capture
 * endpoint, whose device can only send what its own packet size holds.
 * @alt: the alternate.
 *
 * Return: the frames.
 */
static ULONG uacAltHeadroom(const struct UacAlt *alt)
{
    enum UacSyncType sync = alt->ua_Data.uep_Sync;
    BOOL capture = (alt->ua_Data.uep_Address & USB2_EP_DIR_IN) != 0;

    return (capture || (sync == UACSY_ADAPTIVE) || (sync == UACSY_SYNC)) ? 0 : 1;
}

/**
 * uacAltCarries() - Tell whether an alternate can carry a rate (design
 * §7.4): the most frames an interval can bring fit its payload, the rate
 * is inside its limits, and it is one the alternate lists, if it lists
 * any. The most is the nominal count rounded up, plus its headroom
 * (uacAltHeadroom()).
 * @alt: the alternate.
 * @rate: the rate in Hz.
 *
 * Return: TRUE if it can.
 */
BOOL uacAltCarries(const struct UacAlt *alt, ULONG rate)
{
    const struct UacEndpoint *data = &alt->ua_Data;
    ULONG perSecond = uacBusPerSecond(data) >> data->uep_IntervalShift;
    ULONG frameBytes = (ULONG) alt->ua_Format.ufo_Subslot * alt->ua_Format.ufo_Channels;
    BOOL limited = alt->ua_RateMin || alt->ua_RateMax;

    if(!perSecond)
    {
        return FALSE;
    }
    ULONG frames = (rate + perSecond - 1) / perSecond + uacAltHeadroom(alt);

    if(frames * frameBytes > data->uep_Payload)
    {
        return FALSE;
    }
    if(limited && ((rate < alt->ua_RateMin) || (rate > alt->ua_RateMax)))
    {
        return FALSE;
    }
    return uacAltLists(alt, rate);
}

/**
 * uacStreamByInterface() - Find a stream by its interface number.
 * @function: the model.
 * @interface: the number.
 *
 * Return: the stream, or NULL.
 */
static const struct UacStreamIf *uacStreamByInterface(const struct UacFunction *function, LONG interface)
{
    for(ULONG i = 0; i < function->uf_StreamCount; i++)
    {
        if(function->uf_Streams[i].usi_Interface == interface)
        {
            return &function->uf_Streams[i];
        }
    }
    return NULL;
}

/**
 * uacAltByNumber() - Find a stream's alternate by its number.
 * @function: the model.
 * @stream: the stream, or NULL.
 * @number: the alternate number.
 *
 * Return: the alternate, or NULL.
 */
static const struct UacAlt *uacAltByNumber(const struct UacFunction *function, const struct UacStreamIf *stream,
                                           UBYTE number)
{
    for(ULONG i = 0; stream && (i < stream->usi_AltCount); i++)
    {
        if(function->uf_Alts[stream->usi_FirstAlt + i].ua_Number == number)
        {
            return &function->uf_Alts[stream->usi_FirstAlt + i];
        }
    }
    return NULL;
}

/**
 * uacPartnerAt() - Check one candidate partner: a usable IN alternate of
 * another interface whose data endpoint is isochronous and, as asked,
 * asynchronous or marked as implicit feedback data. Usable, as the engine
 * counts the partner's frames by its format, and a shared record half
 * records from it.
 * @function: the model.
 * @interface: the candidate interface.
 * @number: the alternate number to look at.
 * @implicitUsage: TRUE to require the usage "implicit feedback data", FALSE
 *                 to require the sync type asynchronous.
 * @partner: set to the partner when it qualifies.
 *
 * Return: TRUE if it qualifies.
 */
static BOOL uacPartnerAt(const struct UacFunction *function, LONG interface, UBYTE number, BOOL implicitUsage,
                         struct UacStreamAlt *partner)
{
    const struct UacStreamIf *stream = uacStreamByInterface(function, interface);
    const struct UacAlt *alt = uacAltByNumber(function, stream, number);
    const struct UacEndpoint *data = (alt && !alt->ua_Unusable) ? &alt->ua_Data : NULL;

    if(!data || !(data->uep_Address & USB2_EP_DIR_IN) || (data->uep_Transfer != UACTT_ISOCHRONOUS))
    {
        return FALSE;
    }
    if(implicitUsage ? (data->uep_Usage != UACUS_IMPLICIT) : (data->uep_Sync != UACSY_ASYNC))
    {
        return FALSE;
    }
    partner->usa_Stream = stream;
    partner->usa_Alt = alt;
    return TRUE;
}

/**
 * uacPartnerFixed() - The quirk set's fixed partner: its endpoint on its
 * interface, alternate 1, if that alternate is usable (behaviour §6, known
 * devices).
 * @function: the model.
 * @stream: the playback stream.
 * @alt: its alternate.
 * @partner: set to the partner.
 *
 * Return: TRUE if the quirk set names one and it is there.
 */
static BOOL uacPartnerFixed(const struct UacFunction *function, const struct UacStreamIf *stream,
                            const struct UacAlt *alt, struct UacStreamAlt *partner)
{
    const struct UacQuirks *quirks = &function->uf_Quirks;
    const struct UacStreamIf *found = uacStreamByInterface(function, quirks->uq_PartnerInterface);
    const struct UacAlt *first = uacAltByNumber(function, found, UAC_FIRST_ALT);

    (void) stream;
    (void) alt;
    if(!quirks->uq_PartnerEndpoint || !first || first->ua_Unusable ||
       (first->ua_Data.uep_Address != quirks->uq_PartnerEndpoint))
    {
        return FALSE;
    }
    partner->usa_Stream = found;
    partner->usa_Alt = first;
    return TRUE;
}

/**
 * uacPartnerGeneric() - The generic 2.0 rule (behaviour §6, item 2): the
 * next interface's same alternate, if its first endpoint is isochronous IN
 * with usage "implicit feedback data". Not with the quirk "never implicit".
 * @function: the model.
 * @stream: the playback stream.
 * @alt: its alternate, asynchronous with one endpoint.
 * @partner: set to the partner.
 *
 * Return: TRUE if found.
 */
static BOOL uacPartnerGeneric(const struct UacFunction *function, const struct UacStreamIf *stream,
                              const struct UacAlt *alt, struct UacStreamAlt *partner)
{
    if(function->uf_Quirks.uq_Bits & UACQ_NEVER_IMPLICIT)
    {
        return FALSE;
    }
    return uacPartnerAt(function, stream->usi_Interface + 1, alt->ua_Number, TRUE, partner);
}

/**
 * uacPartnerSearch() - The search at interface + 1, then - 1, for devices
 * that need it (behaviour §6, item 3): an asynchronous isochronous IN
 * endpoint on the same alternate number.
 * @function: the model.
 * @stream: the playback stream.
 * @alt: its alternate.
 * @partner: set to the partner.
 *
 * Return: TRUE if the quirk set asks for the search and it finds one.
 */
static BOOL uacPartnerSearch(const struct UacFunction *function, const struct UacStreamIf *stream,
                             const struct UacAlt *alt, struct UacStreamAlt *partner)
{
    if(!(function->uf_Quirks.uq_Bits & (UACQ_PARTNER_SEARCH | UACQ_PREFER_IMPLICIT)))
    {
        return FALSE;
    }
    return uacPartnerAt(function, stream->usi_Interface + 1, alt->ua_Number, FALSE, partner) ||
           uacPartnerAt(function, stream->usi_Interface - 1, alt->ua_Number, FALSE, partner);
}

/**
 * uacSameInterval() - Tell whether two endpoints have the same service
 * interval.
 * @first: one endpoint.
 * @second: the other.
 *
 * Return: TRUE if they do.
 */
static BOOL uacSameInterval(const struct UacEndpoint *first, const struct UacEndpoint *second)
{
    return ((ULONG) first->uep_BusInterval << first->uep_IntervalShift) ==
           ((ULONG) second->uep_BusInterval << second->uep_IntervalShift);
}

/**
 * uacFindPartner() - Find a playback alternate's implicit-feedback partner.
 * @function: the model.
 * @stream: the playback stream.
 * @alt: its alternate.
 * @partner: set to the partner.
 *
 * The first finder's hit decides. It must have the playback's service
 * interval: the OUT hook sends one interval of the partner's per interval of
 * its own (design §9.5), so a partner that runs at another one is none.
 *
 * Return: TRUE if a finder found one at the playback's service interval;
 * FALSE leaves @partner cleared or as it was.
 */
BOOL uacFindPartner(const struct UacFunction *function, const struct UacStreamIf *stream, const struct UacAlt *alt,
                    struct UacStreamAlt *partner)
{
    static const UacPartnerFinder Finders[] = { uacPartnerFixed, uacPartnerGeneric, uacPartnerSearch };

    for(ULONG i = 0; i < CLS_COUNT(Finders); i++)
    {
        if(!Finders[i](function, stream, alt, partner))
        {
            continue;
        }
        if(uacSameInterval(&partner->usa_Alt->ua_Data, &alt->ua_Data))
        {
            return TRUE;
        }
        memset(partner, 0, sizeof(*partner));
        return FALSE;
    }
    return FALSE;
}

/**
 * uacCaptureSync() - Decide how a capture alternate runs (design §8.3): it
 * takes what the device sends, so it needs no pacing; but an adaptive one
 * with an OUT synch endpoint makes samples at the rate the host sends on it.
 * @alt: the alternate, of an IN stream.
 *
 * Return: UACY_ADAPTIVE or UACY_CAPTURE.
 */
static enum UacSync uacCaptureSync(const struct UacAlt *alt)
{
    UBYTE synch = alt->ua_Feedback.uep_Address;
    BOOL out = synch && !(synch & USB2_EP_DIR_IN);

    return ((alt->ua_Data.uep_Sync == UACSY_ADAPTIVE) && out) ? UACY_ADAPTIVE : UACY_CAPTURE;
}

/**
 * uacSyncMode() - Decide how a stream's alternate is paced (design §8.3):
 * how the class knows how many frames to put in each OUT packet.
 * @function: the model.
 * @stream: the stream.
 * @alt: its alternate.
 * @partner: set to the implicit partner for UACY_IMPLICIT.
 *
 * It follows from the data endpoint's synchronisation type, which says whose
 * clock the samples run on (USB 2.0 §5.12.4):
 *  - synchronous: the device's clock is locked to USB's bus clock, so the
 *    nominal rate is exactly what it plays;
 *  - adaptive: the device adjusts its clock to the rate the data arrives
 *    at, so the nominal rate is right by definition;
 *  - asynchronous: the device runs on its own crystal, a little faster or
 *    slower than the host. Sent at the nominal rate, its buffer slowly fills
 *    up or runs dry, so the class must learn the device's real rate: from a
 *    feedback endpoint (explicit feedback), or from a capture stream on the
 *    same clock, whose packets carry exactly the frames the device made
 *    (implicit feedback).
 *
 * Return: a UACY_* mode.
 */
enum UacSync uacSyncMode(const struct UacFunction *function, const struct UacStreamIf *stream,
                         const struct UacAlt *alt, struct UacStreamAlt *partner)
{
    /* a second endpoint that reports the rate; one marked "implicit feedback data" carries audio instead */
    BOOL feedback = alt->ua_Feedback.uep_Address && (alt->ua_Feedback.uep_Usage == UACUS_FEEDBACK);
    /* devices whose feedback endpoint misleads (behaviour §15): pace from the partner if there is one */
    BOOL prefer = (function->uf_Quirks.uq_Bits & UACQ_PREFER_IMPLICIT) != 0;

    if(stream->usi_Direction == UACDIR_IN)
    {
        return uacCaptureSync(alt);
    }
    if(alt->ua_Data.uep_Sync != UACSY_ASYNC)
    {
        return UACY_NOMINAL;                /* synchronous or adaptive: the device follows the host */
    }
    if(feedback && !prefer)
    {
        return UACY_EXPLICIT;               /* the usual asynchronous case: the device says its rate */
    }
    if(uacFindPartner(function, stream, alt, partner))
    {
        return UACY_IMPLICIT;               /* no feedback endpoint, or the quirk prefers the partner */
    }
    /* no partner: the feedback endpoint after all when there is one (the quirk's fallback); else the
       nominal rate, and the device's clock will drift against it (the open logs a warning) */
    return feedback ? UACY_EXPLICIT : UACY_NOMINAL;
}

/**
 * uacTieBetter() - Tell whether one alternate beats another of the same
 * format (behaviour §5, choosing among equal alternates): for playback the
 * one that is not asynchronous, which needs feedback or a partner to pace
 * it; for capture the one that is not adaptive, which needs a synch
 * endpoint fed besides; then the larger wMaxPacketSize.
 * @candidate: the alternate looked at.
 * @best: the best so far.
 * @input: TRUE for capture.
 *
 * Return: TRUE if @candidate is better.
 */
static BOOL uacTieBetter(const struct UacAlt *candidate, const struct UacAlt *best, BOOL input)
{
    enum UacSyncType avoid = input ? UACSY_ADAPTIVE : UACSY_ASYNC;
    BOOL candidateAvoided = candidate->ua_Data.uep_Sync == avoid;
    BOOL bestAvoided = best->ua_Data.uep_Sync == avoid;

    if(candidateAvoided != bestAvoided)
    {
        return bestAvoided;
    }
    return candidate->ua_Data.uep_Payload > best->ua_Data.uep_Payload;
}

/**
 * uacChooseAlt() - Choose a stream's alternate for a rate (design §8.2): its
 * full channel count, the mode's resolution, carrying the rate, not marked
 * invalid, and the best of any ties.
 * @function: the model.
 * @stream: the stream.
 * @bits: the resolution, from uacModeBits().
 * @rate: the rate in Hz.
 * @invalid: bit N: alternate N is left out.
 *
 * Return: the alternate, or NULL if none carries the rate.
 */
static const struct UacAlt *uacChooseAlt(const struct UacFunction *function, const struct UacStreamIf *stream,
                                         ULONG bits, ULONG rate, ULONG invalid)
{
    ULONG channels = uacStreamChannels(function, stream);
    BOOL input = stream->usi_Direction == UACDIR_IN;
    const struct UacAlt *best = NULL;

    for(ULONG i = 0; i < stream->usi_AltCount; i++)
    {
        const struct UacAlt *alt = &function->uf_Alts[stream->usi_FirstAlt + i];
        BOOL marked = (alt->ua_Number < UAC_VALID_BITS) && (invalid & (1UL << alt->ua_Number));
        BOOL fits = !alt->ua_Unusable && !marked && (alt->ua_Format.ufo_Channels == channels) &&
                    (uacAltBits(alt) == bits) && uacAltCarries(alt, rate);

        if(fits && (!best || uacTieBetter(alt, best, input)))
        {
            best = alt;
        }
    }
    return best;
}

/**
 * uacPlanGeometry() - Fill a plan's packet geometry (design §8.4).
 * @plan: the plan, its alternate and rate set.
 */
static void uacPlanGeometry(struct UacPlan *plan)
{
    const struct UacAlt *alt = plan->upl_Alt;
    const struct UacEndpoint *data = &alt->ua_Data;
    ULONG busPerSecond = uacBusPerSecond(data);

    plan->upl_ServiceShift = data->uep_IntervalShift;
    plan->upl_IntervalsPerSecond = busPerSecond >> data->uep_IntervalShift;
    plan->upl_Nominal = uacNominal(plan->upl_Rate, plan->upl_IntervalsPerSecond);
    plan->upl_NominalBus = uacNominal(plan->upl_Rate, busPerSecond);
    plan->upl_FrameBytes = (ULONG) alt->ua_Format.ufo_Subslot * alt->ua_Format.ufo_Channels;
    plan->upl_MaxFrames = data->uep_Payload / plan->upl_FrameBytes;
    plan->upl_MaxSpan = plan->upl_MaxFrames * plan->upl_FrameBytes;
    plan->upl_Bits = (UBYTE) uacAltBits(alt);
}

/**
 * uacNominalSpan() - Give the bytes an interval carries at the nominal rate,
 * its frames rounded up.
 * @plan: the plan, its geometry filled.
 *
 * Return: bytes, at most the largest span.
 */
static ULONG uacNominalSpan(const struct UacPlan *plan)
{
    ULONG frames = (plan->upl_Nominal + UAC_Q16_FRACTION) >> UAC_Q16_SHIFT;

    return ((frames < plan->upl_MaxFrames) ? frames : plan->upl_MaxFrames) * plan->upl_FrameBytes;
}

/**
 * uacPlanSynch() - Give an adaptive capture's synch packet (USB 2.0
 * §5.12.4.2, behaviour §6): the nominal frames per bus interval, 10.14 in 3
 * bytes at full speed, 16.16 in 4 above.
 * @plan: the plan, its geometry filled, UACY_ADAPTIVE.
 */
static void uacPlanSynch(struct UacPlan *plan)
{
    BOOL full = (plan->upl_Alt->ua_Feedback.uep_BusInterval == CLS_MICROS_PER_MS);

    plan->upl_Synch = full ? (plan->upl_NominalBus >> UAC_FEEDBACK_FULL_SHIFT) : plan->upl_NominalBus;
    plan->upl_SynchBytes = full ? UAC_FEEDBACK_FULL_BYTES : UAC_FEEDBACK_BYTES;
}

/**
 * uacPlanLatency() - Apply the latency setting to a stream (design §9.2): a
 * playback's prefetch, the setting's time in intervals at the nominal rate,
 * so the HCD holds as long ahead at every rate, and its low water, in
 * passes; the engine sizes its rings from them (uacPlayRingBytes()). An
 * adaptive capture's synch endpoint gets the setting's time in its packets;
 * another capture takes neither.
 * @plan: the plan, its geometry filled.
 * @request: the latency setting; the class default is resolved before, and
 *           anything else not a setting counts as normal.
 */
static void uacPlanLatency(struct UacPlan *plan, const struct UacPlanRequest *request)
{
    BOOL known = (request->upq_Latency >= UACL_LOW) && (request->upq_Latency <= UACL_SAFE);
    enum UacLatency latency = known ? request->upq_Latency : UACL_NORMAL;
    const struct UacEndpoint *synch = &plan->upl_Alt->ua_Feedback;
    BOOL adaptive = (plan->upl_Sync == UACY_ADAPTIVE);

    if(plan->upl_Sync == UACY_CAPTURE)
    {
        return;
    }
    ULONG perSecond = adaptive ? (uacBusPerSecond(synch) >> synch->uep_IntervalShift) : plan->upl_IntervalsPerSecond;
    ULONG spans = (LatencySteps[latency].ulp_PrefetchMs * perSecond) / CLS_MS_PER_SECOND;

    spans = (spans > UAC_MIN_PREFETCH) ? spans : UAC_MIN_PREFETCH;
    plan->upl_Prefetch = spans * (adaptive ? plan->upl_SynchBytes : uacNominalSpan(plan));
    plan->upl_LowWaterPasses = adaptive ? 0 : LatencySteps[latency].ulp_Passes;
}

/**
 * uacPlanLock() - Give the lock delay in frames (ADC 2.0 §4.10.1.2): in ms
 * or in decoded samples. Milliseconds are rate * delay / 1000, rounded up so
 * the silence covers the whole lock. The product can pass 32 bits (a 16-bit
 * delay at 384 kHz), so the rate is split into whole thousands and the rest,
 * neither of whose products can.
 * @plan: the plan, its rate and alternate set.
 *
 * Return: the frames to prefill with silence.
 */
static ULONG uacPlanLock(const struct UacPlan *plan)
{
    const struct UacAlt *alt = plan->upl_Alt;
    ULONG thousands = plan->upl_Rate / CLS_MS_PER_SECOND;
    ULONG rest = plan->upl_Rate % CLS_MS_PER_SECOND;

    if(alt->ua_LockUnit == UACLD_MILLISECONDS)
    {
        return thousands * alt->ua_LockDelay + (rest * alt->ua_LockDelay + CLS_MS_PER_SECOND - 1) / CLS_MS_PER_SECOND;
    }
    return (alt->ua_LockUnit == UACLD_SAMPLES) ? alt->ua_LockDelay : 0;
}

/**
 * uacPlanStream() - Make a stream's plan at open (design §8.1-8.4).
 * @function: the model.
 * @stream: the stream.
 * @request: the rate, the mode's resolution class, the latency setting and
 *           the longest pass.
 * @plan: the plan, filled.
 *
 * Return: UACPE_OK, or why no plan can be made.
 */
enum UacPlanError uacPlanStream(const struct UacFunction *function, const struct UacStreamIf *stream,
                                const struct UacPlanRequest *request, struct UacPlan *plan)
{
    ULONG bits = uacModeBits(function, stream, request->upq_HiFi);

    memset(plan, 0, sizeof(*plan));
    plan->upl_Stream = stream;
    plan->upl_Rate = request->upq_Rate;
    /* the valid alternates leaving none is a firmware bug: all are kept (behaviour §5) */
    plan->upl_Alt = uacChooseAlt(function, stream, bits, request->upq_Rate, request->upq_Invalid);
    plan->upl_Alt = plan->upl_Alt ? plan->upl_Alt : uacChooseAlt(function, stream, bits, request->upq_Rate, 0);
    if(!plan->upl_Alt)
    {
        return UACPE_NO_ALTERNATE;
    }
    plan->upl_Sync = uacSyncMode(function, stream, plan->upl_Alt, &plan->upl_Partner);
    uacPlanGeometry(plan);
    if(plan->upl_Sync == UACY_ADAPTIVE)
    {
        uacPlanSynch(plan);
    }
    uacPlanLatency(plan, request);
    plan->upl_LockFrames = uacPlanLock(plan);
    return UACPE_OK;
}
