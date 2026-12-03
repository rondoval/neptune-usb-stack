/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: converters
 *----------------------------------------------------------------------------
 * Pure; the terms are uac_convert.h's. Every playback sample becomes a
 * 32-bit value with its bits at the top (left-justified): a 16-bit sample in
 * the upper half, a 32-bit one as AHI gives it. Writing it into a subslot
 * keeps its top bytes (FMT 2.0 §2.3.1.7.1): into 3 bytes, bits 31 to 8. A
 * plain route's slot is taken whole; a 5.1 device's surround channels
 * average two 32-bit slots, (first >> 1) + (second >> 1), which clears bit
 * 0, below any device's resolution.
 */

#include "common/cls_bits.h"
#include "engine/uac_convert.h"

#define UAC_SAMPLE_BYTES  ((ULONG) sizeof(LONG))    /* the left-justified sample every playback sample becomes */
#define UAC_WORD_SHIFT    16      /* a 32-bit sample's upper half starts at this bit */
#define UAC_WORD_MASK     ((1UL << UAC_WORD_SHIFT) - 1)     /* its lower half */
#define UAC_BIG_ENDIAN    (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)  /* the 68k: a subslot takes one swapped store */

_Static_assert(UAC_MAX_SUBSLOT <= UAC_SAMPLE_BYTES, "every subslot packs from the left-justified sample");

/* A device channel's run through one pass (one run of AHI's mixer, engine.h). uacPlay() loops over the
   device's channels; for each, one of the loops below writes that channel's sample of every frame of the
   pass, stepping a whole frame on both sides, so each loop is straight and the route is read once per
   channel, not per sample (design §9.8). Only upr_Out changes from channel to channel. */
struct UacPlayRun
{
    UBYTE *upr_Out;                     /* this channel's sample in the pass's first device frame */
    ULONG upr_FrameBytes;               /* device frame size: the step to the channel's next sample */
    ULONG upr_Frames;                   /* frames in the pass: the samples each channel's loop writes */
    ULONG upr_InChannels;               /* AHI slots per frame: the step to the slot's next sample */
    ULONG upr_Gain;                     /* software volume, 16.16; gain routines only */
};

static const LONG UacSilentSlot = 0;    /* what a 32-bit route's missing slot reads, at stride 0 */

/**
 * uacGain() - Scale a sample by a 16.16 gain of at most 1.0, with two 32-bit
 * multiplications instead of a 64-bit one (a 68060 traps those).
 * @sample: the sample.
 * @gain: the gain.
 *
 * Return: the sample scaled.
 */
static inline LONG uacGain(LONG sample, ULONG gain)
{
    LONG high = sample >> UAC_WORD_SHIFT;
    ULONG low = (ULONG) sample & UAC_WORD_MASK;

    return high * (LONG) gain + (LONG) ((low * gain) >> UAC_WORD_SHIFT);
}

/**
 * uacPack() - Write a sample into its subslot: its top bytes, little-endian,
 * as the device reads it whatever its resolution. 0x12345678 into 3 bytes is
 * 56 34 12, into 2 bytes 34 12.
 * @out: where they go.
 * @sample: the sample, left-justified.
 * @subslot: how many bytes: 1 to 4.
 * @wide: FALSE if only the sample's top 16 bits can be set (a 16-bit AHI
 *        sample the gain didn't scale), so a 3-byte subslot's first byte is 0.
 *
 * On a big-endian CPU (the 68k) a 2- or 4-byte subslot is one store of the
 * bytes swapped, a word or a longword at an aligned place: a frame of such
 * samples is a whole number of them, and the ring is aligned. A 3-byte one
 * of a wide sample is a swapped word and a byte; that word lands at an odd
 * address half the time, which the 68020 and later take, as the class's
 * -mno-strict-align says. The rest, and every size on the little-endian
 * host, go byte by byte. The routines fix @subslot and @wide, so the choice
 * is made when compiling.
 */
