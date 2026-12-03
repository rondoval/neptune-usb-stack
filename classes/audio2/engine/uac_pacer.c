/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: pacing arithmetic
 *----------------------------------------------------------------------------
 * Pure; the terms are uac_pacer.h's. Explicit feedback (behaviour §6): a
 * value is read little-endian, 24 bits from 3 bytes or the low 28 from 4.
 * Where its binary point sits (its scaling) is found from the values, not
 * trusted: USB 2.0 gives 10.14 at full speed and 16.16 at high speed, but
 * many high-speed devices built to UAC 1.0 send another. A wrong scaling is
 * off by a power of two, so the value is shifted until it lands near the
 * nominal rate.
 */

#include <string.h>

#include "engine/uac_pacer.h"
#include "model/uac_wire.h"
#include "quirks/uac_quirks.h"

#define UAC_FEEDBACK_28_BITS   0x0fffffff  /* a 4-byte value's bits: USB 2.0 keeps the top 4 zero */
#define UAC_SHIFT_LIMIT        16          /* the most a scaling is shifted either way */
#define UAC_JUMP_CORRECTION    0xf000      /* the jump the quirk undoes, 16.16: not a whole frame (behaviour §6, §16) */
#define UAC_HALF_FRAME         0x8000      /* half a frame, 16.16 */

/**
 * uacNominal() - Give a rate in frames per interval, 16.16, without a 64-bit
 * division (design §8.4).
 * @rate: frames per second.
 * @intervalsPerSecond: intervals per second: bus or service intervals, as
 *                      the caller wants the result.
 *
 * Return: the nominal frames per interval.
 */
ULONG uacNominal(ULONG rate, ULONG intervalsPerSecond)
{
    ULONG whole = rate / intervalsPerSecond;
    ULONG fraction = ((rate % intervalsPerSecond) << UAC_Q16_SHIFT) / intervalsPerSecond;

    return (whole << UAC_Q16_SHIFT) | fraction;
}

/**
 * uacNominalInit() - Set the nominal pacer up at a start.
 * @pacer: the pacer.
 * @rate: frames per second.
 * @intervalsPerSecond: service intervals per second.
 */
void uacNominalInit(struct UacNominalPacer *pacer, ULONG rate, ULONG intervalsPerSecond)
{
    pacer->unp_Whole = rate / intervalsPerSecond;
    pacer->unp_Remainder = rate % intervalsPerSecond;
    pacer->unp_Intervals = intervalsPerSecond;
    pacer->unp_Carry = 0;
}

/**
 * uacFeedbackInit() - Set a feedback decoder up at open.
 * @feedback: the decoder.
 * @nominal: the nominal frames per bus interval, 16.16.
 * @maxFrames: the most frames one packet carries.
 * @serviceShift: bus intervals per service interval, as a power of two.
 * @quirkBits: the quirk set's bits: UACQ_FB_FRAME_JUMP, UACQ_FB_SKIP_FIRST.
 *
 * Until the first value is accepted the word holds the nominal rate.
 */
void uacFeedbackInit(struct UacFeedback *feedback, ULONG nominal, ULONG maxFrames, UBYTE serviceShift,
                     ULONG quirkBits)
{
    ULONG top = (maxFrames << UAC_Q16_SHIFT) >> serviceShift;
    ULONG high = nominal + nominal / 2;

    memset(feedback, 0, sizeof(*feedback));
    feedback->ufb_Nominal = nominal;
    feedback->ufb_Low = nominal - nominal / 8;
    feedback->ufb_High = (high < top) ? high : top;
    feedback->ufb_ServiceShift = serviceShift;
    feedback->ufb_Word = nominal << serviceShift;
    feedback->ufb_FrameJump = (quirkBits & UACQ_FB_FRAME_JUMP) ? TRUE : FALSE;
    feedback->ufb_Skip = (quirkBits & UACQ_FB_SKIP_FIRST) ? UAC_FEEDBACK_SKIP : 0;
}

/**
 * uacShifted() - Shift a value either way.
 * @value: the value.
 * @shift: left if positive, right if negative.
 *
 * Return: the value shifted.
 */
static ULONG uacShifted(ULONG value, LONG shift)
{
    return CLS_LIKELY(shift >= 0) ? value << shift : value >> -shift;
}

/**
 * uacFeedbackShift() - Find a feedback value's scaling: shift left while it
 * is below 0.75 of nominal, right while above 1.5 (behaviour §6).
 * @value: the raw value.
 * @nominal: the nominal frames per bus interval, 16.16.
 *
 * Return: the shift.
 */
