#ifndef UAC_GUI_H
#define UAC_GUI_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the settings windows' shared parts
 *----------------------------------------------------------------------------
 * Internal to gui/. A window's state, and the calls its parts make to each
 * other:
 *
 *   usbaudio2.gui.c       the windows: their tasks, the application, the
 *                         event loop, Save, Use, Cancel, Forget; the helpers
 *                         every page shares
 *   uac_gui_cache.c       the window's copy of the control cache: the rows,
 *                         and the CTRL_WAIT the binding task keeps
 *   uac_gui_device.c      the Device page: the summary, Save report
 *   uac_gui_playback.c    the Playback page, and the class window's defaults
 *   uac_gui_controls.c    the Controls page: a gadget per settable row
 *   uac_gui_eq.c          the Equalizer page
 *   uac_gui_status.c      the Status page
 *   uac_gui_fixes.c       the Fixes page
 *
 * Each page keeps its state in a struct of its own in struct UacGui. Every
 * MUI call goes through the window task's own bases, found through
 * tc_UserData (neptune_class/mui_base.h).
 */

#include "common.h"

#include "usbaudio2.h"
#include "common/cls_count.h"
#include "model/uac_kinds.h"

#include <libraries/mui.h>

#define UAC_GUI_LABEL       96          /* a row's label, cut to fit: "<place> <kind> (<owner>)" */
#define UAC_GUI_NAME        96          /* a name the class gives: a unit's, a place, a pin's */
#define UAC_GUI_READING     16          /* a slider's reading: "-127.0 dB", "1023.99 ms" */
#define UAC_GUI_PATH        256         /* a report's path: its drawer and file name */
#define UAC_GUI_NOTE        (UAC_GUI_PATH + 64)  /* the line beside Save report: "Saved to <path>", or why not */
#define UAC_GUI_STATUS_TEXT 4096        /* the Status page's text */
#define UAC_GUI_FIXES       15          /* the fixes the Fixes page offers (design §14.4) */
#define UAC_GUI_CENTRE      "\33c"      /* MUI's text escape at a line's start: the line centred */

/* What the application returns: the buttons, the menu, a page change, a gadget moved */
enum UacGuiIds
{
    UACI_NONE,
    UACI_SAVE,
    UACI_USE,
    UACI_CANCEL,
    UACI_FORGET,
    UACI_ABOUT,
    UACI_PAGE,                          /* the device window's page changed */
    UACI_RESET,                         /* the Status page's counters start again */
    UACI_FLAT,                          /* the Equalizer page's Flat: every band of the one shown to 0 dB */
    UACI_REPORT,                        /* the Device page's Save report... */
    UACI_ROW = 0x1000,                  /* + the row's index: its gadget on the Controls page moved */
    UACI_BAND = 0x10000                 /* + an equalizer's index * UAC_EQ_BANDS + a band's: its slider moved */
};

/* The device window's pages, in their order; the Equalizer page is there only for a device that has one */
enum UacGuiPage : UBYTE
{
    UACP_DEVICE,
    UACP_PLAYBACK,
    UACP_CONTROLS,
    UACP_EQUALIZER,
    UACP_STATUS,
    UACP_FIXES,
    UACP_PAGES
};

/* What a row's gadget is */
enum UacGuiControl : UBYTE
{
    UACGC_NONE,                         /* no gadget: not on the page, or shown as text */
    UACGC_SLIDER,                       /* a level's or a delay's slider, in steps of ugr_Step, its reading beside */
    UACGC_CHECKBOX,                     /* a switch */
    UACGC_CYCLE                         /* a selector's pins */
};

/* One control row of the cache, and its gadget when the Controls page shows it */
struct UacGuiRow
{
    struct UacControlInfo ugr_Info;     /* what the cache held when last listed */
    Object *ugr_Gadget;                 /* slider, check box or cycle; NULL: none */
    Object *ugr_Reading;                /* a slider's reading, or NULL */
    const char **ugr_Pins;              /* a selector's cycle entries, its pins' names and NULL last, allocated; or
                                           NULL */
    LONG ugr_Before;                    /* the value when the window opened: what Cancel writes back */
    LONG ugr_Step;                      /* a slider's: the raw value one position stands for (uacGuiStep()) */
    BOOL ugr_Keep;                      /* the value is the user's, stored at Save and Use: listed so at open, or set
                                           on this page; Forget clears it */
    BOOL ugr_Changed;                   /* set on this page: Cancel writes ugr_Before back */
    char ugr_Label[UAC_GUI_LABEL];      /* the row's place, kind and owner */
    char ugr_Text[UAC_GUI_READING];     /* the text ugr_Reading shows */
    enum UacGuiControl ugr_Control;     /* what ugr_Gadget is */
    UBYTE ugr_Pad[3];                   /* padding: rounds the size up to a multiple of four bytes */
};

