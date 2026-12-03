/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ADC 2.0 request codec
 *----------------------------------------------------------------------------
 * The wire side of a neutral address (ADC 2.0 §5.2.2, Table 5-1): which
 * selector a kind is on which entity, its parameter size and RANGE width,
 * and the setup fields. bmRequestType is class, interface or endpoint;
 * wValue the selector and channel; wIndex the entity and the AudioControl
 * interface, or the endpoint address in full (a Neptune constraint).
 *
 * Ports: the operations go through the EP0 policy. While binding, every GET
 * and its answer is recorded in the descriptor set (design §5.3): a RANGE
 * under its full answer only, which then also answers the count read. The
 * answers become numbers here, so the services never see the wire.
 */

#include <devices/usbhcd_common.h>

#include "codec/uac_codec.h"
#include "common/cls_bits.h"
#include "common/cls_count.h"
#include "model/uac_kinds.h"
#include "model/uac_wire20.h"
#include "quirks/uac_quirks.h"

#define UAC_NUMBER_BYTES          4         /* the widest CUR that is one number */
#define UAC_EQ_HEAD               4         /* a graphic EQ's bmBandsPresent: the bands its CUR or SET carries */
#define UAC_EQ_ROOM               (UAC_EQ_HEAD + UAC_EQ_BANDS)   /* a graphic EQ's CUR read: every band present */
#define UAC_EQ_BAND_MASK          ((1UL << UAC_EQ_BANDS) - 1)    /* bmBandsPresent's bands; D31..30 reserved */
#define UAC_VALID_ROOM            5         /* a valid-alternates CUR read: its length byte, then bits for 0 to 31 */
#define UAC_RANGE_SUBRANGE_VALUES 3         /* MIN, MAX, RES */
#define UAC_SETUP_MAX_LENGTH      0xffff    /* the most wLength holds */

_Static_assert(sizeof(struct Adc2RangeHeader) + UAC_MAX_SUBRANGES * UAC_RANGE_SUBRANGE_VALUES * UAC_NUMBER_BYTES <=
               UAC_WIRE_REPLY, "the answer buffer holds a RANGE of the most subranges");
_Static_assert(UAC_WIRE_REPLY <= UAC_SETUP_MAX_LENGTH, "every read's length fits wLength");

/* How a CUR answer becomes a number */
enum UacShape20 : UBYTE
{
    UACSH_NUMBER,             /* little-endian, of the bytes that came; signed for the dB kinds; writable */
    UACSH_EXACT,              /* a number whose answer must come whole (behaviour §3); writable */
    UACSH_BANDS,              /* a graphic EQ's bmBandsPresent, then a byte per band: uco_GetBands, uco_SetBands */
    UACSH_CHANNELS,           /* a cluster's first byte: a connector's channels in use (behaviour §12) */
    UACSH_VALID               /* a length byte, then bit N for alternate N: the alternates up to 31 */
};

/* One row: a control kind on an entity kind */
struct UacSelector20
{
    enum UacEntityKind us_Entity; /* the entity's kind; UACE_NONE: an AudioStreaming interface or endpoint */
    enum UacControlKind us_Kind;  /* the control's kind */
    UBYTE us_Selector;            /* the 2.0 control selector, wValue's high byte */
    UBYTE us_Size;                /* CUR bytes asked for: the parameter's, or a variable one's room */
    UBYTE us_Width;               /* RANGE value width, 0 for none */
    enum UacShape20 us_Shape;     /* how the answer becomes a number */
};

