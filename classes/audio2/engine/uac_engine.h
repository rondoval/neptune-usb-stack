#ifndef UAC_ENGINE_H
#define UAC_ENGINE_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the engine
 *----------------------------------------------------------------------------
 * Ports (design §9): the code that runs while a pair streams. The timing
 * terms are uac_pacer.h's, the sample ones uac_convert.h's.
 *
 * The terms:
 *  - pair: what one AHI audio mode opens on the device: a playback stream
 *    and, when the device has one that can run with it, a record stream,
 *    its record half. A pair may also be record-only.
 *  - HCD: the host controller driver, xhci.device. It runs each isochronous
 *    endpoint through Neptune's RT-ISO interface and calls the class's hooks
 *    from its own task: a request hook for a packet's buffer, a done hook
 *    once the packet has gone or come. The hook is in A0, the HCD's
 *    IOUsbHWBufferReq in A1 (design §9.1). A hook must not block, allocate
 *    or call AHI.
 *  - span: the buffer and length the OUT request hook answers with, one
 *    packet's bytes. The HCD asks ahead of time, up to the prefetch (the
 *    bytes it holds in flight), and sends each span from the class's memory
 *    by DMA, so a span must stay unchanged until it is sent.
 *  - sync type of a playback endpoint: synchronous (the device's clock is
 *    locked to the bus, so the nominal rate is exact), adaptive (the device
 *    follows whatever rate the data comes at), or asynchronous (the device
 *    has a clock of its own and says how fast it runs: explicit or implicit
 *    feedback, uac_pacer.h).
 *  - playback ring: device-format frames waiting to go out. The mix context
 *    writes them, the OUT hook hands them out as spans. A mirror tail after
 *    the ring's end repeats its first bytes, so a span that starts near the
 *    end runs on into it without a copy.
 *  - mix context: a soft interrupt per pair that runs AHI's player and mixer
 *    and converts what they mixed into the ring, one pass (a run of AHI's
 *    mixer over a block of frames) at a time. The OUT hook causes it when the
 *    ring falls below its low water mark; after an unplug, and for a
 *    record-only pair, a timer does (the timer clock).
 *  - player rate: how often AHI calls its player hook (50 Hz for a typical
 *    module player). A pass is the mix rate divided by it: 960 frames at
 *    48 kHz and 50 Hz.
 *
 * One writer per field (design §9.10): the comments name it.
 */

#include "common/cls_limits.h"
#include "engine/uac_capture.h"
#include "engine/uac_convert.h"
#include "engine/uac_pacer.h"
#include "ports/uac_port.h"

#define UAC_SILENCE_SPANS   2       /* sent in turn: the same pointer twice would read as "continue" */
#define UAC_SYNCH_PACKETS   2       /* the same, for an adaptive capture's synch packets */

/* How the OUT hook decides each packet's frames (design §9.3) */
enum UacPacing : UBYTE
{
    UACPC_NOMINAL,                  /* the nominal rate: synchronous, adaptive, or asynchronous with nothing to go by */
    UACPC_EXPLICIT,                 /* the feedback endpoint's word: explicit feedback */
    UACPC_IMPLICIT,                 /* the capture partner's counts: implicit feedback */
    UACPC_KINDS
};

/* What causes the mix context's runs (design §9.9) */
enum UacClock : ULONG
{
    UACK_OFF,                       /* stopped: a pass caused late does nothing */
    UACK_USB,                       /* the OUT hook, when the ring runs low */
    UACK_TIMER,                     /* a timer: after an unplug, and for a record-only pair */
    UACK_KINDS
};

