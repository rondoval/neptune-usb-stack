#ifndef HCI_REQUESTS_H
#define HCI_REQUESTS_H
/*
 *----------------------------------------------------------------------------
 *                bthci: the stack's requests on a unit's task
 *----------------------------------------------------------------------------
 * The requests a unit's task holds for the stack (devices/hcitransport.h):
 * parked until they can be served, where AbortIO() may take them back,
 * and replied. Writes are copied into the send queues; reads are served
 * from the ring of received packets. The lowest layer of the task: it
 * knows nothing of USB.
 */

#include "bthci.h"

void hciReply(struct NepHciUnit *unit, struct IOStdReq *ioreq, LONG error);
void hciPark(struct NepHciUnit *unit, struct List *list, struct IOStdReq *ioreq);
struct IOStdReq *hciUnpark(struct NepHciUnit *unit, struct List *list);
void hciReplyAll(struct NepHciUnit *unit, LONG error);
void hciServeReads(struct NepHciUnit *unit);
BOOL hciWrite(struct NepHciUnit *unit, struct IOStdReq *ioreq);
void hciWaitingWrites(struct NepHciUnit *unit);

#endif /* HCI_REQUESTS_H */
