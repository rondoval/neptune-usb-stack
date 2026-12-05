#ifndef UAC_PARSE10_INTERNAL_H
#define UAC_PARSE10_INTERNAL_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ADC 1.0 parser's parts
 *----------------------------------------------------------------------------
 * Private to the 1.0 parser's files (design §4.3), which hold 1.0's steps of
 * the shared parse (uac_parse_internal.h):
 *  - uac_parse10.c: the entry, the rules and the facts 1.0 decides;
 *  - uac_parse10_entity.c: one AudioControl descriptor read as an entity,
 *    and a channel cluster read as the model's;
 *  - uac_parse10_control.c: the function's interfaces, the header and the
 *    control rows;
 *  - uac_parse10_stream.c: one alternate setting of an AudioStreaming
 *    interface;
 *  - uac_parse10_rates.c: the rates an alternate lists, and the quirk set's
 *    rules for them.
 */

#include "front/uac_parse_internal.h"
#include "model/uac_wire10.h"

/**
 * uacIsPcm10() - Tell whether a 1.0 format tag is PCM as the class streams
 * it (behaviour §5).
 * @tag: wFormatTag.
 *
 * Return: TRUE for the PCM tag, and for tag 0 and the vendor's tags, which
 * devices use for PCM; FALSE for unsigned 8-bit, float, A-law, mu-law and
 * the tags that name nothing.
 */
static inline BOOL uacIsPcm10(ULONG tag)
{
    return (tag == FMT1_PCM) || !tag || (tag >= FMT1_VENDOR_TAGS);
}

/* uac_parse10_entity.c */
BOOL uacParseEntity10(const struct ClsDescWalk *walk, struct UacParsed *parsed);

/* uac_parse10_control.c */
void uacParseScope10(struct UacBuild *build);
void uacParseHeader10(struct UacBuild *build, const struct ClsDescWalk *walk);
void uacAddControlRows10(struct UacBuild *build, const struct UacParsed *parsed);

/* uac_parse10_stream.c */
void uacParseAlt10(struct UacBuild *build, const struct ClsDescWalk *at, struct UacStreamIf *stream);

#define UAC_RANGE_RATES10  2   /* a continuous range of rates: its lower and upper end */

/* uac_parse10_rates.c */
void uacFillRates10(struct UacBuild *build, struct UacAlt *alt, const struct UacAltDescs *descs,
                    const struct Fmt1TypeIFormatDesc *format);
enum UacUnusable uacRateVerdict10(const struct UacBuild *build, const struct Fmt1TypeIFormatDesc *format);

#endif /* UAC_PARSE10_INTERNAL_H */
