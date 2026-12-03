/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ADC 2.0 parser's entities
 *----------------------------------------------------------------------------
 * Pure (design §4.3): one AudioControl descriptor read as an entity, by a
 * table with a row per descriptor subtype (ADC 2.0 §4.7.2), and a channel
 * cluster read as the model's (ADC 2.0 §4.1). A descriptor is checked
 * against its fixed part and its variable parts before a field is read
 * (behaviour §2); nothing here knows the walk or the model being built.
 */

#include <stddef.h>
#include <string.h>

#include "common/cls_count.h"
#include "front/uac_parse20_internal.h"

#define UAC_ENTITY_ID_LENGTH   4     /* the ID is the fourth byte */
#define UAC_FEATURE_FIXED      6     /* feature unit: bLength = 6 + (ch + 1) * 4 */
#define UAC_FEATURE_BITMAP     4
#define UAC_FEATURE_PAIRS      16
#define UAC_MIXER_FIXED        13    /* mixer: bLength = 13 + p + N */
#define UAC_EFFECT_MINIMUM     12    /* head, the master bitmap, iEffects */
#define UAC_PROCESSING_FIXED   16    /* processing unit: 16 + p + x, by its table (see uacParseProcessing()) */
#define UAC_EXTENSION_FIXED    15    /* extension unit: 15 + p */
#define UAC_UNIT_PINS          7     /* processing, extension: baSourceID from here */

typedef BOOL (*UacEntityParse)(const struct ClsDescWalk *walk, struct UacParsed *parsed);

/* One row per AudioControl descriptor subtype that is an entity */
struct UacEntityRule
{
    /* reads the subtype's fields; FALSE, with upd_Reason set, for an invalid one */
    UacEntityParse uer_Parse;
    const enum UacControlKind *uer_Pairs; /* the kind per bit pair; NULL: controls not parsed */
    UBYTE uer_PairCount;                  /* entries in uer_Pairs */
    UBYTE uer_Minimum;                    /* the fixed part, checked before uer_Parse runs */
    UBYTE uer_Subtype;                    /* ADC2_AC_*, the bDescriptorSubtype */
    enum UacEntityKind uer_Kind;          /* the entity the descriptor makes */
};

/* Bit pairs to control kinds (ADC 2.0 §4.7.2) */
static const enum UacControlKind ClockSourcePairs[] = { UACC_CLOCK_FREQUENCY, UACC_CLOCK_VALIDITY };
static const enum UacControlKind ClockSelectorPairs[] = { UACC_CLOCK_SELECTOR };
static const enum UacControlKind SelectorPairs[] = { UACC_SELECTOR };
static const enum UacControlKind MixerPairs[] = { UACC_NONE, UACC_UNDERFLOW, UACC_OVERFLOW };
static const enum UacControlKind InputTerminalPairs[] =
{
    UACC_COPY_PROTECT, UACC_CONNECTOR, UACC_OVERLOAD, UACC_NONE, UACC_UNDERFLOW, UACC_OVERFLOW,
    UACC_PHANTOM_POWER
};
static const enum UacControlKind OutputTerminalPairs[] =
{
    UACC_COPY_PROTECT, UACC_CONNECTOR, UACC_OVERLOAD, UACC_UNDERFLOW, UACC_OVERFLOW
};
static const enum UacControlKind FeaturePairs[UAC_FEATURE_PAIRS] =
{
    UACC_MUTE, UACC_VOLUME, UACC_BASS, UACC_MID, UACC_TREBLE, UACC_GRAPHIC_EQ, UACC_AGC, UACC_DELAY,
    UACC_BASS_BOOST, UACC_LOUDNESS, UACC_INPUT_GAIN, UACC_INPUT_GAIN_PAD, UACC_PHASE_INVERTER,
    UACC_UNDERFLOW, UACC_OVERFLOW, UACC_HIGHPASS_FILTER
};

/**
 * uacShort() - Check a descriptor against a minimum length.
 * @parsed: the result; its reason is set when the check fails.
 * @length: the descriptor's bLength.
 * @minimum: what it must hold.
 * @reason: the UACD_* reason a failure gives.
 *
 * Return: TRUE if the descriptor is too short.
 */
