/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ADC 1.0 request codec
 *----------------------------------------------------------------------------
 * The wire side of a neutral address (ADC 1.0 §5.2.1): which selector a kind
 * is on which entity, its parameter size, and the setup fields. bRequest
 * names the attribute: CUR, MIN, MAX or RES. bmRequestType is class,
 * interface or endpoint; wValue the selector and channel, or a mixer
 * control's input and output channels; wIndex the entity and the
 * AudioControl interface, or the endpoint address in full.
 *
 * The services get the numbers a 2.0 device would give (design §5.2): MIN,
 * MAX and RES make one subrange, and a delay, 1/64 ms on the wire, is
 * seconds in 10.22 fixed point.
 *
 * Ports: the operations go through the EP0 policy. While binding, every GET
 * and its answer is recorded in the descriptor set (design §5.3).
 */

#include <devices/usbhcd_common.h>

#include "codec/uac_codec.h"
#include "codec/uac_request.h"
#include "common/cls_bits.h"
#include "common/cls_count.h"
#include "model/uac_kinds.h"
#include "model/uac_wire10.h"
#include "quirks/uac_quirks.h"

#define UAC_DELAY_UP           8192      /* 1/64 ms to 10.22 seconds: 2^22 / 64000 = 8192 / 125 */
#define UAC_DELAY_DOWN         125
#define UAC_DELAY_WIRE_MAX     0xffffUL  /* the longest delay the two-byte parameter holds */
#define UAC_DELAY_NEUTRAL_MAX  (UAC_DELAY_WIRE_MAX * UAC_DELAY_UP / UAC_DELAY_DOWN + 1)  /* it, in 10.22 seconds,
                                            rounded up: what is above goes out as the longest */
#define UAC_SECOND_FORM        0xff      /* the channel number of a request for every channel at once: never sent */
#define UAC_FINEST_STEPS       16        /* halvings of a two-byte RES at most */

/* How a row's answer becomes a number */
enum UacShape10 : UBYTE
{
    UACS1_NUMBER,             /* little-endian; signed for the dB kinds */
    UACS1_DELAY,              /* a number in 1/64 ms, given as seconds in 10.22 fixed point */
    UACS1_BANDS               /* a graphic EQ's bmBandsPresent, then a byte per band: uco_GetBands, uco_SetBands */
};

/* What else a row says */
#define UACR1F_RANGE   0x01   /* has MIN, MAX and RES */
#define UACR1F_FINEST  0x02   /* a level whose RES is first set as fine as the device takes (behaviour §10) */

/* One row: a control kind on an entity kind */
struct UacSelector10
{
    enum UacEntityKind us_Entity; /* the entity's kind; UACE_NONE: an endpoint */
    enum UacControlKind us_Kind;  /* the control's kind */
    UBYTE us_Selector;            /* the 1.0 control selector, wValue's high byte; unused for a mixer's */
    UBYTE us_Size;                /* bytes asked for: the parameter's, or a variable one's room */
    enum UacShape10 us_Shape;     /* how the answer becomes a number */
    UBYTE us_Flags;               /* UACR1F_* */
    UBYTE us_Policy;              /* CLS_EP0F_* of its reads: unit requests come whole or count as failed, endpoint
                                     requests are sent once (behaviour §3) */
};