static inline void uacPack(UBYTE *out, LONG sample, ULONG subslot, BOOL wide)
{
    if(UAC_BIG_ENDIAN && (subslot == sizeof(ULONG)))
    {
        *(ULONG *) out = __builtin_bswap32((ULONG) sample);
        return;
    }
    if(UAC_BIG_ENDIAN && (subslot == sizeof(UWORD)))
    {
        *(UWORD *) out = __builtin_bswap16((UWORD) ((ULONG) sample >> UAC_WORD_SHIFT));
        return;
    }
    if(UAC_BIG_ENDIAN && wide && (subslot == sizeof(UWORD) + 1))
    {
        *(UWORD *) out = __builtin_bswap16((UWORD) ((ULONG) sample >> CLS_BYTE_BITS));
        out[sizeof(UWORD)] = (UBYTE) ((ULONG) sample >> (UAC_WORD_SHIFT + CLS_BYTE_BITS));
        return;
    }
    ULONG bytes = (ULONG) sample >> (CLS_BYTE_BITS * (UAC_SAMPLE_BYTES - subslot));    /* the top ones, lowest first */

    for(ULONG i = 0; i < subslot; i++)
    {
        out[i] = (UBYTE) bytes;
        bytes >>= CLS_BYTE_BITS;
    }
}

/**
 * uacChannelSilent() - Write a device channel's samples of a pass as silence.
 * @run: the channel's run.
 * @subslot: the device's sample size: 1 to 4 bytes.
 */
static inline void uacChannelSilent(const struct UacPlayRun *run, ULONG subslot)
{
    UBYTE *out = run->upr_Out;

    for(ULONG frame = 0; frame < run->upr_Frames; frame++)
    {
        uacPack(out, 0, subslot, TRUE);
        out += run->upr_FrameBytes;
    }
}

/**
 * uacChannelSlot() - Convert one device channel's samples of a pass from one AHI
 * slot, taken whole: a plain route.
 * @run: the channel's run.
 * @slot: the slot's first sample.
 * @bits: AHI's sample size: UAC_AHI_BITS_16 or UAC_AHI_BITS_32.
 * @subslot: the device's sample size: 1 to 4 bytes.
 * @gain: TRUE to apply the software gain.
 */
static inline void uacChannelSlot(const struct UacPlayRun *run, const void *slot, ULONG bits, ULONG subslot, BOOL gain)
{
    const WORD *narrow = slot;
    const LONG *wide = slot;
    UBYTE *out = run->upr_Out;

    for(ULONG frame = 0; frame < run->upr_Frames; frame++)
    {
        LONG sample = (bits == UAC_AHI_BITS_16) ? (LONG) ((ULONG) (UWORD) *narrow << UAC_WORD_SHIFT) : *wide;

        uacPack(out, gain ? uacGain(sample, run->upr_Gain) : sample, subslot, gain || (bits != UAC_AHI_BITS_16));
        narrow += run->upr_InChannels;
        wide += run->upr_InChannels;
        out += run->upr_FrameBytes;
    }
}

/**
 * uacChannelFold() - Convert one device channel's samples of a pass from its
 * route's two 32-bit AHI slots averaged, (first >> 1) + (second >> 1): a 5.1
 * device's surround channel. A slot that is UAC_ROUTE_SILENT reads as zeros.
 * @run: the channel's run.
 * @in: the AHI frames.
 * @route: the channel's route.
 * @subslot: the device's sample size: 1 to 4 bytes.
 * @gain: TRUE to apply the software gain.
 */
static inline void uacChannelFold(const struct UacPlayRun *run, const LONG *in, const struct UacRoute *route,
                                  ULONG subslot, BOOL gain)
{
    BOOL hasFirst = route->uro_First != UAC_ROUTE_SILENT;
    BOOL hasSecond = route->uro_Second != UAC_ROUTE_SILENT;
    const LONG *first = hasFirst ? in + route->uro_First : &UacSilentSlot;
    const LONG *second = hasSecond ? in + route->uro_Second : &UacSilentSlot;
    ULONG firstStride = hasFirst ? run->upr_InChannels : 0;
    ULONG secondStride = hasSecond ? run->upr_InChannels : 0;
    UBYTE *out = run->upr_Out;

    for(ULONG frame = 0; frame < run->upr_Frames; frame++)
    {
        LONG sample = (*first >> 1) + (*second >> 1);

        uacPack(out, gain ? uacGain(sample, run->upr_Gain) : sample, subslot, TRUE);
        first += firstStride;
        second += secondStride;
        out += run->upr_FrameBytes;
    }
}

