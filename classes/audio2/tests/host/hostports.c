/*
 * The host's adapters of the ports a binding runs on (design §17.1,
 * test-strategy §7): the descriptor source reads a set's text, memory comes
 * from an allocator that checks every free and can be told to fail, the log
 * and AHI's mode database are recorded as text. With the simulated device
 * they make a HostWorld, in which the host suite binds, dumps and releases
 * as the binding task does on the Amiga.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "common/cls_count.h"
#include "stream/uac_stream.h"
#include "model/uac_wire20.h"

/**
 * hostSourceGather() - The source's gather: the header and image of the
 * world's set.
 * @context: the HostWorld.
 * @set: the binding's set.
 *
 * Return: TRUE.
 */
static BOOL hostSourceGather(APTR context, struct UacDescSet *set)
{
    struct HostWorld *world = context;
    const struct UacDescSet *source = &world->hw_Set->hs_Set;

    *set = *source;
    set->uds_Strings = NULL;
    set->uds_StringCount = 0;
    set->uds_Replies = NULL;
    set->uds_ReplyCount = 0;
    world->hw_Gathered++;
    return TRUE;
}

/**
 * hostSourceRelease() - The source's release: the world keeps the set.
 * @context: the HostWorld.
 * @set: the binding's set.
 */
static void hostSourceRelease(APTR context, struct UacDescSet *set)
{
    struct HostWorld *world = context;

    (void) set;
    world->hw_Gathered--;
}

/**
 * hostSourceString() - The source's string: the set's text for the index.
 * @context: the HostWorld.
 * @index: the string descriptor index.
 * @buffer: where the text goes.
 * @size: its size.
 *
 * Return: the length, or -1 if the set has no such string.
 */
static LONG hostSourceString(APTR context, UBYTE index, char *buffer, ULONG size)
{
    struct HostWorld *world = context;
    const char *text = uacSetFindString(&world->hw_Set->hs_Set, index);

    if(!text)
    {
        return -1;
    }
    snprintf(buffer, size, "%s", text);
    return (LONG) strlen(buffer);
}

static const struct UacSourceOps HostSourceOps = { hostSourceGather, hostSourceRelease, hostSourceString };

/**
 * hostAlloc() - The system's allocator: cleared memory, each block listed;
 * the allocation the world was told to fail fails.
 * @context: the HostWorld.
 * @size: the size.
 *
 * Return: the memory, or NULL.
 */
static APTR hostAlloc(APTR context, ULONG size)
{
    struct HostWorld *world = context;

    if((++world->hw_Allocations == world->hw_FailAllocation) || (world->hw_BlockCount >= HOST_BLOCKS))
    {
        return NULL;
    }
    APTR memory = calloc(1, size ? size : 1);

    world->hw_Blocks[world->hw_BlockCount++] = memory;
    return memory;
}

/**
 * hostFree() - The system's free: the block must be one the allocator gave
 * and has not taken back, else the suite aborts.
 * @context: the HostWorld.
 * @memory: the block, or NULL.
 */
static void hostFree(APTR context, APTR memory)
{
    struct HostWorld *world = context;

    for(ULONG i = 0; memory && (i < world->hw_BlockCount); i++)
    {
        if(world->hw_Blocks[i] == memory)
        {
            world->hw_Blocks[i] = world->hw_Blocks[--world->hw_BlockCount];
            free(memory);
            return;
        }
    }
    if(memory)
    {
        fprintf(stderr, "host: free of a block never allocated or freed twice\n");
        abort();
    }
}

/**
 * hostLog() - The system's log: one line per call, with its level.
 * @context: the HostWorld.
 * @level: a UACLOG_* level.
 * @text: the line.
 */
static void hostLog(APTR context, enum UacLogLevel level, const char *text)
{
    static const char *const Levels[] = { "info", "warning", "error" };
    struct HostWorld *world = context;

    _Static_assert(CLS_COUNT(Levels) == UACLOG_LEVELS, "a name for every log level");
    clsStrBufText(&world->hw_Log, Levels[level]);
    clsStrBufChar(&world->hw_Log, ' ');
    clsStrBufText(&world->hw_Log, text);
    clsStrBufChar(&world->hw_Log, '\n');
}

/**
 * hostMakeInterrupt() - The system's soft interrupt: a record of its code
 * and data, run by hostInterruptRun().
 * @context: the HostWorld.
 * @code: what it runs.
 * @data: passed to it.
 *
 * Return: the interrupt, or NULL when the allocation fails.
 */
static APTR hostMakeInterrupt(APTR context, UacInterruptCode code, APTR data)
{
    struct HostInterrupt *interrupt = hostAlloc(context, sizeof(*interrupt));

    if(interrupt)
    {
        interrupt->hi_Code = code;
        interrupt->hi_Data = data;
    }
    return interrupt;
}

