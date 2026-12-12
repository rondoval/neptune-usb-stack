/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the control cache
 *----------------------------------------------------------------------------
 * Ports (design §12.1, behaviour §10). See uac_control.h.
 */

#include <string.h>

#include <devices/usbhcd_common.h>

#include "control/uac_control_internal.h"
#include "common/cls_count.h"
#include "control/uac_db.h"
#include "model/uac_kinds.h"
#include "quirks/uac_quirks.h"

#define UAC_DB_NONE         (-96 * UAC_DB_ONE) /* a top at or below this has no dB scale (behaviour §10) */

/**
 * uacControlRowsSize() - Give the bytes a function's control rows take, and
 * after them its graphic equalizers' bands.
 * @function: the model.
 *
 * Return: bytes.
 */
ULONG uacControlRowsSize(const struct UacFunction *function)
{
    return function->uf_ControlCount * sizeof(struct UacControlRow) +
           uacControlEqualizerCount(function) * sizeof(struct UacEqualizer);
}

/**
 * uacControlSigned() - Tell whether a kind's values are signed: the dB kinds.
 * @kind: the UACC_* kind.
 *
 * Return: TRUE for a signed kind.
 */
static BOOL uacControlSigned(enum UacControlKind kind)
{
    return (uacKind(kind)->uk_Flags & UACKF_DB) ? TRUE : FALSE;
}

/**
 * uacControlAddress() - Give a row's neutral address.
 * @cache: the cache.
 * @row: the row.
 * @address: filled.
 */
void uacControlAddress(const struct UacControlCache *cache, ULONG row, struct UacAddress *address)
{
    const struct UacControl *control = &cache->ucc_Function->uf_Controls[row];

    memset(address, 0, sizeof(*address));
    address->uad_Channel = control->uct_Channel;
    address->uad_Entity = control->uct_Entity;
    address->uad_Kind = control->uct_Kind;
}

/* What each control fix sets on a row (behaviour §10) */
static const UWORD FixFlags[] =
{
    [UACX_RANGE] = UACRF_FIXED_RANGE | UACRF_RANGE,
    [UACX_DB_SCALE] = UACRF_DB_SCALE,
    [UACX_LOWEST_IS_MUTE] = UACRF_LOWEST_MUTE,
    [UACX_LINEAR_VOLUME] = UACRF_LINEAR,
    [UACX_CONSTANT_CUR] = UACRF_CONSTANT,
    [UACX_LEAVE_ALONE] = UACRF_ALONE,
    [UACX_WRITE_AT_BIND] = UACRF_AT_BIND,
    [UACX_RESOLUTION] = UACRF_FIXED_RES,
    [UACX_MINIMUM] = UACRF_FIXED_MIN,
    [UACX_ROLE] = 0,         /* the port map's (uacQuirkRoleEntity()): nothing changes on the row */
};

/**
 * uacControlApplyFix() - Put a control fix on its row.
 * @row: the row.
 * @fix: the fix.
 */
static void uacControlApplyFix(struct UacControlRow *row, const struct UacControlFix *fix)
{
    row->ucr_Flags |= (fix->ucx_Fix < CLS_COUNT(FixFlags)) ? FixFlags[fix->ucx_Fix] : 0;
    if((fix->ucx_Fix == UACX_RANGE) || (fix->ucx_Fix == UACX_MINIMUM))
    {
        row->ucr_Min = fix->ucx_Min;
    }
    if(fix->ucx_Fix == UACX_RANGE)
    {
        row->ucr_Max = fix->ucx_Max;
    }
    if((fix->ucx_Fix == UACX_RANGE) || (fix->ucx_Fix == UACX_RESOLUTION))
    {
        row->ucr_Res = fix->ucx_Res ? fix->ucx_Res : 1;
    }
    row->ucr_DbSpan = (fix->ucx_Fix == UACX_DB_SCALE) ? fix->ucx_Res : row->ucr_DbSpan;
    row->ucr_AtBind = (fix->ucx_Fix == UACX_WRITE_AT_BIND) ? fix->ucx_Value : row->ucr_AtBind;
}

