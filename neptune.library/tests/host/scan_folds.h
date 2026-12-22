#ifndef NEPTUNE_LIBRARY_TESTS_SCAN_FOLDS_H
#define NEPTUNE_LIBRARY_TESTS_SCAN_FOLDS_H
/*
 *----------------------------------------------------------------------------
 *              neptune.library suite: what the scan's folds call
 *----------------------------------------------------------------------------
 * clstest.whitebox puts this after neptune.library.c's own #include lines in
 * the folds' unit: what the folds use that the file defines outside them.
 * The runner plays these functions (library.c); in the file they are static.
 */

/* the class a usbDoMethod() goes to: the one at hand (neptune.library.c) */
#define UsbClsBase puc->puc_ClassBase

/* the library's name, the origin of its error messages */
extern const char libname[];

/* the file's static helpers, played by library.c */
BOOL pLockListedDevice(struct PsdBase *ps, struct PsdDevice *pd);
STRPTR pCopyForcedBinding(struct PsdBase *ps, STRPTR devid, STRPTR ifid, STRPTR buf, ULONG size);
void pWakeForBinding(struct PsdBase *ps, struct PsdDevice *pd);
void pLinkPowerOff(struct PsdBase *ps, struct PsdDevice *pd, struct PsdPipe *pp);
void pLinkPowerOn(struct PsdBase *ps, struct PsdDevice *pd, struct PsdPipe *pp);

#endif /* NEPTUNE_LIBRARY_TESTS_SCAN_FOLDS_H */
