#ifndef NEPTUNE_LIBRARY_TESTS_SCAN_H
#define NEPTUNE_LIBRARY_TESTS_SCAN_H
/*
 *----------------------------------------------------------------------------
 *              neptune.library suite: the class scan's world
 *----------------------------------------------------------------------------
 * The runner builds one device, its configurations, interfaces and alternate
 * settings, and the classes, then lets the library's own psdHubClassScan(),
 * built out of neptune.library.c by clstest.whitebox, offer the device to
 * them.  library.c plays the rest of the library the scan calls, classes.c
 * the classes.  A setting is named "<config>.<interface>.<alternate>", which
 * is also its ID string, the key of a forced binding.
 */

#include "wbl_folds.h"
#include "neptune.library.h"
#include <proto/exec.h>
#include "wbl.h"
#include "scan_folds.h"

#define SCAN_NAME_SIZE    32
#define SCAN_MAX_CLASSES  16
#define SCAN_MAX_FORCED   16
/* configuration numbers a refusal can name, 0 up to one below this (sw_RefusedConfigs) */
#define SCAN_REFUSABLE_CONFIGS 32
/* interface numbers a script may use, 0 up to one below this */
#define SCAN_MAX_IFNUM    32
/* a class code or vendor the script leaves open ("*"): any matches */
#define SCAN_ANY          (-1)
/* the codes of an interface rule: class, subclass, protocol */
#define SCAN_CODES        3

/* what a class binds */
enum ScanRule
{
    SCAN_RULE_NONE,      /* nothing, not even when forced */
    SCAN_RULE_INTERFACE, /* an interface setting of its codes; a forced one of any */
    SCAN_RULE_DEVICE,    /* the device of its vendor; a forced one of any */
    SCAN_RULE_HOLDING    /* the device, when a setting of it has its codes (cdceth); a forced one of any */
};

/**
 * struct ScanClass - A class of the run.
 * @sc_Base: the base the library calls it through (puc_ClassBase); first, so
 *           wblDoMethod() finds the class from it
 * @sc_Class: its node in the library's class list
 * @sc_Name: its name
 * @sc_Rule: what it binds
 * @sc_Codes: SCAN_RULE_INTERFACE and SCAN_RULE_HOLDING: the class, subclass and
 *            protocol it looks for
 * @sc_Vendor: SCAN_RULE_DEVICE: the vendor it takes
 */
struct ScanClass
{
    struct Library sc_Base;
    struct PsdUsbClass sc_Class;
    char sc_Name[SCAN_NAME_SIZE];
    enum ScanRule sc_Rule;
    LONG sc_Codes[SCAN_CODES];
    LONG sc_Vendor;
};

/**
 * struct ScanForced - A binding the user forced.
 * @sf_Setting: the interface setting, "device" for the device
 * @sf_Class: the class it is forced on
 */
struct ScanForced
{
    char sf_Setting[SCAN_NAME_SIZE];
    char sf_Class[SCAN_NAME_SIZE];
};

/**
 * struct ScanWorld - What a run builds.
 * @sw_Base: the library base the scan gets
 * @sw_Device: the device, NULL until the script makes it
 * @sw_Config: the script's last configuration, where its interfaces go
 * @sw_Classes: the classes, as the script added them
 * @sw_ClassCount: how many
 * @sw_Forced: the forced bindings
 * @sw_ForcedCount: how many
 * @sw_RefusedConfigs: bit n: the device refuses configuration n
 * @sw_RefusedSetting: a setting the device does not switch to, or empty
 * @sw_Product: the device's product string, "<vendor>:<product>"
 */
struct ScanWorld
{
    struct PsdBase *sw_Base;
    struct PsdDevice *sw_Device;
    struct PsdConfig *sw_Config;
    struct ScanClass *sw_Classes[SCAN_MAX_CLASSES];
    ULONG sw_ClassCount;
    struct ScanForced sw_Forced[SCAN_MAX_FORCED];
    ULONG sw_ForcedCount;
    ULONG sw_RefusedConfigs;
    char sw_RefusedSetting[SCAN_NAME_SIZE];
    char sw_Product[SCAN_NAME_SIZE];
};

extern struct ScanWorld world;

/* runner.c */
const char *scanSettingName(const struct PsdInterface *pif);

/* library.c */
struct PsdHardware *scanHardware(void);
BOOL scanLocksHeld(void);
void scanCheckReleased(void);
void scanResetAlternates(void);

/* classes.c */
APTR scanBind(struct ScanClass *sc, const char *setting);
void scanUnbind(APTR binding);
struct ScanClass *scanBindingClass(APTR binding);
const char *scanBindingSetting(APTR binding);

#endif /* NEPTUNE_LIBRARY_TESTS_SCAN_H */
