#ifndef UAC_CONTROL_H
#define UAC_CONTROL_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the control cache
 *----------------------------------------------------------------------------
 * Ports (design §12.1, behaviour §10).
 *
 * The terms:
 *  - control: one setting of one entity of the device, such as feature
 *    unit 10's master volume, the mute of its channel 2, a selector's pin
 *    or a connector's "jack plugged in". The model lists them (uf_Controls);
 *    the cache keeps one row for each, in the same order.
 *  - CUR, RANGE: the two requests that read a control: its value now, and
 *    the values it takes (MIN, MAX and RES, the step).
 *  - raw value: a value as it goes over the wire, signed for the kinds
 *    measured in dB, where it is in 1/256 dB unless the quirk set gives the
 *    control another scale (a fixed dB span, or a linear volume).
 *  - owner: who writes the row, fixed by the port map at bind: AHI (its
 *    five levels and choices), the class (the clock selector, branch mutes),
 *    the user (the Controls page), or nobody (read-only controls).
 *  - sequence number: the cache counts every change, and each row keeps the
 *    count at its last one, so the device window can tell what changed.
 *  - control fix: a quirk-set entry for a device whose controls misbehave
 *    (behaviour §10): a range or scale to use, a control to leave alone, a
 *    value to write at bind.
 *
 * At bind the cache reads the rows AHI and the class own, and every
 * connector; the others are read when the Controls page lists them. A write
 * goes out only when the value changes, clamped into the range, and the
 * first write of each row is read back, for the dump only. After a resume
 * every value goes out again.
 *
 * A graphic equalizer's row holds the bands it has (bmBandsPresent); their
 * values sit in a table after the rows, a struct UacEqualizer per
 * equalizer row (uac_bands.c, design §14.7).
 */

#include "codec/uac_codec.h"
#include "model/uac_kinds.h"

/* A row's state, UACRF_* bits in ucr_Flags */
#define UACRF_VALUE       0x0001     /* the value was read or written */
#define UACRF_RANGE       0x0002     /* the range is known */
#define UACRF_UNUSABLE    0x0004     /* its range is empty: MAX at or below MIN */
#define UACRF_NO_DB       0x0008     /* no dB scale: its top is at or below -96 dB */
#define UACRF_ALONE       0x0010     /* the quirk set leaves it alone: never read, written, or given to AHI */
#define UACRF_WRITTEN     0x0020     /* written at least once; ucr_Written and ucr_ReadBack hold the first write */
#define UACRF_DEFAULT     0x0040     /* its CUR couldn't be read: the value is the safe default until a write */
#define UACRF_CONSTANT    0x0080     /* its GET_CUR answers a constant: the last write is served instead */
#define UACRF_LOWEST_MUTE 0x0100     /* its lowest value is silence */
#define UACRF_LINEAR      0x0200     /* its value is proportional to amplitude, MIN silent, not in dB */
#define UACRF_DB_SCALE    0x0400     /* its raw range spans ucr_DbSpan, MAX at 0 dB */
#define UACRF_FIXED_RANGE 0x0800     /* the quirk set gives its whole range: the device's isn't asked */
#define UACRF_AT_BIND     0x1000     /* the quirk set writes ucr_AtBind at bind and after a resume */
#define UACRF_RANGE_FAILED 0x2000    /* its RANGE read failed: asked again as the next pair opens */
#define UACRF_FIXED_RES   0x4000     /* the quirk set gives its RES, kept over the device's */
#define UACRF_FIXED_MIN   0x8000     /* the quirk set gives its MIN, kept over the device's */

/* One control's cached state */
struct UacControlRow
{
    LONG ucr_Value;          /* the raw value the device holds, as last read or written */
    LONG ucr_Min;            /* UACRF_RANGE: the lowest raw value (the first subrange's MIN, or the quirk set's) */
    LONG ucr_Max;            /* UACRF_RANGE: the highest; at or below ucr_Min: UACRF_UNUSABLE */
    LONG ucr_Res;            /* UACRF_RANGE: the step between values, raw; at least 1 */
    LONG ucr_Written;        /* UACRF_WRITTEN: the first value written, for the dump */
    LONG ucr_ReadBack;       /* UACRF_WRITTEN: what reading it back gave, for the dump */
    LONG ucr_DbSpan;         /* UACRF_DB_SCALE: the 1/256 dB the raw range spans */
    LONG ucr_AtBind;         /* UACRF_AT_BIND: the raw value written at bind and after a resume */
    ULONG ucr_Sequence;      /* the cache's change count at the row's last change */
    UWORD ucr_Flags;         /* UACRF_* */
    enum UacOwner ucr_Owner; /* who writes the row */
    UBYTE ucr_DbStep;        /* 1/256 dB per raw step on the wire's own scale: 1, or UAC_QUARTER_DB for a
                                1/4 dB kind (bass, mid, treble); also rounds the row up to whole longwords */
};

