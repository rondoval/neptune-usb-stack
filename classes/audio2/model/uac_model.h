#ifndef UAC_MODEL_H
#define UAC_MODEL_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the function model
 *----------------------------------------------------------------------------
 * What the parser makes of a descriptor set, in neutral terms: no wire
 * selector code and no version appear here. One allocation, built in two
 * passes (count, then fill) and read-only afterwards; it points only into
 * the descriptor set, which lives as long as the model. Three fields keep
 * wire bits as given, for the dump and the parse (ucl_Config, ufo_Formats,
 * ue_Attributes); no service reads them.
 */

#include "model/uac_set.h"

#define UAC_ENTITY_IDS      256   /* the ID space: 8-bit IDs, 0 reserved */
#define UAC_INTERFACE_NUMBERS 256 /* the bInterfaceNumber space */
#define UAC_INTERFACE_SET_BYTES (UAC_INTERFACE_NUMBERS / 8) /* a bit per interface number */
#define UAC_MAX_CHANNELS    64    /* channels per cluster (behaviour §2) */
#define UAC_MAX_SUBSLOT     4     /* bytes per sample: a Type I subslot holds 1 to 4 */
#define UAC_MAX_CONTROLS    4096  /* control rows per function */
#define UAC_MIXER_CONTROLS   256   /* crosspoint bits kept of a mixer unit's bitmap */
#define UAC_NO_ALTERNATE    0xff  /* a stream without a zero-bandwidth alternate */
#define UAC_TOP_RATE        384000 /* Hz: nothing above is offered (arch §6.4) */

/* Kinds of entity (ADC 2.0 §3.13 and §4.7.2) */
enum UacEntityKind : UBYTE
{
    UACE_NONE,
    UACE_INPUT_TERMINAL,
    UACE_OUTPUT_TERMINAL,
    UACE_MIXER,
    UACE_SELECTOR,
    UACE_FEATURE,
    UACE_CLOCK_SOURCE,
    UACE_CLOCK_SELECTOR,
    UACE_CLOCK_MULTIPLIER,
    UACE_RATE_CONVERTER,
    UACE_EFFECT,
    UACE_PROCESSING,
    UACE_EXTENSION,
    UACE_KINDS
};

/* Channel positions: ADC 2.0 §4.1's 27 positions as the common set, each
   its bit number + 1; 1.0's and 3.0's positions map into them */
enum UacPosition : UBYTE
{
    UACP_UNKNOWN,
    UACP_FL,
    UACP_FR,
    UACP_FC,
    UACP_LFE,
    UACP_BL,
    UACP_BR,
    UACP_FLC,
    UACP_FRC,
    UACP_BC,
    UACP_SL,
    UACP_SR,
    UACP_TC,
    UACP_TFL,
    UACP_TFC,
    UACP_TFR,
    UACP_TBL,
    UACP_TBC,
    UACP_TBR,
    UACP_TFLC,
    UACP_TFRC,
    UACP_LLFE,
    UACP_RLFE,
    UACP_TSL,
    UACP_TSR,
    UACP_BOTTOM_C,
    UACP_BLC,
    UACP_BRC,
    UACP_MONO,       /* the one channel of a cluster that names no position */
    UACP_POSITIONS
};

/* Control kinds, neutral: the codec maps each to its version's selector */
enum UacControlKind : UBYTE
{
    UACC_NONE,
    UACC_MUTE,
    UACC_VOLUME,
    UACC_BASS,
    UACC_MID,
    UACC_TREBLE,
    UACC_GRAPHIC_EQ,
    UACC_AGC,
    UACC_DELAY,
    UACC_BASS_BOOST,
    UACC_LOUDNESS,
    UACC_INPUT_GAIN,
    UACC_INPUT_GAIN_PAD,
    UACC_PHASE_INVERTER,
    UACC_HIGHPASS_FILTER,
    UACC_PHANTOM_POWER,
    UACC_SELECTOR,
    UACC_CONNECTOR,
    UACC_COPY_PROTECT,
    UACC_OVERLOAD,
    UACC_UNDERFLOW,
    UACC_OVERFLOW,
    UACC_MIXER,
    UACC_CLOCK_FREQUENCY,
    UACC_CLOCK_VALIDITY,
    UACC_CLOCK_SELECTOR,
    UACC_ACTIVE_ALTERNATE,
    UACC_VALID_ALTERNATES,
    UACC_PITCH,
    UACC_KINDS
};

