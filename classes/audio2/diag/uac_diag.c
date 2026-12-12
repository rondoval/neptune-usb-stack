/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: diagnostics text
 *----------------------------------------------------------------------------
 * Pure: a model or a descriptor set in, text out (design §15). Numbers are
 * formatted here, so the same text comes out on the host and on the 68k.
 *
 * Each writer's description shows lines it writes, the UMC204HD's where it
 * has them, and says what each field means. Raw values are the device's,
 * as its descriptors and requests give them; IDs are entity IDs.
 */

#include "diag/uac_diag.h"
#include "common/cls_count.h"
#include "model/uac_kinds.h"
#include "model/uac_wire.h"
#include "portmap/uac_portmap.h"
#include "quirks/uac_quirks.h"

/* The names the text gives each enum's values, by value */

const char *const UacSpeedNames[] = { "low", "full", "high", "super", "superplus" };
const char *const UacPairStateNames[] = { "closed", "open", "running", "timer" };
const char *const UacPacingNames[] = { "nominal", "explicit", "implicit" };
const char *const UacClockNames[] = { "off", "usb", "timer" };
const char *const UacValidityNames[] =
{
    [UACCV_INVALID] = "invalid", [UACCV_VALID] = "valid", [UACCV_NOT_READ] = "validity not read",
};

static const char *const EntityNames[] =
{
    "none", "input terminal", "output terminal", "mixer", "selector", "feature unit", "clock source",
    "clock selector", "clock multiplier", "rate converter", "effect unit", "processing unit", "extension unit"
};

static const char *const PositionNames[] =
{
    "?", "FL", "FR", "FC", "LFE", "BL", "BR", "FLC", "FRC", "BC", "SL", "SR", "TC", "TFL", "TFC", "TFR", "TBL",
    "TBC", "TBR", "TFLC", "TFRC", "LLFE", "RLFE", "TSL", "TSR", "BOC", "BLC", "BRC", "M"
};

static const char *const DropNames[] =
{
    "too short", "count past the end", "unknown reference", "duplicate ID", "too many channels", "ID 0",
    "too many controls"
};

const char *const UacUnusableNames[] =
{
    "usable", "not protocol 20", "no AS general", "no format", "not Type I", "not PCM", "subslot not 1 to 4",
    "no channels", "no endpoint", "not isochronous", "no payload", "no rate allowed", "no rate listed",
    "synch endpoint not paired", "mono label on stereo"
};

static const char *const FaultNames[] =
{
    "none", "no AudioControl interface", "no interface association", "no header", "no AudioStreaming interface"
};

static const char *const SyncNames[] = { "none", "async", "adaptive", "sync" };
static const char *const UsageNames[] = { "data", "feedback", "implicit", "reserved" };
static const char *const LockNames[] = { "none", "ms", "samples" };
static const char *const OwnerNames[] = { "nobody", "ahi", "class", "user" };
static const char *const ModeNames[] = { "mono", "mono hifi", "stereo", "stereo hifi", "7.1", "record" };
static const char *const LevelNames[] = { "output", "input", "monitor" };
static const char *const TargetNames[] = { "ignored", "control", "clock", "supervisor", "connector" };

_Static_assert(CLS_COUNT(UacSpeedNames) == UACS_SPEEDS, "a name for every speed");
_Static_assert(CLS_COUNT(UacPairStateNames) == UACR_STATES, "a name for every pair state");
_Static_assert(CLS_COUNT(UacPacingNames) == UACPC_KINDS, "a name for every pacing");
_Static_assert(CLS_COUNT(UacClockNames) == UACK_KINDS, "a name for every clock");
_Static_assert(CLS_COUNT(UacValidityNames) == UACCV_KINDS, "a name for every validity");
_Static_assert(CLS_COUNT(EntityNames) == UACE_KINDS, "a name for every entity kind");
_Static_assert(CLS_COUNT(PositionNames) == UACP_POSITIONS, "a name for every position");
_Static_assert(CLS_COUNT(DropNames) == UACD_REASONS, "a name for every drop reason");
_Static_assert(CLS_COUNT(UacUnusableNames) == UACU_REASONS, "a name for every unusable reason");
_Static_assert(CLS_COUNT(FaultNames) == UACF_FAULTS, "a name for every fault");
_Static_assert(CLS_COUNT(SyncNames) == UACSY_TYPES, "a name for every synchronization type");
_Static_assert(CLS_COUNT(UsageNames) == UACUS_TYPES, "a name for every usage type");
_Static_assert(CLS_COUNT(LockNames) == UACLD_UNITS, "a name for every lock delay unit");
_Static_assert(CLS_COUNT(OwnerNames) == UACN_OWNERS, "a name for every owner");
_Static_assert(CLS_COUNT(ModeNames) == UACM_KINDS, "a name for every mode kind");
_Static_assert(CLS_COUNT(LevelNames) == UACH_LEVELS, "a name for every level");
_Static_assert(CLS_COUNT(TargetNames) == UACST_TARGETS, "a name for every status target");

/* A cached row's flags the dump names */
static const struct
{
    UWORD udf_Flag;          /* a UACRF_* flag */
    const char *udf_Name;    /* what the dump writes when it is set, with its leading space */
} RowFlagNames[] =
{
    { UACRF_DEFAULT, " default" }, { UACRF_ALONE, " left alone" }, { UACRF_UNUSABLE, " unusable" },
    { UACRF_NO_DB, " no dB" }, { UACRF_CONSTANT, " constant" }, { UACRF_LOWEST_MUTE, " lowest mutes" },
    { UACRF_LINEAR, " linear" }, { UACRF_DB_SCALE, " dB scale fixed" }, { UACRF_FIXED_RANGE, " range fixed" },
    { UACRF_RANGE_FAILED, " range failed" }, { UACRF_FIXED_RES, " resolution fixed" },
    { UACRF_FIXED_MIN, " minimum fixed" }, { UACRF_AT_BIND, " written at bind" },
};

/**
 * uacDiagSetDescriptors() - Write a set's "d" lines.
 * @strbuf: the string buffer.
 * @set: the descriptor set.
 *
 * One line per descriptor, as far as the image's own lengths carry; bytes
 * after a bLength below 2 or one running past the end go on one last line.
 */
static void uacDiagSetDescriptors(struct ClsStrBuf *strbuf, const struct UacDescSet *set)
{
    ULONG offset = 0;

    while(offset < set->uds_ImageLength)
    {
        ULONG length = set->uds_Image[offset];
        ULONG room = set->uds_ImageLength - offset;

        if((length < 2) || (length > room))
        {
            length = room;
        }
        clsStrBufChar(strbuf, 'd');
        clsStrBufBytes(strbuf, set->uds_Image + offset, length);
        clsStrBufChar(strbuf, '\n');
        offset += length;
    }
}

/**
 * uacDiagReplyError() - Write a failed reply's error token: "!" and the error
 * in hex, an exec I/O error with a minus sign ("!-2").
 * @strbuf: the string buffer.
 * @error: the error, not 0.
 */
static void uacDiagReplyError(struct ClsStrBuf *strbuf, LONG error)
{
    clsStrBufText(strbuf, (error < 0) ? " !-" : " !");
    clsStrBufHex(strbuf, (ULONG) ((error < 0) ? -error : error), 0);
}

/**
 * uacDiagSetReplies() - Write a set's "r" lines.
 * @strbuf: the string buffer.
 * @set: the descriptor set.
 */
static void uacDiagSetReplies(struct ClsStrBuf *strbuf, const struct UacDescSet *set)
{
    for(ULONG i = 0; i < set->uds_ReplyCount; i++)
    {
        const struct UacReply *reply = &set->uds_Replies[i];

        clsStrBufText(strbuf, "r ");
        clsStrBufHex(strbuf, reply->urp_Request, 2);
        clsStrBufChar(strbuf, ' ');
        clsStrBufHex(strbuf, reply->urp_Value, 4);
        clsStrBufChar(strbuf, ' ');
        clsStrBufHex(strbuf, reply->urp_Index, 4);
        if(reply->urp_Error)
        {
            uacDiagReplyError(strbuf, reply->urp_Error);
        }
        else
        {
            clsStrBufBytes(strbuf, reply->urp_Data, reply->urp_Length);
        }
        clsStrBufChar(strbuf, '\n');
    }
}

