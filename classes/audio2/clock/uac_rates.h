#ifndef UAC_RATES_H
#define UAC_RATES_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: rate lists
 *----------------------------------------------------------------------------
 * Pure (design §6.1): a clock's rate list from its frequency subranges,
 * sorted, without duplicates, capped.
 */

#include "codec/uac_codec.h"

#define UAC_MAX_RATES  1024      /* rates a RANGE answer may give (behaviour §5) */

ULONG uacRatesFromSubranges(const struct UacSubrange *subranges, ULONG count, ULONG *rates);
BOOL uacRateListed(const ULONG *rates, ULONG count, ULONG rate);

#endif /* UAC_RATES_H */
