/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: AHI's controls on the device
 *----------------------------------------------------------------------------
 * Ports (design §11.5, §12.3). See uac_apply.h.
 *
 * AHI's HardwareControl only stores a value in the open pair and signals the
 * binding task (uac_ahi.c), as it may come from an interrupt. The task then
 * puts each new value on the device here (uacApplyPending()), through the
 * control cache: a level as dB on the controls the port map listed for it, an
 * output choice through the route table or the branch mutes, an input choice
 * through a selector pin or the channels the capture records.
 *
 * A control the port map bound is a unit's row: its master (channel 0),
 * which acts on every channel; or, on a unit without a master, channel 1's,
 * which stands for every channel, each written the same (uacSetUnit()).
 */

#include <string.h>

#include "binding/uac_apply.h"
#include "common/cls_bits.h"
#include "common/cls_count.h"
#include "common/cls_memory.h"
#include "binding/uac_controls.h"
#include "control/uac_db.h"
#include "engine/uac_convert.h"
#include "model/uac_kinds.h"


/* Which of the port map's levels each of AHI's level controls drives */
static const enum UacLevelKind LevelOf[] =
{
    [UAHC_OUTPUT_VOLUME] = UACH_OUTPUT,
    [UAHC_INPUT_GAIN] = UACH_INPUT,
    [UAHC_MONITOR_VOLUME] = UACH_MONITOR,
};


/**
 * uacRowValue() - Give the raw value a row takes for a value in dB.
 * @binding: the binding.
 * @row: the row.
 * @value: 1/256 dB for a kind in dB, which the row converts by its own
 *         scale; else the raw value, such as a mute's switch, as it is.
 *
 * Return: the raw value.
 */
static LONG uacRowValue(const struct UacBinding *binding, ULONG row, LONG value)
{
    enum UacControlKind kind = binding->ub_Function->uf_Controls[row].uct_Kind;

    return (uacKind(kind)->uk_Flags & UACKF_DB) ? uacControlFromDb(&binding->ub_Controls.ucc_Rows[row], value)
                                               : value;
}

/**
 * uacSetChannels() - Write a value to each channel of a unit's control, its
 * master left out: the rows of the same entity and kind on channels from 1,
 * but those nobody may write (read-only or left alone) and those @keep marks.
 * @binding: the binding.
 * @row: one of the unit's rows of that kind.
 * @value: what uacRowValue() takes.
 * @keep: read only: a bit per control row to leave as it is; NULL: none.
 *
 * Nothing links a row to the unit's other channels, so they are picked out
 * of the entity's own rows, which lie together in the control table
 * (ue_FirstControl, ue_ControlCount); the entity's other kinds sit between
 * them: channel 1's mute, its volume, channel 2's mute, and so on.
 */
static void uacSetChannels(struct UacBinding *binding, ULONG row, LONG value, const UBYTE *keep)
{
    const struct UacFunction *function = binding->ub_Function;
    const struct UacControl *bound = &function->uf_Controls[row];
    const struct UacEntity *unit = uacFindEntity(function, bound->uct_Entity);
    const struct UacControlRow *rows = binding->ub_Controls.ucc_Rows;
    ULONG end = unit->ue_FirstControl + unit->ue_ControlCount;

    for(ULONG i = unit->ue_FirstControl; i < end; i++)
    {
        const struct UacControl *control = &function->uf_Controls[i];
        BOOL channel = (control->uct_Kind == bound->uct_Kind) && !uacIsMaster(control);

        if(channel && (rows[i].ucr_Owner != UACN_NOBODY) && !(keep && clsBitTest(keep, i)))
        {
            uacControlSet(&binding->ub_Controls, i, uacRowValue(binding, i, value));
        }
    }
}

/**
 * uacSetUnit() - Write a value to a unit's control, as a level, a mute or a
 * branch drives it (design §7.3).
 * @binding: the binding.
 * @row: the row the port map bound: a master's, or on a unit without one
 *       channel 1's.
 * @value: what uacRowValue() takes.
 *
 * A master's row is written alone: the master acts on every channel. A
 * channel's row stands for every channel of its unit, and each is written.
 */