/**
 * uacDiagSet() - Write a descriptor set as text, version 1 (design §15.3):
 * what the class read from a device, from which a test fixture is made.
 * @strbuf: the string buffer.
 * @set: the descriptor set.
 *
 *   uacset 1
 *   device 1397 0508 0112 speed high config 1 ac 0 names 1 3
 *   d 09 04 00 00 00 01 01 20 03
 *   s 3 UMC204HD 192k
 *   r 01 0100 0900 00 ee 02 00
 *   end
 *
 * device: the vendor and product IDs and bcdDevice, the bus speed, the
 * configuration, the AudioControl interface, and the manufacturer's and the
 * product's string indexes. d: one descriptor's bytes. s: a string, by its
 * index. r: the answer to a class request the bind sent: bRequest, wValue,
 * wIndex and the bytes, or "!" and the error.
 */
void uacDiagSet(struct ClsStrBuf *strbuf, const struct UacDescSet *set)
{
    clsStrBufText(strbuf, "uacset 1\ndevice ");
    clsStrBufHex(strbuf, set->uds_Vendor, 4);
    clsStrBufChar(strbuf, ' ');
    clsStrBufHex(strbuf, set->uds_Product, 4);
    clsStrBufChar(strbuf, ' ');
    clsStrBufHex(strbuf, set->uds_Device, 4);
    clsStrBufText(strbuf, " speed ");
    clsStrBufText(strbuf, UacSpeedNames[set->uds_Speed]);
    clsStrBufText(strbuf, " config ");
    clsStrBufHex(strbuf, set->uds_Config, 0);
    clsStrBufText(strbuf, " ac ");
    clsStrBufHex(strbuf, set->uds_ControlInterface, 0);
    clsStrBufText(strbuf, " names ");
    clsStrBufHex(strbuf, set->uds_ManufacturerString, 0);
    clsStrBufChar(strbuf, ' ');
    clsStrBufHex(strbuf, set->uds_ProductString, 0);
    clsStrBufChar(strbuf, '\n');
    uacDiagSetDescriptors(strbuf, set);
    for(ULONG i = 0; i < set->uds_StringCount; i++)
    {
        clsStrBufText(strbuf, "s ");
        clsStrBufHex(strbuf, set->uds_Strings[i].ust_Index, 0);
        clsStrBufChar(strbuf, ' ');
        clsStrBufText(strbuf, set->uds_Strings[i].ust_Text);
        clsStrBufChar(strbuf, '\n');
    }
    uacDiagSetReplies(strbuf, set);
    clsStrBufText(strbuf, "end\n");
}

/**
 * uacDiagItem() - Start an item line of a section.
 * @strbuf: the string buffer.
 * @label: the item's label.
 */
static void uacDiagItem(struct ClsStrBuf *strbuf, const char *label)
{
    clsStrBufText(strbuf, "  ");
    clsStrBufText(strbuf, label);
}

/**
 * uacDiagNumber() - Write an item line with a decimal number and a unit.
 * @strbuf: the string buffer.
 * @label: the item's label.
 * @value: the number.
 * @unit: what it counts, or "" for nothing.
 */
static void uacDiagNumber(struct ClsStrBuf *strbuf, const char *label, LONG value, const char *unit)
{
    uacDiagItem(strbuf, label);
    clsStrBufChar(strbuf, ' ');
    clsStrBufDecimal(strbuf, value);
    clsStrBufText(strbuf, unit);
    clsStrBufChar(strbuf, '\n');
}

/**
 * uacDiagQuirks() - Write a quirk set's items: each bit by name with where it
 * came from, then the fields that are set.
 * @strbuf: the string buffer.
 * @quirks: the quirk set.
 *
 *   quirk playback first: table
 *   request pause 0 ms
 *   interface pause 0 ms
 *   implicit partner 86 on interface 2
 *   skip interfaces 8
 *   rate limits 0
 *   rate rules 0
 *   control fixes 0
 *   status remaps 0
 *
 * quirk: a behaviour the device needs (behaviour doc), and where it came
 * from: the quirk table, or forced on or off by the user's settings. The
 * pauses: what the class waits after each class request and each
 * SET_INTERFACE. implicit partner: the endpoint and interface the table
 * names as the playback's pacing partner. skip interfaces: those left out,
 * bit n for interface n. The counts: the table's rate limits, rate rules,
 * control fixes and status remaps for this device.
 */
void uacDiagQuirks(struct ClsStrBuf *strbuf, const struct UacQuirks *quirks)
{
    for(ULONG bit = 0; bit < UACQ_BITS; bit++)
    {
        ULONG mask = 1UL << bit;
        const char *origin = (quirks->uq_ForcedOn & mask) ? "forced on" :
                             (quirks->uq_ForcedOff & mask) ? "forced off" : "table";

        if((quirks->uq_Bits | quirks->uq_ForcedOff) & mask)
        {
            uacDiagItem(strbuf, "quirk ");
            clsStrBufText(strbuf, uacQuirkName(bit));
            clsStrBufText(strbuf, ": ");
            clsStrBufText(strbuf, origin);
            clsStrBufChar(strbuf, '\n');
        }
    }
    uacDiagNumber(strbuf, "request pause", quirks->uq_RequestPause, " ms");
    uacDiagNumber(strbuf, "interface pause", quirks->uq_InterfacePause, " ms");
    if(quirks->uq_PartnerEndpoint)
    {
        uacDiagItem(strbuf, "implicit partner ");
        clsStrBufHex(strbuf, quirks->uq_PartnerEndpoint, 2);
        clsStrBufText(strbuf, " on interface ");
        clsStrBufDecimal(strbuf, quirks->uq_PartnerInterface);
        clsStrBufChar(strbuf, '\n');
    }
    if(quirks->uq_SkipInterfaces)
    {
        uacDiagItem(strbuf, "skip interfaces ");
        clsStrBufHex(strbuf, quirks->uq_SkipInterfaces, 0);
        clsStrBufChar(strbuf, '\n');
    }
    uacDiagNumber(strbuf, "rate limits", quirks->uq_RateLimitCount, "");
    uacDiagNumber(strbuf, "rate rules", quirks->uq_RateRuleCount, "");
    uacDiagNumber(strbuf, "control fixes", quirks->uq_ControlFixCount, "");
    uacDiagNumber(strbuf, "status remaps", quirks->uq_StatusRemapCount, "");
}

/**
 * uacDiagSection() - Start a section of the dump.
 * @strbuf: the string buffer.
 * @name: its name.
 */
static void uacDiagSection(struct ClsStrBuf *strbuf, const char *name)
{
    clsStrBufText(strbuf, name);
    clsStrBufChar(strbuf, '\n');
}

/**
 * uacDiagBcd() - Write a BCD release number as major.minor.
 * @strbuf: the string buffer.
 * @bcd: the number, as bcdADC and bcdDevice hold it.
 */
static void uacDiagBcd(struct ClsStrBuf *strbuf, UWORD bcd)
{
    clsStrBufHex(strbuf, uacHighByte(bcd), 0);
    clsStrBufChar(strbuf, '.');
    clsStrBufHex(strbuf, uacLowByte(bcd), 2);
}

/**
 * uacDiagValue() - Write " value" in decimal.
 * @strbuf: the string buffer.
 * @value: the value.
 */
static void uacDiagValue(struct ClsStrBuf *strbuf, LONG value)
{
    clsStrBufChar(strbuf, ' ');
    clsStrBufDecimal(strbuf, value);
}

