/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the Playback page and the class defaults
 *----------------------------------------------------------------------------
 * The device window's Playback page (design §14.1): the latency, the highest
 * rate and, for a device with a clock selector, the clock source, chosen by
 * name. The class window's one page offers the first two as every device's
 * defaults, without the device window's "Class default".
 */

#include "gui/uac_gui.h"

static const char LatencyNote[] = UAC_GUI_CENTRE "Latency applies at the next open.";
static const char LatencyAndClockNote[] = UAC_GUI_CENTRE
                                          "Latency applies at the next open, the clock source at the next plug-in.";

/* The latency and highest rate choices: the device window offers the class
   default first, the class window starts at its second entry */
static const char *const LatencyNames[] = { "Class default", "Low", "Normal", "Safe", NULL };
static const char *const RateNames[] = { "Class default", "48 kHz", "96 kHz", "192 kHz", "384 kHz", NULL };
static const ULONG RateValues[] = { 0, 48000, 96000, 192000, 384000 };

/**
 * uacGuiStoredSource() - Give the source the stored setting chose for a
 * clock selector.
 * @gui: the device window.
 * @selector: the selector's ID.
 *
 * Return: the source's ID, 0 for automatic.
 */
static UacEntityId uacGuiStoredSource(const struct UacGui *gui, UacEntityId selector)
{
    for(ULONG i = 0; i < UAC_CLOCK_SETTINGS; i++)
    {
        if(gui->ug_Settings.usg_Clock[i].ucs_Selector == selector)
        {
            return gui->ug_Settings.usg_Clock[i].ucs_Source;
        }
    }
    return 0;
}

/**
 * uacGuiClockActive() - Give the entry a clock selector's cycle starts on:
 * the stored source's pin, else Automatic.
 * @gui: the device window.
 * @info: the selector's row.
 *
 * Return: the entry: 0 automatic, else the pin.
 */
static ULONG uacGuiClockActive(const struct UacGui *gui, const struct UacControlInfo *info)
{
    UacEntityId source = uacGuiStoredSource(gui, info->uci_Entity);

    for(ULONG pin = 0; source && (pin < UAC_INFO_SOURCES); pin++)
    {
        if(info->uci_Sources[pin] == source)
        {
            return pin + 1;
        }
    }
    return 0;
}

/**
 * uacGuiAddClock() - Add a clock selector's choice to the Playback page,
 * labelled with the selector's name: Automatic, then the clock source on
 * each pin, by name (design §14.7).
 * @gui: the device window, a slot left.
 * @index: the selector's row.
 */
static void uacGuiAddClock(struct UacGui *gui, ULONG index)
{
    struct UacGuiPlaybackPage *page = &gui->ug_PlaybackPage;
    const struct UacControlInfo *info = &gui->ug_Cache.ugk_Rows[index].ugr_Info;
    struct UacGuiClock *clock = &page->ugp_Clocks[page->ugp_ClockCount];
    ULONG pins = ((ULONG) info->uci_Max < UAC_INFO_SOURCES) ? (ULONG) info->uci_Max : UAC_INFO_SOURCES;

    clock->ugc_Entries[0] = "Automatic";
    for(ULONG pin = 0; pin < pins; pin++)
    {
        /* each pin by the clock source it chooses (design §14.7) */
        uacGuiName(gui, index, UACNK_PIN, (UacPin) (pin + 1), clock->ugc_Names[pin]);
        clock->ugc_Entries[pin + 1] = clock->ugc_Names[pin];
        clock->ugc_Sources[pin] = info->uci_Sources[pin];
    }
    clock->ugc_Entries[pins + 1] = NULL;
    uacGuiName(gui, index, UACNK_UNIT, 0, clock->ugc_Label);
    clock->ugc_Selector = info->uci_Entity;
    clock->ugc_Cycle = uacGuiCycleOf(gui, clock->ugc_Entries, uacGuiClockActive(gui, info));
    if(clock->ugc_Cycle)
    {
        DoMethod(page->ugp_ClockGroup, OM_ADDMEMBER, (IPTR) Label((IPTR) clock->ugc_Label));
        DoMethod(page->ugp_ClockGroup, OM_ADDMEMBER, (IPTR) clock->ugc_Cycle);
        page->ugp_ClockCount++;
    }
}

/**
 * uacGuiPlaybackPage() - Make the Playback page: latency, highest rate, and
 * the clock sources, which uacGuiPlaybackAdd() adds (design §14.1).
 * @gui: the device window.
 *
 * Return: the page.
 */
