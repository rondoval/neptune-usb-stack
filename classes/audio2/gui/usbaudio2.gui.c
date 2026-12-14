/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the settings windows
 *----------------------------------------------------------------------------
 * Opened from Neptune USB (design §14): the class window (UCM_OpenCfgWindow)
 * holds the defaults, the device window (UCM_OpenBindingCfgWindow) one
 * device's settings and controls. Each is a task of its own, with its MUI
 * base reached through tc_UserData (neptune_class/mui_base.h).
 *
 * The device window is a client of its binding task: it reads the device
 * through the task's commands and holds no pointer into the model, so a
 * release ends it first and waits for it. This file is the window around
 * the pages (uac_gui.h lists them): its task, its application and event
 * loop, and the buttons. Save and Use store the settings and the values
 * that are the user's (a stored value, or one set on a page, unless Forget
 * dropped it); Cancel writes back the values the window found, for the rows
 * set on a page.
 */

#include "gui/uac_gui.h"
#include "control/uac_db.h"

#define UAC_DB_TENTHS       10          /* the reading's dB are given to a tenth */
#define UAC_INTUITION_VERSION 39        /* the Intuition the window opens: Kickstart 3.0's */
#define UAC_GUI_REGISTER_TAGS (UACP_PAGES + 3)  /* the register group's tags: titles, cycle chain, the pages, end */

/* The device window's page titles, by UACP_* */
static const char *const PageTitles[UACP_PAGES] =
{
    [UACP_DEVICE] = "Device",
    [UACP_PLAYBACK] = "Playback",
    [UACP_CONTROLS] = "Controls",
    [UACP_EQUALIZER] = "Equalizer",
    [UACP_STATUS] = "Status",
    [UACP_FIXES] = "Fixes",
};

static const char *const ClassPages[] = { "Playback", NULL };

/**
 * uacGuiIndex() - Find a value in a table: the cycle entry it is shown as.
 * @table: the values.
 * @count: how many.
 * @value: the value.
 *
 * Return: its index, or 0 when it isn't there.
 */
ULONG uacGuiIndex(const ULONG *table, ULONG count, ULONG value)
{
    for(ULONG i = 0; i < count; i++)
    {
        if(table[i] == value)
        {
            return i;
        }
    }
    return 0;
}

/**
 * uacGuiSend() - Send the binding task a command and wait for its reply.
 * The task runs for as long as the window does: a release ends the window
 * first, and lends it the device's lock meanwhile. The window lends it on: the
 * task may need it to finish what it is at.
 * @gui: the device window.
 * @command: the command; replied in place.
 *
 * Return: its result.
 */
LONG uacGuiSend(struct UacGui *gui, struct UacCommand *command)
{
    struct ExecBase *SysBase = gui->ug_Base->nh_SysBase;
    struct UacCommandMessage message;

    memset(&message, 0, sizeof(message));
    message.ucm_Message.mn_ReplyPort = gui->ug_Replies;
    message.ucm_Message.mn_Length = sizeof(message);
    message.ucm_Command = *command;
    PutMsg(gui->ug_Unit->uu_Commands, &message.ucm_Message);
    while(!GetMsg(gui->ug_Replies))
    {
        psdBorrowLocksWait(gui->ug_Unit->uu_Task.ct_Task, 1UL << gui->ug_Replies->mp_SigBit);
    }
    *command = message.ucm_Command;
    return command->ucd_Result;
}

/**
 * uacGuiName() - Ask the class for a name (design §14.7): a row's unit, its
 * place in the unit, or one of a selector row's pins.
 * @gui: the device window.
 * @row: the row.
 * @kind: what to name.
 * @pin: UACNK_PIN: the pin, from 1.
 * @name: where it goes, UAC_GUI_NAME bytes; empty when the task refused.
 */
void uacGuiName(struct UacGui *gui, ULONG row, enum UacNameKind kind, UacPin pin, char *name)
{
    struct UacNameArguments arguments = { .una_Buffer = name, .una_Size = UAC_GUI_NAME, .una_Row = row,
                                          .una_Pin = pin, .una_Kind = kind };
    struct UacCommand command = { UACCMD_CTRL_NAME, 0, { .ucd_Name = arguments } };

    /* a command the task refuses leaves the name as it is: empty */
    name[0] = '\0';
    uacGuiSend(gui, &command);
}

