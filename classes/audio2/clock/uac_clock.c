/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the clock service
 *----------------------------------------------------------------------------
 * Ports; the terms are explained in uac_clock.h. Every request to the device
 * goes through the codec.
 *
 * At bind (design §6.1) the class follows each streaming terminal's clock
 * path to its source. It does not check validity on the way, so that a
 * missing external clock hides none of the alternate settings (behaviour
 * §4). At each selector it reads which pin is in use; a selector with only
 * one pin is not asked, and when the read fails, pin 1 is used.
 *
 * At open (design §6.2) the first stream on a domain sets the rate, and any
 * later stream runs at that rate.
 */

#include <string.h>

#include "clock/uac_clock.h"
#include "common/cls_count.h"
#include "common/cls_memory.h"
#include "model/uac_graph.h"
#include "quirks/uac_quirks.h"

#define UAC_CLOCK_ALIGN  8          /* each part of a clock table starts on this boundary */
#define UAC_FIRST_PIN    1          /* selector pins are numbered from 1 */
#define UAC_FALLBACK_RATE 48000    /* the one rate offered with the quirk "48 kHz only" (behaviour §5) */
#define UAC_VALID_POLL    100      /* ms between validity reads with the quirk "slow clock switch" */
#define UAC_VALID_TRIES   50       /* the most validity reads with that quirk */

/* The state of one walk along a clock path, handed to the graph visitor */
struct UacClockWalk
{
    const struct UacFunction *ucw_Function;     /* the function being walked */
    const struct UacCodec *ucw_Codec;           /* the codec that sends the reads */
    APTR ucw_Context;                           /* the codec's context */
    const struct UacClockSetting *ucw_Choices;  /* the clock-source setting, UAC_CLOCK_SETTINGS entries; or NULL */
    struct UacSubrange *ucw_Subranges;          /* scratch for one RANGE answer, UAC_MAX_SUBRANGES, the caller's */
    struct UacDomain ucw_Domain;                /* what the walk found: selectors and source; udm_Source 0: none */
};

/**
 * uacClockLayout() - Work out where each part of a clock table goes in its
 * one allocation, and how big that allocation is. Each part starts on a
 * UAC_CLOCK_ALIGN boundary:
 *
 *   the table itself   28 bytes on the 68k
 *   the streams        1 byte each: the stream's domain
 *   the domains        68 bytes each
 *   the rates          4 bytes each
 *
 * A bind lays out two tables. The first is built before any RANGE has been
 * read, so it has to allow for the worst case: a domain for every stream,
 * although most devices clock all their streams from one source, and
 * UAC_MAX_RATES (1,024) rates for each domain, the most a RANGE can expand
 * to (behaviour §5), although a real device offers about ten. For a device
 * with one playback and one record stream that comes to 32 + 8 + 136 + 8,192
 * = 8,368 bytes. Once it is built, uacClockPack() copies it into a second
 * table that holds only the domains and rates actually found, about 360
 * bytes for the same device. The binding keeps the second table and frees
 * the first. Sizing the first table exactly instead would mean reading every
 * RANGE twice, which costs extra requests to the device.
 * @streams: the function's streams.
 * @domains: how many domains the table has room for.
 * @rates: how many rates it has room for, across all its domains.
 * @table: the table whose part pointers and size to set; NULL to compute
 *         the size only.
 *
 * Return: the size of the whole allocation, in bytes.
 */
static ULONG uacClockLayout(ULONG streams, ULONG domains, ULONG rates, struct UacClockTable *table)
{
    ULONG streamsAt = clsAlign(sizeof(struct UacClockTable), UAC_CLOCK_ALIGN);
    ULONG domainsAt = streamsAt + clsAlign(streams * sizeof(UacDomainRef), UAC_CLOCK_ALIGN);
    ULONG ratesAt = domainsAt + clsAlign(domains * sizeof(struct UacDomain), UAC_CLOCK_ALIGN);
    ULONG size = ratesAt + rates * sizeof(ULONG);
    UBYTE *base = (UBYTE *) table;

    if(table)
    {
        table->uck_StreamDomain = (UacDomainRef *) (base + streamsAt);
        table->uck_StreamCount = streams;
        table->uck_Domains = (struct UacDomain *) (base + domainsAt);
        table->uck_RateStore = (ULONG *) (base + ratesAt);
        table->uck_Size = size;
    }
    return size;
}

