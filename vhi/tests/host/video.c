/*
 *----------------------------------------------------------------------------
 *              neptune.vhi suite: the camera and the timer
 *----------------------------------------------------------------------------
 * usbvideo.device with one camera, as far as neptune.vhi asks it: what the
 * unit is doing, the mode table, a mode set, the stream started and
 * stopped, frames read.  A JPEG frame is the smallest file the driver takes
 * for a picture (SOI, a frame header, a scan, EOI); a YUY2 one is as long as
 * its picture, as the class delivers an uncompressed frame.  timer.device
 * holds one request until the script times it out or the driver aborts it.
 *
 * Lines: "setmode <format> <w>x<h> ok|nobandwidth|busy", "start
 * ok|nobandwidth|busy", "stop", "read waits", "read aborted", "timeout".
 */

#include "vhitest.h"

/* the length of a FourCC as text, with its NUL */
#define VT_FOURCC_TEXT 5
/* the frame interval every mode has: 30 frames a second, in 100 ns units */
#define VT_INTERVAL    333333
/* bytes of a YUY2 picture per pixel; a JPEG frame's buffer is given as many */
#define VT_FRAME_BYTES 2
/* what a YUY2 frame holds: mid grey */
#define VT_GREY        0x80

/* the smallest JPEG picture: SOI; SOF0, 17 bytes, 16 x 16, three components;
   SOS, 12 bytes; one byte of scan; EOI */
static const UBYTE JpegFrame[] =
{
    0xff, 0xd8,
    0xff, 0xc0, 0x00, 0x11, 0x08, 0x00, 0x10, 0x00, 0x10, 0x03,
    0x01, 0x21, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x01,
    0xff, 0xda, 0x00, 0x0c, 0x03, 0x01, 0x00, 0x02, 0x11, 0x03, 0x11, 0x00, 0x3f, 0x00,
    0x00,
    0xff, 0xd9
};

struct VtWorld world;

static struct WbDevice videoDevice;
static struct WbDevice timerDevice;

/**
 * vtPixels() - The pixels of a mode.
 * @mode: the mode
 *
 * Return: its width times its height
 */
static ULONG vtPixels(const struct VtMode *mode)
{
    return (ULONG) mode->vm_Width * mode->vm_Height;
}

/**
 * vtFrameSize() - The length of the longest frame of a mode.
 * @mode: the mode
 *
 * Return: the bytes of its picture as YUY2, which a JPEG frame never exceeds
 */
static ULONG vtFrameSize(const struct VtMode *mode)
{
    return vtPixels(mode) * VT_FRAME_BYTES;
}

/**
 * vtFourCCText() - A FourCC as its four letters.
 * @fourcc: the FourCC
 * @text:   VT_FOURCC_TEXT bytes for the letters and a NUL
 *
 * Return: @text
 */
static const char *vtFourCCText(ULONG fourcc, char *text)
{
    for(int cnt = 0; cnt < VT_FOURCC_TEXT - 1; cnt++)
    {
        text[cnt] = (char) (fourcc >> (8 * (VT_FOURCC_TEXT - 2 - cnt)));
    }
    text[VT_FOURCC_TEXT - 1] = '\0';
    return text;
}

/**
 * vtReply() - Send a request back that the device has finished.
 * @request: the request; one done at once (IOF_QUICK, DoIO()) is not replied
 */
static void vtReply(struct IORequest *request)
{
    if(!(request->io_Flags & IOF_QUICK))
    {
        ReplyMsg(&request->io_Message);
    }
}

/**
 * videoInfo() - NSCMD_UV_GETINFO: what the unit is doing.
 * @io: the request; io_Data is the caller's struct UsbVideoInfo
 */
static void videoInfo(struct IOStdReq *io)
{
    struct UsbVideoInfo uvi;
    const struct VtMode *mode = world.vw_Mode;

    memset(&uvi, 0, sizeof(uvi));
    uvi.uvi_Version = 0x0110;
    uvi.uvi_Flags = world.vw_Streaming ? UVIF_STREAMING : 0;
    uvi.uvi_NumModes = world.vw_NumModes;
    uvi.uvi_ModeTableSize = world.vw_NumModes * sizeof(struct UsbVideoMode);
    if(mode)
    {
        uvi.uvi_FourCC = mode->vm_FourCC;
        uvi.uvi_Width = mode->vm_Width;
        uvi.uvi_Height = mode->vm_Height;
        uvi.uvi_Interval = VT_INTERVAL;
        uvi.uvi_MaxFrameSize = vtFrameSize(mode);
    }
    strcpy((char *) uvi.uvi_ProductName, "Test camera");
    io->io_Actual = (io->io_Length < sizeof(uvi)) ? io->io_Length : sizeof(uvi);
    memcpy(io->io_Data, &uvi, io->io_Actual);
}

/**
 * videoModes() - NSCMD_UV_GETMODES: the mode table, the records that fit.
 * @io: the request; io_Data / io_Length is the caller's buffer
 */
