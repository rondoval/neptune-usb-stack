/*
 * The simulated bus (test-strategy §8): the engine's hooks and its mix pass,
 * driven as xhci.device drives them, against a device with a clock of its
 * own, in virtual time counted in bus intervals.
 *
 *   HCD:    OUT is pulled ahead up to the prefetch and topped up only when a
 *           transfer's completion is reported; a span is read when it is
 *           sent, and its bytes then must be what they were when it was
 *           handed over; the same pointer twice would read as "continue",
 *           which the engine must never need. Completions, OUT and IN, are
 *           reported in the order they happened, but only at the HCD's
 *           completion interrupts: every OUT period (4 ms, as xhci.device
 *           gives the default prefetch) and IN period (4 ms), aligned to the
 *           bus's frames. An interval whose span the
 *           HCD doesn't hold yet goes out empty.
 *   device: consumes frames at its clock, the rate off by some ppm (a
 *           synchronous or adaptive one follows the host instead); answers
 *           feedback or sends implicit IN packets by that clock; checks that
 *           the counting signal arrives in order, each frame once.
 *   AHI:    a player and a mixer that writes the counting signal: each left
 *           sample the next number, each right sample its negative; a
 *           sampler that checks the device's own counting signal arrives
 *           the same way in the record blocks (capture: the record stream's
 *           IN packets, or the implicit partner's when they are one).
 *
 * Soft interrupts the hooks cause run as soon as the hook returns.
 */

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "common/cls_bits.h"
#include "common/cls_count.h"
#include "common/cls_time.h"
#include "stream/uac_stream.h"
#include "model/uac_wire.h"

#define BUS_INFLIGHT     256          /* spans the HCD may hold */
#define BUS_SIGNAL_WRAP  32000        /* the counting signal runs 1..this */
#define BUS_DEVICE_DEPTH 2            /* service intervals the device buffers before it plays */
#define BUS_EVENTS       1024         /* completions the HCD may hold before it reports them */
#define BUS_OUT_PERIOD   4            /* ms between OUT completion interrupts */
#define BUS_IN_PERIOD    4            /* ms between IN completion interrupts */

/* A completion the HCD reports at its next interrupt */
enum BusEventKind : UBYTE
{
    BEK_OUT,
    BEK_FEEDBACK,
    BEK_EMPTY,
    BEK_PARTNER,
    BEK_CAPTURE
};

struct BusEvent
{
    enum BusEventKind be_Kind;    /* the endpoint that completed */
    UBYTE be_Failed;              /* OUT: the interval failed on the wire */
    UBYTE be_Pad[2];
    ULONG be_Value;               /* FEEDBACK: the word sent; PARTNER, CAPTURE: the frames */
};

/* One OUT span the HCD holds: where it reads, and what it read at request */
struct BusSpan
{
    const UBYTE *bs_Data;
    ULONG bs_Length;
    UBYTE bs_Copy[2048];
};

/* The test's parameters */
struct BusConfig
{
    LONG bc_Ppm;                  /* the device clock against nominal, parts per million */
    ULONG bc_Interface;           /* the playback stream */
    ULONG bc_Rate;
    ULONG bc_Seconds;
    ULONG bc_Player;              /* AHI's player rate, Hz */
    ULONG bc_Latency;             /* an enum UacLatency; the key reader writes ULONGs */
    ULONG bc_FailEvery;           /* every n-th OUT interval fails on the wire; 0: none */
    LONG bc_FeedbackShift;        /* the device's feedback scaled by 2^this */
    ULONG bc_SkipEvery;           /* AHI's overload guard skips every n-th pass; 0: none */
    ULONG bc_HiFi;                /* a HiFi mode: AHI mixes 32-bit samples */
    ULONG bc_FeedbackBytes;       /* 3 or 4 */
    ULONG bc_PollAll;             /* the HCD asks the feedback endpoint every bus interval, not at its period,
                                     and the device answers with an empty packet when it has no new value */
    ULONG bc_OutPeriod;           /* ms between the HCD's OUT completion interrupts */
    ULONG bc_InPeriod;            /* ms between its IN completion interrupts */
    ULONG bc_PartnerDelay;        /* bus intervals the implicit partner starts after the playback */
    ULONG bc_Record;              /* the record stream's interface; 0: no recording */
    ULONG bc_Play;                /* AHI plays; 0: the pair only records */
    ULONG bc_Unplug;              /* ms into the run the device is unplugged; 0: never */
    ULONG bc_StallAt;             /* ms into the run the mix context stops being run... */
    ULONG bc_Stall;               /* ...for this long, as a long Disable() would; 0: never */
    ULONG bc_HoldAt;              /* ms into the run AHI's Disable holds the mix context... */
    ULONG bc_Hold;                /* ...for this long; 0: never */
    ULONG bc_Nest;                /* ...nested this deep; 0 counts as 1 */
    ULONG bc_PlayerHolds;         /* AHI's player hook brackets its work with Disable and Enable */
};

/* What sets the device's clock, by its endpoint's sync type (design §8.3) */
enum BusDeviceKind : UBYTE
{
    BDK_OWN,                      /* asynchronous: its own clock, off by the ppm */
    BDK_LOCKED,                   /* synchronous: locked to the bus at the nominal rate, forgiving no drift */
    BDK_ADAPTIVE                  /* adaptive: its own clock, steered by its buffer to the host's rate */
};

/* The device's side */
struct BusDevice
{
    LONG bd_Level;                /* frames it holds */
    ULONG bd_Consumed;
    ULONG bd_Received;
    ULONG bd_Underruns;
    ULONG bd_Overruns;
    ULONG bd_Silent;              /* silent frames after the signal began */
    ULONG bd_Errors;              /* signal frames out of order */
    ULONG bd_Expected;            /* the next number, 0 before the signal began */
    BOOL bd_Playing;
    struct UacNominalPacer bd_Clock;   /* its own rate per service interval, for what it plays */
    struct UacNominalPacer bd_Sends;   /* the same, for the IN packets it sends */
    struct UacNominalPacer bd_Records; /* the same, for its record stream's packets */
    ULONG bd_RecordSent;               /* frames of its record signal sent */
    ULONG bd_FeedbackWord;             /* its rate per bus interval, 16.16 */
    enum BusDeviceKind bd_Kind;        /* what sets its clock */
    UBYTE bd_Pad[3];
    ULONG bd_Adapt;                    /* adaptive: its own rate per service interval, 16.16 */
    ULONG bd_AdaptCarry;
    LONG bd_Target;                    /* adaptive: the fill it started with, which it holds */
    LONG bd_LevelLow;                  /* its buffer's lowest and highest once it plays */
    LONG bd_LevelHigh;
    BOOL bd_Measured;                  /* a played interval set them */
    ULONG bd_PacketLow;                /* the fewest and most frames a packet brought */
    ULONG bd_PacketHigh;
};