/**
 * uacDiagField() - Write " label value" with the value in decimal.
 * @strbuf: the string buffer.
 * @label: the label.
 * @value: the value.
 */
static void uacDiagField(struct ClsStrBuf *strbuf, const char *label, LONG value)
{
    clsStrBufChar(strbuf, ' ');
    clsStrBufText(strbuf, label);
    uacDiagValue(strbuf, value);
}

/**
 * uacDiagInterfaces() - Write " interfaces" and the number of each interface
 * of the function, ascending.
 * @strbuf: the string buffer.
 * @function: the model.
 */
static void uacDiagInterfaces(struct ClsStrBuf *strbuf, const struct UacFunction *function)
{
    clsStrBufText(strbuf, " interfaces");
    for(ULONG i = 0; i < UAC_INTERFACE_NUMBERS; i++)
    {
        if(clsBitTest(function->uf_Interfaces, i))
        {
            uacDiagValue(strbuf, (LONG) i);
        }
    }
}

/**
 * uacDiagHexField() - Write " label value" with the value in hex.
 * @strbuf: the string buffer.
 * @label: the label.
 * @value: the value.
 * @digits: the digits to pad to.
 */
static void uacDiagHexField(struct ClsStrBuf *strbuf, const char *label, ULONG value, ULONG digits)
{
    clsStrBufChar(strbuf, ' ');
    clsStrBufText(strbuf, label);
    clsStrBufChar(strbuf, ' ');
    clsStrBufHex(strbuf, value, digits);
}

/**
 * uacDiagHeader() - Write the dump's function section.
 * @strbuf: the string buffer.
 * @function: the model.
 *
 *   function
 *     product UMC204HD 192k ids 1397:0508 bcd 1.12 speed high
 *     adc 2.00 protocol 20 category 08 interfaces 0 1 2 control 0 status 00 0
 *     fault none, open clock first
 *
 * product: its string ("-": none), the vendor and product IDs, bcdDevice,
 * the bus speed. adc: the Audio Device Class release; the interface
 * protocol (20: UAC 2); the function's category; its first interface and
 * how many it has; the AudioControl interface; the status endpoint (00:
 * none) and its bInterval. fault: why the function can't be bound, else
 * "none"; then what an open sets first, the clock or the alternate setting.
 * Then the quirks (uacDiagQuirks()) and the model's size in bytes.
 */
static void uacDiagHeader(struct ClsStrBuf *strbuf, const struct UacFunction *function)
{
    const char *product = uacSetFindString(function->uf_Set, function->uf_Set->uds_ProductString);
    BOOL alternateFirst = function->uf_OpenOrder == UACO_ALTERNATE_FIRST;

    uacDiagSection(strbuf, "function");
    uacDiagItem(strbuf, "product ");
    clsStrBufText(strbuf, product ? product : "-");
    uacDiagHexField(strbuf, "ids", function->uf_Vendor, 4);
    clsStrBufChar(strbuf, ':');
    clsStrBufHex(strbuf, function->uf_Product, 4);
    clsStrBufText(strbuf, " bcd ");
    uacDiagBcd(strbuf, function->uf_Device);
    clsStrBufText(strbuf, " speed ");
    clsStrBufText(strbuf, UacSpeedNames[function->uf_Speed]);
    clsStrBufText(strbuf, "\n  adc ");
    uacDiagBcd(strbuf, function->uf_Version);
    uacDiagHexField(strbuf, "protocol", function->uf_Protocol, 2);
    uacDiagHexField(strbuf, "category", function->uf_Category, 2);
    uacDiagInterfaces(strbuf, function);
    uacDiagField(strbuf, "control", function->uf_ControlInterface);
    uacDiagHexField(strbuf, "status", function->uf_StatusEndpoint, 2);
    uacDiagValue(strbuf, function->uf_StatusInterval);
    clsStrBufText(strbuf, "\n  fault ");
    clsStrBufText(strbuf, FaultNames[function->uf_Fault]);
    clsStrBufText(strbuf, alternateFirst ? ", open alternate first\n" : ", open clock first\n");
    uacDiagQuirks(strbuf, &function->uf_Quirks);
    uacDiagNumber(strbuf, "model", (LONG) function->uf_Size, " bytes");
}

/**
 * uacDiagDrops() - Write the dump's dropped section: the descriptors the
 * parser passed over.
 * @strbuf: the string buffer.
 * @function: the model.
 *
 *   dropped
 *     offset 212 entity 7: unknown reference
 *
 * offset: where the descriptor starts in the configuration's descriptors,
 * in bytes. entity: the ID it gave (0: none). Then why it was dropped.
 * "none" when nothing was.
 */
static void uacDiagDrops(struct ClsStrBuf *strbuf, const struct UacFunction *function)
{
    uacDiagSection(strbuf, "dropped");
    if(!function->uf_DropCount)
    {
        uacDiagItem(strbuf, "none\n");
    }
    for(ULONG i = 0; i < function->uf_DropCount; i++)
    {
        const struct UacDrop *drop = &function->uf_Drops[i];

        uacDiagItem(strbuf, "offset");
        uacDiagValue(strbuf, (LONG) drop->ud_Offset);
        uacDiagField(strbuf, "entity", drop->ud_Entity);
        clsStrBufText(strbuf, ": ");
        clsStrBufText(strbuf, DropNames[drop->ud_Reason]);
        clsStrBufChar(strbuf, '\n');
    }
}

/**
 * uacDiagCluster() - Write a cluster: its channel count, positions and the
 * string of its channel names.
 * @strbuf: the string buffer.
 * @cluster: the cluster, or NULL for none.
 *
 *   channels 4 (FL FR FC LFE) names 13
 *
 * The positions are bmChannelConfig's, one per channel ("?": none given);
 * names: iChannelNames, the first of the channels' consecutive strings.
 */
static void uacDiagCluster(struct ClsStrBuf *strbuf, const struct UacCluster *cluster)
{
    if(!cluster)
    {
        return;
    }
    uacDiagField(strbuf, "channels", cluster->ucl_Channels);
    clsStrBufText(strbuf, " (");
    for(ULONG i = 0; (i < cluster->ucl_Channels) && (i < UAC_MAX_CHANNELS); i++)
    {
        clsStrBufText(strbuf, i ? " " : "");
        clsStrBufText(strbuf, PositionNames[cluster->ucl_Position[i]]);
    }
    clsStrBufChar(strbuf, ')');
    uacDiagField(strbuf, "names", cluster->ucl_NameString);
}

/**
 * uacDiagEntity() - Write one entity's line.
 * @strbuf: the string buffer.
 * @function: the model.
 * @entity: the entity.
 *
 *   2 input terminal type 0101 clock 40 channels 4 (FL FR FC LFE) names 13 string 6
 *   20 output terminal type 0301 sources 10 clock 40 string 0
 *   41 clock source attributes 03 string 9
 *
 * The ID and the kind. type: a terminal's wTerminalType (0101: USB
 * streaming, 0301: speaker). sources: the IDs it takes audio or a clock
 * from, by pin. clock: a terminal's clock entity. attributes: a clock
 * source's bmAttributes (bits 1..0: 0 external, 1 internal fixed, 2
 * internal variable, 3 internal programmable; bit 2: synchronised to the
 * bus's start of frame). Then the cluster it starts (uacDiagCluster()) and
 * its name's string index (0: none).
 */