/**
 * uacClockSize() - Compute the size of the table uacClockBuild() needs: room
 * for one domain per stream, each with a full list of UAC_MAX_RATES rates.
 * @function: the function.
 *
 * Return: the size, in bytes.
 */
ULONG uacClockSize(const struct UacFunction *function)
{
    return uacClockLayout(function->uf_StreamCount, function->uf_StreamCount, function->uf_StreamCount * UAC_MAX_RATES,
                          NULL);
}

/**
 * uacClockRateTotal() - Count the rates that all the domains of a built
 * table found.
 * @built: the table.
 *
 * Return: the number of rates.
 */
static ULONG uacClockRateTotal(const struct UacClockTable *built)
{
    ULONG rates = 0;

    for(ULONG i = 0; i < built->uck_DomainCount; i++)
    {
        rates += built->uck_Domains[i].udm_RateCount;
    }
    return rates;
}

/**
 * uacClockPackedSize() - Compute the size of a built table once it is
 * packed: room for the domains and rates it actually holds, and no more.
 * @built: the table uacClockBuild() built.
 *
 * Return: the size, in bytes.
 */
ULONG uacClockPackedSize(const struct UacClockTable *built)
{
    return uacClockLayout(built->uck_StreamCount, built->uck_DomainCount, uacClockRateTotal(built), NULL);
}

/**
 * uacClockPack() - Copy a built table into a table of its exact size: the
 * domains, the map from streams to domains, and the rates, each domain's
 * rates following the previous domain's. Each domain is then pointed at its
 * rates in the new table.
 * @built: the table uacClockBuild() built; the caller can free it afterwards.
 * @packed: memory of uacClockPackedSize() bytes.
 */
void uacClockPack(const struct UacClockTable *built, struct UacClockTable *packed)
{
    memset(packed, 0, uacClockPackedSize(built));
    uacClockLayout(built->uck_StreamCount, built->uck_DomainCount, uacClockRateTotal(built), packed);
    packed->uck_DomainCount = built->uck_DomainCount;
    memcpy(packed->uck_StreamDomain, built->uck_StreamDomain, built->uck_StreamCount * sizeof(UacDomainRef));
    ULONG *rates = packed->uck_RateStore;

    for(ULONG i = 0; i < built->uck_DomainCount; i++)
    {
        const struct UacDomain *domain = &built->uck_Domains[i];

        packed->uck_Domains[i] = *domain;
        packed->uck_Domains[i].udm_Rates = rates;
        memcpy(rates, domain->udm_Rates, domain->udm_RateCount * sizeof(*rates));
        rates += domain->udm_RateCount;
    }
}

/**
 * uacClockPin() - Read which pin a clock selector is set to (behaviour §4).
 * @walk: the walk.
 * @selector: the clock selector.
 *
 * A selector with only one pin is not asked. When the read fails, or gives 0
 * or a number above the selector's pin count, pin 1 is used.
 *
 * Return: the pin, numbered from 1.
 */
static UacPin uacClockPin(struct UacClockWalk *walk, const struct UacEntity *selector)
{
    struct UacAddress address = { .uad_Entity = selector->ue_ID, .uad_Kind = UACC_CLOCK_SELECTOR };
    LONG pin = 0;

    if(selector->ue_SourceCount <= 1)
    {
        return UAC_FIRST_PIN;
    }
    if(walk->ucw_Codec->uco_Get(walk->ucw_Context, &address, &pin))
    {
        return UAC_FIRST_PIN;
    }
    return ((pin > 0) && (pin <= selector->ue_SourceCount)) ? (UBYTE) pin : UAC_FIRST_PIN;
}

/**
 * uacClockPinOf() - Find which of a selector's pins connects to a given clock
 * source.
 * @selector: the clock selector.
 * @source: the clock source's ID.
 *
 * Return: the pin, numbered from 1; 0 when no pin connects to that source.
 */
static UacPin uacClockPinOf(const struct UacEntity *selector, UacEntityId source)
{
    for(ULONG pin = 0; pin < selector->ue_SourceCount; pin++)
    {
        if(selector->ue_Sources[pin] == source)
        {
            return (UBYTE) (pin + 1);
        }
    }
    return 0;
}

