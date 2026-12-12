#ifndef UAC_DB_H
#define UAC_DB_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: dB and linear factors
 *----------------------------------------------------------------------------
 * Between AHI's linear Fixed factors (16.16) and the class's levels in 1/256
 * dB, in integer arithmetic (design §12.2).
 */

#include "model/uac_model.h"

#define UAC_DB_SILENT  (-32768)  /* 0x8000: -infinity dB (ADC 2.0 §5.2.5.7.2) */
#define UAC_DB_LOWEST  (-32767)  /* 0x8001, the lowest level a volume control has */
#define UAC_DB_ONE     256       /* 1 dB in 1/256 dB */
#define UAC_QUARTER_DB (UAC_DB_ONE / 4) /* 1/4 dB in 1/256 dB: the step of bass, mid, treble and the EQ's bands */
#define UAC_FIXED_ONE  0x10000   /* 1.0 in 16.16 */

LONG uacDbToFixed(LONG db256);
LONG uacFixedToDb(LONG factor);

#endif /* UAC_DB_H */
