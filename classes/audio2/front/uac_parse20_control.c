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
 *    AudioStreaming, carry the audio (uac_parse_stream.c).
 *  - entity: a terminal, unit or clock inside the function, with an ID of 1
 *    to 255. Entities name each other by ID, which forms a graph.
 *  - control: a setting or a status value of an entity, such as a volume.
 *  - drop: a record of a descriptor, or part of one, that couldn't be used,
 *    and why. The diagnostic dump lists them.
 *
 * These are 2.0's steps of the shared sweeps (uac_parse_control.c):
 *  - uacParseScope20(): find the AudioControl interface and the interfaces
 *    of the function, by its interface association (behaviour §1);
 *  - uacParseHeader20(): read the header;
 *  - uacAddControlRows20(): turn an entity's bit pairs into control rows.
 *
 * All of it runs twice, first to count and then to fill the model
 * (uac_parse_build.c), so every decision here has to come out the same in
 * both passes.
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
           (iad->bFunctionProtocol == ADC_PROTOCOL_20);
}

/* The interfaces an interface association covers */
struct UacIadRange
{
    UacInterfaceNumber uir_First; /* bFirstInterface */
    UBYTE uir_Count;              /* bInterfaceCount: interfaces from uir_First; 0: no association found */
};

/**
 * uacScopeIad() - Check whether a descriptor is the function's interface
 * association, and remember its range of interfaces if so.
 * @build: the pass.
 * @walk: a walk standing on any descriptor.
 * @range: set on a match.
 *
 * Return: TRUE if it is.
 */
static BOOL uacScopeIad(const struct UacBuild *build, const struct ClsDescWalk *walk, struct UacIadRange *range)
{
    const struct Usb2IadDesc *association = (const struct Usb2IadDesc *) walk->cdw_Desc;

    if((walk->cdw_Type != UDT_INTERFACE_ASSOCIATION) || (walk->cdw_Length < sizeof(*association)) ||
       !uacIadCovers(association, build->ub_Set->uds_ControlInterface))
    {
        return FALSE;
    }
    range->uir_First = association->bFirstInterface;
    range->uir_Count = association->bInterfaceCount;
    return TRUE;
}

/**
 * uacParseScopeSet() - Fill ub_Scope, the set of interface numbers that
 * belong to the function. The stream parser looks for AudioStreaming
 * interfaces only among them.
 * @build: the pass.
 * @range: the association's range; empty if there is none.
 *
 * The set is:
 *  - the interfaces of the association's range, as far as interface numbers
 *    go;
 *  - plus the AudioControl interface, which the NuForce range leaves out and
 *    which is all there is without an association;
 *  - minus those a quirk says to skip (only interfaces 0 to 31 can be).
 */
static void uacParseScopeSet(struct UacBuild *build, const struct UacIadRange *range)
{
    for(ULONG i = 0; (i < range->uir_Count) && (range->uir_First + i < UAC_INTERFACE_NUMBERS); i++)
    {
        clsBitSet(build->ub_Scope, range->uir_First + i);
    }
    clsBitSet(build->ub_Scope, build->ub_Set->uds_ControlInterface);
    uacScopeSkipQuirks(build);
}

/**
 * uacParseScope20() - The first step: work out which part of the configuration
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
void uacParseScope20(struct UacBuild *build)
{
    struct ClsDescWalk walk;
    struct UacIadRange range = { 0 };
    BOOL control = FALSE;
    BOOL iad = FALSE;

    clsDescBegin(&walk, build->ub_Set->uds_Image, build->ub_Set->uds_ImageLength);
    while(clsDescNext(&walk))
    {
        control = control || uacScopeControl(build, &walk);
        iad = iad || uacScopeIad(build, &walk, &range);
    }
    build->ub_Fault = !control ? UACF_NO_CONTROL_INTERFACE : !iad ? UACF_NO_IAD : UACF_NONE;
    if(control)
    {
        uacParseScopeSet(build, &range);
    }
}

/**
 * uacParseHeader20() - Read the AudioControl header (ADC 2.0 §4.7.2): the
 * version of the audio specification the function follows (bcdADC) and what
 * kind of product it says it is (bCategory).
 * @build: the pass; ub_Version and ub_Category are set.
 * @walk: a walk standing on a header descriptor.
 *
 * Only the first valid header counts; a short one is ignored. If none is
 * valid, ub_Version stays 0 and the finished function gets the fault
 * UACF_NO_HEADER.
 */
void uacParseHeader20(struct UacBuild *build, const struct ClsDescWalk *walk)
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
 * uacAddControlRows20() - Turn an entity's control bitmaps into control rows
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
void uacAddControlRows20(struct UacBuild *build, const struct UacParsed *parsed)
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

