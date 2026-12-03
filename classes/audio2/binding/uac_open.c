/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the pair commands
 *----------------------------------------------------------------------------
 * Ports (design §8.5, §11.3). OPEN, START, STOP and CLOSE of a mode's pair:
 * the rate a mode opens at, what AHI mixes for its kind, its route table,
 * and the open pair's life on the stream service. Internal to the binding.
 */

#include "binding/uac_apply.h"
#include "binding/uac_bind.h"
#include "binding/uac_open.h"
#include "model/uac_error.h"

/**
 * uacFindMode() - Find a mode of the port map by its AudioID.
 * @map: the port map.
 * @audioID: the AudioID.
 *
 * Return: the mode, or NULL.
 */
static const struct UacMode *uacFindMode(const struct UacPortMap *map, ULONG audioID)
{
    for(ULONG i = 0; i < map->upm_ModeCount; i++)
    {
        if(map->upm_Modes[i].umd_AudioID == audioID)
        {
            return &map->upm_Modes[i];
        }
    }
    return NULL;
}

/**
 * uacBindingMode() - Find a mode's index in the port map by its AudioID: the
 * key AHI gives back (design §11.2).
 * @binding: the binding, ready.
 * @audioID: the AudioID.
 *
 * Return: the index, or -1 if the binding has no such mode.
 */
LONG uacBindingMode(const struct UacBinding *binding, ULONG audioID)
{
    const struct UacMode *mode = uacFindMode(binding->ub_Map, audioID);

    return mode ? (LONG) (mode - binding->ub_Map->upm_Modes) : -1;
}

/**
 * uacModeRate() - Choose the rate a mode opens at (design §11.3): the
 * domain's running rate if streams run on it, else the listed rate nearest
 * the one asked for, not above the highest rate setting.
 * @binding: the binding.
 * @mode: the mode.
 * @pair: its pair.
 * @asked: the rate asked for.
 * @top: the highest rate setting.
 *
 * Return: the rate, or 0 if the mode has none.
 */
static ULONG uacModeRate(const struct UacBinding *binding, const struct UacMode *mode, const struct UacPair *pair,
                         ULONG asked, ULONG top)
{
    const struct UacDomain *domain = &binding->ub_Clocks->uck_Domains[UAC_INDEX(pair->upr_Domain)];
    const ULONG *rates = &binding->ub_Map->upm_Rates[mode->umd_FirstRate];
    ULONG best = 0;

    if(domain->udm_Running)
    {
        return domain->udm_Running;
    }
    for(ULONG i = 0; i < mode->umd_RateCount; i++)
    {
        ULONG distance = (rates[i] > asked) ? rates[i] - asked : asked - rates[i];
        ULONG nearest = (best > asked) ? best - asked : asked - best;

        best = ((rates[i] <= top) && (!best || (distance < nearest))) ? rates[i] : best;
    }
    return best;
}

/* What AHI mixes for a kind of mode: bits per sample, slots per frame */
struct UacModeFormat
{
    UBYTE umf_Bits;             /* AHI's bits per sample: UAC_AHI_BITS_16 or UAC_AHI_BITS_32 */
    UBYTE umf_Slots;            /* AHI's slots per frame */
    BOOL umf_HiFi;              /* the device's highest resolution */
};

static const struct UacModeFormat ModeFormats[UACM_KINDS] =
{
    [UACM_MONO] = { .umf_Bits = UAC_AHI_BITS_16, .umf_Slots = UAC_MONO_SLOTS, .umf_HiFi = FALSE },
    [UACM_MONO_HIFI] = { .umf_Bits = UAC_AHI_BITS_32, .umf_Slots = UAC_MONO_SLOTS, .umf_HiFi = TRUE },
    [UACM_STEREO] = { .umf_Bits = UAC_AHI_BITS_16, .umf_Slots = UAC_STEREO_SLOTS, .umf_HiFi = FALSE },
    [UACM_STEREO_HIFI] = { .umf_Bits = UAC_AHI_BITS_32, .umf_Slots = UAC_STEREO_SLOTS, .umf_HiFi = TRUE },
    [UACM_SURROUND] = { .umf_Bits = UAC_AHI_BITS_32, .umf_Slots = UAC71_SLOTS, .umf_HiFi = TRUE },
    [UACM_RECORD] = { .umf_Bits = UAC_AHI_BITS_16, .umf_Slots = UAC_STEREO_SLOTS, .umf_HiFi = FALSE },
};

/**
 * uacStereoFirst() - Give the first device channel a stereo mode plays on:
 * the first output's channel pair, else the front pair, else channel 0.
 * @port: the pair's first output, or NULL.
 * @cluster: the alternate's cluster, or NULL.
 *
 * Return: the channel, from 0.
 */
