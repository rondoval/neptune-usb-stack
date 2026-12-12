#ifndef UAC_KINDS_H
#define UAC_KINDS_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the control-kind table
 *----------------------------------------------------------------------------
 * One const row per control kind (design §17.2, pattern 13): its name, the
 * Controls page's gadget for it, and how it behaves. A new kind is a new row.
 * What a kind is on the wire is the codec's, per version (design §5.2).
 */

#include "model/uac_model.h"

/* The Controls page's gadget for a kind (design §14.5) */
enum UacWidget : UBYTE
{
    UACW_NONE,           /* not on the Controls page */
    UACW_SLIDER_DB,      /* slider in dB, in steps of RES, within RANGE */
    UACW_SLIDER_MS,      /* slider in ms */
    UACW_BANDS,          /* one slider per band */
    UACW_CHECKBOX,
    UACW_CHECKBOX_CONFIRM,
    UACW_CYCLE           /* the sources' names */
};

/* Kind flags */
#define UACKF_SWITCH     0x01   /* written before levels (design §14.5) */
#define UACKF_RANGE      0x02   /* has a RANGE to read */
#define UACKF_DB         0x04   /* its values are levels in dB, signed: 1/256 dB unless UACKF_QUARTER_DB */
#define UACKF_STATUS     0x08   /* read-only by nature: shown on the Status page */
#define UACKF_PARTIAL    0x10   /* the cache keeps one number of a longer value: never written */
#define UACKF_QUARTER_DB 0x20   /* a UACKF_DB kind in 1/4 dB steps, one byte: bass, mid, treble and the
                                   graphic EQ's bands (ADC 2.0 §5.2.5.7.3 to §5.2.5.7.6) */
#define UACKF_DELAY      0x40   /* its values are seconds in 10.22 fixed point, unsigned: the delay
                                   (ADC 2.0 §5.2.5.7.8) */

/* A graphic equalizer's bands (ADC 2.0 §5.2.5.7.6, Table 5-11): 14 (25 Hz) to 43 (20 kHz), a third of an
   octave each; bit n of its bmBandsPresent is band UAC_EQ_FIRST_BAND + n */
#define UAC_EQ_FIRST_BAND   14
#define UAC_EQ_BANDS        30

struct UacKind
{
    const char *uk_Name;      /* lower case, for the dump and the device window's labels */
    enum UacWidget uk_Widget; /* the device window's gadget for it */
    UBYTE uk_Flags;           /* UACKF_* */
};

const struct UacKind *uacKind(enum UacControlKind kind);

#endif /* UAC_KINDS_H */
