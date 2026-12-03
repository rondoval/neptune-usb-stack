/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: a graphic equalizer's bands
 *----------------------------------------------------------------------------
 * Pure (design §14.7). A graphic equalizer (ADC 2.0 §5.2.5.7.6) is one
 * control per channel with up to 30 bands, each a level in 1/4 dB: band 14
 * (25 Hz) to band 43 (20 kHz), a third of an octave apart. A device has any
 * subset of them, which its CUR names (bmBandsPresent); one RANGE holds for
 * every band.
 *
 * The row keeps the bands present as its value, and their values sit in a
 * table after the rows, a struct UacEqualizer per equalizer row. A read is
 * one GET of every band; a write sets one band, only when it changes; a
 * resume writes every band at once.
 */

#include <string.h>

#include <devices/usbhcd_common.h>

#include "control/uac_control_internal.h"

/**
 * uacControlIsEqualizer() - Tell whether a control is a graphic equalizer.
 * @control: the control.
 *
 * Return: TRUE if it is.
 */
static BOOL uacControlIsEqualizer(const struct UacControl *control)
{
    return control->uct_Kind == UACC_GRAPHIC_EQ;
}

/**
 * uacControlEqualizerCount() - Count a function's graphic equalizers: the
 * tables the cache keeps after its rows (uacControlRowsSize()).
 * @function: the model.
 *
 * Return: how many.
 */
ULONG uacControlEqualizerCount(const struct UacFunction *function)
{
    ULONG count = 0;

    for(ULONG i = 0; i < function->uf_ControlCount; i++)
    {
        count += uacControlIsEqualizer(&function->uf_Controls[i]) ? 1 : 0;
    }
    return count;
}

/**
 * uacControlInitEqualizers() - Give each graphic equalizer row its table of
 * bands, in the rows' order; no band read yet.
 * @cache: the cache, its rows set.
 * @equalizers: the tables, uacControlEqualizerCount() of them, cleared.
 */
void uacControlInitEqualizers(struct UacControlCache *cache, struct UacEqualizer *equalizers)
{
    cache->ucc_Equalizers = equalizers;
    for(ULONG i = 0; i < cache->ucc_Count; i++)
    {
        if(uacControlIsEqualizer(&cache->ucc_Function->uf_Controls[i]))
        {
            equalizers[cache->ucc_EqualizerCount++].ueq_Row = i;
        }
    }
}

/**
 * uacControlEqualizer() - Find a row's table of bands.
 * @cache: the cache.
 * @row: the row.
 *
 * Return: the table, or NULL for a row that is no graphic equalizer.
 */
struct UacEqualizer *uacControlEqualizer(const struct UacControlCache *cache, ULONG row)
{
    for(ULONG i = 0; i < cache->ucc_EqualizerCount; i++)
    {
        if(cache->ucc_Equalizers[i].ueq_Row == row)
        {
            return &cache->ucc_Equalizers[i];
        }
    }
    return NULL;
}

/**
 * uacControlGetBands() - Read a graphic equalizer's CUR from the device.
 * @cache: the cache.
 * @row: the row.
 * @bands: set at n for each band read.
 * @present: set to the bands read, bit n for band UAC_EQ_FIRST_BAND + n.
 *
 * Return: TRUE when the read worked.
 */
static BOOL uacControlGetBands(struct UacControlCache *cache, ULONG row, LONG *bands, ULONG *present)
{
    struct UacAddress address;

    uacControlAddress(cache, row, &address);
    cache->ucc_Counters.ucn_Reads++;
    if(cache->ucc_Codec->uco_GetBands(cache->ucc_Context, &address, present, bands))
    {
        cache->ucc_Counters.ucn_Failures++;
        return FALSE;
    }
    return TRUE;
}

/**
 * uacControlReadBands() - Read a graphic equalizer's bands into its table.
 * @cache: the cache.
 * @row: the row.
 * @equalizer: its table.
 * @present: set to the bands present, the row's value.
 * @changed: set when a band's value changed; the caller compares the bands
 *           present.
 *
 * Return: TRUE when the read worked; the table is left as it was when it
 * didn't.
 */
