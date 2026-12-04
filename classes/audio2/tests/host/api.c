/*
 * The entry points Python calls through ctypes (test-strategy §4). Each takes
 * and returns plain bytes and text; a negative return is a failure, with its
 * description in the output buffer.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "common/cls_bits.h"
#include "common/cls_count.h"
#include "model/uac_error.h"
#include "binding/uac_apply.h"
#include "portmap/uac_attr.h"
#include "clock/uac_clock.h"
#include "diag/uac_diag.h"
#include "model/uac_graph.h"
#include "model/uac_kinds.h"
#include "model/uac_names.h"
#include "front/uac_parse.h"
#include "stream/uac_plan.h"
#include "portmap/uac_portmap.h"
#include "quirks/uac_quirks.h"
#include "model/uac_wire.h"

#define HOST_SET_PROTOCOL (-1L)  /* a bind's protocol: the one the set's AudioControl interface has */

/**
 * hostError() - Put a failure's description into an output buffer.
 * @out: the buffer.
 * @size: its size.
 * @message: the description.
 *
 * Return: -1.
 */
static int hostError(char *out, int size, const char *message)
{
    if(size > 0)
    {
        snprintf(out, (size_t) size, "%s", message);
    }
    return -1;
}

/**
 * uac_host_set_text() - Read a descriptor-set text and write it out again.
 * @text: the text.
 * @length: its length.
 * @out: where the text written goes.
 * @size: the size of @out.
 *
 * Return: the length of the whole text written (it is cut at @size), or -1
 * with the reader's complaint in @out.
 */
int uac_host_set_text(const char *text, int length, char *out, int size)
{
    char error[128];
    struct HostSet *set = hostSetRead(text, (ULONG) length, error, sizeof(error));

    if(!set)
    {
        return hostError(out, size, error);
    }
    struct ClsStrBuf strbuf;

    clsStrBufBegin(&strbuf, out, (ULONG) size);
    uacDiagSet(&strbuf, &set->hs_Set);
    hostSetFree(set);
    return (int) strbuf.csb_Needed;
}

/* The store the set tests fill through uac_host_store_*(), attached afresh by each */
static struct UacSetStore HostStore;
static struct UacDescSet HostStoreSet;

/* What uac_host_store_counts() fills, in this order */
enum HostStoreCount
{
    HOSTSC_STRINGS,
    HOSTSC_REPLIES,
    HOSTSC_TEXT_USED,
    HOSTSC_DATA_USED,
    HOSTSC_LOST,
    HOSTSC_COUNT
};

/**
 * uac_host_store_attach() - Attach the test store to its set, as a binding
 * does after the gather.
 */
void uac_host_store_attach(void)
{
    uacSetAttach(&HostStoreSet, &HostStore);
}

/**
 * uac_host_store_add_string() - Add a string to the test store.
 * @index: the string descriptor index.
 * @text: the text.
 *
 * Return: 1 if it was added, 0 if not.
 */
int uac_host_store_add_string(int index, const char *text)
{
    return uacSetAddString(&HostStoreSet, &HostStore, (UBYTE) index, text) ? 1 : 0;
}

/**
 * uac_host_store_add_reply() - Record a reply in the test store.
 * @request: the bRequest.
 * @value: the wValue.
 * @index: the wIndex.
 * @data: the answer; never NULL.
 * @length: its length.
 * @error: 0, or the error that came instead.
 *
 * Return: 1 if it was recorded, 0 if not.
 */
int uac_host_store_add_reply(int request, int value, int index, const unsigned char *data, int length, int error)
{
    struct UacReply reply = { data, error, (UWORD) value, (UWORD) index, (UWORD) length, (UBYTE) request };

    return uacSetAddReply(&HostStoreSet, &HostStore, &reply) ? 1 : 0;
}

/**
 * uac_host_store_string() - Look a string up in the test store.
 * @index: the string descriptor index.
 *
 * Return: the text, or NULL.
 */
const char *uac_host_store_string(int index)
{
    return uacSetFindString(&HostStoreSet, (UBYTE) index);
}

/**
 * uac_host_store_reply() - Look a reply up in the test store.
 * @request: the bRequest.
 * @value: the wValue.
 * @index: the wIndex.
 * @out: where its bytes go.
 * @size: the size of @out.
 * @facts: set to its length and error, in that order.
 *
 * Return: the reply's place in the order recorded, or -1 if none was.
 */
int uac_host_store_reply(int request, int value, int index, unsigned char *out, int size, int *facts)
{
    const struct UacReply *reply = uacSetFindReply(&HostStoreSet, (UBYTE) request, (UWORD) value, (UWORD) index);

    if(!reply)
    {
        return -1;
    }
    facts[0] = reply->urp_Length;
    facts[1] = reply->urp_Error;
    memcpy(out, reply->urp_Data, (reply->urp_Length < size) ? reply->urp_Length : (size_t) size);
    return (int) (reply - HostStoreSet.uds_Replies);
}

/**
 * uac_host_store_counts() - Read the test store's counts.
 * @counts: HOSTSC_COUNT entries, filled in the order of enum HostStoreCount.
 */
void uac_host_store_counts(int *counts)
{
    counts[HOSTSC_STRINGS] = HostStoreSet.uds_StringCount;
    counts[HOSTSC_REPLIES] = HostStoreSet.uds_ReplyCount;
    counts[HOSTSC_TEXT_USED] = (int) HostStore.uss_TextUsed;
    counts[HOSTSC_DATA_USED] = (int) HostStore.uss_DataUsed;
    counts[HOSTSC_LOST] = (int) HostStore.uss_Lost;
}

/**
 * uac_host_quirks() - Look a device up in the quirk table, force bits on top,
 * and write the dump's quirk items.
 * @vendor: idVendor.
 * @product: idProduct.
 * @manufacturer: the manufacturer string, or NULL.
 * @forcedOn: bits the settings force on.
 * @forcedOff: bits the settings force off.
 * @requestPause: the settings' request pause, or UACQ_PAUSE_BUILT_IN.
 * @interfacePause: the settings' SET_INTERFACE pause, or UACQ_PAUSE_BUILT_IN.
 * @out: where the text goes.
 * @size: the size of @out.
 *
 * Return: the length of the text.
 */
int uac_host_quirks(int vendor, int product, const char *manufacturer, unsigned forcedOn, unsigned forcedOff,
                    int requestPause, int interfacePause, char *out, int size)
{
    struct UacQuirks quirks;
    struct ClsStrBuf strbuf;

    uacQuirkLookup((UWORD) vendor, (UWORD) product, manufacturer, &quirks);
    uacQuirkForce(&quirks, forcedOn, forcedOff, (UBYTE) requestPause, (UBYTE) interfacePause);
    clsStrBufBegin(&strbuf, out, (ULONG) size);
    uacDiagQuirks(&strbuf, &quirks);
    return (int) strbuf.csb_Needed;
}

/**
 * uac_host_quirk_table() - List the quirk table's rows, one per line:
 * vendor, product (10000 for a vendor row), bits and the manufacturer prefix.
 * @out: where the text goes.
 * @size: the size of @out.
 *
 * Return: the length of the text.
 */
int uac_host_quirk_table(char *out, int size)
{
    struct ClsStrBuf strbuf;

    clsStrBufBegin(&strbuf, out, (ULONG) size);
    for(ULONG i = 0; i < UacQuirkTableSize; i++)
    {
        const struct UacQuirkEntry *entry = &UacQuirkTable[i];

        clsStrBufHex(&strbuf, entry->uqe_Vendor, 4);
        clsStrBufChar(&strbuf, ' ');
        clsStrBufHex(&strbuf, entry->uqe_Product, 4);
        clsStrBufChar(&strbuf, ' ');
        clsStrBufHex(&strbuf, entry->uqe_Bits, 8);
        clsStrBufChar(&strbuf, ' ');
        clsStrBufText(&strbuf, entry->uqe_Manufacturer ? entry->uqe_Manufacturer : "");
        clsStrBufChar(&strbuf, '\n');
    }
    return (int) strbuf.csb_Needed;
}

/* The fixes the device settings force at bind (design §14.3), set by
   uac_host_force() for the parses that follow */
static ULONG HostForcedOn;
static ULONG HostForcedOff;

/**
 * uac_host_force() - Force quirk bits on and off for the parses that follow,
 * as a device's settings do at bind.
 * @on: bits forced on.
 * @off: bits forced off.
 */
void uac_host_force(unsigned on, unsigned off)
{
    HostForcedOn = on;
    HostForcedOff = off;
}

/* The clock-source setting (design §14.1), set by uac_host_clock() for the
   binds that follow */
static struct UacClockSetting HostClock[UAC_CLOCK_SETTINGS];

/**
 * uac_host_clock() - Give the binds that follow a clock-source setting, as a
 * device's settings do.
 * @lines: one "<selector> <source>" per line, decimal; NULL or "" for none.
 *
 * Return: the choices taken, or -1 for a line that doesn't read or one too
 * many (and then none are kept).
 */
int uac_host_clock(const char *lines)
{
    unsigned selector = 0;
    unsigned source = 0;
    int count = 0;

    memset(HostClock, 0, sizeof(HostClock));
    for(const char *line = lines; line && *line; line = strchr(line, '\n') ? strchr(line, '\n') + 1 : NULL)
    {
        if((count >= UAC_CLOCK_SETTINGS) || (sscanf(line, "%u %u", &selector, &source) != 2))
        {
            memset(HostClock, 0, sizeof(HostClock));
            return -1;
        }
        HostClock[count].ucs_Selector = (UBYTE) selector;
        HostClock[count++].ucs_Source = (UBYTE) source;
    }
    return count;
}

#define HOST_STORED_VALUES UAC_STORED_VALUES   /* the stored control values uac_host_values() takes */
#define HOST_VALUE_LINE 64           /* a stored value's line: "<entity> <kind> <channel> <value> [<band>]" */
#define HOST_SUBRANGES 16            /* the subranges a codec script's range takes */

/* The control values the user stored (design §14.5), set by uac_host_values()
   for the binds that follow */
static struct UacValue HostValues[HOST_STORED_VALUES];
static UWORD HostValueCount;

/**
 * uac_host_values() - Give the binds that follow stored control values, as
 * the settings store gives the glue a device's chunk UA2V.
 * @lines: one "<entity> <kind> <channel> <value>" per line, decimal; NULL
 *         or "" for none.
 *
 * Return: the values taken, or -1 for a line that doesn't read or one too
 * many (and then none are kept).
 */
int uac_host_values(const char *lines)
{
    unsigned entity = 0;
    unsigned kind = 0;
    unsigned channel = 0;
    long value = 0;
    unsigned band = 0;

    char line[HOST_VALUE_LINE];

    HostValueCount = 0;
    for(const char *rest = lines; rest && *rest; rest = strchr(rest, '\n') ? strchr(rest, '\n') + 1 : NULL)
    {
        /* the line alone: the optional band must not be read from the next line */
        snprintf(line, sizeof(line), "%.*s", (int) strcspn(rest, "\n"), rest);
        int read = sscanf(line, "%u %u %u %ld %u", &entity, &kind, &channel, &value, &band);

        if((HostValueCount >= HOST_STORED_VALUES) || (read < 4))
        {
            HostValueCount = 0;
            return -1;
        }
        struct UacValue stored = { .uvr_Value = (LONG) value, .uvr_Channel = (UWORD) channel,
                                   .uvr_Entity = (UBYTE) entity, .uvr_Kind = (UBYTE) kind,
                                   .uvr_Band = (UBYTE) ((read == 5) ? band : 0) };

        HostValues[HostValueCount++] = stored;
    }
    return HostValueCount;
}

/**
 * hostVersion() - Give the binding's version table row for a set: the one
 * of its AudioControl interface's protocol, as a bind picks it.
 * @set: the descriptor set.
 *
 * Return: the row; 2.0's for a set whose protocol no version serves, so
 * that its model can still be read.
 */
static const struct UacVersion *hostVersion(const struct UacDescSet *set)
{
    const struct UacVersion *version = uacBindingVersion(hostSetProtocol(set));

    return version ? version : uacBindingVersion(ADC_PROTOCOL_20);
}

/**
 * hostParse() - Look a set's device up in the quirk table and parse it by
 * the version its AudioControl interface names, as bind steps 3 and 4 do:
 * for a function the bind declines, whose model the parser's tests still
 * read.
 * @set: the descriptor set.
 *
 * Return: the model, to be freed with free(), or NULL if out of memory.
 */
static struct UacFunction *hostParse(const struct UacDescSet *set)
{
    struct UacQuirks quirks;

    uacQuirkLookup(set->uds_Vendor, set->uds_Product, uacSetFindString(set, set->uds_ManufacturerString), &quirks);
    uacQuirkForce(&quirks, HostForcedOn, HostForcedOff, UACQ_PAUSE_BUILT_IN, UACQ_PAUSE_BUILT_IN);
    UacParser parse = hostVersion(set)->uv_Parse;
    ULONG size = parse(set, &quirks, NULL, 0);
    struct UacFunction *function = malloc(size);

    if(function)
    {
        parse(set, &quirks, function, size);
    }
    return function;
}

/**
 * hostMessages() - Serve status messages, as the binding task does when the
 * listener's transfers come back.
 * @binding: the binding, ready.
 * @messages: one message per line, "m" and its bytes in hex ("m" alone: an
 *            empty transfer); NULL for none.
 */
