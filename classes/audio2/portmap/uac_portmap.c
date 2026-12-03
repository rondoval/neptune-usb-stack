/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the port map
 *----------------------------------------------------------------------------
 * Pure. The rules are the original usbaudio driver's (arch §2, "Kept"), on
 * the neutral graph. This part pairs the streams, adds each pair, gives
 * every control its owner and runs the two passes; uac_portmap_internal.h
 * lists the other parts. Both passes run every rule; the count pass only
 * leaves the writes out.
 */

#include <string.h>

#include "common/cls_bits.h"
#include "common/cls_count.h"
#include "common/cls_memory.h"
#include "quirks/uac_quirks.h"
#include "stream/uac_plan.h"
#include "portmap/uac_portmap_internal.h"

#define UAC_MAP_ALIGN       8      /* each of the map's arrays starts on this boundary */

/**
 * uacAddPair() - Add one pair: its outputs, inputs, levels and modes.
 * @build: the pass.
 * @pair: the pair, its streams and domain set.
 */
static void uacAddPair(struct UacMapBuild *build, struct UacPair *pair)
{
    const struct UacFunction *function = build->umb_Function;
    /* a template the copy starts from: a constant initializer of a local
       would put its own template in writable data */
    static const struct UacTerminalList NoOutputs = { .utl_Kind = UACE_OUTPUT_TERMINAL };
    /* per entity ID, how many of the playback's outputs it feeds on the stream's path: filled by
       uacCountStreamReach(), read by the output searches */
    UBYTE reach[UAC_ENTITY_IDS];
    struct UacTerminalList outputs = NoOutputs;   /* the output terminals the playback reaches */

    pair->upr_SingleOutput = UAC_NO_PORT;
    if(pair->upr_Playback)
    {
        UacEntityId playback = function->uf_Streams[UAC_INDEX(pair->upr_Playback)].usi_Terminal;

        uacReachedTerminals(function, playback, UACG_DOWNSTREAM, &outputs);
        uacCountStreamReach(function, playback, &outputs, reach);
        BOOL eachChosen = uacAddOutputPorts(build, pair, &outputs, reach);

        uacBindOutputLevel(build, pair, &outputs, reach, eachChosen);
        pair->upr_Levels[UACH_MONITOR] = build->umb_Monitor;
    }
    if(pair->upr_Record)
    {
        uacAddInputPorts(build, pair);
        uacBindInputLevel(build, pair);
    }
    uacAddPairModes(build, pair);
    if(build->umb_Map)
    {
        build->umb_Map->upm_Pairs[build->umb_Pairs] = *pair;
    }
    build->umb_Pairs++;
}

/**
 * uacStreamDomain() - Give a stream's clock domain.
 * @build: the pass.
 * @stream: the stream.
 *
 * Return: the domain index + 1, 0 if its terminal has none.
 */
static UacDomainRef uacStreamDomain(const struct UacMapBuild *build, const struct UacStreamIf *stream)
{
    return build->umb_Clocks->uck_TerminalDomain[stream->usi_Terminal];
}

/**
 * uacFindRecordHalf() - Find a playback stream's record half (design §7.1):
 * its implicit-feedback partner, else the first unused record stream on its
 * clock domain.
 * @build: the pass.
 * @play: the playback stream.
 * @used: the streams taken, one bit per stream index.
 *
 * Return: the record stream's index + 1, 0 for none.
 */
