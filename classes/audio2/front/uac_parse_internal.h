#ifndef UAC_PARSE_INTERNAL_H
#define UAC_PARSE_INTERNAL_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the parsers' shared parts
 *----------------------------------------------------------------------------
 * Private to the parsers' files (design §4.3). What every version's parser
 * does the same way is here once:
 *  - uac_parse.c: the two passes and the order of the steps;
 *  - uac_parse_build.c: the model being built, the one part that knows there
 *    are two passes;
 *  - uac_parse_control.c: the AudioControl interface found and swept: its
 *    status endpoint, its entities accepted with their rows and clusters,
 *    their references checked;
 *  - uac_parse_stream.c: the AudioStreaming interfaces walked, an
 *    alternate's descriptors gathered, its endpoints filled, and the finish
 *    that needs the whole model.
 * A version gives its own steps as a struct UacParseRules (uac_parse10.c,
 * uac_parse20.c), and its AudioControl descriptors as a table of struct
 * UacEntityRule.
 */

#include "common/cls_bits.h"
#include "common/cls_desc.h"
#include "front/uac_parse.h"
#include "model/uac_wire.h"

#define UAC_ID_BYTES           CLS_BIT_BYTES(UAC_ENTITY_IDS)
#define UAC_STREAM_ENDPOINTS   2     /* data, then feedback */
#define UAC_ENTITY_ID_OFFSET   3     /* a terminal's or unit's ID is its descriptor's fourth byte */

struct UacParseRules;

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
    ULONG ubc_Rates;                         /* uf_Rates */
};

/* One pass of the parser: where the model goes, and what the descriptors
   said so far */
struct UacBuild
{
    const struct UacDescSet *ub_Set;         /* the descriptor set parsed */
    const struct UacQuirks *ub_Quirks;       /* the quirk set in force */
    const struct UacParseRules *ub_Rules;    /* the version's steps */
    struct UacFunction *ub_Function;         /* the model filled; NULL while counting */
    struct UacBuildCounts ub_Added;          /* added so far: the next index of each array */
    struct UacBuildCounts ub_Room;           /* the fill pass: what the counting pass added; counting: 0 */
    struct ClsDescWalk ub_ControlAt;         /* stands on the AudioControl interface */
    UWORD ub_Version;                        /* bcdADC of the first valid header, 0: none yet */
    enum UacFault ub_Fault;                  /* from the scope search */
    UBYTE ub_Protocol;                       /* the AudioControl interface's bInterfaceProtocol */
    UBYTE ub_Category;                       /* bCategory of the header */
    UacEndpointAddress ub_StatusEndpoint;    /* the AudioControl interface's interrupt IN address, 0: none */
    UBYTE ub_StatusInterval;                 /* its bInterval, as given */
    UBYTE ub_Valid[UAC_ID_BYTES];            /* IDs a valid descriptor has taken */
    UBYTE ub_Scope[UAC_INTERFACE_SET_BYTES];     /* interfaces of the function */
};

/* What one AudioControl descriptor gives, before it is accepted */
struct UacParsed
{
    struct UacEntity upd_Entity;             /* the entity as it goes into the model */
    struct UacCluster upd_Cluster;           /* its own channel cluster, read; valid with upd_HasCluster */
    const UBYTE *upd_Controls;               /* control bitmaps, upd_ControlSets of them */
    const enum UacControlKind *upd_Pairs;    /* the kind per control of a bitmap */
    const UBYTE *upd_Crosspoints;            /* a mixer's bmMixerControls */
    ULONG upd_ControlBytes;                  /* bytes per bitmap */
    ULONG upd_ControlSets;                   /* 1, or a feature unit's channels plus the master; 0: none */
    ULONG upd_PairCount;                     /* entries in upd_Pairs */
    ULONG upd_CrosspointBytes;               /* bytes of upd_Crosspoints, 0: none */
    enum UacDropReason upd_Reason;           /* why it is invalid; UACD_REASONS: valid */
    BOOL upd_HasCluster;                     /* the entity has a cluster of its own */
};

typedef BOOL (*UacEntityParse)(const struct ClsDescWalk *walk, struct UacParsed *parsed);

/* One row per AudioControl descriptor subtype of a version that is an
   entity */
struct UacEntityRule
{
    /* reads the subtype's fields; FALSE, with upd_Reason set, for an invalid one */
    UacEntityParse uer_Parse;
    const enum UacControlKind *uer_Pairs; /* the kind per control of a bitmap; NULL: controls not parsed */
    UBYTE uer_PairCount;                  /* entries in uer_Pairs */
    UBYTE uer_Minimum;                    /* the fixed part, checked before uer_Parse runs */
    UBYTE uer_Subtype;                    /* the bDescriptorSubtype */
    enum UacEntityKind uer_Kind;          /* the entity the descriptor makes */
};

