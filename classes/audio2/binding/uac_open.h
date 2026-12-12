#ifndef UAC_OPEN_H
#define UAC_OPEN_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the pair commands
 *----------------------------------------------------------------------------
 * Ports (design §8.5, §11.3): the binding task's OPEN, START, STOP and CLOSE
 * of a mode's pair, and the close a release does for a program that is
 * gone. Internal to the binding.
 */

#include "binding/uac_binding.h"

LONG uacCommandOpen(struct UacBinding *binding, struct UacCommand *command);
LONG uacCommandStart(struct UacBinding *binding, struct UacCommand *command);
LONG uacCommandStop(struct UacBinding *binding, struct UacCommand *command);
LONG uacCommandClose(struct UacBinding *binding, struct UacCommand *command);
void uacClosePair(struct UacBinding *binding, ULONG index);

#endif /* UAC_OPEN_H */
