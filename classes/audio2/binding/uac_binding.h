#ifndef UAC_BINDING_H
#define UAC_BINDING_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the binding
 *----------------------------------------------------------------------------
 * One bound AudioControl interface (design §10): what it read from the
 * device, the model, clock table and port map built from that, the modes it
 * published, and its state machine (design §17.2, pattern 6): binding,
 * ready, dying, gone. Bind and release are step tables (pattern 8); the
 * commands the binding task serves dispatch through a const table
 * (pattern 2). Everything reaches the outside world through the ports, so
 * the host suite binds, dumps and releases on simulated ones.
 */

#include "common/cls_steps.h"
#include "codec/uac_codec.h"
#include "control/uac_control.h"
#include "control/uac_status.h"
#include "diag/uac_snapshot.h"
#include "portmap/uac_portmap.h"
#include "ports/uac_port.h"
#include "front/uac_parse.h"
#include "settings/uac_settings.h"
#include "stream/uac_stream.h"

/* The binding machine's states (design §17.2, pattern 6) */
enum UacBindingState : UBYTE
{
    UACB_BINDING,       /* the bind steps run */
    UACB_READY,         /* bound: it serves every command */
    UACB_DYING,         /* released: the device let go, it serves only what a closing program needs */
    UACB_GONE,          /* unbound: the bind failed, or the task ended */
    UACB_STATES         /* how many */
};

enum UacBindingEvent : UBYTE
{
    UACBE_READY,        /* bind done */
    UACBE_FAIL,         /* bind failed before ready */
    UACBE_RELEASE,      /* usbReleaseInterfaceBinding */
    UACBE_EXIT          /* the task replied to everything and exits */
};

/* A version of the class specification (design §3.1): nothing else reads the
   version */
struct UacVersion
{
    UacParser uv_Parse;         /* turns the descriptor set into the model */
    const struct UacCodec *uv_Codec;   /* turns a control's address into its requests */
    UacStatusDecoder uv_Status; /* turns a status message into an event */
    UBYTE uv_Protocol;          /* the AudioControl interface's bInterfaceProtocol */
    UBYTE uv_Retries;           /* of a failed control request */
    UBYTE uv_StatusBytes;       /* a status message's size: a transfer brings as many as fit, and what is left
                                   over is dropped; 0: a transfer is one message, whatever its length */
    UBYTE uv_Pad;               /* padding: rounds the size up to a multiple of four bytes */
};

/* What the glue gives a bind */
struct UacBindRequest
{
    struct UacPorts ubr_Ports;  /* the six ports, each with its context */
    struct UacDeviceSettings ubr_Settings;   /* the device's, class defaults filled in (design §14.3) */
    const struct UacValue *ubr_Values;  /* the user's stored control values (design §14.5) */
    UWORD ubr_ValueCount;       /* entries in ubr_Values */
    UBYTE ubr_Pad1[2];          /* padding: keeps ubr_Task long-aligned */
    APTR ubr_Task;              /* the binding task, which AHI's controls signal */
    ULONG ubr_ControlSignal;    /* the signal it applies them on (design §12.3) */
    UBYTE ubr_Protocol;         /* the AudioControl interface's bInterfaceProtocol */
    UacUnitNumber ubr_Unit;     /* the unit chosen by identity (design §10.1) */
    UBYTE ubr_Pad2[2];          /* padding: rounds the size up to a multiple of four bytes */
};

/* What became of the user's stored control values at bind (design §14.5) */
struct UacValueCounters
{
    UWORD uvc_Applied;          /* the device took the write */
    UWORD uvc_Skipped;          /* the control is gone or not the user's */
    UWORD uvc_Failed;           /* the device refused the write */
    UBYTE uvc_Pad[2];           /* padding: rounds the size up to a multiple of four bytes */
};

/* The device clock as measured between two snapshots (design §14.6): an
   implicit partner's counters at the last one */
struct UacMeasure
{
    ULONG ume_Frames;           /* the frames the partner's intervals gave the pacer */
    ULONG ume_Counts;           /* the intervals the HCD reported */
};

