/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: bind and publish
 *----------------------------------------------------------------------------
 * Ports (design §10.4). Bind runs on the binding task in two step tables: up
 * to ready, where a failure declines the binding, then publishing, where a
 * failure leaves it bound without modes. Release undoes both, last first
 * (uacUnbind()). Every class GET up to ready is recorded in the descriptor
 * set (design §5.3), so the clock table and the port map are a function of
 * the set alone. Also the binding's memory and log, which its other files
 * use (uac_bind.h).
 */

#include "binding/uac_bind.h"
#include "binding/uac_controls.h"
#include "common/cls_bits.h"
#include "common/cls_count.h"
#include "common/cls_memory.h"
#include "model/uac_error.h"
#include "model/uac_wire10.h"
#include "model/uac_wire20.h"
#include "quirks/uac_quirks.h"

#define UAC_FIRST_REQUEST_DELAY 4000   /* ms, once before the first request (behaviour §8) */
#define UAC_STRING_LENGTH       128    /* a string descriptor holds at most 126 characters */
#define UAC_LOG_LINE            128    /* the room a log line gets, NUL included: the rest is cut */

#define UAC_RETRIES_10 9    /* of a failed 1.0 request: ten attempts in all (behaviour §3) */

/* The versions this stage binds (design §3.1) */
static const struct UacVersion Versions[] =
{
    { .uv_Parse = uacParse20, .uv_Codec = &UacCodec20, .uv_Status = uacStatus20,
      .uv_Protocol = ADC_PROTOCOL_20, .uv_Retries = 0 },
    { .uv_Parse = uacParse10, .uv_Codec = &UacCodec10, .uv_Status = uacStatus10,
      .uv_Protocol = ADC_PROTOCOL_10, .uv_Retries = UAC_RETRIES_10,
      .uv_StatusBytes = sizeof(struct Adc1StatusWord) },
};

/* What the errors (model/uac_error.h) are called in the log, by -error. A
   code gate checks that every error has its row */
static const char *const ErrorNames[] =
{
    [UACERR_NONE] = "done",
    [-UACERR_NO_VERSION] = "no parser for its protocol",
    [-UACERR_NO_MEMORY] = "out of memory",
    [-UACERR_GATHER] = "its descriptors could not be read",
    [-UACERR_FAULT] = "its function is not usable",
    [-UACERR_NO_COMMAND] = "no such command",
    [-UACERR_DYING] = "it is going",
    [-UACERR_NOT_OPEN] = "no stream is open",
    [-UACERR_AHI] = "ahi.device could not be opened",
    [-UACERR_NO_PLAN] = "no alternate carries the mode at that rate",
    [-UACERR_CLOCK] = "the rate could not be set",
    [-UACERR_ALTERNATE] = "the alternate could not be selected",
    [-UACERR_ISO] = "the isochronous endpoint could not be started",
    [-UACERR_BUSY] = "the pair is open already",
    [-UACERR_NO_MODE] = "no such mode",
    [-UACERR_NOT_OWNER] = "the control is not the user's",
    [-UACERR_CONTROL] = "the device refused the control's request",
    [-UACERR_NO_ROW] = "no such control row",
    [-UACERR_NO_RECORD] = "no record half",
    [-UACERR_NO_STREAMS] = "it has no audio stream",
};

_Static_assert(CLS_COUNT(ErrorNames) == 1 - UACERR_LAST, "a name for every error");

/**
 * uacBindAlloc() - Allocate cleared memory through the system port.
 * @binding: the binding.
 * @size: the size.
 *
 * Return: the memory, or NULL.
 */
APTR uacBindAlloc(struct UacBinding *binding, ULONG size)
{
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;

    return ports->upo_System->usy_Alloc(ports->upo_SystemContext, size);
}

/**
 * uacBindFree() - Free memory through the system port.
 * @binding: the binding.
 * @memory: the memory, or NULL.
 *
 * Return: NULL, for the pointer that kept it.
 */
