/*
 *----------------------------------------------------------------------------
 *              class blocks: the paced EP0 policy
 *----------------------------------------------------------------------------
 * Ports: everything goes through the raw operations. A timeout, and a device
 * gone, end a request at once: retrying them only holds the binding task.
 * SET_INTERFACE is retried only after a transaction error (behaviour §8's
 * protocol error); a stall is the device's answer and stands.
 */

#include <devices/usbhcd_common.h>

#include "common/cls_count.h"
#include "common/cls_ep0.h"

#define CLS_EP0_INTERFACE_RETRIES  5
#define CLS_EP0_FIRST_BACKOFF      5      /* ms, doubled after each retry: 5, 10, 20, 40, 80 */

/* A request that ends with one of these is not retried */
static const UBYTE FinalErrors[] = { UHIOERR_TIMEOUT, UHIOERR_NAKTIMEOUT, UHIOERR_USBOFFLINE };

/* Counted as timeouts */
static const UBYTE TimeoutErrors[] = { UHIOERR_TIMEOUT, UHIOERR_NAKTIMEOUT };

/* Transaction errors: a SET_INTERFACE that ends with one is sent again */
static const UBYTE ProtocolErrors[] =
{
    UHIOERR_HOSTERROR, UHIOERR_CRCERROR, UHIOERR_BABBLE, UHIOERR_XACTERROR, UHIOERR_SPLITERROR
};

/**
 * clsEp0Listed() - Test whether an error is in a list.
 * @error: the error.
 * @list: the list.
 * @count: its length.
 *
 * Return: TRUE if it is.
 */
