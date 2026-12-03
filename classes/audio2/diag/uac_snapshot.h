#ifndef UAC_SNAPSHOT_H
#define UAC_SNAPSHOT_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the Status page's snapshot
 *----------------------------------------------------------------------------
 * What the device and the class are doing now (design §14.6), as
 * UACCMD_STATUS copies it, and its text for the page. Pure: the host suite
 * reads the same text.
 */

#include "common/cls_ep0.h"
#include "common/cls_strbuf.h"
#include "portmap/uac_portmap.h"
#include "stream/uac_stream.h"

#define UAC_STATUS_ROWS     16      /* jack and signal rows a snapshot holds */
#define UAC_STATUS_DOMAINS  8       /* clock domains it holds */

/* A row's flags */
#define UACSR_KNOWN         0x01    /* the cache holds the device's value */
#define UACSR_TERMINAL      0x02    /* its entity is a terminal, else a unit */
#define UACSR_ASSUMED       0x04    /* a speaker whose connector read failed: connected (behaviour §12) */

/* A jack or signal row, as the cache holds it */
struct UacStatusRow
{
    LONG usr_Value;               /* raw: a connector's channels in use, a flag's 0 or 1, a copy protection level */
    UacChannel usr_Channel;       /* 0: master */
    UacEntityId usr_Entity;       /* a terminal's or unit's ID, by UACSR_TERMINAL */
    enum UacControlKind usr_Kind; /* the control's kind */
    UBYTE usr_Flags;              /* UACSR_* */
    UBYTE usr_Pad[3];             /* padding: rounds the size up to a multiple of four bytes */
};

/* A clock domain */
struct UacStatusDomain
{
    ULONG usd_Rate;                     /* the running rate, else the one read at bind; 0: not known */
    UacEntityId usd_Source;             /* the clock source */
    enum UacClockValidity usd_Valid;    /* its validity as last read */
    BOOL usd_Chosen;                    /* TRUE: by the clock-source setting, else automatic */
    UBYTE usd_Open;                     /* streams open on it */
    UBYTE usd_Pad[3];                   /* padding: rounds the size up to a multiple of four bytes */
};

/* An open pair's playback */
struct UacStatusPair
{
    ULONG usp_Rate;                   /* Hz, the pair's running rate */
    ULONG usp_Latency;                /* the ring's fill, in tenths of a millisecond */
    LONG usp_Ppm;                     /* the device clock against nominal, when usp_Measured */
    ULONG usp_Underruns;              /* intervals sent as silence for want of data */
    ULONG usp_Failed;                 /* intervals the HCD failed: data and partner */
    ULONG usp_Rejected;               /* explicit: feedback values rejected; implicit: times the partner's counts ran
                                         dry */
    ULONG usp_Overruns;               /* the record half's intervals dropped for want of room */
    UacPairIndex usp_Index;           /* the port map's pair */
    enum UacPairState usp_State;      /* the pair machine's state */
    UacInterfaceNumber usp_Interface; /* the playback's AudioStreaming interface */
    UacAltSetting usp_Alternate;      /* its alternate setting */
    UBYTE usp_Bits;                   /* the alternate's bit resolution */
    UBYTE usp_Channels;               /* the alternate's channels */
    enum UacPacing usp_Pacing;        /* how the OUT hook paces */
    BYTE usp_Shift;                   /* explicit: the feedback scaling found */
    BOOL usp_Measured;                /* usp_Ppm holds a measurement */
    BOOL usp_Records;                 /* the pair has a record half */
    BOOL usp_Recording;               /* AHI records */
    BOOL usp_Drifts;                  /* paced at the nominal rate with no feedback: the device's clock drifts */
};

/* What the Status page shows, copied out by UACCMD_STATUS */
struct UacStatusSnapshot
{
    struct UacStatusRow uss_Rows[UAC_STATUS_ROWS];            /* jack and signal rows, the first uss_RowCount */
    struct UacStatusDomain uss_Domains[UAC_STATUS_DOMAINS];   /* the clock domains, the first uss_DomainCount */
    struct UacStatusPair uss_Pairs[UAC_MAX_PAIRS];            /* the open pairs, the first uss_PairCount */
    struct ClsEp0Counters uss_Ep0;                            /* the binding's EP0 counters */
    BOOL uss_Watching;      /* the poll is on */
    UBYTE uss_RowCount;     /* uss_Rows filled */
    UBYTE uss_DomainCount;  /* uss_Domains filled */
    UBYTE uss_PairCount;    /* uss_Pairs filled: the open pairs */
    UBYTE uss_Pad[3];       /* padding: rounds the size up to a multiple of four bytes */
};

void uacDiagSnapshot(struct ClsStrBuf *strbuf, const struct UacStatusSnapshot *snapshot);

#endif /* UAC_SNAPSHOT_H */
