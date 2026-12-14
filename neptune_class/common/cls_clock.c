/*
 *----------------------------------------------------------------------------
 *              class blocks: the time of day, in seconds
 *----------------------------------------------------------------------------
 * Amiga. See cls_clock.h.
 */

#include <exec/execbase.h>
#include <devices/timer.h>

#define EXEC_BASE_NAME SysBase

#include <proto/exec.h>
#include <proto/timer.h>

#include "common/cls_clock.h"

/**
 * clsClockOpen() - Open timer.device for its clock.
 * @clock: the clock, cleared. Without the device it stays at second 0.
 * @sysBase: exec.
 */
void clsClockOpen(struct ClsClock *clock, struct ExecBase *sysBase)
{
    struct ExecBase *SysBase = sysBase;
    struct IORequest *request = &clock->cck_Request.tr_node;

    request->io_Message.mn_Length = sizeof(clock->cck_Request);
    if(OpenDevice((STRPTR) TIMERNAME, UNIT_VBLANK, request, 0))
    {
        request->io_Device = NULL;
    }
}

/**
 * clsClockClose() - Close it again.
 * @clock: the clock; one that isn't open is left alone.
 * @sysBase: exec.
 */
void clsClockClose(struct ClsClock *clock, struct ExecBase *sysBase)
{
    struct ExecBase *SysBase = sysBase;

    if(clock->cck_Request.tr_node.io_Device)
    {
        CloseDevice(&clock->cck_Request.tr_node);
        clock->cck_Request.tr_node.io_Device = NULL;
    }
}

/**
 * clsClockSeconds() - Read the clock.
 * @clock: the clock.
 *
 * Return: the system time's seconds; 0 when the clock isn't open.
 */
ULONG clsClockSeconds(const struct ClsClock *clock)
{
    struct Device *TimerBase = clock->cck_Request.tr_node.io_Device;
    struct timeval now;

    if(!TimerBase)
    {
        return 0;
    }
    GetSysTime(&now);
    return now.tv_secs;
}