/**
 * uacControlDbStep() - Give how much one raw step of a kind is, in 1/256 dB,
 * on the wire's own scale (ADC 2.0 §5.2.5.7): 1/4 dB for bass, mid, treble
 * and the EQ's bands, 1/256 dB for every other level.
 * @kind: the UACC_* kind.
 *
 * Return: UAC_QUARTER_DB or 1.
 */
static UBYTE uacControlDbStep(enum UacControlKind kind)
{
    return (uacKind(kind)->uk_Flags & UACKF_QUARTER_DB) ? UAC_QUARTER_DB : 1;
}

/**
 * uacControlInit() - Set a cache up: the codec its requests go through, and
 * its rows: owners, each row's dB step and the quirk set's control fixes;
 * nothing read yet.
 * @cache: the cache.
 * @function: the model, its quirk set made.
 * @owners: one UACN_* per control row.
 * @rows: uacControlRowsSize() bytes: the rows, then the equalizers' bands;
 *        NULL for a function without controls.
 * @codec: the codec of the function's UAC version: how a GET or SET is put
 *         on the wire.
 * @context: passed to the codec with every request.
 */
void uacControlInit(struct UacControlCache *cache, const struct UacFunction *function, const enum UacOwner *owners,
                    struct UacControlRow *rows, const struct UacCodec *codec, APTR context)
{
    const struct UacQuirks *quirks = &function->uf_Quirks;

    memset(cache, 0, sizeof(*cache));
    if(rows)
    {
        memset(rows, 0, uacControlRowsSize(function));
    }
    cache->ucc_Function = function;
    cache->ucc_Rows = rows;
    cache->ucc_Count = function->uf_ControlCount;
    cache->ucc_Codec = codec;
    cache->ucc_Context = context;
    for(ULONG i = 0; i < cache->ucc_Count; i++)
    {
        rows[i].ucr_Owner = owners[i];
        rows[i].ucr_DbStep = uacControlDbStep(function->uf_Controls[i].uct_Kind);
        for(ULONG j = 0; j < quirks->uq_ControlFixCount; j++)
        {
            if(uacQuirkFixMatches(&quirks->uq_ControlFixes[j], &function->uf_Controls[i]))
            {
                uacControlApplyFix(&rows[i], &quirks->uq_ControlFixes[j]);
            }
        }
    }
    if(rows)
    {
        uacControlInitEqualizers(cache, (struct UacEqualizer *) &rows[cache->ucc_Count]);
    }
}

/**
 * uacControlChanged() - Mark a row changed: the cache's next sequence number.
 * @cache: the cache.
 * @row: the row.
 */
void uacControlChanged(struct UacControlCache *cache, struct UacControlRow *row)
{
    row->ucr_Sequence = ++cache->ucc_Sequence;
}

/**
 * uacControlClamp() - Bring a value into a row's range, if it is known.
 * @row: the row.
 * @value: the value.
 *
 * Return: the value, clamped.
 */
LONG uacControlClamp(const struct UacControlRow *row, LONG value)
{
    if(!uacControlRangeUsable(row->ucr_Flags))
    {
        return value;
    }
    return (value < row->ucr_Min) ? row->ucr_Min : (value > row->ucr_Max) ? row->ucr_Max : value;
}

/**
 * uacControlSafeValue() - Give the safe value a control takes when its CUR
 * can't be read (behaviour §10): 0 dB for a level, on whatever scale its
 * raw values use (MAX for a linear volume, whose MIN is silence), clamped
 * into its range; 0, off, for anything else. Until the range is known, a
 * level's is raw 0; it is worked out again once the range is read. A
 * graphic equalizer has no bands then.
 * @cache: the cache.
 * @row: the row.
 *
 * Return: the raw value.
 */
static LONG uacControlSafeValue(const struct UacControlCache *cache, ULONG row)
{
    const struct UacControlRow *state = &cache->ucc_Rows[row];

    if(uacControlEqualizer(cache, row))
    {
        return 0;
    }
    return uacControlSigned(cache->ucc_Function->uf_Controls[row].uct_Kind) ? uacControlFromDb(state, 0)
                                                                            : uacControlClamp(state, 0);
}

/**
 * uacControlDefault() - Give a control the safe value, as a read of it
 * failed (uacControlSafeValue()).
 * @cache: the cache.
 * @row: the row.
 */
