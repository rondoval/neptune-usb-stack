#ifndef USBAUDIO2_H
#define USBAUDIO2_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the glue
 *----------------------------------------------------------------------------
 * The class base and its units (design §10.1), and the class-private
 * methods the test rig calls (design §15.1). Only the glue, the GUI and the
 * rig (tests/rig) include this.
 */

#include <exec/libraries.h>
#include <exec/ports.h>
#include <exec/semaphores.h>
#include <dos/dos.h>

#include "binding/uac_binding.h"
#include "binding/uac_units.h"
#include "common/cls_ep0_psd.h"
#include "common/cls_status_psd.h"
#include "common/cls_task.h"
#include "common/cls_timer.h"
#include "diag/uac_diag.h"
#include "ahi/uac_ahi.h"
#include "front/uac_source.h"
#include "ports/uac_amiga.h"

/* The class's private methods, from the range neptune_class.h leaves to
   classes. UCM_UacDump: { unit, buffer, size, flags (UACDUMPF_*) }; returns
   the size the whole dump needs (the text is cut at size), or a negative
   error: -1 for no such unit. UCM_UacForceFixes: { unit, forced on, forced
   off } (UACQ_* bits); stores them in the unit's device settings, as the
   Fixes page's Use will, for the device's next bind; returns TRUE when
   stored. UCM_UacUnitInterface: { unit }; returns the unit's AudioControl
   interface (struct PsdInterface), or NULL: the rig opens the device window
   through its binding, as Neptune USB does, and unplugs and suspends its
   device. 0x1002 and 0x1003 were the window and the unit's device: not
   reused, so a rig never gets another method's answer from an older class */
#define UCM_UacDump            0x1000
#define UCM_UacForceFixes      0x1001
#define UCM_UacUnitInterface   0x1004

/* The glue's own command, never the binding's: reply a kept CTRL_WAIT now,
   its message in uwa_Kept, so a closing window gets it back */
#define UACCMD_WAKE            (UACCMD_CODES + 1)

#define UAC_TASK_PRIORITY      10      /* a floor above Executive's band (design §10.2) */
#define UAC_ABS_EXEC_BASE      (*(struct ExecBase **) 4UL)   /* read once per task: $4 is on the Chip bus */

/* A command on its way to a binding task */
struct UacCommandMessage
{
    struct Message ucm_Message;         /* mn_ReplyPort: the sender's */
    struct UacCommand ucm_Command;      /* replied in place */
};

/* One bound AudioControl interface: the binding and what it runs on */
struct UacUnit
{
    struct MinNode uu_Node;             /* in nh_Units while uu_Listed */
    struct NepAudio2Base *uu_Base;      /* the class base */
    APTR uu_Device;                     /* struct PsdDevice */
    APTR uu_Interface;                  /* the AudioControl interface */
    struct ClsTask uu_Task;             /* the binding task; ct_Task NULL once gone */
    struct MsgPort *uu_Commands;        /* the task's command port, while it runs */
    struct MsgPort *uu_Replies;         /* its EP0 pipe's reply port */
    struct MsgPort *uu_StatusPort;      /* the status listener's transfers come back here */
    struct ClsTimer uu_Poll;            /* once a second while the Status page watches (design §14.6) */
    struct Library *uu_NeptuneBase;     /* the task's opening of neptune.library */
    struct UacSource uu_Source;         /* the source port's context: the descriptors */
    struct ClsEp0Psd uu_Ep0;            /* the EP0 port's context: the pipe */
    struct ClsStatusPsd uu_Status;      /* the status port's context: the listener */
    struct UacAmiga uu_Amiga;           /* the ISO, system and AHI ports' context */
    struct MinList uu_Kept;             /* commands the task keeps to reply later: CTRL_WAIT */
    struct UacValue uu_Values[UAC_STORED_VALUES];   /* the user's stored control values, for the bind */
    UWORD uu_ValueCount;                /* uu_Values read at the task's start */
    UBYTE uu_Pad[2];                    /* padding: keeps uu_Window long-aligned */
    struct Task *uu_Window;             /* the device window's task, while it runs */
    struct Task *uu_WindowCloser;       /* who waits for it to end, and on which signal */
    BYTE uu_WindowSignal;               /* the signal bit uu_WindowCloser waits on */
    UacUnitNumber uu_Number;            /* the unit number */
    BOOL uu_Listed;                     /* in the base's unit list */
    BOOL uu_Sealed;                     /* the dying task takes no more commands (design §10.4) */
    UBYTE uu_Protocol;                  /* the interface's bInterfaceProtocol */
    char uu_TaskName[32];               /* the binding task's: "usbaudio2.usbclass<unit>" */
    struct UacBinding uu_Binding;       /* the task's; the glue reads it under nh_Lock; last, as it is large */
};

struct NepAudio2Base
{
    struct Library nh_Library;          /* lib_OpenCnt counts the window tasks too */
    BPTR nh_SegList;                    /* the class's segments, which the expunge gives back */
    struct ExecBase *nh_SysBase;        /* exec, cached at init: a read of $4 crosses the Chip bus on Emu68 */
    struct Library *nh_UtilityBase;     /* the class's; the sub-driver uses it too */
    struct UacAhiBase *nh_Ahi;          /* usbaudio2.audio */
    struct SignalSemaphore nh_Lock;     /* the unit list and map */
    struct MinList nh_Units;            /* the bound units, struct UacUnit */
    struct UacUnitMap nh_UnitMap;       /* the unit numbers taken */
    struct Task *nh_Window;             /* the class window's task, while it runs */
};

void uacLoadDevice(struct Library *ps, const struct UacUnit *unit, struct UacDeviceSettings *settings);
BOOL uacStoreDevice(struct Library *ps, const struct UacUnit *unit, const struct UacDeviceSettings *settings);
void uacLoadDefaults(struct Library *ps, struct UacDefaults *defaults);
BOOL uacStoreDefaults(struct Library *ps, const struct UacDefaults *defaults);
BOOL uacStoreValues(struct Library *ps, const struct UacUnit *unit, const struct UacValue *values, ULONG count);
void uacSettingsChanged(struct NepAudio2Base *base);

BOOL uacGuiOpenDevice(struct NepAudio2Base *base, struct UacUnit *unit);
BOOL uacGuiOpenClass(struct NepAudio2Base *base);
void uacGuiCloseDevice(struct UacUnit *unit, struct Library *ps);

#endif /* USBAUDIO2_H */
