/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the port map's outputs, inputs and levels
 *----------------------------------------------------------------------------
 * Pure (design §7.3, §11.5): the output and input choices AHI offers, and
 * the controls its output volume, input gain and monitor volume drive.
 */

#include "stream/uac_plan.h"
#include "portmap/uac_portmap_internal.h"

/**
 * uacAddPort() - Add an output or input choice.
 * @build: the pass.
 * @kind: a UAPK_* kind.
 * @entity: the terminal, the selector, or for channel choices the stream's
 *          terminal.
 * @channel: a channel choice's first channel, from 0; 0 for the others (a
 *           pin's number is set by uacAddPinPorts()).
 *
 * Return: the port's index.
 */
static UacPortIndex uacAddPort(struct UacMapBuild *build, enum UacPortKind kind, UacEntityId entity, UBYTE channel)
{
    if(build->umb_Map)
    {
        struct UacPort port = { .upt_Kind = kind, .upt_Entity = entity, .upt_Channel = channel,
                                .upt_Terminal = entity };

        build->umb_Map->upm_Ports[build->umb_Ports] = port;
    }
    return (UacPortIndex) build->umb_Ports++;
}

/**
 * uacPortAt() - Give a port being built, in the fill pass.
 * @build: the pass.
 * @index: the port's index.
 *
 * Return: the port, or NULL while counting.
 */
static struct UacPort *uacPortAt(struct UacMapBuild *build, ULONG index)
{
    return build->umb_Map ? &build->umb_Map->upm_Ports[index] : NULL;
}

/**
 * uacAddLevelControl() - Add a control to a level's list: one its value is
 * written to.
 * @build: the pass.
 * @level: the level; its controls are added one after another, the first
 *         setting where the list starts.
 * @row: the control's row + 1, not 0.
 */
static void uacAddLevelControl(struct UacMapBuild *build, struct UacLevel *level, UacRowRef row)
{
    if(!level->ulv_ControlCount)
    {
        level->ulv_FirstControl = (UWORD) build->umb_LevelControls;
    }
    if(build->umb_Map)
    {
        build->umb_Map->upm_LevelControls[build->umb_LevelControls] = row;
    }
    build->umb_LevelControls++;
    level->ulv_ControlCount++;
}

/**
 * uacBindLevel() - Bind one of AHI's levels to an entity's control.
 * @build: the pass.
 * @level: where the binding goes: one of the pair's or the map's levels,
 *         every field written here.
 * @entity: the entity, 0 for none.
 * @kind: UACC_VOLUME or UACC_INPUT_GAIN.
 *
 * @level lists the entity's control of @kind as its one control, with the
 * same unit's mute (ulv_Mute, which AHI's 0 sets), as UACLT_CONTROL. Each is
 * the master's, or without one channel 1's, which stands for every channel
 * of the unit (uacUnitRow(), design §7.3); each is looked for on its own, so
 * a unit with a master mute and a volume on each channel binds both. With no
 * entity, or none of the kind on it, the level lists nothing, has no mute
 * and is UACLT_NONE: it does nothing.
 */
static void uacBindLevel(struct UacMapBuild *build, struct UacLevel *level, UacEntityId entity,
                         enum UacControlKind kind)
{
    UacRowRef control = uacUnitRow(build->umb_Function, entity, kind);

    level->ulv_FirstControl = 0;
    level->ulv_ControlCount = 0;
    level->ulv_Mute = control ? uacUnitRow(build->umb_Function, entity, UACC_MUTE) : 0;
    level->ulv_Target = control ? UACLT_CONTROL : UACLT_NONE;
    if(control)
    {
        uacAddLevelControl(build, level, control);
    }
}

/**
 * uacAddChannelPorts() - Add a stream's channel pairs, then either "All" or
 * each channel alone (design §11.5).
 * @build: the pass.
 * @terminal: the stream's terminal.
 * @channels: its channels.
 * @singles: TRUE for single channels (inputs), FALSE for "All" (outputs).
 *
 * Return: the number of ports added.
 */
static UBYTE uacAddChannelPorts(struct UacMapBuild *build, UacEntityId terminal, ULONG channels, BOOL singles)
{
    ULONG first = build->umb_Ports;

    for(ULONG channel = 0; channel + 1 < channels; channel += UAC_STEREO)
    {
        uacAddPort(build, UAPK_PAIR, terminal, (UBYTE) channel);
    }
    for(ULONG channel = 0; singles && (channel < channels); channel++)
    {
        uacAddPort(build, UAPK_CHANNEL, terminal, (UBYTE) channel);
    }
    if(!singles)
    {
        uacAddPort(build, UAPK_ALL, terminal, 0);
    }
    return (UBYTE) (build->umb_Ports - first);
}