static const struct UacSelector20 Selectors20[] =
{
    { UACE_CLOCK_SOURCE, UACC_CLOCK_FREQUENCY, ADC2_CS_SAM_FREQ_CONTROL, 4, 4, UACSH_EXACT },
    { UACE_CLOCK_SOURCE, UACC_CLOCK_VALIDITY, ADC2_CS_CLOCK_VALID_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_CLOCK_SELECTOR, UACC_CLOCK_SELECTOR, ADC2_CX_CLOCK_SELECTOR_CONTROL, 1, 0, UACSH_EXACT },
    { UACE_INPUT_TERMINAL, UACC_COPY_PROTECT, ADC2_TE_COPY_PROTECT_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_INPUT_TERMINAL, UACC_CONNECTOR, ADC2_TE_CONNECTOR_CONTROL, sizeof(struct Adc2Cluster), 0, UACSH_CHANNELS },
    { UACE_INPUT_TERMINAL, UACC_OVERLOAD, ADC2_TE_OVERLOAD_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_INPUT_TERMINAL, UACC_UNDERFLOW, ADC2_TE_UNDERFLOW_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_INPUT_TERMINAL, UACC_OVERFLOW, ADC2_TE_OVERFLOW_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_INPUT_TERMINAL, UACC_PHANTOM_POWER, ADC2_TE_PHANTOM_POWER_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_OUTPUT_TERMINAL, UACC_COPY_PROTECT, ADC2_TE_COPY_PROTECT_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_OUTPUT_TERMINAL, UACC_CONNECTOR, ADC2_TE_CONNECTOR_CONTROL, sizeof(struct Adc2Cluster), 0, UACSH_CHANNELS },
    { UACE_OUTPUT_TERMINAL, UACC_OVERLOAD, ADC2_TE_OVERLOAD_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_OUTPUT_TERMINAL, UACC_UNDERFLOW, ADC2_TE_UNDERFLOW_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_OUTPUT_TERMINAL, UACC_OVERFLOW, ADC2_TE_OVERFLOW_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_MIXER, UACC_MIXER, ADC2_MU_MIXER_CONTROL, 2, 2, UACSH_NUMBER },
    { UACE_MIXER, UACC_UNDERFLOW, ADC2_MU_UNDERFLOW_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_MIXER, UACC_OVERFLOW, ADC2_MU_OVERFLOW_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_SELECTOR, UACC_SELECTOR, ADC2_SU_SELECTOR_CONTROL, 1, 0, UACSH_EXACT },
    { UACE_FEATURE, UACC_MUTE, ADC2_FU_MUTE_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_FEATURE, UACC_VOLUME, ADC2_FU_VOLUME_CONTROL, 2, 2, UACSH_NUMBER },
    { UACE_FEATURE, UACC_BASS, ADC2_FU_BASS_CONTROL, 1, 1, UACSH_NUMBER },
    { UACE_FEATURE, UACC_MID, ADC2_FU_MID_CONTROL, 1, 1, UACSH_NUMBER },
    { UACE_FEATURE, UACC_TREBLE, ADC2_FU_TREBLE_CONTROL, 1, 1, UACSH_NUMBER },
    { UACE_FEATURE, UACC_GRAPHIC_EQ, ADC2_FU_GRAPHIC_EQ_CONTROL, UAC_EQ_ROOM, 1, UACSH_BANDS },
    { UACE_FEATURE, UACC_AGC, ADC2_FU_AGC_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_FEATURE, UACC_DELAY, ADC2_FU_DELAY_CONTROL, 4, 4, UACSH_NUMBER },
    { UACE_FEATURE, UACC_BASS_BOOST, ADC2_FU_BASS_BOOST_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_FEATURE, UACC_LOUDNESS, ADC2_FU_LOUDNESS_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_FEATURE, UACC_INPUT_GAIN, ADC2_FU_INPUT_GAIN_CONTROL, 2, 2, UACSH_NUMBER },
    { UACE_FEATURE, UACC_INPUT_GAIN_PAD, ADC2_FU_INPUT_GAIN_PAD_CONTROL, 2, 2, UACSH_NUMBER },
    { UACE_FEATURE, UACC_PHASE_INVERTER, ADC2_FU_PHASE_INVERTER_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_FEATURE, UACC_UNDERFLOW, ADC2_FU_UNDERFLOW_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_FEATURE, UACC_OVERFLOW, ADC2_FU_OVERFLOW_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_FEATURE, UACC_HIGHPASS_FILTER, ADC2_FU_HIGHPASS_FILTER_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_NONE, UACC_ACTIVE_ALTERNATE, ADC2_AS_ACT_ALT_SETTING_CONTROL, 1, 0, UACSH_NUMBER },
    { UACE_NONE, UACC_VALID_ALTERNATES, ADC2_AS_VAL_ALT_SETTINGS_CONTROL, UAC_VALID_ROOM, 0, UACSH_VALID },
    { UACE_NONE, UACC_PITCH, ADC2_EP_PITCH_CONTROL, 1, 0, UACSH_NUMBER },
};

