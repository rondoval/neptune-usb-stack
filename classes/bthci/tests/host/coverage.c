/*
 *----------------------------------------------------------------------------
 *                  bthci tests: the coverage build's flush
 *----------------------------------------------------------------------------
 * gcov writes its counts when the process ends; the suite reports them
 * while the library is still loaded, so it asks for them first. Host only:
 * the m68k leg doesn't build this file.
 */

#include "script.h"

#ifdef BTHCI_COVERAGE
void __gcov_dump(void);
#endif

/**
 * bthciHostCoverageFlush() - Write the coverage counts now; nothing in a build without coverage.
 */
void bthciHostCoverageFlush(void)
{
#ifdef BTHCI_COVERAGE
    __gcov_dump();
#endif
}
