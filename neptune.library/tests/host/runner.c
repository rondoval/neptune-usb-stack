/*
 *----------------------------------------------------------------------------
 *              neptune.library suite: the whitebox runner
 *----------------------------------------------------------------------------
 * Builds a device and the classes from a script, then lets the library's own
 * psdHubClassScan(), built out of neptune.library.c by clstest.whitebox,
 * offer the device to the classes (classes.c), with the rest of the library
 * played by library.c.
 *
 * Script, one command a line, codes and IDs in hex, "*" for any:
 *   class <name> <pri> interface <class> <sub> <proto>
 *                            a class of that binding priority (UCCA_Priority)
 *                            taking an interface setting of those codes
 *   class <name> <pri> device <vendor>
 *                            one taking the device of that vendor
 *   class <name> <pri> holding <class> <sub> <proto>
 *                            one taking the device when a setting of it, in
 *                            any configuration, has those codes (cdceth)
 *   class <name> <pri> none  one taking nothing
 *   device <vendor> <product>
 *                            the device
 *   config <n>               a configuration; the first is the current one,
 *                            as enumeration leaves it
 *   interface <n> <alt> <class> <sub> <proto>
 *                            a setting of the last configuration; the first
 *                            of an interface number is its active one
 *   current <n>              the device's current configuration
 *   force <setting>|device <class>
 *                            the user forced a class there
 *   bound <setting> <class>  an active setting the class has bound already
 *   refuse config <n>        the device refuses that configuration
 *   refuse setting <setting> it refuses to switch to that alternate
 *   scan                     psdHubClassScan() on the device
 * A setting is "<config>.<interface>.<alternate>", in decimal.
 *
 * Lines: what classes.c and library.c print while the scan runs, then
 * "binding <setting>|device <class>" for each binding the device holds, the
 * models' "fault" lines, and "end".
 */

#include "scan.h"

#define LINE_SIZE 256
#define CODE_SIZE 8
#define HEX       16

struct ScanWorld world;

/**
 * struct ScanCommand - A script command.
 * @name: its first word
 * @run: what it does with the rest of the line
 */
struct ScanCommand
{
    const char *name;
    BOOL (*run)(const char *rest);
};

/**
 * scanSettingName() - The name of an interface setting: "<config>.<interface>.<alternate>".
 * @pif: the setting
 *
 * Return: its ID string, which the runner made that name
 */
const char *scanSettingName(const struct PsdInterface *pif)
{
    return (const char *) pif->pif_IDString;
}

/**
 * parseCode() - A code of the script: hex, or "*" for any.
 * @token: the code's text
 *
 * Return: the code, or SCAN_ANY
 */
static LONG parseCode(const char *token)
{
    return strcmp(token, "*") ? (LONG) strtol(token, NULL, HEX) : SCAN_ANY;
}

/**
 * findClass() - A class by its name.
 * @name: the name
 *
 * Return: the class, NULL if the script added none of that name
 */
static struct ScanClass *findClass(const char *name)
{
    for(ULONG index = 0; index < world.sw_ClassCount; index++)
    {
        if(!strcmp(world.sw_Classes[index]->sc_Name, name))
        {
            return world.sw_Classes[index];
        }
    }
    return NULL;
}

/**
 * setRule() - Read a class's rule from its script line.
 * @sc: the class
 * @rule: the rule's word
 * @codes: the codes that follow it
 * @count: how many there were
 *
 * Return: TRUE if the rule has the codes it needs
 */
static BOOL setRule(struct ScanClass *sc, const char *rule, char codes[SCAN_CODES][CODE_SIZE], int count)
{
    if((!strcmp(rule, "interface") || !strcmp(rule, "holding")) && count == SCAN_CODES)
    {
        sc->sc_Rule = strcmp(rule, "holding") ? SCAN_RULE_INTERFACE : SCAN_RULE_HOLDING;
        for(int index = 0; index < SCAN_CODES; index++)
        {
            sc->sc_Codes[index] = parseCode(codes[index]);
        }
        return TRUE;
    }
    if(!strcmp(rule, "device") && count == 1)
    {
        sc->sc_Rule = SCAN_RULE_DEVICE;
        sc->sc_Vendor = parseCode(codes[0]);
        return TRUE;
    }
    sc->sc_Rule = SCAN_RULE_NONE;
    return !strcmp(rule, "none") && count == 0;
}

/**
 * addClass() - "class <name> <pri> <rule> [codes]": a class, in the library's list by its priority.
 * @rest: the line after the command
 *
 * Return: TRUE if the line was right
 */