static BOOL clsEp0Listed(LONG error, const UBYTE *list, ULONG count)
{
    for(ULONG i = 0; i < count; i++)
    {
        if(error == list[i])
        {
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * clsEp0Init() - Set up the EP0 policy of a binding.
 * @ep0: the policy, its counters cleared.
 * @ops: the raw operations it runs on.
 * @device: passed to them.
 * @policy: the pauses and retries.
 */
void clsEp0Init(struct ClsEp0 *ep0, const struct ClsEp0Ops *ops, APTR device, const struct ClsEp0Policy *policy)
{
    struct ClsEp0Counters cleared = { 0 };

    ep0->ce_Ops = ops;
    ep0->ce_Device = device;
    ep0->ce_Policy = *policy;
    ep0->ce_Counters = cleared;
    ep0->ce_Gone = FALSE;
}

/**
 * clsEp0Gone() - Let the device go: every request and SET_INTERFACE from now
 * on fails at once with UHIOERR_USBOFFLINE, sent to nothing. A binding that
 * is released does this first: the device may be gone, and the library
 * holds it while the release runs.
 * @ep0: the policy.
 */
void clsEp0Gone(struct ClsEp0 *ep0)
{
    ep0->ce_Gone = TRUE;
}

/**
 * clsEp0Once() - Send a request once, count it, and pause after it.
 * @ep0: the policy.
 * @setup: the setup.
 * @data: the data stage, @setup's length bytes.
 * @actual: set to the bytes that came or went.
 * @flags: CLS_EP0F_WHOLE, for a read: an answer shorter than @setup's
 *         length fails.
 *
 * Return: 0 or the USB error; UHIOERR_RUNTPACKET for a short answer that
 * had to be whole.
 */
static LONG clsEp0Once(struct ClsEp0 *ep0, const struct ClsSetup *setup, APTR data, ULONG *actual, ULONG flags)
{
    ULONG moved = 0;
    LONG error = ep0->ce_Ops->ceo_Request(ep0->ce_Device, setup, data, &moved);

    if(!error && (flags & CLS_EP0F_WHOLE) && (moved < setup->cs_Length))
    {
        error = UHIOERR_RUNTPACKET;
    }
    ep0->ce_Counters.cec_Requests++;
    ep0->ce_Counters.cec_Timeouts += clsEp0Listed(error, TimeoutErrors, CLS_COUNT(TimeoutErrors)) ? 1 : 0;
    if(ep0->ce_Policy.cep_RequestPause)
    {
        ep0->ce_Ops->ceo_Delay(ep0->ce_Device, ep0->ce_Policy.cep_RequestPause);
    }
    *actual = error ? 0 : moved;
    return error;
}

/**
 * clsEp0RequestBy() - Send a control request under the policy, with the
 * request's own departures from it.
 * @ep0: the policy.
 * @setup: the setup; its length is the data stage's.
 * @data: the data stage.
 * @actual: set to the bytes that came or went; 0 on a failure.
 * @flags: CLS_EP0F_ONCE: the request is not sent again after a failure;
 *         CLS_EP0F_WHOLE, for a read: an answer shorter than @setup's
 *         length is a failed attempt, UHIOERR_RUNTPACKET, and is sent
 *         again like any other failure unless CLS_EP0F_ONCE is given too.
 *
 * A failure is sent again up to the policy's retries, unless it is a timeout
 * or the device is gone. Every attempt is followed by the request pause.
 *
 * Return: 0 or the last attempt's USB error; UHIOERR_USBOFFLINE, unsent,
 * once the binding let the device go.
 */
LONG clsEp0RequestBy(struct ClsEp0 *ep0, const struct ClsSetup *setup, APTR data, ULONG *actual, ULONG flags)
{
    ULONG retries = (flags & CLS_EP0F_ONCE) ? 0 : ep0->ce_Policy.cep_Retries;

    if(ep0->ce_Gone)
    {
        *actual = 0;
        return UHIOERR_USBOFFLINE;
    }
    LONG error = clsEp0Once(ep0, setup, data, actual, flags);

    for(ULONG retry = 0; error && (retry < retries) && !clsEp0Listed(error, FinalErrors, CLS_COUNT(FinalErrors));
        retry++)
    {
        ep0->ce_Counters.cec_Retries++;
        error = clsEp0Once(ep0, setup, data, actual, flags);
    }
    ep0->ce_Counters.cec_Failures += error ? 1 : 0;
    return error;
}

/**
 * clsEp0Request() - Send a control request under the policy as it stands.
 * @ep0: the policy.
 * @setup: the setup; its length is the data stage's.
 * @data: the data stage.
 * @actual: set to the bytes that came or went; 0 on a failure.
 *
 * Return: 0 or the last attempt's USB error (clsEp0RequestBy()).
 */
LONG clsEp0Request(struct ClsEp0 *ep0, const struct ClsSetup *setup, APTR data, ULONG *actual)
{
    return clsEp0RequestBy(ep0, setup, data, actual, 0);
}

/**
 * clsEp0SetAlternate() - Select an alternate setting under the policy.
 * @ep0: the policy.
 * @interface: the interface number.
 * @alternate: the alternate setting.
 *
 * After a transaction error it is sent again up to five times, 5, 10, 20,
 * 40 and 80 ms apart; then the SET_INTERFACE pause follows, whatever the
 * outcome.
 *
 * Return: 0 or the last attempt's USB error.
 */
LONG clsEp0SetAlternate(struct ClsEp0 *ep0, UBYTE interface, UBYTE alternate)
{
    if(ep0->ce_Gone)
    {
        return UHIOERR_USBOFFLINE;
    }
    const struct ClsEp0Ops *ops = ep0->ce_Ops;
    ULONG backoff = CLS_EP0_FIRST_BACKOFF;
    LONG error = ops->ceo_SetAlternate(ep0->ce_Device, interface, alternate);

    ep0->ce_Counters.cec_Interfaces++;
    for(ULONG retry = 0; error && (retry < CLS_EP0_INTERFACE_RETRIES) &&
        clsEp0Listed(error, ProtocolErrors, CLS_COUNT(ProtocolErrors)); retry++)
    {
        ops->ceo_Delay(ep0->ce_Device, backoff);
        backoff <<= 1;
        ep0->ce_Counters.cec_Interfaces++;
        ep0->ce_Counters.cec_InterfaceRetries++;
        error = ops->ceo_SetAlternate(ep0->ce_Device, interface, alternate);
    }
    if(ep0->ce_Policy.cep_InterfacePause)
    {
        ops->ceo_Delay(ep0->ce_Device, ep0->ce_Policy.cep_InterfacePause);
    }
    ep0->ce_Counters.cec_Failures += error ? 1 : 0;
    return error;
}
