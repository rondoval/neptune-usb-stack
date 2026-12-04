#ifndef UAC_PORT_H
#define UAC_PORT_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ports
 *----------------------------------------------------------------------------
 * The edges of the class (design §17.1), as const tables of operations:
 * the descriptor source; the device's EP0, its status endpoint and its
 * isochronous endpoints; the system; AHI's mode database. An open audio
 * control's mix operations come with the open. Each port's operations get
 * that port's context. On the Amiga the adapters are front/uac_source,
 * common/cls_ep0_psd, common/cls_status_psd and ports/uac_amiga.c; on the
 * host the simulated device and bus, a checking allocator and a recorder of
 * modes (test-strategy §7).
 */

#include <devices/usbhardware.h>
#include <utility/hooks.h>

#include "common/cls_ep0.h"
#include "common/cls_status.h"
#include "model/uac_set.h"

/* A hook entry's register (utility.library's: the hook in A0, the message in
   A1). The host suite calls the same entries as plain functions. */
#if defined(__mc68000__)
#define UAC_REG(reg) asm(#reg)
#else
#define UAC_REG(reg)
#endif

/* The descriptor source (design §4.1) */
struct UacSourceOps
{
    /* the set's header and image; strings and replies are left empty. FALSE: it can't be had */
    BOOL (*uso_Gather)(APTR context, struct UacDescSet *set);
    /* frees what uso_Gather took */
    void (*uso_Release)(APTR context, struct UacDescSet *set);
    /* a string, as Latin-1 text cut to @size - 1; its length, or -1 if it can't be had */
    LONG (*uso_String)(APTR context, UacStringIndex index, char *buffer, ULONG size);
};

/* How much a log line matters */
enum UacLogLevel : UBYTE
{
    UACLOG_INFO,
    UACLOG_WARNING,
    UACLOG_ERROR,
    UACLOG_LEVELS
};

/* What a soft interrupt runs: the mix context (design §9.7) */
typedef void (*UacInterruptCode)(APTR data);

/* The system: memory, the log, the mix context's soft interrupt, and the
   timer clock's timer (design §9.9), whose expiry causes that interrupt */
struct UacSystemOps
{
    APTR (*usy_Alloc)(APTR context, ULONG size);    /* cleared; NULL: none */
    APTR (*usy_AllocFast)(APTR context, ULONG size);  /* cleared, in Fast RAM, for what the HCD sends by DMA */
    void (*usy_Free)(APTR context, APTR memory);    /* NULL is passed over; both allocators' memory */
    /* a line at a UACLOG_* level; on the binding task */
    void (*usy_Log)(APTR context, enum UacLogLevel level, const char *text);
    APTR (*usy_MakeInterrupt)(APTR context, UacInterruptCode code, APTR data);   /* NULL: none */
    void (*usy_FreeInterrupt)(APTR context, APTR interrupt);  /* it must not be pending; NULL is passed over */
    void (*usy_Cause)(APTR interrupt);                /* from any context, the hooks included */
    APTR (*usy_MakeTimer)(APTR context, APTR interrupt);    /* NULL: none */
    void (*usy_FreeTimer)(APTR context, APTR timer);  /* stopped; NULL is passed over */
    /* the mix context: collect an expiry and send the next request, @micros
       from now. FALSE: a request is out and hasn't expired, no pass is due */
    BOOL (*usy_ArmTimer)(APTR timer, ULONG micros);
    /* the binding task, once the mix context no longer arms: a request that
       was sent is aborted and collected, once */
    void (*usy_StopTimer)(APTR timer);
};

/* What a mode's AHI database entry says (design §11.2): the AHIDB_* tags the
   AHI port sets from each */
#define UACMF_STEREO        0x01    /* AHIDB_Stereo and AHIDB_Panning: two channels */
#define UACMF_HIFI          0x02    /* AHIDB_HiFi: AHI mixes in 32 bits */
#define UACMF_MULTICHANNEL  0x04    /* AHIDB_MultiChannel: 7.1 */
#define UACMF_RECORD        0x08    /* AHIDB_Record; with UACMF_PLAY also AHIDB_FullDuplex */
#define UACMF_PLAY          0x10    /* the mode plays */

struct UacModeEntry
{
    const char *ume_Name;           /* AHIDB_Name; AHI copies it */
    ULONG ume_AudioID;              /* AHIDB_AudioID: the mode's key (design §11.2) */
    UBYTE ume_Flags;                /* UACMF_* */
    UBYTE ume_Pad[3];               /* padding: rounds the size up to a multiple of four bytes */
};