/**
 * uacGuiDb() - Write a level's reading as text: its dB as the class gave
 * them, to a tenth.
 * @gui: the window.
 * @reading: the level in 1/256 dB; UAC_DB_SILENT for silence.
 * @unit: written after the number: " dB" beside a slider, nothing above a
 *        band.
 * @text: where it goes, UAC_GUI_READING bytes: "-6.0 dB", "-inf dB".
 */
void uacGuiDb(struct UacGui *gui, LONG reading, const char *unit, char *text)
{
    ULONG magnitude = (ULONG) ((reading < 0) ? -reading : reading);
    ULONG tenths = (magnitude * UAC_DB_TENTHS + UAC_DB_ONE / 2) / UAC_DB_ONE;
    /* a level that rounds to 0.0 has no sign */
    IPTR parts[] = { (IPTR) (((reading < 0) && tenths) ? "-" : ""), tenths / UAC_DB_TENTHS, tenths % UAC_DB_TENTHS,
                     (IPTR) unit };

    if(reading == UAC_DB_SILENT)
    {
        psdSafeRawDoFmt((STRPTR) text, UAC_GUI_READING, (STRPTR) "-inf%s", parts[3]);
        return;
    }
    psdSafeRawDoFmt((STRPTR) text, UAC_GUI_READING, (STRPTR) "%s%ld.%ld%s", parts[0], parts[1], parts[2], parts[3]);
}

/**
 * uacGuiCycleOf() - Make a cycle of choices, from an entry on.
 * @gui: the window.
 * @names: the choices.
 * @active: the one shown.
 *
 * Return: the cycle.
 */
Object *uacGuiCycleOf(struct UacGui *gui, const char *const *names, ULONG active)
{
    return CycleObject, MUIA_CycleChain, 1, MUIA_Cycle_Entries, (IPTR) names, MUIA_Cycle_Active, active, End;
}

/**
 * uacGuiButton() - Make a button.
 * @gui: the window.
 * @text: its text, centred.
 *
 * Return: the button.
 */
Object *uacGuiButton(struct UacGui *gui, const char *text)
{
    return TextObject, ButtonFrame,
        MUIA_Background, MUII_ButtonBack,
        MUIA_CycleChain, 1,
        MUIA_InputMode, MUIV_InputMode_RelVerify,
        MUIA_Text_Contents, (IPTR) text,
        End;
}

/**
 * uacGuiActive() - Read a cycle's entry.
 * @gui: the window.
 * @cycle: the cycle.
 *
 * Return: the entry.
 */
ULONG uacGuiActive(struct UacGui *gui, Object *cycle)
{
    IPTR active = 0;

    get(cycle, MUIA_Cycle_Active, &active);
    return (ULONG) active;
}

/**
 * uacGuiMakePage() - Make one of the device window's pages.
 * @gui: the device window, its rows listed.
 * @page: which.
 *
 * Return: the page; NULL for the Equalizer page of a device without a
 * graphic equalizer, or when MUI or the memory failed.
 */
static Object *uacGuiMakePage(struct UacGui *gui, enum UacGuiPage page)
{
    switch(page)
    {
        case UACP_DEVICE:
            return uacGuiDevicePage(gui);

        case UACP_PLAYBACK:
            return uacGuiPlaybackPage(gui);

        case UACP_CONTROLS:
            return uacGuiControlsPage(gui);

        case UACP_EQUALIZER:
            return uacGuiEqualizerCount(gui) ? uacGuiEqualizerPage(gui) : NULL;

        case UACP_STATUS:
            return uacGuiStatusPage(gui);

        case UACP_FIXES:
            return uacGuiFixesPage(gui);

        default:
            return NULL;
    }
}