static BOOL uacShort(struct UacParsed *parsed, ULONG length, ULONG minimum, enum UacDropReason reason)
{
    if(length >= minimum)
    {
        return FALSE;
    }
    parsed->upd_Reason = reason;
    return TRUE;
}

/**
 * uacNoteControls() - Note where a descriptor's control bitmaps are.
 * @parsed: the result.
 * @controls: the first bitmap.
 * @bytes: the width of each.
 * @sets: how many: 1, or a feature unit's channels plus the master.
 */
static void uacNoteControls(struct UacParsed *parsed, const UBYTE *controls, ULONG bytes, ULONG sets)
{
    parsed->upd_Controls = controls;
    parsed->upd_ControlBytes = bytes;
    parsed->upd_ControlSets = sets;
}

/**
 * uacNoteSources() - Note a descriptor's source IDs.
 * @parsed: the result.
 * @sources: the first ID.
 * @count: how many.
 */
static void uacNoteSources(struct UacParsed *parsed, const UBYTE *sources, ULONG count)
{
    parsed->upd_Entity.ue_Sources = sources;
    parsed->upd_Entity.ue_SourceCount = (UBYTE) count;
}

/**
 * uacParseClockSource() - Read a clock source descriptor (ADC 2.0 §4.7.2.1).
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * Return: TRUE if it is valid.
 */
static BOOL uacParseClockSource(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const struct Adc2ClockSourceDesc *source = (const struct Adc2ClockSourceDesc *) walk->cdw_Desc;

    parsed->upd_Entity.ue_Attributes = source->bmAttributes;
    parsed->upd_Entity.ue_AssocTerminal = source->bAssocTerminal;
    parsed->upd_Entity.ue_String = source->iClockSource;
    uacNoteControls(parsed, &source->bmControls, 1, 1);
    return TRUE;
}

/**
 * uacParseSelector() - Read a clock selector or selector unit descriptor (ADC
 * 2.0 §4.7.2.2, §4.7.2.7): both are a pin list between a head and a tail.
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * Return: TRUE if it is valid.
 */
static BOOL uacParseSelector(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const UBYTE *desc = walk->cdw_Desc;
    ULONG length = walk->cdw_Length;
    const struct Adc2SelectorDesc *head = (const struct Adc2SelectorDesc *) walk->cdw_Desc;

    if(uacShort(parsed, length, sizeof(*head) + head->bNrInPins + sizeof(struct Adc2SelectorTail),
                UACD_COUNT_PAST_END))
    {
        return FALSE;
    }
    const struct Adc2SelectorTail *tail = (const struct Adc2SelectorTail *) (desc + sizeof(*head) + head->bNrInPins);

    uacNoteSources(parsed, desc + sizeof(*head), head->bNrInPins);
    parsed->upd_Entity.ue_String = tail->iSelector;
    uacNoteControls(parsed, &tail->bmControls, 1, 1);
    return TRUE;
}

/**
 * uacParseClockMultiplier() - Read a clock multiplier descriptor (ADC 2.0
 * §4.7.2.3). Its numerator and denominator controls are not used.
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * Return: TRUE if it is valid.
 */
static BOOL uacParseClockMultiplier(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const struct Adc2ClockMultiplierDesc *multiplier = (const struct Adc2ClockMultiplierDesc *) walk->cdw_Desc;

    uacNoteSources(parsed, &multiplier->bCSourceID, 1);
    parsed->upd_Entity.ue_String = multiplier->iClockMultiplier;
    return TRUE;
}

/**
 * uacNoteTerminal() - Note the fields every terminal has.
 * @parsed: the result.
 * @type: its wTerminalType field.
 * @associated: its bAssocTerminal.
 * @clock: its bCSourceID.
 * @string: its iTerminal.
 */
