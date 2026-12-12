/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the Status page's commands
 *----------------------------------------------------------------------------
 * Ports (design §14.6). See uac_watch.h.
 */

#include <stdint.h>
#include <string.h>

#include "binding/uac_controls.h"
#include "binding/uac_watch.h"
#include "common/cls_count.h"
#include "common/cls_limits.h"
#include "common/cls_time.h"
#include "model/uac_kinds.h"
#include "model/uac_wire.h"

#define UAC_TENTHS_PER_MS       10              /* the latency's unit: a tenth of a millisecond */
#define UAC_PPM_MILLION         1000000         /* parts in a million */
#define UAC_PPM_LIMIT           999999          /* the largest offset shown: a device that far off is no clock */
#define UAC_MOST_INTERVALS      8000            /* service intervals a second at most: high speed's microframes */
#define UAC_MEASURE_SECONDS     600             /* the longest implicit window measured; a longer one starts again */
/* the largest base uacSnapshotPpm() takes: the implicit window's counts x the rate, or a feedback value */
#define UAC_MEASURE_BASE_MOST   ((uint64_t) UAC_MOST_INTERVALS * UAC_MEASURE_SECONDS * UAC_TOP_RATE)
#define UAC_CONNECTOR_CHANNELS  0xff            /* a connector's first byte: its channels in use (behaviour §12) */

_Static_assert(UAC_MEASURE_BASE_MOST >= CLS_ULONG_MAX, "a feedback value is within the bound too");
_Static_assert(UAC_MEASURE_BASE_MOST <= UINT64_MAX / UAC_PPM_MILLION, "an offset below the base x a million fits");

/* The kinds the Status page shows and the poll reads: jacks and signal */
static const enum UacControlKind WatchedKinds[] =
{
    UACC_CONNECTOR, UACC_COPY_PROTECT, UACC_OVERLOAD, UACC_UNDERFLOW, UACC_OVERFLOW
};

/**
 * uacWatched() - Tell whether the Status page shows a kind.
 * @kind: a UACC_* kind.
 *
 * Return: TRUE if it does.
 */
