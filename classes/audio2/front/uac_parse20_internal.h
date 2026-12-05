#ifndef UAC_PARSE20_INTERNAL_H
#define UAC_PARSE20_INTERNAL_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ADC 2.0 parser's parts
 *----------------------------------------------------------------------------
 * Private to the 2.0 parser's files (design §4.3), which hold 2.0's steps of
 * the shared parse (uac_parse_internal.h):
 *  - uac_parse20.c: the entry and the rules;
 *  - uac_parse20_entity.c: one AudioControl descriptor read as an entity,
 *    and a channel cluster read as the model's;
 *  - uac_parse20_control.c: the function's interfaces, the header and the
 *    control rows;
 *  - uac_parse20_stream.c: one alternate setting of an AudioStreaming
 *    interface.
 */

#include "front/uac_parse_internal.h"
#include "model/uac_wire20.h"

/**
 * uacAccess() - Turn a control's bit pair into neutral access flags.
 * @bitmap: the bmControls field, assembled.
 * @pair: the control's pair index.
 *
 * Return: 0, UACA_READ, or UACA_READ | UACA_WRITE.
 */
static inline UBYTE uacAccess(ULONG bitmap, ULONG pair)
{
    UBYTE access = uacControlAccess(bitmap, pair);

    return access ? (UBYTE) (UACA_READ | ((access == ADC2_CONTROL_WRITABLE) ? UACA_WRITE : 0)) : 0;
}

/* uac_parse20_entity.c */
BOOL uacParseEntity20(const struct ClsDescWalk *walk, struct UacParsed *parsed);
void uacReadCluster20(const struct Adc2Cluster *wire, struct UacCluster *cluster);

/* uac_parse20_control.c */
void uacParseScope20(struct UacBuild *build);
void uacParseHeader20(struct UacBuild *build, const struct ClsDescWalk *walk);
void uacAddControlRows20(struct UacBuild *build, const struct UacParsed *parsed);

/* uac_parse20_stream.c */
void uacParseAlt20(struct UacBuild *build, const struct ClsDescWalk *at, struct UacStreamIf *stream);

#endif /* UAC_PARSE20_INTERNAL_H */
