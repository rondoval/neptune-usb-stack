/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the parsers' AudioStreaming interfaces
 *----------------------------------------------------------------------------
 * Pure (design §4.3): what every version's parser does the same way with the
 * interfaces that carry the audio.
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
 *    terminal, "format type" gives the sample size, and the "class-specific
 *    endpoint" adds to the data endpoint.
 *
 * uacParseStreams() runs in both parser passes. For each stream it goes
 * through uacParseStream(), and for each alternate with endpoints through
 * the version's upr_Alt step, which notes where the alternate's descriptors
 * are (uacGatherAlt()) and fills the model's alternate from them (behaviour
 * §5 to §7).
 *
 * uacFinishStreams() runs once, after the fill pass, for what needs the
 * filled model: channel positions taken from the entity graph, and the quirk
 * set's rate limits.
 */

#include <string.h>

#include "front/uac_parse_internal.h"
#include "model/uac_graph.h"
#include "quirks/uac_quirks.h"

#define UAC_FORMAT_HEAD        4     /* any format type descriptor: its type byte */
#define UAC_SPEED_FULL_US      1000
#define UAC_SPEED_HIGH_US      125
#define UAC_MAX_INTERVAL       16
#define UAC_PAIR_RATE_BASE     48000 /* behaviour §5: alternates 1, 2, 3 carry 48, 96, 192 kHz */
#define UAC_PAIR_ALTERNATES    3
#define UAC_FAMILY_48          480   /* the 48 kHz family's rates are 480 : 441 to the 44.1 kHz family's */
#define UAC_FAMILY_44          441

/**
 * uacGatherEndpoint() - Note an endpoint descriptor of an alternate setting.
 * @descs: what the alternate holds so far.
 * @walk: a walk standing on the endpoint descriptor.
 *
 * Only the first two endpoints are kept, and only if long enough to read;
 * the length of each is kept too, for the fields a longer one adds.
 * Every endpoint is counted, kept or not, so that the descriptors following
 * one are credited to the right endpoint.
 */
static void uacGatherEndpoint(struct UacAltDescs *descs, const struct ClsDescWalk *walk)
{
    if((walk->cdw_Length >= sizeof(struct Usb2EndpointDesc)) && (descs->uad_Endpoints < UAC_STREAM_ENDPOINTS))
    {
        descs->uad_Endpoint[descs->uad_Endpoints] = (const struct Usb2EndpointDesc *) walk->cdw_Desc;
        descs->uad_EndpointLength[descs->uad_Endpoints] = walk->cdw_Length;
    }
    descs->uad_Endpoints++;
}

/**
 * uacGatherAfterEndpoint() - Note a descriptor that belongs to the endpoint
 * before it: a companion or the class-specific endpoint descriptor.
 * @descs: what the alternate holds so far.
 * @walk: a walk standing on the descriptor.
 * @slot: the array in @descs for this kind of descriptor, one entry per
 *        endpoint.
 * @minimum: the shortest valid descriptor of this kind.
 *
 * Which endpoint it belongs to follows from its position: the last one seen.
 * The first of a kind per endpoint is kept; those after a third endpoint are
 * ignored.
 *
 * Some devices put the class-specific endpoint descriptor before any
 * endpoint. That one goes to uad_CsBefore. A companion there means nothing
 * and is ignored.
 */
static void uacGatherAfterEndpoint(struct UacAltDescs *descs, const struct ClsDescWalk *walk, const UBYTE **slot,
                                   ULONG minimum)
{
    ULONG endpoint = descs->uad_Endpoints - 1;

    if(walk->cdw_Length < minimum)
    {
        return;
    }
    if(!descs->uad_Endpoints)
    {
        if((slot == descs->uad_CsAfter) && !descs->uad_CsBefore)
        {
            descs->uad_CsBefore = walk->cdw_Desc;
        }
    }
    else if((endpoint < UAC_STREAM_ENDPOINTS) && !slot[endpoint])
    {
        slot[endpoint] = walk->cdw_Desc;
    }
}

