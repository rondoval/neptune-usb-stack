/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the device summary
 *----------------------------------------------------------------------------
 * Pure (design §15.4): the device window's Device page, a device in a few
 * lines for its user. The dump (uac_diag.c) has the rest, for a report:
 *
 *   UMC204HD 192k by BEHRINGER
 *   USB Audio 2.0, high speed, USB ID 1397:0508, release 1.12
 *
 *   Playback
 *     4 channels: Out 1, Out 2, Out 3, Out 4
 *     16 or 24 bits, 44.1 to 192 kHz
 *     Asynchronous, with a feedback endpoint
 *     Plays to: Speakers
 *
 *   Clock
 *     UMC204HD 192k Internal Clock, now 192 kHz
 *
 *   AHI modes
 *     0x0adc0000  UMC204HD 192k: 16 bit stereo
 *     Outputs: Out 1-2, Out 3-4, All
 *
 *   Fixes
 *     Playback first: built in
 *
 * A section is a heading after a blank line, its items indented by two
 * spaces. Each writer below says what its lines mean.
 */

#include "diag/uac_diag.h"
#include "clock/uac_clock.h"
#include "common/cls_count.h"
#include "model/uac_names.h"
#include "model/uac_wire.h"
#include "portmap/uac_portmap.h"
#include "quirks/uac_quirks.h"

#define UAC_HZ_PER_KHZ          1000    /* a rate's thousands of hertz are its kilohertz */
#define UAC_DECIMAL_BASE        10      /* what a decimal place is worth against the next */
#define UAC_MOST_BITS           32      /* the widest sample a resolution mask holds: bit n - 1 for n bits */
#define UAC_MASK_BITS           32      /* the bits of a ULONG mask, the interfaces a quirk set may leave out */
#define UAC_SUMMARY_CHANNELS    16      /* the channels a stream's line names; more are "..." */
#define UAC_SUMMARY_REACH       160     /* room for the terminals a stream reaches: four names, then "..." */
#define UAC_BCD_DIGIT_BITS      4       /* bits in one BCD digit */
#define UAC_STREAM_DIRECTIONS   2       /* playback and recording, by UACDIR_* */

/* The bus speeds in words, by UACS_* */
static const char *const SpeedWords[] = { "low speed", "full speed", "high speed", "SuperSpeed", "SuperSpeed Plus" };

/* The synchronization types in words (USB 2.0 §5.12.4.1), by UACSY_* */
static const char *const SyncWords[] =
{
    [UACSY_NONE] = "No synchronization type",
    [UACSY_ASYNC] = "Asynchronous",
    [UACSY_ADAPTIVE] = "Adaptive",
    [UACSY_SYNC] = "Synchronous",
};

/* A stream's heading, by UACDIR_* */
static const char *const DirectionWords[] = { [UACDIR_OUT] = "Playback", [UACDIR_IN] = "Recording" };

_Static_assert(CLS_COUNT(SpeedWords) == UACS_SPEEDS, "words for every speed");
_Static_assert(CLS_COUNT(SyncWords) == UACSY_TYPES, "words for every synchronization type");
_Static_assert(CLS_COUNT(DirectionWords) == UAC_STREAM_DIRECTIONS, "a heading for every direction");

/* What a stream's usable alternate settings offer, gathered for its lines */
struct UacStreamOffer
{
    const struct UacAlt *uso_Widest;        /* the usable alternate with the most channels, the first of equals;
                                               NULL: none is usable */
    const struct UacCluster *uso_Cluster;   /* the widest's cluster, which names the channels; NULL: none */
    ULONG uso_Bits;                         /* bit n - 1 set: a usable alternate carries n-bit samples */
    UBYTE uso_Fewest;                       /* the fewest channels a usable alternate carries */
    UBYTE uso_Most;                         /* the most: the widest's */
    UBYTE uso_Pad[2];                       /* padding: rounds the size up to a multiple of four bytes */
};