static void uacDiagEntity(struct ClsStrBuf *strbuf, const struct UacFunction *function, const struct UacEntity *entity)
{
    uacDiagItem(strbuf, "");
    clsStrBufDecimal(strbuf, entity->ue_ID);
    clsStrBufChar(strbuf, ' ');
    clsStrBufText(strbuf, EntityNames[entity->ue_Kind]);
    if(entity->ue_TerminalType)
    {
        uacDiagHexField(strbuf, "type", entity->ue_TerminalType, 4);
    }
    if(entity->ue_SourceCount)
    {
        clsStrBufText(strbuf, " sources");
        for(ULONG i = 0; i < entity->ue_SourceCount; i++)
        {
            uacDiagValue(strbuf, entity->ue_Sources[i]);
        }
    }
    if(entity->ue_ClockID)
    {
        uacDiagField(strbuf, "clock", entity->ue_ClockID);
    }
    if(entity->ue_Kind == UACE_CLOCK_SOURCE)
    {
        uacDiagHexField(strbuf, "attributes", entity->ue_Attributes, 2);
    }
    uacDiagCluster(strbuf, uacFindCluster(function, entity->ue_Cluster));
    uacDiagField(strbuf, "string", entity->ue_String);
    clsStrBufChar(strbuf, '\n');
}

/**
 * uacDiagEndpoint() - Write an endpoint of an alternate.
 * @strbuf: the string buffer.
 * @label: "data" or "feedback".
 * @endpoint: the endpoint.
 *
 *   data 01 sync async usage data payload 400 every 1 x 125 us
 *
 * The address (bit 7: IN), the synchronization and usage types from
 * bmAttributes, the most bytes per service interval, and the service
 * interval: how many bus intervals, of how many microseconds.
 */
static void uacDiagEndpoint(struct ClsStrBuf *strbuf, const char *label, const struct UacEndpoint *endpoint)
{
    clsStrBufText(strbuf, "\n      ");
    clsStrBufText(strbuf, label);
    clsStrBufChar(strbuf, ' ');
    clsStrBufHex(strbuf, endpoint->uep_Address, 2);
    clsStrBufText(strbuf, " sync ");
    clsStrBufText(strbuf, SyncNames[endpoint->uep_Sync]);
    clsStrBufText(strbuf, " usage ");
    clsStrBufText(strbuf, UsageNames[endpoint->uep_Usage]);
    uacDiagField(strbuf, "payload", (LONG) endpoint->uep_Payload);
    uacDiagField(strbuf, "every", 1L << endpoint->uep_IntervalShift);
    uacDiagField(strbuf, "x", endpoint->uep_BusInterval);
    clsStrBufText(strbuf, " us");
    if(endpoint->uep_Refresh)
    {
        uacDiagField(strbuf, "refresh", endpoint->uep_Refresh);
    }
}

/**
 * uacDiagAltRates() - Write the rates an alternate lists itself, if any.
 * @strbuf: the string buffer.
 * @alt: the alternate.
 *
 *   lists 48000 44100
 *   lists 8000 to 48000
 *
 * The rates in Hz as the alternate gives them, or the ends of its range.
 */
static void uacDiagAltRates(struct ClsStrBuf *strbuf, const struct UacAlt *alt)
{
    if(!alt->ua_RateCount)
    {
        return;
    }
    clsStrBufText(strbuf, "\n      lists");
    for(ULONG i = 0; i < alt->ua_RateCount; i++)
    {
        if(i && (alt->ua_Flags & UACAF_RATE_RANGE))
        {
            clsStrBufText(strbuf, " to");
        }
        uacDiagValue(strbuf, (LONG) alt->ua_Rates[i]);
    }
}

/**
 * uacDiagAlt() - Write one alternate setting's line.
 * @strbuf: the string buffer.
 * @function: the model.
 * @alt: the alternate.
 *
 *   alternate 1: usable formats 00000001 bits 24 subslot 4 channels 4 (FL FR FC LFE) names 13
 *     data 01 sync async usage data payload 400 every 1 x 125 us
 *     feedback 81 sync none usage feedback payload 4 every 8 x 125 us
 *     lock 8 samples flags 02 pitch 0 rates 0 to 0
 *
 * The number, "usable" or why not, bmFormats (bit 0: PCM), the bits in use
 * and the bytes each sample takes (subslot), its cluster (uacDiagCluster()),
 * its endpoints (uacDiagEndpoint()), the rates it lists itself
 * (uacDiagAltRates()). lock: how long the device needs to lock to a new
 * rate, and the unit. flags: UACAF_* (01: max packets only, 02: a
 * class-specific endpoint descriptor found, 04: its rates are a range, 08:
 * a sampling frequency control on its endpoint). pitch: the pitch control's
 * access (0: none, 1: read, 3: read and write). rates: the quirk set's
 * limits for it, 0 to 0 for none.
 */
static void uacDiagAlt(struct ClsStrBuf *strbuf, const struct UacFunction *function, const struct UacAlt *alt)
{
    clsStrBufText(strbuf, "    alternate");
    uacDiagValue(strbuf, alt->ua_Number);
    clsStrBufText(strbuf, ": ");
    clsStrBufText(strbuf, UacUnusableNames[alt->ua_Unusable]);
    uacDiagHexField(strbuf, "formats", alt->ua_Format.ufo_Formats, 8);
    uacDiagField(strbuf, "bits", alt->ua_Format.ufo_Bits);
    uacDiagField(strbuf, "subslot", alt->ua_Format.ufo_Subslot);
    uacDiagCluster(strbuf, uacFindCluster(function, alt->ua_Format.ufo_Cluster));
    uacDiagEndpoint(strbuf, "data", &alt->ua_Data);
    if(alt->ua_Feedback.uep_Address)
    {
        uacDiagEndpoint(strbuf, "feedback", &alt->ua_Feedback);
    }
    uacDiagAltRates(strbuf, alt);
    clsStrBufText(strbuf, "\n      lock");
    uacDiagValue(strbuf, alt->ua_LockDelay);
    clsStrBufChar(strbuf, ' ');
    clsStrBufText(strbuf, LockNames[alt->ua_LockUnit]);
    uacDiagHexField(strbuf, "flags", alt->ua_Flags, 2);
    uacDiagHexField(strbuf, "pitch", alt->ua_Pitch, 0);
    uacDiagField(strbuf, "rates", (LONG) alt->ua_RateMin);
    uacDiagField(strbuf, "to", (LONG) alt->ua_RateMax);
    clsStrBufChar(strbuf, '\n');
}

/**
 * uacDiagStreams() - Write the dump's streams section: each AudioStreaming
 * interface, then its alternates (uacDiagAlt()).
 * @strbuf: the string buffer.
 * @function: the model.
 *
 *   streams
 *     interface 1 playback terminal 2 zero 0 active 0 valid 0
 *
 * The interface number, the direction, its USB streaming terminal, its
 * zero-bandwidth alternate (255: none). active, valid: the access of its
 * Active Alternate Setting and Valid Alternate Settings controls (0: none,
 * 1: read, 3: read and write).
 */
static void uacDiagStreams(struct ClsStrBuf *strbuf, const struct UacFunction *function)
{
    uacDiagSection(strbuf, "streams");
    for(ULONG s = 0; s < function->uf_StreamCount; s++)
    {
        const struct UacStreamIf *stream = &function->uf_Streams[s];

        uacDiagItem(strbuf, "interface");
        uacDiagValue(strbuf, stream->usi_Interface);
        clsStrBufText(strbuf, (stream->usi_Direction == UACDIR_IN) ? " capture" : " playback");
        uacDiagField(strbuf, "terminal", stream->usi_Terminal);
        uacDiagField(strbuf, "zero", stream->usi_ZeroAlt);
        uacDiagHexField(strbuf, "active", stream->usi_ActiveAlt, 0);
        uacDiagHexField(strbuf, "valid", stream->usi_ValidAlts, 0);
        clsStrBufChar(strbuf, '\n');
        for(ULONG a = stream->usi_FirstAlt; a < stream->usi_FirstAlt + stream->usi_AltCount; a++)
        {
            uacDiagAlt(strbuf, function, &function->uf_Alts[a]);
        }
    }
}

/**
 * uacDiagControl() - Write a control row's address: entity, kind, channel.
 * @strbuf: the string buffer.
 * @control: the row.
 *
 *   entity 10 volume channel 0
 *
 * Channel 0 is the master; a mixer's channel is its crosspoint.
 */
