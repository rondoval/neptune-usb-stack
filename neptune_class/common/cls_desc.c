/*
 *----------------------------------------------------------------------------
 *              class blocks: descriptor walker
 *----------------------------------------------------------------------------
 * Pure. A walk stops at a bLength below 2 and at a descriptor that runs
 * past the end, so no caller reads outside the image (behaviour §2).
 */

#include <devices/usb.h>

#include "common/cls_desc.h"

#define CLS_DESC_MIN_LENGTH     2   /* bLength and bDescriptorType */
#define CLS_DESC_SUBTYPE_LENGTH 3   /* a class-specific subtype is the third byte */

/**
 * clsDescBegin() - Start a walk over a byte image.
 * @walk: the walk to set up.
 * @image: the descriptors, as received.
 * @length: their length in bytes.
 *
 * The walk stands before the first descriptor; clsDescNext() moves onto it.
 */
void clsDescBegin(struct ClsDescWalk *walk, const UBYTE *image, ULONG length)
{
    walk->cdw_Image = image;
    walk->cdw_Desc = NULL;
    walk->cdw_End = length;
    walk->cdw_Next = 0;
    walk->cdw_Offset = 0;
    walk->cdw_Length = 0;
    walk->cdw_Type = 0;
    walk->cdw_Subtype = 0;
}

/**
 * clsDescNext() - Step onto the next descriptor.
 * @walk: the walk.
 *
 * Return: TRUE when the walk stands on a descriptor that lies wholly inside
 * the walk; FALSE at the end, at a bLength below 2, or at a descriptor that
 * runs past the end. Once FALSE, it stays FALSE.
 */
BOOL clsDescNext(struct ClsDescWalk *walk)
{
    ULONG offset = walk->cdw_Next;
    ULONG room = (offset < walk->cdw_End) ? walk->cdw_End - offset : 0;
    const UBYTE *desc = walk->cdw_Image + offset;

    if((room < CLS_DESC_MIN_LENGTH) || (desc[0] < CLS_DESC_MIN_LENGTH) || (desc[0] > room))
    {
        walk->cdw_Desc = NULL;
        walk->cdw_Next = walk->cdw_End;
        return FALSE;
    }
    walk->cdw_Desc = desc;
    walk->cdw_Offset = offset;
    walk->cdw_Length = desc[0];
    walk->cdw_Type = desc[1];
    walk->cdw_Subtype = (desc[0] >= CLS_DESC_SUBTYPE_LENGTH) ? desc[2] : 0;
    walk->cdw_Next = offset + desc[0];
    return TRUE;
}

/**
 * clsDescAlternate() - Start a walk over one alternate setting.
 * @walk: the walk to set up.
 * @at: a walk that stands on the alternate's interface descriptor.
 *
 * The new walk covers the descriptors after it, up to the next interface or
 * interface association descriptor, or the end of @at's walk.
 */
void clsDescAlternate(struct ClsDescWalk *walk, const struct ClsDescWalk *at)
{
    struct ClsDescWalk scan = *at;

    while(clsDescNext(&scan) && (scan.cdw_Type != UDT_INTERFACE) && (scan.cdw_Type != UDT_INTERFACE_ASSOCIATION))
    {
    }
    clsDescBegin(walk, at->cdw_Image, scan.cdw_Desc ? scan.cdw_Offset : at->cdw_End);
    walk->cdw_Next = at->cdw_Next;
}
