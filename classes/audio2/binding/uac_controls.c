/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the control commands
 *----------------------------------------------------------------------------
 * Ports (design §12.4, §14.5). See uac_controls.h.
 */

#include <string.h>

#include "binding/uac_controls.h"
#include "common/cls_bits.h"
#include "common/cls_strbuf.h"
#include "model/uac_kinds.h"
#include "model/uac_error.h"
#include "model/uac_names.h"

/**
 * uacControlsShown() - Tell whether a row is one the window shows: a gadget's
 * on the Controls page, a status kind's on the Status page (design §14.5,
 * §14.6).
 * @binding: the binding.
 * @row: the row.
 *
 * Return: TRUE if it is.
 */
static BOOL uacControlsShown(const struct UacBinding *binding, ULONG row)
{
    const struct UacKind *kind = uacKind(binding->ub_Function->uf_Controls[row].uct_Kind);

    return (kind->uk_Widget != UACW_NONE) || (kind->uk_Flags & UACKF_STATUS);
}

/**
 * uacControlsPins() - Give a selector's row its pins, from 1, and the source
 * on each, for the window's choice.
 * @binding: the binding.
 * @id: the selector.
 * @info: its row; uci_Min, uci_Max and uci_Sources set.
 */
static void uacControlsPins(const struct UacBinding *binding, UacEntityId id, struct UacControlInfo *info)
{
    const struct UacEntity *entity = uacFindEntity(binding->ub_Function, id);
    ULONG count = entity ? entity->ue_SourceCount : 1;

    info->uci_Min = 1;
    info->uci_Max = (LONG) count;
    if(entity)
    {
        memcpy(info->uci_Sources, entity->ue_Sources,
               ((count < UAC_INFO_SOURCES) ? count : UAC_INFO_SOURCES) * sizeof(UacEntityId));
    }
}

/**
 * uacControlsReading() - Give a row's value as the window reads it beside
 * its slider (design §14.5, §14.7): the class converts, as only it knows the
 * row's scale (the quirk set's fixes, a 1/4 dB kind).
 * @cache: the cache.
 * @row: the row.
 *
 * Return: a level's value in 1/256 dB, a delay's in µs; 0 for the other
 * kinds, and for a graphic equalizer, whose bands have their own readings
 * (UACCMD_CTRL_BANDS).
 */
static LONG uacControlsReading(const struct UacControlCache *cache, ULONG row)
{
    UBYTE flags = uacKind(cache->ucc_Function->uf_Controls[row].uct_Kind)->uk_Flags;
    LONG value = cache->ucc_Rows[row].ucr_Value;

    if(uacControlEqualizer(cache, row))
    {
        return 0;
    }
    if(flags & UACKF_DB)
    {
        return uacControlToDb(&cache->ucc_Rows[row], value);
    }
    return (flags & UACKF_DELAY) ? uacControlToMicros(value) : 0;
}

/**
 * uacControlsInfo() - Copy a row as the window sees it.
 * @binding: the binding.
 * @row: the row.
 * @info: filled.
 */
static void uacControlsInfo(const struct UacBinding *binding, ULONG row, struct UacControlInfo *info)
{
    const struct UacControl *control = &binding->ub_Function->uf_Controls[row];
    const struct UacControlRow *state = &binding->ub_Controls.ucc_Rows[row];

    memset(info, 0, sizeof(*info));
    info->uci_Value = state->ucr_Value;
    info->uci_Min = state->ucr_Min;
    info->uci_Max = state->ucr_Max;
    info->uci_Res = state->ucr_Res;
    info->uci_Reading = uacControlsReading(&binding->ub_Controls, row);
    info->uci_Sequence = state->ucr_Sequence;
    info->uci_Channel = control->uct_Channel;
    info->uci_Flags = state->ucr_Flags;
    info->uci_Entity = control->uct_Entity;
    info->uci_Kind = control->uct_Kind;
    info->uci_Access = control->uct_Access;
    info->uci_Owner = state->ucr_Owner;
    info->uci_UserSet = binding->ub_UserSet && clsBitTest(binding->ub_UserSet, row);
    if(((control->uct_Kind == UACC_SELECTOR) || (control->uct_Kind == UACC_CLOCK_SELECTOR)) &&
       !(state->ucr_Flags & UACRF_RANGE))
    {
        uacControlsPins(binding, control->uct_Entity, info);
    }
}