static void uacControlDefault(struct UacControlCache *cache, ULONG row)
{
    struct UacControlRow *state = &cache->ucc_Rows[row];

    state->ucr_Value = uacControlSafeValue(cache, row);
    state->ucr_Flags |= UACRF_VALUE | UACRF_DEFAULT;
    uacControlChanged(cache, state);
}

/**
 * uacControlGet() - Read a control's CUR from the device.
 * @cache: the cache.
 * @row: the row.
 * @value: set to the value.
 *
 * Return: TRUE when the read worked.
 */
static BOOL uacControlGet(struct UacControlCache *cache, ULONG row, LONG *value)
{
    struct UacAddress address;

    uacControlAddress(cache, row, &address);
    cache->ucc_Counters.ucn_Reads++;
    if(cache->ucc_Codec->uco_Get(cache->ucc_Context, &address, value))
    {
        cache->ucc_Counters.ucn_Failures++;
        return FALSE;
    }
    return TRUE;
}

/**
 * uacControlRead() - Read a row's CUR into the cache; a failure on a row
 * never read gives it the safe default.
 * @cache: the cache.
 * @row: the row.
 *
 * A row whose GET_CUR is constant keeps the last value written. A graphic
 * equalizer's row is read with its bands (uacControlReadBands()): a change
 * of any band is a change of the row.
 *
 * Return: TRUE when the cache holds the device's value.
 */
BOOL uacControlRead(struct UacControlCache *cache, ULONG row)
{
    struct UacControlRow *state = &cache->ucc_Rows[row];
    struct UacEqualizer *equalizer = uacControlEqualizer(cache, row);
    LONG value = 0;
    BOOL bandsChanged = FALSE;

    if(state->ucr_Flags & UACRF_ALONE)
    {
        return FALSE;
    }
    if((state->ucr_Flags & UACRF_CONSTANT) && (state->ucr_Flags & UACRF_WRITTEN))
    {
        return TRUE;
    }
    BOOL read = equalizer ? uacControlReadBands(cache, row, equalizer, &value, &bandsChanged)
                          : uacControlGet(cache, row, &value);

    if(!read)
    {
        if(!(state->ucr_Flags & UACRF_VALUE))
        {
            uacControlDefault(cache, row);
        }
        return FALSE;
    }
    BOOL changed = bandsChanged || !(state->ucr_Flags & UACRF_VALUE) || (value != state->ucr_Value);

    state->ucr_Value = value;
    state->ucr_Flags = (UWORD) ((state->ucr_Flags | UACRF_VALUE) & ~UACRF_DEFAULT);
    if(changed)
    {
        uacControlChanged(cache, state);
    }
    return TRUE;
}

/**
 * uacControlTakeRange() - Set a row's range from a RANGE's first subrange
 * (behaviour §10): RES 0 means 1; MAX at or below MIN makes the control
 * unusable; a dB top at or below -96 dB leaves it without a dB scale. A MIN
 * or RES the quirk set gives is kept.
 * @row: the row.
 * @subrange: the first subrange.
 * @kind: the UACC_* kind.
 */
static void uacControlTakeRange(struct UacControlRow *row, const struct UacSubrange *subrange,
                                enum UacControlKind kind)
{
    row->ucr_Min = (row->ucr_Flags & UACRF_FIXED_MIN) ? row->ucr_Min : subrange->usr_Min;
    row->ucr_Max = subrange->usr_Max;
    row->ucr_Res = (row->ucr_Flags & UACRF_FIXED_RES) ? row->ucr_Res : (subrange->usr_Res > 0) ? subrange->usr_Res : 1;
    row->ucr_Flags |= UACRF_RANGE;
    row->ucr_Flags |= (row->ucr_Max <= row->ucr_Min) ? UACRF_UNUSABLE : 0;
    row->ucr_Flags |= (uacControlSigned(kind) && (row->ucr_Max * row->ucr_DbStep <= UAC_DB_NONE)) ? UACRF_NO_DB : 0;
}

/**
 * uacControlReadRange() - Read a row's RANGE into the cache, unless the
 * quirk set gives it or leaves the control alone.
 * @cache: the cache.
 * @row: the row, of a kind with a RANGE.
 *
 * Return: TRUE when the range is known.
 */