/* A control's access, neutral */
#define UACA_READ   0x01
#define UACA_WRITE  0x02

/* Why a descriptor was dropped */
enum UacDropReason : UBYTE
{
    UACD_TOO_SHORT,          /* shorter than its fixed part */
    UACD_COUNT_PAST_END,     /* a count it states runs past its bLength */
    UACD_UNKNOWN_REFERENCE,  /* names an entity no valid descriptor has */
    UACD_DUPLICATE_ID,       /* a second valid descriptor with an ID taken */
    UACD_TOO_MANY_CHANNELS,  /* a feature unit past UAC_MAX_CHANNELS */
    UACD_RESERVED_ID,        /* ID 0 */
    UACD_TOO_MANY_CONTROLS,  /* past UAC_MAX_CONTROLS: its controls are left out */
    UACD_REASONS
};

/* Why an alternate setting can't stream; 0 when it can */
enum UacUnusable : UBYTE
{
    UACU_USABLE,
    UACU_PROTOCOL,           /* not the protocol of the function's version */
    UACU_NO_GENERAL,         /* no valid AS general descriptor */
    UACU_NO_FORMAT,          /* no valid format type descriptor */
    UACU_FORMAT_TYPE,        /* not Type I */
    UACU_NOT_PCM,            /* an encoding the class doesn't stream */
    UACU_SUBSLOT,            /* a subslot not 1 to 4 bytes */
    UACU_NO_CHANNELS,        /* no channel, or more than UAC_MAX_CHANNELS */
    UACU_NO_ENDPOINT,        /* no endpoint descriptor */
    UACU_NOT_ISOCHRONOUS,    /* its data endpoint is not isochronous */
    UACU_NO_PAYLOAD,         /* wMaxPacketSize 0 */
    UACU_RATE_LIMIT,         /* the quirk set allows it no rate */
    UACU_NO_RATES,           /* it lists rates, and every one is 0 */
    UACU_SYNCH,              /* its synch endpoint is not the one its data endpoint names */
    UACU_MISLABELLED,        /* it says mono and carries stereo (behaviour §5) */
    UACU_REASONS
};

/* Faults that lose the whole function */
enum UacFault : UBYTE
{
    UACF_NONE,
    UACF_NO_CONTROL_INTERFACE,  /* the bound interface is not in the set */
    UACF_NO_IAD,                /* no interface association covers it */
    UACF_NO_HEADER,             /* no valid AC header */
    UACF_NO_STREAMS,            /* no AudioStreaming interface: a MIDI device's AudioControl interface, or a
                                   function that only has controls */
    UACF_FAULTS
};

/* Version facts the services read instead of the version (design §3.1):
   where the rate is set */
enum UacRateTarget : UBYTE
{
    UACT_CLOCK_SOURCE,
    UACT_ENDPOINT
};

/* ...and what an open sets first */
enum UacOpenOrder : UBYTE
{
    UACO_CLOCK_FIRST,
    UACO_ALTERNATE_FIRST
};

/* The unit of an alternate's lock delay; 1.0 and 2.0 give the same three */
enum UacLockUnit : UBYTE
{
    UACLD_NONE,               /* undefined, or a reserved code: no delay */
    UACLD_MILLISECONDS,
    UACLD_SAMPLES,            /* decoded PCM samples */
    UACLD_UNITS
};