/**
 * uacCommandList() - UACCMD_CTRL_LIST (design §14.5): rows from the first
 * asked for, as many as fit; what the cache doesn't know yet of a row the
 * window shows is read first (design §12.1).
 * @binding: the binding.
 * @command: the command; the count and the cache's sequence are replied.
 *
 * Return: 0.
 */
LONG uacCommandList(struct UacBinding *binding, struct UacCommand *command)
{
    struct UacListArguments *arguments = &command->ucd_Arguments.ucd_List;
    struct UacControlCache *cache = &binding->ub_Controls;

    for(ULONG i = 0; i < arguments->ula_Room; i++)
    {
        ULONG row = arguments->ula_First + i;

        if(row >= cache->ucc_Count)
        {
            break;
        }
        if(!uacControlKnown(cache, row) && uacControlsShown(binding, row))
        {
            uacControlFirstRead(cache, row);
        }
        uacControlsInfo(binding, row, &arguments->ula_Rows[i]);
    }
    arguments->ula_Count = cache->ucc_Count;
    arguments->ula_Sequence = cache->ucc_Sequence;
    return 0;
}

/**
 * uacControlsHeld() - Give what the cache holds of a row, or of one band of
 * its graphic equalizer, for a CTRL_SET's reply.
 * @cache: the cache.
 * @arguments: the CTRL_SET's: its row and band; the value and its reading
 *             are replied.
 */
static void uacControlsHeld(const struct UacControlCache *cache, struct UacSetArguments *arguments)
{
    const struct UacControlRow *state = &cache->ucc_Rows[arguments->usa_Row];
    const struct UacEqualizer *equalizer = uacControlEqualizer(cache, arguments->usa_Row);
    ULONG index = arguments->usa_Band - UAC_EQ_FIRST_BAND;
    BOOL band = arguments->usa_Band && equalizer && (index < UAC_EQ_BANDS);

    arguments->usa_Value = band ? equalizer->ueq_Bands[index] : state->ucr_Value;
    arguments->usa_Reading = band ? uacControlToDb(state, arguments->usa_Value)
                                  : uacControlsReading(cache, arguments->usa_Row);
}

/**
 * uacCommandSet() - UACCMD_CTRL_SET (design §14.5): write a user-owned row,
 * or one band of its graphic equalizer (design §14.7), and mark it the
 * user's (ub_UserSet); the rows AHI, the class or nobody owns are refused.
 * @binding: the binding.
 * @command: the command; the value the cache then holds, and its reading,
 *           are replied, also for a row refused, so the window can show it
 *           again.
 *
 * Return: 0, UACERR_NO_ROW, UACERR_NOT_OWNER, or UACERR_CONTROL when the
 * device refused the request, or the row can't take it (a band it doesn't
 * have).
 */
LONG uacCommandSet(struct UacBinding *binding, struct UacCommand *command)
{
    struct UacSetArguments *arguments = &command->ucd_Arguments.ucd_Set;
    struct UacControlCache *cache = &binding->ub_Controls;
    ULONG row = arguments->usa_Row;

    if(row >= cache->ucc_Count)
    {
        return UACERR_NO_ROW;
    }
    LONG error = UACERR_NOT_OWNER;

    if(cache->ucc_Rows[row].ucr_Owner == UACN_USER)
    {
        LONG failed = arguments->usa_Band ? uacControlSetBand(cache, row, arguments->usa_Band, arguments->usa_Value)
                                          : uacControlSet(cache, row, arguments->usa_Value);

        error = failed ? UACERR_CONTROL : 0;
    }
    if(!error)
    {
        clsBitSet(binding->ub_UserSet, row);
    }
    uacControlsHeld(cache, arguments);
    return error;
}

