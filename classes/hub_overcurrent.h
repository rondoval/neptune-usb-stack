/* hub_overcurrent.h - when a port of hub.usbclass or hubss.usbclass gets power back after an
 * over-current, which of its over-currents the log hears of, the timer that brings the power back,
 * and the event that tells the rest of the stack.
 *
 * Included after the class header, <proto/neptune.h> and <proto/timer.h>: the timer part calls exec
 * and timer.device, the event neptune.library. NHOC_POLICY_ONLY leaves both out (the host test).
 * The classes read the status, switch the power and log.
 *
 * Over-current switches a port off (USB 2.0 11.12.5, USB 3.2 10.13.5); the port gets power back
 * once the over-current ends. A device that draws too much as soon as it has power trips the port
 * again at once, and a port powered again at every end would flap for good, with a line in the
 * log each time: a USB SSD on a Raspberry Pi 5 does every 1.5 s. So a trip within NHOC_WINDOW_S
 * of the power coming back belongs to the trip before it: it is not logged, and it doubles the
 * wait before the power comes back, from NHOC_FIRST_WAIT_S up to NHOC_LONGEST_WAIT_S. A run of such
 * trips gets two lines: its first trip, and the one that brings the wait to the longest. A trip
 * later than that starts a new run.
 *
 * Times are E-clock ticks (timer.device ReadEClock()), which run on when the clock is set;
 * ticks_ps is their rate.
 */
#ifndef NEPTUNE_HUB_OVERCURRENT_H
#define NEPTUNE_HUB_OVERCURRENT_H

#define NHOC_WINDOW_S       10  /* a trip this soon after power came back continues the run */
#define NHOC_FIRST_WAIT_S   1   /* the wait after the first trip that continues a run */
#define NHOC_LONGEST_WAIT_S 60  /* the waits double up to this */

/* where a port (or a hub, for its own over-current) is */
#define NHOC_IDLE   0   /* no run: never tripped, or long enough ago */
#define NHOC_OFF    1   /* tripped: off until the over-current ends */
#define NHOC_DUE    2   /* the over-current ended: power comes back at nho_DueAt */
#define NHOC_ON     3   /* powered again at nho_PoweredAt; the run is open for NHOC_WINDOW_S */

/* what nHocTrip() asks the class to log */
#define NHOC_QUIET          0   /* nothing */
#define NHOC_LOG_TRIP       1   /* the first trip of a run */
#define NHOC_LOG_REPEATS    2   /* the trips keep coming: from now on the longest wait */

struct NepHubOc
{
    unsigned long long nho_PoweredAt;   /* when the power came back (NHOC_ON) */
    unsigned long long nho_DueAt;       /* when the power is to come back (NHOC_DUE) */
    UWORD               nho_WaitS;      /* the wait before the power comes back, in seconds */
    UBYTE               nho_State;      /* NHOC_IDLE ... NHOC_ON */
    UBYTE               nho_Repeats;    /* the run's NHOC_LOG_REPEATS line is in the log */
};

/**
 * nHocTrip() - Note an over-current reported at a port, or at the hub.
 * @oc: the port's state
 * @now: the E-clock
 * @ticks_ps: E-clock ticks per second
 *
 * Another report while the port is off belongs to the same trip. A trip within NHOC_WINDOW_S of
 * the power coming back continues the run and doubles the wait; a later one starts a new run,
 * which powers the port again at once.
 *
 * Return: NHOC_LOG_TRIP or NHOC_LOG_REPEATS when the trip is to be logged, else NHOC_QUIET.
 */
