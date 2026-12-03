/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: status routing
 *----------------------------------------------------------------------------
 * Pure; see uac_status.h. The first row that matches an event wins; a row of
 * kind UACC_NONE matches every kind, so it comes last.
 */

#include "control/uac_status.h"
#include "common/cls_count.h"

/* One route: the events of a control kind and attribute, and where they go */
struct UacStatusRoute
{
    enum UacControlKind urt_Kind;         /* UACC_NONE: any */
    enum UacEventAttribute urt_Attribute; /* the event's attribute */
    enum UacStatusTarget urt_Target;      /* where the event goes */
};

static const struct UacStatusRoute Routes[] =
{
    { UACC_CLOCK_FREQUENCY, UACEA_RANGE, UACST_CLOCK },
    { UACC_CLOCK_VALIDITY, UACEA_VALUE, UACST_SUPERVISOR },
    { UACC_ACTIVE_ALTERNATE, UACEA_VALUE, UACST_SUPERVISOR },
    { UACC_CONNECTOR, UACEA_VALUE, UACST_CONNECTOR },
    { UACC_NONE, UACEA_VALUE, UACST_CONTROL },
};

/**
 * uacStatusRoute() - Give a status event its target (design §12.4).
 * @event: the event.
 *
 * Return: the UACST_* target; UACST_NONE when nobody wants it.
 */
enum UacStatusTarget uacStatusRoute(const struct UacEvent *event)
{
    for(ULONG i = 0; i < CLS_COUNT(Routes); i++)
    {
        const struct UacStatusRoute *route = &Routes[i];

        if(((route->urt_Kind == UACC_NONE) || (route->urt_Kind == event->uev_Address.uad_Kind)) &&
           (route->urt_Attribute == event->uev_Attribute))
        {
            return route->urt_Target;
        }
    }
    return UACST_NONE;
}
