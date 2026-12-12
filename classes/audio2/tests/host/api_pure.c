/*
 * Entry points for the pure arithmetic: the pacer, the feedback decoder, the
 * implicit FIFO and the converters. Functions with plain arguments (the rate
 * list, dB) Python calls directly; these wrap the ones that keep state or are
 * inline in the hooks.
 */

#include <stdio.h>
#include <string.h>

#include "host.h"
#include "common/cls_bits.h"
#include "common/cls_count.h"
#include "common/cls_steps.h"
#include "engine/uac_capture.h"
#include "engine/uac_convert.h"
#include "engine/uac_pacer.h"
#include "binding/uac_binding.h"
#include "binding/uac_units.h"
#include "clock/uac_clock.h"
#include "stream/uac_stream.h"

/**
 * uac_host_pace() - Run the pacer for a number of intervals.
 * @step: frames per interval, 16.16.
 * @count: the intervals.
 * @frames: one count per interval.
 */
void uac_host_pace(ULONG step, int count, ULONG *frames)
{
    ULONG carry = 0;

    for(int i = 0; i < count; i++)
    {
        frames[i] = uacPace(&carry, step);
    }
}

/**
 * uac_host_pace_nominal() - Run the nominal pacer for a number of intervals.
 * @rate: frames per second.
 * @intervalsPerSecond: intervals per second.
 * @count: the intervals.
 * @frames: one count per interval.
 */
void uac_host_pace_nominal(ULONG rate, ULONG intervalsPerSecond, int count, ULONG *frames)
{
    struct UacNominalPacer pacer;

    uacNominalInit(&pacer, rate, intervalsPerSecond);
    for(int i = 0; i < count; i++)
    {
        frames[i] = uacPaceNominal(&pacer);
    }
}

/**
 * uac_host_feedback() - Feed a decoder a series of feedback transfers.
 * @nominal: frames per bus interval, 16.16.
 * @maxFrames: the most frames a service interval carries.
 * @serviceShift: service interval = bus interval << this.
 * @quirkBits: the quirk bits the decoder reads.
 * @packets: the transfers, 4 bytes each.
 * @lengths: each transfer's length.
 * @failed: each transfer's failure flag.
 * @count: the transfers.
 * @words: the feedback word after each.
 * @out: the decoder's counters at the end, as key=value text.
 * @size: the size of @out.
 */
void uac_host_feedback(ULONG nominal, ULONG maxFrames, int serviceShift, ULONG quirkBits, const UBYTE *packets,
                       const int *lengths, const UBYTE *failed, int count, ULONG *words, char *out, int size)
{
    struct UacFeedback feedback;

    uacFeedbackInit(&feedback, nominal, maxFrames, (UBYTE) serviceShift, quirkBits);
    for(int i = 0; i < count; i++)
    {
        uacFeedbackDecode(&feedback, packets + 4 * i, (ULONG) lengths[i], failed[i]);
        words[i] = feedback.ufb_Word;
    }
    snprintf(out, (size_t) size, "shift=%d accepted=%lu rejected=%lu ignored=%lu latest=%lu lowest=%lu highest=%lu",
             feedback.ufb_Shift, (unsigned long) feedback.ufb_Accepted, (unsigned long) feedback.ufb_Rejected,
             (unsigned long) feedback.ufb_Ignored, (unsigned long) feedback.ufb_Latest,
             (unsigned long) feedback.ufb_Lowest, (unsigned long) feedback.ufb_Highest);
}

/**
 * uac_host_fifo() - Run a series of FIFO operations.
 * @operations: a count to push (0 to 65535) for each push, -1 for each pull.
 * @count: the operations.
 * @results: per push 1 or 0 (stored or dropped); per pull the count taken,
 *           or -1 when the OUT hook paces at nominal.
 * @out: the FIFO's counters at the end, as key=value text.
 * @size: the size of @out.
 */
void uac_host_fifo(const LONG *operations, int count, LONG *results, char *out, int size)
{
    struct UacFifo fifo;

    uacFifoReset(&fifo);
    for(int i = 0; i < count; i++)
    {
        ULONG frames = 0;

        if(operations[i] >= 0)
        {
            results[i] = uacFifoPush(&fifo, (UWORD) operations[i]);
        }
        else
        {
            results[i] = uacFifoPull(&fifo, &frames) ? (LONG) frames : -1;
        }
    }
    snprintf(out, (size_t) size, "dropped=%lu dry=%lu primed=%d", (unsigned long) fifo.ufi_Dropped,
             (unsigned long) fifo.ufi_Dry, fifo.ufi_Primed);
}

