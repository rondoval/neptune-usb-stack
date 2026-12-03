#ifndef CLS_LIMITS_H
#define CLS_LIMITS_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: the largest LONG and ULONG
 *----------------------------------------------------------------------------
 * Generic: no class type appears here. LONG and ULONG are 32 bits on the 68k
 * and in the host suite, where <limits.h>'s LONG_MAX is a 64-bit long's.
 */

#define CLS_LONG_MAX    0x7fffffffL     /* the largest LONG */
#define CLS_ULONG_MAX   0xffffffffUL    /* the largest ULONG */

#endif /* CLS_LIMITS_H */
