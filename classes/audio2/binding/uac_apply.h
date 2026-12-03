#ifndef UAC_APPLY_H
#define UAC_APPLY_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: AHI's controls on the device
 *----------------------------------------------------------------------------
 * Ports (design §11.5, §12.3), called on the binding task:
 *  - uacApplyOpen(): an opening pair's controls set up, and the values AHI's
 *    queries answer read from the device;
 *  - uacApplyPending(): AHI's five values put on the device as AHI sets them
 *    on an open pair: each level on the controls the port map listed for it,
 *    with its mute at level 0; the output choice through the route table or
 *    the branch mutes; the input choice through a selector pin or the
 *    channels recorded;
 *  - uacLevelRanges(): the levels' dB ranges for AHI's attributes (design
 *    §11.4).
 */

#include "binding/uac_binding.h"
#include "portmap/uac_attr.h"

void uacLevelRanges(const struct UacBinding *binding, ULONG mode, struct UacLevelRange *ranges);
void uacApplyOpen(struct UacBinding *binding, ULONG pair);
void uacApplyPending(struct UacBinding *binding);

#endif /* UAC_APPLY_H */