/* Quirk data lists (design §13.2) */
struct UacRateLimit
{
    ULONG url_Min;               /* Hz */
    ULONG url_Max;               /* Hz; 0 with url_Min 0: no rate at all */
    UacAltSetting url_Alternate; /* 0: every alternate not listed */
};

/* What a rate rule does to the rates an ADC 1.0 alternate lists (behaviour §5, §15 "rate fixes") */
enum UacRateRuleKind : UBYTE
{
    UACRR_REPLACE,            /* a listed urr_Listed is really urr_Real */
    UACRR_ONE_UNLESS_SINGLE,  /* an alternate that lists more than one rate, or a range, runs at urr_Real only */
    UACRR_SINGLE_ONLY         /* an alternate is used only when it lists one rate, and that one of urr_Allowed */
};

#define UAC_RULE_ALLOWED_RATES 2  /* the rates a UACRR_SINGLE_ONLY rule names */

/* One rate rule of a device's quirk set */
struct UacRateRule
{
    union
    {
        struct
        {
            ULONG urr_Listed;      /* UACRR_REPLACE: Hz, the rate as the descriptor lists it */
            ULONG urr_Real;        /* UACRR_REPLACE, UACRR_ONE_UNLESS_SINGLE: Hz, the rate the alternate runs at */
        };
        ULONG urr_Allowed[UAC_RULE_ALLOWED_RATES]; /* UACRR_SINGLE_ONLY: Hz, the rates such an alternate may list */
    };
    UWORD urr_MaxPacket;           /* with urr_Alternate: the data endpoint's wMaxPacketSize the alternate has */
    UacAltSetting urr_Alternate;   /* UACRR_REPLACE: only this alternate, when it lists one rate and has
                                      urr_MaxPacket; 0: every alternate, each listed rate */
    enum UacRateRuleKind urr_Kind; /* what the rule does */
};

/* What a control fix does to a control (behaviour §10); append, never renumber */
enum UacControlFixKind : UBYTE
{
    UACX_RANGE,              /* replace MIN, MAX and RES */
    UACX_DB_SCALE,           /* the raw range spans ucx_Res 1/256 dB, up to 0 dB */
    UACX_LOWEST_IS_MUTE,     /* the lowest value is silence */
    UACX_LINEAR_VOLUME,      /* the value is proportional to amplitude, MIN is silence */
    UACX_CONSTANT_CUR,       /* GET_CUR returns a constant: serve the last write */
    UACX_LEAVE_ALONE,        /* never read or write it, nor give it to AHI */
    UACX_WRITE_AT_BIND,      /* write ucx_Value, raw, at bind and after a resume */
    UACX_RESOLUTION,         /* replace RES only, keeping the device's MIN and MAX */
    UACX_MINIMUM,            /* replace MIN only, keeping the device's MAX and RES */
    UACX_ROLE                /* the unit's real purpose, ucx_Role: the port map binds that level to it, and no
                                other */
};

/* What a unit really is, where the descriptors suggest otherwise (behaviour §10, §15 "control meanings"): the
   level of the port map its volume is */
enum UacRole : UBYTE
{
    UACRO_MASTER,            /* the playback volume every output follows: AHI's output volume */
    UACRO_CAPTURE,           /* the recording level: AHI's input gain */
    UACRO_MONITOR            /* an input heard on the outputs, a side tone included: AHI's monitor volume */
};

#define UAC_FIX_EVERY_ENTITY   0       /* a fix's entity: every entity with the kind (IDs start at 1) */
#define UAC_FIX_EVERY_CHANNEL  0xffff  /* a fix's channel: every channel; no control has that number */

