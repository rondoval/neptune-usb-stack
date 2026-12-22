/*
 *----------------------------------------------------------------------------
 *              arosx suite: the whitebox runner
 *----------------------------------------------------------------------------
 * Drives the class's own code, built out of arosx.class.c by clstest.whitebox,
 * and prints the pad's state as programs read it through arosx.library:
 *
 *   - XInput pads: each report goes to the report parser, Gamepad_ParseMsg();
 *   - GIP pads (Xbox One and Series): the class task's loop, nGipRun(), runs
 *     against a pad on the interrupt pipes, which sends the script's
 *     messages and takes what the class sends it.
 *
 * The controller is a heap block of exactly its size, and an XInput report a
 * block of exactly the octets the script gives, so AddressSanitizer stops a
 * read or write past either. The GIP pipes' buffers have the class's sizes.
 *
 * Script, one command a line, octets in hex:
 *   report <octets...>   an XInput report, to the parser
 *   gip                  as the first line: run nGipRun(), with the lines
 *                        below as what the pad does, one each time the
 *                        class task waits; Ctrl-C when they are over
 *   in <octets...>       the pad sends a message on the IN pipe
 *   stall                the IN transfer ends in a stall
 * Lines: "changed <0|1>" for what the parser returned; "pad <buttons> <left
 * trigger> <right trigger> <LX> <LY> <RX> <RY> <signal lost>", after each
 * report and each time the class task waits in a GIP run; "out <octets>"
 * for each OUT transfer; "event <mask>" for each event the class sends its
 * programs; the models' "delay" and "fault" lines; "end" when the script is
 * over.
 */

#include "whitebox_folds.h"

/* arosx.class.h makes the class's libname, a STRPTR, of CLASS_NAME: the build gives it as a plain string */
#undef CLASS_NAME
#define CLASS_NAME ((STRPTR) "arosx.usbclass")
#include "arosx.class.h"

#include <stdio.h>
#include <string.h>

#define LINE_SIZE 512
/* the most octets a script line gives, and the most lines a script has */
#define MAX_OCTETS 64
#define MAX_LINES  256
/* the class's buffers for the interrupt pipes (nAllocHid()), and the GIP pad's packet size */
#define CLASS_BUFFER 100
#define GIP_MAXPKT   64

static struct AROSXClassBase classBase;
static struct AROSXClassController *pad;
static ULONG clockTicks;
static char *script[MAX_LINES];
static ULONG scriptLines;
static ULONG nextLine;
static BOOL breakSent;
static struct WbEndpoint inEndpoint = { .we_IsIn = TRUE, .we_Type = USEAF_INTERRUPT, .we_Number = 2,
                                        .we_MaxPkt = GIP_MAXPKT };
static struct WbEndpoint outEndpoint = { .we_IsIn = FALSE, .we_Type = USEAF_INTERRUPT, .we_Number = 2,
                                         .we_MaxPkt = GIP_MAXPKT };

/**
 * GetSysTime() - timer.device's clock: a millisecond more at every call.
 * @dest: gets the time
 */
void GetSysTime(struct TimeVal *dest)
{
    clockTicks++;
    dest->tv_secs = clockTicks / 1000;
    dest->tv_micro = (clockTicks % 1000) * 1000;
}

/**
 * AROSXClass_SendEvent() - The class tells its programs about a controller: print the event.
 * @arosxb: the class base
 * @ehmt:   the event: the controller's bit at 28 and up, the kind below
 * @param1: unused here
 * @param2: unused here
 *
 * Return: TRUE, as when a program took it
 */
BOOL AROSXClass_SendEvent(struct AROSXClassBase *arosxb, ULONG ehmt, APTR param1, APTR param2)
{
    (void) arosxb;
    (void) param1;
    (void) param2;
    wbOut("event %08x", ehmt);
    return TRUE;
}

/**
 * printPad() - Print the pad's state, as arosx.library hands it to programs.
 */
static void printPad(void)
{
    const struct AROSX_GAMEPAD *state = &pad->arosx_gamepad;

    wbOut("pad %04x %u %u %d %d %d %d %d", state->Buttons, state->LeftTrigger, state->RightTrigger,
          state->ThumbLX, state->ThumbLY, state->ThumbRX, state->ThumbRY, pad->status.signallost ? 1 : 0);
}

/**
 * parseOctets() - Read the octets of a script line.
 * @text:   what follows the command
 * @octets: gets them
 *
 * Return: how many, or -1 for a line with more than MAX_OCTETS or a word that is not hex
 */
static LONG parseOctets(const char *text, UBYTE *octets)
{
    LONG count = 0;
    char *end;

    for(;;)
    {
        ULONG value = strtoul(text, &end, 16);

        if(end == text)
        {
            return *text == '\0' ? count : -1;
        }
        if(count == MAX_OCTETS || value > 0xff)
        {
            return -1;
        }
        octets[count++] = value;
        text = end + strspn(end, " ");
    }
}

/**
 * octetsOf() - Read the octets after a command word.
 * @line:    the script line
 * @command: the word, with the space after it
 * @octets:  gets them
 *
 * Return: how many, or -1 if the line is not that command or its octets do not read
 */
static LONG octetsOf(const char *line, const char *command, UBYTE *octets)
{
    size_t length = strlen(command);

    return strncmp(line, command, length) ? -1 : parseOctets(line + length, octets);
}

/**
 * report() - Carry out "report": hand one report to the parser and print what it made of it.
 * @line: the script line
 *
 * Return: FALSE for a line that is no report
 */
