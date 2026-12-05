/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: dB and linear factors
 *----------------------------------------------------------------------------
 * Pure. A factor is 10^(dB/20) = 2^(dB / (20 log10 2)): the dB value turns
 * into doublings, and 2^fraction comes from a 33-entry table of 2^(i/32)
 * with linear interpolation. The class's original usbaudio driver computes it
 * the same way.
 */

#include "control/uac_db.h"
#include "common/cls_limits.h"

#define DB256_PER_LOG2         1541   /* 20 * log10(2) dB = one doubling, in 1/256 dB */
#define LOG2_Q16_PER_DB256_Q10 43541  /* 1/256 dB in 16.16 doublings, times 1024 */
#define POW2_STEP_SHIFT        11     /* a 16.16 fraction >> 11 = its table step (65536 / 32) */
#define POW2_STEP_MASK         0x7ff  /* the part of a 16.16 fraction within its step */
#define FIXED_WHOLE_LIMIT      15     /* a mantissa below 2.0 << 15 would pass 2^31 */
#define FIXED_FRACTION_LIMIT   (-17)  /* below 2^-17 nothing of the mantissa is left */
#define FIXED_ONE_BIT          16     /* the bit that is 1.0 */

/* 2^(i/32) in 16.16, i = 0..32 */
static const ULONG Pow2Table[33] =
{
     65536,  66971,  68438,  69936,  71468,  73032,  74632,  76266,
     77936,  79642,  81386,  83169,  84990,  86851,  88752,  90696,
     92682,  94711,  96785,  98905, 101070, 103283, 105545, 107856,
    110218, 112631, 115098, 117618, 120194, 122825, 125515, 128263,
    131072
};

/**
 * uacDbToFixed() - Turn a level into a linear factor, 10^(dB/20).
 * @db256: the level in 1/256 dB; UAC_DB_SILENT is -infinity.
 *
 * Fixed holds -96 to +90 dB; a level beyond is cut to it, and only
 * -infinity gives 0. Levels above +127.996 dB count as that.
 *
 * Return: the factor in 16.16.
 */
LONG uacDbToFixed(LONG db256)
{
    if(db256 <= UAC_DB_SILENT)
    {
        return 0;
    }
    /* |db256| <= 32767 keeps the product in 32 bits */
    db256 = (db256 > -UAC_DB_LOWEST) ? -UAC_DB_LOWEST : db256;
    LONG log2q16 = (db256 * LOG2_Q16_PER_DB256_Q10) >> 10;
    LONG whole = log2q16 >> 16;
    ULONG fraction = (ULONG) log2q16 & 0xffff;
    ULONG step = fraction >> POW2_STEP_SHIFT;
    ULONG within = fraction & POW2_STEP_MASK;
    ULONG mantissa = Pow2Table[step] + (((Pow2Table[step + 1] - Pow2Table[step]) * within) >> POW2_STEP_SHIFT);

    if(whole >= FIXED_WHOLE_LIMIT)
    {
        return CLS_LONG_MAX;
    }
    if(whole >= 0)
    {
        return (LONG) (mantissa << whole);
    }
    mantissa = (whole < FIXED_FRACTION_LIMIT) ? 0 : mantissa >> -whole;
    return mantissa ? (LONG) mantissa : 1;
}

/**
 * uacFixedToDb() - Turn a linear factor into a level, 20 log10(factor).
 * @factor: the factor in 16.16.
 *
 * Return: the level in 1/256 dB; a factor of 0 or less gives UAC_DB_SILENT.
 */
LONG uacFixedToDb(LONG factor)
{
    if(factor <= 0)
    {
        return UAC_DB_SILENT;
    }
    ULONG value = (ULONG) factor;
    LONG bit = 31 - __builtin_clz(value);
    ULONG mantissa = (bit >= FIXED_ONE_BIT) ? (value >> (bit - FIXED_ONE_BIT)) : (value << (FIXED_ONE_BIT - bit));
    ULONG step = 0;

    while(mantissa >= Pow2Table[step + 1])
    {
        step++;
    }
    ULONG fraction = (step << POW2_STEP_SHIFT) +
                     (((mantissa - Pow2Table[step]) << POW2_STEP_SHIFT) / (Pow2Table[step + 1] - Pow2Table[step]));
    /* a multiplication, not a shift: bit - 16 may be negative */
    LONG log2q16 = (bit - FIXED_ONE_BIT) * 65536 + (LONG) fraction;

    /* |log2q16| <= 16 doublings keeps the product in 32 bits */
    return (log2q16 * DB256_PER_LOG2) >> 16;
}
