#ifndef UAC_PACER_H
#define UAC_PACER_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: pacing arithmetic
 *----------------------------------------------------------------------------
 * Pure (design §9.3-9.5): how many audio frames each USB packet carries.
 * The pacers and the FIFO run in the hooks, so they are inline; each field
 * has one writer (design §9.10).
 *
 * The terms the engine uses:
 *  - frame: one sample of every channel, taken at one instant. A stream's
 *    rate is in frames per second (Hz): 48,000 at 48 kHz, stereo or not.
 *  - bus interval: the time slot the USB host schedules in: 1 ms at full
 *    speed, 125 us at high speed (USB calls them frames and microframes;
 *    this code says bus interval, to keep them apart from audio frames).
 *  - service interval: how often an isochronous endpoint moves a packet:
 *    every bus interval at full speed; at high speed every 2^(bInterval - 1)
 *    bus intervals, bInterval coming from its endpoint descriptor. The HCD
 *    asks the OUT hook for one packet per service interval. An "interval" on
 *    its own in this code is a service interval.
 *  - 16.16: a fixed-point count of frames: the whole frames in the upper 16
 *    bits, the fraction in the lower 16. 0x00060000 is 6 frames, 0x00058000
 *    is 5.5.
 *  - nominal: what the stream's rate gives by arithmetic alone, e.g. 6
 *    frames per bus interval at 48 kHz and high speed, whatever the device's
 *    real clock does.
 *  - explicit feedback: an asynchronous device plays from its own clock,
 *    which runs a little fast or slow against the host's. It tells the host
 *    how many frames per bus interval it really takes, through a feedback
 *    endpoint: an IN endpoint that sends one number now and then (USB 2.0
 *    §5.12.4.2: 10.14 fixed point in 3 bytes at full speed, 16.16 in 4 at
 *    high speed). Many devices use another scaling, so the decoder finds it
 *    from the values instead of trusting it.
 *  - implicit feedback: an asynchronous device without a feedback endpoint,
 *    whose capture stream (its partner) runs from the same clock: the frames
 *    each capture packet brings are how many a playback packet must carry.
 *    The partner's IN hook pushes those counts into a FIFO; the OUT hook
 *    takes them.
 */

#include "common/cls_branch.h"
#include "common/cls_memory.h"
#include "model/uac_model.h"

#define UAC_Q16_SHIFT      16      /* 16.16: the whole frames start at this bit */
#define UAC_Q16_FRACTION   ((1UL << UAC_Q16_SHIFT) - 1)     /* a 16.16 value's fraction bits */
#define UAC_FIFO_ENTRIES   128     /* counts an implicit partner's FIFO can hold */
#define UAC_FIFO_PRIME     48      /* counts held before the OUT hook takes them: three times the most
                                      intervals by which OUT and IN were seen out of step on hardware (16) */
#define UAC_FEEDBACK_SKIP  4       /* values the quirk "skip first feedback" ignores */
#define UAC_FEEDBACK_BYTES  4      /* a high-speed feedback value: 16.16 in 4 bytes (USB 2.0 §5.12.4.2), the most */
#define UAC_FEEDBACK_FULL_BYTES 3  /* a full-speed one: 10.14 in 3 bytes */
#define UAC_FEEDBACK_FULL_SHIFT 2  /* from 16.16 to a full-speed value's 10.14 */

_Static_assert(!(UAC_FIFO_ENTRIES & (UAC_FIFO_ENTRIES - 1)), "the FIFO's index is masked: a power of two");
_Static_assert(UAC_FIFO_PRIME < UAC_FIFO_ENTRIES, "the FIFO holds its prime");

/* The nominal pacer: the frames each packet carries at the stream's rate,
   exactly. The rate splits into the whole frames every interval gets and a
   remainder, in frames per second. Each interval adds the remainder to the
   carry; the interval that brings the carry up to the intervals per second
   gets one frame more, and the carry drops by as much. 44.1 kHz at 1,000
   intervals per second is 44 frames and a remainder of 100: every tenth
   packet carries 45. A 16.16 step can't hold 44.1 exactly and would fall
   behind by 23 ppm, which a synchronous endpoint (whose clock is locked to
   the bus) doesn't forgive. The OUT hook is its writer. */
