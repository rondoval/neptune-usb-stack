/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ADC 1.0 parser's entities
 *----------------------------------------------------------------------------
 * Pure (design §4.3): one AudioControl descriptor read as an entity, by a
 * table with a row per descriptor subtype (ADC 1.0 §4.3.2), and a channel
 * cluster read as the model's (ADC 1.0 §3.7.2.3). A descriptor is checked
 * against its fixed part and its variable parts before a field is read
 * (behaviour §2); nothing here knows the walk or the model being built.
 *
 * 1.0 has terminals and units only: no clock entities, and no controls on
 * terminals. Only a feature unit's bitmaps are noted for control rows; a
 * processing or extension unit keeps its sources and cluster, so the graph
 * passes through it, and its controls are not parsed (arch §1).
 */

#include <string.h>

#include "common/cls_count.h"
#include "front/uac_parse10_internal.h"

#define UAC_MIXER_FIXED        10    /* mixer unit: bLength = 10 + p + N */
#define UAC_SELECTOR_FIXED     6     /* selector unit: bLength = 6 + p */
#define UAC_FEATURE_FIXED      7     /* feature unit: bLength = 7 + (ch + 1) * n */
#define UAC_UNIT_FIXED         13    /* processing, extension unit: bLength = 13 + p + n (+ x) */
#define UAC_UNIT_CONTROL_SIZE  sizeof(struct Adc1Cluster) /* bControlSize follows the cluster */

/**
 * uacReadCluster10() - Read a channel cluster (ADC 1.0 §3.7.2.3) as the
 * model's, its channels' positions given.
 * @wire: the cluster as a descriptor holds it.
 * @cluster: the model's cluster.
 *
 * 1.0's twelve positions are, bit for bit, the first twelve of 2.0's (its
 * left and right surround are 2.0's back left and right, its surround is
 * back centre, its top is top centre), so they need no translation.
 */
static void uacReadCluster10(const struct Adc1Cluster *wire, struct UacCluster *cluster)
{
    memset(cluster, 0, sizeof(*cluster));
    cluster->ucl_Channels = wire->bNrChannels;
    cluster->ucl_Config = uacLe16(wire->wChannelConfig);
    cluster->ucl_NameString = wire->iChannelNames;
    uacClusterPositions(cluster, ADC1_CHANNEL_POSITIONS, 0);
}

/**
 * uacNoteCluster10() - Note a descriptor's own channel cluster, read.
 * @parsed: the result.
 * @wire: the cluster as the descriptor holds it.
 */
static void uacNoteCluster10(struct UacParsed *parsed, const UBYTE *wire)
{
    uacReadCluster10((const struct Adc1Cluster *) wire, &parsed->upd_Cluster);
    parsed->upd_HasCluster = TRUE;
}

/**
 * uacParseInputTerminal10() - Read an input terminal descriptor (ADC 1.0
 * Table 4-3).
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * Return: TRUE: it is valid.
 */
static BOOL uacParseInputTerminal10(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const struct Adc1InputTerminalDesc *terminal = (const struct Adc1InputTerminalDesc *) walk->cdw_Desc;

    parsed->upd_Entity.ue_TerminalType = uacLe16(terminal->wTerminalType);
    parsed->upd_Entity.ue_AssocTerminal = terminal->bAssocTerminal;
    parsed->upd_Entity.ue_String = terminal->iTerminal;
    uacNoteCluster10(parsed, (const UBYTE *) &terminal->Cluster);
    return TRUE;
}

/**
 * uacParseOutputTerminal10() - Read an output terminal descriptor (ADC 1.0
 * Table 4-4).
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * Return: TRUE: it is valid.
 */
static BOOL uacParseOutputTerminal10(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const struct Adc1OutputTerminalDesc *terminal = (const struct Adc1OutputTerminalDesc *) walk->cdw_Desc;

    parsed->upd_Entity.ue_TerminalType = uacLe16(terminal->wTerminalType);
    parsed->upd_Entity.ue_AssocTerminal = terminal->bAssocTerminal;
    parsed->upd_Entity.ue_String = terminal->iTerminal;
    uacNoteSources(parsed, &terminal->bSourceID, 1);
    return TRUE;
}

/**
 * uacNotePins10() - Note the input pins and the output cluster of a unit
 * that has both: a mixer, processing or extension unit.
 * @walk: a walk standing on the descriptor.
 * @parsed: the result; its reason is set if the descriptor is too short.
 * @head: the bytes before the pins' source IDs.
 * @pins: bNrInPins.
 * @fixed: the descriptor's length without its variable parts.
 *
 * Return: where the cluster is, right after the pins; NULL if the
 * descriptor can't hold its pins.
 */
