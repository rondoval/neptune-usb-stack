#ifndef UAC_PORTMAP_H
#define UAC_PORTMAP_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the port map
 *----------------------------------------------------------------------------
 * Pure (design §7): pairs of streams, the AHI modes of each with their
 * AudioIDs and rates, the outputs and inputs AHI chooses between, the
 * controls bound to AHI's levels, and the owner of every control. Built at
 * bind in two passes (count, fill) and read-only afterwards.
 *
 * Terms:
 *  - Entity: a node of the function's audio graph, named by its ID: a
 *    terminal or a unit. Audio flows from each entity's sources to it.
 *  - Terminal: where audio enters the function (an input terminal) or leaves
 *    it (an output terminal). A USB streaming terminal is the end of a stream
 *    the host plays or records; the others are the device's jacks, speakers
 *    and microphones.
 *  - Unit: works on the audio between terminals. A feature unit carries
 *    controls such as mute and volume, per channel and on the master
 *    (channel 0); a selector unit passes one of its sources (its pins); a
 *    mixer unit mixes its sources.
 *  - Upstream: towards the sources; downstream: towards the output terminals.
 *  - Reach: how many of the outputs a walk collected an entity feeds; for a
 *    playback stream's outputs, counted only on the stream's path. An
 *    output's branch is the entities on that path that feed it and no other
 *    output: the first mute there switches that output on and off.
 *  - Pair: a playback stream and its record half, a record stream on the same
 *    clock domain; AHI's modes of the pair play the one and record from the
 *    other. A record stream left over is a record-only pair.
 *  - Mode: one of AHI's audio modes, named by its AudioID.
 *  - Level: one of AHI's three gains (output volume, input gain, monitor
 *    volume) and the controls it drives.
 *  - Port: an output or input choice AHI offers.
 *  - Owner: the one writer of a control (design §12.1): AHI, the class, the
 *    user on the Controls page, or nobody.
 *  - Row: a control's index in the model's control table (uf_Controls),
 *    which is also its index in the control cache. A field that holds a
 *    "row + 1" uses 0 for "no control".
 *
 * Every array the map points at sits in the map's one allocation, after its
 * header, and is shared by all pairs: a pair, a mode or a level names its
 * part of an array by a first index and a count.
 */

#include "clock/uac_clock.h"

/* AudioID = UAC_AUDIO_ID_BASE | unit << 12 | pair << 8 | mode (arch §10.1) */
#define UAC_AUDIO_ID_BASE   0x0adc0000   /* the class's AudioIDs */
#define UAC_UNIT_SHIFT      12           /* bits 12-15: the binding's unit number */
#define UAC_UNIT_MASK       0x0f         /* the unit field, after UAC_UNIT_SHIFT */
#define UAC_PAIR_SHIFT      8            /* bits 8-11: the pair's index in the map */
#define UAC_MAX_PAIRS       16           /* pairs one map holds: the pair field's values */
#define UAC_MAX_MODES       32           /* modes one pair may have: the mode field's values */
#define UAC_NO_PORT         0xff         /* in upr_SingleOutput: the stream reaches no output terminal */

/* The unit an AudioID names */
#define UAC_AUDIO_ID_UNIT(audioID)  ((UBYTE) (((audioID) >> UAC_UNIT_SHIFT) & UAC_UNIT_MASK))

/* What a mode plays and records (design §7.2). HiFi modes take AHI's 32-bit
   samples and send them at the device's highest resolution; the others take
   16-bit samples. Every mode of a pair with a record half also records, as
   16-bit stereo */
enum UacModeKind : UBYTE
{
    UACM_MONO,               /* one channel, 16 bit */
    UACM_MONO_HIFI,          /* one channel, HiFi */
    UACM_STEREO,             /* two channels, 16 bit */
    UACM_STEREO_HIFI,        /* two channels, HiFi */
    UACM_SURROUND,           /* 7.1, HiFi (AHIDB_MultiChannel) */
    UACM_RECORD,             /* records only: a record-only pair's one mode */
    UACM_KINDS
};

/* AHI's three gains, each bound to the controls it drives (design §11.5);
   the index of a pair's upr_Levels */
