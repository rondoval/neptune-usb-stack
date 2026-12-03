#ifndef CLS_COUNT_H
#define CLS_COUNT_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: array count
 *----------------------------------------------------------------------------
 * Generic: no class type appears here.
 */

/* The number of elements of an array */
#define CLS_COUNT(array) (sizeof(array) / sizeof((array)[0]))

#endif /* CLS_COUNT_H */