static void uacSetUnit(struct UacBinding *binding, ULONG row, LONG value)
{
    if(uacIsMaster(&binding->ub_Function->uf_Controls[row]))
    {
        uacControlSet(&binding->ub_Controls, row, uacRowValue(binding, row, value));
        return;
    }
    uacSetChannels(binding, row, value, NULL);
}

/**
 * uacLevelControls() - Give the controls one of AHI's levels is written to
 * (design §7.3).
 * @binding: the binding.
 * @level: the level binding.
 *
 * The port map listed them at bind: the one volume or input gain the whole
 * level passes (UACLT_CONTROL); or, when no volume feeds every output, each
 * output's own volume, all written at once so the level holds whichever
 * output AHI chooses (UACLT_OWN_VOLUMES); or none, for a level with nothing
 * to go on or on software volume. Every write puts the same dB on each, so
 * the first holds the level's value.
 *
 * Return: the first of the level's ulv_ControlCount rows, each row + 1.
 */
static const UacRowRef *uacLevelControls(const struct UacBinding *binding, const struct UacLevel *level)
{
    return &binding->ub_Map->upm_LevelControls[level->ulv_FirstControl];
}

/**
 * uacWidenRange() - Take one control's dB range into a level's range.
 * @range: the level's range: unknown (ulr_Known FALSE) until the first
 *         control's is taken in.
 * @min: the control's lowest setting, 1/256 dB.
 * @max: its highest, 1/256 dB.
 *
 * The first control's range is taken as it is; each later one widens it to
 * the lowest minimum and the highest maximum so far.
 */
static void uacWidenRange(struct UacLevelRange *range, LONG min, LONG max)
{
    range->ulr_Min = (range->ulr_Known && (range->ulr_Min < min)) ? range->ulr_Min : min;
    range->ulr_Max = (range->ulr_Known && (range->ulr_Max > max)) ? range->ulr_Max : max;
    range->ulr_Known = TRUE;
}

/**
 * uacLevelRanges() - Give the dB range of each of a mode's levels, which
 * AHI's slider attributes are answered from (design §11.4).
 * @binding: the binding, bound.
 * @mode: the mode's index in the port map.
 * @ranges: UACH_LEVELS of them, by UACH_*, filled: each level's range, or
 *          unknown (ulr_Known FALSE) when the level has no control or none
 *          of its controls' ranges is known.
 *
 * The ranges are the control cache's, read with each control's RANGE request
 * at bind (design §12.1). A level on one control takes that control's range. A
 * level on the outputs' own volumes takes their union, so AHI's slider reaches
 * every output's whole range; past its own limit, an output stays at it.
 *
 * The AHI front end calls this for each GetAttr query (uacAhiGetAttr()).
 */
void uacLevelRanges(const struct UacBinding *binding, ULONG mode, struct UacLevelRange *ranges)
{
    const struct UacPair *pair = &binding->ub_Map->upm_Pairs[binding->ub_Map->upm_Modes[mode].umd_Pair];
    const struct UacControlRow *rows = binding->ub_Controls.ucc_Rows;

    memset(ranges, 0, UACH_LEVELS * sizeof(*ranges));
    for(ULONG which = 0; rows && (which < UACH_LEVELS); which++)
    {
        const struct UacLevel *level = &pair->upr_Levels[which];
        const UacRowRef *controls = uacLevelControls(binding, level);

        for(ULONG i = 0; i < level->ulv_ControlCount; i++)
        {
            LONG min = 0;
            LONG max = 0;

            /* passed over: a range not known, or not in dB */
            if(uacControlDbRange(&rows[UAC_INDEX(controls[i])], &min, &max))
            {
                uacWidenRange(&ranges[which], min, max);
            }
        }
    }
}

/**
 * uacApplyLevel() - Put one of AHI's levels on the device (design §11.5).
 * @binding: the binding.
 * @open: the open pair.
 * @level: the port map's level binding.
 * @factor: AHI's level, a linear factor in 16.16: UAC_FIXED_ONE is 1.0, or
 *          0 dB; 0 is silence.
 *
 * Each control the level is written to (uacLevelControls()) gets the factor
 * in dB. The level's mute, when it has one, is set at 0 and cleared at any
 * other level. With software volume there is no control to write: the
 * converter multiplies the samples by the factor instead.
 */
