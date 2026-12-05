#ifndef UAC_BIND_H
#define UAC_BIND_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: bind and publish
 *----------------------------------------------------------------------------
 * Ports (design §10.4): uacBind() and uacPublish() (uac_binding.h) run the
 * step tables, uacUnbind() undoes them at the release's end. The binding's
 * memory, log and status listener, which its other files use too.
 * Internal to the binding.
 */

#include "binding/uac_binding.h"

APTR uacBindAlloc(struct UacBinding *binding, ULONG size);
APTR uacBindFree(struct UacBinding *binding, APTR memory);
void uacBindLog(struct UacBinding *binding, enum UacLogLevel level, const char *text, const char *name);
LONG uacBindStatus(APTR context);
void uacBindUnstatus(APTR context);
void uacUnbind(struct UacBinding *binding);

#endif /* UAC_BIND_H */
