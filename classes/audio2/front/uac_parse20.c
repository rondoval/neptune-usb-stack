/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the ADC 2.0 parser
 *----------------------------------------------------------------------------
 * Pure: a descriptor set in, the function model out (design §4.3). It runs
 * twice over the same steps: a counting pass sizes the model, then a fill
 * pass writes it (uac_parse20_build.c). The steps, in order:
 *  1. the scope: the bound AudioControl interface and the interface
 *     association whose range is the function (uac_parse20_control.c);
 *  2. the AudioControl sweep: header, entities with their control rows and
 *     clusters, status endpoint (uac_parse20_control.c, each descriptor read
 *     by uac_parse20_entity.c);
 *  3. the reference sweep: references no valid descriptor answers;
 *  4. the AudioStreaming interfaces and their alternates
 *     (uac_parse20_stream.c);
 *  5. after the fill pass, what needs the whole model: the header facts, the
 *     alternates' positions and rate limits.
 * Rules (behaviour §2): every descriptor is checked against its fixed part
 * and its variable parts before a field is read; a bad descriptor is as if
 * absent; a failure stays local: the entity, pin or alternate is dropped,
 * the rest of the function is kept.
 */

#include <string.h>

#include "front/uac_parse20_internal.h"
#include "quirks/uac_quirks.h"

/**
 * uacParseRun() - Run one pass over the descriptor set.
 * @build: the pass.
 */
static void uacParseRun(struct UacBuild *build)
{
    uacParseScope(build);
    if(build->ub_Fault == UACF_NO_CONTROL_INTERFACE)
    {
        return;
    }
    uacParseControlSweep(build);
    uacParseReferenceSweep(build);
    uacParseStreams(build);
}

/**
 * uacParseFinish() - Complete a filled model: its header facts, and its
 * alternates' positions and rate limits, which need the whole graph.
 * @build: the fill pass.
 */
static void uacParseFinish(const struct UacBuild *build)
{
    struct UacFunction *function = build->ub_Function;
    const struct UacDescSet *set = build->ub_Set;

    function->uf_EntityCount = (UWORD) build->ub_Added.ubc_Entities;
    function->uf_ClusterCount = (UWORD) build->ub_Added.ubc_Clusters;
    function->uf_ControlCount = (UWORD) build->ub_Added.ubc_Controls;
    function->uf_StreamCount = (UWORD) build->ub_Added.ubc_Streams;
    function->uf_AltCount = (UWORD) build->ub_Added.ubc_Alts;
    function->uf_DropCount = (UWORD) build->ub_Added.ubc_Drops;
    function->uf_Version = build->ub_Version;
    function->uf_Vendor = set->uds_Vendor;
    function->uf_Product = set->uds_Product;
    function->uf_Device = set->uds_Device;
    function->uf_Protocol = build->ub_Protocol;
    function->uf_Speed = set->uds_Speed;
    function->uf_ControlInterface = set->uds_ControlInterface;
    function->uf_FirstInterface = build->ub_FirstInterface;
    function->uf_InterfaceCount = build->ub_InterfaceCount;
    function->uf_Category = build->ub_Category;
    function->uf_StatusEndpoint = build->ub_StatusEndpoint;
    function->uf_StatusInterval = build->ub_StatusInterval;
    function->uf_RateTarget = UACT_CLOCK_SOURCE;
    function->uf_OpenOrder = (build->ub_Quirks->uq_Bits & UACQ_LEGACY_ORDER) ? UACO_ALTERNATE_FIRST : UACO_CLOCK_FIRST;
    function->uf_Fault = (build->ub_Fault == UACF_NONE && !build->ub_Version) ? UACF_NO_HEADER : build->ub_Fault;
    uacFinishStreams(function);
}

/**
 * uacParse20() - Parse an ADC 2.0 function (design §4.3).
 * @set: the descriptor set.
 * @quirks: the quirk set in force; copied into the model.
 * @out: the model to fill, or NULL to count only.
 * @room: the size of @out.
 *
 * Return: the size the model needs. @out is filled only when it is at least
 * that big.
 */
ULONG uacParse20(const struct UacDescSet *set, const struct UacQuirks *quirks, struct UacFunction *out, ULONG room)
{
    struct UacBuild count;

    uacBuildBegin(&count, set, quirks, NULL, NULL);
    uacParseRun(&count);
    ULONG size = uacBuildLayout(&count.ub_Added, NULL);

    if(!out || (room < size))
    {
        return size;
    }
    struct UacBuild fill;

    memset(out, 0, size);
    uacBuildLayout(&count.ub_Added, out);
    out->uf_Quirks = *quirks;
    out->uf_Set = set;
    uacBuildBegin(&fill, set, quirks, out, &count.ub_Added);
    uacParseRun(&fill);
    uacParseFinish(&fill);
    return size;
}
