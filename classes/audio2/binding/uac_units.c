/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: unit numbers
 *----------------------------------------------------------------------------
 * Pure. The caller holds the unit semaphore.
 */

#include "binding/uac_units.h"

/**
 * uacUnitTaken() - Test whether a unit number is taken.
 * @map: the map.
 * @unit: the number, below UAC_UNITS.
 *
 * Return: TRUE if a binding has it.
 */
static BOOL uacUnitTaken(const struct UacUnitMap *map, UacUnitNumber unit)
{
    return (map->uum_Taken & (1UL << unit)) ? TRUE : FALSE;
}

/**
 * uacUnitFree() - Choose a unit number no binding has.
 * @map: the map.
 * @wanted: the number to give if it is free; past UAC_UNITS, none.
 *
 * Return: @wanted when it is free, else the lowest free number;
 * UAC_UNIT_NONE when every number is taken.
 */
static UacUnitNumber uacUnitFree(const struct UacUnitMap *map, UacUnitNumber wanted)
{
    if((wanted < UAC_UNITS) && !uacUnitTaken(map, wanted))
    {
        return wanted;
    }
    for(UacUnitNumber unit = 0; unit < UAC_UNITS; unit++)
    {
        if(!uacUnitTaken(map, unit))
        {
            return unit;
        }
    }
    return UAC_UNIT_NONE;
}

/**
 * uacUnitTake() - Give a binding a unit number and take it.
 * @map: the map.
 * @stored: the unit the device's settings store, or UAC_UNIT_NONE; a number
 *          past UAC_UNITS counts as none.
 *
 * Return: the unit, or UAC_UNIT_NONE when every number is taken.
 */
UacUnitNumber uacUnitTake(struct UacUnitMap *map, UacUnitNumber stored)
{
    UacUnitNumber unit = uacUnitFree(map, stored);

    if(unit != UAC_UNIT_NONE)
    {
        map->uum_Taken |= 1UL << unit;
    }
    return unit;
}

/**
 * uacUnitGive() - Give a unit number back when its binding is freed.
 * @map: the map.
 * @unit: the number; UAC_UNIT_NONE gives nothing back.
 */
void uacUnitGive(struct UacUnitMap *map, UacUnitNumber unit)
{
    if(unit < UAC_UNITS)
    {
        map->uum_Taken &= ~(1UL << unit);
    }
}
