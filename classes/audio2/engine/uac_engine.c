/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the engine
 *----------------------------------------------------------------------------
 * Ports; the terms are uac_engine.h's. The hooks run in the HCD's task and
 * the mix context in a soft interrupt: neither blocks or allocates, and only
 * the mix context calls AHI, through the mix operations. The OUT hook always
 * answers with a span: an empty one stops the endpoint for good, as the HCD
 * asks again only when something completes. With too little in the ring it
 * sends silence, from two buffers in turn: a span that starts where the last
 * one did reads to the HCD as the rest of that buffer (design §9.1).
 */

#include <string.h>

#include "engine/uac_engine.h"
#include "model/uac_wire.h"
#include "common/cls_branch.h"
#include "common/cls_memory.h"
#include "common/cls_time.h"

#define UAC_ENGINE_ALIGN   4
#define UAC_PASS_SHIFT     8       /* the pass length's rate and divisor, in 1/256 */

/**
 * uacPlayLimitBytes() - Give what the playback ring keeps below its producer
 * limit (design §9.2): the low water at the longest pass, one pass more, and
 * a span to spare.
 * @setup: the playback's setup.
 *
 * No pass is longer than the longest, so the low water at any player rate
 * and a pass more always fit: uacPlayPass() needs no cap. A record-only pair
 * plays no stream (no span) and has no ring.
 *
 * Return: bytes, whole frames.
 */
static ULONG uacPlayLimitBytes(const struct UacPlaySetup *setup)
{
    ULONG pass = setup->ups_PassFrames * setup->ups_FrameBytes;

    return setup->ups_MaxSpan ? (setup->ups_LowWaterPasses + 1) * pass + setup->ups_MaxSpan : 0;
}

/**
 * uacPlayRingBytes() - Give the playback ring's capacity, without its mirror
 * tail (design §9.2): what it keeps below its producer limit, and above it
 * what the HCD may still be sending, the prefetch and one span (design
 * §9.1). Whole frames, as each part is.
 * @setup: the playback's setup.
 *
 * Return: bytes.
 */
ULONG uacPlayRingBytes(const struct UacPlaySetup *setup)
{
    ULONG limit = uacPlayLimitBytes(setup);

    return limit ? limit + setup->ups_Prefetch + setup->ups_MaxSpan : 0;
}

/**
 * uacPlayLayout() - Work out where each piece of a pair's block lies, and
 * how big the block is (struct UacPlayLayout). The stream service allocates
 * uly_Size bytes at open; uacPlayInit() then points the playback at the
 * pieces.
 * @setup: the playback's setup, which gives each piece's size.
 * @layout: filled: each piece's offset, and the block's size.
 */
void uacPlayLayout(const struct UacPlaySetup *setup, struct UacPlayLayout *layout)
{
    ULONG mixBytes = uacMixBytes(setup->ups_PassFrames, setup->ups_MixFrameBytes);

    layout->uly_Silence = clsAlign(uacPlayRingBytes(setup) + setup->ups_MaxSpan, UAC_ENGINE_ALIGN);
    layout->uly_SilenceSpan = clsAlign(setup->ups_MaxSpan, UAC_ENGINE_ALIGN);
    layout->uly_Feedback = layout->uly_Silence + UAC_SILENCE_SPANS * layout->uly_SilenceSpan;
    ULONG synchBytes = setup->ups_Capture.ucq_SynchBytes ? UAC_SYNCH_PACKETS * UAC_FEEDBACK_BYTES : 0;

    layout->uly_Synch = layout->uly_Feedback + UAC_FEEDBACK_BYTES;
    layout->uly_Partner = layout->uly_Synch + synchBytes;
    layout->uly_Mix = layout->uly_Partner + clsAlign(setup->ups_PartnerMaxSpan, UAC_ENGINE_ALIGN);
    layout->uly_Capture = clsAlign(layout->uly_Mix + mixBytes, UAC_ENGINE_ALIGN);
    layout->uly_Size = layout->uly_Capture + uacCaptureBytes(&setup->ups_Capture);
}

/**
 * uacPlayInit() - Set a playback up in its block, at open: each pointer at
 * its piece (uacPlayLayout()), and the sizes the hooks use.
 * @play: the playback, cleared.
 * @setup: its setup.
 * @block: the pair's block: uly_Size bytes of cleared Fast RAM.
 *
 * The mix context's interrupt, the mix operations and the converter are
 * the stream service's and the AHI front end's to set.
 */
