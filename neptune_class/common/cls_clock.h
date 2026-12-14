#ifndef CLS_CLOCK_H
#define CLS_CLOCK_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: the time of day, in seconds
 *----------------------------------------------------------------------------
 * timer.device opened for its library call GetSysTime() only: the request is
 * never sent, so it has no port and takes no signal. Generic: no class type
 * appears here.
 */

#include <exec/types.h>
#include <devices/timer.h>

struct ExecBase;

/* The clock; cleared memory is one that isn't open */
struct ClsClock
{
    struct timerequest cck_Request;     /* holds timer.device open; io_Device NULL: not open */
};

void clsClockOpen(struct ClsClock *clock, struct ExecBase *sysBase);
void clsClockClose(struct ClsClock *clock, struct ExecBase *sysBase);
ULONG clsClockSeconds(const struct ClsClock *clock);

#endif /* CLS_CLOCK_H */
