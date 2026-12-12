#ifndef UAC_NAMES_H
#define UAC_NAMES_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: what the class calls things
 *----------------------------------------------------------------------------
 * Pure (design §14.7). The names of the function's terminals and units, of
 * a control's place in its unit, of a selector's pins and of a graphic
 * equalizer's bands: for the device window, which asks the binding task
 * for them, for AHI's output and input choices, and for the device summary
 * (diag/uac_summary.c). A name is ASCII; one written into a string buffer
 * is cut to it.
 */

#include "common/cls_strbuf.h"
#include "model/uac_graph.h"
#include "model/uac_model.h"

const char *uacTerminalName(const struct UacFunction *function, UacEntityId terminal);
void uacNameEntity(const struct UacFunction *function, UacEntityId id, struct ClsStrBuf *strbuf);
void uacNamePlace(const struct UacFunction *function, const struct UacControl *control, struct ClsStrBuf *strbuf);
void uacNameLabel(const struct UacFunction *function, const struct UacControl *control, struct ClsStrBuf *strbuf);
void uacNamePin(const struct UacFunction *function, UacEntityId selector, UacPin pin, struct ClsStrBuf *strbuf);
void uacNameClusterChannel(const struct UacFunction *function, const struct UacCluster *cluster, ULONG channel,
                           struct ClsStrBuf *strbuf);
ULONG uacNameReached(const struct UacFunction *function, UacEntityId from, enum UacGraphDirection direction,
                     struct ClsStrBuf *strbuf);
const char *uacBandName(ULONG band);

#endif /* UAC_NAMES_H */