/**
 * uacGatherInterface() - Note a class-specific interface descriptor of an
 * alternate setting: its AS general or its format type.
 * @descs: what the alternate holds so far.
 * @walk: a walk standing on the descriptor.
 * @general: the shortest valid AS general descriptor of the version.
 *
 * The first valid one of each counts. An AS general must be complete; a
 * format type only has to reach its type byte, as its length depends on the
 * type, so the length is kept for later checks.
 */
static void uacGatherInterface(struct UacAltDescs *descs, const struct ClsDescWalk *walk, ULONG general)
{
    if((walk->cdw_Subtype == ADC_AS_GENERAL) && !descs->uad_General && (walk->cdw_Length >= general))
    {
        descs->uad_General = walk->cdw_Desc;
    }
    else if((walk->cdw_Subtype == ADC_AS_FORMAT_TYPE) && !descs->uad_Format && (walk->cdw_Length >= UAC_FORMAT_HEAD))
    {
        descs->uad_Format = walk->cdw_Desc;
        descs->uad_FormatLength = walk->cdw_Length;
    }
}

/**
 * uacGatherAlt() - Find the descriptors of one alternate setting.
 * @descs: the result, cleared here.
 * @at: a walk standing on the alternate's interface descriptor.
 * @rules: the version's steps, for its descriptors' shortest lengths.
 *
 * Reads up to the next interface and notes where each descriptor of interest
 * is. Nothing is decoded yet: the order of the descriptors varies between
 * devices, and decoding one may need another.
 */
void uacGatherAlt(struct UacAltDescs *descs, const struct ClsDescWalk *at, const struct UacParseRules *rules)
{
    struct ClsDescWalk walk;

    memset(descs, 0, sizeof(*descs));
    clsDescAlternate(&walk, at);
    while(clsDescNext(&walk))
    {
        if(walk.cdw_Type == UDT_ENDPOINT)
        {
            uacGatherEndpoint(descs, &walk);
        }
        else if(walk.cdw_Type == UDT_SUPERSPEED_EP_COMP)
        {
            uacGatherAfterEndpoint(descs, &walk, descs->uad_Companion, sizeof(struct Usb3SsCompanionDesc));
        }
        else if(walk.cdw_Type == UDT_SUPERSPEED_ISO_COMP)
        {
            uacGatherAfterEndpoint(descs, &walk, descs->uad_IsoCompanion, sizeof(struct Usb3SspIsoCompanionDesc));
        }
        else if((walk.cdw_Type == ADC_CS_ENDPOINT) && (walk.cdw_Subtype == ADC_EP_GENERAL))
        {
            uacGatherAfterEndpoint(descs, &walk, descs->uad_CsAfter, rules->upr_CsEndpointLength);
        }
        else if(walk.cdw_Type == ADC_CS_INTERFACE)
        {
            uacGatherInterface(descs, &walk, rules->upr_GeneralLength);
        }
    }
}

/**
 * uacPayload() - Work out how many bytes an isochronous endpoint can carry in
 * one service interval (behaviour §7).
 * @speed: the device's UACS_* speed.
 * @endpoint: the endpoint descriptor.
 * @companion: its SuperSpeed companion, or NULL.
 * @isoCompanion: its SuperSpeedPlus isochronous companion, or NULL.
 *
 * Where the number is depends on the speed:
 *  - full speed: the packet size in wMaxPacketSize;
 *  - high speed: the packet size times the packets per microframe, which
 *    wMaxPacketSize also holds;
 *  - SuperSpeed and up: dwBytesPerInterval of the isochronous companion,
 *    else wBytesPerInterval of the companion. Without either, as at high
 *    speed.
 *
 * Return: the payload in bytes.
 */