static void hostMessages(struct UacBinding *binding, const char *messages)
{
    for(const char *line = messages; line && (*line == 'm'); line = strchr(line, '\n') ? strchr(line, '\n') + 1 : NULL)
    {
        UBYTE message[CLS_STATUS_ROOM];
        ULONG length = 0;
        unsigned byte = 0;
        int used = 0;

        for(const char *at = line + 1; (length < sizeof(message)) && (*at == ' ') &&
            (sscanf(at, "%x%n", &byte, &used) == 1); at += used)
        {
            message[length++] = (UBYTE) byte;
        }
        uacBindingStatus(binding, message, length);
    }
}

/* A set bound in a host world, as the binding task binds it */
struct HostBound
{
    struct HostWorld *hb_World;
    struct UacBinding hb_Binding;
    LONG hb_Error;               /* the bind's */
};

/* What a bind is to meet in its world (uac_host_bind) */
struct HostBindOptions
{
    const char *hbo_Scenario;
    const char *hbo_Messages;    /* status messages, one per line in hex, served after publishing */
    ULONG hbo_FailAllocation;
    ULONG hbo_ModeLimit;
    UBYTE hbo_Unit;
    LONG hbo_Protocol;           /* the protocol the glue gives; HOST_SET_PROTOCOL: the set's */
    BOOL hbo_FailAhi;
    BOOL hbo_FailStatus;         /* the status listener fails to start */
};

/**
 * hostBindOpen() - Read a set's text into a world and bind it there: bind,
 * then publish if that worked.
 * @text: the set's text.
 * @length: its length.
 * @options: the scenario and the faults to meet, or NULL for none.
 * @out: where a complaint goes.
 * @size: the size of @out.
 * @bound: the world and binding, to be closed with hostBindClose().
 *
 * Return: 0 (the bind's own result is in @bound), or -1 with the complaint
 * in @out when the text or scenario doesn't read.
 */
static int hostBindOpen(const char *text, int length, const struct HostBindOptions *options, char *out, int size,
                        struct HostBound *bound)
{
    static const struct HostBindOptions None = { NULL, NULL, 0, HOST_MODES, 0, HOST_SET_PROTOCOL, FALSE, FALSE };
    char error[128];
    struct UacBindRequest request;

    options = options ? options : &None;
    memset(bound, 0, sizeof(*bound));
    bound->hb_World = hostWorldOpen(text, (ULONG) length, options->hbo_Scenario, error, sizeof(error));
    if(!bound->hb_World)
    {
        return hostError(out, size, error);
    }
    bound->hb_World->hw_FailAllocation = options->hbo_FailAllocation;
    bound->hb_World->hw_ModeLimit = options->hbo_ModeLimit;
    bound->hb_World->hw_FailAhi = options->hbo_FailAhi;
    bound->hb_World->hw_FailStatus = options->hbo_FailStatus;
    hostWorldRequest(bound->hb_World, HostForcedOn, HostForcedOff, options->hbo_Unit, &request);
    if(options->hbo_Protocol != HOST_SET_PROTOCOL)
    {
        request.ubr_Protocol = (UBYTE) options->hbo_Protocol;
    }
    request.ubr_Values = HostValues;
    request.ubr_ValueCount = HostValueCount;
    memcpy(request.ubr_Settings.usg_Clock, HostClock, sizeof(HostClock));
    uacBindingInit(&bound->hb_Binding, &request);
    bound->hb_Error = uacBind(&bound->hb_Binding);
    if(!bound->hb_Error)
    {
        uacPublish(&bound->hb_Binding);
        hostMessages(&bound->hb_Binding, options->hbo_Messages);
    }
    return 0;
}

/**
 * hostBindRelease() - Release a bound binding, as usbReleaseInterfaceBinding
 * and the task's exit do; one a script began releasing is ended.
 * @bound: the world and binding.
 */
static void hostBindRelease(struct HostBound *bound)
{
    if(bound->hb_Binding.ub_State == UACB_READY)
    {
        uacBindingEvent(&bound->hb_Binding, UACBE_RELEASE);
    }
    if(bound->hb_Binding.ub_State == UACB_DYING)
    {
        uacRelease(&bound->hb_Binding);
    }
}

/**
 * hostBindClose() - Release the binding and free the world.
 * @bound: the world and binding.
 */
static void hostBindClose(struct HostBound *bound)
{
    hostBindRelease(bound);
    hostWorldClose(bound->hb_World);
}

/**
 * hostBindRefused() - Fail an entry point whose set did not bind.
 * @bound: the world and binding.
 * @out: where the binding's log goes.
 * @size: the size of @out.
 *
 * Return: -1, or 0 if the set bound.
 */
static int hostBindRefused(struct HostBound *bound, char *out, int size)
{
    if(!bound->hb_Error)
    {
        return 0;
    }
    hostError(out, size, bound->hb_World->hw_LogText);
    hostBindClose(bound);
    return -1;
}

/**
 * hostDumpDeclined() - Write the model of a function the bind declined for
 * its fault: the parser's sections, without clocks, port map or states.
 * @strbuf: the string buffer.
 * @set: the descriptor set.
 */
static void hostDumpDeclined(struct ClsStrBuf *strbuf, const struct UacDescSet *set)
{
    struct UacFunction *function = hostParse(set);

    if(function)
    {
        uacDiagDump(strbuf, function, NULL, NULL, NULL);
    }
    free(function);
}

/**
 * hostDump() - Write a bound binding's dump through its command, or the
 * model of a function declined for its fault, after what the string buffer holds.
 * @bound: the world and binding.
 * @flags: UACDUMPF_* flags.
 * @strbuf: the string buffer.
 */
static void hostDump(struct HostBound *bound, int flags, struct ClsStrBuf *strbuf)
{
    ULONG used = (strbuf->csb_Needed < strbuf->csb_Size) ? strbuf->csb_Needed : strbuf->csb_Size;
    struct UacCommand command = { UACCMD_DUMP, 0, { { strbuf->csb_Buffer + used, strbuf->csb_Size - used,
                                                      (ULONG) flags } } };

    if(bound->hb_Error)
    {
        hostDumpDeclined(strbuf, &bound->hb_World->hw_Set->hs_Set);
        return;
    }
    strbuf->csb_Needed += (ULONG) uacBindingCommand(&bound->hb_Binding, &command);
}

/**
 * hostBindLoad() - Bind a set's text, for an entry point that needs the
 * binding.
 * @text: the set's text.
 * @length: its length.
 * @out: where a complaint goes.
 * @size: the size of @out.
 * @bound: the world and binding, to be closed with hostBindClose().
 *
 * Return: 0, or -1 with the complaint in @out and nothing left to close.
 */
static int hostBindLoad(const char *text, int length, char *out, int size, struct HostBound *bound)
{
    if(hostBindOpen(text, length, NULL, out, size, bound))
    {
        hostBindClose(bound);
        return -1;
    }
    return hostBindRefused(bound, out, size);
}

/**
 * uac_host_dump() - Bind a descriptor-set text on the simulated device and
 * write the binding's dump; for a function declined for its fault, or of a
 * version the bind has no row for yet, its model's.
 * @text: the set's text.
 * @length: its length.
 * @flags: UACDUMPF_* flags.
 * @out: where the dump goes.
 * @size: the size of @out.
 *
 * Return: the length of the whole dump (it is cut at @size), or -1 with the
 * complaint in @out: the text doesn't read, or the bind failed for another
 * reason (the binding's log).
 */
int uac_host_dump(const char *text, int length, int flags, char *out, int size)
{
    struct HostBound bound;
    struct ClsStrBuf strbuf;

    if(hostBindOpen(text, length, NULL, out, size, &bound))
    {
        hostBindClose(&bound);
        return -1;
    }
    BOOL declined = (bound.hb_Error == UACERR_FAULT) || (bound.hb_Error == UACERR_NO_STREAMS) ||
                    (bound.hb_Error == UACERR_NO_VERSION);

    if(!declined && hostBindRefused(&bound, out, size))
    {
        return -1;
    }
    clsStrBufBegin(&strbuf, out, (ULONG) size);
    hostDump(&bound, flags, &strbuf);
    hostBindClose(&bound);
    return (int) strbuf.csb_Needed;
}

/**
 * hostSection() - Start a section of the bind report.
 * @strbuf: the string buffer.
 * @name: its name.
 */
static void hostSection(struct ClsStrBuf *strbuf, const char *name)
{
    clsStrBufText(strbuf, "== ");
    clsStrBufText(strbuf, name);
    clsStrBufChar(strbuf, '\n');
}

/**
 * hostEp0Operation() - Run one line of an EP0 script through the policy.
 * @ep0: the policy.
 * @line: "get|set <bmRequestType> <bRequest> <wValue> <wIndex> <wLength>
 *        [<CLS_EP0F_* flags>]" or "interface <number> <alternate>", numbers
 *        in hex.
 * @strbuf: where "<result> <actual>" goes.
 *
 * Return: 0, or -1 for a line that doesn't read.
 */
static int hostEp0Operation(struct ClsEp0 *ep0, const char *line, struct ClsStrBuf *strbuf)
{
    unsigned type = 0;
    unsigned request = 0;
    unsigned value = 0;
    unsigned index = 0;
    unsigned length = 0;
    unsigned flags = 0;
    UBYTE data[HOST_RULE_BYTES] = { 0 };
    ULONG actual = 0;
    char text[32];
    LONG error;

    if(sscanf(line, "interface %x %x", &index, &value) == 2)
    {
        error = clsEp0SetAlternate(ep0, (UBYTE) index, (UBYTE) value);
    }
    else if((sscanf(line, "%*s %x %x %x %x %x %x", &type, &request, &value, &index, &length, &flags) >= 5) &&
            (length <= sizeof(data)))
    {
        struct ClsSetup setup = { (UWORD) value, (UWORD) index, (UWORD) length, (UBYTE) type, (UBYTE) request };

        error = clsEp0RequestBy(ep0, &setup, data, &actual, flags);
    }
    else
    {
        return -1;
    }
    snprintf(text, sizeof(text), "%ld %lu\n", (long) error, (unsigned long) actual);
    clsStrBufText(strbuf, text);
    return 0;
}

/**
 * uac_host_ep0() - Run a script of requests through the EP0 policy on the
 * simulated device (design §5.1).
 * @text: a descriptor set's text, for the device's replies.
 * @length: its length.
 * @scenario: the device's rules, or NULL.
 * @requestPause: the policy's pause after each request, ms.
 * @interfacePause: its pause after each SET_INTERFACE, ms.
 * @retries: its retries of a failed request.
 * @script: one operation per line (hostEp0Operation()).
 * @out: "== results", "== requests" and "== counters" sections.
 * @size: the size of @out.
 *
 * Return: the length of the report, or -1 with the complaint in @out.
 */
int uac_host_ep0(const char *text, int length, const char *scenario, int requestPause, int interfacePause,
                 int retries, const char *script, char *out, int size)
{
    char error[128];
    struct HostWorld *world = hostWorldOpen(text, (ULONG) length, scenario, error, sizeof(error));
    struct ClsEp0Policy policy = { (UWORD) requestPause, (UWORD) interfacePause, (UBYTE) retries, 0 };
    struct ClsEp0 ep0;
    struct ClsStrBuf strbuf;

    if(!world)
    {
        return hostError(out, size, error);
    }
    clsEp0Init(&ep0, &HostDeviceOps, world, &policy);
    clsStrBufBegin(&strbuf, out, (ULONG) size);
    hostSection(&strbuf, "results");
    for(const char *line = script; line && *line; line = strchr(line, '\n') ? strchr(line, '\n') + 1 : NULL)
    {
        if(hostEp0Operation(&ep0, line, &strbuf))
        {
            hostWorldClose(world);
            return hostError(out, size, "an EP0 script line does not read");
        }
    }
    hostSection(&strbuf, "requests");
    clsStrBufText(&strbuf, world->hw_Device.hd_LogText);
    hostSection(&strbuf, "counters");
    struct UacStatusCounters none = { 0 };
    struct UacControlCounters noControls = { 0, 0, 0 };
    struct UacDiagStates states = { "-", &ep0.ce_Counters, &none, &noControls, 0, 0, 0, 0, 0, 0 };

    uacDiagStates(&strbuf, &states);
    hostWorldClose(world);
    return (int) strbuf.csb_Needed;
}

/**
 * hostScriptBound() - Bind a set on the simulated device for a script, with
 * the scenario's rules and the default options.
 * @text: the set's text.
 * @length: its length.
 * @scenario: the device's rules, or NULL.
 * @out: the complaint, when the bind fails.
 * @size: the size of @out.
 * @bound: the bound world; closed again when the bind fails.
 *
 * Return: 0, or -1 with the complaint in @out.
 */
static int hostScriptBound(const char *text, int length, const char *scenario, char *out, int size,
                           struct HostBound *bound)
{
    struct HostBindOptions options = { scenario, NULL, 0, HOST_MODES, 0, HOST_SET_PROTOCOL, FALSE, FALSE };

    if(hostBindOpen(text, length, &options, out, size, bound) || hostBindRefused(bound, out, size))
    {
        hostBindClose(bound);
        return -1;
    }
    return 0;
}