enum UacLevelKind : UBYTE
{
    UACH_OUTPUT,             /* AHI's output volume */
    UACH_INPUT,              /* AHI's input gain */
    UACH_MONITOR,            /* AHI's monitor volume: an input heard straight on an output */
    UACH_LEVELS
};

/* What choosing a port does */
enum UacPortKind : UBYTE
{
    UAPK_TERMINAL,           /* an output: its branch mute on, the others' off; an input: the one there is */
    UAPK_ALL,                /* every output's branch mute on, or AHI's stereo on every channel pair */
    UAPK_PAIR,               /* AHI's stereo played to, or recorded from, one channel pair of the stream */
    UAPK_CHANNEL,            /* one channel of the record stream, recorded as mono on both sides */
    UAPK_PIN                 /* an input: the selector unit passes this pin to the record stream */
};

/* One output or input choice AHI offers (AHIDB_Output, AHIDB_Input), and
   what it drives on the device. A pair's choices are runs of upm_Ports. A
   channel choice names its channel, a pin its pin, in the same byte */
struct UacPort
{
    UacRowRef upt_Mute;        /* an output terminal, when outputs are switched: the first mute on its own branch,
                                  which the class sets off when it is chosen and on when another is (row + 1, a
                                  unit's as struct UacLevel says); 0: none */
    enum UacPortKind upt_Kind; /* what choosing it does */
    UacEntityId upt_Entity;    /* a terminal: the terminal's ID; a pin: the selector's; a channel choice or "All":
                                  the stream's USB streaming terminal */
    union
    {
        UBYTE upt_Channel;     /* a channel pair: its first channel, from 0; a channel: that channel; else 0 */
        UacPin upt_Pin;        /* a pin: the pin's number, from 1 */
    };
    UacEntityId upt_Terminal;  /* the terminal it is named after: a terminal's own ID, or the input terminal behind a
                                  pin (0: none found) */
};

/* What one of AHI's gains goes on (design §7.3) */
enum UacLevelTarget : UBYTE
{
    UACLT_NONE,              /* nothing: the level does nothing, and AHI's range for it answers 1.0 to 1.0 */
    UACLT_CONTROL,           /* one control the whole level passes: a volume or input gain, with its unit's mute */
    UACLT_OWN_VOLUMES,       /* output only: no volume feeds every output, so the level goes on each output's own
                                volume, the first on its branch, all at once */
    UACLT_SOFTWARE           /* output only: no volume at all, so the converter multiplies the samples by the level */
};

/* The controls one of AHI's gains is written to, as the port map bound
   them: a list, so a level on one control and a level on several read the
   same way. UACLT_CONTROL lists its one control; UACLT_OWN_VOLUMES one per
   output, in the order of the output choices; the others none. Each is a
   unit's row: a master's (channel 0) takes the level alone; a channel's, on
   a unit without a master, stands for every channel of its unit, and the
   level goes on each. A port's mute is a unit's row in the same way */
struct UacLevel
{
    UWORD ulv_FirstControl;         /* the first of its controls in upm_LevelControls */
    UBYTE ulv_ControlCount;         /* its controls, from ulv_FirstControl; 0: none (UACLT_NONE, UACLT_SOFTWARE) */
    enum UacLevelTarget ulv_Target; /* what the level goes on */
    UacRowRef ulv_Mute;             /* UACLT_CONTROL: the same unit's mute, its master's, else channel 1's, apart
                                       from where the control is (row + 1); AHI's 0 sets it, any other level clears
                                       it; 0: none */
};

/* One of AHI's audio modes: what AHI's database lists, and what an
   AllocAudio of its AudioID opens */
struct UacMode
{
    ULONG umd_AudioID;         /* the ID AHI knows the mode by (UAC_AUDIO_ID_BASE and its fields) */
    UWORD umd_FirstRate;       /* the first of its rates in upm_Rates */
    UWORD umd_RateCount;       /* its rates, from umd_FirstRate; at least 1, as a mode with none is left out */
    enum UacModeKind umd_Kind; /* what it plays and records */
    UacPairIndex umd_Pair;     /* the pair it opens, by its index in upm_Pairs */
    UBYTE umd_Bits;            /* AHIDB_Bits: 16, or for HiFi and 7.1 the device's highest resolution */
    UBYTE umd_Pad;             /* padding: rounds the size up to a multiple of four bytes */
};