/**
 * uac_host_play() - Convert AHI frames with a playback routine.
 * @bits: AHI's sample size.
 * @subslot: the device's subslot.
 * @gain: 1 for the gain routines.
 * @gainValue: the 16.16 gain.
 * @inChannels: AHI slots per frame.
 * @outChannels: device channels per frame.
 * @route: two bytes per device channel, slots A and B.
 * @in: the AHI frames.
 * @frames: how many.
 * @out: the device frames.
 *
 * Return: 0, or -1 when there is no routine for those sizes.
 */
int uac_host_play(int bits, int subslot, int gain, ULONG gainValue, int inChannels, int outChannels,
                  const UBYTE *route, const void *in, int frames, UBYTE *out)
{
    UacPlayConvert routine = uacPlayConverter((ULONG) bits, (ULONG) subslot, (BOOL) gain);
    struct UacConvert convert = { (const struct UacRoute *) route, gainValue, (UWORD) inChannels, (UWORD) outChannels };

    if(!routine)
    {
        return -1;
    }
    routine(&convert, in, out, (ULONG) frames);
    return 0;
}

/**
 * uac_host_capture() - Convert device frames with a capture routine.
 * @subslot: the device's subslot.
 * @in: the device frames.
 * @frames: how many.
 * @frameBytes: the device frame size.
 * @left: the left channel's byte offset.
 * @right: the right channel's byte offset.
 * @out: AHI's 16-bit stereo frames.
 *
 * Return: 0, or -1 when there is no routine for that subslot.
 */
int uac_host_capture(int subslot, const UBYTE *in, int frames, int frameBytes, int left, int right, WORD *out)
{
    UacCaptureConvert routine = uacCaptureConverter((ULONG) subslot);

    if(!routine)
    {
        return -1;
    }
    routine(in, out, (ULONG) frames, (ULONG) frameBytes, (ULONG) left, (ULONG) right);
    return 0;
}

/**
 * uac_host_route() - Build a route table.
 * @kind: 0 mono, 1 one pair, 2 every pair, 3 7.1 by positions.
 * @channels: the device channels.
 * @first: the pair's first channel, for kind 1.
 * @positions: one UACP_* per channel, for kind 3.
 * @route: two bytes per channel: slots A and B.
 */
void uac_host_route(int kind, int channels, int first, const UBYTE *positions, UBYTE *route)
{
    struct UacCluster cluster = { 0, (UBYTE) channels, 0, { 0 } };
    struct UacRoute *table = (struct UacRoute *) route;

    memcpy(cluster.ucl_Position, positions, (size_t) channels);
    if(kind == 0)
    {
        uacRouteMono(table, (ULONG) channels);
    }
    else if(kind == 1)
    {
        uacRoutePair(table, (ULONG) channels, (ULONG) first);
    }
    else if(kind == 2)
    {
        uacRouteAll(table, (ULONG) channels);
    }
    else
    {
        uacRoute71(table, &cluster);
    }
}

/* The sequence uac_host_steps() runs: each step logs itself; the steps with
   an undo push their index, and each undo pops the index it undoes */
struct HostSteps
{
    char *hs_Log;
    int hs_Size;
    int hs_FailAt;
    int hs_NoUndo;
    int hs_Next;
    int hs_Depth;
    int hs_Undoable[8];
};

/**
 * hostStepLog() - Add a word and a number to the steps' log.
 * @steps: the run.
 * @word: "do" or "undo".
 * @step: the step's index.
 */
static void hostStepLog(struct HostSteps *steps, const char *word, int step)
{
    size_t used = strlen(steps->hs_Log);

    snprintf(steps->hs_Log + used, (size_t) steps->hs_Size - used, "%s%s %d", used ? " " : "", word, step);
}

/**
 * hostStepDo() - A step that logs itself and fails at the chosen index.
 * @context: the HostSteps.
 *
 * Return: 0, or 5 for the step chosen to fail.
 */
static LONG hostStepDo(APTR context)
{
    struct HostSteps *steps = context;
    int step = steps->hs_Next++;

    hostStepLog(steps, "do", step);
    if(step == steps->hs_FailAt)
    {
        return 5;
    }
    if(!((steps->hs_NoUndo >> step) & 1))
    {
        steps->hs_Undoable[steps->hs_Depth++] = step;
    }
    return 0;
}

