/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the Controls page
 *----------------------------------------------------------------------------
 * The device's own controls (design §14.5), built from the window's copy of
 * the control cache (uac_gui_cache.c), with no per-device code.
 *
 * A UAC 2 device describes its audio paths as units between terminals: a
 * feature unit holds volumes and mutes, a selector chooses one of its
 * inputs, a mixer mixes them; terminals are the USB streams and the jacks.
 * A row is one control of one unit on one channel: a feature unit's volume
 * on channel 1 (front left), its mute on channel 0 (the master, for every
 * channel), a selector's choice. The class names the units, places and
 * pins (design §14.7); the page asks for them.
 *
 * The page has a framed group per unit, titled with its name, and in it a
 * label and a gadget for each row that can be set: a slider for a level (in
 * dB) or a delay (in ms), a check box for a switch, a cycle for a selector's
 * inputs. A row AHI or the class sets is shown disabled and says so.
 *
 * A gadget acts at once: it reports UACI_ROW + its row's index to the
 * application, the page writes the value (UACCMD_CTRL_SET), and the row
 * shows what the reply carries: the value the device holds, which is the
 * old one when it refused. When the device changes a value by itself (a
 * knob, its status endpoint), the window's kept CTRL_WAIT comes back and the
 * rows that changed are shown again (uacGuiControlsRefresh()). Cancel
 * writes back the values the page set.
 */

#include "gui/uac_gui.h"
#include "control/uac_control.h"

#define UAC_GUI_WIDEST_READING "-127.0 dB"   /* the widest reading a slider shows: every reading is as wide */
#define UAC_GUI_SLIDER_STEPS 1000       /* a slider's positions at most (uacGuiStep()) */
#define UAC_MICROS_PER_HUNDREDTH 10     /* a delay's reading: µs per hundredth of a ms */
#define UAC_HUNDREDTHS      100         /* ...and hundredths per ms */

/* The attribute each kind of gadget holds its position in: the page sets it
   to show a value, reads it back, and is told when the user moves it */
static const ULONG ControlAttributes[] =
{
    [UACGC_SLIDER] = MUIA_Numeric_Value,
    [UACGC_CHECKBOX] = MUIA_Selected,
    [UACGC_CYCLE] = MUIA_Cycle_Active,
};

/* What a row's label adds for who sets the control (its owner): nobody for a
   read-only one; AHI for one bound to its levels or choices; the class for
   the clock selector and the mutes the Output choice switches. The user's
   own rows add nothing */
static const char *const OwnerNotes[UACN_OWNERS] =
{
    [UACN_NOBODY] = " (read only)",
    [UACN_AHI] = " (set by AHI)",
    [UACN_CLASS] = " (set by the class)",
    [UACN_USER] = "",
};

/**
 * uacGuiReading() - Write the reading beside a row's slider (design §14.5):
 * a level's dB, as the class gives them; nothing for a level whose numbers
 * aren't dB (UACRF_NO_DB, a device without a dB scale); a delay's time in
 * ms, to a hundredth (design §14.7).
 * @gui: the device window.
 * @row: the row, a slider; its ugr_Text is written.
 */
static void uacGuiReading(struct UacGui *gui, struct UacGuiRow *row)
{
    const struct UacControlInfo *info = &row->ugr_Info;
    ULONG hundredths = (ULONG) info->uci_Reading / UAC_MICROS_PER_HUNDREDTH;

    if(uacKind(info->uci_Kind)->uk_Widget == UACW_SLIDER_MS)
    {
        psdSafeRawDoFmt((STRPTR) row->ugr_Text, UAC_GUI_READING, (STRPTR) "%ld.%02ld ms",
                        (IPTR) (hundredths / UAC_HUNDREDTHS), (IPTR) (hundredths % UAC_HUNDREDTHS));
        return;
    }
    if(info->uci_Flags & UACRF_NO_DB)
    {
        row->ugr_Text[0] = '\0';
        return;
    }
    uacGuiDb(gui, info->uci_Reading, " dB", row->ugr_Text);
}

