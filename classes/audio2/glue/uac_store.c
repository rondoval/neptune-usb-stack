/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the settings store on Neptune's prefs
 *----------------------------------------------------------------------------
 * The class's settings live in Neptune's prefs (design §14.2), which Neptune
 * keeps in memory and writes to ENV: and ENVARC: on Save. The class has a
 * form of its own for its defaults, and a form per device it bound, keyed
 * by the device's and the interface's ID strings; a form holds chunks, an
 * ID, a length and the data. A chunk's data is its settings struct as it is
 * in memory (settings/ makes and reads the chunks); this file finds the
 * forms, copies chunks out and puts them in.
 *
 *   UA2D  the class defaults: latency, highest rate
 *   UA2S  a device's settings: latency, highest rate, clock sources,
 *         forced fixes, pauses, its unit number
 *   UA2V  a device's control values the user set
 */

#include "glue/uac_glue.h"
#include "settings/uac_settings.h"

/**
 * uacUnitIds() - Give a unit's device and interface ID strings, the keys of
 * its device settings (design §14.2).
 * @ps: neptune.library.
 * @unit: the unit.
 * @device: set to the device's.
 * @interface: set to the interface's.
 */
static void uacUnitIds(struct Library *ps, const struct UacUnit *unit, STRPTR *device, STRPTR *interface)
{
    *device = NULL;
    *interface = NULL;
    psdGetAttrs(PGA_DEVICE, unit->uu_Device, DA_IDString, device, TAG_END);
    psdGetAttrs(PGA_INTERFACE, unit->uu_Interface, IFA_IDString, interface, TAG_END);
}

/**
 * uacFindForm() - Find the form of the class's stored settings: a unit's
 * device settings, keyed by its device's and interface's ID strings, or
 * the class defaults when @unit is NULL.
 * @ps: neptune.library.
 * @unit: the unit, or NULL.
 *
 * Return: the form, Neptune's own; NULL when none is stored.
 */
static APTR uacFindForm(struct Library *ps, const struct UacUnit *unit)
{
    STRPTR device = NULL;
    STRPTR interface = NULL;

    if(!unit)
    {
        return psdGetClsCfg((STRPTR) CLASS_NAME);
    }
    uacUnitIds(ps, unit, &device, &interface);
    return psdGetUsbDevCfg((STRPTR) CLASS_NAME, device, interface);
}

/**
 * uacStoredChunk() - Copy a chunk of the class's stored settings: a unit's
 * device settings, or the class defaults when @unit is NULL. Neptune locks
 * its prefs for each call, as it does for every class.
 * @ps: neptune.library.
 * @unit: the unit, or NULL.
 * @id: the chunk's ID.
 *
 * Return: the chunk with its header, to be freed with psdFreeVec(); NULL
 * when none is stored.
 */
static ULONG *uacStoredChunk(struct Library *ps, const struct UacUnit *unit, ULONG id)
{
    APTR form = uacFindForm(ps, unit);

    return form ? psdGetCfgChunk(form, id) : NULL;
}

/**
 * uacChunkLength() - Give a stored chunk's length with its header.
 * @chunk: the chunk, or NULL.
 *
 * Return: bytes, 0 for none.
 */
static ULONG uacChunkLength(const ULONG *chunk)
{
    const struct UacChunkHeader *header = (const struct UacChunkHeader *) chunk;

    return header ? header->uch_Length + sizeof(*header) : 0;
}

/**
 * uacStoredForm() - Give the form a chunk is stored in (uacFindForm()), made
 * empty when there is none yet: reading never makes one, storing does.
 * @ps: neptune.library.
 * @unit: the unit, or NULL for the class defaults.
 *
 * Return: the form, or NULL when Neptune could not make it.
 */
static APTR uacStoredForm(struct Library *ps, const struct UacUnit *unit)
{
    APTR form = uacFindForm(ps, unit);
    STRPTR device = NULL;
    STRPTR interface = NULL;

    if(form)
    {
        return form;
    }
    if(unit)
    {
        uacUnitIds(ps, unit, &device, &interface);
    }
    BOOL made = unit ? psdSetUsbDevCfg((STRPTR) CLASS_NAME, device, interface, NULL)
                     : psdSetClsCfg((STRPTR) CLASS_NAME, NULL);

    return made ? uacFindForm(ps, unit) : NULL;
}

/**
 * uacStoreChunk() - Store a chunk in the class's settings, replacing one of
 * its ID (design §14.2); written to disk only by Save.
 * @ps: neptune.library.
 * @unit: the unit, or NULL for the class defaults.
 * @chunk: the chunk with its header.
 *
 * Return: TRUE when stored.
 */
static BOOL uacStoreChunk(struct Library *ps, const struct UacUnit *unit, const void *chunk)
{
    APTR form = uacStoredForm(ps, unit);

    return (form && psdAddCfgEntry(form, (APTR) chunk)) ? TRUE : FALSE;
}

/**
 * uacLoadDevice() - Read a unit's device settings as stored: 0 for a value
 * the class default stands in for.
 * @ps: neptune.library.
 * @unit: the unit.
 * @settings: filled; built-in values for what nothing stored names.
 */
void uacLoadDevice(struct Library *ps, const struct UacUnit *unit, struct UacDeviceSettings *settings)
{
    ULONG *stored = uacStoredChunk(ps, unit, UAC_CHUNK_DEVICE);

    uacReadDeviceSettings(stored, uacChunkLength(stored), settings);
    psdFreeVec(stored);
}