/* A class request's setup, before it goes out */
struct UacRequest
{
    UWORD urq_Value;         /* wValue: control selector in the high byte, channel in the low */
    UWORD urq_Index;         /* wIndex: entity in the high byte, interface in the low; or the endpoint address */
    UWORD urq_Length;        /* CUR: the bytes asked for, the parameter's size or a variable one's room */
    UBYTE urq_RequestType;   /* bmRequestType: direction, class, interface or endpoint */
    UBYTE urq_Request;       /* bRequest: ADC2_CUR or ADC2_RANGE */
    UBYTE urq_RangeWidth;    /* RANGE: the value width, 0 if the control has no RANGE */
    UBYTE urq_Pad;           /* padding: keeps urq_Exact word-aligned */
    BOOL urq_Exact;          /* CUR: a short answer is a failure (behaviour §3) */
};

/**
 * uacSelector20() - Find the row of a control kind on an entity kind.
 * @entity: the entity's UACE_* kind, UACE_NONE for interface and endpoint
 *          controls.
 * @kind: the UACC_* kind.
 *
 * Return: the row, or NULL if 2.0 has no such control on that entity kind.
 */
static const struct UacSelector20 *uacSelector20(enum UacEntityKind entity, enum UacControlKind kind)
{
    for(ULONG i = 0; i < CLS_COUNT(Selectors20); i++)
    {
        if((Selectors20[i].us_Kind == kind) && (Selectors20[i].us_Entity == entity))
        {
            return &Selectors20[i];
        }
    }
    return NULL;
}

/**
 * uacEntityKind20() - Give the kind of the entity an address names.
 * @function: the model.
 * @id: the entity ID; 0 for interface and endpoint controls.
 * @kind: set to the entity's UACE_* kind, UACE_NONE for 0.
 *
 * Return: FALSE if the model has no entity of that ID.
 */
static BOOL uacEntityKind20(const struct UacFunction *function, UacEntityId id, enum UacEntityKind *kind)
{
    const struct UacEntity *entity = id ? uacFindEntity(function, id) : NULL;

    *kind = entity ? entity->ue_Kind : UACE_NONE;
    return !id || entity;
}

/**
 * uacRow20() - Turn a neutral address into a 2.0 class request, and give
 * the selector table's row for it.
 * @function: the model: the entity's kind and the AudioControl interface.
 * @address: the control.
 * @request: ADC2_CUR or ADC2_RANGE.
 * @in: TRUE for a GET, FALSE for a SET.
 * @out: the request.
 *
 * Return: the row, or NULL if 2.0 has no such control on that entity, or
 * its channel is past what wValue's low byte holds.
 */
static const struct UacSelector20 *uacRow20(const struct UacFunction *function, const struct UacAddress *address,
                                            UBYTE request, BOOL in, struct UacRequest *out)
{
    enum UacEntityKind kind;

    if(!uacEntityKind20(function, address->uad_Entity, &kind) || (address->uad_Channel >= ADC2_CONTROL_NUMBERS))
    {
        return NULL;
    }
    const struct UacSelector20 *row = uacSelector20(kind, address->uad_Kind);
    UBYTE recipient = address->uad_Endpoint ? URTF_ENDPOINT : URTF_INTERFACE;

    if(!row)
    {
        return NULL;
    }
    out->urq_RequestType = (UBYTE) ((in ? URTF_IN : URTF_OUT) | URTF_CLASS | recipient);
    out->urq_Request = request;
    out->urq_Value = uacWord(row->us_Selector, uacLowByte(address->uad_Channel));
    out->urq_Index = address->uad_Endpoint ? address->uad_Endpoint
                   : uacWord(address->uad_Entity,
                             address->uad_Entity ? function->uf_ControlInterface : address->uad_Interface);
    out->urq_Length = row->us_Size;
    out->urq_RangeWidth = row->us_Width;
    out->urq_Pad = 0;
    out->urq_Exact = (request == ADC2_CUR) && (row->us_Shape == UACSH_EXACT);
    return row;
}