static void uacDiagControl(struct ClsStrBuf *strbuf, const struct UacControl *control)
{
    clsStrBufText(strbuf, "entity");
    uacDiagValue(strbuf, control->uct_Entity);
    clsStrBufChar(strbuf, ' ');
    clsStrBufText(strbuf, uacKind(control->uct_Kind)->uk_Name);
    uacDiagField(strbuf, "channel", control->uct_Channel);
}

/**
 * uacDiagCached() - Write what the control cache holds of a row (design
 * §12.1): its value or "not read", its range, the first write and what
 * reading it back gave, and its flags.
 * @strbuf: the string buffer.
 * @row: the row.
 *
 *   value 0 range -32512 to 0 by 256 wrote -1536 read -1536 lowest mutes
 *
 * All raw, as the device takes them: a volume in 1/256 dB, so this one runs
 * from -127 dB to 0 dB in steps of 1 dB. wrote, read: the first value
 * written and what reading it back gave, which differ on a device that
 * rounds or ignores writes. Then the flags (RowFlagNames).
 */
static void uacDiagCached(struct ClsStrBuf *strbuf, const struct UacControlRow *row)
{
    if(row->ucr_Flags & UACRF_VALUE)
    {
        uacDiagField(strbuf, "value", row->ucr_Value);
    }
    else
    {
        clsStrBufText(strbuf, " not read");
    }
    if(row->ucr_Flags & UACRF_RANGE)
    {
        uacDiagField(strbuf, "range", row->ucr_Min);
        uacDiagField(strbuf, "to", row->ucr_Max);
        uacDiagField(strbuf, "by", row->ucr_Res);
    }
    if(row->ucr_Flags & UACRF_WRITTEN)
    {
        uacDiagField(strbuf, "wrote", row->ucr_Written);
        uacDiagField(strbuf, "read", row->ucr_ReadBack);
    }
    for(ULONG i = 0; i < CLS_COUNT(RowFlagNames); i++)
    {
        clsStrBufText(strbuf, (row->ucr_Flags & RowFlagNames[i].udf_Flag) ? RowFlagNames[i].udf_Name : "");
    }
}

/**
 * uacDiagBands() - Write a graphic equalizer's bands after its row (design
 * §14.7): each band present, by its number, and its raw value.
 * @strbuf: the string buffer.
 * @controls: the control cache.
 * @row: the row.
 *
 *   value 18 range -128 to 127 by 1 band 15 -4 band 18 8
 *
 * The value is bmBandsPresent: here bands 15 and 18, at -1 dB and +2 dB
 * (1/4 dB steps). A row that is no graphic equalizer gets nothing.
 */
static void uacDiagBands(struct ClsStrBuf *strbuf, const struct UacControlCache *controls, ULONG row)
{
    const struct UacEqualizer *equalizer = uacControlEqualizer(controls, row);
    ULONG present = (ULONG) controls->ucc_Rows[row].ucr_Value;

    for(ULONG i = 0; equalizer && (i < UAC_EQ_BANDS); i++)
    {
        if(present & (1UL << i))
        {
            uacDiagField(strbuf, "band", UAC_EQ_FIRST_BAND + i);
            uacDiagValue(strbuf, equalizer->ueq_Bands[i]);
        }
    }
}

/**
 * uacDiagControls() - Write the dump's controls section: the inventory, with
 * each row's owner once the port map gave it one, and what the control
 * cache holds once it exists.
 * @strbuf: the string buffer.
 * @function: the model.
 * @map: the port map, or NULL.
 * @controls: the control cache, or NULL.
 *
 *   controls
 *     entity 10 volume channel 0 rw owner ahi value 0 range -32512 to 0 by 256
 *     entity 41 validity channel 0 r owner nobody not read
 *
 * The row (uacDiagControl()), r (read-only) or rw, who may write it (design
 * §12.1), then the cache (uacDiagCached()).
 */
static void uacDiagControls(struct ClsStrBuf *strbuf, const struct UacFunction *function, const struct UacPortMap *map,
                            const struct UacControlCache *controls)
{
    uacDiagSection(strbuf, "controls");
    for(ULONG i = 0; i < function->uf_ControlCount; i++)
    {
        const struct UacControl *control = &function->uf_Controls[i];

        uacDiagItem(strbuf, "");
        uacDiagControl(strbuf, control);
        clsStrBufText(strbuf, (control->uct_Access & UACA_WRITE) ? " rw" : " r");
        clsStrBufText(strbuf, map ? " owner " : "");
        clsStrBufText(strbuf, map ? OwnerNames[map->upm_Owners[i]] : "");
        if(controls && controls->ucc_Rows)
        {
            uacDiagCached(strbuf, &controls->ucc_Rows[i]);
            uacDiagBands(strbuf, controls, i);
        }
        clsStrBufChar(strbuf, '\n');
    }
}

/**
 * uacDiagDomain() - Write one clock domain's line.
 * @strbuf: the string buffer.
 * @domain: the domain.
 *
 *   source 41 path 40:1 programmable current 192000 valid
 *     rates 44100 48000 88200 96000 176400 192000
 *
 * source: the clock source; "endpoint" for a domain whose rate is set on
 * its streams' data endpoints, which has no path, and whose current rate is
 * the last an endpoint read back. path: each clock selector from the
 * terminals to it and the pin taken, "chosen" when the clock-source setting
 * picked it. unselected: chosen pins a selector didn't take at open.
 * programmable: the class sets the rate; fixed: the source runs at its own.
 * current: the rate the device last said it runs at, Hz (0: that read
 * failed). Then its validity, mismatches (rates that read back otherwise
 * than written) and the opens that found it invalid, when there were any.
 * rates: what it can run at.
 */
static void uacDiagDomain(struct ClsStrBuf *strbuf, const struct UacDomain *domain)
{
    uacDiagItem(strbuf, "source");
    if(domain->udm_Source)
    {
        uacDiagValue(strbuf, domain->udm_Source);
    }
    else
    {
        clsStrBufText(strbuf, " endpoint");
    }
    clsStrBufText(strbuf, " path");
    for(ULONG i = 0; i < domain->udm_PathLength; i++)
    {
        uacDiagValue(strbuf, domain->udm_Path[i].ups_Selector);
        clsStrBufChar(strbuf, ':');
        clsStrBufDecimal(strbuf, domain->udm_Path[i].ups_Pin);
        clsStrBufText(strbuf, domain->udm_Path[i].ups_Chosen ? " chosen" : "");
    }
    if(domain->udm_Unselected)
    {
        uacDiagField(strbuf, "unselected", (LONG) domain->udm_Unselected);
    }
    clsStrBufText(strbuf, domain->udm_Programmable ? " programmable" : " fixed");
    uacDiagField(strbuf, "current", (LONG) domain->udm_Current);
    clsStrBufChar(strbuf, ' ');
    clsStrBufText(strbuf, UacValidityNames[domain->udm_Valid]);
    if(domain->udm_Mismatches)
    {
        uacDiagField(strbuf, "mismatches", (LONG) domain->udm_Mismatches);
    }
    if(domain->udm_Invalid)
    {
        uacDiagField(strbuf, "invalid at open", (LONG) domain->udm_Invalid);
    }
    clsStrBufText(strbuf, "\n    rates");
    for(ULONG i = 0; i < domain->udm_RateCount; i++)
    {
        uacDiagValue(strbuf, (LONG) domain->udm_Rates[i]);
    }
    clsStrBufChar(strbuf, '\n');
}

/**
 * uacDiagClocks() - Write the dump's clocks section: each domain
 * (uacDiagDomain()), the domain of each streaming terminal, and the
 * table's size.
 * @strbuf: the string buffer.
 * @function: the model.
 * @table: the clock table.
 *
 *   terminal 2 domain 1
 *   read-back off failures 3
 *   table 376 bytes
 *
 * A line for each stream, in the model's order: its terminal, and the
 * stream's domain. Streams of a function whose rate is set on the endpoints
 * may share a terminal and still be on different domains, so a terminal can
 * come twice. domain: the domain's place in the section, from 1 (0: none).
 * read-back: written once an endpoint's rate could not be read back after
 * it was set; "off" when such rates are read back no more.
 */
