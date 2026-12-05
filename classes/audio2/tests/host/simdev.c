/*
 * The simulated device (test-strategy §7): the device port's raw EP0
 * operations, answering from a descriptor set's recorded replies and a
 * scenario's rules, in virtual time. Every request, SET_INTERFACE and delay
 * goes into the request log with its time, so pacing is measured, not
 * assumed.
 *
 * A scenario is text, one rule per line, matched first to last; a rule with
 * a count stops matching once it has answered that many times:
 *
 *   get <bRequest> <wValue> <wIndex> <count|*> <hex bytes...>   a GET answers these bytes
 *   get <bRequest> <wValue> <wIndex> <count|*> !<error>         a GET fails
 *   set <bRequest> <wValue> <wIndex> <count|*> !<error>         a SET fails
 *   set <bRequest> <wValue> <wIndex> <count|*> ignore           a SET is not stored
 *   interface <number> <count|*> !<error>                       SET_INTERFACE fails
 *   interface <number> <count|*> ignore                         SET_INTERFACE works, before a later rule fails it
 *
 * Numbers are hex, errors UHIOERR_* numbers in decimal. Without a rule a GET
 * answers what a SET stored (for a 1.0 set, the SET of its attribute), else
 * the set's reply (its first bytes for a shorter request), else a stall; a
 * SET is stored.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <devices/usbhcd_common.h>

#include "host.h"
#include "model/uac_wire10.h"

#define HOST_EVERY      0xffffffffUL   /* a rule's count: always */

/**
 * hostRuleCount() - Read a rule's count: hex, or "*" for always.
 * @word: the word.
 *
 * Return: the count.
 */
static ULONG hostRuleCount(const char *word)
{
    return (word[0] == '*') ? HOST_EVERY : (ULONG) strtoul(word, NULL, 16);
}

/**
 * hostRuleAnswer() - Read a rule's answer: "!error", "ignore", or bytes.
 * @rule: the rule; its answer fields are set.
 * @rest: the text after the count.
 *
 * Return: 0, or -1 for an answer that doesn't read.
 */
static int hostRuleAnswer(struct HostRule *rule, char *rest)
{
    char *word = strtok(rest, " \t");

    if(word && (word[0] == '!'))
    {
        rule->hru_Error = (UBYTE) atoi(word + 1);
        return rule->hru_Error ? 0 : -1;
    }
    if(word && !strcmp(word, "ignore"))
    {
        rule->hru_Ignore = TRUE;
        return 0;
    }
    for(; word && (rule->hru_Length < HOST_RULE_BYTES); word = strtok(NULL, " \t"))
    {
        rule->hru_Data[rule->hru_Length++] = (UBYTE) strtoul(word, NULL, 16);
    }
    return word ? -1 : 0;
}

/**
 * hostRuleRead() - Read one scenario line into a rule.
 * @rule: the rule, cleared.
 * @line: the line; it is cut up.
 *
 * Return: 0, 1 for a blank or comment line, -1 for one that doesn't read.
 */
static int hostRuleRead(struct HostRule *rule, char *line)
{
    char verb[16];
    unsigned request = 0;
    unsigned value = 0;
    unsigned index = 0;
    char count[16];
    int used = 0;

    if(sscanf(line, "%15s", verb) != 1 || (verb[0] == '#'))
    {
        return 1;
    }
    if(!strcmp(verb, "interface") && (sscanf(line, "%*s %x %15s %n", &index, count, &used) == 2))
    {
        rule->hru_Kind = HRK_INTERFACE;
    }
    else if((!strcmp(verb, "get") || !strcmp(verb, "set")) &&
            (sscanf(line, "%*s %x %x %x %15s %n", &request, &value, &index, count, &used) == 4))
    {
        rule->hru_Kind = (verb[0] == 'g') ? HRK_GET : HRK_SET;
    }
    else
    {
        return -1;
    }
    rule->hru_Request = (UBYTE) request;
    rule->hru_Value = (UWORD) value;
    rule->hru_Index = (UWORD) index;
    rule->hru_Count = hostRuleCount(count);
    return hostRuleAnswer(rule, line + used);
}

/**
 * hostDeviceInit() - Set the simulated device up over a set and a scenario.
 * @device: the device, cleared.
 * @set: the set whose replies answer GETs.
 * @scenario: the rules, or NULL.
 * @error: where a line that doesn't read is named.
 * @errorSize: its size.
 *
 * Return: 0, or -1 with the complaint in @error.
 */
int hostDeviceInit(struct HostDevice *device, const struct UacDescSet *set, const char *scenario, char *error,
                   ULONG errorSize)
{
    const char *line = scenario ? scenario : "";

    device->hd_Set = set;
    clsStrBufBegin(&device->hd_Log, device->hd_LogText, sizeof(device->hd_LogText));
    for(int number = 1; *line; number++)
    {
        const char *end = strchr(line, '\n');
        int length = end ? (int) (end - line) : (int) strlen(line);
        char text[256];

        snprintf(text, sizeof(text), "%.*s", length, line);
        int read = (device->hd_RuleCount < HOST_RULES) ? hostRuleRead(&device->hd_Rules[device->hd_RuleCount], text)
                                                       : -1;

        if(read < 0)
        {
            snprintf(error, errorSize, "scenario line %d does not read", number);
            return -1;
        }
        device->hd_RuleCount += (read == 0) ? 1 : 0;
        line += length + (end ? 1 : 0);
    }
    return 0;
}