/**
 * uacSummarySection() - Start a section: a blank line, then its heading.
 * @strbuf: the string buffer.
 * @heading: the heading.
 * @number: written after the heading, "Playback 2"; 0 for none.
 */
static void uacSummarySection(struct ClsStrBuf *strbuf, const char *heading, ULONG number)
{
    clsStrBufChar(strbuf, '\n');
    clsStrBufText(strbuf, heading);
    if(number)
    {
        clsStrBufChar(strbuf, ' ');
        clsStrBufDecimal(strbuf, (LONG) number);
    }
    clsStrBufChar(strbuf, '\n');
}

/**
 * uacSummaryItem() - Start an item line of a section: two spaces, then a
 * text.
 * @strbuf: the string buffer.
 * @text: the text.
 */
static void uacSummaryItem(struct ClsStrBuf *strbuf, const char *text)
{
    clsStrBufText(strbuf, "  ");
    clsStrBufText(strbuf, text);
}

/**
 * uacSummaryBcd() - Write a BCD release as major.minor.
 * @strbuf: the string buffer.
 * @bcd: the release, as bcdADC and bcdDevice hold it.
 * @digits: the minor's digits: 1 for bcdADC ("2.0"), 2 for bcdDevice ("1.12").
 */
static void uacSummaryBcd(struct ClsStrBuf *strbuf, UWORD bcd, ULONG digits)
{
    UBYTE minor = uacLowByte(bcd);

    clsStrBufHex(strbuf, uacHighByte(bcd), 0);
    clsStrBufChar(strbuf, '.');
    clsStrBufHex(strbuf, (digits == 1) ? (ULONG) (minor >> UAC_BCD_DIGIT_BITS) : minor, digits);
}

/**
 * uacSummaryHeader() - Write the device's two lines.
 * @strbuf: the string buffer.
 * @function: the model.
 *
 *   UMC204HD 192k by BEHRINGER
 *   USB Audio 2.0, high speed, USB ID 1397:0508, release 1.12
 *
 * The product and manufacturer strings ("USB audio device" without a
 * product string, no "by" without a manufacturer's); the Audio Device Class
 * release; the bus speed; the vendor and product IDs; bcdDevice.
 */
static void uacSummaryHeader(struct ClsStrBuf *strbuf, const struct UacFunction *function)
{
    const struct UacDescSet *set = function->uf_Set;
    const char *product = uacSetFindString(set, set->uds_ProductString);
    const char *maker = uacSetFindString(set, set->uds_ManufacturerString);

    clsStrBufText(strbuf, product ? product : "USB audio device");
    if(maker)
    {
        clsStrBufText(strbuf, " by ");
        clsStrBufText(strbuf, maker);
    }
    clsStrBufText(strbuf, "\nUSB Audio ");
    uacSummaryBcd(strbuf, function->uf_Version, 1);
    clsStrBufText(strbuf, ", ");
    clsStrBufText(strbuf, SpeedWords[function->uf_Speed]);
    clsStrBufText(strbuf, ", USB ID ");
    clsStrBufHex(strbuf, function->uf_Vendor, 4);
    clsStrBufChar(strbuf, ':');
    clsStrBufHex(strbuf, function->uf_Product, 4);
    clsStrBufText(strbuf, ", release ");
    uacSummaryBcd(strbuf, function->uf_Device, 2);
    clsStrBufChar(strbuf, '\n');
}

/**
 * uacSummaryKhz() - Write a rate in kHz, its fraction without the zeros at
 * its end: 44100 is "44.1", 11025 "11.025", 48000 "48".
 * @strbuf: the string buffer.
 * @hz: the rate in Hz.
 */
static void uacSummaryKhz(struct ClsStrBuf *strbuf, ULONG hz)
{
    ULONG fraction = hz % UAC_HZ_PER_KHZ;
    ULONG place = UAC_HZ_PER_KHZ / UAC_DECIMAL_BASE;

    clsStrBufDecimal(strbuf, (LONG) (hz / UAC_HZ_PER_KHZ));
    clsStrBufText(strbuf, fraction ? "." : "");
    while(fraction)
    {
        clsStrBufChar(strbuf, (char) ('0' + fraction / place));
        fraction %= place;
        place /= UAC_DECIMAL_BASE;
    }
}

