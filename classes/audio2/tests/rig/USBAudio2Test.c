/*
 * USBAudio2Test - the hardware suite's rig for usbaudio2.usbclass
 * (test-strategy §9): one command per call, its result as key=value lines
 * after "format=1", then PASS or FAIL. This file reads the command and its
 * arguments and writes the result; rig.h lists the files the commands are in.
 *
 *     USBAudio2Test LOAD FILE=<path> [WAIT=<s>]   load the class from a file, offer it every
 *                                            unbound interface, wait for a unit (5 s); any
 *                                            class file loads, only this class has units
 *     USBAudio2Test UNLOAD [CLASS=<name>]    release its bindings, and expunge it; CLASS takes
 *                                            another class out the same way
 *     USBAudio2Test DUMP UNIT=<n> TO=<file> [DESCRIPTORS]   a unit's dump, into a file
 *     USBAudio2Test MODES                    AHI's modes with upper word 0x0ADC
 *     USBAudio2Test PLAY MODE=<AudioID> [RATE=<Hz>] [SECONDS=<n>] [TONE=<Hz>] [TO=<file>]
 *                       [PRIORITY=<n>] [CHURN]   a tone through AHI's low-level API; the class's
 *                                            dump is taken just before it stops; PRIORITY
 *                                            raises the rig while it plays; CHURN sets the
 *                                            channel's volume over and over meanwhile, each
 *                                            change bracketed by the driver's Disable and
 *                                            Enable (churned= the changes made)
 *     USBAudio2Test RECORD MODE=<AudioID> [RATE=<Hz>] [SECONDS=<n>] [INPUT=<n>] [FILE=<file>]
 *                       [TO=<file>]          a recording through AHI's low-level API, saved as
 *                                            raw 16-bit stereo (big-endian) to FILE; frames
 *                                            received against frames expected; the dump
 *     USBAudio2Test DUPLEX MODE=<AudioID> [RATE=<Hz>] [SECONDS=<n>] [TONE=<Hz>] [INPUT=<n>]
 *                       [FILE=<file>] [TO=<file>] [SIGNAL=TONE|PAIR|CLICK|LEVELS] [LATE=<s>]
 *                                            RECORD while a signal plays: the tone centred; the
 *                                            tone on the left and 5/4 of it on the right; a
 *                                            click a second on the left; the tone on the left
 *                                            with AHI's output volume stepped (stepN= the
 *                                            step's first recorded frame); LATE plays that long
 *                                            first, so the recording starts on a running stream
 *     USBAudio2Test CONTROL MODE=<AudioID> [VOLUME=<Fixed>] [GAIN=<Fixed>] [MONITOR=<Fixed>]
 *                       [INPUT=<n>] [OUTPUT=<n>] [TO=<file>]   AHI's five controls set and
 *                                            queried on a mode, then the class's dump
 *     USBAudio2Test FIXES UNIT=<n> [ON=<bits>] [OFF=<bits>]   store a unit's forced fixes
 *                                            (UACQ_* bits) for its device's next bind
 *     USBAudio2Test UNPLUG UNIT=<n> [WAIT=<s>]   power-cycle the unit's hub port: the device
 *                                            goes and comes back; reports how long each took
 *     USBAudio2Test CYCLE VENDOR=<id> PRODUCT=<id> [WAIT=<s>]   the same for the device with
 *                                            these IDs, whatever binds to it, this class
 *                                            loaded or not
 *     USBAudio2Test FORCE VENDOR=<id> PRODUCT=<id> [INTERFACE=<n>] [CLASS=<file name>]   set
 *                                            the forced binding of an interface of that device,
 *                                            or remove it; in memory, for its next class scan
 *     USBAudio2Test POPUPS [NEW=<n>] [GONE=<n>] [DEATH=<n>]   Neptune's device pop-up settings
 *                                            (PGCP_* for NEW), as they were, then set in
 *                                            memory as given
 *     USBAudio2Test SUSPEND UNIT=<n> [HOLD=<s>] [TO=<file>]   suspend the unit's device as
 *                                            Neptune's idle sweep would, resume it HOLD later,
 *                                            then the class's dump
 *     USBAudio2Test OPENS MODE=<AudioID> [RATE=<Hz>] [COUNT=<n>]   allocate a mode's audio and
 *                                            free it, COUNT times (100)
 *     USBAudio2Test REPLUG UNIT=<n> [WAIT=<s>]   wait for the unit to go and come back while
 *                                            the user unplugs and plugs the device in
 *     USBAudio2Test HELD MODE=<AudioID> UNIT=<n> [WAIT=<s>] [TO=<file>]   play until the user
 *                                            takes the device away, on into silence, dump, free
 *                                            the audio and wait for the device to come back
 *
 * RECORD and DUPLEX with FILE=NIL: count the frames and keep none.
 *
 * LOAD and UNLOAD let a round run a class from RAM: without touching
 * DEVS:USBClasses or rebooting. Each run writes begin and end markers to the
 * debug port, so the host can cut the serial log per call. Before a command
 * runs, rigRun() opens what its row in the command table needs: Neptune,
 * the class, ahi.device.
 *
 * Return codes: 0 PASS, 5 a self-check failed, 10 the environment is not
 * there (no Neptune, no class, no AHI), 20 the arguments don't read.
 */

