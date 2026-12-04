/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: endpoint clock domains
 *----------------------------------------------------------------------------
 * Ports; the terms are explained in uac_clock.h. For a function whose rate
 * is set on its streams' data endpoints (ADC 1.0 §5.2.3.2.3.1), which has
 * no clock entities.
 *
 * At bind the domains are made from the descriptors, without a request: a
 * stream's rates are those its alternates list, and a playback stream
 * shares its domain with a record stream that carries every one of its
 * rates. Playback then never loses a rate to its record half, and a record
 * stream that carries less runs on a domain of its own.
 *
 * At open each stream's endpoint is told the domain's rate, at every open
 * (behaviour §8), and asked for it back once.
 */

#include "clock/uac_clock.h"
#include "quirks/uac_quirks.h"

#define UAC_READBACK_FAILURES 3    /* failed read-backs after which the binding reads back no more (behaviour §5) */

/**
 * uacEndpointSubranges() - Give an alternate's own rates as subranges: a
 * listed rate is a subrange of one value, a range a continuous one.
 * @alt: the alternate.
 * @subranges: where they go.
 * @room: how many fit.
 *
 * Return: the subranges written.
 */
static ULONG uacEndpointSubranges(const struct UacAlt *alt, struct UacSubrange *subranges, ULONG room)
{
    ULONG count = 0;

    if((alt->ua_Flags & UACAF_RATE_RANGE) && room)
    {
        subranges[0] = (struct UacSubrange) { (LONG) alt->ua_Rates[0], (LONG) alt->ua_Rates[1], 1 };
        return 1;
    }
    for(; (count < alt->ua_RateCount) && (count < room); count++)
    {
        subranges[count] = (struct UacSubrange) { (LONG) alt->ua_Rates[count], (LONG) alt->ua_Rates[count], 0 };
    }
    return count;
}

/**
 * uacEndpointSettable() - Tell whether a stream's rate can be set: one of
 * its usable alternates has the sampling frequency control on its endpoint.
 * @function: the model.
 * @stream: the stream.
 *
 * Return: TRUE if it can.
 */