/**
 * uacPlay() - Convert AHI frames into device frames, channel by channel: a
 * channel without a slot gets its own silent loop, a plain route a loop that
 * reads its one slot, and only a fold the averaging one, so no loop tests a
 * route per frame; the routines below are this with their sizes fixed, so
 * the compiler specialises each (and Emu68 runs each loop in one block).
 * @convert: the route table, gain and channel counts.
 * @in: AHI's mix buffer: @frames interleaved frames of ucv_InChannels slots
 *      (mono M; stereo L R; 7.1 FL FR RL RR SL SR C LFE), each slot a native
 *      signed WORD (@bits 16) or LONG (@bits 32).
 * @out: the playback ring: @frames interleaved frames of ucv_OutChannels
 *       samples, in the order of the device's cluster, each sample @subslot
 *       bytes little-endian, the sample's top bytes.
 * @frames: how many frames, the same on both sides.
 * @bits: AHI's sample size: UAC_AHI_BITS_16 or UAC_AHI_BITS_32.
 * @subslot: the device's: 1 to 4 bytes.
 * @gain: TRUE to apply the software gain.
 *
 * AHI stereo 16-bit, L = 0x1234 and R = 0xABCD, into a stereo device's
 * frames: in, 12 34 AB CD (two WORDs, big-endian on the 68k); out with
 * 2-byte subslots 34 12 CD AB, with 3-byte ones 00 34 12 00 CD AB.
 */
static inline void uacPlay(const struct UacConvert *convert, const void *in, UBYTE *out, ULONG frames, ULONG bits,
                           ULONG subslot, BOOL gain)
{
    struct UacPlayRun run =
    {
        .upr_Out = out,
        .upr_FrameBytes = convert->ucv_OutChannels * subslot,
        .upr_Frames = frames,
        .upr_InChannels = convert->ucv_InChannels,
        .upr_Gain = convert->ucv_Gain,
    };
    BOOL narrow = bits == UAC_AHI_BITS_16;

    for(ULONG channel = 0; channel < convert->ucv_OutChannels; channel++)
    {
        const struct UacRoute *route = &convert->ucv_Route[channel];
        BOOL silent = (route->uro_First == UAC_ROUTE_SILENT) && (narrow || (route->uro_Second == UAC_ROUTE_SILENT));
        BOOL plain = narrow || (route->uro_First == route->uro_Second);

        run.upr_Out = out + channel * subslot;
        if(silent)
        {
            uacChannelSilent(&run, subslot);
        }
        else if(plain)
        {
            uacChannelSlot(&run, (const UBYTE *) in + route->uro_First * (bits / CLS_BYTE_BITS), bits, subslot, gain);
        }
        else
        {
            uacChannelFold(&run, in, route, subslot, gain);
        }
    }
}

/* The 16 playback routines: uacPlay() with AHI's sample size, the device's
   subslot and the gain fixed. Each takes (convert, in, out, frames). */
#define UAC_PLAY_ROUTINE(name, bits, subslot, gain) \
    static void name(const struct UacConvert *convert, const void *in, UBYTE *out, ULONG frames) \
    { \
        uacPlay(convert, in, out, frames, bits, subslot, gain); \
    }

UAC_PLAY_ROUTINE(uacPlay16To1, UAC_AHI_BITS_16, 1, FALSE)
UAC_PLAY_ROUTINE(uacPlay16To2, UAC_AHI_BITS_16, 2, FALSE)
UAC_PLAY_ROUTINE(uacPlay16To3, UAC_AHI_BITS_16, 3, FALSE)
UAC_PLAY_ROUTINE(uacPlay16To4, UAC_AHI_BITS_16, 4, FALSE)
UAC_PLAY_ROUTINE(uacPlay32To1, UAC_AHI_BITS_32, 1, FALSE)
UAC_PLAY_ROUTINE(uacPlay32To2, UAC_AHI_BITS_32, 2, FALSE)
UAC_PLAY_ROUTINE(uacPlay32To3, UAC_AHI_BITS_32, 3, FALSE)
UAC_PLAY_ROUTINE(uacPlay32To4, UAC_AHI_BITS_32, 4, FALSE)
UAC_PLAY_ROUTINE(uacPlay16To1Gain, UAC_AHI_BITS_16, 1, TRUE)
UAC_PLAY_ROUTINE(uacPlay16To2Gain, UAC_AHI_BITS_16, 2, TRUE)
UAC_PLAY_ROUTINE(uacPlay16To3Gain, UAC_AHI_BITS_16, 3, TRUE)
UAC_PLAY_ROUTINE(uacPlay16To4Gain, UAC_AHI_BITS_16, 4, TRUE)
UAC_PLAY_ROUTINE(uacPlay32To1Gain, UAC_AHI_BITS_32, 1, TRUE)
UAC_PLAY_ROUTINE(uacPlay32To2Gain, UAC_AHI_BITS_32, 2, TRUE)
UAC_PLAY_ROUTINE(uacPlay32To3Gain, UAC_AHI_BITS_32, 3, TRUE)
UAC_PLAY_ROUTINE(uacPlay32To4Gain, UAC_AHI_BITS_32, 4, TRUE)