BOOL uacControlReadRange(struct UacControlCache *cache, ULONG row)
{
    struct UacControlRow *state = &cache->ucc_Rows[row];
    struct UacAddress address;
    struct UacSubrange subrange;
    ULONG count = 0;

    if(state->ucr_Flags & (UACRF_ALONE | UACRF_FIXED_RANGE))
    {
        return (state->ucr_Flags & UACRF_RANGE) ? TRUE : FALSE;
    }
    uacControlAddress(cache, row, &address);
    cache->ucc_Counters.ucn_Reads++;
    if(cache->ucc_Codec->uco_Range(cache->ucc_Context, &address, &subrange, 1, &count) || !count)
    {
        cache->ucc_Counters.ucn_Failures++;
        state->ucr_Flags |= UACRF_RANGE_FAILED;
        return FALSE;
    }
    uacControlTakeRange(state, &subrange, address.uad_Kind);
    if(state->ucr_Flags & UACRF_DEFAULT)
    {
        state->ucr_Value = uacControlSafeValue(cache, row);
        uacControlChanged(cache, state);
    }
    return TRUE;
}

/**
 * uacControlNeedsRange() - Tell whether a row's range is still to be read:
 * its kind has one, and it is neither known, given, failed nor left alone.
 * @cache: the cache.
 * @row: the row.
 *
 * Return: TRUE if it is.
 */
static BOOL uacControlNeedsRange(const struct UacControlCache *cache, ULONG row)
{
    UWORD flags = cache->ucc_Rows[row].ucr_Flags;

    return (uacKind(cache->ucc_Function->uf_Controls[row].uct_Kind)->uk_Flags & UACKF_RANGE) &&
           !(flags & (UACRF_RANGE | UACRF_RANGE_FAILED | UACRF_ALONE));
}

/**
 * uacControlKnown() - Tell whether the cache knows what a wanted row needs:
 * its value, and its range unless it has none or reading it failed.
 * @cache: the cache.
 * @row: the row.
 *
 * Return: TRUE if it does.
 */
BOOL uacControlKnown(const struct UacControlCache *cache, ULONG row)
{
    return (cache->ucc_Rows[row].ucr_Flags & UACRF_VALUE) && !uacControlNeedsRange(cache, row);
}

/**
 * uacControlWritable() - Read what a write to a row needs and isn't cached:
 * its value, and its range for the clamp.
 * @cache: the cache.
 * @row: the row.
 *
 * A value never read, or the default a failed read left, is read again. A
 * row whose read fails again can still be written: the write takes it off
 * its safe default.
 *
 * Return: TRUE when the row can be written: not left alone, and its value
 * held in full (no UACKF_PARTIAL kind).
 */
BOOL uacControlWritable(struct UacControlCache *cache, ULONG row)
{
    struct UacControlRow *state = &cache->ucc_Rows[row];
    enum UacControlKind kind = cache->ucc_Function->uf_Controls[row].uct_Kind;

    if(!(state->ucr_Flags & UACRF_VALUE) || (state->ucr_Flags & UACRF_DEFAULT))
    {
        uacControlRead(cache, row);
    }
    if(uacControlNeedsRange(cache, row))
    {
        uacControlReadRange(cache, row);
    }
    return !(state->ucr_Flags & UACRF_ALONE) && !(uacKind(kind)->uk_Flags & UACKF_PARTIAL);
}

/**
 * uacControlReadBack() - Read a row's first write back, for the dump only:
 * the cache keeps the value written.
 * @cache: the cache.
 * @row: the row.
 * @written: the value written.
 */
static void uacControlReadBack(struct UacControlCache *cache, ULONG row, LONG written)
{
    struct UacControlRow *state = &cache->ucc_Rows[row];
    LONG value = 0;

    state->ucr_Written = written;
    state->ucr_ReadBack = uacControlGet(cache, row, &value) ? value : UAC_NO_READ_BACK;
    state->ucr_Flags |= UACRF_WRITTEN;
}

/**
 * uacControlPut() - Write a value to a control.
 * @cache: the cache.
 * @row: the row, writable.
 * @value: the raw value.
 *
 * Return: 0 or the USB error.
 */
static LONG uacControlPut(struct UacControlCache *cache, ULONG row, LONG value)
{
    struct UacAddress address;

    uacControlAddress(cache, row, &address);
    cache->ucc_Counters.ucn_Writes++;
    LONG error = cache->ucc_Codec->uco_Set(cache->ucc_Context, &address, value);

    cache->ucc_Counters.ucn_Failures += error ? 1 : 0;
    return error;
}