APTR uacBindFree(struct UacBinding *binding, APTR memory)
{
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;

    ports->upo_System->usy_Free(ports->upo_SystemContext, memory);
    return NULL;
}

/**
 * uacBindLog() - Log a line through the system port: the product string, or
 * the IDs without one, then the text and an optional name.
 * @binding: the binding.
 * @level: a UACLOG_* level.
 * @text: what happened.
 * @name: a name to add after it, or NULL.
 */
void uacBindLog(struct UacBinding *binding, enum UacLogLevel level, const char *text, const char *name)
{
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;
    const char *product = uacSetFindString(&binding->ub_Set, binding->ub_Set.uds_ProductString);
    char line[UAC_LOG_LINE];
    struct ClsStrBuf strbuf;

    clsStrBufBegin(&strbuf, line, sizeof(line));
    if(product)
    {
        clsStrBufText(&strbuf, product);
    }
    else
    {
        clsStrBufHex(&strbuf, binding->ub_Set.uds_Vendor, 4);
        clsStrBufChar(&strbuf, ':');
        clsStrBufHex(&strbuf, binding->ub_Set.uds_Product, 4);
    }
    clsStrBufText(&strbuf, ": ");
    clsStrBufText(&strbuf, text);
    clsStrBufText(&strbuf, name ? name : "");
    ports->upo_System->usy_Log(ports->upo_SystemContext, level, line);
}

/**
 * uacBindString() - Fetch a string into the set, unless it is there or 0.
 * @binding: the binding.
 * @index: the string descriptor index.
 */
static void uacBindString(struct UacBinding *binding, UacStringIndex index)
{
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;
    char text[UAC_STRING_LENGTH];

    if(index && !uacSetFindString(&binding->ub_Set, index) &&
       (ports->upo_Source->uso_String(ports->upo_SourceContext, index, text, sizeof(text)) >= 0))
    {
        uacSetAddString(&binding->ub_Set, &binding->ub_Store, index, text);
    }
}

/**
 * uacBindingVersion() - Find the version table entry of a protocol code.
 * @protocol: an AudioControl interface's bInterfaceProtocol.
 *
 * Return: the entry, or NULL when no version has that code.
 */
const struct UacVersion *uacBindingVersion(UBYTE protocol)
{
    for(ULONG i = 0; i < CLS_COUNT(Versions); i++)
    {
        if(Versions[i].uv_Protocol == protocol)
        {
            return &Versions[i];
        }
    }
    return NULL;
}

/**
 * uacBindingServes() - Tell whether the class has a version for a protocol
 * code: what the glue asks before it takes an AudioControl interface
 * offered to it.
 * @protocol: the interface's bInterfaceProtocol.
 *
 * Return: TRUE if a version serves it.
 */
BOOL uacBindingServes(UBYTE protocol)
{
    return uacBindingVersion(protocol) != NULL;
}

/**
 * uacBindVersion() - Pick the version table entry by the AudioControl
 * interface's protocol code (bind step 1).
 * @context: the binding.
 *
 * Return: 0, or UACERR_NO_VERSION.
 */
static LONG uacBindVersion(APTR context)
{
    struct UacBinding *binding = context;

    binding->ub_Version = uacBindingVersion(binding->ub_Request.ubr_Protocol);
    return binding->ub_Version ? 0 : UACERR_NO_VERSION;
}

/**
 * uacBindGather() - Gather the descriptor set from the source, and attach
 * the binding's store its strings and replies go into.
 * @context: the binding.
 *
 * Return: 0 or UACERR_GATHER.
 */
static LONG uacBindGather(APTR context)
{
    struct UacBinding *binding = context;
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;

    if(!ports->upo_Source->uso_Gather(ports->upo_SourceContext, &binding->ub_Set))
    {
        return UACERR_GATHER;
    }
    uacSetAttach(&binding->ub_Set, &binding->ub_Store);
    return 0;
}

/**
 * uacBindUngather() - Give the descriptor set back, its strings and replies
 * emptied.
 * @context: the binding.
 */
