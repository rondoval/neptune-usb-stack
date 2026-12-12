/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: what the class calls things
 *----------------------------------------------------------------------------
 * Pure (design §14.7). See uac_names.h.
 *
 * A device can name its terminals and units with string descriptors
 * (iTerminal, iFeature...) and its channels with a cluster's iChannelNames.
 * What it doesn't name is named here from what the descriptors say: a
 * terminal by its type (Termt 2.0), a unit by its kind and the terminals it
 * lies between, a channel by its position in the cluster (ADC 2.0 §4.1).
 */

#include <string.h>

#include "model/uac_names.h"
#include "common/cls_count.h"
#include "model/uac_graph.h"
#include "model/uac_kinds.h"
#include "model/uac_wire.h"

#define UAC_NAMED_TERMINALS 4      /* the terminals a unit's name lists on each side; more are "..." */
#define UAC_CLOCK_TYPE      0x03   /* a clock source's bmAttributes D1..0: 0 external, else internal (§4.7.2.1) */

/* Names for terminal types (Termt 2.0), in our words; then by class */
static const struct
{
    UWORD utn_Type;          /* a TERMT_* type, or a class's */
    const char *utn_Name;    /* what the window and AHI show */
} TerminalNames[] =
{
    { TERMT_MICROPHONE, "Microphone" }, { TERMT_DESKTOP_MICROPHONE, "Desktop microphone" },
    { TERMT_PERSONAL_MICROPHONE, "Headset microphone" }, { TERMT_MICROPHONE_ARRAY, "Microphone array" },
    { TERMT_OUTPUT_SPEAKER, "Speakers" }, { TERMT_HEADPHONES, "Headphones" },
    { TERMT_DESKTOP_SPEAKER, "Desktop speakers" }, { TERMT_ROOM_SPEAKER, "Room speakers" },
    { TERMT_LOW_FREQUENCY_SPEAKER, "Subwoofer" }, { TERMT_HEADSET, "Headset" },
    { TERMT_ANALOG_CONNECTOR, "Analog" }, { TERMT_DIGITAL_INTERFACE, "Digital" }, { TERMT_LINE_CONNECTOR, "Line" },
    { TERMT_SPDIF_INTERFACE, "S/PDIF" }, { TERMT_ADAT_LIGHTPIPE, "ADAT" },
    { TERMT_INPUT_CLASS, "Input" }, { TERMT_OUTPUT_CLASS, "Output" }, { TERMT_BIDIRECTIONAL_CLASS, "Headset" },
    { TERMT_TELEPHONY_CLASS, "Telephone" }, { TERMT_EXTERNAL_CLASS, "External" },
    { TERMT_EMBEDDED_CLASS, "Embedded" },
};

/* What each kind of entity is called when it has no string of its own */
static const char *const EntityWords[UACE_KINDS] =
{
    [UACE_NONE] = "Entity",
    [UACE_INPUT_TERMINAL] = "Input terminal",
    [UACE_OUTPUT_TERMINAL] = "Output terminal",
    [UACE_MIXER] = "Mixer unit",
    [UACE_SELECTOR] = "Selector unit",
    [UACE_FEATURE] = "Feature unit",
    [UACE_CLOCK_SOURCE] = "Clock source",
    [UACE_CLOCK_SELECTOR] = "Clock selector",
    [UACE_CLOCK_MULTIPLIER] = "Clock multiplier",
    [UACE_RATE_CONVERTER] = "Rate converter",
    [UACE_EFFECT] = "Effect unit",
    [UACE_PROCESSING] = "Processing unit",
    [UACE_EXTENSION] = "Extension unit",
};