struct UacNominalPacer
{
    ULONG unp_Whole;         /* frames every packet carries at least: the rate / unp_Intervals */
    ULONG unp_Remainder;     /* frames per second the whole ones leave over: the rate % unp_Intervals */
    ULONG unp_Intervals;     /* service intervals per second: 1,000 at full speed, 8,000 >> (bInterval - 1) at high */
    ULONG unp_Carry;         /* remainders added, less unp_Intervals per extra frame given: below unp_Intervals */
};

/* The explicit feedback decoder: turns the device's feedback values into the
   word the OUT hook paces by. The device counts per bus interval, the OUT
   hook per service interval, so the word is the value times the bus
   intervals in a service interval (a shift by ufb_ServiceShift). A value is
   taken only inside a window around nominal, from 12.5 % below to 50 % above;
   one outside leaves the word as it was and has the scaling found again. The
   feedback hook is its writer. */
struct UacFeedback
{
    ULONG ufb_Word;          /* frames per service interval, 16.16: what the OUT hook paces by; nominal at first */
    ULONG ufb_Nominal;       /* frames per bus interval at the nominal rate, 16.16: a right value is near it */
    ULONG ufb_Low;           /* the window's bottom: nominal - 12.5 %, frames per bus interval, 16.16 */
    ULONG ufb_High;          /* its top: nominal + 50 %, lowered to what the largest packet holds */
    ULONG ufb_Latest;        /* the last value taken, frames per bus interval, 16.16; for the dump, as the next two */
    ULONG ufb_Lowest;        /* the smallest value taken; 0 before the first */
    ULONG ufb_Highest;       /* the largest value taken; 0 before the first */
    ULONG ufb_Accepted;      /* values taken into the word */
    ULONG ufb_Rejected;      /* values outside the window: the word kept, the scaling found again */
    ULONG ufb_Ignored;       /* values not looked at: failed or short transfers, zeros, the ones the quirk skips */
    BOOL ufb_Detected;       /* ufb_Shift is known; FALSE: it is found from the next value */
    BOOL ufb_FrameJump;      /* the quirk "frame-jump feedback": no scaling, a jump of about a frame undone */
    BYTE ufb_Shift;          /* the scaling found: shift a value left by this (right if negative) to get 16.16 */
    UBYTE ufb_ServiceShift;  /* bus intervals per service interval, as a power of two: bInterval - 1 at high speed */
    UBYTE ufb_Skip;          /* values still to ignore, for the quirk "skip first feedback" */
    UBYTE ufb_Pad;           /* padding: rounds the size up to a multiple of four bytes */
};

/* Implicit feedback's counts: the frames each of the partner's capture
   packets brought, in the order they came; the OUT hook gives the next
   playback packet as many. The HCD asks for OUT packets ahead of time and
   reports IN ones after the fact, so no OUT packet can wait for its own IN
   count: the OUT hook starts taking counts once UAC_FIFO_PRIME are held,
   which turns that difference into a constant lag (design §9.5). The
   partner's IN hook writes ufi_Count, ufi_Write and ufi_Dropped; the OUT
   hook the rest. */
struct UacFifo
{
    UWORD ufi_Count[UAC_FIFO_ENTRIES];  /* frames per capture packet: count n is at n % UAC_FIFO_ENTRIES */
    ULONG ufi_Write;         /* counts pushed since the start, never wrapped back: write - read are held */
    ULONG ufi_Read;          /* counts taken since the start */
    ULONG ufi_Dropped;       /* counts lost because the FIFO was full (OUT had stalled) */
    ULONG ufi_Dry;           /* times the OUT hook found it empty and paced at nominal again */
    BOOL ufi_Primed;         /* counts are taken: it held UAC_FIFO_PRIME and hasn't run empty since */
    UWORD ufi_Least;         /* the fewest held when one was taken, once primed: how near it came to running dry */
};

ULONG uacNominal(ULONG rate, ULONG intervalsPerSecond);
void uacNominalInit(struct UacNominalPacer *pacer, ULONG rate, ULONG intervalsPerSecond);
void uacFeedbackInit(struct UacFeedback *feedback, ULONG nominal, ULONG maxFrames, UBYTE serviceShift,
                     ULONG quirkBits);