/* The HCD's side */
struct BusHcd
{
    struct BusSpan *bh_Spans;     /* a ring of BUS_INFLIGHT */
    ULONG bh_Head;
    ULONG bh_Count;
    ULONG bh_Sent;                /* of the spans held, those sent but not yet reported */
    ULONG bh_InFlight;            /* bytes */
    ULONG bh_Starved;             /* intervals that went out empty: no span held */
    struct BusEvent bh_Events[BUS_EVENTS];
    ULONG bh_EventCount;
    const UBYTE *bh_Last;         /* the pointer answered last */
    ULONG bh_Continued;           /* the same pointer twice */
    ULONG bh_Overwritten;         /* spans whose bytes changed before they were sent */
    ULONG bh_Lost;                /* frames failed on the wire */
};

/* AHI's side */
struct BusAhi
{
    ULONG ba_HiFi;                /* 32-bit samples */
    ULONG ba_Next;                /* the next number the mixer writes */
    ULONG ba_Passes;
    ULONG ba_Players;
    ULONG ba_SkipEvery;
    ULONG ba_Asked;
    ULONG ba_Clear;               /* bytes the mixer clears each pass, as AHI does without timing */
    ULONG ba_Blocks;              /* record blocks the sampler got */
    LONG ba_RecordExpected;       /* the next left sample recorded, 0 before the first */
    ULONG ba_RecordErrors;        /* recorded frames out of order */
    BOOL ba_Unplugged;            /* the device is gone: record blocks must be silent */
    ULONG ba_SilentBlocks;        /* record blocks since */
    ULONG ba_SilentNoise;         /* samples in them that weren't 0 */
    ULONG ba_UnpluggedPlayers;    /* the player calls before the unplug */
    struct UacPlayback *ba_Play;  /* what the player hook's Disable and Enable hold */
    BOOL ba_PlayerHolds;
};

struct Bus
{
    struct BusConfig b_Config;
    struct BusDevice b_Device;
    struct BusHcd b_Hcd;
    struct BusAhi b_Ahi;
    struct UacPlayback b_Play;
    struct Hook b_Hook;                 /* the engine's hooks' hook: its data the playback */
    struct UacPlaySetup b_Setup;
    struct UacRoute b_Route[UAC_MAX_CHANNELS];
    struct HostInterrupt *b_Mix;
    struct HostTimer *b_Timer;    /* the timer clock's */
    ULONG b_TimerArms;            /* the arms seen */
    ULONG b_TimerDue;             /* the bus interval its request expires at */
    BOOL b_Unplugged;             /* the device is gone: no hook runs, the timer clocks */
    BOOL b_Stalled;               /* the mix context isn't run: its causes wait */
    BOOL b_Held;                  /* AHI holds the mix context */
    struct UacOpenPair b_Pair;    /* planned as the open plans it: its request, plans and setup */
    const struct UacPlan *b_Plan; /* the playback's plan, b_Pair's */
    ULONG b_Subslot;
    ULONG b_Channels;
    ULONG b_BusPerSecond;
    ULONG b_FeedbackShift;        /* the feedback endpoint's service interval shift */
    ULONG b_RecordSubslot;        /* the record half's format; 0: no record half */
    ULONG b_RecordChannels;
    BOOL b_RecordShared;          /* the implicit partner's packets are the record stream's */
};

/**
 * busMixRun() - Run the mix context a hook caused, as Exec does once the hook
 * returns; while the run stalls it, the cause waits.
 * @bus: the bus.
 */
static void busMixRun(struct Bus *bus)
{
    if(!bus->b_Stalled)
    {
        hostInterruptRun(bus->b_Mix);
    }
}

/**
 * busPlayer() - AHI's player hook: counted; when told so, it changes a
 * channel as a player does, which AHI brackets with Disable and Enable.
 * @audio: the BusAhi.
 */
static void busPlayer(APTR audio)
{
    struct BusAhi *ahi = audio;

    ahi->ba_Players++;
    if(ahi->ba_PlayerHolds)
    {
        uacPlayHold(ahi->ba_Play);
        uacPlayLetGo(ahi->ba_Play);
    }
}

/**
 * busPreTimer() - AHI's overload guard: TRUE every n-th pass when told so.
 * @audio: the BusAhi.
 *
 * Return: TRUE to skip the pass's mixing.
 */
static BOOL busPreTimer(APTR audio)
{
    struct BusAhi *ahi = audio;

    ahi->ba_Asked++;
    return ahi->ba_SkipEvery && !(ahi->ba_Asked % ahi->ba_SkipEvery);
}

/**
 * busMix() - AHI's mixer: the longest pass's buffer cleared, then the
 * counting signal, 16-bit stereo.
 * @audio: the BusAhi.
 * @buffer: the mix buffer.
 * @frames: the pass.
 */
static void busMix(APTR audio, APTR buffer, ULONG frames)
{
    struct BusAhi *ahi = audio;
    WORD *out = buffer;
    LONG *wide = buffer;

    memset(buffer, 0, ahi->ba_Clear);
    for(ULONG i = 0; i < frames; i++)
    {
        WORD value = (WORD) (ahi->ba_Next % BUS_SIGNAL_WRAP + 1);

        if(ahi->ba_HiFi)
        {
            wide[2 * i] = (LONG) value * 65536;
            wide[2 * i + 1] = (LONG) -value * 65536;
        }
        else
        {
            out[2 * i] = value;
            out[2 * i + 1] = (WORD) -value;
        }
        ahi->ba_Next++;
    }
    ahi->ba_Passes++;
}

/**
 * busPostTimer() - AHI's post-timer hook.
 * @audio: the BusAhi.
 */
static void busPostTimer(APTR audio)
{
    (void) audio;
}

/**
 * busRecord() - AHI's sampler hook: counts the record blocks, and checks the
 * device's counting signal in them, or silence once the device is gone.
 * @audio: the BusAhi.
 * @buffer: the block.
 * @frames: its frames.
 */