/* The channel positions in words (ADC 2.0 §4.1); NULL: no position */
static const char *const PositionWords[UACP_POSITIONS] =
{
    [UACP_UNKNOWN] = NULL,
    [UACP_FL] = "Front left",
    [UACP_FR] = "Front right",
    [UACP_FC] = "Front centre",
    [UACP_LFE] = "Low frequency effects",
    [UACP_BL] = "Back left",
    [UACP_BR] = "Back right",
    [UACP_FLC] = "Front left of centre",
    [UACP_FRC] = "Front right of centre",
    [UACP_BC] = "Back centre",
    [UACP_SL] = "Side left",
    [UACP_SR] = "Side right",
    [UACP_TC] = "Top centre",
    [UACP_TFL] = "Top front left",
    [UACP_TFC] = "Top front centre",
    [UACP_TFR] = "Top front right",
    [UACP_TBL] = "Top back left",
    [UACP_TBC] = "Top back centre",
    [UACP_TBR] = "Top back right",
    [UACP_TFLC] = "Top front left of centre",
    [UACP_TFRC] = "Top front right of centre",
    [UACP_LLFE] = "Left low frequency effects",
    [UACP_RLFE] = "Right low frequency effects",
    [UACP_TSL] = "Top side left",
    [UACP_TSR] = "Top side right",
    [UACP_BOTTOM_C] = "Bottom centre",
    [UACP_BLC] = "Back left of centre",
    [UACP_BRC] = "Back right of centre",
    [UACP_MONO] = "Mono",
};

/* A graphic equalizer's bands by their centre frequency (ADC 2.0 Table 5-11), from UAC_EQ_FIRST_BAND */
static const char *const BandNames[UAC_EQ_BANDS] =
{
    "25 Hz", "31.5 Hz", "40 Hz", "50 Hz", "63 Hz", "80 Hz", "100 Hz", "125 Hz", "160 Hz", "200 Hz",
    "250 Hz", "315 Hz", "400 Hz", "500 Hz", "630 Hz", "800 Hz", "1 kHz", "1.25 kHz", "1.6 kHz", "2 kHz",
    "2.5 kHz", "3.15 kHz", "4 kHz", "5 kHz", "6.3 kHz", "8 kHz", "10 kHz", "12.5 kHz", "16 kHz", "20 kHz"
};

/* The terminals of one kind a walk reaches, for a unit's name */
struct UacNamedTerminals
{
    UacEntityId unt_ID[UAC_NAMED_TERMINALS];  /* the first ones found, in the walk's order */
    UBYTE unt_Count;                          /* how many of them */
    BOOL unt_More;                            /* the walk found more than fit */
    enum UacEntityKind unt_Kind;              /* the kind looked for: input or output terminals */
    UBYTE unt_Pad;                            /* padding: rounds the size up to a multiple of two bytes */
};

/**
 * uacTerminalTypeName() - Name a terminal type in words: the type's own
 * name, else its class's (Termt 2.0).
 * @type: the wTerminalType.
 *
 * Return: the name, or NULL for a type and class the table lacks.
 */
static const char *uacTerminalTypeName(UWORD type)
{
    const char *text = NULL;

    for(ULONG pass = 0; !text && (pass < 2); pass++)
    {
        for(ULONG i = 0; !text && (i < CLS_COUNT(TerminalNames)); i++)
        {
            text = (TerminalNames[i].utn_Type == type) ? TerminalNames[i].utn_Name : NULL;
        }
        type &= TERMT_TYPE_CLASS_MASK;
    }
    return text;
}

/**
 * uacTerminalName() - Name a terminal: its string, else its type in words.
 * @function: the model.
 * @terminal: the terminal ID.
 *
 * A USB streaming terminal, where the host's audio enters or leaves the
 * function, is "USB playback" as an input terminal and "USB recording" as
 * an output terminal.
 *
 * Return: the name; "Terminal" for a type and class the table lacks.
 */
const char *uacTerminalName(const struct UacFunction *function, UacEntityId terminal)
{
    const struct UacEntity *entity = uacFindEntity(function, terminal);
    const char *text = entity ? uacSetFindString(function->uf_Set, entity->ue_String) : NULL;
    UWORD type = entity ? entity->ue_TerminalType : 0;

    if(!text && ((type & TERMT_TYPE_CLASS_MASK) == TERMT_USB_CLASS))
    {
        return (entity->ue_Kind == UACE_INPUT_TERMINAL) ? "USB playback" : "USB recording";
    }
    text = text ? text : uacTerminalTypeName(type);
    return text ? text : "Terminal";
}