/* The window's copy of the control cache (uac_gui_cache.c): every row, and the wait for its changes */
struct UacGuiCache
{
    struct UacGuiRow *ugk_Rows;         /* every row the cache has; NULL: the class window */
    ULONG ugk_Count;                    /* how many */
    ULONG ugk_Seen;                     /* the cache's sequence the window last showed */
    struct MsgPort *ugk_Waits;          /* the kept CTRL_WAIT comes back here; made with the window's bases */
    struct UacCommandMessage ugk_Wait;  /* its CTRL_WAIT, which the binding task keeps */
    BOOL ugk_Waiting;                   /* ugk_Wait is with the task, not yet back */
};

/* The Device page (uac_gui_device.c, design §14.4) */
struct UacGuiDevicePage
{
    char *ugd_Summary;                  /* the page's text, the device summary; allocated */
    Object *ugd_SaveReport;             /* the Save report... button */
    Object *ugd_ReportNote;             /* the line under it: where the last report went, or why it didn't */
    char ugd_Note[UAC_GUI_NOTE];        /* its text */
};

/* A clock selector the Playback page offers: a cycle of Automatic, then a source per pin (design §14.1) */
struct UacGuiClock
{
    Object *ugc_Cycle;                                      /* the cycle */
    const char *ugc_Entries[UAC_INFO_SOURCES + 2];          /* Automatic, a name per pin, NULL */
    char ugc_Names[UAC_INFO_SOURCES][UAC_GUI_NAME];         /* each pin's clock source's name */
    char ugc_Label[UAC_GUI_NAME];                           /* the selector's name */
    UacEntityId ugc_Selector;                               /* the selector's entity ID */
    UacEntityId ugc_Sources[UAC_INFO_SOURCES];              /* each pin's source, from pin 1 */
    UBYTE ugc_Pad[3];                                       /* padding: rounds the size up to a multiple of four
                                                               bytes */
};

/* The Playback page (uac_gui_playback.c, design §14.1); the class window's page has its first two cycles */
struct UacGuiPlaybackPage
{
    Object *ugp_Latency;                /* cycle of LatencyNames; the class window's from the second */
    Object *ugp_TopRate;                /* cycle of RateNames; the class window's from the second */
    Object *ugp_ClockGroup;             /* the clock sources */
    Object *ugp_Note;                   /* when the page's settings apply */
    struct UacGuiClock ugp_Clocks[UAC_CLOCK_SETTINGS];  /* the clock selectors offered */
    ULONG ugp_ClockCount;               /* how many, at most UAC_CLOCK_SETTINGS */
};

/* The Controls page (uac_gui_controls.c, design §14.5); its gadgets are in the rows */
struct UacGuiControlsPage
{
    Object *ugt_Group;                  /* the page's group: a framed group per unit */
    char (*ugt_Units)[UAC_GUI_NAME];    /* the unit groups' titles, allocated: MUI keeps the pointers */
    ULONG ugt_UnitCount;                /* titles there is room for */
};

/* A graphic equalizer on the Equalizer page (design §14.7): a slider per band it has */
struct UacGuiEqualizer
{
    Object *uge_Sliders[UAC_EQ_BANDS];      /* a vertical slider per band present, band UAC_EQ_FIRST_BAND + n at n */
    Object *uge_Readings[UAC_EQ_BANDS];     /* the dB above each slider */
    LONG uge_Values[UAC_EQ_BANDS];          /* each band's raw value, in 1/4 dB, as last read or set */
    LONG uge_Before[UAC_EQ_BANDS];          /* each band's value when the window opened: what Cancel writes back */
    char uge_Texts[UAC_EQ_BANDS][UAC_GUI_READING];  /* the readings' texts */
    char uge_Name[UAC_GUI_NAME];            /* its entry in the page's cycle: "<unit>, <place>" */
    ULONG uge_Row;                          /* the equalizer's row */
    ULONG uge_Present;                      /* the bands present, bit n for band UAC_EQ_FIRST_BAND + n */
};

