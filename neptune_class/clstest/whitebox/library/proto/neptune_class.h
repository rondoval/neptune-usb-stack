#ifndef CLSTEST_WBL_PROTO_NEPTUNE_CLASS_H
#define CLSTEST_WBL_PROTO_NEPTUNE_CLASS_H
/*
 *----------------------------------------------------------------------------
 *              library suites: neptune.library's calls of a class
 *----------------------------------------------------------------------------
 * The library reaches a class through usbDoMethod() with the class's base in
 * UsbClsBase (puc->puc_ClassBase).  Here a call goes to the suite's runner,
 * which plays the classes: wblDoMethod() gets the base, the method and its
 * arguments.  It answers with a pointer, the binding a bind method makes: on
 * the host a pointer does not fit the 68k's IPTR.
 */

#include <exec/types.h>

/* the class's answer: the suite's runner defines it */
APTR wblDoMethod(struct Library *classbase, ULONG methodid, ...);

#define usbDoMethod(methodid, ...) wblDoMethod(UsbClsBase, (methodid), __VA_ARGS__)

#endif /* CLSTEST_WBL_PROTO_NEPTUNE_CLASS_H */
