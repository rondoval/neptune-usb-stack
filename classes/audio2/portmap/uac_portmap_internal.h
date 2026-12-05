#ifndef UAC_PORTMAP_INTERNAL_H
#define UAC_PORTMAP_INTERNAL_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the port map's own types and calls
 *----------------------------------------------------------------------------
 * Pure. Between the port map's files only (design §7); uac_portmap.h has
 * the terms. The parts: uac_portmap.c builds the map (pairs, owners, the
 * two passes), uac_portmap_graph.c answers questions about the graph,
 * uac_portmap_choices.c adds the outputs, the inputs and AHI's levels,
 * uac_portmap_modes.c the modes and their rates, uac_portmap_names.c names
 * ports and modes.
 */

#include "model/uac_graph.h"
#include "portmap/uac_portmap.h"

#define UAC_MAX_TERMINALS   16     /* terminals a UacTerminalList holds; a walk that finds more keeps the first */
#define UAC_STEREO          2      /* channels in a channel pair */
#define UAC_REACH_ONE       1      /* one output: as us_Most, an output's own branch; as us_Least, any output */
#define UAC_REACH_ANY       0xff   /* as us_Most: no limit */

/* One pass of the port map, and how far it got. uacPortMap() runs two:
   the count pass (umb_Map NULL) runs every rule and only counts, which
   sizes the map; the fill pass runs the same rules again and writes each
   pair, mode, port, rate and level control at the index the counts give */
struct UacMapBuild
{
    const struct UacFunction *umb_Function;  /* the model the map is built from */
    const struct UacClockTable *umb_Clocks;  /* the clock table: each stream's clock domain and its rates */
    struct UacPortMap *umb_Map;              /* the map being filled; NULL in the count pass */
    ULONG umb_Pairs;                         /* pairs added so far: the next pair's index in upm_Pairs */
    ULONG umb_Modes;                         /* modes added so far, over all pairs: the next one's index */
    ULONG umb_Ports;                         /* ports added so far, over all pairs: the next one's index */
    ULONG umb_Rates;                         /* rates added so far, over all modes: the next one's index */
    ULONG umb_LevelControls;                 /* level controls added so far, over all levels: the next one's index */
    struct UacLevel umb_Monitor;             /* the function's monitor, bound before the first pair and given to
                                                every pair that plays */
    UacUnitNumber umb_Unit;                  /* the binding's unit number, 0 to 15, for the AudioIDs */
};

/* Terminals a walk or a scan collected: the output terminals a playback
   stream reaches, the input terminals behind a record stream or a selector
   pin, or every terminal of a kind that is not USB streaming */
struct UacTerminalList
{
    enum UacEntityKind utl_Kind;             /* the kind collected: UACE_INPUT_TERMINAL or UACE_OUTPUT_TERMINAL */
    UBYTE utl_Count;                         /* how many, in utl_ID; at most UAC_MAX_TERMINALS */
    UacEntityId utl_ID[UAC_MAX_TERMINALS];   /* their IDs, in the order found: the first is the single output, or the
                                                input a choice is named after */
};

/* A search along one walk for the first entity that has a control of a
   kind (uacFindControlEntity()). The walk goes no further past an entity
   that feeds too few or too many outputs, or is of us_StopKind with a
   choice of sources; it goes on through an entity us_Passed marks, but
   never finds it. The port map's searches:
   the volume that feeds every output (us_Least = all of them); an output's
   own mute or volume (one output exactly, on the playback stream's path:
   uacCountStreamReach() counts nothing off it); the input gain below the
   selector (us_StopKind); the monitor (feeds an output, off the streams'
   paths) */
struct UacSearch
{
    const struct UacFunction *us_Function;   /* the model */
    const UBYTE *us_Reach;                   /* per entity ID, how many of the collected outputs it feeds
                                                (uacCountReach(), or uacCountStreamReach(): 0 off a stream's
                                                path); NULL: no condition on it */
    const UBYTE *us_Passed;                  /* per entity ID, nonzero: walked through but never found; NULL: none */
    UBYTE us_Least;                          /* the fewest outputs an entity must feed for the walk to pass it */
    UBYTE us_Most;                           /* the most it may feed; UAC_REACH_ANY: no limit */
    enum UacControlKind us_Kind;             /* the control kind looked for; uacFindControlEntity() sets it */
    enum UacEntityKind us_StopKind;          /* an entity kind the walk doesn't pass when it has more than one
                                                source, such as the selector; UACE_NONE: none */
    UacEntityId us_Found;                    /* the result: the entity found, 0 for none */
};

/* uac_portmap_graph.c: questions about the graph */
void uacReachedTerminals(const struct UacFunction *function, UacEntityId start, enum UacGraphDirection direction,
                         struct UacTerminalList *ends);
void uacDeviceTerminals(const struct UacFunction *function, enum UacEntityKind kind, struct UacTerminalList *ends);
void uacMarkStreamPaths(const struct UacFunction *function, UBYTE *marks);
void uacCountReach(const struct UacFunction *function, const struct UacTerminalList *outputs, UBYTE *reach);
void uacCountStreamReach(const struct UacFunction *function, UacEntityId start, const struct UacTerminalList *outputs,
                         UBYTE *reach);
UacEntityId uacFindControlEntity(struct UacSearch *search, UacEntityId start, enum UacGraphDirection direction,
                                 enum UacControlKind kind);
UacRowRef uacControlRow(const struct UacFunction *function, UacEntityId entity, enum UacControlKind kind,
                        UacChannel channel);
UacEntityId uacRoleEntity(const struct UacFunction *function, enum UacRole role);
UacRowRef uacUnitRow(const struct UacFunction *function, UacEntityId entity, enum UacControlKind kind);
UacRowRef uacFindBranchControl(const struct UacFunction *function, UacEntityId output, const UBYTE *reach,
                               enum UacControlKind kind);
UacEntityId uacFirstSelector(const struct UacFunction *function, UacEntityId terminal);
UacEntityId uacPinTerminal(const struct UacFunction *function, const struct UacEntity *selector, UacPin pin);

/* uac_portmap_choices.c: outputs, inputs and AHI's levels */
BOOL uacAddOutputPorts(struct UacMapBuild *build, struct UacPair *pair, const struct UacTerminalList *outputs,
                       const UBYTE *reach);
void uacBindOutputLevel(struct UacMapBuild *build, struct UacPair *pair, const struct UacTerminalList *outputs,
                        const UBYTE *reach, BOOL eachChosen);
void uacAddInputPorts(struct UacMapBuild *build, struct UacPair *pair);
void uacBindInputLevel(struct UacMapBuild *build, struct UacPair *pair);
void uacBindMonitorLevel(struct UacMapBuild *build, struct UacLevel *level);

/* uac_portmap_modes.c: modes and their rates */
void uacAddPairModes(struct UacMapBuild *build, struct UacPair *pair);

#endif /* UAC_PORTMAP_INTERNAL_H */