/**
 * uacSigned20() - Tell whether a kind's values are signed: the dB kinds.
 * @kind: the UACC_* kind.
 *
 * Return: TRUE if they are.
 */
static BOOL uacSigned20(enum UacControlKind kind)
{
    return (uacKind(kind)->uk_Flags & UACKF_DB) ? TRUE : FALSE;
}

/**
 * uacNumber20() - Read a little-endian value of 1 to 4 bytes as a number.
 * @bytes: the value.
 * @size: its bytes, 1 to UAC_NUMBER_BYTES.
 * @sign: TRUE to sign-extend it.
 *
 * Return: the number.
 */
static LONG uacNumber20(const UBYTE *bytes, ULONG size, BOOL sign)
{
    ULONG value = uacLe(bytes, size);
    ULONG shift = (UAC_NUMBER_BYTES - size) * CLS_BYTE_BITS;

    return (sign && shift) ? ((LONG) (value << shift)) >> shift : (LONG) value;
}

/**
 * uacValid20() - Read a valid-alternates answer (ADC 2.0 §5.2.6.1.2): a
 * length byte, then bit N for alternate N.
 * @bytes: the answer.
 * @actual: the bytes that came, at least one.
 *
 * Return: bit N for each valid alternate, up to 31.
 */
static ULONG uacValid20(const UBYTE *bytes, ULONG actual)
{
    ULONG valid = 0;

    for(ULONG i = 0; (i < bytes[0]) && (i + 1 < actual) && (i < sizeof(valid)); i++)
    {
        valid |= (ULONG) bytes[i + 1] << (CLS_BYTE_BITS * i);
    }
    return valid;
}

/**
 * uacValue20() - Turn a CUR answer into a number, by its row's shape.
 * @row: the control's row.
 * @kind: its UACC_* kind.
 * @bytes: the answer.
 * @actual: the bytes that came, at least one.
 *
 * Return: the number.
 */
static LONG uacValue20(const struct UacSelector20 *row, enum UacControlKind kind, const UBYTE *bytes, ULONG actual)
{
    ULONG size = (actual < UAC_NUMBER_BYTES) ? actual : UAC_NUMBER_BYTES;

    switch(row->us_Shape)
    {
        case UACSH_CHANNELS:
            return bytes[0];
        case UACSH_VALID:
            return (LONG) uacValid20(bytes, actual);
        default:
            return uacNumber20(bytes, size, uacSigned20(kind));
    }
}

/**
 * uacRange20Decode() - Read the subranges of a 2.0 RANGE answer that came
 * whole (ADC 2.0 §5.2.3): within the bytes that came and the count given.
 * @answer: the answer: wNumSubRanges, then MIN, MAX and RES per subrange.
 * @length: the bytes that came.
 * @width: each value's bytes: 1, 2 or 4 by the control's layout.
 * @sign: TRUE to sign-extend the values.
 * @subranges: where they go.
 * @room: how many fit.
 *
 * Return: the subranges read.
 */
ULONG uacRange20Decode(const UBYTE *answer, ULONG length, ULONG width, BOOL sign, struct UacSubrange *subranges,
                       ULONG room)
{
    ULONG header = sizeof(struct Adc2RangeHeader);
    ULONG bytes = UAC_RANGE_SUBRANGE_VALUES * width;

    if(!width || (width > UAC_NUMBER_BYTES) || (length < header))
    {
        return 0;
    }
    ULONG count = uacLe16(answer);
    ULONG whole = (length - header) / bytes;
    ULONG read = (count < whole) ? count : whole;

    read = (read < room) ? read : room;
    for(ULONG i = 0; i < read; i++)
    {
        const UBYTE *at = answer + header + i * bytes;

        subranges[i].usr_Min = uacNumber20(at, width, sign);
        subranges[i].usr_Max = uacNumber20(at + width, width, sign);
        subranges[i].usr_Res = uacNumber20(at + 2 * width, width, sign);
    }
    return read;
}