/* The Equalizer page (uac_gui_eq.c, design §14.7) */
struct UacGuiEqualizerPage
{
    struct UacGuiEqualizer *ugq_List;   /* the equalizers the page offers, allocated; NULL: the device has none */
    ULONG ugq_Count;                    /* how many */
    const char **ugq_Entries;           /* the cycle's entries: each equalizer's name, NULL last; allocated */
    Object *ugq_Cycle;                  /* the cycle choosing the equalizer shown */
    Object *ugq_Pages;                  /* a page of band sliders per equalizer, the cycle's choice shown */
    Object *ugq_Flat;                   /* the Flat button */
};

/* The Status page's snapshots and text (design §14.6) */
struct UacGuiSnapshots
{
    struct UacStatusSnapshot ugn_Now;       /* the latest UACCMD_STATUS reply */
    struct UacStatusSnapshot ugn_Baseline;  /* the counters at Reset: the page shows the difference */
    char ugn_Text[UAC_GUI_STATUS_TEXT];     /* the page's: ugn_Now less the baseline */
};

/* The Status page (uac_gui_status.c, design §14.6) */
struct UacGuiStatusPage
{
    struct UacGuiSnapshots *ugs_Snapshots;  /* allocated; NULL: the class window */
    Object *ugs_List;                   /* the snapshot's text */
    Object *ugs_Reset;                  /* the Reset counters button */
    struct ClsTimer ugs_Tick;           /* the refresh */
    BOOL ugs_Watching;                  /* the page is shown: UACCMD_WATCH is on */
};

/* The Fixes page (uac_gui_fixes.c, design §14.4) */
struct UacGuiFixesPage
{
    Object *ugf_Group;                  /* the fixes' two-column group, which uacGuiFixesAdd() fills */
    Object *ugf_Cycles[UAC_GUI_FIXES];  /* a cycle per FixQuirks entry: built in, on, off */
    Object *ugf_RequestPause;           /* cycle of PauseNames: the pause after a request */
    Object *ugf_InterfacePause;         /* cycle of PauseNames: the pause after an alternate is set */
};

/* A window's state, allocated by its task, whose tc_UserData points here once it runs */
struct UacGui
{
    struct Library *ug_MUIBase;         /* muimaster.library, the window task's own */
    struct Library *ug_IntuitionBase;   /* intuition.library, for set() and get() */
    struct Library *ug_NeptuneBase;     /* neptune.library, the window task's own */
    struct NepAudio2Base *ug_Base;      /* the class base */
    struct UacUnit *ug_Unit;            /* NULL: the class window */
    struct MsgPort *ug_Replies;         /* the window's commands come back here, but the kept CTRL_WAIT */
    struct UacDeviceSettings ug_Settings;   /* as stored: 0, the class default */
    struct UacDefaults ug_Defaults;     /* the class window's, as stored */
    struct UacGuiCache ug_Cache;        /* the control cache's rows, as the window last read them */
    struct UacGuiDevicePage ug_DevicePage;          /* the Device page's */
    struct UacGuiPlaybackPage ug_PlaybackPage;      /* the Playback page's; the class window's page too */
    struct UacGuiControlsPage ug_ControlsPage;      /* the Controls page's */
    struct UacGuiEqualizerPage ug_EqualizerPage;    /* the Equalizer page's */
    struct UacGuiStatusPage ug_StatusPage;          /* the Status page's */
    struct UacGuiFixesPage ug_FixesPage;            /* the Fixes page's */
    Object *ug_App;                     /* the MUI application; NULL until made */
    Object *ug_Window;                  /* the application's window */
    Object *ug_Pages;                   /* the register group; the device window watches its page */
    const char *ug_PageTitles[UACP_PAGES + 1];  /* the register's titles, the pages there are, NULL last */
    enum UacGuiPage ug_PageKinds[UACP_PAGES];   /* which page each register position shows */
    UBYTE ug_PageCount;                 /* the pages there are */
    Object *ug_Save;                    /* stores the settings, and writes them to disk */
    Object *ug_Use;                     /* stores the settings, not to disk */
    Object *ug_Forget;                  /* drops the stored values; a spacer in the class window */
    Object *ug_Cancel;                  /* ends; the device window writes back the values it found */
    Object *ug_About;                   /* the menu's About... item */
};

#define MUI_BASE_USERDATA struct UacGui
#define MUI_BASE_FIELD    ug_MUIBase
#include "mui_base.h"

/* the bases the calls below reach through the window's state */
#define ps            (gui->ug_NeptuneBase)
#define IntuitionBase (gui->ug_IntuitionBase)

