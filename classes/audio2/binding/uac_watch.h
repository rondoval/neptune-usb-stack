#ifndef UAC_WATCH_H
#define UAC_WATCH_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the Status page's commands
 *----------------------------------------------------------------------------
 * Ports (design §14.6): UACCMD_STATUS copies what the device and the class
 * are doing into a snapshot, without a USB request; UACCMD_WATCH turns the
 * poll of the jack and signal rows on and off; while it is on, the glue's
 * timer calls uacBindingPoll() once a second.
 * Internal to the binding.
 */

#include "binding/uac_binding.h"

LONG uacCommandStatus(struct UacBinding *binding, struct UacCommand *command);
LONG uacCommandWatch(struct UacBinding *binding, struct UacCommand *command);

#endif /* UAC_WATCH_H */
