#ifndef UAC_STREAM_INTERNAL_H
#define UAC_STREAM_INTERNAL_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the stream service's parts
 *----------------------------------------------------------------------------
 * Private to the stream service's files (design §8.5, §8.6); uac_stream.h
 * has the terms:
 *  - uac_stream.c: a pair's state machine and its sequence: open, start,
 *    stop and close, and its device let go;
 *  - uac_stream_plan.c: planning a pair, pure: its plans, and the engine's
 *    setup from them;
 *  - uac_stream_open.c: the open's steps and their undos, and the tables of
 *    each open order;
 *  - uac_stream_run.c: the transport: the start's steps, the endpoints, the
 *    record half's own handlers, and the full re-setup;
 *  - uac_stream_supervisor.c: the supervisor.
 *
 * Each step's undo releases only what the pair holds (a domain, selected
 * alternates, handlers, memory), so the device steps can be undone and run
 * again by a re-setup, also after one that failed half-way, and close still
 * undoes the open in full.
 */

#include "common/cls_count.h"
#include "stream/uac_stream.h"

/* A step table and its count */
struct UacSteps
{
    const struct ClsStep *ust_Steps;    /* the steps, run forward and undone backward */
    ULONG ust_Count;                    /* how many */
};

#define UAC_STEPS(table) { table, CLS_COUNT(table) }

/* An open order (design §8.5): the open's steps, and the steps a re-setup
   undoes and runs again, those that talk to the device, in the open's order */
struct UacOpenTables
{
    struct UacSteps uot_Open;           /* the open's steps */
    struct UacSteps uot_Device;         /* the re-setup's */
};

/* uac_stream.c */
void uacStreamLog(const struct UacOpenPair *pair, ULONG level, const char *text);

/* uac_stream_open.c */
const struct UacOpenTables *uacOpenTables(const struct UacFunction *function);
BOOL uacOwnCapture(const struct UacOpenPair *pair);
void uacCloseHandlers(APTR context);

/* uac_stream_run.c */
const struct UacSteps *uacStartSteps(const struct UacFunction *function);
void uacStopEndpoints(APTR context);
LONG uacStreamResetup(struct UacOpenPair *pair);

#endif /* UAC_STREAM_INTERNAL_H */