/**
 * uacNamedTerminalVisit() - Collect each terminal of the list's kind a walk
 * reaches, USB streaming ones too (a graph visitor).
 * @context: the UacNamedTerminals.
 * @entity: the entity reached.
 * @from: unused.
 *
 * Return: UACG_FOLLOW_ALL: the walk goes on past every entity.
 */
static LONG uacNamedTerminalVisit(APTR context, const struct UacEntity *entity, const struct UacEntity *from)
{
    struct UacNamedTerminals *terminals = context;

    (void) from;
    if(entity->ue_Kind != terminals->unt_Kind)
    {
        return UACG_FOLLOW_ALL;
    }
    if(terminals->unt_Count < UAC_NAMED_TERMINALS)
    {
        terminals->unt_ID[terminals->unt_Count++] = entity->ue_ID;
    }
    else
    {
        terminals->unt_More = TRUE;
    }
    return UACG_FOLLOW_ALL;
}

/**
 * uacCollectTerminals() - List the terminals a walk from a unit reaches: the
 * input terminals upstream, or the output terminals downstream.
 * @function: the model.
 * @unit: the unit to walk from.
 * @direction: UACG_UPSTREAM or UACG_DOWNSTREAM.
 * @terminals: the caller's, filled: the first UAC_NAMED_TERMINALS found,
 *             and whether there were more.
 */
static void uacCollectTerminals(const struct UacFunction *function, UacEntityId unit,
                                enum UacGraphDirection direction, struct UacNamedTerminals *terminals)
{
    struct UacVisitor visitor = { .uv_Visit = uacNamedTerminalVisit, .uv_Direction = direction,
                                  .uv_LoopPolicy = UACG_LOOP_SKIPS };

    memset(terminals, 0, sizeof(*terminals));
    terminals->unt_Kind = (direction == UACG_UPSTREAM) ? UACE_INPUT_TERMINAL : UACE_OUTPUT_TERMINAL;
    uacGraphWalk(function, unit, &visitor, terminals);
}

/**
 * uacWriteTerminals() - Write a list of terminals' names, joined by ", ",
 * and "..." when the walk found more than the list holds.
 * @function: the model.
 * @terminals: the list.
 * @strbuf: where the names go.
 */
static void uacWriteTerminals(const struct UacFunction *function, const struct UacNamedTerminals *terminals,
                              struct ClsStrBuf *strbuf)
{
    for(ULONG i = 0; i < terminals->unt_Count; i++)
    {
        clsStrBufText(strbuf, i ? ", " : "");
        clsStrBufText(strbuf, uacTerminalName(function, terminals->unt_ID[i]));
    }
    clsStrBufText(strbuf, terminals->unt_More ? ", ..." : "");
}

/**
 * uacNameBetween() - Write the terminals a unit lies between, after its kind
 * and ID: ": USB playback -> Speakers".
 * @function: the model.
 * @unit: the unit.
 * @strbuf: where it goes.
 *
 * The input terminals a walk upstream reaches come first, then the output
 * terminals a walk downstream reaches. With terminals on one side only,
 * the name says which: ": from Microphone", ": to Speakers"; with none,
 * nothing is written.
 */
static void uacNameBetween(const struct UacFunction *function, UacEntityId unit, struct ClsStrBuf *strbuf)
{
    struct UacNamedTerminals inputs;
    struct UacNamedTerminals outputs;

    uacCollectTerminals(function, unit, UACG_UPSTREAM, &inputs);
    uacCollectTerminals(function, unit, UACG_DOWNSTREAM, &outputs);
    if(!inputs.unt_Count && !outputs.unt_Count)
    {
        return;
    }
    clsStrBufText(strbuf, !outputs.unt_Count ? ": from " : !inputs.unt_Count ? ": to " : ": ");
    uacWriteTerminals(function, &inputs, strbuf);
    clsStrBufText(strbuf, (inputs.unt_Count && outputs.unt_Count) ? " -> " : "");
    uacWriteTerminals(function, &outputs, strbuf);
}