static ULONG uacPayload(enum UacSpeed speed, const struct Usb2EndpointDesc *endpoint, const UBYTE *companion,
                        const UBYTE *isoCompanion)
{
    UWORD packet = uacLe16(endpoint->wMaxPacketSize);
    ULONG size = packet & USB2_MAXPACKET_SIZE_MASK;
    ULONG transactions = 1 + ((packet >> USB2_MAXPACKET_MULT_SHIFT) & USB2_MAXPACKET_MULT_MASK);

    if((speed >= UACS_SUPER) && isoCompanion)
    {
        return uacLe32(((const struct Usb3SspIsoCompanionDesc *) isoCompanion)->dwBytesPerInterval);
    }
    if((speed >= UACS_SUPER) && companion)
    {
        return uacLe16(((const struct Usb3SsCompanionDesc *) companion)->wBytesPerInterval);
    }
    return (speed >= UACS_HIGH) ? size * transactions : size;
}

/**
 * uacFillEndpoint() - Fill the model's description of an isochronous
 * endpoint.
 * @build: the pass, for the device's speed.
 * @out: the model's endpoint.
 * @descs: the alternate's descriptors.
 * @index: which endpoint: 0 data, 1 feedback. It must have been noted.
 *
 * The service interval, how often the endpoint is served, is stored as the
 * bus interval (1000 us at full speed or below, 125 us above) and a shift.
 * At full speed the shift is 0 whatever bInterval says. Above, bInterval 1
 * to UAC_MAX_INTERVAL means 2^(bInterval - 1) microframes, and any other
 * value counts as one.
 */
void uacFillEndpoint(const struct UacBuild *build, struct UacEndpoint *out, const struct UacAltDescs *descs,
                     ULONG index)
{
    const struct Usb2EndpointDesc *endpoint = descs->uad_Endpoint[index];
    enum UacSpeed speed = build->ub_Set->uds_Speed;
    BOOL full = speed <= UACS_FULL;

    out->uep_Address = endpoint->bEndpointAddress;
    out->uep_Transfer = (enum UacTransferType) (endpoint->bmAttributes & USB2_EP_XFER_MASK);
    out->uep_Sync = (enum UacSyncType) ((endpoint->bmAttributes >> USB2_EP_SYNC_SHIFT) & USB2_EP_SYNC_MASK);
    out->uep_Usage = (enum UacUsageType) ((endpoint->bmAttributes >> USB2_EP_USAGE_SHIFT) & USB2_EP_USAGE_MASK);
    out->uep_MaxPacket = uacLe16(endpoint->wMaxPacketSize);
    out->uep_Interval = endpoint->bInterval;
    out->uep_BusInterval = full ? UAC_SPEED_FULL_US : UAC_SPEED_HIGH_US;
    out->uep_IntervalShift = (!full && endpoint->bInterval && (endpoint->bInterval <= UAC_MAX_INTERVAL))
                             ? (UBYTE) (endpoint->bInterval - 1) : 0;
    out->uep_Payload = uacPayload(speed, endpoint, descs->uad_Companion[index], descs->uad_IsoCompanion[index]);
}

/**
 * uacCsEndpoint() - Find an alternate's class-specific endpoint descriptor.
 * @descs: the alternate's descriptors.
 *
 * It belongs right after the data endpoint, but devices misplace it, so it is
 * taken from after the data endpoint, else after the second endpoint, else
 * before both (behaviour §2).
 *
 * Return: the descriptor, at least as long as the version's shortest, or
 * NULL if the alternate has none.
 */
const UBYTE *uacCsEndpoint(const struct UacAltDescs *descs)
{
    return descs->uad_CsAfter[0] ? descs->uad_CsAfter[0] :
           descs->uad_CsAfter[1] ? descs->uad_CsAfter[1] : descs->uad_CsBefore;
}

/**
 * uacLockUnit() - Translate the unit of the lock delay, the time a device
 * needs to lock its clock to the stream (ADC 1.0 Table 4-21, ADC 2.0
 * §4.10.1.2).
 * @code: bLockDelayUnits.
 *
 * Return: the unit; UACLD_NONE for undefined and the reserved codes.
 */