static void uacNoteTerminal(struct UacParsed *parsed, const UBYTE *type, UacEntityId associated, UacEntityId clock,
                            UacStringIndex string)
{
    parsed->upd_Entity.ue_TerminalType = uacLe16(type);
    parsed->upd_Entity.ue_AssocTerminal = associated;
    parsed->upd_Entity.ue_ClockID = clock;
    parsed->upd_Entity.ue_String = string;
}

/**
 * uacParseInputTerminal() - Read an input terminal descriptor (ADC 2.0
 * §4.7.2.4).
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * Return: TRUE if it is valid.
 */
static BOOL uacParseInputTerminal(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const struct Adc2InputTerminalDesc *terminal = (const struct Adc2InputTerminalDesc *) walk->cdw_Desc;

    uacNoteTerminal(parsed, terminal->wTerminalType, terminal->bAssocTerminal, terminal->bCSourceID,
                    terminal->iTerminal);
    parsed->upd_Cluster = &terminal->Cluster;
    uacNoteControls(parsed, terminal->bmControls, sizeof(terminal->bmControls), 1);
    return TRUE;
}

/**
 * uacParseOutputTerminal() - Read an output terminal descriptor (ADC 2.0
 * §4.7.2.5).
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * Return: TRUE if it is valid.
 */
static BOOL uacParseOutputTerminal(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const struct Adc2OutputTerminalDesc *terminal = (const struct Adc2OutputTerminalDesc *) walk->cdw_Desc;

    uacNoteTerminal(parsed, terminal->wTerminalType, terminal->bAssocTerminal, terminal->bCSourceID,
                    terminal->iTerminal);
    uacNoteSources(parsed, &terminal->bSourceID, 1);
    uacNoteControls(parsed, terminal->bmControls, sizeof(terminal->bmControls), 1);
    return TRUE;
}

/**
 * uacParseMixer() - Read a mixer unit descriptor (ADC 2.0 §4.7.2.6).
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * The layout, with p input pins and N bytes of crosspoint bitmap:
 *
 *     offset      bytes  field
 *     0           5      the head (struct Adc2SelectorDesc), bNrInPins = p last
 *     5           p      baSourceID: a source ID per pin
 *     5 + p       6      the output's channel cluster (struct Adc2Cluster)
 *     11 + p      N      bmMixerControls: a bit per programmable crosspoint
 *     11 + p + N  2      the tail (struct Adc2MixerTail): bmControls, iMixer
 *
 * No field gives N: it is what bLength leaves after the rest, bLength -
 * UAC_MIXER_FIXED - p. The bits kept stop at ADC2_MIXER_CONTROLS.
 *
 * Return: TRUE if it is valid.
 */
static BOOL uacParseMixer(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const UBYTE *desc = walk->cdw_Desc;
    ULONG length = walk->cdw_Length;
    const struct Adc2SelectorDesc *head = (const struct Adc2SelectorDesc *) walk->cdw_Desc;

    if(uacShort(parsed, length, UAC_MIXER_FIXED + head->bNrInPins, UACD_COUNT_PAST_END))
    {
        return FALSE;
    }
    const UBYTE *cluster = desc + sizeof(*head) + head->bNrInPins;
    ULONG crosspoints = length - UAC_MIXER_FIXED - head->bNrInPins;
    const struct Adc2MixerTail *tail =
        (const struct Adc2MixerTail *) (cluster + sizeof(struct Adc2Cluster) + crosspoints);

    uacNoteSources(parsed, desc + sizeof(*head), head->bNrInPins);
    parsed->upd_Cluster = (const struct Adc2Cluster *) cluster;
    parsed->upd_Crosspoints = cluster + sizeof(struct Adc2Cluster);
    parsed->upd_CrosspointBytes = (crosspoints < CLS_BIT_BYTES(ADC2_MIXER_CONTROLS)) ? crosspoints
                                : CLS_BIT_BYTES(ADC2_MIXER_CONTROLS);
    parsed->upd_Entity.ue_String = tail->iMixer;
    uacNoteControls(parsed, &tail->bmControls, 1, 1);
    return TRUE;
}

