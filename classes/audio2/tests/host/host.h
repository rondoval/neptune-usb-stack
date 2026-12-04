#ifndef HOST_H
#define HOST_H
/*
 * Host side of the test suite: the descriptor-set text reader, the
 * simulated device and the other host adapters of the ports, and the entry
 * points Python calls (test-strategy §4). Python passes bytes and text, and
 * gets bytes and text back, so it never mirrors the class's structures.
 */

#include "binding/uac_binding.h"
#include "common/cls_strbuf.h"

#define HOST_PPM 1000000LL      /* parts per million: a simulated clock's skew */

/* A descriptor set read from its text form (design §15.3), in one block */
struct HostSet
{
    struct UacDescSet hs_Set;
    ULONG hs_Fetched;          /* "f" lines: 3.0 and 4.0 only, counted */
};

struct HostSet *hostSetRead(const char *text, ULONG length, char *error, ULONG errorSize);
void hostSetFree(struct HostSet *set);
UBYTE hostSetProtocol(const struct UacDescSet *set);

#define HOST_RULES       64
#define HOST_RULE_BYTES  64
#define HOST_STORED      64
#define HOST_REPLIES     1024
#define HOST_BLOCKS      64
#define HOST_MODES       64

/* The request a rule answers */
enum HostRuleKind : UBYTE
{
    HRK_GET,
    HRK_SET,
    HRK_INTERFACE
};

/* One rule of a scenario (simdev.c) */
struct HostRule
{
    ULONG hru_Count;            /* answers left; HOST_EVERY: always */
    UWORD hru_Value;
    UWORD hru_Index;            /* wIndex, or the interface number */
    UWORD hru_Length;
    enum HostRuleKind hru_Kind; /* a class GET, a class SET or a SET_INTERFACE */
    UBYTE hru_Request;
    UBYTE hru_Error;            /* 0: answers hru_Data */
    BOOL hru_Ignore;            /* a SET that is not stored */
    UBYTE hru_Data[HOST_RULE_BYTES];
};

/* A value a SET stored, echoed by GETs */
struct HostStored
{
    UWORD hst_Value;
    UWORD hst_Index;
    UWORD hst_Length;
    UBYTE hst_Request;
    UBYTE hst_Data[HOST_RULE_BYTES];
};

/* The simulated device (test-strategy §7) */
struct HostDevice
{
    const struct UacDescSet *hd_Set;           /* its replies answer GETs */
    struct ClsStrBuf hd_Log;                   /* the request log */
    ULONG hd_Time;                             /* virtual ms */
    ULONG hd_RuleCount;
    ULONG hd_StoredCount;
    struct HostRule hd_Rules[HOST_RULES];
    struct HostStored hd_Stored[HOST_STORED];
    BOOL hd_Used[HOST_REPLIES];                /* a reply answered a GET */
    char hd_LogText[65536];
};

/* A soft interrupt on the host: pending until hostInterruptRun() */
struct HostInterrupt
{
    UacInterruptCode hi_Code;
    APTR hi_Data;
    ULONG hi_Runs;
    BOOL hi_Pending;
};

/* The timer clock's timer on the host: armed by the mix context, expired by
   the test (hostTimerFire()) */
struct HostTimer
{
    struct HostInterrupt *ht_Interrupt;
    ULONG ht_Micros;                           /* what the last arm asked for */
    ULONG ht_Arms;                             /* requests sent */
    ULONG ht_Stops;                            /* requests aborted */
    BOOL ht_Sent;
    BOOL ht_Expired;
};

/* Everything a binding runs on, on the host */
struct HostWorld
{
    struct HostSet *hw_Set;
    struct HostDevice hw_Device;
    struct ClsStrBuf hw_Log;                   /* the system port's log */
    struct ClsStrBuf hw_AhiLog;                /* modes added and removed */
    ULONG hw_Allocations;                      /* counted from 1 */
    ULONG hw_FailAllocation;                   /* that allocation fails; 0: none */
    ULONG hw_BlockCount;                       /* blocks allocated and not freed */
    ULONG hw_ModeCount;                        /* modes in AHI's database */
    ULONG hw_ModeLimit;                        /* AHI refuses modes past it */
    LONG hw_Gathered;                          /* sets the source gave and has not got back */
    LONG hw_AhiOpen;
    LONG hw_Listening;                         /* status listeners started and not stopped */
    LONG hw_IsoHandlers;                       /* RT-ISO handlers allocated and not freed */
    BOOL hw_FailIso;                           /* RT-ISO handlers can't be allocated */
    UBYTE hw_RefuseStart;                      /* the endpoint whose next RT-ISO start fails; 0: none */
    BOOL hw_FailAhi;                           /* AHI's open fails */
    BOOL hw_FailStatus;                        /* the status listener's start fails */
    UBYTE hw_StatusEndpoint;                   /* the endpoint it was started on */
    APTR hw_Blocks[HOST_BLOCKS];
    ULONG hw_Modes[HOST_MODES];
    char hw_LogText[8192];
    char hw_AhiText[8192];
};

extern const struct ClsEp0Ops HostDeviceOps;

int hostDeviceInit(struct HostDevice *device, const struct UacDescSet *set, const char *scenario, char *error,
                   ULONG errorSize);
void hostDeviceUnused(const struct HostDevice *device, struct ClsStrBuf *strbuf);

struct HostWorld *hostWorldOpen(const char *text, ULONG length, const char *scenario, char *error, ULONG errorSize);
void hostWorldRequest(struct HostWorld *world, ULONG forcedOn, ULONG forcedOff, UBYTE unit,
                      struct UacBindRequest *request);
void hostWorldClose(struct HostWorld *world);
BOOL hostInterruptRun(struct HostInterrupt *interrupt);
BOOL hostTimerFire(struct HostTimer *timer);
int hostBusRun(struct UacBinding *binding, const char *config, char *out, int size);

#endif /* HOST_H */
