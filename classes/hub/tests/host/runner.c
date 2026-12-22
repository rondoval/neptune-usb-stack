/*
 *----------------------------------------------------------------------------
 *              hub suite: the over-current policy's runner
 *----------------------------------------------------------------------------
 * Pure. Plays a script through the policy of classes/hub_overcurrent.h, the
 * part hub.usbclass and hubss.usbclass share that decides when a port gets
 * power back after an over-current and which trips are logged, and prints
 * what each call answers. The timer part of the header calls exec and
 * timer.device and is left out (NHOC_POLICY_ONLY).
 *
 * Eight states, as a hub with seven ports has them: 0 the hub's, n port n's.
 * Times are milliseconds since the start; the runner turns them into E-clock
 * ticks at the script's rate and back, rounded to the nearest millisecond.
 *
 * Script, one command a line (stdin):
 *   rate <ticks per second>   the E-clock's rate, before any other command
 *                             (709379 without it, a PAL Amiga's)
 *   trip <state> <ms>         nHocTrip():    "trip <state> quiet|first|repeats wait <s>"
 *   ended <state> <ms>        nHocEnded():   "ended <state> now" or "ended <state> due <ms>"
 *   held <state>              nHocHeld():    "held <state>"
 *   powered <state> <ms>      nHocPowered(): "powered <state>"
 *   due <state> <ms>          nHocIsDue():   "due <state> yes|no"
 *   next                      nHocNextDue(): "next <ms>" or "next none"
 * A line it cannot read gets "fault <line>"; "end" when the script is over.
 */

#include <exec/types.h>

#define NHOC_POLICY_ONLY
#include "hub_overcurrent.h"

#include <stdio.h>
#include <string.h>

#define LINE_SIZE  128
#define NUM_STATES 8

static struct NepHubOc states[NUM_STATES];
static ULONG rate = 709379;

/**
 * ticks() - A time of the script as E-clock ticks.
 * @ms: milliseconds since the start
 *
 * Return: the ticks.
 */
static unsigned long long ticks(unsigned long ms)
{
    return (unsigned long long) ms * rate / 1000;
}

/**
 * millis() - E-clock ticks as the script's time.
 * @when: the ticks
 *
 * Return: milliseconds since the start, rounded to the nearest.
 */
static unsigned long millis(unsigned long long when)
{
    return (unsigned long) ((when * 1000 + rate / 2) / rate);
}

/**
 * doTrip() - Run nHocTrip() and print what it asks to log and the run's wait.
 * @oc: the state
 * @num: its number
 * @ms: the time
 */
static void doTrip(struct NepHubOc *oc, unsigned num, unsigned long ms)
{
    static const char *const what[] = { "quiet", "first", "repeats" };
    UBYTE log = nHocTrip(oc, ticks(ms), rate);

    printf("trip %u %s wait %u\n", num, log <= NHOC_LOG_REPEATS ? what[log] : "?", oc->nho_WaitS);
}

/**
 * doEnded() - Run nHocEnded() and print when the power comes back.
 * @oc: the state
 * @num: its number
 * @ms: the time
 */
static void doEnded(struct NepHubOc *oc, unsigned num, unsigned long ms)
{
    if(nHocEnded(oc, ticks(ms), rate))
    {
        printf("ended %u now\n", num);
    }
    else
    {
        printf("ended %u due %lu\n", num, millis(oc->nho_DueAt));
    }
}

/**
 * doNext() - Run nHocNextDue() over every state and print its answer.
 */
static void doNext(void)
{
    unsigned long long when = 0;

    if(nHocNextDue(states, NUM_STATES, &when))
    {
        printf("next %lu\n", millis(when));
    }
    else
    {
        printf("next none\n");
    }
}

/**
 * doStateCommand() - Run a command that names a state, and a time where it takes one.
 * @cmd: the command's word
 * @num: the state's number, checked
 * @ms: the time, 0 for a command without one
 *
 * Return: TRUE when the word was one of them.
 */
static BOOL doStateCommand(const char *cmd, unsigned num, unsigned long ms)
{
    struct NepHubOc *oc = &states[num];

    if(!strcmp(cmd, "trip"))
    {
        doTrip(oc, num, ms);
    }
    else if(!strcmp(cmd, "ended"))
    {
        doEnded(oc, num, ms);
    }
    else if(!strcmp(cmd, "held"))
    {
        nHocHeld(oc);
        printf("held %u\n", num);
    }
    else if(!strcmp(cmd, "powered"))
    {
        nHocPowered(oc, ticks(ms));
        printf("powered %u\n", num);
    }
    else if(!strcmp(cmd, "due"))
    {
        printf("due %u %s\n", num, nHocIsDue(oc, ticks(ms)) ? "yes" : "no");
    }
    else
    {
        return FALSE;
    }
    return TRUE;
}

/**
 * doLine() - Run one line of the script.
 * @line: the line, its newline taken off
 *
 * Return: TRUE when it was read.
 */
static BOOL doLine(const char *line)
{
    char cmd[16];
    unsigned num = 0;
    unsigned long ms = 0;
    unsigned long newrate;
    int fields = sscanf(line, "%15s %u %lu", cmd, &num, &ms);

    if(fields < 1)
    {
        return TRUE;
    }
    if(!strcmp(cmd, "next"))
    {
        doNext();
        return TRUE;
    }
    if(!strcmp(cmd, "rate"))
    {
        if(sscanf(line, "%*s %lu", &newrate) != 1 || newrate < 1000)
        {
            return FALSE;
        }
        rate = newrate;
        return TRUE;
    }
    return fields >= 2 && num < NUM_STATES && doStateCommand(cmd, num, ms);
}

/**
 * main() - Play the script on stdin.
 *
 * Return: 0, or 1 when a line could not be read.
 */
int main(void)
{
    char line[LINE_SIZE];
    int failed = 0;

    while(fgets(line, sizeof(line), stdin))
    {
        line[strcspn(line, "\r\n")] = 0;
        if(!doLine(line))
        {
            printf("fault %s\n", line);
            failed = 1;
        }
    }
    printf("end\n");
    return failed;
}