static const struct UacSelector10 Selectors10[] =
{
    { UACE_FEATURE, UACC_MUTE, ADC1_FU_MUTE_CONTROL, 1, UACS1_NUMBER, 0, CLS_EP0F_WHOLE },
    { UACE_FEATURE, UACC_VOLUME, ADC1_FU_VOLUME_CONTROL, 2, UACS1_NUMBER, UACR1F_RANGE | UACR1F_FINEST,
      CLS_EP0F_WHOLE },
    { UACE_FEATURE, UACC_BASS, ADC1_FU_BASS_CONTROL, 1, UACS1_NUMBER, UACR1F_RANGE, CLS_EP0F_WHOLE },
    { UACE_FEATURE, UACC_MID, ADC1_FU_MID_CONTROL, 1, UACS1_NUMBER, UACR1F_RANGE, CLS_EP0F_WHOLE },
    { UACE_FEATURE, UACC_TREBLE, ADC1_FU_TREBLE_CONTROL, 1, UACS1_NUMBER, UACR1F_RANGE, CLS_EP0F_WHOLE },
    { UACE_FEATURE, UACC_GRAPHIC_EQ, ADC1_FU_GRAPHIC_EQ_CONTROL, UAC_EQ_ROOM, UACS1_BANDS, UACR1F_RANGE, 0 },
    { UACE_FEATURE, UACC_AGC, ADC1_FU_AGC_CONTROL, 1, UACS1_NUMBER, 0, CLS_EP0F_WHOLE },
    { UACE_FEATURE, UACC_DELAY, ADC1_FU_DELAY_CONTROL, 2, UACS1_DELAY, UACR1F_RANGE, CLS_EP0F_WHOLE },
    { UACE_FEATURE, UACC_BASS_BOOST, ADC1_FU_BASS_BOOST_CONTROL, 1, UACS1_NUMBER, 0, CLS_EP0F_WHOLE },
    { UACE_FEATURE, UACC_LOUDNESS, ADC1_FU_LOUDNESS_CONTROL, 1, UACS1_NUMBER, 0, CLS_EP0F_WHOLE },
    { UACE_SELECTOR, UACC_SELECTOR, 0, 1, UACS1_NUMBER, 0, CLS_EP0F_WHOLE },
    { UACE_MIXER, UACC_MIXER, 0, 2, UACS1_NUMBER, UACR1F_RANGE | UACR1F_FINEST, CLS_EP0F_WHOLE },
    { UACE_NONE, UACC_CLOCK_FREQUENCY, ADC1_EP_SAMPLING_FREQ_CONTROL, FMT1_RATE_BYTES, UACS1_NUMBER, 0,
      CLS_EP0F_ONCE | CLS_EP0F_WHOLE },
    { UACE_NONE, UACC_PITCH, ADC1_EP_PITCH_CONTROL, 1, UACS1_NUMBER, 0, CLS_EP0F_ONCE },
};

/**
 * uacSelector10() - Find the row of a control kind on an entity kind.
 * @entity: the entity's UACE_* kind, UACE_NONE for endpoint controls.
 * @kind: the UACC_* kind.
 *
 * Return: the row, or NULL if 1.0 has no such control on that entity kind.
 */
static const struct UacSelector10 *uacSelector10(enum UacEntityKind entity, enum UacControlKind kind)
{
    for(ULONG i = 0; i < CLS_COUNT(Selectors10); i++)
    {
        if((Selectors10[i].us_Kind == kind) && (Selectors10[i].us_Entity == entity))
        {
            return &Selectors10[i];
        }
    }
    return NULL;
}

/**
 * uacMixerValue10() - Give the wValue of a mixer control (ADC 1.0
 * §5.2.2.2.3): its input channel in the high byte, its output channel in
 * the low, both from 1.
 * @function: the model: the mixer's own cluster is its output.
 * @address: the control; its channel is the crosspoint's bit number, which
 *           counts the outputs of input 1 first.
 * @value: set to wValue.
 *
 * Return: FALSE if the mixer has no output channels of its own, or the
 * crosspoint is past what a byte numbers.
 */
static BOOL uacMixerValue10(const struct UacFunction *function, const struct UacAddress *address, UWORD *value)
{
    const struct UacEntity *mixer = uacFindEntity(function, address->uad_Entity);
    const struct UacCluster *cluster = uacFindCluster(function, mixer->ue_Cluster);
    ULONG outputs = cluster ? cluster->ucl_Channels : 0;

    if(!outputs || (address->uad_Channel / outputs + 1 >= UAC_SECOND_FORM))
    {
        return FALSE;
    }
    *value = uacWord((UBYTE) (address->uad_Channel / outputs + 1), (UBYTE) (address->uad_Channel % outputs + 1));
    return TRUE;
}

