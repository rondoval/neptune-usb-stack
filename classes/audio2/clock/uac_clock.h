#ifndef UAC_CLOCK_H
#define UAC_CLOCK_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the clock table
 *----------------------------------------------------------------------------
 * Ports (design §6): the clocks a device's streams run on, found at bind
 * through the codec, and the rate set on them as a stream opens.
 *
 * The terms (ADC 2.0 §4.7.2.1 to §4.7.2.3 give their descriptors):
 *  - clock source: an entity that makes a sample clock, from a crystal of
 *    its own or from an external input (S/PDIF, ADAT, word clock). Its
 *    frequency control answers CUR, the rate it runs at, in Hz, and RANGE,
 *    the rates it can run at, as subranges. It is programmable when that
 *    control can be written, so the class can set the rate. Its validity
 *    control says whether the clock is usable: an external input with no
 *    signal is not.
 *  - clock selector: picks one of several clocks by a pin, numbered from 1,
 *    which its control reads and writes.
 *  - clock multiplier: makes one clock from another by a ratio; for setting
 *    a rate it passes through.
 *  - path: from a streaming terminal, which names the clock entity that
 *    drives it, through selectors (each on one pin) and multipliers to a
 *    source.
 *  - domain: a source a path ends at. Every stream on it runs at one rate:
 *    the first to open sets it, the others run at it (design §6.3).
 *  - endpoint domain: a domain of a function without clock entities, whose
 *    rate is set on each stream's data endpoint (ADC 1.0 §5.2.3.2.3.1). It
 *    has no source and no path: a playback stream and the record stream
 *    that can run at each of its rates (uac_clock_endpoint.c).
 *
 * The table is built at bind, into memory sized for the worst case, then
 * packed into memory of its exact size, which the binding keeps; it is fixed
 * afterwards, but for each domain's running rate, state and counters, which
 * only the binding task touches.
 */

#include "common/cls_steps.h"
#include "codec/uac_codec.h"
#include "clock/uac_rates.h"
#include "settings/uac_settings.h"

#define UAC_MAX_PATH        8      /* clock selectors on one path; a longer path gives no domain */

/* One selector on a path, and the pin it was found on, or that the
   clock-source setting chose (design §14.1) */
struct UacPathStep
{
    UacEntityId ups_Selector; /* the clock selector's ID */
    UacPin ups_Pin;           /* from 1: read at bind, 1 if that failed, or the chosen one */
    BOOL ups_Chosen;          /* the setting chose the pin: it is written as the domain's first stream opens */
};

/* A clock source's validity as last read; advisory, never fatal (design
   §6.2) */
enum UacClockValidity : UBYTE
{
    UACCV_INVALID,          /* not usable, or its read failed at open */
    UACCV_VALID,            /* usable */
    UACCV_NOT_READ,         /* the source has no validity control, or its read at bind failed */
    UACCV_KINDS             /* how many */
};

/* A clock domain's state machine (design §17.2, pattern 6) */
enum UacDomainState : UBYTE
{
    UACKS_IDLE,             /* no stream open on it */
    UACKS_RUNNING,          /* streams open, at udm_Running */
    UACKS_STATES
};

enum UacDomainEvent : UBYTE
{
    UACKE_FIRST,            /* the first stream opens: it sets the rate */
    UACKE_JOIN,             /* another stream opens at the running rate */
    UACKE_LEAVE,            /* a stream closes, others stay */
    UACKE_LAST              /* the last stream closes */
};

/* One clock domain: its source, the path to it, and what was read and set */
struct UacDomain
{
    const ULONG *udm_Rates;                    /* the rates its source can run at, ascending (its RANGE) */
    ULONG udm_RateCount;                       /* in udm_Rates; 0: none, the domain's streams get no modes */
    ULONG udm_Current;                         /* what the device says its source runs at (CUR, Hz), as last read:
                                                  at bind, then as a first stream opens on a programmable source;
                                                  0: that read failed. Shown only; the streams don't use it */
    ULONG udm_Running;                         /* the rate the class set for the open streams and runs them at: the
                                                  first stream's, which later ones join; 0 while none is open.
                                                  Differs from udm_Current when the device didn't take it */

