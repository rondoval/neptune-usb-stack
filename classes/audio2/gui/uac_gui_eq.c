/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the Equalizer page
 *----------------------------------------------------------------------------
 * The device window's page for a device with a graphic equalizer (design
 * §14.7, ADC 2.0 §5.2.5.7.6). A feature unit can have one on its master and
 * on each channel, each with up to 30 bands a third of an octave apart. A
 * cycle chooses the equalizer shown; each has a page of vertical sliders,
 * one per band it has, the band's frequency under it and its dB above.
 *
 * A slider acts at once, as the Controls page's gadgets do: UACCMD_CTRL_SET
 * with the band, the reply's value shown. Flat puts every band of the
 * equalizer shown at 0 dB. The bands are read with UACCMD_CTRL_BANDS, again
 * when the window's kept CTRL_WAIT says the row changed. Cancel writes back
 * the bands set here; Save and Use store a record per band.
 */

#include "gui/uac_gui.h"
#include "model/uac_names.h"

#define UAC_GUI_BAND_READING "-32.0"   /* the widest band reading: it sets the text's width */
#define UAC_EQ_LOWEST       (-128)     /* a band's lowest raw value, -32 dB, when the device gives no range */
#define UAC_EQ_HIGHEST      127        /* ...and its highest, +31.75 dB (ADC 2.0 §5.2.5.7.6) */

/**
 * uacGuiIsEqualizer() - Tell whether a row is a graphic equalizer the page
 * offers: one the user may set, not left alone.
 * @row: the row.
 *
 * Return: TRUE if it is.
 */
static BOOL uacGuiIsEqualizer(const struct UacGuiRow *row)
{
    const struct UacControlInfo *info = &row->ugr_Info;

    return (info->uci_Kind == UACC_GRAPHIC_EQ) && (info->uci_Access & UACA_WRITE) &&
           !(info->uci_Flags & UACRF_ALONE) && (info->uci_Owner == UACN_USER);
}

/**
 * uacGuiEqualizerCount() - Count the graphic equalizers the page offers.
 * @gui: the device window, its rows listed.
 *
 * Return: how many; 0 leaves the page out.
 */
ULONG uacGuiEqualizerCount(const struct UacGui *gui)
{
    ULONG count = 0;

    for(ULONG i = 0; i < gui->ug_Cache.ugk_Count; i++)
    {
        count += uacGuiIsEqualizer(&gui->ug_Cache.ugk_Rows[i]) ? 1 : 0;
    }
    return count;
}

/**
 * uacGuiBandRange() - Give the range every band of an equalizer takes: the
 * row's, or the whole of the spec's when the device gave none usable.
 * @info: the equalizer's row.
 * @lowest: set to the lowest raw value.
 * @step: set to the step between values, at least 1.
 *
 * Return: the slider's positions above its first.
 */
static ULONG uacGuiBandRange(const struct UacControlInfo *info, LONG *lowest, LONG *step)
{
    BOOL usable = uacControlRangeUsable(info->uci_Flags);

    *lowest = usable ? info->uci_Min : UAC_EQ_LOWEST;
    *step = usable ? info->uci_Res : 1;
    return (ULONG) ((usable ? info->uci_Max : UAC_EQ_HIGHEST) - *lowest) / (ULONG) *step;
}

/**
 * uacGuiReadBands() - Read an equalizer's bands from the class: which it
 * has, each one's value and its reading.
 * @gui: the device window.
 * @equalizer: the equalizer; its bands are set.
 *
 * Return: FALSE when the task refused (the binding is going).
 */
static BOOL uacGuiReadBands(struct UacGui *gui, struct UacGuiEqualizer *equalizer)
{
    struct UacBandInfo bands[UAC_EQ_BANDS];
    struct UacBandsArguments arguments = { .uba_Bands = bands, .uba_Row = equalizer->uge_Row };
    struct UacCommand command = { UACCMD_CTRL_BANDS, 0, { .ucd_Bands = arguments } };

    if(uacGuiSend(gui, &command))
    {
        return FALSE;
    }
    equalizer->uge_Present = command.ucd_Arguments.ucd_Bands.uba_Present;
    for(ULONG i = 0; i < UAC_EQ_BANDS; i++)
    {
        if(equalizer->uge_Present & (1UL << i))
        {
            equalizer->uge_Values[i] = bands[i].ubi_Value;
            uacGuiDb(gui, bands[i].ubi_Reading, "", equalizer->uge_Texts[i]);
        }
    }
    return TRUE;
}

