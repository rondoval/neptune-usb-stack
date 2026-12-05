/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ADC 2.0 parser's AudioStreaming interfaces
 *----------------------------------------------------------------------------
 * Pure (design §4.3): reads the part of a USB Audio 2.0 device's descriptors
 * that describes how audio gets in and out of the function.
 *
 * Terms:
 *  - AudioStreaming interface, or stream: carries audio in one direction. It
 *    connects to one terminal of the entity graph.
 *  - alternate setting, or alternate: one of the configurations a host can
 *    select on an interface. Each offers one sample format and the endpoints
 *    for it.
 *  - zero alternate: an alternate without endpoints, which takes no bus
 *    bandwidth.
 *  - data endpoint: the alternate's first endpoint; the audio goes over it.
 *  - feedback endpoint: a second endpoint on which the device reports how
 *    fast it wants the data.
 *  - companion: a descriptor after an endpoint that adds SuperSpeed fields.
 *  - class-specific descriptors: the audio ones. "AS general" names the
 *    terminal and the channels, "format type" gives the sample size, and the
 *    "class-specific endpoint" adds to the data endpoint.
 *
 * The shared walk (uac_parse_stream.c) calls uacParseAlt20() for each
 * alternate with endpoints. It notes where the alternate's descriptors are
 * (uacGatherAlt()) and then fills the model's alternate from them
 * (behaviour §5 to §7).
 *
 * An alternate that can't stream is still added, with the reason in
 * ua_Unusable; the rest of the stream is kept.
 */

#include <stddef.h>
#include <string.h>

#include "front/uac_parse20_internal.h"
#include "quirks/uac_quirks.h"

#define UAC_FORMAT_MAX_RATE    6     /* behaviour §5: a 10-byte format names the top rate */
#define UAC_FORMAT_RATE_LENGTH 10

/**
 * uacFillFormat() - Fill an alternate's terminal and sample format from its
 * AS general and format type descriptors.
 * @build: the pass; the alternate's channel cluster is added to the model.
 * @alt: the alternate.
 * @descs: its descriptors.
 *
 * The AS general descriptor gives the terminal, the data formats, the channel
 * count and the cluster; ufo_Cluster gets the cluster's reference, index + 1.
 * The format type descriptor gives the bytes per sample (subslot) and the
 * bits used of them, read by the Type I layout; uacFormatVerdict() rejects
 * other types.
 *
 * A missing descriptor leaves its fields 0, and uacAltVerdict() then marks
 * the alternate unusable.
 */
static void uacFillFormat(struct UacBuild *build, struct UacAlt *alt, const struct UacAltDescs *descs)
{
    const struct Adc2AsGeneralDesc *general = (const struct Adc2AsGeneralDesc *) descs->uad_General;
    struct UacCluster cluster;

    if(general)
    {
        alt->ua_Terminal = general->bTerminalLink;
        alt->ua_Format.ufo_Formats = uacLe32(general->bmFormats);
        alt->ua_Format.ufo_Channels = general->Cluster.bNrChannels;
        uacReadCluster20(&general->Cluster, &cluster);
        alt->ua_Format.ufo_Cluster = uacBuildCluster(build, &cluster);
    }
    if(descs->uad_Format && (descs->uad_FormatLength >= sizeof(struct Fmt2TypeIFormatDesc)))
    {
        const struct Fmt2TypeIFormatDesc *format = (const struct Fmt2TypeIFormatDesc *) descs->uad_Format;

        alt->ua_Format.ufo_Subslot = format->bSubslotSize;
        alt->ua_Format.ufo_Bits = format->bBitResolution;
    }
}

/**
 * uacFillCsEndpoint() - Fill what an alternate's class-specific endpoint
 * descriptor says: whether packets must be full size, whether there is a
 * pitch control, and the lock delay.
 * @alt: the alternate.
 * @descs: its descriptors.
 *
 * Without one (uacCsEndpoint()) the alternate is still usable, with no pitch
 * control, no lock delay and no flags.
 */