/**
 * uacValue10() - Give the wValue of a control.
 * @function: the model.
 * @row: the control's row.
 * @address: the control.
 * @value: set to wValue: the selector and the channel, or a mixer's
 *         channels; a selector unit's and an endpoint's have no channel.
 *
 * Return: FALSE for a channel the request can't carry: the number of the
 * second form or above, or a mixer crosspoint out of reach.
 */
static BOOL uacValue10(const struct UacFunction *function, const struct UacSelector10 *row,
                       const struct UacAddress *address, UWORD *value)
{
    if(row->us_Entity == UACE_MIXER)
    {
        return uacMixerValue10(function, address, value);
    }
    BOOL channels = (row->us_Entity == UACE_FEATURE);

    *value = uacWord(row->us_Selector, channels ? uacLowByte(address->uad_Channel) : 0);
    return !channels || (address->uad_Channel < UAC_SECOND_FORM);
}

/**
 * uacTarget10() - Fill in who a request goes to: a unit through the
 * AudioControl interface, or an endpoint.
 * @function: the model: the AudioControl interface.
 * @address: the control.
 * @in: TRUE for a GET, FALSE for a SET.
 * @out: the request; its bmRequestType and wIndex are set.
 */
static void uacTarget10(const struct UacFunction *function, const struct UacAddress *address, BOOL in,
                        struct UacRequest *out)
{
    UBYTE direction = in ? URTF_IN : URTF_OUT;

    if(address->uad_Entity)
    {
        out->urq_RequestType = (UBYTE) (direction | URTF_CLASS | URTF_INTERFACE);
        out->urq_Index = uacWord(address->uad_Entity, function->uf_ControlInterface);
    }
    else
    {
        out->urq_RequestType = (UBYTE) (direction | URTF_CLASS | URTF_ENDPOINT);
        out->urq_Index = address->uad_Endpoint;
    }
}

/**
 * uacRow10() - Turn a neutral address into a 1.0 class request, and give
 * the selector table's row for it.
 * @function: the model: the entity's kind and the AudioControl interface.
 * @address: the control.
 * @code: the ADC1_* request code: the attribute, and GET or SET.
 * @out: the request.
 *
 * A GET keeps the row's policy; a SET is never asked to come whole, as it
 * has no answer.
 *
 * Return: the row, or NULL if 1.0 has no such control on that entity, an
 * endpoint control comes without an endpoint, or its channel is one the
 * request can't carry.
 */
static const struct UacSelector10 *uacRow10(const struct UacFunction *function, const struct UacAddress *address,
                                            UBYTE code, struct UacRequest *out)
{
    enum UacEntityKind kind;

    if(!uacWireEntityKind(function, address->uad_Entity, &kind))
    {
        return NULL;
    }
    const struct UacSelector10 *row = uacSelector10(kind, address->uad_Kind);
    BOOL in = (code & ADC1_REQUEST_GET) ? TRUE : FALSE;

    if(!row || (!address->uad_Entity && !address->uad_Endpoint) || !uacValue10(function, row, address, &out->urq_Value))
    {
        return NULL;
    }
    uacTarget10(function, address, in, out);
    out->urq_Request = code;
    out->urq_Length = row->us_Size;
    out->urq_RangeWidth = 0;
    out->urq_Policy = in ? row->us_Policy : (UBYTE) (row->us_Policy & ~CLS_EP0F_WHOLE);
    return row;
}

/**
 * uacDelayIn10() - Turn a 1.0 delay into the neutral one.
 * @wire: the delay in 1/64 ms (ADC 1.0 §5.2.2.4.3.7).
 *
 * Return: it in seconds, 10.22 fixed point, rounded to the nearest.
 */
static LONG uacDelayIn10(ULONG wire)
{
    return (LONG) ((wire * UAC_DELAY_UP + UAC_DELAY_DOWN / 2) / UAC_DELAY_DOWN);
}

/**
 * uacDelayOut10() - Turn a neutral delay into a 1.0 one.
 * @neutral: the delay in seconds, 10.22 fixed point.
 *
 * Return: it in 1/64 ms, rounded to the nearest; the longest the parameter
 * holds for what is above.
 */