/* The descriptors of one alternate setting a parser looks at */
struct UacAltDescs
{
    const UBYTE *uad_General;                         /* the AS general descriptor, NULL: none valid */
    const UBYTE *uad_Format;                          /* the format type descriptor, NULL: none valid */
    /* the first endpoint descriptors, data then feedback; NULL: none or too short */
    const struct Usb2EndpointDesc *uad_Endpoint[UAC_STREAM_ENDPOINTS];
    const UBYTE *uad_Companion[UAC_STREAM_ENDPOINTS]; /* SuperSpeed companion after endpoint n */
    /* SuperSpeedPlus isochronous companion after endpoint n */
    const UBYTE *uad_IsoCompanion[UAC_STREAM_ENDPOINTS];
    const UBYTE *uad_CsAfter[UAC_STREAM_ENDPOINTS];   /* class-specific endpoint after endpoint n */
    const UBYTE *uad_CsBefore;                         /* ... before the first endpoint */
    ULONG uad_FormatLength;                           /* uad_Format's bLength */
    ULONG uad_EndpointLength[UAC_STREAM_ENDPOINTS];   /* uad_Endpoint[n]'s bLength */
    UBYTE uad_Protocol;                               /* the interface's bInterfaceProtocol */
    UBYTE uad_Pad[3];                                 /* padding: keeps uad_Endpoints long-aligned */
    ULONG uad_Endpoints;                              /* endpoint descriptors seen, even past UAC_STREAM_ENDPOINTS */
};

/* A version's own steps, called by the shared ones */
struct UacParseRules
{
    /* find the function's interfaces: ub_ControlAt, ub_Protocol, ub_Scope and ub_Fault */
    void (*upr_Scope)(struct UacBuild *build);
    /* read an AudioControl header: ub_Version and what else it gives */
    void (*upr_Header)(struct UacBuild *build, const struct ClsDescWalk *walk);
    /* read one AudioControl descriptor as an entity: TRUE if valid; FALSE with upd_Reason set for an
       invalid one, FALSE with UACD_REASONS for no entity */
    BOOL (*upr_Entity)(const struct ClsDescWalk *walk, struct UacParsed *parsed);
    /* add an accepted entity's control rows from its bitmaps */
    void (*upr_Rows)(struct UacBuild *build, const struct UacParsed *parsed);
    /* add one alternate setting with endpoints, and count it into its stream */
    void (*upr_Alt)(struct UacBuild *build, const struct ClsDescWalk *at, struct UacStreamIf *stream);
    /* set the facts of a filled model that the version decides: its fault, rate target and open order */
    void (*upr_Facts)(const struct UacBuild *build, struct UacFunction *function);
    ULONG upr_GeneralLength;                 /* the shortest valid AS general descriptor */
    ULONG upr_CsEndpointLength;              /* the shortest valid class-specific endpoint descriptor */
    BOOL upr_AnyClass;                       /* a stream in scope counts whatever its interface class */
};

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

/* uac_parse.c */
ULONG uacParseWith(const struct UacParseRules *rules, const struct UacDescSet *set, const struct UacQuirks *quirks,
                   struct UacFunction *out, ULONG room);

/* uac_parse_build.c */
void uacBuildBegin(struct UacBuild *build, const struct UacParseRules *rules, const struct UacDescSet *set,
                   const struct UacQuirks *quirks, struct UacFunction *function, const struct UacBuildCounts *room);
ULONG uacBuildLayout(const struct UacBuildCounts *counts, struct UacFunction *function);
void uacBuildEntity(struct UacBuild *build, const struct UacEntity *entity);
UacClusterRef uacBuildCluster(struct UacBuild *build, const struct UacCluster *cluster);
void uacBuildControl(struct UacBuild *build, const struct UacControl *control);
void uacBuildTrimControls(struct UacBuild *build, ULONG count);
void uacBuildStream(struct UacBuild *build, const struct UacStreamIf *stream);
void uacBuildAlt(struct UacBuild *build, const struct UacAlt *alt);
void uacBuildDrop(struct UacBuild *build, ULONG offset, UacEntityId entity, enum UacDropReason reason);
const ULONG *uacBuildRatesAt(const struct UacBuild *build);
void uacBuildRate(struct UacBuild *build, ULONG rate);

/* uac_parse_control.c */
BOOL uacScopeControl(struct UacBuild *build, const struct ClsDescWalk *walk);
void uacScopeSkipQuirks(struct UacBuild *build);
BOOL uacShort(struct UacParsed *parsed, ULONG length, ULONG minimum, enum UacDropReason reason);
void uacNoteControls(struct UacParsed *parsed, const UBYTE *controls, ULONG bytes, ULONG sets);
void uacNoteSources(struct UacParsed *parsed, const UBYTE *sources, ULONG count);
void uacClusterPositions(struct UacCluster *cluster, ULONG positions, ULONG rawData);
BOOL uacParseEntityBy(const struct UacEntityRule *rules, ULONG count, const struct ClsDescWalk *walk,
                      struct UacParsed *parsed);
void uacParseControlSweep(struct UacBuild *build);
void uacParseReferenceSweep(struct UacBuild *build);

/* uac_parse_stream.c */
void uacGatherAlt(struct UacAltDescs *descs, const struct ClsDescWalk *at, const struct UacParseRules *rules);
void uacFillEndpoint(const struct UacBuild *build, struct UacEndpoint *out, const struct UacAltDescs *descs,
                     ULONG index);
const UBYTE *uacCsEndpoint(const struct UacAltDescs *descs);
enum UacLockUnit uacLockUnit(UBYTE code);
enum UacUnusable uacSampleVerdict(const struct UacFormat *format);
enum UacUnusable uacEndpointVerdict(const struct UacAlt *alt, const struct UacAltDescs *descs);
void uacStreamTakeAlt(struct UacStreamIf *stream, const struct UacAlt *alt);
ULONG uacPairLow(ULONG top);
void uacParseStreams(struct UacBuild *build);
void uacFinishStreams(struct UacFunction *function);

#endif /* UAC_PARSE_INTERNAL_H */