static inline UBYTE nHocTrip(struct NepHubOc *oc, unsigned long long now, ULONG ticks_ps)
{
    if((oc->nho_State == NHOC_ON) &&
       (now - oc->nho_PoweredAt >= (unsigned long long) NHOC_WINDOW_S * ticks_ps))
    {
        oc->nho_State = NHOC_IDLE;
    }
    switch(oc->nho_State)
    {
        case NHOC_IDLE:
            oc->nho_State = NHOC_OFF;
            oc->nho_WaitS = 0;
            oc->nho_Repeats = FALSE;
            return NHOC_LOG_TRIP;

        case NHOC_ON:
            oc->nho_State = NHOC_OFF;
            if(!oc->nho_WaitS)
            {
                oc->nho_WaitS = NHOC_FIRST_WAIT_S;
            }
            else if(oc->nho_WaitS < NHOC_LONGEST_WAIT_S)
            {
                oc->nho_WaitS = (oc->nho_WaitS * 2 < NHOC_LONGEST_WAIT_S) ?
                                oc->nho_WaitS * 2 : NHOC_LONGEST_WAIT_S;
            }
            if((oc->nho_WaitS == NHOC_LONGEST_WAIT_S) && !oc->nho_Repeats)
            {
                oc->nho_Repeats = TRUE;
                return NHOC_LOG_REPEATS;
            }
            return NHOC_QUIET;

        default:    /* NHOC_OFF, NHOC_DUE: the port is off, the same trip */
            return NHOC_QUIET;
    }
}

/**
 * nHocEnded() - Note that a port, or the hub, no longer reports over-current.
 * @oc: the port's state
 * @now: the E-clock
 * @ticks_ps: E-clock ticks per second
 *
 * After a trip the power comes back at once or after the run's wait (nho_DueAt). A port that
 * reports none of its own (another port's over-current took its power) gets it back at once.
 *
 * Return: TRUE when the class is to power it now, FALSE when at nho_DueAt.
 */
static inline BOOL nHocEnded(struct NepHubOc *oc, unsigned long long now, ULONG ticks_ps)
{
    switch(oc->nho_State)
    {
        case NHOC_OFF:
            if(!oc->nho_WaitS)
            {
                return TRUE;
            }
            oc->nho_DueAt = now + (unsigned long long) oc->nho_WaitS * ticks_ps;
            oc->nho_State = NHOC_DUE;
            return FALSE;

        case NHOC_DUE:
            return FALSE;

        default:    /* NHOC_IDLE, NHOC_ON */
            return TRUE;
    }
}

/**
 * nHocHeld() - Note that a port due for power reports over-current again.
 * @oc: the port's state
 *
 * It stays off until the over-current ends, then waits its turn again.
 */
static inline void nHocHeld(struct NepHubOc *oc)
{
    oc->nho_State = NHOC_OFF;
}

/**
 * nHocPowered() - Note that a port, or the hub's ports, have power again.
 * @oc: the port's state
 * @now: the E-clock
 *
 * Opens the window in which a trip continues the run. A port outside a run stays outside.
 */
static inline void nHocPowered(struct NepHubOc *oc, unsigned long long now)
{
    if(oc->nho_State != NHOC_IDLE)
    {
        oc->nho_State = NHOC_ON;
        oc->nho_PoweredAt = now;
    }
}

/**
 * nHocIsDue() - Whether a port's power is to come back now.
 * @oc: the port's state
 * @now: the E-clock
 *
 * Return: TRUE when the port waits for its power and its time has come.
 */
static inline BOOL nHocIsDue(const struct NepHubOc *oc, unsigned long long now)
{
    return (oc->nho_State == NHOC_DUE) && (now >= oc->nho_DueAt);
}

/**
 * nHocNextDue() - The earliest time a port's power is to come back.
 * @ocs: the states, @count of them
 * @count: how many
 * @when: set to that time when there is one
 *
 * Return: TRUE when some port waits for its power.
 */
static inline BOOL nHocNextDue(const struct NepHubOc *ocs, UWORD count, unsigned long long *when)
{
    BOOL any = FALSE;
    UWORD num;

    for(num = 0; num < count; num++)
    {
        if((ocs[num].nho_State == NHOC_DUE) && (!any || (ocs[num].nho_DueAt < *when)))
        {
            *when = ocs[num].nho_DueAt;
            any = TRUE;
        }
    }
    return any;
}