/**
 * hostCodecBands() - Read a graphic equalizer's bands, or write some of them,
 * through the codec, and write the result.
 * @codec: the codec.
 * @wire: its context.
 * @op: "bands" (uco_GetBands) or "setbands" (uco_SetBands).
 * @address: the equalizer.
 * @bands: "setbands": the bands to write, bit n for band
 *         UAC_EQ_FIRST_BAND + n.
 * @value: "setbands": the value each of them is given.
 * @strbuf: where "<error> <bands present>" goes, for "bands" then each
 *          present band's value; for "setbands" "<error> 0".
 */
static void hostCodecBands(const struct UacCodec *codec, struct UacWire *wire, const char *op,
                           const struct UacAddress *address, ULONG bands, LONG value, struct ClsStrBuf *strbuf)
{
    LONG values[UAC_EQ_BANDS];
    ULONG present = 0;
    LONG error;

    for(ULONG i = 0; i < UAC_EQ_BANDS; i++)
    {
        values[i] = value;
    }
    error = !strcmp(op, "bands") ? codec->uco_GetBands(wire, address, &present, values)
                                 : codec->uco_SetBands(wire, address, bands, values);
    clsStrBufDecimal(strbuf, error);
    clsStrBufChar(strbuf, ' ');
    clsStrBufDecimal(strbuf, (LONG) present);
    for(ULONG i = 0; i < UAC_EQ_BANDS; i++)
    {
        if(present & (1UL << i))
        {
            clsStrBufChar(strbuf, ' ');
            clsStrBufDecimal(strbuf, values[i]);
        }
    }
    clsStrBufChar(strbuf, '\n');
}

/**
 * hostCodecOperation() - Run one line of a codec script.
 * @codec: the codec.
 * @wire: its context.
 * @line: "<op> <entity> <kind> <channel> <interface> <endpoint> [<n>
 *        [<v>]]", hex: op get, range (n: the room, in subranges, at most
 *        HOST_SUBRANGES), set (n: the value, 32 bits), bands, or setbands
 *        (n: the bands, v: the value each gets; hostCodecBands()).
 * @strbuf: where "<error> <value>" goes (set: 0), for a range "<error>
 *          <count>" and each subrange's "<min> <max> <res>".
 *
 * Return: 0, or -1 for a line that doesn't read.
 */
static int hostCodecOperation(const struct UacCodec *codec, struct UacWire *wire, const char *line,
                              struct ClsStrBuf *strbuf)
{
    unsigned field[7] = { 0 };
    char op[9];
    struct UacSubrange subranges[HOST_SUBRANGES];
    LONG value = 0;
    ULONG count = 0;
    LONG error;

    if(sscanf(line, "%8s %x %x %x %x %x %x %x", op, &field[0], &field[1], &field[2], &field[3], &field[4], &field[5],
              &field[6]) < 6)
    {
        return -1;
    }
    struct UacAddress address =
    {
        .uad_Channel = (UWORD) field[2],
        .uad_Entity = (UBYTE) field[0],
        .uad_Kind = (enum UacControlKind) field[1],
        .uad_Interface = (UBYTE) field[3],
        .uad_Endpoint = (UBYTE) field[4],
    };
    ULONG room = (field[5] < HOST_SUBRANGES) ? field[5] : HOST_SUBRANGES;

    if(!strcmp(op, "bands") || !strcmp(op, "setbands"))
    {
        hostCodecBands(codec, wire, op, &address, field[5], (LONG) field[6], strbuf);
        return 0;
    }
    error = !strcmp(op, "get") ? codec->uco_Get(wire, &address, &value)
          : !strcmp(op, "range") ? codec->uco_Range(wire, &address, subranges, room, &count)
          : codec->uco_Set(wire, &address, (LONG) field[5]);
    clsStrBufDecimal(strbuf, error);
    clsStrBufChar(strbuf, ' ');
    clsStrBufDecimal(strbuf, strcmp(op, "range") ? value : (LONG) count);
    for(ULONG i = 0; i < count; i++)
    {
        const LONG values[] = { subranges[i].usr_Min, subranges[i].usr_Max, subranges[i].usr_Res };

        for(ULONG j = 0; j < CLS_COUNT(values); j++)
        {
            clsStrBufChar(strbuf, ' ');
            clsStrBufDecimal(strbuf, values[j]);
        }
    }
    clsStrBufChar(strbuf, '\n');
    return 0;
}

/**
 * uac_host_codec() - Bind a set, then send a script of control requests
 * through its codec (design §5.2).
 * @text: the set's text.
 * @length: its length.
 * @scenario: the device's rules, or NULL.
 * @script: one operation per line (hostCodecOperation()).
 * @out: "== results" and "== requests" (those after the bind) sections.
 * @size: the size of @out.
 *
 * Return: the length of the report, or -1 with the complaint in @out.
 */
int uac_host_codec(const char *text, int length, const char *scenario, const char *script, char *out, int size)
{
    struct HostBound bound;
    struct ClsStrBuf strbuf;

    if(hostScriptBound(text, length, scenario, out, size, &bound))
    {
        return -1;
    }
    ULONG bindLog = bound.hb_World->hw_Device.hd_Log.csb_Needed;

    clsStrBufBegin(&strbuf, out, (ULONG) size);
    hostSection(&strbuf, "results");
    for(const char *line = script; line && *line; line = strchr(line, '\n') ? strchr(line, '\n') + 1 : NULL)
    {
        if(hostCodecOperation(bound.hb_Binding.ub_Version->uv_Codec, &bound.hb_Binding.ub_Wire, line, &strbuf))
        {
            hostBindClose(&bound);
            return hostError(out, size, "a codec script line does not read");
        }
    }
    hostSection(&strbuf, "requests");
    clsStrBufText(&strbuf, bound.hb_World->hw_Device.hd_LogText + bindLog);
    hostBindClose(&bound);
    return (int) strbuf.csb_Needed;
}

/**
 * hostWireScript() - Run a codec script on a model, through an EP0 policy
 * of its own on the simulated device.
 * @world: the world: the device.
 * @function: the model.
 * @script: one operation per line (hostCodecOperation()).
 * @strbuf: where the "== results" and "== requests" sections go.
 *
 * Return: 0, or -1 for a line that doesn't read.
 */
static int hostWireScript(struct HostWorld *world, const struct UacFunction *function, const char *script,
                          struct ClsStrBuf *strbuf)
{
    const struct UacVersion *version = hostVersion(&world->hw_Set->hs_Set);
    struct ClsEp0Policy policy = { 0, 0, version->uv_Retries, 0 };
    struct ClsEp0 ep0;
    struct UacWire wire = { .uwi_Ep0 = &ep0, .uwi_Function = function };

    clsEp0Init(&ep0, &HostDeviceOps, world, &policy);
    hostSection(strbuf, "results");
    for(const char *line = script; line && *line; line = strchr(line, '\n') ? strchr(line, '\n') + 1 : NULL)
    {
        if(hostCodecOperation(version->uv_Codec, &wire, line, strbuf))
        {
            return -1;
        }
    }
    hostSection(strbuf, "requests");
    clsStrBufText(strbuf, world->hw_Device.hd_LogText);
    return 0;
}

/**
 * uac_host_wire() - Parse a set, then send a script of control requests
 * through its version's codec, without a bind: nothing else is on the wire,
 * and a function no bind takes can still be asked.
 * @text: the set's text.
 * @length: its length.
 * @scenario: the device's rules, or NULL.
 * @script: one operation per line (hostCodecOperation()).
 * @out: "== results" and "== requests" sections.
 * @size: the size of @out.
 *
 * Return: the length of the report, or -1 with the complaint in @out.
 */
int uac_host_wire(const char *text, int length, const char *scenario, const char *script, char *out, int size)
{
    char error[128];
    struct HostWorld *world = hostWorldOpen(text, (ULONG) length, scenario, error, sizeof(error));
    struct UacFunction *function = world ? hostParse(&world->hw_Set->hs_Set) : NULL;
    struct ClsStrBuf strbuf;

    if(!function)
    {
        hostWorldClose(world);
        return hostError(out, size, world ? "out of memory" : error);
    }
    clsStrBufBegin(&strbuf, out, (ULONG) size);
    int result = hostWireScript(world, function, script, &strbuf);

    free(function);
    hostWorldClose(world);
    return result ? hostError(out, size, "a codec script line does not read") : (int) strbuf.csb_Needed;
}

/**
 * uac_host_status() - Parse a set, then decode a status message with its
 * version's decoder.
 * @text: the set's text.
 * @length: its length.
 * @message: the message's bytes.
 * @messageLength: how many.
 * @out: "<kept> <entity> <kind> <channel> <interface> <attribute>",
 *       decimal; all 0 for a dropped message.
 * @size: the size of @out.
 *
 * Return: the length of the line, or -1 with the complaint in @out.
 */
int uac_host_status(const char *text, int length, const unsigned char *message, int messageLength, char *out,
                    int size)
{
    char error[128];
    struct HostSet *set = hostSetRead(text, (ULONG) length, error, sizeof(error));
    struct UacFunction *function = set ? hostParse(&set->hs_Set) : NULL;
    struct UacEvent event;

    if(!function)
    {
        hostSetFree(set);
        return hostError(out, size, set ? "out of memory" : error);
    }
    memset(&event, 0, sizeof(event));
    BOOL kept = hostVersion(&set->hs_Set)->uv_Status(function, message, (ULONG) messageLength, &event);
    int written = snprintf(out, (size_t) size, "%d %u %u %u %u %u\n", kept ? 1 : 0,
                           (unsigned) event.uev_Address.uad_Entity, (unsigned) event.uev_Address.uad_Kind,
                           (unsigned) event.uev_Address.uad_Channel, (unsigned) event.uev_Address.uad_Interface,
                           (unsigned) event.uev_Attribute);

    free(function);
    hostSetFree(set);
    return written;
}

#define HOST_FIXES 8                 /* control fixes a controls script may add */

/* A controls script's state: the binding, and the fixes it added */
struct HostControls
{
    struct UacBinding *hcs_Binding;
    struct UacControlFix hcs_Fixes[HOST_FIXES];
    ULONG hcs_FixCount;
};

/**
 * hostControlsFix() - Add a control fix to the bound function's quirk set and
 * set the cache up again over it: its rows read nothing yet.
 * @controls: the script's state.
 * @line: "fix <entity> <kind> <channel> <fix> <min> <max> <res>", decimal.
 *
 * Return: 0, or -1 for a line that doesn't read or a fix too many.
 */
static int hostControlsFix(struct HostControls *controls, const char *line)
{
    struct UacBinding *binding = controls->hcs_Binding;
    struct UacQuirks *quirks = &binding->ub_Function->uf_Quirks;
    unsigned entity = 0;
    unsigned kind = 0;
    unsigned channel = 0;
    unsigned fix = 0;
    long values[3] = { 0 };

    if((controls->hcs_FixCount >= HOST_FIXES) ||
       (sscanf(line, "fix %u %u %u %u %ld %ld %ld", &entity, &kind, &channel, &fix, &values[0], &values[1],
               &values[2]) != 7))
    {
        return -1;
    }
    struct UacControlFix added = { .ucx_Min = (LONG) values[0], .ucx_Max = (LONG) values[1],
                                   .ucx_Res = (LONG) values[2],
                                   .ucx_Channel = (UacChannel) channel, .ucx_Entity = (UacEntityId) entity,
                                   .ucx_Kind = (enum UacControlKind) kind, .ucx_Fix = (enum UacControlFixKind) fix };

    if(added.ucx_Fix == UACX_ROLE)
    {
        added.ucx_Role = (enum UacRole) values[0];
    }
    controls->hcs_Fixes[controls->hcs_FixCount++] = added;
    quirks->uq_ControlFixes = controls->hcs_Fixes;
    quirks->uq_ControlFixCount = (UBYTE) controls->hcs_FixCount;
    uacControlInit(&binding->ub_Controls, binding->ub_Function, binding->ub_Map->upm_Owners,
                   binding->ub_Controls.ucc_Rows, binding->ub_Version->uv_Codec, &binding->ub_Wire);
    return 0;
}

/**
 * hostControlsAnswer() - Write a controls script line's answer.
 * @strbuf: the string buffer.
 * @answer: the number.
 *
 * Return: 0.
 */
static int hostControlsAnswer(struct ClsStrBuf *strbuf, LONG answer)
{
    clsStrBufDecimal(strbuf, answer);
    clsStrBufChar(strbuf, '\n');
    return 0;
}

/**
 * hostControlsRead() - "read <row>": uacControlRead().
 * @cache: the cache.
 * @row: the row.
 * @value: unused.
 * @strbuf: the answer's string buffer.
 *
 * Return: 0.
 */
static int hostControlsRead(struct UacControlCache *cache, ULONG row, LONG value, struct ClsStrBuf *strbuf)
{
    (void) value;
    return hostControlsAnswer(strbuf, uacControlRead(cache, row));
}

/**
 * hostControlsRange() - "range <row>": uacControlReadRange().
 * @cache: the cache.
 * @row: the row.
 * @value: unused.
 * @strbuf: the answer's string buffer.
 *
 * Return: 0.
 */
static int hostControlsRange(struct UacControlCache *cache, ULONG row, LONG value, struct ClsStrBuf *strbuf)
{
    (void) value;
    return hostControlsAnswer(strbuf, uacControlReadRange(cache, row));
}

/**
 * hostControlsSet() - "set <row> <value>": uacControlSet().
 * @cache: the cache.
 * @row: the row.
 * @value: the raw value.
 * @strbuf: the answer's string buffer.
 *
 * Return: 0.
 */