static void uacApplyLevel(struct UacBinding *binding, struct UacOpenPair *open, const struct UacLevel *level,
                          LONG factor)
{
    const UacRowRef *controls = uacLevelControls(binding, level);
    LONG db = (factor > 0) ? uacFixedToDb(factor) : UAC_DB_SILENT;   /* AHI's 0 is -infinity dB */

    if(level->ulv_Target == UACLT_SOFTWARE)
    {
        /* at most 1.0, the top of the range AHI was given for it (uacSliderEnd()) */
        open->uop_Play.upb_ConvertSetup.ucv_Gain = (ULONG) ((factor < UAC_FIXED_ONE) ? factor : UAC_FIXED_ONE);
    }
    for(ULONG i = 0; i < level->ulv_ControlCount; i++)
    {
        uacSetUnit(binding, UAC_INDEX(controls[i]), db);
    }
    /* AHI's 0 mutes, any other level unmutes */
    if(level->ulv_Mute)
    {
        uacSetUnit(binding, UAC_INDEX(level->ulv_Mute), (factor > 0) ? 0 : 1);
    }
}

/**
 * uacSwitchBranches() - Switch the branch mutes of a pair's outputs: the
 * chosen one on, the others off; every one on for "All".
 * @binding: the binding.
 * @pair: the pair in the port map.
 * @chosen: the output's index among the pair's.
 */
static void uacSwitchBranches(struct UacBinding *binding, const struct UacPair *pair, ULONG chosen)
{
    const struct UacPort *ports = &binding->ub_Map->upm_Ports[pair->upr_FirstOutput];
    BOOL every = ports[chosen].upt_Kind == UAPK_ALL;

    for(ULONG i = 0; i < pair->upr_OutputCount; i++)
    {
        if(ports[i].upt_Mute)
        {
            uacSetUnit(binding, UAC_INDEX(ports[i].upt_Mute), (every || (i == chosen)) ? 0 : 1);
        }
    }
}

/**
 * uacApplyOutput() - Put AHI's output choice on a stereo mode (design
 * §11.5): a channel pair or "All" through the route table, which the mix
 * context reads each pass; a terminal through the branch mutes.
 * @binding: the binding.
 * @open: the open pair.
 * @pair: its pair in the port map.
 * @chosen: the output's index among the pair's; one out of range is passed
 *          over.
 */
static void uacApplyOutput(struct UacBinding *binding, struct UacOpenPair *open, const struct UacPair *pair,
                           ULONG chosen)
{
    if((chosen >= pair->upr_OutputCount) || (open->uop_Request.uor_Slots != UAC_STEREO_SLOTS))
    {
        return;
    }
    const struct UacPort *port = &binding->ub_Map->upm_Ports[pair->upr_FirstOutput + chosen];
    ULONG channels = open->uop_Plan.upl_Alt->ua_Format.ufo_Channels;

    if(port->upt_Kind == UAPK_PAIR)
    {
        uacRoutePair(open->uop_Route, channels, port->upt_Channel);
    }
    else if(port->upt_Kind == UAPK_ALL)
    {
        uacRouteAll(open->uop_Route, channels);
    }
    uacSwitchBranches(binding, pair, chosen);
}

/**
 * uacRecordChannels() - Record the channels an input names (design §9.8): a
 * pair its two, a channel as mono on both sides; the capture's word holds
 * both offsets, so the mix context takes them at a block boundary.
 * @open: the open pair.
 * @port: the input.
 */
static void uacRecordChannels(struct UacOpenPair *open, const struct UacPort *port)
{
    const struct UacAlt *alt = open->uop_Capture.usa_Alt;
    ULONG channels = alt ? alt->ua_Format.ufo_Channels : 0;
    ULONG left = port->upt_Channel;
    ULONG right = ((port->upt_Kind == UAPK_PAIR) && (left + 1 < channels)) ? left + 1 : left;

    if(!open->uop_Play.upb_Capture.ucp_Ring || (left >= channels) ||
       ((port->upt_Kind != UAPK_PAIR) && (port->upt_Kind != UAPK_CHANNEL)))
    {
        return;
    }
    open->uop_Play.upb_Capture.ucp_Channels = UAC_CHANNELS(left * alt->ua_Format.ufo_Subslot,
                                                           right * alt->ua_Format.ufo_Subslot);
}

