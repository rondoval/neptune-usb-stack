#ifndef UAC_QUIRKS_H
#define UAC_QUIRKS_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: quirk table
 *----------------------------------------------------------------------------
 * Device facts as data (arch rule 6, design §13). Each bit is read by one
 * layer, at setup. The bit numbers are stored in the device settings (the
 * forced masks, design §14.2): append new bits, never renumber.
 */

#include "model/uac_model.h"

#define UACQ_IGNORE_CTRL_ERRORS  (1UL << 0)   /* codec: a failed control request counts as done */
#define UACQ_NO_SELECTOR_WRITE   (1UL << 1)   /* clock: never write a clock selector */
#define UACQ_CLOCK_FIXED         (1UL << 2)   /* clock: no rate request */
#define UACQ_SLOW_CLOCK          (1UL << 3)   /* clock: validity polled 100 ms x 50 */
#define UACQ_RATE_48K_ONLY       (1UL << 4)   /* clock: RANGE unsupported, 48 kHz */
#define UACQ_ALT_RATE_PAIRS      (1UL << 5)   /* parser: rate pairs per alternate */
#define UACQ_LEGACY_ORDER        (1UL << 6)   /* parser: alternate, then rate */
#define UACQ_VALID_ALTS          (1UL << 7)   /* plan: valid alternate settings read at open */
#define UACQ_PARTNER_SEARCH      (1UL << 8)   /* plan: implicit partner at interface +-1 */
#define UACQ_PREFER_IMPLICIT     (1UL << 9)   /* plan: implicit even with a feedback endpoint */
#define UACQ_NEVER_IMPLICIT      (1UL << 10)  /* plan: no generic implicit rule */
#define UACQ_PLAYBACK_FIRST      (1UL << 11)  /* stream: OUT starts before IN */
#define UACQ_FB_FRAME_JUMP       (1UL << 12)  /* plan: the +-0xF000 feedback correction */
#define UACQ_FB_SKIP_FIRST       (1UL << 13)  /* plan: the first 4 feedback values ignored */
#define UACQ_NO_PITCH            (1UL << 14)  /* stream: pitch never enabled */
#define UACQ_FULL_RESETUP        (1UL << 15)  /* stream: alternate 0, clock, alternate at a restart */
#define UACQ_NEVER_ALT0          (1UL << 16)  /* stream: no alternate 0 at close */
#define UACQ_FIRST_REQUEST_DELAY (1UL << 17)  /* glue: 4 s before the first request */
#define UACQ_NO_SUSPEND          (1UL << 18)  /* glue: never suspended */
#define UACQ_NO_RATE_READBACK     (1UL << 19)  /* clock: an endpoint's rate is not read back */
#define UACQ_SYNC_AS_ADAPTIVE    (1UL << 20)  /* parser: playback is adaptive, capture synchronous, whatever the
                                                 endpoints say, and no synch endpoint is looked for */
#define UACQ_BITS                21

#define UACQ_PAUSE_BUILT_IN      0xff         /* a settings pause that keeps the table's */
#define UACQ_ANY_PRODUCT         0x10000      /* an entry for a whole vendor */

/* One row of the table */
struct UacQuirkEntry
{
    const char *uqe_Manufacturer;            /* a prefix the manufacturer string must have, or NULL */
    /* uqe_RateLimitCount of them, NULL: none */
    const struct UacRateLimit *uqe_RateLimits;
    /* uqe_ControlFixCount of them, NULL: none */
    const struct UacControlFix *uqe_ControlFixes;
    /* uqe_StatusRemapCount of them, NULL: none */
    const struct UacStatusRemap *uqe_StatusRemaps;
    /* uqe_RateRuleCount of them, NULL: none */
    const struct UacRateRule *uqe_RateRules;
    ULONG uqe_Product;                       /* idProduct, or UACQ_ANY_PRODUCT */
    ULONG uqe_Bits;                          /* UACQ_* */
    ULONG uqe_SkipInterfaces;                /* bit n: interface n left out */
    UWORD uqe_Vendor;                        /* idVendor */
    UBYTE uqe_RateLimitCount;                /* rows in uqe_RateLimits */
    UBYTE uqe_ControlFixCount;               /* rows in uqe_ControlFixes */
    UBYTE uqe_StatusRemapCount;              /* rows in uqe_StatusRemaps */
    UBYTE uqe_RateRuleCount;                 /* rows in uqe_RateRules */
    UBYTE uqe_RequestPause;                  /* ms */
    UBYTE uqe_InterfacePause;                /* ms */
    UacEndpointAddress uqe_PartnerEndpoint;  /* fixed implicit partner's address, 0: none */
    UacInterfaceNumber uqe_PartnerInterface; /* its interface, at alternate 1 */
};

void uacQuirkLookup(UWORD vendor, UWORD product, const char *manufacturer, struct UacQuirks *quirks);
void uacQuirkForce(struct UacQuirks *quirks, ULONG forcedOn, ULONG forcedOff, UBYTE requestPause,
                   UBYTE interfacePause);
const char *uacQuirkName(ULONG bit);
BOOL uacQuirkFixMatches(const struct UacControlFix *fix, const struct UacControl *control);
BOOL uacQuirkLeavesAlone(const struct UacQuirks *quirks, const struct UacControl *control);
UacEntityId uacQuirkRoleEntity(const struct UacQuirks *quirks, enum UacRole role);
BOOL uacQuirkHasRole(const struct UacQuirks *quirks, UacEntityId entity);

extern const struct UacQuirkEntry UacQuirkTable[];
extern const ULONG UacQuirkTableSize;

#endif /* UAC_QUIRKS_H */
