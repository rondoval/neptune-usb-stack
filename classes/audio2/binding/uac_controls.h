#ifndef UAC_CONTROLS_H
#define UAC_CONTROLS_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the control commands
 *----------------------------------------------------------------------------
 * Ports (design §12.4, §14.5, §14.7): the binding task's control commands
 * for the device window - list, set, wait, name, bands - and the status
 * events that change the control cache: a control's CUR, a connector.
 * Internal to the binding.
 */

#include "binding/uac_binding.h"

LONG uacCommandList(struct UacBinding *binding, struct UacCommand *command);
LONG uacCommandSet(struct UacBinding *binding, struct UacCommand *command);
LONG uacCommandWait(struct UacBinding *binding, struct UacCommand *command);
LONG uacCommandName(struct UacBinding *binding, struct UacCommand *command);
LONG uacCommandBands(struct UacBinding *binding, struct UacCommand *command);
void uacStatusControl(struct UacBinding *binding, const struct UacEvent *event);
LONG uacBindValues(APTR context);

#endif /* UAC_CONTROLS_H */