/**
 * uacGuiStep() - Give the raw value one position of a row's slider stands
 * for. A device gives each level its RANGE: a MIN, a MAX and a RES, the
 * step between the values it takes. A position is one RES, or the smallest
 * multiple of it that keeps the slider within UAC_GUI_SLIDER_STEPS
 * positions: a delay counts in 1/4194304 s, so one second of it would be
 * four million positions.
 * @info: the row, its range usable.
 *
 * Return: the step, at least RES.
 */
static LONG uacGuiStep(const struct UacControlInfo *info)
{
    ULONG resolutions = (ULONG) (info->uci_Max - info->uci_Min) / (ULONG) info->uci_Res;
    ULONG multiple = (resolutions + UAC_GUI_SLIDER_STEPS - 1) / UAC_GUI_SLIDER_STEPS;

    return info->uci_Res * (LONG) (multiple ? multiple : 1);
}

/**
 * uacGuiLastPosition() - Give a slider's last position: the one that stands
 * for the row's MAX.
 * @row: the row, a slider, its step set.
 *
 * Return: the position, from 0 for MIN.
 */
static ULONG uacGuiLastPosition(const struct UacGuiRow *row)
{
    return (ULONG) (row->ugr_Info.uci_Max - row->ugr_Info.uci_Min) / (ULONG) row->ugr_Step;
}

/**
 * uacGuiPosition() - Give the position a row's gadget shows its value at.
 * @row: the row, its gadget made.
 *
 * Return: a slider's steps from MIN, MAX at the last; a cycle's entry, from
 * 0 for the first pin (a pin the selector doesn't have shows as the first);
 * a check box's state.
 */
static LONG uacGuiPosition(const struct UacGuiRow *row)
{
    const struct UacControlInfo *info = &row->ugr_Info;

    switch(row->ugr_Control)
    {
        case UACGC_SLIDER:
            return (info->uci_Value - info->uci_Min) / row->ugr_Step;

        case UACGC_CYCLE:
            return ((info->uci_Value >= info->uci_Min) && (info->uci_Value <= info->uci_Max))
                   ? info->uci_Value - info->uci_Min : 0;

        default:
            return info->uci_Value != 0;
    }
}

/**
 * uacGuiValueAt() - Give the raw value a row's gadget asks for at a
 * position: uacGuiPosition() the other way. A slider's last position is MAX
 * itself, which a step of several RES can pass over: a volume from -127 dB
 * to 0 dB in 1/256 dB would otherwise end at -0.03 dB.
 * @row: the row, its gadget made.
 * @position: the gadget's position.
 *
 * Return: the raw value.
 */
static LONG uacGuiValueAt(const struct UacGuiRow *row, LONG position)
{
    const struct UacControlInfo *info = &row->ugr_Info;

    switch(row->ugr_Control)
    {
        case UACGC_SLIDER:
            return ((ULONG) position >= uacGuiLastPosition(row)) ? info->uci_Max
                                                                 : info->uci_Min + position * row->ugr_Step;

        case UACGC_CYCLE:
            return info->uci_Min + position;

        default:
            return position ? 1 : 0;
    }
}

/**
 * uacGuiShow() - Put what the window knows of a row into its gadget, and its
 * reading beside a slider; a row the user doesn't own is disabled. The
 * gadget is set with nnset(), which doesn't notify, so showing a value
 * doesn't come back as the user moving it.
 * @gui: the device window.
 * @row: the row; nothing happens for one without a gadget.
 */
static void uacGuiShow(struct UacGui *gui, struct UacGuiRow *row)
{
    if(!row->ugr_Gadget)
    {
        return;
    }
    nnset(row->ugr_Gadget, ControlAttributes[row->ugr_Control], uacGuiPosition(row));
    if(row->ugr_Reading)
    {
        uacGuiReading(gui, row);
        set(row->ugr_Reading, MUIA_Text_Contents, (IPTR) row->ugr_Text);
    }
    set(row->ugr_Gadget, MUIA_Disabled, row->ugr_Info.uci_Owner != UACN_USER);
}