enum UacLockUnit uacLockUnit(UBYTE code)
{
    return (code == ADC_LOCK_DELAY_MS) ? UACLD_MILLISECONDS : (code == ADC_LOCK_DELAY_SAMPLES) ? UACLD_SAMPLES
                                                                                              : UACLD_NONE;
}

/**
 * uacSampleVerdict() - Tell whether the class can stream samples of a
 * format's size and channel count (behaviour §5): 1 to UAC_MAX_SUBSLOT bytes
 * per sample, 1 to UAC_MAX_CHANNELS channels.
 * @format: the format.
 *
 * Return: UACU_USABLE, or the first of these it fails.
 */
enum UacUnusable uacSampleVerdict(const struct UacFormat *format)
{
    if(!format->ufo_Subslot || (format->ufo_Subslot > UAC_MAX_SUBSLOT))
    {
        return UACU_SUBSLOT;
    }
    return (!format->ufo_Channels || (format->ufo_Channels > UAC_MAX_CHANNELS)) ? UACU_NO_CHANNELS : UACU_USABLE;
}

/**
 * uacEndpointVerdict() - Tell whether an alternate's data endpoint can
 * stream: there is one, it is isochronous, and its payload is above 0.
 * @alt: the alternate, its endpoints filled.
 * @descs: its descriptors.
 *
 * Return: UACU_USABLE, or the first of these it fails.
 */
enum UacUnusable uacEndpointVerdict(const struct UacAlt *alt, const struct UacAltDescs *descs)
{
    if(!descs->uad_Endpoint[0])
    {
        return UACU_NO_ENDPOINT;
    }
    if(alt->ua_Data.uep_Transfer != UACTT_ISOCHRONOUS)
    {
        return UACU_NOT_ISOCHRONOUS;
    }
    return alt->ua_Data.uep_Payload ? UACU_USABLE : UACU_NO_PAYLOAD;
}

/**
 * uacStreamTakeAlt() - Count an alternate into its stream, and take from it
 * what holds for the whole stream.
 * @stream: the stream.
 * @alt: the alternate, filled.
 *
 * The stream's direction is that of the first alternate's data endpoint. Its
 * terminal is the first one an alternate names.
 */
void uacStreamTakeAlt(struct UacStreamIf *stream, const struct UacAlt *alt)
{
    if(!stream->usi_AltCount++)
    {
        stream->usi_Direction = (alt->ua_Data.uep_Address & USB2_EP_DIR_IN) ? UACDIR_IN : UACDIR_OUT;
    }
    if(!stream->usi_Terminal)
    {
        stream->usi_Terminal = alt->ua_Terminal;
    }
}

/**
 * uacPairLow() - Give the lower rate of a rate pair from the upper one:
 * 44100 for 48000, 88200 for 96000, 176400 for 192000.
 * @top: the pair's upper rate, one of the 48 kHz family.
 *
 * Return: the matching 44.1 kHz family rate.
 */
ULONG uacPairLow(ULONG top)
{
    return top / UAC_FAMILY_48 * UAC_FAMILY_44;
}

/**
 * uacParseStream() - Add one AudioStreaming interface, with its alternate
 * settings, to the model.
 * @build: the pass.
 * @number: the interface number.
 *
 * Walks the whole configuration for this interface's descriptors, one per
 * alternate. Those with endpoints are added one after another, so the stream
 * only stores the first one's index and their number. Of those without
 * endpoints, the first one's number is kept as the zero alternate.
 */