static UacStreamRef uacFindRecordHalf(const struct UacMapBuild *build, const struct UacStreamIf *play,
                                      const UBYTE *used)
{
    const struct UacFunction *function = build->umb_Function;
    const struct UacAlt *alt = uacFirstUsable(function, play);
    struct UacStreamAlt partner = { .usa_Stream = NULL, .usa_Alt = NULL };

    if(alt && (uacSyncMode(function, play, alt, &partner) == UACY_IMPLICIT))
    {
        return (UacStreamRef) UAC_REF(partner.usa_Stream - function->uf_Streams);
    }
    for(ULONG i = 0; i < function->uf_StreamCount; i++)
    {
        const struct UacStreamIf *stream = &function->uf_Streams[i];

        if((stream->usi_Direction == UACDIR_IN) && !clsBitTest(used, i) &&
           uacFirstUsable(function, stream) && (uacStreamDomain(build, stream) == uacStreamDomain(build, play)))
        {
            return (UacStreamRef) UAC_REF(i);
        }
    }
    return 0;
}

/**
 * uacPairStream() - Make a pair of a stream not taken yet: a playback stream
 * with its record half, or a record stream on its own.
 * @build: the pass.
 * @index: the stream's index.
 * @used: the streams taken, one bit per stream index.
 */
static void uacPairStream(struct UacMapBuild *build, ULONG index, UBYTE *used)
{
    const struct UacFunction *function = build->umb_Function;
    const struct UacStreamIf *stream = &function->uf_Streams[index];
    BOOL input = stream->usi_Direction == UACDIR_IN;
    struct UacPair pair;

    if(clsBitTest(used, index) || !uacFirstUsable(function, stream) || !uacStreamDomain(build, stream) ||
       (build->umb_Pairs >= UAC_MAX_PAIRS))
    {
        return;
    }
    memset(&pair, 0, sizeof(pair));
    pair.upr_Playback = input ? 0 : (UacStreamRef) UAC_REF(index);
    pair.upr_Record = input ? (UacStreamRef) UAC_REF(index) : uacFindRecordHalf(build, stream, used);
    pair.upr_Domain = uacStreamDomain(build, stream);
    clsBitSet(used, index);
    if(pair.upr_Record)
    {
        clsBitSet(used, UAC_INDEX(pair.upr_Record));
    }
    uacAddPair(build, &pair);
}

/**
 * uacAddPairs() - Pair the streams and add each pair (design §7.1):
 * playback streams with their record halves, lowest interfaces first, then
 * each record stream left over on its own. The monitor is the function's,
 * bound once for them all.
 * @build: the pass.
 */
static void uacAddPairs(struct UacMapBuild *build)
{
    /* the playback streams first, each taking its record half; then the record streams left over */
    static const enum UacDirection Order[] = { UACDIR_OUT, UACDIR_IN };
    const struct UacFunction *function = build->umb_Function;
    UBYTE used[CLS_BIT_BYTES(UAC_INTERFACE_NUMBERS)] = { 0 };

    uacBindMonitorLevel(build, &build->umb_Monitor);
    for(ULONG pass = 0; pass < CLS_COUNT(Order); pass++)
    {
        for(ULONG i = 0; i < function->uf_StreamCount; i++)
        {
            if(function->uf_Streams[i].usi_Direction == Order[pass])
            {
                uacPairStream(build, i, used);
            }
        }
    }
}

/**
 * uacGiveUnit() - Give the rows a level, mute or choice drives to an owner:
 * a master's row alone; a channel's row and every channel of its unit with
 * it, as on a unit without a master the value goes on each (uacUnitRow(),
 * uacSetUnit()).
 * @function: the model.
 * @map: the map, its owners set by the control first (uacSetOwners()).
 * @row: the row + 1, 0 for none.
 * @owner: the UACN_* owner.
 *
 * A row nobody may write, read-only or left alone, stays nobody's: the
 * searches never give one out, but a unit can have one among its channels.
 */
