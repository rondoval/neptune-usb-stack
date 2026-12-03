#ifndef CLS_BRANCH_H
#define CLS_BRANCH_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: branch hints for the hot paths
 *----------------------------------------------------------------------------
 * Emu68 translates a forward branch as not taken: when it is taken, the
 * translated block ends there and the dispatcher looks the next one up by
 * its 68k address. The per-packet paths mark their rare cases, so gcc lays
 * the common case out as the fall-through and a hook runs as one block from
 * entry to return.
 */

#include <exec/types.h>

#define CLS_LIKELY(condition)   __builtin_expect(!!(condition), 1)
#define CLS_UNLIKELY(condition) __builtin_expect(!!(condition), 0)
#define CLS_SIGN_SHIFT          31     /* a LONG shifted right by it: all ones if negative, else 0 */

/**
 * clsLeast() - Give the smaller of two values without a branch: gcc turns a
 * conditional into a jump over one move, which is taken half the time or
 * more. Both values and their difference stay below 2^31.
 * @first: one value.
 * @second: the other.
 *
 * Return: the smaller.
 */
static inline ULONG clsLeast(ULONG first, ULONG second)
{
    LONG difference = (LONG) (first - second);

    return second + (ULONG) (difference & (difference >> CLS_SIGN_SHIFT));
}

#endif /* CLS_BRANCH_H */