/**
 * uacGuiConfirm() - Ask before phantom power is switched (design §12.6): the
 * 48 V a condenser microphone takes can damage a ribbon microphone.
 * @gui: the device window.
 *
 * Return: TRUE when the user agrees.
 */
static BOOL uacGuiConfirm(struct UacGui *gui)
{
    return MUI_Request(gui->ug_App, gui->ug_Window, 0, NULL, (STRPTR) "*Switch|Cancel",
                       (STRPTR) "Switching phantom power can damage a ribbon microphone.\nSwitch it?") == 1;
}

/**
 * uacGuiChanged() - The user moved a row's gadget: the value goes to the
 * device at once (design §14.5), and the row shows what the reply carries.
 * A value the cache already holds is not sent again: moves arrive one by
 * one, and the latest position wins.
 * @gui: the device window.
 * @index: the row.
 */
static void uacGuiChanged(struct UacGui *gui, ULONG index)
{
    struct UacGuiRow *row = &gui->ug_Cache.ugk_Rows[index];
    IPTR position = 0;
    struct UacSetArguments reply;

    get(row->ugr_Gadget, ControlAttributes[row->ugr_Control], &position);
    LONG wanted = uacGuiValueAt(row, (LONG) position);

    if((wanted != row->ugr_Info.uci_Value) &&
       ((uacKind(row->ugr_Info.uci_Kind)->uk_Widget != UACW_CHECKBOX_CONFIRM) || uacGuiConfirm(gui)))
    {
        uacGuiCacheSet(gui, index, 0, wanted, &reply);
        row->ugr_Info.uci_Value = reply.usa_Value;
        row->ugr_Info.uci_Reading = reply.usa_Reading;
    }
    uacGuiShow(gui, row);
}

/**
 * uacGuiLabel() - Label a row within its unit's group: the label the class
 * gives it (design §14.7), "Front left volume", "Master mute", "Phantom
 * power", and who sets it when that isn't the user, " (set by AHI)".
 * @gui: the device window.
 * @row: the row; its ugr_Label is written.
 */
static void uacGuiLabel(struct UacGui *gui, struct UacGuiRow *row)
{
    char name[UAC_GUI_NAME];
    struct ClsStrBuf label;

    uacGuiName(gui, (ULONG) (row - gui->ug_Cache.ugk_Rows), UACNK_LABEL, 0, name);
    clsStrBufBegin(&label, row->ugr_Label, UAC_GUI_LABEL);
    clsStrBufText(&label, name);
    clsStrBufText(&label, OwnerNotes[row->ugr_Info.uci_Owner]);
}

/**
 * uacGuiSlider() - Make a level's or a delay's slider, a position per step
 * (uacGuiStep()), with its reading beside it.
 * @gui: the device window.
 * @row: the row, its range usable; its gadget, reading and step are set.
 *
 * Return: the group of the two, or NULL.
 */
static Object *uacGuiSlider(struct UacGui *gui, struct UacGuiRow *row)
{
    row->ugr_Control = UACGC_SLIDER;
    row->ugr_Step = uacGuiStep(&row->ugr_Info);
    row->ugr_Gadget = SliderObject, SliderFrame,
        MUIA_CycleChain, 1,
        MUIA_Slider_Horiz, TRUE,
        MUIA_Numeric_Min, 0,
        MUIA_Numeric_Max, uacGuiLastPosition(row),
        End;
    row->ugr_Reading = TextObject, MUIA_Text_Contents, (IPTR) "", MUIA_FixWidthTxt, (IPTR) UAC_GUI_WIDEST_READING, End;
    return HGroup, Child, (IPTR) row->ugr_Gadget, Child, (IPTR) row->ugr_Reading, End;
}

