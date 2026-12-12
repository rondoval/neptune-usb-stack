#ifndef UAC_STREAM_H
#define UAC_STREAM_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the stream service
 *----------------------------------------------------------------------------
 * Open, start, stop and close as step tables, and the supervisor (design
 * §8.5, §8.6); an open pair's state machine (design §17.2, pattern 6):
 * closed, open, running, running on the timer clock. Stop undoes start,
 * close undoes open.
 *
 * The terms, for a reader new to USB audio (the plan's are in uac_plan.h):
 *  - pair: what one AHI AllocAudio opens, a playback stream and, if the
 *    device has one on the same clock, a record half; a pair with no
 *    playback is record-only.
 *  - RT-ISO handler: neptune.library's real-time isochronous transfer on
 *    one endpoint. The HCD calls the engine's hooks from its interrupt to
 *    fill each OUT packet or take each IN packet (design §9.1).
 *  - the record half's own endpoint: its capture stream on an interface of
 *    its own; with implicit feedback the record half may instead be the
 *    partner, whose packets then both pace and carry the recording.
 *  - the mix context: the software interrupt that calls AHI to mix a pass.
 *    The OUT hook causes it (the USB clock); a record-only pair, and a pair
 *    whose device is gone, run it from a timer instead (the timer clock).
 *  - valid alternates: some devices say, at each rate, which alternates
 *    work at it (the quirk "valid alternates"), so the rate goes first.
 *  - full re-setup: some devices forget their alternate and rate when a
 *    stream stops (the quirk "full re-setup"); a restart then sends them
 *    again.
 *  - the supervisor: a device with a status endpoint says when a stream's
 *    active alternate or its clock's validity changed; the supervisor then
 *    checks whether a running pair lost its stream, and sets it up again.
 */

#include <libraries/ahi_sub.h>

#include "clock/uac_clock.h"
#include "common/cls_steps.h"
#include "engine/uac_engine.h"
#include "stream/uac_plan.h"

/* An open pair's states */
enum UacPairState : UBYTE
{
    UACR_CLOSED,        /* not open, or closed again */
    UACR_OPEN,          /* open: alternates selected, handlers had, nothing running */
    UACR_RUNNING,       /* started: the transport runs, on the USB clock (the timer's for a record-only pair) */
    UACR_TIMER,         /* running on the timer clock with no endpoints: unplugged, or the supervisor gave up */
    UACR_STATES
};

/* What moves a pair between its states */
enum UacPairEvent : UBYTE
{
    UACRE_OPEN,         /* AHI's AllocAudio */
    UACRE_START,        /* AHI's Start of a direction on an open pair */
    UACRE_STOP,         /* AHI's Stop of the last direction */
    UACRE_CLOSE,        /* AHI's FreeAudio */
    UACRE_UNPLUG,       /* the device went while the pair ran */
    UACRE_FAIL          /* the supervisor could not set a lost stream up again */
};

/* Which engine hooks an RT-ISO handler runs (design §9.1), set at open */
enum UacIsoKind : UBYTE
{
    UACI_OUT_NOMINAL,                /* a playback's data endpoint, by its pacing */
    UACI_OUT_EXPLICIT,               /* the same, paced by its feedback endpoint */
    UACI_OUT_IMPLICIT,               /* the same, paced by its partner */
    UACI_FEEDBACK,                   /* its feedback endpoint */
    UACI_PARTNER,                    /* the implicit partner's IN endpoint */
    UACI_CAPTURE,                    /* the record half's data endpoint */
    UACI_SYNCH,                      /* an adaptive record half's synch endpoint: the rate it is told */
    UACI_KINDS
};

extern const struct UacIsoEntries UacIsoKinds[UACI_KINDS];

/* What the stream service runs on: the binding gives it */
struct UacStreamServices
{
    struct UacClockCall usv_Clock;              /* the model, the codec and EP0 */
    const struct UacIsoOps *usv_Iso;            /* the device's isochronous endpoints */
    APTR usv_IsoContext;                        /* for usv_Iso's operations */
    const struct UacSystemOps *usv_System;      /* memory, the log, the mix context and the timer */
    APTR usv_SystemContext;                     /* for usv_System's operations */
    struct UacClockTable *usv_Clocks;           /* the clock table built at bind: the domains pairs open on */
};

/* The directions a pair runs are AHI's Start and Stop flags, AHISF_PLAY and AHISF_RECORD */
#define UAC_DIRECTIONS  (AHISF_PLAY | AHISF_RECORD)

/* What a pair is opened with */
struct UacOpenRequest
{
    const struct UacStreamIf *uor_Playback;     /* the pair's playback stream; NULL: record-only */
    const struct UacStreamIf *uor_Record;       /* its record half, or NULL */
    const struct UacMixOps *uor_Mix;            /* AHI's hooks, and their context */
    APTR uor_Audio;                             /* their context: AHI's audio control */

    ULONG uor_Rate;                             /* Hz: the domain's running rate, else the listed one nearest AHI's */
    ULONG uor_PassFrames;                       /* the longest pass */
    UBYTE uor_SampleBits;                       /* AHI's samples in the mix buffer: UAC_AHI_BITS_* */
    UBYTE uor_Slots;                            /* AHI's slots per frame: 1, 2 or 8 */
    BOOL uor_HiFi;                              /* TRUE for HiFi and 7.1 modes: the highest resolution */
    enum UacLatency uor_Latency;                /* the latency setting */
    UBYTE uor_Pad[3];                           /* padding: rounds the size up to a multiple of four bytes */
};

/* The streams a pair reads valid alternate settings of (design §8.2) */
enum UacValidHalf : UBYTE
{
    UACV_PAIR,                  /* the pair's own stream */
    UACV_RECORD,                /* its record half on another interface */
    UACV_HALVES
};

/* AHI's five hardware controls (design §11.5) */
enum UacAhiControl : UBYTE
{
    UAHC_OUTPUT_VOLUME,         /* AHIC_OutputVolume: the playback's level */
    UAHC_INPUT_GAIN,            /* AHIC_InputGain: the recording's level */
    UAHC_MONITOR_VOLUME,        /* AHIC_MonitorVolume: the input heard on the output */
    UAHC_INPUT,                 /* AHIC_Input: which input records */
    UAHC_OUTPUT,                /* AHIC_Output: which output plays */
    UAHC_CONTROLS
};

/* An open pair's controls as AHI sets them (design §12.3): a mailbox from
   AHI's HardwareControl to the binding task. HardwareControl may run in an
   interrupt, where no USB request can be sent, so it only posts the value:
   it writes it, then counts one more call for that control, then signals
   the task. The task, whenever it wakes, sends each control whose call count
   has moved since it last looked, at its latest value; calls in between
   collapse into one request. Each word has one writer, so no lock is needed:
   the value and the call count are HardwareControl's (and the task's at
   open, before AHI can call it), the applied count is the task's alone. */
struct UacPairControls
{
    LONG ucw_Value[UAHC_CONTROLS];      /* each control's latest value: a level as AHI's Fixed factor (0x10000
                                           is 1.0, unchanged), a choice as the index into AHI's list. AHI's
                                           queries are answered from it, without asking the device */
    ULONG ucw_Asked[UAHC_CONTROLS];     /* HardwareControl's calls for each control, counted; it wraps */
    ULONG ucw_Applied[UAHC_CONTROLS];   /* the call count the task last sent the value at: differing from
                                           ucw_Asked, a new value waits */
    APTR ucw_Task;                      /* the binding task, which sends the values */
    ULONG ucw_Signal;                   /* the signal mask that wakes it to send them */
};

/* What the supervisor did for a pair (design §8.6), for the dump */
struct UacSupervision
{
    ULONG usp_Checked;      /* status events about its interfaces or its clock while it ran */
    ULONG usp_Recovered;    /* of those, the ones that found its stream lost and set it up again */
    ULONG usp_Failed;       /* recoveries that failed: the pair went to the timer clock */
};

#define UAC_PAIR_HANDLERS 4  /* a pair's most RT-ISO handlers: data, feedback or partner, the record half's own
                                data and synch endpoints */

struct UacOpenTables;         /* uac_stream_internal.h: an open's steps and its re-setup's */
struct UacSteps;             /* uac_stream_internal.h: a step table and its count */

/* An open pair: its plans, its engine and what it holds (design §8.5) */
struct UacOpenPair
{
    /* what it runs on and was opened with */
    const struct UacStreamServices *uop_Services;   /* from the binding */
    struct UacOpenRequest uop_Request;          /* what it was opened with, copied */

    /* the plans, made by the open's plan step (uacStreamPlanPair()) */
    struct UacPlan uop_Plan;                    /* the playback's; its partner is the implicit one's */
    struct UacStreamAlt uop_Capture;            /* the record half's stream and alternate; NULL alternate: none */
    struct UacPlaySetup uop_Setup;              /* the engine's, from the plans; a start resets the engine from it */
    ULONG uop_Invalid[UACV_HALVES];             /* bit N: alternate N invalid at the rate, by UACV_* */
    ULONG uop_SynchPrefetch;                    /* the record half's synch endpoint's prefetch, its plan's */
    BOOL uop_RecordOnly;                        /* no playback stream: the plan is the record stream's */
    BOOL uop_Implicit;                          /* paced by the partner, which is open too */
    BOOL uop_SharedCapture;                     /* the partner's endpoint is the record half's */
    UBYTE uop_Pad1[2];                          /* padding: keeps uop_Tables long-aligned */

    /* the step tables, chosen at open, and how far each got */
    const struct UacOpenTables *uop_Tables;     /* the open's steps and the re-setup's */
    const struct UacSteps *uop_Start;           /* the start's steps */
    ULONG uop_OpenDone;                         /* open steps done */
    ULONG uop_StartDone;                        /* start steps done */
    BOOL uop_Restart;                           /* stopped since the open, or a re-setup failed: a full re-setup
                                                   runs at the next start */
    UBYTE uop_Pad2[2];                          /* padding: keeps uop_Domain long-aligned */

    /* what it holds, each released by its step's undo */
    struct UacDomain *uop_Domain;               /* the clock domain it holds open; NULL when it holds none */
    UBYTE *uop_Block;                           /* the engine's memory, in Fast RAM */
    APTR uop_Interrupt;                         /* the mix context */
    APTR uop_Timer;                             /* the timer clock's timer */
    APTR uop_Handlers[UAC_PAIR_HANDLERS];       /* its RT-ISO handlers, in start order */
    ULONG uop_HandlerCount;                     /* how many uop_Handlers holds */
    APTR uop_CaptureHandler;                    /* the record half's own endpoint's, among them; NULL: none */
    APTR uop_SynchHandler;                      /* its synch endpoint's, if it is adaptive with one; NULL: none.
                                                   Both run only while their data is kept */
    BOOL uop_Selected;                          /* its alternates are selected: close sends alternate 0 */
    UBYTE uop_Pad3[2];                          /* padding: keeps uop_Play long-aligned */

    /* the engine, set up from the plans */
    struct UacPlayback uop_Play;                /* the hooks' h_Data, the mix context's data */
    struct UacRoute uop_Route[UAC_MAX_CHANNELS];    /* the output's route table */

    /* its state while open */
    struct UacSupervision uop_Supervision;      /* what the supervisor did, for the dump */
    enum UacPairState uop_State;                /* the pair machine's state */
    UBYTE uop_Directions;                       /* AHISF_PLAY, AHISF_RECORD: what runs while the pair is running */
    BOOL uop_CaptureRuns;                       /* the record half's own handlers are started: its data is kept */
    BOOL uop_Gone;                              /* let go at the release: its handlers freed, no EP0 at close */
    BOOL uop_GaveUp;                            /* the supervisor gave its stream up: no re-setup, the timer clock */

    /* AHI's hardware controls, for the binding task to apply */
    struct UacPairControls uop_Controls;        /* the mailbox from HardwareControl */
};

extern const struct ClsTransition UacPairMachine[];
extern const ULONG UacPairMachineSize;

void uacStreamPlaySetup(const struct UacPlan *play, const struct UacAlt *partner, ULONG quirkBits, ULONG passFrames,
                        ULONG mixFrameBytes, struct UacPlaySetup *setup);
void uacStreamCaptureSetup(const struct UacAlt *alt, ULONG passFrames, struct UacCaptureSetup *setup);
LONG uacStreamPlanPair(struct UacOpenPair *pair, const struct UacFunction *function);
LONG uacStreamOpen(struct UacOpenPair *pair, const struct UacStreamServices *services,
                   const struct UacOpenRequest *request);
void uacStreamPass(struct UacOpenPair *pair, ULONG playerFreq);
LONG uacStreamStart(struct UacOpenPair *pair, ULONG playerFreq, ULONG directions);
void uacStreamStop(struct UacOpenPair *pair, ULONG directions);
LONG uacStreamCapture(struct UacOpenPair *pair);
BOOL uacStreamDrifts(const struct UacOpenPair *pair);
void uacStreamSupervise(struct UacOpenPair *pair, const struct UacEvent *event);
void uacStreamGone(struct UacOpenPair *pair);
void uacStreamClose(struct UacOpenPair *pair);

#endif /* UAC_STREAM_H */
