/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ports' Amiga adapters
 *----------------------------------------------------------------------------
 * Amiga, on the binding task, but for Cause(), which the hooks call, and the
 * timer's arm, which the mix context calls. Memory is exec's, cleared: the
 * playback ring must be in Fast RAM, which neptune.library's pool doesn't
 * promise, and one free then serves both. The log is Neptune's error log.
 * AHI copies a mode's tags into its database, so they are built on the
 * stack. SysBase is cached.
 */

#include <exec/interrupts.h>
#include <exec/memory.h>
#include <devices/timer.h>
#include <dos/dos.h>
#include <devices/ahi.h>
#include <devices/usbhardware.h>
#include <libraries/neptune.h>
#include <utility/hooks.h>
#include <utility/tagitem.h>

#define EXEC_BASE_NAME SysBase

#include <proto/exec.h>
#include <proto/ahi.h>
#include <proto/neptune.h>

#include "common/cls_count.h"
#include "common/cls_iso.h"
#include "common/cls_time.h"
#include "ports/uac_amiga.h"

#define UAC_AHI_VERSION 4       /* AHI_AddAudioMode() and AHI_RemoveAudioMode() */

/**
 * uacAmigaAllocFlags() - Allocate cleared memory.
 * @adapter: the UacAmiga.
 * @size: the size.
 * @flags: MEMF_* flags besides MEMF_CLEAR.
 *
 * Return: the memory, or NULL.
 */
static APTR uacAmigaAllocFlags(struct UacAmiga *adapter, ULONG size, ULONG flags)
{
    struct ExecBase *SysBase = adapter->uam_SysBase;

    return AllocVec(size ? size : 1, flags | MEMF_CLEAR);
}

/**
 * uacAmigaAlloc() - The system port's allocator: any memory.
 * @context: the UacAmiga.
 * @size: the size.
 *
 * Return: cleared memory, or NULL.
 */
static APTR uacAmigaAlloc(APTR context, ULONG size)
{
    return uacAmigaAllocFlags(context, size, MEMF_PUBLIC);
}

/**
 * uacAmigaAllocFast() - The system port's allocator for what the HCD sends by
 * DMA: Fast RAM, which PCIe reaches.
 * @context: the UacAmiga.
 * @size: the size.
 *
 * Return: cleared memory, or NULL.
 */
static APTR uacAmigaAllocFast(APTR context, ULONG size)
{
    return uacAmigaAllocFlags(context, size, MEMF_PUBLIC | MEMF_FAST);
}

/**
 * uacAmigaFree() - The system port's free, for both allocators.
 * @context: the UacAmiga.
 * @memory: the memory, or NULL.
 */
static void uacAmigaFree(APTR context, APTR memory)
{
    struct UacAmiga *adapter = context;
    struct ExecBase *SysBase = adapter->uam_SysBase;

    FreeVec(memory);
}

/**
 * uacAmigaLog() - The system port's log: a line in Neptune's error log.
 * @context: the UacAmiga.
 * @level: a UACLOG_* level.
 * @text: the line.
 */
static void uacAmigaLog(APTR context, enum UacLogLevel level, const char *text)
{
    static const UWORD Levels[] = { RETURN_OK, RETURN_WARN, RETURN_ERROR };
    struct UacAmiga *adapter = context;
    struct Library *ps = adapter->uam_Base;

    _Static_assert(CLS_COUNT(Levels) == UACLOG_LEVELS, "a Neptune level for every log level");

    psdAddErrorMsg(Levels[level], (STRPTR) CLASS_NAME, (STRPTR) "%s", (STRPTR) text);
}

/* The mix context's soft interrupt: exec's, and what it runs */
struct UacAmigaInterrupt
{
    struct Interrupt uai_Interrupt;     /* exec's; its is_Data is this struct */
    UacInterruptCode uai_Code;          /* what it runs: the mix pass */
    APTR uai_Data;                      /* passed to uai_Code */
    struct ExecBase *uai_SysBase;       /* cached for Cause(), which the hooks call */
};