/* A graphic equalizer's bands (design §14.7): one per equalizer row, its
   ucr_Value being the bands present */
struct UacEqualizer
{
    LONG ueq_Bands[UAC_EQ_BANDS];   /* each present band's raw value, in 1/4 dB: band UAC_EQ_FIRST_BAND + n at n */
    ULONG ueq_Row;                  /* the equalizer's row */
};

/* The requests the cache sent, for the dump */
struct UacControlCounters
{
    ULONG ucn_Reads;         /* GET_CUR and GET_RANGE requests sent */
    ULONG ucn_Writes;        /* SET_CUR requests sent */
    ULONG ucn_Failures;      /* reads and writes that failed */
};

/* A binding's control cache */
struct UacControlCache
{
    const struct UacFunction *ucc_Function;  /* the model: the rows' controls and quirk set */
    struct UacControlRow *ucc_Rows;          /* one per uf_Controls entry, in its order */
    const struct UacCodec *ucc_Codec;        /* the UAC version's codec, which every request goes through */
    APTR ucc_Context;                        /* passed to the codec: the binding's wire (its endpoint 0) */
    struct UacEqualizer *ucc_Equalizers;     /* one per graphic equalizer row, in the rows' order, after them */
    ULONG ucc_EqualizerCount;                /* how many */
    ULONG ucc_Count;                         /* rows: the model's uf_ControlCount */
    ULONG ucc_Sequence;                      /* the change count: every change of a row adds one */
    struct UacControlCounters ucc_Counters;  /* the requests the cache sent */
};

/**
 * uacControlRangeUsable() - Tell whether a row's range is known and has
 * values in it: its RANGE was read (or a quirk gave one) and its MAX is
 * above its MIN.
 * @flags: the row's UACRF_* flags, as the cache or the device window holds
 *         them.
 *
 * Return: TRUE if it is.
 */
static inline BOOL uacControlRangeUsable(UWORD flags)
{
    return (flags & (UACRF_RANGE | UACRF_UNUSABLE)) == UACRF_RANGE;
}

ULONG uacControlRowsSize(const struct UacFunction *function);
void uacControlInit(struct UacControlCache *cache, const struct UacFunction *function, const enum UacOwner *owners,
                    struct UacControlRow *rows, const struct UacCodec *codec, APTR context);
void uacControlBind(struct UacControlCache *cache);
void uacControlRetryRanges(struct UacControlCache *cache);
BOOL uacControlRead(struct UacControlCache *cache, ULONG row);
BOOL uacControlReadRange(struct UacControlCache *cache, ULONG row);
LONG uacControlSet(struct UacControlCache *cache, ULONG row, LONG value);
struct UacEqualizer *uacControlEqualizer(const struct UacControlCache *cache, ULONG row);
LONG uacControlSetBand(struct UacControlCache *cache, ULONG row, ULONG band, LONG value);
LONG uacControlToDb(const struct UacControlRow *row, LONG raw);
LONG uacControlToMicros(LONG raw);
LONG uacControlFromDb(const struct UacControlRow *row, LONG db);
BOOL uacControlDbRange(const struct UacControlRow *row, LONG *lowest, LONG *highest);
BOOL uacControlKnown(const struct UacControlCache *cache, ULONG row);
void uacControlFirstRead(struct UacControlCache *cache, ULONG row);
void uacControlRestore(struct UacControlCache *cache);
void uacControlMarkStale(struct UacControlCache *cache, UacEntityId entity);
ULONG uacControlReadNamed(struct UacControlCache *cache, UacEntityId entity, enum UacControlKind kind,
                          UWORD channel);

#endif /* UAC_CONTROL_H */
