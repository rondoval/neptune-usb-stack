/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the Status page's snapshot
 *----------------------------------------------------------------------------
 * Pure (design §14.6). See uac_snapshot.h. Each writer's description shows
 * the lines it writes on the Status page. A line stays under about 48
 * characters: the page shows its text in a Floattext, which wraps a longer
 * line at the window's width, mid-phrase.
 */

#include "clock/uac_clock.h"
#include "common/cls_limits.h"
#include "diag/uac_diag.h"
#include "diag/uac_snapshot.h"
#include "model/uac_kinds.h"

#define UAC_TENTHS          10      /* tenths in one: latency and rates are written to a tenth */
#define UAC_HZ_PPM_LIMIT    5000    /* past this the rate isn't written: rate x ppm would leave 32 bits */
#define UAC_PPM_TENTHS      100000  /* tenths of a hertz in a rate x ppm product */

_Static_assert((ULONG) UAC_TOP_RATE * UAC_HZ_PPM_LIMIT <= (ULONG) CLS_LONG_MAX,
               "the device clock's rate x ppm fits a LONG at every rate the class offers");

/**
 * uacSnapshotTenths() - Write a number of tenths as "whole.tenth".
 * @strbuf: the string buffer.
 * @tenths: the number, not negative.
 */
static void uacSnapshotTenths(struct ClsStrBuf *strbuf, ULONG tenths)
{
    clsStrBufDecimal(strbuf, (LONG) (tenths / UAC_TENTHS));
    clsStrBufChar(strbuf, '.');
    clsStrBufDecimal(strbuf, (LONG) (tenths % UAC_TENTHS));
}

/**
 * uacSnapshotEntity() - Write "  terminal N" or "  unit N".
 * @strbuf: the string buffer.
 * @row: the row.
 */
static void uacSnapshotEntity(struct ClsStrBuf *strbuf, const struct UacStatusRow *row)
{
    clsStrBufText(strbuf, (row->usr_Flags & UACSR_TERMINAL) ? "  terminal " : "  unit ");
    clsStrBufDecimal(strbuf, row->usr_Entity);
}

/**
 * uacSnapshotJack() - Write a connector row (behaviour §12): connected with
 * the channels in use, not connected, or not read.
 * @strbuf: the string buffer.
 * @row: the row.
 *
 *   terminal 3: connected, channels 2
 *   terminal 3: connected (assumed: read failed)
 *
 * A speaker whose connector read fails is taken as connected (behaviour
 * §12).
 */
static void uacSnapshotJack(struct ClsStrBuf *strbuf, const struct UacStatusRow *row)
{
    uacSnapshotEntity(strbuf, row);
    if(!(row->usr_Flags & UACSR_KNOWN))
    {
        clsStrBufText(strbuf, ": not read\n");
        return;
    }
    if(row->usr_Flags & UACSR_ASSUMED)
    {
        clsStrBufText(strbuf, ": connected (assumed: read failed)\n");
        return;
    }
    if(!row->usr_Value)
    {
        clsStrBufText(strbuf, ": not connected\n");
        return;
    }
    clsStrBufText(strbuf, ": connected, channels ");
    clsStrBufDecimal(strbuf, row->usr_Value);
    clsStrBufChar(strbuf, '\n');
}

/**
 * uacSnapshotSignal() - Write a signal row: a flag as yes or no, copy
 * protection as its level.
 * @strbuf: the string buffer.
 * @row: the row.
 *
 *   terminal 3 overload: yes
 *   terminal 1 copy protect: level 1
 */
static void uacSnapshotSignal(struct ClsStrBuf *strbuf, const struct UacStatusRow *row)
{
    uacSnapshotEntity(strbuf, row);
    clsStrBufChar(strbuf, ' ');
    clsStrBufText(strbuf, uacKind(row->usr_Kind)->uk_Name);
    if(!(row->usr_Flags & UACSR_KNOWN))
    {
        clsStrBufText(strbuf, ": not read\n");
        return;
    }
    if(row->usr_Kind == UACC_COPY_PROTECT)
    {
        clsStrBufText(strbuf, ": level ");
        clsStrBufDecimal(strbuf, row->usr_Value);
        clsStrBufChar(strbuf, '\n');
        return;
    }
    clsStrBufText(strbuf, row->usr_Value ? ": yes\n" : ": no\n");
}

/**
 * uacSnapshotRows() - Write the jacks or the signal section, if it has rows.
 * @strbuf: the string buffer.
 * @snapshot: the snapshot.
 * @jacks: TRUE for the connectors, FALSE for the others.
 */
