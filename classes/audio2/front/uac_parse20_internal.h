#ifndef UAC_PARSE20_INTERNAL_H
#define UAC_PARSE20_INTERNAL_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ADC 2.0 parser's parts
 *----------------------------------------------------------------------------
 * Private to the parser's files (design §4.3):
 *  - uac_parse20.c: the entry, its two passes and the order of the steps;
 *  - uac_parse20_build.c: the model being built, the one part that knows
 *    there are two passes;
 *  - uac_parse20_entity.c: one AudioControl descriptor read as an entity,
 *    and a channel cluster read as the model's;
 *  - uac_parse20_control.c: the function's interfaces and its AudioControl
 *    interface: the entities, their control rows and their references;
 *  - uac_parse20_stream.c: the AudioStreaming interfaces and their
 *    alternate settings.
 */

#include "common/cls_bits.h"
#include "common/cls_desc.h"
#include "front/uac_parse.h"
#include "model/uac_wire20.h"

#define UAC_ID_BYTES           CLS_BIT_BYTES(UAC_ENTITY_IDS)
#define UAC_INTERFACE_BYTES    CLS_BIT_BYTES(UAC_INTERFACE_NUMBERS)

/* The length of each of the model's arrays: what a pass has added, or the
   room the counting pass found for the fill pass */
struct UacBuildCounts
{
    ULONG ubc_Entities;                      /* uf_Entities */
    ULONG ubc_Clusters;                      /* uf_Clusters */
    ULONG ubc_Controls;                      /* uf_Controls */
    ULONG ubc_Streams;                       /* uf_Streams */
    ULONG ubc_Alts;                          /* uf_Alts */
    ULONG ubc_Drops;                         /* uf_Drops */
};

/* One pass of the parser: where the model goes, and what the descriptors
   said so far */
struct UacBuild
{
    const struct UacDescSet *ub_Set;         /* the descriptor set parsed */
    const struct UacQuirks *ub_Quirks;       /* the quirk set in force */
    struct UacFunction *ub_Function;         /* the model filled; NULL while counting */
    struct UacBuildCounts ub_Added;          /* added so far: the next index of each array */
    struct UacBuildCounts ub_Room;           /* the fill pass: what the counting pass added; counting: 0 */
    struct ClsDescWalk ub_ControlAt;         /* stands on the AudioControl interface */
    UWORD ub_Version;                        /* bcdADC of the first valid header, 0: none yet */
    enum UacFault ub_Fault;                  /* from the scope search */
    UBYTE ub_Protocol;                       /* the AudioControl interface's bInterfaceProtocol */
    UacInterfaceNumber ub_FirstInterface;    /* the interface association's range */
    UBYTE ub_InterfaceCount;                 /* interfaces from ub_FirstInterface */
    UBYTE ub_Category;                       /* bCategory of the header */
    UacEndpointAddress ub_StatusEndpoint;    /* the AudioControl interface's interrupt IN address, 0: none */
    UBYTE ub_StatusInterval;                 /* its bInterval, as given */
    UBYTE ub_Valid[UAC_ID_BYTES];            /* IDs a valid descriptor has taken */
    UBYTE ub_Scope[UAC_INTERFACE_BYTES];     /* interfaces of the function */
};

/* What one AudioControl descriptor gives, before it is accepted */
struct UacParsed
{
    struct UacEntity upd_Entity;             /* the entity as it goes into the model */
    const struct Adc2Cluster *upd_Cluster;   /* NULL: the entity has none of its own */
    const UBYTE *upd_Controls;               /* control bitmaps, upd_ControlSets of them */
    const enum UacControlKind *upd_Pairs;    /* the kind per bit pair */
    const UBYTE *upd_Crosspoints;            /* a mixer's bmMixerControls */
    ULONG upd_ControlBytes;                  /* bytes per bitmap: 1, 2 or 4 */
    ULONG upd_ControlSets;                   /* 1, or a feature unit's channels plus the master; 0: none */
    ULONG upd_PairCount;                     /* entries in upd_Pairs */
    ULONG upd_CrosspointBytes;               /* bytes of upd_Crosspoints, 0: none */
    enum UacDropReason upd_Reason;           /* why it is invalid; UACD_REASONS: valid */
};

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

/**
 * uacInterfaceAt() - Read the interface descriptor a walk stands on.
 * @walk: the walk.
 *
 * Return: the descriptor, or NULL if it is none or too short.
 */
static inline const struct Usb2InterfaceDesc *uacInterfaceAt(const struct ClsDescWalk *walk)
{
    if((walk->cdw_Type != UDT_INTERFACE) || (walk->cdw_Length < sizeof(struct Usb2InterfaceDesc)))
    {
        return NULL;
    }
    return (const struct Usb2InterfaceDesc *) walk->cdw_Desc;
}

/* uac_parse20_build.c */
void uacBuildBegin(struct UacBuild *build, const struct UacDescSet *set, const struct UacQuirks *quirks,
                   struct UacFunction *function, const struct UacBuildCounts *room);
ULONG uacBuildLayout(const struct UacBuildCounts *counts, struct UacFunction *function);
void uacBuildEntity(struct UacBuild *build, const struct UacEntity *entity);
UacClusterRef uacBuildCluster(struct UacBuild *build, const struct UacCluster *cluster);
void uacBuildControl(struct UacBuild *build, const struct UacControl *control);
void uacBuildTrimControls(struct UacBuild *build, ULONG count);
void uacBuildStream(struct UacBuild *build, const struct UacStreamIf *stream);
void uacBuildAlt(struct UacBuild *build, const struct UacAlt *alt);
void uacBuildDrop(struct UacBuild *build, ULONG offset, UacEntityId entity, enum UacDropReason reason);

/* uac_parse20_entity.c */
BOOL uacParseEntity(const struct ClsDescWalk *walk, struct UacParsed *parsed);
void uacReadCluster(const struct Adc2Cluster *wire, struct UacCluster *cluster);

/* uac_parse20_control.c */
void uacParseScope(struct UacBuild *build);
void uacParseControlSweep(struct UacBuild *build);
void uacParseReferenceSweep(struct UacBuild *build);

/* uac_parse20_stream.c */
void uacParseStreams(struct UacBuild *build);
void uacFinishStreams(struct UacFunction *function);

#endif /* UAC_PARSE20_INTERNAL_H */