/**
 * hostFreeInterrupt() - Free a soft interrupt.
 * @context: the HostWorld.
 * @interrupt: the interrupt, or NULL.
 */
static void hostFreeInterrupt(APTR context, APTR interrupt)
{
    hostFree(context, interrupt);
}

/**
 * hostCause() - Cause a soft interrupt: marked pending, as Exec does, so a
 * second Cause() before it ran is one run.
 * @interrupt: the interrupt.
 */
static void hostCause(APTR interrupt)
{
    ((struct HostInterrupt *) interrupt)->hi_Pending = TRUE;
}

/**
 * hostInterruptRun() - Run a soft interrupt if it is pending, as Exec does
 * once the interrupt or task that caused it lets go.
 * @interrupt: the interrupt, or NULL.
 *
 * Return: TRUE if it ran.
 */
BOOL hostInterruptRun(struct HostInterrupt *interrupt)
{
    if(!interrupt || !interrupt->hi_Pending)
    {
        return FALSE;
    }
    interrupt->hi_Pending = FALSE;
    interrupt->hi_Runs++;
    interrupt->hi_Code(interrupt->hi_Data);
    return TRUE;
}

/**
 * hostMakeTimer() - The system's timer: a record the mix context arms and the
 * test expires.
 * @context: the HostWorld.
 * @interrupt: the HostInterrupt its expiry causes.
 *
 * Return: the timer, or NULL when the allocation fails.
 */
static APTR hostMakeTimer(APTR context, APTR interrupt)
{
    struct HostTimer *timer = hostAlloc(context, sizeof(*timer));

    if(timer)
    {
        timer->ht_Interrupt = interrupt;
    }
    return timer;
}

/**
 * hostFreeTimer() - Free a timer: it must not have a request out.
 * @context: the HostWorld.
 * @timer: the timer, or NULL.
 */
static void hostFreeTimer(APTR context, APTR timer)
{
    if(timer && ((struct HostTimer *) timer)->ht_Sent)
    {
        fprintf(stderr, "host: a timer freed with a request out\n");
        abort();
    }
    hostFree(context, timer);
}

/**
 * hostArmTimer() - The mix context's arm: collect an expired request and send
 * the next.
 * @timer: the HostTimer.
 * @micros: when the next expires.
 *
 * Return: TRUE when one was sent; FALSE while one is out.
 */
static BOOL hostArmTimer(APTR timer, ULONG micros)
{
    struct HostTimer *clock = timer;

    if(clock->ht_Sent && !clock->ht_Expired)
    {
        return FALSE;
    }
    clock->ht_Expired = FALSE;
    clock->ht_Sent = TRUE;
    clock->ht_Micros = micros;
    clock->ht_Arms++;
    return TRUE;
}

/**
 * hostStopTimer() - Abort and collect a request that is out.
 * @timer: the HostTimer.
 */
static void hostStopTimer(APTR timer)
{
    struct HostTimer *clock = timer;

    clock->ht_Stops += clock->ht_Sent ? 1 : 0;
    clock->ht_Sent = FALSE;
    clock->ht_Expired = FALSE;
}

/**
 * hostTimerFire() - Expire a timer's request, if one is out: its interrupt
 * is caused, and runs.
 * @timer: the timer, or NULL.
 *
 * Return: TRUE if a request expired.
 */
BOOL hostTimerFire(struct HostTimer *timer)
{
    if(!timer || !timer->ht_Sent || timer->ht_Expired)
    {
        return FALSE;
    }
    timer->ht_Expired = TRUE;
    hostCause(timer->ht_Interrupt);
    hostInterruptRun(timer->ht_Interrupt);
    return TRUE;
}

static const struct UacSystemOps HostSystemOps = { hostAlloc, hostAlloc, hostFree, hostLog, hostMakeInterrupt,
                                                   hostFreeInterrupt, hostCause, hostMakeTimer, hostFreeTimer,
                                                   hostArmTimer, hostStopTimer };

/**
 * hostAhiOpen() - AHI's open: fails when the world says so.
 * @context: the HostWorld.
 *
 * Return: TRUE, or FALSE when told to fail.
 */
static BOOL hostAhiOpen(APTR context)
{
    struct HostWorld *world = context;

    if(world->hw_FailAhi)
    {
        return FALSE;
    }
    world->hw_AhiOpen++;
    return TRUE;
}

/**
 * hostAhiClose() - AHI's close.
 * @context: the HostWorld.
 */
static void hostAhiClose(APTR context)
{
    struct HostWorld *world = context;

    world->hw_AhiOpen--;
}

/**
 * hostAhiAdd() - AHI's AddAudioMode: recorded, refused past the world's
 * limit.
 * @context: the HostWorld.
 * @mode: the mode.
 *
 * Return: FALSE when refused.
 */
