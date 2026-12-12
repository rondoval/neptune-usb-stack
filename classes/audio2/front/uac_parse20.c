/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ADC 2.0 parser
 *----------------------------------------------------------------------------
 * Pure: 2.0's steps of the parse (uac_parse.c), as its rules:
 *  - the scope: the interface association whose range is the function
 *    (uac_parse20_control.c);
 *  - the header, and control rows from bit pairs (uac_parse20_control.c);
 *  - an AudioControl descriptor read as an entity (uac_parse20_entity.c);
 *  - an alternate setting read (uac_parse20_stream.c);
 *  - the facts 2.0 decides: the rate is a clock source's, and the clock is
 *    set before the alternate unless a quirk says otherwise.
 */

#include "front/uac_parse20_internal.h"
#include "quirks/uac_quirks.h"

/**
 * uacParseFacts20() - Set the facts of a filled model that 2.0 decides.
 * @build: the fill pass.
 * @function: the model.
 */
static void uacParseFacts20(const struct UacBuild *build, struct UacFunction *function)
{
    function->uf_RateTarget = UACT_CLOCK_SOURCE;
    function->uf_OpenOrder = (build->ub_Quirks->uq_Bits & UACQ_LEGACY_ORDER) ? UACO_ALTERNATE_FIRST : UACO_CLOCK_FIRST;
}

static const struct UacParseRules UacParseRules20 =
{
    .upr_Scope = uacParseScope20,
    .upr_Header = uacParseHeader20,
    .upr_Entity = uacParseEntity20,
    .upr_Rows = uacAddControlRows20,
    .upr_Alt = uacParseAlt20,
    .upr_Facts = uacParseFacts20,
    .upr_GeneralLength = sizeof(struct Adc2AsGeneralDesc),
    .upr_CsEndpointLength = sizeof(struct Adc2CsEndpointDesc),
};

/**
 * uacParse20() - Parse an ADC 2.0 function (design §4.3).
 * @set: the descriptor set.
 * @quirks: the quirk set in force; copied into the model.
 * @out: the model to fill, or NULL to count only.
 * @room: the size of @out.
 *
 * Return: the size the model needs. @out is filled only when it is at least
 * that big.
 */
ULONG uacParse20(const struct UacDescSet *set, const struct UacQuirks *quirks, struct UacFunction *out, ULONG room)
{
    return uacParseWith(&UacParseRules20, set, quirks, out, room);
}