static void uacBindUngather(APTR context)
{
    struct UacBinding *binding = context;
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;

    binding->ub_Set.uds_StringCount = 0;
    binding->ub_Set.uds_ReplyCount = 0;
    ports->upo_Source->uso_Release(ports->upo_SourceContext, &binding->ub_Set);
}

/**
 * uacBindQuirks() - Make the quirk set: the table's entry for the device,
 * looked up by IDs and manufacturer string, with the settings' fixes on top
 * (design §14.3). The product string is fetched with it, for the log.
 * @context: the binding.
 *
 * Return: 0.
 */
static LONG uacBindQuirks(APTR context)
{
    struct UacBinding *binding = context;
    const struct UacDescSet *set = &binding->ub_Set;
    const struct UacDeviceSettings *settings = &binding->ub_Request.ubr_Settings;

    uacBindString(binding, set->uds_ManufacturerString);
    uacBindString(binding, set->uds_ProductString);
    uacQuirkLookup(set->uds_Vendor, set->uds_Product, uacSetFindString(set, set->uds_ManufacturerString),
                   &binding->ub_Quirks);
    uacQuirkForce(&binding->ub_Quirks, settings->usg_ForcedOn, settings->usg_ForcedOff, settings->usg_RequestPause,
                  settings->usg_InterfacePause);
    return 0;
}

/**
 * uacBindParse() - Parse the set into the model: count, allocate, fill.
 * @context: the binding.
 *
 * Return: 0, UACERR_NO_MEMORY, or for a function-level fault (design §4.3)
 * UACERR_FAULT, UACERR_NO_STREAMS for a function without a stream; after
 * either nothing is kept.
 */
static LONG uacBindParse(APTR context)
{
    struct UacBinding *binding = context;
    UacParser parse = binding->ub_Version->uv_Parse;
    ULONG size = parse(&binding->ub_Set, &binding->ub_Quirks, NULL, 0);

    binding->ub_Function = uacBindAlloc(binding, size);
    if(!binding->ub_Function)
    {
        return UACERR_NO_MEMORY;
    }
    parse(&binding->ub_Set, &binding->ub_Quirks, binding->ub_Function, size);
    enum UacFault fault = binding->ub_Function->uf_Fault;

    if(fault)
    {
        binding->ub_Function = uacBindFree(binding, binding->ub_Function);
        return (fault == UACF_NO_STREAMS) ? UACERR_NO_STREAMS : UACERR_FAULT;
    }
    return 0;
}

/**
 * uacBindUnparse() - Free the model.
 * @context: the binding.
 */
static void uacBindUnparse(APTR context)
{
    struct UacBinding *binding = context;

    binding->ub_Function = uacBindFree(binding, binding->ub_Function);
}

/**
 * uacBindEp0() - Set the EP0 policy from the quirk set and the version, and
 * the codec's context with it; wait before the first request if the quirk
 * set says so.
 * @context: the binding.
 *
 * Return: 0.
 */
static LONG uacBindEp0(APTR context)
{
    struct UacBinding *binding = context;
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;
    const struct UacQuirks *quirks = &binding->ub_Function->uf_Quirks;
    struct ClsEp0Policy policy = { quirks->uq_RequestPause, quirks->uq_InterfacePause,
                                   binding->ub_Version->uv_Retries, 0 };
    struct UacWire *wire = &binding->ub_Wire;

    clsEp0Init(&binding->ub_Ep0, ports->upo_Ep0, ports->upo_Ep0Context, &policy);
    wire->uwi_Ep0 = &binding->ub_Ep0;
    wire->uwi_Function = binding->ub_Function;
    wire->uwi_Set = &binding->ub_Set;
    wire->uwi_Store = &binding->ub_Store;
    wire->uwi_NoFinerStep = FALSE;
    if(quirks->uq_Bits & UACQ_FIRST_REQUEST_DELAY)
    {
        ports->upo_Ep0->ceo_Delay(ports->upo_Ep0Context, UAC_FIRST_REQUEST_DELAY);
    }
    return 0;
}