static BOOL addClass(const char *rest)
{
    char name[SCAN_NAME_SIZE];
    char rule[SCAN_NAME_SIZE];
    char codes[SCAN_CODES][CODE_SIZE];
    long priority;
    int fields = sscanf(rest, "%31s %ld %31s %7s %7s %7s", name, &priority, rule, codes[0], codes[1], codes[2]);
    struct ScanClass *sc;

    if(fields < 3 || world.sw_ClassCount >= SCAN_MAX_CLASSES || findClass(name))
    {
        return FALSE;
    }
    sc = calloc(1, sizeof(*sc));
    world.sw_Classes[world.sw_ClassCount++] = sc;
    snprintf(sc->sc_Name, sizeof(sc->sc_Name), "%s", name);
    sc->sc_Class.puc_Node.ln_Name = sc->sc_Name;
    sc->sc_Class.puc_Node.ln_Pri = (BYTE) priority;
    sc->sc_Class.puc_ClassName = (STRPTR) sc->sc_Name;
    sc->sc_Class.puc_ClassBase = &sc->sc_Base;
    Enqueue(&world.sw_Base->ps_Classes, &sc->sc_Class.puc_Node);
    return setRule(sc, rule, codes, fields - 3);
}

/**
 * addDevice() - "device <vendor> <product>": the device, with no configuration yet.
 * @rest: the line after the command
 *
 * Return: TRUE if the line was right
 */
static BOOL addDevice(const char *rest)
{
    unsigned int vendor;
    unsigned int product;
    struct PsdDevice *pd;

    if(world.sw_Device || sscanf(rest, "%x %x", &vendor, &product) != 2)
    {
        return FALSE;
    }
    pd = calloc(1, sizeof(*pd));
    world.sw_Device = pd;
    NEWLIST(&pd->pd_Configs);
    pd->pd_Hardware = scanHardware();
    pd->pd_VendorID = (UWORD) vendor;
    pd->pd_ProductID = (UWORD) product;
    snprintf(world.sw_Product, sizeof(world.sw_Product), "%04x:%04x", vendor, product);
    pd->pd_ProductStr = (STRPTR) world.sw_Product;
    pd->pd_IDString = (STRPTR) world.sw_Product;
    return TRUE;
}

/**
 * addConfig() - "config <n>": a configuration of the device.
 * @rest: the line after the command
 *
 * Return: TRUE if the line was right
 */
static BOOL addConfig(const char *rest)
{
    unsigned int number;
    struct PsdConfig *pc;

    if(!world.sw_Device || sscanf(rest, "%u", &number) != 1)
    {
        return FALSE;
    }
    pc = calloc(1, sizeof(*pc));
    pc->pc_Device = world.sw_Device;
    pc->pc_CfgNum = (UWORD) number;
    NEWLIST(&pc->pc_Interfaces);
    AddTail(&world.sw_Device->pd_Configs, &pc->pc_Node);
    if(!world.sw_Device->pd_CurrCfg)
    {
        world.sw_Device->pd_CurrCfg = pc->pc_CfgNum;
    }
    world.sw_Config = pc;
    return TRUE;
}

/**
 * findActive() - The active setting of an interface.
 * @pc: the configuration
 * @ifnum: the interface number
 *
 * Return: the setting, NULL if the configuration has no such interface
 */
static struct PsdInterface *findActive(struct PsdConfig *pc, UWORD ifnum)
{
    struct PsdInterface *pif;

    ForeachNode(&pc->pc_Interfaces, pif)
    {
        if(pif->pif_IfNum == ifnum)
        {
            return pif;
        }
    }
    return NULL;
}

/**
 * addInterface() - "interface <n> <alt> <class> <sub> <proto>": a setting of the last configuration.
 * @rest: the line after the command
 *
 * Return: TRUE if the line was right
 */