static BOOL report(const char *line)
{
    UBYTE octets[MAX_OCTETS];
    LONG count = octetsOf(line, "report ", octets);
    UBYTE *buffer;

    if(count < 0)
    {
        return FALSE;
    }
    buffer = malloc(count);
    memcpy(buffer, octets, count);
    wbOut("changed %d", Gamepad_ParseMsg(pad, buffer, count) ? 1 : 0);
    free(buffer);
    printPad();
    return TRUE;
}

/**
 * padSends() - Carry out "in": the pad sends a message into the IN transfer the class armed.
 * @octets: the message
 * @count:  its octets
 */
static void padSends(const UBYTE *octets, LONG count)
{
    struct WbPipe *in = (struct WbPipe *) pad->EPInPipe;

    if(!in->wp_InFlight)
    {
        wbFault("the pad sends with no IN transfer armed");
        return;
    }
    if(!wbPipeDeliver(in, octets, count))
    {
        wbPipeComplete(in, 0);      /* a zero-length packet */
    }
}

/**
 * gipStep() - The class task waits: print the pad's state, then play the script's next line.
 *
 * Return: FALSE once Ctrl-C has gone and the task still waits
 */
static BOOL gipStep(void)
{
    UBYTE octets[MAX_OCTETS];
    const char *line;
    LONG count;

    printPad();
    if(nextLine == scriptLines)
    {
        if(breakSent)
        {
            return FALSE;
        }
        breakSent = TRUE;
        Signal(wbTask(), SIGBREAKF_CTRL_C);
        return TRUE;
    }
    line = script[nextLine++];
    if(!strcmp(line, "stall"))
    {
        wbPipeComplete((struct WbPipe *) pad->EPInPipe, UHIOERR_STALL);
    }
    else if((count = octetsOf(line, "in ", octets)) >= 0)
    {
        padSends(octets, count);
    }
    else
    {
        wbFault("bad line \"%s\"", line);
    }
    return TRUE;
}

/**
 * onSent() - The class sent a pipe: the pad takes an OUT transfer at once and prints it.
 * @pipe: the pipe
 */
static void onSent(struct PsdPipe *pipe)
{
    struct WbPipe *out = (struct WbPipe *) pipe;
    char text[3 * CLASS_BUFFER + 1] = "";

    if(pipe != pad->EPOutPipe)
    {
        return;     /* the IN transfer waits for the script */
    }
    for(ULONG i = 0; i < out->wp_Length && i < CLASS_BUFFER; i++)
    {
        sprintf(text + strlen(text), i ? " %02x" : "%02x", out->wp_Data[i]);
    }
    wbOut("out %s", text);
    out->wp_Actual = out->wp_Length;
    wbPipeComplete(out, 0);
}

/**
 * runGip() - Carry out a "gip" script: the class task's GIP loop, with what nAllocHid() gives it.
 */
static void runGip(void)
{
    static const struct WbHooks hooks = { .wh_Step = gipStep, .wh_Sent = onSent };
    struct MsgPort *port = CreateMsgPort();

    wbSetHooks(&hooks);
    pad->status.signallost = TRUE;      /* as nHidTask() leaves it before the loop */
    pad->TaskMsgPort = port;
    pad->EPInPipe = psdAllocPipe(NULL, port, &inEndpoint);
    pad->EPOutPipe = psdAllocPipe(NULL, port, &outEndpoint);
    pad->EPInBuf = calloc(1, CLASS_BUFFER);
    pad->EPOutBuf = calloc(1, CLASS_BUFFER);
    nGipRun(pad, (1UL << port->mp_SigBit) | SIGBREAKF_CTRL_C);
    psdAbortPipe(pad->EPInPipe);
    psdWaitPipe(pad->EPInPipe);
    psdFreePipe(pad->EPInPipe);
    psdFreePipe(pad->EPOutPipe);
    free(pad->EPInBuf);
    free(pad->EPOutBuf);
    DeleteMsgPort(port);
    wbCheckReleased();
}

/**
 * readScript() - Read the script on stdin into script[], empty lines left out.
 *
 * Return: FALSE for a script of more than MAX_LINES lines
 */
static BOOL readScript(void)
{
    char line[LINE_SIZE];

    while(fgets(line, sizeof(line), stdin))
    {
        line[strcspn(line, "\n")] = '\0';
        if(!line[0])
        {
            continue;
        }
        if(scriptLines == MAX_LINES)
        {
            return FALSE;
        }
        script[scriptLines++] = strdup(line);
    }
    return TRUE;
}

/**
 * runReports() - Carry out a script of XInput reports.
 *
 * Return: FALSE at a line that is no report
 */
static BOOL runReports(void)
{
    for(ULONG i = 0; i < scriptLines; i++)
    {
        if(!report(script[i]))
        {
            fprintf(stderr, "runner: bad line \"%s\"\n", script[i]);
            return FALSE;
        }
    }
    return TRUE;
}

/**
 * main() - Make the controller as a binding leaves it, then play the script on stdin.
 *
 * Return: 0, or 1 for a script the runner cannot read
 */
int main(void)
{
    BOOL ok = readScript();

    (void) libname;     /* the header's, for the class's log lines; the runner logs nothing */
    pad = calloc(1, sizeof(*pad));
    pad->arosxb = &classBase;
    if(ok && scriptLines && !strcmp(script[0], "gip"))
    {
        pad->protocol = AROSX_PROTOCOL_GIP;
        nextLine = 1;
        runGip();
    }
    else if(ok)
    {
        ok = runReports();
    }
    for(ULONG i = 0; i < scriptLines; i++)
    {
        free(script[i]);
    }
    free(pad);
    if(!ok)
    {
        return 1;
    }
    wbOut("end");
    return 0;
}