/**
 * uacSummaryDomain() - Find the clock domain a stream runs on.
 * @clocks: the clock table, or NULL before it is built.
 * @function: the model.
 * @stream: the stream.
 *
 * Return: the domain, or NULL for none.
 */
static const struct UacDomain *uacSummaryDomain(const struct UacClockTable *clocks, const struct UacFunction *function,
                                                const struct UacStreamIf *stream)
{
    UacDomainRef domain = clocks ? uacClockStreamRef(clocks, function, stream) : 0;

    return domain ? &clocks->uck_Domains[UAC_INDEX(domain)] : NULL;
}

/**
 * uacSummaryRates() - Write the rates a clock domain runs at: its lowest to
 * its highest, "44.1 to 192 kHz"; its one, "48 kHz"; or "no rates".
 * @strbuf: the string buffer.
 * @domain: the domain, or NULL for none.
 */
static void uacSummaryRates(struct ClsStrBuf *strbuf, const struct UacDomain *domain)
{
    if(!domain || !domain->udm_RateCount)
    {
        clsStrBufText(strbuf, "no rates");
        return;
    }
    uacSummaryKhz(strbuf, domain->udm_Rates[0]);
    if(domain->udm_RateCount > 1)
    {
        clsStrBufText(strbuf, " to ");
        uacSummaryKhz(strbuf, domain->udm_Rates[domain->udm_RateCount - 1]);
    }
    clsStrBufText(strbuf, " kHz");
}

/**
 * uacSummaryAltChannels() - Give the channels an alternate setting carries:
 * its cluster's, else its AS general descriptor's bNrChannels.
 * @function: the model.
 * @alt: the alternate.
 *
 * Return: the channels.
 */
static UBYTE uacSummaryAltChannels(const struct UacFunction *function, const struct UacAlt *alt)
{
    const struct UacCluster *cluster = uacFindCluster(function, alt->ua_Format.ufo_Cluster);

    return cluster ? cluster->ucl_Channels : alt->ua_Format.ufo_Channels;
}

/**
 * uacSummaryOffer() - Gather what a stream's usable alternate settings
 * offer: the widest, the fewest channels, the resolutions.
 * @function: the model.
 * @stream: the stream.
 * @offer: filled; its uso_Widest NULL when no alternate is usable.
 */
static void uacSummaryOffer(const struct UacFunction *function, const struct UacStreamIf *stream,
                            struct UacStreamOffer *offer)
{
    for(ULONG a = stream->usi_FirstAlt; a < (ULONG) stream->usi_FirstAlt + stream->usi_AltCount; a++)
    {
        const struct UacAlt *alt = &function->uf_Alts[a];
        UBYTE channels = uacSummaryAltChannels(function, alt);
        UBYTE bits = alt->ua_Format.ufo_Bits;

        if(alt->ua_Unusable != UACU_USABLE)
        {
            continue;
        }
        offer->uso_Bits |= (bits && (bits <= UAC_MOST_BITS)) ? 1UL << (bits - 1) : 0;
        offer->uso_Fewest = (offer->uso_Widest && (offer->uso_Fewest < channels)) ? offer->uso_Fewest : channels;
        if(!offer->uso_Widest || (channels > offer->uso_Most))
        {
            offer->uso_Widest = alt;
            offer->uso_Cluster = uacFindCluster(function, alt->ua_Format.ufo_Cluster);
            offer->uso_Most = channels;
        }
    }
}

/**
 * uacSummaryChannels() - Write a stream's channels line.
 * @strbuf: the string buffer.
 * @function: the model.
 * @offer: what the stream offers.
 *
 *   4 channels: Out 1, Out 2, Out 3, Out 4
 *   2 to 8 channels: Front left, Front right, Front centre, ...
 *
 * How many channels its usable alternates carry, the fewest to the most;
 * then the widest's channels by name (uacNameClusterChannel()), at most
 * UAC_SUMMARY_CHANNELS of them.
 */