/**
 * uacAmigaSoftInt() - The soft interrupt's code: runs what it was made for.
 * @data: the UacAmigaInterrupt, its is_Data (A1).
 */
static void uacAmigaSoftInt(APTR data asm("a1"))
{
    struct UacAmigaInterrupt *interrupt = data;

    interrupt->uai_Code(interrupt->uai_Data);
}

/**
 * uacAmigaMakeInterrupt() - The system port's soft interrupt.
 * @context: the UacAmiga.
 * @code: what it runs.
 * @data: passed to it.
 *
 * Return: the interrupt, or NULL.
 */
static APTR uacAmigaMakeInterrupt(APTR context, UacInterruptCode code, APTR data)
{
    struct UacAmiga *adapter = context;
    struct UacAmigaInterrupt *interrupt = uacAmigaAlloc(adapter, sizeof(*interrupt));

    if(interrupt)
    {
        interrupt->uai_Interrupt.is_Node.ln_Type = NT_INTERRUPT;
        interrupt->uai_Interrupt.is_Node.ln_Name = (char *) CLASS_NAME;
        interrupt->uai_Interrupt.is_Data = interrupt;
        interrupt->uai_Interrupt.is_Code = (void (*)(void)) uacAmigaSoftInt;
        interrupt->uai_Code = code;
        interrupt->uai_Data = data;
        interrupt->uai_SysBase = adapter->uam_SysBase;
    }
    return interrupt;
}

/**
 * uacAmigaFreeInterrupt() - Free a soft interrupt; it must not be pending.
 * @context: the UacAmiga.
 * @interrupt: the interrupt, or NULL.
 */
static void uacAmigaFreeInterrupt(APTR context, APTR interrupt)
{
    uacAmigaFree(context, interrupt);
}

/**
 * uacAmigaCause() - Cause a soft interrupt, from any context.
 * @interrupt: the UacAmigaInterrupt.
 */
static void uacAmigaCause(APTR interrupt)
{
    struct UacAmigaInterrupt *soft = interrupt;
    struct ExecBase *SysBase = soft->uai_SysBase;

    Cause(&soft->uai_Interrupt);
}

/* The timer clock's timer (design §9.9): a request on timer.device whose
   reply port causes the mix context. Only the mix context sends it; the
   binding task aborts it once the mix context no longer does. */
struct UacAmigaTimer
{
    struct MsgPort uat_Port;            /* PA_SOFTINT: the mix context's interrupt */
    struct timerequest uat_Request;     /* UNIT_MICROHZ's TR_ADDREQUEST, replying to uat_Port */
    struct ExecBase *uat_SysBase;       /* cached: the arm runs in the mix context */
    BOOL uat_Sent;                      /* a request is out, not yet collected */
};

/**
 * uacAmigaMakeTimer() - The system port's timer: timer.device's microsecond
 * unit, replying to a soft interrupt port on the mix context.
 * @context: the UacAmiga.
 * @interrupt: the UacAmigaInterrupt its expiry causes.
 *
 * Return: the timer, or NULL.
 */
static APTR uacAmigaMakeTimer(APTR context, APTR interrupt)
{
    struct UacAmiga *adapter = context;
    struct ExecBase *SysBase = adapter->uam_SysBase;
    struct UacAmigaTimer *timer = uacAmigaAlloc(adapter, sizeof(*timer));

    if(!timer)
    {
        return NULL;
    }
    timer->uat_SysBase = SysBase;
    timer->uat_Port.mp_Node.ln_Type = NT_MSGPORT;
    timer->uat_Port.mp_Flags = PA_SOFTINT;
    timer->uat_Port.mp_SigTask = &((struct UacAmigaInterrupt *) interrupt)->uai_Interrupt;
    NewList(&timer->uat_Port.mp_MsgList);
    timer->uat_Request.tr_node.io_Message.mn_Node.ln_Type = NT_REPLYMSG;
    timer->uat_Request.tr_node.io_Message.mn_ReplyPort = &timer->uat_Port;
    timer->uat_Request.tr_node.io_Message.mn_Length = sizeof(timer->uat_Request);
    if(OpenDevice((STRPTR) TIMERNAME, UNIT_MICROHZ, &timer->uat_Request.tr_node, 0))
    {
        uacAmigaFree(adapter, timer);
        return NULL;
    }
    return timer;
}

