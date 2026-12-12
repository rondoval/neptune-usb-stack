/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the parsers' two passes
 *----------------------------------------------------------------------------
 * Pure: a descriptor set in, the function model out (design §4.3), by the
 * rules of one version. It runs twice over the same steps: a counting pass
 * sizes the model, then a fill pass writes it (uac_parse_build.c). The
 * steps, in order:
 *  1. the scope, the version's: the bound AudioControl interface and the
 *     interfaces that make the function;
 *  2. the AudioControl sweep: header, entities with their control rows and
 *     clusters, status endpoint (uac_parse_control.c, each descriptor read
 *     by the version);
 *  3. the reference sweep: references no valid descriptor answers;
 *  4. the AudioStreaming interfaces (uac_parse_stream.c) and their
 *     alternates, each read by the version;
 *  5. after the fill pass, what needs the whole model: the header facts, the
 *     fault that loses the function, the version's facts, the alternates'
 *     positions and rate limits.
 * Rules (behaviour §2): every descriptor is checked against its fixed part
 * and its variable parts before a field is read; a bad descriptor is as if
 * absent; a failure stays local: the entity, pin or alternate is dropped,
 * the rest of the function is kept.
 */

#include <string.h>

#include "front/uac_parse_internal.h"

/**
 * uacParseRun() - Run one pass over the descriptor set.
 * @build: the pass.
 */
static void uacParseRun(struct UacBuild *build)
{
    build->ub_Rules->upr_Scope(build);
    if(build->ub_Fault == UACF_NO_CONTROL_INTERFACE)
    {
        return;
    }
    uacParseControlSweep(build);
    uacParseReferenceSweep(build);
    uacParseStreams(build);
}

/**
 * uacParseFault() - Tell what loses a parsed function, for every version.
 * @build: the fill pass.
 * @function: the model, its streams counted.
 *
 * Return: the scope search's fault; else UACF_NO_HEADER without a valid
 * header; else UACF_NO_STREAMS without an AudioStreaming interface, as a
 * MIDI device's AudioControl interface is; else UACF_NONE.
 */
static enum UacFault uacParseFault(const struct UacBuild *build, const struct UacFunction *function)
{
    if(build->ub_Fault != UACF_NONE)
    {
        return build->ub_Fault;
    }
    if(!build->ub_Version)
    {
        return UACF_NO_HEADER;
    }
    return function->uf_StreamCount ? UACF_NONE : UACF_NO_STREAMS;
}

/**
 * uacParseFinish() - Complete a filled model: its header facts, the facts
 * its version decides, and its alternates' positions and rate limits, which
 * need the whole graph.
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
    function->uf_RateCount = (UWORD) build->ub_Added.ubc_Rates;
    function->uf_Version = build->ub_Version;
    function->uf_Vendor = set->uds_Vendor;
    function->uf_Product = set->uds_Product;
    function->uf_Device = set->uds_Device;
    function->uf_Protocol = build->ub_Protocol;
    function->uf_Speed = set->uds_Speed;
    function->uf_ControlInterface = set->uds_ControlInterface;
    memcpy(function->uf_Interfaces, build->ub_Scope, sizeof(function->uf_Interfaces));
    function->uf_Category = build->ub_Category;
    function->uf_StatusEndpoint = build->ub_StatusEndpoint;
    function->uf_StatusInterval = build->ub_StatusInterval;
    function->uf_Fault = uacParseFault(build, function);
    build->ub_Rules->upr_Facts(build, function);
    uacFinishStreams(function);
}

/**
 * uacParseWith() - Parse a function by a version's rules (design §4.3).
 * @rules: the version's steps.
 * @set: the descriptor set.
 * @quirks: the quirk set in force; copied into the model.
 * @out: the model to fill, or NULL to count only.
 * @room: the size of @out.
 *
 * Return: the size the model needs. @out is filled only when it is at least
 * that big.
 */
ULONG uacParseWith(const struct UacParseRules *rules, const struct UacDescSet *set, const struct UacQuirks *quirks,
                   struct UacFunction *out, ULONG room)
{
    struct UacBuild count;

    uacBuildBegin(&count, rules, set, quirks, NULL, NULL);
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
    uacBuildBegin(&fill, rules, set, quirks, out, &count.ub_Added);
    uacParseRun(&fill);
    uacParseFinish(&fill);
    return size;
}