static ULONG uacStereoFirst(const struct UacPort *port, const struct UacCluster *cluster)
{
    LONG front = cluster ? uacFindChannel(cluster, UACP_FL) : -1;

    if(port && (port->upt_Kind == UAPK_PAIR))
    {
        return port->upt_Channel;
    }
    return (front > 0) ? (ULONG) front : 0;
}

/**
 * uacPairRoute() - Fill an open pair's route table for its mode and the
 * pair's first output (design §11.5): 7.1 by the cluster's positions, mono
 * to every channel, stereo to every pair for "All", else to one pair.
 * @binding: the binding.
 * @mode: the mode.
 * @pair: its pair in the port map.
 * @open: the open pair, its plan made.
 */
static void uacPairRoute(const struct UacBinding *binding, const struct UacMode *mode, const struct UacPair *pair,
                         struct UacOpenPair *open)
{
    const struct UacFormat *format = &open->uop_Plan.upl_Alt->ua_Format;
    const struct UacCluster *cluster = uacFindCluster(binding->ub_Function, format->ufo_Cluster);
    const struct UacPort *port = pair->upr_OutputCount ? &binding->ub_Map->upm_Ports[pair->upr_FirstOutput] : NULL;

    if((mode->umd_Kind == UACM_SURROUND) && cluster)
    {
        uacRoute71(open->uop_Route, cluster);
    }
    else if(ModeFormats[mode->umd_Kind].umf_Slots == UAC_MONO_SLOTS)
    {
        uacRouteMono(open->uop_Route, format->ufo_Channels);
    }
    else if(port && (port->upt_Kind == UAPK_ALL))
    {
        uacRouteAll(open->uop_Route, format->ufo_Channels);
    }
    else
    {
        uacRoutePair(open->uop_Route, format->ufo_Channels, uacStereoFirst(port, cluster));
    }
}

/**
 * uacOpenCap() - Give an open's rate cap: the sender's, if it gives one,
 * within the highest rate setting.
 * @binding: the binding.
 * @asked: the sender's cap, 0 for none.
 *
 * Return: Hz.
 */
static ULONG uacOpenCap(const struct UacBinding *binding, ULONG asked)
{
    ULONG top = uacBindingTopRate(binding);

    return (asked && (asked < top)) ? asked : top;
}

/**
 * uacOpenRequestFor() - Fill what a mode's pair is opened with: its streams,
 * AHI's hooks, the rate in force, the mode's format, the latency setting.
 * @binding: the binding.
 * @mode: the mode.
 * @pair: its pair in the port map.
 * @arguments: the OPEN command's.
 * @request: filled.
 */
static void uacOpenRequestFor(struct UacBinding *binding, const struct UacMode *mode, const struct UacPair *pair,
                              const struct UacOpenArguments *arguments, struct UacOpenRequest *request)
{
    const struct UacFunction *function = binding->ub_Function;
    const struct UacModeFormat *format = &ModeFormats[mode->umd_Kind];
    enum UacLatency latency = binding->ub_Request.ubr_Settings.usg_Latency;
    struct UacOpenRequest made =
    {
        .uor_Playback = uacFindStream(function, pair->upr_Playback),
        .uor_Record = uacFindStream(function, pair->upr_Record),
        .uor_Mix = arguments->uoa_Mix,
        .uor_Audio = arguments->uoa_Audio,
        .uor_Rate = uacModeRate(binding, mode, pair, arguments->uoa_Rate, uacOpenCap(binding, arguments->uoa_TopRate)),
        .uor_PassFrames = arguments->uoa_PassFrames,
        .uor_SampleBits = format->umf_Bits,
        .uor_Slots = format->umf_Slots,
        .uor_HiFi = format->umf_HiFi,
        .uor_Latency = latency ? latency : UACL_NORMAL,
    };

    *request = made;
}

/**
 * uacCommandOpen() - Open a mode's pair for AHI (design §8.5, §11.3).
 * @binding: the binding.
 * @command: UACCMD_OPEN; the rate and the pair are replied.
 *
 * Return: 0, or UACERR_NO_MODE, UACERR_BUSY, UACERR_NO_MEMORY, or the open's
 * error.
 */