/**
 * uacAmigaFreeTimer() - Free a stopped timer.
 * @context: the UacAmiga.
 * @handle: the UacAmigaTimer, or NULL.
 */
static void uacAmigaFreeTimer(APTR context, APTR handle)
{
    struct UacAmiga *adapter = context;
    struct ExecBase *SysBase = adapter->uam_SysBase;
    struct UacAmigaTimer *timer = handle;

    if(timer)
    {
        CloseDevice(&timer->uat_Request.tr_node);
        uacAmigaFree(adapter, timer);
    }
}

/**
 * uacAmigaArmTimer() - The mix context's arm: collect the request that
 * expired, and send the next.
 * @handle: the UacAmigaTimer.
 * @micros: when the next expires, from now.
 *
 * Return: TRUE when it sent one; FALSE while one is out.
 */
static BOOL uacAmigaArmTimer(APTR handle, ULONG micros)
{
    struct UacAmigaTimer *timer = handle;
    struct ExecBase *SysBase = timer->uat_SysBase;

    if(timer->uat_Sent && !GetMsg(&timer->uat_Port))
    {
        return FALSE;
    }
    timer->uat_Request.tr_node.io_Command = TR_ADDREQUEST;
    timer->uat_Request.tr_time.tv_secs = micros / CLS_MICROS_PER_SECOND;
    timer->uat_Request.tr_time.tv_micro = micros % CLS_MICROS_PER_SECOND;
    timer->uat_Sent = TRUE;
    SendIO(&timer->uat_Request.tr_node);
    return TRUE;
}

/**
 * uacAmigaStopTimer() - Abort and collect the request that was sent, once:
 * the mix context no longer arms the timer, and its port leaves the reply
 * for WaitIO(), which waits only after CheckIO() says it came.
 * @handle: the UacAmigaTimer.
 */
static void uacAmigaStopTimer(APTR handle)
{
    struct UacAmigaTimer *timer = handle;
    struct ExecBase *SysBase = timer->uat_SysBase;

    if(!timer->uat_Sent)
    {
        return;
    }
    AbortIO(&timer->uat_Request.tr_node);
    while(!CheckIO(&timer->uat_Request.tr_node))
    {
        /* timer.device replies an aborted request at once */
    }
    WaitIO(&timer->uat_Request.tr_node);
    timer->uat_Sent = FALSE;
}

const struct UacSystemOps UacAmigaSystemOps =
{
    uacAmigaAlloc, uacAmigaAllocFast, uacAmigaFree, uacAmigaLog, uacAmigaMakeInterrupt, uacAmigaFreeInterrupt,
    uacAmigaCause, uacAmigaMakeTimer, uacAmigaFreeTimer, uacAmigaArmTimer, uacAmigaStopTimer
};

/**
 * uacAmigaAhiClose() - Close ahi.device and free its port and request.
 * @context: the UacAmiga.
 */
static void uacAmigaAhiClose(APTR context)
{
    struct UacAmiga *adapter = context;
    struct ExecBase *SysBase = adapter->uam_SysBase;

    if(adapter->uam_AhiBase)
    {
        CloseDevice((struct IORequest *) adapter->uam_AhiRequest);
        adapter->uam_AhiBase = NULL;
    }
    DeleteIORequest((struct IORequest *) adapter->uam_AhiRequest);
    adapter->uam_AhiRequest = NULL;
    DeleteMsgPort(adapter->uam_AhiPort);
    adapter->uam_AhiPort = NULL;
}