void uacPlayInit(struct UacPlayback *play, const struct UacPlaySetup *setup, UBYTE *block)
{
    struct UacPlayLayout layout;

    uacPlayLayout(setup, &layout);
    play->upb_Ring = block;
    for(ULONG span = 0; span < UAC_SILENCE_SPANS; span++)
    {
        play->upb_Silence[span] = block + layout.uly_Silence + span * layout.uly_SilenceSpan;
    }
    play->upb_FeedbackBuffer = block + layout.uly_Feedback;
    play->upb_SynchBytes = setup->ups_Capture.ucq_SynchBytes;
    for(ULONG packet = 0; play->upb_SynchBytes && (packet < UAC_SYNCH_PACKETS); packet++)
    {
        play->upb_Synch[packet] = block + layout.uly_Synch + packet * UAC_FEEDBACK_BYTES;
        uacPutLe(play->upb_Synch[packet], setup->ups_Capture.ucq_Synch, play->upb_SynchBytes);
    }
    play->upb_PartnerBuffer = block + layout.uly_Partner;
    play->upb_MixBuffer = block + layout.uly_Mix;
    play->upb_Capacity = uacPlayRingBytes(setup);
    play->upb_Limit = uacPlayLimitBytes(setup);
    play->upb_LowWaterPasses = setup->ups_LowWaterPasses;
    play->upb_MaxSpan = setup->ups_MaxSpan;
    play->upb_MaxFrames = setup->ups_MaxFrames;
    play->upb_FrameBytes = setup->ups_FrameBytes;
    play->upb_PassFrames = setup->ups_PassFrames;
    play->upb_MixFrameBytes = setup->ups_MixFrameBytes;
    play->upb_PartnerMaxSpan = setup->ups_PartnerMaxSpan;
    play->upb_PartnerFrameBytes = setup->ups_PartnerFrameBytes ? setup->ups_PartnerFrameBytes : 1;
    play->upb_PartnerCaptures = setup->ups_PartnerCaptures;
    uacCaptureInit(&play->upb_Capture, &setup->ups_Capture, block + layout.uly_Capture);
}

/**
 * uacPlayQueued() - Give the bytes the ring holds for the OUT hook.
 * @play: the playback.
 *
 * Without a branch: the data wraps the ring's end about as often as not, and
 * a branch that goes either way ends Emu68's translated block half the time.
 *
 * Return: write - send, modulo the capacity.
 */
ULONG uacPlayQueued(const struct UacPlayback *play)
{
    LONG distance = (LONG) (play->upb_Write - play->upb_Send);

    return (ULONG) distance + (play->upb_Capacity & (ULONG) (distance >> CLS_SIGN_SHIFT));
}

/**
 * uacPassDivisor() - Give a player rate in 1/256 Hz, the pass length's
 * divisor.
 * @playerFreq: AHI's player rate, 16.16 Hz.
 *
 * Return: the rate in 1/256 Hz (50 Hz is 12,800); 1 for one below 1/256 Hz.
 */
static ULONG uacPassDivisor(ULONG playerFreq)
{
    ULONG divisor = playerFreq >> UAC_PASS_SHIFT;

    return divisor ? divisor : 1;
}

/**
 * uacPassLength() - Give a pass's whole frames: the mix rate over the player
 * rate, 960 at 48 kHz and 50 Hz. Both are taken in 1/256 so that the
 * division is exact in 32 bits at any rate the class offers; a mix rate
 * << 16 against the 16.16 player rate would overflow above 65 kHz.
 * @mixRate: Hz.
 * @playerFreq: AHI's player rate, 16.16 Hz.
 *
 * Return: frames; each pass is this or one more, its fraction carried
 * (uacPassFrames()).
 */
ULONG uacPassLength(ULONG mixRate, ULONG playerFreq)
{
    return (mixRate << UAC_PASS_SHIFT) / uacPassDivisor(playerFreq);
}

