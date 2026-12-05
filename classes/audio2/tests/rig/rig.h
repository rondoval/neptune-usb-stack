#ifndef RIG_H
#define RIG_H
/*
 *----------------------------------------------------------------------------
 *              USBAudio2Test: the hardware suite's rig
 *----------------------------------------------------------------------------
 * An Amiga CLI the hardware tiers run through amimcp (test-strategy §9):
 * one command per call, its result as "key=value" lines after "format=1",
 * then PASS or FAIL. The host reads those lines; the return code says why a
 * call failed. Built with the class, never shipped.
 *
 *   USBAudio2Test.c  the commands, what each needs open, the output, the
 *                    time and the waits
 *   rig_class.c      the class: LOAD, UNLOAD, DUMP, FIXES, WINDOW, and its
 *                    private methods (usbaudio2.h)
 *   rig_play.c       AHI: MODES, PLAY, CONTROL, OPENS, HELD
 *   rig_record.c     AHI recording: RECORD, DUPLEX
 *   rig_signal.c     the test signals the loopback tier judges on the host
 *   rig_device.c     the device: UNPLUG, CYCLE, REPLUG, SUSPEND, POPUPS
 *
 * A command's arguments come from its own ReadArgs template, which fills
 * one LONG slot per item. Each command reads them through a struct of its
 * own, one field per slot in the template's order: a number (/N) is a
 * LONG * (NULL when left out), a text a const char * (NULL when left out),
 * a switch (/S) a LONG, TRUE or FALSE.
 */

#include <exec/types.h>
#include <dos/dos.h>

/* The return codes, and the result line: PASS for RIG_PASS, FAIL for the rest */
#define RIG_PASS         RETURN_OK          /* the command did what it checks */
#define RIG_FAIL         RETURN_WARN        /* a self-check failed */
#define RIG_ENVIRONMENT  RETURN_ERROR       /* not there: Neptune, the class, AHI, the unit */
#define RIG_USAGE        RETURN_FAIL        /* the arguments don't read */

#define RIG_CLASS        "usbaudio2.usbclass"   /* the class under test */
#define RIG_ARGUMENTS    9                  /* the slots rigRun() reads: the longest template's (DUPLEX's) */
#define RIG_TICKS        50                 /* DOS ticks a second */
#define RIG_POLL         5                  /* ticks between a wait's questions */
#define RIG_RATE         48000              /* the mix rate, Hz, when RATE is left out */
#define RIG_SECONDS      10                 /* how long PLAY and RECORD run when SECONDS is left out */
#define RIG_TONE         1000               /* the tone, Hz, when TONE is left out */
#define RIG_UNPLUG_WAIT  60                 /* s a unit may take to go, and as long to come back */

/* AHI's volumes and pans, Fixed 16.16 */
#define RIG_HALF_VOLUME  0x8000             /* half volume: a tone's, which keeps the analogue path clear */
#define RIG_FULL_VOLUME  0x10000            /* full volume */
#define RIG_LEFT         0                  /* the pan's left end */
#define RIG_CENTRE       0x8000             /* the pan's middle */
#define RIG_RIGHT        0x10000            /* the pan's right end */

/* A unit's state, as its dump shows it */
#define RIG_UNIT_NONE    0                  /* no such unit: not bound, or gone */
#define RIG_UNIT_READY   1                  /* bound */
#define RIG_UNIT_DYING   2                  /* its device went; the release waits for a program that holds a mode */

/* What a command needs open before it runs (its row's rc_Needs): rigRun() opens it, and without it the
   command ends with RIG_ENVIRONMENT before it starts */
#define RIGN_NEPTUNE     0x01               /* neptune.library */
#define RIGN_CLASS       0x02               /* usbaudio2.usbclass, in memory */
#define RIGN_AHI         0x04               /* ahi.device, for its low-level API */

/* What is open while a command runs: what its row asked for; the rest NULL */
struct RigOpen
{
    struct Library *ro_Neptune;         /* neptune.library */
    struct Library *ro_Class;           /* usbaudio2.usbclass */
    struct Library *ro_AHI;             /* ahi.device's base, for its low-level API */
    struct AHIRequest *ro_AHIRequest;   /* the request ahi.device was opened with */
};

/* A command's body: what is open, and its arguments' struct */
typedef LONG (*RigCommandRun)(const struct RigOpen *open, const void *arguments);