/**
 * uacGuiShowBand() - Put a band's value and reading into its slider and
 * text, without the slider reporting it back.
 * @gui: the device window.
 * @equalizer: the equalizer.
 * @index: the band, from 0 for UAC_EQ_FIRST_BAND.
 */
static void uacGuiShowBand(struct UacGui *gui, struct UacGuiEqualizer *equalizer, ULONG index)
{
    LONG lowest = 0;
    LONG step = 1;

    if(!equalizer->uge_Sliders[index])
    {
        return;
    }
    uacGuiBandRange(&gui->ug_Cache.ugk_Rows[equalizer->uge_Row].ugr_Info, &lowest, &step);
    nnset(equalizer->uge_Sliders[index], MUIA_Numeric_Value, (equalizer->uge_Values[index] - lowest) / step);
    set(equalizer->uge_Readings[index], MUIA_Text_Contents, (IPTR) equalizer->uge_Texts[index]);
}

/**
 * uacGuiBandColumn() - Make a band's column: its reading, its vertical
 * slider, the top of the range at the top, and its frequency.
 * @gui: the device window.
 * @equalizer: the equalizer; the band's slider and reading are set.
 * @index: the band, from 0 for UAC_EQ_FIRST_BAND.
 *
 * Return: the column, or NULL.
 */
static Object *uacGuiBandColumn(struct UacGui *gui, struct UacGuiEqualizer *equalizer, ULONG index)
{
    const struct UacControlInfo *info = &gui->ug_Cache.ugk_Rows[equalizer->uge_Row].ugr_Info;
    LONG lowest = 0;
    LONG step = 1;
    ULONG positions = uacGuiBandRange(info, &lowest, &step);

    equalizer->uge_Readings[index] = TextObject, MUIA_Text_PreParse, (IPTR) UAC_GUI_CENTRE,
        MUIA_Text_Contents, (IPTR) equalizer->uge_Texts[index], MUIA_FixWidthTxt, (IPTR) UAC_GUI_BAND_READING, End;
    equalizer->uge_Sliders[index] = SliderObject, SliderFrame,
        MUIA_CycleChain, 1,
        MUIA_Slider_Horiz, FALSE,
        MUIA_Slider_Quiet, TRUE,
        MUIA_Numeric_Reverse, TRUE,
        MUIA_Numeric_Min, 0,
        MUIA_Numeric_Max, positions,
        MUIA_Numeric_Value, (equalizer->uge_Values[index] - lowest) / step,
        End;
    return VGroup,
        Child, (IPTR) equalizer->uge_Readings[index],
        Child, (IPTR) equalizer->uge_Sliders[index],
        Child, (IPTR) TextObject, MUIA_Text_PreParse, (IPTR) UAC_GUI_CENTRE,
            MUIA_Text_Contents, (IPTR) uacBandName(UAC_EQ_FIRST_BAND + index), End,
        End;
}

/**
 * uacGuiBandsGroup() - Make an equalizer's page: a column per band it has.
 * @gui: the device window.
 * @equalizer: the equalizer, its bands read.
 *
 * Return: the page, or NULL.
 */
static Object *uacGuiBandsGroup(struct UacGui *gui, struct UacGuiEqualizer *equalizer)
{
    Object *group = HGroup, End;

    for(ULONG i = 0; group && (i < UAC_EQ_BANDS); i++)
    {
        if(equalizer->uge_Present & (1UL << i))
        {
            DoMethod(group, OM_ADDMEMBER, (IPTR) uacGuiBandColumn(gui, equalizer, i));
        }
    }
    if(group && !equalizer->uge_Present)
    {
        DoMethod(group, OM_ADDMEMBER, (IPTR) TextObject,
                 MUIA_Text_Contents, (IPTR) UAC_GUI_CENTRE "The device reports no bands for this equalizer.", End);
    }
    return group;
}

