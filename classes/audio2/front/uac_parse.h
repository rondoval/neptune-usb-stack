#ifndef UAC_PARSE_H
#define UAC_PARSE_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: descriptor parsers
 *----------------------------------------------------------------------------
 * A parser turns a descriptor set into the function model (design §4.3). It
 * runs twice: with no output it only counts and returns the size the model
 * needs; with an output of that size it fills it. A fault that loses the
 * function is recorded in uf_Fault, so the dump still shows the model.
 */

#include "model/uac_model.h"

typedef ULONG (*UacParser)(const struct UacDescSet *set, const struct UacQuirks *quirks, struct UacFunction *out,
                           ULONG room);

ULONG uacParse10(const struct UacDescSet *set, const struct UacQuirks *quirks, struct UacFunction *out,
                 ULONG room);
ULONG uacParse20(const struct UacDescSet *set, const struct UacQuirks *quirks, struct UacFunction *out,
                 ULONG room);

#endif /* UAC_PARSE_H */