/* What the stream service gives the playback engine at open, from the plan */
struct UacPlaySetup
{
    ULONG ups_Rate;                 /* the stream's rate, frames per second (Hz) */
    ULONG ups_Intervals;            /* service intervals per second */
    ULONG ups_NominalBus;           /* the nominal rate per bus interval, 16.16: what feedback values are near */
    ULONG ups_MaxFrames;            /* the most frames one packet carries */
    ULONG ups_FrameBytes;           /* device bytes per frame: subslot * channels */
    ULONG ups_MaxSpan;              /* the most bytes one packet carries: ups_MaxFrames frames */
    ULONG ups_Prefetch;             /* the bytes the HCD may hold in flight */
    ULONG ups_LockFrames;           /* silence sent first while the device locks its clock (wLockDelay) */
    ULONG ups_PartnerMaxSpan;       /* implicit feedback: the most bytes a partner packet brings */
    ULONG ups_PartnerFrameBytes;    /* implicit feedback: the partner's bytes per frame; its channels may differ */
    ULONG ups_PassFrames;           /* the longest pass: the mix buffer's frames, and what the ring holds */
    ULONG ups_MixFrameBytes;        /* AHI's bytes per frame in the mix buffer: slots * sample bytes */
    ULONG ups_QuirkBits;            /* the quirk set's bits: the feedback decoder takes its variants from them */
    struct UacCaptureSetup ups_Capture;     /* the record half's; a ring of 0 without one */
    enum UacPacing ups_Pacing;      /* how the OUT hook decides each packet's frames */
    UBYTE ups_ServiceShift;         /* bus intervals per service interval, as a power of two */
    UBYTE ups_LowWaterPasses;       /* the latency setting's passes: the low water, in passes */
    UBYTE ups_Pad;                  /* padding: keeps ups_PartnerCaptures word-aligned */
    BOOL ups_PartnerCaptures;       /* the implicit partner is the record half's endpoint: it stores too */
};

/* Where each piece of a pair's memory lies. A pair has one block of Fast RAM, allocated at open, so
   the hooks never allocate, and the HCD can send the spans from it by DMA (PCIe can't reach Chip RAM).
   Each field is a byte offset from the block's start, each rounded up to a longword
   (UAC_ENGINE_ALIGN); the pieces follow one another:

     offset 0       the playback ring, uacPlayRingBytes(), then its mirror tail of one maximum span
     uly_Silence    UAC_SILENCE_SPANS spans of zeros, uly_SilenceSpan bytes each
     uly_Feedback   UAC_FEEDBACK_BYTES the feedback endpoint receives into
     uly_Synch      UAC_SYNCH_PACKETS of UAC_FEEDBACK_BYTES an adaptive capture's synch endpoint sends; none
                    without one
     uly_Partner    the implicit partner's packets, when the capture ring doesn't take them
     uly_Mix        the mix buffer AHI mixes each pass into, uacMixBytes() long
     uly_Capture    the record half: the capture ring with its tail, AHI's two record buffers
     uly_Size       the end of the block: its size */
struct UacPlayLayout
{
    ULONG uly_Silence;              /* the first silence span */
    ULONG uly_SilenceSpan;          /* one silence span's bytes, the step to the next: the maximum span */
    ULONG uly_Feedback;             /* the feedback endpoint's buffer */
    ULONG uly_Synch;                /* an adaptive capture's synch packets; 0 bytes without a synch endpoint */
    ULONG uly_Partner;              /* the implicit partner's buffer, ups_PartnerMaxSpan bytes */
    ULONG uly_Mix;                  /* the mix buffer */
    ULONG uly_Capture;              /* the record half's part, uacCaptureBytes() long; 0 bytes without one */
    ULONG uly_Size;                 /* the block's size in bytes */
};

#define UAC_FILL_UNSEEN CLS_ULONG_MAX   /* upc_FillLow before the first packet: above any fill */

