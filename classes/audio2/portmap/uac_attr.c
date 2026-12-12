/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: GetAttr's answers
 *----------------------------------------------------------------------------
 * Pure (uac_attr.h, design §11.4). An index beyond the count gets no answer
 * (the original driver's rule 13).
 */

#include <string.h>

#include "portmap/uac_attr.h"
#include "control/uac_db.h"
#include "engine/uac_capture.h"

/* What a slider attribute asks about: which of AHI's levels, and which end of its range */
struct UacSliderEnd
{
    enum UacLevelKind use_Level;   /* the level, by UACH_* */
    BOOL use_Top;                  /* TRUE: the top of its range; FALSE: the bottom */
};

static const struct UacSliderEnd SliderEnds[UACAT_ATTRIBUTES] =
{
    [UACAT_MIN_OUTPUT_VOLUME] = { .use_Level = UACH_OUTPUT, .use_Top = FALSE },
    [UACAT_MAX_OUTPUT_VOLUME] = { .use_Level = UACH_OUTPUT, .use_Top = TRUE },
    [UACAT_MIN_INPUT_GAIN] = { .use_Level = UACH_INPUT, .use_Top = FALSE },
    [UACAT_MAX_INPUT_GAIN] = { .use_Level = UACH_INPUT, .use_Top = TRUE },
    [UACAT_MIN_MONITOR_VOLUME] = { .use_Level = UACH_MONITOR, .use_Top = FALSE },
    [UACAT_MAX_MONITOR_VOLUME] = { .use_Level = UACH_MONITOR, .use_Top = TRUE },
};

/**
 * uacCappedRates() - Count a mode's rates up to the rate cap (design §14.3).
 * @query: the query.
 * @mode: its mode, whose rates ascend.
 *
 * Return: how many: the first ones of the mode's.
 */
static ULONG uacCappedRates(const struct UacAttrQuery *query, const struct UacMode *mode)
{
    const ULONG *rates = &query->uaq_Map->upm_Rates[mode->umd_FirstRate];
    ULONG count = 0;

    while((count < mode->umd_RateCount) && (rates[count] <= query->uaq_TopRate))
    {
        count++;
    }
    return count;
}

/**
 * uacRateDistance() - How far a rate is from a frequency.
 * @rate: the rate in Hz.
 * @frequency: the frequency in Hz.
 *
 * Return: the difference, in Hz.
 */
static ULONG uacRateDistance(ULONG rate, LONG frequency)
{
    LONG distance = (LONG) rate - frequency;

    return (ULONG) ((distance < 0) ? -distance : distance);
}

/**
 * uacRate() - AHIDB_Frequency: the rate at an index; AHIDB_Index: the index
 * of the rate nearest a frequency, of two as near the lower.
 * @query: the query; its argument is the index or the frequency.
 * @mode: its mode.
 * @value: where the answer goes.
 *
 * Return: FALSE for an index beyond the rates, or a mode with no rate under
 * the cap.
 */
static BOOL uacRate(const struct UacAttrQuery *query, const struct UacMode *mode, LONG *value)
{
    const ULONG *rates = &query->uaq_Map->upm_Rates[mode->umd_FirstRate];
    ULONG count = uacCappedRates(query, mode);
    LONG argument = query->uaq_Argument;
    ULONG best = 0;

    if(query->uaq_Attribute == UACAT_FREQUENCY)
    {
        if((argument < 0) || ((ULONG) argument >= count))
        {
            return FALSE;
        }
        *value = (LONG) rates[argument];
        return TRUE;
    }
    /* AHIDB_Index: the nearest, the first found winning a tie */
    for(ULONG i = 1; i < count; i++)
    {
        best = (uacRateDistance(rates[i], argument) < uacRateDistance(rates[best], argument)) ? i : best;
    }
    *value = (LONG) best;
    return count != 0;
}

/**
 * uacModeOutputs() - Give a mode's output choices: the pair's for stereo
 * modes, the single output for the others.
 * @mode: the mode.
 * @pair: its pair.
 * @first: set to the first one's port index.
 *
 * Return: how many.
 */
static ULONG uacModeOutputs(const struct UacMode *mode, const struct UacPair *pair, ULONG *first)
{
    BOOL stereo = (mode->umd_Kind == UACM_STEREO) || (mode->umd_Kind == UACM_STEREO_HIFI);

    *first = stereo ? pair->upr_FirstOutput : pair->upr_SingleOutput;
    return stereo ? pair->upr_OutputCount : (pair->upr_SingleOutput != UAC_NO_PORT);
}

/**
 * uacSliderEnd() - The bottom or top of one of AHI's level sliders, 16.16
 * linear (design §11.4).
 * @query: the query: one of the six slider attributes (SliderEnds).
 * @pair: the mode's pair.
 *
 * Return: that end.
 */
static LONG uacSliderEnd(const struct UacAttrQuery *query, const struct UacPair *pair)
{
    const struct UacSliderEnd *asked = &SliderEnds[query->uaq_Attribute];
    enum UacLevelTarget target = pair->upr_Levels[asked->use_Level].ulv_Target;
    const struct UacLevelRange *range = query->uaq_Ranges ? &query->uaq_Ranges[asked->use_Level] : NULL;

    /* nothing bound, or no dB range known: fixed at 1.0 (design §11.5) */
    LONG bottom = UAC_FIXED_ONE;
    LONG top = UAC_FIXED_ONE;

    if(target == UACLT_SOFTWARE)
    {
        /* the converter scales the samples: from silence up to unchanged */
        bottom = 0;
    }
    else if((target != UACLT_NONE) && range && range->ulr_Known)
    {
        /* the bound controls' dB range, as AHI's linear factors */
        bottom = uacDbToFixed(range->ulr_Min);
        top = uacDbToFixed(range->ulr_Max);
    }
    return asked->use_Top ? top : bottom;
}

/**
 * uacNumber() - Answer an attribute that is always answered with a number.
 * @query: the query: no rate, input or output attribute.
 * @mode: its mode.
 * @pair: the mode's pair.
 *
 * Return: the answer.
 */
static LONG uacNumber(const struct UacAttrQuery *query, const struct UacMode *mode, const struct UacPair *pair)
{
    ULONG first;

    switch(query->uaq_Attribute)
    {
        case UACAT_BITS:
            return mode->umd_Bits;
        case UACAT_FREQUENCIES:
            return (LONG) uacCappedRates(query, mode);
        case UACAT_RECORD:
            return pair->upr_Record != 0;
        case UACAT_FULL_DUPLEX:
            return (pair->upr_Record != 0) && (pair->upr_Playback != 0);   /* as the mode's database entry says */
        case UACAT_REALTIME:
            return TRUE;
        case UACAT_MAX_RECORD_SAMPLES:
            return UAC_RECORD_BLOCK;   /* the record block the engine hands AHI (design §9.7) */
        case UACAT_INPUTS:
            return pair->upr_InputCount;
        case UACAT_OUTPUTS:
            return (LONG) uacModeOutputs(mode, pair, &first);
        default:
            return uacSliderEnd(query, pair);   /* the levels' minimums and maximums */
    }
}

/**
 * uacAttr() - Answer a GetAttr query about one mode.
 * @query: read only: the mode, the attribute and its argument, and what the
 *         answer is made from.
 * @value: where the answer goes: a number; for a name, its length.
 * @text: set to the name, for UACAT_INPUT and UACAT_OUTPUT: the map's
 *        (upm_PortNames), which stays put as long as the map.
 *
 * The AHI front end returns *value to AHI, or for a name *text as a string.
 *
 * Return: FALSE when there is no answer: an attribute past the last, a mode
 * past the map's, an index beyond its count. AHI then gets the default it
 * passed (uacAhiGetAttr()).
 */
BOOL uacAttr(const struct UacAttrQuery *query, LONG *value, const char **text)
{
    const struct UacPortMap *map = query->uaq_Map;
    enum UacAttribute attribute = query->uaq_Attribute;

    if((attribute >= UACAT_ATTRIBUTES) || (query->uaq_Mode >= map->upm_ModeCount))
    {
        return FALSE;
    }
    const struct UacMode *mode = &map->upm_Modes[query->uaq_Mode];
    const struct UacPair *pair = &map->upm_Pairs[mode->umd_Pair];

    if((attribute == UACAT_FREQUENCY) || (attribute == UACAT_INDEX))
    {
        return uacRate(query, mode, value);
    }
    if((attribute == UACAT_INPUT) || (attribute == UACAT_OUTPUT))
    {
        /* the choice at the index: the pair's inputs, or the mode's outputs */
        ULONG first = pair->upr_FirstInput;
        ULONG count = (attribute == UACAT_INPUT) ? pair->upr_InputCount : uacModeOutputs(mode, pair, &first);
        LONG index = query->uaq_Argument;

        if((index < 0) || ((ULONG) index >= count))
        {
            return FALSE;
        }
        *text = map->upm_PortNames[first + index];
        *value = (LONG) strlen(*text);
        return TRUE;
    }
    *value = uacNumber(query, mode, pair);
    return TRUE;
}
