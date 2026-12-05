/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the Status page
 *----------------------------------------------------------------------------
 * What the device and its streams are doing now (design §14.6): the text of
 * a UACCMD_STATUS snapshot, every two seconds while the page is shown, and
 * at once when the kept CTRL_WAIT says a row changed (a jack, an overload).
 * While the page is shown the binding task polls the jack and signal rows
 * (UACCMD_WATCH); Reset keeps the counters' values as a baseline the page
 * takes off, so each counter keeps its one writer.
 */

#include "gui/uac_gui.h"

#define UAC_GUI_TICK_SECONDS 2          /* the page asks for a snapshot every two seconds (design §14.6) */

/**
 * uacGuiLess() - Take a baseline off a counter; a counter below it started
 * again (its pair opened anew) and stays as it is.
 * @counter: the counter.
 * @baseline: its value at Reset.
 */
static void uacGuiLess(ULONG *counter, ULONG baseline)
{
    *counter -= (*counter >= baseline) ? baseline : 0;
}

/**
 * uacGuiSinceReset() - Make a snapshot's counters count from Reset: each
 * keeps one writer, so the window keeps the baseline (design §14.6).
 * @shown: the snapshot to show.
 * @baseline: the one at Reset.
 */
static void uacGuiSinceReset(struct UacStatusSnapshot *shown, const struct UacStatusSnapshot *baseline)
{
    uacGuiLess(&shown->uss_Ep0.cec_Requests, baseline->uss_Ep0.cec_Requests);
    uacGuiLess(&shown->uss_Ep0.cec_Failures, baseline->uss_Ep0.cec_Failures);
    uacGuiLess(&shown->uss_Ep0.cec_Retries, baseline->uss_Ep0.cec_Retries);
    uacGuiLess(&shown->uss_Ep0.cec_Timeouts, baseline->uss_Ep0.cec_Timeouts);
    for(ULONG i = 0; (i < shown->uss_PairCount) && (i < baseline->uss_PairCount); i++)
    {
        struct UacStatusPair *pair = &shown->uss_Pairs[i];
        const struct UacStatusPair *before = &baseline->uss_Pairs[i];

        if(pair->usp_Index == before->usp_Index)
        {
            uacGuiLess(&pair->usp_Underruns, before->usp_Underruns);
            uacGuiLess(&pair->usp_Failed, before->usp_Failed);
            uacGuiLess(&pair->usp_Rejected, before->usp_Rejected);
            uacGuiLess(&pair->usp_Overruns, before->usp_Overruns);
        }
    }
}

/**
 * uacGuiSnapshot() - Show a new snapshot on the page's text.
 * @gui: the device window.
 */
static void uacGuiSnapshot(struct UacGui *gui)
{
    struct UacGuiSnapshots *snapshots = gui->ug_StatusPage.ugs_Snapshots;
    struct UacStatusArguments arguments = { &snapshots->ugn_Now };
    struct UacCommand command = { UACCMD_STATUS, 0, { .ucd_Status = arguments } };
    struct UacStatusSnapshot shown;
    struct ClsStrBuf strbuf;

    if(uacGuiSend(gui, &command))
    {
        return;
    }
    shown = snapshots->ugn_Now;
    uacGuiSinceReset(&shown, &snapshots->ugn_Baseline);
    clsStrBufBegin(&strbuf, snapshots->ugn_Text, sizeof(snapshots->ugn_Text));
    uacDiagSnapshot(&strbuf, &shown);
    set(gui->ug_StatusPage.ugs_List, MUIA_Floattext_Text, (IPTR) snapshots->ugn_Text);
}

/**
 * uacGuiStatusOpen() - Make what the page needs before it is built: its
 * snapshots, and the timer of its refresh.
 * @gui: the device window.
 *
 * Return: FALSE when there is no memory for the snapshots.
 */
BOOL uacGuiStatusOpen(struct UacGui *gui)
{
    struct UacGuiStatusPage *page = &gui->ug_StatusPage;

    page->ugs_Snapshots = psdAllocVec(sizeof(struct UacGuiSnapshots));
    if(!page->ugs_Snapshots)
    {
        return FALSE;
    }
    clsTimerOpen(&page->ugs_Tick, gui->ug_Base->nh_SysBase);
    return TRUE;
}

/**
 * uacGuiStatusPage() - Make the Status page: the snapshot's text and the
 * Reset counters button (design §14.6).
 * @gui: the device window.
 *
 * Return: the page.
 */