static ULONG uacDelayOut10(ULONG neutral)
{
    if(neutral >= UAC_DELAY_NEUTRAL_MAX)
    {
        return UAC_DELAY_WIRE_MAX;
    }
    return (neutral * UAC_DELAY_DOWN + UAC_DELAY_UP / 2) / UAC_DELAY_UP;
}

/**
 * uacNumber10() - Turn an answer into a number, by its row's shape.
 * @row: the control's row.
 * @bytes: the answer.
 * @actual: the bytes that came, at least one.
 * @sign: TRUE to sign-extend a number.
 * @value: set to the number: a graphic equalizer's is its first band's, as
 *         its MIN, MAX and RES come a band at a time (ADC 1.0 Table 5-27).
 *
 * Return: FALSE for a graphic equalizer's answer without a band.
 */
static BOOL uacNumber10(const struct UacSelector10 *row, const UBYTE *bytes, ULONG actual, BOOL sign, LONG *value)
{
    ULONG size = (actual < row->us_Size) ? actual : row->us_Size;

    switch(row->us_Shape)
    {
        case UACS1_BANDS:
            *value = (actual > UAC_EQ_HEAD) ? uacWireNumber(&bytes[UAC_EQ_HEAD], 1, sign) : 0;
            return actual > UAC_EQ_HEAD;
        case UACS1_DELAY:
            *value = uacDelayIn10(uacLe(bytes, size));
            return TRUE;
        default:
            *value = uacWireNumber(bytes, size, sign);
            return TRUE;
    }
}

/**
 * uacAttribute10() - Read one attribute of a control as a number.
 * @wire: the codec's context.
 * @address: the control.
 * @code: ADC1_GET_CUR, ADC1_GET_MIN, ADC1_GET_MAX or ADC1_GET_RES.
 * @value: set to the number; 0 when the read fails. A step is unsigned.
 *
 * Return: 0 or a USB error; UHIOERR_RUNTPACKET for an empty answer, a short
 * one from a unit, or a graphic equalizer's without a band;
 * UHIOERR_BADPARAMS if 1.0 has no such control.
 */
static LONG uacAttribute10(struct UacWire *wire, const struct UacAddress *address, UBYTE code, LONG *value)
{
    struct UacRequest request;
    const struct UacSelector10 *row = uacRow10(wire->uwi_Function, address, code, &request);
    BOOL sign = (code != ADC1_GET_RES) && uacWireSigned(address->uad_Kind);
    ULONG actual = 0;

    *value = 0;
    if(!row)
    {
        return UHIOERR_BADPARAMS;
    }
    LONG error = uacWireGet(wire, &request, wire->uwi_Reply, request.urq_Length, &actual);

    if(error || !actual || !uacNumber10(row, wire->uwi_Reply, actual, sign, value))
    {
        return error ? error : UHIOERR_RUNTPACKET;
    }
    return 0;
}

/**
 * uacWrite10() - Write a number to one attribute of a control, at the
 * parameter's size.
 * @wire: the codec's context.
 * @address: the control.
 * @code: ADC1_SET_CUR or ADC1_SET_RES.
 * @value: the number; what doesn't fit the parameter is dropped.
 * @once: TRUE to send it once whatever the policy's retries.
 *
 * Return: 0 or a USB error; UHIOERR_BADPARAMS if 1.0 has no such control, or
 * its value is no number.
 */
static LONG uacWrite10(struct UacWire *wire, const struct UacAddress *address, UBYTE code, LONG value, BOOL once)
{
    struct UacRequest request;
    const struct UacSelector10 *row = uacRow10(wire->uwi_Function, address, code, &request);
    UBYTE bytes[UAC_NUMBER_BYTES];

    if(!row || (row->us_Shape == UACS1_BANDS))
    {
        return UHIOERR_BADPARAMS;
    }
    request.urq_Policy |= once ? CLS_EP0F_ONCE : 0;
    uacPutLe(bytes, (row->us_Shape == UACS1_DELAY) ? uacDelayOut10((ULONG) value) : (ULONG) value, request.urq_Length);
    return uacWireSend(wire, &request, bytes, request.urq_Length);
}

