/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the bounded graph walk
 *----------------------------------------------------------------------------
 * Pure. Depth first, without recursion: an explicit stack of at most one frame per
 * entity ID, because each entity is entered once. An edge to an entity on the
 * current path is a loop; an edge to one visited before on another path is a
 * join, and is skipped under either policy. An edge to an ID the model has
 * no entity for is skipped (the parser records the drop).
 */

#include <string.h>

#include "model/uac_graph.h"
#include "common/cls_bits.h"
#include "common/cls_branch.h"

#define UAC_ID_BYTES       CLS_BIT_BYTES(UAC_ENTITY_IDS)
#define UAC_EVERY_EDGE     0xffff   /* ugf_End for every edge: no ID list is this long */

/* One entity on the walk's path, and where its edges stand */
struct UacGraphFrame
{
    /* the entity on the path */
    const struct UacEntity *ugf_Entity;
    /* the frame follows the edges ugf_Next to ugf_End - 1 of its entity's ID
       list: all of them, or the one the visitor pinned */
    UWORD ugf_Next;          /* the next edge, or the next entity to scan downstream */
    UWORD ugf_End;           /* the edge after the last to follow; UAC_EVERY_EDGE: the list's end */
};

struct UacGraphWalk
{
    const struct UacFunction *ugw_Function;         /* the model walked */
    const struct UacVisitor *ugw_Visitor;           /* its callback, direction and loop policy */
    APTR ugw_Context;                               /* passed to the visitor */
    ULONG ugw_Depth;                                /* frames on ugw_Stack: the path's length */
    UBYTE ugw_Visited[UAC_ID_BYTES];                /* one bit per ID: visited */
    UBYTE ugw_OnPath[UAC_ID_BYTES];                 /* one bit per ID: on the current path */
    struct UacGraphFrame ugw_Stack[UAC_ENTITY_IDS]; /* the current path, the start first */
};

/**
 * uacIsClockKind() - Tell clock entities from terminals and units.
 * @kind: a UACE_* kind.
 *
 * Return: TRUE for clock sources, selectors and multipliers, whose sources are
 * clock IDs rather than audio.
 */
BOOL uacIsClockKind(enum UacEntityKind kind)
{
    return (kind == UACE_CLOCK_SOURCE) || (kind == UACE_CLOCK_SELECTOR) || (kind == UACE_CLOCK_MULTIPLIER);
}

/**
 * uacGraphIds() - Give the IDs an entity's edges lead to, for the walks that
 * follow the lists entities hold: upstream, an audio entity's sources; on the
 * clock path, a clock entity's sources, or the one clock a terminal or rate
 * converter names. No entity lists who takes from it, so a downstream walk
 * scans instead (uacGraphDownstream()) and gets none here.
 * @entity: the entity.
 * @direction: the walk's direction.
 * @count: set to the number of IDs; 0 for none.
 *
 * Return: the IDs; NULL, or a list @count says is empty, for none.
 */
static const UBYTE *uacGraphIds(const struct UacEntity *entity, enum UacGraphDirection direction, ULONG *count)
{
    BOOL clock = uacIsClockKind(entity->ue_Kind);
    BOOL clocked = (entity->ue_Kind == UACE_INPUT_TERMINAL) || (entity->ue_Kind == UACE_OUTPUT_TERMINAL) ||
                   (entity->ue_Kind == UACE_RATE_CONVERTER);

    *count = 0;
    switch(direction)
    {
        case UACG_UPSTREAM:
            *count = clock ? 0 : entity->ue_SourceCount;
            return entity->ue_Sources;
        case UACG_CLOCK:
            *count = clock ? entity->ue_SourceCount : (clocked ? 1 : 0);
            return clock ? entity->ue_Sources : &entity->ue_ClockID;
        case UACG_DOWNSTREAM:
            break;
    }
    return NULL;
}

/**
 * uacGraphTakes() - Tell whether an entity takes another as an audio source.
 * @entity: the entity.
 * @id: the other's ID.
 *
 * Return: TRUE if one of its audio sources is @id.
 */
static BOOL uacGraphTakes(const struct UacEntity *entity, UacEntityId id)
{
    return !uacIsClockKind(entity->ue_Kind) && entity->ue_Sources &&
           memchr(entity->ue_Sources, id, entity->ue_SourceCount);
}

/**
 * uacGraphDownstream() - Step a frame to its next downstream edge.
 * @function: the model.
 * @frame: the frame; its scan position moves on.
 *
 * Return: the next entity that takes the frame's entity as a source, or NULL.
 */