/**
 * uacClockChosen() - Find the pin the user chose for a selector in the
 * clock-source setting (design §14.1).
 * @walk: the walk.
 * @selector: the clock selector.
 *
 * There is no chosen pin when the setting doesn't mention this selector,
 * when the source it names is not connected to any of the selector's pins,
 * or when the quirk "no selector writes" applies. The selector then stays on
 * the pin it is set to.
 *
 * Return: the chosen pin, numbered from 1; 0 when there is none.
 */
static UacPin uacClockChosen(const struct UacClockWalk *walk, const struct UacEntity *selector)
{
    if(!walk->ucw_Choices || (walk->ucw_Function->uf_Quirks.uq_Bits & UACQ_NO_SELECTOR_WRITE))
    {
        return 0;
    }
    for(ULONG i = 0; i < UAC_CLOCK_SETTINGS; i++)
    {
        const struct UacClockSetting *choice = &walk->ucw_Choices[i];

        if((choice->ucs_Selector == selector->ue_ID) && choice->ucs_Source)
        {
            return uacClockPinOf(selector, choice->ucs_Source);
        }
    }
    return 0;
}

/**
 * uacClockVisit() - Handle one entity on a clock path; the graph walk calls
 * this for each entity it reaches. At a clock source the walk ends and the
 * source is recorded. At a selector the selector and its pin are recorded,
 * and the walk follows that pin only. A multiplier is passed through.
 * @context: the walk (struct UacClockWalk).
 * @entity: the entity reached.
 * @from: unused.
 *
 * A path with more than UAC_MAX_PATH selectors ends without a source, so the
 * terminal gets no domain, just as when the path loops.
 *
 * Return: UACG_STOP at a clock source, or when the path is too long; the pin
 * to follow, numbered from 1, at a selector; UACG_FOLLOW_ALL at a multiplier.
 */
static LONG uacClockVisit(APTR context, const struct UacEntity *entity, const struct UacEntity *from)
{
    struct UacClockWalk *walk = context;
    struct UacDomain *domain = &walk->ucw_Domain;

    (void) from;
    if(entity->ue_Kind == UACE_CLOCK_SOURCE)
    {
        domain->udm_Source = entity->ue_ID;
        return UACG_STOP;
    }
    if(entity->ue_Kind != UACE_CLOCK_SELECTOR)
    {
        return UACG_FOLLOW_ALL;
    }
    if(domain->udm_PathLength == UAC_MAX_PATH)
    {
        return UACG_STOP;
    }
    UBYTE chosen = uacClockChosen(walk, entity);
    struct UacPathStep *step = &domain->udm_Path[domain->udm_PathLength++];

    step->ups_Selector = entity->ue_ID;
    step->ups_Pin = chosen ? chosen : uacClockPin(walk, entity);
    step->ups_Chosen = chosen ? TRUE : FALSE;
    return step->ups_Pin;
}

/**
 * uacClockRates() - Read the rates a domain's clock source can run at, from
 * its RANGE answer. With the quirk "48 kHz only" the source is not asked,
 * and 48 kHz is its one rate (behaviour §5). When the RANGE request fails,
 * the domain has no rates, and its streams get no modes.
 * @walk: the walk, with the scratch the RANGE answer is read into.
 * @domain: the domain.
 * @rates: where its rates go, with room for UAC_MAX_RATES.
 */
static void uacClockRates(struct UacClockWalk *walk, struct UacDomain *domain, ULONG *rates)
{
    struct UacAddress address = { .uad_Entity = domain->udm_Source, .uad_Kind = UACC_CLOCK_FREQUENCY };
    ULONG count = 0;

    if(walk->ucw_Function->uf_Quirks.uq_Bits & UACQ_RATE_48K_ONLY)
    {
        rates[0] = UAC_FALLBACK_RATE;
        domain->udm_RateCount = 1;
        return;
    }
    if(!walk->ucw_Codec->uco_Range(walk->ucw_Context, &address, walk->ucw_Subranges, UAC_MAX_SUBRANGES, &count))
    {
        domain->udm_RateCount = uacRatesFromSubranges(walk->ucw_Subranges, count, rates);
    }
}

