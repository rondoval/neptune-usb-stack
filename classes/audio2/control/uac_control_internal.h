#ifndef UAC_CONTROL_INTERNAL_H
#define UAC_CONTROL_INTERNAL_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the control cache's shared parts
 *----------------------------------------------------------------------------
 * Internal to control/: what the cache's rows (uac_control.c) and a graphic
 * equalizer's bands (uac_bands.c) both use.
 */

#include "control/uac_control.h"

#define UAC_NO_READ_BACK    0x7fffffffL     /* the first write could not be read back */

void uacControlAddress(const struct UacControlCache *cache, ULONG row, struct UacAddress *address);
void uacControlChanged(struct UacControlCache *cache, struct UacControlRow *row);
LONG uacControlClamp(const struct UacControlRow *row, LONG value);
BOOL uacControlWritable(struct UacControlCache *cache, ULONG row);
ULONG uacControlEqualizerCount(const struct UacFunction *function);
void uacControlInitEqualizers(struct UacControlCache *cache, struct UacEqualizer *equalizers);
BOOL uacControlReadBands(struct UacControlCache *cache, ULONG row, struct UacEqualizer *equalizer, LONG *present,
                         BOOL *changed);
LONG uacControlPutBands(struct UacControlCache *cache, ULONG row, ULONG bands);

#endif /* UAC_CONTROL_INTERNAL_H */
