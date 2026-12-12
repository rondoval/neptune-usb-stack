/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: settings chunks
 *----------------------------------------------------------------------------
 * Pure (uac_settings.h, design §14.2). A chunk is its struct as it is in
 * memory, after a header: writing fills the header and copies the struct,
 * reading copies what the chunk holds over the defaults, then checks the
 * values the class acts on.
 */

#include <string.h>

#include "settings/uac_settings.h"

/* The class defaults' built-in values: the latency also for one a chunk holds
   that this class doesn't know */
static const struct UacDefaults BuiltInDefaults = { .udf_TopRate = UAC_TOP_RATE, .udf_Latency = UACL_NORMAL };

/**
 * uacChunkData() - Find a chunk's data, checking its ID. A length that
 * claims more than was stored is cut to what was.
 * @chunk: the chunk as stored, or NULL for none.
 * @length: the bytes stored.
 * @id: the ID it must have.
 * @bytes: set to the data's length.
 *
 * Return: the data, or NULL for no chunk, one shorter than a header, or
 * another one.
 */
static const UBYTE *uacChunkData(const void *chunk, ULONG length, ULONG id, ULONG *bytes)
{
    struct UacChunkHeader header;

    if(!chunk || (length < sizeof(header)))
    {
        return NULL;
    }
    memcpy(&header, chunk, sizeof(header));
    if(header.uch_ID != id)
    {
        return NULL;
    }
    *bytes = (header.uch_Length < length - sizeof(header)) ? header.uch_Length : length - sizeof(header);
    return (const UBYTE *) chunk + sizeof(header);
}

/**
 * uacReadChunk() - Copy a chunk's data over a struct holding its defaults,
 * as many bytes as both have: an older, shorter chunk leaves the fields it
 * lacks at their defaults, and a newer, longer one gives the fields this
 * class knows.
 * @chunk: the chunk, or NULL for none.
 * @length: the bytes stored.
 * @id: the chunk ID.
 * @out: the struct, holding its defaults.
 * @size: its size.
 */
static void uacReadChunk(const void *chunk, ULONG length, ULONG id, void *out, ULONG size)
{
    ULONG bytes = 0;
    const UBYTE *data = uacChunkData(chunk, length, id, &bytes);

    if(data)
    {
        memcpy(out, data, (bytes < size) ? bytes : size);
    }
}

/**
 * uacDefaultsInit() - Give the class defaults their built-in values.
 * @defaults: the defaults.
 */
void uacDefaultsInit(struct UacDefaults *defaults)
{
    *defaults = BuiltInDefaults;
}

/**
 * uacDeviceSettingsInit() - Give a device's settings their built-in values:
 * the class defaults, automatic clocks, the table's fixes, no unit yet.
 * @settings: the settings.
 */
void uacDeviceSettingsInit(struct UacDeviceSettings *settings)
{
    memset(settings, 0, sizeof(*settings));
    settings->usg_RequestPause = UACQ_PAUSE_BUILT_IN;
    settings->usg_InterfacePause = UACQ_PAUSE_BUILT_IN;
    settings->usg_Unit = UAC_UNIT_NONE;
}

/**
 * uacWriteDefaults() - Make the class defaults' chunk (UA2D), its padding 0,
 * so a field later put there reads as 0 from it.
 * @defaults: the defaults.
 * @chunk: the chunk.
 */
void uacWriteDefaults(const struct UacDefaults *defaults, struct UacDefaultsChunk *chunk)
{
    chunk->udc_Header.uch_ID = UAC_CHUNK_DEFAULTS;
    chunk->udc_Header.uch_Length = sizeof(chunk->udc_Defaults);
    chunk->udc_Defaults = *defaults;
    memset(chunk->udc_Defaults.udf_Pad, 0, sizeof(chunk->udc_Defaults.udf_Pad));
}

/**
 * uacReadDefaults() - Read the class defaults from their chunk (UA2D).
 * @chunk: the chunk, or NULL for none stored.
 * @length: its length.
 * @defaults: the defaults; built-in values for what the chunk lacks, and for
 *            a latency this class doesn't know (a newer class's, or none).
 */