    UWORD udm_Open;                            /* streams open on it */
    BOOL udm_Programmable;                     /* its frequency control can be written: the class sets the rate;
                                                  an endpoint domain's: its first stream has the control */
    UacEntityId udm_Source;                    /* the clock source's ID; 0: an endpoint domain */
    enum UacClockValidity udm_Valid;           /* its validity as last read */
    enum UacDomainState udm_State;             /* the domain machine's state */
    UBYTE udm_PathLength;                      /* steps in udm_Path, at most UAC_MAX_PATH */
    struct UacPathStep udm_Path[UAC_MAX_PATH]; /* the selectors from the terminal to the source */
    ULONG udm_Mismatches;                      /* rates that read back otherwise than written; in the dump */
    ULONG udm_Invalid;                         /* opens that found the source invalid; in the dump */
    ULONG udm_Unselected;                      /* chosen pins a selector didn't take at open; in the dump */
};

/* What the clock service sends through at open (design §6.2) */
struct UacClockCall
{
    const struct UacFunction *ucc_Function;    /* the model: its controls and quirk set */
    const struct UacCodec *ucc_Codec;          /* the codec the requests go through */
    APTR ucc_Context;                          /* the codec's */
    struct ClsEp0 *ucc_Ep0;                    /* its waits: the slow clock's polls */
};

/* A function's clocks: its domains, and which stream is on which */
struct UacClockTable
{
    struct UacDomain *uck_Domains;                   /* uck_DomainCount; built: room for one per stream */
    ULONG *uck_RateStore;                            /* the domains' udm_Rates in turn; built: UAC_MAX_RATES each */
    ULONG uck_Size;                                  /* the table's bytes, all its parts */
    ULONG uck_DomainCount;                           /* one per clock source the streaming terminals reach, or
                                                        the function's endpoint domains */
    UacDomainRef *uck_StreamDomain;                  /* uck_StreamCount, indexed as uf_Streams: the stream's domain,
                                                        as its index in uck_Domains plus 1, so the cleared 0 means
                                                        it has none */
    ULONG uck_StreamCount;                           /* the function's streams */
    UBYTE uck_ReadbackFailures;                      /* endpoint rates that could not be read back after a write */
    BOOL uck_ReadbackOff;                            /* endpoint rates are read back no more (behaviour §5) */
};

/**
 * uacClockStreamRef() - Give the domain a stream is on.
 * @table: the table.
 * @function: the model the table was built from.
 * @stream: one of its streams.
 *
 * Return: the domain's index in uck_Domains plus 1, 0 if the stream has none.
 */
static inline UacDomainRef uacClockStreamRef(const struct UacClockTable *table, const struct UacFunction *function,
                                             const struct UacStreamIf *stream)
{
    return table->uck_StreamDomain[stream - function->uf_Streams];
}

extern const struct ClsTransition UacDomainMachine[];
extern const ULONG UacDomainMachineSize;

ULONG uacClockSize(const struct UacFunction *function);
void uacClockBuild(const struct UacFunction *function, const struct UacCodec *codec, APTR context,
                   const struct UacClockSetting *choices, struct UacSubrange *subranges, struct UacClockTable *table);
ULONG uacClockPackedSize(const struct UacClockTable *built);
void uacClockPack(const struct UacClockTable *built, struct UacClockTable *packed);
LONG uacClockOpen(const struct UacClockCall *call, struct UacDomain *domain, ULONG rate, ULONG *running);
void uacClockClose(struct UacDomain *domain);
void uacClockBuildEndpoints(const struct UacFunction *function, struct UacSubrange *subranges,
                            struct UacClockTable *table);
LONG uacClockEndpointRate(const struct UacClockCall *call, struct UacClockTable *table, struct UacDomain *domain,
                          const struct UacAlt *alt);
void uacClockRecheck(const struct UacClockCall *call, struct UacClockTable *table, UacEntityId source);

#endif /* UAC_CLOCK_H */