static void uacSnapshotRows(struct ClsStrBuf *strbuf, const struct UacStatusSnapshot *snapshot, BOOL jacks)
{
    BOOL titled = FALSE;   /* the section's title is written: it has a row */

    for(ULONG i = 0; i < snapshot->uss_RowCount; i++)
    {
        const struct UacStatusRow *row = &snapshot->uss_Rows[i];

        if((row->usr_Kind == UACC_CONNECTOR) != jacks)
        {
            continue;
        }
        if(!titled)
        {
            clsStrBufText(strbuf, jacks ? "jacks\n" : "signal\n");
            titled = TRUE;
        }
        if(jacks)
        {
            uacSnapshotJack(strbuf, row);
        }
        else
        {
            uacSnapshotSignal(strbuf, row);
        }
    }
}

/**
 * uacSnapshotDomains() - Write the clocks section: each domain's source,
 * rate, validity, how its source was chosen, and the streams open on it.
 * @strbuf: the string buffer.
 * @snapshot: the snapshot.
 *
 *   clocks
 *     source 41: 48000 Hz, valid
 *       automatic, streams open 1
 *
 * The rate is the one the streams run at, else the one read at bind (0:
 * not known). automatic: the class chose the source; "by the setting": the
 * clock-source setting did.
 */
static void uacSnapshotDomains(struct ClsStrBuf *strbuf, const struct UacStatusSnapshot *snapshot)
{
    clsStrBufText(strbuf, "clocks\n");
    for(ULONG i = 0; i < snapshot->uss_DomainCount; i++)
    {
        const struct UacStatusDomain *domain = &snapshot->uss_Domains[i];

        clsStrBufText(strbuf, "  source ");
        clsStrBufDecimal(strbuf, domain->usd_Source);
        clsStrBufText(strbuf, ": ");
        clsStrBufDecimal(strbuf, (LONG) domain->usd_Rate);
        clsStrBufText(strbuf, " Hz, ");
        clsStrBufText(strbuf, UacValidityNames[domain->usd_Valid]);
        clsStrBufText(strbuf, domain->usd_Chosen ? "\n    by the setting, streams open "
                                                 : "\n    automatic, streams open ");
        clsStrBufDecimal(strbuf, domain->usd_Open);
        clsStrBufChar(strbuf, '\n');
    }
}

/**
 * uacSnapshotClock() - Write the device's clock as measured (design §14.6):
 * the rate and its offset from nominal, "nominal" for a stream paced at
 * nominal, "not followed" for one that drifts so (design §8.3), "measuring"
 * before the first measurement.
 * @strbuf: the string buffer.
 * @pair: the pair.
 *
 *     device clock 48000.5 Hz, +12 ppm
 *     device clock not followed (no feedback):
 *       it drifts, and clicks now and then
 *
 * The rate the device's clock really runs at, from its feedback or its
 * record partner, and how far that is from nominal in parts per million.
 */
static void uacSnapshotClock(struct ClsStrBuf *strbuf, const struct UacStatusPair *pair)
{
    LONG ppm = pair->usp_Ppm;
    ULONG magnitude = (ULONG) ((ppm < 0) ? -ppm : ppm);

    clsStrBufText(strbuf, "    device clock ");
    if(pair->usp_Pacing == UACPC_NOMINAL)
    {
        clsStrBufText(strbuf, pair->usp_Drifts ? "not followed (no feedback):\n"
                                                 "      it drifts, and clicks now and then\n"
                                               : "nominal\n");
        return;
    }
    if(!pair->usp_Measured)
    {
        clsStrBufText(strbuf, "measuring\n");
        return;
    }
    if(magnitude <= UAC_HZ_PPM_LIMIT)
    {
        uacSnapshotTenths(strbuf, pair->usp_Rate * UAC_TENTHS + (ULONG) ((LONG) pair->usp_Rate * ppm / UAC_PPM_TENTHS));
        clsStrBufText(strbuf, " Hz, ");
    }
    clsStrBufChar(strbuf, (ppm < 0) ? '-' : '+');
    clsStrBufDecimal(strbuf, (LONG) magnitude);
    clsStrBufText(strbuf, " ppm\n");
}

/**
 * uacSnapshotPair() - Write an open pair: its state and format, its latency
 * and device clock, its counters.
 * @strbuf: the string buffer.
 * @pair: the pair.
 *
 *   pair 0: running, interface 1 alternate 2
 *     16 bits, channels 4, explicit
 *     latency 40.1 ms
 *     device clock measuring
 *     underruns 0, HCD errors 0
 *     feedback rejected 0
 *     not recording, overruns 0
 *
 * The pair's state, the playback's interface and alternate, its format, and
 * how it is paced (uacDiagOpenPair()). latency: the audio queued in the
 * ring. The device clock (uacSnapshotClock()). underruns: packets sent as
 * silence for want of data; HCD errors: packets that failed; feedback
 * rejected, or partner ran dry: the pacing's own trouble. The record half:
 * whether AHI records, and packets dropped for want of room.
 */
