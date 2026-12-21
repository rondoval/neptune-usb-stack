#ifndef CLSTEST_WBL_H
#define CLSTEST_WBL_H
/*
 *----------------------------------------------------------------------------
 *              library suites: the shared models a runner calls
 *----------------------------------------------------------------------------
 * A library suite's runner sees neptune.library's own headers, so not
 * whitebox.h, whose class prelude declares the library's calls as a class
 * makes them.  These are the shared models' functions it uses, documented
 * where wb_world.c defines them.
 */

void wbOut(const char *format, ...) __attribute__((format(printf, 1, 2)));
void wbFault(const char *format, ...) __attribute__((format(printf, 1, 2)));

#endif /* CLSTEST_WBL_H */