/**
 * uacAddOutputPorts() - Add a pair's outputs (design §7.3, §11.5): the single
 * output of mono and 7.1 modes; for stereo modes channel pairs and "All" on a
 * stream of more than two channels, "All outputs" and each output when every
 * output has its own mute, else the single output.
 * @build: the pass.
 * @pair: the pair.
 * @outputs: the output terminals its stream reaches.
 * @reach: read only: the counts uacCountStreamReach() gave for these
 *         outputs (uacAddPair()).
 *
 * Return: TRUE when the stereo modes' choices name every output the stream
 * reaches, each on its own: "All outputs" and each output, or the one output
 * there is. FALSE for channel choices, and for outputs that aren't switched,
 * where only the first is named and the others sound with it.
 */
BOOL uacAddOutputPorts(struct UacMapBuild *build, struct UacPair *pair, const struct UacTerminalList *outputs,
                       const UBYTE *reach)
{
    const struct UacFunction *function = build->umb_Function;
    const struct UacStreamIf *stream = &function->uf_Streams[UAC_INDEX(pair->upr_Playback)];
    ULONG channels = uacStreamChannels(function, stream);
    BOOL switched = outputs->utl_Count > 1;

    for(ULONG i = 0; i < outputs->utl_Count; i++)
    {
        switched = switched && uacFindBranchControl(function, outputs->utl_ID[i], reach, UACC_MUTE);
    }

    pair->upr_SingleOutput = outputs->utl_Count ? uacAddPort(build, UAPK_TERMINAL, outputs->utl_ID[0], 0) : UAC_NO_PORT;
    pair->upr_FirstOutput = (UBYTE) build->umb_Ports;
    if(channels > UAC_STEREO)
    {
        pair->upr_OutputCount = uacAddChannelPorts(build, stream->usi_Terminal, channels, FALSE);
        return FALSE;
    }
    if(!switched)
    {
        pair->upr_FirstOutput = pair->upr_SingleOutput;
        pair->upr_OutputCount = outputs->utl_Count ? 1 : 0;
        return outputs->utl_Count == 1;
    }
    uacAddPort(build, UAPK_ALL, stream->usi_Terminal, 0);
    for(ULONG i = 0; i < outputs->utl_Count; i++)
    {
        struct UacPort *port = uacPortAt(build, uacAddPort(build, UAPK_TERMINAL, outputs->utl_ID[i], 0));

        if(port)
        {
            port->upt_Mute = uacFindBranchControl(function, outputs->utl_ID[i], reach, UACC_MUTE);
        }
    }
    pair->upr_OutputCount = (UBYTE) (outputs->utl_Count + 1);
    return TRUE;
}

/**
 * uacEachOutputHasOwnVolume() - Say whether every output the stream reaches
 * has a volume on its own branch.
 * @function: the model.
 * @outputs: the output terminals the stream reaches.
 * @reach: read only: the counts uacCountStreamReach() gave for these
 *         outputs (uacAddPair()).
 *
 * Return: TRUE when each has one; FALSE for none reached.
 */
static BOOL uacEachOutputHasOwnVolume(const struct UacFunction *function, const struct UacTerminalList *outputs,
                                      const UBYTE *reach)
{
    for(ULONG i = 0; i < outputs->utl_Count; i++)
    {
        if(!uacFindBranchControl(function, outputs->utl_ID[i], reach, UACC_VOLUME))
        {
            return FALSE;
        }
    }
    return outputs->utl_Count != 0;
}

/**
 * uacAddOwnVolumes() - List each output's own volume as a control of the
 * output level, in the order of the output choices.
 * @build: the pass.
 * @level: the pair's output level, bound to nothing so far.
 * @outputs: the output terminals the stream reaches, each with a volume on
 *           its own branch (uacEachOutputHasOwnVolume()).
 * @reach: read only: the counts uacCountStreamReach() gave for these
 *         outputs (uacAddPair()).
 */