static void busRecord(APTR audio, WORD *buffer, ULONG frames)
{
    struct BusAhi *ahi = audio;

    if(ahi->ba_Unplugged)
    {
        for(ULONG i = 0; i < 2 * frames; i++)
        {
            ahi->ba_SilentNoise += buffer[i] ? 1 : 0;
        }
        ahi->ba_SilentBlocks++;
        return;
    }
    for(ULONG i = 0; i < frames; i++)
    {
        LONG left = buffer[2 * i];

        ahi->ba_RecordErrors += (ahi->ba_RecordExpected && (left != ahi->ba_RecordExpected)) ? 1 : 0;
        ahi->ba_RecordErrors += (buffer[2 * i + 1] != -left) ? 1 : 0;
        ahi->ba_RecordExpected = left % BUS_SIGNAL_WRAP + 1;
    }
    ahi->ba_Blocks++;
}

static const struct UacMixOps BusMixOps = { busPlayer, busPreTimer, busMix, busPostTimer, busRecord };

/**
 * busSample() - Read one device sample's top 16 bits.
 * @bus: the bus.
 * @frame: the frame's first byte.
 * @channel: the channel.
 *
 * Return: the sample.
 */
static WORD busSample(const struct Bus *bus, const UBYTE *frame, ULONG channel)
{
    const UBYTE *sample = frame + channel * bus->b_Subslot;
    UBYTE low = (bus->b_Subslot > 1) ? sample[bus->b_Subslot - 2] : 0;

    return (WORD) ((sample[bus->b_Subslot - 1] << CLS_BYTE_BITS) | low);
}

/**
 * busCheckFrame() - Check one frame the device received against the counting
 * signal.
 * @bus: the bus.
 * @frame: its bytes.
 */
static void busCheckFrame(struct Bus *bus, const UBYTE *frame)
{
    struct BusDevice *device = &bus->b_Device;
    WORD left = busSample(bus, frame, 0);
    WORD right = busSample(bus, frame, 1);

    if(!left && !right)
    {
        device->bd_Silent += device->bd_Expected ? 1 : 0;
        return;
    }
    if(device->bd_Expected && ((ULONG) left != device->bd_Expected))
    {
        device->bd_Errors++;
    }
    device->bd_Errors += (right != -left) ? 1 : 0;
    device->bd_Expected = (ULONG) left % BUS_SIGNAL_WRAP + 1;
}

/**
 * busReceive() - The device takes a packet: checks its frames and buffers
 * them.
 * @bus: the bus.
 * @span: the packet.
 */
static void busReceive(struct Bus *bus, const struct BusSpan *span)
{
    struct BusDevice *device = &bus->b_Device;
    ULONG frames = span->bs_Length / bus->b_Play.upb_FrameBytes;

    for(ULONG i = 0; (bus->b_Subslot > 1) && (i < frames); i++)
    {
        busCheckFrame(bus, span->bs_Data + i * bus->b_Play.upb_FrameBytes);
    }
    device->bd_Level += (LONG) frames;
    device->bd_Received += frames;
    device->bd_PacketLow = (frames < device->bd_PacketLow) ? frames : device->bd_PacketLow;
    device->bd_PacketHigh = (frames > device->bd_PacketHigh) ? frames : device->bd_PacketHigh;
}

/**
 * busSkip() - Follow the counting signal through a packet the device never
 * got: the frames after it are still in order.
 * @bus: the bus.
 * @span: the packet lost.
 */
static void busSkip(struct Bus *bus, const struct BusSpan *span)
{
    for(ULONG i = 0; (bus->b_Subslot > 1) && (i < span->bs_Length / bus->b_Play.upb_FrameBytes); i++)
    {
        WORD left = busSample(bus, span->bs_Data + i * bus->b_Play.upb_FrameBytes, 0);

        bus->b_Device.bd_Expected = left ? (ULONG) left % BUS_SIGNAL_WRAP + 1 : bus->b_Device.bd_Expected;
    }
}

/**
 * busRequest() - The HCD asks the OUT hook for the next span and holds it.
 * @bus: the bus.
 */
static void busRequest(struct Bus *bus)
{
    struct BusHcd *hcd = &bus->b_Hcd;
    struct IOUsbHWBufferReq request = { NULL, bus->b_Play.upb_MaxSpan, 0, 0 };
    struct BusSpan *span = &hcd->bh_Spans[(hcd->bh_Head + hcd->bh_Count) % BUS_INFLIGHT];

    switch(bus->b_Setup.ups_Pacing)
    {
        case UACPC_EXPLICIT:
            uacOutExplicit(&bus->b_Hook, &request);
            break;

        case UACPC_IMPLICIT:
            uacOutImplicit(&bus->b_Hook, &request);
            break;

        default:
            uacOutNominal(&bus->b_Hook, &request);
            break;
    }
    hcd->bh_Continued += (request.ubr_Buffer == hcd->bh_Last) ? 1 : 0;
    hcd->bh_Last = request.ubr_Buffer;
    span->bs_Data = request.ubr_Buffer;
    span->bs_Length = (request.ubr_Length < sizeof(span->bs_Copy)) ? request.ubr_Length : sizeof(span->bs_Copy);
    memcpy(span->bs_Copy, span->bs_Data, span->bs_Length);
    hcd->bh_Count++;
    hcd->bh_InFlight += span->bs_Length;
    busMixRun(bus);
}

/**
 * busTopUp() - The HCD requests OUT spans while it holds less than the
 * prefetch.
 * @bus: the bus.
 */
static void busTopUp(struct Bus *bus)
{
    while((bus->b_Hcd.bh_InFlight < bus->b_Setup.ups_Prefetch) && (bus->b_Hcd.bh_Count < BUS_INFLIGHT))
    {
        busRequest(bus);
    }
}

/**
 * busQueue() - Hold a completion for the HCD's next interrupt.
 * @bus: the bus.
 * @kind: BEK_*.
 * @failed: an OUT interval that failed.
 * @value: what the completion carries.
 */
static void busQueue(struct Bus *bus, enum BusEventKind kind, BOOL failed, ULONG value)
{
    struct BusHcd *hcd = &bus->b_Hcd;
    struct BusEvent event = { kind, (UBYTE) failed, { 0 }, value };

    if(hcd->bh_EventCount < BUS_EVENTS)
    {
        hcd->bh_Events[hcd->bh_EventCount++] = event;
    }
}

/**
 * busSend() - The HCD sends the oldest span not yet sent in this service
 * interval, or nothing if it holds none: the device receives it unless the
 * interval fails; its completion waits for the next interrupt.
 * @bus: the bus.
 * @interval: the service interval's number.
 */