/**
 * uacGuiDevicePages() - Make the device window's pages (design §14.4), in
 * their order, and the register group that shows them: the Device page (the
 * summary and Save report), Playback, Controls, the Equalizer page for a
 * device with a graphic equalizer (design §14.7), Status and Fixes.
 * @gui: the device window, its rows listed: the register's titles, the page
 *       each position shows, and their count are set.
 *
 * The group is made from a tag list, a child per page there is, so one call
 * makes it whether the Equalizer page is there or not. A page MUI couldn't
 * make fails the group, as a NULL child does; only the Equalizer page is
 * left out instead.
 *
 * Return: the register group, or NULL.
 */
static Object *uacGuiDevicePages(struct UacGui *gui)
{
    struct TagItem tags[UAC_GUI_REGISTER_TAGS];
    ULONG count = 0;

    tags[count++] = (struct TagItem) { .ti_Tag = MUIA_Register_Titles, .ti_Data = (IPTR) gui->ug_PageTitles };
    tags[count++] = (struct TagItem) { .ti_Tag = MUIA_CycleChain, .ti_Data = 1 };
    gui->ug_PageCount = 0;
    for(ULONG page = 0; page < UACP_PAGES; page++)
    {
        Object *made = uacGuiMakePage(gui, (enum UacGuiPage) page);

        if(made || (page != UACP_EQUALIZER))
        {
            gui->ug_PageKinds[gui->ug_PageCount] = (enum UacGuiPage) page;
            gui->ug_PageTitles[gui->ug_PageCount++] = PageTitles[page];
            tags[count++] = (struct TagItem) { .ti_Tag = MUIA_Group_Child, .ti_Data = (IPTR) made };
        }
    }
    gui->ug_PageTitles[gui->ug_PageCount] = NULL;
    tags[count] = (struct TagItem) { .ti_Tag = TAG_END, .ti_Data = 0 };
    return gui->ug_Pages = MUI_NewObjectA((CONST_STRPTR) MUIC_Register, tags);
}

/**
 * uacGuiClassPages() - Make the class window's page: the defaults.
 * @gui: the class window, its defaults read.
 *
 * Return: the register group.
 */
static Object *uacGuiClassPages(struct UacGui *gui)
{
    return RegisterGroup(ClassPages), Child, (IPTR) uacGuiDefaultsPage(gui), End;
}

/**
 * uacGuiApplication() - Make a window's application: its pages, the
 * buttons, the menu.
 * @gui: the window.
 * @title: the window's title.
 * @pages: its register group.
 *
 * Return: the application, or NULL.
 */
static Object *uacGuiApplication(struct UacGui *gui, const char *title, Object *pages)
{
    gui->ug_Save = uacGuiButton(gui, UAC_GUI_CENTRE "Save");
    gui->ug_Use = uacGuiButton(gui, UAC_GUI_CENTRE "Use");
    gui->ug_Forget = gui->ug_Unit ? uacGuiButton(gui, UAC_GUI_CENTRE "Forget values") : HSpace(0);
    gui->ug_Cancel = uacGuiButton(gui, UAC_GUI_CENTRE "Cancel");
    return ApplicationObject,
        MUIA_Application_Title, (IPTR) CLASS_NAME,
        MUIA_Application_Version, (IPTR) VERSION_STRING,
        MUIA_Application_Copyright, (IPTR) "(C) 2026 The Neptune contributors",
        MUIA_Application_Description, (IPTR) "Settings for USB audio devices",
        MUIA_Application_Base, (IPTR) "USBAUDIO2",
        MUIA_Application_Menustrip, (IPTR) MenustripObject,
            Child, (IPTR) MenuObjectT((IPTR) "Project"),
                Child, (IPTR) (gui->ug_About = MenuitemObject, MUIA_Menuitem_Title, (IPTR) "About...",
                    MUIA_Menuitem_Shortcut, (IPTR) "?", End),
                End,
            End,
        SubWindow, (IPTR) (gui->ug_Window = WindowObject,
            MUIA_Window_ID, gui->ug_Unit ? MAKE_ID('U', 'A', 'C', '2') : MAKE_ID('U', 'A', 'C', 'D'),
            MUIA_Window_Title, (IPTR) title,
            WindowContents, (IPTR) VGroup,
                Child, (IPTR) pages,
                Child, (IPTR) HGroup, MUIA_Group_SameWidth, TRUE,
                    Child, (IPTR) gui->ug_Save, Child, (IPTR) gui->ug_Use, Child, (IPTR) gui->ug_Forget,
                    Child, (IPTR) gui->ug_Cancel,
                    End,
                End,
            End),
        End;
}