/**
 * uacClockRead() - Read a new domain's state at bind: whether its rate can be
 * set, the rate it runs at now (CUR), and, when the source has a validity
 * control, whether it is valid. Validity is only shown, never acted on
 * (arch §7.3).
 * @walk: the walk.
 * @domain: the domain.
 */
static void uacClockRead(struct UacClockWalk *walk, struct UacDomain *domain)
{
    const struct UacFunction *function = walk->ucw_Function;
    const struct UacControl *frequency = uacFindControl(function, domain->udm_Source, UACC_CLOCK_FREQUENCY, 0);
    struct UacAddress address = { .uad_Entity = domain->udm_Source, .uad_Kind = UACC_CLOCK_FREQUENCY };
    LONG value = 0;

    domain->udm_Programmable = (frequency && (frequency->uct_Access & UACA_WRITE)) ? TRUE : FALSE;
    if(!walk->ucw_Codec->uco_Get(walk->ucw_Context, &address, &value))
    {
        domain->udm_Current = (ULONG) value;
    }
    domain->udm_Valid = UACCV_NOT_READ;
    address.uad_Kind = UACC_CLOCK_VALIDITY;
    if(uacFindControl(function, domain->udm_Source, UACC_CLOCK_VALIDITY, 0) &&
       !walk->ucw_Codec->uco_Get(walk->ucw_Context, &address, &value))
    {
        domain->udm_Valid = value ? UACCV_VALID : UACCV_INVALID;
    }
}

/**
 * uacClockFind() - Find the domain for a clock source, if there is one yet.
 * @table: the table being built.
 * @source: the clock source's ID.
 *
 * Return: the domain's index plus 1; 0 when no domain has that source yet.
 */
static UacDomainRef uacClockFind(const struct UacClockTable *table, UacEntityId source)
{
    for(ULONG i = 0; i < table->uck_DomainCount; i++)
    {
        if(table->uck_Domains[i].udm_Source == source)
        {
            return (UacDomainRef) UAC_REF(i);
        }
    }
    return 0;
}

/**
 * uacClockEarlier() - Find the first stream on a stream's terminal, so that
 * the terminal's clock path is walked, and its selectors read, once.
 * @function: the function.
 * @index: the stream's index in uf_Streams.
 *
 * Return: that stream's index; @index when the stream is the first.
 */
static ULONG uacClockEarlier(const struct UacFunction *function, ULONG index)
{
    ULONG first = 0;

    while(function->uf_Streams[first].usi_Terminal != function->uf_Streams[index].usi_Terminal)
    {
        first++;
    }
    return first;
}

/**
 * uacClockWalked() - Walk a terminal's clock path into the walk's domain.
 * @walk: the walk, set up for this function.
 * @terminal: the terminal's ID.
 *
 * Return: TRUE if the path ends at a clock source; FALSE when it loops,
 * reaches none, or is too long (see uacClockVisit()).
 */
static BOOL uacClockWalked(struct UacClockWalk *walk, UacEntityId terminal)
{
    static const struct UacVisitor Visitor =
    {
        .uv_Visit = uacClockVisit,
        .uv_Direction = UACG_CLOCK,
        .uv_LoopPolicy = UACG_LOOP_FAILS,
    };

    memset(&walk->ucw_Domain, 0, sizeof(walk->ucw_Domain));
    return (uacGraphWalk(walk->ucw_Function, terminal, &Visitor, walk) == UACG_STOPPED) && walk->ucw_Domain.udm_Source;
}

/**
 * uacClockStream() - Find the domain of one stream: walk its terminal's
 * clock path, and create a domain when the source it reaches is new.
 * @walk: the walk, set up for this function.
 * @table: the table being built.
 * @index: the stream's index in uf_Streams.
 *
 * A stream on the terminal of an earlier one is on that stream's domain.
 * When the path fails (uacClockWalked()), the stream gets no domain, and so
 * no modes.
 */