/**
 * uacPlayPass() - Set the pass length, the low water and a pass's time on
 * the timer clock from the mix rate and the player rate (design §9.2, §9.7,
 * §9.9): the AHI front end, at Start and Update.
 * @play: the playback.
 * @mixRate: the rate AHI mixes at, Hz: the stream's.
 * @playerFreq: AHI's player rate, 16.16 Hz.
 *
 * The low water is the latency setting's passes at the current pass, at
 * most the longest; the ring has room for it and a pass more below its
 * limit (uacPlayLimitBytes()).
 */
void uacPlayPass(struct UacPlayback *play, ULONG mixRate, ULONG playerFreq)
{
    ULONG frames = uacPassLength(mixRate, playerFreq);
    /* a pass's bytes in the ring: at most the mix buffer's frames */
    ULONG pass = ((frames < play->upb_PassFrames) ? frames : play->upb_PassFrames) * play->upb_FrameBytes;

    play->upb_PassDivisor = uacPassDivisor(playerFreq);
    play->upb_PassRate = mixRate << UAC_PASS_SHIFT;    /* uacPassFrames() carries a pass's fraction */
    play->upb_LowWater = play->upb_LowWaterPasses * pass;
    /* a pass's time: a million over the player rate, 20,000 us at 50 Hz */
    play->upb_TimerMicros = (CLS_MICROS_PER_SECOND << UAC_PASS_SHIFT) / play->upb_PassDivisor;
}

/**
 * uacPlayStart() - Reset a playback for a start: ring cleared, the low water
 * and the lock delay's silence queued, pacers, feedback, FIFO and counters
 * new (design §8.5, §9.2).
 * @play: the playback, not running.
 * @setup: its setup.
 */
void uacPlayStart(struct UacPlayback *play, const struct UacPlaySetup *setup)
{
    struct UacPlayCounters cleared = { 0 };
    ULONG prefill = play->upb_LowWater + setup->ups_LockFrames * play->upb_FrameBytes;

    memset(play->upb_Ring, 0, play->upb_Capacity + play->upb_MaxSpan);
    prefill = (prefill < play->upb_Limit) ? prefill : play->upb_Limit;
    play->upb_Prefill = prefill - prefill % play->upb_FrameBytes;
    play->upb_Write = play->upb_Prefill;
    play->upb_Send = 0;
    play->upb_Requests = 0;
    play->upb_Served = 0;
    play->upb_Toggle = 0;
    play->upb_Carry = 0;
    play->upb_PassCarry = 0;
    play->upb_Counters = cleared;
    play->upb_Counters.upc_FillLow = UAC_FILL_UNSEEN;
    uacNominalInit(&play->upb_Nominal, setup->ups_Rate, setup->ups_Intervals);
    uacNominalInit(&play->upb_PartnerNominal, setup->ups_Rate, setup->ups_Intervals);
    uacFeedbackInit(&play->upb_Feedback, setup->ups_NominalBus, setup->ups_MaxFrames, setup->ups_ServiceShift,
                    setup->ups_QuirkBits);
    uacFifoReset(&play->upb_Fifo);
    uacCaptureStart(&play->upb_Capture);
}

/**
 * uacOutCount() - Count a packet and the fill it left.
 * @play: the playback.
 * @frames: its frames.
 * @queued: the bytes still queued.
 */
static inline void uacOutCount(struct UacPlayback *play, ULONG frames, ULONG queued)
{
    struct UacPlayCounters *counters = &play->upb_Counters;

    counters->upc_Packets++;
    counters->upc_Frames += frames;
    if(CLS_UNLIKELY(queued < counters->upc_FillLow))
    {
        counters->upc_FillLow = queued;
    }
    if(CLS_UNLIKELY(queued > counters->upc_FillHigh))
    {
        counters->upc_FillHigh = queued;
    }
}

/**
 * uacOutSpan() - Answer an OUT request with the next frames: from the ring,
 * or silence; and ask for a mix pass when the ring is below low water and
 * none is pending (design §9.3). The rare cases are marked, so the common
 * one runs as one Emu68 block (cls_branch.h).
 * @play: the playback.
 * @frames: what the pacer gave; at most the maximum, at least one (an empty
 *          span would stop OUT for good).
 * @request: the HCD's buffer request.
 */
