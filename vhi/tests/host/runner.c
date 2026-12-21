/*
 *----------------------------------------------------------------------------
 *              neptune.vhi suite: the whitebox runner
 *----------------------------------------------------------------------------
 * Sets up the camera from a script, then drives neptune.vhi through its one
 * entry, vhi_api(), built out of neptune.vhi.c by clstest.whitebox, as a VHI
 * application does: open, pictures, close.  video.c plays usbvideo.device
 * and timer.device.
 *
 * Script, one command a line:
 *   mode MJPG|YUY2 <width> <height> [default]
 *                        a picture size of the camera, in the order it lists them
 *   nobandwidth setmode|start <pixels>
 *                        the bus has no room for a mode of more pixels than
 *                        that: NSCMD_UV_SETMODE, or CMD_START, says so
 *   reads hold           a read waits for the script's "frame"
 *   open                 VHI_METHOD_OPEN
 *   digitize <width> <height>
 *                        VHI_DIGITIZE_PICTURE of that size, 0 0 for none
 *   close                VHI_METHOD_CLOSE
 *   break                the task gets a break (Ctrl-C)
 * and, while the driver waits for a picture, the steps:
 *   frame                the camera sends a frame
 *   timeout              the driver's timer runs out
 *   break                as above
 *
 * Lines: what video.c prints; for each digitize "picture jpeg <bytes>",
 * "picture yuv <width>x<height>" or "picture none <VHI error>", then "break
 * set" if the task's break is set; the models' "fault" lines; and "end".
 */

#include "vhitest.h"

#include <stdint.h>
#include <stdlib.h>

#define LINE_SIZE 256
/* the driver's library base: a zeroed block, of which it reads only its ExecBase */
#define BASE_LONGS 64

/**
 * struct VtCommand - A script command.
 * @name: its first word
 * @run:  what it does with the rest of the line; FALSE if it cannot
 */
struct VtCommand
{
    const char *name;
    BOOL (*run)(const char *rest);
};

static ULONG driverBase[BASE_LONGS];
static APTR handle;

/**
 * vtCall() - Call the driver, as an application does.
 * @method:    VHI_METHOD_
 * @submethod: the method's submethod
 * @attr:      its argument
 * @errcode:   gets the VHI error
 *
 * Return: what the driver returns
 */
static ULONG vtCall(ULONG method, ULONG submethod, APTR attr, ULONG *errcode)
{
    return vhi_api(method, submethod, attr, errcode, handle, (struct VhiBase *) driverBase);
}

/**
 * cmdMode() - "mode MJPG|YUY2 <width> <height> [default]".
 * @rest: the line after the command
 *
 * Return: FALSE for a line it cannot read, or a mode too many
 */
static BOOL cmdMode(const char *rest)
{
    char format[8];
    char flag[16] = "";
    unsigned width;
    unsigned height;

    if((sscanf(rest, "%7s %u %u %15s", format, &width, &height, flag) < 3) ||
       (world.vw_NumModes >= VT_MAX_MODES))
    {
        return FALSE;
    }
    struct VtMode *mode = &world.vw_Modes[world.vw_NumModes++];

    mode->vm_FourCC = !strcmp(format, "MJPG") ? UVFCC_MJPG : UVFCC_YUY2;
    mode->vm_Width = (UWORD) width;
    mode->vm_Height = (UWORD) height;
    mode->vm_Default = !strcmp(flag, "default");
    return TRUE;
}

/**
 * cmdNoBandwidth() - "nobandwidth setmode|start <pixels>".
 * @rest: the line after the command
 *
 * Return: FALSE for a line it cannot read
 */
static BOOL cmdNoBandwidth(const char *rest)
{
    char where[16];
    unsigned long pixels;

    if(sscanf(rest, "%15s %lu", where, &pixels) != 2)
    {
        return FALSE;
    }
    if(!strcmp(where, "setmode"))
    {
        world.vw_SetModeLimit = pixels;
        return TRUE;
    }
    if(!strcmp(where, "start"))
    {
        world.vw_StartLimit = pixels;
        return TRUE;
    }
    return FALSE;
}

/**
 * cmdReads() - "reads hold".
 * @rest: the line after the command
 *
 * Return: FALSE for anything but "hold"
 */
static BOOL cmdReads(const char *rest)
{
    world.vw_HoldReads = !strcmp(rest, "hold");
    return world.vw_HoldReads;
}

/**
 * cmdOpen() - "open": VHI_METHOD_OPEN; a failure is a fault.
 * @rest: nothing
 *
 * Return: TRUE
 */
static BOOL cmdOpen(const char *rest)
{
    ULONG errcode = 0;

    (void) rest;
    handle = NULL;
    handle = (APTR) (uintptr_t) vtCall(VHI_METHOD_OPEN, 0, NULL, &errcode);
    if(!handle)
    {
        wbFault("VHI_METHOD_OPEN failed: %lu", (unsigned long) errcode);
    }
    return TRUE;
}