static void uacClockStream(struct UacClockWalk *walk, struct UacClockTable *table, ULONG index)
{
    ULONG earlier = uacClockEarlier(walk->ucw_Function, index);

    if(earlier != index)
    {
        table->uck_StreamDomain[index] = table->uck_StreamDomain[earlier];
        return;
    }
    if(!uacClockWalked(walk, walk->ucw_Function->uf_Streams[index].usi_Terminal))
    {
        return;
    }
    UBYTE known = uacClockFind(table, walk->ucw_Domain.udm_Source);

    if(!known)
    {
        struct UacDomain *domain = &table->uck_Domains[table->uck_DomainCount];
        ULONG *rates = table->uck_RateStore + table->uck_DomainCount * UAC_MAX_RATES;

        *domain = walk->ucw_Domain;
        domain->udm_Rates = rates;
        uacClockRates(walk, domain, rates);
        uacClockRead(walk, domain);
        known = (UBYTE) ++table->uck_DomainCount;
    }
    table->uck_StreamDomain[index] = known;
}

/**
 * uacClockBuild() - Build a function's clock table at bind (design §6.1): a
 * domain for each clock source its streaming terminals reach. A selector
 * the clock-source setting mentions is followed on the chosen pin; any other
 * selector is followed on the pin it is set to. A function whose rate is
 * set on its endpoints has no clock entities to walk: its domains are made
 * from its alternates' rates (uacClockBuildEndpoints()).
 * @function: the function.
 * @codec: the codec that sends the requests.
 * @context: the codec's context.
 * @choices: the clock-source setting, UAC_CLOCK_SETTINGS entries; or NULL.
 * @subranges: scratch for the RANGE answers, UAC_MAX_SUBRANGES entries; the
 *             caller frees it once this returns.
 * @table: memory of uacClockSize() bytes for the table; uacClockPack() then
 *         copies the table into memory of its exact size.
 */
void uacClockBuild(const struct UacFunction *function, const struct UacCodec *codec, APTR context,
                   const struct UacClockSetting *choices, struct UacSubrange *subranges, struct UacClockTable *table)
{
    struct UacClockWalk walk =
    {
        .ucw_Function = function,
        .ucw_Codec = codec,
        .ucw_Context = context,
        .ucw_Choices = choices,
        .ucw_Subranges = subranges,
    };

    memset(table, 0, uacClockSize(function));
    uacClockLayout(function->uf_StreamCount, function->uf_StreamCount, function->uf_StreamCount * UAC_MAX_RATES, table);
    if(function->uf_RateTarget == UACT_ENDPOINT)
    {
        uacClockBuildEndpoints(function, subranges, table);
        return;
    }
    for(ULONG i = 0; i < function->uf_StreamCount; i++)
    {
        uacClockStream(&walk, table, i);
    }
}

/* A domain is idle until its first stream opens, and runs until its last one closes */
const struct ClsTransition UacDomainMachine[] =
{
    { UACKS_IDLE, UACKE_FIRST, UACKS_RUNNING },
    { UACKS_RUNNING, UACKE_JOIN, UACKS_RUNNING },
    { UACKS_RUNNING, UACKE_LEAVE, UACKS_RUNNING },
    { UACKS_RUNNING, UACKE_LAST, UACKS_IDLE },
};

const ULONG UacDomainMachineSize = CLS_COUNT(UacDomainMachine);

/**
 * uacClockRate() - Read the rate a domain's clock source runs at now (CUR).
 * @call: the codec and function the request goes through.
 * @domain: the domain.
 * @rate: set to the rate, in Hz; 0 when the read failed.
 *
 * Return: 0, or the read's error; an incomplete answer counts as an error.
 */
static LONG uacClockRate(const struct UacClockCall *call, const struct UacDomain *domain, ULONG *rate)
{
    struct UacAddress address = { .uad_Entity = domain->udm_Source, .uad_Kind = UACC_CLOCK_FREQUENCY };
    LONG value = 0;
    LONG error = call->ucc_Codec->uco_Get(call->ucc_Context, &address, &value);

    *rate = (ULONG) value;
    return error;
}

/**
 * uacClockValidity() - Read whether a domain's clock source is valid, up to
 * a number of times, 100 ms apart, until it reads valid. A read that fails
 * ends the check, and the source counts as invalid. A source without a
 * validity control is not read.
 * @call: the codec, the function and the EP0 waits the reads go through.
 * @domain: the domain.
 * @tries: the most reads.
 *
 * Return: UACCV_VALID or UACCV_INVALID; the domain's validity as it was for
 * a source without the control.
 */
