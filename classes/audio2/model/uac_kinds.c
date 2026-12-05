/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the control-kind table
 *----------------------------------------------------------------------------
 * Pure: indexed by UACC_*.
 */

#include "model/uac_kinds.h"
#include "common/cls_count.h"

#define LEVEL         UACW_SLIDER_DB, UACKF_RANGE | UACKF_DB
#define QUARTER_LEVEL UACW_SLIDER_DB, UACKF_RANGE | UACKF_DB | UACKF_QUARTER_DB
#define SWITCH        UACW_CHECKBOX, UACKF_SWITCH
#define STATUS        UACW_NONE, UACKF_STATUS

static const struct UacKind UacKinds[] =
{
    [UACC_NONE] = { "none", UACW_NONE, 0 },
    [UACC_MUTE] = { "mute", UACW_CHECKBOX, 0 },
    [UACC_VOLUME] = { "volume", LEVEL },
    [UACC_BASS] = { "bass", QUARTER_LEVEL },
    [UACC_MID] = { "mid", QUARTER_LEVEL },
    [UACC_TREBLE] = { "treble", QUARTER_LEVEL },
    [UACC_GRAPHIC_EQ] = { "graphic equalizer", UACW_BANDS, UACKF_RANGE | UACKF_DB | UACKF_QUARTER_DB },
    [UACC_AGC] = { "automatic gain", SWITCH },
    [UACC_DELAY] = { "delay", UACW_SLIDER_MS, UACKF_RANGE | UACKF_DELAY },
    [UACC_BASS_BOOST] = { "bass boost", SWITCH },
    [UACC_LOUDNESS] = { "loudness", SWITCH },
    [UACC_INPUT_GAIN] = { "input gain", LEVEL },
    [UACC_INPUT_GAIN_PAD] = { "input gain pad", LEVEL },
    [UACC_PHASE_INVERTER] = { "phase inverter", SWITCH },
    [UACC_HIGHPASS_FILTER] = { "high-pass filter", SWITCH },
    [UACC_PHANTOM_POWER] = { "phantom power", UACW_CHECKBOX_CONFIRM, UACKF_SWITCH },
    [UACC_SELECTOR] = { "selector", UACW_CYCLE, 0 },
    [UACC_CONNECTOR] = { "connector", STATUS | UACKF_PARTIAL },
    [UACC_COPY_PROTECT] = { "copy protect", STATUS },
    [UACC_OVERLOAD] = { "overload", STATUS },
    [UACC_UNDERFLOW] = { "underflow", STATUS },
    [UACC_OVERFLOW] = { "overflow", STATUS },
    [UACC_MIXER] = { "mixer", LEVEL },
    [UACC_CLOCK_FREQUENCY] = { "frequency", UACW_NONE, UACKF_RANGE },
    [UACC_CLOCK_VALIDITY] = { "validity", STATUS },
    [UACC_CLOCK_SELECTOR] = { "clock selector", UACW_NONE, 0 },
    [UACC_ACTIVE_ALTERNATE] = { "active alternate", STATUS },
    [UACC_VALID_ALTERNATES] = { "valid alternates", STATUS | UACKF_PARTIAL },
    [UACC_PITCH] = { "pitch", UACW_NONE, 0 },
};

_Static_assert(CLS_COUNT(UacKinds) == UACC_KINDS, "a row for every control kind");

/**
 * uacKind() - Find a control kind's row.
 * @kind: a UACC_* kind.
 *
 * Return: its row; the row of UACC_NONE for a value past the last kind.
 */
const struct UacKind *uacKind(enum UacControlKind kind)
{
    return &UacKinds[(kind < UACC_KINDS) ? kind : UACC_NONE];
}
