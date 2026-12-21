#ifndef CLSTEST_WBL_FOLDS_H
#define CLSTEST_WBL_FOLDS_H
/*
 *----------------------------------------------------------------------------
 *              library suites: what neptune.library's folds see first
 *----------------------------------------------------------------------------
 * clstest.whitebox puts this before neptune.library.c's own #include lines in
 * the folds' unit, and a library suite's runner includes it before the
 * library's headers, so both see the library's structures alike.  What the
 * host needs in front of them:
 *
 *   - no 68k register bindings (`struct PsdBase *ps asm("a6")`), and no
 *     calling-convention keyword in the NDK's prototypes;
 *   - the NDK's time structures under their new names, as the host's libc
 *     owns struct timeval, and timerequest, the old name the library's
 *     structures use, pointing at the new one;
 *   - the library's own build settings: no global library bases, and the
 *     version, which only the top-level CMakeLists.txt gives (any value
 *     builds);
 *   - nep_otherstack.h left out: its check for a loaded Poseidon reads
 *     ExecBase, which the host models do not give (class suites:
 *     include/common.h), and no fold a suite builds makes that check.
 *
 * The library's calls of its own functions go through library/inline/neptune.h,
 * which clstest.whitebox makes from neptune.sfd; its calls of a class through
 * library/proto/neptune_class.h.
 */

#define asm(binding)
#define __stdargs
#define __USE_NEW_TIMEVAL__
#define timerequest TimeRequest

#define __NOLIBBASE__
#define NEPTUNE_VERSION    0
#define NEPTUNE_REVISION   0
#define NEPTUNE_DATE       "01.01.2026"
#define NEPTUNE_DIST_NAME  "whitebox"
#define NEPTUNE_CPU        "host"
#define NEPTUNE_BUILD_TAIL ""

#define NEPTUNE_OTHERSTACK_H

#endif /* CLSTEST_WBL_FOLDS_H */