static void busSend(struct Bus *bus, ULONG interval)
{
    struct BusHcd *hcd = &bus->b_Hcd;
    struct BusSpan *span = &hcd->bh_Spans[(hcd->bh_Head + hcd->bh_Sent) % BUS_INFLIGHT];
    BOOL failed = bus->b_Config.bc_FailEvery && !(interval % bus->b_Config.bc_FailEvery);

    if(hcd->bh_Sent >= hcd->bh_Count)
    {
        hcd->bh_Starved++;
        return;
    }
    hcd->bh_Overwritten += memcmp(span->bs_Copy, span->bs_Data, span->bs_Length) ? 1 : 0;
    if(failed)
    {
        hcd->bh_Lost += span->bs_Length / bus->b_Play.upb_FrameBytes;
        busSkip(bus, span);
    }
    else
    {
        busReceive(bus, span);
    }
    hcd->bh_Sent++;
    busQueue(bus, BEK_OUT, failed, 0);
}

/**
 * busOutDone() - Report the oldest sent span: the done hook, then the top-up.
 * @bus: the bus.
 * @failed: it failed on the wire.
 */
static void busOutDone(struct Bus *bus, BOOL failed)
{
    struct BusHcd *hcd = &bus->b_Hcd;
    struct BusSpan *span = &hcd->bh_Spans[hcd->bh_Head];
    struct IOUsbHWBufferReq done = { (UBYTE *) span->bs_Data, span->bs_Length, 0,
                                     (UWORD) (failed ? UHCD_UBF_XFER_ERROR : 0) };

    hcd->bh_Head = (hcd->bh_Head + 1) % BUS_INFLIGHT;
    hcd->bh_Count--;
    hcd->bh_Sent--;
    hcd->bh_InFlight -= span->bs_Length;
    uacOutDone(&bus->b_Hook, &done);
    busMixRun(bus);
    busTopUp(bus);
}

/**
 * busAdaptive() - An adaptive device's frames for a service interval: its
 * own clock, corrected by how far its buffer, the packet just come in, is
 * from the fill it started with, as an adaptive sink's clock recovery does;
 * by about 1000 ppm a packet of error, 3 % at most.
 * @bus: the bus.
 *
 * Return: the frames.
 */
static ULONG busAdaptive(struct Bus *bus)
{
    struct BusDevice *device = &bus->b_Device;
    LONG most = (LONG) (device->bd_Adapt / 32);
    LONG correction = (device->bd_Level - device->bd_Target) * (LONG) (device->bd_Adapt >> 10) /
                      (LONG) bus->b_Play.upb_MaxFrames;

    correction = (correction > most) ? most : (correction < -most) ? -most : correction;
    device->bd_AdaptCarry += (ULONG) ((LONG) device->bd_Adapt + correction);
    ULONG frames = device->bd_AdaptCarry >> UAC_Q16_SHIFT;

    device->bd_AdaptCarry &= UAC_Q16_FRACTION;
    return frames;
}

/**
 * busConsume() - The device plays a service interval's frames at its clock,
 * once it has buffered enough to start; its buffer's range is kept from its
 * first played interval on.
 * @bus: the bus.
 */
static void busConsume(struct Bus *bus)
{
    struct BusDevice *device = &bus->b_Device;

    if(!device->bd_Playing)
    {
        device->bd_Playing = device->bd_Level >= (LONG) (BUS_DEVICE_DEPTH * bus->b_Play.upb_MaxFrames);
        device->bd_Target = device->bd_Level;
        return;
    }
    ULONG frames = (device->bd_Kind == BDK_ADAPTIVE) ? busAdaptive(bus) : uacPaceNominal(&device->bd_Clock);

    device->bd_Underruns += (device->bd_Level < (LONG) frames) ? 1 : 0;
    device->bd_Level -= (LONG) frames;
    device->bd_Level = (device->bd_Level < 0) ? 0 : device->bd_Level;
    device->bd_Consumed += frames;
    device->bd_Overruns += (device->bd_Level > (LONG) (64 * bus->b_Play.upb_MaxFrames)) ? 1 : 0;
    BOOL first = !device->bd_Measured;

    BOOL lower = first || (device->bd_Level < device->bd_LevelLow);
    BOOL higher = first || (device->bd_Level > device->bd_LevelHigh);

    device->bd_LevelLow = lower ? device->bd_Level : device->bd_LevelLow;
    device->bd_LevelHigh = higher ? device->bd_Level : device->bd_LevelHigh;
    device->bd_Measured = TRUE;
}

/**
 * busFeedback() - The feedback endpoint answers its interval: the device's
 * rate per bus interval in 16.16, scaled as the test says; reported at the
 * next interrupt.
 * @bus: the bus.
 */
static void busFeedback(struct Bus *bus)
{
    const struct BusDevice *device = &bus->b_Device;
    LONG target = (LONG) (BUS_DEVICE_DEPTH * bus->b_Play.upb_MaxFrames);
    LONG most = (LONG) (device->bd_FeedbackWord / 32);
    LONG correction = device->bd_Playing ? (target - device->bd_Level) * 65536 / 512 : 0;
    ULONG value;
    LONG shift = bus->b_Config.bc_FeedbackShift;

    /* a device corrects its rate by its buffer's level, a few percent at most */
    correction = (correction > most) ? most : (correction < -most) ? -most : correction;
    value = (ULONG) ((LONG) device->bd_FeedbackWord + correction);
    busQueue(bus, BEK_FEEDBACK, FALSE, (shift >= 0) ? value << shift : value >> -shift);
}

/**
 * busFeedbackDone() - Report a feedback interval: its bytes, little-endian,
 * as many as the endpoint sends.
 * @bus: the bus.
 * @value: the word sent.
 */
static void busFeedbackDone(struct Bus *bus, ULONG value)
{
    struct IOUsbHWBufferReq request = { NULL, bus->b_Config.bc_FeedbackBytes, 0, 0 };

    uacFeedbackRequest(&bus->b_Hook, &request);
    for(ULONG i = 0; i < request.ubr_Length; i++)
    {
        request.ubr_Buffer[i] = (UBYTE) (value >> (8 * i));
    }
    uacFeedbackDone(&bus->b_Hook, &request);
}

/**
 * busFeedbackEmpty() - Report a feedback interval that brought no value: an
 * empty packet, as a device sends between two values when it is asked every
 * interval.
 * @bus: the bus.
 */
static void busFeedbackEmpty(struct Bus *bus)
{
    struct IOUsbHWBufferReq request = { NULL, bus->b_Config.bc_FeedbackBytes, 0, 0 };

    uacFeedbackRequest(&bus->b_Hook, &request);
    request.ubr_Length = 0;
    uacFeedbackDone(&bus->b_Hook, &request);
}