struct UacBinding
{
    struct UacBindRequest ub_Request;       /* the glue's, copied; the task replaces its settings on a change */
    struct ClsEp0 ub_Ep0;                   /* the EP0 policy and counters; silent once the release begins */
    struct UacWire ub_Wire;                 /* the codecs' context; it records into the set until ready */
    struct UacDescSet ub_Set;               /* header and image from the source; strings and replies in the store */
    struct UacQuirks ub_Quirks;             /* the quirk set for the parse: the table's, with the user's fixes */
    const struct UacVersion *ub_Version;    /* the version table's entry; NULL before the version step */
    struct UacFunction *ub_Function;        /* the model, parsed from the set; NULL: none */
    struct UacClockTable *ub_Clocks;        /* built at bind (design §6.1); NULL: not built */
    struct UacPortMap *ub_Map;              /* built at bind (design §7); NULL: not built */
    struct UacControlCache ub_Controls;     /* rows NULL until the controls step */
    UBYTE *ub_UserSet;                      /* a bit per control row: the user set its value (a stored value, or
                                               the Controls page), so the open leaves it (uacResetTrims()); in
                                               the rows' allocation, NULL with them */
    struct UacValueCounters ub_Values;      /* the stored values the bind applied */
    struct UacStreamServices ub_Services;   /* what the stream service runs on */
    struct UacOpenPair *ub_Pairs[UAC_MAX_PAIRS];    /* by the port map's pair index; NULL: closed */
    struct UacStatusCounters ub_Status;     /* the status messages counted, for the dump */
    struct UacMeasure ub_Measure[UAC_MAX_PAIRS];    /* by pair: the last snapshot's partner counters */
    ULONG ub_BindDone;                      /* bind steps done */
    ULONG ub_PublishDone;                   /* publish steps done */
    ULONG ub_ModesAdded;                    /* how many modes are in AHI's database: the map's first ones */
    BOOL ub_Listening;                      /* the status listener runs */
    BOOL ub_Watching;                       /* the Status page watches: the poll (design §14.6) */
    enum UacBindingState ub_State;          /* the binding machine's state */
    UBYTE ub_Pad[3];                        /* padding: keeps ub_Store long-aligned */
    struct UacSetStore ub_Store;            /* the set's strings and replies; last, as it is 22 KB */
};

/* The commands of the binding task (design §10.3): the AHI front end's,
   the device window's and the tools', each answered by the task */
enum UacCommandCode : ULONG
{
    UACCMD_DUMP,        /* the dump's text (the Device page, the rig's UCM_UacDump) */
    UACCMD_OPEN,        /* open a mode's pair for AHI */
    UACCMD_START,       /* start an open pair playing or recording */
    UACCMD_STOP,        /* stop it */
    UACCMD_CLOSE,       /* close it */
    UACCMD_CTRL_LIST,   /* the device window's control rows */
    UACCMD_CTRL_SET,    /* set a row the user owns */
    UACCMD_CTRL_WAIT,   /* wait until a row changes */
    UACCMD_STATUS,      /* the Status page's snapshot */
    UACCMD_WATCH,       /* the Status page's poll, on or off */
    UACCMD_CTRL_NAME,   /* a name for the device window: a row's unit or place, a selector's pin */
    UACCMD_CTRL_BANDS,  /* a graphic equalizer's bands */
    UACCMD_CODES        /* how many; the glue's own codes come after */
};

/* A command's result when the task keeps it, to reply later: CTRL_WAIT
   while nothing has changed (uacBindingWaited()) */
#define UACCMD_KEPT 1

/* UACCMD_OPEN: a mode of the port map, opened for AHI's mixing */
struct UacOpenArguments
{
    const struct UacMixOps *uoa_Mix;        /* AHI's hooks, and their context */
    APTR uoa_Audio;                         /* the hooks' context: AHI's struct AHIAudioCtrlDrv */
    ULONG uoa_AudioID;                      /* the mode */
    ULONG uoa_Rate;                         /* asked; the reply: the rate the pair runs at */
    ULONG uoa_PassFrames;                   /* the longest pass */
    ULONG uoa_TopRate;                      /* a cap of the sender's, 0 for none; the binding's highest rate
                                               setting caps too */
    struct UacOpenPair *uoa_Pair;           /* the reply */
    enum UacModeKind uoa_Kind;              /* the reply: the mode's kind */
    UBYTE uoa_Pad;                          /* padding: keeps uoa_Records word-aligned */
    BOOL uoa_Records;                       /* the reply: the pair records (design §7.1) */
};