/**
 * uacCommandBands() - UACCMD_CTRL_BANDS (design §14.7): a graphic
 * equalizer's bands, each with its reading in dB; a row not read yet is
 * read first.
 * @binding: the binding.
 * @command: the command; the bands present are replied, and the sender's
 *           table filled for them.
 *
 * Return: 0, or UACERR_NO_ROW for a row that is no graphic equalizer.
 */
LONG uacCommandBands(struct UacBinding *binding, struct UacCommand *command)
{
    struct UacBandsArguments *arguments = &command->ucd_Arguments.ucd_Bands;
    struct UacControlCache *cache = &binding->ub_Controls;
    ULONG row = arguments->uba_Row;
    const struct UacEqualizer *equalizer = (row < cache->ucc_Count) ? uacControlEqualizer(cache, row) : NULL;

    if(!equalizer)
    {
        return UACERR_NO_ROW;
    }
    if(!uacControlKnown(cache, row))
    {
        uacControlFirstRead(cache, row);
    }
    const struct UacControlRow *state = &cache->ucc_Rows[row];

    arguments->uba_Present = (ULONG) state->ucr_Value;
    for(ULONG i = 0; i < UAC_EQ_BANDS; i++)
    {
        if(arguments->uba_Present & (1UL << i))
        {
            arguments->uba_Bands[i].ubi_Value = equalizer->ueq_Bands[i];
            arguments->uba_Bands[i].ubi_Reading = uacControlToDb(state, equalizer->ueq_Bands[i]);
        }
    }
    return 0;
}

/**
 * uacBindingWaited() - Tell whether a CTRL_WAIT can be answered: a control
 * row changed since the window last listed the rows (design §14.5).
 * @binding: the binding.
 * @command: the CTRL_WAIT; when it is due, its uwa_Sequence and result are
 *           set.
 *
 * The Controls page keeps one CTRL_WAIT with the binding task, so it learns
 * of a change (AHI's volume, a knob turned on the device, a resume) without
 * asking for the rows over and over. The control cache counts every change
 * of a row in ucc_Sequence; the window sends the count it last showed
 * (uwa_Seen). While the two are equal the wait is kept. The glue asks again
 * each time the task has served commands, status messages, AHI's controls,
 * the poll or a resume (uacUnitWake()), and replies the wait once they
 * differ. The window then lists the rows again, redraws those that changed
 * and sends a new wait.
 *
 * Return: TRUE when it is to be replied now; FALSE to keep it.
 */
BOOL uacBindingWaited(const struct UacBinding *binding, struct UacCommand *command)
{
    struct UacWaitArguments *arguments = &command->ucd_Arguments.ucd_Wait;

    if(binding->ub_Controls.ucc_Sequence == arguments->uwa_Seen)
    {
        return FALSE;
    }
    arguments->uwa_Sequence = binding->ub_Controls.ucc_Sequence;
    command->ucd_Result = 0;
    return TRUE;
}

/**
 * uacCommandWait() - UACCMD_CTRL_WAIT: answered at once when a row changed
 * since the window last listed the rows, else kept until one does
 * (uacBindingWaited()).
 * @binding: the binding.
 * @command: the command.
 *
 * Return: 0 with the sequence replied; or UACCMD_KEPT, and the glue holds
 * the message on its kept list (uu_Kept) to reply later.
 */
LONG uacCommandWait(struct UacBinding *binding, struct UacCommand *command)
{
    return uacBindingWaited(binding, command) ? 0 : UACCMD_KEPT;
}

/**
 * uacCommandName() - UACCMD_CTRL_NAME (design §14.7): name a row's unit, its
 * place in the unit, its label, or one of a selector row's pins, into the
 * sender's buffer. The window asks once per row it shows, at open: names don't
 * change while bound.
 * @binding: the binding.
 * @command: the command.
 *
 * Return: 0, or UACERR_NO_ROW for a row the cache doesn't have.
 */
