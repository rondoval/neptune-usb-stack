#ifndef UAC_STATUS_H
#define UAC_STATUS_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: status routing
 *----------------------------------------------------------------------------
 * Pure (design §12.4). A device with a status endpoint sends a short message
 * when something changes on its own: a control's value (someone turned the
 * device's volume knob), a control's range, a clock's validity, a jack
 * plugged in. The codec decodes each message into an event: the control it
 * names and whether its value (CUR) or its range (RANGE) changed. This file
 * says which service handles each event, by a const table of control kind
 * and attribute; the binding hands the event to that service and counts it.
 */

#include "codec/uac_codec.h"

/* The services status events go to */
enum UacStatusTarget : UBYTE
{
    UACST_NONE,              /* nobody: ignored (a plain control's RANGE changed) */
    UACST_CONTROL,           /* the control service: read again, cache updated */
    UACST_CLOCK,             /* the clock service: a frequency's RANGE changed, logged */
    UACST_SUPERVISOR,        /* the stream supervisor: validity, active alternate */
    UACST_CONNECTOR,         /* the connector state */
    UACST_TARGETS
};

/* What the status endpoint brought, for the dump. Every message is counted
   in usc_Messages and then once more, as dropped or under the service it was
   handed to, so usc_Messages is usc_Dropped plus all of usc_Routed. A
   transfer of a version whose messages have a fixed size may bring several:
   each counts */
struct UacStatusCounters
{
    ULONG usc_Messages;                  /* every message that came */
    ULONG usc_Dropped;                   /* messages the codec couldn't decode into an event: vendor-specific ones,
                                            ones from an endpoint, memory changes (MEM), and ones naming a control
                                            the model doesn't have */
    ULONG usc_Routed[UACST_TARGETS];     /* the decoded events, one counter per service, indexed by the target
                                            uacStatusRoute() gave: [UACST_CONTROL] counts the events handed to
                                            the control service, and so on. [UACST_NONE] counts the events no
                                            service wants (a RANGE change on any control but a clock's
                                            frequency); the dump calls it "ignored" */
    ULONG usc_Answers;                   /* messages the class answered with the version's request */
    ULONG usc_AnswersFailed;             /* answers the device refused: counted, nothing else follows */
};

enum UacStatusTarget uacStatusRoute(const struct UacEvent *event);

#endif /* UAC_STATUS_H */