static void uacSummaryChannels(struct ClsStrBuf *strbuf, const struct UacFunction *function,
                               const struct UacStreamOffer *offer)
{
    uacSummaryItem(strbuf, "");
    if(offer->uso_Fewest != offer->uso_Most)
    {
        clsStrBufDecimal(strbuf, offer->uso_Fewest);
        clsStrBufText(strbuf, " to ");
    }
    clsStrBufDecimal(strbuf, offer->uso_Most);
    clsStrBufText(strbuf, (offer->uso_Most == 1) ? " channel: " : " channels: ");
    for(ULONG channel = 1; (channel <= offer->uso_Most) && (channel <= UAC_SUMMARY_CHANNELS); channel++)
    {
        clsStrBufText(strbuf, (channel > 1) ? ", " : "");
        uacNameClusterChannel(function, offer->uso_Cluster, channel, strbuf);
    }
    clsStrBufText(strbuf, (offer->uso_Most > UAC_SUMMARY_CHANNELS) ? ", ...\n" : "\n");
}

/**
 * uacSummaryBits() - Write the resolutions of a mask, lowest first: "16 or
 * 24 bits", "16, 20 or 24 bits".
 * @strbuf: the string buffer.
 * @mask: bit n - 1 set for n bits; not 0.
 */
static void uacSummaryBits(struct ClsStrBuf *strbuf, ULONG mask)
{
    ULONG left = mask;

    for(ULONG bit = 0; left; bit++)
    {
        ULONG one = 1UL << bit;

        if(!(left & one))
        {
            continue;
        }
        left &= ~one;
        clsStrBufText(strbuf, !(mask & (one - 1)) ? "" : left ? ", " : " or ");
        clsStrBufDecimal(strbuf, (LONG) bit + 1);
    }
    clsStrBufText(strbuf, " bits");
}

/**
 * uacSummarySync() - Write a stream's synchronization line: the widest
 * alternate's data endpoint's type in words; for asynchronous playback,
 * whether the device gives a feedback endpoint (without one the class paces
 * by a recording stream's packets, or by the nominal rate).
 * @strbuf: the string buffer.
 * @stream: the stream.
 * @alt: its widest usable alternate.
 */
static void uacSummarySync(struct ClsStrBuf *strbuf, const struct UacStreamIf *stream, const struct UacAlt *alt)
{
    uacSummaryItem(strbuf, SyncWords[alt->ua_Data.uep_Sync]);
    if((stream->usi_Direction == UACDIR_OUT) && (alt->ua_Data.uep_Sync == UACSY_ASYNC))
    {
        clsStrBufText(strbuf, alt->ua_Feedback.uep_Address ? ", with a feedback endpoint" : ", no feedback endpoint");
    }
    clsStrBufChar(strbuf, '\n');
}

/**
 * uacSummaryReach() - Write the terminals a stream plays to or records from
 * (uacNameReached()): "Plays to: Speakers", "Records from: Microphone";
 * nothing when the walk from its terminal reaches none.
 * @strbuf: the string buffer.
 * @function: the model.
 * @stream: the stream.
 */
static void uacSummaryReach(struct ClsStrBuf *strbuf, const struct UacFunction *function,
                            const struct UacStreamIf *stream)
{
    BOOL playback = stream->usi_Direction == UACDIR_OUT;
    char names[UAC_SUMMARY_REACH];
    struct ClsStrBuf reach;

    clsStrBufBegin(&reach, names, sizeof(names));
    if(uacNameReached(function, stream->usi_Terminal, playback ? UACG_DOWNSTREAM : UACG_UPSTREAM, &reach))
    {
        uacSummaryItem(strbuf, playback ? "Plays to: " : "Records from: ");
        clsStrBufText(strbuf, names);
        clsStrBufChar(strbuf, '\n');
    }
}

