/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ADC 1.0 parser's AudioStreaming interfaces
 *----------------------------------------------------------------------------
 * Pure (design §4.3): reads the part of a USB Audio 1.0 device's descriptors
 * that says how audio gets in and out of the function.
 *
 * Terms (uac_parse_stream.c has the ones every version shares):
 *  - format tag: the AS general descriptor's code for the sample encoding.
 *  - subframe: the bytes one sample takes; the model calls it the subslot,
 *    2.0's word.
 *  - rate list: a 1.0 alternate lists the sampling rates its endpoint runs
 *    at, or the two ends of a continuous range. There are no clock entities:
 *    the rate is set on the endpoint.
 *  - synch endpoint: 1.0's name for the feedback endpoint. For playback it
 *    is an IN endpoint on which the device says how fast it consumes the
 *    data; for capture, an OUT endpoint on which the host says how fast it
 *    wants it. A 1.0 audio endpoint descriptor is 9 bytes, two more than
 *    USB's: bRefresh, how often a synch endpoint has a new value, and
 *    bSynchAddress, by which a data endpoint names its synch endpoint.
 *
 * The shared walk (uac_parse_stream.c) calls uacParseAlt10() for each
 * alternate with endpoints. It notes where the alternate's descriptors are
 * (uacGatherAlt()) and then fills the model's alternate from them
 * (behaviour §2, §5 and §6).
 *
 * An alternate that can't stream is still added, with the reason in
 * ua_Unusable; the rest of the stream is kept. The interface's protocol code
 * is not looked at: 1.0 defines none.
 */

#include <stddef.h>

#include "front/uac_parse10_internal.h"
#include "quirks/uac_quirks.h"

#define UAC_SYNCH_SHIFT_DEFAULT 1    /* a synch endpoint without a usable bRefresh has a value every 2^this frames */

/**
 * uacFormat10() - Find an alternate's Type I format type descriptor (FMT 1.0
 * Table 2-1), if it has a valid one (behaviour §2).
 * @descs: the alternate's descriptors.
 *
 * Valid is one of format type I that holds its fixed part and every rate it
 * says it lists: bSamFreqType rates, or the two ends of a range when that
 * is 0.
 *
 * Return: the descriptor, or NULL if there is none, it is of another type,
 * or it is too short.
 */
static const struct Fmt1TypeIFormatDesc *uacFormat10(const struct UacAltDescs *descs)
{
    const struct Fmt1TypeIFormatDesc *format = (const struct Fmt1TypeIFormatDesc *) descs->uad_Format;

    if(!format || (descs->uad_FormatLength < sizeof(*format)) || (format->bFormatType != FMT1_FORMAT_TYPE_I))
    {
        return NULL;
    }
    ULONG rates = format->bSamFreqType ? format->bSamFreqType : UAC_RANGE_RATES10;

    return (descs->uad_FormatLength >= sizeof(*format) + rates * FMT1_RATE_BYTES) ? format : NULL;
}

/**
 * uacFillFormat10() - Fill an alternate's terminal and sample format from
 * its AS general and format type descriptors.
 * @build: the pass; the alternate's channel cluster is added to the model.
 * @alt: the alternate.
 * @descs: its descriptors.
 * @format: its valid Type I format type descriptor, or NULL.
 *
 * The AS general descriptor gives the terminal and the format tag, kept in
 * ufo_Formats as given. The format type descriptor gives the channels, the
 * bytes per sample and the bits used of them.
 *
 * 1.0 gives a stream no channel positions, only a count: the cluster added
 * here has no channel bits, and the finish step lends it the positions of
 * its terminal's cluster when the counts agree (uac_parse_stream.c).
 *
 * A missing descriptor leaves its fields 0, and uacFormatVerdict10() then
 * marks the alternate unusable.
 */
static void uacFillFormat10(struct UacBuild *build, struct UacAlt *alt, const struct UacAltDescs *descs,
                            const struct Fmt1TypeIFormatDesc *format)
{
    const struct Adc1AsGeneralDesc *general = (const struct Adc1AsGeneralDesc *) descs->uad_General;
    struct UacCluster cluster = { .ucl_Channels = format ? format->bNrChannels : 0 };

    if(general)
    {
        alt->ua_Terminal = general->bTerminalLink;
        alt->ua_Format.ufo_Formats = uacLe16(general->wFormatTag);
    }
    if(format)
    {
        alt->ua_Format.ufo_Channels = format->bNrChannels;
        alt->ua_Format.ufo_Subslot = format->bSubframeSize;
        alt->ua_Format.ufo_Bits = format->bBitResolution;
        uacClusterPositions(&cluster, ADC1_CHANNEL_POSITIONS, 0);
        alt->ua_Format.ufo_Cluster = uacBuildCluster(build, &cluster);
    }
}

/**
 * uacWantsSynch10() - Tell whether a data endpoint is of a kind that has a
 * synch endpoint (behaviour §6).
 * @data: the data endpoint, filled.
 *
 * Return: TRUE for playback that is asynchronous or names no sync type, and
 * for adaptive capture.
 */