/**
 * uacCodec10Get() - Read a control's CUR (ADC 1.0 §5.2.1.2) as a number.
 * @context: the UacWire.
 * @address: the control.
 * @value: set to the number; 0 when the read fails.
 *
 * Return: 0 or a USB error (uacAttribute10()); UHIOERR_BADPARAMS too for a
 * graphic equalizer, whose value is no number.
 */
static LONG uacCodec10Get(APTR context, const struct UacAddress *address, LONG *value)
{
    *value = 0;
    if(address->uad_Kind == UACC_GRAPHIC_EQ)
    {
        return UHIOERR_BADPARAMS;
    }
    return uacAttribute10(context, address, ADC1_GET_CUR, value);
}

/**
 * uacCodec10Set() - Write a number to a control's CUR (ADC 1.0 §5.2.1.1).
 * @context: the UacWire.
 * @address: the control.
 * @value: the number; what doesn't fit the parameter is dropped.
 *
 * Return: 0 or a USB error (uacWrite10()).
 */
static LONG uacCodec10Set(APTR context, const struct UacAddress *address, LONG value)
{
    return uacWrite10(context, address, ADC1_SET_CUR, value, FALSE);
}

/**
 * uacFinest10() - Set a level's step as fine as the device takes (behaviour
 * §10): a 1.0 device may start with a coarser RES than it can do.
 * @wire: the codec's context.
 * @address: the control.
 * @first: the step the device gave, above 1.
 *
 * Half the step is written, and half of that, while the device takes it;
 * each once, as a refusal is the answer that ends it. Then the step is read
 * again. A write that times out ends it for the binding's other controls
 * too (uwi_NoFinerStep): each would cost another timeout.
 *
 * Return: the step the device reports after it; @first if that read fails
 * or nothing was taken.
 */
static LONG uacFinest10(struct UacWire *wire, const struct UacAddress *address, LONG first)
{
    ULONG timeouts = wire->uwi_Ep0->ce_Counters.cec_Timeouts;
    LONG step = first;
    LONG reported = 0;

    for(ULONG i = 0; (i < UAC_FINEST_STEPS) && (step > 1); i++)
    {
        if(uacWrite10(wire, address, ADC1_SET_RES, step / 2, TRUE))
        {
            break;
        }
        step /= 2;
    }
    wire->uwi_NoFinerStep = (wire->uwi_Ep0->ce_Counters.cec_Timeouts != timeouts);
    if((step == first) || uacAttribute10(wire, address, ADC1_GET_RES, &reported) || (reported <= 0))
    {
        return first;
    }
    return reported;
}

/**
 * uacFiner10() - Tell whether a control's step is to be made finer.
 * @wire: the codec's context.
 * @row: the control's row.
 *
 * Return: TRUE for a level, unless a SET_RES of this binding timed out, or
 * the device has the fix "ignore control errors": its failed writes count
 * as done, so nothing would tell a step it took from one it refused.
 */
static BOOL uacFiner10(const struct UacWire *wire, const struct UacSelector10 *row)
{
    BOOL blind = (wire->uwi_Function->uf_Quirks.uq_Bits & UACQ_IGNORE_CTRL_ERRORS) ? TRUE : FALSE;

    return (row->us_Flags & UACR1F_FINEST) && !wire->uwi_NoFinerStep && !blind;
}

/**
 * uacStep10() - Read a control's step.
 * @wire: the codec's context.
 * @address: the control.
 * @row: its row.
 *
 * Return: RES, after a level's was made as fine as the device takes
 * (uacFiner10()); 1 for a RES that fails or is 0 (behaviour §10).
 */
static LONG uacStep10(struct UacWire *wire, const struct UacAddress *address, const struct UacSelector10 *row)
{
    LONG step = 0;

    if(uacAttribute10(wire, address, ADC1_GET_RES, &step) || (step <= 0))
    {
        return 1;
    }
    return (uacFiner10(wire, row) && (step > 1)) ? uacFinest10(wire, address, step) : step;
}

