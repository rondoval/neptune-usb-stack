#ifndef UAC_SET_H
#define UAC_SET_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the descriptor set
 *----------------------------------------------------------------------------
 * What a binding read from its device (design §4.1): the configuration's
 * descriptors, its strings and the class GETs sent while binding. The model,
 * the clock table, the port map and the control ranges are a function of it
 * alone (design §5.3). Pure: the source that gathered the set owns its image,
 * the binding's store its strings and replies.
 */

#include <exec/types.h>

#include "model/uac_types.h"

/* Device speed, as the descriptor set's header gives it */
enum UacSpeed : UBYTE
{
    UACS_LOW,
    UACS_FULL,
    UACS_HIGH,
    UACS_SUPER,
    UACS_SUPER_PLUS,
    UACS_SPEEDS                 /* how many */
};

/* A string the set holds */
struct UacString
{
    const char *ust_Text;     /* Latin-1, NUL-terminated */
    UacStringIndex ust_Index; /* the string descriptor index, 1 to 255 */
};

/* A class GET sent while binding, and its answer (design §5.3) */
struct UacReply
{
    const UBYTE *urp_Data;   /* the answer, urp_Length bytes */
    LONG urp_Error;          /* 0, or what came instead: a USB error, or a negative exec I/O error */
    UWORD urp_Value;         /* wValue */
    UWORD urp_Index;         /* wIndex */
    UWORD urp_Length;        /* bytes that came */
    UBYTE urp_Request;       /* bRequest */
};

/* The descriptor set (design §4.1): what a binding read from its device.
   The source that gathered it owns the header and the image, and the
   binding's store (uacSetAttach()) the strings and replies; the model points
   into the image. */
struct UacDescSet
{
    const UBYTE *uds_Image;                  /* the configuration, as received */
    const struct UacString *uds_Strings;     /* the strings fetched while binding */
    const struct UacReply *uds_Replies;      /* the GETs recorded, in the order sent */
    ULONG uds_ImageLength;                   /* bytes */
    UWORD uds_StringCount;                   /* at most UAC_STRING_ROOM */
    UWORD uds_ReplyCount;                    /* at most UAC_REPLY_ROOM */
    UWORD uds_Vendor;                        /* idVendor */
    UWORD uds_Product;                       /* idProduct */
    UWORD uds_Device;                        /* bcdDevice */
    enum UacSpeed uds_Speed;                 /* the device's bus speed */
    UBYTE uds_Config;                        /* bConfigurationValue */
    UacInterfaceNumber uds_ControlInterface; /* the bound AudioControl interface */
    UacStringIndex uds_ManufacturerString;   /* iManufacturer, 0: none */
    UacStringIndex uds_ProductString;        /* iProduct, 0: none */
};

#define UAC_STRING_INDICES 256    /* the string descriptor index space: 8 bits, 0 for none */
#define UAC_STRING_ROOM   64       /* strings a binding keeps */
#define UAC_STRING_TEXT   4096     /* their text */
#define UAC_REPLY_ROOM    128      /* replies a binding records */
#define UAC_REPLY_DATA    16384    /* their bytes */

/* What a binding adds to its set while it binds: the strings it fetched and
   the replies it recorded, in room allocated once. What finds no room is
   counted, and the dump says so. */
struct UacSetStore
{
    struct UacString uss_Strings[UAC_STRING_ROOM]; /* the set's uds_Strings */
    struct UacReply uss_Replies[UAC_REPLY_ROOM];   /* the set's uds_Replies */
    char uss_Text[UAC_STRING_TEXT];                /* the strings' text, NUL-terminated, end to end */
    UBYTE uss_Data[UAC_REPLY_DATA];                /* the replies' bytes, end to end */
    ULONG uss_TextUsed;                            /* bytes of uss_Text taken */
    ULONG uss_DataUsed;                            /* bytes of uss_Data taken */
    ULONG uss_Lost;                                /* strings and replies that found no room */
};

const char *uacSetFindString(const struct UacDescSet *set, UacStringIndex index);
const struct UacReply *uacSetFindReply(const struct UacDescSet *set, UBYTE request, UWORD value, UWORD index);
void uacSetAttach(struct UacDescSet *set, struct UacSetStore *store);
BOOL uacSetAddString(struct UacDescSet *set, struct UacSetStore *store, UacStringIndex index, const char *text);
BOOL uacSetAddReply(struct UacDescSet *set, struct UacSetStore *store, const struct UacReply *reply);

#endif /* UAC_SET_H */
