#ifndef CLS_FAILURES_H
#define CLS_FAILURES_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: failed transfers in a row
 *----------------------------------------------------------------------------
 * Pure. A class gives a device up after so many failed reads in a row. A read
 * that worked ends the row, and so does a pause: a read waits on the bus for
 * as long as the device has nothing to say, so one that failed only after a
 * while says that the device answered until then. An idle mouse would
 * otherwise add up the failures of a whole day. Generic: no class type
 * appears here.
 */

#include <exec/types.h>

/* A row of failures; cleared memory is an empty one */
struct ClsFailures
{
    ULONG cfl_Count;    /* failures in the row */
    ULONG cfl_Last;     /* the second the newest of them came in */
};

void clsFailuresClear(struct ClsFailures *failures);
ULONG clsFailuresAdd(struct ClsFailures *failures, ULONG second, ULONG pause);

#endif /* CLS_FAILURES_H */