static BOOL addInterface(const char *rest)
{
    unsigned int number;
    unsigned int alternate;
    unsigned int codes[SCAN_CODES];
    struct PsdInterface *pif;
    struct PsdInterface *active;
    char *name;

    if(!world.sw_Config || sscanf(rest, "%u %u %x %x %x", &number, &alternate, &codes[0], &codes[1], &codes[2]) != 5 ||
       number >= SCAN_MAX_IFNUM)
    {
        return FALSE;
    }
    pif = calloc(1, sizeof(*pif));
    name = malloc(SCAN_NAME_SIZE);
    snprintf(name, SCAN_NAME_SIZE, "%u.%u.%u", world.sw_Config->pc_CfgNum, number, alternate);
    pif->pif_IDString = (STRPTR) name;
    pif->pif_Config = world.sw_Config;
    pif->pif_IfNum = (UWORD) number;
    pif->pif_Alternate = (UWORD) alternate;
    pif->pif_IfClass = (UWORD) codes[0];
    pif->pif_IfSubClass = (UWORD) codes[1];
    pif->pif_IfProto = (UWORD) codes[2];
    NEWLIST(&pif->pif_AlterIfs);
    active = findActive(world.sw_Config, pif->pif_IfNum);
    if(active)
    {
        pif->pif_ParentIf = active;
        AddTail(&active->pif_AlterIfs, &pif->pif_Node);
    }
    else
    {
        AddTail(&world.sw_Config->pc_Interfaces, &pif->pif_Node);
    }
    return TRUE;
}

/**
 * findSetting() - An interface setting by its name, active or not.
 * @name: "<config>.<interface>.<alternate>"
 *
 * Return: the setting, NULL if the device has none of that name
 */
static struct PsdInterface *findSetting(const char *name)
{
    struct PsdConfig *pc;
    struct PsdInterface *pif;
    struct PsdInterface *alternate;

    ForeachNode(&world.sw_Device->pd_Configs, pc)
    {
        ForeachNode(&pc->pc_Interfaces, pif)
        {
            if(!strcmp(scanSettingName(pif), name))
            {
                return pif;
            }
            ForeachNode(&pif->pif_AlterIfs, alternate)
            {
                if(!strcmp(scanSettingName(alternate), name))
                {
                    return alternate;
                }
            }
        }
    }
    return NULL;
}

/**
 * setCurrent() - "current <n>": the device's current configuration.
 * @rest: the line after the command
 *
 * Return: TRUE if the line was right
 */
static BOOL setCurrent(const char *rest)
{
    unsigned int number;

    if(!world.sw_Device || sscanf(rest, "%u", &number) != 1)
    {
        return FALSE;
    }
    world.sw_Device->pd_CurrCfg = (UWORD) number;
    return TRUE;
}

/**
 * addForced() - "force <setting>|device <class>": a binding the user forced.
 * @rest: the line after the command
 *
 * Return: TRUE if the line was right
 */
static BOOL addForced(const char *rest)
{
    struct ScanForced *forced = &world.sw_Forced[world.sw_ForcedCount];

    if(world.sw_ForcedCount >= SCAN_MAX_FORCED ||
       sscanf(rest, "%31s %31s", forced->sf_Setting, forced->sf_Class) != 2)
    {
        return FALSE;
    }
    world.sw_ForcedCount++;
    return TRUE;
}

/**
 * addBound() - "bound <setting> <class>": a binding the device holds before the scan.
 * @rest: the line after the command
 *
 * Return: TRUE if the line was right: an active setting and a class of the script
 */
static BOOL addBound(const char *rest)
{
    char setting[SCAN_NAME_SIZE];
    char name[SCAN_NAME_SIZE];
    struct PsdInterface *pif;
    struct ScanClass *sc;

    if(!world.sw_Device || sscanf(rest, "%31s %31s", setting, name) != 2)
    {
        return FALSE;
    }
    pif = findSetting(setting);
    sc = findClass(name);
    if(!pif || pif->pif_ParentIf || !sc)
    {
        return FALSE;
    }
    pif->pif_IfBinding = scanBind(sc, setting);
    pif->pif_ClsBinding = &sc->sc_Class;
    sc->sc_Class.puc_UseCnt++;
    return TRUE;
}

/**
 * refuse() - "refuse config <n>" or "refuse setting <setting>": what the device refuses.
 * @rest: the line after the command
 *
 * Return: TRUE if the line was right
 */
static BOOL refuse(const char *rest)
{
    unsigned int number;

    if(sscanf(rest, "config %u", &number) == 1 && number < SCAN_REFUSABLE_CONFIGS)
    {
        world.sw_RefusedConfigs |= 1UL << number;
        return TRUE;
    }
    return sscanf(rest, "setting %31s", world.sw_RefusedSetting) == 1;
}

/**
 * scan() - "scan": psdHubClassScan() on the device.
 * @rest: the line after the command, empty
 *
 * Return: TRUE if there is a device
 */
static BOOL scan(const char *rest)
{
    struct PsdBase *ps = world.sw_Base;

    if(!world.sw_Device || rest[0])
    {
        return FALSE;
    }
    psdHubClassScan(world.sw_Device);
    scanCheckReleased();
    return TRUE;
}

