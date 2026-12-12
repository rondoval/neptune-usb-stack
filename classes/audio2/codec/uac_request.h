#ifndef UAC_REQUEST_H
#define UAC_REQUEST_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the codecs' class requests
 *----------------------------------------------------------------------------
 * Private to the codecs (design §5.2): a class request's setup, sending it
 * and reading a parameter as a number; a graphic equalizer's bands, which
 * every version lays out alike; and a status originator's remap.
 */

#include "codec/uac_codec.h"
#include "model/uac_kinds.h"

#define UAC_NUMBER_BYTES          4         /* the widest parameter that is one number */
#define UAC_EQ_HEAD               4         /* a graphic EQ's bmBandsPresent: the bands its CUR or SET carries */
#define UAC_EQ_ROOM               (UAC_EQ_HEAD + UAC_EQ_BANDS)   /* a graphic EQ's CUR read: every band present */
#define UAC_EQ_BAND_MASK          ((1UL << UAC_EQ_BANDS) - 1)    /* bmBandsPresent's bands; D31..30 reserved */

/* A class request's setup, before it goes out */
struct UacRequest
{
    UWORD urq_Value;         /* wValue: control selector in the high byte, channel in the low */
    UWORD urq_Index;         /* wIndex: entity in the high byte, interface in the low; or the endpoint address */
    UWORD urq_Length;        /* the bytes asked for: the parameter's size or a variable one's room */
    UBYTE urq_RequestType;   /* bmRequestType: direction, class, interface or endpoint */
    UBYTE urq_Request;       /* bRequest: the version's request code */
    UBYTE urq_RangeWidth;    /* a range read: the value width, 0 if the control has no range */
    UBYTE urq_Policy;        /* CLS_EP0F_*: how it departs from the EP0 policy; CLS_EP0F_WHOLE on a read whose
                                short answer is a failure (behaviour §3) */
};

BOOL uacWireEntityKind(const struct UacFunction *function, UacEntityId id, enum UacEntityKind *kind);
BOOL uacWireSigned(enum UacControlKind kind);
LONG uacWireNumber(const UBYTE *bytes, ULONG size, BOOL sign);
void uacWireSetup(const struct UacRequest *request, ULONG length, struct ClsSetup *setup);
void uacWireRecord(struct UacWire *wire, const struct ClsSetup *setup, const UBYTE *buffer, ULONG actual, LONG error);
LONG uacWireGet(struct UacWire *wire, const struct UacRequest *request, UBYTE *buffer, ULONG length, ULONG *actual);
LONG uacWireSend(struct UacWire *wire, const struct UacRequest *request, UBYTE *bytes, ULONG length);
LONG uacWireGetBands(struct UacWire *wire, const struct UacRequest *request, ULONG *present, LONG *values);
LONG uacWireSetBands(struct UacWire *wire, const struct UacRequest *request, ULONG bands, const LONG *values);
UacEntityId uacWireOriginator(const struct UacFunction *function, UacEntityId entity);

#endif /* UAC_REQUEST_H */
