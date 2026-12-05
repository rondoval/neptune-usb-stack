/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the codecs' class requests
 *----------------------------------------------------------------------------
 * What every version's codec does the same way once it has made a request's
 * setup fields, and a little-endian parameter read as a number.
 *
 * Ports: a request goes through the EP0 policy. While binding, every GET and
 * its answer is recorded in the descriptor set (design §5.3).
 */

#include <devices/usbhcd_common.h>

#include "codec/uac_request.h"
#include "common/cls_bits.h"
#include "model/uac_kinds.h"
#include "model/uac_wire.h"
#include "quirks/uac_quirks.h"

/**
 * uacWireEntityKind() - Give the kind of the entity an address names.
 * @function: the model.
 * @id: the entity ID; 0 for interface and endpoint controls.
 * @kind: set to the entity's UACE_* kind, UACE_NONE for 0.
 *
 * Return: FALSE if the model has no entity of that ID.
 */
BOOL uacWireEntityKind(const struct UacFunction *function, UacEntityId id, enum UacEntityKind *kind)
{
    const struct UacEntity *entity = id ? uacFindEntity(function, id) : NULL;

    *kind = entity ? entity->ue_Kind : UACE_NONE;
    return !id || entity;
}

/**
 * uacWireSigned() - Tell whether a kind's values are signed: the dB kinds.
 * @kind: the UACC_* kind.
 *
 * Return: TRUE if they are.
 */
BOOL uacWireSigned(enum UacControlKind kind)
{
    return (uacKind(kind)->uk_Flags & UACKF_DB) ? TRUE : FALSE;
}

/**
 * uacWireNumber() - Read a little-endian value of 1 to 4 bytes as a number.
 * @bytes: the value.
 * @size: its bytes, 1 to UAC_NUMBER_BYTES.
 * @sign: TRUE to sign-extend it.
 *
 * Return: the number.
 */
LONG uacWireNumber(const UBYTE *bytes, ULONG size, BOOL sign)
{
    ULONG value = uacLe(bytes, size);
    ULONG shift = (UAC_NUMBER_BYTES - size) * CLS_BYTE_BITS;

    return (sign && shift) ? ((LONG) (value << shift)) >> shift : (LONG) value;
}

/**
 * uacWireSetup() - Fill a setup block for a request of a given length.
 * @request: the wire request.
 * @length: the data stage's length, at most UAC_WIRE_REPLY.
 * @setup: the setup.
 */
void uacWireSetup(const struct UacRequest *request, ULONG length, struct ClsSetup *setup)
{
    setup->cs_RequestType = request->urq_RequestType;
    setup->cs_Request = request->urq_Request;
    setup->cs_Value = request->urq_Value;
    setup->cs_Index = request->urq_Index;
    setup->cs_Length = (UWORD) length;
}

/**
 * uacWireRecord() - Record a GET and its answer while binding.
 * @wire: the codec's context; nothing is recorded without a set.
 * @setup: the request.
 * @buffer: the answer.
 * @actual: its length.
 * @error: 0, or the USB error that came instead.
 */
void uacWireRecord(struct UacWire *wire, const struct ClsSetup *setup, const UBYTE *buffer, ULONG actual, LONG error)
{
    struct UacReply reply = { buffer, error, setup->cs_Value, setup->cs_Index, (UWORD) actual, setup->cs_Request };

    if(wire->uwi_Set)
    {
        uacSetAddReply(wire->uwi_Set, wire->uwi_Store, &reply);
    }
}

/**
 * uacWireGet() - Send a GET for a control and record it.
 * @wire: the codec's context.
 * @request: the wire request.
 * @buffer: where the answer goes.
 * @length: how much is asked for.
 * @actual: set to the bytes that came.
 *
 * Return: 0 or a USB error; UHIOERR_RUNTPACKET for a short answer to a
 * request that has to come whole (CLS_EP0F_WHOLE).
 */
LONG uacWireGet(struct UacWire *wire, const struct UacRequest *request, UBYTE *buffer, ULONG length, ULONG *actual)
{
    struct ClsSetup setup;

    uacWireSetup(request, length, &setup);
    LONG error = clsEp0RequestBy(wire->uwi_Ep0, &setup, buffer, actual, request->urq_Policy);

    uacWireRecord(wire, &setup, buffer, *actual, error);
    return error;
}

/**
 * uacWireSend() - Send a SET of a control.
 * @wire: the wire.
 * @request: the request, its setup made for a SET.
 * @bytes: the parameter block.
 * @length: its bytes.
 *
 * With the quirk "ignore control errors" a failed write counts as done: the
 * devices it names apply writes they fail (behaviour §3).
 *
 * Return: 0 or the USB error.
 */
