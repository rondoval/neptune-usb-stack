#ifndef BTHCI_TESTS_SCRIPT_H
#define BTHCI_TESTS_SCRIPT_H
/*
 *----------------------------------------------------------------------------
 *                  bthci tests: the script runner
 *----------------------------------------------------------------------------
 * The host library's entry points (script.c, coverage.c); the m68k leg's
 * program has the script runner only.
 */

#include <exec/types.h>

ULONG bthciHostScript(const char *script, char *out, ULONG size);
void bthciHostCoverageFlush(void);

#endif /* BTHCI_TESTS_SCRIPT_H */
