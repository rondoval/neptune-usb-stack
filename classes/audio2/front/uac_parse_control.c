/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the parsers' AudioControl interface
 *----------------------------------------------------------------------------
 * Pure (design §4.3): what every version's parser does the same way with the
 * AudioControl interface. The version gives the steps that differ through
 * its struct UacParseRules: how the function's interfaces are found, how a
 * header and an entity descriptor are read, and how control bitmaps become
 * rows.
 *
 * Terms:
 *  - AudioControl interface: the function's interface that describes its
 *    insides and takes requests for its controls.
 *  - entity: a terminal, unit or clock inside the function, with an ID of 1
 *    to 255. Entities name each other by ID, which forms a graph.
 *  - control: a setting or a status value of an entity, such as a volume.
 *  - drop: a record of a descriptor, or part of one, that couldn't be used,
 *    and why. The diagnostic dump lists them.
 *
 * All of it runs twice, first to count and then to fill the model
 * (uac_parse_build.c), so every decision here has to come out the same in
 * both passes.
 *
 * A bad descriptor is as if absent: a later valid one with the same ID
 * counts. Of two valid ones the first counts (behaviour §2).
 */

#include <string.h>

#include "front/uac_parse_internal.h"

/**
 * uacScopeControl() - Check whether a descriptor is the AudioControl
 * interface the class is bound to, and remember it if so.
 * @build: the pass; ub_ControlAt and ub_Protocol are set on a match.
 * @walk: a walk standing on any descriptor.
 *
 * It matches an interface descriptor with the bound interface number,
 * alternate setting 0 and the AudioControl subclass. The position kept in
 * ub_ControlAt is where the later sweeps start reading.
 *
 * Return: TRUE if it is.
 */
BOOL uacScopeControl(struct UacBuild *build, const struct ClsDescWalk *walk)
{
    const struct Usb2InterfaceDesc *interface = uacInterfaceAt(walk);

    if(!interface || (interface->bInterfaceNumber != build->ub_Set->uds_ControlInterface) ||
       interface->bAlternateSetting || (interface->bInterfaceSubClass != ADC_SUBCLASS_AUDIOCONTROL))
    {
        return FALSE;
    }
    build->ub_ControlAt = *walk;
    build->ub_Protocol = interface->bInterfaceProtocol;
    return TRUE;
}

/**
 * uacScopeSkipQuirks() - Take the interfaces a quirk says to skip out of the
 * function's scope (only interfaces 0 to 31 can be).
 * @build: the pass, ub_Scope filled.
 */
void uacScopeSkipQuirks(struct UacBuild *build)
{
    for(ULONG i = 0; i < sizeof(build->ub_Quirks->uq_SkipInterfaces) * CLS_BYTE_BITS; i++)
    {
        if((build->ub_Quirks->uq_SkipInterfaces >> i) & 1)
        {
            clsBitClear(build->ub_Scope, i);
        }
    }
}

/**
 * uacShort() - Check a descriptor against a minimum length.
 * @parsed: the result; its reason is set when the check fails.
 * @length: the descriptor's bLength.
 * @minimum: what it must hold.
 * @reason: the UACD_* reason a failure gives.
 *
 * Return: TRUE if the descriptor is too short.
 */
BOOL uacShort(struct UacParsed *parsed, ULONG length, ULONG minimum, enum UacDropReason reason)
{
    if(length >= minimum)
    {
        return FALSE;
    }
    parsed->upd_Reason = reason;
    return TRUE;
}

/**
 * uacNoteControls() - Note where a descriptor's control bitmaps are.
 * @parsed: the result.
 * @controls: the first bitmap.
 * @bytes: the width of each.
 * @sets: how many: 1, or a feature unit's channels plus the master.
 */
void uacNoteControls(struct UacParsed *parsed, const UBYTE *controls, ULONG bytes, ULONG sets)
{
    parsed->upd_Controls = controls;
    parsed->upd_ControlBytes = bytes;
    parsed->upd_ControlSets = sets;
}

/**
 * uacNoteSources() - Note a descriptor's source IDs.
 * @parsed: the result.
 * @sources: the first ID.
 * @count: how many.
 */
