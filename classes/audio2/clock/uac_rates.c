/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: rate lists
 *----------------------------------------------------------------------------
 * Pure: see uac_rates.h.
 */

#include "clock/uac_rates.h"
#include "common/cls_count.h"

#define UAC_RES_SINGLE 0      /* RES 0: MIN only */
#define UAC_RES_CONTINUOUS 1  /* RES 1: every rate from MIN to MAX */

/* The rates a continuous range offers (design §6.1) */
static const ULONG StandardRates[] =
{
    8000, 11025, 16000, 22050, 24000, 32000, 44100, 48000, 64000, 88200, 96000, 176400, 192000, 352800, 384000
};

/**
 * uacRateListed() - Tell whether a sorted rate list holds a rate.
 * @rates: the list.
 * @count: its length.
 * @rate: the rate in Hz.
 *
 * Return: TRUE if it does.
 */
BOOL uacRateListed(const ULONG *rates, ULONG count, ULONG rate)
{
    ULONG low = 0;
    ULONG high = count;

    while(low < high)
    {
        ULONG middle = (low + high) / 2;

        if(rates[middle] == rate)
        {
            return TRUE;
        }
        low = (rates[middle] < rate) ? middle + 1 : low;
        high = (rates[middle] < rate) ? high : middle;
    }
    return FALSE;
}

/* A rate list being built: the sorted list, and how many rates the answer
   gave so far */
struct UacRateList
{
    ULONG *url_Rates;   /* the caller's room for UAC_MAX_RATES, ascending, in Hz */
    ULONG url_Count;    /* the rates listed */
    ULONG url_Given;    /* the rates the answer gave, those not listed among them; the cut at UAC_MAX_RATES */
};

/**
 * uacRateAdd() - Add one rate the answer gives to a sorted list.
 * @list: the list.
 * @rate: the rate in Hz.
 *
 * Rates above UAC_TOP_RATE and duplicates are counted as given but not
 * listed.
 *
 * Return: FALSE once UAC_MAX_RATES rates were given: the answer is cut there.
 */
static BOOL uacRateAdd(struct UacRateList *list, ULONG rate)
{
    if(list->url_Given >= UAC_MAX_RATES)
    {
        return FALSE;
    }
    list->url_Given++;
    if((rate > UAC_TOP_RATE) || uacRateListed(list->url_Rates, list->url_Count, rate))
    {
        return TRUE;
    }
    ULONG at = list->url_Count++;

    while(at && (list->url_Rates[at - 1] > rate))
    {
        list->url_Rates[at] = list->url_Rates[at - 1];
        at--;
    }
    list->url_Rates[at] = rate;
    return TRUE;
}

/**
 * uacRateSubrange() - Add the rates of one frequency subrange (behaviour §5).
 * @list: the list.
 * @subrange: the subrange, valid (MIN at most MAX, no value above 0x7fffffff).
 *
 * Return: FALSE once the list is full.
 */
static BOOL uacRateSubrange(struct UacRateList *list, const struct UacSubrange *subrange)
{
    ULONG minimum = (ULONG) subrange->usr_Min;
    ULONG maximum = (ULONG) subrange->usr_Max;
    ULONG step = (ULONG) subrange->usr_Res;
    BOOL room = TRUE;

    if(step == UAC_RES_SINGLE)
    {
        return uacRateAdd(list, minimum);
    }
    if(step == UAC_RES_CONTINUOUS)
    {
        for(ULONG i = 0; room && (i < CLS_COUNT(StandardRates)); i++)
        {
            room = ((StandardRates[i] < minimum) || (StandardRates[i] > maximum)) || uacRateAdd(list, StandardRates[i]);
        }
        return room;
    }
    for(ULONG rate = minimum; room && (rate <= maximum); rate += step)
    {
        room = uacRateAdd(list, rate);
    }
    return room;
}

/**
 * uacRatesFromSubranges() - Make a clock's rate list from its frequency
 * RANGE's subranges (design §6.1).
 * @subranges: the subranges.
 * @count: how many.
 * @rates: room for UAC_MAX_RATES rates.
 *
 * Subranges with a value above 0x7fffffff or MAX below MIN are skipped.
 *
 * Return: the number of rates listed, sorted and without duplicates.
 */
ULONG uacRatesFromSubranges(const struct UacSubrange *subranges, ULONG count, ULONG *rates)
{
    struct UacRateList list = { rates, 0, 0 };
    BOOL room = TRUE;

    for(ULONG i = 0; room && (i < count); i++)
    {
        const struct UacSubrange *subrange = &subranges[i];
        BOOL valid = (subrange->usr_Min >= 0) && (subrange->usr_Max >= subrange->usr_Min) && (subrange->usr_Res >= 0);

        room = !valid || uacRateSubrange(&list, subrange);
    }
    return list.url_Count;
}