/**
 * uacParseFeature() - Read a feature unit descriptor (ADC 2.0 §4.7.2.8): a
 * 4-byte bitmap for the master and each channel.
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * The layout, with ch channels and so ch + 1 bitmaps:
 *
 *     offset            bytes         field
 *     0                 5             the head (struct Adc2FeatureUnitDesc),
 *                                     bSourceID last
 *     5                 4 * (ch + 1)  bmaControls: the master's bitmap, then
 *                                     channel 1 to ch's
 *     5 + 4 * (ch + 1)  1             iFeature: string index of its name
 *
 * No field gives ch: the number of bitmaps is the whole ones that fit in
 * bLength - UAC_FEATURE_FIXED, at least the master's by the rule's minimum.
 * A one-byte bLength holds at most 61 channels, inside UAC_MAX_CHANNELS.
 *
 * Return: TRUE.
 */
static BOOL uacParseFeature(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const UBYTE *desc = walk->cdw_Desc;
    ULONG length = walk->cdw_Length;
    const struct Adc2FeatureUnitDesc *unit = (const struct Adc2FeatureUnitDesc *) walk->cdw_Desc;

    ULONG sets = (length - UAC_FEATURE_FIXED) / UAC_FEATURE_BITMAP;

    uacNoteSources(parsed, &unit->bSourceID, 1);
    parsed->upd_Entity.ue_String = desc[sizeof(*unit) + sets * UAC_FEATURE_BITMAP];
    uacNoteControls(parsed, desc + sizeof(*unit), UAC_FEATURE_BITMAP, sets);
    return TRUE;
}

/**
 * uacParseRateConverter() - Read a sampling rate converter descriptor (ADC
 * 2.0 §4.7.2.9).
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * Return: TRUE if it is valid.
 */
static BOOL uacParseRateConverter(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const struct Adc2RateConverterDesc *converter = (const struct Adc2RateConverterDesc *) walk->cdw_Desc;

    uacNoteSources(parsed, &converter->bSourceID, 1);
    parsed->upd_Entity.ue_ClockID = converter->bCSourceInID;
    parsed->upd_Entity.ue_ClockOutID = converter->bCSourceOutID;
    parsed->upd_Entity.ue_String = converter->iSRC;
    return TRUE;
}

/**
 * uacParseEffect() - Read an effect unit descriptor (ADC 2.0 §4.7.2.10): its
 * source and type only; its controls are not parsed (arch §1).
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * The minimum is the head, the master's bitmap and the string: the
 * specification's table and its length formula disagree by one bitmap, and
 * the string is read from the end.
 *
 * Return: TRUE if it is valid.
 */
static BOOL uacParseEffect(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const struct Adc2EffectUnitDesc *unit = (const struct Adc2EffectUnitDesc *) walk->cdw_Desc;

    uacNoteSources(parsed, &unit->bSourceID, 1);
    parsed->upd_Entity.ue_String = walk->cdw_Desc[walk->cdw_Length - 1];
    return TRUE;
}

/**
 * uacParseUnitWithPins() - Read a processing or extension unit descriptor
 * (ADC 2.0 §4.7.2.11, §4.7.2.12): pins, then a cluster; its controls are not
 * parsed (arch §1).
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 * @fixed: the fixed part of its length, without the pins.
 * @stringOffset: where its string index is, counted from the cluster.
 *
 * Return: TRUE if it is valid.
 */
static BOOL uacParseUnitWithPins(const struct ClsDescWalk *walk, struct UacParsed *parsed, ULONG fixed,
                                 ULONG stringOffset)
{
    const UBYTE *desc = walk->cdw_Desc;
    ULONG length = walk->cdw_Length;
    const struct Adc2ProcessingUnitDesc *unit = (const struct Adc2ProcessingUnitDesc *) walk->cdw_Desc;

    if(uacShort(parsed, length, fixed + unit->bNrInPins, UACD_COUNT_PAST_END))
    {
        return FALSE;
    }
    const UBYTE *cluster = desc + UAC_UNIT_PINS + unit->bNrInPins;

    uacNoteSources(parsed, desc + UAC_UNIT_PINS, unit->bNrInPins);
    parsed->upd_Entity.ue_String = cluster[stringOffset];
    parsed->upd_Cluster = (const struct Adc2Cluster *) cluster;
    return TRUE;
}