/**
 * uacGuiStore() - Save or Use (design §14.3): store what the window shows in
 * Neptune's prefs, write them to disk for Save, and have the settings read
 * again. What could not be stored is said in a requester, and the window
 * stays open for another try.
 * @gui: the window.
 * @toDisk: Save.
 *
 * Return: TRUE when everything was stored: the window is done.
 */
static BOOL uacGuiStore(struct UacGui *gui, BOOL toDisk)
{
    struct UacValue values[UAC_STORED_VALUES];
    BOOL stored;

    if(gui->ug_Unit)
    {
        uacGuiPlaybackTaken(gui);
        uacGuiFixesTaken(gui);
        stored = uacStoreDevice(ps, gui->ug_Unit, &gui->ug_Settings) &&
                 uacStoreValues(ps, gui->ug_Unit, values, uacGuiCacheValues(gui, values));
    }
    else
    {
        uacGuiDefaultsTaken(gui);
        stored = uacStoreDefaults(ps, &gui->ug_Defaults);
    }
    BOOL written = stored && (!toDisk || psdSaveCfgToDisk(NULL));

    uacSettingsChanged(gui->ug_Base);
    if(!written)
    {
        MUI_Request(gui->ug_App, gui->ug_Window, 0, NULL, (STRPTR) "*OK",
                    (STRPTR) (stored ? "The settings could not be written to disk."
                                     : "The settings could not be stored."));
    }
    return written;
}

/**
 * uacGuiCancel() - Cancel: write back the values the window found (design
 * §14.5), for the rows set on the Controls page since, and the bands set on
 * the Equalizer page. A value the device changed by itself (a knob) stays.
 * @gui: the window.
 */
static void uacGuiCancel(struct UacGui *gui)
{
    if(gui->ug_Unit)
    {
        uacGuiEqualizerCancel(gui);
        uacGuiControlsCancel(gui);
    }
}

/**
 * uacGuiRefresh() - The kept CTRL_WAIT came back: the rows are read again
 * (uacGuiCacheCame()), each page shows what changed since, and the wait
 * goes out again.
 * @gui: the device window.
 */
static void uacGuiRefresh(struct UacGui *gui)
{
    ULONG seen = 0;

    if(!uacGuiCacheCame(gui, &seen))
    {
        return;
    }
    uacGuiControlsRefresh(gui, seen);
    uacGuiEqualizerRefresh(gui, seen);
    uacGuiStatusRefresh(gui);
    uacGuiCacheWaitStart(gui);
}

/**
 * uacGuiPageReturned() - Act on a page's own ID: Save report, the Status
 * page's, the Equalizer page's, or a Controls row's gadget moved.
 * @gui: the window.
 * @id: the ID.
 *
 * Return: TRUE if it was one of them.
 */
static BOOL uacGuiPageReturned(struct UacGui *gui, LONG id)
{
    return uacGuiDeviceReturned(gui, id) || uacGuiStatusReturned(gui, id) || uacGuiEqualizerReturned(gui, id) ||
           uacGuiControlsReturned(gui, id);
}

/**
 * uacGuiReturned() - Act on what the application returned.
 * @gui: the window.
 * @id: the ID.
 *
 * Return: TRUE when the window is done.
 */
static BOOL uacGuiReturned(struct UacGui *gui, LONG id)
{
    if(uacGuiPageReturned(gui, id))
    {
        return FALSE;
    }
    switch(id)
    {
        case UACI_SAVE:
        case UACI_USE:
            return uacGuiStore(gui, id == UACI_SAVE);

        case MUIV_Application_ReturnID_Quit:
            uacGuiCancel(gui);
            return TRUE;

        case UACI_FORGET:
            uacGuiCacheForget(gui);
            return FALSE;

        case UACI_ABOUT:
            NEP_CLASS_ABOUT(gui->ug_App, gui->ug_Window);
            return FALSE;

        default:
            return FALSE;
    }
}

