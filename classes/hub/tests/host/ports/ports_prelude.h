#ifndef HUB_TESTS_PORTS_PRELUDE_H
#define HUB_TESTS_PORTS_PRELUDE_H
/*
 *----------------------------------------------------------------------------
 *              hub suite: what the folds see after the class's headers
 *----------------------------------------------------------------------------
 * The class turns the hub's little-endian status words into the 68k's order
 * with AROS_WORD2LE(), which swaps them. The host is little-endian, as the
 * wire is: there the words stay as they are.
 */

#undef AROS_WORD2LE
#define AROS_WORD2LE(x) ((UWORD) (x))

#endif /* HUB_TESTS_PORTS_PRELUDE_H */