#ifndef NHOC_POLICY_ONLY

/* A hub's over-current states and their timer, made at its first over-current (nHocSetup()) */
struct NepHubOcSet
{
    struct MsgPort     *nhs_TimerPort;  /* reply port of nhs_TimerIO: the hub task's */
    struct timerequest *nhs_TimerIO;    /* times the ports that wait for their power */
    ULONG               nhs_TicksPS;    /* E-clock ticks per second */
    UWORD               nhs_Count;      /* states in nhs_Oc: the hub's and one per port */
    BOOL                nhs_TimerSent;  /* nhs_TimerIO is out */
    struct NepHubOc     nhs_Oc[];       /* [0] the hub's, [n] port n's */
};

/**
 * nHocSetup() - Make a hub's over-current states and their timer, once.
 * @setp: where the hub keeps them; NULL until the first call
 * @numports: the hub's ports
 *
 * Runs in the hub task: the timer's reply port signals the task that makes it.
 *
 * Return: the set, or NULL without memory or timer.device; the hub then powers its ports again at
 * once and logs every trip.
 */
static inline struct NepHubOcSet *nHocSetup(struct NepHubOcSet **setp, UWORD numports)
{
    struct NepHubOcSet *set = *setp;
    struct Device *TimerBase;
    struct EClockVal ev;

    if(set)
    {
        return set;
    }
    if(!(set = AllocVec(sizeof(struct NepHubOcSet) + (numports + 1) * sizeof(struct NepHubOc),
                        MEMF_PUBLIC|MEMF_CLEAR)))
    {
        return NULL;
    }
    set->nhs_Count = numports + 1;
    if((set->nhs_TimerPort = CreateMsgPort()))
    {
        if((set->nhs_TimerIO = (struct timerequest *) CreateIORequest(set->nhs_TimerPort,
                                                                      sizeof(struct timerequest))))
        {
            if(!OpenDevice((STRPTR) TIMERNAME, UNIT_MICROHZ, (struct IORequest *) set->nhs_TimerIO,
                           0))
            {
                TimerBase = set->nhs_TimerIO->tr_node.io_Device;
                set->nhs_TicksPS = ReadEClock(&ev);
                *setp = set;
                return set;
            }
            DeleteIORequest((struct IORequest *) set->nhs_TimerIO);
        }
        DeleteMsgPort(set->nhs_TimerPort);
    }
    FreeVec(set);
    return NULL;
}

/**
 * nHocFree() - Free what nHocSetup() made, the timer taken back first.
 * @setp: where the hub keeps it; NULL after
 */
static inline void nHocFree(struct NepHubOcSet **setp)
{
    struct NepHubOcSet *set = *setp;

    if(!set)
    {
        return;
    }
    if(set->nhs_TimerSent)
    {
        AbortIO((struct IORequest *) set->nhs_TimerIO);
        WaitIO((struct IORequest *) set->nhs_TimerIO);
    }
    CloseDevice((struct IORequest *) set->nhs_TimerIO);
    DeleteIORequest((struct IORequest *) set->nhs_TimerIO);
    DeleteMsgPort(set->nhs_TimerPort);
    FreeVec(set);
    *setp = NULL;
}

/**
 * nHocNow() - The E-clock, the states' time.
 * @set: the hub's set
 *
 * Return: the E-clock's 64-bit count.
 */
static inline unsigned long long nHocNow(struct NepHubOcSet *set)
{
    struct Device *TimerBase = set->nhs_TimerIO->tr_node.io_Device;
    struct EClockVal ev;

    ReadEClock(&ev);
    return ((unsigned long long) ev.ev_hi << 32) | ev.ev_lo;
}

/**
 * nHocArm() - Set the timer for the next port whose power is due.
 * @set: the hub's set
 *
 * A timer that runs is taken back first: the new wait may end before the one it runs for. Waits
 * are at most NHOC_LONGEST_WAIT_S, so they fit 32 bits of E-clock ticks; they are rounded up to
 * the next millisecond, as a timer back too early finds no port due and sets itself again.
 */