/**
 * uacBindStrings() - Fetch the strings the model names.
 * @context: the binding.
 *
 * Return: 0: a string that can't be had is left out (design §4.1).
 */
static LONG uacBindStrings(APTR context)
{
    struct UacBinding *binding = context;
    UBYTE wanted[CLS_BIT_BYTES(UAC_STRING_INDICES)] = { 0 };

    uacWantStrings(binding->ub_Function, wanted);
    for(ULONG index = 1; index < UAC_STRING_INDICES; index++)
    {
        if(clsBitTest(wanted, index))
        {
            uacBindString(binding, (UBYTE) index);
        }
    }
    return 0;
}

/**
 * uacBindClocks() - Build the clock table (design §6.1) and keep it packed:
 * it is built into memory sized for the worst case, with scratch for the
 * RANGE answers, and both are freed once it is copied into memory of its
 * exact size (uacClockPack()).
 * @context: the binding.
 *
 * Return: 0 or UACERR_NO_MEMORY.
 */
static LONG uacBindClocks(APTR context)
{
    struct UacBinding *binding = context;
    struct UacSubrange *subranges = uacBindAlloc(binding, UAC_MAX_SUBRANGES * sizeof(struct UacSubrange));
    struct UacClockTable *built = subranges ? uacBindAlloc(binding, uacClockSize(binding->ub_Function)) : NULL;

    if(built)
    {
        uacClockBuild(binding->ub_Function, binding->ub_Version->uv_Codec, &binding->ub_Wire,
                      binding->ub_Request.ubr_Settings.usg_Clock, subranges, built);
        binding->ub_Clocks = uacBindAlloc(binding, uacClockPackedSize(built));
    }
    if(binding->ub_Clocks)
    {
        uacClockPack(built, binding->ub_Clocks);
    }
    uacBindFree(binding, built);
    uacBindFree(binding, subranges);
    return binding->ub_Clocks ? 0 : UACERR_NO_MEMORY;
}

/**
 * uacBindUnclock() - Free the clock table.
 * @context: the binding.
 */
static void uacBindUnclock(APTR context)
{
    struct UacBinding *binding = context;

    binding->ub_Clocks = uacBindFree(binding, binding->ub_Clocks);
}

/**
 * uacBindMap() - Build the port map (design §7).
 * @context: the binding.
 *
 * Return: 0 or UACERR_NO_MEMORY.
 */
static LONG uacBindMap(APTR context)
{
    struct UacBinding *binding = context;
    UacUnitNumber unit = binding->ub_Request.ubr_Unit;
    ULONG size = uacPortMap(binding->ub_Function, binding->ub_Clocks, unit, NULL, 0);

    binding->ub_Map = uacBindAlloc(binding, size);
    if(!binding->ub_Map)
    {
        return UACERR_NO_MEMORY;
    }
    uacPortMap(binding->ub_Function, binding->ub_Clocks, unit, binding->ub_Map, size);
    return 0;
}

/**
 * uacBindUnmap() - Free the port map.
 * @context: the binding.
 */
static void uacBindUnmap(APTR context)
{
    struct UacBinding *binding = context;

    binding->ub_Map = uacBindFree(binding, binding->ub_Map);
}

/**
 * uacBindControls() - Build the control cache and read what binding needs
 * (design §12.1): the values and ranges of the rows AHI and the class own.
 * @context: the binding.
 *
 * The rows and the user's marks (ub_UserSet) are one allocation, cleared.
 *
 * Return: 0 or UACERR_NO_MEMORY.
 */
static LONG uacBindControls(APTR context)
{
    struct UacBinding *binding = context;
    const struct UacFunction *function = binding->ub_Function;
    ULONG rowsSize = uacControlRowsSize(function);
    ULONG marksSize = clsAlign(function->uf_ControlCount, CLS_BYTE_BITS) / CLS_BYTE_BITS;
    struct UacControlRow *rows = function->uf_ControlCount ? uacBindAlloc(binding, rowsSize + marksSize) : NULL;

    if(function->uf_ControlCount && !rows)
    {
        return UACERR_NO_MEMORY;
    }
    binding->ub_UserSet = rows ? (UBYTE *) rows + rowsSize : NULL;
    /* the version's codec puts each request on the binding's wire */
    uacControlInit(&binding->ub_Controls, function, binding->ub_Map->upm_Owners, rows, binding->ub_Version->uv_Codec,
                   &binding->ub_Wire);
    uacControlBind(&binding->ub_Controls);
    return 0;
}

