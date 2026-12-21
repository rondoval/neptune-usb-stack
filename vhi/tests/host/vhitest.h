#ifndef VHI_TESTS_VHITEST_H
#define VHI_TESTS_VHITEST_H
/*
 *----------------------------------------------------------------------------
 *              neptune.vhi suite: the driver's world
 *----------------------------------------------------------------------------
 * The runner opens the driver through its one entry, vhi_api(), built out of
 * neptune.vhi.c by clstest.whitebox, and asks it for pictures.  video.c plays
 * the two devices the driver uses: usbvideo.device with one camera behind
 * it, and timer.device.  The camera's picture sizes, which of them the bus
 * has no room for, and whether a read waits for a frame are the script's.
 */

#include "wbl_folds.h"
#include "whitebox.h"
#include <devices/timer.h>
#include <devices/usbvideodevice.h>
#include <dos/dos.h>
#include <vhi/vhi.h>

#include <stdio.h>
#include <string.h>

#define VT_MAX_MODES 16

/**
 * struct VtMode - A picture size of the camera, as NSCMD_UV_GETMODES lists it.
 * @vm_FourCC:  its format, UVFCC_
 * @vm_Width:   its width
 * @vm_Height:  its height
 * @vm_Default: TRUE for the camera's default mode
 */
struct VtMode
{
    ULONG vm_FourCC;
    UWORD vm_Width;
    UWORD vm_Height;
    BOOL  vm_Default;
};

/**
 * struct VtWorld - The camera and the timer, as the script set them up.
 * @vw_Modes:        the camera's modes, in the order it lists them
 * @vw_NumModes:     how many
 * @vw_SetModeLimit: NSCMD_UV_SETMODE of a mode of more pixels than this
 *                   finds no bandwidth; 0 for no limit
 * @vw_StartLimit:   CMD_START of such a mode finds none; 0 for no limit
 * @vw_HoldReads:    TRUE: a read waits for the script's "frame"; else a frame
 *                   is there at once
 * @vw_Mode:         the mode in force: the last NSCMD_UV_SETMODE that worked,
 *                   NULL until one did
 * @vw_Streaming:    between CMD_START and CMD_STOP
 * @vw_Read:         the read that waits for a frame, NULL for none
 * @vw_Timer:        the timer request that runs, NULL for none
 */
struct VtWorld
{
    struct VtMode            vw_Modes[VT_MAX_MODES];
    ULONG                    vw_NumModes;
    ULONG                    vw_SetModeLimit;
    ULONG                    vw_StartLimit;
    BOOL                     vw_HoldReads;
    const struct VtMode     *vw_Mode;
    BOOL                     vw_Streaming;
    struct IOStdReq         *vw_Read;
    struct timerequest      *vw_Timer;
};

extern struct VtWorld world;

struct VhiBase;

/* the driver's entry, a fold of neptune.vhi.c */
ULONG vhi_api(ULONG method, ULONG submethod, APTR attr, ULONG *errcode, APTR handle, struct VhiBase *base);

void vtAddDevices(void);
BOOL vtFrame(void);
BOOL vtTimeout(void);

#endif /* VHI_TESTS_VHITEST_H */
