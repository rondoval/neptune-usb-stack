/*
 *----------------------------------------------------------------------------
 *              class blocks: RT-ISO handlers on neptune.library
 *----------------------------------------------------------------------------
 * Amiga. The endpoint is found on the alternate the interface has selected;
 * IN handlers ask for failed intervals too (RTA_ReportInErrors). An
 * endpoint's period can be set apart from its bInterval (clsIsoPeriod()).
 */

#include <devices/usbhcd_common.h>
#include <libraries/neptune.h>
#include <utility/hooks.h>
#include <utility/tagitem.h>
#include <proto/neptune.h>

#include "common/cls_iso.h"

#define CLS_ISO_NUMBER  0x0f
#define CLS_ISO_IN      0x80
#define CLS_ISO_TAGS    6
#define CLS_ISO_SHIFT_MAX 15    /* the longest period an isochronous endpoint has is 2^15 bus intervals */

/**
 * clsIsoFind() - Find an endpoint of an alternate.
 * @ps: neptune.library.
 * @device: the device (struct PsdDevice).
 * @interface: the interface.
 * @alternate: its alternate.
 * @endpoint: the endpoint address.
 *
 * Return: the endpoint (struct PsdEndpoint), or NULL.
 */
static APTR clsIsoFind(struct Library *ps, APTR device, UBYTE interface, UBYTE alternate, UBYTE endpoint)
{
    APTR setting = psdFindInterface(device, NULL, IFA_InterfaceNum, interface, IFA_AlternateNum, alternate, TAG_END);

    return setting ? psdFindEndpoint(setting, NULL,
                                     EA_EndpointNum, endpoint & CLS_ISO_NUMBER,
                                     EA_IsIn, (endpoint & CLS_ISO_IN) ? TRUE : FALSE,
                                     TAG_END) : NULL;
}

/**
 * clsIsoPeriod() - Give an isochronous endpoint another service interval
 * than its bInterval's: 2^@shift bus intervals (EA_Interval). To be
 * called before the endpoint's alternate is selected, which is when the
 * controller driver is told; one that can't follow serves the endpoint at
 * its bInterval. A shift above CLS_ISO_SHIFT_MAX changes nothing.
 * @ps: neptune.library.
 * @device: the device (struct PsdDevice).
 * @interface: the interface.
 * @alternate: the endpoint's alternate.
 * @endpoint: the endpoint address.
 * @shift: the exponent of the period, in bus intervals.
 */
void clsIsoPeriod(struct Library *ps, APTR device, UBYTE interface, UBYTE alternate, UBYTE endpoint, UBYTE shift)
{
    APTR found = (shift <= CLS_ISO_SHIFT_MAX) ? clsIsoFind(ps, device, interface, alternate, endpoint) : NULL;

    if(found)
    {
        psdSetAttrs(PGA_ENDPOINT, found, EA_Interval, 1UL << shift, TAG_END);
    }
}

/**
 * clsIsoAlloc() - Allocate an RT-ISO handler on an endpoint of an alternate.
 * @iso: the handler's record.
 * @ps: neptune.library.
 * @device: the device (struct PsdDevice).
 * @interface: the interface.
 * @alternate: the alternate it has selected.
 * @endpoint: the endpoint address.
 * @request: the request hook.
 * @done: the done hook.
 * @release: the release hook, or NULL.
 * @prefetch: OUT's prefetch in bytes; 0 for the HCD's.
 *
 * Return: 0, UHIOERR_BADPARAMS when the alternate has no such endpoint, or
 * UHIOERR_OUTOFMEMORY when no handler could be had.
 */
LONG clsIsoAlloc(struct ClsIso *iso, struct Library *ps, APTR device, UBYTE interface, UBYTE alternate,
                 UBYTE endpoint, struct Hook *request, struct Hook *done, struct Hook *release, ULONG prefetch)
{
    BOOL in = (endpoint & CLS_ISO_IN) ? TRUE : FALSE;
    APTR found = clsIsoFind(ps, device, interface, alternate, endpoint);
    struct TagItem tags[CLS_ISO_TAGS] =
    {
        { in ? RTA_InRequestHook : RTA_OutRequestHook, (IPTR) request },
        { in ? RTA_InDoneHook : RTA_OutDoneHook, (IPTR) done },
        { in ? RTA_ReportInErrors : RTA_OutPrefetchSize, in ? TRUE : prefetch },
        { release ? RTA_ReleaseHook : TAG_IGNORE, (IPTR) release },
        { TAG_END, 0 }
    };

    iso->cio_Base = ps;
    if(!found)
    {
        return UHIOERR_BADPARAMS;
    }
    iso->cio_Handler = psdAllocRTIsoHandlerA(found, tags);
    return iso->cio_Handler ? 0 : UHIOERR_OUTOFMEMORY;
}

/**
 * clsIsoStart() - Start the handler: the HCD calls its hooks from now on.
 * @iso: the handler's record.
 *
 * Return: 0 or the error.
 */
LONG clsIsoStart(struct ClsIso *iso)
{
    struct Library *ps = iso->cio_Base;

    return psdStartRTIso(iso->cio_Handler);
}

/**
 * clsIsoStop() - Stop the handler; it returns once the endpoint drained, and
 * no hook runs after.
 * @iso: the handler's record.
 */
void clsIsoStop(struct ClsIso *iso)
{
    struct Library *ps = iso->cio_Base;

    psdStopRTIso(iso->cio_Handler);
}

/**
 * clsIsoFree() - Free the handler, if there is one.
 * @iso: the handler's record.
 */
void clsIsoFree(struct ClsIso *iso)
{
    struct Library *ps = iso->cio_Base;

    if(iso->cio_Handler)
    {
        psdFreeRTIsoHandler(iso->cio_Handler);
        iso->cio_Handler = NULL;
    }
}