/**
 * uacWireSetup() - Fill a setup block for a request of a given length.
 * @request: the wire request.
 * @length: the data stage's length, at most UAC_WIRE_REPLY.
 * @setup: the setup.
 */
static void uacWireSetup(const struct UacRequest *request, ULONG length, struct ClsSetup *setup)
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
static void uacWireRecord(struct UacWire *wire, const struct ClsSetup *setup, const UBYTE *buffer, ULONG actual,
                          LONG error)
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
 * Return: 0 or a USB error; UHIOERR_RUNTPACKET for a short answer to an
 * exact control.
 */
static LONG uacWireGet(struct UacWire *wire, const struct UacRequest *request, UBYTE *buffer, ULONG length,
                       ULONG *actual)
{
    struct ClsSetup setup;

    uacWireSetup(request, length, &setup);
    LONG error = clsEp0Request(wire->uwi_Ep0, &setup, buffer, actual);

    uacWireRecord(wire, &setup, buffer, *actual, error);
    if(!error && request->urq_Exact && (*actual < length))
    {
        error = UHIOERR_RUNTPACKET;
    }
    return error;
}

/**
 * uacWireSend() - Send a SET of a control's CUR (ADC 2.0 §5.2.2).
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
static LONG uacWireSend(struct UacWire *wire, const struct UacRequest *request, UBYTE *bytes, ULONG length)
{
    struct ClsSetup setup;
    ULONG actual = 0;

    uacWireSetup(request, length, &setup);
    LONG error = clsEp0Request(wire->uwi_Ep0, &setup, bytes, &actual);

    return (wire->uwi_Function->uf_Quirks.uq_Bits & UACQ_IGNORE_CTRL_ERRORS) ? 0 : error;
}

/**
 * uacCodec20Get() - Read a control's CUR (ADC 2.0 §5.2.2) as a number. A
 * parameter is asked for at its own size, as some devices pad an answer out
 * to wLength (behaviour §3); a short answer gives what came.
 * @context: the UacWire.
 * @address: the control.
 * @value: set to the number; 0 when the read fails.
 *
 * Return: 0 or a USB error; UHIOERR_RUNTPACKET for an empty answer, or a
 * short one to an exact control; UHIOERR_BADPARAMS if 2.0 has no such
 * control, or for a graphic equalizer, whose value is no number.
 */
static LONG uacCodec20Get(APTR context, const struct UacAddress *address, LONG *value)
{
    struct UacWire *wire = context;
    struct UacRequest request;
    const struct UacSelector20 *row = uacRow20(wire->uwi_Function, address, ADC2_CUR, TRUE, &request);
    ULONG actual = 0;

    *value = 0;
    if(!row || (row->us_Shape == UACSH_BANDS))
    {
        return UHIOERR_BADPARAMS;
    }
    LONG error = uacWireGet(wire, &request, wire->uwi_Reply, request.urq_Length, &actual);

    if(error || !actual)
    {
        return error ? error : UHIOERR_RUNTPACKET;
    }
    *value = uacValue20(row, address->uad_Kind, wire->uwi_Reply, actual);
    return 0;
}

/**
 * uacCodec20Set() - Write a number to a control's CUR (ADC 2.0 §5.2.2), at
 * the parameter's size.
 * @context: the UacWire.
 * @address: the control.
 * @value: the number; what doesn't fit the parameter is dropped.
 *
 * With the quirk "ignore control errors" a failed write counts as done: the
 * devices it names apply writes they fail (behaviour §3). A failed read
 * stays a failure, as its answer is missing.
 *
 * Return: 0 or a USB error; UHIOERR_BADPARAMS if 2.0 has no such control, or
 * its value is no number.
 */