/**
 * uacSummaryStream() - Write a stream's section.
 * @strbuf: the string buffer.
 * @function: the model.
 * @clocks: the clock table, or NULL before it is built.
 * @stream: the stream.
 * @number: its number among the streams of its direction; 0 when it is the
 *          only one.
 *
 *   Playback
 *     4 channels: Out 1, Out 2, Out 3, Out 4
 *     16 or 24 bits, 44.1 to 192 kHz
 *     Asynchronous, with a feedback endpoint
 *     Plays to: Speakers
 *
 * The channels (uacSummaryChannels()); the resolutions its usable
 * alternates carry and the rates its clock runs at; its synchronization
 * (uacSummarySync()); the terminals it reaches (uacSummaryReach()). A
 * stream none of whose alternates is usable says why the first isn't, as
 * the dump does: "Can't be used: not PCM".
 */
static void uacSummaryStream(struct ClsStrBuf *strbuf, const struct UacFunction *function,
                             const struct UacClockTable *clocks, const struct UacStreamIf *stream, ULONG number)
{
    struct UacStreamOffer offer = { .uso_Widest = NULL };
    enum UacUnusable why = stream->usi_AltCount ? function->uf_Alts[stream->usi_FirstAlt].ua_Unusable
                                                : UACU_NO_ENDPOINT;

    uacSummarySection(strbuf, DirectionWords[stream->usi_Direction], number);
    uacSummaryOffer(function, stream, &offer);
    if(!offer.uso_Widest)
    {
        uacSummaryItem(strbuf, "Can't be used: ");
        clsStrBufText(strbuf, UacUnusableNames[why]);
        clsStrBufChar(strbuf, '\n');
        return;
    }
    uacSummaryChannels(strbuf, function, &offer);
    uacSummaryItem(strbuf, "");
    if(offer.uso_Bits)
    {
        uacSummaryBits(strbuf, offer.uso_Bits);
        clsStrBufText(strbuf, ", ");
    }
    uacSummaryRates(strbuf, uacSummaryDomain(clocks, function, stream));
    clsStrBufChar(strbuf, '\n');
    uacSummarySync(strbuf, stream, offer.uso_Widest);
    uacSummaryReach(strbuf, function, stream);
}

/**
 * uacSummaryStreams() - Write each stream's section, in the configuration's
 * order, numbered within its direction when there are several.
 * @strbuf: the string buffer.
 * @function: the model.
 * @clocks: the clock table, or NULL before it is built.
 */
static void uacSummaryStreams(struct ClsStrBuf *strbuf, const struct UacFunction *function,
                              const struct UacClockTable *clocks)
{
    ULONG count[UAC_STREAM_DIRECTIONS] = { 0 };
    ULONG seen[UAC_STREAM_DIRECTIONS] = { 0 };

    for(ULONG s = 0; s < function->uf_StreamCount; s++)
    {
        count[function->uf_Streams[s].usi_Direction]++;
    }
    for(ULONG s = 0; s < function->uf_StreamCount; s++)
    {
        const struct UacStreamIf *stream = &function->uf_Streams[s];
        ULONG number = ++seen[stream->usi_Direction];

        uacSummaryStream(strbuf, function, clocks, stream, (count[stream->usi_Direction] > 1) ? number : 0);
    }
}

/**
 * uacSummaryClocks() - Write the clocks section: each clock source a
 * streaming terminal runs on.
 * @strbuf: the string buffer.
 * @function: the model.
 * @clocks: the clock table, or NULL before it is built: no section.
 *
 *   Clock
 *     UMC204HD 192k Internal Clock, now 192 kHz
 *
 * The source by name (uacNameEntity()); the rate the device last said it
 * runs at, or "rate not read"; "fixed" when the class can't set its rate.
 */
