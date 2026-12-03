#ifndef CLS_BITS_H
#define CLS_BITS_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: bit sets
 *----------------------------------------------------------------------------
 * Generic: no class type appears here. A bit set is an array of bytes; bit n
 * is in byte n / 8, the lowest bit first.
 */

#include <exec/types.h>

#define CLS_BYTE_BITS    8       /* bits in a byte */
#define CLS_BYTE_SHIFT   3       /* bit number to byte: n >> 3 */
#define CLS_BIT_MASK     7       /* bit number to bit in its byte: n & 7 */

/* The bytes of a set of @bits bits, a multiple of 8 */
#define CLS_BIT_BYTES(bits) ((bits) / CLS_BYTE_BITS)

/**
 * clsBitTest() - Test a bit.
 * @set: the set.
 * @bit: the bit number.
 *
 * Return: TRUE if it is set.
 */
static inline BOOL clsBitTest(const UBYTE *set, ULONG bit)
{
    return (BOOL) ((set[bit >> CLS_BYTE_SHIFT] >> (bit & CLS_BIT_MASK)) & 1);
}

/**
 * clsBitTestHigh() - Test a bit of a set laid out the other way: bit n in
 * byte n / 8, the highest bit first, as the USB audio bitmaps that list a
 * mixer's crosspoints are.
 * @set: the set.
 * @bit: the bit number.
 *
 * Return: TRUE if it is set.
 */
static inline BOOL clsBitTestHigh(const UBYTE *set, ULONG bit)
{
    return (BOOL) ((set[bit >> CLS_BYTE_SHIFT] >> (CLS_BIT_MASK - (bit & CLS_BIT_MASK))) & 1);
}

/**
 * clsBitSet() - Set a bit.
 * @set: the set.
 * @bit: the bit number.
 */
static inline void clsBitSet(UBYTE *set, ULONG bit)
{
    set[bit >> CLS_BYTE_SHIFT] |= (UBYTE) (1 << (bit & CLS_BIT_MASK));
}

/**
 * clsBitClear() - Clear a bit.
 * @set: the set.
 * @bit: the bit number.
 */
static inline void clsBitClear(UBYTE *set, ULONG bit)
{
    set[bit >> CLS_BYTE_SHIFT] &= (UBYTE) ~(1 << (bit & CLS_BIT_MASK));
}

#endif /* CLS_BITS_H */
