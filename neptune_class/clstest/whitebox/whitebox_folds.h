#ifndef CLSTEST_WHITEBOX_FOLDS_H
#define CLSTEST_WHITEBOX_FOLDS_H
/*
 *----------------------------------------------------------------------------
 *              class suites: what a class file's folds see first
 *----------------------------------------------------------------------------
 * clstest.whitebox puts this before the class file's own #include lines in
 * the folds' unit, and a runner includes it before the class's headers: the
 * models' header, then the register binding of an LVO's parameter (dev.h's
 * `ULONG unit asm("d0")`) dropped, as the host has no 68k registers. Host
 * headers spell theirs __asm__: included after this, they still build.
 */

#include "whitebox.h"

#define asm(binding)

#endif /* CLSTEST_WHITEBOX_FOLDS_H */