static void uacParseStream(struct UacBuild *build, UBYTE number)
{
    struct UacStreamIf stream =
    {
        .usi_FirstAlt = (UWORD) build->ub_Added.ubc_Alts,
        .usi_Interface = number,
        .usi_ZeroAlt = UAC_NO_ALTERNATE,
    };
    struct ClsDescWalk walk;

    clsDescBegin(&walk, build->ub_Set->uds_Image, build->ub_Set->uds_ImageLength);
    while(clsDescNext(&walk))
    {
        const struct Usb2InterfaceDesc *interface = uacInterfaceAt(&walk);

        if(!interface || (interface->bInterfaceNumber != number))
        {
            continue;
        }
        if(interface->bNumEndpoints)
        {
            build->ub_Rules->upr_Alt(build, &walk, &stream);
        }
        else if(stream.usi_ZeroAlt == UAC_NO_ALTERNATE)
        {
            stream.usi_ZeroAlt = interface->bAlternateSetting;
        }
    }
    uacBuildStream(build, &stream);
}

/**
 * uacParseStreams() - Add every AudioStreaming interface of the function, in
 * the order the configuration first names them.
 * @build: the pass, after the version's scope step has filled ub_Scope.
 *
 * An interface counts if it has the AudioStreaming subclass and is in the
 * function's scope, and the Audio class unless the version's scope names its
 * streams one by one (upr_AnyClass). Its protocol is the version's to check,
 * per alternate. The interface has a descriptor for each of its alternates,
 * so a set of those seen makes it parsed once.
 */
void uacParseStreams(struct UacBuild *build)
{
    UBYTE seen[UAC_INTERFACE_SET_BYTES] = { 0 };
    struct ClsDescWalk walk;

    clsDescBegin(&walk, build->ub_Set->uds_Image, build->ub_Set->uds_ImageLength);
    while(clsDescNext(&walk))
    {
        const struct Usb2InterfaceDesc *interface = uacInterfaceAt(&walk);

        if(interface && ((interface->bInterfaceClass == AUDIO_CLASSCODE) || build->ub_Rules->upr_AnyClass) &&
           (interface->bInterfaceSubClass == ADC_SUBCLASS_STREAMING) &&
           clsBitTest(build->ub_Scope, interface->bInterfaceNumber) && !clsBitTest(seen, interface->bInterfaceNumber))
        {
            clsBitSet(seen, interface->bInterfaceNumber);
            uacParseStream(build, interface->bInterfaceNumber);
        }
    }
}

/**
 * uacClusterVisit() - A graph visitor that stops at the first entity with a
 * channel cluster of its own.
 * @context: a UWORD for that cluster's reference.
 * @entity: the entity visited.
 * @from: unused.
 *
 * Return: UACG_STOP at a cluster, else UACG_FOLLOW_ALL.
 */
static LONG uacClusterVisit(APTR context, const struct UacEntity *entity, const struct UacEntity *from)
{
    (void) from;
    if(!entity->ue_Cluster)
    {
        return UACG_FOLLOW_ALL;
    }
    *(UWORD *) context = entity->ue_Cluster;
    return UACG_STOP;
}

/**
 * uacFixAltPositions() - Take channel positions from the entity graph for an
 * alternate that names none (behaviour §5).
 * @function: the model, filled.
 * @alt: the alternate.
 *
 * Applies if the channel bits of the alternate's own cluster are all 0. The
 * first cluster found from its terminal upstream, the terminal's own
 * included, then lends its positions, provided it has bits and the same
 * number of channels. Otherwise the positions assumed when the cluster was
 * read stay.
 */
static void uacFixAltPositions(struct UacFunction *function, const struct UacAlt *alt)
{
    static const struct UacVisitor Visitor = { uacClusterVisit, UACG_UPSTREAM, UACG_LOOP_SKIPS };
    UacClusterRef reference = alt->ua_Format.ufo_Cluster;
    struct UacCluster *cluster = reference ? &function->uf_Clusters[UAC_INDEX(reference)] : NULL;
    UWORD terminal = 0;

    if(!cluster || cluster->ucl_Config)
    {
        return;
    }
    uacGraphWalk(function, alt->ua_Terminal, &Visitor, &terminal);
    const struct UacCluster *source = uacFindCluster(function, terminal);

    if(source && source->ucl_Config && (source->ucl_Channels == cluster->ucl_Channels))
    {
        memcpy(cluster->ucl_Position, source->ucl_Position, sizeof(cluster->ucl_Position));
    }
}

