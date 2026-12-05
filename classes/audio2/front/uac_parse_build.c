/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the parsers' model being built
 *----------------------------------------------------------------------------
 * Pure (design §4.3), for every version. A parser runs twice over the same code: a counting
 * pass, then a fill pass into one allocation sized by what the counting pass
 * added. The adders here are the one place that tells the passes apart: an
 * adder always counts, and writes only below what the counting pass added.
 * So the counting pass writes nothing, the fill pass never writes past an
 * array, and rows taken back (uacBuildTrimControls()) leave nothing a later
 * addition doesn't write over.
 */

#include <string.h>

#include "front/uac_parse_internal.h"
#include "common/cls_memory.h"

#define UAC_MODEL_ALIGN 8

/**
 * uacBuildBegin() - Start a pass.
 * @build: the pass, cleared here.
 * @rules: the version's steps.
 * @set: the descriptor set parsed.
 * @quirks: the quirk set in force.
 * @function: the model to fill, laid out by uacBuildLayout(); NULL to count.
 * @room: what the counting pass added; NULL to count.
 */
void uacBuildBegin(struct UacBuild *build, const struct UacParseRules *rules, const struct UacDescSet *set,
                   const struct UacQuirks *quirks, struct UacFunction *function, const struct UacBuildCounts *room)
{
    memset(build, 0, sizeof(*build));
    build->ub_Rules = rules;
    build->ub_Set = set;
    build->ub_Quirks = quirks;
    build->ub_Function = function;
    if(room)
    {
        build->ub_Room = *room;
    }
}

/**
 * uacBuildLayout() - Lay the model's arrays out after its header.
 * @counts: what the counting pass added.
 * @function: the model to point at its arrays, or NULL to size it only.
 *
 * Return: the size of the whole model.
 */
ULONG uacBuildLayout(const struct UacBuildCounts *counts, struct UacFunction *function)
{
    ULONG entities = clsAlign(sizeof(struct UacFunction), UAC_MODEL_ALIGN);
    ULONG clusters = entities + clsAlign(counts->ubc_Entities * sizeof(struct UacEntity), UAC_MODEL_ALIGN);
    ULONG controls = clusters + clsAlign(counts->ubc_Clusters * sizeof(struct UacCluster), UAC_MODEL_ALIGN);
    ULONG streams = controls + clsAlign(counts->ubc_Controls * sizeof(struct UacControl), UAC_MODEL_ALIGN);
    ULONG alts = streams + clsAlign(counts->ubc_Streams * sizeof(struct UacStreamIf), UAC_MODEL_ALIGN);
    ULONG drops = alts + clsAlign(counts->ubc_Alts * sizeof(struct UacAlt), UAC_MODEL_ALIGN);
    ULONG rates = drops + clsAlign(counts->ubc_Drops * sizeof(struct UacDrop), UAC_MODEL_ALIGN);
    ULONG size = rates + clsAlign(counts->ubc_Rates * sizeof(ULONG), UAC_MODEL_ALIGN);
    UBYTE *base = (UBYTE *) function;

    if(function)
    {
        function->uf_Entities = (struct UacEntity *) (base + entities);
        function->uf_Clusters = (struct UacCluster *) (base + clusters);
        function->uf_Controls = (struct UacControl *) (base + controls);
        function->uf_Streams = (struct UacStreamIf *) (base + streams);
        function->uf_Alts = (struct UacAlt *) (base + alts);
        function->uf_Drops = (struct UacDrop *) (base + drops);
        function->uf_Rates = (ULONG *) (base + rates);
        function->uf_Size = size;
    }
    return size;
}

/**
 * uacBuildTake() - Take the next index of one of the model's arrays.
 * @added: the array's count so far, moved on here.
 * @room: what the counting pass added to it; 0 while counting.
 * @index: set to the index taken.
 *
 * Return: TRUE if the index is to be written.
 */
static BOOL uacBuildTake(ULONG *added, ULONG room, ULONG *index)
{
    *index = (*added)++;
    return *index < room;
}

/**
 * uacBuildEntity() - Add an entity, and its ID to the model's index.
 * @build: the pass.
 * @entity: the entity.
 */