/* One control fix of a device's quirk set: which controls, and what it does */
struct UacControlFix
{
    union
    {
        LONG ucx_Min;               /* UACX_RANGE, UACX_MINIMUM: MIN, raw */
        LONG ucx_Value;             /* UACX_WRITE_AT_BIND: the value written, raw */
        enum UacRole ucx_Role;      /* UACX_ROLE: what the unit is */
    };
    LONG ucx_Max;                   /* raw; UACX_RANGE: MAX */
    LONG ucx_Res;                   /* UACX_RANGE, UACX_RESOLUTION: RES, 0 counts as 1; UACX_DB_SCALE: the span
                                       in 1/256 dB */
    UacChannel ucx_Channel;         /* UAC_FIX_EVERY_CHANNEL: every channel */
    UacEntityId ucx_Entity;         /* the entity's ue_ID; UAC_FIX_EVERY_ENTITY: every one */
    enum UacControlKind ucx_Kind;   /* UACC_NONE: every kind of the entity */
    enum UacControlFixKind ucx_Fix; /* what the fix does */
    UBYTE ucx_Pad[3];               /* padding: rounds the size up to a multiple of four bytes */
};

struct UacStatusRemap
{
    UacEntityId usr_From; /* the bOriginator a status message gives */
    UacEntityId usr_To;   /* the entity ID it means */
};

/* The quirk set a binding runs with: the table's entry, with the user's
   forced bits on top (design §13, §14.3) */
struct UacQuirks
{
    ULONG uq_Bits;                          /* UACQ_* */
    ULONG uq_ForcedOn;                      /* the settings' share of uq_Bits */
    ULONG uq_ForcedOff;                     /* the settings' bits cleared from the table's, none of uq_ForcedOn */
    ULONG uq_SkipInterfaces;                /* bit n: interface n left out */
    /* the table's, uq_RateLimitCount of them; NULL: none */
    const struct UacRateLimit *uq_RateLimits;
    /* the table's, uq_ControlFixCount of them; NULL: none */
    const struct UacControlFix *uq_ControlFixes;
    /* the table's, uq_StatusRemapCount of them; NULL: none */
    const struct UacStatusRemap *uq_StatusRemaps;
    /* the table's, uq_RateRuleCount of them; NULL: none */
    const struct UacRateRule *uq_RateRules;
    UBYTE uq_RateLimitCount;                /* rows in uq_RateLimits */
    UBYTE uq_ControlFixCount;               /* rows in uq_ControlFixes */
    UBYTE uq_StatusRemapCount;              /* rows in uq_StatusRemaps */
    UBYTE uq_RequestPause;                  /* ms after every class request */
    UBYTE uq_InterfacePause;                /* ms after every SET_INTERFACE */
    UacEndpointAddress uq_PartnerEndpoint;  /* fixed implicit partner, 0: none */
    UacInterfaceNumber uq_PartnerInterface; /* the fixed partner's interface, at alternate 1 */
    UBYTE uq_RateRuleCount;                 /* rows in uq_RateRules */
};

/* A channel cluster: as many positions as channels, up to UAC_MAX_CHANNELS */
struct UacCluster
{
    ULONG ucl_Config;                                /* the channel bits as given: the parse's fallback */
    UBYTE ucl_Channels;                              /* as given, even past the positions */
    UacStringIndex ucl_NameString;                   /* iChannelNames */
    enum UacPosition ucl_Position[UAC_MAX_CHANNELS]; /* each channel's position */
};

/* A clock entity, terminal or unit */
struct UacEntity
{
    const UacEntityId *ue_Sources;        /* source IDs: audio, or clock for clock entities */
    UWORD ue_TerminalType;                /* terminals */
    UWORD ue_FirstControl;                /* its rows in uf_Controls */
    UWORD ue_ControlCount;                /* rows from ue_FirstControl on, 0: none */
    UacClusterRef ue_Cluster;             /* index + 1 in uf_Clusters, 0: its source's */
    UacEntityId ue_ID;                    /* bTerminalID, bUnitID or bClockID: 1 to 255 */
    enum UacEntityKind ue_Kind;           /* what the entity is */
    UBYTE ue_SourceCount;                 /* entries in ue_Sources */
    UacEntityId ue_AssocTerminal;         /* terminals, clock sources: bAssocTerminal, 0: none */
    UacEntityId ue_ClockID;               /* terminals; a rate converter's input clock */
    UacEntityId ue_ClockOutID;            /* a rate converter's output clock */
    UBYTE ue_Attributes;                  /* clock sources: bmAttributes as given, for the dump */
    UacStringIndex ue_String;             /* its name's string index (iTerminal, iMixer...), 0: none */
};