/**
 * hostRuleFind() - Find the first rule that still answers a request, and
 * count the answer.
 * @device: the device.
 * @kind: a HRK_* kind.
 * @request: bRequest (0 for SET_INTERFACE).
 * @value: wValue (0 for SET_INTERFACE).
 * @index: wIndex, or the interface number.
 *
 * Return: the rule, or NULL.
 */
static struct HostRule *hostRuleFind(struct HostDevice *device, enum HostRuleKind kind, UBYTE request, UWORD value,
                                     UWORD index)
{
    for(ULONG i = 0; i < device->hd_RuleCount; i++)
    {
        struct HostRule *rule = &device->hd_Rules[i];

        if(rule->hru_Count && (rule->hru_Kind == kind) && (rule->hru_Request == request) &&
           (rule->hru_Value == value) && (rule->hru_Index == index))
        {
            rule->hru_Count -= (rule->hru_Count != HOST_EVERY) ? 1 : 0;
            return rule;
        }
    }
    return NULL;
}

/**
 * hostStoredFind() - Find what a SET stored for a request. A 1.0 device's
 * GET of an attribute is its SET's code with bit 7 set, so the two name
 * one value.
 * @device: the device.
 * @setup: the request.
 *
 * Return: the stored value, or NULL.
 */
static struct HostStored *hostStoredFind(struct HostDevice *device, const struct ClsSetup *setup)
{
    UBYTE mask = (hostSetProtocol(device->hd_Set) == ADC_PROTOCOL_10) ? ADC1_REQUEST_GET : 0;

    for(ULONG i = 0; i < device->hd_StoredCount; i++)
    {
        struct HostStored *stored = &device->hd_Stored[i];

        if(((stored->hst_Request | mask) == (setup->cs_Request | mask)) && (stored->hst_Value == setup->cs_Value) &&
           (stored->hst_Index == setup->cs_Index))
        {
            return stored;
        }
    }
    return NULL;
}

/**
 * hostAnswer() - Give a GET some bytes, as many as fit.
 * @data: the request's buffer.
 * @length: its length.
 * @answer: the bytes.
 * @have: how many.
 * @actual: set to the bytes given.
 *
 * Return: 0.
 */
static LONG hostAnswer(APTR data, ULONG length, const UBYTE *answer, ULONG have, ULONG *actual)
{
    *actual = (have < length) ? have : length;
    memcpy(data, answer, *actual);
    return 0;
}

/**
 * hostReplyAnswer() - Answer a GET from the set's recorded reply, and mark
 * the reply used.
 * @device: the device.
 * @setup: the request.
 * @data: its buffer.
 * @actual: set to the bytes given.
 *
 * Return: 0, the recorded error, or a stall for a request never recorded.
 */
static LONG hostReplyAnswer(struct HostDevice *device, const struct ClsSetup *setup, APTR data, ULONG *actual)
{
    const struct UacReply *reply = uacSetFindReply(device->hd_Set, setup->cs_Request, setup->cs_Value, setup->cs_Index);

    if(!reply)
    {
        return UHIOERR_STALL;
    }
    ULONG used = (ULONG) (reply - device->hd_Set->uds_Replies);

    if(used < HOST_REPLIES)
    {
        device->hd_Used[used] = TRUE;
    }
    return reply->urp_Error ? reply->urp_Error : hostAnswer(data, setup->cs_Length, reply->urp_Data,
                                                            reply->urp_Length, actual);
}

/**
 * hostDeviceGet() - Answer a GET: a rule, else what a SET stored, else the
 * set's reply.
 * @device: the device.
 * @setup: the request.
 * @data: its buffer.
 * @actual: set to the bytes given.
 *
 * Return: 0 or a USB error.
 */
static LONG hostDeviceGet(struct HostDevice *device, const struct ClsSetup *setup, APTR data, ULONG *actual)
{
    struct HostRule *rule = hostRuleFind(device, HRK_GET, setup->cs_Request, setup->cs_Value, setup->cs_Index);

    if(rule)
    {
        return rule->hru_Error ? rule->hru_Error : hostAnswer(data, setup->cs_Length, rule->hru_Data,
                                                               rule->hru_Length, actual);
    }
    struct HostStored *stored = hostStoredFind(device, setup);

    return stored ? hostAnswer(data, setup->cs_Length, stored->hst_Data, stored->hst_Length, actual)
                  : hostReplyAnswer(device, setup, data, actual);
}

/**
 * hostDeviceSet() - Take a SET: a rule's failure, else store it.
 * @device: the device.
 * @setup: the request.
 * @data: its data stage.
 * @actual: set to the bytes taken.
 *
 * Return: 0 or a USB error.
 */