/* [gain][32-bit][subslot - 1] */
static const UacPlayConvert PlayConverters[2][2][UAC_MAX_SUBSLOT] =
{
    {
        { uacPlay16To1, uacPlay16To2, uacPlay16To3, uacPlay16To4 },
        { uacPlay32To1, uacPlay32To2, uacPlay32To3, uacPlay32To4 },
    },
    {
        { uacPlay16To1Gain, uacPlay16To2Gain, uacPlay16To3Gain, uacPlay16To4Gain },
        { uacPlay32To1Gain, uacPlay32To2Gain, uacPlay32To3Gain, uacPlay32To4Gain },
    },
};

/**
 * uacPlayConverter() - Choose the playback routine for a stream (at open).
 * @sampleBits: AHI's sample size: UAC_AHI_BITS_16 or UAC_AHI_BITS_32.
 * @subslot: the device's subslot: 1 to UAC_MAX_SUBSLOT bytes.
 * @gain: TRUE for software volume (no hardware volume bound, design §11.5).
 *
 * Return: the routine, or NULL for sizes it doesn't handle.
 */
UacPlayConvert uacPlayConverter(ULONG sampleBits, ULONG subslot, BOOL gain)
{
    if(((sampleBits != UAC_AHI_BITS_16) && (sampleBits != UAC_AHI_BITS_32)) || !subslot || (subslot > UAC_MAX_SUBSLOT))
    {
        return NULL;
    }
    return PlayConverters[gain ? 1 : 0][sampleBits == UAC_AHI_BITS_32][subslot - 1];
}

/**
 * uacTop16() - Read a device sample's top 16 bits.
 * @sample: its first byte.
 * @subslot: its size: 1 to 4 bytes.
 *
 * Return: the top 16 bits, as a signed sample; a 1-byte sample in the top
 * byte.
 */
static inline WORD uacTop16(const UBYTE *sample, ULONG subslot)
{
    if(subslot == 1)
    {
        return (WORD) (UWORD) (sample[0] << CLS_BYTE_BITS);
    }
    return (WORD) (UWORD) (sample[subslot - 2] | (sample[subslot - 1] << CLS_BYTE_BITS));
}

/**
 * uacCapture() - Convert device frames into AHI's 16-bit stereo; the
 * routines below are this with the subslot fixed.
 * @in: the device frames.
 * @out: AHI's frames.
 * @frames: how many.
 * @frameBytes: the device frame size.
 * @left: the byte offset of the left channel in a device frame.
 * @right: the byte offset of the right channel; @left again for mono.
 * @subslot: the device's subslot.
 */
static inline void uacCapture(const UBYTE *in, WORD *out, ULONG frames, ULONG frameBytes, ULONG left, ULONG right,
                              ULONG subslot)
{
    for(ULONG frame = 0; frame < frames; frame++)
    {
        out[0] = uacTop16(in + left, subslot);
        out[1] = uacTop16(in + right, subslot);
        out += UAC_STEREO_SLOTS;
        in += frameBytes;
    }
}

/* The 4 capture routines: uacCapture() with the subslot fixed */
#define UAC_CAPTURE_ROUTINE(name, subslot) \
    static void name(const UBYTE *in, WORD *out, ULONG frames, ULONG frameBytes, ULONG left, ULONG right) \
    { \
        uacCapture(in, out, frames, frameBytes, left, right, subslot); \
    }

UAC_CAPTURE_ROUTINE(uacCapture1, 1)
UAC_CAPTURE_ROUTINE(uacCapture2, 2)
UAC_CAPTURE_ROUTINE(uacCapture3, 3)
UAC_CAPTURE_ROUTINE(uacCapture4, 4)

static const UacCaptureConvert CaptureConverters[UAC_MAX_SUBSLOT] =
{
    uacCapture1, uacCapture2, uacCapture3, uacCapture4
};

/**
 * uacCaptureConverter() - Choose the capture routine for a stream (at open).
 * @subslot: the device's subslot: 1 to UAC_MAX_SUBSLOT bytes.
 *
 * Return: the routine, or NULL for another size.
 */
UacCaptureConvert uacCaptureConverter(ULONG subslot)
{
    return (subslot && (subslot <= UAC_MAX_SUBSLOT)) ? CaptureConverters[subslot - 1] : NULL;
}