static void uacFillCsEndpoint(struct UacAlt *alt, const struct UacAltDescs *descs)
{
    const struct Adc2CsEndpointDesc *endpoint = (const struct Adc2CsEndpointDesc *) uacCsEndpoint(descs);

    if(!endpoint)
    {
        return;
    }
    alt->ua_Flags |= UACAF_CS_ENDPOINT |
                     ((endpoint->bmAttributes & ADC2_EP_MAX_PACKETS_ONLY) ? UACAF_MAX_PACKETS_ONLY : 0);
    alt->ua_Pitch = uacAccess(endpoint->bmControls, 0);
    alt->ua_LockUnit = uacLockUnit(endpoint->bLockDelayUnits);
    alt->ua_LockDelay = (alt->ua_LockUnit != UACLD_NONE) ? uacLe16(endpoint->wLockDelay) : 0;
}

/**
 * uacFormatVerdict() - Tell whether the class can stream a sample format
 * (behaviour §5).
 * @format: the format.
 * @type: its format type descriptor's bFormatType.
 *
 * It has to be:
 *  - Type I, the family of plain sample-by-sample formats;
 *  - PCM: the PCM bit of bmFormats set and the raw data bit clear. A
 *    bmFormats of 0 counts as PCM;
 *  - 1 to UAC_MAX_SUBSLOT bytes per sample;
 *  - 1 to UAC_MAX_CHANNELS channels.
 *
 * Return: UACU_USABLE, or the first of these it fails.
 */
static enum UacUnusable uacFormatVerdict(const struct UacFormat *format, UBYTE type)
{
    BOOL pcm = !format->ufo_Formats ||
               ((format->ufo_Formats & FMT2_PCM) && !(format->ufo_Formats & FMT2_TYPE_I_RAW_DATA));

    if(type != FMT2_FORMAT_TYPE_I)
    {
        return UACU_FORMAT_TYPE;
    }
    return pcm ? uacSampleVerdict(format) : UACU_NOT_PCM;
}

/**
 * uacAltVerdict() - Tell whether an alternate setting can stream.
 * @alt: the alternate, its format and endpoints filled.
 * @descs: its descriptors.
 *
 * It needs the 2.0 protocol, both format descriptors, a format the class can
 * stream, and an isochronous data endpoint with a payload above 0.
 *
 * Return: UACU_USABLE, or the first reason it can't.
 */
static enum UacUnusable uacAltVerdict(const struct UacAlt *alt, const struct UacAltDescs *descs)
{
    if(descs->uad_Protocol != ADC_PROTOCOL_20)
    {
        return UACU_PROTOCOL;
    }
    if(!descs->uad_General || !descs->uad_Format)
    {
        return !descs->uad_General ? UACU_NO_GENERAL : UACU_NO_FORMAT;
    }
    enum UacUnusable verdict = uacFormatVerdict(&alt->ua_Format,
                                                descs->uad_Format[offsetof(struct Fmt2TypeIFormatDesc, bFormatType)]);

    return verdict ? verdict : uacEndpointVerdict(alt, descs);
}

/**
 * uacFillRatePairs() - Limit an alternate's rates by its format descriptor,
 * for devices with the quirk "rate pairs per alternate" (behaviour §5).
 * @build: the pass, for the quirk set.
 * @alt: the alternate; ua_RateMin and ua_RateMax are set.
 * @descs: its descriptors.
 *
 * These devices (Focusrite) have one clock that lists every rate, although an
 * alternate only runs some of them. Their longer, 10-byte format descriptor
 * names the alternate's highest rate.
 *
 * If the interface has a valid alternate settings control, only the rate pair
 * at that top is allowed (44.1 and 48 kHz, and so on); otherwise every rate
 * up to it. Without the quirk or the long descriptor nothing is set here, but
 * see uacPairsByNumber() (uac_parse_stream.c).
 */
