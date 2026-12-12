#ifndef UAC_CAPTURE_H
#define UAC_CAPTURE_H
/*
 *----------------------------------------------------------------------------
 *              usbaudio2 class: the capture ring
 *----------------------------------------------------------------------------
 * Pure (design §9.6, §9.7): the ring the device's capture packets wait in,
 * in the device's format, until the mix context hands them to AHI. The terms
 * are uac_pacer.h's and uac_convert.h's.
 *
 * The HCD receives each IN packet into a buffer of its own and asks the IN
 * request hook where to copy it: uacCaptureRoom() gives the write offset. It
 * copies the packet there, in one piece, and calls the IN done hook:
 * uacCaptureStored(). The HCD can't split a packet across the ring's end,
 * so the ring has a mirror tail after its end, as long as the largest
 * packet (and at least a frame), that repeats the ring's first bytes: a packet that crosses the end
 * runs on into the tail, and the done hook copies what landed there to the
 * ring's start; one stored near the start is copied into the tail. The
 * ring's bytes are then one stream, modulo its capacity, and a frame that
 * straddles the end is whole in memory, its later bytes in the tail.
 * The mix context takes whole frames, converted into AHI's 16-bit stereo, a
 * record block (the buffer AHI's sampler hook gets) at a time:
 * uacCaptureTake(). Some devices end a packet mid-frame (behaviour §9): the
 * stream of bytes simply goes on, and the frame is whole once its last
 * bytes came.
 * One writer per field: the IN hooks write the write offset, the mix context
 * the read offset.
 */

#include "engine/uac_convert.h"

#define UAC_RECORD_BLOCK    1024    /* frames per record block (design §9.7) */
#define UAC_RECORD_SLOTS    UAC_STEREO_SLOTS    /* AHI records 16-bit stereo */
#define UAC_RECORD_BUFFERS  2       /* AHI reads one while the next fills */
#define UAC_CAPTURE_ROOM    2       /* the ring holds twice a pass, a record block and a packet (design §9.6) */
#define UAC_CHANNEL_SHIFT   16      /* UAC_CHANNELS(): the left channel's offset starts at this bit */
#define UAC_CHANNEL_MASK    0xffff  /* UAC_CHANNELS(): the right channel's offset */

/* The channels a recording takes: byte offsets in a frame, left and right in one word */
#define UAC_CHANNELS(left, right)  (((ULONG) (left) << UAC_CHANNEL_SHIFT) | (ULONG) (right))

/* What a capture counts, each by the context that writes it */
struct UacCaptureCounters
{
    ULONG ucy_Intervals;            /* IN hooks: packets stored */
    ULONG ucy_Bytes;                /* the bytes they brought */
    ULONG ucy_Overruns;             /* packets dropped: the ring had no room */
    ULONG ucy_Failed;               /* packets that failed on the wire */
    ULONG ucy_Blocks;               /* mix context: record blocks given to AHI */
    ULONG ucy_Silent;               /* silent blocks given to AHI once the device was gone */
};

/* What the stream service gives a capture at open, from its plan */
struct UacCaptureSetup
{
    ULONG ucq_RingBytes;            /* the ring's capacity, without the tail, at least the tail and a packet more;
                                       0: the pair doesn't record */
    ULONG ucq_MaxPacket;            /* the most bytes one packet brings: the mirror tail's size, at least a frame */
    ULONG ucq_FrameBytes;           /* device bytes per frame: subslot * channels */
    ULONG ucq_Subslot;              /* bytes per sample, 1 to UAC_MAX_SUBSLOT: picks the converter */
    ULONG ucq_Channels;             /* device channels per frame */
    ULONG ucq_Synch;                /* an adaptive capture's synch endpoint: the rate it is told, as its packet
                                       carries it (the plan's upl_Synch) */
    ULONG ucq_SynchBytes;           /* that packet's length, 3 or 4; 0: no synch endpoint */
};

/* A pair's record half while the pair is open: the ring with its mirror tail
   and AHI's record buffers, in the pair's one block of memory */
struct UacCapture
{
    /* fixed at open */
    UBYTE *ucp_Ring;                /* ucp_Capacity bytes and a mirror tail of ucp_Tail; NULL: no recording */
    WORD *ucp_Blocks[UAC_RECORD_BUFFERS];   /* AHI's record buffers, a record block of 16-bit stereo each */
    UacCaptureConvert ucp_Convert;  /* the subslot's converter into AHI's 16-bit stereo */
    ULONG ucp_Capacity;             /* the ring's bytes, without the mirror tail */
    ULONG ucp_Tail;                 /* the mirror tail's bytes: the most one packet brings, at least a frame */
    ULONG ucp_FrameBytes;           /* device bytes per frame */
    /* the binding task: AHI's input choice, and Start and Stop */
    ULONG ucp_Channels;             /* UAC_CHANNELS() */
    BOOL ucp_Recording;             /* the recording word: AHI records (AHIsub_Start with AHISF_RECORD) */
    UBYTE ucp_Pad1[2];              /* padding: keeps ucp_Write long-aligned */
    /* the IN hooks */
    ULONG ucp_Write;                /* where the next packet goes, below ucp_Capacity */
    /* the mix context */
    ULONG ucp_Read;                 /* where the bytes not yet taken begin, below ucp_Capacity */
    ULONG ucp_Next;                 /* the record buffer that fills next */
    BOOL ucp_Seen;                  /* the recording word as the last pass saw it: a change drops what is held */
    UBYTE ucp_Pad2[2];              /* padding: keeps ucp_Counters long-aligned */
    struct UacCaptureCounters ucp_Counters;     /* for the dump; each counter names its writer */
};

ULONG uacCaptureRingBytes(ULONG passFrames, ULONG frameBytes, ULONG maxPacket);
ULONG uacCaptureBytes(const struct UacCaptureSetup *setup);
void uacCaptureInit(struct UacCapture *capture, const struct UacCaptureSetup *setup, UBYTE *block);
void uacCaptureStart(struct UacCapture *capture);
UBYTE *uacCaptureRoom(struct UacCapture *capture, ULONG length);
void uacCaptureStored(struct UacCapture *capture, ULONG length);
ULONG uacCaptureHeld(const struct UacCapture *capture);
ULONG uacCaptureTake(struct UacCapture *capture, WORD *out, ULONG frames);
void uacCaptureDrop(struct UacCapture *capture);

#endif /* UAC_CAPTURE_H */