static int hostControlsSet(struct UacControlCache *cache, ULONG row, LONG value, struct ClsStrBuf *strbuf)
{
    return hostControlsAnswer(strbuf, uacControlSet(cache, row, value));
}

/**
 * hostControlsToDb() - "todb <row> <raw>": uacControlToDb().
 * @cache: the cache.
 * @row: the row.
 * @value: the raw value.
 * @strbuf: the answer's string buffer.
 *
 * Return: 0.
 */
static int hostControlsToDb(struct UacControlCache *cache, ULONG row, LONG value, struct ClsStrBuf *strbuf)
{
    return hostControlsAnswer(strbuf, uacControlToDb(&cache->ucc_Rows[row], value));
}

/**
 * hostControlsFromDb() - "fromdb <row> <db>": uacControlFromDb().
 * @cache: the cache.
 * @row: the row.
 * @value: 1/256 dB.
 * @strbuf: the answer's string buffer.
 *
 * Return: 0.
 */
static int hostControlsFromDb(struct UacControlCache *cache, ULONG row, LONG value, struct ClsStrBuf *strbuf)
{
    return hostControlsAnswer(strbuf, uacControlFromDb(&cache->ucc_Rows[row], value));
}

/**
 * hostControlsBind() - "bind <any row>": the bind's reads and writes again.
 * @cache: the cache.
 * @row: unused.
 * @value: unused.
 * @strbuf: the answer's string buffer.
 *
 * Return: 0.
 */
static int hostControlsBind(struct UacControlCache *cache, ULONG row, LONG value, struct ClsStrBuf *strbuf)
{
    (void) row;
    (void) value;
    uacControlBind(cache);
    return hostControlsAnswer(strbuf, 0);
}

/**
 * hostControlsRestore() - "restore <any row>": the writes a resume makes
 * (uacControlRestore()).
 * @cache: the cache.
 * @row: unused.
 * @value: unused.
 * @strbuf: the answer's string buffer.
 *
 * Return: 0.
 */
static int hostControlsRestore(struct UacControlCache *cache, ULONG row, LONG value, struct ClsStrBuf *strbuf)
{
    (void) row;
    (void) value;
    uacControlRestore(cache);
    return hostControlsAnswer(strbuf, 0);
}

/**
 * hostControlsDbRange() - "dbrange <row>": uacControlDbRange(), "1 <lowest>
 * <highest>" or "0 none".
 * @cache: the cache.
 * @row: the row.
 * @value: unused.
 * @strbuf: the answer's string buffer.
 *
 * Return: 0.
 */
static int hostControlsDbRange(struct UacControlCache *cache, ULONG row, LONG value, struct ClsStrBuf *strbuf)
{
    LONG lowest = 0;
    LONG highest = 0;
    BOOL known = uacControlDbRange(&cache->ucc_Rows[row], &lowest, &highest);

    (void) value;
    clsStrBufDecimal(strbuf, known);
    clsStrBufText(strbuf, known ? " " : " none\n");
    if(known)
    {
        clsStrBufDecimal(strbuf, lowest);
        clsStrBufChar(strbuf, ' ');
        return hostControlsAnswer(strbuf, highest);
    }
    return 0;
}

/* A controls script's operations on a row */
static const struct
{
    const char *hco_Name;
    int (*hco_Run)(struct UacControlCache *cache, ULONG row, LONG value, struct ClsStrBuf *strbuf);
} ControlOps[] =
{
    { "read", hostControlsRead }, { "range", hostControlsRange }, { "set", hostControlsSet },
    { "todb", hostControlsToDb }, { "fromdb", hostControlsFromDb }, { "bind", hostControlsBind },
    { "dbrange", hostControlsDbRange }, { "restore", hostControlsRestore },
};

/**
 * hostControlsOperation() - Run one line of a controls script.
 * @controls: the script's state.
 * @line: "<op> <row> [<value>]", decimal, an op of ControlOps; or a fix
 *        (hostControlsFix()).
 * @strbuf: where the line's answer goes.
 *
 * Return: 0, or -1 for a line that doesn't read.
 */
static int hostControlsOperation(struct HostControls *controls, const char *line, struct ClsStrBuf *strbuf)
{
    struct UacBinding *binding = controls->hcs_Binding;
    char op[8];
    unsigned row = 0;
    long value = 0;

    if(!strncmp(line, "fix ", 4))
    {
        return hostControlsFix(controls, line);
    }
    if((sscanf(line, "%7s %u %ld", op, &row, &value) < 2) || (row >= binding->ub_Controls.ucc_Count))
    {
        return -1;
    }
    for(ULONG i = 0; i < CLS_COUNT(ControlOps); i++)
    {
        if(!strcmp(op, ControlOps[i].hco_Name))
        {
            return ControlOps[i].hco_Run(&binding->ub_Controls, row, (LONG) value, strbuf);
        }
    }
    return -1;
}

/**
 * hostControlsRows() - Write every cached row: "<row> <owner> <flags>
 * <value> <min> <max> <res> <written> <read back> <sequence>".
 * @cache: the cache.
 * @strbuf: the string buffer.
 */
static void hostControlsRows(const struct UacControlCache *cache, struct ClsStrBuf *strbuf)
{
    for(ULONG i = 0; i < cache->ucc_Count; i++)
    {
        const struct UacControlRow *row = &cache->ucc_Rows[i];
        const LONG fields[] = { (LONG) i, row->ucr_Owner, row->ucr_Flags, row->ucr_Value, row->ucr_Min, row->ucr_Max,
                                row->ucr_Res, row->ucr_Written, row->ucr_ReadBack,
                                (LONG) row->ucr_Sequence };

        for(ULONG j = 0; j < CLS_COUNT(fields); j++)
        {
            clsStrBufText(strbuf, j ? " " : "");
            clsStrBufDecimal(strbuf, fields[j]);
        }
        clsStrBufChar(strbuf, '\n');
    }
}

/**
 * uac_host_controls() - Bind a set, which reads its control cache, then run
 * a script of cache operations (design §12.1).
 * @text: the set's text.
 * @length: its length.
 * @scenario: the device's rules, or NULL.
 * @script: one operation per line (hostControlsOperation()).
 * @out: "== results", "== rows" and "== requests" (those after the bind's
 *       control reads began) sections.
 * @size: the size of @out.
 *
 * Return: the length of the report, or -1 with the complaint in @out.
 */
int uac_host_controls(const char *text, int length, const char *scenario, const char *script, char *out, int size)
{
    struct HostBound bound;
    struct ClsStrBuf strbuf;

    if(hostScriptBound(text, length, scenario, out, size, &bound))
    {
        return -1;
    }
    struct HostControls controls = { .hcs_Binding = &bound.hb_Binding };

    clsStrBufBegin(&strbuf, out, (ULONG) size);
    hostSection(&strbuf, "results");
    for(const char *line = script; line && *line; line = strchr(line, '\n') ? strchr(line, '\n') + 1 : NULL)
    {
        if(hostControlsOperation(&controls, line, &strbuf))
        {
            hostBindClose(&bound);
            return hostError(out, size, "a controls script line does not read");
        }
    }
    hostSection(&strbuf, "rows");
    hostControlsRows(&bound.hb_Binding.ub_Controls, &strbuf);
    hostSection(&strbuf, "requests");
    clsStrBufText(&strbuf, bound.hb_World->hw_Device.hd_LogText);
    hostBindClose(&bound);
    return (int) strbuf.csb_Needed;
}

#define HOST_NAME 96   /* a name UACCMD_CTRL_NAME writes, cut there */

/**
 * hostNameLine() - Ask the binding for one name of a row and write it,
 * after a separator.
 * @binding: the binding, ready.
 * @row: the row.
 * @kind: what to name.
 * @pin: UACNK_PIN: the pin.
 * @separator: written first.
 * @strbuf: where it goes.
 */
static void hostNameLine(struct UacBinding *binding, ULONG row, enum UacNameKind kind, UacPin pin,
                         const char *separator, struct ClsStrBuf *strbuf)
{
    char name[HOST_NAME];
    struct UacNameArguments arguments = { .una_Buffer = name, .una_Size = sizeof(name), .una_Row = row,
                                          .una_Pin = pin, .una_Kind = kind };
    struct UacCommand command = { UACCMD_CTRL_NAME, 0, { .ucd_Name = arguments } };

    clsStrBufText(strbuf, separator);
    if(uacBindingCommand(binding, &command))
    {
        clsStrBufText(strbuf, "(refused)");
        return;
    }
    clsStrBufText(strbuf, name);
}

/**
 * hostBandNames() - Write the graphic equalizer's band names, and what a
 * number either side of them gets: "bands <14>; ...; <43> | <13> <44>".
 * @strbuf: where it goes.
 */
static void hostBandNames(struct ClsStrBuf *strbuf)
{
    const char *below = uacBandName(UAC_EQ_FIRST_BAND - 1);
    const char *above = uacBandName(UAC_EQ_FIRST_BAND + UAC_EQ_BANDS);

    clsStrBufText(strbuf, "bands ");
    for(ULONG i = 0; i < UAC_EQ_BANDS; i++)
    {
        clsStrBufText(strbuf, i ? "; " : "");
        clsStrBufText(strbuf, uacBandName(UAC_EQ_FIRST_BAND + i));
    }
    clsStrBufText(strbuf, " | ");
    clsStrBufText(strbuf, below ? below : "none");
    clsStrBufChar(strbuf, ' ');
    clsStrBufText(strbuf, above ? above : "none");
    clsStrBufChar(strbuf, '\n');
}

/**
 * uac_host_names() - Bind a set and write the names the device window is
 * given for each row (design §14.7), as it asks for them: "row <n> <unit> |
 * <place> | <label>", and for a selector or clock selector " | <pin 1>;
 * <pin 2>... | <a pin past the last>"; then a line for a row past the last,
 * and the band names (hostBandNames()).
 * @text: the set's text.
 * @length: its length.
 * @scenario: the device's rules, or NULL.
 * @out: the report.
 * @size: its size.
 *
 * Return: the report's length, or -1 with the complaint in @out.
 */
int uac_host_names(const char *text, int length, const char *scenario, char *out, int size)
{
    struct HostBound bound;
    struct ClsStrBuf strbuf;
    char head[32];

    if(hostScriptBound(text, length, scenario, out, size, &bound))
    {
        return -1;
    }
    const struct UacFunction *function = bound.hb_Binding.ub_Function;

    clsStrBufBegin(&strbuf, out, (ULONG) size);
    hostSection(&strbuf, "names");
    for(ULONG row = 0; row < function->uf_ControlCount; row++)
    {
        enum UacControlKind kind = function->uf_Controls[row].uct_Kind;
        const struct UacEntity *entity = uacFindEntity(function, function->uf_Controls[row].uct_Entity);
        BOOL chooses = entity && ((kind == UACC_SELECTOR) || (kind == UACC_CLOCK_SELECTOR));
        ULONG pins = chooses ? entity->ue_SourceCount : 0;

        snprintf(head, sizeof(head), "row %lu ", (unsigned long) row);
        hostNameLine(&bound.hb_Binding, row, UACNK_UNIT, 0, head, &strbuf);
        hostNameLine(&bound.hb_Binding, row, UACNK_PLACE, 0, " | ", &strbuf);
        hostNameLine(&bound.hb_Binding, row, UACNK_LABEL, 0, " | ", &strbuf);
        for(ULONG pin = 1; pin <= pins; pin++)
        {
            hostNameLine(&bound.hb_Binding, row, UACNK_PIN, (UacPin) pin, (pin == 1) ? " | " : "; ", &strbuf);
        }
        if(chooses)
        {
            hostNameLine(&bound.hb_Binding, row, UACNK_PIN, (UacPin) (pins + 1), " | ", &strbuf);
        }
        clsStrBufChar(&strbuf, '\n');
    }
    hostNameLine(&bound.hb_Binding, function->uf_ControlCount, UACNK_UNIT, 0, "past ", &strbuf);
    clsStrBufChar(&strbuf, '\n');
    hostBandNames(&strbuf);
    hostBindClose(&bound);
    return (int) strbuf.csb_Needed;
}

/**
 * hostMixNothing() - AHI's player, post-timer: nothing, for command scripts.
 * @audio: unused.
 */
static void hostMixNothing(APTR audio)
{
    (void) audio;
}

/**
 * hostMixGuard() - AHI's overload guard: never skips.
 * @audio: unused.
 *
 * Return: FALSE.
 */
static BOOL hostMixGuard(APTR audio)
{
    (void) audio;
    return FALSE;
}

/**
 * hostMixSilence() - AHI's mixer: leaves the buffer as the open cleared it,
 * silence, as the scripts judge commands, not samples.
 * @audio: unused.
 * @buffer: unused.
 * @frames: unused.
 */
static void hostMixSilence(APTR audio, APTR buffer, ULONG frames)
{
    (void) audio;
    (void) buffer;
    (void) frames;
}

/**
 * hostMixRecord() - AHI's sampler: takes the block, as the scripts judge
 * commands, not samples.
 * @audio: unused.
 * @buffer: unused.
 * @frames: unused.
 */
static void hostMixRecord(APTR audio, WORD *buffer, ULONG frames)
{
    (void) audio;
    (void) buffer;
    (void) frames;
}