/* The streams one AHI unit's modes run together, and everything AHI is
   offered for them: modes, output and input choices, the controls its gains
   drive. A pair's index is its AudioIDs' pair field */
struct UacPair
{
    struct UacLevel upr_Levels[UACH_LEVELS];  /* the controls each of AHI's gains drives, by UACH_* */
    UacStreamRef upr_Playback;     /* the stream it plays to, by its index in uf_Streams + 1; 0: a record-only pair */
    UacStreamRef upr_Record;       /* its record half, by its index in uf_Streams + 1; 0: the pair only plays */
    UacDomainRef upr_Domain;       /* the clock domain both streams run on, by its index in the clock table + 1 */
    UacModeIndex upr_FirstMode;    /* the first of its modes in upm_Modes */
    UBYTE upr_ModeCount;           /* its modes, from upr_FirstMode, at most UAC_MAX_MODES; 0: no mode had a rate the
                                      streams carry, so AHI never sees the pair */
    UacPortIndex upr_FirstOutput;  /* the first of its stereo modes' output choices in upm_Ports */
    UBYTE upr_OutputCount;         /* those choices, from upr_FirstOutput; 0: none (a record-only pair, or a stream
                                      of one or two channels that reaches no output terminal) */
    UacPortIndex upr_SingleOutput; /* the port of the first output terminal the stream reaches: the one output choice
                                      of its mono and 7.1 modes; UAC_NO_PORT: none */
    UacPortIndex upr_FirstInput;   /* the first of its input choices in upm_Ports */
    UBYTE upr_InputCount;          /* those choices, from upr_FirstInput; 0: no record half, or no input to name */
};

#define UAC_NAME_LENGTH 32   /* the room an output or input choice's name gets, NUL included: AHI's and the dump's */
#define UAC_MODE_NAME   64   /* the room a mode's name in AHI's database gets, NUL included */

/* The port map: the header of one allocation that holds its arrays too.
   Built once at bind (uacPortMap()), read-only afterwards */
struct UacPortMap
{
    struct UacPair *upm_Pairs;     /* the pairs, upm_PairCount of them */
    struct UacMode *upm_Modes;     /* every pair's modes, pair after pair, upm_ModeCount of them */
    struct UacPort *upm_Ports;     /* every pair's output then input choices, pair after pair, upm_PortCount */
    ULONG *upm_Rates;              /* every mode's rates in Hz, mode after mode, each mode's ascending; upm_RateCount */
    char (*upm_PortNames)[UAC_NAME_LENGTH];  /* each port's name, as AHI gets it (uacPortName()), by its index */
    UacRowRef *upm_LevelControls;  /* every level's controls (row + 1, never 0), level after level;
                                      upm_LevelControlCount. The monitor's are listed once, for every pair */
    enum UacOwner *upm_Owners;     /* who may write each control, by its row (no + 1 here) */
    ULONG upm_Size;                /* bytes of the whole allocation: the header and its arrays */
    UWORD upm_PairCount;           /* in upm_Pairs, at most UAC_MAX_PAIRS */
    UWORD upm_ModeCount;           /* in upm_Modes */
    UWORD upm_PortCount;           /* in upm_Ports */
    UWORD upm_RateCount;           /* in upm_Rates */
    UWORD upm_LevelControlCount;   /* in upm_LevelControls */
    UacUnitNumber upm_Unit;        /* the binding's unit number, 0 to 15: the AudioIDs' unit field */
    UBYTE upm_Pad;                 /* padding: rounds the size up to a multiple of four bytes */
};

ULONG uacPortMap(const struct UacFunction *function, const struct UacClockTable *clocks, UacUnitNumber unit,
                 struct UacPortMap *out, ULONG room);

ULONG uacPortName(const struct UacFunction *function, const struct UacPort *port, char *buffer, ULONG size);
ULONG uacModeName(const struct UacFunction *function, const struct UacPortMap *map, const struct UacMode *mode,
                  char *buffer, ULONG size);

#endif /* UAC_PORTMAP_H */