#include <stdlib.h>
#include <string.h>

#include <dos/rdargs.h>
#include <devices/ahi.h>
#include <libraries/neptune.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/utility.h>

#include <neptune_version.h>

#include "debug.h"
#include "rig.h"

#define RIG_LINE             256                            /* a command's arguments, with the newline ReadArgs needs */
#define RIG_AHI_VERSION      4                              /* the ahi.device version the low-level API needs */
#define RIG_TICKS_PER_MINUTE (60 * RIG_TICKS)
#define RIG_TICKS_PER_DAY    (24 * 60 * RIG_TICKS_PER_MINUTE)

const char USBAudio2Test_version[] = NEP_VER("USBAudio2Test");

/* One command: its name, its own template, what it needs open and what runs it */
struct RigCommand
{
    const char *rc_Name;                /* the first word of the command line */
    const char *rc_Template;            /* ReadArgs' template for the rest of it */
    RigCommandRun rc_Run;               /* runs it; returns a RIG_* code */
    UBYTE rc_Needs;                     /* RIGN_* flags: what rigRun() opens for it */
};

static const struct RigCommand Commands[] =
{
    { "LOAD", "FILE/A,WAIT/N", rigLoad, RIGN_NEPTUNE },
    { "UNLOAD", "CLASS/K", rigUnload, RIGN_NEPTUNE },
    { "DUMP", "UNIT/N/A,TO/A,DESCRIPTORS/S", rigDump, RIGN_CLASS },
    { "MODES", "", rigModes, RIGN_AHI },
    { "PLAY", "MODE/A,RATE/N,SECONDS/N,TONE/N,TO/K,PRIORITY/N,CHURN/S", rigPlay, RIGN_AHI | RIGN_CLASS },
    { "FIXES", "UNIT/N/A,ON/K,OFF/K", rigFixes, RIGN_CLASS },
    { "WINDOW", "UNIT/N/A", rigWindow, RIGN_NEPTUNE | RIGN_CLASS },
    { "UNPLUG", "UNIT/N/A,WAIT/N", rigUnplug, RIGN_NEPTUNE | RIGN_CLASS },
    { "CYCLE", "VENDOR/A,PRODUCT/A,WAIT/N", rigCycle, RIGN_NEPTUNE },
    { "FORCE", "VENDOR/A,PRODUCT/A,INTERFACE/N,CLASS/K", rigForce, RIGN_NEPTUNE },
    { "POPUPS", "NEW/N,GONE/N,DEATH/N", rigPopups, RIGN_NEPTUNE },
    { "SUSPEND", "UNIT/N/A,HOLD/N,TO/K", rigSuspend, RIGN_NEPTUNE | RIGN_CLASS },
    { "OPENS", "MODE/A,RATE/N,COUNT/N", rigOpens, RIGN_AHI },
    { "REPLUG", "UNIT/N/A,WAIT/N", rigReplug, RIGN_CLASS },
    { "HELD", "MODE/A,UNIT/N/A,WAIT/N,TO/K", rigHeld, RIGN_AHI | RIGN_CLASS },
    { "CONTROL", "MODE/A,VOLUME/K,GAIN/K,MONITOR/K,INPUT/K,OUTPUT/K,TO/K", rigControl, RIGN_AHI | RIGN_CLASS },
    { "RECORD", "MODE/A,RATE/N,SECONDS/N,INPUT/N,FILE/K,TO/K", rigRecord, RIGN_AHI | RIGN_CLASS },
    { "DUPLEX", "MODE/A,RATE/N,SECONDS/N,TONE/N,INPUT/N,FILE/K,TO/K,SIGNAL/K,LATE/N", rigDuplex,
      RIGN_AHI | RIGN_CLASS },
};

#define RIG_COMMANDS (sizeof(Commands) / sizeof(Commands[0]))

/**
 * rigNumber() - Write a "key=value" line with a decimal value.
 * @key: the key.
 * @value: the value.
 */
void rigNumber(const char *key, LONG value)
{
    IPTR line[] = { (IPTR) key, (IPTR) value };

    VPrintf((STRPTR) "%s=%ld\n", line);
}

