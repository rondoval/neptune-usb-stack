#ifndef CLS_ISO_H
#define CLS_ISO_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: RT-ISO handlers on neptune.library
 *----------------------------------------------------------------------------
 * One isochronous endpoint of a selected alternate, driven by the HCD
 * through the hooks given (design §9.1): OUT pulled ahead to the prefetch,
 * IN pushed, failed IN intervals reported. Amiga, on the binding task.
 * Generic: no class type appears here.
 */

#include <exec/types.h>

struct Hook;
struct Library;

struct ClsIso
{
    struct Library *cio_Base;       /* neptune.library */
    APTR cio_Handler;               /* struct PsdRTIsoHandler, while allocated */
};

LONG clsIsoAlloc(struct ClsIso *iso, struct Library *ps, APTR device, UBYTE interface, UBYTE alternate,
                 UBYTE endpoint, struct Hook *request, struct Hook *done, struct Hook *release, ULONG prefetch);
LONG clsIsoStart(struct ClsIso *iso);
void clsIsoStop(struct ClsIso *iso);
void clsIsoFree(struct ClsIso *iso);
void clsIsoPeriod(struct Library *ps, APTR device, UBYTE interface, UBYTE alternate, UBYTE endpoint, UBYTE shift);

#endif /* CLS_ISO_H */