static LONG hostDeviceSet(struct HostDevice *device, const struct ClsSetup *setup, APTR data, ULONG *actual)
{
    struct HostRule *rule = hostRuleFind(device, HRK_SET, setup->cs_Request, setup->cs_Value, setup->cs_Index);
    struct HostStored *stored = hostStoredFind(device, setup);

    if(rule && rule->hru_Error)
    {
        return rule->hru_Error;
    }
    *actual = setup->cs_Length;
    if(!stored && !rule && (device->hd_StoredCount < HOST_STORED))
    {
        stored = &device->hd_Stored[device->hd_StoredCount++];
    }
    if(stored && !rule)
    {
        stored->hst_Request = setup->cs_Request;
        stored->hst_Value = setup->cs_Value;
        stored->hst_Index = setup->cs_Index;
        stored->hst_Length = (setup->cs_Length < HOST_RULE_BYTES) ? setup->cs_Length : HOST_RULE_BYTES;
        memcpy(stored->hst_Data, data, stored->hst_Length);
    }
    return 0;
}

/**
 * hostLogResult() - End a log line with how a request went.
 * @device: the device.
 * @error: 0 or the USB error.
 * @actual: the bytes moved.
 */
static void hostLogResult(struct HostDevice *device, LONG error, ULONG actual)
{
    char text[32];

    if(error)
    {
        snprintf(text, sizeof(text), " -> !%ld\n", (long) error);
    }
    else
    {
        snprintf(text, sizeof(text), " -> %lu\n", (unsigned long) actual);
    }
    clsStrBufText(&device->hd_Log, text);
}

/**
 * hostDeviceRequest() - The device port's raw control request.
 * @context: the HostWorld.
 * @setup: the request.
 * @data: its data stage.
 * @actual: set to the bytes moved.
 *
 * Return: 0 or a USB error.
 */
static LONG hostDeviceRequest(APTR context, const struct ClsSetup *setup, APTR data, ULONG *actual)
{
    struct HostDevice *device = &((struct HostWorld *) context)->hw_Device;
    BOOL in = (setup->cs_RequestType & URTF_IN) ? TRUE : FALSE;
    char text[64];

    *actual = 0;
    LONG error = in ? hostDeviceGet(device, setup, data, actual) : hostDeviceSet(device, setup, data, actual);

    snprintf(text, sizeof(text), "%6lu %s %02x %02x %04x %04x %u", (unsigned long) device->hd_Time, in ? "get" : "set",
             setup->cs_RequestType, setup->cs_Request, setup->cs_Value, setup->cs_Index, setup->cs_Length);
    clsStrBufText(&device->hd_Log, text);
    hostLogResult(device, error, *actual);
    return error;
}

/**
 * hostDeviceAlternate() - The device port's SET_INTERFACE.
 * @context: the HostWorld.
 * @interface: the interface.
 * @alternate: the alternate setting.
 *
 * Return: 0 or a rule's USB error.
 */
static LONG hostDeviceAlternate(APTR context, UBYTE interface, UBYTE alternate)
{
    struct HostDevice *device = &((struct HostWorld *) context)->hw_Device;
    struct HostRule *rule = hostRuleFind(device, HRK_INTERFACE, 0, 0, interface);
    LONG error = rule ? rule->hru_Error : 0;
    char text[64];

    snprintf(text, sizeof(text), "%6lu interface %u alternate %u", (unsigned long) device->hd_Time, interface,
             alternate);
    clsStrBufText(&device->hd_Log, text);
    hostLogResult(device, error, 0);
    return error;
}

/**
 * hostDeviceDelay() - The device port's delay: virtual time passes.
 * @context: the HostWorld.
 * @milliseconds: how long.
 */
static void hostDeviceDelay(APTR context, ULONG milliseconds)
{
    struct HostDevice *device = &((struct HostWorld *) context)->hw_Device;
    char text[48];

    snprintf(text, sizeof(text), "%6lu delay %lu\n", (unsigned long) device->hd_Time, (unsigned long) milliseconds);
    clsStrBufText(&device->hd_Log, text);
    device->hd_Time += milliseconds;
}

const struct ClsEp0Ops HostDeviceOps = { hostDeviceRequest, hostDeviceAlternate, hostDeviceDelay };

/**
 * hostDeviceUnused() - Write the set's replies no GET asked for, one per
 * line.
 * @device: the device.
 * @strbuf: the string buffer.
 */
void hostDeviceUnused(const struct HostDevice *device, struct ClsStrBuf *strbuf)
{
    for(ULONG i = 0; (i < device->hd_Set->uds_ReplyCount) && (i < HOST_REPLIES); i++)
    {
        const struct UacReply *reply = &device->hd_Set->uds_Replies[i];
        char text[48];

        if(!device->hd_Used[i])
        {
            snprintf(text, sizeof(text), "unused %02x %04x %04x\n", reply->urp_Request, reply->urp_Value,
                     reply->urp_Index);
            clsStrBufText(strbuf, text);
        }
    }
}