static inline void uacOutSpan(struct UacPlayback *play, ULONG frames, struct IOUsbHWBufferReq *request)
{
    ULONG queued = uacPlayQueued(play);

    frames = clsLeast(frames, play->upb_MaxFrames);
    if(CLS_UNLIKELY(!frames))
    {
        play->upb_Counters.upc_Raised++;
        frames = 1;
    }
    ULONG bytes = frames * play->upb_FrameBytes;

    if(CLS_LIKELY(queued >= bytes))
    {
        ULONG send = play->upb_Send + bytes;

        request->ubr_Buffer = play->upb_Ring + play->upb_Send;
        if(CLS_UNLIKELY(send >= play->upb_Capacity))
        {
            send -= play->upb_Capacity;
        }
        play->upb_Send = send;
        queued -= bytes;
    }
    else
    {
        request->ubr_Buffer = play->upb_Silence[play->upb_Toggle];
        play->upb_Toggle ^= 1;
        play->upb_Counters.upc_Underruns++;
    }
    request->ubr_Length = bytes;
    uacOutCount(play, frames, queued);
    if(CLS_UNLIKELY((queued < play->upb_LowWater) && (play->upb_Requests == play->upb_Served)))
    {
        play->upb_Requests++;
        play->upb_Cause(play->upb_Interrupt);
    }
}

/**
 * uacOutNominal() - The OUT request hook paced at the nominal rate:
 * synchronous and adaptive endpoints.
 * @hook: the hook; its data the playback.
 * @request: the HCD's buffer request.
 */
void uacOutNominal(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1))
{
    struct UacPlayback *play = hook->h_Data;
    uacOutSpan(play, uacPaceNominal(&play->upb_Nominal), request);
}

/**
 * uacOutExplicit() - The OUT request hook paced by the feedback word.
 * @hook: the hook; its data the playback.
 * @request: the HCD's buffer request.
 */
void uacOutExplicit(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1))
{
    struct UacPlayback *play = hook->h_Data;
    uacOutSpan(play, uacPace(&play->upb_Carry, play->upb_Feedback.ufb_Word), request);
}

/**
 * uacOutImplicit() - The OUT request hook paced by the capture partner's
 * counts once the FIFO is primed, else at the nominal rate (design §9.5).
 * @hook: the hook; its data the playback.
 * @request: the HCD's buffer request.
 */
void uacOutImplicit(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1))
{
    struct UacPlayback *play = hook->h_Data;
    ULONG frames = 0;

    if(!uacFifoPull(&play->upb_Fifo, &frames))
    {
        frames = uacPaceNominal(&play->upb_Nominal);
    }
    uacOutSpan(play, frames, request);
}

/**
 * uacOutDone() - The OUT done hook: counts the packets that failed.
 * @hook: the hook; its data the playback.
 * @request: what was sent.
 */
void uacOutDone(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1))
{
    struct UacPlayback *play = hook->h_Data;
    play->upb_Counters.upc_Failed += (request->ubr_Flags & UHCD_UBF_XFER_ERROR) ? 1 : 0;
}

/**
 * uacFeedbackRequest() - The feedback endpoint's IN request hook: its buffer.
 * @hook: the hook; its data the playback.
 * @request: the HCD's buffer request; its length is cut to the buffer.
 */
void uacFeedbackRequest(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1))
{
    struct UacPlayback *play = hook->h_Data;
    request->ubr_Buffer = play->upb_FeedbackBuffer;
    request->ubr_Length = clsLeast(request->ubr_Length, UAC_FEEDBACK_BYTES);
}

/**
 * uacFeedbackDone() - The feedback endpoint's IN done hook: decode the value
 * into the feedback word (design §9.4).
 * @hook: the hook; its data the playback.
 * @request: what came.
 */
void uacFeedbackDone(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1))
{
    struct UacPlayback *play = hook->h_Data;
    ULONG length = clsLeast(request->ubr_Length, UAC_FEEDBACK_BYTES);

    uacFeedbackDecode(&play->upb_Feedback, play->upb_FeedbackBuffer, length,
                      (request->ubr_Flags & UHCD_UBF_XFER_ERROR) ? TRUE : FALSE);
}

/**
 * uacSynchRequest() - An adaptive capture's synch endpoint's OUT request
 * hook (design §8.3, USB 2.0 §5.12.4.2): the rate the device is to capture
 * at, the same each time, from its two packets in turn, as the same pointer
 * twice would read as "continue".
 * @hook: the hook; its data the playback.
 * @request: the HCD's buffer request.
 */
