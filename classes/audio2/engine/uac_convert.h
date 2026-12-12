#ifndef UAC_CONVERT_H
#define UAC_CONVERT_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: converters
 *----------------------------------------------------------------------------
 * Pure (design §9.8): the samples between AHI's buffers and the device's
 * packets, both ways. A frame is one sample of every channel (uac_pacer.h).
 *
 * The terms:
 *  - slot: one channel's place in an AHI frame. AHI mixes interleaved frames
 *    of native signed samples, 16 or 32 bits, in 1, 2 or 8 slots (mono,
 *    stereo, 7.1).
 *  - subslot: the bytes one sample takes in the device's packet, 1 to 4
 *    (bSubslotSize of its format descriptor, FMT 2.0 §2.3.1.7.1), written
 *    little-endian. A sample can have fewer bits than its subslot holds
 *    (bBitResolution): 24-bit audio often travels in 4 bytes. Its bits then
 *    sit at the top and the rest are zero, so writing a sample's top bytes
 *    is right whatever its resolution.
 *  - cluster: the device's channels in packet order, each with its speaker
 *    position (front left, LFE, ...), from its descriptors.
 *  - route: for each device channel, the AHI slot it plays, or none.
 *
 * Playback: a routine gives each device channel the slot its route names,
 * scales it by the software volume when the device has no volume control to
 * use instead, and writes its top bytes into the subslot. Capture: device
 * frames into AHI's 16-bit stereo, the only format AHI records, from the two
 * channels AHI's Input chose; each sample's top 16 bits.
 * Every pairing of sizes has its own routine, picked at open, so the
 * per-sample loop tests no sizes. Samples are read as native integers, so
 * the same code runs on the host; the device's bytes are written one by one
 * there, and in swapped stores on the 68k (uacPack()).
 */

#include "model/uac_model.h"

#define UAC_ROUTE_SILENT  0xff   /* a route's slot for a device channel that plays silence */
#define UAC_AHI_BITS_16   16     /* AHI's 16-bit samples */
#define UAC_AHI_BITS_32   32     /* its 32-bit samples: the HiFi modes and 7.1 */
#define UAC_MONO_SLOTS    1      /* AHI's mono frame */
#define UAC_STEREO_SLOTS  2      /* AHI's stereo frame: left, right */

/* AHI's 7.1 frame, slot by slot: front left and right, rear left and right,
   side left and right, centre, LFE (the subwoofer) (AHIST_L7_1, arch §6.3).
   AHI's rear pair is the one a cluster calls back left and right. */
enum UacSlot71 : UBYTE
{
    UAC71_FL,
    UAC71_FR,
    UAC71_BL,
    UAC71_BR,
    UAC71_SL,
    UAC71_SR,
    UAC71_FC,
    UAC71_LFE,
    UAC71_SLOTS
};

/* Which AHI slots one device channel plays. A route names two slots, and
   the channel plays their average, (first >> 1) + (second >> 1). A plain
   route names the same slot twice, so the channel plays that slot. The two
   differ only for a 5.1 device, which has a back pair or a side pair but not
   both: each of its surround channels plays AHI's back and side channel of
   its side averaged, so none of AHI's 7.1 is dropped. Only the 32-bit
   routines average; the 16-bit ones play the first slot, as AHI's 7.1 is
   always 32-bit (AHIST_L7_1). */
struct UacRoute
{
    UBYTE uro_First;                    /* an AHI slot; UAC_ROUTE_SILENT: the channel plays silence */
    UBYTE uro_Second;                   /* the slot averaged with it: the same one, but for a 5.1 device's surround */
};

/* What a playback routine reads besides the samples: set up at open; the
   route changes with AHI's Output choice, the gain with AHI's volume */
struct UacConvert
{
    const struct UacRoute *ucv_Route;   /* one entry per device channel */
    ULONG ucv_Gain;                     /* software volume, a 16.16 factor up to 1.0; gain routines only */
    UWORD ucv_InChannels;               /* AHI slots per frame: mono, stereo or 7.1 */
    UWORD ucv_OutChannels;              /* device channels per frame */
};

/* A playback routine: frames AHI frames from in (AHI's mix buffer) into
   device frames at out (the playback ring); uac_convert.c's uacPlay() gives
   both layouts */
typedef void (*UacPlayConvert)(const struct UacConvert *convert, const void *in, UBYTE *out, ULONG frames);

/* A capture routine: frames device frames from in, frameBytes apart, into
   AHI's 16-bit stereo at out; left and right are the byte offsets of the
   two channels in a frame, the same one twice for mono */
typedef void (*UacCaptureConvert)(const UBYTE *in, WORD *out, ULONG frames, ULONG frameBytes, ULONG left,
                                  ULONG right);

/* Pick a stream's routine at open, by its sizes; NULL: none fits */
UacPlayConvert uacPlayConverter(ULONG sampleBits, ULONG subslot, BOOL gain);
UacCaptureConvert uacCaptureConverter(ULONG subslot);

/* Fill a route table, one entry per device channel: AHI's mono to every
   channel; its stereo to one pair, or to every pair; its 7.1 by the
   cluster's channel positions */
void uacRouteMono(struct UacRoute *route, ULONG channels);
void uacRoutePair(struct UacRoute *route, ULONG channels, ULONG first);
void uacRouteAll(struct UacRoute *route, ULONG channels);
void uacRoute71(struct UacRoute *route, const struct UacCluster *cluster);

#endif /* UAC_CONVERT_H */