void uacNoteSources(struct UacParsed *parsed, const UBYTE *sources, ULONG count)
{
    parsed->upd_Entity.ue_Sources = sources;
    parsed->upd_Entity.ue_SourceCount = (UBYTE) count;
}

/**
 * uacClusterPositions() - Give a cluster's channels their positions from its
 * channel bits (behaviour §5).
 * @cluster: the cluster, with its channel count and bits set.
 * @positions: how many of the bits, from bit 0, are positions.
 * @rawData: the bit that says the channels carry raw data, 0: the version
 *           has none.
 *
 * Set bits go to channels in bit order; channels past them are unknown, bits
 * past the channels are ignored. Without bits, one channel is mono and more
 * take the first positions in order. Raw data has no position at all.
 */
void uacClusterPositions(struct UacCluster *cluster, ULONG positions, ULONG rawData)
{
    ULONG config = cluster->ucl_Config & ((1UL << positions) - 1);
    ULONG channels = (cluster->ucl_Channels < UAC_MAX_CHANNELS) ? cluster->ucl_Channels : UAC_MAX_CHANNELS;
    ULONG bit = 0;

    memset(cluster->ucl_Position, UACP_UNKNOWN, sizeof(cluster->ucl_Position));
    if(cluster->ucl_Config & rawData)
    {
        return;
    }
    for(ULONG channel = 0; channel < channels; channel++)
    {
        while(config && (bit < positions) && !((config >> bit) & 1))
        {
            bit++;
        }
        if(bit >= positions)
        {
            break;
        }
        cluster->ucl_Position[channel] = (enum UacPosition) (UACP_FL + bit++);
    }
    if(!config && (channels == 1))
    {
        cluster->ucl_Position[0] = UACP_MONO;
    }
}

/**
 * uacEntityRuleFor() - Find the rule for the descriptor a walk stands on.
 * @rules: the version's entity rules.
 * @count: how many.
 * @walk: the walk.
 *
 * Return: the rule, or NULL when the descriptor is no class-specific
 * interface descriptor or its subtype is none of the rules'.
 */
static const struct UacEntityRule *uacEntityRuleFor(const struct UacEntityRule *rules, ULONG count,
                                                    const struct ClsDescWalk *walk)
{
    if(walk->cdw_Type != ADC_CS_INTERFACE)
    {
        return NULL;
    }
    for(ULONG i = 0; i < count; i++)
    {
        if(rules[i].uer_Subtype == walk->cdw_Subtype)
        {
            return &rules[i];
        }
    }
    return NULL;
}

/**
 * uacParseEntityBy() - Read one AudioControl descriptor as an entity, by a
 * version's table.
 * @rules: the version's rows, one per descriptor subtype that is an entity.
 * @count: how many.
 * @walk: a walk standing on the descriptor.
 * @parsed: the result, cleared here.
 *
 * The row gives the entity's kind and the fixed part its descriptor must
 * hold; the row's reader then checks the variable parts and reads the
 * fields. ID 0 is reserved and makes the descriptor invalid.
 *
 * Return: TRUE if the descriptor is an entity and valid; FALSE with
 * upd_Reason set if it is an invalid entity, FALSE with upd_Reason
 * UACD_REASONS if it is no entity at all.
 */
BOOL uacParseEntityBy(const struct UacEntityRule *rules, ULONG count, const struct ClsDescWalk *walk,
                      struct UacParsed *parsed)
{
    const struct UacEntityRule *rule = uacEntityRuleFor(rules, count, walk);

    memset(parsed, 0, sizeof(*parsed));
    parsed->upd_Reason = UACD_REASONS;
    if(!rule)
    {
        return FALSE;
    }
    parsed->upd_Entity.ue_Kind = rule->uer_Kind;
    parsed->upd_Pairs = rule->uer_Pairs;
    parsed->upd_PairCount = rule->uer_PairCount;
    if(uacShort(parsed, walk->cdw_Length, UAC_ENTITY_ID_OFFSET + 1, UACD_TOO_SHORT))
    {
        return FALSE;
    }
    parsed->upd_Entity.ue_ID = walk->cdw_Desc[UAC_ENTITY_ID_OFFSET];
    if(uacShort(parsed, walk->cdw_Length, rule->uer_Minimum, UACD_TOO_SHORT) || !rule->uer_Parse(walk, parsed))
    {
        return FALSE;
    }
    if(!parsed->upd_Entity.ue_ID)
    {
        parsed->upd_Reason = UACD_RESERVED_ID;
        return FALSE;
    }
    return TRUE;
}