static LONG uacFeedbackShift(ULONG value, ULONG nominal)
{
    LONG shift = 0;

    while((uacShifted(value, shift) < nominal - nominal / 4) && (shift < UAC_SHIFT_LIMIT))
    {
        shift++;
    }
    while((uacShifted(value, shift) > nominal + nominal / 2) && (shift > -UAC_SHIFT_LIMIT))
    {
        shift--;
    }
    return shift;
}

/**
 * uacFeedbackJump() - Undo the jump of a device whose feedback value is now
 * and then off by about one frame per bus interval, above or below the right
 * one (behaviour §6: TEAC UD-H01, T+A Dac8).
 * @feedback: the decoder.
 * @value: the raw value, read as 16.16 without a shift.
 *
 * Return: the value, 0xF000 added when it is more than half a frame below
 * nominal, subtracted when more than half a frame above.
 */
static ULONG uacFeedbackJump(const struct UacFeedback *feedback, ULONG value)
{
    if(value + UAC_HALF_FRAME < feedback->ufb_Nominal)
    {
        return value + UAC_JUMP_CORRECTION;
    }
    return (value > feedback->ufb_Nominal + UAC_HALF_FRAME) ? value - UAC_JUMP_CORRECTION : value;
}

/**
 * uacFeedbackAccept() - Take a value inside the window as the new rate, or
 * reject it.
 * @feedback: the decoder.
 * @value: frames per bus interval, 16.16, its scaling already applied.
 *
 * A rejected value leaves the word as it was and has the scaling found again
 * on the next one.
 */
static void uacFeedbackAccept(struct UacFeedback *feedback, ULONG value)
{
    if(CLS_UNLIKELY((value < feedback->ufb_Low) | (value > feedback->ufb_High)))
    {
        feedback->ufb_Rejected++;
        feedback->ufb_Detected = FALSE;
        return;
    }
    if(CLS_UNLIKELY(!feedback->ufb_Accepted | (value < feedback->ufb_Lowest)))
    {
        feedback->ufb_Lowest = value;
    }
    if(CLS_UNLIKELY(value > feedback->ufb_Highest))
    {
        feedback->ufb_Highest = value;
    }
    feedback->ufb_Latest = value;
    feedback->ufb_Accepted++;
    feedback->ufb_Detected = TRUE;
    feedback->ufb_Word = value << feedback->ufb_ServiceShift;
}

/**
 * uacFeedbackDecode() - Decode one feedback transfer (the feedback hook,
 * design §9.4).
 * @feedback: the decoder.
 * @data: the bytes that came.
 * @length: how many.
 * @failed: TRUE if the transfer failed on the wire.
 *
 * A failed transfer, one of fewer than 3 bytes and the value 0 are ignored;
 * with the quirk "skip first feedback", so are the first values.
 */
void uacFeedbackDecode(struct UacFeedback *feedback, const UBYTE *data, ULONG length, BOOL failed)
{
    if(CLS_UNLIKELY(failed | (length < UAC_FEEDBACK_FULL_BYTES)))
    {
        feedback->ufb_Ignored++;
        return;
    }
    ULONG value = CLS_LIKELY(length > UAC_FEEDBACK_FULL_BYTES) ? uacLe32(data) & UAC_FEEDBACK_28_BITS : uacLe24(data);

    if(CLS_UNLIKELY(!value | (feedback->ufb_Skip != 0)))
    {
        feedback->ufb_Skip -= feedback->ufb_Skip ? 1 : 0;
        feedback->ufb_Ignored++;
        return;
    }
    if(CLS_UNLIKELY(feedback->ufb_FrameJump))
    {
        uacFeedbackAccept(feedback, uacFeedbackJump(feedback, value));
        return;
    }
    if(CLS_UNLIKELY(!feedback->ufb_Detected))
    {
        feedback->ufb_Shift = (BYTE) uacFeedbackShift(value, feedback->ufb_Nominal);
    }
    uacFeedbackAccept(feedback, uacShifted(value, feedback->ufb_Shift));
}

/**
 * uacFifoReset() - Empty an implicit partner's FIFO at a start.
 * @fifo: the FIFO.
 */
void uacFifoReset(struct UacFifo *fifo)
{
    memset(fifo, 0, sizeof(*fifo));
    fifo->ufi_Least = UAC_FIFO_ENTRIES;
}