/**
 * hostStepUndo() - An undo that logs which step it undoes.
 * @context: the HostSteps.
 */
static void hostStepUndo(APTR context)
{
    struct HostSteps *steps = context;

    hostStepLog(steps, "undo", steps->hs_Undoable[--steps->hs_Depth]);
}

/**
 * uac_host_steps() - Run a sequence of steps that log themselves, one of them
 * failing, then undo it fully if it succeeded.
 * @count: the steps, at most 8.
 * @failAt: the index that fails, or -1.
 * @noUndo: a bitmask of steps without an undo.
 * @out: the log.
 * @size: the size of @out.
 *
 * Return: the run's error.
 */
int uac_host_steps(int count, int failAt, int noUndo, char *out, int size)
{
    struct ClsStep table[8];
    struct HostSteps steps = { out, size, failAt, noUndo, 0, 0, { 0 } };
    ULONG done;

    out[0] = 0;
    for(int i = 0; i < count; i++)
    {
        struct ClsStep step = { "step", hostStepDo, ((noUndo >> i) & 1) ? NULL : hostStepUndo };

        table[i] = step;
    }
    LONG error = clsStepsRun(table, (ULONG) count, &steps, &done);

    if(!error)
    {
        clsStepsUndo(table, done, &steps);
    }
    return (int) error;
}

/**
 * uac_host_machine() - Apply an event to one of the class's state machines.
 * @machine: 0 binding, 1 pair, 2 clock domain.
 * @state: the state.
 * @event: the event.
 *
 * Return: the next state, or -1 when the event is refused.
 */
int uac_host_machine(int machine, int state, int event)
{
    static const struct ClsTransition *const Tables[] = { UacBindingMachine, UacPairMachine, UacDomainMachine };
    const ULONG sizes[] = { UacBindingMachineSize, UacPairMachineSize, UacDomainMachineSize };
    UBYTE current = (UBYTE) state;

    return clsTransition(Tables[machine], sizes[machine], &current, (UBYTE) event) ? current : -1;
}

/**
 * hostUnitOperation() - Run one line of a unit script on a map.
 * @map: the map.
 * @line: "take [<stored>]" or "give <unit>", hex numbers.
 *
 * Return: the unit taken (-1 when none is free), 0 for a give, or -2 for a
 * line that doesn't read.
 */
static int hostUnitOperation(struct UacUnitMap *map, const char *line)
{
    unsigned number = UAC_UNIT_NONE;
    int matched = 0;

    if(sscanf(line, "give %x", &number) == 1)
    {
        uacUnitGive(map, (UBYTE) number);
        return 0;
    }
    sscanf(line, "take%n %x", &matched, &number);
    if(!matched)
    {
        return -2;
    }
    UBYTE unit = uacUnitTake(map, (UBYTE) number);

    return (unit == UAC_UNIT_NONE) ? -1 : unit;
}

/**
 * uac_host_units() - Run a script of takes and gives on a new unit map
 * (design §10.1).
 * @script: one operation per line (hostUnitOperation()).
 * @results: one result per line.
 * @room: how many fit.
 *
 * Return: the lines run, or -1 for a line that doesn't read.
 */
int uac_host_units(const char *script, int *results, int room)
{
    struct UacUnitMap map;
    int count = 0;

    memset(&map, 0, sizeof(map));
    for(const char *line = script; line && *line && (count < room);
        line = strchr(line, '\n') ? strchr(line, '\n') + 1 : NULL)
    {
        results[count] = hostUnitOperation(&map, line);
        if(results[count++] == -2)
        {
            return -1;
        }
    }
    return count;
}

#define HOST_RING_MOST      65536    /* the most ring a capture script may ask for */

/* A capture script's state: the ring, the device's signal and the checker */
struct HostCapture
{
    struct UacCapture hc_Capture;
    UBYTE hc_Block[HOST_RING_MOST + HOST_RING_MOST / 2 + UAC_RECORD_BUFFERS * UAC_RECORD_BLOCK * UAC_RECORD_SLOTS *
                   sizeof(WORD)];
    WORD hc_Out[UAC_RECORD_BLOCK * UAC_RECORD_SLOTS];
    ULONG hc_Subslot;
    ULONG hc_Channels;
    ULONG hc_Sent;           /* bytes of the device's signal sent */
    LONG hc_Expected;        /* the next left sample taken, 0 before the first */
};