/**
 * uacParseStatusEndpoint() - Find the status endpoint, on which a device
 * reports that something changed by itself, such as a jack being plugged in
 * (behaviour §11). It is optional.
 * @build: the pass; ub_StatusEndpoint and ub_StatusInterval are set if
 * there is one.
 * @walk: a walk standing on an endpoint descriptor of the AudioControl
 * interface.
 * @endpoints: how many of its endpoints came before this one.
 *
 * Only the interface's first endpoint is considered, and only if it is an
 * interrupt IN endpoint.
 */
static void uacParseStatusEndpoint(struct UacBuild *build, const struct ClsDescWalk *walk, ULONG endpoints)
{
    const struct Usb2EndpointDesc *endpoint = (const struct Usb2EndpointDesc *) walk->cdw_Desc;

    if(endpoints || (walk->cdw_Length < sizeof(*endpoint)))
    {
        return;
    }
    if(((endpoint->bmAttributes & USB2_EP_XFER_MASK) == USEAF_INTERRUPT) &&
       (endpoint->bEndpointAddress & USB2_EP_DIR_IN))
    {
        build->ub_StatusEndpoint = endpoint->bEndpointAddress;
        build->ub_StatusInterval = endpoint->bInterval;
    }
}

/**
 * uacAddCrosspoints() - Add a control row for each gain of a mixer unit that
 * can be set (behaviour §10). Does nothing for other entities.
 * @build: the pass.
 * @parsed: the entity, as read.
 *
 * A mixer feeds every input channel into every output channel, and each such
 * crossing, a crosspoint, has its own gain. The bitmap has one bit per
 * crosspoint, set if the gain is programmable, in the order input 1 with
 * every output, then input 2, and so on. The first bit is the highest bit of
 * the first byte.
 *
 * The bit's number is also the mixer control number that requests use to
 * address the crosspoint, and the row keeps it in uct_Channel. The
 * descriptor reader has already cut the bitmap at what its version can
 * address.
 */
static void uacAddCrosspoints(struct UacBuild *build, const struct UacParsed *parsed)
{
    for(ULONG bit = 0; bit < parsed->upd_CrosspointBytes * CLS_BYTE_BITS; bit++)
    {
        struct UacControl row =
        {
            .uct_Channel = (UWORD) bit,
            .uct_Entity = parsed->upd_Entity.ue_ID,
            .uct_Kind = UACC_MIXER,
            .uct_Access = UACA_READ | UACA_WRITE,
        };

        if(clsBitTestHigh(parsed->upd_Crosspoints, bit))
        {
            uacBuildControl(build, &row);
        }
    }
}

/**
 * uacAcceptEntity() - Put a valid entity into the model, with everything
 * that hangs off it: its control rows, its channel cluster if it has one, and
 * its ID, which is then taken.
 * @build: the pass.
 * @parsed: the entity, as read.
 * @offset: its descriptor's offset in the image, for a drop.
 *
 * An entity's rows are consecutive in the model, so it only stores the first
 * one's index and their number.
 *
 * The model holds at most UAC_MAX_CONTROLS rows. If this entity's rows go
 * past that, all of them are taken back and a drop is recorded; the entity
 * itself is still added, without controls.
 */
static void uacAcceptEntity(struct UacBuild *build, const struct UacParsed *parsed, ULONG offset)
{
    struct UacEntity entity = parsed->upd_Entity;
    ULONG first = build->ub_Added.ubc_Controls;

    build->ub_Rules->upr_Rows(build, parsed);
    uacAddCrosspoints(build, parsed);
    if(build->ub_Added.ubc_Controls > UAC_MAX_CONTROLS)
    {
        uacBuildTrimControls(build, first);
        uacBuildDrop(build, offset, entity.ue_ID, UACD_TOO_MANY_CONTROLS);
    }
    entity.ue_FirstControl = (UWORD) first;
    entity.ue_ControlCount = (UWORD) (build->ub_Added.ubc_Controls - first);
    if(parsed->upd_HasCluster)
    {
        entity.ue_Cluster = uacBuildCluster(build, &parsed->upd_Cluster);
    }
    uacBuildEntity(build, &entity);
    clsBitSet(build->ub_Valid, entity.ue_ID);
}