/* AHI's mode database */
struct UacAhiOps
{
    BOOL (*uah_Open)(APTR context);                                  /* FALSE: it could not be opened */
    void (*uah_Close)(APTR context);                                 /* closes what uah_Open opened */
    BOOL (*uah_AddMode)(APTR context, const struct UacModeEntry *mode);  /* FALSE: AHI refused it */
    void (*uah_RemoveMode)(APTR context, ULONG audioID);             /* takes the mode with that AudioID out */
};

/* An RT-ISO hook's entry, which the HCD calls with its buffer request
   (design §9.1); the hook's h_Data is the engine it runs on */
typedef void (*UacIsoEntry)(struct Hook *hook UAC_REG(a0), struct IOUsbHWBufferReq *request UAC_REG(a1));

/* The release hook's entry: the device is gone; h_Data is the engine */
typedef void (*UacReleaseEntry)(struct Hook *hook UAC_REG(a0));

/* What an RT-ISO handler's hooks run: request, done and release */
struct UacIsoEntries
{
    UacIsoEntry uie_Request;        /* OUT: the next interval's span; IN: where the bytes that came go */
    UacIsoEntry uie_Done;           /* the span was sent or filled; UHCD_UBF_XFER_ERROR: it failed */
    UacReleaseEntry uie_Released;   /* the device is gone: neptune.library calls it before the release */
};

/* The device's isochronous endpoints, as RT-ISO handlers (the device port's
   share for them); all on the binding task */
struct UacIsoOps
{
    /* a handler on an endpoint of the selected alternate, its hooks the
       @entries on @engine; @prefetch for OUT. NULL: none */
    APTR (*uio_Alloc)(APTR context, UacInterfaceNumber interface, UacAltSetting alternate, UacEndpointAddress endpoint,
                      const struct UacIsoEntries *entries, APTR engine, ULONG prefetch);
    LONG (*uio_Start)(APTR context, APTR handler);     /* 0 or an error */
    void (*uio_Stop)(APTR context, APTR handler);      /* returns once the endpoint drained: no hook runs after */
    void (*uio_Free)(APTR context, APTR handler);      /* NULL is passed over */
    /* an endpoint's service interval is its bus interval << @shift, whatever its bInterval says: told before
       its alternate is selected. A controller driver that can't follow serves it at its bInterval */
    void (*uio_Period)(APTR context, UacInterfaceNumber interface, UacAltSetting alternate,
                       UacEndpointAddress endpoint, UBYTE shift);
};

/* umx_Mix may write the longest pass's bytes rounded up to this, whatever
   the pass: AHI's mixer clears that much when the driver does no timing */
#define UAC_MIX_ROUNDING 8

/**
 * uacMixBytes() - Give the bytes a mix buffer needs.
 * @passFrames: the longest pass.
 * @frameBytes: the mixer's bytes per frame.
 *
 * Return: the longest pass's bytes, rounded up to UAC_MIX_ROUNDING.
 */
static inline ULONG uacMixBytes(ULONG passFrames, ULONG frameBytes)
{
    return (passFrames * frameBytes + UAC_MIX_ROUNDING - 1) & ~(ULONG) (UAC_MIX_ROUNDING - 1);
}

/* An open audio control's hooks, called in the mix context (design §9.7) */
struct UacMixOps
{
    void (*umx_Player)(APTR audio);                   /* ahiac_PlayerFunc */
    BOOL (*umx_PreTimer)(APTR audio);                 /* TRUE: skip this pass's mixing (AHI's overload guard) */
    void (*umx_Mix)(APTR audio, APTR buffer, ULONG frames);   /* ahiac_BuffSamples = frames; ahiac_MixerFunc */
    void (*umx_PostTimer)(APTR audio);                /* ahiac_PostTimerFunc, at a pass's end */
    /* ahiac_SamplerFunc: a record block, 16-bit stereo */
    void (*umx_Sampler)(APTR audio, WORD *buffer, ULONG frames);
};

/* The ports a binding runs on, each with the context its operations get */
struct UacPorts
{
    const struct UacSourceOps *upo_Source;     /* the descriptor set and its strings */
    const struct ClsEp0Ops *upo_Ep0;           /* the device's EP0, the raw operations the paced policy runs on */
    const struct ClsStatusOps *upo_Status;     /* the device's status endpoint */
    const struct UacIsoOps *upo_Iso;           /* its isochronous endpoints */
    const struct UacSystemOps *upo_System;     /* memory, the log, the mix context and the timer */
    const struct UacAhiOps *upo_Ahi;           /* AHI's mode database */
    APTR upo_SourceContext;                    /* for upo_Source's operations */
    APTR upo_Ep0Context;                       /* for upo_Ep0's */
    APTR upo_StatusContext;                    /* for upo_Status's */
    APTR upo_IsoContext;                       /* for upo_Iso's */
    APTR upo_SystemContext;                    /* for upo_System's */
    APTR upo_AhiContext;                       /* for upo_Ahi's */
};

#endif /* UAC_PORT_H */
