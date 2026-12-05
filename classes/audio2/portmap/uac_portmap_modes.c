/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the port map's modes
 *----------------------------------------------------------------------------
 * Pure (design §7.2, §7.4): a pair's AHI modes, their AudioIDs, and the
 * rates of its clock domain its streams can carry.
 */

#include "common/cls_count.h"
#include "stream/uac_plan.h"
#include "portmap/uac_portmap_internal.h"

#define UAC_PLAIN_BITS      16     /* the plain modes' sample size; a HiFi mode's is larger */

/**
 * uacIsSurround() - Tell whether a cluster can take AHI's 7.1: FL, FR, FC,
 * LFE and a back or a side pair (design §7.2).
 * @cluster: the cluster, or NULL.
 *
 * Return: TRUE if it can.
 */
static BOOL uacIsSurround(const struct UacCluster *cluster)
{
    static const enum UacPosition Front[] = { UACP_FL, UACP_FR, UACP_FC, UACP_LFE };
    BOOL front = cluster != NULL;

    for(ULONG i = 0; front && (i < CLS_COUNT(Front)); i++)
    {
        front = uacFindChannel(cluster, Front[i]) >= 0;
    }
    return front && (((uacFindChannel(cluster, UACP_BL) >= 0) && (uacFindChannel(cluster, UACP_BR) >= 0)) ||
                     ((uacFindChannel(cluster, UACP_SL) >= 0) && (uacFindChannel(cluster, UACP_SR) >= 0)));
}

/**
 * uacStreamCarries() - Tell whether a stream can run a rate at a bit
 * resolution, at its full channel count.
 * @function: the model.
 * @stream: the stream, or NULL: no condition.
 * @bits: the resolution.
 * @rate: the rate in Hz.
 *
 * Return: TRUE if a usable alternate of that format carries the rate.
 */
static BOOL uacStreamCarries(const struct UacFunction *function, const struct UacStreamIf *stream, ULONG bits,
                             ULONG rate)
{
    ULONG channels = stream ? uacStreamChannels(function, stream) : 0;

    for(ULONG i = 0; stream && (i < stream->usi_AltCount); i++)
    {
        const struct UacAlt *alt = &function->uf_Alts[stream->usi_FirstAlt + i];

        if(!alt->ua_Unusable && (alt->ua_Format.ufo_Channels == channels) && (uacAltBits(alt) == bits) &&
           uacAltCarries(alt, rate))
        {
            return TRUE;
        }
    }
    return !stream;
}

/**
 * uacAddRate() - Add a rate to the map's rate store.
 * @build: the pass.
 * @rate: the rate in Hz.
 */
static void uacAddRate(struct UacMapBuild *build, ULONG rate)
{
    if(build->umb_Map)
    {
        build->umb_Map->upm_Rates[build->umb_Rates] = rate;
    }
    build->umb_Rates++;
}

/**
 * uacAddModeRates() - Add the rates of a pair's domain that its streams can
 * carry at a playback resolution (design §7.4); the record half at its own.
 * @build: the pass.
 * @pair: the pair.
 * @bits: the playback resolution.
 *
 * Return: the number of rates added.
 */
static ULONG uacAddModeRates(struct UacMapBuild *build, const struct UacPair *pair, ULONG bits)
{
    const struct UacFunction *function = build->umb_Function;
    const struct UacStreamIf *play = uacFindStream(function, pair->upr_Playback);
    const struct UacStreamIf *record = uacFindStream(function, pair->upr_Record);
    const struct UacDomain *domain = &build->umb_Clocks->uck_Domains[UAC_INDEX(pair->upr_Domain)];
    ULONG recordBits = record ? uacModeBits(function, record, FALSE) : 0;
    ULONG first = build->umb_Rates;

    for(ULONG i = 0; i < domain->udm_RateCount; i++)
    {
        ULONG rate = domain->udm_Rates[i];

        if(uacStreamCarries(function, play, bits, rate) && uacStreamCarries(function, record, recordBits, rate))
        {
            uacAddRate(build, rate);
        }
    }
    return build->umb_Rates - first;
}

/**
 * uacAddMode() - Add a mode to a pair, with the rates of its domain that its
 * streams can carry (design §7.4); a mode with no rate is left out.
 * @build: the pass.
 * @pair: the pair.
 * @kind: the UACM_* kind.
 * @bits: the playback resolution: 16 or the device's for HiFi and 7.1.
 */
static void uacAddMode(struct UacMapBuild *build, struct UacPair *pair, enum UacModeKind kind, ULONG bits)
{
    ULONG first = build->umb_Rates;
    BOOL plain = (kind == UACM_STEREO) || (kind == UACM_MONO) || (kind == UACM_RECORD);

    if((pair->upr_ModeCount >= UAC_MAX_MODES) || !uacAddModeRates(build, pair, bits))
    {
        return;
    }
    if(build->umb_Map)
    {
        struct UacMode mode =
        {
            .umd_AudioID = UAC_AUDIO_ID_BASE | ((ULONG) build->umb_Unit << UAC_UNIT_SHIFT) |
                           (build->umb_Pairs << UAC_PAIR_SHIFT) | pair->upr_ModeCount,
            .umd_FirstRate = (UWORD) first,
            .umd_RateCount = (UWORD) (build->umb_Rates - first),
            .umd_Kind = kind,
            .umd_Pair = (UBYTE) build->umb_Pairs,
            .umd_Bits = (UBYTE) (plain ? UAC_PLAIN_BITS : bits),
        };

        build->umb_Map->upm_Modes[build->umb_Modes] = mode;
    }
    build->umb_Modes++;
    pair->upr_ModeCount++;
}

/**
 * uacAddPairModes() - Add a pair's modes (design §7.2): by its playback
 * stream's channels and resolutions, or a record-only pair's one record
 * mode.
 * @build: the pass.
 * @pair: the pair.
 */
void uacAddPairModes(struct UacMapBuild *build, struct UacPair *pair)
{
    const struct UacFunction *function = build->umb_Function;

    pair->upr_FirstMode = (UBYTE) build->umb_Modes;
    if(!pair->upr_Playback)
    {
        uacAddMode(build, pair, UACM_RECORD, 0);
        return;
    }
    const struct UacStreamIf *play = &function->uf_Streams[UAC_INDEX(pair->upr_Playback)];
    ULONG channels = uacStreamChannels(function, play);
    ULONG high = uacModeBits(function, play, TRUE);
    BOOL mono = channels == 1;
    const struct UacAlt *alt = uacFirstUsable(function, play);

    uacAddMode(build, pair, mono ? UACM_MONO : UACM_STEREO, uacModeBits(function, play, FALSE));
    if(high > UAC_PLAIN_BITS)
    {
        uacAddMode(build, pair, mono ? UACM_MONO_HIFI : UACM_STEREO_HIFI, high);
    }
    if((channels > UAC_STEREO) && alt && uacIsSurround(uacFindCluster(function, alt->ua_Format.ufo_Cluster)))
    {
        uacAddMode(build, pair, UACM_SURROUND, high);
    }
}
