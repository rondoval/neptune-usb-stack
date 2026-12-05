#ifndef UAC_CODEC_H
#define UAC_CODEC_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the request codec seam
 *----------------------------------------------------------------------------
 * Controls are addressed in neutral terms (design §5.2); a codec per version
 * turns an address into its wire request, and a status message into a
 * neutral event (design §12.4). The services see only the codec's
 * operations, so they never know the version (arch rule 2).
 */

#include "common/cls_ep0.h"
#include "model/uac_model.h"

/* A control, addressed neutrally */
struct UacAddress
{
    UacChannel uad_Channel;           /* 0: master; a mixer crosspoint's number; at most 255 */
    UacEntityId uad_Entity;           /* 0: an AudioStreaming interface or endpoint control */
    enum UacControlKind uad_Kind;     /* the control's kind */
    UacInterfaceNumber uad_Interface; /* AudioStreaming interface controls: its number */
    UacEndpointAddress uad_Endpoint;  /* endpoint controls: the full endpoint address */
};

#define UAC_MAX_SUBRANGES  256    /* the subranges a RANGE read gives at most */
#define UAC_WIRE_REPLY     3074   /* the largest answer a codec reads: a 2.0 RANGE of 256 four-byte subranges */

/* One subrange of a RANGE (ADC 2.0 §5.2.3; 1.0's MIN, MAX and RES make one),
   as numbers: signed for the dB kinds, unsigned for the others, so a
   frequency above 0x7fffffff reads as negative */
struct UacSubrange
{
    LONG usr_Min;       /* the lowest value */
    LONG usr_Max;       /* the highest value, at least MIN */
    LONG usr_Res;       /* the step from MIN; for a frequency 0 gives MIN alone, 1 every rate up to MAX */
};

/* A codec's operations (design §5.2), on the context they are given. Values
   are numbers: the codec knows each control's size, byte order and sign, so
   the services never see the wire. Each returns 0 or a USB error;
   UHIOERR_BADPARAMS, without a request, for a control the version doesn't
   have on that entity's kind, or a channel its requests can't carry. */
struct UacCodec
{
    /* read CUR; an empty answer, or a short one to an exact control, fails (UHIOERR_RUNTPACKET) */
    LONG (*uco_Get)(APTR context, const struct UacAddress *address, LONG *value);
    /* write CUR at the control's size; UHIOERR_BADPARAMS too for a control whose value is no number */
    LONG (*uco_Set)(APTR context, const struct UacAddress *address, LONG value);
    /* read RANGE: the first subranges that came whole, at most @room; @count set to how many */
    LONG (*uco_Range)(APTR context, const struct UacAddress *address, struct UacSubrange *subranges, ULONG room,
                      ULONG *count);
    /* read a graphic equalizer's CUR (design §14.7): @present set to the bands it carries a value for, bit n
       for band UAC_EQ_FIRST_BAND + n, and @values[n] to each one's; the others are left as they are */
    LONG (*uco_GetBands)(APTR context, const struct UacAddress *address, ULONG *present, LONG *values);
    /* write the bands @bands names to a graphic equalizer, @values indexed as uco_GetBands() fills them */
    LONG (*uco_SetBands)(APTR context, const struct UacAddress *address, ULONG bands, const LONG *values);
    /* answer a status message as it came, the request that tells the device it was seen; NULL for a version
       whose messages need no answer. @sent: set to whether a request went out (a message may get none); the
       return is that request's result, 0 without one */
    LONG (*uco_StatusAnswer)(APTR context, const UBYTE *message, ULONG length, BOOL *sent);
};

/* The context of the codecs that go to a device: the EP0 policy, the model,
   and, while binding, the set every GET is recorded in (design §5.3). Only
   the binding task calls a codec, so one answer buffer serves every read. */
struct UacWire
{
    struct ClsEp0 *uwi_Ep0;            /* the EP0 policy every request goes through */
    const struct UacFunction *uwi_Function;  /* the model: entities, the control interface, quirk set */
    struct UacDescSet *uwi_Set;        /* NULL: nothing is recorded */
    struct UacSetStore *uwi_Store;     /* room for the recorded replies and their bytes */
    UBYTE uwi_Reply[UAC_WIRE_REPLY];   /* the answer being read */
    BOOL uwi_NoFinerStep;              /* a SET_RES timed out: no other control's step is made finer */
};

/* What a status message says changed (design §12.4) */
enum UacEventAttribute : UBYTE
{
    UACEA_VALUE,             /* CUR */
    UACEA_RANGE              /* RANGE */
};

/* A status message in neutral terms: the control, and what of it changed.
   Channel 0 is the master, or every channel; a mixer control's channel is
   its crosspoint's number. */
struct UacEvent
{
    struct UacAddress uev_Address;  /* the control, after the quirk set's entity remaps */
    enum UacEventAttribute uev_Attribute; /* what changed: the value or the range */
    UBYTE uev_Pad;           /* padding: rounds the size up to a multiple of four bytes */
};

/* A version's status decoder: FALSE for a message to drop */
typedef BOOL (*UacStatusDecoder)(const struct UacFunction *function, const UBYTE *message, ULONG length,
                                 struct UacEvent *event);

BOOL uacStatus20(const struct UacFunction *function, const UBYTE *message, ULONG length, struct UacEvent *event);
BOOL uacStatus10(const struct UacFunction *function, const UBYTE *message, ULONG length, struct UacEvent *event);
ULONG uacRange20Decode(const UBYTE *answer, ULONG length, ULONG width, BOOL sign, struct UacSubrange *subranges,
                       ULONG room);

extern const struct UacCodec UacCodec20;
extern const struct UacCodec UacCodec10;

#endif /* UAC_CODEC_H */