/**
 * busRecordFill() - The device's record signal into an IN packet: frame n
 * carries n on its first channel and -n on its second, little-endian, the
 * 16 bits at the top of each sample.
 * @bus: the bus.
 * @buffer: the packet's place.
 * @frames: its frames.
 */
static void busRecordFill(struct Bus *bus, UBYTE *buffer, ULONG frames)
{
    ULONG subslot = bus->b_RecordSubslot;
    ULONG frameBytes = subslot * bus->b_RecordChannels;

    memset(buffer, 0, frames * frameBytes);
    for(ULONG i = 0; i < frames; i++)
    {
        WORD value = (WORD) ((bus->b_Device.bd_RecordSent + i) % BUS_SIGNAL_WRAP + 1);
        UBYTE *frame = buffer + i * frameBytes;

        frame[subslot - 1] = (UBYTE) ((UWORD) value >> CLS_BYTE_BITS);
        frame[subslot - 2] = (UBYTE) value;
        frame[2 * subslot - 1] = (UBYTE) ((UWORD) -value >> CLS_BYTE_BITS);
        frame[2 * subslot - 2] = (UBYTE) -value;
    }
}

/**
 * busPartner() - The implicit partner's IN endpoint brings a service
 * interval's frames at the device's clock; when it is the record stream, its
 * packets carry the record signal.
 * @bus: the bus.
 * @frames: what the device sent.
 */
static void busPartner(struct Bus *bus, ULONG frames)
{
    struct IOUsbHWBufferReq request = { NULL, frames * bus->b_Setup.ups_PartnerFrameBytes, 0, 0 };

    uacPartnerRequest(&bus->b_Hook, &request);
    if(bus->b_RecordShared)
    {
        busRecordFill(bus, request.ubr_Buffer, frames);
        bus->b_Device.bd_RecordSent += frames;
    }
    uacPartnerDone(&bus->b_Hook, &request);
    busMixRun(bus);
}

/**
 * busCapture() - The record stream's IN endpoint brings a service interval's
 * frames at the device's clock: the class keeps them while it stores, else
 * the HCD drops them.
 * @bus: the bus.
 * @frames: what the device sent.
 */
static void busCapture(struct Bus *bus, ULONG frames)
{
    struct IOUsbHWBufferReq request = { NULL, frames * bus->b_RecordSubslot * bus->b_RecordChannels, 0, 0 };

    uacCaptureRequest(&bus->b_Hook, &request);
    if(request.ubr_Buffer)
    {
        busRecordFill(bus, request.ubr_Buffer, frames);
        uacCaptureDone(&bus->b_Hook, &request);
    }
    bus->b_Device.bd_RecordSent += frames;
}

/**
 * busInterrupt() - The HCD's completion interrupt: every completion held,
 * in the order they happened.
 * @bus: the bus.
 */
static void busInterrupt(struct Bus *bus)
{
    struct BusHcd *hcd = &bus->b_Hcd;

    for(ULONG i = 0; i < hcd->bh_EventCount; i++)
    {
        const struct BusEvent *event = &hcd->bh_Events[i];

        switch(event->be_Kind)
        {
            case BEK_OUT:
                busOutDone(bus, event->be_Failed);
                break;

            case BEK_FEEDBACK:
                busFeedbackDone(bus, event->be_Value);
                break;

            case BEK_EMPTY:
                busFeedbackEmpty(bus);
                break;

            case BEK_CAPTURE:
                busCapture(bus, event->be_Value);
                break;

            default:
                busPartner(bus, event->be_Value);
                break;
        }
    }
    hcd->bh_EventCount = 0;
}

/**
 * busInterrupting() - Tell whether the HCD interrupts after a bus interval:
 * at the end of an OUT or an IN period.
 * @bus: the bus.
 * @tick: the bus interval's number.
 *
 * Return: TRUE if it does.
 */
static BOOL busInterrupting(const struct Bus *bus, ULONG tick)
{
    ULONG perMs = bus->b_BusPerSecond / CLS_MS_PER_SECOND;
    ULONG out = bus->b_Config.bc_OutPeriod * perMs;
    ULONG in = bus->b_Config.bc_InPeriod * perMs;

    return (out && !((tick + 1) % out)) || (in && !((tick + 1) % in));
}

/**
 * busStall() - Hold the mix context back for the stall the test asks, as a
 * long Disable() would; when it ends, the cause that waited runs.
 * @bus: the bus.
 * @ms: the run's time.
 */
static void busStall(struct Bus *bus, ULONG ms)
{
    BOOL stalled = bus->b_Config.bc_Stall && (ms >= bus->b_Config.bc_StallAt) &&
                   (ms < bus->b_Config.bc_StallAt + bus->b_Config.bc_Stall);

    if(bus->b_Stalled && !stalled)
    {
        bus->b_Stalled = FALSE;
        hostInterruptRun(bus->b_Mix);
    }
    bus->b_Stalled = stalled;
}

/**
 * busHold() - AHI's Disable for the hold the test asks, nested as deep as it
 * asks, and its Enables when the hold ends; the soft interrupt the last one
 * causes runs at once, as Exec runs it.
 * @bus: the bus.
 * @ms: the run's time.
 */
static void busHold(struct Bus *bus, ULONG ms)
{
    const struct BusConfig *config = &bus->b_Config;
    ULONG nest = config->bc_Nest ? config->bc_Nest : 1;
    BOOL held = config->bc_Hold && (ms >= config->bc_HoldAt) && (ms < config->bc_HoldAt + config->bc_Hold);

    for(ULONG i = 0; (held != bus->b_Held) && (i < nest); i++)
    {
        if(held)
        {
            uacPlayHold(&bus->b_Play);
        }
        else
        {
            uacPlayLetGo(&bus->b_Play);
            busMixRun(bus);
        }
    }
    bus->b_Held = held;
}

/**
 * busUnplug() - The device goes: the HCD calls no hook from now on, and its
 * release hook runs; the interrupt it causes runs at once.
 * @bus: the bus.
 */
static void busUnplug(struct Bus *bus)
{
    bus->b_Unplugged = TRUE;
    bus->b_Ahi.ba_Unplugged = TRUE;
    bus->b_Ahi.ba_UnpluggedPlayers = bus->b_Ahi.ba_Players;
    uacPlayReleased(&bus->b_Play);
    hostInterruptRun(bus->b_Mix);
}