/**
 * uacNameReached() - Write the names of the terminals a walk from an entity
 * reaches: the output terminals downstream, or the input terminals upstream;
 * the first UAC_NAMED_TERMINALS of them, joined by ", ", then "..." when
 * there are more. A USB streaming terminal's playback reaches "Speakers";
 * its recording comes from "Microphone".
 * @function: the model.
 * @from: the entity to walk from.
 * @direction: UACG_DOWNSTREAM or UACG_UPSTREAM.
 * @strbuf: where the names go; nothing when the walk reaches none.
 *
 * Return: how many terminals the names list.
 */
ULONG uacNameReached(const struct UacFunction *function, UacEntityId from, enum UacGraphDirection direction,
                     struct ClsStrBuf *strbuf)
{
    struct UacNamedTerminals terminals;

    uacCollectTerminals(function, from, direction, &terminals);
    uacWriteTerminals(function, &terminals, strbuf);
    return terminals.unt_Count;
}

/**
 * uacNameClockSource() - Name a clock source that has no string: by its
 * type (bmAttributes D1..0, ADC 2.0 §4.7.2.1) and ID.
 * @entity: the clock source.
 * @strbuf: where it goes: "Internal clock 9" or "External clock 9".
 */
static void uacNameClockSource(const struct UacEntity *entity, struct ClsStrBuf *strbuf)
{
    clsStrBufText(strbuf, (entity->ue_Attributes & UAC_CLOCK_TYPE) ? "Internal clock " : "External clock ");
    clsStrBufDecimal(strbuf, entity->ue_ID);
}

/**
 * uacNameEntity() - Name a terminal, unit or clock entity (design §14.7).
 * @function: the model.
 * @id: its ID.
 * @strbuf: where the name goes.
 *
 * An entity with a string of its own (iTerminal, iFeature, iClockSource...)
 * is named by it. Else a terminal is named by its type (uacTerminalName()),
 * a clock source by its type and ID, and a unit by its kind and ID, then
 * the terminals it lies between: "Feature unit 10: USB playback ->
 * Speakers".
 */
void uacNameEntity(const struct UacFunction *function, UacEntityId id, struct ClsStrBuf *strbuf)
{
    const struct UacEntity *entity = uacFindEntity(function, id);
    const char *text = entity ? uacSetFindString(function->uf_Set, entity->ue_String) : NULL;
    enum UacEntityKind kind = entity ? entity->ue_Kind : UACE_NONE;

    if(text)
    {
        clsStrBufText(strbuf, text);
    }
    else if((kind == UACE_INPUT_TERMINAL) || (kind == UACE_OUTPUT_TERMINAL))
    {
        clsStrBufText(strbuf, uacTerminalName(function, id));
    }
    else if(kind == UACE_CLOCK_SOURCE)
    {
        uacNameClockSource(entity, strbuf);
    }
    else
    {
        clsStrBufText(strbuf, EntityWords[kind]);
        clsStrBufChar(strbuf, ' ');
        clsStrBufDecimal(strbuf, id);
        if(!uacIsClockKind(kind))
        {
            uacNameBetween(function, id, strbuf);
        }
    }
}

/**
 * uacClusterVisit() - Stop at the first entity with a channel cluster of its
 * own (a graph visitor).
 * @context: the cluster's reference, set when found.
 * @entity: the entity reached.
 * @from: unused.
 *
 * Return: UACG_STOP at a cluster, else UACG_FOLLOW_ALL.
 */
static LONG uacClusterVisit(APTR context, const struct UacEntity *entity, const struct UacEntity *from)
{
    (void) from;
    if(!entity->ue_Cluster)
    {
        return UACG_FOLLOW_ALL;
    }
    *(UacClusterRef *) context = entity->ue_Cluster;
    return UACG_STOP;
}

/**
 * uacUnitCluster() - Find the cluster of the channels a unit carries: its
 * own, else the first a walk upstream finds (a feature unit has none of its
 * own, its channels are its source's).
 * @function: the model.
 * @unit: the unit.
 *
 * Return: the cluster, or NULL if the walk finds none.
 */