static BOOL uacEndpointSettable(const struct UacFunction *function, const struct UacStreamIf *stream)
{
    for(ULONG i = 0; i < stream->usi_AltCount; i++)
    {
        const struct UacAlt *alt = &function->uf_Alts[stream->usi_FirstAlt + i];

        if((alt->ua_Unusable == UACU_USABLE) && (alt->ua_Flags & UACAF_RATE_CONTROL))
        {
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * uacEndpointRates() - List the rates of a stream: those its usable
 * alternates list between them, the standard rates inside a range, sorted,
 * none above UAC_TOP_RATE.
 * @function: the model.
 * @stream: the stream.
 * @subranges: scratch, UAC_MAX_SUBRANGES entries.
 * @rates: where they go, with room for UAC_MAX_RATES.
 *
 * Return: how many.
 */
static ULONG uacEndpointRates(const struct UacFunction *function, const struct UacStreamIf *stream,
                              struct UacSubrange *subranges, ULONG *rates)
{
    ULONG count = 0;

    for(ULONG i = 0; i < stream->usi_AltCount; i++)
    {
        const struct UacAlt *alt = &function->uf_Alts[stream->usi_FirstAlt + i];

        if(alt->ua_Unusable == UACU_USABLE)
        {
            count += uacEndpointSubranges(alt, &subranges[count], UAC_MAX_SUBRANGES - count);
        }
    }
    return uacRatesFromSubranges(subranges, count, rates);
}

/**
 * uacEndpointCarries() - Tell whether one sorted rate list holds every rate
 * of another.
 * @rates: the list.
 * @count: its length.
 * @wanted: the rates it has to hold.
 * @wantedCount: how many.
 *
 * Return: TRUE if it holds them all.
 */
static BOOL uacEndpointCarries(const ULONG *rates, ULONG count, const ULONG *wanted, ULONG wantedCount)
{
    for(ULONG i = 0; i < wantedCount; i++)
    {
        if(!uacRateListed(rates, count, wanted[i]))
        {
            return FALSE;
        }
    }
    return TRUE;
}

/* The state of making a function's endpoint domains */
struct UacEndpointBuild
{
    const struct UacFunction *ueb_Function;   /* the function */
    struct UacSubrange *ueb_Subranges;        /* scratch for one stream's rates, UAC_MAX_SUBRANGES entries */
    struct UacClockTable *ueb_Table;          /* the table being built */
};

/**
 * uacEndpointSlot() - Give the rate store's room for the next domain: the
 * domain's own once it is added, scratch until then.
 * @build: the build.
 *
 * Return: room for UAC_MAX_RATES rates.
 */
static ULONG *uacEndpointSlot(const struct UacEndpointBuild *build)
{
    return build->ueb_Table->uck_RateStore + build->ueb_Table->uck_DomainCount * UAC_MAX_RATES;
}

/**
 * uacEndpointDomain() - Give a stream a domain of its own, if it has a
 * rate: a stream without one gets no domain, and so no modes.
 * @build: the build.
 * @index: the stream's index in uf_Streams.
 *
 * Return: the domain, or NULL for a stream without rates.
 */
static struct UacDomain *uacEndpointDomain(struct UacEndpointBuild *build, ULONG index)
{
    struct UacClockTable *table = build->ueb_Table;
    struct UacDomain *domain = &table->uck_Domains[table->uck_DomainCount];
    const struct UacStreamIf *stream = &build->ueb_Function->uf_Streams[index];
    ULONG *rates = uacEndpointSlot(build);
    ULONG count = uacEndpointRates(build->ueb_Function, stream, build->ueb_Subranges, rates);

    if(!count)
    {
        return NULL;
    }
    domain->udm_Rates = rates;
    domain->udm_RateCount = count;
    domain->udm_Programmable = uacEndpointSettable(build->ueb_Function, stream);
    domain->udm_Valid = UACCV_NOT_READ;
    table->uck_StreamDomain[index] = (UacDomainRef) ++table->uck_DomainCount;
    return domain;
}

/**
 * uacEndpointPartner() - Put a record stream on a playback stream's domain:
 * the first that has none yet and carries every rate of the playback
 * stream (the pairing rule).
 * @build: the build.
 * @domain: the playback stream's domain, the last one added.
 */
static void uacEndpointPartner(struct UacEndpointBuild *build, const struct UacDomain *domain)
{
    const struct UacFunction *function = build->ueb_Function;
    struct UacClockTable *table = build->ueb_Table;

    for(ULONG i = 0; i < function->uf_StreamCount; i++)
    {
        const struct UacStreamIf *stream = &function->uf_Streams[i];

        if((stream->usi_Direction != UACDIR_IN) || table->uck_StreamDomain[i])
        {
            continue;
        }
        /* a record stream leaves room for a domain: the slot after the last one is free to try its rates in */
        ULONG *rates = uacEndpointSlot(build);
        ULONG count = uacEndpointRates(function, stream, build->ueb_Subranges, rates);

        if(uacEndpointCarries(rates, count, domain->udm_Rates, domain->udm_RateCount))
        {
            table->uck_StreamDomain[i] = (UacDomainRef) table->uck_DomainCount;
            return;
        }
    }
}

/**
 * uacClockBuildEndpoints() - Make the domains of a function whose rate is
 * set on its endpoints (design §6.4): one per playback stream, shared with
 * the record stream the pairing rule gives it, then one per record stream
 * left over. Streams are taken in the model's order, each record stream
 * once.
 * @function: the function.
 * @subranges: scratch, UAC_MAX_SUBRANGES entries.
 * @table: the table, laid out and cleared.
 */
void uacClockBuildEndpoints(const struct UacFunction *function, struct UacSubrange *subranges,
                            struct UacClockTable *table)
{
    struct UacEndpointBuild build = { function, subranges, table };

    for(ULONG i = 0; i < function->uf_StreamCount; i++)
    {
        const struct UacDomain *domain = (function->uf_Streams[i].usi_Direction == UACDIR_OUT)
                                       ? uacEndpointDomain(&build, i) : NULL;

        if(domain)
        {
            uacEndpointPartner(&build, domain);
        }
    }
    for(ULONG i = 0; i < function->uf_StreamCount; i++)
    {
        if(!table->uck_StreamDomain[i] && (function->uf_Streams[i].usi_Direction == UACDIR_IN))
        {
            uacEndpointDomain(&build, i);
        }
    }
}

/**
 * uacEndpointReadBack() - Ask an endpoint for the rate just set, once
 * (behaviour §5). A rate that reads back otherwise is counted, never fatal
 * (arch §7.3). After UAC_READBACK_FAILURES failed reads, or one that gives
 * 0, the binding reads back no more: such a device has no rate to read. A
 * device known for it is never asked (UACQ_NO_RATE_READBACK).
 * @call: the codec the request goes through.
 * @table: the clock table: the binding's read-back state.
 * @domain: the stream's domain, running.
 * @address: the endpoint's sampling frequency control.
 */
static void uacEndpointReadBack(const struct UacClockCall *call, struct UacClockTable *table, struct UacDomain *domain,
                                const struct UacAddress *address)
{
    LONG value = 0;

    if(table->uck_ReadbackOff || (call->ucc_Function->uf_Quirks.uq_Bits & UACQ_NO_RATE_READBACK))
    {
        return;
    }
    if(call->ucc_Codec->uco_Get(call->ucc_Context, address, &value))
    {
        table->uck_ReadbackOff = (++table->uck_ReadbackFailures >= UAC_READBACK_FAILURES) ? TRUE : FALSE;
        return;
    }
    if(!value)
    {
        table->uck_ReadbackOff = TRUE;
        return;
    }
    domain->udm_Current = (ULONG) value;
    domain->udm_Mismatches += ((ULONG) value != domain->udm_Running) ? 1 : 0;
}

/**
 * uacEndpointOneRate() - Tell whether an alternate can run at one rate only.
 * @alt: the alternate.
 *
 * Return: TRUE if it lists a single rate.
 */
static BOOL uacEndpointOneRate(const struct UacAlt *alt)
{
    return !(alt->ua_Flags & UACAF_RATE_RANGE) && (alt->ua_RateCount == 1);
}

/**
 * uacClockEndpointRate() - Tell a stream's data endpoint the rate its
 * domain runs at, as the stream opens (design §6.4): at every open, as some
 * devices forget it when a stream stops (behaviour §8).
 * @call: the codec and function the requests go through.
 * @table: the clock table.
 * @domain: the stream's domain, running.
 * @alt: the alternate the stream is opened on, selected; not looked at on
 *       a domain with a clock source, whose open may come before the plan.
 *
 * Nothing is sent on a domain with a clock source, whose rate is the
 * source's; to an endpoint without the sampling frequency control; or with
 * the quirk "clock fixed", for a device that advertises a control it lacks
 * (behaviour §5).
 *
 * An alternate with a single rate runs at it whether the write is taken
 * or not: its failure is passed over, and nothing is read back.
 *
 * Return: 0, or the error of a write that failed on an alternate with more
 * than one rate.
 */
LONG uacClockEndpointRate(const struct UacClockCall *call, struct UacClockTable *table, struct UacDomain *domain,
                          const struct UacAlt *alt)
{
    BOOL fixed = (call->ucc_Function->uf_Quirks.uq_Bits & UACQ_CLOCK_FIXED) ? TRUE : FALSE;

    if(domain->udm_Source || !(alt->ua_Flags & UACAF_RATE_CONTROL) || fixed)
    {
        return 0;
    }
    struct UacAddress address = { .uad_Kind = UACC_CLOCK_FREQUENCY, .uad_Endpoint = alt->ua_Data.uep_Address };
    LONG error = call->ucc_Codec->uco_Set(call->ucc_Context, &address, (LONG) domain->udm_Running);

    if(error)
    {
        return uacEndpointOneRate(alt) ? 0 : error;
    }
    uacEndpointReadBack(call, table, domain, &address);
    return 0;
}