/**
 * busTimer() - The timer clock after the unplug: a request the mix context
 * sent expires when its time has come on the bus's clock.
 * @bus: the bus.
 * @tick: the bus interval's number.
 */
static void busTimer(struct Bus *bus, ULONG tick)
{
    struct HostTimer *timer = bus->b_Timer;

    if(timer->ht_Arms != bus->b_TimerArms)
    {
        unsigned long long intervals = (unsigned long long) timer->ht_Micros * bus->b_BusPerSecond /
                                       CLS_MICROS_PER_SECOND;

        bus->b_TimerArms = timer->ht_Arms;
        bus->b_TimerDue = tick + (ULONG) (intervals ? intervals : 1);
    }
    if(tick >= bus->b_TimerDue)
    {
        hostTimerFire(timer);
    }
}

/**
 * busFeedbackTick() - The feedback endpoint's share of a bus interval: at
 * its period the device answers with its value; between, with an empty
 * packet if the HCD asks every interval ("pollall").
 * @bus: the bus.
 * @tick: the bus interval.
 */
static void busFeedbackTick(struct Bus *bus, ULONG tick)
{
    if(bus->b_Setup.ups_Pacing != UACPC_EXPLICIT)
    {
        return;
    }
    if(!(tick % (1UL << bus->b_FeedbackShift)))
    {
        busFeedback(bus);
    }
    else if(bus->b_Config.bc_PollAll)
    {
        busQueue(bus, BEK_EMPTY, FALSE, 0);
    }
}

/**
 * busTick() - One bus interval: OUT sends and the device plays on each
 * service interval, the device answers feedback or sends its IN packet; the
 * HCD reports what completed at its interrupts. Once the device is gone,
 * only the timer runs.
 * @bus: the bus.
 * @tick: the bus interval's number.
 */
static void busTick(struct Bus *bus, ULONG tick)
{
    ULONG service = 1UL << bus->b_Setup.ups_ServiceShift;

    if(bus->b_Unplugged)
    {
        busTimer(bus, tick);
        return;
    }
    if(!(tick % service))
    {
        busSend(bus, tick / service);
        busConsume(bus);
        if((bus->b_Setup.ups_Pacing == UACPC_IMPLICIT) && (tick >= bus->b_Config.bc_PartnerDelay))
        {
            busQueue(bus, BEK_PARTNER, FALSE, uacPaceNominal(&bus->b_Device.bd_Sends));
        }
        if(bus->b_RecordSubslot && !bus->b_RecordShared)
        {
            busQueue(bus, BEK_CAPTURE, FALSE, uacPaceNominal(&bus->b_Device.bd_Records));
        }
    }
    busFeedbackTick(bus, tick);
    if(busInterrupting(bus, tick))
    {
        busInterrupt(bus);
    }
}

/**
 * busConfigRead() - Read the test's parameters: "key=value" words.
 * @config: the configuration.
 * @text: the words.
 */
static void busConfigRead(struct BusConfig *config, const char *text)
{
    static const struct
    {
        const char *bk_Name;
        size_t bk_Offset;
    } Keys[] =
    {
        { "ppm", offsetof(struct BusConfig, bc_Ppm) }, { "interface", offsetof(struct BusConfig, bc_Interface) },
        { "rate", offsetof(struct BusConfig, bc_Rate) }, { "seconds", offsetof(struct BusConfig, bc_Seconds) },
        { "player", offsetof(struct BusConfig, bc_Player) }, { "latency", offsetof(struct BusConfig, bc_Latency) },
        { "fail", offsetof(struct BusConfig, bc_FailEvery) },
        { "feedbackshift", offsetof(struct BusConfig, bc_FeedbackShift) },
        { "skip", offsetof(struct BusConfig, bc_SkipEvery) }, { "hifi", offsetof(struct BusConfig, bc_HiFi) },
        { "feedbackbytes", offsetof(struct BusConfig, bc_FeedbackBytes) },
        { "pollall", offsetof(struct BusConfig, bc_PollAll) },
        { "outperiod", offsetof(struct BusConfig, bc_OutPeriod) },
        { "inperiod", offsetof(struct BusConfig, bc_InPeriod) },
        { "partnerdelay", offsetof(struct BusConfig, bc_PartnerDelay) },
        { "record", offsetof(struct BusConfig, bc_Record) }, { "play", offsetof(struct BusConfig, bc_Play) },
        { "unplug", offsetof(struct BusConfig, bc_Unplug) },
        { "stallat", offsetof(struct BusConfig, bc_StallAt) }, { "stall", offsetof(struct BusConfig, bc_Stall) },
        { "holdat", offsetof(struct BusConfig, bc_HoldAt) }, { "hold", offsetof(struct BusConfig, bc_Hold) },
        { "nest", offsetof(struct BusConfig, bc_Nest) },
        { "playerholds", offsetof(struct BusConfig, bc_PlayerHolds) },
    };
    char key[32];
    long value = 0;
    int used = 0;

    for(const char *at = text; sscanf(at, " %31[^=]=%ld%n", key, &value, &used) == 2; at += used)
    {
        for(ULONG i = 0; i < CLS_COUNT(Keys); i++)
        {
            if(!strcmp(key, Keys[i].bk_Name))
            {
                *(LONG *) ((UBYTE *) config + Keys[i].bk_Offset) = (LONG) value;
            }
        }
    }
}

/**
 * busDeviceInit() - Set the device's clock up by its endpoint's sync type
 * (design §8.3): asynchronous, the rate off by the ppm; synchronous, locked
 * to the bus at the nominal rate; adaptive, its own clock off by the ppm for
 * its playback, steered to the host's rate, which its record stream keeps.
 * Per service interval and, for feedback, per bus interval in 16.16.
 * @bus: the bus, its plan and setup made.
 */
static void busDeviceInit(struct Bus *bus)
{
    struct BusDevice *device = &bus->b_Device;
    LONG ppm = bus->b_Config.bc_Ppm;
    ULONG rate = bus->b_Setup.ups_Rate;
    ULONG intervals = bus->b_Setup.ups_Intervals;
    enum UacSyncType sync = bus->b_Plan->upl_Alt->ua_Data.uep_Sync;
    ULONG skewed = (ULONG) ((long long) rate * (HOST_PPM + ppm) / HOST_PPM);

    device->bd_Kind = (sync == UACSY_ADAPTIVE) ? BDK_ADAPTIVE : (sync == UACSY_ASYNC) ? BDK_OWN : BDK_LOCKED;
    ULONG clock = (device->bd_Kind == BDK_OWN) ? skewed : rate;

    uacNominalInit(&device->bd_Clock, clock, intervals);
    uacNominalInit(&device->bd_Sends, clock, intervals);
    uacNominalInit(&device->bd_Records, clock, intervals);
    device->bd_FeedbackWord = uacNominal(skewed, bus->b_BusPerSecond);
    device->bd_Adapt = (ULONG) ((long long) uacNominal(rate, intervals) * (HOST_PPM + ppm) / HOST_PPM);
    device->bd_PacketLow = ~(ULONG) 0;
}