/* Who writes a control (design §12.1) */
enum UacOwner : UBYTE
{
    UACN_NOBODY,             /* read-only: the Status page shows it */
    UACN_AHI,                /* bound to one of AHI's levels or choices */
    UACN_CLASS,              /* the clock selector, branch mutes the Output choice switches */
    UACN_USER,               /* the Controls page */
    UACN_OWNERS              /* how many */
};

/* One control of one channel of one entity */
struct UacControl
{
    UacChannel uct_Channel;               /* 0: master; mixers: the crosspoint's bit number */
    UacEntityId uct_Entity;               /* its entity's ue_ID */
    enum UacControlKind uct_Kind;         /* the control's kind */
    UBYTE uct_Access;                     /* UACA_* */
    UBYTE uct_Pad;                        /* padding: rounds the size up to a multiple of two bytes */
};

/* An endpoint's transfer type (USB 2.0 §9.6.6, bmAttributes bits 1..0) */
enum UacTransferType : UBYTE
{
    UACTT_CONTROL,
    UACTT_ISOCHRONOUS,
    UACTT_BULK,
    UACTT_INTERRUPT
};

/* ...its synchronization type (bits 3..2) */
enum UacSyncType : UBYTE
{
    UACSY_NONE,
    UACSY_ASYNC,
    UACSY_ADAPTIVE,
    UACSY_SYNC,
    UACSY_TYPES                  /* how many */
};

/* ...and its usage type (bits 5..4) */
enum UacUsageType : UBYTE
{
    UACUS_DATA,
    UACUS_FEEDBACK,
    UACUS_IMPLICIT,              /* implicit feedback data */
    UACUS_RESERVED,
    UACUS_TYPES                  /* how many */
};

/* A stream's direction */
enum UacDirection : UBYTE
{
    UACDIR_OUT,                  /* playback: to the device */
    UACDIR_IN                    /* capture: from it */
};

/* An isochronous endpoint */
struct UacEndpoint
{
    ULONG uep_Payload;                    /* bytes per service interval */
    UWORD uep_MaxPacket;                  /* wMaxPacketSize as given */
    UWORD uep_BusInterval;                /* µs: 1000 at full speed, 125 above */
    UacEndpointAddress uep_Address;       /* 0: none */
    enum UacTransferType uep_Transfer;    /* the transfer type */
    enum UacSyncType uep_Sync;            /* the synchronization type */
    enum UacUsageType uep_Usage;          /* the usage type */
    UBYTE uep_Interval;                   /* bInterval as given */
    UBYTE uep_IntervalShift;              /* service interval = bus interval << this */
    UBYTE uep_Refresh;                    /* bRefresh of a 9-byte descriptor: a synch endpoint gives a value every
                                             2^this frames; 0: not given */
    UBYTE uep_Pad;                        /* padding: rounds the size up to a multiple of four bytes */
};

/* An alternate's sample format */
struct UacFormat
{
    ULONG ufo_Formats;                    /* for the dump, as given: 2.0's bmFormats, 1.0's wFormatTag */
    UacClusterRef ufo_Cluster;            /* index + 1 in uf_Clusters */
    UBYTE ufo_Subslot;                    /* bytes per sample */
    UBYTE ufo_Bits;                       /* bit resolution */
    UBYTE ufo_Channels;                   /* bNrChannels of the AS general descriptor */
    UBYTE ufo_Pad;                        /* padding: rounds the size up to a multiple of two bytes */
};

