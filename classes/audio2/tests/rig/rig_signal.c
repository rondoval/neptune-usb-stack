/*
 *----------------------------------------------------------------------------
 *              USBAudio2Test: the test signals
 *----------------------------------------------------------------------------
 * What PLAY and DUPLEX play, as 16-bit mono sounds of one second that AHI
 * loops: a tone, a click, and DUPLEX's signals made of them. The loopback
 * tier records them back and judges them on the host (tests/harness/
 * loopback.py, tests/hw/test_loopback.py), which knows their shapes: the
 * tone's parabolic half periods, the click on each second's first frame,
 * the level steps. PAIR's partner the rig reports ("partner").
 */

#include <exec/memory.h>
#include <proto/exec.h>
#include <proto/utility.h>

#include "rig.h"

#define RIG_PEAK          16000             /* the tone's and the click's peak, of 32767 */
#define RIG_PARABOLA      256               /* a half period's steps */
#define RIG_PARTNER_TIMES 5                 /* PAIR's right tone is 5/4 of the left: no harmonic of */
#define RIG_PARTNER_PER   4                 /* either lands on the other */

/* What each signal plays; the tones at half volume, so the analogue path stays clear of saturation at the
   fixture's marks */
const struct RigSignal RigSignals[RIGS_COUNT] =
{
    [RIGS_TONE] = { "TONE", 1, RIG_HALF_VOLUME, RIG_CENTRE },
    [RIGS_PAIR] = { "PAIR", RIG_SOUNDS, RIG_HALF_VOLUME, RIG_LEFT },
    [RIGS_CLICK] = { "CLICK", 1, RIG_FULL_VOLUME, RIG_LEFT },
    [RIGS_LEVELS] = { "LEVELS", 1, RIG_HALF_VOLUME, RIG_LEFT },
};

/* LEVELS: AHI's output volume for each step, Fixed: 0, -6.02, -12.04 and -24.08 dB, then 0 (muted) */
const ULONG RigLevels[RIG_LEVELS] = { 0x10000, 0x8000, 0x4000, 0x1000, 0 };

/**
 * rigTone() - Make one second of a tone, 16-bit mono: each half period a
 * parabola, which is near enough a sine to hear and keeps libm out.
 * @rate: frames a second.
 * @tone: the tone's frequency; the second holds whole periods of it.
 *
 * Return: the samples, to be freed with FreeVec(), or NULL.
 */
WORD *rigTone(ULONG rate, ULONG tone)
{
    WORD *samples = AllocVec(rate * sizeof(WORD), MEMF_PUBLIC);

    for(ULONG i = 0; samples && (i < rate); i++)
    {
        ULONG phase = (ULONG) (((unsigned long long) i * tone) % rate);   /* 0 .. rate-1 within a period */
        ULONG half = rate / 2;
        ULONG within = ((phase < half) ? phase : phase - half) * RIG_PARABOLA / half;   /* 0 .. 256 */
        LONG value = (LONG) (4 * RIG_PEAK * within * (RIG_PARABOLA - within) / (RIG_PARABOLA * RIG_PARABOLA));

        samples[i] = (WORD) ((phase < half) ? value : -value);
    }
    return samples;
}

/**
 * rigClick() - Make one second of silence with a click at its start, 16-bit
 * mono.
 * @rate: frames a second.
 *
 * Return: the samples, to be freed with FreeVec(), or NULL.
 */
WORD *rigClick(ULONG rate)
{
    WORD *samples = AllocVec(rate * sizeof(WORD), MEMF_PUBLIC | MEMF_CLEAR);

    if(samples)
    {
        samples[0] = RIG_PEAK;
    }
    return samples;
}

/**
 * rigPartner() - The tone PAIR plays on the right.
 * @tone: the tone.
 *
 * Return: its frequency.
 */
ULONG rigPartner(ULONG tone)
{
    return tone * RIG_PARTNER_TIMES / RIG_PARTNER_PER;
}

/**
 * rigSignalArgument() - Read a SIGNAL argument.
 * @argument: the argument, or NULL for the tone.
 *
 * Return: its RIGS_* index, or RIGS_COUNT when it names none.
 */
ULONG rigSignalArgument(const char *argument)
{
    if(!argument)
    {
        return RIGS_TONE;
    }
    for(ULONG i = 0; i < RIGS_COUNT; i++)
    {
        if(!Stricmp((STRPTR) argument, (STRPTR) RigSignals[i].rs_Name))
        {
            return i;
        }
    }
    return RIGS_COUNT;
}