/**
 * uacGuiNotify() - Have the buttons, the menu, the close gadget and the
 * pages return their IDs.
 * @gui: the window.
 */
static void uacGuiNotify(struct UacGui *gui)
{
    DoMethod(gui->ug_Window, MUIM_Notify, MUIA_Window_CloseRequest, TRUE, gui->ug_App, 2,
             MUIM_Application_ReturnID, MUIV_Application_ReturnID_Quit);
    DoMethod(gui->ug_Save, MUIM_Notify, MUIA_Pressed, FALSE, gui->ug_App, 2, MUIM_Application_ReturnID, UACI_SAVE);
    DoMethod(gui->ug_Use, MUIM_Notify, MUIA_Pressed, FALSE, gui->ug_App, 2, MUIM_Application_ReturnID, UACI_USE);
    DoMethod(gui->ug_Cancel, MUIM_Notify, MUIA_Pressed, FALSE, gui->ug_App, 2,
             MUIM_Application_ReturnID, MUIV_Application_ReturnID_Quit);
    DoMethod(gui->ug_About, MUIM_Notify, MUIA_Menuitem_Trigger, MUIV_EveryTime, gui->ug_App, 2,
             MUIM_Application_ReturnID, UACI_ABOUT);
    if(gui->ug_Unit)
    {
        DoMethod(gui->ug_Forget, MUIM_Notify, MUIA_Pressed, FALSE, gui->ug_App, 2,
                 MUIM_Application_ReturnID, UACI_FORGET);
        DoMethod(gui->ug_Pages, MUIM_Notify, MUIA_Group_ActivePage, MUIV_EveryTime, gui->ug_App, 2,
                 MUIM_Application_ReturnID, UACI_PAGE);
        uacGuiDeviceNotify(gui);
        uacGuiStatusNotify(gui);
        uacGuiEqualizerNotify(gui);
    }
}

/**
 * uacGuiSignals() - Serve the window's own signals besides MUI's: the kept
 * CTRL_WAIT came back, the Status page's tick, CTRL-C from a release.
 * @gui: the window.
 * @signals: what Wait() gave.
 *
 * Return: TRUE when the window is to go (CTRL-C).
 */
static BOOL uacGuiSignals(struct UacGui *gui, ULONG signals)
{
    if(signals & SIGBREAKF_CTRL_C)
    {
        return TRUE;
    }
    if(signals & uacGuiCacheSignal(gui))
    {
        uacGuiRefresh(gui);
    }
    if(signals & uacGuiStatusSignal(gui))
    {
        uacGuiStatusTicked(gui);
    }
    return FALSE;
}

/**
 * uacGuiLoop() - Run the window until it is done or its device goes.
 * @gui: the window, open.
 */
static void uacGuiLoop(struct UacGui *gui)
{
    struct ExecBase *SysBase = gui->ug_Base->nh_SysBase;
    ULONG own = uacGuiCacheSignal(gui) | uacGuiStatusSignal(gui) | SIGBREAKF_CTRL_C;
    ULONG signals = 0;
    BOOL done = FALSE;

    while(!done)
    {
        done = uacGuiReturned(gui, (LONG) DoMethod(gui->ug_App, MUIM_Application_NewInput, (IPTR) &signals));
        if(!done && signals)
        {
            done = uacGuiSignals(gui, Wait(signals | own));
        }
    }
}

/**
 * uacGuiOpenBases() - Open what a window needs: MUI, Intuition,
 * neptune.library, and its ports.
 * @gui: the window.
 *
 * Return: FALSE when anything is missing.
 */
static BOOL uacGuiOpenBases(struct UacGui *gui)
{
    struct ExecBase *SysBase = gui->ug_Base->nh_SysBase;

    gui->ug_MUIBase = OpenLibrary(MUIMASTER_NAME, MUIMASTER_VMIN);
    gui->ug_IntuitionBase = gui->ug_MUIBase ? OpenLibrary("intuition.library", UAC_INTUITION_VERSION) : NULL;
    gui->ug_NeptuneBase = gui->ug_IntuitionBase ? OpenLibrary(NEPTUNENAME, NEPTUNE_LIB_MIN_VERSION) : NULL;
    gui->ug_Replies = gui->ug_NeptuneBase ? CreateMsgPort() : NULL;
    gui->ug_Cache.ugk_Waits = gui->ug_Replies ? CreateMsgPort() : NULL;
    return gui->ug_Cache.ugk_Waits != NULL;
}

