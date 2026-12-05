#ifndef UAC_GLUE_H
#define UAC_GLUE_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the glue's shared parts
 *----------------------------------------------------------------------------
 * Internal to the glue: the class's entry points (usbaudio2.class.c), the
 * binding task (glue/uac_unit.c) and the settings store on Neptune's
 * prefs (glue/uac_store.c). What the windows also call is in usbaudio2.h.
 */

#include "common.h"

#include "usbaudio2.h"

/* Exec comes from the class base or the unit, as a local SysBase: a read of
   $4 crosses the Chip bus on Emu68. libInit() reads $4 once, to fill
   nh_SysBase; a binding task once, to find its unit */
#undef EXEC_BASE_NAME
#define EXEC_BASE_NAME SysBase

/* The binding task's signals besides its ports' (design §10.2) */
#define UAC_CONTROL_SIGNAL   SIGBREAKF_CTRL_E   /* AHI set a control on an open pair (design §12.3) */
#define UAC_SETTINGS_SIGNAL  SIGBREAKF_CTRL_D   /* the settings changed (design §14.3) */
#define UAC_RESUME_SIGNAL    SIGBREAKF_CTRL_F   /* the device came back from suspend (design §10.5) */

/* glue/uac_unit.c */
void uacUnitTask(void);
void uacUnitList(struct UacUnit *unit, BOOL listed);

/* glue/uac_store.c */
void uacUnitSettings(struct Library *ps, const struct UacUnit *unit, struct UacDeviceSettings *settings);
void uacUnitValues(struct Library *ps, struct UacUnit *unit);
BOOL uacStoreFixes(struct Library *ps, const struct UacUnit *unit, ULONG forcedOn, ULONG forcedOff);
void uacStoreUnit(struct Library *ps, const struct UacUnit *unit);

#endif /* UAC_GLUE_H */
