#ifndef HCI_UNIT_H
#define HCI_UNIT_H
/*
 *----------------------------------------------------------------------------
 *                          bthci: a binding's task
 *----------------------------------------------------------------------------
 * One task per bound controller: it finds the HCI interface's endpoints and
 * makes the pipes, lists the unit for the stacks, and serves it until the
 * binding is released: each pass takes the pipes that came back, the
 * requests that arrived (dispatched here: reads and writes to the request
 * layer, a flush to the pipes), the writes that waited, and the reads the
 * ring can serve. Then it takes the unit down. The device and the class
 * reach a unit through hciUnitPoke() and hciUnitFree().
 */

#include "bthci.h"

void hciUnitFree(struct NepHciUnit *unit);
void hciUnitPoke(struct NepHciUnit *unit);
void hciUnitTask(void);

#endif /* HCI_UNIT_H */