void uacSynchRequest(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1))
{
    struct UacPlayback *play = hook->h_Data;

    request->ubr_Buffer = play->upb_Synch[play->upb_SynchToggle];
    request->ubr_Length = play->upb_SynchBytes;
    play->upb_SynchToggle ^= 1;
}

/**
 * uacSynchDone() - The synch endpoint's done hook: nothing to do. A packet
 * that failed is made good by the next, which says the same.
 * @hook: the hook.
 * @request: the packet sent.
 */
void uacSynchDone(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1))
{
    (void) hook;
    (void) request;
}

/**
 * uacPlayStoring() - Tell whether the IN hooks keep what comes: AHI
 * records (design §9.6). The record half's own endpoint runs only then.
 * @play: the playback.
 *
 * Return: TRUE if they do.
 */
BOOL uacPlayStoring(const struct UacPlayback *play)
{
    return play->upb_Capture.ucp_Ring && play->upb_Capture.ucp_Recording;
}

/**
 * uacPartnerRequest() - The implicit partner's IN request hook: the capture
 * ring's room when it stores for the record half too, else its own buffer.
 * @hook: the hook; its data the playback.
 * @request: the HCD's buffer request: the bytes that came; its length is cut
 *           to the partner's span.
 */
void uacPartnerRequest(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1))
{
    struct UacPlayback *play = hook->h_Data;
    ULONG length = clsLeast(request->ubr_Length, play->upb_PartnerMaxSpan);
    UBYTE *room = NULL;

    if(CLS_UNLIKELY(play->upb_PartnerCaptures && uacPlayStoring(play)))
    {
        room = uacCaptureRoom(&play->upb_Capture, length);
    }
    request->ubr_Buffer = room ? room : play->upb_PartnerBuffer;
    request->ubr_Length = length;
}

/**
 * uacPartnerDone() - The implicit partner's IN done hook: push the frames the
 * packet brought, or the nominal count for one that failed or brought no
 * whole frame (design §9.5, behaviour §6).
 * @hook: the hook; its data the playback.
 * @request: what came.
 */
void uacPartnerDone(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1))
{
    struct UacPlayback *play = hook->h_Data;
    BOOL failed = (request->ubr_Flags & UHCD_UBF_XFER_ERROR) ? TRUE : FALSE;
    ULONG frames = request->ubr_Length / play->upb_PartnerFrameBytes;

    if(CLS_UNLIKELY(failed | !frames))
    {
        frames = uacPaceNominal(&play->upb_PartnerNominal);
    }
    play->upb_Counters.upc_PartnerFailed += failed ? 1 : 0;
    play->upb_Counters.upc_PartnerCounts++;
    play->upb_Counters.upc_PartnerFrames += frames;
    uacFifoPush(&play->upb_Fifo, (UWORD) clsLeast(frames, play->upb_MaxFrames));
    /* the request hook gave the capture ring's room, or the partner's own buffer: never NULL */
    if(CLS_UNLIKELY(request->ubr_Buffer != play->upb_PartnerBuffer))
    {
        uacCaptureStored(&play->upb_Capture, failed ? 0 : request->ubr_Length);
    }
}

/**
 * uacCaptureRequest() - The record half's IN request hook (design §9.6): the
 * capture ring's room for what came while it stores; none else, and the
 * HCD drops the packet.
 * @hook: the hook; its data the playback.
 * @request: the HCD's buffer request: the bytes that came.
 */
void uacCaptureRequest(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1))
{
    struct UacPlayback *play = hook->h_Data;

    request->ubr_Buffer = NULL;
    if(CLS_LIKELY(uacPlayStoring(play)))
    {
        request->ubr_Buffer = uacCaptureRoom(&play->upb_Capture, request->ubr_Length);
    }
    if(CLS_UNLIKELY(!request->ubr_Buffer))
    {
        request->ubr_Length = 0;
    }
}

/**
 * uacCaptureDone() - The record half's IN done hook: the bytes are the ring's;
 * a failed packet stores nothing and is counted.
 * @hook: the hook; its data the playback.
 * @request: what came, at the place the request gave.
 */