static const struct UacMixOps HostMixOps = { hostMixNothing, hostMixGuard, hostMixSilence, hostMixNothing,
                                             hostMixRecord };

static void hostReleased(const struct HostBound *bound, struct ClsStrBuf *strbuf);

#define HOST_LISTED 64               /* control rows a LIST in a script takes */
#define HOST_STATUS_TEXT 8192        /* the "status" section: every STATUS's text */
#define HOST_SCRIPT_LINE 160         /* a pair script's line, the longest a verb reads */

/* A command script's state: the pair the last OPEN gave, the rows a LIST
   copies, the snapshot a STATUS fills and the text it gives */
struct HostScript
{
    struct UacBinding *hsc_Binding;
    struct UacOpenPair *hsc_Pair;
    struct ClsStrBuf *hsc_StrBuf;
    struct UacControlInfo hsc_Rows[HOST_LISTED];
    struct UacBandInfo hsc_Bands[UAC_EQ_BANDS];
    ULONG hsc_Band;
    struct UacStatusSnapshot hsc_Snapshot;
    struct ClsStrBuf hsc_Status;
    char hsc_StatusText[HOST_STATUS_TEXT];
};

/* A script's control verbs: "listdb" and "ctrldb" answer the reading the window
   is given, "userset" whether a row is the user's (hostScriptAnswerReading()) */
static const struct
{
    const char *hcv_Verb;
    enum UacCommandCode hcv_Code;
} ControlVerbs[] =
{
    { "list", UACCMD_CTRL_LIST }, { "listdb", UACCMD_CTRL_LIST }, { "userset", UACCMD_CTRL_LIST },
    { "ctrlset", UACCMD_CTRL_SET }, { "ctrldb", UACCMD_CTRL_SET }, { "wait", UACCMD_CTRL_WAIT },
};

/**
 * hostScriptReadControls() - Read a control command of a script: "list
 * <first> <room>", "listdb <row>" or "userset <row>" (a LIST of that row),
 * "ctrlset <row> <value>", "ctrldb <row> <value>" (a CTRL_SET) or "wait
 * <seen>", decimal.
 * @script: the script's state; a LIST copies into its rows.
 * @line: the line.
 * @command: filled.
 *
 * Return: TRUE for a control command.
 */
static BOOL hostScriptReadControls(struct HostScript *script, const char *line, struct UacCommand *command)
{
    char verb[8] = "";
    unsigned long first = 0;
    long value = 0;
    int read = sscanf(line, "%7s %lu %ld", verb, &first, &value);
    ULONG room = (!strcmp(verb, "listdb") || !strcmp(verb, "userset")) ? 1
               : (value > 0) && ((unsigned long) value < HOST_LISTED) ? (ULONG) value : HOST_LISTED;
    struct UacListArguments list = { script->hsc_Rows, (ULONG) first, room, 0, 0 };
    struct UacSetArguments set = { .usa_Row = (ULONG) first, .usa_Value = (LONG) value };
    struct UacWaitArguments wait = { (ULONG) first, 0, NULL };

    command->ucd_Code = UACCMD_CODES;
    for(ULONG i = 0; i < CLS_COUNT(ControlVerbs); i++)
    {
        command->ucd_Code = !strcmp(verb, ControlVerbs[i].hcv_Verb) ? ControlVerbs[i].hcv_Code : command->ucd_Code;
    }
    command->ucd_Arguments.ucd_List = list;
    if(command->ucd_Code == UACCMD_CTRL_SET)
    {
        command->ucd_Arguments.ucd_Set = set;
    }
    if(command->ucd_Code == UACCMD_CTRL_WAIT)
    {
        command->ucd_Arguments.ucd_Wait = wait;
    }
    return (read >= 2) && (command->ucd_Code != UACCMD_CODES);
}

/**
 * hostScriptReadBands() - Read a graphic equalizer's command of a script:
 * "bands <row>", "band <row> <band>" or "banddb <row> <band>" (a
 * CTRL_BANDS), or "bandset <row> <band> <value>" (a CTRL_SET of the band),
 * decimal.
 * @script: the script's state: a CTRL_BANDS fills its bands, and the band
 *          asked about is kept.
 * @line: the line.
 * @command: filled.
 *
 * Return: TRUE for an equalizer's command.
 */
static BOOL hostScriptReadBands(struct HostScript *script, const char *line, struct UacCommand *command)
{
    char verb[8] = "";
    unsigned long row = 0;
    unsigned long band = 0;
    long value = 0;
    int read = sscanf(line, "%7s %lu %lu %ld", verb, &row, &band, &value);
    struct UacBandsArguments bands = { .uba_Bands = script->hsc_Bands, .uba_Row = (ULONG) row };
    struct UacSetArguments set = { .usa_Row = (ULONG) row, .usa_Value = (LONG) value, .usa_Band = (ULONG) band };

    script->hsc_Band = (ULONG) band;
    memset(script->hsc_Bands, 0, sizeof(script->hsc_Bands));
    command->ucd_Code = UACCMD_CTRL_BANDS;
    command->ucd_Arguments.ucd_Bands = bands;
    if(!strcmp(verb, "bandset"))
    {
        command->ucd_Code = UACCMD_CTRL_SET;
        command->ucd_Arguments.ucd_Set = set;
        return read == 4;
    }
    return (!strcmp(verb, "bands") && (read >= 2)) || ((!strcmp(verb, "band") || !strcmp(verb, "banddb")) &&
                                                       (read >= 3));
}

/**
 * hostScriptReadStatus() - Read a Status page command of a script: "status"
 * or "watch <0|1>".
 * @script: the script's state; a STATUS fills its snapshot.
 * @line: the line.
 * @command: filled.
 *
 * Return: TRUE for a Status page command.
 */
static BOOL hostScriptReadStatus(struct HostScript *script, const char *line, struct UacCommand *command)
{
    char verb[8] = "";
    unsigned long on = 0;

    sscanf(line, "%7s %lu", verb, &on);
    if(!strcmp(verb, "status"))
    {
        command->ucd_Code = UACCMD_STATUS;
        command->ucd_Arguments.ucd_Status.ust_Snapshot = &script->hsc_Snapshot;
        return TRUE;
    }
    command->ucd_Code = UACCMD_WATCH;
    command->ucd_Arguments.ucd_Watch.uwt_On = on ? TRUE : FALSE;
    return !strcmp(verb, "watch");
}

/**
 * hostScriptAnswer() - Give the number a command's result line carries:
 * OPEN's rate, LIST's row count, CTRL_SET's value, CTRL_WAIT's sequence,
 * STATUS's open pairs.
 * @command: the command, served.
 *
 * Return: the number, 0 for the others.
 */
static unsigned long hostScriptAnswer(const struct UacCommand *command)
{
    switch(command->ucd_Code)
    {
        case UACCMD_OPEN:
            return command->ucd_Arguments.ucd_Open.uoa_Rate;

        case UACCMD_CTRL_LIST:
            return command->ucd_Arguments.ucd_List.ula_Count;

        case UACCMD_CTRL_SET:
            return (unsigned long) command->ucd_Arguments.ucd_Set.usa_Value;

        case UACCMD_CTRL_WAIT:
            return command->ucd_Arguments.ucd_Wait.uwa_Sequence;

        case UACCMD_STATUS:
            return command->ucd_Arguments.ucd_Status.ust_Snapshot->uss_PairCount;

        default:
            return 0;
    }
}

/**
 * hostScriptAnswerReading() - Give the number a control verb's result line
 * carries: for "listdb" the listed row's uci_Reading, for "userset" its
 * uci_UserSet, for "ctrldb" CTRL_SET's usa_Reading; for "bands" the bands
 * present, for "band" and "banddb" the band's value and reading; else
 * hostScriptAnswer()'s.
 * @script: the script's state, its rows listed.
 * @verb: the line's verb.
 * @command: the command, served.
 *
 * Return: the number.
 */
static unsigned long hostScriptAnswerReading(const struct HostScript *script, const char *verb,
                                        const struct UacCommand *command)
{
    ULONG index = (script->hsc_Band - UAC_EQ_FIRST_BAND) % UAC_EQ_BANDS;

    if(!strcmp(verb, "bands"))
    {
        return command->ucd_Arguments.ucd_Bands.uba_Present;
    }
    if(!strcmp(verb, "band") || !strcmp(verb, "banddb"))
    {
        return (unsigned long) (!strcmp(verb, "band") ? script->hsc_Bands[index].ubi_Value
                                                      : script->hsc_Bands[index].ubi_Reading);
    }
    if(!strcmp(verb, "listdb"))
    {
        return (unsigned long) script->hsc_Rows[0].uci_Reading;
    }
    if(!strcmp(verb, "userset"))
    {
        return script->hsc_Rows[0].uci_UserSet;
    }
    if(!strcmp(verb, "ctrldb"))
    {
        return (unsigned long) command->ucd_Arguments.ucd_Set.usa_Reading;
    }
    return hostScriptAnswer(command);
}

/**
 * hostScriptDirections() - Read a START's or STOP's directions: the word
 * "play", "record" or "both" after the verb (and the player rate); none
 * names none, which plays.
 * @line: the line.
 *
 * Return: AHISF_PLAY and AHISF_RECORD bits, 0 for none.
 */
static ULONG hostScriptDirections(const char *line)
{
    return strstr(line, "both") ? UAC_DIRECTIONS : strstr(line, "record") ? AHISF_RECORD
         : strstr(line, "play") ? AHISF_PLAY : 0;
}

/**
 * hostScriptRead() - Read one line of a command script into a command.
 * @script: the script's state: the pair the commands name.
 * @line: "open <AudioID> <rate> [<pass frames>]", "start [<player Hz>]
 *        [play|record|both]", "stop [play|record|both]" or "close"; the
 *        AudioID in hex, the rest in decimal.
 * @command: the command.
 *
 * Return: TRUE if the line reads.
 */