/**
 * uacGuiCheckBox() - Make a switch's check box, at the left of its column.
 * @gui: the device window.
 * @row: the row; its gadget is set.
 *
 * Return: the group of the box and the space after it, or NULL.
 */
static Object *uacGuiCheckBox(struct UacGui *gui, struct UacGuiRow *row)
{
    row->ugr_Control = UACGC_CHECKBOX;
    row->ugr_Gadget = ImageObject, ImageButtonFrame,
        MUIA_Background, MUII_ButtonBack,
        MUIA_CycleChain, 1,
        MUIA_InputMode, MUIV_InputMode_Toggle,
        MUIA_Image_Spec, MUII_CheckMark,
        MUIA_Image_FreeVert, TRUE,
        MUIA_ShowSelState, FALSE,
        End;
    return HGroup, Child, (IPTR) row->ugr_Gadget, Child, (IPTR) HSpace(0), End;
}

/**
 * uacGuiCycle() - Make a selector's cycle: an entry per input (pin), named
 * by the class after what the pin chooses (design §14.7), "Microphone",
 * "Line".
 * @gui: the device window.
 * @row: the row, its uci_Max the selector's pin count; its gadget is set,
 *       and its entries are allocated (uacGuiControlsFree() frees them).
 *
 * Return: the cycle, or NULL.
 */
static Object *uacGuiCycle(struct UacGui *gui, struct UacGuiRow *row)
{
    ULONG pins = (row->ugr_Info.uci_Max > 0) ? (ULONG) row->ugr_Info.uci_Max : 1;
    /* the entries, then the names they point to, in one allocation */
    const char **entries = psdAllocVec((pins + 1) * sizeof(*entries) + pins * UAC_GUI_NAME);

    if(!entries)
    {
        return NULL;
    }
    char *names = (char *) &entries[pins + 1];

    for(ULONG pin = 0; pin < pins; pin++)
    {
        uacGuiName(gui, (ULONG) (row - gui->ug_Cache.ugk_Rows), UACNK_PIN, (UacPin) (pin + 1),
                   &names[pin * UAC_GUI_NAME]);
        entries[pin] = &names[pin * UAC_GUI_NAME];
    }
    entries[pins] = NULL;
    row->ugr_Pins = entries;
    row->ugr_Control = UACGC_CYCLE;
    row->ugr_Gadget = CycleObject, MUIA_CycleChain, 1, MUIA_Cycle_Entries, (IPTR) entries, End;
    return row->ugr_Gadget;
}

/**
 * uacGuiGadget() - Make a row's gadget by its kind (design §14.5, the kind
 * table): a slider in dB or in ms, a check box, a cycle. A level whose range
 * the device didn't give, or gave empty, can't be a slider: it says so. A
 * graphic equalizer is on its own page.
 * @gui: the device window.
 * @row: the row.
 *
 * Return: the object to put beside the row's label, or NULL for a row not
 * on the page.
 */
static Object *uacGuiGadget(struct UacGui *gui, struct UacGuiRow *row)
{
    switch(uacKind(row->ugr_Info.uci_Kind)->uk_Widget)
    {
        case UACW_SLIDER_DB:
        case UACW_SLIDER_MS:
            if(!uacControlRangeUsable(row->ugr_Info.uci_Flags))
            {
                return TextObject, MUIA_Text_Contents, (IPTR) "not adjustable", End;
            }
            return uacGuiSlider(gui, row);

        case UACW_CHECKBOX:
        case UACW_CHECKBOX_CONFIRM:
            return uacGuiCheckBox(gui, row);

        case UACW_CYCLE:
            return uacGuiCycle(gui, row);

        default:
            return NULL;
    }
}

/**
 * uacGuiAllocUnits() - Make room for the unit groups' titles, which MUI
 * shows from where they are kept: one per run of rows of one entity (a
 * unit's rows are together), as many as the page can have groups.
 * @gui: the device window, its rows listed.
 */
