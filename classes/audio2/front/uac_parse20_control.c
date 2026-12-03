/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ADC 2.0 parser's AudioControl interface
 *----------------------------------------------------------------------------
 * Pure (design §4.3): reads the part of a USB Audio 2.0 device's descriptors
 * that describes what the device is made of, as opposed to how it streams.
 *
 * Terms:
 *  - function: one audio device as the class drives it. A USB device may hold
 *    other things beside it, or several audio functions.
 *  - interface association (IAD): the descriptor that says which consecutive
 *    interfaces belong to one function.
 *  - AudioControl interface: the function's interface that describes its
 *    insides and takes requests for its controls. The other interfaces,
 *    AudioStreaming, carry the audio (uac_parse20_stream.c).
 *  - entity: a terminal, unit or clock inside the function, with an ID of 1
 *    to 255. Entities name each other by ID, which forms a graph.
 *  - control: a setting or a status value of an entity, such as a volume.
 *  - drop: a record of a descriptor, or part of one, that couldn't be used,
 *    and why. The diagnostic dump lists them.
 *
 * The parser calls the three entry points below in this order:
 *  1. uacParseScope(): find the AudioControl interface and the interfaces of
 *     the function (behaviour §1);
 *  2. uacParseControlSweep(): read the header, the entities with their
 *     controls and channel clusters, and the status endpoint;
 *  3. uacParseReferenceSweep(): report IDs that are named but never defined.
 *
 * All of it runs twice, first to count and then to fill the model
 * (uac_parse20_build.c), so every decision here has to come out the same in
 * both passes.
 *
 * A bad descriptor is as if absent: a later valid one with the same ID
 * counts. Of two valid ones the first counts (behaviour §2).
 */

#include "front/uac_parse20_internal.h"
#include "quirks/uac_quirks.h"

/**
 * uacIadCovers() - Tell whether an interface association is the one of the
 * AudioControl interface the class is bound to (behaviour §1).
 * @iad: the association.
 * @control: the AudioControl interface number.
 *
 * Normally the interface is one of the association's range. NuForce devices
 * start the range one interface too late, right after the AudioControl
 * interface; that is accepted too, if the association says it is USB Audio
 * 2.0.
 *
 * Return: TRUE if it is the function's association.
 */
static BOOL uacIadCovers(const struct Usb2IadDesc *iad, UBYTE control)
{
    if((control >= iad->bFirstInterface) && (control - iad->bFirstInterface < iad->bInterfaceCount))
    {
        return TRUE;
    }
    return (iad->bFirstInterface == control + 1) && (iad->bFunctionClass == AUDIO_CLASSCODE) &&
           (iad->bFunctionProtocol == ADC2_PROTOCOL_VERSION_20);
}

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
static BOOL uacScopeControl(struct UacBuild *build, const struct ClsDescWalk *walk)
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
 * uacScopeIad() - Check whether a descriptor is the function's interface
 * association, and remember its range of interfaces if so.
 * @build: the pass; ub_FirstInterface and ub_InterfaceCount are set on a
 * match.
 * @walk: a walk standing on any descriptor.
 *
 * Return: TRUE if it is.
 */
static BOOL uacScopeIad(struct UacBuild *build, const struct ClsDescWalk *walk)
{
    const struct Usb2IadDesc *association = (const struct Usb2IadDesc *) walk->cdw_Desc;

    if((walk->cdw_Type != UDT_INTERFACE_ASSOCIATION) || (walk->cdw_Length < sizeof(*association)) ||
       !uacIadCovers(association, build->ub_Set->uds_ControlInterface))
    {
        return FALSE;
    }
    build->ub_FirstInterface = association->bFirstInterface;
    build->ub_InterfaceCount = association->bInterfaceCount;
    return TRUE;
}

/**
 * uacParseScopeSet() - Fill ub_Scope, the set of interface numbers that
 * belong to the function. The stream parser looks for AudioStreaming
 * interfaces only among them.
 * @build: the pass, the association's range taken if there is one.
 *
 * The set is:
 *  - the interfaces of the association's range, as far as interface numbers
 *    go;
 *  - plus the AudioControl interface, which the NuForce range leaves out and
 *    which is all there is without an association;
 *  - minus those a quirk says to skip (only interfaces 0 to 31 can be).
 */
static void uacParseScopeSet(struct UacBuild *build)
{
    for(ULONG i = 0; (i < build->ub_InterfaceCount) && (build->ub_FirstInterface + i < UAC_INTERFACE_NUMBERS); i++)
    {
        clsBitSet(build->ub_Scope, build->ub_FirstInterface + i);
    }
    clsBitSet(build->ub_Scope, build->ub_Set->uds_ControlInterface);
    for(ULONG i = 0; i < sizeof(build->ub_Quirks->uq_SkipInterfaces) * CLS_BYTE_BITS; i++)
    {
        if((build->ub_Quirks->uq_SkipInterfaces >> i) & 1)
        {
            clsBitClear(build->ub_Scope, i);
        }
    }
}