static BOOL hostAhiAdd(APTR context, const struct UacModeEntry *mode)
{
    struct HostWorld *world = context;
    char text[160];

    if(world->hw_ModeCount >= world->hw_ModeLimit)
    {
        return FALSE;
    }
    world->hw_Modes[world->hw_ModeCount++] = mode->ume_AudioID;
    snprintf(text, sizeof(text), "add %08lx flags %02x %s\n", (unsigned long) mode->ume_AudioID, mode->ume_Flags,
             mode->ume_Name);
    clsStrBufText(&world->hw_AhiLog, text);
    return TRUE;
}

/**
 * hostAhiRemove() - AHI's RemoveAudioMode: the mode must be in the
 * database, else the suite aborts.
 * @context: the HostWorld.
 * @audioID: the mode.
 */
static void hostAhiRemove(APTR context, ULONG audioID)
{
    struct HostWorld *world = context;
    char text[32];

    for(ULONG i = 0; i < world->hw_ModeCount; i++)
    {
        if(world->hw_Modes[i] == audioID)
        {
            world->hw_Modes[i] = world->hw_Modes[--world->hw_ModeCount];
            snprintf(text, sizeof(text), "remove %08lx\n", (unsigned long) audioID);
            clsStrBufText(&world->hw_AhiLog, text);
            return;
        }
    }
    fprintf(stderr, "host: removal of a mode AHI doesn't have\n");
    abort();
}

static const struct UacAhiOps HostAhiOps = { hostAhiOpen, hostAhiClose, hostAhiAdd, hostAhiRemove };

/**
 * hostStatusStart() - The status listener's start: recorded, fails when the
 * world says so.
 * @context: the HostWorld.
 * @endpoint: the endpoint address.
 *
 * Return: 0, or 1 when told to fail.
 */
static LONG hostStatusStart(APTR context, UBYTE endpoint)
{
    struct HostWorld *world = context;

    if(world->hw_FailStatus)
    {
        return 1;
    }
    world->hw_StatusEndpoint = endpoint;
    world->hw_Listening++;
    return 0;
}

/**
 * hostStatusStop() - The status listener's stop.
 * @context: the HostWorld.
 */
static void hostStatusStop(APTR context)
{
    struct HostWorld *world = context;

    world->hw_Listening--;
}

static const struct ClsStatusOps HostStatusOps = { hostStatusStart, hostStatusStop };

/* An RT-ISO handler on the host: what it was made for */
struct HostIso
{
    APTR his_Engine;
    ULONG his_Prefetch;           /* the OUT prefetch it was allocated with */
    UBYTE his_Endpoint;
    UBYTE his_Kind;
    BOOL his_Running;
};

/**
 * hostIsoLog() - Write an RT-ISO operation into the device's request log.
 * @world: the HostWorld.
 * @what: the operation.
 * @iso: its handler.
 */
static void hostIsoLog(struct HostWorld *world, const char *what, const struct HostIso *iso)
{
    char text[64];

    snprintf(text, sizeof(text), "%6lu iso %s %02x kind %u prefetch %lu\n", (unsigned long) world->hw_Device.hd_Time,
             what, iso->his_Endpoint, iso->his_Kind, (unsigned long) iso->his_Prefetch);
    clsStrBufText(&world->hw_Device.hd_Log, text);
}

/**
 * hostIsoAlloc() - The RT-ISO handler's allocation: recorded; fails when the
 * world says so.
 * @context: the HostWorld.
 * @interface: the interface.
 * @alternate: its alternate.
 * @endpoint: the endpoint address.
 * @entries: what its hooks run: one of the stream service's kinds, logged by
 *          its number.
 * @engine: what its hooks run on.
 * @prefetch: OUT's prefetch.
 *
 * Return: the handler, or NULL.
 */
static APTR hostIsoAlloc(APTR context, UBYTE interface, UBYTE alternate, UBYTE endpoint,
                         const struct UacIsoEntries *entries, APTR engine, ULONG prefetch)
{
    UBYTE kind = (UBYTE) (entries - UacIsoKinds);

    struct HostWorld *world = context;
    struct HostIso *iso = world->hw_FailIso ? NULL : hostAlloc(world, sizeof(*iso));

    (void) interface;
    (void) alternate;
    if(iso)
    {
        iso->his_Engine = engine;
        iso->his_Prefetch = prefetch;
        iso->his_Endpoint = endpoint;
        iso->his_Kind = kind;
        world->hw_IsoHandlers++;
        hostIsoLog(world, "alloc", iso);
    }
    return iso;
}

/**
 * hostIsoStart() - The RT-ISO handler's start: recorded; refused once on the
 * endpoint the script named with "refuse".
 * @context: the HostWorld.
 * @handler: the handler.
 *
 * Return: 0, or 1 when refused.
 */