void uacReadDefaults(const void *chunk, ULONG length, struct UacDefaults *defaults)
{
    uacDefaultsInit(defaults);
    uacReadChunk(chunk, length, UAC_CHUNK_DEFAULTS, defaults, sizeof(*defaults));
    if((defaults->udf_Latency == UACL_DEFAULT) || (defaults->udf_Latency > UACL_SAFE))
    {
        defaults->udf_Latency = BuiltInDefaults.udf_Latency;
    }
}

/**
 * uacWriteDeviceSettings() - Make a device's settings' chunk (UA2S).
 * @settings: the settings.
 * @chunk: the chunk.
 */
void uacWriteDeviceSettings(const struct UacDeviceSettings *settings, struct UacDeviceChunk *chunk)
{
    chunk->udk_Header.uch_ID = UAC_CHUNK_DEVICE;
    chunk->udk_Header.uch_Length = sizeof(chunk->udk_Settings);
    chunk->udk_Settings = *settings;
}

/**
 * uacReadDeviceSettings() - Read a device's settings from their chunk
 * (UA2S).
 * @chunk: the chunk, or NULL for none stored.
 * @length: its length.
 * @settings: the settings; built-in values for what the chunk lacks; a
 *            latency this class doesn't know is the class default.
 */
void uacReadDeviceSettings(const void *chunk, ULONG length, struct UacDeviceSettings *settings)
{
    uacDeviceSettingsInit(settings);
    uacReadChunk(chunk, length, UAC_CHUNK_DEVICE, settings, sizeof(*settings));
    if(settings->usg_Latency > UACL_SAFE)
    {
        settings->usg_Latency = UACL_DEFAULT;
    }
}

/**
 * uacValuesSize() - Give the size of the control values' chunk (UA2V).
 * @count: the records it holds.
 *
 * Return: bytes, the header included.
 */
ULONG uacValuesSize(ULONG count)
{
    return sizeof(struct UacValuesChunk) + count * sizeof(struct UacValue);
}

/**
 * uacWriteValues() - Make the user's control values' chunk (UA2V): the
 * record size, then the records, their padding 0.
 * @values: the values.
 * @count: how many.
 * @chunk: the chunk, uacValuesSize() bytes.
 */
void uacWriteValues(const struct UacValue *values, ULONG count, struct UacValuesChunk *chunk)
{
    chunk->uvk_Header.uch_ID = UAC_CHUNK_VALUES;
    chunk->uvk_Header.uch_Length = uacValuesSize(count) - sizeof(chunk->uvk_Header);
    chunk->uvk_RecordSize = sizeof(struct UacValue);
    for(ULONG i = 0; i < count; i++)
    {
        chunk->uvk_Records[i] = values[i];
        memset(chunk->uvk_Records[i].uvr_Pad, 0, sizeof(chunk->uvk_Records[i].uvr_Pad));
    }
}

/**
 * uacReadValues() - Read the user's control values from their chunk (UA2V).
 * A record is copied over zeros, as many bytes as it and this class's
 * record have: an older, shorter record reads 0 for the fields it lacks, a
 * newer, longer one the fields this class knows.
 * @chunk: the chunk, or NULL for none stored.
 * @length: its length.
 * @values: where the records go.
 * @room: how many fit.
 *
 * Return: the records read.
 */
ULONG uacReadValues(const void *chunk, ULONG length, struct UacValue *values, ULONG room)
{
    ULONG bytes = 0;
    const UBYTE *data = uacChunkData(chunk, length, UAC_CHUNK_VALUES, &bytes);
    ULONG record = 0;
    ULONG count = 0;

    if(!data || (bytes < sizeof(record)))
    {
        return 0;
    }
    memcpy(&record, data, sizeof(record));
    for(ULONG at = sizeof(record); record && (count < room) && (record <= bytes - at); at += record)
    {
        memset(&values[count], 0, sizeof(values[count]));
        memcpy(&values[count], data + at, (record < sizeof(values[count])) ? record : sizeof(values[count]));
        count++;
    }
    return count;
}