/**
 * uacBindUncontrol() - Free the control cache's rows, and the user's marks
 * with them.
 * @context: the binding.
 */
static void uacBindUncontrol(APTR context)
{
    struct UacBinding *binding = context;

    binding->ub_Controls.ucc_Rows = uacBindFree(binding, binding->ub_Controls.ucc_Rows);
    binding->ub_Controls.ucc_Count = 0;
    binding->ub_UserSet = NULL;
}

/**
 * uacBindStatus() - Start the status listener, if the function has a status
 * endpoint (design §12.4).
 * @context: the binding.
 *
 * Return: 0: a listener that can't start is logged, and the binding goes on
 * without status messages.
 */
LONG uacBindStatus(APTR context)
{
    struct UacBinding *binding = context;
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;
    UacEndpointAddress endpoint = binding->ub_Function->uf_StatusEndpoint;

    if(endpoint && ports->upo_Status->cso_Start(ports->upo_StatusContext, endpoint))
    {
        uacBindLog(binding, UACLOG_WARNING, "no status messages: its interrupt endpoint could not be opened", NULL);
        return 0;
    }
    binding->ub_Listening = endpoint ? TRUE : FALSE;
    return 0;
}

/**
 * uacBindUnstatus() - Stop the status listener.
 * @context: the binding.
 */
void uacBindUnstatus(APTR context)
{
    struct UacBinding *binding = context;
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;

    if(binding->ub_Listening)
    {
        ports->upo_Status->cso_Stop(ports->upo_StatusContext);
        binding->ub_Listening = FALSE;
    }
}

/* Up to ready: a failure declines the binding */
static const struct ClsStep BindSteps[] =
{
    { "version", uacBindVersion, NULL },
    { "descriptor set", uacBindGather, uacBindUngather },
    { "quirk set", uacBindQuirks, NULL },
    { "model", uacBindParse, uacBindUnparse },
    { "EP0 policy", uacBindEp0, NULL },
    { "strings", uacBindStrings, NULL },
    { "clock table", uacBindClocks, uacBindUnclock },
    { "port map", uacBindMap, uacBindUnmap },
    { "controls", uacBindControls, uacBindUncontrol },
    { "stored values", uacBindValues, NULL },
    { "status listener", uacBindStatus, uacBindUnstatus },
};

/**
 * uacPublishAhi() - Open ahi.device for its mode database (publish step 1).
 * @context: the binding.
 *
 * Return: 0 or UACERR_AHI.
 */
static LONG uacPublishAhi(APTR context)
{
    struct UacBinding *binding = context;
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;

    return ports->upo_Ahi->uah_Open(ports->upo_AhiContext) ? 0 : UACERR_AHI;
}

/**
 * uacPublishUnahi() - Close ahi.device.
 * @context: the binding.
 */
static void uacPublishUnahi(APTR context)
{
    struct UacBinding *binding = context;
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;

    ports->upo_Ahi->uah_Close(ports->upo_AhiContext);
}

/**
 * uacModeFlags() - Give a mode's database flags (design §11.2): what the
 * mode's kind mixes (stereo, HiFi, 7.1), and what its pair does (plays,
 * records). The AHI port turns them into the AHIDB_* tags.
 * @mode: the mode.
 * @pair: its pair.
 *
 * Return: the UACMF_* flags.
 */
