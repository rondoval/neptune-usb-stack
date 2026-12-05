#ifndef UAC_ATTR_H
#define UAC_ATTR_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: GetAttr's answers
 *----------------------------------------------------------------------------
 * What a mode offers, as AHI asks for it (design §11.4). AHI asks a driver
 * about each of its modes through AHIsub_GetAttr, for instance when a
 * program or AHI's preferences call AHI_GetAudioAttrs(): the bits, the
 * rates, whether it records, the range of each volume slider, and the names
 * of the inputs and outputs a user picks from.
 *
 * The way in: the AHI front end (ahi/) turns AHI's AHIDB_* tag into one of
 * the attributes below; the glue (uacGlueAttr()) finds the mode's unit,
 * fills a struct UacAttrQuery from its binding and calls uacAttr(). The way
 * out: a number in *value, or for UACAT_INPUT and UACAT_OUTPUT the port
 * map's name for the choice, which the front end hands AHI as a string: it
 * stays put while the unit is bound, so AHI can copy it after the glue's
 * lock is let go.
 *
 * Pure: the answers come only from the query (the port map, the model, the
 * levels' ranges, the rate cap), so the host suite checks every one. The
 * attributes are neutral: no AHI header is needed here.
 */

#include "portmap/uac_portmap.h"

/* What is asked: each one AHIDB tag (named after it), its argument
   (uaq_Argument) if it takes one, and its answer */
enum UacAttribute : UBYTE
{
    UACAT_BITS,                  /* AHIDB_Bits: the mode's sample bits: 16, or the device's for HiFi and 7.1 */
    UACAT_FREQUENCIES,           /* AHIDB_Frequencies: how many rates the mode has, up to the rate cap */
    UACAT_FREQUENCY,             /* AHIDB_Frequency: argument an index; the rate there, Hz */
    UACAT_INDEX,                 /* AHIDB_Index: argument a frequency, Hz; the index of the nearest rate */
    UACAT_RECORD,                /* AHIDB_Record: TRUE when the mode's pair records */
    UACAT_FULL_DUPLEX,           /* AHIDB_FullDuplex: TRUE when the mode's pair both plays and records */
    UACAT_REALTIME,              /* AHIDB_Realtime: always TRUE */
    UACAT_MAX_RECORD_SAMPLES,    /* AHIDB_MaxRecordSamples: the frames of one record block AHI gets */
    UACAT_MIN_OUTPUT_VOLUME,     /* AHIDB_MinOutputVolume: the slider's lowest, 16.16 linear */
    UACAT_MAX_OUTPUT_VOLUME,     /* AHIDB_MaxOutputVolume: the slider's highest */
    UACAT_MIN_INPUT_GAIN,        /* AHIDB_MinInputGain */
    UACAT_MAX_INPUT_GAIN,        /* AHIDB_MaxInputGain */
    UACAT_MIN_MONITOR_VOLUME,    /* AHIDB_MinMonitorVolume */
    UACAT_MAX_MONITOR_VOLUME,    /* AHIDB_MaxMonitorVolume */
    UACAT_INPUTS,                /* AHIDB_Inputs: how many inputs (the record choices) the mode's pair has */
    UACAT_INPUT,                 /* AHIDB_Input: argument an index; that input's name ("Line", "Channels 1-2") */
    UACAT_OUTPUTS,               /* AHIDB_Outputs: how many outputs (the playback choices) the mode has */
    UACAT_OUTPUT,                /* AHIDB_Output: argument an index; that output's name ("Headphones", "All") */
    UACAT_ATTRIBUTES             /* how many there are */
};

/* The dB range of one of AHI's levels: the control it is bound to, or the
   union of every output's own volume (design §12.1). uacLevelRanges() fills
   it from the control cache, and the level's minimum and maximum answers
   turn it into linear factors. A range that isn't known answers 1.0 */
struct UacLevelRange
{
    LONG ulr_Min;                /* the lowest level, 1/256 dB */
    LONG ulr_Max;                /* the highest level, 1/256 dB */
    BOOL ulr_Known;              /* TRUE: read, usable and in dB */
    UBYTE ulr_Pad[2];            /* padding: rounds the size up to a multiple of four bytes */
};

/* One question and everything its answer is made from: the input of
   uacAttr(). The glue fills it from a unit's binding for each AHI query;
   the host suite fills its own */
struct UacAttrQuery
{
    const struct UacFunction *uaq_Function;    /* the model: the terminals and clusters the names come from */
    const struct UacPortMap *uaq_Map;          /* the port map: the modes, their pairs, rates and choices */
    const struct UacLevelRange *uaq_Ranges;    /* the levels' ranges, UACH_LEVELS of them by UACH_*; NULL: none
                                                  known */
    ULONG uaq_TopRate;                         /* the highest rate setting, Hz: rates above it aren't offered */
    UacModeIndex uaq_Mode;                     /* the mode asked about: its index in the map (from its AudioID) */
    enum UacAttribute uaq_Attribute;           /* what is asked */
    UBYTE uaq_Pad[2];                          /* padding: keeps uaq_Argument long-aligned */
    LONG uaq_Argument;                         /* the attribute's argument, an index or a frequency; else unused */
};

BOOL uacAttr(const struct UacAttrQuery *query, LONG *value, const char **text);

#endif /* UAC_ATTR_H */
