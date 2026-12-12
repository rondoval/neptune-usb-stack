#ifndef UAC_SETTINGS_H
#define UAC_SETTINGS_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: settings chunks
 *----------------------------------------------------------------------------
 * Pure (design §14.2): the class defaults (UA2D), one device's settings
 * (UA2S) and the control values its user set (UA2V), as chunks of Neptune's
 * config store. A chunk is an ID and a length, then the struct as it is in
 * memory, as Neptune's other classes store theirs: big-endian on the 68k.
 *
 * Chunks are append-only: a new field goes at the end of its struct, and a
 * reader copies what a chunk's length holds over the defaults, so the fields
 * an older, shorter chunk lacks keep them. That holds only while no field
 * lands in an older version's padding: the stored structs carry their
 * padding as fields of their own, and the compiler refuses any it would add
 * (-Wpadded, an error around them). A value the reader doesn't know reads as
 * its default.
 */

#include "model/uac_model.h"
#include "quirks/uac_quirks.h"

#define UAC_CHUNK_DEFAULTS     0x55413244  /* 'UA2D' */
#define UAC_CHUNK_DEVICE       0x55413253  /* 'UA2S' */
#define UAC_CHUNK_VALUES       0x55413256  /* 'UA2V' */
#define UAC_CLOCK_SETTINGS     8           /* clock selectors a device's settings name */
#define UAC_STORED_VALUES      128         /* control values a device's settings hold, a graphic equalizer's band
                                              each */
#define UAC_UNIT_NONE          0xff

/* Latency (design §14.1); 0 in a device's settings: the class default */
enum UacLatency : UBYTE
{
    UACL_DEFAULT,
    UACL_LOW,
    UACL_NORMAL,
    UACL_SAFE
};

/* The stored structs: no padding but their own */
#pragma GCC diagnostic push
#pragma GCC diagnostic error "-Wpadded"

/* A chunk's header, as Neptune's config store keeps it */
struct UacChunkHeader
{
    ULONG uch_ID;                            /* UAC_CHUNK_* */
    ULONG uch_Length;                        /* the bytes after the header */
};

/* The class defaults (UA2D) */
struct UacDefaults
{
    ULONG udf_TopRate;                       /* Hz: 48000, 96000, 192000 or 384000 */
    enum UacLatency udf_Latency;             /* UACL_LOW to UACL_SAFE */
    UBYTE udf_Pad[3];                        /* padding: rounds the size up to a multiple of four bytes */
};

/* One clock selector's setting: the source the user picked, 0 automatic */
struct UacClockSetting
{
    UacEntityId ucs_Selector; /* the clock selector's ID, 0: an unused slot */
    UacEntityId ucs_Source;   /* the ID on the pin the user picked, 0: automatic */
};

/* One device's settings (UA2S), over the class defaults */
struct UacDeviceSettings
{
    ULONG usg_ForcedOn;                      /* quirk bits */
    ULONG usg_ForcedOff;                     /* quirk bits; one also forced on stays on */
    ULONG usg_TopRate;                       /* 0: the class default */
    /* one per clock selector the user set, unused slots 0 */
    struct UacClockSetting usg_Clock[UAC_CLOCK_SETTINGS];
    enum UacLatency usg_Latency;             /* UACL_DEFAULT: the class default */
    UBYTE usg_RequestPause;                  /* ms, or UACQ_PAUSE_BUILT_IN */
    UBYTE usg_InterfacePause;                /* ms after SET_INTERFACE, or UACQ_PAUSE_BUILT_IN */
    UacUnitNumber usg_Unit;                  /* the unit the device had, or UAC_UNIT_NONE */
};

/* A control value the user set */
struct UacValue
{
    LONG uvr_Value;                          /* raw */
    UacChannel uvr_Channel;                  /* as uct_Channel: 0 master */
    UacEntityId uvr_Entity;                  /* the control's entity ID */
    enum UacControlKind uvr_Kind;            /* stored, so the kinds are append-only too */
    UBYTE uvr_Band;                          /* 0: the control's own value; UAC_EQ_FIRST_BAND on: that band of
                                                a graphic equalizer (design §14.7); 0 in an older record */
    UBYTE uvr_Pad[3];                        /* padding: rounds the size up to a multiple of four bytes */
};

/* The class defaults as their chunk */
struct UacDefaultsChunk
{
    struct UacChunkHeader udc_Header;        /* UAC_CHUNK_DEFAULTS, the size of udc_Defaults */
    struct UacDefaults udc_Defaults;         /* as they are in memory */
};

/* One device's settings as their chunk */
struct UacDeviceChunk
{
    struct UacChunkHeader udk_Header;        /* UAC_CHUNK_DEVICE, the size of udk_Settings */
    struct UacDeviceSettings udk_Settings;   /* as they are in memory */
};

/* The user's control values as their chunk: a record's size, which a reader
   steps by, so a newer, longer record is read for the fields it knows */
struct UacValuesChunk
{
    struct UacChunkHeader uvk_Header;        /* UAC_CHUNK_VALUES, the bytes of uvk_RecordSize and the records */
    ULONG uvk_RecordSize;                    /* the size of a struct UacValue where it was written */
    struct UacValue uvk_Records[];           /* the records, as they are in memory; uacValuesSize() has the
                                                chunk's size */
};

#pragma GCC diagnostic pop

void uacDefaultsInit(struct UacDefaults *defaults);
void uacDeviceSettingsInit(struct UacDeviceSettings *settings);
void uacWriteDefaults(const struct UacDefaults *defaults, struct UacDefaultsChunk *chunk);
void uacReadDefaults(const void *chunk, ULONG length, struct UacDefaults *defaults);
void uacWriteDeviceSettings(const struct UacDeviceSettings *settings, struct UacDeviceChunk *chunk);
void uacReadDeviceSettings(const void *chunk, ULONG length, struct UacDeviceSettings *settings);
ULONG uacValuesSize(ULONG count);
void uacWriteValues(const struct UacValue *values, ULONG count, struct UacValuesChunk *chunk);
ULONG uacReadValues(const void *chunk, ULONG length, struct UacValue *values, ULONG room);

#endif /* UAC_SETTINGS_H */