static UBYTE uacModeFlags(const struct UacMode *mode, const struct UacPair *pair)
{
    static const UBYTE KindFlags[] =
    {
        [UACM_MONO] = 0,
        [UACM_MONO_HIFI] = UACMF_HIFI,
        [UACM_STEREO] = UACMF_STEREO,
        [UACM_STEREO_HIFI] = UACMF_STEREO | UACMF_HIFI,
        [UACM_SURROUND] = UACMF_STEREO | UACMF_HIFI | UACMF_MULTICHANNEL,
        [UACM_RECORD] = UACMF_STEREO,                   /* AHI records in stereo */
    };

    _Static_assert(CLS_COUNT(KindFlags) == UACM_KINDS, "flags for every mode kind");
    return (UBYTE) (KindFlags[mode->umd_Kind] | (pair->upr_Playback ? UACMF_PLAY : 0) |
                    (pair->upr_Record ? UACMF_RECORD : 0));
}

/**
 * uacPublishModes() - Add every mode of the port map to AHI's database.
 * @context: the binding.
 *
 * Return: 0: a mode AHI refuses ends the list there, and is logged.
 */
static LONG uacPublishModes(APTR context)
{
    struct UacBinding *binding = context;
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;
    const struct UacPortMap *map = binding->ub_Map;

    for(ULONG i = 0; i < map->upm_ModeCount; i++)
    {
        const struct UacMode *mode = &map->upm_Modes[i];
        char name[UAC_MODE_NAME];

        uacModeName(binding->ub_Function, map, mode, name, sizeof(name));
        struct UacModeEntry entry = { .ume_Name = name, .ume_AudioID = mode->umd_AudioID,
                                      .ume_Flags = uacModeFlags(mode, &map->upm_Pairs[mode->umd_Pair]) };

        if(!ports->upo_Ahi->uah_AddMode(ports->upo_AhiContext, &entry))
        {
            uacBindLog(binding, UACLOG_WARNING, "AHI refused the mode ", name);
            break;
        }
        binding->ub_ModesAdded++;
    }
    return 0;
}

/**
 * uacPublishUnmodes() - Remove the modes added from AHI's database.
 * @context: the binding.
 */
static void uacPublishUnmodes(APTR context)
{
    struct UacBinding *binding = context;
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;

    while(binding->ub_ModesAdded)
    {
        const struct UacMode *mode = &binding->ub_Map->upm_Modes[--binding->ub_ModesAdded];

        ports->upo_Ahi->uah_RemoveMode(ports->upo_AhiContext, mode->umd_AudioID);
    }
}

/* After ready: a failure leaves the binding without modes */
static const struct ClsStep PublishSteps[] =
{
    { "ahi.device", uacPublishAhi, uacPublishUnahi },
    { "modes", uacPublishModes, uacPublishUnmodes },
};

/**
 * uacBindFailed() - Log a failed step: as an error, or for a function
 * without a stream as information, since that is every MIDI device's
 * AudioControl interface and nothing is wrong with it.
 * @binding: the binding.
 * @outcome: what the failure means, ending in a space.
 * @steps: the table.
 * @failed: the failed step's index.
 * @error: its error.
 */
static void uacBindFailed(struct UacBinding *binding, const char *outcome, const struct ClsStep *steps, ULONG failed,
                          LONG error)
{
    char line[UAC_LOG_LINE];
    struct ClsStrBuf strbuf;

    clsStrBufBegin(&strbuf, line, sizeof(line));
    clsStrBufText(&strbuf, steps[failed].cs_Name);
    clsStrBufText(&strbuf, ": ");
    clsStrBufText(&strbuf, ErrorNames[-error]);
    uacBindLog(binding, (error == UACERR_NO_STREAMS) ? UACLOG_INFO : UACLOG_ERROR, outcome, line);
}

/**
 * uacBindServices() - Give the stream service what it runs on, at ready.
 * @binding: the binding, bound.
 */
static void uacBindServices(struct UacBinding *binding)
{
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;
    struct UacStreamServices services =
    {
        .usv_Clock = { .ucc_Function = binding->ub_Function, .ucc_Codec = binding->ub_Version->uv_Codec,
                       .ucc_Context = &binding->ub_Wire, .ucc_Ep0 = &binding->ub_Ep0 },
        .usv_Iso = ports->upo_Iso, .usv_IsoContext = ports->upo_IsoContext, .usv_System = ports->upo_System,
        .usv_SystemContext = ports->upo_SystemContext, .usv_Clocks = binding->ub_Clocks,
    };

    binding->ub_Services = services;
}

