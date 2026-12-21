/*
 *----------------------------------------------------------------------------
 *              bootkeyboard suite: the whitebox runner
 *----------------------------------------------------------------------------
 * Feeds boot-protocol reports to the class's own nParseKeys(), built out of
 * bootkeyboard.class.c by clstest.whitebox, and plays the devices it talks
 * to: input.device takes its key events, keyboard.device keeps the reset
 * handlers that Ctrl-Amiga-Amiga warns before the reboot.
 *
 * The class's context is a heap block of exactly its size, and a report a
 * block of exactly the endpoint's packet size, so AddressSanitizer stops a
 * write or read past either.
 *
 * Script, one command a line, numbers in hex where they are codes:
 *   set <name> <value>       capslock, isamap, extraemuldisable, rhenable,
 *                            resetdelay (the class's settings, at first its
 *                            defaults), packet (the endpoint's packet size,
 *                            at first 8), addevent (1: input.device takes
 *                            IND_ADDEVENT, as on OS 3.2)
 *   handler <name> <pri>     a reset handler on keyboard.device
 *   report <mods> [keys...]  a report: the modifier byte, then up to six key
 *                            usages; octets past the eighth are 0x55
 *   mark                     prints "mark", to tell one report's events from
 *                            the next's
 *   handlers                 prints "handler <name>" for each reset handler
 *                            keyboard.device holds, "handler (not ours)" for
 *                            one the script did not add
 * Lines: "event <code> <qualifier>" for each key event, the models' "cause",
 * "delay", "reboot" and "fault" lines, and "end" when the script is over.
 */

#include "whitebox_folds.h"
#include "bootkeyboard.class.h"

/* the octets of a boot-protocol keyboard report */
#define BOOT_REPORT_SIZE 8
/* what fills a packet past the boot report: a class that reads it sees junk */
#define PAST_REPORT_FILL 0x55
/* the most reset handlers a script adds */
#define MAX_HANDLERS 8
#define LINE_SIZE 256
/* the class's default reset delay, in seconds (bootkbd_LoadClassConfig) */
#define DEFAULT_RESET_DELAY 10

static struct NepHidBase classBase;
static struct NepClassHid *hid;
static struct WbDevice inputDevice;
static struct WbDevice keyboardDevice;
static struct List resetHandlers;
static struct Interrupt handlers[MAX_HANDLERS];
static char handlerNames[MAX_HANDLERS][32];
static ULONG handlerCount;

/**
 * inputBeginIO() - input.device: print the key event a request carries.
 * @request: an IOStdReq the class's nch_InpIOReq
 */
static void inputBeginIO(struct IORequest *request)
{
    struct IOStdReq *io = (struct IOStdReq *) request;
    struct InputEvent *event = io->io_Data;

    if(io->io_Command != hid->nch_InpCmd || io->io_Length != sizeof(struct InputEvent))
    {
        wbFault("input.device: command %u, length %u", io->io_Command, io->io_Length);
        return;
    }
    if(event->ie_Class != IECLASS_RAWKEY || event->ie_NextEvent)
    {
        wbFault("input.device: event class %u, or a chain", event->ie_Class);
    }
    wbOut("event %02x %04x", event->ie_Code, event->ie_Qualifier);
}

/**
 * keyboardBeginIO() - keyboard.device: add or remove a reset handler.
 * @request: an IOStdReq whose io_Data is the handler's Interrupt
 */
static void keyboardBeginIO(struct IORequest *request)
{
    struct IOStdReq *io = (struct IOStdReq *) request;
    struct Node *handler = io->io_Data;

    switch(io->io_Command)
    {
        case KBD_ADDRESETHANDLER:
            Enqueue(&resetHandlers, handler);
            break;
        case KBD_REMRESETHANDLER:
            if(!wbInList(&resetHandlers, handler))
            {
                wbFault("keyboard.device: removing a handler it does not hold");
                break;
            }
            Remove(handler);
            break;
        default:
            wbFault("keyboard.device: command %u", io->io_Command);
    }
}

/**
 * attach() - Make the class's context as binding a keyboard leaves it, with the class's default settings.
 *
 * Return: FALSE if input.device would not open
 */
static BOOL attach(void)
{
    struct MsgPort *port = CreateMsgPort();

    hid = calloc(1, sizeof(*hid));
    if(!port || !hid)
    {
        return FALSE;
    }
    classBase.nh_CurrentCGC.cgc_RHEnable = TRUE;
    classBase.nh_CurrentCGC.cgc_ResetDelay = DEFAULT_RESET_DELAY;
    hid->nch_ClsBase = &classBase;
    hid->nch_EP1PktSize = BOOT_REPORT_SIZE;
    hid->nch_InpMsgPort = port;
    hid->nch_InpIOReq = CreateIORequest(port, sizeof(struct IOStdReq));
    hid->nch_InpCmd = IND_WRITEEVENT;
    return hid->nch_InpIOReq && !OpenDevice((CONST_STRPTR) "input.device", 0, (struct IORequest *) hid->nch_InpIOReq, 0);
}

/**
 * setValue() - Carry out "set": one of the class's settings, or the world's.
 * @name:  the setting
 * @value: its value
 *
 * Return: FALSE if no setting has the name
 */