/**
 * uacControlSet() - Write a value, clamped into the range, if it differs
 * from the one the cache holds (behaviour §10); the first write is read
 * back for the dump.
 * @cache: the cache.
 * @row: the row.
 * @value: the raw value.
 *
 * A row never read is read first, for its size and value, and a range not
 * read yet is read once, for the clamp.
 *
 * Return: 0, a USB error, or UHIOERR_BADPARAMS for a row that can't be
 * written (uacControlWritable()), or a graphic equalizer's, whose bands are
 * set one by one (uacControlSetBand()).
 */
LONG uacControlSet(struct UacControlCache *cache, ULONG row, LONG value)
{
    struct UacControlRow *state = &cache->ucc_Rows[row];

    if(uacControlEqualizer(cache, row) || !uacControlWritable(cache, row))
    {
        return UHIOERR_BADPARAMS;
    }
    LONG clamped = uacControlClamp(state, value);

    if(!(state->ucr_Flags & UACRF_DEFAULT) && (clamped == state->ucr_Value))
    {
        return 0;
    }
    LONG error = uacControlPut(cache, row, clamped);

    if(error)
    {
        return error;
    }
    state->ucr_Value = clamped;
    state->ucr_Flags = (UWORD) (state->ucr_Flags & ~UACRF_DEFAULT);
    uacControlChanged(cache, state);
    if(!(state->ucr_Flags & UACRF_WRITTEN))
    {
        uacControlReadBack(cache, row, clamped);
    }
    return 0;
}

/**
 * uacControlFirstRead() - Read what the cache doesn't know yet of a wanted
 * row: its value, and its range if its kind has one.
 * @cache: the cache.
 * @row: the row.
 */
void uacControlFirstRead(struct UacControlCache *cache, ULONG row)
{
    if(!(cache->ucc_Rows[row].ucr_Flags & UACRF_VALUE))
    {
        uacControlRead(cache, row);
    }
    if(uacControlNeedsRange(cache, row))
    {
        uacControlReadRange(cache, row);
    }
}

/**
 * uacControlWantedAtBind() - Tell whether the bind reads a row (design
 * §12.1, §12.5): a gadget's row that AHI or the class owns, and every
 * connector. The clock rows, which have no gadget, are the clock table's
 * (§6.1); the others are read when the Controls page lists them.
 * @cache: the cache.
 * @row: the row.
 *
 * Return: TRUE if it does.
 */
static BOOL uacControlWantedAtBind(const struct UacControlCache *cache, ULONG row)
{
    enum UacControlKind kind = cache->ucc_Function->uf_Controls[row].uct_Kind;
    enum UacOwner owner = cache->ucc_Rows[row].ucr_Owner;

    return (kind == UACC_CONNECTOR) ||
           (((owner == UACN_AHI) || (owner == UACN_CLASS)) && (uacKind(kind)->uk_Widget != UACW_NONE));
}

/**
 * uacControlWriteFixed() - Write the value the quirk set fixes for a row
 * (UACX_WRITE_AT_BIND), at bind and after a resume: raw, whoever owns the
 * row, and even when the quirk set also leaves it alone, which is how such a
 * fix is usually given (behaviour §10: the Dell WD15). A row not left alone
 * then holds the value in the cache.
 * @cache: the cache.
 * @row: the row, with UACRF_AT_BIND.
 */
static void uacControlWriteFixed(struct UacControlCache *cache, ULONG row)
{
    struct UacControlRow *state = &cache->ucc_Rows[row];

    if(uacControlPut(cache, row, state->ucr_AtBind) || (state->ucr_Flags & UACRF_ALONE))
    {
        return;
    }
    state->ucr_Value = state->ucr_AtBind;
    state->ucr_Flags = (UWORD) ((state->ucr_Flags | UACRF_VALUE) & ~UACRF_DEFAULT);
    uacControlChanged(cache, state);
}

/**
 * uacControlBind() - Read what binding needs (uacControlWantedAtBind()), and
 * write every value the quirk set fixes at bind (uacControlWriteFixed()).
 * @cache: the cache, its rows set up.
 */
