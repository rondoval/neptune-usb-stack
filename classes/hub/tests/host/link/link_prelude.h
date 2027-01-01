#ifndef HUB_TESTS_LINK_PRELUDE_H
#define HUB_TESTS_LINK_PRELUDE_H
/*
 *----------------------------------------------------------------------------
 *              hub suite: what the link folds see after the class's headers
 *----------------------------------------------------------------------------
 * The byte order override of the port runner, and what the folds take from
 * the rest of hubss.class.c. The shared model of neptune.library has pipes
 * only: the attributes of the device go to the runner (link.c).
 */

#include "../ports/ports_prelude.h"

#define psdSetAttrs linkSetAttrs
#define psdGetAttrs linkGetAttrs

static const STRPTR devunknown = (STRPTR) "unknown device";

LONG linkSetAttrs(ULONG type, APTR psdstruct, Tag tag1, ...);
LONG linkGetAttrs(ULONG type, APTR psdstruct, Tag tag1, ...);
void nNotifyPeerTwinEvict(struct NepClassHubSS *nch, UWORD port);

#endif /* HUB_TESTS_LINK_PRELUDE_H */