/**
 * uacGuiSetUpEqualizer() - Read an equalizer for the page: its name, the
 * cycle's entry, and its bands, which Cancel goes back to.
 * @gui: the device window.
 * @equalizer: the equalizer, cleared.
 * @row: its row.
 */
static void uacGuiSetUpEqualizer(struct UacGui *gui, struct UacGuiEqualizer *equalizer, ULONG row)
{
    char unit[UAC_GUI_NAME];
    char place[UAC_GUI_NAME];

    equalizer->uge_Row = row;
    uacGuiName(gui, row, UACNK_UNIT, 0, unit);
    uacGuiName(gui, row, UACNK_PLACE, 0, place);
    psdSafeRawDoFmt((STRPTR) equalizer->uge_Name, UAC_GUI_NAME, (STRPTR) "%s, %s", (IPTR) unit, (IPTR) place);
    uacGuiReadBands(gui, equalizer);
    for(ULONG i = 0; i < UAC_EQ_BANDS; i++)
    {
        equalizer->uge_Before[i] = equalizer->uge_Values[i];
    }
}

/**
 * uacGuiEqualizerPage() - Make the Equalizer page (design §14.7): a cycle of
 * the equalizers, Flat, and a page of band sliders per equalizer.
 * @gui: the device window, its rows listed; its equalizers and the cycle's
 *       entries are allocated (uacGuiEqualizerFree() frees them).
 *
 * Return: the page, or NULL when there is no memory for it.
 */
Object *uacGuiEqualizerPage(struct UacGui *gui)
{
    struct UacGuiEqualizerPage *page = &gui->ug_EqualizerPage;
    ULONG count = uacGuiEqualizerCount(gui);

    page->ugq_List = psdAllocVec(count * sizeof(*page->ugq_List));
    page->ugq_Entries = psdAllocVec((count + 1) * sizeof(*page->ugq_Entries));
    if(!page->ugq_List || !page->ugq_Entries)
    {
        return NULL;
    }
    page->ugq_Pages = VGroup, MUIA_Group_PageMode, TRUE, End;
    for(ULONG i = 0; page->ugq_Pages && (i < gui->ug_Cache.ugk_Count); i++)
    {
        struct UacGuiEqualizer *equalizer = &page->ugq_List[page->ugq_Count];

        if(uacGuiIsEqualizer(&gui->ug_Cache.ugk_Rows[i]))
        {
            uacGuiSetUpEqualizer(gui, equalizer, i);
            page->ugq_Entries[page->ugq_Count++] = equalizer->uge_Name;
            DoMethod(page->ugq_Pages, OM_ADDMEMBER, (IPTR) uacGuiBandsGroup(gui, equalizer));
        }
    }
    page->ugq_Entries[page->ugq_Count] = NULL;
    page->ugq_Cycle = uacGuiCycleOf(gui, page->ugq_Entries, 0);
    page->ugq_Flat = uacGuiButton(gui, UAC_GUI_CENTRE "Flat");
    return VGroup,
        Child, (IPTR) HGroup, Child, (IPTR) page->ugq_Cycle, Child, (IPTR) page->ugq_Flat, End,
        Child, (IPTR) page->ugq_Pages,
        End;
}

/**
 * uacGuiEqualizerNotify() - Have the page's gadgets report to the
 * application: each band slider with its ID, Flat; the cycle switches the
 * pages itself.
 * @gui: the device window, its application made.
 */