static const struct UacCluster *uacUnitCluster(const struct UacFunction *function, UacEntityId unit)
{
    static const struct UacVisitor Visitor = { .uv_Visit = uacClusterVisit, .uv_Direction = UACG_UPSTREAM,
                                               .uv_LoopPolicy = UACG_LOOP_SKIPS };
    UacClusterRef cluster = 0;

    uacGraphWalk(function, unit, &Visitor, &cluster);
    return uacFindCluster(function, cluster);
}

/**
 * uacNameClusterChannel() - Name a channel of a cluster: the cluster's name
 * for it (iChannelNames), else its position in words, else "Channel n".
 * @function: the model.
 * @cluster: the cluster, or NULL for none known.
 * @channel: the channel, from 1.
 * @strbuf: where the name goes.
 */
void uacNameClusterChannel(const struct UacFunction *function, const struct UacCluster *cluster, ULONG channel,
                           struct ClsStrBuf *strbuf)
{
    ULONG index = channel - 1;
    const char *text = cluster ? uacSetFindString(function->uf_Set, uacChannelString(cluster, index)) : NULL;
    BOOL placed = cluster && (index < cluster->ucl_Channels) && (index < UAC_MAX_CHANNELS);

    text = (text || !placed) ? text : PositionWords[cluster->ucl_Position[index]];
    if(text)
    {
        clsStrBufText(strbuf, text);
        return;
    }
    clsStrBufText(strbuf, "Channel ");
    clsStrBufDecimal(strbuf, (LONG) channel);
}

/**
 * uacNameChannel() - Name a feature unit's channel by the cluster of the
 * channels it carries (uacNameClusterChannel()).
 * @function: the model.
 * @unit: the feature unit.
 * @channel: the channel, from 1.
 * @strbuf: where the name goes.
 */
static void uacNameChannel(const struct UacFunction *function, UacEntityId unit, ULONG channel,
                           struct ClsStrBuf *strbuf)
{
    uacNameClusterChannel(function, uacUnitCluster(function, unit), channel, strbuf);
}

/**
 * uacNameCrosspoint() - Name a mixer's crosspoint by the channels it joins:
 * "Input 2 to output 1".
 * @function: the model.
 * @mixer: the mixer unit.
 * @crosspoint: the crosspoint's number, from 0: bmMixerControls is stored
 *              row after row, one row per input channel and one bit per
 *              output channel in it (ADC 2.0 §4.7.2.6).
 * @strbuf: where the name goes; "Crosspoint n" for a mixer whose output
 *          channels aren't known.
 */
static void uacNameCrosspoint(const struct UacFunction *function, UacEntityId mixer, ULONG crosspoint,
                              struct ClsStrBuf *strbuf)
{
    const struct UacEntity *entity = uacFindEntity(function, mixer);
    const struct UacCluster *cluster = entity ? uacFindCluster(function, entity->ue_Cluster) : NULL;
    ULONG outputs = cluster ? cluster->ucl_Channels : 0;

    if(!outputs)
    {
        clsStrBufText(strbuf, "Crosspoint ");
        clsStrBufDecimal(strbuf, (LONG) crosspoint);
        return;
    }
    clsStrBufText(strbuf, "Input ");
    clsStrBufDecimal(strbuf, (LONG) (crosspoint / outputs + 1));
    clsStrBufText(strbuf, " to output ");
    clsStrBufDecimal(strbuf, (LONG) (crosspoint % outputs + 1));
}

/**
 * uacNamePlace() - Name a control's place in its unit (design §14.7).
 * @function: the model.
 * @control: the control.
 * @strbuf: where the name goes; nothing for a control of the entity as a
 *          whole.
 *
 * A feature unit's channel 0 is "Master", and its channel n is named as the
 * cluster of its channels names it (uacNameChannel()). A mixer's control
 * is a crosspoint (uacNameCrosspoint()). The controls of other entities -
 * a selector's choice, a terminal's connector or phantom power - are the
 * entity's own: they have no place.
 */