/**
 * uacParseProcessing() - Read a processing unit descriptor.
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * ADC 2.0 Table 4-20 gives bLength as 17 + p + x, but its fields end with
 * iProcessing at 15 + p and the process-specific part at 16 + p: the fields
 * are followed.
 *
 * Return: TRUE if it is valid.
 */
static BOOL uacParseProcessing(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    return uacParseUnitWithPins(walk, parsed, UAC_PROCESSING_FIXED,
                                sizeof(struct Adc2Cluster) + offsetof(struct Adc2ProcessingTail, iProcessing));
}

/**
 * uacParseExtension() - Read an extension unit descriptor.
 * @walk: a walk standing on the descriptor, as long as the rule's minimum.
 * @parsed: the result.
 *
 * Return: TRUE if it is valid.
 */
static BOOL uacParseExtension(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    return uacParseUnitWithPins(walk, parsed, UAC_EXTENSION_FIXED,
                                sizeof(struct Adc2Cluster) + offsetof(struct Adc2ExtensionTail, iExtension));
}

#define PAIRS(table) table, CLS_COUNT(table)
#define HEAD(type)   sizeof(struct type)

static const struct UacEntityRule UacEntityRules[] =
{
    { uacParseInputTerminal, PAIRS(InputTerminalPairs), HEAD(Adc2InputTerminalDesc), ADC2_AC_INPUT_TERMINAL,
      UACE_INPUT_TERMINAL },
    { uacParseOutputTerminal, PAIRS(OutputTerminalPairs), HEAD(Adc2OutputTerminalDesc), ADC2_AC_OUTPUT_TERMINAL,
      UACE_OUTPUT_TERMINAL },
    { uacParseMixer, PAIRS(MixerPairs), HEAD(Adc2SelectorDesc), ADC2_AC_MIXER_UNIT, UACE_MIXER },
    { uacParseSelector, PAIRS(SelectorPairs), HEAD(Adc2SelectorDesc), ADC2_AC_SELECTOR_UNIT, UACE_SELECTOR },
    { uacParseFeature, PAIRS(FeaturePairs), UAC_FEATURE_FIXED + UAC_FEATURE_BITMAP, ADC2_AC_FEATURE_UNIT,
      UACE_FEATURE },
    { uacParseEffect, NULL, 0, UAC_EFFECT_MINIMUM, ADC2_AC_EFFECT_UNIT, UACE_EFFECT },
    { uacParseProcessing, NULL, 0, HEAD(Adc2ProcessingUnitDesc), ADC2_AC_PROCESSING_UNIT, UACE_PROCESSING },
    { uacParseExtension, NULL, 0, HEAD(Adc2ProcessingUnitDesc), ADC2_AC_EXTENSION_UNIT, UACE_EXTENSION },
    { uacParseClockSource, PAIRS(ClockSourcePairs), HEAD(Adc2ClockSourceDesc), ADC2_AC_CLOCK_SOURCE,
      UACE_CLOCK_SOURCE },
    { uacParseSelector, PAIRS(ClockSelectorPairs), HEAD(Adc2SelectorDesc), ADC2_AC_CLOCK_SELECTOR,
      UACE_CLOCK_SELECTOR },
    { uacParseClockMultiplier, NULL, 0, HEAD(Adc2ClockMultiplierDesc), ADC2_AC_CLOCK_MULTIPLIER,
      UACE_CLOCK_MULTIPLIER },
    { uacParseRateConverter, NULL, 0, HEAD(Adc2RateConverterDesc), ADC2_AC_RATE_CONVERTER, UACE_RATE_CONVERTER },
};

/**
 * uacEntityRule() - Find the rule for an AudioControl descriptor subtype.
 * @subtype: the bDescriptorSubtype.
 *
 * Return: the rule, or NULL for a subtype that is no entity.
 */