void uacGuiEqualizerNotify(struct UacGui *gui)
{
    const struct UacGuiEqualizerPage *page = &gui->ug_EqualizerPage;

    if(!page->ugq_Count)
    {
        return;
    }
    DoMethod(page->ugq_Cycle, MUIM_Notify, MUIA_Cycle_Active, MUIV_EveryTime, page->ugq_Pages, 3,
             MUIM_Set, MUIA_Group_ActivePage, MUIV_TriggerValue);
    DoMethod(page->ugq_Flat, MUIM_Notify, MUIA_Pressed, FALSE, gui->ug_App, 2, MUIM_Application_ReturnID, UACI_FLAT);
    for(ULONG n = 0; n < page->ugq_Count; n++)
    {
        for(ULONG i = 0; i < UAC_EQ_BANDS; i++)
        {
            Object *slider = page->ugq_List[n].uge_Sliders[i];

            if(slider)
            {
                DoMethod(slider, MUIM_Notify, MUIA_Numeric_Value, MUIV_EveryTime, gui->ug_App, 2,
                         MUIM_Application_ReturnID, UACI_BAND + n * UAC_EQ_BANDS + i);
            }
        }
    }
}

/**
 * uacGuiSetBand() - Set one band at once (design §14.7): the value goes to
 * the device, and the band shows what the reply carries. A value written
 * makes the equalizer the user's (stored at Save and Use) and one Cancel
 * takes back.
 * @gui: the device window.
 * @equalizer: the equalizer.
 * @index: the band, from 0 for UAC_EQ_FIRST_BAND.
 * @value: the raw value, in 1/4 dB; the class clamps it into the range.
 */
static void uacGuiSetBand(struct UacGui *gui, struct UacGuiEqualizer *equalizer, ULONG index, LONG value)
{
    struct UacSetArguments reply;

    if(value != equalizer->uge_Values[index])
    {
        /* the reply carries the band the cache holds, also for a write refused */
        uacGuiCacheSet(gui, equalizer->uge_Row, UAC_EQ_FIRST_BAND + index, value, &reply);
        equalizer->uge_Values[index] = reply.usa_Value;
        uacGuiDb(gui, reply.usa_Reading, "", equalizer->uge_Texts[index]);
    }
    uacGuiShowBand(gui, equalizer, index);
}

/**
 * uacGuiBandMoved() - A band's slider was moved: set the band to where it
 * points.
 * @gui: the device window.
 * @equalizer: the equalizer.
 * @index: the band, from 0 for UAC_EQ_FIRST_BAND.
 */
static void uacGuiBandMoved(struct UacGui *gui, struct UacGuiEqualizer *equalizer, ULONG index)
{
    LONG lowest = 0;
    LONG step = 1;
    IPTR position = 0;

    uacGuiBandRange(&gui->ug_Cache.ugk_Rows[equalizer->uge_Row].ugr_Info, &lowest, &step);
    get(equalizer->uge_Sliders[index], MUIA_Numeric_Value, &position);
    uacGuiSetBand(gui, equalizer, index, lowest + (LONG) position * step);
}

/**
 * uacGuiFlat() - Flat: every band of the equalizer shown to 0 dB.
 * @gui: the device window.
 */
static void uacGuiFlat(struct UacGui *gui)
{
    const struct UacGuiEqualizerPage *page = &gui->ug_EqualizerPage;
    ULONG shown = uacGuiActive(gui, page->ugq_Cycle);
    struct UacGuiEqualizer *equalizer = &page->ugq_List[(shown < page->ugq_Count) ? shown : 0];

    for(ULONG i = 0; i < UAC_EQ_BANDS; i++)
    {
        if(equalizer->uge_Sliders[i])
        {
            uacGuiSetBand(gui, equalizer, i, 0);
        }
    }
}

/**
 * uacGuiEqualizerReturned() - Act on the page's IDs: a band's slider moved,
 * or Flat.
 * @gui: the device window.
 * @id: the ID.
 *
 * Return: TRUE if it was one of them.
 */
BOOL uacGuiEqualizerReturned(struct UacGui *gui, LONG id)
{
    const struct UacGuiEqualizerPage *page = &gui->ug_EqualizerPage;
    ULONG band = (ULONG) (id - UACI_BAND);

    if((id == UACI_FLAT) && page->ugq_Count)
    {
        uacGuiFlat(gui);
        return TRUE;
    }
    if((id < UACI_BAND) || (band >= page->ugq_Count * UAC_EQ_BANDS))
    {
        return FALSE;
    }
    uacGuiBandMoved(gui, &page->ugq_List[band / UAC_EQ_BANDS], band % UAC_EQ_BANDS);
    return TRUE;
}