/* Exec comes from the class base, as a local SysBase: a read of $4 crosses
   the Chip bus on Emu68. A window task reads $4 once, to find its state */
#undef EXEC_BASE_NAME
#define EXEC_BASE_NAME SysBase

/* usbaudio2.gui.c: the helpers every page shares */
LONG uacGuiSend(struct UacGui *gui, struct UacCommand *command);
void uacGuiName(struct UacGui *gui, ULONG row, enum UacNameKind kind, UacPin pin, char *name);
void uacGuiDb(struct UacGui *gui, LONG reading, const char *unit, char *text);
ULONG uacGuiIndex(const ULONG *table, ULONG count, ULONG value);
Object *uacGuiButton(struct UacGui *gui, const char *text);
Object *uacGuiCycleOf(struct UacGui *gui, const char *const *names, ULONG active);
ULONG uacGuiActive(struct UacGui *gui, Object *cycle);

/* uac_gui_cache.c */
BOOL uacGuiCacheOpen(struct UacGui *gui);
void uacGuiCacheWaitStart(struct UacGui *gui);
void uacGuiCacheWaitEnd(struct UacGui *gui);
ULONG uacGuiCacheSignal(const struct UacGui *gui);
BOOL uacGuiCacheCame(struct UacGui *gui, ULONG *seen);
BOOL uacGuiCacheSet(struct UacGui *gui, ULONG index, ULONG band, LONG value, struct UacSetArguments *reply);
ULONG uacGuiCacheValues(struct UacGui *gui, struct UacValue *values);
void uacGuiCacheForget(struct UacGui *gui);
void uacGuiCacheFree(struct UacGui *gui);

/* uac_gui_device.c */
BOOL uacGuiDeviceOpen(struct UacGui *gui);
Object *uacGuiDevicePage(struct UacGui *gui);
void uacGuiDeviceNotify(struct UacGui *gui);
BOOL uacGuiDeviceReturned(struct UacGui *gui, LONG id);
void uacGuiDeviceFree(struct UacGui *gui);

/* uac_gui_playback.c */
Object *uacGuiPlaybackPage(struct UacGui *gui);
void uacGuiPlaybackAdd(struct UacGui *gui);
void uacGuiPlaybackTaken(struct UacGui *gui);
Object *uacGuiDefaultsPage(struct UacGui *gui);
void uacGuiDefaultsTaken(struct UacGui *gui);

/* uac_gui_controls.c */
Object *uacGuiControlsPage(struct UacGui *gui);
void uacGuiControlsAdd(struct UacGui *gui);
BOOL uacGuiControlsReturned(struct UacGui *gui, LONG id);
void uacGuiControlsRefresh(struct UacGui *gui, ULONG seen);
void uacGuiControlsCancel(struct UacGui *gui);
void uacGuiControlsFree(struct UacGui *gui);

/* uac_gui_eq.c */
ULONG uacGuiEqualizerCount(const struct UacGui *gui);
Object *uacGuiEqualizerPage(struct UacGui *gui);
void uacGuiEqualizerNotify(struct UacGui *gui);
BOOL uacGuiEqualizerReturned(struct UacGui *gui, LONG id);
void uacGuiEqualizerRefresh(struct UacGui *gui, ULONG seen);
void uacGuiEqualizerCancel(struct UacGui *gui);
ULONG uacGuiEqualizerValues(struct UacGui *gui, const struct UacGuiRow *row, struct UacValue *values, ULONG room);
void uacGuiEqualizerFree(struct UacGui *gui);

/* uac_gui_status.c */
BOOL uacGuiStatusOpen(struct UacGui *gui);
Object *uacGuiStatusPage(struct UacGui *gui);
void uacGuiStatusNotify(struct UacGui *gui);
BOOL uacGuiStatusReturned(struct UacGui *gui, LONG id);
void uacGuiStatusRefresh(struct UacGui *gui);
ULONG uacGuiStatusSignal(const struct UacGui *gui);
void uacGuiStatusTicked(struct UacGui *gui);
void uacGuiStatusWatch(struct UacGui *gui, BOOL on);
void uacGuiStatusFree(struct UacGui *gui);

/* uac_gui_fixes.c */
Object *uacGuiFixesPage(struct UacGui *gui);
void uacGuiFixesAdd(struct UacGui *gui);
void uacGuiFixesTaken(struct UacGui *gui);

#endif /* UAC_GUI_H */
