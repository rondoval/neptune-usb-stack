#ifndef UAC_UNITS_H
#define UAC_UNITS_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: unit numbers
 *----------------------------------------------------------------------------
 * Pure (design §10.1, §17.2 pattern 11): a binding gets the unit its device's
 * settings store when that unit is free, otherwise the lowest free number.
 * The settings are the only memory of a device's number. A unit stays taken
 * until its binding is freed. A unit number is a UBYTE, UAC_UNIT_NONE for
 * none; there are as many as an AudioID can name, so every unit gets AHI
 * modes.
 */

#include "portmap/uac_portmap.h"
#include "settings/uac_settings.h"

#define UAC_UNITS       (UAC_UNIT_MASK + 1)   /* unit numbers the class hands out: what an AudioID can name */

/* The unit numbers handed out, in the class base */
struct UacUnitMap
{
    ULONG uum_Taken;            /* a bit per unit number handed out */
};

_Static_assert(UAC_UNITS <= 32, "uum_Taken has a bit per unit");
_Static_assert(UAC_UNITS < UAC_UNIT_NONE, "UAC_UNIT_NONE is no unit");

UacUnitNumber uacUnitTake(struct UacUnitMap *map, UacUnitNumber stored);
void uacUnitGive(struct UacUnitMap *map, UacUnitNumber unit);

#endif /* UAC_UNITS_H */
