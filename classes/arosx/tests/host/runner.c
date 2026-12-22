/*
 *----------------------------------------------------------------------------
 *              arosx suite: the whitebox runner
 *----------------------------------------------------------------------------
 * Feeds input reports to the class's own report parser, Gamepad_ParseMsg(),
 * built out of arosx.class.c by clstest.whitebox, and prints the pad's state
 * as programs read it through arosx.library.
 *
 * The controller is a heap block of exactly its size, and a report a block
 * of exactly the octets the script gives, so AddressSanitizer stops a read or
 * write past either.
 *
 * Script, one command a line, octets in hex:
 *   report <octets...>   an XInput report from the interrupt IN endpoint
 * Lines: "changed <0|1>" for what the parser returned, then "pad <buttons>
 * <left trigger> <right trigger> <LX> <LY> <RX> <RY> <signal lost>", the
 * models' "fault" lines, and "end" when the script is over.
 */

#include "whitebox_folds.h"

/* arosx.class.h makes the class's libname, a STRPTR, of CLASS_NAME: the build gives it as a plain string */
#undef CLASS_NAME
#define CLASS_NAME ((STRPTR) "arosx.usbclass")
#include "arosx.class.h"

#include <stdio.h>
#include <string.h>

#define LINE_SIZE 512
/* the most octets a script line gives */
#define MAX_OCTETS 64

static struct AROSXClassBase classBase;
static struct AROSXClassController *pad;
static ULONG clockTicks;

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
 * report() - Carry out "report": hand one report to the parser and print what it made of it.
 * @octets: the report
 * @count:  its octets
 */
static void report(const UBYTE *octets, LONG count)
{
    UBYTE *buffer = malloc(count);

    memcpy(buffer, octets, count);
    wbOut("changed %d", Gamepad_ParseMsg(pad, buffer, count) ? 1 : 0);
    free(buffer);
    printPad();
}

/**
 * runLine() - Carry out one script line.
 * @line: the line, without its newline
 *
 * Return: FALSE for a line the runner does not know
 */
static BOOL runLine(const char *line)
{
    UBYTE octets[MAX_OCTETS];
    LONG count;

    if(strncmp(line, "report ", 7))
    {
        return FALSE;
    }
    count = parseOctets(line + 7, octets);
    if(count < 0)
    {
        return FALSE;
    }
    report(octets, count);
    return TRUE;
}

/**
 * main() - Make the controller as a binding leaves it, then play the script on stdin.
 *
 * Return: 0, or 1 for a script line the runner does not know
 */
int main(void)
{
    char line[LINE_SIZE];

    (void) libname;     /* the header's, for the class's log lines; the runner logs nothing */
    pad = calloc(1, sizeof(*pad));
    pad->arosxb = &classBase;
    while(fgets(line, sizeof(line), stdin))
    {
        line[strcspn(line, "\n")] = '\0';
        if(line[0] && !runLine(line))
        {
            fprintf(stderr, "runner: bad line \"%s\"\n", line);
            return 1;
        }
    }
    free(pad);
    wbOut("end");
    return 0;
}