static void uacDiagClocks(struct ClsStrBuf *strbuf, const struct UacFunction *function,
                          const struct UacClockTable *table)
{
    uacDiagSection(strbuf, "clocks");
    for(ULONG i = 0; i < table->uck_DomainCount; i++)
    {
        uacDiagDomain(strbuf, &table->uck_Domains[i]);
    }
    for(ULONG i = 0; i < function->uf_StreamCount; i++)
    {
        UacEntityId terminal = function->uf_Streams[i].usi_Terminal;

        uacDiagItem(strbuf, "terminal");
        uacDiagValue(strbuf, terminal);
        uacDiagField(strbuf, "domain", table->uck_StreamDomain[i]);
        clsStrBufChar(strbuf, '\n');
    }
    if(table->uck_ReadbackFailures || table->uck_ReadbackOff)
    {
        uacDiagItem(strbuf, "read-back");
        clsStrBufText(strbuf, table->uck_ReadbackOff ? " off" : " on");
        uacDiagField(strbuf, "failures", table->uck_ReadbackFailures);
        clsStrBufChar(strbuf, '\n');
    }
    uacDiagNumber(strbuf, "table", (LONG) table->uck_Size, " bytes");
}

/**
 * uacDiagRow() - Write " <label> <control row>", or " <label> none".
 * @strbuf: the string buffer.
 * @function: the model.
 * @label: the label.
 * @row: the row + 1, 0 for none.
 */
static void uacDiagRow(struct ClsStrBuf *strbuf, const struct UacFunction *function, const char *label, UacRowRef row)
{
    clsStrBufChar(strbuf, ' ');
    clsStrBufText(strbuf, label);
    clsStrBufChar(strbuf, ' ');
    if(row)
    {
        uacDiagControl(strbuf, &function->uf_Controls[UAC_INDEX(row)]);
    }
    else
    {
        clsStrBufText(strbuf, "none");
    }
}

/**
 * uacDiagPort() - Write one output or input choice's line.
 * @strbuf: the string buffer.
 * @function: the model.
 * @label: "output", "input" or "single output".
 * @port: the port.
 *
 *   output Headphones switched by entity 11 mute channel 0
 *
 * The name, as AHI gets it. switched by: the branch mute choosing it
 * clears and choosing another sets.
 */
static void uacDiagPort(struct ClsStrBuf *strbuf, const struct UacFunction *function, const char *label,
                        const struct UacPort *port)
{
    char name[UAC_NAME_LENGTH];

    uacPortName(function, port, name, sizeof(name));
    clsStrBufText(strbuf, "    ");
    clsStrBufText(strbuf, label);
    clsStrBufChar(strbuf, ' ');
    clsStrBufText(strbuf, name);
    if(port->upt_Mute)
    {
        uacDiagRow(strbuf, function, "switched by", port->upt_Mute);
    }
    clsStrBufChar(strbuf, '\n');
}

/**
 * uacDiagModes() - Write a pair's modes, each with its AudioID and rates.
 * @strbuf: the string buffer.
 * @map: the port map.
 * @pair: the pair.
 *
 *   mode 0adc0001 stereo hifi bits 24 rates 44100 48000 88200 96000 176400 192000
 *
 * The AudioID AHI knows the mode by, its kind, the sample bits AHI gets,
 * and its rates in Hz.
 */
static void uacDiagModes(struct ClsStrBuf *strbuf, const struct UacPortMap *map, const struct UacPair *pair)
{
    for(ULONG m = pair->upr_FirstMode; m < (ULONG) pair->upr_FirstMode + pair->upr_ModeCount; m++)
    {
        const struct UacMode *mode = &map->upm_Modes[m];

        clsStrBufText(strbuf, "    mode ");
        clsStrBufHex(strbuf, mode->umd_AudioID, 8);
        clsStrBufChar(strbuf, ' ');
        clsStrBufText(strbuf, ModeNames[mode->umd_Kind]);
        uacDiagField(strbuf, "bits", mode->umd_Bits);
        clsStrBufText(strbuf, " rates");
        for(ULONG r = mode->umd_FirstRate; r < (ULONG) mode->umd_FirstRate + mode->umd_RateCount; r++)
        {
            uacDiagValue(strbuf, (LONG) map->upm_Rates[r]);
        }
        clsStrBufChar(strbuf, '\n');
    }
}

/**
 * uacDiagLevel() - Write what one of AHI's levels goes on: each control it
 * is written to, or software volume.
 * @strbuf: the string buffer.
 * @function: the model.
 * @map: the port map.
 * @level: the level binding.
 *
 *   level output on entity 10 volume channel 0 mute entity 10 mute channel 0
 *   level output each channel from entity 12 volume channel 1 mute entity 12 mute channel 1
 *   level output on entity 11 volume channel 0 on entity 12 volume channel 0 mute none
 *   level output on none mute none software
 *
 * on: a control the level is written to; one per output when the outputs
 * have only their own volumes (the third line), in the outputs' order. each
 * channel from: channel 1's row, standing for every channel of a unit
 * without a master. mute: what AHI's 0 sets. software: the converter scales
 * the samples instead.
 */
static void uacDiagLevel(struct ClsStrBuf *strbuf, const struct UacFunction *function, const struct UacPortMap *map,
                         const struct UacLevel *level)
{
    const UacRowRef *controls = &map->upm_LevelControls[level->ulv_FirstControl];

    if(!level->ulv_ControlCount)
    {
        uacDiagRow(strbuf, function, "on", 0);
    }
    for(ULONG i = 0; i < level->ulv_ControlCount; i++)
    {
        const struct UacControl *control = &function->uf_Controls[UAC_INDEX(controls[i])];

        uacDiagRow(strbuf, function, uacIsMaster(control) ? "on" : "each channel from", controls[i]);
    }
    uacDiagRow(strbuf, function, "mute", level->ulv_Mute);
    clsStrBufText(strbuf, (level->ulv_Target == UACLT_SOFTWARE) ? " software\n" : "\n");
}

/**
 * uacDiagPair() - Write one pair: its streams, modes, choices and levels.
 * @strbuf: the string buffer.
 * @function: the model.
 * @map: the port map.
 * @pair: the pair.
 *
 *   pair 0 playback 1 record 2 domain 1
 *     mode ... (uacDiagModes())
 *     single output Speakers
 *     output Out 1-2
 *     input In 1-2
 *     level input on entity 11 volume channel 0 mute entity 11 mute channel 0
 *
 * The pair's index; its playback and record interfaces (-1: none); its
 * clock domain, as the clocks section counts them. single output: what the
 * mono and 7.1 modes play to. output, input: AHI's choices, in order
 * (uacDiagPort()). level: each of AHI's levels (uacDiagLevel()).
 */
static void uacDiagPair(struct ClsStrBuf *strbuf, const struct UacFunction *function, const struct UacPortMap *map,
                        const struct UacPair *pair)
{
    const struct UacStreamIf *playback = uacFindStream(function, pair->upr_Playback);
    const struct UacStreamIf *record = uacFindStream(function, pair->upr_Record);

    uacDiagItem(strbuf, "pair");
    uacDiagValue(strbuf, (LONG) (pair - map->upm_Pairs));
    uacDiagField(strbuf, "playback", playback ? playback->usi_Interface : -1);
    uacDiagField(strbuf, "record", record ? record->usi_Interface : -1);
    uacDiagField(strbuf, "domain", pair->upr_Domain);
    clsStrBufChar(strbuf, '\n');
    uacDiagModes(strbuf, map, pair);
    if(pair->upr_SingleOutput != UAC_NO_PORT)
    {
        uacDiagPort(strbuf, function, "single output", &map->upm_Ports[pair->upr_SingleOutput]);
    }
    for(ULONG i = 0; i < pair->upr_OutputCount; i++)
    {
        uacDiagPort(strbuf, function, "output", &map->upm_Ports[pair->upr_FirstOutput + i]);
    }
    for(ULONG i = 0; i < pair->upr_InputCount; i++)
    {
        uacDiagPort(strbuf, function, "input", &map->upm_Ports[pair->upr_FirstInput + i]);
    }
    for(ULONG i = 0; i < UACH_LEVELS; i++)
    {
        clsStrBufText(strbuf, "    level ");
        clsStrBufText(strbuf, LevelNames[i]);
        uacDiagLevel(strbuf, function, map, &pair->upr_Levels[i]);
    }
}