/**
 * hostCaptureByte() - Give a byte of the device's signal: frame n carries n on
 * channel 0 and -n on the others, little-endian, the 16 bits at the top.
 * @capture: the script's state.
 * @offset: the byte's place in the signal.
 *
 * Return: the byte.
 */
static UBYTE hostCaptureByte(const struct HostCapture *capture, ULONG offset)
{
    ULONG frameBytes = capture->hc_Subslot * capture->hc_Channels;
    LONG frame = (LONG) (offset / frameBytes) % 30000 + 1;
    ULONG inFrame = offset % frameBytes;
    LONG sample = (inFrame / capture->hc_Subslot) ? -frame : frame;
    ULONG shift = capture->hc_Subslot - 2;           /* bytes below the top 16 bits */
    ULONG byte = inFrame % capture->hc_Subslot;

    return (byte < shift) ? 0 : (UBYTE) ((ULONG) sample >> ((byte - shift) * CLS_BYTE_BITS));
}

/**
 * hostCaptureIn() - "in <bytes>": an interval comes; the signal goes on even
 * when the ring has no room, as a dropped interval's data is lost.
 * @capture: the script's state.
 * @bytes: its length.
 * @text: the result, "in ok" or "in drop".
 */
static void hostCaptureIn(struct HostCapture *capture, ULONG bytes, char *text)
{
    UBYTE *room = uacCaptureRoom(&capture->hc_Capture, bytes);

    for(ULONG i = 0; room && (i < bytes); i++)
    {
        room[i] = hostCaptureByte(capture, capture->hc_Sent + i);
    }
    capture->hc_Sent += bytes;
    if(room)
    {
        uacCaptureStored(&capture->hc_Capture, bytes);
    }
    snprintf(text, 32, room ? "in ok" : "in drop");
}

/**
 * hostCaptureFail() - "fail <bytes>": a packet comes, is given its place,
 * and fails on the wire: nothing is stored there, as the IN done hooks store
 * a failed packet; its data is lost.
 * @capture: the script's state.
 * @bytes: the length it was given a place for.
 * @text: the result, "fail ok" or "fail drop".
 */
static void hostCaptureFail(struct HostCapture *capture, ULONG bytes, char *text)
{
    UBYTE *room = uacCaptureRoom(&capture->hc_Capture, bytes);

    capture->hc_Sent += bytes;
    if(room)
    {
        uacCaptureStored(&capture->hc_Capture, 0);
    }
    snprintf(text, 32, room ? "fail ok" : "fail drop");
}

/**
 * hostCaptureTake() - "take <frames>": convert them, or as many as are held,
 * and check the signal: each left sample the next number, each right its
 * negative (its copy for mono).
 * @capture: the script's state.
 * @frames: how many, at most a record block.
 * @text: the result: "take ok <first>" or "take gap <first>" when all came,
 *        "take short <taken>" when fewer were held, or "take refused" for
 *        more than a block.
 */
static void hostCaptureTake(struct HostCapture *capture, ULONG frames, char *text)
{
    ULONG gaps = 0;

    if(frames > UAC_RECORD_BLOCK)
    {
        snprintf(text, 32, "take refused");
        return;
    }
    ULONG taken = uacCaptureTake(&capture->hc_Capture, capture->hc_Out, frames);

    for(ULONG i = 0; i < taken; i++)
    {
        LONG left = capture->hc_Out[2 * i];

        gaps += (capture->hc_Expected && (left != capture->hc_Expected)) ? 1 : 0;
        gaps += (capture->hc_Out[2 * i + 1] != ((capture->hc_Channels > 1) ? -left : left)) ? 1 : 0;
        capture->hc_Expected = left % 30000 + 1;
    }
    if(taken < frames)
    {
        snprintf(text, 32, "take short %lu", (unsigned long) taken);
        return;
    }
    snprintf(text, 32, "take %s %ld", gaps ? "gap" : "ok", (long) capture->hc_Out[0]);
}

/**
 * hostCaptureHeld() - "held": the bytes the ring holds.
 * @capture: the script's state.
 * @value: unused.
 * @text: the result.
 */