static void uacFillRatePairs(const struct UacBuild *build, struct UacAlt *alt, const struct UacAltDescs *descs)
{
    const struct Adc2AsGeneralDesc *general = (const struct Adc2AsGeneralDesc *) descs->uad_General;
    BOOL valid = general && uacControlAccess(general->bmControls, 1);

    if(!(build->ub_Quirks->uq_Bits & UACQ_ALT_RATE_PAIRS) || (descs->uad_FormatLength < UAC_FORMAT_RATE_LENGTH))
    {
        return;
    }
    alt->ua_RateMax = uacLe32(descs->uad_Format + UAC_FORMAT_MAX_RATE);
    alt->ua_RateMin = valid ? uacPairLow(alt->ua_RateMax) : 0;
}

/**
 * uacFillEndpoints() - Fill an alternate's data and feedback endpoints
 * (behaviour §6).
 * @build: the pass.
 * @alt: the alternate.
 * @descs: its descriptors.
 *
 * The first endpoint is the data endpoint. The second is taken as the
 * feedback endpoint only if it is isochronous with feedback usage; 2.0 pairs
 * the two by position. An endpoint not filled keeps address 0, "none".
 */
static void uacFillEndpoints(const struct UacBuild *build, struct UacAlt *alt, const struct UacAltDescs *descs)
{
    const struct Usb2EndpointDesc *second = descs->uad_Endpoint[1];
    UBYTE attributes = second ? second->bmAttributes : 0;

    if(descs->uad_Endpoint[0])
    {
        uacFillEndpoint(build, &alt->ua_Data, descs, 0);
    }
    if(second && ((attributes & USB2_EP_XFER_MASK) == USEAF_ISOCHRONOUS) &&
       (((attributes >> USB2_EP_USAGE_SHIFT) & USB2_EP_USAGE_MASK) == UACUS_FEEDBACK))
    {
        uacFillEndpoint(build, &alt->ua_Feedback, descs, 1);
    }
}

/**
 * uacStreamTakeControls() - Take a stream's two interface controls (active
 * alternate setting, valid alternate settings) from the AS general
 * descriptor that gives the stream its terminal: the first one there is.
 * @stream: the stream, before the alternate is counted into it.
 * @descs: the alternate's descriptors.
 */
static void uacStreamTakeControls(struct UacStreamIf *stream, const struct UacAltDescs *descs)
{
    const struct Adc2AsGeneralDesc *general = (const struct Adc2AsGeneralDesc *) descs->uad_General;

    if(general && !stream->usi_Terminal)
    {
        stream->usi_ActiveAlt = uacAccess(general->bmControls, 0);
        stream->usi_ValidAlts = uacAccess(general->bmControls, 1);
    }
}

/**
 * uacParseAlt20() - Add one alternate setting with endpoints to the model.
 * @build: the pass.
 * @at: a walk standing on its interface descriptor.
 * @stream: the stream it belongs to.
 *
 * The order of the steps matters: the verdict needs the format and the
 * endpoints, and the stream takes values from the filled alternate.
 */
void uacParseAlt20(struct UacBuild *build, const struct ClsDescWalk *at, struct UacStreamIf *stream)
{
    const struct Usb2InterfaceDesc *interface = (const struct Usb2InterfaceDesc *) at->cdw_Desc;
    struct UacAltDescs descs;
    struct UacAlt alt = { 0 };

    uacGatherAlt(&descs, at, build->ub_Rules);
    descs.uad_Protocol = interface->bInterfaceProtocol;
    alt.ua_Number = interface->bAlternateSetting;
    uacFillFormat(build, &alt, &descs);
    uacFillEndpoints(build, &alt, &descs);
    uacFillCsEndpoint(&alt, &descs);
    uacFillRatePairs(build, &alt, &descs);
    alt.ua_Unusable = uacAltVerdict(&alt, &descs);
    uacStreamTakeControls(stream, &descs);
    uacStreamTakeAlt(stream, &alt);
    uacBuildAlt(build, &alt);
}