static void uacSummaryClocks(struct ClsStrBuf *strbuf, const struct UacFunction *function,
                             const struct UacClockTable *clocks)
{
    if(!clocks || !clocks->uck_DomainCount || !clocks->uck_Domains[0].udm_Source)
    {
        return;
    }
    uacSummarySection(strbuf, (clocks->uck_DomainCount > 1) ? "Clocks" : "Clock", 0);
    for(ULONG i = 0; i < clocks->uck_DomainCount; i++)
    {
        const struct UacDomain *domain = &clocks->uck_Domains[i];

        uacSummaryItem(strbuf, "");
        uacNameEntity(function, domain->udm_Source, strbuf);
        clsStrBufText(strbuf, domain->udm_Current ? ", now " : ", rate not read");
        if(domain->udm_Current)
        {
            uacSummaryKhz(strbuf, domain->udm_Current);
            clsStrBufText(strbuf, " kHz");
        }
        clsStrBufText(strbuf, domain->udm_Programmable ? "\n" : ", fixed\n");
    }
}

/**
 * uacSummaryPorts() - Write a pair's output or input choices on one line,
 * by the names AHI gets (uacPortName()): "Outputs: Out 1-2, Out 3-4, All".
 * Nothing for a pair without any.
 * @strbuf: the string buffer.
 * @function: the model.
 * @map: the port map.
 * @label: "Outputs: " or "Inputs: ".
 * @first: the first choice in upm_Ports.
 * @count: how many.
 */
static void uacSummaryPorts(struct ClsStrBuf *strbuf, const struct UacFunction *function, const struct UacPortMap *map,
                            const char *label, ULONG first, ULONG count)
{
    char name[UAC_NAME_LENGTH];

    if(!count)
    {
        return;
    }
    uacSummaryItem(strbuf, label);
    for(ULONG i = 0; i < count; i++)
    {
        uacPortName(function, &map->upm_Ports[first + i], name, sizeof(name));
        clsStrBufText(strbuf, i ? ", " : "");
        clsStrBufText(strbuf, name);
    }
    clsStrBufChar(strbuf, '\n');
}

/**
 * uacSummaryPair() - Write a pair's AHI modes section.
 * @strbuf: the string buffer.
 * @function: the model.
 * @map: the port map.
 * @pair: the pair.
 * @number: its number, for a function with several pairs; else 0.
 *
 *   AHI modes
 *     0x0adc0000  UMC204HD 192k: 16 bit stereo
 *     0x0adc0001  UMC204HD 192k: HiFi stereo
 *     Outputs: Out 1-2, Out 3-4, All
 *     Inputs: In 1-2, In 1, In 2
 *
 * Each mode's AudioID and the name AHI lists it by (uacModeName()), then
 * the output and input choices of its stereo modes (uacSummaryPorts()).
 * "None": no rate of the pair's clock fits its streams, so AHI never sees
 * it.
 */
static void uacSummaryPair(struct ClsStrBuf *strbuf, const struct UacFunction *function, const struct UacPortMap *map,
                           const struct UacPair *pair, ULONG number)
{
    char name[UAC_MODE_NAME];

    uacSummarySection(strbuf, number ? "AHI modes of pair" : "AHI modes", number);
    if(!pair->upr_ModeCount)
    {
        uacSummaryItem(strbuf, "None\n");
    }
    for(ULONG m = pair->upr_FirstMode; m < (ULONG) pair->upr_FirstMode + pair->upr_ModeCount; m++)
    {
        const struct UacMode *mode = &map->upm_Modes[m];

        uacModeName(function, map, mode, name, sizeof(name));
        uacSummaryItem(strbuf, "0x");
        clsStrBufHex(strbuf, mode->umd_AudioID, 8);
        clsStrBufText(strbuf, "  ");
        clsStrBufText(strbuf, name);
        clsStrBufChar(strbuf, '\n');
    }
    uacSummaryPorts(strbuf, function, map, "Outputs: ", pair->upr_FirstOutput, pair->upr_OutputCount);
    uacSummaryPorts(strbuf, function, map, "Inputs: ", pair->upr_FirstInput, pair->upr_InputCount);
}