static LONG uacCodec20Set(APTR context, const struct UacAddress *address, LONG value)
{
    struct UacWire *wire = context;
    struct UacRequest request;
    const struct UacSelector20 *row = uacRow20(wire->uwi_Function, address, ADC2_CUR, FALSE, &request);
    UBYTE bytes[UAC_NUMBER_BYTES];

    if(!row || ((row->us_Shape != UACSH_NUMBER) && (row->us_Shape != UACSH_EXACT)))
    {
        return UHIOERR_BADPARAMS;
    }
    uacPutLe(bytes, (ULONG) value, request.urq_Length);
    return uacWireSend(wire, &request, bytes, request.urq_Length);
}

/**
 * uacBands20() - Read the bands of a graphic equalizer's CUR answer (ADC
 * 2.0 Table 5-12): bmBandsPresent, then a signed byte per band it names,
 * ascending, in 1/4 dB.
 * @answer: the answer, at least its bmBandsPresent.
 * @actual: the bytes that came.
 * @values: set at n for each band n the answer carries a value for.
 *
 * A short answer gives the bands its bytes reach.
 *
 * Return: the bands it carried values for, bit n for band
 * UAC_EQ_FIRST_BAND + n.
 */
static ULONG uacBands20(const UBYTE *answer, ULONG actual, LONG *values)
{
    ULONG listed = uacLe(answer, UAC_EQ_HEAD) & UAC_EQ_BAND_MASK;
    ULONG present = 0;
    ULONG at = UAC_EQ_HEAD;

    for(ULONG band = 0; (band < UAC_EQ_BANDS) && (at < actual); band++)
    {
        if(listed & (1UL << band))
        {
            values[band] = uacNumber20(&answer[at++], 1, TRUE);
            present |= 1UL << band;
        }
    }
    return present;
}

/**
 * uacCodec20GetBands() - Read a graphic equalizer's CUR (ADC 2.0
 * §5.2.5.7.6): the bands present and each one's value (uacBands20()).
 * @context: the UacWire.
 * @address: the equalizer.
 * @present: set to the bands read, bit n for band UAC_EQ_FIRST_BAND + n; 0
 *           when the read fails.
 * @values: set at n for each band read; the others are left as they are.
 *
 * Return: 0 or a USB error; UHIOERR_RUNTPACKET for an answer short of
 * bmBandsPresent; UHIOERR_BADPARAMS for a control that is no graphic
 * equalizer.
 */
static LONG uacCodec20GetBands(APTR context, const struct UacAddress *address, ULONG *present, LONG *values)
{
    struct UacWire *wire = context;
    struct UacRequest request;
    const struct UacSelector20 *row = uacRow20(wire->uwi_Function, address, ADC2_CUR, TRUE, &request);
    ULONG actual = 0;

    *present = 0;
    if(!row || (row->us_Shape != UACSH_BANDS))
    {
        return UHIOERR_BADPARAMS;
    }
    LONG error = uacWireGet(wire, &request, wire->uwi_Reply, request.urq_Length, &actual);

    if(error || (actual < UAC_EQ_HEAD))
    {
        return error ? error : UHIOERR_RUNTPACKET;
    }
    *present = uacBands20(wire->uwi_Reply, actual, values);
    return 0;
}

/**
 * uacCodec20SetBands() - Write bands of a graphic equalizer (ADC 2.0
 * §5.2.5.7.6): bmBandsPresent names the bands the SET carries, then a byte
 * per band, ascending.
 * @context: the UacWire.
 * @address: the equalizer.
 * @bands: the bands to write, bit n for band UAC_EQ_FIRST_BAND + n; the
 *         reserved bits are dropped.
 * @values: the values, at n for band n; one byte each on the wire.
 *
 * Return: 0 or a USB error; UHIOERR_BADPARAMS for a control that is no
 * graphic equalizer.
 */
static LONG uacCodec20SetBands(APTR context, const struct UacAddress *address, ULONG bands, const LONG *values)
{
    struct UacWire *wire = context;
    struct UacRequest request;
    const struct UacSelector20 *row = uacRow20(wire->uwi_Function, address, ADC2_CUR, FALSE, &request);
    UBYTE bytes[UAC_EQ_ROOM];
    ULONG length = UAC_EQ_HEAD;

    if(!row || (row->us_Shape != UACSH_BANDS))
    {
        return UHIOERR_BADPARAMS;
    }
    bands &= UAC_EQ_BAND_MASK;
    uacPutLe(bytes, bands, UAC_EQ_HEAD);
    for(ULONG band = 0; band < UAC_EQ_BANDS; band++)
    {
        if(bands & (1UL << band))
        {
            bytes[length++] = (UBYTE) values[band];
        }
    }
    return uacWireSend(wire, &request, bytes, length);
}