/* Alternate setting flags */
#define UACAF_MAX_PACKETS_ONLY  0x01
#define UACAF_CS_ENDPOINT       0x02      /* a class-specific endpoint descriptor was found */
#define UACAF_RATE_RANGE        0x04      /* its two rates are the ends of a continuous range */
#define UACAF_RATE_CONTROL      0x08      /* its data endpoint has a sampling frequency control */

/* An alternate setting with endpoints */
struct UacAlt
{
    struct UacFormat ua_Format;           /* from its AS general and format type descriptors */
    struct UacEndpoint ua_Data;           /* its first endpoint; uep_Address 0: none */
    struct UacEndpoint ua_Feedback;       /* uep_Address 0: none */
    const ULONG *ua_Rates;                /* its own rates, in uf_Rates: Hz, what it lists after the quirk set's
                                             rate rules; with UACAF_RATE_RANGE the two ends of its range */
    ULONG ua_RateMin;                     /* the quirk set's limits; 0 and 0: none */
    ULONG ua_RateMax;                     /* Hz */
    UWORD ua_RateCount;                   /* entries in ua_Rates; 0: its rates are its clock's */
    UWORD ua_LockDelay;                   /* in ua_LockUnit */
    UacAltSetting ua_Number;              /* bAlternateSetting */
    UacEntityId ua_Terminal;              /* bTerminalLink */
    enum UacLockUnit ua_LockUnit;         /* the lock delay's unit */
    UBYTE ua_Flags;                       /* UACAF_* */
    UBYTE ua_Pitch;                       /* UACA_* of the pitch control */
    enum UacUnusable ua_Unusable;         /* why it can't be used; UACU_USABLE: it can */
};

/* An AudioStreaming interface */
struct UacStreamIf
{
    UWORD usi_FirstAlt;                   /* its alternates in uf_Alts */
    UWORD usi_AltCount;                   /* alternates with endpoints, from usi_FirstAlt on */
    UacInterfaceNumber usi_Interface;     /* bInterfaceNumber */
    enum UacDirection usi_Direction;      /* its data endpoint's direction */
    UacEntityId usi_Terminal;             /* the first alternate's bTerminalLink */
    UacAltSetting usi_ZeroAlt;            /* UAC_NO_ALTERNATE: none */
    UBYTE usi_ActiveAlt;                  /* UACA_* of the interface's controls */
    UBYTE usi_ValidAlts;                  /* UACA_* of its valid alternate settings control */
};

/* A descriptor the parser dropped, and why */
struct UacDrop
{
    ULONG ud_Offset;                      /* in the image */
    UacEntityId ud_Entity;                /* 0: not known */
    enum UacDropReason ud_Reason;         /* why it was dropped */
};