/* What a playback counts, each by the context that writes it */
struct UacPlayCounters
{
    ULONG upc_Packets;              /* OUT hook: packets handed out */
    ULONG upc_Frames;               /* the frames they carried, silence included */
    ULONG upc_Underruns;            /* packets of silence, for want of frames in the ring */
    ULONG upc_Raised;               /* packets the pacer gave no frame, sent with one (an empty one stops OUT) */
    ULONG upc_FillLow;              /* the fewest bytes queued after a packet; UAC_FILL_UNSEEN before the first */
    ULONG upc_FillHigh;             /* the most; 0 before the first packet */
    ULONG upc_Failed;               /* OUT done hook: packets that failed on the wire */
    ULONG upc_PartnerFailed;        /* partner's IN hooks: packets that failed on the wire */
    ULONG upc_PartnerCounts;        /* partner's IN hooks: packets the HCD reported */
    ULONG upc_PartnerFrames;        /* partner's IN hooks: the frames those packets gave the FIFO */
    ULONG upc_Passes;               /* mix context: passes served */
    ULONG upc_Skipped;              /* passes AHI's overload guard skipped */
    ULONG upc_Refused;              /* passes the producer limit refused */
    ULONG upc_Held;                 /* passes that waited for AHI's hold to end */
    ULONG upc_Timed;                /* passes the timer clocked */
};

/* A pair's playback while the pair is open, and its record half */
struct UacPlayback
{
    /* fixed at open */
    UBYTE *upb_Ring;                /* the playback ring and its mirror tail of one maximum span, in Fast RAM */
    UBYTE *upb_Silence[UAC_SILENCE_SPANS];  /* zeroed, of the maximum span; the OUT hook sends them in turn */
    UBYTE *upb_FeedbackBuffer;      /* UAC_FEEDBACK_BYTES the feedback endpoint receives into */
    UBYTE *upb_Synch[UAC_SYNCH_PACKETS];    /* an adaptive capture's synch packets, the same rate in each */
    UBYTE *upb_PartnerBuffer;       /* the partner's packets when the capture ring doesn't take them */
    APTR upb_MixBuffer;             /* AHI mixes each pass here: uacMixBytes() of the longest */

    ULONG upb_Capacity;             /* ring bytes, whole frames, without the mirror tail */
    ULONG upb_Limit;                /* queued + a pass stays below it, so the HCD's spans are never written
                                       over: capacity - prefetch - one span */
    ULONG upb_MaxSpan;              /* the most bytes one packet carries, and the mirror tail's size */
    ULONG upb_MaxFrames;            /* the most frames one packet carries */
    ULONG upb_FrameBytes;           /* device bytes per frame */
    ULONG upb_PassFrames;           /* the longest pass: the mix buffer's frames */
    ULONG upb_MixFrameBytes;        /* AHI's bytes per frame in the mix buffer */
    ULONG upb_PartnerMaxSpan;       /* implicit feedback: the most bytes a partner packet brings */
    ULONG upb_PartnerFrameBytes;    /* implicit feedback: the partner's frame; 1 without a partner, never 0 */
    ULONG upb_LowWaterPasses;       /* the latency setting's passes: uacPlayPass() makes the low water of them */
    ULONG upb_Prefill;              /* bytes of silence queued at start */

    void (*upb_Cause)(APTR interrupt);      /* the system port's cause of upb_Interrupt, from any context */
    APTR upb_Interrupt;             /* the mix context */
    const struct UacMixOps *upb_Mix;        /* AHI's hooks, which the mix context calls */
    APTR upb_Audio;                 /* the mix operations' context */

    /* the AHI front end, at Start and Update */
    UacPlayConvert upb_Convert;     /* AHI's mix buffer into device frames, for the sizes and gain in force */
    struct UacConvert upb_ConvertSetup;     /* upb_Convert's route table, channels and software gain */
    ULONG upb_LowWater;             /* queued bytes below which the OUT hook asks for a pass: the passes, in bytes */
    ULONG upb_PassRate;             /* the mix rate << 8: a pass is it / upb_PassDivisor frames */
    ULONG upb_PassDivisor;          /* the player rate (16.16 Hz) >> 8 */

    /* the OUT hook */
    struct UacNominalPacer upb_Nominal;     /* the nominal rate: nominal pacing, and implicit before the FIFO primes */
    ULONG upb_Carry;                /* explicit feedback: the fraction of a frame the word left over */
    ULONG upb_Send;                 /* the ring's offset the next span starts at */
    ULONG upb_Requests;             /* mix passes asked for; one is pending while it differs from upb_Served */
    ULONG upb_Toggle;               /* which silence span goes next */