LONG uacCommandName(struct UacBinding *binding, struct UacCommand *command)
{
    const struct UacNameArguments *arguments = &command->ucd_Arguments.ucd_Name;
    const struct UacFunction *function = binding->ub_Function;
    struct ClsStrBuf strbuf;

    if(arguments->una_Row >= binding->ub_Controls.ucc_Count)
    {
        return UACERR_NO_ROW;
    }
    const struct UacControl *control = &function->uf_Controls[arguments->una_Row];

    clsStrBufBegin(&strbuf, arguments->una_Buffer, arguments->una_Size);
    switch(arguments->una_Kind)
    {
        case UACNK_UNIT:
            uacNameEntity(function, control->uct_Entity, &strbuf);
            break;

        case UACNK_PLACE:
            uacNamePlace(function, control, &strbuf);
            break;

        case UACNK_LABEL:
            uacNameLabel(function, control, &strbuf);
            break;

        default:
            uacNamePin(function, control->uct_Entity, arguments->una_Pin, &strbuf);
            break;
    }
    return 0;
}

/**
 * uacStatusControl() - A cached control's CUR changed, or a connector did
 * (design §12.4, §12.5): its rows are read again, which moves the cache's
 * sequence for a waiting window. An event that names an entity and no
 * control reads only the entity's rows AHI or the class owns, and marks the
 * others not read: a waiting window lists again, and that reads what it
 * shows.
 * @binding: the binding.
 * @event: the event.
 */
void uacStatusControl(struct UacBinding *binding, const struct UacEvent *event)
{
    if(event->uev_Address.uad_Kind == UACC_NONE)
    {
        uacControlMarkStale(&binding->ub_Controls, event->uev_Address.uad_Entity);
        return;
    }
    uacControlReadNamed(&binding->ub_Controls, event->uev_Address.uad_Entity, event->uev_Address.uad_Kind,
                        event->uev_Address.uad_Channel);
}

/**
 * uacControlsApplyValue() - Write one stored value, a control's or one band
 * of a graphic equalizer's (uvr_Band), if its control is still the user's,
 * count what became of it, and mark the row the user's (ub_UserSet).
 * @binding: the binding.
 * @value: the stored value.
 */
static void uacControlsApplyValue(struct UacBinding *binding, const struct UacValue *value)
{
    const struct UacFunction *function = binding->ub_Function;
    const struct UacControl *control = uacFindControl(function, value->uvr_Entity, value->uvr_Kind,
                                                      value->uvr_Channel);
    ULONG row = control ? (ULONG) (control - function->uf_Controls) : 0;

    if(!control || (binding->ub_Controls.ucc_Rows[row].ucr_Owner != UACN_USER))
    {
        binding->ub_Values.uvc_Skipped++;
        return;
    }
    LONG failed = value->uvr_Band ? uacControlSetBand(&binding->ub_Controls, row, value->uvr_Band, value->uvr_Value)
                                  : uacControlSet(&binding->ub_Controls, row, value->uvr_Value);

    if(failed)
    {
        binding->ub_Values.uvc_Failed++;
        return;
    }
    /* the user's, also when the device held it already and nothing was sent */
    clsBitSet(binding->ub_UserSet, row);
    binding->ub_Values.uvc_Applied++;
}

/**
 * uacControlsApplyValues() - Apply the stored values of switches, or of the
 * other kinds.
 * @binding: the binding.
 * @switches: TRUE for the switches' values, FALSE for the others'.
 */
static void uacControlsApplyValues(struct UacBinding *binding, BOOL switches)
{
    const struct UacValue *values = binding->ub_Request.ubr_Values;

    for(ULONG i = 0; i < binding->ub_Request.ubr_ValueCount; i++)
    {
        BOOL isSwitch = (uacKind(values[i].uvr_Kind)->uk_Flags & UACKF_SWITCH) ? TRUE : FALSE;

        if(isSwitch == switches)
        {
            uacControlsApplyValue(binding, &values[i]);
        }
    }
}

/**
 * uacBindValues() - Apply the user's stored control values (a bind step;
 * design §14.5): switches first - AGC, pad, phantom power - then the rest, so
 * a level a switch would make inert is written after it. A value whose
 * control is gone (new firmware) or no longer the user's is skipped and
 * counted.
 * @context: the binding, its control cache built.
 *
 * Return: 0.
 */
LONG uacBindValues(APTR context)
{
    struct UacBinding *binding = context;

    uacControlsApplyValues(binding, TRUE);
    uacControlsApplyValues(binding, FALSE);
    return 0;
}
