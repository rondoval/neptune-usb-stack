#ifndef CLS_MEMORY_H
#define CLS_MEMORY_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: memory layout and access order
 *----------------------------------------------------------------------------
 * Generic: no class type appears here.
 */

#include <exec/types.h>

/* Keeps the compiler from moving memory accesses across it: an interrupt
   between two stores must see them in program order. On the one 68k CPU no
   hardware barrier is needed. */
#define CLS_ORDER() __asm__ volatile("" ::: "memory")

/**
 * clsAlign() - Round a size up to an alignment.
 * @size: the size.
 * @alignment: a power of two.
 *
 * Return: the size rounded up.
 */
static inline ULONG clsAlign(ULONG size, ULONG alignment)
{
    return (size + alignment - 1) & ~(alignment - 1);
}

#endif /* CLS_MEMORY_H */