/**
 * uacGuiEqualizerRefresh() - The kept CTRL_WAIT came back: read the bands of
 * each equalizer whose row changed since the window last looked, and show
 * them.
 * @gui: the device window, its rows listed again.
 * @seen: the cache's sequence the window had shown.
 */
void uacGuiEqualizerRefresh(struct UacGui *gui, ULONG seen)
{
    const struct UacGuiEqualizerPage *page = &gui->ug_EqualizerPage;

    for(ULONG n = 0; n < page->ugq_Count; n++)
    {
        struct UacGuiEqualizer *equalizer = &page->ugq_List[n];

        if((gui->ug_Cache.ugk_Rows[equalizer->uge_Row].ugr_Info.uci_Sequence > seen) && uacGuiReadBands(gui, equalizer))
        {
            for(ULONG i = 0; i < UAC_EQ_BANDS; i++)
            {
                uacGuiShowBand(gui, equalizer, i);
            }
        }
    }
}

/**
 * uacGuiEqualizerCancel() - Cancel: write back each band set on the page to
 * what it was when the window opened.
 * @gui: the device window.
 */
void uacGuiEqualizerCancel(struct UacGui *gui)
{
    const struct UacGuiEqualizerPage *page = &gui->ug_EqualizerPage;

    for(ULONG n = 0; n < page->ugq_Count; n++)
    {
        struct UacGuiEqualizer *equalizer = &page->ugq_List[n];

        for(ULONG i = 0; gui->ug_Cache.ugk_Rows[equalizer->uge_Row].ugr_Changed && (i < UAC_EQ_BANDS); i++)
        {
            if(equalizer->uge_Sliders[i] && (equalizer->uge_Values[i] != equalizer->uge_Before[i]))
            {
                uacGuiSetBand(gui, equalizer, i, equalizer->uge_Before[i]);
            }
        }
    }
}

/**
 * uacGuiEqualizerValues() - Collect an equalizer's bands to store: a record
 * per band, uvr_Band naming it (design §14.7).
 * @gui: the device window.
 * @row: the equalizer's row, the user's.
 * @values: where the records go.
 * @room: how many fit.
 *
 * Return: the records written; 0 for an equalizer the page doesn't offer.
 */
ULONG uacGuiEqualizerValues(struct UacGui *gui, const struct UacGuiRow *row, struct UacValue *values, ULONG room)
{
    const struct UacGuiEqualizerPage *page = &gui->ug_EqualizerPage;
    const struct UacControlInfo *info = &row->ugr_Info;
    ULONG index = (ULONG) (row - gui->ug_Cache.ugk_Rows);
    ULONG count = 0;

    for(ULONG n = 0; n < page->ugq_Count; n++)
    {
        const struct UacGuiEqualizer *equalizer = &page->ugq_List[n];

        for(ULONG i = 0; (equalizer->uge_Row == index) && (i < UAC_EQ_BANDS) && (count < room); i++)
        {
            struct UacValue value = { .uvr_Value = equalizer->uge_Values[i], .uvr_Channel = info->uci_Channel,
                                      .uvr_Entity = info->uci_Entity, .uvr_Kind = info->uci_Kind,
                                      .uvr_Band = (UBYTE) (UAC_EQ_FIRST_BAND + i) };

            if(equalizer->uge_Present & (1UL << i))
            {
                values[count++] = value;
            }
        }
    }
    return count;
}

/**
 * uacGuiEqualizerFree() - Give back what uacGuiEqualizerPage() allocated.
 * @gui: the device window, its application disposed of.
 */
void uacGuiEqualizerFree(struct UacGui *gui)
{
    psdFreeVec(gui->ug_EqualizerPage.ugq_List);
    psdFreeVec(gui->ug_EqualizerPage.ugq_Entries);
}