/* UACCMD_START, UACCMD_STOP, UACCMD_CLOSE */
struct UacPairArguments
{
    struct UacOpenPair *upa_Pair;           /* the open pair OPEN replied */
    ULONG upa_PlayerFreq;                   /* START: AHI's player rate, 16.16 Hz */
    ULONG upa_Directions;                   /* START, STOP: AHISF_PLAY, AHISF_RECORD; 0 means AHISF_PLAY */
};

#define UAC_INFO_SOURCES 8         /* a selector's sources a row names */

/* One control row as the device window sees it (UACCMD_CTRL_LIST) */
struct UacControlInfo
{
    LONG uci_Value;                            /* raw */
    LONG uci_Min;                              /* raw; a selector's: 1, its first pin */
    LONG uci_Max;                              /* raw; a selector's: its pin count */
    LONG uci_Res;                              /* raw: the range's step */
    LONG uci_Reading;                          /* the value as the window reads it beside its slider: a
                                                  level's in 1/256 dB by the row's own scale (uacControlToDb(),
                                                  UAC_DB_SILENT: silence), a delay's in µs; 0 for the others */
    ULONG uci_Sequence;                        /* the cache's at the row's last change */
    UacChannel uci_Channel;                    /* 0: master; a mixer's: the crosspoint's bit number */
    UacEntityId uci_Entity;                    /* the entity's ID: a unit, terminal or clock */
    enum UacControlKind uci_Kind;              /* the control's kind */
    UWORD uci_Flags;                           /* UACRF_* */
    UBYTE uci_Access;                          /* UACA_* */
    enum UacOwner uci_Owner;                   /* who writes it */
    UacEntityId uci_Sources[UAC_INFO_SOURCES]; /* a selector's: the source on each pin, from pin 1 */
    BOOL uci_UserSet;                          /* the user set its value: a stored value, or on the Controls page
                                                  (ub_UserSet); the window stores these at Save and Use */
    UBYTE uci_Pad[2];                          /* padding: rounds the size up to a multiple of four bytes */
};

/* UACCMD_CTRL_LIST: rows from a first one; a row not read yet is read */
struct UacListArguments
{
    struct UacControlInfo *ula_Rows;   /* the sender's, ula_Room of them; filled */
    ULONG ula_First;            /* the first row's index in the cache */
    ULONG ula_Room;             /* rows that fit */
    ULONG ula_Count;            /* replied: the rows the cache has */
    ULONG ula_Sequence;         /* replied: the cache's sequence */
};

/* UACCMD_CTRL_SET: a user-owned row's raw value, or one band of its graphic equalizer */
struct UacSetArguments
{
    ULONG usa_Row;              /* the row's index in the cache */
    LONG usa_Value;             /* replied: the value the cache holds */
    LONG usa_Reading;           /* replied: that value as the window reads it, as uci_Reading */
    ULONG usa_Band;             /* 0: the row's own value; UAC_EQ_FIRST_BAND on: that band of a graphic
                                   equalizer's row, its value and reading replied (design §14.7) */
};

/* One band of a graphic equalizer, as UACCMD_CTRL_BANDS gives it */
struct UacBandInfo
{
    LONG ubi_Value;             /* raw, in 1/4 dB */
    LONG ubi_Reading;           /* in 1/256 dB, as a level's uci_Reading */
};

/* UACCMD_CTRL_BANDS: a graphic equalizer's bands (design §14.7) */
struct UacBandsArguments
{
    struct UacBandInfo *uba_Bands;  /* the sender's, UAC_EQ_BANDS of them, band UAC_EQ_FIRST_BAND + n at n;
                                       filled for the bands present */
    ULONG uba_Row;                  /* the row: a graphic equalizer's */
    ULONG uba_Present;              /* replied: the bands present, bit n for band UAC_EQ_FIRST_BAND + n */
};

/* UACCMD_CTRL_WAIT: replied once the cache's sequence is past the one seen */
struct UacWaitArguments
{
    ULONG uwa_Seen;             /* the cache's sequence the sender last showed */
    ULONG uwa_Sequence;         /* replied */
    APTR uwa_Kept;              /* the glue's UACCMD_WAKE: the kept CTRL_WAIT's message, to reply now */
};

/* UACCMD_STATUS: a snapshot for the Status page, no USB request */
struct UacStatusArguments
{
    struct UacStatusSnapshot *ust_Snapshot;     /* filled */
};