/**
 * uacParseControlSweep() - The second step: read everything that follows the
 * AudioControl interface descriptor, up to the next interface.
 * @build: the pass, the interface found by the version's scope step.
 *
 * Each descriptor is one of these:
 *  - an endpoint: possibly the status endpoint;
 *  - the AudioControl header;
 *  - a valid entity: added to the model, unless an earlier valid one has its
 *    ID, which makes it a drop;
 *  - an invalid entity: a drop with the reader's reason;
 *  - anything else (the reason stays UACD_REASONS): ignored.
 */
void uacParseControlSweep(struct UacBuild *build)
{
    struct ClsDescWalk walk;
    struct UacParsed parsed;
    ULONG endpoints = 0;

    clsDescAlternate(&walk, &build->ub_ControlAt);
    while(clsDescNext(&walk))
    {
        if(walk.cdw_Type == UDT_ENDPOINT)
        {
            uacParseStatusEndpoint(build, &walk, endpoints++);
        }
        else if((walk.cdw_Type == ADC_CS_INTERFACE) && (walk.cdw_Subtype == ADC_AC_HEADER))
        {
            build->ub_Rules->upr_Header(build, &walk);
        }
        else if(build->ub_Rules->upr_Entity(&walk, &parsed))
        {
            UacEntityId id = parsed.upd_Entity.ue_ID;

            clsBitTest(build->ub_Valid, id) ? uacBuildDrop(build, walk.cdw_Offset, id, UACD_DUPLICATE_ID)
                                            : uacAcceptEntity(build, &parsed, walk.cdw_Offset);
        }
        else if(parsed.upd_Reason != UACD_REASONS)
        {
            uacBuildDrop(build, walk.cdw_Offset, parsed.upd_Entity.ue_ID, parsed.upd_Reason);
        }
    }
}

/**
 * uacCheckReferences() - Record a drop for each ID an entity names that no
 * valid descriptor defines: among its sources, audio or clock, and the clock
 * of a terminal or the input clock of a rate converter.
 * @build: the pass, every valid ID known.
 * @parsed: the entity, as read.
 * @offset: its descriptor's offset in the image, for the drop.
 *
 * The drop is only a report. The entity keeps the reference, and walks of
 * the graph skip an ID that has no entity.
 */
static void uacCheckReferences(struct UacBuild *build, const struct UacParsed *parsed, ULONG offset)
{
    const struct UacEntity *entity = &parsed->upd_Entity;

    for(ULONG i = 0; i < entity->ue_SourceCount; i++)
    {
        if(!clsBitTest(build->ub_Valid, entity->ue_Sources[i]))
        {
            uacBuildDrop(build, offset, entity->ue_ID, UACD_UNKNOWN_REFERENCE);
        }
    }
    if(entity->ue_ClockID && !clsBitTest(build->ub_Valid, entity->ue_ClockID))
    {
        uacBuildDrop(build, offset, entity->ue_ID, UACD_UNKNOWN_REFERENCE);
    }
}

/**
 * uacParseReferenceSweep() - The third step: check the references of every
 * entity that was accepted.
 * @build: the pass, after uacParseControlSweep().
 *
 * This can't be done while the entities are added, because one may name an ID
 * whose descriptor comes later. It reads the descriptors again rather than
 * the model, which the counting pass doesn't have, and that pass has to count
 * these drops too.
 *
 * For each ID only the first valid descriptor is checked, the one that was
 * accepted.
 */
void uacParseReferenceSweep(struct UacBuild *build)
{
    UBYTE seen[UAC_ID_BYTES] = { 0 };
    struct ClsDescWalk walk;
    struct UacParsed parsed;

    clsDescAlternate(&walk, &build->ub_ControlAt);
    while(clsDescNext(&walk))
    {
        if(build->ub_Rules->upr_Entity(&walk, &parsed) && !clsBitTest(seen, parsed.upd_Entity.ue_ID))
        {
            clsBitSet(seen, parsed.upd_Entity.ue_ID);
            uacCheckReferences(build, &parsed, walk.cdw_Offset);
        }
    }
}