/**
 * uacGuiCloseBases() - Give back what uacGuiOpenBases() opened, and what the
 * window and its pages allocated.
 * @gui: the window.
 */
static void uacGuiCloseBases(struct UacGui *gui)
{
    struct ExecBase *SysBase = gui->ug_Base->nh_SysBase;

    if(gui->ug_App)
    {
        MUI_DisposeObject(gui->ug_App);
    }
    if(gui->ug_NeptuneBase)
    {
        uacGuiControlsFree(gui);
        uacGuiEqualizerFree(gui);
        uacGuiDeviceFree(gui);
        uacGuiStatusFree(gui);
        uacGuiCacheFree(gui);
    }
    DeleteMsgPort(gui->ug_Cache.ugk_Waits);
    DeleteMsgPort(gui->ug_Replies);
    CloseLibrary(gui->ug_NeptuneBase);
    CloseLibrary(gui->ug_IntuitionBase);
    CloseLibrary(gui->ug_MUIBase);
}

/**
 * uacGuiRun() - Open the window made, run it, and close it.
 * @gui: the window; nothing happens when its application couldn't be made.
 */
static void uacGuiRun(struct UacGui *gui)
{
    IPTR open = FALSE;

    if(!gui->ug_App)
    {
        return;
    }
    uacGuiNotify(gui);
    set(gui->ug_Window, MUIA_Window_Open, TRUE);
    get(gui->ug_Window, MUIA_Window_Open, &open);
    if(open)
    {
        uacGuiLoop(gui);
        set(gui->ug_Window, MUIA_Window_Open, FALSE);
    }
}

/**
 * uacGuiDevice() - The device window's body: read the device, build the
 * pages, run.
 * @gui: the window, its bases open.
 */
static void uacGuiDevice(struct UacGui *gui)
{
    STRPTR product = NULL;

    if(!uacGuiCacheOpen(gui) || !uacGuiDeviceOpen(gui) || !uacGuiStatusOpen(gui))
    {
        return;
    }
    psdGetAttrs(PGA_DEVICE, gui->ug_Unit->uu_Device, DA_ProductName, &product, TAG_END);
    uacLoadDevice(ps, gui->ug_Unit, &gui->ug_Settings);
    gui->ug_App = uacGuiApplication(gui, product ? (const char *) product : CLASS_NAME, uacGuiDevicePages(gui));
    if(!gui->ug_App)
    {
        return;
    }
    uacGuiFixesAdd(gui);
    uacGuiPlaybackAdd(gui);
    uacGuiControlsAdd(gui);
    uacGuiCacheWaitStart(gui);
    uacGuiRun(gui);
    uacGuiStatusWatch(gui, FALSE);
    uacGuiCacheWaitEnd(gui);
}

/**
 * uacGuiDeviceTask() - The device window's task (design §14.4). It ends at
 * Cancel, Save, Use, or CTRL-C from a release, and then tells the one who
 * waits.
 */
static void uacGuiDeviceTask(void)
{
    struct ExecBase *SysBase = UAC_ABS_EXEC_BASE;
    struct Task *self = FindTask(NULL);
    struct UacUnit *unit = self->tc_UserData;
    /* the window's state is several KB (the clock sources' names): on the heap, the task's stack left to MUI */
    struct UacGui *gui = AllocVec(sizeof(*gui), MEMF_PUBLIC | MEMF_CLEAR);

    if(gui)
    {
        gui->ug_Unit = unit;
        gui->ug_Base = unit->uu_Base;
        self->tc_UserData = gui;
        if(uacGuiOpenBases(gui))
        {
            uacGuiDevice(gui);
        }
        uacGuiCloseBases(gui);
        self->tc_UserData = NULL;
        FreeVec(gui);
    }
    Forbid();
    unit->uu_Window = NULL;
    if(unit->uu_WindowCloser)
    {
        Signal(unit->uu_WindowCloser, 1UL << unit->uu_WindowSignal);
    }
    unit->uu_Base->nh_Library.lib_OpenCnt--;
}

