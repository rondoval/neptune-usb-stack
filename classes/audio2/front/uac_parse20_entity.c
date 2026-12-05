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

#define UAC_FEATURE_FIXED      6     /* feature unit: bLength = 6 + (ch + 1) * 4 */
#define UAC_FEATURE_BITMAP     4
#define UAC_FEATURE_PAIRS      16
#define UAC_MIXER_FIXED        13    /* mixer: bLength = 13 + p + N */
#define UAC_EFFECT_MINIMUM     12    /* head, the master bitmap, iEffects */
#define UAC_PROCESSING_FIXED   16    /* processing unit: 16 + p + x, by its table (see uacParseProcessing()) */
#define UAC_EXTENSION_FIXED    15    /* extension unit: 15 + p */
#define UAC_UNIT_PINS          7     /* processing, extension: baSourceID from here */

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
 * uacNoteCluster() - Note a descriptor's own channel cluster, read.
 * @parsed: the result.
 * @wire: the cluster as the descriptor holds it.
 */
static void uacNoteCluster(struct UacParsed *parsed, const struct Adc2Cluster *wire)
{
    uacReadCluster20(wire, &parsed->upd_Cluster);
    parsed->upd_HasCluster = TRUE;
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
    uacNoteCluster(parsed, &terminal->Cluster);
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
 * UAC_MIXER_FIXED - p. The bits kept stop at UAC_MIXER_CONTROLS.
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
    uacNoteCluster(parsed, (const struct Adc2Cluster *) cluster);
    parsed->upd_Crosspoints = cluster + sizeof(struct Adc2Cluster);
    parsed->upd_CrosspointBytes = (crosspoints < CLS_BIT_BYTES(UAC_MIXER_CONTROLS)) ? crosspoints
                                : CLS_BIT_BYTES(UAC_MIXER_CONTROLS);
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
    uacNoteCluster(parsed, (const struct Adc2Cluster *) cluster);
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
 * uacParseEntity20() - Read one AudioControl descriptor as an entity.
 * @walk: a walk standing on the descriptor.
 * @parsed: the result, cleared here.
 *
 * Return: TRUE if the descriptor is an entity and valid; FALSE with
 * upd_Reason set if it is an invalid entity, FALSE with upd_Reason
 * UACD_REASONS if it is no entity at all.
 */
BOOL uacParseEntity20(const struct ClsDescWalk *walk, struct UacParsed *parsed)
{
    return uacParseEntityBy(UacEntityRules, CLS_COUNT(UacEntityRules), walk, parsed);
}

/**
 * uacReadCluster20() - Read a channel cluster (ADC 2.0 §4.1) as the model's,
 * its channels' positions given.
 * @wire: the cluster as a descriptor holds it.
 * @cluster: the model's cluster.
 */
void uacReadCluster20(const struct Adc2Cluster *wire, struct UacCluster *cluster)
{
    memset(cluster, 0, sizeof(*cluster));
    cluster->ucl_Channels = wire->bNrChannels;
    cluster->ucl_Config = uacLe32(wire->bmChannelConfig);
    cluster->ucl_NameString = wire->iChannelNames;
    uacClusterPositions(cluster, ADC2_CHANNEL_POSITIONS, ADC2_CHANNEL_RAW_DATA);
}
