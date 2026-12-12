#ifndef HCI_PIPES_H
#define HCI_PIPES_H
/*
 *----------------------------------------------------------------------------
 *                    bthci: the USB side of a unit's task
 *----------------------------------------------------------------------------
 * The four pipes of a unit: the IN pipes are kept armed while the unit is
 * open, and what they bring is put together into packets (hci_frame.c)
 * for the ring (hci_ring.c); the send queues go out on the default control
 * pipe (commands) and the bulk OUT pipe (ACL data). Every completion arms
 * its pipe again, errors included; after too many failures in a row the
 * controller is given up, and is gone: the requests waiting fail.
 */

#include "bthci.h"

void hciGone(struct NepHciUnit *unit);
void hciSendNext(struct NepHciUnit *unit, struct HciSendQueue *queue);
void hciPipesBack(struct NepHciUnit *unit);
void hciStopPipe(struct NepHciUnit *unit, APTR pipe, BOOL *busy);
void hciStopReception(struct NepHciUnit *unit);
void hciArm(struct NepHciUnit *unit);

#endif /* HCI_PIPES_H */