/**
 * uacAmigaAhiOpen() - Open ahi.device without a unit, for its mode database.
 * @context: the UacAmiga.
 *
 * Return: TRUE, or FALSE when it could not be opened; nothing is left open
 * then.
 */
static BOOL uacAmigaAhiOpen(APTR context)
{
    struct UacAmiga *adapter = context;
    struct ExecBase *SysBase = adapter->uam_SysBase;

    adapter->uam_AhiPort = CreateMsgPort();
    adapter->uam_AhiRequest = adapter->uam_AhiPort ?
        (struct AHIRequest *) CreateIORequest(adapter->uam_AhiPort, sizeof(struct AHIRequest)) : NULL;
    if(adapter->uam_AhiRequest)
    {
        adapter->uam_AhiRequest->ahir_Version = UAC_AHI_VERSION;
        if(!OpenDevice((STRPTR) AHINAME, AHI_NO_UNIT, (struct IORequest *) adapter->uam_AhiRequest, 0))
        {
            adapter->uam_AhiBase = (struct Library *) adapter->uam_AhiRequest->ahir_Std.io_Device;
            return TRUE;
        }
    }
    uacAmigaAhiClose(adapter);
    return FALSE;
}

/**
 * uacAmigaAhiAdd() - Add a mode to AHI's database (design §11.2).
 * @context: the UacAmiga.
 * @mode: the mode.
 *
 * Return: FALSE when AHI refused it.
 */
static BOOL uacAmigaAhiAdd(APTR context, const struct UacModeEntry *mode)
{
    struct UacAmiga *adapter = context;
    struct Library *AHIBase = adapter->uam_AhiBase;
    IPTR stereo = (mode->ume_Flags & UACMF_STEREO) ? TRUE : FALSE;
    IPTR record = (mode->ume_Flags & UACMF_RECORD) ? TRUE : FALSE;
    struct TagItem tags[] =
    {
        { AHIDB_AudioID, mode->ume_AudioID },
        { AHIDB_Name, (IPTR) mode->ume_Name },
        { AHIDB_Driver, (IPTR) UAC_AHI_DRIVER },
        { AHIDB_Volume, TRUE },
        { AHIDB_Panning, stereo },
        { AHIDB_Stereo, stereo },
        { AHIDB_HiFi, (mode->ume_Flags & UACMF_HIFI) ? TRUE : FALSE },
        { AHIDB_MultiChannel, (mode->ume_Flags & UACMF_MULTICHANNEL) ? TRUE : FALSE },
        { AHIDB_Record, record },
        { AHIDB_FullDuplex, (record && (mode->ume_Flags & UACMF_PLAY)) ? TRUE : FALSE },
        { AHIDB_Realtime, TRUE },
        { TAG_END, 0 }
    };

    return AHI_AddAudioMode(tags) ? TRUE : FALSE;
}

/**
 * uacAmigaAhiRemove() - Remove a mode from AHI's database.
 * @context: the UacAmiga.
 * @audioID: the mode.
 */
static void uacAmigaAhiRemove(APTR context, ULONG audioID)
{
    struct UacAmiga *adapter = context;
    struct Library *AHIBase = adapter->uam_AhiBase;

    AHI_RemoveAudioMode(audioID);
}

const struct UacAhiOps UacAmigaAhiOps = { uacAmigaAhiOpen, uacAmigaAhiClose, uacAmigaAhiAdd, uacAmigaAhiRemove };

/* An RT-ISO handler and its hooks: the HCD calls the engine's entries
   directly, and neptune.library the release hook's (design §9.1, §9.9) */
