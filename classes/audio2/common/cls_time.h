#ifndef CLS_TIME_H
#define CLS_TIME_H
/*
 *----------------------------------------------------------------------------
 *              class blocks: time units
 *----------------------------------------------------------------------------
 * Generic: no class type appears here. Unsigned, so a product or a shift of
 * one stays unsigned.
 */

#define CLS_MS_PER_SECOND       1000UL                                  /* milliseconds in a second */
#define CLS_MICROS_PER_MS       1000UL                                  /* microseconds in a millisecond */
#define CLS_MICROS_PER_SECOND   (CLS_MS_PER_SECOND * CLS_MICROS_PER_MS) /* microseconds in a second */

#endif /* CLS_TIME_H */