static void hostCaptureHeld(struct HostCapture *capture, ULONG value, char *text)
{
    (void) value;
    snprintf(text, 32, "held %lu", (unsigned long) uacCaptureHeld(&capture->hc_Capture));
}

/**
 * hostCaptureDrop() - "drop": forget what the ring holds; the checker starts
 * again.
 * @capture: the script's state.
 * @value: unused.
 * @text: the result.
 */
static void hostCaptureDrop(struct HostCapture *capture, ULONG value, char *text)
{
    (void) value;
    uacCaptureDrop(&capture->hc_Capture);
    capture->hc_Expected = 0;
    snprintf(text, 32, "drop");
}

/* A capture script's verbs */
static const struct
{
    const char *hcv_Verb;
    void (*hcv_Run)(struct HostCapture *capture, ULONG value, char *text);
} CaptureVerbs[] = {
    { "in", hostCaptureIn }, { "fail", hostCaptureFail }, { "take", hostCaptureTake }, { "held", hostCaptureHeld },
    { "drop", hostCaptureDrop },
};

/**
 * hostCaptureRing() - Read a capture script's first line, "ring <bytes>
 * <subslot> <channels> <largest packet>", and set the ring up; the largest
 * packet sizes the mirror tail, and the ring holds the tail and a packet
 * more, as the stream service sizes it.
 * @capture: the script's state, cleared.
 * @line: the line.
 *
 * Return: 0, or -1 when it doesn't read or asks too much.
 */
static int hostCaptureRing(struct HostCapture *capture, const char *line)
{
    unsigned long bytes = 0;
    unsigned long subslot = 0;
    unsigned long channels = 0;
    unsigned long packet = 0;
    int read = sscanf(line, "ring %lu %lu %lu %lu", &bytes, &subslot, &channels, &packet);
    unsigned long tail = (packet > subslot * channels) ? packet : subslot * channels;

    if((read != 4) || (bytes > HOST_RING_MOST) || (tail + packet > bytes) || (subslot < 2) ||
       (subslot > UAC_MAX_SUBSLOT) || !channels)
    {
        return -1;
    }
    struct UacCaptureSetup setup =
    {
        .ucq_RingBytes = (ULONG) bytes,
        .ucq_MaxPacket = (ULONG) packet,
        .ucq_FrameBytes = (ULONG) (subslot * channels),
        .ucq_Subslot = (ULONG) subslot,
        .ucq_Channels = (ULONG) channels,
    };

    capture->hc_Subslot = (ULONG) subslot;
    capture->hc_Channels = (ULONG) channels;
    uacCaptureInit(&capture->hc_Capture, &setup, capture->hc_Block);
    return 0;
}

/**
 * hostCaptureLine() - Run one line of a capture script.
 * @capture: the script's state.
 * @line: the line.
 * @text: its result.
 *
 * Return: 0, or -1 for a verb that isn't one.
 */
static int hostCaptureLine(struct HostCapture *capture, const char *line, char *text)
{
    char verb[8] = "";
    unsigned long value = 0;

    sscanf(line, "%7s %lu", verb, &value);
    for(ULONG i = 0; i < CLS_COUNT(CaptureVerbs); i++)
    {
        if(!strcmp(verb, CaptureVerbs[i].hcv_Verb))
        {
            CaptureVerbs[i].hcv_Run(capture, (ULONG) value, text);
            return 0;
        }
    }
    return -1;
}

/**
 * uac_host_ring() - Run a capture ring script (design §9.6): "ring <bytes>
 * <subslot> <channels> <largest packet>" first, then "in <bytes>", "fail <bytes>", "take
 * <frames>", "held" and "drop", one per line.
 * @script: the script.
 * @out: one result per line.
 * @size: its size.
 *
 * Return: the length wanted (more than @size: cut), or -1 for a line that
 * doesn't read.
 */
int uac_host_ring(const char *script, char *out, int size)
{
    static struct HostCapture capture;
    int used = 0;

    memset(&capture, 0, sizeof(capture));
    if(hostCaptureRing(&capture, script))
    {
        return -1;
    }
    for(const char *line = strchr(script, '\n'); line && *++line; line = strchr(line, '\n'))
    {
        char text[48] = "";

        if(hostCaptureLine(&capture, line, text))
        {
            return -1;
        }
        used += (used < size) ? snprintf(out + used, (size_t) (size - used), "%s\n", text) : 0;
    }
    return used;
}
