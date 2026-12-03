#ifndef CLS_DESC_H
#define CLS_DESC_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: descriptor walker
 *----------------------------------------------------------------------------
 * Steps through a configuration's descriptors as received. Generic: no
 * class type appears here (design §2: it moves beside classes/common.h).
 */

#include <exec/types.h>

/* A walk over a byte image, and the descriptor it stands on */
struct ClsDescWalk
{
    const UBYTE *cdw_Image;   /* the descriptors as received; the offsets count from here */
    const UBYTE *cdw_Desc;    /* the current descriptor; NULL before the first */
    ULONG cdw_End;            /* the walk stops here */
    ULONG cdw_Next;           /* offset of the next descriptor */
    ULONG cdw_Offset;         /* offset of the current one */
    UBYTE cdw_Length;         /* its bLength */
    UBYTE cdw_Type;           /* its bDescriptorType */
    UBYTE cdw_Subtype;        /* its third byte, 0 when bLength is below 3 */
    UBYTE cdw_Pad;            /* padding: rounds the size up to a multiple of four bytes */
};

void clsDescBegin(struct ClsDescWalk *walk, const UBYTE *image, ULONG length);
BOOL clsDescNext(struct ClsDescWalk *walk);
void clsDescAlternate(struct ClsDescWalk *walk, const struct ClsDescWalk *at);

#endif /* CLS_DESC_H */