/**
 * rigText() - Write a "key=value" line with a text value.
 * @key: the key.
 * @value: the value.
 */
void rigText(const char *key, const char *value)
{
    IPTR line[] = { (IPTR) key, (IPTR) value };

    VPrintf((STRPTR) "%s=%s\n", line);
}

/**
 * rigIndexed() - Write a "key<n>=value" line with a decimal value.
 * @prefix: the key's start.
 * @index: its number.
 * @value: the value.
 */
void rigIndexed(const char *prefix, ULONG index, LONG value)
{
    IPTR line[] = { (IPTR) prefix, (IPTR) index, (IPTR) value };

    VPrintf((STRPTR) "%s%ld=%ld\n", line);
}

/**
 * rigMark() - Write a marker to the debug port.
 * @what: "begin" or "end".
 * @command: the command's name.
 */
static void rigMark(const char *what, const char *command)
{
#ifdef DEBUG
    nep_kprintf("USBAudio2Test %s %s\n", what, command);
#else
    (void) what;
    (void) command;
#endif
}

/**
 * rigOptional() - Read a number argument (/N) ReadArgs may have left out.
 * @number: its slot: the number, or NULL.
 * @fallback: what it is when left out.
 *
 * Return: its value, or @fallback.
 */
LONG rigOptional(const LONG *number, LONG fallback)
{
    return number ? *number : fallback;
}

/**
 * rigTextNumber() - Read a number given as text: decimal, or hex with 0x.
 * @text: the text, or NULL when left out.
 * @fallback: what it is when left out.
 *
 * Return: its value, or @fallback.
 */
ULONG rigTextNumber(const char *text, ULONG fallback)
{
    return text ? strtoul(text, NULL, 0) : fallback;
}

/**
 * rigModeArgument() - Read a MODE argument: an AudioID, hex with 0x.
 * @text: the argument, or NULL.
 *
 * Return: the AudioID, reported as "mode".
 */
ULONG rigModeArgument(const char *text)
{
    ULONG mode = rigTextNumber(text, 0);

    rigNumber("mode", (LONG) mode);
    return mode;
}

/**
 * rigTicksSince() - Give the ticks since a moment, by the DOS clock: a wait
 * that asks the class something each round measures real time this way, not
 * by its rounds.
 * @start: the moment.
 *
 * Return: ticks, 50 a second.
 */
ULONG rigTicksSince(const struct DateStamp *start)
{
    struct DateStamp now;

    DateStamp(&now);
    return (ULONG) ((now.ds_Days - start->ds_Days) * RIG_TICKS_PER_DAY +
                    (now.ds_Minute - start->ds_Minute) * RIG_TICKS_PER_MINUTE + (now.ds_Tick - start->ds_Tick));
}

/**
 * rigWaitFor() - Ask a question every RIG_POLL ticks, the first time at
 * once, until it answers TRUE or the time is up, measured by the DOS clock.
 * @question: the question.
 * @context: what it asks about.
 * @ticks: how long at most.
 *
 * Return: the ticks it took, or -1 when the time ran out.
 */
LONG rigWaitFor(RigQuestion question, const void *context, ULONG ticks)
{
    struct DateStamp start;

    DateStamp(&start);
    for(ULONG waited = 0; waited <= ticks; waited = rigTicksSince(&start))
    {
        if(question(context))
        {
            return (LONG) rigTicksSince(&start);
        }
        Delay(RIG_POLL);
    }
    return -1;
}

/**
 * rigOpenAhi() - Open ahi.device for its low-level API: no unit, and the
 * version the API needs.
 *
 * Return: the request it is open with, or NULL.
 */
static struct AHIRequest *rigOpenAhi(void)
{
    struct MsgPort *port = CreateMsgPort();
    struct AHIRequest *request = port ? (struct AHIRequest *) CreateIORequest(port, sizeof(*request)) : NULL;

    if(request)
    {
        request->ahir_Version = RIG_AHI_VERSION;
    }
    if(request && !OpenDevice((STRPTR) AHINAME, AHI_NO_UNIT, (struct IORequest *) request, 0))
    {
        return request;
    }
    DeleteIORequest((struct IORequest *) request);
    DeleteMsgPort(port);
    return NULL;
}

/**
 * rigCloseAhi() - Close ahi.device and free its request and port.
 * @request: the request it is open with, or NULL.
 */
static void rigCloseAhi(struct AHIRequest *request)
{
    if(request)
    {
        struct MsgPort *port = request->ahir_Std.io_Message.mn_ReplyPort;

        CloseDevice((struct IORequest *) request);
        DeleteIORequest((struct IORequest *) request);
        DeleteMsgPort(port);
    }
}