/**
 * uacCodec20Range() - Read a control's RANGE (ADC 2.0 §5.2.3): the count
 * first, then as many subranges as there is room for.
 * @context: the UacWire.
 * @address: the control.
 * @subranges: where they go.
 * @room: how many fit; UAC_MAX_SUBRANGES at most are read.
 * @count: set to the subranges that came whole.
 *
 * Return: 0 or a USB error; UHIOERR_RUNTPACKET if the count doesn't come;
 * UHIOERR_BADPARAMS if the control has no RANGE or there is no room.
 */
static LONG uacCodec20Range(APTR context, const struct UacAddress *address, struct UacSubrange *subranges,
                            ULONG room, ULONG *count)
{
    struct UacWire *wire = context;
    struct UacRequest request;
    struct ClsSetup setup;
    ULONG header = sizeof(struct Adc2RangeHeader);
    ULONG actual = 0;

    *count = 0;
    if(!uacRow20(wire->uwi_Function, address, ADC2_RANGE, TRUE, &request) || !request.urq_RangeWidth || !room)
    {
        return UHIOERR_BADPARAMS;
    }
    uacWireSetup(&request, header, &setup);
    LONG error = clsEp0Request(wire->uwi_Ep0, &setup, wire->uwi_Reply, &actual);

    if(error || (actual < header))
    {
        uacWireRecord(wire, &setup, wire->uwi_Reply, actual, error);
        return error ? error : UHIOERR_RUNTPACKET;
    }
    ULONG wanted = uacLe16(wire->uwi_Reply);

    wanted = (wanted < room) ? wanted : room;
    wanted = (wanted < UAC_MAX_SUBRANGES) ? wanted : UAC_MAX_SUBRANGES;
    error = uacWireGet(wire, &request, wire->uwi_Reply, header + wanted * UAC_RANGE_SUBRANGE_VALUES *
                       request.urq_RangeWidth, &actual);
    if(!error)
    {
        *count = uacRange20Decode(wire->uwi_Reply, actual, request.urq_RangeWidth, uacSigned20(address->uad_Kind),
                                  subranges, wanted);
    }
    return error;
}

const struct UacCodec UacCodec20 =
{
    .uco_Get = uacCodec20Get,
    .uco_Set = uacCodec20Set,
    .uco_Range = uacCodec20Range,
    .uco_GetBands = uacCodec20GetBands,
    .uco_SetBands = uacCodec20SetBands,
};

/* The controls of an AudioStreaming interface, the originator with entity 0 */
static const enum UacControlKind InterfaceKinds[] = { UACC_ACTIVE_ALTERNATE, UACC_VALID_ALTERNATES };

/**
 * uacStatusOriginator() - Give the entity a status message names, after the
 * quirk set's remaps (behaviour §11).
 * @function: the model.
 * @entity: the ID the message gives.
 *
 * Return: the entity ID the message means.
 */
static UacEntityId uacStatusOriginator(const struct UacFunction *function, UacEntityId entity)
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

/**
 * uacStatusStream() - Test whether an interface is one of the function's
 * AudioStreaming interfaces.
 * @function: the model.
 * @interface: the interface number.
 *
 * Return: TRUE if it is.
 */