/**
 * busFindStream() - Find a stream by its interface.
 * @function: the model.
 * @interface: its interface.
 *
 * Return: the stream, or NULL.
 */
static const struct UacStreamIf *busFindStream(const struct UacFunction *function, ULONG interface)
{
    for(ULONG i = 0; i < function->uf_StreamCount; i++)
    {
        if(function->uf_Streams[i].usi_Interface == interface)
        {
            return &function->uf_Streams[i];
        }
    }
    return NULL;
}

/**
 * busSetup() - Plan the pair as the stream service's open plans it
 * (uacStreamPlanPair()), and take what the bus needs from the plans: the
 * engine's setup, the playback's format and the record half's.
 * @bus: the bus.
 * @binding: the bound binding.
 *
 * Return: 0, or -1 when the playback, or a record half asked for, can't be
 * planned.
 */
static int busSetup(struct Bus *bus, struct UacBinding *binding)
{
    const struct UacFunction *function = binding->ub_Function;
    struct UacOpenPair *pair = &bus->b_Pair;
    struct UacOpenRequest *request = &pair->uop_Request;

    request->uor_Playback = busFindStream(function, bus->b_Config.bc_Interface);
    request->uor_Record = bus->b_Config.bc_Record ? busFindStream(function, bus->b_Config.bc_Record) : NULL;
    request->uor_Rate = bus->b_Config.bc_Rate;
    request->uor_PassFrames = uacPassLength(bus->b_Config.bc_Rate, bus->b_Config.bc_Player << UAC_Q16_SHIFT) + 1;
    request->uor_SampleBits = bus->b_Config.bc_HiFi ? UAC_AHI_BITS_32 : UAC_AHI_BITS_16;
    request->uor_Slots = UAC_STEREO_SLOTS;
    request->uor_HiFi = bus->b_Config.bc_HiFi ? TRUE : FALSE;
    request->uor_Latency = (enum UacLatency) bus->b_Config.bc_Latency;
    if(!request->uor_Playback || uacStreamPlanPair(pair, function) ||
       (bus->b_Config.bc_Record && !pair->uop_Capture.usa_Alt))
    {
        return -1;
    }
    const struct UacAlt *alt = pair->uop_Plan.upl_Alt;
    const struct UacAlt *record = pair->uop_Capture.usa_Alt;

    bus->b_Setup = pair->uop_Setup;
    bus->b_Ahi.ba_Clear = uacMixBytes(bus->b_Setup.ups_PassFrames, bus->b_Setup.ups_MixFrameBytes);
    bus->b_Plan = &pair->uop_Plan;
    bus->b_Subslot = alt->ua_Format.ufo_Subslot;
    bus->b_Channels = alt->ua_Format.ufo_Channels;
    bus->b_BusPerSecond = CLS_MICROS_PER_SECOND / alt->ua_Data.uep_BusInterval;
    bus->b_FeedbackShift = alt->ua_Feedback.uep_IntervalShift;
    bus->b_RecordShared = pair->uop_SharedCapture;
    bus->b_RecordSubslot = record ? record->ua_Format.ufo_Subslot : 0;
    bus->b_RecordChannels = record ? record->ua_Format.ufo_Channels : 0;
    return 0;
}

/**
 * busStart() - Set the engine's playback up on the bus's memory, interrupt
 * and AHI, and start it.
 * @bus: the bus, set up.
 * @system: the world's system port, for the mix context's soft interrupt.
 * @context: its context.
 * @block: the playback's memory, uacPlayLayout()'s size, cleared.
 */
static void busStart(struct Bus *bus, const struct UacSystemOps *system, APTR context, UBYTE *block)
{
    struct UacPlayback *play = &bus->b_Play;

    uacPlayInit(play, &bus->b_Setup, block);
    bus->b_Hook.h_Data = play;
    bus->b_Mix = system->usy_MakeInterrupt(context, uacMixPass, play);
    bus->b_Timer = system->usy_MakeTimer(context, bus->b_Mix);
    play->upb_Cause = system->usy_Cause;
    play->upb_Interrupt = bus->b_Mix;
    play->upb_Timer = bus->b_Timer;
    play->upb_Arm = system->usy_ArmTimer;
    play->upb_Mix = &BusMixOps;
    play->upb_Audio = &bus->b_Ahi;
    play->upb_Playing = bus->b_Config.bc_Play;
    play->upb_Capture.ucp_Recording = bus->b_RecordSubslot ? TRUE : FALSE;
    uacRoutePair(bus->b_Route, bus->b_Channels, 0);
    ULONG bits = bus->b_Config.bc_HiFi ? UAC_AHI_BITS_32 : UAC_AHI_BITS_16;

    play->upb_Convert = uacPlayConverter(bits, bus->b_Subslot, FALSE);
    play->upb_ConvertSetup.ucv_Route = bus->b_Route;
    play->upb_ConvertSetup.ucv_InChannels = UAC_STEREO_SLOTS;
    play->upb_ConvertSetup.ucv_OutChannels = (UWORD) bus->b_Channels;
    uacPlayPass(play, bus->b_Setup.ups_Rate, bus->b_Config.bc_Player << UAC_Q16_SHIFT);
    uacPlayStart(play, &bus->b_Setup);
    play->upb_Clock = UACK_USB;
    busDeviceInit(bus);
    busTopUp(bus);
}

/**
 * busReport() - Write the run's results as "key=value" words.
 * @bus: the bus, run.
 * @out: where they go.
 * @size: its size.
 *
 * Return: the length written.
 */