/**
 * uacSetSelector() - Put a selector on the pin an input names.
 * @binding: the binding.
 * @port: the input, a pin.
 */
static void uacSetSelector(struct UacBinding *binding, const struct UacPort *port)
{
    const struct UacFunction *function = binding->ub_Function;
    const struct UacControl *selector = uacFindControl(function, port->upt_Entity, UACC_SELECTOR, 0);

    if(selector)
    {
        uacControlSet(&binding->ub_Controls, (ULONG) (selector - function->uf_Controls), port->upt_Pin);
    }
}

/**
 * uacApplyInput() - Put AHI's input choice in force: a selector pin is a
 * request to the device; a pair or a channel is what the capture records.
 * @binding: the binding.
 * @index: the open pair's index.
 * @chosen: the input's index among the pair's; one out of range is passed
 *          over.
 */
static void uacApplyInput(struct UacBinding *binding, ULONG index, ULONG chosen)
{
    const struct UacPair *pair = &binding->ub_Map->upm_Pairs[index];

    if(chosen >= pair->upr_InputCount)
    {
        return;
    }
    const struct UacPort *port = &binding->ub_Map->upm_Ports[pair->upr_FirstInput + chosen];

    if(port->upt_Kind == UAPK_PIN)
    {
        uacSetSelector(binding, port);
        return;
    }
    uacRecordChannels(binding->ub_Pairs[index], port);
}

/**
 * uacApplyControl() - Put one of AHI's five values on the device.
 * @binding: the binding.
 * @index: the open pair's index.
 * @which: UAHC_*.
 * @value: the value.
 */
static void uacApplyControl(struct UacBinding *binding, ULONG index, enum UacAhiControl which, LONG value)
{
    struct UacOpenPair *open = binding->ub_Pairs[index];
    const struct UacPair *pair = &binding->ub_Map->upm_Pairs[index];

    if(which < CLS_COUNT(LevelOf))
    {
        uacApplyLevel(binding, open, &pair->upr_Levels[LevelOf[which]], value);
    }
    else if(which == UAHC_OUTPUT)
    {
        uacApplyOutput(binding, open, pair, (ULONG) value);
    }
    else
    {
        uacApplyInput(binding, index, (ULONG) value);
    }
}

/**
 * uacApplyPending() - Apply every value AHI set on an open pair since the
 * task last looked (design §12.3), each once; none once the binding is
 * dying: its device is let go.
 * @binding: the binding.
 */
void uacApplyPending(struct UacBinding *binding)
{
    for(ULONG i = 0; (binding->ub_State == UACB_READY) && (i < UAC_MAX_PAIRS); i++)
    {
        struct UacOpenPair *open = binding->ub_Pairs[i];

        for(enum UacAhiControl which = 0; open && (which < UAHC_CONTROLS); which++)
        {
            struct UacPairControls *controls = &open->uop_Controls;
            ULONG asked = controls->ucw_Asked[which];

            if(asked != controls->ucw_Applied[which])
            {
                CLS_ORDER();
                controls->ucw_Applied[which] = asked;
                uacApplyControl(binding, i, which, controls->ucw_Value[which]);
            }
        }
    }
}

/**
 * uacReadLevel() - Read back one of AHI's levels as the device has it now.
 * @binding: the binding.
 * @level: the level binding.
 *
 * At open this is what AHI's queries of the level answer until AHI sets it
 * (design §12.3). The level's first control holds its value
 * (uacLevelControls()).
 *
 * Return: the level as AHI's linear factor, 16.16 (UAC_FIXED_ONE is 0 dB):
 * 0 when its mute is set; UAC_FIXED_ONE for a level with no control
 * (software volume, nothing bound) or no control cache.
 */
