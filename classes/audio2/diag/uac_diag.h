#ifndef UAC_DIAG_H
#define UAC_DIAG_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: diagnostics text
 *----------------------------------------------------------------------------
 * The dump (design §15.2), the descriptor-set text (design §15.3) and the
 * device summary (design §15.4), written to a string buffer
 * (common/cls_strbuf.h). Pure: the host suite prints the same text from the
 * same model, and keeps it as golden files.
 */

#include "common/cls_ep0.h"
#include "common/cls_strbuf.h"
#include "control/uac_control.h"
#include "control/uac_status.h"
#include "model/uac_model.h"
#include "stream/uac_stream.h"

/* Dump flags */
#define UACDUMPF_DESCRIPTORS 0x01   /* add the descriptor set (design §15.1) */
#define UACDUMPF_SUMMARY     0x02   /* the device summary instead of the dump and the states (design §15.4) */

void uacDiagSet(struct ClsStrBuf *strbuf, const struct UacDescSet *set);
void uacDiagQuirks(struct ClsStrBuf *strbuf, const struct UacQuirks *quirks);

struct UacClockTable;
struct UacPortMap;
void uacDiagDump(struct ClsStrBuf *strbuf, const struct UacFunction *function, const struct UacClockTable *clocks,
                 const struct UacPortMap *map, const struct UacControlCache *controls);

/* What the states section shows of a binding */
struct UacDiagStates
{
    const char *udg_State;                          /* the binding state's name */
    const struct ClsEp0Counters *udg_Ep0;           /* the binding's EP0 counters */
    const struct UacStatusCounters *udg_Status;     /* the status messages counted */
    const struct UacControlCounters *udg_Controls;  /* the control cache's reads and writes */
    ULONG udg_Lost;                                 /* strings and replies the set had no room for */
    UWORD udg_ValuesApplied;                        /* the user's stored control values at bind */
    UWORD udg_ValuesSkipped;                        /* their control gone or not the user's */
    UWORD udg_ValuesFailed;                         /* the device refused the write */
    UacEndpointAddress udg_StatusEndpoint;          /* the endpoint listened to, 0: none */
    UBYTE udg_Pad;                                  /* padding: rounds the size up to a multiple of four bytes */
};

void uacDiagStates(struct ClsStrBuf *strbuf, const struct UacDiagStates *states);
void uacDiagSummary(struct ClsStrBuf *strbuf, const struct UacFunction *function, const struct UacClockTable *clocks,
                    const struct UacPortMap *map, ULONG failedValues);
void uacDiagOpenPair(struct ClsStrBuf *strbuf, ULONG index, const struct UacOpenPair *pair);

extern const char *const UacSpeedNames[];       /* by UACS_* */
extern const char *const UacPairStateNames[];   /* by UACR_* */
extern const char *const UacPacingNames[];      /* by UACPC_* */
extern const char *const UacClockNames[];       /* by UACK_* */
extern const char *const UacValidityNames[];    /* by UACCV_* */
extern const char *const UacUnusableNames[];    /* by UACU_*: why an alternate setting can't be used */

#endif /* UAC_DIAG_H */
