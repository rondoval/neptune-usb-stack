/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the device window's copy of the control cache
 *----------------------------------------------------------------------------
 * The window holds no pointer into the model: it reads the control cache's
 * rows through UACCMD_CTRL_LIST, a page of rows a command, and keeps one
 * CTRL_WAIT of its own in the binding task, which comes back when anything
 * changes the cache (design §14.5). The Controls page, the Equalizer page
 * and the Playback page's clock sources are built from these rows; a value
 * is the user's when the cache listed it so or a page set it, and Save and
 * Use store those.
 */

#include "gui/uac_gui.h"

#define UAC_GUI_LIST_PAGE   16          /* rows one CTRL_LIST carries: its buffer is on the window task's stack */

/**
 * uacGuiCount() - Ask how many control rows the cache has.
 * @gui: the device window.
 *
 * Return: the count; 0 when the task refused (the binding is going).
 */
static ULONG uacGuiCount(struct UacGui *gui)
{
    struct UacListArguments list = { .ula_Rows = NULL, .ula_First = 0, .ula_Room = 0 };
    struct UacCommand command = { UACCMD_CTRL_LIST, 0, { .ucd_List = list } };

    return uacGuiSend(gui, &command) ? 0 : command.ucd_Arguments.ucd_List.ula_Count;
}

/**
 * uacGuiList() - Read every control row into the window, a CTRL_LIST for
 * each UAC_GUI_LIST_PAGE rows.
 * @gui: the device window, its ugk_Count rows allocated.
 *
 * A row of one page can change while a later page is read, so the window
 * takes the first page's sequence as what it has seen: a change after it
 * brings the kept CTRL_WAIT back, at worst once more than needed. One page
 * is asked for even without rows, for its sequence.
 *
 * Return: the first page's sequence; ugk_Seen when the task refused a page
 * (the binding is going).
 */
static ULONG uacGuiList(struct UacGui *gui)
{
    struct UacGuiCache *cache = &gui->ug_Cache;
    struct UacControlInfo page[UAC_GUI_LIST_PAGE];
    ULONG seen = 0;
    ULONG first = 0;

    do
    {
        struct UacListArguments list = { .ula_Rows = page, .ula_First = first, .ula_Room = UAC_GUI_LIST_PAGE };
        struct UacCommand command = { UACCMD_CTRL_LIST, 0, { .ucd_List = list } };
        ULONG left = cache->ugk_Count - first;

        if(uacGuiSend(gui, &command))
        {
            return cache->ugk_Seen;
        }
        seen = first ? seen : command.ucd_Arguments.ucd_List.ula_Sequence;
        for(ULONG i = 0; (i < left) && (i < UAC_GUI_LIST_PAGE); i++)
        {
            cache->ugk_Rows[first + i].ugr_Info = page[i];
        }
        first += UAC_GUI_LIST_PAGE;
    }
    while(first < cache->ugk_Count);
    return seen;
}

/**
 * uacGuiCacheOpen() - Read the control cache into the window: count its
 * rows, allocate them, list them.
 * @gui: the device window.
 *
 * Return: FALSE when there is no memory for the rows.
 */
BOOL uacGuiCacheOpen(struct UacGui *gui)
{
    struct UacGuiCache *cache = &gui->ug_Cache;
    ULONG count = uacGuiCount(gui);

    /* a block even for a device without controls: NULL is the class window's */
    cache->ugk_Rows = psdAllocVec(((count > 0) ? count : 1) * sizeof(struct UacGuiRow));
    cache->ugk_Count = cache->ugk_Rows ? count : 0;
    if(!cache->ugk_Rows)
    {
        return FALSE;
    }
    cache->ugk_Seen = uacGuiList(gui);
    return TRUE;
}

/**
 * uacGuiCacheWaitStart() - Send the window's CTRL_WAIT, which the task keeps
 * until the control cache moves past what the window has shown.
 * @gui: the device window.
 */
void uacGuiCacheWaitStart(struct UacGui *gui)
{
    struct ExecBase *SysBase = gui->ug_Base->nh_SysBase;
    struct UacGuiCache *cache = &gui->ug_Cache;
    struct UacWaitArguments wait = { cache->ugk_Seen, 0, NULL };

    memset(&cache->ugk_Wait, 0, sizeof(cache->ugk_Wait));
    cache->ugk_Wait.ucm_Message.mn_ReplyPort = cache->ugk_Waits;
    cache->ugk_Wait.ucm_Message.mn_Length = sizeof(cache->ugk_Wait);
    cache->ugk_Wait.ucm_Command.ucd_Code = UACCMD_CTRL_WAIT;
    cache->ugk_Wait.ucm_Command.ucd_Arguments.ucd_Wait = wait;
    PutMsg(gui->ug_Unit->uu_Commands, &cache->ugk_Wait.ucm_Message);
    cache->ugk_Waiting = TRUE;
}

/**
 * uacGuiCacheWaitEnd() - Take the window's CTRL_WAIT back before the window
 * goes: the glue's UACCMD_WAKE replies it at once.
 * @gui: the device window.
 */
void uacGuiCacheWaitEnd(struct UacGui *gui)
{
    struct ExecBase *SysBase = gui->ug_Base->nh_SysBase;
    struct UacGuiCache *cache = &gui->ug_Cache;
    struct UacWaitArguments wake = { 0, 0, &cache->ugk_Wait.ucm_Message };
    struct UacCommand command = { UACCMD_WAKE, 0, { .ucd_Wait = wake } };

    if(!cache->ugk_Waiting)
    {
        return;
    }
    uacGuiSend(gui, &command);
    WaitPort(cache->ugk_Waits);
    GetMsg(cache->ugk_Waits);
    cache->ugk_Waiting = FALSE;
}