void uacControlBind(struct UacControlCache *cache)
{
    for(ULONG i = 0; i < cache->ucc_Count; i++)
    {
        if(uacControlWantedAtBind(cache, i))
        {
            uacControlFirstRead(cache, i);
        }
        if(cache->ucc_Rows[i].ucr_Flags & UACRF_AT_BIND)
        {
            uacControlWriteFixed(cache, i);
        }
    }
}

/**
 * uacControlRetryRanges() - Ask again, as a pair opens, for every range whose
 * read failed (design §12.1): a device too busy to answer at bind gets its
 * levels' ranges now, so AHI's volume has them. A range that fails again is
 * asked for at the next open.
 * @cache: the cache.
 */
void uacControlRetryRanges(struct UacControlCache *cache)
{
    for(ULONG i = 0; i < cache->ucc_Count; i++)
    {
        struct UacControlRow *state = &cache->ucc_Rows[i];

        if(state->ucr_Flags & UACRF_RANGE_FAILED)
        {
            state->ucr_Flags = (UWORD) (state->ucr_Flags & ~UACRF_RANGE_FAILED);
            uacControlReadRange(cache, i);
        }
    }
}

/**
 * uacControlRestorable() - Tell whether a resume writes a row back: AHI's or
 * the user's, writable, its value held in full, not left alone or unusable.
 * @control: the row's control.
 * @state: the row.
 *
 * Return: TRUE if it does.
 */
static BOOL uacControlRestorable(const struct UacControl *control, const struct UacControlRow *state)
{
    UWORD unusable = UACRF_ALONE | UACRF_DEFAULT | UACRF_UNUSABLE;
    BOOL owned = (state->ucr_Owner == UACN_AHI) || (state->ucr_Owner == UACN_USER);

    return owned && (control->uct_Access & UACA_WRITE) && (state->ucr_Flags & UACRF_VALUE) &&
           !(state->ucr_Flags & unusable) && !(uacKind(control->uct_Kind)->uk_Flags & UACKF_PARTIAL);
}

/**
 * uacControlRestoreRow() - Write one row back after a resume: a value the
 * cache holds for AHI or the user, of a writable control not left alone,
 * goes out as it is, a graphic equalizer's every band in one write; a value
 * the quirk set fixes goes out again; a connector is read again. The
 * class's own rows (the clocks) are set again by the next open.
 * @cache: the cache.
 * @row: the row.
 */
static void uacControlRestoreRow(struct UacControlCache *cache, ULONG row)
{
    const struct UacControl *control = &cache->ucc_Function->uf_Controls[row];
    const struct UacControlRow *state = &cache->ucc_Rows[row];

    if(control->uct_Kind == UACC_CONNECTOR)
    {
        uacControlRead(cache, row);
    }
    else if(uacControlRestorable(control, state) && uacControlEqualizer(cache, row))
    {
        uacControlPutBands(cache, row, (ULONG) state->ucr_Value);
    }
    else if(uacControlRestorable(control, state))
    {
        uacControlPut(cache, row, state->ucr_Value);
    }
    else if(state->ucr_Flags & UACRF_AT_BIND)
    {
        uacControlWriteFixed(cache, row);
    }
}

/**
 * uacControlRestorePass() - Write back the rows of one pass after a resume:
 * the masters (channel 0, connectors among them, uacIsMaster()) or the
 * channels and a mixer's crosspoints.
 * @cache: the cache.
 * @masters: TRUE for the masters' pass, FALSE for the channels'.
 */
static void uacControlRestorePass(struct UacControlCache *cache, BOOL masters)
{
    for(ULONG i = 0; i < cache->ucc_Count; i++)
    {
        if(uacIsMaster(&cache->ucc_Function->uf_Controls[i]) == masters)
        {
            uacControlRestoreRow(cache, i);
        }
    }
}

/**
 * uacControlRestore() - Write the cache back after a resume (design §10.5):
 * the device lost what it held, and the cache is right. Every value it holds
 * goes out again, the channels first and the masters last; connectors are
 * read again.
 * @cache: the cache.
 */
void uacControlRestore(struct UacControlCache *cache)
{
    uacControlRestorePass(cache, FALSE);
    uacControlRestorePass(cache, TRUE);
}

