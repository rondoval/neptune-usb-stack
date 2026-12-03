/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: model lookups
 *----------------------------------------------------------------------------
 * Pure. The model is read-only after the parse; these find things in it.
 */

#include "model/uac_model.h"
#include "common/cls_bits.h"

/**
 * uacFindControl() - Find a control row.
 * @function: the model.
 * @entity: the entity ID.
 * @kind: the UACC_* kind.
 * @channel: the channel, 0 for the master.
 *
 * Return: the row, or NULL if the entity has no such control.
 */
const struct UacControl *uacFindControl(const struct UacFunction *function, UacEntityId entity,
                                        enum UacControlKind kind, UacChannel channel)
{
    const struct UacEntity *owner = uacFindEntity(function, entity);

    if(!owner)
    {
        return NULL;
    }
    for(ULONG i = 0; i < owner->ue_ControlCount; i++)
    {
        const struct UacControl *control = &function->uf_Controls[owner->ue_FirstControl + i];

        if((control->uct_Kind == kind) && (control->uct_Channel == channel))
        {
            return control;
        }
    }
    return NULL;
}

/**
 * uacFindChannel() - Find the channel at a position.
 * @cluster: the cluster.
 * @position: a UACP_* position.
 *
 * Return: the channel, from 0, or -1 if the cluster has none there.
 */
LONG uacFindChannel(const struct UacCluster *cluster, enum UacPosition position)
{
    for(ULONG channel = 0; (channel < cluster->ucl_Channels) && (channel < UAC_MAX_CHANNELS); channel++)
    {
        if(cluster->ucl_Position[channel] == position)
        {
            return (LONG) channel;
        }
    }
    return -1;
}

/**
 * uacChannelString() - Give a channel's name string index: the cluster's
 * first, counted on by the channel (ADC 2.0 §4.1).
 * @cluster: the cluster.
 * @channel: the channel, from 0.
 *
 * Return: the index; 0 if the cluster names no channels, the channel is past
 * its channels or UAC_MAX_CHANNELS, or the index would be past the last
 * string index.
 */
UacStringIndex uacChannelString(const struct UacCluster *cluster, ULONG channel)
{
    ULONG index = cluster->ucl_NameString + channel;

    if(!cluster->ucl_NameString || (channel >= cluster->ucl_Channels) || (channel >= UAC_MAX_CHANNELS) ||
       (index >= UAC_STRING_INDICES))
    {
        return 0;
    }
    return (UBYTE) index;
}

/**
 * uacWant() - Mark a string index as wanted.
 * @wanted: the bit set.
 * @index: the index; 0 (no string) is passed over.
 */
static void uacWant(UBYTE *wanted, UacStringIndex index)
{
    if(index)
    {
        clsBitSet(wanted, index);
    }
}

/**
 * uacWantStrings() - Mark every string index the model names (design §4.1):
 * each entity's, and each channel name of each cluster.
 * @function: the model.
 * @wanted: a bit per index, UAC_STRING_INDICES bits; bits are only set.
 */
void uacWantStrings(const struct UacFunction *function, UBYTE *wanted)
{
    for(ULONG i = 0; i < function->uf_EntityCount; i++)
    {
        uacWant(wanted, function->uf_Entities[i].ue_String);
    }
    for(ULONG i = 0; i < function->uf_ClusterCount; i++)
    {
        const struct UacCluster *cluster = &function->uf_Clusters[i];

        for(ULONG channel = 0; channel < cluster->ucl_Channels; channel++)
        {
            uacWant(wanted, uacChannelString(cluster, channel));
        }
    }
}