static BOOL uacWantsSynch10(const struct UacEndpoint *data)
{
    if(data->uep_Address & USB2_EP_DIR_IN)
    {
        return data->uep_Sync == UACSY_ADAPTIVE;
    }
    return (data->uep_Sync == UACSY_ASYNC) || (data->uep_Sync == UACSY_NONE);
}

/**
 * uacSynchPairs10() - Tell whether an alternate's second endpoint is the
 * synch endpoint of its first (ADC 1.0 Tables 4-20 and 4-22; behaviour §6).
 * @descs: the alternate's descriptors, with two endpoints.
 *
 * With 9-byte descriptors the synch endpoint's own bSynchAddress must be 0,
 * and the data endpoint's must name the synch endpoint. Devices get the
 * direction bit of that address wrong, so it is compared as it should be:
 * set for a playback stream's synch endpoint, clear for a capture stream's.
 * A data endpoint that names none, which devices also do, pairs by position.
 * So does an alternate with 7-byte descriptors, which have no such field.
 *
 * Return: TRUE if they pair.
 */
static BOOL uacSynchPairs10(const struct UacAltDescs *descs)
{
    const struct Adc1EndpointDesc *data = (const struct Adc1EndpointDesc *) descs->uad_Endpoint[0];
    const struct Adc1EndpointDesc *synch = (const struct Adc1EndpointDesc *) descs->uad_Endpoint[1];

    if((descs->uad_EndpointLength[0] < sizeof(*data)) || (descs->uad_EndpointLength[1] < sizeof(*synch)))
    {
        return TRUE;
    }
    UBYTE named = (data->Endpoint.bEndpointAddress & USB2_EP_DIR_IN) ? (UBYTE) (data->bSynchAddress & ~USB2_EP_DIR_IN)
                                                                     : (UBYTE) (data->bSynchAddress | USB2_EP_DIR_IN);

    return !synch->bSynchAddress && (!data->bSynchAddress || (named == synch->Endpoint.bEndpointAddress));
}

/**
 * uacSynchShift10() - Give a full-speed synch endpoint's period as the
 * shift of its service interval (behaviour §6): it has a new value every
 * 2^bRefresh frames, whatever its bInterval says, and every 2 ms when its
 * descriptor has no bRefresh or one out of range.
 * @refresh: bRefresh, or 0 when the descriptor has none.
 *
 * Return: the shift.
 */
static UBYTE uacSynchShift10(UBYTE refresh)
{
    BOOL given = (refresh >= ADC1_REFRESH_MIN) && (refresh <= ADC1_REFRESH_MAX);

    return given ? refresh : UAC_SYNCH_SHIFT_DEFAULT;
}

/**
 * uacFillEndpoints10() - Fill an alternate's data and synch endpoints
 * (behaviour §6).
 * @build: the pass.
 * @alt: the alternate.
 * @descs: its descriptors.
 *
 * The first endpoint is the data endpoint. 1.0 endpoints have no usage
 * bits, so the synch endpoint is found by rule: the data endpoint is of a
 * kind that has one (uacWantsSynch10()), the second endpoint is
 * isochronous, and the two pair (uacSynchPairs10()). It becomes the model's
 * feedback endpoint, marked as one, with its bRefresh if its descriptor has
 * the field. At full speed its service interval is the period bRefresh
 * gives (uacSynchShift10()); a high-speed one keeps its bInterval's.
 *
 * When the two don't pair, a data endpoint that names no sync type runs
 * without a synch endpoint; any other alternate can't be used.
 *
 * A device whose sync types are wrong (UACQ_SYNC_AS_ADAPTIVE, behaviour
 * §6) plays as an adaptive one and records as a synchronous one, and has no
 * synch endpoint.
 *
 * Return: FALSE if the alternate can't be used for its synch endpoint.
 */
static BOOL uacFillEndpoints10(const struct UacBuild *build, struct UacAlt *alt, const struct UacAltDescs *descs)
{
    const struct Adc1EndpointDesc *second = (const struct Adc1EndpointDesc *) descs->uad_Endpoint[1];

    if(!descs->uad_Endpoint[0])
    {
        return TRUE;
    }
    uacFillEndpoint(build, &alt->ua_Data, descs, 0);
    if(build->ub_Quirks->uq_Bits & UACQ_SYNC_AS_ADAPTIVE)
    {
        alt->ua_Data.uep_Sync = (alt->ua_Data.uep_Address & USB2_EP_DIR_IN) ? UACSY_SYNC : UACSY_ADAPTIVE;
        return TRUE;
    }
    if(!second || ((second->Endpoint.bmAttributes & USB2_EP_XFER_MASK) != USEAF_ISOCHRONOUS) ||
       !uacWantsSynch10(&alt->ua_Data))
    {
        return TRUE;
    }
    if(!uacSynchPairs10(descs))
    {
        return alt->ua_Data.uep_Sync == UACSY_NONE;
    }
    uacFillEndpoint(build, &alt->ua_Feedback, descs, 1);
    alt->ua_Feedback.uep_Usage = UACUS_FEEDBACK;
    alt->ua_Feedback.uep_Refresh = (descs->uad_EndpointLength[1] >= sizeof(*second)) ? second->bRefresh : 0;
    if(build->ub_Set->uds_Speed <= UACS_FULL)
    {
        alt->ua_Feedback.uep_IntervalShift = uacSynchShift10(alt->ua_Feedback.uep_Refresh);
    }
    return TRUE;
}