/**
 * uacCodec10Range() - Read a control's range (ADC 1.0 §5.2.1.2): MAX, MIN
 * and RES, in that order, make its one subrange (behaviour §10).
 * @context: the UacWire.
 * @address: the control.
 * @subranges: where it goes.
 * @room: how many fit; one is used.
 * @count: set to 1 when the range came.
 *
 * Return: 0 or the USB error of MAX or MIN; UHIOERR_BADPARAMS if the
 * control has no range or there is no room.
 */
static LONG uacCodec10Range(APTR context, const struct UacAddress *address, struct UacSubrange *subranges,
                            ULONG room, ULONG *count)
{
    struct UacWire *wire = context;
    struct UacRequest request;
    const struct UacSelector10 *row = uacRow10(wire->uwi_Function, address, ADC1_GET_MAX, &request);

    *count = 0;
    if(!row || !(row->us_Flags & UACR1F_RANGE) || !room)
    {
        return UHIOERR_BADPARAMS;
    }
    LONG error = uacAttribute10(wire, address, ADC1_GET_MAX, &subranges[0].usr_Max);

    error = error ? error : uacAttribute10(wire, address, ADC1_GET_MIN, &subranges[0].usr_Min);
    if(error)
    {
        return error;
    }
    subranges[0].usr_Res = uacStep10(wire, address, row);
    *count = 1;
    return 0;
}

/**
 * uacCodec10GetBands() - Read a graphic equalizer's CUR (ADC 1.0 Table
 * 5-27): the bands present and each one's value (uacWireGetBands()).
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
static LONG uacCodec10GetBands(APTR context, const struct UacAddress *address, ULONG *present, LONG *values)
{
    struct UacWire *wire = context;
    struct UacRequest request;
    const struct UacSelector10 *row = uacRow10(wire->uwi_Function, address, ADC1_GET_CUR, &request);

    *present = 0;
    if(!row || (row->us_Shape != UACS1_BANDS))
    {
        return UHIOERR_BADPARAMS;
    }
    return uacWireGetBands(wire, &request, present, values);
}

/**
 * uacCodec10SetBands() - Write bands of a graphic equalizer (ADC 1.0 Table
 * 5-27): bmBandsPresent names the bands the SET carries, then a byte per
 * band, ascending.
 * @context: the UacWire.
 * @address: the equalizer.
 * @bands: the bands to write, bit n for band UAC_EQ_FIRST_BAND + n; the
 *         reserved bits are dropped.
 * @values: the values, at n for band n; one byte each on the wire.
 *
 * Return: 0 or a USB error; UHIOERR_BADPARAMS for a control that is no
 * graphic equalizer.
 */
static LONG uacCodec10SetBands(APTR context, const struct UacAddress *address, ULONG bands, const LONG *values)
{
    struct UacWire *wire = context;
    struct UacRequest request;
    const struct UacSelector10 *row = uacRow10(wire->uwi_Function, address, ADC1_SET_CUR, &request);

    if(!row || (row->us_Shape != UACS1_BANDS))
    {
        return UHIOERR_BADPARAMS;
    }
    return uacWireSetBands(wire, &request, bands, values);
}

/**
 * uacStatusTarget10() - Say who a status word's answer goes to (ADC 1.0
 * §5.2.4.2): the originator as the device named it, before any remap.
 * @function: the model: the AudioControl interface.
 * @word: the status word.
 * @request: set to the answer's bmRequestType and wIndex: an entity through
 *           the AudioControl interface, an AudioStreaming interface by its
 *           number, an endpoint by its address.
 *
 * Return: FALSE for an originator type the specification doesn't define.
 */