static int busReport(const struct Bus *bus, char *out, int size)
{
    const struct UacPlayCounters *counters = &bus->b_Play.upb_Counters;
    const struct BusDevice *device = &bus->b_Device;
    const struct BusHcd *hcd = &bus->b_Hcd;

    return snprintf(out, (size_t) size,
                    "pacing=%u received=%lu consumed=%lu underruns=%lu overruns=%lu silent=%lu errors=%lu "
                    "continued=%lu overwritten=%lu lost=%lu packets=%lu frames=%lu class_underruns=%lu "
                    "raised=%lu fill_low=%lu fill_high=%lu passes=%lu players=%lu skipped=%lu refused=%lu "
                    "low_water=%lu capacity=%lu prefetch=%lu feedback_shift=%d feedback_accepted=%lu "
                    "fifo_dry=%lu fifo_dropped=%lu fifo_least=%u level=%ld starved=%lu record_blocks=%lu "
                    "record_errors=%lu record_overruns=%lu record_sent=%lu timed=%lu silent_blocks=%lu "
                    "silent_noise=%lu players_after_unplug=%lu clock=%lu timer_micros=%lu kind=%u level_low=%ld "
                    "level_high=%ld packet_low=%lu packet_high=%lu intervals=%lu max_frames=%lu held=%lu",
                    bus->b_Setup.ups_Pacing, (unsigned long) device->bd_Received, (unsigned long) device->bd_Consumed,
                    (unsigned long) device->bd_Underruns, (unsigned long) device->bd_Overruns,
                    (unsigned long) device->bd_Silent, (unsigned long) device->bd_Errors,
                    (unsigned long) hcd->bh_Continued, (unsigned long) hcd->bh_Overwritten,
                    (unsigned long) hcd->bh_Lost, (unsigned long) counters->upc_Packets,
                    (unsigned long) counters->upc_Frames, (unsigned long) counters->upc_Underruns,
                    (unsigned long) counters->upc_Raised, (unsigned long) counters->upc_FillLow,
                    (unsigned long) counters->upc_FillHigh, (unsigned long) counters->upc_Passes,
                    (unsigned long) bus->b_Ahi.ba_Players, (unsigned long) counters->upc_Skipped,
                    (unsigned long) counters->upc_Refused, (unsigned long) bus->b_Play.upb_LowWater,
                    (unsigned long) bus->b_Play.upb_Capacity, (unsigned long) bus->b_Setup.ups_Prefetch,
                    bus->b_Play.upb_Feedback.ufb_Shift, (unsigned long) bus->b_Play.upb_Feedback.ufb_Accepted,
                    (unsigned long) bus->b_Play.upb_Fifo.ufi_Dry, (unsigned long) bus->b_Play.upb_Fifo.ufi_Dropped,
                    (unsigned) bus->b_Play.upb_Fifo.ufi_Least,
                    (long) device->bd_Level, (unsigned long) hcd->bh_Starved, (unsigned long) bus->b_Ahi.ba_Blocks,
                    (unsigned long) bus->b_Ahi.ba_RecordErrors,
                    (unsigned long) bus->b_Play.upb_Capture.ucp_Counters.ucy_Overruns,
                    (unsigned long) device->bd_RecordSent, (unsigned long) counters->upc_Timed,
                    (unsigned long) bus->b_Ahi.ba_SilentBlocks, (unsigned long) bus->b_Ahi.ba_SilentNoise,
                    (unsigned long) (bus->b_Unplugged ? bus->b_Ahi.ba_Players - bus->b_Ahi.ba_UnpluggedPlayers : 0),
                    (unsigned long) bus->b_Play.upb_Clock, (unsigned long) bus->b_Play.upb_TimerMicros,
                    (unsigned) device->bd_Kind, (long) device->bd_LevelLow, (long) device->bd_LevelHigh,
                    (unsigned long) device->bd_PacketLow, (unsigned long) device->bd_PacketHigh,
                    (unsigned long) bus->b_Setup.ups_Intervals, (unsigned long) bus->b_Play.upb_MaxFrames,
                    (unsigned long) counters->upc_Held);
}

/**
 * hostBusRun() - Run a bound binding's playback stream on the simulated bus.
 * @binding: the binding, ready.
 * @config: "key=value" words (busConfigRead()).
 * @out: the results, "key=value" words, or the complaint.
 * @size: the size of @out.
 *
 * Return: the length of the results, or -1.
 */
int hostBusRun(struct UacBinding *binding, const char *config, char *out, int size)
{
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;
    struct Bus *bus = calloc(1, sizeof(*bus));
    struct UacPlayLayout layout;
    int used = -1;

    bus->b_Hcd.bh_Spans = calloc(BUS_INFLIGHT, sizeof(struct BusSpan));
    bus->b_Config.bc_Seconds = 10;
    bus->b_Config.bc_Player = 50;
    bus->b_Config.bc_FeedbackBytes = UAC_FEEDBACK_BYTES;
    bus->b_Config.bc_OutPeriod = BUS_OUT_PERIOD;
    bus->b_Config.bc_InPeriod = BUS_IN_PERIOD;
    bus->b_Config.bc_Play = TRUE;
    busConfigRead(&bus->b_Config, config);
    bus->b_Ahi.ba_SkipEvery = bus->b_Config.bc_SkipEvery;
    bus->b_Ahi.ba_HiFi = bus->b_Config.bc_HiFi;
    bus->b_Ahi.ba_Play = &bus->b_Play;
    bus->b_Ahi.ba_PlayerHolds = bus->b_Config.bc_PlayerHolds ? TRUE : FALSE;
    if(busSetup(bus, binding))
    {
        snprintf(out, (size_t) size, "the stream can't be planned at that rate");
    }
    else
    {
        uacPlayLayout(&bus->b_Setup, &layout);
        UBYTE *block = calloc(1, layout.uly_Size);

        busStart(bus, ports->upo_System, ports->upo_SystemContext, block);
        ULONG unplug = bus->b_Config.bc_Unplug * (bus->b_BusPerSecond / CLS_MS_PER_SECOND);

        ULONG perMs = bus->b_BusPerSecond / CLS_MS_PER_SECOND;

        for(ULONG tick = 0; tick < bus->b_Config.bc_Seconds * bus->b_BusPerSecond; tick++)
        {
            if(bus->b_Config.bc_Unplug && (tick == unplug))
            {
                busUnplug(bus);
            }
            busStall(bus, tick / perMs);
            busHold(bus, tick / perMs);
            busTick(bus, tick);
        }
        used = busReport(bus, out, size);
        ports->upo_System->usy_StopTimer(bus->b_Timer);
        ports->upo_System->usy_FreeTimer(ports->upo_SystemContext, bus->b_Timer);
        ports->upo_System->usy_FreeInterrupt(ports->upo_SystemContext, bus->b_Mix);
        free(block);
    }
    free(bus->b_Hcd.bh_Spans);
    free(bus);
    return used;
}
