/*
 *----------------------------------------------------------------------------
 *              neptune.library suite: the classes
 *----------------------------------------------------------------------------
 * Every class the script adds answers the library's methods by its rule
 * (struct ScanClass): an interface class takes a setting of its codes, a
 * device class the device of its vendor, a holding class the device when any
 * setting of it, in any configuration, has its codes; each anything forced on
 * it.
 * A binding is a heap block of exactly its size, freed when the class lets
 * go, so AddressSanitizer reports a binding the library loses or frees twice.
 *
 * Lines: "ask <class> <setting>|device yes|no" for an offer the class may
 * take, "force ..." for a forced one, "release <class> <setting>" when the
 * library lets go of a binding, "hubscan <class>" when it asks the class
 * bound to the device to scan the ports behind it.
 */

#include "scan.h"

#include <stdarg.h>

/**
 * struct ScanBinding - A class's binding.
 * @sb_Class: the class
 * @sb_Setting: the interface setting bound, "device" for the device
 */
struct ScanBinding
{
    struct ScanClass *sb_Class;
    char sb_Setting[SCAN_NAME_SIZE];
};

/**
 * codeMatches() - Test an interface's code against a class's rule.
 * @rule: the code the class takes, SCAN_ANY for any
 * @code: the interface's
 *
 * Return: TRUE if it matches
 */
static BOOL codeMatches(LONG rule, UWORD code)
{
    return rule == SCAN_ANY || rule == (LONG) code;
}

/**
 * codesMatch() - Test an interface setting against a class's codes.
 * @sc: the class
 * @pif: the setting
 *
 * Return: TRUE if class, subclass and protocol match
 */
static BOOL codesMatch(const struct ScanClass *sc, const struct PsdInterface *pif)
{
    return codeMatches(sc->sc_Codes[0], pif->pif_IfClass) && codeMatches(sc->sc_Codes[1], pif->pif_IfSubClass) &&
           codeMatches(sc->sc_Codes[2], pif->pif_IfProto);
}

/**
 * holds() - Test whether a setting of the device, in any configuration, has a class's codes.
 * @sc: the class
 * @pd: the device
 *
 * Return: TRUE if one has
 */
static BOOL holds(const struct ScanClass *sc, struct PsdDevice *pd)
{
    struct PsdConfig *pc;
    struct PsdInterface *pif;
    struct PsdInterface *alternate;

    ForeachNode(&pd->pd_Configs, pc)
    {
        ForeachNode(&pc->pc_Interfaces, pif)
        {
            if(codesMatch(sc, pif))
            {
                return TRUE;
            }
            ForeachNode(&pif->pif_AlterIfs, alternate)
            {
                if(codesMatch(sc, alternate))
                {
                    return TRUE;
                }
            }
        }
    }
    return FALSE;
}

/**
 * takesDevice() - Test whether a class takes the device, by its rule.
 * @sc: the class
 * @pd: the device
 * @forced: the user forced the class on it
 *
 * Return: TRUE if it does
 */
static BOOL takesDevice(const struct ScanClass *sc, struct PsdDevice *pd, BOOL forced)
{
    if(sc->sc_Rule == SCAN_RULE_DEVICE)
    {
        return forced || codeMatches(sc->sc_Vendor, pd->pd_VendorID);
    }
    if(sc->sc_Rule == SCAN_RULE_HOLDING)
    {
        return forced || holds(sc, pd);
    }
    return FALSE;
}

/**
 * askInterface() - An interface setting offered to a class.
 * @sc: the class
 * @pif: the setting
 * @forced: the user forced the class on it
 *
 * Return: the binding, NULL if the class declines
 */
static APTR askInterface(struct ScanClass *sc, struct PsdInterface *pif, BOOL forced)
{
    const char *setting = scanSettingName(pif);
    BOOL takes = sc->sc_Rule == SCAN_RULE_INTERFACE && (forced || codesMatch(sc, pif));

    wbOut("%s %s %s %s", forced ? "force" : "ask", sc->sc_Name, setting, takes ? "yes" : "no");
    return takes ? scanBind(sc, setting) : NULL;
}