/**
 * rigOpenNeeds() - Open what a command needs.
 * @needs: RIGN_* flags.
 * @open: filled with what opened, for the command and rigCloseNeeds().
 *
 * Return: TRUE when all of it opened.
 */
static BOOL rigOpenNeeds(UBYTE needs, struct RigOpen *open)
{
    BOOL opened = TRUE;

    if(needs & RIGN_NEPTUNE)
    {
        open->ro_Neptune = OpenLibrary((STRPTR) NEPTUNENAME, NEPTUNE_LIB_MIN_VERSION);
        opened = opened && open->ro_Neptune;
    }
    if(needs & RIGN_CLASS)
    {
        open->ro_Class = OpenLibrary((STRPTR) RIG_CLASS, 0);
        opened = opened && open->ro_Class;
    }
    if(needs & RIGN_AHI)
    {
        open->ro_AHIRequest = rigOpenAhi();
        open->ro_AHI = open->ro_AHIRequest ? (struct Library *) open->ro_AHIRequest->ahir_Std.io_Device : NULL;
        opened = opened && open->ro_AHI;
    }
    return opened;
}

/**
 * rigCloseNeeds() - Close what rigOpenNeeds() opened.
 * @open: what opened.
 */
static void rigCloseNeeds(const struct RigOpen *open)
{
    rigCloseAhi(open->ro_AHIRequest);
    CloseLibrary(open->ro_Class);
    CloseLibrary(open->ro_Neptune);
}

/**
 * rigRunOpen() - Open what a command needs, run it, and close it again.
 * @command: the command.
 * @arguments: its arguments, as its template read them.
 *
 * Return: its result, or RIG_ENVIRONMENT when something it needs is not
 * there.
 */
static LONG rigRunOpen(const struct RigCommand *command, const LONG *arguments)
{
    struct RigOpen open = { 0 };
    LONG result = rigOpenNeeds(command->rc_Needs, &open) ? command->rc_Run(&open, arguments) : RIG_ENVIRONMENT;

    rigCloseNeeds(&open);
    return result;
}

/**
 * rigRun() - Read a command's own arguments and run it.
 * @command: the command.
 * @rest: the rest of the command line, or NULL.
 *
 * Return: its result, or RIG_USAGE when its arguments don't read.
 */
static LONG rigRun(const struct RigCommand *command, const char *rest)
{
    struct RDArgs *source = AllocDosObject(DOS_RDARGS, NULL);
    char line[RIG_LINE];
    LONG arguments[RIG_ARGUMENTS] = { 0 };
    IPTR text[] = { (IPTR) (rest ? rest : "") };

    RawDoFmt((STRPTR) "%s\n", text, NULL, line);
    if(!source)
    {
        return RIG_ENVIRONMENT;
    }
    source->RDA_Source.CS_Buffer = (STRPTR) line;
    source->RDA_Source.CS_Length = strlen(line);
    struct RDArgs *read = ReadArgs((STRPTR) command->rc_Template, arguments, source);
    LONG result = read ? rigRunOpen(command, arguments) : RIG_USAGE;

    if(read)
    {
        FreeArgs(read);
    }
    FreeDosObject(DOS_RDARGS, source);
    return result;
}

/**
 * rigUsage() - Write how the rig is called: each command with its template.
 */
static void rigUsage(void)
{
    PutStr("usage: USBAudio2Test <command> <arguments>, the arguments by the command's template:\n");
    for(ULONG i = 0; i < RIG_COMMANDS; i++)
    {
        IPTR line[] = { (IPTR) Commands[i].rc_Name, (IPTR) Commands[i].rc_Template };

        VPrintf((STRPTR) "  %s %s\n", line);
    }
}

/**
 * main() - Read the command, run it between markers, end with PASS or FAIL.
 *
 * Return: the command's return code.
 */
int main(void)
{
    LONG arguments[2] = { 0 };
    struct RDArgs *read = ReadArgs((STRPTR) "COMMAND/A,ARGUMENTS/F", arguments, NULL);
    const struct RigCommand *command = NULL;

    for(ULONG i = 0; read && !command && (i < RIG_COMMANDS); i++)
    {
        command = !Stricmp((STRPTR) arguments[0], (STRPTR) Commands[i].rc_Name) ? &Commands[i] : NULL;
    }
    if(!command)
    {
        rigUsage();
        FreeArgs(read);
        return RIG_USAGE;
    }
    PutStr("format=1\n");
    rigText("command", command->rc_Name);
    rigMark("begin", command->rc_Name);
    LONG result = rigRun(command, (const char *) arguments[1]);

    rigMark("end", command->rc_Name);
    PutStr((result == RIG_PASS) ? "PASS\n" : "FAIL\n");
    FreeArgs(read);
    return (int) result;
}