static BOOL setValue(const char *name, ULONG value)
{
    struct ClsGlobalCfg *cfg = &classBase.nh_CurrentCGC;
    const struct { const char *name; IPTR *field; } settings[] =
    {
        { "capslock", &cfg->cgc_CapsLock }, { "isamap", &cfg->cgc_ISAMap },
        { "extraemuldisable", &cfg->cgc_ExtraEmulDisable }, { "rhenable", &cfg->cgc_RHEnable },
        { "resetdelay", &cfg->cgc_ResetDelay }, { "packet", &hid->nch_EP1PktSize }
    };

    if(!strcmp(name, "addevent"))
    {
        hid->nch_InpCmd = value ? IND_ADDEVENT : IND_WRITEEVENT;
        return TRUE;
    }
    for(ULONG i = 0; i < sizeof(settings) / sizeof(settings[0]); i++)
    {
        if(!strcmp(name, settings[i].name))
        {
            *settings[i].field = value;
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * addHandler() - Carry out "handler": a reset handler on keyboard.device.
 * @name:     its name, printed when it is caused
 * @priority: its priority
 *
 * Return: FALSE if the script added too many
 */
static BOOL addHandler(const char *name, LONG priority)
{
    struct Interrupt *handler = &handlers[handlerCount];

    if(handlerCount == MAX_HANDLERS)
    {
        return FALSE;
    }
    snprintf(handlerNames[handlerCount], sizeof(handlerNames[0]), "%s", name);
    handler->is_Node.ln_Name = handlerNames[handlerCount++];
    handler->is_Node.ln_Pri = (BYTE) priority;
    Enqueue(&resetHandlers, &handler->is_Node);
    return TRUE;
}

/**
 * handlerName() - Name a reset handler the script added; one it did not is "(not ours)".
 * @node: the handler's node, read for nothing but its address
 *
 * Return: the name
 */
static const char *handlerName(const struct Node *node)
{
    for(ULONG i = 0; i < handlerCount; i++)
    {
        if(node == &handlers[i].is_Node)
        {
            return handlerNames[i];
        }
    }
    return "(not ours)";
}

/**
 * listHandlers() - Carry out "handlers": name the reset handlers keyboard.device holds.
 *
 * Return: TRUE
 */
static BOOL listHandlers(void)
{
    for(struct Node *node = resetHandlers.lh_Head; node->ln_Succ; node = node->ln_Succ)
    {
        wbOut("handler %s", handlerName(node));
    }
    return TRUE;
}

/**
 * report() - Carry out "report": one packet from the keyboard, to nParseKeys().
 * @args: the modifier byte and the key usages, in hex
 *
 * Return: FALSE if the line holds more than a boot report
 */
static BOOL report(char *args)
{
    ULONG packetSize = (ULONG) hid->nch_EP1PktSize;
    UBYTE *packet = malloc(packetSize);
    ULONG octet = 0;
    jmp_buf rebooted;

    if(!packet)
    {
        return FALSE;
    }
    memset(packet, PAST_REPORT_FILL, packetSize);
    memset(packet, 0, min(packetSize, BOOT_REPORT_SIZE));
    for(char *word = strtok(args, " \t"); word; word = strtok(NULL, " \t"))
    {
        if(octet == BOOT_REPORT_SIZE || octet == packetSize)
        {
            free(packet);
            return FALSE;
        }
        packet[octet] = (UBYTE) strtoul(word, NULL, 16);
        octet += octet ? 1 : 2;   /* the modifier byte, the reserved one, then the keys */
    }
    if(!setjmp(rebooted))
    {
        wbSetReboot(&rebooted);
        nParseKeys(hid, packet);
    }
    wbSetReboot(NULL);
    free(packet);
    return TRUE;
}

/**
 * command() - Carry out one line of the script.
 * @line: the line, without its newline
 *
 * Return: FALSE if the line is not a command the runner knows
 */
static BOOL command(char *line)
{
    char name[32];
    unsigned long value;
    long priority;

    if(sscanf(line, "set %31s %lu", name, &value) == 2)
    {
        return setValue(name, (ULONG) value);
    }
    if(sscanf(line, "handler %31s %ld", name, &priority) == 2)
    {
        return addHandler(name, (LONG) priority);
    }
    if(!strncmp(line, "report ", strlen("report ")))
    {
        return report(line + strlen("report "));
    }
    if(!strcmp(line, "mark"))
    {
        wbOut("mark");
        return TRUE;
    }
    if(!strcmp(line, "handlers"))
    {
        return listHandlers();
    }
    return !line[0] || line[0] == '#';
}

/**
 * main() - Run the script on stdin.
 *
 * Return: 0, or 2 for a script line the runner does not know
 */
int main(void)
{
    char line[LINE_SIZE];

    NEWLIST(&resetHandlers);
    wbAddDevice(&inputDevice, "input.device", inputBeginIO);
    wbAddDevice(&keyboardDevice, "keyboard.device", keyboardBeginIO);
    if(!attach())
    {
        wbFault("input.device would not open");
        return 1;
    }
    while(fgets(line, sizeof(line), stdin))
    {
        line[strcspn(line, "\r\n")] = '\0';
        if(!command(line))
        {
            fprintf(stderr, "runner: cannot do \"%s\"\n", line);
            return 2;
        }
    }
    wbOut("end");
    CloseDevice((struct IORequest *) hid->nch_InpIOReq);
    DeleteIORequest(hid->nch_InpIOReq);
    DeleteMsgPort(hid->nch_InpMsgPort);
    free(hid);
    return 0;
}