static void uacGuiAllocUnits(struct UacGui *gui)
{
    const struct UacGuiCache *cache = &gui->ug_Cache;
    struct UacGuiControlsPage *page = &gui->ug_ControlsPage;
    ULONG count = 0;

    for(ULONG i = 0; i < cache->ugk_Count; i++)
    {
        BOOL first = !i || (cache->ugk_Rows[i].ugr_Info.uci_Entity != cache->ugk_Rows[i - 1].ugr_Info.uci_Entity);

        count += first ? 1 : 0;
    }
    page->ugt_Units = count ? psdAllocVec(count * sizeof(*page->ugt_Units)) : NULL;
    page->ugt_UnitCount = page->ugt_Units ? count : 0;
}

/**
 * uacGuiUnitGroup() - Start a unit's framed group on the page, titled with
 * the unit's name (design §14.7): "Feature unit 10: USB playback ->
 * Speakers", or the device's own name for it.
 * @gui: the device window.
 * @row: the unit's first row shown.
 * @unit: the group's number, from 0: its title's slot.
 *
 * Return: the group, two columns (labels, gadgets), added to the page; NULL
 * without a slot or when MUI failed, and the rows then go on the page
 * itself.
 */
static Object *uacGuiUnitGroup(struct UacGui *gui, ULONG row, ULONG unit)
{
    struct UacGuiControlsPage *page = &gui->ug_ControlsPage;
    char *title = (unit < page->ugt_UnitCount) ? page->ugt_Units[unit] : NULL;
    Object *group = NULL;

    if(title)
    {
        uacGuiName(gui, row, UACNK_UNIT, 0, title);
        group = ColGroup(2), MUIA_Frame, MUIV_Frame_Group, MUIA_FrameTitle, (IPTR) title, End;
    }
    if(group)
    {
        DoMethod(page->ugt_Group, OM_ADDMEMBER, (IPTR) group);
    }
    return group;
}

/**
 * uacGuiAddRow() - Put a row in its unit's group: its label and its gadget,
 * the gadget showing what the cache holds and reporting the user's moves to
 * the application as UACI_ROW + the row's index.
 * @gui: the device window, its application made.
 * @group: the unit's group.
 * @index: the row.
 * @gadget: what uacGuiGadget() made of it.
 */
static void uacGuiAddRow(struct UacGui *gui, Object *group, ULONG index, Object *gadget)
{
    struct UacGuiRow *row = &gui->ug_Cache.ugk_Rows[index];

    uacGuiLabel(gui, row);
    DoMethod(group, OM_ADDMEMBER, (IPTR) Label((IPTR) row->ugr_Label));
    DoMethod(group, OM_ADDMEMBER, (IPTR) gadget);
    if(row->ugr_Gadget)
    {
        DoMethod(row->ugr_Gadget, MUIM_Notify, ControlAttributes[row->ugr_Control], MUIV_EveryTime, gui->ug_App, 2,
                 MUIM_Application_ReturnID, UACI_ROW + index);
    }
    uacGuiShow(gui, row);
}

/**
 * uacGuiControlsPage() - Make the Controls page: a scrolled group the unit
 * groups go into once the application is made (uacGuiControlsAdd()).
 * @gui: the device window.
 *
 * Return: the page.
 */
Object *uacGuiControlsPage(struct UacGui *gui)
{
    gui->ug_ControlsPage.ugt_Group = VGroup, End;
    return VGroup,
        Child, (IPTR) ScrollgroupObject, MUIA_Scrollgroup_Contents, (IPTR) VirtgroupObject,
            Child, (IPTR) gui->ug_ControlsPage.ugt_Group, Child, (IPTR) VSpace(0), End,
            End,
        End;
}

/**
 * uacGuiControlsAdd() - Fill the page from the cache's rows: every control
 * the device lets the host write, in a framed group per unit; one the quirk
 * table says to leave alone (UACRF_ALONE) is not shown (design §12.1). Each
 * row notes its value now, which Cancel goes back to, and whether the value
 * is the user's (a stored one), which Save and Use store again.
 * @gui: the device window, its application made.
 */