static BOOL uacStatusTarget10(const struct UacFunction *function, const struct Adc1StatusWord *word,
                              struct UacRequest *request)
{
    request->urq_RequestType = URTF_IN | URTF_CLASS | URTF_INTERFACE;
    switch(word->bStatusType & ADC1_STATUS_ORIGINATOR_MASK)
    {
        case ADC1_STATUS_FROM_CONTROL:
            request->urq_Index = uacWord(word->bOriginator, function->uf_ControlInterface);
            return TRUE;
        case ADC1_STATUS_FROM_STREAMING:
            request->urq_Index = word->bOriginator;
            return TRUE;
        case ADC1_STATUS_FROM_ENDPOINT:
            request->urq_RequestType = URTF_IN | URTF_CLASS | URTF_ENDPOINT;
            request->urq_Index = word->bOriginator;
            return TRUE;
        default:
            return FALSE;
    }
}

/**
 * uacCodec10StatusAnswer() - Answer a status word with Get Status (ADC 1.0
 * §3.7.1.2, §5.2.4.2), which clears the originator's pending interrupt.
 * @context: the UacWire.
 * @message: the word as it came.
 * @length: its length; 2 is a word's.
 * @sent: set to TRUE when the request went out; FALSE for a short word, a
 *        memory change, or an originator type not defined.
 *
 * Sent once: a device that refuses it is not at fault, as devices work
 * without the request (behaviour §11). The answer's content is reserved and
 * may be empty, so any length is taken and nothing is read from it. A word
 * that says memory changed asks for Get Memory instead, which the class
 * doesn't send.
 *
 * Return: 0 or the request's USB error; 0 when none went out.
 */
static LONG uacCodec10StatusAnswer(APTR context, const UBYTE *message, ULONG length, BOOL *sent)
{
    struct UacWire *wire = context;
    const struct Adc1StatusWord *word = (const struct Adc1StatusWord *) message;
    struct UacRequest request =
    {
        .urq_Length = sizeof(*word),
        .urq_Request = ADC1_GET_STAT,
        .urq_Policy = CLS_EP0F_ONCE,
    };
    ULONG actual = 0;

    *sent = (length >= sizeof(*word)) && !(word->bStatusType & ADC1_STATUS_MEMORY_CHANGED) &&
            uacStatusTarget10(wire->uwi_Function, word, &request);
    if(!*sent)
    {
        return 0;
    }
    return uacWireGet(wire, &request, wire->uwi_Reply, request.urq_Length, &actual);
}

const struct UacCodec UacCodec10 =
{
    .uco_Get = uacCodec10Get,
    .uco_Set = uacCodec10Set,
    .uco_Range = uacCodec10Range,
    .uco_GetBands = uacCodec10GetBands,
    .uco_SetBands = uacCodec10SetBands,
    .uco_StatusAnswer = uacCodec10StatusAnswer,
};

/**
 * uacStatus10() - Decode a 1.0 status word (ADC 1.0 Table 3-1) into an
 * event. A word names who changed, not what: the event is for every control
 * of the entity.
 * @function: the model: the entities and the remaps.
 * @message: the word as it came.
 * @length: its length; 2 is a word's.
 * @event: the event: the entity, with no control kind.
 *
 * Return: FALSE for a word to drop (behaviour §11): too short, not from the
 * AudioControl interface, memory changed, the interface itself, or an entity
 * the model doesn't have.
 */
BOOL uacStatus10(const struct UacFunction *function, const UBYTE *message, ULONG length, struct UacEvent *event)
{
    const struct Adc1StatusWord *word = (const struct Adc1StatusWord *) message;

    if((length < sizeof(*word)) || (word->bStatusType & (ADC1_STATUS_ORIGINATOR_MASK | ADC1_STATUS_MEMORY_CHANGED)))
    {
        return FALSE;
    }
    UacEntityId entity = uacWireOriginator(function, word->bOriginator);

    if(!word->bOriginator || !uacFindEntity(function, entity))
    {
        return FALSE;
    }
    event->uev_Address = (struct UacAddress) { .uad_Entity = entity, .uad_Kind = UACC_NONE };
    event->uev_Attribute = UACEA_VALUE;
    event->uev_Pad = 0;
    return TRUE;
}