/**
 * uacGuiCacheSignal() - Give the signal the kept CTRL_WAIT comes back on.
 * @gui: the window.
 *
 * Return: the mask; 0 before the window's port is made.
 */
ULONG uacGuiCacheSignal(const struct UacGui *gui)
{
    return gui->ug_Cache.ugk_Waits ? 1UL << gui->ug_Cache.ugk_Waits->mp_SigBit : 0;
}

/**
 * uacGuiCacheCame() - The kept CTRL_WAIT's port signalled: take the wait
 * back and read the rows again. A wait refused, by a binding that is going,
 * is not sent again: the task would refuse each at once, and the window and
 * the task would only pass it back and forth.
 * @gui: the device window.
 * @seen: set to the cache's sequence the window had shown: a row past it
 *        changed since.
 *
 * Return: TRUE with the rows read again, for the wait to be sent again
 * (uacGuiCacheWaitStart()); FALSE when no wait was out, or the task refused
 * it.
 */
BOOL uacGuiCacheCame(struct UacGui *gui, ULONG *seen)
{
    struct ExecBase *SysBase = gui->ug_Base->nh_SysBase;
    struct UacGuiCache *cache = &gui->ug_Cache;

    if(!cache->ugk_Waiting)
    {
        return FALSE;
    }
    GetMsg(cache->ugk_Waits);
    cache->ugk_Waiting = FALSE;
    if(cache->ugk_Wait.ucm_Command.ucd_Result < 0)
    {
        return FALSE;
    }
    *seen = cache->ugk_Seen;
    cache->ugk_Seen = uacGuiList(gui);
    return TRUE;
}

/**
 * uacGuiCacheSet() - Write a row's value, or one band of a graphic
 * equalizer's, through UACCMD_CTRL_SET (design §14.5): at once, as a page's
 * gadget moves. A value the device takes is the user's from then on: Save
 * and Use store it (ugr_Keep), and Cancel takes it back (ugr_Changed).
 * @gui: the device window.
 * @index: the row.
 * @band: the band, from UAC_EQ_FIRST_BAND; 0 for the row's own value.
 * @value: the raw value; the class clamps it into the row's range.
 * @reply: set to the reply, or NULL: the value the cache holds (the one
 *         written, or the old one for a write refused) and its reading.
 *
 * Return: TRUE when the device took the value.
 */
BOOL uacGuiCacheSet(struct UacGui *gui, ULONG index, ULONG band, LONG value, struct UacSetArguments *reply)
{
    struct UacSetArguments arguments = { .usa_Row = index, .usa_Value = value, .usa_Band = band };
    struct UacCommand command = { UACCMD_CTRL_SET, 0, { .ucd_Set = arguments } };
    BOOL written = uacGuiSend(gui, &command) == 0;
    struct UacGuiRow *row = &gui->ug_Cache.ugk_Rows[index];

    if(written)
    {
        row->ugr_Keep = TRUE;
        row->ugr_Changed = TRUE;
    }
    if(reply)
    {
        *reply = command.ucd_Arguments.ucd_Set;
    }
    return written;
}

/**
 * uacGuiCacheValues() - Collect the values to store: the rows whose value is
 * the user's (ugr_Keep), a stored one or one set on a page, and none Forget
 * dropped since; a graphic equalizer's as a record per band.
 * @gui: the device window.
 * @values: where they go, UAC_STORED_VALUES of them.
 *
 * Return: how many.
 */
ULONG uacGuiCacheValues(struct UacGui *gui, struct UacValue *values)
{
    const struct UacGuiCache *cache = &gui->ug_Cache;
    ULONG count = 0;

    for(ULONG i = 0; (i < cache->ugk_Count) && (count < UAC_STORED_VALUES); i++)
    {
        const struct UacGuiRow *row = &cache->ugk_Rows[i];
        const struct UacControlInfo *info = &row->ugr_Info;
        struct UacValue value = { .uvr_Value = info->uci_Value, .uvr_Channel = info->uci_Channel,
                                  .uvr_Entity = info->uci_Entity, .uvr_Kind = info->uci_Kind };

        if(!row->ugr_Keep)
        {
            continue;
        }
        if(info->uci_Kind == UACC_GRAPHIC_EQ)
        {
            /* an equalizer's value is its bands, a record each */
            count += uacGuiEqualizerValues(gui, row, &values[count], UAC_STORED_VALUES - count);
            continue;
        }
        values[count++] = value;
    }
    return count;
}

/**
 * uacGuiCacheForget() - Forget values: no value is the user's any more, so
 * Save and Use store none, and the device's own values return at its next
 * plug-in (design §14.5); a value set after it is stored again. Cancel
 * keeps what was stored.
 * @gui: the device window.
 */
void uacGuiCacheForget(struct UacGui *gui)
{
    for(ULONG i = 0; i < gui->ug_Cache.ugk_Count; i++)
    {
        gui->ug_Cache.ugk_Rows[i].ugr_Keep = FALSE;
    }
}

/**
 * uacGuiCacheFree() - Give back the rows uacGuiCacheOpen() allocated.
 * @gui: the window, its pages' allocations given back.
 */
void uacGuiCacheFree(struct UacGui *gui)
{
    psdFreeVec(gui->ug_Cache.ugk_Rows);
}