/**
 * uacStoreDevice() - Store a unit's device settings (chunk UA2S).
 * @ps: neptune.library.
 * @unit: the unit.
 * @settings: the settings.
 *
 * Return: TRUE when stored.
 */
BOOL uacStoreDevice(struct Library *ps, const struct UacUnit *unit, const struct UacDeviceSettings *settings)
{
    struct UacDeviceChunk chunk;

    uacWriteDeviceSettings(settings, &chunk);
    return uacStoreChunk(ps, unit, &chunk);
}

/**
 * uacLoadDefaults() - Read the class defaults as stored.
 * @ps: neptune.library.
 * @defaults: filled; built-in values for what nothing stored names.
 */
void uacLoadDefaults(struct Library *ps, struct UacDefaults *defaults)
{
    ULONG *stored = uacStoredChunk(ps, NULL, UAC_CHUNK_DEFAULTS);

    uacReadDefaults(stored, uacChunkLength(stored), defaults);
    psdFreeVec(stored);
}

/**
 * uacStoreDefaults() - Store the class defaults (chunk UA2D).
 * @ps: neptune.library.
 * @defaults: the defaults.
 *
 * Return: TRUE when stored.
 */
BOOL uacStoreDefaults(struct Library *ps, const struct UacDefaults *defaults)
{
    struct UacDefaultsChunk chunk;

    uacWriteDefaults(defaults, &chunk);
    return uacStoreChunk(ps, NULL, &chunk);
}

/**
 * uacDropValues() - Drop the control values stored for a unit's device
 * (chunk UA2V): Save or Use with none the user's.
 * @ps: neptune.library.
 * @unit: the unit.
 *
 * Return: TRUE: a device without stored settings has none to drop.
 */
static BOOL uacDropValues(struct Library *ps, const struct UacUnit *unit)
{
    APTR form = uacFindForm(ps, unit);

    if(form)
    {
        psdRemCfgChunk(form, UAC_CHUNK_VALUES);
    }
    return TRUE;
}

/**
 * uacStoreValues() - Store the control values the user set for a unit's
 * device (chunk UA2V), or drop them all when there are none.
 * @ps: neptune.library.
 * @unit: the unit.
 * @values: the values.
 * @count: how many; 0 drops the chunk.
 *
 * Return: TRUE when stored or dropped.
 */
BOOL uacStoreValues(struct Library *ps, const struct UacUnit *unit, const struct UacValue *values, ULONG count)
{
    if(!count)
    {
        return uacDropValues(ps, unit);
    }
    struct UacValuesChunk *chunk = psdAllocVec(uacValuesSize(count));
    BOOL stored = FALSE;

    if(chunk)
    {
        uacWriteValues(values, count, chunk);
        stored = uacStoreChunk(ps, unit, chunk);
        psdFreeVec(chunk);
    }
    return stored;
}

/**
 * uacUnitValues() - Read the control values the user stored for a unit's
 * device (design §14.2, chunk UA2V) into the unit, for its bind.
 * @ps: neptune.library.
 * @unit: the unit; its values and their count are set.
 */
void uacUnitValues(struct Library *ps, struct UacUnit *unit)
{
    ULONG *stored = uacStoredChunk(ps, unit, UAC_CHUNK_VALUES);

    unit->uu_ValueCount = (UWORD) uacReadValues(stored, uacChunkLength(stored), unit->uu_Values, UAC_STORED_VALUES);
    psdFreeVec(stored);
}

/**
 * uacUnitSettings() - Read a unit's settings in force (design §14.2,
 * §14.3): its device settings, with the class default latency and highest
 * rate where they name none.
 * @ps: neptune.library.
 * @unit: the unit.
 * @settings: filled.
 */
void uacUnitSettings(struct Library *ps, const struct UacUnit *unit, struct UacDeviceSettings *settings)
{
    struct UacDefaults defaults;

    uacLoadDevice(ps, unit, settings);
    uacLoadDefaults(ps, &defaults);
    settings->usg_Latency = (settings->usg_Latency != UACL_DEFAULT) ? settings->usg_Latency : defaults.udf_Latency;
    settings->usg_TopRate = settings->usg_TopRate ? settings->usg_TopRate : defaults.udf_TopRate;
}

/**
 * uacStoreFixes() - Store a unit's forced fixes in its device settings, the
 * other settings kept: what the Fixes page's Use does (design §14.3). They
 * act at the device's next bind.
 * @ps: neptune.library.
 * @unit: the unit.
 * @forcedOn: UACQ_* bits forced on.
 * @forcedOff: UACQ_* bits forced off.
 *
 * Return: TRUE when stored.
 */
BOOL uacStoreFixes(struct Library *ps, const struct UacUnit *unit, ULONG forcedOn, ULONG forcedOff)
{
    struct UacDeviceSettings settings;

    uacLoadDevice(ps, unit, &settings);
    settings.usg_ForcedOn = forcedOn;
    settings.usg_ForcedOff = forcedOff;
    return uacStoreDevice(ps, unit, &settings);
}

/**
 * uacStoreUnit() - Store the number a unit got in its device settings, the
 * other settings kept, when they name another (design §10.1, §14.2). It
 * reaches the disk with the next Save, as Neptune's own entry for a new
 * device does.
 * @ps: neptune.library.
 * @unit: the unit, bound.
 */
void uacStoreUnit(struct Library *ps, const struct UacUnit *unit)
{
    struct UacDeviceSettings settings;

    uacLoadDevice(ps, unit, &settings);
    if(settings.usg_Unit != unit->uu_Number)
    {
        settings.usg_Unit = unit->uu_Number;
        uacStoreDevice(ps, unit, &settings);
    }
}