/**
 * uacFillCsEndpoint10() - Fill what an alternate's class-specific endpoint
 * descriptor says (ADC 1.0 Table 4-21): whether the endpoint has a sampling
 * frequency control and a pitch control, whether packets must be full size,
 * and the lock delay.
 * @alt: the alternate.
 * @descs: its descriptors.
 *
 * Without one (uacCsEndpoint()) the alternate is still usable, with no
 * controls, no lock delay and no flags.
 */
static void uacFillCsEndpoint10(struct UacAlt *alt, const struct UacAltDescs *descs)
{
    const struct Adc1CsEndpointDesc *endpoint = (const struct Adc1CsEndpointDesc *) uacCsEndpoint(descs);

    if(!endpoint)
    {
        return;
    }
    alt->ua_Flags |= UACAF_CS_ENDPOINT |
                     ((endpoint->bmAttributes & ADC1_EP_SAMPLING_FREQ) ? UACAF_RATE_CONTROL : 0) |
                     ((endpoint->bmAttributes & ADC1_EP_MAX_PACKETS_ONLY) ? UACAF_MAX_PACKETS_ONLY : 0);
    alt->ua_Pitch = (endpoint->bmAttributes & ADC1_EP_PITCH) ? (UACA_READ | UACA_WRITE) : 0;
    alt->ua_LockUnit = uacLockUnit(endpoint->bLockDelayUnits);
    alt->ua_LockDelay = (alt->ua_LockUnit != UACLD_NONE) ? uacLe16(endpoint->wLockDelay) : 0;
}

/**
 * uacFormatVerdict10() - Tell whether the class can stream an alternate's
 * format (behaviour §2, §5).
 * @alt: the alternate, its format and rates filled.
 * @descs: its descriptors.
 * @format: its valid Type I format type descriptor, or NULL.
 *
 * It needs both format descriptors, of Type I, the family of plain
 * sample-by-sample formats; a PCM format tag (uacIsPcm10()); a sample size
 * and a channel count the class streams (uacSampleVerdict()); and a rate.
 *
 * Return: UACU_USABLE, or the first of these it fails.
 */
static enum UacUnusable uacFormatVerdict10(const struct UacAlt *alt, const struct UacAltDescs *descs,
                                           const struct Fmt1TypeIFormatDesc *format)
{
    enum UacUnusable verdict = uacSampleVerdict(&alt->ua_Format);

    if(!descs->uad_General || !descs->uad_Format)
    {
        return !descs->uad_General ? UACU_NO_GENERAL : UACU_NO_FORMAT;
    }
    if(descs->uad_Format[offsetof(struct Fmt1TypeIFormatDesc, bFormatType)] != FMT1_FORMAT_TYPE_I)
    {
        return UACU_FORMAT_TYPE;
    }
    if(!format || !uacIsPcm10(alt->ua_Format.ufo_Formats))
    {
        return !format ? UACU_NO_FORMAT : UACU_NOT_PCM;
    }
    return verdict ? verdict : alt->ua_RateCount ? UACU_USABLE : UACU_NO_RATES;
}

/**
 * uacParseAlt10() - Add one alternate setting with endpoints to the model.
 * @build: the pass.
 * @at: a walk standing on its interface descriptor.
 * @stream: the stream it belongs to.
 *
 * The order of the steps matters: the verdict needs the format, the rates
 * and the endpoints, and the stream takes values from the filled alternate.
 * The verdict is the first fault of the format, then of the quirk set's
 * rate rules, then of the data endpoint, then of the synch endpoint.
 */
void uacParseAlt10(struct UacBuild *build, const struct ClsDescWalk *at, struct UacStreamIf *stream)
{
    const struct Usb2InterfaceDesc *interface = (const struct Usb2InterfaceDesc *) at->cdw_Desc;
    struct UacAltDescs descs;
    struct UacAlt alt = { 0 };

    uacGatherAlt(&descs, at, build->ub_Rules);
    const struct Fmt1TypeIFormatDesc *format = uacFormat10(&descs);

    alt.ua_Number = interface->bAlternateSetting;
    uacFillFormat10(build, &alt, &descs, format);
    uacFillRates10(build, &alt, &descs, format);
    BOOL synch = uacFillEndpoints10(build, &alt, &descs);

    uacFillCsEndpoint10(&alt, &descs);
    alt.ua_Unusable = uacFormatVerdict10(&alt, &descs, format);
    alt.ua_Unusable = alt.ua_Unusable ? alt.ua_Unusable : uacRateVerdict10(build, format);
    alt.ua_Unusable = alt.ua_Unusable ? alt.ua_Unusable : uacEndpointVerdict(&alt, &descs);
    alt.ua_Unusable = (alt.ua_Unusable || synch) ? alt.ua_Unusable : UACU_SYNCH;
    uacStreamTakeAlt(stream, &alt);
    uacBuildAlt(build, &alt);
}
