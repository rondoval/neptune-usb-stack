/*
 *----------------------------------------------------------------------------
 *              class blocks: raw EP0 operations on neptune.library
 *----------------------------------------------------------------------------
 * Amiga. Runs on the task that owns the pipe. The pipe's NAK timeout gives
 * every request its 5,000 ms (behaviour §3); psdSetAltInterface() sends
 * nothing when the alternate is already selected.
 */

#include <devices/usbhcd_common.h>
#include <libraries/neptune.h>
#include <proto/neptune.h>
#include <utility/tagitem.h>

#include "common/cls_ep0_psd.h"

/**
 * clsEp0PsdRequest() - Send a control request on the pipe.
 * @context: the ClsEp0Psd.
 * @setup: the setup.
 * @data: the data stage, @setup's length bytes.
 * @actual: set to the bytes that came or went.
 *
 * Return: 0 or the USB error.
 */
static LONG clsEp0PsdRequest(APTR context, const struct ClsSetup *setup, APTR data, ULONG *actual)
{
    struct ClsEp0Psd *adapter = context;
    struct Library *ps = adapter->cpd_Base;

    psdPipeSetup(adapter->cpd_Pipe, setup->cs_RequestType, setup->cs_Request, setup->cs_Value, setup->cs_Index);
    LONG error = psdDoPipe(adapter->cpd_Pipe, data, setup->cs_Length);

    *actual = psdGetPipeActual(adapter->cpd_Pipe);
    return error;
}

/**
 * clsEp0PsdAlternate() - Select an alternate setting through Neptune, which
 * also sets up the controller's endpoints for it.
 * @context: the ClsEp0Psd.
 * @interface: the interface number.
 * @alternate: the alternate setting.
 *
 * Return: 0, UHIOERR_BADPARAMS if the configuration has no such alternate,
 * or the pipe's error (UHIOERR_HOSTERROR when Neptune refused without one).
 */
static LONG clsEp0PsdAlternate(APTR context, UBYTE interface, UBYTE alternate)
{
    struct ClsEp0Psd *adapter = context;
    struct Library *ps = adapter->cpd_Base;
    APTR target = psdFindInterface(adapter->cpd_Device, NULL,
                                   IFA_InterfaceNum, interface,
                                   IFA_AlternateNum, alternate,
                                   TAG_END);

    if(!target)
    {
        return UHIOERR_BADPARAMS;
    }
    if(psdSetAltInterface(adapter->cpd_Pipe, target))
    {
        return 0;
    }
    LONG error = psdGetPipeError(adapter->cpd_Pipe);

    return error ? error : UHIOERR_HOSTERROR;
}

/**
 * clsEp0PsdDelay() - Wait on the calling task.
 * @context: the ClsEp0Psd.
 * @milliseconds: how long.
 */
static void clsEp0PsdDelay(APTR context, ULONG milliseconds)
{
    struct ClsEp0Psd *adapter = context;
    struct Library *ps = adapter->cpd_Base;

    psdDelayMS(milliseconds);
}

const struct ClsEp0Ops ClsEp0PsdOps = { clsEp0PsdRequest, clsEp0PsdAlternate, clsEp0PsdDelay };
