/*
 * Entry points for the settings chunks: a struct described as "name=value"
 * text in and its chunk out, a chunk in and the struct as text out. The
 * fields are named here, by the structs' members, for the tests: the class
 * itself stores each struct as it is in memory.
 */

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "settings/uac_settings.h"

#define HOST_VALUES_MAX 64
#define HOST_DIRTY_PAD  0xff     /* what the adapter leaves in a struct's padding, for the writer to clear */

/* A struct member a test names: a number of 1, 2 or 4 bytes, or a byte array */
struct HostField
{
    const char *hf_Name;     /* the member's name */
    size_t hf_Offset;        /* bytes into the struct */
    size_t hf_Size;          /* its bytes */
    int hf_Number;           /* a number; 0: a byte array */
};

#define HOST_FIELD(type, member, number) { #member, offsetof(struct type, member), \
                                           sizeof(((struct type *) 0)->member), number }

static const struct HostField DefaultsFields[] =
{
    HOST_FIELD(UacDefaults, udf_TopRate, 1),
    HOST_FIELD(UacDefaults, udf_Latency, 1),
};

static const struct HostField DeviceFields[] =
{
    HOST_FIELD(UacDeviceSettings, usg_ForcedOn, 1),
    HOST_FIELD(UacDeviceSettings, usg_ForcedOff, 1),
    HOST_FIELD(UacDeviceSettings, usg_TopRate, 1),
    HOST_FIELD(UacDeviceSettings, usg_Clock, 0),
    HOST_FIELD(UacDeviceSettings, usg_Latency, 1),
    HOST_FIELD(UacDeviceSettings, usg_RequestPause, 1),
    HOST_FIELD(UacDeviceSettings, usg_InterfacePause, 1),
    HOST_FIELD(UacDeviceSettings, usg_Unit, 1),
};

/* Either of the two settings structs, initialised as its reader would */
union HostSettings
{
    struct UacDefaults hs_Defaults;
    struct UacDeviceSettings hs_Device;
};

/**
 * hostFields() - Give a chunk's struct's fields, in memory order.
 * @id: UAC_CHUNK_DEFAULTS or UAC_CHUNK_DEVICE.
 * @count: set to how many.
 *
 * Return: the fields, or NULL for another ID.
 */
static const struct HostField *hostFields(ULONG id, size_t *count)
{
    if(id == UAC_CHUNK_DEFAULTS)
    {
        *count = sizeof(DefaultsFields) / sizeof(DefaultsFields[0]);
        return DefaultsFields;
    }
    *count = (id == UAC_CHUNK_DEVICE) ? sizeof(DeviceFields) / sizeof(DeviceFields[0]) : 0;
    return *count ? DeviceFields : NULL;
}

/**
 * hostNumberPut() - Store a number in a member of 1, 2 or 4 bytes.
 * @member: the member.
 * @size: its bytes.
 * @value: the value; what doesn't fit is dropped.
 */
static void hostNumberPut(UBYTE *member, size_t size, ULONG value)
{
    UBYTE byte = (UBYTE) value;
    UWORD word = (UWORD) value;

    switch(size)
    {
        case 1:
            memcpy(member, &byte, size);
            break;

        case 2:
            memcpy(member, &word, size);
            break;

        default:
            memcpy(member, &value, sizeof(value));
            break;
    }
}

/**
 * hostNumberGet() - Read a number from a member of 1, 2 or 4 bytes.
 * @member: the member.
 * @size: its bytes.
 *
 * Return: the value.
 */
static ULONG hostNumberGet(const UBYTE *member, size_t size)
{
    UWORD word = 0;
    ULONG value = 0;

    switch(size)
    {
        case 1:
            return member[0];

        case 2:
            memcpy(&word, member, sizeof(word));
            return word;

        default:
            memcpy(&value, member, sizeof(value));
            return value;
    }
}

/**
 * hostFieldSet() - Set a struct's field from text.
 * @field: the field.
 * @base: the struct.
 * @text: the value: a number, or for a byte array comma-separated bytes.
 */
