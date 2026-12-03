#ifndef CLS_EP0_PSD_H
#define CLS_EP0_PSD_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: raw EP0 operations on neptune.library
 *----------------------------------------------------------------------------
 * The device port's control operations on the Amiga (design §5.1): a
 * request on the binding task's EP0 pipe, SET_INTERFACE through Neptune,
 * a delay. Generic: no class type appears here.
 */

#include "common/cls_ep0.h"

/* The adapter's state: the library, the device and its EP0 pipe */
struct ClsEp0Psd
{
    struct Library *cpd_Base;     /* neptune.library, opened by the task */
    APTR cpd_Device;              /* struct PsdDevice */
    APTR cpd_Pipe;                /* the task's EP0 pipe */
};

extern const struct ClsEp0Ops ClsEp0PsdOps;

#endif /* CLS_EP0_PSD_H */