static const struct UacEntity *uacGraphDownstream(const struct UacFunction *function, struct UacGraphFrame *frame)
{
    while(frame->ugf_Next < function->uf_EntityCount)
    {
        const struct UacEntity *candidate = &function->uf_Entities[frame->ugf_Next++];

        if(uacGraphTakes(candidate, frame->ugf_Entity->ue_ID))
        {
            return candidate;
        }
    }
    return NULL;
}

/**
 * uacGraphNext() - Step a frame to its next edge: downstream, the next entity
 * that takes it as a source; on the walks that follow ID lists, the next edge
 * of its range.
 * @walk: the walk.
 * @frame: the frame; its edge position moves on.
 *
 * Return: the entity the edge leads to, or NULL when the frame has no edge
 * left. Edges to IDs without an entity are passed over.
 */
static const struct UacEntity *uacGraphNext(struct UacGraphWalk *walk, struct UacGraphFrame *frame)
{
    enum UacGraphDirection direction = walk->ugw_Visitor->uv_Direction;
    ULONG count;

    if(direction == UACG_DOWNSTREAM)
    {
        return uacGraphDownstream(walk->ugw_Function, frame);
    }
    const UBYTE *ids = uacGraphIds(frame->ugf_Entity, direction, &count);
    ULONG end = clsLeast(frame->ugf_End, count);

    while(frame->ugf_Next < end)
    {
        const struct UacEntity *target = uacFindEntity(walk->ugw_Function, ids[frame->ugf_Next++]);

        if(target)
        {
            return target;
        }
    }
    return NULL;
}

/**
 * uacGraphEnter() - Visit an entity and put it on the path. The visitor's
 * answer sets the edges its frame follows: every one, or only the one it
 * pins (a selector's pin). A downstream walk has no edge numbers to pin, and
 * follows every edge.
 * @walk: the walk.
 * @entity: the entity, not visited yet.
 * @from: the entity whose edge led here, or NULL for the start.
 *
 * Return: TRUE if the visitor ended the walk.
 */
static BOOL uacGraphEnter(struct UacGraphWalk *walk, const struct UacEntity *entity, const struct UacEntity *from)
{
    LONG answer = walk->ugw_Visitor->uv_Visit(walk->ugw_Context, entity, from);

    clsBitSet(walk->ugw_Visited, entity->ue_ID);
    if((answer == UACG_STOP) || (answer == UACG_PRUNE))
    {
        return answer == UACG_STOP;
    }
    struct UacGraphFrame *frame = &walk->ugw_Stack[walk->ugw_Depth++];
    BOOL pinned = (answer > UACG_FOLLOW_ALL) && (walk->ugw_Visitor->uv_Direction != UACG_DOWNSTREAM);

    frame->ugf_Entity = entity;
    frame->ugf_Next = pinned ? (UWORD) (answer - 1) : 0;
    frame->ugf_End = pinned ? (UWORD) answer : UAC_EVERY_EDGE;
    clsBitSet(walk->ugw_OnPath, entity->ue_ID);
    return FALSE;
}

/**
 * uacGraphWalk() - Walk the graph from an entity, calling a visitor once for
 * every entity reached.
 * @function: the model.
 * @start: the ID to start from; the visitor sees it first.
 * @visitor: what to call, which edges to follow, and what a loop does.
 * @context: passed to the visitor.
 *
 * Return: UACG_DONE, UACG_STOPPED or UACG_LOOP. A start ID without an entity
 * is a walk over nothing: UACG_DONE.
 */
enum UacGraphResult uacGraphWalk(const struct UacFunction *function, UacEntityId start,
                                 const struct UacVisitor *visitor, APTR context)
{
    struct UacGraphWalk walk = { function, visitor, context, 0, { 0 }, { 0 }, { { 0 } } };
    const struct UacEntity *entity = uacFindEntity(function, start);

    if(entity && uacGraphEnter(&walk, entity, NULL))
    {
        return UACG_STOPPED;
    }
    while(walk.ugw_Depth)
    {
        struct UacGraphFrame *frame = &walk.ugw_Stack[walk.ugw_Depth - 1];
        const struct UacEntity *target = uacGraphNext(&walk, frame);

        if(!target)
        {
            clsBitClear(walk.ugw_OnPath, frame->ugf_Entity->ue_ID);
            walk.ugw_Depth--;
        }
        else if(clsBitTest(walk.ugw_OnPath, target->ue_ID))
        {
            if(visitor->uv_LoopPolicy == UACG_LOOP_FAILS)
            {
                return UACG_LOOP;
            }
        }
        else if(!clsBitTest(walk.ugw_Visited, target->ue_ID) && uacGraphEnter(&walk, target, frame->ugf_Entity))
        {
            return UACG_STOPPED;
        }
    }
    return UACG_DONE;
}