/**
 * uacRouteFill() - Give every device channel the same slot, plainly.
 * @route: the route table.
 * @channels: the device channels.
 * @slot: the AHI slot, or UAC_ROUTE_SILENT.
 */
static void uacRouteFill(struct UacRoute *route, ULONG channels, UBYTE slot)
{
    for(ULONG channel = 0; channel < channels; channel++)
    {
        route[channel].uro_First = slot;
        route[channel].uro_Second = slot;
    }
}

/**
 * uacRouteMono() - Route AHI's one slot to every device channel.
 * @route: the route table, one entry per device channel.
 * @channels: the device channels.
 */
void uacRouteMono(struct UacRoute *route, ULONG channels)
{
    uacRouteFill(route, channels, 0);
}

/**
 * uacRoutePair() - Route AHI's stereo to one channel pair; the others stay
 * silent.
 * @route: the route table, one entry per device channel.
 * @channels: the device channels.
 * @first: the pair's first channel, from 0.
 */
void uacRoutePair(struct UacRoute *route, ULONG channels, ULONG first)
{
    uacRouteFill(route, channels, UAC_ROUTE_SILENT);
    for(ULONG slot = 0; (slot < UAC_STEREO_SLOTS) && (first + slot < channels); slot++)
    {
        route[first + slot].uro_First = (UBYTE) slot;
        route[first + slot].uro_Second = (UBYTE) slot;
    }
}

/**
 * uacRouteAll() - Route AHI's stereo to every channel pair ("All").
 * @route: the route table, one entry per device channel.
 * @channels: the device channels; an odd last one gets the left slot.
 */
void uacRouteAll(struct UacRoute *route, ULONG channels)
{
    for(ULONG channel = 0; channel < channels; channel++)
    {
        route[channel].uro_First = (UBYTE) (channel % UAC_STEREO_SLOTS);
        route[channel].uro_Second = (UBYTE) (channel % UAC_STEREO_SLOTS);
    }
}

/**
 * uacRouteFold() - Route both of AHI's surround pairs, averaged, to the one
 * pair a 5.1 device has.
 * @route: the route table.
 * @cluster: the device's cluster.
 * @left: the pair's left position.
 * @right: its right position.
 */
static void uacRouteFold(struct UacRoute *route, const struct UacCluster *cluster, enum UacPosition left,
                         enum UacPosition right)
{
    static const struct UacRoute Left = { .uro_First = UAC71_BL, .uro_Second = UAC71_SL };
    static const struct UacRoute Right = { .uro_First = UAC71_BR, .uro_Second = UAC71_SR };
    LONG leftChannel = uacFindChannel(cluster, left);
    LONG rightChannel = uacFindChannel(cluster, right);

    if(leftChannel >= 0)
    {
        route[leftChannel] = Left;
    }
    if(rightChannel >= 0)
    {
        route[rightChannel] = Right;
    }
}

/**
 * uacRoute71() - Route AHI's 7.1 frame by the device's channel positions:
 * FL from slot 0, FR 1, BL 2, BR 3, SL 4, SR 5, FC 6, LFE 7 (design §9.8).
 * @route: the route table, one entry per device channel.
 * @cluster: the device's cluster.
 *
 * A device with only a back pair or only a side pair gets both of AHI's
 * pairs averaged into the one it has. Other channels stay silent.
 */
void uacRoute71(struct UacRoute *route, const struct UacCluster *cluster)
{
    static const enum UacPosition SlotPositions[UAC71_SLOTS] =
    {
        [UAC71_FL] = UACP_FL, [UAC71_FR] = UACP_FR, [UAC71_BL] = UACP_BL, [UAC71_BR] = UACP_BR,
        [UAC71_SL] = UACP_SL, [UAC71_SR] = UACP_SR, [UAC71_FC] = UACP_FC, [UAC71_LFE] = UACP_LFE,
    };
    BOOL back = uacFindChannel(cluster, UACP_BL) >= 0;
    BOOL side = uacFindChannel(cluster, UACP_SL) >= 0;

    uacRouteFill(route, cluster->ucl_Channels, UAC_ROUTE_SILENT);
    for(enum UacSlot71 slot = UAC71_FL; slot < UAC71_SLOTS; slot++)
    {
        LONG channel = uacFindChannel(cluster, SlotPositions[slot]);

        if(channel >= 0)
        {
            route[channel].uro_First = slot;
            route[channel].uro_Second = slot;
        }
    }
    if(back != side)
    {
        uacRouteFold(route, cluster, back ? UACP_BL : UACP_SL, back ? UACP_BR : UACP_SR);
    }
}
