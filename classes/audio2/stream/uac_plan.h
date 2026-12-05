#ifndef UAC_PLAN_H
#define UAC_PLAN_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the stream plan
 *----------------------------------------------------------------------------
 * Pure (design §8.1-8.4): which alternate a stream opens, how it is paced,
 * its partner, its geometry. The port map uses the same rules to say which
 * rates a mode offers (design §7.4), so they are written once, here.
 *
 * The terms, for a reader new to USB audio:
 *  - alternate (alternate setting): one of an AudioStreaming interface's
 *    numbered configurations. Alternate 0 has no endpoint and reserves no
 *    bandwidth; each other one carries one format (channels, bytes a sample
 *    takes, bits it uses) on an isochronous endpoint of a given largest
 *    packet. Selecting one (SET_INTERFACE) reserves its bandwidth.
 *  - bus interval: USB's beat, 1 ms at full speed, 125 us at high speed.
 *    An isochronous endpoint moves one packet every service interval, a
 *    power of two of bus intervals (bInterval).
 *  - pacing: how many frames (one sample per channel) each OUT packet takes.
 *    The rate seldom divides by the intervals per second (44.1 kHz at
 *    1 ms is 44.1 frames), so packets vary by a frame. The device's own
 *    clock can also run a little off the host's, and the class learns by
 *    how much from either:
 *      - explicit feedback: a feedback IN endpoint beside the OUT one, on
 *        which the device sends its real rate, frames per bus interval in
 *        16.16;
 *      - implicit feedback: a capture stream of the device on the same
 *        clock, its "partner"; each OUT packet takes as many frames as the
 *        partner's packet brought.
 *    Without either, the nominal rate paces it (synchronous and adaptive
 *    endpoints follow the host, so for them that is right).
 *  - synch endpoint: an adaptive capture stream makes samples at whatever
 *    rate the host asks for, and may have an OUT endpoint beside its data
 *    endpoint on which the host says the rate; the class sends it the
 *    nominal rate, never a measured one (behaviour §6).
 *  - lock delay: how long a device needs, once a stream starts, to lock its
 *    clock to it; the ring starts with that much silence.
 */

#include "engine/uac_capture.h"
#include "model/uac_model.h"
#include "settings/uac_settings.h"

/* How a playback stream is paced (design §8.3) */
enum UacSync : UBYTE
{
    UACY_NOMINAL,            /* synchronous or adaptive OUT, or asynchronous with neither feedback nor partner */
    UACY_EXPLICIT,           /* asynchronous OUT with a feedback endpoint */
    UACY_IMPLICIT,           /* asynchronous OUT paced by the capture partner */
    UACY_CAPTURE,            /* an IN stream */
    UACY_ADAPTIVE            /* an adaptive IN stream with an OUT synch endpoint: the host tells it the rate */
};

/* A stream and one of its alternates */
struct UacStreamAlt
{
    const struct UacStreamIf *usa_Stream;   /* the stream interface; NULL: none */
    const struct UacAlt *usa_Alt;           /* one of its alternates; NULL: none */
};

/* Why a plan could not be made */
enum UacPlanError : UBYTE
{
    UACPE_OK,            /* planned */
    UACPE_NO_ALTERNATE   /* no usable alternate carries the rate at the mode's format */
};

/* What a stream opens with (design §8.1): the binding task writes it at
   open, hooks and the mix context only read it */
struct UacPlan
{
    const struct UacStreamIf *upl_Stream;   /* the stream planned */
    const struct UacAlt *upl_Alt;           /* the alternate it opens with (design §8.2) */
    struct UacStreamAlt upl_Partner;        /* implicit feedback's capture partner */

    ULONG upl_Rate;                         /* Hz */
    ULONG upl_IntervalsPerSecond;           /* service intervals */
    ULONG upl_Nominal;                      /* frames per service interval, 16.16 */
    ULONG upl_NominalBus;                   /* frames per bus interval, 16.16: the feedback decoder's */
    ULONG upl_MaxFrames;                    /* per service interval: payload / frame bytes */
    ULONG upl_FrameBytes;                   /* subslot * channels */
    ULONG upl_MaxSpan;                      /* bytes: the most one interval moves */
    ULONG upl_Prefetch;                     /* bytes the HCD may hold ahead of the OUT endpoint
                                               (RTA_OutPrefetchSize): the playback's, or an adaptive
                                               capture's synch endpoint's; 0 for another capture */
    ULONG upl_LockFrames;                   /* silence to prefill for the lock delay */
    ULONG upl_Synch;                        /* UACY_ADAPTIVE: the synch endpoint's value, the nominal frames
                                               per bus interval: 10.14 at full speed, 16.16 above */

    enum UacSync upl_Sync;                  /* how the stream synchronises */
    UBYTE upl_ServiceShift;                 /* service interval = bus interval << this */
    UBYTE upl_Bits;                         /* the resolution in bits: bBitResolution, else the subslot's */
    UBYTE upl_LowWaterPasses;               /* the latency setting's passes: the playback's low water; 0 for capture */
    UBYTE upl_SynchBytes;                   /* UACY_ADAPTIVE: the synch packet's length, 3 at full speed, 4 above;
                                               0: no synch endpoint */
    UBYTE upl_Pad[3];                       /* padding: rounds the size up to a multiple of four bytes */
};

#define UAC_VALID_BITS 32                /* the alternates a valid-alternates mask names */

/* What a plan is asked for */
struct UacPlanRequest
{
    ULONG upq_Rate;                      /* Hz, from the domain's list */
    BOOL upq_HiFi;                       /* TRUE for HiFi and 7.1 modes */
    enum UacLatency upq_Latency;         /* UACL_LOW to UACL_SAFE */
    UBYTE upq_Pad;                       /* padding: keeps upq_Invalid long-aligned */
    ULONG upq_Invalid;                   /* bit N: the device marks alternate N invalid at the rate (design §8.2) */
};

enum UacPlanError uacPlanStream(const struct UacFunction *function, const struct UacStreamIf *stream,
                                const struct UacPlanRequest *request, struct UacPlan *plan);
ULONG uacStreamChannels(const struct UacFunction *function, const struct UacStreamIf *stream);
ULONG uacAltBits(const struct UacAlt *alt);
ULONG uacModeBits(const struct UacFunction *function, const struct UacStreamIf *stream, BOOL hifi);
BOOL uacAltCarries(const struct UacAlt *alt, ULONG rate);
const struct UacAlt *uacFirstUsable(const struct UacFunction *function, const struct UacStreamIf *stream);
BOOL uacFindPartner(const struct UacFunction *function, const struct UacStreamIf *stream, const struct UacAlt *alt,
                    struct UacStreamAlt *partner);
enum UacSync uacSyncMode(const struct UacFunction *function, const struct UacStreamIf *stream,
                         const struct UacAlt *alt, struct UacStreamAlt *partner);

#endif /* UAC_PLAN_H */