static BOOL uacStatusStream(const struct UacFunction *function, UacInterfaceNumber interface)
{
    for(ULONG i = 0; i < function->uf_StreamCount; i++)
    {
        if(function->uf_Streams[i].usi_Interface == interface)
        {
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * uacStatusMatch() - Test whether a kind is the control a selector names on
 * an entity kind.
 * @entity: the originator's UACE_* kind, UACE_NONE for an AudioStreaming
 *          interface.
 * @kind: the UACC_* kind tried.
 * @selector: the control selector of the message.
 *
 * Return: TRUE if 2.0 has the kind there, under that selector.
 */
static BOOL uacStatusMatch(enum UacEntityKind entity, enum UacControlKind kind, UBYTE selector)
{
    const struct UacSelector20 *row = uacSelector20(entity, kind);

    return row && (row->us_Selector == selector);
}

/**
 * uacStatusKind() - Find the control a selector names: among the entity's
 * control rows, or an AudioStreaming interface's controls for entity 0.
 * @function: the model.
 * @address: the control's entity and interface; its kind is set.
 * @selector: the control selector of the message.
 *
 * Return: TRUE if the originator has such a control.
 */
static BOOL uacStatusKind(const struct UacFunction *function, struct UacAddress *address, UBYTE selector)
{
    const struct UacEntity *entity = address->uad_Entity ? uacFindEntity(function, address->uad_Entity) : NULL;
    const struct UacControl *controls = entity ? &function->uf_Controls[entity->ue_FirstControl] : NULL;

    for(ULONG i = 0; entity && (i < entity->ue_ControlCount); i++)
    {
        if(uacStatusMatch(entity->ue_Kind, controls[i].uct_Kind, selector))
        {
            address->uad_Kind = controls[i].uct_Kind;
            return TRUE;
        }
    }
    BOOL stream = !address->uad_Entity && uacStatusStream(function, address->uad_Interface);

    for(ULONG i = 0; stream && (i < CLS_COUNT(InterfaceKinds)); i++)
    {
        if(uacStatusMatch(UACE_NONE, InterfaceKinds[i], selector))
        {
            address->uad_Kind = InterfaceKinds[i];
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * uacStatusWanted() - Test whether a status message is one to decode
 * (behaviour §11): class-specific, from an interface, CUR or RANGE.
 * @message: the message.
 *
 * Return: FALSE for a message to drop.
 */
static BOOL uacStatusWanted(const struct Adc2StatusMessage *message)
{
    BOOL attribute = (message->bAttribute == ADC2_CUR) || (message->bAttribute == ADC2_RANGE);

    return !(message->bInfo & (ADC2_STATUS_VENDOR | ADC2_STATUS_ENDPOINT)) && attribute;
}

/**
 * uacStatusChannel() - Test a decoded message's channel (behaviour §11): a
 * channel below 64; a mixer control's number, which names a crosspoint,
 * not a channel, may be any.
 * @address: the control the message names.
 *
 * Return: FALSE for a message to drop.
 */
static BOOL uacStatusChannel(const struct UacAddress *address)
{
    return (address->uad_Kind == UACC_MIXER) || (address->uad_Channel < UAC_MAX_CHANNELS);
}

/**
 * uacStatus20() - Decode a 2.0 status message (ADC 2.0 §6.1) into an event.
 * @function: the model: the originators, their controls and the remaps.
 * @message: the message as it came.
 * @length: its length; 6 is the message's.
 * @event: the event.
 *
 * Return: FALSE for a message to drop: too short, vendor-specific, from an
 * endpoint, MEM, no control the model has, or a channel of 64 or above.
 */
BOOL uacStatus20(const struct UacFunction *function, const UBYTE *message, ULONG length, struct UacEvent *event)
{
    const struct Adc2StatusMessage *wire = (const struct Adc2StatusMessage *) message;

    if((length < sizeof(*wire)) || !uacStatusWanted(wire))
    {
        return FALSE;
    }
    UWORD value = uacLe16(wire->wValue);
    UWORD index = uacLe16(wire->wIndex);
    struct UacAddress address =
    {
        .uad_Channel = uacLowByte(value),
        .uad_Entity = uacStatusOriginator(function, uacHighByte(index)),
        .uad_Kind = UACC_NONE,
        .uad_Interface = uacLowByte(index),
    };

    if(!uacStatusKind(function, &address, uacHighByte(value)) || !uacStatusChannel(&address))
    {
        return FALSE;
    }
    event->uev_Address = address;
    event->uev_Attribute = (wire->bAttribute == ADC2_RANGE) ? UACEA_RANGE : UACEA_VALUE;
    event->uev_Pad = 0;
    return TRUE;
}