static inline void nHocArm(struct NepHubOcSet *set)
{
    unsigned long long when, now;
    ULONG ticks, ms;

    if(set->nhs_TimerSent)
    {
        AbortIO((struct IORequest *) set->nhs_TimerIO);
        WaitIO((struct IORequest *) set->nhs_TimerIO);
        set->nhs_TimerSent = FALSE;
    }
    if(!nHocNextDue(set->nhs_Oc, set->nhs_Count, &when))
    {
        return;
    }
    now = nHocNow(set);
    ticks = (when > now) ? (ULONG) (when - now) : 0;
    ms = (ticks % set->nhs_TicksPS) / (set->nhs_TicksPS / 1000) + 1;
    set->nhs_TimerIO->tr_node.io_Command = TR_ADDREQUEST;
    set->nhs_TimerIO->tr_time.tv_secs = ticks / set->nhs_TicksPS + ms / 1000;
    set->nhs_TimerIO->tr_time.tv_micro = (ms % 1000) * 1000;
    SendIO((struct IORequest *) set->nhs_TimerIO);
    set->nhs_TimerSent = TRUE;
}

/**
 * nHocTimerSig() - The signal of the timer, for the hub task's Wait().
 * @set: the hub's set, or NULL before its first over-current
 *
 * Return: the signal mask, 0 without a set.
 */
static inline ULONG nHocTimerSig(const struct NepHubOcSet *set)
{
    return set ? (1UL << set->nhs_TimerPort->mp_SigBit) : 0;
}

/**
 * nHocTimerBack() - Take the timer back once it has run out.
 * @set: the hub's set, or NULL before its first over-current
 *
 * Return: TRUE when it had run out: some port's power may be due.
 */
static inline BOOL nHocTimerBack(struct NepHubOcSet *set)
{
    if(!(set && set->nhs_TimerSent && CheckIO((struct IORequest *) set->nhs_TimerIO)))
    {
        return FALSE;
    }
    WaitIO((struct IORequest *) set->nhs_TimerIO);
    set->nhs_TimerSent = FALSE;
    return TRUE;
}

/**
 * nHocSendEvent() - Tell the stack's event handlers of an over-current that goes into the log.
 * @ps: neptune.library
 * @hub: the hub
 * @port: the port, or 0 for the hub's own over-current
 * @pd: the device at the port, or NULL
 * @what: NHOC_LOG_TRIP or NHOC_LOG_REPEATS
 *
 * The device's name goes with the event: its port has no power, so the hub task may free it before
 * a handler looks.
 */
static inline void nHocSendEvent(struct Library *ps, struct PsdDevice *hub, UWORD port, struct PsdDevice *pd,
                                 UBYTE what)
{
    struct PsdOverCurrent poc;
    STRPTR devname = NULL;
    IPTR nopopup = FALSE;
    IPTR devclass = 0;

    if(pd)
    {
        psdGetAttrs(PGA_DEVICE, pd, DA_ProductName, &devname, DA_InhibitPopup, &nopopup,
                    DA_Class, &devclass, TAG_END);
    }
    if(devclass == HUB_CLASSCODE)
    {
        nopopup = FALSE; /* every hub has it set unless the user clears it */
    }
    poc.poc_Port = port;
    poc.poc_Flags = ((what == NHOC_LOG_REPEATS) ? POCF_REPEATS : 0) | (nopopup ? POCF_NOPOPUP : 0);
    psdSafeRawDoFmt(poc.poc_ProductName, sizeof(poc.poc_ProductName), (STRPTR) "%s", devname ? devname : (STRPTR) "");
    psdSendEvent(EHMB_OVERCURRENT, hub, &poc);
}

#endif /* NHOC_POLICY_ONLY */

#endif /* NEPTUNE_HUB_OVERCURRENT_H */