/**
 * uacControlReadNamed() - Read again the rows a status event names (design
 * §12.4): the channel's row; for channel 0, the master and every channel.
 * @cache: the cache.
 * @entity: the entity.
 * @kind: the UACC_* kind.
 * @channel: the channel, 0 for all of them.
 *
 * Return: the rows read.
 */
ULONG uacControlReadNamed(struct UacControlCache *cache, UacEntityId entity, enum UacControlKind kind,
                          UWORD channel)
{
    const struct UacFunction *function = cache->ucc_Function;
    /* NULL: an ID the model doesn't have, which uacStatus20() drops already */
    const struct UacEntity *unit = uacFindEntity(function, entity);
    ULONG read = 0;

    /* the entity's rows lie together in the control table */
    for(ULONG i = 0; unit && (i < unit->ue_ControlCount); i++)
    {
        ULONG row = unit->ue_FirstControl + i;
        const struct UacControl *control = &function->uf_Controls[row];

        if((control->uct_Kind == kind) && ((channel == UAC_MASTER_CHANNEL) || (control->uct_Channel == channel)))
        {
            uacControlRead(cache, row);
            read++;
        }
    }
    return read;
}

/**
 * uacControlMarkStale() - Take in that an entity changed, for a status
 * message that names no control (design §12.4). A row AHI or the class owns
 * is read at once, as at bind: its value is written back after a resume,
 * which a row not read is not. Every other row is marked not read, and read
 * when it is next wanted (a window lists it, a write needs its value):
 * reading them all at once would cost a request per row for each message. A
 * row already not read stays as it is, so a repeated message costs nothing
 * there.
 * @cache: the cache.
 * @entity: the entity.
 *
 * Rows the quirk set leaves alone, or whose GET_CUR answers a constant,
 * keep what they hold: they are never read. So does a row on its safe
 * default, whose read failed: asking it again for each message would cost
 * the retries each time.
 */
void uacControlMarkStale(struct UacControlCache *cache, UacEntityId entity)
{
    const struct UacEntity *unit = uacFindEntity(cache->ucc_Function, entity);
    UWORD kept = UACRF_ALONE | UACRF_CONSTANT | UACRF_DEFAULT;

    for(ULONG i = 0; unit && (i < unit->ue_ControlCount); i++)
    {
        ULONG row = unit->ue_FirstControl + i;
        struct UacControlRow *state = &cache->ucc_Rows[row];

        if((state->ucr_Flags & (UACRF_VALUE | kept)) != UACRF_VALUE)
        {
            continue;
        }
        if((state->ucr_Owner == UACN_AHI) || (state->ucr_Owner == UACN_CLASS))
        {
            uacControlRead(cache, row);
            continue;
        }
        state->ucr_Flags = (UWORD) (state->ucr_Flags & ~UACRF_VALUE);
        uacControlChanged(cache, state);
    }
}

/**
 * uacControlScale() - Give value * numerator / denominator in 32 bits, for
 * 16-bit values and factors up to 1.0 in 16.16, rounded towards zero.
 * @value: the value.
 * @numerator: the factor's numerator, at least 0.
 * @denominator: its denominator, above 0.
 *
 * Return: the scaled value.
 */
static LONG uacControlScale(LONG value, ULONG numerator, ULONG denominator)
{
    ULONG magnitude = (ULONG) ((value < 0) ? -value : value);
    ULONG scaled = (magnitude / denominator) * numerator + ((magnitude % denominator) * numerator) / denominator;

    return (value < 0) ? -(LONG) scaled : (LONG) scaled;
}

/**
 * uacControlToDb() - Give a level's raw value in 1/256 dB, by the row's
 * scale: the wire's own, 1/256 dB or 1/4 dB a step (ucr_DbStep); a fixed dB
 * span from MIN to MAX, MAX at 0 dB; or a linear factor, (raw - MIN) /
 * (MAX - MIN), MIN silent (behaviour §10).
 * @row: the row, its range known for the fixed span and the linear scale.
 * @raw: the raw value.
 *
 * Return: 1/256 dB; UAC_DB_SILENT for a lowest value that mutes.
 */