static BOOL uacWatched(enum UacControlKind kind)
{
    for(ULONG i = 0; i < CLS_COUNT(WatchedKinds); i++)
    {
        if(WatchedKinds[i] == kind)
        {
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * uacBindingPoll() - Read the jack and signal rows again (design §14.6), as
 * the glue's timer does once a second while the page watches. A change goes
 * through the cache, so a waiting CTRL_WAIT returns.
 * @binding: the binding, ready.
 *
 * Return: the rows read.
 */
ULONG uacBindingPoll(struct UacBinding *binding)
{
    struct UacControlCache *cache = &binding->ub_Controls;
    ULONG reads = 0;

    for(ULONG i = 0; cache->ucc_Rows && (i < cache->ucc_Count); i++)
    {
        if(uacWatched(binding->ub_Function->uf_Controls[i].uct_Kind) && !(cache->ucc_Rows[i].ucr_Flags & UACRF_ALONE))
        {
            uacControlRead(cache, i);
            reads++;
        }
    }
    return reads;
}

/**
 * uacCommandWatch() - UACCMD_WATCH (design §14.6): turn the poll on or off;
 * on reads the rows at once, so the page starts current.
 * @binding: the binding.
 * @command: the command.
 *
 * Return: 0.
 */
LONG uacCommandWatch(struct UacBinding *binding, struct UacCommand *command)
{
    binding->ub_Watching = command->ucd_Arguments.ucd_Watch.uwt_On ? TRUE : FALSE;
    if(binding->ub_Watching)
    {
        uacBindingPoll(binding);
    }
    return 0;
}

/**
 * uacSnapshotSpeaker() - Tell whether an entity is a speaker terminal: a
 * failed connector read on one means connected (behaviour §12).
 * @function: the model.
 * @id: the entity.
 *
 * Return: TRUE for a speaker.
 */
static BOOL uacSnapshotSpeaker(const struct UacFunction *function, UacEntityId id)
{
    const struct UacEntity *entity = uacFindEntity(function, id);

    return entity && (entity->ue_Kind == UACE_OUTPUT_TERMINAL) && (entity->ue_TerminalType == TERMT_OUTPUT_SPEAKER);
}

/**
 * uacSnapshotRow() - Copy a jack or signal row from the cache.
 * @binding: the binding.
 * @index: the row.
 * @row: filled.
 */
static void uacSnapshotRow(const struct UacBinding *binding, ULONG index, struct UacStatusRow *row)
{
    const struct UacControl *control = &binding->ub_Function->uf_Controls[index];
    const struct UacControlRow *state = &binding->ub_Controls.ucc_Rows[index];
    const struct UacEntity *entity = uacFindEntity(binding->ub_Function, control->uct_Entity);

    BOOL connector = (control->uct_Kind == UACC_CONNECTOR);
    BOOL read = (state->ucr_Flags & UACRF_VALUE) && !(state->ucr_Flags & UACRF_DEFAULT);
    BOOL speaker = !read && connector && uacSnapshotSpeaker(binding->ub_Function, control->uct_Entity);
    BOOL terminal = entity && ((entity->ue_Kind == UACE_INPUT_TERMINAL) || (entity->ue_Kind == UACE_OUTPUT_TERMINAL));

    row->usr_Value = connector ? (state->ucr_Value & UAC_CONNECTOR_CHANNELS) : state->ucr_Value;
    row->usr_Entity = control->uct_Entity;
    row->usr_Kind = control->uct_Kind;
    row->usr_Channel = control->uct_Channel;
    row->usr_Flags = (UBYTE) ((read ? UACSR_KNOWN : 0) | (speaker ? UACSR_KNOWN | UACSR_ASSUMED : 0) |
                              (terminal ? UACSR_TERMINAL : 0));
}

/**
 * uacSnapshotRows() - Copy the jack and signal rows, as many as fit.
 * @binding: the binding.
 * @snapshot: the snapshot.
 */
static void uacSnapshotRows(const struct UacBinding *binding, struct UacStatusSnapshot *snapshot)
{
    const struct UacControlCache *cache = &binding->ub_Controls;

    for(ULONG i = 0; cache->ucc_Rows && (i < cache->ucc_Count) && (snapshot->uss_RowCount < UAC_STATUS_ROWS); i++)
    {
        if(uacWatched(binding->ub_Function->uf_Controls[i].uct_Kind))
        {
            uacSnapshotRow(binding, i, &snapshot->uss_Rows[snapshot->uss_RowCount++]);
        }
    }
}

/**
 * uacSnapshotDomains() - Copy the clock domains, as many as fit.
 * @binding: the binding.
 * @snapshot: the snapshot.
 */
static void uacSnapshotDomains(const struct UacBinding *binding, struct UacStatusSnapshot *snapshot)
{
    const struct UacClockTable *table = binding->ub_Clocks;
    ULONG count = !table ? 0 : (table->uck_DomainCount < UAC_STATUS_DOMAINS) ? table->uck_DomainCount
                                                                              : UAC_STATUS_DOMAINS;

    for(ULONG i = 0; i < count; i++)
    {
        const struct UacDomain *domain = &table->uck_Domains[i];
        struct UacStatusDomain *out = &snapshot->uss_Domains[i];

        out->usd_Rate = domain->udm_Running ? domain->udm_Running : domain->udm_Current;
        out->usd_Source = domain->udm_Source;
        out->usd_Valid = domain->udm_Valid;
        out->usd_Open = (UBYTE) domain->udm_Open;
        for(ULONG step = 0; step < domain->udm_PathLength; step++)
        {
            out->usd_Chosen |= domain->udm_Path[step].ups_Chosen;
        }
    }
    snapshot->uss_DomainCount = (UBYTE) count;
}

/**
 * uacSnapshotPpm() - Give an offset in parts per million: offset x 1000000
 * / base, in 64 bits.
 * @difference: the offset.
 * @base: what it is an offset from, at most UAC_MEASURE_BASE_MOST, so the
 *        product fits.
 *
 * Return: the ppm; +-UAC_PPM_LIMIT for an offset of the base or more, a
 * million ppm (and for a base of 0).
 */
static LONG uacSnapshotPpm(int64_t difference, uint64_t base)
{
    uint64_t magnitude = (uint64_t) ((difference < 0) ? -difference : difference);
    LONG ppm = (magnitude < base) ? (LONG) (magnitude * UAC_PPM_MILLION / base) : UAC_PPM_LIMIT;

    return (difference < 0) ? -ppm : ppm;
}

/**
 * uacMeasureImplicit() - Measure the device clock from the frames an
 * implicit partner counted since the last snapshot, against the frames the
 * nominal rate gives in as many intervals; then start the next window.
 * @measure: the last snapshot's counters, set to these.
 * @play: the playback.
 * @rate: the nominal rate.
 * @ppm: set to the measurement.
 *
 * Both sides are taken times the intervals a second, so neither is divided:
 * the frames given x the intervals, against the counts x the rate.
 *
 * Return: TRUE with a measurement; FALSE for no counts, or a window longer
 * than UAC_MEASURE_SECONDS (it starts again).
 */
static BOOL uacMeasureImplicit(struct UacMeasure *measure, const struct UacPlayback *play, ULONG rate, LONG *ppm)
{
    ULONG frames = play->upb_Counters.upc_PartnerFrames;
    ULONG counts = play->upb_Counters.upc_PartnerCounts;
    ULONG intervals = play->upb_PartnerNominal.unp_Intervals;
    ULONG newFrames = frames - measure->ume_Frames;
    ULONG newCounts = counts - measure->ume_Counts;
    uint64_t given = (uint64_t) newFrames * intervals;
    uint64_t expected = (uint64_t) newCounts * rate;
    BOOL usable = expected && (newCounts <= intervals * UAC_MEASURE_SECONDS);

    measure->ume_Frames = frames;
    measure->ume_Counts = counts;
    if(usable)
    {
        *ppm = uacSnapshotPpm((int64_t) given - (int64_t) expected, expected);
    }
    return usable;
}

/**
 * uacMeasure() - Measure an open pair's device clock (design §14.6): from
 * the latest feedback value (explicit), or from the partner's frames since
 * the last snapshot (implicit).
 * @binding: the binding: its windows.
 * @index: the pair.
 * @out: the pair's snapshot, its pacing set; usp_Ppm and usp_Measured set.
 */
static void uacMeasure(struct UacBinding *binding, ULONG index, struct UacStatusPair *out)
{
    const struct UacPlayback *play = &binding->ub_Pairs[index]->uop_Play;
    const struct UacFeedback *feedback = &play->upb_Feedback;
    LONG ppm = 0;

    if(out->usp_Pacing == UACPC_IMPLICIT)
    {
        out->usp_Measured = uacMeasureImplicit(&binding->ub_Measure[index], play, out->usp_Rate, &ppm);
    }
    else if((out->usp_Pacing == UACPC_EXPLICIT) && feedback->ufb_Accepted)
    {
        ppm = uacSnapshotPpm((int64_t) feedback->ufb_Latest - (int64_t) feedback->ufb_Nominal, feedback->ufb_Nominal);
        out->usp_Measured = TRUE;
    }
    out->usp_Ppm = ppm;
}

/**
 * uacSnapshotPair() - Copy an open pair's playback: state and format, the
 * ring's fill as latency, the device clock and counters.
 * @binding: the binding.
 * @index: the pair.
 * @out: filled.
 */
static void uacSnapshotPair(struct UacBinding *binding, ULONG index, struct UacStatusPair *out)
{
    const struct UacOpenPair *pair = binding->ub_Pairs[index];
    const struct UacPlayback *play = &pair->uop_Play;
    const struct UacAlt *alt = pair->uop_Plan.upl_Alt;
    ULONG rate = pair->uop_Setup.ups_Rate;
    ULONG frames = play->upb_FrameBytes ? uacPlayQueued(play) / play->upb_FrameBytes : 0;

    out->usp_Rate = rate;
    out->usp_Latency = rate ? frames * (CLS_MS_PER_SECOND * UAC_TENTHS_PER_MS) / rate : 0;
    out->usp_Underruns = play->upb_Counters.upc_Underruns;
    out->usp_Failed = play->upb_Counters.upc_Failed + play->upb_Counters.upc_PartnerFailed;
    out->usp_Pacing = pair->uop_Setup.ups_Pacing;
    out->usp_Rejected = (out->usp_Pacing == UACPC_EXPLICIT) ? play->upb_Feedback.ufb_Rejected : play->upb_Fifo.ufi_Dry;
    out->usp_Index = (UBYTE) index;
    out->usp_State = pair->uop_State;
    out->usp_Interface = pair->uop_Plan.upl_Stream->usi_Interface;
    out->usp_Alternate = alt->ua_Number;
    out->usp_Bits = alt->ua_Format.ufo_Bits;
    out->usp_Channels = alt->ua_Format.ufo_Channels;
    out->usp_Shift = play->upb_Feedback.ufb_Shift;
    out->usp_Records = play->upb_Capture.ucp_Ring ? TRUE : FALSE;
    out->usp_Recording = play->upb_Capture.ucp_Recording ? TRUE : FALSE;
    out->usp_Drifts = uacStreamDrifts(pair);
    out->usp_Overruns = play->upb_Capture.ucp_Counters.ucy_Overruns;
    uacMeasure(binding, index, out);
}

/**
 * uacCommandStatus() - UACCMD_STATUS (design §14.6): copy the snapshot. No
 * USB request; the counters are read without a lock, so one snapshot may
 * straddle two intervals (arch §5).
 * @binding: the binding.
 * @command: the command: the snapshot to fill.
 *
 * Return: 0.
 */
LONG uacCommandStatus(struct UacBinding *binding, struct UacCommand *command)
{
    struct UacStatusSnapshot *snapshot = command->ucd_Arguments.ucd_Status.ust_Snapshot;

    memset(snapshot, 0, sizeof(*snapshot));
    uacSnapshotRows(binding, snapshot);
    uacSnapshotDomains(binding, snapshot);
    for(ULONG i = 0; i < UAC_MAX_PAIRS; i++)
    {
        if(binding->ub_Pairs[i])
        {
            uacSnapshotPair(binding, i, &snapshot->uss_Pairs[snapshot->uss_PairCount++]);
        }
    }
    snapshot->uss_Ep0 = binding->ub_Ep0.ce_Counters;
    snapshot->uss_Watching = binding->ub_Watching;
    return 0;
}