/**
 * uacBindStreamPeriods() - Tell the device port the service interval of
 * each of a stream's synch endpoints that has a shift (uacBindPeriods()).
 * @binding: the binding, bound.
 * @stream: the stream.
 */
static void uacBindStreamPeriods(struct UacBinding *binding, const struct UacStreamIf *stream)
{
    const struct UacPorts *ports = &binding->ub_Request.ubr_Ports;

    for(ULONG i = 0; i < stream->usi_AltCount; i++)
    {
        const struct UacAlt *alt = &binding->ub_Function->uf_Alts[stream->usi_FirstAlt + i];
        const struct UacEndpoint *synch = &alt->ua_Feedback;

        if(synch->uep_Address && synch->uep_IntervalShift)
        {
            ports->upo_Iso->uio_Period(ports->upo_IsoContext, stream->usi_Interface, alt->ua_Number,
                                       synch->uep_Address, synch->uep_IntervalShift);
        }
    }
}

/**
 * uacBindPeriods() - Tell the device port the service interval of every
 * synch endpoint that has another than its bInterval gives (behaviour §6),
 * before an open selects its alternate. At full speed bInterval gives one
 * frame (uacFillEndpoint()), so a shift there is the one a 1.0 synch
 * endpoint's bRefresh gave.
 * @binding: the binding, bound.
 */
static void uacBindPeriods(struct UacBinding *binding)
{
    const struct UacFunction *function = binding->ub_Function;

    if(function->uf_Speed > UACS_FULL)
    {
        return;
    }
    for(ULONG i = 0; i < function->uf_StreamCount; i++)
    {
        uacBindStreamPeriods(binding, &function->uf_Streams[i]);
    }
}

/**
 * uacBind() - Bind up to ready (design §10.4, steps 1 to 4, then 5). Up to
 * ready every class GET is recorded in the set; after it, none is.
 * @binding: the binding, set up by uacBindingInit().
 *
 * Return: 0, or the failed step's error: the steps done are undone, and the
 * binding is gone.
 */
LONG uacBind(struct UacBinding *binding)
{
    LONG error = clsStepsRun(BindSteps, CLS_COUNT(BindSteps), binding, &binding->ub_BindDone);

    if(error)
    {
        uacBindFailed(binding, "not bound, step ", BindSteps, binding->ub_BindDone, error);
        binding->ub_BindDone = 0;
        uacBindingEvent(binding, UACBE_FAIL);
        return error;
    }
    binding->ub_Wire.uwi_Set = NULL;
    uacBindServices(binding);
    uacBindPeriods(binding);
    uacBindingEvent(binding, UACBE_READY);
    return 0;
}

/**
 * uacPublish() - Publish a ready binding's modes (design §10.4, step 6).
 * @binding: the binding.
 *
 * A failure is logged and leaves the binding without modes; its dump still
 * serves.
 */
void uacPublish(struct UacBinding *binding)
{
    LONG error = clsStepsRun(PublishSteps, CLS_COUNT(PublishSteps), binding, &binding->ub_PublishDone);

    if(error)
    {
        uacBindFailed(binding, "bound without AHI modes, step ", PublishSteps, binding->ub_PublishDone, error);
        binding->ub_PublishDone = 0;
    }
}

/**
 * uacUnbind() - Undo what bind and publish did, last first, so the modes
 * leave AHI's database before their objects go (the release's end).
 * @binding: the binding, dying, its device let go.
 */
void uacUnbind(struct UacBinding *binding)
{
    clsStepsUndo(PublishSteps, binding->ub_PublishDone, binding);
    clsStepsUndo(BindSteps, binding->ub_BindDone, binding);
    binding->ub_PublishDone = 0;
    binding->ub_BindDone = 0;
}