static LONG hostIsoStart(APTR context, APTR handler)
{
    struct HostWorld *world = context;
    struct HostIso *iso = handler;
    BOOL refused = (world->hw_RefuseStart == iso->his_Endpoint);

    world->hw_RefuseStart = refused ? 0 : world->hw_RefuseStart;
    iso->his_Running = !refused;
    hostIsoLog(context, refused ? "refused" : "start", iso);
    return refused ? 1 : 0;
}

/**
 * hostIsoStop() - The RT-ISO handler's stop: recorded.
 * @context: the HostWorld.
 * @handler: the handler.
 */
static void hostIsoStop(APTR context, APTR handler)
{
    struct HostIso *iso = handler;

    iso->his_Running = FALSE;
    hostIsoLog(context, "stop", iso);
}

/**
 * hostIsoFree() - The RT-ISO handler's free: it must have been stopped.
 * @context: the HostWorld.
 * @handler: the handler, or NULL.
 */
static void hostIsoFree(APTR context, APTR handler)
{
    struct HostWorld *world = context;
    struct HostIso *iso = handler;

    if(!iso)
    {
        return;
    }
    if(iso->his_Running)
    {
        fprintf(stderr, "host: an RT-ISO handler freed while it runs\n");
        abort();
    }
    hostIsoLog(world, "free", iso);
    world->hw_IsoHandlers--;
    hostFree(world, iso);
}

/**
 * hostIsoPeriod() - An endpoint's service interval was given: recorded.
 * @context: the HostWorld.
 * @interface: the interface.
 * @alternate: the endpoint's alternate.
 * @endpoint: the endpoint address.
 * @shift: the interval is the bus interval << this.
 */
static void hostIsoPeriod(APTR context, UBYTE interface, UBYTE alternate, UBYTE endpoint, UBYTE shift)
{
    struct HostWorld *world = context;
    char text[96];

    snprintf(text, sizeof(text), "%6lu period %u %u %02x shift %u\n", (unsigned long) world->hw_Device.hd_Time,
             interface, alternate, endpoint, shift);
    clsStrBufText(&world->hw_Device.hd_Log, text);
}

static const struct UacIsoOps HostIsoOps = { hostIsoAlloc, hostIsoStart, hostIsoStop, hostIsoFree, hostIsoPeriod };

/**
 * hostWorldOpen() - Read a set's text and a scenario into a new world.
 * @text: the set's text.
 * @length: its length.
 * @scenario: the device's rules, or NULL.
 * @error: where a complaint goes.
 * @errorSize: its size.
 *
 * Return: the world, to be closed with hostWorldClose(), or NULL with the
 * complaint in @error.
 */
struct HostWorld *hostWorldOpen(const char *text, ULONG length, const char *scenario, char *error, ULONG errorSize)
{
    struct HostWorld *world = calloc(1, sizeof(*world));

    if(!world)
    {
        snprintf(error, errorSize, "out of memory");
        return NULL;
    }
    world->hw_Set = hostSetRead(text, length, error, errorSize);
    if(!world->hw_Set || hostDeviceInit(&world->hw_Device, &world->hw_Set->hs_Set, scenario, error, errorSize))
    {
        hostWorldClose(world);
        return NULL;
    }
    clsStrBufBegin(&world->hw_Log, world->hw_LogText, sizeof(world->hw_LogText));
    clsStrBufBegin(&world->hw_AhiLog, world->hw_AhiText, sizeof(world->hw_AhiText));
    world->hw_ModeLimit = HOST_MODES;
    return world;
}

/**
 * hostWorldRequest() - Fill a bind request for the world: its ports, the
 * settings' defaults with forced fixes, its set's protocol, a unit.
 * @world: the world.
 * @forcedOn: quirk bits the settings force on.
 * @forcedOff: quirk bits the settings force off.
 * @unit: the unit.
 * @request: the request.
 */
void hostWorldRequest(struct HostWorld *world, ULONG forcedOn, ULONG forcedOff, UBYTE unit,
                      struct UacBindRequest *request)
{
    struct UacPorts ports = { &HostSourceOps, &HostDeviceOps, &HostStatusOps, &HostIsoOps, &HostSystemOps,
                              &HostAhiOps, world, world, world, world, world, world };

    memset(request, 0, sizeof(*request));
    request->ubr_Ports = ports;
    uacDeviceSettingsInit(&request->ubr_Settings);
    request->ubr_Settings.usg_ForcedOn = forcedOn;
    request->ubr_Settings.usg_ForcedOff = forcedOff;
    request->ubr_Protocol = hostSetProtocol(&world->hw_Set->hs_Set);
    request->ubr_Unit = unit;
}

/**
 * hostWorldClose() - Free a world.
 * @world: the world, or NULL.
 */
void hostWorldClose(struct HostWorld *world)
{
    if(world)
    {
        hostSetFree(world->hw_Set);
        free(world);
    }
}