static void uacGiveUnit(const struct UacFunction *function, struct UacPortMap *map, UacRowRef row, enum UacOwner owner)
{
    /* nothing bound: nothing to give */
    if(!row)
    {
        return;
    }
    ULONG given = UAC_INDEX(row);   /* the row's index in the control table and the owners */
    const struct UacControl *bound = &function->uf_Controls[given];
    const struct UacEntity *unit = uacFindEntity(function, bound->uct_Entity);
    ULONG end = unit->ue_FirstControl + unit->ue_ControlCount;

    /* the unit's rows are among its entity's, which lie together in the control table */
    for(ULONG i = unit->ue_FirstControl; i < end; i++)
    {
        const struct UacControl *control = &function->uf_Controls[i];
        /* a channel's row brings its unit's other channels of the same kind; a master's brings none */
        BOOL channel = !uacIsMaster(bound) && !uacIsMaster(control) && (control->uct_Kind == bound->uct_Kind);

        /* the row itself or one of its unit's, unless the first pass made it nobody's */
        if(((i == given) || channel) && (map->upm_Owners[i] != UACN_NOBODY))
        {
            map->upm_Owners[i] = owner;
        }
    }
}

/**
 * uacGiveLevel() - Give AHI the rows one of its levels drives: every control
 * the level is written to, and the mute AHI's 0 sets.
 * @function: the model.
 * @map: the map.
 * @level: the level.
 */
static void uacGiveLevel(const struct UacFunction *function, struct UacPortMap *map, const struct UacLevel *level)
{
    for(ULONG i = 0; i < level->ulv_ControlCount; i++)
    {
        uacGiveUnit(function, map, map->upm_LevelControls[level->ulv_FirstControl + i], UACN_AHI);
    }
    uacGiveUnit(function, map, level->ulv_Mute, UACN_AHI);
}

/**
 * uacSetPortOwners() - Give the rows the output and input choices drive to
 * their owners: branch mutes to the class, selectors to AHI.
 * @function: the model.
 * @map: the map.
 */
static void uacSetPortOwners(const struct UacFunction *function, struct UacPortMap *map)
{
    for(ULONG i = 0; i < map->upm_PortCount; i++)
    {
        const struct UacPort *port = &map->upm_Ports[i];

        /* an output's branch mute: the class switches the outputs by it (0 when outputs aren't switched) */
        uacGiveUnit(function, map, port->upt_Mute, UACN_CLASS);
        /* a pin input: AHI's Input sets the selector to the pin. Every pin names the same selector: giving it
           again changes nothing */
        if(port->upt_Kind == UAPK_PIN)
        {
            uacGiveUnit(function, map, uacControlRow(function, port->upt_Entity, UACC_SELECTOR, 0), UACN_AHI);
        }
    }
}

/**
 * uacSetOwners() - Give every control row its owner (design §12.1), in
 * three passes, each over what the one before set: by the control itself;
 * then what AHI's levels drive; then what the choices drive.
 * @function: the model.
 * @map: the filled map.
 *
 * The first pass makes a row nobody's when it is read-only or left alone by
 * the quirk set (behaviour §10), the class's when it is a clock selector or
 * rate, else the user's. The other two never take a row from nobody.
 */
static void uacSetOwners(const struct UacFunction *function, struct UacPortMap *map)
{
    /* by the control itself: nobody for what can't be written, the class for the clock, the user for the rest */
    for(ULONG i = 0; i < function->uf_ControlCount; i++)
    {
        const struct UacControl *control = &function->uf_Controls[i];
        BOOL writable = (control->uct_Access & UACA_WRITE) && !uacQuirkLeavesAlone(&function->uf_Quirks, control);
        BOOL clock = (control->uct_Kind == UACC_CLOCK_SELECTOR) || (control->uct_Kind == UACC_CLOCK_FREQUENCY);

        map->upm_Owners[i] = !writable ? UACN_NOBODY : clock ? UACN_CLASS : UACN_USER;
    }
    /* AHI's levels: each pair's output, input and monitor level (a monitor no pair plays with stays the user's) */
    for(ULONG i = 0; i < map->upm_PairCount; i++)
    {
        for(ULONG level = 0; level < UACH_LEVELS; level++)
        {
            uacGiveLevel(function, map, &map->upm_Pairs[i].upr_Levels[level]);
        }
    }
    /* the choices: branch mutes and selectors */
    uacSetPortOwners(function, map);
}