void uacCaptureDone(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1))
{
    struct UacPlayback *play = hook->h_Data;
    ULONG length = request->ubr_Length;

    if(CLS_UNLIKELY(request->ubr_Flags & UHCD_UBF_XFER_ERROR))
    {
        play->upb_Capture.ucp_Counters.ucy_Failed++;
        length = 0;
    }
    if(CLS_LIKELY(request->ubr_Buffer != NULL))
    {
        uacCaptureStored(&play->upb_Capture, length);
    }
}

/**
 * uacPassFrames() - Give the next pass's frames: the mix rate over the player
 * rate, the fraction carried (design §9.7).
 * @play: the playback.
 *
 * Return: the frames, at least one, at most the mix buffer's.
 */
static ULONG uacPassFrames(struct UacPlayback *play)
{
    ULONG carry = play->upb_PassCarry + play->upb_PassRate;
    ULONG frames = carry / play->upb_PassDivisor;

    play->upb_PassCarry = carry - frames * play->upb_PassDivisor;
    frames = (frames < play->upb_PassFrames) ? frames : play->upb_PassFrames;
    return frames ? frames : 1;
}

/**
 * uacMirror() - Copy into the mirror tail what a pass wrote at the ring's
 * start (design §9.2). The HCD sends a span in one piece by DMA, so the tail
 * after the ring's end repeats its first upb_MaxSpan bytes: a span the OUT
 * hook hands out near the end runs on into it.
 * @play: the playback.
 * @from: where the bytes the pass wrote start.
 * @to: where they end; only those below upb_MaxSpan are copied.
 */
static void uacMirror(struct UacPlayback *play, ULONG from, ULONG to)
{
    to = (to < play->upb_MaxSpan) ? to : play->upb_MaxSpan;
    if(from < to)
    {
        memcpy(play->upb_Ring + play->upb_Capacity + from, play->upb_Ring + from, to - from);
    }
}

/**
 * uacRingAdvance() - Finish a pass written into the ring: copy what landed at
 * the ring's start into the mirror tail, then move the write offset on, so the
 * OUT hook never hands out bytes the tail doesn't repeat yet.
 * @play: the playback.
 * @bytes: what the pass wrote from the write offset; past the ring's end it
 *         went on at the start.
 */
static void uacRingAdvance(struct UacPlayback *play, ULONG bytes)
{
    ULONG end = play->upb_Write + bytes;

    if(end > play->upb_Capacity)
    {
        uacMirror(play, 0, end - play->upb_Capacity);       /* it wrapped: its last part is at the start */
    }
    else
    {
        uacMirror(play, play->upb_Write, end);              /* all at the write offset: copied if near the start */
    }
    CLS_ORDER();                                            /* the tail is written before the offset moves */
    play->upb_Write = (end >= play->upb_Capacity) ? end - play->upb_Capacity : end;
}

/**
 * uacRingWrite() - Convert a pass from the mix buffer into the ring at the
 * write offset, wrapping at the capacity.
 * @play: the playback.
 * @frames: the pass's frames.
 */
static void uacRingWrite(struct UacPlayback *play, ULONG frames)
{
    ULONG room = (play->upb_Capacity - play->upb_Write) / play->upb_FrameBytes;
    ULONG first = (frames < room) ? frames : room;
    const UBYTE *mixed = play->upb_MixBuffer;

    play->upb_Convert(&play->upb_ConvertSetup, mixed, play->upb_Ring + play->upb_Write, first);
    if(frames > first)
    {
        play->upb_Convert(&play->upb_ConvertSetup, mixed + first * play->upb_MixFrameBytes, play->upb_Ring,
                          frames - first);
    }
    uacRingAdvance(play, frames * play->upb_FrameBytes);
}

/**
 * uacRingSilence() - Write a pass of silence into the ring: AHI skipped the
 * mixing, and the time still passes.
 * @play: the playback.
 * @frames: the pass's frames.
 */
static void uacRingSilence(struct UacPlayback *play, ULONG frames)
{
    ULONG bytes = frames * play->upb_FrameBytes;
    ULONG first = clsLeast(bytes, play->upb_Capacity - play->upb_Write);

    memset(play->upb_Ring + play->upb_Write, 0, first);
    memset(play->upb_Ring, 0, bytes - first);
    uacRingAdvance(play, bytes);
}

