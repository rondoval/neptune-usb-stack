/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the port map's questions about the graph
 *----------------------------------------------------------------------------
 * Pure (design §7.3). Each question is a visitor of the one bounded walk
 * (design §17.2, pattern 10): the terminals a stream reaches and the
 * device's own, the entities on a stream's path, how many outputs each
 * entity feeds (also only on a stream's path), the first control of a kind
 * on a path, and the selector a record stream chooses its input with.
 *
 * The function comments show their answers on this example (IT input
 * terminal, OT output terminal, FU feature unit, MU mixer unit, SU selector
 * unit, each with its entity ID; every FU has a mute and a volume):
 *
 *   IT 1 (USB) ---> FU 2 -+-> FU 11 ----------> OT 13 (headphones)
 *                         +-> MU 15 ----------> OT 14 (line out)
 *                             ^
 *   IT 4 (mic) -+-> FU 16 ----+
 *               +-> SU 7 ---> FU 5 -----------> OT 6 (USB)
 *                   ^
 *   IT 8 (line) ----+         SU 7: pin 1 is IT 4, pin 2 IT 8
 *
 * The host plays into IT 1 and records from OT 6. The playback sounds on
 * both outputs; the microphone reaches the line out through FU 16 too (the
 * monitor); SU 7 chooses what is recorded. The port map gives AHI FU 2's
 * volume as the output volume, FU 5's as the input gain and FU 16's as the
 * monitor volume, and the inputs "Microphone" and "Line" (SU 7's pins).
 */

#include <string.h>

#include "model/uac_wire.h"
#include "quirks/uac_quirks.h"
#include "portmap/uac_portmap_internal.h"

/**
 * uacIsStreaming() - Tell a USB streaming terminal from the device's own.
 * @entity: a terminal.
 *
 * A USB streaming terminal is where a stream the host plays enters the
 * function, or where one it records leaves; the others are the device's
 * jacks, speakers and microphones. In the example, IT 1 and OT 6 are USB
 * streaming.
 *
 * Return: TRUE for a terminal of the USB class (Termt 2.0 §2.1).
 */
static BOOL uacIsStreaming(const struct UacEntity *entity)
{
    return (entity->ue_TerminalType & TERMT_TYPE_CLASS_MASK) == TERMT_USB_CLASS;
}

/**
 * uacTerminalVisit() - Add each terminal of the list's kind a walk reaches
 * to the list, USB streaming ones left out (a graph visitor).
 * @context: the UacTerminalList: utl_Kind says the kind; the ID goes into
 *           utl_ID while there is room (UAC_MAX_TERMINALS).
 * @entity: the entity reached.
 * @from: unused.
 *
 * Return: UACG_FOLLOW_ALL: the walk goes on past every entity.
 */
static LONG uacTerminalVisit(APTR context, const struct UacEntity *entity, const struct UacEntity *from)
{
    struct UacTerminalList *ends = context;

    (void) from;
    if((entity->ue_Kind == ends->utl_Kind) && !uacIsStreaming(entity) && (ends->utl_Count < UAC_MAX_TERMINALS))
    {
        ends->utl_ID[ends->utl_Count++] = entity->ue_ID;
    }
    return UACG_FOLLOW_ALL;
}

/**
 * uacReachedTerminals() - List the device's own terminals a walk from an
 * entity reaches: the output terminals downstream, or the input terminals
 * upstream.
 * @function: the model.
 * @start: the entity to walk from.
 * @direction: UACG_DOWNSTREAM for output terminals, UACG_UPSTREAM for input
 *             terminals.
 * @ends: where the list goes: the caller's, emptied and filled here.
 *
 * @ends holds the kind (utl_Kind), how many (utl_Count) and their IDs
 * (utl_ID) in the order the walk found them: depth first, upstream along a
 * unit's sources from pin 1, downstream in the descriptors' order. USB
 * streaming terminals are left out, and so is any past UAC_MAX_TERMINALS. In
 * the example, downstream from IT 1 gives 13, 14: the outputs the playback
 * sounds on, the first being the one mono and 7.1 modes play to. Upstream
 * from OT 6 gives 4, 8: the inputs the recording can come from.
 */
void uacReachedTerminals(const struct UacFunction *function, UacEntityId start, enum UacGraphDirection direction,
                         struct UacTerminalList *ends)
{
    struct UacVisitor visitor = { .uv_Visit = uacTerminalVisit, .uv_Direction = direction,
                                  .uv_LoopPolicy = UACG_LOOP_SKIPS };

    memset(ends, 0, sizeof(*ends));
    ends->utl_Kind = (direction == UACG_DOWNSTREAM) ? UACE_OUTPUT_TERMINAL : UACE_INPUT_TERMINAL;
    uacGraphWalk(function, start, &visitor, ends);
}

/**
 * uacDeviceTerminals() - List the device's own terminals of a kind, whether
 * a stream reaches them or not.
 * @function: the model.
 * @kind: UACE_INPUT_TERMINAL or UACE_OUTPUT_TERMINAL.
 * @ends: where the list goes: the caller's, emptied and filled here.
 *
 * @ends is laid out as uacReachedTerminals() lays it out, the IDs in the
 * descriptors' order, the first UAC_MAX_TERMINALS. In the example, the
 * output terminals are 13, 14 (OT 6 is USB streaming) and the input
 * terminals 4, 8 (IT 1 is): the ends a monitor path runs between.
 */
void uacDeviceTerminals(const struct UacFunction *function, enum UacEntityKind kind, struct UacTerminalList *ends)
{
    memset(ends, 0, sizeof(*ends));
    ends->utl_Kind = kind;
    for(ULONG i = 0; (i < function->uf_EntityCount) && (ends->utl_Count < UAC_MAX_TERMINALS); i++)
    {
        const struct UacEntity *entity = &function->uf_Entities[i];

        if((entity->ue_Kind == kind) && !uacIsStreaming(entity))
        {
            ends->utl_ID[ends->utl_Count++] = entity->ue_ID;
        }
    }
}

/**
 * uacMarkVisit() - Mark each entity a walk reaches (a graph visitor).
 * @context: the marks, one byte per entity ID; the entity's is set TRUE.
 * @entity: the entity reached.
 * @from: unused.
 *
 * Return: UACG_FOLLOW_ALL: the walk goes on past every entity.
 */
static LONG uacMarkVisit(APTR context, const struct UacEntity *entity, const struct UacEntity *from)
{
    UBYTE *marks = context;

    (void) from;
    marks[entity->ue_ID] = TRUE;
    return UACG_FOLLOW_ALL;
}

/* Marking walks: downstream of a USB streaming input terminal is what the
   host plays passes, upstream of a USB streaming output terminal what it
   records passes */
static const struct UacVisitor MarkPlayed = { .uv_Visit = uacMarkVisit, .uv_Direction = UACG_DOWNSTREAM,
                                              .uv_LoopPolicy = UACG_LOOP_SKIPS };
static const struct UacVisitor MarkRecorded = { .uv_Visit = uacMarkVisit, .uv_Direction = UACG_UPSTREAM,
                                                .uv_LoopPolicy = UACG_LOOP_SKIPS };

/**
 * uacMarkStreamPaths() - Mark the entities any USB stream passes.
 * @function: the model.
 * @marks: where the marks go: the caller's array of UAC_ENTITY_IDS bytes,
 *         every one written here.
 *
 * marks[id] is TRUE for an entity on a stream's path, else 0: downstream of
 * a USB streaming input terminal (what the host plays passes it) or upstream
 * of a USB streaming output terminal (what it records passes it). In the
 * example, 1, 2, 11, 13, 15 and 14 are on the playback's path and 6, 5, 7, 4
 * and 8 on the recording's; FU 16 alone is on neither. The monitor search
 * walks through the marked entities without taking their volume, which is
 * the output volume's or the input gain's: so it finds FU 16.
 */
void uacMarkStreamPaths(const struct UacFunction *function, UBYTE *marks)
{
    memset(marks, 0, UAC_ENTITY_IDS);
    for(ULONG i = 0; i < function->uf_EntityCount; i++)
    {
        const struct UacEntity *entity = &function->uf_Entities[i];
        BOOL terminal = (entity->ue_Kind == UACE_INPUT_TERMINAL) || (entity->ue_Kind == UACE_OUTPUT_TERMINAL);

        if(terminal && uacIsStreaming(entity))
        {
            uacGraphWalk(function, entity->ue_ID,
                         (entity->ue_Kind == UACE_INPUT_TERMINAL) ? &MarkPlayed : &MarkRecorded, marks);
        }
    }
}

/**
 * uacReachVisit() - Count one more output for each entity a walk up from
 * that output reaches (a graph visitor).
 * @context: the counts, one byte per entity ID; the entity's goes up by one.
 * @entity: the entity reached.
 * @from: unused.
 *
 * A walk enters an entity once, so an entity with two paths to the output
 * counts it once.
 *
 * Return: UACG_FOLLOW_ALL: the walk goes on past every entity.
 */
static LONG uacReachVisit(APTR context, const struct UacEntity *entity, const struct UacEntity *from)
{
    UBYTE *reach = context;

    (void) from;
    reach[entity->ue_ID]++;
    return UACG_FOLLOW_ALL;
}

/**
 * uacCountReach() - Count for every entity how many of a list of output
 * terminals it feeds.
 * @function: the model.
 * @outputs: the output terminals.
 * @reach: where the counts go: the caller's array of UAC_ENTITY_IDS bytes,
 *         every one written here.
 *
 * reach[id] is how many of @outputs the entity's audio arrives at, from 0 to
 * their count. An output terminal counts itself; the walk follows every
 * source of a mixer or a selector, whatever its setting; a clock, or an ID
 * without an entity, stays 0. In the example, for outputs 13 and 14:
 *
 *   reach  entities                    meaning
 *   2      IT 1, FU 2                  feeds both: a volume there sets both
 *   1      FU 11, OT 13                the headphones' alone
 *   1      FU 16, IT 4, MU 15, OT 14   the line out's alone
 *   0      the others                  feeds neither
 *
 * A search bounded by reach (struct UacSearch) reads it so: the outputs'
 * count is a unit every output shares, 1 a unit of one output's own. The
 * monitor search counts every device output this way; a playback stream's
 * outputs are counted by uacCountStreamReach().
 */
void uacCountReach(const struct UacFunction *function, const struct UacTerminalList *outputs, UBYTE *reach)
{
    static const struct UacVisitor Visitor = { .uv_Visit = uacReachVisit, .uv_Direction = UACG_UPSTREAM,
                                               .uv_LoopPolicy = UACG_LOOP_SKIPS };

    memset(reach, 0, UAC_ENTITY_IDS);
    for(ULONG i = 0; i < outputs->utl_Count; i++)
    {
        uacGraphWalk(function, outputs->utl_ID[i], &Visitor, reach);
    }
}

/**
 * uacCountStreamReach() - Count for every entity on a playback stream's
 * path how many of the stream's outputs it feeds.
 * @function: the model.
 * @start: the stream's USB streaming input terminal.
 * @outputs: the output terminals it reaches (uacReachedTerminals()).
 * @reach: where the counts go: the caller's array of UAC_ENTITY_IDS bytes,
 *         every one written here.
 *
 * uacAddPair() calls it for each pair that plays, with an array on its
 * stack, and hands the counts to uacAddOutputPorts() and
 * uacBindOutputLevel(), whose searches read them (struct UacSearch).
 *
 * reach[] is uacCountReach()'s, with 0 for every entity the stream doesn't
 * pass. In the example, from IT 1 to outputs 13 and 14, FU 16 and IT 4 now
 * count 0: they feed the line out alone, but the playback doesn't pass them.
 * An output's branch, the entities of reach 1, is then what carries the
 * stream to that output alone: FU 11 and OT 13; MU 15 and OT 14. So the
 * headphones' own mute is FU 11's, and the line out has none; with the
 * plain count FU 16's would be, and switching the line out off would mute
 * the monitor and leave the playback sounding there (design §7.3).
 */
void uacCountStreamReach(const struct UacFunction *function, UacEntityId start, const struct UacTerminalList *outputs,
                         UBYTE *reach)
{
    UBYTE played[UAC_ENTITY_IDS];   /* per entity ID, TRUE if the stream passes it */

    /* walk down from the stream's terminal: everything the played audio passes on its way to any output is
       marked (in the example 1, 2, 11, 13, 15 and 14) */
    memset(played, 0, UAC_ENTITY_IDS);
    uacGraphWalk(function, start, &MarkPlayed, played);

    /* uacCountReach() clears reach and counts as usual: every source that feeds the outputs counts, the
       stream's or not (here FU 16 and IT 4 count 1, as they feed the line out) */
    uacCountReach(function, outputs, reach);

    /* keep the count only where the stream passes. An entity it doesn't pass can't change what the stream
       sounds like, so it is no output's branch and no shared unit either; at 0 it is below every search's
       us_Least, so a search walking up from an output stops there (FU 16 is no longer the line out's mute) */
    for(ULONG id = 0; id < UAC_ENTITY_IDS; id++)
    {
        reach[id] = played[id] ? reach[id] : 0;
    }
}

/**
 * uacFindUsableControl() - Find a control the port map may give out: one the
 * host may write (UACA_WRITE) and the quirk set doesn't leave alone
 * (behaviour §10).
 * @function: the model.
 * @entity: the entity.
 * @kind: the UACC_* kind.
 * @channel: the channel, 0 for the master.
 *
 * A unit whose volume is read-only or left alone is then passed over, and
 * AHI binds the next one's, or software volume. Such a control stays
 * nobody's (uacSetOwners()).
 *
 * Return: the control's entry in the model, or NULL if the entity has no
 * control of that kind on that channel, or it is read-only or left alone.
 */
static const struct UacControl *uacFindUsableControl(const struct UacFunction *function, UacEntityId entity,
                                                     enum UacControlKind kind, UacChannel channel)
{
    const struct UacControl *control = uacFindControl(function, entity, kind, channel);
    BOOL usable = control && (control->uct_Access & UACA_WRITE) &&
                  !uacQuirkLeavesAlone(&function->uf_Quirks, control);

    return usable ? control : NULL;
}

/**
 * uacControlRow() - Give a control's row reference.
 * @function: the model.
 * @entity: the entity, 0 for none.
 * @kind: the kind.
 * @channel: the channel, 0 for the master.
 *
 * The row is the control's index in the model's control table, which the
 * control cache and the owners use too; a level or a port holds the row + 1
 * to say which control it writes, 0 meaning none (UAC_REF()).
 *
 * Return: the row index + 1, or 0 if the entity has no such control, or it
 * is read-only or left alone (uacFindUsableControl()).
 */
UacRowRef uacControlRow(const struct UacFunction *function, UacEntityId entity, enum UacControlKind kind,
                        UacChannel channel)
{
    const struct UacControl *control = entity ? uacFindUsableControl(function, entity, kind, channel) : NULL;

    return control ? (UacRowRef) UAC_REF(control - function->uf_Controls) : 0;
}

/**
 * uacUnitRow() - Give the row that stands for a unit's control of a kind:
 * its master's, else channel 1's.
 * @function: the model.
 * @entity: the unit, 0 for none.
 * @kind: the UACC_* kind.
 *
 * A unit without a master has the control on each channel; channel 1's row
 * then stands for every channel of the unit: what is written to it goes on
 * each (uacSetUnit()), and its owner owns each (uacGiveUnit()). Every row
 * a level or a port holds is one of these.
 *
 * Return: the row + 1, 0 if the unit has neither.
 */
UacRowRef uacUnitRow(const struct UacFunction *function, UacEntityId entity, enum UacControlKind kind)
{
    UacRowRef master = uacControlRow(function, entity, kind, 0);

    return master ? master : uacControlRow(function, entity, kind, 1);
}

/**
 * uacRoleEntity() - Give the unit the quirk set names for a level, if its
 * volume can be bound (behaviour §10, "control meanings").
 * @function: the model.
 * @role: the UACRO_* role of the level.
 *
 * Return: the unit's ID, or 0 when the set names none, or the unit has no
 * volume the map may give out (uacUnitRow()): the level is then derived
 * from the graph.
 */
UacEntityId uacRoleEntity(const struct UacFunction *function, enum UacRole role)
{
    UacEntityId entity = uacQuirkRoleEntity(&function->uf_Quirks, role);

    return uacUnitRow(function, entity, UACC_VOLUME) ? entity : 0;
}

/**
 * uacControlVisit() - Look at one entity for a search (a graph visitor).
 * @context: the UacSearch; us_Found is set to the entity when it is the
 *           answer.
 * @entity: the entity reached.
 * @from: unused.
 *
 * An entity whose reach is outside us_Least to us_Most, or of us_StopKind
 * with more than one source, blocks the walk: nothing behind it is looked
 * at. One with a single source chooses nothing, so what is behind it still
 * serves every input. An entity us_Passed marks, or one the quirk set gives
 * a role (uacRoleEntity() binds those), is walked through but is never the
 * answer. Any other with a usable control of us_Kind, on its master or on
 * channel 1 (uacUnitRow()), is the answer.
 *
 * Return: UACG_STOP when it is the answer, UACG_PRUNE when it blocks the
 * walk, else UACG_FOLLOW_ALL.
 */
static LONG uacControlVisit(APTR context, const struct UacEntity *entity, const struct UacEntity *from)
{
    struct UacSearch *search = context;
    UBYTE reach = search->us_Reach ? search->us_Reach[entity->ue_ID] : search->us_Least;
    BOOL passed = (search->us_Passed && search->us_Passed[entity->ue_ID]) ||
                  uacQuirkHasRole(&search->us_Function->uf_Quirks, entity->ue_ID);
    BOOL chooses = (entity->ue_Kind == search->us_StopKind) && (entity->ue_SourceCount > 1);

    (void) from;
    if((reach < search->us_Least) || (reach > search->us_Most) || chooses)
    {
        return UACG_PRUNE;
    }
    if(!passed && uacUnitRow(search->us_Function, entity->ue_ID, search->us_Kind))
    {
        search->us_Found = entity->ue_ID;
        return UACG_STOP;
    }
    return UACG_FOLLOW_ALL;
}

/**
 * uacFindControlEntity() - Find the first entity a walk reaches with a
 * control of a kind, within a search's bounds.
 * @search: the bounds (struct UacSearch); its us_Kind and us_Found are set.
 * @start: the entity to walk from.
 * @direction: the walk's direction.
 * @kind: the UACC_* kind.
 *
 * "First" is in the walk's order (uacReachedTerminals()). In the example:
 * downstream from IT 1, passing only what feeds both outputs, FU 2 (AHI's
 * output volume); upstream from OT 6, not passing the selector, FU 5 (the
 * input gain); downstream from IT 4, through the stream paths
 * (uacMarkStreamPaths()), FU 16 (the monitor).
 *
 * Return: the entity's ID, 0 for none.
 */
UacEntityId uacFindControlEntity(struct UacSearch *search, UacEntityId start, enum UacGraphDirection direction,
                                 enum UacControlKind kind)
{
    struct UacVisitor visitor = { .uv_Visit = uacControlVisit, .uv_Direction = direction,
                                  .uv_LoopPolicy = UACG_LOOP_SKIPS };

    search->us_Found = 0;
    search->us_Kind = kind;
    uacGraphWalk(search->us_Function, start, &visitor, search);
    return search->us_Found;
}

/**
 * uacFindBranchControl() - Find the first control of a kind on an output's
 * own branch: the entities that feed this output and no other.
 * @function: the model.
 * @output: the output terminal.
 * @reach: read only: the counts uacCountStreamReach() gave for the stream's
 *         outputs.
 * @kind: the UACC_* kind.
 *
 * The walk goes up from the output and stops at a unit that feeds another
 * output too. In the example, from OT 13 it finds FU 11's mute: the switch
 * for the headphones. From OT 14 it finds none: MU 15 has no mute, FU 2
 * feeds both outputs, and FU 16 is off the playback's path.
 *
 * Return: the row + 1 of the unit's control (uacUnitRow()), 0 for none.
 */
UacRowRef uacFindBranchControl(const struct UacFunction *function, UacEntityId output, const UBYTE *reach,
                               enum UacControlKind kind)
{
    struct UacSearch search = { .us_Function = function, .us_Reach = reach, .us_Least = UAC_REACH_ONE,
                                .us_Most = UAC_REACH_ONE, .us_StopKind = UACE_NONE };

    return uacUnitRow(function, uacFindControlEntity(&search, output, UACG_UPSTREAM, kind), kind);
}

/**
 * uacSelectorVisit() - Stop at the first selector unit (a graph visitor).
 * @context: the UacEntityId its ID goes to.
 * @entity: the entity reached.
 * @from: unused.
 *
 * Return: UACG_STOP at a selector unit, else UACG_FOLLOW_ALL.
 */
static LONG uacSelectorVisit(APTR context, const struct UacEntity *entity, const struct UacEntity *from)
{
    (void) from;
    if(entity->ue_Kind != UACE_SELECTOR)
    {
        return UACG_FOLLOW_ALL;
    }
    *(UacEntityId *) context = entity->ue_ID;
    return UACG_STOP;
}

/**
 * uacFirstSelector() - Find the first selector unit upstream of a terminal:
 * the one that chooses what a record stream records.
 * @function: the model.
 * @terminal: the terminal to walk from.
 *
 * In the example, from OT 6 it is SU 7: AHI's inputs are then its pins.
 *
 * Return: the selector's ID, 0 for none.
 */
UacEntityId uacFirstSelector(const struct UacFunction *function, UacEntityId terminal)
{
    static const struct UacVisitor Visitor = { .uv_Visit = uacSelectorVisit, .uv_Direction = UACG_UPSTREAM,
                                               .uv_LoopPolicy = UACG_LOOP_SKIPS };
    UacEntityId selector = 0;

    uacGraphWalk(function, terminal, &Visitor, &selector);
    return selector;
}

/**
 * uacPinTerminal() - Find the input terminal behind a selector pin, which
 * names that input.
 * @function: the model.
 * @selector: the selector unit.
 * @pin: the pin, from 1.
 *
 * The terminal is the first one the walk up from the pin's source finds
 * (uacReachedTerminals()), so a pin fed by a mixer of several inputs is
 * named after the first of them. In the example, SU 7's pin 1 gives IT 4
 * ("Microphone"), pin 2 IT 8 ("Line").
 *
 * Return: the terminal's ID, 0 for none.
 */
UacEntityId uacPinTerminal(const struct UacFunction *function, const struct UacEntity *selector, UacPin pin)
{
    struct UacTerminalList ends;

    uacReachedTerminals(function, selector->ue_Sources[pin - 1], UACG_UPSTREAM, &ends);
    return ends.utl_Count ? ends.utl_ID[0] : 0;
}