struct UacAmigaIso
{
    struct ClsIso uis_Iso;              /* the endpoint's RT-ISO handler on neptune.library */
    struct Hook uis_Request;            /* the request hook: the engine's entry, h_Data the engine */
    struct Hook uis_Done;               /* the done hook, likewise */
    struct Hook uis_Release;            /* the release hook, which neptune.library calls on unplug */
};

/**
 * uacAmigaIsoAlloc() - The device port's RT-ISO handler: each hook the
 * engine's entry, on the engine.
 * @context: the UacAmiga.
 * @interface: the interface.
 * @alternate: its selected alternate.
 * @endpoint: the endpoint address.
 * @entries: the hooks' entries.
 * @engine: what they run on.
 * @prefetch: OUT's prefetch.
 *
 * Return: the handler, or NULL.
 */
static APTR uacAmigaIsoAlloc(APTR context, UacInterfaceNumber interface, UacAltSetting alternate,
                             UacEndpointAddress endpoint, const struct UacIsoEntries *entries, APTR engine,
                             ULONG prefetch)
{
    struct UacAmiga *adapter = context;
    struct UacAmigaIso *iso = uacAmigaAlloc(adapter, sizeof(*iso));

    if(!iso)
    {
        return NULL;
    }
    iso->uis_Request.h_Entry = (HOOKFUNC) entries->uie_Request;
    iso->uis_Request.h_Data = engine;
    iso->uis_Done.h_Entry = (HOOKFUNC) entries->uie_Done;
    iso->uis_Done.h_Data = engine;
    iso->uis_Release.h_Entry = (HOOKFUNC) entries->uie_Released;
    iso->uis_Release.h_Data = engine;
    if(clsIsoAlloc(&iso->uis_Iso, adapter->uam_Base, adapter->uam_Device, interface, alternate, endpoint,
                   &iso->uis_Request, &iso->uis_Done, &iso->uis_Release, prefetch))
    {
        uacAmigaFree(adapter, iso);
        return NULL;
    }
    return iso;
}

/**
 * uacAmigaIsoStart() - Start a handler.
 * @context: the UacAmiga.
 * @handler: the UacAmigaIso.
 *
 * Return: 0 or the error.
 */
static LONG uacAmigaIsoStart(APTR context, APTR handler)
{
    (void) context;
    return clsIsoStart(&((struct UacAmigaIso *) handler)->uis_Iso);
}

/**
 * uacAmigaIsoStop() - Stop a handler; no hook runs after it returns.
 * @context: the UacAmiga.
 * @handler: the UacAmigaIso.
 */
static void uacAmigaIsoStop(APTR context, APTR handler)
{
    (void) context;
    clsIsoStop(&((struct UacAmigaIso *) handler)->uis_Iso);
}

/**
 * uacAmigaIsoFree() - Free a handler.
 * @context: the UacAmiga.
 * @handler: the UacAmigaIso, or NULL.
 */
static void uacAmigaIsoFree(APTR context, APTR handler)
{
    struct UacAmigaIso *iso = handler;

    if(iso)
    {
        clsIsoFree(&iso->uis_Iso);
        uacAmigaFree(context, iso);
    }
}

/**
 * uacAmigaIsoPeriod() - Give an endpoint its service interval, ahead of its
 * alternate's selection.
 * @context: the UacAmiga.
 * @interface: the interface.
 * @alternate: the endpoint's alternate.
 * @endpoint: the endpoint address.
 * @shift: the interval is the bus interval << this.
 */
static void uacAmigaIsoPeriod(APTR context, UacInterfaceNumber interface, UacAltSetting alternate,
                              UacEndpointAddress endpoint, UBYTE shift)
{
    struct UacAmiga *adapter = context;

    clsIsoPeriod(adapter->uam_Base, adapter->uam_Device, interface, alternate, endpoint, shift);
}

const struct UacIsoOps UacAmigaIsoOps =
{
    uacAmigaIsoAlloc, uacAmigaIsoStart, uacAmigaIsoStop, uacAmigaIsoFree, uacAmigaIsoPeriod
};