/**
 * uacSummaryModes() - Write the AHI modes: a section per pair
 * (uacSummaryPair()), numbered when there are several; "None" for a
 * function without any.
 * @strbuf: the string buffer.
 * @function: the model.
 * @map: the port map, or NULL before it is built.
 */
static void uacSummaryModes(struct ClsStrBuf *strbuf, const struct UacFunction *function, const struct UacPortMap *map)
{
    ULONG pairs = map ? map->upm_PairCount : 0;

    if(!pairs)
    {
        uacSummarySection(strbuf, "AHI modes", 0);
        uacSummaryItem(strbuf, "None\n");
    }
    for(ULONG i = 0; i < pairs; i++)
    {
        uacSummaryPair(strbuf, function, map, &map->upm_Pairs[i], (pairs > 1) ? i + 1 : 0);
    }
}

/**
 * uacSummaryHasFixes() - Tell whether a quirk set holds anything: a bit, one
 * forced off, a pause, a partner, an interface left out, a table row.
 * @quirks: the quirk set.
 *
 * Return: TRUE if it does.
 */
static BOOL uacSummaryHasFixes(const struct UacQuirks *quirks)
{
    return quirks->uq_Bits || quirks->uq_ForcedOff || quirks->uq_RequestPause || quirks->uq_InterfacePause ||
           quirks->uq_PartnerEndpoint || quirks->uq_SkipInterfaces || quirks->uq_RateLimitCount ||
           quirks->uq_ControlFixCount || quirks->uq_StatusRemapCount;
}

/**
 * uacSummaryNumber() - Write "<label><value><unit>" as an item; nothing for
 * 0.
 * @strbuf: the string buffer.
 * @label: the label.
 * @value: the value.
 * @unit: what follows it, with its leading space; "" for none.
 */
static void uacSummaryNumber(struct ClsStrBuf *strbuf, const char *label, ULONG value, const char *unit)
{
    if(!value)
    {
        return;
    }
    uacSummaryItem(strbuf, label);
    clsStrBufDecimal(strbuf, (LONG) value);
    clsStrBufText(strbuf, unit);
    clsStrBufChar(strbuf, '\n');
}

/**
 * uacSummarySkipped() - Write the interfaces a quirk set leaves out:
 * "Interfaces left out: 3, 4"; nothing for none.
 * @strbuf: the string buffer.
 * @skipped: bit n for interface n.
 */
static void uacSummarySkipped(struct ClsStrBuf *strbuf, ULONG skipped)
{
    BOOL first = TRUE;

    for(ULONG interface = 0; interface < UAC_MASK_BITS; interface++)
    {
        if(skipped & (1UL << interface))
        {
            clsStrBufText(strbuf, first ? "  Interfaces left out: " : ", ");
            clsStrBufDecimal(strbuf, (LONG) interface);
            first = FALSE;
        }
    }
    clsStrBufText(strbuf, first ? "" : "\n");
}

/**
 * uacSummaryFixes() - Write the fixes section: what the quirk set holds;
 * nothing when it holds nothing.
 * @strbuf: the string buffer.
 * @quirks: the quirk set.
 *
 *   Fixes
 *     Playback first: built in
 *     No suspend: on
 *     Partner search: off
 *     Pause after each request: 5 ms
 *     Implicit feedback from endpoint 0x86 on interface 2
 *
 * Each fix by name, and where it came from, in the Fixes page's words: the
 * table ("built in"), or the user's settings ("on", "off"). Then the
 * pauses, the table's implicit partner and the interfaces it leaves out,
 * and how many rate limits, control fixes and status remaps it has for the
 * device.
 */