Object *uacGuiStatusPage(struct UacGui *gui)
{
    struct UacGuiStatusPage *page = &gui->ug_StatusPage;

    page->ugs_Reset = uacGuiButton(gui, UAC_GUI_CENTRE "Reset counters");
    return VGroup,
        Child, (IPTR) ListviewObject, MUIA_Listview_Input, FALSE,
            MUIA_Listview_List, (IPTR) (page->ugs_List = FloattextObject, ReadListFrame,
                MUIA_Floattext_Text, (IPTR) "", End),
            End,
        Child, (IPTR) HGroup, Child, (IPTR) HSpace(0), Child, (IPTR) page->ugs_Reset, End,
        End;
}

/**
 * uacGuiStatusNotify() - Have Reset counters return its ID.
 * @gui: the device window, its application made.
 */
void uacGuiStatusNotify(struct UacGui *gui)
{
    DoMethod(gui->ug_StatusPage.ugs_Reset, MUIM_Notify, MUIA_Pressed, FALSE, gui->ug_App, 2,
             MUIM_Application_ReturnID, UACI_RESET);
}

/**
 * uacGuiStatusWatch() - Turn the binding's poll on while the page is shown,
 * off when it isn't (design §14.6); the page refreshes every two seconds
 * meanwhile, and at once when a row changes (uacGuiStatusRefresh()).
 * @gui: the device window.
 * @on: the page is shown.
 */
void uacGuiStatusWatch(struct UacGui *gui, BOOL on)
{
    struct UacGuiStatusPage *page = &gui->ug_StatusPage;
    struct UacWatchArguments watch = { on };
    struct UacCommand command = { UACCMD_WATCH, 0, { .ucd_Watch = watch } };

    if(page->ugs_Watching == on)
    {
        return;
    }
    uacGuiSend(gui, &command);
    page->ugs_Watching = on;
    if(on)
    {
        uacGuiSnapshot(gui);
        clsTimerArm(&page->ugs_Tick, UAC_GUI_TICK_SECONDS, 0);
    }
}

/**
 * uacGuiStatusReturned() - Act on the page's IDs: the window's page changed,
 * or Reset.
 * @gui: the device window.
 * @id: the ID.
 *
 * Return: TRUE if it was one of them.
 */
BOOL uacGuiStatusReturned(struct UacGui *gui, LONG id)
{
    struct UacGuiSnapshots *snapshots = gui->ug_StatusPage.ugs_Snapshots;
    IPTR page = 0;

    if(id == UACI_PAGE)
    {
        get(gui->ug_Pages, MUIA_Group_ActivePage, &page);
        uacGuiStatusWatch(gui, (page < gui->ug_PageCount) && (gui->ug_PageKinds[page] == UACP_STATUS));
        return TRUE;
    }
    if(id == UACI_RESET)
    {
        snapshots->ugn_Baseline = snapshots->ugn_Now;
        uacGuiSnapshot(gui);
        return TRUE;
    }
    return FALSE;
}

/**
 * uacGuiStatusRefresh() - A row changed: a new snapshot while the page is
 * shown, so a jack or an overload shows at once, not at the next tick.
 * @gui: the device window.
 */
void uacGuiStatusRefresh(struct UacGui *gui)
{
    if(gui->ug_StatusPage.ugs_Watching)
    {
        uacGuiSnapshot(gui);
    }
}

/**
 * uacGuiStatusSignal() - Give the signal the page's refresh timer comes back
 * on.
 * @gui: the window.
 *
 * Return: the mask; 0 without the timer (the class window).
 */
ULONG uacGuiStatusSignal(const struct UacGui *gui)
{
    return clsTimerSignal(&gui->ug_StatusPage.ugs_Tick);
}

/**
 * uacGuiStatusTicked() - The refresh timer came back: a new snapshot while
 * the page is shown, and the next tick; none once it isn't.
 * @gui: the device window.
 */
void uacGuiStatusTicked(struct UacGui *gui)
{
    struct UacGuiStatusPage *page = &gui->ug_StatusPage;

    if(clsTimerCame(&page->ugs_Tick) && page->ugs_Watching)
    {
        uacGuiSnapshot(gui);
        clsTimerArm(&page->ugs_Tick, UAC_GUI_TICK_SECONDS, 0);
    }
}

/**
 * uacGuiStatusFree() - Give back what uacGuiStatusOpen() made.
 * @gui: the window, its application disposed of.
 */
void uacGuiStatusFree(struct UacGui *gui)
{
    clsTimerClose(&gui->ug_StatusPage.ugs_Tick);
    psdFreeVec(gui->ug_StatusPage.ugs_Snapshots);
}