BOOL uacControlReadBands(struct UacControlCache *cache, ULONG row, struct UacEqualizer *equalizer, LONG *present,
                         BOOL *changed)
{
    LONG bands[UAC_EQ_BANDS];
    ULONG read = 0;

    memcpy(bands, equalizer->ueq_Bands, sizeof(bands));
    if(!uacControlGetBands(cache, row, bands, &read))
    {
        return FALSE;
    }
    *changed = memcmp(bands, equalizer->ueq_Bands, sizeof(bands)) != 0;
    memcpy(equalizer->ueq_Bands, bands, sizeof(bands));
    *present = (LONG) read;
    return TRUE;
}

/**
 * uacControlPutBands() - Write bands of a graphic equalizer from its table.
 * @cache: the cache.
 * @row: the row.
 * @bands: the bands to write, bit n for band UAC_EQ_FIRST_BAND + n.
 *
 * Return: 0 or the USB error.
 */
LONG uacControlPutBands(struct UacControlCache *cache, ULONG row, ULONG bands)
{
    const struct UacEqualizer *equalizer = uacControlEqualizer(cache, row);
    struct UacAddress address;

    uacControlAddress(cache, row, &address);
    cache->ucc_Counters.ucn_Writes++;
    LONG error = cache->ucc_Codec->uco_SetBands(cache->ucc_Context, &address, bands, equalizer->ueq_Bands);

    cache->ucc_Counters.ucn_Failures += error ? 1 : 0;
    return error;
}

/**
 * uacControlReadBackBand() - Read a graphic equalizer's first write back,
 * for the dump only: the cache keeps the value written.
 * @cache: the cache.
 * @row: the row.
 * @index: the band written, from 0 for UAC_EQ_FIRST_BAND.
 */
static void uacControlReadBackBand(struct UacControlCache *cache, ULONG row, ULONG index)
{
    struct UacControlRow *state = &cache->ucc_Rows[row];
    LONG bands[UAC_EQ_BANDS];
    ULONG present = 0;

    state->ucr_Written = uacControlEqualizer(cache, row)->ueq_Bands[index];
    BOOL read = uacControlGetBands(cache, row, bands, &present) && (present & (1UL << index));

    state->ucr_ReadBack = read ? bands[index] : UAC_NO_READ_BACK;
    state->ucr_Flags |= UACRF_WRITTEN;
}

/**
 * uacControlSetBand() - Write one band of a graphic equalizer, clamped into
 * the row's range, if it differs from the one the cache holds; the first
 * write is read back for the dump (design §14.7).
 * @cache: the cache.
 * @row: the row.
 * @band: the band's number, UAC_EQ_FIRST_BAND on.
 * @value: the raw value, in 1/4 dB.
 *
 * A row never read is read first, for the bands it has, and a range not read
 * yet is read once, for the clamp (uacControlWritable()). Only the band
 * written goes out.
 *
 * Return: 0, a USB error, or UHIOERR_BADPARAMS for a row that is no graphic
 * equalizer or can't be written, or a band it doesn't have.
 */
LONG uacControlSetBand(struct UacControlCache *cache, ULONG row, ULONG band, LONG value)
{
    struct UacControlRow *state = &cache->ucc_Rows[row];
    struct UacEqualizer *equalizer = uacControlEqualizer(cache, row);
    ULONG index = band - UAC_EQ_FIRST_BAND;

    if(!equalizer || (index >= UAC_EQ_BANDS) || !uacControlWritable(cache, row) ||
       !((ULONG) state->ucr_Value & (1UL << index)))
    {
        return UHIOERR_BADPARAMS;
    }
    LONG clamped = uacControlClamp(state, value);
    LONG before = equalizer->ueq_Bands[index];

    if(clamped == before)
    {
        return 0;
    }
    equalizer->ueq_Bands[index] = clamped;
    LONG error = uacControlPutBands(cache, row, 1UL << index);

    if(error)
    {
        equalizer->ueq_Bands[index] = before;
        return error;
    }
    uacControlChanged(cache, state);
    if(!(state->ucr_Flags & UACRF_WRITTEN))
    {
        uacControlReadBackBand(cache, row, index);
    }
    return 0;
}