LONG uacControlToDb(const struct UacControlRow *row, LONG raw)
{
    LONG span = row->ucr_Max - row->ucr_Min;

    if((row->ucr_Flags & UACRF_LOWEST_MUTE) && (raw <= row->ucr_Min))
    {
        return UAC_DB_SILENT;
    }
    if((row->ucr_Flags & UACRF_LINEAR) && (span > 0))
    {
        return (raw > row->ucr_Min) ? uacFixedToDb(uacControlScale(raw - row->ucr_Min, UAC_FIXED_ONE, (ULONG) span))
                                    : UAC_DB_SILENT;
    }
    if((row->ucr_Flags & UACRF_DB_SCALE) && (span > 0))
    {
        return uacControlScale(raw - row->ucr_Max, (ULONG) row->ucr_DbSpan, (ULONG) span);
    }
    return raw * row->ucr_DbStep;
}

#define UAC_DELAY_SPLIT_SHIFT 16      /* a delay is split at bit 16 so its product stays in 32 bits */
#define UAC_MICROS_PER_SECOND_SHIFTED 15625   /* 10^6 / 2^6: µs per second, over the 2^6 the split leaves */

/**
 * uacControlToMicros() - Give a delay's raw value in µs (ADC 2.0
 * §5.2.5.7.8): seconds in 10.22 fixed point, so µs = raw * 10^6 / 2^22,
 * rounded down.
 * @raw: the raw value, unsigned; up to 0x7FFFFFFF, 512 s.
 *
 * 10^6 / 2^22 is 15625 / 2^16. The raw value is split at bit 16, so each
 * half's product with 15625 stays within 32 bits.
 *
 * Return: µs.
 */
LONG uacControlToMicros(LONG raw)
{
    ULONG value = (ULONG) raw;
    ULONG high = value >> UAC_DELAY_SPLIT_SHIFT;
    ULONG low = value & ((1UL << UAC_DELAY_SPLIT_SHIFT) - 1);

    return (LONG) (high * UAC_MICROS_PER_SECOND_SHIFTED +
                   ((low * UAC_MICROS_PER_SECOND_SHIFTED) >> UAC_DELAY_SPLIT_SHIFT));
}

/**
 * uacControlFromDb() - Give the raw value nearest a level in 1/256 dB, the
 * inverse of uacControlToDb(), clamped into the range.
 * @row: the row.
 * @db: 1/256 dB; UAC_DB_SILENT for silence.
 *
 * Return: the raw value.
 */
LONG uacControlFromDb(const struct UacControlRow *row, LONG db)
{
    LONG span = row->ucr_Max - row->ucr_Min;
    LONG raw = db / row->ucr_DbStep;

    if((db == UAC_DB_SILENT) && (row->ucr_Flags & UACRF_RANGE))
    {
        return row->ucr_Min;
    }
    if((row->ucr_Flags & UACRF_LINEAR) && (span > 0))
    {
        LONG factor = uacDbToFixed(db);

        /* MIN plus the factor of the span; a linear volume tops out at 1.0, at MAX */
        raw = row->ucr_Min + uacControlScale(span, (ULONG) ((factor < UAC_FIXED_ONE) ? factor : UAC_FIXED_ONE),
                                             UAC_FIXED_ONE);
    }
    else if((row->ucr_Flags & UACRF_DB_SCALE) && (row->ucr_DbSpan > 0) && (span > 0))
    {
        raw = row->ucr_Max + uacControlScale(db, (ULONG) span, (ULONG) row->ucr_DbSpan);
    }
    return uacControlClamp(row, raw);
}

/**
 * uacControlDbRange() - Give a level's range in 1/256 dB, for AHI's
 * attributes (design §11.4).
 * @row: the row.
 * @lowest: set to the lowest audible level.
 * @highest: set to the highest.
 *
 * Return: FALSE when the range is not known, empty, or without a dB scale.
 */
BOOL uacControlDbRange(const struct UacControlRow *row, LONG *lowest, LONG *highest)
{
    if((row->ucr_Flags & (UACRF_RANGE | UACRF_UNUSABLE | UACRF_NO_DB)) != UACRF_RANGE)
    {
        return FALSE;
    }
    *lowest = uacControlToDb(row, (row->ucr_Flags & UACRF_LOWEST_MUTE) ? row->ucr_Min + row->ucr_Res : row->ucr_Min);
    *highest = uacControlToDb(row, row->ucr_Max);
    return TRUE;
}