/* A command's arguments' struct may have no more slots than rigRun() reads */
#define RIG_ARGUMENTS_FIT(type) \
    _Static_assert(sizeof(type) <= RIG_ARGUMENTS * sizeof(LONG), #type " has more slots than rigRun() reads")

/* A question a wait asks each round: TRUE when what it waits for has come */
typedef BOOL (*RigQuestion)(const void *context);

/* The signals DUPLEX plays (test-strategy §9 loopback): each its sounds on channels of their own */
enum RigSignalKind : UBYTE
{
    RIGS_TONE,                  /* the tone, centred at half volume */
    RIGS_PAIR,                  /* the tone on the left, its partner on the right */
    RIGS_CLICK,                 /* a click a second, on the left */
    RIGS_LEVELS,                /* the tone on the left, AHI's output volume stepped */
    RIGS_COUNT                  /* how many; also "no such signal" */
};

#define RIG_SOUNDS       2                  /* the most sounds a signal plays */
#define RIG_LEVELS       5                  /* the steps of LEVELS */

/* What a signal plays */
struct RigSignal
{
    const char *rs_Name;        /* SIGNAL's word for it */
    ULONG rs_Sounds;            /* its sounds, and channels: one each */
    ULONG rs_Volume;            /* its channels' volume, Fixed */
    ULONG rs_Pan;               /* the first channel's pan, Fixed; a second one plays on the right */
};

extern const struct RigSignal RigSignals[RIGS_COUNT];
extern const ULONG RigLevels[RIG_LEVELS];

struct AHIAudioCtrl;

/* USBAudio2Test.c */
void rigNumber(const char *key, LONG value);
void rigText(const char *key, const char *value);
void rigIndexed(const char *prefix, ULONG index, LONG value);
LONG rigOptional(const LONG *number, LONG fallback);
ULONG rigTextNumber(const char *text, ULONG fallback);
ULONG rigModeArgument(const char *text);
ULONG rigTicksSince(const struct DateStamp *start);
LONG rigWaitFor(RigQuestion question, const void *context, ULONG ticks);

/* rig_class.c */
LONG rigLoad(const struct RigOpen *open, const void *arguments);
LONG rigUnload(const struct RigOpen *open, const void *arguments);
LONG rigDump(const struct RigOpen *open, const void *arguments);
LONG rigFixes(const struct RigOpen *open, const void *arguments);
LONG rigWindow(const struct RigOpen *open, const void *arguments);
LONG rigDumpWrite(struct Library *classBase, ULONG unit, ULONG flags, const char *name);
APTR rigUnitDevice(struct Library *ps, struct Library *classBase, ULONG unit);
LONG rigWaitState(struct Library *classBase, ULONG unit, LONG state, ULONG ticks);
LONG rigWaitBound(struct Library *classBase, ULONG unit, BOOL bound, ULONG ticks);
BOOL rigClassMode(ULONG id);
ULONG rigModeUnit(ULONG id);

/* rig_play.c */
LONG rigModes(const struct RigOpen *open, const void *arguments);
LONG rigPlay(const struct RigOpen *open, const void *arguments);
LONG rigControl(const struct RigOpen *open, const void *arguments);
LONG rigOpens(const struct RigOpen *open, const void *arguments);
LONG rigHeld(const struct RigOpen *open, const void *arguments);
ULONG rigMixRate(struct Library *AHIBase, struct AHIAudioCtrl *control, ULONG asked);

/* rig_record.c */
LONG rigRecord(const struct RigOpen *open, const void *arguments);
LONG rigDuplex(const struct RigOpen *open, const void *arguments);

/* rig_signal.c */
WORD *rigTone(ULONG rate, ULONG tone);
WORD *rigClick(ULONG rate);
ULONG rigPartner(ULONG tone);
ULONG rigSignalArgument(const char *argument);

/* rig_device.c */
LONG rigUnplug(const struct RigOpen *open, const void *arguments);
LONG rigCycle(const struct RigOpen *open, const void *arguments);
LONG rigForce(const struct RigOpen *open, const void *arguments);
LONG rigReplug(const struct RigOpen *open, const void *arguments);
LONG rigSuspend(const struct RigOpen *open, const void *arguments);
LONG rigPopups(const struct RigOpen *open, const void *arguments);

#endif /* RIG_H */