/**
 * uacMixAhi() - A pass's AHI hooks before the conversion (design §9.7 steps 3
 * and 4): the player and the overload guard, then the mixer, while AHI
 * plays.
 * @play: the playback.
 * @frames: the pass's frames.
 *
 * Return: TRUE when the mix buffer holds the pass; FALSE when AHI doesn't
 * play or its guard skipped the pass.
 */
static BOOL uacMixAhi(struct UacPlayback *play, ULONG frames)
{
    const struct UacMixOps *ops = play->upb_Mix;
    BOOL skipped = TRUE;

    if(play->upb_Playing)
    {
        ops->umx_Player(play->upb_Audio);
        skipped = ops->umx_PreTimer(play->upb_Audio);
        play->upb_Counters.upc_Skipped += skipped ? 1 : 0;
    }
    if(!skipped)
    {
        ops->umx_Mix(play->upb_Audio, play->upb_MixBuffer, frames);
    }
    return !skipped;
}

/**
 * uacMixAfter() - A pass's end: AHI's post-timer while it plays.
 * @play: the playback.
 */
static void uacMixAfter(struct UacPlayback *play)
{
    if(play->upb_Playing)
    {
        play->upb_Mix->umx_PostTimer(play->upb_Audio);
    }
}

/**
 * uacMixPlay() - A pass's playback (design §9.7 steps 3 and 4): AHI's hooks,
 * the pass converted into the ring, or silence while AHI doesn't play or its
 * guard skips the pass, so the time goes on.
 * @play: the playback.
 * @frames: the pass's frames.
 */
static void uacMixPlay(struct UacPlayback *play, ULONG frames)
{
    if(uacMixAhi(play, frames))
    {
        uacRingWrite(play, frames);
    }
    else
    {
        uacRingSilence(play, frames);
    }
    uacMixAfter(play);
}

/**
 * uacMixCapture() - A pass's capture (design §9.7 step 5): every record block
 * the ring holds goes to AHI's sampler while AHI records, from the two
 * buffers in turn. A recording starts with what comes after its Start; while
 * AHI doesn't record, nothing is kept.
 * @play: the playback.
 */
static void uacMixCapture(struct UacPlayback *play)
{
    struct UacCapture *capture = &play->upb_Capture;
    BOOL recording = capture->ucp_Recording;
    ULONG block = UAC_RECORD_BLOCK * capture->ucp_FrameBytes;

    if(!capture->ucp_Ring)
    {
        return;
    }
    if((recording != capture->ucp_Seen) || !recording)
    {
        capture->ucp_Seen = recording;
        uacCaptureDrop(capture);
    }
    while(uacCaptureHeld(capture) >= block)
    {
        WORD *out = capture->ucp_Blocks[capture->ucp_Next];

        uacCaptureTake(capture, out, UAC_RECORD_BLOCK);
        capture->ucp_Counters.ucy_Blocks++;
        play->upb_Mix->umx_Sampler(play->upb_Audio, out, UAC_RECORD_BLOCK);
        capture->ucp_Next ^= 1;
    }
}

/**
 * uacMixUsb() - A pass on the USB clock: AHI's player and mixer converted into
 * the ring, then the request served.
 * @play: the playback.
 *
 * A pass that would reach the bytes the HCD may still read is refused; one
 * AHI's overload guard skips becomes silence, so the time goes on. A cause
 * with no request out is no pass, and leaves the pass length's fraction as
 * it was: served never runs ahead of requests, or the OUT hook would ask for
 * no pass again.
 */
static void uacMixUsb(struct UacPlayback *play)
{
    if(play->upb_Served == play->upb_Requests)
    {
        return;
    }
    ULONG frames = uacPassFrames(play);

    if(uacPlayQueued(play) + frames * play->upb_FrameBytes > play->upb_Limit)
    {
        play->upb_Counters.upc_Refused++;
    }
    else
    {
        uacMixPlay(play, frames);
        play->upb_Counters.upc_Passes++;
    }
    uacMixCapture(play);
    CLS_ORDER();
    play->upb_Served++;
}

/**
 * uacMixSilent() - Hand AHI silent record blocks at the pace of the passes,
 * once the device is gone (design §9.9), so a recording program is never
 * left waiting.
 * @play: the playback.
 * @frames: the pass's frames.
 */