/**
 * uacRateLimit() - Find the quirk set's rate limit for an alternate setting.
 * @quirks: the quirk set.
 * @number: the alternate setting's number.
 *
 * A row for alternate number 0 applies to every alternate that has no row of
 * its own.
 *
 * Return: the alternate's own row, else the row for number 0, else NULL.
 */
static const struct UacRateLimit *uacRateLimit(const struct UacQuirks *quirks, UBYTE number)
{
    const struct UacRateLimit *fallback = NULL;

    for(ULONG i = 0; i < quirks->uq_RateLimitCount; i++)
    {
        const struct UacRateLimit *limit = &quirks->uq_RateLimits[i];

        if(limit->url_Alternate == number)
        {
            return limit;
        }
        fallback = limit->url_Alternate ? fallback : limit;
    }
    return fallback;
}

/**
 * uacPairsByNumber() - The second half of the quirk "rate pairs per
 * alternate": go by the alternate's number where no format descriptor named a
 * top rate (behaviour §5).
 * @function: the model, for the quirk set.
 * @stream: the stream, all its alternates counted.
 * @alt: one of its alternates.
 *
 * Applies if the stream has a valid alternate settings control and more than
 * two alternates. Alternate 1 then carries 44.1 and 48 kHz, alternate 2 88.2
 * and 96 kHz, alternate 3 176.4 and 192 kHz. This needs the stream's count of
 * alternates, so it can't be done while they are parsed.
 */
static void uacPairsByNumber(const struct UacFunction *function, const struct UacStreamIf *stream, struct UacAlt *alt)
{
    BOOL pairs = (function->uf_Quirks.uq_Bits & UACQ_ALT_RATE_PAIRS) && !alt->ua_RateMax &&
                 (stream->usi_ValidAlts & UACA_READ) && (stream->usi_AltCount > 2);

    if(pairs && alt->ua_Number && (alt->ua_Number <= UAC_PAIR_ALTERNATES))
    {
        alt->ua_RateMax = UAC_PAIR_RATE_BASE << (alt->ua_Number - 1);
        alt->ua_RateMin = uacPairLow(alt->ua_RateMax);
    }
}

/**
 * uacLimitAlt() - Apply the quirk set's rate limits to an alternate
 * (behaviour §5).
 * @function: the model.
 * @stream: the stream.
 * @alt: one of its alternates.
 *
 * There are two sources: the pairs by alternate number, and the quirk set's
 * list of limits. A row of the list replaces whatever was set before. A row
 * with a highest rate of 0 allows no rate, which makes an otherwise usable
 * alternate unusable.
 */
static void uacLimitAlt(const struct UacFunction *function, const struct UacStreamIf *stream, struct UacAlt *alt)
{
    const struct UacRateLimit *limit = uacRateLimit(&function->uf_Quirks, alt->ua_Number);

    uacPairsByNumber(function, stream, alt);
    if(limit)
    {
        alt->ua_RateMin = limit->url_Min;
        alt->ua_RateMax = limit->url_Max;
    }
    if(!alt->ua_Unusable && limit && !limit->url_Max)
    {
        alt->ua_Unusable = UACU_RATE_LIMIT;
    }
}

/**
 * uacFinishStreams() - Complete the alternates of a filled model with what
 * couldn't be decided while parsing them: channel positions from the entity
 * graph, and the rate limits.
 * @function: the model, filled.
 */
void uacFinishStreams(struct UacFunction *function)
{
    for(ULONG i = 0; i < function->uf_StreamCount; i++)
    {
        const struct UacStreamIf *stream = &function->uf_Streams[i];
        struct UacAlt *alts = &function->uf_Alts[stream->usi_FirstAlt];

        for(ULONG j = 0; j < stream->usi_AltCount; j++)
        {
            uacFixAltPositions(function, &alts[j]);
            uacLimitAlt(function, stream, &alts[j]);
        }
    }
}