/**
 * vtGiveBack() - Free a picture the driver handed out, as the application does.
 * @img: the picture
 */
static void vtGiveBack(struct vhi_image *img)
{
    FreeVec(img->chunky);
    FreeVec(img->y);
    FreeVec(img->u);
    FreeVec(img->v);
    FreeVec(img);
}

/**
 * cmdDigitize() - "digitize <width> <height>": a picture of that size, printed and freed.
 * @rest: the line after the command
 *
 * Return: FALSE for a line it cannot read
 */
static BOOL cmdDigitize(const char *rest)
{
    struct vhi_digitize dig;
    unsigned width;
    unsigned height;
    ULONG errcode = 0;

    if(sscanf(rest, "%u %u", &width, &height) != 2)
    {
        return FALSE;
    }
    memset(&dig, 0, sizeof(dig));
    dig.dim.dst_width = width;
    dig.dim.dst_height = height;

    struct vhi_image *img = (struct vhi_image *) (uintptr_t) vtCall(VHI_METHOD_PERFORM, VHI_DIGITIZE_PICTURE,
                                                                    &dig, &errcode);

    if(!img)
    {
        wbOut("picture none %lu", (unsigned long) errcode);
    } else if(img->type == VHI_JPEG) {
        wbOut("picture jpeg %lu", (unsigned long) img->width);
    } else {
        wbOut("picture yuv %lux%lu", (unsigned long) img->width, (unsigned long) img->height);
    }
    if(img)
    {
        vtGiveBack(img);
    }
    if(SetSignal(0, 0) & SIGBREAKF_CTRL_C)
    {
        wbOut("break set");
    }
    return TRUE;
}

/**
 * vtClose() - VHI_METHOD_CLOSE of the open handle, if one is.
 */
static void vtClose(void)
{
    ULONG errcode = 0;

    if(handle)
    {
        vtCall(VHI_METHOD_CLOSE, 0, NULL, &errcode);
        handle = NULL;
    }
}

/**
 * cmdClose() - "close".
 * @rest: nothing
 *
 * Return: TRUE
 */
static BOOL cmdClose(const char *rest)
{
    (void) rest;
    vtClose();
    return TRUE;
}

/**
 * cmdBreak() - "break": the task gets a break, as Ctrl-C in its Shell gives it.
 * @rest: nothing
 *
 * Return: TRUE
 */
static BOOL cmdBreak(const char *rest)
{
    (void) rest;
    Signal(wbTask(), SIGBREAKF_CTRL_C);
    return TRUE;
}

static const struct VtCommand Commands[] =
{
    { "mode",        cmdMode },
    { "nobandwidth", cmdNoBandwidth },
    { "reads",       cmdReads },
    { "open",        cmdOpen },
    { "digitize",    cmdDigitize },
    { "close",       cmdClose },
    { "break",       cmdBreak },
};

/**
 * command() - Run one script line.
 * @line: the line; an empty one does nothing
 *
 * Return: FALSE for a command it does not know or cannot read
 */
static BOOL command(char *line)
{
    char *rest = line + strcspn(line, " ");

    if(!*line)
    {
        return TRUE;
    }
    if(*rest)
    {
        *rest++ = '\0';
    }
    for(ULONG cnt = 0; cnt < sizeof(Commands) / sizeof(Commands[0]); cnt++)
    {
        if(!strcmp(line, Commands[cnt].name))
        {
            return Commands[cnt].run(rest);
        }
    }
    return FALSE;
}

/**
 * step() - Wait() found no signal: play the next script line, which must be a step.
 *
 * Return: FALSE when the script is over, or its line is not a step that can be played now
 */
static BOOL step(void)
{
    char line[LINE_SIZE];

    if(!fgets(line, sizeof(line), stdin))
    {
        return FALSE;
    }
    line[strcspn(line, "\r\n")] = '\0';
    if(!strcmp(line, "frame"))
    {
        return vtFrame();
    }
    if(!strcmp(line, "timeout"))
    {
        return vtTimeout();
    }
    if(!strcmp(line, "break"))
    {
        return cmdBreak("");
    }
    wbFault("the driver waits for a picture; the script says \"%s\"", line);
    return FALSE;
}

/**
 * main() - Run the script on stdin.
 *
 * The driver hands its handle and pictures back as a ULONG: they come from
 * memory below 2 GB, where such a ULONG holds the whole pointer.
 *
 * Return: 0, or 2 for a line the runner cannot do
 */
int main(void)
{
    static const struct WbHooks hooks = { .wh_Step = step };
    char line[LINE_SIZE];

    wbLowMemory();
    wbSetHooks(&hooks);
    vtAddDevices();
    while(fgets(line, sizeof(line), stdin))
    {
        line[strcspn(line, "\r\n")] = '\0';
        if(!command(line))
        {
            fprintf(stderr, "runner: cannot do \"%s\"\n", line);
            return 2;
        }
    }
    vtClose();
    wbCheckReleased();
    wbOut("end");
    return 0;
}