static void uacAddOwnVolumes(struct UacMapBuild *build, struct UacLevel *level, const struct UacTerminalList *outputs,
                             const UBYTE *reach)
{
    for(ULONG i = 0; i < outputs->utl_Count; i++)
    {
        uacAddLevelControl(build, level, uacFindBranchControl(build->umb_Function, outputs->utl_ID[i], reach,
                                                              UACC_VOLUME));
    }
    level->ulv_Target = UACLT_OWN_VOLUMES;
}

/**
 * uacBindOutputLevel() - Bind AHI's output volume (design §7.3).
 * @build: the pass.
 * @pair: the pair, its outputs added.
 * @outputs: the output terminals.
 * @reach: read only: the counts uacCountStreamReach() gave for these
 *         outputs (uacAddPair()).
 * @eachChosen: TRUE when every output is a stereo output choice of its own
 *              (uacAddOutputPorts()).
 *
 * Three cases, the first that fits:
 *  - the unit the quirk set names as the master playback volume, else a
 *    volume that every output lies behind, the nearest the stream: the
 *    level's one control (UACLT_CONTROL);
 *  - else, when every output is a choice of its own with a volume on its own
 *    branch: all those volumes, which the level goes on at once, so it holds
 *    whichever output AHI chooses (UACLT_OWN_VOLUMES). Without a choice for
 *    each, an output not chosen would still sound; without a volume on each,
 *    one would keep its level whatever AHI's slider says;
 *  - else software volume, which every output follows (UACLT_SOFTWARE).
 */
void uacBindOutputLevel(struct UacMapBuild *build, struct UacPair *pair, const struct UacTerminalList *outputs,
                        const UBYTE *reach, BOOL eachChosen)
{
    const struct UacFunction *function = build->umb_Function;
    const struct UacStreamIf *stream = &function->uf_Streams[UAC_INDEX(pair->upr_Playback)];
    struct UacLevel *level = &pair->upr_Levels[UACH_OUTPUT];

    /* a volume every output lies behind: it feeds each of them (an entity's reach never passes the count, as
       uacCountReach() counts it once per output) */
    struct UacSearch search = { .us_Function = function, .us_Reach = reach, .us_Least = outputs->utl_Count,
                                .us_Most = outputs->utl_Count, .us_StopKind = UACE_NONE };
    UacEntityId shared = uacRoleEntity(function, UACRO_MASTER);

    if(!shared && outputs->utl_Count)
    {
        shared = uacFindControlEntity(&search, stream->usi_Terminal, UACG_DOWNSTREAM, UACC_VOLUME);
    }
    uacBindLevel(build, level, shared, UACC_VOLUME);
    if(shared)
    {
        return;
    }
    /* no shared volume: each output's own, when each output is a choice and has one; their branch mutes switch
       the outputs */
    if(eachChosen && uacEachOutputHasOwnVolume(function, outputs, reach))
    {
        uacAddOwnVolumes(build, level, outputs, reach);
        return;
    }
    level->ulv_Target = UACLT_SOFTWARE;
}

/**
 * uacAddPinPorts() - Add a selector's pins as input choices, each named after
 * the input terminal behind it.
 * @build: the pass.
 * @selector: the selector unit.
 */
static void uacAddPinPorts(struct UacMapBuild *build, const struct UacEntity *selector)
{
    for(ULONG pin = 1; pin <= selector->ue_SourceCount; pin++)
    {
        struct UacPort *port = uacPortAt(build, uacAddPort(build, UAPK_PIN, selector->ue_ID, 0));

        if(port)
        {
            port->upt_Pin = (UacPin) pin;
            port->upt_Terminal = uacPinTerminal(build->umb_Function, selector, (UacPin) pin);
        }
    }
}

/**
 * uacAddInputPorts() - Add a pair's inputs (design §7.3, §11.5): a selector's
 * pins, when the host can set its choice; without one, channel pairs and
 * single channels of a record stream of two channels or more; else the one
 * input terminal.
 * @build: the pass.
 * @pair: the pair.
 */
