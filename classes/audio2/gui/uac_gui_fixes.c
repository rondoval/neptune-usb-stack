/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the Fixes page
 *----------------------------------------------------------------------------
 * The fixes a user can set for a device (design §14.4): a cycle per fix,
 * built in (as the quirk table has it), on or off, and the two pauses. They
 * are device settings, so they apply at the device's next plug-in.
 */

#include "gui/uac_gui.h"
#include "quirks/uac_quirks.h"

/* The fixes the Fixes page offers, in its order (design §14.4) */
static const ULONG FixQuirks[] =
{
    UACQ_PLAYBACK_FIRST, UACQ_PARTNER_SEARCH, UACQ_PREFER_IMPLICIT, UACQ_NEVER_IMPLICIT, UACQ_SYNC_AS_ADAPTIVE,
    UACQ_NO_SELECTOR_WRITE, UACQ_CLOCK_FIXED, UACQ_SLOW_CLOCK, UACQ_NO_RATE_READBACK, UACQ_LEGACY_ORDER,
    UACQ_FULL_RESETUP, UACQ_NEVER_ALT0, UACQ_NO_PITCH, UACQ_IGNORE_CTRL_ERRORS, UACQ_NO_SUSPEND
};

_Static_assert(CLS_COUNT(FixQuirks) == UAC_GUI_FIXES, "a cycle for every fix offered");

static const char *const FixNames[] = { "Built in", "On", "Off", NULL };
static const char *const PauseNames[] = { "Built in", "0 ms", "5 ms", "10 ms", "20 ms", "50 ms", NULL };
static const ULONG PauseValues[] = { UACQ_PAUSE_BUILT_IN, 0, 5, 10, 20, 50 };

/* A fix's cycle entries, in FixNames' order */
enum UacFixChoice : UBYTE
{
    UACF_BUILT_IN,
    UACF_ON,
    UACF_OFF
};

/**
 * uacGuiFixName() - Name a fix as the quirk table does.
 * @quirk: its UACQ_* bit.
 *
 * Return: the name.
 */
static const char *uacGuiFixName(ULONG quirk)
{
    ULONG bit = 0;

    while((bit < UACQ_BITS) && (quirk != (1UL << bit)))
    {
        bit++;
    }
    return uacQuirkName(bit);
}

/**
 * uacGuiFixesPage() - Make the Fixes page: a cycle per fix, which
 * uacGuiFixesAdd() adds, and the two pauses (design §14.4).
 * @gui: the device window, its settings read.
 *
 * Return: the page.
 */
Object *uacGuiFixesPage(struct UacGui *gui)
{
    struct UacGuiFixesPage *page = &gui->ug_FixesPage;
    const struct UacDeviceSettings *settings = &gui->ug_Settings;

    page->ugf_RequestPause = uacGuiCycleOf(gui, PauseNames, uacGuiIndex(PauseValues, CLS_COUNT(PauseValues),
                                                                        settings->usg_RequestPause));
    page->ugf_InterfacePause = uacGuiCycleOf(gui, PauseNames, uacGuiIndex(PauseValues, CLS_COUNT(PauseValues),
                                                                          settings->usg_InterfacePause));
    page->ugf_Group = ColGroup(2), End;
    return VGroup,
        Child, (IPTR) page->ugf_Group,
        Child, (IPTR) ColGroup(2),
            Child, (IPTR) Label((IPTR) "Pause after a request"), Child, (IPTR) page->ugf_RequestPause,
            Child, (IPTR) Label((IPTR) "Pause after an alternate"), Child, (IPTR) page->ugf_InterfacePause,
            End,
        Child, (IPTR) TextObject,
            MUIA_Text_Contents, (IPTR) UAC_GUI_CENTRE "Fixes apply at the next plug-in.",
            End,
        End;
}

/**
 * uacGuiFixesAdd() - Fill the Fixes page: a cycle per fix, as the settings
 * have it.
 * @gui: the device window, its application made.
 */
void uacGuiFixesAdd(struct UacGui *gui)
{
    struct UacGuiFixesPage *page = &gui->ug_FixesPage;

    for(ULONG i = 0; i < CLS_COUNT(FixQuirks); i++)
    {
        ULONG quirk = FixQuirks[i];
        enum UacFixChoice active = (gui->ug_Settings.usg_ForcedOn & quirk) ? UACF_ON
                     : (gui->ug_Settings.usg_ForcedOff & quirk) ? UACF_OFF : UACF_BUILT_IN;

        page->ugf_Cycles[i] = CycleObject, MUIA_CycleChain, 1, MUIA_Cycle_Entries, (IPTR) FixNames,
            MUIA_Cycle_Active, active, End;
        DoMethod(page->ugf_Group, OM_ADDMEMBER, (IPTR) Label((IPTR) uacGuiFixName(quirk)));
        DoMethod(page->ugf_Group, OM_ADDMEMBER, (IPTR) page->ugf_Cycles[i]);
    }
}

/**
 * uacGuiFixesTaken() - Read the Fixes page into the settings: the two masks
 * and the pauses.
 * @gui: the device window.
 */
void uacGuiFixesTaken(struct UacGui *gui)
{
    const struct UacGuiFixesPage *page = &gui->ug_FixesPage;
    struct UacDeviceSettings *settings = &gui->ug_Settings;

    settings->usg_ForcedOn = 0;
    settings->usg_ForcedOff = 0;
    for(ULONG i = 0; i < CLS_COUNT(FixQuirks); i++)
    {
        enum UacFixChoice choice = uacGuiActive(gui, page->ugf_Cycles[i]);

        settings->usg_ForcedOn |= (choice == UACF_ON) ? FixQuirks[i] : 0;
        settings->usg_ForcedOff |= (choice == UACF_OFF) ? FixQuirks[i] : 0;
    }
    settings->usg_RequestPause = (UBYTE) PauseValues[uacGuiActive(gui, page->ugf_RequestPause)];
    settings->usg_InterfacePause = (UBYTE) PauseValues[uacGuiActive(gui, page->ugf_InterfacePause)];
}