/**
 * uacDiagDump() - Write the dump (design §15.2): function, dropped,
 * entities, clocks, streams, controls, port map.
 * @strbuf: the string buffer.
 * @function: the model.
 * @clocks: the clock table, or NULL before it is built.
 * @map: the port map, or NULL before it is built.
 * @controls: the control cache, or NULL before it is built.
 *
 * Each section's writer shows its lines. The glue adds the states section
 * and the open pairs (uacDiagStates(), uacDiagOpenPair()).
 */
void uacDiagDump(struct ClsStrBuf *strbuf, const struct UacFunction *function, const struct UacClockTable *clocks,
                 const struct UacPortMap *map, const struct UacControlCache *controls)
{
    uacDiagHeader(strbuf, function);
    uacDiagDrops(strbuf, function);
    uacDiagSection(strbuf, "entities");
    for(ULONG i = 0; i < function->uf_EntityCount; i++)
    {
        uacDiagEntity(strbuf, function, &function->uf_Entities[i]);
    }
    if(clocks)
    {
        uacDiagClocks(strbuf, function, clocks);
    }
    uacDiagStreams(strbuf, function);
    uacDiagControls(strbuf, function, map, controls);
    if(map)
    {
        uacDiagSection(strbuf, "port map");
        for(ULONG i = 0; i < map->upm_PairCount; i++)
        {
            uacDiagPair(strbuf, function, map, &map->upm_Pairs[i]);
        }
    }
}

/**
 * uacDiagStatus() - Write the states section's status line: the endpoint
 * listened to, the messages, those dropped, and where the others went.
 * @strbuf: the string buffer.
 * @states: what the section shows.
 *
 *   status endpoint 83 messages 5 dropped 0 ignored 1 control 4 clock 0 supervisor 0 connector 0
 *
 * The interrupt endpoint the class listens on ("status none": the device
 * has none), the messages that came, those that couldn't be decoded, then
 * how many of the others each service took: messages is dropped plus the
 * rest. Then, once there were any, "answers": the messages the class
 * answered with the version's request, and "refused": those answers the
 * device failed.
 */
static void uacDiagStatus(struct ClsStrBuf *strbuf, const struct UacDiagStates *states)
{
    const struct UacStatusCounters *status = states->udg_Status;

    uacDiagItem(strbuf, "status");
    if(!states->udg_StatusEndpoint)
    {
        clsStrBufText(strbuf, " none\n");
        return;
    }
    uacDiagHexField(strbuf, "endpoint", states->udg_StatusEndpoint, 2);
    uacDiagField(strbuf, "messages", (LONG) status->usc_Messages);
    uacDiagField(strbuf, "dropped", (LONG) status->usc_Dropped);
    for(ULONG target = 0; target < UACST_TARGETS; target++)
    {
        uacDiagField(strbuf, TargetNames[target], (LONG) status->usc_Routed[target]);
    }
    if(status->usc_Answers)
    {
        uacDiagField(strbuf, "answers", (LONG) status->usc_Answers);
        uacDiagField(strbuf, "refused", (LONG) status->usc_AnswersFailed);
    }
    clsStrBufChar(strbuf, '\n');
}

/**
 * uacDiagStates() - Write the dump's states section (design §15.2): the
 * binding's state, its EP0 counters, its status messages, and what its set
 * had no room for.
 * @strbuf: the string buffer.
 * @states: what the section shows.
 *
 *   states
 *     binding ready
 *     requests 12 failed 0 retries 0 timeouts 0
 *     set interface 0 retries 0
 *     controls reads 6 writes 0 failed 0
 *     stored values applied 0 skipped 0 failed 0
 *     status none
 *     lost 0 strings and replies
 *
 * requests: control transfers on endpoint 0, retries included; failed after
 * their retries; sent again; attempts that timed out. set interface:
 * SET_INTERFACE sent, and sent again after an error. controls: the control
 * cache's GET and SET requests, and those that failed. stored values: the
 * user's saved control values at bind: written, passed over (their control
 * gone, or no longer the user's), refused by the device. status: see
 * uacDiagStatus(). lost: what the descriptor set had no room to keep.
 */
void uacDiagStates(struct ClsStrBuf *strbuf, const struct UacDiagStates *states)
{
    const struct ClsEp0Counters *counters = states->udg_Ep0;

    uacDiagSection(strbuf, "states");
    uacDiagItem(strbuf, "binding ");
    clsStrBufText(strbuf, states->udg_State);
    clsStrBufText(strbuf, "\n  requests ");
    clsStrBufDecimal(strbuf, (LONG) counters->cec_Requests);
    uacDiagField(strbuf, "failed", (LONG) counters->cec_Failures);
    uacDiagField(strbuf, "retries", (LONG) counters->cec_Retries);
    uacDiagField(strbuf, "timeouts", (LONG) counters->cec_Timeouts);
    clsStrBufText(strbuf, "\n  set interface ");
    clsStrBufDecimal(strbuf, (LONG) counters->cec_Interfaces);
    uacDiagField(strbuf, "retries", (LONG) counters->cec_InterfaceRetries);
    clsStrBufText(strbuf, "\n  controls reads ");
    clsStrBufDecimal(strbuf, (LONG) states->udg_Controls->ucn_Reads);
    uacDiagField(strbuf, "writes", (LONG) states->udg_Controls->ucn_Writes);
    uacDiagField(strbuf, "failed", (LONG) states->udg_Controls->ucn_Failures);
    clsStrBufText(strbuf, "\n  stored values applied ");
    clsStrBufDecimal(strbuf, states->udg_ValuesApplied);
    uacDiagField(strbuf, "skipped", states->udg_ValuesSkipped);
    uacDiagField(strbuf, "failed", states->udg_ValuesFailed);
    clsStrBufChar(strbuf, '\n');
    uacDiagStatus(strbuf, states);
    uacDiagNumber(strbuf, "lost", (LONG) states->udg_Lost, " strings and replies");
}

/**
 * uacDiagCapture() - Write an open pair's record half (design §15.2): its
 * interface, alternate, whether its own endpoint is idle, and ring, then the
 * counters.
 * @strbuf: the string buffer.
 * @pair: the open pair; nothing without a record half.
 *
 *   capture interface 2 alternate 1 idle ring 32160 recorded 0 4
 *     intervals 0 bytes 0 overruns 0 failed 0 blocks 0 silent 0
 *
 * shared with the partner: the playback's pacing partner is this endpoint.
 * idle: its own endpoint is set up but not running: AHI isn't recording.
 * ring: the capture ring's bytes. recorded: where AHI's left and right
 * channels start in a captured frame, in bytes. intervals, bytes: the
 * packets stored and the bytes they brought. overruns: packets dropped, the
 * ring full. failed: packets that failed on the wire. blocks: record blocks
 * handed to AHI; silent: those of silence, once the device was gone.
 */