static void videoModes(struct IOStdReq *io)
{
    UBYTE *table = io->io_Data;
    ULONG count = io->io_Length / sizeof(struct UsbVideoMode);

    if(count > world.vw_NumModes)
    {
        count = world.vw_NumModes;
    }
    for(ULONG cnt = 0; cnt < count; cnt++)
    {
        struct UsbVideoMode uvm;
        const struct VtMode *mode = &world.vw_Modes[cnt];

        memset(&uvm, 0, sizeof(uvm));
        uvm.uvm_Size = sizeof(uvm);
        uvm.uvm_Flags = mode->vm_Default ? UVMF_DEFAULT : 0;
        uvm.uvm_FourCC = mode->vm_FourCC;
        uvm.uvm_Width = mode->vm_Width;
        uvm.uvm_Height = mode->vm_Height;
        uvm.uvm_DefInterval = VT_INTERVAL;
        uvm.uvm_NumIntervals = 1;
        uvm.uvm_Intervals[0] = VT_INTERVAL;
        memcpy(table + cnt * sizeof(uvm), &uvm, sizeof(uvm));
    }
    io->io_Actual = count * sizeof(struct UsbVideoMode);
}

/**
 * vtFindMode() - The camera's mode of a format and size.
 * @fourcc: the format
 * @width:  the width
 * @height: the height
 *
 * Return: the mode, or NULL if the camera has none such
 */
static const struct VtMode *vtFindMode(ULONG fourcc, ULONG width, ULONG height)
{
    for(ULONG cnt = 0; cnt < world.vw_NumModes; cnt++)
    {
        const struct VtMode *mode = &world.vw_Modes[cnt];

        if((mode->vm_FourCC == fourcc) && (mode->vm_Width == width) && (mode->vm_Height == height))
        {
            return mode;
        }
    }
    return NULL;
}

/**
 * vtResult() - Print how a command ended, and give its error back.
 * @what:  the command's line, up to its result
 * @error: 0, UVERR_NOBANDWIDTH or UVERR_BUSY
 *
 * Return: @error
 */
static LONG vtResult(const char *what, LONG error)
{
    wbOut("%s %s", what, !error ? "ok" : (error == UVERR_NOBANDWIDTH) ? "nobandwidth" : "busy");
    return error;
}

/**
 * videoSetMode() - NSCMD_UV_SETMODE: put a mode in force, if the bus has room for it.
 * @uvq: the caller's request; gets the size for read buffers
 *
 * Return: 0, UVERR_BUSY while streaming, UVERR_NOBANDWIDTH above the script's limit
 */
static LONG videoSetMode(struct UsbVideoModeReq *uvq)
{
    char fourcc[VT_FOURCC_TEXT];
    char what[64];
    const struct VtMode *mode = vtFindMode(uvq->uvq_FourCC, uvq->uvq_Width, uvq->uvq_Height);

    snprintf(what, sizeof(what), "setmode %s %ux%u", vtFourCCText(uvq->uvq_FourCC, fourcc),
             (unsigned) uvq->uvq_Width, (unsigned) uvq->uvq_Height);
    if(!mode)
    {
        wbFault("%s: the camera has no such mode", what);
        return UVERR_NOMODE;
    }
    if(world.vw_Streaming)
    {
        return vtResult(what, UVERR_BUSY);
    }
    if(world.vw_SetModeLimit && (vtPixels(mode) > world.vw_SetModeLimit))
    {
        return vtResult(what, UVERR_NOBANDWIDTH);
    }
    world.vw_Mode = mode;
    uvq->uvq_Interval = VT_INTERVAL;
    uvq->uvq_MaxFrameSize = vtFrameSize(mode);
    return vtResult(what, 0);
}

/**
 * videoStart() - CMD_START: start the stream of the mode in force, if the bus has room for it.
 *
 * Return: 0, UVERR_NOMODE before a mode, UVERR_BUSY while streaming, UVERR_NOBANDWIDTH above the
 * script's limit
 */
static LONG videoStart(void)
{
    if(!world.vw_Mode)
    {
        wbFault("CMD_START before a mode was set");
        return UVERR_NOMODE;
    }
    if(world.vw_Streaming)
    {
        return vtResult("start", UVERR_BUSY);
    }
    if(world.vw_StartLimit && (vtPixels(world.vw_Mode) > world.vw_StartLimit))
    {
        return vtResult("start", UVERR_NOBANDWIDTH);
    }
    world.vw_Streaming = TRUE;
    return vtResult("start", 0);
}

/**
 * vtFill() - Put a frame of the mode in force into a read, and send it back.
 * @io: the read
 */