static const struct UacEntityRule *uacEntityRule(UBYTE subtype)
{
    for(ULONG i = 0; i < CLS_COUNT(UacEntityRules); i++)
    {
        if(UacEntityRules[i].uer_Subtype == subtype)
        {
            return &UacEntityRules[i];
        }
    }
    return NULL;
}

/**
 * uacParseEntity() - Read one AudioControl descriptor as an entity.
 * @walk: a walk standing on the descriptor.
 * @parsed: the result, cleared here.
 *
 * Return: TRUE if the descriptor is an entity and valid; FALSE with
 * upd_Reason set if it is an invalid entity, FALSE with upd_Reason
 * UACD_REASONS if it is no entity at all.
 */
BOOL uacParseEntity(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    const struct UacEntityRule *rule = uacEntityRule(walk->cdw_Subtype);

    memset(parsed, 0, sizeof(*parsed));
    parsed->upd_Reason = UACD_REASONS;
    if(!rule || (walk->cdw_Type != ADC2_CS_INTERFACE))
    {
        return FALSE;
    }
    parsed->upd_Entity.ue_Kind = rule->uer_Kind;
    parsed->upd_Pairs = rule->uer_Pairs;
    parsed->upd_PairCount = rule->uer_PairCount;
    if(uacShort(parsed, walk->cdw_Length, UAC_ENTITY_ID_LENGTH, UACD_TOO_SHORT))
    {
        return FALSE;
    }
    parsed->upd_Entity.ue_ID = walk->cdw_Desc[offsetof(struct Adc2EntityDesc, bEntityID)];
    if(uacShort(parsed, walk->cdw_Length, rule->uer_Minimum, UACD_TOO_SHORT) ||
       !rule->uer_Parse(walk, parsed))
    {
        return FALSE;
    }
    if(!parsed->upd_Entity.ue_ID)
    {
        parsed->upd_Reason = UACD_RESERVED_ID;
        return FALSE;
    }
    return TRUE;
}

/**
 * uacClusterPositions() - Give a cluster's channels their positions from its
 * channel bits (behaviour §5).
 * @cluster: the cluster, with its channel count and bits set.
 *
 * Set bits go to channels in bit order; channels past them are unknown, bits
 * past the channels are ignored. Without bits, one channel is mono and more
 * take the first positions in order. Raw data has no position at all.
 */
static void uacClusterPositions(struct UacCluster *cluster)
{
    ULONG config = cluster->ucl_Config & ((1UL << ADC2_CHANNEL_POSITIONS) - 1);
    ULONG channels = (cluster->ucl_Channels < UAC_MAX_CHANNELS) ? cluster->ucl_Channels : UAC_MAX_CHANNELS;
    ULONG bit = 0;

    memset(cluster->ucl_Position, UACP_UNKNOWN, sizeof(cluster->ucl_Position));
    if(cluster->ucl_Config & ADC2_CHANNEL_RAW_DATA)
    {
        return;
    }
    for(ULONG channel = 0; channel < channels; channel++)
    {
        while(config && (bit < ADC2_CHANNEL_POSITIONS) && !((config >> bit) & 1))
        {
            bit++;
        }
        if(bit >= ADC2_CHANNEL_POSITIONS)
        {
            break;
        }
        cluster->ucl_Position[channel] = (enum UacPosition) (UACP_FL + bit++);
    }
    if(!config && (channels == 1))
    {
        cluster->ucl_Position[0] = UACP_MONO;
    }
}

/**
 * uacReadCluster() - Read a channel cluster (ADC 2.0 §4.1) as the model's,
 * its channels' positions given.
 * @wire: the cluster as a descriptor holds it.
 * @cluster: the model's cluster.
 */
void uacReadCluster(const struct Adc2Cluster *wire, struct UacCluster *cluster)
{
    memset(cluster, 0, sizeof(*cluster));
    cluster->ucl_Channels = wire->bNrChannels;
    cluster->ucl_Config = uacLe32(wire->bmChannelConfig);
    cluster->ucl_NameString = wire->iChannelNames;
    uacClusterPositions(cluster);
}