void uacBuildEntity(struct UacBuild *build, const struct UacEntity *entity)
{
    ULONG index;

    if(uacBuildTake(&build->ub_Added.ubc_Entities, build->ub_Room.ubc_Entities, &index))
    {
        build->ub_Function->uf_Entities[index] = *entity;
        build->ub_Function->uf_EntityIndex[entity->ue_ID] = (UacEntityRef) UAC_REF(index);
    }
}

/**
 * uacBuildCluster() - Add a channel cluster.
 * @build: the pass.
 * @cluster: the cluster.
 *
 * The model refers to a cluster by a number, not a pointer, and keeps 0 for
 * "no cluster of its own", so a zeroed field names none. uf_Clusters[0] is
 * therefore reference 1; uacFindCluster() takes the 1 off again.
 *
 * Return: its reference, index + 1. The counting pass gets one too, though
 * it only counts the cluster and writes nothing.
 */
UacClusterRef uacBuildCluster(struct UacBuild *build, const struct UacCluster *cluster)
{
    ULONG index;

    if(uacBuildTake(&build->ub_Added.ubc_Clusters, build->ub_Room.ubc_Clusters, &index))
    {
        build->ub_Function->uf_Clusters[index] = *cluster;
    }
    return (UacClusterRef) UAC_REF(index);
}

/**
 * uacBuildControl() - Add a control row.
 * @build: the pass.
 * @control: the row.
 */
void uacBuildControl(struct UacBuild *build, const struct UacControl *control)
{
    ULONG index;

    if(uacBuildTake(&build->ub_Added.ubc_Controls, build->ub_Room.ubc_Controls, &index))
    {
        build->ub_Function->uf_Controls[index] = *control;
    }
}

/**
 * uacBuildTrimControls() - Take back the control rows added from a count on.
 * @build: the pass.
 * @count: the rows kept.
 */
void uacBuildTrimControls(struct UacBuild *build, ULONG count)
{
    build->ub_Added.ubc_Controls = count;
}

/**
 * uacBuildStream() - Add an AudioStreaming interface, its alternates added.
 * @build: the pass.
 * @stream: the interface.
 */
void uacBuildStream(struct UacBuild *build, const struct UacStreamIf *stream)
{
    ULONG index;

    if(uacBuildTake(&build->ub_Added.ubc_Streams, build->ub_Room.ubc_Streams, &index))
    {
        build->ub_Function->uf_Streams[index] = *stream;
    }
}

/**
 * uacBuildAlt() - Add an alternate setting.
 * @build: the pass.
 * @alt: the alternate.
 */
void uacBuildAlt(struct UacBuild *build, const struct UacAlt *alt)
{
    ULONG index;

    if(uacBuildTake(&build->ub_Added.ubc_Alts, build->ub_Room.ubc_Alts, &index))
    {
        build->ub_Function->uf_Alts[index] = *alt;
    }
}

/**
 * uacBuildDrop() - Record a dropped descriptor.
 * @build: the pass.
 * @offset: the descriptor's offset in the image.
 * @entity: its entity ID, 0 if not known.
 * @reason: the UACD_* reason.
 */
void uacBuildDrop(struct UacBuild *build, ULONG offset, UacEntityId entity, enum UacDropReason reason)
{
    ULONG index;

    if(uacBuildTake(&build->ub_Added.ubc_Drops, build->ub_Room.ubc_Drops, &index))
    {
        struct UacDrop *drop = &build->ub_Function->uf_Drops[index];

        drop->ud_Offset = offset;
        drop->ud_Entity = entity;
        drop->ud_Reason = reason;
    }
}

/**
 * uacBuildRatesAt() - Tell where the next rate added will be, for the
 * alternate that lists it.
 * @build: the pass.
 *
 * Return: its place in the model's uf_Rates; NULL while counting.
 */
const ULONG *uacBuildRatesAt(const struct UacBuild *build)
{
    return build->ub_Function ? &build->ub_Function->uf_Rates[build->ub_Added.ubc_Rates] : NULL;
}

/**
 * uacBuildRate() - Add a rate an alternate lists.
 * @build: the pass.
 * @rate: the rate in Hz.
 */
void uacBuildRate(struct UacBuild *build, ULONG rate)
{
    ULONG index;

    if(uacBuildTake(&build->ub_Added.ubc_Rates, build->ub_Room.ubc_Rates, &index))
    {
        build->ub_Function->uf_Rates[index] = rate;
    }
}