LONG uacWireSend(struct UacWire *wire, const struct UacRequest *request, UBYTE *bytes, ULONG length)
{
    struct ClsSetup setup;
    ULONG actual = 0;

    uacWireSetup(request, length, &setup);
    LONG error = clsEp0RequestBy(wire->uwi_Ep0, &setup, bytes, &actual, request->urq_Policy);

    return (wire->uwi_Function->uf_Quirks.uq_Bits & UACQ_IGNORE_CTRL_ERRORS) ? 0 : error;
}

/**
 * uacWireBands() - Read the bands of a graphic equalizer's CUR answer (ADC
 * 1.0 Table 5-27, ADC 2.0 Table 5-12): bmBandsPresent, then a signed byte
 * per band it names, ascending, in 1/4 dB.
 * @answer: the answer, at least its bmBandsPresent.
 * @actual: the bytes that came.
 * @values: set at n for each band n the answer carries a value for.
 *
 * A short answer gives the bands its bytes reach.
 *
 * Return: the bands it carried values for, bit n for band
 * UAC_EQ_FIRST_BAND + n.
 */
static ULONG uacWireBands(const UBYTE *answer, ULONG actual, LONG *values)
{
    ULONG listed = uacLe(answer, UAC_EQ_HEAD) & UAC_EQ_BAND_MASK;
    ULONG present = 0;
    ULONG at = UAC_EQ_HEAD;

    for(ULONG band = 0; (band < UAC_EQ_BANDS) && (at < actual); band++)
    {
        if(listed & (1UL << band))
        {
            values[band] = uacWireNumber(&answer[at++], 1, TRUE);
            present |= 1UL << band;
        }
    }
    return present;
}

/**
 * uacWireGetBands() - Read a graphic equalizer's CUR: the bands present and
 * each one's value (uacWireBands()).
 * @wire: the codec's context.
 * @request: the equalizer's CUR read, UAC_EQ_ROOM long.
 * @present: set to the bands read, bit n for band UAC_EQ_FIRST_BAND + n; 0
 *           when the read fails.
 * @values: set at n for each band read; the others are left as they are.
 *
 * Return: 0 or a USB error; UHIOERR_RUNTPACKET for an answer short of
 * bmBandsPresent.
 */
LONG uacWireGetBands(struct UacWire *wire, const struct UacRequest *request, ULONG *present, LONG *values)
{
    ULONG actual = 0;
    LONG error = uacWireGet(wire, request, wire->uwi_Reply, request->urq_Length, &actual);

    *present = 0;
    if(error || (actual < UAC_EQ_HEAD))
    {
        return error ? error : UHIOERR_RUNTPACKET;
    }
    *present = uacWireBands(wire->uwi_Reply, actual, values);
    return 0;
}

/**
 * uacWireSetBands() - Write bands of a graphic equalizer: bmBandsPresent
 * names the bands the SET carries, then a byte per band, ascending.
 * @wire: the codec's context.
 * @request: the equalizer's CUR write.
 * @bands: the bands to write, bit n for band UAC_EQ_FIRST_BAND + n; the
 *         reserved bits are dropped.
 * @values: the values, at n for band n; one byte each on the wire.
 *
 * Return: 0 or a USB error.
 */
LONG uacWireSetBands(struct UacWire *wire, const struct UacRequest *request, ULONG bands, const LONG *values)
{
    UBYTE bytes[UAC_EQ_ROOM];
    ULONG length = UAC_EQ_HEAD;

    bands &= UAC_EQ_BAND_MASK;
    uacPutLe(bytes, bands, UAC_EQ_HEAD);
    for(ULONG band = 0; band < UAC_EQ_BANDS; band++)
    {
        if(bands & (1UL << band))
        {
            bytes[length++] = (UBYTE) values[band];
        }
    }
    return uacWireSend(wire, request, bytes, length);
}

/**
 * uacWireOriginator() - Give the entity a status message names, after the
 * quirk set's remaps (behaviour §11).
 * @function: the model.
 * @entity: the ID the message gives.
 *
 * Return: the entity ID the message means.
 */
UacEntityId uacWireOriginator(const struct UacFunction *function, UacEntityId entity)
{
    const struct UacQuirks *quirks = &function->uf_Quirks;

    for(ULONG i = 0; i < quirks->uq_StatusRemapCount; i++)
    {
        if(quirks->uq_StatusRemaps[i].usr_From == entity)
        {
            return quirks->uq_StatusRemaps[i].usr_To;
        }
    }
    return entity;
}