static void uacDiagCapture(struct ClsStrBuf *strbuf, const struct UacOpenPair *pair)
{
    const struct UacCapture *capture = &pair->uop_Play.upb_Capture;
    const struct UacCaptureCounters *counters = &capture->ucp_Counters;

    if(!pair->uop_Capture.usa_Alt)
    {
        return;
    }
    clsStrBufText(strbuf, "    capture interface ");
    clsStrBufDecimal(strbuf, pair->uop_Capture.usa_Stream->usi_Interface);
    uacDiagField(strbuf, "alternate", pair->uop_Capture.usa_Alt->ua_Number);
    clsStrBufText(strbuf, pair->uop_SharedCapture ? " shared with the partner" : "");
    clsStrBufText(strbuf, (pair->uop_CaptureHandler && !pair->uop_CaptureRuns) ? " idle" : "");
    uacDiagField(strbuf, "ring", (LONG) capture->ucp_Capacity);
    uacDiagField(strbuf, "recorded", (LONG) (capture->ucp_Channels >> UAC_CHANNEL_SHIFT));
    uacDiagValue(strbuf, (LONG) (capture->ucp_Channels & UAC_CHANNEL_MASK));
    clsStrBufText(strbuf, "\n     ");
    uacDiagField(strbuf, "intervals", (LONG) counters->ucy_Intervals);
    uacDiagField(strbuf, "bytes", (LONG) counters->ucy_Bytes);
    uacDiagField(strbuf, "overruns", (LONG) counters->ucy_Overruns);
    uacDiagField(strbuf, "failed", (LONG) counters->ucy_Failed);
    uacDiagField(strbuf, "blocks", (LONG) counters->ucy_Blocks);
    uacDiagField(strbuf, "silent", (LONG) counters->ucy_Silent);
    clsStrBufChar(strbuf, '\n');
}

/**
 * uacDiagOpenPair() - Write an open pair's items (design §15.2): its state and
 * plan, the engine's counters, then what the supervisor did (design §8.6).
 * @strbuf: the string buffer.
 * @index: the pair's index in the port map.
 * @pair: the open pair.
 *
 *   pair 0 running rate 48000 interface 1 alternate 2 pacing explicit clock usb ring 29608 low water 15360
 *     packets 0 frames 0 underruns 0 raised 0 failed 0 fill 0 to 0
 *     passes 0 skipped 0 refused 0 held 0 timed 0 partner failed 0 counts 0
 *     feedback shift 0 latest 00000000 lowest 00000000 highest 00000000 accepted 0 rejected 0 fifo dry 0
 *       dropped 0 least 128 gain 00000000   (one line in the dump)
 *     supervisor checked 0 recovered 0 failed 0
 *
 * The first line: the pair's state, its rate in Hz, the playback interface
 * and alternate, how its packets are paced (nominal, by a feedback
 * endpoint, or by the record partner), what clocks the mix (the USB
 * packets, or the timer when they can't; "gone": the device was
 * unplugged), the playback ring's bytes, and the fill in bytes below which
 * the OUT hook asks for a mix pass.
 *
 * packets: OUT packets handed out; frames: those they carried; underruns:
 * packets of silence for want of frames; raised: packets the pacer gave no
 * frame, sent with one; failed: packets that failed on the wire; fill: the
 * fewest and most bytes queued after a packet.
 *
 * passes: mix passes served; skipped by AHI's overload guard; refused by
 * the producer limit; held while AHI held; timed by the timer clock.
 * partner failed, counts: the record partner's packets that failed, and
 * those it reported.
 *
 * feedback: the scaling found (shift); the latest, lowest and highest
 * values taken, frames per bus interval in 16.16; the values accepted and
 * rejected. fifo: the partner's counts: times it ran dry, counts dropped
 * when full, the fewest it held. gain: the software volume factor, 16.16,
 * which only a pair on software volume uses.
 *
 * supervisor: status events about the pair's interfaces or clock while it
 * ran; of those, the ones that found its stream lost and set it up again;
 * recoveries that failed. Then the record half (uacDiagCapture()).
 */
void uacDiagOpenPair(struct ClsStrBuf *strbuf, ULONG index, const struct UacOpenPair *pair)
{
    const struct UacPlayback *play = &pair->uop_Play;
    const struct UacPlayCounters *counters = &play->upb_Counters;
    const struct UacFeedback *feedback = &play->upb_Feedback;
    ULONG fillLow = (counters->upc_FillLow == UAC_FILL_UNSEEN) ? 0 : counters->upc_FillLow;

    uacDiagItem(strbuf, "pair");
    uacDiagValue(strbuf, (LONG) index);
    clsStrBufChar(strbuf, ' ');
    clsStrBufText(strbuf, UacPairStateNames[pair->uop_State]);
    uacDiagField(strbuf, "rate", (LONG) pair->uop_Request.uor_Rate);
    uacDiagField(strbuf, "interface", pair->uop_Plan.upl_Stream->usi_Interface);
    uacDiagField(strbuf, "alternate", pair->uop_Plan.upl_Alt->ua_Number);
    clsStrBufText(strbuf, " pacing ");
    clsStrBufText(strbuf, UacPacingNames[pair->uop_Setup.ups_Pacing]);
    clsStrBufText(strbuf, " clock ");
    clsStrBufText(strbuf, UacClockNames[play->upb_Clock]);
    clsStrBufText(strbuf, play->upb_Released ? " gone" : "");
    uacDiagField(strbuf, "ring", (LONG) play->upb_Capacity);
    uacDiagField(strbuf, "low water", (LONG) play->upb_LowWater);
    clsStrBufText(strbuf, "\n    packets ");
    clsStrBufDecimal(strbuf, (LONG) counters->upc_Packets);
    uacDiagField(strbuf, "frames", (LONG) counters->upc_Frames);
    uacDiagField(strbuf, "underruns", (LONG) counters->upc_Underruns);
    uacDiagField(strbuf, "raised", (LONG) counters->upc_Raised);
    uacDiagField(strbuf, "failed", (LONG) counters->upc_Failed);
    uacDiagField(strbuf, "fill", (LONG) fillLow);
    uacDiagField(strbuf, "to", (LONG) counters->upc_FillHigh);
    clsStrBufText(strbuf, "\n    passes ");
    clsStrBufDecimal(strbuf, (LONG) counters->upc_Passes);
    uacDiagField(strbuf, "skipped", (LONG) counters->upc_Skipped);
    uacDiagField(strbuf, "refused", (LONG) counters->upc_Refused);
    uacDiagField(strbuf, "held", (LONG) counters->upc_Held);
    uacDiagField(strbuf, "timed", (LONG) counters->upc_Timed);
    uacDiagField(strbuf, "partner failed", (LONG) counters->upc_PartnerFailed);
    uacDiagField(strbuf, "counts", (LONG) counters->upc_PartnerCounts);
    clsStrBufText(strbuf, "\n    feedback shift ");
    clsStrBufDecimal(strbuf, feedback->ufb_Shift);
    uacDiagHexField(strbuf, "latest", feedback->ufb_Latest, 8);
    uacDiagHexField(strbuf, "lowest", feedback->ufb_Lowest, 8);
    uacDiagHexField(strbuf, "highest", feedback->ufb_Highest, 8);
    uacDiagField(strbuf, "accepted", (LONG) feedback->ufb_Accepted);
    uacDiagField(strbuf, "rejected", (LONG) feedback->ufb_Rejected);
    uacDiagField(strbuf, "fifo dry", (LONG) play->upb_Fifo.ufi_Dry);
    uacDiagField(strbuf, "dropped", (LONG) play->upb_Fifo.ufi_Dropped);
    uacDiagField(strbuf, "least", (LONG) play->upb_Fifo.ufi_Least);
    uacDiagHexField(strbuf, "gain", play->upb_ConvertSetup.ucv_Gain, 8);
    clsStrBufText(strbuf, "\n    supervisor checked ");
    clsStrBufDecimal(strbuf, (LONG) pair->uop_Supervision.usp_Checked);
    uacDiagField(strbuf, "recovered", (LONG) pair->uop_Supervision.usp_Recovered);
    uacDiagField(strbuf, "failed", (LONG) pair->uop_Supervision.usp_Failed);
    clsStrBufChar(strbuf, '\n');
    uacDiagCapture(strbuf, pair);
}