static enum UacClockValidity uacClockValidity(const struct UacClockCall *call, const struct UacDomain *domain,
                                              ULONG tries)
{
    struct UacAddress address = { .uad_Entity = domain->udm_Source, .uad_Kind = UACC_CLOCK_VALIDITY };
    LONG valid = 0;

    if(!uacFindControl(call->ucc_Function, domain->udm_Source, UACC_CLOCK_VALIDITY, 0))
    {
        return domain->udm_Valid;
    }
    for(ULONG i = 0; (i < tries) && !call->ucc_Codec->uco_Get(call->ucc_Context, &address, &valid); i++)
    {
        if(valid)
        {
            return UACCV_VALID;
        }
        if(i + 1 < tries)
        {
            call->ucc_Ep0->ce_Ops->ceo_Delay(call->ucc_Ep0->ce_Device, UAC_VALID_POLL);
        }
    }
    return UACCV_INVALID;
}

/**
 * uacClockValid() - Check whether a domain's clock source is valid as a
 * stream opens on it: read once; with the quirk "slow clock switch" every
 * 100 ms, up to 50 times, until it reads valid (behaviour §4). An invalid
 * source is counted but does not stop the stream (arch §7.3).
 * @call: the codec, the function and the EP0 waits the reads go through.
 * @domain: the domain.
 */
static void uacClockValid(const struct UacClockCall *call, struct UacDomain *domain)
{
    ULONG tries = (call->ucc_Function->uf_Quirks.uq_Bits & UACQ_SLOW_CLOCK) ? UAC_VALID_TRIES : 1;
    BOOL control = uacFindControl(call->ucc_Function, domain->udm_Source, UACC_CLOCK_VALIDITY, 0) ? TRUE : FALSE;

    domain->udm_Valid = uacClockValidity(call, domain, tries);
    domain->udm_Invalid += (control && (domain->udm_Valid == UACCV_INVALID)) ? 1 : 0;
}

/**
 * uacClockRecheck() - Read a clock source's validity again after its status
 * message said it changed (design §8.6, §12.4): once, without the slow
 * clock's polling, which would hold the binding task for seconds. The
 * supervisor then acts on it, and the Status page shows it.
 * @call: the codec, the function and the EP0 waits the reads go through.
 * @table: the clock table.
 * @source: the clock source's ID.
 */
void uacClockRecheck(const struct UacClockCall *call, struct UacClockTable *table, UacEntityId source)
{
    for(ULONG i = 0; i < table->uck_DomainCount; i++)
    {
        struct UacDomain *domain = &table->uck_Domains[i];

        if(domain->udm_Source == source)
        {
            domain->udm_Valid = uacClockValidity(call, domain, 1);
        }
    }
}

/**
 * uacClockSelectPin() - Set a selector to the pin the user chose, and read
 * it back to check that it took (behaviour §4).
 * @call: the codec and function the requests go through.
 * @step: the path step: the selector and its chosen pin.
 *
 * Return: TRUE when the selector is now on that pin; FALSE when its control
 * can't be written, the write fails, or it reads back another pin.
 */
static BOOL uacClockSelectPin(const struct UacClockCall *call, const struct UacPathStep *step)
{
    struct UacAddress address = { .uad_Entity = step->ups_Selector, .uad_Kind = UACC_CLOCK_SELECTOR };
    const struct UacControl *control = uacFindControl(call->ucc_Function, step->ups_Selector, UACC_CLOCK_SELECTOR, 0);
    LONG back = 0;

    if(!control || !(control->uct_Access & UACA_WRITE) ||
       call->ucc_Codec->uco_Set(call->ucc_Context, &address, step->ups_Pin))
    {
        return FALSE;
    }
    return !call->ucc_Codec->uco_Get(call->ucc_Context, &address, &back) && (back == step->ups_Pin);
}

/**
 * uacClockSelect() - Set each selector on a domain's path that has a chosen
 * pin to that pin, as the domain's first stream opens. A selector that
 * doesn't take its pin is counted, and the stream goes on.
 * @call: the codec and function the requests go through.
 * @domain: the domain.
 */
static void uacClockSelect(const struct UacClockCall *call, struct UacDomain *domain)
{
    for(ULONG i = 0; i < domain->udm_PathLength; i++)
    {
        if(domain->udm_Path[i].ups_Chosen && !uacClockSelectPin(call, &domain->udm_Path[i]))
        {
            domain->udm_Unselected++;
        }
    }
}