void uacNamePlace(const struct UacFunction *function, const struct UacControl *control, struct ClsStrBuf *strbuf)
{
    const struct UacEntity *entity = uacFindEntity(function, control->uct_Entity);

    if(control->uct_Kind == UACC_MIXER)
    {
        uacNameCrosspoint(function, control->uct_Entity, control->uct_Channel, strbuf);
    }
    else if(entity && (entity->ue_Kind == UACE_FEATURE) && uacIsMaster(control))
    {
        clsStrBufText(strbuf, "Master");
    }
    else if(entity && (entity->ue_Kind == UACE_FEATURE))
    {
        uacNameChannel(function, control->uct_Entity, control->uct_Channel, strbuf);
    }
}

/**
 * uacNameLabel() - Name a control as the device window labels it (design
 * §14.7): its place, then its kind, "Front left volume", "Master mute". A
 * control of the entity as a whole has no place and is labelled by its kind
 * alone, "Phantom power"; a mixer's crosspoint by its place alone, the
 * channels it joins, "Input 2 to output 1". The label starts with a capital,
 * whatever the device's string for the place.
 * @function: the model.
 * @control: the control.
 * @strbuf: where the label goes.
 */
void uacNameLabel(const struct UacFunction *function, const struct UacControl *control, struct ClsStrBuf *strbuf)
{
    ULONG start = strbuf->csb_Needed;

    uacNamePlace(function, control, strbuf);
    BOOL placed = strbuf->csb_Needed != start;

    if(!placed || (control->uct_Kind != UACC_MIXER))
    {
        clsStrBufText(strbuf, placed ? " " : "");
        clsStrBufText(strbuf, uacKind(control->uct_Kind)->uk_Name);
    }
    clsStrBufCapital(strbuf, start);
}

/**
 * uacPinTerminalVisit() - Stop at the first input terminal, USB streaming
 * ones too (a graph visitor).
 * @context: the terminal's ID, set when found.
 * @entity: the entity reached.
 * @from: unused.
 *
 * Return: UACG_STOP at an input terminal, else UACG_FOLLOW_ALL.
 */
static LONG uacPinTerminalVisit(APTR context, const struct UacEntity *entity, const struct UacEntity *from)
{
    (void) from;
    if(entity->ue_Kind != UACE_INPUT_TERMINAL)
    {
        return UACG_FOLLOW_ALL;
    }
    *(UacEntityId *) context = entity->ue_ID;
    return UACG_STOP;
}

/**
 * uacNamePin() - Name a selector's pin by what it chooses (design §14.7).
 * @function: the model.
 * @selector: the selector unit or clock selector.
 * @pin: the pin, from 1.
 * @strbuf: where the name goes; "Input n" for a pin the selector doesn't
 *          have.
 *
 * A selector unit's pin is named after the input terminal behind it, the
 * first a walk up from the pin's source finds, else after the source
 * itself; a clock selector's pin after its clock source.
 */
void uacNamePin(const struct UacFunction *function, UacEntityId selector, UacPin pin, struct ClsStrBuf *strbuf)
{
    static const struct UacVisitor Visitor = { .uv_Visit = uacPinTerminalVisit, .uv_Direction = UACG_UPSTREAM,
                                               .uv_LoopPolicy = UACG_LOOP_SKIPS };
    const struct UacEntity *entity = uacFindEntity(function, selector);
    UacEntityId terminal = 0;

    if(!entity || !pin || (pin > entity->ue_SourceCount))
    {
        clsStrBufText(strbuf, "Input ");
        clsStrBufDecimal(strbuf, pin);
        return;
    }
    UacEntityId source = entity->ue_Sources[pin - 1];

    if(entity->ue_Kind != UACE_CLOCK_SELECTOR)
    {
        uacGraphWalk(function, source, &Visitor, &terminal);
    }
    uacNameEntity(function, terminal ? terminal : source, strbuf);
}

/**
 * uacBandName() - Name a graphic equalizer's band by its centre frequency
 * (ADC 2.0 Table 5-11).
 * @band: the band's number, UAC_EQ_FIRST_BAND on.
 *
 * Return: "25 Hz" to "20 kHz"; NULL for a number outside the bands.
 */
const char *uacBandName(ULONG band)
{
    ULONG index = band - UAC_EQ_FIRST_BAND;

    return (band >= UAC_EQ_FIRST_BAND) && (index < UAC_EQ_BANDS) ? BandNames[index] : NULL;
}