static BOOL hostScriptRead(const struct HostScript *script, const char *line, struct UacCommand *command)
{
    static const struct
    {
        const char *hsv_Verb;
        ULONG hsv_Code;
    } Verbs[] = { { "start", UACCMD_START }, { "stop", UACCMD_STOP }, { "close", UACCMD_CLOSE } };
    unsigned long audioID = 0;
    unsigned long rate = 0;
    unsigned long pass = 961;
    char verb[8] = "";
    int read = sscanf(line, "%7s %lx %lu %lu", verb, &audioID, &rate, &pass);

    if((read >= 3) && !strcmp(verb, "open"))
    {
        struct UacOpenArguments open = { &HostMixOps, NULL, (ULONG) audioID, (ULONG) rate, (ULONG) pass, 384000, NULL,
                                         0, 0, FALSE };

        command->ucd_Code = UACCMD_OPEN;
        command->ucd_Arguments.ucd_Open = open;
        return TRUE;
    }
    for(ULONG i = 0; i < CLS_COUNT(Verbs); i++)
    {
        if(!strcmp(verb, Verbs[i].hsv_Verb))
        {
            unsigned long player = (read > 1) ? strtoul(line + strlen(verb), NULL, 10) : 50;

            command->ucd_Code = Verbs[i].hsv_Code;
            command->ucd_Arguments.ucd_Pair.upa_Pair = script->hsc_Pair;
            command->ucd_Arguments.ucd_Pair.upa_PlayerFreq = (ULONG) ((player ? player : 50) << 16);
            command->ucd_Arguments.ucd_Pair.upa_Directions = hostScriptDirections(line);
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * hostScriptControl() - Run a control line of a command script on the open
 * pair, as AHI's HardwareControl and then the binding task do (design §12.3):
 * "control <which> <value>" sets one of AHI's five values and applies what
 * is pending; "query <which>" writes the value a query answers. Decimal;
 * which is a UAHC_*.
 * @script: the script's state, a pair open.
 * @line: the line.
 *
 * Return: 0, or -1 for a line that doesn't read or no pair open.
 */
static int hostScriptControl(struct HostScript *script, const char *line)
{
    char verb[8] = "";
    unsigned which = 0;
    long value = 0;
    char text[64];
    int read = sscanf(line, "%7s %u %ld", verb, &which, &value);

    if(!script->hsc_Pair || (read < 2) || (which >= UAHC_CONTROLS))
    {
        return -1;
    }
    struct UacPairControls *controls = &script->hsc_Pair->uop_Controls;

    if(!strcmp(verb, "control"))
    {
        controls->ucw_Value[which] = (LONG) value;
        controls->ucw_Asked[which]++;
        uacApplyPending(script->hsc_Binding);
    }
    snprintf(text, sizeof(text), "%s %u %ld\n", verb, which, (long) controls->ucw_Value[which]);
    clsStrBufText(script->hsc_StrBuf, text);
    return 0;
}

/**
 * hostScriptTopRate() - "toprate <Hz>": put a highest rate setting in force,
 * as reading the settings again does (design §14.3), and write "toprate 0
 * rate <Hz in force>".
 * @script: the script's state.
 * @line: the line.
 *
 * Return: 0, or -1 for a line that doesn't read.
 */
static int hostScriptTopRate(struct HostScript *script, const char *line)
{
    struct UacDeviceSettings settings = script->hsc_Binding->ub_Request.ubr_Settings;
    unsigned long top = 0;
    char text[48];

    if(sscanf(line, "toprate %lu", &top) != 1)
    {
        return -1;
    }
    settings.usg_TopRate = (ULONG) top;
    uacBindingSettings(script->hsc_Binding, &settings);
    snprintf(text, sizeof(text), "toprate 0 rate %lu\n", (unsigned long) uacBindingTopRate(script->hsc_Binding));
    clsStrBufText(script->hsc_StrBuf, text);
    return 0;
}

/**
 * hostScriptPoll() - "poll": read the jack and signal rows as the glue's
 * timer does while the Status page watches, and write "poll 0 rate <rows>".
 * @script: the script's state.
 * @line: the line.
 *
 * Return: 0.
 */
static int hostScriptPoll(struct HostScript *script, const char *line)
{
    char text[48];

    (void) line;
    snprintf(text, sizeof(text), "poll 0 rate %lu\n", (unsigned long) uacBindingPoll(script->hsc_Binding));
    clsStrBufText(script->hsc_StrBuf, text);
    return 0;
}

/**
 * hostScriptLine() - Write a special line's result: "<verb> 0 rate <number>".
 * @script: the script's state.
 * @verb: the verb.
 * @number: the number.
 *
 * Return: 0.
 */
static int hostScriptLine(struct HostScript *script, const char *verb, unsigned long number)
{
    char text[48];

    snprintf(text, sizeof(text), "%s 0 rate %lu\n", verb, number);
    clsStrBufText(script->hsc_StrBuf, text);
    return 0;
}

/**
 * hostScriptUnplug() - "unplug": the device goes, as the HCD tells a running
 * pair's handlers (design §9.9): the release hook's body runs, and the
 * interrupt it causes; a pair without handlers hears nothing. Writes the
 * clock in force.
 * @script: the script's state.
 * @line: the line.
 *
 * Return: 0.
 */
static int hostScriptUnplug(struct HostScript *script, const char *line)
{
    struct UacOpenPair *pair = script->hsc_Pair;

    (void) line;
    if(pair && pair->uop_HandlerCount)
    {
        uacPlayReleased(&pair->uop_Play);
        hostInterruptRun(pair->uop_Interrupt);
    }
    return hostScriptLine(script, "unplug", pair ? pair->uop_Play.upb_Clock : 0);
}

/**
 * hostScriptMessage() - "m <hex bytes>": a status message, served as the
 * binding task serves one (hostMessages()); the mix context a give-up causes
 * runs. Writes the pair's state (UACR_*).
 * @script: the script's state.
 * @line: the line.
 *
 * Return: 0.
 */
static int hostScriptMessage(struct HostScript *script, const char *line)
{
    struct UacOpenPair *pair = script->hsc_Pair;

    hostMessages(script->hsc_Binding, line);
    if(pair)
    {
        hostInterruptRun(pair->uop_Interrupt);
    }
    return hostScriptLine(script, "m", pair ? pair->uop_State : 0);
}

/**
 * hostScriptSynch() - "synch": an adaptive record stream's synch hook asked
 * twice, as the HCD asks it (uacSynchRequest()). Writes "synch <length>
 * rate <value>": the packet's length, and its value, little-endian; -1 for
 * the value when there is no synch endpoint, or the two packets were the
 * same buffer or said otherwise.
 * @script: the script's state.
 * @line: the line.
 *
 * Return: 0.
 */
static int hostScriptSynch(struct HostScript *script, const char *line)
{
    struct UacOpenPair *pair = script->hsc_Pair;
    struct Hook hook = { .h_Data = pair ? &pair->uop_Play : NULL };
    struct IOUsbHWBufferReq first = { .ubr_Buffer = NULL };
    struct IOUsbHWBufferReq second = { .ubr_Buffer = NULL };
    long value = -1;
    char text[48];

    (void) line;
    if(pair && pair->uop_Play.upb_SynchBytes)
    {
        uacSynchRequest(&hook, &first);
        uacSynchRequest(&hook, &second);
        BOOL apart = (first.ubr_Buffer != second.ubr_Buffer) &&
                     !memcmp(first.ubr_Buffer, second.ubr_Buffer, first.ubr_Length);

        value = apart ? (long) uacLe(first.ubr_Buffer, first.ubr_Length) : -1;
    }
    snprintf(text, sizeof(text), "synch %lu rate %ld\n", (unsigned long) first.ubr_Length, value);
    clsStrBufText(script->hsc_StrBuf, text);
    return 0;
}

/**
 * hostScriptRelease() - "release": the release begins, as the glue's and the
 * task's first part do (design §10.4), and the interrupt it causes runs, as
 * exec runs it once the task lets go; the script goes on as the program
 * would. Writes whether a pair is still held.
 * @script: the script's state.
 * @line: the line.
 *
 * Return: 0.
 */
static int hostScriptRelease(struct HostScript *script, const char *line)
{
    (void) line;
    if(uacBindingEvent(script->hsc_Binding, UACBE_RELEASE))
    {
        uacReleaseBegin(script->hsc_Binding);
    }
    if(script->hsc_Pair)
    {
        hostInterruptRun(script->hsc_Pair->uop_Interrupt);
    }
    return hostScriptLine(script, "release", uacBindingHolds(script->hsc_Binding) ? 1 : 0);
}

/**
 * hostScriptTick() - "tick [<n>]": the timer clock's request expires, n
 * times (1 by default), each a pass; it stops at one that wasn't sent.
 * Writes the passes the timer clocked.
 * @script: the script's state.
 * @line: the line.
 *
 * Return: 0.
 */
static int hostScriptTick(struct HostScript *script, const char *line)
{
    struct UacOpenPair *pair = script->hsc_Pair;
    unsigned long times = 1;

    sscanf(line, "tick %lu", &times);
    for(unsigned long i = 0; pair && (i < times) && hostTimerFire(pair->uop_Timer); i++)
    {
        /* each expiry runs a pass */
    }
    return hostScriptLine(script, "tick", pair ? pair->uop_Play.upb_Counters.upc_Timed : 0);
}

/**
 * hostScriptMix() - "mix": the mix context is caused with no pass asked
 * for, as a cause can come late (design §9.7), and runs. Writes the pass
 * length's carried fraction, which such a cause leaves as it was.
 * @script: the script's state.
 * @line: the line.
 *
 * Return: 0.
 */
static int hostScriptMix(struct HostScript *script, const char *line)
{
    struct UacOpenPair *pair = script->hsc_Pair;

    (void) line;
    if(!pair)
    {
        return hostScriptLine(script, "mix", 0);
    }
    pair->uop_Play.upb_Cause(pair->uop_Interrupt);
    hostInterruptRun(pair->uop_Interrupt);
    return hostScriptLine(script, "mix", pair->uop_Play.upb_PassCarry);
}

/**
 * hostScriptSilent() - "silent": write the silent record blocks the pair gave
 * AHI.
 * @script: the script's state.
 * @line: the line.
 *
 * Return: 0.
 */
static int hostScriptSilent(struct HostScript *script, const char *line)
{
    const struct UacOpenPair *pair = script->hsc_Pair;

    (void) line;
    return hostScriptLine(script, "silent", pair ? pair->uop_Play.upb_Capture.ucp_Counters.ucy_Silent : 0);
}

/**
 * hostScriptClock() - "clock": write the clock in force, a UACK_*.
 * @script: the script's state.
 * @line: the line.
 *
 * Return: 0.
 */
static int hostScriptClock(struct HostScript *script, const char *line)
{
    const struct UacOpenPair *pair = script->hsc_Pair;

    (void) line;
    return hostScriptLine(script, "clock", pair ? pair->uop_Play.upb_Clock : 0);
}

/**
 * hostScriptRefuse() - "refuse <endpoint>": the HCD refuses the next start of
 * that endpoint's RT-ISO handler (hex address).
 * @script: the script's state.
 * @line: the line.
 *
 * Return: 0, or -1 if the line doesn't read.
 */
static int hostScriptRefuse(struct HostScript *script, const char *line)
{
    struct HostWorld *world = script->hsc_Binding->ub_Request.ubr_Ports.upo_IsoContext;
    unsigned int endpoint = 0;

    if(sscanf(line, "refuse %x", &endpoint) != 1)
    {
        return -1;
    }
    world->hw_RefuseStart = (UBYTE) endpoint;
    return hostScriptLine(script, "refuse", endpoint);
}

/**
 * hostScriptSuspend() - "suspend": ask whether the device may be suspended,
 * as the library does (design §10.5); writes 1 or 0.
 * @script: the script's state.
 * @line: the line.
 *
 * Return: 0.
 */
static int hostScriptSuspend(struct HostScript *script, const char *line)
{
    (void) line;
    return hostScriptLine(script, "suspend", uacBindingSuspendable(script->hsc_Binding) ? 1 : 0);
}

/**
 * hostScriptResume() - "resume": the device came back from suspend, as the
 * task hears it (design §10.5).
 * @script: the script's state.
 * @line: the line.
 *
 * Return: 0.
 */
static int hostScriptResume(struct HostScript *script, const char *line)
{
    (void) line;
    uacBindingResumed(script->hsc_Binding);
    return hostScriptLine(script, "resume", 0);
}

#define HOST_FEEDS 4                 /* feedback values a "feed" delivers */

/**
 * hostScriptFeed() - "feed <ppm>": the feedback endpoint brings HOST_FEEDS
 * values, the nominal rate off by the ppm, as the HCD hands them to its
 * hooks. Writes the values the decoder accepted.
 * @script: the script's state, an explicit pair open.
 * @line: the line.
 *
 * Return: 0.
 */
static int hostScriptFeed(struct HostScript *script, const char *line)
{
    struct UacOpenPair *pair = script->hsc_Pair;
    long ppm = 0;

    sscanf(line, "feed %ld", &ppm);
    if(!pair)
    {
        return hostScriptLine(script, "feed", 0);
    }
    struct UacPlayback *play = &pair->uop_Play;
    ULONG value = (ULONG) ((long long) play->upb_Feedback.ufb_Nominal * (HOST_PPM + ppm) / HOST_PPM);

    struct Hook hook = { .h_Data = play };

    for(ULONG i = 0; i < HOST_FEEDS; i++)
    {
        struct IOUsbHWBufferReq request = { NULL, UAC_FEEDBACK_BYTES, 0, 0 };

        uacFeedbackRequest(&hook, &request);
        for(ULONG b = 0; b < request.ubr_Length; b++)
        {
            request.ubr_Buffer[b] = (UBYTE) (value >> (8 * b));
        }
        uacFeedbackDone(&hook, &request);
    }
    return hostScriptLine(script, "feed", play->upb_Feedback.ufb_Accepted);
}

/**
 * hostScriptPartner() - "partner <frames> <intervals> [fail]": the implicit
 * partner's endpoint brings that many intervals of that many frames each, as
 * the HCD hands them to its hooks; with "fail" each interval failed on the
 * wire. Writes the intervals the partner has counted.
 * @script: the script's state, an implicit pair open.
 * @line: the line.
 *
 * Return: 0.
 */
static int hostScriptPartner(struct HostScript *script, const char *line)
{
    struct UacOpenPair *pair = script->hsc_Pair;
    unsigned long frames = 0;
    unsigned long intervals = 0;

    sscanf(line, "partner %lu %lu", &frames, &intervals);
    if(!pair)
    {
        return hostScriptLine(script, "partner", 0);
    }
    struct UacPlayback *play = &pair->uop_Play;
    struct Hook hook = { .h_Data = play };

    for(unsigned long i = 0; i < intervals; i++)
    {
        struct IOUsbHWBufferReq request = { NULL, (ULONG) frames * play->upb_PartnerFrameBytes, 0, 0 };

        uacPartnerRequest(&hook, &request);
        request.ubr_Flags = strstr(line, "fail") ? UHCD_UBF_XFER_ERROR : 0;
        uacPartnerDone(&hook, &request);
    }
    return hostScriptLine(script, "partner", play->upb_Counters.upc_PartnerCounts);
}

/**
 * hostScriptRanges() - "ranges <mode>": the dB ranges a mode's levels give
 * AHI's attributes (design §11.4), into the status text: one "range <level>
 * known <0|1> <min> <max>" line each, 1/256 dB. Writes how many are known.
 * @script: the script's state.
 * @line: the line.
 *
 * Return: 0.
 */
static int hostScriptRanges(struct HostScript *script, const char *line)
{
    struct UacLevelRange ranges[UACH_LEVELS];
    unsigned long mode = 0;
    unsigned long known = 0;
    char text[64];

    sscanf(line, "ranges %lu", &mode);
    uacLevelRanges(script->hsc_Binding, (ULONG) mode, ranges);
    for(ULONG i = 0; i < UACH_LEVELS; i++)
    {
        snprintf(text, sizeof(text), "range %lu known %u %ld %ld\n", (unsigned long) i, ranges[i].ulr_Known,
                 (long) ranges[i].ulr_Min, (long) ranges[i].ulr_Max);
        clsStrBufText(&script->hsc_Status, text);
        known += ranges[i].ulr_Known ? 1 : 0;
    }
    return hostScriptLine(script, "ranges", known);
}

/* The script lines that are no binding command */
static const struct
{
    const char *hsp_Verb;
    int (*hsp_Run)(struct HostScript *script, const char *line);
} ScriptSpecials[] = {
    { "control", hostScriptControl }, { "query", hostScriptControl }, { "toprate", hostScriptTopRate },
    { "poll", hostScriptPoll }, { "unplug", hostScriptUnplug }, { "release", hostScriptRelease },
    { "tick", hostScriptTick }, { "silent", hostScriptSilent }, { "clock", hostScriptClock },
    { "suspend", hostScriptSuspend }, { "resume", hostScriptResume }, { "feed", hostScriptFeed },
    { "partner", hostScriptPartner }, { "ranges", hostScriptRanges }, { "refuse", hostScriptRefuse },
    { "mix", hostScriptMix }, { "m", hostScriptMessage }, { "synch", hostScriptSynch },
};

/**
 * hostScriptKeepPair() - Keep the pair the script's commands name: the one an
 * OPEN gave, none after a CLOSE.
 * @script: the script's state.
 * @command: the command, served.
 * @result: its result.
 */
static void hostScriptKeepPair(struct HostScript *script, const struct UacCommand *command, LONG result)
{
    if(result)
    {
        return;
    }
    if(command->ucd_Code == UACCMD_OPEN)
    {
        script->hsc_Pair = command->ucd_Arguments.ucd_Open.uoa_Pair;
    }
    else if(command->ucd_Code == UACCMD_CLOSE)
    {
        script->hsc_Pair = NULL;
    }
}

/**
 * hostScriptCommand() - Run one line of a command script and write its
 * result: "<verb> <result> rate <rate>"; the lines that are no command go to
 * their own runners (ScriptSpecials). An interrupt the command caused runs
 * after it, as exec runs it once the task lets go.
 * @script: the script's state; the pair an OPEN gives is kept.
 * @rest: the script from this line on (hostScriptRead() reads the line).
 *
 * Return: 0, or -1 for a line that doesn't read.
 */
static int hostScriptCommand(struct HostScript *script, const char *rest)
{
    struct UacCommand command = { UACCMD_CODES, 0, { { NULL, 0, 0 } } };
    char verb[8] = "";
    char text[64];
    char line[HOST_SCRIPT_LINE];

    /* the line alone: a verb that looks for a word must not find it in a later line */
    snprintf(line, sizeof(line), "%.*s", (int) strcspn(rest, "\n"), rest);
    sscanf(line, "%7s", verb);
    for(ULONG i = 0; i < CLS_COUNT(ScriptSpecials); i++)
    {
        if(!strcmp(verb, ScriptSpecials[i].hsp_Verb))
        {
            return ScriptSpecials[i].hsp_Run(script, line);
        }
    }
    if(!hostScriptReadControls(script, line, &command) && !hostScriptReadBands(script, line, &command) &&
       !hostScriptReadStatus(script, line, &command) && !hostScriptRead(script, line, &command))
    {
        return -1;
    }
    LONG result = uacBindingCommand(script->hsc_Binding, &command);

    if((command.ucd_Code == UACCMD_STATUS) && !result)
    {
        uacDiagSnapshot(&script->hsc_Status, &script->hsc_Snapshot);
    }
    hostScriptKeepPair(script, &command, result);
    if(script->hsc_Pair)
    {
        hostInterruptRun(script->hsc_Pair->uop_Interrupt);
    }
    snprintf(text, sizeof(text), "%s %ld rate %ld\n", verb, (long) result,
             (long) hostScriptAnswerReading(script, verb, &command));
    clsStrBufText(script->hsc_StrBuf, text);
    return 0;
}

/**
 * uac_host_pair() - Bind a set, then run a script of pair commands (design
 * §8.5, §10.3), and report it.
 * @text: the set's text.
 * @length: its length.
 * @scenario: the device's rules, or NULL.
 * @script: one command per line (hostScriptCommand()).
 * @failIso: RT-ISO handlers can't be allocated.
 * @out: "== results", "== requests" (after the bind), "== dump", "== log" and
 *       "== released" sections.
 * @size: the size of @out.
 *
 * Return: the length of the report, or -1 with the complaint in @out.
 */
int uac_host_pair(const char *text, int length, const char *scenario, const char *script, int failIso, char *out,
                  int size)
{
    struct HostBound bound;
    struct ClsStrBuf strbuf;

    if(hostScriptBound(text, length, scenario, out, size, &bound))
    {
        return -1;
    }
    static struct HostScript state;
    ULONG bindLog = bound.hb_World->hw_Device.hd_Log.csb_Needed;

    memset(&state, 0, sizeof(state));
    state.hsc_Binding = &bound.hb_Binding;
    state.hsc_StrBuf = &strbuf;
    clsStrBufBegin(&state.hsc_Status, state.hsc_StatusText, sizeof(state.hsc_StatusText));

    bound.hb_World->hw_FailIso = failIso ? TRUE : FALSE;
    clsStrBufBegin(&strbuf, out, (ULONG) size);
    hostSection(&strbuf, "results");
    for(const char *line = script; line && *line; line = strchr(line, '\n') ? strchr(line, '\n') + 1 : NULL)
    {
        if(hostScriptCommand(&state, line))
        {
            hostBindClose(&bound);
            return hostError(out, size, "a command script line does not read");
        }
    }
    hostSection(&strbuf, "status");
    clsStrBufText(&strbuf, state.hsc_StatusText);
    hostSection(&strbuf, "requests");
    clsStrBufText(&strbuf, bound.hb_World->hw_Device.hd_LogText + bindLog);
    hostSection(&strbuf, "dump");
    hostDump(&bound, 0, &strbuf);
    hostBindRelease(&bound);
    hostSection(&strbuf, "log");
    clsStrBufText(&strbuf, bound.hb_World->hw_LogText);
    hostSection(&strbuf, "released");
    hostReleased(&bound, &strbuf);
    hostWorldClose(bound.hb_World);
    return (int) strbuf.csb_Needed;
}

/**
 * uac_host_bus() - Bind a set and run its playback stream on the simulated
 * bus (test-strategy §8).
 * @text: the set's text.
 * @length: its length.
 * @config: the run's "key=value" words: interface, rate, seconds, ppm,
 *          player, latency, fail, feedbackshift, skip.
 * @out: the results, "key=value" words, or the complaint.
 * @size: the size of @out.
 *
 * Return: the length of the results, or -1 with the complaint in @out.
 */
int uac_host_bus(const char *text, int length, const char *config, char *out, int size)
{
    struct HostBound bound;

    if(hostBindLoad(text, length, out, size, &bound))
    {
        return -1;
    }
    int used = hostBusRun(&bound.hb_Binding, config, out, size);

    hostBindClose(&bound);
    return used;
}

/**
 * hostReleased() - Write what is left after the release: blocks not freed,
 * sets not given back, AHI still open, modes left in its database, and the
 * set's replies no request used.
 * @bound: the world, its binding released.
 * @strbuf: the string buffer.
 */
static void hostReleased(const struct HostBound *bound, struct ClsStrBuf *strbuf)
{
    const struct HostWorld *world = bound->hb_World;
    char text[160];

    snprintf(text, sizeof(text), "blocks %lu\ngathered %ld\nahi %ld\nmodes %lu\nlistening %ld\niso %ld\n",
             (unsigned long) world->hw_BlockCount, (long) world->hw_Gathered, (long) world->hw_AhiOpen,
             (unsigned long) world->hw_ModeCount, (long) world->hw_Listening, (long) world->hw_IsoHandlers);
    clsStrBufText(strbuf, text);
    hostDeviceUnused(&world->hw_Device, strbuf);
}

/**
 * hostCommands() - Send what a binding must refuse, and what a dying one
 * still serves: a code the table lacks while ready, then a control list and
 * a dump while dying; release it on the way.
 * @bound: the world and binding.
 * @strbuf: where "unknown <result>", "dying <result>" and "dying_dump <result>"
 *        go.
 */
static void hostCommands(struct HostBound *bound, struct ClsStrBuf *strbuf)
{
    struct UacCommand command = { UACCMD_CODES, 0, { { NULL, 0, 0 } } };
    char text[48];

    hostSection(strbuf, "commands");
    if(bound->hb_Binding.ub_State == UACB_READY)
    {
        snprintf(text, sizeof(text), "unknown %ld\n", (long) uacBindingCommand(&bound->hb_Binding, &command));
        clsStrBufText(strbuf, text);
        uacBindingEvent(&bound->hb_Binding, UACBE_RELEASE);
        command.ucd_Code = UACCMD_CTRL_LIST;
        snprintf(text, sizeof(text), "dying %ld\n", (long) uacBindingCommand(&bound->hb_Binding, &command));
        clsStrBufText(strbuf, text);
        command.ucd_Code = UACCMD_DUMP;
        snprintf(text, sizeof(text), "dying_dump %ld\n", (long) uacBindingCommand(&bound->hb_Binding, &command));
        clsStrBufText(strbuf, text);
        uacRelease(&bound->hb_Binding);
    }
    snprintf(text, sizeof(text), "state %s\n", UacBindingStateNames[bound->hb_Binding.ub_State]);
    clsStrBufText(strbuf, text);
}

/**
 * uac_host_bind() - Bind a set on the simulated device under a scenario,
 * dump, release, and report it all (test-strategy §7).
 * @text: the set's text.
 * @length: its length.
 * @scenario: the device's rules, or NULL.
 * @unit: the unit the glue chose.
 * @failAllocation: the allocation that fails, from 1; 0 for none.
 * @modeLimit: how many modes AHI takes.
 * @failAhi: ahi.device fails to open.
 * @failStatus: the status listener fails to start.
 * @messages: status messages served after publishing, one per line in hex,
 *            or NULL.
 * @protocol: the AudioControl interface's protocol code as the glue gives
 *            it, or -1 for the one the set's interface has.
 * @flags: UACDUMPF_* flags for the dump.
 * @out: "== result", "== dump", "== commands", "== log", "== requests",
 *       "== modes" and "== released" sections.
 * @size: the size of @out.
 *
 * Return: the length of the report, or -1 with the complaint in @out.
 */
int uac_host_bind(const char *text, int length, const char *scenario, int unit, int failAllocation, int modeLimit,
                  int failAhi, int failStatus, const char *messages, int protocol, int flags, char *out, int size)
{
    struct HostBindOptions options = { scenario, messages, (ULONG) failAllocation, (ULONG) modeLimit, (UBYTE) unit,
                                       protocol, (BOOL) failAhi, (BOOL) failStatus };
    struct HostBound bound;
    struct ClsStrBuf strbuf;
    char result[32];

    if(hostBindOpen(text, length, &options, out, size, &bound))
    {
        hostBindClose(&bound);
        return -1;
    }
    clsStrBufBegin(&strbuf, out, (ULONG) size);
    hostSection(&strbuf, "result");
    snprintf(result, sizeof(result), "%ld\n", (long) bound.hb_Error);
    clsStrBufText(&strbuf, result);
    hostSection(&strbuf, "dump");
    if(!bound.hb_Error)
    {
        hostDump(&bound, flags, &strbuf);
    }
    hostCommands(&bound, &strbuf);
    hostSection(&strbuf, "log");
    clsStrBufText(&strbuf, bound.hb_World->hw_LogText);
    hostSection(&strbuf, "requests");
    clsStrBufText(&strbuf, bound.hb_World->hw_Device.hd_LogText);
    hostSection(&strbuf, "modes");
    clsStrBufText(&strbuf, bound.hb_World->hw_AhiText);
    hostSection(&strbuf, "released");
    hostReleased(&bound, &strbuf);
    hostWorldClose(bound.hb_World);
    return (int) strbuf.csb_Needed;
}

/* What the walk entry point's visitor does */
struct HostWalk
{
    struct ClsStrBuf *hw_StrBuf;
    LONG hw_Pin;             /* the pin selectors answer, 0 for all */
    UBYTE hw_StopAt;         /* the ID to stop at, 0 for none */
};

/**
 * hostVisit() - Record a visited entity; stop at the chosen ID, follow the
 * chosen pin of selectors.
 * @context: the HostWalk.
 * @entity: the entity visited.
 * @from: the entity whose edge led here, or NULL.
 *
 * Return: the visitor's answer.
 */
static LONG hostVisit(APTR context, const struct UacEntity *entity, const struct UacEntity *from)
{
    struct HostWalk *walk = context;
    BOOL selector = (entity->ue_Kind == UACE_SELECTOR) || (entity->ue_Kind == UACE_CLOCK_SELECTOR);

    clsStrBufDecimal(walk->hw_StrBuf, from ? from->ue_ID : 0);
    clsStrBufChar(walk->hw_StrBuf, '>');
    clsStrBufDecimal(walk->hw_StrBuf, entity->ue_ID);
    clsStrBufChar(walk->hw_StrBuf, ' ');
    if(entity->ue_ID == walk->hw_StopAt)
    {
        return UACG_STOP;
    }
    return selector ? walk->hw_Pin : UACG_FOLLOW_ALL;
}

/**
 * uac_host_walk() - Parse a set and walk its graph from an entity.
 * @text: the set's text.
 * @length: its length.
 * @start: the ID to start from.
 * @direction: a UACG_* direction.
 * @policy: a UACG_LOOP_* policy.
 * @pin: the pin selectors answer, 0 for all.
 * @stopAt: an ID to stop at, 0 for none.
 * @out: "from>id" per visit, then "= done", "= stopped" or "= loop".
 * @size: the size of @out.
 *
 * Return: the length of the text, or -1 with the reader's complaint.
 */
int uac_host_walk(const char *text, int length, int start, int direction, int policy, int pin, int stopAt, char *out,
                  int size)
{
    static const char *const Results[] = { "= done", "= stopped", "= loop" };
    struct HostBound bound;
    struct ClsStrBuf strbuf;
    struct HostWalk walk = { &strbuf, pin, (UBYTE) stopAt };
    struct UacVisitor visitor = { hostVisit, (UBYTE) direction, (UBYTE) policy };

    if(hostBindLoad(text, length, out, size, &bound))
    {
        return -1;
    }
    clsStrBufBegin(&strbuf, out, (ULONG) size);
    clsStrBufText(&strbuf, Results[uacGraphWalk(bound.hb_Binding.ub_Function, (UBYTE) start, &visitor, &walk)]);
    hostBindClose(&bound);
    return (int) strbuf.csb_Needed;
}

/**
 * hostAltCluster() - Find an alternate's cluster in a bound model.
 * @function: the model.
 * @alt: the alternate's index in uf_Alts.
 *
 * Return: the cluster, or NULL for no such alternate or a format without one.
 */
static const struct UacCluster *hostAltCluster(const struct UacFunction *function, int alt)
{
    if((alt < 0) || (alt >= function->uf_AltCount))
    {
        return NULL;
    }
    return uacFindCluster(function, function->uf_Alts[alt].ua_Format.ufo_Cluster);
}

/**
 * uac_host_find_control() - Bind a set and find a control row in its model.
 * @text: the set's text.
 * @length: its length.
 * @entity: the entity ID.
 * @kind: a UACC_* kind.
 * @channel: the channel, 0 for the master.
 * @out: the row found as "<entity> <kind> <channel> <access>", or "none".
 * @size: the size of @out.
 *
 * Return: the length of the text, or -1 with the complaint in @out.
 */
int uac_host_find_control(const char *text, int length, int entity, int kind, int channel, char *out, int size)
{
    struct HostBound bound;
    struct ClsStrBuf strbuf;

    if(hostBindLoad(text, length, out, size, &bound))
    {
        return -1;
    }
    const struct UacControl *control = uacFindControl(bound.hb_Binding.ub_Function, (UBYTE) entity,
                                                      (enum UacControlKind) kind, (UWORD) channel);

    clsStrBufBegin(&strbuf, out, (ULONG) size);
    if(control)
    {
        clsStrBufDecimal(&strbuf, control->uct_Entity);
        clsStrBufChar(&strbuf, ' ');
        clsStrBufDecimal(&strbuf, control->uct_Kind);
        clsStrBufChar(&strbuf, ' ');
        clsStrBufDecimal(&strbuf, control->uct_Channel);
        clsStrBufChar(&strbuf, ' ');
        clsStrBufDecimal(&strbuf, control->uct_Access);
    }
    else
    {
        clsStrBufText(&strbuf, "none");
    }
    hostBindClose(&bound);
    return (int) strbuf.csb_Needed;
}

/**
 * hostAltLoad() - Bind a set's text and find an alternate's cluster in it,
 * for the lookups of one cluster.
 * @text: the set's text.
 * @length: its length.
 * @alt: the alternate's index in uf_Alts.
 * @out: where a complaint goes.
 * @size: the size of @out.
 * @bound: the world and binding, to be closed with hostBindClose().
 *
 * Return: the cluster, or NULL with the complaint in @out and nothing left
 * to close.
 */
static const struct UacCluster *hostAltLoad(const char *text, int length, int alt, char *out, int size,
                                            struct HostBound *bound)
{
    if(hostBindLoad(text, length, out, size, bound))
    {
        return NULL;
    }
    const struct UacCluster *cluster = hostAltCluster(bound->hb_Binding.ub_Function, alt);

    if(!cluster)
    {
        hostBindClose(bound);
        hostError(out, size, "no such alternate");
    }
    return cluster;
}

/**
 * uac_host_find_channel() - Bind a set and find the channel at a position in
 * an alternate's cluster.
 * @text: the set's text.
 * @length: its length.
 * @alt: the alternate's index in uf_Alts.
 * @position: a UACP_* position.
 * @out: the channel, from 0, or "none".
 * @size: the size of @out.
 *
 * Return: the length of the text, or -1 with the complaint in @out.
 */
int uac_host_find_channel(const char *text, int length, int alt, int position, char *out, int size)
{
    struct HostBound bound;
    struct ClsStrBuf strbuf;
    const struct UacCluster *cluster = hostAltLoad(text, length, alt, out, size, &bound);

    if(!cluster)
    {
        return -1;
    }
    LONG channel = uacFindChannel(cluster, (enum UacPosition) position);

    clsStrBufBegin(&strbuf, out, (ULONG) size);
    if(channel >= 0)
    {
        clsStrBufDecimal(&strbuf, channel);
    }
    else
    {
        clsStrBufText(&strbuf, "none");
    }
    hostBindClose(&bound);
    return (int) strbuf.csb_Needed;
}

/**
 * uac_host_channel_string() - Bind a set and give a channel's name string
 * index in an alternate's cluster.
 * @text: the set's text.
 * @length: its length.
 * @alt: the alternate's index in uf_Alts.
 * @channel: the channel, from 0.
 * @out: the index, 0 for none.
 * @size: the size of @out.
 *
 * Return: the length of the text, or -1 with the complaint in @out.
 */
int uac_host_channel_string(const char *text, int length, int alt, int channel, char *out, int size)
{
    struct HostBound bound;
    struct ClsStrBuf strbuf;
    const struct UacCluster *cluster = hostAltLoad(text, length, alt, out, size, &bound);

    if(!cluster)
    {
        return -1;
    }
    clsStrBufBegin(&strbuf, out, (ULONG) size);
    clsStrBufDecimal(&strbuf, uacChannelString(cluster, (ULONG) channel));
    hostBindClose(&bound);
    return (int) strbuf.csb_Needed;
}

/**
 * uac_host_wanted_strings() - Bind a set and give the string indices its
 * model names.
 * @text: the set's text.
 * @length: its length.
 * @out: the indices in decimal, lowest first, a space after each.
 * @size: the size of @out.
 *
 * Return: the length of the text, or -1 with the complaint in @out.
 */
int uac_host_wanted_strings(const char *text, int length, char *out, int size)
{
    struct HostBound bound;
    struct ClsStrBuf strbuf;
    UBYTE wanted[CLS_BIT_BYTES(UAC_STRING_INDICES)] = { 0 };

    if(hostBindLoad(text, length, out, size, &bound))
    {
        return -1;
    }
    uacWantStrings(bound.hb_Binding.ub_Function, wanted);
    clsStrBufBegin(&strbuf, out, (ULONG) size);
    for(ULONG index = 0; index < UAC_STRING_INDICES; index++)
    {
        if(clsBitTest(wanted, index))
        {
            clsStrBufDecimal(&strbuf, (LONG) index);
            clsStrBufChar(&strbuf, ' ');
        }
    }
    hostBindClose(&bound);
    return (int) strbuf.csb_Needed;
}

/**
 * hostPlanRing() - Give the ring a plan's stream gets, as the stream service
 * sets it up: the playback ring (uacPlayRingBytes()), or the capture ring.
 * @plan: the plan.
 * @passFrames: the longest pass.
 *
 * Return: bytes, without the tail.
 */
static ULONG hostPlanRing(const struct UacPlan *plan, ULONG passFrames)
{
    struct UacPlaySetup setup;

    if((plan->upl_Sync == UACY_CAPTURE) || (plan->upl_Sync == UACY_ADAPTIVE))
    {
        uacStreamCaptureSetup(plan->upl_Alt, passFrames, &setup.ups_Capture);
        return setup.ups_Capture.ucq_RingBytes;
    }
    uacStreamPlaySetup(plan, NULL, 0, passFrames, 0, &setup);
    return uacPlayRingBytes(&setup);
}

/**
 * uac_host_plan() - Parse a set and plan one of its streams.
 * @text: the set's text.
 * @length: its length.
 * @interface: the stream's interface number.
 * @rate: the rate in Hz.
 * @hifi: 1 for a HiFi or 7.1 mode.
 * @latency: a UACL_* setting.
 * @passFrames: the longest pass.
 * @out: the plan as key=value text, its stream's ring as the stream service
 *       makes it among them, or "error=N".
 * @size: the size of @out.
 *
 * Return: the length of the text, or -1 with the reader's complaint.
 */
int uac_host_plan(const char *text, int length, int interface, int rate, int hifi, int latency, int passFrames,
                  char *out, int size)
{
    static const char *const Syncs[] = { "nominal", "explicit", "implicit", "capture", "adaptive" };
    struct HostBound bound;
    struct UacPlan plan;
    struct UacPlanRequest request =
    {
        .upq_Rate = (ULONG) rate,
        .upq_HiFi = hifi ? TRUE : FALSE,
        .upq_Latency = (enum UacLatency) latency,
    };
    const struct UacStreamIf *stream = NULL;

    if(hostBindLoad(text, length, out, size, &bound))
    {
        return -1;
    }
    const struct UacFunction *function = bound.hb_Binding.ub_Function;

    for(ULONG i = 0; i < function->uf_StreamCount; i++)
    {
        stream = (function->uf_Streams[i].usi_Interface == interface) ? &function->uf_Streams[i] : stream;
    }
    LONG error = stream ? uacPlanStream(function, stream, &request, &plan) : -1;
    int used = error ? snprintf(out, (size_t) size, "error=%ld", (long) error)
                     : snprintf(out, (size_t) size,
                                "alternate=%u sync=%s partner=%d bits=%u ips=%lu nominal=%lu bus=%lu maxframes=%lu "
                                "frame=%lu span=%lu prefetch=%lu passes=%u ring=%lu lock=%lu synch=%lu synchbytes=%u",
                                plan.upl_Alt->ua_Number, Syncs[plan.upl_Sync],
                                plan.upl_Partner.usa_Stream ? plan.upl_Partner.usa_Stream->usi_Interface : -1,
                                plan.upl_Bits, (unsigned long) plan.upl_IntervalsPerSecond,
                                (unsigned long) plan.upl_Nominal, (unsigned long) plan.upl_NominalBus,
                                (unsigned long) plan.upl_MaxFrames, (unsigned long) plan.upl_FrameBytes,
                                (unsigned long) plan.upl_MaxSpan, (unsigned long) plan.upl_Prefetch,
                                plan.upl_LowWaterPasses, (unsigned long) hostPlanRing(&plan, (ULONG) passFrames),
                                (unsigned long) plan.upl_LockFrames, (unsigned long) plan.upl_Synch,
                                plan.upl_SynchBytes);
    hostBindClose(&bound);
    return used;
}

/**
 * uac_host_attr() - Parse a set, map it, and answer a GetAttr query.
 * @text: the set's text.
 * @length: its length.
 * @mode: the mode's index in the map.
 * @attribute: a UACAT_* attribute.
 * @argument: its index or frequency.
 * @topRate: the rate cap.
 * @ranges: 6 numbers, min and max in 1/256 dB per level, or NULL for none known.
 * @out: "value=N", "text=...", or "none".
 * @size: the size of @out.
 *
 * Return: the length of the text, or -1 with the reader's complaint.
 */
int uac_host_attr(const char *text, int length, int mode, int attribute, int argument, int topRate,
                  const int *ranges, char *out, int size)
{
    struct HostBound bound;
    struct UacLevelRange known[UACH_LEVELS];
    const char *name = NULL;
    LONG value = 0;

    if(hostBindLoad(text, length, out, size, &bound))
    {
        return -1;
    }
    memset(known, 0, sizeof(known));
    for(ULONG i = 0; ranges && (i < UACH_LEVELS); i++)
    {
        known[i].ulr_Min = ranges[2 * i];
        known[i].ulr_Max = ranges[2 * i + 1];
        known[i].ulr_Known = TRUE;
    }
    const struct UacPortMap *map = bound.hb_Binding.ub_Map;
    struct UacAttrQuery query = { .uaq_Function = bound.hb_Binding.ub_Function, .uaq_Map = map,
                                  .uaq_Ranges = ranges ? known : NULL, .uaq_TopRate = (ULONG) topRate,
                                  .uaq_Mode = (UacModeIndex) mode, .uaq_Attribute = (UBYTE) attribute,
                                  .uaq_Argument = argument };
    BOOL answered = map && uacAttr(&query, &value, &name);
    BOOL named = (attribute == UACAT_INPUT) || (attribute == UACAT_OUTPUT);
    int used = !answered ? snprintf(out, (size_t) size, "none")
             : named ? snprintf(out, (size_t) size, "text=%s", name)
                     : snprintf(out, (size_t) size, "value=%ld", (long) value);

    hostBindClose(&bound);
    return used;
}

#ifdef UAC_COVERAGE
void __gcov_dump(void);

/**
 * uac_host_coverage_flush() - Write the coverage counts now: they are
 * otherwise written at exit, after the report would have been made.
 */
void uac_host_coverage_flush(void)
{
    __gcov_dump();
}
#endif

/**
 * uac_host_serves() - Tell whether the class has a version for a protocol
 * code, as its glue asks before it takes an interface.
 * @protocol: an AudioControl interface's bInterfaceProtocol.
 *
 * Return: 1 if it has.
 */
int uac_host_serves(int protocol)
{
    return uacBindingServes((UBYTE) protocol) ? 1 : 0;
}

/**
 * uac_host_kind_name() - Name a control kind, as the dump does.
 * @kind: a UACC_* kind, or a number past the last.
 *
 * Return: the name.
 */
const char *uac_host_kind_name(int kind)
{
    return uacKind((UBYTE) kind)->uk_Name;
}