/* UACCMD_WATCH: the poll of the jack and signal rows, on or off */
struct UacWatchArguments
{
    BOOL uwt_On;                /* TRUE: poll once a second; FALSE: stop */
};

/* What UACCMD_CTRL_NAME names (design §14.7) */
enum UacNameKind : UBYTE
{
    UACNK_UNIT,                 /* the row's unit, terminal or clock entity */
    UACNK_PLACE,                /* the row's place in its unit; empty for a control of the entity as a whole */
    UACNK_PIN,                  /* one of a selector row's pins: what it chooses */
    UACNK_LABEL                 /* the row's label in the device window: its place and kind, "Front left volume" */
};

/* UACCMD_CTRL_NAME: a name the class makes, into the sender's buffer */
struct UacNameArguments
{
    char *una_Buffer;           /* the sender's; the name ends in NUL */
    ULONG una_Size;             /* its bytes, NUL included: the name is cut there */
    ULONG una_Row;              /* the row the name is for */
    UacPin una_Pin;             /* UACNK_PIN: the pin, from 1 */
    enum UacNameKind una_Kind;  /* what is named */
    UBYTE una_Pad[2];           /* padding: rounds the size up to a multiple of four bytes */
};

/* UACCMD_DUMP: the dump's text into the sender's buffer; the result is the
   size the whole text needs, so a sender whose buffer was short asks again */
struct UacDumpArguments
{
    char *uda_Buffer;           /* the sender's, for the text; ends in NUL when it has room */
    ULONG uda_Size;             /* its bytes: the text is cut there */
    ULONG uda_Flags;            /* UACDUMPF_* */
};

/* A command's body: what the sender asks and what it gets back. The glue
   carries it in a Message to the task's command port. */
struct UacCommand
{
    enum UacCommandCode ucd_Code;               /* the command */
    LONG ucd_Result;            /* a UACERR_*, or what the command answers */
    union
    {
        struct UacDumpArguments ucd_Dump;       /* UACCMD_DUMP */
        struct UacOpenArguments ucd_Open;       /* UACCMD_OPEN */
        struct UacPairArguments ucd_Pair;       /* UACCMD_START, UACCMD_STOP, UACCMD_CLOSE */
        struct UacListArguments ucd_List;       /* UACCMD_CTRL_LIST */
        struct UacSetArguments ucd_Set;         /* UACCMD_CTRL_SET */
        struct UacWaitArguments ucd_Wait;       /* UACCMD_CTRL_WAIT, and the glue's UACCMD_WAKE */
        struct UacStatusArguments ucd_Status;   /* UACCMD_STATUS */
        struct UacWatchArguments ucd_Watch;     /* UACCMD_WATCH */
        struct UacNameArguments ucd_Name;       /* UACCMD_CTRL_NAME */
        struct UacBandsArguments ucd_Bands;     /* UACCMD_CTRL_BANDS */
    } ucd_Arguments;
};

extern const struct ClsTransition UacBindingMachine[];
extern const ULONG UacBindingMachineSize;
extern const char *const UacBindingStateNames[];

void uacBindingInit(struct UacBinding *binding, const struct UacBindRequest *request);
const struct UacVersion *uacBindingVersion(UBYTE protocol);
BOOL uacBindingServes(UBYTE protocol);
LONG uacBind(struct UacBinding *binding);
void uacPublish(struct UacBinding *binding);
BOOL uacBindingEvent(struct UacBinding *binding, enum UacBindingEvent event);
BOOL uacBindingHolds(const struct UacBinding *binding);
BOOL uacBindingSuspendable(const struct UacBinding *binding);
void uacBindingResumed(struct UacBinding *binding);
void uacReleaseBegin(struct UacBinding *binding);
void uacReleaseEnd(struct UacBinding *binding);
void uacRelease(struct UacBinding *binding);
LONG uacBindingCommand(struct UacBinding *binding, struct UacCommand *command);
void uacBindingStatus(struct UacBinding *binding, const UBYTE *message, ULONG length);
LONG uacBindingMode(const struct UacBinding *binding, ULONG audioID);
ULONG uacBindingTopRate(const struct UacBinding *binding);
void uacBindingSettings(struct UacBinding *binding, const struct UacDeviceSettings *settings);
BOOL uacBindingWaited(const struct UacBinding *binding, struct UacCommand *command);
ULONG uacBindingPoll(struct UacBinding *binding);

#endif /* UAC_BINDING_H */