/**
 * uacClockWrites() - Decide whether the rate has to be written: when the
 * current rate can't be read, when it differs from the one wanted, and
 * always with the quirk "full re-setup".
 * @call: the codec and function the request goes through.
 * @domain: the domain; its rate can be set.
 * @rate: the rate wanted.
 * @current: set to the current rate read (CUR).
 *
 * Return: TRUE when the rate has to be written.
 */
static BOOL uacClockWrites(const struct UacClockCall *call, struct UacDomain *domain, ULONG rate, ULONG *current)
{
    BOOL always = (call->ucc_Function->uf_Quirks.uq_Bits & UACQ_FULL_RESETUP) ? TRUE : FALSE;

    return uacClockRate(call, domain, current) || always || (*current != rate);
}

/**
 * uacClockSet() - Set a domain's rate as its first stream opens (design
 * §6.2): set the chosen selector pins, read the current rate, write the new
 * one only when needed, read it back, then check validity.
 * @call: the codec, the function and the EP0 waits the requests go through.
 * @domain: the domain.
 * @rate: the rate wanted, one of the domain's.
 *
 * The rate is not written when the source's rate can't be set, or with the
 * quirk "clock fixed". With the quirk "full re-setup" it is written even
 * when it already matches, because those devices forget their settings when
 * a stream stops (behaviour §8). A rate that reads back differently is
 * counted, but does not stop the stream (arch §7.3).
 *
 * Return: 0, or the error of a write that failed.
 */
static LONG uacClockSet(const struct UacClockCall *call, struct UacDomain *domain, ULONG rate)
{
    struct UacAddress address = { .uad_Entity = domain->udm_Source, .uad_Kind = UACC_CLOCK_FREQUENCY };
    BOOL fixed = !domain->udm_Programmable || (call->ucc_Function->uf_Quirks.uq_Bits & UACQ_CLOCK_FIXED);
    ULONG current = 0;

    uacClockSelect(call, domain);
    if(!fixed && uacClockWrites(call, domain, rate, &current))
    {
        LONG error = call->ucc_Codec->uco_Set(call->ucc_Context, &address, (LONG) rate);

        if(error)
        {
            return error;
        }
        domain->udm_Mismatches += (uacClockRate(call, domain, &current) || (current != rate)) ? 1 : 0;
    }
    domain->udm_Current = fixed ? domain->udm_Current : current;
    uacClockValid(call, domain);
    return 0;
}

/**
 * uacClockOpen() - Open a stream on a domain (design §6.3). The first stream
 * sets the domain's rate; any later one runs at the rate already set. An
 * endpoint domain has no source to set: each stream's endpoint is told the
 * rate once the stream is on the domain (uacClockEndpointRate()).
 * @call: the codec, the function and the EP0 waits the requests go through.
 * @domain: the domain.
 * @rate: the rate the stream asks for.
 * @running: set to the rate the stream will run at.
 *
 * Return: 0, or the error of writing the rate; the domain then stays idle.
 */
LONG uacClockOpen(const struct UacClockCall *call, struct UacDomain *domain, ULONG rate, ULONG *running)
{
    if(domain->udm_State == UACKS_IDLE)
    {
        LONG error = domain->udm_Source ? uacClockSet(call, domain, rate) : 0;

        if(error)
        {
            return error;
        }
        clsTransition(UacDomainMachine, UacDomainMachineSize, &domain->udm_State, UACKE_FIRST);
        domain->udm_Running = rate;
    }
    else
    {
        clsTransition(UacDomainMachine, UacDomainMachineSize, &domain->udm_State, UACKE_JOIN);
    }
    domain->udm_Open++;
    *running = domain->udm_Running;
    return 0;
}

/**
 * uacClockClose() - Close a stream on a domain. When the last one closes, the
 * domain goes idle and its running rate is cleared.
 * @domain: the domain; a stream is open on it.
 */
void uacClockClose(struct UacDomain *domain)
{
    domain->udm_Open--;
    clsTransition(UacDomainMachine, UacDomainMachineSize, &domain->udm_State,
                  domain->udm_Open ? UACKE_LEAVE : UACKE_LAST);
    domain->udm_Running = domain->udm_Open ? domain->udm_Running : 0;
}