void uacAddInputPorts(struct UacMapBuild *build, struct UacPair *pair)
{
    const struct UacFunction *function = build->umb_Function;
    const struct UacStreamIf *stream = &function->uf_Streams[UAC_INDEX(pair->upr_Record)];
    ULONG channels = uacStreamChannels(function, stream);
    UacEntityId first = uacFirstSelector(function, stream->usi_Terminal);   /* the record path's selector, 0: none */
    /* a selector whose choice the host can't set (read-only, absent or left alone) offers no choice */
    const struct UacEntity *selector = uacControlRow(function, first, UACC_SELECTOR, 0) ? uacFindEntity(function, first)
                                                                                         : NULL;

    pair->upr_FirstInput = (UBYTE) build->umb_Ports;
    if(selector)
    {
        /* the device switches the source: one input per pin, named after its input terminal */
        uacAddPinPorts(build, selector);
    }
    else if(channels >= UAC_STEREO)
    {
        /* no switch, but several channels: AHI picks which ones to record ("In 1-2", then "In 1", "In 2") */
        uacAddChannelPorts(build, stream->usi_Terminal, channels, TRUE);
    }
    else
    {
        /* one channel and no switch: a single input, named after the first input terminal feeding the stream */
        struct UacTerminalList inputs;   /* the device's input terminals the record stream reaches */

        uacReachedTerminals(function, stream->usi_Terminal, UACG_UPSTREAM, &inputs);
        if(inputs.utl_Count)
        {
            uacAddPort(build, UAPK_TERMINAL, inputs.utl_ID[0], 0);
        }
    }
    /* the ports added above are the pair's inputs */
    pair->upr_InputCount = (UBYTE) (build->umb_Ports - pair->upr_FirstInput);
}

/**
 * uacBindInputLevel() - Bind AHI's input gain: the volume of the unit the
 * quirk set names as the capture level, else an input gain control on the
 * record path below the selector, else a volume there (design §7.3).
 * @build: the pass.
 * @pair: the pair.
 */
void uacBindInputLevel(struct UacMapBuild *build, struct UacPair *pair)
{
    const struct UacFunction *function = build->umb_Function;
    const struct UacStreamIf *stream = &function->uf_Streams[UAC_INDEX(pair->upr_Record)];
    struct UacSearch search = { .us_Function = function, .us_Most = UAC_REACH_ANY, .us_StopKind = UACE_SELECTOR };
    enum UacControlKind kind = UACC_VOLUME;
    UacEntityId entity = uacRoleEntity(function, UACRO_CAPTURE);

    if(!entity)
    {
        kind = UACC_INPUT_GAIN;
        entity = uacFindControlEntity(&search, stream->usi_Terminal, UACG_UPSTREAM, kind);
    }
    if(!entity)
    {
        kind = UACC_VOLUME;
        entity = uacFindControlEntity(&search, stream->usi_Terminal, UACG_UPSTREAM, kind);
    }
    uacBindLevel(build, &pair->upr_Levels[UACH_INPUT], entity, kind);
}

/**
 * uacBindMonitorLevel() - Bind AHI's monitor volume (design §7.3): a volume
 * downstream of an input terminal that feeds an output terminal, neither of
 * them USB streaming, on none of the streams' paths, so it is no other
 * level's: an input straight to an output (arch §7.8). The unit the quirk
 * set names as the monitor comes before any found so. It is the
 * function's, so the map binds it once, for every pair that plays.
 * @build: the pass.
 * @level: where the binding goes: the map's monitor level.
 */
void uacBindMonitorLevel(struct UacMapBuild *build, struct UacLevel *level)
{
    const struct UacFunction *function = build->umb_Function;
    UBYTE reach[UAC_ENTITY_IDS];      /* per entity ID, how many device outputs it feeds (uacCountReach()) */
    UBYTE streamed[UAC_ENTITY_IDS];   /* per entity ID, TRUE on a stream's path (uacMarkStreamPaths()) */
    struct UacTerminalList outputs;   /* the device's own output terminals */
    struct UacTerminalList inputs;    /* the device's own input terminals, where the search starts */
    struct UacSearch search = { .us_Function = function, .us_Reach = reach, .us_Passed = streamed,
                                .us_Least = UAC_REACH_ONE, .us_Most = UAC_REACH_ANY, .us_StopKind = UACE_NONE };
    UacEntityId found = uacRoleEntity(function, UACRO_MONITOR);

    uacDeviceTerminals(function, UACE_OUTPUT_TERMINAL, &outputs);
    uacDeviceTerminals(function, UACE_INPUT_TERMINAL, &inputs);
    uacCountReach(function, &outputs, reach);
    uacMarkStreamPaths(function, streamed);
    for(ULONG i = 0; !found && (i < inputs.utl_Count); i++)
    {
        found = uacFindControlEntity(&search, inputs.utl_ID[i], UACG_DOWNSTREAM, UACC_VOLUME);
    }
    uacBindLevel(build, level, found, UACC_VOLUME);
}
