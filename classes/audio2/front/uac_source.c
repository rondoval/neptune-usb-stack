/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the descriptor source
 *----------------------------------------------------------------------------
 * Amiga, on the binding task. The image is every descriptor neptune.library
 * keeps for the bound interface's configuration, in configuration order,
 * copied into one block: a walk to count, then one to copy. The device
 * descriptor, which is not part of the configuration, gives the string
 * indices of the manufacturer and the product.
 */

#include <string.h>

#include <exec/memory.h>
#include <devices/usb.h>
#include <libraries/neptune.h>
#include <utility/tagitem.h>

#define EXEC_BASE_NAME SysBase

#include <proto/exec.h>
#include <proto/neptune.h>

#include "front/uac_source.h"
#include "common/cls_strbuf.h"
#include "model/uac_model.h"

/**
 * uacSourceWalk() - Walk the configuration's descriptors: count their bytes,
 * and copy them when given room.
 * @source: the source.
 * @config: the configuration (struct PsdConfig).
 * @image: where they go, or NULL to count only.
 * @room: the bytes at @image; a descriptor that would run past them is not
 *        copied, but counted.
 *
 * Return: the bytes of the whole configuration.
 */
static ULONG uacSourceWalk(struct UacSource *source, APTR config, UBYTE *image, ULONG room)
{
    struct ExecBase *SysBase = source->usr_SysBase;
    struct Library *ps = source->usr_Base;
    ULONG length = 0;

    for(APTR descriptor = NULL;
        (descriptor = psdFindDescriptor(source->usr_Device, descriptor, DDA_Config, config, TAG_END));)
    {
        UBYTE *data = NULL;
        IPTR size = 0;

        psdGetAttrs(PGA_DESCRIPTOR, descriptor,
                    DDA_DescriptorData, &data,
                    DDA_DescriptorLength, &size,
                    TAG_END);
        if(image && data && (length + size <= room))
        {
            CopyMem(data, image + length, size);
        }
        length += data ? size : 0;
    }
    return length;
}

/**
 * uacSourceSpeed() - Read the device's speed. neptune.library tells no
 * SuperSpeedPlus from SuperSpeed, so UACS_SUPER_PLUS never comes from here;
 * the parser treats both alike.
 * @source: the source.
 *
 * Return: a UACS_* speed.
 */
static enum UacSpeed uacSourceSpeed(struct UacSource *source)
{
    struct Library *ps = source->usr_Base;
    IPTR low = FALSE;
    IPTR high = FALSE;
    IPTR super = FALSE;

    psdGetAttrs(PGA_DEVICE, source->usr_Device,
                DA_IsLowspeed, &low,
                DA_IsHighspeed, &high,
                DA_IsSuperspeed, &super,
                TAG_END);
    return super ? UACS_SUPER : high ? UACS_HIGH : low ? UACS_LOW : UACS_FULL;
}

/**
 * uacSourceHeader() - Fill the set's header: the device's IDs, release,
 * speed and string indices, the configuration value, the interface.
 * @source: the source.
 * @config: the configuration (struct PsdConfig).
 * @set: the set.
 */
static void uacSourceHeader(struct UacSource *source, APTR config, struct UacDescSet *set)
{
    struct Library *ps = source->usr_Base;
    /* the device descriptor belongs to no configuration: DDA_Config NULL matches every one, without it
       only the current configuration's descriptors are searched */
    APTR descriptor = psdFindDescriptor(source->usr_Device, NULL,
                                        DDA_Config, NULL,
                                        DDA_DescriptorType, UDT_DEVICE,
                                        TAG_END);
    struct UsbStdDevDesc *device = NULL;
    IPTR vendor = 0;
    IPTR product = 0;
    IPTR release = 0;
    IPTR value = 0;
    IPTR interface = 0;

    psdGetAttrs(PGA_DEVICE, source->usr_Device,
                DA_VendorID, &vendor,
                DA_ProductID, &product,
                DA_Version, &release,
                TAG_END);
    psdGetAttrs(PGA_CONFIG, config, CA_ConfigNum, &value, TAG_END);
    psdGetAttrs(PGA_INTERFACE, source->usr_Interface, IFA_InterfaceNum, &interface, TAG_END);
    if(descriptor)
    {
        psdGetAttrs(PGA_DESCRIPTOR, descriptor, DDA_DescriptorData, &device, TAG_END);
    }
    set->uds_Vendor = (UWORD) vendor;
    set->uds_Product = (UWORD) product;
    set->uds_Device = (UWORD) release;
    set->uds_Speed = uacSourceSpeed(source);
    set->uds_Config = (UBYTE) value;
    set->uds_ControlInterface = (UBYTE) interface;
    set->uds_ManufacturerString = device ? device->iManufacturer : 0;
    set->uds_ProductString = device ? device->iProduct : 0;
}

/**
 * uacSourceGather() - Gather the set's header and image: a walk to count,
 * then one to copy into a block of that size.
 * @context: the UacSource.
 * @set: the binding's set; strings and replies are left empty.
 *
 * Return: TRUE, or FALSE when the configuration can't be had or copied, or
 * the walks disagree on its size.
 */
static BOOL uacSourceGather(APTR context, struct UacDescSet *set)
{
    struct UacSource *source = context;
    struct Library *ps = source->usr_Base;
    APTR config = NULL;

    psdGetAttrs(PGA_INTERFACE, source->usr_Interface, IFA_Config, &config, TAG_END);
    ULONG length = config ? uacSourceWalk(source, config, NULL, 0) : 0;

    source->usr_Image = length ? psdAllocVec(length) : NULL;
    if(!source->usr_Image)
    {
        return FALSE;
    }
    if(uacSourceWalk(source, config, source->usr_Image, length) != length)
    {
        psdFreeVec(source->usr_Image);
        source->usr_Image = NULL;
        return FALSE;
    }
    uacSourceHeader(source, config, set);
    set->uds_Image = source->usr_Image;
    set->uds_ImageLength = length;
    return TRUE;
}

/**
 * uacSourceRelease() - Free the image.
 * @context: the UacSource.
 * @set: the binding's set; its image is forgotten.
 */
static void uacSourceRelease(APTR context, struct UacDescSet *set)
{
    struct UacSource *source = context;
    struct Library *ps = source->usr_Base;

    psdFreeVec(source->usr_Image);
    source->usr_Image = NULL;
    set->uds_Image = NULL;
    set->uds_ImageLength = 0;
}

/**
 * uacSourceString() - Fetch a string descriptor on the EP0 pipe.
 * @context: the UacSource.
 * @index: the string descriptor index.
 * @buffer: where the text goes.
 * @size: its size.
 *
 * Return: the length, or -1 when the device gives none.
 */
static LONG uacSourceString(APTR context, UacStringIndex index, char *buffer, ULONG size)
{
    struct UacSource *source = context;
    struct Library *ps = source->usr_Base;
    STRPTR text = psdGetStringDescriptor(source->usr_Pipe, index);
    struct ClsStrBuf strbuf;

    if(!text || !size)
    {
        psdFreeVec(text);
        return -1;
    }
    clsStrBufBegin(&strbuf, buffer, size);
    clsStrBufText(&strbuf, (const char *) text);
    psdFreeVec(text);
    return (LONG) strlen(buffer);
}

const struct UacSourceOps UacSourceOps = { uacSourceGather, uacSourceRelease, uacSourceString };