/**
 * askDevice() - The device offered to a class as a whole.
 * @sc: the class
 * @pd: the device
 * @forced: the user forced the class on it
 *
 * Return: the binding, NULL if the class declines
 */
static APTR askDevice(struct ScanClass *sc, struct PsdDevice *pd, BOOL forced)
{
    BOOL takes = takesDevice(sc, pd, forced);

    if(pd != world.sw_Device)
    {
        wbFault("%s offered another device", sc->sc_Name);
    }
    wbOut("%s %s device %s", forced ? "force" : "ask", sc->sc_Name, takes ? "yes" : "no");
    return takes ? scanBind(sc, "device") : NULL;
}

/**
 * release() - The library lets go of a binding the class made.
 * @sc: the class
 * @binding: the binding
 *
 * Return: NULL
 */
static APTR release(struct ScanClass *sc, APTR binding)
{
    if(scanBindingClass(binding) != sc)
    {
        wbFault("%s told to release %s's binding", sc->sc_Name, scanBindingClass(binding)->sc_Name);
    }
    wbOut("release %s %s", sc->sc_Name, scanBindingSetting(binding));
    scanUnbind(binding);
    return NULL;
}

/**
 * wblDoMethod() - A method call of the library's on a class.
 * @classbase: the class's base
 * @methodid: the method (UCM_*); the argument follows
 *
 * The library asks a class only with the device and PBase locked.
 *
 * Return: the binding for a bind method, NULL for a refusal or any other method
 */
APTR wblDoMethod(struct Library *classbase, ULONG methodid, ...)
{
    struct ScanClass *sc = (struct ScanClass *) classbase;
    va_list args;
    APTR argument;

    va_start(args, methodid);
    argument = va_arg(args, APTR);
    va_end(args);
    if(!scanLocksHeld())
    {
        wbFault("%s called without the device and PBase locks", sc->sc_Name);
    }
    switch(methodid)
    {
        case UCM_AttemptInterfaceBinding:
            return askInterface(sc, argument, FALSE);
        case UCM_ForceInterfaceBinding:
            return askInterface(sc, argument, TRUE);
        case UCM_AttemptDeviceBinding:
            return askDevice(sc, argument, FALSE);
        case UCM_ForceDeviceBinding:
            return askDevice(sc, argument, TRUE);
        case UCM_ReleaseInterfaceBinding:
            return release(sc, argument);
        case UCM_HubClassScan:
            wbOut("hubscan %s", sc->sc_Name);
            return NULL;
        default:
            wbFault("%s: method %lx", sc->sc_Name, (unsigned long) methodid);
            return NULL;
    }
}

/**
 * scanBind() - Make a class's binding, as its bind methods do.
 * @sc: the class
 * @setting: the interface setting bound, "device" for the device
 *
 * Return: the binding, freed by scanUnbind()
 */
APTR scanBind(struct ScanClass *sc, const char *setting)
{
    struct ScanBinding *binding = calloc(1, sizeof(*binding));

    binding->sb_Class = sc;
    snprintf(binding->sb_Setting, sizeof(binding->sb_Setting), "%s", setting);
    return binding;
}

/**
 * scanUnbind() - Free a binding.
 * @binding: what scanBind() made
 */
void scanUnbind(APTR binding)
{
    free(binding);
}

/**
 * scanBindingClass() - The class a binding belongs to.
 * @binding: what scanBind() made
 *
 * Return: the class
 */
struct ScanClass *scanBindingClass(APTR binding)
{
    return ((struct ScanBinding *) binding)->sb_Class;
}

/**
 * scanBindingSetting() - What a binding binds.
 * @binding: what scanBind() made
 *
 * Return: the interface setting's name, "device" for the device
 */
const char *scanBindingSetting(APTR binding)
{
    return ((struct ScanBinding *) binding)->sb_Setting;
}
