/*
 *----------------------------------------------------------------------------
 *              class suites: the whitebox world's output and hooks
 *----------------------------------------------------------------------------
 * The lines a run prints, the runner's hooks the models call, and the count
 * of what the folds hold. A line goes out at once, so a run that ends
 * abnormally still shows how far it got. A run that prints without end, a
 * fold looping without waiting, is ended after WB_MAX_LINES lines or
 * WB_MAX_FAULTS faults.
 */

#include "whitebox.h"

#include <stdio.h>
#include <stdarg.h>

static struct WbHooks worldHooks;
static ULONG lines;
static ULONG faults;
static LONG held[WB_RESOURCES];
static const char *const heldNames[WB_RESOURCES] = { "pipes", "AllocVec blocks", "signals", "ports", "library opens" };

/**
 * countLine() - Count a line of output, and end a run that prints without end.
 * @fault: TRUE for a fault line
 */
static void countLine(BOOL fault)
{
    if(++lines > WB_MAX_LINES || (fault && ++faults > WB_MAX_FAULTS))
    {
        printf("fault the run prints without end: %u lines, %u faults\n", lines, faults);
        fflush(stdout);
        exit(WB_EXIT_STUCK);
    }
}

/**
 * wbOut() - Print one line of the run's output.
 * @format: printf's format, without the newline; the arguments follow
 */
void wbOut(const char *format, ...)
{
    va_list args;

    countLine(FALSE);
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    putchar('\n');
    fflush(stdout);
}

/**
 * wbFault() - Print a "fault" line: a rule of Exec or neptune.library was broken.
 * @format: printf's format for what was broken; the arguments follow
 */
void wbFault(const char *format, ...)
{
    va_list args;

    countLine(TRUE);
    fputs("fault ", stdout);
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    putchar('\n');
    fflush(stdout);
}

/**
 * wbSetHooks() - Give the models the runner's hooks.
 * @hooks: copied; a NULL member means nothing to do there
 */
void wbSetHooks(const struct WbHooks *hooks)
{
    worldHooks = *hooks;
}

/**
 * wbHooks() - Give the runner's hooks to a model.
 *
 * Return: the hooks wbSetHooks() gave, all NULL before it
 */
const struct WbHooks *wbHooks(void)
{
    return &worldHooks;
}

/**
 * wbHold() - Count what a fold allocates or gives back.
 * @kind:  what it is
 * @delta: +1 for one allocated, -1 for one given back
 */
void wbHold(enum WbResource kind, LONG delta)
{
    held[kind] += delta;
}

/**
 * wbCheckReleased() - Print a fault for each kind of thing the folds still hold.
 *
 * For the end of a class's task, when it must have given back all it took.
 */
void wbCheckReleased(void)
{
    for(int kind = 0; kind < WB_RESOURCES; kind++)
    {
        if(held[kind])
        {
            wbFault("%d %s still held", (int) held[kind], heldNames[kind]);
        }
    }
}