void uacFeedbackDecode(struct UacFeedback *feedback, const UBYTE *data, ULONG length, BOOL failed);
void uacFifoReset(struct UacFifo *fifo);

/**
 * uacPaceNominal() - Give the frames for the next interval at the nominal
 * rate.
 * @pacer: the nominal pacer.
 *
 * The packet with the extra frame goes as soon as the carry allows (FMT 2.0
 * §2.3.1.1): 44.1 kHz at full speed gives nine packets of 44 frames, then
 * one of 45.
 *
 * Return: the whole frames.
 */
static inline ULONG uacPaceNominal(struct UacNominalPacer *pacer)
{
    /* if(carry + remainder >= intervals) { carry += remainder - intervals; frames + 1 } else carry += remainder,
       without the branch: over is negative while the extra frame isn't due, and once it is, over is the new
       carry. behind is over's sign spread over the word: all ones (-1) while not due, else 0. The new carry is
       then over + intervals (carry + remainder) or over, and the frames whole + 0 or whole + 1. Emu68 ends a
       translated block at a taken branch, and this one would go either way (design §9.1). */
    LONG over = (LONG) (pacer->unp_Carry + pacer->unp_Remainder - pacer->unp_Intervals);
    LONG behind = over >> CLS_SIGN_SHIFT;

    pacer->unp_Carry = (ULONG) over + (pacer->unp_Intervals & (ULONG) behind);
    return pacer->unp_Whole + (ULONG) (1 + behind);
}

/**
 * uacPace() - Give the frames for the next interval at a 16.16 rate: the
 * feedback word.
 * @carry: the fraction carried from interval to interval; 0 at a start.
 * @step: frames per interval, 16.16.
 *
 * The packet with the extra frame goes as soon as the fraction adds up to
 * one (FMT 2.0 §2.3.1.1).
 *
 * Return: the whole frames.
 */
static inline ULONG uacPace(ULONG *carry, ULONG step)
{
    ULONG sum = *carry + step;

    *carry = sum & UAC_Q16_FRACTION;
    return sum >> UAC_Q16_SHIFT;
}

/**
 * uacFifoPush() - Put one interval's frame count into the FIFO (the
 * partner's IN hook).
 * @fifo: the FIFO.
 * @frames: the count.
 *
 * Return: FALSE if the FIFO was full: the count is dropped and counted.
 */
static inline BOOL uacFifoPush(struct UacFifo *fifo, UWORD frames)
{
    if(CLS_UNLIKELY(fifo->ufi_Write - fifo->ufi_Read >= UAC_FIFO_ENTRIES))
    {
        fifo->ufi_Dropped++;
        return FALSE;
    }
    fifo->ufi_Count[fifo->ufi_Write & (UAC_FIFO_ENTRIES - 1)] = frames;
    CLS_ORDER();
    fifo->ufi_Write++;
    return TRUE;
}

/**
 * uacFifoPull() - Take the next frame count from the FIFO (the OUT hook).
 * @fifo: the FIFO.
 * @frames: set to the count.
 *
 * Counts are taken once the FIFO has held UAC_FIFO_PRIME of them; when it
 * runs dry it is counted and has to fill up again (design §9.5).
 *
 * Return: TRUE with a count, FALSE when the OUT hook paces at nominal.
 */
static inline BOOL uacFifoPull(struct UacFifo *fifo, ULONG *frames)
{
    ULONG held = fifo->ufi_Write - fifo->ufi_Read;

    if(CLS_UNLIKELY(!fifo->ufi_Primed && (held < UAC_FIFO_PRIME)))
    {
        return FALSE;
    }
    fifo->ufi_Primed = held != 0;
    fifo->ufi_Dry += held ? 0 : 1;
    if(CLS_UNLIKELY(!held))
    {
        return FALSE;
    }
    if(CLS_UNLIKELY(held < fifo->ufi_Least))
    {
        fifo->ufi_Least = (UWORD) held;
    }
    *frames = fifo->ufi_Count[fifo->ufi_Read & (UAC_FIFO_ENTRIES - 1)];
    CLS_ORDER();
    fifo->ufi_Read++;
    return TRUE;
}

#endif /* UAC_PACER_H */