static void uacSnapshotPair(struct ClsStrBuf *strbuf, const struct UacStatusPair *pair)
{
    static const char *const Rejected[UACPC_KINDS] =
    {
        [UACPC_NOMINAL] = "", [UACPC_EXPLICIT] = "    feedback rejected ", [UACPC_IMPLICIT] = "    partner ran dry ",
    };

    clsStrBufText(strbuf, "  pair ");
    clsStrBufDecimal(strbuf, pair->usp_Index);
    clsStrBufText(strbuf, ": ");
    clsStrBufText(strbuf, UacPairStateNames[pair->usp_State]);
    clsStrBufText(strbuf, ", interface ");
    clsStrBufDecimal(strbuf, pair->usp_Interface);
    clsStrBufText(strbuf, " alternate ");
    clsStrBufDecimal(strbuf, pair->usp_Alternate);
    clsStrBufText(strbuf, "\n    ");
    clsStrBufDecimal(strbuf, pair->usp_Bits);
    clsStrBufText(strbuf, " bits, channels ");
    clsStrBufDecimal(strbuf, pair->usp_Channels);
    clsStrBufText(strbuf, ", ");
    clsStrBufText(strbuf, UacPacingNames[pair->usp_Pacing]);
    clsStrBufText(strbuf, "\n    latency ");
    uacSnapshotTenths(strbuf, pair->usp_Latency);
    clsStrBufText(strbuf, " ms\n");
    uacSnapshotClock(strbuf, pair);
    clsStrBufText(strbuf, "    underruns ");
    clsStrBufDecimal(strbuf, (LONG) pair->usp_Underruns);
    clsStrBufText(strbuf, ", HCD errors ");
    clsStrBufDecimal(strbuf, (LONG) pair->usp_Failed);
    clsStrBufChar(strbuf, '\n');
    if(pair->usp_Pacing != UACPC_NOMINAL)
    {
        clsStrBufText(strbuf, Rejected[pair->usp_Pacing]);
        clsStrBufDecimal(strbuf, (LONG) pair->usp_Rejected);
        clsStrBufChar(strbuf, '\n');
    }
    if(pair->usp_Records)
    {
        clsStrBufText(strbuf, pair->usp_Recording ? "    recording, overruns " : "    not recording, overruns ");
        clsStrBufDecimal(strbuf, (LONG) pair->usp_Overruns);
        clsStrBufChar(strbuf, '\n');
    }
}

/**
 * uacDiagSnapshot() - Write a snapshot's text for the Status page (design
 * §14.6): jacks, signal, clocks, streams, the requests' counters.
 * @strbuf: the string buffer.
 * @snapshot: the snapshot.
 *
 *   jacks
 *     terminal 3: connected, channels 2
 *   signal
 *     terminal 3 overload: not read
 *   clocks
 *     source 9: 48000 Hz, validity not read
 *       automatic, streams open 0
 *   streams
 *     no AHI mode open
 *   requests 15, failed 9
 *     retries 0, timeouts 0
 *
 * jacks and signal appear only with rows to show. requests: the binding's
 * control transfers on endpoint 0, as the dump's states section counts
 * them (uacDiagStates()).
 */
void uacDiagSnapshot(struct ClsStrBuf *strbuf, const struct UacStatusSnapshot *snapshot)
{
    const struct ClsEp0Counters *ep0 = &snapshot->uss_Ep0;

    uacSnapshotRows(strbuf, snapshot, TRUE);
    uacSnapshotRows(strbuf, snapshot, FALSE);
    uacSnapshotDomains(strbuf, snapshot);
    clsStrBufText(strbuf, "streams\n");
    clsStrBufText(strbuf, snapshot->uss_PairCount ? "" : "  no AHI mode open\n");
    for(ULONG i = 0; i < snapshot->uss_PairCount; i++)
    {
        uacSnapshotPair(strbuf, &snapshot->uss_Pairs[i]);
    }
    clsStrBufText(strbuf, "requests ");
    clsStrBufDecimal(strbuf, (LONG) ep0->cec_Requests);
    clsStrBufText(strbuf, ", failed ");
    clsStrBufDecimal(strbuf, (LONG) ep0->cec_Failures);
    clsStrBufText(strbuf, "\n  retries ");
    clsStrBufDecimal(strbuf, (LONG) ep0->cec_Retries);
    clsStrBufText(strbuf, ", timeouts ");
    clsStrBufDecimal(strbuf, (LONG) ep0->cec_Timeouts);
    clsStrBufChar(strbuf, '\n');
}