LONG uacCommandOpen(struct UacBinding *binding, struct UacCommand *command)
{
    struct UacOpenArguments *arguments = &command->ucd_Arguments.ucd_Open;
    const struct UacMode *mode = uacFindMode(binding->ub_Map, arguments->uoa_AudioID);
    const struct UacPair *pair = mode ? &binding->ub_Map->upm_Pairs[mode->umd_Pair] : NULL;

    if(!pair)
    {
        return UACERR_NO_MODE;
    }
    if(binding->ub_Pairs[mode->umd_Pair])
    {
        return UACERR_BUSY;
    }
    struct UacOpenPair *open = uacBindAlloc(binding, sizeof(*open));
    struct UacOpenRequest request;

    uacOpenRequestFor(binding, mode, pair, arguments, &request);
    LONG error = !open ? UACERR_NO_MEMORY : !request.uor_Rate ? UACERR_NO_PLAN
               : uacStreamOpen(open, &binding->ub_Services, &request);

    if(error)
    {
        uacBindFree(binding, open);
        return error;
    }
    uacPairRoute(binding, mode, pair, open);
    binding->ub_Pairs[mode->umd_Pair] = open;
    /* the new pair's counters start at 0, and so does its device-clock window */
    binding->ub_Measure[mode->umd_Pair] = (struct UacMeasure) { .ume_Frames = 0, .ume_Counts = 0 };
    uacApplyOpen(binding, mode->umd_Pair);
    arguments->uoa_Rate = request.uor_Rate;
    arguments->uoa_Pair = open;
    arguments->uoa_Kind = mode->umd_Kind;
    arguments->uoa_Records = open->uop_Capture.usa_Alt ? TRUE : FALSE;
    return 0;
}

/**
 * uacOpenIndex() - Find an open pair's index.
 * @binding: the binding.
 * @pair: the open pair a command names.
 *
 * Return: its index, or -1 if the binding has no such open pair.
 */
static LONG uacOpenIndex(const struct UacBinding *binding, const struct UacOpenPair *pair)
{
    for(ULONG i = 0; pair && (i < UAC_MAX_PAIRS); i++)
    {
        if(binding->ub_Pairs[i] == pair)
        {
            return (LONG) i;
        }
    }
    return -1;
}

/**
 * uacDirections() - Give the directions a START or STOP names: play when it
 * names none, as before the record half came; other bits are ignored.
 * @command: the command.
 *
 * Return: AHISF_PLAY and AHISF_RECORD bits.
 */
static ULONG uacDirections(const struct UacCommand *command)
{
    ULONG directions = command->ucd_Arguments.ucd_Pair.upa_Directions & UAC_DIRECTIONS;

    return directions ? directions : AHISF_PLAY;
}

/**
 * uacCommandStart() - Start an open pair (design §8.5).
 * @binding: the binding.
 * @command: UACCMD_START, with the player rate.
 *
 * Return: 0, UACERR_NOT_OPEN, or the start's error.
 */
LONG uacCommandStart(struct UacBinding *binding, struct UacCommand *command)
{
    struct UacOpenPair *pair = command->ucd_Arguments.ucd_Pair.upa_Pair;

    if(uacOpenIndex(binding, pair) < 0)
    {
        return UACERR_NOT_OPEN;
    }
    return uacStreamStart(pair, command->ucd_Arguments.ucd_Pair.upa_PlayerFreq, uacDirections(command));
}

/**
 * uacCommandStop() - Stop a running pair (design §8.5).
 * @binding: the binding.
 * @command: UACCMD_STOP.
 *
 * Return: 0, or UACERR_NOT_OPEN.
 */
LONG uacCommandStop(struct UacBinding *binding, struct UacCommand *command)
{
    struct UacOpenPair *pair = command->ucd_Arguments.ucd_Pair.upa_Pair;

    if(uacOpenIndex(binding, pair) < 0)
    {
        return UACERR_NOT_OPEN;
    }
    uacStreamStop(pair, uacDirections(command));
    return 0;
}

/**
 * uacClosePair() - Close an open pair and free it.
 * @binding: the binding.
 * @index: the pair's index in the port map.
 */
void uacClosePair(struct UacBinding *binding, ULONG index)
{
    struct UacOpenPair *pair = binding->ub_Pairs[index];

    uacStreamClose(pair);
    binding->ub_Pairs[index] = uacBindFree(binding, pair);
}

/**
 * uacCommandClose() - Close an open pair (design §8.5); served by a dying
 * binding too.
 * @binding: the binding.
 * @command: UACCMD_CLOSE.
 *
 * Return: 0, or UACERR_NOT_OPEN.
 */
LONG uacCommandClose(struct UacBinding *binding, struct UacCommand *command)
{
    LONG index = uacOpenIndex(binding, command->ucd_Arguments.ucd_Pair.upa_Pair);

    if(index < 0)
    {
        return UACERR_NOT_OPEN;
    }
    uacClosePair(binding, (ULONG) index);
    return 0;
}