static void hostFieldSet(const struct HostField *field, UBYTE *base, const char *text)
{
    UBYTE *member = base + field->hf_Offset;

    if(field->hf_Number)
    {
        hostNumberPut(member, field->hf_Size, (ULONG) strtoul(text, NULL, 0));
        return;
    }
    for(size_t i = 0; (i < field->hf_Size) && *text; i++)
    {
        char *next;

        member[i] = (UBYTE) strtoul(text, &next, 0);
        text = (*next == ',') ? next + 1 : next;
    }
}

/**
 * hostFieldPrint() - Write a struct's field as "name=value".
 * @field: the field.
 * @base: the struct.
 * @out: where the text goes.
 * @size: the room there.
 *
 * Return: the characters written.
 */
static int hostFieldPrint(const struct HostField *field, const UBYTE *base, char *out, int size)
{
    const UBYTE *member = base + field->hf_Offset;
    int used = snprintf(out, (size_t) size, "%s=", field->hf_Name);

    if(field->hf_Number)
    {
        return used + snprintf(out + used, (size_t) (size - used), "%lu ",
                               (unsigned long) hostNumberGet(member, field->hf_Size));
    }
    for(size_t i = 0; i < field->hf_Size; i++)
    {
        used += snprintf(out + used, (size_t) (size - used), (i + 1 < field->hf_Size) ? "%u," : "%u ", member[i]);
    }
    return used;
}

/**
 * hostAssign() - Apply "name=value" assignments to a struct.
 * @fields: its fields.
 * @count: how many.
 * @base: the struct.
 * @assignments: blank-separated assignments.
 */
static void hostAssign(const struct HostField *fields, size_t count, UBYTE *base, const char *assignments)
{
    char copy[1024];

    snprintf(copy, sizeof(copy), "%s", assignments);
    for(char *item = strtok(copy, " "); item; item = strtok(NULL, " "))
    {
        char *equals = strchr(item, '=');

        for(size_t i = 0; equals && (i < count); i++)
        {
            if(!strncmp(item, fields[i].hf_Name, (size_t) (equals - item)) && !fields[i].hf_Name[equals - item])
            {
                hostFieldSet(&fields[i], base, equals + 1);
            }
        }
    }
}

/**
 * uac_host_settings_write() - Write a defaults or device chunk from its
 * built-in values changed by assignments.
 * @id: UAC_CHUNK_DEFAULTS or UAC_CHUNK_DEVICE.
 * @assignments: "name=value" items.
 * @out: the chunk.
 * @room: the room there.
 *
 * Return: the chunk's size; nothing is written when @room is smaller.
 */
int uac_host_settings_write(ULONG id, const char *assignments, UBYTE *out, int room)
{
    union HostSettings settings;
    struct UacDefaultsChunk defaults;
    struct UacDeviceChunk device;
    size_t count;
    const struct HostField *fields = hostFields(id, &count);
    const void *chunk = (id == UAC_CHUNK_DEFAULTS) ? (const void *) &defaults : (const void *) &device;
    size_t size = (id == UAC_CHUNK_DEFAULTS) ? sizeof(defaults) : sizeof(device);

    if(id == UAC_CHUNK_DEFAULTS)
    {
        uacDefaultsInit(&settings.hs_Defaults);
        hostAssign(fields, count, (UBYTE *) &settings, assignments);
        /* padding as a caller may leave it: the chunk has it 0 */
        memset(settings.hs_Defaults.udf_Pad, HOST_DIRTY_PAD, sizeof(settings.hs_Defaults.udf_Pad));
        uacWriteDefaults(&settings.hs_Defaults, &defaults);
    }
    else
    {
        uacDeviceSettingsInit(&settings.hs_Device);
        hostAssign(fields, count, (UBYTE *) &settings, assignments);
        uacWriteDeviceSettings(&settings.hs_Device, &device);
    }
    if((size_t) room >= size)
    {
        memcpy(out, chunk, size);
    }
    return (int) size;
}

/**
 * uac_host_settings_read() - Read a defaults or device chunk and write the
 * struct as "name=value" items.
 * @id: UAC_CHUNK_DEFAULTS or UAC_CHUNK_DEVICE.
 * @chunk: the chunk, or NULL.
 * @length: its length.
 * @out: the text.
 * @size: the room there.
 */