/* The function model */
struct UacFunction
{
    struct UacQuirks uf_Quirks;                  /* the quirk set it was parsed with, copied */
    const struct UacDescSet *uf_Set;             /* the descriptor set it was parsed from */
    struct UacEntity *uf_Entities;               /* uf_EntityCount, in descriptor order */
    struct UacCluster *uf_Clusters;              /* uf_ClusterCount; ue_Cluster and ufo_Cluster hold index + 1 */
    struct UacControl *uf_Controls;              /* uf_ControlCount rows, each entity's together */
    struct UacStreamIf *uf_Streams;              /* uf_StreamCount, in the order the configuration names them */
    struct UacAlt *uf_Alts;                      /* uf_AltCount, each stream's together */
    struct UacDrop *uf_Drops;                    /* uf_DropCount, in parse order */
    ULONG *uf_Rates;                             /* uf_RateCount, in Hz: the alternates' own rates, each one's
                                                    together */
    ULONG uf_Size;                               /* the whole allocation */
    UWORD uf_EntityCount;                        /* at most 255: one per ID */
    UWORD uf_ClusterCount;                       /* the entities' own, then one per AS general descriptor */
    UWORD uf_ControlCount;                       /* at most UAC_MAX_CONTROLS */
    UWORD uf_StreamCount;                        /* AudioStreaming interfaces of the function */
    UWORD uf_AltCount;                           /* alternates with endpoints, of every stream */
    UWORD uf_DropCount;                          /* an entity can have several */
    UWORD uf_RateCount;                          /* rates the alternates list themselves */
    UWORD uf_Version;                            /* bcdADC */
    UWORD uf_Vendor;                             /* idVendor */
    UWORD uf_Product;                            /* idProduct */
    UWORD uf_Device;                             /* bcdDevice */
    UBYTE uf_Protocol;                           /* the AudioControl interface's */
    enum UacSpeed uf_Speed;                      /* the device's bus speed */
    UacInterfaceNumber uf_ControlInterface;      /* the bound AudioControl interface: entity requests' wIndex */
    UBYTE uf_Category;                           /* bCategory of the AudioControl header */
    UacEndpointAddress uf_StatusEndpoint;        /* 0: none */
    UBYTE uf_StatusInterval;                     /* the status endpoint's bInterval, as given */
    enum UacRateTarget uf_RateTarget;            /* where the rate is set */
    enum UacOpenOrder uf_OpenOrder;              /* what an open sets first */
    enum UacFault uf_Fault;                      /* UACF_NONE: none */
    UBYTE uf_Pad;                                /* padding: keeps uf_EntityIndex long-aligned */
    UacEntityRef uf_EntityIndex[UAC_ENTITY_IDS]; /* ID to index + 1, 0: none */
    UBYTE uf_Interfaces[UAC_INTERFACE_SET_BYTES]; /* bit n: interface n is the function's, the bound one included */
};

/**
 * uacFindEntity() - Find an entity by its ID.
 * @function: the model.
 * @id: the entity ID.
 *
 * Return: the entity, or NULL if the model has none with that ID.
 */
static inline const struct UacEntity *uacFindEntity(const struct UacFunction *function, UacEntityId id)
{
    UacEntityRef ref = function->uf_EntityIndex[id];

    return ref ? &function->uf_Entities[UAC_INDEX(ref)] : NULL;
}

/**
 * uacFindCluster() - Find a cluster by its reference.
 * @function: the model.
 * @reference: index + 1, as entities and formats hold it.
 *
 * Return: the cluster, or NULL for reference 0.
 */
static inline const struct UacCluster *uacFindCluster(const struct UacFunction *function, UacClusterRef reference)
{
    return reference ? &function->uf_Clusters[UAC_INDEX(reference)] : NULL;
}

/**
 * uacFindStream() - Find an AudioStreaming interface by its reference.
 * @function: the model.
 * @reference: index + 1, as a port map pair holds it.
 *
 * Return: the stream, or NULL for reference 0.
 */
static inline const struct UacStreamIf *uacFindStream(const struct UacFunction *function, UacStreamRef reference)
{
    return reference ? &function->uf_Streams[UAC_INDEX(reference)] : NULL;
}

/**
 * uacIsMaster() - Tell whether a control row is its unit's master, which acts
 * on every channel.
 * @control: the row.
 *
 * Return: TRUE for channel 0's row; FALSE for a channel's, and for a mixer's
 * crosspoints, which uct_Channel numbers from 0 but which have no master.
 */
static inline BOOL uacIsMaster(const struct UacControl *control)
{
    return (control->uct_Kind != UACC_MIXER) && (control->uct_Channel == UAC_MASTER_CHANNEL);
}

const struct UacControl *uacFindControl(const struct UacFunction *function, UacEntityId entity,
                                        enum UacControlKind kind, UacChannel channel);
LONG uacFindChannel(const struct UacCluster *cluster, enum UacPosition position);
UacStringIndex uacChannelString(const struct UacCluster *cluster, ULONG channel);
void uacWantStrings(const struct UacFunction *function, UBYTE *wanted);

#endif /* UAC_MODEL_H */