static const struct ScanCommand commands[] =
{
    { "class", addClass },
    { "device", addDevice },
    { "config", addConfig },
    { "interface", addInterface },
    { "current", setCurrent },
    { "force", addForced },
    { "bound", addBound },
    { "refuse", refuse },
    { "scan", scan },
};

/**
 * command() - Run one script line.
 * @line: the line, without its newline
 *
 * Return: TRUE if the runner knows it, an empty line and a "#" comment included
 */
static BOOL command(char *line)
{
    size_t length = strcspn(line, " ");
    const char *rest = line[length] ? line + length + 1 : line + length;

    if(!line[0] || line[0] == '#')
    {
        return TRUE;
    }
    for(size_t index = 0; index < sizeof(commands) / sizeof(commands[0]); index++)
    {
        if(strlen(commands[index].name) == length && !strncmp(line, commands[index].name, length))
        {
            return commands[index].run(rest);
        }
    }
    return FALSE;
}

/**
 * reportSetting() - Print a setting's binding, and fault one the library recorded wrongly.
 * @pif: the setting
 */
static void reportSetting(struct PsdInterface *pif)
{
    struct ScanClass *sc;

    if(!pif->pif_IfBinding)
    {
        return;
    }
    sc = scanBindingClass(pif->pif_IfBinding);
    if(pif->pif_ParentIf)
    {
        wbFault("%s bound but not active", scanSettingName(pif));
    }
    if(pif->pif_ClsBinding != &sc->sc_Class || strcmp(scanBindingSetting(pif->pif_IfBinding), scanSettingName(pif)))
    {
        wbFault("%s holds %s's binding of %s", scanSettingName(pif), sc->sc_Name,
                scanBindingSetting(pif->pif_IfBinding));
    }
    wbOut("binding %s %s", scanSettingName(pif), sc->sc_Name);
    sc->sc_Class.puc_UseCnt--;
    scanUnbind(pif->pif_IfBinding);
}

/**
 * reportDevice() - Print the device's binding, then free the device: each binding, setting and configuration.
 */
static void reportDevice(void)
{
    struct PsdDevice *pd = world.sw_Device;
    struct PsdConfig *pc;
    struct PsdInterface *pif;
    struct PsdInterface *alternate;

    if(pd->pd_DevBinding)
    {
        struct ScanClass *sc = scanBindingClass(pd->pd_DevBinding);

        if(pd->pd_ClsBinding != &sc->sc_Class)
        {
            wbFault("the device holds %s's binding under another class", sc->sc_Name);
        }
        wbOut("binding device %s", sc->sc_Name);
        sc->sc_Class.puc_UseCnt--;
        scanUnbind(pd->pd_DevBinding);
    }
    while((pc = (struct PsdConfig *) RemHead(&pd->pd_Configs)))
    {
        while((pif = (struct PsdInterface *) RemHead(&pc->pc_Interfaces)))
        {
            while((alternate = (struct PsdInterface *) RemHead(&pif->pif_AlterIfs)))
            {
                reportSetting(alternate);
                free(alternate->pif_IDString);
                free(alternate);
            }
            reportSetting(pif);
            free(pif->pif_IDString);
            free(pif);
        }
        free(pc);
    }
    free(pd);
}

/**
 * freeClasses() - Free the classes, and fault each whose use count does not match its bindings.
 */
static void freeClasses(void)
{
    for(ULONG index = 0; index < world.sw_ClassCount; index++)
    {
        struct ScanClass *sc = world.sw_Classes[index];

        if(sc->sc_Class.puc_UseCnt)
        {
            wbFault("%s's use count off by %d", sc->sc_Name, (int) (WORD) sc->sc_Class.puc_UseCnt);
        }
        free(sc);
    }
}

/**
 * main() - Run the script on stdin.
 *
 * Return: 0, or 2 for a script line the runner does not know
 */
int main(void)
{
    char line[LINE_SIZE];

    world.sw_Base = calloc(1, sizeof(*world.sw_Base));
    NEWLIST(&world.sw_Base->ps_Classes);
    while(fgets(line, sizeof(line), stdin))
    {
        line[strcspn(line, "\r\n")] = '\0';
        if(!command(line))
        {
            fprintf(stderr, "runner: cannot do \"%s\"\n", line);
            return 2;
        }
    }
    if(world.sw_Device)
    {
        reportDevice();
    }
    freeClasses();
    free(world.sw_Base);
    wbOut("end");
    return 0;
}