void uac_host_settings_read(ULONG id, const UBYTE *chunk, int length, char *out, int size)
{
    union HostSettings settings;
    size_t count;
    const struct HostField *fields = hostFields(id, &count);
    int used = 0;

    if(id == UAC_CHUNK_DEFAULTS)
    {
        uacReadDefaults(chunk, (ULONG) length, &settings.hs_Defaults);
    }
    else
    {
        uacReadDeviceSettings(chunk, (ULONG) length, &settings.hs_Device);
    }
    out[0] = 0;
    for(size_t i = 0; i < count; i++)
    {
        used += hostFieldPrint(&fields[i], (const UBYTE *) &settings, out + used, size - used);
    }
}

/**
 * uac_host_values_write() - Write a values chunk from value records.
 * @records: per record "entity kind channel value [band]", records separated
 *           by ';'; no band is 0.
 * @out: the chunk.
 * @room: the room there.
 *
 * Return: the chunk's size; nothing is written when @room is smaller.
 */
int uac_host_values_write(const char *records, UBYTE *out, int room)
{
    struct UacValue values[HOST_VALUES_MAX];
    ULONG count = 0;

    for(const char *at = records; *at && (count < HOST_VALUES_MAX); count++)
    {
        unsigned entity, kind, channel;
        unsigned band = 0;
        long value;
        int used = 0;
        int banded = 0;

        sscanf(at, "%u %u %u %ld%n", &entity, &kind, &channel, &value, &used);
        at += used;
        if((*at == ' ') && (sscanf(at, " %u%n", &band, &banded) == 1))
        {
            at += banded;
        }
        struct UacValue record = { .uvr_Value = (LONG) value, .uvr_Channel = (UWORD) channel,
                                   .uvr_Entity = (UBYTE) entity, .uvr_Kind = (UBYTE) kind, .uvr_Band = (UBYTE) band };

        values[count] = record;
        /* padding as a caller may leave it: the chunk has it 0 */
        memset(values[count].uvr_Pad, HOST_DIRTY_PAD, sizeof(values[count].uvr_Pad));
        at += (*at == ';') ? 1 : 0;
    }
    ULONG size = uacValuesSize(count);

    if((ULONG) room >= size)
    {
        uacWriteValues(values, count, (struct UacValuesChunk *) out);
    }
    return (int) size;
}

/**
 * uac_host_values_read() - Read a values chunk into "entity kind channel
 * value band" records separated by ';'.
 * @chunk: the chunk.
 * @length: its length.
 * @out: the text.
 * @size: the room there.
 *
 * Return: the records read.
 */
int uac_host_values_read(const UBYTE *chunk, int length, char *out, int size)
{
    struct UacValue values[HOST_VALUES_MAX];
    ULONG count = uacReadValues(chunk, (ULONG) length, values, HOST_VALUES_MAX);
    int used = 0;

    out[0] = 0;
    for(ULONG i = 0; i < count; i++)
    {
        used += snprintf(out + used, (size_t) (size - used), "%s%u %u %u %ld %u", i ? ";" : "", values[i].uvr_Entity,
                         values[i].uvr_Kind, values[i].uvr_Channel, (long) values[i].uvr_Value, values[i].uvr_Band);
    }
    return (int) count;
}

/**
 * uac_host_settings_layout() - Describe a settings struct's fields as the
 * chunk holds them.
 * @id: UAC_CHUNK_DEFAULTS or UAC_CHUNK_DEVICE.
 * @out: "name offset size" per field, a ';' between fields.
 * @size: the room there.
 *
 * Return: the fields, or -1 for another ID.
 */
int uac_host_settings_layout(ULONG id, char *out, int size)
{
    size_t count = 0;
    const struct HostField *fields = hostFields(id, &count);
    int used = 0;

    if(!fields)
    {
        return -1;
    }
    out[0] = 0;
    for(size_t i = 0; i < count; i++)
    {
        used += snprintf(out + used, (size_t) (size - used), "%s%s %zu %zu", i ? ";" : "", fields[i].hf_Name,
                         fields[i].hf_Offset, fields[i].hf_Size);
    }
    return (int) count;
}