static void uacSummaryFixes(struct ClsStrBuf *strbuf, const struct UacQuirks *quirks)
{
    if(!uacSummaryHasFixes(quirks))
    {
        return;
    }
    uacSummarySection(strbuf, "Fixes", 0);
    for(ULONG bit = 0; bit < UACQ_BITS; bit++)
    {
        ULONG mask = 1UL << bit;

        if((quirks->uq_Bits | quirks->uq_ForcedOff) & mask)
        {
            ULONG start;

            uacSummaryItem(strbuf, "");
            start = strbuf->csb_Needed;
            clsStrBufText(strbuf, uacQuirkName(bit));
            clsStrBufCapital(strbuf, start);
            clsStrBufText(strbuf, (quirks->uq_ForcedOff & mask) ? ": off\n" :
                                  (quirks->uq_ForcedOn & mask) ? ": on\n" : ": built in\n");
        }
    }
    uacSummaryNumber(strbuf, "Pause after each request: ", quirks->uq_RequestPause, " ms");
    uacSummaryNumber(strbuf, "Pause after each interface change: ", quirks->uq_InterfacePause, " ms");
    if(quirks->uq_PartnerEndpoint)
    {
        uacSummaryItem(strbuf, "Implicit feedback from endpoint 0x");
        clsStrBufHex(strbuf, quirks->uq_PartnerEndpoint, 2);
        clsStrBufText(strbuf, " on interface ");
        clsStrBufDecimal(strbuf, quirks->uq_PartnerInterface);
        clsStrBufChar(strbuf, '\n');
    }
    uacSummarySkipped(strbuf, quirks->uq_SkipInterfaces);
    uacSummaryNumber(strbuf, "Rate limits: ", quirks->uq_RateLimitCount, "");
    uacSummaryNumber(strbuf, "Control fixes: ", quirks->uq_ControlFixCount, "");
    uacSummaryNumber(strbuf, "Status remaps: ", quirks->uq_StatusRemapCount, "");
}

/**
 * uacSummaryCount() - Write "<count><what>" as an item, in the singular for
 * one; nothing for none.
 * @strbuf: the string buffer.
 * @count: the count.
 * @one: what follows a count of one, with its leading space.
 * @many: what follows any other.
 */
static void uacSummaryCount(struct ClsStrBuf *strbuf, ULONG count, const char *one, const char *many)
{
    if(!count)
    {
        return;
    }
    uacSummaryItem(strbuf, "");
    clsStrBufDecimal(strbuf, (LONG) count);
    clsStrBufText(strbuf, (count == 1) ? one : many);
}

/**
 * uacSummaryProblems() - Write the problems section; nothing when there are
 * none.
 * @strbuf: the string buffer.
 * @function: the model.
 * @failedValues: the user's stored control values the device refused.
 *
 *   Problems
 *     2 descriptors were left out (the report says why)
 *     1 stored setting was refused by the device
 *
 * The descriptors the parser dropped (the dump's dropped section), and the
 * stored values whose write failed at bind (its states section).
 */
static void uacSummaryProblems(struct ClsStrBuf *strbuf, const struct UacFunction *function, ULONG failedValues)
{
    if(!function->uf_DropCount && !failedValues)
    {
        return;
    }
    uacSummarySection(strbuf, "Problems", 0);
    uacSummaryCount(strbuf, function->uf_DropCount, " descriptor was left out (the report says why)\n",
                    " descriptors were left out (the report says why)\n");
    uacSummaryCount(strbuf, failedValues, " stored setting was refused by the device\n",
                    " stored settings were refused by the device\n");
}

/**
 * uacDiagSummary() - Write the device summary (design §15.4): the device,
 * its streams, clocks, AHI modes, fixes and problems.
 * @strbuf: the string buffer.
 * @function: the model.
 * @clocks: the clock table, or NULL before it is built.
 * @map: the port map, or NULL before it is built.
 * @failedValues: the user's stored control values the device refused at
 *                bind.
 */
void uacDiagSummary(struct ClsStrBuf *strbuf, const struct UacFunction *function, const struct UacClockTable *clocks,
                    const struct UacPortMap *map, ULONG failedValues)
{
    uacSummaryHeader(strbuf, function);
    uacSummaryStreams(strbuf, function, clocks);
    uacSummaryClocks(strbuf, function, clocks);
    uacSummaryModes(strbuf, function, map);
    uacSummaryFixes(strbuf, &function->uf_Quirks);
    uacSummaryProblems(strbuf, function, failedValues);
}
