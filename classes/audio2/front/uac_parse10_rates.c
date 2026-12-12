/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ADC 1.0 parser's rate lists
 *----------------------------------------------------------------------------
 * Pure (design §4.3): the sampling rates an alternate setting lists in its
 * Type I format type descriptor (FMT 1.0 Tables 2-2 and 2-3), as the model's
 * rates, and the quirk set's rate rules for them (behaviour §5, §15 "rate
 * fixes").
 *
 * A rate rule corrects a list that is known to be wrong, by the device's
 * ID. There are three kinds:
 *  - replace: a listed rate is really another one;
 *  - one unless single: an alternate that lists several rates, or a range,
 *    really runs at one rate only;
 *  - single only: only the alternates that list one rate, of two allowed,
 *    work.
 * Every rule is decided from the descriptors alone.
 */

#include "front/uac_parse10_internal.h"

/**
 * uacRateRule10() - Find the quirk set's first rate rule of a kind.
 * @quirks: the quirk set.
 * @kind: the kind looked for.
 *
 * Return: the rule, or NULL if the set has none of that kind.
 */
static const struct UacRateRule *uacRateRule10(const struct UacQuirks *quirks, enum UacRateRuleKind kind)
{
    for(ULONG i = 0; i < quirks->uq_RateRuleCount; i++)
    {
        if(quirks->uq_RateRules[i].urr_Kind == kind)
        {
            return &quirks->uq_RateRules[i];
        }
    }
    return NULL;
}

/**
 * uacReplaces10() - Tell whether a replace rule applies to an alternate.
 * @rule: the rule, of kind UACRR_REPLACE.
 * @alt: the alternate, its number set.
 * @descs: its descriptors.
 * @format: its valid Type I format type descriptor.
 *
 * A rule without an alternate applies to every alternate. One with an
 * alternate applies to that alternate only, and only when it lists a single
 * rate and its data endpoint has the rule's wMaxPacketSize: the three facts
 * together tell the alternate the rule is about from others of the device.
 *
 * Return: TRUE if it applies.
 */
static BOOL uacReplaces10(const struct UacRateRule *rule, const struct UacAlt *alt, const struct UacAltDescs *descs,
                          const struct Fmt1TypeIFormatDesc *format)
{
    const struct Usb2EndpointDesc *data = descs->uad_Endpoint[0];

    if(!rule->urr_Alternate)
    {
        return TRUE;
    }
    return (alt->ua_Number == rule->urr_Alternate) && (format->bSamFreqType == 1) && data &&
           (uacLe16(data->wMaxPacketSize) == rule->urr_MaxPacket);
}

/**
 * uacRealRate10() - Give the rate an alternate really runs at for a rate it
 * lists: the listed one, unless a replace rule of the quirk set has another.
 * @build: the pass, for the quirk set.
 * @alt: the alternate.
 * @descs: its descriptors.
 * @format: its valid Type I format type descriptor.
 * @listed: the rate as listed, in Hz.
 *
 * Return: the rate in Hz.
 */
static ULONG uacRealRate10(const struct UacBuild *build, const struct UacAlt *alt, const struct UacAltDescs *descs,
                           const struct Fmt1TypeIFormatDesc *format, ULONG listed)
{
    const struct UacQuirks *quirks = build->ub_Quirks;

    for(ULONG i = 0; i < quirks->uq_RateRuleCount; i++)
    {
        const struct UacRateRule *rule = &quirks->uq_RateRules[i];

        if((rule->urr_Kind == UACRR_REPLACE) && (rule->urr_Listed == listed) &&
           uacReplaces10(rule, alt, descs, format))
        {
            return rule->urr_Real;
        }
    }
    return listed;
}

/**
 * uacFillRange10() - Add the two ends of an alternate's continuous range of
 * rates (FMT 1.0 Table 2-2).
 * @build: the pass; the rates are added to the model.
 * @alt: the alternate; it gets two rates, lowest first, and the range flag.
 * @field: tLowerSamFreq, followed by tUpperSamFreq.
 *
 * The ends are put in order. A range that ends at 0 holds no rate, and adds
 * none.
 */