static void vtFill(struct IOStdReq *io)
{
    const struct VtMode *mode = world.vw_Mode;
    ULONG size = (mode->vm_FourCC == UVFCC_MJPG) ? sizeof(JpegFrame) : vtFrameSize(mode);

    io->io_Error = 0;
    if(size > io->io_Length)
    {
        size = io->io_Length;
        io->io_Error = UVERR_OVERFLOW;
    }
    if(mode->vm_FourCC == UVFCC_MJPG)
    {
        memcpy(io->io_Data, JpegFrame, size);
    } else {
        memset(io->io_Data, VT_GREY, size);
    }
    io->io_Actual = size;
    vtReply((struct IORequest *) io);
}

/**
 * videoRead() - CMD_READ: a frame now, or the read waits for the script's.
 * @io: the read
 */
static void videoRead(struct IOStdReq *io)
{
    if(!world.vw_Mode)
    {
        wbFault("CMD_READ before a mode was set");
        io->io_Error = UVERR_NOMODE;
        vtReply((struct IORequest *) io);
        return;
    }
    if(world.vw_HoldReads || !world.vw_Streaming)
    {
        if(world.vw_Read)
        {
            wbFault("a second read while one waits");
        }
        io->io_Flags &= ~IOF_QUICK;
        world.vw_Read = io;
        wbOut("read waits");
        return;
    }
    vtFill(io);
}

/**
 * videoBeginIO() - usbvideo.device's commands, as far as neptune.vhi gives them.
 * @request: the request
 */
static void videoBeginIO(struct IORequest *request)
{
    struct IOStdReq *io = (struct IOStdReq *) request;

    switch(io->io_Command)
    {
        case NSCMD_UV_GETINFO:
            videoInfo(io);
            break;
        case NSCMD_UV_GETMODES:
            videoModes(io);
            break;
        case NSCMD_UV_SETMODE:
            io->io_Error = videoSetMode(io->io_Data);
            break;
        case CMD_START:
            io->io_Error = videoStart();
            break;
        case CMD_STOP:
            world.vw_Streaming = FALSE;
            wbOut("stop");
            break;
        case CMD_READ:
            videoRead(io);
            return;
        default:
            wbFault("usbvideo.device: command %u", (unsigned) io->io_Command);
            io->io_Error = IOERR_NOCMD;
            break;
    }
    vtReply(request);
}

/**
 * videoAbortIO() - AbortIO() of the read that waits: it comes back with IOERR_ABORTED.
 * @request: the request; one the device does not hold is left alone
 */
static void videoAbortIO(struct IORequest *request)
{
    if(request != (struct IORequest *) world.vw_Read)
    {
        return;
    }
    world.vw_Read = NULL;
    request->io_Error = IOERR_ABORTED;
    wbOut("read aborted");
    ReplyMsg(&request->io_Message);
}

/**
 * timerBeginIO() - TR_ADDREQUEST: held until the script times it out.
 * @request: the timer request
 */
static void timerBeginIO(struct IORequest *request)
{
    if(request->io_Command != TR_ADDREQUEST)
    {
        wbFault("timer.device: command %u", (unsigned) request->io_Command);
        request->io_Error = IOERR_NOCMD;
        vtReply(request);
        return;
    }
    if(world.vw_Timer)
    {
        wbFault("a second timer request while one runs");
    }
    request->io_Flags &= ~IOF_QUICK;
    world.vw_Timer = (struct timerequest *) request;
}

/**
 * timerAbortIO() - AbortIO() of the timer request that runs: it comes back with IOERR_ABORTED.
 * @request: the request; one the device does not hold is left alone
 */
static void timerAbortIO(struct IORequest *request)
{
    if(request != (struct IORequest *) world.vw_Timer)
    {
        return;
    }
    world.vw_Timer = NULL;
    request->io_Error = IOERR_ABORTED;
    ReplyMsg(&request->io_Message);
}

/**
 * vtAddDevices() - Add usbvideo.device and timer.device for OpenDevice() to find.
 */
void vtAddDevices(void)
{
    wbAddDevice(&videoDevice, USBVIDEO_NAME, videoBeginIO);
    videoDevice.wd_AbortIO = videoAbortIO;
    wbAddDevice(&timerDevice, TIMERNAME, timerBeginIO);
    timerDevice.wd_AbortIO = timerAbortIO;
}

/**
 * vtFrame() - The script's "frame": the camera sends a frame to the read that waits.
 *
 * Return: FALSE if no read waits for one
 */
BOOL vtFrame(void)
{
    struct IOStdReq *io = world.vw_Read;

    if(!io)
    {
        return FALSE;
    }
    world.vw_Read = NULL;
    vtFill(io);
    return TRUE;
}

/**
 * vtTimeout() - The script's "timeout": the timer request that runs comes back.
 *
 * Return: FALSE if none runs
 */
BOOL vtTimeout(void)
{
    struct IORequest *request = (struct IORequest *) world.vw_Timer;

    if(!request)
    {
        return FALSE;
    }
    world.vw_Timer = NULL;
    request->io_Error = 0;
    wbOut("timeout");
    ReplyMsg(&request->io_Message);
    return TRUE;
}