/**
 * uacGuiClassTask() - The class window's task: the defaults.
 */
static void uacGuiClassTask(void)
{
    struct ExecBase *SysBase = UAC_ABS_EXEC_BASE;
    struct Task *self = FindTask(NULL);
    struct NepAudio2Base *base = self->tc_UserData;
    struct UacGui *gui = AllocVec(sizeof(*gui), MEMF_PUBLIC | MEMF_CLEAR);

    if(gui)
    {
        gui->ug_Base = base;
        self->tc_UserData = gui;
        if(uacGuiOpenBases(gui))
        {
            uacLoadDefaults(ps, &gui->ug_Defaults);
            gui->ug_App = uacGuiApplication(gui, CLASS_NAME, uacGuiClassPages(gui));
            uacGuiRun(gui);
        }
        uacGuiCloseBases(gui);
        self->tc_UserData = NULL;
        FreeVec(gui);
    }
    Forbid();
    base->nh_Window = NULL;
    base->nh_Library.lib_OpenCnt--;
}

#undef ps
#undef IntuitionBase

/**
 * uacGuiSpawn() - Start a window's task, unless one runs in its slot; the
 * task holds the class open while it runs.
 * @base: the class base.
 * @slot: where the window's task is kept; the task clears it as it ends.
 * @name: the task's name.
 * @entry: its body.
 * @data: its tc_UserData.
 *
 * Return: TRUE when it was started.
 */
static BOOL uacGuiSpawn(struct NepAudio2Base *base, struct Task **slot, const char *name, void (*entry)(void),
                        APTR data)
{
    struct ExecBase *SysBase = base->nh_SysBase;
    struct Library *ps = OpenLibrary(NEPTUNENAME, NEPTUNE_LIB_MIN_VERSION);
    BOOL started = FALSE;

    Forbid();
    if(ps && !*slot)
    {
        base->nh_Library.lib_OpenCnt++;
        *slot = psdSpawnSubTask((STRPTR) name, entry, data);
        started = *slot != NULL;
        base->nh_Library.lib_OpenCnt -= started ? 0 : 1;
    }
    Permit();
    CloseLibrary(ps);
    return started;
}

/**
 * uacGuiOpenDevice() - Open a unit's device window, unless it is open
 * already.
 * @base: the class base.
 * @unit: the unit.
 *
 * Return: TRUE when it was started.
 */
BOOL uacGuiOpenDevice(struct NepAudio2Base *base, struct UacUnit *unit)
{
    return uacGuiSpawn(base, &unit->uu_Window, CLASS_NAME " window", uacGuiDeviceTask, unit);
}

/**
 * uacGuiOpenClass() - Open the class window, unless it is open already.
 * @base: the class base.
 *
 * Return: TRUE when it was started.
 */
BOOL uacGuiOpenClass(struct NepAudio2Base *base)
{
    return uacGuiSpawn(base, &base->nh_Window, CLASS_NAME " defaults", uacGuiClassTask, base);
}

/**
 * uacGuiCloseDevice() - End a unit's device window and wait for its task,
 * before the binding task stops (design §10.4). The caller, a release, lends it
 * the device's lock.
 * @unit: the unit.
 * @ps: neptune.library.
 */
void uacGuiCloseDevice(struct UacUnit *unit, struct Library *ps)
{
    struct ExecBase *SysBase = unit->uu_Base->nh_SysBase;
    BYTE signal = AllocSignal(-1);

    if(signal < 0)
    {
        return;
    }
    Forbid();
    unit->uu_WindowCloser = FindTask(NULL);
    unit->uu_WindowSignal = signal;
    if(unit->uu_Window)
    {
        Signal(unit->uu_Window, SIGBREAKF_CTRL_C);
    }
    while(unit->uu_Window)
    {
        psdBorrowLocksWait(unit->uu_Window, 1UL << signal);
    }
    unit->uu_WindowCloser = NULL;
    Permit();
    FreeSignal(signal);
}