static void uacFillRange10(struct UacBuild *build, struct UacAlt *alt, const UBYTE *field)
{
    ULONG lower = uacLe24(field);
    ULONG upper = uacLe24(field + FMT1_RATE_BYTES);
    ULONG lowest = (lower < upper) ? lower : upper;
    ULONG highest = (lower < upper) ? upper : lower;

    if(!highest)
    {
        return;
    }
    uacBuildRate(build, lowest);
    uacBuildRate(build, highest);
    alt->ua_RateCount = UAC_RANGE_RATES10;
    alt->ua_Flags |= UACAF_RATE_RANGE;
}

/**
 * uacFillList10() - Add the rates an alternate lists one by one, each as the
 * rate it really is (uacRealRate10()). A listed rate of 0 is dropped.
 * @build: the pass; the rates are added to the model.
 * @alt: the alternate; ua_RateCount is counted up.
 * @descs: its descriptors.
 * @format: its valid Type I format type descriptor, with a list.
 */
static void uacFillList10(struct UacBuild *build, struct UacAlt *alt, const struct UacAltDescs *descs,
                          const struct Fmt1TypeIFormatDesc *format)
{
    const UBYTE *field = (const UBYTE *) (format + 1);

    for(ULONG i = 0; i < format->bSamFreqType; i++)
    {
        ULONG rate = uacLe24(field + i * FMT1_RATE_BYTES);

        if(rate)
        {
            uacBuildRate(build, uacRealRate10(build, alt, descs, format, rate));
            alt->ua_RateCount++;
        }
    }
}

/**
 * uacFillRates10() - Add the rates an alternate lists (FMT 1.0 Tables 2-2
 * and 2-3; behaviour §5).
 * @build: the pass; the rates are added to the model.
 * @alt: the alternate; ua_Rates and ua_RateCount are set.
 * @descs: its descriptors.
 * @format: its valid Type I format type descriptor, or NULL.
 *
 * bSamFreqType is the number of rates listed, each 3 bytes in Hz; 0 means a
 * continuous range instead. An alternate left without a rate can't stream
 * (uacFormatVerdict10()).
 *
 * With a "one unless single" rule, an alternate that does not list exactly
 * one rate gets the rule's rate in place of its list or range.
 */
void uacFillRates10(struct UacBuild *build, struct UacAlt *alt, const struct UacAltDescs *descs,
                    const struct Fmt1TypeIFormatDesc *format)
{
    if(!format)
    {
        return;
    }
    const struct UacRateRule *one = uacRateRule10(build->ub_Quirks, UACRR_ONE_UNLESS_SINGLE);

    alt->ua_Rates = uacBuildRatesAt(build);
    if(one && (format->bSamFreqType != 1))
    {
        uacBuildRate(build, one->urr_Real);
        alt->ua_RateCount = 1;
    }
    else if(!format->bSamFreqType)
    {
        uacFillRange10(build, alt, (const UBYTE *) (format + 1));
    }
    else
    {
        uacFillList10(build, alt, descs, format);
    }
}

/**
 * uacRateVerdict10() - Tell whether the quirk set's "single only" rule lets
 * an alternate be used: one that lists exactly one rate, and that one of
 * the rule's two.
 * @build: the pass, for the quirk set.
 * @format: the alternate's valid Type I format type descriptor.
 *
 * Return: UACU_USABLE, also when the set has no such rule, or
 * UACU_RATE_LIMIT.
 */
enum UacUnusable uacRateVerdict10(const struct UacBuild *build, const struct Fmt1TypeIFormatDesc *format)
{
    const struct UacRateRule *rule = uacRateRule10(build->ub_Quirks, UACRR_SINGLE_ONLY);

    if(!rule)
    {
        return UACU_USABLE;
    }
    ULONG rate = (format->bSamFreqType == 1) ? uacLe24((const UBYTE *) (format + 1)) : 0;

    return (rate && ((rate == rule->urr_Allowed[0]) || (rate == rule->urr_Allowed[1]))) ? UACU_USABLE : UACU_RATE_LIMIT;
}