void uacGuiControlsAdd(struct UacGui *gui)
{
    struct UacGuiCache *cache = &gui->ug_Cache;
    Object *page = gui->ug_ControlsPage.ugt_Group;
    Object *group = NULL;
    UacEntityId entity = 0;
    ULONG units = 0;

    uacGuiAllocUnits(gui);
    for(ULONG i = 0; i < cache->ugk_Count; i++)
    {
        struct UacGuiRow *row = &cache->ugk_Rows[i];
        BOOL settable = (row->ugr_Info.uci_Access & UACA_WRITE) && !(row->ugr_Info.uci_Flags & UACRF_ALONE);

        row->ugr_Before = row->ugr_Info.uci_Value;
        row->ugr_Keep = row->ugr_Info.uci_UserSet;
        Object *gadget = settable ? uacGuiGadget(gui, row) : NULL;

        if(!gadget)
        {
            continue;
        }
        if(!units || (row->ugr_Info.uci_Entity != entity))
        {
            entity = row->ugr_Info.uci_Entity;
            group = uacGuiUnitGroup(gui, i, units++);
        }
        uacGuiAddRow(gui, group ? group : page, i, gadget);
    }
    if(!units)
    {
        DoMethod(page, OM_ADDMEMBER, (IPTR) Label((IPTR) "This device has no controls to set."));
    }
}

/**
 * uacGuiControlsReturned() - Act on the page's IDs: a row's gadget moved.
 * @gui: the device window.
 * @id: the ID.
 *
 * Return: TRUE if it was one of them.
 */
BOOL uacGuiControlsReturned(struct UacGui *gui, LONG id)
{
    if((id < UACI_ROW) || ((ULONG) (id - UACI_ROW) >= gui->ug_Cache.ugk_Count))
    {
        return FALSE;
    }
    uacGuiChanged(gui, (ULONG) (id - UACI_ROW));
    return TRUE;
}

/**
 * uacGuiControlsRefresh() - The rows were read again after a change: show
 * the ones whose sequence is past what the window had shown.
 * @gui: the device window.
 * @seen: the cache's sequence the window had shown.
 */
void uacGuiControlsRefresh(struct UacGui *gui, ULONG seen)
{
    struct UacGuiCache *cache = &gui->ug_Cache;

    for(ULONG i = 0; i < cache->ugk_Count; i++)
    {
        if(cache->ugk_Rows[i].ugr_Info.uci_Sequence > seen)
        {
            uacGuiShow(gui, &cache->ugk_Rows[i]);
        }
    }
}

/**
 * uacGuiControlsCancel() - Cancel: write back the value each row set on the
 * page had when the window opened (design §14.5). A row the page didn't set
 * keeps its value, one the device changed by itself (a knob) too.
 * @gui: the device window.
 */
void uacGuiControlsCancel(struct UacGui *gui)
{
    const struct UacGuiCache *cache = &gui->ug_Cache;

    for(ULONG i = 0; i < cache->ugk_Count; i++)
    {
        const struct UacGuiRow *row = &cache->ugk_Rows[i];

        if(row->ugr_Changed && (row->ugr_Control != UACGC_NONE) && (row->ugr_Info.uci_Value != row->ugr_Before))
        {
            uacGuiCacheSet(gui, i, 0, row->ugr_Before, NULL);
        }
    }
}

/**
 * uacGuiControlsFree() - Give back what the page allocated: the selectors'
 * cycle entries and the unit titles.
 * @gui: the device window, its application disposed of.
 */
void uacGuiControlsFree(struct UacGui *gui)
{
    const struct UacGuiCache *cache = &gui->ug_Cache;

    for(ULONG i = 0; cache->ugk_Rows && (i < cache->ugk_Count); i++)
    {
        psdFreeVec(cache->ugk_Rows[i].ugr_Pins);
    }
    psdFreeVec(gui->ug_ControlsPage.ugt_Units);
}