static void uacMixSilent(struct UacPlayback *play, ULONG frames)
{
    struct UacCapture *capture = &play->upb_Capture;

    if(!capture->ucp_Ring || !capture->ucp_Recording)
    {
        play->upb_SilentFrames = 0;
        return;
    }
    play->upb_SilentFrames += frames;
    while(play->upb_SilentFrames >= UAC_RECORD_BLOCK)
    {
        WORD *out = capture->ucp_Blocks[capture->ucp_Next];

        memset(out, 0, UAC_RECORD_BLOCK * UAC_RECORD_SLOTS * sizeof(*out));
        play->upb_SilentFrames -= UAC_RECORD_BLOCK;
        capture->ucp_Counters.ucy_Silent++;
        play->upb_Mix->umx_Sampler(play->upb_Audio, out, UAC_RECORD_BLOCK);
        capture->ucp_Next ^= 1;
    }
}

/**
 * uacMixTimed() - A pass on the timer clock (design §9.9): the next timer
 * request sent first, so mixing doesn't stretch the time between passes;
 * AHI's hooks run and their output is thrown away; a recording takes what
 * the capture ring holds, or silence once the device is gone. A cause before
 * the timer expired is no pass.
 * @play: the playback.
 */
static void uacMixTimed(struct UacPlayback *play)
{
    if(!play->upb_Arm(play->upb_Timer, play->upb_TimerMicros))
    {
        return;
    }
    ULONG frames = uacPassFrames(play);

    uacMixAhi(play, frames);
    uacMixAfter(play);
    if(play->upb_Released)
    {
        uacMixSilent(play, frames);
    }
    else
    {
        uacMixCapture(play);
    }
    play->upb_Counters.upc_Timed++;
}

/**
 * uacPlayReleased() - The device is gone, or the supervisor gave the stream
 * up (design §9.9, §8.6): the mix context, caused, moves the pair to the
 * timer clock, and its passes play into silence.
 * @play: the playback.
 */
void uacPlayReleased(struct UacPlayback *play)
{
    play->upb_Released = TRUE;
    CLS_ORDER();
    play->upb_Cause(play->upb_Interrupt);
}

/**
 * uacReleaseHook() - The release hook's entry: neptune.library calls it once
 * the device is gone, before the binding is released.
 * @hook: the hook; its data the playback.
 */
void uacReleaseHook(struct Hook *hook UAC_REG(a0))
{
    uacPlayReleased(hook->h_Data);
}

/**
 * uacPlayHold() - AHI's Disable (design §9.7): hold the mix context off while
 * AHI changes a channel. Nests; from any context, the mix context's own
 * hooks among them.
 * @play: the playback.
 */
void uacPlayHold(struct UacPlayback *play)
{
    play->upb_Held++;
    CLS_ORDER();
}

/**
 * uacPlayLetGo() - AHI's Enable (design §9.7): end a hold; the last one causes
 * the pass that came while held.
 * @play: the playback.
 *
 * A caller that interrupts another finishes its pair before the other goes
 * on, so the count needs no atomic step on one CPU. The mix context clears
 * the waiting word when it runs, so a pass it already made isn't caused again.
 */
void uacPlayLetGo(struct UacPlayback *play)
{
    CLS_ORDER();
    play->upb_Held--;
    CLS_ORDER();
    if(!play->upb_Held && play->upb_Waiting)
    {
        play->upb_Waiting = FALSE;
        play->upb_Cause(play->upb_Interrupt);
    }
}

/**
 * uacMixPass() - The mix context (design §9.7, §9.9): a pass on the clock
 * that drives it, unless AHI holds it, when the pass waits for the hold to
 * end; once the device is gone, a pair on the USB clock moves to the timer's.
 * Stopped, it does nothing.
 * @data: the playback.
 */
void uacMixPass(APTR data)
{
    struct UacPlayback *play = data;

    if(play->upb_Held)
    {
        play->upb_Waiting = TRUE;
        play->upb_Counters.upc_Held++;
        return;
    }
    play->upb_Waiting = FALSE;
    if(play->upb_Released && (play->upb_Clock == UACK_USB))
    {
        play->upb_Clock = UACK_TIMER;
    }
    if(play->upb_Clock == UACK_TIMER)
    {
        uacMixTimed(play);
    }
    else if(play->upb_Clock == UACK_USB)
    {
        uacMixUsb(play);
    }
}
