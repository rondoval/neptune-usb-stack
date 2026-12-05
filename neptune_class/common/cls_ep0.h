#ifndef CLS_EP0_H
#define CLS_EP0_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: the paced EP0 policy
 *----------------------------------------------------------------------------
 * Every control request of a binding goes through here (design §5.1): the
 * pause after each request, failed or not; retries of a failure, never of a
 * timeout; SET_INTERFACE's retries after a protocol error, and its pause;
 * nothing at all once the binding has let the device go. A request can ask
 * to be sent once whatever the policy's retries, and to have an answer
 * shorter than it asked for count as a failure.
 * The policy runs on raw operations it is given (the device port, design
 * §17.1), so its pacing is tested on the host. Generic: no class type
 * appears here.
 */

#include <exec/types.h>

/* A control request's setup, in host order */
struct ClsSetup
{
    UWORD cs_Value;              /* wValue: the request's parameter */
    UWORD cs_Index;              /* wIndex: which interface, endpoint or entity */
    UWORD cs_Length;             /* wLength: the data stage's bytes */
    UBYTE cs_RequestType;        /* bmRequestType: direction, type and recipient */
    UBYTE cs_Request;            /* bRequest: the request's code */
};

/* How a single request departs from the policy (clsEp0RequestBy()) */
#define CLS_EP0F_ONCE   0x01     /* never sent again after a failure */
#define CLS_EP0F_WHOLE  0x02     /* on a read: an answer shorter than the setup's length is a failed attempt.
                                    Not for a write, whose caller leaves it out */

/* The raw operations (the device port's). Each returns 0 or a USB error,
   UHIOERR_*. */
struct ClsEp0Ops
{
    /* a control request with its data stage, @setup's length bytes; @actual: the bytes that came or went */
    LONG (*ceo_Request)(APTR device, const struct ClsSetup *setup, APTR data, ULONG *actual);
    /* selects an alternate setting (SET_INTERFACE), the host's endpoints set up for it too */
    LONG (*ceo_SetAlternate)(APTR device, UBYTE interface, UBYTE alternate);
    void (*ceo_Delay)(APTR device, ULONG milliseconds);  /* waits on the calling task: the pauses and back-offs */
};

/* The policy, set once at bind from the quirk set */
struct ClsEp0Policy
{
    UWORD cep_RequestPause;      /* ms after every request */
    UWORD cep_InterfacePause;    /* ms after every SET_INTERFACE */
    UBYTE cep_Retries;           /* of a failed request */
    UBYTE cep_Pad;               /* padding: rounds the size up to a multiple of two bytes */
};

/* What went over EP0, for the dump (design §15.2) */
struct ClsEp0Counters
{
    ULONG cec_Requests;          /* sent, retries included */
    ULONG cec_Failures;          /* failed after their retries */
    ULONG cec_Retries;           /* failed requests sent again */
    ULONG cec_Timeouts;          /* request attempts that timed out, NAK timeouts included */
    ULONG cec_Interfaces;        /* SET_INTERFACE sent, retries included */
    ULONG cec_InterfaceRetries;  /* SET_INTERFACE sent again after a transaction error */
};

struct ClsEp0
{
    const struct ClsEp0Ops *ce_Ops;      /* the raw operations: the device port's */
    APTR ce_Device;              /* their context */
    struct ClsEp0Policy ce_Policy;       /* pauses and retries, copied at init */
    BOOL ce_Gone;                /* the binding let the device go: nothing is sent */
    struct ClsEp0Counters ce_Counters;   /* for the dump; cleared at init */
};

void clsEp0Init(struct ClsEp0 *ep0, const struct ClsEp0Ops *ops, APTR device, const struct ClsEp0Policy *policy);
void clsEp0Gone(struct ClsEp0 *ep0);
LONG clsEp0Request(struct ClsEp0 *ep0, const struct ClsSetup *setup, APTR data, ULONG *actual);
LONG clsEp0RequestBy(struct ClsEp0 *ep0, const struct ClsSetup *setup, APTR data, ULONG *actual, ULONG flags);
LONG clsEp0SetAlternate(struct ClsEp0 *ep0, UBYTE interface, UBYTE alternate);

#endif /* CLS_EP0_H */
