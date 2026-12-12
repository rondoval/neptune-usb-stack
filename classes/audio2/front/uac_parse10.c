/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ADC 1.0 parser
 *----------------------------------------------------------------------------
 * Pure: 1.0's steps of the parse (uac_parse.c), as its rules:
 *  - the scope: the interfaces the AudioControl header lists
 *    (uac_parse10_control.c);
 *  - the header, and control rows from one bit per control
 *    (uac_parse10_control.c);
 *  - an AudioControl descriptor read as an entity (uac_parse10_entity.c);
 *  - an alternate setting read (uac_parse10_stream.c);
 *  - the facts 1.0 decides: the rate is set on the endpoint, after the
 *    alternate; and one rule that needs a stream's alternates together, the
 *    mono-labelled stereo alternate.
 */

#include "front/uac_parse10_internal.h"

#define UAC_MISLABEL_ALTERNATES 3    /* the interface's alternates, the one without endpoints included */
#define UAC_MISLABEL_MONO       1    /* the alternate before the mislabelled one */
#define UAC_MISLABEL_STEREO     2    /* the mislabelled alternate's number */
#define UAC_MISLABEL_SUBFRAME   2    /* bytes: both say 16-bit samples in two bytes */
#define UAC_MISLABEL_BITS       16

/**
 * uacSaysMono16() - Tell whether an alternate's format says one channel in
 * a 2-byte subframe.
 * @alt: the alternate.
 *
 * Return: TRUE if it does.
 */
static BOOL uacSaysMono16(const struct UacAlt *alt)
{
    return (alt->ua_Format.ufo_Channels == 1) && (alt->ua_Format.ufo_Subslot == UAC_MISLABEL_SUBFRAME);
}

/**
 * uacSameRates() - Tell whether two alternates list the same rates.
 * @first: one alternate.
 * @second: the other.
 *
 * Return: TRUE if both have the same list, in the same order, or the same
 * range.
 */
static BOOL uacSameRates(const struct UacAlt *first, const struct UacAlt *second)
{
    if((first->ua_RateCount != second->ua_RateCount) ||
       ((first->ua_Flags ^ second->ua_Flags) & UACAF_RATE_RANGE))
    {
        return FALSE;
    }
    for(ULONG i = 0; i < first->ua_RateCount; i++)
    {
        if(first->ua_Rates[i] != second->ua_Rates[i])
        {
            return FALSE;
        }
    }
    return TRUE;
}

/**
 * uacIsMislabelled() - Tell whether an alternate says mono and carries
 * stereo (behaviour §5).
 * @mono: the alternate before it.
 * @alt: the alternate.
 *
 * It does when it is alternate 2 and follows alternate 1, alternate 1 is
 * mono 16-bit PCM in 2 bytes, it says mono in 2 bytes itself, and its
 * wMaxPacketSize is exactly twice alternate 1's at the same rates. The
 * rates are the class's own condition: a mono device whose alternate 2 runs
 * at twice alternate 1's rate has twice the packet too, and is what it says.
 *
 * Return: TRUE if it is.
 */
static BOOL uacIsMislabelled(const struct UacAlt *mono, const struct UacAlt *alt)
{
    if((mono->ua_Number != UAC_MISLABEL_MONO) || (alt->ua_Number != UAC_MISLABEL_STEREO))
    {
        return FALSE;
    }
    if(!uacSaysMono16(mono) || !uacSaysMono16(alt) || !uacIsPcm10(mono->ua_Format.ufo_Formats) ||
       (mono->ua_Format.ufo_Bits != UAC_MISLABEL_BITS))
    {
        return FALSE;
    }
    return (alt->ua_Data.uep_MaxPacket == 2 * mono->ua_Data.uep_MaxPacket) && uacSameRates(mono, alt);
}

/**
 * uacDropMislabelled() - Make a stream's mono-labelled stereo alternate
 * unusable, if it has one (behaviour §5). The rule is for every 1.0
 * function: no descriptor tells such a device apart.
 * @function: the model, filled.
 * @stream: the stream.
 *
 * It applies to an interface with exactly three alternates, the one without
 * endpoints counted.
 */
static void uacDropMislabelled(struct UacFunction *function, const struct UacStreamIf *stream)
{
    struct UacAlt *alts = &function->uf_Alts[stream->usi_FirstAlt];
    ULONG alternates = stream->usi_AltCount + ((stream->usi_ZeroAlt != UAC_NO_ALTERNATE) ? 1 : 0);

    if(alternates != UAC_MISLABEL_ALTERNATES)
    {
        return;
    }
    for(ULONG i = 1; i < stream->usi_AltCount; i++)
    {
        if(!alts[i].ua_Unusable && uacIsMislabelled(&alts[i - 1], &alts[i]))
        {
            alts[i].ua_Unusable = UACU_MISLABELLED;
        }
    }
}

/**
 * uacParseFacts10() - Set the facts of a filled model that 1.0 decides.
 * @build: the fill pass.
 * @function: the model.
 */
static void uacParseFacts10(const struct UacBuild *build, struct UacFunction *function)
{
    (void) build;
    function->uf_RateTarget = UACT_ENDPOINT;
    function->uf_OpenOrder = UACO_ALTERNATE_FIRST;
    for(ULONG i = 0; i < function->uf_StreamCount; i++)
    {
        uacDropMislabelled(function, &function->uf_Streams[i]);
    }
}

static const struct UacParseRules UacParseRules10 =
{
    .upr_Scope = uacParseScope10,
    .upr_Header = uacParseHeader10,
    .upr_Entity = uacParseEntity10,
    .upr_Rows = uacAddControlRows10,
    .upr_Alt = uacParseAlt10,
    .upr_Facts = uacParseFacts10,
    .upr_GeneralLength = sizeof(struct Adc1AsGeneralDesc),
    .upr_CsEndpointLength = sizeof(struct Adc1CsEndpointDesc),
    .upr_AnyClass = TRUE,
};

/**
 * uacParse10() - Parse an ADC 1.0 function (design §4.3).
 * @set: the descriptor set.
 * @quirks: the quirk set in force; copied into the model.
 * @out: the model to fill, or NULL to count only.
 * @room: the size of @out.
 *
 * Return: the size the model needs. @out is filled only when it is at least
 * that big.
 */
ULONG uacParse10(const struct UacDescSet *set, const struct UacQuirks *quirks, struct UacFunction *out, ULONG room)
{
    return uacParseWith(&UacParseRules10, set, quirks, out, room);
}