Object *uacGuiPlaybackPage(struct UacGui *gui)
{
    struct UacGuiPlaybackPage *page = &gui->ug_PlaybackPage;
    const struct UacDeviceSettings *settings = &gui->ug_Settings;

    page->ugp_Latency = uacGuiCycleOf(gui, LatencyNames, settings->usg_Latency);
    page->ugp_TopRate = uacGuiCycleOf(gui, RateNames,
                                      uacGuiIndex(RateValues, CLS_COUNT(RateValues), settings->usg_TopRate));
    page->ugp_ClockGroup = ColGroup(2), End;
    page->ugp_Note = TextObject, MUIA_Text_Contents, (IPTR) LatencyNote, End;
    return VGroup,
        Child, (IPTR) ColGroup(2),
            Child, (IPTR) Label((IPTR) "Latency"), Child, (IPTR) page->ugp_Latency,
            Child, (IPTR) Label((IPTR) "Highest rate"), Child, (IPTR) page->ugp_TopRate,
            End,
        Child, (IPTR) page->ugp_ClockGroup,
        Child, (IPTR) page->ugp_Note,
        Child, (IPTR) VSpace(0),
        End;
}

/**
 * uacGuiPlaybackAdd() - Offer each clock selector with more than one pin on
 * the Playback page (design §14.1), and name the clock source in the page's
 * note when one is offered.
 * @gui: the device window, its rows listed.
 */
void uacGuiPlaybackAdd(struct UacGui *gui)
{
    struct UacGuiPlaybackPage *page = &gui->ug_PlaybackPage;

    for(ULONG i = 0; (i < gui->ug_Cache.ugk_Count) && (page->ugp_ClockCount < UAC_CLOCK_SETTINGS); i++)
    {
        const struct UacControlInfo *info = &gui->ug_Cache.ugk_Rows[i].ugr_Info;

        if((info->uci_Kind == UACC_CLOCK_SELECTOR) && (info->uci_Max > 1))
        {
            uacGuiAddClock(gui, i);
        }
    }
    if(page->ugp_ClockCount)
    {
        set(page->ugp_Note, MUIA_Text_Contents, (IPTR) LatencyAndClockNote);
    }
}

/**
 * uacGuiClocksTaken() - Read the clock-source choices into the settings:
 * one per offered selector, 0 for automatic.
 * @gui: the device window.
 */
static void uacGuiClocksTaken(struct UacGui *gui)
{
    const struct UacGuiPlaybackPage *page = &gui->ug_PlaybackPage;
    struct UacClockSetting *choices = gui->ug_Settings.usg_Clock;

    memset(choices, 0, sizeof(gui->ug_Settings.usg_Clock));
    for(ULONG i = 0; i < page->ugp_ClockCount; i++)
    {
        const struct UacGuiClock *clock = &page->ugp_Clocks[i];
        ULONG active = uacGuiActive(gui, clock->ugc_Cycle);

        choices[i].ucs_Selector = clock->ugc_Selector;
        choices[i].ucs_Source = active ? clock->ugc_Sources[active - 1] : 0;
    }
}

/**
 * uacGuiPlaybackTaken() - Read the Playback page into the device settings:
 * the latency, the highest rate, the clock sources.
 * @gui: the device window.
 */
void uacGuiPlaybackTaken(struct UacGui *gui)
{
    const struct UacGuiPlaybackPage *page = &gui->ug_PlaybackPage;

    gui->ug_Settings.usg_Latency = (UBYTE) uacGuiActive(gui, page->ugp_Latency);
    gui->ug_Settings.usg_TopRate = RateValues[uacGuiActive(gui, page->ugp_TopRate)];
    uacGuiClocksTaken(gui);
}

/**
 * uacGuiDefaultsPage() - Make the class window's page: every device's
 * latency and highest rate, the choices from the second on.
 * @gui: the class window, its defaults read.
 *
 * Return: the page.
 */
Object *uacGuiDefaultsPage(struct UacGui *gui)
{
    struct UacGuiPlaybackPage *page = &gui->ug_PlaybackPage;
    const struct UacDefaults *defaults = &gui->ug_Defaults;
    ULONG latency = (defaults->udf_Latency > UACL_DEFAULT) ? defaults->udf_Latency - 1U : 0;

    page->ugp_Latency = uacGuiCycleOf(gui, &LatencyNames[1], latency);
    page->ugp_TopRate = uacGuiCycleOf(gui, &RateNames[1],
                                      uacGuiIndex(&RateValues[1], CLS_COUNT(RateValues) - 1, defaults->udf_TopRate));
    return VGroup,
        Child, (IPTR) ColGroup(2),
            Child, (IPTR) Label((IPTR) "Latency"), Child, (IPTR) page->ugp_Latency,
            Child, (IPTR) Label((IPTR) "Highest rate"), Child, (IPTR) page->ugp_TopRate,
            End,
        Child, (IPTR) TextObject,
            MUIA_Text_Contents, (IPTR) UAC_GUI_CENTRE "Every device's, unless its own window says otherwise.",
            End,
        Child, (IPTR) VSpace(0),
        End;
}

/**
 * uacGuiDefaultsTaken() - Read the class window's page into the defaults.
 * @gui: the class window.
 */
void uacGuiDefaultsTaken(struct UacGui *gui)
{
    const struct UacGuiPlaybackPage *page = &gui->ug_PlaybackPage;

    gui->ug_Defaults.udf_Latency = (UBYTE) (uacGuiActive(gui, page->ugp_Latency) + 1);
    gui->ug_Defaults.udf_TopRate = RateValues[uacGuiActive(gui, page->ugp_TopRate) + 1];
}