static LONG uacReadLevel(const struct UacBinding *binding, const struct UacLevel *level)
{
    const struct UacControlRow *rows = binding->ub_Controls.ucc_Rows;

    if(!level->ulv_ControlCount || !rows)
    {
        return UAC_FIXED_ONE;
    }
    if(level->ulv_Mute && rows[UAC_INDEX(level->ulv_Mute)].ucr_Value)
    {
        return 0;
    }
    const struct UacControlRow *first = &rows[UAC_INDEX(uacLevelControls(binding, level)[0])];

    return uacDbToFixed(uacControlToDb(first, first->ucr_Value));
}

/**
 * uacResetTrims() - Put the channel volumes under a level's master volumes
 * at 0 dB, but those the user set (design §12.3).
 * @binding: the binding.
 * @level: the level binding.
 *
 * Where AHI's level goes on a master volume, the channel volumes under it
 * are the user's trims, balance for one. At open, a trim the user didn't set
 * goes to 0 dB, so the level is not applied twice (the old class's rule). One
 * the user set, stored or on the Controls page, keeps its value
 * (ub_UserSet). A level on a unit without a master has no trims: it goes on
 * the channels itself.
 */
static void uacResetTrims(struct UacBinding *binding, const struct UacLevel *level)
{
    const UacRowRef *controls = uacLevelControls(binding, level);

    for(ULONG i = 0; i < level->ulv_ControlCount; i++)
    {
        ULONG row = UAC_INDEX(controls[i]);

        /* channel 1's row: the unit has no master, its channels carry the level itself, so it has no trims */
        if(!uacIsMaster(&binding->ub_Function->uf_Controls[row]))
        {
            continue;
        }
        /* a master: the channel volumes under it are the trims, to 0 dB */
        uacSetChannels(binding, row, 0, binding->ub_UserSet);
    }
}

/**
 * uacSetSoftwareVolume() - Give a pair whose output has no volume to bind
 * the converter with a gain (design §9.8, §11.5), at 1.0 until AHI sets it.
 * @open: the open pair, not started.
 */
static void uacSetSoftwareVolume(struct UacOpenPair *open)
{
    const struct UacFormat *format = &open->uop_Plan.upl_Alt->ua_Format;

    open->uop_Play.upb_Convert = uacPlayConverter(open->uop_Request.uor_SampleBits, format->ufo_Subslot, TRUE);
    open->uop_Play.upb_ConvertSetup.ucv_Gain = UAC_FIXED_ONE;
}

/**
 * uacApplyOpen() - Set an open pair's controls up (design §12.3): the ranges
 * whose read failed asked for again (design §12.1), the task to signal, the
 * values in force as what AHI's queries answer, the shared mute cleared, the
 * trims the user didn't set at 0 dB (uacResetTrims()), and the gain
 * converter for software volume.
 * @binding: the binding.
 * @pair: the open pair's index.
 */
void uacApplyOpen(struct UacBinding *binding, ULONG pair)
{
    struct UacOpenPair *open = binding->ub_Pairs[pair];
    const struct UacPair *mapped = &binding->ub_Map->upm_Pairs[pair];
    struct UacPairControls *controls = &open->uop_Controls;
    const struct UacLevel *output = &mapped->upr_Levels[UACH_OUTPUT];

    memset(controls, 0, sizeof(*controls));
    controls->ucw_Task = binding->ub_Request.ubr_Task;
    controls->ucw_Signal = binding->ub_Request.ubr_ControlSignal;
    uacControlRetryRanges(&binding->ub_Controls);
    if(output->ulv_Target == UACLT_SOFTWARE)
    {
        uacSetSoftwareVolume(open);
    }
    if(output->ulv_Mute)
    {
        uacSetUnit(binding, UAC_INDEX(output->ulv_Mute), 0);
    }
    for(ULONG which = 0; which < CLS_COUNT(LevelOf); which++)
    {
        const struct UacLevel *level = &mapped->upr_Levels[LevelOf[which]];

        uacResetTrims(binding, level);
        controls->ucw_Value[which] = uacReadLevel(binding, level);
    }
}