/**
 * uacLayOutMap() - Lay the map's arrays out after its header.
 * @build: a counted pass.
 * @function: the model, for the owners' count.
 * @map: the map to point at its arrays, or NULL to size it only.
 *
 * Return: the size of the whole map.
 */
static ULONG uacLayOutMap(const struct UacMapBuild *build, const struct UacFunction *function, struct UacPortMap *map)
{
    ULONG pairs = clsAlign(sizeof(struct UacPortMap), UAC_MAP_ALIGN);
    ULONG modes = pairs + clsAlign(build->umb_Pairs * sizeof(struct UacPair), UAC_MAP_ALIGN);
    ULONG ports = modes + clsAlign(build->umb_Modes * sizeof(struct UacMode), UAC_MAP_ALIGN);
    ULONG rates = ports + clsAlign(build->umb_Ports * sizeof(struct UacPort), UAC_MAP_ALIGN);
    ULONG names = rates + clsAlign(build->umb_Rates * sizeof(ULONG), UAC_MAP_ALIGN);
    ULONG controls = names + clsAlign(build->umb_Ports * UAC_NAME_LENGTH, UAC_MAP_ALIGN);
    ULONG owners = controls + clsAlign(build->umb_LevelControls * sizeof(UacRowRef), UAC_MAP_ALIGN);
    ULONG size = owners + clsAlign(function->uf_ControlCount * sizeof(enum UacOwner), UAC_MAP_ALIGN);
    UBYTE *base = (UBYTE *) map;

    if(map)
    {
        map->upm_Pairs = (struct UacPair *) (base + pairs);
        map->upm_Modes = (struct UacMode *) (base + modes);
        map->upm_Ports = (struct UacPort *) (base + ports);
        map->upm_Rates = (ULONG *) (base + rates);
        map->upm_PortNames = (char (*)[UAC_NAME_LENGTH]) (base + names);
        map->upm_LevelControls = (UacRowRef *) (base + controls);
        map->upm_Owners = (enum UacOwner *) (base + owners);
        map->upm_Size = size;
    }
    return size;
}

/**
 * uacPortMap() - Build a function's port map (design §7).
 * @function: the model.
 * @clocks: its clock table.
 * @unit: the binding's unit number, 0 to 15, for the AudioIDs.
 * @out: the map to fill, or NULL to count only.
 * @room: the size of @out.
 *
 * Return: the size the map needs. @out is filled only when it is at least
 * that big.
 */
ULONG uacPortMap(const struct UacFunction *function, const struct UacClockTable *clocks, UacUnitNumber unit,
                 struct UacPortMap *out, ULONG room)
{
    struct UacMapBuild count = { .umb_Function = function, .umb_Clocks = clocks, .umb_Map = NULL, .umb_Unit = unit };

    uacAddPairs(&count);
    ULONG size = uacLayOutMap(&count, function, NULL);

    if(!out || (room < size))
    {
        return size;
    }
    struct UacMapBuild fill = { .umb_Function = function, .umb_Clocks = clocks, .umb_Map = out, .umb_Unit = unit };

    memset(out, 0, size);
    uacLayOutMap(&count, function, out);
    uacAddPairs(&fill);
    out->upm_PairCount = (UWORD) fill.umb_Pairs;
    out->upm_ModeCount = (UWORD) fill.umb_Modes;
    out->upm_PortCount = (UWORD) fill.umb_Ports;
    out->upm_RateCount = (UWORD) fill.umb_Rates;
    out->upm_LevelControlCount = (UWORD) fill.umb_LevelControls;
    out->upm_Unit = unit;
    uacSetOwners(function, out);
    for(ULONG i = 0; i < out->upm_PortCount; i++)
    {
        uacPortName(function, &out->upm_Ports[i], out->upm_PortNames[i], UAC_NAME_LENGTH);
    }
    return size;
}