static const UBYTE *uacNotePins10(const struct ClsDescWalk *walk, struct UacParsed *parsed, ULONG head, ULONG pins,
                                  ULONG fixed)
{
    const UBYTE *cluster = walk->cdw_Desc + head + pins;

    if(uacShort(parsed, walk->cdw_Length, fixed + pins, UACD_COUNT_PAST_END))
    {
        return NULL;
    }
    uacNoteSources(parsed, walk->cdw_Desc + head, pins);
    uacNoteCluster10(parsed, cluster);
    return cluster;
}

/**
 * uacParseMixer10() - Read a mixer unit descriptor (ADC 1.0 Table 4-5).
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * The layout, with p input pins and N bytes of crosspoint bitmap:
 *
 *     offset     bytes  field
 *     0          5      the head (struct Adc1PinsDesc), bNrInPins = p last
 *     5          p      baSourceID: a source ID per pin
 *     5 + p      4      the output's channel cluster (struct Adc1Cluster)
 *     9 + p      N      bmControls: a bit per programmable crosspoint
 *     9 + p + N  1      iMixer: string index of its name
 *
 * No field gives N: it is what bLength leaves after the rest, bLength -
 * UAC_MIXER_FIXED - p, and may be 0. The bits kept stop at
 * UAC_MIXER_CONTROLS.
 *
 * Return: TRUE if it is valid.
 */
static BOOL uacParseMixer10(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const struct Adc1PinsDesc *head = (const struct Adc1PinsDesc *) walk->cdw_Desc;
    const UBYTE *cluster = uacNotePins10(walk, parsed, sizeof(*head), head->bNrInPins, UAC_MIXER_FIXED);

    if(!cluster)
    {
        return FALSE;
    }
    ULONG crosspoints = walk->cdw_Length - UAC_MIXER_FIXED - head->bNrInPins;

    parsed->upd_Crosspoints = cluster + sizeof(struct Adc1Cluster);
    parsed->upd_CrosspointBytes = (crosspoints < CLS_BIT_BYTES(UAC_MIXER_CONTROLS)) ? crosspoints
                                : CLS_BIT_BYTES(UAC_MIXER_CONTROLS);
    parsed->upd_Entity.ue_String = walk->cdw_Desc[walk->cdw_Length - 1];
    return TRUE;
}

/**
 * uacParseSelector10() - Read a selector unit descriptor (ADC 1.0 Table
 * 4-6): the head, a source ID per pin, and iSelector.
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * Return: TRUE if it is valid.
 */
static BOOL uacParseSelector10(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const UBYTE *desc = walk->cdw_Desc;
    const struct Adc1PinsDesc *head = (const struct Adc1PinsDesc *) walk->cdw_Desc;

    if(uacShort(parsed, walk->cdw_Length, UAC_SELECTOR_FIXED + head->bNrInPins, UACD_COUNT_PAST_END))
    {
        return FALSE;
    }
    uacNoteSources(parsed, desc + sizeof(*head), head->bNrInPins);
    parsed->upd_Entity.ue_String = desc[sizeof(*head) + head->bNrInPins];
    return TRUE;
}

/**
 * uacParseFeature10() - Read a feature unit descriptor (ADC 1.0 Table 4-7):
 * a bitmap for the master and each channel, each bControlSize bytes.
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * The layout, with ch channels, so ch + 1 bitmaps, of n bytes each:
 *
 *     offset            bytes         field
 *     0                 6             the head (struct Adc1FeatureUnitDesc),
 *                                     bControlSize = n last
 *     6                 n * (ch + 1)  bmaControls: the master's bitmap, then
 *                                     channel 1 to ch's
 *     6 + n * (ch + 1)  1             iFeature: string index of its name
 *
 * No field gives ch: the number of bitmaps is the whole ones that fit in
 * bLength - UAC_FEATURE_FIXED (behaviour §2). A bControlSize of 0, or a
 * unit without room for the master's bitmap, is too short; one with more
 * than UAC_MAX_CHANNELS channels is dropped.
 *
 * Return: TRUE if it is valid.
 */
