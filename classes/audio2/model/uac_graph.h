#ifndef UAC_GRAPH_H
#define UAC_GRAPH_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the bounded graph walk
 *----------------------------------------------------------------------------
 * One walk over the entity graph with a visitor (design §17.2, pattern 10).
 * It owns the visited set and the loop policy, so "graph walks are acyclic
 * and bounded" (arch §2) holds here and nowhere else.
 */

#include "model/uac_model.h"

/* Which edges a walk follows */
enum UacGraphDirection : UBYTE
{
    UACG_UPSTREAM,    /* to each entity's audio sources */
    UACG_DOWNSTREAM,  /* to the entities that take this one as an audio source */
    UACG_CLOCK        /* terminal to its clock, through selectors and multipliers */
};

/* What a walk does when an edge leads back onto its own path */
enum UacLoopPolicy : UBYTE
{
    UACG_LOOP_FAILS,  /* a path walk: the walk fails (behaviour §2) */
    UACG_LOOP_SKIPS   /* a collecting walk: the edge is skipped */
};

/* How a walk ended */
enum UacGraphResult : UBYTE
{
    UACG_DONE,        /* every reachable entity was visited */
    UACG_STOPPED,     /* the visitor ended it */
    UACG_LOOP         /* a loop, under UACG_LOOP_FAILS */
};

/* A visitor's answer for one entity; a number above 0 follows only that edge
   (1-based: a selector's pin) */
#define UACG_FOLLOW_ALL  0
#define UACG_PRUNE       (-1)   /* follow none of its edges */
#define UACG_STOP        (-2)   /* end the walk */

typedef LONG (*UacVisit)(APTR context, const struct UacEntity *entity, const struct UacEntity *from);

struct UacVisitor
{
    UacVisit uv_Visit;       /* once per entity reached; answers UACG_FOLLOW_ALL, an edge, UACG_PRUNE or UACG_STOP */
    enum UacGraphDirection uv_Direction; /* which links the walk follows */
    enum UacLoopPolicy uv_LoopPolicy;    /* what a loop does to the walk */
};

enum UacGraphResult uacGraphWalk(const struct UacFunction *function, UacEntityId start,
                                 const struct UacVisitor *visitor, APTR context);
BOOL uacIsClockKind(enum UacEntityKind kind);

#endif /* UAC_GRAPH_H */
