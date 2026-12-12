#ifndef UAC_AMIGA_H
#define UAC_AMIGA_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ports' Amiga adapters
 *----------------------------------------------------------------------------
 * The system port on exec, timer.device and neptune.library's log, the AHI
 * port on ahi.device's mode database, and the isochronous endpoints' port on
 * common/cls_iso (design §17.1). The EP0 port's adapter is
 * common/cls_ep0_psd, the status port's common/cls_status_psd, the source's
 * front/uac_source.
 */

#include <libraries/ahi_sub.h>

#include "ports/uac_port.h"

#define UAC_AHI_DRIVER  "usbaudio2"             /* AHIDB_Driver: usbaudio2.audio */

struct AHIRequest;
struct ExecBase;
struct MsgPort;

/* The adapters' state, one per binding */
struct UacAmiga
{
    struct ExecBase *uam_SysBase;       /* cached: a read of $4 crosses the Chip bus on Emu68 */
    struct Library *uam_Base;           /* neptune.library, opened by the task */
    APTR uam_Device;                    /* struct PsdDevice, for its endpoints */
    struct Library *uam_AhiBase;        /* ahi.device while it is open */
    struct MsgPort *uam_AhiPort;        /* uam_AhiRequest's reply port; NULL while closed */
    struct AHIRequest *uam_AhiRequest;  /* ahi.device without a unit, for its mode database; NULL while closed */
};

extern const struct UacSystemOps UacAmigaSystemOps;
extern const struct UacAhiOps UacAmigaAhiOps;
extern const struct UacIsoOps UacAmigaIsoOps;

#endif /* UAC_AMIGA_H */