static BOOL uacParseFeature10(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const UBYTE *desc = walk->cdw_Desc;
    const struct Adc1FeatureUnitDesc *unit = (const struct Adc1FeatureUnitDesc *) walk->cdw_Desc;
    ULONG size = unit->bControlSize;

    if(uacShort(parsed, size ? walk->cdw_Length : 0, UAC_FEATURE_FIXED + size, UACD_TOO_SHORT))
    {
        return FALSE;
    }
    ULONG sets = (walk->cdw_Length - UAC_FEATURE_FIXED) / size;

    if(sets - 1 > UAC_MAX_CHANNELS)
    {
        parsed->upd_Reason = UACD_TOO_MANY_CHANNELS;
        return FALSE;
    }
    uacNoteSources(parsed, &unit->bSourceID, 1);
    parsed->upd_Entity.ue_String = desc[sizeof(*unit) + sets * size];
    uacNoteControls(parsed, desc + sizeof(*unit), size, sets);
    return TRUE;
}

/**
 * uacParseUnitWithPins10() - Read a processing or extension unit descriptor
 * (ADC 1.0 Tables 4-8 and 4-15): the two share a layout. Its controls are
 * not parsed (arch §1).
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * The layout, with p input pins and n bytes of controls:
 *
 *     offset      bytes  field
 *     0           7      the head (struct Adc1ProcessingUnitDesc), bNrInPins
 *                        = p last
 *     7           p      baSourceID: a source ID per pin
 *     7 + p       4      the output's channel cluster (struct Adc1Cluster)
 *     11 + p      1      bControlSize = n
 *     12 + p      n      bmControls
 *     12 + p + n  1      iProcessing or iExtension: string index of its name
 *     13 + p + n  x      a processing unit's process-specific part
 *
 * Return: TRUE if it is valid.
 */
static BOOL uacParseUnitWithPins10(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const struct Adc1ProcessingUnitDesc *unit = (const struct Adc1ProcessingUnitDesc *) walk->cdw_Desc;
    const UBYTE *cluster = uacNotePins10(walk, parsed, sizeof(*unit), unit->bNrInPins, UAC_UNIT_FIXED);
    ULONG controls = cluster ? cluster[UAC_UNIT_CONTROL_SIZE] : 0;

    if(!cluster || uacShort(parsed, walk->cdw_Length, UAC_UNIT_FIXED + unit->bNrInPins + controls,
                            UACD_COUNT_PAST_END))
    {
        return FALSE;
    }
    parsed->upd_Entity.ue_String = cluster[UAC_UNIT_CONTROL_SIZE + 1 + controls];
    return TRUE;
}

#define HEAD(type)   sizeof(struct type)

static const struct UacEntityRule UacEntityRules10[] =
{
    { uacParseInputTerminal10, NULL, 0, HEAD(Adc1InputTerminalDesc), ADC1_AC_INPUT_TERMINAL, UACE_INPUT_TERMINAL },
    { uacParseOutputTerminal10, NULL, 0, HEAD(Adc1OutputTerminalDesc), ADC1_AC_OUTPUT_TERMINAL,
      UACE_OUTPUT_TERMINAL },
    { uacParseMixer10, NULL, 0, HEAD(Adc1PinsDesc), ADC1_AC_MIXER_UNIT, UACE_MIXER },
    { uacParseSelector10, NULL, 0, HEAD(Adc1PinsDesc), ADC1_AC_SELECTOR_UNIT, UACE_SELECTOR },
    { uacParseFeature10, NULL, 0, HEAD(Adc1FeatureUnitDesc), ADC1_AC_FEATURE_UNIT, UACE_FEATURE },
    { uacParseUnitWithPins10, NULL, 0, HEAD(Adc1ProcessingUnitDesc), ADC1_AC_PROCESSING_UNIT, UACE_PROCESSING },
    { uacParseUnitWithPins10, NULL, 0, HEAD(Adc1ProcessingUnitDesc), ADC1_AC_EXTENSION_UNIT, UACE_EXTENSION },
};

/**
 * uacParseEntity10() - Read one AudioControl descriptor as an entity.
 * @walk: a walk standing on the descriptor.
 * @parsed: the result, cleared here.
 *
 * Return: TRUE if the descriptor is an entity and valid; FALSE with
 * upd_Reason set if it is an invalid entity, FALSE with upd_Reason
 * UACD_REASONS if it is no entity at all.
 */
BOOL uacParseEntity10(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    return uacParseEntityBy(UacEntityRules10, CLS_COUNT(UacEntityRules10), walk, parsed);
}
