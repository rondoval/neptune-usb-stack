/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: names of ports and modes
 *----------------------------------------------------------------------------
 * Pure (design §7.2, §7.3): what AHI shows for an output or input choice
 * and for a mode.
 */

#include "common/cls_count.h"
#include "common/cls_strbuf.h"
#include "model/uac_names.h"
#include "stream/uac_plan.h"
#include "portmap/uac_portmap.h"

/**
 * uacChannelName() - Find a stream channel's name: string iChannelNames + n
 * of the stream's cluster (ADC 2.0 §4.1).
 * @function: the model.
 * @terminal: the stream's terminal.
 * @channel: the channel, from 0.
 *
 * Return: the name, or NULL if the cluster names no channels or none for
 * this one (uacChannelString()).
 */
static const char *uacChannelName(const struct UacFunction *function, UacEntityId terminal, ULONG channel)
{
    for(ULONG i = 0; i < function->uf_StreamCount; i++)
    {
        const struct UacStreamIf *stream = &function->uf_Streams[i];
        const struct UacAlt *alt = (stream->usi_Terminal == terminal) ? uacFirstUsable(function, stream) : NULL;
        const struct UacCluster *cluster = alt ? uacFindCluster(function, alt->ua_Format.ufo_Cluster) : NULL;

        if(cluster && cluster->ucl_NameString)
        {
            return uacSetFindString(function->uf_Set, uacChannelString(cluster, channel));
        }
    }
    return NULL;
}

/**
 * uacNameChannelPair() - Name a channel pair from its channels' names: "Out
 * 1" and "Out 2" give "Out 1-2"; without names, "Channels 1-2".
 * @function: the model.
 * @port: the pair.
 * @strbuf: where the name goes.
 */
static void uacNameChannelPair(const struct UacFunction *function, const struct UacPort *port, struct ClsStrBuf *strbuf)
{
    const char *left = uacChannelName(function, port->upt_Entity, port->upt_Channel);
    const char *right = uacChannelName(function, port->upt_Entity, port->upt_Channel + 1U);
    ULONG common = 0;

    if(!left || !right)
    {
        clsStrBufText(strbuf, "Channels ");
        clsStrBufDecimal(strbuf, port->upt_Channel + 1);
        clsStrBufChar(strbuf, '-');
        clsStrBufDecimal(strbuf, port->upt_Channel + 2);
        return;
    }
    while(left[common] && (left[common] == right[common]))
    {
        common++;
    }
    while(common && (left[common - 1] != ' '))
    {
        common--;
    }
    clsStrBufText(strbuf, left);
    clsStrBufChar(strbuf, '-');
    clsStrBufText(strbuf, right + common);
}

/**
 * uacPortName() - Name an output or input choice, as AHIDB_Output and
 * AHIDB_Input give it (design §7.3).
 * @function: the model.
 * @port: the port.
 * @buffer: where the name goes.
 * @size: its size, NUL included.
 *
 * Return: the length the whole name needs.
 */
ULONG uacPortName(const struct UacFunction *function, const struct UacPort *port, char *buffer, ULONG size)
{
    struct ClsStrBuf strbuf;
    const char *name = uacChannelName(function, port->upt_Entity, port->upt_Channel);

    clsStrBufBegin(&strbuf, buffer, size);
    if(port->upt_Kind == UAPK_PAIR)
    {
        uacNameChannelPair(function, port, &strbuf);
    }
    else if((port->upt_Kind == UAPK_CHANNEL) && name)
    {
        clsStrBufText(&strbuf, name);
    }
    else if(port->upt_Kind == UAPK_CHANNEL)
    {
        clsStrBufText(&strbuf, "Channel ");
        clsStrBufDecimal(&strbuf, port->upt_Channel + 1);
    }
    else
    {
        clsStrBufText(&strbuf, (port->upt_Kind == UAPK_ALL) ? "All" : uacTerminalName(function, port->upt_Terminal));
    }
    return strbuf.csb_Needed;
}

#define UAC_NAME_PRODUCT 24       /* characters of the product string in a mode name */

/* What each kind of mode is called, after the product (design §7.2) */
static const char *const ModeTexts[] = { "16 bit mono", "HiFi mono", "16 bit stereo", "HiFi stereo", "HiFi 7.1",
                                         "Rec" };

_Static_assert(CLS_COUNT(ModeTexts) == UACM_KINDS, "a text for every mode kind");

/**
 * uacModeName() - Name a mode for AHI's database (design §7.2): the product
 * string, the unit after the first, the pair when there are several, then
 * the kind: "UMC204HD 192k: 16 bit stereo", "UMC204HD 192k #2 pair 2: Rec".
 * @function: the model.
 * @map: the port map.
 * @mode: the mode.
 * @buffer: where the name goes.
 * @size: its size, NUL included.
 *
 * Return: the length the whole name needs.
 */
ULONG uacModeName(const struct UacFunction *function, const struct UacPortMap *map, const struct UacMode *mode,
                  char *buffer, ULONG size)
{
    const char *product = uacSetFindString(function->uf_Set, function->uf_Set->uds_ProductString);
    struct ClsStrBuf strbuf;

    clsStrBufBegin(&strbuf, buffer, size);
    product = product ? product : "USB audio";
    for(ULONG i = 0; product[i] && (i < UAC_NAME_PRODUCT); i++)
    {
        clsStrBufChar(&strbuf, product[i]);
    }
    if(map->upm_Unit)
    {
        clsStrBufText(&strbuf, " #");
        clsStrBufDecimal(&strbuf, map->upm_Unit + 1);
    }
    if(map->upm_PairCount > 1)
    {
        clsStrBufText(&strbuf, " pair ");
        clsStrBufDecimal(&strbuf, mode->umd_Pair + 1);
    }
    clsStrBufText(&strbuf, ": ");
    clsStrBufText(&strbuf, ModeTexts[mode->umd_Kind]);
    return strbuf.csb_Needed;
}