/**
 * uacParseScope() - The first step: work out which part of the configuration
 * is this function (behaviour §1).
 * @build: the pass.
 *
 * Walks all the descriptors once, looking for the bound AudioControl
 * interface and the interface association that covers it. The first match of
 * each counts.
 *
 * Both are required, and ub_Fault says which is missing. Without the
 * AudioControl interface the parse ends here. Without only the association it
 * goes on, so the model still shows what the interface holds, but the fault
 * marks the function as lost.
 */
void uacParseScope(struct UacBuild *build)
{
    struct ClsDescWalk walk;
    BOOL control = FALSE;
    BOOL iad = FALSE;

    clsDescBegin(&walk, build->ub_Set->uds_Image, build->ub_Set->uds_ImageLength);
    while(clsDescNext(&walk))
    {
        control = control || uacScopeControl(build, &walk);
        iad = iad || uacScopeIad(build, &walk);
    }
    build->ub_Fault = !control ? UACF_NO_CONTROL_INTERFACE : !iad ? UACF_NO_IAD : UACF_NONE;
    if(control)
    {
        uacParseScopeSet(build);
    }
}

/**
 * uacParseHeader() - Read the AudioControl header (ADC 2.0 §4.7.2): the
 * version of the audio specification the function follows (bcdADC) and what
 * kind of product it says it is (bCategory).
 * @build: the pass; ub_Version and ub_Category are set.
 * @walk: a walk standing on a header descriptor.
 *
 * Only the first valid header counts; a short one is ignored. If none is
 * valid, ub_Version stays 0 and the finished function gets the fault
 * UACF_NO_HEADER.
 */
static void uacParseHeader(struct UacBuild *build, const struct ClsDescWalk *walk)
{
    const struct Adc2AcHeaderDesc *header = (const struct Adc2AcHeaderDesc *) walk->cdw_Desc;

    if((walk->cdw_Length < sizeof(*header)) || build->ub_Version)
    {
        return;
    }
    build->ub_Version = uacLe16(header->bcdADC);
    build->ub_Category = header->bCategory;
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
 * uacAddControlRows() - Turn an entity's control bitmaps into control rows
 * in the model.
 * @build: the pass.
 * @parsed: the entity, as read.
 *
 * The descriptor reader only noted where the bitmaps are. Each holds two bits
 * per control (absent, read-only or writable), and upd_Pairs says which
 * control each pair stands for in this type of descriptor. A row is added for
 * every control that is present and has a known kind.
 *
 * A feature unit has several bitmaps: the first is for the master, bitmap n
 * for channel n. So the bitmap's index is the row's channel. Other entities
 * have one bitmap or none.
 */
static void uacAddControlRows(struct UacBuild *build, const struct UacParsed *parsed)
{
    for(ULONG set = 0; set < parsed->upd_ControlSets; set++)
    {
        ULONG bitmap = uacLe(parsed->upd_Controls + set * parsed->upd_ControlBytes, parsed->upd_ControlBytes);

        for(ULONG pair = 0; pair < parsed->upd_PairCount; pair++)
        {
            struct UacControl row =
            {
                .uct_Channel = (UWORD) set,
                .uct_Entity = parsed->upd_Entity.ue_ID,
                .uct_Kind = parsed->upd_Pairs[pair],
                .uct_Access = uacAccess(bitmap, pair),
            };

            if(row.uct_Access && row.uct_Kind)
            {
                uacBuildControl(build, &row);
            }
        }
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
 * address the crosspoint, and the row keeps it in uct_Channel. 2.0 can
 * address ADC2_MIXER_CONTROLS of them; the descriptor reader has already cut
 * the bitmap there.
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

    uacAddControlRows(build, parsed);
    uacAddCrosspoints(build, parsed);
    if(build->ub_Added.ubc_Controls > UAC_MAX_CONTROLS)
    {
        uacBuildTrimControls(build, first);
        uacBuildDrop(build, offset, entity.ue_ID, UACD_TOO_MANY_CONTROLS);
    }
    entity.ue_FirstControl = (UWORD) first;
    entity.ue_ControlCount = (UWORD) (build->ub_Added.ubc_Controls - first);
    if(parsed->upd_Cluster)
    {
        struct UacCluster cluster;

        uacReadCluster(parsed->upd_Cluster, &cluster);
        entity.ue_Cluster = uacBuildCluster(build, &cluster);
    }
    uacBuildEntity(build, &entity);
    clsBitSet(build->ub_Valid, entity.ue_ID);
}

/**
 * uacParseControlSweep() - The second step: read everything that follows the
 * AudioControl interface descriptor, up to the next interface.
 * @build: the pass, the interface found by uacParseScope().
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
        else if((walk.cdw_Type == ADC2_CS_INTERFACE) && (walk.cdw_Subtype == ADC2_AC_HEADER))
        {
            uacParseHeader(build, &walk);
        }
        else if(uacParseEntity(&walk, &parsed))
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
        if(uacParseEntity(&walk, &parsed) && !clsBitTest(seen, parsed.upd_Entity.ue_ID))
        {
            clsBitSet(seen, parsed.upd_Entity.ue_ID);
            uacCheckReferences(build, &parsed, walk.cdw_Offset);
        }
    }
}