    /* the synch hook */
    ULONG upb_SynchBytes;           /* a synch packet's length; 0: no synch endpoint */
    ULONG upb_SynchToggle;          /* which synch packet goes next */

    /* the feedback hook */
    struct UacFeedback upb_Feedback;        /* the explicit feedback decoder and its word */
    /* the partner's IN hook, and the OUT hook (the FIFO's read side) */
    struct UacFifo upb_Fifo;        /* the partner's frame counts for the OUT hook */
    struct UacNominalPacer upb_PartnerNominal;  /* partner's IN hook: the count a failed or empty interval pushes */

    /* the mix context */
    ULONG upb_Write;                /* the ring's offset the next pass writes at */
    ULONG upb_Served;               /* mix passes served */
    ULONG upb_PassCarry;            /* the pass length's remainder, below upb_PassDivisor */
    struct UacPlayCounters upb_Counters;    /* for the dump; each counter names its writer */

    /* the binding task, at Start and Stop */
    BOOL upb_Playing;               /* AHI plays; without it a pass is silence (design §9.7) */
    BOOL upb_PartnerCaptures;       /* fixed at open: the partner's IN hook stores for the capture */
    struct UacCapture upb_Capture;  /* the record half (design §9.6) */
    /* the binding task at start and stop; the mix context moves USB to the
       timer once the device is gone (design §9.9) */

       enum UacClock upb_Clock;        /* what clocks the mix context */
    /* fixed at open: the timer clock */
    APTR upb_Timer;                 /* the system port's timer, which clocks the mix context off USB */
    BOOL (*upb_Arm)(APTR timer, ULONG micros);  /* the system port's arm for upb_Timer; FALSE: no pass due */
    /* the AHI front end, at Start and Update */
    ULONG upb_TimerMicros;          /* a pass's time on the timer clock */
    /* the mix context, on the timer clock */
    ULONG upb_SilentFrames;         /* frames toward the next silent record block */
    /* AHI's Disable and Enable, from any context, the mix context's own hooks
       among them (design §9.7) */
    ULONG upb_Held;                 /* the nesting count; while held, a pass waits */
    /* the mix context, and the last Enable */
    BOOL upb_Waiting;               /* a pass came while held */
    /* the release hook */
    BOOL upb_Released;              /* the device is gone: the timer clocks, a recording gets silence */
};

void uacPlayLayout(const struct UacPlaySetup *setup, struct UacPlayLayout *layout);
void uacPlayInit(struct UacPlayback *play, const struct UacPlaySetup *setup, UBYTE *block);
ULONG uacPassLength(ULONG mixRate, ULONG playerFreq);
ULONG uacPlayRingBytes(const struct UacPlaySetup *setup);
void uacPlayPass(struct UacPlayback *play, ULONG mixRate, ULONG playerFreq);
void uacPlayStart(struct UacPlayback *play, const struct UacPlaySetup *setup);
ULONG uacPlayQueued(const struct UacPlayback *play);
BOOL uacPlayStoring(const struct UacPlayback *play);

void uacOutNominal(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1));
void uacOutExplicit(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1));
void uacOutImplicit(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1));
void uacOutDone(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1));
void uacFeedbackRequest(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1));
void uacFeedbackDone(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1));
void uacPartnerRequest(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1));
void uacPartnerDone(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1));
void uacCaptureRequest(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1));
void uacCaptureDone(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1));
void uacSynchRequest(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1));
void uacSynchDone(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1));
void uacReleaseHook(struct Hook *hook UAC_REG(a0));
void uacPlayReleased(struct UacPlayback *play);
void uacPlayHold(struct UacPlayback *play);
void uacPlayLetGo(struct UacPlayback *play);
void uacMixPass(APTR data);

#endif /* UAC_ENGINE_H */
