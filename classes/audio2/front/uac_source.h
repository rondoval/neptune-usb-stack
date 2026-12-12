#ifndef UAC_SOURCE_H
#define UAC_SOURCE_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the descriptor source
 *----------------------------------------------------------------------------
 * The source port's Amiga adapter (design §4.1): the configuration's
 * descriptors as neptune.library keeps them, the header from the device and
 * the bound interface, and strings fetched on the binding task's EP0 pipe.
 */

#include "ports/uac_port.h"

/* The source's state, one per binding: where the descriptors come from */
struct UacSource
{
    struct ExecBase *usr_SysBase;  /* exec, cached: a read of $4 crosses the Chip bus on Emu68 */
    struct Library *usr_Base;      /* neptune.library, opened by the task */
    APTR usr_Device;               /* struct PsdDevice */
    APTR usr_Interface;            /* the bound AudioControl interface */
    APTR usr_Pipe;                 /* the task's EP0 pipe */
    UBYTE *usr_Image;              /* the gathered configuration, while the set holds it */
};

extern const struct UacSourceOps UacSourceOps;

#endif /* UAC_SOURCE_H */
